/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DESCRIPTOR_VEHICLE_DESC_H
#define DESCRIPTOR_VEHICLE_DESC_H


#include <cstring>

#include "obj_base_desc.h"
#include "goods_desc.h"
#include "image_list.h"
#include "image_array.h"
#include "image_array_3d.h"
#include "skin_desc.h"
#include "sound_desc.h"
#include "../dataobj/ribi.h"
#include "../dataobj/way_constraints.h"
#include "../dataobj/coupling_constraints.h"
#include "../simtypes.h"
#include "../utils/float32e8_t.h"
#include "../simunits.h"
#include "../tpl/inthashtable_tpl.h"
#include "../utils/simstring.h"

// GEAR_FACTOR: a gear of 1.0 is stored as 64
#define GEAR_FACTOR 64

// BRAKE_FORCE_UNDEFINED
#define BRAKE_FORCE_UNKNOWN 65535

const uint32 DEFAULT_FIXED_VEHICLE_MAINTENANCE = 0;
class checksum_t;

/**
 * Vehicle type description - all attributes of a vehicle type
 *
 * Child nodes:
 *  0   Name
 *  1   Copyright
 *  2   freight
 *  3   smoke
 *  4   empty 1d image list (or 2d list if there are multiple liveries)
 *  5   either 1d (freight_image_type==0), 2d image list or 3d image list (if multiple liveries)
 *  6   required leading vehicle 1
 *  7   required leading vehicle 2
 * ... ...
 *  n+5 required leading vehicle n
 *  n+6 allowed trailing vehicle 1
 *  n+7 allowed trailing vehicle 2
 * ... ...
 *  n+m+5 allowed trailing vehicle m
 *  n+m+6 freight for which special images are defined
 */
class vehicle_desc_t : public obj_desc_transport_related_t {
	friend class vehicle_reader_t;
	friend class vehicle_builder_t;

	friend class consist_order_element_t;
	friend class consist_order_t;

public:
	/**
	 * Engine type
	 */
	enum engine_t : uint8 {
		unknown = 0xFF,
		steam   = 0,
		diesel,
		electric,
		bio,
		sail,
		fuel_cell,
		hydrogene,
		battery,
		petrol,
		turbine,
		MAX_TRACTION_TYPE
	};

	static const uint8 MAX_TRACTION_MODES = 4;

	/**
	 * One energy source and traction type of a multi-mode vehicle. The
	 * descriptor stores these in priority order; index 0 is the primary mode.
	 */
	struct traction_mode_t
	{
		engine_t engine_type = unknown;
		uint32 power = 0;
		uint16 tractive_effort = 0;
		uint16 gear = GEAR_FACTOR;
		// Output ratios in 64ths, like gear. The geared_power and geared_force
		// arrays hold the effective power and force multiplied by GEAR_FACTOR:
		// power * gear * power_output_ratio / GEAR_FACTOR and
		// tractive_effort * gear * force_output_ratio / GEAR_FACTOR.
		uint16 power_output_ratio = GEAR_FACTOR;
		uint16 force_output_ratio = GEAR_FACTOR;
		uint16 topspeed = 0;
		uint16 range = 0;
		uint32 fuel_per_km = 0;
		uint32 calibration_speed = 0;
		uint32 cut_off_speed = 0;
		// Work-based fuel model. A zero fuel_per_kwh selects the legacy
		// fuel_per_km charge for this mode.
		uint32 fuel_per_kwh = 0;
		// The measured auxiliary draw, in the mode's fuel unit per hour. Zero
		// when the pakset does not declare one.
		uint32 aux_fuel_per_hour = 0;
		uint8 regen_braking_percent = 0;
		way_constraints_of_vehicle_t way_constraints;
	};

	/**
	 * The force law that the work-based fuel model uses for a vehicle.
	 * A descriptor without an explicit fuel_model uses the law that its
	 * waytype implies.
	 */
	enum fuel_model_t : uint8
	{
		fuel_model_by_waytype = 0,
		fuel_model_land = 1,
		fuel_model_displacement_hull = 2,
		fuel_model_non_displacement_hull = 3,
		fuel_model_aerodynamic = 4,
		fuel_model_lighter_than_air = 5
	};

	/**
	 * How a traction type restores the energy that its range represents.
	 * Battery and fuel cell traction can draw from an electrified way while
	 * the consist runs on electric power. Every other traction type refills
	 * only at a replenishment point or a depot.
	 */
	enum replenish_method_t : uint8
	{
		replenish_at_stop = 0,
		replenish_from_electrified_way
	};

	static replenish_method_t get_replenish_method(engine_t type)
	{
		return (type == battery || type == fuel_cell) ? replenish_from_electrified_way : replenish_at_stop;
	}

	enum veh_basic_constraint_t {
		cannot_be_at_end = 0,
		can_be_head  = 1,
		can_be_tail  = 2,
		unconnectable = 4,
		intermediate_unique = 8,
		unknown_constraint = 128,
		only_at_front =(can_be_head|unconnectable),
		only_at_end = (can_be_tail|unconnectable) // this type always be bidirectional=0
	};

	/**
	 * Calculate numeric engine type from engine type string
	 */
	static vehicle_desc_t::engine_t get_engine_type(char const* const engine_type)
	{
		vehicle_desc_t::engine_t uv8 = vehicle_desc_t::unknown;

		if (!STRICMP(engine_type, "diesel")) {
			uv8 = vehicle_desc_t::diesel;
		}
		else if (!STRICMP(engine_type, "electric")) {
			uv8 = vehicle_desc_t::electric;
		}
		else if (!STRICMP(engine_type, "steam")) {
			uv8 = vehicle_desc_t::steam;
		}
		else if (!STRICMP(engine_type, "bio")) {
			uv8 = vehicle_desc_t::bio;
		}
		else if (!STRICMP(engine_type, "sail")) {
			uv8 = vehicle_desc_t::sail;
		}
		else if (!STRICMP(engine_type, "fuel_cell")) {
			uv8 = vehicle_desc_t::fuel_cell;
		}
		else if (!STRICMP(engine_type, "hydrogene")) {
			uv8 = vehicle_desc_t::hydrogene;
		}
		else if (!STRICMP(engine_type, "battery")) {
			uv8 = vehicle_desc_t::battery;
		}
		else if (!STRICMP(engine_type, "petrol")) {
			uv8 = vehicle_desc_t::petrol;
		}
		else if (!STRICMP(engine_type, "turbine")) {
			uv8 = vehicle_desc_t::turbine;
		}
		else if (!STRICMP(engine_type, "unknown")) {
			uv8 = vehicle_desc_t::unknown;
		}

		// printf("Engine type %s -> %d\n", engine_type, uv8);

		return uv8;
	}

	static const char* get_engine_type_string(uint8 uv8)
	{
		switch (uv8)
		{
		case vehicle_desc_t::diesel:
			return "diesel";

		case vehicle_desc_t::steam:
			return "steam";

		case vehicle_desc_t::electric:
			return "electric";

		case vehicle_desc_t::bio:
			return "bio";

		case vehicle_desc_t::sail:
			return "sail";

		case vehicle_desc_t::fuel_cell:
			return "fuel_cell";

		case vehicle_desc_t::hydrogene:
			return "hydrogene";

		case vehicle_desc_t::battery:
			return "battery";

		case vehicle_desc_t::petrol:
			return "petrol";

		case vehicle_desc_t::turbine:
			return "turbine";

		default:
			return "unknown";
		}
	}

	// True for Traction Types that burn fuel in the vehicle and therefore
	// produce exhaust smoke. Electric, battery, fuel-cell, hydrogen and sail
	// traction produce no exhaust. Used to suppress the descriptor's smoke
	// while the active traction mode produces no combustion products.
	static bool produces_exhaust(const engine_t type)
	{
		switch (type)
		{
		case vehicle_desc_t::steam:
		case vehicle_desc_t::diesel:
		case vehicle_desc_t::bio:
		case vehicle_desc_t::petrol:
		case vehicle_desc_t::turbine:
			return true;

		default:
			return false;
		}
	}

