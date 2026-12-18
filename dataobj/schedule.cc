/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdio.h>
#include <ctype.h>

#include "../simdebug.h"
#include "../gui/simwin.h"
#include "../simtypes.h"
#include "../simunits.h"
#include "../simworld.h"
#include "../simhalt.h"
#include "../simmesg.h"
#include "../display/simimg.h"
#include "../vehicle/vehicle.h"

#include "../utils/cbuffer_t.h"
#include "../gui/messagebox.h"
#include "../descriptor/building_desc.h"
#include "../boden/grund.h"
#include "../obj/gebaeude.h"
#include "../player/simplay.h"
#include "../simdepot.h"
#include "loadsave.h"
#include "translator.h"

#include "schedule.h"

#include "../tpl/slist_tpl.h"

schedule_entry_t schedule_t::dummy_entry(koord3d::invalid, 0, 0, 0, -1, 0, 0, 0, 0, 0, 0, 0, 0, 65535);


uint64 route_distance_cache_t::calc_schedule_signature(const schedule_t *sch)
{
	if (sch == NULL)
	{
		return 0;
	}
	uint64 hash = 1469598103934665603ULL;
	const auto mix = [&hash](uint64 value) {
		hash ^= value;
		hash *= 1099511628211ULL;
	};
	mix(sch->get_count());
	mix(sch->is_mirrored() ? 1 : 0);
	mix(vehicle_base_t::get_diagonal_vehicle_steps_per_tile());
	for (uint8 i = 0; i < sch->get_count(); i++)
	{
		const schedule_entry_t &entry = sch->entries[i];
		mix((uint16)entry.pos.x);
		mix((uint16)entry.pos.y);
		mix((uint16)entry.pos.z);
	}
	return hash;
}


route_distance_cache_t::route_distance_cache_t() :
	entry_count(0),
	mirrored(false),
	schedule_signature(0),
	signature_valid(false)
{
}


void route_distance_cache_t::clear()
{
	legs = vector_tpl<leg_t>();
	entry_count = 0;
	mirrored = false;
	schedule_signature = 0;
	signature_valid = false;
}


uint32 route_distance_cache_t::get_slot(uint8 index, bool reversed) const
{
	bool slot_reversed = reversed;
	if (mirrored && entry_count > 1 && (index == 0 || index == (uint8)(entry_count - 1)))
	{
		slot_reversed = false;
	}
	return (slot_reversed ? (uint32)entry_count : 0u) + (uint32)index;
}


bool route_distance_cache_t::matches_schedule(const schedule_t *sch) const
{
	if (sch == NULL)
	{
		return false;
	}
	const uint8 count = sch->get_count();
	if (count == 0)
	{
		return entry_count == 0;
	}
	if (entry_count != count || mirrored != sch->is_mirrored() || !signature_valid
		|| legs.get_count() != (uint32)count * 2u)
	{
		return false;
	}
	return schedule_signature == calc_schedule_signature(sch);
}


void route_distance_cache_t::prepare_for_schedule(const schedule_t *sch)
{
	if (sch == NULL)
	{
		clear();
		return;
	}
	if (matches_schedule(sch))
	{
		return;
	}
	const uint8 count = sch->get_count();
	legs = vector_tpl<leg_t>();
	entry_count = count;
	mirrored = sch->is_mirrored();
	schedule_signature = calc_schedule_signature(sch);
	signature_valid = true;
	for (uint32 i = 0; i < (uint32)count * 2u; i++)
	{
		legs.append(leg_t());
	}
}


uint32 route_distance_cache_t::get_leg(uint8 index, bool reversed) const
{
	if (index >= entry_count || legs.get_count() != (uint32)entry_count * 2u)
	{
		return INVALID_STEPS;
	}
	return legs[get_slot(index, reversed)].steps;
}


uint32 route_distance_cache_t::get_leg(uint8 index, bool reversed, uint8 next_index, bool next_reversed) const
{
	if (index >= entry_count || legs.get_count() != (uint32)entry_count * 2u)
	{
		return INVALID_STEPS;
	}
	const leg_t &leg = legs[get_slot(index, reversed)];
	if (leg.next_index != next_index || leg.next_reversed != next_reversed)
	{
		return INVALID_STEPS;
	}
	return leg.steps;
}


void route_distance_cache_t::set_leg(uint8 index, bool reversed, uint32 steps, uint8 next_index, bool next_reversed)
{
	if (index >= entry_count || legs.get_count() != (uint32)entry_count * 2u)
	{
		return;
	}
	if (steps == INVALID_STEPS)
	{
		steps = INVALID_STEPS - 1u;
	}
	leg_t &leg = legs[get_slot(index, reversed)];
	leg.steps = steps;
	leg.next_index = next_index;
	leg.next_reversed = next_reversed;
}


bool route_distance_cache_t::get_next_route_stop_state(const schedule_t *sch, player_t *player, uint8 index,
	bool reversed, uint8 &next_index, bool &next_reversed, uint32 &transitions) const
{
	next_index = index;
	next_reversed = reversed;
	transitions = 0;
	if (sch == NULL || sch->empty())
	{
		return false;
	}
	const uint32 count = sch->get_count();
	const uint32 max_transitions = (sch->is_mirrored() && count > 1) ? (count * 2 - 2) : count;
	do
	{
		sch->increment_index(&next_index, &next_reversed);
		transitions++;
		if (transitions > max_transitions)
		{
			return false;
		}
	}
	while (!sch->is_route_stop(next_index, player));
	return true;
}


bool route_distance_cache_t::has_complete_legs(const schedule_t *sch, player_t *player) const
{
	if (!matches_schedule(sch) || legs.get_count() != (uint32)entry_count * 2u)
	{
		return false;
	}
	const uint8 count = sch->get_count();
	if (count == 0)
	{
		return true;
	}
	for (uint8 i = 0; i < count; i++)
	{
		if (!sch->is_route_stop(i, player))
		{
			continue;
		}
		uint8 next_index = 0;
		bool next_reversed = false;
		uint32 transitions = 0;
		if (!get_next_route_stop_state(sch, player, i, false, next_index, next_reversed, transitions))
		{
			return false;
		}
		const leg_t &forward = legs[get_slot(i, false)];
		if (forward.steps == INVALID_STEPS || forward.next_index != next_index || forward.next_reversed != next_reversed)
		{
			return false;
		}
		if (!sch->is_mirrored() || (i != 0 && i != count - 1))
		{
			if (!get_next_route_stop_state(sch, player, i, true, next_index, next_reversed, transitions))
			{
				return false;
			}
			const leg_t &reverse = legs[get_slot(i, true)];
			if (reverse.steps == INVALID_STEPS || reverse.next_index != next_index || reverse.next_reversed != next_reversed)
			{
				return false;
			}
		}
	}
	return true;
}


// Steps along one coordinate pair, matching the odometer's per-tile step
// weights: straight tiles use VEHICLE_STEPS_PER_TILE and diagonal tiles use
// vehicle_base_t::get_diagonal_vehicle_steps_per_tile().
static uint64 schedule_coordinate_steps(const koord3d &from, const koord3d &to)
{
	const uint32 dx = (uint32)abs(from.x - to.x);
	const uint32 dy = (uint32)abs(from.y - to.y);
	const uint32 diagonal = min(dx, dy);
	const uint32 straight = max(dx, dy) - diagonal;
	return (uint64)diagonal * vehicle_base_t::get_diagonal_vehicle_steps_per_tile()
		+ (uint64)straight * VEHICLE_STEPS_PER_TILE;
}


bool route_distance_cache_t::sum_to_next_replenishment(const schedule_t *sch, player_t *player, waytype_t wt,
	uint16 traction_types, uint8 index, bool reversed, uint64 &steps) const
{
	steps = 0;
	if (!matches_schedule(sch) || sch->empty() || index >= sch->get_count())
	{
		return false;
	}
	if (!sch->is_route_stop(index, player))
	{
		return false;
	}
	const uint32 count = sch->get_count();
	const uint32 max_transitions = (sch->is_mirrored() && count > 1) ? (count * 2 - 2) : count;
	uint8 walk_index = index;
	bool walk_reversed = reversed;
	uint64 total = 0;
	uint32 remaining = max_transitions;
	while (remaining > 0)
	{
		uint8 next_index = index;
		bool next_reversed = reversed;
		uint32 used = 0;
		if (!get_next_route_stop_state(sch, player, walk_index, walk_reversed, next_index, next_reversed, used)
			|| used > remaining)
		{
			return false;
		}
		const leg_t &leg = legs[get_slot(walk_index, walk_reversed)];
		if (leg.steps == INVALID_STEPS
			|| leg.next_index != next_index || leg.next_reversed != next_reversed)
		{
			return false;
		}
		total += leg.steps;
		if (sch->is_replenishment_point(next_index, player, wt, traction_types))
		{
			steps = total;
			return true;
		}
		walk_index = next_index;
		walk_reversed = next_reversed;
		remaining -= used;
	}
	return false;
}


