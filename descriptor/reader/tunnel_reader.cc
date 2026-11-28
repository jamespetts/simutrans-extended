/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdio.h>

#include "../../simdebug.h"

#include "../../dataobj/ribi.h"

#include "../intro_dates.h"
#include "../tunnel_desc.h"
#include "../obj_desc.h"
#include "../obj_node_info.h"
#include "tunnel_reader.h"

#include "../../bauer/tunnelbauer.h"
#include "../../network/pakset_info.h"


void tunnel_reader_t::register_obj(obj_desc_t *&data)
{
	tunnel_desc_t *desc = static_cast<tunnel_desc_t *>(data);
	if(desc->get_topspeed()==0) {
		convert_old_tunnel(desc);
	}
	DBG_DEBUG("tunnel_reader_t::register_obj", "Loaded '%s'", desc->get_name());
	tunnel_builder_t::register_desc(desc);

	checksum_t *chk = new checksum_t();
	desc->calc_checksum(chk);
	pakset_info_t::append(desc->get_name(), get_type(), chk);
}

/**
 * Sets default data for ancient tunnel paks
 */
void tunnel_reader_t::convert_old_tunnel(tunnel_desc_t *desc)
{
	// old style, need to convert
	if(strcmp(desc->get_name(),"RoadTunnel")==0) {
		desc->wtyp = (uint8)road_wt;
		desc->topspeed = 120;
	}
	else {
		desc->wtyp = (uint8)track_wt;
		desc->topspeed = 280;
	}
	desc->maintenance = 500;
	desc->price = 200000;
	desc->intro_date = DEFAULT_INTRO_DATE*12;
	desc->retire_date = DEFAULT_RETIRE_DATE*12;
	desc->has_way = false;
}


