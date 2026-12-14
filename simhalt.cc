/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <algorithm>

#include "path_explorer.h"
#include "simcity.h"
#include "simcolor.h"
#include "simconvoi.h"
#include "simdebug.h"
#include "simdepot.h"
#include "simfab.h"
#include "simhalt.h"
#include "simintr.h"
#include "simline.h"
#include "simmem.h"
#include "simmesg.h"
#include "simplan.h"
#include "player/simplay.h"
#include "player/finance.h"
#include "gui/simwin.h"
#include "simworld.h"
#include "simware.h"
#include "sys/simsys.h"

#include "bauer/hausbauer.h"
#include "bauer/goods_manager.h"

#include "descriptor/goods_desc.h"

#include "boden/boden.h"
#include "boden/grund.h"
#include "boden/wasser.h"
#include "boden/wege/strasse.h"

#include "dataobj/settings.h"
#include "dataobj/schedule.h"
#include "dataobj/loadsave.h"
#include "dataobj/translator.h"
#include "dataobj/environment.h"

#include "obj/gebaeude.h"
#include "obj/label.h"
#include "obj/signal.h"
#include "obj/pier.h"
#include "obj/crossing.h"

#include "gui/halt_info.h"
#include "gui/halt_detail.h"
#include "gui/messagebox.h"
#include "gui/minimap.h"

#include "utils/cbuffer_t.h"
#include "utils/simrandom.h"
#include "utils/simstring.h"

#include "vehicle/pedestrian.h"
#include "vehicle/road_vehicle.h"

#include "descriptor/goods_desc.h"

karte_ptr_t haltestelle_t::welt;

vector_tpl<halthandle_t> haltestelle_t::alle_haltestellen;

stringhashtable_tpl<halthandle_t, N_BAGS_LARGE> haltestelle_t::all_names;

vector_tpl<lines_loaded_t> haltestelle_t::lines_loaded;

// hash table only used during loading
inthashtable_tpl<sint32,halthandle_t,N_BAGS_LARGE> *haltestelle_t::all_koords = NULL;
// since size_x*size_y < 0x1000000, we have just to shift the high bits
#define get_halt_key(k,width) ( ((k).x*(width)+(k).y) /*+ ((k).z << 25)*/ )

//uint8 haltestelle_t::status_step = 0;
uint8 haltestelle_t::reconnect_counter = 0;

// controls the halt iterator in step_all():
static bool restart_halt_iterator = true;

// Key for aggregating current waits: x is the next-transfer halt ID; y holds
// the goods category in its high byte and class in its low byte. The two
// uint16 fields are compared separately by koordhash_tpl<id_pair>::comp, and
// each component subtraction fits in an int.
static id_pair get_current_waiting_time_key(const halthandle_t halt, const uint8 category, const uint8 g_class)
{
	return id_pair(halt.get_id(), ((uint16)category << 8) | (uint16)g_class);
}

void haltestelle_t::step_all()
{
	const uint32 count = alle_haltestellen.get_count();
	if (count)
	{
		const uint32 loops = min(count, 256u);
		static vector_tpl<halthandle_t>::iterator iter;
		for (uint32 i = 0; i < loops; ++i)
		{
			if (restart_halt_iterator || iter == alle_haltestellen.end())
			{
				restart_halt_iterator = false;
				iter = alle_haltestellen.begin();
			}
			(*iter++)->step();
		}
	}
}


static vector_tpl<convoihandle_t>stale_convois;
static vector_tpl<linehandle_t>stale_lines;


void haltestelle_t::start_load_game()
{
	all_koords = new inthashtable_tpl<sint32,halthandle_t,N_BAGS_LARGE>;
}


void haltestelle_t::end_load_game()
{
	delete all_koords;
	all_koords = NULL;
}

/**
 * return an index to a halt; it is only used for old games
 * by default create a new halt if none found
 */
halthandle_t haltestelle_t::get_halt_koord_index(koord k)
{
	if(!welt->is_within_limits(k)) {
		return halthandle_t();
	}
	// check in hashtable
	halthandle_t h;
	const sint32 n = get_halt_key(koord3d(k,-128), welt->get_size().y);
	assert(all_koords);
	h = all_koords->get( n );

	if(  !h.is_bound()  ) {
		// No halts found => create one
		h = haltestelle_t::create(k, NULL );
		all_koords->set( n,  h );
	}
	return h;
}



halthandle_t haltestelle_t::get_halt_2D(const koord pos, const player_t *player )
{
	const planquadrat_t *plan = welt->access(pos);
	if(plan)
	{
		for(  uint8 i=0;  i < plan->get_boden_count();  i++  ) {
			halthandle_t my_halt = plan->get_boden_bei(i)->get_halt();
			if(  my_halt.is_bound()  &&  my_halt->check_access(player)  ) {
				// Stop at first halt found (always prefer ground level)
				return my_halt;
			}
		}
		// no halt? => we do the water check
		if(plan->get_kartenboden()->is_water())
		{
			// may catch bus stops close to water ...
			const uint8 cnt = plan->get_haltlist_count();
			// first check for own stop
			for(uint8 i = 0; i < cnt; i++)
			{
				if(plan->get_haltlist()[i].halt->get_owner() == player)
				{
					const uint8 distance_to_dock = plan->get_haltlist()[i].distance;
					if(distance_to_dock <= 1)
					{
						return plan->get_haltlist()[i].halt;
					}
				}
			}
			// then for other stops to which access is allowed
			// (This is second because it is preferable to dock at one's own
			// port to avoid charges)
			for(uint8 i = 0; i < cnt; i++)
			{
				if(plan->get_haltlist()[i].halt->check_access(player))
				{
					const uint8 distance_to_dock = plan->get_haltlist()[i].distance;
					if(distance_to_dock <= 1)
					{
						return plan->get_haltlist()[i].halt;
					}
				}
			}
			// so: nothing found
		}
	}
	return halthandle_t();
}

/* we allow only for a single stop per grund
 * this will only return something if this stop is accessible by the player passed in the second parameter
 */
halthandle_t haltestelle_t::get_halt(const koord3d pos, const player_t *player )
{
	const grund_t *gr = welt->lookup(pos);
	if(gr)
	{
		weg_t *w = gr->get_weg_nr(0);

		if(!w)
		{
			w = gr->get_weg_nr(1);
		}

		// Stops on public roads, even those belonging to other players, should be able to be used by all players.
		if((gr->get_halt().is_bound() && (gr->get_halt()->check_access(player) || (w && player_t::check_owner(w->get_owner(), player)))) ||
			(w && (w->get_waytype() == road_wt || w->get_waytype() == tram_wt) && (w->get_owner() == NULL || w->get_owner()->is_public_service())))
		{
			return gr->get_halt();
		}
		// no halt? => we do the water check
		if(gr->is_water())
		{
			// may catch bus stops close to water ...
			const planquadrat_t *plan = welt->access(pos.get_2d());
			const uint8 cnt = plan->get_haltlist_count();
			// first check for own stop
			for(uint8 i = 0; i < cnt; i++)
			{

				halthandle_t halt = plan->get_haltlist()[i].halt;
				const uint8 distance_to_dock = plan->get_haltlist()[i].distance;
				if(halt->get_owner() == player && distance_to_dock <= 1 && halt->get_station_type() & dock)
				{
					return halt;
				}
			}
			// then for other stops to which access is allowed
			// (This is second because it is preferable to dock at one's own
			// port to avoid charges)
			for(uint8 i = 0; i < cnt; i++)
			{
				halthandle_t halt = plan->get_haltlist()[i].halt;
				const uint8 distance_to_dock = plan->get_haltlist()[i].distance;
				if(halt->check_access(player) && distance_to_dock <= 1 && halt->get_station_type() & dock)
				{
					return halt;
				}
			}
			// so: nothing found
		}
	}
	return halthandle_t();
}


koord haltestelle_t::get_basis_pos() const
{
	if (tiles.empty()) return koord::invalid;
	//assert(tiles.front().grund->get_pos().get_2d() == init_pos);
	return tiles.front().grund->get_pos().get_2d();
}


koord3d haltestelle_t::get_basis_pos3d() const
{
	if (tiles.empty()) return koord3d::invalid;
	return tiles.front().grund->get_pos();
}


/**
 * Station factory method. Returns handles instead of pointers.
 */
halthandle_t haltestelle_t::create(koord pos, player_t *player)
{
	haltestelle_t * p = new haltestelle_t(pos, player);
	return p->self;
}


/**
 * removes a ground tile from a station
 */
bool haltestelle_t::remove(player_t *player, koord3d pos)
{
	grund_t *bd = welt->lookup(pos);

	// wrong ground?
	if(bd==NULL) {
		dbg->error("haltestelle_t::remove()","illegal ground at %d,%d,%d", pos.x, pos.y, pos.z);
		return false;
	}

	halthandle_t halt = bd->get_halt();
	if(!halt.is_bound()) {
		dbg->error("haltestelle_t::remove()","no halt at %d,%d,%d", pos.x, pos.y, pos.z);
		return false;
	}

DBG_MESSAGE("haltestelle_t::remove()","removing segment from %d,%d,%d", pos.x, pos.y, pos.z);
	// otherwise there will be marked tiles left ...
	if (halt->get_pax_enabled() || halt->get_mail_enabled()) {
		halt->mark_unmark_coverage(false);
	}
	else if (halt->get_ware_enabled()) {
		halt->mark_unmark_coverage(false, true);
	}

	// only try to remove connected buildings, when still in list to avoid infinite loops
	if(  halt->rem_grund(bd)  ) {
		// remove station building?
		gebaeude_t* gb = bd->find<gebaeude_t>();
		if(gb)
		{
			DBG_MESSAGE("haltestelle_t::remove()",  "removing building" );
			if(gb->get_tile()->get_desc()->get_is_control_tower())
			{
				halt->remove_control_tower();
				halt->recalc_status();
			}
			hausbauer_t::remove( player, gb, false );
			parapet_t::unhide_all(pos);
			bd = NULL;	// no need to recalc image
			// removing the building could have destroyed this halt already
			if (!halt.is_bound()){
				return true;
			}
		}
	}

	if(!halt->existiert_in_welt()) {
DBG_DEBUG("haltestelle_t::remove()","remove last");
		// all deleted?
DBG_DEBUG("haltestelle_t::remove()","destroy");
		haltestelle_t::destroy( halt );
	}
	else {
DBG_DEBUG("haltestelle_t::remove()","not last");
		// acceptance and type may have been changed ... (due to post office/dock/railways station deletion)
 		halt->recalc_station_type();
	}

	// if building was removed this is false!
	if(bd) {
		bd->calc_image();
		minimap_t::get_instance()->calc_map_pixel(pos.get_2d());
	}
	return true;
}



/**
 * Station factory method. Returns handles instead of pointers.
 */
halthandle_t haltestelle_t::create(loadsave_t *file)
{
	haltestelle_t *p = new haltestelle_t(file);
	return p->self;
}


/**
 * Station destruction method.
 */
void haltestelle_t::destroy(halthandle_t const halt)
{
	// just play safe: restart iterator at zero ...
	restart_halt_iterator = true;

	// The stop is being deleted: relocate any loose vehicles stored here.
	// Not at world teardown (destroy_all() runs at game end and new world).
	if (!welt->is_destroying())
	{
		halt->evacuate_loose_vehicles();
	}

	halt->get_owner()->book_stop_number(-1);

	delete halt.get_rep();
}


/**
 * Station destruction method.
 * Da destroy() alle_haltestellen modifiziert kann kein Iterator benutzt
 * werden!
 */
void haltestelle_t::destroy_all()
{
	while (!alle_haltestellen.empty()) {
		halthandle_t halt = alle_haltestellen.back();
		destroy(halt);
	}
	delete all_koords;
	all_koords = NULL;
	//status_step = 0;
}


haltestelle_t::haltestelle_t(loadsave_t* file)
{
	// NOTE: This is not called when saving.
	last_loading_step = welt->get_steps();

	const uint8 max_categories = goods_manager_t::get_max_catg_index();
	const uint8 max_classes = max(goods_manager_t::passengers->get_number_of_classes(), goods_manager_t::mail->get_number_of_classes());

	cargo = (vector_tpl<ware_t> **)calloc( max_categories, sizeof(vector_tpl<ware_t> *) );

	non_identical_schedules.set_count(max_categories * max_classes);
	// CHECK: Do we need the below in light of the above? Does the above auto-initialise the values to zero?
	for ( uint8 i = 0; i < (max_categories * max_classes); i++ )
	{
		non_identical_schedules[i] = 0;
	}

	waiting_times.set_count(max_categories);
	for (uint8 i = 0; i < max_categories; i++)
	{
		for (uint j = 0; j < goods_manager_t::get_classes_catg_index(i); j++)
		{
			waiting_times[i].append(new waiting_time_map);
		}
	}

	current_waiting_times = NULL;
	batch_service_frequencies = NULL;

#ifdef MULTI_THREAD
	transferring_cargoes = new vector_tpl<transferring_cargo_t>[max(world()->get_parallel_operations() + 2, env_t::num_threads + 1)];
#else
	transferring_cargoes = new vector_tpl<transferring_cargo_t>[1];
#endif

	connexions.set_count(max_categories);
	for (uint8 i = 0; i < max_categories; i++)
	{
		for (uint j = 0; j < goods_manager_t::get_classes_catg_index(i); j++)
		{
			connexions[i].append(new connexions_map);
		}
	}

	do_alternative_seats_calculation = true;

	status_color = SYSCOL_TEXT_UNUSED;
	last_status_color = color_idx_to_rgb(COL_PURPLE);
	status_color_freight = COL_INACTIVE;
	last_bar_count = 0;

	enables = NOT_ENABLED;

	sortierung = 0; // by_amount
	resort_freight_info = true;

	init_financial_history();
	rdwr(file);

	alle_haltestellen.append(self);
	restart_halt_iterator = true;

	// Added by : Knightly
	inauguration_time = 0;
}


haltestelle_t::haltestelle_t(koord k, player_t* player)
{
	self = halthandle_t(this);
	assert( !alle_haltestellen.is_contained(self) );
	alle_haltestellen.append(self);
	restart_halt_iterator = true;

	//markers[ self.get_id() ] = current_marker;

	last_loading_step = welt->get_steps();

	this->init_pos = k;
	owner = player;

	enables = NOT_ENABLED;

	last_catg_index = 255;	// force total rerouting

	const uint8 max_categories = goods_manager_t::get_max_catg_index();
	const uint8 max_classes = max(goods_manager_t::passengers->get_number_of_classes(), goods_manager_t::mail->get_number_of_classes());

	cargo = (vector_tpl<ware_t> **)calloc( max_categories, sizeof(vector_tpl<ware_t> *) );

	non_identical_schedules.set_count(max_categories * max_classes);
	// CHECK: Do we need the below in light of the above? Does the above auto-initialise the values to zero?
	for ( uint8 i = 0; i < (max_categories * max_classes); i++ )
	{
		non_identical_schedules[i] = 0;
	}


	waiting_times.set_count(max_categories);
	for (uint8 i = 0; i < max_categories; i++)
	{
		for (uint j = 0; j < goods_manager_t::get_classes_catg_index(i); j++)
		{
			waiting_times[i].append(new waiting_time_map);
		}
	}

	current_waiting_times = NULL;
	batch_service_frequencies = NULL;

	// TODO: Allow these to be saved when path explorer saving is introduced
	connexions.set_count(max_categories);
	for (uint8 i = 0; i < max_categories; i++)
	{
		for (uint j = 0; j < goods_manager_t::get_classes_catg_index(i); j++)
		{
			connexions[i].append(new connexions_map);
		}
	}

	do_alternative_seats_calculation = true;

	status_color = SYSCOL_TEXT_UNUSED;
	last_status_color = color_idx_to_rgb(COL_PURPLE);
	status_color_freight = COL_INACTIVE;
	last_bar_count = 0;

	sortierung = 0; // by_amount
	resort_freight_info = true;
	init_financial_history();

	check_waiting = 0;

	check_nearby_halts();

	// Added by : Knightly
	//inauguration_time = dr_time();
	inauguration_time = welt->get_ticks(); // Possibly more network safe than the original (commented out above)

	control_towers = 0;

	transfer_time = 0u;

	for(sint32 i = 0; i < 4; i ++)
	{
		train_last_departed[i] = 0;
	}

#ifdef MULTI_THREAD
	transferring_cargoes = new vector_tpl<transferring_cargo_t>[world()->get_parallel_operations() + 2];
#else
	transferring_cargoes = new vector_tpl<transferring_cargo_t>[1];
#endif
}


void haltestelle_t::resize_transferring_cargoes(sint32 new_slot_count)
{
#ifdef MULTI_THREAD
	assert(new_slot_count >= 2);

	// When this is called (world load, after the parallel-operations value
	// has been adopted), every entry sits in slot 0 — rdwr merged all slots
	// into slot 0 while loading, and no passenger has been processed yet —
	// so we can transfer the slot-0 buffer itself rather than copying any
	// elements, and the other (empty) slots destruct to nothing.
	vector_tpl<transferring_cargo_t>* neu = new vector_tpl<transferring_cargo_t>[new_slot_count];
	swap(neu[0], transferring_cargoes[0]);
	delete[] transferring_cargoes;
	transferring_cargoes = neu;
#else
	(void)new_slot_count;
#endif
}


haltestelle_t::~haltestelle_t()
{
	assert(self.is_bound());

#ifdef MULTI_THREAD
	// Cleanup below removes this halt from other halts' waiting-time maps,
	// which get_average_waiting_time() reads in path-explorer workers. Wait for
	// those workers to finish before any of that data is mutated.
	welt->await_path_explorer();
#endif

	// first: remove halt from all lists
	int i=0;
	while(alle_haltestellen.remove(self)) {
		i++;
	}
	if (i != 1) {
		dbg->error("haltestelle_t::~haltestelle_t()", "handle %i found %i times in haltlist!", self.get_id(), i );
	}

	if(!welt->is_destroying())
	{
		for(auto walking_distance_halt : halts_within_walking_distance)
		{
			if (walking_distance_halt.is_bound())
			{
				walking_distance_halt->remove_halt_within_walking_distance(self);
			}
		}

		// At every other stop which may have waiting times for going here, clean this stop out
		// of that stop's waiting times list
		for (auto current_halt : alle_haltestellen)
		{
			// If it's not bound, or waiting_times isn't initialized, this could crash
			if(current_halt.is_bound() && !current_halt->waiting_times.empty())
			{
				for(uint8 category = 0; category < goods_manager_t::get_max_catg_index(); category++)
				{
					uint8 number_of_classes = goods_manager_t::get_classes_catg_index(category);

					for (uint8 g_class = 0; g_class < number_of_classes; g_class++ )
					{
						current_halt->waiting_times[category][g_class]->remove(self.get_id());
					}
				}
				current_halt->remove_current_waiting_time(self.get_id());
			}
		}
	}

	// free name
	set_name(NULL);

	if(!welt->is_destroying())
	{
		// remove from ground and planquadrat (tile) haltlists
		koord ul(32767,32767);
		koord lr(0,0);
		while(  !tiles.empty()  ) {
			koord pos = tiles.remove_first().grund->get_pos().get_2d();
			planquadrat_t *pl = welt->access_nocheck(pos);
			assert(pl);
			for( uint8 i=0;  i<pl->get_boden_count();  i++  ) {
				pl->get_boden_bei(i)->set_halt( halthandle_t() );
			}
			// bounding box for adjustments
			// bounding box for adjustments
			ul.clip_max(pos);
			lr.clip_min(pos);
		}

		// remove from all haltlists
		uint16 const cov = welt->get_settings().get_station_coverage();
		vector_tpl<fabrik_t*> affected_fab_list;
		ul.x = max(0, ul.x - cov);
		ul.y = max(0, ul.y - cov);
		lr.x = min(welt->get_size().x, lr.x + 1 + cov);
		lr.y = min(welt->get_size().y, lr.y + 1 + cov);
		for(  int y=ul.y;  y<lr.y;  y++  ) {
			for(  int x=ul.x;  x<lr.x;  x++  ) {
				planquadrat_t *plan = welt->access_nocheck(x,y);
				if(plan->get_haltlist_count()>0) {
					plan->remove_from_haltlist(self);
				}
				const grund_t* gr = plan->get_kartenboden();
				// If there's a factory here, add it to the working list
				const gebaeude_t* gb = gr->find<gebaeude_t>();
				if (gb) {
					fabrik_t* fab = gb->get_fabrik();
					if (fab && !affected_fab_list.is_contained(fab) ) {
						affected_fab_list.append(fab);
					}
				}
			}
		}

		// Update nearby factories' lists of connected halts.
		// Must be done AFTER updating the planquadratss
		for(auto fab : affected_fab_list)
		{
			fab->recalc_nearby_halts();
		}
	}

	destroy_win( magic_halt_info + self.get_id() );
	destroy_win( magic_halt_detail + self.get_id() );

	// finally detach handle
	// before it is needed for clearing up the planqudrat and tiles
	self.detach();

	const uint8 max_categories = goods_manager_t::get_max_catg_index();

	for(uint8 i = 0; i < max_categories; i++) {
		if (cargo[i]) {
			for(ware_t const &w : *cargo[i]) {
				fabrik_t::update_transit(w, false);
			}
			delete cargo[i];
			cargo[i] = NULL;
		}
	}
	free(cargo);

	if (!welt->is_destroying())
	{
		for (uint8 i = 0; i < max_categories; i++)
		{
			for (uint8 j = 0; j < goods_manager_t::get_classes_catg_index(i); j++)
			{
				reset_connexions(i, j);
			}

			path_explorer_t::refresh_category(i);
		}
	}

	for(auto waiting_time_vector : waiting_times)
	{
		clear_ptr_vector(waiting_time_vector);
	}

	delete current_waiting_times;
	current_waiting_times = NULL;

	for(auto connexions_vector : connexions)
	{
		clear_ptr_vector(connexions_vector);
	}

	delete[] transferring_cargoes;
}


void haltestelle_t::rotate90( const sint16 y_size )
{
	init_pos.rotate90( y_size );

	// rotate goods destinations
	// iterate over all different categories
	for(uint8 i=0; i<goods_manager_t::get_max_catg_index(); i++) {
		if(cargo[i]) {
			vector_tpl<ware_t>& warray = *cargo[i];
			for (size_t j = warray.get_count(); j-- > 0;) {
				ware_t& ware = warray[j];
				if(ware.menge>0) {
					ware.rotate90(y_size);
				}
				else
				{
					// empty => remove
					warray.remove_at(j);
				}
			}
		}
	}

#ifdef MULTI_THREAD
	const sint32 po = world()->get_parallel_operations() + 2;
#else
	const sint32 po = 1;
#endif

	for (uint32 i = 0; i < po; i++)
	{
		vector_tpl<transferring_cargo_t>& tcarray = transferring_cargoes[i];
		for (size_t j = tcarray.get_count(); j-- > 0;)
		{
			transferring_cargo_t& tc = tcarray[j];
			if (tc.ware.menge>0)
			{
				tc.ware.rotate90(y_size);
			}
			else
			{
				// empty => remove
				tcarray.remove_at(j);
			}
		}
	}

	vector_tpl<koord3d> rotated_station_signals;

	for(auto i : station_signals)
	{
		i.rotate90(y_size);
		rotated_station_signals.append(i);
	}

	station_signals.clear();

	for(auto i : rotated_station_signals)
	{
		station_signals.append(i);
	}

	sint64 temp_last_departed[4];
	// Rotate station signal timings
	for(uint32 i = 0; i < 4; i ++)
	{
		temp_last_departed[i] = train_last_departed[i];
	}

	// Rotation is clockwise.

	// North becomes East
	train_last_departed[2] = temp_last_departed[0];

	// South becomes West
	train_last_departed[3] = temp_last_departed[1];

	// East becomes South
	train_last_departed[1] = temp_last_departed[2];

	// West becomes North
	train_last_departed[0] = temp_last_departed[3];

	// Simworld will update nearby factories' lists of connected halts.
}



const char* haltestelle_t::get_name() const
{
	const char *name = "Unknown";
	if (tiles.empty()) {
		name = "Unnamed";
	}
	else {
		grund_t* bd = welt->lookup(get_basis_pos3d());
		if(bd  &&  bd->get_flag(grund_t::has_text)) {
			name = bd->get_text();
		}
	}
	return name;
}



/**
 * Sets the name. Creates a copy of name.
 */
void haltestelle_t::set_name(const char *new_name)
{
	grund_t *gr = welt->lookup(get_basis_pos3d());
	if(gr) {
		if(gr->get_flag(grund_t::has_text)) {
			halthandle_t h = all_names.remove(gr->get_text());
			if(h!=self) {
				DBG_MESSAGE("haltestelle_t::set_name()","removing name %s already used!",gr->get_text());
			}
		}
		if(!gr->find<label_t>()) {
			gr->set_text( new_name );
			if(new_name  &&  all_names.set(gr->get_text(),self).is_bound() ) {
				DBG_MESSAGE("haltestelle_t::set_name()","name %s already used!",new_name);
			}
		}
		// Knightly : need to update the title text of the associated halt detail and info dialogs, if present
		halt_detail_t *const details_frame = dynamic_cast<halt_detail_t *>( win_get_magic( magic_halt_detail + self.get_id() ) );
		if(  details_frame  ) {
			details_frame->set_name( get_name() );
		}
		halt_info_t *const info_frame = dynamic_cast<halt_info_t *>( win_get_magic( magic_halt_info + self.get_id() ) );
		if(  info_frame  ) {
			info_frame->set_name( get_name() );
		}
	}
}


// returns the number of % in a printf string ....
static int count_printf_param( const char *str )
{
	int count = 0;
	while( *str!=0  ) {
		if(  *str=='%'  ) {
			str++;
			if(  *str!='%'  ) {
				count++;
			}
		}
		str ++;
	}
	return count;
}


// creates stops with unique! names
char* haltestelle_t::create_name(koord const k, char const* const typ)
{
	int const lang = welt->get_settings().get_name_language_id();
	stadt_t *stadt = welt->find_nearest_city(k);
	const char *stop = translator::translate(typ,lang);
	cbuffer_t buf;

	// this fails only, if there are no towns at all!
	if(stadt==NULL) {
		for(  uint32 i=1;  i<65536;  i++  ) {
			// get a default name
			buf.printf( translator::translate("land stop %i %s",lang), i, stop );
			if(  !all_names.get(buf).is_bound()  ) {
				return strdup(buf);
			}
			buf.clear();
		}
		return strdup("Unnamed");
	}

	// now we have a city
	const char *city_name = stadt->get_name();

	sint16 li_gr = stadt->get_linksoben().x - 2;
	sint16 re_gr = stadt->get_rechtsunten().x + 2;
	sint16 ob_gr = stadt->get_linksoben().y - 2;
	sint16 un_gr = stadt->get_rechtsunten().y + 2;

	// The location is anywhere inside the town boundary
	const bool inside = (li_gr < k.x  &&  re_gr > k.x  &&  ob_gr < k.y  &&  un_gr > k.y);

	// The location is a short distance outside the town boundary
	const bool suburb = !inside  &&  (li_gr - 6 < k.x  &&  re_gr + 6 > k.x  &&  ob_gr - 6 < k.y  &&  un_gr + 6 > k.y);

	const koord townhall_pos = stadt->get_townhall_road();
	//const uint16 tiles_to_edge = inside ? max(max(k.x - li_gr, k.y - ob_gr), max(un_gr - k.y, re_gr - k.x)) : 1;
	const uint16 townhall_tiles_to_edge = max(max(townhall_pos.x - li_gr, townhall_pos.y - ob_gr), max(un_gr - townhall_pos.y, re_gr - townhall_pos.x));

	// This location is in the geographical centre of the town
	const bool inner = shortest_distance(k, townhall_pos) < townhall_tiles_to_edge / 2;

	if (!welt->get_settings().get_numbered_stations()) {
		static const koord next_building[24] = {
			koord( 0, -1), // north
			koord( 1,  0), // east
			koord( 0,  1), // south
			koord(-1,  0), // west
			koord( 1, -1), // northeast
			koord( 1,  1), // southeast
			koord(-1,  1), // southwest
			koord(-1, -1), // northwest
			koord( 0, -2), // double nswo
			koord( 2,  0),
			koord( 0,  2),
			koord(-2,  0),
			koord( 1, -2), // all the remaining 3s
			koord( 2, -1),
			koord( 2,  1),
			koord( 1,  2),
			koord(-1,  2),
			koord(-2,  1),
			koord(-2, -1),
			koord(-1, -2),
			koord( 2, -2), // and now all buildings with distance 4
			koord( 2,  2),
			koord(-2,  2),
			koord(-2, -2)
		};

		// standard names:
		// order: factory, attraction, direction, normal name
		// first we try a factory name

		// is there a translation for factory defined?
		const char *fab_base_text = "%s factory %s %s";
		const char *fab_base = translator::translate(fab_base_text,lang);
		if(  fab_base_text != fab_base  ) {
			slist_tpl<fabrik_t *>fabs;
			if (self.is_bound()) {
				// first factories (so with same distance, they have priority)
				int this_distance = 999;
				for(fabrik_t* const f : get_fab_list()) {
					int distance = koord_distance(f->get_pos().get_2d(), k);
					if(  distance < this_distance  ) {
						fabs.insert(f);
						this_distance = distance;
					}
					else {
						fabs.append(f);
					}
				}
			}
			else {
				// since the distance are presorted, we can just append for a good choice ...
				for(  int test=0;  test<24;  test++  ) {
					fabrik_t *fab = fabrik_t::get_fab(k+next_building[test]);
					if(fab  &&  fabs.is_contained(fab)) {
						fabs.append(fab);
					}
				}
			}

			// are there fabs?
			for(fabrik_t* const f : get_fab_list()) {
				// with factories
				buf.printf(fab_base, city_name, f->get_name(), stop);
				if(  !all_names.get(buf).is_bound()  ) {
					return strdup(buf);
				}
				buf.clear();
			}
		}

		// no fabs or all names used up already
		// is there a translation for buildings defined?
		const char *building_base_text = "%s building %s %s";
		const char *building_base = translator::translate(building_base_text,lang);
		if(  building_base_text != building_base  ) {
			// check for other special building (townhall, monument, tourist attraction)
			for (int i=0; i<24; i++) {
				grund_t *gr = welt->lookup_kartenboden( next_building[i] + k);
				if(gr==NULL  ||  gr->get_typ()!=grund_t::fundament) {
					// no building here
					continue;
				}
				// since closes coordinates are tested first, we do not need to not sort this
				const char *building_name = NULL;
				const gebaeude_t* gb = gr->find<gebaeude_t>();
				if(gb==NULL) {
					// field may have foundations but no building
					continue;
				}
				// now we have a building here
				if (gb->is_monument()) {
					building_name = translator::translate(gb->get_name(),lang);
				}
				else if (gb->is_townhall() ||
					gb->get_tile()->get_desc()->get_type() == building_desc_t::attraction_land || // land attraction
					gb->get_tile()->get_desc()->get_type() == building_desc_t::attraction_city) { // town attraction
					building_name = make_single_line_string(translator::translate(gb->get_tile()->get_desc()->get_name(),lang), 2);
				}
				else {
					// normal town house => not suitable for naming
					continue;
				}
				// now we have a name: try it
				buf.printf( building_base, city_name, building_name, stop );
				if(  !all_names.get(buf).is_bound()  ) {
					return strdup(buf);
				}
				buf.clear();
			}
		}

		// If we street name are available, use them
		if (inside || suburb) {
			const vector_tpl<char*>& street_names(translator::get_street_name_list(welt->get_region(k)));
			// make sure we do only ONE random call regardless of how many names are available (to avoid desyncs in network games)
			if (const uint32 count = street_names.get_count()) {
				uint32 idx = simrand(count, "char* haltestelle_t::create_name(koord const k, char const* const typ)");
				static const uint32 some_primes[] = { 19, 31, 109, 199, 409, 571, 631, 829, 1489, 1999, 2341, 2971, 3529, 4621, 4789, 7039, 7669, 8779, 9721 };
				// find prime that does not divide count
				uint32 offset = 1;
				for (uint8 i = 0; i<lengthof(some_primes); i++) {
					if (count % some_primes[i] != 0) {
						offset = some_primes[i];
						break;
					}
				}
				// as count % offset != 0 we are guaranteed to test all street names
				for (uint32 i = 0; i<count; i++) {
					buf.clear();
					if (cbuffer_t::check_and_repair_format_strings("%s %s", street_names[idx])) {
						buf.printf(street_names[idx], city_name, stop);
						if (!all_names.get(buf).is_bound()) {
							return strdup(buf);
						}
					}
					idx = (idx + offset) % count;
				}
				buf.clear();
			}
			else {
				/* the one random call to avoid desyncs */
				simrand(5, "char* haltestelle_t::create_name(koord const k, char const* const typ) dummy");
			}
		}

		// If no street names available

		char numbername[10];
		if(inside)
		{
			if (inner)
			{
				// Names for town centre locations
				strcpy(numbername, "0center");
			}
			else
			{
				// Names for locations inside the towns, but in their periphery
				strcpy(numbername, "0outer");
			}
		}
		else if(suburb)
		{
			// Names for locations just outside towns
			strcpy( numbername, "0suburb" );
		}
		else
		{
			// Names for locations a long way outside towns
			strcpy( numbername, "0extern" );
		}

		const char *dirname = NULL;
		static const char *diagonal_name[4] = { "northwest", "nordost", "southeast", "southwest" };
		static const char *direction_name[4] = { "north", "east", "south", "west" };

		uint8 const rot = welt->get_settings().get_rotation();
		if (k.y < ob_gr  ||  (inside  &&  k.y*3 < (un_gr+ob_gr+ob_gr))  ) {
			if (k.x < li_gr) {
				dirname = diagonal_name[(4 - rot) % 4];
			}
			else if (k.x > re_gr) {
				dirname = diagonal_name[(5 - rot) % 4];
			}
			else {
				dirname = direction_name[(4 - rot) % 4];
			}
		} else if (k.y > un_gr  ||  (inside  &&  k.y*3 > (un_gr+un_gr+ob_gr))  ) {
			if (k.x < li_gr) {
				dirname = diagonal_name[(3 - rot) % 4];
			}
			else if (k.x > re_gr) {
				dirname = diagonal_name[(6 - rot) % 4];
			}
			else {
				dirname = direction_name[(6 - rot) % 4];
			}
		} else {
			if (k.x <= stadt->get_pos().x) {
				dirname = direction_name[(3 - rot) % 4];
			}
			else {
				dirname = direction_name[(5 - rot) % 4];
			}
		}
		dirname = translator::translate(dirname,lang);

		// Try everything to get a unique name
		while(true) {
			// well now try them all from "0..." over "9..." to "A..." to "Z..."
			for(  int i=0;  i<10+26;  i++  ) {
				const int random_base = simrand(10 + 26, "haltestelle_t::create_name()");
				numbername[0] = random_base < 10 ? '0' + random_base : 'A' + random_base - 10;
				const char *base_name = translator::translate(numbername,lang);
				if(base_name==numbername) {
					// not translated ... try next
					continue;
				}
				// allow for names without direction
				uint8 count_s = count_printf_param( base_name );
				if(count_s==3) {
					if (cbuffer_t::check_and_repair_format_strings("%s %s %s", base_name) ) {
						// ok, try this name, if free ...
						buf.printf( base_name, city_name, dirname, stop );
					}
				}
				else {
					if (cbuffer_t::check_and_repair_format_strings("%s %s", base_name) ) {
						// ok, try this name, if free ...
						buf.printf( base_name, city_name, stop );
					}
				}
				if(  buf.len()>0  &&  !all_names.get(buf).is_bound()  ) {
					return strdup(buf);
				}
				buf.clear();
			}
			// here we did not find a suitable name ...
			// ok, no suitable city names, try the outer ones ...
			if(  strcmp(numbername+1,"center")==0  )
			{
				strcpy( numbername, "0outer" );
			}
			// Try suburb names if the outer names cannot be found
			if (strcmp(numbername + 1, "outer") == 0)
			{
				strcpy(numbername, "0suburb");
			}
			// ok, no suitable suburb names, try the external ones (if not inside city) ...
			else if(  strcmp(numbername+1,"suburb")==0  &&  !inside  )
			{
				strcpy( numbername, "0extern" );
			}
			else
			{
				// no suitable unique name found at all ...
				break;
			}
		}
	}



	/* so far we did not found a matching station name
	 * as a last resort, we will try numbered names
	 * (or the user requested this anyway)
	 */

	// strings for intown / outside of town
	const char *base_name = translator::translate( inside ? "%s city %d %s" : "%s land %d %s", lang);

	// finally: is there a stop with this name already?
	for(  uint32 i=1;  i<65536;  i++  ) {
		buf.printf( base_name, city_name, i, stop );
		if(  !all_names.get(buf).is_bound()  ) {
			return strdup(buf);
		}
		buf.clear();
	}

	// emergency measure: But before we should run out of handles anyway ...
	assert(0);
	return strdup("Unnamed");
}

