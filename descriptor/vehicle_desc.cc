/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "vehicle_desc.h"
#include "xref_desc.h"
#include "../network/checksum.h"
#include "../simworld.h"
#include "../bauer/goods_manager.h"
#include "../gui/gui_theme.h"
#include "../dataobj/consist_order_t.h"
#include "../dataobj/environment.h"
#include "../vehicle/vehicle.h"

uint32 vehicle_desc_t::get_running_cost() const
{
	return world() ? world()->get_inflation_adjusted_price(world()->get_timeline_year_month(), running_cost, vehicle_maintenance) : running_cost;
}

uint32 vehicle_desc_t::get_max_running_cost() const
{
	return world()->get_inflation_adjusted_price(world()->get_timeline_year_month(), max_running_cost, vehicle_maintenance);
}

sint64 vehicle_desc_t::get_upgrade_price() const
{
	return world()->get_inflation_adjusted_price(world()->get_timeline_year_month(), upgrade_price, vehicle_maintenance);
}

sint64 vehicle_desc_t::get_initial_overhaul_cost() const
{
	return world() ? world()->get_inflation_adjusted_price(world()->get_timeline_year_month(), initial_overhaul_cost, vehicle_maintenance) : initial_overhaul_cost;
}

sint64 vehicle_desc_t::get_max_overhaul_cost() const
{
	return world() ? world()->get_inflation_adjusted_price(world()->get_timeline_year_month(), max_overhaul_cost, vehicle_maintenance) : max_overhaul_cost;
}

sint64 vehicle_desc_t::get_fixed_cost() const
{
	return world()->get_inflation_adjusted_price(world()->get_timeline_year_month(), fixed_cost, vehicle_maintenance);
}

sint64 vehicle_desc_t::get_value_without_simplified_maintenance() const
{
	return world()->get_inflation_adjusted_price(world()->get_timeline_year_month(), obj_desc_transport_related_t::get_value(), vehicle_purchase);
}

sint64 vehicle_desc_t::get_value() const
{
	const sint64 base_value = get_value_without_simplified_maintenance();

	if (!world()->get_settings().get_simplified_maintenance())
	{
		return base_value;
	}

	// Simplified maintenance does not simulate the extra vehicles that would
	// be needed to cover the time a vehicle spends being maintained. Charge
	// the capital cost that would buy that cover instead: 100 / availability
	// vehicles for every one vehicle bought. The forum example of 25% for 75%
	// availability is arithmetically inconsistent with this formula; the
	// formula stated in the design record is used here.
	const uint32 availability = starting_availability == 0 ? 100u : starting_availability;
	return (base_value * 100 + (sint64)availability - 1) / (sint64)availability;
}

sint64 vehicle_desc_t::get_base_price() const
{
	return world() ? world()->get_inflation_adjusted_price(world()->get_timeline_year_month(), obj_desc_transport_related_t::get_base_price(), vehicle_purchase) : obj_desc_transport_related_t::get_base_price();
}

sint64 vehicle_desc_t::get_fuel_cost_per_unit(uint8 mode) const
{
	if (!world())
	{
		return 0;
	}

	const engine_t mode_engine = get_mode_engine_type(mode);
	if (mode_engine == battery || mode_engine == fuel_cell)
	{
		// Battery and fuel-cell traction use their own fuel.tab cost directly when
		// the pakset defines one.
		if (karte_t::is_fuel_cost_defined(mode_engine))
		{
			return world()->get_fuel_cost(world()->get_timeline_year_month(), mode_engine);
		}
		// Otherwise their energy is bought as electricity (the fuel[electric]
		// entries of config/fuel.tab). The mode's fuel_per_kwh is the measured
		// energy drawn per wheel-kilowatt-hour and already includes the round
		// trip, so the meter price is charged once, unscaled.
		return world()->get_fuel_cost(world()->get_timeline_year_month(), electric);
	}

	return world()->get_fuel_cost(world()->get_timeline_year_month(), mode_engine);
}

uint32 vehicle_desc_t::get_fuel_ref_weight_kg() const
{
	if (!fuel_ref_weight_kg_computed)
	{
		fuel_ref_weight_kg_cache = fuel_ref_weight != 0 ? fuel_ref_weight * 1000u : get_max_loading_weight();
		fuel_ref_weight_kg_computed = true;
	}
	return fuel_ref_weight_kg_cache;
}

uint8 vehicle_desc_t::get_fuel_model() const
{
	if (fuel_model != fuel_model_by_waytype)
	{
		return fuel_model;
	}
	switch (wtyp)
	{
		case water_wt:
			return fuel_model_displacement_hull;
		case air_wt:
			return fuel_model_aerodynamic;
		default:
			return fuel_model_land;
	}
}

uint32 vehicle_desc_t::get_aux_fuel_per_hour(uint8 mode) const
{
	// The auxiliary draw is a measured per-mode value. There is no derived
	// default: a mode whose pakset declares no rate burns no auxiliary.
	return mode < get_traction_mode_count() ? traction_modes[mode].aux_fuel_per_hour : 0;
}

uint32 vehicle_desc_t::get_tank_capacity(uint8 mode) const
{
	if (mode >= get_traction_mode_count())
	{
		return 0;
	}
	// Range 0 means the pakset declares no finite tank for the mode. A vehicle
	// carrying no declared capacity also has no replenishment event that would
	// restore a burned load, so the mode carries no modelled fuel mass.
	const uint32 range = get_mode_range(mode);
	if (range == 0)
	{
		return 0;
	}
	const uint64 capacity = (uint64)range * (uint64)get_reference_fuel_per_km(mode);
	return capacity > (uint64)UINT32_MAX_VALUE ? UINT32_MAX_VALUE : (uint32)capacity;
}

bool vehicle_desc_t::get_fuel_unit_mass_ratio(uint8 mode, uint32 &numerator, uint32 &denominator) const
{
	numerator = 0;
	denominator = 1;
	if (mode >= get_traction_mode_count())
	{
		return false;
	}
	switch (get_mode_engine_type(mode))
	{
		case steam:
			// Grammes. One thousandth of a gramme is 1e-6 kg.
			numerator = 1;
			denominator = 1000000;
			return true;

		case diesel:
		case petrol:
		case bio:
		case turbine:
		{
			// Millilitres. The density is grammes per litre, so one thousandth
			// of a millilitre is density / 1e9 kilogrammes. Without a declared
			// density the mode carries no modelled mass rather than a guessed one.
			const uint32 density = karte_t::get_fuel_density(get_mode_engine_type(mode));
			if (density == 0)
			{
				return false;
			}
			numerator = density;
			denominator = 1000000000;
			return true;
		}

		default:
			// Electric, battery, fuel cell and hydrogen are energy units, and
			// sail and bio with no fuel series carry no consumable mass.
			return false;
	}
}

