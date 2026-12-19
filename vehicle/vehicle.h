/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef VEHICLE_VEHICLE_H
#define VEHICLE_VEHICLE_H


#include <limits>
#include <string>
#include <atomic>
#include "../simtypes.h"
#include "../simdeparture.h"
#include "../simworld.h"
#include "../obj/simobj.h"
#include "../halthandle_t.h"
#include "../convoihandle_t.h"
#include "../ifc/simtestdriver.h"
#include "../boden/grund.h"
#include "../descriptor/vehicle_desc.h"
#include "../vehicle/overtaker.h"
#include "../tpl/slist_tpl.h"
#include "../tpl/array_tpl.h"
#include "../dataobj/route.h"


#include "../tpl/fixed_list_tpl.h"

class convoi_t;
class schedule_t;
class signal_t;
class ware_t;
class schiene_t;
class strasse_t;
class loadsave_t;
//class karte_ptr_t;
class consist_order_element_t;
struct vehicle_description_element;
class vehicle_desc_t;


// for aircraft:
// length of the holding pattern.
#define HOLDING_PATTERN_LENGTH 16
// offset of end tile of the holding pattern before touchdown tile.
#define HOLDING_PATTERN_OFFSET 3
/*----------------------- Movables ------------------------------------*/

class traffic_vehicle_t
{
	private:
		sint64 time_at_last_hop; // ticks
		uint32 dist_travelled_since_last_hop; // yards
		virtual uint32 get_max_speed() { return 0; } // returns y/t
	protected:
		inline void reset_measurements()
		{
			dist_travelled_since_last_hop = 0; //yards
			time_at_last_hop = world()->get_ticks(); //ticks
		}
		inline void add_distance(uint32 distance) { dist_travelled_since_last_hop += distance; } // yards
		void flush_travel_times(strasse_t*); // calculate travel times, write to way, reset measurements
};

/**
 * Base class for all vehicles
 */
class vehicle_base_t : public obj_t
{
	// BG, 15.02.2014: gr and weg are cached in enter_tile() and reset to NULL in leave_tile().
	grund_t* gr;
	mutable weg_t* weg;
	// Transient pointer to the ground at pos_next, validated by way_cache_gen
	// against welt->get_road_way_generation() (which bumps whenever any ground
	// is destroyed) and by next_gr->get_pos() == pos_next. Main thread only.
	mutable grund_t* next_gr;
public:
	inline grund_t* get_grund() const
	{
		if (!gr)
			return welt->lookup(get_pos());
		return gr;
	}
	inline weg_t* get_weg() const
	{
		if (!weg)
		{
			// gr and weg are both initialized in enter_tile(). If there is a gr but no weg, then e.g. for ships there IS no way.
			if (!gr)
			{
				// get a local pointer only. Do not assign to instances gr that has to be done by enter_tile() only.
				grund_t* gr2 = get_grund();
				if (gr2)
					return gr2->get_weg(get_waytype());
			}
		}
		return weg;
	}

	/// Updates the cached ground pointer when a tile ground is replaced at the same position.
	inline void update_cached_grund(grund_t *new_gr)
	{
		gr = new_gr;
		next_gr = NULL;
		way_cache_gen = 0;
	}

	/// Clears the cached way pointer before that way is deleted.
	inline void clear_cached_weg(const weg_t *removed)
	{
		if (weg == removed)
		{
			weg = NULL;
		}
		next_gr = NULL;
		way_cache_gen = 0;
	}

	/// Populates gr, weg and road-way cache fields for a vehicle already on @p tile (e.g. finish_rd).
	void init_tile_cache(grund_t *tile);

	/// Returns the cached next_gr pointer without dereferencing it, or NULL if
	/// the generation has changed (safe for software prefetching). Main thread only.
	inline const grund_t *peek_cached_next_grund(uint32 gen) const
	{
		return way_cache_gen == gen ? next_gr : NULL;
	}

	/// Returns the ground at @p next_pos, using next_gr when still valid and
	/// caching the lookup result otherwise. Main thread only.
	inline const grund_t *get_cached_next_grund(const koord3d &next_pos, uint32 gen) const
	{
		if (way_cache_gen == gen && next_gr != NULL && next_gr->get_pos() == next_pos)
		{
			return next_gr;
		}
		grund_t *const found = welt->lookup(next_pos);
		if (way_cache_gen == gen)
		{
			next_gr = found;
		}
		else
		{
			next_gr = NULL;
		}
		return found;
	}

	/// Cached road_space::allows_queueing() for this vehicle's current road tile (main thread only).
	inline bool get_cached_allows_queueing() const
	{
		if (way_cache_gen != welt->get_road_way_generation())
		{
			refresh_road_way_cache();
		}
		return (road_way_cache_flags & 1u) != 0;
	}

	/// Cached internal speed limit (kmh_to_speed(weg->get_max_speed()), clamped to uint16)
	/// for this vehicle's current road tile (main thread only).
	inline uint16 get_cached_way_speed_internal(bool &has_way) const
	{
		if (way_cache_gen != welt->get_road_way_generation())
		{
			refresh_road_way_cache();
		}
		has_way = (road_way_cache_flags & 2u) != 0;
		return cached_way_speed_internal;
	}

protected:
	void populate_road_way_cache(const weg_t *w) const;
	void refresh_road_way_cache() const;
	// offsets for different directions
	static sint8 dxdy[16];

	// to make the length on diagonals configurable
	// Number of vehicle steps along a diagonal...
	// remember to subtract one when stepping down to 0
	static uint8 diagonal_vehicle_steps_per_tile;
	static uint8 old_diagonal_vehicle_steps_per_tile;
	static uint16 diagonal_multiplier;

	// [0]=xoff [1]=yoff
	static sint8 overtaking_base_offsets[8][2];

	/**
	 * Actual travel direction in screen coordinates
	 */
	ribi_t::ribi direction;

	// true on slope (make calc_height much faster)
	uint8 use_calc_height:1;

	// if true, use offsets to emulate driving on other side
	uint8 drives_on_left:1;

	/**
	* Thing is moving on this lane.
	* Possible values:
	* (Back)
	* 0 - sidewalk (going on the right side to w/sw/s)
	* 1 - road     (going on the right side to w/sw/s)
	* 2 - middle   (everything with waytype != road)
	* 3 - road     (going on the right side to se/e/../nw)
	* 4 - sidewalk (going on the right side to se/e/../nw)
	* (Front)
	*
	* Atomic and a whole byte (was a 3-bit bitfield sharing a byte with the
	* neighbouring bitfields): convoy worker threads rewrite this
	* (calc_disp_lane from road_vehicle_t::calc_route) while the main thread
	* reads it (objlist_t::intern_add_moving).
	*/
	std::atomic<uint8> disp_lane;