bool route_distance_cache_t::validate_replenishment_range(const schedule_t *sch, player_t *player, waytype_t wt,
	uint16 traction_types, uint64 range_steps, uint8 &failing_index, uint64 &gap_steps) const
{
	failing_index = 0;
	gap_steps = 0;
	if (range_steps == 0 || sch == NULL || sch->empty())
	{
		return true;
	}
	if (!matches_schedule(sch))
	{
		return false;
	}
	const uint32 count = sch->get_count();
	const bool mirrored = sch->is_mirrored();
	const uint32 walk_length = (mirrored && count > 1) ? (count * 2 - 2) : count;
	bool found = false;
	const uint8 pass_count = (!mirrored && sch->is_bidirectional()) ? 2 : 1;
	for (uint8 pass = 0; pass < pass_count; pass++)
	{
		uint8 index = (pass == 0) ? 0 : (uint8)(count - 1);
		bool reversed = pass != 0;
		for (uint32 step = 0; step < walk_length; step++)
		{
			if (sch->is_replenishment_point(index, player, wt, traction_types))
			{
				found = true;
				uint64 gap = 0;
				if (!sum_to_next_replenishment(sch, player, wt, traction_types, index, reversed, gap)
					|| gap > range_steps)
				{
					failing_index = index;
					gap_steps = gap;
					return false;
				}
			}
			sch->increment_index(&index, &reversed);
		}
	}
	return found;
}


void route_distance_cache_t::rdwr(loadsave_t *file, const schedule_t *sch)
{
	if (file->is_saving())
	{
		uint8 count = matches_schedule(sch) ? entry_count : 0;
		file->rdwr_byte(count);
		if (count == 0)
		{
			return;
		}
		bool saved_mirrored = mirrored;
		file->rdwr_bool(saved_mirrored);
		for (uint32 i = 0; i < (uint32)count * 2u; i++)
		{
			const leg_t *leg = i < legs.get_count() ? &legs[i] : NULL;
			uint32 value = leg != NULL ? leg->steps : INVALID_STEPS;
			file->rdwr_long(value);
			if (value != INVALID_STEPS && leg != NULL)
			{
				uint8 next_index = leg->next_index;
				bool next_reversed = leg->next_reversed;
				file->rdwr_byte(next_index);
				file->rdwr_bool(next_reversed);
			}
		}
	}
	else
	{
		clear();
		uint8 count = 0;
		file->rdwr_byte(count);
		if (count == 0)
		{
			return;
		}
		bool saved_mirrored = false;
		file->rdwr_bool(saved_mirrored);
		vector_tpl<leg_t> values;
		for (uint32 i = 0; i < (uint32)count * 2u; i++)
		{
			leg_t leg;
			file->rdwr_long(leg.steps);
			if (leg.steps != INVALID_STEPS)
			{
				uint8 next_index = 0;
				bool next_reversed = false;
				file->rdwr_byte(next_index);
				file->rdwr_bool(next_reversed);
				leg.next_index = next_index;
				leg.next_reversed = next_reversed;
			}
			values.append(leg);
		}
		if (sch != NULL && count == sch->get_count() && saved_mirrored == sch->is_mirrored())
		{
			entry_count = count;
			mirrored = saved_mirrored;
			schedule_signature = calc_schedule_signature(sch);
			signature_valid = true;
			legs = values;
		}
	}
}


// copy all entries from schedule src to this and adjusts current_stop
void schedule_t::copy_from(const schedule_t *src)
{
	// make sure, we can access both
	if(  src==NULL  ) {
		dbg->fatal("schedule_t::copy_to()","cannot copy from NULL");
	}
	entries.clear();
	for(schedule_entry_t const& i : src->entries) {
		entries.append(i);
	}

	// Copy consist orders. Clear any pre-existing orders first so that orders
	// which are not present in the source schedule do not survive the copy.
	orders.clear();
	for (auto &order : src->orders)
	{
		orders.put(order.key, order.value);
	}

	set_current_stop( src->get_current_stop() );

	editing_finished = src->is_editing_finished();
	spacing = src->get_spacing();
	bidirectional = src->is_bidirectional();
	mirrored = src->is_mirrored();
	same_spacing_shift = src->is_same_spacing_shift();

	// Recompute the derived carried-category/class tables from the copied orders
	// and entries; otherwise a schedule that has adopted another's orders would
	// keep stale (or empty) derived tables.
	parse_orders();
}



bool schedule_t::is_stop_allowed(const grund_t *gr) const
{
	// first: check, if we can go here
	waytype_t const my_waytype = get_waytype();
	bool ok = gr->hat_weg(my_waytype);
	if(  !ok  ) {
		if(  my_waytype==air_wt  ) {
			// everywhere is ok but not on stops (we have to load at airports only ...)
			ok = !gr->get_halt().is_bound();
		}
		else if(  my_waytype==water_wt  &&  gr->get_typ()==grund_t::wasser  ) {
			ok = true;
		}
		else if(  my_waytype==tram_wt  ) {
			// tram rails are track internally
			ok = gr->hat_weg(track_wt);
		}
	}

	if(  ok  ) {
		// ok, we can go here; but we must also check, that we are not entering a foreign depot
		depot_t *dp = gr->get_depot();
		ok &= (dp==NULL  ||  (int)dp->get_tile()->get_desc()->get_extra()==my_waytype);
	}

	return ok;
}



/* returns a valid halthandle if there is a next halt in the schedule;
 * it may however not be allowed to load there, if the owner mismatches!
 */
halthandle_t schedule_t::get_next_halt( player_t *player, halthandle_t halt ) const
{
	if(  entries.get_count()>1  ) {
		for(  uint i=1;  i < entries.get_count();  i++  ) {
			halthandle_t h = haltestelle_t::get_halt( entries[ (current_stop+i) % entries.get_count() ].pos, player );
			if(  h.is_bound()  &&  h != halt  ) {
				return h;
			}
		}
	}
	return halthandle_t();
}


/* returns a valid halthandle if there is a previous halt in the schedule;
 * it may however not be allowed to load there, if the owner mismatches!
 */
halthandle_t schedule_t::get_prev_halt( player_t *player ) const
{
	if(  entries.get_count()>1  ) {
		for(  uint i=1;  i < entries.get_count()-1u;  i++  ) {
			halthandle_t h = haltestelle_t::get_halt( entries[ (current_stop+entries.get_count()-i) % entries.get_count() ].pos, player );
			if(  h.is_bound()  ) {
				return h;
			}
		}
	}
	return halthandle_t();
}


halthandle_t schedule_t::get_origin_halt(player_t *player) const
{
	for (  uint8 i=0; i<entries.get_count(); i++  ) {
		halthandle_t h = haltestelle_t::get_halt(entries[i].pos, player);
		if (h.is_bound()) {
			return h;
		}
	}
	return halthandle_t();
}

halthandle_t schedule_t::get_destination_halt(player_t *player) const
{
	for (  uint8 i=1; i<entries.get_count(); i++  ) {
		halthandle_t h = haltestelle_t::get_halt(entries[entries.get_count()-i].pos, player);
		if (h.is_bound()) {
			return h;
		}
	}
	return halthandle_t();
}


bool schedule_t::insert(const grund_t* gr, uint16 minimum_loading, uint8 waiting_time_shift, sint16 spacing_shift, uint32 flags, uint16 condition_bitfield_broadcaster, uint16 condition_bitfield_receiver, uint16 target_id_condition_trigger, uint16 target_id_couple, uint16 target_id_uncouple, uint16 target_unique_entry_uncouple, bool show_failure, uint16 max_speed_kmh, uint16 target_unique_entry_couple)
{
	// stored in minivec, so we have to avoid adding too many
	if(entries.get_count() >= 254)
	{
		if(show_failure)
		{
			create_win( new news_img("Maximum 254 stops\nin a schedule!\n"), w_time_delete, magic_none);
		}
		return false;
	}

	if (flags & schedule_entry_t::wait_for_time)
	{
		// "minimum_loading" (wait for load) and wait_for_time are not compatible.
		minimum_loading = 0;
	}

	if(!gr)
	{
		// This can occur in some cases if a depot is not found.
		return false;
	}

	if(  is_stop_allowed(gr)  ) {
		entries.insert_at(current_stop, schedule_entry_t(gr->get_pos(), minimum_loading, waiting_time_shift, spacing_shift, -1, flags, get_next_free_unique_id(), condition_bitfield_broadcaster, condition_bitfield_receiver, target_id_condition_trigger, target_id_couple, target_id_uncouple, target_unique_entry_uncouple, max_speed_kmh, target_unique_entry_couple));
		current_stop ++;
		make_current_stop_valid();
		return true;
	}
	else {
		// too many stops or wrong kind of stop
		if(show_failure)
		{
			create_win( new news_img(get_error_msg()), w_time_delete, magic_none);
		}
		return false;
	}
}



