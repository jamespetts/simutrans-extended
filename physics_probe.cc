/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

/*
 * Engine-side physics identity harness.
 *
 * This harness is a test, not a physics model. It builds consists in memory from
 * the loaded pakset descriptors and runs the real movement step
 * (convoy_t::calc_move) and the real charge (vehicle_t::consume_fuel), then
 * compares what the simulation used with values computed from the descriptors
 * and the harness's controlled vehicle state. It never calls a getter on the
 * summary being checked to build the expected value.
 *
 * The identities and the scenario matrix are specified in
 * ai/ex-15/physics-identities.md. The force law, drag aggregation and charge
 * equation are specified in ai/ex-15/one-force-design.md.
 *
 * Invoke with -physics_probe after -generate_map, for example:
 *
 *   simutrans-extended -use_workdir -singleuser -objects pak128.Britain-Ex \
 *       -generate_map -map_size 64,64 -map_towns 0 -nosound -nomidi \
 *       -physics_probe
 *
 * The process exits with status 0 when every check passes and 1 when any check
 * fails. Missing pakset objects skip only the scenarios that name them.
 */

#include "physics_probe.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "bauer/vehikelbauer.h"
#include "dataobj/environment.h"
#include "dataobj/loadsave.h"
#include "dataobj/settings.h"
#include "descriptor/vehicle_desc.h"
#include "obj/simobj.h"
#include "simconvoi.h"
#include "simversion.h"
#include "simworld.h"
#include "vehicle/air_vehicle.h"
#include "vehicle/vehicle.h"

