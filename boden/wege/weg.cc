/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdio.h>
#include <tuple>
#include <algorithm>
#include <unordered_map>

#include "../../tpl/slist_tpl.h"

#include "weg.h"

#include "schiene.h"
#include "strasse.h"
#include "monorail.h"
#include "maglev.h"
#include "narrowgauge.h"
#include "kanal.h"
#include "runway.h"

#include "../grund.h"
#include "../../simmesg.h"
#include "../../simworld.h"
#include "../../display/simimg.h"
#include "../../simhalt.h"
#include "../../obj/simobj.h"
#include "../../player/simplay.h"
#include "../../obj/wayobj.h"
#include "../../obj/roadsign.h"
#include "../../obj/signal.h"
#include "../../obj/crossing.h"
#include "../../obj/bruecke.h"
#include "../../obj/tunnel.h"
#include "../../obj/gebaeude.h" // for ::should_city_adopt_this
#include "../../obj/pier.h"
#include "../../utils/cbuffer_t.h"
#include "../../dataobj/environment.h" // TILE_HEIGHT_STEP
#include "../../dataobj/translator.h"
#include "../../dataobj/loadsave.h"
#include "../../dataobj/environment.h"
#include "../../descriptor/way_desc.h"
#include "../../descriptor/tunnel_desc.h"
#include "../../descriptor/roadsign_desc.h"
#include "../../descriptor/building_desc.h" // for ::should_city_adopt_this
#include "../../utils/simstring.h"
#include "../../simcity.h"

#include "../../bauer/wegbauer.h"

#ifdef MULTI_THREAD
#include "../../utils/simthread.h"
static pthread_mutex_t weg_calc_image_mutex = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
static pthread_mutexattr_t mutex_attributes;
//static pthread_rwlockattr_t rwlock_attributes;

pthread_mutex_t weg_t::private_car_route_map::route_map_mtx = PTHREAD_MUTEX_INITIALIZER;
#endif


/**
 * Alle instantiierten Wege
 */
vector_tpl <weg_t *> alle_wege;

static slist_tpl<std::tuple<weg_t*, uint32, uint32>> pending_road_travel_time_updates;
/**
 * Get list of all ways
 */
const vector_tpl <weg_t *> & weg_t::get_alle_wege()
{
	return alle_wege;
}

uint32 weg_t::get_all_ways_count()
{
	return alle_wege.get_count();
}

void weg_t::clear_list_of__ways()
{
	alle_wege.clear();
}


// returns a way with matching waytype
weg_t* weg_t::alloc(waytype_t wt)
{
	weg_t *weg = NULL;
	switch(wt) {
		case tram_wt:
		case track_wt:
			weg = new schiene_t();
			break;
		case monorail_wt:
			weg = new monorail_t();
			break;
		case maglev_wt:
			weg = new maglev_t();
			break;
		case narrowgauge_wt:
			weg = new narrowgauge_t();
			break;
		case road_wt:
			weg = new strasse_t();
			break;
		case water_wt:
			weg = new kanal_t();
			break;
		case air_wt:
			weg = new runway_t();
			break;
		default:
			// keep compiler happy; should never reach here anyway
			assert(0);
			break;
	}
	return weg;
}


// returns a string with the "official name of the waytype"
const char *weg_t::waytype_to_string(waytype_t wt)
{
	switch(wt) {
		case tram_wt:        return "tram_track";
		case track_wt:       return "track";
		case monorail_wt:    return "monorail_track";
		case maglev_wt:      return "maglev_track";
		case narrowgauge_wt: return "narrowgauge_track";
		case road_wt:        return "road";
		case water_wt:       return "water";
		case air_wt:         return "air";
		default:
			// keep compiler happy; should never reach here anyway
			break;
	}
	return "invalid waytype";
}


sint32 weg_t::get_max_speed(bool needs_electrification) const
{
	if( needs_electrification && is_electrified() ) {
		if( grund_t* gr = welt->lookup(get_pos()) ) {
			// A maglev guideway is electrified by construction and has no
			// overhead-line way object, so the way object lookup may be empty.
			const wayobj_t *const wayobj = gr->get_wayobj(get_waytype());
			if (wayobj != NULL)
			{
				return min(max_speed, wayobj->get_desc()->get_topspeed());
			}
		}
	}
	return max_speed;
}

bool weg_t::charges_own_maintenance() const
{
	if(get_owner() == NULL)
	{
		return false;
	}
	const grund_t* const gr = welt->lookup(get_pos());
	if(gr == NULL)
	{
		// The ground has already been detached (this way is being destroyed
		// with it). Any tunnel on the tile has been removed by then, so the
		// way still has its own maintenance booking.
		return true;
	}
	const waytype_t wt = get_waytype();
	if(const tunnel_t* const tn = gr->find<tunnel_t>())
	{
		if(tn->get_waytype() == wt)
		{
			return false;
		}
	}
	return true;
}


void weg_t::book_maintenance_amount(player_t* player, const way_desc_t* way_desc, sint32 sign, bool diagonal)
{
	if(!player || !way_desc)
	{
		return;
	}
	sint64 maint = way_desc->get_maintenance_milli();
	if(diagonal)
	{
		// maint /= sqrt(2)
		maint *= 10;
		maint /= 14;
	}
	player_t::add_maintenance(player, sign * maint, MS_INFRASTRUCTURE, way_desc->get_finance_waytype());
}


void weg_t::book_maintenance(player_t* player, const way_desc_t* way_desc, sint32 sign)
{
	if(!player || !way_desc)
	{
		return;
	}
	check_diagonal();
	if(charges_own_maintenance())
	{
		book_maintenance_amount(player, way_desc, sign, is_diagonal());
	}
	player_t::add_way_length(player, sign * (is_diagonal() ? 7 : 10), way_desc->get_finance_waytype());
}


void weg_t::stop_charging_own_maintenance()
{
	// Uses the stored diagonal state so that exactly the amount booked by the
	// last booking operation is removed.
	book_maintenance_amount(get_owner(), desc, -1, is_diagonal());
}


void weg_t::start_charging_own_maintenance()
{
	check_diagonal();
	book_maintenance_amount(get_owner(), desc, +1, is_diagonal());
}


void weg_t::change_owner(player_t* new_owner)
{
	player_t* const old_owner = get_owner();
	if (old_owner == new_owner)
	{
		return;
	}
	book_maintenance(old_owner, desc, -1);
	obj_t::set_owner(new_owner);
	book_maintenance(new_owner, desc, +1);
}


void weg_t::set_desc(const way_desc_t *b, bool from_saved_game)
{
	if(desc && desc != b)
	{
		// Remove the old maintenance cost
		book_maintenance(get_owner(), get_desc(), -1);
	}

	if (!from_saved_game && desc != b)
	{
		// Add the new maintenance cost
		// Do not set this here if loading a saved game,
		// as this is already set in finish_rd
		book_maintenance(get_owner(), b, +1);
	}

	desc = b;

	// A maglev guideway delivers power by construction. The flag is derived
	// state: weg_t::rdwr discards it on load and rebuilds it here, so no
	// savegame revision is needed for this.
	if (b != NULL && b->get_wtyp() == maglev_wt)
	{
		set_electrify(true);
	}

	// NOTE: When loading from a saved game, gr is always uninitialised.
	grund_t* gr = welt->lookup(get_pos());
	if(!gr)
	{
		gr = welt->lookup_kartenboden(get_pos().get_2d());
	}

	const bruecke_t* bridge = gr ? gr->find<bruecke_t>() : NULL;
	const tunnel_t* tunnel = gr ? gr->find<tunnel_t>() : NULL;
	bool on_pier = gr ? gr->get_typ() == grund_t::pierdeck : false;

#ifdef MULTI_THREAD_CONVOYS
	if (!from_saved_game && env_t::networkmode)
	{
		// In network mode, we cannot have set_desc running concurrently with
		// convoy path-finding because  whether the convoy path-finder is called
		// on this tile of way before or after this function is indeterminate.
		world()->await_convoy_threads();
	}
#endif

	// Check degraded unowned tram lines, and remove them
	// This includes disused railway crossings
	if (!from_saved_game && get_waytype() == road_wt)
	{
		const weg_t* tramway = gr ? gr->get_weg(track_wt) : NULL;
		if (tramway && tramway->get_remaining_wear_capacity() == 0 && tramway->get_owner() == NULL)
		{
			// Fully degraded, unowned tram line: delete
			gr->remove_everything_from_way(get_owner(), track_wt, ribi_t::none);
			gr->mark_image_dirty();
		}
	}

	max_axle_load = desc->get_max_axle_load();
	if(on_pier){
		if(desc->get_wtyp() == road_wt){ //roads can have one vehicle in each direction
			uint16 pier_max_load = pier_t::get_max_axle_load_deck_total(gr) / 2;
			if(pier_max_load < max_axle_load){
				max_axle_load = pier_max_load;
			}
		}else{
			max_axle_load = pier_t::get_max_axle_load_deck_total(gr, max_axle_load);
		}
	}

	// Clear the old constraints then add all sources of constraints again.
	// (Removing will not work in cases where a way and another object,
	// such as a bridge, tunnel or wayobject, share a constraint).
	clear_way_constraints();
	add_way_constraints(desc->get_way_constraints()); // Add the way's own constraints
	if(bridge)
	{
		add_way_constraints(bridge->get_desc()->get_way_constraints());
	}
	if(tunnel)
	{
		add_way_constraints(tunnel->get_desc()->get_way_constraints());
	}
	const wayobj_t* wayobj = gr ? gr->get_wayobj(get_waytype()) : NULL;
	if(wayobj)
	{
		add_way_constraints(wayobj->get_desc()->get_way_constraints());
	}

	if(desc->is_mothballed())
	{
		degraded = true;
		remaining_wear_capacity = 0;
		replacement_way = NULL;
		if(!from_saved_game)
		{
			// We need to know when the way was degraded as well as upgraded
			last_renewal_month_year = welt->get_timeline_year_month();
		}
	}
	else if(!from_saved_game)
	{
		remaining_wear_capacity = desc->get_wear_capacity();
		degraded = false;
		replacement_way = desc;
		last_renewal_month_year = welt->get_timeline_year_month();
		calc_speed_limit(gr, from_saved_game, bridge, tunnel);
		const grund_t* gr = welt->lookup(get_pos());
		if(gr)
		{
			roadsign_t* rs = gr->find<roadsign_t>();
			if(!rs)
			{
				rs =  gr->find<signal_t>();
			}
			if(rs && rs->get_desc()->is_retired(welt->get_timeline_year_month()))
			{
				// Upgrade obsolete signals and signs when upgrading the underlying way if possible.
				rs->upgrade(welt->lookup_kartenboden(get_pos().get_2d())->get_hoehe() != get_pos().z);
			}
		}
	}
}