obj_desc_t * tunnel_reader_t::read_node(FILE *fp, obj_node_info_t &node)
{
	tunnel_desc_t *desc = new tunnel_desc_t();
	desc->topspeed = 0; // indicate, that we have to convert this to reasonable date, when read completely

	if(node.size>0) {
		// newer versioned node
		ALLOCA(char, desc_buf, node.size);

		fread(desc_buf, node.size, 1, fp);

		char * p = desc_buf;

		const uint16 v = decode_uint16(p);
		int version = v & 0x8000 ? v & 0x7FFF : 0;

		// Whether the read file is from Simutrans-Extended
		//@author: jamespetts
		way_constraints_of_way_t way_constraints;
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
			extended_version -=1;
		}

		desc->subsea_cost=TUNNEL_SUBCOST_DISALLOWED;
		desc->subsea_maintenance=0;
		desc->subbuilding_cost=0;
		desc->subwaterline_cost=TUNNEL_SUBCOST_DISALLOWED;
		desc->subwaterline_maintenance=0;
		desc->subway_cost=0;
		desc->depth_cost=0;
		desc->depth2_cost=0;
		desc->depth_limit=0;
		desc->underwater_limit=0;
		desc->length_limit=0;
		uint8 flags = 0;
		if( version == 5 ) {
			// versioned node, version 5 - axle load
			desc->topspeed = decode_uint32(p);
			desc->price = decode_uint32(p);
			desc->maintenance = decode_uint32(p);
			desc->wtyp = decode_uint8(p);
			desc->intro_date = decode_uint16(p);
			desc->retire_date = decode_uint16(p);
			desc->axle_load = decode_uint16(p); // new
			desc->number_of_seasons = decode_uint8(p);
			desc->has_way = decode_uint8(p);
			desc->broad_portals = decode_uint8(p);
			if(extended)
			{
				way_constraints.set_permissive(decode_uint8(p));
				way_constraints.set_prohibitive(decode_uint8(p));
				if(extended_version >= 1)
				{
					desc->topspeed_gradient_1 = decode_uint16(p);
					desc->topspeed_gradient_2 = decode_uint16(p);
					desc->max_altitude = decode_sint8(p);
					desc->max_vehicles_on_tile = decode_uint8(p);
				}
				if(extended_version >= 2){
					flags = decode_uint8(p);
					desc->is_half_height = flags & 0x01;
					if(flags & 0x02){
						uint32 subsea_cost = decode_uint32(p);
						desc->subsea_cost = subsea_cost == 0xFFFFFFFF ? TUNNEL_SUBCOST_DISALLOWED : subsea_cost;
						desc->subsea_maintenance = decode_uint32(p);
						desc->subwaterline_cost = 0;
					}

					if(flags & 0x04){
						uint32 subbuilding_cost = decode_uint32(p);
						desc->subbuilding_cost = subbuilding_cost == 0xFFFFFFFF ? TUNNEL_SUBCOST_DISALLOWED : subbuilding_cost;
					}
					if(flags & 0x08){
						uint32 subwaterline_cost = decode_uint32(p);
						desc->subwaterline_cost = subwaterline_cost == 0xFFFFFFFF ? TUNNEL_SUBCOST_DISALLOWED : subwaterline_cost;
						desc->subwaterline_maintenance = decode_uint32(p);
					}
					if(flags & 0x10){
						desc->subway_cost = decode_uint32(p);
						desc->depth_cost = decode_uint32(p);
						desc->depth2_cost = decode_uint32(p);
						desc->depth_limit = decode_uint8(p);
						if(desc->depth_limit & 0x80){
							desc->underwater_limit=desc->depth_limit & 0x7F;
							desc->depth_limit=0;
						}
					}
					if(flags & 0x20){
						desc->underwater_limit = decode_uint8(p);
					}
					if(flags & 0x40){
						desc->length_limit = decode_uint16(p);
					}
				}else{
					desc->is_half_height=false;
				}
				if(extended_version > 4)
				{
					dbg->fatal("tunnel_reader_t::read_node()","Incompatible pak file version for Simutrans-Ex, number %i", extended_version);
				}
			}
			if(extended && extended_version >= 3)
			{
				// Extended version 3 appends 64-bit price and sub-costs
				// after the existing version 5 layout. A sub-cost is present
				// only when its flag is set in the flags byte, in the same
				// order as the corresponding 32-bit fields.
				uint32 tail_size = 8;
				if(flags & 0x02)
				{
					tail_size += 8;
				}
				if(flags & 0x04)
				{
					tail_size += 8;
				}
				if(flags & 0x08)
				{
					tail_size += 8;
				}
				if(flags & 0x10)
				{
					tail_size += 24;
				}
				if(p + tail_size > desc_buf + node.size)
				{
					dbg->fatal("tunnel_reader_t::read_node()", "truncated appended price fields");
				}
				desc->price = decode_uint64(p);
				if(flags & 0x02)
				{
					desc->subsea_cost = decode_uint64(p);
				}
				if(flags & 0x04)
				{
					desc->subbuilding_cost = decode_uint64(p);
				}
				if(flags & 0x08)
				{
					desc->subwaterline_cost = decode_uint64(p);
				}
				if(flags & 0x10)
				{
					desc->subway_cost = decode_sint64(p);
					desc->depth_cost = decode_sint64(p);
					desc->depth2_cost = decode_sint64(p);
				}
			}
			if(extended && extended_version >= 4)
			{
				// Extended version 4 appends the signed 64-bit subsea and
				// subwaterline maintenance after the version 3 tail.
				uint32 tail_size = 0;
				if(flags & 0x02)
				{
					tail_size += 8;
				}
				if(flags & 0x08)
				{
					tail_size += 8;
				}
				if(p + tail_size > desc_buf + node.size)
				{
					dbg->fatal("tunnel_reader_t::read_node()", "truncated appended maintenance fields");
				}
				if(flags & 0x02)
				{
					desc->subsea_maintenance = decode_sint64(p);
				}
				if(flags & 0x08)
				{
					desc->subwaterline_maintenance = decode_sint64(p);
				}
			}
		}
		else if( version == 4 ) {
			// versioned node, version 4 - broad portal support
			desc->topspeed = decode_uint32(p);
			desc->price = decode_uint32(p);
			desc->maintenance = decode_uint32(p);
			desc->wtyp = decode_uint8(p);
			desc->intro_date = decode_uint16(p);
			desc->retire_date = decode_uint16(p);
			desc->number_of_seasons = decode_uint8(p);

			if(extended)
			{
				desc->axle_load = decode_uint32(p);
				way_constraints.set_permissive(decode_uint8(p));
				way_constraints.set_prohibitive(decode_uint8(p));
				if(extended_version == 1)
				{
					desc->topspeed_gradient_1 = decode_uint16(p);
					desc->topspeed_gradient_2 = decode_uint16(p);
					desc->max_altitude = decode_sint8(p);
					desc->max_vehicles_on_tile = decode_uint8(p);
				}
				if(extended_version > 1)
				{
					dbg->fatal("tunnel_reader_t::read_node()","Incompatible pak file version for Simutrans-Ex, number %i", extended_version);
				}
			}
			desc->has_way = decode_uint8(p);
			desc->broad_portals = decode_uint8(p);
			desc->is_half_height=false;
		}
		else if(version == 3) {
			// versioned node, version 3 - underground way specification support
			desc->topspeed = decode_uint32(p);
			desc->price = decode_uint32(p);
			desc->maintenance = decode_uint32(p);
			desc->wtyp = decode_uint8(p);
			desc->intro_date = decode_uint16(p);
			desc->retire_date = decode_uint16(p);
			desc->number_of_seasons = decode_uint8(p);
			desc->has_way = decode_uint8(p);
			if(extended)
			{
				desc->axle_load =  decode_uint32(p);
				way_constraints.set_permissive(decode_uint8(p));
				way_constraints.set_prohibitive(decode_uint8(p));
				if(extended_version > 0)
				{
					dbg->fatal("tunnel_reader_t::read_node()","Incompatible pak file version for Simutrans-Ex, number %i", extended_version);
				}
			}
			desc->broad_portals = 0;
			desc->is_half_height=false;
		}
		else if(version == 2) {
			// versioned node, version 2 - snow image support
			desc->topspeed = decode_uint32(p);
			desc->price = decode_uint32(p);
			desc->maintenance = decode_uint32(p);
			desc->wtyp = decode_uint8(p);
			desc->intro_date = decode_uint16(p);
			desc->retire_date = decode_uint16(p);
			desc->number_of_seasons = decode_uint8(p);
			if(extended)
			{
				if(extended_version == 0)
				{
					desc->axle_load =  decode_uint32(p);
					way_constraints.set_permissive(decode_uint8(p));
					way_constraints.set_prohibitive(decode_uint8(p));
				}
				else
				{
					dbg->fatal("tunnel_reader_t::read_node()","Incompatible pak file version for Simutrans-Ex, number %i", extended_version);
				}
			}
			desc->has_way = 0;
			desc->broad_portals = 0;
			desc->is_half_height=false;
		}
		else if(version == 1) {
			// first versioned node, version 1
			desc->topspeed = decode_uint32(p);
			desc->price = decode_uint32(p);
			desc->maintenance = decode_uint32(p);
			desc->wtyp = decode_uint8(p);
			desc->intro_date = decode_uint16(p);
			desc->retire_date = decode_uint16(p);
			desc->number_of_seasons = 0;
			desc->axle_load = 999;
			desc->has_way = 0;
			desc->broad_portals = 0;
			desc->is_half_height=false;
		}
		else {
			dbg->fatal("tunnel_reader_t::read_node()","illegal version %d",version);
		}

		if( !extended && version < 5  ) {
			desc->axle_load = 9999;
		}

		if(extended_version < 1 || !extended)
		{
			desc->topspeed_gradient_1 = desc->topspeed_gradient_2 = desc->topspeed;
			desc->max_altitude = 0;
			desc->max_vehicles_on_tile = 251;
		}

		desc->set_way_constraints(way_constraints);

		desc->base_cost = desc->price;
		desc->base_maintenance = desc->maintenance;
		DBG_DEBUG("tunnel_reader_t::read_node()",
			"version=%d, waytype=%d, price=%lld, maintenance=%d, topspeed=%d, intro=%d/%d, retire=%d/%d, axle_load=%d, has_way=%i, seasons=%i, b_portals=%i",
			version,
			desc->wtyp,
			(long long)desc->price,
			desc->maintenance,
			desc->topspeed,
			(desc->intro_date % 12) + 1,
			desc->intro_date / 12,
			(desc->retire_date % 12) + 1,
			desc->retire_date / 12,
			desc->axle_load,
			desc->has_way,
			desc->number_of_seasons,
			desc->broad_portals);
	}

	return desc;
}
