/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdlib.h>
#include <algorithm>
#include <cmath>

#include "macros.h" // for clamp
#include "simdebug.h"
#include "simunits.h"
#include "simworld.h"
#include "simware.h"
#include "player/finance.h" // convert_money
#include "player/simplay.h"
#include "simconvoi.h"
#include "simhalt.h"
#include "simdepot.h"
#include "gui/simwin.h"
#include "simmenu.h"
#include "simcolor.h"
#include "simmesg.h"
#include "simintr.h"
#include "simlinemgmt.h"
#include "simline.h"

#include "gui/minimap.h"
#include "gui/convoi_info_t.h"
#include "gui/schedule_gui.h"
#include "gui/depot_frame.h"
#include "gui/replace_frame.h"
#include "gui/messagebox.h"
#include "gui/convoi_detail_t.h"
#include "gui/vehicle_class_manager.h"
#include "boden/grund.h"
#include "boden/wege/schiene.h" // for railblocks
#include "boden/wege/strasse.h"

#include "bauer/vehikelbauer.h"

#include "descriptor/vehicle_desc.h"
#include "descriptor/roadsign_desc.h"
#include "descriptor/building_desc.h"

#include "dataobj/schedule.h"
#include "dataobj/route.h"
#include "dataobj/loadsave.h"
#include "dataobj/replace_data.h"
#include "dataobj/translator.h"
#include "dataobj/environment.h"
#include "dataobj/livery_scheme.h"

#include "display/viewport.h"

#include "obj/crossing.h"
#include "obj/roadsign.h"
#include "obj/wayobj.h"
#include "obj/signal.h"

#include "vehicle/vehicle.h"
#include "vehicle/overtaker.h"

#include "utils/simstring.h"
#include "utils/cbuffer_t.h"

#include "vehicle/air_vehicle.h"
#include "vehicle/rail_vehicle.h"
#include "vehicle/road_vehicle.h"
#include "vehicle/water_vehicle.h"

#include "convoy.h"

#include "descriptor/goods_desc.h"

#ifdef MULTI_THREAD
#include "utils/simthread.h"
static pthread_mutex_t step_convois_mutex = PTHREAD_MUTEX_INITIALIZER;
#endif

//#if _MSC_VER
//#define snprintf _snprintf
//#endif

#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <xmmintrin.h>
#define CONVOY_PREFETCH_T0(addr) _mm_prefetch(reinterpret_cast<const char *>(addr), _MM_HINT_T0)
#elif defined(__GNUC__) || defined(__clang__)
#define CONVOY_PREFETCH_T0(addr) __builtin_prefetch((addr), 0, 3)
#else
#define CONVOY_PREFETCH_T0(addr) ((void)(addr))
#endif

/*
 * Waiting time for loading (ms)
 */
#define WTT_LOADING 500

karte_ptr_t convoi_t::welt;

static uint64 calc_coordinate_leg_steps(const koord3d &from, const koord3d &to);
static uint64 calc_route_steps(const route_t &route);

/*
 * Debugging helper - translate state value to human readable name
 */
static const char * state_names[] =
{
	"INITIAL",
	"EDIT_SCHEDULE",
	"ROUTING_1",
	"ROUTING_2",
	"",
	"NO_ROUTE",
	"DRIVING",
	"LOADING",
	"WAITING_FOR_CLEARANCE",
	"WAITING_FOR_CLEARANCE_ONE_MONTH",
	"CAN_START",
	"CAN_START_ONE_MONTH",
	"SELF_DESTRUCT",
	"WAITING_FOR_CLEARANCE_TWO_MONTHS",
	"CAN_START_TWO_MONTHS",
	"LEAVING_DEPOT",
	"ENTERING_DEPOT",
	"REVERSING",
	"OUT_OF_RANGE",
	"EMERGENCY_STOP",
	"ROUTE_JUST_FOUND",
	"NO_ROUTE_TOO_COMPLEX",
	"WAITING_FOR_LOADING_THREE_MONTHS",
	"WAITING_FOR_LOADING_FOUR_MONTHS",
	"REPLENISHING",
	"MAINTENANCE",
	"OVERHAUL",
	"AWAITING_TRIGGER",
	"LAYOVER",
	"SHUNTING",
	"AWAITING_RECOMBINATION"
};

static_assert(sizeof(state_names) / sizeof(state_names[0]) == convoi_t::MAX_STATES,
	"state_names must cover every convoi_t::states value; a new state also needs a case in convoi_t::sync_step().");

// The states in which the crew work and staff wages accrue. Depot storage
// (INITIAL), schedule editing, layover, maintenance and overhaul are the
// states in which no staff wages accrue.
static bool is_active_service_state(convoi_t::states s)
{
	return s != convoi_t::INITIAL && s != convoi_t::EDIT_SCHEDULE && s != convoi_t::LAYOVER
		&& s != convoi_t::MAINTENANCE && s != convoi_t::OVERHAUL;
}


bool convoi_t::is_in_active_service() const
{
	return is_active_service_state(state.load());
}


void convoi_t::set_state(uint16 new_state)
{
	assert(new_state < MAX_STATES);
	const states old_state = state.load();
	const states next_state = (states)new_state;
	if (old_state == next_state)
	{
		return;
	}
	const bool old_active = is_active_service_state(old_state);
	const bool next_active = is_active_service_state(next_state);
	if (old_active && !next_active)
	{
		// Settle the wages accrued in active service before leaving it.
		book_salaries();
	}
	state = next_state;
	if (!old_active || !next_active)
	{
		// Start a new salary period when service resumes, and discard the time
		// spent in a non-service state.
		last_salary_point_ticks = welt->get_ticks();
	}
}


void convoi_t::set_state_for_testing(uint16 new_state)
{
	set_state(new_state);
}


void convoi_t::backdate_salary_point_for_testing(sint64 elapsed_ticks)
{
	last_salary_point_ticks = welt->get_ticks() - elapsed_ticks;
}


void convoi_t::book_salaries_for_testing()
{
	book_salaries();
}


// Reset some values.  Used in init and replacing.
void convoi_t::reset()
{
	is_electric = false;
	traction_mode = vehicle_desc_t::unknown;
	traction_types = 0;
	//sum_gesamtweight = sum_weight = 0;
	previous_delta_v = 0;

	withdraw = false;
	has_obsolete = false;
	no_load = false;
	depot_when_empty = false;
	reverse_schedule = false;

	jahresgewinn = 0;

	set_akt_speed(0);          // momentane Geschwindigkeit / current speed
	sp_soll = 0;
	accelerating = false;
	moved_since_smoke = false;
	akt_speed_soll_unlimited = 0;
	following_cap_active = false;
	//brake_speed_soll = 2147483647; // ==SPEED_UNLIMITED

	highest_axle_load = 0;
	longest_min_loading_time = 0;
	longest_max_loading_time = 0;
	current_loading_time = 0;
	clear_departures();
	for(uint8 i = 0; i < MAX_CONVOI_COST; i ++)
	{
		rolling_average[i] = 0;
		rolling_average_count[i] = 0;
	}

	conditions_bitfield = 0;
	own_route_distance_cache.clear();
	route_cache_pending = false;
	route_cache_from_index = 0;
	route_cache_from_reversed = false;
}

void convoi_t::init(player_t *player)
{
	owner = player;

	schedule = NULL;
	replace = NULL;
	schedule_target = koord3d::invalid;
	line = linehandle_t();

	reset();

	vehicle_count = 0;
	steps_driven = -1;
	wait_lock = 0;
	wait_lock_next_step = 0;
	deferred_message = defer_none;
	deferred_message_pos = koord3d::invalid;
	go_on_ticks = WAIT_INFINITE;
	// No stop has been reached yet. convoi_t::check_departure() and the
	// storage-visit timer in convoi_t::start() read this member, so it must
	// not start as garbage.
	arrival_time = WAIT_INFINITE;

	requested_change_lane = false;

	jahresgewinn = 0;
	total_distance_traveled = 0;
	steps_since_last_odometer_increment = 0;

	//distance_since_last_stop = 0;
	//sum_speed_limit = 0;
	//maxspeed_average_count = 0;
	next_reservation_index = 0;

	alte_direction = ribi_t::none;
	next_wolke = 0;

	state = INITIAL;

	*name_and_id = 0;
	name_offset = 0;

	freight_info_resort = true;
	loading_level = 0;
	loading_limit = 0;
	free_seats = 0;

	//speed_limit = SPEED_UNLIMITED;
	//brake_speed_soll = SPEED_UNLIMITED;
	akt_speed_soll = 0;					// target speed
	akt_speed_soll_unlimited = 0;		// target speed before the following rule
	following_cap_active = false;
	set_akt_speed(0);					// current speed
	sp_soll = 0;

	next_stop_index = INVALID_INDEX;

	line_update_pending = linehandle_t();

	home_depot = koord3d::invalid;
	last_signal_pos = koord3d::invalid;
	last_stop_id = 0;
	recombination_approach_partner = convoihandle_t();
	recombination_approach_is_mover = false;
	recombination_contact_steps = -1;
	recombination_precheck_partner = convoihandle_t();
	recombination_precheck_signature = 0;
	recombination_precheck_passed = false;

	yielding_quit_index = -1;
	lane_affinity = 0;
	next_cross_lane = false;
	prev_tiles_overtaking = 0;

	reversable = false;
	reversed = false;
	re_ordered = false;

	livery_scheme_index = 0;

	needs_full_route_flush = false;

	conditional_depot_present = false;
	conditional_depot_decided = false;
	conditional_depot_visit = false;
	own_route_distance_cache.clear();
	route_cache_pending = false;
	route_cache_from_index = 0;
	route_cache_from_reversed = false;
}

convoi_t::convoi_t(loadsave_t* file) :
	vehicle(max_vehicle, NULL),
	lane_affinity_end_index(0)
{
	self = convoihandle_t();
	init(0);
	cached_max_physical_speed = 0;
	cached_max_physical_weight.clear();
	replace = NULL;
	is_choosing = false;
	last_stop_was_depot = true;
	max_signal_speed = SPEED_UNLIMITED;

	init_financial_history();
	no_route_retry_count = 0;
	rdwr(file);
	current_stop = schedule == NULL ? 255 : schedule->get_current_stop() - 1;

	// Added by : Knightly
	old_schedule = NULL;
	free_seats = 0;
	recalc_catg_index();
	calc_classes_carried();
	has_obsolete = calc_obsolescence(welt->get_timeline_year_month());

	validate_vehicle_summary();
	validate_adverse_summary();
	validate_freight_summary();
	validate_weight_summary();
	get_continuous_power();
	get_starting_force();
	get_braking_force();
}

convoi_t::convoi_t(player_t* player) : vehicle(max_vehicle, NULL)
{
	// Creating a convoy may reallocate the quickstone table and appends to
	// convoi_array; convoy worker threads read both while route finding,
	// so park them first (no-op when they are not running).
	welt->await_convoy_threads();

	self = convoihandle_t(this);
	init(player);
	// Start the first salary period at the moment the convoy is created. Loading
	// restores the saved point in rdwr().
	last_salary_point_ticks = welt->get_ticks();
	cached_max_physical_speed = 0;
	cached_max_physical_weight.clear();
	set_name( "Unnamed" );
	welt->add_convoi( self );
	init_financial_history();
	current_stop = 255;
	is_choosing = false;
	last_stop_was_depot = true;
	max_signal_speed = SPEED_UNLIMITED;

	// Added by : Knightly
	old_schedule = NULL;
	free_seats = 0;

	livery_scheme_index = 0;

	no_route_retry_count = 0;
}


convoi_t::~convoi_t()
{
	assert(self.is_bound());
	assert(vehicle_count==0);

	destroy_win( magic_convoi_detail + self.get_id() );
	close_windows();

DBG_MESSAGE("convoi_t::~convoi_t()", "destroying %d, %p", self.get_id(), this);
	// stop following
	if(welt->get_viewport()->get_follow_convoi()==self) {
		welt->get_viewport()->set_follow_convoi( convoihandle_t() );
	}

	if (welt->sync.contains(this))
	{
		// A convoy created during a sync step may be destroyed before it has
		// been added to the sync list; removing a non-member is a no-op.
		welt->sync.remove(this);
	}
	welt->rem_convoi( self );

	if (!welt->is_destroying())
	{
		// The approach link is reciprocal; release the other convoy's side
		// before this convoy's id can be reused.
		clear_recombination_approach();

		clear_estimated_times();

		// if lineless convoy -> unregister from stops
		if (!line.is_bound()) {
			unregister_stops();
		}

		// Break every consist-order reference to this convoy so that a stale id
		// can never bind to a later convoy that reuses it. The affected players
		// get a message-style window and a log entry naming the changed schedules.
		cbuffer_t summary[MAX_PLAYER_COUNT];
		const uint32 changed = schedule_t::sweep_references(welt, true, self.get_id(), true, summary);
		cbuffer_t header;
		header.printf(translator::translate("Consist orders have been changed after the deletion of %s:"), get_name());
		const koord3d anchor = get_home_depot() != koord3d::invalid ? get_home_depot() : koord3d(welt->get_size().x / 2, welt->get_size().y / 2, 0);
		schedule_t::report_reference_changes(welt, summary, changed, header, anchor.get_2d());
	}

	// force asynchronous recalculation
	if(schedule) {
		if(!schedule->is_editing_finished()) {
			destroy_win((ptrdiff_t)schedule);
		}

		if (!schedule->empty() && !line.is_bound())
		{
			// New method - recalculate as necessary

			// Added by : Knightly

			haltestelle_t::refresh_routing(schedule, goods_catg_index, NULL, NULL, owner); // NULL because if we are refreshing all goods categories, there is no need to refresh the classes, too, as these are subsets.
		}
		delete schedule;
	}

	if (state == LAYOVER)
	{
		// We must remove ourselves from any halt at which we are registered.
		halthandle_t halt = haltestelle_t::get_halt(get_pos(), owner);
		if (halt.is_bound())
		{
			halt->remove_laid_over(self);
		}
	}

	clear_replace();

	// deregister from line (again)
	unset_line();

	if (!welt->is_destroying())
	{
		welt->release_reservation_bucket(self.get_id());
	}
	self.detach();
}

void convoi_t::close_windows()
{
	// close windows
	destroy_win( magic_convoi_info+self.get_id() );
	destroy_win( magic_replace+self.get_id() );
}

// waypoint: no stop, resp. for airplanes in air (i.e. no air strip below)
bool convoi_t::is_waypoint( koord3d ziel ) const
{
	if (vehicle[0]->get_waytype() == air_wt) {
		// separate logic for airplanes, since the can have waypoints over stops etc.
		grund_t *gr = welt->lookup_kartenboden(ziel.get_2d());
		if(  gr == NULL  ||  gr->get_weg(air_wt) == NULL  ) {
			// during flight always a waypoint
			return true;
		}
		else if(  gr->get_depot()  ) {
			// but a depot is not a waypoint
			return false;
		}
		// so we are on a taxiway/runway here ...
	}
	return !haltestelle_t::get_halt(ziel,get_owner()).is_bound();
}

/**
 * Release all reservations held by this convoy through karte_t::reservation_buckets.
 * Main thread only: bucket entries and way reservations are not synchronised.
 */
void convoi_t::unreserve_route()
{
	const uint16 holder_id = self.get_id();
	const vector_tpl<schiene_t *> &reservations = welt->get_reserved_ways(holder_id);
	uint32 i = 0;
	while (i < reservations.get_count())
	{
		schiene_t *const sch = reservations[i];
		if (sch->get_reserved_convoi().get_id() == holder_id)
		{
			const bool released = sch->unreserve(self);
			assert(released);
			if (released)
			{
				// Swap-removal moves the last entry into this position.
				continue;
			}
		}
		else
		{
			assert(false && "reservation index holder mismatch");
		}
		i++;
	}

	set_needs_full_route_flush(false);
}

void convoi_t::reserve_own_tiles(bool unreserve)
{
	if(vehicle_count > 0)
	{
		for (unsigned i = 0; i != vehicle_count; ++i)
		{
			vehicle_t& v = *vehicle[i];
			grund_t* gr = welt->lookup(v.get_pos());
			if(gr)
			{
				if(schiene_t *sch = dynamic_cast<schiene_t *>(gr->get_weg(front()->get_waytype())))
				{
					if(!route.empty())
					{
						if (unreserve)
						{
							sch->unreserve(self);
						}
						else
						{
							sch->reserve(self, ribi_type(route.at(max(1u, 1) - 1u), route.at(min(route.get_count() - 1u, 0 + 1u))));
						}
					}
				}
			}
		}
	}
}


/**
 * Sets route_index of all vehicles to startindex.
 * Puts all vehicles on tile at this position in the route.
 * Convoy stills needs to be pushed that the convoy is right on track.
 * @returns length of convoy minus last vehicle
 */
uint32 convoi_t::move_to(uint16 const start_index)
{
	steps_driven = -1;
	koord3d k = route.at(start_index);
	grund_t* gr = welt->lookup(k);
	uint32 train_length = 0;
	for (unsigned i = 0; i != vehicle_count; ++i) {
		vehicle_t& v = *vehicle[i];

		if(  welt->lookup(v.get_pos())  ) {
			v.mark_image_dirty(v.get_image(), 0);
			v.leave_tile();
			// maybe unreserve this
			weg_t* const way = v.get_weg();
			schiene_t* const rails = obj_cast<schiene_t>(way);
			if(rails)
			{
				if(state != REVERSING)
				{
					rails->unreserve(&v);
				}
			}
		}

		// propagate new index to vehicle, will set all movement related variables, in particular pos
		v.initialise_journey(start_index, true);
		// now put vehicle on the tile
		if (gr) {
			v.enter_tile(gr);
		}

		if (i != vehicle_count - 1U) {
			train_length += v.get_desc()->get_length();
		}
	}

	return train_length;
}


void convoi_t::finish_rd()
{
	if(schedule==NULL) {
		if(  state!=INITIAL  ) {
			emergency_go_to_depot();
			return;
		}
		// anyway reassign convoi pointer ...
		for( uint8 i=0;  i<vehicle_count;  i++ ) {
			vehicle[i]->set_convoi(this);
			// This call used to update the fixed monthly maintenance costs; this was deleted due to
			// the fact that these change each month due to depreciation, so this doesn't work.
			// It would be good to restore it.
			// --neroden
			// vehicle[i]->finish_rd();
		}
		return;
	}
	else {
		// restore next schedule target for non-stop waypoint handling
		const koord3d ziel = schedule->get_current_entry().pos;
		if(  vehicle_count>0  &&  is_waypoint(ziel)  ) {
			schedule_target = ziel;
		}
	}

	bool realing_position = false;
	if(  vehicle_count>0  ) {
		DBG_MESSAGE("convoi_t::finish_rd()","state=%s, next_stop_index=%d", state_names[state], next_stop_index );

	const uint32 max_route_index = get_route() ? get_route()->get_count() - 1 : 0;

	// only realign convois not leaving depot to avoid jumps through signals
		if(  steps_driven!=-1  ) {
			for( uint8 i=0;  i<vehicle_count;  i++ ) {
				vehicle_t* v = vehicle[i];
				if(v->get_route_index() > max_route_index && max_route_index > 0 && i > 0)
				{
					dbg->error("convoi_t::finish_rd()", "Route index is %i, whereas maximum route index is %i for convoy %i", v->get_route_index(), max_route_index, self.get_id());
					v->set_route_index(front()->get_route_index());
				}
				v->set_leading( i==0 );
				v->set_last( i+1==vehicle_count );
				v->calc_height();
				// this sets the convoi and will renew the block reservation, if needed!
				v->set_convoi(this);
			}
		}
		else {
			// test also for realignment
			koord3d drive_pos;

			for( uint8 i=0;  i<vehicle_count;  i++ ) {
				vehicle_t* v = vehicle[i];
				/*if(v->get_route_index() > max_route_index && max_route_index > 0 && i > 0)
				{
					dbg->error("convoi_t::finish_rd()", "Route index is %i, whereas maximum route index is %i for convoy %i", v->get_route_index(), max_route_index, self.get_id());
					v->set_route_index(front()->get_route_index());
				}*/
				v->set_leading( i==0 );
				v->set_last( i+1==vehicle_count );
				v->calc_height();
				// this sets the convoi and will renew the block reservation, if needed!
				v->set_convoi(this);

				// wrong alignment here => must relocate
				if(v->need_realignment()) {
					// diagonal => convoi must restart
					realing_position |= ribi_t::is_bend(v->get_direction())  &&  (state==DRIVING  ||  is_waiting());
				}
			}
		}
DBG_MESSAGE("convoi_t::finish_rd()","next_stop_index=%d", next_stop_index );

		linehandle_t new_line = line;
		if(  !new_line.is_bound()  ) {
			// if there is a line with id=0 in the savegame try to assign cnv to this line
			new_line = get_owner()->simlinemgmt.get_line_with_id_zero();
		}
		if(  new_line.is_bound()  ) {
			if (  !schedule->matches( welt, new_line->get_schedule() )  ) {
				// 101 version produced broken line ids => we have to find our line the hard way ...
				vector_tpl<linehandle_t> lines;
				get_owner()->simlinemgmt.get_lines(schedule->get_type(), &lines);
				new_line = linehandle_t();
				for(linehandle_t const l : lines) {
					if(  schedule->matches( welt, l->get_schedule() )  ) {
						// if a line is assigned, set line!
						new_line = l;
						break;
					}
				}
			}
			// now the line should match our schedule or else ...
			if(new_line.is_bound()) {
				line = new_line;
				line->add_convoy(self, true);
				DBG_DEBUG("convoi_t::finish_rd()","%s registers for %d", name_and_id, line.get_id());
			}
			else if (line.is_bound()) {
				line->add_convoy(self, true); // NOTE: This is possibly a temporary workaround. See here: https://forum.simutrans.com/index.php?msg=200594
			}
			else {
				line = linehandle_t();
			}
		}
	}
	else {
		// no vehicles in this convoi?!?
		dbg->error( "convoi_t::finish_rd()","No vehicles in Convoi %i: will be destroyed!", self.get_id() );
		destroy();
		return;
	}
	// put convoi again right on track?
	if(realing_position  &&  vehicle_count>1) {
		// display just a warning
		DBG_MESSAGE("convoi_t::finish_rd()","cnv %i is currently too long.",self.get_id());

		if (route.empty()) {
			// realigning needs a route
			set_state(NO_ROUTE);
			owner->report_vehicle_problem( self, koord3d::invalid );
			dbg->error( "convoi_t::finish_rd()", "No valid route, but needs realignment at (%s)!", front()->get_pos().get_str() );
		}
		else {
			// since start may have been changed
			const uint8 last_vehicle_index = vehicle_count - 1;
			uint16 last_vehicle_route_index = vehicle[last_vehicle_index]->get_route_index();
			if(  last_vehicle_route_index >= route.get_count()  &&  last_vehicle_index > 0  )
			{
				dbg->warning("convoi_t::finish_rd()", "Convoy %i's route index is out of range: truncating to nearest", self.get_id());
			}
			// This should be last_vehicle_route_index - 1u, but we have to beware of unsigned arithmetic underflow if get_route_index() returns 0
			uint16 start_index = clamp((unsigned)last_vehicle_route_index, 1u, route.get_count()) - 1u;

			uint32 train_length = move_to(start_index) + 1;
			const koord3d last_start = front()->get_pos();

			// now advance all convoi until it is completely on the track
			front()->set_leading(false); // switches off signal checks ...
			for(unsigned i=0; i<vehicle_count; i++) {
				vehicle_t* v = vehicle[i];

				v->set_allow_smoke(false);
				vehicle[i]->do_drive( (VEHICLE_STEPS_PER_CARUNIT*train_length)<<YARDS_PER_VEHICLE_STEP_SHIFT );
				train_length -= v->get_desc()->get_length();
				v->set_allow_smoke(true);

				// eventually reserve this again
				grund_t *gr=welt->lookup(v->get_pos());
				// airplanes may have no ground ...
				if(gr)
				{
					if (schiene_t* const sch0 = obj_cast<schiene_t>(gr->get_weg(vehicle[i]->get_waytype()))) {
						sch0->reserve(self, v->get_direction());
					}
				}
			}
			front()->set_leading(true);
			if(  state != INITIAL  &&  state != EDIT_SCHEDULE  &&  front()->get_pos() != last_start  ) {
				set_state(WAITING_FOR_CLEARANCE);
			}
		}
	}
	// when saving with open window, this can happen
	if(  state==EDIT_SCHEDULE  ) {
		if (env_t::networkmode) {
			wait_lock = 30000; // milliseconds to drive on, if the client in question had left
		}
		schedule->finish_editing();
	}
	if(  state == ROUTING_2  &&  vehicle_count > 0  )
	{
		// A convoy loaded in ROUTING_2 will have its route recalculated by a
		// convoy worker thread without passing through prepare_for_routing()
		// first; release its target reservations here, on the main thread,
		// before the workers are created (see prepare_for_routing()).
		if (is_recombination_approach_mover())
		{
			clear_recombination_approach();
		}
		front()->release_target_reservations();
	}
	// remove wrong freight
	check_freight();
	// some convois had wrong old direction in them
	if(  state<DRIVING  ||  is_loading()  ) {
		alte_direction = front()->get_direction();
	}
	// if lineless convoy -> register itself with stops
	if (state > INITIAL)
	{
		if (!line.is_bound()) {
			register_stops();
		}
	}

	for(int i = 0; i < vehicle_count; i++)
	{
		vehicle[i]->remove_stale_cargo();

		// This anomaly can arise afer takeovers in some instances before a bug was fixed.
		// Vehicles should not be owned by no-one.
		if (vehicle[i]->get_owner() == NULL)
		{
			vehicle[i]->set_owner(get_owner());
		}
	}

	// A stored approach link is valid only if it is reciprocal and the two
	// convoys claim opposite roles. Clear only this convoy's side here; the
	// partner validates its own side in its own finish_rd, so the result does
	// not depend on the order in which convoys are finished.
	if (!recombination_approach_partner.is_bound()
		|| recombination_approach_partner->recombination_approach_partner != self
		|| recombination_approach_partner->recombination_approach_is_mover == recombination_approach_is_mover)
	{
		recombination_approach_partner = convoihandle_t();
		recombination_approach_is_mover = false;
		recombination_contact_steps = -1;
	}

	if (!conditional_depot_present)
	{
		// Old saves and schedules loaded without a conditional depot state
		// start undecided; the first halt will evaluate the next visit.
		reset_conditional_depot_state();
	}

	loading_limit = schedule->get_current_entry().minimum_loading;
	if(is_loading())
	{
		laden();
	}
}


// since now convoi states go via tool_t
void convoi_t::call_convoi_tool( const char function, const char *extra)
{
	tool_t *tmp_tool = create_tool( TOOL_CHANGE_CONVOI | SIMPLE_TOOL );
	cbuffer_t param;
	param.printf("%c,%u", function, self.get_id());
	if(  extra  &&  *extra  ) {
		param.printf(",%s", extra);
	}
	tmp_tool->set_default_param(param);
	welt->set_tool( tmp_tool, get_owner() );
	// since init always returns false, it is safe to delete immediately
	delete tmp_tool;
}


void convoi_t::rotate90( const sint16 y_size )
{
	home_depot.rotate90( y_size );
	last_signal_pos.rotate90(y_size);
	route.rotate90( y_size );
	if(  schedule_target!=koord3d::invalid  ) {
		schedule_target.rotate90( y_size );
	}
	if(schedule) {
		schedule->rotate90( y_size );
	}
	own_route_distance_cache.clear();
	for(  int i=0;  i<vehicle_count;  i++  ) {
		vehicle[i]->rotate90_freight_destinations( y_size );
	}
	// eventually correct freight destinations (and remove all stale freight)
	check_freight();
}


/**
 * Return the convoi position.
 * @return Convoi position
 */
koord3d convoi_t::get_pos() const
{
	if(vehicle_count > 0 && front()) {
		return state==INITIAL ? home_depot : front()->get_pos();
	}
	else {
		return koord3d::invalid;
	}
}


/**
 * Sets the name. Creates a copy of name.
 */
void convoi_t::set_name(const char *name, bool with_new_id)
{
	if(  with_new_id  ) {
		char buf[128];
		name_offset = sprintf(buf,"(%i) ",self.get_id() );
		tstrncpy(buf + name_offset, translator::translate(name, welt->get_settings().get_name_language_id()), lengthof(buf) - name_offset);
		tstrncpy(name_and_id, buf, lengthof(name_and_id));
	}
	else {
		char buf[128];
		// check if there is a id in the name string
		name_offset = sprintf(buf,"(%i) ",self.get_id() );
		if(  strlen(name) < name_offset  ||  strncmp(buf,name,name_offset)!=0) {
			name_offset = 0;
		}
		tstrncpy(buf+name_offset, name+name_offset, sizeof(buf)-name_offset);
		tstrncpy(name_and_id, buf, lengthof(name_and_id));
	}
	// now tell the windows that we were renamed
	replace_frame_t *repl = dynamic_cast<replace_frame_t*>(win_get_magic(magic_replace + self.get_id()));
	if (repl) {
		repl->set_title();
	}
	convoi_detail_t *detail = dynamic_cast<convoi_detail_t*>(win_get_magic( magic_convoi_detail+self.get_id()));
	if (detail) {
		detail->update_data();
	}
	convoi_info_t *info = dynamic_cast<convoi_info_t*>(win_get_magic( magic_convoi_info+self.get_id()));
	if (info) {
		info->update_data();
	}
	if(  in_depot()  ) {
		const grund_t *const ground = welt->lookup( get_home_depot() );
		if(  ground  ) {
			const depot_t *const depot = ground->get_depot();
			if(  depot  ) {
				depot_frame_t *const frame = dynamic_cast<depot_frame_t *>( win_get_magic( (ptrdiff_t)depot ) );
				if(  frame  ) {
					frame->update_data();
				}
			}
		}
	}
}


// length of convoi (16 is one tile)
uint32 convoi_t::get_length() const
{
	uint32 len = 0;
	for( uint8 i=0; i<vehicle_count; i++ ) {
		len += vehicle[i]->get_desc()->get_length();
	}
	return len;
}


/**
 * convoi add their running cost for traveling one tile
 */
void convoi_t::add_running_cost(sint64 cost, const weg_t *weg)
{
	jahresgewinn += cost;

	if(weg && weg->get_owner() != get_owner() && weg->get_owner() != NULL && (!welt->get_settings().get_toll_free_public_roads() || (weg->get_waytype() != road_wt || weg->get_owner_nr() != 1)))
	{
		// Running on a non-public way costs a toll. The running-cost component
		// is already based on the inflation-adjusted running cost; the
		// way-cost component is a nominal policy amount and is indexed with
		// the general series once.
		sint64 toll = -(cost * welt->get_settings().get_way_toll_runningcost_percentage()) / 100ll;
		const sint32 waycost_percentage = welt->get_settings().get_way_toll_waycost_percentage();
		if(waycost_percentage)
		{
			sint64 waycost_milli = 0;
			if(weg->is_electrified() && is_using_electric_power())
			{
				// toll for using electricity
				grund_t *gr = welt->lookup(weg->get_pos());
				for(  int i=1;  i<gr->get_top();  i++  ) {
					obj_t *d=gr->obj_bei(i);
					if(  wayobj_t const* const wo = obj_cast<wayobj_t>(d)  )  {
						if(  wo->get_waytype()==weg->get_waytype()  ) {
							waycost_milli += wo->get_desc()->get_maintenance_milli();
							break;
						}
					}
				}
			}
			// now add normal way toll by maintenance
			waycost_milli += weg->get_desc()->get_maintenance_milli();
			const sint64 waycost = (waycost_milli * (sint64)waycost_percentage) / (100ll * MAINTENANCE_MILLI_SCALE);
			toll += welt->get_inflation_adjusted_price(
				welt->get_timeline_year_month(), waycost, price_type::general);
		}
		weg->get_owner()->book_toll_received( toll, get_schedule()->get_waytype() );
		get_owner()->book_toll_paid(         -toll, get_schedule()->get_waytype() );
		book( -toll, CONVOI_WAYTOLL);
		book( -toll, CONVOI_PROFIT);
	}

	get_owner()->book_running_costs( cost, get_schedule()->get_waytype());
	book( cost, CONVOI_OPERATIONS );
	book( cost, CONVOI_PROFIT );
}

void convoi_t::increment_odometer(uint32 steps)
{
	steps_since_last_odometer_increment += steps;
	if (steps_since_last_odometer_increment < welt->get_settings().get_steps_per_km())
	{
		return;
	}

	// Increment the way distance: used for apportioning revenue by owner of ways.
	// Use steps, as only relative distance is important here.
	sint8 player;
	waytype_t waytype = front()->get_waytype();
	weg_t* way = front()->get_weg();
	if(way == NULL)
	{
		player = MAX_PLAYER_COUNT + 1;
	}
	else
	{
		const player_t* owner = way->get_owner();
		if(waytype == road_wt && owner && owner->is_public_service() && welt->get_settings().get_toll_free_public_roads())
		{
			player = MAX_PLAYER_COUNT + 1;
		}
		else
		{
			player = way->get_owner_nr();
		}
	}

	if(player < 0)
	{
		player = MAX_PLAYER_COUNT + 1;
	}

	const sint64 km = steps_since_last_odometer_increment / welt->get_settings().get_steps_per_km();
	const sint64 booked_steps = km * welt->get_settings().get_steps_per_km();

	for (auto& i : departures)
	{
		// Only the distance in whole booked kilometres: the remainder is
		// retained in the accumulator and would otherwise be counted again
		// at the next booking.
		i.value.increment_way_distance(player, (uint32)booked_steps);
	}

	book( km, CONVOI_DISTANCE );
	owner->book_convoy_distance(km, front()->get_desc()->get_waytype(), vehicle_count);
	total_distance_traveled += km;
	steps_since_last_odometer_increment -= booked_steps;
	koord3d pos = koord3d::invalid;
	weg_t* weg = NULL;
	sint32 running_cost = 0;
	bool must_add = false;
	for(uint8 i= 0; i < vehicle_count; i++)
	{
		vehicle_t& v = *vehicle[i];

		v.step_km(km);

		if (v.has_through_departures())
		{
			v.advance_through_way_distances((uint8)player, (uint32)booked_steps);
		}

		if (v.get_pos() != pos)
		{
			if (must_add)
			{
				add_running_cost(running_cost, weg);
			}
			pos = v.get_pos();
			weg = v.get_weg();
			running_cost = 0;
		}
		must_add = true;
		// Use the wear-adjusted running cost, not the base descriptor cost, so that
		// the usage-based maintenance increase is actually charged to the player.
		running_cost -= v.get_running_cost(welt);
	}

	if (must_add)
	{
		add_running_cost(running_cost, weg);
	}
}

bool convoi_t::has_tall_vehicles()
{
	bool is_tall = false;

	for (uint32 i = 0; i < vehicle_count; i++)
	{
		is_tall |= get_vehicle(i)->get_desc()->get_is_tall();
		if (is_tall)
		{
			break;
		}
	}
	return is_tall;
}

bool convoi_t::has_tilting_vehicles()
{
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		if (get_vehicle(i)->get_desc()->get_tilting()) {
			return true;
		}
	}
	return false;
}


// BG, 06.11.2011
route_t::route_result_t convoi_t::calc_route(koord3d start, koord3d ziel, sint32 max_speed)
{
	route_infos.clear();
	const grund_t* gr = welt->lookup(ziel);
	if(gr && front()->get_waytype() == air_wt && gr->get_halt().is_bound() && welt->lookup(ziel)->get_halt()->has_no_control_tower())
	{
		return route_t::no_control_tower;
	}

	route_t::route_result_t success = front()->calc_route(start, ziel, max_speed, has_tall_vehicles(), &route);
	rail_vehicle_t* rail_vehicle = NULL;
	switch(front()->get_waytype())
	{
	case track_wt:
	case narrowgauge_wt:
	case tram_wt:
	case monorail_wt:
	case maglev_wt:
		rail_vehicle = (rail_vehicle_t*)front();
		if(rail_vehicle->get_working_method() == token_block || rail_vehicle->get_working_method() == one_train_staff)
		{
			// If we calculate a new route while in token block, we must remember this
			// so that, when it comes to clearing the route, a full flush can be performed
			// rather than simply iterating back over the route, which will not be enough
			// in this case.
			needs_full_route_flush = true;
		}
		// fallthrough

	default:
		return success;
	};

	return success;
}

void convoi_t::update_route(uint32 index, const route_t &replacement)
{
	// A new route ends any committed coupling approach by this convoy; the
	// choose signal records a new link immediately after it adopts a coupling
	// route. A target's own route change does not release the mover's claim.
	if (is_recombination_approach_mover())
	{
		clear_recombination_approach();
	}
	// replace route with replacement starting at index.
	route_infos.clear();
	route.remove_koord_from(index);
	route.append(&replacement);
}

void convoi_t::replace_route(const route_t &replacement)
{
	if (is_recombination_approach_mover())
	{
		clear_recombination_approach();
	}
	route_infos.clear();
	route.clear();
	route.append(&replacement);
}


// BG, 06.11.2011
inline weg_t *get_weg_on_grund(const grund_t *grund, const waytype_t waytype)
{
	return grund != NULL ? grund->get_weg(waytype) : NULL;
}

/* Calculates (and sets) new akt_speed and sp_soll
 * needed for driving, entering and leaving a depot)
 */
void convoi_t::calc_acceleration(uint32 delta_t)
{
	vehicle_t &front = *this->front();

	const uint32 route_count = route.get_count(); // at least ziel will be there, even if calculating a route failed.
	const uint16 current_route_index = front.get_route_index(); // actually this is current route index + 1!!!

	/*
	 * get next speed limit of my route.
	 */
#ifndef DEBUG_PHYSICS
	sint32
#endif
	next_speed_limit = 0; // 'limit' for next stop is 0, of course.
	uint32 next_stop_index = get_next_stop_index(); // actually this is next stop index + 1!!!
	if(next_stop_index >= 65000u) // BG, 07.10.2011: currently only rail_vehicle_t sets next_stop_index.
	// BG, 09.08.2012: use ">= 65000u" as INVALID_INDEX (65530u) sometimes is incermented or decremented.
	{
		next_stop_index = route_count;
	}
#ifndef DEBUG_PHYSICS
	sint32 steps_til_limit;
	sint32 steps_til_brake;
#endif
	// use get_route_infos() for the first time accessing route_infos to eventually initialize them.
	const uint32 route_infos_count = get_route_infos().get_count();
	// The braking scan below reads the route-info entries at the current route
	// index and at the next stop; they are far apart in the list. Start both
	// cache lines before calc_min_braking_distance(), which is long enough to
	// hide the misses.
	if(route_infos_count > 0 && next_stop_index > current_route_index)
	{
		if(next_stop_index <= route_infos_count)
		{
			CONVOY_PREFETCH_T0(route_infos.begin() + (next_stop_index - 1));
		}
		if(current_route_index > 0)
		{
			CONVOY_PREFETCH_T0(route_infos.begin() + (current_route_index - 1));
		}
	}
	const sint32 brake_steps = calc_min_braking_distance(welt->get_settings(), get_weight_summary(), akt_speed);
	if(route_infos_count > 0 && route_infos_count >= next_stop_index && next_stop_index > current_route_index)
	{
		sint32 i = current_route_index - 1;
		if(i < 0)
		{
			i = 0;
		}
		const convoi_t::route_info_t &current_info = route_infos.get_element(i);
		if(current_info.speed_limit != vehicle_t::speed_unlimited())
		{
			update_max_speed(speed_to_kmh(current_info.speed_limit));
		}
		const convoi_t::route_info_t &limit_info = route_infos.get_element(next_stop_index - 1);
		steps_til_limit = route_infos.calc_steps(current_info.steps_from_start, limit_info.steps_from_start);
		steps_til_brake = steps_til_limit - brake_steps;
		switch(limit_info.direction)
		{
			case ribi_t::north:
			case ribi_t::west:
				// BG, 10-11-2011: vehicle_t::hop() reduces the length of the tile, if convoy is going to stop on the tile.
				// Most probably for eye candy reasons vehicles do not exactly move on their tiles.
				// We must do the same here to avoid abrupt stopping.
				sint32 	delta_tile_len = current_info.steps_from_start;
				if(i > 0) delta_tile_len -= route_infos.get_element(i - 1).steps_from_start;
				delta_tile_len -= (delta_tile_len/2) + 1;
				steps_til_limit -= delta_tile_len;
				steps_til_brake -= delta_tile_len;
				break;
		}
#ifdef DEBUG_ACCELERATION
		static const char *debug_fmt1 = "at tile %u,%u; at route index: %d; next stop index: % 4u next limit of% 4d km/h, current speed% 4d km/h,% 6d steps until brake,% 6d steps until stop";
		dbg->warning("convoi_t::calc_acceleration 1", debug_fmt1, get_pos().x, get_pos().y, current_route_index - 1, next_stop_index, speed_to_kmh(next_speed_limit), speed_to_kmh(akt_speed), steps_til_brake, steps_til_limit);
#endif
		// Brake for upcoming speed limit?
		sint32 min_limit = akt_speed; // no need to check limits above min_limit, as it won't lead to further restrictions
		sint32 steps_from_start = current_info.steps_from_start; // speed has to be reduced before entering the tile. Thus distance from start has to be taken from previous tile.
		for(i++; i < next_stop_index; i++)
		{
			const convoi_t::route_info_t &limit_info = route_infos.get_element(i);
			if(limit_info.speed_limit < min_limit)
			{
				min_limit = limit_info.speed_limit;
				const sint32 limit_steps = brake_steps - calc_min_braking_distance(welt->get_settings(), get_weight_summary(), limit_info.speed_limit);
				const sint32 route_steps = route_infos.calc_steps(current_info.steps_from_start, steps_from_start);
				const sint32 st = route_steps - limit_steps;

				if(steps_til_brake > st)
				{
					next_speed_limit = limit_info.speed_limit;
					steps_til_limit = route_steps;
					steps_til_brake = st;
#ifdef DEBUG_ACCELERATION
					dbg->warning("convoi_t::calc_acceleration 2", debug_fmt1, current_route_index - 1, i, speed_to_kmh(next_speed_limit), speed_to_kmh(akt_speed), steps_til_brake, steps_til_limit);
#endif
				}
			}
			steps_from_start = limit_info.steps_from_start;
		}
	}
	else
	{
		steps_til_limit = route_infos.calc_tiles((sint32) current_route_index, (sint32) next_stop_index) * VEHICLE_STEPS_PER_TILE;
		steps_til_brake = steps_til_limit - brake_steps;
		if(adverse.max_speed == 0)
		{
			if (current_route_index >= route_infos_count)
			{
				update_max_speed(speed_to_kmh(route_infos.get_element(current_route_index - 1).speed_limit));
			}
			else
			{
				update_max_speed(speed_to_kmh(route_infos.get_element(current_route_index).speed_limit));
			}
		}
	}
	sint32 steps_left_on_current_tile = (sint32)front.get_steps_next() + 1 - (sint32)front.get_steps();
	steps_til_brake += steps_left_on_current_tile;
	steps_til_limit += steps_left_on_current_tile;

	/*
	 * calculate movement in the next delta_t ticks.
	 */
	akt_speed_soll = min(kmh_to_speed(get_schedule()->get_current_entry().max_speed_kmh), min(get_min_top_speed(), max_signal_speed));
	akt_speed_soll_unlimited = akt_speed_soll;
	// A road vehicle must not run into a slower vehicle ahead. The follower's
	// safe speed rises continuously as the gap opens and falls as it closes,
	// so a car recovers as soon as the vehicle ahead moves away instead of
	// waiting for a gap sized for its top speed. The position cap in the
	// road-space rule remains the last resort that prevents an overlap.
	if (front.get_waytype() == road_wt)
	{
		const road_vehicle_t *const rv = static_cast<const road_vehicle_t *>(&front);
		const road_space::leader_t &leader = rv->get_following_leader();
		if (leader.gap < 0 || is_overtaking())
		{
			following_cap_active = false;
		}
		sint32 safe_speed = akt_speed_soll;
		bool cap_following_speed = false;
		if (leader.gap >= 0)
		{
			safe_speed = road_space::safe_following_speed(leader.gap, leader.speed, leader.moving);
			cap_following_speed = safe_speed < akt_speed_soll;
		}
		if (cap_following_speed && !following_cap_active && !is_overtaking()
			&& get_state() == convoi_t::DRIVING && leader.convoy.is_bound() && leader.speed > 0)
		{
			// The convoy has just come close enough that it would have to slow
			// down. Try to overtake once before slowing: a vehicle that can pass
			// must not settle into the queue behind a slower one. If this
			// succeeds, is_overtaking() becomes true and the next step no longer
			// sees the overtaken vehicle as a leader in this lane.
			following_cap_active = true;
			convoi_t *const leader_convoy = &*leader.convoy;
			overtaker_t *const other = leader_convoy;
			if (other != NULL)
			{
				const sint16 steps_other = leader_convoy->get_length_in_steps() + leader_convoy->front()->get_steps();
				const bool overtake_started = can_overtake(other, leader.speed, steps_other);
				if (overtake_started)
				{
					cap_following_speed = false;
				}
			}
		}
		if (cap_following_speed)
		{
			akt_speed_soll = min(akt_speed_soll, safe_speed);
		}
	}
	if(  yielding_quit_index != -1  &&  akt_speed_soll>kmh_to_speed(15)  ) {
		akt_speed_soll -= kmh_to_speed(15);
	}
	// Record whether this movement update increased the speed: vehicle_t::make_smoke()
	// uses this to emit smoke from a combustion engine only while accelerating.
	const float32e8_t speed_before = v;
	calc_move(welt->get_settings(), delta_t, akt_speed_soll, next_speed_limit, steps_til_limit, steps_til_brake, akt_speed, sp_soll, v);
	accelerating = v > speed_before;
}

void convoi_t::route_infos_t::set_holding_pattern_indexes(sint32 current_route_index, sint32 touchdown_route_index)
{
	if (touchdown_route_index != INVALID_INDEX && current_route_index < touchdown_route_index - (HOLDING_PATTERN_LENGTH + HOLDING_PATTERN_OFFSET))
	{
		hp_start_index = touchdown_route_index - (HOLDING_PATTERN_LENGTH + HOLDING_PATTERN_OFFSET);
		hp_end_index   = hp_start_index + HOLDING_PATTERN_LENGTH;
		hp_start_step  = get_element(hp_start_index - 1).steps_from_start;
		hp_end_step    = get_element(hp_end_index   - 1).steps_from_start;
	}
	else
	{
		// no holding pattern correction, if aircraft passed the start of it.
		hp_start_index = -1;
		hp_end_index = -1;
		hp_start_step = -1;
		hp_end_step = -1;
	}
}


// extracted from convoi_t::calc_acceleration()
convoi_t::route_infos_t& convoi_t::get_route_infos()
{
	if (route_infos.get_count() == 0 && route.get_count() > 0)
	{
		vehicle_t &front = *this->front();
		const uint32 route_count = route.get_count(); // at least ziel will be there, even if calculating a route failed.
		const uint16 current_route_index = front.get_route_index(); // actually this is current route index + 1!!!
		fixed_list_tpl<sint16, 192> corner_data;
		const waytype_t waytype = front.get_waytype();

		// calc route infos
		route_infos.set_count(route_count);
		// The below may be a slight optimisation, but it causes uninitialised variables in aircraft in holding patterns.
		//uint32 i = min(max(0, current_route_index - 2), route_count - 1);
		uint32 i = 0;

		koord3d current_tile = route.at(i);
		convoi_t::route_info_t &start_info = route_infos.get_element(i);
		start_info.direction = front.get_direction();
		start_info.steps_from_start = 0;
		const weg_t *current_weg = get_weg_on_grund(welt->lookup(current_tile), waytype);
		start_info.speed_limit = front.calc_speed_limit(current_weg, NULL, &corner_data, get_tile_length(), start_info.direction, start_info.direction);

		sint32 takeoff_index = front.get_takeoff_route_index();
		sint32 touchdown_index = front.get_touchdown_route_index();
		uint32 bridge_tiles = 0;
		for (i++; i < route_count; i++)
		{
			convoi_t::route_info_t &current_info = route_infos.get_element(i - 1);
			convoi_t::route_info_t &this_info = route_infos.get_element(i);
			const koord3d this_tile = route.at(i);
			const koord3d next_tile = route.at(min(i + 1, route_count - 1));
			this_info.speed_limit = welt->lookup_kartenboden(this_tile.get_2d())->is_water() ? vehicle_t::speed_unlimited() : kmh_to_speed(990); // Do not alow supersonic flight over land.
			this_info.steps_from_start = current_info.steps_from_start + front.get_tile_steps(current_tile.get_2d(), next_tile.get_2d(), this_info.direction);
			const grund_t* this_gr = welt->lookup(this_tile);
			const weg_t *this_weg = get_weg_on_grund(this_gr, waytype);
			uint32 bridge_tiles_ahead = 0;
			if (this_gr && this_gr->ist_bruecke())
			{
				bridge_tiles++;

				for (uint32 j = i + 1; j < route_count; j++)
				{
					const koord3d tile = route.at(j);
					const grund_t* gr = welt->lookup(tile);
					if (gr && gr->ist_bruecke())
					{
						bridge_tiles_ahead++;
					}
					else
					{
						break;
					}
				}
			}
			else
			{
				bridge_tiles = 0;
			}

			if (i >= touchdown_index || i <= takeoff_index)
			{
				// not an aircraft (i <= takeoff_index == INVALID_INDEX == 65530u) or
				// aircraft on ground (not between takeoff_index and touchdown_index): get speed limit
				current_info.speed_limit = this_weg ? front.calc_speed_limit(this_weg, current_weg, &corner_data, bridge_tiles + bridge_tiles_ahead, this_info.direction, current_info.direction) : vehicle_t::speed_unlimited();
			}
			current_tile = this_tile;
			current_weg = this_weg;
		}
		route_infos.set_holding_pattern_indexes(current_route_index, touchdown_index);

	}
	return route_infos;
}


int convoi_t::get_vehicle_at_length(uint16 length)
{
	int current_length = 0;
	for( int i=0;  i<vehicle_count;  i++  ) {
		current_length += vehicle[i]->get_desc()->get_length();
		if(length<current_length) {
			return i;
		}
	}
	return vehicle_count;
}


// moves all vehicles of a convoi
sync_result convoi_t::sync_step(uint32 delta_t)
{
	// Advance the rendering-only lateral blends of a road convoy's leading
	// vehicle, so that it glides sideways at a stop stand and when changing
	// lane. This must also run while wait_lock pauses the rest of the convoy,
	// because a loading vehicle can be waiting at its stand.
	if (vehicle_count > 0 && front()->get_waytype() == road_wt)
	{
		static_cast<road_vehicle_t *>(front())->update_lateral_blend();
	}

	// Accumulate time in active service for the maintenance-duration
	// calculation. Depot storage (INITIAL), schedule editing, layover,
	// maintenance and overhaul are not active service.
	if (is_in_active_service())
	{
		const float32e8_t seconds = welt->get_settings().ticks_to_seconds(delta_t);
		for (uint8 i = 0; i < vehicle_count; i++)
		{
			vehicle[i]->add_active_service_time(delta_t);
			// The time-based auxiliary is charged in every in-service state,
			// including LOADING, WAITING and REPLENISHING while wait_lock holds
			// the convoy. This runs before the wait_lock early return below so
			// that a long stop books its fuel.
			vehicle[i]->charge_standing_aux(seconds);
		}
	}

	// still have to wait before next action?
	if (state == MAINTENANCE || state == OVERHAUL)
	{
		// The depot's per-vehicle queue owns the countdown. Set wait_lock to the
		// remaining time and clear it only when every vehicle of this Convoy has
		// been released.
		grund_t *gr = welt->lookup(front()->get_pos());
		depot_t *dep = gr ? gr->get_depot() : NULL;
		if (dep)
		{
			if (dep->convoy_maintenance_complete(self))
			{
				wait_lock = 0;
			}
			else
			{
				wait_lock = (sint32)min(dep->convoy_maintenance_remaining(self), (sint64)SINT32_MAX_VALUE);
				if (wait_lock < 1)
				{
					wait_lock = 1;
				}
			}
		}
	}
	else
	{
		wait_lock -= delta_t;
	}
	if(wait_lock > 0) {
		// A convoy under depot maintenance is stepped through depot_t::sync_step.
		// Return SYNC_REMOVE so that the world sync list drops it after this pass
		// instead of keeping a second stepping path.
		return (state == MAINTENANCE || state == OVERHAUL) ? SYNC_REMOVE : SYNC_OK;
	}
	wait_lock = 0;

	switch(state) {
		case EDIT_SCHEDULE:
		case ROUTING_1:
		case ROUTING_2:
		case ROUTE_JUST_FOUND:
		case DUMMY5:
		case OUT_OF_RANGE:
		case NO_ROUTE:
		case NO_ROUTE_TOO_COMPLEX:
		case CAN_START:
		case CAN_START_ONE_MONTH:
		case CAN_START_TWO_MONTHS:
		case WAITING_FOR_LOADING_THREE_MONTHS:
		case WAITING_FOR_LOADING_FOUR_MONTHS:
		case REVERSING:
		case ENTERING_DEPOT:
		case LOADING:
		case WAITING_FOR_CLEARANCE:
		case WAITING_FOR_CLEARANCE_ONE_MONTH:
		case WAITING_FOR_CLEARANCE_TWO_MONTHS:
		case SELF_DESTRUCT:
		case EMERGENCY_STOP:
		case REPLENISHING:
		case SHUNTING:
		case AWAITING_TRIGGER:
		case AWAITING_RECOMBINATION:
			break;

		case OVERHAUL:
		case MAINTENANCE:
			{
				const depot_t* dep = welt->lookup(front()->get_pos())->get_depot();
				if (!dep)
				{
					dbg->error("sync_result convoi_t::sync_step(uint32 delta_t)", "Convoy under maintenance not in a depot");
					set_state(INITIAL);
					break;
				}
			}
			// Fallthrough intended

		case LAYOVER:
			break;

		case INITIAL:
			// in depot, should not be in sync list, remove
			return SYNC_REMOVE;

		case LEAVING_DEPOT:
			{
				// ok, so we will accelerate
				calc_acceleration(delta_t);
				// Make sure that the last_stop_pos is set here so as not
				// to skew average speed readings from vehicles emerging
				// from depots.
				// @author: jamespetts
				front()->last_stop_pos = front()->get_pos();
				last_stop_id = 0;

				// now actually move the units
				while(sp_soll>>12) {
					// Attempt to move one step.
					uint32 sp_hat = front()->do_drive(1<<YARDS_PER_VEHICLE_STEP_SHIFT);
					if(  sp_hat>0  ) {
						steps_driven++;
						moved_since_smoke = true;
					}
					int v_nr = get_vehicle_at_length(steps_driven>>4);
					// stop when depot reached
					if (state==INITIAL) {
						return SYNC_REMOVE;
					}
					if (state==ROUTING_1) {
						break;
					}
					if(  v_nr==vehicle_count  ) {
						// all are moving
						steps_driven = -1;
						set_state(DRIVING);
						return SYNC_OK;
					}
					else if(  sp_hat==0  ) {
						// something went wrong. wait for next sync_step()
						return SYNC_OK;
					}
					// now only the right numbers
					for(int i=1; i<=v_nr; i++) {
						vehicle[i]->do_drive(sp_hat);
					}
					sp_soll -= sp_hat;
				}
				// smoke for the engines
				next_wolke += delta_t;
				if(next_wolke>500) {
					next_wolke = 0;
					for(int i=0;  i<vehicle_count;  i++  ) {
						vehicle[i]->make_smoke();
						vehicle[i]->last_stop_pos = vehicle[i]->get_pos();
					}
					moved_since_smoke = false;
				}
			}

			clear_departures();

			break; // LEAVING_DEPOT

		case DRIVING:
			{
				calc_acceleration(delta_t);
				//akt_speed = kmh_to_speed(50);

				// now actually move the units
				//moved to inside calc_acceleration():
				//sp_soll += (akt_speed*delta_t);

				// While sp_soll is a signed integer do_drive() accepts an unsigned integer.
				// Thus running backwards is impossible.  Instead sp_soll < 0 is converted to very large
				// distances and results in "teleporting" the convoy to the end of its pre-caclulated route.
				uint32 sp_hat = front()->do_drive(sp_soll < 0 ? 0 : sp_soll);
				if (sp_hat > 0)
				{
					moved_since_smoke = true;
				}
				// stop when depot reached ...
				if(state==INITIAL) {
					return SYNC_REMOVE;
				}
				// now move the rest (so all vehikel are moving synchronously)
				for(unsigned i=1; i<vehicle_count; i++) {
					vehicle[i]->do_drive(max(1,sp_hat));
				}
				// maybe we have been stopped be something => avoid wide jumps
				sp_soll = (sp_soll-sp_hat) & 0x0FFF;

				// smoke for the engines
				next_wolke += delta_t;
				if(next_wolke>500) {
					next_wolke = 0;
					for(int i=0;  i<vehicle_count;  i++  ) {
						vehicle[i]->make_smoke();
					}
					moved_since_smoke = false;
				}
			}
			break; // DRIVING

		default:
			dbg->fatal("convoi_t::sync_step()", "Wrong state %d!\n", (int)state.load());
	}

	// Debug sums:
	// The difference of sums[1] should be divisible by the difference of sums[0] whenever a single convoi is out of sync.
	// They should be kept low enough to avoid excessive overflow that would make this impractical.
	uint32 sum = (v.get_mantissa() % 256) + 1;
	welt->add_to_debug_sums(0, sum);
	welt->add_to_debug_sums(1, sum * self.get_id());

	// Sums [2] and [3] exist to give an idea of the discrepencies in speed.
	// They should (almost) never mismatch if [0] and [1] don't either, so there is no need to multiply/divide by ID.
	welt->add_to_debug_sums(2, speed_to_kmh(akt_speed));
	welt->add_to_debug_sums(3, speed_to_kmh(akt_speed_soll));
	return (state == MAINTENANCE || state == OVERHAUL) ? SYNC_REMOVE : SYNC_OK;
}

bool convoi_t::prepare_for_routing()
{
	call_on = false;
	// A new route search abandons any committed coupling approach by this
	// convoy. A target's own route search does not release the mover's claim.
	if (is_recombination_approach_mover())
	{
		clear_recombination_approach();
	}
	route_cache_pending = false;
	if (vehicle_count > 0 && schedule)
	{
		if (!schedule->empty() && schedule->get_current_stop() < schedule->get_count())
		{
			uint8 previous_index = 0;
			bool previous_reversed = false;
			if (find_previous_route_stop(schedule, schedule->get_current_stop(), reverse_schedule,
					previous_index, previous_reversed)
				&& is_at_route_stop(schedule, previous_index))
			{
				route_cache_pending = true;
				route_cache_from_index = previous_index;
				route_cache_from_reversed = previous_reversed;
			}
		}

		koord3d start = front()->get_pos();
		koord3d ziel = schedule->get_current_entry().pos;
		halthandle_t destination_halt = haltestelle_t::get_halt(ziel, get_owner());
		if (start == ziel)
		{
			// For some reason, the schedule has failed to advance. Advance it before calculating the route.
			reverse_schedule ? schedule->advance_reverse() : schedule->advance();
			ziel = schedule->get_current_entry().pos;
		}

		// avoid stopping mid-halt
		// check ziel again, as it may have been advanced in the previous check
		if (start == ziel) {
			if (destination_halt.is_bound() && route.is_contained(start)) {
				for (uint32 i = route.index_of(start); i < route.get_count(); i++) {
					grund_t *gr = welt->lookup(route.at(i));
					if (gr  && gr->get_halt() == destination_halt) {
						ziel = gr->get_pos();
					}
					else {
						break;
					}
				}
			}
		}

		// Route finding runs on convoy worker threads (threaded_step), and
		// halt position and way reservations are main-thread-only state (read
		// during sync_step without synchronisation): release any reservations
		// held for the current target here, deterministically, rather than
		// letting the worker's calc_route do it (a TSan data race against
		// main-thread reservation readers, e.g. haltestelle_t::is_reservable
		// from road_vehicle_t::choose_route, and a determinism hazard).
		front()->release_target_reservations();
	}

	return true;
}


/**
 * Berechne route von Start- zu Zielkoordinate
 * "Compute route from starting to goal coordinate" (Babelfish)
 */
bool convoi_t::drive_to()
{
	koord3d start = front()->get_pos();
	koord3d ziel = schedule->get_current_entry().pos;
	const koord3d original_destination = ziel;
	const uint8 original_current_stop = schedule->get_current_stop();
	const bool original_reverse_schedule = reverse_schedule;
	bool schedule_advanced = false;

	const bool rail_type = front()->get_waytype() == track_wt || front()->get_waytype() == tram_wt || front()->get_waytype() == narrowgauge_wt || front()->get_waytype() == maglev_wt || front()->get_waytype() == monorail_wt;
	const bool check_onwards = front()->get_waytype() == road_wt || rail_type;

	route_t::route_result_t success = calc_route(start, ziel, speed_to_kmh(get_min_top_speed()));

	grund_t* gr = welt->lookup(ziel);
	grund_t* gr_current = welt->lookup(start);

	if(check_onwards && gr && !gr->get_depot())
	{
		// Set reversing statuses
		uint32 counter = schedule->get_count();
		const uint32 count = counter;

		schedule_entry_t* schedule_entry = &schedule->entries[schedule->get_current_stop()];
		bool update_line = false;
		while(success == route_t::valid_route && counter--)
		{
			allow_clear_reservation = counter == count;
			if(schedule_entry->reverse == -1 && (!gr_current || !gr_current->get_depot()) && !last_stop_was_depot)
			{
				schedule_entry->reverse = check_destination_reverse() ? 1 : 0;
				schedule->set_reverse(schedule_entry->reverse, schedule->get_current_stop());
				if(line.is_bound())
				{
					schedule_t* line_schedule = line->get_schedule();
					schedule_entry_t &line_entry = line_schedule->entries[schedule->get_current_stop()];
					line_entry.reverse = schedule_entry->reverse;
					update_line = true;
				}
			}

			last_stop_was_depot = false;

			if(schedule_entry->reverse == 1 || haltestelle_t::get_halt(schedule_entry->pos, get_owner()).is_bound())
			{
				// The convoy must stop at the current route's end.
				break;
			}
			advance_schedule(true);
			schedule_advanced = true;
			schedule_entry = &schedule->entries[schedule->get_current_stop()];
			// The below does not actually change the stored route: it only checks that the route is valid.
			success = front()->reroute(route.get_count() - 1, schedule_entry->pos);
		}

		if (schedule_advanced)
		{
			// Reset these for now to allow waypoint check below to work. The
			// lookahead may have crossed a mirrored schedule end and toggled
			// the direction, so restore that as well as the cursor.
			ziel = original_destination;
			schedule->set_current_stop(original_current_stop);
			reverse_schedule = original_reverse_schedule;
		}

		if (update_line)
		{
#ifdef MULTI_THREAD
			pthread_mutex_lock(&step_convois_mutex);
			world()->await_path_explorer();
#endif
			// There is no need to renew stops here, as this update can only ever come
			// from a change in reversing status, which does not require renewing stops.
			simlinemgmt_t::update_line(line, true);
#ifdef MULTI_THREAD
			int error = pthread_mutex_unlock(&step_convois_mutex);
			assert(error == 0);
			(void)error;
#endif
		}
	}

	allow_clear_reservation = true;

	if(success != route_t::valid_route && success != route_t::valid_route_halt_too_short)
	{
		if(state != NO_ROUTE && state != NO_ROUTE_TOO_COMPLEX)
		{
			set_state(success == route_t::route_too_complex ? NO_ROUTE_TOO_COMPLEX : NO_ROUTE);
			no_route_retry_count = 0;
			if (line.is_bound()) {
				line->set_state(simline_t::line_has_stuck_convoy);
			}
			// The message system is main-thread only: defer it to step().
			defer_message(defer_no_route, ziel);
		}
		// wait before next attempt for a normal no route.
		// For a "too complex" no route, wait much, much longer, as this can cause serious lag
		// when repeated many times. The expectation is that the player will manually find
		// another route in this state.
		if (success == route_t::route_too_complex)
		{
			// 2 minutes
			wait_lock_next_step = 7200000;
		}
		else
		{
			// 25 seconds
			wait_lock_next_step = 25000;
		}
	}
	else
	{
		bool route_ok = true;
		const uint8 current_stop = schedule->get_current_stop();
		if(front()->get_waytype() != water_wt)
		{
			air_vehicle_t *const plane = dynamic_cast<air_vehicle_t *>(front());
			uint32 takeoff = 0, search = 0, landing = 0;
			air_vehicle_t::flight_state plane_state = air_vehicle_t::taxiing;
			if(plane)
			{
				// due to the complex state system of aircraft, we have to save index and state
				plane->get_event_index(plane_state, takeoff, search, landing);
			}

			ziel = schedule->get_current_entry().pos;

			// set next schedule target position if next is a waypoint
			if(is_waypoint(ziel))
			{
				schedule_target = ziel;
			}

			// continue route search until the destination is a station/stop or a reversing waypoint
			while(is_waypoint(ziel) && schedule->get_current_entry().reverse < 1 && !gr->get_depot())
			{
				allow_clear_reservation = false;
				start = ziel;
				advance_schedule();
				ziel = schedule->get_current_entry().pos;

				if(schedule->get_current_stop() == current_stop)
				{
					// looped around without finding a halt => entire schedule is waypoints.
					break;
				}

				route_t next_segment;
				const route_t::route_result_t result = front()->calc_route(start, ziel, speed_to_kmh(get_min_top_speed()), has_tall_vehicles(), &next_segment);
				if (result != route_t::valid_route)
				{
					// do we still have a valid route to proceed => then go until there
					if(route.get_count() > 1)
					{
						break;
					}
					// we are stuck on our first routing attempt => give up
					if(state != NO_ROUTE && state != NO_ROUTE_TOO_COMPLEX)
					{
						set_state(result == route_t::route_too_complex ? NO_ROUTE_TOO_COMPLEX : NO_ROUTE);
						// The message system is main-thread only: defer it to step().
						defer_message(defer_no_route, ziel);
					}
					// wait 25s before next attempt
					wait_lock_next_step = 25000;
					route_ok = false;
					break;
				}
				else
				{
					bool looped = false;
					if(  front()->get_waytype() != air_wt  )
					{
						// check if the route circles back on itself (only check the first tile, should be enough)
						looped = route.is_contained(next_segment.at(1));
#if 0
						// this will forbid an eight figure, which might be clever to avoid a problem of reserving one's own track
						for(unsigned i = 1; i < next_segment.get_count(); i++)
						{
							if(route.is_contained(next_segment.at(i)))
							{
								looped = true;
								break;
							}
						}
#endif
					}

					if(looped)
					{
						// proceed up to the waypoint before the loop. Will pause there for a new route search.
						break;
					}
					else
					{
						uint32 count_offset = route.get_count()-1;
						route.append(&next_segment);
						if(plane)
						{
							// maybe we need to restore index
							air_vehicle_t::flight_state dummy1;
							uint32 new_takeoff, new_search, new_landing;
							plane->get_event_index( dummy1, new_takeoff, new_search, new_landing );
							if(takeoff == 0x7FFFFFFF  &&  new_takeoff != 0x7FFFFFFF)
							{
								takeoff = new_takeoff + count_offset;
							}
							if(landing == 0x7FFFFFFF  &&  new_landing != 0x7FFFFFFF)
							{
								landing = new_landing + count_offset;
							}
							if(search == 0x7FFFFFFF  &&  new_search != 0x7FFFFFF)
							{
								search = new_search + count_offset;
							}
						}
					}
				}
				allow_clear_reservation = true;
			}

			if(plane)
			{
				// due to the complex state system of aircrafts, we have to restore index and state
				plane->set_event_index(plane_state, takeoff, search, landing);
			}
		}

		schedule_target = ziel;
		if(route_ok)
		{
			// When this was single threaded, this was an immediate call to vorfahren(), but this cannot be called when multi-threaded.
			set_state(ROUTE_JUST_FOUND);
			return true;
		}
	}
	return false;
}


/**
 * Ein Fahrzeug hat ein Problem erkannt und erzwingt die
 * Berechnung einer neuen Route
 */
void convoi_t::suche_neue_route()
{
	set_state(ROUTING_1);
	wait_lock = 0;
}

/**
 * Things that call a convoy's route finding
 * but not block reserving
 */
void convoi_t::threaded_step()
{
#ifdef MULTI_THREAD
	// Route finding runs on worker threads while the main thread continues:
	// the lazy summary getters must not write this convoy's shared caches
	// (is_valid, summary members) in that window, so they compute into
	// thread_local temporaries instead (convoy.h).
	convoy_summary_compute_thread_local = true;
#endif

	if (state == ROUTING_2)
	{
		// Only perform route finding in the threaded step
		// because we need to be able to run this at the same
		// time as player interaction in network mode.
		// ROUTING_2 can only be set in step(), so this is
		// deterministic.

		drive_to();
	}

#ifdef MULTI_THREAD
	convoy_summary_compute_thread_local = false;
#endif
}

// Replacement stock is subject to the same availability rules as Depot
// Assembly: a mothballed vehicle, a vehicle still in works or a vehicle before
// its Release Time is not available, and the Recipient must permit this
// convoy. The generic depot_t::find_oldest_newest() is also used to sell
// vehicles and to test obsolete stock, so it is left unfiltered.
static vehicle_t* find_replacement_vehicle(depot_t *dep, const vehicle_desc_t *desc, bool old,
	const vector_tpl<vehicle_t*> &avoid, const convoi_t *cnv, sint64 now)
{
	vehicle_t *found = NULL;
	const uint16 line_id = cnv->get_line().is_bound() ? cnv->get_line().get_id() : 0;
	for (vehicle_t *const veh : dep->get_vehicle_list())
	{
		if (veh == NULL || veh->get_desc() != desc || avoid.is_contained(veh)
			|| !depot_t::vehicle_is_available_for_depot_assembly(veh, now, cnv->self.get_id(), line_id))
		{
			continue;
		}
		if (found == NULL
			|| (old ? veh->get_purchase_time() < found->get_purchase_time()
				: veh->get_purchase_time() > found->get_purchase_time()))
		{
			found = veh;
		}
	}
	return found;
}

// Buy a complete compulsory coupled set from the second-hand market for a
// replacement recipe. The set must match the recipe from `start` onwards, so
// the replacement receives exactly the vehicles it asked for and never a
// locomotive without its tender. Returns true and sets `bought` to the number
// of recipe entries consumed when the set was bought.
static bool buy_second_hand_replacement_set(player_t *buyer, depot_t *dep,
	const vector_tpl<const vehicle_desc_t*> *recipe, uint32 start, uint32 &bought,
	vector_tpl<vehicle_t*> &new_vehicles)
{
	bought = 0;
	second_hand_market_t *const market = world()->get_second_hand_market();
	if (market == NULL  ||  start >= recipe->get_count())
	{
		return false;
	}
	slist_tpl<const vehicle_desc_t *> chain;
	get_compulsory_coupling_chain(recipe->get_element(start), chain);
	const uint32 chain_count = chain.get_count();
	if (chain_count == 0  ||  start + chain_count > recipe->get_count())
	{
		return false;
	}
	for (uint32 i = 0; i < chain_count; i++)
	{
		if (recipe->get_element(start + i) != chain.at(i))
		{
			return false;
		}
	}

	for (second_hand_listing_t *const candidate : market->get_listings())
	{
		if (candidate->vehicle == NULL  ||  candidate->vehicle->get_desc() != chain.at(0)
			||  candidate->seller_nr == buyer->get_player_nr()
			||  world()->get_player(candidate->seller_nr) == NULL)
		{
			continue;
		}
		vector_tpl<second_hand_listing_t *> coupled;
		if (!market->get_coupled_listings(candidate, coupled)  ||  coupled.get_count() != chain_count)
		{
			continue;
		}
		bool valid = true;
		sint64 total = 0;
		for (uint32 i = 0; valid  &&  i < chain_count; i++)
		{
			vehicle_t *const vehicle = coupled[i]->vehicle;
			if (vehicle == NULL  ||  vehicle->get_desc() != chain.at(i))
			{
				valid = false;
				break;
			}
			const vehicle_desc_t *const desc = vehicle->get_desc();
			if (desc->get_waytype() != dep->get_wegtyp()
				|| (desc->get_power() > 0  &&  (desc->get_traction_type() & dep->get_traction_types()) == 0))
			{
				valid = false;
				break;
			}
			total += coupled[i]->price;
			total += vehicle->calc_delivery_cost(coupled[i]->origin_depot, dep->get_pos());
			if (vehicle->get_is_mothballed())
			{
				total += world()->calc_adjusted_monthly_figure(vehicle->get_fixed_cost(world()));
			}
		}
		if (!valid  ||  !buyer->can_afford(total))
		{
			continue;
		}

		for (uint32 i = 0; i < chain_count; i++)
		{
			second_hand_listing_t *const listing = coupled[i];
			vehicle_t *const vehicle = listing->vehicle;
			player_t *const seller = world()->get_player(listing->seller_nr);
			const vehicle_desc_t *const desc = vehicle->get_desc();
			const sint64 sale_price = listing->price;
			const sint64 delivery_cost = vehicle->calc_delivery_cost(listing->origin_depot, dep->get_pos());

			vehicle->set_owner(buyer);
			if (vehicle->get_is_mothballed())
			{
				// A mothballed vehicle returns to service on purchase, as in an
				// ordinary second-hand purchase; the buyer pays one month's
				// fixed maintenance for the transition.
				vehicle->un_mothball();
			}
			vehicle->set_pos(dep->get_pos());
			vehicle->set_second_hand_purchase(sale_price, seller->get_player_nr(), listing->origin_depot);

			buyer->book_new_vehicle(-sale_price, dep->get_pos().get_2d(), desc->get_waytype());
			buyer->book_vehicle_number(1, desc->get_waytype());
			seller->book_new_vehicle(sale_price, dep->get_pos().get_2d(), desc->get_waytype());
			seller->book_vehicle_number(-1, desc->get_waytype());
			seller->append_disposal_record(desc, 1, player_t::disposal_record_t::outcome_sold,
				buyer->get_player_nr(), sale_price, listing->origin_depot);
			if (delivery_cost > 0)
			{
				buyer->book_running_costs(-delivery_cost, desc->get_waytype());
			}

			cbuffer_t message;
			char price[128];
			money_to_string(price, (double)sale_price / 100.0);
			message.printf(translator::translate("%s sold %s to %s for %s."),
				seller->get_name(), translator::translate(desc->get_name()), buyer->get_name(), price);
			world()->get_message()->add_message(message, dep->get_pos().get_2d(), message_t::general,
				color_idx_to_rgb(seller->get_player_color1() + env_t::gui_player_color_dark));

			new_vehicles.append(vehicle);
		}
		for (second_hand_listing_t *const listing : coupled)
		{
			market->remove_listing(listing, false);
		}
		bought = chain_count;
		return true;
	}
	return false;
}


bool convoi_t::replace_now(depot_t *dep, sint32 *upgrade_wait)
{
	bool autostart = false;

	if (dep != NULL && replace && replace->get_replacing_vehicles()->get_count() > 0)
	{
		autostart = replace->get_autostart();

		// Knightly : before replacing, copy the existing set of goods category indices
		minivec_tpl<uint8> old_goods_catg_index(goods_catg_index.get_count());
		vector_tpl<uint8> old_passenger_classes_carried;
		vector_tpl<uint8> old_mail_classes_carried;

		for (uint8 i = 0; i < goods_catg_index.get_count(); ++i)
		{
			if (i == goods_manager_t::INDEX_PAS)
			{
				for (uint32 j = 0; j < passenger_classes_carried.get_count(); ++j)
				{
					old_passenger_classes_carried.append(passenger_classes_carried[j]);
				}
			}
			else if (i == goods_manager_t::INDEX_MAIL)
			{
				for (uint32 j = 0; j < mail_classes_carried.get_count(); ++j)
				{
					old_mail_classes_carried.append(mail_classes_carried[j]);
				}
			}
			old_goods_catg_index.append(goods_catg_index[i]);
		}

		{
			char buf[256];
			name_offset = sprintf(buf, "(%i) ", self.get_id());
			tstrncpy(buf + name_offset, translator::translate(front()->get_desc()->get_name()), 116);
			const bool keep_name = strcmp(get_name(), buf);
			vector_tpl<vehicle_t*> new_vehicles;
			vehicle_t* veh = NULL;
			const sint64 now = welt->get_ticks();
			const vector_tpl<const vehicle_desc_t*> *const replacing = replace->get_replacing_vehicles();
			// Acquire the new one. A second-hand purchase can supply a whole
			// compulsory coupled set, so the index is advanced by the number of
			// recipe entries that the purchase consumed.
			uint32 replace_index = 0;
			while (replace_index < replacing->get_count())
			{
				const vehicle_desc_t *const replacing_vehicle = replacing->get_element(replace_index);
				veh = NULL;
				// First - check whether there are any of the required vehicles already
				// in the convoy (free)
				for (uint8 k = 0; k < vehicle_count; k++)
				{
					if (vehicle[k]->get_desc() == replacing_vehicle)
					{
						veh = remove_vehicle_at(k);
						break;
					}
				}

				if (veh == NULL && replace->get_allow_using_existing_vehicles())
				{
					// Second - check whether there are any of the required vehicles already
					// in the depot and available under the same rules as Depot Assembly.
					veh = find_replacement_vehicle(dep, replacing_vehicle, true, new_vehicles, this, now);
				}

				if (veh == NULL && !replace->get_retain_in_depot())
				{
					// Third - check whether the vehicle can be upgraded (cheap)
					// Note: if "retain in depot" is selected, do not upgrade, as
					// the old vehicles will be needed (e.g., for a cascade).
					for (uint16 j = 0; j < vehicle_count; j++)
					{
						for (uint8 c = 0; c < vehicle[j]->get_desc()->get_upgrades_count(); c++)
						{
							if (replacing_vehicle == vehicle[j]->get_desc()->get_upgrades(c))
							{
								if (upgrade_wait)
								{
									// An upgrade in place is an overhaul-equivalent
									// transaction, not a purchase of new stock.
									const sint32 wait = (sint32)((welt->ticks_per_world_month * vehicle[j]->get_desc()->get_overhaul_month_tenths()) / 10u);
									*upgrade_wait = max(*upgrade_wait, wait);
								}
								veh = vehicle_builder_t::build(get_pos(), get_owner(), NULL, replacing_vehicle, true);
								upgrade_vehicle(j, veh);
								remove_vehicle_at(j);
								goto end_loop;
							}
						}
					}
				}
			end_loop:

				if (veh == NULL && replace->get_purchase_second_hand())
				{
					// Fourth - prefer a complete compulsory set that another
					// company has listed on the second-hand market.
					uint32 bought = 0;
					if (buy_second_hand_replacement_set(owner, dep, replacing, replace_index, bought, new_vehicles))
					{
						replace_index += bought;
						continue;
					}
				}

				if (veh == NULL)
				{
					// Fifth - if all else fails, buy from new (expensive).
					veh = dep->buy_vehicle(replacing_vehicle, livery_scheme_index);
				}

				// This new method is needed to enable this method to iterate over
				// the existing vehicles in the convoy while it is adding new vehicles.
				// They must be added to temporary storage, and appended to the existing
				// convoy at the end, after the existing convoy has been deleted.
				assert(veh);
				if (veh)
				{
					new_vehicles.append(veh);
				}
				replace_index++;
			}

			//First, delete the existing convoy
			const uint8 disposal = replace->get_disposal();
			for (sint8 a = vehicle_count - 1; a >= 0; a--)
			{
				if (disposal == replace_data_t::disposal_sale)
				{
					// A vehicle put up for sale leaves the Consist and becomes a
					// market listing. It remains the company's asset and keeps
					// incurring its fixed cost until another company buys it.
					vehicle_t *const old_veh = remove_vehicle_at(a);
					old_veh->discard_cargo();
					old_veh->set_leading(false);
					old_veh->set_last(false);
					second_hand_market_t *const market = welt->get_second_hand_market();
					if (market != NULL)
					{
						old_veh->set_pos(koord3d::invalid);
						old_veh->clear_second_hand_purchase();
						market->list_vehicle(old_veh, owner, old_veh->calc_sale_value(), dep->get_pos(), second_hand_player, 0);
					}
					else
					{
						// The market always exists in a loaded world; fall back to
						// scrapping rather than leaking the vehicle if it does not.
						const sint64 value = old_veh->calc_scrap_value();
						waytype_t wt = old_veh->get_desc()->get_waytype();
						owner->book_new_vehicle(value, dep->get_pos().get_2d(), wt);
						owner->book_vehicle_number(-1, wt);
						delete old_veh;
					}
				}
				else if (disposal == replace_data_t::disposal_scrap)
				{
					//Sell any vehicles not upgraded or kept for scrap.
					sint64 value = vehicle[a]->calc_scrap_value();
					waytype_t wt = vehicle[a]->get_desc()->get_waytype();
					owner->book_new_vehicle(value, dep->get_pos().get_2d(), wt);
					owner->book_vehicle_number(-1, wt);
					delete vehicle[a];
					// Clear the slot: front() reads vehicle[0] regardless of
					// vehicle_count, and the first replacement append would
					// otherwise pass the freed pointer to
					// update_default_name().
					vehicle[a] = NULL;
					vehicle_count--;
				}
				else
				{
					vehicle_t* old_veh = remove_vehicle_at(a);
					old_veh->discard_cargo();
					old_veh->set_leading(false);
					old_veh->set_last(false);

					// A Cascade step may name the depot at which the next step
					// will look for retained vehicles. Delivery is a charged
					// transfer, as in a second-hand purchase.
					depot_t *receiving = dep;
					const koord3d &receiving_pos = replace->get_receiving_depot();
					if (receiving_pos != koord3d::invalid  &&  receiving_pos != dep->get_pos())
					{
						grund_t *receiving_ground = welt->lookup(receiving_pos);
						depot_t *candidate = receiving_ground != NULL ? receiving_ground->get_depot() : NULL;
						const sint64 delivery = old_veh->calc_delivery_cost(dep->get_pos(), receiving_pos);
						if (candidate != NULL  &&  candidate->get_owner_nr() == owner->get_player_nr()
							&&  candidate->is_suitable_for(old_veh)  &&  owner->can_afford(delivery))
						{
							owner->book_vehicle_maintenance_one_off(-delivery, old_veh->get_desc()->get_waytype());
							old_veh->set_pos(receiving_pos);
							receiving = candidate;
						}
						else
						{
							cbuffer_t msg;
							msg.printf(translator::translate("%s could not be delivered to the receiving depot; it stays at the release depot."),
								translator::translate(old_veh->get_desc()->get_name()));
							welt->get_message()->add_message(msg, dep->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | owner->get_player_nr());
						}
					}
					receiving->get_vehicle_list().append(old_veh);
				}
			}
			// A replacement keeps the direction in which the Consist was
			// traversing its schedule; reset() clears the flag.
			const bool old_reverse_schedule = reverse_schedule;
			vehicle_count = 0;
			reset();
			reverse_schedule = old_reverse_schedule;

			//Next, add all the new vehicles to the convoy in order.
			for (auto new_vehicle : new_vehicles)
			{
				dep->append_vehicle(self, new_vehicle, false, false);
			}

			if (!keep_name)
			{
				set_name(front()->get_desc()->get_name());
			}

			clear_replace();

			if (line.is_bound()) {
				line->recalc_status();
				if (line->get_replacing_convoys_count() == 0) {
					char buf[256];
					sprintf(buf, translator::translate("Replacing\nvehicles of\n%-20s\ncompleted"), line->get_name());
					welt->get_message()->add_message(buf, home_depot.get_2d(), message_t::general, PLAYER_FLAG | get_owner()->get_player_nr(), IMG_EMPTY);
				}

			}

			// Knightly : recalculate goods category index and determine if refresh is needed
			recalc_catg_index();
			// Also recalculate classes carried
			calc_classes_carried();

			minivec_tpl<uint8> catg_differences(goods_catg_index.get_count() + old_goods_catg_index.get_count());
			minivec_tpl<uint8> passenger_class_differences;
			minivec_tpl<uint8> mail_class_differences;

			// removed categories and classes: present in old category list but not in new category list
			for (uint8 i = 0; i < old_goods_catg_index.get_count(); ++i)
			{
				if (!goods_catg_index.is_contained(old_goods_catg_index[i]))
				{
					catg_differences.append(old_goods_catg_index[i]);
				}
				else
				{
					// The categories are the same in both: but what about the classes?
					// Only relevant for passengers and mail.
					if (i == goods_manager_t::INDEX_PAS)
					{
						for (uint32 j = 0; j < passenger_classes_carried.get_count(); j++)
						{
							if (old_passenger_classes_carried.get_count() <= j || !passenger_classes_carried.is_contained(old_passenger_classes_carried.get_element(j)))
							{
								passenger_class_differences.append(j);
							}
						}

						for (uint32 j = 0; j < old_passenger_classes_carried.get_count(); j++)
						{
							if (passenger_classes_carried.get_count() <= j || !old_passenger_classes_carried.is_contained(passenger_classes_carried.get_element(j)))
							{
								passenger_class_differences.append(j);
							}
						}
					}

					if (i == goods_manager_t::INDEX_MAIL)
					{
						for (uint8 j = 0; j < mail_classes_carried.get_count(); j++)
						{
							if (old_mail_classes_carried.get_count() <= j || !mail_classes_carried.is_contained(old_mail_classes_carried.get_element(j)))
							{
								mail_class_differences.append(j);
							}
						}

						for (uint8 j = 0; j < old_mail_classes_carried.get_count(); j++)
						{
							if (mail_classes_carried.get_count() <= j || !old_mail_classes_carried.is_contained(mail_classes_carried.get_element(j)))
							{
								mail_class_differences.append(j);
							}
						}
					}
				}
			}

			// added categories : present in new category list but not in old category list
			for (uint8 i = 0; i < goods_catg_index.get_count(); ++i)
			{
				if (!old_goods_catg_index.is_contained(goods_catg_index[i]))
				{
					catg_differences.append(goods_catg_index[i]);
				}
			}

			if (catg_differences.get_count() > 0)
			{
				if (line.is_bound())
				{
					// let the line decide if refresh is needed
					line->recalc_catg_index();
				}
				else
				{
					// Refresh only those categories which are either removed or added to the category list
					haltestelle_t::refresh_routing(schedule, catg_differences, &passenger_class_differences, &mail_class_differences, owner);
				}
			}

			if (autostart) {
				dep->start_convoi(self, false);
			}
		}
	}

	return autostart;
}

/**
 * Asynchroneous single-threaded stepping of convoys
 */
void convoi_t::step()
{
	if(  deferred_message != defer_none  )
	{
		// A convoy worker thread recorded this during route finding; the
		// message system may only be touched by the main thread. Post before
		// the wait_lock checks so that the message is not delayed by them.
		const deferred_message_kind kind = deferred_message;
		const koord3d pos = deferred_message_pos;
		deferred_message = defer_none;
		if(  kind == defer_halt_too_short  )
		{
			cbuffer_t buf;
			buf.printf( translator::translate("Vehicle %s cannot choose because stop too short!"), get_name());
			welt->get_message()->add_message( (const char *)buf, pos.get_2d(), front()->get_waytype() == road_wt ? message_t::traffic_jams : message_t::warnings, PLAYER_FLAG | get_owner()->get_player_nr(), front()->get_base_image() );
		}
		else if (kind == defer_unaffordable_overhaul_skip)
		{
			cbuffer_t buf;
			buf.printf(translator::translate("Convoy %s cannot afford the overhaul; the depot visit is skipped."), get_name());
			welt->get_message()->add_message(buf, pos.get_2d(), message_t::warnings, PLAYER_FLAG | get_owner()->get_player_nr(), IMG_EMPTY);
		}
		else
		{
			get_owner()->report_vehicle_problem(self, pos);
		}
	}

	if (traction_mode == vehicle_desc_t::unknown && vehicle_count > 0)
	{
		// A save or a consist built outside the normal metrics path may reach
		// the first step before a mode has been selected.
		recalc_metrics();
	}

	for (uint8 i = 0; i < vehicle_count; i++)
	{
		vehicle[i]->replenish_from_electric_way(1);
	}

	// A replacement that became due on a depot visit is executed here, outside
	// vehicle_t::do_drive(), so deleting the old vehicles cannot invalidate a
	// vehicle on the drive call stack. A held Consist in INITIAL has a
	// 25000 ms wait_lock, so this check must run before the wait_lock return.
	if (state == INITIAL && replace != NULL
		&& (replace->get_replace_at() == replace_data_t::automatic
			|| replace->get_replace_at() == replace_data_t::immediate
			|| replace->get_replace_at() == replace_data_t::on_replenish))
	{
		const grund_t *const depot_gr = welt->lookup(get_pos());
		depot_t *const dep = depot_gr != NULL ? depot_gr->get_depot() : NULL;
		if (dep != NULL && replace_now(dep))
		{
			return;
		}
	}

	if (state == INITIAL)
	{
		complete_stored_replenishment();
	}

	if(wait_lock !=0)
	{
		return;
	}

	if (wait_lock_next_step != 0) {
		// threaded_step cannot update wait_lock directly
		wait_lock = wait_lock_next_step;
		wait_lock_next_step = 0;
		return;
	}

	checked_tile_this_step = koord3d::invalid;

	// moved check to here, as this will apply the same update
	// logic/constraints convois have for manual schedule manipulation
	if (line_update_pending.is_bound()) {
		check_pending_updates();
	}

	uint8 position;
	bool rev;
	grund_t* gr;

	strasse_t* str;
	switch(state)
	{
		case INITIAL:
			// A pending replacement is handled above, before the wait_lock return.
			break;

		case ROUTING_2:
		case DUMMY5:
		break;

		case LAYOVER:
		case SHUNTING:
			// We will only get here if wait_lock == 0. For a convoy that has
			// just completed a consist order, this evaluates the departure
			// conditions (minimum loading, spacing slot, etc.) that were
			// deliberately skipped when the SHUNTING state was entered, so that
			// the convoy does not depart immediately on the shunting delay
			// expiring regardless of loading or spacing.
			check_departure(haltestelle_t::get_halt(get_pos(), owner));
			break;

		case REVERSING:

			if (true) // Necessary for compiling only due to the need to define variables in a single case.
			{
				position = schedule ? schedule->get_current_stop() : 0;
				rev = !reverse_schedule;
				schedule->increment_index(&position, &rev);

				halthandle_t this_halt = haltestelle_t::get_halt(front()->get_pos(), owner);
				if (this_halt == haltestelle_t::get_halt(schedule->entries[position].pos, owner))
				{
					// Load any newly arrived passengers/mail bundles/goods before setting off.
					laden();
				}
				// A convoy starts after reversing
				set_state(CAN_START);

				if (front()->last_stop_pos == front()->get_pos())
				{
					book_waiting_times();
				}
			}

			break;

		case EDIT_SCHEDULE:
			// schedule window closed?
			if (schedule != NULL && schedule->is_editing_finished())
			{
				set_schedule(schedule);
				schedule_target = koord3d::invalid;

				if (schedule->empty())
				{
					// no entry => no route ...
					set_state(NO_ROUTE);
					// A convoy without a schedule should not be left lingering on the map.
					emergency_go_to_depot();
					// Get out of this routine; object might be destroyed.
					return;
				}
				else
				{
					// The schedule window might be closed whilst this vehicle is still loading.
					// Do not allow the player to cheat by sending the vehicle on its way before it has finished.
					const sint64 time = arrival_time < WAIT_INFINITE ? arrival_time : welt->get_ticks();
					bool can_go = true;
					const uint32 reversing_time = schedule->get_current_entry().reverse == 1 ? calc_reverse_delay() : 0;
					can_go = can_go || welt->get_ticks() > go_on_ticks;
					can_go = can_go && welt->get_ticks() > time + ((sint64)current_loading_time - (sint64)reversing_time);
					can_go = can_go || no_load;

					grund_t *gr = welt->lookup(schedule->get_current_entry().pos);
					depot_t * this_depot = NULL;
					bool go_to_depot = false;
					if (gr)
					{
						this_depot = gr->get_depot();
						if (this_depot && this_depot->is_suitable_for(front()))
						{
							if (schedule->get_current_entry().pos == get_pos())
							{
								// If it's a suitable depot, move into the depot
								// This check must come before the station check, because for
								// ships we may be in a depot and at a sea stop!
								enter_depot(gr->get_depot(), schedule->get_current_entry().minimum_loading);
								break;
							}
							else
							{
								// The go to depot command has been set previously and has not been unset.
								can_go = true;
								wait_lock = (sint32)((time + ((sint64)current_loading_time - (sint64)reversing_time)) - welt->get_ticks());
								go_to_depot = true;
							}
						}
					}

					halthandle_t h = haltestelle_t::get_halt(get_pos(), get_owner());
					if (!go_to_depot && h.is_bound() && h == haltestelle_t::get_halt(schedule->get_current_entry().pos, get_owner()))
					{
						// We are at the station we are scheduled to be at
						// (possibly a different platform)
						if (route.get_count() > 0)
						{
							koord3d const& pos = route.back();
							if (h == haltestelle_t::get_halt(pos, get_owner()))
							{
								// If this is also the station at the end of the current route
								// (the correct platform)
								if (get_pos() == pos)
								{
									// And this is also the correct platform... then load.
									set_state(LOADING);
									break;
								}
								else
								{
									// Right station, wrong platform
									set_state(can_go ? DRIVING : LOADING);
									break;
								}
							}
						}
						else
						{
							// We're at the scheduled station,
							// but there is no programmed route.
							if (can_go)
							{
								// Checking for a route is now multi-threaded
								// Calculate a route in the next threaded step.
								if (prepare_for_routing())
								{
									set_state(ROUTING_2);
								}
								break;
							}
							else
							{
								set_state(LOADING);
							}
						}
					}

					// We aren't at our destination; start routing.
					set_state(can_go ? ROUTING_1 : LOADING);
				}
			}
			else
			{
				break;
			}

		case ROUTING_1:
		{
			vehicle_t* v = front();

			if (schedule->empty()) {
				set_state(NO_ROUTE);
				owner->report_vehicle_problem(self, koord3d::invalid);

			}
			else {
				// check first, if we are already there:
				assert(schedule->get_current_stop()<schedule->get_count());
				if (v->get_pos() == schedule->get_current_entry().pos) {
					advance_schedule();
				}
				// Calculate a route in the next threaded step.
				if (prepare_for_routing())
				{
					set_state(ROUTING_2);
				}
			}
		}
		break;

		case OUT_OF_RANGE:
		case NO_ROUTE:
		case NO_ROUTE_TOO_COMPLEX:
		{
			reserve_own_tiles();
			// Self-healing for a vehicle combination that cannot run the network:
			// no traction, or only traction that needs electrification. No retry
			// of the route search can help, so send the convoy to a depot with an
			// explicit warning rather than letting it block the way.
			if ((state == NO_ROUTE || state == NO_ROUTE_TOO_COMPLEX) && is_route_failure_from_combination())
			{
				cbuffer_t buf;
				buf.printf(translator::translate("Convoy %s cannot continue with its present vehicles: sending it to a depot."), get_name());
				// needs_electrification() is also true when no vehicle supplies
				// power, so the power test names the cause first.
				const bool unpowered = !has_power();
				buf.append(" ");
				buf.append(translator::translate(unpowered
					? "It has no powered vehicle."
					: "Its electric traction needs electrified track."));
				buf.append(" ");
				buf.append(translator::translate(unpowered
					? "A change to a powered vehicle at a stop lets it continue; see Consist Recombination in the help."
					: "A locomotive change at the last electrified stop lets it continue; see Consist Recombination in the help."));
				welt->get_message()->add_message(buf, front()->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | get_owner()->get_player_nr(), IMG_EMPTY);
				emergency_go_to_depot();
				return;
			}
			// stuck vehicles
			if (no_route_retry_count < 7)
			{
				no_route_retry_count++;
			}
			if (no_route_retry_count >= 3 && front()->get_waytype() != water_wt && (!welt->lookup(get_pos())->is_water()))
			{
				// If the convoy is stuck for too long, send it to a depot.
				emergency_go_to_depot();
				// get out of this routine; vehicle might be destroyed
				return;
			}
			else if (schedule->empty())
			{
				// no entries => no route ...
			}
			else
			{
				// Calculate a route in the next threaded step.
				if (prepare_for_routing())
				{
					set_state(ROUTING_2);
				}
			}
			break;
		}

		case ROUTE_JUST_FOUND:
			{
			gr = welt->lookup(get_pos());
			bool started_from_depot = false;
			if (depot_t* dep = gr ? gr->get_depot() : NULL)
			{
				started_from_depot = dep->start_convoi(self, false);
			}

			// A convoy that is still stored in a depot has its vehicles flagged
			// not_on_map. Driving it here would add those vehicles to tiles while
			// leaving the depot's list and the driving state intact, and deleting
			// them later would leave dangling tile references. Keep such a convoy
			// at the depot when the start was refused (or no depot was found).
			if (!started_from_depot && vehicle_count > 0 && front()->get_flag(obj_t::not_on_map))
			{
				set_state(INITIAL);
				wait_lock = 0;
				if (depot_t* dep = gr ? gr->get_depot() : NULL)
				{
					home_depot = dep->get_pos();
				}
				break;
			}

			// This used to be part of drive_to(), but this was not suitable for use in a multi-threaded state.
			gr = welt->lookup(get_route()->back());
			if (front()->get_waytype() == track_wt || front()->get_waytype() == tram_wt || front()->get_waytype() == narrowgauge_wt || front()->get_waytype() == maglev_wt || (front()->get_waytype() == monorail_wt && gr && !gr->get_depot()))
			{
				rail_vehicle_t* rv = (rail_vehicle_t*)back();
				rail_vehicle_t* rv_front = (rail_vehicle_t*)front();
				if (rv_front->get_working_method() != one_train_staff && rv_front->get_working_method() != token_block)
				{
					rv->unreserve_station();
				}
			}
			vorfahren();
			if (!started_from_depot)
			{
				update_route_cache_after_route();
			}

			break;
			}

		case CAN_START:
		case CAN_START_ONE_MONTH:
		case CAN_START_TWO_MONTHS:
			{
				vehicle_t* v = front();

				sint32 restart_speed = -1;
				if( v->can_enter_tile( restart_speed, 0 ) ) {
					// can reserve new block => drive on
					set_state((steps_driven>=0) ? LEAVING_DEPOT : DRIVING);
					if(haltestelle_t::get_halt(v->get_pos(),owner).is_bound()) {
						v->play_sound();
					}
				}
				else if(  steps_driven==0  ) {
					// on rail depot tile, do not reserve this
					if(  grund_t *gr = welt->lookup(front()->get_pos())  ) {
						if (schiene_t* const sch0 = obj_cast<schiene_t>(gr->get_weg(front()->get_waytype()))) {
							sch0->unreserve(front());
						}
					}
				}
				if(restart_speed>=0) {
					set_akt_speed(restart_speed);
				}
				if(  front()->get_waytype()==road_wt  ) {
					overtaking_mode_t overtaking_mode = static_cast<strasse_t*>(welt->lookup(get_pos())->get_weg(road_wt))->get_overtaking_mode();
					if(  (state==CAN_START  ||  state==CAN_START_ONE_MONTH)  &&  overtaking_mode>oneway_mode  ) {
						set_tiles_overtaking( 0 );
					}
				}
			}
			break;

		case WAITING_FOR_CLEARANCE_ONE_MONTH:
		case WAITING_FOR_CLEARANCE_TWO_MONTHS:
		case WAITING_FOR_CLEARANCE:
			{
				sint32 restart_speed = -1;
				if (front()->get_convoi() != this)
				{
					front()->set_convoi(this);
				}

				if (front()->can_enter_tile(restart_speed,0)) {
					set_state((steps_driven>=0) ? LEAVING_DEPOT : DRIVING);
				}
				if(restart_speed>=0) {
					set_akt_speed(restart_speed);
				}
				if(  front()->get_waytype()==road_wt  ) {
					overtaking_mode_t overtaking_mode = static_cast<strasse_t*>(welt->lookup(get_pos())->get_weg(road_wt))->get_overtaking_mode();
					if(  state!=DRIVING  &&  overtaking_mode>oneway_mode  ) {
						set_tiles_overtaking( 0 );
					}
				}
			}

			if (wait_lock < 1)
			{
				position = schedule ? schedule->get_current_stop() : 0;
				rev = !reverse_schedule;
				schedule->increment_index(&position, &rev);
				halthandle_t this_halt = haltestelle_t::get_halt(front()->get_pos(), owner);
				if (this_halt.is_bound() && this_halt == haltestelle_t::get_halt(schedule->entries[position].pos, owner))
				{
					// Load any newly arrived passengers/mail bundles/goods while waiting for a signal to clear.
					laden();
				}
			}
			break;

		case AWAITING_TRIGGER:
		case AWAITING_RECOMBINATION:
		case REPLENISHING:
		case LOADING:
		case WAITING_FOR_LOADING_THREE_MONTHS:
		case WAITING_FOR_LOADING_FOUR_MONTHS:
			if (state == REPLENISHING)
			{
				// step() returns early while wait_lock > 0, so the replenishment
				// dwell has expired. Restore the counters at completion, then
				// apply the ordinary loading and departure rules.
				complete_replenishment();
				set_state(LOADING);
				if (replace != NULL && replace->get_replace_at() == replace_data_t::on_replenish)
				{
					// The replenishment point is the trigger. Give this Consist
					// its own recipe marked automatic, stop new loading and set
					// the depot-when-empty flag. The ordinary loading case below
					// sends the Consist to a depot once it is empty, using the
					// replacement's Use home depot setting.
					replace_data_t *const due = replace->clone_for_convoy();
					due->set_replace_at(replace_data_t::automatic);
					set_replace(due);
					set_no_load(true);
					depot_when_empty = true;
				}
			}
			laden();
			if (state == REPLENISHING)
			{
				// A new replenishment dwell started while loading; wait for it
				// instead of falling through to SELF_DESTRUCT below.
				break;
			}
			if (state != SELF_DESTRUCT)
			{
				//When loading, vehicle should not be on passing lane.
				str = (strasse_t*)welt->lookup(get_pos())->get_weg(road_wt);
				if(  str  ) set_tiles_overtaking(0);
				if(get_depot_when_empty() && has_no_cargo())
				{
					go_to_depot(!replace, (replace && replace->get_use_home_depot()), false);
				}
				else if (is_maintenance_urgently_needed() && !get_withdraw())
				{
					// The convoy is overdue for maintenance (see
					// vehicle_desc_t::maintenance_interval_km): send it to a depot at
					// once rather than only stopping it loading. Do not divert a convoy
					// already bound for a depot, nor one that is being withdrawn.
					const grund_t* const target_gr = welt->lookup(schedule->get_current_entry().pos);
					if (!target_gr || !target_gr->get_depot())
					{
						emergency_go_to_depot(false, true);
					}
				}
				break;
			}
			// fallthrough

			// must be here; may otherwise confuse window management
		case SELF_DESTRUCT:
			welt->set_dirty();
			destroy();
			return; // must not continue method after deleting this object

		default: /* keeps compiler silent*/
			break;
	}

	// calculate new waiting time
	vector_tpl<linehandle_t> lines;
	uint16 conditional_bitfield_receiver;
	uint16 combined;
	bool is_triggered;
	switch( state )
	{

	case AWAITING_TRIGGER:
	{
		const schedule_entry_t &trigger_entry = schedule->get_current_entry();
		conditional_bitfield_receiver = trigger_entry.condition_bitfield_receiver;
		combined = conditional_bitfield_receiver & conditions_bitfield;
		is_triggered = conditional_bitfield_receiver == conditions_bitfield || combined == conditional_bitfield_receiver;

		// The entry's maximum waiting time caps the trigger wait as well as the
		// loading wait. The deadline runs from the arrival. An expired wait
		// leaves the stored trigger bits unchanged, so a trigger stored for
		// this stop is not consumed by the timeout.
		const sint8 waiting_time_shift = trigger_entry.waiting_time_shift;
		const sint64 now = welt->get_ticks();
		const bool wait_expired = waiting_time_shift > 0
			&& arrival_time != WAIT_INFINITE
			&& now >= arrival_time + (welt->ticks_per_world_month >> (16 - (sint64)waiting_time_shift));

		if (!is_triggered && !wait_expired)
		{
			break;
		}

		if (is_triggered)
		{
			if (trigger_entry.is_flag_set(schedule_entry_t::clear_stored_triggers_on_dep))
			{
				reset_all_triggers();
			}
			else
			{
				// Only clear the triggers actually set.
				clear_triggered_conditions(conditional_bitfield_receiver);
			}
		}

		gr = welt->lookup(get_pos());
		if (depot_t* dep = gr ? gr->get_depot() : NULL)
		{
			if (trigger_entry.is_flag_set(schedule_entry_t::conditional_depart_before_wait))
			{
				set_state(ENTERING_DEPOT);
				arrival_time = welt->get_ticks();
				goto ed;
			}
			else
			{
				// Depart as on any scheduled departure: advance past the depot entry if it is still the
				// current one, then route. Leaving directly in LEAVING_DEPOT would drive out on the stale
				// route into the same depot again, and the convoy would never leave the depot's lists.
				if (trigger_entry.pos == get_pos())
				{
					advance_schedule();
				}
				set_state(ROUTING_1);
				wait_lock = 0;
			}
		}
		else
		{
			if (trigger_entry.is_flag_set(schedule_entry_t::conditional_depart_before_wait))
			{
				arrival_time = welt->get_ticks();
			}
			set_state(LOADING);
			// commit_paired_exchange records the stop in last_stop_id for both
			// convoys. When a pair ran while this convoy was held here, the
			// exchange has already been carried out and must not be resolved a
			// second time by the recombination pass below.
			const halthandle_t trigger_halt = haltestelle_t::get_halt(get_pos(), owner);
			if (trigger_halt.is_bound() && last_stop_id == trigger_halt.get_id())
			{
				break;
			}
		}
	}

	case AWAITING_RECOMBINATION:
	{
		// Waiting for the named counterpart (deliberately no timeout).
		// Re-resolve every step and carry out the exchange when it arrives.
		const halthandle_t wait_halt = haltestelle_t::get_halt(get_pos(), owner);
		process_recombination_at_stop(wait_halt, false);
		break;
	}

		// handled by routine
	    case WAITING_FOR_LOADING_THREE_MONTHS:
	    case WAITING_FOR_LOADING_FOUR_MONTHS:
		case LOADING:
			break;

		ed:
		case ENTERING_DEPOT:
			check_departure();
			break;

		// immediate action needed
		case LEAVING_DEPOT:
			last_stop_was_depot = true;
			get_owner()->simlinemgmt.get_lines(schedule->get_type(), &lines);
			for(linehandle_t const l : lines) {
				if(  schedule->matches( welt, l->get_schedule() )  ) {
					// if a line is assigned, set line!
					set_line(l);
					line->renew_stops();
					break;
				}
			}
			if(!line.is_bound())
			{
				register_stops();
			}
			if (front()->get_waytype() != air_wt)
			{
				front()->play_sound();
			}
			// fallthrough

		case SELF_DESTRUCT:
		case DRIVING:
		case ROUTING_2:
		case DUMMY5:
			wait_lock = 0;
			break;

		// just waiting for action here
		case INITIAL:
		case EDIT_SCHEDULE:
			wait_lock = max( wait_lock, 25000 );
			break;

		case EMERGENCY_STOP:
			if(wait_lock < 1)
			{
				set_state(WAITING_FOR_CLEARANCE);
			}
			// fallthrough

		case ROUTING_1:
		case CAN_START:
		case WAITING_FOR_CLEARANCE:
			// action soon needed
			// Bernd Gabriel: simutrans extended may have presets the wait_lock before. Don't overwrite it here, if it ought to wait longer.
			wait_lock = max(wait_lock, 250);
			break;

		// waiting for free way, not too heavy, not to slow
		case CAN_START_ONE_MONTH:
		case WAITING_FOR_CLEARANCE_ONE_MONTH:
		case CAN_START_TWO_MONTHS:
		case WAITING_FOR_CLEARANCE_TWO_MONTHS:
			wait_lock = 2500;
			break;

		case OVERHAUL:
		case MAINTENANCE:
			if (wait_lock <= 0)
			{
				grund_t *gr = welt->lookup(get_pos());
				depot_t *dep = gr ? gr->get_depot() : NULL;
				if (dep && dep->should_hold_convoy(self))
				{
					// The line target is met or the Convoy is manually
					// withdrawn. Convert it to a Held Convoy instead of routing.
					dep->hold_convoy(self);
					break;
				}
				// Depart as on any scheduled departure: advance past the depot entry if it is still
				// the current one, then route. Leaving directly in LEAVING_DEPOT would drive out on
				// the stale route into the same depot again (and never leave the depot's lists).
				if (schedule && schedule->get_current_entry().pos == get_pos())
				{
					advance_schedule();
				}
				set_state(ROUTING_1);
			}
			break;

		case LAYOVER:
		case SHUNTING:
		default: ;
	}
}

void convoi_t::enter_layover(halthandle_t halt)
{
	// We assume that we have already checked whether the station/stop in question can support a layover state
	set_state(LAYOVER);
	wait_lock = seconds_to_ticks(welt->get_settings().get_min_layover_overhead_seconds(), welt->get_settings().get_meters_per_tile());

	for (uint8 i = 0; i < vehicle_count; i++)
	{
		vehicle[i]->mark_loose_at(welt->get_ticks());
	}
	halt->add_laid_over(self);
}

void convoi_t::exit_layover()
{
	halthandle_t halt = haltestelle_t::get_halt(get_pos(), owner);
	if (halt.is_bound())
	{
		halt->remove_laid_over(self);
	}
}

bool convoi_t::is_laid_over_at(halthandle_t halt) const
{
	for (uint16 i = 0; i < vehicle_count; ++i)
	{
		if (vehicle[i] != NULL && haltestelle_t::get_halt(vehicle[i]->get_pos(), owner) == halt)
		{
			return true;
		}
	}
	return false;
}

halthandle_t convoi_t::get_laid_over_halt() const
{
	for (uint16 i = 0; i < vehicle_count; ++i)
	{
		if (vehicle[i] != NULL)
		{
			const halthandle_t halt = haltestelle_t::get_halt(vehicle[i]->get_pos(), owner);
			if (halt.is_bound())
			{
				return halt;
			}
		}
	}
	return halthandle_t();
}

void convoi_t::advance_past_current_depot_entry()
{
	if (schedule && schedule->get_current_entry().pos == get_pos())
	{
		advance_schedule();
	}
}

void convoi_t::advance_schedule(bool lookahead)
{
	advance_schedule_internal(lookahead);

	// Is there a conditional skip order here?
	// If so, check whether the condition is satisfied and perform the skip.
	bool skip = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_skip);

	while(skip)
	{
		// Is the destination a depot? If so, use the depot skip logic for maintenance.
		const grund_t* gr = welt->lookup(schedule->get_current_entry().pos);
		if (gr && gr->get_depot())
		{
#ifdef MULTI_THREAD
			// drive_to() can call advance_schedule() on a convoy worker
			// thread. The affordability test reads finance state and must
			// only run in the committed, main-thread decision. A worker-side
			// visit that reaches this branch is handled at depot arrival by
			// performing only the work that is affordable.
			const bool worker_thread = convoy_summary_compute_thread_local;
#else
			const bool worker_thread = false;
#endif
			// The early decision was taken at the first halt after the
			// previous depot visit. Urgent maintenance always takes the
			// visit, even if the early decision was to skip.
			bool will_visit = conditional_depot_decided
				? conditional_depot_visit
				: is_maintenance_needed();
			if (is_maintenance_urgently_needed())
			{
				will_visit = true;
			}
			if (!will_visit && needs_replenishment_here())
			{
				// A conditional depot entry is also a replenishment point.
				will_visit = true;
			}
			if (!will_visit)
			{
				// If no maintenance is required and this is a conditionally skipped depot, skip the depot call
				advance_schedule_internal(lookahead);
				skip = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_skip);
				if (!worker_thread)
				{
					reset_conditional_depot_state();
				}
			}
			else if (!worker_thread && !is_maintenance_urgently_needed() && !can_afford_overhaul_visit())
			{
				// Do not take a convoy out of service for an overhaul that
				// its owner cannot pay for. An urgently overdue convoy still
				// goes to the depot, where it is held. Advance_schedule() can
				// run on a worker thread, so defer the message to step().
				defer_message(defer_unaffordable_overhaul_skip, schedule->get_current_entry().pos);
				advance_schedule_internal(lookahead);
				skip = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_skip);
				if (!worker_thread)
				{
					reset_conditional_depot_state();
				}
			}
			else if (!worker_thread && line.is_bound() && !line->has_depot_maintenance_slot(schedule->get_current_entry().pos, this))
			{
				// Another convoy of this line already has the depot's
				// maintenance place. Stay in service and reconsider on the
				// next pass. Urgent maintenance never reaches this branch:
				// the test above forces the visit before this point.
				advance_schedule_internal(lookahead);
				skip = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_skip);
				reset_conditional_depot_state();
			}
			else
			{
				skip = false;
			}
		}
		else
		{
			// Is this convoy empty and does it have nothing else to do? If so,
			// skip a non-depot stop. A forced range stop is never skipped, and a
			// facility stop is not skipped when the convoy needs to replenish
			// there: replenishment is something to do even with no cargo.
			// Conditional skip has no effect at a reversing stop: skipping it
			// would move the turning point of the schedule.
			if (get_loading_level() == 0
				&& !schedule->is_reversing_stop(schedule->get_current_stop())
				&& !schedule->get_current_entry().is_flag_set(schedule_entry_t::force_range_stop)
				&& !needs_replenishment_here())
			{
				advance_schedule_internal(lookahead);
				skip = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_skip);
			}
			else
			{
				skip = false;
			}
		}
	}
}

void convoi_t::turn_at_skipped_depot()
{
	if (!schedule || !schedule->is_mirrored() || schedule->get_count() < 3)
	{
		return;
	}

	// A mirrored schedule is traversed as its expanded sequence: the same
	// entry is visited once in each direction. This scan may therefore have to
	// walk both legs before it returns to the current entry.
	const uint16 count = (uint16)(schedule->get_count() * 2 - 2);
	const uint8 current = schedule->get_current_stop();
	uint8 index = current;
	bool rev = reverse_schedule;
	bool used_early_decision = false;
	uint8 previous_entry = current;
	uint8 leg_from_index = current;
	bool leg_from_reversed = rev;
	uint64 distance_to_entry_steps = 0;
	uint64 fallback_leg_steps = 0;
	for (uint16 i = 0; i < count; i++)
	{
		schedule->increment_index(&index, &rev);
		fallback_leg_steps += calc_coordinate_leg_steps(schedule->entries[previous_entry].pos, schedule->entries[index].pos);
		previous_entry = index;
		if (schedule->is_route_stop(index, owner))
		{
			uint32 leg_steps = 0;
			if (get_route_leg_steps(leg_from_index, leg_from_reversed, true, leg_steps))
			{
				distance_to_entry_steps += leg_steps;
			}
			else
			{
				distance_to_entry_steps += fallback_leg_steps;
			}
			fallback_leg_steps = 0;
			leg_from_index = index;
			leg_from_reversed = rev;
		}
		if (index == current)
		{
			// Every entry up to the turning point is skipped: this stop is the end of the schedule.
			reverse_schedule = rev;
			// The skipped conditional depots have been passed for the maintenance
			// decision, as they would have been by advance_schedule(). The next
			// halt evaluates the next visit; without this reset the decision made
			// before the turn would remain in force forever because the skipped
			// depot entry is never reached.
			reset_conditional_depot_state();
			return;
		}

		const schedule_entry_t& entry = schedule->entries[index];
		if (!entry.is_flag_set(schedule_entry_t::conditional_skip))
		{
			return;
		}
		const grund_t* gr = welt->lookup(entry.pos);
		if (!gr || !gr->get_depot())
		{
			return;
		}
		bool will_visit;
		if (!used_early_decision && conditional_depot_decided)
		{
			will_visit = conditional_depot_visit;
		}
		else
		{
			will_visit = is_maintenance_needed();
		}
		used_early_decision = true;
		if (is_maintenance_urgently_needed())
		{
			will_visit = true;
		}
		const bool visit_allowed = is_maintenance_urgently_needed() || can_afford_overhaul_visit();
		const bool will_replenish = visit_allowed
			&& needs_replenishment_at(index, rev, distance_to_entry_steps);
		if ((will_visit || will_replenish)
			&& (!line.is_bound() || line->has_depot_maintenance_slot(entry.pos, this)))
		{
			return;
		}
	}
}

void convoi_t::advance_schedule_internal(bool lookahead)
{
	// A lookahead advance is temporary: drive_to() restores the cursor, so it
	// must not record a round-trip sample or it would shorten the measured
	// cycle. The real departure that follows records the sample.
	if (!lookahead && schedule->get_current_stop() == 0)
	{
		arrival_to_first_stop.add_to_tail(welt->get_ticks());
	}

	// Check whether we should switch direction
	if (schedule->is_mirrored() && schedule->get_current_stop() == schedule->get_count() - 1)
	{
		reverse_schedule = true;
	}
	else if (schedule->is_mirrored() && schedule->get_current_stop() == 0)
	{
		reverse_schedule = false;
	}

	// advance the schedule position
	if (reverse_schedule)
	{
		schedule->advance_reverse();
	}
	else
	{
		schedule->advance();
	}
}

void convoi_t::new_year()
{
	jahresgewinn = 0;
}


uint16 convoi_t::get_overcrowded() const
{
	uint16 overcrowded = 0;
	for(uint8 i = 0; i < vehicle_count; i ++)
	{
		if (vehicle[i]->get_cargo_type()->get_catg_index() != goods_manager_t::INDEX_PAS) continue;

		for (uint8 j = 0; j < vehicle[i]->get_desc()->get_number_of_classes(); j++)
		{
			overcrowded += vehicle[i]->get_overcrowding(j);
		}
	}
	return overcrowded;
}

uint16 convoi_t::get_overcrowded(uint8 fare_class) const
{
	uint16 overcrowded = 0;
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i]->get_cargo_type()->get_catg_index() != goods_manager_t::INDEX_PAS) continue;
		if (!vehicle[i]->get_overcrowded_capacity(fare_class)) continue;

		overcrowded += vehicle[i]->get_overcrowding(fare_class);
	}
	return overcrowded;
}


uint16 convoi_t::get_overcrowded_capacity() const
{
	uint16 standing_capacity = 0;
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i]->get_cargo_type()->get_catg_index() != goods_manager_t::INDEX_PAS) continue;

		for (uint8 j = 0; j < vehicle[i]->get_desc()->get_number_of_classes(); j++)
		{
			standing_capacity += vehicle[i]->get_overcrowded_capacity(j);
		}
	}
	return standing_capacity;
}

uint16 convoi_t::get_overcrowded_capacity(uint8 fare_class) const
{
	uint16 standing_capacity = 0;
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		standing_capacity += vehicle[i]->get_overcrowded_capacity(fare_class);
	}
	return standing_capacity;
}

uint16 convoi_t::get_maximum_comfortable_journey(uint8 g_class) const
{
	uint32 comfort_sum = 0;
	uint32 passenger_seating = 0;
	const uint8 catering_level = get_catering_level(goods_manager_t::INDEX_PAS);

	for (uint8 i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i]->get_cargo_type()->get_catg_index() == goods_manager_t::INDEX_PAS)
		{
			const uint8 effective_class = vehicle[i]->get_effective_fare_class(g_class);
			if (effective_class == 255)
			{
				continue;
			}
			const uint16 capacity = vehicle[i]->get_fare_capacity(effective_class);
			comfort_sum += (uint32)vehicle[i]->get_maximum_comfortable_journey(g_class, catering_level) * capacity;
			passenger_seating += capacity;
		}
	}

	return passenger_seating == 0 ? 0 : (uint16)(comfort_sum / passenger_seating);
}

uint16 convoi_t::get_maximum_tolerable_journey(uint8 g_class) const
{
	uint32 comfort_sum = 0;
	uint32 passenger_seating = 0;
	const uint8 catering_level = get_catering_level(goods_manager_t::INDEX_PAS);

	for (uint8 i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i]->get_cargo_type()->get_catg_index() == goods_manager_t::INDEX_PAS)
		{
			const uint8 effective_class = vehicle[i]->get_effective_fare_class(g_class);
			if (effective_class == 255)
			{
				continue;
			}
			const uint16 capacity = vehicle[i]->get_fare_capacity(effective_class);
			comfort_sum += (uint32)vehicle[i]->get_maximum_tolerable_journey(g_class, catering_level) * capacity;
			passenger_seating += capacity;
		}
	}

	return passenger_seating == 0 ? 0 : (uint16)(comfort_sum / passenger_seating);
}

uint16 convoi_t::get_mean_maximum_comfortable_journey() const
{
	uint32 comfort_sum = 0;
	uint32 passenger_seating = 0;
	const uint8 number_of_classes = goods_manager_t::passengers->get_number_of_classes();

	for (uint8 i = 0; i < number_of_classes; i++)
	{
		uint32 class_capacity = 0;
		for (uint8 j = 0; j < vehicle_count; j++)
		{
			if (vehicle[j]->get_cargo_type()->get_catg_index() == goods_manager_t::INDEX_PAS)
			{
				class_capacity += vehicle[j]->get_fare_capacity(i);
			}
		}
		comfort_sum += (uint32)get_maximum_comfortable_journey(i) * class_capacity;
		passenger_seating += class_capacity;
	}

	return passenger_seating == 0 ? 0 : (uint16)(comfort_sum / passenger_seating);
}

uint16 convoi_t::get_mean_maximum_tolerable_journey() const
{
	uint32 comfort_sum = 0;
	uint32 passenger_seating = 0;
	const uint8 number_of_classes = goods_manager_t::passengers->get_number_of_classes();

	for (uint8 i = 0; i < number_of_classes; i++)
	{
		uint32 class_capacity = 0;
		for (uint8 j = 0; j < vehicle_count; j++)
		{
			if (vehicle[j]->get_cargo_type()->get_catg_index() == goods_manager_t::INDEX_PAS)
			{
				class_capacity += vehicle[j]->get_fare_capacity(i);
			}
		}
		comfort_sum += (uint32)get_maximum_tolerable_journey(i) * class_capacity;
		passenger_seating += class_capacity;
	}

	return passenger_seating == 0 ? 0 : (uint16)(comfort_sum / passenger_seating);
}

void convoi_t::new_month()
{
	// should not happen: leftover convoi without vehicles ...
	if(vehicle_count==0) {
		DBG_DEBUG("convoi_t::new_month()","no vehicles => self destruct!");
		self_destruct();
		return;
	}

	// everything normal: update history
	for (int j = 0; j<MAX_CONVOI_COST; j++)
	{
		for (int k = MAX_MONTHS-1; k>0; k--)
		{
			financial_history[k][j] = financial_history[k-1][j];
		}
		financial_history[0][j] = 0;
	}

	// Deduct monthly fixed maintenance costs.
	// @author: jamespetts
	sint64 monthly_cost = 0;
	for(unsigned j=0;  j<get_vehicle_count();  j++ )
	{
		// Monthly cost is positive, but add it up to a negative number for booking.
		monthly_cost -= get_vehicle(j)->get_desc()->get_fixed_cost(welt);
	}
	jahresgewinn += monthly_cost;
	// This is way too tedious a way to get my waytype...
	waytype_t my_waytype;
	if (get_schedule()) {
		my_waytype = get_schedule()->get_waytype();
	}
	else if (get_vehicle_count()) {
		my_waytype = get_vehicle(0)->get_desc()->get_waytype();
	}
	else {
		my_waytype = ignore_wt;
	}
	get_owner()->book_vehicle_maintenance(monthly_cost, my_waytype);
	monthly_cost = welt->calc_adjusted_monthly_figure(monthly_cost);
	book(monthly_cost, CONVOI_OPERATIONS);
	book(monthly_cost, CONVOI_PROFIT);

	if(financial_history[1][CONVOI_AVERAGE_SPEED] == 0)
	{
		// Last month's average speed is recorded as zero. This means that no
		// average speed data have been recorded in the last month, making
		// revenue calculations inaccurate. Use the second previous month's average speed
		// for the previous month's average speed.
		financial_history[1][CONVOI_AVERAGE_SPEED] = financial_history[2][CONVOI_AVERAGE_SPEED];
	}

	for(uint8 i = 0; i < MAX_CONVOI_COST; i ++)
	{
		rolling_average[i] = 0;
		rolling_average_count[i] = 0;
	}

	// remind every new month again
	if(state == NO_ROUTE || state == NO_ROUTE_TOO_COMPLEX)
	{
		get_owner()->report_vehicle_problem(self, get_pos());
	}
	else if(state == OUT_OF_RANGE)
	{
		get_owner()->report_vehicle_problem(self, schedule->get_current_entry().pos);
	}
	// check for traffic jam
	if(state==WAITING_FOR_CLEARANCE) {
		set_state(WAITING_FOR_CLEARANCE_ONE_MONTH);
		// check, if now free ...
		// might also reset the state!
		sint32 restart_speed = -1;
		if (front()->can_enter_tile(restart_speed, 0)) {
			set_state(DRIVING);
		}
		if(restart_speed>=0) {
			set_akt_speed(restart_speed);
		}
	}
	else if(state==WAITING_FOR_CLEARANCE_ONE_MONTH) {
		// make sure, not another vehicle with same line is loading in front
		bool notify = true;
		// check, if we are not waiting for load
		if(  line.is_bound()  &&  loading_level==0  ) {
			for(  uint i=0;  i < line->count_convoys();  i++  ) {
				convoihandle_t cnv = line->get_convoy(i);
				if(  cnv.is_bound()  &&  cnv->get_state()==LOADING  &&  cnv->get_loading_level() < cnv->get_loading_limit()  ) {
					// convoi on this line is waiting for load => assume we are waiting behind
					notify = false;
					break;
				}
			}
		}
		if(  notify  ) {
			get_owner()->report_vehicle_problem( self, koord3d::invalid );
		}
		set_state(WAITING_FOR_CLEARANCE_TWO_MONTHS);
	}
	// check for traffic jam
	if(state==CAN_START) {
		set_state(CAN_START_ONE_MONTH);
	}
	else if(state==CAN_START_ONE_MONTH  ||  state==CAN_START_TWO_MONTHS  ) {
		get_owner()->report_vehicle_problem( self, koord3d::invalid );
		set_state(CAN_START_TWO_MONTHS);
	}
	// check for endless loading
	if (state == LOADING && get_loading_limit() && financial_history[1][CONVOI_DISTANCE] == 0 && financial_history[2][CONVOI_DISTANCE] == 0 && financial_history[2][CONVOI_AVERAGE_SPEED] != 0) {
		if (financial_history[3][CONVOI_DISTANCE] == 0 && financial_history[3][CONVOI_AVERAGE_SPEED] != 0) {
			set_state(WAITING_FOR_LOADING_FOUR_MONTHS);
			get_owner()->report_vehicle_problem(self, koord3d::invalid);
		}
		else {
			set_state(WAITING_FOR_LOADING_THREE_MONTHS);
		}
	}
	// check for obsolete vehicles in the convoi
	if(!has_obsolete  &&  welt->use_timeline()) {
		has_obsolete = calc_obsolescence(welt->get_timeline_year_month());
	}

	book_salaries();
}

/**
 * Make a convoi enter a depot.
 */
void convoi_t::enter_depot(depot_t *dep, uint16 flags)
{
	// first remove reservation, if train is still on track
	unreserve_route();

	// We must do this here, since this will not be stopping at a stop again for a while and may never run again.
	book_fuel_consumption();

	// Only a storage visit uses the arrival time for the depot replenishment
	// timer. A maintenance, overhaul or replacement visit must not inherit an
	// earlier stop's arrival time and report an early range restoration.
	arrival_time = WAIT_INFINITE;
	if (flags & schedule_entry_t::store)
	{
		arrival_time = welt->get_ticks();
	}

	if(front()->get_waytype() == track_wt || front()->get_waytype()  == tram_wt || front()->get_waytype() == maglev_wt || front()->get_waytype() == monorail_wt)
	{
		rail_vehicle_t* w = (rail_vehicle_t*)front();
		w->set_working_method(drive_by_sight);
	}

	if(reversed)
	{
		// Put the convoy back into "forward" position
		reversable = get_terminal_shunt_mode(vehicle, vehicle_count) == change_direction ? true : false;
		reverse_order(reversable);
	}

	// Clear the departure table...
	clear_departures();

	// Set the speed to zero...
	set_akt_speed(0);

	schedule_t* sch = get_schedule();
	const grund_t *sch_gr = sch ? welt->lookup(sch->get_current_entry().pos) : NULL;
	if (sch_gr && sch_gr->get_depot())
	{
		flags |= sch->get_current_entry().minimum_loading;

		if (sch->get_current_entry().is_flag_set(schedule_entry_t::conditional_skip))
		{
			// A conditionally skipped depot entry is only visited when maintenance is needed.
			flags |= schedule_entry_t::maintain_or_overhaul;
		}
	}

	// A depot entry is a replenishment point. A maintenance or overhaul visit
	// restores range in vehicle_t::maintain() or vehicle_t::overhaul(); a
	// storage visit restores it on departure in convoi_t::start(). A plain
	// scheduled depot visit has neither path, so restore the range here when
	// the next leg needs it.
	if (!(flags & (schedule_entry_t::store | schedule_entry_t::maintain_or_overhaul))
		&& needs_replenishment_here())
	{
		complete_replenishment();
	}

	if (flags & schedule_entry_t::store)
	{
		// Make this the new home depot...
		// (Will be done again in convoi_arrived, but make sure to do it early in case of crashes)
		home_depot = dep->get_pos();
	}

	// remove vehicles from world data structure
	for(unsigned i=0; i<vehicle_count; i++) {
		vehicle_t* v = vehicle[i];

		// remove from old position
		grund_t* gr = welt->lookup(v->get_pos());
		if(gr) {
			// remove from blockstrecke
			v->set_last(true);
			v->leave_tile();
			v->set_flag( obj_t::not_on_map );
		}
	}

	// A convoy can be teleported here by emergency_go_to_depot(), so its
	// vehicles need not stand on the depot tile. Once they are off the map,
	// put them on the depot tile: convoi_t::get_pos() and convoi_t::sync_step()
	// both identify the depot from the leading vehicle's position, and the
	// per-vehicle maintenance queue in depot_t::convoi_arrived() expects it.
	for(unsigned i=0; i<vehicle_count; i++) {
		vehicle[i]->set_pos( dep->get_pos() );
	}
	last_signal_pos = koord3d::invalid;

	dep->convoi_arrived(self, flags);

	// The conditional depot target has been reached. The next halt will
	// evaluate the next conditional depot for its next visit.
	reset_conditional_depot_state();

	close_windows();

	if (!(flags & schedule_entry_t::maintain_or_overhaul))
	{
		// If this is to be maintained or overhauled, the state will be set in
		// convoi_arrived
		if (flags & schedule_entry_t::store)
		{
			set_state(INITIAL);
		}
		else if (sch->get_current_entry().is_flag_set(schedule_entry_t::conditional_depart_before_wait) || sch->get_current_entry().is_flag_set(schedule_entry_t::conditional_depart_after_wait))
		{
			set_state(AWAITING_TRIGGER);
			// The trigger wait's maximum duration runs from the arrival.
			arrival_time = welt->get_ticks();
		}
		else
		{
			set_state(ENTERING_DEPOT);
		}
	}
	steps_driven = -1;
	if (!(flags & schedule_entry_t::maintain_or_overhaul))
	{
		// Maintenance and overhaul visits keep the wait calculated by
		// vehicle_t::maintain() or vehicle_t::overhaul(). Other depot
		// entries start with no wait.
		wait_lock = 0;
	}
}


bool convoi_t::start(depot_t* dep)
{
	if(state == INITIAL || state == ROUTING_1 || state == ROUTE_JUST_FOUND)
	{
		const bool leaving_depot = state == INITIAL;
		if (state == INITIAL)
		{
			const bool simplified_maintenance = welt->get_settings().get_simplified_maintenance();
			if (!simplified_maintenance && get_stored_replenishment_remaining(welt->get_ticks()) > 0)
			{
				// A storage visit replenishes the range of every ranged vehicle
				// once the consist has remained in the depot for the limiting
				// replenishment time. Refuse to start while that is incomplete so
				// that a Convoy never leaves with exhausted range and stops.
				return false;
			}
			if (simplified_maintenance)
			{
				// Simplified maintenance replenishes a consist on depot
				// departure: every halt in service replenishes range, so a
				// depot wait would serve no purpose.
				for (uint8 i = 0; i < vehicle_count; i++)
				{
					if (vehicle[i]->has_limited_range())
					{
						vehicle[i]->reset_replenishment();
					}
				}
			}
			else if (arrival_time != WAIT_INFINITE)
			{
				// The storage visit has lasted at least the limiting
				// replenishment time. Restore every ranged vehicle's range.
				bool needs_replenishment = false;
				for (uint8 i = 0; i < vehicle_count; i++)
				{
					if (vehicle[i]->needs_replenishment())
					{
						needs_replenishment = true;
						break;
					}
				}
				if (needs_replenishment)
				{
					for (uint8 i = 0; i < vehicle_count; i++)
					{
						if (vehicle[i]->has_limited_range())
						{
							vehicle[i]->reset_replenishment();
						}
					}
				}
			}
			arrival_time = WAIT_INFINITE;
		}

		if (leaving_depot && vehicle_count > 0)
		{
			// A depot is a replenishment point and the start of the journey.
			// Every vehicle is topped up for the next leg when the schedule
			// gives one, or filled to capacity when it does not. The schedule
			// walk starts at the current entry, so the depot-to-first-entry leg
			// is added here; it is zero when that entry is the depot itself. A
			// vehicle that already carries more than the leg requirement keeps
			// it.
			uint64 leg_metres = 0;
			const bool leg_known = get_next_leg_metres(leg_metres);
			if (leg_known)
			{
				leg_metres += get_depot_to_entry_metres(dep != NULL ? dep->get_pos() : front()->get_pos(), dep);
			}
			for (uint8 i = 0; i < vehicle_count; i++)
			{
				vehicle[i]->refuel_for_leg(leg_metres, leg_known);
			}
		}

		// set home depot to location of depot convoi is leaving
		if(route.empty())
		{
			home_depot = front()->get_pos();
		}
		else
		{
			home_depot = route.front();
			front()->set_pos( home_depot );
		}

		if ((home_depot == koord3d::invalid) && dep)
		{
			home_depot = dep->get_pos();
		}
		// put the convoi on the depot ground, to get automatic rotation
		// (vorfahren() will remove it anyway again.)
		grund_t *gr = welt->lookup( home_depot );
		assert(gr);
		if (state != ROUTE_JUST_FOUND)
		{
			gr->obj_add(front());
		}

		// Put into the sync list. Remove first when the convoy is already listed:
		// pre-maintenance depot entries were never removed on arrival and add()
		// does not deduplicate, so re-adding without this would leave stale
		// duplicate entries behind. A newly created convoy (for example one split
		// off in a depot) is not in the list yet, and remove() asserts if it is
		// called during a sync step for an object other than the one being
		// deleted, so test membership first. add() is safe during the sync step:
		// sync_list_t::sync_step() reads the growing list count, and a convoy in
		// ROUTING_1 does not move in sync_step().
		if (welt->sync.contains(this))
		{
			welt->sync.remove(this);
		}
		welt->sync.add(this);

		alte_direction = ribi_t::none;
		no_load = false;
		depot_when_empty = false;

		if (state != ROUTE_JUST_FOUND)
		{
			set_state(ROUTING_1);
		}
		else
		{
			set_state(LEAVING_DEPOT);
		}

		// recalc weight and image
		// also for any vehicle entered a depot, set_last is true! => reset it correctly
		sint64 restwert_delta = 0;
		for(unsigned i=0; i<vehicle_count; i++) {
			vehicle[i]->set_leading( false );
			vehicle[i]->set_last( false );
			restwert_delta -= vehicle[i]->calc_sale_value();
			vehicle[i]->set_driven();
			restwert_delta += vehicle[i]->calc_sale_value();
			vehicle[i]->clear_flag( obj_t::not_on_map );
			vehicle[i]->load_cargo( halthandle_t() );
		}
		front()->set_leading( true );
		vehicle[vehicle_count-1]->set_last( true );
		// do not show the vehicle - it will be wrong positioned -vorfahren() will correct this
		front()->set_image(IMG_EMPTY);

		// update finances for used vehicle reduction when first driven
		owner->update_assets( restwert_delta, get_schedule()->get_waytype());

		// calc state for convoi
		calc_loading();

		if(line.is_bound()) {
			// might have changed the vehicles in this car ...
			line->recalc_catg_index();
		}
		else
		{
			// New method - recalculate as necessary

			// Added by : Knightly
			haltestelle_t::refresh_routing(schedule, goods_catg_index, NULL, NULL, owner);
		}
		wait_lock = 0;

		DBG_MESSAGE("convoi_t::start()","Convoi %s wechselt von INITIAL nach ROUTING_1", name_and_id);
		return true;
	}
	else {
		dbg->warning("convoi_t::start()","called with state=%s\n",state_names[state]);
		return false;
	}
}


/* called, when at a destination
 * can be waypoint, depot or a stop
 * called from the first vehicle_t of a convoi */
void convoi_t::ziel_erreicht()
{
	const vehicle_t* v = front();
	alte_direction = v->get_direction();

	// Set any conditional triggers
	if(schedule->get_current_entry().is_flag_set(schedule_entry_t::send_trigger))
	{
		if(schedule->get_current_entry().is_flag_set(schedule_entry_t::cond_trigger_is_line_or_cnv))
		{
			// Convoy if this is set, else line. This polarity matches the
			// couple/uncouple target flags (set = convoy) and the schedule GUI,
			// which stores a line id without setting the flag.
			convoihandle_t cnv_to_trigger;
			cnv_to_trigger.set_id(schedule->get_current_entry().target_id_condition_trigger);
			if (cnv_to_trigger.is_bound())
			{
				cnv_to_trigger->set_triggered_conditions(schedule->get_current_entry().condition_bitfield_broadcaster);
			}
			else
			{
				//TODO: Consider whether to display an error message here.
			}
		}
		else
		{
			// Line
			linehandle_t line_to_trigger;
			line_to_trigger.set_id(schedule->get_current_entry().target_id_condition_trigger);
			if(line_to_trigger.is_bound())
			{
				line_to_trigger->propagate_triggers(schedule->get_current_entry().condition_bitfield_broadcaster, schedule->get_current_entry().is_flag_set(schedule_entry_t::trigger_one_only));
			}
		}
	}

	// check, what is at destination!
	const grund_t *gr = welt->lookup(v->get_pos());
	depot_t *dp = gr->get_depot();

	// double-check for right depot type based on first vehicle
	if(dp && dp->is_suitable_for(v) ) {
		// ok, we are entering a depot
		// No arrival message: a scheduled depot visit is routine. The depot
		// work that a visit leads to reports itself when it changes the
		// economics of the Consist; see depot_t::convoi_arrived() and
		// depot_t::hold_convoy().
		enter_depot(dp, schedule->get_current_entry().minimum_loading);
	}
	else {
		// no suitable depot reached, check for stop!
		halthandle_t halt = haltestelle_t::get_halt(schedule->get_current_entry().pos,owner);
		if(  halt.is_bound() &&  gr->get_weg_ribi(v->get_waytype())!=0  ) {
			// seems to be a stop, so book the money for the trip
			set_akt_speed(0);
			halt->book(1, HALT_CONVOIS_ARRIVED);
			if (schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_depart_before_wait) || schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_depart_after_wait))
			{
				set_state(AWAITING_TRIGGER);
				// The trigger wait's maximum duration runs from the arrival.
				arrival_time = welt->get_ticks();
			}
			else
			{
				set_state(LOADING);
			}
			go_on_ticks = WAIT_INFINITE;	// we will eventually wait from now on
			if(front()->get_waytype() == air_wt)
			{
				air_vehicle_t* aircraft = (air_vehicle_t*)front();
				if(aircraft->get_flyingheight() > 0)
				{
					// VTOL aircraft landing - set to landed state.
					aircraft->force_land();
				}
			}
		}
		else if(schedule->get_current_entry().pos == get_pos()) {
			// Neither depot nor station: waypoint
			advance_schedule();
			set_state(ROUTING_1);
			if(replace && depot_when_empty &&  has_no_cargo()) {
				depot_when_empty=false;
				no_load=false;
				go_to_depot(false);
			}
		}
		else
		{
			set_state(ROUTING_1);
		}
	}
	if (state != MAINTENANCE && state != OVERHAUL)
	{
		// Preserve the dwell calculated by vehicle_t::maintain() or
		// vehicle_t::overhaul() when this arrival is a maintenance visit.
		wait_lock = 0;
	}
}


/**
 * Wait until vehicle 0 returns go-ahead
 */
void convoi_t::warten_bis_weg_frei(sint32 restart_speed)
{
	if(!is_waiting()) {
		if(state != EMERGENCY_STOP || wait_lock == 0)
		{
			if(state != ROUTING_1)
			{
				set_state(WAITING_FOR_CLEARANCE);
			}
			wait_lock = 0;
		}
	}
	if(restart_speed>=0) {
		// langsam anfahren
		// "slow start" (Google)
		set_akt_speed(restart_speed);
	}
}

vehicle_t* convoi_t::move_vehicle(uint8 old_pos, uint8 new_pos, bool swap)
{
	new_pos = min(new_pos, vehicle_count);

	vehicle_t* new_pos_vehicle = new_pos < vehicle_count ? vehicle[new_pos] : nullptr;
	vehicle[new_pos] = vehicle[old_pos];
	vehicle[old_pos] = new_pos_vehicle;

	if (!swap)
	{
		remove_vehicle_at(old_pos);
	}

	recalc_metrics();
	return new_pos_vehicle;
}

vehicle_t* convoi_t::substitute_vehicle(vehicle_t* new_vehicle, uint8 index)
{
	vehicle_t* old_vehicle = vehicle[index];
	vehicle[index] = new_vehicle;

	grund_t* const gr = welt->lookup(old_vehicle->get_pos());

	old_vehicle->leave_tile();

	new_vehicle->set_convoi(this);
	new_vehicle->reposition_vehicle(gr);

	if (old_vehicle->get_total_cargo() > 0)
	{
		capture_through_departures(old_vehicle);
	}
	old_vehicle->set_convoi(nullptr);


	if (index == 0)
	{
		update_default_name(old_vehicle);
	}

	recalc_metrics();

	// We handle the repositioning of the old vehicle elsewhere.
	return old_vehicle;
}


bool convoi_t::add_vehicle(vehicle_t *v, uint8 pos)
{
	// Close the salary period at the old staffing before the vehicle set changes.
	book_salaries();
	pos = min(pos, vehicle_count);

	vehicle_t* const previous_leading_vehicle = front();

	if(vehicle_count == max_vehicle)
	{
		vehicle.resize(max_rail_vehicle);
	}

	// Now append/insert
	if (vehicle_count < vehicle.get_count())
	{
		v->set_convoi(this);

		if(pos == vehicle_count) // Append
		{
			vehicle[vehicle_count] = v;
		}
		else // Insert
		{
			for (unsigned i = vehicle_count; i > pos; i--)
			{
				vehicle[i] = vehicle[i - 1];
			}
			vehicle[pos] = v;
		}
		vehicle_count ++;
	}
	else
	{
		return false;
	}

	if (pos == 0 && previous_leading_vehicle)
	{
		update_default_name(previous_leading_vehicle);
	}

	recalc_metrics();

	return true;
}

void convoi_t::upgrade_vehicle(uint16 i, vehicle_t* v)
{
	if (i >= vehicle.get_count())
	{
		dbg->error("convoi_t::upgrade_vehicle()", "Attempting to append beyond end of convoy");
		return;
	}

	// now append
	v->set_convoi(this);
	vehicle_t* old_vehicle = vehicle[i];
	vehicle[i] = v;

	// Amend the name if the name is the default name and it is the first vehicle
	// being replaced.
	if(i == 0)
	{
		update_default_name(old_vehicle);
	}

	recalc_metrics();

	delete old_vehicle;
}

void convoi_t::update_default_name(vehicle_t* previous_lead_vehicle)
{
	char buf[256];
	name_offset = sprintf(buf, "(%i) ", self.get_id());
	tstrncpy(buf + name_offset, translator::translate(previous_lead_vehicle->get_desc()->get_name()), 116);
	if (!strcmp(get_name(), buf) && front())
	{
		set_name(front()->get_desc()->get_name());
	}
}

uint8 convoi_t::get_vehicle_index(vehicle_t* v) const
{
	for (uint32 i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i] == v)
		{
			return i;
		}
	}
	return 255;
}

void convoi_t::remove_vehicle(vehicle_t* v)
{
	// Close the salary period at the old staffing before the vehicle set changes.
	book_salaries();
	remove_vehicle_at(get_vehicle_index(v));
}

vehicle_t *convoi_t::remove_vehicle_at(uint16 i)
{
	// Close the salary period at the old staffing before the vehicle set changes.
	book_salaries();
	const bool update_name = i == vehicle_count - 1;
	vehicle_t* previous_leading_vehicle = front();

	vehicle_t *v = NULL;
	if(i < vehicle_count)
	{
		v = vehicle[i];
		if(v != NULL)
		{
			for(unsigned j=i; j<vehicle_count-1u; j++)
			{
				vehicle[j] = vehicle[j + 1];
			}

			if (v->get_total_cargo() > 0)
			{
				capture_through_departures(v);
			}
			v->set_convoi(NULL);

			--vehicle_count;
			vehicle[vehicle_count] = NULL;
		}

	}

	if (update_name)
	{
		update_default_name(previous_leading_vehicle);
	}

	recalc_metrics();

	return v;
}

void convoi_t::recalc_metrics()
{
	// The consist (and therefore its route constraints and traction types)
	// may have changed. A lineless convoy owns its route cache, so clear it;
	// a line-bound convoy shares the line's cache, which a route calculation
	// refreshes when the route differs.
	if (!line.is_bound())
	{
		own_route_distance_cache.clear();
	}
	// Added by		: Knightly
	// Purpose		: To recalculate the list of supported goods category
	recalc_catg_index();
	calc_classes_carried();

	calc_loading();
	invalidate_vehicle_summary();
	freight_info_resort = true;

	// der convoi hat jetzt ein neues ende
	if (vehicle_count > 0)
	{
		set_erstes_letztes();
	}

	// check for obsolete
	if (has_obsolete)
	{
		has_obsolete = calc_obsolescence(welt->get_timeline_year_month());
	}

	recalc_catg_index();
	calc_classes_carried();

	// Recompute the available traction types and select a mode for the current way.
	bool any_powered = false;
	traction_types = 0;
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		const vehicle_desc_t *const desc = vehicle[i]->get_desc();
		if (desc->get_power() > 0)
		{
			any_powered = true;
			traction_types |= desc->get_traction_type();
		}
	}
	if (any_powered)
	{
		const weg_t *const way = front() != NULL ? front()->get_weg() : NULL;
		select_traction_mode_for_way(way);
	}
	else
	{
		traction_mode = vehicle_desc_t::MAX_TRACTION_TYPE;
		is_electric = false;
	}
	calc_min_range();
	highest_axle_load = calc_highest_axle_load();
	longest_min_loading_time = calc_longest_min_loading_time();
	longest_max_loading_time = calc_longest_max_loading_time();
	if (!vehicle.empty() && vehicle[0])
	{
		calc_direction_steps();
	}
}

bool convoi_t::select_traction_mode_for_way(const weg_t *way)
{
	static const vehicle_desc_t::engine_t mode_priority[] = {
		vehicle_desc_t::electric,
		vehicle_desc_t::battery,
		vehicle_desc_t::fuel_cell,
		vehicle_desc_t::hydrogene,
		vehicle_desc_t::diesel,
		vehicle_desc_t::petrol,
		vehicle_desc_t::bio,
		vehicle_desc_t::turbine,
		vehicle_desc_t::steam,
		vehicle_desc_t::sail
	};

	if (traction_types == 0)
	{
		for (uint8 i = 0; i < vehicle_count; i++)
		{
			if (vehicle[i]->get_desc()->get_power() > 0)
			{
				traction_types |= vehicle[i]->get_desc()->get_traction_type();
			}
		}
	}
	if (traction_types == 0)
	{
		// An unpowered consist (or an unpowered leading vehicle) has no traction
		// mode to select; leave the existing movement checks to handle it.
		traction_mode = vehicle_desc_t::MAX_TRACTION_TYPE;
		is_electric = false;
		return true;
	}

	const bool in_depot = way == NULL || state == INITIAL || is_inside_depot_state(state);
	// Prefer a mode that still has remaining range. If every supported mode
	// has exhausted its range, fall back to a supported mode anyway: range
	// exhaustion affects replenishment decisions at stops, not movement
	// between stops.
	for (uint8 pass = 0; pass < 2; pass++)
	{
		for (uint8 p = 0; p < lengthof(mode_priority); p++)
		{
			const vehicle_desc_t::engine_t candidate = mode_priority[p];
			if ((traction_types & (1 << candidate)) == 0)
			{
				continue;
			}
			if (candidate == vehicle_desc_t::electric && !in_depot && !way->is_electrified())
			{
				continue;
			}

			bool supported = false;
			bool has_range = in_depot;
			bool constraints_ok = true;
			for (uint8 i = 0; i < vehicle_count; i++)
			{
				const vehicle_desc_t *const desc = vehicle[i]->get_desc();
				if (desc->get_power() == 0)
				{
					continue;
				}
				const uint8 mode = desc->get_mode_index(candidate);
				if (mode == 0xFF)
				{
					continue;
				}
				supported = true;
				if (!in_depot
					&& !missing_way_constraints_t(desc->get_way_constraints(mode), way->get_way_constraints()).check_next_tile())
				{
					constraints_ok = false;
					break;
				}
				if (pass == 0)
				{
					const uint16 range = desc->get_range(mode);
					if (range == 0 || vehicle[i]->get_km_since_last_replenish(mode) < range)
					{
						has_range = true;
					}
				}
			}

			if (supported && constraints_ok && (pass == 1 || has_range))
			{
				if (traction_mode != candidate)
				{
					// Charge the energy accumulated in the old mode at its own unit cost.
					book_fuel_consumption();
					traction_mode = candidate;
					invalidate_vehicle_summary();
				}
				is_electric = candidate == vehicle_desc_t::electric;
				return true;
			}
		}
	}

	traction_mode = vehicle_desc_t::MAX_TRACTION_TYPE;
	is_electric = false;
	return false;
}

// recalc what good this convoy is moving
void convoi_t::recalc_catg_index()
{
	goods_catg_index.clear();

	for(  uint8 i = 0;  i < get_vehicle_count();  i++  ) {
		// Only consider vehicles that really transport something
		// this helps against routing errors through passenger
		// trains pulling only freight wagons
		if(get_vehicle(i)->get_cargo_max() == 0 && (get_vehicle(i)->get_cargo_type() != goods_manager_t::passengers || get_vehicle(i)->get_desc()->get_overcrowded_capacity() == 0))
		{
			continue;
		}
		const goods_desc_t *ware=get_vehicle(i)->get_cargo_type();
		if(ware!=goods_manager_t::none  ) {
			goods_catg_index.append_unique( ware->get_catg_index() );
		}
	}
	/* since during composition of convois all kinds of composition could happen,
	 * we do not enforce schedule recalculation here; it will be done anyway all times when leaving the INTI state ...
	 */
}


//"set only last" (Google)
void convoi_t::set_erstes_letztes()
{
	// vehicle_count muss korrekt init sein
	// "anz vehicle must be correctly INIT" (Babelfish)
	if(vehicle_count>0) {
		front()->set_leading(true);
		for(unsigned i=1; i<vehicle_count; i++) {
			vehicle[i]->set_leading(false);
			vehicle[i - 1]->set_last(false);
		}
		back()->set_last(true);
	}
	else {
		dbg->warning("convoi_t::set_erstes_letzes()", "called with vehicle_count==0!");
	}
}


// remove wrong freight when schedule changes etc.
void convoi_t::check_freight()
{
	for(unsigned i=0; i<vehicle_count; i++) {
		vehicle[i]->remove_stale_cargo();
	}
	calc_loading();
	freight_info_resort = true;
}


bool convoi_t::set_schedule(schedule_t * sch)
{
	if(  state==SELF_DESTRUCT  ) {
		return false;
	}
	own_route_distance_cache.clear();
	route_cache_pending = false;

	// Replacing the schedule decisively abandons any coupling approach that
	// was based on the old entry, for either side of the pair.
	clear_recombination_approach();

	DBG_DEBUG("convoi_t::set_schedule()", "new=%p, old=%p", sch, schedule);
	assert(sch != NULL);

	if(!line.is_bound() && state != INITIAL)
	{
		// New method - recalculate as necessary

		// Added by : Knightly
		if ( schedule == sch && old_schedule )	// Case : Schedule window of operating convoy
		{
			if ( !old_schedule->matches(welt, schedule) )
			{
				haltestelle_t::refresh_routing(old_schedule, goods_catg_index, NULL, NULL, owner);
				haltestelle_t::refresh_routing(schedule, goods_catg_index, NULL, NULL, owner);
			}
		}
		else
		{
			if (schedule != sch)
			{
				haltestelle_t::refresh_routing(schedule, goods_catg_index, NULL, NULL, owner);
			}
			haltestelle_t::refresh_routing(sch, goods_catg_index, NULL, NULL, owner);
		}
	}

	if (schedule == sch && old_schedule) {
		schedule = old_schedule;
	}

	// happens to be identical?
	if(schedule!=sch) {
		// now check, we we have been bond to a line we are about to lose:
		bool changed = false;
		if(  line.is_bound()  ) {
			if(  !sch->matches(welt, schedule)) {
				changed = true;
			}
			if(  !sch->matches( welt, line->get_schedule() )  ) {
				// change from line to individual schedule
				// -> unset line now and register stops from new schedule later
				changed = true;
				unset_line();
			}
		}
		else {
			if(  !sch->matches( welt, schedule )  ) {
				// merely change schedule and do not involve line
				// -> unregister stops from old schedule now and register stops from new schedule later
				changed = true;
				unregister_stops();
			}
		}
		// destroy a possibly open schedule window
		//"is completed" (Google)
		if(  schedule  &&  !schedule->is_editing_finished()  ) {
			destroy_win((ptrdiff_t)schedule);
			delete schedule;
		}
		schedule = sch;
		if(  changed  )
		{
			// if line is unset or schedule is changed
			// -> register stops from new schedule
			if(!line.is_bound())
			{
				register_stops();
			}

			// Also, clear the departures table, which may now be out of date.
			clear_departures();
		}
	}

	// remove wrong freight
	check_freight();

	// ok, now we have a schedule
	if(state != INITIAL)
	{
		set_state(EDIT_SCHEDULE);
	}
	// to avoid jumping trains
	alte_direction = front()->get_direction();
	wait_lock = 0;
	reset_conditional_depot_state();
	return true;
}


schedule_t *convoi_t::create_schedule()
{
	if(schedule == NULL) {
		const vehicle_t* v = front();

		if (v != NULL) {
			schedule = v->generate_new_schedule();
			if (!welt->get_settings().get_simplified_maintenance())
			{
				const grund_t* gr = welt->lookup(get_pos());
				const depot_t* this_depot = gr->get_depot();
				if (this_depot)
				{
					schedule->append(gr, 0, 0, 0, schedule_entry_t::conditional_skip);
					schedule->set_reverse(1, 0);
				}
			}
			schedule->finish_editing();
		}
	}

	return schedule;
}


/* checks, if we go in the same direction;
 * true: convoy prepared
 * false: must recalculate position
 * on all error we better use the normal starting procedure ...
 */
bool convoi_t::can_go_alte_direction()
{
	// invalid route? nothing to test, must start new
	if(route.empty()) {
		return false;
	}

	// going backwards? then recalculate all
	ribi_t::ribi neue_direction_rwr = ribi_t::backward(front()->calc_direction(route.front(), route.at(min(2, route.get_count() - 1))));
//	DBG_MESSAGE("convoi_t::go_alte_direction()","neu=%i,rwr_neu=%i,alt=%i",neue_direction_rwr,ribi_t::backward(neue_direction_rwr),alte_direction);
	if(neue_direction_rwr&alte_direction) {
		set_akt_speed(8);
		return false;
	}

	// now get the actual length and the tile length
	uint16 convoi_length = 15;
	uint16 tile_length = 24;
	unsigned i; // for visual C++
	const vehicle_t* pred = NULL;
	for(i=0; i<vehicle_count; i++) {
		const vehicle_t* v = vehicle[i];
		grund_t *gr = welt->lookup(v->get_pos());

		// not last vehicle?
		// the length of last vehicle does not matter when it comes to positioning of vehicles
		if ( i+1 < vehicle_count) {
			convoi_length += v->get_desc()->get_length();
		}

		if(gr==NULL  ||  (pred!=NULL  &&  (abs(v->get_pos().x-pred->get_pos().x)>=2  ||  abs(v->get_pos().y-pred->get_pos().y)>=2))  ) {
			// ending here is an error!
			// this is an already broken train => restart
			dbg->warning("convoi_t::go_alte_direction()","broken convoy (id %i) found => fixing!",self.get_id());
			set_akt_speed(8);
			return false;
		}

		// now check, if ribi is straight and train is not
		ribi_t::ribi weg_ribi = gr->get_weg_ribi_unmasked(v->get_waytype());
		if(ribi_t::is_straight(weg_ribi)  &&  (weg_ribi|v->get_direction())!=weg_ribi) {
			dbg->warning("convoi_t::go_alte_direction()","convoy with wrong vehicle directions (id %i) found => fixing!",self.get_id());
			set_akt_speed(8);
			return false;
		}

		if(  pred  &&  pred->get_pos()!=v->get_pos()  ) {
			tile_length += (ribi_t::is_straight(welt->lookup(pred->get_pos())->get_weg_ribi_unmasked(pred->get_waytype())) ? 16 : 8192/vehicle_t::get_diagonal_multiplier())*koord_distance(pred->get_pos(),v->get_pos());
		}

		pred = v;
	}
	// check if convoi is way too short (even for diagonal tracks)
	tile_length += (ribi_t::is_straight(welt->lookup(vehicle[vehicle_count-1]->get_pos())->get_weg_ribi_unmasked(vehicle[vehicle_count-1]->get_waytype())) ? 16 : 8192/vehicle_t::get_diagonal_multiplier());
	if(  convoi_length>tile_length  ) {
		dbg->warning("convoi_t::go_alte_direction()","convoy too short (id %i) => fixing!",self.get_id());
		set_akt_speed(8);
		return false;
	}

	uint16 length = min((convoi_length/16u)+4u,route.get_count()); // maximum length in tiles to check

	// we just check, whether we go back (i.e. route tiles other than zero have convoi vehicles on them)
	for( int index=1;  index<length;  index++ ) {
		grund_t *gr=welt->lookup(route.at(index));
		if (!gr) {
			return false; // recalculate route
		}

		// now check, if we are already here ...
		for(unsigned i=0; i<vehicle_count; i++) {
			if (gr->obj_ist_da(vehicle[i])) {
				// we are turning around => start slowly and rebuilt train
				set_akt_speed(8);
				return false;
			}
		}
	}

//DBG_MESSAGE("convoi_t::go_alte_direction()","alte=%d, neu_rwr=%d",alte_direction,neue_direction_rwr);

// we continue our journey; however later cars need also a correct route entry
// eventually we need to add their positions to the convois route
	koord3d pos = front()->get_pos();
	assert(pos == route.front());
	if (welt->lookup(pos)->get_depot()) {
		return false;
	}
	else {
		for (i = 0; i<vehicle_count; i++) {
			vehicle_t* v = get_vehicle(i);
			// eventually add current position to the route
			if (route.front() != v->get_pos() && route.at(1) != v->get_pos()) {
				route.insert(v->get_pos());
			}
		}
	}

	// since we need the route for every vehicle of this convoi,
	// we must set the current route index (instead assuming 1)
	length = min((convoi_length/8u),route.get_count()-1); // maximum length in tiles to check
	bool ok=false;
	for(i=0; i<vehicle_count; i++) {
		vehicle_t* v = get_vehicle(i);

		// this is such awkward, since it takes into account different vehicle length
		const koord3d vehicle_start_pos = v->get_pos();
		for (int idx = 0; idx <= length; idx++) {
			if (route.at(idx) == vehicle_start_pos) {
				// set route index, no recalculations necessary
				v->initialise_journey(idx, false);
				ok = true;

				// check direction
				ribi_t::ribi dir = v->get_direction();
				ribi_t::ribi new_dir = v->calc_direction(get_route()->at(max(idx - 1, 0)), v->get_pos_next());
				// we need to move to this place ...
				if (!(dir&new_dir) && (i != 0 || vehicle_count == 1 || ribi_t::is_bend(new_dir))) {
					// 90 deg bend!
					return false;
				}

				break;
			}
		}
		// too short?!? (rather broken then!)
		if (!ok) {
			return false;
		}
	}

	return true;
}


// put the convoi on its way
void convoi_t::vorfahren()
{
	// init speed settings
	sp_soll = 0;
	if(  get_tiles_overtaking()<=0  ) {
		set_tiles_overtaking(0);
	}
	uint32 reverse_delay = 0;

	must_recalc_data();

	koord3d k0 = route.front();
	grund_t *gr = welt->lookup(k0);
	bool at_dest = false;
	if(gr  &&  gr->get_depot()) {
		// start in depot
		for(unsigned i=0; i<vehicle_count; i++) {
			vehicle_t* v = vehicle[i];

			grund_t* gr = welt->lookup(v->get_pos());
			if(gr) {
				gr->obj_remove(v);
				if(gr->ist_uebergang()) {
					crossing_t *cr = gr->find<crossing_t>(2);
					cr->release_crossing(v);
				}
				// eventually unreserve this
				if(  schiene_t* const sch0 = obj_cast<schiene_t>(gr->get_weg(vehicle[i]->get_waytype()))  ) {
					sch0->unreserve(v);
				}
			}
			v->initialise_journey(0, true);
			// set at new position
			gr = welt->lookup(v->get_pos());
			assert(gr);
			v->enter_tile(gr);
		}

		// just advances the first vehicle
		vehicle_t* v0 = front();
		v0->set_leading(false); // switches off signal checks ...
		v0->set_allow_smoke(false);
		steps_driven = 0;
		// drive half a tile:
		for(int i=0; i<vehicle_count; i++) {
			vehicle[i]->do_drive( (VEHICLE_STEPS_PER_TILE/2)<<YARDS_PER_VEHICLE_STEP_SHIFT );
		}
		v0->set_allow_smoke(true);
		v0->set_leading(true); // switches on signal checks to reserve the next route

		// until all other are on the track
		set_state(CAN_START);
	}
	else
	{
		const bool must_change_direction = !can_go_alte_direction();
		bool re_reserve = false;
		// still leaving depot (steps_driven!=0) or going in other direction or misalignment?
		if(steps_driven > 0 || must_change_direction)
		{
			//Convoy needs to reverse
			//@author: jamespetts
			if(must_change_direction)
			{
				halthandle_t check_halt = haltestelle_t::get_halt(get_pos(), get_owner());
				switch(front()->get_waytype())
				{
					case air_wt:
					case water_wt:
						if (check_halt.is_bound())
						{
							// Boats and aircraft do not need to change direction
							book_departure_time(welt->get_ticks());
							book_waiting_times();
						}
						break;

					default:


						reversable = get_terminal_shunt_mode(vehicle, vehicle_count) == change_direction ? true : false;

						reverse_delay = calc_reverse_delay();

						set_state(REVERSING);
						if(front()->last_stop_pos == front()->get_pos())
						{
							// The convoy does not depart until it has reversed.
							book_departure_time(welt->get_ticks() + reverse_delay);
						}

						if (front()->get_waytype() == track_wt || front()->get_waytype() == tram_wt || front()->get_waytype() == narrowgauge_wt || front()->get_waytype() == maglev_wt || front()->get_waytype() == monorail_wt)
						{
							const rail_vehicle_t* rv = (rail_vehicle_t*)front();
							if (rv->get_working_method() == drive_by_sight || rv->get_working_method() == time_interval || rv->get_working_method() == time_interval_with_telegraph)
							{
								reserve_own_tiles(true); // Unreserve now in case reversing alters the tiles occupied by this convoy.
							}
						}

						reverse_order(reversable);

						if (front()->get_waytype() == track_wt || front()->get_waytype() == tram_wt || front()->get_waytype() == narrowgauge_wt || front()->get_waytype() == maglev_wt || front()->get_waytype() == monorail_wt)
						{
							const rail_vehicle_t* rv = (rail_vehicle_t*)front();
							if (rv->get_working_method() == drive_by_sight || rv->get_working_method() == time_interval || rv->get_working_method() == time_interval_with_telegraph)
							{
								// We have to do this later if we are reversing as the train may occupy different tiles.
								re_reserve = true;
							}
						}
				}
			}

			// start route from the beginning at index 0, place everything on start
			uint32 train_length = move_to(0);

			// move one train length to the start position ...
			// in north/west direction, we leave the vehicle away to start as much back as possible
			ribi_t::ribi neue_direction = front()->get_direction_of_travel();
			if(neue_direction==ribi_t::south  ||  neue_direction==ribi_t::east)
			{
				// drive the convoi to the same position, but do not hop into next tile!
				if(  train_length%16==0  ) {
					// any space we need => just add
					train_length += vehicle[vehicle_count-1]->get_desc()->get_length();
				}
				else {
					// limit train to front of tile
					train_length += min( (train_length%CARUNITS_PER_TILE)-1, vehicle[vehicle_count-1]->get_desc()->get_length() );
				}
			}
			else
			{
				train_length += 1;
			}
			train_length = max(1,train_length);

			// now advance all convoi until it is completely on the track
			front()->set_leading(false); // switches off signal checks ...

			/*if(reversed && (reversable || front()->is_reversed()))
			{
				//train_length -= front()->get_desc()->get_length();
				train_length = 0;
				for(sint8 i = vehicle_count - 1; i >= 0; i--)
				{
					vehicle_t* v = vehicle[i];
					v->get_smoke(false);
					vehicle[i]->do_drive( ((OBJECT_OFFSET_STEPS)*train_length)<<12 ); //"fahre" = "go" (Google)
					train_length += (v->get_desc()->get_length());	// this give the length in 1/OBJECT_OFFSET_STEPS of a full tile => all cars closely coupled!
					v->get_smoke(true);
				}
				train_length -= back()->get_desc()->get_length();
			}

			else
			{*/
				//if(!reversable && front()->get_desc()->is_bidirectional())
				//{
				//	//This can sometimes relieve excess setting back on reversing.
				//	//Unfortunately, it seems to produce bizarre results on occasion.
				//	train_length -= (front()->get_desc()->get_length()) / 2;
				//	train_length = train_length > 0 ? train_length : 0;
				//}
				for(sint8 i = 0; i < vehicle_count; i++)
				{
					vehicle_t* v = vehicle[i];
					v->set_allow_smoke(false);
					vehicle[i]->do_drive( (VEHICLE_STEPS_PER_CARUNIT*train_length)<<YARDS_PER_VEHICLE_STEP_SHIFT );
					train_length -= v->get_desc()->get_length();
					// this gives the length in carunits, 1/CARUNITS_PER_TILE of a full tile => all cars closely coupled!
					v->set_allow_smoke(true);
				//}

			}
			front()->set_leading(true);
		}

		if (re_reserve)
		{
			reserve_own_tiles(false); // Re-reserve
		}

		else if(front()->last_stop_pos == front()->get_pos())
		{
			book_departure_time(welt->get_ticks());
			book_waiting_times();
		}

		int counter = 1;
		schedule_t* sch = schedule;

		if(line.is_bound())
		{
			 counter = 2;
		}
		bool need_to_update_line = false;
		while(counter > 0 && sch->get_count() > 0)
		{
			uint8 stop = sch->get_current_stop();
			bool rev = !reverse_schedule;
			sch->increment_index(&stop, &rev);
			if(stop < sch->get_count())
			{
				// It might be possible for "stop" to be > the number of
				// items in the schedule if the schedule has changed recently.
				if(haltestelle_t::get_halt(sch->entries[stop].pos, owner) != (haltestelle_t::get_halt(get_pos(), owner)))
				{
					// It is possible that the last entry was a skipped waypoint.
					sch->increment_index(&stop, &rev);
				}

				if((haltestelle_t::get_halt(sch->entries[stop].pos, owner).is_bound() && ((sch->entries[stop].reverse == 1) != (state == REVERSING))) && (state != ROUTE_JUST_FOUND || front()->get_waytype() != road_wt) && !last_stop_was_depot)
				{
					need_to_update_line = true;
					const sint8 reverse_state = state == REVERSING ? 1 : 0;
					schedule->set_reverse(reverse_state, stop);
					const linehandle_t line = get_line();
					if (line.is_bound() && line->get_schedule()->get_count() > stop)
					{
						line->get_schedule()->set_reverse(reverse_state, stop);
					}
				}

				break;
			}

			sch->increment_index(&stop, &rev);
			counter --;
			if(counter > 0)
			{
				sch = line->get_schedule();
			}
		}

		if(need_to_update_line)
		{
			const linehandle_t line = get_line();
			if(line.is_bound())
			{
				// Set the bool flag to true, as a change in reversing status, which is all that this is ever called for here,
				// can never necessitate renewing all the stops on a line. This will avoid unnecessary path explorer refreshes,
				// especially as there are some circumstances where this is constantly altered for road lines.
				simlinemgmt_t::update_line(line, true);
			}
		}

		if(!at_dest)
		{
			if(state != REVERSING)
			{
				// A convoy starts without reversing
				set_state(CAN_START);
			}
			// to advance more smoothly
			sint32 restart_speed = -1;
			if(state != REVERSING)
			{
				if(front()->can_enter_tile(restart_speed, 0))
				{
					// can reserve new block => drive on
					if (haltestelle_t::get_halt(k0, owner).is_bound() && front()->get_waytype() != air_wt) // Aircraft play sounds on taking off instead of taxiing
					{
						front()->play_sound();
					}
					set_state(DRIVING);
				}
			}
			else
			{
				// If a rail type vehicle is reversing in a station, reserve the entire platform.
				const waytype_t wt = front()->get_waytype();
				const bool rail_type = front()->get_waytype() == track_wt || front()->get_waytype() == tram_wt || front()->get_waytype() == narrowgauge_wt || front()->get_waytype() == maglev_wt || front()->get_waytype() == monorail_wt;
				if(rail_type)
				{
					grund_t* vgr = gr;
					schiene_t *w = gr ? (schiene_t *)vgr->get_weg(wt) : NULL;
					if(w)
					{
						// First, reserve under the entire train (which might be outside the station in part)
						for(unsigned i = 0; i < vehicle_count; i++)
						{
							vehicle_t const& v = *vehicle[i];
							vgr = welt->lookup(v.get_pos());
							if(!vgr)
							{
								continue;
							}
							w = (schiene_t *)vgr->get_weg(wt);
							if(!w)
							{
								continue;
							}
							w->reserve(self, vehicle[i]->get_direction());
						}

						// Next, reserve the rest (if any) of the platform.
						grund_t* to = gr;
						if(to)
						{
							ribi_t::ribi direction_of_travel = front()->get_direction();
							koord3d last_pos = gr->get_pos();
							while(haltestelle_t::get_halt(to->get_pos(), owner).is_bound())
							{
								w = (schiene_t *)to->get_weg(wt);
								if(!w || !ribi_t::is_single(direction_of_travel))
								{
									// If direction_of_travel is not a proper single direction,
									// odd tile reservations causing blockages can occur.
									break;
								}
								if(last_pos != to->get_pos())
								{
									w->reserve(self, direction_of_travel);
									last_pos = to->get_pos();
								}
								to->get_neighbour(to, wt, direction_of_travel);
								direction_of_travel = vehicle_t::calc_direction(last_pos, to->get_pos());
								if(last_pos == to->get_pos())
								{
									// Prevent infinite loops.
									break;
								}
							}
						}
					}
				}
			}
		}
		else {
			ziel_erreicht();
		}
	}

	// override reversed schedule status for the first and last stops of a mirrored schedule
	if(schedule->is_mirrored()) {
		if(schedule->get_current_stop() == 0) {
			set_reverse_schedule(true);
		} else if(schedule->get_current_stop() == schedule->get_count()-1) {
			set_reverse_schedule(false);
		}
	}

	// finally reserve route (if needed)
	if(  front()->get_waytype()!=air_wt  &&  !at_dest  ) {
		// do not pre-reserve for aircraft
		for(unsigned i=0; i<vehicle_count; i++) {
			// eventually reserve this
			vehicle_t const& v = *vehicle[i];
			const grund_t* gr = welt->lookup(v.get_pos());
			if(gr)
			{
				if (schiene_t* const sch0 = obj_cast<schiene_t>(gr->get_weg(v.get_waytype()))) {
					sch0->reserve(self, front()->get_direction());
				}
			}
			else {
				break;
			}
		}
	}

	wait_lock = reverse_delay;
	arrival_time = WAIT_INFINITE; // Make sure that the convoy does not use an outdated arrival time.
	//INT_CHECK("simconvoi 711");
}

void convoi_t::reverse_order(bool rev)
{
	working_method_t wm = drive_by_sight;
	if(front()->get_waytype() == track_wt || front()->get_waytype() == tram_wt || front()->get_waytype() == maglev_wt || front()->get_waytype() == monorail_wt)
	{
		rail_vehicle_t* w = (rail_vehicle_t*)front();
		wm = w->get_working_method();
	}

	execute_reverse_order(vehicle, vehicle_count, rev, false);

	reversed = !reversed;
	if (rev)
	{
		re_ordered = !re_ordered;
	}

	set_working_method(wm);

	// The leading vehicle has changed, so the drag aggregation, the weight
	// summary and the physical-speed cache all describe the old order.
	invalidate_vehicle_summary();

	welt->set_dirty();
}

template <typename vehicle_collection> void convoi_t::execute_reverse_order(vehicle_collection &vehicles, uint8 vehicle_count, bool rev, bool dry_run)
{
	// Code snippet obtained and adapted from:
	// http://www.cprogramming.com/snippets/show.php?tip=15&count=30&page=0
	// by John Shao (public domain work)

	uint8 a = 0;
	vehicle_t* reverse;
	uint8 b = vehicle_count;
	uint8 loco_a = 0;
	uint8 loco_b = get_front_loco_count(vehicles, vehicle_count);
	uint8 back_a = check_new_tail(vehicles, loco_b, vehicle_count);
	uint8 back_b = vehicle_count;

	if(!dry_run)
	{
		vehicles[0]->set_leading(false);
		vehicles[vehicle_count - 1]->set_last(false);
	}

	if (!rev)
	{
		switch (get_terminal_shunt_mode(vehicles, vehicle_count)) {
			case change_direction:
				break;
			case shunting_loco:
				a = get_front_loco_count(vehicles, vehicle_count);
				// reverse loco
				if (!check_need_turntable(vehicles, vehicle_count)) {
					for (; loco_a < --loco_b; loco_a++)
					{
						reverse = vehicles[loco_a];
						vehicles[loco_a] = vehicles[loco_b];
						vehicles[loco_b] = reverse;
					}
				}
				break;
			case rearrange:
				a = get_front_loco_count(vehicles, vehicle_count);
				b = back_a;
				// reverse back end chunk
				if (back_a < back_b) {
					for (; back_a < --back_b; back_a++)
					{
						reverse = vehicles[back_a];
						vehicles[back_a] = vehicles[back_b];
						vehicles[back_b] = reverse;
					}
				}

				// reverse loco
				if (!check_need_turntable(vehicles, vehicle_count) && loco_b > 0) {
					for (; loco_a < --loco_b; loco_a++)
					{
						reverse = vehicles[loco_a];
						vehicles[loco_a] = vehicles[loco_b];
						vehicles[loco_b] = reverse;
					}
				}
				break;
			case wye:
			default:
				// Do not change the order at all if reverse the whole convoy. i.e. consider as using wye
				if (!dry_run)
				{
					vehicles[0]->set_leading(true);
					vehicles[vehicle_count - 1]->set_last(true);
				}
				return;
				break;
		}
	}

	for( ; a<--b; a++) //increment a and decrement b until they meet each other
	{
		reverse = vehicles[a]; //put what's in a into swap spacekarte_t::load(
		vehicles[a] = vehicles[b]; //put what's in b into a
		vehicles[b] = reverse; //put what's in the swap (a) into b
	}

	if (!dry_run)
	{
		vehicles[0]->set_leading(true);
		vehicles[vehicle_count - 1]->set_last(true);

		int start = 0;
		switch (get_terminal_shunt_mode(vehicles, vehicle_count)) {
		case shunting_loco:
		case rearrange:
			if (check_need_turntable(vehicles, vehicle_count)) {
				start = get_front_loco_count(vehicles, vehicle_count);
			}
			break;
		case change_direction:
		case wye:
		default:
			break;
		}

		// reverse the vehicle direction
		for (int i = start; i < vehicle_count; i++) {
			bool reversed = vehicles[i]->is_reversed();
			vehicles[i]->set_reversed(!reversed);
		}
	}
}

void convoi_t::set_working_method(working_method_t value)
{
	if (value != drive_by_sight)
	{
		// Call-on is a drive-by-sight movement authority; leaving that method
		// ends the displayed call-on state.
		call_on = false;
	}
	for (uint32 i = 0; i < vehicle_count; i++)
	{
		vehicle_t* veh = get_vehicle(i);
		if (veh->get_waytype() == track_wt || veh->get_waytype() == tram_wt || veh->get_waytype() == maglev_wt || veh->get_waytype() == monorail_wt || veh->get_waytype() == narrowgauge_wt)
		{
			rail_vehicle_t* rv = static_cast<rail_vehicle_t *>(veh);
			rv->set_working_method(value);

			if (i == 0)
			{
				if (rv->get_working_method() == one_train_staff && value != one_train_staff)
				{
					rv->unreserve_in_rear();
					reserve_own_tiles();
				}
			}
		}
	}
}


void convoi_t::rdwr_convoihandle_t(loadsave_t *file, convoihandle_t &cnv)
{
	if(  file->is_version_atleast(112, 3)  ) {
		uint16 id = (file->is_saving()  &&  cnv.is_bound()) ? cnv.get_id() : 0;
		file->rdwr_short( id );
		if (file->is_loading()) {
			cnv.set_id( id );
		}
	}
}


void convoi_t::rdwr(loadsave_t *file)
{
	xml_tag_t t( file, "convoi_t" );

	sint32 dummy;
	sint32 owner_n = welt->sp2num(owner);

	if(file->is_saving()) {
		if(  file->is_version_less(101, 0)  ) {
			file->wr_obj_id("Convoi");
			// the matching read is in karte_t::load(loadsave*)...
		}
	}

	// do the update, otherwise we might lose the line after save & reload
	if(file->is_saving()  &&  line_update_pending.is_bound()) {
		check_pending_updates();
	}

	simline_t::rdwr_linehandle_t(file, line);

	if(  file->get_extended_version() >= 14  ) {
		file->rdwr_long(yielding_quit_index);
		file->rdwr_byte(lane_affinity);
		file->rdwr_long(lane_affinity_end_index);
	}

	// we want persistent convoihandles so we can keep dialogues open in network games
	if(  file->is_loading()  ) {
		if(  file->is_version_less(112, 3)  ) {
			self = convoihandle_t( this );
		}
		else {
			uint16 id;
			file->rdwr_short( id );
			self = convoihandle_t( this, id );
		}
	}
	else if(  file->is_version_atleast(112, 3)  ) {
		uint16 id = self.get_id();
		file->rdwr_short( id );
	}

	dummy = vehicle_count;
	file->rdwr_long(dummy);
	vehicle_count = (uint8)dummy;

	if(file->is_version_less(99, 14)) {
		// was anz_ready
		file->rdwr_long(dummy);
	}

	wait_lock += wait_lock_next_step;
	wait_lock_next_step = 0;

	file->rdwr_long(wait_lock);
	// some versions may produce broken savegames apparently
	if(wait_lock > 1470000 && file->get_extended_version() < 11)
	{
		// max as was set by NO_ROUTE in former times. This code is deprecated now as the wait_lock can be higher with the convoy spacing feature.
		dbg->warning("convoi_t::sync_prepre()","Convoi %d: wait lock out of bounds: wait_lock = %d, setting to 1470000",self.get_id(), wait_lock);
		wait_lock = 1470000;
	}

	bool dummy_bool=false;
	file->rdwr_bool(dummy_bool);
	file->rdwr_long(owner_n);
	file->rdwr_long(akt_speed);
	sint32 akt_speed_soll = 0; // Former variable now unused
	file->rdwr_long(akt_speed_soll);
	file->rdwr_long(sp_soll);
	// state is std::atomic (worker threads read it during route finding)
	states state_plain = state.load();
	file->rdwr_enum(state_plain);
	state.store(state_plain);
	file->rdwr_enum(alte_direction);

	// read the yearly income (which has since then become a 64 bit value)
	// will be recalculated later directly from the history
	if(file->is_version_less(89, 4)) {
		file->rdwr_long(dummy);
	}

	route.rdwr(file);
	DBG_MESSAGE("convoi_t::rdwr","rdwr route: %u",route.get_count());

	if(file->is_loading()) {
		// extend array if requested (only needed for trains)
		if(vehicle_count > max_vehicle) {
			vehicle.resize(max_rail_vehicle, NULL);
		}
		owner = welt->get_player( owner_n );

		// sanity check for values ... plus correction
		if(sp_soll < 0) {
			sp_soll = 0;
		}
		set_akt_speed(akt_speed);
	}

	file->rdwr_str(name_and_id + name_offset, lengthof(name_and_id) - name_offset);
	if(file->is_loading()) {
		set_name(name_and_id+name_offset); // will add id automatically
		DBG_MESSAGE("convoi_t::rdwr","rdwr name: %s",get_name());
	}

	koord3d dummy_pos;
	if(file->is_saving()) {
		for(unsigned i=0; i<vehicle_count; i++) {
			file->wr_obj_id( vehicle[i]->get_typ() );
			vehicle[i]->rdwr_from_convoi(file);
		}
	}
	else {
		bool override_monorail = false;
		is_electric = false;
		traction_types = 0;
		for(  uint8 i=0;  i<vehicle_count;  i++  ) {
			obj_t::typ typ = (obj_t::typ)file->rd_obj_id();
			vehicle_t *v = 0;

			const bool first = (i==0);
			const bool last = (i==vehicle_count-1u);
			if(override_monorail) {
				// ignore type for ancient monorails
				v = new monorail_rail_vehicle_t(file, first, last);
			}
			else {
				switch(typ) {
					case obj_t::old_road_vehicle:
					case obj_t::road_vehicle: v = new road_vehicle_t(file, first, last);  break;
					case obj_t::old_waggon:
					case obj_t::rail_vehicle:    v = new rail_vehicle_t(file, first, last);     break;
					case obj_t::old_schiff:
					case obj_t::water_vehicle:    v = new water_vehicle_t(file, first, last);     break;
					case obj_t::old_aircraft:
					case obj_t::air_vehicle:    v = new air_vehicle_t(file, first, last);     break;
					case obj_t::old_monorail_vehicle:
					case obj_t::monorail_vehicle:    v = new monorail_rail_vehicle_t(file, first, last);     break;
					case obj_t::maglev_vehicle:         v = new maglev_rail_vehicle_t(file, first, last);     break;
					case obj_t::narrowgauge_vehicle:    v = new narrowgauge_rail_vehicle_t(file, first, last);     break;
					default:
						dbg->fatal("convoi_t::convoi_t()","Can't load vehicle type %d", typ);
				}
			}

			//DBG_MESSAGE("convoi_t::rdwr","rdwr vehicle: %s",v->get_desc()->get_name());
			// no matching vehicle found?
			if(v->get_desc()==NULL) {
				// will create orphan object, but better than crashing at deletion ...
				dbg->error("convoi_t::convoi_t()","Can't load vehicle and no replacement found!");
				i --;
				vehicle_count --;
				continue;
			}

			// in very old games, monorail was a railway
			// so we need to convert this
			// freight will be lost, but game will be loadable
			if(i==0  &&  v->get_desc()->get_waytype()==monorail_wt  &&  v->get_typ()==obj_t::rail_vehicle) {
				override_monorail = true;
				vehicle_t *v_neu = new monorail_rail_vehicle_t( v->get_pos(), v->get_desc(), v->get_owner(), NULL );
				v->discard_cargo();
				delete v;
				v = v_neu;
			}

			if(file->is_version_less(99, 4)) {
				dummy_pos.rdwr(file);
			}

			const vehicle_desc_t *info = v->get_desc();
			assert(info);

			// if we load a game from a file which was saved from a
			// game with a different vehicle.tab, there might be no vehicle
			// info
			if(info) {
				//sum_power += info->get_power();
				//sum_gear_and_power += (info->get_power() * info->get_gear() *welt->get_settings().get_global_power_factor_percent() + 50) / 100;
				//sum_weight += info->get_weight();
				has_obsolete |= welt->use_timeline()  &&  info->is_retired( welt->get_timeline_year_month() );
				if (info->get_power() > 0)
				{
					traction_types |= info->get_traction_type();
				}
			}

			// some versions save vehicles after leaving depot with koord3d::invalid
			if(v->get_pos()==koord3d::invalid) {
				// State loading writes the field directly; no salary transition applies.
				state = INITIAL;
			}

			// A convoy inside a depot in a non-INITIAL state (scheduled depot stop, maintenance, ...) was off the
			// map and unreserved when saved: restore it as such instead of putting it on the depot tile.
			bool inside_depot = false;
			if(is_inside_depot_state(state)) {
				const grund_t* depot_gr = welt->lookup(v->get_pos());
				inside_depot = depot_gr && depot_gr->get_depot();
			}

			if(state!=INITIAL && !inside_depot) {
				grund_t *gr;
				gr = welt->lookup(v->get_pos());
				if(!gr) {
					gr = welt->lookup_kartenboden(v->get_pos().get_2d());
					if(gr) {
					dbg->error("convoi_t::rdwr()", "invalid position %s for vehicle %s in state %d (setting to %i,%i,%i)", v->get_pos().get_str(), v->get_name(), (int)state.load(), gr->get_pos().x, gr->get_pos().y, gr->get_pos().z );
					v->set_pos( gr->get_pos() );
				}
				else {
					dbg->fatal("convoi_t::rdwr()", "invalid position %s for vehicle %s in state %d", v->get_pos().get_str(), v->get_name(), (int)state.load());
				}
					// State loading writes the field directly; no salary transition applies.
					state = INITIAL;
				}
				// add to reservation
				if(gr && (v->get_waytype()==track_wt  ||  v->get_waytype()==monorail_wt  ||  v->get_waytype()==maglev_wt  ||  v->get_waytype()==narrowgauge_wt)) {
					schiene_t* sch = (schiene_t*)gr->get_weg(v->get_waytype());
					if(sch) {
						sch->reserve(self, v->get_direction());
					}
					// add to crossing
					if(gr->ist_uebergang()) {
						gr->find<crossing_t>()->add_to_crossing(v);
					}
				}
				if(  gr->get_top()>253  ) {
					dbg->warning( "convoi_t::rdwr()", "cannot put vehicle on ground at (%s)", gr->get_pos().get_str() );
				}
				gr->obj_add(v);
				v->clear_flag(obj_t::not_on_map);
			}
			else {
				v->set_flag(obj_t::not_on_map);
			}

			// add to convoi
			vehicle[i] = v;
		}
		//sum_gesamtweight = sum_weight;
	}

	bool has_fpl = (schedule != NULL);
	file->rdwr_bool(has_fpl);
	if(has_fpl) {
		//DBG_MESSAGE("convoi_t::rdwr()","convoi has a schedule, state %s!",state_names[state]);
		const vehicle_t* v = front();
		if(file->is_loading() && v) {
			schedule = v->generate_new_schedule();
		}
		// hack to load corrupted games -> there is a schedule
		// but no vehicle so we can't determine the exact type of
		// schedule needed. This hack is safe because convois
		// without vehicles get deleted right after loading.
		// Since generic schedules are not allowed, we use a train_schedule_t
		if(schedule == 0) {
			schedule = new train_schedule_t();
		}

		// now read the schedule, we have one for sure here
		schedule->rdwr( file );
		DBG_MESSAGE("convoi_t::rdwr", "rdwr schedule: %u", schedule->get_count());
	}
	// A line owns the route distance cache shared by its consists; only a
	// convoy without a line saves its own cache.
	if (file->is_version_ex_atleast(15, 43) && line.get_id() == 0)
	{
		own_route_distance_cache.rdwr(file, schedule);
	}

	if(file->is_loading()) {
		next_wolke = 0;
		calc_loading();
		set_akt_speed(akt_speed);
		invalidate_vehicle_summary();
	}

	// calculate new minimum top speed
	//min_top_speed = calc_min_top_speed(tdriver, vehicle_count);

	// since sp_ist became obsolete, sp_soll is used modulo 65536
	sp_soll &= 65535;

	if(file->is_version_less(88, 4)) {
		// load statistics
		int j;
		for (j = 0; j < 3; j++)
		{
			for (int k = MAX_MONTHS-1; k >= 0; k--)
			{
				if(((j == CONVOI_AVERAGE_SPEED || j == CONVOI_COMFORT) && file->get_extended_version() <= 1) || (j >= CONVOI_REFUNDS && file->get_extended_version() < 8))
				{
					// Versions of Extended saves with 1 and below
					// did not have settings for average speed or comfort.
					// Thus, this value must be skipped properly to
					// assign the values. Likewise, versions of Extended < 8
					// did not store refund information.
					if(file->is_loading())
					{
						financial_history[k][j] = 0;
					}
					continue;
				}
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
		for (j = 2; j < 5; j++)
		{
			for (int k = MAX_MONTHS-1; k >= 0; k--)
			{
				if(((j == CONVOI_AVERAGE_SPEED || j == CONVOI_COMFORT) && file->get_extended_version() <= 1) || (j >= CONVOI_REFUNDS && file->get_extended_version() < 8))
				{
					// Versions of Extended saves with 1 and below
					// did not have settings for average speed or comfort.
					// Thus, this value must be skipped properly to
					// assign the values. Likewise, versions of Extended < 8
					// did not store refund information.
					if(file->is_loading())
					{
						financial_history[k][j] = 0;
					}
					continue;
				}
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][CONVOI_CAPACITY] = 0;
			financial_history[k][CONVOI_DISTANCE] = 0;
			//financial_history[k][CONVOI_WAYTOLL] = 0;
		}
	}
	else if(  file->is_version_less(102, 3) || (file->get_extended_version() < 7 && file->get_extended_version() != 0)  ){
		// load statistics
		for (int j = 0; j<7; j++)
		{
			for (int k = MAX_MONTHS-1; k>=0; k--)
			{
				if(((j == CONVOI_AVERAGE_SPEED || j == CONVOI_COMFORT) && file->get_extended_version() <= 1) || (j >= CONVOI_REFUNDS && file->get_extended_version() < 8))
				{
					// Versions of Extended saves with 1 and below
					// did not have settings for average speed or comfort.
					// Thus, this value must be skipped properly to
					// assign the values. Likewise, versions of Extended < 8
					// did not store refund information.
					if(file->is_loading())
					{
						financial_history[k][j] = 0;
					}
					continue;
				}
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
		for (int j = 7; j< CONVOI_WAYTOLL; j++)
		{
			for (int k = MAX_MONTHS-1; k>=0; k--)
			{
				financial_history[k][j] = 0;
			}
		}
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][CONVOI_CAPACITY] = 0;
		}
	}
	else
	{
		// load statistics
		for (int j = 0; j < MAX_CONVOI_COST; j++)
		{
			switch (j)
			{
			case CONVOI_MAIL_DISTANCE:
			case CONVOI_PAYLOAD_DISTANCE:
				if( file->is_version_ex_less(14,48) && file->is_loading() ) {
					for (int k = MAX_MONTHS-1; k>=0; k--)
					{
						financial_history[k][j] = 0;
					}
					continue;
				}
				break;
			case CONVOI_AVERAGE_SPEED:
			case CONVOI_COMFORT:
				if (file->get_extended_version() < 2)
				{
					// Versions of Extended saves with 1 and below
					// did not have settings for average speed or comfort.
					// Thus, this value must be skipped properly to
					// assign the values.
					if (file->is_loading())
					{
						for (int k = MAX_MONTHS-1; k >= 0; k--)
						{
							financial_history[k][j] = 0;
						}
					}
					continue;
				}
				break;

			case CONVOI_DISTANCE:
				if (file->get_extended_version() < 7)
				{
					// Simutrans-Standard: distances in tiles, not km. Convert.
					sint64 distance;
					if(file->is_loading())
					{
						for (int k = MAX_MONTHS-1; k >= 0; k--)
						{
							file->rdwr_longlong(distance);
							financial_history[k][j] = (distance *welt->get_settings().get_meters_per_tile()) / 1000;
						}
					}
					else
					{
						for (int k = MAX_MONTHS-1; k >= 0; k--)
						{
							distance = (financial_history[k][j] * 1000) /welt->get_settings().get_meters_per_tile();
							file->rdwr_longlong(distance);
						}
					}
					continue;
				}
				break;

			case CONVOI_REFUNDS:
				if (file->get_extended_version() < 8)
				{
					// versions of Extended < 8 did not store refund information.
					if (file->is_loading())
					{
						for (int k = MAX_MONTHS-1; k >= 0; k--)
						{
							financial_history[k][j] = 0;
						}
						if(  file->get_extended_version() == 0 && file->is_version_atleast(111, 1)  ) {
							// CONVOI_MAXSPEED - not used in Extended
							sint64 dummy = 0;
							for (int k = MAX_MONTHS-1; k >= 0; k--)
							{
								file->rdwr_longlong(dummy);
							}
						}
					}
					continue;
				}
				break;
			case CONVOI_WAYTOLL:
				if (file->get_extended_version() < 14 || (file->get_extended_version() == 14 && file->get_extended_revision() < 25))
				{
					if (file->is_loading())
					{
						for (int k = MAX_MONTHS - 1; k >= 0; k--)
						{
							financial_history[k][j] = 0;
						}
					}
					continue;
				}
				break;
			case CONVOI_MAXIMUM_TOLERABLE_JOURNEY:
				if (!file->is_version_ex_atleast(15, 10))
				{
					if (file->is_loading())
					{
						for (int k = MAX_MONTHS - 1; k >= 0; k--)
						{
							financial_history[k][j] = 0;
						}
					}
					continue;
				}
				break;
			}

			for (int k = MAX_MONTHS-1; k >= 0; k--)
			{
				file->rdwr_longlong(financial_history[k][j]);
			}
		}

		if (file->is_loading())
		{
			if(  file->is_version_atleast(112, 8) && file->get_extended_version() == 0  ) {
				// CONVOI_WAYTOLL - not used in Extended until Jan 2020
				sint64 dummy = 0;
				for (int k = MAX_MONTHS-1; k >= 0; k--)
				{
					file->rdwr_longlong(dummy);
				}
			}

			// discard old incompatible datum
			if(  file->is_version_ex_less(14,57)  ) {
				for (int k = MAX_MONTHS - 1; k >= 0; k--) {
					financial_history[k][CONVOI_CAPACITY] = 0;
					if( file->is_version_ex_less(14,48) ) {
						financial_history[k][CONVOI_PAX_DISTANCE] = 0;
					}
				}
			}
			// convert to new data (vacant_seats*km to seat-km)
			if(  !file->is_version_ex_less(14,57) && file->is_version_ex_less(14,64)  ) {
				for (int k = MAX_MONTHS - 1; k >= 0; k--) {
					financial_history[k][CONVOI_CAPACITY] += financial_history[k][CONVOI_PAX_DISTANCE];
				}
			}
		}
	}

	// Before 15.10 the comfort history held comfort points rather than
	// the maximum comfortable journey time in seconds. Convert the old
	// values with the current settings, and backfill the new tolerable
	// history with the convoy's present value.
	if(  file->is_loading() && file->is_version_ex_less(15,10)  ) {
		for (int k = MAX_MONTHS - 1; k >= 0; k--) {
			sint64 comfort_points = financial_history[k][CONVOI_COMFORT];
			if(  comfort_points < 0  ) {
				comfort_points = 0;
			}
			else if(  comfort_points > 255  ) {
				comfort_points = 255;
			}
			financial_history[k][CONVOI_COMFORT] = (sint64)welt->get_settings().max_tolerable_journey((uint8)comfort_points);
		}
		const sint64 tolerable_seconds = (sint64)get_mean_maximum_tolerable_journey() * 6;
		for (int k = MAX_MONTHS - 1; k >= 0; k--) {
			financial_history[k][CONVOI_MAXIMUM_TOLERABLE_JOURNEY] = tolerable_seconds;
		}
	}

	// the convoy odometer
	if(  file->is_version_atleast(102, 3)  ) {
		if(file->get_extended_version() < 7)
		{
			//Simutrans-Standard save - this value is in tiles, not km. Convert.
			if(file->is_loading())
			{
				sint64 tile_distance;
				file->rdwr_longlong(tile_distance);
				total_distance_traveled = (tile_distance *welt->get_settings().get_meters_per_tile()) / 1000;
			}
			else
			{
				sint64 km_distance = (total_distance_traveled * 1000) /welt->get_settings().get_meters_per_tile();
				file->rdwr_longlong(km_distance);
			}
		}
		else
		{
			file->rdwr_longlong(total_distance_traveled);
		}

	}

	if(  file->is_version_atleast(102, 3) && file->get_extended_version() >= 7  ) {
		if(file->get_extended_version() <= 8)
		{
			uint8 old_tiles = uint8(steps_since_last_odometer_increment / VEHICLE_STEPS_PER_TILE);
			file->rdwr_byte(old_tiles);
			steps_since_last_odometer_increment = old_tiles * VEHICLE_STEPS_PER_TILE;
		}
		else if (file->get_extended_version() > 8 && file->get_extended_version() < 10)
		{
			double tiles_since_last_odometer_increment = double(steps_since_last_odometer_increment) / VEHICLE_STEPS_PER_TILE;
			file->rdwr_double(tiles_since_last_odometer_increment);
			steps_since_last_odometer_increment = sint64(tiles_since_last_odometer_increment * VEHICLE_STEPS_PER_TILE );
		}
		else if(  file->is_version_atleast(110, 6) && file->get_extended_version() >= 9  ) {
			file->rdwr_longlong(steps_since_last_odometer_increment);
		}
	}

	// since it was saved as an signed int
	// we recalc it anyhow
	if(file->is_loading())
	{
		jahresgewinn = 0; //"annual profit" (Babelfish)
		for(int i=welt->get_last_month()%12;  i>=0;  i--  )
		{
			jahresgewinn += financial_history[i][CONVOI_PROFIT];
		}
	}

	// save/restore pending line updates
	if(file->is_version_atleast(84, 9)  &&  file->is_version_less(99, 13)) {
		file->rdwr_long(dummy); // ignore
	}
	if(file->is_loading()) {
		line_update_pending = linehandle_t();
	}

	if(file->is_version_atleast(84, 10)) {
		home_depot.rdwr(file);
	}

	// Old versions recorded last_stop_pos in convoi, not in vehicle
	koord3d last_stop_pos_convoi = koord3d(0,0,0);
	if (vehicle_count !=0) {
		last_stop_pos_convoi = front()->last_stop_pos;
	}
	if(file->is_version_atleast(87, 1)) {
		last_stop_pos_convoi.rdwr(file);
	}
	else {
		last_stop_pos_convoi =
			!route.empty()   ? route.front()      :
			vehicle_count != 0 ? front()->get_pos() :
			koord3d(0, 0, 0);
	}

	// for leaving the depot routine
	if(file->is_version_less(99, 14)) {
		steps_driven = -1;
	}
	else {
		file->rdwr_short(steps_driven);
		DBG_MESSAGE("convoi_t::rdwr", "steps_driven=%i", steps_driven);
	}

	// waiting time left ...
	if(file->is_version_atleast(99, 17)) {
		if(file->is_saving()) {
			if(go_on_ticks == WAIT_INFINITE)
			{
				if(file->get_extended_version() <= 1)
				{
					uint32 old_go_on_ticks = (uint32)go_on_ticks;
					file->rdwr_long(old_go_on_ticks);
				}
				else
				{
					file->rdwr_longlong(go_on_ticks);
				}
			}
			else
			{
				sint64 diff_ticks = welt->get_ticks() > go_on_ticks ? 0ll : go_on_ticks - welt->get_ticks();
				file->rdwr_longlong(diff_ticks);
			}
		}
		else // Loading
		{
			if(file->get_extended_version() <= 1)
			{
				uint32 old_go_on_ticks = (uint32)go_on_ticks;
				file->rdwr_long( old_go_on_ticks);
				go_on_ticks = old_go_on_ticks;
			}
			else
			{
				file->rdwr_longlong(go_on_ticks);
				DBG_MESSAGE("convoi_t::rdwr", "go_on_ticks=%lli", go_on_ticks);
			}

			if(go_on_ticks != WAIT_INFINITE)
			{
				go_on_ticks += welt->get_ticks();
			}
		}
	}

	// since 99015, the last stop will be maintained by the vehikels themselves
	if(file->is_version_less(99, 15)) {
		for(unsigned i=0; i<vehicle_count; i++) {
			vehicle[i]->last_stop_pos = last_stop_pos_convoi;
		}
	}

	// overtaking status
	if(file->is_version_less(100, 1)) {
		set_tiles_overtaking( 0 );
	}
	else {
		file->rdwr_byte(tiles_overtaking);
		set_tiles_overtaking( tiles_overtaking );
		DBG_MESSAGE("convoi_t::rdwr", "tiles_overtaking=%i", tiles_overtaking);
	}

	// no_load, withdraw
	if(file->is_version_less(102, 1)) {
		no_load = false;
		withdraw = false;
	}
	else {
		file->rdwr_bool(no_load);
		DBG_MESSAGE("convoi_t::rdwr", "no_load=%i", no_load);
		file->rdwr_bool(withdraw);
		DBG_MESSAGE("convoi_t::rdwr", "withdraw=%i", withdraw);
	}

	if (file->is_version_ex_atleast(15, 24))
	{
		file->rdwr_bool(withdrawal_pending);
	}
	else if (file->is_loading())
	{
		withdrawal_pending = false;
	}

	// reverse_schedule
	if(file->get_extended_version() >= 9)
	{
		file->rdwr_bool(reverse_schedule);
		DBG_MESSAGE("convoi_t::rdwr", "reverse_schedule=%i", reverse_schedule);
	}
	else if(file->is_loading())
	{
		reverse_schedule = false;
	}

	if(file->is_loading())
	{
		calc_min_range();
		highest_axle_load = calc_highest_axle_load();
		longest_min_loading_time = calc_longest_min_loading_time();
		longest_max_loading_time = calc_longest_max_loading_time();
		calc_direction_steps();
	}

	if(file->get_extended_version() >= 1)
	{
		file->rdwr_bool(reversed);
		DBG_MESSAGE("convoi_t::rdwr", "reversed=%i", reversed);
		if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 12)
		{
			file->rdwr_bool(re_ordered);
			DBG_MESSAGE("convoi_t::rdwr", "re_ordered=%i", re_ordered);
		}

		//Replacing settings
		// BG, 31-MAR-2010: new replacing code starts with exp version 8:
		bool is_replacing = replace && (file->get_extended_version() >= 8);
		file->rdwr_bool(is_replacing);
		DBG_MESSAGE("convoi_t::rdwr", "replacing=%i", is_replacing);

		if(file->get_extended_version() >= 8)
		{
			if(is_replacing)
			{
				if(file->is_saving())
				{
					replace->rdwr(file);
				}
				else
				{
					replace = new replace_data_t(file);
				}
			}
			file->rdwr_bool(depot_when_empty);
			DBG_MESSAGE("convoi_t::rdwr", "depot_when_empty=%i", depot_when_empty);

		}
		else
		{
			// Original vehicle replacing settings - stored in convoi_t.
			bool old_autostart;
			file->rdwr_bool(old_autostart);
			file->rdwr_bool(depot_when_empty);

			uint16 replacing_vehicles_count = 0;

			vector_tpl<const vehicle_desc_t *> *replacing_vehicles;

			if(file->is_saving())
			{
				// BG, 31-MAR-2010: new replacing code starts with exp version 8.
				// BG, 31-MAR-2010: to keep compatibility with exp versions < 8
				//  at least the number of replacing vehicles (always 0) must be written.
				//replacing_vehicles = replace->get_replacing_vehicles();
				//replacing_vehicles_count = replacing_vehicles->get_count();
				file->rdwr_short(replacing_vehicles_count);
			}
			else
			{
				file->rdwr_short(replacing_vehicles_count);
				if (replacing_vehicles_count > 0)
				{
					// BG, 31-MAR-2010: new replacing code starts with exp version 8.
					// BG, 31-MAR-2010: but we must read all related data from file.
					replacing_vehicles = new vector_tpl<const vehicle_desc_t *>;
					for(uint16 i = 0; i < replacing_vehicles_count; i ++)
					{
						char vehicle_name[256];
						file->rdwr_str(vehicle_name, 256);
						const vehicle_desc_t* desc = vehicle_builder_t::get_info(vehicle_name);
						if(desc == NULL)
						{
							desc = vehicle_builder_t::get_info(translator::compatibility_name(vehicle_name));
						}
						if(desc == NULL)
						{
							dbg->warning("convoi_t::rdwr()","no vehicle pak for '%s' search for something similar", vehicle_name);
						}
						else
						{
							replacing_vehicles->append(desc);
						}
					}
					// BG, 31-MAR-2010: new replacing code starts with exp version 8.
					// BG, 31-MAR-2010: we must not create 'replace'. I does not work correct.
					delete replacing_vehicles;
				}
			}
		}
	}
	if(file->get_extended_version() >= 2)
	{
		if(file->get_extended_version() <= 9)
		{
			const grund_t* gr = welt->lookup(front()->last_stop_pos);
			if(gr && schedule)
			{
				departure_data_t dep;
				uint8 entry = schedule->get_current_stop();
				bool rev = !reverse_schedule;
				schedule->increment_index(&entry, &rev);
				departure_point_t departure_point(entry, !rev);

				dep = departures.get(departure_point);

				sint64 departure_time = dep.departure_time;
				file->rdwr_longlong(departure_time);
				if(file->is_loading())
				{
					departures.clear();
					dep.departure_time = departure_time;
					departures.put(departure_point, dep);
				}
			}
		}
		else if(file->get_extended_version() < 12)
		{
			// Sadly, it is not possible to reconstruct departure data for these intermediate saved games,
			// as there is inherent ambiguity as to what stops match with which schedule entries (which was
			// the reason for changing this system in the first place). All that can be done on loading is
			// to clear the departures and set dummy values.

			if(file->is_loading())
			{
				uint32 count = 0;
				file->rdwr_long(count);
				departures.clear();
				uint16 dummy_id = 0;
				sint64 dummy_departure_time = 0;
				for(uint i = 0; i < count; i ++)
				{
					file->rdwr_short(dummy_id);
					file->rdwr_longlong(dummy_departure_time);
					if(  file->is_version_atleast(110, 7)  ) {
						uint8 player_count = 0;
						file->rdwr_byte(player_count);
						for(uint i = 0; i < player_count; i ++)
						{
							uint32 dummy_accumulated_distance;
							file->rdwr_long(dummy_accumulated_distance);
						}
					}
				}
			}

			if(file->is_saving())
			{
				// In theory, this could be set up when saving, but it is unlikely that mail version 12 games
				// can be made backwards compatible to version 11 or earlier in any event because of factory
				// entries in passenger packets, so this would be superfluous.
				uint32 count = 0;
				file->rdwr_long(count);
			}
		}
		else // Extended version >= 12
		{
			departure_point_t departure_point;
			sint64 departure_time;
			uint32 accumulated_distance;
			if(file->is_saving())
			{
				uint32 count = departures.get_count();
				file->rdwr_long(count);
				for(auto iter : departures)
				{
					departure_point = iter.key;
					departure_time = iter.value.departure_time;
					file->rdwr_short(departure_point.entry);
					file->rdwr_short(departure_point.reversed);
					file->rdwr_longlong(departure_time);
					if(  file->is_version_atleast(110, 7)  ) {
						uint8 player_count = MAX_PLAYER_COUNT + 2;
						file->rdwr_byte(player_count);
						for(int i = 0; i < player_count; i ++)
						{
							accumulated_distance = iter.value.get_way_distance(i);
							file->rdwr_long(accumulated_distance);
						}
					}
				}


				count = departures_already_booked.get_count();
				file->rdwr_long(count);
				uint16 x;
				uint16 y;

				for (auto iter : departures_already_booked)
				{
					x = iter.key.x;
					y = iter.key.y;
					departure_time = iter.value;
					file->rdwr_short(x);
					file->rdwr_short(y);
					file->rdwr_longlong(departure_time);
				}

				uint16 total;
				uint16 ave_count;
				count = journey_times_between_schedule_points.get_count();
				file->rdwr_long(count);
				for(auto iter : journey_times_between_schedule_points)
				{
					departure_point = iter.key;
					total = iter.value.total;
					ave_count = iter.value.count;
					file->rdwr_short(departure_point.entry);
					file->rdwr_short(departure_point.reversed);
					file->rdwr_short(total);
					file->rdwr_short(ave_count);
				}
			}

			else if(file->is_loading())
			{
				uint32 count = 0;
				file->rdwr_long(count);
				DBG_MESSAGE("convoi_t::rdwr", "count=%i", count);
			// Do NOT use clear_departures here, as this clears the estimated times
				// in the halts that have already been loaded, as the halts load before
				// the convoys.
				departures.clear();
				departures_already_booked.clear();
				journey_times_between_schedule_points.clear();
				for(uint32 i = 0; i < count; i ++)
				{
					file->rdwr_short(departure_point.entry);
					file->rdwr_short(departure_point.reversed);
					file->rdwr_longlong(departure_time);
					departure_data_t dep;
					dep.departure_time = departure_time;
					if(  file->is_version_atleast(110, 7)  ) {
						uint8 player_count = 0;
						file->rdwr_byte(player_count);
						for(uint i = 0; i < player_count; i ++)
						{
							uint32 accumulated_distance;
							file->rdwr_long(accumulated_distance);
							dep.set_distance(i, accumulated_distance);
						}
					}
					departures.put(departure_point, dep);
				}

				file->rdwr_long(count);
				DBG_MESSAGE("convoi_t::rdwr", "count=%i", count);
				uint16 x;
				uint16 y;
				sint64 departure_time;
				for(uint32 i = 0; i < count; i ++)
				{
					file->rdwr_short(x);
					file->rdwr_short(y);
					file->rdwr_longlong(departure_time);

					id_pair pair(x, y);
					departures_already_booked.put(pair, departure_time);
				}

				file->rdwr_long(count);
				DBG_MESSAGE("convoi_t::rdwr", "count=%i", count);
				uint16 total;
				uint16 ave_count;
				for(uint32 i = 0; i < count; i ++)
				{
					file->rdwr_short(departure_point.entry);
					file->rdwr_short(departure_point.reversed);
					file->rdwr_short(total);
					file->rdwr_short(ave_count);
					average_tpl<uint16> ave;
					ave.total = total;
					ave.count = ave_count;
					journey_times_between_schedule_points.put(departure_point, ave);
				}
			}
		}
		const uint8 count = file->is_version_less(103, 0) ? CONVOI_DISTANCE : CONVOI_WAYTOLL;
		for(uint8 i = 0; i < count; i ++)
		{
			file->rdwr_long(rolling_average[i]);
			file->rdwr_short(rolling_average_count[i]);
		}
		// Rolling averages held comfort points before 15.10. Convert the mean
		// so that the next sample stays on the same scale.
		if(  file->is_loading() && file->is_version_ex_less(15,10) && rolling_average_count[CONVOI_COMFORT] > 0  ) {
			uint32 comfort_points = rolling_average[CONVOI_COMFORT] / rolling_average_count[CONVOI_COMFORT];
			if(  comfort_points > 255  ) {
				comfort_points = 255;
			}
			const uint64 seconds = welt->get_settings().max_tolerable_journey((uint8)comfort_points);
			const uint64 total = seconds * (uint64)rolling_average_count[CONVOI_COMFORT];
			rolling_average[CONVOI_COMFORT] = total > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32)total;
		}
	}
	else if(file->is_loading())
	{
		clear_departures();
	}

	if( file->get_extended_version() >= 9 && file->is_version_atleast(110, 6) ) {
		file->rdwr_short(livery_scheme_index);
	}
	else
	{
		livery_scheme_index = 0;
	}

	if(file->get_extended_version() >= 10)
	{
		if(file->is_saving())
		{
			vector_tpl<journey_times_map::entry_t> entries;
			average_journey_times.get_sorted_entries(entries);
			uint32 count = entries.get_count();
			file->rdwr_long(count);

			if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 14)
			{
				// New 32-bit journey times
				for (auto const &entry : entries)
				{
					id_pair idp = entry.key;
					file->rdwr_short(idp.x);
					file->rdwr_short(idp.y);
					uint32 value = entry.value.count;
					file->rdwr_long(value);
					value = entry.value.total;
					file->rdwr_long(value);
				}
			}
			else
			{
				for (auto const &entry : entries)
				{
					id_pair idp = entry.key;
					file->rdwr_short(idp.x);
					file->rdwr_short(idp.y);
					sint16 value = (sint16)entry.value.count;
					file->rdwr_short(value);
					if (entry.value.total == UINT32_MAX_VALUE)
					{
						value = -1;
					}
					else
					{
						value = (sint16)entry.value.total;
					}
					file->rdwr_short(value);
				}
			}
		}
		else
		{
			uint32 count = 0;
			file->rdwr_long(count);
			average_journey_times.clear();

			if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 14)
			{
				// New 32-bit journey times
				for (uint32 i = 0; i < count; i++)
				{
					id_pair idp;
					file->rdwr_short(idp.x);
					file->rdwr_short(idp.y);

					uint32 count;
					uint32 total;
					file->rdwr_long(count);
					file->rdwr_long(total);

					average_tpl<uint32> average;
					average.count = count;
					average.total = total;

					average_journey_times.put(idp, average);
				}
			}
			else
			{
				for (uint32 i = 0; i < count; i++)
				{
					id_pair idp;
					file->rdwr_short(idp.x);
					file->rdwr_short(idp.y);

					uint16 count;
					uint16 total;
					file->rdwr_short(count);
					file->rdwr_short(total);

					average_tpl<uint32> average;
					average.count = (uint32)count;
					if (total == 65535)
					{
						average.total = UINT32_MAX_VALUE;
					}
					else
					{
						average.total = (uint32)total;
					}

					average_journey_times.put(idp, average);
				}
			}
		}

		file->rdwr_longlong(arrival_time);

		//arrival_to_first_stop table
		//
		uint8 items_count = arrival_to_first_stop.get_count();
		file->rdwr_byte(items_count);
		if (file->is_loading() )
		{
			for (uint8 i = 0; i < items_count; ++i )
			{
				sint64 item_value;
				file->rdwr_longlong( item_value );
				arrival_to_first_stop.add_to_tail(item_value);
			}
		}
		else
		{
			for (uint8 i = 0; i < items_count; ++i )
			{
				sint64 item_value = arrival_to_first_stop[i];
				file->rdwr_longlong( item_value );
			}
		}

		file->rdwr_long(current_loading_time);
		if(  file->is_version_atleast(111, 0)  ) {
			file->rdwr_byte(no_route_retry_count);
			if(no_route_retry_count > 7)
			{
				dbg->warning("convoi_t::rdwr()","Convoi %d: no_route_retry_count out of bounds:  = %d, setting to 7",self.get_id(), no_route_retry_count);
				no_route_retry_count = 7;
			}
		}
	}

	else
	{
		arrival_time = welt->get_ticks();
	}

	if ((file->get_extended_version() == 13 && file->get_extended_revision() >= 2) || file->get_extended_version() >= 14)
	{
		if(file->is_saving())
		{
			uint32 count = journey_times_history.get_count();
			file->rdwr_long(count);

			for(auto iter : journey_times_history)
			{
				departure_point_t idp = iter.key;
				file->rdwr_short(idp.x);
				file->rdwr_short(idp.y);
				times_history_data_t value = iter.value;
				for (int j = 0; j < TIMES_HISTORY_SIZE; j++)
				{
					uint32 time = value.get_entry(j);
					file->rdwr_long(time);
				}
			}
		}
		else
		{
			uint32 count = 0;
			file->rdwr_long(count);
			journey_times_history.clear();

			for (uint32 i = 0; i < count; i++)
			{
				departure_point_t idp;
				file->rdwr_short(idp.x);
				file->rdwr_short(idp.y);

				times_history_data_t data;

				for (int j = 0; j < TIMES_HISTORY_SIZE; j++) {
					uint32 time;
					file->rdwr_long(time);
					data.set(j, time);
				}

				journey_times_history.put(idp, data);
			}
		}
	}

	if(  file->is_version_atleast(111, 1) && file->get_extended_version() == 0  ) {
		uint32 dummy = 0;
		file->rdwr_long( dummy ); // Was distance_since_last_stop
		file->rdwr_long( dummy ); // Was sum_speed_limit
	}


	if(  file->is_version_atleast(111, 2) && file->get_extended_version() == 0  ) {
		// Was maxspeed_average_count
		uint32 dummy = 0;
		file->rdwr_long(dummy);
	}

	if(  file->is_version_atleast(111, 2) && file->get_extended_version() >= 10  ) {
		file->rdwr_short(last_stop_id);
		v.rdwr(file);
	}

	if(  file->is_version_atleast(111, 3)  ) {
		file->rdwr_short( next_stop_index );
		file->rdwr_short( next_reservation_index );
	}

	if(file->get_extended_version() >= 12)
	{
		file->rdwr_bool(needs_full_route_flush);
	}

	if(file->get_extended_version() >= 12)
	{
		bool ic = is_choosing;
		file->rdwr_bool(ic);
		is_choosing = ic;

		file->rdwr_long(max_signal_speed);
		last_signal_pos.rdwr(file);

		if(file->get_extended_revision() >= 8 || file->get_extended_version() >= 13)
		{
			// This allows for compatibility with saves from the reserving-through branch
			uint8 has_reserved = 0;
			file->rdwr_byte(has_reserved);
		}
	}

	if (file->is_version_ex_atleast(13, 5))
	{
		bool lswd = last_stop_was_depot;
		file->rdwr_bool(lswd);
		last_stop_was_depot = lswd;
	}

	if (file->get_extended_version() >= 15)
	{
		file->rdwr_short(conditions_bitfield);
	}

	if (file->is_version_ex_atleast(14, 6))
	{
		checked_tile_this_step.rdwr(file);
	}
	if (file->is_version_ex_less(14, 64)) {
		owner->book_convoy_distance(financial_history[0][CONVOI_DISTANCE], front()->get_desc()->get_waytype(), vehicle_count);
	}

	if (file->get_extended_version() >= 15)
	{
		file->rdwr_longlong(last_salary_point_ticks);
	}
	else if(file->is_loading())
	{
		last_salary_point_ticks = welt->get_ticks();
	}

	if (file->is_version_ex_atleast(15, 13))
	{
		rdwr_convoihandle_t(file, recombination_approach_partner);
		file->rdwr_bool(recombination_approach_is_mover);
	}

	if (file->is_version_ex_atleast(15, 22))
	{
		uint8 conditional_depot = (conditional_depot_present ? 1 : 0)
			| (conditional_depot_decided ? 2 : 0)
			| (conditional_depot_visit ? 4 : 0);
		file->rdwr_byte(conditional_depot);
		if (file->is_loading())
		{
			conditional_depot_present = (conditional_depot & 1) != 0;
			conditional_depot_decided = (conditional_depot & 2) != 0;
			conditional_depot_visit = (conditional_depot & 4) != 0;
		}
	}
	else if (file->is_loading())
	{
		conditional_depot_present = false;
		conditional_depot_decided = false;
		conditional_depot_visit = false;
	}

	// The release order was added with the Fleet Management replacement
	// fields at Extended save revision 34. A revision-30 to 33 save does not
	// contain it; reading it shifts every following convoy field.
	if (file->is_version_ex_atleast(15, 34))
	{
		release_depot.rdwr(file);
		file->rdwr_short(release_line_id);
		file->rdwr_bool(release_pending);
	}
	else if (file->is_loading())
	{
		clear_release_order();
	}

	// This must come *after* all the loading/saving.
	if(  file->is_loading()  ) {
		recalc_catg_index();
		calc_classes_carried();
	}

	if (akt_speed < 0)
	{
		set_akt_speed(0);
	}
}


void convoi_t::show_info()
{
	if(  in_depot()  ) {
		// Knightly : if ownership matches, we can try to open the depot dialog
		if(  get_owner()==welt->get_active_player()  ) {
			grund_t *const ground = welt->lookup( get_home_depot() );
			if(  ground  ) {
				depot_t *const depot = ground->get_depot();
				if(  depot  ) {
					depot->show_info();
					// try to activate this particular convoy in the depot
					depot_frame_t *const frame = dynamic_cast<depot_frame_t *>( win_get_magic( (ptrdiff_t)depot ) );
					if(  frame  ) {
						frame->activate_convoi(self);
					}
				}
			}
		}
	}
	else {
		if(  env_t::verbose_debug >= log_t::LEVEL_ERROR  ) {
			dump();
		}
		create_win( new convoi_info_t(self), w_info, magic_convoi_info+self.get_id() );
	}
}

void convoi_t::show_detail()
{
	create_win( new convoi_detail_t(self), w_info, magic_convoi_detail+self.get_id() );
}

#if 0
void convoi_t::info(cbuffer_t & buf) const
{
	const vehicle_t* v = front();
	if (v != NULL) {
		char tmp[128];

		buf.printf("\n %d/%dkm/h (", speed_to_kmh(min_top_speed), v->get_desc()->get_topspeed());
		buf.append_money(get_running_cost(welt) / 100.0F, "/km)\n");

		buf.printf(" %s: %ikW\n", translator::translate("Leistung"), sum_power );

		buf.printf(" %s: %ld (%ld) t\n", translator::translate("Gewicht"), (long)sum_weight, (long)(sum_gesamtweight - sum_weight));

		buf.printf(" %s: ", translator::translate("Gewinn")  );

		money_to_string( tmp, (double)jahresgewinn );
		buf.append(tmp);
		buf.append("\n");
	}
}
#endif


void convoi_t::force_update_fare_related_dialogs()
{
	// info
	convoi_info_t *info = dynamic_cast<convoi_info_t*>(win_get_magic(magic_convoi_info + self.get_id()));
	if (info) {
		info->update_cargo_info();
	}

	// detail
	//convoi_detail_t *detail = dynamic_cast<convoi_detail_t*>(win_get_magic(magic_convoi_detail + self.get_id()));
	//if (detail) {
	//	detail->update_cargo_info();
	//}

	return;
}


void convoi_t::open_schedule_window( bool show )
{
	DBG_MESSAGE("convoi_t::open_schedule_window()","Id = %hu, State = %d, Lock = %d", self.get_id(), (int)state, wait_lock);

	// manipulation of schedule not allowed while:
	// - just starting
	// - a line update is pending
	// - the convoy is in the process of finding a route (multi-threaded)
	if (is_locked()  ||  line_update_pending.is_bound()) {
		if (show) {
			create_win( new news_img("Not allowed!\nThe convoi's schedule can\nnot be changed currently.\nTry again later!"), w_time_delete, magic_none );
		}
		return;
	}

	set_akt_speed(0); // stop the train ...
	if(state!=INITIAL) {
		set_state(EDIT_SCHEDULE);
	}
	wait_lock = 25000;
	alte_direction = front()->get_direction();

	// Added by : Knightly
	// Purpose  : To keep a copy of the original schedule before opening schedule window
	if (schedule)
	{
		old_schedule = schedule->copy();
	} else {
		schedule = create_schedule();
	}
	if(  show  ) {
		// Open schedule dialog
		create_win( new schedule_gui_t(schedule,get_owner(),self), w_info, (ptrdiff_t)schedule );
		// TODO: what happens if no client opens the window??
	}
	schedule->start_editing();
}


bool convoi_t::check_validity()
{
	bool ok = vehicle_count == 0  ||  front()->get_desc()->can_follow(NULL, front()->is_reversed());
	unsigned i;

	const vehicle_t* pred = front();
	for(i = 1; ok && i < vehicle_count; i++) {
		const vehicle_t* v = vehicle[i];
		ok = pred->get_desc()->can_couple(v->get_desc(), pred->is_reversed(), v->is_reversed(), true);
		pred = v;
	}
	if(ok) {
		ok = pred->get_desc()->can_lead(NULL, pred->is_reversed());
	}

	return ok;
}

bool convoi_t::is_unpowered()
{
	return get_sum_power() == 0 || calc_max_speed(get_weight_summary()) == 0;
}


/**
 * Kontrolliert Be- und Entladen
 *
 * minimum_loading is now stored in the object (not returned)
 */
void convoi_t::laden() //"load" (Babelfish)
{
	// Calculate average speed and journey time
	// @author: jamespetts

	halthandle_t halt = haltestelle_t::get_halt(schedule->get_current_entry().pos, owner);
	halthandle_t this_halt = haltestelle_t::get_halt(get_pos(), owner);

	if(!this_halt.is_bound())
	{
		suche_neue_route();
		dbg->warning("void convoi_t::laden()", "%s trying to load at %s when not at a halt; rerouting", get_name(), halt.is_bound() ? halt->get_name() : "none");
		return;
	}

	// The calculation of the journey distance does not need to use normalised halt locations for comparison, so
	// a more accurate distance can be used. Query whether the formula from halt_detail.cc should be used here instead
	// (That formula has the effect of finding the distance between the nearest points of two halts).

	departure_point_t departure(schedule->get_current_stop(), reverse_schedule);
	const koord3d pos3d = front()->get_pos();
	koord pos;
	halthandle_t new_halt = haltestelle_t::get_halt(pos3d, front()->get_owner());
	if(new_halt.is_bound() || !halt.is_bound())
	{
		pos = pos3d.get_2d();
		if(halt != new_halt)
		{
			halt = new_halt;
		}
	}
	else
	{
		pos = halt->get_basis_pos();
	}

	const uint32 journey_distance = shortest_distance(front()->get_pos().get_2d(), front()->last_stop_pos.get_2d());
	const uint16 this_halt_id = halt.get_id();

	// last_stop_pos will be set to get_pos().get_2d() in hat_gehalten (called from inside halt->request_loading later)
	// so code inside if will be executed once. At arrival time.
	minivec_tpl<uint8> departure_entries_to_remove(schedule->get_count());

	book_fuel_consumption();

	// Update journey times.
	// loading in other states such as WAITING_FOR_CLEARANCE and REVERSING are non-scheduled and should be excluded.
	// perhaps the state == LOADING check could be replaced by a parameter.
	if(journey_distance > 0 && state == LOADING)
	{
		arrival_time = welt->get_ticks();
		inthashtable_tpl<uint16, sint64, N_BAGS_SMALL> best_times_in_schedule; // Key: halt ID; value: departure time.
		for(auto iter : departures)
		{
			const sint64 journey_time_ticks = arrival_time - iter.value.departure_time;
			if(iter.key.entry > schedule->get_count() - 1)
			{
				// For some reason, the schedule has been changed but the departures have not been cleared.
				// Abort this operation, or else it will crash on the next line, and clear departuers.
				departures.clear();
				break;
			}
			const koord3d halt_position = schedule->entries.get_element(iter.key.entry).pos;
			const halthandle_t departure_halt = haltestelle_t::get_halt(halt_position, front()->get_owner());
			if(departure_halt.is_bound())
			{
				if(best_times_in_schedule.is_contained(departure_halt.get_id()))
				{
					// There is more than one departure from this stop to here. Check which is the fastest.
					const sint64 other_journey_time_ticks = arrival_time - best_times_in_schedule.get(departure_halt.get_id());
					if(departures_already_booked.get(id_pair(departure_halt.get_id(), this_halt_id)) != iter.value.departure_time)
					{
						if(journey_time_ticks < other_journey_time_ticks)
						{
							best_times_in_schedule.set(departure_halt.get_id(), iter.value.departure_time);
						}
					}
					else
					{
						// If the best departure is already booked, do not allow lesser departures to be registered.
						best_times_in_schedule.remove(departure_halt.get_id());
					}
				}
				else if((departures_already_booked.get(id_pair(departure_halt.get_id(), this_halt_id)) < iter.value.departure_time))
				{
					best_times_in_schedule.put(departure_halt.get_id(), iter.value.departure_time);
				}
			}
		}

		uint8 schedule_entry = schedule->get_current_stop();
		bool rev_rev = !reverse_schedule;
		// decrement(see negation of reverse_schedule) index until previous halt
		schedule->increment_index_until_next_halt(front()->get_owner(), &schedule_entry, &rev_rev);
		departure_point_t this_departure(schedule_entry, reverse_schedule);
		sint64 latest_journey_time;
		const bool departure_missing = !departures.is_contained(this_departure);
		const sint32 journey_distance_meters = journey_distance * welt->get_settings().get_meters_per_tile();
		if(departure_missing)
		{
			//Fall back to ultimate backup: half maximum speed.
			const sint32 assumed_average_speed = speed_to_kmh(get_min_top_speed()) * 5; // (Equivalent to / 2 * 10)
			latest_journey_time = (journey_distance_meters * 6) / assumed_average_speed;
		}
		else
		{
			latest_journey_time = welt->ticks_to_tenths_of_minutes(arrival_time - departures.get(this_departure).departure_time);
		}
		if(latest_journey_time <= 0)
		{
			// Necessary to prevent divisions by zero.
			// This code should never be reached.
			dbg->warning("void convoi_t::laden()", "Journey time is %i for %s.", latest_journey_time, get_name());
			latest_journey_time = 1;
		}

		if(journey_times_between_schedule_points.is_contained(this_departure))
		{
			// The autoreduce function has the effect of making older timings less and less significant to this figure.
			journey_times_between_schedule_points.access(this_departure)->add_autoreduce((uint16)latest_journey_time, timings_reduction_point);
		}
		else
		{
			average_tpl<uint16> ave;
			ave.add((uint16)latest_journey_time);
			journey_times_between_schedule_points.put(this_departure, ave);
		}
		if (!journey_times_history.is_contained(this_departure)) {
			journey_times_history.put(this_departure, times_history_data_t());
		}
		journey_times_history.access(this_departure)->put(latest_journey_time);
		if (line.is_bound()) {
			times_history_map &line_history = line->get_journey_times_history();
			if (!line_history.is_contained(this_departure)) {
				line_history.put(this_departure, times_history_data_t());
			}
			line_history.access(this_departure)->put(latest_journey_time);
		}

		const sint32 average_speed = (journey_distance_meters * 3) / ((sint32)latest_journey_time * 5);

		// For some odd reason, in some cases, laden() is called when the journey time is
		// excessively low, resulting in perverse average speeds and journey times.
		// Testing shows that this still recurs even after the enhanced point to point
		// system (April 2014).
		if(average_speed <= get_vehicle_summary().max_speed)
		{
			book(average_speed, CONVOI_AVERAGE_SPEED);

			typedef inthashtable_tpl<uint16, sint64, N_BAGS_SMALL> int_map;
			for(auto iter : best_times_in_schedule)
			{
				id_pair pair(iter.key, this_halt_id);
				const sint32 this_journey_time = (uint32)welt->ticks_to_tenths_of_minutes(arrival_time - iter.value);

				departures_already_booked.set(pair, iter.value);
				const average_tpl<uint32> *average_check = average_journey_times.access(pair);
				if(!average_check)
				{
					average_tpl<uint32> average_new;
					average_new.add(this_journey_time);
					average_journey_times.put(pair, average_new);
				}
				else
				{
					average_journey_times.access(pair)->add_autoreduce(this_journey_time, timings_reduction_point);
				}
				if(line.is_bound())
				{
					const average_tpl<uint32> *average = get_average_journey_times().access(pair);
					if(!average)
					{
						average_tpl<uint32> average_new;
						average_new.add(this_journey_time);
						get_average_journey_times().put(pair, average_new);
					}
					else
					{
						get_average_journey_times().access(pair)->add_autoreduce(this_journey_time, timings_reduction_point);
					}
				}
			}
		}


		// Available Seat-Kilometers
		// This is used to find the Load Factor
		for (uint8 i = 0; i < vehicle_count; i++) {
			vehicle_t* v = vehicle[i];
			if (v->has_through_departures()) {
				// The through record measures the distance from its boarding
				// stop, exactly like a departure record.
				v->advance_through_departures(journey_distance);
			}
			if (v->get_cargo_type() == goods_manager_t::passengers) {
				book( v->get_cargo_max() * journey_distance_meters/100, CONVOI_CAPACITY );
			}
			else if (line.is_bound() && v->get_cargo_type() && v->get_cargo_type() != goods_manager_t::mail)
			{
				// Freight capacity distance, in the same units as
				// LINE_PAYLOAD_DISTANCE: capacity units * kg per unit * metres.
				// Mail is excluded because it has its own statistics.
				const sint64 goods_capacity = (sint64)v->get_cargo_max()
					* (sint64)v->get_cargo_type()->get_weight_per_unit()
					* (sint64)journey_distance_meters / 100000;
				line->book(goods_capacity, LINE_GOODS_CAPACITY);
			}
		}

		// Point-to-point journey time across a consist recombination.
		// A through record starts at the halt where its vehicle boarded, which
		// need not be on this convoy's schedule, so the schedule-based booking
		// above cannot represent it. The pair uses the halt at the convoy's
		// current position, not the halt at the scheduled entry's position.
		// Only a line-bound convoy records the time, into its line's table; a
		// lineless convoy's own table is not written. The path explorer reads a
		// line's pair times from that table for every convoy of the line
		// (path_explorer_t::compartment_t::get_recorded_pair_time).
		if(line.is_bound())
		{
			// Several vehicles can carry a record from the same boarding halt;
			// one arrival must contribute one sample per pair.
			vector_tpl<uint16> recorded_boarding_halts;
			for(uint8 i = 0; i < vehicle_count; i++)
			{
				const through_departures_t *const through = vehicle[i]->get_through_departures();
				if(through == NULL)
				{
					continue;
				}
				for(const through_departure_t &record : *through)
				{
					if(!record.history_known
						|| record.departure.departure_time == 0
						|| record.halt_id == this_halt_id
						|| recorded_boarding_halts.is_contained(record.halt_id))
					{
						continue;
					}
					const sint64 journey_time_ticks = arrival_time - record.departure.departure_time;
					if(journey_time_ticks <= 0)
					{
						continue;
					}
					halthandle_t boarding_halt;
					boarding_halt.set_id(record.halt_id);
					if(!boarding_halt.is_bound())
					{
						continue;
					}
					const uint32 this_journey_time = (uint32)welt->ticks_to_tenths_of_minutes(journey_time_ticks);
					if(this_journey_time == 0)
					{
						// A journey shorter than a tenth of a minute would store
						// a zero time, which the path explorer treats as absent.
						continue;
					}
					recorded_boarding_halts.append(record.halt_id);
					const id_pair pair(record.halt_id, this_halt_id);
					average_tpl<uint32> *const average = line->get_average_journey_times().access(pair);
					if(average == NULL)
					{
						average_tpl<uint32> average_new;
						average_new.add(this_journey_time);
						line->get_average_journey_times().put(pair, average_new);
					}
					else
					{
						average->add_autoreduce(this_journey_time, timings_reduction_point);
					}
				}
			}
		}

		// Recalculate comfort
		// This is an average of comfort for all classes,
		// weighted by capacity.

		// TODO: Consider whether to have separate graphs for different classes of comfort.

		// The chart stores seconds, so convert the tenths of minutes.
		const sint64 comfortable_seconds = (sint64)get_mean_maximum_comfortable_journey() * 6;
		const sint64 tolerable_seconds = (sint64)get_mean_maximum_tolerable_journey() * 6;

		if (comfortable_seconds != 0)
		{
			book(comfortable_seconds, CONVOI_COMFORT);
		}
		if (tolerable_seconds != 0)
		{
			book(tolerable_seconds, CONVOI_MAXIMUM_TOLERABLE_JOURNEY);
		}

		for(auto& iter : departures)
		{
			// Accumulate distance since each previous stop on the schedule
			iter.value.add_overall_distance(journey_distance);
		}

		if(state == EDIT_SCHEDULE)
		{
			return;
		}
	}

	if(halt.is_bound())
	{
		//const player_t* owner = halt->get_owner();
		const grund_t* gr = welt->lookup(schedule->get_current_entry().pos);
		const weg_t *w = gr ? gr->get_weg(schedule->get_waytype()) : NULL;
		bool tram_stop_public = false;
		if(schedule->get_waytype() == tram_wt)
		{
			const grund_t* gr = welt->lookup(schedule->get_current_entry().pos);
			const weg_t *street = gr ? gr->get_weg(road_wt) : NULL;
			if(street && (street->get_owner() == get_owner() || street->get_owner() == NULL || street->get_owner()->allows_access_to(get_owner()->get_player_nr())))
			{
				tram_stop_public = true;
			}
		}
		const player_t *player = w ? w->get_owner() : NULL;
		if(halt->check_access(get_owner()) || (w && player == NULL) || (w && player->allows_access_to(get_owner()->get_player_nr())) || tram_stop_public)
		{
			// loading/unloading ...
			// NOTE: Revenue is calculated here.
			halt->request_loading(self);
		}
	}
	else
	{
		// If there is no halt here, nothing will call request loading and the state can never be changed.
		set_state(CAN_START);
	}

	if(wait_lock == 0)
	{
		wait_lock = WTT_LOADING;
	}

	// Replenishment runs alongside loading: the stop lasts at least the
	// limiting replenishment time, and the ordinary loading rules still apply.
	// Simplified maintenance replenishes at arrival and has no replenishment
	// dwell; schedule feasibility is checked when the schedule is committed.
	// Do not start another dwell immediately after a completed replenishment:
	// when a stale or defective gap still exceeds the range, the consist
	// departs rather than replenishing forever.
	if (state == LOADING
		&& !welt->get_settings().get_simplified_maintenance()
		&& needs_replenishment_here()
		&& !all_ranged_vehicles_replenished())
	{
		const uint32 replenishment_seconds = get_limiting_replenishment_time();
		if (replenishment_seconds > 0)
		{
			set_state(REPLENISHING);
			const sint64 replenishment_ticks = welt->get_seconds_to_ticks(replenishment_seconds);
			wait_lock = max(wait_lock, (sint32)min(replenishment_ticks, (sint64)SINT32_MAX_VALUE));
		}
	}
}

static bool schedule_serves_packet_from(const schedule_t *schedule, uint8 start_entry, bool reverse, const player_t *owner, const ware_t &w, halthandle_t *continuation = nullptr)
{
	if (!schedule || schedule->get_count() == 0 || start_entry >= schedule->get_count())
	{
		return false;
	}

	const halthandle_t next_transfer = w.get_zwischenziel();
	const halthandle_t destination = w.get_ziel();
	const halthandle_t start_halt = haltestelle_t::get_halt(schedule->entries[start_entry].pos, owner);
	uint8 index = start_entry;
	const int count = schedule->is_mirrored() ? schedule->get_count() * 2 : schedule->get_count();
	for (int i = 0; i < count; i++)
	{
		schedule->increment_index(&index, &reverse);
		if (index == start_entry)
		{
			break;
		}
		const halthandle_t schedule_halt = haltestelle_t::get_halt(schedule->entries[index].pos, owner);
		if (start_halt.is_bound() && schedule_halt == start_halt)
		{
			// Returning to the collection stop is not a continuation.
			break;
		}
		if (schedule_halt.is_bound()
			&& (schedule_halt == next_transfer || schedule_halt == destination)
			&& schedule_halt->is_enabled(w.get_desc()->get_catg_index()))
		{
			if (continuation)
			{
				*continuation = schedule_halt;
			}
			return true;
		}
	}
	return false;
}


// True when every packet aboard the vehicle is served by the context's
// schedule from the context's entry, or is delivered at the context's stop.
// A vehicle that fails this test must not be placed in that portion.
bool convoi_t::vehicle_cargo_is_served_by(const vehicle_t *v, const cargo_service_context_t &context)
{
	if (!v || !context.schedule)
	{
		return true;
	}
	for (uint8 c = 0; c < v->get_number_of_classes(); c++)
	{
		for (const ware_t &w : v->get_cargo(c))
		{
			if (w.get_ziel() == context.halt || w.get_zwischenziel() == context.halt)
			{
				continue;
			}
			if (!schedule_serves_packet_from(context.schedule, context.entry, context.reverse, context.owner, w))
			{
				return false;
			}
		}
	}
	return true;
}


bool convoi_t::repair_packet_route(ware_t &w, halthandle_t stop) const
{
	if (!schedule || !stop.is_bound())
	{
		return false;
	}
	if (w.get_ziel() == stop)
	{
		return true;
	}

	// A stale next transfer at the collection stop must be replaced before
	// unloading. If the destination is the next matching scheduled stop, use it
	// directly; the packet otherwise retains its planned next transfer.
	halthandle_t continuation;
	if (schedule_serves_packet_from(schedule, schedule->get_current_stop(), reverse_schedule, owner, w, &continuation))
	{
		if (continuation.is_bound() && w.get_zwischenziel() != continuation)
		{
			w.set_zwischenziel(continuation);
		}
		return true;
	}
	return false;
}


bool convoi_t::serves_packet_from_stop(const ware_t &w, halthandle_t stop) const
{
	ware_t copy = w;
	return repair_packet_route(copy, stop);
}


bool convoi_t::vehicle_cargo_is_served(const vehicle_t *v, halthandle_t halt) const
{
	if (!v || !halt.is_bound())
	{
		return true;
	}
	for (uint8 c = 0; c < v->get_number_of_classes(); c++)
	{
		for (const ware_t &w : v->get_cargo(c))
		{
			if (!serves_packet_from_stop(w, halt))
			{
				return false;
			}
		}
	}
	return true;
}


bool convoi_t::uses_passenger_system(const goods_desc_t *goods) const
{
	if (goods == goods_manager_t::passengers)
	{
		return true;
	}
	if (goods == goods_manager_t::mail)
	{
		return get_catering_level(goods_manager_t::INDEX_MAIL) > 0;
	}
	return false;
}


halthandle_t convoi_t::packet_requirement(const ware_t &w)
{
	return w.get_zwischenziel().is_bound() ? w.get_zwischenziel() : w.get_ziel();
}


bool convoi_t::recombination_between(halthandle_t requirement) const
{
	if (!schedule || !requirement.is_bound() || schedule->get_count() == 0)
	{
		return false;
	}

	const halthandle_t current_halt = haltestelle_t::get_halt(schedule->get_current_entry().pos, owner);
	uint8 index = schedule->get_current_stop();
	bool reverse = reverse_schedule;
	const int count = schedule->is_mirrored() ? schedule->get_count() * 2 : schedule->get_count();
	for (int i = 0; i < count; i++)
	{
		schedule->increment_index(&index, &reverse);
		if (index == schedule->get_current_stop())
		{
			break;
		}
		const schedule_entry_t &entry = schedule->entries[index];
		const halthandle_t entry_halt = haltestelle_t::get_halt(entry.pos, owner);
		if (entry_halt == requirement)
		{
			// The packet leaves the convoy here, before any later operation.
			return false;
		}
		if (i > 0 && current_halt.is_bound() && entry_halt == current_halt)
		{
			// The convoy returns to this stop first; the packet would not be
			// carried past that return.
			break;
		}
		if (schedule->entry_has_consist_order(entry.unique_entry_id)
			|| entry.is_flag_set(schedule_entry_t::couple)
			|| entry.is_flag_set(schedule_entry_t::uncouple))
		{
			return true;
		}
	}
	return false;
}


bool convoi_t::has_committed_portion(const vehicle_t *v) const
{
	if (!recombination_plan.valid || !v || v->get_convoi() != this)
	{
		return false;
	}
	vehicle_t *const vehicle = const_cast<vehicle_t*>(v);
	return recombination_plan.retained.is_contained(vehicle) || recombination_plan.split.is_contained(vehicle);
}


bool convoi_t::portion_serves_packet(const vehicle_t *v, const ware_t &w, halthandle_t halt) const
{
	if (recombination_plan.valid && v && v->get_convoi() == this)
	{
		vehicle_t *const vehicle = const_cast<vehicle_t*>(v);
		if (recombination_plan.retained.is_contained(vehicle))
		{
			return serves_packet_from_stop(w, halt);
		}
		if (recombination_plan.split.is_contained(vehicle))
		{
			schedule_t *const target_schedule = recombination_plan.target_line.is_bound()
				? recombination_plan.target_line->get_schedule()
				: (recombination_plan.target_convoy.is_bound() ? recombination_plan.target_convoy->get_schedule() : nullptr);
			if (!target_schedule)
			{
				return false;
			}
			const uint8 target_entry = target_schedule->get_entry_from_unique_id(recombination_plan.target_unique_id);
			if (target_entry == 255)
			{
				return false;
			}
			return schedule_serves_packet_from(target_schedule, target_entry, recombination_plan.target_reversed, owner, w);
		}
		// A vehicle assigned to the loose group has no serving portion.
		return false;
	}
	return serves_packet_from_stop(w, halt);
}


bool convoi_t::get_committed_serving_schedule(const vehicle_t *v, const schedule_t *&cargo_schedule, uint8 &cargo_entry, bool &cargo_reverse, halthandle_t &cargo_start_halt) const
{
	if (!recombination_plan.valid || !v || v->get_convoi() != this)
	{
		return false;
	}
	schedule_t *const target_schedule = recombination_plan.target_line.is_bound()
		? recombination_plan.target_line->get_schedule()
		: (recombination_plan.target_convoy.is_bound() ? recombination_plan.target_convoy->get_schedule() : nullptr);
	if (!target_schedule || !recombination_plan.split.is_contained(const_cast<vehicle_t*>(v)))
	{
		return false;
	}
	const uint8 target_entry = target_schedule->get_entry_from_unique_id(recombination_plan.target_unique_id);
	if (target_entry == 255)
	{
		return false;
	}
	cargo_schedule = target_schedule;
	cargo_entry = target_entry;
	cargo_reverse = recombination_plan.target_reversed;
	cargo_start_halt = haltestelle_t::get_halt(target_schedule->entries[target_entry].pos, owner);
	return true;
}


void convoi_t::ensure_recombination_plan(halthandle_t halt)
{
	if (!halt.is_bound() || !schedule || schedule->get_count() == 0)
	{
		recombination_plan.valid = false;
		recombination_plan.checked = false;
		return;
	}

	const uint16 current_unique_id = schedule->get_current_entry().unique_entry_id;
	if (recombination_plan.checked
		&& recombination_plan.halt_id == halt.get_id()
		&& recombination_plan.source_unique_id == current_unique_id)
	{
		return;
	}

	recombination_plan = recombination_plan_t();
	recombination_plan.checked = true;
	recombination_plan.halt_id = halt.get_id();
	recombination_plan.source_unique_id = current_unique_id;

	// A formation is committed only when the next recombination entry is a
	// division whose two orders can both be satisfied from the current consist.
	// Any other recombination entry first, or an order that needs the laid-over
	// pool, makes the formation depend on that operation.
	uint8 index = schedule->get_current_stop();
	bool reverse = reverse_schedule;
	const int count = schedule->is_mirrored() ? schedule->get_count() * 2 : schedule->get_count();
	const schedule_entry_t *division = nullptr;
	for (int i = 0; i < count; i++)
	{
		schedule->increment_index(&index, &reverse);
		if (index == schedule->get_current_stop())
		{
			break;
		}
		const schedule_entry_t &entry = schedule->entries[index];
		const halthandle_t entry_halt = haltestelle_t::get_halt(entry.pos, owner);
		if (i > 0 && entry_halt == halt)
		{
			break;
		}
		const bool has_order = schedule->entry_has_consist_order(entry.unique_entry_id);
		const bool couple = entry.is_flag_set(schedule_entry_t::couple);
		const bool uncouple = entry.is_flag_set(schedule_entry_t::uncouple);
		if (has_order || couple || uncouple)
		{
			if (uncouple && !couple && has_order && entry_halt.is_bound())
			{
				division = &entry;
			}
			break;
		}
	}
	if (!division)
	{
		return;
	}

	uncouple_target_t target;
	if (resolve_uncouple_target(*division, haltestelle_t::get_halt(division->pos, owner), target))
	{
		build_recombination_plan(*division, target);
	}
}


void convoi_t::ensure_current_division_plan(halthandle_t halt)
{
	if (!halt.is_bound() || !schedule || schedule->get_count() == 0)
	{
		return;
	}
	const schedule_entry_t &entry = schedule->get_current_entry();
	if (!entry.is_flag_set(schedule_entry_t::uncouple)
		|| entry.is_flag_set(schedule_entry_t::couple)
		|| !schedule->entry_has_consist_order(entry.unique_entry_id))
	{
		return;
	}

	recombination_plan = recombination_plan_t();
	recombination_plan.checked = true;
	recombination_plan.halt_id = halt.get_id();
	recombination_plan.source_unique_id = entry.unique_entry_id;

	uncouple_target_t target;
	if (resolve_uncouple_target(entry, halt, target))
	{
		build_recombination_plan(entry, target);
	}
}


bool convoi_t::build_recombination_plan(const schedule_entry_t &division, const uncouple_target_t &target)
{
	const uint16 target_unique_id = target.schedule->get_unique_id_from_entry(target.entry_index);
	if (!target.schedule->entry_has_consist_order(target_unique_id))
	{
		return false;
	}

	const consist_order_t &source_order = schedule->get_consist_order(division.unique_entry_id);
	const consist_order_t &target_order = target.schedule->get_consist_order(target_unique_id);
	const halthandle_t division_halt = haltestelle_t::get_halt(division.pos, owner);

	cargo_service_context_t source_context;
	source_context.schedule = schedule;
	source_context.entry = schedule->get_current_stop();
	source_context.reverse = reverse_schedule;
	source_context.owner = owner;
	source_context.halt = division_halt;

	cargo_service_context_t target_context;
	target_context.schedule = target.schedule;
	target_context.entry = target.entry_index;
	target_context.reverse = division.is_flag_set(schedule_entry_t::uncouple_target_sch_is_reversed);
	target_context.owner = owner;
	target_context.halt = division_halt;
	// An optional slot can be filled from the laid-over pool at the division,
	// so the formation is not fixed by the current consist.
	for (uint32 i = 0; i < source_order.get_count(); i++)
	{
		if (source_order.get_order(i).is_optional())
		{
			return false;
		}
	}
	for (uint32 i = 0; i < target_order.get_count(); i++)
	{
		if (target_order.get_order(i).is_optional())
		{
			return false;
		}
	}

	vector_tpl<vehicle_t*> shadow;
	get_forward_consist(shadow);
	vector_tpl<vehicle_t*> available;
	for (vehicle_t *v : shadow)
	{
		available.append(v);
	}

	vector_tpl<vehicle_t*> retained;
	vector_tpl<bool> retained_reversed;
	const consist_order_process_result source_result = match_consist_order(
		source_order, available, shadow, retained, retained_reversed, &source_context);
	if (source_result != succeed && source_result != no_change_needed)
	{
		return false;
	}

	// The split-off portion can use only what the source order left behind.
	vector_tpl<vehicle_t*> remaining;
	vector_tpl<vehicle_t*> remaining_shadow;
	for (vehicle_t *v : shadow)
	{
		if (!retained.is_contained(v))
		{
			remaining.append(v);
			remaining_shadow.append(v);
		}
	}
	vector_tpl<vehicle_t*> split;
	vector_tpl<bool> split_reversed;
	const consist_order_process_result target_result = match_consist_order(
		target_order, remaining, remaining_shadow, split, split_reversed, &target_context);
	if (target_result != succeed && target_result != no_change_needed)
	{
		return false;
	}

	bool retained_powered = false;
	for (vehicle_t *v : retained)
	{
		retained_powered |= v->get_desc()->get_power() > 0;
	}
	bool split_powered = false;
	for (vehicle_t *v : split)
	{
		split_powered |= v->get_desc()->get_power() > 0;
	}
	if (!retained_powered || !split_powered)
	{
		return false;
	}

	recombination_plan.retained = retained;
	recombination_plan.retained_reversed = retained_reversed;
	recombination_plan.split = split;
	recombination_plan.split_reversed = split_reversed;
	recombination_plan.target_line = target.line;
	recombination_plan.target_convoy = target.convoy;
	recombination_plan.target_unique_id = target_unique_id;
	recombination_plan.target_reversed = division.is_flag_set(schedule_entry_t::uncouple_target_sch_is_reversed);
	recombination_plan.valid = true;
	return true;
}


uint16 convoi_t::unload_cargo_for_stop(halthandle_t halt, bool newly_loose, bool force_discharge)
{
	uint16 changed_loading_level = 0;
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		changed_loading_level += unload_individual_vehicle_at(i, halt, false, !newly_loose, newly_loose, force_discharge);
	}
	return changed_loading_level;
}


bool convoi_t::get_departure_data_for_halt(halthandle_t halt, departure_data_t &dep) const
{
	if (!schedule || !halt.is_bound())
	{
		return false;
	}

	uint8 entry = schedule->get_current_stop();
	bool rev = !reverse_schedule; // Must be negative as going through the schedule backwards: must reverse this when used.
	const int schedule_count = schedule->is_mirrored() ? schedule->get_count() * 2 : schedule->get_count();
	for (int i = 0; i < schedule_count; i++)
	{
		schedule->increment_index(&entry, &rev);
		const uint16 halt_id = haltestelle_t::get_halt(schedule->entries[entry].pos, owner).get_id();
		if (halt_id == halt.get_id())
		{
			dep = departures.get(departure_point_t(entry, !rev));
			// An empty record carries no usable history. Treat it as absent so
			// that a vehicle still at the boarding stop can start a valid
			// zero-distance through record from the packet's arrival time.
			return dep.departure_time != 0 || dep.get_overall_distance() != 0;
		}
	}
	return false;
}


void convoi_t::capture_through_departures(vehicle_t *v)
{
	if (!v || !schedule || v->get_total_cargo() == 0)
	{
		return;
	}

	for (uint8 c = 0; c < v->get_number_of_classes(); c++)
	{
		for (const ware_t &w : v->get_cargo(c))
		{
			const halthandle_t halt = w.get_last_transfer();
			if (!halt.is_bound() || v->has_through_departure_for(halt.get_id(), w.arrival_time))
			{
				continue;
			}

			departure_data_t dep;
			bool history_known = get_departure_data_for_halt(halt, dep);
			if (!history_known)
			{
				// The boarding stop is not on this convoy's schedule. A zero
				// record is valid only when the vehicle is still at that stop:
				// it has not moved since the packet boarded. Otherwise the
				// earlier distance is unknown, and a record that starts at zero
				// would undercharge once the next leg is added.
				const halthandle_t vehicle_halt = haltestelle_t::get_halt(v->get_pos(), v->get_owner());
				if (vehicle_halt == halt)
				{
					dep.departure_time = w.arrival_time;
					history_known = true;
				}
			}
			if (history_known)
			{
				v->add_through_departure(halt.get_id(), dep, true);
			}
		}
	}
}


sint64 convoi_t::calc_revenue(const ware_t& ware, const vehicle_t *v, array_tpl<sint64> & apportioned_revenues, uint8 g_class)
{
	// Cannot not charge for journey if the journey distance is more than a certain proportion of the straight line distance.
	// This eliminates the possibility of cheating by building circuitous routes, or the need to prevent that by always using
	// the straight line distance, which makes the game difficult and unrealistic.
	// If the origin has been deleted since the packet departed, then the best that we can do is guess by
	// trebling the distance to the last stop.
	uint32 max_distance;
	if(ware.get_last_transfer().is_bound())
	{
		max_distance = shortest_distance(ware.get_last_transfer()->get_basis_pos(), front()->get_pos().get_2d()) * 2;
	}
	else
	{
		max_distance = shortest_distance(front()->last_stop_pos.get_2d(), front()->get_pos().get_2d()) * 3;
	}
	// A through packet that crossed a consist recombination carries its own
	// departure record, so the boarding stop need not be on this convoy's
	// schedule. This is checked first, and avoids the timetable walk for such
	// packets. The common path has no through record and falls through to the
	// existing lookup unchanged.
	departure_data_t dep;
	bool have_departure = false;
	if (v)
	{
		const through_departures_t *const through = v->get_through_departures();
		if (through)
		{
			// A record is usable only when it describes this packet's
			// boarding. A packet that arrived at the same stop after the
			// recorded departure belongs to a later boarding and must not
			// inherit the older distance. Several records can share a halt
			// after a packet moved between vehicles, so take the earliest
			// departure that is not earlier than the packet's arrival.
			for (const through_departure_t &td : *through)
			{
				if (td.halt_id == ware.get_last_transfer().get_id()
					&& td.history_known
					&& td.departure.departure_time >= ware.arrival_time
					&& (!have_departure
						|| td.departure.departure_time < dep.departure_time
						|| (td.departure.departure_time == dep.departure_time
							&& td.departure.get_overall_distance() > dep.get_overall_distance())))
				{
					dep = td.departure;
					have_departure = true;
				}
			}
		}
	}

	// Because the "departures" hashtable now contains not halts but timetable entries, it is necessary to iterate
	// through the timetable to find the last time that this convoy called at the stop in question.
	if (!have_departure && ware.get_last_transfer().is_bound())
	{
		have_departure = get_departure_data_for_halt(ware.get_last_transfer(), dep);
	}

	uint32 travel_distance = have_departure ? dep.get_overall_distance() : 0;
	if(travel_distance == 0)
	{
		// Something went wrong, make a wild guess
		// (This can happen when the departure halt has been deleted
		// or made inaccessible to this player since departure).
		travel_distance = max_distance / 2;
	}
	const uint32 travel_distance_meters = travel_distance * welt->get_settings().get_meters_per_tile();

	const uint32 revenue_distance = min(travel_distance, max_distance);
	// First try to get the journey minutes and average speed
	// for the point to point trip.  If that fails use line average.
	// (neroden really believes we should use the minutes and speed for THIS trip.)
	// (It saves vast amounts of computational effort,
	//  and gives the player a quicker response to improved service.)
	sint64 journey_tenths = 0;
	sint64 average_speed;
	bool valid_journey_time = false;

	if(ware.get_last_transfer().is_bound())
	{
		const grund_t* gr = welt->lookup(front()->get_pos());
		if (gr)
		{
			id_pair my_ordered_pair = id_pair(ware.get_last_transfer().get_id(), gr->get_halt().get_id());
			journey_tenths = get_average_journey_times().get(my_ordered_pair).get_average();
			if (journey_tenths != 0)
			{
				// No unreasonably short journeys...
				average_speed = kmh_from_meters_and_tenths(travel_distance_meters, journey_tenths);
				if(average_speed > speed_to_kmh(get_min_top_speed()))
				{
					dbg->warning("sint64 convoi_t::calc_revenue", "Average speed (%i) for %s exceeded maximum speed (%i); falling back to overall average", average_speed, get_name(), speed_to_kmh(get_min_top_speed()));
				}
				else
				{
					// We seem to have a believable speed...
					if(average_speed == 0)
					{
						average_speed = 1;
					}
					valid_journey_time = true;
				}
			}
		}
	}

	if(!valid_journey_time)
	{
		// Fallback to the overall average speed for the line under several situations:
		// - if there are no data for point-to-point timings;
		// - if the point-to-point timings are less than 1/10 of a minute (unreasonably short)
		// - if the average speed is faster than the top speed of the convoi (absurdity)
		if(!line.is_bound())
		{
			// No line - must use convoy
			if(financial_history[1][CONVOI_AVERAGE_SPEED] == 0) {
				average_speed = financial_history[0][CONVOI_AVERAGE_SPEED];
			}
			else
			{
				average_speed = financial_history[1][CONVOI_AVERAGE_SPEED];
			}
		}
		else
		{
			if(line->get_finance_history(1, LINE_AVERAGE_SPEED) == 0) {
				average_speed = line->get_finance_history(0, LINE_AVERAGE_SPEED);
			}
			else
			{
				average_speed = line->get_finance_history(1, LINE_AVERAGE_SPEED);
			}
		}
		if(average_speed == 0)
		{
			average_speed = 1;
		}
		journey_tenths = tenths_from_meters_and_kmh(travel_distance_meters, average_speed);
	}

	sint64 starting_distance;
	if (ware.get_origin().is_bound())
	{
		sint64 distance_from_ultimate_origin
			= (sint64)shortest_distance(ware.get_origin()->get_basis_pos(), front()->get_pos().get_2d());
		starting_distance = distance_from_ultimate_origin - (sint64)revenue_distance;
		if (starting_distance < 0)
		{
			// Artifact of convoluted routing
			starting_distance = 0;
		}
	}
	else
	{
		starting_distance = 0;
	}

	const uint32 revenue_distance_meters = revenue_distance * welt->get_settings().get_meters_per_tile();
	const uint32 starting_distance_meters = starting_distance * welt->get_settings().get_meters_per_tile();

	const goods_desc_t* goods = ware.get_desc();

	sint64 fare;
	if (ware.is_passenger())
	{
		// Comfort no longer affects fares; the comfort parameter is legacy.
		const uint8 catering_level = get_catering_level(goods->get_catg_index());
		fare = goods->get_total_fare(revenue_distance_meters, starting_distance_meters, 0u, catering_level, g_class, journey_tenths);

		// add transportation measurement to statistics
		// passenger-km(x10 for precision)
		const sint64 pas_distance = ware.menge*revenue_distance_meters/100;
		book(pas_distance, convoi_t::CONVOI_PAX_DISTANCE);
		owner->book_transported(pas_distance, front()->get_waytype(), 0);
	}
	else if(ware.is_mail())
	{
		// Get our "TPO" level.
		const uint8 catering_level = get_catering_level(goods->get_catg_index());
		// Finally, get the fare.
		fare = goods->get_total_fare(revenue_distance_meters, starting_distance_meters, 0u, catering_level, g_class, journey_tenths);

		// add transportation measurement to statistics
		// kg-kilometre(x10 for precision)
		const sint64 mail_distance = ware.menge*goods->get_weight_per_unit()*revenue_distance_meters / 100;
		book(mail_distance, convoi_t::CONVOI_MAIL_DISTANCE); // in kg-km/10
		// tonne-kilometre(x10 for precision)
		owner->book_transported(mail_distance/10, front()->get_waytype(), 1);
	}
	else
	{
		// Freight ignores comfort and catering and TPO.
		// So here we can skip the complicated version for speed.
		fare = goods->get_total_fare(revenue_distance_meters, starting_distance_meters);

		// add transportation measurement to statistics
		// tonne-kilometre(x10 for precision)
		const sint64 payload_distance = ware.menge*goods->get_weight_per_unit()*revenue_distance_meters/100000;
		book(payload_distance, convoi_t::CONVOI_PAYLOAD_DISTANCE);
		owner->book_transported(payload_distance, front()->get_waytype(), 2);
	}
	// Note that fare comes out in units of 1/4096 of a simcent, for computational precision

	// Finally multiply by the number of items.
	const sint64 revenue = fare * (sint64)ware.menge;

	// Now apportion the revenue.


	uint32 total_way_distance = 0;
	for(uint8 i = 0; i < MAX_PLAYER_COUNT + 2; i ++)
	{
		if (i == MAX_PLAYER_COUNT)
		{
			// MAX_PLAYER_COUNT as an index is used for the overall distance - in a different unit.
			continue;
		}
		total_way_distance += dep.get_way_distance(i);
	}

	// The apportioned revenue array is passed in. It should be the right size already.
	// Make sure our returned array is the right size (should do nothing)
	apportioned_revenues.resize(MAX_PLAYER_COUNT);
	// It will have some accumulated revenues in it from unloading previous vehicles in the same convoi.
	for(uint8 i = 0; i < MAX_PLAYER_COUNT; i ++)
	{
		if(owner->get_player_nr() == i)
		{
			// Never apportion revenue to the convoy-owning player
			// Revenues from unowned ways/public toll free ways
			// are also discounted, but these are MAX_PLAYER_COUNT + 1,
			// so they are not reached in this FOR loop.
			continue;
		}
		// Now, if the player's tracks were actually used, apportion revenue
		uint32 player_way_distance = dep.get_way_distance(i);
		if(player_way_distance > 0)
		{
			// We allocate even for players who may not exist; we'll check before paying them.
			apportioned_revenues[i] += (revenue * player_way_distance) / total_way_distance;
		}
	}

	return revenue;
}


/**
 * convoi an haltestelle anhalten
 * "Convoi stop at stop" (Google translations)
 */
void convoi_t::hat_gehalten(halthandle_t halt)
{
	call_on = false;
	// Evaluate the next conditional depot visit once per cycle, before the
	// stop decides whether to load cargo for a stop beyond that depot.
	update_conditional_depot_state();
	// Decide before loading, so that passengers for the onward journey are picked up at this stop.
	turn_at_skipped_depot();

	// Count the vehicles that stand within the halt. Recombination can change
	// the consist at this stop, so the count is taken again afterwards.
	auto count_vehicles_loading = [&]() -> uint16
	{
		if (vehicle[0]->get_desc()->get_waytype() == water_wt)
		{
			// harbour has any size
			return vehicle_count;
		}
		if (vehicle_count == 1 && CARUNITS_PER_TILE >= vehicle[0]->get_desc()->get_length())
		{
			// one vehicle, which fits into one tile
			return 1;
		}
		// difference between actual station length and vehicle lengths
		uint16 count = 0;
		grund_t *station_gr = welt->lookup(front()->get_pos());
		sint16 station_length = -vehicle[0]->get_desc()->get_length();
		// iterate through tiles in straight line and look for station
		koord zv = koord(ribi_t::backward(front()->get_direction()));
		koord3d pos = front()->get_pos();
		// start on bridge?
		pos.z += station_gr->get_weg_yoff() / TILE_HEIGHT_STEP;
		do
		{
			// advance one station tile
			station_length += CARUNITS_PER_TILE;

			while (station_length >= 0)
			{
				count++;
				if (count < vehicle_count)
				{
					station_length -= vehicle[count]->get_desc()->get_length();
				}
				else
				{
					// all vehicles fit into station
					return count;
				}
			}

			// search for next station tile
			pos += zv;
			station_gr = welt->lookup(pos);
			if (station_gr == NULL)
			{
				station_gr = welt->lookup(pos - koord3d(0, 0, 1));
				if (station_gr == NULL)
				{
					station_gr = welt->lookup(pos - koord3d(0, 0, 2));
				}
				if (station_gr && (pos.z != station_gr->get_hoehe() + station_gr->get_weg_yoff() / TILE_HEIGHT_STEP))
				{
					// not end/start of bridge
					break;
				}
			}

		} while (station_gr && station_gr->get_halt() == halt);
		// finished
		return count;
	};
	uint16 vehicles_loading = count_vehicles_loading();

	if (is_maintenance_urgently_needed())
	{
		set_no_load(true);
	}

	const uint16 old_last_stop_id = last_stop_id;
	last_stop_id = halt.get_id();
	const bool first_run = old_last_stop_id != last_stop_id;

	if (first_run && halt.is_bound())
	{
		// Loose stock that has stood at a replenishment point for its vehicle
		// replenishment duration is fresh before this stop's order is matched.
		// The elapsed time and the duration are existing saved data; see
		// haltestelle_t::refresh_loose_stock_replenishment().
		halt->refresh_loose_stock_replenishment();
	}

	if (first_run && welt->get_settings().get_simplified_maintenance() && has_limited_range())
	{
		// Simplified maintenance treats every stop as a replenishment point:
		// reset the per-mode range counters and load the fuel for the next leg
		// without a dwell or a depot visit. schedule_t::is_replenishment_point()
		// excludes depots in this mode, so the next leg ends at the next halt.
		complete_replenishment();
	}

	if (first_run
		&& halt.is_bound()
		&& schedule->get_current_entry().is_flag_set(schedule_entry_t::disassemble))
	{
		// The schedule entry that carries schedule_entry_t::disassemble
		// splits this Consist into loose stock at this stop and destroys the
		// emptied Consist. Nothing below may run for it: the Consist is gone
		// once disassemble_at_stop() returns.
		disassemble_at_stop(halt);
		return;
	}

	halt->update_alternative_seats(self);
	// only load vehicles in station

	// Save the old stop position; don't load/unload again if we don't move.
	const koord3d old_last_stop_pos = front()->last_stop_pos;

	uint16 changed_loading_level = 0;
	uint32 collected_vehicle_loading_credit = 0;
	uint32 number_loadable_vehicles = vehicle_count; // Will be shortened for short platform


	// We only unload & load vehicles which are within the station.
	// To fix: this creates undesired behavior for long trains, because the
	// cars in the back will not load/unload in "short" platforms.
	//
	// Proposed fix: load passengers from back of the train to the front,
	// selectively delaying loading passengers destined for "short" platforms
	// in order to get them into the cars in the front of the station.  Just like
	// real conductors do.
	//
	// Query: this makes sense only for passenger carriages with gangways.
	// Is it really sensible to implement this for all vehicles, including
	// older passenger carriages without gangways, mail carriages and goods
	// trucks, where passing through the train is not possible?
	//
	//
	// This will require tracking platform length in the schedule object.
	// --neroden

	// First, unload vehicles.

	const bool will_layover = first_run && get_schedule()->get_current_entry().is_flag_set(schedule_entry_t::lay_over) && halt->can_lay_over();
	const schedule_entry_t &arrival_entry = schedule->get_current_entry();
	if (first_run)
	{
		// A formation plan is valid for one loading pass. A schedule or order
		// edit between stops invalidates it.
		recombination_plan.checked = false;
		recombination_plan.valid = false;
	}
	const bool recombination_pending = first_run
		&& (schedule->entry_has_consist_order(arrival_entry.unique_entry_id)
			|| arrival_entry.is_flag_set(schedule_entry_t::couple)
			|| arrival_entry.is_flag_set(schedule_entry_t::uncouple));
	const bool defer_recombination_unload = recombination_pending && !will_layover
		&& !arrival_entry.is_flag_set(schedule_entry_t::pick_up_only)
		&& !arrival_entry.is_flag_set(schedule_entry_t::discharge_payload);

	// Empty the convoy at the last stop before a depot that it will visit.
	// This is the safety net for cargo loaded before the early decision was
	// made, or for a later conditional depot that the two-bit state does not
	// track.
	const bool force_discharge = get_conditional_depot_visit() && is_last_halt_before_depot();

	if (!schedule->get_current_entry().is_flag_set(schedule_entry_t::pick_up_only))
	{
		for (int i = 0; i < vehicles_loading; i++)
		{
			vehicle_t* v = vehicle[i];

			// Reset last_stop_pos for all vehicles.
			koord3d pos = v->get_pos();
			if (haltestelle_t::get_halt(pos, v->get_owner()).is_bound())
			{
				v->last_stop_pos = pos;
			}
			else
			{
				v->last_stop_pos = halt->get_basis_pos3d();
			}
			// hat_gehalten can be called when the convoy hasn't moved... at all.
			// We should avoid the unloading code when this happens (for speed).
			if (old_last_stop_pos != front()->get_pos() && !defer_recombination_unload)
			{
				changed_loading_level += unload_individual_vehicle_at(i, halt, will_layover, false, false, force_discharge);
			}
		}
	}

	if (will_layover)
	{
		enter_layover(halt);
	}

	const schedule_entry_t &current_entry = schedule->get_current_entry();
	if (recombination_pending)
	{
		process_recombination_at_stop(halt, true);
		// A collected or coupled vehicle joins the consist at this stop, so
		// the loading pass below must include it on this arrival pass.
		vehicles_loading = count_vehicles_loading();
	}
	if (defer_recombination_unload && old_last_stop_pos != front()->get_pos())
	{
		// The recombination determined which vehicles stay in a scheduled
		// consist and which wait for collection. Only now is it safe to deliver
		// cargo for this stop and apply the fallback for unservable cargo.
		changed_loading_level += unload_cargo_for_stop(halt, false, force_discharge);
	}

	if(no_load || state == LAYOVER || schedule->get_current_entry().is_flag_set(schedule_entry_t::set_down_only))
	{
		for(int i = 0; i < vehicles_loading ; i++)
		{
			vehicle_t* v = vehicle[i];
			// Do not load, but call load_cargo() to recalculate vehicle weight as there might be *un*loading happening.
			v->load_cargo(halthandle_t());
		}
	}
	else // not "no_load"
	{
		bool skip_catg[255] = {false};

		lines_loaded_t line_data;
		line_data.line = get_line();
		if(line_data.line.is_bound())
		{
			line_data.reversed = is_reversed();
			line_data.current_stop = get_schedule()->get_current_stop();

			// flag all categories that have already had all available freight loaded onto convois on this line from this halt this step
			for (auto i : halt->access_lines_loaded())
			{
				if(i.line == line_data.line  &&  i.reversed == line_data.reversed  &&  i.current_stop == line_data.current_stop)
				{
					skip_catg[i.catg_index] = true;
				}
			}
		}

		// Three passes at loading vehicles:
		// (1) without overcrowding, and only to the correct class;
		// (2) without overcrowding, but to any available lower class of accommodation; and
		// (3) with overcrowding, to any available equal or lower class of accommodation.
		for(int j = 0;  j < 3;  j++)
		{
			const bool use_lower_classes = (j >= 1);
			const bool overcrowd = (j == 2);
			for(int i = 0; i < vehicles_loading ; i++)
			{
				vehicle_t* v = vehicle[i];
				const uint8 catg_index = v->get_cargo_type()->get_catg_index();
				if(!skip_catg[catg_index])
				{
					bool skip_convois = false;
					bool skip_vehicles = false;
					sint64 earliest_cargo_arrival = -1;
					const uint16 loaded = v->load_cargo(halt, overcrowd, &skip_convois, &skip_vehicles, use_lower_classes, &earliest_cargo_arrival);
					changed_loading_level += loaded;
					if (loaded > 0 && earliest_cargo_arrival >= 0)
					{
						sint64 loose_since = 0;
						sint64 collected_at = 0;
						if (v->get_collection_credit_times(loose_since, collected_at))
						{
							// The load's share of the convoy's ordinary interpolated
							// loading time is the largest credit this load can receive.
							const uint32 normal_share = calc_current_loading_time(loaded) - calc_current_loading_time(0);
							const sint64 available_since = max(loose_since, earliest_cargo_arrival);
							const sint64 available = collected_at > available_since ? collected_at - available_since : 0;
							collected_vehicle_loading_credit += (uint32)min((sint64)normal_share, available);
						}
					}
					if((skip_convois || skip_vehicles) && !recombination_plan.valid)
					{
						// Not enough freight was available to fill vehicle, or the stop can't supply this type of cargo: don't try to load this category again from this halt onto vehicles in convois on this line this step.
						// A convoy with a committed formation asks each vehicle
						// against its own serving schedule, so one vehicle's "no
						// cargo for me" result must not stop the other vehicles
						// from being asked. The extra scans are confined to
						// convoys that are about to divide.
						if( !v->get_desc()->get_mixed_load_prohibition() ) {
							skip_catg[catg_index] = true;
						}
						if(!skip_vehicles  &&  line_data.line.is_bound())
						{
							line_data.catg_index = catg_index;
							halt->access_lines_loaded().append( line_data );
						}
					}
				}
			}
		}
	}

	if(changed_loading_level > 0)
	{
		freight_info_resort = true;
	}
	if(  changed_loading_level  ) {
		halt->recalc_status();
	}

	// any loading went on?
	calc_loading();
	loading_limit = schedule->get_current_entry().minimum_loading; // minimum_loading = max. load.
	const bool wait_for_time = schedule->get_current_entry().is_flag_set(schedule_entry_t::wait_for_time);
	highest_axle_load = calc_highest_axle_load(); // Bernd Gabriel, Mar 10, 2010: was missing.
	if(  old_last_stop_pos != front()->get_pos()  )
	{
		// Only calculate the loading time once, on arriving at the stop:
		// otherwise, the change in the vehicle's load will not be calculated
		// correctly.
		current_loading_time = calc_current_loading_time(changed_loading_level);
		current_loading_time -= min(current_loading_time, collected_vehicle_loading_credit);
	}
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		vehicle[i]->clear_loose_collection();
	}

	if(state == REVERSING)
	{
		return;
	}

	if (state != LAYOVER && state != SHUNTING && state != AWAITING_RECOMBINATION)
	{
		// This is done in the layover state after the minimum layover time has expired.
		check_departure(halt);
	}
}

uint16 convoi_t::unload_individual_vehicle_at(uint8 index, halthandle_t halt, bool will_layover, bool recombination_pass, bool destinations_only, bool force_discharge)
{
	sint64 accumulated_revenue = 0;
	vehicle_t* v = vehicle[index];

	// This holds the revenues as apportioned to different players by track
	// Initialize it to the correct size and blank out all entries
	// It will be added to by the load_cargo method for each vehicle
	array_tpl<sint64> apportioned_revenues(MAX_PLAYER_COUNT, 0);

	sint64 revenue_from_unloading = 0;
	uint16 amount_unloaded = v->unload_cargo(halt, revenue_from_unloading, apportioned_revenues, will_layover || force_discharge || schedule->get_current_entry().is_flag_set(schedule_entry_t::discharge_payload), recombination_pass, destinations_only);

	// Convert from units of 1/4096 of a simcent to units of ONE simcent.  Should be FAST (powers of two).
	sint64 revenue_cents_from_unloading = (revenue_from_unloading + 2048ll) / 4096ll;
	if (amount_unloaded && revenue_cents_from_unloading == 0)
	{
		// if we unloaded something, provide some minimum revenue. But not if we unloaded nothing.
		revenue_cents_from_unloading = 1;
	}
	// This call needs to be here, per-vehicle, in order to record different freight types properly.
	owner->book_revenue(revenue_cents_from_unloading, front()->get_pos().get_2d(), get_schedule()->get_waytype(), v->get_cargo_type()->get_index());
	// The finance code will add up the on-screen messages
	// But add up the total for the port and station use charges
	accumulated_revenue += revenue_cents_from_unloading;
	book(revenue_cents_from_unloading, CONVOI_PROFIT);
	book(revenue_cents_from_unloading, CONVOI_REVENUE);

	if (accumulated_revenue)
	{
		jahresgewinn += accumulated_revenue;

		// Check the apportionment of revenue.
		// The proportion paid to other players is
		// not deducted from revenue, but rather
		// added as a "WAY_TOLL" cost.

		for (int i = 0; i < MAX_PLAYER_COUNT; i++)
		{
			if (i == owner->get_player_nr())
			{
				continue;
			}
			player_t* player = welt->get_player(i);
			// Only pay tolls to players who actually exist
			if (player && apportioned_revenues[i])
			{
				// This is the screwy factor of 3000 -- fix this sometime
				sint64 modified_apportioned_revenue = (apportioned_revenues[i] + 1500ll) / 3000ll;
				modified_apportioned_revenue *= welt->get_settings().get_way_toll_revenue_percentage();
				modified_apportioned_revenue /= 100;
				if (welt->get_active_player() == player)
				{
					player->add_money_message(modified_apportioned_revenue, front()->get_pos().get_2d());
				}
				player->book_toll_received(modified_apportioned_revenue, get_schedule()->get_waytype());
				owner->book_toll_paid(-modified_apportioned_revenue, get_schedule()->get_waytype());
				book(-modified_apportioned_revenue, CONVOI_PROFIT);
				book(-modified_apportioned_revenue, CONVOI_WAYTOLL);
			}
		}

		//  Apportion revenue for air/sea ports
		if (halt.is_bound() && halt->get_owner() != owner)
		{
			sint64 port_charge = 0;
			if (welt->lookup(front()->get_pos())->is_water())
			{
				// This must be a sea port.
				port_charge = (accumulated_revenue * welt->get_settings().get_seaport_toll_revenue_percentage()) / 100;
			}
			else if (front()->get_desc()->get_waytype() == air_wt)
			{
				// This is an aircraft - this must be an airport.
				port_charge = (accumulated_revenue * welt->get_settings().get_airport_toll_revenue_percentage()) / 100;
			}
			if (port_charge != 0) {
				if (welt->get_active_player() == halt->get_owner())
				{
					halt->get_owner()->add_money_message(port_charge, front()->get_pos().get_2d());
				}
				halt->get_owner()->book_toll_received(port_charge, get_schedule()->get_waytype());
				owner->book_toll_paid(-port_charge, get_schedule()->get_waytype());
				book(-port_charge, CONVOI_PROFIT);
				book(-port_charge, CONVOI_WAYTOLL);
			}
		}
	}

	return amount_unloaded;
}


sint64 convoi_t::calc_sale_value() const
{

	sint64 result = 0;

	for(uint i=0; i<vehicle_count; i++) {
		result += vehicle[i]->calc_sale_value();
	}
	return result;
}


sint64 convoi_t::calc_scrap_value() const
{
	sint64 result = 0;
	for (uint i = 0; i < vehicle_count; i++)
	{
		result += vehicle[i]->calc_scrap_value();
	}
	return result;
}


/**
 * Calculate loading_level and loading_limit. This depends on current state (loading or not).
 */
void convoi_t::calc_loading()
{
	const uint16 seats_max    = get_cargo_max();
	const uint16 fracht_max   = seats_max + get_overcrowded_capacity();
	const uint16 fracht_menge = get_total_cargo();
	const uint16 seats_menge  = fracht_menge - get_overcrowded();

	loading_level = fracht_max > 0 ? (fracht_menge*100)/fracht_max : 100;
	loading_limit = 0;	// will be set correctly from hat_gehalten() routine
	free_seats = seats_max > seats_menge ? seats_max - seats_menge : 0;

	// since weight has changed
	invalidate_weight_summary();
}


// return the current average speed
//uint32 convoi_t::get_average_kmh()
//{
//	halthandle_t halt = haltestelle_t::get_halt(schedule->get_current_entry().pos, owner);
//	id_pair idp(last_stop_id, halt.get_id());
//	average_tpl<uint32>* avr = get_average_journey_times().access(idp);
//	return avr ? avr->get_average() : get_vehicle_summary().max_speed;
//}


/**
 * Schedule convoi for self destruction. Will be executed
 * upon next sync step
 */
void convoi_t::self_destruct()
{
	line_update_pending = linehandle_t(); // does not bother to add it to a new line anyway ...
	// convois in depot are not contained in the map array!
	if(state==INITIAL) {
		destroy();
	}
	else {
		set_state(SELF_DESTRUCT);
		wait_lock = 0;
	}
}


/**
 * Helper method to remove convois from the map that cannot
 * removed normally (i.e. by sending to a depot) anymore.
 * This is a workaround for bugs in the game.
 */
void convoi_t::destroy()
{
	// Convoy worker threads may hold a handle to this convoy while route
	// finding; park them before freeing anything (no-op when they are not
	// running, e.g. inside the single-threaded step loop or during teardown).
	world()->await_convoy_threads();

	// The path explorer reads convoy schedules and iterates the world's convoy
	// list. Park it as well: this function deletes the schedule and removes the
	// convoy from that list.
	world()->await_path_explorer();

	// Release any way reservations held by this convoy: leave_tile() removes the
	// vehicles from the map but does not unreserve, so destroying a standing or
	// routed convoy would leave stale reservations blocking the ways.
	if(!world()->is_destroying()) {
		unreserve_route();
	}

	// Deregister from the stop's layover pool (no-op when not registered). The
	// state has usually changed before destroy() runs (e.g. SELF_DESTRUCT), so
	// this is attempted unconditionally.
	{
		halthandle_t layover_halt = haltestelle_t::get_halt(get_pos(), owner);
		if(  layover_halt.is_bound()  ) {
			layover_halt->remove_laid_over(self);
		}
	}

	// A depot keeps a convoihandle_t to this convoy while the convoy is stored
	// there or is in its maintenance queue. Remove the convoy from the depot
	// lists now, while that handle still resolves: the destructor calls
	// self.detach(), which makes every convoihandle_t to this convoy resolve to
	// null, and depot_t::sync_step() would then dereference that null pointer.
	if(  !welt->is_destroying()  ) {
		const koord3d pos = get_pos();
		grund_t *gr = pos == koord3d::invalid ? NULL : welt->lookup( pos );
		depot_t *dep = gr ? gr->get_depot() : NULL;
		if(  dep  ) {
			dep->remove_convoi( self );
			dep->clear_convoy_maintenance_jobs( self );
		}
	}

	// can be only done here, with a valid convoihandle ...
	if(front()) {
		owner->book_convoi_number(-1, front()->get_waytype());
		front()->set_convoi(NULL);
	}

	if(  state == INITIAL  ) {
		// in depot => not on map
		for(  uint8 i = vehicle_count;  i-- != 0;  ) {
			vehicle[i]->set_flag( obj_t::not_on_map );
		}
	}
	set_state(SELF_DESTRUCT);

	if(schedule!=NULL  &&  !schedule->is_editing_finished()) {
		destroy_win((ptrdiff_t)schedule);
	}

	if(  line.is_bound()  ) {
		// needs to be done here to remove correctly ware catg from lines
		unset_line();
		delete schedule;
		schedule = NULL;
	}

	// pay the scrap value, remove monthly maint. A Convoy sold through the
	// depot is disposed of vehicle by vehicle before this teardown runs.
	waytype_t wt = front() ? front()->get_desc()->get_waytype() : ignore_wt;
	sint64 scrap_value = 0;
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		scrap_value += vehicle[i]->calc_scrap_value();
	}
	owner->book_new_vehicle(scrap_value, get_pos().get_2d(), wt);

	for(  uint8 i = vehicle_count;  i-- != 0;  ) {
		if(  !vehicle[i]->get_flag( obj_t::not_on_map ) && !world()->is_destroying() ) {
			// remove from rails/roads/crossings
			grund_t *gr = welt->lookup(vehicle[i]->get_pos());
			vehicle[i]->set_last( true );
			vehicle[i]->leave_tile();
			if(  gr  &&  gr->ist_uebergang()  ) {
				crossing_t* cr = gr->find<crossing_t>();
				if(cr) {
					cr->release_crossing(vehicle[i]);
				}
			}
			vehicle[i]->set_flag( obj_t::not_on_map );

		}
		owner->book_vehicle_number( -1, wt );
		vehicle[i]->discard_cargo();
		vehicle[i]->cleanup(owner);
		delete vehicle[i];
	}
	vehicle_count = 0;

	delete this;
}


/**
 * Debug info nach stderr
 */
void convoi_t::dump() const
{
	dbg->debug("convoi::dump()",
		"\nvehicle_count = %d\n"
		"wait_lock = %d\n"
		"owner_n = %d\n"
		"akt_speed = %d\n"
		"sp_soll = %d\n"
		"state = %d\n"
		"statename = %s\n"
		"alte_direction = %d\n"
		"jahresgewinn = %ld\n" // %lld crashes mingw now, cast gewinn to long ...
		"name = '%s'\n"
		"line_id = '%d'\n"
		"schedule = '%p'",
		(int)vehicle_count,
		(int)wait_lock,
		(int)welt->sp2num(owner),
		(int)akt_speed,
		(int)sp_soll,
		(int)state,
		(const char *)(state_names[state]),
		(int)alte_direction,
		(long)(jahresgewinn/100),
		(const char *)name_and_id,
		line.is_bound() ? line.get_id() : 0,
		(const void *)schedule );
}


void convoi_t::book(sint64 amount, convoi_cost_t cost_type)
{
	assert(  cost_type<MAX_CONVOI_COST);

	if(cost_type != CONVOI_AVERAGE_SPEED && cost_type != CONVOI_COMFORT && cost_type != CONVOI_MAXIMUM_TOLERABLE_JOURNEY)
	{
		// Summative types
		financial_history[0][cost_type] += amount;
	}
	else
	{
		// Average types
		if(rolling_average_count[cost_type] == 65535)
		{
			rolling_average_count[cost_type] /= 2;
			rolling_average[cost_type] /= 2;
		}
		rolling_average[cost_type] += (uint32)amount;
		rolling_average_count[cost_type] ++;
		const sint64 tmp = (sint64)rolling_average[cost_type] / (sint64)rolling_average_count[cost_type];
		financial_history[0][cost_type] = tmp;
	}
	if (line.is_bound() && cost_type != CONVOI_MAXIMUM_TOLERABLE_JOURNEY)
	{
		line->book(amount, simline_t::convoi_to_line_catgory(cost_type) );
	}
}

void convoi_t::init_financial_history()
{
	for (int j = 0; j<MAX_CONVOI_COST; j++) {
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][j] = 0;
		}
	}
}


sint32 convoi_t::get_running_cost() const
{
	sint32 running_cost = 0;
	for(  unsigned i = 0;  i < get_vehicle_count();  i++  ) {
		running_cost += vehicle[i]->get_running_cost(welt);
	}
	return running_cost;
}

sint32 convoi_t::get_per_kilometre_running_cost() const
{
	sint32 running_cost = 0;
	for (unsigned i = 0; i<get_vehicle_count(); i++) {
		sint32 vehicle_running_cost = vehicle[i]->get_desc()->get_running_cost(welt);
		running_cost += vehicle_running_cost;
	}
	return running_cost;
}

sint64 convoi_t::get_fixed_cost() const
{
	sint64 maint = 0;
	for (unsigned i = 0; i<get_vehicle_count(); i++) {
		maint += vehicle[i]->get_fixed_cost(welt);
	}
	return maint;
}

sint64 convoi_t::get_purchase_cost() const
{
	sint64 purchase_cost = 0;
	for(  unsigned i = 0;  i < get_vehicle_count();  i++  ) {
		purchase_cost += vehicle[i]->get_desc()->get_value();
	}
	return purchase_cost;
}

void convoi_t::clear_average_speed()
{
	financial_history[0][CONVOI_AVERAGE_SPEED] = 0;
	financial_history[1][CONVOI_AVERAGE_SPEED] = 0;

	arrival_to_first_stop.clear();
}

/**
* set line
* since convoys must operate on a copy of the route's schedule, we apply a fresh copy
*/
void convoi_t::set_line(linehandle_t org_line)
{
	// to remove a convoi from a line, call unset_line(); passing a NULL is not allowed!
	bool need_to_reset_average_speed = false;
	if(!org_line.is_bound())
	{
		return;
	}
	own_route_distance_cache.clear();
	const bool same_line = line.is_bound() && line == org_line;
	const bool schedule_matches = schedule != NULL && schedule->matches(welt, org_line->get_schedule());
	if(line.is_bound())
	{
		unset_line();
		// Re-assigning the same line, as when a line-bound convoy leaves a
		// depot after maintenance, must not discard the measured round-trip
		// time. A genuine line change or a schedule change does discard it.
		need_to_reset_average_speed = !same_line || !schedule_matches;
	}
	else
	{
		need_to_reset_average_speed = !schedule_matches;

		// originally a lineless convoy -> unregister itself from stops as it now belongs to a line
		unregister_stops();
	}

	if (need_to_reset_average_speed)
	{
		clear_average_speed();
	}

	line_update_pending = org_line;
	check_pending_updates();
}


/**
* unset line
* removes convoy from route without destroying its schedule
* => no need to recalculate connections!
*/
void convoi_t::unset_line()
{
	if(  line.is_bound()  ) {
DBG_DEBUG("convoi_t::unset_line()", "removing old destinations from line=%d, schedule=%p",line.get_id(),schedule);
		line->remove_convoy(self);
		line = linehandle_t();
		line_update_pending = linehandle_t();
	}
	own_route_distance_cache.clear();
}


// matches two halts; if the pos is not identical, maybe the halt still is the same
bool convoi_t::matches_halt( const koord3d pos1, const koord3d pos2 )
{
	halthandle_t halt1 = haltestelle_t::get_halt(pos1, owner );
	return pos1==pos2  ||  (halt1.is_bound()  &&  halt1==haltestelle_t::get_halt( pos2, owner ));
}


// updates a line schedule and tries to find the best next station to go
void convoi_t::check_pending_updates()
{
	if(  line_update_pending.is_bound()  ) {
		// create dummy schedule
		if(  schedule==NULL  ) {
			schedule = create_schedule();
		}
		schedule_t* new_sch = line_update_pending->get_schedule();
		new_sch->set_current_stop(0); // A line should never have current_stop != 0 - this seems to happen on occasions, so reset it here before it causes trouble.
		uint8 current_stop = schedule->get_current_stop(); // save current position of schedule
		bool is_same = false;
		bool is_depot = false;
		schedule_entry_t removed_depot_entry;
		koord3d current = koord3d::invalid, depot = koord3d::invalid;

		if (schedule->empty() || new_sch->empty()) {
			// There was no entry or is no entry: go to the first stop
			current_stop = 0;
		}
		else {
			// something to check for ...
			current = schedule->get_current_entry().pos;

			if(  current_stop<new_sch->get_count() &&  current==new_sch->entries[current_stop].pos  ) {
				// next pos is the same => keep the convoi state
				is_same = true;
			}
			else {
				// check depot first (must also keept this state)
				is_depot = (welt->lookup(current)  &&  welt->lookup(current)->get_depot() != NULL);

				if(is_depot) {
					// depot => current_stop+1 (depot will be restored later before this)
					depot = current;
					removed_depot_entry.minimum_loading = schedule->get_current_entry().minimum_loading;
					removed_depot_entry.condition_bitfield_broadcaster = schedule->get_current_entry().condition_bitfield_broadcaster;
					removed_depot_entry.condition_bitfield_receiver = schedule->get_current_entry().condition_bitfield_receiver;
					removed_depot_entry.flags = schedule->get_current_entry().flags;
					removed_depot_entry.reverse = schedule->get_current_entry().reverse;
					removed_depot_entry.spacing_shift = schedule->get_current_entry().spacing_shift;
					removed_depot_entry.target_id_condition_trigger = schedule->get_current_entry().target_id_condition_trigger;
					removed_depot_entry.target_id_couple = schedule->get_current_entry().target_id_couple;
					removed_depot_entry.target_id_uncouple = schedule->get_current_entry().target_id_uncouple;
					removed_depot_entry.target_unique_entry_uncouple = schedule->get_current_entry().target_unique_entry_uncouple;
					removed_depot_entry.target_unique_entry_couple = schedule->get_current_entry().target_unique_entry_couple;
					removed_depot_entry.unique_entry_id = schedule->get_current_entry().unique_entry_id;
					removed_depot_entry.waiting_time_shift = schedule->get_current_entry().waiting_time_shift;
					removed_depot_entry.max_speed_kmh = schedule->get_current_entry().max_speed_kmh;
					schedule->remove();
					if(schedule->empty())
					{
						goto end_check;
					}
					current = schedule->get_current_entry().pos;
				}

				/* there could be only one entry that matches best:
				 * we try first same sequence as in old schedule;
				 * if not found, we try for same nextnext station
				 * (To detect also places, where only the platform
				 *  changed, we also compare the halthandle)
				 */
				if(current_stop > schedule->entries.get_count() - 1)
				{
					current_stop = schedule->entries.get_count() - 1;
				}
				uint8 index = current_stop;
				bool reverse = reverse_schedule;
				koord3d next[4];
				for( uint8 i=0; i<4; i++ ) {
					next[i] = schedule->entries[index].pos;
					schedule->increment_index(&index, &reverse);
				}
				const int weights[4] = {3, 4, 2, 1};
				int how_good_matching = 0;
				const uint8 new_count = new_sch->get_count();

				for(  uint8 i=0;  i<new_count;  i++  )
				{
					index = i;
					reverse = reverse_schedule;
					int quality = 0;
					for( uint8 j=0; j<4; j++ )
					{
						quality += matches_halt(next[j],new_sch->entries[index].pos) * weights[j];
						new_sch->increment_index(&index, &reverse);
					}
					if(  quality>how_good_matching  )
					{
						// better match than previous: but depending of distance, the next number will be different
						index = i;
						reverse = reverse_schedule;
						for( uint8 j=0; j<4; j++ )
						{
							if( matches_halt(next[j], new_sch->entries[index].pos) )
							if( new_sch->entries[index].pos==next[j] )
							{
								current_stop = index;
								break;
							}
							new_sch->increment_index(&index, &reverse);
						}
						how_good_matching = quality;
					}
				}

				if(how_good_matching==0) {
					// nothing matches => take the one from the line
					current_stop = new_sch->get_current_stop();
				}
				// if we go to same, then we do not need route recalculation ...
				is_same = current_stop < new_sch->get_count() && matches_halt(current,new_sch->entries[current_stop].pos);
			}
		}
end_check:

		// we may need to update the line and connection tables
		if(  !line.is_bound()  ) {
			line_update_pending->add_convoy(self);
		}
		line = line_update_pending;
		line_update_pending = linehandle_t();

		// destroy old schedule and all related windows
		if(!schedule->is_editing_finished()) {
			schedule->copy_from( new_sch );
			schedule->set_current_stop(current_stop); // set new schedule current position to best match
			schedule->start_editing();
		}
		else {
			schedule->copy_from( new_sch );
			schedule->set_current_stop(current_stop); // set new schedule current position to one before best match
		}

		if(is_depot)
		{
			// next was depot. restore it
			///schedule->insert(welt->lookup(depot), 0, 0, 0, false, owner == welt->get_active_player()); // TODO: Confirm whether the last "false" is needed below and remove this comment line once that is done.
			schedule->insert(welt->lookup(depot), removed_depot_entry.minimum_loading, removed_depot_entry.waiting_time_shift, removed_depot_entry.spacing_shift, removed_depot_entry.flags, removed_depot_entry.condition_bitfield_broadcaster, removed_depot_entry.condition_bitfield_receiver, removed_depot_entry.target_id_condition_trigger, removed_depot_entry.target_id_couple, removed_depot_entry.target_id_uncouple, removed_depot_entry.target_unique_entry_uncouple, owner == welt->get_active_player(), removed_depot_entry.max_speed_kmh, removed_depot_entry.target_unique_entry_couple);
			// Insert will move the pointer past the inserted item; move back to it
			schedule->advance_reverse();
		}

		if (state != INITIAL) {
			// remove wrong freight
			check_freight();

			if(is_same  ||  is_depot) {
				/* same destination
				 * We are already there => keep current state
				 */
			}
			else {
				// need re-routing
				set_state(EDIT_SCHEDULE);
			}
			// make this change immediately
			if(  !is_loading()  ) {
				wait_lock = 0;
			}
		}
		reset_conditional_depot_state();
	}
}


/**
 * Register the convoy with the stops in the schedule
 */
void convoi_t::register_stops()
{
	if(  schedule  ) {
		for(schedule_entry_t const& i : schedule->entries) {
			halthandle_t const halt = haltestelle_t::get_halt(i.pos, get_owner());
			if(  halt.is_bound()  ) {
				halt->add_convoy(self);
			}
		}
	}
}


/**
 * Unregister the convoy from the stops in the schedule
 */
void convoi_t::unregister_stops()
{
	if(  schedule  ) {
		for(schedule_entry_t const& i : schedule->entries) {
			halthandle_t const halt = haltestelle_t::get_halt(i.pos, get_owner());
			if(  halt.is_bound()  ) {
				halt->remove_convoy(self);
			}
		}
	}
}

bool convoi_t::check_destination_reverse(route_t* current_route, route_t* target_rt)
{
	route_t next_route;
	if(!current_route)
	{
		current_route = &route;
	}
	bool success = target_rt;
	if(!target_rt)
	{
		uint8 index = schedule->get_current_stop();
		koord3d start_pos = schedule->entries[index].pos;
		bool rev = get_reverse_schedule();
		schedule->increment_index(&index, &rev);
		const koord3d next_ziel = schedule->entries[index].pos;
		success = next_route.calc_route(welt, start_pos, next_ziel, front(), speed_to_kmh(get_min_top_speed()), get_highest_axle_load(), has_tall_vehicles(), get_tile_length(), welt->get_settings().get_max_route_steps(), get_weight_summary().weight / 1000) == route_t::valid_route;
		target_rt = &next_route;
	}

	if(success)
	{
		ribi_t::ribi old_dir = front()->calc_direction(current_route->at(current_route->get_count() - 2), current_route->back());
		ribi_t::ribi new_dir = front()->calc_direction(target_rt->at(0), target_rt->at(1));
		return old_dir & ribi_t::backward(new_dir);
	}
	else
	{
		return false;
	}
}

// set next stop before breaking will occur (or route search etc.)
// currently only used for tracks
void convoi_t::set_next_stop_index(uint16 n)
{
	// stop at station or signals, not at waypoints
	if(n == INVALID_INDEX && !route.empty())
	{
		// Find out if this schedule entry is a stop or a waypoint, waypoint:
		// do not brake at non-reversing waypoints
		bool reverse_waypoint = false;
		koord3d route_end = route.back();
		bool update_line = false;

		if(front()->get_typ() != obj_t::air_vehicle)
		{
			const int count = schedule->get_count();
			for(int i = 0; i < count; i ++)
			{
				schedule_entry_t &entries = schedule->entries[i];
				if(entries.pos == route_end)
				{
					if(entries.reverse == -1)
					{
						grund_t* gr = world()->lookup(entries.pos);
						if (gr && gr->get_depot())
						{
							schedule->set_reverse(1, i);
						}
						else
						{
							entries.reverse = check_destination_reverse() ? 1 : 0;
							schedule->set_reverse(entries.reverse, i);

							if (line.is_bound())
							{
								schedule_t* line_schedule = line->get_schedule();
								if (line_schedule->get_count() > i)
								{
									schedule_entry_t &line_entry = line_schedule->entries[i];
									line_entry.reverse = entries.reverse;
									update_line = true;
								}
							}
						}
					}
					reverse_waypoint = entries.reverse == 1;

					break;
				}
			}

			if (update_line)
			{
				simlinemgmt_t::update_line(line);
			}
		}

		grund_t const* const gr = welt->lookup(route_end);
		if(gr && (gr->is_halt() || reverse_waypoint))
		{
			if (front()->get_typ() != obj_t::rail_vehicle || (static_cast<const rail_vehicle_t *>(front())->get_working_method() != one_train_staff))
			{
				n = route.get_count() - 1;
			}
		}
	}

	next_stop_index = n + 1;
}


/* including this route_index, the route was reserved the last time
 * currently only used for tracks
 */
void convoi_t::set_next_reservation_index(uint16 n)
{
	// stop at station or signals, not at waypoints
	if(  n==INVALID_INDEX  ) {
		n = route.get_count()-1;
	}
	next_reservation_index = n;
}


uint16 convoi_t::get_current_schedule_order() const
{
	if (schedule == NULL) {
		return UINT16_MAX;
	}
	if (reverse_schedule) {
		return (uint16)((schedule->get_count()-1)*2-schedule->get_current_stop());
	}
	return (uint16)schedule->get_current_stop();
}


/*
 * the current state saved as color
 * Meanings are BLACK (ok), WHITE (no convois), YELLOW (no vehicle moved), RED (last month income minus), DARK_PURPLE (convoy has overcrowded vehicles), BLUE (at least one convoi vehicle is obsolete)
 */
PIXVAL convoi_t::get_status_color() const
{
	if(state==INITIAL)
	{
		// in depot/under assembly
		return SYSCOL_TEXT_HIGHLIGHT;
	}
	else if (skinverwaltung_t::alerts && (state == WAITING_FOR_CLEARANCE_ONE_MONTH || state == CAN_START_ONE_MONTH || get_state() == EMERGENCY_STOP || get_state() == WAITING_FOR_LOADING_THREE_MONTHS || get_state() == WAITING_FOR_LOADING_FOUR_MONTHS)) {
		// Display symbol if pakset has alert symbols.
		return COL_WARNING;
	}
	else if (state == WAITING_FOR_CLEARANCE_TWO_MONTHS || state == CAN_START_TWO_MONTHS || get_state() == NO_ROUTE || get_state() == NO_ROUTE_TOO_COMPLEX || get_state() == OUT_OF_RANGE) {
		// ok, not performing best
		return COL_DANGER;
	}
	else if((financial_history[0][CONVOI_OPERATIONS]|financial_history[1][CONVOI_OPERATIONS])==0)
	{
		// nothing moved
		return COL_CAUTION;
	}
	else if(get_overcrowded() > 0)
	{
		// Overcrowded
		return color_idx_to_rgb(COL_DARK_PURPLE);
	}
	else if(has_obsolete) {
		return SYSCOL_OBSOLETE;
	}
	// normal state
	return SYSCOL_TEXT;
}

uint8 convoi_t::get_catering_level(uint8 type) const
{
	uint8 max_catering_level = 0;
	uint8 current_catering_level;
	for(uint8 i = 0; i < vehicle_count; i ++)
	{
		vehicle_t* v = get_vehicle(i);
		if(v == NULL || v->get_desc()->get_self_contained_catering())
		{
			continue;
		}
		current_catering_level = v->get_desc()->get_catering_level();
		if(current_catering_level > max_catering_level && v->get_desc()->get_freight_type()->get_catg_index() == type)
		{
			max_catering_level = current_catering_level;
		}
	}
	return max_catering_level;
}


 /**
 * True if this convoy has the same vehicles as the other, in any order.
 * The comparison counts each vehicle descriptor, so the same types in a
 * different order, including a reversed order, match. The number of copies
 * of each descriptor must be equal.
 * @author isidoro
 * @author neroden (fixed)
 */
bool convoi_t::has_same_vehicles(convoihandle_t other) const
{
	if (!other.is_bound())
	{
		return false;
	}
	const uint8 count = get_vehicle_count();
	if (count != other->get_vehicle_count())
	{
		return false;
	}
	for (uint8 i = 0; i < count; i++)
	{
		const vehicle_desc_t *const desc = get_vehicle(i)->get_desc();
		uint16 own_count = 0;
		uint16 other_count = 0;
		for (uint8 j = 0; j < count; j++)
		{
			if (get_vehicle(j)->get_desc() == desc)
			{
				own_count++;
			}
			if (other->get_vehicle(j)->get_desc() == desc)
			{
				other_count++;
			}
		}
		if (own_count != other_count)
		{
			return false;
		}
	}
	return true;
}

uint16 convoi_t::get_traction_types() const
{
	uint16 types = 0;
	for (uint8 i = 0; i < vehicle_count; i++) {
		types |= vehicle[i]->get_desc()->get_traction_type();
	}
	return types;
}

/*
 * Will find a depot for the vehicle "master".
 */
class depot_finder_t : public test_driver_t
{
private:
	vehicle_t *master;
	uint16 traction_type;
public:
	depot_finder_t( convoihandle_t cnv, uint16 tt )
	{
		master = cnv->get_vehicle(0);
		assert(master!=NULL);
		traction_type = tt;
	};
	virtual waytype_t get_waytype() const
	{
		return master->get_waytype();
	};
	virtual bool check_next_tile( const grund_t* gr) const
	{
		return master->check_next_tile(gr);
	};
	virtual bool is_target( const grund_t* gr, const grund_t* )
	{
		return gr->get_depot() && gr->get_depot()->get_owner() == master->get_owner() && gr->get_depot()->get_traction_types() & traction_type;
	};
	virtual ribi_t::ribi get_ribi( const grund_t* gr) const
	{
		return master->get_ribi(gr);
	};
	virtual int get_cost( const grund_t* gr, const sint32, ribi_t::ribi from)
	{
		return master->get_cost(gr, 0, from);
	};
};

void convoi_t::set_depot_when_empty(bool new_dwe, bool manually_sent)
{
	if(loading_level > 0)
	{
		depot_when_empty = new_dwe;
	}
	else if(new_dwe)
	{
		go_to_depot(true, false, false, manually_sent);
	}
}

/**
 * Convoy is sent to depot.  Return value, success or not.
 */
bool convoi_t::go_to_depot(bool show_success, bool use_home_depot, bool maintain, bool manually_sent, const koord3d *forced_depot)
{
	if(!schedule->is_editing_finished())
	{
		return false;
	}

	if (state == LAYOVER)
	{
		exit_layover();
	}

	if (schedule)
	{
		old_schedule = schedule->copy();
	}

	// limit update to certain states that are considered to be safe for schedule updates
	int state = get_state();
	if(state==convoi_t::EDIT_SCHEDULE) {
	DBG_MESSAGE("convoi_t::go_to_depot()","convoi state %i => cannot change schedule ... ", state );
		return false;
	}

	// Identify this convoi's traction types.  We want to match at least one.
	uint16 traction_types = 0;
	if(replace)
	{
		if (manually_sent && replace->get_replace_at() == replace_data_t::manual)
		{
			replace->set_replace_at(replace_data_t::automatic);
		}

		for(auto replacing_vehicle : *replace->get_replacing_vehicles())
		{
			if(replacing_vehicle->get_power() == 0)
			{
				continue;
			}
			traction_types |= replacing_vehicle->get_traction_type();
		}
	}
	else
	{
		for(uint8 i = 0; i < vehicle_count; i ++)
		{
			if(vehicle[i]->get_desc()->get_power() == 0)
			{
				continue;
			}
			traction_types |= vehicle[i]->get_desc()->get_traction_type();
		}
	}

	air_vehicle_t* aircraft = NULL;

	if(get_vehicle(0)->get_typ() == obj_t::air_vehicle)
	{
		// Flying aircraft cannot find a depot in the normal way, so go to the home depot.
		aircraft = (air_vehicle_t*)get_vehicle(0);
		if(!aircraft->is_on_ground())
		{
			use_home_depot = true;
		}
	}

	const koord3d forced_pos = forced_depot != NULL ? *forced_depot : koord3d::invalid;
	const uint64 remaining_range_steps = get_min_remaining_range_steps();
	// Going to a depot is a new destination, so the route to it must fit in
	// the remaining range. If no route is available, fall back to the
	// coordinate-based step estimate.
	const auto route_is_in_range = [this, remaining_range_steps](const route_t &candidate, const koord3d &target) -> bool
	{
		if (remaining_range_steps == UINT64_MAX_VALUE)
		{
			return true;
		}
		const uint64 steps = candidate.get_count() > 1
			? calc_route_steps(candidate)
			: calc_coordinate_leg_steps(get_pos(), target);
		return steps <= remaining_range_steps;
	};

	bool home_depot_valid = false;
	if (use_home_depot) {
		// Check for a valid home depot.  It is quite easy to get savegames with
		// invalid home depot coordinates.
		const grund_t* test_gr = welt->lookup(get_home_depot());
		if (test_gr) {
			depot_t* test_depot = test_gr->get_depot();
			if (test_depot) {
				// It's a depot -- is it suitable?
				home_depot_valid = test_depot->is_suitable_for(get_vehicle(0), traction_types);
			}
		}
		// The home depot seems OK, but what if we can't get there?
		// Don't consider it a valid home depot if we already failed to get there.
		if (home_depot_valid && (state == NO_ROUTE || state == NO_ROUTE_TOO_COMPLEX || state == OUT_OF_RANGE)) {
			if (schedule) {
				const schedule_entry_t & current_entry = schedule->get_current_entry();
				if ( current_entry.pos == get_home_depot() ) {
					// We were already trying to get there... and failed.
					home_depot_valid = false;
				}
			}
		}
	}


	koord3d depot_pos;
	route_t route;
	bool home_depot_found = false;
	bool other_depot_found = false;
	bool target_is_current_entry = false;

	if (forced_pos != koord3d::invalid)
	{
		// A named receiving depot is tried before every other fallback. If it
		// cannot hold the Consist or has no route, the action reports failure
		// instead of releasing the vehicles at a different depot.
		const grund_t *forced_ground = welt->lookup(forced_pos);
		depot_t *forced_depot_obj = forced_ground != NULL ? forced_ground->get_depot() : NULL;
		if (forced_depot_obj == NULL  ||  !forced_depot_obj->is_suitable_for(front(), traction_types))
		{
			return false;
		}
		front()->release_target_reservations();
		const route_t::route_result_t result = front()->calc_route(get_pos(), forced_pos,
			get_min_top_speed(), has_tall_vehicles(), &route);
		if (result == route_t::no_route
			|| !route_is_in_range(route, forced_pos))
		{
			return false;
		}
		depot_pos = forced_pos;
		other_depot_found = true;
	}

	// Prefer the next depot on the schedule. Only when the schedule has no
	// reachable depot entry does the existing home-depot or nearest-depot
	// search apply. A Convoy already standing on a suitable depot enters it
	// instead of routing to a later schedule entry.
	const grund_t *here_gr = welt->lookup(get_pos());
	const bool already_at_depot = here_gr && here_gr->get_depot() && here_gr->get_depot()->is_suitable_for(front(), traction_types);
	if (forced_pos == koord3d::invalid && !already_at_depot && (!aircraft || aircraft->is_on_ground()) && schedule && schedule->get_count() > 0)
	{
		const uint8 schedule_count = schedule->get_count();
		uint8 pos = schedule->get_current_stop();
		for (uint8 step = 0; step < schedule_count; step++)
		{
			if (step > 0)
			{
				if (reverse_schedule)
				{
					pos = (pos + schedule_count - 1) % schedule_count;
				}
				else
				{
					pos = (pos + 1) % schedule_count;
				}
			}
			const grund_t *gr = welt->lookup(schedule->entries[pos].pos);
			if (!gr)
			{
				continue;
			}
			depot_t *dep = gr->get_depot();
			if (!dep || !dep->is_suitable_for(front(), traction_types))
			{
				continue;
			}
			front()->release_target_reservations();
			const route_t::route_result_t result = front()->calc_route(get_pos(), schedule->entries[pos].pos,
				get_min_top_speed(), has_tall_vehicles(), &route);
			if (result != route_t::no_route
				&& route_is_in_range(route, schedule->entries[pos].pos))
			{
				depot_pos = schedule->entries[pos].pos;
				other_depot_found = true;
				target_is_current_entry = pos == schedule->get_current_stop();
				break;
			}
		}
	}

	if (!other_depot_found && use_home_depot && home_depot_valid
		&& !(aircraft && !aircraft->is_on_ground()))
	{
		bool home_depot_in_range = true;
		if (remaining_range_steps != UINT64_MAX_VALUE)
		{
			front()->release_target_reservations();
			route_t home_route;
			front()->calc_route(get_pos(), get_home_depot(), get_min_top_speed(),
				has_tall_vehicles(), &home_route);
			home_depot_in_range = route_is_in_range(home_route, get_home_depot());
		}
		if (home_depot_in_range)
		{
			depot_pos = get_home_depot();
			home_depot_found = true;
		}
	}

	if (!other_depot_found && !home_depot_found && (!aircraft || aircraft->is_on_ground())) {
		// See if we're already sitting on top of a depot.
		// (The route finder won't find a depot if we're standing on top of it, believe it or not.)
		bool current_location_valid = false;
		const grund_t* test_gr = welt->lookup( get_vehicle(0)->get_pos() );
		if (test_gr) {
			depot_t* test_depot = test_gr->get_depot();
			if (test_depot) {
				// It's a depot -- is it suitable?
				current_location_valid = test_depot->is_suitable_for(get_vehicle(0), traction_types);
			}
		}
		if (current_location_valid) {
			depot_pos = get_vehicle(0)->get_pos();
			other_depot_found = true;
		}
		else {
			// OK, we're not standing on a depot.  Find a route to a depot.
			depot_finder_t finder(self, traction_types);
			route.find_route(welt, get_vehicle(0)->get_pos(), &finder, speed_to_kmh(get_min_top_speed()), ribi_t::all, get_highest_axle_load(), get_tile_length(), get_weight_summary().weight / 1000, 0x7FFFFFFF, has_tall_vehicles());
			if (!route.empty()) {
				const koord3d candidate_depot = route.at(route.get_count() - 1);
				if (route_is_in_range(route, candidate_depot))
				{
					depot_pos = candidate_depot;
					other_depot_found = true;
				}
			}
		}
	}

	if(aircraft && (!aircraft->is_on_ground() || use_home_depot) && home_depot_valid)
	{
		// Flying aircraft cannot find a route using the normal means: send to their home depot instead.
		// calc_route no longer releases reservations itself (reservation state
		// is main-thread only): release them here first.
		aircraft->release_target_reservations();
		aircraft->calc_route(get_pos(), home_depot, speed_to_kmh(get_min_top_speed()), has_tall_vehicles(), &route);
		if(!route.empty())
		{
			const koord3d candidate_depot = route.at(route.get_count() - 1);
			if (route_is_in_range(route, candidate_depot))
			{
				depot_pos = candidate_depot;
				home_depot_found = true;
			}
			else
			{
				home_depot_found = false;
			}
		}
	}

	bool transport_success = false;
	if (home_depot_found || other_depot_found) {
		if ( get_vehicle(0)->get_pos() == depot_pos ) {
			// We're already there.  Just enter the depot (speed things up!)
			const grund_t* my_gr = welt->lookup(depot_pos);
			if (my_gr) {
				depot_t* my_depot = my_gr->get_depot();
				if (my_depot)
				{
					uint16 flags = schedule_entry_t::delete_entry;
					if(maintain)
					{
						flags |= schedule_entry_t::maintain_or_overhaul;
					}
					else
					{
						// Being sent to the depot other than as a routine schedule call
						// and other than for maintenance means that we need to store this
						// in the depot.
						flags |= schedule_entry_t::store;
					}
					enter_depot(my_depot, flags);
					transport_success = true;
				}
			}
		}
		else
		{
			const uint16 visit_flag = maintain
				? (uint16)schedule_entry_t::maintain_or_overhaul
				: (uint16)schedule_entry_t::store;
			// A depot entry that is already the current entry and already
			// carries the requested visit flag is the target. Inserting another
			// entry would duplicate it; this happens when a Consist that is out
			// of range or has no route is sent to the depot again on a later
			// step while it is still heading for the entry inserted before.
			const bool current_entry_is_target = target_is_current_entry
				&& (schedule->get_current_entry().minimum_loading & visit_flag) != 0;
			if (current_entry_is_target)
			{
				const int current_state = get_state();
				if (current_state == convoi_t::OUT_OF_RANGE
					|| current_state == convoi_t::NO_ROUTE
					|| current_state == convoi_t::NO_ROUTE_TOO_COMPLEX)
				{
					// Resume routing to the entry instead of remaining in the
					// state whose recovery branch diverts to a depot every step.
					set_state((uint16)convoi_t::ROUTING_1);
					no_route_retry_count = 0;
				}
				transport_success = true;
			}
			else
			{
				schedule_t* sch = schedule->copy();
				const uint16 flags = (uint16)(schedule_entry_t::delete_entry | visit_flag);
				const int previous_state = get_state();
				// The depot visit flags are stored in minimum_loading so that
				// the inserted entry deletes itself and performs the requested
				// visit on arrival.
				if (!sch->insert(welt->lookup(depot_pos), flags))
				{
					// A failed insertion must not replace the existing schedule:
					// advance_reverse() and set_schedule() below would install a
					// copy without the depot and with a moved cursor.
					delete sch;
					transport_success = false;
				}
				else
				{
					// Insert will move the pointer past the inserted item; move back to it
					sch->advance_reverse();
					const bool schedule_setting_succeeded = set_schedule(sch);
					if (schedule_setting_succeeded)
					{
						no_route_retry_count = 0;
						if (previous_state != convoi_t::INITIAL
							&& previous_state != convoi_t::EDIT_SCHEDULE
							&& previous_state != convoi_t::OUT_OF_RANGE
							&& previous_state != convoi_t::NO_ROUTE
							&& previous_state != convoi_t::NO_ROUTE_TOO_COMPLEX
							&& get_state() == convoi_t::EDIT_SCHEDULE)
						{
							// set_schedule() stops a running Convoy to edit its
							// schedule. Sending a Convoy to a depot is not an edit:
							// restore the state so that it runs to the new depot
							// entry. A Consist that is out of range or has no route
							// stays in EDIT_SCHEDULE so that the next step routes to
							// the depot instead of diverting again on every step.
							set_state((uint16)previous_state);
						}
					}
					else
					{
						delete sch;
					}
					transport_success = schedule_setting_succeeded;
				}
			}
		}
	}

	// show result
	char txt[255];
	bool success = false;
	if (home_depot_found && transport_success)
	{
		sprintf(txt, translator::translate("The convoy has been sent\nto its home depot.\n%s\n"), get_name());
		success = true;
	}
	else if (other_depot_found && transport_success)
	{
		sprintf(txt, translator::translate("Convoi has been sent\nto the nearest depot\nof appropriate type.\n%s\n"), get_name());
		success = true;
	}
	else if (!home_depot_found && !other_depot_found)
	{
		sprintf(txt, translator::translate("No suitable depot found!\nYou need to send the\nconvoi to the depot\nmanually.\n%s\n"), get_name());
		success = false;
	}
	else if (!transport_success)
	{
		sprintf(txt, translator::translate("Depot found but could not be inserted in schedule.  This is a bug!%s\n"), get_name());
		dbg->warning("convoi_t::go_to_depot()", "Depot found but could not be inserted in schedule for convoy %s", get_name());
		success = false;
	}
	if ( (!success || show_success) && get_owner() == welt->get_active_player())
	{
		create_win(new news_img(txt), w_time_delete, magic_none);
	}
	return success;
}

bool convoi_t::has_no_cargo() const
{
	if (loading_level==0)
	{
		return true;
	}
	if (loading_level!=100)
	{
		return false;
	}
	/* a convoy with max capacity of zero, has always loading_level==100 */
	for(unsigned i=0; i<vehicle_count; i++)
	{
		if (vehicle[i]->get_cargo_max()>0)
		{
			return false;
		}
	}
	return true;
}

// returns tiles needed for this convoi
uint16 convoi_t::get_tile_length() const
{
	uint16 carunits=0;
	for(sint8 i=0;  i<vehicle_count-1;  i++) {
		carunits += vehicle[i]->get_desc()->get_length();
	}
	// the last vehicle counts differently in stations and for reserving track
	// (1) add 8 = 127/256 tile to account for the driving in stations in north/west direction
	//     see at the end of vehicle_t::hop()
	// (2) for length of convoi for loading in stations the length of the last vehicle matters
	//     see convoi_t::hat_gehalten
	carunits += max(CARUNITS_PER_TILE/2, vehicle[vehicle_count-1]->get_desc()->get_length());

	uint16 tiles = (carunits + CARUNITS_PER_TILE - 1) / CARUNITS_PER_TILE;
	return tiles;
}

uint16 convoi_t::get_true_tile_length() const
{
	uint16 carunits = 0;
	for (sint8 i = 0; i < vehicle_count; i++) {
		carunits += vehicle[i]->get_desc()->get_length();
	}
	uint16 tiles = (carunits + CARUNITS_PER_TILE - 1) / CARUNITS_PER_TILE;
	return tiles;
}


// A withdrawal sends the Convoy to the next depot on its schedule and holds it
// there. It no longer sells the Convoy when it becomes empty.
void convoi_t::set_withdraw(bool new_withdraw)
{
	withdraw = new_withdraw;
	if (!withdraw)
	{
		withdrawal_pending = false;
		return;
	}

	withdrawal_pending = true;
	no_load = true;

	if (state == INITIAL || convoi_t::is_inside_depot_state(state))
	{
		// A Convoy already in a depot is already withdrawn.
		return;
	}

	if (loading_level == 0 || goods_catg_index.empty())
	{
		go_to_depot(false, false, true);
	}
}


/**
 * conditions for a city car to overtake another overtaker.
 * The city car is not overtaking/being overtaken.
 */
bool convoi_t::can_overtake(overtaker_t *other_overtaker, sint32 other_speed, sint16 steps_other)
{
	if(front()->get_waytype()!=road_wt) {
		return false;
	}

	grund_t *gr = welt->lookup(get_pos());
	if(  gr==NULL  ) {
		// should never happen, since there is a vehicle in front of us ...
		return false;
	}
	strasse_t *str = (strasse_t*)gr->get_weg(road_wt);
	if(  str==0  ) {
		// also this is not possible, since a car loads in front of is!?!
		return false;
	}
	overtaking_mode_t overtaking_mode = str->get_overtaking_mode();
	if (  !other_overtaker->can_be_overtaken()  &&  overtaking_mode > oneway_mode  ) {
		return false;
	}

	if(  overtaking_mode == prohibited_mode  ){
		// This road prohibits overtaking.
		return false;
	}

	if(  other_speed == 0  ) {
		/* overtaking a loading convoi
		 * => we can do a lazy check, since halts are always straight
		 */
		grund_t *gr = welt->lookup(get_pos());
		if(  gr==NULL  ) {
			// should never happen, since there is a vehicle in front of us ...
			return false;
		}
		weg_t *str = gr->get_weg(road_wt);
		if(  str==0  ) {
			// also this is not possible, since a car loads in front of is!?!
			return false;
		}

		// In this scope, variable "overtaking_mode" represents the strictest mode of tiles needed for overtaking.

		uint16 idx = front()->get_route_index();
		const sint32 tiles = (steps_other-1)/(CARUNITS_PER_TILE*VEHICLE_STEPS_PER_CARUNIT) + get_tile_length() + 1;

		for (sint32 i = 0; i < tiles; i++) {
			const uint32 route_pos = idx + i;
			if (route_pos >= route.get_count())
			{
				// The route ends before the whole overtake can be checked.
				return false;
			}
			grund_t *gr = welt->lookup(route.at(route_pos));
			if (gr == NULL) {
				return false;
			}
			strasse_t *str = (strasse_t*)gr->get_weg(road_wt);
			if (str == 0) {
				return false;
			}
			// not overtaking on railroad crossings or normal crossings ...
			if (str->is_crossing()) {
				return false;
			}
			if(  ribi_t::is_threeway(str->get_ribi())  &&  overtaking_mode > oneway_mode  ) {
				// On one-way road, overtaking on threeway is allowed.
				return false;
			}
			const overtaking_mode_t mode_of_the_tile = str->get_overtaking_mode();
			if(  mode_of_the_tile>overtaking_mode  ) {
				// update overtaking_mode to a stricter condition.
				overtaking_mode = mode_of_the_tile;
			}
			if(  overtaking_mode==prohibited_mode  ) {
				return false;
			}
			if(  idx+(uint32)i==route.get_count()-1  &&  i<tiles-1  ) {
				// reach the end of route before examination of all tiles needed for overtaking.
				return false;
			}
			if(  overtaking_mode>oneway_mode  ) {
				// Check for other vehicles on the next tile
				const uint8 top = gr->get_top();
				for (uint8 j = 1; j < top; j++) {
					if (vehicle_base_t* const v = obj_cast<vehicle_base_t>(gr->obj_bei(j))) {
						// check for other traffic on the road
						const overtaker_t *ov = v->get_overtaker();
						if (ov) {
							if (this != ov  &&  other_overtaker != ov) {
								return false;
							}
						}
						else if (v->get_waytype() == road_wt  &&  v->get_typ() != obj_t::pedestrian) {
							return false;
						}
					}
				}
			}
		}
		set_tiles_overtaking(tiles);
		return true;
	}

	// Around the end of route, overtaking moving convoi should not be allowed.
	if(  get_route()->get_count() - front()->get_route_index() < 5  ) {
		return false;
	}
	// Do not overtake a vehicle which has higher max_power_speed than this.
	const sint32 own_max_power_speed = get_max_power_speed();
	if(  other_overtaker->get_max_power_speed() - own_max_power_speed > kmh_to_speed(2)  ) {
		return false;
	}

	// The flag whether the convoi is in traffic jam. When this is true, we must calculate overtaking in a different way.
	// On one-way road, other_speed is current speed. Otherwise, other_speed is the theoretical max power speed.
	bool in_congestion = false;
	// A follower that has slowed to the speed of the vehicle in front still
	// has its own desired speed, so the decision must not use the capped
	// current speed alone.
	const sint32 overtake_speed = max(akt_speed, akt_speed_soll_unlimited);
	int diff_speed = overtake_speed - other_speed;
	if(  diff_speed < kmh_to_speed(2)  ) {
		// Overtaking in traffic jam is only accepted on one-way road.
		if(  overtaking_mode <= oneway_mode  ) {
			grund_t *gr = welt->lookup(get_pos());
			strasse_t *str=(strasse_t *)gr->get_weg(road_wt);
			if(  str==NULL  ) {
				return false;
			}else if( akt_speed < fmin(own_max_power_speed, str->get_max_speed(is_electric))/2  &&  diff_speed >= kmh_to_speed(0)  ){
				//Warning: diff_speed == 0 is acceptable. We must consider the case diff_speed == 0.
				in_congestion = true;
			}else{
				return false;
			}
		}
		else {
			return false;
		}
	}

	// Number of tiles overtaking will take
	int n_tiles = 0;

	// Distance it takes overtaking (unit: vehicle_steps) = my_speed * time_overtaking
	// time_overtaking = tiles_to_overtake/diff_speed
	// tiles_to_overtake = convoi_length + current pos within tile + (pos_other_convoi within tile + length of other convoi) - one tile
	int distance = 1;
	if(  !in_congestion  ) {
		distance = overtake_speed*(front()->get_steps()+get_length_in_steps()+steps_other-VEHICLE_STEPS_PER_TILE)/diff_speed;
	}
	else {
		if (own_max_power_speed <= other_speed)
		{
			// No speed advantage to use: dividing by the difference would be
			// a division by zero (or a negative distance).
			return false;
		}
		distance = own_max_power_speed*(front()->get_steps()+get_length_in_steps()+steps_other-VEHICLE_STEPS_PER_TILE)/(own_max_power_speed-other_speed);
	}
	int time_overtaking = 0;

	// Conditions for overtaking (originally):
	// Flat tiles, with no stops, no crossings, no signs, no change of road speed limit
	// First phase: no traffic except me and my overtaken car in the dangerous zone
	unsigned int route_index = front()->get_route_index()+1;
	koord3d pos = front()->get_pos();
	koord3d pos_prev = (route_index > 2 ? route.at(route_index-2) : pos);
	koord3d pos_next;

	while( distance > 0 ) {

		if(  route_index >= route.get_count()  ) {
			return false;
		}

		pos_next = route.at(route_index++);
		grund_t *gr = welt->lookup(pos);
		// no ground, or slope => about
		if(  gr==NULL  ) {
			return false;
		}

		strasse_t *str = (strasse_t*)gr->get_weg(road_wt);
		if(  str==NULL  ) {
			return false;
		}
		overtaking_mode_t overtaking_mode_loop = str->get_overtaking_mode();
		if(  overtaking_mode_loop > oneway_mode  &&  gr->get_weg_hang() != slope_t::flat  ) {
			return false;
		}

		if(  overtaking_mode_loop > twoway_mode  ){
			// Since the other vehicle is moving...
			return false;
		}

		// the only roadsign we must account for are choose points and traffic lights
		if(  str->has_sign()  ) {
			const roadsign_t *rs = gr->find<roadsign_t>(1);
			if(rs) {
				const roadsign_desc_t *rb = rs->get_desc();
				if(  rb->is_choose_sign()  ) {
					// because we need to stop here ...
					return false;
				}
				//We consider traffic-lights on two-way road.
				if(  rb->is_traffic_light()  &&  overtaking_mode_loop >= twoway_mode  ) {
					return false;
				}
			}
		}
		// not overtaking on railroad crossings or on normal crossings ...
		if(  overtaking_mode_loop >= twoway_mode  &&  (str->is_crossing()  ||  ribi_t::is_threeway(str->get_ribi()))  ) {
			return false;
		}
		// street gets too slow (TODO: should be able to be correctly accounted for)
		if(  overtaking_mode_loop >= twoway_mode  &&  akt_speed > kmh_to_speed(str->get_max_speed(is_electric))  ) {
			return false;
		}

		int d = ribi_t::is_straight(str->get_ribi()) ? VEHICLE_STEPS_PER_TILE : vehicle_base_t::get_diagonal_vehicle_steps_per_tile();
		distance -= d;
		time_overtaking += d;

		// Check for other vehicles
		const uint8 top = gr->get_top();
		for(  uint8 j=1;  j<top;  j++ ) {
			if (vehicle_base_t* const v = obj_cast<vehicle_base_t>(gr->obj_bei(j))) {
				// check for other traffic on the road
				const overtaker_t *ov = v->get_overtaker();
				if(ov) {
					if(this!=ov  &&  other_overtaker!=ov) {
						if(  overtaking_mode_loop <= oneway_mode  ) {
							//If ov goes same directory, should not return false
							ribi_t::ribi their_direction = ribi_t::backward( front()->calc_direction(pos_prev, pos_next) );
							vehicle_base_t* const v = obj_cast<vehicle_base_t>(gr->obj_bei(j));
							if (v && v->get_direction() == their_direction && v->get_overtaker()) {
								return false;
							}
						}
						else {
							return false;
						}
					}
				}
				else if(  v->get_waytype()==road_wt  &&  v->get_typ()!=obj_t::pedestrian  ) {
					// sheeps etc.
					return false;
				}
			}
		}
		n_tiles++;
		pos_prev = pos;
		pos = pos_next;
	}

	// Second phase: only facing traffic is forbidden
	//   Since street speed can change, we do the calculation with time.
	//   Each empty tile will subtract tile_dimension/max_street_speed.
	//   If time is exhausted, we are guaranteed that no facing traffic will
	//   invade the dangerous zone.
	// Conditions for the street are milder: e.g. if no street, no facing traffic
	// A one-way road has no facing traffic to check: its passing lane is an
	// additional lane in the same direction, not the opposing carriageway.
	if(overtake_speed == 0)
	{
		return false;
	}
	if(overtaking_mode != oneway_mode)
	{
		time_overtaking = (time_overtaking << 16)/ overtake_speed;
		while(  time_overtaking > 0  ) {

			if(  route_index >= route.get_count()  ) {
				return false;
			}

			pos_next = route.at(route_index++);
			grund_t *gr= welt->lookup(pos);
			if(  gr==NULL  ) {
				// will cause a route search, but is ok
				break;
			}

			weg_t *str = gr->get_weg(road_wt);
			if(  str==NULL  ) {
				break;
			}

			if(  ribi_t::is_straight(str->get_ribi())  ) {
				// The code from Standard can produce a division be zero error.
				if (kmh_to_speed(str->get_max_speed(is_electric)) > 0)
				{
					time_overtaking -= (VEHICLE_STEPS_PER_TILE << 16) / kmh_to_speed(str->get_max_speed(is_electric));
				}
			}
			else {
				time_overtaking -= (vehicle_base_t::get_diagonal_vehicle_steps_per_tile()<<16) / kmh_to_speed(str->get_max_speed(is_electric));
			}

			// Check for other vehicles in facing direction
			ribi_t::ribi their_direction = ribi_t::backward( front()->calc_direction(pos_prev, pos_next) );
			const uint8 top = gr->get_top();
			for(  uint8 j=1;  j<top;  j++ ) {
				vehicle_base_t* const v = obj_cast<vehicle_base_t>(gr->obj_bei(j));
				if (v && v->get_direction() == their_direction && v->get_overtaker()) {
					return false;
				}
			}
			pos_prev = pos;
			pos = pos_next;
		}
	}

	set_tiles_overtaking( 1+n_tiles );
	//The parameter about being overtaken is no longer meaningful on one-way road.
	if(  overtaking_mode > oneway_mode  ) {
		other_overtaker->set_tiles_overtaking( -1-(n_tiles*(overtake_speed-diff_speed))/overtake_speed );
	}
	return true;
}

sint64 convoi_t::calc_remaining_loading_time() const
{
	const uint32 reverse_delay = calc_reverse_delay();
	uint32 loading_time = current_loading_time;
	const sint64 current_ticks = welt->get_ticks();
	const grund_t* gr = welt->lookup(this->get_pos());
	const sint64 time = arrival_time < WAIT_INFINITE ? arrival_time : welt->get_ticks();
	if(gr && welt->get_ticks() - time > reverse_delay && gr->is_halt())
	{
		// The reversing time must not be cumulative with the loading time, as
		// passengers can board trains etc. while they are changing direction.
		// Only do this where the reversing point is a stop, not a waypoint.
		if(reverse_delay <= loading_time)
		{
			loading_time -= reverse_delay;
		}
		else
		{
			loading_time = 0;
		}
	}

	sint32 remaining_ticks;

	if (go_on_ticks != WAIT_INFINITE && go_on_ticks >= current_ticks)
	{
		remaining_ticks = (sint32)(go_on_ticks - current_ticks);
	}

	else if (((time + current_loading_time) - reverse_delay) >= current_ticks)
	{
		remaining_ticks = (sint32)(((time + current_loading_time) - reverse_delay) - current_ticks);
	}
	else
	{
		remaining_ticks = 0;
	}

	uint32 ticks_left = 0;

	if(remaining_ticks >= 0)
	{
		ticks_left = remaining_ticks;
	}

	return ticks_left;
}

/**
 * Format remaining loading time from go_on_ticks
 */
void convoi_t::snprintf_remaining_loading_time(char *p, size_t size) const
{
	sint64 ticks_left = calc_remaining_loading_time();
	welt->sprintf_ticks(p, size, ticks_left);
}

/**
 * Format remaining loading time from go_on_ticks
 */
void convoi_t::snprintf_remaining_wait_lock(char *p, size_t size) const
{
	welt->sprintf_ticks(p, size, wait_lock);
}

uint32 convoi_t::calc_highest_axle_load()
{
	uint32 heaviest = 0;
	for(uint8 i = 0; i < vehicle_count; i ++)
	{
		const uint32 tmp = vehicle[i]->get_desc()->get_axle_load();
		if(tmp > heaviest)
		{
			heaviest = tmp;
		}
	}
	return heaviest;
}

uint32 convoi_t::calc_longest_min_loading_time()
{
	uint32 longest = 0;
	for(int i = 0; i < vehicle_count; i ++)
	{
		const uint32 tmp = vehicle[i]->get_desc()->get_min_loading_time();
		if(tmp > longest)
		{
			longest = tmp;
		}
	}
	return longest;
}

uint32 convoi_t::calc_longest_max_loading_time()
{
	uint32 longest = 0;
	for(int i = 0; i < vehicle_count; i ++)
	{
		const uint32 tmp = vehicle[i]->get_desc()->get_max_loading_time();
		if(tmp > longest)
		{
			longest = tmp;
		}
	}
	return longest;
}

void convoi_t::calc_min_range()
{
	uint16 min = 0;
	for(int i = 0; i < vehicle_count; i ++)
	{
		const uint16 range = vehicle[i]->get_desc()->get_range();
		if(range > 0 && min == 0)
		{
			min = range;
		}
		else if(range > 0 && range < min)
		{
			min = range;
		}
	}
	min_range = min;
}

bool convoi_t::has_limited_range() const
{
	for (int i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i]->has_limited_range())
		{
			return true;
		}
	}
	return false;
}

uint16 convoi_t::get_min_remaining_range() const
{
	bool found = false;
	uint16 min = 0;
	for (int i = 0; i < vehicle_count; i++)
	{
		if (!vehicle[i]->has_limited_range())
		{
			continue;
		}
		const uint16 remaining = vehicle[i]->get_remaining_range();
		if (!found || remaining < min)
		{
			min = remaining;
			found = true;
		}
	}
	return min;
}

uint64 convoi_t::get_min_remaining_range_steps() const
{
	if (!has_limited_range())
	{
		return UINT64_MAX_VALUE;
	}
	const uint64 steps_per_km = (uint64)welt->get_settings().get_steps_per_km();
	uint64 budget = (uint64)get_min_remaining_range() * steps_per_km;
	const sint64 odometer_remainder = steps_since_last_odometer_increment > 0
		? steps_since_last_odometer_increment : 0;
	if ((uint64)odometer_remainder >= budget)
	{
		return 0;
	}
	budget -= (uint64)odometer_remainder;
	return budget;
}

uint32 convoi_t::get_limiting_replenishment_time() const
{
	uint32 longest = 0;
	for (int i = 0; i < vehicle_count; i++)
	{
		if (!vehicle[i]->has_limited_range())
		{
			continue;
		}
		const uint32 time = vehicle[i]->get_desc()->get_replenishment_seconds();
		if (time > longest)
		{
			longest = time;
		}
	}
	return longest;
}

sint64 convoi_t::get_stored_replenishment_remaining(sint64 now) const
{
	if (state != INITIAL || arrival_time == WAIT_INFINITE
		|| welt->get_settings().get_simplified_maintenance()
		|| all_ranged_vehicles_replenished())
	{
		return 0;
	}
	const uint32 replenishment_seconds = get_limiting_replenishment_time();
	if (replenishment_seconds == 0)
	{
		return 0;
	}
	const sint64 required = welt->get_seconds_to_ticks(replenishment_seconds);
	const sint64 elapsed = now > arrival_time ? now - arrival_time : 0;
	return required > elapsed ? required - elapsed : 0;
}

bool convoi_t::complete_stored_replenishment()
{
	if (state != INITIAL || arrival_time == WAIT_INFINITE
		|| welt->get_settings().get_simplified_maintenance()
		|| all_ranged_vehicles_replenished())
	{
		return false;
	}
	const sint64 now = welt->get_ticks();
	const sint64 required = welt->get_seconds_to_ticks(get_limiting_replenishment_time());
	const sint64 elapsed = now > arrival_time ? now - arrival_time : 0;
	if (elapsed < required)
	{
		return false;
	}
	for (int i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i]->has_limited_range())
		{
			vehicle[i]->reset_replenishment();
		}
	}
	return true;
}

bool convoi_t::all_ranged_vehicles_replenished() const
{
	for (int i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i]->needs_replenishment())
		{
			return false;
		}
	}
	return true;
}

// True on a thread running convoi_t::threaded_step() in builds with worker
// threads. Such a thread may read the shared route cache but must not modify it.
static bool is_route_cache_worker_thread()
{
#ifdef MULTI_THREAD
	return convoy_summary_compute_thread_local;
#else
	return false;
#endif
}


static uint64 calc_coordinate_leg_steps(const koord3d &from, const koord3d &to)
{
	const uint32 dx = (uint32)abs(from.x - to.x);
	const uint32 dy = (uint32)abs(from.y - to.y);
	const uint32 diagonal = min(dx, dy);
	const uint32 straight = max(dx, dy) - diagonal;
	return (uint64)diagonal * vehicle_base_t::get_diagonal_vehicle_steps_per_tile()
		+ (uint64)straight * VEHICLE_STEPS_PER_TILE;
}


static uint64 calc_route_steps(const route_t &route)
{
	uint64 total = 0;
	for (uint32 i = 1; i < route.get_count(); i++)
	{
		total += calc_coordinate_leg_steps(route.at(i - 1), route.at(i));
	}
	return total;
}


const route_distance_cache_t &convoi_t::get_route_distance_cache() const
{
	if (line.is_bound() && line.get_rep() != NULL)
	{
		return line.get_rep()->get_route_distance_cache();
	}
	return own_route_distance_cache;
}


bool convoi_t::find_next_route_stop(const schedule_t *sch, uint8 index, bool reversed, uint8 &next_index,
	bool &next_reversed, uint32 &transitions, uint32 max_steps) const
{
	transitions = 0;
	next_index = index;
	next_reversed = reversed;
	if (sch == NULL || sch->empty() || max_steps == 0)
	{
		return false;
	}
	do
	{
		sch->increment_index(&next_index, &next_reversed);
		transitions++;
		if (transitions > max_steps)
		{
			return false;
		}
	}
	while (!sch->is_route_stop(next_index, owner));
	return true;
}


bool convoi_t::find_previous_route_stop(const schedule_t *sch, uint8 index, bool reversed, uint8 &prev_index,
	bool &prev_reversed) const
{
	if (sch == NULL || sch->empty() || index >= sch->get_count())
	{
		return false;
	}
	const uint32 count = sch->get_count();
	const bool mirrored = sch->is_mirrored();
	const uint32 max_transitions = (mirrored && count > 1) ? (count * 2 - 2) : count;
	uint8 cur_index = index;
	bool cur_reversed = reversed;
	for (uint32 step = 0; step < max_transitions; step++)
	{
		if (!mirrored)
		{
			if (cur_reversed)
			{
				cur_index = (uint8)((cur_index + 1u) % count);
			}
			else
			{
				cur_index = cur_index == 0 ? (uint8)(count - 1u) : (uint8)(cur_index - 1u);
			}
		}
		else if (!cur_reversed)
		{
			if (cur_index == 0)
			{
				return false;
			}
			cur_index--;
		}
		else if (count > 1 && cur_index == (uint8)(count - 2))
		{
			cur_index = (uint8)(count - 1);
			cur_reversed = false;
		}
		else if (cur_index + 1u < count)
		{
			cur_index++;
		}
		else
		{
			return false;
		}
		if (sch->is_route_stop(cur_index, owner))
		{
			prev_index = cur_index;
			prev_reversed = cur_reversed;
			return true;
		}
	}
	return false;
}


bool convoi_t::is_at_route_stop(const schedule_t *sch, uint8 index) const
{
	if (sch == NULL || vehicle_count == 0 || front() == NULL || index >= sch->get_count())
	{
		return false;
	}
	const schedule_entry_t &entry = sch->entries[index];
	const grund_t *entry_ground = welt->lookup(entry.pos);
	if (entry_ground != NULL && entry_ground->get_depot() != NULL)
	{
		const grund_t *here = welt->lookup(front()->get_pos());
		return here != NULL && here->get_depot() == entry_ground->get_depot();
	}
	const halthandle_t halt = haltestelle_t::get_halt(entry.pos, owner);
	if (halt.is_bound())
	{
		return haltestelle_t::get_halt(front()->get_pos(), owner) == halt;
	}
	return front()->get_pos() == entry.pos;
}


bool convoi_t::search_route_leg_steps(const schedule_t *sch, uint8 from_index, uint8 to_index, uint32 &steps)
{
	steps = 0;
	if (sch == NULL || sch->empty() || from_index >= sch->get_count() || to_index >= sch->get_count())
	{
		return false;
	}
	const koord3d from = sch->entries[from_index].pos;
	const koord3d to = sch->entries[to_index].pos;
	if (from == to)
	{
		return true;
	}
	if (vehicle_count == 0 || front() == NULL || is_route_cache_worker_thread())
	{
		return false;
	}
	welt->await_convoy_threads();
	const bool intr_was_enabled = intr_is_enabled();
	intr_disable();
	route_t route;
	const sint32 max_kmh = speed_to_kmh(get_min_top_speed());
	const uint32 axle_load = get_highest_axle_load();
	const bool tall = has_tall_vehicles();
	const uint32 weight_tons = (uint32)(get_weight_summary().weight / 1000);
	const waytype_t wt = front()->get_waytype();
	route_t::route_result_t result = route_t::no_route;
	if (wt == water_wt
		&& front()->get_desc()->get_way_constraints().get_permissive() == 0
		&& shortest_distance(from.get_2d(), to.get_2d()) >= 512)
	{
		const grund_t *start_gr = welt->lookup(from);
		const grund_t *end_gr = welt->lookup(to);
		if (start_gr != NULL && end_gr != NULL && start_gr->is_water() && end_gr->is_water())
		{
			result = route.calc_ocean_route(welt, from, to, front(), max_kmh, tall);
		}
	}
	if (result != route_t::valid_route)
	{
		route.clear();
		// Match the route parameters that convoi_t::drive_to() uses through
		// the vehicle's calc_route override, without its message or state side
		// effects: a road vehicle passes its convoy tile length and a rail
		// vehicle adds 8888 for a reversing destination.
		sint32 tile_length = 0;
		if (wt == road_wt)
		{
			tile_length = get_tile_length();
		}
		else if (wt == track_wt || wt == tram_wt || wt == narrowgauge_wt || wt == maglev_wt || wt == monorail_wt)
		{
			tile_length = (sch->entries[to_index].reverse == 1 ? 8888 : 0) + get_true_tile_length();
		}
		result = route.calc_route(welt, from, to, front(), max_kmh,
			axle_load, tall, tile_length, SINT64_MAX_VALUE, weight_tons);
	}
	if (intr_was_enabled)
	{
		intr_enable();
	}
	if (result != route_t::valid_route && result != route_t::valid_route_halt_too_short)
	{
		return false;
	}
	const uint64 total = calc_route_steps(route);
	if (total >= route_distance_cache_t::INVALID_STEPS)
	{
		return false;
	}
	steps = (uint32)total;
	return true;
}


uint32 convoi_t::fill_route_distance_leg(route_distance_cache_t &cache, const schedule_t *sch, uint8 index, bool reversed)
{
	if (sch == NULL || sch->empty() || index >= sch->get_count() || !sch->is_route_stop(index, owner))
	{
		return route_distance_cache_t::INVALID_STEPS;
	}
	if (!cache.matches_schedule(sch))
	{
		cache.prepare_for_schedule(sch);
	}
	const uint32 count = sch->get_count();
	const uint32 max_transitions = (sch->is_mirrored() && count > 1) ? (count * 2 - 2) : count;
	uint8 cur_index = index;
	bool cur_reversed = reversed;
	uint64 total = 0;
	for (uint32 used = 0; used < max_transitions; used++)
	{
		uint8 next_index = cur_index;
		bool next_reversed = cur_reversed;
		sch->increment_index(&next_index, &next_reversed);
		uint32 segment_steps = 0;
		if (!search_route_leg_steps(sch, cur_index, next_index, segment_steps))
		{
			const uint64 estimate = calc_coordinate_leg_steps(sch->entries[cur_index].pos, sch->entries[next_index].pos);
			segment_steps = estimate >= route_distance_cache_t::INVALID_STEPS
				? route_distance_cache_t::INVALID_STEPS - 1u : (uint32)estimate;
		}
		total += segment_steps;
		if (total >= route_distance_cache_t::INVALID_STEPS)
		{
			total = route_distance_cache_t::INVALID_STEPS - 1u;
		}
		if (sch->is_route_stop(next_index, owner))
		{
			cache.set_leg(index, reversed, (uint32)total, next_index, next_reversed);
			return (uint32)total;
		}
		cur_index = next_index;
		cur_reversed = next_reversed;
	}
	return route_distance_cache_t::INVALID_STEPS;
}


void convoi_t::build_route_distance_cache(const schedule_t *sch, route_distance_cache_t &cache)
{
	cache.clear();
	if (sch == NULL || sch->empty())
	{
		return;
	}
	cache.prepare_for_schedule(sch);
	const uint8 count = sch->get_count();
	for (uint8 i = 0; i < count; i++)
	{
		if (!sch->is_route_stop(i, owner))
		{
			continue;
		}
		fill_route_distance_leg(cache, sch, i, false);
		if (!sch->is_mirrored() || (i != 0 && i != count - 1))
		{
			fill_route_distance_leg(cache, sch, i, true);
		}
	}
}


bool convoi_t::get_route_leg_steps(uint8 index, bool reversed, bool allow_fill, uint32 &steps)
{
	steps = 0;
	if (schedule == NULL || schedule->empty() || vehicle_count == 0 || index >= schedule->get_count())
	{
		return false;
	}
	const bool worker = is_route_cache_worker_thread();
	const bool line_bound = line.is_bound() && line.get_rep() != NULL;
	const schedule_t *owner_schedule = line_bound ? line.get_rep()->get_schedule() : schedule;
	if (owner_schedule == NULL)
	{
		return false;
	}
	if (line_bound
		&& route_distance_cache_t::calc_schedule_signature(owner_schedule)
			!= route_distance_cache_t::calc_schedule_signature(schedule))
	{
		// The line schedule has just changed and this convoy has not applied
		// the new copy yet. Do not touch the line cache for the old schedule.
		return false;
	}
	route_distance_cache_t &cache = line_bound
		? line.get_rep()->access_route_distance_cache() : own_route_distance_cache;
	if (!cache.matches_schedule(schedule))
	{
		if (worker || !allow_fill)
		{
			return false;
		}
		cache.prepare_for_schedule(schedule);
	}
	uint8 expected_next = index;
	bool expected_next_reversed = reversed;
	uint32 expected_transitions = 0;
	const uint32 count = schedule->get_count();
	const uint32 max_transitions = (schedule->is_mirrored() && count > 1) ? (count * 2 - 2) : count;
	if (!find_next_route_stop(schedule, index, reversed, expected_next, expected_next_reversed, expected_transitions, max_transitions))
	{
		return false;
	}
	uint32 value = cache.get_leg(index, reversed, expected_next, expected_next_reversed);
	if (value == route_distance_cache_t::INVALID_STEPS)
	{
		if (worker || !allow_fill)
		{
			return false;
		}
		value = fill_route_distance_leg(cache, schedule, index, reversed);
	}
	if (value == route_distance_cache_t::INVALID_STEPS)
	{
		return false;
	}
	steps = value;
	return true;
}


bool convoi_t::get_next_replenishment_steps(uint8 index, bool reversed, bool allow_fill, uint64 &steps)
{
	steps = 0;
	if (schedule == NULL || schedule->empty() || vehicle_count == 0 || index >= schedule->get_count())
	{
		return false;
	}
	const waytype_t wt = front()->get_waytype();
	const uint16 traction_types = get_traction_types();
	const bool worker = is_route_cache_worker_thread();
	if (!schedule->is_route_stop(index, owner))
	{
		uint8 next_index = index;
		bool next_reversed = reversed;
		return schedule->find_next_replenishment_point_steps(owner, wt, traction_types, index, reversed,
			next_index, next_reversed, steps);
	}
	const uint32 count = schedule->get_count();
	const uint32 max_transitions = (schedule->is_mirrored() && count > 1) ? (count * 2 - 2) : count;
	uint8 walk_index = index;
	bool walk_reversed = reversed;
	uint64 total = 0;
	uint32 remaining = max_transitions;
	while (remaining > 0)
	{
		uint8 next_index = walk_index;
		bool next_reversed = walk_reversed;
		uint32 used = 0;
		if (!find_next_route_stop(schedule, walk_index, walk_reversed, next_index, next_reversed, used, remaining))
		{
			break;
		}
		uint32 leg_steps = 0;
		if (!get_route_leg_steps(walk_index, walk_reversed, allow_fill && !worker, leg_steps))
		{
			uint8 fallback_index = index;
			bool fallback_reversed = reversed;
			return schedule->find_next_replenishment_point_steps(owner, wt, traction_types, index, reversed,
				fallback_index, fallback_reversed, steps);
		}
		total += leg_steps;
		if (schedule->is_replenishment_point(next_index, owner, wt, traction_types))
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


void convoi_t::update_route_cache_after_route()
{
	if (!route_cache_pending)
	{
		return;
	}
	const uint8 from_index = route_cache_from_index;
	const bool from_reversed = route_cache_from_reversed;
	route_cache_pending = false;
	if (schedule == NULL || schedule->empty() || vehicle_count == 0 || from_index >= schedule->get_count())
	{
		return;
	}
	const uint8 destination_index = schedule->get_current_stop();
	if (destination_index >= schedule->get_count())
	{
		return;
	}
	const bool destination_reversed = reverse_schedule;
	const uint32 count = schedule->get_count();
	const uint32 max_transitions = (schedule->is_mirrored() && count > 1) ? (count * 2 - 2) : count;
	uint8 next_index = from_index;
	bool next_reversed = from_reversed;
	uint32 used = 0;
	if (!find_next_route_stop(schedule, from_index, from_reversed, next_index, next_reversed, used, max_transitions)
		|| next_index != destination_index)
	{
		return;
	}
	if (!(schedule->is_mirrored() && count > 1 && (destination_index == 0 || destination_index == count - 1))
		&& next_reversed != destination_reversed)
	{
		return;
	}
	if (route.get_count() == 0 || is_route_cache_worker_thread())
	{
		return;
	}
	const route_infos_t &infos = get_route_infos();
	if (infos.get_count() == 0)
	{
		return;
	}
	const uint32 actual_steps = infos.get_element(infos.get_count() - 1).steps_from_start;
	const bool line_bound = line.is_bound() && line.get_rep() != NULL;
	route_distance_cache_t *cache = NULL;
	if (line_bound)
	{
		const schedule_t *line_schedule = line.get_rep()->get_schedule();
		if (line_schedule == NULL
			|| route_distance_cache_t::calc_schedule_signature(line_schedule)
				!= route_distance_cache_t::calc_schedule_signature(schedule))
		{
			return;
		}
		cache = &line.get_rep()->access_route_distance_cache();
	}
	else
	{
		cache = &own_route_distance_cache;
	}
	if (!cache->matches_schedule(schedule))
	{
		cache->prepare_for_schedule(schedule);
	}
	const uint32 cached = cache->get_leg(from_index, from_reversed, next_index, next_reversed);
	if (cached == route_distance_cache_t::INVALID_STEPS || cached != actual_steps)
	{
		cache->set_leg(from_index, from_reversed, actual_steps, next_index, next_reversed);
	}
}

bool convoi_t::needs_replenishment_at(uint8 index, bool reversed, uint64 distance_to_entry_steps)
{
	if (schedule == NULL || schedule->empty() || vehicle_count == 0 || index >= schedule->get_count())
	{
		return false;
	}
	const waytype_t wt = front()->get_waytype();
	const uint16 traction_types = get_traction_types();
	if (!schedule->is_replenishment_point(index, owner, wt, traction_types))
	{
		return false;
	}
	if (schedule->entries[index].is_flag_set(schedule_entry_t::force_range_stop))
	{
		return !all_ranged_vehicles_replenished();
	}
	if (get_min_range() == 0)
	{
		return false;
	}
	uint64 distance = 0;
	if (!get_next_replenishment_steps(index, reversed, !is_route_cache_worker_thread(), distance))
	{
		// No further facility is reached; replenish here rather than leave
		// the convoy without a point.
		return true;
	}
	const uint64 remaining_steps = get_min_remaining_range_steps();
	if (remaining_steps == UINT64_MAX_VALUE)
	{
		return false;
	}
	return distance_to_entry_steps > remaining_steps || distance > remaining_steps - distance_to_entry_steps;
}

bool convoi_t::needs_replenishment_here()
{
	if (schedule == NULL || schedule->empty() || vehicle_count == 0)
	{
		return false;
	}
	const uint8 index = schedule->get_current_stop();
	if (index >= schedule->get_count())
	{
		return false;
	}
	return needs_replenishment_at(index, reverse_schedule, 0);
}

bool convoi_t::get_next_leg_metres(uint64 &leg_metres)
{
	leg_metres = 0;
	if (schedule == NULL || schedule->empty() || vehicle_count == 0)
	{
		return false;
	}
	const uint8 index = schedule->get_current_stop();
	if (index >= schedule->get_count())
	{
		return false;
	}
	uint64 step_distance = 0;
	if (!get_next_replenishment_steps(index, reverse_schedule, !is_route_cache_worker_thread(), step_distance))
	{
		return false;
	}
	leg_metres = (step_distance * (uint64)welt->get_settings().get_meters_per_tile()) / VEHICLE_STEPS_PER_TILE;
	return true;
}

uint64 convoi_t::schedule_leg_metres(const koord3d &from, const koord3d &to)
{
	return (uint64)shortest_distance(from.get_2d(), to.get_2d())
		* (uint64)welt->get_settings().get_meters_per_tile();
}

uint64 convoi_t::get_depot_to_entry_metres(const koord3d &depot_pos, const depot_t *dep)
{
	if (schedule == NULL || schedule->empty())
	{
		return 0;
	}
	const uint8 index = schedule->get_current_stop();
	if (index >= schedule->get_count())
	{
		return 0;
	}
	const koord3d entry_pos = schedule->entries[index].pos;
	// The first entry is the depot the convoy is leaving: the departure point
	// is that entry, so there is no depot-to-entry leg to add.
	if (dep != NULL)
	{
		const grund_t *entry_ground = welt->lookup(entry_pos);
		if (entry_ground != NULL && entry_ground->get_depot() == dep)
		{
			return 0;
		}
	}
	uint64 step_distance = 0;
	// The depot departure has already calculated the route from the depot to
	// the current entry; reuse it instead of searching again.
	if (route.get_count() > 1
		&& route.front().get_2d() == depot_pos.get_2d()
		&& route.back() == entry_pos)
	{
		step_distance = calc_route_steps(route);
	}
	else
	{
		step_distance = calc_coordinate_leg_steps(depot_pos, entry_pos);
	}
	return (step_distance * (uint64)welt->get_settings().get_meters_per_tile()) / VEHICLE_STEPS_PER_TILE;
}

void convoi_t::complete_replenishment()
{
	// The fuel load covers the next leg plus the reserves. The leg is the
	// route distance from the current visit to the next replenishment point,
	// not the next stop, so a vehicle loaded here can reach the point at
	// which it will next be refuelled.
	uint64 leg_metres = 0;
	const bool leg_known = get_next_leg_metres(leg_metres);
	for (int i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i]->has_limited_range())
		{
			vehicle[i]->reset_replenishment();
		}
		// With no further replenishment point the vehicle is filled to capacity;
		// otherwise it is topped up to the leg load and never reduced below what
		// it already carries.
		vehicle[i]->refuel_for_leg(leg_metres, leg_known);
	}
}

void convoi_t::calc_direction_steps()
{
	// A save can contain a convoy whose vehicles have all been removed; such a
	// convoy is deleted after loading, but rdwr() calculates its direction steps
	// first.
	if (vehicle_count == 0 || vehicle[0] == NULL)
	{
		return;
	}

	const waytype_t wt = vehicle[0]->get_waytype();

	const sint32 top_speed_kmh = speed_to_kmh(get_min_top_speed());
	const sint32 corner_force_divider = (wt != air_wt) ? welt->get_settings().get_corner_force_divider(wt) : 0;
	const sint32 max_limited_radius = ((top_speed_kmh * top_speed_kmh) * corner_force_divider) / 87;
	const sint16 max_tile_steps = (max_limited_radius / welt->get_settings().get_meters_per_tile()) * 2; // This must be multiplied by two because each diagonal step takes two tiles.
	for(int i = 0; i < vehicle_count; i ++)
	{
		vehicle[i]->set_direction_steps(max_tile_steps);
	}
}

// Bernd Gabriel, 18.06.2009: extracted from new_month()
bool convoi_t::calc_obsolescence(uint16 timeline_year_month)
{
	// convoi has obsolete vehicles?
	for(int j = get_vehicle_count(); --j >= 0; ) {
		if (vehicle[j]->get_desc()->is_obsolete(timeline_year_month)) {
			return true;
		}
	}
	return false;
}

uint16 convoi_t::get_average_age()
{
	if (!get_vehicle_count()) { return 0; }
	uint32 total_age = 0;
	for (int j = get_vehicle_count(); --j >= 0; ) {
		total_age += welt->get_current_month() - (uint32)vehicle[j]->get_purchase_time();
	}
	return total_age / get_vehicle_count();
}


void convoi_t::clear_replace()
{
	if(replace)
	{
		replace->decrement_convoys(self);
		replace = NULL;
	}
}

 void convoi_t::set_replace(replace_data_t *new_replace)
 {
	 if(new_replace != NULL && replace != new_replace)
	 {
		 new_replace->increment_convoys(self);
	 }
	 if(replace != NULL)
	 {
		 replace->decrement_convoys(self);
	 }
	 replace = new_replace;
 }

 uint32 convoi_t::apply_livery_scheme()
 {
	 uint32 skipped = 0;
	 for (int i = 0; i < vehicle_count; i++)
	 {
		vehicle_t& v = *vehicle[i];
		// The same ownership test as in vehicle_t::update_livery: a vehicle
		// owned by another player keeps its existing livery.
		if (v.get_owner() != get_owner())
		{
			skipped++;
			continue;
		}
		v.update_livery();
	 }
	 return skipped;
 }

 uint16 convoi_t::get_livery_scheme_index() const
 {
	 if(line.is_bound())
	 {
		 return line->get_livery_scheme_index();
	 }
	 else
	 {
		 return livery_scheme_index;
	 }
 }

uint32 convoi_t::calc_reverse_delay() const
{
	if (front()->get_waytype() == road_wt)
	{
		return welt->get_settings().get_road_reverse_time();
	}

	uint32 reverse_delay;
	uint8 last_loco = get_front_loco_count(vehicle, vehicle_count) - 1;

	switch (get_terminal_shunt_mode(vehicle, vehicle_count)) {
		case change_direction:
			// Multiple unit or similar: quick reverse
			reverse_delay = welt->get_settings().get_unit_reverse_time();
			break;
		case shunting_loco:
			// Locomotives need turntable.
			if (!(front()->get_desc()->is_bidirectional()) ||
				(vehicle[last_loco]->get_desc()->get_basic_constraint_next(vehicle[last_loco]->is_reversed()) & vehicle_desc_t::can_be_head)==0)
			{
				reverse_delay = welt->get_settings().get_turntable_reverse_time()*check_need_turntable(vehicle, vehicle_count);
			}
			else {
				// Loco hauled, no turntable.
				reverse_delay = welt->get_settings().get_hauled_reverse_time();
			}
			break;
		case rearrange:
			// Goods train with brake van - longer reverse time.
			reverse_delay = (welt->get_settings().get_hauled_reverse_time() * 14) / 10;
			break;
		case wye:
		default:
			reverse_delay = welt->get_settings().get_hauled_reverse_time();
			break;
	}

	return reverse_delay;
}

 void convoi_t::book_waiting_times()
 {
	 halthandle_t halt;
	 halt.set_id(last_stop_id);
	 if(!halt.is_bound())
	 {
		 return;
	 }
	 const sint64 current_time = welt->get_ticks();
	 uint16 waiting_minutes;
	 const uint16 airport_wait = front()->get_typ() == obj_t::air_vehicle ? welt->get_settings().get_min_wait_airport() : 0;
	 for(uint8 i = 0; i < vehicle_count; i++)
	 {
		 const uint8 classes_to_check = vehicle[i]->get_desc()->get_number_of_classes();
		 for (uint8 j = 0; j < classes_to_check; j++)
		 {
			 for(auto iter : vehicle[i]->get_cargo(j))
			 {
				 if (iter.get_last_transfer().get_id() == halt.get_id())
				 {
					 waiting_minutes = max(get_waiting_minutes(current_time - iter.arrival_time), airport_wait);
					 // Only times of one minute or larger are registered, to avoid registering zero wait-time when a passenger
					 // alights a convoy and then immediately re-boards that same convoy.
					 if (waiting_minutes > 0)
					 {
#ifdef MULTI_THREAD
						 pthread_mutex_lock(&step_convois_mutex);
#endif
						 halt->add_waiting_time(waiting_minutes, iter.get_zwischenziel(), iter.get_desc()->get_catg_index(), j);
#ifdef MULTI_THREAD
						int error = pthread_mutex_unlock(&step_convois_mutex);
						assert(error == 0);
						(void)error;
#endif
					 }
				 }
			 }
		 }
	}
 }

 void convoi_t::book_departure_time(sint64 time)
 {
	halthandle_t halt;
	halt.set_id(last_stop_id);
	if(halt.is_bound())
	{
		// Only book a departure time if this convoy is at a station/stop.
		departure_data_t dep;
		dep.departure_time = time;
		uint8 schedule_entry = schedule->get_current_stop();
		bool rev_rev = !reverse_schedule;
		// decrement(see negation of reverse_schedule) index until previous halt
		schedule->increment_index_until_next_halt(front()->get_owner(), &schedule_entry, &rev_rev);
		departure_point_t departure_point(schedule_entry, !rev_rev);

		departures.set(departure_point, dep);
		if((schedule->entries[schedule_entry].minimum_loading > 0 || schedule->entries[schedule_entry].is_flag_set(schedule_entry_t::wait_for_time)) && schedule->get_spacing() > 0 && line.is_bound())
		{
			line->book(1, LINE_DEPARTURES);
		}

		// Set the departure time from the current location (which is no longer an estimate).
		halt->set_estimated_departure_time(self.get_id(), time);

		// Estimate arrival and departure times at and from the subsequent stops on the schedule.
		bool rev = reverse_schedule;
		// A mirrored schedule is traversed as its expanded sequence: the two
		// ends are visited once per cycle, not twice.
		const uint16 count = schedule->is_mirrored()
			? (uint16)(schedule->get_count() * 2 - 2)
			: (uint16)schedule->get_count();
		sint64 journey_time_ticks = 0;
		sint64 eta = time;
		sint64 etd = eta;
		vector_tpl<uint16> halts_already_processed;
		const uint32 reverse_delay = calc_reverse_delay();
		schedule->increment_index_until_next_halt(front()->get_owner(), &schedule_entry, &rev);
		for(uint16 i = 0; i < count; i++)
		{
			uint32 journey_time_tenths_minutes = (uint32)journey_times_between_schedule_points.get(departure_point).get_average();
			if(journey_time_tenths_minutes == 0)
			{
				// Journey time uninitialised - use average or estimated average speed instead.
				uint8 next_schedule_entry = schedule_entry;
				schedule->increment_index_until_next_halt(front()->get_owner(), &next_schedule_entry, &rev);
				const koord3d stop1_pos = schedule->entries[schedule_entry].pos;
				const koord3d stop2_pos = schedule->entries[next_schedule_entry].pos;
				const uint16 distance = shortest_distance(stop1_pos.get_2d(), stop2_pos.get_2d());
				const uint32 current_average_speed = (uint32)(get_finance_history(1, convoi_t::CONVOI_AVERAGE_SPEED) > 0 ?
													  get_finance_history(1, convoi_t::CONVOI_AVERAGE_SPEED) :
													   (speed_to_kmh(get_min_top_speed()) >> 1));
				journey_time_tenths_minutes = welt->travel_time_tenths_from_distance(distance, current_average_speed);
			}

			journey_time_ticks = welt->get_seconds_to_ticks(journey_time_tenths_minutes * 6);
			eta = etd;
			eta += journey_time_ticks;
			etd += journey_time_ticks;
			halt = haltestelle_t::get_halt(schedule->entries[schedule_entry].pos, owner);

			if(halt.is_bound() && !halts_already_processed.is_contained(halt.get_id()))
			{
				sint64 earliest_departure_time = eta + current_loading_time;

				if(schedule->entries[schedule_entry].reverse == 1)
				{
					// Add reversing time if this must reverse.
					earliest_departure_time += reverse_delay;
				}

				halt->set_estimated_arrival_time(self.get_id(), eta);
				const schedule_entry_t &future_entry = schedule->entries[schedule_entry];
				const sint64 max_waiting_time = future_entry.waiting_time_shift ? welt->ticks_per_world_month >> (16ll - (sint64)future_entry.waiting_time_shift) : WAIT_INFINITE;
				if((future_entry.minimum_loading > 0 || future_entry.is_flag_set(schedule_entry_t::wait_for_time)) && schedule->get_spacing() > 0)
				{
					sint64 spacing_multiplier = 1;

					// This may not be the next convoy on this line to depart from this forthcoming stop, so the spacing may have to be multiplied.
					for(auto iter : halt->get_estimated_convoy_departure_times())
					{
						const uint16 id = iter.key;
						convoihandle_t tmp_cnv;
						tmp_cnv.set_id(id);
						if(tmp_cnv.is_bound() && tmp_cnv->get_line() == get_line())
						{
							// This is on the same line. Any earlier departure from the target stop is therefore relevant.
							if(iter.value < earliest_departure_time)
							{
								spacing_multiplier ++;
							}
						}
					}

					// Add spacing time. There is a departure from each spaced stop once every this number of ticks.
					const sint64 spacing_ticks = (welt->ticks_per_world_month * 12u) / (sint64)schedule->get_spacing();
					const sint64 spacing_shift = (sint64)future_entry.spacing_shift * welt->ticks_per_world_month / (sint64)welt->get_settings().get_spacing_shift_divisor();

					// Use earliest departure time (ready to depart exactly at the scheduled departure time?)
					const sint64 spacing_ticks_remainder = (earliest_departure_time + spacing_shift) % spacing_ticks;
					if(spacing_multiplier == 0 && spacing_ticks_remainder == 0)
					{
						// The loading and reversing will be added back later
						etd = eta;
					}
					else
					{
						// Calculate the departure time based on the spacing

						const sint64 tmp_etd = ((spacing_ticks - spacing_ticks_remainder) * spacing_multiplier) + earliest_departure_time;

						// The loading time and reverse delay will be added later
						etd = tmp_etd - current_loading_time;
						if (future_entry.reverse == 1)
						{
							etd -= reverse_delay;
						}
					}
				}
				else if(future_entry.minimum_loading > 0 && schedule->get_spacing() == 0)
				{
					if(future_entry.waiting_time_shift)
					{
						etd += max_waiting_time;
					}
					else
					{
						// Add loose estimate for loading to the %
						etd += seconds_to_ticks(900, welt->get_settings().get_meters_per_tile()); // 15 minutes.
					}
				}
				etd += current_loading_time;
			}
			if(schedule->entries[schedule_entry].reverse == 1)
			{
				// Add reversing time if this must reverse.
				etd += reverse_delay;
			}

			if(halt.is_bound() && !halts_already_processed.is_contained(halt.get_id()))
			{
				halt->set_estimated_departure_time(self.get_id(), etd);
				halts_already_processed.append(halt.get_id());
			}

			schedule->increment_index_until_next_halt(front()->get_owner(), &schedule_entry, &rev);
			departure_point.entry = schedule_entry;
			departure_point.reversed = rev;
		}
	}
	else
	{
		dbg->warning("void convoi_t::book_departure_time(sint64 time)", "Cannot find last halt to set departure time");
	}
 }


 uint16 convoi_t::get_waiting_minutes(uint32 waiting_ticks)
 {
	// Waiting time is reduced (2* ...) instead of (3 * ...) because, in real life, people
	// can organise their journies according to timetables, so waiting is more efficient.

	 // NOTE: distance_per_tile is now a percentage figure rather than a floating point - divide by an extra factor of 100.
	//return (2 *welt->get_settings().get_distance_per_tile() * waiting_ticks) / 40960;

	// Note: waiting times now in *tenths* of minutes (hence difference in arithmetic)
	//uint16 test_minutes_1 = ((float)1 / (1 / (waiting_ticks / 4096.0) * 20) *welt->get_settings().get_distance_per_tile() * 600.0F);
	//uint16 test_minutes_2 = (2 *welt->get_settings().get_distance_per_tile() * waiting_ticks) / 409.6;

	//return (welt->get_settings().get_meters_per_tile() * waiting_ticks) / (409600L/2);

	// Feb 2012: Waiting times no longer reduced by 1/3, since connections can now be optimised by players in ways not previously possible,
	// and since many players run very high frequency networks so waiting times rarely need reducing. (Carl Baker)
	return (welt->get_settings().get_meters_per_tile() * waiting_ticks) / (409600L/3);

	//const uint32 value = (2 *welt->get_settings().get_distance_per_tile() * waiting_ticks) / 409.6F;
	//return value <= 65535 ? value : 65535;

	//Old method (both are functionally equivalent, except for reduction in time. Would be fully equivalent if above was 3 * ...):
	//return ((float)1 / (1 / (waiting_ticks / 4096.0) * 20) *welt->get_settings().get_distance_per_tile() * 60.0F);
}

 uint32 convoi_t::calc_current_loading_time(uint16 load_charge)
 {
	if(longest_max_loading_time == longest_min_loading_time || load_charge == 0)
	{
		return longest_min_loading_time;
	}

	sint32 total_capacity = 0;
	for(uint8 i = 0; i < vehicle_count; i ++)
	{
		total_capacity += (sint32)vehicle[i]->get_desc()->get_total_capacity();
		total_capacity += (sint32)vehicle[i]->get_desc()->get_overcrowded_capacity();
	}
	// Multiply this by 2, as goods/passengers can both board and alight, so
	// the maximum load charge is twice the capacity: all alighting, then all
	// boarding.
	total_capacity *= 2;
	const sint32 percentage = ((sint32)load_charge * 100) / total_capacity;
	const sint32 difference = abs((((sint32)longest_max_loading_time - (sint32)longest_min_loading_time)) * percentage) / (sint32)100;
	return (uint32)(difference + (sint32)longest_min_loading_time);
 }

 obj_t::typ convoi_t::get_depot_type() const
 {
	 const waytype_t wt = front()->get_waytype();
	 switch(wt)
	 {
	 case road_wt:
		 return obj_t::strassendepot;
	 case track_wt:
		 return obj_t::bahndepot;
	 case water_wt:
		 return obj_t::schiffdepot;
	 case monorail_wt:
		 return obj_t::monoraildepot;
	 case maglev_wt:
		 return obj_t::maglevdepot;
	 case tram_wt:
		 return obj_t::tramdepot;
	 case narrowgauge_wt:
		 return obj_t::narrowgaugedepot;
	 case air_wt:
		 return obj_t::airdepot;
	 default:
		 dbg->error("obj_t::typ convoi_t::get_depot_type() const", "Invalid waytype: cannot find correct depot type");
		 return obj_t::strassendepot;
	 };
 }

void convoi_t::emergency_go_to_depot(bool show_success, bool maintain)
{
	// First try going to a depot the normal way.
	if(!go_to_depot(false, false, maintain))
	{
		// Teleport to depot if cannot get there by normal means.
		depot_t* dep = welt->lookup(home_depot) ? welt->lookup(home_depot)->get_depot() : NULL;
		if(!dep)
		{
			dep = depot_t::find_depot(this->get_pos(), get_depot_type(), get_owner(), true);
		}
		if(dep)
		{
			// Only do this if a depot can be found, or else a crash will result.

			// Give a different message than the usual depot arrival message.
			cbuffer_t buf;
#ifdef MULTI_THREAD
			pthread_mutex_lock(&step_convois_mutex);
#endif
			if (show_success)
			{
				buf.printf(translator::translate("No route to depot for convoy %s: teleported to depot!"), get_name());
				const vehicle_t* v = front();

				welt->get_message()->add_message(buf, v->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | get_owner()->get_player_nr(), IMG_EMPTY);
			}

			uint16 flags = schedule_entry_t::delete_entry;

			if (maintain)
			{
				flags |= schedule_entry_t::maintain_or_overhaul;
			}
			else
			{
				flags |= schedule_entry_t::store;
			}

			enter_depot(dep, flags);
#ifdef MULTI_THREAD
			int error = pthread_mutex_unlock(&step_convois_mutex);
			assert(error == 0);
			(void)error;
#endif
			// Do NOT do the convoi_arrived here: it's done in enter_depot!

			if (!maintain)
			{
				set_state(INITIAL);
				// A stored convoy restarts from the first schedule entry.
				schedule->set_current_stop(0);
			}
			else if (is_overhaul_due())
			{
				set_state(OVERHAUL);
			}
			else
			{
				set_state(MAINTENANCE);
			}
		}
		else
		{
			// We can't send it to a depot, because there are no appropriate depots.  Destroy it!

			cbuffer_t buf;
#ifdef MULTI_THREAD
			pthread_mutex_lock(&step_convois_mutex);
#endif
			buf.printf( translator::translate("No route and no depot for convoy %s: convoy has been sold!"), get_name() );
			const vehicle_t* v = front();
			welt->get_message()->add_message(buf, v->get_pos().get_2d(),message_t::warnings, PLAYER_FLAG|get_owner()->get_player_nr(), IMG_EMPTY);

			// The player can engineer this deliberately by blowing up depots and tracks, so it isn't always a game error.
			// But it usually is an error, so report it as one.
			dbg->error("void convoi_t::emergency_go_to_depot()", "Could not find a depot to which to send convoy %i", self.get_id() );

			destroy();
#ifdef MULTI_THREAD
			int error = pthread_mutex_unlock(&step_convois_mutex);
			assert(error == 0);
			(void)error;
#endif
		}
	}
}

journey_times_map& convoi_t::get_average_journey_times()
{
	if(line.is_bound())
	{
		return line->get_average_journey_times();
	}
	else
	{
		return average_journey_times;
	}
}


void convoi_t::clear_departures()
{
	departures.clear();
	departures_already_booked.clear();
	journey_times_between_schedule_points.clear();
	journey_times_history.clear();
	clear_estimated_times();
}

sint64 convoi_t::get_stat_converted(int month, convoi_cost_t cost_type) const
{
	sint64 value = financial_history[month][cost_type];
	switch(cost_type) {
		case CONVOI_REVENUE:
		case CONVOI_OPERATIONS:
		case CONVOI_PROFIT:
		case CONVOI_REFUNDS:
		case CONVOI_WAYTOLL:
			value = convert_money(value);
			break;
		default: ;
	}
	return value;
}

uint32 convoi_t::get_load_factor_pax() const
{
	if (goods_catg_index.is_contained(!goods_manager_t::INDEX_PAS)) return 0;

	sint64 total_seat_km=0;
	sint64 total_pax_km=0;
	for (uint8 m = 0; m < MAX_MONTHS; m++) {
		total_seat_km += financial_history[m][CONVOI_CAPACITY];
		total_pax_km += financial_history[m][CONVOI_PAX_DISTANCE];
	}
	return total_seat_km ? (uint32)(1000*total_pax_km / total_seat_km) : 0;
}


// BG, 31.12.2012: virtual methods of lazy_convoy_t:
// Bernd Gabriel, Dec, 25 2009
sint16 convoi_t::get_current_friction()
{
	return get_vehicle_count() > 0 ? get_friction_of_waytype(front()->get_waytype()) : 0;
}


sint32 convoi_t::calc_max_physical_speed(const weight_summary_t &weight)
{
#ifdef MULTI_THREAD
	if (convoy_summary_compute_thread_local)
	{
		// Convoy worker thread: do not write the shared cache (see convoy.h).
		return convoy_t::calc_max_physical_speed(weight);
	}
#endif
	// The force-law solve behind convoy_t::calc_max_physical_speed() is
	// expensive, so reuse the previous result while the weight summary, the
	// mass-weighted rolling numerator and the drag coefficient are unchanged.
	// The numerator and the mass total include the mass distribution, so a load
	// shift between vehicles of different rolling resistance invalidates the
	// result even when the total mass and weight_sin are unchanged.
	const adverse_summary_t &adv = get_adverse_summary();
	if ((is_valid & cd_max_physical_speed)
		&& weight.weight == cached_max_physical_weight.weight
		&& weight.weight_cos == cached_max_physical_weight.weight_cos
		&& weight.weight_sin == cached_max_physical_weight.weight_sin
		&& adv.fr_numerator == cached_max_physical_rolling_numerator
		&& adv.mass_sum == cached_max_physical_mass
		&& adv.cf == cached_max_physical_drag)
	{
		return cached_max_physical_speed;
	}
	const sint32 result = convoy_t::calc_max_physical_speed(weight);
	cached_max_physical_speed = result;
	cached_max_physical_weight = weight;
	cached_max_physical_rolling_numerator = adv.fr_numerator;
	cached_max_physical_mass = adv.mass_sum;
	cached_max_physical_drag = adv.cf;
	is_valid |= cd_max_physical_speed;
	return result;
}

void convoi_t::update_vehicle_summary(vehicle_summary_t &vehicle)
{
	vehicle.clear();
	uint32 count = get_vehicle_count();
	if (count > 0)
	{
		for (const_iterator i = begin(); i != end(); ++i )
		{
			vehicle.add_vehicle(*(*i)->get_desc(), traction_mode);
		}
		vehicle.update_summary(get_vehicle(count-1)->get_desc()->get_length());
	}
}


void convoi_t::update_adverse_summary(adverse_summary_t &adverse)
{
	adverse.clear();
	uint16 count = get_vehicle_count();
	if (count > 0)
	{
		for (const_iterator i = begin(); i != end(); ++i )
		{
			adverse.add_vehicle(**i);
		}
		adverse.finalize(front()->get_waytype());
	}
}


void convoi_t::update_freight_summary(freight_summary_t &freight)
{
	freight.clear();
	for (const_iterator i = begin(); i != end(); ++i )
	{
		freight.add_vehicle(*(*i)->get_desc());
	}
}


void convoi_t::update_weight_summary(weight_summary_t &weight)
{
	weight.weight = 0;
	sint64 sin = 0;
	for (const_iterator i = begin(); i != end(); ++i )
	{
		const vehicle_t &v = **i;
		sint32 kgs = v.get_total_weight();
		weight.weight += kgs;
		sin += kgs * v.get_frictionfactor();
	}
	weight.weight_cos = weight.weight;
	weight.weight_sin = (sin + 500) / 1000;
}


float32e8_t convoi_t::get_brake_summary(/*const float32e8_t &speed*/ /* in m/s */)
{
	float32e8_t force = 0, br = get_adverse_summary().br;
	for (const_iterator i = begin(); i != end(); ++i )
	{
		vehicle_t &v = **i;
		const uint16 bf = v.get_desc()->get_brake_force();
		if (bf != BRAKE_FORCE_UNKNOWN)
		{
			force += bf * (uint32) 1000;
		}
		else
		{
			// Usual brake deceleration is about -0.5 .. -1.5 m/s² depending on vehicle and ground.
			// With F=ma, a = F/m follows that brake force in N is ~= 1/2 weight in kg
			force += br * v.get_total_weight();
		}
	}
	return force;
}


float32e8_t convoi_t::get_force_summary(const float32e8_t &speed /* in m/s */)
{
	sint64 force = 0;

	for (const_iterator i = begin(); i != end(); ++i )
	{
		force += (*i)->get_desc()->get_effective_force_index_for_engine(speed, traction_mode);
	}

	return power_index_to_power(force, welt->get_settings().get_global_force_factor_percent());
}


float32e8_t convoi_t::get_power_summary(const float32e8_t &speed /* in m/s */)
{
	sint64 power = 0;
	for (const_iterator i = begin(); i != end(); ++i )
	{
		power += (*i)->get_desc()->get_effective_power_index_for_engine(speed, traction_mode);
	}
	return power_index_to_power(power, welt->get_settings().get_global_power_factor_percent());
}

void convoi_t::set_physics_probe_traction_mode(vehicle_desc_t::engine_t mode)
{
	traction_mode = mode;
	is_electric = mode == vehicle_desc_t::electric;
	invalidate_vehicle_summary();
}

float32e8_t convoi_t::get_fuel_traction_share(const vehicle_t &vehicle) const
{	const vehicle_desc_t *desc = vehicle.get_desc();
	const uint8 own_mode = desc->get_mode_index(traction_mode);
	if (own_mode == 0xFF || desc->get_mode_power(own_mode) == 0)
	{
		return float32e8_t::zero;
	}
	const float32e8_t speed = get_fuel_step().mid_speed;
	sint64 total_force = 0;
	sint64 own_force = 0;
	uint32 supporters = 0;
	for (const_iterator i = begin(); i != end(); ++i )
	{
		const vehicle_t &v = **i;
		const uint8 mode = v.get_desc()->get_mode_index(traction_mode);
		if (mode == 0xFF || v.get_desc()->get_mode_power(mode) == 0)
		{
			continue;
		}
		const uint32 force = v.get_desc()->get_effective_force_index_for_engine(speed, traction_mode);
		total_force += force;
		supporters++;
		if (&v == &vehicle)
		{
			own_force = force;
		}
	}
	if (supporters <= 1)
	{
		return own_force > 0 ? float32e8_t::one : float32e8_t::zero;
	}
	if (total_force <= 0)
	{
		return float32e8_t::zero;
	}
	return float32e8_t((sint32)own_force, (sint32)total_force);
}
// BG, 31.12.2012: end of virtual methods of lazy_convoy_t

void convoi_t::clear_estimated_times()
{
	if(!schedule)
	{
		return;
	}
	halthandle_t halt;
	uint8 entry = schedule->get_current_stop();
	bool rev = reverse_schedule;
	// A mirrored schedule is traversed as its expanded sequence, so one cycle
	// covers both legs, not one pass over the stored entries.
	const int count = schedule->is_mirrored()
		? (int)(schedule->get_count() * 2 - 2)
		: (int)schedule->get_count();
	for(int i = 0; i < count; i++)
	{
		halt = haltestelle_t::get_halt(schedule->entries[entry].pos, owner);

		if(halt.is_bound())
		{
			halt->clear_estimated_timings(self.get_id());
		}

		schedule->increment_index(&entry, &rev);
	}
}

void convoi_t::calc_classes_carried()
{
	if (welt->is_destroying())
	{
		// Some of the data below may already have been destroyed
		// if the world is shutting down
		return;
	}

	passenger_classes_carried.clear();
	mail_classes_carried.clear();

	for (const_iterator i = begin(); i != end(); ++i)
	{
		const vehicle_t &v = **i;
		for (uint8 j = 0; j < max(goods_manager_t::passengers->get_number_of_classes(), goods_manager_t::mail->get_number_of_classes()); j++)
		{
			if (v.get_desc()->get_freight_type()->get_catg_index() == goods_manager_t::INDEX_PAS)
			{
				if (v.get_fare_capacity(j) > 0)
				{
					passenger_classes_carried.append_unique(j);
				}
			}

			if (v.get_desc()->get_freight_type()->get_catg_index() == goods_manager_t::INDEX_MAIL)
			{
				if (v.get_fare_capacity(j) > 0)
				{
					mail_classes_carried.append_unique(j);
				}
			}
		}
	}
	// update dialog
	vehicle_class_manager_t *win = dynamic_cast<vehicle_class_manager_t*>(win_get_magic((ptrdiff_t)(magic_class_manager + self.get_id())));
	if (win) {
		win->recalc_income();
	}
}

uint16 convoi_t::get_total_cargo() const
{
	uint16 sum = 0;
	for (uint8 i = 0; i < vehicle_count; i++) {
		sum += vehicle[i]->get_total_cargo();
	}
	return sum;
}

uint16 convoi_t::get_cargo_max() const
{
	uint16 sum = 0;
	for (uint8 i = 0; i < vehicle_count; i++) {
		sum += vehicle[i]->get_cargo_max();
	}
	return sum;
}

uint16 convoi_t::get_total_cargo_by_fare_class(uint8 catg, uint8 g_class) const
{
	if ((catg == goods_manager_t::INDEX_PAS && g_class >= goods_manager_t::passengers->get_number_of_classes())
		|| (catg == goods_manager_t::INDEX_MAIL && g_class >= goods_manager_t::mail->get_number_of_classes()))
	{
		return 0;
	}
	else if (catg != goods_manager_t::INDEX_PAS && catg != goods_manager_t::INDEX_MAIL && g_class > 0) {
		return 0; // freight does not have classes
	}

	uint16 sum = 0;
	const uint8 classes = catg == goods_manager_t::INDEX_PAS ? goods_manager_t::passengers->get_number_of_classes() : goods_manager_t::mail->get_number_of_classes();
	for (const_iterator i = begin(); i != end(); ++i)
	{
		const vehicle_t &v = **i;
		if (v.get_cargo_type()->get_catg_index() != catg) {
			continue;
		}
		if (catg == goods_manager_t::INDEX_PAS || catg == goods_manager_t::INDEX_MAIL) {
			for (uint8 c = 0; c < classes; c++) {
				if (v.get_reassigned_class(c) == g_class)
				{
					sum += v.get_total_cargo_by_class(c);
				}
			}
		}
		else
		{
			sum += v.get_total_cargo_by_class(0);
		}
	}
	return sum;
}

uint16 convoi_t::get_unique_fare_capacity(uint8 catg, uint8 g_class) const
{
	if (catg == goods_manager_t::INDEX_PAS) {
		if (g_class >= goods_manager_t::passengers->get_number_of_classes()) { return 0; }
		if (!passenger_classes_carried.is_contained(g_class)) { return 0; };
	}
	else if (catg == goods_manager_t::INDEX_MAIL) {
		if (g_class >= goods_manager_t::mail->get_number_of_classes()) { return 0; }
		if (!mail_classes_carried.is_contained(g_class)) { return 0; };
	}
	else if(g_class>0){
		return 0; // freight does not have classes
	}

	uint16 sum = 0;
	for (const_iterator i = begin(); i != end(); ++i)
	{
		const vehicle_t &v = **i;
		if (v.get_cargo_type()->get_catg_index() != catg) {
			continue;
		}
		sum += v.get_fare_capacity(g_class);
	}
	return sum;
}

bool convoi_t::carries_this_or_lower_class(uint8 catg, uint8 g_class) const
{
	if (catg != goods_manager_t::INDEX_PAS && catg != goods_manager_t::INDEX_MAIL)
	{
		return true;
	}

	// If there are consist orders, read the data for this from the consist orders,
	// not this individual consist.

	if (schedule->has_consist_orders())
	{
		return schedule->min_class_carried(catg) <= g_class;
	}
	else // If there are no consist orders, use the actual current consist
	{
		// Passengers may board vehicles of a lower, but not a higher, class
		if (catg == goods_manager_t::INDEX_PAS)
		{
			for (auto i : passenger_classes_carried)
			{
				if (i <= g_class)
				{
					return true;
				}
			}
		}
		else
		{
			for (auto i : mail_classes_carried)
			{
				if (i <= g_class)
				{
					return true;
				}
			}
		}
	}

	return false;
}

bool convoi_t::carries_this_category(uint8 catg_index) const
{
	if (schedule->has_consist_orders())
	{
		return schedule->carries_catg(catg_index);
	}
	else
	{
		return get_goods_catg_index().is_contained(catg_index);
	}
}

bool convoi_t::is_maintenance_needed() const
{
	if(welt->get_settings().get_simplified_maintenance())
	{
		return false;
	}
	for (const_iterator i = begin(); i != end(); ++i)
	{
		const vehicle_t &v = **i;
		if (v.is_maintenance_needed())
		{
			return true;
		}
	}
	return false;
}

bool convoi_t::is_maintenance_urgently_needed() const
{
	if(welt->get_settings().get_simplified_maintenance())
	{
		return false;
	}
	for (const_iterator i = begin(); i != end(); ++i)
	{
		const vehicle_t &v = **i;
		if (v.is_maintenance_urgently_needed())
		{
			return true;
		}
	}
	return false;
}

bool convoi_t::is_overhaul_due() const
{
	if(welt->get_settings().get_simplified_maintenance())
	{
		return false;
	}
	for (const_iterator i = begin(); i != end(); ++i)
	{
		const vehicle_t &v = **i;
		if (v.is_overhaul_due())
		{
			return true;
		}
	}
	return false;
}

bool convoi_t::can_afford_overhaul_visit() const
{
	for (const_iterator i = begin(); i != end(); ++i)
	{
		const vehicle_t &v = **i;
		if (v.is_overhaul_due() && !v.get_do_not_overhaul() && !v.can_afford_overhaul())
		{
			return false;
		}
	}
	return true;
}

void convoi_t::update_conditional_depot_state()
{
	if (!conditional_depot_present || !schedule)
	{
		return;
	}
	if (!conditional_depot_decided)
	{
		conditional_depot_decided = true;
		conditional_depot_visit = is_maintenance_needed()
			&& (is_maintenance_urgently_needed() || can_afford_overhaul_visit());
	}
	if (conditional_depot_visit)
	{
		return;
	}
	uint8 depot_index;
	bool depot_reversed;
	uint64 distance_steps;
	if (!find_next_depot_visit(depot_index, depot_reversed, distance_steps)
		|| !schedule->entries[depot_index].is_flag_set(schedule_entry_t::conditional_skip))
	{
		return;
	}
	// At the last halt before a conditional depot, take the visit if the
	// convoy would otherwise leave without enough range for the next
	// replenishment point. This also discharges the load at this halt through
	// get_conditional_depot_visit(), as a maintenance visit does.
	if ((is_maintenance_urgently_needed() || can_afford_overhaul_visit())
		&& (!line.is_bound() || line->has_depot_maintenance_slot(schedule->entries[depot_index].pos, this))
		&& needs_replenishment_at(depot_index, depot_reversed, distance_steps))
	{
		conditional_depot_visit = true;
	}
}

void convoi_t::reset_conditional_depot_state()
{
	conditional_depot_present = false;
	conditional_depot_decided = false;
	conditional_depot_visit = false;
	if (!schedule || schedule->empty())
	{
		return;
	}
	for (uint8 i = 0; i < schedule->get_count(); i++)
	{
		const schedule_entry_t &entry = schedule->entries[i];
		if (!entry.is_flag_set(schedule_entry_t::conditional_skip))
		{
			continue;
		}
		const grund_t *gr = welt->lookup(entry.pos);
		if (gr && gr->get_depot())
		{
			conditional_depot_present = true;
			return;
		}
	}
}

bool convoi_t::find_next_depot_visit(uint8 &depot_index, bool &depot_reversed, uint64 &distance_steps)
{
	distance_steps = 0;
	if (!schedule || schedule->empty())
	{
		return false;
	}
	const uint32 count = schedule->is_mirrored()
		? (uint32)(schedule->get_count() * 2 - 2)
		: (uint32)schedule->get_count();
	uint8 index = schedule->get_current_stop();
	bool reverse = reverse_schedule;
	if (index >= schedule->get_count())
	{
		return false;
	}
	if (!schedule->is_route_stop(index, owner))
	{
		uint8 previous_entry = index;
		for (uint32 i = 0; i < count; i++)
		{
			schedule->increment_index(&index, &reverse);
			const schedule_entry_t &entry = schedule->entries[index];
			distance_steps += calc_coordinate_leg_steps(schedule->entries[previous_entry].pos, entry.pos);
			previous_entry = index;
			const grund_t *gr = welt->lookup(entry.pos);
			if (gr && gr->get_depot())
			{
				depot_index = index;
				depot_reversed = reverse;
				return true;
			}
			if (haltestelle_t::get_halt(entry.pos, owner).is_bound())
			{
				return false;
			}
		}
		return false;
	}
	uint32 remaining = count;
	while (remaining > 0)
	{
		uint8 next_index = index;
		bool next_reversed = reverse;
		uint32 used = 0;
		if (!find_next_route_stop(schedule, index, reverse, next_index, next_reversed, used, remaining))
		{
			break;
		}
		uint32 leg_steps = 0;
		if (get_route_leg_steps(index, reverse, true, leg_steps))
		{
			distance_steps += leg_steps;
		}
		else
		{
			uint8 est_index = index;
			bool est_reversed = reverse;
			for (uint32 t = 0; t < used; t++)
			{
				const uint8 from_index = est_index;
				schedule->increment_index(&est_index, &est_reversed);
				distance_steps += calc_coordinate_leg_steps(schedule->entries[from_index].pos, schedule->entries[est_index].pos);
			}
		}
		const schedule_entry_t &entry = schedule->entries[next_index];
		const grund_t *gr = welt->lookup(entry.pos);
		if (gr && gr->get_depot())
		{
			depot_index = next_index;
			depot_reversed = next_reversed;
			return true;
		}
		if (haltestelle_t::get_halt(entry.pos, owner).is_bound())
		{
			return false;
		}
		index = next_index;
		reverse = next_reversed;
		remaining -= used;
	}
	return false;
}

bool convoi_t::is_last_halt_before_depot()
{
	uint8 depot_index;
	bool depot_reversed;
	uint64 distance_steps;
	return find_next_depot_visit(depot_index, depot_reversed, distance_steps);
}

void convoi_t::report_unaffordable_overhaul_held(const koord &pos) const
{
	if (!get_owner())
	{
		return;
	}
	cbuffer_t buf;
	buf.printf(translator::translate("Convoy %s cannot afford the overhaul and is held in the depot."), get_name());
	welt->get_message()->add_message(buf, pos, message_t::warnings, PLAYER_FLAG | get_owner()->get_player_nr(), IMG_EMPTY);
}

void convoi_t::check_departure(halthandle_t halt)
{
	// The schedule has not yet been advanced.

	const bool wait_for_time = state == LAYOVER || (schedule->get_current_entry().is_flag_set(schedule_entry_t::wait_for_time) && schedule->get_spacing()); // The last condition is necessary because it is possible in principle for a convoy on a line to diverge in its schedule from that line.

	const sint64 now = welt->get_ticks();
	if(arrival_time > now || arrival_time == WAIT_INFINITE)
	{
		// This is a workaround for an odd bug the origin of which is as yet unclear.
		go_on_ticks = WAIT_INFINITE;
		arrival_time = now;
		if (arrival_time < WAIT_INFINITE)
		{
			dbg->warning("void convoi_t::hat_gehalten(halthandle_t halt)", "Arrival time in the future for %s at %s", get_name(), halt.is_bound() ? halt->get_name() : "not a stop");
		}
	}
	const sint64 reversing_time = schedule->get_current_entry().reverse > 0 ? (sint64)calc_reverse_delay() : 0ll;
	bool running_late = false;
	sint64 go_on_ticks_waiting = WAIT_INFINITE;
	// Replenishment overlaps loading: the stop lasts at least the limiting
	// replenishment time, so the departure deadline is the later of the two.
	const sint64 replenishment_time = state == REPLENISHING
		? welt->get_seconds_to_ticks(get_limiting_replenishment_time())
		: 0;
	const sint64 service_time = max((sint64)current_loading_time, replenishment_time);
	const sint64 earliest_departure_time = arrival_time + (service_time - reversing_time);
	if(go_on_ticks == WAIT_INFINITE)
	{
		if(haltestelle_t::get_halt(get_pos(), get_owner()) != haltestelle_t::get_halt(schedule->get_current_entry().pos, get_owner()))
		{
			// Sometimes, for some reason, the loading method is entered with the wrong schedule entry. Make sure that this does not cause
			// convoys to become stuck trying to get a full load at stops where this is not possible (freight consumers, etc.).
			loading_limit = 0;
		}
		if((!loading_limit || loading_level >= loading_limit) && !wait_for_time)
		{
			// Simple case: do not wait for a full load or a particular time.
			go_on_ticks = std::max(earliest_departure_time, arrival_time);
		}
		else
		{
			// Wait for a % load or a spacing slot.
			sint64 go_on_ticks_spacing = WAIT_INFINITE;

			if(line.is_bound() && schedule->get_spacing() && line->count_convoys())
			{
				// The spacing is departures per year, so the yearly tick count is the interval numerator.
				const sint64 spacing = (welt->ticks_per_world_month * 12u) / (sint64)schedule->get_spacing();
				const sint64 spacing_shift = (sint64)schedule->get_current_entry().spacing_shift * welt->ticks_per_world_month / (sint64)welt->get_settings().get_spacing_shift_divisor();
				const sint64 wait_from_ticks = ((now + reversing_time - spacing_shift) / spacing) * spacing + spacing_shift; // remember, it is integer division
				sint64 queue_pos = halt.is_bound() ? halt->get_queue_pos(self) : 1ll;
				go_on_ticks_spacing = (wait_from_ticks + spacing * queue_pos) - reversing_time;
			}

			if(schedule->get_current_entry().waiting_time_shift > 0)
			{
				// Maximum wait time
				go_on_ticks_waiting = now + (welt->ticks_per_world_month >> (16ll - (sint64)schedule->get_current_entry().waiting_time_shift)) - (sint64)reversing_time;
			}

			if (schedule->get_spacing() && !line.is_bound())
			{
				// Spacing should not be possible without a line, but this can occasionally occur. Without this, the convoy will wait forever.
				go_on_ticks_spacing = earliest_departure_time;
			}

			go_on_ticks = std::min(go_on_ticks_spacing, go_on_ticks_waiting);
			go_on_ticks = std::max(earliest_departure_time, go_on_ticks);
			running_late = wait_for_time && (go_on_ticks_waiting < go_on_ticks_spacing);
			if(running_late)
			{
				go_on_ticks = earliest_departure_time;
			}
		}
	}

	if (withdraw && (loading_level == 0 || goods_catg_index.empty())
		&& state != INITIAL && !convoi_t::is_inside_depot_state(state))
	{
		// Withdraw to a depot instead of selling the empty Convoy.
		const grund_t *gr = schedule ? welt->lookup(schedule->get_current_entry().pos) : NULL;
		if (!gr || !gr->get_depot())
		{
			go_to_depot(false, false, true);
		}
	}

	// loading is finished => maybe drive on
	bool can_go = false;

	// We must exit the layover if this is a timed layover long enough in advance to allow loading to occur (otherwise this is an exploit)
	if (state == LAYOVER && wait_for_time && (running_late && now > arrival_time + (std::max((sint64)current_loading_time, reversing_time)) || (now > go_on_ticks - (std::max((sint64)current_loading_time, reversing_time)))))
	{
		exit_layover();
	}

	can_go = loading_level >= loading_limit && (now >= go_on_ticks || !wait_for_time);
	//can_go = can_go || (now >= go_on_ticks_waiting && !wait_for_time); // This is pre-14 August 2016 code
	can_go = can_go || (now >= go_on_ticks && !wait_for_time);
	can_go = can_go || running_late;
	can_go = can_go || no_load;
	can_go = can_go && state != WAITING_FOR_CLEARANCE && state != WAITING_FOR_CLEARANCE_ONE_MONTH && state != WAITING_FOR_CLEARANCE_TWO_MONTHS;
	can_go = can_go && now > earliest_departure_time;
	if(can_go) {
		// Advance schedule
		advance_schedule();
		if (state == LAYOVER || state == SHUNTING)
		{
			exit_layover();
		}
		set_state(ROUTING_1);
		//dbg->message("void convoi_t::hat_gehalten(halthandle_t halt)", "Convoy %s departing from stop %s at step %i. Its departure time is calculated as %ll", get_name(), halt.is_bound() ? halt->get_name() : "unknown", welt->get_steps(), go_on_ticks);
	}

	// reset the wait_lock
	if(state == ROUTING_1)
	{
		wait_lock = 0;
	}
	else if (state != WAITING_FOR_CLEARANCE && state != WAITING_FOR_CLEARANCE_ONE_MONTH && state != WAITING_FOR_CLEARANCE_TWO_MONTHS)
	{
		const sint64 divider = state == LAYOVER ? 1ll : 2ll;
		if (loading_limit > 0 && !wait_for_time)
		{
			wait_lock = (sint32) ((earliest_departure_time - now) / divider);
		}
		else
		{
			wait_lock = (sint32) ((go_on_ticks - now) / divider);
		}
		// The random extra wait here is designed to avoid processing every convoy at once
		wait_lock += (sint32)(self.get_id()) % 1024;
		if (wait_lock < 0 )
		{
			wait_lock = 0;
		}
		else if(wait_lock > 8192 && go_on_ticks == WAIT_INFINITE)
		{
			// This is needed because the above calculation (from Standard) produces excessively
			// large numbers on occasions due to the conversion in Extended of certain values
			// (karte_t::ticks and go_on_ticks) to sint64. It would be better ultimately to fix that,
			// but this seems to work for now.
			wait_lock = 8192;
		}
	}
}

/*
 * Functions to yield lane space to vehicles on passing lane.
 * More natural movement controll is desired!
 * @author THLeaderH
 */
void convoi_t::yield_lane_space()
{
	// we do not allow lane yielding when the end of route is close.
	if(  akt_speed > kmh_to_speed(20)  &&  front()->get_route_index() < get_route()->get_count() - 4u  ) {
		yielding_quit_index = front()->get_route_index() + 3u;
	}
}

bool convoi_t::calc_lane_affinity(uint8 lane_affinity_sign)
{
	if(  lane_affinity_sign!=0  &&  lane_affinity_sign<4  ) {
		uint16 test_index = front()->get_route_index();
		while(  test_index < route.get_count()  ) {
			grund_t *gr = welt->lookup(route.at(test_index));
			if(  !gr  ) {
				// way (weg) not existent (likely destroyed)
				return false;
			}
			strasse_t *str = (strasse_t *)gr->get_weg(road_wt);
			if(  !str  ||  gr->get_top() > 250  ||  str->get_overtaking_mode() > oneway_mode  ) {
				// too many cars here or no street or not one-way road
				return false;
			}
			ribi_t::ribi str_ribi = str->get_ribi_unmasked();
			if(  str_ribi == ribi_t::all  ||  ribi_t::is_threeway(str_ribi)  ) {
				// It's a intersection.
				if(  test_index == 0  ||  test_index == route.get_count() - 1  ) {
					// cannot calculate prev_dir or next_dir
					return false;
				}
				ribi_t::ribi prev_dir = vehicle_base_t::calc_direction(welt->lookup(route.at(test_index-1))->get_pos(),welt->lookup(route.at(test_index))->get_pos());
				ribi_t::ribi next_dir = vehicle_base_t::calc_direction(welt->lookup(route.at(test_index))->get_pos(),welt->lookup(route.at(test_index+1))->get_pos());
				ribi_t::ribi str_left = (ribi_t::rotate90l(prev_dir) & str_ribi) == 0 ? prev_dir : ribi_t::rotate90l(prev_dir);
				ribi_t::ribi str_right = (ribi_t::rotate90(prev_dir) & str_ribi) == 0 ? prev_dir : ribi_t::rotate90(prev_dir);
				if(  next_dir == str_left  &&  (lane_affinity_sign & 1) != 0  ) {
					// fix to left lane
					if(  welt->get_settings().is_drive_left()  ) {
						lane_affinity = -1;
					}
					else {
						lane_affinity = 1;
					}
					lane_affinity_end_index = test_index;
					return true;
				}
				else if(  next_dir == str_right  &&  (lane_affinity_sign & 2) != 0  ) {
					// fix to right lane
					if(  welt->get_settings().is_drive_left()  ) {
						lane_affinity = 1;
					}
					else {
						lane_affinity = -1;
					}
					lane_affinity_end_index = test_index;
					return true;
				}
				else {
					return false;
				}
			}
			test_index++;
		}
	}
	return false;
}

void convoi_t::reflesh(sint8 prev_tiles_overtaking, sint8 current_tiles_overtaking) {
	if(  front()  &&  front()->get_waytype()==road_wt  &&  (prev_tiles_overtaking==0)^(current_tiles_overtaking==0)  ){
		for(uint8 i=0; i<vehicle_count; i++) {
			road_vehicle_t* rv = dynamic_cast<road_vehicle_t*>(vehicle[i]);
			if(rv && !rv->get_flag(obj_t::dirty)  ) {
				rv->mark_image_dirty( rv->get_image(), 0 );
				rv->set_flag( obj_t::dirty );
			}
		}
	}
}

bool convoi_t::all_vehicles_are_buildable() const
{
	for (uint32 i = 0; i < vehicle_count; i++)
	{
		if(get_vehicle(i)->get_desc()->is_available_only_as_upgrade())
		{
			return false;
		}
		if(!welt->get_settings().get_allow_buying_obsolete_vehicles() && get_vehicle(i)->get_desc()->is_obsolete(welt->get_timeline_year_month()))
		{
			return false;
		}
	}
	return true;
}

// count the number of the front side powered chunk
template <typename vehicle_collection> uint8 convoi_t::get_front_loco_count(vehicle_collection const &vehicles, uint8 vehicle_count)
{
	uint8 loco_count = 0;
	bool this_group_has_power = false;

	for (uint32 i = 0; i < vehicle_count; ++i)
	{
		if (vehicles[i] == NULL) break;
		const vehicle_desc_t *veh_type = vehicles[i]->get_desc();
		if (veh_type->get_power()) {
			this_group_has_power = true;
		}
		// not a locomotive group
		if (loco_count && (veh_type->get_capacity() || veh_type->get_overcrowded_capacity())) {
			return loco_count;
		}
		if ((veh_type->get_basic_constraint_next(vehicles[i]->is_reversed()) & vehicle_desc_t::can_be_tail) && this_group_has_power) {
			// seems independent locomotive group. check next group...
			loco_count = i+1;
			this_group_has_power = false;
		}
	}
	return loco_count;
}

template <typename vehicle_collection> uint8 convoi_t::get_terminal_shunt_mode(vehicle_collection const &vehicles, uint8 vehicle_count)
{
	const uint8 last = vehicle_count-1;
	if (!vehicles[last]->get_desc()->is_bidirectional()) {
		return wye;
	}

	const bool need_turn_table = !vehicles[0]->get_desc()->is_bidirectional();

	if (vehicles[0]->get_waytype() == track_wt || vehicles[0]->get_waytype() == tram_wt || vehicles[0]->get_waytype() == narrowgauge_wt || vehicles[0]->get_waytype() == maglev_wt || vehicles[0]->get_waytype() == monorail_wt)
	{

		if (!need_turn_table && vehicles[last]->get_desc()->get_basic_constraint_next(vehicles[last]->is_reversed()) & vehicle_desc_t::can_be_head)
		{
			return change_direction; // has a cab on both side. = no shunting
		}
		if (check_new_tail(vehicles, get_front_loco_count(vehicles, vehicle_count), vehicle_count)==0) {
			// can not headshunt because convoy does not have a new tail car candidate
			return wye;
		}
		// well, determine the headshunting type...

		// check loco's next side
		const uint8 next_loco = get_front_loco_count(vehicles, vehicle_count);
		if (vehicles[next_loco]->get_desc()->get_basic_constraint_prev(vehicles[next_loco]->is_reversed()) & vehicle_desc_t::can_be_tail)
		{
			// Both sides of remain coaces/wagons are can be at the tail end
			return shunting_loco;
		}
		else {
			// It is necessary to shunt unpowerd vehicles(wagon/coach) formation
			return rearrange;
		}
	}
	else {
		return wye;
	}

	return wye;
}

// Find the next "tail" vehicle other than the locomotive, and return that car's current position(number from front).
// Pass the number of locomotives in the argument.
// If it returns 0, it indicates that there is no existence. @Ranran
template <typename vehicle_collection> uint8 convoi_t::check_new_tail(vehicle_collection const &vehicles, uint8 start, uint8 vehicle_count)
{
	for (uint32 i = start; i < vehicle_count; ++i)
	{
		if (vehicles[i] == NULL) break;
		if (!vehicles[i]->get_desc()->is_bidirectional()) {
			continue;
		}
		if (vehicles[i]->get_desc()->get_basic_constraint_prev(vehicles[i]->is_reversed()) & vehicle_desc_t::can_be_tail) {
			return i;
		}
	}
	return 0;
}

// calculation(auto remove) algorithm is based on tool_change_depot_t::init - "r"
uint8 convoi_t::calc_auto_removal_length(uint8 car_no) const
{
	uint8 len = 0;
	int nr = car_no;

	// check rear side
	while (nr < get_vehicle_count()) {
		const vehicle_desc_t *info = vehicle[nr]->get_desc();
		len += info->get_length();
		nr++;
		if (info->get_trailer_count() != 1) {
			break;
		}
	}

	// check front side
	nr = car_no;
	while (nr > 0) {
		const vehicle_desc_t *info = vehicle[nr-1]->get_desc();
		if (info->get_trailer_count() != 1) {
			return len;
		}
		len += info->get_length();
		nr--;
	}
	return len;
}

uint8 convoi_t::get_auto_removal_vehicle_count(uint8 car_no) const
{
	uint8 cnt = 0;
	int nr = car_no;

	// check rear side
	while (nr < get_vehicle_count()) {
		const vehicle_desc_t *info = vehicle[nr]->get_desc();
		cnt++;
		nr++;
		if (info->get_trailer_count() != 1) {
			break;
		}
	}

	// check front side
	nr = car_no;
	while (nr > 0) {
		const vehicle_desc_t *info = vehicle[nr - 1]->get_desc();
		if (info->get_trailer_count() != 1) {
			return cnt;
		}
		cnt++;
		nr--;
	}
	return cnt;
}


// Currently this is used to determine if neighboring vehicles are in intermediate side each other.
// They are considered identical groups when reversing convoy.
uint8 convoi_t::check_couple_constraint_level(uint8 car_no, bool rear_side) const
{
	uint8 constraint_level = free;
	if (car_no == 0 && !rear_side) {
		if (vehicle[0]->get_desc()->get_basic_constraint_prev(vehicle[0]->is_reversed()) & vehicle_desc_t::unconnectable) {
			return unconnectable;
		}
		return free;
	}
	if (car_no > vehicle_count - 2 && rear_side) {
		if (vehicle[vehicle_count-1]->get_desc()->get_basic_constraint_next(vehicle[vehicle_count - 1]->is_reversed()) & vehicle_desc_t::unconnectable) {
			return unconnectable;
		}
		return free;
	}

	const uint8 a = rear_side ? car_no : car_no - 1;
	const uint8 b = rear_side ? car_no + 1 : car_no;
	const uint8 end_a = vehicle[a]->get_desc()->get_basic_constraint_next(vehicle[a]->is_reversed());
	const uint8 end_b = vehicle[b]->get_desc()->get_basic_constraint_prev(vehicle[b]->is_reversed());
	if (end_a & vehicle_desc_t::unknown_constraint || end_b & vehicle_desc_t::unknown_constraint) {
		return free;
	}

	if (!end_a && !end_b) {
		constraint_level = both_intermediate;
	}else if ((end_a & vehicle_desc_t::can_be_head || end_a & vehicle_desc_t::can_be_tail) && (end_b & vehicle_desc_t::can_be_head || end_b & vehicle_desc_t::can_be_tail)) {
		constraint_level = head_and_tail;
	}
	else {
		constraint_level = half_intermediate;
	}
	if (end_a & vehicle_desc_t::intermediate_unique) {
		constraint_level = one_sided_partner;
	}
	if (end_b & vehicle_desc_t::intermediate_unique) {
		constraint_level = constraint_level == one_sided_partner ? unique_partner : one_sided_partner;
	}
	return constraint_level;
}

// return powered vehicle count if the front side locomotives need a turntable. Also supports double heading.
// 0 = turtable is not necessary
template <typename vehicle_collection> uint8 convoi_t::check_need_turntable(vehicle_collection const &vehicles, uint8 vehicle_count)
{
	if (get_terminal_shunt_mode(vehicles, vehicle_count) == wye || get_terminal_shunt_mode(vehicles, vehicle_count) == change_direction) { return 0; }

	uint8 one_directional_powered_veh = 0;
	if (vehicles[0]->get_waytype() == track_wt || vehicles[0]->get_waytype() == tram_wt || vehicles[0]->get_waytype() == narrowgauge_wt || vehicles[0]->get_waytype() == maglev_wt || vehicles[0]->get_waytype() == monorail_wt)
	{
		for (uint32 i = 0; i < get_front_loco_count(vehicles, vehicle_count); ++i)
		{
			if (vehicles[i] == NULL) break;
			if (!vehicles[i]->get_desc()->is_bidirectional() && vehicles[i]->get_desc()->get_power()) {
				one_directional_powered_veh++;
			}
		}
	}
	return one_directional_powered_veh;
}


sint16 convoi_t::get_car_numbering(uint8 car_no) const
{
	// Currently does not distinguish the last (pushing) locomotive or brake van.
	// memo: If want to mark the brake van, check the rear group if shunt_mode = rearrange. @Ranran
	car_no++;
	if (car_no > vehicle_count) {
		return 0;
	}
	uint8 loco_cnt = 0;
	uint8 normal_car_cnt = 0; // It also serves as a flag that the locomotive counting is over

	for (uint8 veh = 0; veh < car_no; veh++) {
		if (vehicle[veh]->get_number_of_fare_classes()) {
			normal_car_cnt++;
		}
		else {
			// Check the front side connection..
			// It is the same group if each other's intermediate side.
			if (normal_car_cnt || get_front_loco_count(vehicle, vehicle_count) <= veh) {
				// NOTE: unpowered chunk is not considered locomotive group
				normal_car_cnt++;
			}
			else {
				loco_cnt++;
			}
		}
	}

	if (loco_cnt == car_no) {
		if (reversed && !check_need_turntable(vehicle, vehicle_count)) {
			return -(get_front_loco_count(vehicle, vehicle_count)-car_no+1);
		}
		return -loco_cnt;
	}
	return reversed ? vehicle_count - car_no + 1 : normal_car_cnt;
}


bool convoi_t::check_way_constraints_of_all_vehicles(const weg_t& way) const
{
	for (uint32 i = 0; i < vehicle_count; i++)
	{
		if (!get_vehicle(i)->check_way_constraints(way))
		{
			return false;
		}
	}
	return true;
}


bool convoi_t::check_way_constraints_for_route_search(const weg_t& way) const
{
	uint16 types = traction_types;
	if (types == 0)
	{
		for (uint32 i = 0; i < vehicle_count; i++)
		{
			types |= get_vehicle(i)->get_desc()->get_traction_type();
		}
	}
	if (types == 0)
	{
		// An unpowered consist has no traction mode to choose; keep the
		// existing way-constraint behaviour.
		return check_way_constraints_of_all_vehicles(way);
	}
	for (uint8 t = 0; t < vehicle_desc_t::MAX_TRACTION_TYPE; t++)
	{
		if ((types & (1 << t)) == 0)
		{
			continue;
		}
		const vehicle_desc_t::engine_t type = (vehicle_desc_t::engine_t)t;
		if (type == vehicle_desc_t::electric && !way.is_electrified())
		{
			// Electric power is available only from an electrified way.
			continue;
		}
		bool mode_supported = false;
		for (uint32 i = 0; i < vehicle_count; i++)
		{
			const vehicle_desc_t *const desc = get_vehicle(i)->get_desc();
			const uint8 mode = desc->get_mode_index(type);
			if (mode != 0xFF && desc->get_mode_power(mode) > 0)
			{
				mode_supported = true;
				break;
			}
		}
		if (!mode_supported)
		{
			continue;
		}
		bool constraints_ok = true;
		for (uint32 i = 0; i < vehicle_count; i++)
		{
			const vehicle_desc_t *const desc = get_vehicle(i)->get_desc();
			const uint8 mode = desc->get_mode_index(type);
			const way_constraints_of_vehicle_t constraints =
				(mode != 0xFF && desc->get_mode_power(mode) > 0)
					? desc->get_way_constraints(mode)
					: desc->get_way_constraints();
			if (!missing_way_constraints_t(constraints, way.get_way_constraints()).check_next_tile())
			{
				constraints_ok = false;
				break;
			}
		}
		if (constraints_ok)
		{
			return true;
		}
	}
	return false;
}

void convoi_t::book_salaries()
{
	// This assumes that the player owning the convoy pays the salaries of all those working
	// in the convoy even if different players own individual vehicles. This is probably a
	// necessary assumption.

	if (welt->is_destroying() || get_owner() == NULL)
	{
		return;
	}
	const sint64 now = welt->get_ticks();
	if (last_salary_point_ticks == 0 || get_vehicle_count() == 0)
	{
		last_salary_point_ticks = now;
		return;
	}
	if (!is_in_active_service())
	{
		// No wages accrue outside active service. A transition into a
		// non-service state has already settled the service time before it.
		last_salary_point_ticks = now;
		return;
	}

	const sint64 delta_ticks = now - last_salary_point_ticks;
	if (delta_ticks <= 0)
	{
		last_salary_point_ticks = now;
		return;
	}

	const sint64 salaries = get_salaries_for_ticks(delta_ticks);
	if (salaries != 0)
	{
		book(-salaries, convoi_t::CONVOI_OPERATIONS);

		const waytype_t wt = get_schedule() != NULL
			? get_schedule()->get_waytype()
			: front()->get_desc()->get_waytype();
		get_owner()->book_staff_costs(-salaries, wt);
	}

	last_salary_point_ticks = now;
}


sint64 convoi_t::get_salaries_for_ticks(sint64 ticks) const
{
	if (get_vehicle_count() == 0 || ticks <= 0)
	{
		return 0;
	}

	const sint32 monthyear = welt->get_timeline_year_month();
	sint64 monthly = 0;
	for (uint8 i = 0; i < MAX_STAFF_TYPES; i++)
	{
		const sint64 staff_this_type = (sint64)get_staff_count(i);
		if (staff_this_type != 0)
		{
			monthly += welt->get_staff_salary(monthyear, i) * staff_this_type;
		}
	}

	const sint64 month_ticks = welt->ticks_per_world_month;
	const sint64 earned = (monthly / month_ticks) * ticks
		+ ((monthly % month_ticks) * ticks) / month_ticks;
	return welt->calc_adjusted_monthly_figure(earned);
}

bool convoi_t::represents_driver_group(uint8 vehicle_index, uint8 staff_type) const
{
	const vehicle_desc_t *const desc = get_vehicle(vehicle_index)->get_desc();
	const uint32 drivers = desc->get_drivers(staff_type);
	if (drivers == 0)
	{
		return false;
	}

	const uint8 type = desc->get_multiple_working_type();
	if (type == 0)
	{
		// A vehicle that does not work in multiple pays its own drivers.
		return true;
	}

	// The leading vehicle of this multiple working type in the consist supplies
	// the driver group: trailing vehicles of the same type are worked from it.
	for (uint8 j = 0; j < vehicle_index; j++)
	{
		if (get_vehicle(j)->get_desc()->get_multiple_working_type() == type)
		{
			return false;
		}
	}
	return true;
}

bool convoi_t::represents_consist_staff(uint8 vehicle_index, uint8 staff_type) const
{
	const vehicle_desc_t *const desc = get_vehicle(vehicle_index)->get_desc();
	const uint32 persons = desc->get_consist_staff(staff_type);
	if (persons == 0 || persons != get_consist_staff_count(staff_type))
	{
		return false;
	}

	// The first vehicle in order that holds the largest number represents the consist.
	for (uint8 j = 0; j < vehicle_index; j++)
	{
		if (get_vehicle(j)->get_desc()->get_consist_staff(staff_type) == persons)
		{
			return false;
		}
	}
	return true;
}

uint32 convoi_t::get_consist_staff_count(uint8 staff_type) const
{
	uint32 most = 0;
	for (uint8 j = 0; j < get_vehicle_count(); j++)
	{
		const uint32 persons = get_vehicle(j)->get_desc()->get_consist_staff(staff_type);
		if (persons > most)
		{
			most = persons;
		}
	}
	return most;
}

uint32 convoi_t::get_staff_count(uint8 staff_type) const
{
	if (!get_vehicle_count())
	{
		return 0;
	}

	uint32 staff_hundredths_this_type = 0;
	uint32 drivers_this_type = 0;
	uint32 consist_staff_this_type = 0;

	for (uint8 j = 0; j < get_vehicle_count(); j++)
	{
		const vehicle_desc_t *const desc = get_vehicle(j)->get_desc();
		staff_hundredths_this_type += desc->get_staff_hundredths(staff_type);

		const uint32 consist_staff = desc->get_consist_staff(staff_type);
		if (consist_staff > consist_staff_this_type)
		{
			consist_staff_this_type = consist_staff;
		}

		if (represents_driver_group(j, staff_type))
		{
			drivers_this_type += desc->get_drivers(staff_type);
		}
	}

	return ((staff_hundredths_this_type + 99) / 100) + drivers_this_type + consist_staff_this_type;
}

uint32 convoi_t::get_vehicle_staff_count(uint8 vehicle_index, uint8 staff_type) const
{
	if (vehicle_index >= get_vehicle_count())
	{
		return 0;
	}

	const vehicle_desc_t *const desc = get_vehicle(vehicle_index)->get_desc();
	uint32 persons = (desc->get_staff_hundredths(staff_type) + 99) / 100;

	if (represents_driver_group(vehicle_index, staff_type))
	{
		persons += desc->get_drivers(staff_type);
	}

	if (represents_consist_staff(vehicle_index, staff_type))
	{
		persons += desc->get_consist_staff(staff_type);
	}

	return persons;
}

sint64 convoi_t::get_salaries(sint64 percentage_of_month)
{
	if (!get_vehicle_count()) {
		return 0;
	}

	sint64 sum=0;

	for (uint8 i = 0; i < MAX_STAFF_TYPES; i++)
	{
		const sint64 staff_this_type = (sint64)get_staff_count(i);
		sum += (((sint64)welt->get_staff_salary(welt->get_timeline_year_month(), i) * staff_this_type) * percentage_of_month) / 100ll;
	}

	return welt->calc_adjusted_monthly_figure(sum);
}

void convoi_t::book_fuel_consumption()
{
	for (uint32 i = 0; i < vehicle_count; ++i)
	{
		if (vehicle[i]->get_desc()->get_power() > 0)
		{
			vehicle[i]->book_fuel_consumption();
		}
	}
}

bool convoi_t::has_power() const
{
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		if (vehicle[i]->get_desc()->get_power() > 0)
		{
			return true;
		}
	}
	return false;
}


void convoi_t::report_broken_couple_target(halthandle_t halt)
{
	// A couple order whose target does not resolve - the named line or convoy no
	// longer exists, or no target was ever selected - has a broken target. The
	// order is not carried out, and in particular is never assembled from the
	// stop's pool: that would silently change its meaning. The consist continues
	// as if it had no consist order.
	cbuffer_t buf;
	buf.printf(translator::translate("Convoy %s: the coupling target of the consist order at %s no longer exists; the order is not being carried out."), get_name(), halt.is_bound() ? halt->get_name() : get_pos().get_str());
	welt->get_message()->add_message(buf, get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | get_owner()->get_player_nr(), IMG_EMPTY);
}


// The shunting delay for a number of coupling operations. Half of the
// configured shunting_time_seconds is the fixed time of the shunt and half is
// the time of one coupling operation: one operation takes the configured time,
// two take one and a half times it, three take twice, and so on. A change that
// performs no coupling, such as a change of orientation only, takes the fixed
// half.
static sint64 shunt_delay_ticks(uint32 coupling_operations)
{
	const sint64 configured_ticks = seconds_to_ticks(world()->get_settings().get_shunting_time_seconds(), world()->get_settings().get_meters_per_tile());
	return (configured_ticks * (sint64)(coupling_operations + 1)) / 2;
}


convoi_t::consist_order_process_result convoi_t::process_current_entry_consist_order(halthandle_t halt, convoihandle_t joining_convoy, convoihandle_t *split_candidate, uint32 *coupling_operations)
{
	const consist_order_t &order = schedule->get_consist_order(schedule->get_current_entry().unique_entry_id);
	uint32 turn_ticks = 0;
	uint32 operations = 0;
	consist_order_failure_t order_failure;
	const consist_order_process_result result = process_consist_order(order, halt, nullptr, joining_convoy, split_candidate, &turn_ticks, &operations, nullptr, &order_failure);
	if (coupling_operations)
	{
		*coupling_operations = operations;
	}
	if (result == succeed)
	{
		recombination_failure_reported_entry = 0;
		if (state == LAYOVER)
		{
			// Shunting overwrites layover: deregister from the stop's layover
			// pool first, or the registry entry goes stale.
			exit_layover();
		}
		set_state(SHUNTING);
		wait_lock = (sint32)shunt_delay_ticks(operations) + (sint32)turn_ticks;
	}
	else if (result == fail && recombination_failure_reported_entry != schedule->get_current_entry().unique_entry_id)
	{
		// The order could not be carried out here. Report it once per stop, not
		// on every step of a wait for a coupling target.
		recombination_failure_reported_entry = schedule->get_current_entry().unique_entry_id;
		report_consist_order_failed(halt, order, order_failure);
	}
	return result;
}


void convoi_t::report_consist_order_failed(halthandle_t halt, const consist_order_t &order, const consist_order_failure_t &failure) const
{
	cbuffer_t buf;
	const char *const halt_name = halt.is_bound() ? halt->get_name() : get_pos().get_str();
	buf.printf(translator::translate("Convoy %s: the vehicles listed in the consist order for %s cannot be formed into a train, so the convoy is left as it is."), get_name(), halt_name);
	switch (failure.reason)
	{
		case consist_order_failure_t::no_candidate:
		case consist_order_failure_t::replace_no_candidate:
			if (failure.slot < order.get_count())
			{
				// Name every alternative: a two-alternative Replace slot lists the
				// arriving type first, and naming only that would point at the
				// vehicle already present instead of the missing supply.
				const consist_order_element_t &element = order.get_order(failure.slot);
				cbuffer_t names;
				for (uint32 i = 0; i < element.get_count(); i++)
				{
					if (i > 0)
					{
						names.append(", ");
					}
					const vehicle_desc_t *const desc = element.get_vehicle_description(i).specific_vehicle;
					names.append(desc ? translator::translate(desc->get_name()) : translator::translate("Rule"));
				}
				if (element.get_count() == 0)
				{
					names.append(translator::translate("no alternative"));
				}
				buf.append(" ");
				buf.printf(translator::translate(failure.reason == consist_order_failure_t::replace_no_candidate
					? "Position %u (%s) carries Replace, but no other matching vehicle is in this consist or at this stop."
					: "Position %u (%s) could not be filled from the vehicles in this consist and at this stop."),
					failure.slot + 1, names.get_str());
			}
			break;
		case consist_order_failure_t::no_power:
			buf.append(" ");
			buf.append(translator::translate("No arrangement of the available vehicles includes a powered vehicle."));
			break;
		case consist_order_failure_t::access_refused:
			if (failure.type && failure.vehicle_owner && failure.operator_owner)
			{
				buf.append(" ");
				buf.printf(translator::translate("The %s at %s belongs to %s, and %s has not granted that player access; the change was not made."),
					translator::translate(failure.type->get_name()), halt_name, failure.vehicle_owner->get_name(), failure.operator_owner->get_name());
			}
			break;
		case consist_order_failure_t::location_missing:
			buf.append(" ");
			buf.append(translator::translate("The stop or depot at which the order was to be carried out no longer exists."));
			break;
		default:
			break;
	}
	welt->get_message()->add_message(buf, get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | get_owner()->get_player_nr(), IMG_EMPTY);
}


// Whether a vehicle can stand at the front of a train in the given
// orientation. vehicle_desc_t::can_follow reads the face that stands at the
// front, which is an exchanged face for a reversed vehicle.
static bool consist_vehicle_can_be_at_front(const vehicle_t *v, bool reversed)
{
	return v->get_desc()->can_follow(NULL, reversed);
}


// Whether a vehicle can stand at the rear of a train in the given orientation.
static bool consist_vehicle_can_be_at_rear(const vehicle_t *v, bool reversed)
{
	return v->get_desc()->can_lead(NULL, reversed);
}


// Whether two adjacent vehicles couple in the given orientations.
static bool consist_vehicles_couple(const vehicle_t *front, bool front_reversed, const vehicle_t *rear, bool rear_reversed)
{
	return front->get_desc()->can_couple(rear->get_desc(), front_reversed, rear_reversed, true);
}


// Reorder a parallel orientation vector after its vehicle vector has been
// re-reversed into the convoy's own array order.
static void reorder_reversed_flags(const vector_tpl<vehicle_t*> &before, const vector_tpl<bool> &before_flags, vector_tpl<vehicle_t*> &after, vector_tpl<bool> &after_flags)
{
	after_flags.clear();
	for (uint32 i = 0; i < after.get_count(); i++)
	{
		const uint32 index = before.index_of(after.get_element(i));
		after_flags.append(index < before_flags.get_count() ? before_flags.get_element(index) : false);
	}
}


static bool consist_slot_couples(uint32 slot, uint32 slot_count, const vector_tpl<vehicle_t*> &chosen, const vector_tpl<bool> &chosen_reversed, const vehicle_t *candidate, bool candidate_reversed);


// Try the candidate in its current orientation first, then the other way
// round when the vehicle is bidirectional. The chosen orientation is returned
// in candidate_reversed; the caller appends it to the parallel orientation
// vector.
static bool choose_candidate_orientation(const vehicle_t *candidate, uint32 slot, uint32 slot_count, const vector_tpl<vehicle_t*> &chosen, const vector_tpl<bool> &chosen_reversed, bool &candidate_reversed)
{
	const bool current = candidate->is_reversed();
	const uint32 orientation_count = candidate->get_desc()->is_bidirectional() ? 2 : 1;
	for (uint32 i = 0; i < orientation_count; i++)
	{
		const bool reversed = i == 0 ? current : !current;
		if (consist_slot_couples(slot, slot_count, chosen, chosen_reversed, candidate, reversed))
		{
			candidate_reversed = reversed;
			return true;
		}
	}
	return false;
}


// Coupling predicate for one slot of a consist order under construction. The
// first vehicle must be able to be at the front, each later vehicle must
// couple to the vehicle chosen for the preceding slot, and the vehicle chosen
// for the final slot must be able to be at the rear. Unlike
// convoi_t::check_validity(), this uses the orientation actually chosen for
// each vehicle rather than the descriptor's forward orientation.
static bool consist_slot_couples(uint32 slot, uint32 slot_count, const vector_tpl<vehicle_t*> &chosen, const vector_tpl<bool> &chosen_reversed, const vehicle_t *candidate, bool candidate_reversed)
{
	if (slot == 0 && !consist_vehicle_can_be_at_front(candidate, candidate_reversed))
	{
		return false;
	}
	if (slot > 0)
	{
		if (chosen.empty() || chosen_reversed.get_count() != chosen.get_count())
		{
			return false;
		}
		if (!consist_vehicles_couple(chosen.back(), chosen_reversed.back(), candidate, candidate_reversed))
		{
			return false;
		}
	}
	if (slot + 1 == slot_count && !consist_vehicle_can_be_at_rear(candidate, candidate_reversed))
	{
		return false;
	}
	return true;
}


// An order with optional slots needs a search over filled and unfilled slots:
// the physical position of a later mandatory slot is not known until the
// preceding optional slots have been resolved. The rear-end requirement is
// therefore applied to the final chosen vehicle, rather than to the last
// authored slot.
struct optional_consist_matcher_t
{
	const consist_order_t *order;
	const vector_tpl<vehicle_t*> *available;
	const vector_tpl<vehicle_t*> *shadow;
	const convoi_t::cargo_service_context_t *cargo_service;
	vector_tpl<vehicle_t*> chosen;
	vector_tpl<bool> chosen_reversed;

	// Failure diagnostics for convoi_t::consist_order_failure_t; they never
	// affect the search. failure_slot records the deepest authored slot at
	// which the search ran out of candidates (or whose chosen vehicle failed
	// the rear test), because a shallower slot may have been fillable under a
	// different combination that was already tried. UINT32_MAX_VALUE means no
	// slot failure was recorded.
	uint32 failure_slot = UINT32_MAX_VALUE;
	uint32 last_chosen_slot = 0;
	bool saw_unpowered_complete = false;

	void record_failure(uint32 slot)
	{
		if (failure_slot == UINT32_MAX_VALUE || slot > failure_slot)
		{
			failure_slot = slot;
		}
	}

	bool search(uint32 slot)
	{
		const uint32 slot_count = order->get_count();
		if (slot == slot_count)
		{
			if (chosen.empty())
			{
				return false;
			}
			bool powered = false;
			for (auto v : chosen)
			{
				powered |= v->get_desc()->get_power() > 0;
			}
			if (!powered)
			{
				saw_unpowered_complete = true;
				return false;
			}
			if (!consist_vehicle_can_be_at_rear(chosen.back(), chosen_reversed.back()))
			{
				record_failure(last_chosen_slot);
				return false;
			}
			return true;
		}

		const consist_order_element_t &element = order->get_order(slot);
		const bool replace_slot = element.is_replace();
		const uint8 replenishment_passes = replace_slot ? 2 : 1;
		for (uint32 priority = 0; priority < element.get_count(); priority++)
		{
			// Preserve the vehicle already in this authored position when it
			// fits, then use the ordinary available-vehicle order. A replace
			// slot never keeps the vehicle already in the position, and a fully
			// replenished candidate is preferred.
			if (!replace_slot && slot < shadow->get_count())
			{
				vehicle_t *const candidate = shadow->get_element(slot);
				if (try_candidate(candidate, element, priority, slot))
				{
					return true;
				}
			}
			for (uint8 pass = 0; pass < replenishment_passes; pass++)
			{
				for (auto candidate : *available)
				{
					if (replace_slot
						&& (candidate->needs_replenishment() != (pass == 1)
							|| (slot < shadow->get_count() && candidate == shadow->get_element(slot))))
					{
						continue;
					}
					if (try_candidate(candidate, element, priority, slot))
					{
						return true;
					}
				}
			}
		}
		if (!element.is_optional())
		{
			record_failure(slot);
			return false;
		}
		return search(slot + 1);
	}

	bool try_candidate(vehicle_t *candidate, const consist_order_element_t &element, uint32 priority, uint32 slot)
	{
		if (!candidate || chosen.is_contained(candidate) || !candidate->matches_consist_order_element(element, priority))
		{
			return false;
		}
		if (cargo_service && !convoi_t::vehicle_cargo_is_served_by(candidate, *cargo_service))
		{
			return false;
		}
		bool reversed = false;
		// UINT32_MAX_VALUE as the slot count suppresses the rear test while
		// there may still be a filled slot behind this one.
		if (!choose_candidate_orientation(candidate, chosen.get_count(), UINT32_MAX_VALUE, chosen, chosen_reversed, reversed))
		{
			return false;
		}
		chosen.append(candidate);
		chosen_reversed.append(reversed);
		last_chosen_slot = slot;
		if (search(slot + 1))
		{
			return true;
		}
		chosen.remove_at(chosen.get_count() - 1);
		chosen_reversed.remove_at(chosen_reversed.get_count() - 1);
		return false;
	}
};


// The joint paired-exchange search may try at most this many candidate
// placements in one exchange. This is an implementation computation limit, not
// a game quantity: it is the square of two full rail consists
// (2 * convoi_t::max_rail_vehicle). Exceeding it refuses the exchange
// all-or-nothing and reports the limit; it never produces a partial exchange.
static const uint32 paired_exchange_step_budget = (2u * convoi_t::max_rail_vehicle) * (2u * convoi_t::max_rail_vehicle);


// One vehicle of the joint solver's canonical universe. The universe is the
// receiver's forward-oriented pre-exchange consist, then the target's, then the
// eligible laid-over vehicles at the stop. No pointer ordering is used: the
// order is fixed by the consists and by the stop's laid-over list; pointers are
// compared only for identity.
struct paired_vehicle_t
{
	vehicle_t *vehicle;
	const vehicle_desc_t *desc;
	player_t *owner;
	uint8 min_class;
	bool powered;
	bool in_pool;
	bool reversed;
	bool loaded;
	uint32 equiv_id;
};


enum paired_solver_result_t
{
	paired_solver_solved,
	paired_solver_unsatisfiable,
	paired_solver_budget_exceeded
};


// Joint solver for the two end-state orders of a paired exchange. It searches
// for a disjoint pair of powered, coupling-valid final consists, taking the
// fewest possible vehicles from the stop's laid-over pool. The receiver may
// draw on the pool; the target never does.
struct paired_exchange_solver_t
{
	// Inputs.
	const consist_order_t *order[2];
	const vector_tpl<vehicle_t*> *shadow[2];
	const vector_tpl<vehicle_t*> *pool;
	const convoi_t::cargo_service_context_t *cargo_service[2];
	waytype_t waytype[2];
	uint32 shadow_count[2];
	uint32 slot_count[2];
	uint32 total_slots;

	vector_tpl<paired_vehicle_t> universe;
	vector_tpl<uint32> candidates[2 * convoi_t::max_rail_vehicle];
	uint32 assigned[2 * convoi_t::max_rail_vehicle];
	bool assigned_reversed[2 * convoi_t::max_rail_vehicle];
	vector_tpl<uint8> used;
	uint32 last_powerable_slot[2];

	// Search state.
	uint32 pool_cap;
	uint32 steps_used;
	bool budget_hit;
	bool side_powered[2];
	player_t *side_locomotive_owner[2];
	sint32 last_filled_slot[2];
	bool access_pruned;

	vector_tpl<vehicle_t*> final[2];
	vector_tpl<bool> final_reversed[2];


	void init(const consist_order_t &order_R, const vector_tpl<vehicle_t*> &shadow_R, waytype_t waytype_R, const convoi_t::cargo_service_context_t &cargo_R,
		const consist_order_t &order_T, const vector_tpl<vehicle_t*> &shadow_T, waytype_t waytype_T, const convoi_t::cargo_service_context_t &cargo_T,
		const vector_tpl<vehicle_t*> &pool_vehicles)
	{
		order[0] = &order_R;
		order[1] = &order_T;
		shadow[0] = &shadow_R;
		shadow[1] = &shadow_T;
		cargo_service[0] = &cargo_R;
		cargo_service[1] = &cargo_T;
		pool = &pool_vehicles;
		waytype[0] = waytype_R;
		waytype[1] = waytype_T;
		shadow_count[0] = shadow_R.get_count();
		shadow_count[1] = shadow_T.get_count();
		slot_count[0] = order_R.get_count();
		slot_count[1] = order_T.get_count();
		total_slots = slot_count[0] + slot_count[1];

		for (uint32 i = 0; i < 2 * convoi_t::max_rail_vehicle; i++)
		{
			assigned[i] = 0xFFFFFFFFu;
			assigned_reversed[i] = false;
		}

		// These are also reset by reset_search(), but init() can return through
		// build_candidates() before reset_search() is called.
		budget_hit = false;
		access_pruned = false;
		for (uint8 side = 0; side < 2; side++)
		{
			side_powered[side] = false;
			side_locomotive_owner[side] = nullptr;
			last_filled_slot[side] = -1;
		}

		for (uint8 side = 0; side < 2; side++)
		{
			for (uint32 i = 0; i < shadow_count[side]; i++)
			{
				add_to_universe(shadow[side]->get_element(i), false);
			}
		}
		for (uint32 i = 0; i < pool_vehicles.get_count(); i++)
		{
			add_to_universe(pool_vehicles.get_element(i), true);
		}

		used.set_count(universe.get_count());
		for (uint32 i = 0; i < universe.get_count(); i++)
		{
			used.store_at(i, 0);
		}
	}


	void add_to_universe(vehicle_t *const v, bool in_pool)
	{
		if (!v || is_in_universe(v))
		{
			return;
		}
		paired_vehicle_t entry;
		entry.vehicle = v;
		entry.desc = v->get_desc();
		entry.owner = v->get_owner();
		entry.min_class = v->get_min_class();
		entry.powered = entry.desc->get_power() > 0;
		entry.in_pool = in_pool;
		entry.reversed = v->is_reversed();
		entry.loaded = v->get_total_cargo() > 0;
		entry.equiv_id = universe.get_count();
		// Two unused vehicles with the same descriptor, minimum class, owner and
		// pool status are interchangeable for every later predicate: matching,
		// coupling, power, access and pool accounting. Giving them one class lets
		// the search skip a class that has already failed at this depth.
		for (uint32 i = 0; i < universe.get_count(); i++)
		{
			const paired_vehicle_t &other = universe.get_element(i);
			if (other.desc == entry.desc && other.min_class == entry.min_class && other.owner == entry.owner && other.in_pool == entry.in_pool && other.reversed == entry.reversed && other.loaded == entry.loaded)
			{
				entry.equiv_id = other.equiv_id;
				break;
			}
		}
		universe.append(entry);
	}


	bool is_in_universe(const vehicle_t *const v) const
	{
		for (uint32 i = 0; i < universe.get_count(); i++)
		{
			if (universe.get_element(i).vehicle == v)
			{
				return true;
			}
		}
		return false;
	}


	uint32 universe_index(const vehicle_t *const v) const
	{
		for (uint32 i = 0; i < universe.get_count(); i++)
		{
			if (universe.get_element(i).vehicle == v)
			{
				return i;
			}
		}
		return 0xFFFFFFFFu;
	}


	void add_candidate(vector_tpl<uint32> &list, uint32 side, uint32 local, vehicle_t *const v, const consist_order_element_t &element, uint32 priority) const
	{
		if (!v)
		{
			return;
		}
		const uint32 u = universe_index(v);
		if (u == 0xFFFFFFFFu || list.is_contained(u))
		{
			return;
		}
		const paired_vehicle_t &candidate = universe.get_element(u);
		if (candidate.desc->get_waytype() != waytype[side])
		{
			return;
		}
		if (!v->matches_consist_order_element(element, priority))
		{
			return;
		}
		if (cargo_service[side] && !convoi_t::vehicle_cargo_is_served_by(v, *cargo_service[side]))
		{
			return;
		}
		// Front and rear constraints are checked during search. Optional slots
		// can move both ends away from their authored positions.
		list.append(u);
	}


	bool build_candidates()
	{
		for (uint8 side = 0; side < 2; side++)
		{
			const uint32 offset = side == 0 ? 0 : slot_count[0];
			for (uint32 local = 0; local < slot_count[side]; local++)
			{
				vector_tpl<uint32> &list = candidates[offset + local];
				list.clear();
				const consist_order_element_t &element = order[side]->get_order(local);
				const uint32 alternative_count = element.get_count();
				// A replace slot must not keep the vehicle already in this
				// position. The incumbent remains in the universe and can fill
				// another slot.
				const bool replace_slot = element.is_replace();
				vehicle_t *const incumbent = replace_slot && local < shadow_count[side]
					? shadow[side]->get_element(local) : nullptr;
				for (uint32 j = 0; j < alternative_count; j++)
				{
					// Build this alternative's candidates before merging them into
					// the slot. The vehicle already in this position is tried first,
					// then the side's own consist, then the counterpart's consist,
					// then (for the receiver only) the stop's laid-over pool. This
					// preserves the per-alternative priority order of the
					// single-order solver.
					vector_tpl<uint32> alt_list;
					if (!replace_slot && local < shadow_count[side])
					{
						add_candidate(alt_list, side, local, shadow[side]->get_element(local), element, j);
					}
					for (uint32 i = 0; i < shadow_count[side]; i++)
					{
						if (shadow[side]->get_element(i) != incumbent)
						{
							add_candidate(alt_list, side, local, shadow[side]->get_element(i), element, j);
						}
					}
					for (uint32 i = 0; i < shadow_count[1 - side]; i++)
					{
						add_candidate(alt_list, side, local, shadow[1 - side]->get_element(i), element, j);
					}
					if (side == 0)
					{
						for (uint32 i = 0; i < pool->get_count(); i++)
						{
							add_candidate(alt_list, side, local, pool->get_element(i), element, j);
						}
					}
					if (replace_slot)
					{
						// Prefer a fully replenished vehicle within this
						// alternative. The alternative order remains the first
						// criterion.
						vector_tpl<uint32> ordered;
						for (const uint32 u : alt_list)
						{
							if (!universe.get_element(u).vehicle->needs_replenishment())
							{
								ordered.append(u);
							}
						}
						for (const uint32 u : alt_list)
						{
							if (universe.get_element(u).vehicle->needs_replenishment())
							{
								ordered.append(u);
							}
						}
						for (const uint32 u : ordered)
						{
							if (!list.is_contained(u))
							{
								list.append(u);
							}
						}
					}
					else
					{
						for (const uint32 u : alt_list)
						{
							if (!list.is_contained(u))
							{
								list.append(u);
							}
						}
					}
				}
				if (list.empty() && !element.is_optional())
				{
					return false;
				}
			}

			// The highest slot of this side that any powered vehicle can fill.
			// If no slot can be powered, the side can never produce a valid find.
			bool found = false;
			for (uint32 local = slot_count[side]; local-- > 0;)
			{
				const vector_tpl<uint32> &list = candidates[offset + local];
				for (uint32 i = 0; i < list.get_count(); i++)
				{
					if (universe.get_element(list.get_element(i)).powered)
					{
						last_powerable_slot[side] = local;
						found = true;
						break;
					}
				}
				if (found)
				{
					break;
				}
			}
			if (!found)
			{
				return false;
			}
		}
		return true;
	}


	bool access_allowed(uint32 side, uint32 slot, uint32 u)
	{
		paired_vehicle_t &candidate = universe.get_element(u);
		player_t *const locomotive_owner = side_locomotive_owner[side];
		if (locomotive_owner)
		{
			if (candidate.owner && !locomotive_owner->allows_access_to(candidate.owner->get_player_nr()))
			{
				access_pruned = true;
				return false;
			}
			return true;
		}
		if (!candidate.powered || !candidate.owner)
		{
			return true;
		}
		// This vehicle would become the side's first powered vehicle: every
		// vehicle already placed on this side must be accessible from its owner.
		const uint32 start = side == 0 ? 0 : slot_count[0];
		for (uint32 s = start; s < slot; s++)
		{
			if (assigned[s] == 0xFFFFFFFFu)
			{
				continue;
			}
			player_t *const other = universe.get_element(assigned[s]).owner;
			if (other && !candidate.owner->allows_access_to(other->get_player_nr()))
			{
				access_pruned = true;
				return false;
			}
		}
		return true;
	}


	bool side_complete(uint8 side) const
	{
		const sint32 last = last_filled_slot[side];
		return last >= 0 && side_powered[side]
			&& consist_vehicle_can_be_at_rear(universe.get_element(assigned[last]).vehicle, assigned_reversed[last]);
	}

	bool search(uint32 slot, uint32 pool_used)
	{
		// Moving on to the target side, or finishing the search, is the first
		// point at which the actual rear vehicle of the preceding side is known.
		if (slot == slot_count[0] && !side_complete(0))
		{
			return false;
		}
		if (slot == total_slots)
		{
			return side_complete(1);
		}
		const uint32 side = slot < slot_count[0] ? 0 : 1;
		const uint32 local = side == 0 ? slot : slot - slot_count[0];
		const consist_order_element_t &element = order[side]->get_order(local);
		vector_tpl<uint32> failed_equiv;
		const vector_tpl<uint32> &list = candidates[slot];

		for (uint32 i = 0; i < list.get_count(); i++)
		{
			const uint32 u = list.get_element(i);
			paired_vehicle_t &candidate = universe.get_element(u);
			if (used.get_element(u) || failed_equiv.is_contained(candidate.equiv_id))
			{
				continue;
			}
			if (candidate.in_pool && pool_used >= pool_cap)
			{
				continue;
			}
			const bool powered = side_powered[side] || candidate.powered;
			if (!powered && local >= last_powerable_slot[side])
			{
				continue;
			}
			if (!access_allowed(side, slot, u))
			{
				continue;
			}

			const bool previous_powered = side_powered[side];
			player_t *const previous_locomotive_owner = side_locomotive_owner[side];
			const sint32 previous_filled = last_filled_slot[side];
			assigned[slot] = u;
			used.store_at(u, 1);
			side_powered[side] = powered;
			last_filled_slot[side] = slot;
			if (!side_locomotive_owner[side] && candidate.powered)
			{
				side_locomotive_owner[side] = candidate.owner;
			}
			const uint32 next_pool_used = pool_used + (candidate.in_pool ? 1u : 0u);

			bool solved = false;
			const uint32 orientation_count = candidate.desc->is_bidirectional() ? 2 : 1;
			for (uint32 o = 0; o < orientation_count && !solved; o++)
			{
				const bool candidate_reversed = o == 0 ? candidate.reversed : !candidate.reversed;
				if (previous_filled < 0 && !consist_vehicle_can_be_at_front(candidate.vehicle, candidate_reversed))
				{
					continue;
				}
				if (previous_filled >= 0 && !consist_vehicles_couple(
					universe.get_element(assigned[previous_filled]).vehicle, assigned_reversed[previous_filled],
					candidate.vehicle, candidate_reversed))
				{
					continue;
				}
				steps_used++;
				if (steps_used > paired_exchange_step_budget)
				{
					budget_hit = true;
					break;
				}
				assigned_reversed[slot] = candidate_reversed;
				if (search(slot + 1, next_pool_used))
				{
					solved = true;
				}
			}

			if (solved)
			{
				return true;
			}
			used.store_at(u, 0);
			side_powered[side] = previous_powered;
			side_locomotive_owner[side] = previous_locomotive_owner;
			last_filled_slot[side] = previous_filled;
			if (budget_hit)
			{
				return false;
			}
			failed_equiv.append_unique(candidate.equiv_id);
		}
		assigned[slot] = 0xFFFFFFFFu;
		// Try an unfilled optional slot after every way of filling it has been
		// exhausted. Mandatory slots never take this branch.
		return element.is_optional() && search(slot + 1, pool_used);
	}


	void reset_search()
	{
		for (uint32 i = 0; i < universe.get_count(); i++)
		{
			used.store_at(i, 0);
		}
		for (uint8 side = 0; side < 2; side++)
		{
			side_powered[side] = false;
			side_locomotive_owner[side] = nullptr;
			last_filled_slot[side] = -1;
		}
		for (uint32 i = 0; i < total_slots; i++)
		{
			assigned[i] = 0xFFFFFFFFu;
		}
		budget_hit = false;
		access_pruned = false;
	}


	paired_solver_result_t solve()
	{
		steps_used = 0;
		pool_cap = 0;
		if (total_slots == 0 || total_slots > 2 * convoi_t::max_rail_vehicle || !build_candidates())
		{
			return paired_solver_unsatisfiable;
		}

		// Try the smallest possible pool draw first. A solution within the current
		// cap is complete for that cap, so the first cap that succeeds is the
		// minimum number of laid-over vehicles the exchange needs.
		const uint32 max_pool = min(slot_count[0], pool->get_count());
		for (uint32 cap = 0; cap <= max_pool; cap++)
		{
			reset_search();
			pool_cap = cap;
			if (search(0, 0))
			{
				for (uint8 side = 0; side < 2; side++)
				{
					final[side].clear();
					final_reversed[side].clear();
					const uint32 offset = side == 0 ? 0 : slot_count[0];
					for (uint32 local = 0; local < slot_count[side]; local++)
					{
						const uint32 assigned_slot = offset + local;
						if (assigned[assigned_slot] == 0xFFFFFFFFu)
						{
							continue;
						}
						final[side].append(universe.get_element(assigned[assigned_slot]).vehicle);
						final_reversed[side].append(assigned_reversed[assigned_slot]);
					}
				}
				return paired_solver_solved;
			}
			if (budget_hit)
			{
				return paired_solver_budget_exceeded;
			}
		}
		return paired_solver_unsatisfiable;
	}
};


convoi_t::consist_order_process_result convoi_t::process_consist_order(const consist_order_t &order, halthandle_t halt, depot_t* dep, convoihandle_t joining_convoy, convoihandle_t *split_candidate, uint32 *turn_ticks, uint32 *coupling_operations, const cargo_service_context_t *cargo_service, consist_order_failure_t *failure)

{
	// Overall scheme: assemble a vector of vehicles based on the priority of slots and whether it is driveable,
	// then if, and only if driveable and complete, commit the result.

	if (failure)
	{
		*failure = consist_order_failure_t();
	}
	if (turn_ticks)
	{
		*turn_ticks = 0;
	}
	if (coupling_operations)
	{
		*coupling_operations = 0;
	}

	cargo_service_context_t default_cargo_service;
	if (!cargo_service && schedule)
	{
		default_cargo_service.schedule = schedule;
		default_cargo_service.entry = schedule->get_current_stop();
		default_cargo_service.reverse = reverse_schedule;
		default_cargo_service.owner = owner;
		default_cargo_service.halt = halt;
		cargo_service = &default_cargo_service;
	}

	// form_divided_portion assigns the portion's target schedule after this
	// function returns. The stop unload therefore waits for that assignment, so
	// packet routes are repaired against the target schedule and through cargo
	// stays aboard.
	const bool defer_unload = cargo_service && cargo_service->schedule && cargo_service->schedule != schedule;

	vector_tpl<vehicle_t*> final_consist;
	vector_tpl<bool> final_reversed;
	vector_tpl<vehicle_t*> available_vehicles;

	if (!get_recombination_available_vehicles(halt, dep, joining_convoy, available_vehicles, cargo_service))
	{
		dbg->warning("void convoi_t::process_consist_order()", "Deleted halt or depot on processing a consist order.");
		if (failure)
		{
			failure->reason = consist_order_failure_t::location_missing;
		}
		return fail;
	}

	// This consist may be reversed - so we have to create a shadow un-reversed version to compare
	// and then re-reverse the re-arranged consist at the end.
	//
	// Assumption: the consist order GUI will always present the consist in a forward direction,
	// both to the user and in its data structure. The principle is always that vehicle coupling
	// validity checks are valid for the forward direction, and that there is a specific, limited
	// reversing algorithm.

	vector_tpl<vehicle_t*> shadow_consist;
	get_forward_consist(shadow_consist);

	convoi_t::consist_order_process_result success = fail;
	if (split_candidate
		&& recombination_plan.valid
		&& halt.is_bound()
		&& recombination_plan.halt_id == halt.get_id()
		&& recombination_plan.source_unique_id == schedule->get_current_entry().unique_entry_id)
	{
		// The committed formation fixes which vehicles stay for the source
		// portion. Using it directly keeps the loader's portion assignment and
		// the division's assignment the same.
		final_consist = recombination_plan.retained;
		final_reversed = recombination_plan.retained_reversed;
		success = succeed;
	}
	else
	{
		success = match_consist_order(order, available_vehicles, shadow_consist, final_consist, final_reversed, cargo_service, failure);
	}

	if (success == succeed)
	{
		// Now re-reverse the consist if it had been un-reversed for matching.
		// The chosen orientations are relative to the forward direction, so they
		// follow their vehicles through the re-reversal.
		if (reversed)
		{
			vector_tpl<vehicle_t*> forward_consist;
			vector_tpl<bool> forward_reversed;
			for (uint32 i = 0; i < final_consist.get_count(); i++)
			{
				forward_consist.append(final_consist.get_element(i));
				forward_reversed.append(final_reversed.get_element(i));
			}
			execute_reverse_order(final_consist, final_consist.get_count(), true, true);
			reorder_reversed_flags(forward_consist, forward_reversed, final_consist, final_reversed);
		}

		// Resolve the recipient of any vehicles that this order releases:
		// "same" means this convoy's line if it has one, else this convoy;
		// "any" leaves no named recipient; otherwise the order's stored line
		// or convoy is used.
		const bool recipient_is_any = order.is_available_to_any();
		const bool recipient_is_same = order.is_available_to_same();
		uint16 recipient_id = get_line().is_bound() ? get_line().get_id() : self.get_id();
		bool recipient_is_convoy = !get_line().is_bound();
		if (!recipient_is_any && !recipient_is_same && order.get_available_to_id() != 0)
		{
			recipient_id = order.get_available_to_id();
			recipient_is_convoy = order.get_available_to_is_convoy();
		}

		const uint32 recombined_turn_ticks = commit_recombined_consist(final_consist, final_reversed, halt, recipient_id, recipient_is_convoy, split_candidate, joining_convoy, recipient_is_any, recipient_is_same, coupling_operations, defer_unload);
		if (turn_ticks)
		{
			*turn_ticks = recombined_turn_ticks;
		}

		if (joining_convoy.is_bound() && joining_convoy->get_vehicle_count() == 0)
		{
			// An emptied convoy has no position left for destroy() to find the stop
			// by: deregister from the layover pool here (no-op when not registered),
			// and destroy promptly rather than waiting out the shunting delay.
			if (halt.is_bound())
			{
				halt->remove_laid_over(joining_convoy);
			}
			joining_convoy->self_destruct();
		}
		if (!joining_convoy.is_bound() && halt.is_bound())
		{
			// A pool assembly can take the last vehicle of a laid-over convoy. An
			// emptied donor has no position left for destroy() to find the stop by,
			// so deregister and destroy it now rather than at the monthly sweep.
			vector_tpl<convoihandle_t> emptied;
			for (auto cnv : halt->get_laid_over())
			{
				if (cnv.is_bound() && cnv->get_vehicle_count() == 0)
				{
					emptied.append(cnv);
				}
			}
			for (const convoihandle_t cnv : emptied)
			{
				halt->remove_laid_over(cnv);
				cnv->self_destruct();
			}
		}
	}

	return success;
}


convoi_t::pool_ineligibility_t convoi_t::pool_vehicle_ineligibility(const vehicle_t *v, const convoi_t *donor, waytype_t waytype, uint16 taker_convoy_id, uint16 taker_line_id)
{
	const int donor_state = donor->get_state();
	if (donor_state == MAINTENANCE || donor_state == OVERHAUL || donor_state == REPLENISHING || donor_state == SHUNTING)
	{
		return pool_donor_working;
	}
	if (v->get_is_mothballed())
	{
		return pool_mothballed;
	}
	if (v->get_desc()->get_waytype() != waytype)
	{
		return pool_wrong_waytype;
	}
	// A released vehicle may name the line or convoy that is allowed to
	// collect it. Zero means any recipient.
	if (!v->loose_recipient_permits(taker_convoy_id, taker_line_id))
	{
		return pool_recipient_other;
	}
	return pool_eligible;
}


bool convoi_t::get_recombination_available_vehicles(halthandle_t halt, depot_t* dep, convoihandle_t joining_convoy, vector_tpl<vehicle_t*> &available, const cargo_service_context_t *cargo_service) const
{
	const auto cargo_served = [this, halt, cargo_service](const vehicle_t *v) -> bool
	{
		return cargo_service ? vehicle_cargo_is_served_by(v, *cargo_service) : vehicle_cargo_is_served(v, halt);
	};

	const uint8 own_vehicle_count = get_vehicle_count();
	for (uint8 i = 0; i < own_vehicle_count; i++)
	{
		vehicle_t *const v = get_vehicle(i);
		if (cargo_served(v))
		{
			available.append(v);
		}
	}

	if (joining_convoy.is_bound())
	{
		// If joining a consist, only vehicles of this and the joining consist are available.
		// To use laid over vehicles also, multiple consist orders are required.
		const uint8 joining_vehicle_count = joining_convoy->get_vehicle_count();
		for (uint8 i = 0; i < joining_vehicle_count; i++)
		{
			vehicle_t *const v = joining_convoy->get_vehicle(i);
			if (cargo_served(v))
			{
				available.append(v);
			}
		}
		return true;
	}

	if (!halt.is_bound() && !dep)
	{
		return false;
	}

	slist_tpl<convoihandle_t> &available_convoys = halt.is_bound() ? halt->get_laid_over() : dep->access_convoy_list();
	const waytype_t waytype = get_schedule()->get_waytype();
	const uint16 taker_line_id = get_line().is_bound() ? get_line().get_id() : 0;

	for (auto cnv : available_convoys)
	{
		if (cnv.is_bound())
		{
			const uint8 cnv_vehicle_count = cnv->get_vehicle_count();
			for (uint8 i = 0; i < cnv_vehicle_count; i++)
			{
				vehicle_t *const v = cnv->get_vehicle(i);
				if (pool_vehicle_ineligibility(v, cnv.get_rep(), waytype, self.get_id(), taker_line_id) == pool_eligible && cargo_served(v))
				{
					available.append(v);
				}
			}
		}
	}

	if (dep)
	{
		slist_tpl<vehicle_t*>& depot_vehicles = dep->get_vehicle_list();
		for (auto v : depot_vehicles)
		{
			if (!v->get_is_mothballed() && cargo_served(v))
			{
				available.append(v);
			}
		}
	}

	return true;
}


void convoi_t::get_forward_consist(vector_tpl<vehicle_t*> &consist) const
{
	const uint8 own_vehicle_count = get_vehicle_count();
	for (uint8 i = 0; i < own_vehicle_count; i++)
	{
		consist.append(get_vehicle(i));
	}

	if (reversed)
	{
		execute_reverse_order(consist, consist.get_count(), false, true);
	}
}


// The multi-owner rule for an assembled consist: the owner of the first
// powered vehicle that has an owner must permit every other vehicle owner to
// use its ways. The paired solver applies the same rule incrementally while it
// searches; this check covers the single-order matcher and its optional-slot
// variant.
static bool consist_owners_permitted(const vector_tpl<vehicle_t*> &consist, convoi_t::consist_order_failure_t *failure = nullptr)
{
	player_t *operator_owner = nullptr;
	for (vehicle_t *const v : consist)
	{
		if (v->get_desc()->get_power() > 0 && v->get_owner())
		{
			operator_owner = v->get_owner();
			break;
		}
	}
	if (!operator_owner)
	{
		return true;
	}
	for (vehicle_t *const v : consist)
	{
		player_t *const owner = v->get_owner();
		if (owner && owner != operator_owner && !operator_owner->allows_access_to(owner->get_player_nr()))
		{
			if (failure)
			{
				failure->reason = convoi_t::consist_order_failure_t::access_refused;
				failure->type = v->get_desc();
				failure->vehicle_owner = owner;
				failure->operator_owner = operator_owner;
			}
			return false;
		}
	}
	return true;
}


// Fill the failure diagnostic for an authored slot that the matcher could not
// fill. A Replace slot whose type matches no other available vehicle gets the
// explicit no-other-candidate reason; otherwise the matching vehicles may have
// existed but been unable to stand in that position (type, coupling or load
// requirement), which the general reason covers. Runs only on the failure path
// and reads nothing that the matching itself does not read.
static void set_slot_failure(const consist_order_t &order, const vector_tpl<vehicle_t*> &available, const vector_tpl<vehicle_t*> &shadow, uint32 slot, convoi_t::consist_order_failure_t *failure)
{
	if (!failure || slot >= order.get_count())
	{
		return;
	}
	const consist_order_element_t &element = order.get_order(slot);
	failure->slot = slot;
	failure->reason = convoi_t::consist_order_failure_t::no_candidate;
	if (!element.is_replace())
	{
		return;
	}
	for (vehicle_t *const v : available)
	{
		if (slot < shadow.get_count() && v == shadow.get_element(slot))
		{
			// The vehicle already in this position is never a candidate for a
			// Replace slot.
			continue;
		}
		for (uint32 j = 0; j < element.get_count(); j++)
		{
			if (v->matches_consist_order_element(element, j))
			{
				return;
			}
		}
	}
	failure->reason = convoi_t::consist_order_failure_t::replace_no_candidate;
}


convoi_t::consist_order_process_result convoi_t::match_consist_order(const consist_order_t &order, const vector_tpl<vehicle_t*> &available_vehicles, const vector_tpl<vehicle_t*> &shadow_consist, vector_tpl<vehicle_t*> &final_consist, vector_tpl<bool> &final_reversed, const cargo_service_context_t *cargo_service, consist_order_failure_t *failure) const
{
	convoi_t::consist_order_process_result success = fail;

	bool has_optional_slot = false;
	for (uint32 i = 0; i < order.get_count(); i++)
	{
		has_optional_slot |= order.get_order(i).is_optional();
	}
	if (has_optional_slot)
	{
		final_consist.clear();
		final_reversed.clear();
		optional_consist_matcher_t matcher;
		matcher.order = &order;
		matcher.available = &available_vehicles;
		matcher.shadow = &shadow_consist;
		matcher.cargo_service = cargo_service;
		if (matcher.search(0))
		{
			final_consist = matcher.chosen;
			final_reversed = matcher.chosen_reversed;
			bool unchanged = final_consist.get_count() == shadow_consist.get_count();
			for (uint32 i = 0; unchanged && i < final_consist.get_count(); i++)
			{
				unchanged = final_consist.get_element(i) == shadow_consist.get_element(i)
					&& final_reversed.get_element(i) == final_consist.get_element(i)->is_reversed();
			}
			if (!unchanged && !consist_owners_permitted(final_consist, failure))
			{
				return fail;
			}
			return unchanged ? no_change_needed : succeed;
		}
		if (failure)
		{
			if (matcher.failure_slot != UINT32_MAX_VALUE)
			{
				set_slot_failure(order, available_vehicles, shadow_consist, matcher.failure_slot, failure);
			}
			else if (matcher.saw_unpowered_complete)
			{
				failure->reason = consist_order_failure_t::no_power;
			}
			else
			{
				// Every slot is optional and none could be filled.
				set_slot_failure(order, available_vehicles, shadow_consist, 0, failure);
			}
		}
		return fail;
	}

	final_reversed.clear();
	const uint32 element_count = order.get_count();
	uint32 existing_vehicle_count = 0;
	uint32 missing_slot = UINT32_MAX_VALUE;

	for (uint32 k = 0; k < element_count && (k == 0 || k < element_count - 1u) && final_consist.get_count() < element_count; k++)
	{
		// Run this recursively in case combinations are available that do not work in the first run.
		vehicle_t* pass_over_vehicle = nullptr;
		existing_vehicle_count = 0;
		if (k > 0)
		{
			if (final_consist.empty() || k >= final_consist.get_count())
			{
				// There is no point in trying again here.
				break;
			}

			pass_over_vehicle = final_consist[k];
			// Start again
			final_consist.clear();
			final_reversed.clear();
		}
		// Reset after the early break: a pass that scans no slots keeps the
		// previous pass's missing slot.
		missing_slot = UINT32_MAX_VALUE;

		for (uint32 i = 0; i < element_count; i++)
		{
			const consist_order_element_t& element = order.get_order(i);
			const uint32 filled_before = final_consist.get_count();
			const uint32 priority_count = element.get_count();
			// A replace slot must not keep the vehicle already in this position.
			// Its candidates come from the consist's other vehicles and from the
			// stop's pool, and a fully replenished candidate is preferred. This
			// is the rotation setting (for example, a fresh horse for a tired one
			// of the same type).
			const bool replace_slot = element.is_replace();
			const uint8 replenishment_passes = replace_slot ? 2 : 1;
			bool matched_this_element = false;

			for (uint32 j = 0; j < priority_count && !matched_this_element; j++)
			{
				bool chosen_reversed = false;
				if (!replace_slot && i < shadow_consist.get_count() && shadow_consist[i]
					&& !final_consist.is_contained(shadow_consist[i])
					&& (!cargo_service || vehicle_cargo_is_served_by(shadow_consist[i], *cargo_service))
					&& shadow_consist[i]->matches_consist_order_element(element, j)
					&& choose_candidate_orientation(shadow_consist[i], i, element_count, final_consist, final_reversed, chosen_reversed))
				{
					// The existing vehicle in its existing position is the first
					// choice. Trying it first keeps a consist that already stands in
					// the order at zero coupling cost; a different vehicle is chosen
					// when this one does not fit. The vehicle may still be in the
					// right position but the wrong orientation.
					final_consist.append(shadow_consist[i]);
					final_reversed.append(chosen_reversed);
					existing_vehicle_count++;
					break;
				}
				for (uint8 pass = 0; pass < replenishment_passes && !matched_this_element; pass++)
				{
					for (auto veh : available_vehicles)
					{
						if (replace_slot
							&& (veh->needs_replenishment() != (pass == 1)
								|| (i < shadow_consist.get_count() && veh == shadow_consist[i])))
						{
							// Pass 0 takes fully replenished candidates only; pass 1
							// takes the rest. The vehicle already in this position is
							// never a candidate for a replace slot.
							continue;
						}
						if (i > 0 && i - 1 == k && pass_over_vehicle == veh)
						{
							// Skip putting this vehicle into this slot if the last run did not work
							continue;
						}
						else if (veh->matches_consist_order_element(element, j) && !final_consist.is_contained(veh)
							&& (!cargo_service || vehicle_cargo_is_served_by(veh, *cargo_service))
							&& choose_candidate_orientation(veh, i, element_count, final_consist, final_reversed, chosen_reversed))
						{
							final_consist.append(veh);
							final_reversed.append(chosen_reversed);
							matched_this_element = true;
							break;
						}
					}
				}
			}
			if (final_consist.get_count() == filled_before && missing_slot == UINT32_MAX_VALUE)
			{
				missing_slot = i;
			}
		}
	}

	if (final_consist.get_count() == element_count)
	{
		bool orientation_changed = false;
		for (uint32 i = 0; i < final_consist.get_count(); i++)
		{
			if (final_consist.get_element(i)->is_reversed() != final_reversed.get_element(i))
			{
				orientation_changed = true;
				break;
			}
		}
		if (existing_vehicle_count == element_count && element_count == shadow_consist.get_count() && !orientation_changed)
		{
			success = no_change_needed;
		}
		else if(!final_consist.empty())
		{
			// Check whether the new consist has power. If not, it should not be used.
			// The player needs to be responsible for ensuring that all possible combinations provided for by the order are powered.
			bool has_power = false;
			for (auto v : final_consist)
			{
				if (v->get_desc()->get_power() > 0)
				{
					has_power = true;
					break;
				}
			}

			if (!has_power)
			{
				if (failure)
				{
					failure->reason = consist_order_failure_t::no_power;
				}
			}
			else if (consist_owners_permitted(final_consist, failure))
			{
				success = succeed;
			}
		}
	}
	else if (failure)
	{
		// The first authored slot that appended no vehicle in the last pass;
		// when a retry pass ended early, the first index beyond the vehicles
		// chosen so far.
		set_slot_failure(order, available_vehicles, shadow_consist,
			missing_slot != UINT32_MAX_VALUE ? missing_slot : final_consist.get_count(), failure);
	}

	return success;
}

struct recombination_layout_slot_t
{
	koord3d pos;
	uint8 steps;
	ribi_t::ribi direction;
};


// The time needed to turn one vehicle at a stop. A powered bidirectional
// vehicle reverses under its own power; a hauled vehicle needs a turntable.
// These are the existing reversal times used by terminal reversals, so the
// delay is grounded in a setting rather than a new tuning value.
uint32 convoi_t::vehicle_turn_delay_ticks(const vehicle_t *v)
{
	if (!v->get_desc()->is_bidirectional())
	{
		return 0;
	}
	return v->get_desc()->get_power() > 0
		? welt->get_settings().get_unit_reverse_time()
		: welt->get_settings().get_turntable_reverse_time();
}


// Unload the cargo that a newly loose convoy must deliver at the stop.
// A loose loaded wagon keeps its through load: the wagon is the unit of
// collection. A passenger or TPO mail packet whose next transfer is this stop
// is different: it must leave the vehicle here, where the ordinary halt
// loading pass can rebook it. Passenger and TPO mail vehicles therefore use a
// destination-or-next-transfer pass; goods and non-TPO mail keep the
// destination-only pass.
static void unload_newly_loose_cargo(convoi_t *cnv, halthandle_t halt)
{
	if (!cnv || !halt.is_bound())
	{
		return;
	}
	const bool mail_uses_passenger_system = cnv->get_catering_level(goods_manager_t::INDEX_MAIL) > 0;
	for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		const vehicle_t *const v = cnv->get_vehicle(i);
		const bool passenger_system = v->get_cargo_type() == goods_manager_t::passengers
			|| (mail_uses_passenger_system && v->get_cargo_type() == goods_manager_t::mail);
		cnv->unload_individual_vehicle_at(i, halt, false, false, !passenger_system);
	}
}


// A coupling between two adjacent vehicles of a consist. `front` is the
// vehicle nearer the front of the train in the convoy's current direction.
struct coupling_pair_t
{
	const vehicle_t *front;
	const vehicle_t *rear;
};


static bool coupling_pairs_contain(const vector_tpl<coupling_pair_t> &pairs, const vehicle_t *front, const vehicle_t *rear)
{
	for (uint32 i = 0; i < pairs.get_count(); i++)
	{
		const coupling_pair_t &pair = pairs.get_element(i);
		if (pair.front == front && pair.rear == rear)
		{
			return true;
		}
	}
	return false;
}


// Record the couplings between adjacent vehicles of a consist.
static void append_coupling_pairs(const convoi_t *cnv, vector_tpl<coupling_pair_t> &pairs)
{
	if (!cnv)
	{
		return;
	}
	for (uint32 i = 0; i + 1 < cnv->get_vehicle_count(); i++)
	{
		coupling_pair_t pair;
		pair.front = cnv->get_vehicle(i);
		pair.rear = cnv->get_vehicle(i + 1);
		pairs.append(pair);
	}
}


// Count the coupling and uncoupling operations needed to turn the consists the
// given final vehicles belong to at the time of the call into those final
// consists. One operation is one coupling or uncoupling between two vehicles. A
// coupling inside a block of vehicles that leave or join together is not an
// operation: the block stays coupled. The count covers every consist the
// operation touches, so two consists that exchange vehicles share one total.
// Each final consist must be in the physical order of the convoy that receives
// it.
static uint32 count_shunt_coupling_operations(const vector_tpl<vehicle_t*> *const *finals, uint8 final_count)
{
	vector_tpl<const convoi_t*> source_convoys;
	vector_tpl<const vehicle_t*> final_vehicles;
	for (uint8 f = 0; f < final_count; f++)
	{
		for (uint32 i = 0; i < finals[f]->get_count(); i++)
		{
			const vehicle_t *const v = finals[f]->get_element(i);
			final_vehicles.append(v);
			const convoi_t *const cnv = v->get_convoi();
			if (cnv && !source_convoys.is_contained(cnv))
			{
				source_convoys.append(cnv);
			}
		}
	}

	vector_tpl<coupling_pair_t> old_pairs;
	for (uint32 i = 0; i < source_convoys.get_count(); i++)
	{
		append_coupling_pairs(source_convoys.get_element(i), old_pairs);
	}

	vector_tpl<coupling_pair_t> new_pairs;
	for (uint8 f = 0; f < final_count; f++)
	{
		for (uint32 i = 0; i + 1 < finals[f]->get_count(); i++)
		{
			coupling_pair_t pair;
			pair.front = finals[f]->get_element(i);
			pair.rear = finals[f]->get_element(i + 1);
			new_pairs.append(pair);
		}
	}

	uint32 operations = 0;
	// A coupling in a final consist that was not a coupling in a source
	// consist is made.
	for (uint32 i = 0; i < new_pairs.get_count(); i++)
	{
		const coupling_pair_t &pair = new_pairs.get_element(i);
		if (!coupling_pairs_contain(old_pairs, pair.front, pair.rear))
		{
			operations++;
		}
	}
	// A source coupling that is not a coupling in a final consist is broken
	// when at least one of its vehicles is in a final consist. A pair entirely
	// inside a block that leaves together is not broken.
	for (uint32 i = 0; i < old_pairs.get_count(); i++)
	{
		const coupling_pair_t &pair = old_pairs.get_element(i);
		if (!coupling_pairs_contain(new_pairs, pair.front, pair.rear)
			&& (final_vehicles.is_contained(pair.front) || final_vehicles.is_contained(pair.rear)))
		{
			operations++;
		}
	}
	return operations;
}


// Splits this Consist into one Consist per vehicle at the given stop. Each new
// Consist waits there in LAYOVER as loose stock, so it is available to the
// stop's consist orders, and this emptied Consist is destroyed. A vehicle keeps
// its tile position, so the vehicles stay where the Consist stopped. The stop
// need not support layover: the schedule entry that reaches here is written by
// the 'T' command of tool_change_depot_t::init() only after the stop has been
// checked, and a split that failed here would strand the vehicles.
bool convoi_t::disassemble_at_stop(halthandle_t halt)
{
	if (!halt.is_bound())
	{
		return false;
	}

	// This Consist's tiles are handed over to the vehicles, which each reserve
	// their own tile below. Its reservations must be released first, or a new
	// Consist cannot reserve a tile that this one still holds.
	unreserve_route();

	// remove_vehicle_at(0) returns NULL when no vehicle is left. Removing from
	// the front preserves the remaining vehicles' tile positions.
	while (vehicle_t *const v = remove_vehicle_at(0))
	{
		v->set_leading(false);
		v->set_last(false);
		v->clear_loose_recipient();
		v->set_loose_recipient_any();
		v->mark_loose_at(welt->get_ticks());

		convoi_t *const loose = new convoi_t(owner);
		loose->arrival_time = welt->get_ticks();
		loose->add_vehicle(v);
		loose->front()->set_leading(true);
		loose->back()->set_last(true);

		depot_t *const home_depot = depot_t::find_nearest_depot(v->get_pos(), v);
		loose->set_home_depot(home_depot ? home_depot->get_pos() : koord3d::invalid);
		loose->set_name(v->get_desc()->get_name());
		loose->set_blank_route();
		loose->reserve_own_tiles();
		loose->enter_layover(halt);
		loose->create_schedule();

		// A vehicle that has just left the Consist has not had this stop's
		// unload pass. Discharge its cargo for this stop before it waits.
		unload_newly_loose_cargo(loose, halt);
	}

	last_stop_id = halt.get_id();
	self_destruct();
	return true;
}


uint32 convoi_t::commit_recombined_consist(vector_tpl<vehicle_t*> const& vehicles, vector_tpl<bool> const& vehicles_reversed, halthandle_t halt, uint16 recipient_id, bool recipient_is_convoy, convoihandle_t *split_candidate, convoihandle_t joining_convoy, bool recipient_is_any, bool recipient_is_same, uint32 *coupling_operations, bool defer_unload)
{
	// Assumptions: the vector consists of an ordered set of vehicles to make up the new consist.
	// The vehicles may include vehicles already present in the consist, but will always include
	// at least one change from the current arrangement.

	// Count the couplings before this function moves any vehicle, while every
	// vehicle still belongs to its source consist.
	const vector_tpl<vehicle_t*> *const final_consists[1] = { &vehicles };
	const uint32 coupling_operations_count = count_shunt_coupling_operations(final_consists, 1);
	if (coupling_operations)
	{
		*coupling_operations = coupling_operations_count;
	}

	// A vehicle that becomes loose stock keeps its load unless the entry explicitly
	// asks for the payload to be discharged.
	const bool discharge_payload = schedule && schedule->get_current_entry().is_flag_set(schedule_entry_t::discharge_payload);

	// Apply the orientation chosen by the matcher. A vehicle whose orientation
	// changes is turned during the shunting delay, which the caller adds to the
	// shunting time.
	uint32 turn_ticks = 0;
	for (uint32 i = 0; i < vehicles.get_count() && i < vehicles_reversed.get_count(); i++)
	{
		vehicle_t *const v = vehicles.get_element(i);
		const bool chosen_reversed = vehicles_reversed.get_element(i);
		if (v->is_reversed() != chosen_reversed)
		{
			turn_ticks += vehicle_turn_delay_ticks(v);
			v->set_reversed(chosen_reversed);
			v->refresh_image();
		}
	}

	// When the receiver reached the joining convoy's coupling point under a
	// committed coupling approach, the two consists have a physical order along
	// the track. Record the occupied positions before any vehicle is detached,
	// so that the final consist can be laid out in the space the two consists
	// occupied.
	bool can_lay_out =
		joining_convoy.is_bound()
		&& joining_convoy.get_rep() != this
		&& recombination_approach_is_mover
		&& recombination_approach_partner == joining_convoy
		&& joining_convoy->get_vehicle_count() > 0
		&& !route.empty()
		&& route.back() == joining_convoy->get_recombination_contact_pos();

	vector_tpl<recombination_layout_slot_t> layout_slots;
	if (can_lay_out)
	{
		// The donor is ahead of the receiver, so its remainder keeps the front
		// slots and the receiver's final consist takes the slots behind it.
		convoi_t *const order[2] = { joining_convoy.get_rep(), this };
		for (uint8 side = 0; side < 2; side++)
		{
			for (uint8 i = 0; i < order[side]->get_vehicle_count(); i++)
			{
				vehicle_t *const v = order[side]->get_vehicle(i);
				recombination_layout_slot_t slot;
				slot.pos = v->get_pos();
				slot.steps = v->get_steps();
				slot.direction = v->get_direction();
				layout_slots.append(slot);
			}
		}
		// A laid-over donor has no place in the physical order of the two
		// consists, and the final consist cannot be longer than the slots.
		for (uint32 i = 0; i < vehicles.get_count() && can_lay_out; i++)
		{
			convoi_t *const source = vehicles.get_element(i)->get_convoi();
			if (source != this && source != joining_convoy.get_rep())
			{
				can_lay_out = false;
			}
		}
		if (vehicles.get_count() > layout_slots.get_count())
		{
			can_lay_out = false;
		}
	}

	// A split-off group may become a running convoy, so its vehicle array
	// records the order the vehicles stand in: index 0 is the front of travel.
	// Record that order before the removal loop changes the array; the group is
	// restored to it below.
	vector_tpl<vehicle_t*> source_order;
	if (split_candidate)
	{
		for (uint8 i = 0; i < vehicle_count; i++)
		{
			source_order.append(vehicle[i]);
		}
	}

	vehicle[0]->set_leading(false);
	vehicle[vehicle_count - 1]->set_last(false);

	vector_tpl<vehicle_t*> displaced_vehicles;
	convoi_t* new_lead_cnv = vehicles[0]->get_convoi();
	koord3d rear_pos = back()->get_pos();

	const uint32 new_vehicle_count = vehicles.get_count();
	const uint8 old_vehicle_count = vehicle_count;
	uint8 index_offset = 0;
	for(uint32 i = 0; i < max(new_vehicle_count, (uint32)old_vehicle_count); i ++)
	{
		vehicle_t* new_vehicle = i < new_vehicle_count ? vehicles[i] : nullptr;
		vehicle_t* existing_vehicle = i < old_vehicle_count ? get_vehicle((uint8)i) : nullptr;
		if (new_vehicle == existing_vehicle && existing_vehicle)
		{
			// The new vehicle matches the existing vehicle. Do nothing.
			continue;
		}

		if (!new_vehicle)
		{
			uint8 remove_index;
			if (i >= new_vehicle_count)
			{
				// We have reached the end of the new vehicles but there are still vehicles left in the consist.
				// Remove them. Note that what will happen is that the number of vehicles in the consist will reduce,
				// so we need to remove the rear vehicle not the vehicle at position i.
				remove_index = vehicle_count - 1u;
			}
			else
			{
				// We have encountered an empty vehicle description element.
				remove_index = i;
				index_offset++;
			}
			// A displaced vehicle that becomes loose stock keeps its load. The
			// split-off group of a division is not yet known to be loose stock
			// either, so it also keeps its load pending promotion (see
			// form_divided_portion). Only an explicit discharge_payload entry
			// forces the load off.
			if (!split_candidate && discharge_payload)
			{
				unload_individual_vehicle_at(i, halt, true);
			}
			vehicle_t* removed_vehicle = remove_vehicle_at(remove_index - index_offset);
			removed_vehicle->set_loose_recipient(recipient_id, recipient_is_convoy, recipient_is_same);
			removed_vehicle->mark_loose_at(welt->get_ticks());
			if (recipient_is_any)
			{
				removed_vehicle->set_loose_recipient_any();
			}
			if (!split_candidate && new_lead_cnv && new_lead_cnv->get_state() == LAYOVER)
			{
				new_lead_cnv->add_vehicle(removed_vehicle);
				grund_t* const gr = welt->lookup(new_lead_cnv->get_pos());
				removed_vehicle->reposition_vehicle(gr);
			}
			else
			{
				displaced_vehicles.append(removed_vehicle);
			}

			continue;
		}

		if (!existing_vehicle)
		{
			// We have reached the end of the existing vehicles in the consist, but there are more vehicles to add.
			// Add them.
			convoi_t* previous_cnv = new_vehicle->get_convoi();

			if (previous_cnv)
			{
				if (previous_cnv != this && previous_cnv->get_state() == LAYOVER)
				{
					new_vehicle->record_loose_collection(welt->get_ticks(), previous_cnv->get_arrival_time());
				}
				previous_cnv->remove_vehicle(new_vehicle);
			}
			add_vehicle(new_vehicle);
			if (!can_lay_out)
			{
				grund_t* const gr = welt->lookup(rear_pos);
				new_vehicle->reposition_vehicle(gr);
			}
			continue;
		}

		// Reaching here, we should have both new and existing vehicles.
		// Substitute the new for the old.

		convoi_t* new_vehicle_cnv = new_vehicle->get_convoi();
		if (new_vehicle_cnv == this)
		{
			// We are just moving vehicles within the same consist.
			// Swap if the new vehicle is from later in the consist and is thus yet to be processed.

			const uint8 new_vehicle_index = get_vehicle_index(new_vehicle);
			move_vehicle(new_vehicle_index, i, new_vehicle_index > i);
		}
		else if (new_vehicle_cnv)
		{
			// A substituted-out vehicle leaves the scheduled consist and becomes
			// loose stock, so it keeps its load like a removed vehicle. Only an
			// explicit discharge_payload entry forces the load off.
			if (!split_candidate && discharge_payload)
			{
				unload_individual_vehicle_at(i, halt, true);
			}
			if (new_vehicle_cnv != this && new_vehicle_cnv->get_state() == LAYOVER)
			{
				new_vehicle->record_loose_collection(welt->get_ticks(), new_vehicle_cnv->get_arrival_time());
			}
			new_vehicle_cnv->remove_vehicle(new_vehicle);
			grund_t* const gr = welt->lookup(new_vehicle->get_pos());
			vehicle_t* removed_vehicle = substitute_vehicle(new_vehicle, i);
			removed_vehicle->reposition_vehicle(gr);
			removed_vehicle->set_loose_recipient(recipient_id, recipient_is_convoy, recipient_is_same);
			removed_vehicle->mark_loose_at(welt->get_ticks());
			if (recipient_is_any)
			{
				removed_vehicle->set_loose_recipient_any();
			}

			if (!split_candidate && new_vehicle_cnv->get_state() == LAYOVER)
			{
				new_vehicle_cnv->add_vehicle(removed_vehicle);
				new_vehicle_cnv->update_default_name(new_vehicle);
			}
			else
			{
				displaced_vehicles.append(removed_vehicle);
			}
		}
	}

	// Restore the standing order of the split-off group. The group becomes a
	// new running convoy whose front is its first vehicle. The removal loop
	// reaches vehicles from the rear, so it collects them rear-first; this
	// block puts the vehicle that stood at the front first. A portion
	// continuing in the direction it already faces then departs in that order.
	// If the target schedule departs the other way, the ordinary departure
	// logic reverses the order or drives from the rear cab as the vehicle
	// descriptors allow.
	if (split_candidate && displaced_vehicles.get_count() > 1)
	{
		vector_tpl<vehicle_t*> ordered_displaced;
		for (vehicle_t *const v : source_order)
		{
			if (displaced_vehicles.is_contained(v))
			{
				ordered_displaced.append(v);
			}
		}
		displaced_vehicles = ordered_displaced;
	}

	vehicle[0]->set_leading(true);
	vehicle[vehicle_count - 1]->set_last(true);

	// Every vehicle now in the active consist is no longer loose.
	for (vehicle_t* v : vehicles)
	{
		v->clear_loose_recipient();
	}

	if (can_lay_out)
	{
		convoi_t *const donor = joining_convoy.get_rep();
		if (donor->get_vehicle_count() > 0)
		{
			// The donor's remainder moves forward into the freed slots, so its
			// former reservations are not necessarily its occupied tiles.
			donor->unreserve_route();
		}
		uint32 slot_index = 0;
		// The donor's remainder keeps the front slots.
		for (uint8 i = 0; i < donor->get_vehicle_count() && slot_index < layout_slots.get_count(); i++)
		{
			const recombination_layout_slot_t &slot = layout_slots.get_element(slot_index++);
			donor->get_vehicle(i)->set_layout_position(slot.pos, slot.steps, slot.direction);
		}
		// The receiver's final consist follows.
		for (uint32 i = 0; i < vehicles.get_count() && slot_index < layout_slots.get_count(); i++)
		{
			const recombination_layout_slot_t &slot = layout_slots.get_element(slot_index++);
			vehicles.get_element(i)->set_layout_position(slot.pos, slot.steps, slot.direction);
		}
		// Loose stock takes the remaining slots behind the receiver.
		for (uint32 i = 0; i < displaced_vehicles.get_count() && slot_index < layout_slots.get_count(); i++)
		{
			const recombination_layout_slot_t &slot = layout_slots.get_element(slot_index++);
			displaced_vehicles.get_element(i)->set_layout_position(slot.pos, slot.steps, slot.direction);
		}
		if (donor->get_vehicle_count() > 0)
		{
			donor->reserve_own_tiles();
		}
	}

	unreserve_route();
	reserve_own_tiles();

	// Deal with vehicles displaced from the consist that cannot simply be appended to an existing laid over consist
	if (!displaced_vehicles.empty())
	{
		convoi_t* cnv = new convoi_t(owner); // Create a new cnv and lay it over in situ
		cnv->arrival_time = welt->get_ticks();
		for (auto v : displaced_vehicles)
		{
			if (v)
			{
				cnv->add_vehicle(v);
			}
		}
		cnv->front()->set_leading(true);
		cnv->back()->set_last(true);

		// The nearest depot suitable for the displaced vehicles is the useful home
		// depot here; the receiving convoy's home depot is likely to be remote.
		depot_t* home_depot = depot_t::find_nearest_depot(displaced_vehicles[0]->get_pos(), displaced_vehicles[0]);
		cnv->set_home_depot(home_depot ? home_depot->get_pos() : koord3d::invalid);
		cnv->set_name(displaced_vehicles[0]->get_desc()->get_name());
		cnv->set_blank_route();
		cnv->reserve_own_tiles();
		cnv->enter_layover(halt);
		cnv->create_schedule();

		// A displaced vehicle from the joining convoy may not have received
		// that convoy's arrival unload pass. Discharge any packet whose
		// destination or next transfer is this stop before the vehicle waits.
		unload_newly_loose_cargo(cnv, halt);

		if (split_candidate)
		{
			*split_candidate = cnv->self;
		}
	}

	// A vehicle that joined from another convoy may not have received that
	// convoy's arrival unload pass. Discharge any packet whose destination or
	// next transfer is this stop before the consist departs. A division waits
	// until both portions are known, so that passengers and goods can move to a
	// portion that serves them first. A portion being formed also waits for its
	// target schedule, which is assigned after this commit; the caller then
	// discharges with that schedule and through cargo stays aboard.
	if (halt.is_bound() && !split_candidate && !defer_unload)
	{
		unload_cargo_for_stop(halt);
	}

	return turn_ticks;
}


bool convoi_t::resolve_uncouple_target(const schedule_entry_t &entry, halthandle_t halt, uncouple_target_t &target)
{
	target = uncouple_target_t();

	// A zero target is a plain uncouple: no portion receives a schedule.
	if (!entry.is_flag_set(schedule_entry_t::uncouple) || entry.target_id_uncouple == 0)
	{
		return false;
	}

	if (entry.is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv))
	{
		target.convoy.set_id(entry.target_id_uncouple);
		if (target.convoy.is_bound() && target.convoy->get_line().is_bound())
		{
			target.line = target.convoy->get_line();
		}
	}
	else
	{
		target.line.set_id(entry.target_id_uncouple);
	}

	schedule_t *const target_schedule = target.line.is_bound() ? target.line->get_schedule() : (target.convoy.is_bound() ? target.convoy->get_schedule() : nullptr);
	if (!target_schedule)
	{
		return false;
	}

	const uint8 entry_index = target_schedule->get_entry_from_unique_id(entry.target_unique_entry_uncouple);
	if (entry_index == 255 || !target_schedule->entry_has_consist_order(entry.target_unique_entry_uncouple))
	{
		return false;
	}

	const player_t *const target_owner = target.line.is_bound() ? target.line->get_owner() : target.convoy->get_owner();
	if (!halt.is_bound() || halt != haltestelle_t::get_halt(target_schedule->entries[entry_index].pos, target_owner))
	{
		// The target entry is at a different stop, so it cannot receive a split-off portion here.
		return false;
	}

	target.schedule = target_schedule;
	target.entry_index = entry_index;
	return true;
}


void convoi_t::form_divided_portion(convoihandle_t portion, halthandle_t halt, const schedule_entry_t &source_entry, const uncouple_target_t &target, uint32 source_coupling_operations)
{
	const uint16 target_unique_id = target.schedule->get_unique_id_from_entry(target.entry_index);

	// The target entry's order defines the split-off group's end state. It may
	// draw on the stop's laid-over vehicles; vehicles that it releases remain
	// ordinary loose stock under the existing commit rules.
	const bool target_reverse = source_entry.is_flag_set(schedule_entry_t::uncouple_target_sch_is_reversed);
	cargo_service_context_t target_context;
	target_context.schedule = target.schedule;
	target_context.entry = target.entry_index;
	target_context.reverse = target_reverse;
	target_context.owner = portion->get_owner();
	target_context.halt = halt;
	uint32 turn_ticks = 0;
	uint32 portion_coupling_operations = 0;
	const consist_order_process_result result = portion->process_consist_order(target.schedule->get_consist_order(target_unique_id), halt, nullptr, convoihandle_t(), nullptr, &turn_ticks, &portion_coupling_operations, &target_context);

	// A promoted portion must be able to take every packet it carries. If the
	// target schedule does not serve a packet's next transfer or destination,
	// the portion stays loose at the stop rather than carrying that packet past
	// the divide. Cargo that is for the divide itself is deliverable here and is
	// unloaded by unload_cargo_for_stop after promotion.
	bool cargo_served = true;
	for (uint8 i = 0; i < portion->get_vehicle_count() && cargo_served; i++)
	{
		const vehicle_t *const v = portion->get_vehicle(i);
		for (uint8 c = 0; c < v->get_number_of_classes() && cargo_served; c++)
		{
			for (const ware_t &w : v->get_cargo(c))
			{
				if (w.get_zwischenziel() == halt || w.get_ziel() == halt)
				{
					continue;
				}
				if (!schedule_serves_packet_from(target.schedule, target.entry_index, target_reverse, portion->get_owner(), w))
				{
					cargo_served = false;
					break;
				}
			}
		}
	}

	if ((result != succeed && result != no_change_needed) || !portion->has_power() || !cargo_served)
	{
		// The group cannot be promoted, so it is loose stock at the stop and
		// keeps its load. process_consist_order itself tests power only when it
		// re-forms the consist, so an unchanged portion can still be unpowered.
		// Only an explicit discharge_payload entry forces the load off.
		if (!cargo_served)
		{
			dbg->warning("convoi_t::form_divided_portion", "Split-off portion of %s kept as loose stock: its schedule does not serve all cargo aboard", get_name());
		}
		if (source_entry.is_flag_set(schedule_entry_t::discharge_payload))
		{
			for (uint8 i = 0; i < portion->get_vehicle_count(); i++)
			{
				portion->unload_individual_vehicle_at(i, halt, true);
			}
		}
		return;
	}

	// The portion now runs a schedule, so it must no longer be registered as
	// loose stock. Deregister through the halt directly: the portion's front
	// vehicle need not be on the halt tile at which its group was registered.
	if (halt.is_bound())
	{
		halt->remove_laid_over(portion);
	}

	if (target.line.is_bound())
	{
		portion->set_line(target.line);
	}
	else
	{
		portion->set_schedule(target.convoy->get_schedule()->copy());
	}

	schedule_t *const portion_schedule = portion->get_schedule();
	portion_schedule->set_current_stop(target.entry_index);
	portion->set_reverse_schedule(source_entry.is_flag_set(schedule_entry_t::uncouple_target_sch_is_reversed));

	// The portion starts, rather than ends, its journey at this stop. Recording
	// this stop in the convoy's last stop id prevents the next loading pass
	// from treating the target entry as a fresh arrival and processing its
	// consist order a second time.
	portion->last_stop_id = halt.get_id();
	// The portion shares the source consist's arrival time at this stop.
	portion->arrival_time = arrival_time;
	portion->set_last_stop_was_depot(false);

	// The portion has not travelled a leg since assuming the target schedule.
	// Setting each vehicle's last stop to its current position, as when a
	// convoy leaves a depot, makes laden() measure a zero-length journey, so no
	// journey-time sample is taken, leaves the range estimate at zero and lets
	// departure booking treat this stop as the start of the leg. The first
	// loading pass then sees no movement since this position: it skips
	// unloading and leaves the loading time at zero, so the shunting delay is
	// the portion's dwell here. Later stops refresh the last stop positions
	// normally.
	for (uint8 i = 0; i < portion->get_vehicle_count(); i++)
	{
		vehicle_t *const v = portion->get_vehicle(i);
		v->last_stop_pos = v->get_pos();
	}

	// The portion did not receive the source convoy's arrival unload pass, so
	// discharge any packet whose destination or next transfer is this stop.
	portion->unload_cargo_for_stop(halt);

	portion->front()->set_leading(true);
	portion->back()->set_last(true);

	// Promotion makes this an operating convoy, so it must take part in the
	// synced-object step. Its constructor only registers it with the world's
	// convoy list. As in convoi_t::start, remove first because the list does
	// not deduplicate, but only when the portion is actually listed: remove()
	// asserts during a sync step for a listed object that is not the one being
	// deleted, and a newly created portion is not listed yet.
	if (welt->sync.contains(portion.get_rep()))
	{
		welt->sync.remove(portion.get_rep());
	}
	welt->sync.add(portion.get_rep());

	// The two portions are one shunt. Both wait for the whole operation: the
	// couplings the source performed, the cut that formed the portion and the
	// portion's own re-formation. Each adds the time needed to turn its own
	// vehicles. The portion then takes the normal loading path at the target
	// entry, which applies the entry's minimum loading and spacing before
	// departure.
	const uint32 total_coupling_operations = source_coupling_operations + portion_coupling_operations;
	portion->set_state(LOADING);
	portion->wait_lock = (sint32)shunt_delay_ticks(total_coupling_operations) + (sint32)turn_ticks;
	if (state == SHUNTING)
	{
		// The source was charged for its own couplings only.
		wait_lock += (sint32)(shunt_delay_ticks(total_coupling_operations) - shunt_delay_ticks(source_coupling_operations));
	}
}

void convoi_t::redistribute_passengers_after_division(halthandle_t halt, convoihandle_t portion, bool mail_uses_passenger_system, const vector_tpl<vehicle_t*> &original_consist)
{
	if (!halt.is_bound())
	{
		return;
	}

	convoi_t *const other = portion.is_bound() ? portion.get_rep() : nullptr;

	const auto is_rearrangeable = [mail_uses_passenger_system](const ware_t &w) -> bool
	{
		return w.is_passenger() || (w.is_mail() && mail_uses_passenger_system);
	};

	const auto retained_serves = [this, halt](const ware_t &w) -> bool
	{
		return serves_packet_from_stop(w, halt);
	};

	const auto other_serves = [other](const ware_t &w) -> bool
	{
		if (!other || !other->get_schedule() || other->get_schedule()->get_count() == 0)
		{
			return false;
		}
		return schedule_serves_packet_from(other->get_schedule(), other->get_schedule()->get_current_stop(), other->get_reverse_schedule(), other->get_owner(), w);
	};

	const auto find_vehicle_for = [](convoi_t *cnv, const ware_t &w) -> vehicle_t*
	{
		if (!cnv)
		{
			return nullptr;
		}
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *const v = cnv->get_vehicle(i);
			if (v->get_cargo_type() == w.get_desc() && v->find_accommodation_for_packet(w) != 255)
			{
				return v;
			}
		}
		return nullptr;
	};

	if (other)
	{
		// Walk the vehicles in the order they stood before the division. A
		// packet whose final group does not serve it moves to the first vehicle
		// in the group that does serve it and has accommodation. Once that
		// group has no accommodation left, the packet stays where it is and is
		// discharged by the unload at the end of this method. There is no
		// priority other than the vehicle order.
		for (vehicle_t *const source : original_consist)
		{
			if (!source)
			{
				continue;
			}
			convoi_t *const source_group = source->get_convoi();
			const bool in_retained = source_group == this;
			const bool in_split = source_group == other;
			for (uint8 c = 0; c < source->get_number_of_classes(); c++)
			{
				uint32 p = 0;
				while (p < source->get_cargo(c).get_count())
				{
					const ware_t *const packet = source->get_cargo_at(c, p);
					if (!packet)
					{
						break;
					}
					if (is_rearrangeable(*packet))
					{
						convoi_t *destination_group = nullptr;
						if (in_retained)
						{
							if (!retained_serves(*packet) && other_serves(*packet))
							{
								destination_group = other;
							}
						}
						else if (in_split)
						{
							if (!other_serves(*packet) && retained_serves(*packet))
							{
								destination_group = this;
							}
						}
						else
						{
							// A vehicle that became loose stock has no serving
							// schedule of its own.
							if (retained_serves(*packet))
							{
								destination_group = this;
							}
							else if (other_serves(*packet))
							{
								destination_group = other;
							}
						}
						if (destination_group)
						{
							vehicle_t *const destination = find_vehicle_for(destination_group, *packet);
							if (destination && source->move_cargo_to(destination, c, p))
							{
								// p now addresses the packet that followed.
								continue;
							}
						}
					}
					p++;
				}
			}
			source->prune_through_departures();
		}

		// A vehicle displaced into a different loose convoy (not the split
		// candidate) cannot be reached by the split candidate's discharge
		// below. Move its servable passengers first, then discharge the rest.
		for (vehicle_t *const source : original_consist)
		{
			convoi_t *const group = source ? source->get_convoi() : nullptr;
			const bool passenger_or_mail = source
				&& (source->get_cargo_type() == goods_manager_t::passengers
					|| (mail_uses_passenger_system && source->get_cargo_type() == goods_manager_t::mail));
			if (!group || group == this || group == other || !passenger_or_mail)
			{
				continue;
			}
			for (uint8 i = 0; i < group->get_vehicle_count(); i++)
			{
				if (group->get_vehicle(i) == source)
				{
					group->unload_individual_vehicle_at(i, halt, true);
					break;
				}
			}
		}

		// A loose passenger carriage has no serving schedule. Once the
		// passengers that another portion can carry have moved, discharge the
		// remainder at the division.
		if (!other->get_schedule() || other->get_schedule()->get_count() == 0)
		{
			for (uint8 i = 0; i < other->get_vehicle_count(); i++)
			{
				vehicle_t *const v = other->get_vehicle(i);
				const bool passenger_or_mail = v->get_cargo_type() == goods_manager_t::passengers
					|| (mail_uses_passenger_system && v->get_cargo_type() == goods_manager_t::mail);
				if (passenger_or_mail)
				{
					other->unload_individual_vehicle_at(i, halt, true);
				}
			}
		}
	}

	for (uint8 i = 0; i < vehicle_count; i++)
	{
		vehicle[i]->prune_through_departures();
	}
	if (other)
	{
		for (uint8 i = 0; i < other->get_vehicle_count(); i++)
		{
			other->get_vehicle(i)->prune_through_departures();
		}
	}

	// The retained consist has no covering portion for any packet left aboard.
	// The ordinary post-recombination unload repairs a route the retained
	// schedule can still serve and discharges the rest at this stop.
	unload_cargo_for_stop(halt);
}


void convoi_t::discharge_divergent_wagons(halthandle_t halt, const schedule_t *target_schedule, uint8 target_entry, bool target_reverse, const player_t *target_owner, bool mail_uses_passenger_system)
{
	if (!halt.is_bound() || !target_schedule)
	{
		return;
	}

	for (uint8 i = 0; i < vehicle_count; i++)
	{
		vehicle_t *const v = vehicle[i];
		if (v->get_cargo_type() == goods_manager_t::passengers
			|| (mail_uses_passenger_system && v->get_cargo_type() == goods_manager_t::mail))
		{
			// The passenger system owns these packets.
			continue;
		}

		vector_tpl<uint16> requirements;
		bool all_source = true;
		bool all_target = true;
		bool any_source = false;
		bool any_target = false;
		for (uint8 c = 0; c < v->get_number_of_classes(); c++)
		{
			for (const ware_t &w : v->get_cargo(c))
			{
				if (w.get_ziel() == halt || w.get_zwischenziel() == halt)
				{
					// Delivered at the division stop; it imposes no portion
					// requirement.
					continue;
				}
				const halthandle_t requirement = packet_requirement(w);
				if (requirement.is_bound() && !requirements.is_contained(requirement.get_id()))
				{
					requirements.append(requirement.get_id());
				}
				const bool source_serves = serves_packet_from_stop(w, halt);
				const bool target_serves = schedule_serves_packet_from(target_schedule, target_entry, target_reverse, target_owner, w);
				all_source &= source_serves;
				all_target &= target_serves;
				any_source |= source_serves;
				any_target |= target_serves;
			}
		}

		// One wagon requirement stays with the wagon even when no portion
		// serves it: it waits in the through pool. A wagon whose goods need
		// different portions is discharged at the first division where they
		// diverge.
		if (requirements.get_count() > 1 && !all_source && !all_target && (any_source || any_target))
		{
			unload_individual_vehicle_at(i, halt, true);
		}
	}
}


void convoi_t::set_blank_route()
{
	route.clear();
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		route.append(vehicle[i]->get_pos());
	}
}


// Does the entry's coupling or division target name this convoy or its line?
bool convoi_t::entry_names_this_convoy(const schedule_entry_t &entry, bool use_couple_target) const
{
	const uint16 target_id = use_couple_target ? entry.target_id_couple : entry.target_id_uncouple;
	if (target_id == 0)
	{
		return false;
	}
	const bool target_is_convoy = entry.is_flag_set(use_couple_target ? schedule_entry_t::couple_target_is_line_or_cnv : schedule_entry_t::uncouple_target_is_line_or_cnv);
	if (target_is_convoy)
	{
		convoihandle_t cnv;
		cnv.set_id(target_id);
		if (!cnv.is_bound())
		{
			return false;
		}
		if (cnv == self)
		{
			return true;
		}
		return get_line().is_bound() && cnv->get_line().is_bound() && cnv->get_line() == get_line();
	}
	linehandle_t line;
	line.set_id(target_id);
	return line.is_bound() && get_line().is_bound() && line == get_line();
}


// True when this convoy's current route to the given stop has passed the last
// signal before the first tile of that stop. A route with no signal before the
// stop is not committed: ordinary free-platform selection may proceed.
bool convoi_t::has_passed_last_signal_before_halt(halthandle_t halt) const
{
	const route_t *const current_route = get_route();
	if (!halt.is_bound() || !front() || !current_route || current_route->get_count() < 2)
	{
		return false;
	}
	const uint16 route_count = current_route->get_count();
	const uint16 start = min(front()->get_route_index(), route_count - 1u);
	sint32 halt_entry = -1;
	for (uint16 i = start; i < route_count; i++)
	{
		if (haltestelle_t::get_halt(current_route->at(i), get_owner()) == halt)
		{
			halt_entry = (sint32)i;
			break;
		}
	}
	if (halt_entry < 0)
	{
		return false;
	}
	sint32 last_signal = -1;
	for (sint32 i = halt_entry - 1; i >= 0; i--)
	{
		const grund_t *const gr = welt->lookup(current_route->at((uint16)i));
		const weg_t *const way = gr ? gr->get_weg(front()->get_waytype()) : NULL;
		if (!way || !way->has_signal())
		{
			continue;
		}
		const ribi_t::ribi ribi = ribi_type(current_route->at(max(1, i) - 1), current_route->at(min((sint32)route_count - 1, i + 1)));
		if (way->get_signal(ribi))
		{
			last_signal = i;
			break;
		}
	}
	return last_signal >= 0 && (sint32)front()->get_route_index() > last_signal;
}


void convoi_t::clear_recombination_approach()
{
	if (recombination_approach_partner.is_bound()
		&& recombination_approach_partner->recombination_approach_partner == self)
	{
		recombination_approach_partner->recombination_approach_partner = convoihandle_t();
		recombination_approach_partner->recombination_approach_is_mover = false;
	}
	recombination_approach_partner = convoihandle_t();
	recombination_approach_is_mover = false;
	recombination_contact_steps = -1;
}


bool convoi_t::get_recombination_contact_point(koord3d &pos, sint16 &steps) const
{
	if (get_vehicle_count() == 0)
	{
		return false;
	}
	const vehicle_t *const rear = back();	sint32 offset = (sint32)rear->get_steps()
		- (sint32)(rear->get_desc()->get_length() * VEHICLE_STEPS_PER_CARUNIT);
	koord3d tile = rear->get_pos();
	const koord back = koord(ribi_t::backward(rear->get_direction()));
	while (offset <= 0)
	{
		tile += back;
		offset += VEHICLE_STEPS_PER_TILE;
	}
	if (offset >= VEHICLE_STEPS_PER_TILE)
	{
		// The coupling point is exactly on the tile boundary. Keep it one step
		// inside the tile that the rear end reaches first.
		offset = VEHICLE_STEPS_PER_TILE - 1;
	}
	pos = tile;
	steps = (sint16)offset;
	return true;
}


koord3d convoi_t::get_recombination_contact_pos() const
{
	koord3d pos;
	sint16 steps;
	return get_recombination_contact_point(pos, steps) ? pos : koord3d::invalid;
}


bool convoi_t::is_recombination_contact_tile(const convoihandle_t &holder, const koord3d &pos) const
{
	const bool result = recombination_approach_is_mover
		&& call_on
		&& recombination_approach_partner.is_bound()
		&& holder.is_bound()
		&& holder == recombination_approach_partner
		&& recombination_approach_partner->get_vehicle_count() > 0
		&& pos == recombination_approach_partner->get_recombination_contact_pos()
		&& !route.empty()
		&& route.back() == pos;
	return result;
}


grund_t *convoi_t::get_recombination_contact_ground(const vehicle_t *mover)
{
	recombination_contact_steps = -1;
	if (!mover || !recombination_approach_is_mover || !recombination_approach_partner.is_bound())
	{
		return nullptr;
	}
	convoi_t *const target = recombination_approach_partner.get_rep();
	if (!target || target->get_vehicle_count() == 0)
	{
		return nullptr;
	}
	vehicle_t *const rear = target->back();
	if (!rear || rear->get_waytype() != mover->get_waytype())
	{
		return nullptr;
	}
	koord3d contact_pos;
	sint16 contact_steps;
	if (!target->get_recombination_contact_point(contact_pos, contact_steps))
	{
		return nullptr;
	}
	if (mover->get_pos() == contact_pos)
	{
		// The contact tile has been entered; the normal finish applies.
		return nullptr;
	}
	if (mover->get_pos_next() != contact_pos)
	{
		// The helper is called before each hop; only the hop into the contact
		// tile may use the coupling point.
		return nullptr;
	}
	if (mover->get_pos().z != contact_pos.z
		|| shortest_distance(mover->get_pos().get_2d(), contact_pos.get_2d()) != 1)
	{
		return nullptr;
	}
	const ribi_t::ribi to_contact = ribi_type(mover->get_pos(), contact_pos);
	if (to_contact == ribi_t::none || (to_contact & mover->get_direction()) == 0)
	{
		return nullptr;
	}
	grund_t *const gr = welt->lookup(contact_pos);
	if (!gr)
	{
		return nullptr;
	}
	const weg_t *const way = gr->get_weg(mover->get_waytype());
	if (!way || !ribi_t::is_straight(way->get_ribi_unmasked()))
	{
		return nullptr;
	}
	recombination_contact_steps = contact_steps;
	return gr;
}


sint16 convoi_t::take_recombination_contact_steps()
{
	const sint16 contact_steps = recombination_contact_steps;
	recombination_contact_steps = -1;
	return contact_steps;
}


void convoi_t::set_recombination_approach(convoihandle_t partner, bool is_mover)
{
	if (!partner.is_bound() || partner == self)
	{
		clear_recombination_approach();
		return;
	}
	if (recombination_approach_partner == partner
		&& recombination_approach_is_mover == is_mover)
	{
		return;
	}
	// A target can have only one mover approaching it. If it is already
	// approaching a third convoy, abandon this convoy's previous link and
	// leave the target's link in place.
	if (partner->recombination_approach_partner.is_bound()
		&& partner->recombination_approach_partner != self)
	{
		clear_recombination_approach();
		return;
	}
	clear_recombination_approach();
	recombination_approach_partner = partner;
	recombination_approach_is_mover = is_mover;
	partner->recombination_approach_partner = self;
	partner->recombination_approach_is_mover = !is_mover;
}


convoi_t::recombination_target_state_t convoi_t::get_recombination_target_state(halthandle_t halt, convoihandle_t &target) const
{
	target = convoihandle_t();
	if (!schedule || !halt.is_bound() || !front())
	{
		return recombination_target_none;
	}
	const schedule_entry_t &entry = schedule->get_current_entry();
	const bool is_receiver = entry.is_flag_set(schedule_entry_t::couple);
	const bool is_target_role = entry.is_flag_set(schedule_entry_t::uncouple);
	if (is_receiver == is_target_role)
	{
		// Neither flag, or both: no valid coupling target for this entry.
		return recombination_target_none;
	}
	const uint16 target_id = is_receiver ? entry.target_id_couple : entry.target_id_uncouple;
	if (target_id == 0)
	{
		// Targetless assembly draws on the stop's pool and has no standing target.
		return recombination_target_none;
	}
	const bool target_is_convoy = entry.is_flag_set(is_receiver ? schedule_entry_t::couple_target_is_line_or_cnv : schedule_entry_t::uncouple_target_is_line_or_cnv);

	vector_tpl<convoihandle_t> candidates;
	if (target_is_convoy)
	{
		convoihandle_t candidate;
		candidate.set_id(target_id);
		if (candidate.is_bound())
		{
			candidates.append(candidate);
		}
	}
	else
	{
		linehandle_t line;
		line.set_id(target_id);
		if (line.is_bound())
		{
			for (uint32 i = 0; i < line->count_convoys(); i++)
			{
				candidates.append(line->get_convoy(i));
			}
		}
	}

	recombination_target_state_t best_state = recombination_target_none;
	convoihandle_t best_target;
	for (const convoihandle_t candidate : candidates)
	{
		if (!candidate.is_bound() || candidate == self || candidate->get_vehicle_count() == 0)
		{
			continue;
		}
		const schedule_t *const candidate_schedule = candidate->get_schedule();
		if (!candidate_schedule || candidate_schedule->get_waytype() != schedule->get_waytype())
		{
			continue;
		}

		// A candidate whose current entry configures the reciprocal order must
		// name this convoy; one with no reciprocal flag is a one-sided receive.
		const schedule_entry_t &candidate_entry = candidate_schedule->get_current_entry();
		const bool candidate_has_opposing = is_receiver ? candidate_entry.is_flag_set(schedule_entry_t::uncouple) : candidate_entry.is_flag_set(schedule_entry_t::couple);
		if (candidate_has_opposing && !entry_names_this_convoy(candidate_entry, !is_receiver))
		{
			continue;
		}

		// A target can be claimed by one mover at a time. A claim made by
		// another convoy hides the target from this one until it is released.
		if (candidate->recombination_approach_partner.is_bound()
			&& candidate->recombination_approach_partner != self)
		{
			continue;
		}

		recombination_target_state_t candidate_state = recombination_target_none;
		if (haltestelle_t::get_halt(candidate->get_pos(), candidate->get_owner()) == halt)
		{
			if (candidate->is_loading()
				|| candidate->get_state() == AWAITING_RECOMBINATION
				|| candidate->get_state() == AWAITING_TRIGGER
				|| candidate->get_state() == SHUNTING
				|| candidate->get_state() == LAYOVER)
			{
				candidate_state = recombination_target_available;
			}
			else if (candidate->get_state() == DRIVING)
			{
				candidate_state = recombination_target_committed;
			}
		}
		else if (haltestelle_t::get_halt(candidate_schedule->get_current_entry().pos, candidate->get_owner()) == halt
			&& candidate->get_state() != ROUTING_1
			&& candidate->get_state() != ROUTING_2
			&& candidate->get_state() != ROUTE_JUST_FOUND
			&& candidate->has_passed_last_signal_before_halt(halt))
		{
			candidate_state = recombination_target_committed;
		}

		if (candidate_state == recombination_target_none)
		{
			continue;
		}
		if (best_state == recombination_target_none
			|| candidate_state > best_state
			|| (candidate_state == best_state
				&& (!best_target.is_bound()
					|| candidate->get_arrival_time() < best_target->get_arrival_time()
					|| (candidate->get_arrival_time() == best_target->get_arrival_time() && candidate.get_id() < best_target.get_id()))))
		{
			best_state = candidate_state;
			best_target = candidate;
		}
	}
	target = best_target;
	return best_state;
}


// The counterpart convoy waits for this pair when it stands at this stop with
// the counterpart entry as its current entry and travels in the direction the
// entry specifies. It is either waiting in AWAITING_RECOMBINATION or held in
// AWAITING_TRIGGER. A convoy in AWAITING_TRIGGER has not run hat_gehalten()
// yet, so last_stop_id does not identify this stop for it; its position does.
bool convoi_t::is_waiting_pair_counterpart(const convoihandle_t &candidate, const schedule_entry_t &counterpart_entry, const schedule_t *counterpart_schedule, bool counterpart_reversed, halthandle_t halt) const
{
	if (!candidate.is_bound() || !halt.is_bound() || candidate == self)
	{
		return false;
	}
	const int candidate_state = candidate->get_state();
	if (candidate_state != AWAITING_RECOMBINATION && candidate_state != AWAITING_TRIGGER)
	{
		return false;
	}
	const schedule_t *const candidate_schedule = candidate->get_schedule();
	if (!candidate_schedule || candidate_schedule->get_current_entry().unique_entry_id != counterpart_entry.unique_entry_id)
	{
		return false;
	}
	if (counterpart_schedule->is_mirrored() && candidate->get_reverse_schedule() != counterpart_reversed)
	{
		return false;
	}
	if (candidate_state == AWAITING_RECOMBINATION && candidate->last_stop_id != halt.get_id())
	{
		return false;
	}
	if (haltestelle_t::get_halt(candidate->get_pos(), candidate->get_owner()) == halt)
	{
		return true;
	}
	// A ship's front vehicle can stand beyond the stop's tile while the
	// scheduled entry is still at this stop (see haltestelle_t::request_loading).
	return candidate->get_vehicle_count() > 0
		&& candidate->get_vehicle(0)->get_waytype() == water_wt
		&& haltestelle_t::get_halt(candidate_schedule->get_current_entry().pos, candidate->get_owner()) == halt;
}


// A cheap hash of the state that the choose-signal coupling pre-check depends
// on: both consists in order and the stop's laid-over vehicles. It is not a
// game quantity; it only avoids repeating the solver while nothing relevant has
// changed.
static uint32 hash_consist_for_precheck(const convoi_t *cnv, uint32 signature)
{
	signature = (signature ^ (uint32)cnv->get_vehicle_count()) * 16777619u;
	for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		const vehicle_t *const v = cnv->get_vehicle(i);
		signature = (signature ^ (uint32)(uintptr_t)v->get_desc()) * 16777619u;
		signature = (signature ^ (uint32)(uintptr_t)v->get_owner()) * 16777619u;
	}
	return signature;
}


static uint32 make_recombination_precheck_signature(const convoi_t *receiver, const convoi_t *target, halthandle_t halt)
{
	uint32 signature = 2166136261u;
	signature = (signature ^ (uint32)receiver->self.get_id()) * 16777619u;
	signature = (signature ^ (uint32)target->self.get_id()) * 16777619u;
	signature = hash_consist_for_precheck(receiver, signature);
	signature = hash_consist_for_precheck(target, signature);
	if (halt.is_bound())
	{
		for (auto cnv : halt->get_laid_over())
		{
			if (cnv.is_bound())
			{
				signature = (signature ^ (uint32)cnv->self.get_id()) * 16777619u;
				signature = hash_consist_for_precheck(cnv.get_rep(), signature);
			}
		}
	}
	return signature;
}


bool convoi_t::can_approach_coupling_target(halthandle_t halt, const convoihandle_t &target)
{
	if (!target.is_bound() || target == self || !schedule)
	{
		return false;
	}

	const uint32 signature = make_recombination_precheck_signature(this, target.get_rep(), halt);
	if (recombination_precheck_signature == signature && recombination_precheck_partner == target)
	{
		return recombination_precheck_passed;
	}
	recombination_precheck_signature = signature;
	recombination_precheck_partner = target;
	recombination_precheck_passed = true;

	paired_exchange_t pair;
	const paired_exchange_state_t pair_state = resolve_paired_exchange(halt, pair);
	if (pair_state == paired_invalid)
	{
		const char *const reason = paired_failure_reason(pair.failure);
		report_coupling_hold(halt, target, reason ? reason : translator::translate("the coupling target no longer exists"));
		recombination_precheck_passed = false;
	}
	else if (pair_state == paired_ready || pair_state == paired_partner_absent)
	{
		convoi_t *const convoys[2] = {
			pair.own_is_receiver ? this : target.get_rep(),
			pair.own_is_receiver ? target.get_rep() : this
		};
		const consist_order_t *const orders[2] = {
			pair.own_is_receiver ? pair.own_order : pair.counterpart_order,
			pair.own_is_receiver ? pair.counterpart_order : pair.own_order
		};
		vector_tpl<vehicle_t*> finals[2];
		vector_tpl<bool> final_reversed[2];
		bool changed[2];
		pair_failure_t failure = pair_failure_none;
		if (!solve_paired_exchange(convoys, orders, halt, finals, final_reversed, changed, failure))
		{
			const char *const reason = paired_failure_reason(failure);
			report_coupling_hold(halt, target, reason ? reason : translator::translate("no arrangement of the two consists satisfies both consist orders"));
			recombination_precheck_passed = false;
		}
	}
	else if (schedule->get_current_entry().is_flag_set(schedule_entry_t::couple))
	{
		// One-sided receive: the target supplies vehicles to this convoy's order,
		// and the result must be complete and powered.
		const uint16 unique_id = schedule->get_current_entry().unique_entry_id;
		if (!schedule->entry_has_consist_order(unique_id))
		{
			report_coupling_hold(halt, target, translator::translate("this schedule entry has no consist order"));
			recombination_precheck_passed = false;
		}
		else
		{
			const consist_order_t &order = schedule->get_consist_order(unique_id);
			cargo_service_context_t cargo_service;
			cargo_service.schedule = schedule;
			cargo_service.entry = schedule->get_current_stop();
			cargo_service.reverse = reverse_schedule;
			cargo_service.owner = owner;
			cargo_service.halt = halt;
			vector_tpl<vehicle_t*> available;
			get_recombination_available_vehicles(halt, nullptr, target, available, &cargo_service);
			vector_tpl<vehicle_t*> shadow;
			get_forward_consist(shadow);
			vector_tpl<vehicle_t*> final_consist;
			vector_tpl<bool> final_reversed;
			if (match_consist_order(order, available, shadow, final_consist, final_reversed, &cargo_service) == fail)
			{
				report_coupling_hold(halt, target, translator::translate("the consist order cannot be completed into a powered consist from the two consists"));
				recombination_precheck_passed = false;
			}
		}
	}

	return recombination_precheck_passed;
}


convoi_t::paired_exchange_state_t convoi_t::resolve_paired_exchange(halthandle_t halt, paired_exchange_t &pair) const
{
	pair = paired_exchange_t();
	if (!halt.is_bound() || !schedule)
	{
		return paired_not_configured;
	}
	const schedule_entry_t &entry = schedule->get_current_entry();
	const bool is_receiver = entry.is_flag_set(schedule_entry_t::couple);
	const bool is_target = entry.is_flag_set(schedule_entry_t::uncouple);

	if (!is_receiver && !is_target)
	{
		return paired_not_configured;
	}
	if (is_receiver && is_target)
	{
		pair.own_is_receiver = true;
		pair.failure = pair_failure_both_flags;
		return paired_invalid;
	}
	if (is_target && entry.target_id_uncouple == 0)
	{
		// A plain uncouple releases loose stock without waiting for anybody.
		return paired_not_configured;
	}

	pair.own_is_receiver = is_receiver;

	const uint16 target_id = is_receiver ? entry.target_id_couple : entry.target_id_uncouple;
	const bool target_is_convoy = entry.is_flag_set(is_receiver ? schedule_entry_t::couple_target_is_line_or_cnv : schedule_entry_t::uncouple_target_is_line_or_cnv);
	if (target_id == 0)
	{
		if (!is_receiver)
		{
			return paired_not_configured;
		}
		pair.failure = pair_failure_target_missing;
		return paired_invalid;
	}

	linehandle_t target_line;
	convoihandle_t target_convoy;
	if (target_is_convoy)
	{
		target_convoy.set_id(target_id);
	}
	else
	{
		target_line.set_id(target_id);
	}

	schedule_t *const other_schedule = target_line.is_bound() ? target_line->get_schedule() : (target_convoy.is_bound() ? target_convoy->get_schedule() : nullptr);
	if (!other_schedule)
	{
		// A receiver's named target that no longer resolves is the existing
		// broken-target case. A target's departed counterpart is an ordinary
		// division fallback, which keeps the existing behaviour.
		if (is_receiver)
		{
			pair.failure = pair_failure_target_missing;
			return paired_invalid;
		}
		return paired_not_configured;
	}
	if ((target_convoy.is_bound() && target_convoy == self)
		|| (target_line.is_bound() && get_line().is_bound() && target_line == get_line()))
	{
		pair.failure = pair_failure_self_target;
		return paired_invalid;
	}
	if (other_schedule->get_waytype() != schedule->get_waytype())
	{
		// Vehicles of one waytype cannot join a consist of another: a pair
		// across waytypes is an authoring error, not a one-sided coupling.
		pair.failure = pair_failure_waytype;
		return paired_invalid;
	}

	player_t *const other_owner = target_line.is_bound() ? target_line->get_owner() : target_convoy->get_owner();
	const schedule_entry_t *counterpart_entry = nullptr;
	uint32 matches = 0;
	uint32 non_reciprocal_at_halt = 0;
	uint32 reciprocal_elsewhere = 0;
	uint32 both_flags_at_halt = 0;
	for (uint32 i = 0; i < other_schedule->get_count(); i++)
	{
		const schedule_entry_t &candidate = other_schedule->entries[i];
		const bool has_opposing_flag = is_receiver ? candidate.is_flag_set(schedule_entry_t::uncouple) : candidate.is_flag_set(schedule_entry_t::couple);
		if (!has_opposing_flag)
		{
			continue;
		}
		const bool has_own_flag = is_receiver ? candidate.is_flag_set(schedule_entry_t::couple) : candidate.is_flag_set(schedule_entry_t::uncouple);
		const bool at_halt = haltestelle_t::get_halt(candidate.pos, other_owner) == halt;
		const bool names_us = entry_names_this_convoy(candidate, !is_receiver);
		if (has_own_flag)
		{
			if (at_halt && names_us)
			{
				both_flags_at_halt++;
			}
			continue;
		}
		if (!names_us)
		{
			if (at_halt)
			{
				non_reciprocal_at_halt++;
			}
			continue;
		}
		if (!at_halt)
		{
			reciprocal_elsewhere++;
			continue;
		}
		matches++;
		counterpart_entry = &candidate;
	}

	if (both_flags_at_halt > 0)
	{
		pair.failure = pair_failure_both_flags;
		return paired_invalid;
	}
	if (matches > 1)
	{
		// Two entries at this stop address this convoy: the pair is ambiguous.
		pair.failure = pair_failure_ambiguous_counterpart;
		return paired_invalid;
	}
	if (matches == 0)
	{
		if (non_reciprocal_at_halt > 0 || reciprocal_elsewhere > 0)
		{
			if (!is_receiver)
			{
				// This entry is a division target. A coupling entry on the
				// target schedule that does not name this convoy in return, or
				// names it at another stop, does not make this division a pair;
				// leave the entry to the ordinary division path.
				return paired_not_configured;
			}
			pair.failure = non_reciprocal_at_halt > 0
				? pair_failure_counterpart_not_reciprocal
				: pair_failure_counterpart_elsewhere;
			return paired_invalid;
		}
		return paired_not_configured;
	}

	// Locate a waiting counterpart before validating the pair, so that a
	// validation failure can release it from AWAITING_RECOMBINATION instead of
	// leaving it waiting for an exchange that cannot happen.
	const bool counterpart_reversed = entry.is_flag_set(is_receiver ? schedule_entry_t::couple_target_sch_is_reversed : schedule_entry_t::uncouple_target_sch_is_reversed);
	convoihandle_t partner;
	if (target_convoy.is_bound())
	{
		if (is_waiting_pair_counterpart(target_convoy, *counterpart_entry, other_schedule, counterpart_reversed, halt))
		{
			partner = target_convoy;
		}
	}
	else
	{
		for (uint32 i = 0; i < target_line->count_convoys(); i++)
		{
			const convoihandle_t candidate = target_line->get_convoy(i);
			if (!is_waiting_pair_counterpart(candidate, *counterpart_entry, other_schedule, counterpart_reversed, halt))
			{
				continue;
			}
			if (!partner.is_bound()
				|| candidate->get_arrival_time() < partner->get_arrival_time()
				|| (candidate->get_arrival_time() == partner->get_arrival_time() && candidate.get_id() < partner.get_id()))
			{
				partner = candidate;
			}
		}
	}
	if (partner.is_bound())
	{
		pair.counterpart = partner;
	}

	// The counterpart's own unique-entry reference must name this entry when set.
	const uint16 counterpart_reference = is_receiver ? counterpart_entry->target_unique_entry_uncouple : counterpart_entry->target_unique_entry_couple;
	if (counterpart_reference != 0 && counterpart_reference != 65535 && counterpart_reference != entry.unique_entry_id)
	{
		pair.failure = pair_failure_counterpart_reference;
		return paired_invalid;
	}
	if (entry.is_flag_set(schedule_entry_t::lay_over) || counterpart_entry->is_flag_set(schedule_entry_t::lay_over))
	{
		// The once-only suppression would also suppress the counterpart's
		// layover handling, so a pair entry may not lay over.
		pair.failure = pair_failure_lay_over;
		return paired_invalid;
	}
	if (!schedule->entry_has_consist_order(entry.unique_entry_id) || !other_schedule->entry_has_consist_order(counterpart_entry->unique_entry_id))
	{
		pair.failure = pair_failure_missing_order;
		return paired_invalid;
	}

	pair.own_order = &schedule->get_consist_order(entry.unique_entry_id);
	pair.counterpart_order = &other_schedule->get_consist_order(counterpart_entry->unique_entry_id);

	if (!partner.is_bound())
	{
		return paired_partner_absent;
	}
	return paired_ready;
}


const char *convoi_t::paired_failure_reason(pair_failure_t failure) const
{
	switch (failure)
	{
		case pair_failure_both_flags:
			return translator::translate("the schedule entry sets both coupling and division");
		case pair_failure_missing_order:
			return translator::translate("one of the two schedule entries has no consist order");
		case pair_failure_invalid_counterpart:
			return translator::translate("the counterpart schedule entry does not form a valid pair with this entry");
		case pair_failure_counterpart_not_reciprocal:
			return translator::translate("the other convoy's schedule entry at this stop does not name this convoy in return, so the two entries cannot form a pair");
		case pair_failure_counterpart_elsewhere:
			return translator::translate("the other convoy's schedule names this convoy at a different stop, not at this stop");
		case pair_failure_ambiguous_counterpart:
			return translator::translate("two schedule entries of the other convoy at this stop name this convoy for a paired exchange");
		case pair_failure_counterpart_reference:
			return translator::translate("the other convoy's schedule entry names a different entry of this schedule");
		case pair_failure_waytype:
			return translator::translate("the two schedules serve different waytypes");
		case pair_failure_self_target:
			return translator::translate("the entry targets its own line or convoy");
		case pair_failure_lay_over:
			return translator::translate("one of the entries also sets a layover");
		case pair_failure_unsatisfiable:
			return translator::translate("no arrangement of the two consists and the stop's loose vehicles satisfies both consist orders");
		case pair_failure_access:
			return translator::translate("the owner of the leading powered vehicle has not granted access to every other vehicle owner in the resulting consist");
		case pair_failure_budget:
			return translator::translate("the search for an arrangement reached its computation limit");
		default:
			return nullptr;
	}
}


void convoi_t::report_paired_exchange_failure(halthandle_t halt, convoihandle_t counterpart, pair_failure_t failure) const
{
	if (failure == pair_failure_none)
	{
		return;
	}
	const char *const reason = paired_failure_reason(failure);
	if (!reason)
	{
		// The broken-target reason uses report_broken_couple_target, which names
		// the convoy and the stop.
		return;
	}
	cbuffer_t buf;
	const char *const halt_name = halt.is_bound() ? halt->get_name() : get_pos().get_str();
	const char *const counterpart_name = counterpart.is_bound() ? counterpart->get_name() : translator::translate("the other convoy");
	buf.printf(translator::translate("Convoy %s: the paired exchange with %s at %s is not carried out because %s."), get_name(), counterpart_name, halt_name, reason);

	welt->get_message()->add_message(buf, get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | get_owner()->get_player_nr(), IMG_EMPTY);
	if (counterpart.is_bound() && counterpart->get_owner() != get_owner())
	{
		welt->get_message()->add_message(buf, get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | counterpart->get_owner()->get_player_nr(), IMG_EMPTY);
	}
}


void convoi_t::report_coupling_hold(halthandle_t halt, convoihandle_t target, const char *reason) const
{
	if (!reason || !get_owner())
	{
		return;
	}
	cbuffer_t buf;
	const char *const halt_name = halt.is_bound() ? halt->get_name() : get_pos().get_str();
	const char *const target_name = target.is_bound() ? target->get_name() : translator::translate("the other convoy");
	buf.printf(translator::translate("Convoy %s: the convoy is waiting at the choose signal because the coupling with %s at %s cannot be completed: %s."), get_name(), target_name, halt_name, reason);

	welt->get_message()->add_message(buf, get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | get_owner()->get_player_nr(), IMG_EMPTY);
	if (target.is_bound() && target->get_owner() && target->get_owner() != get_owner())
	{
		welt->get_message()->add_message(buf, get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | target->get_owner()->get_player_nr(), IMG_EMPTY);
	}
}


bool convoi_t::execute_paired_exchange(halthandle_t halt, const paired_exchange_t &pair, bool loading_pass)
{
	convoi_t *const convoys[2] = {
		pair.own_is_receiver ? this : pair.counterpart.get_rep(),
		pair.own_is_receiver ? pair.counterpart.get_rep() : this
	};
	const consist_order_t *const orders[2] = {
		pair.own_is_receiver ? pair.own_order : pair.counterpart_order,
		pair.own_is_receiver ? pair.counterpart_order : pair.own_order
	};

	vector_tpl<vehicle_t*> finals[2];
	vector_tpl<bool> final_reversed[2];
	bool changed[2];
	pair_failure_t failure = pair_failure_none;
	if (!solve_paired_exchange(convoys, orders, halt, finals, final_reversed, changed, failure))
	{
		report_paired_exchange_failure(halt, pair.counterpart, failure);
		// All-or-nothing: neither consist changes. Release the waiting counterpart
		// so both convoys continue on their own schedules after this stop. A
		// counterpart held in AWAITING_TRIGGER keeps that wait, but records the
		// stop so that releasing it does not attempt the refused pair again.
		if (pair.counterpart.is_bound())
		{
			if (pair.counterpart->get_state() == AWAITING_RECOMBINATION)
			{
				pair.counterpart->set_state(LOADING);
				pair.counterpart->wait_lock = 0;
			}
			else if (pair.counterpart->get_state() == AWAITING_TRIGGER && halt.is_bound())
			{
				pair.counterpart->last_stop_id = halt.get_id();
			}
		}
		if (state == AWAITING_RECOMBINATION)
		{
			set_state(LOADING);
		}
		return false;
	}

	commit_paired_exchange(convoys, orders, finals, final_reversed, changed, halt, loading_pass);
	return true;
}


bool convoi_t::solve_paired_exchange(convoi_t *const convoys[2], const consist_order_t *const orders[2], halthandle_t halt, vector_tpl<vehicle_t*> finals[2], vector_tpl<bool> final_reversed[2], bool changed[2], pair_failure_t &failure) const
{
	failure = pair_failure_none;
	if (!convoys[0] || !convoys[1] || convoys[0] == convoys[1] || !orders[0] || !orders[1])
	{
		failure = pair_failure_invalid_counterpart;
		return false;
	}

	waytype_t waytype[2] = { convoys[0]->get_schedule()->get_waytype(), convoys[1]->get_schedule()->get_waytype() };
	vector_tpl<vehicle_t*> shadow[2];
	bool reversed[2] = { convoys[0]->is_reversed(), convoys[1]->is_reversed() };
	for (uint8 side = 0; side < 2; side++)
	{
		convoys[side]->get_forward_consist(shadow[side]);
	}

	// Only the receiver may draw on the stop's laid-over vehicles, and only
	// those whose recorded recipient permits this receiver to take them.
	const uint16 receiver_convoy_id = convoys[0]->self.get_id();
	const uint16 receiver_line_id = convoys[0]->get_line().is_bound() ? convoys[0]->get_line().get_id() : 0;
	vector_tpl<vehicle_t*> pool_vehicles;
	if (halt.is_bound())
	{
		for (auto cnv : halt->get_laid_over())
		{
			if (!cnv.is_bound() || cnv->get_state() != LAYOVER)
			{
				continue;
			}
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				vehicle_t *const v = cnv->get_vehicle(i);
				if (!v || v->get_is_mothballed() || v->get_desc()->get_waytype() != waytype[0])
				{
					continue;
				}
				if (!v->loose_recipient_permits(receiver_convoy_id, receiver_line_id))
				{
					continue;
				}
				if (convoys[0]->vehicle_cargo_is_served(v, halt))
				{
					pool_vehicles.append(v);
				}
			}
		}
	}

	cargo_service_context_t cargo_service[2];
	for (uint8 side = 0; side < 2; side++)
	{
		cargo_service[side].schedule = convoys[side]->get_schedule();
		cargo_service[side].entry = convoys[side]->get_schedule()->get_current_stop();
		cargo_service[side].reverse = convoys[side]->get_reverse_schedule();
		cargo_service[side].owner = convoys[side]->get_owner();
		cargo_service[side].halt = halt;
	}

	paired_exchange_solver_t solver;
	solver.init(*orders[0], shadow[0], waytype[0], cargo_service[0], *orders[1], shadow[1], waytype[1], cargo_service[1], pool_vehicles);
	const paired_solver_result_t solver_result = solver.solve();

	if (solver_result != paired_solver_solved)
	{
		failure = solver_result == paired_solver_budget_exceeded
			? pair_failure_budget
			: (solver.access_pruned ? pair_failure_access : pair_failure_unsatisfiable);
		return false;
	}

	for (uint8 side = 0; side < 2; side++)
	{
		for (uint32 i = 0; i < solver.final[side].get_count(); i++)
		{
			finals[side].append(solver.final[side].get_element(i));
			final_reversed[side].append(solver.final_reversed[side].get_element(i));
		}
		changed[side] = solver.final[side].get_count() != shadow[side].get_count();
		for (uint32 i = 0; !changed[side] && i < solver.final[side].get_count(); i++)
		{
			changed[side] = solver.final[side].get_element(i) != shadow[side].get_element(i)
				|| solver.final_reversed[side].get_element(i) != shadow[side].get_element(i)->is_reversed();
		}
		if (changed[side] && reversed[side])
		{
			vector_tpl<vehicle_t*> forward_consist;
			vector_tpl<bool> forward_reversed;
			for (uint32 i = 0; i < finals[side].get_count(); i++)
			{
				forward_consist.append(finals[side].get_element(i));
				forward_reversed.append(final_reversed[side].get_element(i));
			}
			execute_reverse_order(finals[side], finals[side].get_count(), true, true);
			reorder_reversed_flags(forward_consist, forward_reversed, finals[side], final_reversed[side]);
		}
	}
	return true;
}


void convoi_t::commit_paired_exchange(convoi_t *const convoys[2], const consist_order_t *const orders[2], const vector_tpl<vehicle_t*> finals[2], const vector_tpl<bool> final_reversed[2], const bool changed[2], halthandle_t halt, bool loading_pass)
{
	// A convoy that is held for its departure trigger keeps that wait: the
	// exchange changes its vehicles but is not the trigger. Record the state
	// before any commit step changes it.
	bool trigger_held[2];
	for (uint8 side = 0; side < 2; side++)
	{
		trigger_held[side] = convoys[side]->get_state() == AWAITING_TRIGGER;
	}

	// Count the couplings before any vehicle is detached, while every vehicle
	// still belongs to its source consist. The two sides exchange vehicles as
	// one shunt, so both changed consists wait for the whole count. An unchanged
	// side is excluded: its final consist may be in the forward order rather
	// than the convoy's physical order, and it is not part of the operation.
	const vector_tpl<vehicle_t*> *changed_finals[2];
	uint8 changed_final_count = 0;
	for (uint8 side = 0; side < 2; side++)
	{
		if (changed[side])
		{
			changed_finals[changed_final_count++] = &finals[side];
		}
	}
	const uint32 coupling_operations = count_shunt_coupling_operations(changed_finals, changed_final_count);

	// The recipient of each side's leftover vehicles follows that side's own
	// end-state order: "same" means the releasing convoy's line if it has one,
	// else the releasing convoy itself; "any" leaves no named recipient.
	uint16 recipient_id[2];
	bool recipient_is_convoy[2];
	bool recipient_is_any[2];
	bool recipient_is_same[2];
	for (uint8 side = 0; side < 2; side++)
	{
		const consist_order_t *const order = orders[side];
		recipient_is_any[side] = order->is_available_to_any();
		recipient_is_same[side] = order->is_available_to_same();
		recipient_id[side] = convoys[side]->get_line().is_bound() ? convoys[side]->get_line().get_id() : convoys[side]->self.get_id();
		recipient_is_convoy[side] = !convoys[side]->get_line().is_bound();
		if (!recipient_is_any[side] && !recipient_is_same[side] && order->get_available_to_id() != 0)
		{
			recipient_id[side] = order->get_available_to_id();
			recipient_is_convoy[side] = order->get_available_to_is_convoy();
		}
	}

	// Only vehicles that leave both scheduled consists become loose stock. They
	// keep their load, like a vehicle transferred directly between the two
	// consists; only an explicit discharge_payload entry forces it off.
	vector_tpl<vehicle_t*> leftovers[2];
	for (uint8 side = 0; side < 2; side++)
	{
		convoi_t *const cnv = convoys[side];
		const bool discharge_payload = cnv->get_schedule()
			&& cnv->get_schedule()->get_current_entry().is_flag_set(schedule_entry_t::discharge_payload);
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *const v = cnv->get_vehicle(i);
			if (finals[0].is_contained(v) || finals[1].is_contained(v))
			{
				continue;
			}
			if (discharge_payload)
			{
				cnv->unload_individual_vehicle_at(i, halt, true);
			}
			leftovers[side].append(v);
		}
	}

	// Remove the final vehicles from laid-over pool donors. A donor that loses
	// its last vehicle is deregistered and destroyed at once rather than being
	// left at the stop until the monthly cleanup.
	for (uint8 side = 0; side < 2; side++)
	{
		for (uint32 i = 0; i < finals[side].get_count(); i++)
		{
			vehicle_t *const v = finals[side].get_element(i);
			convoi_t *const donor = v->get_convoi();
			if (!donor || donor == convoys[0] || donor == convoys[1])
			{
				continue;
			}
			if (donor->get_state() == LAYOVER)
			{
				v->record_loose_collection(welt->get_ticks(), donor->get_arrival_time());
			}
			donor->remove_vehicle(v);
			if (donor->get_vehicle_count() == 0)
			{
				if (halt.is_bound())
				{
					halt->remove_laid_over(donor->self);
				}
				donor->self_destruct();
			}
		}
	}

	// A convoy that reached the other's platform under a committed coupling
	// approach stands on the same track, facing the other convoy's rear. In
	// that case the two consists have a physical order along the track and the
	// final consists can be laid out on the tiles the pre-exchange vehicles
	// occupied. Without that order (consists at different platforms, or a
	// laid-over donor supplying a final vehicle) the old behaviour, which
	// places each changed consist at its own former rear vehicle position, is
	// used.
	convoi_t *const layout_receiver = convoys[0];
	convoi_t *const layout_target = convoys[1];
	const bool receiver_is_mover =
		layout_receiver->is_recombination_approach_mover()
		&& layout_receiver->get_recombination_approach_partner() == layout_target->self;
	const bool target_is_mover =
		layout_target->is_recombination_approach_mover()
		&& layout_target->get_recombination_approach_partner() == layout_receiver->self;
	convoi_t *layout_ahead = receiver_is_mover ? layout_target : (target_is_mover ? layout_receiver : nullptr);
	convoi_t *layout_behind = receiver_is_mover ? layout_receiver : (target_is_mover ? layout_target : nullptr);
	bool can_lay_out =
		layout_ahead != nullptr
		&& layout_ahead->get_vehicle_count() > 0
		&& layout_behind->get_vehicle_count() > 0
		&& layout_behind->get_route()
		&& !layout_behind->get_route()->empty()
		&& layout_behind->get_route()->back() == layout_ahead->get_recombination_contact_pos();

	vector_tpl<recombination_layout_slot_t> layout_slots;
	vector_tpl<vehicle_t*> slot_owners;
	if (can_lay_out)
	{
		// The convoy in front comes first, then the one behind it.
		convoi_t *const order[2] = { layout_ahead, layout_behind };
		for (uint8 side = 0; side < 2; side++)
		{
			for (uint8 i = 0; i < order[side]->get_vehicle_count(); i++)
			{
				vehicle_t *const v = order[side]->get_vehicle(i);
				recombination_layout_slot_t slot;
				slot.pos = v->get_pos();
				slot.steps = v->get_steps();
				slot.direction = v->get_direction();
				layout_slots.append(slot);
				slot_owners.append(v);
			}
		}
		for (uint8 side = 0; side < 2 && can_lay_out; side++)
		{
			for (uint32 i = 0; i < finals[side].get_count(); i++)
			{
				if (!slot_owners.is_contained(finals[side].get_element(i)))
				{
					// A laid-over donor supplied this vehicle, so it has no place
					// in the physical order of the two exchanged consists.
					can_lay_out = false;
					break;
				}
			}
		}
		if (finals[0].get_count() + finals[1].get_count() > layout_slots.get_count())
		{
			can_lay_out = false;
		}
	}
	const uint8 layout_ahead_side = layout_ahead == layout_target ? 1 : 0;
	const uint8 layout_behind_side = 1 - layout_ahead_side;
	const uint8 layout_ahead_original = can_lay_out ? layout_ahead->get_vehicle_count() : 0;
	const uint8 layout_behind_original = can_lay_out ? layout_behind->get_vehicle_count() : 0;

	// Remember the physical rear position and default name of each changed
	// side, then detach every vehicle from it before repopulating it. The
	// detach happens for both changed sides first, so a vehicle moving from one
	// side to the other is never in two consists. An unchanged side is left
	// untouched: its final consist is exactly its own pre-exchange consist in
	// the same order, so no vehicle enters or leaves it.
	grund_t *rear_gr[2];
	vehicle_t *previous_lead[2];
	for (uint8 side = 0; side < 2; side++)
	{
		rear_gr[side] = nullptr;
		previous_lead[side] = nullptr;
		if (!changed[side])
		{
			continue;
		}
		if (!can_lay_out)
		{
			rear_gr[side] = welt->lookup(convoys[side]->back()->get_pos());
		}
		previous_lead[side] = convoys[side]->front();
		while (convoys[side]->get_vehicle_count() > 0)
		{
			// Clear the end flags before detaching: a vehicle that becomes loose
			// stock is laid out before it is attached to its new convoy, and a
			// leading flag would make enter_tile() use the detached vehicle's null
			// convoy.
			vehicle_t *const v = convoys[side]->front();
			v->set_leading(false);
			v->set_last(false);
			convoys[side]->remove_vehicle_at(0);
		}
	}

	uint32 turn_ticks[2] = { 0, 0 };
	for (uint8 side = 0; side < 2; side++)
	{
		if (!changed[side])
		{
			continue;
		}
		convoi_t *const cnv = convoys[side];
		for (uint32 i = 0; i < finals[side].get_count(); i++)
		{
			vehicle_t *const v = finals[side].get_element(i);
			const bool chosen_reversed = final_reversed[side].get_element(i);
			if (v->is_reversed() != chosen_reversed)
			{
				turn_ticks[side] += vehicle_turn_delay_ticks(v);
				v->set_reversed(chosen_reversed);
				v->refresh_image();
			}
			cnv->add_vehicle(v);
			if (rear_gr[side])
			{
				v->reposition_vehicle(rear_gr[side]);
			}
			v->clear_loose_recipient();
		}
		if (cnv->get_vehicle_count() > 0)
		{
			cnv->front()->set_leading(true);
			cnv->back()->set_last(true);
		}
		cnv->update_default_name(previous_lead[side]);
		cnv->recalc_metrics();
		// The changed consist may have moved forward or backward on the track,
		// so its former reservations are not necessarily its occupied tiles.
		// Release them now; the new reservations are taken after the final
		// positions are known.
		cnv->unreserve_route();

		// A vehicle from the other side may not have received its own arrival
		// unload pass. Discharge any packet whose destination or next transfer
		// is this stop.
		if (halt.is_bound())
		{
			cnv->unload_cargo_for_stop(halt);
		}
	}

	if (can_lay_out)
	{
		// The two scheduled consists are laid out end to end, front convoy
		// first. If the rear convoy is unchanged it cannot move, so the front
		// convoy's loose stock takes the slots that convoy leaves free; if the
		// rear convoy is changed, all loose stock is placed behind both
		// consists, where it does not block either departure.
		uint32 slot_index = 0;
		if (changed[layout_ahead_side])
		{
			for (uint32 i = 0; i < finals[layout_ahead_side].get_count(); i++)
			{
				const recombination_layout_slot_t &slot = layout_slots.get_element(slot_index++);
				finals[layout_ahead_side].get_element(i)->set_layout_position(slot.pos, slot.steps, slot.direction);
			}
		}
		else
		{
			slot_index = layout_ahead_original;
		}
		if (changed[layout_behind_side])
		{
			for (uint32 i = 0; i < finals[layout_behind_side].get_count(); i++)
			{
				const recombination_layout_slot_t &slot = layout_slots.get_element(slot_index++);
				finals[layout_behind_side].get_element(i)->set_layout_position(slot.pos, slot.steps, slot.direction);
			}
		}
		else
		{
			// The rear convoy keeps its slots. Only the front convoy can have
			// loose stock here, and it fills the slots that convoy has freed.
			for (uint32 i = 0; i < leftovers[layout_ahead_side].get_count(); i++)
			{
				if (slot_index >= layout_ahead_original)
				{
					break;
				}
				const recombination_layout_slot_t &slot = layout_slots.get_element(slot_index++);
				leftovers[layout_ahead_side].get_element(i)->set_layout_position(slot.pos, slot.steps, slot.direction);
			}
			slot_index = layout_ahead_original + layout_behind_original;
		}
		for (uint8 s = 0; s < 2; s++)
		{
			const uint8 side = s == 0 ? layout_ahead_side : layout_behind_side;
			if (!changed[layout_behind_side] && side == layout_ahead_side)
			{
				// Already placed in the freed front slots above.
				continue;
			}
			for (uint32 i = 0; i < leftovers[side].get_count(); i++)
			{
				if (slot_index >= layout_slots.get_count())
				{
					break;
				}
				const recombination_layout_slot_t &slot = layout_slots.get_element(slot_index++);
				leftovers[side].get_element(i)->set_layout_position(slot.pos, slot.steps, slot.direction);
			}
		}
	}

	for (uint8 side = 0; side < 2; side++)
	{
		if (changed[side])
		{
			convoys[side]->reserve_own_tiles();
		}
	}

	// Lay out each side's leftovers as loose stock at the stop.
	for (uint8 side = 0; side < 2; side++)
	{
		if (leftovers[side].empty())
		{
			continue;
		}
		convoi_t *const loose = new convoi_t(convoys[side]->get_owner());
		loose->arrival_time = welt->get_ticks();
		for (uint32 i = 0; i < leftovers[side].get_count(); i++)
		{
			vehicle_t *const v = leftovers[side].get_element(i);
			loose->add_vehicle(v);
			v->set_loose_recipient(recipient_id[side], recipient_is_convoy[side], recipient_is_same[side]);
			v->mark_loose_at(welt->get_ticks());
			if (recipient_is_any[side])
			{
				v->set_loose_recipient_any();
			}
		}
		loose->front()->set_leading(true);
		loose->back()->set_last(true);
		depot_t *const home_depot = depot_t::find_nearest_depot(leftovers[side].front()->get_pos(), leftovers[side].front());
		loose->set_home_depot(home_depot ? home_depot->get_pos() : koord3d::invalid);
		loose->set_name(leftovers[side].front()->get_desc()->get_name());
		loose->set_blank_route();
		loose->reserve_own_tiles();
		if (halt.is_bound())
		{
			loose->enter_layover(halt);
		}
		loose->create_schedule();
		unload_newly_loose_cargo(loose, halt);
	}

	// A changed convoy waits out the shunting delay before loading its new
	// consist. A convoy that executed the exchange inside hat_gehalten() stays
	// in SHUNTING because that function loads immediately after the commit.
	// Every other changed convoy waits in LOADING, so that request_loading()
	// calls hat_gehalten() when the delay expires. Recording the stop in both
	// convoys prevents the exchange from executing again on this visit; for a
	// convoy held in AWAITING_TRIGGER it also tells the trigger path that the
	// exchange has already run here.
	const sint32 shunting_ticks = (sint32)shunt_delay_ticks(coupling_operations);
	for (uint8 side = 0; side < 2; side++)
	{
		convoi_t *const cnv = convoys[side];
		cnv->last_stop_id = halt.get_id();
		if (trigger_held[side])
		{
			// The exchange must not clear a departure-trigger wait. The
			// maximum trigger wait still runs from the arrival.
			cnv->set_state(AWAITING_TRIGGER);
			cnv->wait_lock = 0;
		}
		else if (!changed[side])
		{
			cnv->set_state(LOADING);
			cnv->wait_lock = 0;
		}
		else if (cnv == this && loading_pass)
		{
			cnv->set_state(SHUNTING);
			cnv->wait_lock = shunting_ticks + (sint32)turn_ticks[side];
		}
		else
		{
			cnv->set_state(LOADING);
			cnv->wait_lock = shunting_ticks + (sint32)turn_ticks[side];
		}
	}
}


void convoi_t::process_recombination_at_stop(halthandle_t halt, bool first_run)
{
	if (first_run)
	{
		// A new stop reports the outcome of its consist order again.
		recombination_failure_reported_entry = 0;
	}
	const schedule_entry_t &current_entry = schedule->get_current_entry();
	const uint16 unique_id = current_entry.unique_entry_id;
	const bool has_order = schedule->entry_has_consist_order(unique_id);
	const bool couple = current_entry.is_flag_set(schedule_entry_t::couple);
	const bool uncouple = current_entry.is_flag_set(schedule_entry_t::uncouple);

	paired_exchange_t pair;
	const paired_exchange_state_t pair_state = resolve_paired_exchange(halt, pair);
	switch (pair_state)
	{
		case paired_invalid:
			if (pair.failure == pair_failure_target_missing)
			{
				report_broken_couple_target(halt);
			}
			else
			{
				report_paired_exchange_failure(halt, pair.counterpart, pair.failure);
			}
			if (pair.counterpart.is_bound())
			{
				if (pair.counterpart->get_state() == AWAITING_RECOMBINATION)
				{
					pair.counterpart->set_state(LOADING);
					pair.counterpart->wait_lock = 0;
				}
				else if (pair.counterpart->get_state() == AWAITING_TRIGGER && halt.is_bound())
				{
					// Keep the trigger wait, but record the stop so that
					// releasing the trigger does not retry the refused pair.
					pair.counterpart->last_stop_id = halt.get_id();
				}
			}
			if (state == AWAITING_RECOMBINATION)
			{
				set_state(LOADING);
			}
			// The pair was refused: the coupling is decisively abandoned.
			clear_recombination_approach();
			return;

		case paired_ready:
			execute_paired_exchange(halt, pair, first_run);
			// The exchange committed or was refused; either way the coupling is
			// resolved and the claim ends.
			clear_recombination_approach();
			return;

		case paired_partner_absent:
			// The counterpart exists but has not arrived. There is deliberately no
			// timeout: a finite timeout would turn a jam into a divided consist.
			set_state(AWAITING_RECOMBINATION);
			return;

		case paired_not_configured:
		default:
			break;
	}

	// Ordinary recombination, with no pair involved.
	if (!has_order)
	{
		if (couple && first_run)
		{
			// A coupling entry without an order cannot do anything; report it
			// rather than bypassing it silently.
			report_paired_exchange_failure(halt, convoihandle_t(), pair_failure_missing_order);
		}
		if (state == AWAITING_RECOMBINATION)
		{
			set_state(LOADING);
		}
		// An order-less coupling entry cannot be carried out; release any claim.
		if (is_recombination_approach_mover())
		{
			clear_recombination_approach();
		}
		return;
	}

	if (couple)
	{
		// One-sided coupling receive: draw on the named target only. A target
		// that does not arrive is waited for without a timeout.
		convoihandle_t joining_convoy;
		const schedule_t::couple_target_state_t couple_state = schedule->get_couple_target(unique_id, halt, joining_convoy);
		if (couple_state == schedule_t::couple_target_absent)
		{
			set_state(AWAITING_RECOMBINATION);
			return;
		}
		if (couple_state == schedule_t::couple_target_present)
		{
			process_current_entry_consist_order(halt, joining_convoy);
			if (is_recombination_approach_mover())
			{
				clear_recombination_approach();
			}
		}
		else if (couple_state == schedule_t::couple_target_missing)
		{
			report_broken_couple_target(halt);
			if (is_recombination_approach_mover())
			{
				clear_recombination_approach();
			}
		}
		if (state == AWAITING_RECOMBINATION)
		{
			set_state(LOADING);
		}
		return;
	}

	if (!first_run)
	{
		// A division or a targetless assembly runs on the arrival pass only.
		if (state == AWAITING_RECOMBINATION)
		{
			set_state(LOADING);
		}
		return;
	}

	// A division uses the source entry's order for the retained portion and the
	// target entry's order for the split-off portion. A plain or unresolved
	// uncouple keeps the ordinary loose-stock commit behaviour.
	uncouple_target_t uncouple_target;
	const bool divide = uncouple && resolve_uncouple_target(current_entry, halt, uncouple_target);
	// The TPO level is a property of the train before the division; a TPO that
	// remains in either portion keeps all the train's mail on the passenger
	// system.
	const bool mail_uses_passenger_system = get_catering_level(goods_manager_t::INDEX_MAIL) > 0;
	// The passenger move follows the order the vehicles stood in before the
	// division, not the order of the two final groups.
	vector_tpl<vehicle_t*> original_consist;
	if (divide)
	{
		// The source order may use the committed formation only while the
		// division is being processed. The loader plans the next division.
		ensure_current_division_plan(halt);
		get_forward_consist(original_consist);
		const player_t *const target_owner = uncouple_target.line.is_bound()
			? uncouple_target.line->get_owner()
			: uncouple_target.convoy->get_owner();
		discharge_divergent_wagons(halt, uncouple_target.schedule, uncouple_target.entry_index,
			current_entry.is_flag_set(schedule_entry_t::uncouple_target_sch_is_reversed), target_owner,
			mail_uses_passenger_system);
	}
	convoihandle_t split_candidate;
	uint32 source_coupling_operations = 0;
	const consist_order_process_result result = process_current_entry_consist_order(halt, convoihandle_t(), divide ? &split_candidate : nullptr, divide ? &source_coupling_operations : nullptr);
	if (divide)
	{
		recombination_plan.checked = false;
		recombination_plan.valid = false;
	}
	if (divide && split_candidate.is_bound() && (result == succeed || result == no_change_needed))
	{
		form_divided_portion(split_candidate, halt, current_entry, uncouple_target, source_coupling_operations);
	}
	if (divide)
	{
		if (split_candidate.is_bound())
		{
			redistribute_passengers_after_division(halt, split_candidate, mail_uses_passenger_system, original_consist);
		}
		else
		{
			// No split-off group was formed, so no cross-portion move is
			// possible; the retained consist still needs its deferred unload.
			unload_cargo_for_stop(halt);
		}
	}
	if (is_recombination_approach_mover())
	{
		clear_recombination_approach();
	}
}
