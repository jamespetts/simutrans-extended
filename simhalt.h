/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef SIMHALT_H
#define SIMHALT_H


#include "convoihandle_t.h"
#include "linehandle_t.h"
#include "halthandle_t.h"
#include "simware.h"

#include "obj/simobj.h"
#include "display/simgraph.h"
#include "simtypes.h"
#include "simconst.h"

#include "bauer/goods_manager.h"

#include "descriptor/goods_desc.h"

#include "dataobj/koord.h"

#include "tpl/inthashtable_tpl.h"

#include "tpl/slist_tpl.h"
#include "tpl/vector_tpl.h"
#include "tpl/binary_heap_tpl.h"

#include "tpl/quickstone_hashtable_tpl.h"
#include "tpl/koordhashtable_tpl.h"
#include "tpl/fixed_list_tpl.h"
#include "tpl/binary_heap_tpl.h"
#include "tpl/minivec_tpl.h"

#include <atomic>
#include <string.h>

#define MAX_HALT_COST				13 // Total number of cost items
#define MAX_MONTHS					12 // Max history
//#define MAX_HALT_NON_MONEY_TYPES	8 // number of non money types in HALT's financial statistic
#define HALT_VISITORS               0 // the amount of visitors that getting on and off
#define HALT_COMMUTERS              1 // the amount of commuters that getting on and off
#define HALT_WAITING				2 // the amount of ware waiting
#define HALT_HAPPY					3 // number of happy passengers
#define HALT_UNHAPPY				4 // number of unhappy passengers
#define HALT_NOROUTE				5 // number of no-route passengers
#define HALT_CONVOIS_ARRIVED        6 // number of convois arrived this month
#define HALT_TOO_SLOW               7 // The number of passengers whose estimated journey time exceeds their tolerance.
#define HALT_TOO_WAITING            8 // The number of passengers who waited so long at the station.
#define HALT_MAIL_DELIVERED         9 // amount of delivered mail from here
#define HALT_MAIL_NOROUTE          10 // amount of no-route mail
#define HALT_MAIL_HANDLING_VOLUME  11 // the handling volume of mail
#define HALT_GOODS_HANDLING_VOLUME 12 // the handling volume of goods
 /* NOTE - Standard has HALT_WALKED here as no. 7. In Extended, this is in cities, not stops.*/

// This should be network safe multi-threadedly (this has been considered carefully and tested somewhat,
// although the test was run at a time (March 2017) when there was another known bug, hard to find, causing
// network desyncs when multiple clients connect to a server, so the test is not a perfect proof of being
// network safe)
// It is faster enabled than disabled.
#define ALWAYS_CACHE_SERVICE_INTERVAL

class cbuffer_t;
class grund_t;
class fabrik_t;
class karte_t;
class karte_ptr_t;
class koord3d;
class loadsave_t;
class schedule_t;
class player_t;
class ware_t;
class transferring_cargo_t;

// elements of the lines_loaded vector
struct lines_loaded_t
{
	linehandle_t line;
	bool reversed;
	uint8 current_stop;
	uint8 catg_index;
};

// -------------------------- Haltestelle ----------------------------

/**
 * Haltestellen in Simutrans. Diese Klasse managed das Routing und Verladen
 * von Waren. Eine Haltestelle ist somit auch ein Warenumschlagplatz.
 * @see stadt_t
 * @see fabrik_t
 * @see convoi_t
 */
class haltestelle_t
{
public:
	enum station_flags {
		NOT_ENABLED = 0,
		PAX         = 1 << 0,
		POST        = 1 << 1,
		WARE        = 1 << 2,
	};

	// can be combined with or!
	enum stationtyp {
		invalid         = 0,
		loadingbay      = 1 << 0,
		railstation     = 1 << 1,
		dock            = 1 << 2,
		busstop         = 1 << 3,
		airstop         = 1 << 4,
		monorailstop    = 1 << 5,
		tramstop        = 1 << 6,
		maglevstop      = 1 << 7,
		narrowgaugestop = 1 << 8
	};

private:
	/// List of all halts in the game.
	static vector_tpl<halthandle_t> alle_haltestellen;

	/**
	 * finds a stop by its name
	 */
	static stringhashtable_tpl<halthandle_t, N_BAGS_LARGE> all_names;

	/**
	 * Finds a stop by coordinate.
	 * only used during loading.
	 */
	static inthashtable_tpl<sint32,halthandle_t, N_BAGS_LARGE> *all_koords;

	/**
	 * A list of lines and freight categories that have already been loaded with all available freight at the halt.
	 * Reset each step.
	 */
	static vector_tpl<lines_loaded_t> lines_loaded;

	/*
	 * struct holds new financial history for line
	 */
	sint64 financial_history[MAX_MONTHS][MAX_HALT_COST];

	/**
	 * initialize the financial history
	 */
	void init_financial_history();

	PIXVAL status_color, last_status_color, status_color_freight;
	sint16 last_bar_count;
	vector_tpl<scr_coord_val> last_bar_height; // caches the last height of the station bar for each good type drawn in display_status(). used for dirty tile management
	uint32 capacity[3]; // passenger, mail, goods
	uint8 overcrowded[256/8]; ///< bit field for each goods type (max 256)

	slist_tpl<convoihandle_t> loading_here;
	sint32 last_loading_step;

	// A list of halts within walking distance
	// @author: jamespetts, July 2011
	vector_tpl<halthandle_t> halts_within_walking_distance;

	void add_halt_within_walking_distance(halthandle_t halt);
	void remove_halt_within_walking_distance(halthandle_t halt);

	void check_nearby_halts();

	uint8 control_towers;
	koord init_pos;	// for halt without grounds, created during game initialisation

	/**
	 * Handle for ourselves. Can be used like the 'this' pointer
	 */
	halthandle_t self;

	/*
	 * The time (in 10ths of seconds)
	 * that it takes passengers to walk
	 * through this stop from one
	 * connexion to another. This is
	 * based on the size of the stop.
	 */
	uint32 transfer_time;

	/**
	 * The time (in 10ths of seconds)
	 * that it takes goods to be trans-shipped
	 * inside this stop. This assumes a fixed
	 * rate of 1km/h and is based on the size
	 * of the stop.
	 */
	uint32 transshipment_time;

	/* This is called by the path explorer
	 * when this halt needs to re-route goods.
	 * This cannot be done from within the
	 * path explorer when it is multi-threaded.
	 */
	vector_tpl<uint8> categories_to_refresh_next_step;

