/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdlib.h>
#include <cmath>
#include "../../utils/simstring.h"
#include "../../dataobj/tabfile.h"
#include "../vehicle_desc.h"
#include "../sound_desc.h"
#include "../../boden/wege/weg.h"
#include "obj_pak_exception.h"
#include "obj_node.h"
#include "text_writer.h"
#include "xref_writer.h"
#include "imagelist_writer.h"
#include "imagelist2d_writer.h"
#include "imagelist3d_writer.h"
#include "get_waytype.h"
#include "vehicle_writer.h"

using std::string;


static uint16 read_comfort_time(tabfileobj_t &obj, const char *base_name, uint8 class_index)
{
	char key[128];

	sprintf(key, "%s_minutes[%u]", base_name, class_index);
	const char *minutes = obj.get(key);
	if (class_index == 0 && (*minutes == 0))
	{
		sprintf(key, "%s_minutes", base_name);
		minutes = obj.get(key);
	}

	sprintf(key, "%s_tenths[%u]", base_name, class_index);
	const char *tenths = obj.get(key);
	if (class_index == 0 && (*tenths == 0))
	{
		sprintf(key, "%s_tenths", base_name);
		tenths = obj.get(key);
	}

	const bool has_minutes = minutes != NULL && *minutes != 0;
	const bool has_tenths = tenths != NULL && *tenths != 0;
	if (has_minutes && has_tenths)
	{
		dbg->fatal(obj_writer_t::last_name, "%s: specify only one of the _minutes and _tenths forms", base_name);
	}
	if (has_tenths)
	{
		return (uint16)atoi(tenths);
	}
	if (has_minutes)
	{
		return (uint16)(atoi(minutes) * 10);
	}
	return 0;
}


static char *trim_ascii(char *text)
{
	while (*text == ' ' || *text == '\t')
	{
		text++;
	}
	char *end = text + strlen(text);
	while (end > text && (end[-1] == ' ' || end[-1] == '\t'))
	{
		*--end = 0;
	}
	return text;
}

static uint8 parse_engine_types(tabfileobj_t &obj, vehicle_desc_t::engine_t *types)
{
	const char *text = obj.get("engine_type");
	if (*text == 0)
	{
		return 0;
	}
	char buffer[256];
	tstrncpy(buffer, text, sizeof(buffer));
	char *comment = strchr(buffer, '#');
	if (comment != NULL)
	{
		*comment = 0;
	}
	uint8 count = 0;
	char *token = strtok(buffer, ",");
	while (token != NULL)
	{
		char *name = trim_ascii(token);
		const vehicle_desc_t::engine_t type = vehicle_desc_t::get_engine_type(name);
		if (type == vehicle_desc_t::unknown)
		{
			dbg->fatal(obj_writer_t::last_name, "unknown engine type '%s' in engine_type list", name);
		}
		if (count >= vehicle_desc_t::MAX_TRACTION_MODES)
		{
			dbg->fatal(obj_writer_t::last_name, "more than %u traction modes", vehicle_desc_t::MAX_TRACTION_MODES);
		}
		for (uint8 i = 0; i < count; i++)
		{
			if (types[i] == type)
			{
				dbg->fatal(obj_writer_t::last_name, "duplicate engine type '%s' in engine_type list", name);
			}
		}
		types[count++] = type;
		token = strtok(NULL, ",");
	}

	uint8 battery_index = 0xFF;
	bool has_electric = false;
	for (uint8 i = 0; i < count; i++)
	{
		if (types[i] == vehicle_desc_t::electric)
		{
			has_electric = true;
		}
		else if (types[i] == vehicle_desc_t::battery && battery_index == 0xFF)
		{
			battery_index = i;
		}
	}
	if (has_electric && types[0] != vehicle_desc_t::electric)
	{
		dbg->fatal(obj_writer_t::last_name, "electric traction must be the first engine_type");
	}
	if (battery_index != 0xFF)
	{
		for (uint8 i = 0; i < battery_index; i++)
		{
			if (types[i] != vehicle_desc_t::electric)
			{
				dbg->fatal(obj_writer_t::last_name, "battery traction must precede every non-electric engine_type");
			}
		}
	}
	return count;
}

static void parse_mode_values(tabfileobj_t &obj, const char *key, uint32 *values, uint8 mode_count, uint32 def)
{
	for (uint8 i = 0; i < mode_count; i++)
	{
		values[i] = def;
	}
	const char *text = obj.get(key);
	if (*text == 0)
	{
		return;
	}
	char buffer[512];
	tstrncpy(buffer, text, sizeof(buffer));
	char *comment = strchr(buffer, '#');
	if (comment != NULL)
	{
		*comment = 0;
	}
	uint8 count = 0;
	char *token = strtok(buffer, ",");
	while (token != NULL)
	{
		if (count >= mode_count)
		{
			dbg->fatal(obj_writer_t::last_name, "%s has more values than the %u engine_type modes", key, mode_count);
		}
		values[count++] = (uint32)strtoul(trim_ascii(token), NULL, 10);
		token = strtok(NULL, ",");
	}
	if (count == 1)
	{
		for (uint8 i = 1; i < mode_count; i++)
		{
			values[i] = values[0];
		}
	}
	else if (count != mode_count)
	{
		dbg->fatal(obj_writer_t::last_name, "%s has %u values but engine_type declares %u modes", key, count, mode_count);
	}
}

// Reads the categories of one coupling constraint mask. The key is the mask
// name and the face in brackets followed by a slot, e.g.
// "coupling_constraint_provides[front][0]"; the value of each such key is the
// number of the category to set, as for way constraints. A value outside the
// mask is reported and ignored.
static coupling_constraints_mask read_coupling_constraint_mask(tabfileobj_t &obj, const char *mask_name, const char *face)
{
	coupling_constraints_mask mask = 0;
	for (uint8 i = 0; i < coupling_constraints_t::get_count(); i++)
	{
		char key[64];
		sprintf(key, "%s[%s][%u]", mask_name, face, (unsigned)i);
		const sint32 category = obj.get_int(key, -1);
		if (category >= 0 && (uint32)category < coupling_constraints_t::get_count())
		{
			mask |= (coupling_constraints_mask)1 << category;
		}
		else if (category != -1)
		{
			dbg->warning(obj_writer_t::last_name, "coupling constraint category %i in %s[%s] is outside the range 0 to %u and is ignored",
				(int)category, mask_name, face, (unsigned)(coupling_constraints_t::get_count() - 1));
		}
	}
	return mask;
}

/**
 * Writes vehicle node data to file
 *
 * NOTE: The data must be written in _exactly_
 * the same sequence as it is to be read in the
 * relevant reader file. The "total_len" field is
 * the length in bytes of the VHCL node of the
 * pak file. The VHCL node is the first node
 * beneath the header node, and contains all of
 * the _numerical_ information about the vehicle,
 * such as the introduction date, running costs,
 * etc.. Text (including filenames of sound files),
 * and graphics are _not_ part of the VHCL node,
 * and therefore do not count towards total length.
 * Furthermore, the third argument to the node.write
 * method must ascend sequentially with the number
 * of bytes written so far (up 1 for a uint8, 2 for
 * a uint16, 4 for a uint32 and so forth). Failure
 * to observe these rules will result in data
 * corruption and errors when the pak file is read
 * by the main program.
 * @author of note: jamespetts
 */