	sint8 dx, dy;

	// number of steps in this tile (255 per tile)
	uint8 steps, steps_next;

	/**
	 * this vehicle will enter passing lane in the next tile -> 1
	 * this vehicle will enter traffic lane in the next tile -> -1
	 * Unclear -> 0
	 * @author THLeaderH
	 */
	sint8 next_lane;

	/**
	 * Next position on our path
	 */
	koord3d pos_next;

	/**
	 * Offsets for uphill/downhill.
	 * Have to be multiplied with -TILE_HEIGHT_STEP/2.
	 * To obtain real z-offset, interpolate using steps, steps_next.
	 */
	uint8 zoff_start:4, zoff_end:4;

	/**
	 * Transient cache of the current tile's road properties (main thread only;
	 * bit 0 = allows_queueing, bit 1 = has road way). Kept in its own byte,
	 * separate from drives_on_left so convoy worker threads never race on it.
	 */
	mutable uint8 road_way_cache_flags;

	// cached image
	image_id image;

	/**
	 * Generation of karte_t::road_way_generation at which road_way_cache_flags,
	 * cached_way_speed_internal and next_gr were validated; 0 means uncached.
	 * Main thread only; not saved and not synced.
	 */
	mutable uint32 way_cache_gen;

	/**
	 * Cached internal speed limit of the current road tile (main thread only).
	 */
	mutable uint16 cached_way_speed_internal;

	/**
	 * Vehicle movement: check whether this vehicle can enter the next tile (pos_next).
	 * @returns NULL if check fails, otherwise pointer to the next tile
	 */
	virtual grund_t* hop_check() = 0;

	/**
	 * Vehicle movement: change tiles, calls leave_tile and enter_tile.
	 * @param gr pointer to ground of new position (never NULL)
	 */
	virtual void hop(grund_t* gr) = 0;

	virtual void update_bookkeeping(uint32 steps) = 0;

	void calc_image() OVERRIDE = 0;

	virtual void unreserve_runway() { return; }

	// check for road vehicle, if next tile is free
	vehicle_base_t *get_blocking_vehicle(const grund_t *gr, const convoi_t *cnv, const uint8 current_direction, const uint8 next_direction, const uint8 next_90direction, const private_car_t *pcar, sint8 lane_on_the_tile );

	// If true, two vehicles might crash by lane crossing.
	bool judge_lane_crossing( const uint8 current_direction, const uint8 next_direction, const uint8 other_next_direction, const bool is_overtaking, const bool forced_to_change_lane ) const;

	// only needed for old way of moving vehicles to determine position at loading time
	bool is_about_to_hop( const sint8 neu_xoff, const sint8 neu_yoff ) const;

public:
	// only called during load time: set some offsets
	static void set_diagonal_multiplier( uint32 multiplier, uint32 old_multiplier );
	static uint16 get_diagonal_multiplier() { return diagonal_multiplier; }
	static uint8 get_diagonal_vehicle_steps_per_tile() { return diagonal_vehicle_steps_per_tile; }

	static void set_overtaking_offsets( bool driving_on_the_left );

	// if true, this convoi needs to restart for correct alignment
	bool need_realignment() const;

	virtual uint32 do_drive(uint32 dist); // basis movement code

	inline void set_image( image_id b ) { image = b; }
	image_id get_image() const OVERRIDE {return image;}

	sint16 get_hoff(const sint16 raster_width = 1) const;
	uint8 get_steps() const {return steps;} // number of steps pass on the current tile.
	uint8 get_steps_next() const {return steps_next;} // total number of steps to pass on the current tile - 1. Mostly VEHICLE_STEPS_PER_TILE - 1 for straight route or diagonal_vehicle_steps_per_tile - 1 for a diagonal route.

	uint8 get_disp_lane() const { return disp_lane; }

	// to make smaller steps than the tile granularity, we have to calculate our offsets ourselves!
	virtual void get_screen_offset( int &xoff, int &yoff, const sint16 raster_width ) const;

	/**
	 * Adds the screen offset that draws a road vehicle beside the travel lane
	 * instead of on it, as when it loads at a stop stand. The offset is a
	 * quarter of the lateral separation that the drive-on-the-left offset gives
	 * the two directions of travel, on the same side as the vehicle's own lane,
	 * so it moves the vehicle towards the kerb. @p factor scales it (0 for the
	 * travel lane, 256 for the stand).
	 */
	void add_pulled_over_offset(int &xoff, int &yoff, const sint16 raster_width, const uint16 factor) const;

	/**
	 * Vehicle movement: calculates z-offset of vehicles on slopes,
	 * handles vehicles that are invisible in tunnels.
	 * @param gr vehicle is on this ground
	 * @note has to be called after loading to initialize z-offsets
	 */
	void calc_height(grund_t *gr = NULL);

	void rotate90() OVERRIDE;

	template<class K1, class K2>
	static ribi_t::ribi calc_direction(const K1& from, const K2& to)
	{
		return ribi_type(from, to);
	}

	ribi_t::ribi calc_set_direction(const koord3d& start, const koord3d& ende);
	uint16 get_tile_steps(const koord &start, const koord &ende, /*out*/ ribi_t::ribi &direction) const;

	ribi_t::ribi get_direction() const { return direction; }

	ribi_t::ribi get_90direction() const {return ribi_type(get_pos(), get_pos_next());}

	koord3d get_pos_next() const {return pos_next;}

	waytype_t get_waytype() const OVERRIDE = 0;

	// true, if this vehicle did not moved for some time
	virtual bool is_stuck() { return true; }

	/**
	 * Vehicle movement: enter tile, add this to the ground.
	 * @pre position (obj_t::pos) needs to be updated prior to calling this functions
	 * @return pointer to ground (never NULL)
	 */
	virtual void enter_tile(grund_t*);

	/**
	 * Vehicle movement: leave tile, release reserved crossing, remove vehicle from the ground.
	 */
	virtual void leave_tile();

	virtual overtaker_t *get_overtaker() { return NULL; }
	virtual convoi_t* get_overtaker_cv() { return NULL; }

	virtual bool is_flying() const { return false; }

#ifdef INLINE_OBJ_TYPE
protected:
	vehicle_base_t(typ type);
	vehicle_base_t(typ type, koord3d pos);
#else
	vehicle_base_t();

	vehicle_base_t(koord3d pos);
#endif
};


template<> inline vehicle_base_t* obj_cast<vehicle_base_t>(obj_t* const d)
{
	return d->is_moving() ? static_cast<vehicle_base_t*>(d) : 0;
}


/**
 * Class for all vehicles with route
 */