	/**
	* This is the list of passengers/mail/goods that
	* have arrived at this stop but are in the process
	* of transferring either to catch the next service,
	* or walking/being carted to their ultimate
	* destination.
	*
	* This is an array of these vectors: one per thread,
	* indexed by thread number.
	*/
	vector_tpl<transferring_cargo_t> *transferring_cargoes;

public:
	const slist_tpl<convoihandle_t> &get_loading_convois() const { return loading_here; }

	// add convoi to loading queue
	void request_loading( convoihandle_t cnv );

	/* recalculates the station bar */
	void recalc_status();

	/**
	 * Handles changes of schedules and the resulting re-routing.
	 */
	static void step_all();

	/**
	 * Resets reconnect_counter.
	 * The next call to step_all() will start complete reconnecting.
	 */
	static void reset_routing();

	/**
	 * Returns an index to a halt at koord k
	 * optionally limit to that owned by player sp
	 * by default create a new halt if none found
	 * Only used during loading.
	 */
	static halthandle_t get_halt_koord_index(koord k);

	/*
	 * this will only return something if this stop belongs to same player or is public, or is a dock (when on water)
	 */
	static halthandle_t get_halt(const koord3d pos, const player_t *player );
	static halthandle_t get_halt_2D(const koord pos, const player_t *player );

//	static slist_tpl<halthandle_t>& get_alle_haltestellen() { return alle_haltestellen; }
	static const vector_tpl<halthandle_t>& get_alle_haltestellen() { return alle_haltestellen; }

	static vector_tpl<lines_loaded_t>& access_lines_loaded() { return lines_loaded; }

	/**
	 * Station factory method. Returns handles instead of pointers.
	 */
	static halthandle_t create(koord pos, player_t *player);

	/**
	 * Station factory method. Returns handles instead of pointers.
	 */
	static halthandle_t create(loadsave_t *file);

	/**
	* removes a ground tile from a station, deletes the building and, if last tile, also the halthandle
	*/
	static bool remove(player_t *player, koord3d pos);

	/**
	 * Station destruction method.
	 */
	static void destroy(halthandle_t);

	/**
	 * destroys all stations
	 */
	static void destroy_all();

	uint32 get_number_of_halts_within_walking_distance() const;

	halthandle_t get_halt_within_walking_distance(uint32 index) const { return halts_within_walking_distance[index]; }

	/**
	 * List of all tiles (grund_t) that belong to this halt.
	 */
	struct tile_t
	{
		tile_t() : grund(NULL), stands(2) {}
		tile_t(grund_t* grund_) : grund(grund_), stands(2) {}

		bool operator ==(const tile_t& o) const { return grund == o.grund; }
		bool operator !=(const tile_t& o) const { return grund != o.grund; }

		grund_t*       grund;
		/**
		 * Stop stand reservations. Bit 0 to bit 3 are the four stands that
		 * get_empty_lane() offers; see the comment there. Reservations are
		 * transient and are not saved.
		 */
		convoihandle_t reservation[4];

		/**
		 * Number of stop stands on this tile: two (one on each side of the
		 * road) for a through stop, four for a terminal. A terminal is a road
		 * stop building with four layouts; the building placement code already
		 * requires a layout count of 4 to stand on a single-direction road.
		 */
		uint8 stands;
	};

	// Data on direct connexions from one station to the next.
	// @author: jamespetts
	struct connexion
	{
		// Times in tenths of minutes
		uint32 journey_time;
		uint32 waiting_time;
		uint32 transfer_time;
		// Extra perceived time caused by comfort weighting, in tenths of
		// minutes. Zero when comfort routing is off or for non-passenger
		// categories.
		uint32 comfort_cost;

		// Convoy only used if line not used
		// (i.e., if the best route involves using a convoy without a line)
		linehandle_t best_line;
		convoihandle_t best_convoy;

		uint16 alternative_seats; // used in overcrowd calculations in fetch_goods, updated by update_alternative_seats

		// Destination halt ID; the key of the sorted connexions_map array.
		// This and alternative_seats fill the final four bytes of the 24-byte
		// record.
		uint16 halt_id;
	};
	bool do_alternative_seats_calculation; //for optimisations purpose

	const slist_tpl<tile_t> &get_tiles() const { return tiles; }

	/**
	 * True if this halt contains a building that replenishes convoys of the
	 * given waytype. The building descriptor must have at least one
	 * Traction Type in its replenishment mask and a matching
	 * get_finance_waytype().
	 */
	bool can_replenish(waytype_t wt) const;

	/**
	 * True if this halt contains a building that replenishes the given
	 * waytype and any of the given Traction Types. traction_types is a bitmask
	 * of vehicle_desc_t::get_traction_type_bit values; zero matches any
	 * replenishment facility of the waytype.
	 */
	bool can_replenish(waytype_t wt, uint16 traction_types) const;

	bool is_within_walking_distance_of(halthandle_t halt) const;

	// Sorted array of direct connexions, keyed by destination halt ID. This
	// replaces the former per-halt hash table: the key lives in
	// connexion::halt_id and lookups are binary searches over a contiguous array.
	class connexions_map
	{
		connexion *entries;
		uint32 count;
		uint32 capacity;

		uint32 find_index(const uint16 halt_id) const
		{
			uint32 low = 0;
			uint32 high = count;
			while (low < high)
			{
				const uint32 mid = (low + high) / 2;
				if (entries[mid].halt_id < halt_id)
				{
					low = mid + 1;
				}
				else
				{
					high = mid;
				}
			}
			return low;
		}

		void grow()
		{
			const uint32 new_capacity = capacity == 0 ? 8 : capacity + (capacity / 2) + 1;
			connexion *new_entries = new connexion[new_capacity];
			for (uint32 i = 0; i < count; ++i)
			{
				new_entries[i] = entries[i];
			}
			delete[] entries;
			entries = new_entries;
			capacity = new_capacity;
		}

	public:
		connexions_map() : entries(NULL), count(0), capacity(0) {}
		~connexions_map() { delete[] entries; }

		connexions_map(const connexions_map &) = delete;
		connexions_map &operator=(const connexions_map &) = delete;

		uint32 get_count() const { return count; }
		bool empty() const { return count == 0; }

		void clear()
		{
			delete[] entries;
			entries = NULL;
			count = 0;
			capacity = 0;
		}

