/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

/*
 * convoy_t: common collection of properties of a convoi_t and a couple of vehicles which are going to become a convoy_t.
 * While convoi_t is involved in game play, convoy_t is the entity that physically models the convoy.
 */

#include <math.h>
#include "convoy.h"
#include "bauer/goods_manager.h"
#include "vehicle/air_vehicle.h"
#include "simconvoi.h"

static karte_ptr_t welt;

static const float32e8_t g_accel((uint32) 980665, (uint32) 100000); // gravitational acceleration

static const float32e8_t _101_percent((uint32) 101, (uint32) 100);
static const float32e8_t _110_percent((uint32) 110, (uint32) 100);

static const float32e8_t million((uint32) 1000000);

const float32e8_t BR_AIR = float32e8_t(2, 1);
const float32e8_t BR_WATER = float32e8_t(1, 10);
const float32e8_t BR_TRACK = float32e8_t(1, 2);
const float32e8_t BR_TRAM = float32e8_t(1, 1);
const float32e8_t BR_MAGLEV = float32e8_t(12, 10);
const float32e8_t BR_ROAD = float32e8_t(4, 1);
const float32e8_t BR_DEFAULT = float32e8_t(1, 1);

#ifdef MULTI_THREAD
// See convoy.h. convoi_t::threaded_step() sets this on convoy worker threads.
thread_local bool convoy_summary_compute_thread_local = false;
#endif

static void get_possible_freight_weight(uint8 catg_index, sint32 &min_weight, sint32 &max_weight)
{
	max_weight = 0;
	min_weight = WEIGHT_UNLIMITED;
	for (uint16 j=0; j<goods_manager_t::get_count(); j++)
	{
		const goods_desc_t &ware = *goods_manager_t::get_info(j);
		if (ware.get_catg_index() == catg_index)
		{
			sint32 weight = ware.get_weight_per_unit();
			if (max_weight < weight)
			{
				max_weight = weight;
			}
			if (min_weight > weight)
			{
				min_weight = weight;
			}
		}
	}
	// No freight of given category found? Then there is no min weight!
	if (min_weight == WEIGHT_UNLIMITED)
	{
		min_weight = 0;
	}
}

/******************************************************************************/

namespace
{
	/**
	 * The active quadratic drag coefficient of one vehicle at the given mass,
	 * in N/(m/s)^2. The active coefficient is selected by the fuel model, not
	 * by testing which descriptor field is non-zero. A water vehicle without
	 * the water_resistance key uses its air_resistance, which is the pre-key
	 * behaviour. For a displacement hull the mass is the live mass of the
	 * whole vessel, not just the hull object: see adverse_summary_t.
	 */
	float32e8_t active_drag_coefficient(const vehicle_desc_t &desc, sint32 mass_kg)
	{
		switch (desc.get_fuel_model())
		{
			case vehicle_desc_t::fuel_model_displacement_hull:
			{
				const float32e8_t water = desc.get_water_resistance();
				if (!water.is_zero())
				{
					const uint32 reference = desc.get_fuel_ref_weight_kg();
					if (reference > 0)
					{
						return water * pow(float32e8_t(mass_kg) / float32e8_t((sint32)reference),
							float32e8_t((uint32)2, (uint32)3));
					}
					return water;
				}
				return desc.get_air_resistance();
			}

			case vehicle_desc_t::fuel_model_aerodynamic:
			{
				const uint32 reference = desc.get_fuel_ref_weight_kg();
				if (reference > 0)
				{
					return desc.get_air_resistance() * float32e8_t(mass_kg) / float32e8_t((sint32)reference);
				}
				return desc.get_air_resistance();
			}

			case vehicle_desc_t::fuel_model_non_displacement_hull:
			case vehicle_desc_t::fuel_model_lighter_than_air:
			case vehicle_desc_t::fuel_model_land:
			default:
				return desc.get_air_resistance();
		}
	}