uint32 vehicle_desc_t::get_fuel_mass_kg(uint8 mode, uint64 load_milli) const
{
	uint32 numerator = 0;
	uint32 denominator = 1;
	if (!get_fuel_unit_mass_ratio(mode, numerator, denominator))
	{
		return 0;
	}
	const uint64 capacity = (uint64)get_tank_capacity(mode) * 1000;
	const uint64 capped = load_milli < capacity ? load_milli : capacity;
	const uint64 kg = (capped * (uint64)numerator + (uint64)denominator / 2) / (uint64)denominator;
	return kg > (uint64)UINT32_MAX_VALUE ? UINT32_MAX_VALUE : (uint32)kg;
}

namespace
{
	/**
	 * The one resistance force for a single vehicle at its own reference mass
	 * and speed, in N. It is the same law as convoy_t::calc_resistance_force
	 * with one vehicle: the vehicle rolling coefficient, the additive way base
	 * and the active drag coefficient. At the reference mass the water
	 * displacement scaling is one; a pak without water_resistance uses the
	 * pre-key air resistance.
	 */
	float32e8_t reference_resistance_force(const vehicle_desc_t &desc, uint8 mode)
	{
		static const float32e8_t g_accel((uint32)980665, (uint32)100000);
		const float32e8_t mass((sint64)desc.get_fuel_ref_weight_kg());
		const float32e8_t speed = float32e8_t((uint32)desc.get_mode_topspeed(mode)) * kmh2ms;
		const float32e8_t base((uint32)get_friction_of_waytype(desc.get_waytype()), (uint32)1000);

		float32e8_t cf = desc.get_air_resistance();
		if (desc.get_fuel_model() == vehicle_desc_t::fuel_model_displacement_hull)
		{
			const float32e8_t water = desc.get_water_resistance();
			if (!water.is_zero())
			{
				cf = water;
			}
		}
		return g_accel * (desc.get_rolling_resistance() * mass + base * mass)
			+ cf * speed * speed;
	}
}

uint32 vehicle_desc_t::get_reference_fuel_per_km(uint8 mode) const
{
	if (mode >= traction_mode_count)
	{
		return mode == 0 ? fuel_per_km : 0;
	}
	if (mode_reference_fuel_per_km_computed[mode])
	{
		return mode_reference_fuel_per_km[mode];
	}
	mode_reference_fuel_per_km_computed[mode] = true;
	const traction_mode_t &m = traction_modes[mode];
	if (m.fuel_per_km != 0 || m.fuel_per_kwh == 0 || get_fuel_model() != fuel_model_land)
	{
		// A stored cruise figure is the reference, and water and air have no
		// derived land figure.
		mode_reference_fuel_per_km[mode] = m.fuel_per_km;
		return mode_reference_fuel_per_km[mode];
	}

	float32e8_t force = reference_resistance_force(*this, mode);
	if (is_specific_fuel_consumption_at_output(mode))
	{
		// fuel_per_kwh is per engine or motor output kWh, so the rail work per
		// kilometre must be converted through the same transmission the
		// movement uses before it is multiplied by the specific consumption.
		const float32e8_t transmission = get_transmission_factor(mode);
		if (transmission.is_zero())
		{
			mode_reference_fuel_per_km[mode] = 0;
			return mode_reference_fuel_per_km[mode];
		}
		force = force / transmission;
	}
	const float32e8_t reference = float32e8_t((uint32)m.fuel_per_kwh) * force / float32e8_t((uint32)3600) + float32e8_t::half;
	mode_reference_fuel_per_km[mode] = (uint32)reference.to_sint32();
	return mode_reference_fuel_per_km[mode];
}

float32e8_t vehicle_desc_t::get_specific_fuel_consumption(uint8 mode) const
{
	if (mode >= MAX_TRACTION_MODES)
	{
		return float32e8_t::zero;
	}
	if (mode_specific_fuel_consumption_computed[mode])
	{
		return mode_specific_fuel_consumption[mode];
	}
	mode_specific_fuel_consumption_computed[mode] = true;

	const uint32 fuel_per_kwh = get_mode_fuel_per_kwh(mode);
	const uint32 fuel_per_km = get_mode_fuel_per_km(mode);
	float32e8_t consumption = float32e8_t::zero;

	// The old pakset uses fuel_per_kwh == 1 on water and air as a marker for
	// the work-based path while the measured value is fuel_per_km. Derive from
	// the measured burn in that case. This is a loader compatibility path, not
	// a design option.
	const bool old_sentinel = fuel_per_kwh == 1 && fuel_per_km != 0;
	mode_specific_fuel_consumption_at_output[mode] = fuel_per_kwh != 0 && !old_sentinel;

	if (fuel_per_kwh != 0 && !old_sentinel)
	{
		if (fuel_per_km != 0)
		{
			// Both measured forms are present. makeobj rejects this; the engine
			// must not choose silently.
			dbg->warning("vehicle_desc_t::get_specific_fuel_consumption",
				"%s mode %u has both fuel_per_kwh and fuel_per_km; using fuel_per_kwh",
				get_name() != NULL ? get_name() : "(unnamed)", mode);
		}
		consumption = float32e8_t(fuel_per_kwh);
	}
	else if (fuel_per_km != 0)
	{
		if (old_sentinel)
		{
			dbg->warning("vehicle_desc_t::get_specific_fuel_consumption",
				"%s mode %u uses the old fuel_per_kwh = 1 sentinel; deriving from fuel_per_km",
				get_name() != NULL ? get_name() : "(unnamed)", mode);
		}
		const float32e8_t force = reference_resistance_force(*this, mode);
		if (!force.is_zero())
		{
			consumption = float32e8_t(fuel_per_km) * float32e8_t((uint32)3600) / force;
		}
	}

	mode_specific_fuel_consumption[mode] = consumption;
	return consumption;
}

bool vehicle_desc_t::is_specific_fuel_consumption_at_output(uint8 mode) const
{
	if (mode >= MAX_TRACTION_MODES)
	{
		return false;
	}
	if (!mode_specific_fuel_consumption_computed[mode])
	{
		// Compute the flag through the one function that decides which measured
		// form the mode uses.
		get_specific_fuel_consumption(mode);
	}
	return mode_specific_fuel_consumption_at_output[mode];
}

float32e8_t vehicle_desc_t::get_transmission_factor(uint8 mode) const
{
	const uint32 gear = get_mode_gear(mode);
	const uint32 power_ratio = get_mode_power_output_ratio(mode);
	return float32e8_t(gear * power_ratio,
		(uint32)GEAR_FACTOR * (uint32)GEAR_FACTOR);
}

sint64 vehicle_desc_t::get_fuel_duty_per_unit(uint8 mode) const
{
	if (!world())
	{
		return 0;
	}
	const uint8 waytype = get_waytype();
	const engine_t mode_engine = get_mode_engine_type(mode);
	if ((mode_engine == battery || mode_engine == fuel_cell)
		&& !karte_t::is_fuel_duty_defined(mode_engine, waytype))
	{
		// These modes buy electricity when the pakset gives them no series of
		// their own, so the electric duty applies. The mode's fuel_per_kwh
		// already includes the round trip, so the duty is charged once,
		// unscaled.
		return world()->get_fuel_duty(world()->get_timeline_year_month(), electric, waytype);
	}
	return world()->get_fuel_duty(world()->get_timeline_year_month(), mode_engine, waytype);
}