		// Shrink to the exact entry count; called when a rebuilt table is
		// swapped into a halt so that the stored form does not keep the
		// geometric growth capacity.
		void compact()
		{
			if (count == capacity)
			{
				return;
			}
			if (count == 0)
			{
				clear();
				return;
			}
			connexion *new_entries = new connexion[count];
			for (uint32 i = 0; i < count; ++i)
			{
				new_entries[i] = entries[i];
			}
			delete[] entries;
			entries = new_entries;
			capacity = count;
		}

		connexion *get(const halthandle_t halt)
		{
			const uint32 index = find_index(halt.get_id());
			return index < count && entries[index].halt_id == halt.get_id() ? &entries[index] : NULL;
		}

		const connexion *get(const halthandle_t halt) const
		{
			const uint32 index = find_index(halt.get_id());
			return index < count && entries[index].halt_id == halt.get_id() ? &entries[index] : NULL;
		}

		bool put(const halthandle_t halt, const connexion &cnx)
		{
			const uint16 halt_id = halt.get_id();
			const uint32 index = find_index(halt_id);
			if (index < count && entries[index].halt_id == halt_id)
			{
				return false;
			}
			if (count == capacity)
			{
				grow();
			}
			if (index < count)
			{
				memmove(&entries[index + 1], &entries[index], (count - index) * sizeof(connexion));
			}
			entries[index] = cnx;
			entries[index].halt_id = halt_id;
			++count;
			return true;
		}

		connexion *set(const halthandle_t halt, const connexion &cnx)
		{
			const uint16 halt_id = halt.get_id();
			const uint32 index = find_index(halt_id);
			if (count == capacity && (index >= count || entries[index].halt_id != halt_id))
			{
				grow();
			}
			if (index < count && entries[index].halt_id == halt_id)
			{
				entries[index] = cnx;
				entries[index].halt_id = halt_id;
				return &entries[index];
			}
			if (index < count)
			{
				memmove(&entries[index + 1], &entries[index], (count - index) * sizeof(connexion));
			}
			entries[index] = cnx;
			entries[index].halt_id = halt_id;
			++count;
			return &entries[index];
		}

		connexion *begin() { return entries; }
		const connexion *begin() const { return entries; }
		connexion *end() { return entries + count; }
		const connexion *end() const { return entries + count; }
	};

	struct waiting_time_set
	{
		fixed_list_tpl<uint32, 32> times;
		uint8 month;
	};

	typedef inthashtable_tpl<uint32, waiting_time_set, N_BAGS_SMALL> waiting_time_map;

	// Sum and count of elapsed waits measured at the last waiting-time poll
	// for packets whose wait exceeded twice the base mean at this halt. Each
	// aggregate applies to one next-transfer halt, goods category and class.
	// The base mean is returned by get_base_average_waiting_time().
	struct current_waiting_time_aggregate
	{
		uint64 sum;
		uint64 count;
	};

	// Key: x is the next-transfer halt ID; y holds the goods category in its
	// high byte and class in its low byte. koordhash_tpl<id_pair> compares the
	// two uint16 fields separately, so ordering does not overflow.
	typedef koordhashtable_tpl<id_pair, current_waiting_time_aggregate, N_BAGS_SMALL> current_waiting_time_map;

	void add_control_tower() { control_towers ++; }
	void remove_control_tower() { if(control_towers > 0) control_towers --; }

	struct service_frequency_specifier
	{
		// Category
		uint16 x;
		// Halt ID (full 16-bit; truncating it aliases halts 256 IDs apart)
		uint16 y;
	};

	// Service frequencies keyed by (category, destination halt).
	typedef koordhashtable_tpl<service_frequency_specifier, uint32, N_BAGS_SMALL> service_frequency_map;

	bool is_transfer(const uint8 catg, const uint8 g_class, uint8 max_classes) const { return non_identical_schedules[(catg * max_classes) + g_class] > 1u; }
//	bool is_transfer(const uint8 catg) const { return all_links[catg].is_transfer; }

	// Whether or not there are passengers/mail trying to use this station.
	// demand_check = false : Confirm existence of transport history of corresponding category
	bool has_pax_user(const uint8 months, bool demand_check) const;
	bool has_mail_user(const uint8 months, bool demand_check) const;

	bool is_using() const;


	typedef inthashtable_tpl<uint16, sint64, N_BAGS_SMALL> arrival_times_map;
#ifdef MULTI_THREAD
	uint32 get_transferring_cargoes_count() const;
#else
	uint32 get_transferring_cargoes_count() const { return transferring_cargoes->get_count(); }
#endif

private:
	slist_tpl<tile_t> tiles;

	// Table of all direct connexions to this halt, with routing information.
	// One entry per goods type and class.
	// This stores pointers to connexions_map objects to enable quick swapping.
	vector_tpl<vector_tpl<connexions_map*>> connexions;

	/**
	 * For each line/lineless convoy which serves the current halt, this
	 * counter is incremented. Each ware category and class needs a separate counter.
	 * If this counter is more than 1, this halt is a transfer halt.

	 * @author Knightly
	 */
	 //uint8 *non_identical_schedules;

	// Note: this is an offset vector: a single dimensional vector
	// functioning as a two dimensional vector (category, class)
	// using offsets as described here:
	// https://stackoverflow.com/questions/34077816/how-to-properly-work-with-dynamically-allocated-multi-dimensional-arrays-in-c
	// This should be more reliable than an array of pointers and faster than a vector of vectors.
	vector_tpl<uint8> non_identical_schedules;

	// Array with different categories that contains all waiting goods at this stop
	vector_tpl<ware_t> **cargo;

	/**
	 * Liste der angeschlossenen Fabriken
	 */
	slist_tpl<fabrik_t *> fab_list;

	player_t *owner;
	static karte_ptr_t welt;

	/**
	 * What is that for a station (for the image)
	 */
	stationtyp station_type;

	// private helper function for recalc_station_type()
	void add_to_station_type( grund_t *gr );

	/**
	 * Reconnect and reroute if counter different from welt->get_schedule_counter()
	 */
	static uint8 reconnect_counter;

	// since we do partial routing, we remember the last offset
	uint8 last_catg_index;
	uint32 last_goods_index;

	/* station flags (most what enabled) */
	uint16 enables;

	/**
	* 0 = North; 1 = South; 2 = East 3 = West
	* Used for the time interval system
	*/
	sint64 train_last_departed[4];