	// The display unit of a traction mode's fuel, without a rate suffix: Wh for
	// electrical and hydrogen traction, mL for liquid fuels, g for steam and
	// units for every other engine type. Callers append "/km" for the fuel
	// consumed per kilometre or "/h" for the fuel consumed per hour.
	static inline const char *get_fuel_unit_name(engine_t engine_type)
	{
		switch (engine_type)
		{
			case vehicle_desc_t::electric:
			case vehicle_desc_t::battery:
			case vehicle_desc_t::fuel_cell:
			case vehicle_desc_t::hydrogene:
				return "Wh";

			case vehicle_desc_t::diesel:
			case vehicle_desc_t::petrol:
			case vehicle_desc_t::bio:
				return "mL";

			case vehicle_desc_t::steam:
				return "g";

			default:
				return "units";
		}
	}

private:
	sint64 upgrade_price;						// Price if this vehicle is bought as an upgrade, not a new vehicle.
	sint64 base_upgrade_price;					// Upgrade price (without scale factor)
	uint16 *capacity;							// Payload (pointer to an array of capacities per class)
	uint16 overcrowded_capacity;				// The capacity of a vehicle if overcrowded (usually expressed as the standing capacity).
	uint32 weight;								// Weight in kg
	uint32 power;								// Power in kW
	uint16 running_cost;						// Per kilometre cost (maintenance, not fuel)
	sint64 fixed_cost;							// Monthly cost @author: jamespetts, April 2009
	sint64 base_fixed_cost;						// Monthly cost (without scale factor)

	sint64 base_initial_overhaul_cost = 0;		// Overhaul cost (without scale factor and increase for multiple overhauls)
	sint64 initial_overhaul_cost = 0;			// Overhaul cost (before increse for multiple overhauls)
	sint64 base_max_overhaul_cost = 0;			// Overhaul cost (without scale factor after full increase for multiple overhauls)
	sint64 max_overhaul_cost = 0;				// Overhaul cost (after full increase for multiple overhauls)
	uint16 overhauls_before_max_cost = 0;		// The number of overhauls before the maximum overhaul cost is reached. 0: no change
	uint32 max_distance_between_overhauls = 0;	// The maximum distance in km between overhauls. 0: no overhauls required
	uint16 max_months_between_overhauls = 0;	// The maximum number of in-game months between overhauls since purchase or the last overhaul, whether or not the vehicle is used. 0: no time-based overhauls required
	uint32 maintenance_interval_km = 0;			// The distance between maintenance depot visits (when the next depot visit will be triggered). 1.5x this will trigger an emergency depot visit wherever the convoy is on its schedule.
	uint16 max_running_cost = 0xFFFFu;			// The maximum running cost of vehicles at max_distance_between_overhauls. Sigmoid interpolation between running_cost and this after availabiliuty_decay_start_km
	uint32 max_takeoffs = 0;					// The maximum number of takeoffs (flight cycles) between overhauls for an aircraft. 0: unlimited
	uint32 availability_decay_start_takeoffs = 0;// The number of takeoffs (flight cycles) after which availability begins to decay and running costs increase. 0: no decay
	uint32 availability_decay_start_km = 0;		// The number of km since the last overhaul when the availability begins to decay and running costs increase. 0: no decay
	uint8  starting_availability = 100;			// The percentage availablility of this vehicle when new. 100: needs no maintenance
	uint8  minimum_availability = 100;			// The percentage availability of this vehicle when at max_distance_between_overhauls since the last overhaul 100: needs no maintenance
	uint32 replenishment_seconds = 60;			// The number of seconds required for this vehicle to replenish (refuel) at a replenishment stop.
	uint8 overhaul_month_tenths = 10;			// The length of time that this vehicle needs to be overhauled (using the long time scale)

	uint32 calibration_speed = 0;				// Used for calibrating the fuel consumption (km/h). 0 = fuel consumption does not vary with speed.
												// A non-zero value represents the speed (assuming accelerating or physics limited to this speed)
												// against which the fuel consumption per unit of distance is calibrated.

	uint32 cut_off_speed = 0;					// The minimum speed below which fuel consumption per km does not reduce (km/h)

	uint32 fuel_per_km = 0;						// Fuel cost calibrated according to the above. Not all powered vehicles (e.g. sailing ships) use fuel. The traction type records the fuel type.

	uint32 fuel_ref_weight = 0;					// Reference gross mass in tonnes for a water or air vehicle's fuel_per_km. 0 = get_max_loading_weight() / 1000.
	uint8 fuel_model = fuel_model_by_waytype;	// Force law for the work-based charge. 0 = select by waytype.

	/**
	 * Per-vehicle record of the round-trip efficiency of battery traction, as an
	 * integer percentage (e.g. 85 = 85%). It is a pakset authoring aid for
	 * deriving the mode's fuel_per_kwh; the engine does not apply it. 0 means
	 * "not set".
	 */
	uint8 battery_round_trip_efficiency = 0;

	/**
	 * As above, for fuel-cell traction.
	 */
	uint8 fuel_cell_round_trip_efficiency = 0;

	uint16 gear;								// engine gear (power multiplier), 64=100

	uint8 len;									// length (=8 is half a tile, the old default)
	sint16 sound;

	uint8 leader_count;							// all defined leading vehicles
	uint8 trailer_count;						// all defined trailer
	uint8 upgrades;								// The number of vehicles that are upgrades of this vehicle.
	uint8 auto_upgrade_index = 255;				// The index of the vehicle upgrade to which this vehicle upgrades automatically during the first overhaul in which the upgrade is available. Default: 255: no auto upgrade

	engine_t engine_type;						// diesel, steam, electric (requires electrified ways), fuel_cell, etc.

	// Multi-traction data. A single-mode descriptor leaves traction_mode_count
	// at zero; loaded() fills mode 0 from the scalar fields above.
	uint8 traction_mode_count = 0;
	traction_mode_t traction_modes[MAX_TRACTION_MODES];
	// Reference fuel per kilometre, derived on first use after the
	// descriptor's child nodes have been linked. A mutable cache so the
	// getter can stay const and the hot path does not recompute it.
	mutable uint32 mode_reference_fuel_per_km[MAX_TRACTION_MODES] = {};
	mutable bool mode_reference_fuel_per_km_computed[MAX_TRACTION_MODES] = {};
	// Specific fuel consumption per mode. It is the stored fuel_per_kwh, or
	// the value derived from the stored fuel_per_km through the one resistance
	// force at the reference condition. Cached on first use; loaded() clears it.
	mutable float32e8_t mode_specific_fuel_consumption[MAX_TRACTION_MODES] = {};
	mutable bool mode_specific_fuel_consumption_computed[MAX_TRACTION_MODES] = {};
	// True when the specific consumption is the stored fuel_per_kwh, which is
	// per engine or motor output kWh. False when it is derived from fuel_per_km,
	// which is a vehicle burn at the reference condition and is already at the
	// movement boundary.
	mutable bool mode_specific_fuel_consumption_at_output[MAX_TRACTION_MODES] = {};
	// Cached reference gross mass in kilogrammes; the water and air force
	// laws read it once per movement step.
	mutable uint32 fuel_ref_weight_kg_cache = 0;
	mutable bool fuel_ref_weight_kg_computed = false;
	uint8 mode_index_by_engine_type[MAX_TRACTION_TYPE]; // 0xFF when the vehicle has no such mode

	// Whether modes whose replenishment method is replenish_from_electrified_way
	// may recharge from an electrified way while the consist runs on electric
	// power. True for paks that do not declare recharge_from_electrified_way.
	bool recharge_from_electrified_way = true;

	uint8 freight_image_type;					// number of freight images (displayed for different goods)
	uint8 livery_image_type;					// Number of different liveries (@author: jamespetts, April 2011)

	bool is_tilting = false;					// Whether it is a tilting train (can take corners at higher speeds).

	way_constraints_of_vehicle_t way_constraints;

	uint8 catering_level = 0;					// The level of catering. 0 for no catering. Higher numbers for better catering.
	bool self_contained_catering = false;		// Whether any catering provided by this vehicle is available to the whole consist or only this vehicle.

	bool bidirectional = false;					// Whether must always travel in one direction
	bool can_lead_from_rear = false;			// Whether vehicle can lead a convoy when it is at the rear.            Ranran: This parameter is obsolete and is now included in basic_constraint_next.
	bool can_be_at_rear = true;					// Whether the vehicle may be at the rear of a convoy (default = true). Ranran: It is used to read the old pak, and the flag takes over to the basic_constraint_next.
	uint8 basic_constraint_prev = can_be_head;
	uint8 basic_constraint_next = can_be_tail;

	// Legacy comfort points per class. Used only to derive the time-based
	// comfortable journey when no explicit value is given.
	uint8 *comfort;

	// Time-based comfort, in tenths of minutes, per class. A zero value means
	// "not specified in the pakset" and is filled from the old comfort points
	// or the default when the world settings are available.
	uint16 *maximum_comfortable_journey = NULL;
	uint16 *maximum_tolerable_journey = NULL;