bool schedule_t::append(const grund_t* gr, uint16 minimum_loading, uint8 waiting_time_shift, sint16 spacing_shift, uint32 flags, uint16 condition_bitfield_broadcaster, uint16 condition_bitfield_receiver, uint16 target_id_condition_trigger, uint16 target_id_couple, uint16 target_id_uncouple, uint16 target_unique_entry_uncouple, uint16 target_max_speed_kmh, uint16 target_unique_entry_couple)
{
	// stored in minivec, so we have to avoid adding too many
	if(entries.get_count()>=254) {
		create_win( new news_img("Maximum 254 stops\nin a schedule!\n"), w_time_delete, magic_none);
		return false;
	}

	if(!gr)
	{
		// This can occur in some cases if a depot is not found.
		return false;
	}

	if(flags & schedule_entry_t::wait_for_time)
	{
		// "minimum_loading" (wait for load) and wait_for_time are not compatible.
		minimum_loading = 0;
	}

	if(is_stop_allowed(gr)) {
		entries.append(schedule_entry_t(gr->get_pos(), minimum_loading, waiting_time_shift, spacing_shift, -1, flags, get_next_free_unique_id(), condition_bitfield_broadcaster, condition_bitfield_receiver, target_id_condition_trigger, target_id_couple, target_id_uncouple, target_unique_entry_uncouple, target_max_speed_kmh, target_unique_entry_couple), 4);
		return true;
	}
	else {
		DBG_MESSAGE("schedule_t::append()","forbidden stop at %i,%i,%i",gr->get_pos().x, gr->get_pos().x, gr->get_pos().z );
		// error
		create_win( new news_img(get_error_msg()), w_time_delete, magic_none);
		return false;
	}
}



// cleanup a schedule
void schedule_t::cleanup()
{

	if(entries.get_count() == 1)
	{
		// Schedules of just one entry are not allowed.
		entries.clear();
	}

	if(  entries.empty()  ) {
		return; // nothing to check
	}

	// first and last must not be the same!
	koord3d lastpos = entries.back().pos;
	// now we have to check all entries ...
	for(  sint32 i=0;  i<entries.get_count();  i++  ) {
		if(  entries[i].pos == lastpos  ) {
			// ignore double entries just one after the other
			entries.remove_at(i);
			orders.remove(entries[i].unique_entry_id);
			if(  i<current_stop  ) {
				current_stop --;
			}
			i--;
		} else if(  entries[i].pos == koord3d::invalid  ) {
			// ignore double entries just one after the other
			orders.remove(entries[i].unique_entry_id);
			entries.remove_at(i);
		}
		else {
			// next pos for check
			lastpos = entries[i].pos;
		}

		if(i > 0 && entries[i].is_flag_set(schedule_entry_t::wait_for_time))
		{
			// "minimum_loading" (wait for load) and wait_for_time are not compatible.
			entries[i].minimum_loading = 0;
		}
	}
	make_current_stop_valid();
	parse_orders();
}



bool schedule_t::remove()
{
	uint8 unique_entry_id = 255;

	if (current_stop < entries.get_count())
	{
		unique_entry_id = entries[current_stop].unique_entry_id;
	}

	bool ok = entries.remove_at(current_stop);

	if (ok)
	{
		orders.remove(unique_entry_id);
	}

	make_current_stop_valid();
	parse_orders();
	return ok;
}



void schedule_t::remove_entry( uint8 delete_enty )
{
	if( current_stop > delete_enty ) {
		current_stop--;
	}
	const uint16 removed_id = delete_enty < entries.get_count() ? entries[delete_enty].unique_entry_id : 0;
	bool ok = entries.remove_at(delete_enty);
	if (ok && removed_id != 0)
	{
		orders.remove(removed_id);
	}
	make_current_stop_valid();
	parse_orders();
}



void schedule_t::move_entry_forward( uint8 cur )
{
	if( entries.get_count() < 2 ) {
		return;
	}
	// so we have something to do
	uint8 new_cur = (cur + entries.get_count() - 1) % entries.get_count();
	schedule_entry_t cur_entry = entries[ cur ];
	entries.remove_at( cur );
	if ( cur==0 ) {
		current_stop = (current_stop + entries.get_count() - 1) % entries.get_count();
		entries.append( cur_entry );
	}
	else {
		if( current_stop == cur ) {
			current_stop = new_cur;
		}
		else if( current_stop == new_cur ) {
			current_stop++;
		}
		entries.insert_at( new_cur, cur_entry );
	}
	make_current_stop_valid();
}



void schedule_t::move_entry_backward( uint8 cur )
{
	if( entries.get_count() < 2 ) {
		return;
	}
	// so we have something to do
	uint8 new_cur = (cur + 1) % entries.get_count();
	schedule_entry_t cur_entry = entries[ cur ];
	entries.remove_at( cur );
	if ( new_cur==0 ) {
		entries.insert_at( 0, cur_entry );
		current_stop = (current_stop + 1) % entries.get_count();
	}
	else {
		if( current_stop == cur ) {
			current_stop = new_cur;
		}
		else if( current_stop == new_cur ) {
			current_stop --;
		}
		entries.insert_at( new_cur, cur_entry );
	}
	make_current_stop_valid();
}



void schedule_t::rdwr(loadsave_t *file)
{
	xml_tag_t f( file, "schedule_t" );

	make_current_stop_valid();

	uint8 size = entries.get_count();
	if(  file->is_version_less(101, 1)  ) {
		uint32 dummy=current_stop;
		file->rdwr_long(dummy);
		current_stop = (uint8)dummy;

		sint32 maxi=size;
		file->rdwr_long(maxi);
		DBG_MESSAGE("schedule_t::rdwr()","read schedule %p with %i entries",this,maxi);
		if(file->is_version_less(86, 10)) {
			// old array had different maxi-counter
			maxi ++;
		}
		size = (uint8)max(0,maxi);
	}
	else {
		file->rdwr_byte(current_stop);
		file->rdwr_byte(size);
		if(  file->is_version_atleast(102, 3) && file->get_extended_version() >= 9  ) {
			file->rdwr_bool(bidirectional);
			file->rdwr_bool(mirrored);
		}
	}
	entries.resize(size);

	if(file->is_version_less(99, 12)) {
		for(  uint8 i=0; i<size; i++  ) {
			koord3d pos;
			uint32 dummy;
			pos.rdwr(file);
			file->rdwr_long(dummy);
			entries.append(schedule_entry_t(pos, (uint8)dummy, 0, 0, 0, 0, get_next_free_unique_id(), 0, 0, 0, 0, 0, 0, 65535));
		}
	}
	else {
		// loading/saving new version
		for(  uint8 i=0;  i<size;  i++  ) {
			if(entries.get_count()<=i) {
				entries.append( schedule_entry_t() );
				entries[i].waiting_time_shift = 0;
				entries[i].spacing_shift = 0;
				entries[i].reverse = -1;
			}
			entries[i].pos.rdwr(file);
			if( file->get_extended_version() >= 10 && file->is_version_atleast(111, 2) ) {
				file->rdwr_short(entries[i].minimum_loading);
				if(entries[i].minimum_loading > 100 && spacing)
				{
					// Loading percentages of over 100 were almost invariably used
					// to set scheduled waiting points in 11.x and earlier.
					entries[i].minimum_loading = 0;
				}
			}
			else
			{
				// Previous versions had minimum_loading as a uint8.
				uint8 old_minimum_loading = (uint8)entries[i].minimum_loading;
				file->rdwr_byte(old_minimum_loading);
				entries[i].minimum_loading = (uint16)old_minimum_loading;

			}
			if(file->is_version_atleast(99, 18)) {
				file->rdwr_byte(entries[i].waiting_time_shift);

				if( file->get_extended_version() >= 9 && file->is_version_atleast(110, 6) ) {
					file->rdwr_short(entries[i].spacing_shift);
				}

				if(file->get_extended_version() >= 10)
				{
					file->rdwr_byte(entries[i].reverse);
					if(file->get_extended_revision() < 4 && file->get_extended_version() < 13 && entries[i].reverse)
					{
						// Older versions had true as a default: set to indeterminate.
						entries[i].reverse = -1;
					}
				}
				else
				{
					entries[i].reverse = -1;
				}
				if (file->get_extended_version() < 15)
				{
					if (file->is_loading()) // NOTE: this may be redundant and might be better of moved to the above line.
					{
						entries[i].unique_entry_id = get_next_free_unique_id();
						entries[i].flags = 0;
						entries[i].condition_bitfield_broadcaster = 0;
						entries[i].condition_bitfield_receiver = 0;
						entries[i].target_id_condition_trigger = 0;
						entries[i].target_id_couple = 0;
						entries[i].target_id_uncouple = 0;
						entries[i].target_unique_entry_uncouple = 0;
					}
					if (file->get_extended_version() >= 12) //12-14
					{
						// In older versions, there was a single wait_for_time boolean value,
						// rather than a bitfield of flags

						bool old_wait_for_time = entries[i].is_flag_set(schedule_entry_t::wait_for_time);

						file->rdwr_bool(old_wait_for_time);

						if (old_wait_for_time)
						{
							entries[i].set_flag(schedule_entry_t::wait_for_time);
						}
						else
						{
							entries[i].clear_flag(schedule_entry_t::wait_for_time);
						}
					}
					else if (file->is_loading()) // < 12
					{
						if (entries[i].minimum_loading > 100 && spacing)
						{
							entries[i].set_flag(schedule_entry_t::wait_for_time);
						}
						else
						{
							entries[i].clear_flag(schedule_entry_t::wait_for_time);
						}
					}

				}
				else // Newer version (>= 15) with bitfield and new data
				{
					file->rdwr_long(entries[i].flags);
					file->rdwr_short(entries[i].unique_entry_id);
					file->rdwr_short(entries[i].condition_bitfield_broadcaster);
					file->rdwr_short(entries[i].condition_bitfield_receiver);
					file->rdwr_short(entries[i].target_id_condition_trigger);
					file->rdwr_short(entries[i].target_id_couple);
					file->rdwr_short(entries[i].target_id_uncouple);
					file->rdwr_short(entries[i].target_unique_entry_uncouple);
					file->rdwr_short(entries[i].max_speed_kmh);
					if (file->is_version_ex_atleast(15, 8))
					{
						file->rdwr_short(entries[i].target_unique_entry_couple);
					}
					else if (file->is_loading())
					{
						entries[i].target_unique_entry_couple = 0;
					}
				}
			}

			if(entries[i].is_flag_set(schedule_entry_t::wait_for_time))
			{
				// "minimum_loading" (wait for load) and wait_for_time are not compatible.
				// Resolve this in games saved before this fix was implemented
				entries[i].minimum_loading = 0;
			}
		}
	}
	if(file->is_loading()) {
		editing_finished = true;
	}
	if(current_stop>=entries.get_count()  ) {
		if (!entries.empty()) {
			dbg->error("schedule_t::rdwr()","current_stop %i >count %i => current_stop = 0", current_stop, entries.get_count() );
		}
		current_stop = 0;
	}

	if(file->get_extended_version() >= 9 && file->get_extended_version() < 15)
	{
		// Older versions stored the spacing as whole numbers, rather than twelfths.
		sint16 sp = spacing / 12;
		file->rdwr_short(sp);
		if (file->is_loading())
		{
			// The saved value is the whole number of monthly departures; convert it
			// to twelfths. Clamp before multiplying so a malformed old value cannot
			// overflow the sint16 member.
			if (sp < 0)
			{
				spacing = 0;
			}
			else if (sp > 32767 / 12)
			{
				spacing = 32767;
			}
			else
			{
				spacing = sp * 12;
			}
		}
	}
	if (file->get_extended_version() >= 15)
	{
		file->rdwr_short(spacing);

		// Consist orders
		uint32 consist_orders_count = orders.get_count();
		file->rdwr_long(consist_orders_count);

		if(file->is_saving())
		{
			for(auto consist_order : orders)
			{
				file->rdwr_short(consist_order.key);
				consist_order.value.rdwr(file);
			}
		}

		if(file->is_loading())
		{
			orders.clear();
			for(uint32 i = 0; i < consist_orders_count; i ++)
			{
				uint16 schedule_id = 0;
				file->rdwr_short(schedule_id);
				consist_order_t order;
				order.rdwr(file);
				orders.put(schedule_id, order);
				parse_orders();
			}
		}
	}

	if( file->get_extended_version() >= 9 && file->is_version_atleast(110, 6) ) {
		file->rdwr_bool(same_spacing_shift);
	}
}