void weg_t::calc_speed_limit(grund_t* gr, bool from_saved, const bruecke_t* bridge, const tunnel_t* tunnel)
{
	const slope_t::type hang = gr ? gr->get_weg_hang() : slope_t::flat;

	if (!bridge)
	{
		bridge = gr ? gr->find<bruecke_t>() : nullptr;
	}

	if (!tunnel)
	{
		tunnel = gr ? gr->find<tunnel_t>() : nullptr;
	}

	const sint32 old_max_speed = get_max_speed();
	const sint32 way_max_speed = desc->get_topspeed();

	if (old_max_speed > 0 || !from_saved)
	{
		if (is_degraded() && old_max_speed == way_max_speed)
		{
			// The maximum speed has to be reduced on account of the degradation.
			if (get_remaining_wear_capacity() > 0)
			{
				set_max_speed(way_max_speed / 2);
			}
			else
			{
				set_max_speed(0);
			}
		}
		else
		{
			set_max_speed(way_max_speed);
		}
	}

	if (hang != slope_t::flat)
	{
		const uint slope_height = (hang & 7) ? 1 : 2;
		if (slope_height == 1)
		{
			uint32 gradient_speed = desc->get_topspeed_gradient_1();
			if (is_degraded())
			{
				if (get_remaining_wear_capacity() > 0)
				{
					gradient_speed /= 2;
				}
				else
				{
					gradient_speed = 0;
				}
			}
			if (bridge)
			{
				set_max_speed(min(gradient_speed, bridge->get_desc()->get_topspeed_gradient_1()));
			}
			else if (tunnel)
			{
				set_max_speed(min(gradient_speed, tunnel->get_desc()->get_topspeed_gradient_1()));
			}
			else
			{
				set_max_speed(gradient_speed);
			}
		}
		else
		{
			uint32 gradient_speed = desc->get_topspeed_gradient_2();
			if (is_degraded())
			{
				if (get_remaining_wear_capacity() > 0)
				{
					gradient_speed /= 2;
				}
				else
				{
					gradient_speed = 0;
				}
			}
			if (bridge)
			{
				set_max_speed(min(gradient_speed, bridge->get_desc()->get_topspeed_gradient_2()));
			}
			else if (tunnel)
			{
				set_max_speed(min(gradient_speed, tunnel->get_desc()->get_topspeed_gradient_2()));
			}
			else
			{
				set_max_speed(gradient_speed);
			}
		}
	}
	else
	{
		if (bridge)
		{
			set_max_speed(min(desc->get_topspeed(), bridge->get_desc()->get_topspeed()));
		}
		else if (tunnel)
		{
			set_max_speed(min(desc->get_topspeed(), tunnel->get_desc()->get_topspeed()));
		}
		else if (old_max_speed == 0)
		{
			if (is_degraded())
			{
				// The maximum speed has to be reduced on account of the degradation.
				if (get_remaining_wear_capacity() > 0)
				{
					set_max_speed(desc->get_topspeed() / 2);
				}
				else
				{
					set_max_speed(0);
				}
			}
			else
			{
				set_max_speed(way_max_speed);
			}
		}
	}

	if (desc->get_wtyp() == road_wt)
	{
		if (hat_gehweg())
		{
			if (welt->get_settings().get_town_road_speed_limit())
			{
				set_max_speed(min(welt->get_settings().get_town_road_speed_limit(), get_desc()->get_topspeed()));
			}
			else
			{
				set_max_speed(get_desc()->get_topspeed());
			}
		}
	}
}


/**
 * initializes statistic array
 */
void weg_t::init_statistics()
{
	for(  int type=0;  type<MAX_WAY_STATISTICS;  type++  ) {
		for(  int month=0;  month<MAX_WAY_STAT_MONTHS;  month++  ) {
			statistics[month][type] = 0;
		}
	}
	for(  int type=0;  type<MAX_WAY_TRAVEL_TIMES;  type++  ) {
		for(  int month=0;  month<MAX_WAY_STAT_MONTHS;  month++  ) {
			travel_times[month][type] = 0;
		}
	}
	creation_month_year = welt->get_timeline_year_month();
}


/**
 * Initializes all member variables
 */
void weg_t::init()
{
	ribi = ribi_maske = ribi_t::none;
	max_speed = 450;
	max_axle_load = 1000;
	bridge_weight_limit = UINT32_MAX_VALUE;
	desc = 0;
	init_statistics();
	alle_wege.append(this);
	flags = 0;
	image = IMG_EMPTY;
	foreground_image = IMG_EMPTY;
	public_right_of_way = false;
	degraded = false;
	remaining_wear_capacity = 100000000;
	replacement_way = NULL;
#ifdef MULTI_THREAD
	pthread_mutexattr_init(&mutex_attributes);
	//int error = pthread_rwlockattr_init(&rwlock_attributes);
	//assert(error == 0);
	//int error = pthread_rwlock_init(&private_car_store_route_rwlock, &rwlock_attributes);
	//assert(error == 0);
#endif
	for(uint32 j=0; j<2; j++){
		for(uint32 i=0; i<5; i++){
			private_car_routes[j][i].set_route_map_elem(j);
		}
	}
}


void weg_t::notify_road_way_changed() const
{
	if (world() != NULL)
	{
		world()->bump_road_way_generation();
	}
}


weg_t::~weg_t()
{
	if (!welt->is_destroying())
	{
#ifdef MULTI_THREAD
		welt->await_private_car_threads();
#endif
		if (wtyp == road_wt)
		{
			notify_road_way_changed();
		}
		// This is possibly unnecessary and may lead to crashes
		//delete_all_routes_from_here();

		alle_wege.remove(this);
		player_t *player = get_owner();
		if (player  &&  desc)
		{
			if (charges_own_maintenance())
			{
				book_maintenance_amount(player, desc, -1, is_diagonal());
			}
			player_t::add_way_length( player, is_diagonal() ? -7 : -10, desc->get_finance_waytype());
		}
	}

}