	uint8 classes;								// The number of different classes that this vehicle accommodates
	uint8 accommodation_classes = 1;			// total accommodations that this vehicle has

	/**
	 * Staff data.
	 * Hashtable: key: staff cost type; value: number of staff for this vehicle.
	 * Introduced for version 15
	 */
	typedef inthashtable_tpl<uint8, sint32, N_BAGS_SMALL> staff_map;
	staff_map drivers;						// Staff who need to be present if the vehicle needs to be driven.
	staff_map staff_hundredths;				// Other staff, expressed as a fraction of 100, but always rounded up to the nearest 100 to allow staff to be added incrementally if necessary.
	staff_map consist_staff;				// Staff who are needed once per consist rather than once per vehicle, expressed as whole persons per staff type.

	uint8 multiple_working_type = 0;		// This determines whether multiple powered vehicles need drivers only in the first of them. If the numbers match (and are non-zero), then yes; otherwise, no.

	/**
	 * Coupling constraints: the categories that each coupling face of this
	 * vehicle declares. The front face is the constraint[prev] side and the
	 * rear face the constraint[next] side.
	 */
	coupling_constraints_t front_coupling_constraints;
	coupling_constraints_t rear_coupling_constraints;

	/** The time that the vehicle takes to load
	  * in ticks. Min: if no passengers/goods
	  * board/alight; Max: if all passengers/goods
	  * board/alight at once. Scaled linear
	  * beween the two. Was just "loading_time"
	  * before 10.0.
	  * @author: jamespetts
	  */
	uint32 max_loading_time;
	uint32 min_loading_time;

	/**
	 * The raw values in seconds are
	 * read from the .pak files in
	 * vehicle_reader.cc, but the
	 * scale is not available there,
	 * so they are stored here for
	 * use in the set_scale() method
	 * in simworld.cc
	 * @author: jamespetts
	 */
	uint16 max_loading_time_seconds;
	uint16 min_loading_time_seconds;

	bool available_only_as_upgrade; // If true, can not be bought as new: only upgraded.

	uint16 tractive_effort;				// tractive effort / force in kN
	uint16 brake_force;					// The brake force in kN
										// (that is, vehicle brake force, not the force of the brakes on the wheels;
										// this latter measure is commonly cited for deisel railway locomotives on
										// Wikipedia, but is no use here).

	float32e8_t air_resistance;			// The "cf" value in physics calculations.
	float32e8_t rolling_resistance;		// The "fr" value in physics calculations.

	// The quadratic drag coefficient of a displacement hull, in hundredths of
	// a newton per metre per second squared, the same unit as the
	// air_resistance pak value. A uint32 holds the full measured range; the
	// air_resistance pak value is a uint16. Zero means that the pak does not
	// set it.
	uint32 water_resistance = 0;

	// The cruise altitude in metres for an aircraft. Zero means that the pak
	// does not set it.
	uint16 cruise_altitude = 0;

	// The taxi and ground fuel of an aircraft, expressed as the distance in
	// tenths of a kilometre that the aircraft would fly at its reference cruise
	// burn. The pak key ground_fuel_km is in kilometres, so 33.1 km is stored
	// as 331. Zero means that the pak does not set it and the vehicle pays no
	// ground fuel.
	uint16 ground_fuel_km_tenths = 0;

	// these values are not stored and therefore calculated in loaded():
	// they are arrays having one element per speed in m/s, one array per mode:
	uint32 max_speed[MAX_TRACTION_MODES];     // @author: Bernd Gabriel, May 27, 2012: length of the geared_* arrays (== maximum speed in m/s)
	uint32 *geared_power[MAX_TRACTION_MODES]; // effective power in W times GEAR_FACTOR: power * gear * power_output_ratio / GEAR_FACTOR
	uint32 *geared_force[MAX_TRACTION_MODES]; // effective force in N times GEAR_FACTOR: tractive_effort * gear * force_output_ratio / GEAR_FACTOR
	/**
	 * force threshold speed in km/h.
	 * Below this threshold the engine works as constant force engine.
	 * Above this threshold the engine works as constant power engine.
	 * @author Bernd Gabriel, Nov 4, 2009
	 */
	uint32 force_threshold_speed[MAX_TRACTION_MODES]; // @author: Bernd Gabriel, Nov 4, 2009: in m/s

	// Obsolescence settings
	// @author: jamespetts
	uint16 increase_maintenance_after_years;
	uint16 increase_maintenance_by_percent;
	uint8 years_before_maintenance_max_reached;

	//@author: jamespetts; 28th of July 2012
	uint16 minimum_runway_length;

	// The maximum number of km between stops (not waypoints)
	uint16 range;

	// The level of wear to which this vehicle subjects a way
	// measured in Standard Axle loads (8t) * 10,000.
	uint32 way_wear_factor;

	// Whether this vehicle may be allowed to pass under
	// a restricted height bridge.
	//@jamespetts January 2017
	bool is_tall = false;

	// if true, can not mix another goods in the same car.  @Ranran, July 2019(v14.6)
	bool mixed_load_prohibition;

	// If true, the vehicle is not bound by the speed limit of the underlying way.
	// This is intended for use with fly boats.
	bool override_way_speed = false;

	// @author: Bernd Gabriel, Dec 12, 2009: called as last action in read_node()
	void loaded();

	void init_traction_mode_data()
	{
		for (uint8 i = 0; i < MAX_TRACTION_MODES; i++)
		{
			geared_power[i] = NULL;
			geared_force[i] = NULL;
			max_speed[i] = 0;
			force_threshold_speed[i] = 0;
		}
		for (uint8 i = 0; i < MAX_TRACTION_TYPE; i++)
		{
			mode_index_by_engine_type[i] = 0xFF;
		}
	}

	int get_add_to_node() const
	{
		if(freight_image_type > 1 && livery_image_type > 1)
		{
			return 6;
		}
		int i = freight_image_type == 255 ? 1 : 0;
		return livery_image_type > 0 ? 5 + i : 6;
	}

	// set basic constraint to the old version data. v14.8, 2020 @Ranran
	void fix_basic_constraint();

public:
	// since we have a second constructor
	vehicle_desc_t() { init_traction_mode_data(); }

	// default vehicle (used for way search and similar tasks)
	// since it has no images and not even a name node any calls to this will case a crash
	// Also, capacity and comfort are not initialised here
	vehicle_desc_t(uint8 wtype, uint16 speed, engine_t engine, uint16 al = 0, uint32 weight = 1) {
		init_traction_mode_data();
		freight_image_type = livery_image_type = 0;
		price = upgrade_price = 0;
		overcrowded_capacity = running_cost = intro_date = leader_count = trailer_count = catering_level = upgrades = 0;
		fixed_cost = DEFAULT_FIXED_VEHICLE_MAINTENANCE;
		classes = power = 1;
		gear = GEAR_FACTOR;
		len = 8;
		sound = -1;
		wtyp = wtype;
		axle_load = al;
		this->weight = weight;
		engine_type = engine;
		topspeed = speed;
		mixed_load_prohibition = false;
		override_way_speed = false;
		is_tilting = false;
		bidirectional = false;
		can_lead_from_rear = false;
		can_be_at_rear = false;
		available_only_as_upgrade = false;
		basic_constraint_prev = can_be_head;
		basic_constraint_next = can_be_tail;
		// These two lines are necessary for the building of way objects, so that they
		// do not get stuck with constraints.
		way_constraints.set_permissive(0);
		way_constraints.set_prohibitive(255);
#ifndef NETTOOL
		min_loading_time = max_loading_time = (uint32)seconds_to_ticks(30, 250);
#endif
		tractive_effort = 0;
		brake_force = BRAKE_FORCE_UNKNOWN;
		minimum_runway_length = 3;
		range = 0;
		comfort = NULL;
		capacity = NULL;
		maximum_comfortable_journey = NULL;
		maximum_tolerable_journey = NULL;
	}

	virtual ~vehicle_desc_t()
	{
		for (uint8 i = 0; i < MAX_TRACTION_MODES; i++)
		{
			delete[] geared_power[i];
			delete[] geared_force[i];
		}
		delete[] comfort;
		delete[] capacity;
		delete[] maximum_comfortable_journey;
		delete[] maximum_tolerable_journey;
	}

	goods_desc_t const* get_freight_type() const { return get_child<goods_desc_t>(2); }

	skin_desc_t const* get_smoke() const { return get_child<skin_desc_t>(3); }

	image_id get_base_image() const { return get_image_id(ribi_t::dir_south, get_freight_type() ); }
	image_id get_base_image(const char* livery) const { return get_image_id(ribi_t::dir_south, get_freight_type(), livery ); }