	/**
	 * Whether the vehicle's active drag coefficient is the water_resistance
	 * of a displacement hull scaled by the vessel's mass. Only such a hull
	 * defers its contribution to cf_all until its vessel group closes; a
	 * hull whose fuel reference mass is zero uses its stored coefficient
	 * unscaled and is aggregated immediately like every other vehicle.
	 */
	bool scales_drag_with_displacement(const vehicle_desc_t &desc)
	{
		return desc.get_fuel_model() == vehicle_desc_t::fuel_model_displacement_hull
			&& !desc.get_water_resistance().is_zero()
			&& desc.get_fuel_ref_weight_kg() > 0;
	}
}

void adverse_summary_t::add_vehicle(const vehicle_t &v)
{
	add_vehicle(*v.get_desc(), v.is_leading(), v.get_total_weight());

	const waytype_t waytype = v.get_waytype();
	if (waytype != air_wt || ((const air_vehicle_t &)v).get_flyingheight() <= 0)
	{
		weg_t *way = v.get_weg();
		if (way && v.get_desc()->get_override_way_speed() == false)
		{
			max_speed = min(max_speed, way->get_max_speed());
		}
	}

	// The vehicle may be limited by braking approaching a station
	// Or airplane circling for landing, or airplane height,
	// Or cornering, or other odd cases
	// These are carried in vehicle_t unlike other speed limits
	if (v.get_speed_limit() != vehicle_t::speed_unlimited())
	{
		max_speed = min(max_speed, speed_to_kmh(v.get_speed_limit()));
	}
}


void adverse_summary_t::add_vehicle(const vehicle_desc_t &b, bool is_leading, sint32 mass_kg)
{
	const float32e8_t drag = active_drag_coefficient(b, mass_kg);
	if (scales_drag_with_displacement(b))
	{
		// A displacement hull displaces the water for the whole vessel, so
		// its drag scales with the live mass of the hull plus the vehicles
		// coupled behind it (its holds), up to the next hull. The group is
		// complete only at the next hull or the end of the consist, so the
		// contribution to cf_all is deferred. cf_lead and cf_trailing_sum
		// keep the single-vehicle value, which no water aggregation reads:
		// finalize uses cf_all whenever a vehicle declares water_resistance.
		if (has_pending_hull)
		{
			close_pending_hull();
		}
		has_pending_hull = true;
		pending_hull_water = b.get_water_resistance();
		pending_hull_ref_kg = (sint32)b.get_fuel_ref_weight_kg();
	}
	else
	{
		cf_all += drag;
	}
	pending_group_mass += mass_kg;
	has_water_resistance = has_water_resistance || !b.get_water_resistance().is_zero();
	fr_numerator += b.get_rolling_resistance() * mass_kg;
	mass_sum += mass_kg;

	if (is_leading)
	{
		if (!has_lead && has_default_lead)
		{
			// The first vehicle was the provisional lead; it becomes trailing.
			cf_trailing_sum += cf_lead;
			has_default_lead = false;
		}
		cf_lead = drag;
		lead_desc = &b;
		has_lead = true;
	}
	else if (!has_lead && !has_default_lead)
	{
		cf_lead = drag;
		lead_desc = &b;
		has_default_lead = true;
	}
	else
	{
		cf_trailing_sum += drag;
	}

	if (br.is_zero())
	{
		switch (b.get_waytype())
		{
			case air_wt:
				br = BR_AIR;
				break;

			case water_wt:
				br = BR_WATER;
				break;

			case track_wt:
			case narrowgauge_wt:
			case overheadlines_wt:
				br = BR_TRACK;
				break;

			case tram_wt:
			case monorail_wt:
				br = BR_TRAM;
				break;

			case maglev_wt:
				br = BR_MAGLEV;
				break;

			case road_wt:
				br = BR_ROAD;
				break;

			default:
				br = BR_DEFAULT;
				break;
		}
	}

}

