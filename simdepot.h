/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef SIMDEPOT_H
#define SIMDEPOT_H


#include "tpl/slist_tpl.h"
#include "tpl/vector_tpl.h"
#include "obj/gebaeude.h"
#include "convoihandle_t.h"
#include "simline.h"

class karte_t;
class vehicle_t;
class depot_frame_t;
class vehicle_desc_t;
class gui_convoy_assembler;
class player_t;
class depot_t;
class convoi_t;

enum second_hand_source_t
{
	second_hand_player,
	second_hand_liquidation
};


/**
 * Fill `chain` with the vehicle types that must run together with `desc`, in
 * front-to-rear order, including `desc` itself. A neighbouring type is added
 * only when each type names the other as its sole coupling partner, so the
 * chain is the same whichever of its members is passed in.
 */
void get_compulsory_coupling_chain(const vehicle_desc_t *desc, slist_tpl<const vehicle_desc_t *> &chain);

/**
 * Build the composition a type replacement produces for one Consist. The whole
 * compulsory coupled set that contains `source` is replaced by the whole
 * compulsory coupled set that contains `target`, in front-to-rear order. A set
 * is replaced only when every member is present in the Consist, so a steam
 * locomotive and its tender never replace one another separately. A null
 * `target` removes the source set. When `changed` is not null, it receives
 * whether the recipe differs from the Consist's current composition.
 */
vector_tpl<const vehicle_desc_t *> build_type_replacement_recipe(const convoi_t *cnv,
	const vehicle_desc_t *source, const vehicle_desc_t *target, bool *changed = NULL);

/**
 * Fill `positions` with the indices of the compulsory coupled set that contains
 * the vehicle at `index`, in Consist order. The set is returned only when every
 * member is present as one contiguous run; otherwise `positions` holds only
 * `index`.
 */
void get_compulsory_coupling_positions(const convoi_t *cnv, uint8 index, vector_tpl<uint8> &positions);

/**
 * One vehicle offered for sale by a player. The market owns the vehicle while
 * the listing exists; the vehicle is not in a depot and cannot be used.
 */
class second_hand_listing_t
{
public:
	vehicle_t *vehicle;
	uint32 id;
	uint8 seller_nr;
	sint64 price;
	sint64 initial_price;
	sint64 floor_price;
	sint32 start_month;
	sint32 end_month;
	uint8 source;
	koord3d origin_depot;

	second_hand_listing_t();
};


/**
 * The world-wide market in second-hand vehicles. Listings are part of the
 * synchronised world state and are saved with the world.
 */
class second_hand_market_t
{
	slist_tpl<second_hand_listing_t *> listings;
	uint32 next_id;

public:
	second_hand_market_t();
	~second_hand_market_t();

	void clear();

	const slist_tpl<second_hand_listing_t *> &get_listings() const { return listings; }

	second_hand_listing_t *find_listing(uint32 id) const;

	// Takes ownership of the vehicle and the listing.
	void add_listing(second_hand_listing_t *listing);

	// Removes the listing. The caller keeps ownership of the vehicle when
	// delete_vehicle is false and must remove the vehicle itself.
	void remove_listing(second_hand_listing_t *listing, bool delete_vehicle);

	// Creates and adds a player or liquidation listing.
	second_hand_listing_t *list_vehicle(vehicle_t *vehicle, player_t *seller, sint64 price, const koord3d &origin_depot, uint8 source, sint32 end_month);

	// Fill `result` with the listings that form the compulsory coupled set
	// containing `listing`, in front-to-rear order. Returns false when a type
	// in the set has no listing from the same seller at the same depot;
	// `result` still contains the listings that were found.
	bool get_coupled_listings(const second_hand_listing_t *listing, vector_tpl<second_hand_listing_t *> &result) const;

	// The amount a buyer at `buying_depot` pays for the set returned by
	// get_coupled_listings(): sale prices, delivery costs and return-to-service
	// charges. Sets `complete` to false when the set is incomplete.
	sint64 get_coupled_purchase_cost(const second_hand_listing_t *listing, const koord3d &buying_depot, bool &complete) const;