	// returns the number of different directions
	uint8 get_dirs() const { return get_child<image_list_t>(4)->get_image(4) ? 8 : 4; }

	// return a matching image
	// Vehicles can have single liveries, multiple liveries,
	// single frieght images, multiple frieght images or no freight images.
	// they can have 4 or 8 directions ...
	image_id get_image_id(ribi_t::dir dir, const goods_desc_t *ware, const char* livery_type = "default") const
	{
		const image_t *image=0;
		const image_list_t *list=0;

		if(capacity == 0 && ware)
		{
			ware = NULL;
		}

		if(livery_image_type > 0 && (ware == NULL || freight_image_type == 0))
		{
			// Multiple liveries, empty images
			uint8 livery_index = 0;
			if(strcmp(livery_type, "default"))
			{
				const uint8 freight_images = freight_image_type == 255 ? 1 : freight_image_type;
				for(uint8 i = 0; i < livery_image_type; i++)
				{
					if(!strcmp(livery_type, get_child<text_desc_t>(5 + trailer_count + leader_count + upgrades + accommodation_classes + freight_images + i)->get_text()))
					{
						livery_index = i;
						break;
					}
				}
			}
			// vehicle has multiple liveries - get the appropriate one (if no list then fallback to livery zero)
			image_array_t const* const list2d = get_child<image_array_t>(4);
			image=list2d->get_image(dir, livery_index);

			if(!image)
			{
				if(dir>3)
				{
					image = list2d->get_image(dir - 4, livery_index);
				}
			}
			if (image != NULL) return image->get_id();
		}

		if(livery_image_type > 0 && freight_image_type == 255 && ware != NULL)
		{
			// Multiple liveries, single freight image
			// freight_image_type == 255 means that there is a single freight image and multiple liveries.
			uint8 livery_index = 0;
			if(strcmp(livery_type, "default"))
			{
				// With the "default" livery, always select livery index 0
				for(uint8 i = 0; i < livery_image_type; i++)
				{
					if(!strcmp(livery_type, get_child<text_desc_t>(6 + trailer_count + leader_count + upgrades + accommodation_classes + i)->get_text()))
					{
						livery_index = i;
						break;
					}
				}
			}
			// vehicle has multiple liveries - get the appropriate one (if no list then fallback to livery zero)
			image_array_t const* const list2d = get_child<image_array_t>(5);
			image = list2d->get_image(dir, livery_index);

			if(!image)
			{
				if(dir>3)
				{
					image = list2d->get_image(dir - 4, livery_index);
				}
			}
			if (image != NULL) return image->get_id();
		}

		if(freight_image_type > 0 && freight_image_type < 255 && ware!=NULL && livery_image_type == 0)
		{
			// Multiple freight images, single livery
			// more freight images and a freight: find the right one

			sint8 goods_index=0; // freight images: if not found use first freight

			for( uint8 i=0;  i<freight_image_type;  i++  )
			{

				if (ware == get_child<goods_desc_t>(6 + trailer_count + leader_count + upgrades + accommodation_classes + i))
				{
					goods_index = i;
					break;
				}
			}

			// vehicle has freight images and we want to use - get appropriate one (if no list then fallback to empty image)
			image_array_t const* const list2d = get_child<image_array_t>(5);
			image=list2d->get_image(dir, goods_index);
			if(!image) {
				if(dir>3) {
					image = list2d->get_image(dir - 4, goods_index);
				}
			}
			if (image != NULL) return image->get_id();
		}

		if(freight_image_type > 0 && freight_image_type < 255 && ware != NULL && livery_image_type > 0)
		{
			// Multiple freight images, multiple liveries

			sint8 goods_index = 0; // freight images: if not found use first freight
			uint8 livery_index = 0;

			for( uint8 i=0;  i<freight_image_type;  i++  )
			{
				if (ware == get_child<goods_desc_t>(6 + trailer_count + leader_count + upgrades + accommodation_classes + i))
				{
					goods_index = i;
					break;
				}
			}

			if(strcmp(livery_type, "default"))
			{
				for(uint8 j = 0; j < livery_image_type; j++)
				{
					if(!strcmp(livery_type, get_child<text_desc_t>(6 + trailer_count + leader_count + freight_image_type + upgrades + accommodation_classes + j)->get_text()))
					{
						livery_index = j;
						break;
					}
				}
			}

			// vehicle has freight images and we want to use - get appropriate one (if no list then fallback to empty image)
			image_array_3d_t const* const list3d = get_child<image_array_3d_t>(5);
			if (!list3d)
			{
				dbg->warning("image_id get_image_id()", "Cannot read 3d image list from memory");
				return IMG_EMPTY;
			}
			image = list3d->get_image(dir, livery_index, goods_index);
			if(!image)
			{
				if(dir>3)
				{
					image = list3d->get_image(dir - 4, livery_index, goods_index);
				}
			}
			if (image != NULL) return image->get_id();
		}

		// only try 1d freight image list for old style vehicles
		if((freight_image_type == 0 || freight_image_type == 255) && ware != NULL && livery_image_type == 0)
		{
			// Single freight image, single livery
			list = get_child<image_list_t>(5);
		}

		if(!list) {
			list = get_child<image_list_t>(4);
			if(!list) {
				return IMG_EMPTY;
			}
		}

		image = list->get_image(dir);
		if(!image) {
			if(dir>3) {
				image = list->get_image(dir - 4);
			}
			if(!image) {
				return IMG_EMPTY;
			}
		}
		return image->get_id();
	}

	bool check_livery(const char* name) const
	{
		// Note: this only checks empty images. The assumption is
		// that a livery defined for empty images will also be
		// defined for freight images. If that assumption is false,
		// the default livery will be used for freight images.
		if(livery_image_type > 0)
		{
			for(sint8 i = 0; i < livery_image_type; i++)
			{
				const uint8 freight_images = freight_image_type == 255 ? 1 : freight_image_type;
				const char* livery_name = get_child<text_desc_t>(5 + trailer_count + leader_count + upgrades + accommodation_classes + freight_images + i)->get_text();
				if(!strcmp(name, livery_name))
				{
					return true;
				}
			}
			return false;
		}
		else
		{
			return false;
		}
	}
	uint8 get_livery_count() const {
		return livery_image_type;
	}
	uint16 get_available_livery_count(class karte_t *welt) const;

	uint8 get_accommodations() const
	{
		return accommodation_classes;
	}
	const char* get_accommodation_name(uint8 a_class) const;

	/**
	 * Returns allowed leader vehicles.
	 * If get_leader(0) == NULL then either all or no leaders are allowed.
	 * To distinguish these cases check get_leader_count().
	 */
	const vehicle_desc_t *get_leader(uint8 i) const
	{
		if(  i >= leader_count  ) {
			return NULL;
		}
		return get_child<vehicle_desc_t>(get_add_to_node() + i);
	}

	/**
	 * Returns vehicles that this vehicle is allowed to pull.
	 * If get_trailer(0) == NULL then either all or no followers are allowed.
	 * To distinguish these cases check get_trailer_count().
	 */
	const vehicle_desc_t *get_trailer(uint8 i) const
	{
		if(  i >= trailer_count  ) {
			return NULL;
		}
		return get_child<vehicle_desc_t>(get_add_to_node() + leader_count + i);
	}

	uint8 get_trailer_count() const { return trailer_count; }

	/* returns true, if the trailing end of this vehicle may be connected to the leading end of
	 * next_veh; uses NULL to indicate end of convoi.
	 * this_reversed and next_veh_reversed tell how the two vehicles stand in the consist: a
	 * vehicle that is turned round presents its other face to each neighbour.
	 * A face that has a partner list decides by that list alone; a face without a partner list
	 * decides by its coupling constraints, against the categories of the neighbouring face.
	 */
	bool can_lead(const vehicle_desc_t *next_veh, bool this_reversed = false, bool next_veh_reversed = false) const
	{
		const uint8 count = this_reversed ? leader_count : trailer_count;
		if (next_veh == NULL || count > 0)
		{
			return can_lead_by_partner_list(next_veh, this_reversed, count);
		}
		const coupling_constraints_t &own_face = this_reversed ? front_coupling_constraints : rear_coupling_constraints;
		const coupling_constraints_t &other_face = next_veh_reversed ? next_veh->rear_coupling_constraints : next_veh->front_coupling_constraints;
		return !own_face.get_unmet_requires(other_face) && !own_face.get_unmet_requires_any(other_face);
	}

