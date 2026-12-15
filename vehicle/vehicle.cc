/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <algorithm>

#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#endif

#include "vehicle.h"

#include "../bauer/goods_manager.h"
#include "../simworld.h"
#include "../simware.h"
#include "../dataobj/translator.h"
#include "../simfab.h"
#include "../player/simplay.h"
#include "../dataobj/schedule.h"
#include "../gui/minimap.h"
#include "../obj/crossing.h"
#include "../obj/wolke.h"
#include "../utils/cbuffer_t.h"
#include "../dataobj/environment.h"
#include "../obj/zeiger.h"
#include "../utils/simstring.h"

#include "../boden/wege/strasse.h"
#include "../simcity.h"
#include "../player/finance.h"
#include "../simintr.h"
#include "../utils/simrandom.h"

#include "../bauer/vehikelbauer.h"

#include "road_vehicle.h"
#include "air_vehicle.h"

#include "../path_explorer.h"

// The convoy's cached weight summary is refreshed when the live fuel mass has
// moved by this many kilogrammes from the value at the last refresh. Between
// refreshes the cached summary can therefore differ from vehicle_t::sum_weight
// by less than this value; every summary read after a movement or a refuel is
// at most 99 kg stale.
static const uint32 FUEL_MASS_INVALIDATE_KG = 100;

void traffic_vehicle_t::flush_travel_times(strasse_t* str)
{
	if(get_max_speed() && str->get_max_speed() && dist_travelled_since_last_hop > (128 << YARDS_PER_VEHICLE_STEP_SHIFT))
	{
		weg_t::add_travel_time_update(str, world()->get_ticks() - time_at_last_hop, dist_travelled_since_last_hop / min(get_max_speed(), kmh_to_speed(str->get_max_speed())));
	}
	reset_measurements();
}

/* get dx and dy from dir (just to remind you)
 * any vehicle (including city cars and pedestrians)
 * will go this distance per sync step.
 * (however, the real dirs are only calculated during display, these are the old ones)
 */
sint8 vehicle_base_t::dxdy[ 8*2 ] = {
	-2,  1, // s
	-2, -1, // w
	-4,  0, // sw
	 0,  2, // se
	 2, -1, // n
	 2,  1, // e
	 4,  0, // ne
	 0, -2  // nw
};


// Constants
uint8 vehicle_base_t::old_diagonal_vehicle_steps_per_tile = 128;
uint8 vehicle_base_t::diagonal_vehicle_steps_per_tile = 181;
uint16 vehicle_base_t::diagonal_multiplier = 724;

// set only once, before loading!
void vehicle_base_t::set_diagonal_multiplier( uint32 multiplier, uint32 old_diagonal_multiplier )
{
	diagonal_multiplier = (uint16)multiplier;
	diagonal_vehicle_steps_per_tile = (uint8)(130560u/diagonal_multiplier) + 1;
	if(old_diagonal_multiplier == 0)
	{
		old_diagonal_vehicle_steps_per_tile = diagonal_vehicle_steps_per_tile;
	}
	else
	{
		old_diagonal_vehicle_steps_per_tile = (uint8)(130560u/old_diagonal_multiplier) + 1;
	}
}


// if true, convoi, must restart!
bool vehicle_base_t::need_realignment() const
{
	return old_diagonal_vehicle_steps_per_tile!=diagonal_vehicle_steps_per_tile  &&  ribi_t::is_bend(direction);
}

// [0]=xoff [1]=yoff
static sint8 driveleft_base_offsets[8][2] =
{
	{  12,  6 },
	{ -12,  6 },
	{   0,  6 },
	{  12,  0 },
	{ -12, -6 },
	{  12, -6 },
	{   0, -6 },
	{ -12,  0 }
};

// [0]=xoff [1]=yoff
sint8 vehicle_base_t::overtaking_base_offsets[8][2];

// recalc offsets for overtaking
void vehicle_base_t::set_overtaking_offsets( bool driving_on_the_left )
{
	sint8 sign = driving_on_the_left ? -1 : 1;
	// a tile has the internal size of
	const sint8 XOFF=12;
	const sint8 YOFF=6;

	overtaking_base_offsets[0][0] = sign * XOFF;
	overtaking_base_offsets[1][0] = -sign * XOFF;
	overtaking_base_offsets[2][0] = 0;
	overtaking_base_offsets[3][0] = sign * XOFF;
	overtaking_base_offsets[4][0] = -sign * XOFF;
	overtaking_base_offsets[5][0] = sign * XOFF;
	overtaking_base_offsets[6][0] = 0;
	overtaking_base_offsets[7][0] = sign * (-XOFF-YOFF);

	overtaking_base_offsets[0][1] = sign * YOFF;
	overtaking_base_offsets[1][1] = sign * YOFF;
	overtaking_base_offsets[2][1] = sign * YOFF;
	overtaking_base_offsets[3][1] = 0;
	overtaking_base_offsets[4][1] = -sign * YOFF;
	overtaking_base_offsets[5][1] = -sign * YOFF;
	overtaking_base_offsets[6][1] = -sign * YOFF;
	overtaking_base_offsets[7][1] = 0;
}



/**
 * Checks if this vehicle must change the square upon next move
 * THIS IS ONLY THERE FOR LOADING OLD SAVES!
 */
bool vehicle_base_t::is_about_to_hop( const sint8 neu_xoff, const sint8 neu_yoff ) const
{
	const sint8 y_off_2 = 2*neu_yoff;
	const sint8 c_plus  = y_off_2 + neu_xoff;
	const sint8 c_minus = y_off_2 - neu_xoff;

	return ! (c_plus < OBJECT_OFFSET_STEPS*2  &&  c_minus < OBJECT_OFFSET_STEPS*2  &&  c_plus > -OBJECT_OFFSET_STEPS*2  &&  c_minus > -OBJECT_OFFSET_STEPS*2);
}


#ifdef INLINE_OBJ_TYPE
vehicle_base_t::vehicle_base_t(typ type):
	obj_t(type)
#else
vehicle_base_t::vehicle_base_t():
	obj_t()
#endif
	, gr(NULL)
	, weg(NULL)
	, next_gr(NULL)
	, direction(ribi_t::none)
	, use_calc_height(true)
	, drives_on_left(false)
	, disp_lane(2)
	, dx(0)
	, dy(0)
	, steps(0)
	, steps_next(VEHICLE_STEPS_PER_TILE -1)
	, next_lane(0)
	, pos_next(koord3d::invalid)
	, zoff_start(0)
	, zoff_end(0)
	, road_way_cache_flags(0)
	, image(IMG_EMPTY)
	, way_cache_gen(0)
	, cached_way_speed_internal(0)
{
	set_flag( obj_t::is_vehicle );
}


#ifdef INLINE_OBJ_TYPE
vehicle_base_t::vehicle_base_t(typ type, koord3d pos):
	obj_t(type, pos)
#else
vehicle_base_t::vehicle_base_t(koord3d pos):
	obj_t(pos)
#endif
	, gr(NULL)
	, weg(NULL)
	, next_gr(NULL)
	, direction(ribi_t::none)
	, use_calc_height(true)
	, drives_on_left(false)
	, disp_lane(2)
	, dx(0)
	, dy(0)
	, steps(0)
	, steps_next(VEHICLE_STEPS_PER_TILE -1)
	, next_lane(0)
	, pos_next(pos)
	, zoff_start(0)
	, zoff_end(0)
	, road_way_cache_flags(0)
	, image(IMG_EMPTY)
	, way_cache_gen(0)
	, cached_way_speed_internal(0)
{
	set_flag( obj_t::is_vehicle );
}


void vehicle_base_t::rotate90()
{
	obj_t::rotate90();
	// directions are counterclockwise to ribis!
	direction = ribi_t::rotate90( direction );
	pos_next.rotate90( welt->get_size().y-1 );
	// new offsets
	sint8 new_dx = -dy*2;
	dy = dx/2;
	dx = new_dx;
	next_gr = NULL;
	way_cache_gen = 0;
}



void vehicle_base_t::leave_tile()
{
	// first: release crossing
	// This needs to be refreshed here even though this value is cached:
	// otherwise, it can sometimes be incorrect, which could lead to vehicles failing to release crossings.
	gr = welt->lookup(get_pos());
	weg = NULL;
	if(  gr  &&  gr->ist_uebergang()  ) {
		crossing_t *cr = gr->find<crossing_t>(2);
		grund_t *gr2 = welt->lookup(pos_next);
		if(cr) {
			if(gr2==NULL  ||  gr2==gr  ||  !gr2->ist_uebergang()  ||  cr->get_logic()!=gr2->find<crossing_t>(2)->get_logic()) {
				cr->release_crossing(this);
			}
		} else {
			dbg->warning("vehicle_base_t::leave_tile()", "No crossing found at %s", gr->get_pos().get_str());
		}
	}

	// then remove from ground (or search whole map, if failed)
	if(!get_flag(not_on_map)  &&  (gr==NULL  ||  !gr->obj_remove(this)) ) {

		// was not removed (not found?)
		dbg->error("vehicle_base_t::leave_tile()","'typ %i' %p could not be removed from %d %d", get_typ(), this, get_pos().x, get_pos().y);
		DBG_MESSAGE("vehicle_base_t::leave_tile()","checking all plan squares");

		// check, whether it is on another height ...
		const planquadrat_t *pl = welt->access( get_pos().get_2d() );
		if(  pl  ) {
			gr = pl->get_boden_von_obj(this);
			if(  gr  ) {
				gr->obj_remove(this);
				dbg->warning("vehicle_base_t::leave_tile()","removed vehicle typ %i (%p) from %d %d",get_typ(), this, get_pos().x, get_pos().y);
			}
			gr = NULL;
			next_gr = NULL;
			way_cache_gen = 0;
			return;
		}

		koord k;
		bool ok = false;

		for(k.y=0; k.y<welt->get_size().y; k.y++) {
			for(k.x=0; k.x<welt->get_size().x; k.x++) {
				grund_t *gr = welt->access( k )->get_boden_von_obj(this);
				if(gr && gr->obj_remove(this)) {
					dbg->warning("vehicle_base_t::leave_tile()","removed vehicle typ %i (%p) from %d %d",get_typ(), this, k.x, k.y);
					ok = true;
				}
			}
		}

		if(!ok) {
			dbg->error("vehicle_base_t::leave_tile()","'%s' %p was not found on any map square!",get_name(), this);
		}
	}
	gr = NULL;
	next_gr = NULL;
	way_cache_gen = 0;
}


void vehicle_base_t::populate_road_way_cache(const weg_t *w) const
{
	if (w != NULL)
	{
		uint8 flags_val = 2u; // has road way
		const strasse_t *const str = static_cast<const strasse_t *>(w);
		if (!str->is_crossing() && !str->is_diagonal())
		{
			const ribi_t::ribi ribi = str->get_ribi_unmasked();
			if (ribi_t::is_straight(ribi) || ribi_t::is_threeway(ribi))
			{
				flags_val |= 1u; // allows queueing
			}
		}
		road_way_cache_flags = flags_val;
		const sint32 spd = kmh_to_speed(w->get_max_speed());
		cached_way_speed_internal = (uint16)(spd > 65535 ? 65535 : (spd < 0 ? 0 : spd));
	}
	else
	{
		road_way_cache_flags = 0;
		cached_way_speed_internal = 0;
	}
	next_gr = NULL;
	way_cache_gen = welt->get_road_way_generation();
}


void vehicle_base_t::refresh_road_way_cache() const
{
	const grund_t *const cur_gr = get_grund();
	weg_t *const w = cur_gr != NULL ? cur_gr->get_weg_main_thread(road_wt) : NULL;
	weg = w;
	populate_road_way_cache(w);
}


void vehicle_base_t::init_tile_cache(grund_t *tile)
{
	this->gr = tile;
	next_gr = NULL;
	if (tile != NULL)
	{
		weg = tile->get_weg_main_thread(get_waytype());
		if (get_waytype() == road_wt)
		{
			populate_road_way_cache(weg);
		}
	}
	else
	{
		weg = NULL;
		way_cache_gen = 0;
	}
}


void vehicle_base_t::enter_tile(grund_t* gr)
{
	if(!gr) {
		dbg->error("vehicle_base_t::enter_tile()","'%s' new position (%i,%i,%i)!",get_name(), get_pos().x, get_pos().y, get_pos().z );
		gr = welt->lookup_kartenboden(get_pos().get_2d());
		set_pos( gr->get_pos() );
	}
	if(!gr->obj_add(this))
	{
		dbg->error("vehicle_base_t::enter_tile()","'%s failed to be added to the object list", get_name());
	}
	// Cache the tile as well as the way: get_grund() is called on every
	// movement step, and looking the tile up again from the position costs a
	// map access. leave_tile() clears the cache before the vehicle is moved.
	this->gr = gr;
	next_gr = NULL;
	const waytype_t wt = get_waytype();
	weg = gr->get_weg_main_thread(wt);
	if (wt == road_wt)
	{
		populate_road_way_cache(weg);
	}
}



/* THE routine for moving vehicles
 * it will drive on as long as it can
 * @return the distance actually travelled
 */
uint32 vehicle_base_t::do_drive(uint32 distance)
{
	uint32 steps_to_do = distance >> YARDS_PER_VEHICLE_STEP_SHIFT;

	if(  steps_to_do == 0  ) {
		// ok, we will not move in this steps
		return 0;
	}
	// ok, so moving ...
	if(  !get_flag(obj_t::dirty)  ) {
		mark_image_dirty( image, 0 );
		set_flag( obj_t::dirty );
	}

	grund_t *gr = NULL; // if hopped, then this is new position

	uint32 steps_target = steps_to_do + (uint32)steps;

	uint32 distance_travelled; // Return value

	if(  steps_target > (uint32)steps_next  ) {
		// We are going far enough to hop.

		// We'll be adding steps_next+1 for each hop, as if we
		// started at the beginning of this tile, so for an accurate
		// count of steps done we must subtract the location we started with.
		sint32 steps_done = -steps;
		bool has_hopped = false;
		koord3d pos_prev;

		// Hop as many times as possible.
		while(  steps_target > steps_next  &&  (gr = hop_check())  ) {
			// now do the update for hopping
			steps_target -= steps_next+1;
			steps_done += steps_next+1;
			pos_prev = get_pos();
			hop(gr);
			use_calc_height = true;
			has_hopped = true;
		}

		if	(has_hopped)
		{
			if (dx == 0)
			{
				if (dy > 0)
				{
					set_xoff( pos_prev.x != get_pos().x ? -OBJECT_OFFSET_STEPS : OBJECT_OFFSET_STEPS );
				}
				else
				{
					set_xoff( pos_prev.x != get_pos().x ? OBJECT_OFFSET_STEPS : -OBJECT_OFFSET_STEPS );
				}
			}
			else
			{
				set_xoff( dx < 0 ? OBJECT_OFFSET_STEPS : -OBJECT_OFFSET_STEPS );
			}

			if (dy == 0)
			{
				if (dx > 0)
				{
					set_yoff( pos_prev.y != get_pos().y ? OBJECT_OFFSET_STEPS/2 : -OBJECT_OFFSET_STEPS/2 );
				}
				else
				{
					set_yoff( pos_prev.y != get_pos().y ? -OBJECT_OFFSET_STEPS/2 : OBJECT_OFFSET_STEPS/2 );
				}
			}
			else
			{
				set_yoff( dy < 0 ? OBJECT_OFFSET_STEPS/2 : -OBJECT_OFFSET_STEPS/2 );
			}
		}

		if(  steps_next == 0  ) {
			// only needed for aircrafts, which can turn on the same tile
			// the indicate the turn with this here
			steps_next = VEHICLE_STEPS_PER_TILE - 1;
			steps_target = VEHICLE_STEPS_PER_TILE - 1;
			steps_done -= VEHICLE_STEPS_PER_TILE - 1;
		}

		// Update internal status, how far we got within the tile.
		if(  steps_target <= steps_next  ) {
			steps = steps_target;
		}
		else {
			// could not go as far as we wanted (hop_check failed) => stop at end of tile
			steps = steps_next;
		}

		steps_done += steps;
		distance_travelled = steps_done << YARDS_PER_VEHICLE_STEP_SHIFT;

	}
	else {
		// Just travel to target, it's on same tile
		steps = steps_target;
		distance_travelled = distance & YARDS_VEHICLE_STEP_MASK; // round down to nearest step
	}

	if(use_calc_height) {
		calc_height(gr);
	}
	// remaining steps
	update_bookkeeping(distance_travelled  >> YARDS_PER_VEHICLE_STEP_SHIFT );
	return distance_travelled;
}

// For reversing: length-8*(paksize/16)

// to make smaller steps than the tile granularity, we have to use this trick
void vehicle_base_t::get_screen_offset( int &xoff, int &yoff, const sint16 raster_width ) const
{
	sint32 adjusted_steps = steps;
	const vehicle_t* veh = obj_cast<vehicle_t>(this);
	const int dir = ribi_t::get_dir(get_direction());
	if (veh  &&  veh->is_reversed())
	{
		adjusted_steps += (VEHICLE_STEPS_PER_TILE / 2 - veh->get_desc()->get_length_in_steps());
		//adjusted_steps += (sint32)(env_t::reverse_base_offsets[dir][2] * VEHICLE_STEPS_PER_TILE) / veh->get_desc()->get_length_in_steps();
		adjusted_steps += env_t::reverse_base_offsets[dir][2];
	}

	// vehicles needs finer steps to appear smoother
	sint32 display_steps = (uint32)adjusted_steps*(uint16)raster_width;

	if(dx && dy) {
		display_steps &= 0xFFFFFC00;
	}
	else {
		display_steps = (display_steps*diagonal_multiplier)>>10;
	}

	xoff += (display_steps*dx) >> 10;
	yoff += ((display_steps*dy) >> 10) + (get_hoff(raster_width)) / (4 * 16);

	if (veh && veh->is_reversed())
	{
		xoff += tile_raster_scale_x(env_t::reverse_base_offsets[dir][0], raster_width);
		yoff += tile_raster_scale_y(env_t::reverse_base_offsets[dir][1], raster_width);
	}

	if(  drives_on_left  ) {
		xoff += tile_raster_scale_x( driveleft_base_offsets[dir][0], raster_width );
		yoff += tile_raster_scale_y( driveleft_base_offsets[dir][1], raster_width );
	}
}


void vehicle_base_t::add_pulled_over_offset(int &xoff, int &yoff, const sint16 raster_width, const uint16 factor) const
{
	const uint8 dir = ribi_t::get_dir(get_direction());
	const sint8 sign = drives_on_left ? 1 : -1;
	// A quarter of the lane separation at full factor, so that the vehicle
	// stands at the kerb rather than on the pavement. factor is 0 for the
	// travel lane and 256 for the stand.
	static const sint32 PULLED_OVER_OFFSET_DIVISOR = 4;
	const sint32 scale = 256 * PULLED_OVER_OFFSET_DIVISOR;
	const sint32 pull_in_x = ((sint32)tile_raster_scale_x(driveleft_base_offsets[dir][0], raster_width) * factor) / scale;
	const sint32 pull_in_y = ((sint32)tile_raster_scale_y(driveleft_base_offsets[dir][1], raster_width) * factor) / scale;
	xoff += sign * pull_in_x;
	yoff += sign * pull_in_y;
}


uint16 vehicle_base_t::get_tile_steps(const koord &start, const koord &ende, /*out*/ ribi_t::ribi &direction) const
{
	static const ribi_t::ribi ribis[3][3] = {
			{ribi_t::northwest, ribi_t::north,  ribi_t::northeast},
			{ribi_t::west,     ribi_t::none, ribi_t::east},
			{ribi_t::southwest, ribi_t::south,  ribi_t::southeast}
	};
	const sint8 di = sgn(ende.x - start.x);
	const sint8 dj = sgn(ende.y - start.y);
	direction = ribis[dj + 1][di + 1];
	return di == 0 || dj == 0 ? VEHICLE_STEPS_PER_TILE : diagonal_vehicle_steps_per_tile;
}


// calcs new direction and applies it to the vehicles
ribi_t::ribi vehicle_base_t::calc_set_direction(const koord3d& start, const koord3d& ende)
{
	ribi_t::ribi direction = ribi_t::none;

	const sint8 di = ende.x - start.x;
	const sint8 dj = ende.y - start.y;

	if(dj < 0 && di == 0) {
		direction = ribi_t::north;
		dx = 2;
		dy = -1;
		steps_next = VEHICLE_STEPS_PER_TILE - 1;
	} else if(dj > 0 && di == 0) {
		direction = ribi_t::south;
		dx = -2;
		dy = 1;
		steps_next = VEHICLE_STEPS_PER_TILE - 1;
	} else if(di < 0 && dj == 0) {
		direction = ribi_t::west;
		dx = -2;
		dy = -1;
		steps_next = VEHICLE_STEPS_PER_TILE - 1;
	} else if(di >0 && dj == 0) {
		direction = ribi_t::east;
		dx = 2;
		dy = 1;
		steps_next = VEHICLE_STEPS_PER_TILE - 1;
	} else if(di > 0 && dj > 0) {
		direction = ribi_t::southeast;
		dx = 0;
		dy = 2;
		steps_next = diagonal_vehicle_steps_per_tile - 1;
	} else if(di < 0 && dj < 0) {
		direction = ribi_t::northwest;
		dx = 0;
		dy = -2;
		steps_next = diagonal_vehicle_steps_per_tile - 1;
	} else if(di > 0 && dj < 0) {
		direction = ribi_t::northeast;
		dx = 4;
		dy = 0;
		steps_next = diagonal_vehicle_steps_per_tile - 1;
	} else {
		direction = ribi_t::southwest;
		dx = -4;
		dy = 0;
		steps_next = diagonal_vehicle_steps_per_tile - 1;
	}
	// we could artificially make diagonals shorter: but this would break existing game behaviour
	return direction;
}


// this routine calculates the new height
// beware of bridges, tunnels, slopes, ...
void vehicle_base_t::calc_height(grund_t *gr)
{
	use_calc_height = false;   // assume, we are only needed after next hop
	zoff_start = zoff_end = 0; // assume flat way

	if(gr==NULL) {
		gr = welt->lookup(get_pos());
	}
	if(gr==NULL) {
		// slope changed below a moving thing?!?
		return;
	}
	else if (gr->ist_tunnel() && gr->ist_karten_boden() && !is_flying()) {
		use_calc_height = true; // to avoid errors if underground mode is switched
		if(  grund_t::underground_mode == grund_t::ugm_none  ||
			(grund_t::underground_mode == grund_t::ugm_level  &&  gr->get_hoehe() < grund_t::underground_level)
		) {
			// need hiding? One of the few uses of XOR: not half driven XOR exiting => not hide!
			ribi_t::ribi hang_ribi = ribi_type( gr->get_grund_hang() );
			if((steps<(steps_next/2))  ^  ((hang_ribi&direction)!=0)  ) {
				set_image(IMG_EMPTY);
			}
			else {
				calc_image();
			}
		}
	}
	else {
		// force a valid image above ground, with special handling of tunnel entraces
		if (get_image() == IMG_EMPTY) {
			if (!gr->ist_tunnel() && gr->ist_karten_boden()) {
				calc_image();
			}
		}
		// will not work great with ways, but is very short!
		slope_t::type hang = gr->get_weg_hang();
		if(  hang  ) {
			const uint slope_height = is_one_high(hang) ? 1 : 2;
			ribi_t::ribi hang_ribi = ribi_type(hang);
			if(  ribi_t::doubles(hang_ribi)  ==  ribi_t::doubles(direction)) {
				zoff_start = hang_ribi & direction                      ? 2*slope_height : 0;  // 0 .. 4
				zoff_end   = hang_ribi & ribi_t::backward(direction) ? 2*slope_height : 0;  // 0 .. 4
			}
			else {
				// only for shadows and movingobjs ...
				zoff_start = hang_ribi & direction                      ? slope_height+1 : 0;  // 0 .. 3
				zoff_end   = hang_ribi & ribi_t::backward(direction) ? slope_height+1 : 0;  // 0 .. 3
			}
		}
		else {
			zoff_start = (gr->get_weg_yoff() * 2) / TILE_HEIGHT_STEP;
			zoff_end = zoff_start;
		}
	}
}

sint16 vehicle_base_t::get_hoff(const sint16 raster_width) const
{
	sint16 h_start = -(sint8)TILE_HEIGHT_STEP * (sint8)zoff_start;
	sint16 h_end   = -(sint8)TILE_HEIGHT_STEP * (sint8)zoff_end;
	return ((h_start*steps + h_end*(256 - steps))*raster_width) >> 9;
}