void schedule_t::rotate90( sint16 y_size )
{
	// now we have to rotate all entries ...
	for(schedule_entry_t & i : entries) {
		i.pos.rotate90(y_size);
	}
}


/*
 * compare this schedule (schedule) with another, passed in schedule
 */
bool schedule_t::matches(karte_t *welt, const schedule_t *schedule)
{
	if(  schedule == NULL  ) {
		return false;
	}
	// same pointer => equal!
	if(  this==schedule  ) {
		return true;
	}
	// different bidirectional or mirrored settings => not equal
	if ((this->bidirectional != schedule->bidirectional) || (this->mirrored != schedule->mirrored)) {
		return false;
	}
	// unequal count => not equal, but no match for empty schedules
	const uint8 min_count = min( schedule->entries.get_count(), entries.get_count() );
	if(  min_count==0  &&  schedule->entries.get_count()!=entries.get_count()  ) {
		return false;
	}
	if ( this->spacing != schedule->spacing ) {
		return false;
	}
	if (this->same_spacing_shift != schedule->same_spacing_shift) {
		return false;
	}
	// now we have to check all entries ...
	// we need to do this that complicated, because the last stop may make the difference
	uint32 f1=0, f2=0;
	while(  f1+f2<entries.get_count()+schedule->entries.get_count()  ) {

		if (f1 < entries.get_count() && f2 < schedule->entries.get_count()
			&& schedule->entries[(uint8)f2].pos == entries[(uint8)f1].pos
			&& schedule->entries[(uint8)f2].minimum_loading == entries[(uint8)f1].minimum_loading
			&& schedule->entries[(uint8)f2].waiting_time_shift == entries[(uint8)f1].waiting_time_shift
			&& schedule->entries[(uint8)f2].spacing_shift == entries[(uint8)f1].spacing_shift
			&& schedule->entries[(uint8)f2].flags == entries[(uint8)f1].flags
			&& schedule->entries[(uint8)f2].unique_entry_id == entries[(uint8)f1].unique_entry_id
			&& schedule->entries[(uint8)f2].condition_bitfield_broadcaster == entries[(uint8)f1].condition_bitfield_broadcaster
			&& schedule->entries[(uint8)f2].condition_bitfield_receiver == entries[(uint8)f1].condition_bitfield_receiver
			&& schedule->entries[(uint8)f2].target_id_condition_trigger == entries[(uint8)f1].target_id_condition_trigger
			&& schedule->entries[(uint8)f2].target_id_couple == entries[(uint8)f1].target_id_couple
			&& schedule->entries[(uint8)f2].target_id_uncouple == entries[(uint8)f1].target_id_uncouple
			&& schedule->entries[(uint8)f2].target_unique_entry_uncouple == entries[(uint8)f1].target_unique_entry_uncouple
			&& schedule->entries[(uint8)f2].target_unique_entry_couple == entries[(uint8)f1].target_unique_entry_couple
			&& check_consist_orders_for_match(entries[(uint8)f1].unique_entry_id, schedule, schedule->entries[(uint8)f2].unique_entry_id)
		  ) {
			f1++;
			f2++;
		}
		else {
			bool ok = false;
			if(  f1<entries.get_count()  ) {
				grund_t *gr1 = welt->lookup(entries[(uint8)f1].pos);
				if(  gr1  &&  gr1->get_depot()  ) {
					// skip depot
					f1++;
					ok = true;
				}
			}
			if(  f2<schedule->entries.get_count()  ) {
				grund_t *gr2 = welt->lookup(schedule->entries[(uint8)f2].pos);
				if(  gr2  &&  gr2->get_depot()  ) {
					ok = true;
					f2++;
				}
			}
			// no depot but different => do not match!
			if(  !ok  ) {
				/* in principle we could also check for same halt; but this is dangerous,
				 * since a rebuilding of a single square might change that
				 */
				return false;
			}
		}
	}
	return f1==entries.get_count()  &&  f2==schedule->entries.get_count();
}

bool schedule_t::check_consist_orders_for_match(uint16 entry_id_this, const schedule_t* other_schedule, uint16 entry_id_other_schedule) const
{
	if (orders.is_contained(entry_id_this) && other_schedule->orders.is_contained(entry_id_other_schedule))
	{
		consist_order_t this_order = orders.get(entry_id_this);
		consist_order_t other_order = other_schedule->orders.get(entry_id_other_schedule);

		return this_order == other_order;
	}
	else if (!orders.is_contained(entry_id_this) && !other_schedule->orders.is_contained(entry_id_other_schedule))
	{
		return true;
	}
	else
	{
		return false;
	}
}

bool schedule_t::entry_has_consist_order(uint16 unique_id) const
{
	if (orders.empty())
	{
		return false;
	}

	if (orders.is_contained(unique_id))
	{
		return true;
	}

	return false;
}

const consist_order_t& schedule_t::get_consist_order(uint16 unique_id)
{
	const consist_order_t &order = orders.get(unique_id);
	return order;
}

schedule_t::couple_target_state_t schedule_t::get_couple_target(uint16 unique_id, halthandle_t halt, convoihandle_t &target)
{
	target = convoihandle_t();
	const schedule_entry_t* entry = nullptr;

	for (const schedule_entry_t &e : entries)
	{
		if (e.unique_entry_id == unique_id)
		{
			entry = &e;
			break;
		}
	}

	if (!entry || !entry->is_flag_set(schedule_entry_t::schedule_entry_flag::couple))
	{
		return couple_not_configured;
	}

	const bool target_is_convoy = entry->is_flag_set(schedule_entry_t::schedule_entry_flag::couple_target_is_line_or_cnv);

	// Both target modes resolve only among convoys present at this halt and
	// loading here: a named line or convoy elsewhere cannot couple at this stop.
	if (halt.is_bound())
	{
		if (!target_is_convoy)
		{
			// Line
			linehandle_t line;
			line.set_id(entry->target_id_couple);

			for (auto c : halt->get_loading_convois())
			{
				if (c.is_bound() && line.is_bound() && c->get_line() == line)
				{
					target = c;
					return couple_target_present;
				}
			}
		}
		else
		{
			// Convoy
			for (auto c : halt->get_loading_convois())
			{
				if (c.is_bound() && c.get_id() == entry->target_id_couple)
				{
					target = c;
					return couple_target_present;
				}
			}
		}
	}

	// Not here. Distinguish waiting for a live target from a broken one with a
	// single is_bound() check: an id of 0 does not resolve, just like the id of a
	// deleted line or convoy.
	if (target_is_convoy)
	{
		convoihandle_t cnv;
		cnv.set_id(entry->target_id_couple);
		return cnv.is_bound() ? couple_target_absent : couple_target_missing;
	}
	linehandle_t line;
	line.set_id(entry->target_id_couple);
	return line.is_bound() ? couple_target_absent : couple_target_missing;
}