void weg_t::rdwr(loadsave_t *file)
{
	xml_tag_t t( file, "weg_t" );

	// save owner
	if(  file->is_version_atleast(99, 6)  ) {
		sint8 spnum=get_owner_nr();
		file->rdwr_byte(spnum);
		set_owner_nr(spnum);
	}

	// all connected directions
	uint8 dummy8 = ribi;
	file->rdwr_byte(dummy8);
	if(  file->is_loading()  ) {
		ribi = dummy8 & 15; // before: high bits was maske
		ribi_maske = 0; // maske will be restored by signal/roadsing
	}

	sint16 dummy16=max_speed;
	file->rdwr_short(dummy16);
	max_speed=dummy16;

	if(  file->is_version_atleast(89, 0)  ) {
		dummy8 = flags;
		file->rdwr_byte(dummy8);
		if(  file->is_loading()  ) {
			// all other flags are restored afterwards
			flags = dummy8 & HAS_SIDEWALK;
		}
	}

	const uint32 max_stat_types = file->get_extended_version() >= 15 || (file->get_extended_version() == 14 && file->get_extended_revision() >= 19) ? MAX_WAY_STATISTICS : 2;

	for(uint32 type = 0; type < max_stat_types; type++)
	{
		for(uint32 month = 0; month < MAX_WAY_STAT_MONTHS; month++)
		{
			sint32 w = statistics[month][type];
			file->rdwr_long(w);
			statistics[month][type] = (sint16)w;
		}
	}


	if (file->is_loading() && ((file->get_extended_version() < 14) || (file->get_extended_version() == 14 && file->get_extended_revision() < 19)))
	{
		// Very early version - initialise the travel time statistics
		for(uint32 type = 0; type < MAX_WAY_TRAVEL_TIMES; type++)
		{
			for (uint32 month = 0; month < MAX_WAY_STAT_MONTHS; month++)
			{
				travel_times[month][type] = 0;
			}
		}
	}

	// NOTE: Revision 24 refers to the travel-time-congestion patch - if other patches that increment this number are merged first, then this must be updated too.
	else if(file->is_loading() && file->get_extended_version() == 14 && file->get_extended_revision() >= 19 && file->get_extended_revision() < 24)
	{
		// Older version - estimate travel time statistics from deprecated stopped vehicle statistics
		// Use 10 seconds as the base time to cross the way ? the actual value is not important at all but the ratio is.
		uint32 mul = (uint32)welt->get_seconds_to_ticks(10);

		for (uint32 month = 0; month < MAX_WAY_STAT_MONTHS; month++)
		{
			uint32 w = travel_times[month][WAY_TRAVEL_TIME_ACTUAL];

			// Get the now-deprecated stopped vehicles count
			file->rdwr_long(w);

			travel_times[month][WAY_TRAVEL_TIME_IDEAL] = statistics[month][WAY_STAT_CONVOIS] * mul;

			// We'll estimate a stopped vehicle to take twice longer than usual to cross the tile
			travel_times[month][WAY_TRAVEL_TIME_ACTUAL] = (statistics[month][WAY_STAT_CONVOIS] + (uint32)w) * mul;
		}
	}

	// NOTE: Revision 24 refers to the travel-time-congestion patch - if other patches that increment this number are merged first, then this must be updated too.
	else if ((file->get_extended_version() >= 15) || (file->get_extended_version() == 14 && file->get_extended_revision() >= 24))
	{
		for(uint32 type = 0; type < MAX_WAY_TRAVEL_TIMES; type++)
		{
			for (uint32 month = 0; month < MAX_WAY_STAT_MONTHS; month++)
			{
				uint32 w = travel_times[month][type];
				file->rdwr_long(w);
				travel_times[month][type] = (uint32)w;
			}
		}
	}

	if(file->get_extended_version() >= 1)
	{
		if (max_axle_load > 32768) {
			dbg->error("weg_t::rdwr()", "Max axle load out of range");
		}
		uint16 wdummy16 = max_axle_load;
		file->rdwr_short(wdummy16);
		max_axle_load = wdummy16;
	}

	if(file->get_extended_version() >= 12)
	{
		bool prow = public_right_of_way;
		file->rdwr_bool(prow);
		public_right_of_way = prow;
		uint32 rwc = remaining_wear_capacity;
		file->rdwr_long(rwc);
		remaining_wear_capacity = rwc;
		uint16 cmy = creation_month_year;
		file->rdwr_short(cmy);
		creation_month_year = cmy;
		uint16 lrmy = last_renewal_month_year;
		file->rdwr_short(lrmy);
		last_renewal_month_year = lrmy;
		bool deg = degraded;
		file->rdwr_bool(deg);
		degraded = deg;
	}

	if (file->get_extended_version() >= 15 || (file->get_extended_version() >= 14 && file->get_extended_revision() >= 19))
	{
		const uint32 route_array_number = file->get_extended_version() >= 15 || file->get_extended_revision() >= 20 ? 2 : 1;

		if (file->is_saving())
		{
			for (uint32 i = 0; i < route_array_number; i++)
			{
				for (uint32 j = 0; j < 5; j++) {
					private_car_routes[i][j].rdwr(file);
				}
			}
		}
		else // Loading
		{
			for (uint32 i = 0; i < route_array_number; i++)
			{
				// Unfortunately, the way private car routes are stored has changed a number of times in an effort to save memory.
				if((file->get_extended_version()==14 && file->get_extended_revision() >= 19) || file->get_extended_version() > 14) {
					if(file->get_extended_version() == 14 && file->get_extended_revision() < 37) {
						uint32 private_car_routes_count = 0;
						file->rdwr_long(private_car_routes_count);
						for (uint32 j = 0; j < private_car_routes_count; j++) {
							koord destination;
							destination.rdwr(file);
							if (file->get_extended_revision() < 33) {
								// Koord3d representation
								koord3d next_tile;
								next_tile.rdwr(file);
								private_car_routes[i][get_map_idx(next_tile)].insert_unique(destination);
							} else {
								// Integer-neighbour representation
								uint8 next_tile_neighbour;
								file->rdwr_byte(next_tile_neighbour);
								private_car_routes[i][get_map_idx(private_car_t::neighbour_from_int(get_pos(), next_tile_neighbour))].insert_unique(destination);
							}
						}
					} else {
						// Container membership representation
						for(uint8 j=0; j<5; j++) {
							private_car_routes[i][j].rdwr(file);
						}

						if(file->is_version_ex_less(14,39)) {
							// Correct for nsew->nesw change
							std::swap(private_car_routes[i][1],private_car_routes[i][2]);
						}
					}
				}
			}
		}
	}

}



void weg_t::private_car_route_map::rdwr(loadsave_t *file){
	if(file->is_saving()){

		uint32 count=get_count();
		//single or null
		if(count < 2){
			file->rdwr_long(count);
			if(count==1){
				single_koord.rdwr(file);
			}
			return;
		}
		//use negative coords to store index and link mode
		if(link_mode == link_mode_master){
			count+=2;
		}else{
			count=2;
		}
		file->rdwr_long(count);
		koord idx1,idx2;
		idx1.x = -2;
		idx1.y = static_cast<sint16>((idx >> 16) & 0xFFFF);
		idx1.rdwr(file);
		idx2.x = -1 - (sint16)link_mode;
		idx2.y = static_cast<sint16>((idx) & 0xFFFF);
		idx2.rdwr(file);
		//save the destination list
		if(link_mode==link_mode_master){
			for(uint32 k = 0; k < get_count(); k++){
				route_maps[route_map_elem][idx].destinations.get_by_index(k).rdwr(file);
			}
		}
	}else{
		uint32 count=0;
		file->rdwr_long(count);
		resize(0);
		if(count == 1){
			single_koord.rdwr(file);
			link_mode = link_mode_single;
		}else if(count >= 2){
			koord idx1,idx2;
			idx1.rdwr(file);
			idx2.rdwr(file);
			if(idx1.x == -2){
				//newer file, extract index and link mode
				idx =  uint32(static_cast<uint16>(idx1.y)) << 16;
				idx |= uint32(static_cast<uint16>(idx2.y));
				link_mode = -1 - idx2.x;
				if(link_mode == link_mode_master){
					route_maps[route_map_elem].store_at(idx,list_t());
					route_maps[route_map_elem][idx].destinations.resize(count-2);
				}
			}else{
				//older file, just append destinations
				resize(count);
				insert_unique(idx1);
				insert_unique(idx2);
			}
			//for master or old file, read remaining destinations
			for(uint32 k=2; k<count; k++){
				koord dest; dest.rdwr(file);
				insert_unique(dest);
			}
		}
	}
}

weg_t::runway_directions weg_t::get_runway_directions() const
{
	bool runway_36_18 = false;
	bool runway_09_27 = false;

	switch (get_ribi())
	{
	case 1: // north
	case 4: // south
	case 5: // north-south
	case 7: // north-south-east
	case 13: // north-south-west
		runway_36_18 = true;
		break;
	case 2: // east
	case 8: // west
	case 10: // east-west
	case 11: // east-west-north
	case 14: // east-west-south
		runway_09_27 = true;
		break;
	case 15: // all
		runway_36_18 = true;
		runway_09_27 = true;
		break;
	default:
		runway_36_18 = false;
		runway_09_27 = false;
		break;
	}

	return runway_directions(runway_36_18, runway_09_27);
}

uint32 weg_t::get_runway_length(bool runway_36_18) const
{
	if(get_waytype() != air_wt)
	{
		return 0;
	}

	uint32 runway_tiles = 0;
	koord3d pos = get_pos();
	bool more_runway_left = true;
	bool counting_runway_forward = true;

	if (runway_36_18 == true)
	{
		for (uint32 i = 0; more_runway_left == true; i++)
		{
			grund_t *gr = welt->lookup_kartenboden(pos.x, pos.y);
			runway_t * sch1 = gr ? (runway_t *)gr->get_weg(air_wt) : NULL;
			if (counting_runway_forward == true)
			{
				if (sch1 != NULL)
				{
					pos.y += 1;
					if ((sch1->get_ribi_unmasked() == 1))
					{
						counting_runway_forward = false;
						pos = get_pos();
					}
				}
				else
				{
					counting_runway_forward = false;
					pos = get_pos();
				}
			}

			else
			{
				if (sch1 != NULL)
				{
					pos.y -= 1;
					if ((sch1->get_ribi_unmasked() == 4))
					{
						more_runway_left = false;
						runway_tiles = i;
					}
				}
				else
				{
					more_runway_left = false;
					runway_tiles = i;
				}
			}
		}
		return runway_tiles;
	}

	// From here on in, we are testing the 9/27 direction

	runway_tiles = 0;
	pos = get_pos();
	more_runway_left = true;
	counting_runway_forward = true;

	for (uint32 i = 0; more_runway_left == true; i++)
	{
		grund_t *gr = welt->lookup_kartenboden(pos.x, pos.y);
		runway_t * sch1 = gr ? (runway_t *)gr->get_weg(air_wt) : NULL;
		if (counting_runway_forward == true)
		{
			if (sch1 != NULL)
			{
				pos.x += 1;
				if ((sch1->get_ribi_unmasked() == 8))
				{
					counting_runway_forward = false;
					pos = get_pos();
				}
			}
			else
			{
				counting_runway_forward = false;
				pos = get_pos();
			}
		}

		else
		{
			if (sch1 != NULL)
			{
				pos.x -= 1;
				if ((sch1->get_ribi_unmasked() == 2))
				{
					more_runway_left = false;
					runway_tiles = i;
				}
			}
			else
			{
				more_runway_left = false;
				runway_tiles = i;
			}
		}
	}
	return runway_tiles;
}