/* true, if one could pass through this field
 * also used for citycars, thus defined here
 */
vehicle_base_t *vehicle_base_t::get_blocking_vehicle(const grund_t *gr, const convoi_t *cnv, const uint8 current_direction, const uint8 next_direction, const uint8 next_90direction, const private_car_t *pcar, sint8 lane_on_the_tile )
{
	bool cnv_overtaking = false; //whether this convoi is on passing lane.
	if(  cnv  ) {
		cnv_overtaking = cnv -> is_overtaking();
	}
	if(  pcar  ) {
		cnv_overtaking = pcar -> is_overtaking();
	}
	switch (lane_on_the_tile) {
		case 1:
		cnv_overtaking = true; //treat as convoi is overtaking.
		break;
		case -1:
		cnv_overtaking = false; //treat as convoi is not overtaking.
		break;
	}
	// The entering vehicle's path through the target tile. next_direction is
	// the direction across the target tile and next_90direction is the
	// direction off it, so the entry direction is the other component of a
	// turning path. A same-path vehicle ahead in the same lateral position may
	// be followed when the following rule finds room behind it; any other
	// vehicle on a conflicting path still blocks.
	road_space::user_t entering;
	bool have_entering = false;
	if ((cnv != NULL || pcar != NULL) && road_space::allows_queueing(gr))
	{
		entering.object = cnv != NULL ? (const vehicle_base_t *)cnv->front() : (const vehicle_base_t *)pcar;
		entering.convoi = cnv;
		entering.exit_direction = next_90direction;
		entering.entry_direction = next_90direction == ribi_t::none
			? next_direction
			: road_space::entry_direction(next_direction, next_90direction);
		entering.speed = cnv != NULL ? cnv->get_akt_speed() : pcar->get_current_speed();
		entering.length = cnv != NULL ? cnv->get_length_in_steps() : pcar->get_length_in_steps();
		entering.overtaking = cnv_overtaking;
		entering.pulled_over = false;
		have_entering = true;
	}
	// Search vehicle
	for(  uint8 pos=1;  pos < gr->get_top();  pos++  ) {
		if(  vehicle_base_t* const v = obj_cast<vehicle_base_t>(gr->obj_bei_main_thread(pos))  ) {
			if(  v->get_typ()==obj_t::pedestrian  ) {
				continue;
			}

			// check for car
			uint8 other_direction=255;
			bool other_moving = false;
			bool other_overtaking = false; //whether the other convoi is on passing lane.
			if(  road_vehicle_t const* const at = obj_cast<road_vehicle_t>(v)  ) {
				// ignore ourself
				if(  cnv == at->get_convoi()  ) {
					continue;
				}
				other_direction = at->get_direction();
				other_moving = at->get_convoi()->get_akt_speed() > kmh_to_speed(1);
				other_overtaking = at->get_convoi()->is_overtaking();
			}
			// check for city car
			else if(  v->get_waytype() == road_wt  ) {
				other_direction = v->get_direction();
				if(  private_car_t const* const sa = obj_cast<private_car_t>(v)  ){
					if(  pcar == sa  ) {
						continue; // ignore ourself
					}
					other_moving = sa->get_current_speed() > 1;
					other_overtaking = sa->is_overtaking();
				}
			}

			// ok, there is another car ...
			if(  other_direction != 255  ) {
				const ribi_t::ribi other_90direction = (gr->get_pos().get_2d() == v->get_pos_next().get_2d()) ? other_direction : calc_direction(gr->get_pos(),v->get_pos_next());
				if (have_entering && road_space::can_follow(gr, entering, v))
				{
					// A vehicle ahead on the same path through a queueing tile,
					// far enough ahead that this vehicle may follow it. This
					// covers straight tiles and the same arm of a junction.
					continue;
				}
				if(  next_direction == other_direction  &&  !ribi_t::is_threeway(gr->get_weg_ribi(road_wt))  &&  cnv_overtaking == other_overtaking  ) {
					// only consider cars on same lane.
					// cars going in the same direction and no crossing => that mean blocking ...
					return v;
				}

				if(  other_90direction == next_90direction  &&  cnv_overtaking == other_overtaking  ) {
					// Want to exit in same as other   ~50% of the time
					return v;
				}

				const bool across = next_direction == (drives_on_left ? ribi_t::rotate45l(next_90direction) : ribi_t::rotate45(next_90direction)); // turning across the opposite directions lane
				const bool other_across = other_direction == (drives_on_left ? ribi_t::rotate45l(other_90direction) : ribi_t::rotate45(other_90direction)); // other is turning across the opposite directions lane
				if(  other_direction == next_direction  &&  !(other_across || across)  &&  cnv_overtaking == other_overtaking  ) {
					// only consider cars on same lane.
					// entering same straight waypoint as other ~18%
					return v;
				}

				const bool straight = next_direction == next_90direction; // driving straight
				const ribi_t::ribi current_90direction = straight ? ribi_t::backward(next_90direction) : (~(next_direction|ribi_t::backward(next_90direction)))&0x0F;
				const bool other_straight = other_direction == other_90direction; // other is driving straight
				const bool other_exit_same_side = current_90direction == other_90direction; // other is exiting same side as we're entering
				const bool other_exit_opposite_side = ribi_t::backward(current_90direction) == other_90direction; // other is exiting side across from where we're entering
				if(  across  &&  ((ribi_t::is_perpendicular(current_90direction,other_direction)  &&  other_moving)  ||  (other_across  &&  other_exit_opposite_side)  ||  ((other_across  ||  other_straight)  &&  other_exit_same_side  &&  other_moving) ) )  {
					// other turning across in front of us from orth entry dir'n   ~4%
					return v;
				}

				const bool headon = ribi_t::backward(current_direction) == other_direction; // we're meeting the other headon
				const bool other_exit_across = (drives_on_left ? ribi_t::rotate90l(next_90direction) : ribi_t::rotate90(next_90direction)) == other_90direction; // other is exiting by turning across the opposite directions lane
				if(  straight  &&  (ribi_t::is_perpendicular(current_90direction,other_direction)  ||  (other_across  &&  other_moving  &&  (other_exit_across  ||  (other_exit_same_side  &&  !headon))) ) ) {
					// other turning across in front of us, but allow if other is stopped - duplicating historic behaviour   ~2%
					return v;
				}
				else if(  other_direction == current_direction  &&  current_90direction == ribi_t::none  &&  cnv_overtaking == other_overtaking  ) {
					// entering same diagonal waypoint as other   ~1%
					return v;
				}

				// else other car is not blocking   ~25%
			}
		}
	}

	// way is free
	return NULL;
}

bool vehicle_base_t::judge_lane_crossing( const uint8 current_direction, const uint8 next_direction, const uint8 other_next_direction, const bool is_overtaking, const bool forced_to_change_lane ) const
{
	bool on_left = !(is_overtaking==welt->get_settings().is_drive_left());
	// go straight = 0, turn right = -1, turn left = 1.
	sint8 this_turn;
	if(  next_direction == ribi_t::rotate90(current_direction)  ) {
		this_turn = -1;
	}
	else if(  next_direction == ribi_t::rotate90l(current_direction)  ) {
		this_turn = 1;
	}
	else {
		// go straight?
		this_turn = 0;
	}
	sint8 other_turn;
	if(  other_next_direction == ribi_t::rotate90(current_direction)  ) {
		other_turn = -1;
	}
	else if(  other_next_direction == ribi_t::rotate90l(current_direction)  ) {
		other_turn = 1;
	}
	else {
		// go straight?
		other_turn = 0;
	}
	if(  on_left  ) {
		if(  forced_to_change_lane  &&  other_turn - this_turn >= 0  ) {
			return true;
		}
		else if(  other_turn - this_turn > 0  ) {
			return true;
		}
	}
	else {
		if(  forced_to_change_lane  &&  other_turn - this_turn <= 0  ) {
			return true;
		}
		else if(  other_turn - this_turn < 0  ) {
			return true;
		}
	}
	return false;
}


sint16 vehicle_t::compare_directions(sint16 first_direction, sint16 second_direction) const
{
	//Returns difference between two directions in degrees
	sint16 difference = 0;
	if(first_direction > 360 || second_direction > 360 || first_direction < 0 || second_direction < 0) return 0;
	//If directions > 360, this means that they are not supposed to be checked.
	if(first_direction > 180 && second_direction < 180)
	{
		sint16 tmp = first_direction - second_direction;
		if(tmp > 180) difference = 360 - tmp;
		else difference = tmp;
	}
	else if(first_direction < 180 && second_direction > 180)
	{
		sint16 tmp = second_direction - first_direction;
		if(tmp > 180) difference = 360 - tmp;
		else difference = tmp;
	}
	else if(first_direction > second_direction)
	{
		difference = first_direction - second_direction;
	}
	else
	{
		difference = second_direction - first_direction;
	}
	return difference;
}

void vehicle_t::rotate90()
{
	vehicle_base_t::rotate90();
	previous_direction = ribi_t::rotate90( previous_direction );
	last_stop_pos.rotate90( welt->get_size().y-1 );
}


void vehicle_t::rotate90_freight_destinations(const sint16 y_size)
{
	// now rotate the freight
	for (uint8 i = 0; i < number_of_classes; i++)
	{
		for(ware_t & tmp : fracht[i]) {
			tmp.rotate90(y_size);
		}
	}
}


void vehicle_t::set_convoi(convoi_t *c)
{
	/* cnv can have three values:
	 * NULL: not previously assigned
	 * 1 (only during loading): convoi wants to reserve the whole route
	 * other: previous convoi (in this case, currently always c==cnv)
	 *
	 * if c is NULL, then the vehicle is removed from the convoi
	 * (the rail_vehicle_t::set_convoi etc. routines must then remove a
	 *  possibly pending reservation of stops/tracks)
	 */
	assert(  c==NULL  ||  cnv==NULL  ||  cnv==(convoi_t *)1  ||  c==cnv);
	cnv = c;
	if(cnv) {
		// we need to re-establish the finish flag after loading
		if(leading) {
			route_t const& r = *cnv->get_route();
			check_for_finish = r.empty() || route_index >= r.get_count() || get_pos() == r.at(route_index);
		}
		if(  pos_next != koord3d::invalid  ) {
			route_t const& r = *cnv->get_route();
			if (!r.empty() && route_index < r.get_count() - 1) {
				grund_t const* const gr = welt->lookup(pos_next);
				if (!gr || !gr->get_weg(get_waytype())) {
					if (!(water_wt == get_waytype()  &&  gr  &&  gr->is_water())) { // ships on the open sea are valid
						pos_next = r.at(route_index + 1U);
					}
				}
			}
		}
		// just correct freight destinations
		for (uint8 i = 0; i < number_of_classes; i++)
		{
			for(ware_t & c : fracht[i]) {
				c.finish_rd(welt);
			}
		}
	}
}

uint16 vehicle_t::unload_cargo(halthandle_t halt, sint64 & revenue_from_unloading, array_tpl<sint64> &apportioned_revenues, bool discharge_all, bool recombination_pass, bool destinations_only)
{
	uint16 sum_menge = 0, index = 0;

	revenue_from_unloading = 0;

	if(  !halt.is_bound()  ) {
		return 0;
	}

	if(  halt->is_enabled( get_cargo_type() )  ) {
		for (uint8 j = 0; j < number_of_classes; j++)
		{
			if (  !fracht[j].empty()  ) {
				for (slist_tpl<ware_t>::iterator i = fracht[j].begin(), end = fracht[j].end(); i != end; )
				{
					ware_t& tmp = *i;

					halthandle_t end_halt = tmp.get_ziel();
					halthandle_t via_halt = tmp.get_zwischenziel();

					// check if destination or transfer is still valid
					if(  !end_halt.is_bound() || !via_halt.is_bound()  ) {

						DBG_MESSAGE("vehicle_t::unload_cargo()", "destination of %d %s is no longer reachable", tmp.menge, translator::translate(tmp.get_name()));
						total_freight -= tmp.menge;
						sum_weight -= tmp.menge * tmp.get_desc()->get_weight_per_unit();
						i = fracht[j].erase( i );
					}
					else
					{
						bool unload_here = discharge_all || end_halt == halt || via_halt == halt;
						if (destinations_only)
						{
							unload_here = discharge_all || end_halt == halt;
						}
						else if (recombination_pass && !discharge_all && end_halt != halt)
						{
							// Forward a through packet only when this carrier reaches its
							// planned next transfer or destination. Otherwise use the
							// ordinary halt-transfer fallback at this stop.
							unload_here = !cnv->repair_packet_route(tmp, halt);
						}
						if (!unload_here)
						{
							++i;
							continue;
						}

						// here, only ordinary goods should be processed

						if (halt != end_halt && welt->get_settings().is_avoid_overcrowding() && tmp.is_passenger() && !halt->is_within_walking_distance_of(tmp.get_zwischenziel()) && halt->is_overcrowded(tmp.get_desc()->get_index()))
						{
							// The avoid_overcrowding setting is activated
							// Halt overcrowded - discard passengers, and collect no revenue.
							// Experimetal 7.2 - also calculate a refund.

							if (tmp.get_origin().is_bound() && get_owner() && get_owner()->get_finance()->get_account_balance() > 0)
							{
								// Cannot refund unless we know the origin.
								// Also, ought not refund unless the player is solvent.
								// Players ought not be put out of business by refunds, as this makes gameplay too unpredictable,
								// especially in online games, where joining one player's network to another might lead to a large
								// influx of passengers which one of the networks cannot cope with.
								const uint16 distance = shortest_distance(halt->get_basis_pos(), tmp.get_origin()->get_basis_pos());
								const uint32 distance_meters = (uint32)distance * welt->get_settings().get_meters_per_tile();
								// Refund is approximation.
								const sint64 refund_amount = (tmp.menge * tmp.get_desc()->get_refund(distance_meters) + 2048ll) / 4096ll;

								revenue_from_unloading -= refund_amount;

								// Book refund to the convoi & line
								// (the revenue accounting in simconvoi.cc will take care of the profit booking)
								cnv->book(-refund_amount, convoi_t::CONVOI_REFUNDS);
							}

							// Add passengers to unhappy (due to overcrowding) passengers.
							halt->add_pax_unhappy(tmp.menge);

							total_freight -= tmp.menge;
						}
						else
						{
							assert(halt.is_bound());

							const uint32 menge = tmp.menge;
							halt->liefere_an(tmp); //"supply" (Babelfish)
							sum_menge += menge;
							index = tmp.get_index(); // Note that there is only one freight type per vehicle
							total_freight -= tmp.menge;
							cnv->invalidate_weight_summary();

							if (tmp.is_passenger()) {
								if (tmp.is_commuting_trip) {
									halt->book(tmp.menge, HALT_COMMUTERS);
								}
								else {
									halt->book(tmp.menge, HALT_VISITORS);
								}
							}
							else if (tmp.is_mail()) {
								halt->book(menge, HALT_MAIL_HANDLING_VOLUME);
							}
							else {
								const sint64 unloading_volume = menge * tmp.get_desc()->get_weight_per_unit();
								halt->book(unloading_volume / 10, HALT_GOODS_HANDLING_VOLUME);
							}

							// Calculate the revenue for each packet.
							// Also, add to the "apportioned revenues" for way tolls.

							// Don't charge a higher class that the passenger is willing to pay, in case the accommodation was reassigned enroute.
							const uint8 class_of_accommodation = min(class_reassignments[j], tmp.get_class());

							revenue_from_unloading += menge > 0 ? cnv->calc_revenue(tmp, this, apportioned_revenues, class_of_accommodation) : 0;

							// book delivered goods to destination
							if (end_halt == halt)
							{
								if (tmp.is_passenger())
								{
									// New for Extended 7.2 - add happy passengers
									// to the origin station and transported passengers/mail
									// to the origin city only *after* they arrive at their
									// destinations.
									if (tmp.get_origin().is_bound())
									{
										// Check required because Simutrans-Standard saved games
										// do not have origins. Also, the start halt might not
										// be in (or be fully in) a city.
										tmp.get_origin()->add_pax_happy(menge);
										koord origin_pos = tmp.get_origin()->get_basis_pos();
										const planquadrat_t* tile = welt->access(origin_pos);
										stadt_t* origin_city = tile ? tile->get_city() : NULL;
										if (!origin_city)
										{
											// The origin stop is not within a city.
											// If the stop is located outside the city, but the passengers
											// come from a city, they will not record as transported.
											origin_pos = tmp.get_origin()->get_init_pos();
											tile = welt->access(origin_pos);
											origin_city = tile ? tile->get_city() : NULL;
										}

										if (!origin_city)
										{
											for (uint8 i = 0; i < 16; i++)
											{
												koord pos(origin_pos + origin_pos.second_neighbours[i]);
												const planquadrat_t* tile = welt->access(pos);
												origin_city = tile ? tile->get_city() : NULL;
												if (origin_city)
												{
													break;
												}
											}
										}

										if (origin_city)
										{
											origin_city->add_transported_passengers(menge);
										}
									}
								}
								else if (tmp.is_mail())
								{
									if (tmp.get_origin().is_bound())
									{
										// Check required because Simutrans-Standard saved games
										// do not have origins. Also, the start halt might not
										// be in (or be fully in) a city.
										tmp.get_origin()->add_mail_delivered(menge);
										koord origin_pos = tmp.get_origin()->get_basis_pos();
										const planquadrat_t* tile = welt->access(origin_pos);
										stadt_t* origin_city = tile ? tile->get_city() : NULL;
										if (!origin_city)
										{
											// The origin stop is not within a city.
											// If the stop is located outside the city, but the passengers
											// come from a city, they will not record as transported.
											origin_pos = tmp.get_origin()->get_init_pos();
											tile = welt->access(origin_pos);
											origin_city = tile ? tile->get_city() : NULL;
										}

										if (!origin_city)
										{
											for (uint8 i = 0; i < 16; i++)
											{
												koord pos(origin_pos + origin_pos.second_neighbours[i]);
												const planquadrat_t* tile = welt->access(pos);
												origin_city = tile ? tile->get_city() : NULL;
												if (origin_city)
												{
													break;
												}
											}
										}
										if (origin_city)
										{
											origin_city->add_transported_mail(menge);
										}
									}
								}
							}
						}
						i = fracht[j].erase(i);
					}
				}
			}
		}
	}

	prune_through_departures();

	return sum_menge;
}


/**
 * Load freight from halt
 * @return amount loaded
 */
bool vehicle_t::load_freight_internal(halthandle_t halt, bool overcrowd, bool *skip_vehicles, bool use_lower_classes, sint64 *earliest_arrival)
{
	const uint16 total_capacity = desc->get_total_capacity() + (overcrowd ? desc->get_overcrowded_capacity() : 0);
	bool other_classes_available = false;
	uint8 goods_restriction = goods_manager_t::INDEX_NONE;
	const bool goods_grouping = !cnv->uses_passenger_system(desc->get_freight_type());
	// The loader reads the committed serving schedule below for every vehicle,
	// including passenger and TPO mail vehicles that do not use the goods
	// grouping rules. Build the plan once for this stop before either path.
	cnv->ensure_recombination_plan(halt);
	halthandle_t wagon_requirement;
	if (goods_grouping)
	{
		// An existing load already fixes the wagon's requirement. Recompute it
		// from the vehicle rather than carrying it across loading passes.
		for (uint8 c = 0; c < number_of_classes && !wagon_requirement.is_bound(); c++)
		{
			for (const ware_t &w : fracht[c])
			{
				wagon_requirement = w.get_zwischenziel().is_bound() ? w.get_zwischenziel() : w.get_ziel();
				break;
			}
		}
		if (wagon_requirement.is_bound() && !cnv->recombination_between(wagon_requirement))
		{
			// The existing load need not be grouped: no recombination lies
			// before its next transfer, so the ordinary loading rule applies.
			wagon_requirement = halthandle_t();
		}
	}
	if (total_freight < total_capacity)
	{
		schedule_t *schedule = cnv->get_schedule();
		const schedule_t *cargo_schedule = schedule;
		uint8 cargo_entry = schedule->get_current_stop();
		bool cargo_reverse = cnv->get_reverse_schedule();
		halthandle_t cargo_start_halt = halt;
		cnv->get_committed_serving_schedule(this, cargo_schedule, cargo_entry, cargo_reverse, cargo_start_halt);
		slist_tpl<ware_t> freight_add;
		uint16 capacity_this_class;
		uint32 freight_this_class;
		uint8 lowest_class_with_nonzero_capacity = 255;

		*skip_vehicles = true;
		if (!fracht[0].empty() && desc->get_mixed_load_prohibition()) {
			for (ware_t const& w : fracht[0]) {
				goods_restriction = w.index;
				break;
			}
		}
		for (uint8 i = 0; i < number_of_classes; i++)
		{
			capacity_this_class = get_accommodation_capacity(i);
			if (capacity_this_class == 0)
			{
				continue;
			}

			if (lowest_class_with_nonzero_capacity == 255)
			{
				lowest_class_with_nonzero_capacity = i;
				if (overcrowd)
				{
					capacity_this_class += desc->get_overcrowded_capacity();
				}
			}

			if (desc->get_freight_type() == goods_manager_t::passengers || desc->get_freight_type() == goods_manager_t::mail)
			{
				freight_this_class = 0;
				if (!fracht[i].empty())
				{
					for (ware_t const& w : fracht[i]) {
						freight_this_class += w.menge;
					}
				}
			}
			else
			{
				// Things other than passengers and mail need not worry about class.
				freight_this_class = total_freight;
			}

			const sint32 capacity_left_this_class = capacity_this_class - freight_this_class;

			// use_lower_classes as passed to this method indicates whether the higher class accommodation is full, hence
			// the need for higher class passengers/mail to use lower class accommodation.
			if (capacity_left_this_class >= 0)
			{
				*skip_vehicles &= halt->fetch_goods(freight_add, desc->get_freight_type(), capacity_left_this_class, schedule, cnv->get_owner(), cnv, overcrowd, class_reassignments[i], use_lower_classes, other_classes_available, desc->get_mixed_load_prohibition(), goods_restriction, this, goods_grouping, wagon_requirement, cargo_schedule, cargo_entry, cargo_reverse, cargo_start_halt);
				if (!freight_add.empty())
				{
					cnv->invalidate_weight_summary();
					for (slist_tpl<ware_t>::iterator iter_z = freight_add.begin(); iter_z != freight_add.end(); )
					{
						ware_t &ware = *iter_z;

						if (earliest_arrival && (*earliest_arrival < 0 || ware.arrival_time < *earliest_arrival))
						{
							*earliest_arrival = ware.arrival_time;
						}
						total_freight += ware.menge;

						// could this be joined with existing freight?
						for(ware_t & tmp : fracht[i] ) {
							// New system: only merges if origins are alike.
							// @author: jamespetts
							if (ware.can_merge_with(tmp))
							{
								tmp.menge += ware.menge;
								ware.menge = 0;
								break;
							}
						}

						// if != 0 we could not join it to existing => load it
						if(  ware.menge != 0  )	{
							++iter_z;
							// we add list directly
						}
						else {
							iter_z = freight_add.erase(iter_z);
						}
					}

					if(  !freight_add.empty()  ) {
						// We now DON'T have to unpick which class was reassigned to i.
						// i is the accommodation class.
						fracht[i].append_list(freight_add);
					}
				}
			}
		}
	}
	return (total_freight < total_capacity && !other_classes_available);
}

void vehicle_t::fix_class_accommodations()
{
	if (!desc || desc->get_total_capacity() == 0)
	{
		// Vehicle ought to be empty - perhaps we should check this.
		return;
	}
	// Any wares in invalid accommodation will be moved to the highest
	// available accommodation. If all accommodation is full, the lowest
	// class of accommodation will be overloaded (as with normal
	//overcrowding).
	vector_tpl<ware_t> wares_to_move;
	sint32 pos = -1;
	sint32 lowest_available_class = -1;

	array_tpl<sint32> load(number_of_classes);
	array_tpl<sint32> capacity(number_of_classes);

	for (uint32 i = 0; i < number_of_classes; i++)
	{
		capacity[i] = get_accommodation_capacity(i);
		load[i] = 0;
		if (capacity[i] > 0 && lowest_available_class == -1)
		{
			lowest_available_class = i;
			continue;
		}
		for (ware_t &tmp : fracht[i]) {
			load[i] += tmp.menge;
			if (load[i] > capacity[i])
			{
				ware_t moved_ware = tmp;
				moved_ware.menge = load[i] - capacity[i];
				tmp.menge -= load[i] - capacity[i];
				load[i] = capacity[i];
				wares_to_move.append(moved_ware);
				pos++;
			}
		}
	}
	sint32 i = number_of_classes - 1;
	while (pos >= 0)
	{
		if (load[i] >= capacity[i] && i != lowest_available_class)
		{
			i--;
			continue;
		}
		load[i] += wares_to_move[pos].menge;
		if (load[i] > capacity[i] && i != lowest_available_class)
		{
			ware_t ware_copy = wares_to_move[pos];
			ware_copy.menge = wares_to_move[pos].menge + capacity[i] - load[i];
			wares_to_move[pos].menge = load[i] - capacity[i];
			fracht[i].append(ware_copy);
			load[i] = capacity[i];
			i--;
		}
		else
		{
			fracht[i].append(wares_to_move[pos]);
			pos--;
		}
	}
}