void adverse_summary_t::close_pending_hull()
{
	if (!has_pending_hull)
	{
		return;
	}
	cf_all += pending_hull_water * pow(pending_group_mass / float32e8_t(pending_hull_ref_kg),
		float32e8_t((uint32)2, (uint32)3));
	has_pending_hull = false;
	pending_group_mass = float32e8_t::zero;
}

void adverse_summary_t::finalize(waytype_t waytype)
{
	// The last hull group of the consist extends to the end of the consist.
	close_pending_hull();

	fr = mass_sum.is_zero() ? float32e8_t::zero : fr_numerator / mass_sum;

	switch (waytype)
	{
		case water_wt:
			// Every hull contributes in full at its vessel's displacement: the
			// hull plus the vehicles coupled behind it up to the next hull.
			// A pak without the water_resistance key keeps the pre-key
			// behaviour: the leading hull's air resistance, load-invariant.
			cf = has_water_resistance ? cf_all : cf_lead;
			break;

		case air_wt:
			// One aircraft: the air drag scales linearly with the live mass.
			if (lead_desc != NULL)
			{
				const uint32 reference = lead_desc->get_fuel_ref_weight_kg();
				cf = reference > 0
					? lead_desc->get_air_resistance() * mass_sum / float32e8_t((sint32)reference)
					: lead_desc->get_air_resistance();
			}
			else
			{
				cf = 0;
			}
			break;

		default:
		{
			// Land: the leading value plus the waytype's share of each trailing
			// value. The share is a simuconf.tab model parameter.
			const uint8 trailing = welt->get_settings().get_trailing_drag_percent(waytype);
			cf = cf_lead + float32e8_t((uint32)trailing, (uint32)100) * cf_trailing_sum;
			break;
		}
	}
}

/******************************************************************************/

void freight_summary_t::add_vehicle(const vehicle_desc_t &b)
{
	const sint32 payload = b.get_total_capacity();
	if (payload > 0)
	{
		sint32 min_weight, max_weight;
		get_possible_freight_weight(b.get_freight_type()->get_catg_index(), min_weight, max_weight);
		min_freight_weight += min_weight * payload;
		max_freight_weight += max_weight * payload;
	}
}

/******************************************************************************/

void weight_summary_t::add_weight(sint32 kgs, sint32 sin_alpha)
{
	weight += kgs;
	// sin_alpha <-- v.get_frictionfactor() between about -14 (downhill) and 50 (uphill).
	// Including the factor 1000 for tons to kg conversion, 50 corresponds to an inclination of 28 per mille.
	// sin_alpha == 1000 would be 90 degrees == vertically up, -1000 vertically down.
	if (sin_alpha != 0)
	{
		weight_sin += (kgs * sin_alpha + 500) / 1000;
	}
	//if (sin_alpha > 200 || sin_alpha < -200)
	//{
	//	// Below sin_alpha = 200 the deviation from correct result is less than 2%! Noone will ever see the difference,
	//	// but for the time being, we always save a lot of time skipping this evaluation.
	//	weight_cos += kgs * sqrt(1000000.0 - sin_alpha * sin_alpha); // Remember: sin(alpha)^2 + cos(alpha)^2 = 1
	//}
	//else
	{
		weight_cos += kgs;
	}
}

void weight_summary_t::add_vehicle(const vehicle_t &v)
{
	// v.get_frictionfactor() between about -14 (downhill) and 50 (uphill).
	// Including the factor 1000 for tons to kg conversion, 50 corresponds to an inclination of 28 per mille.
	add_weight(v.get_total_weight(), v.get_frictionfactor());
}

/******************************************************************************/

float32e8_t convoy_t::calc_rolling_and_slope_force(const weight_summary_t &weight) const
{
	return g_accel * (adverse.fr * weight.weight_cos + weight.weight_sin);
}