sint64 vehicle_desc_t::calc_running_cost(sint64 base_cost) const
{
	// Inflation is taken care of before we get here.

	// No cost or no time line --> no obsolescence cost increase.
	if (base_cost == 0 || !world()->use_timeline())
	{
		return base_cost;
	}

	// I am not obsolete --> no obsolescence cost increase.
	const uint16 months_after_retire = get_obsolete_year_month() - retire_date;
	sint32 months_of_obsolescence = world()->get_current_month() - (get_retire_year_month() + months_after_retire);
	if (months_of_obsolescence <= 0)
	{
		return base_cost;
	}

	// I am obsolete --> obsolescence cost increase.
	uint16 running_cost_increase_percent = increase_maintenance_by_percent ? increase_maintenance_by_percent : world()->get_settings().get_obsolete_running_cost_increase_percent();
	sint64 max_cost = (base_cost * running_cost_increase_percent) / 100;
	if (max_cost == base_cost)
	{
		return max_cost;
	}

	// Current month is beyond the months_of_increasing_costs --> maximum increased obsolescence cost.
	uint16 phase_years = years_before_maintenance_max_reached ? years_before_maintenance_max_reached : world()->get_settings().get_obsolete_running_cost_increase_phase_years();
	sint32 months_of_increasing_costs = phase_years * 12;
	if (months_of_obsolescence >= months_of_increasing_costs)
	{
		return max_cost;
	}

	// Current month is within the months_of_increasing_costs --> proportionally increased obsolescence cost.
	return ((max_cost - base_cost) * months_of_obsolescence) / months_of_increasing_costs + base_cost;

	// BG, 22.05.2011: improper de-floating of:	return (uint32)((max_cost - base_cost) * (float)months_of_obsolescence / (float)months_of_increasing_costs) + base_cost;
	//const uint32 percentage = ((months_of_obsolescence * 100) / months_of_increasing_costs) + (base_cost * 100);
	//return (max_cost - base_cost) * (percentage / 100);
}

// Get running costs. Running costs increased if the vehicle is obsolete.
// @author: jamespetts
uint16 vehicle_desc_t::get_running_cost(const karte_t *) const
{
	return (uint16)calc_running_cost(get_running_cost());
}

uint32 vehicle_desc_t::get_max_running_cost(const karte_t* world) const
{
	return (uint32)calc_running_cost(get_max_running_cost());
}

sint64 vehicle_desc_t::get_fixed_cost(karte_t*) const
{
	return calc_running_cost(get_fixed_cost());
}

sint64 vehicle_desc_t::get_adjusted_monthly_fixed_cost() const
{
	return world()->calc_adjusted_monthly_figure(calc_running_cost(get_fixed_cost()));
}

sint64 vehicle_desc_t::get_staff_cost(const karte_t *welt, sint32 monthyear) const
{
	// Staff wages are rounded up per staff type, matching convoi_t::get_salaries().
	sint64 total = 0;
	for (uint16 i = 0; i < MAX_STAFF_TYPES; i++)
	{
		const uint32 staff_hundredths_this_type = get_staff_hundredths((uint8)i);
		const uint32 drivers_this_type = get_drivers((uint8)i);
		if (staff_hundredths_this_type == 0  &&  drivers_this_type == 0)
		{
			continue;
		}
		const uint32 staff_this_type = ((staff_hundredths_this_type + 99) / 100) + drivers_this_type;
		total += (sint64)welt->get_staff_salary(monthyear, (uint8)i) * staff_this_type;
	}
	return welt->calc_adjusted_monthly_figure(total);
}

uint32 vehicle_desc_t::get_max_loading_weight() const{
	uint32 max_loading_weight = weight;
	if (get_total_capacity()) {
		uint16 max_freight_weight = get_freight_type()->get_weight_per_unit();
		for (uint8 i = 0; i < goods_manager_t::get_count(); i++) {
			const goods_desc_t &ware = *goods_manager_t::get_info(i);
			if (ware.get_catg_index() == get_freight_type()->get_catg_index() && max_freight_weight < ware.get_weight_per_unit()) {
				max_freight_weight = ware.get_weight_per_unit();
			}
		}
		max_loading_weight += get_total_capacity() * max_freight_weight;
	}
	if (overcrowded_capacity) {
		max_loading_weight += overcrowded_capacity * goods_manager_t::passengers->get_weight_per_unit();
	}
	return max_loading_weight;
}
/**
 * Get the ratio of power to force from either given power and force or according to given waytype.
 * Will never return 0, promised.
 */
float32e8_t vehicle_desc_t::get_power_force_ratio(uint8 mode) const
{
	const uint32 mode_power = get_mode_power(mode);
	const uint32 mode_force = get_mode_tractive_effort(mode);
	const uint16 mode_topspeed = get_mode_topspeed(mode);
	static const float32e8_t half_of_kmh_to_ms(10, 36 * 2);

	if (get_waytype() == water_wt)
	{
		const float32e8_t design_speed = float32e8_t((uint32)mode_topspeed) * kmh2ms;
		if (!is_water_propeller(mode))
		{
			// The constant-force law holds the low-speed force up to the design
			// speed, so the force threshold is the design speed itself. Where
			// the pakset declares no tractive_effort, loaded() derives that
			// force from the descriptor's power at the design speed. On a sail
			// or bio craft that power is a wind or muscle stand-in, not a
			// measured nominal force, so the pakset must supply tractive_effort
			// before the force is a measurement.
			return design_speed.is_zero() ? float32e8_t::one : design_speed;
		}
		if (mode_force != 0)
		{
			// A declared bollard pull: the propeller curve leaves the
			// constant-force branch at the speed where the power supplies it.
			return float32e8_t(mode_power, mode_force);
		}
		// No declared bollard pull. The named model parameter gives the
		// bollard pull as a percentage of the design-speed thrust P / v_design,
		// so the threshold is v_design / (factor / 100).
		const uint32 factor = env_t::default_settings.get_water_bollard_pull_factor_percent();
		return design_speed.is_zero() || factor == 0
			? float32e8_t::one
			: design_speed * float32e8_t((uint32)100, factor);
	}

	if (mode_power != 0 && mode_force != 0)
	{
		return float32e8_t(mode_power, mode_force);
	}

	switch (get_waytype())
	{
		case track_wt:
		case overheadlines_wt:
		case monorail_wt:
		case maglev_wt:
		case tram_wt:
		case narrowgauge_wt:
			if (mode_topspeed && get_mode_engine_type(mode) == steam)
			{
				/** This is a steam engine on tracks. Steam engines on tracks are constant force engines.
				* The force is constant from 0 to about half of maximum speed. Above the power becomes nearly constant due
				* to steam shortage and economics. See here for details: http://www.railway-technical.com/st-vs-de.shtml
				* We assume, that the given power is meant for the half of the engines allowed maximum speed and get the constant force:
				*/
				// Steamers are constant force machines unless about half of maximum speed, when steam runs short.
				return mode_topspeed * half_of_kmh_to_ms;
			}
			return float32e8_t::ten;

		case air_wt:
			// Aircraft are constant force machines at all speeds, but the pak sets are balanced for constant power.
			// We recommend for simutrans extended to set the tractive effort manually. The existing aircraft power values are very roughly estimated.
			if (mode_topspeed)
			{
				return mode_topspeed * half_of_kmh_to_ms;
			}
			return float32e8_t::ten;

		default:
			/** Constant power characteristic, but we limit maximum force to a tenth of the power multiplied by gear.
			*
			* We consider a stronger gear factor producing additional force in the start-up process, where a greater gear factor allows a more forceful start.
			* This will enforce the player to make more use of slower freight engines.
			*
			* Example:
			* The german series 230(130 DR) was a universal engine with 2200 kW, 250 kN starting tractive effort and 140 km/h allowed top speed.
			* The same engine with a freight gear (series 231 / 131 DR) and 2200 kW had 340 kN starting tractive effort and 100 km/h allowed top speed.
			*
			* In simutrans extended these engines can be designed  by setting power to 2200, max speed to 140 resp. 100 and tractive effort to 250 resp. 340.
			* In simutrans standard		these engines can be simulated by setting power to 2200, max speed to 140 resp. 100 and gear to 1.136 resp. 1.545.
			*/
			return float32e8_t::ten;
	}
}