	// Lists every loose vehicle and every stored Convoy of a player who is in
	// liquidation. Convoys still on the map are listed when they reach a depot.
	void list_player_vehicles(player_t *player);

	// Removes every listing of a player. Used when the player is removed.
	void remove_player_listings(player_t *player, bool delete_vehicles);

	// Moves a player's listings to another player, used when a company is
	// taken over.
	void transfer_player_listings(player_t *from, player_t *to);

	// Re-prices liquidation listings and removes those whose liquidation
	// period has ended.
	void new_month();

	sint32 get_liquidation_end_month(player_t *player) const;
	sint64 get_liquidation_floor(vehicle_t *vehicle, sint64 initial_price) const;

	void rdwr(loadsave_t *file);
};


/**
 * In Depots werden Fahrzeuge gekauft, gewartet, verkauft und gelagert.
 */
class depot_t : public gebaeude_t
{
protected:
	/**
	 * Reworked depot data!
	 *
	 * It can now contain any number of vehicles bought by the user (as before).
	 * And it can hold any number of convois (before only one).
	 * It is possible to have 0 convois in a depot, but an empty one shall be
	 * automatically created, when necessary.
	 * Convois are numbered 0...(n-1).
	 * Vehicles are accessed by type.
	 */
	slist_tpl<vehicle_t *> vehicles;
	slist_tpl<convoihandle_t> convois;
	vector_tpl<convoihandle_t> under_maintenance; // Includes maintenance and overhaul, but not replenishment.
	// Vehicles with a pending maintenance or overhaul job, in queue order. The
	// queue covers vehicles that stay in their Convoy and loose pool vehicles;
	// see vehicle_t::depot_job_state.
	vector_tpl<vehicle_t*> maintenance_queue;
	uint32 next_maintenance_queue_index = 0;
	// Convoys whose own vehicles are released but whose Depot Consist Order
	// cannot yet be satisfied from the pool. They are held in the depot until
	// the order can be assembled.
	vector_tpl<convoihandle_t> awaiting_assembly;
	// Convoys for which the current unsatisfied order has already been reported.
	vector_tpl<convoihandle_t> assembly_reported;

	void rdwr_vehicle(slist_tpl<vehicle_t*> &list, loadsave_t *file);

	static slist_tpl<depot_t *> all_depots;

	char name[128];

public:
	/**
	 * Is this depot suitable for this vehicle?
	 * Must be same waytype, same owner, suitable traction, etc.
	 * @param test_vehicle -- must not be NULL
	 * @param traction_types
	 *   - 0 if we don't want to filter by traction type
	 *   - a bitmask of possible traction types; we need only match one
	 */
	uint16 get_traction_types() const;
	bool is_suitable_for( const vehicle_t * test_vehicle, const uint16 traction_types = 0) const;

	// finds the next/previous depot relative to the current position
	static depot_t *find_depot( koord3d start, const obj_t::typ depot_type, const player_t *player, bool next);

	// finds the depot nearest to start (straight-line distance) that is suitable
	// for the vehicle (same waytype and owner, suitable traction); NULL if none
	static depot_t *find_nearest_depot( koord3d start, const vehicle_t *test_vehicle );

	static const slist_tpl<depot_t *>& get_depot_list() { return all_depots; }

	static unsigned get_max_convoy_length(waytype_t wt);

#ifdef INLINE_OBJ_TYPE
	depot_t(obj_t::typ type, loadsave_t *file);
	depot_t(obj_t::typ type, koord3d pos, player_t *player, const building_tile_desc_t *t);
#else
	depot_t(loadsave_t *file);
	depot_t(koord3d pos, player_t *player, const building_tile_desc_t *t);
#endif
	virtual ~depot_t();

	void call_depot_tool( char tool, convoihandle_t cnv, const char *extra, uint16 livery_scheme_index = 0 );

	virtual simline_t::linetype get_line_type() const = 0;

	void rdwr(loadsave_t *file) OVERRIDE;
	void rdwr_maintenance_queue(loadsave_t* file);

	// text for the tabs is defaulted to the train names
	virtual const char * get_electrics_name() { return "Electrics_tab"; }
	virtual const char * get_passenger_name() { return "Pas_tab"; }
	virtual const char * get_zieher_name() { return "Lokomotive_tab"; }
	virtual const char * get_haenger_name() { return "Waggon_tab"; }
	virtual const char * get_passenger2_name() { return "Pas2_tab"; }