class vehicle_t : public vehicle_base_t, public test_driver_t
{
private:
	/**
	 * Date of purchase in months
	 */
	sint32 purchase_time;

	/**
	 * Date of last overhaul in months
	 */
	sint32 overhaul_time;


	// The number of times that this vehicle has been overhauled.
	uint16 overhauls = 0u;

	/**
	 * For the more physical acceleration model friction is introduced
	 * frictionforce = gamma*speed*weight
	 * since the total weight is needed a lot of times, we save it
	 *
	 * Atomic: the worker threads that run convoi_t::threaded_step() read this
	 * through convoi_t::update_weight_summary() during route finding, while
	 * convoi_t::sync_step() on the main thread deducts the time-based fuel
	 * charge and so reduces sum_weight.
	 */
	std::atomic<uint32> sum_weight;

	grund_t* hop_check() OVERRIDE;

	/**
	 * Calculate friction caused by slopes and curves.
	 */
	virtual void calc_drag_coefficient(const grund_t *gr);

	sint32 calc_modified_speed_limit(koord3d position, ribi_t::ribi current_direction, bool is_corner);

	bool load_freight_internal(halthandle_t halt, bool overcrowd, bool *skip_vehicles, bool use_lower_classes, sint64 *earliest_arrival);

	// Cornering settings.

	fixed_list_tpl<sint16, 192> pre_corner_direction;

	sint16 direction_steps;

	uint8 hill_up;
	uint8 hill_down;
	bool is_overweight;

	// Whether this individual vehicle is reversed.
	bool reversed;

	uint16 diagonal_costs;
	uint16 base_costs;

	/// This is the last tile on which this vehicle stopped: useful
	/// for logging traffic congestion
	koord3d last_stopped_tile;

protected:
	void hop(grund_t*) OVERRIDE;

	void update_bookkeeping(uint32 steps) OVERRIDE;

	// current limit (due to track etc.)
	sint32 speed_limit;

	ribi_t::ribi previous_direction;

	//uint16 target_speed[16];

	//const koord3d *lookahead[16];

	// for target reservation and search
	halthandle_t target_halt;

	/** The friction is calculated new every step, so we save it too
	*/
	sint16 current_friction;

	/**
	* Current index on the route
	*/
	uint16 route_index;

	uint16 total_freight; // since the sum is needed quite often, it is cached (not differentiated by class)
	slist_tpl<ware_t> *fracht;  // list of goods being transported (array for each class)

	/**
	 * Through journey records for cargo that crossed a consist recombination.
	 * Allocated only when a loaded vehicle leaves a convoy, so that the
	 * revenue lookup can find the boarding stop when it is no longer on the
	 * delivering convoy's schedule. Kept current by the convoy that owns the
	 * vehicle.
	 */
	through_departures_t *through_departures;

	const vehicle_desc_t *desc;

	convoi_t *cnv;  // != NULL if the vehicle is part of a Convoi

	/**
	 * Previous position on our path
	 */
	koord3d pos_prev;

	uint8 number_of_classes;

	bool leading:1; // true, if vehicle is first vehicle of a convoi
	bool last:1;    // true, if vehicle is last vehicle of a convoi
	bool smoke:1;
	bool check_for_finish:1; // true, if on the last tile
	bool has_driven:1;

	bool do_not_overhaul : 1;
	bool do_not_auto_upgrade : 1;
	bool is_mothballed : 1;

	// A vehicle bought from another company may be returned to that company
	// for the price paid until it is first used. The seller pays the refund
	// and the vehicle returns to the seller's depot.
	bool second_hand_refundable : 1;
	sint64 second_hand_price;
	uint8 second_hand_seller_nr;
	koord3d second_hand_return_depot;

	uint32 km_since_new;
	uint32 km_since_last_overhaul;
	uint32 km_since_last_maintenance;
	// Distance driven on stored energy since the last replenishment, and the
	// fractional progress of a recharge from the electrified way, one entry per
	// traction mode. The first array uses the consumable modes; the second uses
	// the modes whose Replenishment Method draws from the electrified way.
	uint32 km_since_last_replenish[vehicle_desc_t::MAX_TRACTION_MODES] = {};
	uint32 replenish_ticks[vehicle_desc_t::MAX_TRACTION_MODES] = {};
	uint32 last_maintenance_month;
	uint32 last_overhaul_month;
	sint64 last_maintenance_time;
	// Ticks spent in active service since the last routine maintenance or
	// overhaul. Depot storage, layover, maintenance and overhaul do not count.
	uint32 active_service_time;

	// A depot maintenance job. The depot queue uses these fields instead of a
	// single Convoy wait_lock so that every vehicle has its own wait time and
	// queue position. A vehicle in a Convoy and a loose pool vehicle use the
	// same fields. The state enum is public; see the accessors below.
	sint64 depot_release_time = 0;
	uint8 depot_job_state = depot_job_none;
	uint8 depot_job_type = depot_job_type_unknown;
	uint32 depot_queue_index = 0;
	sint64 depot_job_duration = 0;

	uint32 fuel_used_this_trip = 0;
	// The fractional part of the fuel charge, in thousandths of the unit in
	// which that mode's fuel is measured (Wh, mL or g), retained between
	// movement updates. A negative value is a credit carried forward from a
	// braking or descending frame whose regenerative share exceeded that
	// frame's charge. A mode's entry is independent of every other mode's
	// unit and survives book_fuel_consumption() and replenishment.
	sint32 fuel_remainder_milli[vehicle_desc_t::MAX_TRACTION_MODES] = {};

	// The mass of consumable fuel currently aboard, one entry per traction
	// mode, in kilogrammes. It is part of sum_weight. A mode whose fuel unit is
	// energy (electric, battery, fuel cell, hydrogen) carries no consumable mass,
	// because its battery or tank is part of the tare, and keeps zero here.
	uint32 fuel_mass_kg[vehicle_desc_t::MAX_TRACTION_MODES] = {};

	// The part of the burned fuel below one kilogramme, carried as the numerator
	// of the mode's fuel-unit-to-kilogramme ratio (see
	// vehicle_desc_t::get_fuel_unit_mass_ratio); fuel_mass_kg holds the whole
	// kilogrammes. Without it, a frame that burns a few grammes would round to a
	// zero decrement and the tank would never empty. It is the fractional part of
	// the one fuel-mass quantity, not a second mass.
	uint64 fuel_burn_fraction[vehicle_desc_t::MAX_TRACTION_MODES] = {};

	// The total fuel mass at which the convoy's cached weight summary was last
	// invalidated. The summary is refreshed only when the live fuel mass has
	// moved by 100 kg from this value.
	uint32 fuel_mass_at_summary_kg = 0;