bool vehicle_desc_t::is_water_propeller(uint8 mode) const
{
	if (get_waytype() != water_wt || get_fuel_model() != fuel_model_displacement_hull)
	{
		// A non-displacement hull or hovercraft is not a propeller craft.
		return false;
	}
	if (get_mode_power(mode) == 0)
	{
		return false;
	}
	switch (get_mode_engine_type(mode))
	{
		case steam:
		case diesel:
		case electric:
		case petrol:
		case turbine:
		case fuel_cell:
		case hydrogene:
		case battery:
			return true;

		case sail:
		case bio:
		case unknown:
		default:
			// Wind and muscle are stand-ins, not installed power, and a mode
			// with no engine has no propeller.
			return false;
	}
}

uint32 vehicle_desc_t::get_tractive_effort(uint8 mode) const
{
	// The effective low-speed force uses the same gear, force_output_ratio and
	// power_output_ratio as the force table in loaded(). Both gear and a ratio
	// are in 64ths, so their product is divided by GEAR_FACTOR twice to leave a
	// fraction of the rated value.
	const float32e8_t gear_factor((uint32)GEAR_FACTOR);
	const float32e8_t gear_squared = gear_factor * gear_factor;
	const float32e8_t gear((uint32)get_mode_gear(mode));
	const uint32 mode_force = get_mode_tractive_effort(mode);
	float32e8_t effective_force;
	if (mode_force != 0)
	{
		effective_force = float32e8_t(mode_force) * gear
			* float32e8_t((uint32)get_mode_force_output_ratio(mode)) / gear_squared;
	}
	else
	{
		// No declared force: derive it from the effective power and the force
		// law's power-to-force ratio, exactly as loaded() does.
		const float32e8_t effective_power = float32e8_t(get_mode_power(mode)) * gear
			* float32e8_t((uint32)get_mode_power_output_ratio(mode)) / gear_squared;
		effective_force = effective_power / get_power_force_ratio(mode);
	}
	return (uint32)(effective_force + float32e8_t::half).to_sint32();
}

/**
 * calculate unloaded values after loading.
 * @author Bernd Gabriel, Dec 12, 2009
 */