/**
 * called during map rotation
 */
void weg_t::rotate90()
{
	obj_t::rotate90();
	ribi = ribi_t::rotate90( ribi );
	ribi_maske = ribi_t::rotate90( ribi_maske );
}


/**
 * counts signals on this tile;
 * It would be enough for the signals to register and unregister themselves, but this is more secure ...
 */
void weg_t::count_sign()
{
	const uint8 old_crossing = flags & HAS_CROSSING;
	const uint16 old_max_speed = max_speed;
	// Either only sign or signal please ...
	flags &= ~(HAS_SIGN|HAS_SIGNAL|HAS_CROSSING);
	const grund_t *gr=welt->lookup(get_pos());
	if(gr) {
		uint8 i = 1;
		// if there is a crossing, the start index is at least three ...
		if(  gr->ist_uebergang()  ) {
			flags |= HAS_CROSSING;
			i = 3;
			const crossing_t* cr = gr->find<crossing_t>();
			sint32 top_speed = cr ? cr->get_desc()->get_maxspeed(cr->get_desc()->get_waytype(0) == get_waytype() ? 0 : 1) : SINT32_MAX_VALUE;
			if(  top_speed < max_speed  ) {
				max_speed = top_speed;
			}
		}
		if (wtyp == road_wt && ((flags & HAS_CROSSING) != old_crossing || max_speed != old_max_speed)) {
			notify_road_way_changed();
		}
		// since way 0 is at least present here ...
		for( ;  i<gr->get_top();  i++  ) {
			obj_t *obj=gr->obj_bei(i);
			// sign for us?
			if(  roadsign_t const* const sign = obj_cast<roadsign_t>(obj)  ) {
				if(  sign->get_desc()->get_wtyp() == get_desc()->get_wtyp()  ) {
					// here is a sign ...
					flags |= HAS_SIGN;
					return;
				}
			}
			if(  signal_t const* const signal = obj_cast<signal_t>(obj)  ) {
				if(  signal->get_desc()->get_wtyp() == get_desc()->get_wtyp()  ) {
					// here is a signal ...
					flags |= HAS_SIGNAL;
					return;
				}
			}
		}
	}
	else if (wtyp == road_wt && old_crossing != 0) {
		notify_road_way_changed();
	}
}


void weg_t::set_images(image_type typ, uint8 ribi, bool snow, bool switch_nw)
{
	switch(typ) {
		case image_flat:
		default:
			set_image( desc->get_image_id( ribi, snow ) );
			set_after_image( desc->get_image_id( ribi, snow, true ) );
			break;
		case image_slope:
			set_image( desc->get_slope_image_id( (slope_t::type)ribi, snow ) );
			set_after_image( desc->get_slope_image_id( (slope_t::type)ribi, snow, true ) );
			break;
		case image_switch:
			set_image( desc->get_image_nr_switch(ribi, snow, switch_nw) );
			set_after_image( desc->get_image_nr_switch(ribi, snow, switch_nw, true) );
			break;
		case image_diagonal:
			set_image( desc->get_diagonal_image_id(ribi, snow) );
			set_after_image( desc->get_diagonal_image_id(ribi, snow, true) );
			break;
	}
}


// much faster recalculation of season image
bool weg_t::check_season(const bool calc_only_season_change)
{
	if(  calc_only_season_change  ) { // nothing depends on season, only snowline
		return true;
	}

	// no way to calculate this or no image set (not visible, in tunnel mouth, etc)
	if(  desc == NULL  ||  image == IMG_EMPTY  ) {
		return true;
	}

	grund_t *from = welt->lookup( get_pos() );

	// use snow image if above snowline and above ground
	bool snow = (from->ist_karten_boden()  ||  !from->ist_tunnel())  &&  (get_pos().z  + from->get_weg_yoff()/TILE_HEIGHT_STEP >= welt->get_snowline()  ||  welt->get_climate( get_pos().get_2d() ) == arctic_climate);
	bool old_snow = (flags&IS_SNOW) != 0;
	if(  !(snow ^ old_snow)  ) {
		// season is not changing ...
		return true;
	}

	// set snow flake
	flags &= ~IS_SNOW;
	if(  snow  ) {
		flags |= IS_SNOW;
	}

	slope_t::type hang = from->get_weg_hang();
	if(  hang != slope_t::flat  ) {
		set_images( image_slope, hang, snow );
		return true;
	}

	if(  is_diagonal()  ) {
		if( desc->get_diagonal_image_id(ribi, snow) != IMG_EMPTY  ||
			desc->get_diagonal_image_id(ribi, snow, true) != IMG_EMPTY)
		{
			set_images(image_diagonal, ribi, snow);
		}
		else
		{
			set_images(image_flat, ribi, snow);
		}
	}
	else if(  ribi_t::is_threeway( ribi )  &&  desc->has_switch_image()  ) {
		// there might be two states of the switch; remember it when changing seasons
		if(  image == desc->get_image_nr_switch( ribi, old_snow, false )  ) {
			set_images( image_switch, ribi, snow, false );
		}
		else if(  image == desc->get_image_nr_switch( ribi, old_snow, true )  ) {
			set_images( image_switch, ribi, snow, true );
		}
		else {
			set_images( image_flat, ribi, snow );
		}
	}
	else {
		set_images( image_flat, ribi, snow );
	}

	return true;
}


#ifdef MULTI_THREAD
void weg_t::lock_mutex()
{
	pthread_mutex_lock( &weg_calc_image_mutex );
}


void weg_t::unlock_mutex()
{
	pthread_mutex_unlock( &weg_calc_image_mutex );
}
#endif


void weg_t::calc_image()
{
#ifdef MULTI_THREAD
	pthread_mutex_lock( &weg_calc_image_mutex );
#endif

#ifdef DEBUG_PRIVATE_CAR_ROUTES
	if (private_car_routes[private_car_routes_currently_reading_element].empty())
	{
		set_image(IMG_EMPTY);
		set_after_image(IMG_EMPTY);
#ifdef MULTI_THREAD
		pthread_mutex_unlock(&weg_calc_image_mutex);
#endif
		return;
	}
#endif

	grund_t *from = welt->lookup(get_pos());
	grund_t *to;
	image_id old_image = image;
	bool bridge_has_own_way_graphics = false;
	if(  from==NULL  ||  desc==NULL  ) {
		// no ground, in tunnel
		set_image(IMG_EMPTY);
		set_after_image(IMG_EMPTY);
		if(  from==NULL  ) {
			dbg->error( "weg_t::calc_image()", "Own way at %s not found!", get_pos().get_str() );
		}
#ifdef MULTI_THREAD
		pthread_mutex_unlock( &weg_calc_image_mutex );
#endif
		return; // otherwise crashing during enlargement
	}
	else if(  from->ist_tunnel() &&  from->ist_karten_boden()  &&  corner_se(from->get_grund_hang()) > 0
		&&  (grund_t::underground_mode==grund_t::ugm_none || (grund_t::underground_mode==grund_t::ugm_level && from->get_hoehe()<grund_t::underground_level))  ) {
		// in tunnel mouth, no underground mode
		// TODO: Consider special treatment of tunnel portal images here.
		set_image(IMG_EMPTY);
		set_after_image(IMG_EMPTY);
	}

	else {
		// use snow image if above snowline and above ground
		bool snow = (from->ist_karten_boden() || !from->ist_tunnel()) && (get_pos().z + from->get_weg_yoff() / TILE_HEIGHT_STEP >= welt->get_snowline() || welt->get_climate(get_pos().get_2d()) == arctic_climate);
		flags &= ~IS_SNOW;
		if(  snow  ) {
			flags |= IS_SNOW;
		}
		if(  from->ist_bruecke() && from->obj_bei(0)==this  ){
			//This checks whether we should show the way graphics on the bridge
			//if the bridge has own way graphics, we don't show the way graphics on the bridge
			const bruecke_t *bridge = from ? from->find<bruecke_t>() : NULL;
			if(  bridge  ){
				if(  bridge->get_desc()->get_has_own_way_graphics()  ){
					bridge_has_own_way_graphics=true;
				}
			}
		}

		slope_t::type hang = from->get_weg_hang();
		if(hang != slope_t::flat) {
			// on slope
			if(bridge_has_own_way_graphics){
				set_image(IMG_EMPTY);
				set_after_image(IMG_EMPTY);
			}else{
				set_images(image_slope, hang, snow);
			}
		}

		else {
			static int recursion = 0; /* Communicate among different instances of this method */

			// flat way
			if( bridge_has_own_way_graphics){
				set_image(IMG_EMPTY);
				set_after_image(IMG_EMPTY);
			}
			else {
				set_images(image_flat, ribi, snow);
			}

			// recalc image of neighbors also when this changed to non-diagonal
			if(recursion == 0) {
				recursion++;
				for(int r = 0; r < 4; r++) {
					if(  from->get_neighbour(to, get_waytype(), ribi_t::nesw[r])  ) {
						// can fail on water tiles
						if(  weg_t *w=to->get_weg(get_waytype())  )  {
							// and will only change the outcome, if it has a diagonal image ...
							if(  w->get_desc()->has_diagonal_image()  ) {
								w->calc_image();
							}
						}
					}
				}
				recursion--;
			}

			// try diagonal image
			if(  desc->has_diagonal_image()  ) {
				check_diagonal();

				// now apply diagonal image
				if(is_diagonal()) {
					if( desc->get_diagonal_image_id(ribi, snow) != IMG_EMPTY  ||
					    desc->get_diagonal_image_id(ribi, snow, true) != IMG_EMPTY) {
						set_images(image_diagonal, ribi, snow);
					}
				}
			}
		}
	}
	if(  image!=old_image  ) {
		sint8 yoff = from ? from->get_weg_yoff() : 0;
		mark_image_dirty(old_image, yoff);
		mark_image_dirty(image, from->get_weg_yoff());
	}
#ifdef MULTI_THREAD
	pthread_mutex_unlock( &weg_calc_image_mutex );
#endif
}