float32e8_t convoy_t::calc_resistance_force(const weight_summary_t &weight, const float32e8_t &v) const
{
	const float32e8_t speed = abs(v);
	return calc_rolling_and_slope_force(weight) + adverse.cf * speed * speed;
}

sint32 convoy_t::calc_max_physical_speed(const weight_summary_t &weight)
{
	const float32e8_t Frs = calc_rolling_and_slope_force(weight);
	if (Frs > get_starting_force())
	{
		// this convoy is too heavy to start.
		return 0;
	}

	// The force law is non-increasing in speed and the resistance is rising,
	// so the net force has one sign change. Solve it on the same force
	// accessor the movement uses; this is not a second force law.
	const float32e8_t v_limit = float32e8_t((uint32)vehicle_summary.max_speed) * kmh2ms;
	if (v_limit <= float32e8_t::zero)
	{
		return 0;
	}
	if (get_force(v_limit) >= calc_resistance_force(weight, v_limit))
	{
		// The descriptor speed is within the physical capability.
		return vehicle_summary.max_speed;
	}

	float32e8_t low = float32e8_t::zero;
	float32e8_t high = v_limit;
	for (int i = 0; i < 40; i++)
	{
		const float32e8_t mid = (low + high) * float32e8_t::half;
		if (get_force(mid) >= calc_resistance_force(weight, mid))
		{
			low = mid;
		}
		else
		{
			high = mid;
		}
	}

	// low is a lower bound on the equilibrium. Return the greatest whole km/h
	// that the force still holds, so calc_move() never targets a speed above
	// the solved equilibrium.
	sint32 result = (low * ms2kmh).to_sint32();
	if (result < vehicle_summary.max_speed)
	{
		const float32e8_t next = float32e8_t((uint32)(result + 1)) * kmh2ms;
		if (get_force(next) >= calc_resistance_force(weight, next))
		{
			result++;
		}
	}
	return result;
}

sint32 convoy_t::calc_max_speed(const weight_summary_t& weight)
{
	return min(vehicle_summary.max_speed, calc_max_physical_speed(weight));
}

sint32 convoy_t::calc_max_weight(sint32 sin_alpha)
{
	if (vehicle_summary.max_speed == 0)
		return 0;
	const float32e8_t v = vehicle_summary.max_speed * kmh2ms; // from km/h to m/s
	const float32e8_t f = get_continuous_power() / v - adverse.cf * v * v;
	if (f <= 0)
	{
		return 0;
	}

	// The denominator is the whole rolling-and-slope coefficient: the
	// mass-weighted vehicle rolling resistance, the additive way base, and the
	// caller's gradient.
	const float32e8_t coefficient = adverse.fr
		+ float32e8_t((uint32)get_current_friction(), (uint32)1000)
		+ float32e8_t::milli * sin_alpha;
	const float32e8_t value = fl_min(f, get_starting_force()) / (_101_percent * g_accel * coefficient);
	return abs(value.to_sint32());
}

sint32 convoy_t::calc_max_starting_weight(sint32 sin_alpha)
{
	const float32e8_t coefficient = adverse.fr
		+ float32e8_t((uint32)get_current_friction(), (uint32)1000)
		+ float32e8_t::milli * sin_alpha;
	const float32e8_t value = get_starting_force() / (_101_percent * g_accel * coefficient); // 1.01 to compensate inaccuracy of calculation
	return abs(value.to_sint32());
}

// The timeslice to calculate acceleration, speed and covered distance in reasonable small chuncks.
#define DT_SLICE_SECONDS 2
#define DT_SLICE (DT_TIME_FACTOR * DT_SLICE_SECONDS)
//static const float32e8_t fl_time_factor(DT_TIME_FACTOR, 1);
//static const float32e8_t fl_time_divisor(1, DT_TIME_FACTOR);
static const float32e8_t fl_slice_seconds(DT_SLICE_SECONDS);
static const float32e8_t fl_max_seconds_til_vsoll(1800);