	/* returns true, if the leading end of this vehicle may be connected to the trailing end of
	 * prev_veh; uses NULL to indicate front of convoi.
	 */
	bool can_follow(const vehicle_desc_t *prev_veh, bool this_reversed = false, bool prev_veh_reversed = false) const
	{
		const uint8 count = this_reversed ? trailer_count : leader_count;
		if (prev_veh == NULL || count > 0)
		{
			return can_follow_by_partner_list(prev_veh, this_reversed, count);
		}
		const coupling_constraints_t &own_face = this_reversed ? rear_coupling_constraints : front_coupling_constraints;
		const coupling_constraints_t &other_face = prev_veh_reversed ? prev_veh->front_coupling_constraints : prev_veh->rear_coupling_constraints;
		return !own_face.get_unmet_requires(other_face) && !own_face.get_unmet_requires_any(other_face);
	}

	/* returns true, if this vehicle and other may stand next to each other, this one ahead or behind */
	bool can_couple(const vehicle_desc_t *other, bool this_reversed, bool other_reversed, bool this_ahead) const
	{
		return this_ahead
			? (can_lead(other, this_reversed, other_reversed) && other->can_follow(this, other_reversed, this_reversed))
			: (can_follow(other, this_reversed, other_reversed) && other->can_lead(this, other_reversed, this_reversed));
	}

private:
	/* The partner list and the basic constraint flags of the trailing end of this vehicle. */
	bool can_lead_by_partner_list(const vehicle_desc_t *next_veh, bool this_reversed, uint8 count) const
	{
		const uint8 flags = this_reversed ? basic_constraint_prev : basic_constraint_next;
		if (flags & unconnectable && next_veh) {
			return false;
		}
		if (count == 0)
		{
			if (flags & can_be_tail)
			{
				return true;
			}
			else
			{
				return next_veh != NULL;
			}
		}
		for (uint8 i = 0; i < count; i++)
		{
			vehicle_desc_t const* const veh = this_reversed ? get_leader(i) : get_trailer(i);
			if (veh == next_veh)
			{
				return true;
			}
		}
		// only here if not allowed
		return false;
	}

	/* The partner list and the basic constraint flags of the leading end of this vehicle. */
	bool can_follow_by_partner_list(const vehicle_desc_t *prev_veh, bool this_reversed, uint8 count) const
	{
		const uint8 flags = this_reversed ? basic_constraint_next : basic_constraint_prev;
		if (flags & unconnectable && prev_veh) {
			return false;
		}
		if (count == 0)
		{
			if (flags & can_be_head)
			{
				return true;
			}
			else
			{
				return prev_veh != NULL;
			}
		}
		for (uint8 i = 0; i < count; i++)
		{
			vehicle_desc_t const* const veh = this_reversed ? get_trailer(i) : get_leader(i);
			if (veh == prev_veh)
			{
				return true;
			}
		}
		// only here if not allowed
		return false;
	}

public:

	uint8 get_leader_count() const { return leader_count; }

	// Returns the vehicle types to which this vehicle type may be upgraded.

	const vehicle_desc_t *get_upgrades(uint8 i) const
	{
		if(i >= upgrades)
		{
			return NULL;
		}
		return get_child<vehicle_desc_t>(get_add_to_node() + trailer_count + leader_count + i);
	}

	uint8 get_upgrades_count() const { return upgrades; }
	// returns this vehicle has available upgrades
	// 1 = near future, 2 = already available
	uint8 has_available_upgrade(const uint16 month_now) const;

	// Returns whether upgrades are available for the passed vehicle
	bool has_upgrade_to(const vehicle_desc_t *v) const;

	bool can_follow_any() const { return trailer_count==0; }

	uint8 get_number_of_classes() const { return classes; }

	// for sorting. 0=no seat capacity
	uint8 get_min_accommodation_class() const;
	uint8 get_max_accommodation_class() const;

	uint16 get_capacity(uint32 g_class = 0) const { return classes == 0 ? 0 : g_class >= classes ? capacity[0] : capacity[g_class]; }
	uint16 get_total_capacity() const
	{
		uint16 cap = 0;
		for (uint8 i = 0; i < classes; i++)
		{
			cap += get_capacity(i);
		}
		return cap;
	}
	void fix_number_of_classes();
	uint32 get_weight() const { return weight; }
	uint32 get_max_loading_weight() const;
	uint32 get_running_cost() const;
	uint16 get_running_cost(const class karte_t *welt) const; // Overloaded method - includes increase for obsolescence.
	sint64 get_fixed_cost() const;
	sint64 get_fixed_cost(class karte_t *welt) const;  // Overloaded method - includes increase for obsolescence.
	sint64 get_adjusted_monthly_fixed_cost() const; // includes increase for obsolescence and adjustment for monthly figures
	// Monthly wages of the staff that one vehicle of this type needs, including
	// drivers, at the salaries for monthyear and adjusted for the monthly
	// figure convention. The vehicle specification and the Fleet tab both use
	// this figure.
	sint64 get_staff_cost(const class karte_t *welt, sint32 monthyear) const;
	sint16 get_sound() const { return sound; }
	bool is_bidirectional() const { return bidirectional; }
	// Time-based comfort in tenths of minutes. An explicit pakset value wins;
	// otherwise the value is derived from the old comfort points using the
	// current world settings, or the 180-minute default when neither is
	// available. The derivation is deliberately not cached, so loading a save
	// with a different comfort curve cannot leave stale times.
	uint16 get_maximum_comfortable_journey(uint32 g_class = 0) const;

	uint16 get_maximum_tolerable_journey(uint32 g_class = 0) const;

	void allocate_comfort_time_arrays()
	{
		delete[] maximum_comfortable_journey;
		delete[] maximum_tolerable_journey;
		maximum_comfortable_journey = classes > 0 ? new uint16[classes] : NULL;
		maximum_tolerable_journey = classes > 0 ? new uint16[classes] : NULL;
		for (uint8 i = 0; i < classes; i++)
		{
			maximum_comfortable_journey[i] = 0;
			maximum_tolerable_journey[i] = 0;
		}
	}
	uint16 get_overcrowded_capacity() const { return overcrowded_capacity; }
	uint32 get_min_loading_time() const { return get_total_capacity() > 0 ? min_loading_time : 0; }
	uint32 get_max_loading_time() const { return get_total_capacity() > 0 ? max_loading_time : 0; }
	sint64 get_upgrade_price() const;
	bool is_available_only_as_upgrade() const { return available_only_as_upgrade; }

	// One bit in a Traction Type mask for the given engine type, or zero for
	// unknown and out-of-range values.
	static uint16 get_traction_type_bit(engine_t type)
	{
		return (uint8)type < MAX_TRACTION_TYPE ? (uint16)(1u << (uint8)type) : 0;
	}

	static uint16 get_all_traction_types_mask()
	{
		return (uint16)((1u << MAX_TRACTION_TYPE) - 1u);
	}

	uint16 get_traction_type() const
	{
		if (traction_mode_count == 0)
		{
			return power && (uint8)engine_type < MAX_TRACTION_TYPE ? get_traction_type_bit(engine_type) : 0;
		}
		uint16 types = 0;
		for (uint8 i = 0; i < traction_mode_count; i++)
		{
			if (traction_modes[i].power > 0 && (uint8)traction_modes[i].engine_type < MAX_TRACTION_TYPE)
			{
				types |= get_traction_type_bit(traction_modes[i].engine_type);
			}
		}
		return types;
	}

	uint8 get_multiple_working_type() const { return multiple_working_type; }
	bool get_self_contained_catering() const { return self_contained_catering; }
	uint32 get_calibration_speed() const { return get_mode_calibration_speed(0); }
	uint32 get_calibration_speed(uint8 mode) const { return get_mode_calibration_speed(mode); }
	uint32 get_cut_off_speed() const { return get_mode_cut_off_speed(0); }
	uint32 get_cut_off_speed(uint8 mode) const { return get_mode_cut_off_speed(mode); }
	uint32 get_fuel_per_km() const { return get_mode_fuel_per_km(0); }
	uint32 get_fuel_per_km(uint8 mode) const { return get_mode_fuel_per_km(mode); }
	uint32 get_fuel_per_kwh() const { return get_mode_fuel_per_kwh(0); }
	uint32 get_fuel_per_kwh(uint8 mode) const { return get_mode_fuel_per_kwh(mode); }
	uint32 get_aux_fuel_per_hour() const { return get_aux_fuel_per_hour(0); }
	uint32 get_aux_fuel_per_hour(uint8 mode) const;
	uint8 get_regen_braking_percent() const { return get_mode_regen_braking_percent(0); }
	uint8 get_regen_braking_percent(uint8 mode) const { return get_mode_regen_braking_percent(mode); }
	uint32 get_reference_fuel_per_km() const { return get_reference_fuel_per_km(0); }
	uint32 get_reference_fuel_per_km(uint8 mode) const;