class lines_loaded_compare_t
{
public:
	linehandle_t line;
	bool reversed;
	uint8 current_stop;
	uint8 fracht_index;

	bool operator== (const lines_loaded_compare_t &x) const  { return (line == x.line  &&  reversed == x.reversed  &&  current_stop == x.current_stop   &&  fracht_index == x.fracht_index); }
};

vector_tpl<lines_loaded_compare_t> lines_loaded; // used to skip loading multiple convois on the same line during the same step


// Add convoy to loading
void haltestelle_t::request_loading(convoihandle_t cnv)
{
	if(!loading_here.is_contained(cnv))
	{
		estimated_convoy_arrival_times.remove(cnv.get_id());
		loading_here.append(cnv);
	}
	if(last_loading_step != welt->get_steps())
	{
		last_loading_step = welt->get_steps();
		lines_loaded.clear();

		// now iterate over all convois
		for(slist_tpl<convoihandle_t>::iterator i = loading_here.begin(), end = loading_here.end();  i != end;)
		{
			convoihandle_t const c = *i;
			if (c.is_bound()
				&& (c->is_loading() || c->get_state() == convoi_t::REVERSING || c->get_state() == convoi_t::WAITING_FOR_CLEARANCE)
				&& ((get_halt(c->get_pos(), owner) == self)
					|| (c->get_vehicle(0)->get_waytype() == water_wt
					&& c->is_loading()
					&& get_halt(c->get_schedule()->get_current_entry().pos, owner) == self)))
			{
				++i;

				// now we load into convoi
				c->hat_gehalten(self);
			}
			else
			{
				i = loading_here.erase(i);
			}
		}
	}
}

void haltestelle_t::check_transferring_cargoes()
{
	const sint64 current_time = welt->get_ticks();

#ifdef MULTI_THREAD
	// The array has parallel_operations + 2 slots: slot 0 for the main thread
	// and one per passenger/mail generation worker, numbered 1..po+1.
	const sint32 po = world()->get_parallel_operations() + 2;
#else
	const sint32 po = 1;
#endif

	for (sint32 i = 0; i < po; i++)
	{
		vector_tpl<transferring_cargo_t>& cargoes = transferring_cargoes[i];
		const uint32 count = cargoes.get_count();
		// Drain in a single compaction pass rather than erasing each ready
		// entry: remove-by-value scans and shifts the tail, which is quadratic
		// in the list size and makes the cached-end iterator skip entries.
		// Every entry is visited once here, and survivors keep their order.
		uint32 survivors = 0;
		for (uint32 j = 0; j < count; j++)
		{
			const transferring_cargo_t& tc = cargoes.get_element(j);
			if (tc.ready_time <= current_time)
			{
				if (tc.ware.get_ziel() == self)
				{
					// This is the final destination: register the cargoes
					// at their ultimate end point.
					world()->deposit_ware_at_destination(tc.ware);
				}
				else
				{
					// This is just a transfer - add this to the stop's
					// internal storage for onward travel.
					add_ware_to_halt(tc.ware);
				}
				resort_freight_info = true;
			}
			else
			{
				if (survivors != j)
				{
					cargoes.get_element(survivors) = tc;
				}
				survivors++;
			}
		}
		if (survivors != count)
		{
			cargoes.set_count(survivors);
		}
	}
}




void haltestelle_t::step()
{
	// Knightly : update status
	//   There is no idle state in Extended
	//   as rerouting requests may be sent via
	//   refresh_routing() instead of
	//   karte_t::set_schedule_counter()

	PIXVAL old_status_color = status_color;

	for(auto const catg : categories_to_refresh_next_step)
	{
		reroute_goods(catg);
	}
	categories_to_refresh_next_step.clear();

	check_transferring_cargoes();

	recalc_status();

	if(status_color == color_idx_to_rgb(COL_RED) || old_status_color != status_color)
	{
		// The transfer time needs recalculating if the stop is overcrowded.
		calc_transfer_time();
	}

	// Every 256 steps - check whether passengers/goods have been waiting too long.
	// Will overflow at 255.
	if(++ check_waiting == 0)
	{
		// Rebuild the current-wait snapshot from the packets still waiting at
		// this poll. Clearing it first makes every previous snapshot observation
		// cease contributing before the new observations are calculated.
		if(current_waiting_times != NULL)
		{
			current_waiting_times->clear();
		}

		vector_tpl<ware_t> *warray;
		for(uint16 j = 0; j < goods_manager_t::get_max_catg_index(); j ++)
		{
			warray = cargo[j];
			if(warray == NULL)
			{
				continue;
			}
			for(uint32 i = 0; i < warray->get_count(); i++)
			{
				ware_t &tmp = (*warray)[i];

				// skip empty entries
				if(tmp.menge == 0)
				{
					continue;
				}

				// Check whether these goods/passengers are waiting to go to a factory that has been deleted.
				const grund_t* gr = welt->lookup_kartenboden(tmp.get_zielpos());
				const gebaeude_t* const gb = gr ? gr->get_building() : NULL;
				fabrik_t* const fab = gb ? gb->get_fabrik() : NULL;
				if(!gb || (tmp.is_freight() && !fab))
				{
					// The goods/passengers leave.  We must record the lower "in transit" count on factories.
					fabrik_t::update_transit(tmp, false);
					tmp.menge = 0;

					// No need to record waiting times if the goods are discarded because their destination
					// does not exist.
					continue;
				}

				uint32 waiting_tenths = convoi_t::get_waiting_minutes(welt->get_ticks() - tmp.arrival_time);

				// Checks to see whether the freight has been waiting too long.
				// If so, discard it.

				const bool use_comfort_wait_limit = tmp.is_passenger()
					&& welt->get_settings().comfort_routing
					&& welt->get_settings().waiting_comfort_weighting;

				if(use_comfort_wait_limit || tmp.get_desc()->get_speed_bonus() > 0u)
				{
					// Passengers with comfort routing use the stop's maximum
					// tolerable waiting time. Other goods keep the old
					// speed-bonus rule. Use 32-bit math; it is very easy to
					// overflow 16 bits.
					uint32 max_wait_tenths;
					if (use_comfort_wait_limit)
					{
						max_wait_tenths = get_maximum_tolerable_wait(tmp.get_class());
					}
					else
					{
						const uint32 max_wait = welt->get_settings().get_passenger_max_wait();
						const uint32 max_wait_minutes = max_wait / tmp.get_desc()->get_speed_bonus();
						max_wait_tenths = max_wait_minutes * 10u;
					}

					// Passengers' maximum waiting times were formerly limited to thrice their estimated
					// journey time, but this is no longer so from version 11.14 onwards.

					if(waiting_tenths > max_wait_tenths)
					{
						bool passengers_walked = false;
						// Waiting too long: discard
						if(tmp.is_passenger())
						{
							// Check to see whether they can walk to their ultimate destination or next transfer first.
							const uint16 max_walking_distance = welt->get_settings().get_station_coverage() / 2;
							if(shortest_distance(get_next_pos(tmp.get_zielpos()), tmp.get_zielpos()) <= max_walking_distance)
							{
								// Passengers can walk to their ultimate destination.
								add_to_waiting_list(tmp, calc_ready_time(tmp, false));
								passengers_walked = true;
							}

							uint32 distance_to_transfer = 0;

							if (tmp.get_zwischenziel().is_bound())
							{
								distance_to_transfer = shortest_distance(get_next_pos(tmp.get_zwischenziel()->get_basis_pos()), get_next_pos(tmp.get_zwischenziel()->get_basis_pos()));

								if (distance_to_transfer <= max_walking_distance)
								{
									// Passengers can walk to their next transfer.
									const uint32 walking_time = welt->walking_time_tenths_from_distance(distance_to_transfer);
									pedestrian_t::generate_pedestrians_at(get_basis_pos3d(), tmp.menge, world()->get_seconds_to_ticks(walking_time * 6));
									tmp.set_last_transfer(self);
									tmp.get_zwischenziel()->liefere_an(tmp, 1);
									passengers_walked = true;
								}
							}

							// Passengers - use unhappy graph. Even passengers able to walk to their destination or
							// next transfer are not happy about it if they expected to be able to take a ride there.
							add_pax_too_waiting(tmp.menge);
						}

						// If they are discarded, a refund is due.
						convoihandle_t account_convoy = get_preferred_convoy(tmp.get_zwischenziel(), tmp.get_desc()->get_catg_index(), tmp.get_class());
						if(!passengers_walked && tmp.get_origin().is_bound() && get_owner()->get_finance()->get_account_balance() > 0)
						{
							// Cannot refund unless we know the origin.
							// Also, ought not refund unless the player is solvent.
							// Players ought not be put out of business by refunds, as this makes gameplay too unpredictable,
							// especially in online games, where joining one player's network to another might lead to a large
							// influx of passengers which one of the networks cannot cope with.
							const uint16 distance = shortest_distance(get_basis_pos(), tmp.get_origin()->get_basis_pos());

							if(distance > 0) // No point in calculating refund if passengers/goods are discarded from their origin stop.
							{
								const uint32 distance_meters = (uint32) distance * welt->get_settings().get_meters_per_tile();
								// Refund is approximation: 2x distance at standard rate with no adjustments.
								const sint64 refund_amount = (tmp.menge * tmp.get_desc()->get_refund(distance_meters) + 2048ll) / 4096ll;

								// Find the line the pasenger was *trying to go on* -- make it pay the refund
								linehandle_t account_line = get_preferred_line(tmp.get_zwischenziel(), tmp.get_desc()->get_catg_index(), tmp.get_class());
								if(account_line.is_bound())
								{
									account_line->book(-refund_amount, LINE_PROFIT);
									account_line->book(-refund_amount, LINE_REFUNDS);
									account_line->get_owner()->book_revenue(-refund_amount, get_basis_pos(), simline_t::linetype_to_waytype(account_line->get_linetype()), ATV_REVENUE_PASSENGER);
								}
								else
								{
									if(account_convoy.is_bound())
									{
										account_convoy->book(-refund_amount, convoi_t::CONVOI_PROFIT);
										account_convoy->book(-refund_amount, convoi_t::CONVOI_REFUNDS);
										account_convoy->get_owner()->book_revenue(-refund_amount, get_basis_pos(), account_convoy->front()->get_desc()->get_waytype(), ATV_REVENUE_PASSENGER);
									}
									else
									{
										// no line or convoy found -> charge the stop owner
										owner->book_revenue(-refund_amount, get_basis_pos(), ignore_wt, ATV_REVENUE_PASSENGER);
									}
								}
							}
						}

						// If goods/passengers leave, then they must register a waiting time, or else
						// overcrowded stops would have excessively low waiting times. Because they leave
						// before they have got transport, the waiting time registered must be increased
						// by 4x to reflect an estimate of how long that they would likely have had to
						// have waited to get transport.
						waiting_tenths *= 4;
						linehandle_t account_line = get_preferred_line(tmp.get_zwischenziel(), tmp.get_desc()->get_catg_index(), tmp.get_class());
						const uint16 airport_wait = (account_convoy.is_bound() && account_convoy->front()->get_typ() == obj_t::air_vehicle) ||
							(account_line.is_bound() && account_line->get_convoy(0).is_bound() && account_line->get_convoy(0)->front()->get_typ() == obj_t::air_vehicle) ?
							welt->get_settings().get_min_wait_airport() : 0;
						add_waiting_time(max(airport_wait, waiting_tenths), tmp.get_zwischenziel(), tmp.get_desc()->get_catg_index(), tmp.get_class());

						// The goods/passengers leave.  We must record the lower "in transit" count on factories.
						fabrik_t::update_transit(tmp, false);
						tmp.menge = 0;

						// This packet has been discarded. Its give-up observation
						// has been recorded in retained history if its next transfer
						// is bound. Exclude it from the current-wait snapshot, which
						// describes only packets that are still waiting.
						continue;
					}
				}

				// Include this packet's elapsed wait in the current-wait snapshot
				// only when it exceeds twice the base mean for this halt, its next
				// transfer and its goods category and class. The base mean comes
				// from retained history or get_fallback_waiting_time() and excludes
				// the snapshot, so an observation cannot affect its own threshold.
				if(tmp.get_zwischenziel().is_bound())
				{
					const uint8 catg = tmp.get_desc()->get_catg_index();
					const uint8 g_class = tmp.get_class();
					const uint32 base_waiting_time = get_base_average_waiting_time(tmp.get_zwischenziel(), catg, g_class);
					if((uint64)waiting_tenths > 2ull * base_waiting_time)
					{
						linehandle_t account_line = get_preferred_line(tmp.get_zwischenziel(), catg, g_class);
						convoihandle_t account_convoy = get_preferred_convoy(tmp.get_zwischenziel(), catg, g_class);
						const uint16 airport_wait = (account_convoy.is_bound() && account_convoy->front()->get_typ() == obj_t::air_vehicle) ||
							(account_line.is_bound() && account_line->count_convoys() > 0 && account_line->get_convoy(0).is_bound() && account_line->get_convoy(0)->front()->get_typ() == obj_t::air_vehicle) ?
								welt->get_settings().get_min_wait_airport() : 0;

						if(current_waiting_times == NULL)
						{
							current_waiting_times = new current_waiting_time_map;
						}
						const id_pair key = get_current_waiting_time_key(tmp.get_zwischenziel(), catg, g_class);
						current_waiting_time_aggregate *aggregate = current_waiting_times->access(key);
						if(aggregate == NULL)
						{
							current_waiting_time_aggregate empty_aggregate = {0, 0};
							current_waiting_times->put(key, empty_aggregate);
							aggregate = current_waiting_times->access(key);
						}
						aggregate->sum += max(waiting_tenths, (uint32)airport_wait);
						aggregate->count++;
					}
				}
			}
		}

		// The snapshot is derived state. Reclaim the table when this poll found
		// no packet above the threshold, so inactive halts keep no snapshot data.
		if(current_waiting_times != NULL && current_waiting_times->empty())
		{
			delete current_waiting_times;
			current_waiting_times = NULL;
		}
	}
}

/**
 * Called every month
 */
void haltestelle_t::new_month()
{
	if(  welt->get_active_player()==owner  &&  status_color==color_idx_to_rgb(COL_RED)  ) {
		cbuffer_t buf;
		buf.printf( translator::translate("%s\nis crowded."), get_name() );
		welt->get_message()->add_message(buf, get_basis_pos(),message_t::full, PLAYER_FLAG|owner->get_player_nr(), IMG_EMPTY );
		enables &= (PAX|POST|WARE);
	}

	// If the waiting times have not been updated for too long, gradually re-set them; also increment the timing records.

	// The lookups below ask for the service frequency to each destination of each
	// line registered at this halt. Compute all of those values in one pass over
	// registered_lines instead of letting get_service_frequency() walk all of the
	// schedules for every pair. The values that this pass computes are the same as
	// the values that calc_service_frequency() returns for the pairs, which keeps
	// the results of this update unchanged.
	build_service_frequency_batch();
	for (uint8 category = 0; category < goods_manager_t::get_max_catg_index(); category++)
	{
		uint8 number_of_classes = goods_manager_t::get_classes_catg_index(category);

		for (uint8 g_class = 0; g_class < number_of_classes; g_class++)
		{
			for (auto& iter : *waiting_times[category][g_class])
			{
				// If the waiting time data are stale (more than two months old), gradually flush them.
				// After a month, values of the estimated waiting time are appended to the list of waiting times.
				// This helps gradually to reduce times which were high as a result of a one-off problem,
				// whilst still allowing rarely-travelled connections to have sensible waiting times.
				if (iter.value.month >= 1)
				{
					halthandle_t check_halt;
					check_halt.set_id(iter.key);

					const uint32 service_frequency = get_service_frequency(check_halt, category); // Note that service frequency is currently class agnostic
					convoihandle_t preferred_convoy = get_preferred_convoy(check_halt, category, g_class);
					const uint32 airport_min_wait = preferred_convoy.is_bound() && preferred_convoy->front()->get_typ() == obj_t::air_vehicle ? welt->get_settings().get_min_wait_airport() : 0;
					const uint32 estimated_waiting_time = max(airport_min_wait, service_frequency / 2);

					// Ageing decisions use the base mean: retained samples when
					// present, otherwise the fallback estimate. The current snapshot
					// is excluded so that it cannot alter stale-sample handling.
					const uint32 average_waiting_time = get_base_average_waiting_time(check_halt, category, g_class);

					if (average_waiting_time > max(service_frequency, airport_min_wait))
					{
						iter.value.times.clear();
						iter.value.month = 0;
					}
					else if (iter.value.month > 2)
					{
						const uint32 max_iteration = average_waiting_time > estimated_waiting_time ? min(8, iter.value.month) : 1;
						for (uint32 i = 0; i < max_iteration; i++)
						{
							iter.value.times.add_to_tail(estimated_waiting_time);
						}
					}
				}
				// Update the waiting time timing records.
				// This is how many months that it has been since
				// any waiting time data were actually stored here.
				iter.value.month++;
			}
		}
	}
	delete batch_service_frequencies;
	batch_service_frequencies = NULL;

	check_nearby_halts();

	// roll financial history
	for (int j = 0; j<MAX_HALT_COST; j++) {
		for (int k = MAX_MONTHS-1; k>0; k--) {
			financial_history[k][j] = financial_history[k-1][j];
		}
		financial_history[0][j] = 0;
	}
	// number of waitung should be constant ...
	financial_history[0][HALT_WAITING] = financial_history[1][HALT_WAITING];
}


/**
 * Called after schedule calculation of all stations is finished
 * will distribute the goods to changed routes (if there are any)
 * returns true upon completion
 */
uint32 haltestelle_t::reroute_goods(const uint8 catg)
{
	if(cargo[catg])
	{
		vector_tpl<ware_t> * warray = cargo[catg];
		const uint32 packet_count = warray->get_count();
		vector_tpl<ware_t> * new_warray = new vector_tpl<ware_t>(packet_count);

		// Hajo:
		// Step 1: re-route goods now and then to adapt to changes in
		// world layout, remove all goods which destination was removed from the map
		// prissi;
		// also the empty entries of the array are cleared
		for(int j = packet_count - 1; j  >= 0; j--)
		{
			ware_t & ware = (*warray)[j];

			if(ware.menge == 0)
			{
				continue;
			}

			// If we are within delivery distance of our target factory, go there.
			if(fabrik_t* fab = fabrik_t::get_fab(ware.get_zielpos()))
			{
				// If there's no factory there, wait.
				if ( fab_list.is_contained(fab) )	{
					// If this factory is on our list of connected factories... we're there!

					add_to_waiting_list(ware, calc_ready_time(ware, true));
					continue;
				}
			}

			// check if this good can still reach its destination

			if(find_route(ware) == UINT32_MAX_VALUE)
			{
				// remove invalid destinations
				continue;
			}

			// If the passengers have re-routed so that they now
			// walk to the next transfer, go there immediately.
			if(ware.is_passenger()
			   && ware.get_zwischenziel().is_bound()
			   && is_within_walking_distance_of(ware.get_zwischenziel())
			   && !get_preferred_convoy(ware.get_zwischenziel(), 0, ware.get_class()).is_bound()
			   && !get_preferred_line(ware.get_zwischenziel(), 0, ware.get_class()).is_bound())
			{
				pedestrian_t::generate_pedestrians_at(get_basis_pos3d(), ware.menge, 12000);
				ware.get_zwischenziel()->liefere_an(ware, 1); // start counting walking steps at 1 again
				continue;
			}

			// add to new array
			new_warray->append( ware );
		}

		// delete, if nothing connects here
		if (new_warray->empty())
		{
			uint32 iterations = goods_manager_t::get_classes_catg_index(catg);

			for (uint32 n = 0; n < iterations; n++)
			{
				if (get_connexions(catg, n)->empty())
				{
					// no connections from here => delete
					delete new_warray;
					new_warray = NULL;
					ware_t ware;

					for (uint32 i = 0; i < packet_count; i++)
					{
						ware = warray->get_element(i);
						if (ware.is_freight())
						{
							const grund_t* gr = welt->lookup_kartenboden(ware.get_zielpos());
							if (gr)
							{
								const gebaeude_t* building = gr->get_building();
								const fabrik_t* fab = building ? building->get_fabrik() : NULL;
								if (fab)
								{
									fab->update_transit(ware, false);
								}
							}
						}
					}
				}
			}
		}

		// replace the array
		delete cargo[catg];
		cargo[catg] = new_warray;

		// likely the display must be updated after this
		resort_freight_info = true;

		return packet_count;
	}
	else
	{
		return 0;
	}
}

void haltestelle_t::add_factory(fabrik_t* fab)
{
	fab_list.append_unique(fab);
}

/*
 * Checks for local industries. The industries now
 * take care of adding halts themselves, but this old
 * method from Standard is still needed in some cases,
 * e.g. when a halt is expanded.
 */
void haltestelle_t::verbinde_fabriken()
{
	// Do not do this any longer:
	// this is a residue from when this used to do all of the recalculation.
	//fab_list.clear();

	if (tiles.begin() != tiles.end())
	{
		// then reconnect
		int const cov = welt->get_settings().get_station_coverage_factories();
		koord const coverage(cov, cov);

		// As fabrik_t::get_fab() is very expensive avoid any unnecessary calls.
		// Minimum: once per covered koord:

		// build a 2d map of the halt including covered area:
		const koord& p = tiles.begin()->grund->get_pos().get_2d();
		koord p0 = p - coverage, p1 = p + coverage;
		for(tile_t const& i : tiles) {
			const koord& k = i.grund->get_pos().get_2d();
			koord k0 = k - coverage, k1 = k + coverage;
			if (p0.x > k0.x) p0.x = k0.x;
			if (p0.y > k0.y) p0.y = k0.y;
			if (p1.x < k1.x) p1.x = k1.x;
			if (p1.y < k1.y) p1.y = k1.y;
		}
		koord map_size = p1 - p0 + koord(1, 1);

		int size = map_size.x * map_size.y;
		uint8* halt_map = new uint8[size];
		uint8* ptr = halt_map;
		for (int i = 0; i < size; ++i)
			*ptr++ = 0;

		// set 1 to koords, that are covered by the halt:
		for(tile_t const& i : tiles) {
			const koord& k = i.grund->get_pos().get_2d();
			koord k0 = k - coverage, k1 = k + coverage;
			for (int y = k0.y; y <= k1.y; ++y) {
				uint8* halt_row = &halt_map[map_size.x * (y - p0.y)];
				for (int x = k0.x; x <= k1.x; ++x) {
					halt_row[x - p0.x] = 1;
				}
			}
		}

		// process each covered koord:
		koord k;
		for (k.y = p0.y; k.y <= p1.y; ++k.y) {
			uint8* halt_row = &halt_map[map_size.x * (k.y - p0.y)];
			for (k.x = p0.x; k.x <= p1.x; ++k.x) {
				if (halt_row[k.x - p0.x]) {
					fabrik_t *fab = fabrik_t::get_fab(k);
					if(fab && !fab_list.is_contained(fab))
					{
						// This is slower than the old Standard logic, as
						// the checking for nearby halts has to be done twice,
						// but this is much more rarely used.
						fab->recalc_nearby_halts();

						// The old Standard logic is below
						/*
						// water factories can only connect to docks
						if(  fab->get_desc()->get_placement() != factory_desc_t::Water  ||  (station_type & dock) > 0  ) {
							// do no link to oil rigs via stations ...
							fab_list.insert(fab);
						}*/
					}
				}
			}
		}

		delete [] halt_map;

		// this is 6 times faster than the previous implementation below:
	}
/* was:
	for(auto const i : tiles)
	{
		koord const p = i.grund->get_pos().get_2d();

		for(auto const fab : fabrik_t::sind_da_welche(p - coverage, p + coverage))
		{
			if(!fab_list.is_contained(fab)) {
				// water factories can only connect to docks
				if(  fab->get_desc()->get_placement() != factory_desc_t::Water  ||  (station_type & dock) > 0  ) {
					// do no link to oil rigs via stations ...
					fab_list.insert(fab);
				}
			}
		}
	}
*/
}


/*
 * removes factory to a halt
 */
void haltestelle_t::remove_fabriken(fabrik_t *fab)
{
	fab_list.remove(fab);
}

// TODO: Check whether this can be removed entirely.
// It's 'used' in api_halt.cc
sint8 haltestelle_t::is_connected(halthandle_t halt, uint8 catg_index) const
{
	if (!halt.is_bound()) {
		return 0; // not connected
	}
	connexions_map* linka = connexions[catg_index][goods_manager_t::get_classes_catg_index(catg_index)-1];
	connexions_map* linkb = halt->connexions[catg_index][goods_manager_t::get_classes_catg_index(catg_index)-1];
	if (linka->empty() || linkb->empty()) {
		return 0; // empty connections -> not connected
	}
	return linka->get(halt)  ||  linkb->get(self) ? 1 : 0;
}

uint32 haltestelle_t::get_average_waiting_time(halthandle_t halt, uint8 category, uint8 g_class)
{
	uint64 total_times = 0;
	uint64 total_count = 0;

	if(halt.is_bound())
	{
		waiting_time_set * const wt = waiting_times[category][g_class]->access(halt.get_id());
		if(wt != NULL)
		{
			fixed_list_tpl<uint32, 32> &times = wt->times;
			const uint32 count = times.get_count();
			// We cannot use C++11 ranged for here as the fixed_list_tpl does not support it.
			for(uint32 i = 0; i < count; i ++)
			{
				total_times += times[i];
			}
			total_count += count;
		}

		if(current_waiting_times != NULL)
		{
			const current_waiting_time_aggregate * const aggregate =
				current_waiting_times->access(get_current_waiting_time_key(halt, category, g_class));
			if(aggregate != NULL)
			{
				total_times += aggregate->sum;
				total_count += aggregate->count;
			}
		}
	}

	if(total_count > 0)
	{
		// Count-weighted mean of the retained samples and the snapshot.
		return (uint32)(total_times / total_count);
	}

	return get_fallback_waiting_time(halt, category, g_class);
}

uint32 haltestelle_t::get_base_average_waiting_time(halthandle_t halt, uint8 category, uint8 g_class)
{
	if(halt.is_bound())
	{
		waiting_time_set * const wt = waiting_times[category][g_class]->access(halt.get_id());
		if(wt != NULL)
		{
			fixed_list_tpl<uint32, 32> &times = wt->times;
			const uint32 count = times.get_count();
			if(count > 0)
			{
				uint64 total_times = 0;
				// We cannot use C++11 ranged for here as the fixed_list_tpl does not support it.
				for(uint32 i = 0; i < count; i ++)
				{
					total_times += times[i];
				}
				return (uint32)(total_times / count);
			}
		}
	}

	return get_fallback_waiting_time(halt, category, g_class);
}

uint32 haltestelle_t::get_fallback_waiting_time(halthandle_t halt, uint8 category, uint8 g_class)
{
	// The service frequency is divided by two to get the waiting times
	// because the time that passengers, goods, etc. wait is, on average,
	// half the interval between services, because they do not all arrive
	// just after the previous service has departed.
	uint32 service_frequency = get_service_frequency(halt, category);
	convoihandle_t preferred_convoy = get_preferred_convoy(halt, category, g_class);
	linehandle_t preferred_line = get_preferred_line(halt, category, g_class);
	uint32 airport_min_wait = (preferred_convoy.is_bound() && preferred_convoy->front()->get_typ() == obj_t::air_vehicle)
		|| (preferred_line.is_bound() && !preferred_line->get_convoys().empty() && preferred_line->get_convoy(0).is_bound() && preferred_line->get_convoy(0)->front()->get_typ() == obj_t::air_vehicle) ?
			welt->get_settings().get_min_wait_airport() : 0;
	if (!preferred_convoy.is_bound() && preferred_line.is_bound() && get_station_type() & haltestelle_t::airstop)
	{
		// If we do not know the type of line/convoy from an airport, assume that it will be an air departure unless the contrary is demonstrable.
		// This avoids spuriously low waiting time for air routes.
		airport_min_wait = welt->get_settings().get_min_wait_airport();
	}
	const uint32 estimated_waiting_time = max(airport_min_wait, service_frequency / 2);

#ifdef ALWAYS_CACHE_SERVICE_INTERVAL

	// This is network safe for multi-threading only because
	// the data in service_frequencies are only read by
	// methods called from parts of the code that never run
	// concurrently with the path explorer (being the
	// single-threaded part of the convoy stepping and the
	// (also single threaded) stepping of the halts.
	service_frequency_specifier spec;
	spec.x = category;
	spec.y = halt.get_id();
	service_frequencies.set(spec, service_frequency);
#endif

	return estimated_waiting_time;
}