float32e8_t convoy_t::calc_min_braking_distance(const weight_summary_t &weight, const float32e8_t &v)
{
	// breaking distance: x = 1/2 at².
	// with a = v/t, v = at, and v² = a²t² --> x = 1/2 v²/a.
	// with F = ma, a = F/m --> x = 1/2 v²m/F.
	// This equation is a rough estimation:
	// - it does not take into account, that Ff depends on v (getting a differential equation).
	// - Frs depends on the inclination of the way. The above Frs is asnapshot of the current position only.

	// Therefore and because the actual braking lasts longer than this estimation predicts anyway, we ignore Frs and Ff here:
	const float32e8_t vv = v * v; // v in m/s
	const float32e8_t Frs = calc_rolling_and_slope_force(weight); // Frs in N
	const float32e8_t Ff = adverse.cf * vv; // quadratic drag in N
	const float32e8_t F = get_braking_force(/*v*/); // f in N
	return (weight.weight / 2) * (vv / (F + Frs + Ff)); // min braking distance in m
}

sint32 convoy_t::calc_min_braking_distance(const settings_t &settings, const weight_summary_t &weight, sint32 speed)
{
	const float32e8_t x = calc_min_braking_distance(weight, speed_to_v(speed)) * _110_percent;
	return settings.meters_to_steps(x).to_sint32();
}


float32e8_t convoy_t::calc_acceleration(const weight_summary_t &weight, sint32 speed)
{
	const float32e8_t Frs = calc_rolling_and_slope_force(weight);
	return (get_force_summary(speed * kmh2ms) - calc_speed_holding_force(speed * kmh2ms, Frs)) * 3600 / weight.weight;
}

double convoy_t::calc_acceleration_time(const weight_summary_t &weight, sint32 speed)
{
	if (!weight.weight || !speed) { return 0.0; }
	float32e8_t total_sec = 0;
	for (int i = 1; i < speed; i++) {
		if (!calc_acceleration(weight, i).to_sint32()) { return 0.0; /* given speed error */ }
		const float32e8_t delta_t = 1000 / calc_acceleration(weight, i);
		total_sec += delta_t;
	}
	return total_sec.to_double();
}

uint32 convoy_t::calc_acceleration_distance(const weight_summary_t &weight, sint32 speed)
{
	if (!weight.weight || !speed) { return 0.0; }
	uint64 travel_distance = 0;
	for (int i = 1; i < speed; i++) {
		if (!calc_acceleration(weight, i).to_sint32()) { return 0; /* given speed error */ }
		const float32e8_t delta_t = 1000 / calc_acceleration(weight, i);
		travel_distance += (delta_t * (i - 1/2) * 1000 / 3600 * 100).to_sint32(); // [cm]
	}

	return travel_distance/100; // in meter
}

float32e8_t convoy_t::calc_effective_target_speed(sint32 requested_speed)
{
	const float32e8_t requested = speed_to_v(requested_speed);
	const float32e8_t limited = kmh2ms * min(get_adverse_summary().max_speed, get_vehicle_summary().max_speed);
	return requested < limited ? requested : limited;
}

inline float32e8_t _calc_move(const float32e8_t &a, const float32e8_t &t, const float32e8_t &v0)
{
	return (float32e8_t::half * a * t + v0) * t;
}