bool schedule_t::has_couple_without_target() const
{
	for (const schedule_entry_t &e : entries)
	{
		if (e.is_flag_set(schedule_entry_t::schedule_entry_flag::couple) && e.target_id_couple == 0)
		{
			return true;
		}
	}
	return false;
}


void schedule_t::remove_couple_without_target(karte_t *welt)
{
	cbuffer_t removed_stops;
	for (uint32 i = 0; i < entries.get_count(); i++)
	{
		schedule_entry_t &e = entries[i];
		if (e.is_flag_set(schedule_entry_t::schedule_entry_flag::couple) && e.target_id_couple == 0)
		{
			e.clear_flag(schedule_entry_t::schedule_entry_flag::couple);
			e.clear_flag(schedule_entry_t::schedule_entry_flag::couple_target_is_line_or_cnv);
			e.clear_flag(schedule_entry_t::schedule_entry_flag::couple_target_sch_is_reversed);
			e.target_unique_entry_couple = 0;
			orders.remove(e.unique_entry_id);
			const grund_t *gr = welt->lookup(e.pos);
			removed_stops.append(gr && gr->get_halt().is_bound() ? gr->get_halt()->get_name() : e.pos.get_str());
			removed_stops.append("\n");
		}
	}

	if (removed_stops.len() != 0)
	{
		cbuffer_t txt;
		txt.append(translator::translate("Couple orders with no coupling target selected have been removed from these stops:"));
		txt.append("\n");
		txt.append(removed_stops);
		create_win(new news_img(txt), w_time_delete, magic_none);
	}
	parse_orders();
}


uint32 schedule_t::sweep_references(karte_t *welt, bool to_convoy, uint16 id, bool remove, cbuffer_t summary[])
{
	uint32 changed = 0;

	for (uint8 pn = 0; pn < MAX_PLAYER_COUNT; pn++)
	{
		player_t *player = welt->get_player(pn);
		if (player == NULL)
		{
			continue;
		}

		// Every schedule that can hold consist-order references: this player's
		// lines and this player's convoys.
		for (uint8 pass = 0; pass < 2; pass++)
		{
			const uint32 count = pass == 0 ? player->simlinemgmt.get_all_lines().get_count() : welt->convoys().get_count();
			for (uint32 i = 0; i < count; i++)
			{
				schedule_t *schedule;
				const char *owner_name;
				if (pass == 0)
				{
					linehandle_t line = player->simlinemgmt.get_all_lines()[i];
					schedule = line->get_schedule();
					owner_name = line->get_name();
				}
				else
				{
					convoihandle_t cnv = welt->convoys()[i];
					if (!cnv.is_bound() || cnv->get_owner() != player)
					{
						continue;
					}
					schedule = cnv->get_schedule();
					owner_name = cnv->get_name();
				}

				if (schedule == NULL)
				{
					continue;
				}

				bool affects = false;
				for (uint32 j = 0; j < schedule->entries.get_count(); j++)
				{
					schedule_entry_t &e = schedule->entries[j];

					// A couple order whose target is removed keeps its flag and
					// becomes a broken-target order: carried out as if absent,
					// never assembled from the stop's pool.
					if (e.is_flag_set(schedule_entry_t::schedule_entry_flag::couple)
						&& e.is_flag_set(schedule_entry_t::schedule_entry_flag::couple_target_is_line_or_cnv) == to_convoy
						&& e.target_id_couple == id)
					{
						if (remove)
						{
							e.target_id_couple = 0;
							e.target_unique_entry_couple = 0;
							e.clear_flag(schedule_entry_t::schedule_entry_flag::couple_target_sch_is_reversed);
						}
						affects = true;
					}

					// An uncouple order whose receiver is removed becomes a plain
					// uncouple: its released vehicles go loose at the stop.
					if (e.is_flag_set(schedule_entry_t::schedule_entry_flag::uncouple_target_is_line_or_cnv) == to_convoy
						&& e.target_id_uncouple == id)
					{
						if (remove)
						{
							e.target_id_uncouple = 0;
							e.target_unique_entry_uncouple = 0;
						}
						affects = true;
					}

					if (e.is_flag_set(schedule_entry_t::schedule_entry_flag::cond_trigger_is_line_or_cnv) == to_convoy
						&& e.target_id_condition_trigger == id)
					{
						if (remove)
						{
							e.target_id_condition_trigger = 0;
						}
						affects = true;
					}

					if (consist_order_t *order = schedule->orders.access(e.unique_entry_id))
					{
						if (!order->is_available_to_any() && !order->is_available_to_same()
							&& order->get_available_to_is_convoy() == to_convoy
							&& order->get_available_to_id() == id)
						{
							if (remove)
							{
								order->set_available_to_same();
							}
							affects = true;
						}
					}
				}

				if (affects)
				{
					changed++;
					summary[pn].printf("%s\n", owner_name);
				}
			}
		}
	}

	return changed;
}


void schedule_t::report_reference_changes(karte_t *welt, const cbuffer_t summary[], uint32 changed, const char *header, koord pos)
{
	if (changed == 0)
	{
		return;
	}

	for (uint8 pn = 0; pn < MAX_PLAYER_COUNT; pn++)
	{
		if (summary[pn].len() == 0)
		{
			continue;
		}

		cbuffer_t txt;
		txt.append(header);
		txt.append("\n");
		txt.append(summary[pn]);

		player_t *owner = welt->get_player(pn);
		if (owner == welt->get_active_player())
		{
			create_win(new consist_change_news(txt), w_time_delete, magic_none);
		}
		if (owner)
		{
			welt->get_message()->add_message(txt, pos, message_t::warnings, PLAYER_FLAG | pn, IMG_EMPTY);
		}
	}
}


/*
 * Increment or decrement the given index according to the given direction.
 * Also switches the direction if necessary.
 * @author yobbobandana
 */
void schedule_t::increment_index(uint8 *index, bool *reversed) const {
	if( !get_count() )
	{
		return;
	}
	if( *reversed )
	{
		if( *index != 0 )
		{
			*index = *index - 1;
		}
		else if( mirrored )
		{
			*reversed = false;
			*index = get_count()>1 ? 1 : 0;
		}
		else
		{
			*index = get_count()-1;
		}
	}
	else
	{
		if( *index < get_count()-1 )
		{
			*index = *index + 1;
		}
		else if( mirrored && get_count()>1 )
		{
			*reversed = true;
			*index = get_count()-2;
		}
		else
		{
			*index = 0;
		}
	}
}

/**
 * Same as increment_index(), but skips waypoints.
 * @author suitougreentea
 */
void schedule_t::increment_index_until_next_halt(player_t *player, uint8 *index, bool *reversed) const {
	uint32 counter = get_count();
	while (counter --)
	{
		increment_index(index, reversed);
		const koord3d halt_position = entries[*index].pos;
		const halthandle_t halt = haltestelle_t::get_halt(halt_position, player);
		if (halt.is_bound()) return;
	}
}

bool schedule_t::is_reversing_stop(uint8 index) const
{
	if (index >= entries.get_count())
	{
		return false;
	}
	return entries[index].reverse == 1 || (mirrored && (index == 0 || index == entries.get_count() - 1));
}

// This can't inspect the loop beyond the end of the schedule. Because it doesn't make sense to do it if it can't be represented on the schedule UI.
// Also, if the end of the schedule is a waypoint, the scheduling may not be complete and such a setting is also deprecated.
uint32 schedule_t::calc_distance_to_next_halt(player_t *player, uint8 index) const
{
	uint32 distance=0;
	for (uint8 i=index; i<get_count()-1; i++) {
		const koord3d next_pos = entries[i+1].pos;
		const bool is_depot = world()->lookup(entries[i+1].pos)->get_depot();
		distance += shortest_distance(next_pos.get_2d(), entries[i].pos.get_2d()) * world()->get_settings().get_meters_per_tile();
		const halthandle_t halt = haltestelle_t::get_halt(next_pos, player);
		if (halt.is_bound() || is_depot) {
			return distance;
		}
	}
	return distance;
}

