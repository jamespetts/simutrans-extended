/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdio.h>
#include "../../simdebug.h"
#include "../../simconst.h"
#include "../../bauer/vehikelbauer.h"
#include "../sound_desc.h"
#include "../vehicle_desc.h"
#include "../intro_dates.h"

#include "vehicle_reader.h"
#include "../obj_node_info.h"
#include "../../network/pakset_info.h"



void vehicle_reader_t::register_obj(obj_desc_t *&data)
{
	vehicle_desc_t *desc = static_cast<vehicle_desc_t *>(data);
	vehicle_builder_t::register_desc(desc);
	obj_for_xref(get_type(), desc->get_name(), data);

	checksum_t *chk = new checksum_t();
	desc->calc_checksum(chk);
	pakset_info_t::append(desc->get_name(), get_type(), chk);
}


bool vehicle_reader_t::successfully_loaded() const
{
	return vehicle_builder_t::successfully_loaded();
}


obj_desc_t *vehicle_reader_t::read_node(FILE *fp, obj_node_info_t &node)
{
	ALLOCA(char, desc_buf, node.size);

	vehicle_desc_t *desc = new vehicle_desc_t();

	// Read data
	fread(desc_buf, node.size, 1, fp);
	char * p = desc_buf;

	// old versions of PAK files have no version stamp.
	// But we know, the higher most bit was always cleared.

	const uint16 v = decode_uint16(p);
	int version = v & 0x8000 ? v & 0x7FFF : 0;

	// Whether the read file is from Simutrans-Extended
	//@author: jamespetts
	const bool extended = version > 0 ? v & EX_VER : false;
	uint16 extended_version = 0;
	if(extended)
	{
		// Extended version to start at 0 and increment.
		version = version & EX_VER ? version & 0x3FFF : 0;
		while(version > 0x100)
		{
			version -= 0x100;
			extended_version ++;
		}
		extended_version -= 1;
		if (extended_version > 23)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "Incompatible pak file version for Simutrans-Ex, number %i", extended_version);
		}
	}

	way_constraints_of_vehicle_t way_constraints;
	bool initial_overhaul_cost_default = false;
	bool max_overhaul_cost_default = false;

	if(version == 1) {
		// Versioned node, version 1

		desc->base_cost = decode_uint32(p);
		desc->capacity = new uint16[1];
		desc->capacity[0] = decode_uint16(p);
		desc->topspeed = decode_uint16(p);
		desc->weight = decode_uint16(p);
		desc->power = decode_uint16(p);
		desc->running_cost = decode_uint16(p);

		desc->intro_date = decode_uint16(p);
		desc->gear = decode_uint8(p);

		desc->wtyp = decode_uint8(p);
		desc->sound = decode_sint8(p);
		desc->leader_count = decode_uint8(p);
		desc->trailer_count = decode_uint8(p);

		desc->retire_date = (DEFAULT_RETIRE_DATE*16);
	}
	else if(version == 2) {
		// Versioned node, version 2

		desc->base_cost = decode_uint32(p);
		desc->capacity = new uint16[1];
		desc->capacity[0] = decode_uint16(p);
		desc->topspeed = decode_uint16(p);
		desc->weight = decode_uint16(p);
		desc->power = decode_uint16(p);
		desc->running_cost = decode_uint16(p);

		desc->intro_date = decode_uint16(p);
		desc->gear = decode_uint8(p);

		desc->wtyp = decode_uint8(p);
		desc->sound = decode_sint8(p);
		desc->leader_count = decode_uint8(p);
		desc->trailer_count = decode_uint8(p);
		desc->engine_type = (vehicle_desc_t::engine_t)decode_uint8(p);

		desc->retire_date = (DEFAULT_RETIRE_DATE*16);
	}
	else if (version==3   ||  version==4  ||  version==5) {
		// Versioned node, version 3 with retire date
		// version 4 identical, just other values for the waytype
		// version 5 just uses the new scheme for data calculation

		desc->base_cost = decode_uint32(p);
		desc->capacity = new uint16[1];
		desc->capacity[0] = decode_uint16(p);
		desc->topspeed = decode_uint16(p);
		desc->weight = decode_uint16(p);
		desc->power = decode_uint16(p);
		desc->running_cost = decode_uint16(p);

		desc->intro_date = decode_uint16(p);
		desc->retire_date = decode_uint16(p);
		desc->gear = decode_uint8(p);

		desc->wtyp = decode_uint8(p);
		desc->sound = decode_sint8(p);
		desc->leader_count = decode_uint8(p);
		desc->trailer_count = decode_uint8(p);
		desc->engine_type = (vehicle_desc_t::engine_t)decode_uint8(p);
	}
	else if (version==6) {
		// version 5 just 32 bit for power and 16 Bit for gear

		desc->base_cost = decode_uint32(p);
		desc->capacity = new uint16[1];
		desc->capacity[0] = decode_uint16(p);
		desc->topspeed = decode_uint16(p);
		desc->weight = decode_uint16(p);
		desc->power = decode_uint32(p);
		desc->running_cost = decode_uint16(p);

		desc->intro_date = decode_uint16(p);
		desc->retire_date = decode_uint16(p);
		desc->gear = decode_uint16(p);

		desc->wtyp = decode_uint8(p);
		desc->sound = decode_sint8(p);
		desc->engine_type = (vehicle_desc_t::engine_t)decode_uint8(p);
		desc->leader_count = decode_uint8(p);
		desc->trailer_count = decode_uint8(p);
	}
	else if (version==7) {
		// different length of cars ...

		desc->base_cost = decode_uint32(p);
		desc->capacity = new uint16[1];
		desc->capacity[0] = decode_uint16(p);
		desc->topspeed = decode_uint16(p);
		desc->weight = decode_uint16(p);
		desc->power = decode_uint32(p);
		desc->running_cost = decode_uint16(p);

		desc->intro_date = decode_uint16(p);
		desc->retire_date = decode_uint16(p);
		desc->gear = decode_uint16(p);

		desc->wtyp = decode_uint8(p);
		desc->sound = decode_sint8(p);
		desc->engine_type = (vehicle_desc_t::engine_t)decode_uint8(p);
		desc->len = decode_uint8(p);
		desc->leader_count = decode_uint8(p);
		desc->trailer_count = decode_uint8(p);
	}
	else if (version==8) {
		// multiple freight images...

		desc->base_cost = decode_uint32(p);
		desc->capacity = new uint16[1];
		desc->capacity[0] = decode_uint16(p);
		desc->topspeed = decode_uint16(p);
		desc->weight = decode_uint16(p);
		desc->power = decode_uint32(p);
		desc->running_cost = decode_uint16(p);

		desc->intro_date = decode_uint16(p);
		desc->retire_date = decode_uint16(p);
		desc->gear = decode_uint16(p);

		desc->wtyp = decode_uint8(p);
		desc->sound = decode_sint8(p);
		desc->engine_type = (vehicle_desc_t::engine_t)decode_uint8(p);
		desc->len = decode_uint8(p);
		desc->leader_count = decode_uint8(p);
		desc->trailer_count = decode_uint8(p);
		desc->freight_image_type = decode_uint8(p);
		if(extended)
		{
			if(extended_version <= 6)
			{
				desc->classes = 1;
				desc->is_tilting = decode_uint8(p);
				way_constraints.set_permissive(decode_uint8(p));
				way_constraints.set_prohibitive(decode_uint8(p));
				desc->catering_level = decode_uint8(p);
				desc->bidirectional = decode_uint8(p);
				desc->can_lead_from_rear = decode_uint8(p);
				desc->comfort = new uint8[1];
				desc->allocate_comfort_time_arrays();
				desc->comfort[0] = decode_uint8(p);
				desc->overcrowded_capacity = decode_uint16(p);
				desc->min_loading_time = desc->max_loading_time = decode_uint16(p);
				desc->upgrades = decode_uint8(p);
				desc->base_upgrade_price = decode_uint32(p);
				desc->available_only_as_upgrade = decode_uint8(p);
				desc->brake_force = BRAKE_FORCE_UNKNOWN;
				desc->minimum_runway_length = 10;
				desc->rolling_resistance = vehicle_desc_t::get_rolling_default(desc->wtyp) * float32e8_t::ten_thousandth;
				if(extended_version == 1)
				{
					desc->base_fixed_cost = decode_uint16(p);
				}
				else if(extended_version >= 2)
				{
					desc->base_fixed_cost = decode_uint32(p);
				}
				else
				{
					desc->base_fixed_cost = DEFAULT_FIXED_VEHICLE_MAINTENANCE;
				}
				if(extended_version >= 3)
				{
					desc->tractive_effort = decode_uint16(p);
				}
				else
				{
					desc->tractive_effort = 0;
				}

				if(extended_version >=4)
				{
					uint32 air_resistance_hundreds = decode_uint16(p);
					desc->air_resistance = air_resistance_hundreds * float32e8_t::centi;
					desc->can_be_at_rear = (bool)decode_uint8(p);
					desc->increase_maintenance_after_years = decode_uint16(p);
					desc->increase_maintenance_by_percent = decode_uint16(p);
					desc->years_before_maintenance_max_reached = decode_uint8(p);
				}
				else
				{
					desc->air_resistance = vehicle_desc_t::get_air_default(desc->wtyp) * float32e8_t::centi;
					desc->can_be_at_rear = true;
					desc->increase_maintenance_after_years = 0;
					desc->increase_maintenance_by_percent = 0;
					desc->years_before_maintenance_max_reached = 0;
				}
				if(extended_version >= 5)
				{
					desc->livery_image_type = decode_uint8(p);
				}
				else
				{
					desc->livery_image_type = 0;
				}
				if(extended_version >= 6)
				{
					// With minimum and maximum loading times in seconds
					desc->min_loading_time_seconds = decode_uint16(p);
					desc->max_loading_time_seconds = decode_uint16(p);
				}
				else
				{
					desc->min_loading_time_seconds = desc->max_loading_time_seconds = 65535;
				}
				desc->is_tall = desc->wtyp==track_wt;
			}
			else
			{
				dbg->fatal( "vehicle_reader_t::read_node()","Incompatible pak file version for Simutrans-Ex, number %i", extended_version );
			}
		}
	}
	else if (version==9) {
		// new: fixed_cost (previously Extended only), loading_time, axle_load
		desc->base_cost = decode_uint32(p);
		desc->capacity = new uint16[1];
		desc->capacity[0] = decode_uint16(p);
		if(extended_version == 0)
		{
			// The new Standard datum for loading times is read here.
			desc->min_loading_time = desc->max_loading_time = decode_uint16(p);
		}
		desc->topspeed = decode_uint16(p);
		desc->weight = decode_uint16(p);
		desc->axle_load = decode_uint16(p);
		desc->power = decode_uint32(p);
		desc->running_cost = decode_uint16(p);
		if(extended_version == 0)
		{
			// Extended has this as a 32-bit integer, and reads it later.
			desc->base_fixed_cost = decode_uint16(p);
		}

		desc->intro_date = decode_uint16(p);
		desc->retire_date = decode_uint16(p);
		desc->gear = decode_uint16(p);

		desc->wtyp = decode_uint8(p);
		desc->sound = decode_sint8(p);
		desc->engine_type = (vehicle_desc_t::engine_t)decode_uint8(p);
		desc->len = decode_uint8(p);
		desc->leader_count = decode_uint8(p);
		desc->trailer_count = decode_uint8(p);
		desc->freight_image_type = decode_uint8(p);
		if(extended)
		{
			if(extended_version <= 7)
			{
				desc->classes = 1;
				desc->is_tilting = decode_uint8(p);
				way_constraints.set_permissive(decode_uint8(p));
				way_constraints.set_prohibitive(decode_uint8(p));
				desc->catering_level = decode_uint8(p);
				desc->bidirectional = decode_uint8(p);
				desc->can_lead_from_rear = decode_uint8(p);
				desc->comfort = new uint8[1];
				desc->allocate_comfort_time_arrays();
				desc->comfort[0] = decode_uint8(p);
				desc->overcrowded_capacity = decode_uint16(p);
				desc->min_loading_time = desc->max_loading_time = decode_uint16(p);
				desc->upgrades = decode_uint8(p);
				desc->base_upgrade_price = decode_uint32(p);
				desc->available_only_as_upgrade = decode_uint8(p);
				if(extended_version == 1)
				{
					desc->base_fixed_cost = decode_uint16(p);
				}
				else if(extended_version >= 2)
				{
					desc->base_fixed_cost = decode_uint32(p);
				}
				else
				{
					desc->base_fixed_cost = DEFAULT_FIXED_VEHICLE_MAINTENANCE;
				}
				if(extended_version >= 3)
				{
					desc->tractive_effort = decode_uint16(p);
				}
				else
				{
					desc->tractive_effort = 0;
				}

				if(extended_version >= 4)
				{
					uint32 air_resistance_hundreds = decode_uint16(p);
					desc->air_resistance = air_resistance_hundreds * float32e8_t::centi;
					desc->can_be_at_rear = (bool)decode_uint8(p);
					desc->increase_maintenance_after_years = decode_uint16(p);
					desc->increase_maintenance_by_percent = decode_uint16(p);
					desc->years_before_maintenance_max_reached = decode_uint8(p);
				}
				else
				{
					desc->air_resistance = vehicle_desc_t::get_air_default(desc->wtyp) * float32e8_t::centi;
					desc->can_be_at_rear = true;
					desc->increase_maintenance_after_years = 0;
					desc->increase_maintenance_by_percent = 0;
					desc->years_before_maintenance_max_reached = 0;
				}
				if(extended_version >= 5)
				{
					desc->livery_image_type = decode_uint8(p);
				}
				else
				{
					desc->livery_image_type = 0;
				}
				if(extended_version >= 6)
				{
					// With minimum and maximum loading times in seconds
					desc->min_loading_time_seconds = decode_uint16(p);
					desc->max_loading_time_seconds = decode_uint16(p);
				}
				else
				{
					desc->min_loading_time_seconds = desc->max_loading_time_seconds = 65535;
				}
				if(extended_version >= 7)
				{
					uint32 rolling_resistance_tenths_thousands = decode_uint16(p);
					desc->rolling_resistance = rolling_resistance_tenths_thousands * float32e8_t::ten_thousandth;
					desc->brake_force = decode_uint16(p);
					desc->minimum_runway_length = decode_uint16(p);
				}
				else
				{
					desc->rolling_resistance = vehicle_desc_t::get_rolling_default(desc->wtyp) * float32e8_t::ten_thousandth;
					desc->brake_force = BRAKE_FORCE_UNKNOWN;
					desc->minimum_runway_length = 10;
				}
				desc->is_tall = desc->wtyp==track_wt;
			}
			else
			{
				dbg->fatal( "vehicle_reader_t::read_node()","Incompatible pak file version for Simutrans-Ex, number %i", extended_version );
			}
		}
	}
	else if (version == 10 || version == 11) {
		// new: weight in kgs
		desc->base_cost = decode_uint32(p);

		if (extended && extended_version >= 4)
		{
			// Multiple classes, therefore multiple capacities.
			desc->classes = decode_uint8(p);
		}
		else
		{
			desc->classes = 1;
		}

		// Initialise the arrays
		desc->capacity = new uint16[desc->classes];
		desc->comfort = new uint8[desc->classes];
		desc->allocate_comfort_time_arrays();

		for (uint32 i = 0; i < desc->classes; i++)
		{
			desc->capacity[i] = decode_uint16(p);
		}

		if (!extended)
		{
			// The new Standard datum for loading times is read here.
			desc->min_loading_time = desc->max_loading_time = decode_uint16(p);
		}
		desc->topspeed = decode_uint16(p);
		desc->weight = decode_uint32(p);
		desc->axle_load = decode_uint16(p);
		desc->power = decode_uint32(p);
		desc->running_cost = decode_uint16(p);
		if (!extended)
		{
			// Extended has this as a 32-bit integer, and reads it later.
			if (version > 10) {
				// standard11: fix cost as uint32
				desc->base_fixed_cost = decode_uint32(p);
			}
			else {
				desc->base_fixed_cost = decode_uint16(p);
			}
		}

		desc->intro_date = decode_uint16(p);
		desc->retire_date = decode_uint16(p);
		desc->gear = decode_uint16(p);

		desc->wtyp = decode_uint8(p);
		if (extended_version >= 3)
		{
			desc->sound = decode_sint16(p);
		}
		else
		{
			desc->sound = decode_sint8(p);
		}
		desc->engine_type = (vehicle_desc_t::engine_t)decode_uint8(p);
		desc->len = decode_uint8(p);
		desc->leader_count = decode_uint8(p);
		desc->trailer_count = decode_uint8(p);
		desc->freight_image_type = decode_uint8(p);
		if(extended)
		{
			if(extended_version <= 23)
			{
				// NOTE: Extended version reset to 1 with incrementing of
				// Standard version to 10. Extended version 14 keeps this
				// layout and appends max_months_between_overhauls at the end.
				// Extended version 15 keeps the version 14 layout and appends
				// the traction-mode table after that field. Extended version 16
				// appends the recharge_from_electrified_way flag after the table.
				// Extended version 17 appends the work-based fuel fields.
				// Extended version 18 removes the separate fuel air-drag field.
				// Extended version 19 appends the output ratios to each mode
				// record and the water resistance and cruise altitude to the
				// vehicle tail.
				// Extended version 20 appends the taxi and ground fuel distance.
				// Versions 21 to 23 keep this layout; they append the coupling
				// constraint masks and the per-consist staff map, which are read
				// after this block.
				desc->is_tilting = decode_uint8(p);
				way_constraints.set_permissive(decode_uint8(p));
				way_constraints.set_prohibitive(decode_uint8(p));
				desc->catering_level = decode_uint8(p);
				desc->bidirectional = decode_uint8(p);
				if (extended && extended_version >= 5)
				{
					desc->basic_constraint_prev = decode_uint8(p);
				}
				else {
					desc->can_lead_from_rear = decode_uint8(p);
					desc->basic_constraint_prev = vehicle_desc_t::unknown_constraint;
				}
				for (uint32 i = 0; i < desc->classes; i++)
				{
					desc->comfort[i] = decode_uint8(p);
				}
				desc->overcrowded_capacity = decode_uint16(p);
				desc->min_loading_time = desc->max_loading_time = decode_uint16(p);
				desc->upgrades = decode_uint8(p);
				desc->base_upgrade_price = decode_uint32(p);
				desc->available_only_as_upgrade = decode_uint8(p);
				if (!extended && version == 10)
				{
					desc->base_fixed_cost = decode_uint16(p);
				}
				else
				{
					desc->base_fixed_cost = decode_uint32(p);
				}
				desc->tractive_effort = decode_uint16(p);
				uint32 air_resistance_hundreds = decode_uint16(p);
				desc->air_resistance = air_resistance_hundreds * float32e8_t::centi;
				if (extended && extended_version >= 5)
				{
					desc->basic_constraint_next = decode_uint8(p);
				}
				else
				{
					desc->can_be_at_rear = (bool)decode_uint8(p);
					desc->basic_constraint_next = vehicle_desc_t::unknown_constraint;
				}
				desc->increase_maintenance_after_years = decode_uint16(p);
				desc->increase_maintenance_by_percent = decode_uint16(p);
				desc->years_before_maintenance_max_reached = decode_uint8(p);
				desc->livery_image_type = decode_uint8(p);
				desc->min_loading_time_seconds = decode_uint16(p);
				desc->max_loading_time_seconds = decode_uint16(p);
				uint32 rolling_resistance_tenths_thousands = decode_uint16(p);
				desc->rolling_resistance = rolling_resistance_tenths_thousands * float32e8_t::ten_thousandth;
				desc->brake_force = decode_uint16(p);
				desc->minimum_runway_length = decode_uint16(p);
				if(extended_version == 0)
				{
					desc->range = 0;
					desc->way_wear_factor = UINT32_MAX_VALUE;
				}
				else
				{
					desc->range = decode_uint16(p);
					desc->way_wear_factor = decode_uint32(p);
				}
				if (extended_version > 1)
				{
					uint8 is_tall = decode_uint8(p);
					if(is_tall==0 && desc->wtyp==track_wt){
						desc->is_tall=true;
					}else{
						desc->is_tall = is_tall & 1;
					}
				}
				else
				{
					desc->is_tall = desc->wtyp==track_wt;
				}
				if (extended && extended_version >= 5)
				{
					desc->mixed_load_prohibition = decode_uint8(p);
				}
				else
				{
					desc->mixed_load_prohibition = false;
				}
				if (extended && extended_version >= 6)
				{
					desc->override_way_speed = decode_uint8(p);
				}
				else
				{
					desc->override_way_speed = false;
				}
				if (extended && extended_version >= 8)
				{
					desc->multiple_working_type = decode_uint8(p);
					desc->self_contained_catering = decode_uint8(p);
					desc->calibration_speed = decode_uint32(p);
					desc->cut_off_speed = decode_uint32(p);
					desc->fuel_per_km = decode_uint32(p);

					const uint8 total_staff_types = decode_uint8(p);

					for (uint32 i = 0; i < total_staff_types; i++)
					{
						uint8 key = decode_uint8(p);
						uint32 value = decode_uint32(p);
						desc->staff_hundredths.put(key, value);
					}

					const uint8 total_driver_types = decode_uint8(p);

					for (uint32 i = 0; i < total_driver_types; i++)
					{
						uint8 key = decode_uint8(p);
						uint32 value = decode_uint32(p);
						desc->drivers.put(key, value);
					}

					desc->base_initial_overhaul_cost = decode_uint32(p);
					if (desc->base_initial_overhaul_cost == UINT32_MAX_VALUE)
					{
						initial_overhaul_cost_default = true;
						desc->base_initial_overhaul_cost = desc->base_cost / 5;
					}
					desc->base_max_overhaul_cost = decode_uint32(p);
					if (desc->base_max_overhaul_cost == 65535)
					{
						max_overhaul_cost_default = true;
						desc->base_max_overhaul_cost = desc->base_initial_overhaul_cost;
					}

					desc->overhauls_before_max_cost = decode_uint16(p);
					desc->max_distance_between_overhauls = decode_uint32(p);
					desc->max_takeoffs = decode_uint32(p);
					desc->availability_decay_start_km = decode_uint32(p);
					desc->starting_availability = decode_uint8(p);
					desc->minimum_availability = decode_uint8(p);
					desc->replenishment_seconds = decode_uint32(p);
					desc->max_running_cost = decode_uint16(p);
					desc->auto_upgrade_index = decode_uint8(p);
					desc->maintenance_interval_km = decode_uint32(p);
					desc->overhaul_month_tenths = decode_uint8(p);
					desc->availability_decay_start_takeoffs = decode_uint32(p);
				}
				if (extended && extended_version >= 9)
				{
					// The battery round-trip efficiency as an integer
					// percentage (e.g. 85 = 85%). A pakset authoring aid for
					// deriving the mode's fuel_per_kwh; the engine does not apply
					// it. See battery_round_trip_efficiency in vehicle_desc.h for
					// reference values.
					desc->battery_round_trip_efficiency = decode_uint8(p);
				}
				if (extended && extended_version >= 10)
				{
					// The fuel-cell round-trip efficiency as an integer
					// percentage (e.g. 40 = 40%). A pakset authoring aid for
					// deriving the mode's fuel_per_kwh; the engine does not apply
					// it. See fuel_cell_round_trip_efficiency in vehicle_desc.h.
					desc->fuel_cell_round_trip_efficiency = decode_uint8(p);
				}
				if (extended && extended_version >= 11)
				{
					for (uint8 i = 0; i < desc->classes; i++)
					{
						desc->maximum_comfortable_journey[i] = decode_uint16(p);
					}
					for (uint8 i = 0; i < desc->classes; i++)
					{
						desc->maximum_tolerable_journey[i] = decode_uint16(p);
					}
				}
				// We do not need the "else", as all of the new values are header initialised.
			}
			else
			{
				dbg->fatal( "vehicle_reader_t::read_node()","Incompatible pak file version for Simutrans-Ex, number %i", extended_version );
			}
		}
	}
	else {
		if(  version!=0  ) {
			dbg->fatal( "vehicle_reader_t::read_node()","Do not know how to handle version=%i", version );
		}
		// old node, version 0

		desc->wtyp = (sint8)v;
		desc->capacity[0] = decode_uint16(p);
		desc->base_cost = decode_uint32(p);
		desc->topspeed = decode_uint16(p);
		desc->weight = decode_uint16(p);
		desc->power = decode_uint16(p);
		desc->running_cost = decode_uint16(p);
		desc->sound = decode_sint16(p);
		desc->leader_count = (sint8)decode_uint16(p);
		desc->trailer_count = (sint8)decode_uint16(p);

		desc->intro_date = DEFAULT_INTRO_DATE*16;
		desc->retire_date = (DEFAULT_RETIRE_DATE*16);
		desc->gear = 64;
	}

	if (desc->max_running_cost == 65535)
	{
		desc->max_running_cost = desc->running_cost * 3u;
		if (desc->max_running_cost < desc->running_cost) // Detect integer overflow
		{
			desc->max_running_cost = 65535;
		}
	}

	// correct the engine type for old vehicles
	if(version<2) {
		// steam eangines usually have a sound of 3
		// electric engines will be overridden further down ...
		desc->engine_type = (desc->sound==3) ? vehicle_desc_t::steam : vehicle_desc_t::diesel;
	}

	//change the vehicle type
	if(version<4) {
		if(desc->wtyp==4) {
			desc->engine_type = vehicle_desc_t::electric;
			desc->wtyp = 1;
		}
		// convert to new standard
		static const waytype_t convert_from_old[8]={road_wt, track_wt, water_wt, air_wt, invalid_wt, monorail_wt, invalid_wt, tram_wt };
		desc->wtyp = convert_from_old[desc->wtyp];
	}

	// before version 5 dates were based on base 12 ...
	if(version<5) {
		uint16 date=desc->intro_date;
		desc->intro_date = (date/16)*12 + (date%16);
		date=desc->retire_date;
		desc->retire_date = (date/16)*12 + (date%16);
	}

	// before the length was always 1/8 (=half a tile)
	if(version<7) {
		desc->len = CARUNITS_PER_TILE/2;
	}

	// adjust length for different offset step sizes (which may arise in future)
	desc->len *= OBJECT_OFFSET_STEPS/CARUNITS_PER_TILE;

	// before version 8 vehicles could only have one freight image in each direction
	if(version<8) {
		desc->freight_image_type=0;
	}

	if(!extended)
	{
		// Default values for items not in the standard vehicle format.
		desc->classes = 1;
		desc->is_tilting = false;
		desc->catering_level = 0;
		desc->bidirectional = false;
		desc->can_lead_from_rear = false;
		desc->comfort = new uint8[1];
		desc->allocate_comfort_time_arrays();
		desc->comfort[0] = 100;
		desc->overcrowded_capacity = 0;
		desc->tractive_effort = 0;

		switch(desc->get_waytype())
		{
		default:
		case tram_wt:
		case road_wt:
			desc->min_loading_time = desc->max_loading_time = 2000;
			break;

		case monorail_wt:
		case maglev_wt:
		case narrowgauge_wt:
		case track_wt:
			desc->min_loading_time = desc->max_loading_time = 4000;
			break;

		case water_wt:
			desc->min_loading_time = desc->max_loading_time = 20000;
			break;

		case air_wt:
			desc->min_loading_time = desc->max_loading_time = 30000;
			break;
		}

		desc->air_resistance = vehicle_desc_t::get_air_default(desc->wtyp) * float32e8_t::centi;
		desc->rolling_resistance = vehicle_desc_t::get_rolling_default(desc->wtyp) * float32e8_t::ten_thousandth;
		desc->upgrades = 0;
		desc->base_upgrade_price = desc->base_cost;
		desc->available_only_as_upgrade = false;
		desc->base_fixed_cost = DEFAULT_FIXED_VEHICLE_MAINTENANCE;
		desc->can_be_at_rear = true;
		desc->increase_maintenance_after_years = 0;
		desc->increase_maintenance_by_percent = 0;
		desc->years_before_maintenance_max_reached = 0;
		desc->livery_image_type = 0;
		desc->min_loading_time_seconds = 20;
		desc->max_loading_time_seconds = 60;
		desc->brake_force = BRAKE_FORCE_UNKNOWN;
		desc->minimum_runway_length = 10;
		desc->range = 0;
		desc->way_wear_factor = 1;
		desc->is_tall = desc->wtyp==track_wt;
		desc->basic_constraint_prev = vehicle_desc_t::unknown_constraint;
		desc->basic_constraint_next = vehicle_desc_t::unknown_constraint;
		desc->mixed_load_prohibition = false;
		desc->override_way_speed = false;
	}
	desc->set_way_constraints(way_constraints);

	if(version<9) {
		desc->base_fixed_cost = 0;
		desc->axle_load = desc->weight;
	}

	// old weights were tons
	if(version<10) {
		desc->weight *= 1000;
		desc->range = 0;
		desc->way_wear_factor = UINT32_MAX_VALUE;
	}

	// Convert flag
	if (version<11 || (version == 11 && extended && extended_version < 5)) {
		if (desc->can_lead_from_rear == true && desc->bidirectional == false) {
			desc->bidirectional = true;
		}
	}

	if (!extended || version < 11 || (version == 11 && extended && extended_version < 7)) {
		desc->accommodation_classes = 0;
	}

	if(desc->sound==LOAD_SOUND) {
		uint8 len=decode_sint8(p);
		char wavname[256];
		wavname[len] = 0;
		for(uint8 i=0; i<len; i++) {
			wavname[i] = decode_sint8(p);
		}
		desc->sound = (sint16)sound_desc_t::get_sound_id(wavname);
DBG_MESSAGE("vehicle_reader_t::register_obj()","sound %s to %i",wavname,desc->sound);
	}
	else if(desc->sound>=0  &&  desc->sound<=MAX_OLD_SOUNDS) {
		sint16 old_id = desc->sound;
		desc->sound = (sint16)sound_desc_t::get_compatible_sound_id(old_id);
DBG_MESSAGE("vehicle_reader_t::register_obj()","old sound %i to %i",old_id,desc->sound);
	}

	if (extended && extended_version >= 12)
	{
		// Extended version 12 appends 64-bit cost and upgrade price
		// after the existing version 11 layout and any sound file name.
		if (p + 16 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated appended price fields");
		}
		desc->base_cost = decode_uint64(p);
		desc->base_upgrade_price = decode_uint64(p);

		// The default overhaul costs were derived from the 32-bit
		// base_cost above. Re-derive them from the 64-bit value.
		if (initial_overhaul_cost_default)
		{
			desc->base_initial_overhaul_cost = desc->base_cost / 5;
		}
		if (max_overhaul_cost_default)
		{
			desc->base_max_overhaul_cost = desc->base_initial_overhaul_cost;
		}
	}

	if (extended && extended_version >= 13)
	{
		// Extended version 13 appends the signed 64-bit fixed monthly cost and
		// the signed 64-bit initial and maximum overhaul costs after the
		// version 12 cost64/upgrade64 pair.
		if (p + 24 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated appended fixed and overhaul cost fields for extended version 13");
		}
		const sint64 fixed_cost64 = decode_sint64(p);
		const sint64 initial_overhaul_cost64 = decode_sint64(p);
		const sint64 max_overhaul_cost64 = decode_sint64(p);

		// A fixed monthly cost has no derived default: a pak that omits it
		// means zero, which the writer stores as SINT64_MAX_VALUE in the
		// appended field.
		desc->base_fixed_cost = fixed_cost64 == SINT64_MAX_VALUE ? DEFAULT_FIXED_VEHICLE_MAINTENANCE : fixed_cost64;

		// The version 12 block above already derived an absent initial
		// overhaul cost from the 64-bit base_cost. An appended initial cost
		// that is not the sentinel is a real cost and overrides that
		// derivation, even when its low 32 bits equal the old 32-bit
		// sentinel. The maximum overhaul cost has no sentinel: the writer
		// stores UINT32_MAX_VALUE when the pak omits it, and the reader stores
		// that as a real maximum because the 65535 branch above did not match.
		if (initial_overhaul_cost64 != SINT64_MAX_VALUE)
		{
			desc->base_initial_overhaul_cost = initial_overhaul_cost64;
		}
		desc->base_max_overhaul_cost = max_overhaul_cost64;
	}

	if (extended && extended_version >= 14)
	{
		// Extended version 14 appends the maximum number of months between
		// overhauls after the version 13 cost tail.
		if (p + 2 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated max_months_between_overhauls field for extended version 14");
		}
		desc->max_months_between_overhauls = decode_uint16(p);
	}

	if (extended && extended_version >= 15)
	{
		// Extended version 15 appends the traction-mode table.
		if (p + 1 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated traction-mode count for extended version 15");
		}
		const uint8 mode_count = decode_uint8(p);
		if (mode_count == 0 || mode_count > vehicle_desc_t::MAX_TRACTION_MODES)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "invalid traction-mode count %u for extended version 15", mode_count);
		}
		if (p + mode_count * (extended_version >= 19 ? 31 : 27) > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated traction-mode table for extended version %i", extended_version);
		}
		desc->traction_mode_count = mode_count;
		for (uint8 i = 0; i < mode_count; i++)
		{
			vehicle_desc_t::traction_mode_t &mode = desc->traction_modes[i];
			mode.engine_type = (vehicle_desc_t::engine_t)decode_uint8(p);
			mode.power = decode_uint32(p);
			mode.tractive_effort = decode_uint16(p);
			mode.gear = decode_uint16(p);
			mode.topspeed = decode_uint16(p);
			mode.range = decode_uint16(p);
			mode.fuel_per_km = decode_uint32(p);
			mode.calibration_speed = decode_uint32(p);
			mode.cut_off_speed = decode_uint32(p);
			mode.way_constraints.set_permissive(decode_uint8(p));
			mode.way_constraints.set_prohibitive(decode_uint8(p));
			if (extended_version >= 19)
			{
				mode.power_output_ratio = decode_uint16(p);
				mode.force_output_ratio = decode_uint16(p);
			}
		}

		// The main body is the mode 0 compatibility copy. Keep the scalar
		// fields consistent with the authoritative table.
		const vehicle_desc_t::traction_mode_t &mode0 = desc->traction_modes[0];
		desc->engine_type = mode0.engine_type;
		desc->power = mode0.power;
		desc->tractive_effort = mode0.tractive_effort;
		desc->gear = mode0.gear;
		desc->topspeed = mode0.topspeed;
		desc->range = mode0.range;
		desc->fuel_per_km = mode0.fuel_per_km;
		desc->calibration_speed = mode0.calibration_speed;
		desc->cut_off_speed = mode0.cut_off_speed;
	}

	if (extended && extended_version >= 16)
	{
		// Extended version 16 appends whether the vehicle's battery and fuel
		// cell modes may recharge from an electrified way.
		if (p + 1 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated recharge flag for extended version 16");
		}
		desc->recharge_from_electrified_way = decode_uint8(p) != 0;
	}

	if (extended && extended_version >= 17)
	{
		// Extended version 17 appends the work-based fuel model after the
		// version 16 recharge flag: one specific consumption, auxiliary rate
		// and regenerative share per mode, then the vehicle-wide reference
		// mass and force law. Version 17 also stored a separate fuel air-drag
		// override; version 18 removed it and the fuel charge reads the
		// vehicle's air_resistance instead. The version 17 bytes are read and
		// discarded so that a version 17 pak still loads.
		const uint32 mode_count = desc->traction_mode_count;
		const uint32 tail_bytes = mode_count * 9 + 5 + (extended_version == 17 ? 2 : 0);
		if (mode_count == 0 || p + tail_bytes > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated fuel-model fields for extended version %i", extended_version);
		}
		for (uint32 i = 0; i < mode_count; i++)
		{
			vehicle_desc_t::traction_mode_t &mode = desc->traction_modes[i];
			mode.fuel_per_kwh = decode_uint32(p);
			mode.aux_fuel_per_hour = decode_uint32(p);
			mode.regen_braking_percent = decode_uint8(p);
			if (mode.regen_braking_percent > 100)
			{
				dbg->fatal("vehicle_reader_t::read_node()", "invalid regenerative-braking share %u for extended version 17", mode.regen_braking_percent);
			}
		}
		desc->fuel_ref_weight = decode_uint32(p);
		desc->fuel_model = decode_uint8(p);
		if (desc->fuel_model > vehicle_desc_t::fuel_model_lighter_than_air)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "invalid fuel model %u for extended version 17", desc->fuel_model);
		}
		if (extended_version == 17)
		{
			// The obsolete separate air-drag override, superseded by
			// air_resistance.
			(void)decode_uint16(p);
		}
	}

	if (extended && extended_version >= 19)
	{
		// Extended version 19 appends the uint32 water drag coefficient and the
		// uint16 cruise altitude after the version 17 fuel-model tail. The
		// per-mode output ratios are stored in the mode records above.
		if (p + 6 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated water resistance and cruise altitude for extended version 19");
		}
		desc->water_resistance = decode_uint32(p);
		desc->cruise_altitude = decode_uint16(p);
	}

	if (extended && extended_version >= 20)
	{
		// Extended version 20 appends the taxi and ground fuel distance after
		// the cruise altitude, in tenths of a kilometre.
		if (p + 2 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated ground fuel distance for extended version 20");
		}
		desc->ground_fuel_km_tenths = decode_uint16(p);
	}

	if (extended && extended_version >= 21 && extended_version < 23)
	{
		// Extended version 21 appends the coupling constraint categories of the
		// two faces: provides, requires and requires_any of the front face, then
		// the same three of the rear face, each as a 16-bit mask.
		if (p + 12 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated coupling constraint masks for extended version 21");
		}
		desc->front_coupling_constraints.set_provides(decode_uint16(p));
		desc->front_coupling_constraints.set_requires(decode_uint16(p));
		desc->front_coupling_constraints.set_requires_any(decode_uint16(p));
		desc->rear_coupling_constraints.set_provides(decode_uint16(p));
		desc->rear_coupling_constraints.set_requires(decode_uint16(p));
		desc->rear_coupling_constraints.set_requires_any(decode_uint16(p));
	}

	if (extended && extended_version >= 23)
	{
		// Extended version 23 stores the same six masks as 32-bit values,
		// followed by the per-consist staff section of extended version 22.
		if (p + 24 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated coupling constraint masks for extended version 23");
		}
		desc->front_coupling_constraints.set_provides(decode_uint32(p));
		desc->front_coupling_constraints.set_requires(decode_uint32(p));
		desc->front_coupling_constraints.set_requires_any(decode_uint32(p));
		desc->rear_coupling_constraints.set_provides(decode_uint32(p));
		desc->rear_coupling_constraints.set_requires(decode_uint32(p));
		desc->rear_coupling_constraints.set_requires_any(decode_uint32(p));
	}

	if (extended && extended_version >= 22)
	{
		// Extended version 22 appends the staff who are needed once per consist
		// rather than once per vehicle, in the same map encoding as the earlier
		// staff maps.
		if (p + 1 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated per-consist staff count for extended version 22");
		}
		const uint8 total_consist_staff_types = decode_uint8(p);
		if (p + total_consist_staff_types * 5 > desc_buf + node.size)
		{
			dbg->fatal("vehicle_reader_t::read_node()", "truncated per-consist staff map for extended version 22");
		}
		for (uint32 i = 0; i < total_consist_staff_types; i++)
		{
			const uint8 key = decode_uint8(p);
			const uint32 value = decode_uint32(p);
			desc->consist_staff.put(key, value);
		}
	}

	desc->loaded();

	DBG_DEBUG("vehicle_reader_t::read_node()",
		"version=%d "
		"way=%d classes=%d capacity=%d comfort=%d cost=%lld topspeed=%d weight=%g axle_load=%d power=%d "
		"betrieb=%d sound=%d vor=%d nach=%d "
		"date=%d/%d gear=%d engine_type=%d len=%d is_tilting=%d mixed_load_prohibition=%d catering_level=%d "
		"way_constraints_permissive=%d way_constraints_prohibitive%d bidirectional%d can_lead_from_rear%d coupling_constraint%d",
		version,
		desc->wtyp,
		desc->classes,
		desc->capacity[0],
		desc->comfort[0],
		(long long)desc->base_cost,
		desc->topspeed,
		desc->weight/1000.0,
		desc->axle_load,
		desc->power,
		desc->running_cost,
		desc->sound,
		desc->leader_count,
		desc->trailer_count,
		(desc->intro_date%12)+1,
		desc->intro_date/12,
		desc->gear,
		desc->engine_type,
		desc->len,
		desc->is_tilting,
		desc->mixed_load_prohibition,
		desc->override_way_speed,
		desc->catering_level,
		desc->get_way_constraints().get_permissive(),
		desc->get_way_constraints().get_prohibitive(),
		desc->bidirectional,
		desc->basic_constraint_prev,
		desc->basic_constraint_next);

	return desc;
}