void convoy_t::calc_move(const settings_t &settings, long delta_t, const weight_summary_t &weight, sint32 akt_speed_soll, sint32 next_speed_limit, sint32 steps_til_limit, sint32 steps_til_brake, sint32 &akt_speed, sint32 &sp_soll, float32e8_t &akt_v)
{
	const float32e8_t step_seconds = settings.ticks_to_seconds(delta_t);
	const float32e8_t v_start = akt_v;
	float32e8_t move_distance = float32e8_t::zero;
	bool step_braking = false;
	float32e8_t delta_s = step_seconds;
	if (delta_s >= fl_max_seconds_til_vsoll)
	{
		// After fl_max_seconds_til_vsoll any vehicle has reached its akt_speed_soll.
		// Shorten the process.
		akt_speed = min(max(akt_speed_soll, akt_speed), kmh_to_speed(calc_max_speed(weight)));
		akt_v = speed_to_v(akt_speed);
		move_distance = delta_s * akt_v;
		sp_soll += (sint32)(settings.meters_to_steps(move_distance) * steps2yards); // sp_soll in simutrans yards, dx in m
	}
	else
	{
		const float32e8_t fweight = weight.weight; // convoy's weight in kg
		const float32e8_t Frs = calc_rolling_and_slope_force(weight); // Frs in N, weight.weight_cos and weight.weight_sin are calculated per vehicle due to vehicle specific slope angle.
		const float32e8_t vlim = speed_to_v(next_speed_limit); // vlim in m/s, next_speed_limit in simutrans vehicle speed.
		const float32e8_t xlim = settings.steps_to_meters(steps_til_limit); // xbrk in m, steps_til_limit in simutrans steps
		const float32e8_t xbrk = settings.steps_to_meters(steps_til_brake); // xbrk in m, steps_til_brake in simutrans steps
		// vsoll in m/s, akt_speed_soll in simutrans vehicle speed. "Soll"
		// translates to "Should", so this is the speed limit.
		float32e8_t vsoll = calc_effective_target_speed(akt_speed_soll);
		float32e8_t fvsoll = float32e8_t::zero; // force in N needed to hold vsoll. calculated when needed.
		float32e8_t speed_ratio = float32e8_t::zero; // requested speed / convoy's max speed. calculated when needed.
		float32e8_t dx = float32e8_t::zero; // covered distance in m
		float32e8_t v = akt_v; // v and akt_v in m/s
		float32e8_t bf = float32e8_t::zero; // braking force in N
		// iterate the passed time.
		while (delta_s > float32e8_t::zero)
		{
			// 1) The driver's part: select the force:
			bool is_braking = v >= _110_percent * vsoll;
			if (dx >= xbrk)
			{
				// A limit point ahead never raises the desired speed above
				// the convoy's own desired speed. This matters when a road
				// vehicle is following a slower vehicle: akt_speed_soll is
				// capped at the leader's speed, and an upcoming way limit that
				// is higher must not override that cap.
				vsoll = fl_min(vsoll, vlim);
				is_braking = true;
			}
			step_braking = step_braking || is_braking;

			float32e8_t f;
			if (is_braking)
			{
				// running too fast, slam on the brakes!
				// hill-down Frs might become negative and works against the brake.
				// hill-up Frs helps braking, but don't brake too hard (with respect to health of passengers and freight)
				if (bf == float32e8_t::zero) // bf is a constant within this function. So calculate it once only.
				{
					bf = -get_braking_force(/*v*/) + fl_max(float32e8_t::zero, g_accel * weight.weight_sin);
				}
				f = bf;
			}
			else if (v < vsoll)
			{
				// Below set speed: full acceleration
				// If set speed is far below the convoy max speed as e.g. aircrafts on ground reduce force.
				// If set speed is at most a 10th of convoy's maximum, we reduce force to its 10th.
				f = get_force(v);
				if (f > million) // reducing force does not apply to 'weak' convoy's, thus we can save a lot of time skipping this code.
				{
					if (speed_ratio == float32e8_t::zero) // speed_ratio is a constant within this function. So calculate it once only.
					{
						speed_ratio = ms2kmh * vsoll / vehicle_summary.max_speed;
					}
					if (speed_ratio < float32e8_t::tenth)
					{
						if (fvsoll == float32e8_t::zero) // fvsoll is a constant within this function. So calculate it once only.
						{
							fvsoll = calc_speed_holding_force(vsoll, Frs);
						}
						if (f > fvsoll)
						{
							f = (f - fvsoll) * float32e8_t::tenth + fvsoll;
						}
					}
				}
			}
			else
			{
				if (fvsoll == float32e8_t::zero) // fvsoll is a constant within this function. So calculate it once only.
				{
					fvsoll = calc_speed_holding_force(vsoll, Frs);
				}
				f = fvsoll;
			}
			const float32e8_t Ff = sgn(v) * adverse.cf * v * v;
			f -= Ff + Frs;

			// 2) The "differential equation" part: calculate new speed:
			float32e8_t dt_s;
			if (delta_s >= fl_slice_seconds && abs(f.to_sint32()) > weight.weight / (10 * DT_SLICE_SECONDS))
			{
				// This part is important for acceleration/deceleration phases only.
				// If the force to weight ratio exceeds a certain level, then we must calculate speed iterative,
				// as it depends on previous speed.
				dt_s = fl_slice_seconds;
			}
			else
			{
				// If a small force produces a small speed change, we can add the difference at once in the 'else' section
				// with a disregardable inaccuracy.
				dt_s = delta_s;
			}
			float32e8_t a = f / fweight;
			float32e8_t v0 = v;
			float32e8_t x;
			v += a * dt_s;
			if (is_braking)
			{
				if (v < vsoll)
				{
					// don't brake too much
					v = vsoll;
					a = v / dt_s;
				}
				x = dx + _calc_move(a, dt_s, v0);
				if (x > xlim && v < V_MIN)
				{
					// don't stop before arrival.
					v = V_MIN;
					a = v / dt_s;
					x = dx + _calc_move(a, dt_s, v0);
				}
			}
			else
			{
				if (v > vsoll)
				{
					// don't accelerate too much
					v = vsoll;
				}
				else if (v < V_MIN)
				{
					v = V_MIN;
				}
				x = dx + _calc_move(a, dt_s, v0);
				if (x > xbrk)
				{
					// don't run beyond xbrk, where we must start braking.
					x = xbrk;
					if (xbrk > dx && abs(a) > float32e8_t::milli)
					{
						// turn back time to when we reached xbrk:
						dt_s = (sqrt(v0 * v0 + float32e8_t::two * a * (xbrk - dx)) - v0) / a;
					}
				}
			}
			dx = x;
#ifndef REVERT_PHYSICS_MACOS_COMPATIBILITY
			// This might have caused reports of ships having no power.
			if (delta_s == dt_s) {
				// Fix strange bug (macOS, clang LLVM v9.0.0): when compiled without -fno-inline (DEBUG <= 1),
				// and when delta_s == dt_s, delta_s - dt_s equals some positive number instead of zero, which
				// causes the while loop & this function to run forever.
				delta_s = float32e8_t::zero;
			} else {
				delta_s -= dt_s; // another time slice passed
			}
#else
		delta_s -= dt_s; // another time slice passed
#endif
		}
		akt_v = v;
		akt_speed = v_to_speed(v); // akt_speed in simutrans vehicle speed, v in m/s
		move_distance = dx;
		sp_soll += (sint32)(settings.meters_to_steps(dx) * steps2yards); // sp_soll in simutrans yards, dx in m
	}

	// One mechanical-work quantity for the whole consist. The charging code
	// splits it between the vehicles that support the active mode.
	const float32e8_t v_end = akt_v;
	const float32e8_t mid_speed = (v_start + v_end) * float32e8_t::half;
	// The one resistance force at the same midpoint speed that the work uses.
	const float32e8_t resistance = calc_resistance_force(weight, mid_speed);
	fuel_step.resistance = resistance;
	fuel_step.work = float32e8_t::half * weight.weight * (v_end * v_end - v_start * v_start)
		+ resistance * move_distance;
	fuel_step.distance = move_distance;
	fuel_step.seconds = step_seconds;
	fuel_step.mid_speed = mid_speed;
	fuel_step.braking = step_braking;
}