void haltestelle_t::remove_current_waiting_time(uint16 halt_id)
{
	if(current_waiting_times == NULL)
	{
		return;
	}

	for(current_waiting_time_map::iterator iter = current_waiting_times->begin(); iter != current_waiting_times->end(); )
	{
		if(iter->key.x == halt_id)
		{
			iter = current_waiting_times->erase(iter);
		}
		else
		{
			++iter;
		}
	}

	if(current_waiting_times->empty())
	{
		delete current_waiting_times;
		current_waiting_times = NULL;
	}
}

uint32 haltestelle_t::get_service_frequency(halthandle_t destination, uint8 category) const
{
	// Check whether the value is in the hashtable. If not, calculate it.

	// NOTE: This does not separate by class. This is probably acceptable, as
	// this gives only an estimate, and separating by class would require a new
	// struct for service_frequency_specifier, meaning, in turn, that something other
	// than the koordhashtable would have to be used (a new hashtable class,
	// essentially, the hashing algorithm for which would be hard to write).
	// Since real waiting times will be separated by class, this should not be
	// too much of a difficulty in practice, but might need reviewing if
	// problems be revealed in use.

	service_frequency_specifier spec;
	spec.x = category;
	spec.y = destination.get_id();

	if (service_frequencies.is_contained(spec))
	{
		return service_frequencies.get(spec);
	}

	if (batch_service_frequencies != NULL)
	{
		// A batch pass is active: it holds the value that calc_service_frequency()
		// would return for this pair, so no per-pair calculation or diagnostic is
		// needed here. A pair that the batch does not contain has no registered line
		// that carries the category and serves the destination, for which
		// calc_service_frequency() returns 0.
		return batch_service_frequencies->is_contained(spec) ? batch_service_frequencies->get(spec) : 0;
	}

	if(destination.is_bound()) {
		dbg->message("uint32 haltestelle_t::get_service_frequency(halthandle_t destination, uint8 category) const", "Unknown frequency for %s from %s to %s", translator::translate(goods_manager_t::get_info_catg_index(category)->get_catg_name()), get_name(), destination->get_name());
	} else {
		dbg->warning("uint32 haltestelle_t::get_service_frequency(halthandle_t destination, uint8 category) const", "Tried to calculate frequency for %s from %s to missing halt", translator::translate(goods_manager_t::get_info_catg_index(category)->get_catg_name()), get_name());
	}

	return calc_service_frequency(destination, category);
}

uint32 haltestelle_t::calc_line_timing(const linehandle_t &line, uint32 &timing, vector_tpl<halthandle_t> &schedule_halts) const
{
	timing = 0;
	uint32 number_of_calls_at_this_stop = 0;
	const uint8 schedule_count = line->get_schedule()->get_count();
	koord3d current_halt_pos;
	koord3d next_halt_pos;
	for (uint8 n = 0; n < schedule_count; n++)
	{
		current_halt_pos = line->get_schedule()->entries[n].pos;
		if (n < schedule_count - 2)
		{
			next_halt_pos = line->get_schedule()->entries[n + 1].pos;
		}
		else
		{
			next_halt_pos = line->get_schedule()->entries[0].pos;
		}
		const halthandle_t current_halthandle = haltestelle_t::get_halt(current_halt_pos, owner);
		if (n < schedule_count - 1)
		{
			const uint32 average_time = line->get_average_journey_times().get(id_pair(current_halthandle.get_id(), haltestelle_t::get_halt(next_halt_pos, owner).get_id())).get_average();
			if (average_time != 0 && average_time != UINT32_MAX_VALUE)
			{
				timing += average_time;
			}
			else
			{
				// Fallback to the line's general average speed if a point-to-point average is not available.
				const uint32 distance = shortest_distance(current_halt_pos.get_2d(), next_halt_pos.get_2d());
				const uint32 recorded_average_speed = line->get_finance_history(1, LINE_AVERAGE_SPEED);
				const uint32 average_speed = recorded_average_speed > 0 ? recorded_average_speed : speed_to_kmh(line->get_convoy(0)->get_min_top_speed()) >> 1;
				const uint32 journey_time = welt->travel_time_tenths_from_distance(distance, average_speed);

				timing += journey_time;
			}
		}

		schedule_halts.append_unique(current_halthandle);

		if (current_halthandle == self)
		{
			number_of_calls_at_this_stop++;
		}
	}
	return number_of_calls_at_this_stop;
}

uint32 haltestelle_t::calc_line_interval(const linehandle_t &line, uint32 timing, uint32 number_of_calls_at_this_stop) const
{
	// Divide the round trip time by the number of convoys in the line and by the number of times that it calls at this stop in its schedule.
	timing /= (line->count_convoys() * (number_of_calls_at_this_stop == 0 ? 1 : number_of_calls_at_this_stop));

	if (line->get_schedule()->get_spacing() > 0)
	{
		// Check whether the spacing setting affects things.
		const sint64 spacing_ticks = welt->ticks_per_world_month * 12u / (sint64)line->get_schedule()->get_spacing(); // *12 because spacing is now in twelfths
		uint32 spacing_time = welt->ticks_to_tenths_of_minutes(spacing_ticks);
		timing = max(spacing_time, timing);
	}

	return max(1, timing);
}

uint32 haltestelle_t::combine_service_frequency(uint32 service_frequency, uint32 timing)
{
	if (service_frequency == 0)
	{
		// This is the only time that this has been set so far, so compute for single line timing.
		service_frequency = max(1, timing);
	}
	else
	{
		// There are multiple lines serving this stop, so compute for multiple line timing
		if (service_frequency == timing)
		{
			// Two equally timed lines: halve the service frequency
			service_frequency /= 2;
		}
		else if (service_frequency > timing)
		{
			// The new timing is more frequent than the service interval calculated so far
			uint32 proportion_10 = (service_frequency * 10) / timing; // This is the number of new convoys per old convoy in any given time, * 10
			proportion_10 += 10; // Adding 10 to add back the original convoy: this is now the total number of convoys per service_frequency, * 10
			service_frequency = (service_frequency * 10) / proportion_10;
		}
		else
		{
			// The new timing is less frequent than the service interval calculated so far
			uint32 proportion_10 = (timing * 10) / service_frequency; // This is the number of new convoys per old convoy in any given time, * 10
			proportion_10 += 10; // Adding 10 to add back the original convoy: this is now the total number of convoys per service_frequency, * 10
			service_frequency = (timing * 10) / proportion_10;
		}
	}
	return service_frequency;
}

void haltestelle_t::build_service_frequency_batch()
{
	batch_service_frequencies = new service_frequency_map;

	vector_tpl<halthandle_t> schedule_halts;
	for (uint32 i = 0; i < registered_lines.get_count(); i++)
	{
		const linehandle_t &line = registered_lines[i];
		schedule_halts.clear();
		uint32 timing = 0;
		const uint32 number_of_calls_at_this_stop = calc_line_timing(line, timing, schedule_halts);
		if (schedule_halts.empty())
		{
			// The schedule contains no halt, so no destination receives a contribution
			// from this line and the interval is not needed.
			continue;
		}
		const uint32 interval = calc_line_interval(line, timing, number_of_calls_at_this_stop);
		const minivec_tpl<uint8> &categories = line->get_goods_catg_index();
		// Fold the interval of this line into every (category, halt) pair that it
		// serves, once per halt, in registered_lines order. The result for a pair is
		// therefore the same as the sequence of folds that calc_service_frequency()
		// performs for that pair.
		for (uint32 h = 0; h < schedule_halts.get_count(); h++)
		{
			service_frequency_specifier spec;
			spec.y = schedule_halts[h].get_id();
			for (uint32 c = 0; c < categories.get_count(); c++)
			{
				spec.x = categories[c];
				uint32 * const accumulated = batch_service_frequencies->access(spec);
				if (accumulated == NULL)
				{
					batch_service_frequencies->put(spec, combine_service_frequency(0, interval));
				}
				else
				{
					*accumulated = combine_service_frequency(*accumulated, interval);
				}
			}
		}
	}
}

uint32 haltestelle_t::calc_service_frequency(halthandle_t destination, uint8 category) const
{
	uint32 service_frequency = 0;
	vector_tpl<halthandle_t> schedule_halts;

	for (uint32 i = 0; i < registered_lines.get_count(); i++)
	{
		const linehandle_t &line = registered_lines[i];
		if (!line->get_goods_catg_index().is_contained(category))
		{
			continue;
		}
		schedule_halts.clear();
		uint32 timing = 0;
		const uint32 number_of_calls_at_this_stop = calc_line_timing(line, timing, schedule_halts);
		if (!schedule_halts.is_contained(destination))
		{
			continue;
		}
		service_frequency = combine_service_frequency(service_frequency, calc_line_interval(line, timing, number_of_calls_at_this_stop));
	}

	return service_frequency;
}

linehandle_t haltestelle_t::get_preferred_line(halthandle_t transfer, uint8 category, uint8 g_class) const
{
	if(category >= goods_manager_t::get_max_catg_index() || connexions[category][g_class]->empty() || connexions[category][g_class]->get(transfer) == NULL)
	{
		linehandle_t dummy;
		return dummy;
	}
	linehandle_t best_line = connexions[category][g_class]->get(transfer)->best_line;
	return best_line;
}

convoihandle_t haltestelle_t::get_preferred_convoy(halthandle_t transfer, uint8 category, uint8 g_class) const
{
	if(category >= goods_manager_t::get_max_catg_index() || connexions[category][g_class]->empty() || connexions[category][g_class]->get(transfer) == NULL)
	{
		convoihandle_t dummy;
		return dummy;
	}
	convoihandle_t best_convoy = connexions[category][g_class]->get(transfer)->best_convoy;
	return best_convoy;
}

void haltestelle_t::reset_connexions(uint8 category, uint8 g_class)
{
	connexions[category][g_class]->clear();
}

// Added by		: Knightly
// Adapted from : Jamespetts' code
// Purpose		: To notify relevant halts to rebuild connexions
// @jamespetts: modified the code to combine with previous method and provide options about partially delayed refreshes for performance.
void haltestelle_t::refresh_routing(const schedule_t *const sched, const minivec_tpl<uint8> &categories, const minivec_tpl<uint8> *passenger_classes, const minivec_tpl<uint8> *mail_classes, const player_t *const player)
{
	halthandle_t tmp_halt;

	if(sched && player)
	{
		if (sched->has_consist_orders())
		{
			for (uint8 i = 0; i < goods_manager_t::get_max_catg_index(); i++)
			{
				if (sched->carries_catg(i))
				{
					path_explorer_t::refresh_category(i);
				}
			}
		}
		else
		{
			const uint8 catg_count = categories.get_count();

			for (uint8 i = 0; i < catg_count; i++)
			{
				path_explorer_t::refresh_category(categories[i]);
			}

			if ((passenger_classes != NULL) && categories.is_contained(goods_manager_t::INDEX_PAS))
			{
				// These minivecs should only have anything in them if their respective categories have not been refreshed entirely.
				for (auto const g_class : *passenger_classes)
				{
					path_explorer_t::refresh_class_category(goods_manager_t::INDEX_PAS, g_class);
				}
			}

			if ((mail_classes != NULL) && categories.is_contained(goods_manager_t::INDEX_MAIL))
			{
				// These minivecs should only have anything in them if their respective categories have not been refreshed entirely.
				for (auto const g_class : *mail_classes)
				{
					path_explorer_t::refresh_class_category(goods_manager_t::INDEX_MAIL, g_class);
				}
			}
		}
	}
	else
	{
		dbg->error("convoi_t::refresh_routing()", "Schedule or player is NULL");
	}
}

void haltestelle_t::get_destination_halts_of_ware(ware_t &ware, vector_tpl<halthandle_t>& destination_halts_list) const
{
	const goods_desc_t * warentyp = ware.get_desc();

	if(ware.get_zielpos() == koord::invalid && ware.get_ziel().is_bound())
	{
		ware.set_zielpos(ware.get_ziel()->get_basis_pos());
	}

	const planquadrat_t *const plan = welt->access(ware.get_zielpos());
	fabrik_t* const fab = fabrik_t::get_fab(ware.get_zielpos());

	destination_halts_list.resize(plan->get_haltlist_count());

	const grund_t* gr = welt->lookup_kartenboden(ware.get_zielpos());
	const gebaeude_t* gb = gr->find<gebaeude_t>();
	const building_desc_t *desc = gb ? gb->get_tile()->get_desc() : NULL;
	const koord size = desc ? desc->get_size() : koord(1,1);

	if(fab || size.x > 1 || size.y > 1)
	{
		// Check all tiles of a multi-tiled building of any type.
		vector_tpl<koord> tile_list;
		if(fab)
		{
			fab->get_tile_list(tile_list);
		}
		else
		{
			koord test;
			// Must add tiles manually for buildings other than industries.
			// This formula is based on the fabrik_t::get_tile_list function.
			for(test.x = 0; test.x < size.x; test.x++)
			{
				for(test.y = 0; test.y < size.y; test.y++)
				{
					tile_list.append(ware.get_zielpos() + test);
				}
			}
		}
		for(auto const k : tile_list)
		{
			const planquadrat_t* plan = welt->access(k);
			if(plan)
			{
				const uint8 haltlist_count = plan->get_haltlist_count();
				if(haltlist_count)
				{
					const nearby_halt_t *haltlist = plan->get_haltlist();
					for(int i = 0; i < haltlist_count; i++)
					{
						if (!haltlist[i].halt.is_bound())
						{
							// Defensive guard against unbound halt list entries (which karte_t::load purges at load).
							DBG_MESSAGE("haltestelle_t::get_destination_halts_of_ware()", "DIAG: unbound halt in haltlist of plan %s (i=%d of %d, entry=%u)", plan->get_kartenboden()->get_pos().get_str(), i, haltlist_count, haltlist[i].halt.get_id());
							continue;
						}
						if(haltlist[i].halt->is_enabled(warentyp))
						{
							// OK, the halt accepts the ware type.
							// If this is passengers or mail, accept it.
							//
							// However, the smaller freight coverage rules mean
							// that we may have halts too far away.  The halt will
							// know whether it is linked to the factory.
							if (!ware.is_freight()
									|| (fab && haltlist[i].halt->get_fab_list().is_contained(fab))
									)
							{
								destination_halts_list.append(haltlist[i].halt);
							}
						}
					}
				}
			}
		}
	}
	else
	{
		// This simpler routine is available ONLY when the destination is
		// a single-tile building.
		const nearby_halt_t *haltlist = plan->get_haltlist();
		for(uint16 h = 0; h < plan->get_haltlist_count(); h++)
		{
			halthandle_t halt = haltlist[h].halt;
			if (!halt.is_bound())
			{
				// Defensive guard against unbound halt list entries (which karte_t::load purges at load).
				DBG_MESSAGE("haltestelle_t::get_destination_halts_of_ware()", "DIAG: unbound halt in haltlist of single-tile plan %s (h=%u of %u, entry=%u)", plan->get_kartenboden()->get_pos().get_str(), h, plan->get_haltlist_count(), halt.get_id());
				continue;
			}
			if(halt->is_enabled(warentyp))
			{
				destination_halts_list.append(halt);
			}
		}
	}
}

uint32 haltestelle_t::find_route(const vector_tpl<halthandle_t>& destination_halts_list, ware_t &ware, const uint32 previous_journey_time, const koord destination_pos) const
{
	// ** Beware ** This is the one of the most computationally intensive (taking into account how often that it is called) functions in the game
	// Find the best route (sequence of halts) for a given packet
	// from here to its final destination -- *and* reroute the packet.
	//
	// If a previous journey time is specified, we must beat that time
	// in order to reroute the packet.
	//
	// If there are no potential destination halts, make this the final destination halt.
	//
	// Authors: Knightly, James Petts, Nathanael Nerode (neroden)

	uint32 best_journey_time = previous_journey_time;
	halthandle_t best_destination_halt;
	halthandle_t best_transfer;

 	koord destination_stop_pos = destination_pos;

	bool is_freight;
	uint8 g_class;
	uint8 ware_catg;


	assert(ware.is_passenger() == (ware.get_desc()->get_catg_index() == goods_manager_t::INDEX_PAS));
	assert(ware.is_mail() == (ware.get_desc()->get_catg_index() == goods_manager_t::INDEX_MAIL));

	is_freight = ware.is_freight(); //Obvious
    ware_catg = ware.get_desc()->get_catg_index(); //pax will always return 0 here; mail will always return 1 here
    g_class = ware.g_class; //In case of freight always 0


	bool found_a_halt = false;

	uint32 test_time;
	halthandle_t test_transfer;
	koord real_destination_pos;

	for(auto destination_halt : destination_halts_list)
	{
		if (!destination_halt.is_bound() || self == destination_halt)
		{
			// Either this halt has been deleted recently, or the origin and destination are the same.
			continue;
		}

		path_explorer_t::get_catg_path_between(ware_catg, self, destination_halt, test_time, test_transfer, g_class);

		found_a_halt = true;

		if(destination_pos != koord::invalid)
		{
			// Called with a specific destination position, not set by ware
			// Done for passenger alternate-destination searches, I think?
			real_destination_pos = destination_pos;
		}
		else
		{
			// Packet has a specific destination postition
			// Done for real packets
			real_destination_pos = ware.get_zielpos();
		}

		/**
		* The below is far too computationally expensive. Find the standard halt location instead.
		*
		// Find the halt square closest to the real destination (closest exit)
		destination_stop_pos = (*destination_halt)->get_next_pos(real_destination_pos);
		*/

		destination_stop_pos = (destination_halt)->get_init_pos();

		// And find the shortest walking distance to there.
		const uint32 walk_distance = shortest_distance(destination_stop_pos, real_destination_pos);

		if (test_time < UINT32_MAX_VALUE)
		{
			// The above check is necessary or there will be an overflow causing spurious routes to be found.
			if (!is_freight)
			{
				// Passengers or mail.
				// Calculate walking time from destination stop to the final
				// destination, including the walking comfort surcharge; add it.
				const uint32 walk_time = welt->walking_time_tenths_from_distance(walk_distance);
				const uint32 walk_perceived_time = ware.is_passenger()
					? welt->get_walking_perceived_time(walk_time) : walk_time;
				if (walk_perceived_time == UINT32_MAX_VALUE
					|| (uint64)test_time + walk_perceived_time > UINT32_MAX_VALUE)
				{
					// The walk exceeds the maximum tolerable walking time, or
					// the sum would overflow.
					test_time = UINT32_MAX_VALUE;
				}
				else
				{
					test_time += walk_perceived_time;
				}
			}
			else
			{
				// Freight
				// Calculate a transshipment time based on a notional 1km/h dispersal speed; add it.
				test_time += welt->walk_haulage_time_tenths_from_distance(walk_distance);
			}
		}

		if(test_time < best_journey_time)
		{
			// This is quicker than the last halt we tried.
			best_destination_halt = destination_halt;
			best_journey_time = test_time;
			best_transfer = test_transfer;
		}
	}

	if (self == best_destination_halt)
	{
		// There is no point in starting and finishing at the same stop.
		found_a_halt = false;
	}

	if(!found_a_halt)
	{
		//no target station found
		ware.set_ziel(halthandle_t());
		ware.set_zwischenziel(halthandle_t());
		return UINT32_MAX_VALUE;
	}

	if(best_journey_time < previous_journey_time)
	{
		ware.set_ziel(best_destination_halt);
		ware.set_zwischenziel(best_transfer);
	}
	return best_journey_time;
}

uint32 haltestelle_t::find_route(ware_t &ware, const uint32 previous_journey_time) const
{
	vector_tpl<halthandle_t> destination_halts_list;
	get_destination_halts_of_ware(ware, destination_halts_list);
	const uint32 journey_time = find_route(destination_halts_list, ware, previous_journey_time);
	return journey_time;
}


bool haltestelle_t::can_serve(linehandle_t line) const
{
	if ((enables&PAX) && line->get_goods_catg_index().is_contained(goods_manager_t::INDEX_PAS)) {
		return true;
	}
	if ((enables&POST) && line->get_goods_catg_index().is_contained(goods_manager_t::INDEX_MAIL)) {
		return true;
	}
	if ((enables&WARE) && get_capacity(2)) {
		for (uint8 catg_index=goods_manager_t::INDEX_NONE+1; catg_index < goods_manager_t::get_max_catg_index(); catg_index++) {
			if( line->get_goods_catg_index().is_contained(catg_index) ) {
				return true;
			}
		}
	}
	return false;
}

bool haltestelle_t::can_serve(convoihandle_t cnv) const
{
	if ((enables&PAX) && cnv->get_goods_catg_index().is_contained(goods_manager_t::INDEX_PAS)) {
		return true;
	}
	if ((enables&POST) && cnv->get_goods_catg_index().is_contained(goods_manager_t::INDEX_MAIL)) {
		return true;
	}
	if ((enables&WARE) && get_capacity(2)) {
		for (uint8 catg_index=goods_manager_t::INDEX_NONE+1; catg_index < goods_manager_t::get_max_catg_index(); catg_index++) {
			if( cnv->get_goods_catg_index().is_contained(catg_index) ) {
				return true;
			}
		}
	}
	return false;
}


/**
 * Found route and station uncrowded
 */
void haltestelle_t::add_pax_happy(int n)
{
	book(n, HALT_HAPPY);
	// The below is probably not thread-safe for multiplayer
	if (!env_t::networkmode)
	{
		recalc_status();
	}
}

/**
 * Station crowded
 */
void haltestelle_t::add_pax_unhappy(int n)
{
	book(n, HALT_UNHAPPY);
	// The below is probably not thread-safe for multiplayer
	if (!env_t::networkmode)
	{
		recalc_status();
	}
}

// Found a route, but too slow.
// @author: jamespetts

void haltestelle_t::add_pax_too_slow(int n)
{
	book(n, HALT_TOO_SLOW);
}

// Waiting so long at the station. added 01/2019(EX14.3)

void haltestelle_t::add_pax_too_waiting(int n)
{
	book(n, HALT_TOO_WAITING);
}

/**
 * Found no route
 */
void haltestelle_t::add_pax_no_route(int n)
{
	book(n, HALT_NOROUTE);
}

void haltestelle_t::add_mail_delivered(int n)
{
	book(n, HALT_MAIL_DELIVERED);
}

void haltestelle_t::add_mail_no_route(int n)
{
	book(n, HALT_MAIL_NOROUTE);
}

/* retrieves a ware packet for any destination in the list
 * needed, if the factory in question wants to remove something
 */
bool haltestelle_t::recall_ware( ware_t& w, uint32 menge )
{
	w.menge = 0;
	vector_tpl<ware_t> *warray = cargo[w.get_desc()->get_catg_index()];
	if(warray!=NULL) {
		for(ware_t & tmp : *warray) {
			// skip empty entries
			if(tmp.menge==0  ||  w.get_index()!=tmp.get_index()  ||  w.get_zielpos()!=tmp.get_zielpos()) {
				continue;
			}

			// not too much?
			if(tmp.menge > menge) {
				// not all can be loaded
				tmp.menge -= menge;
				w.menge = menge;
			}
			else {
				// leave an empty entry => joining will more often work
				w.menge = tmp.menge;
				tmp.menge = 0;
			}
			assert( (!w.is_passenger() && !w.is_mail()) );
			book(w.menge*w.get_desc()->get_weight_per_unit()/10, HALT_GOODS_HANDLING_VOLUME);

			fabrik_t::update_transit( w, false );
			resort_freight_info = true;
			return true;
		}
	}
	// nothing to take out
	return false;
}


// Returns the comfort surcharge, in ticks, for a ride on this convoy. Returns
// false if the ride exceeds the convoy's maximum tolerable journey for the
// class, in which case the convoy cannot be used for that ride.
static bool get_ride_comfort_surcharge(karte_t *welt, const convoi_t *cnv,
	sint64 departure_time, sint64 arrival_time, uint8 g_class, sint64 &comfort_surcharge)
{
	comfort_surcharge = 0;
	const settings_t &settings = welt->get_settings();
	if (!settings.comfort_routing || !settings.vehicle_comfort_weighting)
	{
		return true;
	}
	const uint16 maximum_comfortable_journey = cnv->get_maximum_comfortable_journey(g_class);
	const uint16 maximum_tolerable_journey = cnv->get_maximum_tolerable_journey(g_class);
	if (maximum_tolerable_journey == 0)
	{
		return false;
	}
	const sint64 effective_departure = max(departure_time, welt->get_ticks());
	const sint64 ride_ticks = arrival_time > effective_departure ? arrival_time - effective_departure : 0;
	const uint32 ride_tenths = (uint32)welt->ticks_to_tenths_of_minutes(ride_ticks);
	const uint32 surcharge_tenths = settings.get_comfort_time_cost(ride_tenths, maximum_comfortable_journey, maximum_tolerable_journey);
	if (surcharge_tenths == UINT32_MAX_VALUE)
	{
		return false;
	}
	comfort_surcharge = welt->get_seconds_to_ticks(surcharge_tenths * 6);
	return true;
}