void vehicle_desc_t::loaded()
{
	if (traction_mode_count == 0)
	{
		// A single-mode descriptor has no mode table. Build mode 0 from the
		// scalar fields so that every consumer can use the mode getters.
		traction_modes[0].engine_type = engine_type;
		traction_modes[0].power = power;
		traction_modes[0].tractive_effort = tractive_effort;
		traction_modes[0].gear = gear;
		traction_modes[0].topspeed = topspeed;
		traction_modes[0].range = range;
		traction_modes[0].fuel_per_km = fuel_per_km;
		traction_modes[0].calibration_speed = calibration_speed;
		traction_modes[0].cut_off_speed = cut_off_speed;
		traction_mode_count = 1;
	}

	for (uint8 i = 0; i < MAX_TRACTION_TYPE; i++)
	{
		mode_index_by_engine_type[i] = 0xFF;
	}

	/**
	* Vehicles specify their (nominal) power. The formula
	*
	* force = power / speed
	*
	* calculates the force, that results from the power at a given speed.
	*
	* Calculating this force we obviously must reduce the maximum result,
	* as vehicles can neither produce nor bear an infinite force.
	*
	* There are different kinds of force transmissions, which lead to different
	* threshold speeds, at which the engine leaves the constant/maximum force range.
	*
	* Below this threshold the engine works as constant force engine.
	* Above this threshold the engine works as constant power engine.
	*/

	static const float32e8_t gear_factor((uint32)GEAR_FACTOR);

	for (uint8 mode = 0; mode < traction_mode_count; mode++)
	{
		const traction_mode_t &m = traction_modes[mode];
		if ((uint8)m.engine_type < MAX_TRACTION_TYPE && mode_index_by_engine_type[(uint8)m.engine_type] == 0xFF)
		{
			mode_index_by_engine_type[(uint8)m.engine_type] = mode;
		}

		// The caches are cleared so that loaded() is the invalidation point for
		// every derived fuel value.
		mode_reference_fuel_per_km[mode] = 0;
		mode_reference_fuel_per_km_computed[mode] = false;
		mode_specific_fuel_consumption[mode] = float32e8_t::zero;
		mode_specific_fuel_consumption_computed[mode] = false;
		mode_specific_fuel_consumption_at_output[mode] = false;

		const float32e8_t rated_ratio = get_power_force_ratio(mode);
		// gear and both output ratios are stored in 64ths, so the product is
		// divided by GEAR_FACTOR once to keep the arrays' 64 = 1.0 scale.
		float32e8_t g_power = float32e8_t(m.power) * (uint32)m.gear * (uint32)m.power_output_ratio / gear_factor;
		float32e8_t g_force = float32e8_t(m.tractive_effort) * (uint32)m.gear * (uint32)m.force_output_ratio / gear_factor;
		if (!g_power.is_zero())
		{
			if (g_force.is_zero())
			{
				// No tractive effort stated: derive it from the effective power
				// and the rated power-to-force ratio. There is no minimum force.
				g_force = g_power / rated_ratio;
			}
		}
		else
		{
			if (!g_force.is_zero())
			{
				g_power = g_force * rated_ratio;
			}
		}

		// The force threshold is the ratio of the effective power to the
		// effective low-speed force, after gear and both output ratios.
		float32e8_t effective_ratio = (!g_power.is_zero() && !g_force.is_zero())
			? g_power / g_force
			: rated_ratio;
		const uint32 table_speed = (m.topspeed * kmh2ms + float32e8_t::half).to_sint32();
		uint32 threshold = (effective_ratio + float32e8_t::half).to_sint32();
		if (get_waytype() == water_wt && !is_water_propeller(mode))
		{
			// The non-propeller law holds the nominal force up to the design
			// speed, so the constant-force branch covers the whole table and
			// the force does not fall with speed.
			threshold = table_speed;
		}
		force_threshold_speed[mode] = threshold;

		/**
		 * Speed up getting force or power at a given speed (in m/s).
		 * Use arrays instead of repeatedly calculating the force resp. power.
		 * ToDo: Add effectiveness, which depends on speed and engine type.
		 */
		if (!g_power.is_zero() || !g_force.is_zero())
		{
			uint32 speed = table_speed;
			max_speed[mode] = speed;
			geared_power[mode] = new uint32[speed+1];
			geared_force[mode] = new uint32[speed+1];

			if (get_waytype() == water_wt)
			{
				// The water table evaluates the law at each whole metre per
				// second, so the table and the interpolated accessors are the
				// same law. A propeller craft is min(F_limit, P / v); a
				// non-propeller craft is F_limit at every speed.
				const bool propeller = is_water_propeller(mode);
				for (;; --speed)
				{
					if (propeller && speed > 0)
					{
						geared_force[mode][speed] = (fl_min(g_force, g_power / speed)
							+ float32e8_t::half).to_sint32();
						geared_power[mode][speed] = (fl_min(g_power, g_force * speed)
							+ float32e8_t::half).to_sint32();
					}
					else
					{
						geared_force[mode][speed] = (g_force + float32e8_t::half).to_sint32();
						geared_power[mode][speed] = (g_force * speed + float32e8_t::half).to_sint32();
					}
					if (speed == 0)
					{
						break;
					}
				}
			}
			else
			{
				for (; speed > force_threshold_speed[mode]; --speed)
				{
					geared_force[mode][speed] = (g_power / speed + float32e8_t::half).to_sint32();
					geared_power[mode][speed] = (g_power         + float32e8_t::half).to_sint32();
				}
				for (; speed <= force_threshold_speed[mode]; --speed)
				{
					geared_force[mode][speed] = (g_force         + float32e8_t::half).to_sint32();
					geared_power[mode][speed] = (g_force * speed + float32e8_t::half).to_sint32();
				}
			}
		}
	}

	// Do not derive child-dependent values here. loaded() runs before the
	// descriptor's child nodes are linked; get_freight_type() and
	// get_max_loading_weight() would read uninitialised child pointers. Their
	// derived values are cached on first use after loading instead.
}

/**
 * Get effective force in N at given speed in m/s: effective_force_index *welt->get_settings().get_global_power_factor() / GEAR_FACTOR
 * @author Bernd Gabriel, Dec 14, 2009
 */
uint32 vehicle_desc_t::get_effective_force_index(sint32 speed /* in m/s */, uint8 mode) const
{
	if (mode >= MAX_TRACTION_MODES || geared_force[mode] == NULL)
	{
		// no force at all
		return 0;
	}
	return geared_force[mode][min(speed, (sint32)max_speed[mode])];
}

uint32 vehicle_desc_t::get_effective_force_index(const float32e8_t &speed /* in m/s */, uint8 mode) const
{
	if (mode >= MAX_TRACTION_MODES || geared_force[mode] == NULL)
	{
		return 0;
	}
	const float32e8_t absolute = abs(speed);
	const uint32 top = max_speed[mode];
	if (absolute >= float32e8_t(top))
	{
		return geared_force[mode][top];
	}
	const sint32 lower = absolute.to_sint32();
	const float32e8_t fraction = absolute - float32e8_t(lower);
	const float32e8_t value = float32e8_t(geared_force[mode][lower])
		+ fraction * (float32e8_t(geared_force[mode][lower + 1]) - float32e8_t(geared_force[mode][lower]));
	return (value + float32e8_t::half).to_sint32();
}

uint32 vehicle_desc_t::get_effective_force_index_for_engine(sint32 speed /* in m/s */, engine_t engine) const
{
	const uint8 mode = get_mode_index(engine);
	return mode == 0xFF ? 0 : get_effective_force_index(speed, mode);
}

uint32 vehicle_desc_t::get_effective_force_index_for_engine(const float32e8_t &speed /* in m/s */, engine_t engine) const
{
	const uint8 mode = get_mode_index(engine);
	return mode == 0xFF ? 0 : get_effective_force_index(speed, mode);
}

/**
 * Get effective power in W at given speed in m/s: effective_power_index *welt->get_settings().get_global_power_factor() / GEAR_FACTOR
 * @author Bernd Gabriel, Dec 14, 2009
 */
uint32 vehicle_desc_t::get_effective_power_index(sint32 speed /* in m/s */, uint8 mode) const
{
	if (mode >= MAX_TRACTION_MODES || geared_power[mode] == NULL)
	{
		// no power at all
		return 0;
	}
	return geared_power[mode][min(speed, (sint32)max_speed[mode])];
}

uint32 vehicle_desc_t::get_effective_power_index(const float32e8_t &speed /* in m/s */, uint8 mode) const
{
	if (mode >= MAX_TRACTION_MODES || geared_power[mode] == NULL)
	{
		return 0;
	}
	const float32e8_t absolute = abs(speed);
	const uint32 top = max_speed[mode];
	if (absolute >= float32e8_t(top))
	{
		return geared_power[mode][top];
	}
	const sint32 lower = absolute.to_sint32();
	const float32e8_t fraction = absolute - float32e8_t(lower);
	const float32e8_t value = float32e8_t(geared_power[mode][lower])
		+ fraction * (float32e8_t(geared_power[mode][lower + 1]) - float32e8_t(geared_power[mode][lower]));
	return (value + float32e8_t::half).to_sint32();
}

uint32 vehicle_desc_t::get_effective_power_index_for_engine(sint32 speed /* in m/s */, engine_t engine) const
{
	const uint8 mode = get_mode_index(engine);
	return mode == 0xFF ? 0 : get_effective_power_index(speed, mode);
}

uint32 vehicle_desc_t::get_effective_power_index_for_engine(const float32e8_t &speed /* in m/s */, engine_t engine) const
{
	const uint8 mode = get_mode_index(engine);
	return mode == 0xFF ? 0 : get_effective_power_index(speed, mode);
}