	/**
	* Used for the time interval system
	*/
	vector_tpl<koord3d> station_signals;

	/**
	* The convoys that are laid over at this stop
	*/
	slist_tpl<convoihandle_t> laid_over;

#ifdef USE_QUOTE
	// for station rating
	//const char * quote_bezeichnung(int quote, convoihandle_t cnv) const;
	const char * quote_bezeichnung(int quote) const;
#endif

	// add the ware to the internal storage, called only internally
	void add_ware_to_halt(ware_t ware, bool from_saved = false);

	// Add cargoes to the waiting list
	void add_to_waiting_list(ware_t ware, sint64 ready_time);

	/**
	* This calculates how long that it will take any given
	* cargo packet to be ready to transfer onwards from
	* this stop.
	*/
	sint64 calc_ready_time(ware_t ware, bool arriving_from_vehicle, koord origin_pos = koord::invalid) const;

	/**
	 * transfers all goods to given station
	 */
	void transfer_goods(halthandle_t halt);

	/**
	* parameter to ease sorting
	* sortierung is local and stores the sortorder for the individual station
	*/
	uint8 sortierung;
	// Written from the passenger/mail generation worker threads (via
	// add_to_waiting_list) as well as the main thread, hence atomic.
	// Never serialised; a pure runtime display/re-sort latch.
	std::atomic<bool> resort_freight_info;

	haltestelle_t(loadsave_t *file);
	haltestelle_t(koord pos, player_t *player);
	~haltestelle_t();

	// Retained waiting-time samples: a fixed 32-entry list per category, class
	// and next-transfer halt. get_average_waiting_time() averages these samples
	// and any current-wait snapshot observations.
	// @author: jamespetts

	vector_tpl<vector_tpl<waiting_time_map*>> waiting_times;

	// Current-wait snapshot as of the last waiting-time poll, keyed by
	// next-transfer halt, goods category and class. It contains only packets
	// whose elapsed wait exceeded twice the base mean for those keys and this
	// halt at that poll. Rebuilt at every poll; not serialised, so it starts
	// empty when a halt is loaded. After loading it remains empty until that
	// halt's next poll: current-snapshot observations are transiently absent,
	// while retained history and any saved path-explorer matrix remain present.
	// This is a deliberate memory and save-format trade-off, not uninterrupted
	// equivalence.
	current_waiting_time_map *current_waiting_times;

	// Mean of retained samples for this halt, next-transfer halt, goods
	// category and class, or the fallback estimate returned by
	// get_fallback_waiting_time() when no samples exist. The current-wait
	// snapshot is deliberately excluded so that current observations cannot
	// affect their own inclusion threshold.
	uint32 get_base_average_waiting_time(halthandle_t halt, uint8 category, uint8 g_class);
	uint32 get_fallback_waiting_time(halthandle_t halt, uint8 category, uint8 g_class);
	void remove_current_waiting_time(uint16 halt_id);

	// Store the service frequencies to all other halts so that this does not need to be
	// recalculated frequently. These are used as proxies for waiting times when no
	// recent (or any) waiting time data are available.
	service_frequency_map service_frequencies;

	// The service frequencies that calc_service_frequency() would return for every
	// destination that a line registered at this halt serves, for every category
	// that the line carries. build_service_frequency_batch() fills this table in one
	// pass over registered_lines at the start of the waiting-times update in
	// new_month(), and new_month() deletes the table at the end of that update, so
	// the table occupies memory only during the update. NULL means that no batch is
	// active. While a batch is active, get_service_frequency() reads
	// service_frequencies first and this table only for a pair that is absent from
	// service_frequencies.
	service_frequency_map *batch_service_frequencies;

	// Folds the interval between the services that one line provides at this halt
	// into an accumulated service frequency. calc_service_frequency() and
	// build_service_frequency_batch() both apply this rule, so their results cannot
	// diverge.
	static uint32 combine_service_frequency(uint32 service_frequency, uint32 timing);

	// Walks one line's schedule once, adds the round-trip timing that
	// calc_service_frequency() uses to timing, appends every distinct halt in the
	// schedule to schedule_halts, and returns the number of times that the line
	// calls at this halt.
	uint32 calc_line_timing(const linehandle_t &line, uint32 &timing, vector_tpl<halthandle_t> &schedule_halts) const;

	// Applies the adjustments that calc_service_frequency() makes to a line's
	// round-trip timing (division by the convoy count and by the number of calls at
	// this halt, the minimum imposed by the schedule spacing setting, and the
	// minimum of 1) and returns the resulting interval between the services of that
	// line at this halt.
	uint32 calc_line_interval(const linehandle_t &line, uint32 timing, uint32 number_of_calls_at_this_stop) const;

	// Fills batch_service_frequencies for this halt.
	void build_service_frequency_batch();

	static const sint64 waiting_multiplication_factor = 3ll;
	static const sint64 waiting_tolerance_ratio = 50ll;

	uint8 check_waiting;

	// Added by : Knightly
	// Purpose	: To store the time at which this halt is created
	//			  This is *not* saved in save games.
	//			  When loading halts from save game, this is set to 0
	sint64 inauguration_time;

	/**
	* Arrival times of convoys bound for this stop, estimated based on
	* convoys' point to point timings, indexed by the convoy's ID
	*/
	arrival_times_map estimated_convoy_arrival_times;
	arrival_times_map estimated_convoy_departure_times;

	/**
	 * Calculates the earliest time in ticks that passengers/mail/goods can arrive
	 * at the given halt in light of the current estimated departure times.
	 */
	sint64 calc_earliest_arrival_time_at(halthandle_t halt, convoihandle_t &convoi, uint8 catg_index, uint8 g_class) const;

	/**
	* This will check the list of transferring cargoes
	* and register at their destination those that
	* are ready to go there.
	*/
	void check_transferring_cargoes();

public:
	/**
	 * Reallocates the per-thread transferring cargo slot array to the given
	 * size. Called during world load, immediately after the parallel
	 * operations value has been adopted (it may exceed the value used when
	 * the halt was constructed). All entries sit in slot 0 at that point
	 * (rdwr merges all slots into slot 0); the implementation moves the
	 * slot-0 vector rather than copying.
	 */
	void resize_transferring_cargoes(sint32 new_slot_count);