bool haltestelle_t::fetch_goods(slist_tpl<ware_t> &load, const goods_desc_t *good_category, sint32 requested_amount, const schedule_t *schedule, const player_t *player, convoi_t* cnv, bool overcrowded, const uint8 g_class, const bool use_lower_classes, bool& other_classes_available, const bool mixed_load_prohibition, uint8 goods_restriction, const vehicle_t *loading_vehicle, bool goods_grouping, halthandle_t &wagon_requirement, const schedule_t *cargo_schedule, uint8 cargo_entry, bool cargo_reverse, halthandle_t cargo_start_halt)
{
	bool skipped = false;
	const uint8 catg_index = good_category->get_catg_index();
	if (!cargo_schedule)
	{
		cargo_schedule = schedule;
		cargo_entry = schedule ? schedule->get_current_stop() : 0;
		cargo_reverse = cnv ? cnv->get_reverse_schedule() : false;
		cargo_start_halt = self;
	}
	vector_tpl<ware_t> *warray = cargo[catg_index];
	if(warray && warray->get_count() > 0)
	{
		binary_heap_tpl<ware_t*> goods_to_check;
		for(uint32 i = 0;  i < warray->get_count();  )
		{
			// Load first the goods/passengers/mail that have been waiting the longest.
			// Do this by adding them all to a binary heap sorted by arrival time.
			ware_t* const ware = &(*warray)[i];
			if(ware->menge > 0)
			{
				i++;
				// This will be called in three passes (in simconvoi.cc, convoi_t::hat_gehalten) for classes & overcrowding.
				// We know at this stage that we cannot load passengers or mail of a *lower* class into higher class accommodation.
				if (ware->get_class() >= g_class)
				{
					// and if "use_lower_classes" is false (first pass),
					// we ALSO cannot load passengers or mail of a higher class into lower class accomodation.
					// This fixes a bug where priority mail would load into a normal mail vehicle in the front even if
					// there was a priority mail vehicle later in the consist (and similarly for passengers).
					if(  use_lower_classes || ware->get_class() == g_class  )
					{
						goods_to_check.insert(ware);
					}
				}
				// If the class is a mismatch in any way then there are other classes available
				if(  ware->get_class() != g_class  )
				{
					other_classes_available = true;
				}
			}
			else
			{
				// There is no need any longer to have empty ware packets hanging around.
				warray->remove_at(i, false);
			}
		}

		halthandle_t cached_halts[256];
		vector_tpl<uint16> checked_requirements;
		vector_tpl<bool> checked_grouped;


		while(!goods_to_check.empty())
		{
			ware_t* const next_to_load = goods_to_check.pop();
			const halthandle_t packet_requirement = next_to_load->get_zwischenziel().is_bound()
				? next_to_load->get_zwischenziel()
				: next_to_load->get_ziel();
			// A goods wagon that will cross a recombination before the goods'
			// next transfer is loaded for one wagon requirement. When the
			// vehicle has a committed portion, that portion's serving set is
			// the requirement; otherwise the first packet loaded defines it.
			const bool committed_portion = goods_grouping && loading_vehicle && cnv
				&& cnv->has_committed_portion(loading_vehicle);
			// Grouping applies only when a recombination lies between this stop
			// and the goods' next transfer. Goods that leave the wagon before the
			// division need no wagon requirement. The verdict depends only on the
			// requirement halt, so cache it for the other packets of this call.
			bool packet_grouped = false;
			if (goods_grouping && loading_vehicle && cnv)
			{
				const uint16 requirement_id = packet_requirement.get_id();
				const uint32 cached = checked_requirements.index_of(requirement_id);
				if (cached != 0xFFFFFFFFu)
				{
					packet_grouped = checked_grouped.get_element(cached);
				}
				else
				{
					packet_grouped = cnv->recombination_between(packet_requirement);
					checked_requirements.append(requirement_id);
					checked_grouped.append(packet_grouped);
				}
			}
			if (packet_grouped)
			{
				if (committed_portion)
				{
					if (!cnv->portion_serves_packet(loading_vehicle, *next_to_load, self))
					{
						continue;
					}
				}
				else if (wagon_requirement.is_bound() && packet_requirement != wagon_requirement)
				{
					continue;
				}
			}
			uint8 index = cargo_entry;
			bool reverse = cargo_reverse;
			if(cnv->get_state() != convoi_t::REVERSING)
			{
				cargo_schedule->increment_index(&index, &reverse);
			}

			int count = 0;
			while(index != cargo_entry || (cnv->get_state() == convoi_t::REVERSING && count == 0))
			{
				// If the convoy will visit the next conditional depot, cargo
				// for a stop beyond that depot must not be loaded. The first
				// conditional depot in the walk is the target.
				if (cnv->get_conditional_depot_visit()
					&& cargo_schedule == cnv->get_schedule()
					&& cargo_schedule->entries[index].is_flag_set(schedule_entry_t::conditional_skip))
				{
					const grund_t *const depot_gr = welt->lookup(cargo_schedule->entries[index].pos);
					if (depot_gr && depot_gr->get_depot())
					{
						break;
					}
				}

				halthandle_t& schedule_halt = cached_halts[index];
				if(schedule_halt.is_null())
				{
					schedule_halt = haltestelle_t::get_halt(cargo_schedule->entries[index].pos, player);
				}

				if(schedule_halt == cargo_start_halt)
				{
					// The convoy returns here later, so do not load goods/passengers just to go on a detour.
					if(count == 0)
					{
						// However, this makes no sense if we start with where we are now.
						cargo_schedule->increment_index(&index, &reverse);
						continue;
					}
					else
					{
						break;
					}
				}

				count ++;

				const halthandle_t next_transfer = next_to_load->get_zwischenziel();
				const halthandle_t destination = next_to_load->get_ziel();

				const bool bound_for_next_transfer = next_transfer == schedule_halt;
				const bool bound_for_destination = destination == schedule_halt;

				if(schedule_halt.is_bound() && (bound_for_next_transfer || bound_for_destination) && schedule_halt->is_enabled(catg_index))
				{

					// Check to see whether this is the convoy departing from this stop that will arrive at the next transfer or ultimate destination the soonest.
					convoihandle_t fast_convoy;
					sint64 best_arrival_time;
					if (bound_for_next_transfer)
					{
						best_arrival_time = calc_earliest_arrival_time_at(next_transfer, fast_convoy, catg_index, next_to_load->g_class);
					}
					else
					{
						// This should be called only relatively rarely, when a convoy bound for this packet's ultimate destination arrives,
						// but this convoy is routed via an intermediate halt. Check whether it is sensible to stick to the planned route
						// here.
						uint32 test_time = 0;
						halthandle_t test_transfer;
						path_explorer_t::get_catg_path_between(catg_index, self, destination, test_time, test_transfer, next_to_load->g_class);
						const sint64 test_time_in_ticks = welt->get_seconds_to_ticks(test_time * 6);
						best_arrival_time = test_time_in_ticks + welt->get_ticks();
					}

					const halthandle_t check_halt = bound_for_next_transfer ? next_transfer : destination;

					const arrival_times_map& check_arrivals = check_halt->get_estimated_convoy_arrival_times();
					sint64 this_arrival_time = check_arrivals.get(cnv->self.get_id());
					if (this_arrival_time == 0)
					{
						dbg->message("bool haltestelle_t::fetch_goods()", "Unknown arrival time for %s at %s", cnv->get_name(), get_name());
						this_arrival_time = welt->get_ticks();

						// Fall back to convoy's general average speed if a point-to-point average is not available.
						// If we do not estimate speed here, we get odd results when the passengers/mail/goods decide what to board and what class to use.
						const uint32 distance = shortest_distance(get_basis_pos(), check_halt->get_basis_pos());
						const uint32 recorded_average_speed = cnv->get_finance_history(1, convoi_t::CONVOI_AVERAGE_SPEED);
						const uint32 average_speed = recorded_average_speed > 0 ? recorded_average_speed : speed_to_kmh(cnv->get_min_top_speed()) / 2;
						const uint32 journey_time_tenths_minutes = welt->travel_time_tenths_from_distance(distance, average_speed);

						this_arrival_time += welt->get_seconds_to_ticks(journey_time_tenths_minutes * 6);
					}

					// A split-off vehicle is loaded against the target schedule,
					// not the current convoy's schedule. Do not compare it with a
					// faster convoy on the current schedule.
					bool wait_for_faster_convoy = cargo_schedule == schedule;

					if(best_arrival_time < this_arrival_time)
					{
						// Do not board this convoy if another will reach the next transfer more quickly;
						// but add a margin of error and, if the difference is small, board this convoy
						// anyway on the bird in hand principle.

						sint64 difference_in_arrival_times = this_arrival_time - best_arrival_time;
						sint64 fast_here_departure_time = get_estimated_convoy_departure_times().get(fast_convoy.get_id());
						const bool fast_is_here = loading_here.is_contained(fast_convoy);
						sint64 fast_here_arrival_time = get_estimated_convoy_arrival_times().get(fast_convoy.get_id());
						if(fast_here_arrival_time <= welt->get_ticks() && !fast_is_here)
						{
							// The faster convoy is late.
							// Estimate its arrival time based on the degree of delay so far (somewhat pessimistically).
							fast_here_departure_time += (((welt->get_ticks() - fast_here_arrival_time) + 1) * waiting_multiplication_factor);
						}

						if(fast_convoy.is_bound()
							&& next_to_load->is_passenger()
							&& welt->get_settings().comfort_routing
							&& welt->get_settings().vehicle_comfort_weighting)
						{
							// Compare the two convoys by comfort-adjusted arrival time, not by
							// arrival time alone. The surcharge is the perceived extra time of
							// the ride itself; the extra wait for the faster convoy is still
							// compared with the time saved by the existing waiting-tolerance
							// check below.
							const sint64 this_departure_time = get_estimated_convoy_departure_times().get(cnv->self.get_id());
							sint64 this_comfort_surcharge = 0;
							sint64 fast_comfort_surcharge = 0;
							const bool this_ride_possible = get_ride_comfort_surcharge(welt, cnv, this_departure_time,
								this_arrival_time, g_class, this_comfort_surcharge);
							const bool fast_ride_possible = get_ride_comfort_surcharge(welt, fast_convoy.get_rep(), fast_here_departure_time,
								best_arrival_time, g_class, fast_comfort_surcharge);

							if (!fast_ride_possible)
							{
								// The faster convoy cannot convey this class for the whole ride.
								wait_for_faster_convoy = false;
							}
							else if (this_ride_possible)
							{
								difference_in_arrival_times = (this_arrival_time + this_comfort_surcharge)
									- (best_arrival_time + fast_comfort_surcharge);
								if (difference_in_arrival_times <= 0)
								{
									// The faster convoy is not better once comfort is included.
									wait_for_faster_convoy = false;
								}
							}
						}

						sint64 waiting_time_for_faster_convoy = fast_here_departure_time - welt->get_ticks();
						if(!fast_is_here)
						{
							if (waiting_time_for_faster_convoy == 0)
							{
								// We know that this must be wrong, since it is not here.
								// Also, this will cause a division by zero crash if this proceeds.

								// We infer that this must be late, so estimate its arrival time.
								waiting_time_for_faster_convoy = difference_in_arrival_times * 3;
							}

							if(waiting_time_for_faster_convoy >= difference_in_arrival_times)
							{
								// Sanity check - cannot be better to wait.
								wait_for_faster_convoy = false;
							}
							else if((difference_in_arrival_times * 100ll) / waiting_time_for_faster_convoy < waiting_tolerance_ratio)
							{
								// Do not wait for the supposedly faster convoy if the extra waiting time is out of proportion to
								// the time likely to be saved.
								wait_for_faster_convoy = false;
							}
						}

						// Assume that a convoy on the same line, in the same part of its timetable will not overtake this convoy.

						if(fast_convoy.is_bound() && fast_convoy->get_line() == cnv->get_line())
						{
							// Check for the same part of the timetable, as the convoy may either be going in a circle in a reverse direction
							// or otherwise call at this stop at different parts of its timetable.
							uint8 check_index = schedule->get_current_stop();
							bool check_reverse = cnv->get_reverse_schedule();
							schedule_t* fast_schedule = fast_convoy->get_schedule();
							uint8 fast_index = fast_schedule->get_current_stop();
							bool fast_reverse = fast_convoy->get_reverse_schedule();
							const player_t* player = cnv->get_owner();
							halthandle_t fast_convoy_halt;

							for(int i = 0; i < fast_schedule->get_count() * 2; i ++)
							{
								fast_convoy_halt = haltestelle_t::get_halt(fast_schedule->entries[fast_index].pos, player);
								if(fast_convoy_halt == self)
								{
									if(fast_index == check_index && fast_reverse == check_reverse)
									{
										// The next convoy of the same line will arrive at the same position in its schedule, so
										// do not wait for it as it is not likely actually to be faster, no matter what the estimated
										// times may say.
										wait_for_faster_convoy = false;
										break;
									}
									else
									{
										// The next convoy is at a different point in its schedule, so respect the estimated times.
										break;
									}
								}
								fast_schedule->increment_index(&fast_index, &fast_reverse);
							}
						}

						// Also, if this stop has a wait for load order without a maximum time and the faster convoy
						// also has that, do not wait for a "faster" convoy, as it may never come.

						const schedule_entry_t schedule_entry = cnv->get_schedule()->get_current_entry();
						if (!fast_convoy.is_bound())
						{
							wait_for_faster_convoy = false;
						}
						else if(schedule_entry.minimum_loading > 0 && !schedule_entry.is_flag_set(schedule_entry_t::wait_for_time) && schedule_entry.waiting_time_shift == 0)
						{
							// This convoy has an untimed wait for load order.
							if(fast_convoy->get_line() == cnv->get_line())
							{
								wait_for_faster_convoy = false;
							}
							else
							{
								// Check to see whether this has the same untimed wait for load order even if it is not on the same line.
								schedule_entry_t fast_convoy_schedule_entry = fast_convoy->get_schedule()->get_current_entry();
								if(haltestelle_t::get_halt(fast_convoy_schedule_entry.pos, cnv->get_owner()) == self)
								{
									if(fast_convoy_schedule_entry.minimum_loading > 0 && !fast_convoy_schedule_entry.is_flag_set(schedule_entry_t::wait_for_time) && fast_convoy_schedule_entry.waiting_time_shift == 0)
									{
										wait_for_faster_convoy = false;
									}
								}
								else
								{
									for(int i = 0; i < fast_convoy->get_schedule()->get_count(); i++)
									{
										fast_convoy_schedule_entry = fast_convoy->get_schedule()->entries[i];
										if(haltestelle_t::get_halt(fast_convoy_schedule_entry.pos, cnv->get_owner()) == self)
										{
											if(fast_convoy_schedule_entry.minimum_loading > 0 && !fast_convoy_schedule_entry.wait_for_time && fast_convoy_schedule_entry.waiting_time_shift == 0)
											{
												wait_for_faster_convoy = false;
												break;
											}
										}
									}
								}
							}
						}

						if(wait_for_faster_convoy)
						{
							cargo_schedule->increment_index(&index, &reverse);
							skipped = true;
							continue;
						}
					}
					else
					{
						wait_for_faster_convoy = false;
					}

					if(!bound_for_next_transfer && !wait_for_faster_convoy)
					{
						// The direct route is faster than the planned route:
						// update the next transfer to reflect this.
						next_to_load->set_zwischenziel(destination);
					}

					if (next_to_load->is_passenger() && next_to_load->g_class > 0 && cnv->get_classes_carried(goods_manager_t::INDEX_PAS)->get_count() > 1)
					{
						// For passengers, check whether to downgrade to or from this class.
						const sint64 journey_time_ticks = this_arrival_time - welt->get_ticks();
						const sint64 journey_time_seconds = welt->ticks_to_seconds(journey_time_ticks);

						const sint64 ideal_comfort_time_multiplier = (sint64)next_to_load->comfort_preference_percentage;
						const sint64 ideal_comfort_time = (journey_time_seconds * ideal_comfort_time_multiplier) / 100ll;

						uint8 best_class = g_class;

						if (!use_lower_classes)
						{
							// If there is overcrowding, load willy nilly: any class that the passengers can board will do.

							// The classes are called in non-deterministic order (because vehicles of any class may be in any order in the convoy).
							// We must therefore have an algorithm that deterministically decides to which, if any, class that any given passengers will downgrade.
							for (uint8 current_class = next_to_load->g_class; current_class > 0; current_class--)
							{
								// Find the ideal class, assuming space available in all classes
								if (current_class == g_class || cnv->get_classes_carried(goods_manager_t::INDEX_PAS)->is_contained(current_class))
								{
									// Time-based class choice: the vehicle's maximum
									// comfortable journey time, converted from tenths of
									// minutes to seconds. This is the time value derived
									// from the old comfort points, so it preserves the old
									// class-choice effect.
									const uint32 max_comfortable_journey_this_class = (uint32)cnv->get_maximum_comfortable_journey(current_class) * 6u;

									if (max_comfortable_journey_this_class >= ideal_comfort_time)
									{
										best_class = current_class;
									}
								}
							}
						}

						if (g_class != best_class)
						{
							// Wait for a better class of accommodation
							cargo_schedule->increment_index(&index, &reverse);
							other_classes_available = true;
							continue;
						}
					}

					if (mixed_load_prohibition) {
						// this vehicle only load with the same kind of goods initially loaded
						if (goods_restriction == goods_manager_t::INDEX_NONE) {
							goods_restriction = next_to_load->get_index();
						}
						if (next_to_load->get_index() != goods_restriction) {
							cargo_schedule->increment_index(&index, &reverse);
							continue;
						}
					}

					// Refuse to be overcrowded if alternative exists
					connexion * const next_connexion = get_connexions(catg_index, g_class)->get(check_halt);
					if(next_connexion  &&  overcrowded  &&  next_connexion->alternative_seats)
					{
						cargo_schedule->increment_index(&index, &reverse);
						skipped = true;
						continue;
					}

					// not too much?
					ware_t neu(*next_to_load);
					if((sint32)next_to_load->menge > requested_amount)
					{
						// not all can be loaded
						neu.menge = requested_amount;
						next_to_load->menge -= requested_amount;
						requested_amount = 0;
					}
					else
					{
						requested_amount -= next_to_load->menge;
						next_to_load->menge = 0; // leave an empty entry => will be deleted next time for performance
					}
					load.insert(neu);

					if (packet_grouped && !committed_portion && !wagon_requirement.is_bound())
					{
						wagon_requirement = packet_requirement;
					}

					if (neu.get_origin() == self) {
						// departed
						if (neu.is_passenger()) {
							if ( neu.is_commuting_trip ) {
								book(neu.menge, HALT_COMMUTERS);
							}
							else {
								book(neu.menge, HALT_VISITORS);
							}
						}
						else if (neu.is_mail()) {
							book(neu.menge*neu.get_desc()->get_weight_per_unit(), HALT_MAIL_HANDLING_VOLUME);
						}
						else {
							// goods
							book(neu.menge*neu.get_desc()->get_weight_per_unit()/10, HALT_GOODS_HANDLING_VOLUME);
						}
					}

					resort_freight_info = true;

					if(requested_amount == 0)
					{
						goods_to_check.clear();
						break;
					}
				}
				// nothing there to load

				// if the schedule is mirrored and has reached its end, break
				// as the convoy will be returning this way later.
				if(cargo_schedule->is_mirrored() && (index == 0 || index == (cargo_schedule->get_count() - 1)))
				{
					break;
				}

				cargo_schedule->increment_index(&index, &reverse);
			}
		}
	}
	return skipped;
}


/**
 * It will calculate number of free seats in all other (not cnv) convoys at stop
 * @author Inkelyad, adapted from fetch_goods
 */
void haltestelle_t::update_alternative_seats(convoihandle_t cnv)
{
	if ( loading_here.get_count() > 1) {
		do_alternative_seats_calculation = true;
	}

	if (!do_alternative_seats_calculation )
	{
		return;
	}

	const uint8 catg_index = goods_manager_t::passengers->get_catg_index();

	for (uint8 i = 0; i < goods_manager_t::passengers->get_number_of_classes(); i++)
	{
		for (connexion &cnx : *(connexions[catg_index][i]))
		{
			cnx.alternative_seats = 0;
		}

		if (loading_here.get_count() < 2) // Alternatives don't exist, only one convoy here
		{
			do_alternative_seats_calculation = false; // so we will not do clean-up again
			return;
		}

		for (slist_tpl<convoihandle_t>::iterator cnv_i = loading_here.begin(), end = loading_here.end(); cnv_i != end; ++cnv_i)
		{
			if (!(*cnv_i).is_bound() || (*cnv_i) == cnv || !(*cnv_i)->get_free_seats())
			{
				continue;
			}
			const schedule_t *schedule = (*cnv_i)->get_schedule();
			const player_t *player = (*cnv_i)->get_owner();
			const uint8 count = schedule->get_count();

			// uses schedule->increment_index to iterate over stops
			uint8 index = schedule->get_current_stop();
			bool reverse = cnv->get_reverse_schedule();
			schedule->increment_index(&index, &reverse);

			while (index != schedule->get_current_stop())
			{
				const halthandle_t plan_halt = haltestelle_t::get_halt(schedule->entries[index].pos, player);
				if (plan_halt == self)
				{
					// we will come later here again ...
					break;
				}
				if (plan_halt.is_bound() && plan_halt->get_pax_enabled())
				{
					connexion * const next_connexion = connexions[catg_index][i]->get(plan_halt);
					if (next_connexion)
					{
						next_connexion->alternative_seats += (*cnv_i)->get_free_seats();
					}
				}

				// if the schedule is mirrored and has reached its end, break
				// as the convoi will be returning this way later.
				if (schedule->is_mirrored() && (index == 0 || index == (count - 1)))
				{
					break;
				}
				schedule->increment_index(&index, &reverse);
			}
		}
	}
}


sint64 haltestelle_t::get_overcrowded_proporion(uint8 typ) const
{
	sint64 waiting_amount_of_this_typ = 0;
	switch (typ) {
		case 0:
			waiting_amount_of_this_typ = get_ware_summe(goods_manager_t::get_info(goods_manager_t::INDEX_PAS));
			break;
		case 1:
			waiting_amount_of_this_typ = get_ware_summe(goods_manager_t::get_info(goods_manager_t::INDEX_MAIL));
			break;
		case 2:
			waiting_amount_of_this_typ = financial_history[0][HALT_WAITING] - get_ware_summe(goods_manager_t::get_info(goods_manager_t::INDEX_PAS)) - get_ware_summe(goods_manager_t::get_info(goods_manager_t::INDEX_MAIL));
			break;
		default:
			return 0; // error
	}
	const sint64 catg_capacity = capacity[typ] ? (sint64)capacity[typ] : 1;
	return (sint64)(waiting_amount_of_this_typ * 10ll / catg_capacity);
}