uint16 vehicle_desc_t::get_obsolete_year_month() const
{
	if(increase_maintenance_after_years)
	{
		return retire_date + (12 * increase_maintenance_after_years);
	}
	else
	{
		return retire_date + (world()->get_settings().get_default_increase_maintenance_after_years((waytype_t)wtyp) * 12);
	}
}

uint16 vehicle_desc_t::get_maximum_comfortable_journey(uint32 g_class) const
{
	if (classes == 0 || maximum_comfortable_journey == NULL)
	{
		return 1800;
	}
	const uint16 explicit_value = g_class >= classes ? maximum_comfortable_journey[0] : maximum_comfortable_journey[g_class];
	if (explicit_value != 0)
	{
		return explicit_value;
	}
	if (comfort != NULL && world() != NULL)
	{
		const uint8 comfort_points = comfort[g_class >= classes ? 0 : g_class];
		if (comfort_points != 0)
		{
			const uint32 seconds = (uint32)world()->get_settings().max_tolerable_journey(comfort_points);
			return (uint16)min(65535u, (seconds + 3u) / 6u);
		}
	}
	return 1800;
}

uint16 vehicle_desc_t::get_maximum_tolerable_journey(uint32 g_class) const
{
	if (classes != 0 && maximum_tolerable_journey != NULL)
	{
		const uint16 explicit_value = g_class >= classes ? maximum_tolerable_journey[0] : maximum_tolerable_journey[g_class];
		if (explicit_value != 0)
		{
			return explicit_value;
		}
	}
	return (uint16)min(65535u, (uint32)get_maximum_comfortable_journey(g_class) * 3u);
}

void vehicle_desc_t::fix_number_of_classes()
{
	fix_basic_constraint();
	// We can call this safely since we fixed the number of classes
	// stored in the good desc earlier when registering it.
	const uint8 actual_number_of_classes = get_freight_type()->get_number_of_classes();

	if (actual_number_of_classes == 0)
	{
		classes = 0;
		return;
	}

	while (classes > actual_number_of_classes)
	{
		capacity[classes-2]+=capacity[classes-1];
		classes --;
	}

	if (classes < actual_number_of_classes)
	{
		uint8 *comfort_copy = new uint8[classes];
		uint16 *capacity_copy = new uint16[classes];
		uint16 *maximum_comfortable_journey_copy = maximum_comfortable_journey != NULL ? new uint16[classes] : NULL;
		uint16 *maximum_tolerable_journey_copy = maximum_tolerable_journey != NULL ? new uint16[classes] : NULL;
		for (uint8 i = 0; i < classes; i++)
		{
			comfort_copy[i] = comfort[i];
			capacity_copy[i] = capacity[i];
			if (maximum_comfortable_journey_copy != NULL)
			{
				maximum_comfortable_journey_copy[i] = maximum_comfortable_journey[i];
			}
			if (maximum_tolerable_journey_copy != NULL)
			{
				maximum_tolerable_journey_copy[i] = maximum_tolerable_journey[i];
			}
		}
		delete[] comfort;
		delete[] capacity;
		delete[] maximum_comfortable_journey;
		delete[] maximum_tolerable_journey;
		comfort = new uint8[actual_number_of_classes];
		capacity = new uint16[actual_number_of_classes];
		maximum_comfortable_journey = new uint16[actual_number_of_classes];
		maximum_tolerable_journey = new uint16[actual_number_of_classes];
		for (uint8 i = 0; i < classes; i++)
		{
			comfort[i] = comfort_copy[i];
			capacity[i] = capacity_copy[i];
			maximum_comfortable_journey[i] = maximum_comfortable_journey_copy != NULL ? maximum_comfortable_journey_copy[i] : 0;
			maximum_tolerable_journey[i] = maximum_tolerable_journey_copy != NULL ? maximum_tolerable_journey_copy[i] : 0;
		}
		for (uint8 i = classes; i < actual_number_of_classes; i++)
		{
			comfort[i] = 0;
			capacity[i] = 0;
			maximum_comfortable_journey[i] = 0;
			maximum_tolerable_journey[i] = 0;
		}
		classes = actual_number_of_classes;
		delete[] comfort_copy;
		delete[] capacity_copy;
		delete[] maximum_comfortable_journey_copy;
		delete[] maximum_tolerable_journey_copy;
	}
	if (accommodation_classes) {
		accommodation_classes = 0;
		for (uint8 i = 0; i < classes; i++) {
			if (capacity[i] > 0) {
				accommodation_classes++;
			}
		}
	}
}


uint16 vehicle_desc_t::get_available_livery_count(karte_t *welt) const
{
	if( !livery_image_type ) return 0;

	uint16 livery_count = 0;
	const uint16 month_now = welt->get_timeline_year_month();
	if (!welt->use_timeline()) {
		return livery_image_type;
	}

	vector_tpl<livery_scheme_t*>* schemes = welt->get_settings().get_livery_schemes();
	for(uint32 i = 0; i < schemes->get_count(); i++)
	{
		livery_scheme_t* scheme = schemes->get_element(i);
		if (!scheme->is_available(welt->get_timeline_year_month()))
		{
			continue;
		}
		if (scheme->get_latest_available_livery(month_now, this)) {
			livery_count++;
		}
	}

	return livery_count;
}

// calculation(auto connect) algorithm is based on tool_change_depot_t::init
uint8 vehicle_desc_t::calc_auto_connection_length(bool rear_side) const
{
	if ((rear_side && trailer_count != 1) || (!rear_side && leader_count != 1))
	{
		return 0;
	}

	slist_tpl<const vehicle_desc_t *>new_vehicle_info;
	const vehicle_desc_t *next_veh = rear_side ? get_trailer(0) : get_leader(0);
	if (next_veh == NULL) { return 0; }
	uint8 len = next_veh ? next_veh->get_length(): 0;

	while (((rear_side && next_veh->get_trailer_count() == 1 && next_veh->get_trailer(0) != NULL) ||
		(!rear_side && next_veh->get_leader_count() == 1 && next_veh->get_leader(0) != NULL))
		&& !new_vehicle_info.is_contained(next_veh)) {
		next_veh = rear_side ? next_veh->get_trailer(0) : next_veh->get_leader(0);
		new_vehicle_info.insert(next_veh);
		len += next_veh->get_length();
	}

	return len;
}

uint8 vehicle_desc_t::get_auto_connection_vehicle_count(bool rear_side) const
{
	if ((rear_side && trailer_count != 1) || (!rear_side && leader_count != 1))
	{
		return 0;
	}

	slist_tpl<const vehicle_desc_t *>new_vehicle_info;
	const vehicle_desc_t *next_veh = rear_side ? get_trailer(0) : get_leader(0);
	if (next_veh == NULL) { return 0; }
	uint8 cnt=1;

	while (((rear_side && next_veh->get_trailer_count() == 1 && next_veh->get_trailer(0) != NULL) ||
		(!rear_side && next_veh->get_leader_count() == 1 && next_veh->get_leader(0) != NULL))
		&& !new_vehicle_info.is_contained(next_veh)) {
		next_veh = rear_side ? next_veh->get_trailer(0) : next_veh->get_leader(0);
		new_vehicle_info.insert(next_veh);
		cnt ++;
	}

	return cnt;
}