	sint64 ticks_at_last_departure;

	/*
	* The recipient of this vehicle while it is loose, i.e. released from
	* its consist by a consist order. loose_recipient_id is either a line
	* ID or a convoy ID according to loose_recipient_flags. Other flag bits
	* distinguish an explicit Any override from Same, while retaining the
	* resolved releasing service's identity for the per-vehicle editor.
	* A zero id with zero flags is also Any.
	*/
	uint16 loose_recipient_id = 0;
	uint8 loose_recipient_flags = 0;

	// Time when this vehicle became loose. This is also recorded on vehicles
	// added to an existing laid-over convoy, whose arrival_time may be older.
	bool collection_credit_pending = false;
	sint64 collection_loose_since = 0;
	sint64 collection_time = 0;

	// The current livery of this vehicle (convoy vehicles only; moved from
	// vehicle_base_t so private cars and pedestrians do not pay 32 bytes for it).
	std::string current_livery;

	// Players are able to reassign classes of accommodation in vehicles manually
	// during the game. Track these reassignments here with this array.
	uint8 *class_reassignments;

	void calc_image() OVERRIDE;

	bool check_access(const weg_t* way) const;

	/// Register this vehicle as having stopped on a tile, if it has not already done so.
	void log_congestion(strasse_t* road);

public:
	sint32 calc_speed_limit(const weg_t *weg, const weg_t *weg_previous, fixed_list_tpl<sint16, 192>* cornering_data, uint32 bridge_tiles, ribi_t::ribi current_direction, ribi_t::ribi previous_direction);

	/**
	 * The weight in tonnes of the part of this consist standing on a bridge
	 * of bridge_tiles tiles: the consist's total weight scaled by
	 * max(bridge_tiles - 2, 1) over the consist's tile length, capped at the
	 * total weight (the two end tiles are treated as not borne by the
	 * bridge). The weight-limit speed restriction in calc_speed_limit and
	 * the schedule window's leg compatibility display both use this.
	 */
	uint32 get_bridge_load(uint32 bridge_tiles) const;

	/**
	 * The speed divisor implied by the way's weight limits alone,
	 * independent of the enforce_weight_limits setting: 1 when neither the
	 * axle load nor the bridge load exceeds its limit; otherwise 3 when
	 * both limits are non-zero and both loads are at most 110 per cent of
	 * their limits, and 10 in every other case.
	 * calc_speed_limit applies the setting; the schedule window's leg
	 * compatibility display calls this per route tile so its grading cannot
	 * disagree with the running consist.
	 */
	uint8 get_overweight_speed_divisor(const weg_t *w, uint32 bridge_tiles) const;

	bool check_next_tile(const grund_t* ) const OVERRIDE {return false;}

	bool check_way_constraints(const weg_t &way) const;

	uint8 hop_count;

	// the coordinates, where the vehicle was loaded the last time
	koord3d last_stop_pos;

	convoi_t *get_convoi() const { return cnv; }

	void rotate90() OVERRIDE;

	ribi_t::ribi get_previous_direction() const { return previous_direction; }

	/**
	 * Method checks whether next tile is free to move on.
	 * Looks up next tile, and calls @ref can_enter_tile(const grund_t*, sint32&, uint8).
	 */
	bool can_enter_tile(sint32 &restart_speed, uint8 second_check_count);

	/**
	 * Method checks whether next tile is free to move on.
	 * @param gr_next next tile, must not be NULL
	 */
	virtual bool can_enter_tile(const grund_t *gr_next, sint32 &restart_speed, uint8 second_check_count) = 0;

	void enter_tile(grund_t*) OVERRIDE;

	void leave_tile() OVERRIDE;

	waytype_t get_waytype() const OVERRIDE = 0;

	/**
	* Determine the direction bits for this kind of vehicle.
	*/
	ribi_t::ribi get_ribi(const grund_t* gr) const OVERRIDE { return gr->get_weg_ribi(get_waytype()); }

	/**
	 * The date (months) when this vehicle was first purchased.
	 */
	sint32 get_purchase_time() const {return purchase_time;}

	/**
	 * The date (months) when this vehicle was last overhauled.
	 */
	sint32 get_overhaul_time() const { return overhaul_time; }

	/**
	 * The number of months since the overhaul clock was last reset, which is
	 * the month of purchase for a new vehicle or the month of the last overhaul.
	 */
	uint32 get_months_since_last_overhaul() const
	{
		const uint32 current_month = welt->get_current_month();
		return current_month > (uint32)overhaul_time ? current_month - (uint32)overhaul_time : 0;
	}

	void set_allow_smoke(bool yesno ) { smoke = yesno; }

	virtual route_t::route_result_t calc_route(koord3d start, koord3d ziel, sint32 max_speed_kmh, bool is_tall, route_t* route);

	/**
	 * Releases any reservations held by this vehicle's convoy ahead of
	 * re-routing: the target halt position reservation (road, air) and any
	 * block or runway reservations held along the current route (rail, air).
	 *
	 * Main thread only. Halt reservation slots and way reservations are
	 * read by the main thread (e.g. road_vehicle_t::choose_route via
	 * haltestelle_t::is_reservable) without any synchronisation while convoy
	 * worker threads are running route finding, so workers must never write
	 * them (a TSan data race and a network determinism hazard: values read
	 * must not depend on worker timing). Route finding always needs the old
	 * reservations released first, so this is called on the main thread
	 * before any worker route finding: from convoi_t::prepare_for_routing()
	 * and convoi_t::finish_rd(), and at the remaining main-thread calc_route
	 * call sites.
	 */
	virtual void release_target_reservations() {}

	uint16 get_route_index() const {return route_index;}
	void set_route_index(uint16 value) { route_index = value; }
	const koord3d get_pos_prev() const {return pos_prev;}

	virtual route_t::route_result_t reroute(const uint16 reroute_index, const koord3d &ziel);

	/**
	* Get the base image.
	*/
	image_id get_base_image() const { return desc->get_base_image(current_livery.c_str()); }

	/**
	 * @return image with base direction and freight image taken from loaded cargo
	 */
	image_id get_loaded_image() const;

	/**
	* @return vehicle description object
	*/
	const vehicle_desc_t *get_desc() const {return desc; }
	void set_desc(const vehicle_desc_t* value);

	/**
	* Running cost in Simucents/km.
	* Takes into account obsolescence and distance since last overhaul.
	*/
	sint32 get_running_cost(const karte_t* welt) const;

	// Calculates the fuel cost and accumulates this
	// Accumulate rather than charge immediately to reduce rounding down errors
	void consume_fuel(sint32 steps);

	// Convert the fuel consumption in the most recent trip to money
	// and charge to the player.
	void book_fuel_consumption();