uint32 haltestelle_t::get_ware_summe(const goods_desc_t *wtyp) const
{
	int sum = 0;
	const vector_tpl<ware_t> * warray = cargo[wtyp->get_catg_index()];
	if(warray!=NULL) {
		for(ware_t const& i : *warray) {
			if (wtyp->get_index() == i.get_index()) {
				sum += i.menge;
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_ware_summe(const goods_desc_t *wtyp, uint8 wealth_class, bool chk_only_commuter) const
{
	if (wealth_class >= wtyp->get_number_of_classes()) {
		return 0;
	}
	int sum = 0;
	const vector_tpl<ware_t> * warray = cargo[wtyp->get_catg_index()];
	if (warray != NULL) {
		for(ware_t const& i : *warray) {
			if (wtyp->get_index() == i.get_index() && wealth_class == i.get_class()
				&& (!chk_only_commuter || (chk_only_commuter && wtyp == goods_manager_t::passengers && i.is_commuting_trip))) {
				sum += i.menge;
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_ware_summe(const goods_desc_t *wtyp, linehandle_t line, uint8 wealth_class) const
{
	int sum = 0;
	const vector_tpl<ware_t> * warray = cargo[wtyp->get_catg_index()];
	if(warray!=NULL) {
		for(ware_t const& i : *warray) {
			if (wtyp->get_index() == i.get_index()) {
				if (wealth_class !=255  &&  wealth_class != i.get_class()) {
					continue;
				}
				halthandle_t const via_halt = i.get_zwischenziel();
				if ( via_halt.is_bound() ) {
					if(  line == get_preferred_line(via_halt, wtyp->get_catg_index(), goods_manager_t::get_classes_catg_index(wtyp->get_index())-1)  ) {
						sum += i.menge;
					}
				}
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_ware_summe_for(const goods_desc_t *wtyp, linehandle_t line, uint8 wealth_class, uint8 entry_start, uint8 entry_end) const
{
	int sum = 0;
	const vector_tpl<ware_t> * warray = cargo[wtyp->get_catg_index()];
	if(warray!=NULL) {
		slist_tpl<halthandle_t> halt_list;
		const schedule_t *schedule = line.is_bound() ? line->get_schedule() : NULL;
		if (schedule != NULL) {
			uint16 to = (uint16)min(entry_end + 1, schedule->entries.get_count());
			if (to <= (uint16)entry_start) {
				to += schedule->entries.get_count();
			}

			for (uint16 i = entry_start; i < to; i++) {
				const uint16 check_index = i % schedule->entries.get_count();
				const halthandle_t halt = haltestelle_t::get_halt(schedule->entries[check_index].pos, line->get_owner());
				if (halt.is_bound() && halt != self) {
					halt_list.append_unique(halt);
				}
			}
		}
		for (ware_t const& i : *warray) {
			if (wtyp->get_index() == i.get_index()) {
				if (wealth_class !=255  &&  wealth_class != i.get_class()) {
					continue;
				}
				halthandle_t const via_halt = i.get_zwischenziel();
				if ( via_halt.is_bound() && halt_list.is_contained(via_halt) ) {
					if(  line == get_preferred_line(via_halt, wtyp->get_catg_index(), goods_manager_t::get_classes_catg_index(wtyp->get_index())-1)  ) {
						sum += i.menge;
					}
				}
			}
		}
	}
	return sum;
}


uint32 haltestelle_t::get_transferring_goods_sum(const goods_desc_t *wtyp, uint8 g_class) const
{
	if (g_class != 255 && g_class >= wtyp->get_number_of_classes()) {
		return 0;
	}
	int sum = 0;
	ware_t ware;

#ifdef MULTI_THREAD
	sint32 po = world()->get_parallel_operations() + 2;
#else
	sint32 po = 1;
#endif
	for (sint32 i = 0; i < po; i++)
	{
		for(auto tc : transferring_cargoes[i])
		{
			ware = tc.ware;
			if (wtyp->get_index() == ware.get_index() && (g_class == 255 || g_class == ware.get_class())) {
				sum += ware.menge;
			}
		}
	}
	return sum;
}

// transferring goods which leaving from the station
uint32 haltestelle_t::get_leaving_goods_sum(const goods_desc_t *wtyp, uint8 g_class) const
{
	if (g_class != 255 && g_class >= wtyp->get_number_of_classes()) {
		return 0;
	}
	int sum = 0;
	ware_t ware;

#ifdef MULTI_THREAD
	sint32 po = world()->get_parallel_operations() + 2;
#else
	sint32 po = 1;
#endif
	for (sint32 i = 0; i < po; i++)
	{
		for(auto tc : transferring_cargoes[i])
		{
			ware = tc.ware;
			if (wtyp->get_index() == ware.get_index() && (g_class == 255 || g_class == ware.get_class()) && ware.get_zwischenziel() == self) {
				sum += ware.menge;
			}
		}
	}
	return sum;
}


uint32 haltestelle_t::get_ware_fuer_zielpos(const goods_desc_t *wtyp, const koord zielpos) const
{
	const vector_tpl<ware_t> * warray = cargo[wtyp->get_catg_index()];
	if(warray!=NULL) {
		for(ware_t const& ware : *warray) {
			if(wtyp->get_index()==ware.get_index()  &&  ware.get_zielpos()==zielpos) {
				return ware.menge;
			}
		}
	}
	return 0;
}

#ifdef CHECK_WARE_MERGE
bool haltestelle_t::vereinige_waren(const ware_t &ware) //"unite were" (Google)
{
	// pruefen ob die ware mit bereits wartender ware vereinigt werden kann
	// "examine whether the ware with software already waiting to be united" (Google)
	vector_tpl<ware_t> * warray = cargo[ware.get_desc()->get_catg_index()];
	if(warray != NULL)
	{
		for(ware_t & tmp : *warray) {

			/*
			* OLD SYSTEM - did not take account of origins and timings when merging.
			*
			* // es wird auf basis von Haltestellen vereinigt
			* // prissi: das ist aber ein Fehler für all anderen Güter, daher Zielkoordinaten für alles, was kein passagier ist ...
			*
			* //it is based on uniting stops.
			* //prissi: but that is a mistake for all other goods, therefore, target coordinates for everything that is not a passenger ...
			* // (Google)
			*
			* if(ware.same_destination(tmp)) {
			*/

			// NEW SYSTEM
			// Adds more checks.
			// @author: jamespetts
			if(ware.can_merge_with(tmp))
			{
				if(  ware.get_zwischenziel().is_bound()  &&  ware.get_zwischenziel()!=self  )
				{
					// update route if there is newer route
					tmp.set_zwischenziel( ware.get_zwischenziel() );
				}

				// Merge waiting times.
				if(ware.menge > 0)
				{
					//The waiting time for ware will always be zero.
					tmp.arrival_time = welt->get_ticks() - ((welt->get_ticks() - tmp.arrival_time) * tmp.menge) / (tmp.menge + ware.menge);
				}

				tmp.menge += ware.menge;
				resort_freight_info = true;
				return true;
			}
		}
	}
	return false;
}
#endif


// put the ware into the internal storage
// take care of all allocation necessary
void haltestelle_t::add_ware_to_halt(ware_t ware, bool from_saved)
{
	// @author: jamespetts
	if(!from_saved)
	{
		ware.arrival_time = welt->get_ticks();
	}

	ware.set_last_transfer(self);

	// now we have to add the ware to the stop
	vector_tpl<ware_t> * warray = cargo[ware.get_desc()->get_catg_index()];
	if(warray==NULL)
	{
		// this type was not stored here before ...
		warray = new vector_tpl<ware_t>(4);
		cargo[ware.get_desc()->get_catg_index()] = warray;
	}
	resort_freight_info = true;
	if(!from_saved)
	{
		// the ware will be put into the first entry with menge==0
		for(ware_t & i : *warray) {
			if (i.menge == 0) {
				i = ware;
				return;
			}
		}
		// here, if no free entries found
	}
	warray->append(ware);
}


bool haltestelle_t::add_cargo(const goods_desc_t *desc, uint32 amount, halthandle_t ziel, halthandle_t zwischenziel, sint64 arrival_time, halthandle_t origin, koord zielpos, uint8 g_class)
{
	if (desc == NULL || amount == 0 || !ziel.is_bound() || !is_enabled(desc) || !ziel->is_enabled(desc))
	{
		return false;
	}
	if (g_class >= desc->get_number_of_classes())
	{
		return false;
	}
	if (!zwischenziel.is_bound())
	{
		zwischenziel = ziel;
	}
	if (!origin.is_bound())
	{
		origin = self;
	}
	if (zielpos == koord::invalid)
	{
		zielpos = ziel->get_basis_pos();
	}
	if (!welt->is_within_limits(zielpos))
	{
		return false;
	}

	ware_t ware(desc);
	ware.menge = amount;
	ware.set_ziel(ziel);
	ware.set_zwischenziel(zwischenziel);
	ware.set_origin(origin);
	ware.set_zielpos(zielpos);
	ware.set_class(g_class);
	ware.is_commuting_trip = false;
	ware.arrival_time = arrival_time;

	// from_saved preserves arrival_time and appends the packet instead of
	// reusing an empty slot, so that repeated calls keep their own times.
	add_ware_to_halt(ware, true);
	// Balance the decrement that the halt destructor and clear_cargo() make
	// for every packet whose delivery position is a factory.
	fabrik_t::update_transit(ware, true);
	recalc_status();
	return true;
}


void haltestelle_t::clear_cargo()
{
	const uint8 max_categories = goods_manager_t::get_max_catg_index();
	for (uint8 i = 0; i < max_categories; i++)
	{
		if (cargo[i] != NULL)
		{
			for (ware_t const &ware : *cargo[i])
			{
				fabrik_t::update_transit(ware, false);
			}
			// Keep the category allocated: gibt_ab() reports whether the halt
			// handles the category, not whether packets are waiting.
			cargo[i]->clear();
		}
	}

	// The current-wait snapshot describes the packets just discarded. Retained
	// waiting-time samples are history and are left alone.
	if (current_waiting_times != NULL)
	{
		current_waiting_times->clear();
	}

#ifdef MULTI_THREAD
	// Scenario callbacks run at the end of karte_t::step(), after the
	// passenger/mail generation threads have been awaited, so no worker is
	// appending to these buffers here.
	const sint32 po = world()->get_parallel_operations() + 2;
#else
	const sint32 po = 1;
#endif
	for (sint32 i = 0; i < po; i++)
	{
		for (transferring_cargo_t const &tc : transferring_cargoes[i])
		{
			fabrik_t::update_transit(tc.ware, false);
		}
		transferring_cargoes[i].clear();
	}

	resort_freight_info = true;
	recalc_status();
}


void haltestelle_t::add_to_waiting_list(ware_t ware, sint64 ready_time)
{
	transferring_cargo_t tc;
	tc.ware = ware;
	tc.ready_time = ready_time;
#ifdef MULTI_THREAD
	transferring_cargoes[karte_t::passenger_generation_thread_number].append(tc);
#else
	transferring_cargoes[0].append(tc);
#endif
	resort_freight_info = true;
}

sint64 haltestelle_t::calc_ready_time(ware_t ware, bool, koord origin_pos) const
{
	sint64 ready_time = welt->get_ticks();

	if (ware.is_freight())
	{
		ready_time += world()->get_seconds_to_ticks(transshipment_time * 6);
	}
	else // Passengers
	{
		ready_time += world()->get_seconds_to_ticks(transfer_time * 6);
	}

	if (/*!arriving_from_vehicle &&*/ ware.get_ziel() == self)
	{
		uint16 distance;
		if (origin_pos == koord::invalid)
		{
			distance = shortest_distance(get_basis_pos(), ware.get_zielpos());
		}
		else
		{
			distance = shortest_distance(get_basis_pos(), origin_pos);
		}

		if (ware.is_freight())
		{
			const uint32 tenths_of_minutes = world()->walk_haulage_time_tenths_from_distance(distance);
			const sint64 carting_time = world()->get_seconds_to_ticks(tenths_of_minutes * 6);
			ready_time += carting_time;
		}
		else
		{
			const uint32 seconds = world()->walking_time_secs_from_distance(distance);
			const sint64 walking_time = world()->get_seconds_to_ticks(seconds);
			ready_time += walking_time;
		}
	}
	return ready_time;
}


/* same as liefere an, but there will be no route calculated,
 * since it hase be calculated just before
 * (execption: route contains us as intermediate stop)
 */
void haltestelle_t::starte_mit_route(ware_t ware, koord origin_pos)
{
#ifdef FORBID_PUBLIC_TRANSPORT
	return;
#endif

	if(ware.get_ziel()==self) {
		if(fabrik_t::get_fab(ware.get_zielpos()))
		{
			add_to_waiting_list(ware, calc_ready_time(ware, false));
		}
		// already there: finished (may be happen with overlapping areas and returning passengers)
		return;
	}

	// no valid next stops? Or we are the next stop?
	if(ware.get_zwischenziel() == self)
	{
		// Route cannot contain self as first transfer.
		if(find_route(ware) == UINT32_MAX_VALUE)
		{
			// no route found?
			return;
		}
	}

	if(ware.is_passenger()
	   && ware.get_zwischenziel().is_bound()
	   && is_within_walking_distance_of(ware.get_zwischenziel())
	   && !get_preferred_convoy(ware.get_zwischenziel(), 0, ware.get_class()).is_bound()
	   && !get_preferred_line(ware.get_zwischenziel(), 0, ware.get_class()).is_bound())
	{
		// We allow walking from the first station because of the way passenger return journeys work;
		// they automatically start from the destination halt for the outgoing journey
		// This is a bug which should be fixed.  The passenger has already walked here,
		// and presumably does not wish to walk further... --neroden
		// If this is within walking distance of the next transfer, and there is not a faster way there, walk there.
		pedestrian_t::generate_pedestrians_at(get_basis_pos3d(), ware.menge, 12000);
		ware.set_last_transfer(self);
		ware.get_zwischenziel()->liefere_an(ware, 1);
		return;
	}

	add_to_waiting_list(ware, calc_ready_time(ware, false, origin_pos));
	return;
}


void haltestelle_t::liefere_an(ware_t ware, uint8 walked_between_stations)
{
	if (walked_between_stations > 8)
	{
		// With repeated walking between stations -- and as long as the walking takes no actual time
		// (which is a bug which should be fixed [and now has been fixed]) -- there is some danger of infinite loops.
		// Check for an excessively long number of walking steps.  If we have one, complain and fail.
		//
		// This was the 5th consecutive attempt to walk between stations.  Fail.
		// NOTE: Although the actual transferring now takes time, this recursive calling does not, so this
		// is still needed.
#ifdef MULTI_THREAD
		int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;
#endif
		dbg->warning("haltestelle_t::liefere_an()","%d %s delivered to %s has walked between too many consecutive stops: terminating early to avoid infinite loops", ware.menge, translator::translate(ware.get_name()), get_name() );
#ifdef MULTI_THREAD
		int error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
		assert(error == 0);
		(void)error;
#endif
		return;
	}

	// no valid next stops?
	if(!ware.get_ziel().is_bound() || !ware.get_zwischenziel().is_bound())
	{
		if(ware.is_passenger() && shortest_distance(ware.get_zielpos(), get_next_pos(ware.get_zielpos())) < welt->get_settings().get_station_coverage() / 2)
		{
			// Passengers can walk to their destination if it is close enough.
			add_to_waiting_list(ware, calc_ready_time(ware, false));
		}

		// write a log entry and discard the goods
#ifdef MULTI_THREAD
		int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;
#endif
		dbg->warning("haltestelle_t::liefere_an()","%d %s delivered to %s have no longer a route to their destination.", ware.menge, translator::translate(ware.get_name()), get_name() );
#ifdef MULTI_THREAD
		mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;
#endif
		return;
	}

	const planquadrat_t* plan = welt->access(ware.get_zielpos());
	const grund_t* gr = plan ? plan->get_kartenboden() : NULL;
	gebaeude_t* const gb = gr ? gr->get_building() : NULL;
	fabrik_t* const fab = gb ? gb->get_fabrik() : NULL;
	if(!gb || (ware.is_freight() && !fab))
	{
		// Destination building has been deleted: write a log entry and discard the goods.
#ifdef MULTI_THREAD
		int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;
#endif
		dbg->warning("haltestelle_t::liefere_an()","%d %s delivered to %s were intended for a building that has been deleted.", ware.menge, translator::translate(ware.get_name()), get_name() );
#ifdef MULTI_THREAD
		mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
#endif
		return;
	}
	// Now we know, that "ware" has a vaild destination building "gb", which implies having a "plan".
	bool twice = false;
	arrived:
	// have we arrived?
	if(ware.get_ziel() == self)
	{
		// Arrived at destination stop. Check whether we can still reach the destination building.
		if(plan->is_connected(self))
		{
			// The destination tile is within the station coverage area
			add_to_waiting_list(ware, calc_ready_time(ware, true));
			return;
		}
		else
		{
			// If the destination tile is not within the station coverage area, check whether this
			// is a multi-tile building at least one tile of which *is* within the station coverage area.
			if(fab && fab_list.is_contained(fab))
			{
				// This is a connected factory: destination reached.
				add_to_waiting_list(ware, calc_ready_time(ware, true));
				return;
			}

			if(!ware.is_freight())
			{
				//  Not a factory: must check manually.
				for (tile_t const& t : tiles) {
					gebaeude_t* check_building = t.grund->get_building();
					if(check_building->is_same_building(gb))
					{
						// This is a multi-tile building other than a factory,
						// part of which is in the coverage area.
						add_to_waiting_list(ware, calc_ready_time(ware, true));
						return;
					}
				}

				// Checking this halt's tiles did not work. Try a reverse check.
				minivec_tpl<const planquadrat_t*> const &tile_list = gb->get_tiles();
				for(auto const current_tile : tile_list)
				{
					if (current_tile->is_connected(self))
					{
						add_to_waiting_list(ware, calc_ready_time(ware, true));
						return;
					}
				}
			}
		}
	}
	uint16 straight_line_distance_destination;
	bool destination_is_within_coverage;

	const uint32 route_time = find_route(ware);
	if (ware.get_ziel() == self)
	{
#ifdef MULTI_THREAD
		int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;
#endif
		DBG_MESSAGE("haltestelle_t::liefere_an()", "%s has discovered that it is quicker to walk to its destination from %s than take its previously planned route.", translator::translate(ware.get_name()), get_name());
#ifdef MULTI_THREAD
		mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
#endif
		if (!twice)
		{
			twice = true;
			goto arrived;
		}
		else
		{
			// Otherwise, bad things happen.
			add_to_waiting_list(ware, calc_ready_time(ware, true));
			return;
		}
	}

	if(route_time == UINT32_MAX_VALUE)
	{
		if(ware.is_passenger() && is_within_walking_distance_of(ware.get_zwischenziel()) && ware.get_zwischenziel() != self && ware.get_zwischenziel().is_bound())
		{
			// There is no longer a route, but we can walk to the next stop
			goto walking;
		}
		// target no longer reachable => delete

		//INT_CHECK("simhalt 1364");

#ifdef MULTI_THREAD
		int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;
#endif
		// target halt no longer there => delete and remove from fab in transit
		fabrik_t::update_transit( ware, false );
#ifdef MULTI_THREAD
		mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
#endif
		return;
	}

	if(ware.is_passenger())
	{
		// Check whether, on arriving, passengers can walk to their next stop or ultimate destination more quickly than waiting for the next convoy.
		straight_line_distance_destination = shortest_distance(get_init_pos(), ware.get_zielpos());
		destination_is_within_coverage = straight_line_distance_destination <= (welt->get_settings().get_station_coverage() / 2);
		if(is_within_walking_distance_of(ware.get_ziel()) || is_within_walking_distance_of(ware.get_zwischenziel()) || destination_is_within_coverage)
		{
			convoihandle_t dummy;
			const sint64 best_arrival_time_destination_stop = calc_earliest_arrival_time_at(ware.get_ziel(), dummy, ware.get_desc()->get_catg_index(), ware.g_class);
			sint64 best_arrival_time_transfer = ware.get_zwischenziel() != ware.get_ziel() ? calc_earliest_arrival_time_at(ware.get_zwischenziel(), dummy, ware.get_desc()->get_catg_index(), ware.g_class) : SINT64_MAX_VALUE;

			const sint64 arrival_after_walking_to_destination = welt->get_seconds_to_ticks(welt->walking_time_tenths_from_distance((uint32)straight_line_distance_destination) * 6) + welt->get_ticks();
			const uint16 straight_line_distance_to_next_transfer = shortest_distance(get_init_pos(), ware.get_zwischenziel()->get_next_pos(get_next_pos(ware.get_zwischenziel()->get_basis_pos())));
			const sint64 arrival_after_walking_to_next_transfer = welt->get_seconds_to_ticks(welt->walking_time_tenths_from_distance((uint32)straight_line_distance_to_next_transfer) * 6) + welt->get_ticks();

			sint64 extra_time_to_ultimate_destination = 0;
			if(best_arrival_time_transfer < SINT64_MAX_VALUE)
			{
				// This cannot be evaluated properly if we cannot get the arrival time.
				if(best_arrival_time_destination_stop < best_arrival_time_transfer)
				{
					ware.set_zwischenziel(ware.get_ziel());
					best_arrival_time_transfer = best_arrival_time_destination_stop;
					const uint16 distance_destination_stop_to_destination = shortest_distance(ware.get_zielpos(), ware.get_ziel()->get_next_pos(ware.get_zielpos()));
					extra_time_to_ultimate_destination = welt->get_seconds_to_ticks(welt->walking_time_tenths_from_distance((uint32)distance_destination_stop_to_destination) * 6);
				}

				if(destination_is_within_coverage && arrival_after_walking_to_destination < best_arrival_time_transfer + extra_time_to_ultimate_destination)
				{
					add_to_waiting_list(ware, calc_ready_time(ware, false));
					return;
				}

				if(arrival_after_walking_to_next_transfer < best_arrival_time_transfer)
				{
					goto walking;
				}
			}
		}

		if (!get_preferred_convoy(ware.get_zwischenziel(), 0, ware.get_class()).is_bound()
		    && !get_preferred_line(ware.get_zwischenziel(), 0, ware.get_class()).is_bound())
		{
			// If this is within walking distance of the next transfer, and there is not a faster way there, walk there.
		walking:
			const uint16 straight_line_distance_to_next_transfer = shortest_distance(get_init_pos(), ware.get_zwischenziel()->get_next_pos(get_next_pos(ware.get_zwischenziel()->get_basis_pos())));
			pedestrian_t::generate_pedestrians_at(get_basis_pos3d(), ware.menge, welt->get_seconds_to_ticks(welt->walking_time_tenths_from_distance((uint32)straight_line_distance_to_next_transfer) * 6));
			ware.set_last_transfer(self);
			ware.get_zwischenziel()->liefere_an(ware, walked_between_stations + 1);
			return;
		}
	}

	add_to_waiting_list(ware, calc_ready_time(ware, false));
	return;
}


bool haltestelle_t::get_freight_info()
{
	if (resort_freight_info)
	{
		// update only inf absolutely needed ...
		resort_freight_info = false;
		return true;
	}
	return false;
}

void haltestelle_t::show_info()
{
	create_win( new halt_info_t(self), w_info, magic_halt_info + self.get_id() );
}

void haltestelle_t::show_detail()
{
	if (enables) {
		create_win( new halt_detail_t(self), w_info, magic_halt_detail + self.get_id() );
	}
}


/**
 * The nominal monthly maintenance of the buildings in this halt, in
 * thousandths of a Simucent. Every halt building uses the buildings price
 * series; the caller applies that index once.
 */
sint64 haltestelle_t::calc_maintenance() const
{
	sint64 maintenance = 0;
	for(tile_t const& i : tiles ) {
		if(  gebaeude_t* const gb = i.grund->find<gebaeude_t>()  ) {
			maintenance += gb->get_tile()->get_desc()->get_maintenance_milli_nominal();
		}
	}
	return maintenance;
}


/**
 * The staff part of the make-public compensation, in whole Simucents, for the
 * given number of months. Maintenance is indexed by the buildings price series;
 * staff wages are absolute and must not be.
 */
static sint64 calc_make_public_staff_charge(karte_t *world, const building_desc_t *desc, sint64 months)
{
	const sint64 hundredths = desc->get_staff_cost_hundredths(world->get_timeline_year_month());
	const sint64 adjusted = world->calc_adjusted_monthly_figure(hundredths * months);
	return adjusted >= 0 ? (adjusted + 50) / 100 : (adjusted - 50) / 100;
}


// changes this to a public transfer exchange stop
bool haltestelle_t::make_public_and_join(player_t *player)
{
	player_t *public_owner = welt->get_public_player();
	const bool compensate = player == public_owner;
	slist_tpl<halthandle_t> joining;

	// only something to do if not yet owner ...
	if(owner != public_owner)
	{
		// First run through to see if we can afford this.
		sint64 total_charge = 0;
		for(tile_t const& i : tiles) {
			grund_t* const gr = i.grund;
			gebaeude_t* gb = gr->find<gebaeude_t>();
			if(gb)
			{
				const building_desc_t* desc = gb->get_tile()->get_desc();
				// Every building uses the buildings series. The amount is
				// nominal, so apply the index once for the charge estimate.
				const sint64 costs = desc->get_maintenance_milli_nominal();
				const sint64 months = compensate ? 1 : welt->get_settings().cst_make_public_months;
				total_charge += welt->get_inflation_adjusted_price(
					welt->get_timeline_year_month(),
					welt->calc_adjusted_monthly_figure(costs * months),
					price_type::buildings);
				if (gb->is_staff_booked())
				{
					// Staff is a whole-building cost; only the booking tile adds it.
					// Keep the running total in thousandths of a Simucent so the
					// maintenance part is not rounded per building.
					total_charge += calc_make_public_staff_charge(welt, desc, months) * MAINTENANCE_MILLI_SCALE;
				}
				if(!player->can_afford(total_charge / MAINTENANCE_MILLI_SCALE))
				{
					// We can't afford this.  Bail out.
					return false;
				}
			}
		}
		// Now run through to actually transfer ownership
		// and recalculate maintenance; must do maintenance here, not above,
		// in order to properly assign it by waytype
		for(tile_t const& i : tiles) {
			grund_t* const gr = i.grund;
			gebaeude_t* gb = gr->find<gebaeude_t>();
			if(gb)
			{
				player_t *gb_player = gb->get_owner();
				const building_desc_t* desc = gb->get_tile()->get_desc();
				const sint64 costs = desc->get_maintenance_milli_nominal();
				const sint64 months = compensate ? 1 : welt->get_settings().cst_make_public_months;
				player_t::add_maintenance( gb_player, -costs, MS_BUILDINGS, gb->get_waytype() );
				gb->transfer_staff(gb_player, public_owner);
				gb->set_owner(public_owner);
				gb->set_flag(obj_t::dirty);
				player_t::add_maintenance(public_owner, costs, MS_BUILDINGS, gb->get_waytype() );
				const sint64 charge = welt->get_inflation_adjusted_price(
					welt->get_timeline_year_month(),
					welt->calc_adjusted_monthly_figure(costs * months),
					price_type::buildings) / MAINTENANCE_MILLI_SCALE
					+ (gb->is_staff_booked() ? calc_make_public_staff_charge(welt, desc, months) : 0);
				if(!compensate)
				{
					// Player is voluntarily turning this over to the public player:
					// pay a fee for the public player for future maintenance.
					player_t::book_construction_costs(player,         -charge, get_basis_pos(), gb->get_waytype());
					player_t::book_construction_costs(public_owner, charge, koord::invalid, gb->get_waytype());
				}
				else
				{
					// The public player itself is acquiring this stop compulsorily, so pay compensation.
					player_t::book_construction_costs(player, -charge, get_basis_pos(), gb->get_waytype());
					player_t::book_construction_costs(owner, charge, koord::invalid, gb->get_waytype());
				}
			}
			// ok, valid start, now we can join them
			// First search the same square
			const planquadrat_t *pl = welt->access(gr->get_pos().get_2d());
			for(  uint8 i=0;  i < pl->get_boden_count();  i++  ) {
				halthandle_t my_halt = pl->get_boden_bei(i)->get_halt();
				if(  my_halt.is_bound()  &&  my_halt->get_owner()==public_owner  &&  !joining.is_contained(my_halt)  ) {
					joining.append(my_halt);
				}
			}
			// Now neighboring squares
			for( uint8 i=0;  i<8;  i++  ) {
				const planquadrat_t *pl2 = welt->access(gr->get_pos().get_2d()+koord::neighbours[i]);
				if(  pl2  ) {
					for(  uint8 i=0;  i < pl2->get_boden_count();  i++  ) {
						halthandle_t my_halt = pl2->get_boden_bei(i)->get_halt();
						if(  my_halt.is_bound()  &&  my_halt->get_owner()==public_owner  &&  !joining.is_contained(my_halt)  ) {
							joining.append(my_halt);
						}
					}
				}
			}
		}
		owner->book_stop_number(-1);
		// transfer ownership
		owner = public_owner;
		owner->book_stop_number(1);
	}

	// set name to name of first public stop
	if(  !joining.empty()  ) {
		set_name( joining.front()->get_name());
	}

	while(!joining.empty()) {
		// join this halt with me
		halthandle_t halt = joining.remove_first();

		// now with the second stop
		while(  halt.is_bound()  &&  halt!=self  ) {
			// add statistics
			for(  int month=0;  month<MAX_MONTHS;  month++  ) {
				for(  int type=0;  type<MAX_HALT_COST;  type++  ) {
					financial_history[month][type] += halt->financial_history[month][type];
					halt->financial_history[month][type] = 0;	// to avoid counting twice
				}
			}

			// we always take the first remaining tile and transfer it => more safe
			koord3d t = halt->get_basis_pos3d();
			grund_t *gr = welt->lookup(t);
			gebaeude_t* gb = gr->find<gebaeude_t>();
			if(gb) {
				// there are also water tiles, which may not have a building
				player_t *gb_player=gb->get_owner();
				if(public_owner!=gb_player) {
					const building_desc_t *desc = gb->get_tile()->get_desc();
					const sint64 costs = desc->get_maintenance_milli_nominal();
					const sint64 months = welt->get_settings().cst_make_public_months;

					player_t::add_maintenance( gb_player, -costs, MS_BUILDINGS, gb->get_waytype() );
					gb->transfer_staff(gb_player, public_owner);

					const sint64 charge = welt->get_inflation_adjusted_price(
						welt->get_timeline_year_month(),
						welt->calc_adjusted_monthly_figure(costs * months),
						price_type::buildings) / MAINTENANCE_MILLI_SCALE
						+ (gb->is_staff_booked() ? calc_make_public_staff_charge(welt, desc, months) : 0);
					player_t::book_construction_costs(gb_player,         charge, gr->get_pos().get_2d(), gb->get_waytype());
					player_t::book_construction_costs(public_owner, -charge, koord::invalid, gb->get_waytype());

					gb->set_owner(public_owner);
					gb->set_flag(obj_t::dirty);
					player_t::add_maintenance(public_owner, costs, MS_BUILDINGS, gb->get_waytype() );
				}
			}
			// transfer tiles to us
			halt->rem_grund(gr);
			add_grund(gr);
			// and check for existence
			if(!halt->existiert_in_welt()) {
				// transfer goods
				halt->transfer_goods(self);

				destroy(halt);
			}
		}
	}

	// tell the world of it ...
	if(  player->get_player_nr()!=1  &&  env_t::networkmode  ) {
		cbuffer_t buf;
		buf.printf( translator::translate("%s at (%i,%i) now public stop."), get_name(), get_basis_pos().x, get_basis_pos().y );
		welt->get_message()->add_message( buf, get_basis_pos(), message_t::ai, PLAYER_FLAG|player->get_player_nr(), IMG_EMPTY );
	}

	recalc_station_type();
	return true;
}


void haltestelle_t::transfer_goods(halthandle_t halt)
{
	if (!self.is_bound() || !halt.is_bound()) {
		return;
	}
	// transfer goods to halt
	for(uint8 i=0; i<goods_manager_t::get_max_catg_index(); i++) {
		const vector_tpl<ware_t> * warray = cargo[i];
		if (warray) {
			for(ware_t const& j : *warray) {
				halt->add_ware_to_halt(j);
			}
			delete cargo[i];
			cargo[i] = NULL;
		}
	}
}


// private helper function for recalc_station_type()
void haltestelle_t::add_to_station_type( grund_t *gr )
{
	// init in any case ...
	if(  tiles.empty()  ) {
		capacity[0] = 0;
		capacity[1] = 0;
		capacity[2] = 0;
		enables = 0;
		station_type = invalid;
	}

	const gebaeude_t* gb = gr->find<gebaeude_t>();
	const building_desc_t *desc=gb?gb->get_tile()->get_desc():NULL;

	if(gr->is_water() && gb) {
		// may happen around oil rigs and so on
		station_type |= dock;
		// for water factories
		if(desc) {
			// enabled the matching types
			enables |= desc->get_enabled();
			if (welt->get_settings().is_separate_halt_capacities()) {
				if(desc->get_enabled()&1) {
					capacity[0] += desc->get_capacity();
				}
				if(desc->get_enabled()&2) {
					capacity[1] += desc->get_capacity();
				}
				if(desc->get_enabled()&4) {
					capacity[2] += desc->get_capacity();
				}
			}
			else {
				// no separate capacities: sum up all
				capacity[0] += desc->get_capacity();
				capacity[2] = capacity[1] = capacity[0];
			}
		}
		return;
	}

	if(desc==NULL) {
		// no desc, but solid ground?!?
		dbg->error("haltestelle_t::get_station_type()","ground belongs to halt but no desc?");
		return;
	}
	//if(desc) DBG_DEBUG("haltestelle_t::get_station_type()","desc(%p)=%s",desc,desc->get_name());

	// there is only one loading bay ...
	switch (desc->get_type()) {
		case building_desc_t::dock:
		case building_desc_t::flat_dock: station_type |= dock;         break;

		// two ways on ground can only happen for tram tracks on streets, there buses and trams can stop
		case building_desc_t::generic_stop:
			switch (desc->get_extra()) {
				case road_wt:
					station_type |= (desc->get_enabled()&3)!=0 ? busstop : loadingbay;
					if (gr->has_two_ways()) { // tram track on street
						station_type |= tramstop;
					}
					break;
				case water_wt:       station_type |= dock;            break;
				case air_wt:         station_type |= airstop;         break;
				case monorail_wt:    station_type |= monorailstop;    break;
				case track_wt:       station_type |= railstation;     break;
				case tram_wt:
					station_type |= tramstop;
					if (gr->has_two_ways()) { // tram track on street
						station_type |= (desc->get_enabled()&3)!=0 ? busstop : loadingbay;
					}
					break;
				case maglev_wt:      station_type |= maglevstop;      break;
				case narrowgauge_wt: station_type |= narrowgaugestop; break;
				default: ;
			}
			break;
		default: ;
	}

	// enabled the matching types
	enables |= desc->get_enabled();
	if (welt->get_settings().is_separate_halt_capacities()) {
		if(desc->get_enabled()&1) {
			capacity[0] += desc->get_capacity();
		}
		if(desc->get_enabled()&2) {
			capacity[1] += desc->get_capacity();
		}
		if(desc->get_enabled()&4) {
			capacity[2] += desc->get_capacity();
		}
	}
	else {
		// no separate capacities: sum up all
		capacity[0] += desc->get_capacity();
		capacity[2] = capacity[1] = capacity[0];
	}
}

void haltestelle_t::get_wait_comfort(uint8 g_class, uint16 &maximum_comfortable_wait, uint16 &maximum_tolerable_wait) const
{
	struct comfort_building_t
	{
		uint16 maximum_comfortable_wait;
		uint16 maximum_tolerable_wait;
		uint16 comfort_capacity;
	};

	vector_tpl<comfort_building_t> buildings;
	slist_tpl<gebaeude_t *> seen;
	uint16 best_tolerable_wait = 0;
	bool has_limited_capacity = false;

	for (tile_t const &tile : tiles)
	{
		gebaeude_t *building = tile.grund->get_building();
		if (building == NULL)
		{
			continue;
		}
		bool duplicate = false;
		for (gebaeude_t *other : seen)
		{
			if (other->is_same_building(building))
			{
				duplicate = true;
				break;
			}
		}
		if (duplicate)
		{
			continue;
		}
		seen.append(building);

		const building_desc_t *desc = building->get_tile()->get_desc();
		if (desc == NULL || (desc->get_enabled() & PAX) == 0)
		{
			continue;
		}

		comfort_building_t entry;
		entry.maximum_comfortable_wait = desc->get_maximum_comfortable_wait();
		entry.maximum_tolerable_wait = desc->get_maximum_tolerable_wait();
		if (entry.maximum_comfortable_wait == 0)
		{
			entry.maximum_comfortable_wait = 1800;
		}
		if (entry.maximum_tolerable_wait == 0)
		{
			entry.maximum_tolerable_wait = (uint16)min(65535u, (uint32)entry.maximum_comfortable_wait * 3u);
		}
		entry.comfort_capacity = desc->get_comfort_capacity();
		if (entry.comfort_capacity != 0)
		{
			has_limited_capacity = true;
		}
		if (entry.maximum_tolerable_wait > best_tolerable_wait)
		{
			best_tolerable_wait = entry.maximum_tolerable_wait;
		}
		buildings.append(entry);
	}

	if (buildings.empty())
	{
		maximum_comfortable_wait = 1800;
		maximum_tolerable_wait = 5400;
		return;
	}

	// Best comfort first. The number of buildings is small, so a simple
	// selection sort is adequate.
	for (uint32 i = 0; i < buildings.get_count(); i++)
	{
		for (uint32 j = i + 1; j < buildings.get_count(); j++)
		{
			if (buildings[j].maximum_comfortable_wait > buildings[i].maximum_comfortable_wait)
			{
				const comfort_building_t temp = buildings[i];
				buildings[i] = buildings[j];
				buildings[j] = temp;
			}
		}
	}

	// With unlimited comfort capacity the waiting count cannot change the
	// result, so avoid reading the cargo list at all.
	if (!has_limited_capacity)
	{
		maximum_comfortable_wait = buildings[0].maximum_comfortable_wait;
		maximum_tolerable_wait = best_tolerable_wait;
		return;
	}

	// The waiting count is read without a mutex. Every main-thread change to
	// the waiting lists (check_transferring_cargoes, haltestelle_t::step and
	// the factory step's recall_ware call) runs inside karte_t::step, which
	// awaits the path explorer at the start of the step; the explorer is
	// started only at the end of the step, after those changes, and sync_step
	// does not change the waiting lists. The count is therefore a consistent
	// snapshot of the last completed step, used only to choose the stop's
	// effective comfort for the next route refresh.
	const uint32 waiting = get_ware_summe(goods_manager_t::passengers, g_class);
	if (waiting == 0)
	{
		maximum_comfortable_wait = buildings[0].maximum_comfortable_wait;
		maximum_tolerable_wait = best_tolerable_wait;
		return;
	}

	uint32 remaining = waiting;
	uint64 sum_comfortable = 0;
	uint64 sum_tolerable = 0;

	for (uint32 i = 0; i < buildings.get_count() && remaining > 0; i++)
	{
		const uint32 allocated = buildings[i].comfort_capacity == 0
			? remaining
			: min(remaining, (uint32)buildings[i].comfort_capacity);
		sum_comfortable += (uint64)allocated * buildings[i].maximum_comfortable_wait;
		sum_tolerable += (uint64)allocated * buildings[i].maximum_tolerable_wait;
		remaining -= allocated;
	}

	if (remaining > 0)
	{
		const uint16 overcrowded_comfortable = welt->get_settings().max_comfortable_wait_overcrowded;
		sum_comfortable += (uint64)remaining * overcrowded_comfortable;
		// Overcrowding does not change the maximum tolerable waiting time.
		sum_tolerable += (uint64)remaining * best_tolerable_wait;
	}

	maximum_comfortable_wait = (uint16)(sum_comfortable / waiting);
	maximum_tolerable_wait = (uint16)(sum_tolerable / waiting);
}

uint16 haltestelle_t::get_maximum_comfortable_wait(uint8 g_class) const
{
	uint16 maximum_comfortable_wait;
	uint16 maximum_tolerable_wait;
	get_wait_comfort(g_class, maximum_comfortable_wait, maximum_tolerable_wait);
	return maximum_comfortable_wait;
}

uint16 haltestelle_t::get_maximum_tolerable_wait(uint8 g_class) const
{
	uint16 maximum_comfortable_wait;
	uint16 maximum_tolerable_wait;
	get_wait_comfort(g_class, maximum_comfortable_wait, maximum_tolerable_wait);
	return maximum_tolerable_wait;
}

/*
 * recalculated the station type(s)
 * since it iterates over all ground, this is better not done too often, because line management and station list
 * queries this information regularly; Thus, we do this, when adding new ground
 * This recalculates also the capacity from the building levels ...
 */
void haltestelle_t::recalc_station_type()
{
	capacity[0] = 0;
	capacity[1] = 0;
	capacity[2] = 0;
	enables = 0;
	station_type = invalid;

	// iterate over all tiles
	for(tile_t const& i : tiles) {
		grund_t* const gr = i.grund;
		add_to_station_type( gr );
	}
	// and set halt info again
	for(tile_t const& i : tiles) {
		i.grund->set_halt( self );
	}
	recalc_status();
}

// necessary to load pre0.99.13 savegames
void warenziel_rdwr(loadsave_t *file)
{
	koord ziel;
	ziel.rdwr(file);
	char tn[256];
	file->rdwr_str(tn, lengthof(tn));
}

void haltestelle_t::rdwr(loadsave_t *file)
{
	xml_tag_t h( file, "haltestelle_t" );

	sint32 owner_n;
	koord3d k;
	// will restore halthandle_t after loading
	if(file->is_version_atleast(110, 6)) {
		if(file->is_saving()) {
			if(!self.is_bound())
			{
				// Something has gone a bit wrong here, as the handle to self is not bound.
				// Disabled, as this is apparently undefined.
				/*if(!this)
				{
					// Probably superfluous, but best to be sure that this is really not a dud pointer.
					dbg->error("void haltestelle_t::rdwr(loadsave_t *file)", "Handle to self not bound when saving a halt");
					return;
				}*/
				if(self.get_rep() != this)
				{
					uint16 id = self.get_id();
					self = halthandle_t(this, id);
				}
			}
			uint16 halt_id = self.is_bound() ? self.get_id() : 0;
			file->rdwr_short(halt_id);
		}
		else
		{
			uint16 halt_id;
			file->rdwr_short(halt_id);
			self.set_id(halt_id);
			if((file->get_extended_version() >= 10 || file->get_extended_version() == 0) && halt_id != 0)
			{
				self = halthandle_t(this, halt_id);
			}
			else
			{
				self = halthandle_t(this);
			}
		}
	}
	else
	{
		if (file->is_loading())
		{
			self = halthandle_t(this);
		}
	}

	if(file->is_saving()) {
		owner_n = welt->sp2num( owner );
	}

	if(file->is_version_less(99, 8)) {
		init_pos.rdwr( file );
	}
	file->rdwr_long(owner_n);

	if(file->is_version_less(88, 6)) {
		bool dummy;
		file->rdwr_bool(dummy); // pax
		file->rdwr_bool(dummy); // mail
		file->rdwr_bool(dummy); // ware
	}

	if(file->is_loading()) {
		owner = welt->get_player(owner_n);
		if (!owner) {
			dbg->fatal("haltestelle_t::rdwr", "Halt (%hu) has no owner!", self.get_id());
		}

		k.rdwr( file );
		while(k!=koord3d::invalid) {
			grund_t *gr = welt->lookup(k);
			if(!gr) {
				dbg->error("haltestelle_t::rdwr()", "invalid position %s", k.get_str() );
				gr = welt->lookup_kartenboden(k.get_2d());
				if(gr)
				{
					dbg->error("haltestelle_t::rdwr()", "setting to %s", gr->get_pos().get_str() );
				}
			}
			// during loading and saving halts will be referred by their base position
			// so we may already be defined ...
			if(gr && gr->get_halt().is_bound()) {
				dbg->warning( "haltestelle_t::rdwr()", "bound to ground twice at (%i,%i)!", k.x, k.y );
			}
			// prissi: now check, if there is a building -> we allow no longer ground without building!
			const gebaeude_t* gb = gr ? gr->find<gebaeude_t>() : NULL;
			const building_desc_t *desc=gb ? gb->get_tile()->get_desc():NULL;
			if(desc)
			{
				add_grund( gr, false /*do not relink factories now*/, !(file->get_extended_version() >= 13 || file->get_extended_revision() >= 21) /*do not recalculate nearby halts now unless loading an older version*/  );
				// Factories will be re-linked on loading
			}
			else {
				dbg->warning("haltestelle_t::rdwr()", "will no longer add ground without building at %s!", k.get_str() );
			}
			k.rdwr( file );
		}
	}
	else {
		for(tile_t const& i : tiles) {
			k = i.grund->get_pos();
			k.rdwr( file );
		}
		k = koord3d::invalid;
		k.rdwr( file );
	}

	// BG, 07-MAR-2010: the number of goods categories has to be read from the savegame,
	// as goods and categories can be added by the user and thus do not depend on file
	// version and therefore not predicatable by simutrans.

	uint8 max_catg_count_game = goods_manager_t::get_max_catg_index();
	uint8 max_catg_count_file = max_catg_count_game;

	if(file->get_extended_version() >= 11)
	{
		// Version 11 and above - the maximum category count is saved with the game.
		file->rdwr_byte(max_catg_count_file);
	}

	init_pos = tiles.empty() ? koord::invalid : tiles.front().grund->get_pos().get_2d();
	if(file->is_saving())
	{
		const char *s;
		for(unsigned i=0; i<max_catg_count_file; i++)
		{
			vector_tpl<ware_t> *warray = cargo[i];
			uint32 ware_count = 1;

			if(warray) {
				s = "y"; // needs to be non-empty
				file->rdwr_str(s);
				bool has_uint16_count;
				if(  file->is_version_less(112, 3) || file->get_extended_version() <= 10  ) {
					const uint32 count = warray->get_count();
					uint16 short_count = min(count, 65535u);
					file->rdwr_short(short_count);
					has_uint16_count = true;
				}
				else
				{
					// Extended version 11 and above - very large/busy halts might
					// have a count > 65535, so use the proper uint32 value.

					// In previous versions, the use of "short" lead to corrupted saved
					// games when the value was larger than 32,767.

					uint32 count = warray->get_count();
					file->rdwr_long(count);
					has_uint16_count = false;
				}
				for(ware_t & ware : *warray) {
					if(has_uint16_count && ware_count++ > 65535)
					{
						// Discard ware packets > 65535 if the version is < 11, as trying
						// to save greater than this number will corrupt the save.
						ware.menge = 0;
					}
					else
					{
						ware.rdwr(file);
					}
				}
			}
		}
		s = "";
		file->rdwr_str(s);

	}
	else
	{
		// restoring all goods in the station
		char s[256];
		file->rdwr_str(s, lengthof(s));
		while(*s) {
			uint32 count;
			if(  file->is_version_less(112, 3)  || (file->get_extended_version() > 0 && file->get_extended_version() <= 10)  ) {
				uint16 scount;
				file->rdwr_short(scount);
				count = scount;
			}
			else {
				file->rdwr_long(count);
			}
            //Note: in case of count==0, we won't enter the loop anyway, so no need to exclude that case explicitly.
            for(  uint32 i = 0;  i < count;  i++  ) {
                // add to internal storage (use this function, since the old categories were different)
                ware_t ware(file);
                if( ware.get_desc() && ware.menge>0 && welt->is_within_limits(ware.get_zielpos()) ) {
                    add_ware_to_halt(ware, true);
                    /*
                     * It's very easy for in-transit information to get corrupted,
                     * if an intermediate program version fails to compute it right.
                     * So *always* compute it fresh.
                     */
                    fabrik_t::update_transit( ware, true );
                }
                else if(  ware.menge>0  )
                {
                    if(  ware.get_desc()  ) {
                        dbg->error( "haltestelle_t::rdwr()", "%i of %s to %s ignored!", ware.menge, ware.get_name(), ware.get_zielpos().get_str() );
                    }
                    else {
                        dbg->error( "haltestelle_t::rdwr()", "%i of unknown to %s ignored!", ware.menge, ware.get_zielpos().get_str() );
                    }
                }
            }
			file->rdwr_str(s, lengthof(s));
		}

		// old games save the list with stations
		// however, we have to rebuilt them anyway for the new format
		if(file->is_version_less(99, 13)) {
			uint16 count;
			file->rdwr_short(count);

			for(int i=0; i<count; i++)
			{
				if(file->is_loading())
				{
					warenziel_rdwr(file);

					char dummy[256];
					file->rdwr_str(dummy,256);
				}
			}

		}
	}

	if (file->get_extended_version() >= 5)
	{
		const int halt_records = file->is_version_ex_atleast(14,49) ? MAX_HALT_COST : file->is_version_ex_atleast(14,9) ? 11 : 9;
		for (int j = 0; j < halt_records; j++)
		{
			if (((file->get_extended_version() == 14 && file->get_extended_revision() < 5) || file->get_extended_version() < 14) && j==8)
			{
				break;
			}
			for (int k = MAX_MONTHS - 1; k >= 0; k--)
			{
				file->rdwr_longlong(financial_history[k][j]);
				if (file->is_version_ex_less(14,49) && j== HALT_COMMUTERS && file->is_loading()) {
					financial_history[k][j] = 0;
				}
			}
		}
	}
	else
	{
		// Earlier versions did not have pax_too_slow and pax_too_waiting
		for (int j = 0; j < 8 /*MAX_HALT_COST*/; j++)
		{
			for (int k = MAX_MONTHS - 1; k >= 0; k--)
			{
				if(j == 7)
				{
					// Walked passengers in Standard
					// (Extended stores these in cities, not stops)
					if(  file->is_version_atleast(111, 1)  ) {
						sint64 dummy = 0;
						file->rdwr_longlong(dummy);
					}
					else
					{
						continue;
					}
				}
				else
				{
					file->rdwr_longlong(financial_history[k][j]);
				}
			}
		}
		for (int k = MAX_MONTHS - 1; k >= 0; k--)
		{
			if( file->is_loading() ) {
				for( uint8 l = HALT_TOO_SLOW; l<MAX_HALT_COST; l++ )
				{
					financial_history[k][l] = 0;
				}
			}
		}
	}

	if(file->get_extended_version() >= 2)
	{
		for(int i = 0; i < max_catg_count_file; i ++)
		{
			if(file->is_saving())
			{
				uint8 passenger_classes;
				uint8 mail_classes;

				if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 22)
				{
					passenger_classes = goods_manager_t::passengers->get_number_of_classes();
					mail_classes = goods_manager_t::mail->get_number_of_classes();

					file->rdwr_byte(passenger_classes);
					file->rdwr_byte(mail_classes);
				}
				else
				{
					passenger_classes = 1;
					mail_classes = 1;
				}

				uint8 class_count_this_catg;
				if (i == goods_manager_t::INDEX_PAS)
				{
					class_count_this_catg = passenger_classes;
				}
				else if (i == goods_manager_t::INDEX_MAIL)
				{
					class_count_this_catg = mail_classes;
				}
				else
				{
					class_count_this_catg = 1;
				}

				for (uint8 j = 0; j < class_count_this_catg; j++)
				{
					uint16 halts_count;
					halts_count = waiting_times[i][j]->get_count();
					file->rdwr_short(halts_count);
					halthandle_t halt;

					for(auto iter : *waiting_times[i][j])
					{
						uint16 id = iter.key;

						if (file->get_extended_version() >= 10)
						{
							file->rdwr_short(id);
						}
						else
						{
							halt.set_id(id);
							koord save_koord = koord::invalid;
							if (halt.is_bound())
							{
								save_koord = halt->get_basis_pos();
							}
							save_koord.rdwr(file);
						}

						uint8 waiting_time_count = iter.value.times.get_count();
						file->rdwr_byte(waiting_time_count);
						// We cannot use C++11 ranged for here as the fixed_list_tpl does not support it.
						for (uint32 i = 0; i < iter.value.times.get_count(); i++)
						{
							auto time = iter.value.times[i];
							// Store each waiting time
							if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 14)
							{
								file->rdwr_long(time);
							}
							else
							{
								uint32 ct = time;
								if (ct == UINT32_MAX_VALUE)
								{
									ct = 65535;
								}
								else if (ct > 65534)
								{
									ct = 65534;
								}
								uint16 current_time = (uint16)ct;
								file->rdwr_short(current_time);
							}
						}

						if (file->get_extended_version() >= 9)
						{
							waiting_time_set wt = iter.value;
							file->rdwr_byte(wt.month);
						}
					}
					halt.set_id(0);
				}
			}

			else // Loading
			{
				uint8 passenger_classes;
				uint8 mail_classes;

				if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 22)
				{
					file->rdwr_byte(passenger_classes);
					file->rdwr_byte(mail_classes);
				}
				else
				{
					passenger_classes = 1;
					mail_classes = 1;
				}

				uint8 class_count_this_catg;
				uint8 actual_class_count_this_catg;

				if (i == goods_manager_t::INDEX_PAS)
				{
					class_count_this_catg = passenger_classes;
					actual_class_count_this_catg = goods_manager_t::passengers->get_number_of_classes();
				}
				else if (i == goods_manager_t::INDEX_MAIL)
				{
					class_count_this_catg = mail_classes;
					actual_class_count_this_catg = goods_manager_t::mail->get_number_of_classes();
				}
				else
				{
					class_count_this_catg = 1;
					actual_class_count_this_catg = 1;
				}

				for (uint8 j = 0; j < class_count_this_catg; j++)
				{

					waiting_times[i][j]->clear();
					uint16 halts_count;
					file->rdwr_short(halts_count);
					uint16 id = 0;
					for (uint16 k = 0; k < halts_count; k++)
					{
						if (file->get_extended_version() >= 10)
						{
							file->rdwr_short(id);
						}
						else
						{
							// Extended versions 2-9, loading
							koord halt_position;
							halt_position.rdwr(file);
							const planquadrat_t* plan = welt->access(halt_position);
							if (plan)
							{
								for (uint8 i = 0; i < plan->get_boden_count(); i++) {
									halthandle_t my_halt = plan->get_boden_bei(i)->get_halt();
									if (my_halt.is_bound()) {
										// Stop at first halt found (always prefer ground level)
										id = my_halt.get_id();
										break;
									}
								}
							}
						}

						fixed_list_tpl<uint32, 32> list;
						uint8 month;
						waiting_time_set set;
						uint8 waiting_time_count;
						file->rdwr_byte(waiting_time_count);
						for (uint8 j = 0; j < waiting_time_count; j++)
						{
							uint32 current_time;
							if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 14)
							{
								file->rdwr_long(current_time);
							}
							else
							{
								uint16 old_current_time;
								file->rdwr_short(old_current_time);
								if (old_current_time == 65535)
								{
									current_time = UINT32_MAX_VALUE;
								}
								else
								{
									current_time = (uint32)old_current_time;
								}
							}
							list.add_to_tail(current_time);
						}
						if (file->get_extended_version() >= 9)
						{
							file->rdwr_byte(month);
						}
						else
						{
							month = 0;
						}
						set.month = month;
						set.times = list;

						// Discard the data if we have fewer classes than the savegame
						if (j < actual_class_count_this_catg){
							waiting_times[i][j]->put(id, set);
						}
					}
				}
			}
		}

		if(file->get_extended_version() > 0 && file->get_extended_version() < 3)
		{
			uint16 old_paths_timestamp = 0;
			uint16 old_connexions_timestamp = 0;
			bool old_reschedule = false;
			file->rdwr_short(old_paths_timestamp);
			file->rdwr_short(old_connexions_timestamp);
			file->rdwr_bool(old_reschedule);
		}
		else if(file->get_extended_version() > 0 && file->get_extended_version() < 10)
		{
			for(short i = 0; i < max_catg_count_file; i ++)
			{
				sint16 dummy;
				bool dummy_2;
				file->rdwr_short(dummy);
				file->rdwr_short(dummy);
				file->rdwr_bool(dummy_2);
			}
		}
	}

	if(  file->get_extended_version() >=9 && file->is_version_atleast(110, 0)  ) {
		file->rdwr_bool(do_alternative_seats_calculation);
	}

	if(file->get_extended_version() >= 10)
	{
		if(file->is_saving())
		{
			uint32 count = halts_within_walking_distance.get_count();
			file->rdwr_long(count);
			for(auto halt_within_walking_distance : halts_within_walking_distance)
			{
				halt_within_walking_distance.rdwr(file);
			}
		}
		else
		{
			// Loading
			uint32 count = 0;
			file->rdwr_long(count);
			halthandle_t halt;
			for(uint32 n = 0; n < count; n ++)
			{
				halt.rdwr(file);
				add_halt_within_walking_distance(halt);
			}
		}
		if(  file->is_version_atleast(111, 2)  ) {
			file->rdwr_byte(control_towers);
		}
	}
	else
	{
		if(file->is_loading())
		{
			check_nearby_halts();
		}
	}

	if(file->get_extended_version() >= 11)
	{
		if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 14)
		{
			file->rdwr_long(transfer_time);
		}
		else
		{
			uint16 old_tt = std::min(transfer_time, 0xFFFFu);
			file->rdwr_short(old_tt);
			if (old_tt == 0xFFFFu)
			{
				transfer_time = UINT32_MAX_VALUE;
			}
			else
			{
				transfer_time = (uint32)old_tt;
			}
		}
	}

	if(file->get_extended_version() >= 12 || (file->is_version_atleast(112, 7) && file->get_extended_version() >= 11))
	{
		file->rdwr_byte(check_waiting);
	}
	else
	{
		check_waiting = 0;
	}

	if(file->get_extended_version() >= 12)
	{
		// Load/save the estimated arrival and departure times.
		uint16 convoy_id;
		sint64 time;

		if(file->is_saving())
		{
			// These should probably be the same, but there is no harm in a little redundancy just in case.
			uint32 arrival_count = estimated_convoy_arrival_times.get_count();
			uint32 departure_count = estimated_convoy_departure_times.get_count();

			file->rdwr_long(arrival_count);
			file->rdwr_long(departure_count);

			for(auto const iter : estimated_convoy_arrival_times)
			{
				convoy_id = iter.key;
				time = iter.value;
				file->rdwr_short(convoy_id);
				file->rdwr_longlong(time);
			}

			for (auto const iter : estimated_convoy_departure_times)
			{
				convoy_id = iter.key;
				time = iter.value;
				file->rdwr_short(convoy_id);
				file->rdwr_longlong(time);
			}
		}

		if(file->is_loading())
		{
			estimated_convoy_arrival_times.clear();
			estimated_convoy_departure_times.clear();

			uint32 arrival_count;
			uint32 departure_count;

			file->rdwr_long(arrival_count);
			file->rdwr_long(departure_count);

			for(uint32 i = 0; i < arrival_count; i++)
			{
				file->rdwr_short(convoy_id);
				file->rdwr_longlong(time);
				estimated_convoy_arrival_times.put(convoy_id, time);
			}

			for(uint32 i = 0; i < departure_count; i++)
			{
				file->rdwr_short(convoy_id);
				file->rdwr_longlong(time);
				estimated_convoy_departure_times.put(convoy_id, time);
			}
		}
	}

	if((file->get_extended_version() >= 12 && file->get_extended_revision() >= 11) || file->get_extended_version() >= 13)
	{
		uint32 station_signals_count = station_signals.get_count();
		file->rdwr_long(station_signals_count);
		if(file->is_loading())
		{
			station_signals.clear();
		}
		for(uint32 n = 0; n < station_signals_count; n++)
		{
			if(file->is_saving())
			{
				station_signals[n].rdwr(file);
			}
			else
			{
				// Loading
				koord3d k;
				k.rdwr(file);
				if(get_halt(k, get_owner()).is_bound())
				{
					station_signals.append(k);
				}
			}
		}

		for(sint32 i = 0; i < 4; i ++)
		{
			file->rdwr_longlong(train_last_departed[i]);
		}
	}
	else
	{
		for(sint32 i = 0; i < 4; i ++)
		{
			train_last_departed[i] = 0;
		}
		station_signals.clear();
	}

	if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 15)
	{
		uint32 count;
		sint64 ready;
		ware_t ware;

		if (file->is_saving())
		{
#ifdef MULTI_THREAD
			count = 0;
			for (sint32 i = 0; i < world()->get_parallel_operations() + 2; i++)
			{
				count += transferring_cargoes[i].get_count();
			}
#else
			count = transferring_cargoes[0].get_count();
#endif
		}

		file->rdwr_long(count);
#ifdef MULTI_THREAD
		sint32 po;
		if (file->is_saving())
		{
			po = world()->get_parallel_operations() + 2;
		}
		else
		{
			po = 1;
		}
#else
		const sint32 po = 1;
#endif
		for (sint32 i = 0; i < po; i++)
		{
#ifdef MULTI_THREAD
			if (file->is_saving())
			{
				count = transferring_cargoes[i].get_count();
			}
#endif
			for (uint32 j = 0; j < count; j++)
			{
				if (file->is_saving())
				{
					ready = transferring_cargoes[i][j].ready_time;
					ware = transferring_cargoes[i][j].ware;
				}

				file->rdwr_longlong(ready);
				ware.rdwr(file);

				if (file->is_loading())
				{
				    //Hotfix: ignore excessively long transfer times, as these resulted from a bug bug in one specific nightly version.
				    if(ready - welt->get_ticks() > welt->get_seconds_to_ticks(1<<31)){
                        ready=welt->get_ticks();
				    }
					transferring_cargo_t tc;
					tc.ready_time = ready;
					tc.ware = ware;
					transferring_cargoes[0].append(tc);
					fabrik_t* fab = fabrik_t::get_fab(tc.ware.get_zielpos());
					if (fab)
					{
						fab->update_transit(tc.ware, true);
					}

				}
			}
		}
	}

	// Load/save connexions data for the path explorer.
	if (file->get_extended_version() >= 15 || (file->get_extended_version() >= 14 && file->get_extended_revision() >= 8))
	{
		const uint8 max_categories = goods_manager_t::get_max_catg_index();
		const uint8 max_classes = max(goods_manager_t::passengers->get_number_of_classes(), goods_manager_t::mail->get_number_of_classes());
		const uint32 current_iteration_limit = (uint32)max_classes * (uint32)max_categories;
		uint32 file_iteration_limit = current_iteration_limit;

		file->rdwr_long(file_iteration_limit);

		if (file->is_loading() && current_iteration_limit != file_iteration_limit)
		{
			// The number of categories or classes in the pakset has changed since loading. We cannot load pathing data and must fall back to reconstructing it.
			path_explorer_t::set_must_refresh_on_loading();
		}

		// The saved block is self-describing: it holds file_iteration_limit
		// count-plus-entries blocks. The data must always be read to keep the
		// file position aligned, even when it is discarded because the pakset
		// changed and a full refresh will replace it.
		const bool discard_connexions = file->is_loading() && path_explorer_t::get_must_refresh_on_loading();

		for (uint32 i = 0; i < file_iteration_limit; i++)
		{
			uint8 tmp_nis = 0;

			if (file->is_saving())
			{
				tmp_nis = non_identical_schedules[i];
			}
			file->rdwr_byte(tmp_nis);
			if (file->is_loading() && !discard_connexions && i < non_identical_schedules.get_count())
			{
				non_identical_schedules[i] = tmp_nis;
			}
		}

		uint16 tmp_idx;

		uint32 tmp_journey_time;
		uint32 tmp_waiting_time;
		uint32 tmp_transfer_time;
		uint32 tmp_comfort_cost = 0;
		uint16 tmp_best_line_idx;
		uint16 tmp_best_convoy_idx;
		uint16 tmp_alternative_seats;

		halthandle_t tmp_halt;

		const uint32 connexion_block_count = file->is_loading() ? file_iteration_limit : current_iteration_limit;
		for (uint32 block = 0; block < connexion_block_count; block++)
		{
			const uint8 catg_index = (uint8)(block / max_classes);
			const uint8 i = (uint8)(block % max_classes);
			uint32 connexions_map_count = 0;
			if (file->is_saving())
			{
				connexions_map_count = (i < goods_manager_t::get_classes_catg_index(catg_index) && connexions[catg_index][i]) ? connexions[catg_index][i]->get_count() : 0;
				file->rdwr_long(connexions_map_count);

				if (connexions_map_count > 0)
				{
					for (const connexion &cnx : *(connexions[catg_index][i]))
					{
						tmp_idx = cnx.halt_id;

						tmp_journey_time = cnx.journey_time;
						tmp_waiting_time = cnx.waiting_time;
						tmp_transfer_time = cnx.transfer_time;
						tmp_comfort_cost = cnx.comfort_cost;
						tmp_best_line_idx = cnx.best_line.get_id();
						tmp_best_convoy_idx = cnx.best_convoy.get_id();
						tmp_alternative_seats = cnx.alternative_seats;

						file->rdwr_short(tmp_idx);
						file->rdwr_long(tmp_journey_time);
						file->rdwr_long(tmp_waiting_time);
						file->rdwr_long(tmp_transfer_time);
						if (file->is_version_ex_atleast(15, 10))
						{
							file->rdwr_long(tmp_comfort_cost);
						}
						file->rdwr_short(tmp_best_convoy_idx);
						file->rdwr_short(tmp_best_line_idx);
						file->rdwr_short(tmp_alternative_seats);
					}
				}
			}

			if (file->is_loading())
			{
				file->rdwr_long(connexions_map_count);
				for (uint32 j = 0; j < connexions_map_count; j++)
				{
					file->rdwr_short(tmp_idx);
					file->rdwr_long(tmp_journey_time);
					file->rdwr_long(tmp_waiting_time);
					file->rdwr_long(tmp_transfer_time);
					if (file->is_version_ex_atleast(15, 10))
					{
						file->rdwr_long(tmp_comfort_cost);
					}
					file->rdwr_short(tmp_best_convoy_idx);
					file->rdwr_short(tmp_best_line_idx);
					file->rdwr_short(tmp_alternative_seats);

					if (!discard_connexions && catg_index < max_categories && i < goods_manager_t::get_classes_catg_index(catg_index))
					{
						connexion tmp_cnx;

						tmp_halt.set_id(tmp_idx);
						tmp_cnx.journey_time = tmp_journey_time;
						tmp_cnx.waiting_time = tmp_waiting_time;
						tmp_cnx.transfer_time = tmp_transfer_time;
						tmp_cnx.comfort_cost = tmp_comfort_cost;
						tmp_cnx.best_line.set_id(tmp_best_line_idx);
						tmp_cnx.best_convoy.set_id(tmp_best_convoy_idx);
						tmp_cnx.alternative_seats = tmp_alternative_seats;

						connexions[catg_index][i]->set(tmp_halt, tmp_cnx);
					}
				}
			}
		}
	}

	if (file->is_version_ex_atleast(15, 0))
	{
		// Load/save laid over vehicles
		if (file->is_saving())
		{
			uint32 laid_over_count = laid_over.get_count();
			file->rdwr_long(laid_over_count);
			for (auto c : laid_over)
			{
				uint16 id = c.get_id();
				file->rdwr_short(id);
			}
		}
		else // Loading
		{
			uint32 laid_over_count;
			file->rdwr_long(laid_over_count);
			for (uint32 i = 0; i < laid_over_count; i++)
			{
				uint16 id;
				file->rdwr_short(id);
				convoihandle_t cnv;
				cnv.set_id(id);
				laid_over.append(cnv);
			}
		}
	}

	// We do not need to save/load the service interval,
	// because this is re-set when the convoys are loaded
	// in any event. However, just to be on the safe side,
	// clear it here.

	service_frequencies.clear();

	// So compute it fresh every time
	calc_transfer_time();
}


void haltestelle_t::finish_rd(bool need_recheck_for_walking_distance)
{
	stale_convois.clear();
	stale_lines.clear();
	// fix good destination coordinates
	for(uint8 i = 0; i < goods_manager_t::get_max_catg_index(); i++)
	{
		if(cargo[i])
		{
			vector_tpl<ware_t> * warray = cargo[i];
			for(ware_t & j : *warray) {
				j.finish_rd(welt);
			}
			// merge identical entries (should only happen with old games)
			const uint32 count = warray->get_count();
			for(uint32 j = 0; j < count; ++j)
			{
				ware_t& warj = (*warray)[j];
				if(warj.menge == 0)
				{
					continue;
				}
				for(uint32 k = j + 1; k < count; ++k)
				{
					ware_t& wark = (*warray)[k];
					if(wark.menge > 0 && warj.can_merge_with(wark))
					{
						warj.menge += wark.menge;
						wark.menge = 0;
					}
				}
			}
		}
	}

	// handle name for old stations which don't exist in kartenboden
	// also recover from stations without tiles (from broken savegames)
	grund_t* bd = welt->lookup(get_basis_pos3d());
	if(bd!=NULL) {

		// what kind of station here?
		recalc_station_type();

		if(  !bd->get_flag(grund_t::has_text)  ) {
			// restore label and bridges
			grund_t* bd_old = welt->lookup_kartenboden(get_basis_pos());
			if(bd_old) {
				// transfer name (if there)
				const char *name = bd->get_text();
				if(name) {
					set_name( name );
					bd_old->set_text( NULL );
				}
				else {
					set_name( "Unknown" );
				}
			}
		}
		else {
			const char *current_name = bd ? bd->get_text() : translator::translate("Invalid stop");
			if(  all_names.get(current_name).is_bound()  &&  fabrik_t::get_fab(get_basis_pos())==NULL  ) {
				// try to get a new name ...
				const char *new_name;
				if(  station_type & airstop  ) {
					new_name = create_name( get_basis_pos(), "Airport" );
				}
				else if(  station_type & dock  ) {
					new_name = create_name( get_basis_pos(), "Dock" );
				}
				else if(  station_type & (railstation|monorailstop|maglevstop|narrowgaugestop)  ) {
					new_name = create_name( get_basis_pos(), "BF" );
				}
				else {
					new_name = create_name( get_basis_pos(), "H" );
				}
				dbg->warning("haltestelle_t::set_name()","name already used: \'%s\' -> \'%s\'", current_name, new_name );
				if(bd)
				{
					bd->set_text( new_name );
				}
				current_name = new_name;
			}
			all_names.set( current_name, self );
		}
	}

	convoihandle_t convoy;
	slist_tpl<uint16> dead_convoys;
	for(auto const iter : estimated_convoy_departure_times)
	{
		convoy.set_id(iter.key);
		if(!convoy.is_bound())
		{
			dead_convoys.append(iter.key);
			continue;
		}

		bool dead = true;
		if (convoy->get_schedule()) {
			for(int i=0; i<convoy->get_schedule()->get_count(); i++) {
				koord3d pos = convoy->get_schedule()->entries[i].pos;
				grund_t *gr = welt->lookup(pos);

				if (gr && gr->get_halt() == self) {
					dead = false;
					break;
				}
			}
		}

		if (dead) {
			dead_convoys.append(iter.key);
		}
	}

	for(auto const iter : estimated_convoy_arrival_times)
	{
		convoy.set_id(iter.key);
		if(!convoy.is_bound())
		{
			dead_convoys.append(iter.key);
			continue;
		}

		bool dead = true;
		if (convoy->get_schedule()) {
			for(int i=0; i<convoy->get_schedule()->get_count(); i++) {
				koord3d pos = convoy->get_schedule()->entries[i].pos;
				grund_t *gr = welt->lookup(pos);

				if (gr && gr->get_halt() == self) {
					dead = false;
					break;
				}
			}
		}

		if (dead) {
			dead_convoys.append(iter.key);

		}
	}

	for(auto const iter : dead_convoys)
	{
		clear_estimated_timings(iter);
	}

	if(need_recheck_for_walking_distance)
	{
		check_nearby_halts();
	}

	recalc_status();
}



void haltestelle_t::book(sint64 amount, int cost_type)
{
	assert(cost_type <= MAX_HALT_COST);
	financial_history[0][cost_type] += amount;
}



void haltestelle_t::init_financial_history()
{
	for (int j = 0; j<MAX_HALT_COST; j++)
	{
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][j] = 0;
		}
	}
}



/**
 * Calculates a status color for status bars
 */
void haltestelle_t::recalc_status()
{
	if (!enables) {
		// This halt does not handle any goods
		status_color = COL_INACTIVE;
		return;
	}
	status_color = color_idx_to_rgb( financial_history[0][HALT_CONVOIS_ARRIVED] > 0 ? COL_GREEN : COL_YELLOW );

	// since the status is ordered ...
	uint8 status_bits = 0;

	MEMZERO(overcrowded);

	uint64 total_sum = 0;
	if(get_pax_enabled()) {
		const uint32 max_ware = get_capacity(goods_manager_t::INDEX_PAS);
		total_sum += get_ware_summe(goods_manager_t::passengers);
		if(total_sum>max_ware) {
			overcrowded[0] |= 1;
		}
		if(get_pax_unhappy() > 40 ) {
			status_bits = (total_sum>max_ware+200 || (total_sum>max_ware  &&  get_pax_unhappy()>200)) ? 2 : 1;
		}
		else if(total_sum>max_ware) {
			status_bits = total_sum>max_ware+200 ? 2 : 1;
		}
	}

	if(get_mail_enabled()) {
		const uint32 max_ware = get_capacity(goods_manager_t::INDEX_MAIL);
		const uint32 mail = get_ware_summe(goods_manager_t::mail);
		total_sum += mail;
		if(mail>max_ware) {
			status_bits |= mail>max_ware+200 ? 2 : 1;
			overcrowded[0] |= 2;
		}
	}

	// now for all goods
	if(status_color!=color_idx_to_rgb(COL_RED)  &&  get_ware_enabled()) {
		const uint8  count = goods_manager_t::get_count();
		const uint32 max_ware = get_capacity(2);

		// For goods, include transferring goods when determining whether a stop is overcrowded.
		// This is necessary as goods tend to come all at once and take a long time to transfer.
		uint32 transferring_total = 0;
#ifdef MULTI_THREAD
		const sint32 po = world()->get_parallel_operations() + 2;
#else
		const sint32 po = 1;
#endif
		for (sint32 i = 0; i < po; i++)
		{
			for (uint32 n = 0; n < transferring_cargoes[i].get_count(); n++)
			{
				if (transferring_cargoes[i].get_element(n).ware.is_freight())
				{
					transferring_total += transferring_cargoes[i].get_element(n).ware.menge;
				}
			}
		}

		bool has_active_freight_connection = transferring_total;
		uint32 total_freight = 0;
		for(  uint32 i = 3;  i < count;  i++  ) {
			goods_desc_t const* const wtyp = goods_manager_t::get_info(i);
			const uint32 ware_sum = get_ware_summe(wtyp);
			if (gibt_ab(wtyp) && status_color_freight != SYSCOL_OVERCROWDED) {
				status_color_freight = COL_CLEAR;
			}
			if (ware_sum) {
				has_active_freight_connection = true;
			}

			total_freight += ware_sum;
			if((ware_sum + transferring_total) > max_ware)
			{
				status_bits |= (ware_sum + transferring_total) > max_ware + 32 ? 2 : 1;
				overcrowded[wtyp->get_index()/8] |= 1<<(wtyp->get_index()%8);
				status_color_freight = SYSCOL_OVERCROWDED;
			}
		}
		if (!has_active_freight_connection && status_color_freight != COL_CLEAR) {
			status_color_freight = COL_INACTIVE;
		}
		else if (!total_freight && !transferring_total && financial_history[0][HALT_GOODS_HANDLING_VOLUME]==0) {
			status_color_freight = COL_CAUTION;
		}
		else if(status_color_freight != SYSCOL_OVERCROWDED) {
			status_color_freight = COL_CLEAR;
		}
		total_sum+=total_freight;
	}

	// take the worst color for status
	if(  status_bits  ) {
		status_color = color_idx_to_rgb( status_bits&2 ? COL_RED : COL_ORANGE );
	}
	else
	{
		const sint64 total_usage_this_month = financial_history[0][HALT_VISITORS] + financial_history[0][HALT_COMMUTERS]+ financial_history[0][HALT_MAIL_HANDLING_VOLUME] + financial_history[0][HALT_GOODS_HANDLING_VOLUME];
		status_color = color_idx_to_rgb( (total_usage_this_month+total_sum == 0) ? COL_YELLOW : COL_GREEN );
	}

	if((station_type & airstop) && has_no_control_tower())
	{
		status_color = color_idx_to_rgb(COL_PURPLE);
	}

	financial_history[0][HALT_WAITING] = total_sum;
}


PIXVAL haltestelle_t::get_status_color(uint8 typ) const
{
	switch (typ) {
		case 0:
			if (!get_pax_enabled() || !gibt_ab(goods_manager_t::get_info(goods_manager_t::INDEX_PAS))) {
				return COL_INACTIVE;
			}
			if (!is_overcrowded(goods_manager_t::INDEX_PAS)) {
				return COL_CLEAR;
			}
			break;
		case 1:
			if (!get_mail_enabled() || !gibt_ab(goods_manager_t::get_info(goods_manager_t::INDEX_MAIL))) {
				return COL_INACTIVE;
			}
			if (!is_overcrowded(goods_manager_t::INDEX_MAIL)) {
				return COL_CLEAR;
			}
			break;
		case 2:
			if (!get_ware_enabled()) {
				return COL_INACTIVE;
			}
			return status_color_freight;
		default:
			return COL_INACTIVE;
	}
	if (get_overcrowded_proporion(typ) == 0) {
		return COL_CAUTION;
	}
	if (get_overcrowded_proporion(typ) < 10) {
		return COL_CLEAR;
	}
	return SYSCOL_OVERCROWDED;
}


/**
 * Draws some nice colored bars giving some status information
 */
void haltestelle_t::display_status(sint16 xpos, sint16 ypos)
{
	// ignore freight that cannot reach to this station
	sint16 count = 0;

	if (get_pax_enabled()) {
		if (gibt_ab(goods_manager_t::passengers)) {
			count += env_t::classes_waiting_bar ? goods_manager_t::passengers->get_number_of_classes() : 1;
		}
	}
	if (get_mail_enabled()) {
		if (gibt_ab(goods_manager_t::mail)) {
			count += env_t::classes_waiting_bar ? goods_manager_t::mail->get_number_of_classes() : 1;
		}
	}
	if (get_ware_enabled()) {
		switch (env_t::freight_waiting_bar_level)
		{
			case 0: // simple
				count++;
				break;
			case 1: // category
				// Start at 2: indices 0 and 1 are the passenger and mail
				// categories, which the blocks above already count.
				for (uint8 i = 2; i < goods_manager_t::get_max_catg_index(); i++) {
					if (goods_manager_t::get_info_catg_index(i) == goods_manager_t::none) {
						continue;
					}
					if (gibt_ab(goods_manager_t::get_info_catg_index(i))) {
						count++;
					}
				}
				break;
			case 2: // all freight
			default:
				for (uint16 i = 2; i < goods_manager_t::get_count(); i++) {
					if (gibt_ab(goods_manager_t::get_info(i))) {
						count++;
					}
				}
				break;
		}
	}


	if(  count != last_bar_count  ) {
		// bars will shift x positions, mark entire station bar region dirty
		scr_coord_val max_bar_height = 0;
		for(  sint16 i = 0;  i < last_bar_count;  i++  ) {
			if(  last_bar_height[i] > max_bar_height  ) {
				max_bar_height = last_bar_height[i];
			}
		}
		const scr_coord_val x = xpos - (last_bar_count * D_WAITINGBAR_WIDTH - get_tile_raster_width()) / 2;
		mark_rect_dirty_wc( x - 1 - D_WAITINGBAR_WIDTH, ypos - 11 - max_bar_height - 6, x + last_bar_count * D_WAITINGBAR_WIDTH + 12 - 2, ypos - 11 );

		// reset bar heights for new count
		last_bar_height.clear();
		last_bar_height.resize( count );
		for(  sint16 i = 0;  i < count;  i++  ) {
			last_bar_height.append(0);
		}
		last_bar_count = count;
	}

	ypos -= D_LABEL_HEIGHT/2 +D_WAITINGBAR_WIDTH;
	xpos -= (count * D_WAITINGBAR_WIDTH - get_tile_raster_width()) / 2;
	const int x = xpos;

	sint16 bar_height_index = 0;
	uint32 max_capacity;
	uint32 total_ware = 0;
	for (uint8 i = 0; i < goods_manager_t::get_count(); i++) {
		if (i == goods_manager_t::INDEX_NONE) {
			if (env_t::freight_waiting_bar_level == 1 /* category */) {
				break;
			}
			else {
				continue; // ignore freight none
			}
		}
		if (i==goods_manager_t::INDEX_PAS && !get_pax_enabled() || i==goods_manager_t::INDEX_MAIL && !get_mail_enabled() || i>goods_manager_t::INDEX_NONE && !get_ware_enabled()) {
			continue;
		}
		uint8 g_class = 1;
		const goods_desc_t *wtyp = goods_manager_t::get_info(i);
		if (gibt_ab(wtyp)) {
			if (i < 2) {
				max_capacity = get_capacity(i);
				if (env_t::classes_waiting_bar) {
					g_class = i == goods_manager_t::INDEX_PAS ? goods_manager_t::passengers->get_number_of_classes() : goods_manager_t::mail->get_number_of_classes();
				}
			}
			else {
				max_capacity = get_capacity(2);
				if (env_t::freight_waiting_bar_level == 0 /* simply */) {
					total_ware += get_ware_summe(wtyp);
					continue;
				}
			}

			const uint32 catg_sum = get_ware_summe(wtyp);
			for (uint j = 0; j < g_class; j++)
			{
				const uint32 sum = g_class > 1 ? get_ware_summe(wtyp, j) : catg_sum;
				uint32 v = min(sum, max_capacity);
				if (max_capacity > 512) {
					v = 2 + (v * 128) / max_capacity;
				}
				else {
					v = (v / 4) + 2;
				}
				display_fillbox_wh_clip_rgb(xpos, ypos - v - 1, 1, v, color_idx_to_rgb(COL_GREY4), false);
				display_fillbox_wh_clip_rgb(xpos + 1, ypos - v - 1, D_WAITINGBAR_WIDTH - 2, v, wtyp->get_color(), false);
				display_fillbox_wh_clip_rgb(xpos + D_WAITINGBAR_WIDTH - 1, ypos - v - 1, 1, v, color_idx_to_rgb(COL_GREY1), false);

				// show up arrow for capped values
				if (sum > max_capacity) {
					display_fillbox_wh_clip_rgb(xpos + (D_WAITINGBAR_WIDTH / 2) - 1, ypos - v - 6, 2, 4, color_idx_to_rgb(COL_WHITE), false);
					display_fillbox_wh_clip_rgb(xpos + (D_WAITINGBAR_WIDTH / 2) - 2, ypos - v - 5, 4, 1, color_idx_to_rgb(COL_WHITE), false);
				}

				if (last_bar_height[bar_height_index] != (scr_coord_val)v) {
					if ((scr_coord_val)v > last_bar_height[bar_height_index]) {
						// bar will be longer, mark new height dirty
						mark_rect_dirty_wc(xpos, ypos - v - 6, xpos + 4 - 1, ypos + 4 - 1);
					}
					else {
						// bar will be shorter, mark old height dirty
						mark_rect_dirty_wc(xpos, ypos - last_bar_height[bar_height_index] - 6, xpos + 4 - 1, ypos + 4 - 1);
					}
					last_bar_height[bar_height_index] = v;
				}
				bar_height_index++;
				xpos += D_WAITINGBAR_WIDTH;
			}
		}
	}
	if (env_t::freight_waiting_bar_level == 0 /* simply */ && get_ware_enabled()) {
		const PIXVAL ware_colval = color_idx_to_rgb(115);
		max_capacity = get_capacity(2);
		uint32 v = min(total_ware, get_capacity(2));
		if (max_capacity > 512) {
			v = 2 + (v * 128) / max_capacity;
		}
		else {
			v = (v / 4) + 2;
		}
		display_fillbox_wh_clip_rgb(xpos, ypos - v - 1, 1, v, color_idx_to_rgb(COL_GREY4), false);
		display_fillbox_wh_clip_rgb(xpos + 1, ypos - v - 1, D_WAITINGBAR_WIDTH - 2, v, ware_colval, false);
		display_fillbox_wh_clip_rgb(xpos + D_WAITINGBAR_WIDTH - 1, ypos - v - 1, 1, v, color_idx_to_rgb(COL_GREY1), false);
		// show up arrow for capped values
		if (total_ware > max_capacity) {
			display_fillbox_wh_clip_rgb(xpos + (D_WAITINGBAR_WIDTH / 2) - 1, ypos - v - 6, 2, 4, color_idx_to_rgb(COL_WHITE), false);
			display_fillbox_wh_clip_rgb(xpos + (D_WAITINGBAR_WIDTH / 2) - 2, ypos - v - 5, 4, 1, color_idx_to_rgb(COL_WHITE), false);
		}

		if (last_bar_height[bar_height_index] != (scr_coord_val)v) {
			if ((scr_coord_val)v > last_bar_height[bar_height_index]) {
				// bar will be longer, mark new height dirty
				mark_rect_dirty_wc(xpos, ypos - v - 6, xpos + 4 - 1, ypos + 4 - 1);
			}
			else {
				// bar will be shorter, mark old height dirty
				mark_rect_dirty_wc(xpos, ypos - last_bar_height[bar_height_index] - 6, xpos + 4 - 1, ypos + 4 - 1);
			}
			last_bar_height[bar_height_index] = v;
		}
		bar_height_index++;

		xpos += D_WAITINGBAR_WIDTH;
	}
	// draw goods category bar
	// A halt keeps its cargo category arrays after its last freight-capable
	// tile is removed, so gibt_ab() can still report a category while ware
	// handling is disabled. Gate this loop on get_ware_enabled() to match the
	// count above.
	else if (env_t::freight_waiting_bar_level == 1 /* category */ && get_ware_enabled()) {
		for (uint8 i = 2; i < goods_manager_t::get_max_catg_index(); i++) {
			if (goods_manager_t::get_info_catg_index(i) == goods_manager_t::none) {
				continue;
			}
			total_ware = 0; // category total
			// first, count category waiting total
			if (gibt_ab(goods_manager_t::get_info_catg_index(i))) {
				for (uint8 j = 3; j < goods_manager_t::get_count(); j++) {
					goods_desc_t const* const wtyp2 = goods_manager_t::get_info(j);
					if (wtyp2->get_catg_index() != i) {
						continue;
					}
					total_ware += get_ware_summe(wtyp2);
				}
			}

			// second, draw the bar
			scr_coord_val yoff = 0;
			max_capacity = get_capacity(2);
			if (gibt_ab(goods_manager_t::get_info_catg_index(i))) {
				uint32 v = min(total_ware, get_capacity(2));
				if (max_capacity > 512) {
					v = 2 + (v * 128) / max_capacity;
				}
				else {
					v = (v / 4) + 2;
				}
				for (uint8 j = 3; j < goods_manager_t::get_count(); j++) {
					goods_desc_t const* const wtyp2 = goods_manager_t::get_info(j);
					if (wtyp2->get_catg_index() != i) {
						continue;
					}
					if (total_ware) {
						scr_coord_val h = (v*get_ware_summe(wtyp2) + total_ware-1) / total_ware;
						h = min(h, v-yoff);

						display_fillbox_wh_clip_rgb(xpos, ypos - v - 1 + yoff, 1, h, color_idx_to_rgb(COL_GREY4), false);
						display_fillbox_wh_clip_rgb(xpos + 1, ypos - v - 1 + yoff, D_WAITINGBAR_WIDTH - 2, h, wtyp2->get_color(), false);
						display_fillbox_wh_clip_rgb(xpos + D_WAITINGBAR_WIDTH - 1, ypos - v - 1 + yoff, 1, h, color_idx_to_rgb(COL_GREY1), false);

						yoff += h;
					}
				}
				// show up arrow for capped values
				if (total_ware > max_capacity) {
					display_fillbox_wh_clip_rgb(xpos + (D_WAITINGBAR_WIDTH / 2) - 1, ypos - v - 6, 2, 4, color_idx_to_rgb(COL_WHITE), false);
					display_fillbox_wh_clip_rgb(xpos + (D_WAITINGBAR_WIDTH / 2) - 2, ypos - v - 5, 4, 1, color_idx_to_rgb(COL_WHITE), false);
				}

				if (last_bar_height[bar_height_index] != (scr_coord_val)v) {
					if ((scr_coord_val)v > last_bar_height[bar_height_index]) {
						// bar will be longer, mark new height dirty
						mark_rect_dirty_wc(xpos, ypos - v - 6, xpos + 4 - 1, ypos + 4 - 1);
					}
					else {
						// bar will be shorter, mark old height dirty
						mark_rect_dirty_wc(xpos, ypos - last_bar_height[bar_height_index] - 6, xpos + 4 - 1, ypos + 4 - 1);
					}
					last_bar_height[bar_height_index] = v;
				}

				bar_height_index++;
				xpos += D_WAITINGBAR_WIDTH;
			}
		}
	}


	// status color box below
	if(  get_status_farbe() != last_status_color  ) {
		last_status_color = get_status_farbe();
	}
	display_fillbox_wh_clip_rgb( x - 1 - 4, ypos, count * D_WAITINGBAR_WIDTH + 12 - 2, D_WAITINGBAR_WIDTH, get_status_farbe(), true );
}



bool haltestelle_t::add_grund(grund_t *gr, bool relink_factories, bool recalc_nearby_halts)
{
	assert(gr!=NULL);

	// new halt?
	if(  tiles.is_contained(gr)  ) {
		return false;
	}

	koord pos = gr->get_pos().get_2d();
	add_to_station_type( gr );
	gr->set_halt( self );
	tile_t new_tile(gr);
	if (gr->hat_weg(road_wt))
	{
		// A road stop building with four layouts is a terminal: the station
		// building placement code treats layout count 4 as a terminal and
		// requires it to stand on a single-direction road. A terminal's road
		// halt tile provides four stands; any other road halt tile provides
		// one stand on each side of the road.
		const gebaeude_t *gb = gr->find<gebaeude_t>();
		if (gb != NULL && gb->get_tile() != NULL && gb->get_tile()->get_desc() != NULL
			&& gb->get_tile()->get_desc()->get_all_layouts() == 4)
		{
			new_tile.stands = 4;
		}
	}
	tiles.append( new_tile );

	// add to hashtable
	if (all_koords) {
		sint32 n = get_halt_key( gr->get_pos(), welt->get_size().y );
		all_koords->set( n, self );
	}

	// appends this to the ground
	// after that, the surrounding ground will know of this station
	vector_tpl<fabrik_t*> affected_fab_list;
	uint16 cov;
	if (get_pax_enabled() || get_mail_enabled()) {
		cov = welt->get_settings().get_station_coverage();
	}
	else if (get_ware_enabled()) {
		cov = welt->get_settings().get_station_coverage_factories();
	}
	else {
		cov = 0;
	}
	for (int y = -cov; y <= cov; y++) {
		for (int x = -cov; x <= cov; x++) {
			koord p=pos+koord(x,y);
			planquadrat_t *plan = welt->access(p);
			if(plan) {
				if (recalc_nearby_halts)
				{
					plan->add_to_haltlist(self);
				}
				grund_t* gr = plan->get_kartenboden();
				gr->set_flag(grund_t::dirty);
				// If there's a factory here, add it to the working list
				const gebaeude_t* gb = gr->find<gebaeude_t>();
				if (gb) {
					fabrik_t* fab = gb->get_fabrik();
					if (fab && !affected_fab_list.is_contained(fab) ) {
						affected_fab_list.append(fab);
					}
				}
			}
		}
	}

	// Update our list of factories.
	if (relink_factories)
	{
		// This now tells the factories to add themselves to this halt
		// if they are within coverage range.
		verbinde_fabriken();
	}

	signal_t* signal = gr->find<signal_t>();

	if (signal && signal->get_desc()->is_station_signal())		{
		// Register station signals at the halt.
		station_signals.append(gr->get_pos());
	}

	// check if we have to register line(s) and/or lineless convoy(s) which serve this halt
	vector_tpl<linehandle_t> check_line(0);

	// public halt: must iterate over all players lines / convoys
	bool public_halt = get_owner() == welt->get_public_player();

	uint8 const pl_min = public_halt ? 0                : get_owner()->get_player_nr();
	uint8 const pl_max = public_halt ? MAX_PLAYER_COUNT : get_owner()->get_player_nr() + 1;
	// iterate over all lines (public halt: all lines, other: only player's lines)
	for( uint8 i=pl_min; i<pl_max; i++ ) {
		if( player_t *player = welt->get_player(i) ) {
			player->simlinemgmt.get_lines(simline_t::line, &check_line);
			for(linehandle_t const j : check_line ) {
				// only add unknown lines
				if(  !registered_lines.is_contained(j)  &&  j->count_convoys() > 0  ) {
					for(auto const k : j->get_schedule()->entries)
					{
						if(  get_halt(k.pos, player) == self  ) {
							registered_lines.append(j);
							break;
						}
					}
				}
			}
		}
	}
	// iterate over all convoys
	for(convoihandle_t const cnv : welt->convoys()) {
		// only check lineless convoys which have matching ownership and which are not yet registered
		if(  !cnv->get_line().is_bound()  &&  (public_halt  ||  cnv->get_owner()==get_owner())  &&  !registered_convoys.is_contained(cnv)  ) {
			if(  const schedule_t *const schedule = cnv->get_schedule()  ) {
				for(schedule_entry_t const& k : schedule->entries ) {
					if( get_halt(k.pos, cnv->get_owner()) == self ) {
						registered_convoys.append(cnv);
						break;
					}
				}
			}
		}
	}

	// This entire loop is just for the assertion below.
	// Consider deleting the assertion --neroden
	bool grund_is_where_it_should_be = false;
	const planquadrat_t* plan = welt->access(pos);
	for(  uint8 i=0;  i < plan->get_boden_count();  i++  ) {
		const grund_t* found_gr = plan->get_boden_bei(i);
		if (found_gr == gr) {
			grund_is_where_it_should_be = true;
			break;
		}
	}
	if (  !grund_is_where_it_should_be || gr->get_halt() != self || !gr->is_halt()  ) {
		dbg->error( "haltestelle_t::add_grund()", "no ground added to (%s)", gr->get_pos().get_str() );
	}
	assert(grund_is_where_it_should_be);
	assert(gr->get_halt() == self);
	assert(gr->is_halt());

	init_pos = tiles.front().grund->get_pos().get_2d();
	if (recalc_nearby_halts)
	{
		check_nearby_halts();
	}
	calc_transfer_time();

#ifdef MULTI_THREAD
	world()->await_path_explorer();
#endif
	path_explorer_t::refresh_all_categories(false);

	return true;
}



bool haltestelle_t::rem_grund(grund_t *gr)
{
	// namen merken
	if(!gr) {
		return false;
	}

	station_signals.remove(gr->get_pos());

	slist_tpl<tile_t>::iterator i = std::find(tiles.begin(), tiles.end(), gr);
	if (i == tiles.end()) {
		// was not part of station => do nothing
		dbg->error("haltestelle_t::rem_grund()","removed illegal ground from halt");
		return false;
	}

	// first tile => remove name from this tile ...
	char buf[256];
	const char* station_name_to_transfer = NULL;
	if (i == tiles.begin() && i->grund->get_name()) {
		tstrncpy(buf, get_name(), lengthof(buf));
		station_name_to_transfer = buf;
		set_name(NULL);
	}

	// now remove tile from list
	tiles.erase(i);
#ifdef MULTI_THREAD
	world()->await_path_explorer();
#endif
	path_explorer_t::refresh_all_categories(false);
	init_pos = tiles.empty() ? koord::invalid : tiles.front().grund->get_pos().get_2d();

	// re-add name
	if (station_name_to_transfer != NULL  &&  !tiles.empty()) {
		label_t *lb = tiles.front().grund->find<label_t>();
		delete lb;
		set_name( station_name_to_transfer );
	}

	bool remove_halt = true;
	planquadrat_t *pl = welt->access( gr->get_pos().get_2d() );
	if(pl) {
		// no longer present on this level
		gr->set_halt(halthandle_t());
		// still connected elsewhere?
		for(unsigned i=0;  i<pl->get_boden_count();  i++  ) {
			if(pl->get_boden_bei(i)->get_halt()==self) {
				// still connected with other ground => do not remove from plan ...
				remove_halt = false;
				break;
			}
		}
	}

	if (remove_halt) {
		// otherwise remove from plan ...
		if (pl) {
			pl->get_kartenboden()->set_flag(grund_t::dirty);
		}

		uint16 const cov = welt->get_settings().get_station_coverage();
		vector_tpl<fabrik_t*> affected_fab_list;
		for (int y = -cov; y <= cov; y++) {
			for (int x = -cov; x <= cov; x++) {
				const koord nearby_pos = gr->get_pos().get_2d()+koord(x,y);
				planquadrat_t *nearby_plan = welt->access( nearby_pos );
				if(nearby_plan) {
					// This will remove the tile from the haltlist only if appropriate
					// (::remove_from_haltlist double-checks this)
					nearby_plan->remove_from_haltlist(self);
					nearby_plan->get_kartenboden()->set_flag(grund_t::dirty);
					const grund_t* nearby_ground = nearby_plan->get_kartenboden();
					// If there's a factory here, add it to the working list
					const gebaeude_t* nearby_building = nearby_ground->find<gebaeude_t>();
					if (nearby_building) {
						fabrik_t* nearby_fab = nearby_building->get_fabrik();
						if (nearby_fab && !affected_fab_list.is_contained(nearby_fab) ) {
							affected_fab_list.append(nearby_fab);
						}
					}
				}
			}
		}


		// Update nearby factories' lists of connected halts.
		// Must be done AFTER updating the planquadrats,
		for(auto fab : affected_fab_list)
		{
			fab->recalc_nearby_halts();
		}
	}

	// needs to be done, if this was a dock
	recalc_station_type();

	// remove lines eventually
	for(  size_t j = registered_lines.get_count();  j-- != 0;  ) {
		bool ok = false;
		for(schedule_entry_t const& k : registered_lines[j]->get_schedule()->entries ) {
			if(  get_halt(k.pos, registered_lines[j]->get_owner()) == self  ) {
				ok = true;
				break;
			}
		}
		// need removal?
		if(!ok) {
			stale_lines.append_unique( registered_lines[j] );
			registered_lines.remove_at(j);
		}
	}

	// remove registered lineless convoys as well
	for(  size_t j = registered_convoys.get_count();  j-- != 0;  ) {
		bool ok = false;
		for(schedule_entry_t const& k : registered_convoys[j]->get_schedule()->entries ) {
			if(  get_halt(k.pos, registered_convoys[j]->get_owner()) == self  ) {
				ok = true;
				break;
			}
		}
		// need removal?
		if(  !ok  ) {
			stale_convois.append_unique( registered_convoys[j] );
			registered_convoys.remove_at(j);
		}
	}

	check_nearby_halts();
	calc_transfer_time();
#ifdef MULTI_THREAD
	world()->await_path_explorer();
#endif
	path_explorer_t::refresh_all_categories(false);

	return true;
}



bool haltestelle_t::existiert_in_welt() const
{
	return !tiles.empty();
}


/* return the closest square that belongs to this halt
 * @author prissi
 */
koord haltestelle_t::get_next_pos( koord start, bool square ) const
{
	koord find = koord::invalid;

	if (!tiles.empty()) {
		// find the closest one
		sint32	dist = 0x7FFF;
		for(tile_t const& i : tiles) {
			koord const p = i.grund->get_pos().get_2d();
			sint32 d;
			if(square)
			{
				d = koord_distance(start, p);
			}
			else
			{
				d = shortest_distance(start, p);
			}
			if(d<dist) {
				// ok, this one is closer
				dist = d;
				find = p;
			}
		}
	}
	return find;
}



/* marks a coverage area
 */
void haltestelle_t::mark_unmark_coverage(const bool mark, const bool factories) const
{
	// iterate over all tiles
	uint16 const cov = factories ? welt->get_settings().get_station_coverage_factories() : welt->get_settings().get_station_coverage();
	koord  const size(cov * 2 + 1, cov * 2 + 1);
	for(tile_t const& i : tiles) {
		welt->mark_area(i.grund->get_pos() - size / 2, size, mark);
	}
}


uint32 haltestelle_t::get_around_population(uint8 g_class) const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				sum += (g_class == 255) ? gb->get_adjusted_population() : gb->get_adjusted_population_by_class(g_class);
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_visitor_demand(uint8 g_class) const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				sum += (g_class == 255) ? gb->get_adjusted_visitor_demand() : gb->get_adjusted_visitor_demand_by_class(g_class);
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_job_demand(uint8 g_class) const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				sum += (g_class == 255) ? gb->get_adjusted_jobs() : gb->get_adjusted_jobs_by_class(g_class);
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_visitor_generated() const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				sum += gb->get_passengers_generated_visiting();
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_succeeded_visiting() const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				// Must not exceed 100%! That is, the number of successes <= the number of generations must be, in any buildings
				sum += min(gb->get_passengers_succeeded_visiting(), gb->get_passengers_generated_visiting());
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_commuter_generated() const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				sum += gb->get_passengers_generated_commuting();
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_succeeded_commuting() const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				// Must not exceed 100%! That is, the number of successes <= the number of generations must be, in any buildings
				sum += min(gb->get_passengers_succeeded_commuting(), gb->get_passengers_generated_commuting());
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_employee_factor() const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				sum += gb->get_adjusted_jobs() - max(gb->check_remaining_available_jobs(),0);
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_mail_demand() const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				sum += gb->get_adjusted_mail_demand();
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_mail_generated() const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				sum += gb->get_mail_generated();
			}
		}
	}
	return sum;
}