	// Added by : Knightly
	void swap_connexions(const uint8 category, const uint8 g_class, haltestelle_t::connexions_map* &cxns)
	{
		// Compact the rebuilt table before it becomes the stored one.
		cxns->compact();

		// swap the connexion tables
		connexions_map *temp = connexions[category][g_class];
		connexions[category][g_class] = cxns;
		cxns = temp;

		// since this swap is equivalent to having the connexions rebuilt
		resort_freight_info = true;
	}

	// Added by : Knightly
	uint8 get_schedule_count(const uint8 category, uint8 g_class, uint8 max_classes) const { return non_identical_schedules[(category * max_classes) + g_class]; }
	void set_schedule_count(const uint8 category, uint8 g_class, uint8 max_classes, const uint8 schedule_count) { non_identical_schedules[(category * max_classes) + g_class] = schedule_count; }

	void reset_connexions(uint8 category, uint8 g_class);

	/**
	* Called every 255 steps
	* will distribute the goods to changed routes (if there are any)
	* returns true upon completion
	*/
	//uint32 reroute_goods();

	// Re-routing goods of a single ware category
	uint32 reroute_goods(uint8 catg);

	/**
	 * getter/setter for sortby
	 */
	uint8 get_sortby() { return sortierung; }
	void set_sortby(uint8 sm) { resort_freight_info =true; sortierung = sm; }

	/**
	 * Calculates a status color for status bars
	 */
	PIXVAL get_status_farbe() const { return status_color; }
	PIXVAL get_status_color(uint8 typ) const;

	/**
	 * Draws some nice colored bars giving some status information
	 */
	void display_status(sint16 xpos, sint16 ypos);

	/**
	 * "Surrounding searches, achievable factories and builds the
	 * factory list." (Google)
	 */
	void verbinde_fabriken();
	void add_factory(fabrik_t* fab);
	void remove_fabriken(fabrik_t *fab);

	void rotate90( const sint16 y_size );

	player_t *get_owner() const {return owner;}
	void set_owner(player_t* value) { owner = value; }

	// Nominal monthly maintenance of the halt's buildings, in thousandths of a
	// Simucent, before the buildings index is applied by the caller.
	sint64 calc_maintenance() const;

	bool make_public_and_join( player_t *player );

	/**
	 * Checks if there is connection for certain freight to the other halt.
	 * @param halt the other halt
	 * @param catg_index freight category index
	 * @return 0 - not connected, 1 - connected, -1 - undecided (call again later...)
	 */
	// TODO: Check whetehr this can be removed entirely
	sint8 is_connected(halthandle_t halt, uint8 catg_index) const;

	const slist_tpl<fabrik_t*>& get_fab_list() const { return fab_list; }

	/**
	 * called regularly to update status and reroute stuff
	 */

	void step();

	/**
	 * Called every month/every 24 game hours
	 */
	void new_month();

	// @author: jamespetts, although much is borrowed from suche_route
	// Returns the journey time of the best possible route from this halt. Time == UINT32_MAX_VALUE when there is no route.
	uint32 find_route(ware_t &ware, const uint32 journey_time = UINT32_MAX_VALUE) const;
	void get_destination_halts_of_ware(ware_t &ware, vector_tpl<halthandle_t>& destination_halts_list) const;
	uint32 find_route(const vector_tpl<halthandle_t>& ziel_list, ware_t & ware, const uint32 journey_time = UINT32_MAX_VALUE, const koord destination_pos = koord::invalid) const;

	inline bool get_pax_enabled()  const { return enables & PAX;  }
	inline bool get_mail_enabled() const { return enables & POST; }
	inline bool get_ware_enabled() const { return enables & WARE; }

	// check, if we accepts this good
	// often called, thus inline ...
	inline bool is_enabled( const goods_desc_t *wtyp ) const {
		return is_enabled(wtyp->get_catg_index());
	}

	// a separate version for checking with goods category index
	inline bool is_enabled( const uint8 catg_index ) const
	{
		if (catg_index == goods_manager_t::INDEX_PAS) {
			return enables&PAX;
		}
		else if(catg_index == goods_manager_t::INDEX_MAIL) {
			return enables&POST;
		}
		return enables&WARE;
	}

	// The stop does not handle any goods. only possible to stop
	bool is_not_enabled() const
	{
		return enables == NOT_ENABLED;
	}

	// for gui purpose
	// Compare convoy/line and halt to determine if it has a matching attribute. If not, loading cannot be executed.
	bool can_serve(linehandle_t line) const;
	bool can_serve(convoihandle_t cnv) const;

	/**
	 * Found route and station uncrowded
	 */
	void add_pax_happy(int n);

	/**
	 * Station in walking distance
	 */
	void add_pax_walked(int n);

	/**
	 * Found no route
	 */
	void add_pax_no_route(int n);

	// count mail no route or delivered
	void add_mail_delivered(int n);
	void add_mail_no_route(int n);

	/**
	 * Station crowded
	 */
	void add_pax_unhappy(int n);

	// The number of passengers for whom the shortest
	// route exceeds their time tolerance.
	// @author: jamespetts
	void add_pax_too_slow(int n);

	// Waiting so long at the station. added 01/2019(EX14.3)
	void add_pax_too_waiting(int n);

	int get_pax_happy()    const { return (int)financial_history[0][HALT_HAPPY]; }
	int get_pax_no_route() const { return (int)financial_history[0][HALT_NOROUTE]; }
	int get_pax_unhappy()  const { return (int)financial_history[0][HALT_UNHAPPY]; }
	int get_pax_too_slow()  const { return (int)financial_history[0][HALT_TOO_SLOW]; }
	int get_pax_too_waiting() const { return (int)financial_history[0][HALT_TOO_WAITING]; }
	int get_mail_delivered()  const { return (int)financial_history[0][HALT_MAIL_DELIVERED]; }
	int get_mail_no_route()   const { return (int)financial_history[0][HALT_MAIL_NOROUTE]; }

	/**
	 * Add tile to list of station tiles.
	 * @param relink_factories if true call verbinde_fabriken, if not true take care of factory connections yourself
	 */
	bool add_grund(grund_t *gb, bool relink_factories = true, bool recalc_nearby_halts = true);
	bool rem_grund(grund_t *gb);

	uint32 get_capacity(uint8 typ) const { return capacity[typ]; }