PIXVAL vehicle_desc_t::get_vehicle_status_color() const
{
	const uint32 month = world()->get_current_month();
	if (is_future(month)) {
		return color_idx_to_rgb(MN_GREY0);
	}
	else if (is_obsolete(month)) {
		return SYSCOL_OBSOLETE;
	}
	else if (is_retired(month)) {
		return SYSCOL_OUT_OF_PRODUCTION;
	}
	return COL_SAFETY;
}


void vehicle_desc_t::calc_checksum(checksum_t *chk) const
{
	obj_desc_transport_related_t::calc_checksum(chk);
	chk->input(classes);
	for(uint32 i = 0; i < classes; i ++)
	{
		chk->input(capacity[i]);
	}
	chk->input(weight);
	chk->input(power);
	chk->input(running_cost);
	chk->input((sint64)base_fixed_cost);
	chk->input(gear);
	chk->input(len);
	chk->input(leader_count);
	chk->input(trailer_count);
	chk->input(accommodation_classes);
	chk->input((uint8)engine_type);
	// freight
	const xref_desc_t *xref = get_child<xref_desc_t>(2);
	chk->input(xref ? xref->get_name() : "NULL");
	// vehicle constraints
	// For some reason, this records false mismatches with a few
	// vehicles when names are used. Use  numbers instead.
	/*for(uint8 i=0; i<leader_count+trailer_count; i++) {
		const xref_desc_t *xref = get_child<xref_desc_t>(6+i);
		chk->input(xref ? xref->get_name() : "NULL");
	}*/

	// Extended settings
	chk->input(base_upgrade_price);
	chk->input(overcrowded_capacity);
	chk->input((sint64)base_fixed_cost);
	chk->input(upgrades);
	chk->input(is_tilting);
	chk->input(mixed_load_prohibition);
	chk->input(override_way_speed);
	chk->input(basic_constraint_prev);
	chk->input(basic_constraint_next);
	chk->input(way_constraints.get_permissive());
	chk->input(way_constraints.get_prohibitive());
	chk->input(bidirectional);
	//chk->input(can_lead_from_rear); // not used
	//chk->input(can_be_at_rear);
	for (uint32 i = 0; i < classes; i++)
	{
		chk->input(comfort[i]);
	}
	for (uint32 i = 0; i < classes; i++)
	{
		chk->input(maximum_comfortable_journey != NULL ? maximum_comfortable_journey[i] : 0);
	}
	for (uint32 i = 0; i < classes; i++)
	{
		chk->input(maximum_tolerable_journey != NULL ? maximum_tolerable_journey[i] : 0);
	}
	chk->input(max_loading_time_seconds);
	chk->input(min_loading_time_seconds);
	chk->input(tractive_effort);
	chk->input(brake_force);
	chk->input(minimum_runway_length);
	chk->input(range);
	const uint16 ar = (air_resistance     * float32e8_t((uint32)100)).to_sint32();
	// The rolling coefficient is in ten-thousandths. Record it at a finer
	// scale so that a change within a hundredth is detected.
	const sint64 rr = (rolling_resistance * float32e8_t((uint32)100000000)).to_sint64();
	chk->input(ar);
	chk->input(rr);
	chk->input(livery_image_type);
	chk->input((sint64)base_initial_overhaul_cost);
	chk->input((sint64)base_max_overhaul_cost);
	chk->input(overhauls_before_max_cost);
	chk->input(max_distance_between_overhauls);
	chk->input(max_months_between_overhauls);
	chk->input(max_takeoffs);
	chk->input(availability_decay_start_km);
	chk->input(starting_availability);
	chk->input(minimum_availability);
	chk->input(calibration_speed);
	chk->input(cut_off_speed);
	chk->input(fuel_per_km);
	chk->input(self_contained_catering);
	chk->input(multiple_working_type);
	chk->input(available_only_as_upgrade);
	chk->input(is_tall);
	chk->input(max_running_cost);
	chk->input(replenishment_seconds);
	chk->input(maintenance_interval_km);
	chk->input(overhaul_month_tenths);
	chk->input(availability_decay_start_takeoffs);
	chk->input(battery_round_trip_efficiency);
	chk->input(fuel_cell_round_trip_efficiency);
	chk->input(recharge_from_electrified_way);
	chk->input(fuel_ref_weight);
	chk->input(fuel_model);
	chk->input(water_resistance);
	chk->input(cruise_altitude);
	chk->input(ground_fuel_km_tenths);

	// The coupling constraint categories of the two faces.
	chk->input((uint32)front_coupling_constraints.get_provides());
	chk->input((uint32)front_coupling_constraints.get_requires());
	chk->input((uint32)front_coupling_constraints.get_requires_any());
	chk->input((uint32)rear_coupling_constraints.get_provides());
	chk->input((uint32)rear_coupling_constraints.get_requires());
	chk->input((uint32)rear_coupling_constraints.get_requires_any());

	// The three staff maps, in staff type order so that the checksum does not
	// depend on the iteration order of a hash table.
	for (uint16 staff_type = 0; staff_type < MAX_STAFF_TYPES; staff_type++)
	{
		chk->input(get_drivers((uint8)staff_type));
		chk->input(get_staff_hundredths((uint8)staff_type));
		chk->input(get_consist_staff((uint8)staff_type));
	}

	for (uint8 i = 0; i < traction_mode_count; i++)
	{
		chk->input((uint8)traction_modes[i].engine_type);
		chk->input(traction_modes[i].power);
		chk->input(traction_modes[i].tractive_effort);
		chk->input(traction_modes[i].gear);
		chk->input(traction_modes[i].power_output_ratio);
		chk->input(traction_modes[i].force_output_ratio);
		chk->input(traction_modes[i].topspeed);
		chk->input(traction_modes[i].range);
		chk->input(traction_modes[i].fuel_per_km);
		chk->input(traction_modes[i].calibration_speed);
		chk->input(traction_modes[i].cut_off_speed);
		chk->input(traction_modes[i].fuel_per_kwh);
		chk->input(traction_modes[i].aux_fuel_per_hour);
		chk->input(traction_modes[i].regen_braking_percent);
		chk->input(traction_modes[i].way_constraints.get_permissive());
		chk->input(traction_modes[i].way_constraints.get_prohibitive());
	}

	// TODO: Consider whether to add the staff detais here, too
}

uint8 vehicle_desc_t::get_interactivity() const
{
	uint8 flags = 0;
	if (bidirectional) { flags |= 1; }
	if (power) { flags |= 2; }
	return flags;
}