uint32 haltestelle_t::get_around_mail_delivery_succeeded() const
{
	uint32 sum = 0;
	uint16 const cov = welt->get_settings().get_station_coverage();

	koord ul(32767, 32767);
	koord lr(0, 0);
	for(tile_t const& i : tiles) {
		ul.clip_max(i.grund->get_pos().get_2d());
		lr.clip_min(i.grund->get_pos().get_2d());
	}

	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for (int y = ul.y; y < lr.y; y++) {
		for (int x = ul.x; x < lr.x; x++) {
			gebaeude_t* const gb = welt->access_nocheck(x, y)->get_kartenboden()->find<gebaeude_t>();
			if (gb && gb == gb->get_first_tile()) {
				// Must not exceed 100%! That is, the number of successes <= the number of generations must be, in any buildings
				sum += min(gb->get_mail_delivery_succeeded(), gb->get_mail_generated());
			}
		}
	}
	return sum;
}


/* Find a tile where this type of vehicle could stop
 */
const grund_t *haltestelle_t::find_matching_position(const waytype_t w) const
{
	// iterate over all tiles
	for(tile_t const& i : tiles) {
		if (i.grund->hat_weg(w)) {
			return i.grund;
		}
	}
	return NULL;
}



/* checks, if there is an unoccupied loading bay for this kind of thing
 */