	// Effective time-based passenger comfort at this halt for a class, in
	// tenths of minutes. The values are derived from the stop and extension
	// buildings and from the current number of waiting passengers.
	uint16 get_maximum_comfortable_wait(uint8 g_class) const;
	uint16 get_maximum_tolerable_wait(uint8 g_class) const;
	// Both values in one pass, for callers that need the pair.
	void get_wait_comfort(uint8 g_class, uint16 &maximum_comfortable_wait, uint16 &maximum_tolerable_wait) const;

	bool existiert_in_welt() const;

	koord get_init_pos() const { return init_pos; }
	koord get_basis_pos() const;
	koord3d get_basis_pos3d() const;

	/**
	 * return the closest square that belongs to this halt
	 */
	koord get_next_pos( koord start, bool square = false ) const;

	// true, if this station is overcrowded for this category
	bool is_overcrowded( const uint8 idx ) const { return (overcrowded[idx/8] & (1<<(idx%8)))!=0; }

	sint64 get_overcrowded_proporion(uint8 typ) const;

	/// @returns total amount of the good waiting at this halt.
	uint32 get_ware_summe(const goods_desc_t *warentyp) const;
	uint32 get_ware_summe(const goods_desc_t *warentyp, uint8 wealth_class, bool chk_only_commuter = false) const;
	uint32 get_ware_summe(const goods_desc_t *warentyp, linehandle_t line, uint8 wealth_class=255) const;

	// Specify the section in the schedule entry to distinguish the direction heading out of the station
	uint32 get_ware_summe_for(const goods_desc_t *warentyp, linehandle_t line, uint8 wealth_class = 255, uint8 entry_start=0, uint8 entry_end=255) const;

	uint32 get_leaving_goods_sum(const goods_desc_t *warentyp, uint8 g_class = 255) const;
	uint32 get_transferring_goods_sum(const goods_desc_t *warentyp, uint8 g_class = 255) const;

	/**
	 * returns total number for a certain position (since more than one factory might connect to a stop)
	 */
	uint32 get_ware_fuer_zielpos(const goods_desc_t *warentyp, const koord zielpos) const;

	/**
	* True if we accept/deliver this kind of good
	*/
	bool gibt_ab(const goods_desc_t *warentyp) const { return cargo[warentyp->get_catg_index()] != NULL; }
	bool accepts_goods_catg(uint8 goods_catg) const  { return cargo[goods_catg] != NULL; }

	/**
	 * retrieves a ware packet for any destination in the list
	 * needed, if the factory in question wants to remove something
	 */
	bool recall_ware( ware_t& w, uint32 menge );

	/**
	 * Fetches goods from this halt. Returns true if other convois on the same line should try loading these goods because this convoi is awaiting spacing, if not preferred, or is overcrowded
	 * Fetches goods from this halt
	 * @param load Output parameter. Goods will be put into this list, the vehicle has to load them.
	 * @param good_category Specifies the kind of good (or compatible goods) we are requesting to fetch from this stop.
	 * @param requested_amount How many units of the cargo we can fetch.
	 */
	bool fetch_goods( slist_tpl<ware_t> &load, const goods_desc_t *good_category, sint32 requested_amount, const schedule_t *schedule, const player_t *player, convoi_t* cnv, bool overcrowd, const uint8 g_class, const bool use_lower_classes, bool& other_classes_available, const bool mixed_load_prohibition, uint8 goods_restriction, const class vehicle_t *loading_vehicle, bool goods_grouping, halthandle_t &wagon_requirement, const schedule_t *cargo_schedule, uint8 cargo_entry, bool cargo_reverse, halthandle_t cargo_start_halt);

	/**
	 * Delivers goods (ware_t) to this halt.
	 * if no route is found, the good will be removed.
	 *
	 * The second version is like the first, but will not recalculate the route
	 * This is used for inital passenger, since they already know a route
	 *
	 * @returns amount of goods
	 */
	void liefere_an(ware_t ware, uint8 walked_between_stations = 0);
	void starte_mit_route(ware_t ware, koord origin_pos);

	/**
	 * Adds a normal cargo packet to this halt's waiting list. This is the
	 * implementation behind halt_x.add_cargo and exists for scenario setup:
	 * the caller supplies the packet's routing and arrival state directly,
	 * including the arrival time, which is preserved. The packet is saved and
	 * loaded with the halt's ordinary cargo.
	 *
	 * The packet is not merged with an existing packet, so repeated calls
	 * create separate packets with their own arrival times.
	 *
	 * A scenario script runs on the server only. This method is not a network
	 * command, so it must not be called while a network client is connected:
	 * the client would not apply the change. halt_x.add_cargo enforces this.
	 *
	 * @param desc goods type; must not be NULL
	 * @param amount quantity in goods units; must be positive
	 * @param ziel ultimate destination halt; must bound and accept the category
	 * @param zwischenziel halt at which the packet must leave its next convoy;
	 *                    if unbound, ziel is used
	 * @param arrival_time tick at which the packet arrived at this halt
	 * @param origin halt at which the journey began; if unbound, this halt is
	 *               used, which books the handling volume at the first carrier
	 * @param zielpos delivery position, normally a factory position; if
	 *                koord::invalid, the destination halt's basis position is
	 *                used
	 * @param g_class passenger or mail class; zero for goods
	 * @returns false if the arguments cannot produce a valid packet
	 */
	bool add_cargo(const goods_desc_t *desc, uint32 amount, halthandle_t ziel, halthandle_t zwischenziel, sint64 arrival_time, halthandle_t origin, koord zielpos, uint8 g_class);

	/**
	 * Discards all waiting and transferring cargo at this halt. Factory transit
	 * statistics are decremented for each discarded packet, as in the halt
	 * destructor, and no revenue or refund is booked. This is the implementation
	 * behind halt_x.clear_cargo and exists for deterministic scenario setup.
	 *
	 * This method is not a network command; the same network restriction as for
	 * add_cargo() applies.
	 */
	void clear_cargo();

	const grund_t *find_matching_position(waytype_t wt) const;

	/**
	 * checks, if there is an unoccupied loading bay for this kind of thing
	 */
	bool find_free_position(const waytype_t w ,convoihandle_t cnv,const obj_t::typ d) const;

	/**
	 * reserves a position (caution: railblocks work differently!
	 */
	bool reserve_position(grund_t *gr,convoihandle_t cnv);

	/**
	 * frees a reserved  position (caution: railblocks work differently!
	 */
	bool unreserve_position(grund_t *gr, convoihandle_t cnv);

