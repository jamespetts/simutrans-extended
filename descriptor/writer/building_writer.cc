/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <string>
#include "../../utils/simstring.h"
#include "../../dataobj/tabfile.h"
#include "../building_desc.h"
#include "../vehicle_desc.h"
#include "obj_pak_exception.h"
#include "obj_node.h"
#include "text_writer.h"
#include "imagelist2d_writer.h"
#include "get_waytype.h"
#include "get_climate.h"
#include "building_writer.h"
#include "skin_writer.h"
#include "cluster_writer.h"

using std::string;

static uint16 read_building_time(tabfileobj_t &obj, const char *base_name)
{
	char key[128];

	sprintf(key, "%s_minutes", base_name);
	const char *minutes = obj.get(key);
	sprintf(key, "%s_tenths", base_name);
	const char *tenths = obj.get(key);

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

void tile_writer_t::write_obj(FILE* fp, obj_node_t& parent, int index, int seasons,
	slist_tpl<slist_tpl<slist_tpl<string> > >& backkeys,
	slist_tpl<slist_tpl<slist_tpl<string> > >& frontkeys
)
{
	obj_node_t node(this, 7, &parent);

	uint8 phases = 0;
	for (int i = 0; i < seasons; i++) {
		FOR(slist_tpl<slist_tpl<string> >, const& s, backkeys.at(i)) {
			if (phases < s.get_count()) {
				phases = s.get_count();
			}
		}
		FOR(slist_tpl<slist_tpl<string> >, const& s, frontkeys.at(i)) {
			if (phases < s.get_count()) {
				phases = s.get_count();
			}
		}
	}

	for (int i = 0; i < seasons; i++) {
		imagelist2d_writer_t::instance()->write_obj(fp, node, backkeys.at(i));
		imagelist2d_writer_t::instance()->write_obj(fp, node, frontkeys.at(i));
	}

	// write version data
	uint16 v16 = 0x8002;
	node.write_uint16(fp, v16, 0);

	v16 = phases;
	node.write_uint16(fp, v16, 2);

	v16 = index;
	node.write_uint16(fp, v16, 4);

	uint8 uv8 = seasons;
	node.write_uint8(fp, uv8, 6);

	node.write(fp);
}


void building_writer_t::write_obj(FILE* fp, obj_node_t& parent, tabfileobj_t& obj)
{
	koord size(1, 1);
	uint8 layouts = 0;

	uint32 total_len = 0;

	int* ints = obj.get_ints("dims");

	switch (ints[0]) {
		default:
		case 3: layouts   = ints[3]; /* FALLTHROUGH */
		case 2: size.y = ints[2]; /* FALLTHROUGH */
		case 1: size.x = ints[1]; /* FALLTHROUGH */
		case 0: break;
	}
	if (layouts == 0) {
		layouts = size.x == size.y ? 1 : 2;
	}
	if (size.x*size.y == 0) {
		dbg->fatal("building_writer_t::write_obj", "Cannot create a building with zero size (%i,%i)", size.x, size.y);
	}
	delete [] ints;

	building_desc_t::btype     type = building_desc_t::unknown;
	uint32                     extra_data       = 0;
	climate_bits               allowed_climates = all_but_water_climate; // all but water
	uint16					   allowed_regions = 65535; // This allows up to 16 regions to be defined. By default (at 65535), the building can be built in all regions.
	uint16                     enables          = 0;
	uint16                     level            = obj.get_int("level", 1);

	// Traction Types that the building replenishes. An explicit replenish_type[N] list selects
	// the types. The legacy replenish_enable=1 key without a list enables every
	// Traction Type; the halt query matches the building's way type separately.
	uint16 replenish_types = 0;
	bool has_replenish_type_list = false;
	for (uint16 replenish_type_count = 0; ; replenish_type_count++)
	{
		char key[48];
		sprintf(key, "replenish_type[%u]", replenish_type_count);
		string engine_type = obj.get(key);
		if (engine_type.empty())
		{
			break;
		}
		const vehicle_desc_t::engine_t engine = vehicle_desc_t::get_engine_type(engine_type.c_str());
		const uint16 bit = vehicle_desc_t::get_traction_type_bit(engine);
		if (bit == 0)
		{
			dbg->fatal(obj_writer_t::last_name, "%s: unknown replenish_type '%s'", obj.get("name"), engine_type.c_str());
		}
		replenish_types |= bit;
		has_replenish_type_list = true;
	}
	if (!has_replenish_type_list && obj.get_int("replenish_enable", 0) > 0)
	{
		replenish_types = vehicle_desc_t::get_all_traction_types_mask();
	}

	building_desc_t::flag_t flags =
		(obj.get_int("noinfo", 0) > 0 ? building_desc_t::FLAG_NO_INFO : building_desc_t::FLAG_NULL) |
		(obj.get_int("noconstruction", 0) > 0 ? building_desc_t::FLAG_NO_PIT : building_desc_t::FLAG_NULL) |
		(obj.get_int("needs_ground", 0) > 0 ? building_desc_t::FLAG_NEED_GROUND : building_desc_t::FLAG_NULL) |
		(obj.get_int("layover_enable", 0) > 0 ? building_desc_t::FLAG_LAYOVER_ENABLE : building_desc_t::FLAG_NULL) |
		(replenish_types != 0 ? building_desc_t::FLAG_REPLENISH_ENABLE : building_desc_t::FLAG_NULL);
	uint16               const animation_time   = obj.get_int("animation_time", 300);

	level = obj.get_int("pax_level", level); // Needed for conversion from old factories.

	// get the allowed area for this building
	const char* climate_str = obj.get("climates");
	if (climate_str && strlen(climate_str) > 4) {
		allowed_climates = get_climate_bits(climate_str);
	}

	int* region_ints = obj.get_ints("regions");
	uint32 ar = 0;
	for (int i = 1; i <= region_ints[0]; i++)
	{
		if (region_ints[i] <= 16)
		{
			ar |= 1 << region_ints[i];
		}
	}
	delete[] region_ints;

	if (ar)
	{
		allowed_regions = (uint16)ar;
	}

	const char* type_name = obj.get("type");
	if (!STRICMP(type_name, "res")) {
		extra_data = cluster_writer_t::get_cluster_data(obj, "clusters");
		type = building_desc_t::city_res;
	} else if (!STRICMP(type_name, "com")) {
		extra_data = cluster_writer_t::get_cluster_data(obj, "clusters");
		type = building_desc_t::city_com;
	} else if (!STRICMP(type_name, "ind")) {
		extra_data = cluster_writer_t::get_cluster_data(obj, "clusters");
		type = building_desc_t::city_ind;
	} else if (!STRICMP(type_name, "cur")) {
		extra_data = obj.get_int("build_time", 0);
		level      = obj.get_int("passengers",  level);
		type      = extra_data == 0 ? building_desc_t::attraction_land : building_desc_t::attraction_city;
	} else if (!STRICMP(type_name, "mon")) {
		type = building_desc_t::monument;
		level = obj.get_int("passengers",  level);
	} else if (!STRICMP(type_name, "tow")) {
		level      = obj.get_int("passengers",  level);
		extra_data = obj.get_int("build_time", 0);
		type = building_desc_t::townhall;
	} else if (!STRICMP(type_name, "hq")) {
		level      = obj.get_int("passengers",  level);
		extra_data = obj.get_int("hq_level", 0);
		type = building_desc_t::headquarters;
	} else if (!STRICMP(type_name, "habour")  ||  !STRICMP(type_name, "harbour")) {
		// buildable only on sloped shores
		type      = building_desc_t::dock;
		extra_data = water_wt;
	}
	else if (!STRICMP(type_name, "dock")) {
		// buildable only on flat shores
		type      = building_desc_t::flat_dock;
		extra_data = water_wt;
	} else if (!STRICMP(type_name, "fac")) {
		type    = building_desc_t::factory;
		enables |= 4;
	} else if (!STRICMP(type_name, "stop")) {
		type      = building_desc_t::generic_stop;
		extra_data = get_waytype(obj.get("waytype"));
	} else if (!STRICMP(type_name, "extension")) {
		type = building_desc_t::generic_extension;
		const char *wt = obj.get("waytype");
		if(wt  &&  *wt>' ') {
			// not waytype => just a generic extension that fits all
			extra_data = get_waytype(wt);
		}
	} else if (!STRICMP(type_name, "depot")) {
		type      = building_desc_t::depot;
		extra_data = get_waytype(obj.get("waytype"));
	} else if (!STRICMP(type_name, "signalbox")) {
		type      = building_desc_t::signalbox;
		extra_data = cluster_writer_t::get_cluster_data(obj, "signal_groups");
	} else if (!STRICMP(type_name, "any") || *type_name == '\0') {
		// for instance "MonorailGround"
		type = building_desc_t::others;
	} else if (
		!STRICMP(type_name, "station")  ||
		!STRICMP(type_name, "railstop")  ||
		!STRICMP(type_name, "monorailstop")  ||
		!STRICMP(type_name, "busstop")  ||
		!STRICMP(type_name, "carstop")  ||
		!STRICMP(type_name, "airport")  ||
		!STRICMP(type_name, "wharf")
	) {
		dbg->fatal("building_writer_t::write_obj()","%s is obsolete type for %s; use stop/extension and waytype!", type_name, obj.get("name") );
	} else if (!STRICMP(type_name, "hall")  ||  !STRICMP(type_name, "post")  ||  !STRICMP(type_name, "shed")  ) {
		dbg->fatal("building_writer_t::write_obj()","%s is obsolete type for %s; use extension and waytype!", type_name, obj.get("name") );
	} else {
		dbg->fatal( "building_writer_t::write_obj()","%s is obsolete type for %s", type_name, obj.get("name") );
	}

	// Is this a station extension building?
	if (obj.get_int("extension_building", 0) > 0) {
		dbg->fatal("building_writer_t::write_obj()","extension_building is obsolete keyword for %s; use stop/extension and waytype!", obj.get("name") );
	}


	if (obj.get_int("enables_pax", 0) > 0) {
		enables |= 1;
	}
	if (obj.get_int("enables_post", 0) > 0) {
		enables |= 2;
	}
	if(  type == building_desc_t::factory  ||  obj.get_int("enables_ware", 0) > 0  ) {
		enables |= 4;
	}

	if(  type==building_desc_t::generic_extension  ||  type==building_desc_t::generic_stop  ||  type==building_desc_t::dock  ||  type==building_desc_t::depot  ||  type==building_desc_t::factory  ) {
		//  no waytype => just a generic extension that fits all
		// TODO: Remove this when the reduction of level is removed.
		++level;
	}

	// read chance - default is 100% chance to be built
	uint8 const dist_weight = obj.get_int("chance", 100);

	// timeline for buildings
	uint16 const intro_date =
		obj.get_int("intro_year", DEFAULT_INTRO_DATE) * 12 +
		obj.get_int("intro_month", 1) - 1;

	uint16 const retire_date =
		obj.get_int("retire_year", DEFAULT_RETIRE_DATE) * 12 +
		obj.get_int("retire_month", 1) - 1;

	// capacity and price information.
	// Stands in place of the "level" setting, but uses "level" data by default.

	//NOTE: Default for maintenance and price must be set when loading so use magic default here
	//also check for "station_xx" for extended compatibility

	sint32 capacity = obj.get_int("capacity", level * 32);
	if(  capacity == level * 32  ) {
		capacity = obj.get_int("station_capacity", level * 32);
	}

	sint32 maintenance = obj.get_int("maintenance", PRICE_MAGIC);
	if(  maintenance == PRICE_MAGIC  ) {
		maintenance = obj.get_int("station_maintenance", PRICE_MAGIC);
	}

	sint64 price = obj.get_int64_exact("cost", PRICE_MAGIC_64);
	if(  price == PRICE_MAGIC_64  ) {
		price = obj.get_int64_exact("station_price", PRICE_MAGIC_64);
	}

	uint32 radius = obj.get_int("radius", 1000);

	uint8 allow_underground = obj.get_int("allow_underground", 2);
	if(allow_underground > 2)
	{
		// Prohibit illegal values here.
		allow_underground = 2;
	}

	// Encode the depot traction types.
	if(type == building_desc_t::depot)
	{
		// HACK: Use "enables" (only used for a stop type) to encode traction types
		enables = 65535; // Default - all types enabled.

		uint16 traction_type_count = 0;
		uint16 traction_type = 1;
		bool engaged = false;
		string engine_type;
		do {
			char buf[256];

			sprintf(buf, "traction_type[%d]", traction_type_count);

			engine_type = obj.get(buf);
			if (engine_type.length() > 0)
			{
				if(!engaged)
				{
					// If the user specifies anything, the
					// default of 65535 must be cleared.
					engaged = true;
					enables = 0;
				}
				traction_type = vehicle_desc_t::get_engine_type(engine_type.c_str());
				const uint16 shifter = 1 << traction_type;
				enables |= shifter;
				traction_type_count++;
			}
		} while (engine_type.length() > 0);
	}

	uint8 is_control_tower = obj.get_int("is_control_tower", 0);

	uint16 population_and_visitor_demand_capacity = obj.get_int("population_and_visitor_demand_capacity", 65535);
	uint16 employment_capacity = obj.get_int("passenger_demand", type == building_desc_t::city_res ? 0 : 65535);
	employment_capacity = obj.get_int("employment_capacity", type == building_desc_t::city_res ? 0 : employment_capacity);
	uint16 mail_demand_and_production_capacity = obj.get_int("mail_demand", 65535);
	mail_demand_and_production_capacity = obj.get_int("mail_demand_and_production_capacity", mail_demand_and_production_capacity);

	uint16 max_vehicles_under_maintenance = obj.get_int("max_vehicles_under_maintenance", 4);

	uint16 maximum_comfortable_wait = read_building_time(obj, "maximum_comfortable_wait");
	uint16 maximum_tolerable_wait = read_building_time(obj, "maximum_tolerable_wait");
	uint16 comfort_capacity = obj.get_int("comfort_capacity", 0);

	total_len = 59;

	uint16 current_class_proportion;
	vector_tpl<uint16> class_proportions(2);
	uint8 j = 0;
	do
	{
		// Check for multiple classes with a separate proportion each
		char buf[21];
		sprintf(buf, "class_proportion[%u]", j);
		current_class_proportion = obj.get_int(buf, 65535);
		if (current_class_proportion == 65535)
		{
			break;
		}
		else
		{
			// Increase the length of the header by 2 for each additional
			// class proportion stored (for uint16).
			total_len += 2;
			class_proportions.append(current_class_proportion);
		}
	} while (j++ < 255);

	// The number of classes.
	uint8 number_of_classes = min(255, class_proportions.get_count());
	total_len += 1;

	vector_tpl<uint16> class_proportions_jobs(2);
	j = 0;
	do
	{
		// Check for multiple classes with a separate proportion each
		char buf[25];
		sprintf(buf, "class_proportion_jobs[%u]", j);
		current_class_proportion = obj.get_int(buf, 65535);
		if (current_class_proportion == 65535)
		{
			break;
		}
		else
		{
			// Increase the length of the header by 2 for each additional
			// class proportion stored (for uint16).
			total_len += 2;
			class_proportions_jobs.append(current_class_proportion);
		}
	} while (j++ < 255);

	// The number of classes.
	uint8 number_of_classes_jobs = min(255, class_proportions_jobs.get_count());
	total_len += 1;

	// Staff. The count is for the whole building, not per tile. staff[N] is a
	// whole-person count and is stored in hundredths; staff_hundredths[N] is
	// stored directly and takes precedence for the same type.
	typedef inthashtable_tpl<uint8, uint32, N_BAGS_SMALL> staff_map;
	staff_map staff_types;
	for (uint16 staff_type = 0; staff_type < MAX_STAFF_TYPES; ++staff_type)
	{
		char buf[40];
		sprintf(buf, "staff_hundredths[%u]", (uint32)staff_type);
		sint32 staff_hundredths = obj.get_int(buf, -1);
		if (staff_hundredths < 0)
		{
			sprintf(buf, "staff[%u]", (uint32)staff_type);
			const sint32 staff = obj.get_int(buf, -1);
			if (staff >= 0)
			{
				staff_hundredths = staff * 100;
			}
		}
		if (staff_hundredths > 0)
		{
			staff_types.put((uint8)staff_type, (uint32)staff_hundredths);
			total_len += 5;
		}
	}
	const uint8 staff_type_count = (uint8)staff_types.get_count();
	const bool has_staff = staff_type_count != 0;
	// Extended version 11 always carries the staff section so that its tail
	// layout is fixed, even when no staff are declared.
	const bool write_staff_section = has_staff || replenish_types != 0;
	if (write_staff_section)
	{
		total_len += 1;
	}

	//pier interactions
	uint32 pier_deck_mask = obj.get_int("pier_deck_mask",0xFFFF0000);
	uint32 pier_sub_1_mask = obj.get_int("pier_sub_1_mask",0);
	uint32 pier_sub_2_mask = obj.get_int("pier_sub_2_mask",0);
	uint8 pier_sub_needed = obj.get_int("pier_sub_needed",0);
	total_len+=13;

	// Extended version 9 appends the full 64-bit price after the existing
	// layout.
	total_len += 8;

	// Extended version 11 appends the replenishment Traction Type mask after
	// the staff section.
	if (replenish_types != 0)
	{
		total_len += 2;
	}

	// Hajo: take care, hardcoded size of node on disc here!
	obj_node_t node(this, total_len, &parent);
	write_head(fp, node, obj);


	// scan for most number of seasons
	int seasons = 1;
	for (int l = 0; l < layouts; l++) { // each layout
		int const h = l & 1 ? size.x : size.y;
		int const w = l & 1 ? size.y : size.x;
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) { // each tile
				for (int pos = 0; pos < 2; pos++) {
					for (int season = seasons; season < 12; season++) {
						char buf[40];
						sprintf(buf, "%simage[%d][%d][%d][%d][%d][%d]", pos ? "back" : "front", l, y, x, 0, 0, season);
						string str = obj.get(buf);
						if(!str.empty()) {
							seasons = season + 1;
						} else {
							break;
						}
					}
				}
			}
		}
	}

	int tile_index = 0;
	for (int l = 0; l < layouts; l++) { // each layout
		int const h = l & 1 ? size.x : size.y;
		int const w = l & 1 ? size.y : size.x;
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) { // each tile
				slist_tpl<slist_tpl<slist_tpl<string> > > backkeys;
				slist_tpl<slist_tpl<slist_tpl<string> > > frontkeys;

				for (int season = 0; season < seasons; season++) {
					backkeys.append();
					frontkeys.append();

					for (int pos = 0; pos < 2; pos++) {
						slist_tpl<slist_tpl<slist_tpl<string> > >& keys = pos ? backkeys : frontkeys;

						for (unsigned int h = 0; ; h++) { // each height
							for (int phase = 0; ; phase++) { // each animation
								char buf[40];

								sprintf(buf, "%simage[%d][%d][%d][%d][%d][%d]", pos ? "back" : "front", l, y, x, h, phase, season);
								string str = obj.get(buf);

								// if no string check to see whether using format without seasons parameter
								if (str.empty() && seasons == 1) {
									sprintf(buf, "%simage[%d][%d][%d][%d][%d]", pos ? "back" : "front", l, y, x, h, phase);
									str = obj.get(buf);
								}
								if (str.empty()) {
#if 0
									printf("Not found: %s\n", buf);
									fflush(NULL);
#endif
									break;
								}
								else {
									// no higher front images
									if (h > 0 && pos == 0) {
										dbg->error( obj_writer_t::last_name, "Frontimage height MUST be one tile only!");
										break;
									}
								}
								if (phase == 0) {
									keys.at(season).append();
								}
								keys.at(season).at(h).append(str);
							}
							if (keys.at(season).get_count() <= h) {
								break;
							}
						}
					}
				}
				tile_writer_t::instance()->write_obj(fp, node, tile_index++, seasons, backkeys, frontkeys);
			}
		}
	}

	uint16 version = 0x8009;

	// This is the overlay flag for Simutrans-Extended
	// This sets the *second* highest bit to 1.
	version |= EX_VER;

	// Finally, this is the extended version number. This is *added*
	// to the standard version number, to be subtracted again when read.
	// Start at 0x100 and increment in hundreds (hex).
	// Reset to 0x100 for Standard 0x8008
	// 0x200: Extended version 12: radii for buildings
	// 0x300: 16-bit traction types
	// 0x400: Unused due to versioning errors
	// 0x500: Class proportions
	// 0x600: Pier System
	// 0x700: 15x - depot maintenance capacity and extension layover capability
	// 0x800: 15x - time-based stop comfort and comfort capacity
	// 0xA00: 64-bit price appended after the existing fields. The reader
	// derives Extended object version 9 from this step count.
	// 0xB00: staff count and staff entries appended after the price. Emitted
	// only for buildings that declare staff, so staff-free paks stay readable
	// by older engines.
	// 0xC00: replenishment Traction Type mask appended after the staff section
	// (which is always present at this version, with a zero count when empty).
	version += replenish_types != 0 ? 0xC00 : (has_staff ? 0xB00 : 0xA00);

	int pos = 0;

	// Hajo: write version data
	node.write_uint16(fp, version, pos);
	pos += sizeof(uint16);

	// Hajo: write desc data
	node.write_uint8(fp, 0, pos); // was gtyp
	pos += sizeof(uint8);

	node.write_uint8 (fp, type, pos);
	pos += sizeof(uint8);

	node.write_uint16(fp, level, pos);
	pos += sizeof(uint16);

	node.write_uint32(fp, extra_data, pos);
	pos += sizeof(uint32);

	node.write_uint16(fp, size.x, pos);
	pos += sizeof(uint16);

	node.write_uint16(fp, size.y, pos);
	pos += sizeof(uint16);

	node.write_uint8 (fp, layouts, pos);
	pos += sizeof(uint8);

	node.write_uint16(fp, allowed_climates, pos);
	pos += sizeof(uint16);

	node.write_uint16(fp, allowed_regions, pos);
	pos += sizeof(uint16);

	node.write_uint16(fp, enables, pos);
	pos += sizeof(uint16);

	node.write_uint8 (fp, flags, pos);
	pos += sizeof(uint8);

	node.write_uint8 (fp, dist_weight, pos);
	pos += sizeof(uint8);

	node.write_uint16(fp, intro_date, pos);
	pos += sizeof(uint16);

	node.write_uint16(fp, retire_date, pos);
	pos += sizeof(uint16);

	node.write_uint16(fp, animation_time, pos);
	pos += sizeof(uint16);

	node.write_uint16(fp, capacity, pos);
	pos += sizeof(uint16);

	node.write_sint32(fp, maintenance, pos);
	pos += sizeof(sint32);

	// The old 32-bit field receives the low 32 bits of the 64-bit price.
	node.write_sint32(fp, (sint32)price, pos);
	pos += sizeof(sint32);

	node.write_uint8 (fp, allow_underground, pos);
	pos += sizeof(uint8);

	node.write_uint8 (fp, is_control_tower, pos);
	pos += sizeof(uint8);

	node.write_uint16(fp, population_and_visitor_demand_capacity, pos);
	pos += sizeof(uint16);

	node.write_uint16(fp, employment_capacity, pos);
	pos += sizeof(uint16);

	node.write_uint16(fp, mail_demand_and_production_capacity, pos);
	pos += sizeof(uint16);

	node.write_uint32(fp, radius, pos);
	pos += sizeof(uint32);

	node.write_uint8(fp, number_of_classes, pos);
	pos += sizeof(uint8);

	// Class proportions
	FOR(vector_tpl<uint16>, class_proportion, class_proportions)
	{
		node.write_uint16(fp, class_proportion, pos);
		pos += sizeof(uint16);
	}

	node.write_uint8(fp, number_of_classes_jobs, pos);
	pos += sizeof(uint8);

	FOR(vector_tpl<uint16>, class_proportion, class_proportions_jobs)
	{
		node.write_uint16(fp, class_proportion, pos);
		pos += sizeof(uint16);
	}

	node.write_uint32(fp, pier_deck_mask, pos);
	pos+=sizeof(uint32);

	node.write_uint32(fp, pier_sub_1_mask, pos);
	pos+=sizeof(uint32);

	node.write_uint32(fp, pier_sub_2_mask, pos);
	pos+=sizeof(uint32);

	node.write_uint8(fp, pier_sub_needed, pos);
	pos+=sizeof(uint8);

	node.write_uint16(fp, max_vehicles_under_maintenance, pos);
	pos += sizeof(max_vehicles_under_maintenance);

	node.write_uint16(fp, maximum_comfortable_wait, pos);
	pos += sizeof(maximum_comfortable_wait);

	node.write_uint16(fp, maximum_tolerable_wait, pos);
	pos += sizeof(maximum_tolerable_wait);

	node.write_uint16(fp, comfort_capacity, pos);
	pos += sizeof(comfort_capacity);

	// Extended version 9 appends the full 64-bit price after the existing
	// layout.
	node.write_uint64(fp, (uint64)price, pos);
	pos += sizeof(uint64);

	if (write_staff_section)
	{
		// Extended version 10 appends the staff count and the staff entries.
		node.write_uint8(fp, staff_type_count, pos);
		pos += sizeof(uint8);
		for (uint16 staff_type = 0; staff_type < MAX_STAFF_TYPES; ++staff_type)
		{
			if (staff_types.is_contained((uint8)staff_type))
			{
				node.write_uint8(fp, (uint8)staff_type, pos);
				pos += sizeof(uint8);
				node.write_uint32(fp, staff_types.get((uint8)staff_type), pos);
				pos += sizeof(uint32);
			}
		}
	}

	if (replenish_types != 0)
	{
		// Extended version 11 appends the replenishment Traction Type mask.
		node.write_uint16(fp, replenish_types, pos);
		pos += sizeof(uint16);
	}

	// probably add some icons, if defined
	slist_tpl<string> cursorkeys;

	string c = string(obj.get("cursor"));
	string i = string(obj.get("icon"));
	cursorkeys.append(c);
	cursorkeys.append(i);
	if (!c.empty() || !i.empty()) {
		cursorskin_writer_t::instance()->write_obj(fp, node, obj, cursorkeys);
	}
	node.write(fp);
}