//float32e8_t convoy_t::power_index_to_power(const sint64 &power_index, sint32 power_factor)
//{
//	return float32e8_t(power_index * (power_factor * 10), (sint64) GEAR_FACTOR);
//}

/******************************************************************************/

void potential_convoy_t::update_vehicle_summary(vehicle_summary_t &vehicle)
{
	vehicle.clear();
	sint32 count = vehicles.get_count();
	for (uint32 i = count; i-- > 0; )
	{
		vehicle.add_vehicle(*vehicles[i], engine_type);
	}
	if (count > 0)
	{
		vehicle.update_summary(vehicles[count - 1]->get_length());
	}
}


void potential_convoy_t::update_adverse_summary(adverse_summary_t &adverse)
{
	adverse.clear();
	uint32 count = vehicles.get_count();
	// Vehicles must be added in consist order, front first, so that the
	// displacement grouping in adverse_summary_t attributes each hull the
	// mass of the vehicles coupled behind it.
	for (uint32 i = 0; i < count; i++)
	{
		// A potential consist has no live vehicle mass. Use the descriptor's
		// tare weight, which is also the mass the depot previews show.
		adverse.add_vehicle(*vehicles[i], i == 0, vehicles[i]->get_weight());
	}
	if (count > 0)
	{
		adverse.finalize(vehicles[0]->get_waytype());
	}
}