uint8 vehicle_desc_t::has_available_upgrade(uint16 month_now) const
{
	uint8 upgrade_state = 0; // 1 = not available yet, 2 = already available
	const bool show_future = world()->get_settings().get_show_future_vehicle_info();
	for (int i = 0; i < upgrades; i++)
	{
		if (show_future) {
			upgrade_state = 1;
		}
		const vehicle_desc_t *upgrade_desc = get_upgrades(i);
		if (upgrade_desc && !upgrade_desc->is_future(month_now) && (!upgrade_desc->is_retired(month_now)))
		{
			return 2;
		}
		else if(!show_future && upgrade_desc && upgrade_desc->is_future(month_now) == future_state::far_future) {
			upgrade_state = 1;
		}
	}
	return upgrade_state;
}

bool vehicle_desc_t::has_upgrade_to(const vehicle_desc_t *v) const
{
	for (uint8 i = 0; i < upgrades; i++) {
		if (v == get_child<vehicle_desc_t>(get_add_to_node() + trailer_count + leader_count + i)) {
			return true;
		}
	}
	return false;
}

uint8 vehicle_desc_t::get_min_accommodation_class() const
{
	const uint8 actual_number_of_classes = get_freight_type()->get_number_of_classes();
	for (uint8 i = 0; i < actual_number_of_classes; i++)
	{
		if (capacity[i]>0) {
			return i+1;
		}
	}
	return 0;
}

uint8 vehicle_desc_t::get_max_accommodation_class() const
{
	const uint8 actual_number_of_classes = get_freight_type()->get_number_of_classes();
	for (uint8 i = 0; i < actual_number_of_classes; i++)
	{
		if (capacity[actual_number_of_classes-i-1] > 0) {
			return (actual_number_of_classes-i-1);
		}
	}
	return 0;
}

const char* vehicle_desc_t::get_accommodation_name(uint8 a_class) const
{
	if (a_class > classes || !capacity[a_class]) {
		return NULL;
	}
	else if (!accommodation_classes) {
		// old pak => return default
		return goods_manager_t::get_default_accommodation_class_name(get_freight_type()->get_catg_index(), a_class);
	}
	uint8 count = 0;
	for (uint8 i = 0; i < classes; i++) {
		if (a_class == i) {
			const char* text = get_child<text_desc_t>(get_add_to_node() + trailer_count + leader_count + upgrades + count)->get_text();
			if (text[0]=='\0') {
				return goods_manager_t::get_default_accommodation_class_name(get_freight_type()->get_catg_index(), a_class);
			}
			return text;
		}
		if (capacity[i] > 0) {
			count++;
		}
	}

	return NULL;
}

// The old pak doesn't have a basic constraint, so add a value referring to the constraint.
// Note: This is ambiguous because it does not have data of cab and constraint[prev]=any.
void vehicle_desc_t::fix_basic_constraint()
{
	// front side
	if (basic_constraint_prev & unknown_constraint) {
		bool prev_has_none = false;
		for (int i = 0; i < leader_count; i++)
		{
			vehicle_desc_t const* const veh = get_child<vehicle_desc_t>(get_add_to_node() + i);
			if (veh == NULL)
			{
				prev_has_none = true;
				basic_constraint_prev |= can_be_tail;
				break;
			}
		}

		switch (leader_count) {
		case 0:
			if (bidirectional) {
				basic_constraint_prev |= can_be_tail;
			}
			if (!bidirectional || can_lead_from_rear || (bidirectional && power)) {
				// Consider locomotive if it has power
				basic_constraint_prev |= can_be_head;
			}
			break;
		case 1:
			if (prev_has_none) {
				// only set "none"
				basic_constraint_prev |= only_at_front;
				if (can_lead_from_rear) {
					basic_constraint_prev |= can_be_tail;
				}
			}
			else {
				basic_constraint_prev |= intermediate_unique;
			}
			break;
		default:
			if (prev_has_none && ((bidirectional && power) || can_lead_from_rear || !bidirectional)) {
				basic_constraint_prev |= can_be_head;
			}
			break;
		}
		basic_constraint_prev &= ~unknown_constraint;
	}

	// rear side
	if (basic_constraint_next & unknown_constraint) {
		bool next_has_none = false;
		for (int i = 0; i < trailer_count; i++) {
			vehicle_desc_t const* const veh = get_child<vehicle_desc_t>(get_add_to_node() + leader_count + i);
			if (veh == NULL) {
				next_has_none = true;
				basic_constraint_next |= can_be_tail;
				break;
			}
		}

		switch (trailer_count) {
		case 0:
			if (can_be_at_rear == false) {
				basic_constraint_next = 0; // constraint[next]=any
			}
			else {
				basic_constraint_next |= can_be_tail;
				if (can_lead_from_rear || (bidirectional && power)) {
					// Consider locomotive if it has power
					basic_constraint_next |= can_be_head;
				}
			}
			break;
		case 1:
			if (next_has_none) {
				basic_constraint_next |= unconnectable;
				if (can_lead_from_rear) {
					basic_constraint_next |= can_be_head;
				}
			}
			else {
				basic_constraint_next |= intermediate_unique;
			}
			break;
		default:
			break;
		}
		basic_constraint_next &= ~unknown_constraint;
	}
}

uint32 vehicle_desc_t::get_total_staff() const
{
	uint32 hundredths = 0;
	for (auto hundredth : staff_hundredths)
	{
		hundredths += hundredth.value;
	}
	return (hundredths + 99) / 100;
}

uint32 vehicle_desc_t::get_total_staff_hundredths() const
{
	uint32 count = 0;
	for (auto hundredth : staff_hundredths)
	{
		count += hundredth.value;
	}
	return count;
}

uint32 vehicle_desc_t::get_total_drivers() const
{
	uint32 count = 0;
	for (auto driver : drivers)
	{
		count += driver.value;
	}
	return count;
}

uint32 vehicle_desc_t::get_staff_hundredths(uint8 index) const
{
	if (!staff_hundredths.is_contained(index))
	{
		return 0;
	}

	return staff_hundredths.get(index);
}

uint32 vehicle_desc_t::get_drivers(uint8 index) const
{
	if (!drivers.is_contained(index))
	{
		return 0;
	}

	return drivers.get(index);
}

uint32 vehicle_desc_t::get_total_consist_staff() const
{
	uint32 count = 0;
	for (auto person : consist_staff)
	{
		count += person.value;
	}
	return count;
}

uint32 vehicle_desc_t::get_consist_staff(uint8 index) const
{
	if (!consist_staff.is_contained(index))
	{
		return 0;
	}

	return consist_staff.get(index);
}

const vehicle_desc_t* vehicle_desc_t::get_auto_upgrade_type() const
{
	if (auto_upgrade_index == 255)
	{
		return nullptr;
	}

	const vehicle_desc_t* vehicle_type = get_upgrades(auto_upgrade_index);
	if (vehicle_type && !vehicle_type->is_available(world()->get_current_month()))
	{
		vehicle_type = nullptr;
	}

	return vehicle_type;
}