// checks, if this way qualifies as diagonal
void weg_t::check_diagonal()
{
	const uint8 old_diag = flags & IS_DIAGONAL;
	bool diagonal = false;
	flags &= ~IS_DIAGONAL;

	const ribi_t::ribi ribi = get_ribi_unmasked();
	if(  !ribi_t::is_bend(ribi)  ) {
		// This is not a curve, it can't be a diagonal
		if (wtyp == road_wt && old_diag != 0) {
			notify_road_way_changed();
		}
		return;
	}

	grund_t *from = welt->lookup(get_pos());
	grund_t *to;

	if(from->get_typ()==grund_t::pierdeck){
		flags |= IS_DIAGONAL;
		if (wtyp == road_wt && old_diag == 0) {
			notify_road_way_changed();
		}
		return;
	}

	ribi_t::ribi r1 = ribi_t::none;
	ribi_t::ribi r2 = ribi_t::none;

	// get the ribis of the ways that connect to us
	// r1 will be 45 degree clockwise ribi (eg northeast->east), r2 will be anticlockwise ribi (eg northeast->north)
	if(  from->get_neighbour(to, get_waytype(), ribi_t::rotate45(ribi))  ) {
		r1 = to->get_weg_ribi_unmasked(get_waytype());
	}

	if(  from->get_neighbour(to, get_waytype(), ribi_t::rotate45l(ribi))  ) {
		r2 = to->get_weg_ribi_unmasked(get_waytype());
	}

	// diagonal if r1 or r2 are our reverse and neither one is 90 degree rotation of us
	diagonal = (r1 == ribi_t::backward(ribi) || r2 == ribi_t::backward(ribi)) && r1 != ribi_t::rotate90l(ribi) && r2 != ribi_t::rotate90(ribi);

	if(  diagonal  ) {
		flags |= IS_DIAGONAL;
	}
	if (wtyp == road_wt && (flags & IS_DIAGONAL) != old_diag) {
		notify_road_way_changed();
	}
}


/**
 * new month
 */
void weg_t::new_month()
{
	for (int type=0; type<MAX_WAY_STATISTICS; type++) {
		for (int month=MAX_WAY_STAT_MONTHS-1; month>0; month--) {
			statistics[month][type] = statistics[month-1][type];
		}
		statistics[0][type] = 0;
	}

	for (int type=0; type<MAX_WAY_TRAVEL_TIMES; type++) {
		for (int month=MAX_WAY_STAT_MONTHS-1; month>0; month--) {
			travel_times[month][type] = travel_times[month-1][type];
		}
		travel_times[0][type] = 0;
	}
	wear_way(desc->get_monthly_base_wear());
}


// correct speed and maintenance
void weg_t::finish_rd()
{
	book_maintenance(get_owner(), desc, +1);
}


// returns NULL, if removal is allowed
// players can remove public owned ways (Depracated)
const char *weg_t::is_deletable(const player_t *player)
{
	if(  get_owner_nr()==PUBLIC_PLAYER_NR  ) {
		return NULL;
	}
	return obj_t::is_deletable(player);
}

bool weg_t::is_low_clearence(const player_t *player, bool permissive){
	if(this->is_deletable(player)){
		return false;
	}
	if(this->is_public_right_of_way()){
		return false;
	}
	if(!this->desc->is_low_clearence(permissive)){
		return false;
	}
	if(grund_t *gr = welt->lookup(this->get_pos())){
		for(int i = 0; i < gr->get_top(); i++){
			obj_t *ob=gr->obj_bei(i);
			if(ob->get_typ()==obj_t::wayobj){
				wayobj_t* wo = (wayobj_t*)ob;
				if(wo->get_desc()->get_is_tall()){
					return false;
				}
			}else if(ob->get_typ()==obj_t::tunnel){
				tunnel_t* tu = (tunnel_t*)ob;
				if(!tu->get_desc()->get_is_half_height()){
					return false;
				}
			}
		}
	}
	return true;
}

/**
 *  Check whether the city should adopt the road.
 *  (Adopting the road sets a speed limit and builds a sidewalk.)
 */
bool weg_t::should_city_adopt_this(const player_t* player)
{
	if(!welt->get_settings().get_towns_adopt_player_roads())
	{
		return false;
	}
	if(get_waytype() != road_wt)
	{
		// Cities only adopt roads
		return false;
	}
	if(get_desc()->get_styp() == type_elevated)
	{
		// It would be too profitable for players if cities adopted elevated roads
		return false;
	}
	const grund_t* gr = welt->lookup_kartenboden(get_pos().get_2d());
	if(gr && get_pos().z < gr->get_hoehe())
	{
		// It would be too profitable for players if cities adopted tunnels
		return false;
	}
	if(player && player->is_public_service())
	{
		// Do not adopt public service roads, so that players can't mess with them
		return false;
	}
	const koord & pos = this->get_pos().get_2d();
	if(!welt->get_city(pos))
	{
		// Don't adopt roads outside the city limits.
		// Note, this also returns false on invalid coordinates
		return false;
	}

	bool has_neighbouring_building = false;
	for(uint8 i = 0; i < 8; i ++)
	{
		// Look for neighbouring buildings at ground level
		const grund_t* const gr = welt->lookup_kartenboden(pos + koord::neighbours[i]);
		if(!gr)
		{
			continue;
		}
		const gebaeude_t* const neighbouring_building = gr->find<gebaeude_t>();
		if(!neighbouring_building)
		{
			continue;
		}
		const building_desc_t* const desc = neighbouring_building->get_tile()->get_desc();
		// Most buildings count, including station extension buildings.
		// But some do *not*, namely platforms and depots.
		switch(desc->get_type())
		{
			case building_desc_t::city_res:
			case building_desc_t::city_com:
			case building_desc_t::city_ind:
				has_neighbouring_building = true;
				break;
			default:
				; // keep looking
		}
		switch(desc->get_type())
		{
			case building_desc_t::attraction_city:
			case building_desc_t::attraction_land:
			case building_desc_t::monument: // monument
			case building_desc_t::factory: // factory
			case building_desc_t::townhall: // town hall
			case building_desc_t::generic_extension:
			case building_desc_t::headquarters: // HQ
			case building_desc_t::dock: // dock
			case building_desc_t::flat_dock:
				has_neighbouring_building = (bool)welt->get_city(pos);
				break;
			case building_desc_t::depot:
			case building_desc_t::signalbox:
			case building_desc_t::generic_stop:
			default:
				; // continue checking
		}
	}
	// If we found a neighbouring building, we will adopt the road.
	return has_neighbouring_building;
}

uint32 weg_t::get_condition_percent() const
{
	if(desc->get_wear_capacity() == 0)
	{
		// Necessary to avoid divisions by zero on mothballed ways
		return 0;
	}
	// Necessary to avoid overflow. Speed not important as this is for the UI.
	// Running calculations should use fractions (e.g., "if(remaining_wear_capacity < desc->get_wear_capacity() / 6)").
	const sint64 remaining_wear_capacity_percent = (sint64)remaining_wear_capacity  * 100ll;
	const sint64 intermediate_result = remaining_wear_capacity_percent / (sint64)desc->get_wear_capacity();
	return (uint32)intermediate_result;
}

void weg_t::wear_way(uint32 wear)
{
	if(!wear || remaining_wear_capacity == UINT32_MAX_VALUE)
	{
		// If ways are defined with UINT32_MAX_VALUE,
		// this feature is intended to be disabled.
		return;
	}
	if(remaining_wear_capacity > wear)
	{
		const uint32 degridation_fraction = welt->get_settings().get_way_degradation_fraction();
		remaining_wear_capacity -= wear;
		if(remaining_wear_capacity < desc->get_wear_capacity() / degridation_fraction)
		{
			if(!renew())
			{
				degrade();
			}
		}
	}
	else if(!is_degraded())
	{
		remaining_wear_capacity = 0;
		if(!renew())
		{
			degrade();
		}
	}
}