/**
 * Remove freight that no longer can reach it's destination
 * i.e. because of a changed schedule
 */
void vehicle_t::remove_stale_cargo()
{
	DBG_DEBUG("vehicle_t::remove_stale_cargo()", "called");

	// A vehicle in loose stock deliberately keeps its through cargo: its convoy
	// has no schedule that could serve the packet, and the collecting convoy
	// repairs the packet's route when it takes the vehicle. Dropping the load
	// here would lose it on every save and reload of a laid-over wagon. A
	// layover convoy that has a real schedule is not a loose-stock holder, so
	// its cargo is still validated against that schedule.
	if (cnv != NULL && cnv->get_state() == convoi_t::LAYOVER
		&& (cnv->get_schedule() == NULL || cnv->get_schedule()->get_count() == 0))
	{
		return;
	}

	// and now check every piece of ware on board,
	// if its target is somewhere on
	// the new schedule, if not -> remove
	//slist_tpl<ware_t> kill_queue;
	vector_tpl<ware_t> kill_queue;
	total_freight = 0;

	for (uint8 i = 0; i < number_of_classes; i++)
	{
		if (!fracht[i].empty()) {
			for(ware_t & tmp : fracht[i]) {
				bool found = false;

				if (  tmp.get_zwischenziel().is_bound()  ) {
					// the original halt exists, but does we still go there?
					for(schedule_entry_t const& i : cnv->get_schedule()->entries) {
						if(  haltestelle_t::get_halt( i.pos, cnv->get_owner()) == tmp.get_zwischenziel()  ) {
							found = true;
							break;
						}
					}
				}
				if(  !found  ) {
					// the target halt may have been joined or there is a closer one now, thus our original target is no longer valid
					const sint32 offset = cnv->get_schedule()->get_current_stop();
					const sint32 max_count = cnv->get_schedule()->entries.get_count();
					for (sint32 j = 0; j < max_count; j++) {
						// try to unload on next stop
						halthandle_t halt = haltestelle_t::get_halt( cnv->get_schedule()->entries[ (i+offset)%max_count ].pos, cnv->get_owner() );
						if(  halt.is_bound()  ) {
							if(  halt->is_enabled(tmp.get_index())  ) {
								// ok, lets change here, since goods are accepted here
								tmp.access_zwischenziel() = halt;
								if (!tmp.get_ziel().is_bound()) {
									// set target, to prevent that unload_cargo drops cargo
									tmp.set_ziel( halt );
								}
								found = true;
								break;
							}
						}
					}
				}

				if(  !found  ) {
					kill_queue.append(tmp);
				}
				else {
					// since we need to point at factory (0,0), we recheck this too
					koord k = tmp.get_zielpos();
					fabrik_t *fab = fabrik_t::get_fab( k );
					tmp.set_zielpos( fab ? fab->get_pos().get_2d() : k );

					total_freight += tmp.menge;
				}
			}

			for(ware_t const& c : kill_queue) {
				fabrik_t::update_transit( c, false );
				fracht[i].remove(c);
				cnv->invalidate_weight_summary();
			}
		}
	}
	prune_through_departures();
	recalculate_sum_weight();
}


void vehicle_t::play_sound() const
{
	if(  desc->get_sound() >= 0  &&  !welt->is_fast_forward()  ) {
		welt->play_sound_area_clipped(get_pos().get_2d(), desc->get_sound(), TRAFFIC_SOUND, get_waytype() );
	}
}


/**
 * Prepare vehicle for new ride.
 * Sets route_index, pos_next, steps_next.
 * If @p recalc is true this sets position and recalculates/resets movement parameters.
 */
void vehicle_t::initialise_journey(uint16 start_route_index, bool recalc)
{
	route_index = start_route_index+1;
	check_for_finish = false;
	use_calc_height = true;

	if(welt->is_within_limits(get_pos().get_2d())) {
		mark_image_dirty( get_image(), 0 );
	}

	route_t const& r = *cnv->get_route();
	if(!recalc) {
		// always set pos_next
		pos_next = r.at(route_index);
		assert(get_pos() == r.at(start_route_index));
	}
	else {
		// set pos_next
		if (route_index < r.get_count()) {
			pos_next = r.at(route_index);
		}
		else {
			// already at end of route
			check_for_finish = true;
		}
		set_pos(r.at(start_route_index));
		// Clear tile/way caches defensively: position changed without enter_tile().
		init_tile_cache(NULL);

		// recalc directions
		previous_direction = direction;
		direction = calc_set_direction( get_pos(), pos_next );

		zoff_start = zoff_end = 0;
		steps = 0;

		// reset lane yielding
		cnv->quit_yielding_lane();

		set_xoff( (dx<0) ? OBJECT_OFFSET_STEPS : -OBJECT_OFFSET_STEPS );
		set_yoff( (dy<0) ? OBJECT_OFFSET_STEPS/2 : -OBJECT_OFFSET_STEPS/2 );

		calc_image();

		if(previous_direction != direction)
		{
			pre_corner_direction.clear();
		}
	}

	if ( ribi_t::is_single(direction) ) {
		steps_next = VEHICLE_STEPS_PER_TILE - 1;
	}
	else {
		steps_next = diagonal_vehicle_steps_per_tile - 1;
	}
}


#ifdef INLINE_OBJ_TYPE
vehicle_t::vehicle_t(typ type, koord3d pos, const vehicle_desc_t* desc, player_t* player) :
	vehicle_base_t(type, pos)
#else
vehicle_t::vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player) :
	vehicle_base_t(pos)
#endif
	, purchase_time(welt->get_current_month())
	, overhaul_time(welt->get_current_month())
	, sum_weight(desc->get_weight())
	, direction_steps(16)
	, hill_up(0)
	, hill_down(0)
	, is_overweight(false)
	, reversed(false)
	, diagonal_costs(0)
	, base_costs(0)
	, last_stopped_tile(koord3d::invalid)
	, speed_limit(speed_unlimited())
	, previous_direction(ribi_t::none)
	, current_friction(get_friction_of_waytype(desc->get_waytype()))
	, route_index(1)
	, total_freight(0)
	, fracht(NULL)
	, through_departures(NULL)
	, desc(desc)
	, cnv(NULL)
	, number_of_classes(desc->get_number_of_classes())
	, leading(false)
	, last(false)
	, smoke(true)
	, check_for_finish(false)
	, has_driven(false)
	, hop_count(0)
	, do_not_overhaul(false)
	, do_not_auto_upgrade(false)
	, is_mothballed(false)
	, second_hand_refundable(false)
	, second_hand_price(0)
	, second_hand_seller_nr(PLAYER_UNOWNED)
	, second_hand_return_depot(koord3d::invalid)
	, last_stop_pos(koord3d::invalid)
	, km_since_new(0u)
	, km_since_last_overhaul(0u)
	, km_since_last_maintenance(0u)
	, last_maintenance_month(welt->get_current_month())
	, last_overhaul_month(0u)
	, active_service_time(0u)
	, ticks_at_last_departure(0ll)
	, loose_recipient_id(0)
	, loose_recipient_flags(0)
{
	set_owner( player );
	current_livery = "default";

	fracht = new slist_tpl<ware_t>[number_of_classes];
	class_reassignments = new uint8[number_of_classes];
	for (uint32 i = 0; i < number_of_classes; i++)
	{
		// Initialise these with default values.
		class_reassignments[i] = i;
	}

	// A vehicle has no schedule at construction, so no first leg is known. It
	// carries no fuel mass until its first depot departure, which loads the first
	// leg when the schedule gives one, or fills to capacity when it does not.
	// Filling here would make every new vehicle carry a full tank into service
	// even when its first leg needs only a fraction of it.
}


#ifdef INLINE_OBJ_TYPE
vehicle_t::vehicle_t(typ type) :
	vehicle_base_t(type)
#else
vehicle_t::vehicle_t() :
	vehicle_base_t()
#endif
	, purchase_time(welt->get_current_month())
	, overhaul_time(welt->get_current_month())
	, sum_weight(10000UL)
	, direction_steps(16)
	, hill_up(0)
	, hill_down(0)
	, is_overweight(false)
	, reversed(false)
	, diagonal_costs(0)
	, base_costs(0)
	, last_stopped_tile(koord3d::invalid)
	, speed_limit(speed_unlimited())
	, previous_direction(ribi_t::none)
	// The descriptor is not known in the default constructor; the loader sets
	// it, and the first hop recomputes the value from the way base.
	, current_friction(0)
	, route_index(1)
	, total_freight(0)
	, fracht(NULL)
	, through_departures(NULL)
	, desc(NULL)
	, cnv(NULL)
	, number_of_classes(0) // This cannot be set substantively here because we do not know the number of classes yet, which is set in desc.
	, leading(false)
	, last(false)
	, smoke(true)
	, check_for_finish(false)
	, has_driven(false)
	, second_hand_refundable(false)
	, second_hand_price(0)
	, second_hand_seller_nr(PLAYER_UNOWNED)
	, second_hand_return_depot(koord3d::invalid)
	, loose_recipient_id(0)
	, loose_recipient_flags(0)
	, hop_count(0)
	, last_stop_pos(koord3d::invalid)
	, active_service_time(0u)
{
	current_livery = "default";

	class_reassignments = NULL;
}

void vehicle_t::set_desc(const vehicle_desc_t* value)
{
	// Used when upgrading vehicles.

	// Empty the vehicle (though it should already be empty).
	// We would otherwise have to check that passengers occupy valid accommodation.
	for (uint8 i = 0; i < number_of_classes; i++)
	{
		if (!fracht[i].empty())
		{
			for (ware_t &tmp : fracht[i]) {
				fabrik_t::update_transit( tmp, false );
			}
			fracht[i].clear();
		}
	}

	clear_through_departures();
	desc = value;
	if (desc != NULL)
	{
		current_friction = get_friction_of_waytype(desc->get_waytype());
	}

	// The new descriptor may declare a smaller tank. Fuel already aboard is kept
	// up to the new capacity and the single live mass is recomputed, so an
	// upgrade never leaves a mass above the new tank and never silently
	// discards fuel that still fits. A mode the new descriptor does not declare
	// has capacity zero and therefore loses its fuel.
	for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
	{
		const uint32 capacity = desc != NULL
			? desc->get_fuel_mass_kg(mode, (uint64)desc->get_tank_capacity(mode) * 1000)
			: 0;
		fuel_mass_kg[mode] = fuel_mass_kg[mode] > capacity ? capacity : fuel_mass_kg[mode];
		fuel_burn_fraction[mode] = 0;
	}
	recalculate_sum_weight();
	if (cnv != NULL)
	{
		cnv->invalidate_weight_summary();
		note_fuel_mass_change();
	}
}


route_t::route_result_t vehicle_t::calc_route(koord3d start, koord3d ziel, sint32 max_speed, bool is_tall, route_t* route)
{
	return route->calc_route(welt, start, ziel, this, max_speed, cnv != NULL ? cnv->get_highest_axle_load() : ((get_sum_weight() + 499) / 1000), is_tall, 0, SINT64_MAX_VALUE, cnv != NULL ? cnv->get_weight_summary().weight / 1000 : get_total_weight());
}

route_t::route_result_t vehicle_t::reroute(const uint16 reroute_index, const koord3d &ziel)
{
	route_t xroute;    // new scheduled route from position at reroute_index to ziel
	route_t *route = cnv ? cnv->get_route() : NULL;
	const bool live = route == NULL;

	route_t::route_result_t done = route ? calc_route(route->at(reroute_index), ziel, speed_to_kmh(cnv->get_min_top_speed()), cnv->has_tall_vehicles(), &xroute) : route_t::no_route;
	if(done == route_t::valid_route && live)
	{
		// convoy replaces existing route starting at reroute_index with found route.
		cnv->update_route(reroute_index, xroute);
	}
	return done;
}

grund_t* vehicle_t::hop_check()
{
	// the leading vehicle will do all the checks
	if(leading) {
		if(check_for_finish) {
			// so we are there yet?
			cnv->ziel_erreicht();
			if(cnv->get_state()==convoi_t::INITIAL) {
				// to avoid crashes with airplanes
				use_calc_height = false;
			}
			return NULL;
		}

		// now check, if we can go here
		grund_t *bd = welt->lookup(pos_next);
		if (bd == NULL)
		{
			// way (weg) not existent (likely destroyed) or no route ...
			cnv->suche_neue_route();
			return NULL;
		}
		if (!cnv->select_traction_mode_for_way(bd->get_weg(get_waytype())) || !check_next_tile(bd) || cnv->get_route()->empty())
		{
			if (cnv->get_state() != convoi_t::OUT_OF_RANGE)
			{
				cnv->suche_neue_route();
			}
			return NULL;
		}

		// If the next tile is the approach partner's rear tile, record the
		// coupling point so that the hop below stops there rather than at the
		// tile end.
		if(leading && cnv && cnv->is_recombination_approach_mover())
		{
			cnv->get_recombination_contact_ground(this);
		}

		// check for one-way sign etc.
		const waytype_t wt = get_waytype();
		if(  air_wt != wt  &&  route_index < cnv->get_route()->get_count()-1  ) {
			uint8 dir;
			const weg_t* way = bd->get_weg(wt);
			if(way && way->has_signal() && (wt == track_wt || wt == tram_wt || wt == narrowgauge_wt || wt == maglev_wt || wt == monorail_wt))
			{
				dir = bd->get_weg_ribi_unmasked(wt);
			}
			else
			{
				dir = get_ribi(bd);
			}
			koord3d nextnext_pos = cnv->get_route()->at(route_index+1);
			if ( nextnext_pos == get_pos() ) {
				// A route that returns to the current tile is a reversal, which is
				// normal at a scheduled stop.
				dbg->warning("vehicle_t::hop_check", "route contains point (%s) twice for %s", nextnext_pos.get_str(), cnv->get_name());
			}
			uint8 new_dir = ribi_type(nextnext_pos - pos_next);
			if((dir&new_dir)==0) {
				// new one way sign here?
				cnv->suche_neue_route();
				return NULL;
			}
			// check for recently built bridges/tunnels or reverse branches (really slows down the game, so we do this only on slopes)
			if(  bd->get_weg_hang()  ) {
				grund_t *from;
				if(  !bd->get_neighbour( from, get_waytype(), ribi_type( get_pos(), pos_next ) )  ) {
					// way likely destroyed or altered => reroute
					cnv->suche_neue_route();
					return NULL;
				}
			}
		}

		sint32 restart_speed = -1;
		// can_enter_tile() berechnet auch die Geschwindigkeit
		// mit der spaeter weitergefahren wird
		// "can_enter_tile() calculates the speed later continued with the" (Babelfish)
		if(cnv->get_checked_tile_this_step() != get_pos() && !can_enter_tile(bd, restart_speed, 0))
		{
			// stop convoi, when the way is not free
			cnv->warten_bis_weg_frei(restart_speed);

			// don't continue
			return NULL;
		}
		// we cache it here, hop() will use it to save calls to karte_t::lookup
		return bd;
	}
	else {
		// this is needed since in convoi_t::vorfahren the flag 'leading' is set to null
		if(check_for_finish) {
			return NULL;
		}
	}
	return welt->lookup(pos_next);
}


bool vehicle_t::can_enter_tile(sint32 &restart_speed, uint8 second_check_count)
{
	cnv->set_checked_tile_this_step(get_pos());
	grund_t *gr = welt->lookup( pos_next );
	if (  gr  ) {
		bool ok = can_enter_tile( gr, restart_speed, second_check_count );
		if (!ok)
		{
			cnv->set_checked_tile_this_step(koord3d::invalid);
		}
		return ok;
	}
	else {
		if(  !second_check_count  ) {
			cnv->suche_neue_route();
		}
		cnv->set_checked_tile_this_step(koord3d::invalid);
		return false;
	}
}


void vehicle_t::leave_tile()
{
	vehicle_base_t::leave_tile();
#ifndef DEBUG_ROUTES
	if(last  &&  minimap_t::get_instance()->is_visible) {
			minimap_t::get_instance()->calc_map_pixel(get_pos().get_2d());
	}
#endif
}


/** this routine add a vehicle to a tile and will insert it in the correct sort order to prevent overlaps
 */
void vehicle_t::enter_tile(grund_t* gr)
{
	vehicle_base_t::enter_tile(gr);

	if(leading  &&  minimap_t::get_instance()->is_visible  ) {
		minimap_t::get_instance()->calc_map_pixel( get_pos().get_2d() );
	}
}

void vehicle_t::reposition_vehicle(grund_t* gr)
{
	leave_tile();
	set_pos(gr->get_pos());
	enter_tile(gr);
	calc_image();
	gr->set_all_obj_dirty();
	if (cnv)	{
		cnv->must_recalc_data();
	}
	calc_drag_coefficient(gr);
}


void vehicle_t::set_layout_position(const koord3d &pos, uint8 new_steps, ribi_t::ribi new_direction)
{
	grund_t *const gr = welt->lookup(pos);
	if (!gr)
	{
		return;
	}
	leave_tile();
	set_pos(pos);
	steps = new_steps;
	direction = new_direction;
	enter_tile(gr);
	calc_image();
	calc_height(gr);
	gr->set_all_obj_dirty();
	if (cnv)
	{
		cnv->must_recalc_data();
	}
	calc_drag_coefficient(gr);
}


void vehicle_t::hop(grund_t* gr)
{
	//const grund_t *gr_prev = get_grund();
	const weg_t * weg_prev = get_weg();

	leave_tile();

	pos_prev = get_pos();
	set_pos( pos_next );  // next field
	if(route_index<cnv->get_route()->get_count()-1) {
		route_index ++;
		pos_next = cnv->get_route()->at(route_index);
	}
	else {
		route_index ++;
		check_for_finish = true;
	}
	previous_direction = direction;

	// check if arrived at waypoint, and update schedule to next destination
	// route search through the waypoint is already complete
	if(  get_pos()==cnv->get_schedule_target()  ) {
		if(  route_index >= cnv->get_route()->get_count()  ) {
			// we end up here after loading a game or when a waypoint is reached which crosses next itself
			cnv->set_schedule_target( koord3d::invalid );
		}
		else if(welt->lookup(cnv->get_route()->at(route_index))->get_halt() != welt->lookup(cnv->get_route()->at(cnv->get_route()->get_count() - 1))->get_halt())
		{
			cnv->get_schedule()->advance();
			const koord3d ziel = cnv->get_schedule()->get_current_entry().pos;
			cnv->set_schedule_target( cnv->is_waypoint(ziel) ? ziel : koord3d::invalid );
		}
	}

	// this is a required hack for aircrafts! Aircrafts can turn on a single square, and this confuses the previous calculation!
	if(!check_for_finish  &&  pos_prev==pos_next) {
		direction = calc_set_direction( get_pos(), pos_next);
		steps_next = 0;
	}
	else {
		if(  pos_next!=get_pos()  ) {
			direction = calc_set_direction( pos_prev, pos_next );
		}
//		else if(  (  check_for_finish  &&  welt->lookup(pos_next)  &&  ribi_t::is_straight(welt->lookup(pos_next)->get_weg_ribi_unmasked(get_waytype()))  )  ||  welt->lookup(pos_next)->is_halt())
		else
		{
			grund_t* gr_next = welt->lookup(pos_next);
			if ( gr_next && ( ( check_for_finish && ribi_t::is_straight(gr_next->get_weg_ribi_unmasked(get_waytype())) ) || gr_next->is_halt()) )
				// allow diagonal stops at waypoints on diagonal tracks but avoid them on halts and at straight tracks...
				direction = calc_set_direction( pos_prev, pos_next );
		}
	}

	// change image if direction changes
	if (previous_direction != direction) {
		calc_image();
	}

	enter_tile(gr);
	weg_t *weg = get_weg();
	if(  weg  ) {
		//const grund_t *gr_prev = welt->lookup(pos_prev);
		//const weg_t * weg_prev = gr_prev != NULL ? gr_prev->get_weg(get_waytype()) : NULL;

		if (weg_prev && weg_prev->get_desc()->get_styp() == type_runway && weg->get_desc()->get_styp() != type_runway)
		{
			unreserve_runway();
		}

		// Calculating the speed limit on the fly has the advantage of using up to date data - but there is no algorithm for taking into account the number of tiles of a bridge and thus the bridge weight limit using this mehtod.
		//speed_limit = calc_speed_limit(weg, weg_prev, &pre_corner_direction, direction, previous_direction);
		if (get_route_index() < cnv->get_route_infos().get_count())
		{
			speed_limit = cnv->get_route_infos().get_element(get_route_index()).speed_limit;
		}
		else
		{
			// This does not take into account bridge length (assuming any bridge to be infinitely long)
			speed_limit = calc_speed_limit(weg, weg_prev, &pre_corner_direction, cnv->get_tile_length(), direction, previous_direction);
		}

		// Weight limit needed for GUI flag
		const uint32 max_axle_load = weg->get_max_axle_load() > 0 ? weg->get_max_axle_load() : 1;
		const uint32 bridge_weight_limit = weg->get_bridge_weight_limit() > 0 ? weg->get_bridge_weight_limit() : 1;
		// Necessary to prevent division by zero exceptions if
		// weight limit is set to 0 in the file.

		// This is just used for the GUI display, so only set to true if the weight limit is set to enforce by speed restriction.
		is_overweight = ((cnv->get_highest_axle_load() > max_axle_load || cnv->get_weight_summary().weight / 1000 > bridge_weight_limit) && (welt->get_settings().get_enforce_weight_limits() == 1 || welt->get_settings().get_enforce_weight_limits() == 3));
		if (is_overweight && bridge_weight_limit)
		{
			// This may be triggered incorrectly if the convoy is longer than the bridge and the part of the convoy that can fit onto the bridge at any one time is not overweight. Check for this.
			const sint32 calced_speed_limit = calc_speed_limit(weg, weg_prev, &pre_corner_direction, cnv->get_tile_length(), direction, previous_direction);
			if (speed_limit > calced_speed_limit || calced_speed_limit > calc_speed_limit(weg, weg_prev, &pre_corner_direction, 1, direction, previous_direction))
			{
				is_overweight = false;
			}
		}

		if(weg->is_crossing())
		{
			crossing_t *crossing = gr->find<crossing_t>(2);
			if (crossing)
				crossing->add_to_crossing(this);
		}
	}
	else
	{
		speed_limit = speed_unlimited();
	}

	if(  check_for_finish  &  leading && (direction==ribi_t::north  || direction==ribi_t::west))
	{
		steps_next = (steps_next/2)+1;
	}

	if (check_for_finish && leading && cnv)
	{
		// The coupling point is inside the shared contact tile, so stop the
		// vehicle there instead of at the tile end (and instead of the
		// half-tile terminal correction above).
		const sint16 contact_steps = cnv->take_recombination_contact_steps();
		if (contact_steps > 0)
		{
			steps_next = (uint8)contact_steps;
		}
	}

	// speedlimit may have changed
	cnv->must_recalc_data();

	calc_drag_coefficient(gr);
	if(weg)
	{
		weg->wear_way(desc->get_way_wear_factor());
	}
	hop_count ++;
	gr->set_all_obj_dirty();
}

uint32 vehicle_t::get_bridge_load(uint32 bridge_tiles) const
{
	const uint32 total_weight = cnv->get_weight_summary().weight / 1000;
	uint32 adjusted_convoy_weight = cnv->get_tile_length() == 0 ? total_weight : (total_weight * max(bridge_tiles - 2, 1)) / cnv->get_tile_length();
	return min(adjusted_convoy_weight, total_weight);
}