bool schedule_t::is_replenishment_point(uint8 index, player_t *player, waytype_t wt, uint16 traction_types) const
{
	if (index >= entries.get_count())
	{
		return false;
	}
	const schedule_entry_t &entry = entries[index];
	if (world()->get_settings().get_simplified_maintenance())
	{
		// Simplified maintenance replenishes every halt without a depot visit.
		// A visit to a halt replenishes the range and loads fuel for the next
		// leg in convoi_t::hat_gehalten(); a depot is an ordinary stop.
		return haltestelle_t::get_halt(entry.pos, player).is_bound();
	}
	const grund_t *gr = world()->lookup(entry.pos);
	if (gr != NULL && gr->get_depot() != NULL)
	{
		// A conditional depot entry is taken when the convoy needs to
		// replenish there; convoi_t::update_conditional_depot_state() and
		// convoi_t::advance_schedule() make that decision.
		return true;
	}
	const halthandle_t halt = haltestelle_t::get_halt(entry.pos, player);
	return halt.is_bound() && halt->can_replenish(wt, traction_types);
}

bool schedule_t::is_route_stop(uint8 index, player_t *player) const
{
	if (index >= entries.get_count())
	{
		return false;
	}
	const schedule_entry_t &entry = entries[index];
	if (entry.reverse >= 1)
	{
		return true;
	}
	const grund_t *gr = world()->lookup(entry.pos);
	if (gr != NULL && gr->get_depot() != NULL)
	{
		return true;
	}
	return haltestelle_t::get_halt(entry.pos, player).is_bound();
}


bool schedule_t::find_next_replenishment_point_steps(player_t *player, waytype_t wt, uint16 traction_types, uint8 index, bool reversed, uint8 &next_index, bool &next_reversed, uint64 &steps) const
{
	next_index = index;
	next_reversed = reversed;
	steps = 0;
	const uint32 count = entries.get_count();
	if (count == 0)
	{
		return false;
	}
	const uint32 walk_length = (is_mirrored() && count > 1) ? (count * 2 - 2) : count;
	uint8 walk_index = index;
	bool walk_reversed = reversed;
	for (uint32 i = 0; i < walk_length; i++)
	{
		const uint8 from = walk_index;
		increment_index(&walk_index, &walk_reversed);
		steps += schedule_coordinate_steps(entries[from].pos, entries[walk_index].pos);
		if (is_replenishment_point(walk_index, player, wt, traction_types))
		{
			next_index = walk_index;
			next_reversed = walk_reversed;
			return true;
		}
	}
	return false;
}


/**
 * Ordering based on halt id
 */
class HaltIdOrdering
{
public:
	bool operator()(const halthandle_t& a, const halthandle_t& b) const { return a.get_id() < b.get_id(); }
};


/**
 * compare this schedule (schedule) with another, ignoring order and exact positions and waypoints
 */
bool schedule_t::similar( const schedule_t *schedule, const player_t *player )
{
	if(  schedule == NULL  ) {
		return false;
	}
	// same pointer => equal!
	if(  this == schedule  ) {
		return true;
	}
	// unequal count => not equal
	const uint8 min_count = min( schedule->entries.get_count(), entries.get_count() );
	if(  min_count == 0  ) {
		return false;
	}
	// now we have to check all entries: So we add all stops to a vector we will iterate over
	vector_tpl<halthandle_t> halts;
	for(  uint8 idx = 0;  idx < this->entries.get_count();  idx++  ) {
		koord3d p = this->entries[idx].pos;
		halthandle_t halt = haltestelle_t::get_halt( p, player );
		if(  halt.is_bound()  ) {
			halts.insert_unique_ordered( halt, HaltIdOrdering() );
		}
	}
	vector_tpl<halthandle_t> other_halts;
	for(  uint8 idx = 0;  idx < schedule->entries.get_count();  idx++  ) {
		koord3d p = schedule->entries[idx].pos;
		halthandle_t halt = haltestelle_t::get_halt( p, player );
		if(  halt.is_bound()  ) {
			other_halts.insert_unique_ordered( halt, HaltIdOrdering() );
		}
	}
	// now compare them
	if(  other_halts.get_count() != halts.get_count()  ) {
		return false;
	}
	// number of unique halt similar => compare them now
	for(  uint32 idx = 0;  idx < halts.get_count();  idx++  ) {
		if(  halts[idx] != other_halts[idx]  ) {
			return false;
		}
	}
	return true;
}


void schedule_t::sprintf_schedule( cbuffer_t &buf ) const
{
	buf.append( current_stop );
	buf.printf( ",%i,%i,%i,%i,%i", bidirectional, mirrored, spacing, same_spacing_shift, orders.get_count()) ;
	buf.append( "|" );
	buf.append( (int)get_type() );
	// The number of entries follows the type, inside the type field: a reader
	// that does not know this field parses the type with atoi() and then skips
	// to the closing '|'. This reader uses the count to bound the entry loop,
	// which keeps an entry whose x coordinate is 33 distinct from the terminator
	// written after the entries.
	buf.append( "," );
	buf.append( (int)entries.get_count() );
	buf.append( "|" );
	FOR(minivec_tpl<schedule_entry_t>, const& i, entries)
	{
		buf.printf( "%s,%i,%i,%i,%i,%i,%i,%i,%i,%i,%i,%i,%i,%i,%i|", i.pos.get_str(),
			i.minimum_loading,
			(int)i.waiting_time_shift,
			(int)i.spacing_shift,
			(int)i.reverse,
			(int)i.flags,
			(int)i.unique_entry_id,
			(int)i.condition_bitfield_broadcaster,
			(int)i.condition_bitfield_receiver,
			(int)i.target_id_condition_trigger,
			(int)i.target_id_couple,
			(int)i.target_id_uncouple,
			(int)i.target_unique_entry_uncouple,
			(int)i.max_speed_kmh,
			(int)i.target_unique_entry_couple
		);
	}
	// The entries are terminated by the two characters "33"; the consist orders
	// follow, if any. The terminator is appended as text because cbuffer_t's
	// integer overload writes the decimal value of a character argument.
	buf.append( "33" );

	// Next, write the consist orders, if any

	for (auto& order : orders)
	{
		buf.printf(",%i,", order.key);
		order.value.sprintf_consist_order(buf);
	}
}