	/**
	 * The tank capacity of a mode, in the mode's fuel unit: the mode's range in
	 * kilometres multiplied by the reference burn per kilometre. Zero means the
	 * pakset declares no finite tank for the mode (range 0), so the mode
	 * carries no modelled fuel mass.
	 */
	uint32 get_tank_capacity(uint8 mode) const;

	/**
	 * The mass in kilogrammes that one thousandth of the mode's fuel unit
	 * represents, as the exact fraction numerator / denominator. Returns false
	 * when the fuel unit is energy (Wh), which has no consumable mass, and when
	 * a volume unit has no fuel density declared in config/fuel.tab.
	 */
	bool get_fuel_unit_mass_ratio(uint8 mode, uint32 &numerator, uint32 &denominator) const;

	/**
	 * The mass in kilogrammes of load_milli thousandths of the mode's fuel unit,
	 * rounded to the nearest kilogramme and capped at the tank capacity. Zero
	 * for a mode whose fuel unit carries no consumable mass.
	 */
	uint32 get_fuel_mass_kg(uint8 mode, uint64 load_milli) const;

	/**
	 * The specific fuel consumption for a mode, in the mode's fuel unit per
	 * kilowatt-hour. It is the stored fuel_per_kwh, or, when the pak stores
	 * only fuel_per_km, the value derived from that burn and the one resistance
	 * force at the descriptor's reference mass and speed. A mode with neither
	 * value charges nothing.
	 */
	float32e8_t get_specific_fuel_consumption(uint8 mode) const;
	/**
	 * True when the specific consumption is the stored fuel_per_kwh, which is
	 * per engine or motor output kWh. The charge converts the rail work to
	 * output work through get_transmission_factor(). False for the fuel_per_km
	 * reference form, which is a vehicle burn at the reference condition.
	 */
	bool is_specific_fuel_consumption_at_output(uint8 mode) const;
	/**
	 * The transmission factor from rail work to engine or motor output work:
	 * gear/GEAR_FACTOR * power_output_ratio/GEAR_FACTOR. It is the same factor
	 * the movement's effective power uses. A zero factor means no drive.
	 */
	float32e8_t get_transmission_factor(uint8 mode) const;
	uint32 get_fuel_ref_weight_kg() const;
	uint8 get_fuel_model() const;
	uint8 get_battery_round_trip_efficiency() const { return battery_round_trip_efficiency; }
	uint8 get_fuel_cell_round_trip_efficiency() const { return fuel_cell_round_trip_efficiency; }
	/**
	 * Returns the fuel (energy) cost per unit for this vehicle's traction type
	 * at the current timeline date. Battery and fuel-cell traction use their
	 * fuel.tab cost directly when the pakset defines one; otherwise their cost
	 * is the electricity cost, because the pakset's fuel_per_kwh for the mode is
	 * the measured energy drawn per wheel-kilowatt-hour and so already includes
	 * the round trip. All other traction types use their fuel.tab cost directly.
	 */
	sint64 get_fuel_cost_per_unit() const { return get_fuel_cost_per_unit(0); }
	sint64 get_fuel_cost_per_unit(uint8 mode) const;
	sint64 get_fuel_duty_per_unit(uint8 mode = 0) const;
	sint64 get_initial_overhaul_cost() const;
	sint64 get_max_overhaul_cost() const;
	uint16 get_overhauls_before_max_cost() const { return overhauls_before_max_cost; }
	uint32 get_max_distance_between_overhauls() const { return max_distance_between_overhauls; }
	uint16 get_max_months_between_overhauls() const { return max_months_between_overhauls; }
	uint32 get_maintenance_interval_km() const { return maintenance_interval_km; }
	uint32 get_max_running_cost() const;
	uint32 get_max_running_cost(const karte_t* world) const; // Overloaded method to take obsolescence increase
	uint32 get_max_takeoffs() const { return max_takeoffs; }
	uint32 get_availability_decay_start_takeoffs() const { return availability_decay_start_takeoffs; }
	uint32 get_availability_decay_start_km() const { return availability_decay_start_km; }
	uint8 get_starting_availability() const { return starting_availability; }
	uint8 get_minimum_availability() const { return minimum_availability; }
	uint32 get_replenishment_seconds() const { return replenishment_seconds; }
	uint8 get_overhaul_month_tenths() const { return overhaul_month_tenths; }

	// Overrides from the object base for inflation
	sint64 get_value() const;
	// The same value without the cover charge that simplified maintenance
	// adds for the time a vehicle spends being maintained. The Maintenance tab
	// uses the difference between this figure and get_value().
	sint64 get_value_without_simplified_maintenance() const;
	sint64 get_base_price() const;

	// Returns the type if available, otherwise returns NULL
	const vehicle_desc_t* get_auto_upgrade_type() const;

	uint32 get_total_staff() const;
	uint32 get_total_staff_hundredths() const;
	uint32 get_total_drivers() const;
	uint32 get_total_consist_staff() const;

	uint32 get_staff_hundredths(uint8 index) const;
	uint32 get_drivers(uint8 index) const;
	uint32 get_consist_staff(uint8 index) const;
	bool has_consist_staff() const { return consist_staff.get_count() != 0; }

	// Time-based equivalents of the catering comfort bonus. The old code added
	// 5, 10, 16, 20 or 25 comfort points; the time-based values use the same
	// figures as percentage increases.
	uint16 get_adjusted_maximum_comfortable_journey(uint8 catering_level, uint8 g_class = 0) const
	{
		const uint32 base = get_maximum_comfortable_journey(g_class);
		uint32 percent = 100;
		switch (catering_level)
		{
		case 0: break;
		case 1: percent = 105; break;
		case 2: percent = 110; break;
		case 3: percent = 116; break;
		case 4: percent = 120; break;
		case 5:
		default: percent = 125; break;
		}
		return (uint16)min(65535u, (base * percent + 50u) / 100u);
	}

	uint16 get_adjusted_maximum_tolerable_journey(uint8 catering_level, uint8 g_class = 0) const
	{
		const uint32 base = get_maximum_tolerable_journey(g_class);
		uint32 percent = 100;
		switch (catering_level)
		{
		case 0: break;
		case 1: percent = 105; break;
		case 2: percent = 110; break;
		case 3: percent = 116; break;
		case 4: percent = 120; break;
		case 5:
		default: percent = 125; break;
		}
		return (uint16)min(65535u, (base * percent + 50u) / 100u);
	}

	// BG, 15.06.2009: the formula for obsolescence formerly implemented twice in get_running_cost() and get_fixed_cost()
	sint64 calc_running_cost(sint64 base_cost) const;

	uint8 get_traction_mode_count() const { return traction_mode_count ? traction_mode_count : 1; }
	const traction_mode_t &get_traction_mode(uint8 mode) const { return traction_modes[mode < get_traction_mode_count() ? mode : 0]; }

	// A traction mode consumes stored energy when it is powered and is not
	// electric: electric mode draws from the electrified way.
	bool is_consumable_traction_mode(uint8 mode) const
	{
		return mode < get_traction_mode_count()
			&& get_mode_power(mode) > 0
			&& get_mode_engine_type(mode) != electric;
	}

	replenish_method_t get_mode_replenish_method(uint8 mode) const
	{
		return get_replenish_method(get_mode_engine_type(mode));
	}

	bool get_recharge_from_electrified_way() const { return recharge_from_electrified_way; }

	uint8 get_mode_index(engine_t type) const
	{
		if ((uint8)type >= MAX_TRACTION_TYPE)
		{
			return 0xFF;
		}
		if (traction_mode_count == 0)
		{
			return engine_type == type ? 0 : 0xFF;
		}
		return mode_index_by_engine_type[(uint8)type];
	}

	bool has_traction_mode(engine_t type) const { return get_mode_index(type) != 0xFF; }

	bool has_electric_mode() const
	{
		return get_traction_type() & (1 << electric);
	}

	bool has_non_electric_mode() const
	{
		return (get_traction_type() & ~(1 << electric)) != 0;
	}