uint8 vehicle_t::get_overweight_speed_divisor(const weg_t *w, uint32 bridge_tiles) const
{
	const uint32 max_axle_load = w->get_max_axle_load();
	const uint32 bridge_weight_limit = w->get_bridge_weight_limit();
	const uint32 highest_axle_load = cnv->get_highest_axle_load();
	const uint32 bridge_load = get_bridge_load(bridge_tiles);
	if (highest_axle_load > max_axle_load || bridge_load > bridge_weight_limit)
	{
		if ((max_axle_load != 0 && (highest_axle_load * 100) / max_axle_load <= 110) && (bridge_weight_limit != 0 && (bridge_load * 100) / bridge_weight_limit <= 110))
		{
			// Overweight by up to 10% - reduce speed limit to a third.
			return 3;
		}
		// Overweight by more than 10%, or a zero limit - a tenth.
		return 10;
	}
	return 1;
}


/* Calculates the modified speed limit of the current way,
 * taking into account the curve and weight limit.
 * @author: jamespetts/Bernd Gabriel
 */
sint32 vehicle_t::calc_speed_limit(const weg_t *w, const weg_t *weg_previous, fixed_list_tpl<sint16, 192>* cornering_data, uint32 bridge_tiles, ribi_t::ribi current_direction, ribi_t::ribi previous_direction)
{
	if (weg_previous)
	{
		cornering_data->add_to_tail(get_direction_degrees(ribi_t::get_dir(previous_direction)));
	}
	if(w == NULL)
	{
		return speed_limit;
	}
	const bool is_corner = current_direction != previous_direction;
	const bool is_slope = welt->lookup(w->get_pos())->get_weg_hang() != slope_t::flat;
	const bool slope_specific_speed = w->get_desc()->get_topspeed_gradient_1() < w->get_desc()->get_topspeed() || w->get_desc()->get_topspeed_gradient_2() < w->get_desc()->get_topspeed();

	const bool is_tilting = desc->get_tilting();
	const bool using_electric = cnv != NULL ? cnv->is_using_electric_power() : desc->get_engine_type() == vehicle_desc_t::electric;
	const sint32 base_limit = desc->get_override_way_speed() && !(slope_specific_speed && is_slope) ? SINT32_MAX_VALUE : kmh_to_speed(w->get_max_speed(using_electric));
	sint32 overweight_speed_limit = base_limit;
	sint32 corner_speed_limit = base_limit;
	sint32 new_limit = base_limit;

	// Reduce speed for overweight vehicles. The divisor comes from
	// get_overweight_speed_divisor so the schedule window's leg
	// compatibility display grades with the same rule.
	if (welt->get_settings().get_enforce_weight_limits() == 1 || welt->get_settings().get_enforce_weight_limits() == 3)
	{
		overweight_speed_limit = base_limit / get_overweight_speed_divisor(w, bridge_tiles);
	}

	waytype_t waytype = cnv->get_schedule()->get_waytype();

	if(!is_corner || direction_steps == 0 || waytype == air_wt)
	{
		// If we are not counting corners, do not attempt to calculate their speed limit.
		return overweight_speed_limit;
	}
	else
	{
		// Curve radius computed: only by the time that a 90 or
		// greter degree bend, or a pair of 45 degree bends is
		// found can an accurate radius be computed.

		sint16 direction_difference = 0;
		const sint16 direction = get_direction_degrees(ribi_t::get_dir(current_direction));
		uint16 tmp;

		sint32 counter = 0;
		sint32 steps_to_second_45 = 0;
		sint32 steps_to_90 = 0;
		sint32 steps_to_135 = 0;
		sint32 steps_to_180 = 0;
		const uint16 meters_per_tile = welt->get_settings().get_meters_per_tile();
		int direction_changes = 0;
		sint16 previous_direction = direction;
		for(int i = cornering_data->get_count() - 1; i >= 0 && counter <= direction_steps; i --)
		{
			counter ++;
			if(previous_direction != cornering_data->get_element(i))
			{
				// For detecting pairs of 45 degree corners
				direction_changes ++;
				if(direction_changes == 2)
				{
					steps_to_second_45 = counter;
				}
			}
			previous_direction = cornering_data->get_element(i);
			tmp = vehicle_t::compare_directions(direction, cornering_data->get_element(i));
			if(tmp > direction_difference)
			{
				direction_difference = tmp;
				switch(direction_difference)
				{
					case 90:
						steps_to_90 = counter;
						break;
					case 135:
						steps_to_135 = counter;
						break;
					case 180:
						steps_to_180 = counter;
						break;
					default:
						break;
				}
			}
		}

		// Calculate the radius on the basis of the most severe curve detected.
		int radius = 0;
		sint32 corner_limit_kmh = SINT32_MAX_VALUE;

		// This is the maximum lateral force, denominated in fractions of G.
		// If the number is 10, the maximum allowed lateral force is 1/10th or 0.1G.
		const sint32 corner_force_divider = welt->get_settings().get_corner_force_divider(waytype);

		if(steps_to_180)
		{
			// A 180 degree curve can be made in a minimum of 4 tiles and will have a minimum radius of half the meters_per_tile value
			// The steps_to_x values are the *manhattan* distance, which is exactly twice the actual radius. Thus, halve this here.
			steps_to_180 = max(1, steps_to_180 / 2);

			radius = (steps_to_180 * meters_per_tile) / 2;
			// See here for formula: https://books.google.co.uk/books?id=NbYqQSQcE2MC&pg=PA30&lpg=PA30&dq=curve+radius+speed+limit+formula+rail&source=imglist&ots=mbfC3lCnX4&sig=qClyuNSarnvL-zgOj4HlTVgYOr8&hl=en&sa=X&ei=sBGwVOSGHMyBU4mHgNAC&ved=0CCYQ6AEwATgK#v=onepage&q=curve%20radius%20speed%20limit%20formula%20rail&f=false
			corner_limit_kmh = sqrt_i32((87 * radius) / corner_force_divider);
		}

		if(steps_to_135)
		{
			// A 135 degree curve can be made in a minimum of 4 tiles and will have a minimum radius of 2/3rds the meters_per_tile value
			// The steps_to_x values are the *manhattan* distance, which is exactly twice the actual radius.
			// This was formerly halved, but then multiplied by 2 again, which was redundant, so remove both instead.

			radius = (steps_to_135 * meters_per_tile) / 3;
			corner_limit_kmh = min(corner_limit_kmh, sqrt_i32((87 * radius) / corner_force_divider));
		}

		if(steps_to_90)
		{
			// A 90 degree curve can be made in a minimum of 3 tiles and will have a minimum radius of the meters_per_tile value
			// The steps_to_x values are the *manhattan* distance, which is exactly twice the actual radius. Thus, halve this here.
			radius = (steps_to_90 * meters_per_tile) / 2;

			corner_limit_kmh = min(corner_limit_kmh, sqrt_i32((87 * radius) / corner_force_divider));
		}

		if(steps_to_second_45 && !steps_to_90)
		{
			// Go here only if this is a pair of *self-correcting* 45 degree turns, not a pair
			// that between them add up to 90 degrees, the algorithm for which is above.
			uint32 assumed_radius = welt->get_settings().get_assumed_curve_radius_45_degrees();

			// If assumed_radius == 0, then do not impose any speed limit for 45 degree turns alone.
			if(assumed_radius > 0)
			{
				// A pair of self-correcting 45 degree corners can be made in a minimum of 4 tiles and will have a minimum radius of twice the meters per tile value
				// However, this is too harsh for most uses, so set the assumed radius as the minimum here.
				// There is no need to divide steos_to_second_45 by 2 only to multiply it by 2 again.
				radius = max(assumed_radius, (steps_to_second_45 * meters_per_tile));

				corner_limit_kmh = min(corner_limit_kmh, sqrt_i32((87 * radius) / corner_force_divider));
			}
		}

		if(radius > 0)
		{
			const int tilting_min_radius_effect = welt->get_settings().get_tilting_min_radius_effect();

			sint32 corner_limit = kmh_to_speed(corner_limit_kmh);

			// Adjust for tilting.
			// Tilting only makes a difference to reasonably wide corners.
			if(is_tilting && radius > tilting_min_radius_effect)
			{
				// Tilting trains can take corners faster
				corner_limit = (corner_limit * 130) / 100;
			}

			// Now apply the adjusted corner limit
			if (direction_difference > 0)
			{
				corner_speed_limit = min(base_limit, corner_limit);
			}
		}
	}

	// Overweight penalty not to be made cumulative to cornering penalty
	if(corner_speed_limit < overweight_speed_limit)
	{
		new_limit = corner_speed_limit;
	}
	else
	{
		new_limit = overweight_speed_limit;
	}

	sint8 trim_size = cornering_data->get_count() - direction_steps;
	cornering_data->trim_from_head((trim_size >= 0) ? trim_size : 0);

	//Speed limit must never be 0.
	return max(kmh_to_speed(1), new_limit);
}

/** gets the waytype specific friction on straight flat way.
 * extracted from vehicle_t::calc_drag_coefficient()
 */
sint16 get_friction_of_waytype(waytype_t waytype)
{
	switch(waytype)
	{
		case road_wt:
			return 4;
		default:
			return 1;
	}
}


/** calculates the current friction coefficient based on the current track
 * flat, slope, (curve)...
 */
void vehicle_t::calc_drag_coefficient(const grund_t *gr) //,const int h_alt, const int h_neu)
{

	if(gr == NULL)
	{
		return;
	}

	const waytype_t waytype = get_waytype();
	const sint16 base_friction = get_friction_of_waytype(waytype);
	//current_friction = base_friction;

	// Old method - not realistic. Now uses modified speed limit. Preserved optionally.
	// curve: higher friction
	if(previous_direction != direction)
	{
		//The level (if any) of additional friction to apply around corners.
		const uint8 curve_friction_factor = welt->get_settings().get_curve_friction_factor(waytype);
		current_friction += curve_friction_factor;
	}

	// or a hill?
	// Cumulative drag for hills: @author: jamespetts
	// See here for an explanation of the additional resistance
	// from hills: https://en.wikibooks.org/wiki/Fundamentals_of_Transportation/Grade
	const slope_t::type hang = gr->get_weg_hang();
	if(  hang != slope_t::flat  ) {
		// Bernd Gabriel, Nov, 30 2009: at least 1 partial direction must match for uphill (op '&'), but not the
		// complete direction. The hill might begin in a curve and then '==' accidently accelerates the vehicle.
		const uint slope_height = is_one_high(hang) ? 1 : 2;
		if(ribi_type(hang) & direction)
		{
			// Uphill

			//  HACK: For some reason yet to be discerned, some road vehicles struggled with hills to the extent of
			// stalling (reverting to the minimum speed of 1km/h). Until we find out where the problem ultimately lies,
			// assume that hills are less teep for road vehicles as for anything else.
			const sint16 abf_1 = get_waytype() == road_wt ? 18 : 40;
			const sint16 abf_2 = get_waytype() == road_wt ? 35 : 80;

			const sint16 acf_1 = get_waytype() == road_wt ? 10 : 23;
			const sint16 acf_2 = get_waytype() == road_wt ? 19 : 47;

			const sint16 additional_base_friction = slope_height == 1 ? abf_1 : abf_2;
			const sint16 additional_current_friction = slope_height == 1 ? acf_1 : acf_2;
			current_friction = min(base_friction + additional_base_friction, current_friction + additional_current_friction);
		}
		else
		{
			// Downhill
			const sint16 subtractional_base_friction = slope_height == 1 ? 24 : 48;
			const sint16 subtractional_current_friction = slope_height == 1 ? 14 : 28;
			current_friction = max(base_friction - subtractional_base_friction, current_friction - subtractional_current_friction);
		}
	}
	else
	{
		current_friction = max(base_friction, current_friction - 13);
	}
}

vehicle_t::direction_degrees vehicle_t::get_direction_degrees(ribi_t::dir direction) const
{
	switch(direction)
	{
	case ribi_t::dir_north :
		return vehicle_t::North;
	case ribi_t::dir_northeast :
		return vehicle_t::Northeast;
	case ribi_t::dir_east :
		return vehicle_t::East;
	case ribi_t::dir_southeast :
		return vehicle_t::Southeast;
	case ribi_t::dir_south :
		return vehicle_t::South;
	case ribi_t::dir_southwest :
		return vehicle_t::Southwest;
	case ribi_t::dir_west :
		return vehicle_t::West;
	case ribi_t::dir_northwest :
		return vehicle_t::Northwest;
	default:
		return vehicle_t::North;
	};
	return vehicle_t::North;
}

void vehicle_t::make_smoke() const
{
	const vehicle_desc_t::engine_t active_mode = cnv != NULL ? cnv->get_traction_mode() : desc->get_engine_type();
	// does it smoke at all? Two per-vehicle tests, because one vehicle's
	// traction can differ from the rest of the consist even though the
	// consist runs one active traction mode. First, the active mode must be
	// a traction type that burns fuel in the vehicle: electric, battery,
	// fuel cell, hydrogen and sail produce no exhaust, whatever smoke image
	// the descriptor declares for its combustion modes. Second, this
	// vehicle must itself drive in the active mode: a vehicle with no
	// powered mode of that traction type contributes no tractive effort and
	// books no fuel, so it emits no smoke even when the rest of the consist
	// runs on a combustion traction type.
	if (!vehicle_desc_t::produces_exhaust(active_mode)
		|| !desc->is_consumable_traction_mode(desc->get_mode_index(active_mode)))
	{
		return;
	}
	if(  smoke  &&  desc->get_smoke()  &&  cnv != NULL  &&  cnv->has_moved_since_smoke()  ) {
		// A steam engine emits smoke continuously while the convoy is moving.
		// Every other combustion engine emits smoke only while the convoy is
		// accelerating.
		if(  active_mode == vehicle_desc_t::steam  ||  cnv->is_accelerating()  ) {
			grund_t* const gr = welt->lookup( get_pos() );
			if(  gr  ) {
				wolke_t* const abgas = new wolke_t( get_pos(),
					get_xoff() + ((dx * (sint16)((uint16)steps * OBJECT_OFFSET_STEPS)) >> VEHICLE_STEPS_PER_TILE_SHIFT),
					get_yoff() + ((dy * (sint16)((uint16)steps * OBJECT_OFFSET_STEPS)) >> VEHICLE_STEPS_PER_TILE_SHIFT) + get_hoff(), desc->get_smoke() );
				if(  !gr->obj_add( abgas )  ) {
					abgas->set_flag( obj_t::not_on_map );
					delete abgas;
				}
				else {
					welt->sync_way_eyecandy.add( abgas );
				}
			}
		}
	}
}

const char *vehicle_t::get_cargo_mass() const
{
	return get_cargo_type()->get_mass();
}


/**
 * Calculate transported cargo total weight in KG
 */
uint32 vehicle_t::get_cargo_weight() const
{
	uint32 weight = 0;

	for (uint8 i = 0; i < number_of_classes; i++)
	{
		for(ware_t const& c : fracht[i]) {
			weight += c.menge * c.get_desc()->get_weight_per_unit();
		}
	}
	return weight;
}


/**
 * Delete all vehicle load
 */
void vehicle_t::discard_cargo()
{
	for (uint8 i = 0; i < number_of_classes; i++)
	{
		for(ware_t w : fracht[i] ) {
			fabrik_t::update_transit( w, false );
		}
		fracht[i].clear();
	}
	clear_through_departures();
	recalculate_sum_weight();
}

uint16 vehicle_t::load_cargo(halthandle_t halt, bool overcrowd, bool *skip_convois, bool *skip_vehicles, bool use_lower_classes, sint64 *earliest_arrival)
{
	const uint16 start_freight = total_freight;
	if (earliest_arrival)
	{
		*earliest_arrival = -1;
	}
	if (halt.is_bound() && total_freight == 0)
	{
		// An empty vehicle cannot have a live through journey: the records
		// would refer to cargo that is no longer aboard.
		clear_through_departures();
	}
	if(halt.is_bound() && halt->gibt_ab(desc->get_freight_type()))
	{
		*skip_convois = load_freight_internal(halt, overcrowd, skip_vehicles, use_lower_classes, earliest_arrival);
	}
	else if(desc->get_total_capacity() > 0)
	{
		*skip_convois = true; // don't try to load anymore from a stop that can't supply
	}
	sum_weight = get_cargo_weight() + desc->get_weight() + get_fuel_mass_kg();
	calc_image();
	return total_freight - start_freight;
}

void vehicle_t::calc_image()
{
	const goods_desc_t* gd;
	bool empty = true;
	for (uint8 i = 0; i < number_of_classes; i++)
	{
		if (!fracht[i].empty())
		{
			gd = fracht[i].front().get_desc();
			empty = false;
			break;
		}
	}

	image_id old_image=get_image();
	if (empty)
	{
		set_image(desc->get_image_id(ribi_t::get_dir(get_direction_of_travel()), NULL, current_livery.c_str()));
	}
	else
	{
		set_image(desc->get_image_id(ribi_t::get_dir(get_direction_of_travel()), gd, current_livery.c_str()));
	}
	if(old_image!=get_image()) {
		set_flag(obj_t::dirty);
	}
}

image_id vehicle_t::get_loaded_image() const
{
	const goods_desc_t* gd;
	bool empty = true;
	for (uint8 i = 0; i < number_of_classes; i++)
	{
		if (!fracht[i].empty())
		{
			gd = fracht[i].front().get_desc();
			empty = false;
			break;
		}
	}
	if (reversed)
	{
		return desc->get_image_id(ribi_t::dir_north, empty ? goods_manager_t::none : gd, current_livery.c_str());
	}
	else
	{
		return desc->get_image_id(ribi_t::dir_south, empty ? goods_manager_t::none : gd, current_livery.c_str());
	}
}


// true, if this vehicle did not moved for some time
bool vehicle_t::is_stuck()
{
	return cnv==NULL  ||  cnv->is_waiting();
}

void vehicle_t::update_bookkeeping(uint32 steps)
{
	// Only the first vehicle in a convoy does this,
	// or else there is double counting.
	// NOTE: increment_odometer() also adds running costs for *all* vehicles in the convoy.
	if (leading) cnv->increment_odometer(steps);
	if (desc->get_traction_type() != 0)
	{
		consume_fuel(steps);
	}
}

ribi_t::ribi vehicle_t::get_direction_of_travel() const
{
	ribi_t::ribi dir = get_direction();
	if(reversed)
	{
		switch(dir)
		{
		case ribi_t::north:
			dir = ribi_t::south;
			break;

		case ribi_t::east:
			dir = ribi_t::west;
			break;

		case ribi_t::northeast:
			dir = ribi_t::southwest;
			break;

		case ribi_t::south:
			dir = ribi_t::north;
			break;

		case ribi_t::southeast:
			dir = ribi_t::northwest;
			break;

		case ribi_t::west:
			dir = ribi_t::east;
			break;

		case ribi_t::northwest:
			dir = ribi_t::southeast;
			break;

		case ribi_t::southwest:
			dir = ribi_t::northeast;
			break;
		};
	}
	return dir;
}

void vehicle_t::set_reversed(bool value)
{
	if(desc->is_bidirectional())
	{
		reversed = value;
	}
}

uint16 vehicle_t::get_total_cargo_by_class(uint8 a_class) const
{
	uint16 carried = 0;
	if (a_class >= number_of_classes)
	{
		return 0;
	}

	for (ware_t const& ware : fracht[a_class]) {
		carried += ware.menge;
	}

	return carried;
}

uint8 vehicle_t::get_reassigned_class(uint8 a_class) const
{
	return class_reassignments[a_class];
}


uint8 vehicle_t::get_number_of_fare_classes() const
{
	uint8 fare_classes = 0;
	for (uint8 i = 0; i < number_of_classes; i++) {
		if (get_fare_capacity(i)) {
			fare_classes++;
		}
	}
	if (!fare_classes && desc->get_overcrowded_capacity()) {
		fare_classes++;
	}
	return fare_classes;
}

uint16 vehicle_t::get_overcrowded_capacity(uint8 g_class) const
{
	if (g_class >= number_of_classes)
	{
		return 0;
	}
	// The overcrowded capacity class is the lowest fare class of this vehicle.
	uint8 lowest_fare_class = 0;
	for (uint8 i = 0; i < number_of_classes; i++) {
		if (get_fare_capacity(i) > 0) {
			lowest_fare_class = i;
			break;
		}
	}
	if (g_class != lowest_fare_class) return 0;

	return desc->get_overcrowded_capacity();
}

uint16 vehicle_t::get_overcrowding(uint8 g_class) const
{
	if (g_class >= number_of_classes)
	{
		return 0;
	}
	// The overcrowded capacity class is the lowest fare class of this vehicle.
	uint8 lowest_fare_class = 0;
	// Passengers are placed in each accommodation, so the lowest accommodation must be referenced. - fracht[a_class]
	uint8 lowest_accommodation_class = 0;
	for (uint8 i = 0; i < number_of_classes; i++) {
		if (get_fare_capacity(i) > 0 && !lowest_fare_class) {
			lowest_fare_class = i;
		}
		if (get_accommodation_capacity(i) > 0 && !lowest_accommodation_class) {
			lowest_accommodation_class = i;
		}
		if (lowest_fare_class && lowest_accommodation_class) break;
	}
	if (g_class != lowest_fare_class) return 0;

	const uint16 carried = get_total_cargo_by_class(lowest_accommodation_class);
	const uint16 capacity = get_fare_capacity(g_class); // Do not count a vehicle as overcrowded if the higher class passengers can travel in lower class accommodation and still get a seat.

	return carried - capacity > 0 ? carried - capacity : 0;
}

uint16 vehicle_t::get_accommodation_capacity(uint8 a_class, bool include_lower_classes) const
{
	if (!include_lower_classes) {
		return desc->get_capacity(a_class);
	}

	uint16 cap = 0;
	for (uint i=0; i <= a_class; i++)
	{
		cap += desc->get_capacity(i);
	}
	return cap;
}

const ware_t *vehicle_t::get_cargo_at(uint8 a_class, uint32 position) const
{
	if (a_class >= number_of_classes)
	{
		return nullptr;
	}
	uint32 index = 0;
	for (const ware_t &w : fracht[a_class])
	{
		if (index++ == position)
		{
			return &w;
		}
	}
	return nullptr;
}

bool vehicle_t::move_cargo_to(vehicle_t *destination, uint8 a_class, uint32 position)
{
	if (!destination || a_class >= number_of_classes)
	{
		return false;
	}
	uint32 index = 0;
	for (slist_tpl<ware_t>::iterator it = fracht[a_class].begin(); it != fracht[a_class].end(); ++it, ++index)
	{
		if (index != position)
		{
			continue;
		}
		const ware_t packet = *it;
		const uint8 destination_class = destination->find_accommodation_for_packet(packet);
		if (destination_class == 255)
		{
			return false;
		}
		const uint16 halt_id = packet.get_last_transfer().get_id();
		const sint64 arrival_time = packet.arrival_time;
		fracht[a_class].erase(it);
		total_freight -= packet.menge;
		sum_weight -= packet.menge * packet.get_desc()->get_weight_per_unit();
		destination->fracht[destination_class].append(packet);
		destination->total_freight += packet.menge;
		destination->sum_weight += packet.menge * packet.get_desc()->get_weight_per_unit();
		destination->copy_through_departure_from(this, halt_id, arrival_time);
		if (cnv)
		{
			cnv->invalidate_weight_summary();
		}
		if (destination->cnv)
		{
			destination->cnv->invalidate_weight_summary();
		}
		calc_image();
		destination->calc_image();
		return true;
	}
	return false;
}

uint8 vehicle_t::find_accommodation_for_packet(const ware_t &packet) const
{
	if (number_of_classes == 0 || packet.get_class() >= number_of_classes)
	{
		return 255;
	}

	const uint8 packet_class = packet.get_class();
	// Use the packet's own class or a lower class that still has a seat.
	for (int c = (int)packet_class; c >= 0; c--)
	{
		const uint16 capacity = get_accommodation_capacity((uint8)c);
		if (capacity == 0)
		{
			continue;
		}
		uint32 load = 0;
		for (const ware_t &w : fracht[c])
		{
			load += w.menge;
		}
		if (load + packet.menge <= capacity)
		{
			return (uint8)c;
		}
	}

	// Standing room is available only in the lowest accommodation class.
	for (uint8 c = 0; c < number_of_classes; c++)
	{
		if (get_accommodation_capacity(c) == 0)
		{
			continue;
		}
		const uint16 standing = get_overcrowded_capacity(packet_class);
		if (standing > 0)
		{
			uint32 load = 0;
			for (const ware_t &w : fracht[c])
			{
				load += w.menge;
			}
			if (load + packet.menge <= get_accommodation_capacity(c) + standing)
			{
				return c;
			}
		}
		break;
	}
	return 255;
}