	/**
	 * Access to convoi list.
	 */
	unsigned convoi_count() const { return convois.get_count(); }

	convoihandle_t get_convoi(unsigned int icnv) const { return icnv < convoi_count() ? convois.at(icnv) : convoihandle_t(); }

	convoihandle_t add_convoi(bool local_execution);

	slist_tpl<convoihandle_t> const& get_convoy_list() const { return convois; }

	slist_tpl<convoihandle_t>& access_convoy_list() { return convois; }

	// checks if cnv can be copied by using only stored vehicles and non-obsolete purchased vehicles
	bool check_obsolete_inventory(convoihandle_t cnv);

	/**
	 * copies convoi and its schedule or line
	 */
	convoihandle_t copy_convoi(convoihandle_t old_cnv, bool local_execution);

	/**
	 * Let convoi leave the depot.
	 * If not possible, a message is displayed and the function returns false.
	 * @param local_execution if true, this method creates pop-ups in case of errors
	 */
	bool start_convoi(convoihandle_t cnv, bool local_execution);

	bool start_all_convoys(bool local_execution = false);

	/**
	 * Destroy the convoi and put the vehicles in the vehicles list (sell==false),
	 * or sell all immediately (sell==true).
	 */
	bool disassemble_convoi(convoihandle_t cnv, bool sell);

	/**
	 * Remove the convoi from the depot lists
	 * updating depot gui frame as necessary
	 */
	void remove_convoi( convoihandle_t cnv );

	/**
	 * Remove vehicle from vehicle list and add it to the convoi. Two positions
	 * are possible - in front or at the rear.
	 */
	void append_vehicle(convoihandle_t &cnv, vehicle_t* veh, bool infront, bool local_execution);

	/**
	 * Remove the vehicle at given position from the convoi and put it in the
	 * vehicle list.
	 */
	void remove_vehicle(convoihandle_t cnv, int ipos);
	void remove_vehicles_to_end(convoihandle_t cnv, int ipos);

	/**
	 * Access to vehicles not bound to a convoi. They are not ordered
	 * in any way.
	 */
	unsigned vehicle_count() const { return vehicles.get_count(); }
	slist_tpl<vehicle_t*> & get_vehicle_list() { return vehicles; }

	// Read-only views for the depot stock and maintenance window.
	const vector_tpl<convoihandle_t> & get_under_maintenance() const { return under_maintenance; }
	const vector_tpl<vehicle_t*> & get_maintenance_queue() const { return maintenance_queue; }

	/**
	 * A new vehicle is bought and added to the vehicle list.
	 * The new vehicle in the list is returned.
	 */
	vehicle_t* buy_vehicle(const vehicle_desc_t* info, uint16 livery_scheme_index);

	// This upgrades a vehicle in the convoy to the type specified.
	// @author: jamespetts, February 2010
	void upgrade_vehicle(convoihandle_t cnv, const vehicle_desc_t* vb);

	/**
	 * Sell a vehicle from the vehicle list. A new vehicle that has never been
	 * used, or a refundable second-hand vehicle, is refunded; every other
	 * vehicle is scrapped.
	 */
	void sell_vehicle(vehicle_t* veh);

	/**
	 * The amount the owner receives if the vehicle is disposed of now, and
	 * whether that amount is a refund rather than scrap. A second-hand refund
	 * requires the seller to have a suitable depot to receive the vehicle.
	 */
	sint64 get_disposal_value(vehicle_t *veh, bool &refund);

	/**
	 * True when the vehicle is loose and can be offered for sale now.
	 */
	bool is_vehicle_listable(const vehicle_t *veh) const;

	/**
	 * Fill `group` with the loose vehicles that must be offered for sale
	 * together: `veh` and one matching vehicle for every other type in its
	 * compulsory coupled set, in front-to-rear order. Returns false when a
	 * required vehicle is missing or cannot be listed.
	 */
	bool get_vehicle_group_for_sale(vehicle_t *veh, vector_tpl<vehicle_t *> &group) const;