bool haltestelle_t::find_free_position(const waytype_t w,convoihandle_t cnv,const obj_t::typ d) const
{
	// iterate over all tiles
	// for road, we have to consider the stop stands.
	if(  w==road_wt  ) {
		for(tile_t const& i : tiles) {
			grund_t* const gr = i.grund;
			assert(gr);
			if(  get_empty_lane(gr, cnv)!=0  ) {
				return true;
			}
		}
		// no empty tile.
		return false;
	}
	// for other waytypes...
	for(tile_t const& i : tiles) {
		if (i.reservation[0] == cnv || !i.reservation[0].is_bound()) {
			// not reserved
			grund_t* const gr = i.grund;
			assert(gr);
			// found a stop for this waytype but without object d ...
			if(gr->hat_weg(w)  &&  gr->suche_obj(d)==NULL) {
				// not occupied
				return true;
			}
		}
	}
	return false;
}


/* reserves a position (caution: railblocks work differently!
 */
bool haltestelle_t::reserve_position(grund_t *gr,convoihandle_t cnv)
{
	slist_tpl<tile_t>::iterator i = std::find(tiles.begin(), tiles.end(), gr);
	if (i != tiles.end()) {
		// not reserved
		vehicle_t const& v = *cnv->front();
		// road vehicles reserve one of the tile's stop stands.
		if(v.get_waytype()==road_wt) {
			road_vehicle_t *const rv = dynamic_cast<road_vehicle_t *>(cnv->front());
			// A stand reserved in advance at a choose sign records its bit on
			// the leading vehicle at the choose sign. road_vehicle_t::leave_tile
			// clears the bit on the next tile hop, so a held stand is recorded
			// again when the vehicle reaches the halt tile; otherwise the
			// vehicle keeps the reservation without pulling over at the stand
			// and the stop is reduced to one usable stand.
			uint8 stand = 4; // 4 means that the convoy holds no stand on this tile.
			for (uint8 s = 0; s < 4; s++) {
				if (i->reservation[s] == cnv) {
					stand = s;
					break;
				}
			}
			if (stand == 4) {
				// Stand 0 is the normal travel position, so a vehicle at that
				// stand occupies the lane that a vehicle heading for another
				// stand must drive along to reach the tile end. Reserve the
				// pulled-over stands first and use stand 0 only when they are
				// all taken, so that the vehicle in the lane does not hold the
				// vehicles at the other stands behind it.
				const uint8 empty_lane = get_empty_lane(gr, cnv);
				static const uint8 stand_order[4] = { 1, 2, 3, 0 };
				for (uint8 k = 0; k < 4; k++) {
					const uint8 s = stand_order[k];
					if ((empty_lane & (1 << s)) != 0) {
						stand = s;
						i->reservation[s] = cnv;
						break;
					}
				}
				if (stand == 4) {
					return false;
				}
			}
			// Record the stand on the leading road vehicle so that it can be
			// saved and so that it is drawn beside the travel lane while it
			// loads. A convoy reserves every tile it occupies; the first
			// reservation is the target tile, where the leading vehicle stops.
			if (rv != NULL && rv->get_stand_mask() == 0) {
				rv->set_stand_mask(1 << stand);
			}
			return true;
		}
		// for other vehicle types...
		if (!i->reservation[0].is_bound()) {
			grund_t* gr = i->grund;
			if(gr) {
				// found a stop for this waytype but without object d ...
				if (gr->hat_weg(v.get_waytype()) && !gr->suche_obj(v.get_typ())) {
					// not occupied
//DBG_MESSAGE("haltestelle_t::reserve_position()","success for gr=%i,%i cnv=%d",gr->get_pos().x,gr->get_pos().y,cnv.get_id());
					i->reservation[0] = cnv;
					return true;
				}
			}
		}
	}
//DBG_MESSAGE("haltestelle_t::reserve_position()","failed for gr=%i,%i, cnv=%d",gr->get_pos().x,gr->get_pos().y,cnv.get_id());
	return false;
}


/** frees a reserved  position (caution: railblocks work differently!
 */
bool haltestelle_t::unreserve_position(grund_t *gr, convoihandle_t cnv)
{
	slist_tpl<tile_t>::iterator i = std::find(tiles.begin(), tiles.end(), gr);
	if (i != tiles.end()) {
		for(uint8 k=0; k<4; k++) {
			if (i->reservation[k] == cnv) {
				i->reservation[k] = convoihandle_t();
				if (road_vehicle_t *rv = dynamic_cast<road_vehicle_t *>(cnv.is_bound() ? cnv->front() : NULL)) {
					if (rv->get_stand_mask() == (1 << k)) {
						rv->set_stand_mask(0);
					}
				}
				return true;
			}
		}
	}
DBG_MESSAGE("haltestelle_t::unreserve_position()","failed for gr=%p",gr);
	return false;
}


/** can a convoi reserve this position?
 */
bool haltestelle_t::is_reservable(const grund_t *gr, convoihandle_t cnv) const
{
	for(tile_t const& i : tiles) {
		if (gr == i.grund) {
			vehicle_t const& v = *cnv->front();
			if (v.get_waytype() == road_wt) {
				// A road vehicle may reserve any stand that its direction
				// exposes and that is still free. get_empty_lane() already
				// returns the stand held by this convoy as free.
				return get_empty_lane(gr, cnv) != 0;
			}
			if (i.reservation[0] == cnv) {
DBG_MESSAGE("haltestelle_t::is_reservable()","gr=%d,%d already reserved by cnv=%d",gr->get_pos().x,gr->get_pos().y,cnv.get_id());
				return true;
			}
			// not reserved
			if (!i.reservation[0].is_bound()) {
				// found a stop for this waytype but without object d ...
				if (gr->hat_weg(v.get_waytype()) && !gr->suche_obj(v.get_typ())) {
					// not occupied
					return true;
				}
			}
			//return false;
		}
	}
DBG_MESSAGE("haltestelle_t::reserve_position()","failed for gr=%i,%i, cnv=%d",gr->get_pos().x,gr->get_pos().y,cnv.get_id());
	return false;
}

/* haltestelle_t::get_empty_lane for road vehicles
 * The returned value is a four-bit stand mask.
 * 0 represents that no stand is free.
 * A set bit s represents a free stand; the stands are:
 *  0 - traffic lane, normal position (terminal only)
 *  1 - traffic lane, pulled over
 *  2 - passing lane, normal position (terminal only)
 *  3 - passing lane, pulled over (terminal only)
 * A through stop offers one stand on each side of the road, so exactly one
 * bit is offered to a vehicle: bit 0 for traffic travelling north or east and
 * bit 1 for traffic travelling south or west. A terminal offers all four,
 * because its road has a single direction of travel. The occupancy scan below
 * maps a vehicle on a through stop to the side for its current direction: a
 * vehicle that reverses at the stop keeps the stand mask of its arrival
 * direction but stands on the other side, so it frees the arrival stand while
 * it remains on the tile.
 * @author THLeaderH
 */
uint8 haltestelle_t::get_empty_lane(const grund_t *gr, convoihandle_t cnv) const {
	for(tile_t const& i : tiles) {
		if (  gr == i.grund  ) {
			for (uint8 s = 0; s < 4; s++) {
				if (  i.reservation[s] == cnv  ) {
					// already reserved this stand.
					return 1 << s;
				}
			}
			// not reserved
			const strasse_t* str = dynamic_cast<const strasse_t*> (gr->get_weg(road_wt));
			if(  !str  ) { return 0; }
			uint8 allowed;
			if (i.stands >= 4) {
				allowed = 0x0F;
			}
			else {
				const ribi_t::ribi direction = (cnv.is_bound() && cnv->front() != NULL) ? cnv->front()->get_direction() : ribi_t::none;
				allowed = (direction & (ribi_t::north | ribi_t::east)) ? 0x01 : 0x02;
			}
			uint8 empty = allowed;
			for (uint8 s = 0; s < 4; s++) {
				if (i.reservation[s].is_bound()) {
					empty &= ~(1 << s);
				}
			}
			// A stand is taken while a vehicle occupies that lateral position
			// even without a reservation, for example while it is still moving
			// through the tile. A vehicle loading at a stand occupies the
			// stand it recorded. On a through stop the stand indices are the
			// two sides of the road, so a vehicle occupies the side for its
			// current direction: a convoy that reverses at the stop keeps the
			// stand mask of its arrival direction but then stands on the other
			// side, while a convoy that has not reversed matches its mask.
			for(uint8 h=0; h<gr->get_top(); h++) {
				if(  road_vehicle_t* rv = obj_cast<road_vehicle_t> (gr->obj_bei(h))  ) {
					if (cnv.is_bound() && rv->get_convoi() == cnv.get_rep()) {
						// The reserving vehicle itself is not an obstruction.
						continue;
					}
					const bool overtaking = rv->get_convoi() != NULL && rv->get_convoi()->is_overtaking();
					uint8 lateral = 0;
					if (i.stands >= 4) {
						// A terminal's stand indices are lateral positions.
						const uint8 stand = rv->get_stand_mask();
						if (stand != 0) {
							for (uint8 s = 0; s < 4; s++) {
								if ((stand & (1 << s)) != 0) { lateral = s; break; }
							}
						}
						else if (overtaking) {
							lateral = 2;
						}
					}
					else if (overtaking) {
						lateral = 2;
					}
					else {
						lateral = (rv->get_direction() & (ribi_t::north | ribi_t::east)) ? 0 : 1;
					}
					empty &= ~(1 << lateral);
				}
				else if(  private_car_t* pc = obj_cast<private_car_t> (gr->obj_bei(h))  ) {
					const bool overtaking = pc->is_overtaking();
					if (i.stands >= 4) {
						empty &= ~(1 << (overtaking ? 2 : 0));
					}
					else if (overtaking) {
						empty &= ~(1 << 2);
					}
					else {
						const uint8 side = (pc->get_direction() & (ribi_t::north | ribi_t::east)) ? 0 : 1;
						empty &= ~(1 << side);
					}
				}
			}
			return empty;
		}
	}
	return 0;
}