void vehicle_writer_t::write_obj(FILE* fp, obj_node_t& parent, tabfileobj_t& obj)
{
	int i;
	uint8  uv8;

	// The fixed fields and the always-written version 12 to 14 appended tails
	// occupy 185 bytes. The per-class data (capacity, comfort and journey
	// times), the optional sound name, staff and driver entries, and the
	// optional version 15 to 19 tails are added below.
	int total_len = 185;

	// The per-vehicle and the per-consist staff maps use this shape.
	typedef inthashtable_tpl<uint8, uint32, N_BAGS_SMALL> staff_map;

	vehicle_desc_t::engine_t engine_types[vehicle_desc_t::MAX_TRACTION_MODES];
	const uint8 declared_mode_count = parse_engine_types(obj, engine_types);
	const uint8 mode_count = declared_mode_count ? declared_mode_count : 1;
	if (declared_mode_count == 0)
	{
		engine_types[0] = vehicle_desc_t::unknown;
	}

	bool has_mode_constraints = false;
	for (uint8 mode = 0; mode < declared_mode_count && !has_mode_constraints; mode++)
	{
		for (uint8 bit = 0; bit < 8; bit++)
		{
			char key[64];
			sprintf(key, "way_constraint_permissive_mode[%u][%u]", mode, bit);
			if (obj.get_int(key, 255) < 8)
			{
				has_mode_constraints = true;
				break;
			}
			sprintf(key, "way_constraint_prohibitive_mode[%u][%u]", mode, bit);
			if (obj.get_int(key, 255) < 8)
			{
				has_mode_constraints = true;
				break;
			}
		}
	}
	bool write_mode_table = declared_mode_count > 1 || has_mode_constraints;
	const int recharge_setting = obj.get_int("recharge_from_electrified_way", -1);
	const bool recharge_from_electrified_way = recharge_setting != 0;
	bool write_recharge_flag = recharge_setting >= 0;

	const char *const fuel_model_keys[] =
	{
		"fuel_per_kwh", "aux_fuel_per_hour", "regen_braking_percent",
		"fuel_ref_weight", "fuel_model"
	};
	bool write_fuel_model_tail = false;
	for (uint8 key = 0; key < lengthof(fuel_model_keys); key++)
	{
		const char *const value = obj.get(fuel_model_keys[key]);
		if (value != NULL && *value != 0)
		{
			write_fuel_model_tail = true;
			break;
		}
	}
	if (write_fuel_model_tail)
	{
		// Extended version 18 appends the work-based fuel fields after the
		// version 16 recharge flag, so the mode table and the flag are present
		// even for a single-mode descriptor that declares only a fuel key.
		write_mode_table = true;
		write_recharge_flag = true;
	}
	const char *const version_19_keys[] =
	{
		"power_output_ratio", "force_output_ratio", "water_resistance",
		"cruise_altitude_meters", "cruise_altitude_feet"
	};
	bool write_version_19_tail = false;
	for (uint8 key = 0; key < lengthof(version_19_keys); key++)
	{
		const char *const value = obj.get(version_19_keys[key]);
		if (value != NULL && *value != 0)
		{
			write_version_19_tail = true;
			break;
		}
	}
	// The per-consist staff map: whole persons per staff type who are needed
	// once per consist rather than once per vehicle.
	staff_map consist_staff_types;
	uint8 consist_staff_index = 0;
	do
	{
		char buf[36];
		sprintf(buf, "consist_staff[%u]", consist_staff_index);
		const uint32 number = obj.get_int(buf, UINT32_MAX_VALUE);
		if (number != UINT32_MAX_VALUE)
		{
			consist_staff_types.put(consist_staff_index, number);
		}
	} while (consist_staff_index++ < 255);
	bool write_consist_staff_tail = consist_staff_types.get_count() > 0;

	// The coupling constraint categories of the two faces.
	const coupling_constraints_mask front_provides = read_coupling_constraint_mask(obj, "coupling_constraint_provides", "front");
	const coupling_constraints_mask front_requires = read_coupling_constraint_mask(obj, "coupling_constraint_requires", "front");
	const coupling_constraints_mask front_requires_any = read_coupling_constraint_mask(obj, "coupling_constraint_requires_any", "front");
	const coupling_constraints_mask rear_provides = read_coupling_constraint_mask(obj, "coupling_constraint_provides", "rear");
	const coupling_constraints_mask rear_requires = read_coupling_constraint_mask(obj, "coupling_constraint_requires", "rear");
	const coupling_constraints_mask rear_requires_any = read_coupling_constraint_mask(obj, "coupling_constraint_requires_any", "rear");
	const bool write_coupling_constraints_tail =
		front_provides || front_requires || front_requires_any
		|| rear_provides || rear_requires || rear_requires_any;
	// Version 23 stores the six masks as 32-bit values before the version 22
	// staff section. A vehicle that declares coupling categories therefore
	// carries that section with a zero count when it declares no per-consist
	// staff.
	const bool write_version_23_tail = write_coupling_constraints_tail;
	if (write_version_23_tail)
	{
		write_consist_staff_tail = true;
	}

	// The taxi and ground fuel distance needs the version 20 layout, which
	// contains the version 19 water resistance and cruise altitude fields.
	// The coupling constraints and the per-consist staff are appended after
	// the version 20 tail, so a vehicle that declares either carries the
	// whole version 15 to 20 chain.
	bool write_version_20_tail = *obj.get("ground_fuel_km") != 0 || write_coupling_constraints_tail || write_consist_staff_tail;
	if (write_version_20_tail)
	{
		write_version_19_tail = true;
	}
	if (write_version_19_tail)
	{
		// The version 19 layout contains the version 15 mode table, the
		// version 16 recharge flag and the version 17 fuel-model tail, so all
		// three are present even for a single-mode descriptor.
		write_mode_table = true;
		write_recharge_flag = true;
		write_fuel_model_tail = true;
	}
	if (write_mode_table)
	{
		total_len += 1 + mode_count * 27;
		if (write_version_19_tail)
		{
			total_len += mode_count * 4;
		}
	}
	if (write_recharge_flag)
	{
		total_len += 1;
	}
	if (write_fuel_model_tail)
	{
		total_len += mode_count * 9 + 5;
	}
	if (write_version_19_tail)
	{
		total_len += 6;
	}
	if (write_version_20_tail)
	{
		total_len += 2;
	}
	if (write_coupling_constraints_tail)
	{
		total_len += 6 * sizeof(uint32);
	}
	if (write_consist_staff_tail)
	{
		total_len += 1 + consist_staff_types.get_count() * 5;
	}

	uint32 mode_power[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_tractive_effort[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_gear[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_topspeed[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_range[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_fuel_per_km[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_calibration_speed[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_cut_off_speed[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_fuel_per_kwh[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_aux_fuel_per_hour[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_regen_braking_percent[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_power_output_ratio[vehicle_desc_t::MAX_TRACTION_MODES];
	uint32 mode_force_output_ratio[vehicle_desc_t::MAX_TRACTION_MODES];
	parse_mode_values(obj, "power", mode_power, mode_count, 0);
	parse_mode_values(obj, "tractive_effort", mode_tractive_effort, mode_count, 0);
	parse_mode_values(obj, "gear", mode_gear, mode_count, 100);
	parse_mode_values(obj, "power_output_ratio", mode_power_output_ratio, mode_count, 100);
	parse_mode_values(obj, "force_output_ratio", mode_force_output_ratio, mode_count, 100);
	parse_mode_values(obj, "speed", mode_topspeed, mode_count, 0);
	parse_mode_values(obj, "range", mode_range, mode_count, 0);
	parse_mode_values(obj, "fuel_per_km", mode_fuel_per_km, mode_count, 0);
	parse_mode_values(obj, "calibration_speed", mode_calibration_speed, mode_count, 0);
	parse_mode_values(obj, "cut_off_speed", mode_cut_off_speed, mode_count, 0);
	parse_mode_values(obj, "fuel_per_kwh", mode_fuel_per_kwh, mode_count, 0);
	parse_mode_values(obj, "aux_fuel_per_hour", mode_aux_fuel_per_hour, mode_count, 0);
	parse_mode_values(obj, "regen_braking_percent", mode_regen_braking_percent, mode_count, 0);

	// fuel_per_kwh and fuel_per_km are two measured forms of the same specific
	// consumption, so a mode may carry only one of them. The legacy
	// fuel_per_kwh == 1 marker, which the engine pairs with a measured
	// fuel_per_km for old compiled paks, is not exempt: makeobj requires new
	// paks to carry one measured form.
	for (uint8 mode = 0; mode < mode_count; mode++)
	{
		if (mode_fuel_per_kwh[mode] != 0 && mode_fuel_per_km[mode] != 0)
		{
			dbg->fatal(obj_writer_t::last_name,
				"mode %u (%s): fuel_per_kwh (%u) and fuel_per_km (%u) are two measured forms of the same specific consumption; set only one",
				(unsigned)mode,
				vehicle_desc_t::get_engine_type_string((uint8)engine_types[mode]),
				(unsigned)mode_fuel_per_kwh[mode],
				(unsigned)mode_fuel_per_km[mode]);
		}
	}

	// must be done here, since it may affect the len of the header!
	string sound_str = ltrim( obj.get("sound") );
	sint16 sound_id=NO_SOUND;
	if (!sound_str.empty()) {
		// ok, there is some sound
		sound_id = atoi(sound_str.c_str());
		if (sound_id == 0 && sound_str[0] == '0') {
			sound_id = 0;
			sound_str = "";
		}
		else if (sound_id != 0) {
			// old style id
			sound_str = "";
		}
		if (!sound_str.empty()) {
			sound_id = LOAD_SOUND;
			total_len += sound_str.size() + 1;
		}
	}

	// The maximum payload of the vehicle, by each class that the vehicle
	// accommodates. If this is not specified, class 0 will be assumed.

	// This must be done here, as it will affect the length of the header.

	uint32 current_class_capacity;
	vector_tpl<uint16> class_capacities(1);

	uint8 j = 0;
	do
	{
		// Check for multiple classes with a separate capacity each
		char buf[13];
		sprintf(buf, "payload[%u]", j);
		current_class_capacity = obj.get_int(buf, UINT32_MAX_VALUE);
		if (current_class_capacity == UINT32_MAX_VALUE)
		{
			if (j == 0)
			{
				// If there are no class defined capacities, look for the old/basic
				// keyword defining a single capacity.
				class_capacities.append(obj.get_int("payload", 0));
			}
			break;
		}
		else
		{
			class_capacities.append(current_class_capacity);
		}
	} while (j++ < 255);

	// Two capacity bytes, one comfort byte and four journey-time bytes per
	// class.
	total_len += 7 * class_capacities.get_count();

	// This must also be done here, as it will affect the length of the header.
	uint32 current_staff_number;
	staff_map staff_types;

	j = 0;

	do
	{
		// Check for multiple staff types with a separate number of workers each
		char buf[36];
		sprintf(buf, "staff[%u]", j);
		current_staff_number = obj.get_int(buf, UINT32_MAX_VALUE);

		if (current_staff_number != UINT32_MAX_VALUE)
		{
			staff_types.put(j, current_staff_number * 100);
			// Increase the length of the header by 5 for each additional
			// staff type stored: one for type number and four for the quantity of staff.
			total_len += 5;
		}

		sprintf(buf, "staff_hundredths[%u]", j);
		current_staff_number = obj.get_int(buf, UINT32_MAX_VALUE);

		if (current_staff_number != UINT32_MAX_VALUE)
		{
			staff_types.put(j, current_staff_number);
			// Increase the length of the header by 5 for each additional
			// staff type stored: one for type number and four for the quantity of staff.
			total_len += 5;
		}

	} while (j++ < 255);

	j = 0;
	uint32 current_driver_number;
	staff_map driver_types;

	do
	{
		// Check for multiple driver types with a separate number of workers each
		char buf[36];
		sprintf(buf, "driver[%u]", j);
		current_driver_number = obj.get_int(buf, UINT32_MAX_VALUE);

		if (current_driver_number != UINT32_MAX_VALUE)
		{
			driver_types.put(j, current_driver_number);
			// Increase the length of the header by 5 for each additional
			// driver type stored: one for type number and four for the quantity of conductors.
			total_len += 5;
		}
	} while (j++ < 255);

	obj_node_t node(this, total_len, &parent);

	write_head(fp, node, obj);

	// This variable counts the number of bytes written so far in the file semi-automatically.
	// It is important that data be read back in exactly the same order as they were written.
	uint16 pos = 0;

	// Version needs high bit set as trigger -> this is required
	// as marker because formerly nodes were unversioned
	uint16 version = 0x800B;

	// This is the overlay flag for Simutrans-Extended
	// This sets the *second* highest bit to 1.
	version |= EX_VER;

	// Finally, this is the extended version number. This is *added*
	// to the standard version number, to be subtracted again when read.
	// Start at 0x100 and increment in hundreds (hex).
	// Counting can restart at 0x100 if the Standard version increases.
	// Standard 10, 0x100 - everything from minimum runway length and earlier.
	// Standard 10, 0x200 - range, wear factor.
	// Standard 10, 0x300 - whether tall (for height restricted bridges)
	// Standard 11, 0x400 - 16-bit sound
	// Standard 11, 0x500 - classes
	// Standard 11, 0x600 - prev=any, cab_setting
	// Standard 11, 0x700 - override_way_speed
	// Standard 11, 0x800 - accommodation name
	// Standard 11, 0x900 - multiple working type, staff specification, self-contained catering, fuel, overhauls, maintenance
	// Standard 11, 0xA00 - battery round trip efficiency
	// Standard 11, 0xB00 - fuel cell round trip efficiency
	// Standard 11, 0xC00 - maximum comfortable/tolerable journey times
	// Standard 11, 0xD00 - 64-bit cost and upgrade price appended at the end
	// Standard 11, 0xE00 - 64-bit fixed cost and overhaul costs appended at the end
	// Standard 11, 0xF00 - maximum months between overhauls appended at the end
	// Standard 11, 0x1000 - traction-mode table appended at the end
	// Standard 11, 0x1100 - recharge_from_electrified_way flag after the table
	// Standard 11, 0x1200 - work-based fuel fields after the recharge flag
	// Standard 11, 0x1300 - fuel air-drag override removed
	// Standard 11, 0x1400 - mode output ratios, water resistance and cruise altitude
	// Standard 11, 0x1500 - taxi and ground fuel distance
	// Standard 11, 0x1600 - coupling constraint categories of the two faces
	// Standard 11, 0x1700 - staff required once per consist
	// Standard 11, 0x1800 - 32-bit coupling constraint masks
	version += write_version_23_tail ? 0x1800 : (write_consist_staff_tail ? 0x1700 : (write_version_20_tail ? 0x1500 : (write_version_19_tail ? 0x1400 : (write_fuel_model_tail ? 0x1300 : (write_recharge_flag ? 0x1100 : (write_mode_table ? 0x1000 : 0xF00))))));

	node.write_uint16(fp, version, pos);

	pos += sizeof(uint16);

	// Price of this vehicle in cent
	sint64 cost = obj.get_int64_exact("cost", 0);
	node.write_uint32(fp, (uint32)cost, pos);
	pos += sizeof(uint32);

	// The number of classes.
	uint8 number_of_classes = min(255, class_capacities.get_count());
	node.write_uint8(fp, number_of_classes, pos);
	pos += sizeof(uint8);

	// Capacities by class
	FOR(vector_tpl<uint16>, capacity, class_capacities)
	{
		node.write_uint16(fp, capacity, pos);
		pos += sizeof(uint16);
	}

	/*
	* This duplicates a system used in Extended for some time.
	* The keyword is the same.
	*
	// ms per loading/unloading everything
	uint16 loading_time = obj.get_int("loading_time", 1000 );
	node.write_uint16(fp, loading_time, pos);
	pos += sizeof(uint16);
	*/

	// Top speed of this vehicle. Must be greater than 0
	uint16 topspeed = (uint16)mode_topspeed[0];
	node.write_uint16(fp, topspeed, pos);
	pos += sizeof(topspeed);

	// Total weight of this vehicle in tons
	const char *weight_str = obj.get("weight");
	uint32 weight = (uint32)(atof( weight_str )*1000.0 + 0.5);
	node.write_uint32(fp, weight, pos);
	pos += sizeof(uint32);

	char const* const waytype_name = obj.get("waytype");
	waytype_t   const waytype      = get_waytype(waytype_name);

	// For automatic calculation of axle load
	// (optional). This value is not written to file.
	const uint8 axles_default = waytype == water_wt || waytype == maglev_wt ? 1 : 2;
	const uint8 axles = obj.get_int("axles", axles_default);

	// axle_load (determine ways usage)
	uint16 axle_load = obj.get_int("axle_load", (weight / axles) / 1000);
	node.write_uint16(fp, axle_load, pos);
	pos += sizeof(uint16);

	// Power of this vehicle in KW
	uint32 power = mode_power[0];
	node.write_uint32(fp, power, pos);
	pos += sizeof(uint32);

	// Running costs, given in cent per square
	uint16 running_cost = obj.get_int("runningcost", 0);
	node.write_uint16(fp, running_cost, pos);
	pos += sizeof(uint16);

	/*
	* uint16 size used in Standard. Stored in a different position
	* in the file in Extended, and is a uint32.
	*
	// monthly maintenance
	uint16 fixed_cost = obj.get_int("fixed_cost", 0);
	node.write_uint16(fp, fixed_cost, pos);
	pos += sizeof(uint16);*/

	// Introduction date (year * 12 + month)
	uint16 intro_date  = obj.get_int("intro_year", DEFAULT_INTRO_DATE) * 12;
	intro_date += obj.get_int("intro_month", 1) - 1;
	node.write_uint16(fp, intro_date, pos);
	pos += sizeof(uint16);

	// retire date (year * 12 + month)
	uint16 retire_date = obj.get_int("retire_year", DEFAULT_RETIRE_DATE) * 12;
	retire_date += obj.get_int("retire_month", 1) - 1;
	node.write_uint16(fp, retire_date, pos);
	pos += sizeof(uint16);

	// Engine gear (power multiplier)
	uint16 gear = (uint16)((mode_gear[0] * 64) / 100);
	node.write_uint16(fp, gear, pos);
	pos += sizeof(uint16);

	// Type of way this vehicle drives on
	// These need to be earlier for the purposes of axle loads.
	// char const* const waytype_name = obj.get("waytype");
	// waytype_t   const waytype      = get_waytype(waytype_name);
	uv8 = waytype != overheadlines_wt ? waytype : track_wt;
	node.write_uint8(fp, uv8, pos);
	pos += sizeof(uint8);

	// sound id byte
	node.write_sint16(fp, sound_id, pos);
	pos += sizeof(sint16); // Was sint8

	// engine
	if (waytype == overheadlines_wt) {
		// compatibility for old style DAT files
		uv8 = vehicle_desc_t::electric;
	}
	else {
		uv8 = (uint8)engine_types[0];
	}
	node.write_uint8(fp, uv8, pos);
	pos += sizeof(uint8);

	// the length (default 8)
	uint8 length = obj.get_int("length", 8);
	node.write_uint8(fp, length, pos);
	pos += sizeof(uint8);

	// The freight type
	const char* freight = obj.get("freight");
	if (!*freight) {
		freight = "None";
	}
	xref_writer_t::instance()->write_obj(fp, node, obj_good, freight, true);
	xref_writer_t::instance()->write_obj(fp, node, obj_smoke, obj.get("smoke"), false);

	// Now comes the Image-list
	static const char* const dir_codes[] = {
		"s", "w", "sw", "se", "n", "e", "ne", "nw"
	};
	slist_tpl<string> emptykeys;
	slist_tpl<slist_tpl<string> > freightkeys;
	slist_tpl<string> freightkeys_old;
	slist_tpl<slist_tpl<string> > liverykeys_empty;
	slist_tpl<slist_tpl<string> > liverykeys_freight_old;
	slist_tpl<slist_tpl<slist_tpl<string> > > liverykeys_freight;
	string str;

	int  freight_image_type  = 0;
	int	 livery_max	  = 0;
	bool has_8_images = false;

	// first: find out how many freight and liveries
	bool multiple_livery_freight_images_detected = false;
	for (int j = 0; j < 127; j++)
	{
		// Freight with multiple types and multiple liveries
		for (i = 0; i < 127; i++)
		{
			char buf[64];
			sprintf(buf, "freightimage[%d][%s][%d]", i, dir_codes[0], j);
			str = obj.get(buf);
			if (str.empty())
			{
				freight_image_type = max(freight_image_type, i);

				// Do not increment livery_max here, as this will double count:
				// liveries for loaded vehicles should be the same as for unloaded vehicles,
				// and the liveries will have been counted already in empty images.
				break;
			}
			else
			{
				multiple_livery_freight_images_detected = true;
			}
		}
		if (!multiple_livery_freight_images_detected)
		{
			break;
		}
	}

	if (!multiple_livery_freight_images_detected)
	{
		for (i = 0; i < 127; i++)
		{
			// Freight with multiple types and single liveries
			char buf[40];
			sprintf(buf, "freightimage[%d][%s]", i, dir_codes[0]);
			str = obj.get(buf);
			if (str.empty())
			{
				freight_image_type = i;
				break;
			}
		}
	}

	for (i = 0; i < 127; i++)
	{
		// Empty images with multiple liveries
		char buf[40];
		sprintf(buf, "emptyimage[%s][%d]", dir_codes[0], i);
		str = obj.get(buf);
		if(str.empty())
		{
			livery_max += i;
			break;
		}
	}

	// Freight with a single type and multiple liveries
	uint8 basic_freight_images = 0;
	for (i = 0; i < 127; i++)
	{
		char buf[40];
		sprintf(buf, "freightimage[%s][%d]", dir_codes[0], i);
		str = obj.get(buf);
		if(str.empty())
		{
			// Do not increment livery_max here, as this will double count:
			// liveries for loaded vehicles should be the same as for unloaded vehicles,
			// and the liveries will have been counted already in empty images.
			basic_freight_images = i;
			break;
		}
	}

	// Freight with a single type and single liveries
	for (i = 0; i < 127; i++)
	{
		char buf[40];
		sprintf(buf, "freightimage[%s]", dir_codes[0]);
		str = obj.get(buf);
		if(str.empty())
		{
			break;
		}
	}

	// now load the images strings
	for (i = 0; i < 8; i++)
	{
		char buf[64];

		// Hajodoc: Empty vehicle image for direction, direction in "s", "w", "sw", "se", asymmetric vehicles need also "n", "e", "ne", "nw"
		if (livery_max == 0)
		{
			// Empty images without multiple liveries
			sprintf(buf, "emptyimage[%s]", dir_codes[i]);
			str = obj.get(buf);
			if(!str.empty())
			{
				emptykeys.append(str);
				if (i >= 4)
				{
					has_8_images = true;
				}
			}
			else
			{
				// stop when empty string is found
				break;
			}
		}
		else
		{
			// Empty images with multiple liveries
			liverykeys_empty.append();
			for(int livery = 0; livery < livery_max; livery++)
			{
				sprintf(buf, "emptyimage[%s][%d]", dir_codes[i], livery);
				str = obj.get(buf);
				if(!str.empty())
				{
					liverykeys_empty.at(i).append(str);
					if (i >= 4)
					{
						has_8_images = true;
					}
				}
				else
				{
					// stop when empty string is found
					break;
				}

			}
		}

		if (freight_image_type == 0 && livery_max == 0)
		{
			// a single freight image
			// old style definition - just [direction]
			sprintf(buf, "freightimage[%s]", dir_codes[i]);
			str = obj.get(buf);
			if(!str.empty())
			{
				printf("Appending freightimage[%s]\n", dir_codes[i]);
				freightkeys_old.append(str);
			}
		}
		else if (freight_image_type > 0 && livery_max == 0)
		{
			freightkeys.append();
			for(int freight = 0; freight < freight_image_type; freight++)
			{
				sprintf(buf, "freightimage[%d][%s]", freight, dir_codes[i]);
				str = obj.get(buf);
				if (str.empty()) {
					dbg->fatal( "Vehicle", "Missing freightimage[%d][%s]!", freight, dir_codes[i]);
				}
				freightkeys.at(i).append(str);
			}
		}
		else if(freight_image_type == 0 && livery_max > 0)
		{
			// a single freight image
			// old style definition - just [direction]
			// With liveries
			liverykeys_freight_old.append();
			for(int livery = 0; livery < livery_max; livery++)
			{
				sprintf(buf, "freightimage[%s][%d]", dir_codes[i], livery);
				str = obj.get(buf);
				if(str.empty())
				{
					break;
				}
				printf("Appending freightimage[%s][%d]", dir_codes[i], livery);
				liverykeys_freight_old.at(i).append(str);
			}
		}
		else if (freight_image_type > 0 && livery_max > 0)
		{
			// Liveries *and* freight
			liverykeys_freight.append();
			for(int livery = 0; livery < livery_max; livery++)
			{
				liverykeys_freight.at(i).append(); // See http://forum.simutrans.com/index.php?topic=9841.0
				for(int freight = 0; freight < freight_image_type; freight++)
				{
					sprintf(buf, "freightimage[%d][%s][%d]", freight, dir_codes[i], livery);
					str = obj.get(buf);
					if(str.empty())
					{
						break;
						dbg->fatal("Vehicle", "\nMissing freightimage[%d][%s][%d]!\n", freight, dir_codes[i], livery);
						fflush(NULL);
						exit(1);
					}
					liverykeys_freight.at(i).at(livery).append(str);
				}
			}
		}
		else
		{
			// This should never be reached.
			dbg->fatal("Vehicle", "Unknown error");
			exit(1);
		}
	}

	// added more error checks
	if (has_8_images && emptykeys.get_count() < 8 && liverykeys_empty.get_count() < 8)
	{
		dbg->fatal( "Vehicle", "Missing images (must be either 4 or 8 directions (but %i found)!)\n", emptykeys.get_count() + liverykeys_empty.get_count());
	}

	if (!(freightkeys_old.empty() || liverykeys_freight_old.empty()) && (emptykeys.get_count() != freightkeys_old.get_count() || liverykeys_empty.get_count() != liverykeys_freight_old.get_count()))
	{
		dbg->fatal( "Vehicle", "Missing freigthimages (must be either 4 or 8 directions (but %i found)!)\n", freightkeys_old.get_count());
	}

	if(livery_max == 0)
	{
		// Empty images, no multiple liveries
		imagelist_writer_t::instance()->write_obj(fp, node, emptykeys);
	}
	else
	{
		// Empty images, multiple liveries
		imagelist2d_writer_t::instance()->write_obj(fp, node, liverykeys_empty);
	}

	if (freight_image_type > 0 && livery_max == 0)
	{
		// Multiple freight images, no multiple liveries
		imagelist2d_writer_t::instance()->write_obj(fp, node, freightkeys);
	}
	else if(freight_image_type > 0 && livery_max > 0)
	{
		// Multiple frieght images, multiple liveries
		//fprintf(stderr, "Writing %d multiple livery multiple type freight images\n", (liverykeys_freight.get_count() * liverykeys_freight.front().get_count() * liverykeys_freight.front().front().get_count()));
		imagelist3d_writer_t::instance()->write_obj(fp, node, liverykeys_freight);
		//fprintf(stderr, "Completed\n");
	}
	else if(freight_image_type == 0 && livery_max > 0 && basic_freight_images > 0)
	{
		// Single freight images, multiple liveries
		//fprintf(stderr, "Writing %d single type multiple livery freight images\n", liverykeys_freight_old.get_count() * liverykeys_freight_old.front().get_count());
		imagelist2d_writer_t::instance()->write_obj(fp, node, liverykeys_freight_old);
		freight_image_type = 255; // To indicate that there are indeed single freight images and multiple liveries available.
		//fprintf(stderr, "Completed\n");
	}
	else if(freight_image_type == 0 && freight_image_type < 255 && livery_max == 0)
	{
		// Single freight images, no multiple liveries
		if (freightkeys_old.get_count() == emptykeys.get_count())
		{
			imagelist_writer_t::instance()->write_obj(fp, node, freightkeys_old);
		}
		else
		{
			// really empty list ...
			xref_writer_t::instance()->write_obj(fp, node, obj_imagelist, "", false);
		}
	}

	// following/leader vehicle constrains
	// can_lead_from_rear is deprecated but used for conversion processing to maintain compatibility
	uint8 bidirectional = (obj.get_int("bidirectional", 0));
	uint8 can_lead_from_rear = (obj.get_int("can_lead_from_rear", 0));
	if (can_lead_from_rear) { bidirectional = 1; }

	uint8 has_front_cab = (obj.get_int("has_front_cab", 255));
	uint8 has_rear_cab = (obj.get_int("has_rear_cab", 255));
	uint8 basic_constraint_prev = 0;
	uint8 basic_constraint_next = 0;

	uint8 leader_count = 0;
	bool can_be_at_front = true;
	bool found;
	bool prev_has_none = false;
	do {
		char buf[40];

		// Constraints for previous vehicles, "none" means only suitable at front of an convoi
		sprintf(buf, "constraint[prev][%d]", leader_count);

		str = obj.get(buf);
		found = !str.empty();
		if (found) {
			if (!STRICMP(str.c_str(), "none")) {
				str = "";
				prev_has_none = true;
			}
			if (!STRICMP(str.c_str(), "any"))
			{
				// "Any" should not be specified with anything else.
				can_be_at_front = false;
				break;
			}
			else
			{
				xref_writer_t::instance()->write_obj(fp, node, obj_vehicle, str.c_str(), false);
				leader_count++;
			}
		}
	} while (found);

	// set front-end flags
	if (can_be_at_front) {
		if (!leader_count) {
			basic_constraint_prev |= vehicle_desc_t::can_be_tail; // no constraint setting = free
			if (has_front_cab) {
				basic_constraint_prev |= vehicle_desc_t::can_be_head;
			}
		}
		else if (prev_has_none) {
			basic_constraint_prev |= vehicle_desc_t::can_be_tail;
			if (!bidirectional || can_lead_from_rear || has_front_cab) {
				basic_constraint_prev |= vehicle_desc_t::can_be_head;
			}
			if (leader_count == 1) {
				basic_constraint_prev |= vehicle_desc_t::unconnectable;
			}
		}
		else {
			// intermediate side
			if (leader_count == 1) {
				basic_constraint_prev |= vehicle_desc_t::intermediate_unique;
			}
		}
	}
	// auto setting
	if (has_front_cab == 255) {
		if (!power && bidirectional && !can_lead_from_rear) {
			basic_constraint_prev &= ~vehicle_desc_t::can_be_head; // brake van
		}
	}

	uint8 trailer_count = 0;
	bool can_be_at_end = true;
	bool next_has_none = false;
	do {
		char buf[40];

		// Constraints for next vehicle, "none" to disallow any followers
		sprintf(buf, "constraint[next][%d]", trailer_count);

		str = obj.get(buf);

		found = !str.empty();
		if (found)
		{
			if (!STRICMP(str.c_str(), "none"))
			{
				str = "";
				next_has_none = true;
			}
			if(!STRICMP(str.c_str(), "any"))
			{
				// "Any" should not be specified with anything else.
				can_be_at_end = false;
				break;
			}
			else
			{
				xref_writer_t::instance()->write_obj(fp, node, obj_vehicle, str.c_str(), false);
				trailer_count++;
			}
		}
	} while (found);

	// set back-end flags
	if (can_be_at_end) {
		if (!trailer_count) {
			basic_constraint_next |= vehicle_desc_t::can_be_tail; // no constraint setting = free
			if (has_rear_cab) {
				basic_constraint_next |= vehicle_desc_t::can_be_head;
			}
		}
		else if (next_has_none) {
			basic_constraint_next |= vehicle_desc_t::can_be_tail;
			if (has_rear_cab || can_lead_from_rear) {
				basic_constraint_next |= vehicle_desc_t::can_be_head;
			}
			if (trailer_count == 1) {
				basic_constraint_next |= vehicle_desc_t::unconnectable;
			}
		}
		else {
			// intermediate side
			if (trailer_count == 1) {
				basic_constraint_next |= vehicle_desc_t::intermediate_unique;
			}
		}
	}
	// auto setting (support old dat)
	if (has_rear_cab == 255 && (basic_constraint_next & vehicle_desc_t::can_be_head)) {
		if ((bidirectional && !can_lead_from_rear && !power) || !bidirectional) {
			basic_constraint_next &= ~vehicle_desc_t::can_be_head; // brake van or single derection vehicle
		}
	}

	// Upgrades: these are the vehicle types to which this vehicle
	// can be upgraded. "None" means that it cannot be upgraded.
	// @author: jamespetts
	uint8 upgrades = 0;
	do
	{
		char buf[40];
		sprintf(buf, "upgrade[%d]", upgrades);
		str = obj.get(buf);
		found = !str.empty();
		if (found)
		{
			if (!STRICMP(str.c_str(), "none"))
			{
				str = "";
			}
			else
			{
				xref_writer_t::instance()->write_obj(fp, node, obj_vehicle, str.c_str(), false);
				upgrades++;
			}
		}
	} while (found);

	uint8 accommo_class = 0;
	FORX(vector_tpl<uint16>, capacity, class_capacities, accommo_class++)
	{
		if (!capacity) { continue; }
		char buf[128];
		sprintf(buf, "accommodation_name[%d]", accommo_class);
		str = obj.get(buf);
		if (str.empty()) {
			text_writer_t::instance()->write_obj(fp, node, "\0");
		}
		else {
			text_writer_t::instance()->write_obj(fp, node, str.c_str());
		}
	}

	// multiple freight image types - define what good uses each index
	// good without index will be an error
	if(freight_image_type < 255)
	{
		for (i = 0; i <= freight_image_type; i++)
		{
			char buf[40];
			sprintf(buf, "freightimagetype[%d]", i);
			str = obj.get(buf);
			if (i == freight_image_type)
			{
				// check for superflous definitions
				if(!str.empty())
				{
					dbg->warning( obj_writer_t::last_name, "More freightimagetype (%i) than freight_images (%i)!", i, freight_image_type);
					fflush(NULL);
				}
				break;
			}
			if(str.empty())
			{
				dbg->fatal( obj_writer_t::last_name, "Missing freightimagetype[%i] for %i freight_images!", i, freight_image_type + 1);
				exit(1);
			}
			xref_writer_t::instance()->write_obj(fp, node, obj_good, str.c_str(), false);
		}
	}

	// multiple liveries - define what liveries use each index
	// liveries without an index will be an error
	for (i = 0; i <= livery_max; i++)
	{
		char buf[128];
		sprintf(buf, "liverytype[%d]", i);
		str = obj.get(buf);
		if (i == livery_max)
		{
			// check for superflous definitions
			if(!str.empty())
			{
				dbg->fatal( obj_writer_t::last_name, "More livery types (%i) than liveries (%i)!", i, livery_max);
				fflush(NULL);
			}
			break;
		}
		if (str.size() == 0) {
			dbg->fatal( obj_writer_t::last_name, "Missing liverytype[%i] for %i liveries!", i, livery_max + 1);
		}
		text_writer_t::instance()->write_obj(fp, node, str.c_str());
	}

	// if no index defined then add default as vehicle good
	// if not using freight images then store zero string
	if (freight_image_type > 0 && freight_image_type < 255)
	{
		xref_writer_t::instance()->write_obj(fp, node, obj_good, freight, false);
	}

	if (livery_max > 0)
	{
		text_writer_t::instance()->write_obj(fp, node, "default");
	}

	node.write_sint8(fp, leader_count, pos);
	pos += sizeof(sint8);
	node.write_sint8(fp, trailer_count, pos);
	pos += sizeof(sint8);
	node.write_uint8(fp, (uint8) freight_image_type, pos);
	pos += sizeof(uint8);

	// Whether this is a tilting train
	// int
	//@author: jamespetts
	uint8 tilting = (obj.get_int("is_tilting", 0));
	node.write_uint8(fp, tilting, pos);
	pos += sizeof(uint8);

	// Way constraints
	// One byte for permissive, one byte for prohibitive.
	// Therefore, 8 possible constraints of each type.
	// Permissive: way allows vehicles with matching constraint:
	// vehicles not allowed on any other sort of way. Vehicles
	// without that constraint also allowed on the way.
	// Prohibitive: way allows only vehicles with matching constraint:
	// vehicles with matching constraint allowed on other sorts of way.
	// @author: jamespetts

	uint8 permissive_way_constraints = 0;
	uint8 prohibitive_way_constraints = 0;
	char buf_permissive[60];
	char buf_prohibitive[60];
	//Read the values from a file, and put them into an array.
	for(uint8 i = 0; i < 8; i++)
	{
		sprintf(buf_permissive, "way_constraint_permissive[%d]", i);
		sprintf(buf_prohibitive, "way_constraint_prohibitive[%d]", i);
		uint8 tmp_permissive = (obj.get_int(buf_permissive, 255));
		uint8 tmp_prohibitive = (obj.get_int(buf_prohibitive, 255));

		//Compress values into a single byte using bitwise OR.
		if(tmp_permissive < 8)
		{
			permissive_way_constraints = (tmp_permissive > 0) ? permissive_way_constraints | (uint8)pow(2, (double)tmp_permissive) : permissive_way_constraints | 1;
		}
		if(tmp_prohibitive < 8)
		{
			prohibitive_way_constraints = (tmp_prohibitive > 0) ? prohibitive_way_constraints | (uint8)pow(2, (double)tmp_prohibitive) : prohibitive_way_constraints | 1;
		}
	}
	node.write_uint8(fp, permissive_way_constraints, pos);
	pos += sizeof(uint8);
	node.write_uint8(fp, prohibitive_way_constraints, pos);
	pos += sizeof(uint8);

	uint8 mode_permissive[vehicle_desc_t::MAX_TRACTION_MODES] = { 0 };
	uint8 mode_prohibitive[vehicle_desc_t::MAX_TRACTION_MODES] = { 0 };
	for (uint8 mode = 0; mode < declared_mode_count; mode++)
	{
		for (uint8 bit = 0; bit < 8; bit++)
		{
			char mode_buf[80];
			sprintf(mode_buf, "way_constraint_permissive_mode[%u][%u]", mode, bit);
			const uint8 tmp_permissive = (obj.get_int(mode_buf, 255));
			sprintf(mode_buf, "way_constraint_prohibitive_mode[%u][%u]", mode, bit);
			const uint8 tmp_prohibitive = (obj.get_int(mode_buf, 255));
			if (tmp_permissive < 8)
			{
				mode_permissive[mode] |= (uint8)(1 << tmp_permissive);
			}
			if (tmp_prohibitive < 8)
			{
				mode_prohibitive[mode] |= (uint8)(1 << tmp_prohibitive);
			}
		}
	}

	// Catering level. 0 = no catering.
	// Higher numbers, better catering.
	// Catering boosts passenger revenue.
	// @author: jamespetts
	uint8 catering_level = (obj.get_int("catering_level", 0));
	node.write_uint8(fp, catering_level, pos);
	pos += sizeof(uint8);

	//Reverseing settings.
	//@author: jamespetts

	// Bidirectional: vehicle can travel backwards without turning around.
	// Function is disabled for road and air vehicles.
	node.write_uint8(fp, bidirectional, pos);
	pos += sizeof(uint8);

	// Can lead from rear: train can run backwards without turning around.
	//node.write_uint8(fp, can_lead_from_rear, pos);
	node.write_uint8(fp, basic_constraint_prev, pos);
	pos += sizeof(uint8);

	// Passenger comfort rating - affects revenue on longer journies.
	// Now segregated by class of passenger.
	//@author: jamespetts
	uint32 current_class_comfort;
	uint8 last_comfort = 100;
	for (uint32 i = 0; i < number_of_classes; i++)
	{
		// Check for multiple classes with a separate capacity each
		char buf[12];
		sprintf(buf, "comfort[%u]", i);
		current_class_comfort = obj.get_int(buf, UINT32_MAX_VALUE);
		if (current_class_comfort == UINT32_MAX_VALUE)
		{
			if (i == 0)
			{
				// If there are no class defined capacities, look for the old/basic
				// keyword defining a single level of comfort.
				uint8 comfort = (obj.get_int("comfort", 100));
				node.write_uint8(fp, comfort, pos);
				last_comfort = comfort;
				pos += sizeof(uint8);
			}
			else
			{
				// It is essential to write the same number of comfort
				// entries as payload entries, as this is what the
				// reader expects.
				node.write_uint8(fp, last_comfort, pos);
				pos += sizeof(uint8);
			}
		}
		else
		{
			node.write_uint8(fp, (uint8)current_class_comfort, pos);
			pos += sizeof(uint8);
		}
	}


	// Overcrowded capacity - can take this much *in addition to* normal capacity,
	// but revenue will be lower and dwell times higher. Mainly for passengers.
	// A single overcrowded capacity is maintained in spite of multiple classes
	// as it is not necessary to have different classes of, in effect, standing
	// passengers.

	//@author: jamespetts
	uint16 overcrowded_capacity = (obj.get_int("overcrowded_capacity", 0));
	node.write_uint16(fp, overcrowded_capacity, pos);
	pos += sizeof(uint16);

	// The time in ms that it takes the vehicle to load and unload at stations (i.e.,
	// the dwell time). The default is 2,000 because that is the value used in
	// Simutrans-Standard. This is the old system, and is superceded by a min/max
	// loading time now.
	//@author: jamespetts

	uint16 default_loading_time;
	uint8 default_overhaul_month_tenths;

	switch(waytype)
	{
		default:
		case tram_wt:
		case road_wt:
			default_loading_time = 2000;
			default_overhaul_month_tenths = 10;
			break;

		case monorail_wt:
		case maglev_wt:
		case narrowgauge_wt:
		case track_wt:
			default_loading_time = 4000;
			default_overhaul_month_tenths = 20;
			break;

		case water_wt:
			default_loading_time = 20000;
			default_overhaul_month_tenths = 25;
			break;

		case air_wt:
			default_loading_time = 30000;
			default_overhaul_month_tenths = 40;
			break;
	}

	if (uv8 == vehicle_desc_t::bio)
	{
		// Biological engines (e.g. horses) are not overhauled: they die and are replaced.
		default_overhaul_month_tenths = 1;
	}

	/**
	 * This is the old system for storing
	 * journey times. It is retained only
	 * for backwards compatibility. Journey
	 * times are now (10.0 and higher)
	 * stored as seconds, and converted to
	 * ticks when set_scale() is called.
	 * @author: jamespetts
	 */
	uint16 loading_time = (obj.get_int("loading_time", default_loading_time));
	node.write_uint16(fp, loading_time, pos);
	pos += sizeof(uint16);

	// Upgrading settings
	//@author: jamespetts
	node.write_sint8(fp, upgrades, pos);
	pos += sizeof(sint8);

	// This is the cost of upgrading to this vehicle, rather than buying it new.
	// By default, the cost is the same as a new purchase.
	sint64 upgrade_price = (obj.get_int64_exact("upgrade_price", cost));
	upgrade_price = (obj.get_int64_exact("upgrade_cost", upgrade_price));
	node.write_uint32(fp, (uint32)upgrade_price, pos);
	pos += sizeof(uint32);

	// If this is set to true (is read as a bool), this will only be able to be purchased
	// as an upgrade to another vehicle, not as a new vehicle.
	uint8 available_only_as_upgrade = (obj.get_int("available_only_as_upgrade", 0));
	node.write_uint8(fp, available_only_as_upgrade, pos);
	pos += sizeof(uint8);

	// Fixed monthly maintenance costs
	// @author: jamespetts
	// (The original Extended name was "fixed_maintenance".
	// The new Standard name is "fixed_cost". It is necessary
	// to accommodate both.)
	// The full value is appended as a signed 64-bit integer at the end of
	// the node. The old 32-bit field receives the low 32 bits, or zero when
	// the pak omits the cost, because that field has no sentinel meaning.
	sint64 fixed_cost = obj.get_int64_exact("fixed_maintenance", SINT64_MAX_VALUE);
	fixed_cost = obj.get_int64_exact("fixed_cost", fixed_cost);
	node.write_uint32(fp, fixed_cost == SINT64_MAX_VALUE ? 0 : (uint32)fixed_cost, pos);
	pos += sizeof(uint32);

	// Tractive effort
	// @author: jamespetts
	uint16 tractive_effort = (uint16)mode_tractive_effort[0];
	node.write_uint16(fp, tractive_effort, pos);
	pos += sizeof(uint16);

	// Air resistance
	// @author: jamespetts & Bernd Gabriel
	uint16 air_default = vehicle_desc_t::get_air_default(waytype);

	uint16 air_resistance_hundreds = obj.get_int("air_resistance", air_default);
	node.write_uint16(fp, air_resistance_hundreds, pos);
	pos += sizeof(uint16);

	// Water resistance: the quadratic drag coefficient of a displacement hull,
	// in hundredths of a newton per metre per second squared. A vehicle may
	// not set both water_resistance and air_resistance to a non-zero value.
	// The air_resistance default above does not count as setting the key.
	const bool air_resistance_set = *obj.get("air_resistance") != 0;
	const bool water_resistance_set = *obj.get("water_resistance") != 0;
	const uint32 water_resistance = water_resistance_set ? (uint32)obj.get_int("water_resistance", 0) : 0;
	if (water_resistance_set && air_resistance_set && water_resistance != 0 && air_resistance_hundreds != 0)
	{
		dbg->fatal(obj_writer_t::last_name, "water_resistance and air_resistance cannot both be set to a non-zero value");
	}

	// Cruise altitude in metres, from either the metres or the feet key. When
	// both are present, the metres value is used if the two agree within one
	// metre after the feet value is rounded to the nearest metre.
	uint16 cruise_altitude = 0;
	{
		const bool has_metres = *obj.get("cruise_altitude_meters") != 0;
		const bool has_feet = *obj.get("cruise_altitude_feet") != 0;
		const int metres_value = has_metres ? obj.get_int("cruise_altitude_meters", 0) : 0;
		const int feet_value = has_feet ? obj.get_int("cruise_altitude_feet", 0) : 0;
		if (metres_value < 0 || feet_value < 0)
		{
			dbg->fatal(obj_writer_t::last_name, "cruise altitude cannot be negative");
		}
		const uint32 feet_metres = (uint32)(((sint64)feet_value * 3048 + 5000) / 10000);
		if (has_metres && has_feet)
		{
			const uint32 difference = (uint32)metres_value > feet_metres ? (uint32)metres_value - feet_metres : feet_metres - (uint32)metres_value;
			if (difference > 1)
			{
				dbg->fatal(obj_writer_t::last_name, "cruise_altitude_meters (%d) and cruise_altitude_feet (%d, converted to %u m) differ by more than one metre", metres_value, feet_value, feet_metres);
			}
		}
		const uint32 result = has_metres ? (uint32)metres_value : feet_metres;
		if (result > 65535u)
		{
			dbg->fatal(obj_writer_t::last_name, "cruise altitude %u m exceeds the 65535 m field range", result);
		}
		cruise_altitude = (uint16)result;
	}

	// The taxi and ground fuel distance in kilometres, stored in tenths of a
	// kilometre. A missing key is zero, which charges no ground fuel.
	uint16 ground_fuel_km_tenths = 0;
	{
		const double ground_fuel_km = atof(obj.get("ground_fuel_km"));
		if (ground_fuel_km < 0)
		{
			dbg->fatal(obj_writer_t::last_name, "ground_fuel_km cannot be negative");
		}
		const double tenths = ground_fuel_km * 10.0;
		if (tenths > 65535.0)
		{
			dbg->fatal(obj_writer_t::last_name, "ground_fuel_km %g exceeds the 6553.5 km field range", ground_fuel_km);
		}
		ground_fuel_km_tenths = (uint16)(tenths + 0.5);
	}

	// can_be_at_rear was integrated into one variable
	node.write_uint8(fp, basic_constraint_next, pos);
	pos += sizeof(uint8);

	// Obsolescence. Zeros indicate that simuconf.tab values should be used.
	// @author: jamespetts
	uint16 increase_maintenance_after_years = obj.get_int("increase_maintenance_after_years", 0);
	node.write_uint16(fp, increase_maintenance_after_years, pos);
	pos += sizeof(uint16);

	uint16 increase_maintenance_by_percent = obj.get_int("increase_maintenance_by_percent", 0);
	node.write_uint16(fp, increase_maintenance_by_percent, pos);
	pos += sizeof(uint16);

	uint8 years_before_maintenance_max_reached = obj.get_int("years_before_maintenance_max_reached", 0);
	node.write_uint8(fp, years_before_maintenance_max_reached, pos);
	pos += sizeof(uint8);

	node.write_uint8(fp, (uint8) livery_max, pos);
	pos += sizeof(uint8);

	/**
	 * The loading times (minimum and maximum) of this
	 * vehicle in seconds. These are converted to ticks
	 * after being read in simworld.cc's set_scale()
	 * method. Using these values is preferable to using
	 * the old "loading_time", which sets the ticks
	 * directly and therefore bypasses the scale. A value
	 * of 65535, the default, indicates that this value
	 * has not been set manually, and reverts to the
	 * default loading_time. This retains backwards
	 * compatibility with previous versions of paksets.
	 * @author: jamespetts, August 2011
	 */
	uint16 min_loading_time = obj.get_int("min_loading_time", 65535);
	node.write_uint16(fp, min_loading_time, pos);
	pos += sizeof(uint16);
	uint16 max_loading_time = obj.get_int("max_loading_time", 65535);
	node.write_uint16(fp, max_loading_time, pos);
	pos += sizeof(uint16);

	uint16 rolling_default = vehicle_desc_t::get_rolling_default(waytype);

	uint16 rolling_resistance_tenths_thousands = obj.get_int("rolling_resistance", rolling_default);
	node.write_uint16(fp, rolling_resistance_tenths_thousands, pos);
	pos += sizeof(rolling_resistance_tenths_thousands);

	uint16 brake_force = obj.get_int("brake_force", 65535);
	node.write_uint16(fp, brake_force, pos);
	pos += sizeof(brake_force);

	uint16 minimum_runway_length = obj.get_int("minimum_runway_length", 0);
	node.write_uint16(fp, minimum_runway_length, pos);
	pos += sizeof(minimum_runway_length);

	uint16 range = (uint16)mode_range[0];
	node.write_uint16(fp, range, pos);
	pos += sizeof(range);

	uint32 way_wear_factor = obj.get_int("way_wear_factor", UINT32_MAX_VALUE);
	node.write_uint32(fp, way_wear_factor, pos);
	pos += sizeof (way_wear_factor);

	const uint8 default_is_tall = 0;
	uint8 is_tall = obj.get_int("is_tall", default_is_tall)+2;
	node.write_uint8(fp, is_tall, pos);
	pos += sizeof(is_tall);

	uint8 mixed_load_prohibition = obj.get_int("mixed_load_prohibition", 0);
	node.write_uint8(fp, mixed_load_prohibition, pos);
	pos += sizeof(mixed_load_prohibition);

	uint8 override_way_speed = obj.get_int("override_way_speed", 0);
	node.write_uint8(fp, override_way_speed, pos);
	pos += sizeof(override_way_speed);

	uint8 multiple_working_type = obj.get_int("multiple_working_type", 0);
	node.write_uint8(fp, multiple_working_type, pos);
	pos += sizeof(multiple_working_type);

	uint8 self_contained_catering = obj.get_int("self_contained_catering", 0);
	node.write_uint8(fp, self_contained_catering, pos);
	pos += sizeof(self_contained_catering);

	uint32 calibration_speed = mode_calibration_speed[0];
	node.write_uint32(fp, calibration_speed, pos);
	pos += sizeof(calibration_speed);

	uint32 cut_off_speed = mode_cut_off_speed[0];
	node.write_uint32(fp, cut_off_speed, pos);
	pos += sizeof(cut_off_speed);

	uint32 fuel_per_km = mode_fuel_per_km[0];
	node.write_uint32(fp, fuel_per_km, pos);
	pos += sizeof(fuel_per_km);

	uint8 total_staff_types = staff_types.get_count();
	node.write_uint8(fp, total_staff_types, pos);
	pos += sizeof(total_staff_types);

	for(auto staff : staff_types)
	{
		node.write_uint8(fp, staff.key, pos);
		pos += sizeof(staff.key);

		node.write_uint32(fp, staff.value, pos);
		pos += sizeof(staff.value);
	}

	uint8 total_driver_types = driver_types.get_count();
	node.write_uint8(fp, total_driver_types, pos);
	pos += sizeof(total_driver_types);

	for(auto driver : driver_types)
	{
		node.write_uint8(fp, driver.key, pos);
		pos += sizeof(driver.key);

		node.write_uint32(fp, driver.value, pos);
		pos += sizeof(driver.value);
	}

	// The full values are appended as signed 64-bit integers at the end of
	// the node. An absent initial overhaul cost is stored there as
	// SINT64_MAX_VALUE, which is distinguishable from every real overhaul
	// cost and lets the reader derive the default from base_cost. An absent
	// maximum overhaul cost keeps UINT32_MAX_VALUE, which the reader stores as
	// a real maximum because its 65535 "copy the initial cost" branch is not
	// triggered by that value. The old 32-bit fields receive the low 32 bits.
	sint64 initial_overhaul_cost = obj.get_int64_exact("initial_overhaul_cost", SINT64_MAX_VALUE);
	node.write_uint32(fp, (uint32)initial_overhaul_cost, pos);
	pos += sizeof(uint32);

	sint64 max_overhaul_cost = obj.get_int64_exact("max_overhaul_cost", UINT32_MAX_VALUE);
	node.write_uint32(fp, (uint32)max_overhaul_cost, pos);
	pos += sizeof(uint32);

	uint16 overhauls_before_max_cost = obj.get_int("overhauls_before_max_cost", 0); // Default of zero for no increase
	node.write_uint16(fp, overhauls_before_max_cost, pos);
	pos += sizeof(overhauls_before_max_cost);

	uint32 max_distance_between_overhauls = obj.get_int("max_distance_between_overhauls", 0); // Default of zero means no overhauls required.
	node.write_uint32(fp, max_distance_between_overhauls, pos);
	pos += sizeof(max_distance_between_overhauls);

	uint32 max_takeoffs = obj.get_int("max_takeoffs", 0); // Default of zero means unlimited takeoffs
	node.write_uint32(fp, max_takeoffs, pos);
	pos += sizeof(max_takeoffs);

	uint32 availability_decay_start_km = obj.get_int("availability_decay_start_km", 0); // Default of zero means no decay.
	node.write_uint32(fp, availability_decay_start_km, pos);
	pos += sizeof(availability_decay_start_km);

	uint8 starting_availability = obj.get_int("starting_availability", 100); // Default of 100% availability
	node.write_uint8(fp, starting_availability, pos);
	pos += sizeof(starting_availability);

	uint8 minimum_availability = obj.get_int("minimum_availability", 100); // Default of 100% availability
	node.write_uint8(fp, minimum_availability, pos);
	pos += sizeof(minimum_availability);

	uint32 replenishment_seconds = obj.get_int("replenishment_seconds", 60); // Default of 60 seconds
	node.write_uint32(fp, replenishment_seconds, pos);
	pos += sizeof(replenishment_seconds);

	uint16 max_running_cost = obj.get_int("max_running_cost", 65535); // We encode the default as 65535 so that the default can be changed when the main program reads this.
	node.write_uint16(fp, max_running_cost, pos);
	pos += sizeof(max_running_cost);

	uint8 auto_upgrade_index = obj.get_int("auto_upgrade_index", 255); // Default: 255: do not upgrade automatically
	node.write_uint8(fp, auto_upgrade_index, pos);
	pos += sizeof(auto_upgrade_index);

	uint32 maintenance_interval_km = obj.get_int("maintenance_interval_km", 0); // Default: 0: use default maintenance interval (1 year)
	node.write_uint32(fp, maintenance_interval_km, pos);
	pos += sizeof(maintenance_interval_km);

	uint8 overhaul_month_tenths = obj.get_int("overhaul_month_tenths", default_overhaul_month_tenths); // Default differs per waytype and has a special low value for biological vehicles
	node.write_uint8(fp, overhaul_month_tenths, pos);
	pos += sizeof(overhaul_month_tenths);

	uint32 availability_decay_start_takeoffs = obj.get_int("availability_decay_start_takeoffs", 0); // Default 0: no decay
	node.write_uint32(fp, availability_decay_start_takeoffs, pos);
	pos += sizeof(availability_decay_start_takeoffs);

	// The battery round-trip efficiency as an integer percentage (e.g. 85 = 85%).
	// A pakset authoring aid for deriving the mode's fuel_per_kwh; the engine does
	// not apply it. 0 means "not set".
	uint8 battery_round_trip_efficiency = obj.get_int("battery_round_trip_efficiency", 0);
	node.write_uint8(fp, battery_round_trip_efficiency, pos);
	pos += sizeof(battery_round_trip_efficiency);

	// As above, for fuel-cell traction.
	uint8 fuel_cell_round_trip_efficiency = obj.get_int("fuel_cell_round_trip_efficiency", 0);
	node.write_uint8(fp, fuel_cell_round_trip_efficiency, pos);
	pos += sizeof(fuel_cell_round_trip_efficiency);

	// Time-based comfort, in tenths of minutes, per class. Zero means that
	// the value is not specified in the pakset and must be derived from the
	// old comfort points or the default.
	for (uint8 i = 0; i < number_of_classes; i++)
	{
		const uint16 maximum_comfortable_journey = read_comfort_time(obj, "maximum_comfortable_journey", i);
		node.write_uint16(fp, maximum_comfortable_journey, pos);
		pos += sizeof(uint16);
	}
	for (uint8 i = 0; i < number_of_classes; i++)
	{
		const uint16 maximum_tolerable_journey = read_comfort_time(obj, "maximum_tolerable_journey", i);
		node.write_uint16(fp, maximum_tolerable_journey, pos);
		pos += sizeof(uint16);
	}


	sint8 sound_str_len = sound_str.size();
	if (sound_str_len > 0) {
		node.write_sint8  (fp, sound_str_len, pos);
		pos += sizeof(sint8);
		node.write_data_at(fp, sound_str.c_str(), pos, sound_str_len);
		pos += sound_str_len;
	}

	// Extended version 12 appends 64-bit cost and upgrade price after the
	// existing version 11 layout (and after any sound file name).
	node.write_uint64(fp, (uint64)cost, pos);
	pos += sizeof(uint64);
	node.write_uint64(fp, (uint64)upgrade_price, pos);
	pos += sizeof(uint64);

	// Extended version 13 appends the 64-bit fixed monthly cost and the
	// 64-bit initial and maximum overhaul costs after the version 12 pair.
	node.write_sint64(fp, fixed_cost, pos);
	pos += sizeof(sint64);
	node.write_sint64(fp, initial_overhaul_cost, pos);
	pos += sizeof(sint64);
	node.write_sint64(fp, max_overhaul_cost, pos);
	pos += sizeof(sint64);

	// Extended version 14 appends the maximum number of months between
	// overhauls after the version 13 cost tail. Zero means no time-based
	// overhaul requirement.
	uint16 max_months_between_overhauls = obj.get_int("max_months_between_overhauls", 0);
	node.write_uint16(fp, max_months_between_overhauls, pos);
	pos += sizeof(max_months_between_overhauls);

	// Extended version 15 appends the traction-mode table after the version 14
	// tail. The main body above holds mode 0 for readers that stop at version 14.
	if (write_mode_table)
	{
		node.write_uint8(fp, mode_count, pos);
		pos += sizeof(uint8);
		for (uint8 mode = 0; mode < mode_count; mode++)
		{
			node.write_uint8(fp, (uint8)engine_types[mode], pos);
			pos += sizeof(uint8);
			node.write_uint32(fp, mode_power[mode], pos);
			pos += sizeof(uint32);
			node.write_uint16(fp, (uint16)mode_tractive_effort[mode], pos);
			pos += sizeof(uint16);
			node.write_uint16(fp, (uint16)((mode_gear[mode] * 64) / 100), pos);
			pos += sizeof(uint16);
			node.write_uint16(fp, (uint16)mode_topspeed[mode], pos);
			pos += sizeof(uint16);
			node.write_uint16(fp, (uint16)mode_range[mode], pos);
			pos += sizeof(uint16);
			node.write_uint32(fp, mode_fuel_per_km[mode], pos);
			pos += sizeof(uint32);
			node.write_uint32(fp, mode_calibration_speed[mode], pos);
			pos += sizeof(uint32);
			node.write_uint32(fp, mode_cut_off_speed[mode], pos);
			pos += sizeof(uint32);
			node.write_uint8(fp, mode_permissive[mode], pos);
			pos += sizeof(uint8);
			node.write_uint8(fp, mode_prohibitive[mode], pos);
			pos += sizeof(uint8);
			if (write_version_19_tail)
			{
				node.write_uint16(fp, (uint16)((mode_power_output_ratio[mode] * 64) / 100), pos);
				pos += sizeof(uint16);
				node.write_uint16(fp, (uint16)((mode_force_output_ratio[mode] * 64) / 100), pos);
				pos += sizeof(uint16);
			}
		}
	}

	// Extended version 16 appends whether the vehicle's battery and fuel cell
	// modes may recharge from an electrified way.
	if (write_recharge_flag)
	{
		node.write_uint8(fp, recharge_from_electrified_way ? 1 : 0, pos);
		pos += sizeof(uint8);
	}

	// Extended version 18 appends the work-based fuel model: one specific
	// consumption, auxiliary rate and regenerative share per mode, then the
	// vehicle-wide reference mass and force law. The fuel charge takes air
	// resistance from the vehicle's air_resistance.
	if (write_fuel_model_tail)
	{
		for (uint8 mode = 0; mode < mode_count; mode++)
		{
			node.write_uint32(fp, mode_fuel_per_kwh[mode], pos);
			pos += sizeof(uint32);
			node.write_uint32(fp, mode_aux_fuel_per_hour[mode], pos);
			pos += sizeof(uint32);
			node.write_uint8(fp, (uint8)min(100u, mode_regen_braking_percent[mode]), pos);
			pos += sizeof(uint8);
		}
		node.write_uint32(fp, (uint32)obj.get_int("fuel_ref_weight", 0), pos);
		pos += sizeof(uint32);
		node.write_uint8(fp, (uint8)obj.get_int("fuel_model", 0), pos);
		pos += sizeof(uint8);
	}

	// Extended version 19 appends the uint32 water drag coefficient and the
	// uint16 cruise altitude after the version 17 fuel-model tail. The
	// per-mode output ratios are written in the mode records above.
	if (write_version_19_tail)
	{
		node.write_uint32(fp, water_resistance, pos);
		pos += sizeof(uint32);
		node.write_uint16(fp, cruise_altitude, pos);
		pos += sizeof(uint16);
	}

	// Extended version 20 appends the taxi and ground fuel distance in tenths
	// of a kilometre.
	if (write_version_20_tail)
	{
		node.write_uint16(fp, ground_fuel_km_tenths, pos);
		pos += sizeof(uint16);
	}

	// Extended version 23 appends the coupling constraint categories of the
	// two faces as 32-bit masks: provides, requires and requires_any of the
	// front face, then the same three of the rear face.
	if (write_coupling_constraints_tail)
	{
		node.write_uint32(fp, front_provides, pos);
		pos += sizeof(uint32);
		node.write_uint32(fp, front_requires, pos);
		pos += sizeof(uint32);
		node.write_uint32(fp, front_requires_any, pos);
		pos += sizeof(uint32);
		node.write_uint32(fp, rear_provides, pos);
		pos += sizeof(uint32);
		node.write_uint32(fp, rear_requires, pos);
		pos += sizeof(uint32);
		node.write_uint32(fp, rear_requires_any, pos);
		pos += sizeof(uint32);
	}

	// Extended version 22 appends the staff who are needed once per consist
	// rather than once per vehicle, in the same map encoding as the earlier
	// staff maps.
	if (write_consist_staff_tail)
	{
		uint8 total_consist_staff_types = consist_staff_types.get_count();
		node.write_uint8(fp, total_consist_staff_types, pos);
		pos += sizeof(total_consist_staff_types);

		for (auto person : consist_staff_types)
		{
			node.write_uint8(fp, person.key, pos);
			pos += sizeof(person.key);

			node.write_uint32(fp, person.value, pos);
			pos += sizeof(person.value);
		}
	}

	node.write(fp);
}