	/**
	 * Returns the waytype for a certain vehicle; only way to distinguish differnt depots ...
	 */
	virtual waytype_t get_wegtyp() const { return invalid_wt; }

	/**
	 * Parameters to determine layout and behaviour of the depot_frame_t.
	 */
	// loading is true when the Convoy is being restored from a savegame. The
	// player lines are loaded after the Convoys, so the Convoy's line handle
	// must not be dereferenced on that path.
	void convoi_arrived(convoihandle_t cnv, uint16 flags, bool loading = false);

	/**
	 * Opens a new info window for that object.
	 */
	void show_info() OVERRIDE;

	/**
	 * Can object be removed?
	 * @return NULL when OK, otherwise an error message
	 */
	const char * is_deletable(const player_t *player) OVERRIDE;

	/**
	 * identifies the oldest vehicle of a certain type
	 * @return NULL if no vehicle is found
	 */
	vehicle_t* get_oldest_vehicle(const vehicle_desc_t* desc);

	/**
	 * Sets/gets the line that was selected the last time in the depot dialog
	 */
	void set_last_selected_line(const linehandle_t last_line) { last_selected_line=last_line; }
	linehandle_t get_last_selected_line() const { return last_selected_line; }

	/*
	 * Find the oldest/newest vehicle in the depot
	 */
	vehicle_t* find_oldest_newest(const vehicle_desc_t* desc, bool old, vector_tpl<vehicle_t*> *avoid = NULL);

	/*
	 * A vehicle in the Depot Vehicle Pool is ready for Depot Assembly when it
	 * has no unfinished maintenance or overhaul job, its Release Time has
	 * passed and it is not mothballed. This checks only the vehicle's own
	 * state; the overload below adds the Recipient rule.
	 */
	static bool vehicle_is_available_for_depot_assembly(const vehicle_t *v, sint64 now);

	/*
	 * A vehicle in the Depot Vehicle Pool is available to Depot Assembly when
	 * it is ready and its Recipient permits the assembling Convoy. Pass 0 as
	 * the line id when the assembling Convoy has no line, and 0 as the convoy
	 * id for a New Convoy whose id is not yet assigned.
	 */
	static bool vehicle_is_available_for_depot_assembly(const vehicle_t *v, sint64 now, uint16 taker_convoy_id, uint16 taker_line_id);

	// true if already stored here
	bool is_contained(const vehicle_desc_t *info);

	/**
	* new month
	*/
	void new_month();

	/**
	 * Will update all depot_frame_t (new vehicles!)
	 */
	static void update_all_win();

	/**
	 * Update the depot_frame_t.
	 */
	void update_win();

	// Helper function
	inline unsigned get_max_convoi_length() const { return get_max_convoy_length(get_wegtyp()); }

	void add_to_world_list(bool lock = false);

	// Adds a convoy to a depot for maintenance. The per-vehicle queue decides
	// when each vehicle's work starts.
	void register_for_maintenance(convoihandle_t cnv);

	// Puts the convoy at the head of the maintenance queue
	void prioritise_for_maintenance(convoihandle_t cnv);

	// Move to the back of the maintenance queue.
	void depriortise_for_maintenance(convoihandle_t cnv);

	// Add the vehicles of a Convoy that remain in it to the per-vehicle queue.
	// The two lists hold the vehicles whose overhaul or maintenance work has
	// already been applied.
	void queue_convoy_maintenance(convoihandle_t cnv, const vector_tpl<vehicle_t*> &overhauled, const vector_tpl<vehicle_t*> &maintained);

	// Add a loose pool vehicle whose work is due. The caller has already applied
	// the work and passes its duration in ticks.
	void queue_pool_vehicle_maintenance(vehicle_t *v, sint64 duration);

	// Remove a vehicle that is being sold or destroyed from the queue.
	void remove_vehicle_from_maintenance_queue(vehicle_t *v);

	// Clear the jobs of every vehicle of a Convoy that is leaving the depot.
	void clear_convoy_maintenance_jobs(convoihandle_t cnv);

	// True when every vehicle of the Convoy with a depot job has completed it.
	bool convoy_maintenance_complete(convoihandle_t cnv) const;