	/** true, if this can be reserved
	 */
	bool is_reservable(const grund_t *gr, convoihandle_t cnv) const;

	/**
	 * The stands that a road vehicle may use on this halt tile, as a four-bit
	 * mask, minus the stands that are already taken. Bit 0 to bit 3 are
	 * stands; see the implementation for how the direction and the terminal
	 * stand count select them. Returns zero when the tile is not part of this
	 * halt or has no stand free.
	 */
	uint8 get_empty_lane(const grund_t *gr, convoihandle_t cnv) const;

	/// The number of stands on this halt tile: two for a through stop, four
	/// for a terminal, zero when the tile is not part of this halt.
	uint8 get_stand_count(const grund_t *gr) const;

	/**
	 * return update flag of waiting cargo info.
	 */
	bool get_freight_info();

	/**
	 * Opens an information window for this station.
	 */
	void show_info();
	void show_detail();

	/**
	 * @return the type of a station
	 * (combination of: railstation, loading bay, dock)
	 */
	stationtyp get_station_type() const { return station_type; }
	void recalc_station_type();

	/**
	 * fragt den namen der Haltestelle ab.
	 * Der Name ist der text des ersten Untergrundes der Haltestelle
	 * @return der Name der Haltestelle.
	 */
	const char *get_name() const;

	void set_name(const char *name);

	// create an unique name: better to be called with valid handle, although it will work without
	char* create_name(koord k, char const* typ);

	// Whether a name is already used by a halt. Depot naming uses this to
	// share the namespace with stops.
	static bool is_name_in_use(const char *name) { return name != NULL && all_names.get(name).is_bound(); }

	void rdwr(loadsave_t *file);

	void finish_rd(bool need_recheck_for_walking_distance);

	/**
	 * Called before savegame will be loaded.
	 * Creates all_koords table.
	 */
	static void start_load_game();

	/**
	 * Called after loading of savegame almost finished,
	 * i.e. after finish_rd is finished.
	 * Deletes all_koords table.
	 */
	static void end_load_game();


	/**
	 * called, if a line serves this stop
	 */
	void add_line(linehandle_t line);

	/**
	 * called, if a line removes this stop from it's schedule
	 */
	void remove_line(linehandle_t line);

	/**
	 * list of line ids that serve this stop
	 */
	vector_tpl<linehandle_t> registered_lines;

	/**
	 * Register a lineless convoy which serves this stop
	 */
	void add_convoy(convoihandle_t convoy);

	/**
	 * Unregister a lineless convoy
	 */
	void remove_convoy(convoihandle_t convoy);

	/**
	 * A list of lineless convoys serving this stop
	 */
	vector_tpl<convoihandle_t> registered_convoys;

	// Update and recalculate the cached service intervals
	void update_service_intervals(schedule_t* sch);

#ifdef ALWAYS_CACHE_SERVICE_INTERVAL
	// This is a selective clear of the service intervals:
	// this will clear the service intervals to stops
	// on this schedule only. To clear all service intervals,
	// run service_intervals.clear().
	void clear_service_intervals(schedule_t* sch);
#endif

	/**
	 * It will calculate number of free seats in all other (not cnv) convoys at stop
	 * @author Inkelyad
	 */
	void update_alternative_seats(convoihandle_t cnv);

	/**
	 * book a certain amount into the halt's financial history
	 */
	void book(sint64 amount, int cost_type);

	/**
	 * return a pointer to the financial history
	 */
	sint64* get_finance_history() { return *financial_history; }

	/**
	 * return a specified element from the financial history
	 */
	sint64 get_finance_history(int month, int cost_type) const { return financial_history[month][cost_type]; }

	/* marks a coverage area */
	void mark_unmark_coverage(const bool mark, const bool factories = false) const;

	uint32 get_around_population(uint8 g_class = 255) const;
	uint32 get_around_visitor_demand(uint8 g_class = 255) const;
	uint32 get_around_job_demand(uint8 g_class = 255) const;

	uint32 get_around_visitor_generated() const;
	uint32 get_around_succeeded_visiting() const;
	uint32 get_around_commuter_generated() const;
	uint32 get_around_succeeded_commuting() const;
	// Returns the current number of workers, but overflows are truncated per building.
	uint32 get_around_employee_factor() const;

	uint32 get_around_mail_demand() const;
	uint32 get_around_mail_generated() const;
	uint32 get_around_mail_delivery_succeeded() const;

	// The number of passengers who have tried to use this station.
	sint64 get_potential_passenger_number(uint8 month) const
	{
		sint64 sum=0;
		sum += financial_history[month][HALT_HAPPY];
		sum += financial_history[month][HALT_UNHAPPY];
		sum += financial_history[month][HALT_NOROUTE];
		sum += financial_history[month][HALT_TOO_SLOW];
		sum += financial_history[month][HALT_TOO_WAITING];
		return sum;
	}

	// Getting and setting average waiting times in minutes
	// @author: jamespetts
	uint32 get_average_waiting_time(halthandle_t halt, uint8 category, uint8 g_class);

	void add_waiting_time(uint32 time, halthandle_t halt, uint8 category, uint8 g_class, bool do_not_reset_month = false);

	connexions_map* get_connexions(uint8 catg, uint8 g_class) { return connexions[catg][g_class]; }

	linehandle_t get_preferred_line(halthandle_t transfer, uint8 category, uint8 g_class) const;
	convoihandle_t get_preferred_convoy(halthandle_t transfer, uint8 category, uint8 g_class) const;

	// Added by		: Knightly
	// Adapted from : Jamespetts' code
	// Purpose		: To notify relevant halts to rebuild connexions and to notify all halts to recalculate paths
	// @jamespetts: modified the code to combine with previous method and provide options about partially delayed refreshes for performance.

	static void refresh_routing(const schedule_t *const sched, const minivec_tpl<uint8> &categories, const minivec_tpl<uint8> *passenger_classes, const minivec_tpl<uint8> *mail_classes, const player_t *const player);

	// Added by		: Knightly
	// Adapted from : haltestelle_t::add_connexion()
	// Purpose		: Create goods list of specified goods category if it is not already present
	void prepare_goods_list(uint8 category)
	{
		if (cargo[category] == NULL )
		{
			// indicates that this can route those goods
			cargo[category] = new vector_tpl<ware_t>(0);
		}
	}