namespace {

// The frame length the harness drives. The actual frame duration is
// settings_t::ticks_to_seconds(PROBE_DELTA_T); the harness reads it rather than
// assuming a value, so the check is valid at any time scale.
const int PROBE_DELTA_T = 40;

// Gravitational acceleration, m/s^2, as used by convoy.cc.
const double PROBE_G = 9.80665;

// The design's model parameter for the trailing-vehicle share of the drag
// coefficient (one-force-design.md section 2.2; consist-drag.md sets
// trailing_drag_percent = 20). It is not yet a settings_t field; the harness
// states the design value so that the disagreement with the lead-only
// movement rule is visible.
const double PROBE_TRAILING_DRAG_SHARE = 20.0 / 100.0;

// Tolerances. float32e8_t carries a 32-bit mantissa, so the arithmetic is good
// to about 1e-9 relative; 1e-6 leaves room for the order of operations while
// still failing a model disagreement. Absolute floors cover zero-crossing
// quantities (a cruising consist's net force, a regenerating frame's charge).
const double PROBE_REL_TOL = 1e-6;
const double PROBE_FORCE_ABS_TOL_N = 1.0;
const double PROBE_WORK_ABS_TOL_J = 1.0;
const double PROBE_COEFF_ABS_TOL = 1e-9;
const double PROBE_CHARGE_ABS_TOL = 0.002; // two thousandths: the booking granularity is 1e-3
const double PROBE_SHARE_ABS_TOL = 1e-3;

// The fuel mass the harness installs on a vehicle whose mode has a finite tank,
// in kilogrammes. It is a test input, not a model value: a fixed load well
// below the smallest tank in the matrix keeps the fuel-burn checks away from
// the tank floor until the floor check empties it deliberately.
const uint32 PROBE_FUEL_LOAD_KG = 500;

// The two durations the fuel-mass checks charge at the auxiliary rate.
const double PROBE_STANDING_SECONDS = 3600.0;   // one hour: a mass drop large enough to observe
const double PROBE_TANK_FLOOR_SECONDS = 3600000.0; // long enough to empty any tank in the matrix

// One kilogramme of fuel, expressed for each mode's unit by probe_fuel_unit_kg().
const char *const PROBE_TOL_MASS = "abs 0 kg (integers)";
const char *const PROBE_TOL_FORCE = "abs 1 N + rel 1e-6";
const char *const PROBE_TOL_WORK = "abs 1 J + rel 1e-6";
const char *const PROBE_TOL_COEFF = "abs 1e-9 + rel 1e-6";
const char *const PROBE_TOL_CHARGE = "abs 0.002 unit + rel 1e-6 (booking granularity is 0.001)";
const char *const PROBE_TOL_SHARE = "abs 1e-6 + rel 1e-6; sum abs 1e-3";

struct probe_section_t
{
	const char *name;
	int count;
};

struct probe_case_t
{
	const char *id;
	const char *label;
	const probe_section_t *sections;
	int section_count;
	int speed_kmh;			// cruising speed cap; also the design's unit check speed
	int gradient_per_mille;	// the gradient variant, when gradients apply
	bool gradient_applies;
	bool flying;
};

static const probe_section_t class91_sections[] = {
	{"BR-Class91", 1}, {"BR-Mk4-TSO", 9}, {"BR-Mk4-DVT", 1}
};
static const probe_section_t steam_sections[] = {
	{"LMS-Stanier-5MT", 1}, {"LMS-Stanier-5MT-Tender", 1}, {"BR-Mk1-TSO", 7}
};
static const probe_section_t emu_sections[] = {
	{"c2c-357(front)", 1}, {"c2c-357(centre1)", 1},
	{"c2c-357(centre2)", 1}, {"c2c-357(rear)", 1}
};
static const probe_section_t emu_car_sections[] = {
	{"c2c-357(front)", 1}
};
static const probe_section_t lorry_sections[] = {
	{"LeylandDAF95Artic", 1}, {"LargeArticTrailerBulk", 1}
};
static const probe_section_t bus_sections[] = {
	{"Routemaster", 1}
};
static const probe_section_t tram_sections[] = {
	{"merryweather-standard-2", 1}
};
static const probe_section_t hull_sections[] = {
	{"MVBalmoral", 1}
};
static const probe_section_t hovercraft_sections[] = {
	{"BHC-AP1-88_100", 1}
};
static const probe_section_t comet_sections[] = {
	{"PSComet", 1}
};
static const probe_section_t seiner_sections[] = {
	{"SeineNetterSteam", 1}
};
static const probe_section_t king_edward_sections[] = {
	{"TSSKingEdward", 1}
};
static const probe_section_t tug_sections[] = {
	{"DieselTug", 1}, {"TugBargeBulk", 2}
};
static const probe_section_t hold_ship_sections[] = {
	{"BlackwallFrigateHull", 1}, {"BlackwallFrigateAddBulk", 1}
};
static const probe_section_t hold_steamship_sections[] = {
	{"BTCLordWarden", 1}, {"BTCLordWardenAddMail", 1}
};
static const probe_section_t a320_sections[] = {
	{"airbus-a320", 1}
};
static const probe_section_t b747_sections[] = {
	{"boeing-747-400", 1}
};

static const probe_case_t probe_cases[] = {
	{"rail-class91", "Class 91 + 9 Mk4 + DVT", class91_sections, 3, 225, 5, true, false},
	{"rail-steam", "LMS Black Five + tender + 7 Mk1", steam_sections, 3, 65, 5, true, false},
	{"rail-emu", "Class 357 four-car (three powered)", emu_sections, 4, 120, 5, true, false},
	{"rail-emu-car", "Class 357 driving car (one powered)", emu_car_sections, 1, 120, 5, true, false},
	{"road-artic", "Leyland DAF 95 tractor + semi-trailer", lorry_sections, 2, 85, 50, true, false},
	{"road-bus", "Routemaster bus", bus_sections, 1, 45, 50, true, false},
	{"tram", "Merryweather tram", tram_sections, 1, 30, 50, true, false},
	{"water-hull", "MV Balmoral displacement hull", hull_sections, 1, 20, 0, false, false},
	{"water-tug", "Diesel tug + two barges", tug_sections, 2, 12, 0, false, false},
	{"water-hold-ship", "Blackwall Frigate hull + bulk hold", hold_ship_sections, 2, 12, 0, false, false},
	{"water-hold-ferry", "BTC Lord Warden + mail hold", hold_steamship_sections, 2, 25, 0, false, false},
	{"water-hovercraft", "AP1-88 non-displacement hull", hovercraft_sections, 1, 90, 0, false, false},
	{"water-comet", "PS Comet", comet_sections, 1, 15, 0, false, false},
	{"water-seiner", "Seine netter, steam", seiner_sections, 1, 25, 0, false, false},
	{"water-king-edward", "TSS King Edward", king_edward_sections, 1, 38, 0, false, false},
	{"air-a320", "Airbus A320, flying", a320_sections, 1, 828, 0, false, true},
	{"air-747", "Boeing 747-400, flying", b747_sections, 1, 907, 0, false, true}
};

/*
 * The published reference sector of each air formation in the matrix, for the
 * climb and ground checks. The sector distance, published burn and altitude
 * are the documented values in New/ai/fuel/air-reaudit.md sections 2.3, 3.2
 * and 3.3. The ground distance is the audit's non-flying term T at this cruise
 * speed: T = 0.12 * v * t_ground / 60, with t_ground 20 minutes for a turbine.
 */
struct probe_air_sector_t
{
	const char *case_id;
	const char *type;
	double sector_km;
	double published_kg_per_km;
	double altitude_m;
	uint32 ground_fuel_km_tenths;
	double density_kg_per_litre;
	// The unrounded reference gross mass from the air re-audit section 2.3.
	// The descriptor stores it in whole tonnes, so the pakset's object
	// fuel_per_km is scaled by the rounded mass over this value.
	double true_reference_mass_t;
};

static const probe_air_sector_t probe_air_sectors[] = {
	{"air-a320", "Airbus A320", 1900.0, 3.13, 11000.0, 331, 0.800, 56.07},
	{"air-747", "Boeing 747-400", 11000.0, 11.11, 11000.0, 363, 0.800, 269.02}
};

static const probe_air_sector_t *probe_air_sector_for(const char *case_id)
{
	for (size_t i = 0; i < sizeof(probe_air_sectors) / sizeof(probe_air_sectors[0]); i++)
	{
		if (strcmp(probe_air_sectors[i].case_id, case_id) == 0)
		{
			return &probe_air_sectors[i];
		}
	}
	return NULL;
}

enum probe_phase_t
{
	probe_accelerating,
	probe_cruising,
	probe_braking
};

static const char *phase_name(probe_phase_t phase)
{
	switch (phase)
	{
		case probe_accelerating: return "accelerating";
		case probe_cruising: return "cruising";
		case probe_braking: return "braking";
	}
	return "?";
}

struct probe_context_t
{
	const char *scenario;
	const char *formation;
	const char *load;
	const char *phase;
	int gradient_per_mille;
};

struct probe_state_t
{
	FILE *csv;
	int checks_pass;
	int checks_fail;
	int checks_skip;
	int scenarios_run;
	int scenarios_skipped;
	bool fuel_round_trip_done = false;
	bool depot_leg_check_done = false;
};

/*
 * Per-vehicle inputs used to build the expected values. Every value comes from
 * the descriptor or from the controlled state the harness set on the vehicle.
 * Nothing here is read back from weight_summary_t or adverse_summary_t.
 */
struct probe_vehicle_t
{
	vehicle_t *v;
	const vehicle_desc_t *desc;
	waytype_t waytype;
	uint8 mode;
	uint8 fuel_model;
	double mass_kg;
	double dry_kg;					// tare or loaded mass without the fuel
	uint32 fuel_kg;					// the fuel load the harness installed
	double kg_per_unit;				// kilogrammes in one whole fuel unit, when the mode carries fuel mass
	double rolling;
	double friction_per_mille;
	double air_resistance;
	double water_resistance;
	uint32 ref_mass_kg;
	uint32 ref_speed_kmh;
	uint32 sfc;
	uint32 reference_burn;
	double transmission;			// rail work to engine or motor output work
	bool output_boundary;			// the sfc is per engine or motor output kWh
	uint8 regen_percent;
	double standing_aux_per_hour;	// rate with the vehicle on the ground and stationary
	bool powered;
	bool work_based;
	bool medium_derived;
	bool legacy;
	sint64 force_index_at_mid; // filled at the step's midpoint speed
};

static void emit_row(probe_state_t *state, const probe_context_t &ctx,
	const char *check, const char *expected, const char *observed,
	const char *tolerance, const char *unit, const char *result, const char *note)
{
	if (state->csv != NULL)
	{
		fprintf(state->csv, "\"%s\",\"%s\",\"%s\",\"%s\",%d,\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\"\n",
			ctx.scenario, ctx.formation, ctx.load, ctx.phase, ctx.gradient_per_mille,
			check, expected, observed, tolerance, unit, result, note);
	}
}

static bool check_number(probe_state_t *state, const probe_context_t &ctx,
	const char *check, double expected, double observed,
	double abs_tol, double rel_tol, const char *tolerance, const char *unit,
	const char *note, char *failure, size_t failure_size)
{
	const double diff = fabs(expected - observed);
	const double scale = fmax(fabs(expected), fabs(observed));
	const bool pass = diff <= abs_tol + rel_tol * scale;
	char expected_text[64];
	char observed_text[64];
	snprintf(expected_text, sizeof(expected_text), "%.9g", expected);
	snprintf(observed_text, sizeof(observed_text), "%.9g", observed);
	emit_row(state, ctx, check, expected_text, observed_text, tolerance, unit,
		pass ? "PASS" : "FAIL", note);
	if (pass)
	{
		state->checks_pass++;
	}
	else
	{
		state->checks_fail++;
		if (failure != NULL && failure[0] == '\0')
		{
			snprintf(failure, failure_size, "%s (expected %.6g, observed %.6g)",
				check, expected, observed);
		}
		else if (failure != NULL)
		{
			const size_t used = strlen(failure);
			if (used + 2 < failure_size)
			{
				snprintf(failure + used, failure_size - used, ", %s", check);
			}
		}
	}
	return pass;
}

static void skip_check(probe_state_t *state, const probe_context_t &ctx,
	const char *check, const char *expected, const char *note)
{
	emit_row(state, ctx, check, expected, "n/a", "n/a", "n/a", "SKIP", note);
	state->checks_skip++;
}

// The active quadratic drag coefficient of one vehicle at the given mass, as
// specified by one-force-design.md section 2.2. On a water vehicle without the
// water_resistance key the design's pre-key fallback applies: the leading
// hull's air_resistance, load-invariant (charge-method.md section 3.5.6).
static double active_coefficient(const probe_vehicle_t &v, double mass_kg)
{
	switch (v.fuel_model)
	{
		case vehicle_desc_t::fuel_model_displacement_hull:
		{
			if (v.water_resistance > 0)
			{
				const double ratio = v.ref_mass_kg > 0 ? mass_kg / (double)v.ref_mass_kg : 1.0;
				return v.water_resistance * pow(ratio, 2.0 / 3.0);
			}
			return v.air_resistance;
		}

		case vehicle_desc_t::fuel_model_non_displacement_hull:
		case vehicle_desc_t::fuel_model_lighter_than_air:
			return v.air_resistance;

		case vehicle_desc_t::fuel_model_aerodynamic:
		{
			const double ratio = v.ref_mass_kg > 0 ? mass_kg / (double)v.ref_mass_kg : 1.0;
			return v.air_resistance * ratio;
		}

		case vehicle_desc_t::fuel_model_land:
		default:
			return v.air_resistance;
	}
}

// The consist drag coefficient the design specifies for the waytype.
static double consist_drag_coefficient(const probe_vehicle_t *vehicles, int count,
	waytype_t waytype, double total_mass_kg)
{
	if (waytype == air_wt)
	{
		// One aircraft in normal use; the mass-scaled active coefficient.
		return active_coefficient(vehicles[0], total_mass_kg);
	}

	if (waytype == water_wt)
	{
		bool any_water_key = false;
		for (int i = 0; i < count; i++)
		{
			if (vehicles[i].water_resistance > 0)
			{
				any_water_key = true;
				break;
			}
		}
		if (!any_water_key)
		{
			// The pakset predates water_resistance: keep the present lead-only,
			// load-invariant behaviour (charge-method.md section 3.5.6).
			return vehicles[0].air_resistance;
		}
		// Vessel grouping (charge-method.md section 3.5.2): a displacement hull
		// with a reference mass pays its coefficient at the live mass of the hull
		// plus the vehicles coupled behind it, up to the next hull. The vehicles
		// array is in consist order, index 0 at the front, matching the order
		// adverse_summary_t::add_vehicle receives them.
		double sum = 0;
		double pending_mass = 0;
		double pending_water = 0;
		double pending_ref = 0;
		bool pending_open = false;
		for (int i = 0; i < count; i++)
		{
			const probe_vehicle_t &v = vehicles[i];
			const bool scaled_hull = v.fuel_model == vehicle_desc_t::fuel_model_displacement_hull
				&& v.water_resistance > 0 && v.ref_mass_kg > 0;
			if (scaled_hull)
			{
				if (pending_open)
				{
					sum += pending_water * pow(pending_mass / pending_ref, 2.0 / 3.0);
					pending_mass = 0;
				}
				pending_open = true;
				pending_water = v.water_resistance;
				pending_ref = (double)v.ref_mass_kg;
			}
			else
			{
				sum += active_coefficient(v, v.mass_kg);
			}
			pending_mass += v.mass_kg;
		}
		if (pending_open)
		{
			sum += pending_water * pow(pending_mass / pending_ref, 2.0 / 3.0);
		}
		return sum;
	}

	// Land: leading value plus the model parameter times each trailing value.
	double coefficient = vehicles[0].air_resistance;
	for (int i = 1; i < count; i++)
	{
		coefficient += PROBE_TRAILING_DRAG_SHARE * vehicles[i].air_resistance;
	}
	return coefficient;
}

// A speed in metres per second as the engine's fixed-point type. The engine's
// solver may not use double or float; the harness converts its controlled
// inputs to the same fixed point so the force accessors see the same values.
static float32e8_t probe_speed_fixed(double speed)
{
	return float32e8_t((sint32)(speed * 1000.0), (sint32)1000);
}

// The effective low-speed force of one descriptor mode in kN, from the rated
// value and the gear and output ratios. The probe states the arithmetic itself
// so the display getter can be checked against it.
static double probe_effective_low_speed_force_kn(const vehicle_desc_t *desc, uint8 mode)
{
	const double gear = (double)desc->get_mode_gear(mode) / 64.0;
	const double force = (double)desc->get_mode_tractive_effort(mode);
	if (force != 0)
	{
		return force * gear * ((double)desc->get_mode_force_output_ratio(mode) / 64.0);
	}
	const double power = (double)desc->get_mode_power(mode) * gear
		* ((double)desc->get_mode_power_output_ratio(mode) / 64.0);
	return power / desc->get_power_force_ratio(mode).to_double();
}

// The net accelerating force of the convoy at a speed: the engine's force
// summary, which is the force law under test, less the harness's independent
// one resistance force at the same speed.
static double probe_water_net_force(convoi_t *cnv, double speed,
	double rolling_and_slope, double coefficient)
{
	const double thrust = cnv->get_force_summary(probe_speed_fixed(speed)).to_double();
	return thrust - (rolling_and_slope + coefficient * speed * speed);
}

// The maximum speed the convoy reaches with its installed effective power
// against the one force, capped at the descriptor design speed. The net force
// falls monotonically with speed for both the propeller and the constant-force
// law, so a bisection on the sign finds the equilibrium.
static double probe_water_max_speed(convoi_t *cnv, double design_speed,
	double rolling_and_slope, double coefficient)
{
	if (design_speed <= 0)
	{
		return 0;
	}
	if (probe_water_net_force(cnv, design_speed, rolling_and_slope, coefficient) >= 0)
	{
		return design_speed;
	}
	if (probe_water_net_force(cnv, 0, rolling_and_slope, coefficient) <= 0)
	{
		return 0;
	}
	double low = 0;
	double high = design_speed;
	for (int i = 0; i < 60; i++)
	{
		const double mid = 0.5 * (low + high);
		if (probe_water_net_force(cnv, mid, rolling_and_slope, coefficient) >= 0)
		{
			low = mid;
		}
		else
		{
			high = mid;
		}
	}
	return low;
}

// The equilibrium speed of the engine's own one force: the largest speed at or
// below the descriptor cap where the force summary covers the resistance. It
// uses the same accessors that convoy_t::calc_max_physical_speed() calls, so it
// tests the solver's search rather than a second force.
static double probe_force_balance_kmh(convoi_t *cnv, const weight_summary_t &weight, double cap_kmh)
{
	const double cap = cap_kmh / 3.6;
	if (cnv->get_force_summary(probe_speed_fixed(cap)).to_double()
		>= cnv->calc_resistance_force(weight, probe_speed_fixed(cap)).to_double())
	{
		return cap_kmh;
	}
	if (cnv->get_force_summary(probe_speed_fixed(0)).to_double()
		<= cnv->calc_resistance_force(weight, probe_speed_fixed(0)).to_double())
	{
		return 0;
	}
	double low = 0;
	double high = cap;
	for (int i = 0; i < 80; i++)
	{
		const double mid = 0.5 * (low + high);
		if (cnv->get_force_summary(probe_speed_fixed(mid)).to_double()
			>= cnv->calc_resistance_force(weight, probe_speed_fixed(mid)).to_double())
		{
			low = mid;
		}
		else
		{
			high = mid;
		}
	}
	return low * 3.6;
}

// Compare convoy_t::calc_max_physical_speed() with the equilibrium of the same
// force accessor. The solver returns whole km/h, so the comparison allows one
// km/h of quantisation.
static void probe_solver_check(probe_state_t *state, const probe_context_t &ctx,
	convoi_t *cnv, const weight_summary_t &weight, const char *check,
	const char *law, double cap_kmh, char *failure, size_t failure_size)
{
	const double equilibrium = probe_force_balance_kmh(cnv, weight, cap_kmh);
	const double solver = (double)cnv->calc_max_physical_speed(weight);
	char note[320];
	snprintf(note, sizeof(note),
		"%s; the solver and the independent equilibrium use the same force accessor. %s",
		law,
		equilibrium >= cap_kmh
			? "The descriptor speed binds at this load."
			: "The equilibrium is below the descriptor speed, so the check exercises the law below the cap.");
	check_number(state, ctx, check, equilibrium, solver, 1.0, 0,
		"abs 1 km/h (the solver returns whole km/h)", "km/h", note,
		failure, failure_size);
}

// The reference resistance force for a medium-derived specific consumption:
// the design's force law at the descriptor's reference mass and speed, for the
// engine vehicle alone. Used only when the pak does not store fuel_per_kwh.
static double reference_resistance_force(const probe_vehicle_t &v)
{
	const double mass = v.ref_mass_kg > 0 ? (double)v.ref_mass_kg : v.mass_kg;
	const double speed_ms = v.ref_speed_kmh / 3.6;
	const sint16 base = get_friction_of_waytype(v.waytype);
	const double cf = active_coefficient(v, mass);
	return PROBE_G * (v.rolling * mass + base * mass / 1000.0)
		+ cf * speed_ms * speed_ms;
}

// The kilogrammes in one whole fuel unit of a mode, from the engine type and the
// densities the harness installs. The harness states the factor itself so that
// the expected fuel mass does not come from
// vehicle_desc_t::get_fuel_unit_mass_ratio(), the function under test.
static bool probe_fuel_unit_kg(const vehicle_desc_t *desc, uint8 mode, double *kg_per_unit)
{
	*kg_per_unit = 0;
	if (mode >= desc->get_traction_mode_count())
	{
		return false;
	}
	switch (desc->get_mode_engine_type(mode))
	{
		case vehicle_desc_t::steam:
			// Grammes.
			*kg_per_unit = 1.0 / 1000.0;
			return true;

		case vehicle_desc_t::diesel:
		case vehicle_desc_t::petrol:
		case vehicle_desc_t::bio:
		case vehicle_desc_t::turbine:
		{
			// Millilitres at the declared grammes per litre: mL -> L (1e-3),
			// g -> kg (1e-3).
			const uint32 density = karte_t::get_fuel_density(desc->get_mode_engine_type(mode));
			if (density == 0)
			{
				return false;
			}
			*kg_per_unit = (double)density * 1e-6;
			return true;
		}

		default:
			// An energy unit carries no consumable fuel mass.
			return false;
	}
}

// The tank capacity in kilogrammes, from the descriptor range and reference
// burn, for the harness's decision whether a fuel check can run.
static double probe_tank_capacity_kg(const vehicle_desc_t *desc, uint8 mode)
{
	double kg_per_unit = 0;
	if (!probe_fuel_unit_kg(desc, mode, &kg_per_unit))
	{
		return 0;
	}
	return (double)desc->get_mode_range(mode) * (double)desc->get_reference_fuel_per_km(mode) * kg_per_unit;
}

// The fuel load for a known leg, computed by the harness from the descriptor,
// the settings and the mode's unit mass: trip fuel plus the percentage and time
// reserves, capped at the tank. This is the value a depot departure and a
// replenishment point must load for a vehicle that has less fuel than the leg.
static double probe_leg_load_kg(const vehicle_desc_t *desc, uint8 mode, uint64 leg_metres,
	const settings_t &settings, double kg_per_unit)
{
	const uint64 trip_milli = (uint64)desc->get_reference_fuel_per_km(mode) * leg_metres;
	const uint64 percent_milli = trip_milli * (uint64)settings.get_fuel_reserve_percent() / 100;
	const uint32 reserve_speed = settings.get_fuel_reserve_speed_kmh() != 0
		? settings.get_fuel_reserve_speed_kmh()
		: desc->get_mode_topspeed(mode);
	const uint64 time_milli = ((uint64)desc->get_reference_fuel_per_km(mode)
		* (uint64)reserve_speed * (uint64)settings.get_fuel_reserve_minutes() * 1000 + 30) / 60;
	const double load_kg = (double)(trip_milli + percent_milli + time_milli) * kg_per_unit / 1000.0;
	const double capacity_kg = probe_tank_capacity_kg(desc, mode);
	return load_kg < capacity_kg ? load_kg : capacity_kg;
}

struct probe_frame_t
{
	float32e8_t v_start;
	float32e8_t v_end;
	float32e8_t distance;
	float32e8_t seconds;
	float32e8_t work;
	float32e8_t resistance;
	float32e8_t mid_speed;
	bool braking;
	sint32 steps;
};

static void drive_frame(convoi_t *cnv, const settings_t &settings,
	int start_kmh, int target_kmh, probe_frame_t *frame)
{
	sint32 akt_speed = kmh_to_speed(start_kmh);
	cnv->set_akt_speed(akt_speed);
	float32e8_t akt_v = speed_to_v(akt_speed);
	frame->v_start = akt_v;
	sint32 sp_soll = 0;
	cnv->calc_move(settings, PROBE_DELTA_T, kmh_to_speed(target_kmh),
		100000000, 100000000, 100000000, akt_speed, sp_soll, akt_v);
	cnv->set_akt_speed(akt_speed);
	frame->v_end = akt_v;

	const convoi_t::fuel_step_t &step = cnv->get_fuel_step();
	frame->distance = step.distance;
	frame->seconds = step.seconds;
	frame->work = step.work;
	frame->resistance = step.resistance;
	frame->mid_speed = step.mid_speed;
	frame->braking = step.braking;

	const sint32 steps = (sint32)(settings.meters_to_steps(step.distance).to_double() + 0.5);
	frame->steps = steps > 0 ? steps : 0;
}

// Expected charge of one work-based vehicle for one movement frame, in the
// mode's fuel unit. The equation is one-force-design.md section 2.4:
//   charge = sfc * (positive work - regen * braking work)
// The auxiliary is charged per unit time by the convoy's sync step, not by the
// movement frame, so it is not part of this expectation.
static bool expected_vehicle_charge(const probe_vehicle_t &v,
	const convoi_t::fuel_step_t &step, double distance_share,
	double total_force_index, int supporters, double *charge,
	double *specific_consumption, char *skip_reason, size_t skip_size)
{
	*charge = 0;
	*specific_consumption = 0;
	if (!v.powered)
	{
		snprintf(skip_reason, skip_size, "vehicle supplies no traction");
		return false;
	}
	if (v.legacy)
	{
		snprintf(skip_reason, skip_size, "legacy fuel_per_km charge, outside the work equation");
		return false;
	}

	double sfc = 0;
	if (v.sfc != 0 && !(v.sfc == 1 && v.reference_burn != 0))
	{
		sfc = (double)v.sfc;
	}
	else
	{
		const double reference_force = reference_resistance_force(v);
		if (reference_force <= 0)
		{
			snprintf(skip_reason, skip_size, "medium charge has no positive reference resistance");
			return false;
		}
		sfc = (double)v.reference_burn * 3600.0 / reference_force;
	}
	*specific_consumption = sfc;

	const double work = step.work.to_double();
	const double positive_work = (!step.braking && work > 0) ? work : 0.0;
	const double braking_work = (step.braking && work < 0) ? -work : 0.0;
	const double regen = v.regen_percent / 100.0;

	double share = 0;
	if (supporters <= 1)
	{
		share = v.force_index_at_mid > 0 ? 1.0 : 0.0;
	}
	else if (total_force_index > 0)
	{
		share = (double)v.force_index_at_mid / (double)total_force_index;
	}

	double charge_work = positive_work - regen * braking_work;
	if (v.output_boundary)
	{
		if (v.transmission <= 0)
		{
			snprintf(skip_reason, skip_size, "output-boundary mode has no transmission");
			return false;
		}
		charge_work /= v.transmission;
	}
	*charge = distance_share * (sfc * share * charge_work / 3600000.0);
	return true;
}

static void destroy_probe_convoy(convoi_t *cnv)
{
	while (cnv->get_vehicle_count() > 0)
	{
		vehicle_t *v = cnv->remove_vehicle_at((uint16)(cnv->get_vehicle_count() - 1));
		if (v != NULL)
		{
			// The harness never places a vehicle on a tile; mark it so the
			// destructor does not try to remove it from the map.
			v->set_flag(obj_t::not_on_map);
			delete v;
		}
	}
	delete cnv;
}

// Round-trip the fuel-mass state through a real savegame stream at the build's
// Extended save revision and at revision 33. The stream is the engine's own
// loadsave_t, so the version guard in vehicle_t::rdwr_fuel_mass() is tested by
// the same conditional the game uses. A revision-33 file carries no fuel mass:
// it must load as zero and refuel at the next replenishment point.
static void run_fuel_save_round_trip(probe_state_t *state, const probe_context_t &ctx,
	vehicle_t *v, const vehicle_desc_t *desc, char *failure, size_t failure_size)
{
	const char *name = "physics-probe-fuel.dat";

	uint32 saved[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 saved_total = 0;
	for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
	{
		v->set_physics_probe_fuel_mass(mode, 111u * (uint32)(mode + 1));
		saved[mode] = v->get_physics_probe_fuel_mass(mode);
		saved_total += saved[mode];
	}

	bool written = false;
	{
		loadsave_t out;
		if (out.wr_open(name, loadsave_t::binary, 0, env_t::objfilename.c_str(),
				SAVEGAME_VER_NR, EXTENDED_VER_NR, EXTENDED_REVISION_NR) == loadsave_t::FILE_STATUS_OK)
		{
			v->rdwr_fuel_mass(&out);
			out.close();
			written = true;
		}
	}
	if (written)
	{
		loadsave_t in;
		if (in.rd_open(name) == loadsave_t::FILE_STATUS_OK)
		{
			check_number(state, ctx, "fuel_save_revision", (double)EX_SAVE_MINOR,
				(double)in.get_extended_revision(), 0, 0, "abs 0", "revision",
				"the harness writes at the build's Extended save revision",
				failure, failure_size);
			v->rdwr_fuel_mass(&in);
			in.close();
		}
		else
		{
			written = false;
		}
	}
	if (written)
	{
		for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
		{
			char check[48];
			snprintf(check, sizeof(check), "fuel_save/mode%u", mode);
			check_number(state, ctx, check, (double)saved[mode],
				(double)v->get_physics_probe_fuel_mass(mode), 0, 0, "abs 0 kg", "kg",
				"the mode's fuel mass written and read at the build's Extended save revision",
				failure, failure_size);
		}
		check_number(state, ctx, "fuel_save_mass",
			(double)(desc->get_weight() + saved_total), (double)v->get_total_weight(),
			0, 0, PROBE_TOL_MASS, "kg",
			"after the read, sum_weight is the descriptor tare plus the loaded fuel",
			failure, failure_size);
	}
	else
	{
		skip_check(state, ctx, "fuel_save", "the savegame stream could not be opened",
			"no temporary file could be written in the working directory");
	}

	// Revision 33: the fuel mass is not part of the stream, so a load leaves an
	// empty tank.
	written = false;
	{
		loadsave_t out;
		if (out.wr_open(name, loadsave_t::binary, 0, env_t::objfilename.c_str(),
				SAVEGAME_VER_NR, EXTENDED_VER_NR, ".33") == loadsave_t::FILE_STATUS_OK)
		{
			v->rdwr_fuel_mass(&out);
			out.close();
			written = true;
		}
	}
	if (written)
	{
		loadsave_t in;
		if (in.rd_open(name) == loadsave_t::FILE_STATUS_OK)
		{
			check_number(state, ctx, "fuel_save_old_revision", 33.0,
				(double)in.get_extended_revision(), 0, 0, "abs 0", "revision",
				"the harness writes a revision-33 target",
				failure, failure_size);
			v->rdwr_fuel_mass(&in);
			in.close();
			check_number(state, ctx, "fuel_save_old_mass",
				(double)desc->get_weight(), (double)v->get_total_weight(),
				0, 0, PROBE_TOL_MASS, "kg",
				"a revision-33 save loads an empty tank, so the mass is the tare",
				failure, failure_size);
		}
	}
	std::remove(name);
}

/*
 * The air phase checks: the one-off climb charge at the real cruise altitude,
 * the one-off ground charge, and the sector sum of cruise, climb and ground.
 *
 * The local pakset still holds the reference burns that were inverted with the
 * old visual-height climb and has no cruise altitude or ground distance, so the
 * checks use synthetic values: the cruise altitude and ground distance from
 * the air re-audit, and the reference burn recomputed for the real altitude.
 * The vehicle is set to its descriptor reference mass, so every mass ratio is
 * one and the charge is the reference burn times the kilometre-equivalent.
 */
static void run_air_phase_checks(probe_state_t *state, const probe_context_t &ctx,
	probe_vehicle_t &pv, const probe_air_sector_t &sector,
	char *failure, size_t failure_size)
{
	air_vehicle_t *airv = dynamic_cast<air_vehicle_t *>(pv.v);
	if (pv.mode == 0xFF || airv == NULL)
	{
		skip_check(state, ctx, "air_phase_charge", "one powered air mode is required",
			"the formation has no single active air traction mode");
		return;
	}

	// Set the live mass to the descriptor's reference mass. The fuel mass is a
	// harness input, so every mass ratio in the charges below is exactly one.
	for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
	{
		pv.v->set_physics_probe_fuel_mass(mode, 0);
	}
	const uint32 reference_mass = pv.desc->get_fuel_ref_weight_kg();
	pv.v->set_physics_probe_gross_mass(reference_mass);
	check_number(state, ctx, "air_reference_mass", (double)reference_mass,
		(double)pv.v->get_total_weight(), 0, 0, PROBE_TOL_MASS, "kg",
		"the harness sets the live mass to the descriptor fuel_ref_weight, so the charges below are at the reference condition",
		failure, failure_size);

	const uint32 stored_reference = pv.desc->get_reference_fuel_per_km(pv.mode);
	const double cruise_speed_ms = (double)pv.ref_speed_kmh / 3.6;
	const double g = PROBE_G;
	const double altitude_m = sector.altitude_m;
	const double ground_km = (double)sector.ground_fuel_km_tenths / 10.0;

	// The design's climb kilometre-equivalent: 0.65 * L/D * (h + v^2 / 2g) / 1000.
	// The turbine lift-to-drag ratio is 17 (air-reaudit section 3.1).
	const double climb_km_expected =
		0.65 * 17.0 * (altitude_m + cruise_speed_ms * cruise_speed_ms / (2.0 * g)) / 1000.0;

	// The reference burn recomputed for the real altitude. The published sector
	// burn in millilitres is kg/km / density * 1000, so 1250 mL/km at the
	// 0.800 kg/L jet-fuel density.
	const double published_ml = sector.published_kg_per_km * 1000.0 / sector.density_kg_per_litre
		* sector.sector_km;
	const double reference_recomputed = published_ml
		/ (sector.sector_km + climb_km_expected + ground_km);
	const uint32 reference = (uint32)(reference_recomputed + 0.5);

	// Climb charge. The engine helper is the charge the departing-to-flying
	// transition books; the independent expectation is the reference burn
	// times the climb kilometre-equivalent at a mass ratio of one.
	const double climb_charge = airv->get_climb_fuel_charge(pv.mode, reference,
		(uint32)altitude_m).to_double();
	check_number(state, ctx, "climb_charge", (double)reference * climb_km_expected,
		climb_charge, PROBE_CHARGE_ABS_TOL, PROBE_REL_TOL, PROBE_TOL_CHARGE, "fuel unit",
		"reference fuel_per_km * 0.65 * lift_to_drag * (h + v^2/2g) / 1000 at the reference mass",
		failure, failure_size);
	check_number(state, ctx, "climb_km_equivalent", climb_km_expected,
		climb_charge / (double)reference, 1e-6, PROBE_REL_TOL, "abs 1e-6 km + rel 1e-6", "km",
		"the climb charge divided by the reference burn: the real-altitude climb, not the old visual-height climb",
		failure, failure_size);

	// The old visual-height climb, for comparison. The fallback altitude is the
	// speed-derived level times TILE_HEIGHT_STEP.
	const int visual_level = min(30, max(5, (int)(pv.ref_speed_kmh / 33)));
	const double visual_altitude_m = (double)(visual_level * TILE_HEIGHT_STEP);
	const double visual_climb_km =
		0.65 * 17.0 * (visual_altitude_m + cruise_speed_ms * cruise_speed_ms / (2.0 * g)) / 1000.0;
	char visual_note[320];
	snprintf(visual_note, sizeof(visual_note),
		"%s at %d m visual height is %.2f km-equivalent; at the real %.0f m it is %.2f, and the charge uses the real value",
		sector.type, (int)visual_altitude_m, visual_climb_km, altitude_m, climb_km_expected);
	char visual_expected[64];
	snprintf(visual_expected, sizeof(visual_expected), "%.2f km (visual fallback)", visual_climb_km);
	skip_check(state, ctx, "climb_visual_fallback", visual_expected, visual_note);

	// Ground and taxi charge at the same reference mass.
	const double ground_charge = airv->get_ground_fuel_charge(pv.mode, reference,
		sector.ground_fuel_km_tenths).to_double();
	check_number(state, ctx, "ground_charge", (double)reference * ground_km,
		ground_charge, PROBE_CHARGE_ABS_TOL, PROBE_REL_TOL, PROBE_TOL_CHARGE, "fuel unit",
		"reference fuel_per_km * ground_fuel_km at the reference mass; this is the air re-audit's T term",
		failure, failure_size);
	check_number(state, ctx, "ground_km_equivalent", ground_km,
		ground_charge / (double)reference, 1e-6, PROBE_REL_TOL, "abs 1e-6 km + rel 1e-6", "km",
		"the ground charge divided by the reference burn equals ground_fuel_km",
		failure, failure_size);
	check_number(state, ctx, "ground_unset", 0,
		airv->get_ground_fuel_charge(pv.mode, reference, 0).to_double(),
		0, 0, "abs 0", "fuel unit",
		"a pak without ground_fuel_km charges no ground fuel",
		failure, failure_size);

	// The sector sum: cruise at the reference burn times the sector distance,
	// plus the one climb charge and the one ground charge, against the
	// published sector burn.
	const double cruise_charge = (double)reference * sector.sector_km;
	const double sector_charge = cruise_charge + climb_charge + ground_charge;
	check_number(state, ctx, "sector_sum", published_ml, sector_charge,
		PROBE_CHARGE_ABS_TOL, 1e-3, "abs 0.002 mL + rel 1e-3", "mL",
		"cruise + one climb + one ground charge at the recomputed reference burn reproduces the published sector burn",
		failure, failure_size);

	// Pakset actions. These are data, not engine, findings, so they are
	// reported without failing the engine check. The object value is the
	// recomputed reference burn scaled from the unrounded reference mass to the
	// whole-tonne mass the descriptor stores, as the audit's object row does.
	const double recomputed_object = reference_recomputed
		* (double)reference_mass / 1000.0 / sector.true_reference_mass_t;
	const double stored_sector = (double)stored_reference
		* (sector.sector_km + climb_km_expected + ground_km);
	char action[256];
	snprintf(action, sizeof(action),
		"%s: stored %u -> recomputed %.0f mL/km at the reference mass (%.0f as the .dat value at %u t)",
		sector.type, stored_reference, reference_recomputed, recomputed_object,
		reference_mass / 1000u);
	char action_note[512];
	snprintf(action_note, sizeof(action_note),
		"the audit inverted the stored value with the old visual-height climb (%d m); recompute it with the real %.0f m climb and the %.1f km ground term, then set ground_fuel_km=%u and cruise_altitude_meters=%u. With the stored value the sector charges %.0f mL, %.4f of the published %.0f mL. The local pakset is not edited by this probe.",
		(int)visual_altitude_m, altitude_m, ground_km, sector.ground_fuel_km_tenths, (uint32)altitude_m,
		stored_sector, stored_sector / published_ml, published_ml);
	skip_check(state, ctx, "air_fuel_per_km_pakset_action", action, action_note);

	char resistance_action[160];
	snprintf(resistance_action, sizeof(resistance_action),
		"%s: air_resistance=%.2f N/(m/s)^2 in the loaded descriptor",
		sector.type, pv.air_resistance);
	skip_check(state, ctx, "air_resistance_pakset_action", resistance_action,
		"the air re-audit records 43 declared air_resistance values and 187 air objects at the default 1.00; the pakset must declare the drag coefficient for every air type. The linear mass scaling is air_resistance * m / fuel_ref_weight.");
}

// Build the consist for one scenario. Returns false and names the missing
// object when the pakset lacks a named object.
static convoi_t *build_probe_convoy(karte_t *welt, const probe_case_t &c,
	char *missing, size_t missing_size)
{
	grund_t *ground = welt->lookup_kartenboden(koord(1, 1));
	if (ground == NULL)
	{
		for (sint16 y = 0; y < welt->get_size().y && ground == NULL; y++)
		{
			for (sint16 x = 0; x < welt->get_size().x && ground == NULL; x++)
			{
				ground = welt->lookup_kartenboden(koord(x, y));
			}
		}
	}
	if (ground == NULL)
	{
		snprintf(missing, missing_size, "no ground tile in the generated world");
		return NULL;
	}

	player_t *player = welt->get_player(0);
	if (player == NULL)
	{
		snprintf(missing, missing_size, "world has no player 0");
		return NULL;
	}

	convoi_t *cnv = new convoi_t(player);
	cnv->set_state(convoi_t::DRIVING);

	for (int s = 0; s < c.section_count; s++)
	{
		const vehicle_desc_t *desc = vehicle_builder_t::get_info(c.sections[s].name);
		if (desc == NULL)
		{
			snprintf(missing, missing_size, "%s", c.sections[s].name);
			destroy_probe_convoy(cnv);
			return NULL;
		}
		for (int n = 0; n < c.sections[s].count; n++)
		{
			vehicle_t *v = vehicle_builder_t::build(ground->get_pos(), player, NULL, desc);
			if (v == NULL || !cnv->add_vehicle(v))
			{
				snprintf(missing, missing_size, "%s", c.sections[s].name);
				if (v != NULL)
				{
					v->set_flag(obj_t::not_on_map);
					delete v;
				}
				destroy_probe_convoy(cnv);
				return NULL;
			}
		}
	}
	return cnv;
}

static void run_scenario(karte_t *welt, const probe_case_t &c, bool loaded,
	int gradient_per_mille, probe_phase_t phase, probe_state_t *state)
{
	probe_context_t ctx;
	ctx.scenario = NULL;
	ctx.formation = c.label;
	ctx.load = loaded ? "loaded" : "empty";
	ctx.phase = phase_name(phase);
	ctx.gradient_per_mille = gradient_per_mille;

	char scenario[96];
	snprintf(scenario, sizeof(scenario), "%s/%s/%s/%d",
		c.id, ctx.load, ctx.phase, gradient_per_mille);
	ctx.scenario = scenario;

	char missing[128] = "";
	convoi_t *cnv = build_probe_convoy(welt, c, missing, sizeof(missing));
	if (cnv == NULL)
	{
		skip_check(state, ctx, "object_available", missing,
			"a named pakset object is absent; only this scenario is skipped");
		printf("PHYSICS-PROBE: SKIP %s: %s\n", scenario, missing);
		state->scenarios_skipped++;
		return;
	}

	const vehicle_desc_t *front_desc = cnv->get_vehicle(0)->get_desc();
	const waytype_t waytype = front_desc->get_waytype();
	const sint16 base_friction = get_friction_of_waytype(waytype);

	// Select the active traction mode. All matrix formations are single-mode;
	// the harness has no way or route for select_traction_mode_for_way().
	vehicle_desc_t::engine_t mode_engine = front_desc->get_mode_engine_type(0);
	for (uint16 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		const vehicle_desc_t *d = cnv->get_vehicle(i)->get_desc();
		if (d->get_mode_power(0) > 0)
		{
			mode_engine = d->get_mode_engine_type(0);
			break;
		}
	}
	cnv->set_physics_probe_traction_mode(mode_engine);

	// Controlled state: mass and way friction. The mass is the descriptor's
	// tare for an empty consist and its maximum loading weight for a loaded
	// one, which is tare plus the descriptor's cargo capacity weight. Fuel
	// mass is not implemented yet (one-force-design section 2.1), so the
	// loaded mass contains no fuel term.
	const uint16 vehicle_count = cnv->get_vehicle_count();
	for (uint16 i = 0; i < vehicle_count; i++)
	{
		vehicle_t *v = cnv->get_vehicle(i);
		v->set_leading(i == 0);
		v->set_last(i + 1 == vehicle_count);
		v->set_physics_probe_friction((sint16)(base_friction + gradient_per_mille));
	}
	cnv->invalidate_vehicle_summary();
	cnv->invalidate_adverse_summary();
	cnv->invalidate_weight_summary();

	// Capture the independent inputs. The auxiliary is captured with the vehicle
	// on the ground: the standing rate is the rate the convoy's sync step charges
	// in every in-service state.
	probe_vehicle_t vehicles[64];
	if (vehicle_count > 64)
	{
		skip_check(state, ctx, "scenario_size", "at most 64 sections", "harness limit");
		destroy_probe_convoy(cnv);
		state->scenarios_skipped++;
		return;
	}
	const settings_t &settings = welt->get_settings();
	double total_mass = 0;
	double rolling_force = 0; // sum(rolling_resistance * mass), kg
	sint64 friction_mass_sum = 0; // sum(mass * current_friction), kg per mille
	double weight_sin = 0; // friction_mass_sum with the summary's integer rounding, kg
	bool any_work_based = false;
	for (uint16 i = 0; i < vehicle_count; i++)
	{
		probe_vehicle_t &pv = vehicles[i];
		vehicle_t *v = cnv->get_vehicle(i);
		const vehicle_desc_t *d = v->get_desc();
		pv.v = v;
		pv.desc = d;
		pv.waytype = d->get_waytype();
		pv.mode = d->get_mode_index(cnv->get_traction_mode());
		pv.fuel_model = d->get_fuel_model();
		pv.rolling = d->get_rolling_resistance().to_double();
		pv.friction_per_mille = (double)v->get_frictionfactor();
		pv.air_resistance = d->get_air_resistance().to_double();
		pv.water_resistance = d->get_water_resistance().to_double();
		pv.ref_mass_kg = d->get_fuel_ref_weight_kg();
		pv.ref_speed_kmh = pv.mode == 0xFF ? d->get_topspeed() : d->get_mode_topspeed(pv.mode);
		pv.sfc = pv.mode == 0xFF ? 0 : d->get_fuel_per_kwh(pv.mode);
		pv.reference_burn = pv.mode == 0xFF ? 0 : d->get_reference_fuel_per_km(pv.mode);
		pv.transmission = pv.mode == 0xFF ? 1.0 : d->get_transmission_factor(pv.mode).to_double();
		pv.output_boundary = pv.mode != 0xFF && d->is_specific_fuel_consumption_at_output(pv.mode);
		pv.regen_percent = pv.mode == 0xFF ? 0 : d->get_regen_braking_percent(pv.mode);
		pv.standing_aux_per_hour = pv.mode == 0xFF ? 0 : v->get_fuel_aux_rate(pv.mode).to_double();
		pv.powered = pv.mode != 0xFF && d->get_mode_power(pv.mode) > 0;

		// The fuel load is a harness input: a fixed load well inside the tank, or
		// half the tank for a small one, so that sum_weight and the burn can be
		// checked against values the harness chose rather than values read back
		// from the fuel state.
		pv.fuel_kg = 0;
		pv.kg_per_unit = 0;
		if (pv.mode != 0xFF && probe_fuel_unit_kg(d, pv.mode, &pv.kg_per_unit))
		{
			const double capacity = probe_tank_capacity_kg(d, pv.mode);
			if (capacity >= 2.0 * PROBE_FUEL_LOAD_KG)
			{
				pv.fuel_kg = PROBE_FUEL_LOAD_KG;
			}
			else if (capacity >= 100.0)
			{
				pv.fuel_kg = (uint32)(capacity / 2.0);
			}
			if (pv.fuel_kg > 0)
			{
				v->set_physics_probe_fuel_mass(pv.mode, pv.fuel_kg);
			}
		}
		pv.dry_kg = loaded ? d->get_max_loading_weight() : d->get_weight();
		v->set_physics_probe_gross_mass((uint32)pv.dry_kg);
		pv.mass_kg = (double)v->get_total_weight();

		// fuel_per_kwh == 1 with a non-zero fuel_per_km is the old pak's
		// sentinel for the medium-derived charge, not a measured specific
		// consumption.
		const bool old_sentinel = pv.sfc == 1 && pv.reference_burn != 0;
		pv.work_based = pv.powered && pv.sfc != 0 && !old_sentinel;
		pv.medium_derived = pv.powered && pv.reference_burn != 0 && (pv.sfc == 0 || old_sentinel);
		pv.legacy = pv.powered && pv.sfc == 0 && pv.reference_burn == 0;
		pv.force_index_at_mid = 0;

		total_mass += pv.dry_kg + (double)pv.fuel_kg;
		rolling_force += pv.rolling * pv.mass_kg;
		friction_mass_sum += (sint64)v->get_total_weight() * (sint64)v->get_frictionfactor();
		if (pv.work_based || pv.medium_derived)
		{
			any_work_based = true;
		}
	}
	// convoi_t::update_weight_summary rounds the consist total once:
	// weight_sin = (sum(mass * current_friction) + 500) / 1000.
	weight_sin = (double)((friction_mass_sum + 500) / 1000);

	if (c.flying)
	{
		for (uint16 i = 0; i < vehicle_count; i++)
		{
			air_vehicle_t *air = dynamic_cast<air_vehicle_t *>(cnv->get_vehicle(i));
			if (air != NULL)
			{
				air->set_event_index(air_vehicle_t::flying, 0, 0, 0);
			}
		}
	}

	const weight_summary_t &weight = cnv->get_weight_summary();
	const adverse_summary_t &adverse = cnv->get_adverse_summary();

	char failure[256] = "";
	const int pass_before = state->checks_pass;
	const int fail_before = state->checks_fail;
	const int skip_before = state->checks_skip;

	// Mass identity: descriptor tare or loaded mass plus the harness's fuel load
	// against the summary the movement and the charge read. The charge reads
	// no mass directly: it reads fuel_step.work, computed from this summary;
	// the work check below pins the mass embedded in the charge to this value.
	check_number(state, ctx, "mass", total_mass, (double)weight.weight,
		0, 0, PROBE_TOL_MASS, "kg",
		"sum of the descriptor tare or loaded mass and the harness's fuel load, so the fuel mass is part of "
		"the one live mass. The charge reads no mass directly: it reads fuel_step.work, computed from this "
		"summary; the work check pins the mass embedded in the charge to this value",
		failure, sizeof(failure));

	// Rolling identity: mass-weighted sum of the descriptor coefficients
	// against adverse.fr applied to weight_cos.
	check_number(state, ctx, "rolling_force",
		PROBE_G * rolling_force,
		PROBE_G * adverse.fr.to_double() * weight.weight_cos.to_double(),
		PROBE_FORCE_ABS_TOL_N, PROBE_REL_TOL, PROBE_TOL_FORCE, "N",
		"mass-weighted sum of rolling_resistance versus adverse.fr * weight_cos",
		failure, sizeof(failure));

	// The way base has one owner, get_friction_of_waytype; it is not copied
	// into the fuel layer. Its presence in weight_sin is checked by
	// friction_sum below, which asserts the whole rolling, base and gradient
	// accumulator.
	check_number(state, ctx, "friction_sum",
		weight_sin, weight.weight_sin.to_double(),
		0, 0, "abs 0 kg (the summary's integer rule)", "kg",
		"((sum(mass * current_friction)) + 500) / 1000; current_friction contains base + grade + curve",
		failure, sizeof(failure));

	// Drag identity: the design's per-vehicle active coefficient and consist
	// aggregation against adverse.cf.
	const double expected_cf = consist_drag_coefficient(vehicles, vehicle_count,
		waytype, total_mass);
	check_number(state, ctx, "drag_coefficient",
		expected_cf, adverse.cf.to_double(),
		PROBE_COEFF_ABS_TOL, PROBE_REL_TOL, PROBE_TOL_COEFF, "N/(m/s)^2",
		"active coefficient per vehicle and the design's consist aggregation",
		failure, sizeof(failure));

	// Standing auxiliary: a vehicle that does not move still pays its
	// time-based auxiliary through vehicle_t::charge_standing_aux(), the path the
	// convoy's sync step uses, and nothing else.
	{
		int engine_index = -1;
		for (uint16 i = 0; i < vehicle_count; i++)
		{
			if (vehicles[i].powered)
			{
				engine_index = i;
				break;
			}
		}
		if (engine_index >= 0 && vehicles[engine_index].standing_aux_per_hour > 0)
		{
			// The time the convoy's sync step would charge for one harness frame.
			const float32e8_t seconds = settings.ticks_to_seconds(PROBE_DELTA_T);
			const double before = vehicles[engine_index].v->get_physics_probe_fuel_charge().to_double();
			vehicles[engine_index].v->charge_standing_aux(seconds);
			const double observed = vehicles[engine_index].v->get_physics_probe_fuel_charge().to_double() - before;
			const double expected = vehicles[engine_index].standing_aux_per_hour
				* seconds.to_double() / 3600.0;
			check_number(state, ctx, "standing_auxiliary", expected, observed,
				PROBE_CHARGE_ABS_TOL, PROBE_REL_TOL, PROBE_TOL_CHARGE, "fuel unit",
				"a vehicle standing for one frame charges aux * time through charge_standing_aux() and nothing else",
				failure, sizeof(failure));
		}
		else
		{
			skip_check(state, ctx, "standing_auxiliary", "auxiliary rate is zero",
				"the formation has no measured aux_fuel_per_hour to check");
		}
	}

	// Drive one frame at the scenario's phase.
	const int limit_kmh = min(c.speed_kmh,
		speed_to_kmh(cnv->get_vehicle_summary().max_sim_speed));
	int start_kmh = limit_kmh;
	int target_kmh = limit_kmh;
	switch (phase)
	{
		case probe_accelerating:
			start_kmh = max(1, (limit_kmh * 3) / 4);
			target_kmh = limit_kmh;
			break;
		case probe_cruising:
			start_kmh = limit_kmh;
			target_kmh = limit_kmh;
			break;
		case probe_braking:
			start_kmh = limit_kmh;
			target_kmh = max(1, (limit_kmh * 2) / 3);
			break;
	}

	probe_frame_t frame;
	drive_frame(cnv, settings, start_kmh, target_kmh, &frame);

	// The force the movement stored for the step and the independent force at
	// the frame's midpoint speed. The midpoint is the mean of the speeds the
	// harness set and the movement returned, not fuel_step_t::mid_speed.
	const double v_start = frame.v_start.to_double();
	const double v_end = frame.v_end.to_double();
	const double v_mid = 0.5 * (v_start + v_end);
	const double expected_resistance = PROBE_G * (rolling_force + weight_sin)
		+ expected_cf * v_mid * v_mid;
	char force_note[256];
	snprintf(force_note, sizeof(force_note),
		"R = g*(fr*m + base*m + grade*m + curve*m) + cf*v^2 at the step midpoint; "
		"v %.3f -> %.3f m/s, mid %.3f m/s, distance %.3f m, %.3f s, %d steps, braking %d",
		v_start, v_end, v_mid, frame.distance.to_double(),
		frame.seconds.to_double(), frame.steps, frame.braking ? 1 : 0);
	check_number(state, ctx, "force", expected_resistance,
		frame.resistance.to_double(),
		PROBE_FORCE_ABS_TOL_N, PROBE_REL_TOL, PROBE_TOL_FORCE, "N",
		force_note, failure, sizeof(failure));

	// Water design-speed test. For each powered water vehicle, solve the one
	// force's thrust law against the one resistance force at the loaded mass,
	// and compare the maximum speed the installed effective power reaches with
	// the descriptor speed. This is a movement test: it reads no fuel quantity.
	// The test runs once per water formation, on the loaded level accelerating
	// scenario, so every powered object in the matrix is reported once.
	if (waytype == water_wt && loaded && gradient_per_mille == 0 && phase == probe_accelerating)
	{
		const double rolling_and_slope = PROBE_G * (rolling_force + weight_sin);
		bool physical_hull = false;
		for (uint16 i = 0; i < vehicle_count; i++)
		{
			physical_hull = physical_hull || vehicles[i].water_resistance > 0;
		}
		for (uint16 i = 0; i < vehicle_count; i++)
		{
			const probe_vehicle_t &pv = vehicles[i];
			if (!pv.powered || pv.mode == 0xFF)
			{
				continue;
			}
			const uint32 coded_kmh = pv.desc->get_mode_topspeed(pv.mode);
			if (coded_kmh == 0)
			{
				char check[64];
				snprintf(check, sizeof(check), "design_speed/%s", pv.desc->get_name());
				skip_check(state, ctx, check, "the descriptor declares no design speed",
					"the design-speed test has no coded speed to compare with");
				continue;
			}
			const double design_speed = coded_kmh / 3.6;
			const double model_speed = probe_water_max_speed(cnv, design_speed,
				rolling_and_slope, expected_cf);
			const double ratio = model_speed / design_speed;
			char check[64];
			snprintf(check, sizeof(check), "design_speed/%s", pv.desc->get_name());
			// 448: the compatibility-fallback sentence below is 270 characters and the
			// numeric prefix can exceed 70; the MSVC debug CRT asserts when snprintf
			// truncates, so the buffer must be wider than the longest message.
			char note[448];
			snprintf(note, sizeof(note),
				"coded %.1f km/h, model max %.1f km/h, model/coded %.3f. %s",
				(double)coded_kmh, model_speed * 3.6, ratio,
				physical_hull
					? "The consist carries water_resistance, so the test uses the physical hull coefficient."
					: "The pakset declares no water_resistance for this consist: the test uses the compatibility air_resistance fallback, so it is not a physical hull test. The pakset data gate must supply water_resistance for every displacement hull and air_resistance for every hovercraft.");
			check_number(state, ctx, check, (double)coded_kmh, model_speed * 3.6,
				0.05, 0, "model maximum >= descriptor speed; abs 0.05 km/h", "km/h",
				note, failure, sizeof(failure));

			// Display and filter getter: it must report the effective low-speed
			// force, not a rated value. Movement reads the force table built in
			// loaded(), so this check is about the displayed value only.
			char effort_check[64];
			snprintf(effort_check, sizeof(effort_check), "tractive_effort/%s", pv.desc->get_name());
			check_number(state, ctx, effort_check,
				probe_effective_low_speed_force_kn(pv.desc, pv.mode),
				(double)pv.desc->get_tractive_effort(pv.mode),
				0.5, 0, "abs 0.5 kN (the getter returns whole kN)", "kN",
				"effective low-speed force from the gear, power_output_ratio and force_output_ratio; the movement table is built separately in loaded()",
				failure, sizeof(failure));
		}

		// Solver check: the maximum-speed solver must return the equilibrium of
		// the same force accessor, not a constant-power cubic. The natural load
		// check uses the consist's own weight summary; the forced-gradient checks
		// below bring each law's equilibrium under the descriptor cap so the
		// solver exercises the law itself.
		uint16 first_powered = 0xFFFF;
		for (uint16 i = 0; i < vehicle_count; i++)
		{
			if (vehicles[i].powered && vehicles[i].mode != 0xFF)
			{
				first_powered = i;
				break;
			}
		}
		if (first_powered != 0xFFFF)
		{
			const probe_vehicle_t &pv = vehicles[first_powered];
			char check[64];
			snprintf(check, sizeof(check), "solver/%s", pv.desc->get_name());
			probe_solver_check(state, ctx, cnv, weight, check,
				"natural load at the actual descriptor cap",
				(double)cnv->get_vehicle_summary().max_speed, failure, sizeof(failure));
		}
		if (strcmp(c.id, "water-hull") == 0 && vehicle_count == 1)
		{
			// A propeller craft below its descriptor cap: the 30-per-mille
			// gradient raises the resistance so the equilibrium falls on the
			// constant-power branch, just below the cap.
			weight_summary_t forced((sint32)total_mass, 30);
			char check[64];
			snprintf(check, sizeof(check), "solver_force_law/%s", vehicles[0].desc->get_name());
			probe_solver_check(state, ctx, cnv, forced, check,
				"propeller craft at a 30-per-mille gradient",
				(double)cnv->get_vehicle_summary().max_speed, failure, sizeof(failure));
		}
		else if (strcmp(c.id, "water-hovercraft") == 0 && vehicle_count == 1)
		{
			// A constant-force craft below its descriptor cap: the 40-per-mille
			// gradient raises the resistance so the quadratic equilibrium falls
			// below the cap.
			weight_summary_t forced((sint32)total_mass, 40);
			char check[64];
			snprintf(check, sizeof(check), "solver_force_law/%s", vehicles[0].desc->get_name());
			probe_solver_check(state, ctx, cnv, forced, check,
				"constant-force craft at a 40-per-mille gradient",
				(double)cnv->get_vehicle_summary().max_speed, failure, sizeof(failure));
		}
	}

	// Work identity: dKE + R * distance against fuel_step_t::work.
	const double expected_work = 0.5 * total_mass * (v_end * v_end - v_start * v_start)
		+ expected_resistance * frame.distance.to_double();
	if (any_work_based)
	{
		check_number(state, ctx, "work", expected_work, frame.work.to_double(),
			PROBE_WORK_ABS_TOL_J, PROBE_REL_TOL, PROBE_TOL_WORK, "J",
			"dKE + R*distance; this also pins the mass the charge's work was computed from",
			failure, sizeof(failure));
	}
	else
	{
		skip_check(state, ctx, "work", "no work-based fuel model",
			"the consist uses the legacy charge, which has no work quantity");
	}

	// Midpoint speed used by the charge's traction-share selection. The engine
	// interpolates between whole metres per second.
	const float32e8_t share_speed = frame.mid_speed;
	sint64 total_force_index = 0;
	int supporters = 0;
	for (uint16 i = 0; i < vehicle_count; i++)
	{
		if (vehicles[i].powered)
		{
			vehicles[i].force_index_at_mid =
				(sint64)vehicles[i].desc->get_effective_force_index_for_engine(share_speed, cnv->get_traction_mode());
			total_force_index += vehicles[i].force_index_at_mid;
			supporters++;
		}
		else
		{
			vehicles[i].force_index_at_mid = 0;
		}
	}

	// Share identity: every powered vehicle's share of the available force,
	// and the sum of those shares.
	double share_sum_expected = 0;
	double share_sum_observed = 0;
	for (uint16 i = 0; i < vehicle_count; i++)
	{
		if (!vehicles[i].powered)
		{
			continue;
		}
		double expected_share = 0;
		if (supporters <= 1)
		{
			expected_share = vehicles[i].force_index_at_mid > 0 ? 1.0 : 0.0;
		}
		else if (total_force_index > 0)
		{
			expected_share = (double)vehicles[i].force_index_at_mid / (double)total_force_index;
		}
		const double observed_share = cnv->get_fuel_traction_share(*vehicles[i].v).to_double();
		share_sum_expected += expected_share;
		share_sum_observed += observed_share;
		char check[64];
		snprintf(check, sizeof(check), "share/%s", vehicles[i].desc->get_name());
		check_number(state, ctx, check, expected_share, observed_share,
			PROBE_SHARE_ABS_TOL, PROBE_REL_TOL, PROBE_TOL_SHARE, "fraction",
			"own effective force index / the consist total at the step midpoint",
			failure, sizeof(failure));
	}
	if (supporters > 0)
	{
		check_number(state, ctx, "share_sum", share_sum_expected, share_sum_observed,
			PROBE_SHARE_ABS_TOL, PROBE_REL_TOL, "abs 1e-3", "fraction",
			"per-vehicle traction shares must sum to one",
			failure, sizeof(failure));
	}

	// Charge identity. The observed value is the booked fuel plus the carried
	// thousandth remainder, so the comparison is to the last booked unit.
	const double step_distance_in_steps = settings.meters_to_steps(frame.distance).to_double();
	const double distance_share = step_distance_in_steps > 0
		? (double)frame.steps / step_distance_in_steps
		: 0.0;

	double expected_sum = 0;
	double observed_sum = 0;
	bool any_charge_checked = false;
	bool any_legacy_engine = false;
	// The per-vehicle charge before this frame, so each observation is the
	// frame's own charge and excludes any auxiliary booked before it.
	double charge_before[64];
	for (uint16 i = 0; i < vehicle_count; i++)
	{
		charge_before[i] = vehicles[i].v->get_physics_probe_fuel_charge().to_double();
	}
	for (uint16 i = 0; i < vehicle_count && frame.steps > 0; i++)
	{
		probe_vehicle_t &pv = vehicles[i];
		if (!pv.powered)
		{
			continue;
		}
		char skip_reason[96];
		double expected = 0;
		double sfc = 0;
		if (!expected_vehicle_charge(pv, cnv->get_fuel_step(), distance_share,
				(double)total_force_index, supporters, &expected, &sfc,
				skip_reason, sizeof(skip_reason)))
		{
			if (pv.legacy)
			{
				any_legacy_engine = true;
			}
			char check[64];
			snprintf(check, sizeof(check), "charge/%s", pv.desc->get_name());
			skip_check(state, ctx, check, skip_reason,
				"this vehicle's charge is outside the work-based equation");
			continue;
		}

		// Charge the frame through the same entry point the engine uses.
		pv.v->consume_fuel(frame.steps);
		const double observed = pv.v->get_physics_probe_fuel_charge().to_double() - charge_before[i];

		char check[64];
		snprintf(check, sizeof(check), "charge/%s", pv.desc->get_name());
		check_number(state, ctx, check, expected, observed,
			PROBE_CHARGE_ABS_TOL, PROBE_REL_TOL, PROBE_TOL_CHARGE, "fuel unit",
			"sfc * (positive work - regen * braking work); the auxiliary is not part of the movement frame",
			failure, sizeof(failure));
		expected_sum += expected;
		observed_sum += observed;
		any_charge_checked = true;
	}
	if (supporters > 0)
	{
		if (frame.steps == 0)
		{
			skip_check(state, ctx, "charge_sum", "the frame drove no whole vehicle step",
				"the engine charges only whole steps; the harness frame is too short");
		}
		else if (any_charge_checked && !any_legacy_engine)
		{
			check_number(state, ctx, "charge_sum", expected_sum, observed_sum,
				PROBE_CHARGE_ABS_TOL * 2, PROBE_REL_TOL, PROBE_TOL_CHARGE, "fuel unit",
				"sum of the per-vehicle booked charges",
				failure, sizeof(failure));
		}
		else
		{
			skip_check(state, ctx, "charge_sum", "legacy charge present",
				"the sum is not comparable because a vehicle uses the legacy charge");
		}
	}

	// Sign identity: a braking frame's regenerative credit is carried into the
	// following frame, not lost. The check compares the cumulative booked
	// charge over a braking frame and an accelerating frame with the cumulative
	// expected charge; a lost credit shows up as an excess in the second frame.
	if (phase == probe_braking && frame.braking)
	{
		int engine_index = -1;
		for (uint16 i = 0; i < vehicle_count; i++)
		{
			if (vehicles[i].powered && vehicles[i].regen_percent > 0)
			{
				engine_index = i;
				break;
			}
		}
		if (engine_index < 0)
		{
			skip_check(state, ctx, "sign_credit", "no powered vehicle regenerates",
				"the formation has no regenerative brake");
		}
		else if (supporters != 1 || !(vehicles[engine_index].work_based || vehicles[engine_index].medium_derived)
			|| frame.steps == 0)
		{
			skip_check(state, ctx, "sign_credit",
				"one powered, work-based vehicle is required",
				"the cumulative credit cannot be attributed in this formation");
		}
		else
		{
			double brake_expected = 0;
			double brake_sfc = 0;
			char brake_reason[96];
			const bool brake_ok = expected_vehicle_charge(vehicles[engine_index],
				cnv->get_fuel_step(), distance_share, (double)total_force_index,
				supporters, &brake_expected, &brake_sfc, brake_reason, sizeof(brake_reason));

			const int speed_after = speed_to_kmh(cnv->get_akt_speed());
			probe_frame_t second;
			drive_frame(cnv, settings, max(1, speed_after), limit_kmh, &second);
			const double second_distance_steps = settings.meters_to_steps(second.distance).to_double();
			const double second_share = second_distance_steps > 0
				? (double)second.steps / second_distance_steps
				: 0.0;

			const float32e8_t second_speed = second.mid_speed;
			sint64 second_total = 0;
			int second_supporters = 0;
			for (uint16 i = 0; i < vehicle_count; i++)
			{
				if (vehicles[i].powered)
				{
					vehicles[i].force_index_at_mid =
						(sint64)vehicles[i].desc->get_effective_force_index_for_engine(second_speed, cnv->get_traction_mode());
					second_total += vehicles[i].force_index_at_mid;
					second_supporters++;
				}
			}

			double second_expected = 0;
			double second_sfc = 0;
			char second_reason[96];
			const bool second_ok = expected_vehicle_charge(vehicles[engine_index],
				cnv->get_fuel_step(), second_share, (double)second_total,
				second_supporters, &second_expected, &second_sfc, second_reason,
				sizeof(second_reason));

			// Charge the second frame through the same entry point as the first.
			vehicles[engine_index].v->consume_fuel(second.steps);

			if (brake_ok && second_ok && second.steps > 0
				&& brake_expected < -PROBE_CHARGE_ABS_TOL)
			{
				const double observed =
					vehicles[engine_index].v->get_physics_probe_fuel_charge().to_double()
					- charge_before[engine_index];
				check_number(state, ctx, "sign_credit",
					brake_expected + second_expected, observed,
					PROBE_CHARGE_ABS_TOL * 2, PROBE_REL_TOL, PROBE_TOL_CHARGE, "fuel unit",
					"cumulative charge over a regenerative braking frame and the next accelerating frame",
					failure, sizeof(failure));
			}
			else
			{
				skip_check(state, ctx, "sign_credit",
					"no negative braking charge to carry",
					"the braking frame produced no regenerative credit");
			}
		}
	}

	// Fuel mass and burn. The mass identity above already includes the harness's
	// fuel load. Here the load is reset to its known value and a time-based
	// charge is booked, so the fall in the fuel mass and in sum_weight can be
	// compared with the fuel the charge consumed, and the tank floor can be
	// reached deliberately.
	{
		int fuel_index = -1;
		for (uint16 i = 0; i < vehicle_count; i++)
		{
			if (vehicles[i].fuel_kg > 0 && vehicles[i].kg_per_unit > 0)
			{
				fuel_index = i;
				break;
			}
		}
		if (fuel_index < 0)
		{
			skip_check(state, ctx, "fuel_mass_sum",
				"no mode with a finite tank and a declared fuel density",
				"the fuel mass is zero for every mode of this formation");
		}
		else
		{
			probe_vehicle_t &pv = vehicles[fuel_index];
			pv.v->set_physics_probe_fuel_mass(pv.mode, pv.fuel_kg);
			const double dry = (double)pv.dry_kg;
			const double sum_before = (double)pv.v->get_total_weight();
			check_number(state, ctx, "fuel_mass_sum",
				dry + (double)pv.fuel_kg, sum_before, 0, 0, PROBE_TOL_MASS, "kg",
				"sum_weight is the dry mass plus the mode's fuel mass",
				failure, sizeof(failure));

			if (pv.standing_aux_per_hour > 0)
			{
				const double before = pv.v->get_physics_probe_fuel_charge().to_double();
				pv.v->charge_standing_aux(float32e8_t((uint32)PROBE_STANDING_SECONDS));
				const double charge = pv.v->get_physics_probe_fuel_charge().to_double() - before;
				const double expected_charge = pv.standing_aux_per_hour
					* PROBE_STANDING_SECONDS / 3600.0;
				check_number(state, ctx, "fuel_burn_charge", expected_charge, charge,
					PROBE_CHARGE_ABS_TOL, PROBE_REL_TOL, PROBE_TOL_CHARGE, "fuel unit",
					"one hour at the explicit auxiliary rate, booked through add_fuel_remainder()",
					failure, sizeof(failure));

				const double expected_drop = charge * pv.kg_per_unit;
				check_number(state, ctx, "fuel_burn", expected_drop,
					sum_before - (double)pv.v->get_total_weight(),
					1.0, PROBE_REL_TOL, "abs 1 kg (the mass state is whole kilogrammes) + rel 1e-6", "kg",
					"the fuel mass and sum_weight fall by the kilogrammes the charge consumed",
					failure, sizeof(failure));

				// Empty the tank with a charge long enough to exceed the load.
				const double rate_kg_per_hour = pv.standing_aux_per_hour * pv.kg_per_unit;
				const double hours = rate_kg_per_hour > 0
					? (double)pv.fuel_kg / rate_kg_per_hour + 1.0
					: 0;
				pv.v->charge_standing_aux(float32e8_t((uint32)(hours * 3600.0)));
				check_number(state, ctx, "tank_floor", 0,
					(double)pv.v->get_physics_probe_fuel_mass(pv.mode), 0, 0, "abs 0 kg", "kg",
					"the fuel mass clamps at zero and never goes negative",
					failure, sizeof(failure));
				check_number(state, ctx, "tank_floor_mass", dry,
					(double)pv.v->get_total_weight(), 0, 0, PROBE_TOL_MASS, "kg",
					"an empty tank leaves sum_weight at the dry mass",
					failure, sizeof(failure));
			}
			else
			{
				skip_check(state, ctx, "fuel_burn",
					"the mode has no explicit aux_fuel_per_hour",
					"the burn check needs an auxiliary rate to burn the load");
			}

			// Refuelling rules. vehicle_t::refuel_for_leg() is the helper that
			// convoi_t::start() calls for a scheduled depot departure and
			// convoi_t::complete_replenishment() calls at a replenishment point,
			// so these three checks pin the load that both paths use.
			{
				const uint64 leg_metres = 200000; // 200 km
				const double leg_kg = probe_leg_load_kg(pv.desc, pv.mode, leg_metres,
					settings, pv.kg_per_unit);
				const double capacity_kg = probe_tank_capacity_kg(pv.desc, pv.mode);

				// A vehicle as built carries no fuel; a scheduled depot departure
				// must load the first leg, not a full tank.
				pv.v->set_physics_probe_fuel_mass(pv.mode, 0);
				pv.v->refuel_for_leg(leg_metres, true);
				check_number(state, ctx, "refuel_leg_load", leg_kg,
					(double)pv.v->get_physics_probe_fuel_mass(pv.mode),
					1.0, PROBE_REL_TOL, "abs 1 kg (whole-kilogramme state) + rel 1e-6", "kg",
					"a vehicle with less fuel than the next leg needs loads the leg plus the reserves, not the full tank; "
					"this is the load convoi_t::start() applies at a scheduled depot departure",
					failure, sizeof(failure));

				const uint32 excess = leg_kg + 100.0 < capacity_kg
					? (uint32)(leg_kg + 100.0)
					: (uint32)capacity_kg;
				pv.v->set_physics_probe_fuel_mass(pv.mode, excess);
				pv.v->refuel_for_leg(leg_metres, true);
				check_number(state, ctx, "refuel_top_up", (double)excess,
					(double)pv.v->get_physics_probe_fuel_mass(pv.mode), 0, 0, PROBE_TOL_MASS, "kg",
					"fuel already aboard above the leg requirement is retained; refuelling never reduces the tank",
					failure, sizeof(failure));

				pv.v->refuel_for_leg(200000000, true); // 200,000 km, longer than any tank
				check_number(state, ctx, "refuel_capacity_clamp", capacity_kg,
					(double)pv.v->get_physics_probe_fuel_mass(pv.mode),
					1.0, PROBE_REL_TOL, "abs 1 kg (whole-kilogramme state) + rel 1e-6", "kg",
					"a leg longer than the tank fills to the tank capacity and no further",
					failure, sizeof(failure));
			}

			// The first leg at a depot departure adds the depot-to-first-entry
			// distance, which the schedule walk from the current entry omits.
			// The probe has no depot or halt, so it checks the distance rule the
			// addition uses: the Expanded Sequence straight-line distance
			// converted with the metres-per-tile setting, and zero when the
			// first entry is the departure point itself.
			if (!state->depot_leg_check_done)
			{
				state->depot_leg_check_done = true;
				const koord3d from = pv.v->get_pos();
				const sint16 probe_x = from.x + 10 < welt->get_size().x ? from.x + 10 : from.x - 10;
				const grund_t *to_ground = welt->lookup_kartenboden(koord(probe_x, from.y));
				if (to_ground != NULL && to_ground->get_pos().get_2d() != from.get_2d())
				{
					const koord3d to = to_ground->get_pos();
					const double expected_metres = (double)shortest_distance(from.get_2d(), to.get_2d())
						* (double)settings.get_meters_per_tile();
					check_number(state, ctx, "depot_first_leg_distance", expected_metres,
						(double)convoi_t::schedule_leg_metres(from, to), 0, 0,
						"abs 0 m (integers)", "m",
						"the depot-to-first-entry leg uses the Expanded Sequence convention: "
						"shortest_distance between the positions times the metres-per-tile setting",
						failure, sizeof(failure));
					check_number(state, ctx, "depot_first_leg_same_tile", 0,
						(double)convoi_t::schedule_leg_metres(from, from), 0, 0,
						"abs 0 m", "m",
						"when the first schedule entry is the depot itself the addition is zero",
						failure, sizeof(failure));
				}
			}

			if (!state->fuel_round_trip_done)
			{
				state->fuel_round_trip_done = true;
				run_fuel_save_round_trip(state, ctx, pv.v, pv.desc, failure, sizeof(failure));
			}
		}
	}

	// The air phase charges: one climb, one ground charge and the sector sum.
	// They are the same for every frame phase, so they run once per air
	// formation, on the loaded level cruising scenario.
	if (c.flying && loaded && gradient_per_mille == 0 && phase == probe_cruising)
	{
		const probe_air_sector_t *sector = probe_air_sector_for(c.id);
		if (sector != NULL && vehicle_count > 0)
		{
			run_air_phase_checks(state, ctx, vehicles[0], *sector, failure, sizeof(failure));
		}
	}

	destroy_probe_convoy(cnv);
	state->scenarios_run++;

	const int scenario_pass = state->checks_pass - pass_before;
	const int scenario_fail = state->checks_fail - fail_before;
	const int scenario_skip = state->checks_skip - skip_before;
	if (scenario_fail == 0)
	{
		printf("PHYSICS-PROBE: PASS %s (%d checks, %d skipped)\n",
			scenario, scenario_pass, scenario_skip);
	}
	else
	{
		printf("PHYSICS-PROBE: FAIL %s (%d passed, %d failed, %d skipped): %s\n",
			scenario, scenario_pass, scenario_fail, scenario_skip, failure);
	}
	fflush(stdout);
}

} // namespace

int run_physics_probe(karte_t *welt)
{
	probe_state_t state;
	state.csv = fopen("physics-probe.csv", "w");
	state.checks_pass = 0;
	state.checks_fail = 0;
	state.checks_skip = 0;
	state.scenarios_run = 0;
	state.scenarios_skipped = 0;
	state.fuel_round_trip_done = false;
	state.depot_leg_check_done = false;

	// The harness installs its own densities for the volume fuels, so the fuel
	// mass checks do not depend on whether the pakset under test declares them.
	// The values are the design note's stated densities for these products.
	// Steam is a mass unit and needs no density; an energy unit carries no
	// consumable mass.
	const uint8 density_types[3] = {vehicle_desc_t::diesel, vehicle_desc_t::petrol, vehicle_desc_t::turbine};
	const uint16 density_values[3] = {840, 745, 800};
	uint16 previous_density[3];
	for (int i = 0; i < 3; i++)
	{
		previous_density[i] = (uint16)karte_t::get_fuel_density(density_types[i]);
		karte_t::set_fuel_density_for_probe(density_types[i], density_values[i]);
	}

	if (state.csv != NULL)
	{
		fprintf(state.csv,
			"scenario,formation,load,phase,gradient_per_mille,check,expected,observed,"
			"tolerance,unit,result,note\n");
	}
	else
	{
		printf("PHYSICS-PROBE: could not open physics-probe.csv for writing\n");
	}

	// The world's timeline era is whatever the -generate_map settings chose;
	// the harness builds every named object directly from its descriptor and
	// does not depend on the year.

	printf("PHYSICS-PROBE: %d formations, tolerance rel %g (float32e8_t arithmetic)\n",
		(int)(sizeof(probe_cases) / sizeof(probe_cases[0])), PROBE_REL_TOL);

	const probe_phase_t phases[] = {probe_accelerating, probe_cruising, probe_braking};
	const bool loads[] = {false, true};
	int scenarios_expected = 0;

	for (size_t c = 0; c < sizeof(probe_cases) / sizeof(probe_cases[0]); c++)
	{
		const probe_case_t &probe_case = probe_cases[c];
		for (int l = 0; l < 2; l++)
		{
			// Level and the case's gradient. Water and air have no gradient
			// variant: the design's water and air force laws have no grade term.
			for (int g = 0; g < (probe_case.gradient_applies ? 2 : 1); g++)
			{
				const int gradient = g == 0 ? 0 : probe_case.gradient_per_mille;
				for (int p = 0; p < 3; p++)
				{
					scenarios_expected++;
					run_scenario(welt, probe_case, loads[l], gradient, phases[p], &state);
				}
			}
		}
	}

	if (state.csv != NULL)
	{
		fclose(state.csv);
		state.csv = NULL;
	}

	for (int i = 0; i < 3; i++)
	{
		karte_t::set_fuel_density_for_probe(density_types[i], previous_density[i]);
	}

	printf("PHYSICS-PROBE: RESULT %s scenarios=%d skipped=%d expected=%d checks=%d pass=%d fail=%d skip=%d\n",
		state.checks_fail == 0 ? "PASS" : "FAIL",
		state.scenarios_run, state.scenarios_skipped, scenarios_expected,
		state.checks_pass + state.checks_fail + state.checks_skip,
		state.checks_pass, state.checks_fail, state.checks_skip);
	fflush(stdout);

	return state.checks_fail;
}