	// Ticks until the last vehicle of the Convoy is released, or 0 when complete.
	sint64 convoy_maintenance_remaining(convoihandle_t cnv) const;

	// Number of vehicles currently being worked on.
	uint8 count_in_progress_depot_jobs() const;

	// Draw the maintenance queue bar above the depot name in the main view.
	void display_status(sint16 xpos, sint16 ypos) const;

	// Rebuild maintenance_queue from the saved per-vehicle fields after a load.
	void rebuild_maintenance_queue();

	// True when the Convoy must stay in the depot after its work is complete:
	// the line target is met or a manual withdrawal is pending.
	bool should_hold_convoy(convoihandle_t cnv) const;

	// Convert a Convoy to a Held Convoy in INITIAL, advancing past the depot
	// entry and clearing its depot jobs.
	void hold_convoy(convoihandle_t cnv);

	// Attempt Depot Assembly for every Convoy in the depot whose Lead Vehicle
	// is released and whose current depot entry has a non-blank order.
	void try_assemble_depot_orders();
	bool try_assemble_convoy(convoihandle_t cnv);
	// Form a New Convoy from the Depot Vehicle Pool alone. Used when the order
	// excludes the Original Convoy's Lead Vehicle. On success the Original
	// Convoy is held in the depot with its Lead Vehicle.
	bool try_form_new_convoy(convoihandle_t source, const consist_order_t &order, const vector_tpl<vehicle_t*> &available);
	void hold_original_convoy(convoihandle_t source);

	// Re-project the waiting jobs and start any that can start. Call after a
	// duration changes.
	void refresh_depot_queue();

	// Project release times for the waiting jobs and start waiting jobs while
	// the depot has free maintenance places.
	void reproject_depot_jobs();
	void start_depot_jobs();
	void complete_depot_jobs();

	// Add a Convoy-level wait (replacement shunting or in-place upgrade) to the
	// first vehicle job of the Convoy.
	void add_convoy_extra_wait(convoihandle_t cnv, sint64 extra);

	// Load-time pairing: drop stale maintenance-queue entries (unbound, wrong state, wrong depot)
	// and re-queue maintain-state convoys of this depot that the queue is missing. Raw appends only:
	// wait_lock was restored from the save, so register_for_maintenance (capacity multiplier) must not run here.
	void validate_maintenance_queue();

	// For advancing the timing of convoys under maintenance
	sync_result sync_step(uint32 delta_t) OVERRIDE;

	void set_name(const char* value);
	const char* get_name() const OVERRIDE;

	// The building descriptor name, for example "Rail depot (electric)".
	// This is distinct from the depot's own generated or player-set name.
	const char* get_type_name() const;

private:
	linehandle_t last_selected_line;

	// Move a Consist's waiting vehicles to the front or back of the waiting
	// jobs in the per-vehicle maintenance queue and renumber the queue.
	void move_consist_jobs_in_queue(convoihandle_t cnv, bool to_front);

	/**
	 * Used to block new actions from depot frame gui when convois are being added to the depot.
	 * Otherwise lag in multipler results in actions being performed on the wrong convoi.
	 * Only works for a single client making changes in a depot at once. Multiple clients can still result in wrong convois being changed.
	 */
	bool command_pending;

public:
	bool is_command_pending() const { return command_pending; }
	void clear_command_pending() { command_pending = false; }
	void set_command_pending() { command_pending = true; }
};


/**
 * Depots for train vehicles.
 * @see depot_t
 * @see gebaeude_t
 */
class bahndepot_t : public depot_t
{
#ifdef INLINE_OBJ_TYPE
protected:
	bahndepot_t(obj_t::typ type, loadsave_t *file) : depot_t(type, file) {}
	bahndepot_t(obj_t::typ type, koord3d pos,player_t *player, const building_tile_desc_t *t) : depot_t(type, pos, player, t) {}
public:
	bahndepot_t(loadsave_t *file) : depot_t(bahndepot, file) {}
	bahndepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t) : depot_t(bahndepot, pos, player, t) {}
#else
public:
	bahndepot_t(loadsave_t *file) : depot_t(file) {}
	bahndepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t) : depot_t(pos,player,t) {}