uint16 vehicle_t::get_fare_capacity(uint8 fare_class, bool include_lower_classes) const
{
	// Take into account class reassignments.
	uint16 cap = 0;
	for (uint8 i = 0; i < desc->get_number_of_classes(); i++)
	{
		if (class_reassignments[i] == fare_class || (include_lower_classes && class_reassignments[i] < fare_class))
		{
			cap += desc->get_capacity(i);
		}
	}

	return cap;
}

uint8 vehicle_t::get_min_class() const
{
	if (get_cargo_type() == goods_manager_t::passengers || get_cargo_type() == goods_manager_t::mail)
	{
		uint8 min_class = get_cargo_type() == goods_manager_t::passengers ? goods_manager_t::passengers->get_number_of_classes() : goods_manager_t::mail->get_number_of_classes();

		for (uint8 i = 0; i < desc->get_number_of_classes(); i++)
		{
			if (class_reassignments[i] < min_class)
			{
				min_class = class_reassignments[i];
			}
		}

		return min_class;
	}
	else
	{
		return 0;
	}
}

uint8 vehicle_t::get_effective_fare_class(uint8 g_class) const
{
	uint8 effective_class = 255;
	for (uint8 i = 0; i < number_of_classes; i++)
	{
		if (class_reassignments[i] <= g_class
			&& get_accommodation_capacity(i) > 0
			&& (effective_class == 255 || class_reassignments[i] > effective_class))
		{
			effective_class = class_reassignments[i];
		}
	}
	return effective_class;
}


uint16 vehicle_t::get_maximum_comfortable_journey(uint8 g_class, uint8 catering_level) const
{
	const uint8 effective_class = get_effective_fare_class(g_class);
	if (effective_class == 255)
	{
		return 0;
	}

	uint32 comfort_sum = 0;
	uint32 capacity_this_class = 0;

	if (desc->get_self_contained_catering())
	{
		catering_level = max(catering_level, desc->get_catering_level());
	}

	for (uint8 i = 0; i < number_of_classes; i++)
	{
		if (class_reassignments[i] == effective_class)
		{
			comfort_sum += (uint32)desc->get_adjusted_maximum_comfortable_journey(catering_level, i) * get_accommodation_capacity(i);
			capacity_this_class += get_accommodation_capacity(i);
		}
	}

	if (comfort_sum == 0 || capacity_this_class == 0)
	{
		return 0;
	}

	const uint16 base_comfort = (uint16)(comfort_sum / capacity_this_class);

	if (total_freight <= capacity_this_class)
	{
		return base_comfort;
	}

	uint16 passenger_count = 0;
	for (uint8 i = 0; i < number_of_classes; i++)
	{
		if (class_reassignments[i] == effective_class)
		{
			for (ware_t const &ware : fracht[i])
			{
				if (ware.is_passenger())
				{
					passenger_count += ware.menge;
				}
			}
		}
	}

	const uint16 total_seated_passengers = min(passenger_count, (uint16)capacity_this_class);
	const uint16 total_standing_passengers = passenger_count > total_seated_passengers ? passenger_count - total_seated_passengers : 0;
	if (total_standing_passengers == 0)
	{
		return base_comfort;
	}

	const uint16 standing_comfort = welt->get_settings().max_comfortable_journey_overcrowded;
	return (uint16)(((uint32)total_seated_passengers * base_comfort + (uint32)total_standing_passengers * standing_comfort) / passenger_count);
}

uint16 vehicle_t::get_maximum_tolerable_journey(uint8 g_class, uint8 catering_level) const
{
	const uint8 effective_class = get_effective_fare_class(g_class);
	if (effective_class == 255)
	{
		return 0;
	}

	uint32 comfort_sum = 0;
	uint32 capacity_this_class = 0;

	if (desc->get_self_contained_catering())
	{
		catering_level = max(catering_level, desc->get_catering_level());
	}

	for (uint8 i = 0; i < number_of_classes; i++)
	{
		if (class_reassignments[i] == effective_class)
		{
			comfort_sum += (uint32)desc->get_adjusted_maximum_tolerable_journey(catering_level, i) * get_accommodation_capacity(i);
			capacity_this_class += get_accommodation_capacity(i);
		}
	}

	return capacity_this_class == 0 ? 0 : (uint16)(comfort_sum / capacity_this_class);
}

uint16 vehicle_t::get_mean_maximum_comfortable_journey(uint8 catering_level) const
{
	uint32 comfort_sum = 0;
	uint32 passenger_seating = 0;
	const uint8 number_of_passenger_classes = get_cargo_type()->get_number_of_classes();

	for (uint8 i = 0; i < number_of_passenger_classes; i++)
	{
		const uint16 capacity = get_fare_capacity(i);
		comfort_sum += (uint32)get_maximum_comfortable_journey(i, catering_level) * capacity;
		passenger_seating += capacity;
	}

	return passenger_seating == 0 ? 0 : (uint16)(comfort_sum / passenger_seating);
}

uint16 vehicle_t::get_mean_maximum_tolerable_journey(uint8 catering_level) const
{
	uint32 comfort_sum = 0;
	uint32 passenger_seating = 0;
	const uint8 number_of_passenger_classes = get_cargo_type()->get_number_of_classes();

	for (uint8 i = 0; i < number_of_passenger_classes; i++)
	{
		const uint16 capacity = get_fare_capacity(i);
		comfort_sum += (uint32)get_maximum_tolerable_journey(i, catering_level) * capacity;
		passenger_seating += capacity;
	}

	return passenger_seating == 0 ? 0 : (uint16)(comfort_sum / passenger_seating);
}

void vehicle_t::rdwr(loadsave_t *file)
{
	// this is only called from objlist => we save nothing ...
	assert(  file->is_saving()  ); (void)file;
}


void vehicle_t::rdwr_from_convoi(loadsave_t *file)
{
	xml_tag_t r( file, "vehicle_t" );

	obj_t::rdwr(file);
	uint8 saved_number_of_classes = number_of_classes;

	if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 22)
	{
		// We needed to save this in case "desc" could not be found on re-loading because
		// of some pakset changes. Now we save this for compatibility, and also in
		// case the number of classes in the pakset changes.

		file->rdwr_byte(saved_number_of_classes);
	}
	else if (file->is_loading())
	{
		saved_number_of_classes = 1;
	}

	uint32 total_fracht_count = 0;
	uint32* fracht_count = new uint32[saved_number_of_classes];
	bool create_dummy_ware = false;

	if (file->is_saving())
	{
		for (uint8 i = 0; i < saved_number_of_classes; i++)
		{
			fracht_count[i] = fracht[i].get_count();
			total_fracht_count += fracht_count[i];
		}

		// we try to have one freight count in class zero to guess the right freight
		// when no desc is given
		if (total_fracht_count == 0 && (desc->get_freight_type() != goods_manager_t::none) && desc->get_total_capacity() > 0)
		{
			total_fracht_count = 1;
			fracht_count[0] = 1u;
			create_dummy_ware = true;
		}
	}

	if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 22)
	{
		file->rdwr_bool(create_dummy_ware);
	}

	// since obj_t does no longer save positions
	if(  file->is_version_atleast(101, 0)  ) {
		koord3d pos = get_pos();
		pos.rdwr(file);
		set_pos(pos);
	}


	sint8 hoff = file->is_saving() ? get_hoff() : 0;

	if(file->is_version_less(86, 6)) {
		sint32 l;
		file->rdwr_long(purchase_time);
		file->rdwr_long(l);
		dx = (sint8)l;
		file->rdwr_long(l);
		dy = (sint8)l;
		file->rdwr_long(l);
		hoff = (sint8)(l*TILE_HEIGHT_STEP/16);
		file->rdwr_long(speed_limit);
		file->rdwr_enum(direction);
		file->rdwr_enum(previous_direction);
		file->rdwr_long(total_fracht_count);
		file->rdwr_long(l);
		route_index = (uint16)l;
		purchase_time = (purchase_time >> welt->ticks_per_world_month_shift) + welt->get_settings().get_starting_year();
DBG_MESSAGE("vehicle_t::rdwr_from_convoi()","bought at %i/%i.",(purchase_time%12)+1,purchase_time/12);
	}
	else {
		// changed several data types to save runtime memory
		file->rdwr_long(purchase_time);
		if(file->is_version_less(99, 18)) {
			file->rdwr_byte(dx);
			file->rdwr_byte(dy);
		}
		else {
			file->rdwr_byte(steps);
			file->rdwr_byte(steps_next);
			if(steps_next==old_diagonal_vehicle_steps_per_tile - 1  &&  file->is_loading()) {
				// reset diagonal length (convoi will be reset anyway, if game diagonal is different)
				steps_next = diagonal_vehicle_steps_per_tile - 1;
			}
		}
		sint16 dummy16 = ((16*(sint16)hoff)/TILE_HEIGHT_STEP);
		file->rdwr_short(dummy16);
		hoff = (sint8)((TILE_HEIGHT_STEP*(sint16)dummy16)/16);
		file->rdwr_long(speed_limit);
		file->rdwr_enum(direction);
		file->rdwr_enum(previous_direction);
		if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 22)
		{
			for (uint8 i = 0; i < saved_number_of_classes; i++)
			{
				file->rdwr_long(fracht_count[i]);
			}
		}
		else
		{
			file->rdwr_long(total_fracht_count);
		}
		file->rdwr_short(route_index);
		// restore dxdy information
		dx = dxdy[ ribi_t::get_dir(direction)*2];
		dy = dxdy[ ribi_t::get_dir(direction)*2+1];
	}

	// convert steps to position
	if(file->is_version_less(99, 18)) {
		sint8 ddx=get_xoff(), ddy=get_yoff()-hoff;
		sint8 i=1;
		dx = dxdy[ ribi_t::get_dir(direction)*2];
		dy = dxdy[ ribi_t::get_dir(direction)*2+1];

		while(  !is_about_to_hop(ddx+dx*i,ddy+dy*i )  &&  i<16 ) {
			i++;
		}
		i--;
		set_xoff( ddx-(16-i)*dx );
		set_yoff( ddy-(16-i)*dy );
		if(file->is_loading()) {
			if(dx && dy) {
				steps = min( VEHICLE_STEPS_PER_TILE - 1, VEHICLE_STEPS_PER_TILE - 1-(i*16) );
				steps_next = VEHICLE_STEPS_PER_TILE - 1;
			}
			else {
				// will be corrected anyway, if in a convoi
				steps = min( diagonal_vehicle_steps_per_tile - 1, diagonal_vehicle_steps_per_tile - 1-(uint8)(((uint16)i*(uint16)(diagonal_vehicle_steps_per_tile - 1))/8) );
				steps_next = diagonal_vehicle_steps_per_tile - 1;
			}
		}
	}

	// information about the target halt
	if(file->is_version_atleast(88, 7)) {
		bool target_info;
		if(file->is_loading()) {
			file->rdwr_bool(target_info);
			cnv = (convoi_t *)target_info; // will be checked during convoi reassignment
		}
		else {
			target_info = target_halt.is_bound();
			file->rdwr_bool(target_info);
		}
	}
	else {
		if(file->is_loading()) {
			cnv = NULL; // no reservation too
		}
	}
	if( (file->is_version_less(112, 9) && file->get_extended_version()==0) || file->get_extended_version()<14 ) {
		// Standard version number was increased in Extended without porting this change
		koord3d pos_prev(koord3d::invalid);
		pos_prev.rdwr(file);
	}

	if(file->is_version_less(99, 5)) {
		koord3d dummy;
		dummy.rdwr(file); // current pos (is already saved as ding => ignore)
	}
	pos_next.rdwr(file);

	if(file->is_saving()) {
		const char *s = desc->get_name();
		file->rdwr_str(s);
	}
	else {
		char s[256];
		file->rdwr_str(s, lengthof(s));
		desc = vehicle_builder_t::get_info(s);
		if(desc==NULL) {
			desc = vehicle_builder_t::get_info(translator::compatibility_name(s));
		}
		if(desc==NULL) {
			welt->add_missing_paks( s, karte_t::MISSING_VEHICLE );
			dbg->warning("vehicle_t::rdwr_from_convoi()","no vehicle pak for '%s' search for something similar", s);
		}
		if (desc != NULL)
		{
			current_friction = get_friction_of_waytype(desc->get_waytype());
		}
	}

	if(file->is_saving()) {
		if (create_dummy_ware)
		{
			// create dummy freight for savegame compatibility
			ware_t ware( desc->get_freight_type() );
			ware.menge = 0;
			ware.set_ziel( halthandle_t() );
			ware.set_zwischenziel( halthandle_t() );
			ware.set_zielpos( get_pos().get_2d() );
			ware.rdwr(file);
		}

		for (uint8 i = 0; i < saved_number_of_classes; i++)
		{
			for (ware_t ware : fracht[i]) {
				ware.rdwr(file);
			}
		}

	}
	else // Loading
	{
		slist_tpl<ware_t> *temp_fracht = new slist_tpl<ware_t>[saved_number_of_classes];

		if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 22)
		{
			for (uint8 i = 0; i < saved_number_of_classes; i++)
			{
				for (uint32 j = 0; j < fracht_count[i]; j++)
				{
					ware_t ware(file);
					if ((desc == NULL || ware.menge > 0) && welt->is_within_limits(ware.get_zielpos()) && ware.get_desc())
					{
						// also add, of the desc is unknown to find matching replacement
						temp_fracht[i].insert(ware);
							// restore in-transit information
							fabrik_t::update_transit(ware, true);
					}
					else if (ware.menge > 0)
					{
						if (ware.get_desc())
						{
							dbg->error("vehicle_t::rdwr_from_convoi()", "%i of %s to %s ignored!", ware.menge, ware.get_name(), ware.get_zielpos().get_str());
						}
						else
						{
							dbg->error("vehicle_t::rdwr_from_convoi()", "%i of unknown to %s ignored!", ware.menge, ware.get_zielpos().get_str());
						}
					}
				}
			}
		}
		else // Older, pre-classes version
		{
			// We must initialise fracht[] here, as only now do we
			// know the correct number of classes when loading an
			// older saved game: for those games, the number of
			// clases defaults to 1 and we have to read this from
			// desc.

			for (int i = 0; i < total_fracht_count; i++)
			{
				// From an older version with no classes, so put all the ware
				// packets in class zero.
				ware_t ware(file);
				if ((desc == NULL || ware.menge > 0) && welt->is_within_limits(ware.get_zielpos()) && ware.get_desc())
				{
					// also add, of the desc is unknown to find matching replacement
					temp_fracht[0].insert(ware);
						// restore in-transit information
						fabrik_t::update_transit(ware, true);
				}
				else if (ware.menge > 0) {
					if (ware.get_desc()) {
						dbg->error("vehicle_t::rdwr_from_convoi()", "%i of %s to %s ignored!", ware.menge, ware.get_name(), ware.get_zielpos().get_str());
					}
					else {
						dbg->error("vehicle_t::rdwr_from_convoi()", "%i of unknown to %s ignored!", ware.menge, ware.get_zielpos().get_str());
					}
				}
			}
		}

		// Work out the number of classes we should have, based
		// on desc (if known) else contained goods (if known),
		// else assume passengers. This must be consistent with the
		// algorithm used to replace missing vehicles.
		if (desc == NULL)
		{
			const goods_desc_t* gd = NULL;
			ware_t ware;
			for (uint8 i = 0; i < saved_number_of_classes; i++)
			{
				if (!temp_fracht[i].empty())
				{
					ware = temp_fracht[i].front();
					gd = ware.get_desc();
					break;
				}
			}
			number_of_classes = gd ? gd->get_number_of_classes() : goods_manager_t::passengers->get_number_of_classes();
		}
		else
		{
			number_of_classes = desc->get_number_of_classes();
		}

		fracht = new slist_tpl<ware_t>[number_of_classes];

		for (uint8 i = 0; i < saved_number_of_classes; i++)
		{
			fracht[min(i, number_of_classes-1)].append_list(temp_fracht[i]);
		}
		delete[]temp_fracht;
	}

	delete[]fracht_count;

	// skip first last info (the convoi will know this better than we!)
	if(file->is_version_less(88, 7)) {
		bool dummy = 0;
		file->rdwr_bool(dummy);
		file->rdwr_bool(dummy);
	}

	// koordinate of the last stop
	if(file->is_version_atleast(99, 15)) {
		// This used to be 2d, now it's 3d.
		if(file->get_extended_version() < 12) {
			if(file->is_saving()) {
				koord last_stop_pos_2d = last_stop_pos.get_2d();
				last_stop_pos_2d.rdwr(file);
			}
			else {
				// loading.  Assume ground level stop (could be wrong, but how would we know?)
				koord last_stop_pos_2d = koord::invalid;
				last_stop_pos_2d.rdwr(file);
				const grund_t* gr = welt->lookup_kartenboden(last_stop_pos_2d);
				if (gr) {
					last_stop_pos = koord3d(last_stop_pos_2d, gr->get_hoehe());
				}
				else {
					// no ground?!?
					last_stop_pos = koord3d::invalid;
				}
			}
		}
		else {
			// current version, 3d
			last_stop_pos.rdwr(file);
		}
	}

	if(file->get_extended_version() >= 1)
	{
		file->rdwr_bool(reversed);
	}
	else
	{
		reversed = false;
	}

	if(  file->is_version_atleast(110, 0)  ) {
		bool hd = has_driven;
		file->rdwr_bool( hd );
		has_driven = hd;
	}
	else {
		if (file->is_loading()) {
			has_driven = false;
		}
	}

	if(  file->is_version_atleast(110, 0) && file->get_extended_version() >=9  ) {
		// Existing values now saved in order to prevent network desyncs
		file->rdwr_short(direction_steps);
		// "Current revenue" is obsolete, but was used in this file version
		sint64 current_revenue = 0;
		file->rdwr_longlong(current_revenue);

		if(file->is_saving())
		{
			uint8 count = pre_corner_direction.get_count();
			file->rdwr_byte(count);
			sint16 dir;
			// We cannot use C++11 ranged fo here as the fixed_list_tpl does not support it
			for(uint32 n = 0; n < pre_corner_direction.get_count(); n ++)
			{
				dir = pre_corner_direction[n];
				file->rdwr_short(dir);
			}
		}
		else
		{
			pre_corner_direction.clear();
			uint8 count;
			file->rdwr_byte(count);
			for(uint8 n = 0; n < count; n++)
			{
				sint16 dir;
				file->rdwr_short(dir);
				pre_corner_direction.add_to_tail(dir);
			}
		}
	}

	if (file->is_version_atleast(110, 6) && file->get_extended_version() >= 9) {
		file->rdwr_string(current_livery);
	}
	else if(file->is_loading())
	{
		current_livery = "default";
	}

	if (file->is_loading())
	{
		// Set sensible defaults.
		class_reassignments = new uint8[number_of_classes];
		for (uint8 i = 0; i < number_of_classes; i++)
		{
			class_reassignments[i] = i;
		}
	}

	if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 22)
	{
		for (uint8 i = 0; i < saved_number_of_classes; i++)
		{
			uint8 cr = class_reassignments[i];
			file->rdwr_byte(cr);
			if (i < number_of_classes)
			{
				class_reassignments[i] = min(cr, saved_number_of_classes - 1);
			}
		}
	}

	if (file->get_extended_version() >= 15 || (file->get_extended_version() == 14 && file->get_extended_revision() >= 19))
	{
		last_stopped_tile.rdwr(file);
	}
	else
	{
		last_stopped_tile = koord3d::invalid;
	}

	if (file->is_version_ex_atleast(15, 3))
	{
		uint16 id_to_write = loose_recipient_id;
		uint8 flags_to_write = loose_recipient_flags;
		if (file->is_saving() && file->get_extended_version() == 15 && file->get_extended_revision() < 17)
		{
			// Revision 17 can retain the releasing service while an explicit Any
			// override prevents collection filtering. Older targets have no such
			// override, so write the legacy unrestricted value. The Same display
			// flag can likewise be dropped without changing eligibility.
			if (is_loose_recipient_any())
			{
				id_to_write = 0;
				flags_to_write = 0;
			}
			else
			{
				flags_to_write &= loose_recipient_is_convoy;
			}
		}
		file->rdwr_short(id_to_write);
		file->rdwr_byte(flags_to_write);
		if (file->is_loading())
		{
			loose_recipient_id = id_to_write;
			loose_recipient_flags = flags_to_write;
		}
	}
	else if (file->is_loading())
	{
		clear_loose_recipient();
	}

	if (file->is_loading())
	{
		leading = last = false;	// dummy, will be set by convoi afterwards
		if (desc) {
			calc_image();

			// full weight after loading
			recalculate_sum_weight();
		}
		// recalc total freight
		total_freight = 0;

		for (uint8 i = 0; i < number_of_classes; i++)
		{
			for(ware_t const& c : fracht[i]) {
				total_freight += c.menge;
			}
		}
	}

	if (file->is_version_ex_atleast(15, 0))
	{
		file->rdwr_long(overhaul_time);

		file->rdwr_long(km_since_new);
		file->rdwr_long(km_since_last_overhaul);
		file->rdwr_long(km_since_last_maintenance);
		if (file->is_version_ex_atleast(15, 27))
		{
			// One range counter and one recharge fraction per traction mode.
			for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
			{
				file->rdwr_long(km_since_last_replenish[mode]);
			}
			for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
			{
				file->rdwr_long(replenish_ticks[mode]);
			}
		}
		else
		{
			// Saves at revision 26 and earlier hold one counter, belonging to the
			// first consumable traction mode.
			uint8 first_consumable_mode = 0xFF;
			if (desc != NULL)
			{
				for (uint8 mode = 0; mode < desc->get_traction_mode_count(); mode++)
				{
					if (desc->is_consumable_traction_mode(mode))
					{
						first_consumable_mode = mode;
						break;
					}
				}
			}
			uint32 single_counter = file->is_saving() && first_consumable_mode != 0xFF
				? km_since_last_replenish[first_consumable_mode] : 0;
			file->rdwr_long(single_counter);
			if (file->is_loading())
			{
				reset_replenishment();
				if (first_consumable_mode != 0xFF)
				{
					km_since_last_replenish[first_consumable_mode] = single_counter;
				}
			}
		}
		file->rdwr_long(last_maintenance_month);
		file->rdwr_longlong(last_maintenance_time);
		file->rdwr_long(last_overhaul_month);

		if (file->get_extended_version() == 15 && file->get_extended_revision() < 4)
		{
			// Vehicle tags were removed in Extended 15.4 (they were serialised but
			// never evaluated at runtime). Pre-15.4 files still carry the value, read
			// and discarded here; zero is written for older save targets so that older
			// builds can still read saves written for those targets.
			uint16 tags = 0;
			file->rdwr_short(tags);
		}

		file->rdwr_longlong(ticks_at_last_departure);

		bool dno = do_not_overhaul;
		bool dnau = do_not_auto_upgrade;

		file->rdwr_bool(dno);
		file->rdwr_bool(dnau);

		do_not_overhaul = dno;
		do_not_auto_upgrade = dnau;

		file->rdwr_short(overhauls);
		file->rdwr_long(fuel_used_this_trip);

		if (file->is_version_ex_atleast(15, 32))
		{
			// The fractional part of each traction mode's fuel charge, in
			// thousandths of that mode's fuel unit. A negative value is a
			// regenerative credit carried forward.
			for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
			{
				file->rdwr_long(fuel_remainder_milli[mode]);
			}
		}
		else if (file->is_version_ex_atleast(15, 30))
		{
			// Revisions 30 and 31 stored the fractional part only, as an
			// unsigned short. A save targeted at one of those revisions
			// cannot represent a credit, so a negative remainder is written
			// as zero.
			for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
			{
				uint16 legacy = 0;
				if (!file->is_loading())
				{
					const sint32 remainder = fuel_remainder_milli[mode];
					legacy = remainder > 0 ? (uint16)(remainder < 1000 ? remainder : 999) : 0;
				}
				file->rdwr_short(legacy);
				if (file->is_loading())
				{
					fuel_remainder_milli[mode] = legacy;
				}
			}
		}
		else if (file->is_loading())
		{
			for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
			{
				fuel_remainder_milli[mode] = 0;
			}
		}

		rdwr_fuel_mass(file);

		bool moth = is_mothballed;
		file->rdwr_bool(moth);
		is_mothballed = moth;

		if (file->is_version_ex_atleast(15, 21))
		{
			file->rdwr_long(active_service_time);
		}
		else
		{
			// Saves written before revision 21 have no active-service
			// accumulator. Start the first maintenance interval after loading
			// from zero rather than inferring it from wall-clock time.
			active_service_time = 0u;
		}
	}
	else
	{
		km_since_new = 0u;
		km_since_last_overhaul = 0u;
		km_since_last_maintenance = 0u;
		reset_replenishment();
		active_service_time = 0u;
		last_maintenance_time = welt->get_ticks();
		last_maintenance_month = welt->get_current_month();
		last_overhaul_month = welt->get_current_month();
		overhaul_time = welt->get_current_month();
		do_not_overhaul = false;
		do_not_auto_upgrade = false;
		is_mothballed = false;
		ticks_at_last_departure = 0ll;
		overhauls = 0u;
	}

	if (file->is_version_ex_atleast(15, 16))
	{
		uint8 count = 0;
		if (file->is_saving() && through_departures)
		{
			count = (uint8)min(through_departures->get_count(), 255u);
		}
		file->rdwr_byte(count);

		if (file->is_saving())
		{
			for (uint8 i = 0; i < count; i++)
			{
				const through_departure_t &td = through_departures->get_element(i);
				uint16 halt_id = td.halt_id;
				file->rdwr_short(halt_id);
				bool history_known = td.history_known;
				file->rdwr_bool(history_known);
				sint64 departure_time = td.departure.departure_time;
				file->rdwr_longlong(departure_time);
				for (uint8 p = 0; p < MAX_PLAYER_COUNT + 2; p++)
				{
					uint32 distance = td.departure.get_way_distance(p);
					file->rdwr_long(distance);
				}
			}
		}
		else
		{
			clear_through_departures();
			for (uint8 i = 0; i < count; i++)
			{
				uint16 halt_id;
				file->rdwr_short(halt_id);
				bool history_known;
				file->rdwr_bool(history_known);
				sint64 departure_time;
				file->rdwr_longlong(departure_time);
				departure_data_t dep;
				dep.departure_time = departure_time;
				for (uint8 p = 0; p < MAX_PLAYER_COUNT + 2; p++)
				{
					uint32 distance;
					file->rdwr_long(distance);
					dep.set_distance(p, distance);
				}
				if (halt_id != 0)
				{
					add_through_departure(halt_id, dep, history_known);
				}
			}
		}
	}
	else if (file->is_loading())
	{
		clear_through_departures();
	}

	if (file->is_loading())
	{
		collection_credit_pending = false;
		collection_loose_since = 0;
		collection_time = 0;
	}
	if (file->is_version_ex_atleast(15, 17))
	{
		file->rdwr_bool(collection_credit_pending);
		file->rdwr_longlong(collection_loose_since);
		file->rdwr_longlong(collection_time);
	}

	if (file->is_version_ex_atleast(15, 24))
	{
		file->rdwr_longlong(depot_release_time);
		// The packed job state and work type were introduced at Extended save
		// revision 34. A revision-30 to 33 save stores the old unpacked byte,
		// whose state values must not be interpreted as this packing.
		if (file->is_version_ex_atleast(15, 34))
		{
			// The job state occupies the low two bits and the work type the
			// next two bits, so the packed record keeps its original size.
			uint8 packed_job = 0;
			if (file->is_loading())
			{
				file->rdwr_byte(packed_job);
				depot_job_state = packed_job & 3;
				depot_job_type = (packed_job >> 2) & 3;
			}
			else
			{
				packed_job = depot_job_state | (depot_job_type << 2);
				file->rdwr_byte(packed_job);
			}
		}
		else
		{
			file->rdwr_byte(depot_job_state);
			if (file->is_loading())
			{
				depot_job_type = depot_job_type_unknown;
			}
		}
		file->rdwr_long(depot_queue_index);
		file->rdwr_longlong(depot_job_duration);
	}
	else if (file->is_loading())
	{
		clear_depot_job();
	}

	if (file->is_version_ex_atleast(15, 26))
	{
		bool refundable = second_hand_refundable;
		file->rdwr_bool(refundable);
		second_hand_refundable = refundable;
		file->rdwr_longlong(second_hand_price);
		file->rdwr_byte(second_hand_seller_nr);
		second_hand_return_depot.rdwr(file);
	}
	else if (file->is_loading())
	{
		clear_second_hand_purchase();
	}
}