void potential_convoy_t::update_freight_summary(freight_summary_t &freight)
{
	freight.clear();
	for (uint32 i = vehicles.get_count(); i-- > 0; )
	{
		const vehicle_desc_t &b = *vehicles[i];
		freight.add_vehicle(b);
	}
}

float32e8_t potential_convoy_t::get_brake_summary(/*const float32e8_t &speed*/ /* in m/s */)
{
	float32e8_t force = 0;
	for (uint32 i = vehicles.get_count(); i-- > 0; )
	{
		const vehicle_desc_t &b = *vehicles[i];
		uint16 bf = b.get_brake_force();
		if (bf != BRAKE_FORCE_UNKNOWN)
		{
			force += bf * (uint32) 1000;
		}
		else
		{
			// Usual brake deceleration is about -0.5 .. -1.5 m/s² depending on vehicle and ground.
			// With F=ma, a = F/m follows that brake force in N is ~= 1/2 weight in kg
			force += get_adverse_summary().br * b.get_weight();
		}
	}
	return force;
}


float32e8_t potential_convoy_t::get_force_summary(const float32e8_t &speed /* in m/s */)
{
	const bool use_engine_type = engine_type < vehicle_desc_t::MAX_TRACTION_TYPE;
	sint64 force = 0;
	for (uint32 i = vehicles.get_count(); i-- > 0; )
	{
		force += use_engine_type
			? vehicles[i]->get_effective_force_index_for_engine(speed, engine_type)
			: vehicles[i]->get_effective_force_index(speed, 0);
	}
	return power_index_to_power(force, welt->get_settings().get_global_force_factor_percent());
}


float32e8_t potential_convoy_t::get_power_summary(const float32e8_t &speed /* in m/s */)
{
	const bool use_engine_type = engine_type < vehicle_desc_t::MAX_TRACTION_TYPE;
	sint64 power = 0;
	for (uint32 i = vehicles.get_count(); i-- > 0; )
	{
		power += use_engine_type
			? vehicles[i]->get_effective_power_index_for_engine(speed, engine_type)
			: vehicles[i]->get_effective_power_index(speed, 0);
	}
	return power_index_to_power(power, welt->get_settings().get_global_power_factor_percent());
}

// Bernd Gabriel, Dec, 25 2009
sint16 potential_convoy_t::get_current_friction()
{
	return vehicles.get_count() > 0 ? get_friction_of_waytype(vehicles[0]->get_waytype()) : 0;
}