uint8 haltestelle_t::get_stand_count(const grund_t *gr) const
{
	for (tile_t const& i : tiles) {
		if (gr == i.grund) {
			return i.stands;
		}
	}
	return 0;
}


/* deletes factory references so map rotation won't segfault
*/
void haltestelle_t::release_factory_links()
{
	fab_list.clear();
}

/**
 * Get queue position for spacing calculation.
 * @author Inkelyad
 */
int haltestelle_t::get_queue_pos(convoihandle_t cnv) const
{
	linehandle_t line = cnv->get_line();
	int count = 0;
	const bool is_road_type = cnv->get_vehicle(0)->get_waytype() == road_wt;
	for(auto loading_cnv : loading_here)
	{
		if(!loading_cnv.is_bound() || get_halt(loading_cnv->get_pos(), owner) != self || loading_cnv == cnv)
		{
			continue;
		}
		const int state = loading_cnv->get_state();
		// QUERY: If this stop is the stop at which the reverse_route setting is set/unset, might
		// (loading_cnv->get_reverse_schedule() == cnv->get_reverse_schedule())
		// give a false negative, therefore incorrectly assigning two vehicles to the same queue position?
		//
		// ANSWER: No, as the reverse route is only engaged/disengaged on leaving the stop.

		if(loading_cnv->get_line() == line &&
			((loading_cnv->get_schedule()->get_current_stop() == cnv->get_schedule()->get_current_stop()
			&& (loading_cnv->get_reverse_schedule() == cnv->get_reverse_schedule())
			&& (!is_road_type || loading_cnv->is_loading()))
			|| (state == convoi_t::REVERSING
			&& !is_road_type
			&& cnv->calc_remaining_loading_time() > 100
			&& (loading_cnv->get_reverse_schedule() ?
				loading_cnv->get_schedule()->get_current_stop() + 1 == cnv->get_schedule()->get_current_stop() :
				loading_cnv->get_schedule()->get_current_stop() - 1 == cnv->get_schedule()->get_current_stop()))))
		{
			count++;
		}
	}
	return count + 1;
}

void haltestelle_t::add_halt_within_walking_distance(halthandle_t halt)
{
	if(halt != self)
	{
		// Halt should not be listed as connected to itself.
		halts_within_walking_distance.append_unique(halt);
	}
}

void haltestelle_t::remove_halt_within_walking_distance(halthandle_t halt)
{
	halts_within_walking_distance.remove(halt);
}

void haltestelle_t::check_nearby_halts()
{
	halts_within_walking_distance.clear();
	for(tile_t const& iter : tiles) {
		planquadrat_t *plan = welt->access(iter.grund->get_pos().get_2d());
		if(plan)
		{
			const nearby_halt_t *const halt_list = plan->get_haltlist();

			for (int h = plan->get_haltlist_count() - 1; h >= 0; h--)
			{
				halthandle_t halt = halt_list[h].halt;
				if (halt->is_enabled(goods_manager_t::passengers))
				{
					add_halt_within_walking_distance(halt);
					halt->add_halt_within_walking_distance(self);
				}
			}
		}
	}

	// Must refresh here, but only passengers can walk, so only refresh passengers.
	path_explorer_t::refresh_category(0);
}

bool haltestelle_t::is_within_walking_distance_of(halthandle_t halt) const
{
	return welt->get_settings().get_allow_routing_on_foot() && halts_within_walking_distance.is_contained(halt);
}

uint32 haltestelle_t::get_number_of_halts_within_walking_distance() const
{
	if(welt->get_settings().get_allow_routing_on_foot())
	{
		return halts_within_walking_distance.get_count();
	}
	else
	{
		return 0;
	}
}

bool haltestelle_t::check_access(const player_t* player) const
{
	return !player || player == owner || owner == NULL || owner->allows_access_to(player->get_player_nr());
}

bool haltestelle_t::has_available_network(const player_t* player, uint8 catg_index) const
{
	if(!check_access(player)) { return false; };
	if (catg_index != goods_manager_t::INDEX_NONE && !is_enabled(catg_index)) {
		return false;
	}

	// Check if there is a player's line
	if (!registered_lines.empty()) {
		for (uint32 i = 0; i < registered_lines.get_count(); i++) {
			if (registered_lines[i]->get_owner() != player) {
				continue;
			}
			if (catg_index == goods_manager_t::INDEX_NONE) {
				return true;
			}
			else if (registered_lines[i]->get_goods_catg_index().is_contained(catg_index)) {
				return true;
			}
		}
	}
	// Check lineless convoys
	if (!registered_convoys.empty()) {
		for (uint32 i = 0; i < registered_convoys.get_count(); i++) {
			if (registered_convoys[i]->get_owner() != player) {
				continue;
			}
			if (catg_index == goods_manager_t::INDEX_NONE) {
				return true;
			}
			else if (registered_convoys[i]->get_goods_catg_index().is_contained(catg_index)) {
				return true;
			}
		}
	}
	return false;
}

bool haltestelle_t::has_waytype_service(waytype_t wt) const
{
	for( uint32 i=0; i<registered_lines.get_count(); ++i ) {
		if( registered_lines[i]->get_schedule()->get_waytype()==wt) return true;
	}

	for( uint32 i=0; i<registered_convoys.get_count(); ++i ) {
		if( registered_convoys[i]->get_schedule()->get_waytype()==wt) return true;
	}
	return false;
}

bool haltestelle_t::has_no_control_tower() const
{
	return welt->get_settings().get_allow_airports_without_control_towers() ? false : control_towers == 0;
}

void haltestelle_t::calc_transfer_time()
{
	koord ul(32767,32767);
	koord lr(0,0);
	koord pos;
	for(tile_t const& tile : tiles) {
		pos = tile.grund->get_pos().get_2d();

		// First time through, this sets ul / lr to pos.
		// Subsequent times, it pushes ul to lower numbers
		// and lr to higher numbers.
		if(pos.x < ul.x) ul.x = pos.x;
		if(pos.y < ul.y) ul.y = pos.y;
		if(pos.x > lr.x) lr.x = pos.x;
		if(pos.y > lr.y) lr.y = pos.y;
	}

	// Guaranteed to be non-negative
	// Don't add 1 -- a one-tile station should have zero transfer time
	const sint16 x_size = (lr.x - ul.x);
	const sint16 y_size = (lr.y - ul.y);

	// Revised calculation by neroden to have greater granularity.

	// this is the length (in tiles) to walk from the center tile to each of the four sides,
	// added together.  (One tile is "free"; this approximates the previous algorithm for very
	// small stations.)
	const uint32 length_around = x_size + y_size;

	// Approximate the transfer time.  (This is all inlined.)
	const uint32 walking_around = welt->walking_time_tenths_from_distance(length_around);
	// Guess that someone has to walk roughly from the middle to one end, so divide by *4*.
	// Finally, round down to a uint16 (just in case).
	transfer_time = std::min(walking_around / 4u, UINT32_MAX_VALUE);

	// Repeat the process for the transshipment time.  (This is all inlined.)
	const uint32 hauling_around = welt->walk_haulage_time_tenths_from_distance(length_around);
	transshipment_time = std::min(hauling_around / 4u, UINT32_MAX_VALUE);

	// Adjust for overcrowding - transfer time increases with a more crowded stop.
	// TODO: Better separate waiting times for different types of goods.

	// TODO: Consider adding waiting mail here, too
	// This would require a separete mail transfer time.

	if(get_overcrowded_proporion(0) >= 10)
	{
		transfer_time = (uint32)std::min(std::max((sint64)transfer_time, (get_overcrowded_proporion(0) * (2ll * get_overcrowded_proporion(0))) / 10ll), (sint64)transfer_time * 10ll);
	}

	if(get_overcrowded_proporion(2) >= 10)
	{
		transshipment_time = (uint32)std::min(std::max((sint64)transshipment_time, (get_overcrowded_proporion(2) * (2ll * get_overcrowded_proporion(2))) / 10ll), (sint64)transshipment_time * 10ll);
	}

	// For reference, with a transshipment speed of 1 km/h and a walking speed of 5 km/h,
	// and 125 meters per tile, a 1x2 station has a 1:48 transfer penalty for freight
	// and an 18 second transfer penalty for passengers.  A 1x6 station has
	// a 1:48 transfer penalty for passengers and a 9:18 transfer penalty for freight.
	// A large 8 x 4 station has an 18:42 penalty for freight and a 3:42 penalty for passengers.

	// TODO: Consider more sophisticated things here, such as allowing certain extensions to
	// reduce this transshipment time (convyer belts, travellators, etc.).
}

void haltestelle_t::add_waiting_time(uint32 time, halthandle_t halt, uint8 category, uint8 g_class, bool do_not_reset_month)
{
	if(halt.is_bound())
	{
		const waiting_time_map *wt = waiting_times[category][g_class];

		if(!wt->is_contained(halt.get_id()))
		{
			fixed_list_tpl<uint32, 32> tmp;
			waiting_time_set set;
			set.times = tmp;
			set.month = 0;
			waiting_times[category][g_class]->put(halt.get_id(), set);
		}
		waiting_times[category][g_class]->access(halt.get_id())->times.add_to_tail(time);
		if(!do_not_reset_month)
		{
			waiting_times[category][g_class]->access(halt.get_id())->month = 0;
		}
	}
}

void haltestelle_t::set_estimated_arrival_time(uint16 convoy_id, sint64 time)
{
	estimated_convoy_arrival_times.set(convoy_id, time);
}


void haltestelle_t::set_estimated_departure_time(uint16 convoy_id, sint64 time)
{
	estimated_convoy_departure_times.set(convoy_id, time);
}

void haltestelle_t::clear_estimated_timings(uint16 convoy_id)
{
	estimated_convoy_arrival_times.remove(convoy_id);
	estimated_convoy_departure_times.remove(convoy_id);
}

void haltestelle_t::add_line(linehandle_t line)
{
	registered_lines.append_unique(line);
#ifdef ALWAYS_CACHE_SERVICE_INTERVAL
	clear_service_intervals(line->get_schedule());
#else
	update_service_intervals(line->get_schedule());
#endif
}
void haltestelle_t::remove_line(linehandle_t line)
{
	registered_lines.remove(line);
	if(registered_convoys.empty() && registered_lines.empty() && !welt->is_destroying())
	{
		const uint8 max_categories = goods_manager_t::get_max_catg_index();
		for(uint8 i = 0; i < max_categories; i++)
		{
			for(uint8 j = 0; j < goods_manager_t::get_classes_catg_index(i); j++)
			{
				connexions[i][j]->clear();
			}
		}
	}
	update_service_intervals(line->get_schedule());
}

void haltestelle_t::add_convoy(convoihandle_t convoy)
{
	registered_convoys.append_unique(convoy);
#ifdef ALWAYS_CACHE_SERVICE_INTERVAL
	clear_service_intervals(convoy->get_schedule());
#else
	update_service_intervals(convoy->get_schedule());
#endif
}

void haltestelle_t::remove_convoy(convoihandle_t convoy)
{
	registered_convoys.remove(convoy);
	if(registered_convoys.empty() && registered_lines.empty() && !welt->is_destroying())
	{
		const uint8 max_categories = goods_manager_t::get_max_catg_index();
		for(uint8 i = 0; i < max_categories; i++)
		{
			for(uint8 j = 0; j < goods_manager_t::get_classes_catg_index(i); j++)
			{
				connexions[i][j]->clear();
			}
		}
	}
	if (!welt->is_destroying())
	{
		update_service_intervals(convoy->get_schedule());
	}
}

void haltestelle_t::update_service_intervals(schedule_t* sch)
{
	halthandle_t halt;
	for (uint8 i = 0; i < sch->get_count(); i++)
	{
		halt = haltestelle_t::get_halt(sch->entries[i].pos, world()->get_public_player());
		if (halt.is_bound())
		{
			service_frequency_specifier spec;
			spec.y = halt.get_id();
			uint32 freq;
			for(uint8 c = 0; c < goods_manager_t::get_max_catg_index(); c ++)
			{
				freq = calc_service_frequency(halt, c);
				spec.x = c;
				service_frequencies.set(spec, freq);
			}
		}
	}
}

#ifdef ALWAYS_CACHE_SERVICE_INTERVAL
void haltestelle_t::clear_service_intervals(schedule_t* sch)
{
	halthandle_t halt;
	for (uint8 i = 0; i < sch->get_count(); i++)
	{
		halt = haltestelle_t::get_halt(sch->entries[i].pos, world()->get_public_player());
		if (halt.is_bound())
		{
			service_frequency_specifier spec;
			spec.y = halt.get_id();
			for (uint8 c = 0; c < goods_manager_t::get_max_catg_index(); c++)
			{
				spec.x = c;
				service_frequencies.remove(spec);
			}
		}
	}
}
#endif

sint64 haltestelle_t::calc_earliest_arrival_time_at(halthandle_t halt, convoihandle_t &convoy, uint8 catg_index, uint8 g_class) const
{
	const arrival_times_map& next_transfer_arrivals = halt->get_estimated_convoy_arrival_times();
	sint64 best_arrival_time = SINT64_MAX_VALUE;
	sint64 current_time;
	convoihandle_t arrival_convoy;
	for(auto const iter : estimated_convoy_departure_times)
	{
		arrival_convoy.set_id(iter.key);
		if(!arrival_convoy.is_bound())
		{
			continue;
		}

		if(arrival_convoy->get_no_load())
		{
			// Do not wait for a convoy that is set not to load.
			continue;
		}

		if (!arrival_convoy->get_goods_catg_index().is_contained(catg_index) || !arrival_convoy->carries_this_or_lower_class(catg_index, g_class))
		{
			// Do not wait for a convoy that cannot convey this type of load.
			continue;
		}

		if(next_transfer_arrivals.is_contained(iter.key))
		{
			// Potentially relevant convoy - stops at the next transfer
			current_time = next_transfer_arrivals.get(iter.key);
			// Check to see whether it has already left this stop but has not arrived at the destination yet.
			if(current_time < iter.value)
			{
				// It is possible that this is faster even so.
				// TODO: Add calculation code here based on the point to point times rather than skipping.
				continue;
			}

			// Check to see whether the convoy is running late.
			const sint64 this_stop_arrival = estimated_convoy_arrival_times.get(iter.key);
			if(this_stop_arrival <= welt->get_ticks() && !loading_here.is_contained(arrival_convoy))
			{
				// Assume that it will be as late again as it already is (e.g., if it is 2 minutes late so far, assume a total delay of 4 minutes)
				const sint64 estimated_total_delay = (welt->get_ticks() - this_stop_arrival) * waiting_multiplication_factor;
				current_time += estimated_total_delay;
			}

			if(current_time < best_arrival_time)
			{
				best_arrival_time = current_time;
				convoy = arrival_convoy;
			}
		}
	}
	return best_arrival_time;
}

#ifdef MULTI_THREAD
uint32 haltestelle_t::get_transferring_cargoes_count() const
{
	uint32 count = 0;
	for (sint32 i = 0; i < world()->get_parallel_operations() + 2; i++)
	{
		count += transferring_cargoes[i].get_count();
	}
	return count;
}
#endif

bool haltestelle_t::has_pax_user(const uint8 months, bool demand_check) const {
	sint64 count = 0;
	for (uint8 i = 0; i <= months; i++) {
		if (i >= MAX_MONTHS) {
			break;
		}
		count += financial_history[i][HALT_HAPPY];
		count += financial_history[i][HALT_UNHAPPY];
		count += financial_history[i][HALT_TOO_WAITING];
		count += financial_history[i][HALT_TOO_SLOW];
		if (demand_check) {
			count += financial_history[i][HALT_NOROUTE];
		}
		if (count > 0) {
			return true;
		}
	}
	return false;
}

bool haltestelle_t::has_mail_user(const uint8 months, bool demand_check) const {
	sint64 count = 0;
	for (uint8 i = 0; i <= months; i++) {
		if (i >= MAX_MONTHS) {
			break;
		}
		count += financial_history[i][HALT_MAIL_DELIVERED];
		if (demand_check) {
			count += financial_history[i][HALT_MAIL_NOROUTE];
		}
		if (count > 0) {
			return true;
		}
	}
	return false;
}

bool haltestelle_t::is_using() const {
	sint64 count = 0;
	for (uint8 i = 0; i < 3; i++) {
		count += financial_history[i][HALT_CONVOIS_ARRIVED];
		if (count > 0) {
			return true;
		}
	}
	return false;
}

bool haltestelle_t::can_replenish(waytype_t wt, uint16 traction_types) const
{
	for (tile_t const &tile : tiles)
	{
		const gebaeude_t *building = tile.grund->get_building();
		if (building == NULL)
		{
			continue;
		}
		const building_desc_t *desc = building->get_tile()->get_desc();
		if (desc->get_finance_waytype() != wt)
		{
			continue;
		}
		const uint16 replenish_types = desc->get_replenish_types();
		if (replenish_types != 0 && (traction_types == 0 || (replenish_types & traction_types) != 0))
		{
			return true;
		}
	}
	return false;
}


bool haltestelle_t::can_replenish(waytype_t wt) const
{
	return can_replenish(wt, 0);
}


sint64 haltestelle_t::get_loose_vehicle_replenishment_remaining(const vehicle_t *v, sint64 now) const
{
	if (v == NULL || !v->needs_replenishment() || !can_replenish(v->get_waytype(), v->get_desc()->get_traction_type()))
	{
		return 0;
	}
	const sint64 duration = v->get_replenishment_duration();
	const sint64 loose_since = v->get_loose_since();
	if (duration <= 0 || loose_since <= 0)
	{
		return 0;
	}
	return max((sint64)0, loose_since + duration - now);
}


bool haltestelle_t::is_loose_vehicle_replenishment_due(const vehicle_t *v, sint64 now) const
{
	return v != NULL && v->needs_replenishment() && v->get_loose_since() > 0
		&& can_replenish(v->get_waytype(), v->get_desc()->get_traction_type())
		&& get_loose_vehicle_replenishment_remaining(v, now) == 0;
}


void haltestelle_t::refresh_loose_stock_replenishment()
{
	const sint64 now = welt->get_ticks();
	for (auto cnv : laid_over)
	{
		if (!cnv.is_bound() || cnv->get_vehicle_count() == 0)
		{
			continue;
		}
		// A scheduled consist that is laying over keeps its schedule. Only the
		// consists created for vehicles released from a consist are loose stock.
		const schedule_t *const schedule = cnv->get_schedule();
		if (schedule != NULL && !schedule->empty())
		{
			continue;
		}
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *const v = cnv->get_vehicle(i);
			if (is_loose_vehicle_replenishment_due(v, now))
			{
				v->reset_replenishment();
			}
		}
	}
}

void haltestelle_t::set_all_building_tiles()
{

	if (!tiles.empty())
	{
		for(tile_t const& i : tiles) {
			gebaeude_t* building = i.grund->get_building();
			if(building)
			{
				building->set_building_tiles();
			}
		}
	}
}

void haltestelle_t::add_laid_over(convoihandle_t cnv)
{
	laid_over.append_unique(cnv);
}

void haltestelle_t::remove_laid_over(convoihandle_t cnv)
{
	laid_over.remove(cnv);
}

void haltestelle_t::validate_laid_over()
{
	for (slist_tpl<convoihandle_t>::iterator i = laid_over.begin(); i != laid_over.end(); )
	{
		const convoihandle_t cnv = *i;
		if (!cnv.is_bound() || cnv->get_state() != convoi_t::LAYOVER || haltestelle_t::get_halt(cnv->get_pos(), cnv->get_owner()) != self)
		{
			i = laid_over.erase(i);
		}
		else
		{
			++i;
		}
	}
}

// Mirrors the pool eligibility in convoi_t::process_consist_order: a convoy in a
// depot-side or shunting state is not available to consist orders.
static bool is_pool_convoy(convoihandle_t cnv)
{
	if (!cnv.is_bound())
	{
		return false;
	}
	const uint8 state = cnv->get_state();
	return state != convoi_t::MAINTENANCE && state != convoi_t::OVERHAUL && state != convoi_t::REPLENISHING && state != convoi_t::SHUNTING;
}

uint32 haltestelle_t::get_loose_vehicle_count()
{
	uint32 count = 0;
	for (auto cnv : laid_over)
	{
		if (!is_pool_convoy(cnv))
		{
			continue;
		}
		const uint8 vehicle_count = cnv->get_vehicle_count();
		for (uint8 i = 0; i < vehicle_count; i++)
		{
			if (!cnv->get_vehicle(i)->get_is_mothballed())
			{
				count++;
			}
		}
	}
	return count;
}

void haltestelle_t::get_loose_vehicles(vector_tpl<vehicle_t*> &list)
{
	for (auto cnv : laid_over)
	{
		if (!is_pool_convoy(cnv))
		{
			continue;
		}
		const uint8 vehicle_count = cnv->get_vehicle_count();
		for (uint8 i = 0; i < vehicle_count; i++)
		{
			list.append(cnv->get_vehicle(i));
		}
	}
}

void haltestelle_t::evacuate_loose_vehicles()
{
	if (laid_over.empty())
	{
		return;
	}

	// Per-player tallies for the notification below. The last bucket holds
	// vehicles with no owner.
	uint32 moved[MAX_PLAYER_COUNT + 1] = { 0 };
	uint32 sold[MAX_PLAYER_COUNT + 1] = { 0 };
	sint64 charge[MAX_PLAYER_COUNT + 1] = { 0 };
	sint64 proceeds[MAX_PLAYER_COUNT + 1] = { 0 };

	for (auto cnv : laid_over)
	{
		// Only convoys actually standing here (layover, or shunting state that has
		// overwritten layover): a stale entry for a convoy elsewhere must not lose
		// its vehicles.
		if (!cnv.is_bound() || (cnv->get_state() != convoi_t::LAYOVER && cnv->get_state() != convoi_t::SHUNTING))
		{
			continue;
		}
		// Release the tiles that the standing convoy reserved when it was laid over.
		cnv->reserve_own_tiles(true);

		while (cnv->get_vehicle_count() > 0)
		{
			vehicle_t* v = cnv->remove_vehicle_at(0);
			v->set_leading(false);
			v->set_last(false);
			v->discard_cargo();

			player_t* owner = v->get_owner();
			const uint8 owner_nr = owner ? owner->get_player_nr() : MAX_PLAYER_COUNT;
			const koord pos = v->get_pos().get_2d();

			// Remove from the map: the same per-vehicle teardown as convoi_t::destroy.
			grund_t* gr = welt->lookup(v->get_pos());
			v->leave_tile();
			if (gr && gr->ist_uebergang())
			{
				crossing_t* cr = gr->find<crossing_t>();
				if (cr)
				{
					cr->release_crossing(v);
				}
			}
			v->set_flag(obj_t::not_on_map);

			// The nearest depot of the right type and owner.
			depot_t* depot = depot_t::find_nearest_depot(v->get_pos(), v);

			if (depot)
			{
				// Teleport to the depot: charged at 1.1x the straight-line distance
				// at the vehicle's per-km running cost (integer arithmetic only).
				const uint32 km = (shortest_distance(pos, depot->get_pos().get_2d()) * (uint32)welt->get_settings().get_meters_per_tile()) / 1000u;
				const sint64 cost = ((sint64)km * v->get_running_cost(welt) * 11) / 10;
				if (owner)
				{
					owner->book_running_costs(-cost, v->get_desc()->get_waytype());
				}
				moved[owner_nr]++;
				charge[owner_nr] += cost;
				depot->get_vehicle_list().append(v);
			}
			else
			{
				// No depot of the right type and owner: sell for scrap.
				const sint64 value = v->calc_scrap_value();
				if (owner)
				{
					owner->book_new_vehicle(value, pos, v->get_desc()->get_waytype());
					owner->book_vehicle_number(-1, v->get_desc()->get_waytype());
				}
				sold[owner_nr]++;
				proceeds[owner_nr] += value;
				v->before_delete();
				delete v;
			}
		}

		cnv->self_destruct();
	}
	laid_over.clear();

	// Notify every player whose vehicles were affected: a dialogue on their own
	// client and a message in the message list.
	const char* stop_name = get_name();
	for (uint8 pn = 0; pn < MAX_PLAYER_COUNT + 1; pn++)
	{
		if (moved[pn] == 0 && sold[pn] == 0)
		{
			continue;
		}
		char charge_str[64];
		char proceeds_str[64];
		money_to_string(charge_str, (double)charge[pn] / 100.0);
		money_to_string(proceeds_str, (double)proceeds[pn] / 100.0);
		cbuffer_t txt;
		txt.printf(translator::translate("Loose vehicles at %s:\n%d sent to depots (charge: %s)\n%d sold (proceeds: %s)"), stop_name, moved[pn], charge_str, sold[pn], proceeds_str);

		player_t* owner = pn < MAX_PLAYER_COUNT ? welt->get_player(pn) : NULL;
		if (owner == welt->get_active_player())
		{
			create_win(new news_img(txt), w_time_delete, magic_none);
		}
		if (owner)
		{
			welt->get_message()->add_message(txt, get_basis_pos(), message_t::general, PLAYER_FLAG | pn, IMG_EMPTY);
		}
	}
}

bool haltestelle_t::can_lay_over() const
{
	if (!tiles.empty())
	{
		for (auto i : tiles)
		{
			gebaeude_t* building = i.grund->get_building();
			if (building && building->get_tile()->get_desc()->layover_enable())
			{
				return true;
			}
		}
	}
	return false;
}


bool haltestelle_t::is_same_route(const ware_t &ware, linehandle_t line) const
{
	if (line.is_bound()) {
		return (line==get_preferred_line(ware.get_zwischenziel(), ware.get_desc()->get_catg_index(), goods_manager_t::get_classes_catg_index(ware.get_index())-1));
	}
	return false;
}

bool haltestelle_t::is_same_route(const ware_t &ware, convoihandle_t cnv) const
{
	if (cnv.is_bound()) {
		return (cnv == get_preferred_convoy(ware.get_zwischenziel(), ware.get_desc()->get_catg_index(), goods_manager_t::get_classes_catg_index(ware.get_index())-1));
	}
	return false;
}


void haltestelle_t::merge_ware(ware_t ware, slist_tpl<ware_t> &warray, uint8 catg_index, uint8 merge_condition_bits, uint8 ware_state)
{
	linehandle_t preferred_line = linehandle_t();
	convoihandle_t preferred_cnv = convoihandle_t();

	// check route first
	if (!(merge_condition_bits & ignore_ware_data_t::ignore_route)) {
		preferred_line = get_preferred_line(ware.get_zwischenziel(), ware.get_desc()->get_catg_index(), goods_manager_t::get_classes_catg_index(ware.get_index()) - 1);
		if (!preferred_line.is_bound()) {
			preferred_cnv = get_preferred_convoy(ware.get_zwischenziel(), ware.get_desc()->get_catg_index(), goods_manager_t::get_classes_catg_index(ware.get_index()) - 1);
		}
	}

	// Remove unnecessary data
	if (merge_condition_bits & ignore_ware_data_t::ignore_goal_stop) {
		ware.set_ziel(halthandle_t());
	}
	if ((merge_condition_bits & ignore_ware_data_t::ignore_route)) {
		// "Via stop" and "wealth class" are required for displaying the route, so it must not be executed.
		if (merge_condition_bits & ignore_ware_data_t::ignore_via_stop) {
			ware.set_zwischenziel(halthandle_t());
		}
		if (merge_condition_bits & ignore_ware_data_t::ignore_class) {
			ware.g_class = 0;
		}
	}
	if (merge_condition_bits & ignore_ware_data_t::ignore_class) {
		ware.is_commuting_trip = false;
	}
	if (merge_condition_bits & ignore_ware_data_t::ignore_origin_stop) {
		ware.set_origin(halthandle_t());
	}
	if (merge_condition_bits & ignore_ware_data_t::ignore_destination) {
		ware.set_zielpos(koord::invalid);
	}

	FOR(slist_tpl<ware_t>, j, warray) {
		// check route
		if (!(merge_condition_bits & ignore_ware_data_t::ignore_route)) {
			if (merge_condition_bits & ignore_ware_data_t::ignore_class) {
				ware.g_class = goods_manager_t::get_classes_catg_index(ware.get_index()) - 1;
			}
			if (preferred_line.is_bound()) {
				if (is_same_route(j, preferred_line)) {
					// Set the same relay station to merge ware
					// This is hidden data for displaying routes and is not actually displayed.
					if ((merge_condition_bits & ignore_ware_data_t::ignore_via_stop)) {
						ware.set_zwischenziel(j.get_zwischenziel());
					}
				}
				else {
					continue; // cannot merge
				}
			}
			else if (preferred_cnv.is_bound() && !is_same_route(j, preferred_cnv)) {
				if (is_same_route(j, preferred_cnv)) {
					if ((merge_condition_bits & ignore_ware_data_t::ignore_via_stop)) {
						ware.set_zwischenziel(j.get_zwischenziel());
					}
				}
				else {
					continue; // cannot merge
				}
			}
		}

		if (j.can_merge_with(ware)) {
			ware.menge += j.menge;
			warray.remove(j);
			break;
		}
	}
	warray.append(ware);
}

uint32 haltestelle_t::get_ware(slist_tpl<ware_t> &warray, uint8 catg_index, uint8 merge_condition_bits, uint8 ware_state, linehandle_t line, convoihandle_t cnv, uint8 entry_start, uint8 entry_end)
{
	uint32 sum=0;
	if (!ware_state) {
		// waiting cargoes
		const vector_tpl<ware_t> * chk_warray = cargo[catg_index];
		if (chk_warray != NULL) {
			const schedule_t *schedule = cnv.is_bound() ? cnv->get_schedule() : line.is_bound() ? line->get_schedule() : NULL;
			const player_t *player = cnv.is_bound() ? cnv->get_owner() : line.is_bound() ? line->get_owner(): NULL;
			slist_tpl<halthandle_t> halt_list;
			if (schedule!=NULL) {
				uint16 to=(uint16)entry_end;
				to = min(entry_end+1, schedule->entries.get_count());
				if (to<(uint16)entry_start) {
					to += schedule->entries.get_count();
				}

				for (uint16 i = entry_start; i < to; i++) {
					const uint16 check_index=i%schedule->entries.get_count();
					const halthandle_t halt = haltestelle_t::get_halt(schedule->entries[check_index].pos, player);
					if (halt.is_bound() && halt!=self) {
						halt_list.append_unique(halt);
					}
				}
			}

			FOR(vector_tpl<ware_t>, const& i, *chk_warray) {
				ware_t ware = i;
				if (line.is_bound()) {
					if (!halt_list.is_contained(ware.get_zwischenziel())) {
						continue;
					}

					if (line != get_preferred_line(ware.get_zwischenziel(), ware.get_desc()->get_catg_index(), goods_manager_t::get_classes_catg_index(ware.get_index()) - 1))
					{
						continue;
					}
				}
				if (cnv.is_bound()) {
					if (cnv != get_preferred_convoy(ware.get_zwischenziel(), ware.get_desc()->get_catg_index(), goods_manager_t::get_classes_catg_index(ware.get_index()) - 1))
					{
						continue;
					}
				}

				if (ware.menge) {
					sum += ware.menge;
					merge_ware(ware, warray, catg_index, merge_condition_bits);
				}
				else {
					// error
					// For some reason sometimes 0 cargoes are found...
					dbg->warning("haltestelle_t::get_ware", "%s with quantity 0 is wandering at %s", ware.get_name(),get_name());
				}
			}
		}
	}
	else {
		// transferring cargoes
#ifdef MULTI_THREAD
		sint32 po = world()->get_parallel_operations() + 2;
#else
		sint32 po = 1;
#endif
		for (sint32 i = 0; i < po; i++)
		{
			FOR(vector_tpl<transferring_cargo_t>, tc, transferring_cargoes[i])
			{
				ware_t ware = tc.ware;
				ware.set_last_transfer(self);
				if (catg_index == ware.get_desc()->get_catg_index() && ware.menge) {
					// check transfer in or out
					if (ware_state==1 && ware.get_zwischenziel()==self) {
						ware.set_zwischenziel(halthandle_t());
						// transfer out
						continue;
					}
					else if (ware_state==2 && ware.get_zwischenziel()!=self) {
						// transfer in
						continue;
					}
					sum += ware.menge;
					if (ware_state == 2) {
						merge_condition_bits |= ignore_route;
						merge_condition_bits |= ignore_goal_stop;
					}
					merge_ware(ware, warray, catg_index, merge_condition_bits, ware_state);
				}
			}
		}
	}

	return sum;
}