sint64 vehicle_t::calc_scrap_value() const
{
	const sint16 percent = welt->get_settings().get_scrap_value_percent();
	if (percent <= 0 || desc == NULL)
	{
		return 0;
	}
	return (desc->get_value() * (sint64)percent) / 100;
}


sint64 vehicle_t::get_refund_value() const
{
	if (second_hand_refundable)
	{
		if (has_depot_job() || second_hand_price <= 0)
		{
			return 0;
		}
		player_t *seller = welt->get_player(second_hand_seller_nr);
		player_t *owner = get_owner();
		if (seller == NULL || seller == owner || seller->check_solvency() == player_t::in_liquidation)
		{
			return 0;
		}
		return seller->can_afford(second_hand_price) ? second_hand_price : 0;
	}

	if (!has_driven && calc_sale_value() == desc->get_value())
	{
		return desc->get_value();
	}

	return 0;
}


void vehicle_t::set_second_hand_purchase(sint64 price, uint8 seller_nr, const koord3d &return_depot)
{
	second_hand_price = price;
	second_hand_seller_nr = seller_nr;
	second_hand_return_depot = return_depot;
	second_hand_refundable = true;
}


void vehicle_t::clear_second_hand_purchase()
{
	second_hand_refundable = false;
	second_hand_price = 0;
	second_hand_seller_nr = PLAYER_UNOWNED;
	second_hand_return_depot = koord3d::invalid;
}


sint64 vehicle_t::calc_delivery_cost(const koord3d &from, const koord3d &to) const
{
	if (from == koord3d::invalid || to == koord3d::invalid)
	{
		return 0;
	}
	const uint32 tiles = shortest_distance(from.get_2d(), to.get_2d());
	if (tiles == 0 || desc == NULL)
	{
		return 0;
	}
	const uint32 meters = tiles * (uint32)welt->get_settings().get_meters_per_tile();
	const uint32 km = (meters + 999u) / 1000u;
	const sint64 running_cost = get_running_cost(welt);
	const uint32 divider = welt->get_settings().get_fuel_unit_cost_divider();
	const sint64 fuel_cost = divider > 0
		? ((sint64)desc->get_fuel_cost_per_unit() * desc->get_reference_fuel_per_km()) / divider
		: 0;
	const sint64 fuel_duty = divider > 0
		? ((sint64)desc->get_fuel_duty_per_unit() * desc->get_reference_fuel_per_km()) / divider
		: 0;
	return (running_cost + fuel_cost + fuel_duty) * (sint64)km;
}


sint64 vehicle_t::calc_sale_value() const
{
	// Use float32e8 for reliable and accurate computation
	float32e8_t value ( desc->get_value() );
	if(has_driven)
	{
		// "Drive it off the lot" loss: expressed in mills
		value *= (1000 - welt->get_settings().get_used_vehicle_reduction());
		value /= 1000;
	}
	// General depreciation
	// TODO: Modify this to take into account overhauls
	// after 20 years, it has only half value
	// Multiply by .997**number of months
	// Make sure to use OUR version of pow().
	const float32e8_t age_in_months = welt->get_current_month() - get_purchase_time();
	static const float32e8_t base_of_exponent(997, 1000);
	value *= pow(base_of_exponent, age_in_months);

	// Convert back to integer
	return value.to_sint64();
}


void vehicle_t::show_info()
{
	if(  cnv != NULL  ) {
		cnv->show_info();
	} else {
		dbg->warning("vehicle_t::show_info()","cnv is null, can't open convoi window!");
	}
}

#if 0
void vehicle_t::info(cbuffer_t & buf) const
{
	if(cnv) {
		cnv->info(buf);
	}
}
#endif

const char *vehicle_t:: is_deletable(const player_t *)
{
	return "Vehicles cannot be removed";
}

ribi_t::ribi vehicle_t::get_next_90direction() const {
	const route_t* route = cnv->get_route();
	if(  route  &&  route_index < route->get_count() - 1u  ) {
		const koord3d pos_next2 = route->at(route_index + 1u);
		return calc_direction(pos_next, pos_next2);
	}
	return ribi_t::none;
}

bool vehicle_t::check_way_constraints(const weg_t &way) const
{
	const uint8 mode = desc->get_mode_index(cnv != NULL ? cnv->get_traction_mode() : desc->get_engine_type());
	way_constraints_of_vehicle_t constraints = desc->get_way_constraints();
	if (mode != 0xFF)
	{
		constraints = desc->get_way_constraints(mode);
	}
	return missing_way_constraints_t(constraints, way.get_way_constraints()).check_next_tile();
}

bool vehicle_t::check_access(const weg_t* way) const
{
	if(get_owner() && get_owner()->is_public_service())
	{
		// The public player can always connect to ways.
		return true;
	}
	const grund_t* const gr = welt->lookup(get_pos());
	const weg_t* const current_way = gr ? gr->get_weg(get_waytype()) : nullptr;
	if(current_way == nullptr)
	{
		return true;
	}
	if (desc->get_engine_type() == vehicle_desc_t::MAX_TRACTION_TYPE && desc->get_topspeed() == 8888)
	{
		// This is a wayobj checker - only allow on ways actually owned by the player or wholly unowned.
		return way && (way->get_owner() == nullptr || (way->get_owner() == get_owner()));
	}
	return way && (way->is_public_right_of_way() || way->get_owner() == nullptr || way->get_owner() == get_owner() || get_owner() == nullptr || way->get_owner() == current_way->get_owner() || way->get_owner()->allows_access_to(get_owner()->get_player_nr()));
}


vehicle_t::~vehicle_t()
{
	if(!welt->is_destroying())
	{
		if (!get_flag(not_on_map))
		{
			// Remove from the tile while vehicle_base_t is still alive so that
			// objlist_t::remove() reads direction before ~vehicle_base_t() runs.
			if (grund_t *const cur_gr = welt->lookup(get_pos()))
			{
				if (cur_gr->obj_remove(this))
				{
					set_flag(not_on_map);
				}
			}
		}
		// remove vehicle's marker from the minimap
		minimap_t::get_instance()->calc_map_pixel(get_pos().get_2d());
	}

	delete[] class_reassignments;
	delete[] fracht;
	delete through_departures;
}

bool vehicle_t::has_through_departure_for(uint16 halt_id, sint64 arrival_time) const
{
	if (!through_departures)
	{
		return false;
	}
	for (const through_departure_t &td : *through_departures)
	{
		if (td.halt_id == halt_id && td.history_known && td.departure.departure_time >= arrival_time)
		{
			return true;
		}
	}
	return false;
}

void vehicle_t::add_through_departure(uint16 halt_id, const departure_data_t &dep, bool history_known)
{
	if (!through_departures)
	{
		through_departures = new through_departures_t();
	}
	else
	{
		// A moved packet can bring a record that this vehicle already has.
		// Do not duplicate an identical record, but keep a different record
		// for the same boarding halt: calc_revenue selects the one that
		// matches the packet's boarding time.
		for (const through_departure_t &existing : *through_departures)
		{
			if (existing.halt_id != halt_id
				|| existing.history_known != history_known
				|| existing.departure.departure_time != dep.departure_time
				|| existing.departure.get_overall_distance() != dep.get_overall_distance())
			{
				continue;
			}
			bool same = true;
			for (uint8 i = 0; i < MAX_PLAYER_COUNT + 2 && same; i++)
			{
				same = existing.departure.get_way_distance(i) == dep.get_way_distance(i);
			}
			if (same)
			{
				return;
			}
		}
	}
	through_departure_t td;
	td.halt_id = halt_id;
	td.history_known = history_known;
	td.departure = dep;
	through_departures->append(td);
}

void vehicle_t::copy_through_departure_from(const vehicle_t *source, uint16 halt_id, sint64 arrival_time)
{
	if (!source || !source->through_departures)
	{
		return;
	}
	const through_departure_t *best = nullptr;
	for (const through_departure_t &td : *source->through_departures)
	{
		if (td.halt_id == halt_id
			&& td.history_known
			&& td.departure.departure_time >= arrival_time
			&& (best == nullptr
				|| td.departure.departure_time < best->departure.departure_time
				|| (td.departure.departure_time == best->departure.departure_time
					&& td.departure.get_overall_distance() > best->departure.get_overall_distance())))
		{
			best = &td;
		}
	}
	if (best)
	{
		add_through_departure(best->halt_id, best->departure, best->history_known);
	}
}

void vehicle_t::clear_through_departures()
{
	delete through_departures;
	through_departures = nullptr;
}

void vehicle_t::advance_through_departures(uint32 distance)
{
	if (!through_departures)
	{
		return;
	}
	for (through_departure_t &td : *through_departures)
	{
		td.departure.add_overall_distance(distance);
	}
}

void vehicle_t::advance_through_way_distances(uint8 player, uint32 steps)
{
	if (!through_departures)
	{
		return;
	}
	for (through_departure_t &td : *through_departures)
	{
		td.departure.increment_way_distance(player, steps);
	}
}

void vehicle_t::prune_through_departures()
{
	if (!through_departures)
	{
		return;
	}
	for (uint32 i = 0; i < through_departures->get_count(); )
	{
		const through_departure_t &candidate = through_departures->get_element(i);
		bool still_carried = false;
		for (uint8 c = 0; c < number_of_classes && !still_carried; c++)
		{
			for (const ware_t &w : fracht[c])
			{
				if (w.get_last_transfer().get_id() != candidate.halt_id
					|| !candidate.history_known
					|| candidate.departure.departure_time < w.arrival_time)
				{
					continue;
				}
				// Keep an entry only when it is the one calc_revenue selects
				// for a packet still aboard: the earliest departure that is
				// not earlier than that packet's arrival at the halt.
				bool selected = true;
				for (const through_departure_t &other : *through_departures)
				{
					if (&other != &candidate
						&& other.halt_id == candidate.halt_id
						&& other.history_known
						&& other.departure.departure_time >= w.arrival_time
						&& (other.departure.departure_time < candidate.departure.departure_time
							|| (other.departure.departure_time == candidate.departure.departure_time
								&& other.departure.get_overall_distance() > candidate.departure.get_overall_distance())))
					{
						selected = false;
						break;
					}
				}
				if (selected)
				{
					still_carried = true;
					break;
				}
			}
		}
		if (still_carried)
		{
			i++;
		}
		else
		{
			through_departures->remove_at(i);
		}
	}
	if (through_departures->empty())
	{
		clear_through_departures();
	}
}

void vehicle_t::set_class_reassignment(uint8 original_class, uint8 new_class)
{
	if (original_class >= number_of_classes || new_class >= number_of_classes)
	{
		dbg->error("vehicle_t::set_class_reassignment()", "Attempt to set class out of range");
		return;
	}
	const bool different = class_reassignments[original_class] != new_class;
	class_reassignments[original_class] = new_class;
	if (different)
	{
		for (uint8 i = min(original_class, new_class); i < max(original_class, new_class); i++)
		{
			path_explorer_t::refresh_class_category(get_desc()->get_freight_type()->get_catg(), i);
		}
	}
}