bool schedule_t::sscanf_schedule(const char* ptr)
{
	const char* p = ptr;
	// first: clear current schedule
	while (!entries.empty()) {
		remove();
	}
	// Consist orders are keyed by entry id. Clear them as well: a stale order
	// from the schedule this string is being read into must not survive the
	// reconstruction, and an old key must not capture a new entry that reuses
	// its id.
	orders.clear();
	if (p == NULL || *p == 0) {
		// empty string
		return false;
	}
	//  first get current_stop pointer
	current_stop = atoi(p);
	while (*p && isdigit(*p)) { p++; }
	if (*p && *p == ',') { p++; }
	//bidirectional flag
	if (*p && (*p != ',' && *p != '|')) { bidirectional = bool(atoi(p)); }
	while (*p && isdigit(*p)) { p++; }
	if (*p && *p == ',') { p++; }
	// mirrored flag
	if (*p && (*p != ',' && *p != '|')) { mirrored = bool(atoi(p)); }
	while (*p && isdigit(*p)) { p++; }
	if (*p && *p == ',') { p++; }
	// spacing
	if (*p && (*p != ',' && *p != '|')) { spacing = atoi(p); }
	while (*p && isdigit(*p)) { p++; }
	if (*p && *p == ',') { p++; }
	// same_spacing_shift flag
	if (*p && (*p != ',' && *p != '|')) { same_spacing_shift = bool(atoi(p)); }
	while (*p && isdigit(*p)) { p++; }
	if (*p && *p == ',') { p++; }
	// Consist order count
	uint32 consist_order_count = 0;
	if (*p && (*p != ',' && *p != '|')) { consist_order_count = atoi(p); }
	while (*p && isdigit(*p)) { p++; }
	if (*p && *p == ',') { p++; }

	if (*p != '|') {
		dbg->error("schedule_t::sscanf_schedule()", "incomplete entry termination!");
		return false;
	}
	p++;
	//  then schedule type
	int type = atoi(p);
	//  .. check for correct type
	if (type != (int)get_type()) {
		dbg->error("schedule_t::sscanf_schedule()", "schedule has wrong type (%d)! should have been %d.", type, get_type());
		return false;
	}
	// The type is followed by ",<entry count>" inside the type field (see
	// sprintf_schedule). The count is required: it bounds the entry loop, so an
	// entry whose x coordinate is 33 is not read as the terminator.
	while (*p && isdigit(*p)) {
		p++;
	}
	if (*p != ',') {
		dbg->error("schedule_t::sscanf_schedule()", "missing schedule entry count!");
		return false;
	}
	p++;
	if (!isdigit(*p)) {
		dbg->error("schedule_t::sscanf_schedule()", "missing schedule entry count!");
		return false;
	}
	const uint32 entry_count = atoi(p);
	while (*p && isdigit(*p)) {
		p++;
	}
	if (*p != '|') {
		dbg->error("schedule_t::sscanf_schedule()", "incomplete entry count!");
		return false;
	}
	p++;
	// The entry count is a uint8, and schedule authoring is capped at 254 entries;
	// reject a larger count before filling the entry vector.
	if (entry_count > 254) {
		dbg->error("schedule_t::sscanf_schedule()", "schedule has too many entries (%u)!", entry_count);
		return false;
	}
	const uint32 number_of_data_per_entry = 15 + 2; // +2 is necessary as a koord3d takes 3 values
	// now scan the entries
	for (uint32 entry_index = 0; entry_index < entry_count; entry_index++)
	{
		sint32 values[number_of_data_per_entry];
		for (sint8 i = 0; i < number_of_data_per_entry; i++)
		{
			values[i] = atoi(p);
			while (*p && (*p != ',' && *p != '|'))
			{
				p++;
			}
			if (i < number_of_data_per_entry - 1 && *p != ',')
			{
				dbg->error("schedule_t::sscanf_schedule()", "incomplete string!");
				return false;
			}
			if (i == number_of_data_per_entry - 1 && *p != '|')
			{
				dbg->error("schedule_t::sscanf_schedule()", "incomplete entry termination!");
				return false;
			}
			p++;
		}
		// ok, now we have a complete entry
		entries.append(schedule_entry_t(koord3d(values[0], values[1], (sint8)values[2]), (uint16)values[3], (sint8)values[4], (sint16)values[5], (sint8)values[6], (uint32)values[7], (uint16)values[8], (uint16)values[9], (uint16)values[10], (uint16)values[11], (uint16)values[12], (uint16)values[13], (uint16)values[14], (uint16)values[15], (uint16)values[16]));
	}
	if (p[0] != '3' || p[1] != '3')
	{
		dbg->error("schedule_t::sscanf_schedule()", "missing schedule entry terminator!");
		return false;
	}
	p += 2;
	// After the terminator the string ends, or the consist orders follow.
	if (consist_order_count == 0)
	{
		if (*p != 0)
		{
			dbg->error("schedule_t::sscanf_schedule()", "unexpected text after the schedule entries!");
			return false;
		}
	}
	else
	{
		if (*p != ',')
		{
			dbg->error("schedule_t::sscanf_schedule()", "missing consist-order separator!");
			return false;
		}
		p++;
	}

	// The consist orders follow the terminator as '<unique_entry_id>,<order
	// text>' pairs separated by commas, with no separator after the last order
	// text. The unique_entry_id has no fixed width, so its digits must be
	// skipped rather than assumed to be one character.
	for (uint32 i = 0; i < consist_order_count; i++)
	{
		if (*p == 0 || !isdigit(*p))
		{
			dbg->error("schedule_t::sscanf_schedule()", "missing consist-order unique_entry_id!");
			return false;
		}
		const uint32 index = atoi(p);
		while (*p && isdigit(*p))
		{
			p++;
		}
		if (*p != ',')
		{
			dbg->error("schedule_t::sscanf_schedule()", "incomplete consist-order header!");
			return false;
		}
		p++;

		consist_order_t order;
		p = order.sscanf_consist_order(p);
		orders.put(index, order);
		if (*p == ',')
		{
			p++;
		}
	}
	if (*p != 0)
	{
		dbg->error("schedule_t::sscanf_schedule()", "unexpected text after the consist orders!");
		return false;
	}

	parse_orders();
	return true;
}


uint32 schedule_t::get_travel_distance() const
{
	uint32 total_distance = 0;
	for (int i = 0; i < entries.get_count()-1; i++) {
		total_distance += shortest_distance(entries[i].pos.get_2d(), entries[i + 1].pos.get_2d());
	}
	if (mirrored) {
		total_distance *= 2;
	}
	else if (entries.get_count() > 1) {
		total_distance += shortest_distance(entries[entries.get_count()-1].pos.get_2d(), entries[0].pos.get_2d());
	}
	return total_distance;
}


void schedule_t::gimme_stop_name(cbuffer_t & buf, karte_t* welt, const player_t *player_, const schedule_entry_t &entry, bool no_control_tower )
{
	halthandle_t halt = haltestelle_t::get_halt(entry.pos, player_);
	if(halt.is_bound())
	{
		bool prefix = false;
		char modified_name[320];
		if(no_control_tower)
		{
			sprintf(modified_name, "%s [%s]", halt->get_name(), translator::translate("NO CONTROL TOWER"));
		}
		else
		{
			sprintf(modified_name, "%s", halt->get_name());
		}

		if(entry.is_flag_set(schedule_entry_t::wait_for_time) && !skinverwaltung_t::waiting_time)
		{
			buf.printf("[*] ");
			prefix = true;
		}
		if (entry.is_flag_set(schedule_entry_t::lay_over) && !skinverwaltung_t::layover)
		{
			buf.printf(translator::translate("[LO] "));
			prefix = true;
		}
		if (entry.is_flag_set(schedule_entry_t::force_range_stop) && !skinverwaltung_t::refuel)
		{
			buf.printf(translator::translate("[RS] "));
			prefix = true;
		}
		if (entry.is_flag_set(schedule_entry_t::ignore_choose) && !skinverwaltung_t::alerts)
		{
			buf.printf(translator::translate("[IC] "));
			prefix = true;
		}
		if (prefix == true)
		{
			buf.append(" ");
		}


		buf.printf("%s ", modified_name);
	}
	else {
		const grund_t* gr = welt->lookup(entry.pos);
		if(  gr==NULL  ) {
			buf.printf("%s ", translator::translate("Invalid coordinate"));
		}
		else if(  const char *label_text = gr->get_text()  ){
			if (gr->get_depot() != NULL) {
				buf.printf("%s %s ", translator::translate("Depot"), label_text);
			}
			else {
				buf.printf("%s ", label_text);
			}
		}
		else if(  gr->get_depot() != NULL  ) {
			buf.printf("%s ", translator::translate("Depot"));
		}
		else {
			buf.printf("%s ", translator::translate("Wegpunkt"));
		}
	}
}

void schedule_t::gimme_short_stop_name(cbuffer_t& buf, karte_t* welt, player_t const* const player_, const schedule_t *schedule, int i, int max_chars)
{
	if (i < 0 || schedule == NULL || i >= schedule->get_count()) {
		dbg->warning("void schedule_gui_t::gimme_short_stop_name()", "tried to receive unused entry %i in schedule %p.", i, schedule);
		return;
	}
	const schedule_entry_t& entry = schedule->entries[i];
	const char* p;
	halthandle_t halt = haltestelle_t::get_halt(entry.pos, player_);
	if (halt.is_bound()) {
		p = halt->get_name();
	}
	else {
		const grund_t* gr = welt->lookup(entry.pos);
		if (gr == NULL) {
			p = translator::translate("Invalid coordinate");
		}
		else if (gr->get_depot() != NULL) {
			p = translator::translate("Depot");
		}
		else {
			p = translator::translate("Wegpunkt");
		}
	}

	// Finally start to append the entry. Start with the most complicated...
	if (entry.is_flag_set(schedule_entry_t::wait_for_time) && entry.reverse == 1)
	{
		if (strlen(p) > (unsigned)max_chars - 8)
		{
			buf.printf("[*] %.*s... [<<]", max_chars - 12, p);
		}
		else
		{
			buf.append("[*] ");
			buf.append(p);
			buf.append(" [<<]");
		}
	}
	else if (entry.is_flag_set(schedule_entry_t::wait_for_time))
	{
		if (strlen(p) > (unsigned)max_chars - 4)
		{
			buf.printf("[*] %.*s...", max_chars - 8, p);
		}
		else
		{
			buf.append("[*] ");
			buf.append(p);
		}
	}
	else if (entry.reverse == 1)
	{
		if (strlen(p) > (unsigned)max_chars - 4)
		{
			buf.printf("%.*s... [<<]", max_chars - 8, p);
		}
		else
		{
			buf.append(p);
			buf.append(" [<<]");
		}
	}
	else if (strlen(p) > (unsigned)max_chars)
	{
		buf.printf("%.*s...", max_chars - 3, p);
	}
	else
	{
		buf.append(p);
	}
}


bool schedule_t::is_contained (koord3d pos)
{
	for(schedule_entry_t entry : entries) {
		if(pos == entry.pos)
		{
			return true;
		}
	}
	return false;
}


uint8 schedule_t::get_entry_index(halthandle_t halt, player_t *player, bool reverse) const
{
	if( !halt.is_bound() ) return -1;
	for (uint8 i = 0; i < entries.get_count(); i++) {
		// For schedules with station overlap we have to do a search from current convoy location
		uint8 check_index = current_stop;
		if (reverse) {
			check_index = (check_index+entries.get_count()-i)%entries.get_count();
		}
		else {
			check_index = (check_index+i)%entries.get_count();
		}

		halthandle_t entry_halt = haltestelle_t::get_halt(entries[check_index].pos, player);
		if( !entry_halt.is_bound() ) continue;

		if( halt==entry_halt ) {
			return check_index;
		}
	}
	return -1;
}


times_history_data_t::times_history_data_t() {
	for (uint16 i = 0; i < TIMES_HISTORY_SIZE; i++) {
		history[i] = 0;
	}
}