bool weg_t::renew()
{
	if(!replacement_way)
	{
		return false;
	}

	player_t* const owner = get_owner();

	bool success = false;

	// The way to be installed may differ from the stored replacement way (a
	// public city road, or a replacement no longer current in the timeline),
	// so resolve it before computing the price: the price charged, and the
	// price checked against the owner's balance, must be that of the way
	// actually installed.
	const way_desc_t* new_way = replacement_way;
	const uint16 time = welt->get_timeline_year_month();
	const bool public_city_road = get_waytype() == road_wt && (owner == NULL || owner->is_public_service()) && welt->get_city(get_pos().get_2d());
	const way_desc_t* latest_city_road = welt->get_settings().get_city_road_type(time);
	const bool is_current = !time || (new_way->get_intro_year_month() <= time && time < new_way->get_retire_year_month());
	if (public_city_road && desc != latest_city_road)
	{
		new_way = latest_city_road;
	}
	else if(!is_current)
	{
		way_constraints_of_vehicle_t constraints;
		constraints.set_permissive(desc->get_way_constraints().get_permissive());
		constraints.set_prohibitive(desc->get_way_constraints().get_prohibitive());
		new_way = way_builder_t::weg_search(new_way->get_waytype(), new_way->get_topspeed(), (sint32)new_way->get_axle_load(), time, (systemtype_t)new_way->get_styp(), new_way->get_wear_capacity(), constraints);
	}

	if(!new_way)
	{
		// If the way search cannot find a replacement way, use the current way as a fallback.
		new_way = desc;
	}

	const sint64 price = desc->get_upgrade_group() == new_way->get_upgrade_group() ? new_way->get_way_only_cost() : new_way->get_value();
	if(welt->get_city(get_pos().get_2d()) || (owner && (owner->can_afford(price) || owner->is_public_service())))
	{
		// Unowned ways in cities are assumed to be owned by the city and will be renewed by it.
		replacement_way = new_way;
		sint64 renewal_cost;
		const sint64 improvement_cost = way_builder_t::split_way_replacement_cost(desc, new_way, price, renewal_cost);
		set_desc(new_way);
		// set_desc() changes the descriptor but not the cached image.
		calc_image();
		success = true;
		if(owner)
		{
			if(renewal_cost > 0)
			{
				owner->book_way_renewal(renewal_cost, new_way->get_waytype());
			}
			if(improvement_cost > 0)
			{
				player_t::book_construction_costs(owner, -improvement_cost, get_pos().get_2d(), new_way->get_finance_waytype());
			}
		}
	}

	else if(owner && owner == welt->get_active_player() && !owner->get_has_been_warned_about_no_money_for_renewals())
	{
		welt->get_message()->add_message(translator::translate("Not enough money to carry out essential way renewal work.\n"), get_pos().get_2d(), message_t::warnings, owner->get_player_nr());
		owner->set_has_been_warned_about_no_money_for_renewals(true); // Only warn once a month.
	}
	else if (public_right_of_way && wtyp == road_wt)
	{
		// Roads that are public rights of way should be renewed with the latest type.
		const grund_t* gr = welt->lookup(get_pos());
		const way_desc_t* way_desc = gr ? gr->get_default_road(this) : NULL;
		bool default_way_is_better_than_current_way = false;
		if(way_desc)
		{
			// Cost is deliberately not considered: public rights of way are
			// upgraded to the default type even when it costs more, provided
			// the default road is at least as fast and has at least the same
			// axle-load limit.
			default_way_is_better_than_current_way  = way_desc->get_topspeed() >= desc->get_topspeed();
			default_way_is_better_than_current_way &= way_desc->get_max_axle_load() >= desc->get_max_axle_load();
		}
		set_desc(way_desc && (!owner || default_way_is_better_than_current_way) ? way_desc : desc);
		// set_desc() changes the descriptor but not the cached image.
		calc_image();
		success = true;
	}

	return success;
}

void weg_t::degrade()
{
#ifdef MULTI_THREAD
	welt->await_private_car_threads();
#endif
	if(public_right_of_way)
	{
		// Do not degrade public rights of way, as these should remain passable.
		// Instead, take them out of private ownership and renew them with the default way.
		const bool initially_unowned = get_owner() == NULL;
		change_owner(NULL);
		if(wtyp == road_wt)
		{
			if (!initially_unowned && welt->get_timeline_year_month())
			{
				const grund_t* gr = welt->lookup(get_pos());
				const way_desc_t* way_desc = gr ? gr->get_default_road(this) : NULL;
				set_desc(way_desc ? way_desc : desc);
				// set_desc() changes the descriptor but not the cached image.
				calc_image();
			}
			else
			{
				// If the timeline is not enabled, renew with the same type, or else the default is just the first way that happens to be in the array and might be something silly like a bridleway
				set_desc(desc);
			}
		}
		else
		{
			set_desc(desc);
		}
	}
	else
	{
		if(remaining_wear_capacity)
		{
			// There is some wear left, but this way is in a degraded state. Reduce the speed limit.
			if(!degraded)
			{
				// Only do this once, or else this will carry on reducing for ever.
				max_speed /= 2;
				degraded = true;
				if (wtyp == road_wt) {
					notify_road_way_changed();
				}
			}
		}
		else
		{
			// Totally worn out: impassable.
			max_speed = 0;
			degraded = true;
			if (wtyp == road_wt) {
				notify_road_way_changed();
			}
			const way_desc_t* mothballed_type = way_builder_t::way_search_mothballed(get_waytype(), (systemtype_t)desc->get_styp());
			if(mothballed_type)
			{
				set_desc(mothballed_type);
				calc_image();
			}
		}
	}

}

signal_t *weg_t::get_signal(ribi_t::ribi direction_of_travel) const
{
	signal_t* sig = welt->lookup(get_pos())->find<signal_t>();
	if (sig && sig->get_desc()->get_working_method() == one_train_staff)
	{
		// This allows a single one train staff cabinet to work for trains passing in both directions.
		return sig;
	}
	ribi_t::ribi way_direction = (ribi_t::ribi)ribi_maske;
	if((direction_of_travel & way_direction) == 0)
	{
		return sig;
	}
	else return NULL;
}

vector_tpl<weg_t::private_car_route_map::list_t> weg_t::private_car_route_map::route_maps[2];

// Merge bookkeeping for duplicate-list merging (merge_duplicate_destination_lists).
// Slots whose contents changed since the last merge, in worker completion order
// (appended under route_map_mtx during backtraces); sorted by tile before use so
// that the merge result is identical on every network peer.
struct dirty_route_slot_t {
	weg_t* way;
	uint8 slot;
};
static vector_tpl<dirty_route_slot_t> dirty_route_slots;
// Indices of cleared lists available for reuse (lists are never removed from
// route_maps between refreshes, so slot indices stay valid).
static vector_tpl<uint32> free_route_map_lists[2];
// Content hash -> indices of stored lists with that hash, per element. Entries
// are only ever added; a registered list that is shared can never change
// (copy-on-write), and a registered list that is not shared is re-registered if
// its slot is written again, so stale entries only ever fail the equality check.
static std::unordered_map<uint64, vector_tpl<uint32> > route_map_content_index[2];

void weg_t::private_car_route_map::clear(){
	if(link_mode==link_mode_master){
		route_maps[route_map_elem][idx].destinations.clear();
	}else{
		link_mode=link_mode_NULL;
	}
}

void weg_t::private_car_route_map::pre_reset(){
	if(link_mode==link_mode_master){
		route_maps[route_map_elem][idx].destinations.clear();
	}
	link_mode=link_mode_NULL;
}

bool weg_t::private_car_route_map::contains(koord elem) const{
	if(link_mode==link_mode_NULL){
		return false;
	}
	if(link_mode==link_mode_single){
		bool result= single_koord==elem;
		return result;
	}
	if (route_maps[route_map_elem].get_count() <= idx)
	{
		return false;
	}
	bool result=route_maps[route_map_elem][idx].destinations.contains(elem);
	return result;
}

uint32 weg_t::private_car_route_map::new_list_index(uint8 elem)
{
	if (!free_route_map_lists[elem].empty())
	{
		const uint32 idx = free_route_map_lists[elem].pop_back();
		route_maps[elem][idx].shared = false;
		return idx;
	}
	route_maps[elem].append(list_t());
	return route_maps[elem].get_count() - 1;
}