#endif

	simline_t::linetype get_line_type() const OVERRIDE { return simline_t::trainline; }

	void rdwr_vehicles(loadsave_t *file) { depot_t::rdwr_vehicle(vehicles,file); }

	waytype_t get_wegtyp() const OVERRIDE {return track_wt;}
#ifdef INLINE_OBJ_TYPE
#else
	virtual ding_t::typ get_typ() const {return bahndepot;}
#endif
	///**
	// * Parameters to determine layout and behaviour of the depot_frame_t.
	// */
	//int get_x_placement() const {return -25; }
	//int get_y_placement() const {return -28; }
	//int get_x_grid() const { return 24; }
	//int get_y_grid() const { return 24; }
	//unsigned get_max_convoi_length() const;

	//virtual const char *get_name() const {return "Bahndepot"; }
};


class tramdepot_t : public bahndepot_t
{
public:
#ifdef INLINE_OBJ_TYPE
	tramdepot_t(loadsave_t *file):bahndepot_t(tramdepot, file) {}
	tramdepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t): bahndepot_t(tramdepot, pos, player, t) {}
#else
	tramdepot_t(loadsave_t *file):bahndepot_t(file) {}
	tramdepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t): bahndepot_t(pos,player,t) {}
#endif

	simline_t::linetype get_line_type() const OVERRIDE { return simline_t::tramline; }

	waytype_t get_wegtyp() const OVERRIDE {return tram_wt;}
#ifdef INLINE_OBJ_TYPE
#else
	obj_t::typ get_typ() const OVERRIDE { return tramdepot; }
#endif
	//const char *get_name() const OVERRIDE {return "Tramdepot"; }
};

class monoraildepot_t : public bahndepot_t
{
public:
#ifdef INLINE_OBJ_TYPE
	monoraildepot_t(loadsave_t *file):bahndepot_t(monoraildepot, file) {}
	monoraildepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t): bahndepot_t(monoraildepot, pos, player, t) {}
#else
	monoraildepot_t(loadsave_t *file):bahndepot_t(file) {}
	monoraildepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t): bahndepot_t(pos,player,t) {}
#endif

	simline_t::linetype get_line_type() const OVERRIDE { return simline_t::monorailline; }

	waytype_t get_wegtyp() const OVERRIDE {return monorail_wt;}
#ifdef INLINE_OBJ_TYPE
#else
	obj_t::typ get_typ() const OVERRIDE { return monoraildepot; }
#endif
	//const char *get_name() const OVERRIDE {return "Monoraildepot"; }
};

class maglevdepot_t : public bahndepot_t
{
public:
#ifdef INLINE_OBJ_TYPE
	maglevdepot_t(loadsave_t *file):bahndepot_t(maglevdepot, file) {}
	maglevdepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t): bahndepot_t(maglevdepot, pos, player, t) {}
#else
	maglevdepot_t(loadsave_t *file):bahndepot_t(file) {}
	maglevdepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t): bahndepot_t(pos,player,t) {}
#endif

	simline_t::linetype get_line_type() const OVERRIDE { return simline_t::maglevline; }

	waytype_t get_wegtyp() const OVERRIDE {return maglev_wt;}
#ifdef INLINE_OBJ_TYPE
#else
	obj_t::typ get_typ() const OVERRIDE { return maglevdepot; }
#endif
	//const char *get_name() const OVERRIDE {return "Maglevdepot"; }
};

class narrowgaugedepot_t : public bahndepot_t
{
public:
#ifdef INLINE_OBJ_TYPE
	narrowgaugedepot_t(loadsave_t *file):bahndepot_t(narrowgaugedepot, file) {}
	narrowgaugedepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t): bahndepot_t(narrowgaugedepot, pos, player, t) {}
#else
	narrowgaugedepot_t(loadsave_t *file):bahndepot_t(file) {}
	narrowgaugedepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t): bahndepot_t(pos,player,t) {}
#endif

	simline_t::linetype get_line_type() const OVERRIDE { return simline_t::narrowgaugeline; }

	waytype_t get_wegtyp() const OVERRIDE {return narrowgauge_wt;}