#ifdef MULTI_THREAD
void vehicle_t::display_overlay(int xpos, int ypos) const
{
	if(  cnv  &&  leading  ) {
#else
void vehicle_t::display_after(int xpos, int ypos, bool is_global) const
{
	if(  is_global  &&  cnv  &&  leading  ) {
#endif
		PIXVAL color = 0; // not used, but stop compiler warning about uninitialized
		char tooltip_text[1024];
		tooltip_text[0] = 0;
		uint8 tooltip_display_level = env_t::show_vehicle_states;
		// only show when mouse over vehicle
		if(  welt->get_zeiger()->get_pos()==get_pos()  ) {
			tooltip_display_level = 4;
		}else if(tooltip_display_level ==2 && cnv->get_owner() == welt->get_active_player()) {
			tooltip_display_level = 3;
		}

		// now find out what has happened
		switch(cnv->get_state()) {
			case convoi_t::WAITING_FOR_CLEARANCE_ONE_MONTH:
			case convoi_t::WAITING_FOR_CLEARANCE:
			case convoi_t::CAN_START:
			case convoi_t::CAN_START_ONE_MONTH:
				if(tooltip_display_level >=3  ) {
					tstrncpy( tooltip_text, translator::translate("Waiting for clearance!"), lengthof(tooltip_text) );
					color = color_idx_to_rgb(COL_YELLOW);
				}
				break;

			case convoi_t::EMERGENCY_STOP:

				if (tooltip_display_level > 0) {
					char emergency_stop_time[64];
					cnv->snprintf_remaining_wait_lock(emergency_stop_time, sizeof(emergency_stop_time));
					sprintf(tooltip_text, translator::translate("emergency_stop %s left"), emergency_stop_time/*, lengthof(tooltip_text) */);
					color = color_idx_to_rgb(COL_RED);
				}
				break;

			case convoi_t::AWAITING_TRIGGER:
				if( tooltip_display_level >=3 )
				{
					tstrncpy( tooltip_text, translator::translate("Waiting for a trigger."), lengthof(tooltip_text) );
					color = color_idx_to_rgb(COL_YELLOW);
				}
				break;

			case convoi_t::AWAITING_RECOMBINATION:
				if( tooltip_display_level >=3 )
				{
					tstrncpy( tooltip_text, translator::translate("Waiting for a coupling partner."), lengthof(tooltip_text) );
					color = color_idx_to_rgb(COL_YELLOW);
				}
				break;

			case convoi_t::LOADING:
				if( tooltip_display_level >=3 )
				{
					char waiting_time[64];
					cnv->snprintf_remaining_loading_time(waiting_time, sizeof(waiting_time));
					if(cnv->get_schedule()->get_current_entry().is_flag_set(schedule_entry_t::wait_for_time))
					{
						sprintf( tooltip_text, translator::translate("Waiting for schedule. %s left"), waiting_time);
					}
					else if(cnv->get_loading_limit())
					{
						if(!cnv->is_wait_infinite() && strcmp(waiting_time, "0:00"))
						{
							sprintf( tooltip_text, translator::translate("Loading (%i->%i%%), %s left!"), cnv->get_loading_level(), cnv->get_loading_limit(), waiting_time);
						}
						else
						{
							sprintf( tooltip_text, translator::translate("Loading (%i->%i%%)!"), cnv->get_loading_level(), cnv->get_loading_limit());
						}
					}
					else
					{
						sprintf( tooltip_text, translator::translate("Loading. %s left!"), waiting_time);
					}
					color = color_idx_to_rgb(COL_YELLOW);
				}
				break;
			case convoi_t::WAITING_FOR_LOADING_THREE_MONTHS:
			case convoi_t::WAITING_FOR_LOADING_FOUR_MONTHS:
				if (tooltip_display_level > 0) {
					sprintf(tooltip_text, translator::translate("Loading (%i->%i%%) Long Time"), cnv->get_loading_level(), cnv->get_loading_limit());
					color = COL_WARNING;
				}
				break;

			case convoi_t::EDIT_SCHEDULE:
			case convoi_t::ROUTING_2:
			case convoi_t::ROUTE_JUST_FOUND:
				if( tooltip_display_level >=3 ) {
					tstrncpy( tooltip_text, translator::translate("Schedule changing!"), lengthof(tooltip_text) );
					color = color_idx_to_rgb(COL_LIGHT_YELLOW);
				}
				break;

			case convoi_t::DRIVING:
				if( tooltip_display_level >=3 ) {
					grund_t const* const gr = welt->lookup(cnv->get_route()->back());
					if(  gr  &&  gr->get_depot()  ) {
						tstrncpy( tooltip_text, translator::translate("go home"), lengthof(tooltip_text) );
						color = color_idx_to_rgb(COL_GREEN);
					}
					else if(  cnv->get_no_load()  ) {
						tstrncpy( tooltip_text, translator::translate("no load"), lengthof(tooltip_text) );
						color = color_idx_to_rgb(COL_GREEN);
					}
				}
				break;

			case convoi_t::LEAVING_DEPOT:
				if( tooltip_display_level >=3 ) {
					tstrncpy( tooltip_text, translator::translate("Leaving depot!"), lengthof(tooltip_text) );
					color = color_idx_to_rgb(COL_GREEN);
				}
				break;

				case convoi_t::REVERSING:
				if( tooltip_display_level >=3 )
				{
					char reversing_time[64];
					cnv->snprintf_remaining_wait_lock(reversing_time, sizeof(reversing_time));
					switch (cnv->get_terminal_shunt_mode()) {
						case convoi_t::rearrange:
						case convoi_t::shunting_loco:
							sprintf(tooltip_text, translator::translate("Shunting. %s left"), reversing_time);
							break;
						case convoi_t::change_direction:
							sprintf(tooltip_text, translator::translate("Changing direction. %s left"), reversing_time);
							break;
						default:
							sprintf(tooltip_text, translator::translate("Reversing. %s left"), reversing_time);
							break;
					}
					color = color_idx_to_rgb(COL_YELLOW);
				}
				break;

				case convoi_t::SHUNTING:
					char shunting_time[64];
					cnv->snprintf_remaining_wait_lock(shunting_time, sizeof(shunting_time));
					sprintf(tooltip_text, translator::translate("Shunting. %s left"), shunting_time);
					color = color_idx_to_rgb(COL_YELLOW);
					break;

			case convoi_t::WAITING_FOR_CLEARANCE_TWO_MONTHS:
			case convoi_t::CAN_START_TWO_MONTHS:
				if (tooltip_display_level > 0) {
					tstrncpy(tooltip_text, translator::translate("clf_chk_stucked"), lengthof(tooltip_text));
					color = COL_WARNING;
				}
				break;

			case convoi_t::NO_ROUTE:
				if (tooltip_display_level > 0) {
					tstrncpy(tooltip_text, translator::translate("clf_chk_noroute"), lengthof(tooltip_text));
					color = color_idx_to_rgb(COL_RED);
				}
				break;

			case convoi_t::NO_ROUTE_TOO_COMPLEX:
				if (tooltip_display_level > 0) {
					tstrncpy(tooltip_text, translator::translate("clf_chk_noroute_too_complex"), lengthof(tooltip_text));
					color = color_idx_to_rgb(COL_RED);
				}
				break;

			case convoi_t::OUT_OF_RANGE:
				if (tooltip_display_level > 0) {
					tstrncpy(tooltip_text, translator::translate("out of range"), lengthof(tooltip_text));
					color = color_idx_to_rgb(COL_RED);
				}
				break;
		}
		if(is_overweight)
		{
			if (tooltip_display_level > 0) {
				sprintf(tooltip_text, translator::translate("Too heavy"), cnv->get_name());
				color = COL_WARNING;
			}
		}

		if(get_waytype() == air_wt && static_cast<const air_vehicle_t *>(this)->runway_too_short)
		{
			if (tooltip_display_level > 0) {
				sprintf(tooltip_text, translator::translate("Runway too short, require %dm"), desc->get_minimum_runway_length());
				color = COL_WARNING;
			}
		}

		if(get_waytype() == air_wt && static_cast<const air_vehicle_t *>(this)->airport_too_close_to_the_edge)
		{
			if (tooltip_display_level > 0) {
				sprintf(tooltip_text, "%s", translator::translate("Airport too close to the edge"));
				color = COL_WARNING;
			}
		}

		// something to show?
		if (!tooltip_text[0] && !env_t::show_cnv_nameplates && !env_t::show_cnv_loadingbar) {
			return;
		}
		const int raster_width = get_current_tile_raster_width();
		get_screen_offset(xpos, ypos, raster_width);
		xpos += tile_raster_scale_x(get_xoff(), raster_width);
		ypos += tile_raster_scale_y(get_yoff(), raster_width) + 14;

		// convoy(line) nameplate
		if (cnv && (env_t::show_cnv_nameplates%4 == 3 || (env_t::show_cnv_nameplates%4 == 2 && cnv->get_owner() == welt->get_active_player())
			|| ((env_t::show_cnv_nameplates%4 == 1 || env_t::show_cnv_nameplates%4 == 2) && welt->get_zeiger()->get_pos() == get_pos()) ))
		{
			char nameplate_text[1024];
			// show the line name, including when the convoy is coupled.
			linehandle_t lh = cnv->get_line();
			if (env_t::show_cnv_nameplates & 4 ) {
				// convoy ID
				sprintf(nameplate_text, "%u", cnv->self.get_id());
			}
			else if (lh.is_bound()) {
				// line name
				tstrncpy(nameplate_text, lh->get_name(), lengthof(nameplate_text));
			}
			else {
				// the convoy belongs to no line -> show convoy name
				tstrncpy(nameplate_text, cnv->get_name(), lengthof(nameplate_text));
			}
			const PIXVAL col_val = color_idx_to_rgb(lh.is_bound() ? cnv->get_owner()->get_player_color1()+3 : cnv->get_owner()->get_player_color1()+1);

			const int width = proportional_string_width(nameplate_text)+7;
			if (ypos > LINESPACE + 32 && ypos + LINESPACE < display_get_clip_wh().yy) {
				const scr_coord_val yoff = LOADINGBAR_HEIGHT + WAITINGBAR_HEIGHT + LINESPACE/2 + 2;
				// line letter code
				if (lh.is_bound() && lh->get_line_color_index()!=255) {
					const PIXVAL linecol = lh->get_line_color();
					xpos += display_line_lettercode_rgb(xpos, ypos-yoff-(LINEASCENT+6)/2, linecol, lh->get_line_lettercode_style(), lh->get_linecode_l(), lh->get_linecode_r(), true);
					xpos += 2;
				}

				if (env_t::show_cnv_nameplates & 4) {
					const int bar_height     = LINEASCENT+4;
					const int bar_width_half = (width+bar_height)/4*2+2;
					scr_coord_val idplate_yoff = ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT - bar_height;
					display_veh_form_wh_clip_rgb(xpos,                  idplate_yoff,     bar_width_half+1, bar_height,   color_idx_to_rgb(COL_WHITE), true, false, vehicle_desc_t::can_be_head, HAS_POWER | BIDIRECTIONAL);
					display_veh_form_wh_clip_rgb(xpos+1,                idplate_yoff+1,   bar_width_half,   bar_height-2, col_val, true, false, vehicle_desc_t::can_be_head, HAS_POWER | BIDIRECTIONAL);
					display_veh_form_wh_clip_rgb(xpos+1+bar_width_half, idplate_yoff,     bar_width_half+1, bar_height,   color_idx_to_rgb(COL_WHITE), true, true,  vehicle_desc_t::can_be_head|vehicle_desc_t::can_be_tail, HAS_POWER | BIDIRECTIONAL);
					display_veh_form_wh_clip_rgb(xpos+1+bar_width_half, idplate_yoff+1,   bar_width_half,   bar_height-2, col_val, true, true,  vehicle_desc_t::can_be_head|vehicle_desc_t::can_be_tail, HAS_POWER | BIDIRECTIONAL);
					if (LINESPACE-LINEASCENT>4) {
						idplate_yoff -= (LINESPACE-LINEASCENT-4);
					}
					display_proportional_clip_rgb(xpos+(bar_width_half*2-width+7+2)/2, idplate_yoff+1, nameplate_text, ALIGN_LEFT, color_idx_to_rgb(COL_WHITE), true);
				}
				else {
					// line/convoy name
					display_ddd_proportional_clip(xpos, ypos-yoff, width, 0, col_val, is_dark_color(col_val) ? color_idx_to_rgb(COL_WHITE) : color_idx_to_rgb(COL_BLACK), nameplate_text, true);
					// (*)display_ddd_proportional_clip's height is LINESPACE/2+1+1
				}
			}
		}

		// loading bar
		int extra_y = 0; // yoffset from the default tooltip position
		sint64 waiting_time_per_month = 0;
		uint8 waiting_bar_col = COL_APRICOT;
		if (cnv && (env_t::show_cnv_loadingbar == 3 || (env_t::show_cnv_loadingbar == 2 && cnv->get_owner() == welt->get_active_player())
			|| ((env_t::show_cnv_loadingbar == 1 || env_t::show_cnv_loadingbar == 2) && welt->get_zeiger()->get_pos() == get_pos()) ))
		{
			switch (cnv->get_state()) {
				case convoi_t::LOADING:
					waiting_time_per_month = int(0.9 + cnv->calc_remaining_loading_time()*200 / welt->ticks_per_world_month);
					break;
				case convoi_t::REVERSING:
					waiting_time_per_month = int(0.9 + cnv->get_wait_lock()*200 / welt->ticks_per_world_month);
					break;
				case convoi_t::WAITING_FOR_CLEARANCE_TWO_MONTHS:
				case convoi_t::CAN_START_TWO_MONTHS:
					waiting_time_per_month = 100;
					waiting_bar_col = COL_ORANGE;
					if (skinverwaltung_t::alerts) {
						display_color_img(skinverwaltung_t::alerts->get_image_id(3), xpos - 15, ypos - D_FIXED_SYMBOL_WIDTH, 0, false, true);
					}
					break;
				case convoi_t::NO_ROUTE:
				case convoi_t::NO_ROUTE_TOO_COMPLEX:
				case convoi_t::OUT_OF_RANGE:
					waiting_time_per_month = 100;
					waiting_bar_col = COL_RED+1;
					if (skinverwaltung_t::pax_evaluation_icons) {
						display_color_img(skinverwaltung_t::pax_evaluation_icons->get_image_id(4), xpos - 15, ypos - D_FIXED_SYMBOL_WIDTH, 0, false, true);
					}
					break;
				default:
					break;
			}

			display_ddd_box_clip_rgb(xpos-2, ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT, LOADINGBAR_WIDTH+2, LOADINGBAR_HEIGHT, color_idx_to_rgb(MN_GREY2), color_idx_to_rgb(MN_GREY0));
			sint32 colored_width = cnv->get_loading_level() > 100 ? 100 : cnv->get_loading_level();
			if (cnv->get_loading_limit() && cnv->get_state() == convoi_t::LOADING) {
				display_fillbox_wh_clip_rgb(xpos - 1, ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT + 1, cnv->get_loading_limit(), LOADINGBAR_HEIGHT-2, COL_IN_TRANSIT, true);
			}
			else if (cnv->get_loading_limit()) {
				display_blend_wh_rgb(xpos-1, ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT + 1, cnv->get_loading_limit(), LOADINGBAR_HEIGHT-2, COL_IN_TRANSIT, 60);
			}
			else {
				display_blend_wh_rgb(xpos-1, ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT + 1, LOADINGBAR_WIDTH, LOADINGBAR_HEIGHT-2, color_idx_to_rgb(MN_GREY2), colored_width ? 65 : 40);
			}
			display_cylinderbar_wh_clip_rgb(xpos-1, ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT + 1, colored_width, LOADINGBAR_HEIGHT-2, color_idx_to_rgb(COL_GREEN-1), true);

			// overcrowding
			if (cnv->get_overcrowded() && skinverwaltung_t::pax_evaluation_icons) {
				display_color_img(skinverwaltung_t::pax_evaluation_icons->get_image_id(1), xpos + LOADINGBAR_WIDTH + 5, ypos - D_FIXED_SYMBOL_WIDTH, 0, false, true);
			}

			extra_y += LOADINGBAR_HEIGHT;

			// waiting gauge
			if (waiting_time_per_month) {
				colored_width = waiting_time_per_month > 100 ? 100 : waiting_time_per_month;
				display_ddd_box_clip_rgb(xpos - 2, ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT + extra_y, colored_width + 2, WAITINGBAR_HEIGHT, color_idx_to_rgb(MN_GREY2), color_idx_to_rgb(MN_GREY0));
				display_cylinderbar_wh_clip_rgb(xpos - 1, ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT + extra_y + 1, colored_width, WAITINGBAR_HEIGHT - 2, color_idx_to_rgb(waiting_bar_col), true);
				if (waiting_time_per_month > 100) {
					colored_width = waiting_time_per_month-100;
					display_cylinderbar_wh_clip_rgb(xpos - 1, ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT + extra_y + 1, colored_width, WAITINGBAR_HEIGHT - 2, color_idx_to_rgb(waiting_bar_col-2), true);
				}
				extra_y += WAITINGBAR_HEIGHT;
			}
		}

		// normal tooltip
		if (tooltip_text[0]) {
			const int width = proportional_string_width(tooltip_text) + 7;
			if (ypos > LINESPACE + 32 && ypos + LINESPACE < display_get_clip_wh().yy) {
				display_ddd_proportional_clip(xpos, ypos - LOADINGBAR_HEIGHT - WAITINGBAR_HEIGHT + LINESPACE/2+2 + extra_y, width, 0, color, color_idx_to_rgb(COL_BLACK), tooltip_text, true);
				// (*)display_ddd_proportional_clip's height is LINESPACE/2+1+1
			}
		}
	}
}

// BG, 06.06.2009: added
void vehicle_t::finish_rd()
{
}

// BG, 06.06.2009: added
void vehicle_t::before_delete()
{
}

bool vehicle_t::is_maintenance_needed() const
{
	if (desc->get_maintenance_interval_km() == 0)
	{
		return last_maintenance_month + welt->get_settings().get_maintenance_interval_months() < welt->get_current_month();
	}
	return km_since_last_maintenance > desc->get_maintenance_interval_km();
}

bool vehicle_t::set_maintenance_due_for_testing(bool urgent)
{
	if (desc->get_maintenance_interval_km() == 0)
	{
		const uint32 interval = urgent
			? welt->get_settings().get_extended_maintenance_interval_months()
			: welt->get_settings().get_maintenance_interval_months();
		const uint32 current_month = welt->get_current_month();
		if (current_month <= interval)
		{
			return false;
		}
		last_maintenance_month = current_month - interval - 1;
		return true;
	}

	const uint32 interval = desc->get_maintenance_interval_km();
	km_since_last_maintenance = urgent ? (interval * 3) / 2 + 1 : interval + 1;
	return true;
}

bool vehicle_t::is_maintenance_urgently_needed() const
{
	if (desc->get_maintenance_interval_km() == 0)
	{
		return last_maintenance_month + welt->get_settings().get_extended_maintenance_interval_months() < welt->get_current_month();
	}
	return km_since_last_maintenance > ((desc->get_maintenance_interval_km() * 3) / 2);
}

bool vehicle_t::is_overhaul_due() const
{
	return is_any_overhaul_limit_reached(100, true);
}

bool vehicle_t::is_overhaul_nearly_due(uint8 percentage) const
{
	return percentage != 0 && is_any_overhaul_limit_reached(percentage, false);
}

// The single evaluation of the three overhaul limits. A descriptor limit of
// zero is disabled. The three limits are alternatives.
bool vehicle_t::is_any_overhaul_limit_reached(uint8 percentage, bool strictly_over) const
{
	const uint32 distance_limit = desc->get_max_distance_between_overhauls();
	const uint32 months_limit = desc->get_max_months_between_overhauls();
	const uint32 takeoffs_limit = desc->get_max_takeoffs();

	const auto reached = [percentage, strictly_over](uint32 value, uint32 limit) -> bool
	{
		if (limit == 0)
		{
			return false;
		}
		if (strictly_over)
		{
			return value > limit;
		}
		return (uint64)value * 100 >= (uint64)limit * percentage;
	};

	return reached(km_since_last_overhaul, distance_limit)
		|| reached(get_months_since_last_overhaul(), months_limit)
		|| reached(get_takeoffs_since_last_overhaul(), takeoffs_limit);
}

sint64 vehicle_t::get_maintenance_duration() const
{
	// Availability is the share of a vehicle's working life spent in active
	// service rather than in routine maintenance. The active-service time is
	// therefore the availability share of the active-service-plus-maintenance
	// cycle, and the maintenance time is the remaining share converted to the
	// same basis: active_service_time * (100 - availability) / availability.
	// The accumulator excludes depot storage, layover, maintenance and
	// overhaul. Clamp to 100 because a larger value is invalid, and to 1 to
	// avoid division by zero for a malformed descriptor value of 0.
	uint32 availability = min(get_availability(), (uint8)100);
	if (availability == 0)
	{
		availability = 1;
	}
	return ((sint64)active_service_time * (sint64)(100 - availability)) / (sint64)availability;
}

sint64 vehicle_t::get_overhaul_duration() const
{
	return (welt->ticks_per_world_month * (sint64)desc->get_overhaul_month_tenths()) / 10u;
}

sint64 vehicle_t::get_replenishment_duration() const
{
	if (desc->get_range() == 0)
	{
		return 0;
	}
	return welt->get_seconds_to_ticks(desc->get_replenishment_seconds());
}

void vehicle_t::maintain()
{
	// A vehicle that has been worked on is no longer unused.
	clear_second_hand_purchase();

	// Do not call replenish() recursively as this will trigger the wait
	reset_replenishment();
	// A depot is a replenishment point: top the tank up for the convoy's next
	// leg when the schedule gives one, or fill to capacity when it does not.
	uint64 leg_metres = 0;
	const bool leg_known = cnv != NULL && cnv->get_next_leg_metres(leg_metres);
	refuel_for_leg(leg_metres, leg_known);

	last_maintenance_time = welt->get_ticks();
	active_service_time = 0u;
	km_since_last_maintenance = 0;
	last_maintenance_month = welt->get_current_month();
}

bool vehicle_t::overhaul(convoi_t *context)
{
	convoi_t *c = context ? context : cnv;
	player_t* owner = get_owner();
	if (!owner && c)
	{
		// A vehicle must have an owner. If a takeover or an old save has left
		// the vehicle without one, fall back to the convoy owner rather than
		// dereferencing a null player when booking the overhaul.
		owner = c->get_owner();
		if (owner)
		{
			set_owner(owner);
		}
	}

	const vehicle_desc_t* upgrade = get_auto_upgrade();
	const sint64 overhaul_cost = get_overhaul_or_upgrade_cost();

	if (!owner || !owner->get_finance()->can_afford(overhaul_cost))
	{
		// Leave the vehicle due for overhaul. The caller decides whether to
		// hold the convoy in the depot (urgent maintenance) or continue.
		return false;
	}

	// A vehicle that has been overhauled is no longer unused.
	clear_second_hand_purchase();

	// Do not call maintain() recursively as this will trigger the wait
	reset_replenishment();
	km_since_last_maintenance = 0;
	last_maintenance_month = welt->get_current_month();
	last_maintenance_time = welt->get_ticks();
	active_service_time = 0u;

	// Players should probably need to split convoys before overhauls if they wish to overhaul only some vehicles (e.g., the locomotive). TODO: Consider UI implications for this.
	km_since_last_overhaul = 0;
	overhauls++;
	last_overhaul_month = welt->get_current_month();
	overhaul_time = welt->get_current_month();

	// TODO: Find a way of integrating the replacement system with this. Perhaps replace overrides overhauls?
	owner->book_vehicle_maintenance_one_off(-overhaul_cost);

	if (upgrade)
	{
		if (c && c->front() == this)
		{
			const char* cnv_name = c->get_name();
			if (strcmp(cnv_name, desc->get_name()) == 0)
			{
				c->set_name(upgrade->get_name());
			}
		}
		set_desc(upgrade);
	}

	// A depot is a replenishment point: top the tank up for the convoy's next
	// leg when the schedule gives one, or fill to capacity when it does not.
	// set_desc() has already clamped any fuel that does not fit a smaller new
	// tank; the top-up never reduces a tank that still holds more than the leg.
	{
		uint64 leg_metres = 0;
		const bool leg_known = cnv != NULL && cnv->get_next_leg_metres(leg_metres);
		refuel_for_leg(leg_metres, leg_known);
	}

	update_livery(c);
	return true;
}

const vehicle_desc_t* vehicle_t::get_auto_upgrade() const
{
	return do_not_auto_upgrade ? nullptr : desc->get_auto_upgrade_type();
}

sint64 vehicle_t::get_overhaul_cost() const
{
	const sint64 base_overhaul_cost = desc->get_initial_overhaul_cost();
	const sint64 max_overhaul_cost = desc->get_max_overhaul_cost();

	if (overhauls == 0 || max_overhaul_cost == base_overhaul_cost || max_overhaul_cost == 0)
	{
		return base_overhaul_cost;
	}

	// sigmoid() returns fixed point in [0, SIGMOID_SCALE]; divide by it to map
	// the [base_overhaul_cost, max_overhaul_cost] range.
	const uint64 overhaul_sigmoid = sigmoid(overhauls, desc->get_overhauls_before_max_cost());
	const sint64 overhaul_cost = (((max_overhaul_cost - base_overhaul_cost) * (sint64)overhaul_sigmoid) / SIGMOID_SCALE) + base_overhaul_cost;
	return overhaul_cost;
}

sint64 vehicle_t::get_overhaul_or_upgrade_cost() const
{
	const vehicle_desc_t* upgrade = get_auto_upgrade();
	return upgrade ? (sint64)upgrade->get_upgrade_price() : get_overhaul_cost();
}

bool vehicle_t::can_afford_overhaul() const
{
	player_t* owner = get_owner();
	return owner && owner->get_finance()->can_afford(get_overhaul_or_upgrade_cost());
}

void vehicle_t::add_active_service_time(uint32 ticks)
{
	if (ticks >= UINT32_MAX_VALUE - active_service_time)
	{
		active_service_time = UINT32_MAX_VALUE;
	}
	else
	{
		active_service_time += ticks;
	}
}

void vehicle_t::update_livery(convoi_t *context)
{
	convoi_t *c = context ? context : cnv;
	if (!c)
	{
		return;
	}

	// Only the owner may change a vehicle's livery. In a convoy whose vehicles
	// belong to more than one player, a vehicle owned by a player other than
	// the convoy's owner keeps the livery it wears.
	if (get_owner() != c->get_owner())
	{
		return;
	}

	const livery_scheme_t* const scheme = welt->get_settings().get_livery_scheme(c->get_livery_scheme_index());
	if (!scheme)
	{
		return;
	}
	const uint16 date = welt->get_timeline_year_month();
	const char* liv = scheme->get_latest_available_livery(date, desc);
	if (liv)
	{
		set_current_livery(liv);
		return;
	}
	// The current scheme has no livery available for this vehicle.
	if (scheme->is_available(date))
	{
		// If the scheme is still available, keep the current livery.
		return;
	}
	// The current scheme is no longer available and has no livery available
	// for this vehicle. Search the schemes in the order returned by
	// settings_t::get_livery_schemes() and use the first livery available for
	// this vehicle, as vehicle_builder_t::build() does. If no scheme has one,
	// use the default livery.
	const vector_tpl<livery_scheme_t*>* const schemes = welt->get_settings().get_livery_schemes();
	for (uint32 i = 0; i < schemes->get_count(); i++)
	{
		const livery_scheme_t* const fallback_scheme = schemes->get_element(i);
		const char* const fallback_livery = fallback_scheme->get_latest_available_livery(date, desc);
		if (fallback_livery)
		{
			set_current_livery(fallback_livery);
			return;
		}
	}
	set_current_livery("default");
}

uint8 vehicle_t::get_availability() const
{
	if (welt->get_settings().get_simplified_maintenance())
	{
		// Simplified maintenance does not simulate depot visits, so it must
		// not apply the wear that those visits would reset.
		return desc->get_starting_availability();
	}

	const uint8 base_availability = desc->get_starting_availability();
	if (km_since_last_overhaul <= desc->get_availability_decay_start_km())
	{
		return base_availability;
	}

	const uint8 min_availability = desc->get_minimum_availability();

	if (km_since_last_overhaul >= desc->get_max_distance_between_overhauls())
	{
		return min_availability;
	}

	if (min_availability >= base_availability)
	{
		// No decay to apply (also avoids an unsigned underflow below).
		return base_availability;
	}

	// The decay runs from the decay-start distance to the overhaul distance.
	// sigmoid() returns fixed point in [0, SIGMOID_SCALE]; dividing by it maps
	// the [min_availability, base_availability] availability range.
	const uint32 decay_start = desc->get_availability_decay_start_km();
	const uint64 availability_sigmoid = sigmoid(km_since_last_overhaul - decay_start, desc->get_max_distance_between_overhauls() - decay_start);
	const uint64 availability_loss = (((uint64)base_availability - (uint64)min_availability) * availability_sigmoid) / SIGMOID_SCALE;
	return base_availability - (uint8) availability_loss;
}

sint32 vehicle_t::get_running_cost(const karte_t* welt) const
{
	const sint32 base_cost = (sint32)desc->get_running_cost(welt); // This includes obsolescence increase

	if (welt->get_settings().get_simplified_maintenance())
	{
		// Simplified maintenance has no overhaul visits to reset the wear
		// increase, so charge only the base running cost.
		return base_cost;
	}

	if (km_since_last_overhaul <= desc->get_availability_decay_start_km() || desc->get_max_distance_between_overhauls() == 0)
	{
		return base_cost;
	}

	const sint32 max_cost = (sint32)desc->get_max_running_cost(welt);

	if (max_cost <= base_cost)
	{
		// No increase to apply (also avoids an unsigned underflow below).
		return base_cost;
	}

	if (km_since_last_overhaul >= desc->get_max_distance_between_overhauls())
	{
		return max_cost;
	}

	// The increase runs from the decay-start distance to the overhaul distance.
	// sigmoid() returns fixed point in [0, SIGMOID_SCALE]; dividing by it maps
	// the [base_cost, max_cost] running-cost range.
	const uint32 decay_start = desc->get_availability_decay_start_km();
	const uint64 cost_sigmoid = sigmoid(km_since_last_overhaul - decay_start, desc->get_max_distance_between_overhauls() - decay_start);
	const uint64 cost_increase = (((uint64)max_cost - (uint64)base_cost) * cost_sigmoid) / SIGMOID_SCALE;
	return base_cost + (sint32)cost_increase;
}

bool vehicle_t::is_wear_affecting_vehicle() const
{
	if (welt->get_settings().get_simplified_maintenance())
	{
		return false;
	}
	return km_since_last_overhaul > desc->get_availability_decay_start_km();
}

void vehicle_t::rdwr_fuel_mass(loadsave_t *file)
{
	if (file->is_version_ex_atleast(15, 34))
	{
		for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
		{
			file->rdwr_long(fuel_mass_kg[mode]);
		}
		// The fractional part of the burned mass below one kilogramme. It is not
		// a second mass: without it a reload would drop up to one kilogramme of
		// burn per mode and the mass would diverge from the peers' value.
		for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
		{
			sint64 fraction = file->is_saving() ? (sint64)fuel_burn_fraction[mode] : 0;
			file->rdwr_longlong(fraction);
			if (file->is_loading())
			{
				fuel_burn_fraction[mode] = fraction > 0 ? (uint64)fraction : 0;
			}
		}
	}
	else if (file->is_loading())
	{
		// A save at revision 33 or earlier has no fuel-mass state. The vehicle
		// loads with an empty tank and refuels at its next replenishment point.
		for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
		{
			fuel_mass_kg[mode] = 0;
		}
	}
	if (file->is_loading())
	{
		// The fuel mass is part of the single live mass, and the cargo read above
		// already set sum_weight from the tare and the cargo.
		recalculate_sum_weight();
		fuel_mass_at_summary_kg = get_fuel_mass_kg();
	}
}

uint32 vehicle_t::get_km_since_last_replenish() const
{
	uint32 total = 0;
	const uint8 count = desc->get_traction_mode_count();
	for (uint8 mode = 0; mode < count; mode++)
	{
		if (desc->is_consumable_traction_mode(mode) && desc->get_mode_range(mode) > 0)
		{
			total += km_since_last_replenish[mode];
		}
	}
	return total;
}

uint16 vehicle_t::get_remaining_range() const
{
	uint32 total = 0;
	const uint8 count = desc->get_traction_mode_count();
	for (uint8 mode = 0; mode < count; mode++)
	{
		if (!desc->is_consumable_traction_mode(mode))
		{
			continue;
		}
		const uint16 range = desc->get_mode_range(mode);
		if (range == 0)
		{
			// This mode has no range limit, so the vehicle never runs out.
			return 0;
		}
		if (km_since_last_replenish[mode] < range)
		{
			total += range - km_since_last_replenish[mode];
		}
	}
	return (uint16)min(total, 65535u);
}

bool vehicle_t::needs_replenishment() const
{
	if (!has_limited_range())
	{
		return false;
	}
	const uint8 count = desc->get_traction_mode_count();
	for (uint8 mode = 0; mode < count; mode++)
	{
		if (desc->is_consumable_traction_mode(mode)
			&& desc->get_mode_range(mode) > 0
			&& km_since_last_replenish[mode] > 0)
		{
			return true;
		}
	}
	return false;
}

void vehicle_t::step_km(uint32 km)
{
	km_since_new += km;
	km_since_last_overhaul += km;
	km_since_last_maintenance += km;

	// Each consumable mode has its own counter, so diesel range falls only
	// while the consist runs on diesel, and battery range only while it runs on
	// battery.
	const vehicle_desc_t::engine_t mode = cnv != NULL ? cnv->get_traction_mode() : desc->get_engine_type();
	const uint8 mode_index = desc->get_mode_index(mode);
	if (mode_index != 0xFF && desc->is_consumable_traction_mode(mode_index))
	{
		km_since_last_replenish[mode_index] += km;
	}
}

// Recharge every traction mode whose replenishment method draws from the
// electrified way, at the same rate as a depot replenishment: the full range
// over replenishment_seconds.
void vehicle_t::replenish_from_electric_way(uint32 ticks)
{
	if (cnv == NULL || !cnv->is_using_electric_power() || !desc->get_recharge_from_electrified_way())
	{
		return;
	}
	const weg_t *const way = get_weg();
	if (way == NULL || !way->is_electrified())
	{
		return;
	}
	const sint64 replenishment_ticks = welt->get_seconds_to_ticks(desc->get_replenishment_seconds());
	const uint8 count = desc->get_traction_mode_count();
	for (uint8 mode = 0; mode < count; mode++)
	{
		if (!desc->is_consumable_traction_mode(mode)
			|| desc->get_mode_replenish_method(mode) != vehicle_desc_t::replenish_from_electrified_way)
		{
			continue;
		}
		const uint16 range = desc->get_mode_range(mode);
		if (range == 0 || km_since_last_replenish[mode] == 0)
		{
			replenish_ticks[mode] = 0;
			continue;
		}
		if (replenishment_ticks <= 0)
		{
			km_since_last_replenish[mode] = 0;
			replenish_ticks[mode] = 0;
			continue;
		}
		const uint32 ticks_per_km = (uint32)max((sint64)1, replenishment_ticks / (sint64)range);
		replenish_ticks[mode] += ticks;
		while (replenish_ticks[mode] >= ticks_per_km && km_since_last_replenish[mode] > 0)
		{
			replenish_ticks[mode] -= ticks_per_km;
			--km_since_last_replenish[mode];
		}
		if (km_since_last_replenish[mode] == 0)
		{
			replenish_ticks[mode] = 0;
		}
	}
}

float32e8_t vehicle_t::get_physics_probe_fuel_charge() const
{
	const vehicle_desc_t::engine_t mode = cnv != NULL ? cnv->get_traction_mode() : desc->get_engine_type();
	const uint8 mode_index = desc->get_mode_index(mode);
	if (mode_index == 0xFF)
	{
		return float32e8_t::zero;
	}
	return float32e8_t((uint32)fuel_used_this_trip)
		+ float32e8_t(fuel_remainder_milli[mode_index], 1000);
}

float32e8_t vehicle_t::get_fuel_aux_rate(uint8 mode_index) const
{
	// The auxiliary draw is a measured per-mode value in the mode's fuel unit
	// per hour. There is no derived default and no waytype, freight or aircraft
	// special case: a mode whose pakset declares no rate burns no auxiliary.
	return float32e8_t(desc->get_aux_fuel_per_hour(mode_index));
}

uint32 vehicle_t::get_fuel_mass_kg() const
{
	uint32 total = 0;
	for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
	{
		total += fuel_mass_kg[mode];
	}
	return total;
}

void vehicle_t::recalculate_sum_weight()
{
	if (desc == NULL)
	{
		return;
	}
	sum_weight = desc->get_weight() + get_cargo_weight() + get_fuel_mass_kg();
}

void vehicle_t::refuel_for_leg(uint64 leg_metres, bool leg_known)
{
	if (desc == NULL)
	{
		return;
	}
	const settings_t &settings = welt->get_settings();
	for (uint8 mode = 0; mode < desc->get_traction_mode_count(); mode++)
	{
		uint32 numerator = 0;
		uint32 denominator = 1;
		const uint64 capacity_units = desc->get_tank_capacity(mode);
		if (!desc->get_fuel_unit_mass_ratio(mode, numerator, denominator) || capacity_units == 0)
		{
			// An energy mode, a mode with no declared tank, or a volume fuel
			// with no declared density carries no consumable mass.
			fuel_mass_kg[mode] = 0;
			fuel_burn_fraction[mode] = 0;
			continue;
		}
		const uint32 tank_kg = desc->get_fuel_mass_kg(mode, (uint64)capacity_units * 1000);
		uint32 target_kg = tank_kg;
		if (leg_known)
		{
			// The reference burn is per kilometre, so burn * metres is the trip
			// fuel in thousandths of a unit: burn * (metres / 1000) * 1000.
			const uint32 reference_burn = desc->get_reference_fuel_per_km(mode);
			const uint64 trip_milli = (uint64)reference_burn * leg_metres;
			const uint64 percent_milli = trip_milli * (uint64)settings.get_fuel_reserve_percent() / 100;
			const uint32 reserve_speed = settings.get_fuel_reserve_speed_kmh() != 0
				? settings.get_fuel_reserve_speed_kmh()
				: desc->get_mode_topspeed(mode);
			// The time reserve is the reference burn at the reserve speed for
			// the reserve minutes, in thousandths of a unit.
			const uint64 time_milli = ((uint64)reference_burn * (uint64)reserve_speed
				* (uint64)settings.get_fuel_reserve_minutes() * 1000 + 30) / 60;
			const uint32 leg_kg = desc->get_fuel_mass_kg(mode, trip_milli + percent_milli + time_milli);
			target_kg = leg_kg > tank_kg ? tank_kg : leg_kg;
		}
		// Refuelling tops up: fuel already aboard above the leg requirement is
		// kept. A mass above the tank, which a descriptor change could leave, is
		// clamped to the tank. The sub-kilogramme burn fraction is retained
		// because the mass state it belongs to is retained.
		const uint32 retained = fuel_mass_kg[mode] > target_kg ? fuel_mass_kg[mode] : target_kg;
		fuel_mass_kg[mode] = retained > tank_kg ? tank_kg : retained;
	}
	recalculate_sum_weight();
	note_fuel_mass_change();
}

void vehicle_t::note_fuel_mass_change()
{
	if (cnv == NULL)
	{
		return;
	}
	const uint32 total = get_fuel_mass_kg();
	const uint32 difference = total > fuel_mass_at_summary_kg
		? total - fuel_mass_at_summary_kg
		: fuel_mass_at_summary_kg - total;
	if (difference >= FUEL_MASS_INVALIDATE_KG)
	{
		cnv->invalidate_weight_summary();
		fuel_mass_at_summary_kg = total;
	}
}

void vehicle_t::burn_fuel_mass(uint8 mode_index, sint64 milli)
{
	if (milli <= 0 || desc == NULL)
	{
		// A regenerative credit does not add fuel mass to a consumable mode.
		return;
	}
	uint32 numerator = 0;
	uint32 denominator = 1;
	if (!desc->get_fuel_unit_mass_ratio(mode_index, numerator, denominator))
	{
		return;
	}
	// Accumulate the burn in the mass ratio's denominator so that a frame whose
	// charge is below one kilogramme is not lost: one kilogramme is denominator
	// units, and only whole kilogrammes are deducted from fuel_mass_kg.
	const uint64 total = fuel_burn_fraction[mode_index] + (uint64)milli * (uint64)numerator;
	const uint64 whole = total / (uint64)denominator;
	fuel_burn_fraction[mode_index] = total % (uint64)denominator;
	if (whole == 0)
	{
		return;
	}
	// The tank cannot go below empty. The charge is still booked, and the
	// existing range and replenishment system is what stops a vehicle that has
	// run out of fuel.
	const uint32 deducted = whole >= fuel_mass_kg[mode_index]
		? fuel_mass_kg[mode_index]
		: (uint32)whole;
	fuel_mass_kg[mode_index] -= deducted;
	// The live mass falls by exactly the fuel deducted. It is not recomputed
	// from tare and cargo here, which would cost a cargo walk on every frame and
	// is not needed: every cargo change and every refuel already sets it from
	// the three parts.
	sum_weight = deducted >= sum_weight ? 0 : sum_weight - deducted;
	note_fuel_mass_change();
}

void vehicle_t::charge_standing_aux(const float32e8_t &seconds)
{
	if (desc == NULL || seconds <= float32e8_t::zero || is_mothballed)
	{
		return;
	}
	const vehicle_desc_t::engine_t mode = cnv != NULL ? cnv->get_traction_mode() : desc->get_engine_type();
	const uint8 mode_index = desc->get_mode_index(mode);
	if (mode_index == 0xFF)
	{
		// A hauled vehicle that does not support the active mode supplies no
		// traction and burns no traction auxiliary.
		return;
	}
	const float32e8_t rate = get_fuel_aux_rate(mode_index);
	if (rate.is_zero())
	{
		return;
	}
	const float32e8_t charge_milli = rate * seconds * 1000 / 3600;
	// Round to the nearest thousandth away from zero, as the movement charge
	// does, so a long stop does not systematically lose its fraction.
	const sint64 milli = (charge_milli >= 0
		? charge_milli + float32e8_t::half
		: charge_milli - float32e8_t::half).to_sint64();
	if (milli == 0)
	{
		return;
	}
	const uint32 whole = add_fuel_remainder(mode_index, milli);
	if (fuel_used_this_trip > UINT32_MAX_VALUE - whole)
	{
		dbg->fatal("vehicle_t::charge_standing_aux", "fuel charge overflow");
	}
	fuel_used_this_trip += whole;
}

void vehicle_t::set_physics_probe_fuel_mass(uint8 mode, uint32 kg)
{
	if (mode >= vehicle_desc_t::MAX_TRACTION_MODES)
	{
		return;
	}
	const uint32 capacity = desc != NULL
		? desc->get_fuel_mass_kg(mode, (uint64)desc->get_tank_capacity(mode) * 1000)
		: 0;
	const uint32 previous = fuel_mass_kg[mode];
	fuel_mass_kg[mode] = kg > capacity ? capacity : kg;
	fuel_burn_fraction[mode] = 0;
	// Adjust the live mass by the change, so a harness-controlled dry mass that
	// is not the bare tare survives the write.
	if (fuel_mass_kg[mode] >= previous)
	{
		sum_weight += fuel_mass_kg[mode] - previous;
	}
	else
	{
		const uint32 deducted = previous - fuel_mass_kg[mode];
		sum_weight = deducted >= sum_weight ? 0 : sum_weight - deducted;
	}
	fuel_mass_at_summary_kg = get_fuel_mass_kg();
}

uint32 vehicle_t::add_fuel_remainder(uint8 mode_index, sint64 milli)
{
	// The fuel-mass state is reduced by this frame's exact charge, including
	// the part below one whole fuel unit. The whole-unit accumulator below is
	// only the money-booking mechanism and must not gate the mass change.
	burn_fuel_mass(mode_index, milli);

	const sint64 total = milli + (sint64)fuel_remainder_milli[mode_index];
	if (total < 0)
	{
		// A braking or descending frame may regenerate more than it charges.
		// Carry the whole credit forward so that later frames consume it.
		// No negative charge is booked to the player. Saturate at the width
		// of the accumulator rather than overflowing.
		fuel_remainder_milli[mode_index] = total < -(sint64)SINT32_MAX_VALUE - 1
			? -(sint32)SINT32_MAX_VALUE - 1
			: (sint32)total;
		return 0;
	}
	fuel_remainder_milli[mode_index] = (sint32)(total % 1000);
	const sint64 whole = total / 1000;
	if (whole > UINT32_MAX_VALUE)
	{
		dbg->fatal("vehicle_t::add_fuel_remainder", "fuel charge overflow");
	}
	return (uint32)whole;
}

void vehicle_t::add_fuel_charge(const float32e8_t &charge)
{
	const vehicle_desc_t::engine_t mode = cnv != NULL ? cnv->get_traction_mode() : desc->get_engine_type();
	const uint8 mode_index = desc->get_mode_index(mode);
	if (mode_index == 0xFF)
	{
		return;
	}
	const float32e8_t charge_milli = charge * 1000;
	// Round to the nearest thousandth away from zero. Adding a positive half
	// to a negative charge would round towards zero and lose up to a
	// thousandth per vehicle per frame.
	const sint64 milli = (charge_milli >= 0
		? charge_milli + float32e8_t::half
		: charge_milli - float32e8_t::half).to_sint64();
	const uint32 whole = add_fuel_remainder(mode_index, milli);
	if (fuel_used_this_trip > UINT32_MAX_VALUE - whole)
	{
		dbg->fatal("vehicle_t::add_fuel_charge", "fuel charge overflow");
	}
	fuel_used_this_trip += whole;
}

uint32 vehicle_t::calc_fuel_consumption(sint32 steps)
{
	const vehicle_desc_t::engine_t mode = cnv != NULL ? cnv->get_traction_mode() : desc->get_engine_type();
	const uint8 mode_index = desc->get_mode_index(mode);
	if (mode_index == 0xFF)
	{
		// This vehicle is being hauled; it supplies no traction or fuel.
		return 0;
	}
	if (steps <= 0 || desc->get_mode_power(mode_index) == 0)
	{
		return 0;
	}
	const float32e8_t sfc = desc->get_specific_fuel_consumption(mode_index);
	if (sfc.is_zero())
	{
		// A mode with neither a measured specific consumption nor a reference
		// burn charges nothing.
		return 0;
	}

	// Only the states that call convoy_t::calc_move() have a current
	// fuel_step_t. Positioning moves in other states must not read a stale
	// work value.
	const int state = cnv->get_state();
	if (state != convoi_t::DRIVING && state != convoi_t::LEAVING_DEPOT)
	{
		return 0;
	}

	const convoi_t::fuel_step_t &step = cnv->get_fuel_step();
	if (step.distance <= float32e8_t::zero || step.seconds <= float32e8_t::zero)
	{
		return 0;
	}
	const float32e8_t step_distance = welt->get_settings().meters_to_steps(step.distance);
	if (step_distance <= float32e8_t::zero)
	{
		return 0;
	}
	const float32e8_t travelled((uint32)steps);
	// The movement code moves whole vehicle steps but carries the sub-step
	// remainder in sp_soll, so a frame may drive more or less than one
	// frame's worth of distance. Charging the distance actually driven
	// therefore recovers the work of a frame whose step count rounded down
	// when the carry is driven later, and charges no work twice.
	const float32e8_t distance_share = travelled / step_distance;

	float32e8_t positive_work = float32e8_t::zero;
	float32e8_t braking_work = float32e8_t::zero;
	if (step.braking)
	{
		if (step.work < float32e8_t::zero)
		{
			braking_work = -step.work;
		}
	}
	else if (step.work > float32e8_t::zero)
	{
		positive_work = step.work;
	}
	else
	{
		braking_work = -step.work;
	}

	const float32e8_t traction_share = cnv->get_fuel_traction_share(*this);
	const float32e8_t regen(desc->get_regen_braking_percent(mode_index), 100);
	float32e8_t charge_work = positive_work - regen * braking_work;
	if (desc->is_specific_fuel_consumption_at_output(mode_index))
	{
		// fuel_per_kwh is per engine or motor output kWh. Convert the rail work
		// through the same transmission the movement's effective power uses. A
		// zero transmission means the vehicle supplies no drive, so there is no
		// output work to charge.
		const float32e8_t transmission = desc->get_transmission_factor(mode_index);
		charge_work = transmission.is_zero()
			? float32e8_t::zero
			: charge_work / transmission;
	}
	const float32e8_t work_charge = sfc * traction_share
		* charge_work / 3600000;
	// Only the work is charged here. The auxiliary is charged per unit time by
	// vehicle_t::charge_standing_aux() from the convoy's sync step, in every
	// in-service state, so it is neither tied to the distance share nor charged
	// twice when a frame both moves and stands.
	const float32e8_t charge = distance_share * work_charge;
	const float32e8_t charge_milli = charge * 1000;
	// Round to the nearest thousandth away from zero, so a regenerative
	// braking credit is not systematically reduced.
	const sint64 milli = (charge_milli >= 0
		? charge_milli + float32e8_t::half
		: charge_milli - float32e8_t::half).to_sint64();
	return add_fuel_remainder(mode_index, milli);
}

void vehicle_t::consume_fuel(sint32 steps)
{
	// Note that the fuel charging system is unit agnostic.
	if (cnv->get_akt_speed() > 30) // Necessary to prevent spurious fuel use on reversing.
	{
		const uint32 whole = calc_fuel_consumption(steps);
		if (fuel_used_this_trip > UINT32_MAX_VALUE - whole)
		{
			dbg->fatal("vehicle_t::consume_fuel", "fuel charge overflow");
		}
		fuel_used_this_trip += whole;
	}
}

void vehicle_t::book_fuel_consumption()
{
	// For battery traction, this is the electricity cost scaled up by the
	// battery round-trip efficiency (vehicle_desc_t::get_fuel_cost_per_unit).
	const vehicle_desc_t::engine_t mode = cnv != NULL ? cnv->get_traction_mode() : desc->get_engine_type();
	const uint8 mode_index = desc->get_mode_index(mode);
	const sint64 fuel_cost_per_unit = mode_index == 0xFF ? 0 : desc->get_fuel_cost_per_unit(mode_index);
	const uint32 divider = welt->get_settings().get_fuel_unit_cost_divider();
	const sint64 fuel_cost = divider > 0 ? -(fuel_cost_per_unit * fuel_used_this_trip) / divider : 0;
	const sint64 duty_per_unit = mode_index == 0xFF ? 0 : desc->get_fuel_duty_per_unit(mode_index);
	const sint64 fuel_duty = divider > 0 ? -(duty_per_unit * fuel_used_this_trip) / divider : 0;

	cnv->book(fuel_cost + fuel_duty, convoi_t::CONVOI_OPERATIONS);
	if (cnv->get_owner() != NULL)
	{
		cnv->get_owner()->book_fuel_costs(fuel_cost, desc->get_waytype());
		if (fuel_duty != 0)
		{
			cnv->get_owner()->book_fuel_duty(fuel_duty, desc->get_waytype());
		}
	}

	fuel_used_this_trip = 0;
}

void display_convoy_handle_catg_imgs(scr_coord_val xp, scr_coord_val yp, const convoi_t *cnv, bool draw_background)
{
	if (cnv) {
		scr_coord_val offset_x = 2;
		const PIXVAL base_color = color_idx_to_rgb(cnv->get_owner()->get_player_color1()+4);
		PIXVAL bg_color, frame_color;
		if (draw_background) {
			bg_color    = display_blend_colors(color_idx_to_rgb(COL_WHITE), base_color, 25);
			frame_color = display_blend_colors(base_color, color_idx_to_rgb(COL_WHITE), 25);
		}
		for (uint8 catg_index = 0; catg_index < goods_manager_t::get_max_catg_index(); catg_index++) {
			if (!cnv->get_goods_catg_index().is_contained(catg_index)) {
				continue;
			}
			// draw background
			if (draw_background) {
				display_fillbox_wh_rgb(xp+offset_x, yp+2, D_FIXED_SYMBOL_WIDTH+2, D_FIXED_SYMBOL_WIDTH+2, bg_color, true);
			}

			display_color_img(goods_manager_t::get_info_catg_index(catg_index)->get_catg_symbol(), xp+offset_x+2, yp+3, 0, false, true);
			offset_x += 12;
			if (!skinverwaltung_t::goods_categories && (catg_index!=goods_manager_t::INDEX_PAS && catg_index!=goods_manager_t::INDEX_MAIL)) {
				// pakset cannot distinguish the type of freight catgs => Exit when one is found
				break;
			}
		}
		// draw border
		if (draw_background && offset_x > 2) {
			display_ddd_box_rgb(xp,   yp,   offset_x+3, D_FIXED_SYMBOL_WIDTH+4, frame_color, frame_color, true);
			display_ddd_box_rgb(xp+1, yp+1, offset_x+1, D_FIXED_SYMBOL_WIDTH+2, base_color,  base_color,  true);
		}
	}
}

void vehicle_t::mothball()
{
	// Assumptions: the vehicle will be in a depot.

	if (is_mothballed || get_convoi() || get_desc()->get_engine_type() == vehicle_desc_t::engine_t::bio)
	{
		// Horses cannot be mothballed
		return;
	}

	player_t* owner = get_owner();
	if (!owner)
	{
		return;
	}

	is_mothballed = true;

	// Monthly fixed costs are no longer charged for a mothballed vehicle (depot_t::new_month skips it),
	// but charge the player one month's maintenance for doing so.
	owner->book_vehicle_maintenance(-get_fixed_cost(welt), get_waytype());
}

void vehicle_t::un_mothball()
{
	// Assumptions: the vehicle will be in a depot.
	if (!is_mothballed)
	{
		return;
	}

	is_mothballed = false;

	if (player_t* owner = get_owner())
	{
		owner->book_vehicle_maintenance(-get_fixed_cost(welt), get_waytype()); // Charge the player for unmothballing the same as for mothballing
	}
}

bool vehicle_t::desc_matches_rule(const vehicle_desc_t *desc, uint8 catg_index, const vehicle_description_element &vde)
{
	if (catg_index != consist_order_element_t::any_catg_index
		&& catg_index != desc->get_freight_type()->get_catg_index())
	{
		return false;
	}

	if (!(vde.min_catering <= desc->get_catering_level() && vde.max_catering >= desc->get_catering_level() &&
		vde.min_brake_force <= desc->get_brake_force() && vde.max_brake_force >= desc->get_brake_force() &&
		vde.min_weight <= desc->get_weight() && vde.max_weight >= desc->get_weight() &&
		// Axle load must lie within the allowed window. (The original compared
		// max_axle_load <= axle_load and never consulted min_axle_load, which
		// also broke the rule editor's attainability check.)
		vde.min_axle_load <= desc->get_axle_load() && vde.max_axle_load >= desc->get_axle_load() &&
		vde.min_capacity <= desc->get_total_capacity() && vde.max_capacity >= desc->get_total_capacity() &&
		vde.min_running_cost <= desc->get_running_cost() && vde.max_running_cost >= desc->get_running_cost() &&
		vde.min_fixed_cost <= desc->get_fixed_cost() && vde.max_fixed_cost >= desc->get_fixed_cost() &&
		vde.min_staff_hundredths <= desc->get_total_staff_hundredths() && vde.max_staff_hundredths >= desc->get_total_staff_hundredths() &&
		vde.min_drivers <= desc->get_total_drivers() && vde.max_drivers >= desc->get_total_drivers()))
	{
		return false;
	}

	// A rule engine_type of MAX_TRACTION_TYPE means "any engine". The
	// performance bounds apply when any one traction mode meets all of them.
	for (uint8 mode = 0; mode < desc->get_traction_mode_count(); mode++)
	{
		if (vde.engine_type != vehicle_desc_t::MAX_TRACTION_TYPE
			&& vde.engine_type != (uint8)desc->get_engine_type(mode))
		{
			continue;
		}
		if (vde.min_range <= desc->get_range(mode) && vde.max_range >= desc->get_range(mode)
			&& vde.min_power <= desc->get_power(mode) && vde.max_power >= desc->get_power(mode)
			&& vde.min_tractive_effort <= desc->get_tractive_effort(mode) && vde.max_tractive_effort >= desc->get_tractive_effort(mode)
			&& vde.min_topspeed <= desc->get_topspeed(mode) && vde.max_topspeed >= desc->get_topspeed(mode)
			&& vde.min_fuel_per_km <= desc->get_reference_fuel_per_km(mode) && vde.max_fuel_per_km >= desc->get_reference_fuel_per_km(mode))
		{
			return true;
		}
	}
	return false;
}


bool vehicle_t::matches_consist_order_element(const consist_order_element_t& element, uint32 priority) const
{
	if (priority >= element.get_count())
	{
		return false;
	}
	const vehicle_description_element& vde = element.get_vehicle_description(priority);

	if ((vde.load_requirement == vehicle_description_element::load_only_loaded && get_total_cargo() == 0)
		|| (vde.load_requirement == vehicle_description_element::load_only_empty && get_total_cargo() != 0))
	{
		return false;
	}

	if (vde.empty && !vde.specific_vehicle)
	{
		// This is a wildcard alternative, not an optional slot.
		return true;
	}

	if (vde.specific_vehicle)
	{
		// A specific vehicle is named: no rule may substitute for it. The class
		// requirement still applies, because a vehicle's class can be reassigned
		// in service.
		return vde.specific_vehicle == desc && vde.must_carry_class <= get_min_class();
	}

	// must_carry_class needs the instance (accommodations may be reassigned);
	// the descriptor-level remainder lives in desc_matches_rule.
	return desc_matches_rule(desc, element.get_catg_index(), vde)
		&& vde.must_carry_class <= get_min_class();
}