	uint32 get_mode_power(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].power : (mode == 0 ? power : 0);
	}

	uint32 get_mode_tractive_effort(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].tractive_effort : (mode == 0 ? tractive_effort : 0);
	}

	uint16 get_mode_gear(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].gear : (uint16)(mode == 0 ? gear : GEAR_FACTOR);
	}

	uint16 get_mode_power_output_ratio(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].power_output_ratio : (uint16)GEAR_FACTOR;
	}

	uint16 get_mode_force_output_ratio(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].force_output_ratio : (uint16)GEAR_FACTOR;
	}

	uint16 get_mode_topspeed(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].topspeed : (uint16)(mode == 0 ? topspeed : 0);
	}

	uint16 get_mode_range(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].range : (uint16)(mode == 0 ? range : 0);
	}

	uint32 get_mode_fuel_per_km(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].fuel_per_km : (mode == 0 ? fuel_per_km : 0);
	}

	uint32 get_mode_calibration_speed(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].calibration_speed : (mode == 0 ? calibration_speed : 0);
	}

	uint32 get_mode_cut_off_speed(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].cut_off_speed : (mode == 0 ? cut_off_speed : 0);
	}

	uint32 get_mode_fuel_per_kwh(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].fuel_per_kwh : 0;
	}

	uint8 get_mode_regen_braking_percent(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].regen_braking_percent : 0;
	}

	engine_t get_mode_engine_type(uint8 mode) const
	{
		return mode < traction_mode_count ? traction_modes[mode].engine_type : (engine_t)(mode == 0 ? engine_type : unknown);
	}

	uint16 get_topspeed() const { return get_mode_topspeed(0); }
	uint16 get_topspeed(uint8 mode) const { return get_mode_topspeed(mode); }

	float32e8_t get_power_force_ratio(uint8 mode = 0) const;

	// True when a water vehicle's thrust follows the propeller curve
	// min(F_limit, P / v): a displacement hull driven by a mechanical engine
	// with positive power. A non-displacement hull or hovercraft, a sail or bio
	// craft, and a mode with no positive power use the constant-force law.
	bool is_water_propeller(uint8 mode = 0) const;
	uint32 calc_max_power(uint8 mode, const uint32 force) const {
		return force ? (uint32)(force * get_power_force_ratio(mode)).to_sint32() : 0;
	}
	uint32 get_power(uint8 mode = 0) const {
		const uint32 mode_power = get_mode_power(mode);
		return mode_power ? mode_power : calc_max_power(mode, get_mode_tractive_effort(mode));
	}

	// The effective low-speed force in kN, after gear and force_output_ratio.
	// Where the pakset declares no tractive_effort it is derived from the
	// effective power and the force-law threshold, exactly as loaded() derives
	// it for the movement table. This getter is display and filter only; the
	// movement reads the force table built in loaded().
	uint32 get_tractive_effort(uint8 mode = 0) const;

	uint16 get_brake_force() const { return brake_force; }

	uint16 get_minimum_runway_length() const { return minimum_runway_length; }

	// The combined range of every consumable traction mode, in kilometres. The
	// modes are alternatives, so a gap is coverable by the sum of their ranges.
	// Zero means unlimited: the descriptor has no consumable mode, or one of its
	// consumable modes has no range limit.
	uint16 get_range() const
	{
		uint32 total = 0;
		for (uint8 mode = 0; mode < get_traction_mode_count(); mode++)
		{
			if (!is_consumable_traction_mode(mode))
			{
				continue;
			}
			const uint16 mode_range = get_mode_range(mode);
			if (mode_range == 0)
			{
				return 0;
			}
			total += mode_range;
		}
		return (uint16)min(total, 65535u);
	}
	uint16 get_range(uint8 mode) const { return get_mode_range(mode); }

	// returns bit flags of bidirectional and has power for drawing formation picture
	uint8 get_interactivity() const;

	/**
	 * @return introduction year
	 */
	uint16 get_intro_year_month() const { return intro_date; }

	/**
	 * @return time when no longer in production
	 */
	uint16 get_retire_year_month() const { return retire_date; }

	/**
	* @return time when the vehicle is obsolete
	* @author: jamespetts
	*/
	uint16 get_obsolete_year_month() const;

	future_state is_future (const uint16 month_now) const
	{
		return (!month_now || (intro_date - month_now <= 0)) ? current : (intro_date - month_now < 12) ? near_future : far_future;
	}


	bool will_end_prodection_soon(const uint16 month_now) const
	{
		return month_now && (retire_date - month_now) < 12 && (retire_date - month_now) > 0;
	}

	/**
	 * @ Returns true if the vehicle is no longer in production
	 */
	bool is_retired (const uint16 month_now) const
	{
		return month_now  &&  (retire_date <= month_now);
	}

	/**
	 * @ Returns true if the vehicle is obsolete
	 */
	bool is_obsolete (const uint16 month_now) const
	{
		return month_now  &&  (get_obsolete_year_month() <= month_now);
	}

	/**
	* 64 = 1.00
	* @return gear value
	*/
	uint16 get_gear() const { return get_mode_gear(0); }
	uint16 get_gear(uint8 mode) const { return get_mode_gear(mode); }

	// The per-mode output ratios in 64ths. A descriptor without a mode table
	// uses GEAR_FACTOR, which is 1.0.
	uint16 get_power_output_ratio() const { return get_mode_power_output_ratio(0); }
	uint16 get_power_output_ratio(uint8 mode) const { return get_mode_power_output_ratio(mode); }
	uint16 get_force_output_ratio() const { return get_mode_force_output_ratio(0); }
	uint16 get_force_output_ratio(uint8 mode) const { return get_mode_force_output_ratio(mode); }

	/**
	* @return engine type
	* eletric engines require an electrified way to run
	*/
	engine_t get_engine_type() const { return get_mode_engine_type(0); }
	engine_t get_engine_type(uint8 mode) const { return get_mode_engine_type(mode); }

	/**
	 * @return the vehicles length in 1/8 of the normal len
	*/
	uint8 get_length() const { return len; }

	/* Calculate the length of a group of vehicles considered as one group by the auto connect function.
	 * Use the function of convoy_t for removal. Feb, 2020 @Ranran */
	uint8 calc_auto_connection_length(bool rear_side) const;
	uint8 get_auto_connection_vehicle_count(bool rear_side) const;

	uint32 get_length_in_steps() const { return get_length() * VEHICLE_STEPS_PER_CARUNIT; }

	/*Whether this is a tilting train (and can take coerners faster
	*@author: jamespetts*/
	bool get_tilting() const { return is_tilting;	}

	// Returns whether one side of the vehicle can be "head".
	// Note: Normally the front side is checked, but it is necessary to check the rear side when vehicle is reversed or before reversing convoy. (Ranran)
	bool get_can_be_at_front(bool chk_rear_end) const {
		if (chk_rear_end ? basic_constraint_next & can_be_head : basic_constraint_prev & can_be_head) {
			return true;
		}
		return false;
	}
	// Returns whether one side of the vehicle can be "tail end".
	// Note: Normally the rear side is checked, but it is necessary to check the front side when vehicle is reversed or before reversing convoy. (Ranran)
	bool get_can_be_at_rear(bool chk_front_end) const {
		if (chk_front_end ? basic_constraint_prev & can_be_head || basic_constraint_prev & can_be_tail
			: basic_constraint_next & can_be_head || basic_constraint_next & can_be_tail)
		{
			return true;
		}
		return false;
	}
	// return basic coupling constraint flags
	uint8 get_basic_constraint_next(bool reversed = false) const { return reversed ? basic_constraint_prev : basic_constraint_next; }
	uint8 get_basic_constraint_prev(bool reversed = false) const { return reversed ? basic_constraint_next : basic_constraint_prev; }

	// the coupling constraint categories of the two faces
	const coupling_constraints_t& get_front_coupling_constraints() const { return front_coupling_constraints; }
	const coupling_constraints_t& get_rear_coupling_constraints() const { return rear_coupling_constraints; }
	bool has_coupling_constraints() const { return front_coupling_constraints.has_any() || rear_coupling_constraints.has_any(); }

	// returns status color by TIMELINE.
	// does not consider is_available_only_as_upgrade because it is a different framework than the timeline
	PIXVAL get_vehicle_status_color() const;

	float32e8_t get_air_resistance() const
	{
		// A zero value would make the cubic maximum-speed solution in
		// convoy_t::calc_max_physical_speed() divide by zero. The reader uses
		// get_air_default() when the pak does not set the key, so a stored zero
		// is not a physically meaningful "no air resistance"; use the same
		// waytype default here so every caller sees a usable value.
		return air_resistance.is_zero() ? get_air_default(wtyp) * float32e8_t::centi : air_resistance;
	}
	float32e8_t get_rolling_resistance() const { return rolling_resistance; }

	// The displacement-hull quadratic drag coefficient, in newtons per metre
	// per second squared. Zero means that the pak sets no water coefficient.
	float32e8_t get_water_resistance() const { return float32e8_t(water_resistance) * float32e8_t::centi; }

	// The cruise altitude in metres. Zero means that the pak sets no value and
	// the engine's fallback applies.
	uint16 get_cruise_altitude() const { return cruise_altitude; }

	// The taxi and ground fuel distance in tenths of a kilometre. Zero means
	// that the pak sets no value and the vehicle pays no ground fuel.
	uint16 get_ground_fuel_km_tenths() const { return ground_fuel_km_tenths; }

	const way_constraints_of_vehicle_t& get_way_constraints() const { return way_constraints; }
	const way_constraints_of_vehicle_t& get_mode_way_constraints(uint8 mode) const { return traction_modes[mode].way_constraints; }
	way_constraints_of_vehicle_t get_way_constraints(uint8 mode) const
	{
		way_constraints_of_vehicle_t combined = way_constraints;
		if (mode < traction_mode_count)
		{
			combined.add(traction_modes[mode].way_constraints);
		}
		return combined;
	}
	bool has_mode_way_constraints(uint8 mode) const
	{
		return mode < traction_mode_count
			&& (traction_modes[mode].way_constraints.get_permissive() != 0
				|| traction_modes[mode].way_constraints.get_prohibitive() != 0);
	}
	void set_way_constraints(const way_constraints_of_vehicle_t& value) { way_constraints = value; }

	/**
	* The level of catering provided by this vehicle (0 if none)
	* @author: jamespetts
	*/
	uint8 get_catering_level() const { return catering_level; }

	uint32 get_way_wear_factor() const { return way_wear_factor; }

	bool get_is_tall() const { return is_tall; }
	bool get_mixed_load_prohibition() const { return mixed_load_prohibition; }
	bool get_override_way_speed() const { return override_way_speed; }

	void set_scale(uint16 scale_factor, uint32 way_wear_factor_rail, uint32 way_wear_factor_road, uint16 standard_axle_load)
	{
		obj_desc_transport_related_t::set_scale(scale_factor);

		upgrade_price = set_scale_generic<sint64>(base_upgrade_price, scale_factor);
		if (base_upgrade_price && !upgrade_price) upgrade_price = 1;

		fixed_cost = set_scale_generic<sint64>(base_fixed_cost, scale_factor);
		if (base_fixed_cost && ! fixed_cost) fixed_cost = 1;

		initial_overhaul_cost = set_scale_generic<sint64>(base_initial_overhaul_cost, scale_factor);
		if (base_initial_overhaul_cost && !initial_overhaul_cost) initial_overhaul_cost = 1;

		max_overhaul_cost = set_scale_generic<sint64>(base_max_overhaul_cost, scale_factor);
		if (base_max_overhaul_cost && !max_overhaul_cost) max_overhaul_cost = 1;

#ifndef NETTOOL
		if(max_loading_time_seconds != 65535)
		{
			max_loading_time = (uint32)seconds_to_ticks(max_loading_time_seconds, scale_factor);
		}
		if(min_loading_time_seconds != 65535)
		{
			min_loading_time = (uint32)seconds_to_ticks(min_loading_time_seconds, scale_factor);
		}
#endif
		if(way_wear_factor == UINT32_MAX_VALUE)
		{
			// Uninitialised. Set it here, as cannot set it on reading because we need welt, and reading is static.
			uint32 power;

			switch(get_waytype())
			{
			case monorail_wt:
			case track_wt:
			case tram_wt:
			case narrowgauge_wt:
			case air_wt: // Runways should be like roads, but aircraft are so huge that it is unbalancable as such
				power = way_wear_factor_rail;
				break;
			case maglev_wt:
			case water_wt:
				power = 0;
				break;
			case road_wt:
			default:
				power = way_wear_factor_road;
				break;
			};
			if(power > 0)
			{
				uint32 axles = axle_load ? (weight / axle_load) / 1000 : 1; // Weight is in kg.
				axles = max(axles, 1);

				float32e8_t adjusted_standard_axle((uint32)axle_load, (uint32)standard_axle_load);
				const float32e8_t adjusted_standard_axle_original = adjusted_standard_axle;
				float32e8_t adjusted_standard_axle_extra((uint32)weight % (uint32)axles);
				adjusted_standard_axle_extra /= float32e8_t((uint32)1000, (uint32)1);
				const float32e8_t adjusted_standard_axle_original_extra = adjusted_standard_axle_extra;

				while(--power)
				{
					adjusted_standard_axle *= adjusted_standard_axle_original;
					adjusted_standard_axle_extra *= adjusted_standard_axle_original_extra;
				}

				// Add estimate of hammer blow for steam locomotives
				// See http://www.archive.org/stream/steelrailstheir02sellgoog/steelrailstheir02sellgoog_djvu.txt pp. 70-72 for details of this formula.
				// This assumes a 2 cylinder locomotive.
				if((get_waytype() == track_wt || get_waytype() == narrowgauge_wt) && power > 0 && engine_type == steam)
				{
					if(axle_load < 11)
					{
						if(topspeed < 90)
						{
							adjusted_standard_axle += (adjusted_standard_axle * float32e8_t((uint32)2, (uint32)3));
						}
						else
						{
							adjusted_standard_axle += (adjusted_standard_axle * float32e8_t((uint32)3, (uint32)4));
						}
					}
					else
					{
						adjusted_standard_axle += (adjusted_standard_axle * float32e8_t((uint32)26, (uint32)100));
					}
					adjusted_standard_axle_extra += (adjusted_standard_axle * float32e8_t((uint32)26, (uint32)100));
				}

				adjusted_standard_axle *= axles;
				adjusted_standard_axle += adjusted_standard_axle_extra;

				adjusted_standard_axle *= (uint32)10000;

				way_wear_factor = (uint32)adjusted_standard_axle.to_sint32();
			}
			else
			{
				way_wear_factor = 0;
			}
		}
	}

	/**
	 * Get effective force index.
	 * Steam engine's force depend on its speed.
	 * Effective force in N: force_index *welt->get_settings().get_global_power_factor() / GEAR_FACTOR
	 * @author Bernd Gabriel
	 */
	uint32 get_effective_force_index(sint32 speed /* in m/s */, uint8 mode = 0) const;
	// Interpolates between the two adjacent integer speeds in metres per second.
	uint32 get_effective_force_index(const float32e8_t &speed /* in m/s */, uint8 mode) const;
	uint32 get_effective_force_index_for_engine(sint32 speed /* in m/s */, engine_t engine) const;
	uint32 get_effective_force_index_for_engine(const float32e8_t &speed /* in m/s */, engine_t engine) const;

	/**
	 * Get effective power index.
	 * Steam engine's power depend on its speed.
	 * Effective power in W: power_index *welt->get_settings().get_global_power_factor() / GEAR_FACTOR
	 * @author Bernd Gabriel
	 */
	uint32 get_effective_power_index(sint32 speed /* in m/s */, uint8 mode = 0) const;
	// Interpolates between the two adjacent integer speeds in metres per second.
	uint32 get_effective_power_index(const float32e8_t &speed /* in m/s */, uint8 mode) const;
	uint32 get_effective_power_index_for_engine(sint32 speed /* in m/s */, engine_t engine) const;
	uint32 get_effective_power_index_for_engine(const float32e8_t &speed /* in m/s */, engine_t engine) const;

	void calc_checksum(checksum_t *chk) const;

	static uint32 get_air_default(sint8 waytype)
	{
		switch(waytype)
		{
			case track_wt:
			case tram_wt:
			case monorail_wt:		return 160L; //1.6 when read

			case narrowgauge_wt:	return 120L; //1.2 when read

			case water_wt:			return 2500L; //25 when read

			case maglev_wt:			return 145L; //1.45 when read

			case air_wt:			return 100L; //1 when read

			case road_wt:			return 15L; //0.15 when read

			default:				return 15L; //0.15 when read
		};
	}

	static uint32 get_rolling_default(sint8 waytype)
	{
		// See http://www.engineeringtoolbox.com/rolling-friction-resistance-d_1303.html
		switch(waytype)
		{
			case track_wt:
			case monorail_wt:		return 15L; //0.0015 when read

			case tram_wt:			return 60L; //0.006 when read

			case narrowgauge_wt:	return 17L; //0.0017 when read

			case air_wt:
			case water_wt:			return 10L; //0.001 when read

			case maglev_wt:			return 13L; //0.0013 when read

			default:
			case road_wt:			return 90L; //0.009 when read
		};
	}
};
#define vehicle_desc_t_defined

#endif