bool weg_t::private_car_route_map::insert_unique(koord elem){
	if(link_mode==link_mode_NULL){
		single_koord=elem;
		link_mode=link_mode_single;
		return true;
	}
	if(link_mode==link_mode_single){
		if(single_koord==elem){
			return false;
		}
		const uint32 new_idx=new_list_index(route_map_elem);
		route_maps[route_map_elem][new_idx].destinations.insert_unique(single_koord);
		route_maps[route_map_elem][new_idx].destinations.insert_unique(elem);
		idx=new_idx;
		link_mode=link_mode_master;
		return true;
	}
	if(link_mode==link_mode_master && !route_maps[route_map_elem][idx].shared){
		// Sole owner of this list: write in place.
		return route_maps[route_map_elem][idx].destinations.insert_unique(elem);
	}
	// This slot references a list that is (or may be) shared with other slots:
	// copy it before writing (copy-on-write). Writing a shared list in place would
	// change other slots' contents and make the result depend on the order in which
	// concurrent workers' writes interleave, breaking network determinism.
	if (route_maps[route_map_elem].get_count() <= idx)
	{
		// Stale reference (defensive; contains()/get_count() guard the same way).
		return false;
	}
	const uint32 new_idx=new_list_index(route_map_elem);
	route_maps[route_map_elem][new_idx].destinations = route_maps[route_map_elem][idx].destinations;
	route_maps[route_map_elem][new_idx].destinations.insert_unique(elem);
	idx=new_idx;
	link_mode=link_mode_master;
	return true;
}

koord& weg_t::private_car_route_map::get_by_index(uint32_t i){
	if(link_mode==link_mode_single){
		koord& result=single_koord;
		return result;
	}
	koord& result = route_maps[route_map_elem][idx].destinations[i];
	return result;
}

const koord& weg_t::private_car_route_map::get_by_index(uint32_t i) const {
	if(link_mode==link_mode_single){
		const koord& result=single_koord;
		return result;
	}
	const koord& result = route_maps[route_map_elem][idx].destinations[i];
	return result;
}
koord& weg_t::private_car_route_map::operator[](uint32 i){
	return get_by_index(i);
}

const koord& weg_t::private_car_route_map::operator[](uint32 i) const {
	return get_by_index(i);
}

uint32 weg_t::private_car_route_map::get_count() const {
	if(link_mode==link_mode_NULL){
		return 0;
	}
	if(link_mode==link_mode_single){
		return 1;
	}
	if (route_maps[route_map_elem].get_count() <= idx)
	{
		return false;
	}
	const uint32 result = route_maps[route_map_elem][idx].destinations.get_count();
	return result;
}

bool weg_t::private_car_route_map::is_empty() const {
	if(link_mode==link_mode_NULL){
		return true;
	}
	if(link_mode==link_mode_single){
		return false;
	}
	if (route_maps[route_map_elem].get_count() <= idx)
	{
		return false;
	}
	const bool result = route_maps[route_map_elem][idx].destinations.is_empty();
	return result;
}

bool weg_t::private_car_route_map::remove(koord elem){

	if(link_mode==link_mode_NULL){
		return false;
	}
	if(link_mode==link_mode_single){
		if(single_koord==elem){
			link_mode=link_mode_NULL;
			return true;
		}
		return false;
	}
	if (route_maps[route_map_elem].get_count() <= idx)
	{
		return false;
	}
	bool result = route_maps[route_map_elem][idx].destinations.remove(elem);
	return result;
}

void weg_t::private_car_route_map::resize(uint32 new_size){
	if((link_mode==link_mode_single || link_mode==link_mode_NULL) && new_size<=1){
		return;
	}
	if(link_mode!=link_mode_master){
		// Used only by the loading of very old savegames, single-threaded: a fresh
		// private list is wanted here, not copy-on-write bookkeeping.
		list_t to_append;
		if(link_mode!=link_mode_single && link_mode!=link_mode_NULL){
			to_append.destinations = route_maps[route_map_elem][idx].destinations;
		}
		route_maps[route_map_elem].append(to_append);
		idx=route_maps[route_map_elem].get_count()-1;
		if(link_mode==link_mode_single){
			route_maps[route_map_elem][idx].destinations.insert_unique(single_koord);
		}
		link_mode=link_mode_master;
	}
	route_maps[route_map_elem][idx].destinations.resize(new_size);
}

void weg_t::private_car_route_map::reset(uint8 map_elem){
	route_maps[map_elem].clear();
	route_maps[map_elem].resize(0);
	// The merge bookkeeping for the element being reset must not survive it: the
	// list indices it references are about to mean something else.
	dirty_route_slots.clear();
	free_route_map_lists[map_elem].clear();
	route_map_content_index[map_elem].clear();
}

void weg_t::private_car_route_map::merge_duplicate_destination_lists(bool force)
{
	// The merge interval: the per-step recording budget (max_route_tiles_to_process_
	// in_a_step) bounds how much new unshared data can accumulate between merges to
	// a small amount, so merging only every few steps loses almost no memory benefit
	// while dividing both the merge cost and the discarded copy-on-write churn by
	// the interval. The call cadence is identical on every network peer (it follows
	// the step sequence), so merge timing is deterministic.
	static const uint32 merge_interval_calls = 32;
	static uint32 calls_since_merge = 0;
	calls_since_merge++;
	if (!force && (calls_since_merge < merge_interval_calls || dirty_route_slots.empty()))
	{
		return;
	}
	calls_since_merge = 0;
	const uint8 elem = weg_t::get_private_car_routes_currently_writing_element();

	route_map_lock();

	// Sort by tile position, then slot index, so that the merge result (which slot
	// becomes the canonical owner of a shared list) is identical on every network
	// peer regardless of the order in which the workers completed their writes.
	std::sort(dirty_route_slots.begin(), dirty_route_slots.end(), [](const dirty_route_slot_t& a, const dirty_route_slot_t& b) {
		const koord3d pa = a.way->get_pos();
		const koord3d pb = b.way->get_pos();
		if (pa.x != pb.x) return pa.x < pb.x;
		if (pa.y != pb.y) return pa.y < pb.y;
		if (pa.z != pb.z) return pa.z < pb.z;
		return a.slot < b.slot;
	});

	weg_t* last_way = NULL;
	uint8 last_slot = 255;
	for (uint32 i = 0; i < dirty_route_slots.get_count(); i++)
	{
		weg_t* const w = dirty_route_slots[i].way;
		const uint8 slot = dirty_route_slots[i].slot;
		if (w == last_way && slot == last_slot)
		{
			continue; // Duplicate dirty entry (many destinations recorded per tile).
		}
		last_way = w;
		last_slot = slot;

		private_car_route_map& m = w->private_car_routes[elem][slot];
		const uint32 n = m.get_count();
		if (n < 2)
		{
			continue; // Empty, or a single destination held inline: nothing to share.
		}

		// FNV-1a over the sorted destination sequence.
		uint64 hash = 14695981039346656037ull;
		for (uint32 k = 0; k < n; k++)
		{
			const koord kk = m.get_by_index(k);
			hash = (hash ^ (uint32)(uint16)kk.x) * 1099511628211ull;
			hash = (hash ^ (uint32)(uint16)kk.y) * 1099511628211ull;
		}

		vector_tpl<uint32>& candidates = route_map_content_index[elem][hash];
		bool merged = false;
		FOR(vector_tpl<uint32>, const candidate, candidates)
		{
			if (candidate >= route_maps[elem].get_count())
			{
				continue;
			}
			const ordered_vector_tpl<koord,uint32>& cl = route_maps[elem][candidate].destinations;
			if (cl.get_count() != n)
			{
				continue;
			}
			uint32 k = 0;
			for (; k < n; k++)
			{
				if (cl.get_by_index(k) != m.get_by_index(k))
				{
					break;
				}
			}
			if (k != n)
			{
				continue; // Hash collision only.
			}
			// Identical contents found.
			if (m.link_mode == link_mode_master && m.idx == candidate)
			{
				merged = true; // This slot already is the registered copy.
				break;
			}
			// Re-point this slot at the registered copy. The link_mode value is the
			// slot's own index; only its being neither NULL, single nor master
			// matters for reads and for savegames.
			const bool was_sole_owner = (m.link_mode == link_mode_master) && !route_maps[elem][m.idx].shared;
			const uint32 old_idx = m.idx;
			m.idx = candidate;
			m.link_mode = slot;
			route_maps[elem][candidate].shared = true;
			if (was_sole_owner)
			{
				// The old list is provably unreferenced by any other slot (it was
				// private, and no new sharing is created between merges), so it is
				// safe to clear and recycle it here.
				route_maps[elem][old_idx].destinations.clear();
				free_route_map_lists[elem].append(old_idx);
			}
			// Otherwise the old list may still be referenced by other slots: leave
			// it in place (reclaimed at the next refresh).
			merged = true;
			break;
		}

		if (!merged && m.link_mode != link_mode_single)
		{
			// First time this content has been seen: register this slot's list as
			// the candidate copy for later slots. A master stays privately owned
			// (flag unchanged) until a later slot actually shares it; a linked slot
			// references an already-shared list, which is frozen by copy-on-write.
			bool already_registered = false;
			FOR(vector_tpl<uint32>, const candidate, candidates)
			{
				if (candidate == m.idx)
				{
					already_registered = true;
					break;
				}
			}
			if (!already_registered)
			{
				candidates.append(m.idx);
			}
		}
	}

	dirty_route_slots.clear();
	route_map_unlock();
}