	// Calculate the fuel consumption for the given number of steps and
	// advance the active mode's fractional remainder.
	uint32 calc_fuel_consumption(sint32 steps);

	// The auxiliary fuel or energy rate for a mode, in the mode's fuel unit
	// per hour: the pakset's measured aux_fuel_per_hour, with no derived
	// default and no waytype or freight special case.
	float32e8_t get_fuel_aux_rate(uint8 mode_index) const;

	// Add a charge in the active mode's fuel units to the trip accumulator.
	// Used by one-off charges such as an aircraft climb.
	void add_fuel_charge(const float32e8_t &charge);

	// Add a charge in thousandths of the mode's fuel unit, carrying the
	// sub-unit remainder. Returns the whole units to add to fuel_used_this_trip.
	uint32 add_fuel_remainder(uint8 mode_index, sint64 milli);

	// True if the running cost is greater or availability lower on account of distance since last overhaul.
	// Intended for UI use.
	bool is_wear_affecting_vehicle() const;

	/**
	* @return fixed maintenance costs in Cr/100months
	* @author Bernd Gabriel
	*/
	sint64 get_fixed_cost() const { return desc->get_fixed_cost(); }
	sint64 get_fixed_cost(karte_t* welt) const { return desc->get_fixed_cost(welt); }

	/**
	* Play sound, when the vehicle is visible on screen
	*/
	void play_sound() const;

	/**
	 * Prepare vehicle for new ride.
	 * Sets route_index, pos_next, steps_next.
	 * If @p recalc is true this sets position and recalculates/resets movement parameters.
	 */
	void initialise_journey( uint16 start_route_index, bool recalc );

	void set_pos_next(const koord3d pos) { pos_next = pos; }
	void set_pos_prev(const koord3d pos) { pos_prev = pos; }

	// Place the vehicle at an exact position within a tile when a recombined
	// consist is laid out on the track it already occupies. The vehicle must
	// not be moving.
	void set_layout_position(const koord3d &pos, uint8 steps, ribi_t::ribi direction);

	void set_direction_steps(sint16 value) { direction_steps = value; }

	void step_km(uint32 km);
	void replenish_from_electric_way(uint32 ticks);

	void fix_class_accommodations();

	inline koord3d get_last_stop_pos() const { return last_stop_pos;  }

	// True if this vehicle matches a consist order element. This mostly just calls the
	// equivalent method in the vehicle_desc object, but we need to check the actual
	// classes of this vehicle as they may have been reassigned.
	bool matches_consist_order_element(const consist_order_element_t& element, uint32 priority) const;

	// Descriptor-level core of the rule check above (excluding the instance
	// class-reassignment check): also used by the consist-order rule editor to
	// validate that some vehicle can satisfy a rule. any_catg_index skips the
	// category check; MAX_TRACTION_TYPE skips the engine check.
	static bool desc_matches_rule(const vehicle_desc_t *desc, uint8 catg_index, const vehicle_description_element &vde);

#ifdef INLINE_OBJ_TYPE
protected:
	vehicle_t(typ type);
	vehicle_t(typ type, koord3d pos, const vehicle_desc_t* desc, player_t* player);
public:
#else
	vehicle_t();
	vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player);
#endif

	~vehicle_t();

	/// Note that the original class is the accommodation index *not* the previously re-assigned class (if different)
	void set_class_reassignment(uint8 original_class, uint8 new_class);

	void make_smoke() const;

	void show_info() OVERRIDE;

	/**
	 * return friction constant: changes in hill and curves; may even negative downhill *
	 */
	inline sint16 get_frictionfactor() const { return current_friction; }

	/**
	 * Return total weight including freight and fuel (in kg!)
	 */
	inline uint32 get_total_weight() const { return sum_weight; }

	// The mass of consumable fuel aboard, the sum of fuel_mass_kg[]. It is part
	// of get_total_weight().
	uint32 get_fuel_mass_kg() const;

	// Top the fuel load of every consumable mode up for the next leg: at least
	// the trip fuel for leg_metres plus the reserves from
	// settings_t::fuel_reserve_percent and settings_t::fuel_reserve_minutes,
	// capped at the mode's tank. Fuel already aboard above the leg requirement
	// is kept, so refuelling never reduces a partially full tank. When
	// leg_known is false (a depot visit with no route, or a vehicle with no
	// schedule) each mode is filled to its tank capacity instead.
	void refuel_for_leg(uint64 leg_metres, bool leg_known);

	// Recompute sum_weight from the descriptor tare, the cargo and the fuel
	// masses. This is the only place the three are combined.
	void recalculate_sum_weight();

	// Charge the active mode's time-based auxiliary for the given number of
	// seconds through add_fuel_remainder(), so the fuel mass falls and the
	// whole-unit booking is shared with the movement charge.
	void charge_standing_aux(const float32e8_t &seconds);

	// Read and write the fuel-mass state at Extended save revision 34. Called
	// from rdwr_from_convoi() and by the physics identity harness.
	void rdwr_fuel_mass(loadsave_t *file);

private:
	// Deduct the fuel mass represented by milli thousandths of the mode's fuel
	// unit, where milli is the charge just booked. Only a positive charge burns
	// fuel: a regenerative credit never adds mass.
	void burn_fuel_mass(uint8 mode_index, sint64 milli);

	// Invalidate the convoy's cached weight summary when the total fuel mass
	// has moved by 100 kg since the last invalidation. Between invalidations the
	// cached summary can differ from sum_weight by less than that.
	void note_fuel_mass_change();