	// Addedy by : Knightly
	// Purpose	 : Return the time at which the halt was first created
	sint64 get_inauguration_time() { return inauguration_time; }

	/*
	* deletes factory references so map rotation won't segfault
	*/
	void release_factory_links();

	/**
	 * Get queue position for spacing. It is *not* same as index in 'loading_here'.
	 */
	int get_queue_pos(convoihandle_t cnv) const;

	bool check_access(const player_t* player) const;

	bool has_available_network(const player_t* player, uint8 catg_index=goods_manager_t::INDEX_NONE) const;

	// Check if passed waytype's service is active
	// This is not affected by dummy bus stops intended to increase capacity,
	// so it's a more accurate judgment than checking facilities.
	bool has_waytype_service(waytype_t wt) const;

	bool has_no_control_tower() const;

	/**
	* Get the time that it takes for passengers to transfer within this stop
	* in 1/10ths of minutes.
	*/
	inline uint32 get_transfer_time() const { return transfer_time; }

	/**
	* Get the time that it takes for goods to be transferred within this stop
	* in 1/10ths of minutes.
	*/
	inline uint32 get_transshipment_time() const { return transshipment_time; }

	void set_reroute_goods_next_step(uint8 catg) { categories_to_refresh_next_step.append(catg); }

	/**
	* Calculate the transfer and transshipment time values.
	*/
	void calc_transfer_time();

	/**
	* The average time in 10ths of minutes between convoys to this destination
	*/
	uint32 get_service_frequency(halthandle_t destination, uint8 category) const;

	uint32 calc_service_frequency(halthandle_t destination, uint8 category) const;

	void set_estimated_arrival_time(uint16 convoy_id, sint64 time);
	void set_estimated_departure_time(uint16 convoy_id, sint64 time);

	/**
	* Removes a convoy from the time estimates.
	* Used when deleting a convoy.
	*/
	void clear_estimated_timings(uint16 convoy_id);

	const arrival_times_map& get_estimated_convoy_arrival_times() { return estimated_convoy_arrival_times; }
	const arrival_times_map& get_estimated_convoy_departure_times() { return estimated_convoy_departure_times; }

	private:

	sint32 translate_direction(ribi_t::ribi direction) const
	{
		sint32 dir;
		switch(direction)
		{
		default:
		case ribi_t::north:
			dir = 0;
			break;
		case ribi_t::south:
			dir = 1;
			break;
		case ribi_t::east:
			dir = 2;
			break;
		case ribi_t::west:
			dir = 3;
		};
		return dir;
	}

	public:

	sint64 get_train_last_departed(ribi_t::ribi direction) const { return train_last_departed[translate_direction(direction)]; }
	sint64 get_train_last_departed(uint32 dir) const { return train_last_departed[dir]; }
	void set_train_last_departed(sint64 time, ribi_t::ribi direction) { train_last_departed[translate_direction(direction)] = time; }

	void add_station_signal(koord3d pos) { station_signals.append(pos); }
	void remove_station_signal(koord3d pos) { station_signals.remove(pos); }
	uint32 get_station_signals_count() const { return station_signals.get_count(); }
	koord3d get_station_signal(uint32 value) const { return station_signals[value]; }
	bool is_station_signal_contained(koord3d pos) const { return station_signals.is_contained(pos); }

	void set_all_building_tiles();

	void add_laid_over(convoihandle_t cnv);
	void remove_laid_over(convoihandle_t cnv);
	slist_tpl<convoihandle_t>& get_laid_over() { return laid_over; }

	// Loose stock that has stood at a stop with a matching replenishment
	// facility for the vehicle's replenishment duration becomes fully
	// replenished. The elapsed time is the saved vehicle_t::get_loose_since();
	// the duration is vehicle_t::get_replenishment_duration(). No new saved
	// field is needed. refresh_loose_stock_replenishment() applies the change
	// to the pool; the two predicates expose the same decision to the interface.
	void refresh_loose_stock_replenishment();
	sint64 get_loose_vehicle_replenishment_remaining(const class vehicle_t *v, sint64 now) const;
	bool is_loose_vehicle_replenishment_due(const class vehicle_t *v, sint64 now) const;

	// Load-time pairing: drop stale layover pool entries (unbound handles and
	// convoys that are not in layover at this stop). Layover convoys are
	// re-registered by the caller before this runs. Raw removals only here.
	void validate_laid_over();

	// The loose vehicles stored at this stop: the vehicles of the convoys in the
	// layover pool, which consist orders may draw on. Mothballed vehicles are
	// stored here, too, but are not counted as available.
	uint32 get_loose_vehicle_count();
	void get_loose_vehicles(vector_tpl<class vehicle_t*> &list);

	// Relocate the loose vehicles when this stop is deleted: every vehicle goes
	// to the nearest depot of the right type owned by the vehicle's owner,
	// charged at 1.1x the straight-line distance at the vehicle's per-km running
	// cost; a vehicle with no such depot is sold at its current value. The
	// affected owners are notified.
	void evacuate_loose_vehicles();

	bool can_lay_over() const;

	// for waiting cargo list
	enum ignore_ware_data_t : uint8 {
		ignore_class       = 1<<0, // *by wealth, also ignore trip type
		ignore_goal_stop   = 1<<1, // ziel
		ignore_via_stop    = 1<<2, // zwischenziel
		ignore_origin_stop = 1<<3,
		ignore_destination = 1<<4, // zielpos
		ignore_route       = 1<<5,  // preferred line/convoy
	};

	// check waiting same line/convoy or not
	bool is_same_route(const ware_t &ware, convoihandle_t cnv = convoihandle_t()) const;
	bool is_same_route(const ware_t &ware, linehandle_t line = linehandle_t()) const;

	// helper function for get_ware
	void merge_ware(ware_t ware, slist_tpl<ware_t> &warray, uint8 catg_index, uint8 merge_condition_bits, uint8 ware_state=0);

	// Merge cargo according to conditions and store in warray
	// and returns the total amount of cargo
	// ware_state: 0=waiting cargoes, 1=transferring in, 2=tranferring out
	uint32 get_ware(slist_tpl<ware_t> &warray, uint8 catg_index, uint8 merge_condition_bits, uint8 ware_state=0, linehandle_t line = linehandle_t(), convoihandle_t cnv = convoihandle_t(), uint8 entry_start=0, uint8 entry_end = 0);
};

ENUM_BITSET(haltestelle_t::stationtyp)

#endif