void weg_t::private_car_route_map::clear_transient_state()
{
	// Called from karte_t::destroy() after the private car threads have been
	// stopped. dirty_route_slots holds way pointers that dangle once the world's
	// ways are deleted; the rest is list storage tied to the old world's slots.
	dirty_route_slots.clear();
	for (uint8 elem = 0; elem < 2; elem++)
	{
		// Release the storage (copy-and-swap assignment), do not merely clear():
		// vector_tpl::clear() retains the old data, and store_at() during loading
		// overwrites only the positions of lists that have masters in the file,
		// so a linked slot referencing a list that the file lacks (an orphaned
		// list; see promote_orphaned_linked_slots) would read back the STALE
		// contents from the previous world instead of an empty list — which masked
		// the orphaned-list serialisation loss on server reloads (2026-09-19).
		route_maps[elem] = vector_tpl<list_t>();
		free_route_map_lists[elem].clear();
		route_map_content_index[elem].clear();
	}
}

uint32 weg_t::private_car_route_map::promote_orphaned_linked_slots()
{
	route_map_lock();
	uint32 promotions = 0;
	for (uint8 elem = 0; elem < 2; elem++)
	{
		const uint32 list_count = route_maps[elem].get_count();
		if (list_count == 0)
		{
			continue;
		}
		// has_master[l] == true iff some master slot references list l. Copy-on-
		// write of a shared master moves the master slot to a fresh list, leaving
		// the old list referenced by linked slots only (orphaned); the save format
		// stores list contents only for master slots, so orphaned lists would be
		// lost on saving. Promote one referencing linked slot to master for each
		// orphaned list. This changes only the internal representation, not the
		// recorded routes (identical contents), and is network-safe: only the
		// saving peer runs this, and the file it produces loads identically
		// everywhere.
		vector_tpl<char> has_master(list_count);
		for (uint32 i = 0; i < list_count; i++)
		{
			has_master.append(0);
		}
		FOR(vector_tpl<weg_t*>, const w, alle_wege)
		{
			if (w->get_waytype() != road_wt)
			{
				continue;
			}
			for (uint8 d = 0; d < 5; d++)
			{
				const private_car_route_map& m = w->private_car_routes[elem][d];
				if (m.link_mode == link_mode_master && m.idx < list_count)
				{
					has_master[m.idx] = 1;
				}
			}
		}
		FOR(vector_tpl<weg_t*>, const w, alle_wege)
		{
			if (w->get_waytype() != road_wt)
			{
				continue;
			}
			for (uint8 d = 0; d < 5; d++)
			{
				private_car_route_map& m = w->private_car_routes[elem][d];
				// Linked slots (link_mode 0..4) referencing an orphaned list.
				if (m.link_mode < link_mode_master && m.idx < list_count && !has_master[m.idx])
				{
					m.link_mode = link_mode_master;
					has_master[m.idx] = 1;
					promotions++;
				}
			}
		}
	}
	route_map_unlock();
	return promotions;
}

void weg_t::private_car_route_map::flag_shared_lists_loaded()
{
	const uint8 elem = weg_t::get_private_car_routes_currently_writing_element();
	uint32 dangling_links = 0;
	FOR(vector_tpl<weg_t*>, const w, alle_wege)
	{
		if (w->get_waytype() != road_wt)
		{
			continue;
		}
		for (uint8 d = 0; d < 5; d++)
		{
			const private_car_route_map& m = w->private_car_routes[elem][d];
			if (m.link_mode != link_mode_NULL && m.link_mode != link_mode_single && m.link_mode != link_mode_master)
			{
				if (route_maps[elem].get_count() > m.idx)
				{
					// A slot linked to another slot's list was loaded: the target
					// list is shared and must be copy-on-written from now on.
					route_maps[elem][m.idx].shared = true;
				}
				else
				{
					// The file references a list that it does not contain: this
					// save was written by a build with the orphaned-list bug
					// (see promote_orphaned_linked_slots). The routes are lost;
					// they will be re-recorded over the coming refresh cycles.
					dangling_links++;
				}
			}
		}
	}
	if (dangling_links > 0)
	{
		dbg->warning("weg_t::private_car_route_map::flag_shared_lists_loaded", "%u linked private car route slots reference lists missing from this savegame (written by a build with the orphaned-list bug); the affected routes will be re-recorded automatically", dangling_links);
	}
}


void weg_t::private_car_backtrace_begin(){
	private_car_route_map::route_map_lock();
}

void weg_t::private_car_backtrace_end(){
	private_car_route_map::route_map_unlock();
}

void weg_t::private_car_backtrace_add(koord destination, koord3d next_tile){
	uint8 writing_elem=get_private_car_routes_currently_writing_element();
	auto map = private_car_routes[writing_elem];
	const uint8 map_idx = get_map_idx(next_tile);

	if(!map[map_idx].contains(destination)) {
		if (map[map_idx].insert_unique(destination)) {
			dirty_route_slot_t entry = { this, map_idx };
			dirty_route_slots.append(entry);
		}
	}
}

void weg_t::add_private_car_route(koord destination, koord3d next_tile)
{

	uint8 writing_elem=get_private_car_routes_currently_writing_element();
	private_car_route_map::route_map_lock();
	auto map = private_car_routes[writing_elem];
	const uint8 map_idx = get_map_idx(next_tile);

	if(!map[map_idx].contains(destination)) {
		for(uint8 i=0;i<5;i++) {
			if(i != map_idx && map[i].remove(destination)) {
				break;
			}
		}
		map[map_idx].insert_unique(destination);
	}

	private_car_route_map::route_map_unlock();

#ifdef DEBUG_PRIVATE_CAR_ROUTES
	calc_image();
#endif
}

uint8 weg_t::get_map_idx(const koord3d &next_tile) const {
	const ribi_t::ribi dir = ribi_type(get_pos(), next_tile);
	if(next_tile != koord3d::invalid) {
		for (uint8 j = 0; j < 4; j++) {
			if (dir == ribi_t::nesw[j]) {
				return j;
			}
		}
	}
	return (uint8) 4;
}

//never called
void weg_t::delete_all_routes_from_here(bool reading_set)
{
	const uint32 routes_index = reading_set ? private_car_routes_currently_reading_element : get_private_car_routes_currently_writing_element();

	vector_tpl<koord> destinations_to_delete;

	for(uint8 i=0;i<5;i++) {
		auto &map = private_car_routes[routes_index][i];
		if (!map.is_empty()) {
			for(uint32 j=0; j<map.get_count();j++) {
				destinations_to_delete.append(map[j]);
			}
		}
	}
		FOR(vector_tpl<koord>, dest, destinations_to_delete)
		{
			// This must be done in a two stage process to avoid memory corruption as the delete_route_to function will affect the very hashtable being iterated.
			delete_route_to(dest, reading_set);
		}
#ifdef DEBUG_PRIVATE_CAR_ROUTES
	calc_image();
#endif
}

//never called
void weg_t::delete_route_to(koord destination, bool reading_set)
{
	koord3d next_tile = get_pos();
	koord3d this_tile = next_tile;
	while (next_tile != koord3d::invalid && next_tile != koord3d(0, 0, 0))
	{
		const grund_t* gr = welt->lookup(next_tile);

		next_tile = koord3d::invalid;
		if (gr)
		{
			weg_t* const w = gr->get_weg(road_wt);
			if (w)
			{

				next_tile = w->get_next_on_private_car_route_to(destination, reading_set);

				w->remove_private_car_route(destination, reading_set);
			}
		}
		if (this_tile == next_tile)
		{
			break;
		}
		this_tile = next_tile;
	}
}

//never called
void weg_t::remove_private_car_route(koord destination, bool reading_set)
{
	const uint32 routes_index = reading_set ? private_car_routes_currently_reading_element : get_private_car_routes_currently_writing_element();
	private_car_route_map::route_map_lock();
	for(uint8 i=0;i<5;i++) {
		if(private_car_routes[routes_index][i].remove(destination)) {
			break;
		}
	}
	private_car_route_map::route_map_unlock();
}

void weg_t::add_travel_time_update(weg_t* w, uint32 actual, uint32 ideal)
{
	pending_road_travel_time_updates.append(std::make_tuple(w, actual, ideal));
}

void weg_t::apply_travel_time_updates()
{
#ifdef MULTI_THREAD
	welt->await_private_car_threads();
#endif
	while(!pending_road_travel_time_updates.empty() ) {
		weg_t* str;
		uint32 actual;
		uint32 ideal;
		std::tie(str, actual, ideal) = pending_road_travel_time_updates.remove_first();
		if(str) {
			str->update_travel_times(actual,ideal);
		}
	}
}

void weg_t::clear_travel_time_updates() {
	pending_road_travel_time_updates.clear();
}

koord3d weg_t::get_next_on_private_car_route_to(koord dest, bool reading_set, uint8 startdir) const {
	auto map = private_car_routes[reading_set ? private_car_routes_currently_reading_element : get_private_car_routes_currently_writing_element()];
	if(map[4].contains(dest)){
		return koord3d::invalid;
	}
	for(uint8 i=startdir; i<4+startdir; i++) {
		if(map[i&3].contains(dest)) {
			grund_t* to;
			if(welt->lookup(get_pos())->get_neighbour(to, waytype_t::road_wt,ribi_t::nesw[i&3])) {
				return to->get_pos();
			}
		}
	}
	return koord3d();
}

bool weg_t::has_private_car_route(koord dest) const {
	return get_next_on_private_car_route_to(dest) != koord3d();
}