public:

	// Accessors for the engine's physics identity harness (physics_probe.cc).
	// The harness builds a consist from descriptors and controls its gross mass,
	// fuel load and the way friction so that it can check the mass, force and
	// fuel-burn identities against known inputs. These write the same owners the
	// movement and the charge read; they are not used by the simulation.
	void set_physics_probe_gross_mass(uint32 dry_kg) { sum_weight = dry_kg + get_fuel_mass_kg(); }
	void set_physics_probe_friction(sint16 per_mille) { current_friction = per_mille; }
	uint32 get_physics_probe_fuel_mass(uint8 mode) const { return mode < vehicle_desc_t::MAX_TRACTION_MODES ? fuel_mass_kg[mode] : 0; }
	void set_physics_probe_fuel_mass(uint8 mode, uint32 kg);

	// The fuel booked on the current trip in the active mode's unit, including
	// the thousandth remainder that has not yet been booked as a whole unit.
	// Read-only observation for the physics identity harness.
	float32e8_t get_physics_probe_fuel_charge() const;

	bool get_is_overweight() { return is_overweight; }

	// returns speedlimit of ways (and if convoi enters station etc)
	// the convoi takes care of the max_speed of the vehicle
	// In Extended this is mostly for entering stations etc.,
	// as the new physics engine handles ways
	sint32 get_speed_limit() const { return speed_limit; }
	static inline sint32 speed_unlimited() {return (std::numeric_limits<sint32>::max)(); }

	const slist_tpl<ware_t> & get_cargo(uint8 a_class) const { return fracht[a_class];}   // list of goods being transported (indexed by accommodation class)
	const ware_t *get_cargo_at(uint8 a_class, uint32 position) const;
	uint8 get_number_of_classes() const { return number_of_classes; }

	// Move the packet at the given position in the class list to destination.
	// The destination must have accommodation for it. The packet's through
	// record is copied with it. Returns true when the packet moved.
	bool move_cargo_to(vehicle_t *destination, uint8 a_class, uint32 position);

	// The accommodation class that can take the packet, including lower-class
	// and standing capacity, or 255 when the vehicle is full.
	uint8 find_accommodation_for_packet(const ware_t &packet) const;

	// Through journey records (see through_departures).
	through_departures_t *access_through_departures() { return through_departures; }
	const through_departures_t *get_through_departures() const { return through_departures; }
	bool has_through_departures() const { return through_departures != nullptr; }
	// True when a record for the given boarding halt can describe a packet that
	// arrived there at arrival_time: the record's departure is not earlier than
	// the packet's arrival.
	bool has_through_departure_for(uint16 halt_id, sint64 arrival_time) const;
	void add_through_departure(uint16 halt_id, const departure_data_t &dep, bool history_known);
	// Copy the record that describes the packet's boarding from another
	// vehicle. Used when a packet moves between vehicles at a division.
	void copy_through_departure_from(const vehicle_t *source, uint16 halt_id, sint64 arrival_time);
	void clear_through_departures();
	void advance_through_departures(uint32 distance);
	void advance_through_way_distances(uint8 player, uint32 steps);
	void prune_through_departures();

	/**
	 * Rotate freight target coordinates, has to be called after rotating factories.
	 */
	void rotate90_freight_destinations(const sint16 y_size);

	/**
	* Calculate the total quantity of goods moved
	*/
	uint16 get_total_cargo() const { return total_freight; }

	uint16 get_total_cargo_by_class(uint8 a_class) const;

	uint8 get_reassigned_class(uint8 a_class) const;

	uint8 get_number_of_fare_classes() const;

	// Returns the minimum class carried by this vehicle,
	// taking into account reassigned classes.
	uint8 get_min_class() const;

	/**
	* Calculate transported cargo total weight in KG
	*/
	uint32 get_cargo_weight() const;

	/**
	* get the type of cargo this vehicle can transport
	*/
	const goods_desc_t* get_cargo_type() const { return desc->get_freight_type(); }

	/**
	* Get the maximum capacity
	*/
	uint16 get_cargo_max() const {return desc->get_total_capacity(); }

	ribi_t::ribi get_next_90direction() const;

	const char * get_cargo_mass() const;

	// Check for straightness of way.
	//@author jamespetts

	enum direction_degrees {
		North = 360,
		Northeast = 45,
		East = 90,
		Southeast = 135,
		South = 180,
		Southwest = 225,
		West = 270,
		Northwest = 315,
	};

	direction_degrees get_direction_degrees(ribi_t::ribi) const;

	sint16 compare_directions(sint16 first_direction, sint16 second_direction) const;

	/**
	* Delete all vehicle load
	*/
	void discard_cargo();

	/**
	* Payment is done per hop. It iterates all goods and calculates
	* the income for the last hop. This method must be called upon
	* every stop.
	* @return income total for last hop
	*/
	//sint64 calc_revenue(const koord3d& start, const koord3d& end) const;


	// sets or query begin and end of convois
	void set_leading(bool value) {leading = value;}
	bool is_leading() const {return leading;}

	void set_last(bool value) {last = value;}
	bool is_last() const {return last;}

	// marks the vehicle as really used
	void set_driven() { has_driven = true; clear_second_hand_purchase(); }

	virtual void set_convoi(convoi_t *c);

	/**
	 * Unload freight to halt
	 * @return sum of unloaded goods
	 * If the layover parameter is true, unload all goods irrespective of the destination.
	 */
	uint16 unload_cargo(halthandle_t halt, sint64 & revenue_from_unloading, array_tpl<sint64> &apportioned_revenues, bool discharge_all = false, bool recombination_pass = false, bool destinations_only = false );

	/**
	 * Load freight from halt
	 * @return amount loaded
	 */
	uint16 load_cargo(halthandle_t halt)  { bool dummy; (void)dummy; return load_cargo(halt, false, &dummy, &dummy, true); }
	uint16 load_cargo(halthandle_t halt, bool overcrowd, bool *skip_convois, bool *skip_vehicles, bool use_lower_classes, sint64 *earliest_arrival = nullptr);

	/**
	* Remove freight that no longer can reach it's destination
	* i.e. because of a changed schedule
	*/
	void remove_stale_cargo();

	/**
	* Generate a matching schedule for the vehicle type
	*/
	virtual schedule_t *generate_new_schedule() const = 0;

	const char *is_deletable(const player_t *player) OVERRIDE;

	void rdwr(loadsave_t *file) OVERRIDE;
	virtual void rdwr_from_convoi(loadsave_t *file);

	sint64 calc_sale_value() const;

	/**
	 * The value paid for the vehicle if it is scrapped now. This is a
	 * percentage of the current replacement price and does not depend on the
	 * vehicle's age or condition.
	 */
	sint64 calc_scrap_value() const;

	/**
	 * The amount the current owner receives if the vehicle is returned while
	 * still refundable. A second-hand vehicle is refundable for the price paid
	 * until it is first used; a new vehicle is refundable at its full purchase
	 * price until it is first used. Returns 0 when no refund applies (the
	 * vehicle is then sold for scrap).
	 */
	sint64 get_refund_value() const;

	void set_second_hand_purchase(sint64 price, uint8 seller_nr, const koord3d &return_depot);
	void clear_second_hand_purchase();
	bool is_second_hand_refundable() const { return second_hand_refundable; }
	uint8 get_second_hand_seller_nr() const { return second_hand_seller_nr; }
	const koord3d &get_second_hand_return_depot() const { return second_hand_return_depot; }

	uint32 get_km_since_new() const { return km_since_new; }

	/**
	 * The cost of moving this vehicle over the straight line between two
	 * depots, using its current running cost and fuel cost per kilometre.
	 * The cost is an abstracted delivery charge, not a simulated journey.
	 */
	sint64 calc_delivery_cost(const koord3d &from, const koord3d &to) const;

	// true, if this vehicle did not moved for some time
	bool is_stuck() OVERRIDE;

	// this routine will display a tooltip for lost, on depot order, and stuck vehicles