#ifdef INLINE_OBJ_TYPE
#else
	obj_t::typ get_typ() const OVERRIDE { return narrowgaugedepot; }
#endif
	//virtual const char *get_name() const {return "Narrowgaugedepot"; }
	//const char *get_name() const OVERRIDE {return "Narrowgaugedepot"; }
};

/**
 * Depots for street vehicles
 * @see depot_t
 * @see gebaeude_t
 */
class strassendepot_t : public depot_t
{
public:
#ifdef INLINE_OBJ_TYPE
	strassendepot_t(loadsave_t *file) : depot_t(strassendepot, file) {}
	strassendepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t) : depot_t(strassendepot, pos, player, t) {}
#else
	strassendepot_t(loadsave_t *file) : depot_t(file) {}
	strassendepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t) : depot_t(pos,player,t) {}
#endif

	simline_t::linetype get_line_type() const OVERRIDE { return simline_t::truckline; }

	waytype_t get_wegtyp() const OVERRIDE {return road_wt; }
#ifdef INLINE_OBJ_TYPE
#else
	obj_t::typ get_typ() const OVERRIDE { return strassendepot; }
#endif
	///**
	// * Parameters to determine layout and behaviour of the depot_frame_t.
	// */
	//int get_x_placement() const { return -20; }
	//int get_y_placement() const { return -25; }
	//int get_x_grid() const { return 24; }
	//int get_y_grid() const { return 24; }
	//unsigned get_max_convoi_length() const { return 4; }

	//const char *get_name() const OVERRIDE {return "Strassendepot";}
};


/**
 * Depots for ships
 * @see depot_t
 * @see gebaeude_t
 */
class schiffdepot_t : public depot_t
{
public:
#ifdef INLINE_OBJ_TYPE
	schiffdepot_t(loadsave_t *file) : depot_t(schiffdepot, file) {}
	schiffdepot_t(koord3d pos, player_t *player, const building_tile_desc_t *t) : depot_t(schiffdepot, pos, player, t) {}
#else
	schiffdepot_t(loadsave_t *file) : depot_t(file) {}
	schiffdepot_t(koord3d pos, player_t *player, const building_tile_desc_t *t) : depot_t(pos,player,t) {}
#endif

	simline_t::linetype get_line_type() const OVERRIDE { return simline_t::shipline; }

	waytype_t get_wegtyp() const OVERRIDE {return water_wt; }
#ifdef INLINE_OBJ_TYPE
#else
	obj_t::typ get_typ() const OVERRIDE { return schiffdepot; }
#endif
	///**
	// * Parameters to determine layout and behaviour of the depot_frame_t.
	// */
	//int get_x_placement() const { return -1; }
	//int get_y_placement() const { return -11; }
	//int get_x_grid() const { return 60; }
	//int get_y_grid() const { return 46; }

	//unsigned get_max_convoi_length() const { return 4; }
	//const char *get_name() const OVERRIDE {return "Schiffdepot";}
};


/**
 * Depots for aircrafts
 */
class airdepot_t : public depot_t
{
public:
#ifdef INLINE_OBJ_TYPE
	airdepot_t(loadsave_t *file) : depot_t(airdepot, file) {}
	airdepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t) : depot_t(airdepot, pos, player, t) {}
#else
	airdepot_t(loadsave_t *file) : depot_t(file) {}
	airdepot_t(koord3d pos,player_t *player, const building_tile_desc_t *t) : depot_t(pos,player,t) {}
#endif

	simline_t::linetype get_line_type() const OVERRIDE { return simline_t::airline; }

	waytype_t get_wegtyp() const OVERRIDE { return air_wt; }
	///**
	// * Parameters to determine layout and behaviour of the depot_frame_t.
	// */
	//int get_x_placement() const {return -10; }
	//int get_y_placement() const {return -23; }
	//int get_x_grid() const { return 36; }
	//int get_y_grid() const { return 36; }
	//unsigned get_max_convoi_length() const { return 1; }

#ifdef INLINE_OBJ_TYPE
#else
	obj_t::typ get_typ() const OVERRIDE { return airdepot; }
#endif
	//const char *get_name() const OVERRIDE {return "Hangar";}
};

#endif