uint32 times_history_data_t::get_entry(uint16 index) const {
	if (index >= TIMES_HISTORY_SIZE) return 0;
	return history[index];
}

void times_history_data_t::put(uint32 time) {
	for (uint16 i = TIMES_HISTORY_SIZE - 1; i >= 1; i--) {
		history[i] = history[i - 1];
	}
	history[0] = time;
}

void times_history_data_t::set(uint16 index, uint32 time) {
	if (index >= TIMES_HISTORY_SIZE) return;
	history[index] = time;
}

uint32 times_history_data_t::get_average_seconds() const {
	uint64 total = 0;
	uint16 count = 0;
	for (uint16 i = 0; i < TIMES_HISTORY_SIZE; i++) {
		if (history[i] != 0) {
			total += history[i] * 6;
			count++;
		}
	}
	if (count == 0) return 0;
	return total / count;
}

uint16 schedule_t::get_next_free_unique_id() const
{
	uint16 next_free_unique_id = 0;
	bool reached_limit = false;

	for (uint8 i = 0; i < entries.get_count(); i++)
	{
		reached_limit = entries[i].unique_entry_id == 65535;

		if (reached_limit)
		{
			// https://www.youtube.com/watch?v=9D-QD_HIfjA
			break;
		}

		if (entries[i].unique_entry_id >= next_free_unique_id)
		{
			next_free_unique_id = entries[i].unique_entry_id + 1;
		}
	}

	if (reached_limit)
	{
		next_free_unique_id = 0;
		// Search again, this time for any free entry.
		for (uint8 i = 0; i < entries.get_count(); i++)
		{
			if (entries[i].unique_entry_id)
			{
				next_free_unique_id ++;
				i = 0; // Restart the search for every clash
			}
		}
	}

	return next_free_unique_id;
}

bool schedule_t::has_consist_orders() const
{
	return stop_orders_present;
}

bool schedule_t::entry_is_depot(uint16 unique_id) const
{
	const uint8 index = get_entry_from_unique_id(unique_id);
	if (index == 255 || world() == NULL)
	{
		return false;
	}
	const grund_t *gr = world()->lookup(entries[index].pos);
	return gr != NULL && gr->get_depot() != NULL;
}

uint8 schedule_t::get_entry_from_unique_id(uint16 unique_id) const
{
	for (uint8 i = 0; i < entries.get_count(); i++)
	{
		if (entries[i].unique_entry_id == unique_id)
		{
			return i;
		}
	}

	return 255;
}

uint16 schedule_t::get_unique_id_from_entry(uint8 entry) const
{
	return entries[entry].unique_entry_id;
}

void schedule_t::parse_orders()
{
	// All six tables are derived from the orders and are not serialised, so
	// recompute each of them from scratch. Clearing only the category tables
	// would leave class minima keyed by orders that are no longer present.
	catg_carried_to.clear();
	catg_carried_from.clear();
	passenger_min_class_carried_to.clear();
	passenger_min_class_carried_from.clear();
	mail_min_class_carried_to.clear();
	mail_min_class_carried_from.clear();

	stop_orders_present = false;

	if (orders.empty())
	{
		return;
	}

	for (auto order : orders)
	{
		const uint16 unique_id = order.key;
		if (get_entry_from_unique_id(unique_id) == 255 || entry_is_depot(unique_id))
		{
			continue;
		}
		stop_orders_present = true;
		vector_tpl<uint8> category_vector;
		uint8 min_class_passenger = goods_manager_t::passengers->get_number_of_classes();
		uint8 min_class_mail = goods_manager_t::mail->get_number_of_classes();
		for (uint32 i = 0; i < order.value.get_count(); i++)
		{
			const consist_order_element_t &slot = order.value.get_order(i);
			const uint8 catg_index = slot.get_catg_index();
			if (catg_index == consist_order_element_t::any_catg_index) {
				// The carried set of a wildcard slot cannot be known in advance.
				continue;
			}
			category_vector.append(catg_index);

			// A slot with no vehicle descriptions matches no vehicle at run time,
			// so there is no first description whose must_carry_class could be
			// read. The slot still declares its category. An optional slot can be
			// omitted during matching; the alternative's empty flag is a wildcard
			// and has no effect on this table.
			if (slot.get_count() == 0) {
				continue;
			}

			if (goods_manager_t::passengers->get_catg_index() == catg_index)
			{
				min_class_passenger = min(min_class_passenger, slot.get_vehicle_description(0).must_carry_class);
			}
			else if (goods_manager_t::mail->get_catg_index() == catg_index)
			{
				min_class_mail = min(min_class_mail, slot.get_vehicle_description(0).must_carry_class);
			}
		}
		catg_carried_from.put(unique_id, category_vector);
		passenger_min_class_carried_from.put(unique_id, min_class_passenger);
		mail_min_class_carried_from.put(unique_id, min_class_mail);
	}

	if (catg_carried_from.empty())
	{
		// There is no point in processing the rest of this
		return;
	}

	uint8 min_passenger_class = 0;
	uint8 min_mail_class = 0;
	vector_tpl<uint8> categories;

	vector_tpl<uint8> missing_categories;
	uint8 new_min_passenger_class = min_passenger_class;
	uint8 new_min_mail_class = min_mail_class;

	uint8 first_order = 255;

	for (uint8 i = 0; i < entries.get_count(); i++)
	{
		if (orders.is_contained(entries[i].unique_entry_id) && !entry_is_depot(entries[i].unique_entry_id))
		{
			if (first_order == 255)
			{
				first_order = i;
			}
			if (!categories.empty())
			{
				// Find categories carried in the previous entry not carried in this entry.
				for (auto c : categories)
				{
					if (!catg_carried_from.get(entries[i].unique_entry_id).is_contained(c))
					{
						missing_categories.append(c);
					}
				}
				catg_carried_to.put(entries[i].unique_entry_id, missing_categories);
			}

			categories = catg_carried_from.get(entries[i].unique_entry_id);
			missing_categories.clear();

			if (categories.is_contained(goods_manager_t::passengers->get_catg_index()))
			{
				new_min_passenger_class = passenger_min_class_carried_from.get(entries[i].unique_entry_id);

				if (min_passenger_class < new_min_passenger_class)
				{
					passenger_min_class_carried_to.put(entries[i].unique_entry_id, min_passenger_class);
				}
				min_passenger_class = new_min_passenger_class;
			}

			if (categories.is_contained(goods_manager_t::mail->get_catg_index()))
			{
				new_min_mail_class = mail_min_class_carried_from.get(entries[i].unique_entry_id);
				if (min_mail_class < new_min_mail_class)
				{
					mail_min_class_carried_to.put(entries[i].unique_entry_id, min_mail_class);
				}
				min_mail_class = new_min_mail_class;
			}
		}
	}

	// And now go back to the beginning of the schedule
	if (first_order < entries.get_count() && orders.is_contained(entries[first_order].unique_entry_id) && !entry_is_depot(entries[first_order].unique_entry_id))
	{
		if (!categories.empty())
		{
			// Find categories carried in the previous entry not carried in this entry.
			for (auto c : categories)
			{
				if (!catg_carried_from.get(entries[first_order].unique_entry_id).is_contained(c))
				{
					missing_categories.append(c);
				}
			}
			if (!missing_categories.empty())
			{
				catg_carried_to.put(entries[first_order].unique_entry_id, missing_categories);
			}
		}

		if (categories.is_contained(goods_manager_t::passengers->get_catg_index()))
		{
			new_min_passenger_class = passenger_min_class_carried_from.get(entries[first_order].unique_entry_id);

			if (min_passenger_class < new_min_passenger_class)
			{
				passenger_min_class_carried_to.put(entries[first_order].unique_entry_id, min_passenger_class);
			}
		}

		if (categories.is_contained(goods_manager_t::mail->get_catg_index()))
		{
			new_min_mail_class = mail_min_class_carried_from.get(entries[first_order].unique_entry_id);
			if (min_mail_class < new_min_mail_class)
			{
				mail_min_class_carried_to.put(entries[first_order].unique_entry_id, min_mail_class);
			}
		}
	}
}

bool schedule_t::carries_catg(uint8 catg_index) const
{
	for (auto c_collection : catg_carried_from)
	{
		for (auto c : c_collection.value)
		{
			if (c == catg_index)
			{
				return true;
			}
		}
	}
	return false;
}

uint8 schedule_t::min_class_carried(uint8 catg_index) const
{
	if (catg_index == goods_manager_t::passengers->get_catg_index())
	{
		uint8 min_class = goods_manager_t::passengers->get_number_of_classes();

		for (auto cl: passenger_min_class_carried_from)
		{
			if (cl.value < min_class)
			{
				min_class = cl.value;
			}
		}
		return min_class;
	}
	else if (catg_index == goods_manager_t::mail->get_catg_index())
	{
		uint8 min_class = goods_manager_t::mail->get_number_of_classes();

		for (auto cl : mail_min_class_carried_from)
		{
			if (cl.value < min_class)
			{
				min_class = cl.value;
			}
		}
		return min_class;
	}
	else
	{
		return 0;
	}
}