#ifdef MULTI_THREAD
	void display_overlay(int xpos, int ypos) const OVERRIDE;
#else
	void display_after(int xpos, int ypos, bool dirty) const OVERRIDE;
#endif

	bool is_reversed() const { return reversed; }
	void set_reversed(bool value);
	// Refresh the image of a stationary vehicle on the map after its
	// orientation has changed.
	void refresh_image() { calc_image(); }

	// Gets modified direction, used for drawing
	// vehicles in reverse formation.
	ribi_t::ribi get_direction_of_travel() const;

	uint32 get_sum_weight() const { return sum_weight; }

	uint16 get_overcrowded_capacity(uint8 g_class) const;
	// @author: jamespetts
	uint16 get_overcrowding(uint8 g_class) const;

	// The highest fare class not above g_class for which this vehicle provides
	// accommodation. Passengers may use accommodation of the same or a lower
	// class, so a fare class with no dedicated accommodation uses the highest
	// lower class that is available. Returns 255 if there is none.
	uint8 get_effective_fare_class(uint8 g_class) const;

	// Time-based comfort in tenths of minutes, for the given class. The
	// comfortable value includes the standing adjustment; the tolerable value
	// is not changed by overcrowding. A class that the vehicle does not carry
	// uses the comfort of its effective fare class.
	uint16 get_maximum_comfortable_journey(uint8 g_class = 0, uint8 catering_level = 0) const;
	uint16 get_maximum_tolerable_journey(uint8 g_class = 0, uint8 catering_level = 0) const;
	// Capacity-weighted means over all passenger classes, for display.
	uint16 get_mean_maximum_comfortable_journey(uint8 catering_level = 0) const;
	uint16 get_mean_maximum_tolerable_journey(uint8 catering_level = 0) const;

	uint16 get_accommodation_capacity(uint8 a_class, bool include_lower_classes = false) const;
	uint16 get_fare_capacity(uint8 fare_class, bool include_lower_classes = false) const;

	void finish_rd() OVERRIDE;
	void before_delete();

	void set_current_livery(const char* liv) { current_livery = liv; }
	const char* get_current_livery() const { return current_livery.c_str(); }
	void update_livery(convoi_t *context = NULL); // Helper method for overhauls

	virtual sint32 get_takeoff_route_index() const { return INVALID_INDEX; }
	virtual sint32 get_touchdown_route_index() const { return INVALID_INDEX; }

	bool is_maintenance_needed() const;
	bool is_maintenance_urgently_needed() const;

	// The single test for whether an overhaul is due. The distance, time and
	// flight-cycle (takeoff) limits are alternatives: the vehicle is due when
	// any one of its counters exceeds its limit.
	bool is_overhaul_due() const;

	// True once any one of the vehicle's overhaul counters has reached
	// percentage per cent of its limit. Used to include nearly due vehicles
	// in an overhaul visit caused by another vehicle in the same consist.
	bool is_overhaul_nearly_due(uint8 percentage) const;

	uint16 get_overhaul_count() const { return overhauls; }
	uint32 get_km_since_last_overhaul() const { return km_since_last_overhaul; }
	// The user interface calls these flight cycles. Only aircraft count them;
	// every other vehicle returns zero.
	virtual uint32 get_takeoffs_since_last_overhaul() const { return 0; }
	uint32 get_km_since_last_maintenance() const { return km_since_last_maintenance; }
	// The total distance driven on stored energy since the last replenishment,
	// summed over the consumable modes that have a range limit.
	uint32 get_km_since_last_replenish() const;
	uint32 get_km_since_last_replenish(uint8 mode) const { return mode < vehicle_desc_t::MAX_TRACTION_MODES ? km_since_last_replenish[mode] : 0; }
	// The combined remaining range over the consumable modes, in kilometres.
	// Meaningful only when has_limited_range() is true; zero otherwise means the
	// vehicle has no limited range or has exhausted all of it.
	uint16 get_remaining_range() const;
	// True when at least one consumable mode has a range limit. A vehicle with an
	// unlimited consumable mode never needs replenishing.
	bool has_limited_range() const { return desc->get_range() > 0; }
	// True when the vehicle has a limited range and a consumable mode with a
	// range limit has been used since the last replenishment.
	bool needs_replenishment() const;
	// Scenario-only test hook: sets the distance counters that decide when
	// routine maintenance and overhauls are due. Normal gameplay advances them
	// through vehicle_t::step_km(). See the convoy_x method
	// set_maintenance_distances_for_testing.
	void set_maintenance_distances_for_testing(uint32 km_maintenance, uint32 km_overhaul)
	{
		km_since_last_maintenance = km_maintenance;
		km_since_last_overhaul = km_overhaul;
	}

	// Scenario-only test hook: makes routine maintenance due now, using the
	// descriptor's kilometre interval when it has one and the saved
	// last_maintenance_month otherwise. urgent selects the overdue threshold
	// that diverts the convoy to a depot. Returns false when the vehicle cannot
	// be made due with the configured interval.
	bool set_maintenance_due_for_testing(bool urgent);

	// Scenario-only test hook: sets the distance since the last replenishment.
	// Normal gameplay advances it in vehicle_t::step_km(). Every consumable mode
	// with a range limit receives the value. See the convoy_x method
	// set_replenishment_distance_for_testing.
	void set_replenishment_distance_for_testing(uint32 km)
	{
		const uint8 count = desc->get_traction_mode_count();
		for (uint8 mode = 0; mode < count; mode++)
		{
			if (desc->is_consumable_traction_mode(mode) && desc->get_mode_range(mode) > 0)
			{
				km_since_last_replenish[mode] = km;
			}
		}
	}

	virtual uint8 get_availability() const;

	// Restore the vehicle's range after a replenishment dwell. The Convoy owns
	// the dwell time and state.
	void reset_replenishment()
	{
		for (uint8 mode = 0; mode < vehicle_desc_t::MAX_TRACTION_MODES; mode++)
		{
			km_since_last_replenish[mode] = 0;
			replenish_ticks[mode] = 0;
		}
	}
	// Apply routine maintenance to the vehicle. The caller owns the wait time
	// through the depot job fields.
	void maintain();
	// Returns false without changing the vehicle when the owner cannot afford
	// the overhaul or automatic upgrade. The caller owns the wait time through
	// the depot job fields. context supplies the Convoy whose livery and name
	// are updated when an automatic upgrade applies; it may be NULL for a loose
	// vehicle.
	virtual bool overhaul(convoi_t *context = NULL);
	// Duration of the work that maintain() or overhaul() would apply now, without
	// changing the vehicle. The result is in ticks.
	sint64 get_maintenance_duration() const;
	sint64 get_overhaul_duration() const;
	sint64 get_replenishment_duration() const;
	sint64 get_overhaul_cost() const;
	sint64 get_overhaul_or_upgrade_cost() const;
	bool can_afford_overhaul() const;
	void add_active_service_time(uint32 ticks);
	uint32 get_active_service_time() const { return active_service_time; }

	void set_do_not_overhaul(bool value) { do_not_overhaul = value; }
	void set_do_not_auto_upgrade(bool value) { do_not_auto_upgrade = value; }

	bool get_do_not_overhaul() const { return do_not_overhaul; }
	bool get_do_not_auto_upgrade() const { return do_not_auto_upgrade; }
	const vehicle_desc_t* get_auto_upgrade() const;

	// Depot maintenance job states and accessors.
	enum depot_job_state_t : uint8 {
		depot_job_none = 0,
		depot_job_waiting = 1,
		depot_job_in_progress = 2,
		depot_job_complete = 3
	};
	// The kind of work that a depot job performs. An old save has no kind and
	// loads with depot_job_type_unknown; its jobs are reported as maintenance.
	enum depot_job_type_t : uint8 {
		depot_job_type_unknown = 0,
		depot_job_type_maintenance = 1,
		depot_job_type_overhaul = 2
	};
	bool has_depot_job() const { return depot_job_state != depot_job_none; }
	bool is_depot_job_complete() const { return depot_job_state == depot_job_complete; }
	uint8 get_depot_job_state() const { return depot_job_state; }
	uint8 get_depot_job_type() const { return depot_job_type; }
	void set_depot_job(uint8 state, uint32 queue_index, sint64 duration, uint8 type = depot_job_type_unknown)
	{
		depot_job_state = state;
		depot_job_type = type;
		depot_queue_index = queue_index;
		depot_job_duration = duration;
		depot_release_time = 0;
	}
	void start_depot_job(sint64 release_time)
	{
		depot_job_state = depot_job_in_progress;
		depot_release_time = release_time;
	}
	void complete_depot_job()
	{
		depot_job_state = depot_job_complete;
		depot_release_time = 0;
	}
	void clear_depot_job()
	{
		depot_job_state = depot_job_none;
		depot_job_type = depot_job_type_unknown;
		depot_release_time = 0;
		depot_queue_index = 0;
		depot_job_duration = 0;
	}
	sint64 get_depot_release_time() const { return depot_release_time; }
	uint32 get_depot_queue_index() const { return depot_queue_index; }
	void set_depot_queue_index(uint32 index) { depot_queue_index = index; }
	sint64 get_depot_job_duration() const { return depot_job_duration; }
	void set_depot_job_duration(sint64 duration) { depot_job_duration = duration; }
	void set_depot_release_time(sint64 release_time) { depot_release_time = release_time; }

	enum
	{
		loose_recipient_is_convoy = 1u << 0u,
		loose_recipient_is_same = 1u << 1u,
		loose_recipient_is_any = 1u << 2u
	};

	uint16 get_loose_recipient_id() const { return loose_recipient_id; }
	bool get_loose_recipient_is_convoy() const { return (loose_recipient_flags & loose_recipient_is_convoy) != 0; }
	bool get_loose_recipient_is_same() const { return (loose_recipient_flags & loose_recipient_is_same) != 0; }
	bool is_loose_recipient_any() const { return loose_recipient_id == 0 || (loose_recipient_flags & loose_recipient_is_any) != 0; }

	// True when this vehicle's Recipient permits the line or Convoy with the
	// given IDs to take it. Pass 0 as the line id when the taker has no line,
	// and 0 as the convoy id when no Convoy is identified yet.
	bool loose_recipient_permits(uint16 taker_convoy_id, uint16 taker_line_id) const
	{
		if (is_loose_recipient_any())
		{
			return true;
		}
		const uint16 recipient_id = get_loose_recipient_id();
		if (get_loose_recipient_is_convoy())
		{
			return recipient_id == taker_convoy_id;
		}
		return taker_line_id != 0 && recipient_id == taker_line_id;
	}

	void set_loose_recipient(uint16 id, bool is_convoy, bool same = false)
	{
		loose_recipient_id = id;
		loose_recipient_flags = (is_convoy ? (uint8)loose_recipient_is_convoy : 0u)
			| (same ? (uint8)loose_recipient_is_same : 0u);
	}
	void set_loose_recipient_any()
	{
		// Retain the releasing service's identity so the player can return to
		// Same without knowing that line's or convoy's numeric id.
		loose_recipient_flags = (uint8)((loose_recipient_flags | loose_recipient_is_any) & ~loose_recipient_is_same);
	}
	void set_loose_recipient_same()
	{
		if (loose_recipient_id != 0)
		{
			loose_recipient_flags = (uint8)((loose_recipient_flags | loose_recipient_is_same) & ~loose_recipient_is_any);
		}
	}

	void clear_loose_recipient()
	{
		loose_recipient_id = 0;
		loose_recipient_flags = 0;
	}

	void mark_loose_at(sint64 time)
	{
		collection_loose_since = time;
		collection_credit_pending = false;
		collection_time = 0;
	}
	sint64 get_loose_since() const { return collection_loose_since; }
	void record_loose_collection(sint64 collected_at, sint64 legacy_loose_since)
	{
		collection_credit_pending = true;
		if (collection_loose_since == 0)
		{
			collection_loose_since = legacy_loose_since;
		}
		collection_time = collected_at;
	}
	void clear_loose_collection() { collection_credit_pending = false; }
	bool get_collection_credit_times(sint64 &loose_since, sint64 &collected_at) const
	{
		loose_since = collection_loose_since;
		collected_at = collection_time;
		return collection_credit_pending;
	}

	bool get_is_mothballed() const { return is_mothballed; }
	void mothball();
	void un_mothball();

	// Allows for repositioning a vehicle for shunting without moving the vehicle as part of its journey.
	void reposition_vehicle(grund_t* gr);

private:
	// Shared implementation of the three overhaul limits. When strictly_over
	// is true a counter must exceed its limit; otherwise it must have reached
	// percentage per cent of its limit.
	bool is_any_overhaul_limit_reached(uint8 percentage, bool strictly_over) const;
};


template<> inline vehicle_t* obj_cast<vehicle_t>(obj_t* const d)
{
	return dynamic_cast<vehicle_t*>(d);
}


sint16 get_friction_of_waytype(waytype_t waytype);

void display_convoy_handle_catg_imgs(scr_coord_val xp, scr_coord_val yp, const convoi_t *cnv, bool draw_background = false);

#endif
