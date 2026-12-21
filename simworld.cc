/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <algorithm>
#include <limits>
#include <functional>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>

#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <xmmintrin.h>
#define SIM_PREFETCH_T0(addr) _mm_prefetch(reinterpret_cast<const char *>(addr), _MM_HINT_T0)
#elif defined(__GNUC__) || defined(__clang__)
#define SIM_PREFETCH_T0(addr) __builtin_prefetch((addr), 0, 3)
#else
#define SIM_PREFETCH_T0(addr) ((void)(addr))
#endif

#include "path_explorer.h"

#include "dataobj/route.h"
#include "simcity.h"
#include "simcolor.h"
#include "simconvoi.h"
#include "simdebug.h"
#include "simdepot.h"
#include "simfab.h"
#include "display/simgraph.h"
#include "display/viewport.h"
#include "simhalt.h"
#include "display/simimg.h"
#include "siminteraction.h"
#include "simintr.h"
#include "simlinemgmt.h"
#include "simloadingscreen.h"
#include "simmenu.h"
#include "simmesg.h"
#include "simskin.h"
#include "simsound.h"
#include "sys/simsys.h"
#include "simticker.h"
#include "simunits.h"
#include "simversion.h"
#include "display/simview.h"
#include "simtool.h"
#include "gui/simwin.h"
#include "simworld.h"

#include "vehicle/pedestrian.h"

#include "tpl/vector_tpl.h"
#include "tpl/binary_heap_tpl.h"
#include "tpl/ordered_vector_tpl.h"
#include "tpl/stringhashtable_tpl.h"

#include "boden/boden.h"
#include "boden/wasser.h"

#include "old_blockmanager.h"
#include "vehicle/vehicle.h"
#include "vehicle/simroadtraffic.h"
#include "vehicle/movingobj.h"
#include "boden/wege/schiene.h"

#include "obj/zeiger.h"
#include "obj/baum.h"
#include "obj/signal.h"
#include "obj/roadsign.h"
#include "obj/wayobj.h"
#include "obj/groundobj.h"
#include "obj/gebaeude.h"
#include "obj/leitung2.h"

#include "boden/wege/runway.h"

#include "gui/password_frame.h"
#include "gui/messagebox.h"
#include "gui/help_frame.h"
#include "gui/minimap.h"
#include "gui/player_frame_t.h"
#include "gui/components/gui_convoy_assembler.h"

#include "network/network.h"
#include "network/network_file_transfer.h"
#include "network/network_socket_list.h"
#include "network/network_cmd_ingame.h"
#include "dataobj/height_map_loader.h"
#include "dataobj/ribi.h"
#include "dataobj/translator.h"
#include "dataobj/loadsave.h"
#include "dataobj/scenario.h"
#include "dataobj/settings.h"
#include "dataobj/environment.h"
#include "dataobj/freelist.h"
#include "dataobj/powernet.h"
#include "dataobj/marker.h"

#include "utils/cbuffer_t.h"
#include "utils/simrandom.h"
#include "utils/simstring.h"

#include "network/memory_rw.h"

#include "bauer/brueckenbauer.h"
#include "bauer/tunnelbauer.h"
#include "bauer/pier_builder.h"
#include "bauer/fabrikbauer.h"
#include "bauer/wegbauer.h"
#include "bauer/hausbauer.h"
#include "bauer/vehikelbauer.h"
#include "bauer/hausbauer.h"
#include "bauer/goods_manager.h"

#include "descriptor/ground_desc.h"
#include "descriptor/intro_dates.h"
#include "descriptor/sound_desc.h"
#include "descriptor/tunnel_desc.h"
#include "descriptor/bridge_desc.h"
#include "descriptor/citycar_desc.h"
#include "descriptor/building_desc.h"

#include "player/simplay.h"
#include "player/finance.h"
#include "player/ai_passenger.h"
#include "player/ai_goods.h"

#include "world/terraformer.h"
#include "io/rdwr/adler32_stream.h"
#include "dataobj/tabfile.h" // For reload of simuconf.tab to override savegames


#include "pathes.h"


#ifdef MULTI_THREAD
#include "utils/simthread.h"

static vector_tpl<pthread_t> private_car_route_threads;
static vector_tpl<pthread_t> step_passengers_and_mail_threads;
static vector_tpl<pthread_t> individual_convoy_step_threads;
static vector_tpl<pthread_t> path_explorer_threads;
static pthread_t convoy_step_master_thread;
static pthread_t path_explorer_thread;

static pthread_attr_t thread_attributes;
static pthread_mutexattr_t mutex_attributes;

//static pthread_mutex_t private_car_route_mutex = PTHREAD_MUTEX_INITIALIZER;
//pthread_mutex_t karte_t::step_passengers_and_mail_mutex = PTHREAD_MUTEX_INITIALIZER;
//static pthread_mutex_t path_explorer_await_mutex = PTHREAD_MUTEX_INITIALIZER;

pthread_mutex_t karte_t::private_car_route_mutex;
bool karte_t::private_car_route_mutex_initialised;
pthread_mutex_t karte_t::step_passengers_and_mail_mutex;
static pthread_mutex_t path_explorer_await_mutex;

pthread_cond_t karte_t::private_car_start_cond;
pthread_cond_t karte_t::private_car_done_cond;
sint32 karte_t::private_car_cycle_claims_remaining = 0;
sint32 karte_t::private_car_cities_running = 0;
sint32 karte_t::private_car_cities_suspended = 0;
uint32 karte_t::private_car_generation = 0;
sint32 karte_t::private_car_step_outstanding = 0;
static simthread_barrier_t step_passengers_and_mail_barrier;
static simthread_barrier_t path_explorer_barrier;
static simthread_barrier_t step_convoys_barrier_internal;
simthread_barrier_t karte_t::step_convoys_barrier_external;

bool karte_t::threads_initialised = false;

thread_local uint32 karte_t::passenger_generation_thread_number;
thread_local uint32 karte_t::marker_index = UINT32_MAX_VALUE;

vector_tpl<convoihandle_t> convoys_next_step;

vector_tpl<pedestrian_t*> *karte_t::pedestrians_added_threaded;
vector_tpl<private_car_t*> *karte_t::private_cars_added_threaded;
#endif
sint32 karte_t::cities_to_process = 0;
#ifdef MULTI_THREAD
vector_tpl<nearby_halt_t> *karte_t::start_halts;
vector_tpl<halthandle_t> *karte_t::destination_list;
#else
vector_tpl<nearby_halt_t> karte_t::start_halts;
vector_tpl<halthandle_t> karte_t::destination_list;
#endif


static uint32 last_clients = -1;
static uint8 last_active_player_nr = 0;
static std::string last_network_game;


// Server announcements are sent from a worker thread so that a slow DNS lookup or an
// unresponsive server list cannot stop the simulation loop. The payload is built on the
// main thread, so the worker reads no world or simulation state; it only performs the
// HTTP request. Only the most recent pending announcement is kept.
#ifdef MULTI_THREAD
static pthread_mutex_t server_announce_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t server_announce_cond = PTHREAD_COND_INITIALIZER;
static bool server_announce_thread_started = false;
static cbuffer_t server_announce_pending;
static std::string server_announce_pending_server;
static bool server_announce_pending_valid = false;
static bool server_announce_in_progress = false;
#endif
static bool server_announce_result_ready = false;
static bool server_announce_result_success = false;
static bool server_announce_error_shown = false;

#ifdef MULTI_THREAD
static void *server_announce_thread_func(void *)
{
	for(;;) {
		cbuffer_t payload;
		std::string configured_server;
		pthread_mutex_lock(&server_announce_mutex);
		while (!server_announce_pending_valid) {
			pthread_cond_wait(&server_announce_cond, &server_announce_mutex);
		}
		payload = server_announce_pending;
		configured_server = server_announce_pending_server;
		server_announce_pending.clear();
		server_announce_pending_server.clear();
		server_announce_pending_valid = false;
		server_announce_in_progress = true;
		pthread_mutex_unlock(&server_announce_mutex);

		const char *err = network_http_post_list_server(configured_server.c_str(), ANNOUNCE_URL, payload.get_str(), NULL);

		if (err != NULL) {
			dbg->warning("server_announce", "could not contact the server list: %s", err);
		}

		pthread_mutex_lock(&server_announce_mutex);
		server_announce_in_progress = false;
		server_announce_result_ready = true;
		server_announce_result_success = (err == NULL);
		pthread_mutex_unlock(&server_announce_mutex);
	}
	return NULL;
}
#endif

static void queue_server_announce(const cbuffer_t &payload)
{
#ifdef MULTI_THREAD
	bool queued = false;
	pthread_mutex_lock(&server_announce_mutex);
	if (!server_announce_thread_started) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, server_announce_thread_func, NULL) == 0) {
			pthread_detach(thread);
			server_announce_thread_started = true;
		}
	}
	if (server_announce_thread_started) {
		server_announce_pending = payload;
		server_announce_pending_server = env_t::list_server;
		server_announce_pending_valid = true;
		pthread_cond_signal(&server_announce_cond);
		queued = true;
	}
	pthread_mutex_unlock(&server_announce_mutex);
	if (queued) {
		return;
	}
#endif
	// Single-threaded build, or the worker could not be created: send synchronously.
	const char *err = network_http_post_list_server(env_t::list_server.c_str(), ANNOUNCE_URL, payload.get_str(), NULL);
	if (err != NULL) {
		dbg->warning("server_announce", "could not contact the server list: %s", err);
	}
#ifdef MULTI_THREAD
	pthread_mutex_lock(&server_announce_mutex);
#endif
	server_announce_result_ready = true;
	server_announce_result_success = (err == NULL);
#ifdef MULTI_THREAD
	pthread_mutex_unlock(&server_announce_mutex);
#endif
}

// Give the announcement worker a bounded amount of time to finish before the network core
// is shut down. The wait ends when the worker is idle or the timeout expires.
static void server_announce_wait_idle(uint32 timeout_ms)
{
#ifdef MULTI_THREAD
	if (!server_announce_thread_started) {
		return;
	}
	const uint32 end = dr_time() + timeout_ms;
	for(;;) {
		pthread_mutex_lock(&server_announce_mutex);
		const bool idle = !server_announce_pending_valid && !server_announce_in_progress;
		pthread_mutex_unlock(&server_announce_mutex);
		if (idle || (sint32)(end - dr_time()) <= 0) {
			return;
		}
		dr_sleep(10);
	}
#else
	(void)timeout_ms;
#endif
}

static void poll_server_announce_result()
{
	bool result_ready = false;
	bool result_success = false;
#ifdef MULTI_THREAD
	pthread_mutex_lock(&server_announce_mutex);
#endif
	if (server_announce_result_ready) {
		result_ready = true;
		result_success = server_announce_result_success;
		server_announce_result_ready = false;
	}
#ifdef MULTI_THREAD
	pthread_mutex_unlock(&server_announce_mutex);
#endif
	if (!result_ready) {
		return;
	}
	if (result_success) {
		server_announce_error_shown = false;
	}
	else if (!server_announce_error_shown) {
		server_announce_error_shown = true;
		create_win(new news_img("Could not contact the server list.\nThe server will keep running and retry later.\nIt may not appear in the server list until then."), w_time_delete, magic_none);
	}
}


karte_t* karte_t::world = NULL;

stringhashtable_tpl<karte_t::missing_level_t, N_BAGS_MEDIUM>missing_pak_names;

#ifdef MULTI_THREAD
#include "utils/simthread.h"
#include <semaphore.h>

bool spawned_world_threads=false; // global job indicator array
static simthread_barrier_t world_barrier_start;
static simthread_barrier_t world_barrier_end;


// to start a thread
typedef struct{
	karte_t *welt;
	int thread_num;
	sint16 x_step;
	sint16 x_world_max;
	sint16 y_min;
	sint16 y_max;
	sem_t* wait_for_previous;
	sem_t* signal_to_next;
	xy_loop_func function;
	bool keep_running;
} world_thread_param_t;


// now the parameters
static world_thread_param_t world_thread_param[MAX_THREADS];

void *karte_t::world_xy_loop_thread(void *ptr)
{
	world_thread_param_t *param = reinterpret_cast<world_thread_param_t *>(ptr);

	bool keep_running = false;
	do {
		simthread_barrier_wait( &world_barrier_start ); // wait for all to start

		sint16 x_min = 0;
		sint16 x_max = param->x_step;

		while(  x_min < param->x_world_max  ) {
			// wait for predecessor to finish its block
			if(  param->wait_for_previous  ) {
				sem_wait( param->wait_for_previous );
			}
			(param->welt->*(param->function))(x_min, x_max, param->y_min, param->y_max);

			// signal to next thread that we finished one block
			if(  param->signal_to_next  ) {
				sem_post( param->signal_to_next );
			}
			x_min = x_max;
			x_max = min(x_max + param->x_step, param->x_world_max);
		}

		// the main thread writes to param->keep_running between world_barrier_end and world_barrier_start
		// so we have to copy the old value
		keep_running = param->keep_running;

		simthread_barrier_wait( &world_barrier_end ); // wait for all to finish
	} while (keep_running);

	return NULL;
}
#endif


void karte_t::world_xy_loop(xy_loop_func function, uint8 flags)
{
	const bool use_grids = (flags & GRIDS_FLAG) == GRIDS_FLAG;
	uint16 max_x = use_grids?(cached_grid_size.x+1):cached_grid_size.x;
	uint16 max_y = use_grids?(cached_grid_size.y+1):cached_grid_size.y;
#ifdef MULTI_THREAD
	set_random_mode( INTERACTIVE_RANDOM ); // do not allow simrand() here!

	const bool sync_x_steps = (flags & SYNCX_FLAG) == SYNCX_FLAG;

	// semaphores to synchronize progress in x direction
	sem_t sems[MAX_THREADS-1];

	for(  int t = 0;  t < env_t::num_threads;  t++  ) {
		if(  sync_x_steps  &&  t < env_t::num_threads - 1  ) {
			sem_init(&sems[t], 0, 0);
		}

		world_thread_param[t].welt = this;
		world_thread_param[t].thread_num = t;
		world_thread_param[t].x_step = sync_x_steps ? min( 64, max_x / env_t::num_threads ) : max_x;
		world_thread_param[t].x_world_max = max_x;
		world_thread_param[t].y_min = (t * max_y) / env_t::num_threads;
		world_thread_param[t].y_max = ((t + 1) * max_y) / env_t::num_threads;
		world_thread_param[t].function = function;

		world_thread_param[t].wait_for_previous = sync_x_steps  &&  t > 0 ? &sems[t-1] : NULL;
		world_thread_param[t].signal_to_next    = sync_x_steps  &&  t < env_t::num_threads - 1 ? &sems[t] : NULL;

		world_thread_param[t].keep_running = t < env_t::num_threads - 1;
	}

	if(  !spawned_world_threads  ) {
		// we can do the parallel display using posix threads ...
		pthread_t thread[MAX_THREADS];
		/* Initialize and set thread detached attribute */
		pthread_attr_t attr;
		pthread_attr_init( &attr );
		pthread_attr_setdetachstate( &attr, PTHREAD_CREATE_DETACHED );
		// init barrier
		simthread_barrier_init( &world_barrier_start, NULL, env_t::num_threads );
		simthread_barrier_init( &world_barrier_end, NULL, env_t::num_threads );

		for(  int t = 0;  t < env_t::num_threads - 1;  t++  ) {
			if(  pthread_create( &thread[t], &attr, world_xy_loop_thread, (void *)&world_thread_param[t] )  ) {
				dbg->fatal( "karte_t::world_xy_loop()", "cannot multithread, error at thread #%i", t+1 );
			}
		}
		spawned_world_threads = true;
		pthread_attr_destroy( &attr );
	}

	// and start processing; the last we can run ourselves
	world_xy_loop_thread(&world_thread_param[env_t::num_threads-1]);

	// return from thread
	for(  int t = 0;  t < env_t::num_threads - 1;  t++  ) {
		if(  sync_x_steps  ) {
			sem_destroy(&sems[t]);
		}
	}

	clear_random_mode( INTERACTIVE_RANDOM ); // do not allow simrand() here!

#else
	// slow serial way of display
	(this->*function)( 0, max_x, 0, max_y );
#endif
}


void karte_t::recalc_season_snowline(bool set_pending)
{
	static const sint8 mfactor[12] = { 99, 95, 80, 50, 25, 10, 0, 5, 20, 35, 65, 85 };
	static const uint8 month_to_season[12] = { 2, 2, 2, 3, 3, 0, 0, 0, 0, 1, 1, 2 };

	// calculate snowline with day precision
	// use linear interpolation
	const sint32 ticks_this_month = get_ticks() & (karte_t::ticks_per_world_month - 1);
	const sint32 factor = mfactor[last_month] + (  ( (mfactor[(last_month + 1) % 12] - mfactor[last_month]) * (ticks_this_month >> 12) ) >> (karte_t::ticks_per_world_month_shift - 12) );

	// just remember them
	const uint8 old_season = season;
	const sint16 old_snowline = snowline;

	// and calculate new values
	season = month_to_season[last_month];   //  (2+last_month/3)&3; // summer always zero
	if(  old_season != season  && set_pending  ) {
		pending_season_change++;
	}

	const sint16 winterline = settings.get_winter_snowline();
	const sint16 summerline = settings.get_climate_borders()[arctic_climate] + 1;
	snowline = summerline - (sint16)(((summerline-winterline)*factor)/100) + groundwater;
	if(  old_snowline != snowline  && set_pending  ) {
		pending_snowline_change++;
	}
}

void karte_t::perlin_hoehe_loop( sint16 x_min, sint16 x_max, sint16 y_min, sint16 y_max )
{
	for(  int y = y_min;  y < y_max;  y++  ) {
		for(  int x = x_min; x < x_max;  x++  ) {
			// loop all tiles
			koord k(x,y);
			sint16 const h = perlin_hoehe(&settings, k, koord(0, 0));
			set_grid_hgt_nocheck( k, (sint8) h);
		}
	}
}


sint32 karte_t::perlin_hoehe(settings_t const* const sets, koord k, koord const size, sint32 map_size_max)
{
	// replace the fixed values with your settings. Amplitude is the top highness of the mountains,
	// frequency is something like landscape 'roughness'; amplitude may not be greater than 160.0 !!!
	// please don't allow frequencies higher than 0.8, it'll break the AI's pathfinding.
	// Frequency values of 0.5 .. 0.7 seem to be ok, less is boring flat, more is too crumbled
	// the old defaults are given here: f=0.6, a=160.0
	switch( sets->get_rotation() ) {
		// 0: do nothing
		case 1: k = koord(k.y,size.x-k.x); break;
		case 2: k = koord(size.x-k.x,size.y-k.y); break;
		case 3: k = koord(size.y-k.y,k.x); break;
	}
//    double perlin_noise_2D(double x, double y, double persistence);
//    return ((int)(perlin_noise_2D(x, y, 0.6)*160.0)) & 0xFFFFFFF0;
	k = k + koord(sets->get_origin_x(), sets->get_origin_y());
	double map_roughness = sets->get_map_roughness();
	double mountain_height = sets->get_max_mountain_height();

	// This allows for different regions to have different landscapes - but
	// the transitions between regions are too harsh and it is not easy to
	// change this without vastly more sophisticated code.
	/*
	const uint8 region = get_region(k, sets);
	if (region == 0)
	{
		//map_roughness -= 0.2;
		mountain_height -= 50;
	}
	if (region == 3)
	{
		//map_roughness += 0.2;
		mountain_height += 50;
	}
	if (region == 2)
	{
		//map_roughness += 0.3;
		mountain_height += 100;
	}*/
	return ((int)(perlin_noise_2D(k.x, k.y, map_roughness, map_size_max)*(double)mountain_height)) / 16;
}

sint32 karte_t::perlin_hoehe(settings_t const* const sets, koord k, koord const size)
{
	return perlin_hoehe(sets, k, size, cached_size_max);
}


void karte_t::cleanup_grounds_loop( sint16 x_min, sint16 x_max, sint16 y_min, sint16 y_max )
{
	for(  int y = y_min;  y < y_max;  y++  ) {
		for(  int x = x_min; x < x_max;  x++  ) {
			planquadrat_t *pl = access_nocheck(x,y);
			koord k(x,y);
			slope_t::type slope = calc_natural_slope(k);
			sint8 height = min_hgt_nocheck(k);
			sint8 water_hgt = get_water_hgt_nocheck(k);

			if(  height < water_hgt) {
				const sint8 disp_hn_sw = max( height + corner_sw(slope), water_hgt );
				const sint8 disp_hn_se = max( height + corner_se(slope), water_hgt );
				const sint8 disp_hn_ne = max( height + corner_ne(slope), water_hgt );
				const sint8 disp_hn_nw = max( height + corner_nw(slope), water_hgt );
				height = water_hgt;
				slope = encode_corners(disp_hn_sw - height, disp_hn_se - height, disp_hn_ne - height, disp_hn_nw - height);
			}

			if(  max_hgt_nocheck(k) <= water_hgt  ) {
				// create water
				pl->kartenboden_setzen( new wasser_t(koord3d( k, height)), true /* do not calc_image for water tiles */ );
			}
			else {
				// create ground
				pl->kartenboden_setzen( new boden_t(koord3d( k, height), slope ) );
			}

			if(  max_hgt_nocheck(k) > water_hgt  ) {
				set_water_hgt_nocheck(k, groundwater-4);
			}
		}
	}
}


void karte_t::cleanup_karte( int xoff, int yoff )
{
	// we need a copy to smooth the map to a realistic level
	const sint32 grid_size = (get_size().x+1)*(sint32)(get_size().y+1);
	sint8 *grid_hgts_cpy = new sint8[grid_size];
	memcpy( grid_hgts_cpy, grid_hgts, grid_size );

	// the trick for smoothing is to raise each tile by one
	sint32 i,j;
	for(j=0; j<=get_size().y; j++) {
		for(i=j>=yoff?0:xoff; i<=get_size().x; i++) {
			raise_grid_to(i,j, grid_hgts_cpy[i+j*(get_size().x+1)] + 1);
		}
	}
	delete [] grid_hgts_cpy;

	// but to leave the map unchanged, we lower the height again
	for(j=0; j<=get_size().y; j++) {
		for(i=j>=yoff?0:xoff; i<=get_size().x; i++) {
			grid_hgts[i+j*(get_size().x+1)] --;
		}
	}

	if(  xoff==0 && yoff==0  ) {
//		world_xy_loop(&karte_t::cleanup_grounds_loop, 0);
		cleanup_grounds_loop( 0, get_size().x, 0, get_size().y );
	}
	else {
		cleanup_grounds_loop( 0, get_size().x, yoff, get_size().y );
		cleanup_grounds_loop( xoff, get_size().x, 0, yoff );
	}
}


void karte_t::begin_world_change()
{
	++world_generation;
	if (step_depth > 0)
	{
		dbg->error("karte_t::begin_world_change",
			"the map is being destroyed, initialised or loaded while karte_t::step() is running; the step will be abandoned");
	}
}


void karte_t::destroy()
{
	is_sound = false; // karte_t::play_sound_area_clipped needs valid zeiger (pointer/drawer)
	begin_world_change();
	destroying = true;
	if (second_hand_market != NULL)
	{
		second_hand_market->clear();
	}
	DBG_MESSAGE("karte_t::destroy()", "destroying world");

#ifdef MULTI_THREAD
	suspend_private_car_threads();
	destroy_threads();
	DBG_MESSAGE("karte_t::destroy()", "threads destroyed");
#else
	delete[] transferring_cargoes;
	transferring_cargoes = NULL;
#endif

	passenger_origins.clear();
	mail_origins_and_targets.clear();

	for (uint8 i = 0; i < goods_manager_t::passengers->get_number_of_classes(); i++)
	{
		commuter_targets[i].clear();
		visitor_targets[i].clear();
	}

	uint32 max_display_progress = 256+cities.get_count()*10 + haltestelle_t::get_alle_haltestellen().get_count() + convoi_array.get_count() + (cached_size.x*cached_size.y)*2;
	uint32 old_progress = 0;

	loadingscreen_t ls( translator::translate("Destroying map ..."), max_display_progress, true );

	// rotate the map until it can be saved
	nosave_warning = false;
	if(  nosave  ) {
		max_display_progress += 256;
		for( int i=0;  i<4  &&  nosave;  i++  ) {
			DBG_MESSAGE("karte_t::destroy()", "rotating");
			rotate90();
		}
		old_progress += 256;
		ls.set_max( max_display_progress );
		ls.set_progress( old_progress );
	}
	if(nosave) {
		dbg->fatal( "karte_t::destroy()","Map cannot be cleanly destroyed in any rotation!" );
	}

	goods_in_game.clear();

	DBG_MESSAGE("karte_t::destroy()", "label clear");
	labels.clear();

	if(zeiger) {
		zeiger->set_pos(koord3d::invalid);
		delete zeiger;
		zeiger = NULL;
	}

	old_progress += 256;
	ls.set_progress( old_progress );

	// removes all moving stuff from the sync_step
	sync.clear();
	sync_eyecandy.clear();
	sync_way_eyecandy.clear();
	old_progress += cached_size.x*cached_size.y;
	ls.set_progress( old_progress );
	DBG_MESSAGE("karte_t::destroy()", "sync list cleared");

	// all convois aufraeumen
	while (!convoi_array.empty()) {
		convoihandle_t cnv = convoi_array.back();
		cnv->destroy();
		old_progress ++;
		if(  (old_progress&0x00FF) == 0  ) {
			ls.set_progress( old_progress );
		}
	}
	convoi_array.clear();
	DBG_MESSAGE("karte_t::destroy()", "convois destroyed");

	// all haltestellen aufraeumen
	old_progress += haltestelle_t::get_alle_haltestellen().get_count();
	haltestelle_t::destroy_all();
	DBG_MESSAGE("karte_t::destroy()", "stops destroyed");
	ls.set_progress( old_progress );

	// delete towns first (will also delete all their houses)
	// for the next game we need to remember the desired number ...
	sint32 const no_of_cities = settings.get_city_count();
	for(  uint32 i=0;  !cities.empty();  i++  ) {
		remove_city(cities.front());
		old_progress += 10;
		if(  (i&0x00F) == 0  ) {
			ls.set_progress( old_progress );
		}
	}
	settings.set_city_count(no_of_cities);

	DBG_MESSAGE("karte_t::destroy()", "towns destroyed");

	ls.set_progress( old_progress );

	// Clear road_occupancy before destroying plan so ~grund_t skips updates.
	delete [] road_occupancy;
	road_occupancy = NULL;
	road_occ_blocks_x = 0;

	// dinge aufraeumen
	cached_grid_size.x = cached_grid_size.y = 1;
	cached_size.x = cached_size.y = 0;
	delete[] plan;
	plan = NULL;
	DBG_MESSAGE("karte_t::destroy()", "planquadrat destroyed");

	old_progress += (cached_size.x*cached_size.y)/2;
	ls.set_progress( old_progress );

	// gitter aufraeumen
	delete [] grid_hgts;
	grid_hgts = NULL;

	delete [] water_hgts;
	water_hgts = NULL;

	// player cleanup
	for(int i=0; i<MAX_PLAYER_COUNT; i++) {
		delete players[i];
		players[i] = NULL;
	}
	DBG_MESSAGE("karte_t::destroy()", "player destroyed");

	old_progress += (cached_size.x*cached_size.y)/4;
	ls.set_progress( old_progress );

	// all fabriken aufraeumen
	// Clean up all factories
	for(auto const f : fab_list)
	{
		delete f;
	}
	fab_list.clear();
	DBG_MESSAGE("karte_t::destroy()", "factories destroyed");

	// hier nur entfernen, aber nicht loeschen
	world_attractions.clear();
	DBG_MESSAGE("karte_t::destroy()", "attraction list destroyed");

	weg_t::clear_travel_time_updates();
	weg_t::clear_list_of__ways();
	// The private car route maps' merge bookkeeping references way objects; it must
	// not survive the world (a server reloads its world in-process when a client
	// joins, and a stale entry here caused a use-after-free in the merge).
	weg_t::private_car_route_map::clear_transient_state();
	DBG_MESSAGE("karte_t::destroy()", "way list destroyed");

	delete scenario;
	scenario = NULL;

	senke_t::new_world();
	pumpe_t::new_world();

	bool empty_depot_list = depot_t::get_depot_list().empty();
	assert( empty_depot_list );
	(void)empty_depot_list;

	// The registry stores pointers to depot name buffers, and every depot has now been destroyed.
	world_names.clear();

	DBG_MESSAGE("karte_t::destroy()", "world destroyed");

	// Added by : B.Gabriel
	route_t::TERM_NODES();

	// Added by : Knightly
	path_explorer_t::finalise();

	DBG_MESSAGE("karte_t::destroy()", "world destroyed");
	destroying = false;
#ifdef MULTI_THREAD
	cities_to_process = 0;
	private_car_cycle_claims_remaining = 0;
	private_car_cities_running = 0;
	private_car_cities_suspended = 0;
	private_car_step_outstanding = 0;
	terminating_threads = false;
#endif
}


void karte_t::register_reserved_way(schiene_t *way, uint16 holder_id)
{
	assert(holder_id != 0);
	assert(holder_id < reservation_buckets.get_count());
	assert(way->reservation_index == UINT32_MAX_VALUE);
	if (holder_id == 0 || holder_id >= reservation_buckets.get_count() || way->reservation_index != UINT32_MAX_VALUE)
	{
		dbg->fatal("karte_t::register_reserved_way", "Invalid holder %u or back-index %u", holder_id, way->reservation_index);
	}
	vector_tpl<schiene_t *> &bucket = reservation_buckets[holder_id];
	way->reservation_index = bucket.get_count();
	bucket.append(way);
}


void karte_t::unregister_reserved_way(schiene_t *way, uint16 holder_id)
{
	assert(holder_id != 0);
	assert(holder_id < reservation_buckets.get_count());
	if (holder_id == 0 || holder_id >= reservation_buckets.get_count())
	{
		dbg->fatal("karte_t::unregister_reserved_way", "Invalid holder %u", holder_id);
	}
	vector_tpl<schiene_t *> &bucket = reservation_buckets[holder_id];
	const uint32 index = way->reservation_index;
	const bool valid = index < bucket.get_count() && bucket[index] == way;
	assert(valid);
	if (!valid)
	{
		dbg->fatal("karte_t::unregister_reserved_way", "Way %p has back-index %u in bucket %u with %u entries", (const void *)way, index, holder_id, bucket.get_count());
	}
	way->reservation_index = UINT32_MAX_VALUE;
	bucket.remove_at(index, false);
	if (index < bucket.get_count())
	{
		bucket[index]->reservation_index = index;
	}
}


const vector_tpl<schiene_t *> &karte_t::get_reserved_ways(uint16 holder_id) const
{
	assert(holder_id < reservation_buckets.get_count());
	return reservation_buckets[holder_id];
}


void karte_t::release_reservation_bucket(uint16 holder_id)
{
	vector_tpl<schiene_t *> &bucket = reservation_buckets[holder_id];
	assert(bucket.empty());
	if (bucket.empty())
	{
		bucket = vector_tpl<schiene_t *>();
	}
}


void karte_t::add_convoi(convoihandle_t const &cnv)
{
	assert(cnv.is_bound());
	convoi_array.append_unique(cnv);
}


void karte_t::rem_convoi(convoihandle_t const &cnv)
{
	convoi_array.remove(cnv);
}


void karte_t::add_city(stadt_t *s)
{
	settings.set_city_count(settings.get_city_count() + 1);
	cities.append(s, s->get_einwohner());
}


bool karte_t::remove_city(stadt_t *s)
{
	if(s == NULL  || cities.empty()) {
		// no town there to delete ...
		return false;
	}

	// reduce number of towns
	if(s->get_name()) {
		DBG_MESSAGE("karte_t::remove_city()", "%s", s->get_name());
	}
	cities.remove(s);
	DBG_DEBUG4("karte_t::remove_city()", "reduce city to %i", settings.get_city_count() - 1);
	settings.set_city_count(settings.get_city_count() - 1);

	// ok, we can delete this
	DBG_MESSAGE("karte_t::remove_city()", "delete" );
	delete s;

	return true;
}


// just allocates space;
void karte_t::init_tiles()
{
	assert(plan==0);

	uint32 const x = get_size().x;
	uint32 const y = get_size().y;
	plan      = new planquadrat_t[x * y];
	grid_hgts = new sint8[(x + 1) * (y + 1)];
	max_height = min_height = 0;
	MEMZERON(grid_hgts, (x + 1) * (y + 1));
	water_hgts = new sint8[x * y];
	MEMZERON(water_hgts, x * y);
	alloc_road_occupancy((sint16)x, (sint16)y);
	road_way_generation.store(1, std::memory_order_relaxed);

	win_set_world( this );
	minimap_t::get_instance()->init();

	for(int i=0; i<MAX_PLAYER_COUNT ; i++) {
		// old default: AI 3 passenger, other goods
		players[i] = (i<2) ? new player_t(i) : NULL;
	}
	active_player = players[HUMAN_PLAYER_NR];
	active_player_nr = HUMAN_PLAYER_NR;

	// make timer loop invalid
	for( int i=0;  i<32;  i++ ) {
		last_frame_ms[i] = 0x7FFFFFFFu;
		last_step_nr[i] = 0xFFFFFFFFu;
	}
	last_frame_idx = 0;
	pending_season_change = 0;
	pending_snowline_change = 0;

	// init global history
	for (int year=0; year<MAX_WORLD_HISTORY_YEARS; year++) {
		for (int cost_type=0; cost_type<MAX_WORLD_COST; cost_type++) {
			finance_history_year[year][cost_type] = 0;
		}
	}
	for (int month=0; month<MAX_WORLD_HISTORY_MONTHS; month++) {
		for (int cost_type=0; cost_type<MAX_WORLD_COST; cost_type++) {
			finance_history_month[month][cost_type] = 0;
		}
	}
	last_month_bev = 0;

	tile_counter = 0;

	convoihandle_t::init( 1024 );
	linehandle_t::init( 1024 );

	halthandle_t::init( 1024 );

	vehicle_base_t::set_overtaking_offsets( get_settings().is_drive_left() );

	scenario = new scenario_t(this);

	nosave_warning = nosave = false;

	if (env_t::server) {
		nwc_auth_player_t::init_player_lock_server(this);
	}
}


void karte_t::set_scenario(scenario_t *s)
{
	if (scenario != s) {
		delete scenario;
	}
	scenario = s;
}


void karte_t::create_rivers( sint16 number )
{
	// First check, whether there is a canal:
	const way_desc_t* river_desc = way_builder_t::get_desc( env_t::river_type[env_t::river_types-1], 0 );
	if(  river_desc == NULL  ) {
		// should never reaching here ...
		dbg->warning("karte_t::create_rivers()","There is no river defined!\n");
		return;
	}

	// create a vector of the highest points
	vector_tpl<koord> water_tiles;
	weighted_vector_tpl<koord> mountain_tiles;

	koord last_koord(0,0);

	// trunk of 16 will ensure that rivers are long enough apart ...
	for(  sint16 y = 8;  y < cached_size.y;  y+=16  ) {
		for(  sint16 x = 8;  x < cached_size.x;  x+=16  ) {
			koord k(x,y);
			grund_t *gr = lookup_kartenboden_nocheck(k);
			const sint8 h = gr->get_hoehe() - get_water_hgt_nocheck(k);
			if(  gr->is_water()  ) {
				// may be good to start a river here
				water_tiles.append(k);
			}
			else {
				mountain_tiles.append( k, h * h );
			}
		}
	}
	if (water_tiles.empty()) {
		dbg->message("karte_t::create_rivers()","There aren't any water tiles!\n");
		return;
	}

	// now make rivers
	int river_count = 0;
	sint16 retrys = number*2;
	while(  number > 0  &&  !mountain_tiles.empty()  &&  retrys>0  ) {

		// start with random coordinates
		koord const start = pick_any_weighted(mountain_tiles);
		mountain_tiles.remove( start );

		// build a list of matching targets
		vector_tpl<koord> valid_water_tiles;

		for(  uint32 i=0;  i<water_tiles.get_count();  i++  ) {
			sint16 dist = koord_distance(start,water_tiles[i]);
			if(  settings.get_min_river_length() < dist  &&  dist < settings.get_max_river_length()  ) {
				valid_water_tiles.append( water_tiles[i] );
			}
		}

		// now try 512 random locations
		for(  sint32 i=0;  i<512  &&  !valid_water_tiles.empty();  i++  ) {
			koord const end = pick_any(valid_water_tiles);
			valid_water_tiles.remove( end );
			way_builder_t riverbuilder(get_public_player());
			riverbuilder.init_builder(way_builder_t::river, river_desc);
			sint16 dist = koord_distance(start,end);
			riverbuilder.set_maximum( dist*50 );
			riverbuilder.calc_route( lookup_kartenboden(end)->get_pos(), lookup_kartenboden(start)->get_pos() );
			if(  riverbuilder.get_count() >= (uint32)settings.get_min_river_length()  ) {
				// do not built too short rivers
				riverbuilder.build();
				river_count++;
				number--;
				retrys++;
				break;
			}
		}

		retrys--;
	}
	// we gave up => tell the user
	if(  number>0  ) {
		dbg->warning( "karte_t::create_rivers()","Too many rivers requested! (only %i rivers placed)", river_count );
	}
}

void karte_t::remove_queued_city(stadt_t* city)
{
	cities_awaiting_private_car_route_check.remove(city);
}

void karte_t::add_queued_city(stadt_t* city)
{
#ifdef MULTI_THREAD
	if (private_car_route_mutex_initialised)
	{
		int error = pthread_mutex_lock(&karte_t::private_car_route_mutex);
		assert(error == 0);
		(void)error;
	}
#endif
	cities_awaiting_private_car_route_check.append_unique(city);
#ifdef MULTI_THREAD
	if (private_car_route_mutex_initialised)
	{
		int error = pthread_mutex_unlock(&karte_t::private_car_route_mutex);
		assert(error == 0);
		(void)error;
	}
#endif
}

void karte_t::distribute_cities(settings_t const * const sets, sint16 old_x, sint16 old_y)
{
	uint32 ms_t = dr_time();
	sint32 new_city_count = abs(sets->get_city_count());

	const uint32 number_of_big_cities = env_t::number_of_big_cities;

	dbg->message("simmain()","Creating cities ...");
	DBG_DEBUG("karte_t::distribute_groundobjs_cities()", "prepare cities sizes");

	const sint32 city_population_target_count = cities.empty() ? new_city_count : new_city_count + cities.get_count() + 1;

	vector_tpl<sint32> city_population(city_population_target_count);
	sint32 median_population = abs(sets->get_mean_citizen_count());

	const uint32 max_city_size = sets->get_max_city_size();
	const uint32 max_small_city_size = max(sets->get_max_small_city_size(), median_population / 2);

	// Generate random sizes to fit a Pareto distribution: P(x) = x_m / x^2 dx.
	// This ensures that Zipf's law is satisfied in a random fashion, and
	// arises from the observation that city distribution is self-similar.
	// The median of a Pareto distribution is twice the lower cut-off, x_m.
	// We can generate a Pareto deviate from a uniform deviate on range [0,1)
	// by taking m_x/u where u is the uniform deviate.

	while (city_population.get_count() < city_population_target_count) {
		uint32 population;
		do {
			uint32 rand;
			do {
				rand = simrand_plain();
			} while (rand == 0);

			population = ((double)median_population / 2) / ((double)rand / 0xffffffff);
		} while ((city_population.get_count() < number_of_big_cities && (population <= max_small_city_size || population > max_city_size)) ||
			(city_population.get_count() >= number_of_big_cities &&  population > max_small_city_size));

		city_population.insert_ordered(population, std::greater<sint32>());
	}


#ifdef DEBUG
	for (sint32 i = 0; i < city_population_target_count; i++)
	{
		DBG_DEBUG("karte_t::distribute_groundobjs_cities()", "City rank %d -- %d", i, city_population[i]);
	}

	DBG_DEBUG("karte_t::distribute_groundobjs_cities()", "prepare cities");
#endif

	vector_tpl<koord> *pos = stadt_t::random_place(this, &city_population, old_x, old_y);
	dbg->message("MAPGEN-T","random_place (city position search): %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	if (pos->empty()) {
		// could not generate any town
		if (pos) {
			delete pos;
		}
		settings.set_city_count(cities.get_count()); // new number of towns (if we did not find enough positions)
		return;
	}
	// Extra indentation here is to allow for better diff files; it used to be in a block

	const sint32 old_city_count = cities.get_count();
	if (pos->get_count() < new_city_count) {
		new_city_count = pos->get_count();
		// Under no circumstances increase the number of new cities!
	}
	DBG_DEBUG("karte_t::distribute_groundobjs_cities()", "Creating cities: %d", new_city_count);

	// if we could not generate enough positions ...
	settings.set_city_count(old_city_count);
	int old_progress = 16;

	// Ansicht auf erste City zentrieren
	if (old_x + old_y == 0) {
		viewport->change_world_position(koord3d((*pos)[0], min_hgt((*pos)[0])));
	}
	uint32 max_progress = 16 + 2 * (old_city_count + new_city_count) + 2 * new_city_count + (old_x == 0 ? settings.get_factory_count() : 0);
	loadingscreen_t ls(translator::translate("distributing cities"), max_progress, true, true);

	{
		// Loop only new cities:
#ifdef DEBUG
		const uint32 tbegin = dr_time();
#endif
		for (unsigned i = 0; i < new_city_count; i++) {
			const uint32 ms_city = dr_time();
			stadt_t* s = new stadt_t(get_public_player(), (*pos)[i], 1);
			DBG_DEBUG("karte_t::distribute_groundobjs_cities()", "Erzeuge stadt %i with %ld inhabitants", i, (s->get_city_history_month())[HIST_CITIZENS]);
			const uint32 ms_city_buildings = s->get_buildings();
			if (s->get_buildings() > 0) {
				add_city(s);
			}
			else {
				delete(s);
			}
			dbg->message("MAPGEN-T","city %u: %u ms (built %u buildings)", i, dr_time()-ms_city, ms_city_buildings);
		}
		dbg->message("MAPGEN-T","all towns total: %u ms", dr_time()-ms_t);
		ms_t = dr_time();

		delete pos;
#ifdef DEBUG
		dbg->message("karte_t::distribute_groundobjs_cities()", "took %lu ms for all towns", dr_time() - tbegin);
#endif

		uint32 game_start = current_month;
		// townhalls available since?
		for(auto const desc : *hausbauer_t::get_list(building_desc_t::townhall))
		{
			uint32 intro_year_month = desc->get_intro_year_month();
			if (intro_year_month < game_start) {
				game_start = intro_year_month;
			}
		}
		// streets since when?
		game_start = max(game_start, way_builder_t::get_earliest_way(road_wt)->get_intro_year_month());

		uint32 original_start_year = current_month;
		uint32 original_industry_growth = settings.get_industry_increase_every();
		settings.set_industry_increase_every(0);

		uint32 ms_g = dr_time();
		for (uint32 i = old_city_count; i < cities.get_count(); i++) {
			const uint32 ms_gi = dr_time();
			// Hajo: do final init after world was loaded/created
			cities[i]->finish_rd();

			const uint32 citizens = city_population.get_count() > i ? city_population[i] : city_population.get_element(simrand(city_population.get_count() - 1, "void karte_t::distribute_groundobjs_cities"));

			sint32 diff = (original_start_year - game_start) / 2;
			sint32 growth = 32;
			sint32 current_bev = cities[i]->get_einwohner();

			/* grow gradually while aging
			 * the difference to the current end year will be halved,
			 * while the growth step is doubled
			 */
			current_month = game_start;
			bool not_updated = false;
			bool new_town = true;
			while (current_bev < citizens) {
				growth = min(citizens - current_bev, growth * 2);
				current_bev = cities[i]->get_einwohner();
				cities[i]->change_size(growth, new_town, true);
				// Only "new" for the first change_size call
				new_town = false;
				if (current_bev > citizens / 2 && not_updated) {
					ls.set_progress(++old_progress);
					not_updated = true;
				}
				current_month += diff;
				diff >>= 1;
			}

			// the growth is slow, so update here the progress bar
			ls.set_progress(++old_progress);
			dbg->message("MAPGEN-T","city growth %u: %u ms (population %i, buildings %u)", i, dr_time()-ms_gi, cities[i]->get_einwohner(), cities[i]->get_buildings());
#if defined DEBUG || defined PROFILE
			{
				// NOTE: koord::get_str() shares one static buffer; never pass several to one message.
				const stadt_t::growth_diag_t& gd = cities[i]->growth_diag;
				const koord th = cities[i]->get_pos();
				const koord clo = cities[i]->get_linksoben();
				const koord cur = cities[i]->get_rechtsunten();
				dbg->message("MAPGEN-D","city %u ctx: townhall %i,%i climate %i region %i hgt %i bounds %i,%i..%i,%i",
					i, th.x, th.y, (int)get_climate(th), (int)get_region(th), (int)max_hgt(th), clo.x, clo.y, cur.x, cur.y);
				dbg->message("MAPGEN-D","city %u steps %u rounds %u/%u builds %u sweeps %u cand %u/%u enlarge %u/%u",
					i, gd.growth_steps, gd.build_attempt_rounds, gd.build_attempt_rounds_fail, gd.build_calls, gd.sweeps,
					gd.candidates_checked, gd.candidates_created, gd.enlarge_ok, gd.enlarge_fail);
				dbg->message("MAPGEN-D","city %u road %u/%u/%u (match/fail/built) house %u gbc %u/%u/%u/%u/%u (natur/obj/slope/nodesc/built) runway %u",
					i, gd.road_rule_match, gd.road_build_fail, gd.road_built, gd.house_rule_match,
					gd.gbc_reject_natur, gd.gbc_reject_object, gd.gbc_reject_slope, gd.gbc_reject_nodesc, gd.gbc_built, gd.runway_skips);
				dbg->message("MAPGEN-D","city %u br %u/%u/%u/%u/%u/%u/%u/%u/%u (noboden/wconf/priv/obj/slope/flat/track/excs/bridge) noconn %u ok %u",
					i, gd.br_noboden, gd.br_wayconflict, gd.br_private, gd.br_objects, gd.br_slope, gd.br_flattens,
					gd.br_track, gd.br_excessive, gd.br_bridge, gd.br_noconn, gd.br_ok);
				dbg->message("MAPGEN-D","city %u ms %u/%u/%u/%u (build/spez/town/fact) fp attr %u mon %u empty streak %u/%u (cur/max)",
					i, (unsigned)gd.ms_build_attempts, (unsigned)gd.ms_spezial, (unsigned)gd.ms_townhall, (unsigned)gd.ms_factory,
					gd.spez_attraction_place, gd.spez_monument_place, gd.empty_build_streak, gd.max_empty_build_streak);
			}
#endif
		}
		dbg->message("MAPGEN-T","city growth TOTAL: %u ms", dr_time()-ms_g);

		current_month = original_start_year;
		settings.set_industry_increase_every(original_industry_growth);
		msg->clear();
	}

	finance_history_year[0][WORLD_TOWNS] = finance_history_month[0][WORLD_TOWNS] = cities.get_count();
	finance_history_year[0][WORLD_CITIZENS] = finance_history_month[0][WORLD_CITIZENS] = 0;
	finance_history_year[0][WORLD_JOBS] = finance_history_month[0][WORLD_JOBS] = 0;
	finance_history_year[0][WORLD_VISITOR_DEMAND] = finance_history_month[0][WORLD_VISITOR_DEMAND] = 0;

	for(auto const city : cities)
	{
		finance_history_year[0][WORLD_CITIZENS] += city->get_finance_history_month(0, HIST_CITIZENS);
		finance_history_month[0][WORLD_CITIZENS] += city->get_finance_history_year(0, HIST_CITIZENS);

		finance_history_month[0][WORLD_JOBS] += city->get_finance_history_month(0, HIST_JOBS);
		finance_history_year[0][WORLD_JOBS] += city->get_finance_history_year(0, HIST_JOBS);

		finance_history_month[0][WORLD_VISITOR_DEMAND] += city->get_finance_history_month(0, HIST_VISITOR_DEMAND);
		finance_history_year[0][WORLD_VISITOR_DEMAND] += city->get_finance_history_year(0, HIST_VISITOR_DEMAND);
	}



	// Hajo: connect some cities with roads
	uint32 ms_ic = dr_time();
	ls.set_what(translator::translate("Connecting cities ..."));
	way_desc_t const* desc = settings.get_intercity_road_type(get_timeline_year_month());
	if (desc == NULL || !settings.get_use_timeline()) {
		// Hajo: try some default (might happen with timeline ... )
		desc = way_builder_t::weg_search(road_wt, 80, get_timeline_year_month(), type_flat);
	}

	way_builder_t bauigel(NULL);
	bauigel.init_builder(way_builder_t::strasse | way_builder_t::terraform_flag, desc, tunnel_builder_t::get_tunnel_desc(road_wt, desc->get_topspeed(), get_timeline_year_month()), bridge_builder_t::find_bridge(road_wt, desc->get_topspeed(), get_timeline_year_month(), desc->get_max_axle_load() * 2));
	bauigel.set_keep_existing_ways(true);
	bauigel.set_maximum(env_t::intercity_road_length);

	// **** intercity road construction
	int count = 0;
	sint32 const n_cities = settings.get_city_count();
	int    const max_count = n_cities * (n_cities - 1) / 2 - old_city_count * (old_city_count - 1) / 2;
	// something to do??
	if (max_count > 0) {
		// print("Building intercity roads ...\n");
		ls.set_max(16 + 2 * (old_city_count + new_city_count) + 2 * new_city_count + (old_x == 0 ? settings.get_factory_count() : 0));
		// find townhall of city i and road in front of it
		vector_tpl<koord3d> k;
		for (int i = 0; i < settings.get_city_count(); ++i) {
			koord k1(cities[i]->get_townhall_road());
			if (lookup_kartenboden(k1) && lookup_kartenboden(k1)->hat_weg(road_wt)) {
				k.append(lookup_kartenboden(k1)->get_pos());
			}
			else {
				// look for a road near the townhall
				gebaeude_t const* const gb = obj_cast<gebaeude_t>(lookup_kartenboden(cities[i]->get_pos())->first_obj());
				bool ok = false;
				if (gb  &&  gb->is_townhall()) {
					koord k_check = cities[i]->get_pos() + koord(-1, -1);
					const koord size = gb->get_tile()->get_desc()->get_size(gb->get_tile()->get_layout());
					koord inc(1, 0);
					// scan all adjacent tiles, take the first that has a road
					for (sint32 i = 0; i < 2 * size.x + 2 * size.y + 4 && !ok; i++) {
						grund_t *gr = lookup_kartenboden(k_check);
						if (gr  &&  gr->hat_weg(road_wt)) {
							k.append(gr->get_pos());
							ok = true;
						}
						k_check = k_check + inc;
						if (i == size.x + 1) {
							inc = koord(0, 1);
						}
						else if (i == size.x + size.y + 2) {
							inc = koord(-1, 0);
						}
						else if (i == 2 * size.x + size.y + 3) {
							inc = koord(0, -1);
						}
					}
				}
				if (!ok) {
					k.append(koord3d::invalid);
				}
			}
		}
		// compute all distances
		uint8 conn_comp = 1; // current connection component for phase 0
		vector_tpl<uint8> city_flag; // city already connected to the graph? >0 nr of connection component
		array2d_tpl<sint32> city_dist(settings.get_city_count(), settings.get_city_count());
		for (sint32 i = 0; i < settings.get_city_count(); ++i) {
			city_dist.at(i, i) = 0;
			for (sint32 j = i + 1; j < settings.get_city_count(); ++j) {
				city_dist.at(i, j) = koord_distance(k[i], k[j]);
				city_dist.at(j, i) = city_dist.at(i, j);
				// count unbuildable connections to new cities
				if (j >= old_city_count && city_dist.at(i, j) >= env_t::intercity_road_length) {
					count++;
				}
			}
			city_flag.append(i < old_city_count ? conn_comp : 0);

			// progress bar stuff
			ls.set_progress(16 + 2 * new_city_count + count * settings.get_city_count() * 2 / max_count);
		}
		// mark first town as connected
		if (old_city_count == 0) {
			city_flag[0] = conn_comp;
		}

		// get a default vehicle
		route_t verbindung;
		vehicle_t* test_driver;
		vehicle_desc_t test_drive_desc(road_wt, 500, vehicle_desc_t::diesel);
		test_driver = vehicle_builder_t::build(koord3d(), get_public_player(), NULL, &test_drive_desc);
		test_driver->set_flag(obj_t::not_on_map);

		bool ready = false;
		uint8 phase = 0;
		// 0 - first phase: built minimum spanning tree (edge weights: city distance)
		// 1 - second phase: try to complete the graph, avoid edges that
		// == have similar length then already existing connection
		// == lead to triangles with an angle >90 deg

		while (phase < 2) {
			ready = true;
			koord conn = koord::invalid;
			sint32 best = env_t::intercity_road_length;

			if (phase == 0) {
				// loop over all unconnected cities
				for (int i = 0; i < settings.get_city_count(); ++i) {
					if (city_flag[i] == conn_comp) {
						// loop over all connections to connected cities
						for (int j = old_city_count; j < settings.get_city_count(); ++j) {
							if (city_flag[j] == 0) {
								ready = false;
								if (city_dist.at(i, j) < best) {
									best = city_dist.at(i, j);
									conn = koord(i, j);
								}
							}
						}
					}
				}
				// did we completed a connection component?
				if (!ready  &&  best == env_t::intercity_road_length) {
					// next component
					conn_comp++;
					// try the first not connected city
					ready = true;
					for (int i = old_city_count; i < settings.get_city_count(); ++i) {
						if (city_flag[i] == 0) {
							city_flag[i] = conn_comp;
							ready = false;
							break;
						}
					}
				}
			}
			else {
				// loop over all unconnected cities
				for (int i = 0; i < settings.get_city_count(); ++i) {
					for (int j = max(old_city_count, i + 1); j < settings.get_city_count(); ++j) {
						if (city_dist.at(i, j) < best  &&  city_flag[i] == city_flag[j]) {
							bool ok = true;
							// is there a connection i..l..j ? forbid stumpfe winkel
							for (int l = 0; l < settings.get_city_count(); ++l) {
								if (city_flag[i] == city_flag[l] && city_dist.at(i, l) == env_t::intercity_road_length  &&  city_dist.at(j, l) == env_t::intercity_road_length) {
									// cosine < 0 ?
									koord3d d1 = k[i] - k[l];
									koord3d d2 = k[j] - k[l];
									if (d1.x*d2.x + d1.y*d2.y < 0) {
										city_dist.at(i, j) = env_t::intercity_road_length + 1;
										city_dist.at(j, i) = env_t::intercity_road_length + 1;
										ok = false;
										count++;
										break;
									}
								}
							}
							if (ok) {
								ready = false;
								best = city_dist.at(i, j);
								conn = koord(i, j);
							}
						}
					}
				}
			}
			// valid connection?
			if (conn.x >= 0) {
				// is there a connection already
				const bool connected = (phase == 1 && verbindung.calc_route(this, k[conn.x], k[conn.y], test_driver, 0, 0, false, 0)) == route_t::valid_route;
				// build this connection?
				bool build = false;
				// set appropriate max length for way builder
				if (connected) {
					if (2 * verbindung.get_count() > (uint32)city_dist.at(conn)) {
						bauigel.set_maximum(verbindung.get_count() / 2);
						build = true;
					}
				}
				else {
					bauigel.set_maximum(env_t::intercity_road_length);
					build = true;
				}

				if (build) {
					bauigel.calc_route(k[conn.x], k[conn.y]);
				}

				if (build  &&  bauigel.get_count() >= 2) {
					bauigel.build();
					if (phase == 0) {
						city_flag[conn.y] = conn_comp;
					}
					// mark as built
					city_dist.at(conn) = env_t::intercity_road_length;
					city_dist.at(conn.y, conn.x) = env_t::intercity_road_length;
					count++;
				}
				else {
					// do not try again
					city_dist.at(conn) = env_t::intercity_road_length + 1;
					city_dist.at(conn.y, conn.x) = env_t::intercity_road_length + 1;
					count++;

					if (phase == 0) {
						// do not try to connect to this connected component again
						for (int i = 0; i < settings.get_city_count(); ++i) {
							if (city_flag[i] == conn_comp  && city_dist.at(i, conn.y) < env_t::intercity_road_length) {
								city_dist.at(i, conn.y) = env_t::intercity_road_length + 1;
								city_dist.at(conn.y, i) = env_t::intercity_road_length + 1;
								count++;
							}
						}
					}
				}
			}

			// progress bar stuff
			ls.set_progress(16 + 2 * new_city_count + count * settings.get_city_count() * 2 / max_count);

			// next phase?
			if (ready) {
				phase++;
				ready = false;
			}
		}
		delete test_driver;
	}
	dbg->message("MAPGEN-T","intercity roads (spanning tree + completion): %u ms (connections attempted: %i)", dr_time()-ms_ic, count);
}

void karte_t::distribute_groundobjs_cities( settings_t const * const sets, sint16 old_x, sint16 old_y)
{
	uint32 ms_t = dr_time();
	DBG_DEBUG("karte_t::distribute_groundobjs_cities()","distributing groundobjs");

	if (env_t::river_types > 0 && settings.get_river_number() > 0) {
		create_rivers(settings.get_river_number());
	}
	dbg->message("MAPGEN-T","create_rivers: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	sint32 new_city_count = abs(sets->get_city_count());
	// Do city and road creation if (and only if) cities were requested.
	if (new_city_count > 0) {
		this->distribute_cities(sets, old_x, old_y);
	}
	dbg->message("MAPGEN-T","distribute_cities TOTAL: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	DBG_DEBUG("karte_t::distribute_groundobjs_cities()","distributing groundobjs");
	if(  env_t::ground_object_probability > 0  ) {
		// add eyecandy like rocky, moles, flowers, ...
		koord k;
		sint32 queried = simrand(env_t::ground_object_probability*2-1, "karte_t::distribute_groundobjs_cities(), distributing groundobjs - 1st instance");
		for(  k.y=0;  k.y<get_size().y;  k.y++  ) {
			for(  k.x=(k.y<old_y)?old_x:0;  k.x<get_size().x;  k.x++  ) {
				grund_t *gr = lookup_kartenboden_nocheck(k);
				if(  gr->get_typ()==grund_t::boden  &&  !gr->hat_wege()  ) {
					queried --;
					if(  queried<0  ) {
						// test for beach
						bool neighbour_water = false;
						for(int i=0; i<8; i++) {
							if(  is_within_limits(k + koord::neighbours[i])  &&  get_climate( k + koord::neighbours[i] ) == water_climate  ) {
								neighbour_water = true;
								break;
							}
						}
						const climate_bits cl = neighbour_water ? water_climate_bit : (climate_bits)(1<<get_climate(k));
						const groundobj_desc_t *desc = groundobj_t::random_groundobj_for_climate( cl, gr->get_grund_hang() );
						if(desc) {
							queried = simrand(env_t::ground_object_probability*2-1, "karte_t::distribute_groundobjs_cities(), distributing groundobjs - 2nd instance");
							gr->obj_add( new groundobj_t( gr->get_pos(), desc ) );
						}
					}
				}
			}
		}
	}
	dbg->message("MAPGEN-T","groundobjs scatter: %u ms", dr_time()-ms_t);
	ms_t = dr_time();


DBG_DEBUG("karte_t::distribute_groundobjs_cities()","distributing movingobjs");
	if(  env_t::moving_object_probability > 0  ) {
		// add animals and so on (must be done after growing and all other objects, that could change ground coordinates)
		koord k;

		bool has_water = movingobj_t::random_movingobj_for_climate( water_climate )!=NULL;
		const uint32 max_queried = env_t::moving_object_probability*2-1;
		sint32 queried = simrand(max_queried, "karte_t::distribute_groundobjs_cities()");
		// no need to test the borders, since they are mostly slopes anyway
		for(k.y=1; k.y<get_size().y-1; k.y++) {
			for(k.x=(k.y<old_y)?old_x:1; k.x<get_size().x-1; k.x++) {
				grund_t *gr = lookup_kartenboden_nocheck(k);
				// flat ground or open water
				if (gr->get_top() == 0 && ((gr->get_typ() == grund_t::boden  &&  gr->get_grund_hang() == slope_t::flat) || (has_water  &&  gr->is_water()))) {
					queried --;
					if(  queried<0  ) {
						const groundobj_desc_t *desc = movingobj_t::random_movingobj_for_climate( get_climate(k) );
						if(  desc  &&  ( desc->get_waytype() != water_wt  ||  gr->get_hoehe() <= get_water_hgt_nocheck(k) )  ) {
							if(desc->get_speed()!=0) {
								queried = simrand(max_queried, "karte_t::distribute_groundobjs_cities()");
								gr->obj_add( new movingobj_t( gr->get_pos(), desc ) );
							}
						}
					}
				}
			}
		}
	}
	dbg->message("MAPGEN-T","movingobjs scatter: %u ms", dr_time()-ms_t);
}


// Seed for town/street name list generation (translator::init_custom_names).
// Derived only from settings values that are part of the saved game state and
// are not overridden from local simuconf.tab files after load (the post-load
// override in karte_t::rdwr_gamestate touches none of these), so every network
// peer computes the same seed and therefore holds identical name lists.
// Combining several values means that re-using a map number with different map
// settings still produces a different set of generated town names.
static uint32 calc_name_list_seed(const settings_t &sets)
{
	uint32 h = (uint32)sets.get_map_number();
	h = (h ^ (uint32)sets.get_size_x()) * 2654435761u;
	h = (h ^ (uint32)sets.get_size_y()) * 2246822519u;
	h = (h ^ (uint32)sets.get_city_count()) * 3266489917u;
	h ^= h >> 15;
	h *= 2246822519u;
	h ^= h >> 13;
	return h;
}


void karte_t::init(settings_t* const sets, sint8 const* const h_field)
{
	begin_world_change();
	uint32 ms_init = dr_time();
	uint32 ms_t = ms_init;
	clear_random_mode( 7 );
	mute_sound(true);
	if (env_t::networkmode) {
		if (env_t::server) {
			network_reset_server();
		}
		else {
			network_core_shutdown();
		}
	}
	step_mode  = PAUSE_FLAG;
	intr_disable();

	if(plan) {
		destroy();

		// Added by : Knightly
		path_explorer_t::initialise(this);
	}

	for(  uint i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		selected_tool[i] = tool_t::general_tool[TOOL_QUERY];
	}
	if(is_display_init()) {
		display_show_pointer(false);
	}
	viewport->change_world_position( koord(0,0), 0, 0 );

	settings = *sets;
	// names during creation time
	settings.set_name_language_iso(env_t::language_iso);
	settings.set_use_timeline(settings.get_use_timeline() & 1);

	// The descriptors are shared by every world in this process and are scaled
	// in place, so they must be re-derived from the new world's settings here.
	// Without this, a new world inherits the scale of the previously loaded one.
	set_scale();

	// Rebuild the town/street name lists for this world before any towns are
	// founded (distribute_cities, below). Generation is deterministic and
	// seeded from the saved map settings, so all peers produce identical lists.
	translator::init_custom_names(settings.get_name_language_id(), calc_name_list_seed(settings));
	dbg->message("MAPGEN-T","name lists (init_custom_names): %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	ticks = 0;
	last_step_ticks = ticks;
	// ticks = 0x7FFFF800;  // Testing the 31->32 bit step

	last_month = 0;
	last_year = settings.get_starting_year();
	current_month = last_month + (last_year*12);
	set_ticks_per_world_month_shift(settings.get_bits_per_month());
	next_month_ticks =  karte_t::ticks_per_world_month;
	season=(2+last_month/3)&3; // summer always zero
	steps = 0;
	network_frame_count = 0;
	sync_steps = 0;
	sync_steps_barrier = sync_steps;
	map_counter = 0;
#ifdef MULTI_THREAD
	private_car_route_mutex_initialised = false;
#endif
	recalc_average_speed(true);	// resets timeline - but passing "true" prevents it from generating message spam on reloading or starting a new game

	world_maximum_height = sets->get_maximumheight();
	world_minimum_height = sets->get_minimumheight();
	groundwater = (sint8)sets->get_groundwater();

	init_height_to_climate();
	snowline = sets->get_winter_snowline() + groundwater;

	if(sets->get_beginner_mode()) {
		goods_manager_t::set_multiplier(settings.get_beginner_price_factor(), settings.get_meters_per_tile());
		settings.set_just_in_time( 0 );
		settings.set_simplified_maintenance( true );
	}
	else {
		goods_manager_t::set_multiplier(1000, settings.get_meters_per_tile());
	}

	recalc_season_snowline(false);

	cities.clear();

DBG_DEBUG("karte_t::init()","hausbauer_t::new_world()");
	// Call this before building cities
	hausbauer_t::new_world();

	cached_grid_size.x = 0;
	cached_grid_size.y = 0;

DBG_DEBUG("karte_t::init()","init_tiles");
	init_tiles();
	dbg->message("MAPGEN-T","init_tiles: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	enlarge_map(&settings, h_field);
	dbg->message("MAPGEN-T","enlarge_map total: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

DBG_DEBUG("karte_t::init()","distributing trees");
	if (!settings.get_no_trees()) {
		tree_builder_t::distribute_trees(3, 0, 0, get_size().x, get_size().x);
	}
	dbg->message("MAPGEN-T","distribute_trees: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

DBG_DEBUG("karte_t::init()","built timeline");
	private_car_t::build_timeline_list(this);
	dbg->message("MAPGEN-T","build_timeline_list: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	nosave_warning = nosave = false;

	dbg->message("karte_t::init()", "Creating factories ...");
	factory_builder_t::new_world();

	int consecutive_build_failures = 0;
	int consecutive_consumer_failures = 0;

	loadingscreen_t ls( translator::translate("distributing factories"), 16 + settings.get_city_count() * 4 + settings.get_factory_count(), true, true );

	while (count_consumers() < (uint32)settings.get_factory_count()) {
		if(  !factory_builder_t::increase_industry_density( false, false, false, NO_FORCE)  ) {
			if(  ++consecutive_build_failures > 3  ) {
				// Industry chain building starts failing consecutively as map approaches full.
				break;
			}
		}
		else { //if we have successfully added some industry, fill in missing consumers
			while (consecutive_consumer_failures < 3) {
				if (!factory_builder_t::increase_industry_density(false, false, false, FILL_MISSING_ONLY)) {
					consecutive_consumer_failures++;
				}
				else {
					consecutive_consumer_failures = 0;
				}
			}
			consecutive_consumer_failures = 0;
			consecutive_build_failures = 0;
		}
		//since we may now have new supply chains, attempt to add consumption to those
		consecutive_consumer_failures = 0;
		while (consecutive_consumer_failures < 3 && count_consumers() < (uint32)settings.get_factory_count()) {
			if (!factory_builder_t::increase_industry_density(false, false, false, CONSUMER_ONLY)) {
				++consecutive_consumer_failures;
			}
			else {
				consecutive_consumer_failures = 0;
			}
		}
		ls.set_progress( 16 + settings.get_city_count() * 4 + min(fab_list.get_count(),settings.get_factory_count()) );
	}
	dbg->message("karte_t::init()", "Filling in missing production ...");
	consecutive_build_failures = 0;
	while (consecutive_build_failures < 3) {
		if (!factory_builder_t::increase_industry_density(false, false, false, FILL_UNDERSUPPLIED)) {
			consecutive_build_failures++;
		}
		else {
			consecutive_build_failures = 0;
		}
	}
	settings.set_factory_count( fab_list.get_count() );
	dbg->message("MAPGEN-T","factories (industry density loop): %u ms", dr_time()-ms_t);
	ms_t = dr_time();
	finance_history_year[0][WORLD_FACTORIES] = finance_history_month[0][WORLD_FACTORIES] = fab_list.get_count();

	// tourist attractions
	ls.set_what(translator::translate("Placing attractions ..."));
	// Not worth actually constructing a progress bar, very fast
	factory_builder_t::distribute_attractions(settings.get_tourist_attractions());
	dbg->message("MAPGEN-T","attractions: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	ls.set_what(translator::translate("Finalising ..."));
	// Not worth actually constructing a progress bar, very fast
	dbg->message("karte_t::init()", "Preparing startup ...");
	if(zeiger == 0) {
		zeiger = new zeiger_t(koord3d::invalid, NULL );
	}

	// finishes the line preparation and sets id 0 to invalid ...
	players[HUMAN_PLAYER_NR]->simlinemgmt.finish_rd();

	set_tool( tool_t::general_tool[TOOL_QUERY], get_active_player() );

	recalc_average_speed(true);

	// @author: jamespetts
	set_citycar_speed_average();
	calc_generic_road_time_per_tile_city();
	calc_generic_road_time_per_tile_intercity();
	calc_max_road_check_depth();

	for (int i = 0; i < MAX_PLAYER_COUNT; i++) {
		if(  players[i]  ) {
			players[i]->set_active(settings.player_active[i]);
		}
	}

	active_player_nr = HUMAN_PLAYER_NR;
	active_player = players[HUMAN_PLAYER_NR];
	tool_t::update_toolbars();

	set_dirty();
	step_mode = PAUSE_FLAG;
	simloops = 60;
	reset_timer();

	if(is_display_init()) {
		display_show_pointer(true);
	}
	mute_sound(false);

	// Added by : Knightly
	path_explorer_t::full_instant_refresh();

	// Set the actual industry density and industry density proportion
	actual_industry_density = 0;
	for(auto factory : fab_list)
	{
		actual_industry_density += industry_density_contribution(factory->get_desc());
	}
	dbg->message("karte_t::init()", "Total industry density: %ld ", actual_industry_density);
	// The population is not counted at this point, so cannot set this here.
	industry_density_proportion = 0;

	recalc_passenger_destination_weights();

	pedestrian_t::check_timeline_pedestrians();

#ifdef MULTI_THREAD
	init_threads();
#else
	transferring_cargoes = new vector_tpl<transferring_cargo_t>[1];
#endif
	dbg->message("MAPGEN-T","init TOTAL: %u ms", dr_time()-ms_init);
}

uint32 karte_t::count_consumers() {
	uint32 count = 0;
	for (fabrik_t* fab : fab_list) {
		if (fab->get_desc()->is_consumer_only())
			count++;
	}
	return count;
}

void karte_t::recalc_passenger_destination_weights()
{
	// This averages the weight over all classes.
	// TODO: Consider whether to have separate numbers of alternative destinations
	// for each different class.
	uint64 total_sum_weight_commuter_targets = 0;
	uint64 total_sum_weight_visitor_targets = 0;

	for (uint8 i = 0; i < goods_manager_t::passengers->get_number_of_classes(); i++)
	{
		total_sum_weight_commuter_targets += commuter_targets[i].get_sum_weight();
		total_sum_weight_visitor_targets += visitor_targets[i].get_sum_weight();
	}

	total_sum_weight_commuter_targets /= goods_manager_t::passengers->get_number_of_classes();
	total_sum_weight_visitor_targets /= goods_manager_t::passengers->get_number_of_classes();

	settings.update_min_alternative_destinations_commuting(total_sum_weight_commuter_targets);
	settings.update_min_alternative_destinations_visiting(total_sum_weight_visitor_targets);

	settings.update_max_alternative_destinations_commuting(total_sum_weight_commuter_targets);
	settings.update_max_alternative_destinations_visiting(total_sum_weight_visitor_targets);
}

#ifdef MULTI_THREAD
void *check_road_connexions_threaded(void *args)
{
	const uint32* thread_number_ptr = (const uint32*)args;
	const uint32 thread_number = *thread_number_ptr;
	delete thread_number_ptr;

	karte_t::marker_index = thread_number + world()->get_parallel_operations();

	// Explicit completion-rendezvous protocol (all shared state under
	// private_car_route_mutex): the main thread publishes a batch of cities per
	// step (cities_to_process and private_car_cycle_claims_remaining) and signals
	// private_car_start_cond; workers claim cities one at a time until the batch
	// is exhausted and signal private_car_done_cond on every completion, so that
	// await_private_car_threads() returns only once every published city has been
	// fully processed or parked mid-search. A long search parks mid-step via
	// karte_t::private_car_suspend_point() (see route.cc) so that it does not
	// block the frame; it resumes at the next step's start_private_car_threads().
	int error = pthread_mutex_lock(&karte_t::private_car_route_mutex);
	assert(error == 0);
	(void)error;
	while (true)
	{
		while (!world()->is_terminating_threads()
			&& (route_t::suspend_private_car_routing
				|| karte_t::private_car_cycle_claims_remaining <= 0
				|| world()->cities_awaiting_private_car_route_check.empty()))
		{
			pthread_cond_wait(&karte_t::private_car_start_cond, &karte_t::private_car_route_mutex);
		}
		if (world()->is_terminating_threads())
		{
			break;
		}

		stadt_t* city = world()->cities_awaiting_private_car_route_check.remove_first();
		karte_t::private_car_cycle_claims_remaining--;
		karte_t::private_car_cities_running++;
		error = pthread_mutex_unlock(&karte_t::private_car_route_mutex);
		assert(error == 0);
		(void)error;

		if (!world()->get_settings().get_assume_everywhere_connected_by_road())
		{
			city->check_all_private_car_routes();
		}

		error = pthread_mutex_lock(&karte_t::private_car_route_mutex);
		assert(error == 0);
		(void)error;
		karte_t::cities_to_process--;
		karte_t::private_car_cities_running--;
		karte_t::private_car_step_outstanding--;
		// Broadcast on every completion: the main thread's await condition
		// (every published city completed or parked mid-search) and the suspend
		// condition (no city unfinished) can become true on any completion.
		pthread_cond_broadcast(&karte_t::private_car_done_cond);
	}
	error = pthread_mutex_unlock(&karte_t::private_car_route_mutex);
	assert(error == 0);
	(void)error;

	// New thread local nodes are created on the heap automatically when this is used,
	// so this must be released explicitly when this thread is terminated.
	route_t::TERM_NODES();

	pthread_exit(NULL);
	return args;
}

#ifdef DEBUG_MARCHETTI_CONSTANT
uint32 passengers_generated_this_month = 0;
uint32 total_journey_time_tolerance_this_month = 0;
uint32 passengers_this_month_with_tolerance_of_over_10_hours = 0;
uint32 passengers_this_month_with_tolerance_of_under_10_minutes = 0;
uint32 passengers_this_month_with_tolerance_of_under_30_minutes = 0;
uint32 passengers_this_month_with_tolerance_of_under_1_hour = 0;
uint32 passengers_this_month_with_tolerance_of_under_3_hours = 0;

uint32 passengers_travelled_this_month = 0;
uint32 passengers_travelled_this_month_with_tolerance_of_under_10_minutes = 0;
uint32 total_journey_times_this_month = 0;
#endif

void *step_passengers_and_mail_threaded(void* args)
{
	const uint32* thread_number_ptr = (const uint32*)args;
	karte_t::passenger_generation_thread_number = *thread_number_ptr;
	const uint32 seed_base = max(karte_t::world->get_settings().get_random_counter(), 1);

	// This may easily overflow, but this is irrelevant for the purposes of a random seed
	// (so long as both server and client are using the same size of integer)

	const uint32 seed = 325651 + seed_base * karte_t::passenger_generation_thread_number;

	delete thread_number_ptr;

	// The random seed is now thread local, so this must be initialised here
	// with values that will be deterministic between different clients in
	// a networked multi-player setup.
	setsimrand(seed, 0xFFFFFFFFu);
	set_random_mode(STEP_RANDOM);

	sint32 next_step_passenger_this_thread;
	sint32 next_step_mail_this_thread;

	sint32 total_units_passenger;
	sint32 total_units_mail;

	while (true)
	{
	top:
		simthread_barrier_wait(&step_passengers_and_mail_barrier);
		if (karte_t::world->is_terminating_threads())
		{
			break;
		}

		// The generate passengers function is called many times (often well > 100) each step; the mail version is called only once or twice each step, sometimes not at all.
		sint32 units_this_step = 0;
		total_units_passenger = 0;
		total_units_mail = 0;

		next_step_passenger_this_thread = karte_t::world->next_step_passenger / (karte_t::world->get_parallel_operations());

		next_step_mail_this_thread = karte_t::world->next_step_mail / (karte_t::world->get_parallel_operations());

#ifdef FORBID_PARALLELL_PASSENGER_GENERATION_IN_NETWORK_MODE
		if (env_t::networkmode)
		{
			if (karte_t::passenger_generation_thread_number == 0)
			{
				next_step_passenger_this_thread = karte_t::world->next_step_passenger;
			}
			else
			{
				next_step_passenger_this_thread = 0;
			}
		}
		else
		{
#else

			if (next_step_passenger_this_thread < karte_t::world->passenger_step_interval && karte_t::world->next_step_passenger > karte_t::world->passenger_step_interval)
			{
				if (karte_t::passenger_generation_thread_number == 0)
				{
					// In case of very small numbers, make this effectively single threaded, or else rounding errors will prevent any passenger generation.
					next_step_passenger_this_thread = karte_t::world->next_step_passenger;
				}
				else
				{
					next_step_passenger_this_thread = 0;
				}
			}
			else if (karte_t::passenger_generation_thread_number == 0)
			{
				next_step_passenger_this_thread += karte_t::world->next_step_passenger % (karte_t::world->get_parallel_operations());
			}

			if (next_step_mail_this_thread < karte_t::world->mail_step_interval && karte_t::world->next_step_mail > karte_t::world->mail_step_interval)
			{
				if (karte_t::passenger_generation_thread_number == 0)
				{
					// In case of very small numbers, make this effectively single threaded, or else rounding errors will prevent any mail generation.
					next_step_mail_this_thread = karte_t::world->next_step_mail;
				}
				else
				{
					next_step_mail_this_thread = 0;
				}
			}
			else if (karte_t::passenger_generation_thread_number == 0)
			{
				next_step_mail_this_thread += karte_t::world->next_step_mail % (karte_t::world->get_parallel_operations());
			}
#endif

#ifdef FORBID_PARALLELL_PASSENGER_GENERATION_IN_NETWORK_MODE
		}
#endif

		if (karte_t::world->passenger_step_interval <= next_step_passenger_this_thread)
		{
			do
			{
				if (karte_t::world->passenger_origins.get_count() == 0)
				{
					goto top;
				}
				units_this_step = karte_t::world->generate_passengers_or_mail(goods_manager_t::passengers);
				total_units_passenger += units_this_step;
				next_step_passenger_this_thread -= (karte_t::world->passenger_step_interval * units_this_step);

			} while (karte_t::world->passenger_step_interval <= next_step_passenger_this_thread);
		}

		if (karte_t::world->mail_step_interval <= next_step_mail_this_thread)
		{
			do
			{
				if (karte_t::world->mail_origins_and_targets.get_count() == 0)
				{
					goto top;
				}
				units_this_step = karte_t::world->generate_passengers_or_mail(goods_manager_t::mail);
				total_units_mail += units_this_step;
				next_step_mail_this_thread -= (karte_t::world->mail_step_interval * units_this_step);

			} while (karte_t::world->mail_step_interval <= next_step_mail_this_thread);
		}

		simthread_barrier_wait(&step_passengers_and_mail_barrier); // Having three of these is intentional.
		int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;

		karte_t::world->next_step_passenger -= (total_units_passenger * karte_t::world->passenger_step_interval);
		karte_t::world->next_step_mail -= (total_units_mail * karte_t::world->mail_step_interval);

		mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
		simthread_barrier_wait(&step_passengers_and_mail_barrier);
		assert(mutex_error == 0);
		(void)mutex_error;
	}

	return args;
}

void karte_t::start_passengers_and_mail_threads()
{
	simthread_barrier_wait(&step_passengers_and_mail_barrier);
	passengers_and_mail_threads_working = true;
}
#endif //MULTI_THREAD

void karte_t::await_passengers_and_mail_threads()
{
#ifdef MULTI_THREAD_PASSENGER_GENERATION
#ifdef FORBID_MULTI_THREAD_PASSENGER_GENERATION_IN_NETWORK_MODE
	if (!env_t::networkmode)
	{
#endif
		if (passengers_and_mail_threads_working)
		{
			// Two barriers, to allow synchronised update of generation figures
			simthread_barrier_wait(&step_passengers_and_mail_barrier);
			simthread_barrier_wait(&step_passengers_and_mail_barrier);
			passengers_and_mail_threads_working = false;
		}
#ifdef FORBID_MULTI_THREAD_PASSENGER_GENERATION_IN_NETWORK_MODE
	}
#endif
#endif
}

#ifdef MULTI_THREAD
void *step_convoys_threaded(void* args)
{
	karte_t* world = (karte_t*)args;

	while (true)
	{
		simthread_barrier_wait(&karte_t::step_convoys_barrier_external);
		if (world->is_terminating_threads())
		{
			return NULL;
		}

		// since convois will be deleted during stepping, we need to step backwards
		for (uint32 i = world->convoi_array.get_count(); i-- != 0;)
		{
			convoihandle_t cnv = world->convoi_array[i];
			convoys_next_step.append(cnv);
		}

		simthread_barrier_wait(&step_convoys_barrier_internal);
		simthread_barrier_wait(&step_convoys_barrier_internal); // The multiples of these is intentional: we must wait for the individual threads to finish before the clear() command is executed.
		convoys_next_step.clear();

		simthread_barrier_wait(&karte_t::step_convoys_barrier_external);
	}

	return args;
}

void* step_individual_convoy_threaded(void* args)
{
	const uint32* thread_number_ptr = (const uint32*)args;
	const uint32 thread_number = *thread_number_ptr;
	karte_t::marker_index = thread_number;
	delete thread_number_ptr;

	while (true)
	{
		simthread_barrier_wait(&step_convoys_barrier_internal);
		if (karte_t::world->is_terminating_threads())
		{
			route_t::TERM_NODES();
			return NULL;
		}

		const uint32 convoys_next_step_count = convoys_next_step.get_count();
		for (uint32 i = thread_number; i < convoys_next_step_count; i += karte_t::world->get_parallel_operations())
		{
			convoihandle_t cnv = convoys_next_step[i];
			if (cnv.is_bound())
			{
				cnv->threaded_step();
			}
		}

		simthread_barrier_wait(&step_convoys_barrier_internal);
	}

	return args;
}

void karte_t::start_convoy_threads()
{
	// Open a map-reader window before releasing the workers: from here until
	// the matching await, freed map memory is quarantined (freelist_t) so that
	// workers can never observe recycled memory while reading tile object lists.
	freelist_t::begin_map_reader_window();
	simthread_barrier_wait(&step_convoys_barrier_external);
	convoy_threads_working = true;
}
#endif

void karte_t::await_convoy_threads()
{
#ifdef MULTI_THREAD_CONVOYS
	if (convoy_threads_working)
	{
		simthread_barrier_wait(&step_convoys_barrier_external);
		convoy_threads_working = false;
		// Workers are parked now; if this was the last open map-reader window,
		// the memory quarantine is flushed here (quiescent point).
		freelist_t::end_map_reader_window();
	}
#endif
}

#ifdef MULTI_THREAD

void karte_t::start_private_car_threads()
{
	if (!private_car_threads_working)
	{
		// Private-car workers also read tile object lists: open a map-reader
		// window (see start_convoy_threads / freelist_t).
		freelist_t::begin_map_reader_window();
		int error = pthread_mutex_lock(&private_car_route_mutex);
		assert(error == 0);
		(void)error;
		// Lift any suspension and release the parked workers. The cities for this
		// cycle must already have been published (cities_to_process and
		// private_car_cycle_claims_remaining) by the caller under the same mutex.
		// The generation increment wakes searches parked mid-step by
		// private_car_suspend_point() and resumes them for this step.
		// Cities resuming from parking are moved to the running count HERE, on the
		// main thread: the workers update the counters only when they actually wake,
		// which is too late for this step's await (it must wait for the resumed
		// searches to complete or re-park, via private_car_step_outstanding).
		route_t::suspend_private_car_routing = false;
		private_car_step_outstanding = private_car_cycle_claims_remaining + private_car_cities_suspended;
		private_car_cities_running += private_car_cities_suspended;
		private_car_cities_suspended = 0;
		private_car_generation++;
		pthread_cond_broadcast(&private_car_start_cond);
		error = pthread_mutex_unlock(&private_car_route_mutex);
		assert(error == 0);
		(void)error;
		private_car_threads_working = true;
	}
}

void karte_t::await_private_car_threads()
{
	if (private_car_threads_working)
	{
		int error = pthread_mutex_lock(&private_car_route_mutex);
		assert(error == 0);
		(void)error;
		// Explicit completion rendezvous: return only once every city available
		// to run this step has been processed to completion or parked mid-search
		// by a worker (parked cities are resumed by the next
		// start_private_car_threads()).
		while (private_car_step_outstanding > 0)
		{
			pthread_cond_wait(&private_car_done_cond, &private_car_route_mutex);
		}
		// Invariant: at this point nothing may still be running. A violation means
		// the rendezvous protocol has broken; network games would desynchronise.
		if (private_car_cities_running != 0 || private_car_step_outstanding != 0)
		{
			dbg->error("karte_t::await_private_car_threads", "private car rendezvous released with work outstanding (outstanding=%d, running=%d, suspended=%d, to_process=%d)", private_car_step_outstanding, private_car_cities_running, private_car_cities_suspended, cities_to_process);
		}
		error = pthread_mutex_unlock(&private_car_route_mutex);
		assert(error == 0);
		(void)error;
		private_car_threads_working = false;
		freelist_t::end_map_reader_window();
	}
}

void karte_t::suspend_private_car_threads()
{
	if (!private_car_route_mutex_initialised)
	{
		return;
	}

	await_private_car_threads();

	int error = pthread_mutex_lock(&karte_t::private_car_route_mutex);
	assert(error == 0 || error == EINVAL);
	// Park the workers: the flag remains set until the next
	// start_private_car_threads() clears it, so no worker can begin a search
	// until then. Workers parked mid-search resume immediately (the flag makes
	// private_car_suspend_point() return without parking), so every published
	// city runs to completion here: wait until none is unfinished.
	// Move parked cities to the running count on this thread, as their workers
	// will resume asynchronously and their completions decrement the running count.
	private_car_cities_running += private_car_cities_suspended;
	private_car_cities_suspended = 0;
	route_t::suspend_private_car_routing = true;
	pthread_cond_broadcast(&karte_t::private_car_start_cond);
	while (cities_to_process > 0)
	{
		pthread_cond_wait(&private_car_done_cond, &private_car_route_mutex);
	}
	error = pthread_mutex_unlock(&karte_t::private_car_route_mutex);
	assert(error == 0 || error == EINVAL);
	(void)error;
}

void karte_t::private_car_suspend_point()
{
	int error = pthread_mutex_lock(&private_car_route_mutex);
	assert(error == 0);
	(void)error;
	if (route_t::suspend_private_car_routing)
	{
		// Routing is being suspended for a disruptive operation (save, refresh,
		// destroy): this search must run to completion now, so do not park and do
		// not touch the counters (the city continues to count as running).
		pthread_mutex_unlock(&private_car_route_mutex);
		return;
	}
	// Mark this worker's city as parked mid-search rather than running, so that
	// await_private_car_threads() can release this step; signal in case the main
	// thread is waiting.
	private_car_cities_running--;
	private_car_cities_suspended++;
	private_car_step_outstanding--;
	pthread_cond_broadcast(&private_car_done_cond);
	{
		// Park until the next step's start_private_car_threads() (which
		// increments the generation) or until routing is suspended for a
		// disruptive operation (save/refresh/destroy), in which case the search
		// runs to completion now instead of parking again.
		// The counters are NOT adjusted on resume: start_private_car_threads()
		// (and suspend_private_car_threads()) move parked cities to the running
		// count on the main thread before broadcasting, because the workers only
		// wake some time after the broadcast — too late for the step's await.
		const uint32 generation_at_park = private_car_generation;
		while (generation_at_park == private_car_generation && !route_t::suspend_private_car_routing)
		{
			pthread_cond_wait(&private_car_start_cond, &private_car_route_mutex);
		}
	}
	error = pthread_mutex_unlock(&private_car_route_mutex);
	assert(error == 0);
	(void)error;
}

void* path_explorer_threaded(void* args)
{
	path_explorer_t::allow_path_explorer_on_this_thread = true;
	while (true)
	{
		simthread_barrier_wait(&path_explorer_barrier);
		if (karte_t::world->is_terminating_threads())
		{
			return NULL;
		}
		path_explorer_t::step();
		simthread_barrier_wait(&path_explorer_barrier);
	}

	return args;
}

#ifdef MULTI_THREAD_PATH_EXPLORER
void* path_explorer_helper_threaded(void* args)
{
	const uint32 thread_index = *static_cast<uint32*>(args);
	delete static_cast<uint32*>(args);
	path_explorer_t::worker_thread(thread_index);
	return NULL;
}
#endif
#endif

void karte_t::await_path_explorer()
{
#ifdef MULTI_THREAD_PATH_EXPLORER
	// This first check isn't entirely redundant, because we need to
	// protect against trying to lock a destroyed mutex.
	if (path_explorer_working)
	{
		// This can be accessed by multiple threads, so we need to
		// ensure only one thread reaches the barrier.
		int error = pthread_mutex_lock(&path_explorer_await_mutex);
		assert(error == 0);
		(void)error;

		if (path_explorer_working)
		{
			simthread_barrier_wait(&path_explorer_barrier);
			path_explorer_working = false;
		}
		error = pthread_mutex_unlock(&path_explorer_await_mutex);
		assert(error == 0);
	}
#endif
}

#ifdef MULTI_THREAD
void karte_t::start_path_explorer()
{
#ifdef MULTI_THREAD_PATH_EXPLORER
	simthread_barrier_wait(&path_explorer_barrier);
	path_explorer_working = true;
#endif
}

#endif

void karte_t::await_all_threads()
{
#ifdef MULTI_THREAD
	// Call this when saving or doing disruptive stuff like map rotation.
	await_convoy_threads();
	await_path_explorer();
	suspend_private_car_threads();
	await_passengers_and_mail_threads();
#endif
}

#ifdef MULTI_THREAD
void karte_t::init_threads()
{
	marker_index = UINT32_MAX_VALUE;

	sint32 rc;

	const sint32 parallel_operations = get_parallel_operations();

	private_cars_added_threaded = new vector_tpl<private_car_t*>[parallel_operations + 2];
	pedestrians_added_threaded = new vector_tpl<pedestrian_t*>[parallel_operations + 2];
	transferring_cargoes = new vector_tpl<transferring_cargo_t>[parallel_operations + 2];
	marker_t::markers = new marker_t[parallel_operations * 2];

	start_halts = new vector_tpl<nearby_halt_t>[parallel_operations + 2];
	destination_list = new vector_tpl<halthandle_t>[parallel_operations + 2];

	pthread_attr_init(&thread_attributes);
	pthread_attr_setdetachstate(&thread_attributes, PTHREAD_CREATE_JOINABLE);

	// Initialise the private-car completion-rendezvous state. A savegame may have
	// been saved with cities published but not yet processed (cities_to_process
	// > 0); those cities are still in the queue, so make them claimable by the
	// workers on the first start_private_car_threads() after loading. (Saves are
	// normally written after await_all_threads(), which forces all searches to
	// completion, so cities_to_process is 0 in practice.)
	private_car_cycle_claims_remaining = max(cities_to_process, 0);
	private_car_cities_running = 0;
	private_car_cities_suspended = 0;
	private_car_step_outstanding = 0;

	// Passenger generation uses one more worker than the other subsystems
	// because it does not run concurrently with significant main-thread work.
	simthread_barrier_init(&step_passengers_and_mail_barrier, NULL, parallel_operations + 2);
	simthread_barrier_init(&step_convoys_barrier_external, NULL, 2);
	simthread_barrier_init(&step_convoys_barrier_internal, NULL, parallel_operations + 1);
	simthread_barrier_init(&path_explorer_barrier, NULL, 2);

	// Initialise mutexes
	pthread_mutexattr_init(&mutex_attributes);
	pthread_mutexattr_settype(&mutex_attributes, PTHREAD_MUTEX_ERRORCHECK);

	private_car_route_mutex_initialised = true;
	pthread_mutex_init(&private_car_route_mutex, &mutex_attributes);
	pthread_cond_init(&private_car_start_cond, NULL);
	pthread_cond_init(&private_car_done_cond, NULL);

	pthread_mutex_init(&step_passengers_and_mail_mutex, &mutex_attributes);
	pthread_mutex_init(&path_explorer_await_mutex, &mutex_attributes);

	pthread_t thread;

	for (uint32 i = 0; i < parallel_operations + 1; i++)
	{
		// Servers run private car threading in the background even when no
		// clients are connected, so always create the full set of workers here.
		if (i < parallel_operations || i < 1)
		{
			uint32* thread_number_checker = new uint32;
			*thread_number_checker = i;
			rc = pthread_create(&thread, &thread_attributes, &check_road_connexions_threaded, (void*)thread_number_checker);
			if (rc)
			{
				dbg->fatal("void karte_t::init_threads()", "Failed to create private car thread, error %d. See here for a translation of the error numbers: http://epydoc.sourceforge.net/stdlib/errno-module.html", rc);
			}
			else
			{
				private_car_route_threads.append(thread);
			}
			private_car_threads_working = false;
		}

#ifdef MULTI_THREAD_PASSENGER_GENERATION
		sint32* thread_number_pass = new sint32;
		*thread_number_pass = i + 1; // +1 because we need thread number 0 to represent the main thread.
		rc = pthread_create(&thread, &thread_attributes, &step_passengers_and_mail_threaded, (void*)thread_number_pass);
		if (rc)
		{
			dbg->fatal("void karte_t::init_threads()", "Failed to create step passengers and mail thread, error %d. See here for a translation of the error numbers: http://epydoc.sourceforge.net/stdlib/errno-module.html", rc);
		}
		else
		{
			step_passengers_and_mail_threads.append(thread);
		}
#endif
		if (i == parallel_operations)
		{
			break;
		}

#ifdef MULTI_THREAD_CONVOYS
		uint32* thread_number_cnv = new uint32;
		*thread_number_cnv = i;
		rc = pthread_create(&thread, &thread_attributes, &step_individual_convoy_threaded, (void*)thread_number_cnv);
		if (rc)
		{
			dbg->fatal("void karte_t::init_threads()", "Failed to create individual convoy thread, error %d. See here for a translation of the error numbers: http://epydoc.sourceforge.net/stdlib/errno-module.html", rc);
		}
		else
		{
			individual_convoy_step_threads.append(thread);
		}
#endif
	}
#ifdef MULTI_THREAD_CONVOYS
	rc = pthread_create(&convoy_step_master_thread, &thread_attributes, &step_convoys_threaded, (void*)this);
	if (rc)
	{
		dbg->fatal("void karte_t::init_threads()", "Failed to create convoy master thread, error %d. See here for a translation of the error numbers: http://epydoc.sourceforge.net/stdlib/errno-module.html", rc);
	}
	convoy_threads_working = false;
#endif

#ifdef MULTI_THREAD_PASSENGER_GENERATION
	passengers_and_mail_threads_working = false;
#endif

#ifdef MULTI_THREAD_PATH_EXPLORER

	path_explorer_t::initialise_thread_pool((uint32)parallel_operations);

	rc = pthread_create(&path_explorer_thread, &thread_attributes, &path_explorer_threaded, (void*)this);
	if (rc)
	{
		dbg->fatal("void karte_t::init_threads()", "Failed to create path explorer thread, error %d. See here for a translation of the error numbers: http://epydoc.sourceforge.net/stdlib/errno-module.html", rc);
	}
	for (uint32 i = 1; i < (uint32)parallel_operations; ++i)
	{
		uint32* thread_number = new uint32;
		*thread_number = i;
		rc = pthread_create(&thread, &thread_attributes, &path_explorer_helper_threaded, (void*)thread_number);
		if (rc)
		{
			dbg->fatal("void karte_t::init_threads()", "Failed to create path explorer helper thread, error %d. See here for a translation of the error numbers: http://epydoc.sourceforge.net/stdlib/errno-module.html", rc);
		}
		path_explorer_threads.append(thread);
	}
	path_explorer_working = false;
#endif

	threads_initialised = true;
}

void karte_t::destroy_threads()
{
	if (threads_initialised)
	{
		pthread_attr_destroy(&thread_attributes);

#ifdef MULTI_THREAD_CONVOYS
		await_convoy_threads();
#endif
#ifdef MULTI_THREAD_PATH_EXPLORER
		await_path_explorer();
#endif
#ifdef MULTI_THREAD_PASSENGER_GENERATION
		await_passengers_and_mail_threads();
#endif

		terminating_threads = true;
#ifdef MULTI_THREAD_CONVOYS
		simthread_barrier_wait(&step_convoys_barrier_external);
		simthread_barrier_wait(&step_convoys_barrier_internal);
#endif
#ifdef MULTI_THREAD_PASSENGER_GENERATION
		simthread_barrier_wait(&step_passengers_and_mail_barrier);
#endif
		await_private_car_threads();
		// Release the parked private-car workers so that they can see
		// terminating_threads (set above) and exit.
		int error = pthread_mutex_lock(&private_car_route_mutex);
		assert(error == 0);
		pthread_cond_broadcast(&private_car_start_cond);
		error = pthread_mutex_unlock(&private_car_route_mutex);
		assert(error == 0);
		(void)error;

#ifdef MULTI_THREAD_PATH_EXPLORER
		path_explorer_t::shutdown_thread_pool();
		simthread_barrier_wait(&path_explorer_barrier);
		pthread_join(path_explorer_thread, 0);
		clean_threads(&path_explorer_threads);
		path_explorer_threads.clear();
		path_explorer_t::destroy_thread_pool();
#endif
#ifdef MULTI_THREAD_CONVOYS
		pthread_join(convoy_step_master_thread, 0);
		clean_threads(&individual_convoy_step_threads);
		individual_convoy_step_threads.clear();
#endif
		clean_threads(&private_car_route_threads);
		private_car_route_threads.clear();
#ifdef MULTI_THREAD_PASSENGER_GENERATION
		clean_threads(&step_passengers_and_mail_threads);
		step_passengers_and_mail_threads.clear();
#endif

#ifdef MULTI_THREAD_CONVOYS
		simthread_barrier_destroy(&step_convoys_barrier_external);
		simthread_barrier_destroy(&step_convoys_barrier_internal);
#endif
#ifdef MULTI_THREAD_PASSENGER_GENERATION
		simthread_barrier_destroy(&step_passengers_and_mail_barrier);
#endif
		pthread_cond_destroy(&private_car_start_cond);
		pthread_cond_destroy(&private_car_done_cond);

#ifdef MULTI_THREAD_PATH_EXPLORER
		simthread_barrier_destroy(&path_explorer_barrier);
#endif

		// Destroy mutexes
		pthread_mutex_destroy(&private_car_route_mutex);
		private_car_route_mutex_initialised = false;
		pthread_mutex_destroy(&step_passengers_and_mail_mutex);
		pthread_mutex_destroy(&path_explorer_await_mutex);

		pthread_mutexattr_destroy(&mutex_attributes);
	}

	delete[] private_cars_added_threaded;
	private_cars_added_threaded = NULL;
	delete[] pedestrians_added_threaded;
	pedestrians_added_threaded = NULL;
	delete[] transferring_cargoes;
	transferring_cargoes = NULL;
	delete[] marker_t::markers;
	marker_t::markers = NULL;
	delete[]start_halts;
	start_halts = NULL;
	delete[] destination_list;
	destination_list = NULL;

	threads_initialised = false;
	terminating_threads = false;
}

void karte_t::clean_threads(vector_tpl<pthread_t> *thread)
{
	for(auto this_thread : *thread)
	{
		pthread_join(this_thread, 0);
	}
}

#endif

sint32 karte_t::get_parallel_operations() const
{
#ifndef MULTI_THREAD
	return 0;
#else
	sint32 po;
	if(parallel_operations > 0 && (threads_initialised || (env_t::networkmode && !env_t::server)))
	{
		po = parallel_operations;
	}
	else
	{
		po = env_t::num_threads - 1;
	}

	// Clamp to a minimum of 1: with threads = 1 the fallback would be 0,
	// which is used as a divisor below (passenger/mail and route
	// unreservation splits) and would crash.
	if (po < 1)
	{
		po = 1;
	}

	return po;
#endif
}

#define array_koord(px,py) (px + py * get_size().x)


/* Lakes:
 * For each height from groundwater+1 to max_lake_height we loop over
 * all tiles in the map trying to increase water height to this value
 * To start with every tile in the map is checked - but when we fail for
 * a tile then it is excluded from subsequent checks
 */
sint8 *stage;
sint8 *new_stage;
sint8 *local_stage;
sint8 *max_water_hgt;
bool need_to_flood;
sint8 h;

void karte_t::create_lakes_loop(  sint16 x_min, sint16 x_max, sint16 y_min, sint16 y_max  )
{
	const sint8 max_lake_height = groundwater + 8;
	const uint16 size_x = get_size().x;
	const uint16 size_y = get_size().y;

	if(  x_min < 1  ) x_min = 1;
	//if(  y_min < 1  ) y_min = 1;
	y_min++; // first row is barrier even if not at world edge
	if(  x_max > size_x-1  ) x_max = size_x-1;
	if(  y_max > size_y-1  ) y_max = size_y-1;

	for(  uint16 y = y_min;  y < y_max;  y++  ) {
		for(  uint16 x = x_min;  x < x_max;  x++  ) {
			uint32 offset = array_koord(x,y);
			if(  max_water_hgt[offset]==1  &&  stage[offset]==-1  ) {

				sint8 hgt = lookup_hgt_nocheck( x, y );
				const sint8 water_hgt = water_hgts[offset]; // optimised <- get_water_hgt_nocheck(x, y);
				const sint8 new_water_hgt = max(hgt, water_hgt);
				if(  new_water_hgt>max_lake_height  ) {
					max_water_hgt[offset] = 0;
				}
				else if(  h>new_water_hgt  ) {
					koord k(x,y);
					if(  env_t::num_threads == 1  ) {
						memcpy( new_stage, stage, sizeof(sint8) * size_x * size_y );
					}
					else {
						memcpy( new_stage + sizeof(sint8) * array_koord(0,y_min), stage + sizeof(sint8) * array_koord(0,y_min), sizeof(sint8) * size_x * (y_max-y_min) );
					}

					if(  can_flood_to_depth(  k, h, new_stage, local_stage, x_min, x_max, y_min, y_max )  ) {
						if(  env_t::num_threads == 1  ) {
								sint8 *tmp_stage = new_stage;
								new_stage = stage;
								stage = tmp_stage;
						}
						else {
								memcpy( stage + sizeof(sint8) * array_koord(0,y_min), new_stage + sizeof(sint8) * array_koord(0,y_min), sizeof(sint8) * size_x * (y_max-y_min) );
						}
						need_to_flood = true;
					}
					else {
						for(  uint16 iy = y_min;  iy<y_max;  iy++  ) {
							uint32 offset_end = array_koord(x_max,iy);
							for(  uint32 local_offset = array_koord(x_min,iy);  local_offset<offset_end;  local_offset++  ) {
								if(  local_stage[local_offset] > -1  ) {
									max_water_hgt[local_offset] = 0;
								}
							}
						}
					}
				}
			}
		}
	}
}

void karte_t::create_lakes(  int xoff, int yoff  )
{
	if(  xoff > 0  ||  yoff > 0  ) {
		// too complicated to add lakes to an already existing world...
		return;
	}

	const sint8 max_lake_height = groundwater + 8;
	const uint16 size_x = get_size().x;
	const uint16 size_y = get_size().y;

	max_water_hgt = new sint8[size_x * size_y];
	memset( max_water_hgt, 1, sizeof(sint8) * size_x * size_y );

	stage = new sint8[size_x * size_y];
	new_stage = new sint8[size_x * size_y];
	local_stage = new sint8[size_x * size_y];

	for(  h = groundwater+1; h<max_lake_height; h++  ) {
		need_to_flood = false;

// run over seams first to separate regions
		for(  int t = 1;  t < env_t::num_threads;  t++  ) {
			if(  t==1  ) memset( stage, -1, sizeof(sint8) * size_x * size_y );
			sint16 y_min = (t * size_y) / env_t::num_threads;
			create_lakes_loop( 0, size_x, y_min - 1, y_min + 1 );
		}

		bool threaded_need_to_flood = need_to_flood;

		if(need_to_flood) {
			flood_to_depth(  h, stage  );
			need_to_flood = false;
		}

		memset( stage, -1, sizeof(sint8) * size_x * size_y );
		world_xy_loop(&karte_t::create_lakes_loop, 0);

		if(need_to_flood) {
			flood_to_depth(  h, stage  );
		}
		else if(!threaded_need_to_flood) {
			break;
		}
	}

	delete [] max_water_hgt;
	delete [] stage;
	delete [] new_stage;
	delete [] local_stage;

	for (planquadrat_t *pl = plan; pl < (plan + size_x * size_y); pl++) {
		pl->correct_water();
	}
}


bool karte_t::can_flood_to_depth(  koord k, sint8 new_water_height, sint8 *stage, sint8 *our_stage, sint16 x_min, sint16 x_max, sint16 y_min, sint16 y_max  ) const
{
	bool succeeded = true;
	if(  k == koord::invalid  ) {
		return false;
	}

	if(  new_water_height < get_groundwater() - 3  ) {
		return false;
	}

	// make a list of tiles to change
	// cannot use a recursive method as stack is not large enough!

	sint8 *from_dir = new sint8[get_size().x * get_size().y];
	bool local_stage = (our_stage==NULL);

	if(  local_stage  ) {
		our_stage = new sint8[get_size().x * get_size().y];
	}

	memset( from_dir + sizeof(sint8) * array_koord(0,y_min), -1, sizeof(sint8) * get_size().x * (y_max-y_min) );
	memset( our_stage + sizeof(sint8) * array_koord(0,y_min), -1, sizeof(sint8) * get_size().x * (y_max-y_min) );

	uint32 offset = array_koord(k.x,k.y);
	stage[offset]=0;
	our_stage[offset]=0;
	do {
		for(  int i = our_stage[offset];  i < 8;  i++  ) {
			koord k_neighbour = k + koord::neighbours[i];
			if(  k_neighbour.x >= x_min  &&  k_neighbour.x<x_max  &&  k_neighbour.y >= y_min  &&  k_neighbour.y<y_max  ) {
				const uint32 neighbour_offset = array_koord(k_neighbour.x,k_neighbour.y);

				// already visited
				if(our_stage[neighbour_offset] != -1) goto next_neighbour;

				// water height above
				if(water_hgts[neighbour_offset] >= new_water_height) goto next_neighbour;

				grund_t *gr2 = lookup_kartenboden_nocheck(k_neighbour);
				if(  !gr2  ) goto next_neighbour;

				sint8 neighbour_height = gr2->get_hoehe();

				// land height above
				if(neighbour_height >= new_water_height) goto next_neighbour;

				//move on to next tile
				from_dir[neighbour_offset] = i;
				stage[neighbour_offset] = 0;
				our_stage[neighbour_offset] = 0;
				our_stage[offset] = i;
				k = k_neighbour;
				offset = array_koord(k.x,k.y);
				break;
			}
			else {
				// edge of map - we keep iterating so we can mark all connected tiles as failing
				succeeded = false;
			}
			next_neighbour:
			//return back to previous tile
			if(  i==7  ) {
				k = k - koord::neighbours[from_dir[offset]];
			}
		}
		offset = array_koord(k.x,k.y);
	} while(  from_dir[offset] != -1  );

	delete [] from_dir;

	if(  local_stage  ) {
		delete [] our_stage;
	}

	return succeeded;
}


void karte_t::flood_to_depth( sint8 new_water_height, sint8 *stage )
{
	const uint16 size_x = get_size().x;
	const uint16 size_y = get_size().y;

	uint32 offset_max = size_x*size_y;
	for(  uint32 offset = 0;  offset < offset_max;  offset++  ) {
		if(  stage[offset] == -1  ) {
			continue;
		}
		water_hgts[offset] = new_water_height;
	}
}


void karte_t::create_beaches(  int xoff, int yoff  )
{
	const uint16 size_x = get_size().x;
	const uint16 size_y = get_size().y;

	// bays have wide beaches
	for(  uint16 iy = 0;  iy < size_y;  iy++  ) {
		for(  uint16 ix = (iy >= yoff - 19) ? 0 : max( xoff - 19, 0 );  ix < size_x;  ix++  ) {
			grund_t *gr = lookup_kartenboden_nocheck(ix,iy);
			if(  gr->is_water()  &&  gr->get_hoehe()==groundwater  &&  gr->kann_alle_obj_entfernen(NULL)==NULL) {
				koord k( ix, iy );
				uint8 neighbour_water = 0;
				bool water[8] = {};
				// check whether nearby tiles are water
				for(  int i = 0;  i < 8;  i++  ) {
					grund_t *gr2 = lookup_kartenboden( k + koord::neighbours[i] );
					water[i] = (!gr2  ||  gr2->is_water());
				}

				// make a count of nearby tiles - where tiles on opposite (+-1 direction) sides are water these count much more so we don't block straits
				for(  int i = 0;  i < 8;  i++  ) {
					if(  water[i]  ) {
						neighbour_water++;
						if(  water[(i + 3) & 7]  ||  water[(i + 4) & 7]  ||  water[(i + 5) & 7]  ) {
							neighbour_water++;
						}
					}
				}

				// if not much nearby water then turn into a beach
				if(  neighbour_water < 4  ) {
					set_water_hgt_nocheck( k, gr->get_hoehe() - 1 );
					raise_grid_to( ix, iy, gr->get_hoehe() );
					raise_grid_to( ix + 1, iy, gr->get_hoehe() );
					raise_grid_to( ix, iy + 1, gr->get_hoehe() );
					raise_grid_to( ix + 1, iy + 1 , gr->get_hoehe() );
					access_nocheck(k)->correct_water();
					access_nocheck(k)->set_climate( desert_climate );
				}
			}
		}
	}

	// headlands should not have beaches at all
	for(  uint16 iy = 0;  iy < size_y;  iy++  ) {
		for(  uint16 ix = (iy >= yoff - 19) ? 0 : max( xoff - 19, 0 );  ix < size_x;  ix++  ) {
			koord k( ix, iy );
			grund_t *gr = lookup_kartenboden_nocheck(k);
			if(  !gr->is_water()  &&  gr->get_pos().z == groundwater  ) {
				uint8 neighbour_water = 0;
				for(  int i = 0;  i < 8;  i++  ) {
					grund_t *gr2 = lookup_kartenboden( k + koord::neighbours[i] );
					if(  !gr2  ||  gr2->is_water()  ) {
						neighbour_water++;
					}
				}
				// if a lot of water nearby we are a headland
				if(  neighbour_water > 3  ) {
					access_nocheck(k)->set_climate( get_climate_at_height( groundwater + 1 ) );
				}
			}
		}
	}

	// remove any isolated 1 tile beaches
	for(  uint16 iy = 0;  iy < size_y;  iy++  ) {
		for(  uint16 ix = (iy >= yoff - 19) ? 0 : max( xoff - 19, 0 );  ix < size_x;  ix++  ) {
			koord k( ix, iy );
			if(  access_nocheck(k)->get_climate()  ==  desert_climate  ) {
				uint8 neighbour_beach = 0;
				//look up neighbouring climates
				climate neighbour_climate[8];
				for(  int i = 0;  i < 8;  i++  ) {
					koord k_neighbour = k + koord::neighbours[i];
					if(  !is_within_limits(k_neighbour)  ) {
						k_neighbour = get_closest_coordinate(k_neighbour);
					}
					neighbour_climate[i] = get_climate( k_neighbour );
				}

				// get transition climate - look for each corner in turn
				for( int i = 0;  i < 4;  i++  ) {
					climate transition_climate = (climate) max( max( neighbour_climate[(i * 2 + 1) & 7], neighbour_climate[(i * 2 + 3) & 7] ), neighbour_climate[(i * 2 + 2) & 7] );
					climate min_climate = (climate) min( min( neighbour_climate[(i * 2 + 1) & 7], neighbour_climate[(i * 2 + 3) & 7] ), neighbour_climate[(i * 2 + 2) & 7] );
					if(  min_climate <= desert_climate  &&  transition_climate == desert_climate  ) {
						neighbour_beach++;
					}
				}
				if(  neighbour_beach == 0  ) {
					access_nocheck(k)->set_climate( get_climate_at_height( groundwater + 1 ) );
				}
			}
		}
	}
}


void karte_t::init_height_to_climate()
{
	// create height table
	sint16 climate_border[MAX_CLIMATES];
	memcpy(climate_border, get_settings().get_climate_borders(), sizeof(climate_border));
	// set climate_border[0] to sea level
	climate_border[0] = groundwater;
	for( int cl=0;  cl<MAX_CLIMATES-1;  cl++ ) {
		if(climate_border[cl]>climate_border[arctic_climate]) {
			// unused climate
			climate_border[cl] = 0;
		}
	}
	// now arrange the remaining ones
	for( int h=0;  h<32;  h++  ) {
		sint16 current_height = 999;	      // current maximum
		sint16 current_cl = arctic_climate;	// and the climate
		for( int cl=0;  cl<MAX_CLIMATES;  cl++ ) {
			if (climate_border[cl] >= h + groundwater  &&  climate_border[cl] < current_height) {
				current_height = climate_border[cl];
				current_cl = cl;
			}
		}
		height_to_climate[h] = (uint8)current_cl;
	}
}


void karte_t::enlarge_map(settings_t const* sets, sint8 const* const h_field)
{
	// Convoy, passenger/mail and private-car workers may be reading the plan
	// arrays, halts or route data that this operation reallocates. Park every
	// worker before any map storage is touched.
	await_all_threads();

	uint32 ms_t = dr_time();
	sint16 new_size_x = sets->get_size_x();
	sint16 new_size_y = sets->get_size_y();
	//const sint32 map_size = max (new_size_x, new_size_y);

	if(  cached_grid_size.y>0  &&  cached_grid_size.y!=new_size_y  ) {
		// to keep the labels
		grund_t::enlarge_map( new_size_x, new_size_y );
	}

	planquadrat_t *new_plan = new planquadrat_t[new_size_x*new_size_y];
	sint8 *new_grid_hgts = new sint8[(new_size_x + 1) * (new_size_y + 1)];
	sint8 *new_water_hgts = new sint8[new_size_x * new_size_y];

	memset( new_grid_hgts, groundwater, sizeof(sint8) * (new_size_x + 1) * (new_size_y + 1) );
	memset( new_water_hgts, groundwater, sizeof(sint8) * new_size_x * new_size_y );

	sint16 old_x = cached_grid_size.x;
	sint16 old_y = cached_grid_size.y;

	settings.set_size_x(new_size_x);
	settings.set_size_y(new_size_y);
	cached_grid_size.x = new_size_x;
	cached_grid_size.y = new_size_y;
	cached_size_max = max(cached_grid_size.x,cached_grid_size.y);
	cached_size.x = cached_grid_size.x-1;
	cached_size.y = cached_grid_size.y-1;

	intr_disable();

	bool minimap_was_visible = minimap_t::get_instance()->is_visible;

	uint32 max_display_progress;

	// If this is not called by karte_t::init
	if(  old_x != 0  ) {
		mute_sound(true);
		minimap_t::get_instance()->is_visible = false;

		if(is_display_init()) {
			display_show_pointer(false);
		}

// Copy old values:
		for (sint16 iy = 0; iy<old_y; iy++) {
			for (sint16 ix = 0; ix<old_x; ix++) {
				uint32 nr = ix+(iy*old_x);
				uint32 nnr = ix+(iy*new_size_x);
				swap(new_plan[nnr], plan[nr]);
				new_water_hgts[nnr] = water_hgts[nr];
			}
		}
		for (sint16 iy = 0; iy<=old_y; iy++) {
			for (sint16 ix = 0; ix<=old_x; ix++) {
				uint32 nr = ix+(iy*(old_x+1));
				uint32 nnr = ix+(iy*(new_size_x+1));
				new_grid_hgts[nnr] = grid_hgts[nr];
			}
		}
		max_display_progress = 16 + sets->get_city_count()*2 + cities.get_count()*4;
	}
	else {
		max_display_progress = 16 + sets->get_city_count() * 4 + settings.get_factory_count();
	}
	loadingscreen_t ls( translator::translate( old_x ? "enlarge map" : "Init map ..."), max_display_progress, true, true );

	delete [] plan;
	plan = new_plan;
	delete [] grid_hgts;
	grid_hgts = new_grid_hgts;
	delete [] water_hgts;
	water_hgts = new_water_hgts;
	rebuild_road_occupancy();

	if (old_x == 0) {
		// init max and min with defaults
		max_height = groundwater;
		min_height = groundwater;
	}

	setsimrand(0xFFFFFFFF, settings.get_map_number());
	clear_random_mode( 0xFFFF );
	set_random_mode( MAP_CREATE_RANDOM );

	if(  old_x == 0  &&  !settings.heightfield.empty()  ) {
		// init from file
		for(int y=0; y<cached_grid_size.y; y++) {
			for(int x=0; x<cached_grid_size.x; x++) {
				grid_hgts[x + y*(cached_grid_size.x+1)] = h_field[x+(y*(sint32)cached_grid_size.x)]+1;
			}
			grid_hgts[cached_grid_size.x + y*(cached_grid_size.x+1)] = grid_hgts[cached_grid_size.x-1 + y*(cached_grid_size.x+1)];
		}
		// lower border
		memcpy( grid_hgts+(cached_grid_size.x+1)*(sint32)cached_grid_size.y, grid_hgts+(cached_grid_size.x+1)*(sint32)(cached_grid_size.y-1), cached_grid_size.x+1 );
		ls.set_progress(2);
	}
	else {
		if(  sets->get_rotation()==0  &&  sets->get_origin_x()==0  &&  sets->get_origin_y()==0) {
			// otherwise negative offsets may occur, so we cache only non-rotated maps
			init_perlin_map(new_size_x,new_size_y);
		}
		if (  old_x > 0  &&  old_y > 0  ) {
			// loop only new tiles:
			for(  sint16 y = 0;  y<=new_size_y;  y++  ) {
				for(  sint16 x = (y>old_y) ? 0 : old_x+1;  x<=new_size_x;  x++  ) {
					koord k(x,y);
					sint16 const h = perlin_hoehe(&settings, k, koord(old_x, old_y));
					set_grid_hgt_nocheck( k, (sint8) h);
				}
				ls.set_progress( (y*16)/new_size_y );
			}
		}
		else {
			world_xy_loop(&karte_t::perlin_hoehe_loop, GRIDS_FLAG);
			ls.set_progress(2);
		}
		exit_perlin_map();
	}
	dbg->message("MAPGEN-T","heights/perlin: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	/** @note First we'll copy the border heights to the adjacent tile.
	 * The best way I could find is raising the first new grid point to
	 * the same height the adjacent old grid point was and lowering to the
	 * same height again. This doesn't preserve the old area 100%, but it respects it
	 * somehow.
	 *
	 * This does not work for water tiles as for them get_hoehe will return the
	 * z-coordinate of the water surface, not the height of the underwater
	 * landscape.
	 */

	sint32 i;
	grund_t *gr;
	sint8 h;

	if ( old_x > 0  &&  old_y > 0){
		for(i=0; i<old_x; i++) {
			gr = lookup_kartenboden_nocheck(i, old_y-1);
			if (!gr->is_water()) {
				h = gr->get_hoehe(slope4_t::corner_SW);
				raise_grid_to(i, old_y+1, h);
				lower_grid_to(i, old_y+1, h );
			}
		}
		for(i=0; i<old_y; i++) {
			gr = lookup_kartenboden_nocheck(old_x-1, i);
			if (!gr->is_water()) {
				h = gr->get_hoehe(slope4_t::corner_NE);
				raise_grid_to(old_x+1, i, h);
				lower_grid_to(old_x+1, i, h);
			}
		}
		gr = lookup_kartenboden_nocheck(old_x-1, old_y -1);
		if (!gr->is_water()) {
			h = gr->get_hoehe(slope4_t::corner_SE);
			raise_grid_to(old_x+1, old_y+1, h);
			lower_grid_to(old_x+1, old_y+1, h);
		}
	}

	// smooth the new part, reassign slopes on new part
	cleanup_karte( old_x, old_y );
	dbg->message("MAPGEN-T","cleanup_karte: %u ms", dr_time()-ms_t);
	ms_t = dr_time();
	if (  old_x == 0  &&  old_y == 0  ) {
		ls.set_progress(4);
	}

	if(  sets->get_lake()  ) {
		create_lakes( old_x, old_y );
		dbg->message("MAPGEN-T","create_lakes: %u ms", dr_time()-ms_t);
		ms_t = dr_time();
	}

	if (  old_x == 0  &&  old_y == 0  ) {
		ls.set_progress(13);
	}

	// set climates in new area and old map near seam
	for(  sint16 iy = 0;  iy < new_size_y;  iy++  ) {
		for(  sint16 ix = (iy >= old_y - 19) ? 0 : max( old_x - 19, 0 );  ix < new_size_x;  ix++  ) {
			calc_climate( koord( ix, iy ), false );
		}
	}
	dbg->message("MAPGEN-T","climates: %u ms", dr_time()-ms_t);
	ms_t = dr_time();
	if (  old_x == 0  &&  old_y == 0  ) {
		ls.set_progress(14);
	}

	create_beaches( old_x, old_y );
	dbg->message("MAPGEN-T","create_beaches: %u ms", dr_time()-ms_t);
	ms_t = dr_time();
	if (  old_x == 0  &&  old_y == 0  ) {
		ls.set_progress(15);
	}

	if (  old_x > 0  &&  old_y > 0  ) {
		// and calculate transitions in a 1 tile larger area
		for(  sint16 iy = 0;  iy < new_size_y;  iy++  ) {
			for(  sint16 ix = (iy >= old_y - 20) ? 0 : max( old_x - 20, 0 );  ix < new_size_x;  ix++  ) {
				recalc_transitions( koord( ix, iy ) );
			}
		}
	}
	else {
		// new world -> calculate all transitions
		world_xy_loop(&karte_t::recalc_transitions_loop, 0);

		ls.set_progress(16);
	}
	dbg->message("MAPGEN-T","recalc_transitions: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	// now recalc the images of the old map near the seam ...
	for(  sint16 y = 0;  y < old_y - 20;  y++  ) {
		for(  sint16 x = max( old_x - 20, 0 );  x < old_x;  x++  ) {
			lookup_kartenboden_nocheck(x,y)->calc_image();
		}
	}
	for(  sint16 y = max( old_y - 20, 0 );  y < old_y;  y++) {
		for(  sint16 x = 0;  x < old_x;  x++  ) {
			lookup_kartenboden_nocheck(x,y)->calc_image();
		}
	}

	// eventual update origin
	switch(  settings.get_rotation()  ) {
		case 1: {
			settings.set_origin_y( settings.get_origin_y() - new_size_y + old_y );
			break;
		}
		case 2: {
			settings.set_origin_x( settings.get_origin_x() - new_size_x + old_x );
			settings.set_origin_y( settings.get_origin_y() - new_size_y + old_y );
			break;
		}
		case 3: {
			settings.set_origin_x( settings.get_origin_x() - new_size_y + old_y );
			break;
		}
	}

	distribute_groundobjs_cities(sets, old_x, old_y);
	dbg->message("MAPGEN-T","groundobjs+cities total: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	// Now add all the buildings to the world list.
	// This is not done in distribute_groundobjs_cities
	// to save the time taken by constantly adding and
	// removing them during the iterative renovation that
	// is involved in map generation/enlargement.
	for(auto const city :  cities)
	{
		city->add_all_buildings_to_world_list();
		city->reset_tiles_for_all_buildings();
	}

	for (uint8 i = 0; i < goods_manager_t::passengers->get_number_of_classes(); i++)
	{
		for(auto const target : commuter_targets[i])
		{
			target->set_building_tiles();
		}

		for(auto const target : visitor_targets[i])
		{
			target->set_building_tiles();
		}
	}
	dbg->message("MAPGEN-T","post-process building/world lists: %u ms", dr_time()-ms_t);
	ms_t = dr_time();

	for(auto const target : mail_origins_and_targets)
	{
		target->set_building_tiles();
	}

	for(auto const halt : haltestelle_t::get_alle_haltestellen())
	{
		halt->set_all_building_tiles();
	}


	// hausbauer_t::new_world(); <- this would reinit monuments! do not do this!
	factory_builder_t::new_world();

#ifdef MULTI_THREAD
	await_path_explorer();
#endif
	// Modified by : Knightly
	path_explorer_t::refresh_all_categories(false);

	set_schedule_counter();

	// Refresh the haltlist for the affected tiles / stations.
	// It is enough to check the tile just at the border ...
	uint16 const cov = settings.get_station_coverage();
	if (old_y < new_size_y) {
		for (sint16 y = 0; y<old_y; y++) {
			for (sint16 x = max(0, old_x - cov); x<old_x; x++) {
				const planquadrat_t* pl = access_nocheck(x, y);
				for (uint8 i = 0; i < pl->get_boden_count(); i++) {
					// update limits
					if (min_height > pl->get_boden_bei(i)->get_hoehe()) {
						min_height = pl->get_boden_bei(i)->get_hoehe();
					}
					else if (max_height < pl->get_boden_bei(i)->get_hoehe()) {
						max_height = pl->get_boden_bei(i)->get_hoehe();
					}
					// update halt
					halthandle_t h = pl->get_boden_bei(i)->get_halt();
					if (h.is_bound()) {
						for (sint16 xp = max(0, x - cov); xp<min(new_size_x, x + cov + 1); xp++) {
							for (sint16 yp = y; yp<min(new_size_y, y + cov + 1); yp++) {
								access_nocheck(xp, yp)->add_to_haltlist(h);
							}
						}
					}
				}
			}
		}
	}
	if (old_x < new_size_x) {
		for (sint16 y = max(0, old_y - cov); y<old_y; y++) {
			for (sint16 x = 0; x<old_x; x++) {
				const planquadrat_t* pl = access_nocheck(x, y);
				for (uint8 i = 0; i < pl->get_boden_count(); i++) {
					// update limits
					if (min_height > pl->get_boden_bei(i)->get_hoehe()) {
						min_height = pl->get_boden_bei(i)->get_hoehe();
					}
					else if (max_height < pl->get_boden_bei(i)->get_hoehe()) {
						max_height = pl->get_boden_bei(i)->get_hoehe();
					}
					// update halt
					halthandle_t h = pl->get_boden_bei(i)->get_halt();
					if (h.is_bound()) {
						for (sint16 xp = x; xp<min(new_size_x, x + cov + 1); xp++) {
							for (sint16 yp = max(0, y - cov); yp<min(new_size_y, y + cov + 1); yp++) {
								access_nocheck(xp, yp)->add_to_haltlist(h);
							}
						}
					}
				}
			}
		}
	}
	// After refreshing the haltlists for the map,
	// refresh the haltlist for all factories.
	// Don't try to be clever; we don't do map enlargements often.
	for(auto const fab : fab_list)
	{
		fab->get_building()->set_building_tiles();
		fab->recalc_nearby_halts();
	}
	clear_random_mode( MAP_CREATE_RANDOM );

	if ( old_x != 0 ) {
		if(is_display_init()) {
			display_show_pointer(true);
		}
		mute_sound(false);

		minimap_t::get_instance()->init();
		minimap_t::get_instance()->is_visible = minimap_was_visible;
		minimap_t::get_instance()->calc_map();
		minimap_t::get_instance()->set_display_mode( minimap_t::get_instance()->get_display_mode() );

		set_dirty();
		reset_timer();
	}
	// update main menu
	tool_t::update_toolbars();
}



karte_t::karte_t() :
	settings(env_t::default_settings),
	convoi_array(0),
	world_attractions(16),
	cities(0),
	speed_factors_are_set(false)
{
	reservation_buckets.resize(65535);
	destroying = false;
	world_generation = 0;
	step_depth = 0;

	// length of day and other time stuff
	ticks_per_world_month_shift = 20;
	ticks_per_world_month = (1LL << ticks_per_world_month_shift);
	last_step_ticks = 0;
	server_last_announce_time = 0;
	last_interaction = dr_time();
	step_mode = PAUSE_FLAG;
	time_multiplier = 16;
	next_step_time = last_step_time = 0;
	fix_ratio_frame_time = 200;
	idle_time = 0;
	network_frame_count = 0;
	sync_steps = 0;
	sync_steps_barrier = sync_steps;

	next_step_passenger = 0;
	next_step_mail = 0;
	transferring_cargoes = NULL;
#ifdef MULTI_THREAD
	cities_to_process = 0;
	private_car_cycle_claims_remaining = 0;
	private_car_cities_running = 0;
	private_car_cities_suspended = 0;
	private_car_step_outstanding = 0;
	terminating_threads = false;
#endif

	for(  uint i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		selected_tool[i] = tool_t::general_tool[TOOL_QUERY];
	}

	viewport = new viewport_t(this);

	set_dirty();

	// for new world just set load version to current savegame version
	load_version = loadsave_t::int_version( env_t::savegame_version_str, NULL );

	// standard prices
	goods_manager_t::set_multiplier( 1000, settings.get_meters_per_tile() );

	zeiger = 0;
	plan = 0;

	grid_hgts = 0;
	water_hgts = 0;
	road_occupancy = NULL;
	road_occ_blocks_x = 0;
	road_way_generation.store(1, std::memory_order_relaxed);
	schedule_counter = 0;
	nosave_warning = nosave = false;

	actual_industry_density = industry_density_proportion = 0;

	loaded_rotation = 0;
	path_explorer_data_in_save = true;
	last_year = 1930;
	last_month = 0;

	for(int i=0; i<MAX_PLAYER_COUNT ; i++) {
		players[i] = NULL;
		player_password_hash[i].clear();
	}

	// no distance to show at first ...
	show_distance = koord3d::invalid;
	scenario = NULL;

	map_counter = 0;

	msg = new message_t();
	second_hand_market = new second_hand_market_t();
	market_appetite = 100;
	market_year_index = 0;
	market_appetite_assessment_month = -1;
	for (uint8 i = 0; i < 5; i++)
	{
		market_failures[i] = 0;
		market_equity_raised[i] = 0;
	}
	cached_size.x = 0;
	cached_size.y = 0;

	base_pathing_counter = 0;

	citycar_speed_average = 50;
	for (uint8 g_class = 0; g_class < MAX_PASSENGER_CLASSES; g_class++)
	{
		citycar_speed_average_by_class[g_class] = 50;
		generic_road_time_per_tile_city[g_class] = UINT32_MAX_VALUE;
		generic_road_time_per_tile_intercity[g_class] = UINT32_MAX_VALUE;
	}

	city_road = NULL;

	// @author: jamespetts
	set_scale();

	// Added by : Knightly
	path_explorer_t::initialise(this);

	// generate ground textures once
	ground_desc_t::init_ground_textures(this);

	// set single instance
	world = this;

	for (uint32 i = 0; i <= noise_barrier_wt; i++)
	{
		sound_cooldown_timer[i] = 0;
	}

	parallel_operations = -1;

	const uint8 number_of_passenger_classes = goods_manager_t::passengers->get_number_of_classes();
	commuter_targets = new weighted_vector_tpl<gebaeude_t*>[number_of_passenger_classes];
	visitor_targets = new weighted_vector_tpl<gebaeude_t*>[number_of_passenger_classes];

#ifdef MULTI_THREAD
	passengers_and_mail_threads_working = false;
	convoy_threads_working = false;
	path_explorer_working = false;
	private_car_threads_working = false;
#endif
}

karte_t::~karte_t()
{
	is_sound = false;
	destroy();

	// not deleting the tools of this map ...
	delete viewport;
	delete msg;
	delete second_hand_market;
	second_hand_market = NULL;

	delete[] commuter_targets;
	delete[] visitor_targets;

	// unset single instance
	if (world == this) {
		world = NULL;
	}
}

void karte_t::set_scale()
{
	const uint16 scale_factor = get_settings().get_meters_per_tile();

	// Every descriptor above is derived from its stored base value, so the
	// descriptor scaling below is idempotent and may run on every world change.
	// Vehicles
	for(int i = road_wt; i <= air_wt; i++)
	{
		for(auto const info : vehicle_builder_t::get_info((waytype_t)i))
		{
			info->set_scale(scale_factor, get_settings().get_way_wear_power_factor_rail_type(), get_settings().get_way_wear_power_factor_road_type(), get_settings().get_standard_axle_load());
		}
	}

	// Ways
	stringhashtable_tpl <way_desc_t *, N_BAGS_LARGE> * ways = way_builder_t::get_all_ways();

	if(ways != NULL)
	{
		for(auto & info : *ways)
		{
			info.value->set_scale(scale_factor);
		}
	}

	// Tunnels
	stringhashtable_tpl <tunnel_desc_t *, N_BAGS_MEDIUM> * tunnels = tunnel_builder_t::get_all_tunnels();

	if(tunnels != NULL)
	{
		for(auto & info : *tunnels)
		{
			info.value->set_scale(scale_factor);
		}
	}

	// Bridges
	stringhashtable_tpl <bridge_desc_t *, N_BAGS_MEDIUM> * bridges = bridge_builder_t::get_all_bridges();

	if(bridges != NULL)
	{
		for(auto & info : *bridges)
		{
			info.value->set_scale(scale_factor);
		}
	}

	// Way objects
	for(auto & info : *wayobj_t::get_all_wayobjects())
	{
		info.value->set_scale(scale_factor);
	}

	// Piers
	pier_builder_t::set_scale(scale_factor);

	// Stations
	for(auto station : hausbauer_t::modifiable_station_buildings)
	{
		station->set_scale(scale_factor);
	}

	// Goods
	const uint16 goods_count = goods_manager_t::get_count();
	for(uint16 i = 0; i < goods_count; i ++)
	{
		goods_manager_t::get_modifiable_info(i)->set_scale(scale_factor);
	}

	// Industries
	for(auto & info : factory_builder_t::modifiable_table)
	{
		info.value->set_scale(scale_factor);
	}

	// Signs and signals
	roadsign_t::set_scale(scale_factor);

	// Settings
	settings.set_scale();

	// Cached speed factors need recalc
	speed_factors_are_set = false;
}



bool karte_t::is_plan_height_changeable(sint16 x, sint16 y) const
{
	const planquadrat_t *plan = access(x,y);
	bool ok = true;

	if(plan != NULL) {
		grund_t *gr = plan->get_kartenboden();

		ok = (gr->ist_natur() || gr->is_water())  &&  !gr->hat_wege()  &&  !gr->is_halt();

		for(  int i=0; ok  &&  i<gr->get_top(); i++  ) {
			const obj_t *obj = gr->obj_bei(i);
			assert(obj != NULL);
			ok =
				obj->get_typ() == obj_t::baum  ||
				obj->get_typ() == obj_t::zeiger  ||
				obj->get_typ() == obj_t::wolke  ||
				obj->get_typ() == obj_t::sync_wolke  ||
				obj->get_typ() == obj_t::async_wolke  ||
				obj->get_typ() == obj_t::groundobj;
		}
	}

	return ok;
}


// raise height in the hgt-array
void karte_t::raise_grid_to(sint16 x, sint16 y, sint8 h)
{
	if(is_within_grid_limits(x,y)) {
		const sint32 offset = x + y*(cached_grid_size.x+1);

		if(  grid_hgts[offset] < h  ) {
			grid_hgts[offset] = h;

			const sint8 hh = h - (ground_desc_t::double_grounds ? 2 : 1);

			// set new height of neighbor grid points
			raise_grid_to(x-1, y-1, hh);
			raise_grid_to(x  , y-1, hh);
			raise_grid_to(x+1, y-1, hh);
			raise_grid_to(x-1, y  , hh);
			raise_grid_to(x+1, y  , hh);
			raise_grid_to(x-1, y+1, hh);
			raise_grid_to(x  , y+1, hh);
			raise_grid_to(x+1, y+1, hh);
		}
	}
}


int karte_t::grid_raise(const player_t *player, koord k, bool allow_deep_water, const char*&err)
{
	int n = 0;

	if(is_within_grid_limits(k)) {

		const grund_t *gr = lookup_kartenboden_gridcoords(k);
		const slope_t::type corner_to_raise = get_corner_to_operate(k);

		const sint16 x = gr->get_pos().x;
		const sint16 y = gr->get_pos().y;
		const sint8 hgt = gr->get_hoehe(corner_to_raise);

		sint8 hsw, hse, hne, hnw;
		if(  !gr->is_water()  ) {
			const sint8 f = ground_desc_t::double_grounds ?  2 : 1;
			const sint8 o = ground_desc_t::double_grounds ?  1 : 0;

			hsw = hgt - o + scorner_sw( corner_to_raise ) * f;
			hse = hgt - o + scorner_se( corner_to_raise ) * f;
			hne = hgt - o + scorner_ne( corner_to_raise ) * f;
			hnw = hgt - o + scorner_nw( corner_to_raise ) * f;
		}
		else {
			hsw = hse = hne = hnw = hgt;
		}

		terraformer_t digger(terraformer_t::raise, this);
		digger.add_node(x, y, hsw, hse, hne, hnw);
		digger.generate_affected_tile_list();

		err = digger.can_raise_all(player, allow_deep_water);
		if (err) {
			return 0;
		}
		n = digger.apply();

		// force world full redraw, or background could be dirty.
		set_dirty();

		if (max_height < lookup_kartenboden_gridcoords(k)->get_hoehe()) {
			max_height = lookup_kartenboden_gridcoords(k)->get_hoehe();
		}
	}
	return (n+3)>>2;
}


void karte_t::lower_grid_to(sint16 x, sint16 y, sint8 h)
{
	if(is_within_grid_limits(x,y)) {
		const sint32 offset = x + y*(cached_grid_size.x+1);

		if(  grid_hgts[offset] > h  ) {
			grid_hgts[offset] = h;
			sint8 hh = h + 2;
			// set new height of neighbor grid points
			lower_grid_to(x-1, y-1, hh);
			lower_grid_to(x  , y-1, hh);
			lower_grid_to(x+1, y-1, hh);
			lower_grid_to(x-1, y  , hh);
			lower_grid_to(x+1, y  , hh);
			lower_grid_to(x-1, y+1, hh);
			lower_grid_to(x  , y+1, hh);
			lower_grid_to(x+1, y+1, hh);
		}
	}
}


int karte_t::grid_lower(const player_t *player, koord k, const char*&err)
{
	int n = 0;

	if(is_within_grid_limits(k)) {

		const grund_t *gr = lookup_kartenboden_gridcoords(k);
		const slope_t::type corner_to_lower = get_corner_to_operate(k);

		const sint16 x = gr->get_pos().x;
		const sint16 y = gr->get_pos().y;
		const sint8 hgt = gr->get_hoehe(corner_to_lower);

		const sint8 f = ground_desc_t::double_grounds ?  2 : 1;
		const sint8 o = ground_desc_t::double_grounds ?  1 : 0;
		const sint8 hsw = hgt + o - scorner_sw( corner_to_lower ) * f;
		const sint8 hse = hgt + o - scorner_se( corner_to_lower ) * f;
		const sint8 hne = hgt + o - scorner_ne( corner_to_lower ) * f;
		const sint8 hnw = hgt + o - scorner_nw( corner_to_lower ) * f;

		terraformer_t digger(terraformer_t::lower, this);
		digger.add_node(x, y, hsw, hse, hne, hnw);
		digger.generate_affected_tile_list();

		err = digger.can_lower_all(player, player->is_public_service());
		if (err) {
			return 0;
		}

		n = digger.apply();
		err = NULL;

		// force world full redraw, or background could be dirty.
		set_dirty();

		if(  min_height > min_hgt_nocheck( koord(x,y) )  ) {
			min_height = min_hgt_nocheck( koord(x,y) );
		}
	}
	return (n+3)>>2;
}


bool karte_t::can_flatten_tile(player_t *player, koord k, sint8 hgt, bool keep_water, bool make_underwater_hill)
{
	return flatten_tile(player, k, hgt, keep_water, make_underwater_hill, true /* just check */);
}


// make a flat level at this position
bool karte_t::flatten_tile(player_t *player, koord k, sint8 hgt, bool keep_water, bool make_underwater_hill, bool justcheck)
{
	int n = 0;
	bool ok = true;
	const grund_t *gr = lookup_kartenboden(k);
	const slope_t::type slope = gr->get_grund_hang();
	const sint8 old_hgt = make_underwater_hill  &&  gr->is_water() ? min_hgt(k) : gr->get_hoehe();
	const sint8 max_hgt = old_hgt + slope_t::max_diff(slope);
	if(  max_hgt > hgt  ) {

		terraformer_t digger(terraformer_t::lower, this);
		digger.add_node(k.x, k.y, hgt, hgt, hgt, hgt);
		digger.generate_affected_tile_list();

		ok = digger.can_lower_all(player, player ? player->is_public_service() : true) == NULL;

		if (ok  &&  !justcheck) {
			n += digger.apply();
		}
	}

	if(  ok  &&  old_hgt < hgt  ) {
		terraformer_t digger(terraformer_t::raise, this);
		digger.add_node(k.x, k.y, hgt, hgt, hgt, hgt);
		digger.generate_affected_tile_list();

		ok = digger.can_raise_all(player, keep_water) == NULL;

		if (ok  &&  !justcheck) {
			n += digger.apply();
		}
	}

	// was changed => pay for it
	if(n>0) {
		n = (n+3) / 4;
		player_t::book_construction_costs(player, n * settings.get_cost_alter_land(), k, ignore_wt);
	}
	return ok;
}


void karte_t::store_player_password_hash( uint8 player_nr, const pwd_hash_t& hash )
{
	player_password_hash[player_nr] = hash;
}


void karte_t::clear_player_password_hashes()
{
	for(int i=0; i<MAX_PLAYER_COUNT ; i++) {
		player_password_hash[i].clear();
		if (players[i]) {
			players[i]->check_unlock(player_password_hash[i]);
		}
	}
}


void karte_t::rdwr_player_password_hashes(loadsave_t *file)
{
	pwd_hash_t dummy;
	for(  int i=0;  i<PLAYER_UNOWNED; i++  ) {
		pwd_hash_t *p = players[i] ? &players[i]->access_password_hash() : &dummy;
		for(  uint8 j=0; j<20; j++) {
			file->rdwr_byte( (*p)[j] );
		}
	}
}


void karte_t::call_change_player_tool(uint8 cmd, uint8 player_nr, uint16 param, bool scripted_call)
{
	if (env_t::networkmode) {
		nwc_chg_player_t *nwc = new nwc_chg_player_t(sync_steps, map_counter, cmd, player_nr, param, scripted_call);

		network_send_server(nwc);
	}
	else {
		change_player_tool(cmd, player_nr, param, !get_public_player()->is_locked()  ||  scripted_call, true);
		// update the window
		ki_kontroll_t* playerwin = (ki_kontroll_t*)win_get_magic(magic_ki_kontroll_t);
		if (playerwin) {
			playerwin->update_data();
		}
	}
}


bool karte_t::change_player_tool(uint8 cmd, uint8 player_nr, uint16 param, bool public_player_unlocked, bool exec)
{
	switch(cmd) {
		case new_player: {
			// only public player can start AI
			if(  (param != player_t::HUMAN  &&  !public_player_unlocked)  ||  param >= player_t::MAX_AI  ) {
				return false;
			}
			// range check, player already existent?
			if(  player_nr >= PLAYER_UNOWNED  ||   get_player(player_nr)  ) {
				return false;
			}
			if(exec) {
				init_new_player( player_nr, (uint8) param, false );
				// activate/deactivate AI immediately
				player_t *player = get_player(player_nr);
				if (param != player_t::HUMAN  &&  player) {
					player->set_active(true);
					settings.set_player_active(player_nr, player->is_active());
				}
			}
			return true;
		}
		case toggle_player_active: {
			// range check, player existent?
			if (  player_nr <=1  ||  player_nr >= PLAYER_UNOWNED  ||   get_player(player_nr)==NULL ) {
				return false;
			}
			// only public player can (de)activate other players
			if ( !public_player_unlocked ) {
				return false;
			}
			if (exec) {
				player_t *player = get_player(player_nr);
				player->set_active(param != 0);
			}
			return true;
		}
		case toggle_freeplay: {
			// only public player can change freeplay mode
			if (!public_player_unlocked  ||  !settings.get_allow_player_change()) {
				return false;
			}
			if (exec) {
				settings.set_freeplay( !settings.is_freeplay() );
			}
			return true;
		}
		case delete_player: {
			// range check, player existent?
			if ( player_nr >= PLAYER_UNOWNED  ||   get_player(player_nr)==NULL ) {
				return false;
			}
			if (exec) {
				remove_player(player_nr);
			}
			return true;
		}
		// unknown command: delete
		default: ;
	}
	return false;
}


void karte_t::set_tool_api( tool_t *tool_in, player_t *player, bool& suspended)
{
	suspended = false;
	if(  get_random_mode()&LOAD_RANDOM  ) {
		dbg->warning("karte_t::set_tool_api", "Ignored tool %s during loading.", tool_in->get_name() );
		return;
	}
	bool needs_check = !tool_in->no_check();
	// check for scenario conditions
	if(  needs_check  &&  !scenario->is_tool_allowed(player, tool_in->get_id(), tool_in->get_waytype())  ) {
		return;
	}
	// check for password-protected players
	if(  (!tool_in->is_init_keeps_game_state()  ||  !tool_in->is_work_keeps_game_state())  &&  needs_check  &&
		 !(tool_in->get_id()==(TOOL_CHANGE_PLAYER|SIMPLE_TOOL)  ||  tool_in->get_id()==(TOOL_ADD_MESSAGE| GENERAL_TOOL))  &&
		 player  &&  player->is_locked()  ) {
		// player is currently password protected => request unlock first
		create_win(new password_frame_t(player), w_info, magic_pwd_t + player->get_player_nr() );
		return;
	}
	tool_in->flags |= (event_get_last_control_shift() ^ tool_t::control_invert);
	if(!env_t::networkmode  ||  tool_in->is_local_execution()  ||  tool_in->is_init_keeps_game_state()  ) {
		if (tool_in->is_init_keeps_game_state()) {
			local_set_tool(tool_in, player);
		}
		else {
			// queue tool for execution
			nwc_tool_t* nwc = new nwc_tool_t(player, tool_in, zeiger->get_pos(), 0, map_counter, true);
			command_queue_append(nwc);
			suspended = true;
		}
	}
	else {
		// queue tool for network
		nwc_tool_t *nwc = new nwc_tool_t(player, tool_in, zeiger->get_pos(), steps, map_counter, true);
		network_send_server(nwc);
		suspended = true;
	}
}



// set a new tool on our client, calls init
void karte_t::local_set_tool( tool_t *tool_in, player_t * player )
{
	tool_in->flags |= tool_t::WFL_LOCAL;

	if (get_scenario())
	{
		if (get_scenario()->is_scripted() && !get_scenario()->is_tool_allowed(player, tool_in->get_id())) {
			tool_in->flags = 0;
			return;
		}
	}
	// now call init
	bool init_result = tool_in->init(player);
	// for unsafe tools init() must return false
	assert(tool_in->is_init_keeps_game_state()  ||  !init_result);

	if (player  &&  init_result  &&  !tool_in->is_scripted()) {

		set_dirty();
		tool_t *sp_tool = selected_tool[player->get_player_nr()];
		if(tool_in != sp_tool) {

			// reinit same tool => do not play sound twice
			sound_play(SFX_SELECT,255,TOOL_SOUND);

			// only exit, if it is not the same tool again ...

			sp_tool->flags |= tool_t::WFL_LOCAL;
			sp_tool->exit(player);
			sp_tool->flags =0;
		}
		else {
			// init again, to interrupt dragging
			selected_tool[player->get_player_nr()]->init(active_player);
		}

		if(  player==active_player  ) {
			// reset pointer
			koord3d zpos = zeiger->get_pos();
			// remove marks
			zeiger->change_pos( koord3d::invalid );
			// set new cursor properties
			tool_in->init_cursor(zeiger);
			// .. and mark again (if the position is acceptable for the tool)
			if( tool_in->check_valid_pos(zpos.get_2d())) {
				zeiger->change_pos( zpos );
			}
			else {
				zeiger->change_pos( koord3d::invalid );
			}
		}
		selected_tool[player->get_player_nr()] = tool_in;
	}
	tool_in->flags = 0;
	toolbar_last_used_t::last_used_tools->append( tool_in, player );
}


sint8 karte_t::min_hgt_nocheck(const koord k) const
{
	// more optimised version of min_hgt code
	const sint8 * p = &grid_hgts[k.x + k.y*(sint32)(cached_grid_size.x+1)];

	const int h1 = *p;
	const int h2 = *(p+1);
	const int h3 = *(p+get_size().x+2);
	const int h4 = *(p+get_size().x+1);

	return min(min(h1,h2), min(h3,h4));
}


sint8 karte_t::max_hgt_nocheck(const koord k) const
{
	// more optimised version of max_hgt code
	const sint8 * p = &grid_hgts[k.x + k.y*(sint32)(cached_grid_size.x+1)];

	const int h1 = *p;
	const int h2 = *(p+1);
	const int h3 = *(p+get_size().x+2);
	const int h4 = *(p+get_size().x+1);

	return max(max(h1,h2), max(h3,h4));
}


sint8 karte_t::min_hgt(const koord k) const
{
	const sint8 h1 = lookup_hgt(k);
	const sint8 h2 = lookup_hgt(k+koord(1, 0));
	const sint8 h3 = lookup_hgt(k+koord(1, 1));
	const sint8 h4 = lookup_hgt(k+koord(0, 1));

	return min(min(h1,h2), min(h3,h4));
}


sint8 karte_t::max_hgt(const koord k) const
{
	const sint8 h1 = lookup_hgt(k);
	const sint8 h2 = lookup_hgt(k+koord(1, 0));
	const sint8 h3 = lookup_hgt(k+koord(1, 1));
	const sint8 h4 = lookup_hgt(k+koord(0, 1));

	return max(max(h1,h2), max(h3,h4));
}


planquadrat_t *rotate90_new_plan;
sint8 *rotate90_new_water;

void karte_t::rotate90_plans(sint16 x_min, sint16 x_max, sint16 y_min, sint16 y_max)
{
	const int LOOP_BLOCK = 64;
	if(  (loaded_rotation + settings.get_rotation()) & 1  ) {  // 1 || 3
		for(  int yy = y_min;  yy < y_max;  yy += LOOP_BLOCK  ) {
			for(  int xx = x_min;  xx < x_max;  xx += LOOP_BLOCK  ) {
				for(  int y = yy;  y < min(yy + LOOP_BLOCK, y_max);  y++  ) {
					for(  int x = xx;  x < min(xx + LOOP_BLOCK, x_max);  x++  ) {
						const int nr = x + (y * cached_grid_size.x);
						const int new_nr = (cached_size.y - y) + (x * cached_grid_size.y);
						// first rotate everything on the ground(s)
						for(  uint i = 0;  i < plan[nr].get_boden_count();  i++  ) {
							plan[nr].get_boden_bei(i)->rotate90();
						}
						// rotate climate transitions
						rotate_transitions( koord( x, y ) );
						// now: rotate all things on the map
						swap(rotate90_new_plan[new_nr], plan[nr]);
					}
				}
			}
		}
	}
	else {
		// first: rotate all things on the map
		for(  int xx = x_min;  xx < x_max;  xx += LOOP_BLOCK  ) {
			for(  int yy = y_min;  yy < y_max;  yy += LOOP_BLOCK  ) {
				for(  int x = xx;  x < min(xx + LOOP_BLOCK, x_max);  x++  ) {
					for(  int y=yy;  y < min(yy + LOOP_BLOCK, y_max);  y++  ) {
						// rotate climate transitions
						rotate_transitions( koord( x, y ) );
						const int nr = x + (y * cached_grid_size.x);
						const int new_nr = (cached_size.y - y) + (x * cached_grid_size.y);
						swap(rotate90_new_plan[new_nr], plan[nr]);
					}
				}
			}
		}
		// now rotate everything on the ground(s)
		for(  int xx = x_min;  xx < x_max;  xx += LOOP_BLOCK  ) {
			for(  int yy = y_min;  yy < y_max;  yy += LOOP_BLOCK  ) {
				for(  int x = xx;  x < min(xx + LOOP_BLOCK, x_max);  x++  ) {
					for(  int y = yy;  y < min(yy + LOOP_BLOCK, y_max);  y++  ) {
						const int new_nr = (cached_size.y - y) + (x * cached_grid_size.y);
						for(  uint i = 0;  i < rotate90_new_plan[new_nr].get_boden_count();  i++  ) {
							rotate90_new_plan[new_nr].get_boden_bei(i)->rotate90();
						}
					}
				}
			}
		}
	}

	// rotate water
	for(  int xx = 0;  xx < cached_grid_size.x;  xx += LOOP_BLOCK  ) {
		for(  int yy = y_min;  yy < y_max;  yy += LOOP_BLOCK  ) {
			for(  int x = xx;  x < min( xx + LOOP_BLOCK, cached_grid_size.x );  x++  ) {
				int nr = x + (yy * cached_grid_size.x);
				int new_nr = (cached_size.y - yy) + (x * cached_grid_size.y);
				for(  int y = yy;  y < min( yy + LOOP_BLOCK, y_max );  y++  ) {
					rotate90_new_water[new_nr] = water_hgts[nr];
					nr += cached_grid_size.x;
					new_nr--;
				}
			}
		}
	}
}


void karte_t::rotate90()
{
DBG_MESSAGE( "karte_t::rotate90()", "called" );
	// Wait for any threaded work
	await_all_threads();

	// assume we can save this rotation
	nosave_warning = nosave = false;

	//announce current target rotation
	settings.rotate90();

	// clear marked region
	zeiger->change_pos( koord3d::invalid );

	// preprocessing, detach stops from factories to prevent crash
	for(auto const s : haltestelle_t::get_alle_haltestellen())
	{
		s->release_factory_links();
	}

	// Rotate cities first so that the private car routes can be removed
	for(auto const i : cities)
	{
		i->rotate90(cached_size.y);
	}

	//rotate plans in parallel posix thread ...
	rotate90_new_plan = new planquadrat_t[cached_grid_size.y * cached_grid_size.x];
	rotate90_new_water = new sint8[cached_grid_size.y * cached_grid_size.x];

	world_xy_loop(&karte_t::rotate90_plans, 0);

	grund_t::finish_rotate90();

	delete [] plan;
	plan = rotate90_new_plan;
	delete [] water_hgts;
	water_hgts = rotate90_new_water;

	// rotate heightmap
	sint8 *new_hgts = new sint8[(cached_grid_size.x+1)*(cached_grid_size.y+1)];
	const int LOOP_BLOCK = 64;
	for(  int yy=0;  yy<=cached_grid_size.y;  yy+=LOOP_BLOCK  ) {
		for(  int xx=0;  xx<=cached_grid_size.x;  xx+=LOOP_BLOCK  ) {
			for(  int x=xx;  x<=min(xx+LOOP_BLOCK,cached_grid_size.x);  x++  ) {
				for(  int y=yy;  y<=min(yy+LOOP_BLOCK,cached_grid_size.y);  y++  ) {
					const int nr = x+(y*(cached_grid_size.x+1));
					const int new_nr = (cached_grid_size.y-y)+(x*(cached_grid_size.y+1));
					new_hgts[new_nr] = grid_hgts[nr];
				}
			}
		}
	}
	delete [] grid_hgts;
	grid_hgts = new_hgts;

	// rotate borders
	sint16 xw = cached_size.x;
	cached_size.x = cached_size.y;
	cached_size.y = xw;

	int wx = cached_grid_size.x;
	cached_grid_size.x = cached_grid_size.y;
	cached_grid_size.y = wx;

	rebuild_road_occupancy();
	bump_road_way_generation();

	//fixed order factory, halts, convois
	for(auto const f : fab_list)
	{
		f->rotate90(cached_size.x);
	}
	// after rotation of factories, rotate everything that holds freight: stations and convoys
	for(auto const s : haltestelle_t::get_alle_haltestellen())
	{
		s->rotate90(cached_size.x);
	}

#ifdef MULTI_THREAD
	const sint32 po = get_parallel_operations() + 2;
#else
	const sint32 po = 1;
#endif

	for (uint32 i = 0; i < po; i++)
	{
		vector_tpl<transferring_cargo_t>& tcarray = transferring_cargoes[i];
		for (size_t j = tcarray.get_count(); j-- > 0;)
		{
			transferring_cargo_t& tc = tcarray[j];
			if (tc.ware.menge > 0)
			{
				tc.ware.rotate90(cached_size.x);
			}
			else
			{
				// empty => remove
				tcarray.remove_at(j);
			}
		}
	}
	// Factories need their halt lists recalculated after the halts are rotated.  Yuck!
	for(auto const f : fab_list)
	{
		f->recalc_nearby_halts();
	}

	for (uint8 i = 0; i < goods_manager_t::passengers->get_number_of_classes(); i++)
	{
		for(auto const building : visitor_targets[i])
		{
			building->set_building_tiles();
		}

		for(auto const building : commuter_targets[i])
		{
			building->set_building_tiles();
		}
	}
	for(auto const building : passenger_origins)
	{
		building->set_building_tiles();
	}
	for(auto const building : mail_origins_and_targets)
	{
		building->set_building_tiles();
	}

	for(auto const i : convoi_array)
	{
		i->rotate90(cached_size.x);
	}

	for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		if(  players[i]  ) {
			players[i]->rotate90( cached_size.x );
			selected_tool[i]->rotate90(cached_size.x);
		}
	}

	// Recheck city tiles
	for(auto const i : cities)
	{
		i->check_city_tiles(false);
	}

	// rotate label texts
	for(auto &l : labels)
	{
		l.rotate90(cached_size.x);
	}

	// rotate view
	viewport->rotate90( cached_size.x );

	// rotate messages
	msg->rotate90( cached_size.x );

	// rotate view in dialog windows
	win_rotate90( cached_size.x );

	if( cached_grid_size.x != cached_grid_size.y ) {
		// the map must be reinit
		minimap_t::get_instance()->init();
	}

	//  rotate map search array
	factory_builder_t::new_world();

	// update minimap
	if(minimap_t::get_instance()->is_visible) {
		minimap_t::get_instance()->set_display_mode( minimap_t::get_instance()->get_display_mode() );
	}

	get_scenario()->rotate90( cached_size.x );

	// finally recalculate schedules for goods in transit ...
	// Modified by : Knightly
	path_explorer_t::refresh_all_categories(false);

	set_dirty();
}
// -------- Verwaltung von Fabriken -----------------------------


bool karte_t::add_fab(fabrik_t *fab)
{
//DBG_MESSAGE("karte_t::add_fab()","fab = %p",fab);
	assert(fab != NULL);
	//fab_list.insert( fab );
	fab_list.append(fab);
	goods_in_game.clear(); // Force rebuild of goods list
	return true;
}


// beware: must remove also links from stops and towns
bool karte_t::rem_fab(fabrik_t *fab)
{
	if(!fab_list.is_contained(fab))
	{
		return false;
	}
	else
	{
		fab_list.remove(fab);
	}

	// Force rebuild of goods list
	goods_in_game.clear();

	// now all the interwoven connections must be cleared
	// This is hairy; a cleaner method would be desirable --neroden
	vector_tpl<koord> tile_list;
	fab->get_tile_list(tile_list);
	for(auto const k : tile_list)
	{
		planquadrat_t* tile = access(k);
		if(tile)
		{
			// we need a copy, since the verbinde fabriken will modify the list
			const uint8 count = tile->get_haltlist_count();
			vector_tpl<nearby_halt_t> tmp_list;
			// Make it an appropriate size.
			tmp_list.resize(count);
			for(  uint8 i = 0;  i < count;  i++  ) {
				tmp_list.append( tile->get_haltlist()[i] );
			};
			for(  uint8 i = 0;  i < count;  i++  ) {
				// first remove all the tiles that do not connect
				// This will only remove if it is no longer connected
				tile->remove_from_haltlist( tmp_list[i].halt );
			}
		}
	}

	// OK, now stuff where we need not check every tile
	// Still double-check in case we were not on the map (which should not happen)
	koord pos = fab->get_pos().get_2d();
 	const planquadrat_t* tile = access(pos);
	if (tile) {

		// finally delete it
		delete fab;

		// recalculate factory position map
		factory_builder_t::new_world();
	}
	return true;
}

void karte_t::fab_init_contracts(){
	for(fabrik_t* fab : fab_list){
		fab->init_contracts();
	}
}

void karte_t::fab_remove_contracts(){
	for(fabrik_t* fab : fab_list){
		fab->remove_contracts();
	}
}

/*----------------------------------------------------------------------------------------------------------------------*/
/* same procedure for tourist attractions */


void karte_t::add_attraction(gebaeude_t *gb)
{
	assert(gb != NULL);
	world_attractions.append(gb, gb->get_adjusted_visitor_demand());
}


void karte_t::remove_attraction(gebaeude_t *gb)
{
	assert(gb != NULL);
	world_attractions.remove(gb);
	stadt_t* city = get_city(gb->get_pos().get_2d());
	if(!city)
	{
		remove_building_from_world_list(gb);
	}
}


// -------- Verwaltung von Staedten -----------------------------
// "look for next city" (Babelfish)

stadt_t *karte_t::find_nearest_city(const koord k, uint32 rank) const
{
	uint32 min_dist = 99999999;
	bool contains = false;
	stadt_t *best = NULL;	// within city limits
	rank = max(rank, 1);

	inthashtable_tpl<uint32, stadt_t*, N_BAGS_MEDIUM> distances;
	slist_tpl<uint32> ordered_distances;

	if(  is_within_limits(k)  ) {
		for(auto const s : cities)
		{
			if(  k.x >= s->get_linksoben().x  &&  k.y >= s->get_linksoben().y  &&  k.x < s->get_rechtsunten().x  &&  k.y < s->get_rechtsunten().y  ) {
				const uint32 dist = koord_distance( k, s->get_center() );
				if(  !contains  ) {
					// no city within limits => this is best
					best = s;
					min_dist = dist;
				}
				else if(  dist < min_dist  ) {
					best = s;
					min_dist = dist;
				}
				contains = true;
			}
			else if(  !contains  ) {
				// so far no cities found within its city limit
				const uint32 dist = koord_distance( k, s->get_center() );
				if(  dist < min_dist  ) {
					best = s;
					min_dist = dist;
					if (rank > 1)
					{
						distances.put(dist, s);
						ordered_distances.append(dist);
					}
				}
			}
		}
	}

	if (rank > 1)
	{
		for (uint32 i = 0; i < rank; i++)
		{
			ordered_distances.remove(min_dist);
			min_dist = UINT32_MAX_VALUE;
			for(auto distance : ordered_distances)
			{
				if (distance <= min_dist)
				{
					min_dist = distance;
				}
			}
		}
		return distances.get(min_dist);
	}
	return best;
}


stadt_t *karte_t::get_city(const koord pos) const
{
	stadt_t* city = NULL;

	if(is_within_limits(pos))
	{
		int city_count = 0;
		for(auto const c : cities) {
			if(c->is_within_city_limits(pos))
			{
				city_count++;
				if(city_count > 1)
				{
					// We have a city within a city. Make sure to return the *inner* city.
					if(city->is_within_city_limits(c->get_pos()))
					{
						// "c" is the inner city: c's town hall is within the city limits of "city".
						city = c;
					}
				}
				else
				{
					city = c;
				}
			}
		}
	}
	return city;
}

// -------- Verwaltung von synchronen Objekten ------------------

void karte_t::sync_list_t::add(sync_steppable *obj)
{
	//assert(!sync_step_running);
	list.append(obj);
}

bool karte_t::sync_list_t::contains(const sync_steppable *obj) const
{
	return list.is_contained(const_cast<sync_steppable *>(obj));
}


void karte_t::sync_list_t::remove(sync_steppable *obj)
{
	if(sync_step_running) {
		if (obj == currently_deleting) {
			return;
		}
		if (!list.is_contained(obj)) {
			// Removing a non-member is a no-op. A newly created object (for
			// example a convoy split off in a depot) can be destroyed during a
			// sync step before it was ever added to the list; that does not
			// invalidate the iteration.
			return;
		}
		assert(false);
	}
	else {
		// Remove all occurrences: add() does not deduplicate, so stale duplicates
		// must not accumulate (e.g. depot exits re-adding a convoy never removed on entry).
		while(list.remove(obj)) {}
	}
}

void karte_t::sync_list_t::clear()
{
	list.clear();
	currently_deleting = NULL;
	sync_step_running = false;
}

void karte_t::alloc_road_occupancy(sint16 x, sint16 y)
{
	delete [] road_occupancy;
	road_occupancy = NULL;
	road_occ_blocks_x = 0;
	if (x <= 0 || y <= 0)
	{
		return;
	}
	road_occ_blocks_x = ((uint32)x + 15u) >> 4;
	const uint32 blocks_y = ((uint32)y + 15u) >> 4;
	const size_t total_bytes = (size_t)road_occ_blocks_x * (size_t)blocks_y * 64u;
	road_occupancy = new uint8[total_bytes];
	MEMZERON(road_occupancy, total_bytes);
}


void karte_t::add_road_occupancy(koord k, uint8 count)
{
	if (count == 0
		|| road_occupancy == NULL
		|| (uint32)k.x >= (uint32)cached_grid_size.x
		|| (uint32)k.y >= (uint32)cached_grid_size.y)
	{
		return;
	}
	const uint32 bx = (uint32)k.x >> 4;
	const uint32 by = (uint32)k.y >> 4;
	const uint32 lx = (uint32)k.x & 15u;
	const uint32 ly = (uint32)k.y & 15u;
	const size_t byte_idx = (((size_t)by * road_occ_blocks_x + bx) << 6) | (ly << 2) | (lx >> 2);
	const uint32 shift = (lx & 3u) << 1;
	const uint8 cur = (road_occupancy[byte_idx] >> shift) & 3u;
	const uint8 next = (uint8)min(3u, (uint32)cur + (uint32)count);
	road_occupancy[byte_idx] = (uint8)((road_occupancy[byte_idx] & ~(3u << shift)) | (next << shift));
}


void karte_t::dec_road_occupancy(koord k)
{
	if (road_occupancy == NULL
		|| (uint32)k.x >= (uint32)cached_grid_size.x
		|| (uint32)k.y >= (uint32)cached_grid_size.y)
	{
		return;
	}
	const uint32 bx = (uint32)k.x >> 4;
	const uint32 by = (uint32)k.y >> 4;
	const uint32 lx = (uint32)k.x & 15u;
	const uint32 ly = (uint32)k.y & 15u;
	const size_t byte_idx = (((size_t)by * road_occ_blocks_x + bx) << 6) | (ly << 2) | (lx >> 2);
	const uint32 shift = (lx & 3u) << 1;
	const uint8 cur = (road_occupancy[byte_idx] >> shift) & 3u;
	if (cur == 0u)
	{
		return;
	}
	if (cur < 3u)
	{
		road_occupancy[byte_idx] = (uint8)((road_occupancy[byte_idx] & ~(3u << shift)) | ((cur - 1u) << shift));
		return;
	}
	recompute_road_occupancy(k);
}


void karte_t::recompute_road_occupancy(koord k, const grund_t *exclude_gr)
{
	if (road_occupancy == NULL
		|| plan == NULL
		|| (uint32)k.x >= (uint32)cached_grid_size.x
		|| (uint32)k.y >= (uint32)cached_grid_size.y)
	{
		return;
	}
	const planquadrat_t *const pl = access_nocheck(k);
	uint32 sum = 0;
	const uint8 gcount = pl->get_boden_count();
	for (uint8 i = 0; i < gcount; i++)
	{
		const grund_t *const gr = pl->get_boden_bei(i);
		if (gr != NULL && gr != exclude_gr)
		{
			sum += gr->get_road_user_count();
			if (sum >= 3u)
			{
				sum = 3u;
				break;
			}
		}
	}
	const uint32 bx = (uint32)k.x >> 4;
	const uint32 by = (uint32)k.y >> 4;
	const uint32 lx = (uint32)k.x & 15u;
	const uint32 ly = (uint32)k.y & 15u;
	const size_t byte_idx = (((size_t)by * road_occ_blocks_x + bx) << 6) | (ly << 2) | (lx >> 2);
	const uint32 shift = (lx & 3u) << 1;
	road_occupancy[byte_idx] = (uint8)((road_occupancy[byte_idx] & ~(3u << shift)) | (sum << shift));
}


void karte_t::rebuild_road_occupancy()
{
	alloc_road_occupancy(cached_grid_size.x, cached_grid_size.y);
	if (road_occupancy == NULL || plan == NULL)
	{
		return;
	}
	for (sint16 y = 0; y < cached_grid_size.y; y++)
	{
		for (sint16 x = 0; x < cached_grid_size.x; x++)
		{
			const planquadrat_t *const pl = access_nocheck(x, y);
			const uint8 gcount = pl->get_boden_count();
			uint32 sum = 0;
			for (uint8 i = 0; i < gcount; i++)
			{
				const grund_t *const gr = pl->get_boden_bei(i);
				if (gr != NULL)
				{
					sum += gr->get_road_user_count();
					if (sum >= 3u)
					{
						sum = 3u;
						break;
					}
				}
			}
			if (sum > 0u)
			{
				add_road_occupancy(koord(x, y), (uint8)sum);
			}
		}
	}
}


void karte_t::sync_list_t::sync_step(uint32 delta_t)
{
	sync_step_running = true;
	currently_deleting = NULL;

	for(uint32 i=0; i<list.get_count();i++) {
		if (i + 8 < list.get_count()) {
			// Prefetch the sync_steppable object 8 iterations ahead to hide
			// DRAM latency across the pointer-chased sync list. For
			// private_car_t (192 bytes), sync_steppable sits at offset +80
			// after vehicle_base_t, so three lines cover all hot fields:
			// [0..63] (vehicle_base_t), [64..127] (sync_steppable/road_user_t/
			// overtaker_t), and [128..191] (traffic_vehicle_t/private_car_t).
			const char *pf = reinterpret_cast<const char *>(list[i + 8]);
			SIM_PREFETCH_T0(pf - 80);
			SIM_PREFETCH_T0(pf - 16);
			SIM_PREFETCH_T0(pf + 48);
		}
		sync_steppable *ss = list[i];
		switch(ss->sync_step(delta_t)) {
			case SYNC_OK:
				break;
			case SYNC_DELETE:
				currently_deleting = ss;
				delete ss;
				currently_deleting = NULL;
				/* fall-through */
			case SYNC_REMOVE:
				ss = list.pop_back();
				if (i < list.get_count()) {
					list[i] = ss;
				}
		}
	}
	sync_step_running = false;
}


/*
 * this routine is called before an image is displayed
 * it moves vehicles and pedestrians
 * only time consuming thing are done in step()
 * everything else is done here
 */
void karte_t::sync_step(uint32 delta_t, bool do_sync_step, bool display )
{
	rands[0] = get_random_seed();
	rands[7] = 0;

	// If only one convoy speed is mismatched it should be possible to
	// identify the convoy involved.
	debug_sums[0] = 0; // Convoy speeds
	debug_sums[1] = 0; // Convoy sums multiplied by convoy id
	debug_sums[2] = 0; // "Einwhoner"
	debug_sums[3] = 0; // Number of buildings
	debug_sums[4] = 0; // (was: Number of threads; removed so peers with different local thread counts stay in sync)
	debug_sums[5] = 0; // Passengers/mail generated this step
	debug_sums[6] = 0; // Transferring cargoes before passenger generation
	debug_sums[7] = 0; // Transferring cargoes after passenger generation
	debug_sums[8] = 0; // Number of random first directions for cars following a route this sync_step
	debug_sums[9] = 0; // Number of random directions for cars without a route this sync_step

	set_random_mode( SYNC_STEP_RANDOM );
	if(do_sync_step) {
		// Only omitted when called to display a new frame during fast forward

		// just for progress
		if(  delta_t > 10000  ) {
			dbg->error( "karte_t::sync_step()", "delta_t (%u) too large, limiting to 10000", delta_t );
			delta_t = 10000;
		}
		ticks += delta_t;

		set_random_mode( INTERACTIVE_RANDOM );

		/* animations do not require exact sync
		 * foundations etc are added removed frequently during city growth
		 * => they are now in a hastable!
		 */
		sync_eyecandy.sync_step( delta_t );

		rands[2] = get_random_seed();

		/* pedestrians do not require exact sync and are added/removed frequently
		 * => they are now in a hastable!
		 */
		sync_way_eyecandy.sync_step( delta_t );

		rands[3] = get_random_seed();

		clear_random_mode( INTERACTIVE_RANDOM );

		sync.sync_step( delta_t );

		rands[4] = get_random_seed();

		ticker::update();
	}
	rands[5] = get_random_seed();

	if(display) {
		// only omitted in fast forward mode for the magic steps

		for(int x=0; x<MAX_PLAYER_COUNT-1; x++) {
			if(players[x]) {
				players[x]->age_messages(delta_t);
			}
		}

		// change view due to following a convoi?
		convoihandle_t follow_convoi = viewport->get_follow_convoi();
		if(follow_convoi.is_bound()  &&  follow_convoi->get_vehicle_count()>0) {
			vehicle_t const& v       = *follow_convoi->front();
			koord3d   const  new_pos = v.get_pos();
			if(new_pos!=koord3d::invalid) {
				const sint16 rw = get_tile_raster_width();
				int new_xoff = 0;
				int new_yoff = 0;
				v.get_screen_offset( new_xoff, new_yoff, get_tile_raster_width() );
				new_xoff -= tile_raster_scale_x(-v.get_xoff(), rw);
				new_yoff -= tile_raster_scale_y(-v.get_yoff(), rw) + tile_raster_scale_y(new_pos.z * TILE_HEIGHT_STEP, rw);
				viewport->change_world_position( new_pos.get_2d(), -new_xoff, -new_yoff );

				// auto underground to follow convois
				if( env_t::follow_convoi_underground ) {
					grund_t *gr = lookup_kartenboden( new_pos.get_2d() );
					bool redraw = false;
					if( new_pos.z < gr->get_hoehe() ) {
						redraw = (grund_t::underground_mode != grund_t::ugm_level) || (grund_t::underground_level != new_pos.z);
						grund_t::set_underground_mode( grund_t::ugm_level, new_pos.z );
					}
					else {
						redraw = grund_t::underground_mode != grund_t::ugm_none;
						grund_t::set_underground_mode( grund_t::ugm_none, 0 );
					}
					if(  redraw  ) {
						// recalc all images on map
						update_underground();
					}
				}
			}
		}

		// display new frame with water animation
		intr_refresh_display( false );
		update_frame_sleep_time();
	}

	rands[6] = get_random_seed();

	clear_random_mode( SYNC_STEP_RANDOM );

	eventmanager->check_events();
}


// does all the magic about frame timing
void karte_t::update_frame_sleep_time()
{
	// get average frame time
	uint32 last_ms = dr_time();
	last_frame_ms[last_frame_idx] = last_ms;
	last_frame_idx = (last_frame_idx+1) % 32;
	sint32 ms_diff = (sint32)( last_ms - last_frame_ms[last_frame_idx] );
	if(ms_diff > 0) {
		realFPS = (32000u*16) / ms_diff;
	}
	else {
		realFPS = env_t::fps*16;
		simloops = 60;
	}

	if(  step_mode&PAUSE_FLAG  ) {
		// not changing pauses
		next_step_time = dr_time() + 1000 / env_t::fps;
		idle_time = 100;
	}
	else if(  step_mode==FIX_RATIO) {
		simloops = realFPS/16;
	}
	else if(step_mode==NORMAL) {
		// calculate simloops
		uint16 last_step = (steps+31)%32;
		if(last_step_nr[last_step]>last_step_nr[steps%32]) {
			simloops = (10000*32l)/(last_step_nr[last_step]-last_step_nr[steps%32]);
		}
		// (de-)activate faster redraw
		env_t::simple_drawing = (env_t::simple_drawing_normal >= get_tile_raster_width());

		// calculate and activate fast redraw ..
		if(  realFPS > (env_t::fps*17/16)  ) {
			// decrease fast tile zoom by one
			if(  env_t::simple_drawing_normal > env_t::simple_drawing_default  ) {
				env_t::simple_drawing_normal --;
			}
		}
		else if(  realFPS < env_t::fps*16/2  ) {
			// activate simple redraw
			env_t::simple_drawing_normal = max( env_t::simple_drawing_normal, get_tile_raster_width()+1 );
		}
		else if(  realFPS < (env_t::fps*15)  )  {
			// increase fast tile redraw by one if below current tile size
			if(  env_t::simple_drawing_normal <= (get_tile_raster_width()*3)/2  ) {
				env_t::simple_drawing_normal ++;
			}
		}
		else if(  idle_time > 0  ) {
			// decrease fast tile zoom by one
			if(  env_t::simple_drawing_normal > env_t::simple_drawing_default  ) {
				env_t::simple_drawing_normal --;
			}
		}
		env_t::simple_drawing = (env_t::simple_drawing_normal >= get_tile_raster_width());

		// way too slow => try to increase time ...
		if(  last_ms-last_interaction > 100  ) {
			if(  last_ms-last_interaction > 500  ) {
				idle_time >>= 1;
				set_frame_time( 1+get_frame_time() );
				// more than 1s since last zoom => check if zoom out is a way to improve it
				if(  last_ms-last_interaction > 5000  &&  get_current_tile_raster_width() < 32  && realFPS <= 80  ) {
					zoom_factor_up();
					viewport->metrics_updated();
					set_dirty();
					last_interaction = last_ms-1000;
				}
			}
			else {
				increase_frame_time();
				increase_frame_time();
				increase_frame_time();
				increase_frame_time();
			}
		}
		else {
			// change frame spacing ... (pause will be changed by step() directly)
			if(realFPS>(env_t::fps*17)) {
				increase_frame_time();
			}
			else if(realFPS<env_t::fps*16) { //15 for deadband
				if(  1000u*16/get_frame_time() < 2*realFPS  ) {
					if(  realFPS < (env_t::fps*16/2)  ) {
						set_frame_time( get_frame_time()-1 );
						next_step_time = last_ms;
					}
					else {
						reduce_frame_time();
					}
				}
				else {
					// do not set time too short!
					set_frame_time( 500/max(1,realFPS)/16 );
					next_step_time = last_ms;
				}
			}
		}
	}
	else  {
		assert(step_mode == FAST_FORWARD);

		// try to get 10 fps or lower rate (if set)
		const uint32 frame_intervall = 1000/env_t::ff_fps;
		if(get_frame_time()>frame_intervall) {
			reduce_frame_time();
		}
		else {
			increase_frame_time();
		}
		// (de-)activate faster redraw
		env_t::simple_drawing = env_t::simple_drawing_fast_forward  ||  (env_t::simple_drawing_normal >= get_tile_raster_width());
	}
}


// add an amount to a subcategory
void karte_t::buche(sint64 const betrag, player_cost const type)
{
	assert(type < MAX_WORLD_COST);
	finance_history_year[0][type] += betrag;
	finance_history_month[0][type] += betrag;
	// to do: check for dependencies
}


inline sint32 get_population(stadt_t const* const c)
{
	return c->get_einwohner();
}


sint64 karte_t::get_total_equity_raised() const
{
	sint64 total = 0;
	for (uint8 i = 0; i < 5; i++)
	{
		total += market_equity_raised[i];
	}
	return total;
}


uint8 karte_t::get_peer_rating_input(player_t *exclude) const
{
	sint64 total = 0;
	uint8 count = 0;
	for (uint i = 0; i < MAX_PLAYER_COUNT; i++)
	{
		player_t *player = players[i];
		if (player == NULL || player == exclude || player->is_public_service())
		{
			continue;
		}
		const finance_t *finance = player->get_finance();
		if (finance->get_history_veh_year(TT_ALL, 1, ATV_REVENUE) <= 0)
		{
			continue;
		}
		total += finance->get_rating_return_input();
		count++;
	}
	if (count == 0)
	{
		return 100;
	}
	const sint64 average = (total * 100) / count;
	const sint64 own = exclude->get_finance()->get_rating_return_input();
	if (average <= 0 || own <= 0)
	{
		return 100;
	}
	sint64 relative = (own * 100) / average;
	if (relative > 100) { relative = 100; }
	return (uint8)relative;
}


void karte_t::update_market_appetite()
{
	if (last_month != 0)
	{
		return;
	}

	uint8 active_companies = 0;
	uint8 failures = 0;
	sint64 return_sum = 0;
	sint64 dividend_sum = 0;
	sint64 capital_sum = 0;
	for (uint i = 0; i < MAX_PLAYER_COUNT; i++)
	{
		player_t *player = players[i];
		if (player == NULL || player->is_public_service())
		{
			continue;
		}
		finance_t *finance = player->get_finance();
		const bool operating = finance->get_history_veh_year(TT_ALL, 1, ATV_REVENUE) > 0;
		if (!operating)
		{
			continue;
		}
		active_companies++;
		if (player->check_solvency() != player_t::solvent)
		{
			failures++;
		}
		return_sum += finance->get_rating_return_input();
		dividend_sum += finance->get_rating_dividend_input();
		capital_sum += finance->get_founders_stake() + finance->get_outside_equity();
	}

	market_failures[market_year_index] = failures;
	if (active_companies < settings.get_market_appetite_min_companies() || capital_sum <= 0)
	{
		// Too few companies for a stable market signal.
		return;
	}

	sint64 failure_count = 0;
	for (uint8 i = 0; i < 5; i++)
	{
		failure_count += market_failures[i];
	}
	const sint64 return_average = return_sum / active_companies;
	const sint64 dividend_average = dividend_sum / active_companies;
	const sint64 failure_rate = (failure_count * 100) / active_companies;
	const sint64 saturation = (get_total_equity_raised() * 100) / capital_sum;

	sint64 appetite = 100
		+ (settings.get_market_appetite_coefficient(0) * (return_average - 100)
			+ settings.get_market_appetite_coefficient(1) * (dividend_average - 50)
			- settings.get_market_appetite_coefficient(2) * failure_rate
			- settings.get_market_appetite_coefficient(3) * saturation) / 100;
	if (appetite < 0) { appetite = 0; }
	if (appetite > 200) { appetite = 200; }
	market_appetite = (uint8)appetite;
	market_appetite_assessment_month = current_month;
}


void karte_t::new_month()
{
	update_history();

	// advance history ...
	last_month_bev = finance_history_month[0][WORLD_CITIZENS];
	for(  int hist=0;  hist<karte_t::MAX_WORLD_COST;  hist++  ) {
		for( int y=MAX_WORLD_HISTORY_MONTHS-1; y>0;  y--  ) {
			finance_history_month[y][hist] = finance_history_month[y-1][hist];
		}
	}

	finance_history_month[0][WORLD_CITYCARS] = 0;

	current_month ++;
	last_month ++;
	if( last_month > 11 ) {
		last_month = 0;

		// The five-year equity rings advance with the calendar year.
		market_year_index = (market_year_index + 1) % 5;
		market_failures[market_year_index] = 0;
		market_equity_raised[market_year_index] = 0;

		if( current_month > DEFAULT_RETIRE_DATE * 12 ) {
			// switch off timeline after 2999, since everything retires
			settings.set_use_timeline(0);
			dbg->warning( "karte_t::new_month()", "Timeline disabled after the year 2999" );
		}
	}
	DBG_MESSAGE("karte_t::new_month()","Month (%d/%d) has started", (last_month%12)+1, last_month/12 );

	// this should be done before a map update, since the map may want an update of the way usage
//	DBG_MESSAGE("karte_t::new_month()","ways");
	for(auto const w : weg_t::get_alle_wege())
	{
		w->new_month();
	}

	// Update the maximum vehicle speed records to calibrate when passengers should not burden the journey time database.
	calc_max_vehicle_speeds();

	// recalc old settings (and maybe update the stops with the current values)
	minimap_t::get_instance()->new_month();

	INT_CHECK("simworld 3042");

	// Put players before convoys and depots so as to make sure that the "fixed maintenance" graph does not always show 0 for the current month
	// players
	for(uint i = 0; i < MAX_PLAYER_COUNT; i++)
	{
		if(players[i] != NULL)
		{
			// if returns false (inactive company) -> remove player
			if (!players[i]->new_month())
			{
				remove_player(i);
			}
		}
	}
	if (last_month == 0)
	{
		update_market_appetite();
	}

	// update the window
	ki_kontroll_t* playerwin = (ki_kontroll_t*)win_get_magic(magic_ki_kontroll_t);
	if(  playerwin  ) {
		playerwin->update_data();
	}

	// Liquidation listings lose value each month and disappear when their
	// liquidation period ends.
	if (second_hand_market != NULL)
	{
		second_hand_market->new_month();
	}

	INT_CHECK("simworld 3175");

//	DBG_MESSAGE("karte_t::new_month()","convois");
	// hsiegeln - call new month for convois
	for(auto const cnv : convoi_array)
	{
		cnv->new_month();
	}

	base_pathing_counter ++;

	INT_CHECK("simworld 3053");


//	DBG_MESSAGE("karte_t::new_month()","factories");
	uint32 total_electric_demand = 1;
	uint32 electric_productivity = 0;
	closed_factories_this_month.clear();
	should_close_factories_this_month.clear();
	uint32 closed_factories_count = 0;
	for (auto const fab : fab_list)
	{
		if(!closed_factories_this_month.is_contained(fab))
		{
			fab->new_month();
			// Check to see whether the factory has closed down - if so, the pointer will be dud.
			if(closed_factories_count == closed_factories_this_month.get_count())
			{
				if(fab->get_desc()->is_electricity_producer())
				{
					electric_productivity += fab->get_scaled_electric_demand();
				}
				else
				{
					total_electric_demand += fab->get_scaled_electric_demand();
				}
			}
			else
			{
				closed_factories_count = closed_factories_this_month.get_count();
			}
		}
	}

	for(auto const fab : closed_factories_this_month)
	{
		if(fab_list.is_contained(fab))
		{
			gebaeude_t* gb = fab->get_building();
			hausbauer_t::remove(get_public_player(), gb, false);
		}
	}

	if(should_close_factories_this_month.get_count()){
		for(uint32 i = 0; i < 16 && i < should_close_factories_this_month.get_count(); i++){
			fabrik_t* fab = pick_any_weighted(should_close_factories_this_month);
			if(fab_list.is_contained(fab)){
				gebaeude_t* gb = fab->get_building();
				hausbauer_t::remove(get_public_player(), gb, false);
			}
		}
	}

	// Check to see whether more factories need to be added
	// to replace ones that have closed.
	// @author: jamespetts

	if (settings.get_industry_density_proportion_override() > 0)
	{
		dbg->message("karte_t::new_month()", "Industry density proportion of %i being overriden with a value of %i", industry_density_proportion, settings.get_industry_density_proportion_override());
		industry_density_proportion = settings.get_industry_density_proportion_override();
	}
	else
	{
		if (industry_density_proportion == 0 && finance_history_month[0][WORLD_CITIZENS] > 0)
		{
			// Set the industry density proportion for the first time when the number of citizens is populated.
			industry_density_proportion = (uint32)(((sint64)actual_industry_density * 1000000ll) / finance_history_month[0][WORLD_CITIZENS]);
		}
	}
	const uint32 target_industry_density = get_target_industry_density();
	uint32 count = 0;
	DBG_MESSAGE("karte_t::new_month()", "Target industry density: %i, actual industry density: %i", target_industry_density, actual_industry_density);
	while(actual_industry_density < target_industry_density && count < 4)
	{
		// Only add up to four chains per month, and randomise (with a minimum of 8% distribution_weight to ensure that any industry deficiency is, on average, remedied in about a year).
		const uint32 percentage = max((uint32)(((uint64)(target_industry_density - actual_industry_density) * 100u) / target_industry_density), 8u);
		const uint32 distribution_weight = simrand(100u, "void karte_t::new_month()");
		if(distribution_weight < percentage)
		{
			if (!factory_builder_t::increase_industry_density(true, true, false, CONSUMER_ONLY)) { //first try to add consumers, if it fails then add new industry chain
				factory_builder_t::increase_industry_density(true, true, false, NEUTRAL);
			}
			int fill_missing_fails = 0;
			while (fill_missing_fails < 3) {
				if (!factory_builder_t::increase_industry_density(true, false, false, FILL_MISSING_ONLY)) {
					fill_missing_fails++;
				}
				else {
					fill_missing_fails = 0;
				}
			}
		}
		count++;
	}

	INT_CHECK("simworld 3105");

	// Check attractions' road connexions
	for(auto const i : world_attractions)
	{
		i->check_road_tiles(false);
	}


	//	DBG_MESSAGE("karte_t::new_month()","cities");
	cities.update_weights(get_population);
	for(auto const s : cities)
	{
		s->new_month();
		//INT_CHECK("simworld 3117");
		total_electric_demand += s->get_power_demand();
	}

	if(factory_builder_t::power_stations_available() && total_electric_demand && (((sint64)electric_productivity * 4000l) / total_electric_demand) < (sint64)get_settings().get_electric_promille())
	{
		// Add industries if there is a shortage of electricity - power stations will be built.
		// Also, check whether power stations are available, or else large quantities of other industries will
		// be built instead every month.
		factory_builder_t::increase_industry_density(true, true, true, NO_FORCE);
	}

	INT_CHECK("simworld 3130");

//	DBG_MESSAGE("karte_t::new_month()","halts");
	for(auto const s : haltestelle_t::get_alle_haltestellen())
	{
		s->new_month();
		INT_CHECK("simworld 1877");
	}

	INT_CHECK("simworld 2522");
	for(auto const iter : depot_t::get_depot_list())
	{
		iter->new_month();
	}

	scenario->new_month();

	// now switch year to get the right year for all timeline stuff ...
	if( last_month == 0 ) {
		new_year();
		INT_CHECK("simworld 1299");
	}

	way_builder_t::new_month();
	INT_CHECK("simworld 1299");

	hausbauer_t::new_month();
	INT_CHECK("simworld 1299");

	// Check whether downstream substations have become engulfed by
	// an expanding city.
	for(auto senke_iter : senke_t::senke_list)
	{
		// This will add a city if the city has engulfed the substation, and remove a city if
		// the city has been deleted or become smaller.
		senke_t* const substation = senke_iter;
		const planquadrat_t* tile = access(substation->get_pos().get_2d());
		stadt_t* const city = tile ? tile->get_city() : NULL;
		substation->set_city(city);
		if(city)
		{
			city->add_substation(substation);
		}
		else
		{
			// Check whether an industry has placed itself near the substation.
			substation->check_industry_connexion();
		}
	}

	recalc_average_speed(false);
	INT_CHECK("simworld 1921");

	// update toolbars (e.g. new waytypes)
	tool_t::update_toolbars();


	// no autosave in networkmode or when the new world dialogue is shown
	if( !env_t::networkmode && env_t::autosave>0 && last_month%env_t::autosave==0 && !win_get_magic(magic_welt_gui_t) ) {
		// Saving here, mid-frame, would lose this frame's remaining work when the game is
		// reloaded from the autosave (loading re-initialises the frame bookkeeping). The
		// save is therefore deferred to the end of karte_t::step(); the filename can be
		// derived there from last_month, which cannot change before the end of the frame.
		autosave_pending = true;
	}

	recalc_passenger_destination_weights();

	set_citycar_speed_average();
	calc_generic_road_time_per_tile_city();
	calc_generic_road_time_per_tile_intercity();
	calc_max_road_check_depth();

	pedestrian_t::check_timeline_pedestrians();

#ifdef DEBUG_MARCHETTI_CONSTANT
	passengers_generated_this_month = 0;
	total_journey_time_tolerance_this_month = 0;
	passengers_this_month_with_tolerance_of_over_10_hours = 0;
	passengers_this_month_with_tolerance_of_under_10_minutes = 0;
	passengers_this_month_with_tolerance_of_under_30_minutes = 0;
	passengers_this_month_with_tolerance_of_under_1_hour = 0;
	passengers_this_month_with_tolerance_of_under_3_hours = 0;

	passengers_travelled_this_month = 0;
	passengers_travelled_this_month_with_tolerance_of_under_10_minutes = 0;
	total_journey_times_this_month = 0;
#endif

#ifdef MULTI_THREAD
	await_path_explorer();
#endif

	// Added by : Knightly
	// Note		: This should be done after all lines and convoys have rolled their statistics
	path_explorer_t::refresh_all_categories(false);
}


void karte_t::new_year()
{
	last_year = current_month/12;

	// advance history ...
	for(  int hist=0;  hist<karte_t::MAX_WORLD_COST;  hist++  ) {
		for( int y=MAX_WORLD_HISTORY_YEARS-1; y>0;  y--  ) {
			finance_history_year[y][hist] = finance_history_year[y-1][hist];
		}
	}

	cbuffer_t buf;
	buf.printf( translator::translate("Year %i has started."), last_year );
	msg->add_message(buf,koord::invalid,message_t::general,SYSCOL_TEXT,skinverwaltung_t::neujahrsymbol->get_image_id(0));

	for(auto const cnv : convoi_array)
	{
		cnv->new_year();
	}

	for(int i=0; i<MAX_PLAYER_COUNT; i++) {
		if(  players[i] != NULL  ) {
			players[i]->new_year();
		}
	}

	for(weighted_vector_tpl<gebaeude_t *>::const_iterator a = world_attractions.begin(), end = world_attractions.end(); a != end; ++a)
	{
		if (!(*a)->get_stadt())
		{
			// Do not roll the city attractions as they have already been rolled, and this will overwrite previous year's passenger data
			(*a)->new_year();
		}
	}

	for(auto const fab : fab_list)
	{
		fab->get_building()->new_year();
	}

	finance_history_year[0][WORLD_CITYCARS] = 0;

	scenario->new_year();
}


// recalculated speed boni for different vehicles
// and takes care of all timeline stuff
// NOTE: Speed boni are virtually deprecated in Extended,
// retained for the present only for refund related matters.
void karte_t::recalc_average_speed(bool skip_messages)
{
	// retire/allocate vehicles
	private_car_t::build_timeline_list(this);

	//	DBG_MESSAGE("karte_t::recalc_average_speed()","");
	if(use_timeline())
	{
		if (!skip_messages)
		{
			for (int i = road_wt; i <= air_wt; i++)
			{
				const char* vehicle_type = NULL;
				switch (i) {
				case road_wt:
					vehicle_type = "road vehicle";
					break;
				case track_wt:
					vehicle_type = "rail car";
					break;
				case water_wt:
					vehicle_type = "water vehicle";
					break;
				case monorail_wt:
					vehicle_type = "monorail vehicle";
					break;
				case tram_wt:
					vehicle_type = "street car";
					break;
				case air_wt:
					vehicle_type = "airplane";
					break;
				case maglev_wt:
					vehicle_type = "maglev vehicle";
					break;
				case narrowgauge_wt:
					vehicle_type = "narrowgauge vehicle";
					break;
				default:
					// this is not a valid waytype
					continue;
				}
				vehicle_type = translator::translate(vehicle_type);

				for(auto const info : vehicle_builder_t::get_info((waytype_t)i))
				{
					const uint16 intro_month = info->get_intro_year_month();
					if (intro_month == current_month)
					{
						if (info->is_available_only_as_upgrade())
						{
							cbuffer_t buf;
							buf.printf(translator::translate("Upgrade to %s now available:\n%s\n"), vehicle_type, translator::translate(info->get_name()));
							msg->add_message(buf, koord::invalid, message_t::new_vehicle, NEW_VEHICLE, info->get_base_image());
						}
						else
						{
							cbuffer_t buf;
							buf.printf(translator::translate("New %s now available:\n%s\n"), vehicle_type, translator::translate(info->get_name()));
							msg->add_message(buf, koord::invalid, message_t::new_vehicle, NEW_VEHICLE, info->get_base_image());
						}
					}

					const uint16 retire_month = info->get_retire_year_month();
					if (retire_month == current_month)
					{
						cbuffer_t buf;
						buf.printf(translator::translate("Production of %s has been stopped:\n%s\n"), vehicle_type, translator::translate(info->get_name()));
						msg->add_message(buf, koord::invalid, message_t::new_vehicle, NEW_VEHICLE, info->get_base_image());
					}

					const uint16 obsolete_month = info->get_obsolete_year_month();
					if (obsolete_month == current_month)
					{
						cbuffer_t buf;
						buf.printf(translator::translate("The following %s has become obsolete:\n%s\n"), vehicle_type, translator::translate(info->get_name()));
						msg->add_message(buf, koord::invalid, message_t::new_vehicle, SYSCOL_OBSOLETE, info->get_base_image());
					}
				}
			}
		}

		// city road (try to use always a timeline)
		if (way_desc_t const* city_road_test = settings.get_city_road_type(current_month) ) {
			city_road = city_road_test;
		}
		else {
			DBG_MESSAGE("karte_t::new_month()","Month %d has started", last_month);
			city_road = way_builder_t::weg_search(road_wt, settings.get_town_road_speed_limit(), get_timeline_year_month(), type_flat);
		}
	}
	else {
		// defaults
		if (way_desc_t const* city_road_test = settings.get_city_road_type(0)) {
			city_road = city_road_test;
		}
		else {
			DBG_MESSAGE("karte_t::new_month()", "No optimal city road was found with timeline setting is off");
			city_road = way_builder_t::weg_search(road_wt, settings.get_town_road_speed_limit(), 0, 5, type_flat, 0);
		}
	}
}


void karte_t::set_schedule_counter()
{
#ifndef MULTI_THREAD
	// do not call this from gui when playing in network mode!
	//  The below gives spurious assertion failures when multi-threaded.
	assert( (get_random_mode() & INTERACTIVE_RANDOM) == 0  );
#endif

	schedule_counter++;
}

void karte_t::pause_step()
{
	// Check the private car routes. In multi-threaded mode, this can be running in the background whilst a number of other steps are processed.
	// This is computationally intensive, but intermittently. The computational intensity increases exponentially with the size of the map.
	const sint32 parallel_operations = get_parallel_operations();

#ifdef MULTI_THREAD
		// Same discipline as karte_t::step: the workers read cities_to_process and
		// pop cities_awaiting_private_car_route_check under private_car_route_mutex.
		// refresh_private_car_routes() suspends the workers itself, so it must be
		// called with the mutex NOT held.
		int error = pthread_mutex_lock(&private_car_route_mutex);
		assert(error == 0);
		const bool refresh_needed = !private_car_route_check_complete && cities_awaiting_private_car_route_check.empty();
		error = pthread_mutex_unlock(&private_car_route_mutex);
		assert(error == 0);
		if (refresh_needed)
#else
		if (!private_car_route_check_complete && cities_awaiting_private_car_route_check.empty())
#endif
	{
		refresh_private_car_routes();
		dbg->message("karte_t::pause_step", "Refreshed private car routes");
		private_car_route_check_complete = true;
	}

	if (!private_car_route_check_complete)
	{
#ifdef MULTI_THREAD
		// This cannot be started at the end of the step, as we will not know at that point whether we need to call this at all.
		// Same publish rule as in karte_t::step, except that a paused background
		// server has no clients in lockstep and so may process multiple cities
		// per step even in network mode. cities_to_process counts
		// published-but-unfinished cities (including ones parked mid-search).
		error = pthread_mutex_lock(&private_car_route_mutex);
		assert(error == 0);
		if (cities_to_process < parallel_operations - 1)
		{
			const sint32 additional_cities = min((sint32)cities_awaiting_private_car_route_check.get_count(), parallel_operations - 1 - cities_to_process);
			cities_to_process += additional_cities;
			private_car_cycle_claims_remaining += additional_cities;
		}
		error = pthread_mutex_unlock(&private_car_route_mutex);
		assert(error == 0);
		(void)error;
		start_private_car_threads();
#else
		const sint32 cities_to_process = env_t::networkmode ? 1 : min(cities_awaiting_private_car_route_check.get_count(), parallel_operations - 1);
		for (sint32 j = 0; j < cities_to_process; j++)
		{
			stadt_t* city = cities_awaiting_private_car_route_check.remove_first();
			city->check_all_private_car_routes();
		}
#endif
	}

#ifdef MULTI_THREAD_PATH_EXPLORER
	// Stop the path explorer before we use its results.
	await_path_explorer();
#else
	// Knightly : calling global path explorer
	path_explorer_t::step();
#endif

#ifdef MULTI_THREAD
	await_private_car_threads();
#endif

	// As in karte_t::step: merge newly recorded identical destination lists while
	// the workers are parked.
	weg_t::private_car_route_map::merge_duplicate_destination_lists();

	weg_t::apply_travel_time_updates();

#ifdef MULTI_THREAD_PATH_EXPLORER
	// Start the path explorer ready for the next step. This can be very
	// computationally intensive, but intermittently so.
	start_path_explorer();
#endif
}

// Semantic hash of all private car route data, independent of the internal
// route-map representation (idx/link_mode ordering). This is the determinism
// oracle used by the smoke test harness and the network join-sync test: two
// independent runs must produce identical values for identical state, and a
// divergence localises the first semantically divergent step. It exists because
// the route maps' storage layout is allocated during multi-threaded worker
// windows, so savegames of semantically identical runs are not byte-comparable.
// route_map_mtx is held so that no worker can be mid-backtrace-write during the
// read.
static uint32 private_car_route_semantic_hash()
{
	weg_t::private_car_route_map::route_map_lock();
	uint32 route_hash = 2166136261u; // FNV-1a offset basis
	for (uint8 elem = 0; elem < 2; elem++) {
		for (weg_t* w : weg_t::get_alle_wege()) {
			if (w->get_waytype() != road_wt) continue;
			for (uint8 d = 0; d < 5; d++) {
				const weg_t::private_car_route_map& m = w->private_car_routes[elem][d];
				const uint32 n = m.get_count();
				route_hash = (route_hash ^ n) * 16777619u;
				for (uint32 k = 0; k < n; k++) {
					const koord kk = m.get_by_index(k);
					route_hash = (route_hash ^ (((uint32)(uint16)kk.x << 16) | (uint16)kk.y)) * 16777619u;
				}
			}
		}
	}
	weg_t::private_car_route_map::route_map_unlock();
	return route_hash;
}

void karte_t::step()
{
	const uint32 generation = world_generation;
	++step_depth;

	// A map replacement during this step (new map, load or destroy) invalidates
	// the lists this step walks. Abandon the rest of the step rather than use
	// the replacement map's state. The generation is checked at points where no
	// worker thread is between start and await.
	auto abort_if_world_changed = [this, generation]() -> bool
	{
		if (generation == world_generation)
		{
			return false;
		}
		DBG_DEBUG4("karte_t::step", "map replaced during the step; abandoning the rest of the step");
		--step_depth;
		return true;
	};

	rands[8] = get_random_seed();
	DBG_DEBUG4("karte_t::step", "start step");
	uint32 time = dr_time();

#ifdef MULTI_THREAD_CONVOYS
	// Finish the threaded part of the convoys' steps FIRST: this is mainly route searches.
	// The workers read the map (tile object lists) and convoy state; everything after this
	// point in the step mutates that data (starting with new_month, which rewrites convoy
	// statistics and can even liquidate convoys), so the workers must be parked before any
	// of it runs.
	await_convoy_threads();
#endif

#ifdef MULTI_THREAD_PATH_EXPLORER
	// Park the path explorer before new_month: new_month's factory intransit gating
	// (fabrik_t::calc_max_intransit_percentages) reads the explorer's live progress
	// state (current_compartment_category, compartment path availability), which the
	// explorer thread is still mutating. Reading it mid-run both raced (TSan) and made
	// the gate result dependent on thread scheduling - a desync vector, because the
	// result feeds saved factory state (max_transit). After this await, the explorer
	// state reflects exactly the previous step's network-negotiated work quantum,
	// identical on all peers. The await below (before the results are otherwise used)
	// then becomes a no-op.
	await_path_explorer();
#endif

	// calculate delta_t before handling overflow in ticks
	const sint32 delta_t = (sint32)(ticks-last_step_ticks);

	// first: check for new month
	if(ticks > next_month_ticks) {

		// Even though these are signed 64-bit ints,
		// check for overflow anyway: it's good practice.
		if(  next_month_ticks > next_month_ticks+karte_t::ticks_per_world_month  ) {
			// avoid overflow here ...
			dbg->warning("karte_t::step()", "Ticks were overflowing => reset");
			ticks = ticks.load() % karte_t::ticks_per_world_month;
			next_month_ticks %= karte_t::ticks_per_world_month;
		}

		next_month_ticks += karte_t::ticks_per_world_month;

		DBG_DEBUG4("karte_t::step", "calling new_month");
		new_month();
	}
	rands[9] = get_random_seed();
	if (abort_if_world_changed())
	{
		return;
	}

	DBG_DEBUG4("karte_t::step", "time calculations");
	if(  step_mode==NORMAL  ) {
		/* Try to maintain a decent pause, with a step every 170-250 ms (~5,5 simloops/s)
		 * Also avoid too large or negative steps
		 */

		// needs plausibility check?!?
		if(delta_t>10000  || delta_t<0) {
			dbg->error( "karte_t::step()", "delta_t (%u) out of bounds!", delta_t );
			last_step_ticks = ticks;
			next_step_time = time+10;
			--step_depth;
			return;
		}
		idle_time = 0;
		last_step_nr[steps%32] = ticks;
		next_step_time = time+(3200/get_time_multiplier());
	}
	else if(  step_mode==FAST_FORWARD  ) {
		// fast forward first: get average simloops (i.e. calculate acceleration)
		last_step_nr[steps%32] = time;
		int last_5_simloops = simloops;
		if(  last_step_nr[(steps+32-5)%32] < last_step_nr[steps%32]  ) {
			// since 5 steps=1s
			last_5_simloops = (1000) / (last_step_nr[steps%32]-last_step_nr[(steps+32-5)%32]);
		}
		if(  last_step_nr[(steps+1)%32] < last_step_nr[steps%32]  ) {
			simloops = (10000*32) / (last_step_nr[steps%32]-last_step_nr[(steps+1)%32]);
		}
		// now try to approach the target speed
		if(last_5_simloops<env_t::max_acceleration) {
			if(idle_time>0) {
				idle_time --;
			}
		}
		else if(simloops>8u*env_t::max_acceleration) {
			if(idle_time + 10u < get_frame_time()) {
				idle_time ++;
			}
		}
		// cap it ...
		if( idle_time + 10u >= get_frame_time()) {
			idle_time = get_frame_time()-10;
		}
		next_step_time = time+idle_time;
	}
	else {
		// network mode
	}
	// now do the step ...
	last_step_ticks = ticks;
	steps ++;

	// to make sure the tick counter will be updated
	INT_CHECK("karte_t::step");

	/** THREADING CAN START HERE **/

	// check for pending seasons change
	// This is not very computationally intensive.
	// NOTE: this loop must run BEFORE start_private_car_threads() below: it
	// recalculates tile images (and may delete objects), which the private-car
	// (and any other) workers must not observe mid-mutation.
	const bool season_change = pending_season_change > 0;
	const bool snowline_change = pending_snowline_change > 0;
	if(  season_change  ||  snowline_change  ) {
		DBG_DEBUG4("karte_t::step", "pending_season_change");
		// process
		const uint32 end_count = min( cached_grid_size.x * cached_grid_size.y,  tile_counter + max( 16384, cached_grid_size.x * cached_grid_size.y / 16 ) );
		while(  tile_counter < end_count  ) {
			plan[tile_counter].check_season_snowline( season_change, snowline_change );
			tile_counter++;
			if(  (tile_counter & 0x3FF) == 0  ) {
				INT_CHECK("karte_t::step 1");
			}
		}

		if(  tile_counter >= (uint32)cached_grid_size.x * (uint32)cached_grid_size.y  ) {
			if(  season_change ) {
				pending_season_change--;
			}
			if(  snowline_change ) {
				pending_snowline_change--;
			}
			tile_counter = 0;
		}
	}

	rands[10] = get_random_seed();

	// Check the private car routes. In multi-threaded mode, this can be running in the background whilst a number of other steps are processed.
	// This is computationally intensive, but intermittently. The computational intensity increases exponentially with the size of the map.
	//const uint32 check_frequency = max(cities.get_count() / 6, 1);
	//const bool check_city_routes = (steps % check_frequency) == 0;
	const bool check_city_routes = true;
	if (check_city_routes)
	{
		const sint32 parallel_operations = get_parallel_operations();

#ifdef MULTI_THREAD
		// The private-car workers read cities_to_process and pop
		// cities_awaiting_private_car_route_check under private_car_route_mutex,
		// so the main thread's accesses of both here must take the same mutex.
		// refresh_private_car_routes() itself suspends the workers (which needs
		// the mutex), so it must be called with the mutex NOT held.
		int error = pthread_mutex_lock(&private_car_route_mutex);
		assert(error == 0);
		const bool refresh_needed = cities_awaiting_private_car_route_check.empty() && cities_to_process <= 0;
		error = pthread_mutex_unlock(&private_car_route_mutex);
		assert(error == 0);
		if (refresh_needed)
#else
		if (cities_awaiting_private_car_route_check.empty() && cities_to_process <= 0)
#endif
		{
			refresh_private_car_routes();
			dbg->message("karte_t::step", "Refreshed private car routes");
		}

#ifdef MULTI_THREAD
		// This cannot be started at the end of the step, as we will not know at that point whether we need to call this at all.
		// There can be many mutex clashes with this; however, processing only one city at a time can make it take an unfeasible amount of time to refresh all routes.

		// Multi-city processing is network safe: recording into the route maps
		// (weg_t::private_car_route_map) is now order-independent (per-slot set
		// unions with copy-on-write of shared lists), and identical destination
		// lists are merged single-threaded at a fixed point after the workers are
		// awaited (merge_duplicate_destination_lists). cities_to_process counts
		// published-but-unfinished cities (including ones parked mid-search), so a
		// long search occupying its slot blocks new publishes until it completes.
		error = pthread_mutex_lock(&private_car_route_mutex);
		assert(error == 0);
		const sint32 max_cities_per_step = parallel_operations - 1;
		if (cities_to_process < max_cities_per_step)
		{
			const sint32 additional_cities = min((sint32)cities_awaiting_private_car_route_check.get_count(), max_cities_per_step - cities_to_process);
			cities_to_process += additional_cities;
			private_car_cycle_claims_remaining += additional_cities;
		}
		// Logged once per session so that test runs can prove that multi-city
		// concurrency was actually exercised in network mode (otherwise a
		// determinism pass would not cover it).
		static bool multi_city_logged = false;
		if (!multi_city_logged && env_t::networkmode && cities_to_process > 1)
		{
			multi_city_logged = true;
			dbg->warning("karte_t::step", "Multi-city private car route checking engaged in network mode (%d cities this step)", cities_to_process);
		}
		error = pthread_mutex_unlock(&private_car_route_mutex);
		assert(error == 0);
		(void)error;
		start_private_car_threads();
#else
		const sint32 cities_to_process = min(cities_awaiting_private_car_route_check.get_count(), env_t::networkmode ? 1 : parallel_operations - 1);

		for (sint32 j = 0; j < cities_to_process; j++)
		{
			stadt_t* city = cities_awaiting_private_car_route_check.remove_first();
			city->check_all_private_car_routes();
		}
#endif
	}

	rands[11] = get_random_seed();

	// to make sure the tick counter will be updated
	INT_CHECK("karte_t::step 1");

#ifdef MULTI_THREAD_PATH_EXPLORER
	// Stop the path explorer before we use its results.
	// (No-op: the explorer was already parked at the head of this step, before
	// new_month; kept as a safeguard should the step-head await move.)
	await_path_explorer();
#else
	// Knightly : calling global path explorer
	path_explorer_t::step();
#endif
	rands[12] = get_random_seed();

	INT_CHECK("karte_t::step 2");

	// The convoy route-finding workers were already awaited at the top of this
	// step (they must be parked before new_month and before any map mutation).
#ifndef MULTI_THREAD_CONVOYS
	for (uint32 i = convoi_array.get_count(); i-- != 0;)
	{
		if (abort_if_world_changed())
		{
			return;
		}
		if (i >= convoi_array.get_count())
		{
			break;
		}
		convoihandle_t cnv = convoi_array[i];
		cnv->threaded_step();
	}
#endif

	rands[13] = get_random_seed();

	// The more computationally intensive parts of this have been extracted and made multi-threaded.
	DBG_DEBUG4("karte_t::step 4", "step %d convois", convoi_array.get_count());
	// since convois will be deleted during stepping, we need to step backwards
	for (uint32 i = convoi_array.get_count(); i-- != 0;) {
		if (abort_if_world_changed())
		{
			return;
		}
		if (i >= convoi_array.get_count())
		{
			// The convoy list was cleared during this step (the map was replaced
			// or reset); do not index the replacement list with an index from the
			// old map.
			break;
		}
		convoihandle_t cnv = convoi_array[i];
		cnv->step();
		if((i&7)==0) {
			INT_CHECK("karte_t::step 3");
		}
	}

	rands[14] = get_random_seed();
	if (abort_if_world_changed())
	{
		return;
	}

	INT_CHECK("karte_t::step 3a");

	// NOTE: Original position of the start of multi-threaded convoy stepping

	// now step all towns
	// This is not very computationally intensive at present, but might become more so when town growth is reworked.
	// Processing private car routes is, however, quite computationally intensive, so only do one town per step.
	// This probably cannot usefully be multi-threaded as all instances would need to access the same road data.
	DBG_DEBUG4("karte_t::step 6", "step cities");

#define CONCURRENT_ROUTE_PROCESSING
#ifndef CONCURRENT_ROUTE_PROCESSING
	uint32 step_cities_count = 0;
#endif
	// NOTE: the city stepping loop runs AFTER await_private_car_threads() below:
	// city growth (building/road construction) mutates the map and must not
	// overlap the private-car workers' route-search window.

	rands[15] = get_random_seed();

	INT_CHECK("karte_t::step 3b");

#ifdef MULTI_THREAD
	// The placement of this method call must be before any code that in any way relies on the private car routes between cities, most especially the mail and passenger generation (step_passengers_and_mail(delta_t)).
	if (check_city_routes)
	{
		await_private_car_threads();
	}
#endif

	// Share newly recorded private car destination lists that are identical, so that
	// memory use stays near its steady-state level throughout the refresh cycle.
	// This runs here, after the workers are awaited and before anything else touches
	// the map, so that the merge sees a quiescent, deterministic state on every peer.
	weg_t::private_car_route_map::merge_duplicate_destination_lists();

	weg_t::apply_travel_time_updates();

	// Guarded by the log level so that -debug 1 runs (e.g. the profiling suite) do
	// not spend main-thread time computing a hash whose output would be suppressed
	// anyway.
	if (env_t::verbose_debug >= log_t::LEVEL_WARN)
	{
		dbg->warning("karte_t::step", "Private car route hash step %u: %08x", steps, private_car_route_semantic_hash());
	}

	// Cities step here, after the private-car workers have been awaited (see the
	// note above), so that growth cannot race the route searches.
	FOR(weighted_vector_tpl<stadt_t*>, const i, cities)
	{
		i->step(delta_t);
	}

	rands[16] = get_random_seed();
	if (abort_if_world_changed())
	{
		return;
	}

	INT_CHECK("karte_t::step 3c");

	rands[24] = 0;
	rands[25] = 0;
	rands[26] = 0;
	rands[27] = 0;
	rands[28] = 0;
	rands[29] = 0;
	rands[30] = 0;
	rands[31] = 0;
	rands[23] = 0;

	sint32 po;
#ifdef MULTI_THREAD
	po = get_parallel_operations() + 2;
#else
	po = 1;
#endif

	// This is quite computationally intensive, but not as much as the path explorer. It can be more or less than the convoys, depending on the map.
	// Multi-threading the passenger and mail generation is currently not working well as dividing the number of passengers/mail to be generated per
	//step by the number of parallel operations introduces significant rounding errors.
#ifdef MULTI_THREAD_PASSENGER_GENERATION

#ifdef FORBID_MULTI_THREAD_PASSENGER_GENERATION_IN_NETWORK_MODE
	if (!env_t::networkmode)
	{
#endif
		// Start the passenger and mail generation.
		sint32 dt = delta_t;
		if (dt > world->ticks_per_world_month)
		{
			dt = 1;
		}
		next_step_passenger += dt;
		next_step_mail += dt;

		if (!speed_factors_are_set)
		{
			set_speed_factors();
			speed_factors_are_set = true;
		}

		INT_CHECK("karte_t::step 3d");

		for (uint32 i = 0; i < po; i++)
		{
			debug_sums[6] += transferring_cargoes[i].get_count();
		}

		if (abort_if_world_changed())
		{
			return;
		}

		start_passengers_and_mail_threads();

#ifdef FORBID_MULTI_THREAD_PASSENGER_GENERATION_IN_NETWORK_MODE
	}
	else
	{
		step_passengers_and_mail(delta_t);
	}
#endif
#else
	step_passengers_and_mail(delta_t);
#endif
	DBG_DEBUG4("karte_t::step", "step generate passengers and mail");

	rands[17] = get_random_seed();

	// the inhabitants stuff
	finance_history_year[0][WORLD_CITIZENS] = finance_history_month[0][WORLD_CITIZENS] = 0;
	finance_history_year[0][WORLD_JOBS] = finance_history_month[0][WORLD_JOBS] = 0;
	finance_history_year[0][WORLD_VISITOR_DEMAND] = finance_history_month[0][WORLD_VISITOR_DEMAND] = 0;

	for (auto const city : cities)
	{
		finance_history_year[0][WORLD_CITIZENS] += city->get_finance_history_month(0, HIST_CITIZENS);
		finance_history_month[0][WORLD_CITIZENS] += city->get_finance_history_year(0, HIST_CITIZENS);

		finance_history_month[0][WORLD_JOBS] += city->get_finance_history_month(0, HIST_JOBS);
		finance_history_year[0][WORLD_JOBS] += city->get_finance_history_year(0, HIST_JOBS);

		finance_history_month[0][WORLD_VISITOR_DEMAND] += city->get_finance_history_month(0, HIST_VISITOR_DEMAND);
		finance_history_year[0][WORLD_VISITOR_DEMAND] += city->get_finance_history_year(0, HIST_VISITOR_DEMAND);
	}

	rands[18] = get_random_seed();

	INT_CHECK("karte_t::step 4");

	// This does nothing if the threading is disabled.
	await_passengers_and_mail_threads();

	rands[19] = get_random_seed();
	if (abort_if_world_changed())
	{
		return;
	}

	for (uint32 i = 0; i < po; i++)
	{
		debug_sums[7] += transferring_cargoes[i].get_count();
	}

#ifdef MULTI_THREAD
	// This is necessary in network mode to ensure that all cars set in motion
	// by passenger generation are added to the world list in the same order
	// even when the creation of those objects was multi-threaded.
#ifndef FORBID_SYNC_OBJECTS
	for (uint32 i = 0; i < get_parallel_operations() + 2; i++)
	{
		for(auto car : private_cars_added_threaded[i])
		{
			const koord3d pos_obj = car->get_pos();
			grund_t* const gr = lookup(pos_obj);
			if (gr)
			{
				gr->obj_add(car);
			}
			else
			{
				car->set_flag(obj_t::not_on_map);
				car->set_time_to_life(0);
			}
			sync.add(car);
		}
		private_cars_added_threaded[i].clear();

		for(auto ped : pedestrians_added_threaded[i])
		{
			const koord3d pos_obj = ped->get_pos();
			grund_t* const gr = lookup(pos_obj);
			bool ok = false;
			if (gr)
			{
				ok = gr->obj_add(ped);
			}
			else
			{
				ok = false;
			}
			if (ok)
			{
				sync.add(ped);

				if (i > 0)
				{
					// walk a little
					ped->sync_step((i & 3) * 64 * 24);
				}
			}
			else
			{
				ped->set_flag(obj_t::not_on_map);
				// do not try to delete it from sync-list
				ped->set_time_to_life(0);
				delete ped;
			}
		}
		pedestrians_added_threaded[i].clear();
	}
#endif
#endif
	INT_CHECK("karte_t::step 5");

	DBG_DEBUG4("karte_t::step", "step factories");
	for(auto const f : fab_list)
	{
		f->step(delta_t);
	}
	rands[20] = get_random_seed();

	finance_history_year[0][WORLD_FACTORIES] = finance_history_month[0][WORLD_FACTORIES] = fab_list.get_count();

	// step powerlines - required order: pumpe, senke, then powernet
	// This is not computationally intensive.
	DBG_DEBUG4("karte_t::step", "step poweline stuff");
	pumpe_t::step_all( delta_t );
	senke_t::step_all( delta_t );
	powernet_t::step_all( delta_t );
	rands[21] = get_random_seed();

	INT_CHECK("karte_t::step 6");

	DBG_DEBUG4("karte_t::step", "step players");
	// then step all players
	// This is not computationally intensive (except possibly occasionally when liquidating a company)
	for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		if(  players[i] != NULL  ) {
			players[i]->step();
		}
	}
	rands[22] = get_random_seed();

	INT_CHECK("karte_t::step 7");

	// This is not computationally intensive
	DBG_DEBUG4("karte_t::step", "step halts");
	haltestelle_t::step_all();
	rands[23] = get_random_seed();

	// Re-check paths if the time has come.
	// Long months means that it might be necessary to do
	// this more than once per month to get up to date
	// routings for goods/passengers.
	// Default: 8192 ~ 1h (game time) at 125m/tile.

	// This is not the computationally intensive bit of the path explorer.
	if((steps % get_settings().get_reroute_check_interval_steps()) == 0)
	{
		path_explorer_t::refresh_all_categories(false);
	}

	rands[24] = get_random_seed();

	INT_CHECK("karte_t::step 8");

	check_transferring_cargoes();

	rands[25] = get_random_seed();

	// Deferred monthly autosave (flag set in karte_t::new_month()). This point is the
	// frame boundary: every worker thread started by the previous frame has already been
	// awaited during this frame, and none has been started for the next one, so the save
	// is race-free and await_all_threads() inside save() is a no-op. Saving at a frame
	// boundary means that a game reloaded from the autosave reproduces this timeline exactly.
	if( autosave_pending ) {
		autosave_pending = false;
		char buf[128];
		sprintf( buf, "save/autosave%02i.sve", last_month+1 );
		save( buf, true, env_t::savegame_version_str, env_t::savegame_ex_version_str, env_t::savegame_ex_revision_str, true );
	}

#ifdef MULTI_THREAD_PATH_EXPLORER
	// Start the path explorer ready for the next step. This can be very
	// computationally intensive, but intermittently so.
	start_path_explorer();
#endif

#ifdef MULTI_THREAD_CONVOYS
	// Start the convoys' route finding as soon as possible after the convoys have been stepped: this maximises efficiency and concurrency.
	// The workers read the map while the main thread mutates it (sync_step vehicle hops etc.);
	// this is safe only because of the map-reader protection: the objlist seqlock (objlist.h),
	// the freelist reclamation quarantine (opened/closed by the start/await helpers), the
	// await_convoy_threads() calls in convoi_t::destroy()/ctor, and the step-head await before
	// new_month. Anything ELSE that modifies potential routes must still await the workers first
	// (see the precedents in weg.cc, roadsign.cc, grund.cc, simdepot.cc, simtool.cc).
	// This also (probably) needs to start after the path explorer, as it can modify the reversing flag of schedules/lines. Starting before
	// the path explorer would thus lead to a race condition.
	start_convoy_threads();
#endif

	// ok, next step
	INT_CHECK("karte_t::step 9");

	if((steps%8)==0) {
		DBG_DEBUG4("karte_t::step", "checkmidi");
		check_midi();
	}

	recalc_season_snowline(true);

	// This is not particularly computationally intensive.
	step_time_interval_signals();

	/** END OF THREADABLE AREA **/

	// number of playing clients changed
	if(  env_t::server  &&  last_clients!=socket_list_t::get_playing_clients()  ) {
		if(  env_t::server_announce  ) {
			// inform the master server
			announce_server( karte_t::SERVER_ANNOUNCE_HEARTBEAT );
		}

		// check if player has left and send message
		for(uint32 i=0; i < socket_list_t::get_count(); i++) {
			socket_info_t& info = socket_list_t::get_client(i);
			if (info.state == socket_info_t::has_left) {
				nwc_nick_t::server_tools(this, i, nwc_nick_t::FAREWELL, NULL);
				info.state = socket_info_t::inactive;
			}
		}
		last_clients = socket_list_t::get_playing_clients();
		// add message via tool
		cbuffer_t buf;
		buf.printf("%d,", message_t::general | message_t::do_not_rdwr_flag);
		buf.printf(translator::translate("Now %u clients connected.", settings.get_name_language_id()), last_clients);
		tool_t *tmp_tool = create_tool( TOOL_ADD_MESSAGE | GENERAL_TOOL );
		tmp_tool->set_default_param( buf );
		bool suspended;
		call_work(tmp_tool, get_active_player(), koord3d::invalid, suspended);
		// work is done (or command sent), it is safe to delete immediately
		delete tmp_tool;
	}

	if (abort_if_world_changed())
	{
		return;
	}

	if(  get_scenario()->is_scripted() ) {
		get_scenario()->step();
	} // Loss of synchronisation suspected to be in a block of code ending here.

	DBG_DEBUG4("karte_t::step", "end");
	rands[26] = get_random_seed();
	--step_depth;
}

void karte_t::refresh_private_car_routes() {
#ifdef MULTI_THREAD
	suspend_private_car_threads();
#endif
	// With the workers quiesced, run a final duplicate merge so that the completed
	// element is fully shared before it becomes the reading element.
	weg_t::private_car_route_map::merge_duplicate_destination_lists(true);
	weg_t::swap_private_car_routes_currently_reading_element();
	clear_private_car_routes();
	for(auto & city : cities) {
		cities_awaiting_private_car_route_check.insert(city);
	}
}

void karte_t::clear_private_car_routes() {
	weg_t::private_car_route_map::route_map_lock();
	for(auto & w : weg_t::get_alle_wege()) {
		for(auto & l : w->private_car_routes[weg_t::get_private_car_routes_currently_writing_element()]) {
			l.pre_reset();
		}
	}
	weg_t::private_car_route_map::reset(weg_t::get_private_car_routes_currently_writing_element());

	weg_t::private_car_route_map::route_map_unlock();

}

void karte_t::step_time_interval_signals()
{
	if (!time_interval_signals_to_check.empty())
	{
		const sint64 caution_interval_ticks = get_seconds_to_ticks(settings.get_time_interval_seconds_to_caution());
		const sint64 clear_interval_ticks = get_seconds_to_ticks(settings.get_time_interval_seconds_to_clear());

		for (vector_tpl<signal_t*>::iterator iter = time_interval_signals_to_check.begin(); iter != time_interval_signals_to_check.end();)
		{
			signal_t* sig = *iter;
			if (((sig->get_train_last_passed() + clear_interval_ticks) < ticks) && sig->get_no_junctions_to_next_signal())
			{
				iter = time_interval_signals_to_check.swap_erase(iter);
				sig->set_state(roadsign_t::clear_no_choose);
			}
			else if (sig->get_state() == roadsign_t::danger && ((sig->get_train_last_passed() + caution_interval_ticks) < ticks) && sig->get_no_junctions_to_next_signal())
			{
				if (sig->get_desc()->is_pre_signal())
				{
					sig->set_state(roadsign_t::clear_no_choose);
				}
				else
				{
					sig->set_state(roadsign_t::caution_no_choose);
				}

				++iter;
			}
			else
			{
				++iter;
			}
		}
	}
}

sint32 karte_t::calc_adjusted_step_interval(const uint32 weight, uint32 trips_per_month_hundredths) const
{
	const uint32 median_packet_size = (uint32)(get_settings().get_passenger_routing_packet_size() + 1) / 2;
	const uint64 trips_per_month = std::max((((sint64)weight * (sint64)calc_adjusted_monthly_figure(trips_per_month_hundredths)) / 100ll) / (sint64)median_packet_size, 1ll);

	return (sint32)((uint64)ticks_per_world_month > trips_per_month ? (uint64) ticks_per_world_month / trips_per_month : 1);
}

void karte_t::step_passengers_and_mail(uint32 delta_t)
{
	if(delta_t > ticks_per_world_month)
	{
		delta_t = 1;
	}

	next_step_passenger += delta_t;
	next_step_mail += delta_t;

	// The generate passengers function is called many times (often well > 100) each step; the mail version is called only once or twice each step, sometimes not at all.
	sint32 units_this_step;
	while(passenger_step_interval <= next_step_passenger)
	{
		if(passenger_origins.get_count() == 0)
		{
			return;
		}
		units_this_step = generate_passengers_or_mail(goods_manager_t::passengers);
		next_step_passenger -= (passenger_step_interval * units_this_step);

	}

	while(mail_step_interval <= next_step_mail)
	{
		if(mail_origins_and_targets.get_count() == 0)
		{
			return;
		}
		units_this_step = generate_passengers_or_mail(goods_manager_t::mail);
		next_step_mail -= (mail_step_interval * units_this_step);
	}
}

void karte_t::get_nearby_halts_of_tiles(const minivec_tpl<const planquadrat_t*> &tile_list, const goods_desc_t * wtyp, vector_tpl<nearby_halt_t> &halts) const
{
	// Suitable start search (public transport)
	for(auto const current_tile : tile_list)
	{
		const nearby_halt_t* halt_list = current_tile->get_haltlist();
		for(int h = current_tile->get_haltlist_count() - 1; h >= 0; h--)
		{
			nearby_halt_t halt = halt_list[h];
			if (!halt.halt.is_bound())
			{
				// Defensive guard against unbound halt list entries (which karte_t::load purges at load).
				DBG_MESSAGE("karte_t::get_nearby_halts_of_tiles()", "DIAG: unbound halt in haltlist of tile %s (h=%d of %d, entry=%u)", current_tile->get_kartenboden()->get_pos().get_str(), h, current_tile->get_haltlist_count(), halt.halt.get_id());
				continue;
			}
			if (halt.halt->is_enabled(wtyp))
			{
				// Previous versions excluded overcrowded halts here, but we need to know which
				// overcrowded halt would have been the best start halt if it was not overcrowded,
				// so do that below.
				halts.append(halt);
			}
		}
	}
}

void karte_t::add_to_waiting_list(ware_t ware, koord origin_pos)
{
#ifdef DISABLE_GLOBAL_WAITING_LIST
	return;
#endif
	sint64 ready_time = calc_ready_time(ware, origin_pos);

	transferring_cargo_t tc;
	tc.ware = ware;
	tc.ready_time = ready_time;
#ifdef MULTI_THREAD
	transferring_cargoes[karte_t::passenger_generation_thread_number].append(tc);
#else
	transferring_cargoes[0].append(tc);
#endif
}

sint64 karte_t::calc_ready_time(ware_t ware, koord origin_pos) const
{
	sint64 ready_time = get_ticks();

	uint16 distance = shortest_distance(ware.get_zielpos(), origin_pos);

	if (ware.is_freight())
	{
		const uint32 tenths_of_minutes = walk_haulage_time_tenths_from_distance(distance);
		const sint64 carting_time = get_seconds_to_ticks(tenths_of_minutes * 6);
		ready_time += carting_time;
	}
	else
	{
		const uint32 seconds = walking_time_secs_from_distance(distance);
		const sint64 walking_time = get_seconds_to_ticks(seconds);
		ready_time += walking_time;
	}

	return ready_time;
}

void karte_t::check_transferring_cargoes()
{
	const sint64 current_time = ticks;
#ifdef MULTI_THREAD
	const sint32 po = get_parallel_operations() + 2;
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
				deposit_ware_at_destination(tc.ware);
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

void karte_t::deposit_ware_at_destination(ware_t ware)
{
	const grund_t* gr = lookup_kartenboden(ware.get_zielpos());
	gebaeude_t* gb_dest = gr->get_building();
	fabrik_t* const fab = gb_dest ? gb_dest->get_fabrik() : NULL;
	if (!gb_dest)
	{
		gb_dest = gr->get_depot();
	}

	if (fab)
	{
		// Packet is headed to a factory;
		// the factory exists;
		if (fab_list.is_contained(fab) || !ware.is_freight())
		{
			if (!ware.is_passenger() || ware.is_commuting_trip)
			{
				// Only book arriving passengers for commuting trips.
				fab->liefere_an(ware.get_desc(), ware.menge);
			}
			else if(fab->get_sector() == fabrik_t::end_consumer)
			{
				// Add visiting passengers as consumers
				fab->add_consuming_passengers(ware.menge);
				fab->book_stat(ware.menge, FAB_CONSUMER_ARRIVED);
			}
			gb_dest =lookup(fab->get_pos())->find<gebaeude_t>();
		}
		else
		{
			gb_dest = NULL;
		}
	}

	if (gb_dest)
	{
		if (ware.is_passenger())
		{
			if (ware.is_commuting_trip)
			{
				if (gb_dest && gb_dest->get_tile()->get_desc()->get_type() != building_desc_t::city_res)
				{
					// Do not record the passengers coming back home again.
					gb_dest->set_commute_trip(ware.menge);
				}
			}
			else if (gb_dest && gb_dest->get_tile()->get_desc()->get_type() != building_desc_t::city_res)
			{
				gb_dest->add_passengers_succeeded_visiting(ware.menge);
			}

			// Arriving passengers may create pedestrians
			// at the arriving halt or the building
			// that they left (not their ultimate destination).
			if (get_settings().get_show_pax())
			{
				const uint32 menge = ware.menge;
				koord3d pos_pedestrians;
				if (ware.get_zwischenziel().is_bound())
				{
					pos_pedestrians = ware.get_zwischenziel()->get_basis_pos3d();
				}
				else
				{
					pos_pedestrians = ware.get_origin().is_bound() ? ware.get_origin()->get_basis_pos3d() : koord3d::invalid;
				}
				if (pos_pedestrians != koord3d::invalid)
				{
					pedestrian_t::generate_pedestrians_at(pos_pedestrians, menge, 6000);
				}
			}
		}
	}
}

sint32 karte_t::generate_passengers_or_mail(const goods_desc_t * wtyp)
{
	const city_cost history_type = (wtyp == goods_manager_t::passengers) ? HIST_PAS_TRANSPORTED : HIST_MAIL_TRANSPORTED;
	const uint32 units_this_step = simrand((uint32)settings.get_passenger_routing_packet_size(), "void karte_t::generate_passengers_and_mail(uint32 delta_t) passenger/mail packet size") + 1;
	// Pick the building from which to generate passengers/mail
	gebaeude_t* gb;
	if(wtyp == goods_manager_t::passengers)
	{
		// Pick a passenger building at random
		const uint32 weight = simrand(passenger_origins.get_sum_weight() - 1, "void karte_t::generate_passengers_and_mail(uint32 delta_t) pick origin building (passengers)");
		gb = passenger_origins.at_weight(weight);
	}
	else
	{
		// Pick a mail building at random
		const uint32 weight = simrand(mail_origins_and_targets.get_sum_weight() - 1, "void karte_t::generate_passengers_and_mail(uint32 delta_t) pick origin building (mail)");
		gb = mail_origins_and_targets.at_weight(weight);
	}

	stadt_t* city = gb->get_stadt();

	// We need this for recording statistics for onward journeys in the very original departure point.
	gebaeude_t* const first_origin = gb;

	if(city)
	{
		// Mail is generated in non-city buildings such as attractions.
		// That will be the only legitimate case in which this condition is not fulfilled.
#ifdef MULTI_THREAD
		int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;
#endif
		city->set_generated_passengers(units_this_step, history_type + 1);
		add_to_debug_sums(5, units_this_step);
#ifdef MULTI_THREAD
		mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;
#endif
	}

	koord3d origin_pos = gb->get_pos();
	minivec_tpl<const planquadrat_t*> const &tile_list = first_origin->get_tiles();

	// Suitable start search (public transport)
#ifdef MULTI_THREAD
	start_halts[passenger_generation_thread_number].clear();
#else
	start_halts.clear();
#endif

	//vector_tpl<nearby_halt_t> start_halts(tile_list.empty() ? 0 : tile_list[0]->get_haltlist_count() * tile_list.get_count());
#ifdef MULTI_THREAD
	get_nearby_halts_of_tiles(tile_list, wtyp, start_halts[passenger_generation_thread_number]);
#else
	get_nearby_halts_of_tiles(tile_list, wtyp, start_halts);
#endif

	// Initialise the class out of the loop, as the passengers remain the same class no matter what their trip.
	const uint8 g_class = first_origin->get_random_class(wtyp);

	// Check whether this batch of passengers has access to a private car each.
	const sint16 private_car_percent = wtyp == goods_manager_t::passengers ? get_private_car_ownership(get_timeline_year_month(), g_class) : 0;
	// Only passengers have private cars
	// QUERY: Should people be taken to be able to deliver mail packets in their own cars?
	const bool car_ownership_draw = private_car_percent > 0 ? simrand(100, "karte_t::generate_passengers_and_mail() (has private car?)") <= (uint16)private_car_percent : false;
	// A class with no car available in the current era cannot drive, however high
	// the ownership percentage from privatecar.tab. The ownership draw above is
	// still made whenever the percentage is non-zero, so the random sequence does
	// not depend on which cars the pakset makes available.
	bool has_private_car = car_ownership_draw && !private_car_t::class_list_empty(g_class);

	// Pick the car type once for the whole packet, and only when the packet
	// actually has access to a private car. This type is the packet's
	// representative car for journey comfort; each spawned car draws its own
	// type in stadt_t::generate_private_cars. The draw happens before the mode
	// choice and must not depend on its outcome, so every peer consumes the
	// same random values.
	const citycar_desc_t *packet_car_type = NULL;
	if (has_private_car)
	{
		packet_car_type = private_car_t::pick_citycar_desc(g_class);
	}

	// Record the most useful set of information about why passengers cannot reach their chosen destination:
	// Too slow > overcrowded > no route. Tiebreaker: higher destination preference.
	koord best_bad_destination;
	uint8 best_bad_start_halt;
	bool too_slow_already_set;
	bool overcrowded_already_set;

	const uint32 min_commuting_tolerance = settings.get_min_commuting_tolerance();
	const uint32 range_commuting_tolerance = max(0, settings.get_range_commuting_tolerance() - min_commuting_tolerance);

	const uint32 min_visiting_tolerance = settings.get_min_visiting_tolerance();
	const uint32 range_visiting_tolerance = max(0, settings.get_range_visiting_tolerance() - min_visiting_tolerance);

	const uint16 max_onward_trips = settings.get_max_onward_trips();
	trip_type trip = (wtyp == goods_manager_t::passengers) ?
			simrand(100, "karte_t::generate_passengers_and_mail() (commuting or visiting trip?)") < settings.get_commuting_trip_chance_percent() ?
		commuting_trip : visiting_trip : mail_trip;

	// Add 1 because the simuconf.tab setting is for maximum *alternative* destinations, whereas we need maximum *actual* desintations
	// Mail does not have alternative destinations: people do not send mail to one place because they cannot reach another. Mail has specific desinations.
	const uint32 min_destinations = trip == commuting_trip ? settings.get_min_alternative_destinations_commuting() + 1: trip == visiting_trip ? settings.get_min_alternative_destinations_visiting() + 1 : 1;
	const uint32 max_destinations = trip == commuting_trip ? settings.get_max_alternative_destinations_commuting() : trip == visiting_trip ? settings.get_max_alternative_destinations_visiting() : 1;
	koord destination_pos;
	route_status_type route_status;
	destination current_destination;
	destination first_destination;
	first_destination.location = koord::invalid;
	uint32 time_per_tile;
	uint32 tolerance = 0;

	halthandle_t start_halt;
	halthandle_t current_halt;
	halthandle_t ret_halt;
	//halthandle_t halt;

	// Find passenger destination

	// Mail does not make onward journeys.
	const uint16 onward_trips = simrand(100, "void stadt_t::generate_passengers_and_mail() (any onward trips?)") < settings.get_onward_trip_chance_percent() &&	wtyp == goods_manager_t::passengers ? simrand(max_onward_trips, "void stadt_t::step_passengers() (how many onward trips?)") + 1 : 1;

	route_status = initialising;

	for(uint32 trip_count = 0; trip_count < onward_trips && route_status != no_route && route_status != too_slow && route_status != overcrowded && route_status != destination_unavailable; trip_count ++)
	{
		// Permit onward journeys - but only for successful journeys
		const uint32 destination_count = simrand(max_destinations, "void stadt_t::generate_passengers_and_mail() (number of destinations?)") + min_destinations;
		// Split passengers between commuting trips and other trips.
		if(trip_count == 0)
		{
#ifdef DEBUG_MARCHETTI_CONSTANT
			passengers_generated_this_month++;
#endif
			// Set here because we deduct the previous journey time from the tolerance for onward trips.
			if(trip == mail_trip)
			{
				tolerance = UINT32_MAX_VALUE;
			}
			else if(trip == commuting_trip)
			{
				tolerance = simrand_normal(range_commuting_tolerance, settings.get_random_mode_commuting(), "karte_t::generate_passengers_and_mail (commuting tolerance?)") + (min_commuting_tolerance * onward_trips);
#ifdef DEBUG_MARCHETTI_CONSTANT
				total_journey_time_tolerance_this_month += tolerance;
#endif
			}
			else
			{
				tolerance = simrand_normal(range_visiting_tolerance, settings.get_random_mode_visiting(), "karte_t::generate_passengers_and_mail (visiting tolerance?)") + (min_visiting_tolerance * onward_trips);
				const uint32 tolerance_modifier_percentage = settings.get_tolerance_modifier_percentage();
				// Now multiply the tolerance by the success percentage of the origin building so as to normalise per inhabitant travel time over any given period of time:
				// passengers who travel more often must have a lower average journey time tolerance than those who travel less often.
				const uint32 success_percentage = (uint32)gb->get_passenger_success_percent_last_year_visiting();
				uint32 tolerance_multiplier = tolerance_modifier_percentage;
				if (success_percentage > 0 && tolerance_modifier_percentage > 0)
				{
					if (success_percentage < 65535)
					{
						tolerance_multiplier = ((tolerance_modifier_percentage * 100) / success_percentage); // Units: 10,000ths (%^2)
					}
					else
					{
						tolerance_multiplier = tolerance_modifier_percentage * 2;
					}
				}

				tolerance *= tolerance_multiplier;
				tolerance /= 100;

#ifdef DEBUG_MARCHETTI_CONSTANT
				total_journey_time_tolerance_this_month += tolerance;
				if (tolerance > 6000)
				{
					passengers_this_month_with_tolerance_of_over_10_hours++;
				}
				else if (tolerance < 100)
				{
					passengers_this_month_with_tolerance_of_under_10_minutes++;
				}
				if (tolerance < 300)
				{
					passengers_this_month_with_tolerance_of_under_30_minutes++;
				}
				if (tolerance < 600)
				{
					passengers_this_month_with_tolerance_of_under_1_hour++;
				}
				if (tolerance < (600 * 3))
				{
					passengers_this_month_with_tolerance_of_under_3_hours++;
				}
#endif
			}
		}
		else
		{
			// The trip is already set. Only re-set this for a commuting trip, as people making onward journeys
			// from a commuting trip will not be doing so as another commuting trip.
			if(trip == commuting_trip)
			{
				trip = visiting_trip;
			}

			// Onward journey - set the initial point to the previous end point.
			const grund_t* gr = lookup_kartenboden(destination_pos);
			if(!gr)
			{
				continue;
			}
			gb = gr->get_building();

			if(!gb)
			{
				// This sometimes happens for unknown reasons.
				continue;
			}
			city = get_city(destination_pos);

			// Added here as the original journey had its generated passengers set much earlier, outside the for loop.
			if(city)
			{
#ifdef MULTI_THREAD
				int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
				(void)mutex_error;
#endif
				city->set_generated_passengers(units_this_step, history_type + 1);
#ifdef MULTI_THREAD
				mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
				(void)mutex_error;
#endif
			}

			if(route_status != private_car)
			{
				// If passengers did not use a private car for the first leg, they cannot use one for subsequent legs.
				has_private_car = false;
			}

			// Regenerate the start halts information for this new onward trip.
			// We cannot reuse "destination_list" as this is a list of halthandles,
			// not nearby_halt_t objects.
			// TODO BG, 15.02.2014: first build a nearby_destination_list and then a destination_list from it.
			//  Should be faster than finding all nearby halts again.

			minivec_tpl<const planquadrat_t*> const &tile_list_2 = first_origin->get_tiles();

			// Suitable start search (public transport)
#ifdef MULTI_THREAD
			start_halts[passenger_generation_thread_number].clear();
			get_nearby_halts_of_tiles(tile_list_2, wtyp, start_halts[passenger_generation_thread_number]);
#else
			start_halts.clear();
			get_nearby_halts_of_tiles(tile_list_2, wtyp, start_halts);
#endif
		}

		ware_t pax(wtyp);
		pax.is_commuting_trip = trip == commuting_trip;
		start_halt.set_id(0);
		uint32 best_journey_time = UINT32_MAX_VALUE;
		uint32 walking_time = UINT32_MAX_VALUE;
		route_status = initialising;
		pax.g_class = g_class;
		if (wtyp == goods_manager_t::passengers)
		{
			pax.comfort_preference_percentage = simrand(settings.get_max_comfort_preference_percentage() - 100, "karte_t::generate_passengers_and_mail (comfort_preference_percentage)") + 100;
		}

		first_destination = find_destination(trip, pax.get_class());
		current_destination = first_destination;

		if(trip == commuting_trip)
		{
#ifdef MULTI_THREAD
			int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
			(void)mutex_error;
#endif
			first_origin->add_passengers_generated_commuting(units_this_step);
#ifdef MULTI_THREAD
			mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
			(void)mutex_error;
#endif
		}

		else if(trip == visiting_trip)
		{
#ifdef MULTI_THREAD
			int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
			(void)mutex_error;
#endif
			first_origin->add_passengers_generated_visiting(units_this_step);
#ifdef MULTI_THREAD
			mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
			(void)mutex_error;
#endif
		}

		else if (trip == mail_trip)
		{
#ifdef MULTI_THREAD
			int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
			(void)mutex_error;
#endif
			first_origin->add_mail_generated(units_this_step);
#ifdef MULTI_THREAD
			mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
#endif
		}

		/**
		* Walking tolerance is necessary because mail can be delivered by hand. If it is delivered
		* by hand, the deliverer has a tolerance, but if it is sent through the postal system,
		* the mail packet itself does not have a tolerance.
		*
		* Passengers will not make a journey on foot longer than their journey
		* time tolerance, nor longer than the maximum tolerable walk
		* (settings_t::max_tolerable_walk), above which passengers will not
		* walk. That limit allows the long journeys on foot that were common
		* before public transport.
		*/
		uint32 walking_tolerance = tolerance;

		// Above this journey time, passengers will prefer not to walk even if walking is the quickest way
		// of getting to their destination, provided that another means of transport is within their journey
		// time tolerance. This simulates laziness. For passengers, the threshold is drawn at random
		// between the maximum comfortable walking time and the walking tolerance.
		uint32 walking_time_preference_threshold;

		if(wtyp == goods_manager_t::mail)
		{
			// People will walk long distances with mail: it is not heavy.
			walking_tolerance = simrand_normal(range_visiting_tolerance, settings.get_random_mode_visiting(), "karte_t::generate_passengers_and_mail (walking tolerance)") + min_visiting_tolerance;
			walking_time_preference_threshold = walking_tolerance;
		}
		else
		{
			// Passengers
			walking_tolerance = min(tolerance, (uint32)get_maximum_tolerable_walk_tenths());
			const uint32 minimum_walk_preference = get_settings().max_comfortable_walk;
			walking_time_preference_threshold = simrand(walking_tolerance > minimum_walk_preference ? walking_tolerance - minimum_walk_preference : minimum_walk_preference, "karte_t::generate_passengers_and_mail (walking walking_time_preference_threshold)") + minimum_walk_preference;
		}

		uint32 car_minutes = UINT32_MAX_VALUE;
		uint32 car_perceived_minutes = UINT32_MAX_VALUE;

		best_bad_destination = first_destination.location;
		best_bad_start_halt = 0;
		too_slow_already_set = false;
		overcrowded_already_set = false;

		for (int n = 0; n < destination_count && route_status != public_transport && route_status != private_car && route_status != on_foot; n++)
		{
			destination_pos = current_destination.location;
			if (trip == commuting_trip)
			{
				gebaeude_t* dest_building = current_destination.building;
#ifdef DISABLE_JOB_EFFECTS
				if (!dest_building)
#else
				if (!dest_building || !dest_building->jobs_available() || (dest_building->get_is_factory() && dest_building->get_fabrik()->is_input_empty()))
#endif
				{
					if (route_status == initialising)
					{
						// This is the lowest priority route status.
						route_status = destination_unavailable;
					}

					/**
					* As there are no jobs, this is not a destination for commuting
					*/
					if (n < destination_count - 1)
					{
						current_destination = find_destination(trip, pax.get_class());
					}
					continue;
				}
			}
			else if (trip == visiting_trip)
			{
				gebaeude_t* dest_building = current_destination.building;
				if (!dest_building)
				{
					if (route_status == initialising)
					{
						// This is the lowest priority route status.
						route_status = destination_unavailable;
					}
				}
				else if (dest_building->get_is_factory() && dest_building->get_fabrik()->get_sector() == fabrik_t::end_consumer)
				{
					// If the visiting passengers are bound for a shop that has run out of goods to sell,
					// do not allow the passengers to go here.
					fabrik_t* fab = dest_building->get_fabrik();
					if (!fab || fab->out_of_stock_selective())
					{
						if (route_status == initialising)
						{
							// This is the lowest priority route status.
							route_status = destination_unavailable;
						}

						if (n < destination_count - 1)
						{
							current_destination = find_destination(trip, pax.get_class());
						}
						continue;
					}
				}
			}

			if (route_status == initialising)
			{
				route_status = no_route;
			}

			const uint32 straight_line_distance = shortest_distance(origin_pos.get_2d(), destination_pos);
			// This number may be very long.
			walking_time = walking_time_tenths_from_distance(straight_line_distance);
			car_minutes = UINT32_MAX_VALUE;

			// Walking comfort makes a long walk feel longer. The all-walking
			// comparison uses this perceived time; the physical arrival time
			// remains walking_time.
			const uint32 walking_perceived_time = wtyp == goods_manager_t::passengers
				? get_walking_perceived_time(walking_time) : walking_time;

			bool skip_route_checks = false;

			// Make sure that the implicit minimum speed required to complete this journey within the journey time tolerance is possible.

			const uint32 distance_to_destination_km = (straight_line_distance * get_settings().get_meters_per_tile()) / 1000u;
			const uint32 implicit_minimum_speed_kmh = tolerance > 0 ? (distance_to_destination_km * 600) / tolerance : 0;

			if((tolerance > settings.get_min_wait_airport() && implicit_minimum_speed_kmh > max_convoy_speed_air) || implicit_minimum_speed_kmh > max_convoy_speed_ground)
			{
				// Do not set route status to too_slow, as this may be misleading:
				// too_slow implies that the destination is reachable and that, by providing a faster service,
				// players might be able to get these passengers to travel: this is not really the case in this instance.
				skip_route_checks = true;
			}

			const bool can_walk = walking_time <= walking_tolerance;
#ifdef MULTI_THREAD
			if (skip_route_checks || (!has_private_car && !can_walk && start_halts[passenger_generation_thread_number].empty()))
#else
			if (skip_route_checks || (!has_private_car && !can_walk && start_halts.empty()))
#endif
			{
				/**
				* If the passengers have no private car, are not in reach of any public transport
				* facilities and the journey is too long on foot, or if the implicit minimum speed is too high,
				* do not continue to check other things.
				*/
				if (n < destination_count - 1)
				{
					current_destination = find_destination(trip, pax.get_class());
				}
				continue;
			}

			// Check for a suitable stop within walking distance of the destination.

			// Note that, although factories are only *connected* now if they are within the smaller factory radius
			// (default: 1), they can take passengers within the wider square of the passenger radius. This is intended,
			// and is as a result of using the below method for all destination types.

			//minivec_tpl<const planquadrat_t*> const &tile_list_3 = current_destination.building->get_tiles();

			// The below is not thread safe
			//if(tile_list_3.empty())
			//{
			//	tile_list_3.append(access(current_destination.location));
			//}
#ifdef MULTI_THREAD
			destination_list[passenger_generation_thread_number].clear();
#else
			destination_list.clear();
#endif
			//vector_tpl<halthandle_t> destination_list(tile_list_3[0]->get_haltlist_count() * tile_list_3.get_count());

			if (current_destination.building->get_tiles().empty())
			{
				const planquadrat_t* current_tile_3 = access(current_destination.location);
				const nearby_halt_t* halt_list = current_tile_3->get_haltlist();
				for (int h = current_tile_3->get_haltlist_count() - 1; h >= 0; h--)
				{
					halthandle_t halt = halt_list[h].halt;
					if (!halt.is_bound())
					{
						// Defensive guard against unbound halt list entries (which karte_t::load purges at load).
						DBG_MESSAGE("karte_t::generate_passengers_or_mail()", "DIAG: unbound halt in haltlist of location tile %d,%d (h=%d of %d)", current_destination.location.x, current_destination.location.y, h, current_tile_3->get_haltlist_count());
						continue;
					}
					if((trip == mail_trip && halt->get_mail_enabled()) || (trip != mail_trip && halt->get_pax_enabled()))
					{
						// Previous versions excluded overcrowded halts here, but we need to know which
						// overcrowded halt would have been the best start halt if it was not overcrowded,
						// so do that below.
#ifdef MULTI_THREAD
						destination_list[passenger_generation_thread_number].append(halt);
#else
						destination_list.append(halt);
#endif
					}
				}
			}
			else
			{
				for(const planquadrat_t* current_tile_4 : current_destination.building->get_tiles())
				{
					if (!current_tile_4)
					{
						// Defensive guard against inconsistent building tile lists.
						DBG_MESSAGE("karte_t::generate_passengers_or_mail()", "DIAG: null tile in building->get_tiles() (dest %d,%d)", current_destination.location.x, current_destination.location.y);
						continue;
					}
					const nearby_halt_t* halt_list = current_tile_4->get_haltlist();
					if (!halt_list)
					{
						continue;
					}
					for (int h = current_tile_4->get_haltlist_count() - 1; h >= 0; h--)
					{
						halthandle_t halt = halt_list[h].halt;
						if (!halt.is_bound())
						{
							// Defensive guard against unbound halt list entries (which karte_t::load purges at load).
							DBG_MESSAGE("karte_t::generate_passengers_or_mail()", "DIAG: unbound halt in haltlist of building tile (dest %d,%d, h=%d of %d)", current_destination.location.x, current_destination.location.y, h, current_tile_4->get_haltlist_count());
							continue;
						}
						if ((trip == mail_trip && halt->get_mail_enabled()) || (trip != mail_trip && halt->get_pax_enabled()))
						{
							// Previous versions excluded overcrowded halts here, but we need to know which
							// overcrowded halt would have been the best start halt if it was not overcrowded,
							// so do that below.
#ifdef MULTI_THREAD
							destination_list[passenger_generation_thread_number].append(halt);
#else
							destination_list.append(halt);
#endif
						}
					}
				}
			}

			best_journey_time = UINT32_MAX_VALUE;
			uint32 current_journey_time;
#ifdef MULTI_THREAD
			if (start_halts[passenger_generation_thread_number].get_count() == 1 && destination_list[passenger_generation_thread_number].get_count() == 1 && start_halts[passenger_generation_thread_number].get_element(0).halt == destination_list[passenger_generation_thread_number].get_element(0))
#else
			if (start_halts.get_count() == 1 && destination_list.get_count() == 1 && start_halts[0].halt == destination_list.get_element(0))
#endif
			{
				/** There is no public transport route, as the only stop
				* for the origin is also the only stop for the destintation.
				*/
#ifdef MULTI_THREAD
				start_halt = start_halts[passenger_generation_thread_number].get_element(0).halt;
#else
				start_halt = start_halts[0].halt;
#endif

				if (can_walk)
				{
					const grund_t* destination_gr = lookup_kartenboden(current_destination.location);
					if (destination_gr && !destination_gr->is_water())
					{
						// People cannot walk on water. This is relevant for fisheries and oil rigs in particular.
						route_status = on_foot;
					}
				}
			}
			else
			{
				// Check whether public transport can be used.
				// Journey start information needs to be added later.
				pax.reset();
				pax.set_zielpos(destination_pos);
				pax.menge = units_this_step;
				//"Menge" = volume (Google)

				// Search for a route using public transport.

				uint32 best_start_halt = 0;
				uint32 best_journey_time_including_crowded_halts = UINT32_MAX_VALUE;

				sint32 i = 0;


#ifdef MULTI_THREAD
				for(auto const nearby_halt : start_halts[passenger_generation_thread_number])
#else
				for(auto const nearby_halt : start_halts)
#endif
				{
					current_halt = nearby_halt.halt;

#ifdef MULTI_THREAD
					// Start with the walking time to the start halt, including
					// the walking comfort surcharge.
					// Note that the walking time to the destination stop is already added by find_route.
					const uint32 start_walk_time = walking_time_tenths_from_distance(start_halts[passenger_generation_thread_number].get_element(i).distance);

#else
					const uint32 start_walk_time = walking_time_tenths_from_distance(start_halts[i].distance);
#endif
					current_journey_time = wtyp == goods_manager_t::passengers
						? get_walking_perceived_time(start_walk_time) : start_walk_time;
					if (current_journey_time < best_journey_time && (current_journey_time < walking_perceived_time || !can_walk) && current_journey_time < tolerance)
					{
						// Do not hit the database with a request if even walking to the local stop takes longer than the tolerance time, is worse than the best journey time, is worse than simply walking to the destination
						// or if the impicit speed taking into account the time taken to walk to the origin stop.
						const uint32 distance_this_origin_to_destination = shortest_distance(nearby_halt.halt->get_basis_pos(), current_destination.location);
						const uint32 distance_this_origin_to_destination_km = (distance_this_origin_to_destination * get_settings().get_meters_per_tile()) / 1000u;
						const uint32 origin_stop_specific_implicit_minimum_speed_kmh = tolerance > current_journey_time ? tolerance - current_journey_time > 0 ? (distance_this_origin_to_destination_km * 600) / tolerance : 0 : UINT32_MAX_VALUE;

						if(!((tolerance > settings.get_min_wait_airport() && origin_stop_specific_implicit_minimum_speed_kmh > max_convoy_speed_air) || origin_stop_specific_implicit_minimum_speed_kmh > max_convoy_speed_ground))
						{
#ifdef MULTI_THREAD
							const uint32 public_transport_journey_time = current_halt->find_route(destination_list[passenger_generation_thread_number], pax, best_journey_time, destination_pos);
#else
							const uint32 public_transport_journey_time = current_halt->find_route(destination_list, pax, best_journey_time, destination_pos);
#endif
							if (public_transport_journey_time < UINT32_MAX_VALUE)
							{
								if (public_transport_journey_time < (UINT32_MAX_VALUE - current_journey_time))
								{
									current_journey_time += public_transport_journey_time;
								}
								else
								{
									current_journey_time = UINT32_MAX_VALUE;
								}
							}
							else
							{
								current_journey_time = UINT32_MAX_VALUE;
							}
						}
						else
						{
							current_journey_time = UINT32_MAX_VALUE;
						}
					}
					else
					{
						current_journey_time = UINT32_MAX_VALUE;
					}

					// Because it is possible to walk between stops in the route finder, check to make sure that this is not an all walking journey.
					// We cannot test this recursively within a reasonable time, so check only for the first stop.
					if (current_journey_time < UINT32_MAX_VALUE && pax.get_ziel() == pax.get_zwischenziel())
					{
						haltestelle_t::connexion* cnx = current_halt->get_connexions(wtyp->get_catg_index(), pax.get_class())->get(pax.get_zwischenziel());

						if (current_halt->is_within_walking_distance_of(pax.get_zwischenziel()) && (!cnx || (!cnx->best_convoy.is_bound() && !cnx->best_line.is_bound()) || (((cnx->best_convoy.is_bound() && !cnx->best_convoy->carries_this_or_lower_class(pax.get_catg(), pax.get_class())) || (cnx->best_line.is_bound() && !cnx->best_line->carries_this_or_lower_class(pax.get_catg(), pax.get_class()))))))
						{
							// Do not treat this as a public transport route: if it is a viable walking route, it will be so treated elsewhere.
							current_journey_time = UINT32_MAX_VALUE;
						}
					}

					// TODO: Add facility to check whether station/stop has car parking facilities, and add the possibility of a (faster) private car journey.
					// Use the private car journey time per tile from the passengers' origin to the city in which the stop is located.

					if(current_journey_time < best_journey_time)
					{
						if(!current_halt->is_overcrowded(wtyp->get_index()))
						{
							best_journey_time = current_journey_time;
							if(pax.get_ziel().is_bound())
							{
								route_status = public_transport;
							}
						}
						best_journey_time_including_crowded_halts = current_journey_time;
						best_start_halt = i;
					}
					i ++;
				}

				if(best_journey_time == 0)
				{
					best_journey_time = 1;
				}

				if(can_walk && walking_perceived_time < best_journey_time && (walking_time <= walking_time_preference_threshold || best_journey_time > tolerance))
				{
					// If walking is perceived as faster than public transport, passengers will walk, unless
					// the public transport journey is within passengers' tolerance and the walking
					// time exceeds passenger' walking time preference threshold.
					const grund_t* destination_gr = lookup_kartenboden(current_destination.location);
					if(destination_gr && !destination_gr->is_water())
					{
						// People cannot walk on water. This is relevant for fisheries and oil rigs in particular.
						route_status = on_foot;
					}
				}

				// Check first whether the best route is outside
				// the passengers' tolerance.

				if(best_journey_time_including_crowded_halts < tolerance && route_status != public_transport && walking_perceived_time > best_journey_time)
				{
					route_status = overcrowded;
					if(!overcrowded_already_set)
					{
						best_bad_destination = destination_pos;
						best_bad_start_halt = best_start_halt;
						overcrowded_already_set = true;
					}
				}
				else if((route_status == public_transport || route_status == no_route) && best_journey_time_including_crowded_halts >= tolerance && best_journey_time_including_crowded_halts < UINT32_MAX_VALUE)
				{
					route_status = too_slow;

					if(!too_slow_already_set && !overcrowded_already_set)
					{
						best_bad_destination = destination_pos;
						best_bad_start_halt = best_start_halt;
						too_slow_already_set = true;
					}
				}
				else
				{
					// All passengers will use the quickest route.
#ifdef MULTI_THREAD
					if(start_halts[passenger_generation_thread_number].get_count() > 0)
					{
						start_halt = start_halts[passenger_generation_thread_number].get_element(best_start_halt).halt;
#else
					if (start_halts.get_count() > 0)
					{
						start_halt = start_halts[best_start_halt].halt;
#endif
					}
				}
			}

			if(has_private_car)
			{
				// time_per_tile here is in 100ths of minutes per tile.
				time_per_tile = UINT32_MAX_VALUE;
				switch(current_destination.type)
				{
				case town:
					//Town
					if(city)
					{
						time_per_tile = city->check_road_connexion_to(current_destination.building->get_stadt(), g_class);
					}
					else
					{
						// Going onward from an out of town attraction or industry to a city building - get route backwards.
						if(current_destination.type == attraction)
						{
							time_per_tile = current_destination.building->get_stadt()->check_road_connexion_to(current_destination.building, g_class);
						}
						else if(current_destination.type == factory)
						{
							time_per_tile = current_destination.building->get_stadt()->check_road_connexion_to(current_destination.building->get_fabrik(), g_class);
						}
					}
					break;
				case factory:
					if(city) // Previous time per tile value used as default if the city is not available.
					{
						time_per_tile = city->check_road_connexion_to(current_destination.building->get_fabrik(), g_class);
					}
					break;
				case attraction:
					if(city) // Previous time per tile value used as default if the city is not available.
					{
						time_per_tile = city->check_road_connexion_to(current_destination.building, g_class);
					}
					break;
				default:
					//Some error - this should not be reached.
#ifdef MULTI_THREAD
					int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
					assert(mutex_error == 0);
					(void)mutex_error;
#endif
					dbg->error("simworld.cc", "Incorrect destination type detected");
#ifdef MULTI_THREAD
					mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
					assert(mutex_error == 0);
#endif
				};

				if(time_per_tile < UINT32_MAX_VALUE)
				{
					// *Hundredths* of minutes used here for per tile times for accuracy.
					// Convert to tenths, but only after multiplying to preserve accuracy.
					// Use a uint32 intermediary to avoid overflow.
					const uint32 car_mins = (time_per_tile * straight_line_distance) / 10;
					car_minutes = car_mins + 30; // Add three minutes to represent 1:30m parking time at each end.

					// Now, adjust the timings for congestion (this is already taken into account if the route was
					// calculated using the route finder; note that journeys inside cities are not calculated using
					// the route finder).
#ifndef FORBID_CONGESTION_EFFECTS
					if(settings.get_assume_everywhere_connected_by_road() || (current_destination.type == town && current_destination.building->get_stadt() == city))
					{
						// Congestion here is assumed to be on the percentage basis: i.e. the percentage of extra time that
						// a journey takes owing to congestion. This is the measure used by the TomTom congestion index,
						// compiled by the satellite navigation company of that name, which provides useful research data.
						// See: http://www.tomtom.com/lib/doc/trafficindex/2013-0129-TomTom%20Congestion-Index-2012Q3europe-km.pdf

						//Average congestion of origin and destination towns.
						uint16 congestion_total;
						if(current_destination.building->get_stadt() != NULL && current_destination.building->get_stadt() != city)
						{
							// Destination type is town and the destination town object can be found.
							congestion_total = (city->get_congestion() + current_destination.building->get_stadt()->get_congestion()) / 2;
						}
						else
						{
							congestion_total = city->get_congestion();
						}

						const uint32 congestion_extra_minutes = (car_minutes * congestion_total) / 100;

						car_minutes += congestion_extra_minutes;
					}
#endif
				}
			}

			// The private car journey uses the same comfort curve as public
			// transport. Above the car type's tolerable time, the car is
			// unavailable.
			car_perceived_minutes = car_minutes;
			if(car_minutes < UINT32_MAX_VALUE && settings.comfort_routing && settings.vehicle_comfort_weighting)
			{
				const uint16 maximum_comfortable_journey = packet_car_type != NULL ? packet_car_type->get_maximum_comfortable_journey() : 1800;
				const uint16 maximum_tolerable_journey = packet_car_type != NULL ? packet_car_type->get_maximum_tolerable_journey() : 5400;
				const uint32 extra_cost = settings.get_comfort_time_cost(car_minutes, maximum_comfortable_journey, maximum_tolerable_journey);
				if(extra_cost == UINT32_MAX_VALUE)
				{
					car_perceived_minutes = UINT32_MAX_VALUE;
				}
				else
				{
					car_perceived_minutes = extra_cost > UINT32_MAX_VALUE - car_minutes ? UINT32_MAX_VALUE - 1 : car_minutes + extra_cost;
				}
			}

			// Cannot be <=, as mail has a tolerance of UINT32_MAX_VALUE, which is used as the car_minutes when
			// a private car journey is not possible.
			if(car_perceived_minutes < tolerance)
			{
				const uint32 private_car_chance = simrand(100, "void stadt_t::generate_passengers_and_mail() (private car distribution_weight?)");

				if(route_status != public_transport)
				{
					// The passengers can get to their destination by car but not by public transport.
					// Therefore, they will always use their car unless it is faster to walk and they
					// are not people who always prefer to use the car.
					if(car_perceived_minutes > walking_perceived_time && can_walk && walking_time <= walking_time_preference_threshold && private_car_chance > settings.get_always_prefer_car_percent())
					{
						// If walking is faster than taking the car, and the walking time is below passengers'
						// walking time preference threshold, passengers will walk.
						route_status = on_foot;
					}
					else
					{
						route_status = private_car;
					}
				}
				else if(private_car_chance <= settings.get_always_prefer_car_percent() || car_perceived_minutes <= best_journey_time)
				{
					route_status = private_car;
				}
			}
			else if(car_minutes != UINT32_MAX_VALUE && route_status != public_transport && route_status != on_foot)
			{
				route_status = too_slow;

				if(!too_slow_already_set && !overcrowded_already_set)
				{
					best_bad_destination = destination_pos;
 					// too_slow_already_set = true;
					// Do not set too_slow_already_set here, as will
					// prevent the passengers showing up in a "too slow"
					// graph on a subsequent station/stop.
				}
			}

			if((route_status == no_route || route_status == too_slow || route_status == overcrowded || route_status == destination_unavailable) && n < destination_count - 1)
			{
				// Do not get a new destination if there is a good status,
				// or if this is the last destination to be assigned,
				// or else entirely the wrong information will be recorded
				// below!
				current_destination = find_destination(trip, pax.get_class());
			}

		} // For loop (route_status)

		bool set_return_trip = false;
		stadt_t* destination_town;

#ifdef MULTI_THREAD
		int mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
		(void)mutex_error;
#endif

		switch(route_status)
		{
		case public_transport:
#ifdef MULTI_THREAD
			mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
#endif
			if(tolerance < UINT32_MAX_VALUE)
			{
				tolerance -= best_journey_time;
				walking_tolerance -= best_journey_time;
			}
			pax.set_origin(start_halt);
			start_halt->starte_mit_route(pax, origin_pos.get_2d());
#ifdef MULTI_THREAD
			mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
#endif
			if(city && wtyp == goods_manager_t::passengers)
			{
				city->merke_passagier_ziel(destination_pos, color_idx_to_rgb(MAP_COL_HAPPY));
			}
			set_return_trip = true;
			// create pedestrians in the near area?
			if(settings.get_random_pedestrians() && wtyp == goods_manager_t::passengers)
			{
				pedestrian_t::generate_pedestrians_at(origin_pos, units_this_step, 6000);
			}
			// We cannot do this on arrival, as the ware packets do not remember their origin building.
			// However, as for the destination, this can be set when the passengers arrive.
			if(trip == commuting_trip && first_origin)
			{
				first_origin->add_passengers_succeeded_commuting(units_this_step);
#ifdef DEBUG_MARCHETTI_CONSTANT
				if (trip_count == 0)
				{
					total_journey_times_this_month += best_journey_time;
					passengers_travelled_this_month += 1;
					if (tolerance + best_journey_time < 100)
					{
						passengers_travelled_this_month_with_tolerance_of_under_10_minutes++;
					}
				}
#endif
			}
			else if(trip == visiting_trip && first_origin)
			{
				first_origin->add_passengers_succeeded_visiting(units_this_step);
#ifdef DEBUG_MARCHETTI_CONSTANT
				if (trip_count == 0)
				{
					total_journey_times_this_month += best_journey_time;
					passengers_travelled_this_month += 1;
					if (tolerance + best_journey_time < 100)
					{
						passengers_travelled_this_month_with_tolerance_of_under_10_minutes++;
					}
				}
#endif
			}
			else if (trip == mail_trip && first_origin)
			{
				first_origin->add_mail_delivery_succeeded(units_this_step);
			}
		break;

		case private_car:

			if(tolerance < UINT32_MAX_VALUE)
			{
				tolerance -= car_perceived_minutes;
				walking_tolerance -= car_perceived_minutes;
			}

			destination_town = current_destination.type == town ? current_destination.building->get_stadt() : NULL;
			if(city)
			{
				// Make sure to normalise the destination for attractions
				const koord adjusted_destination_pos = current_destination.building->get_first_tile()->get_pos().get_2d();
				const sint32 private_cars = city->generate_private_cars(origin_pos.get_2d(), car_minutes, adjusted_destination_pos, units_this_step, packet_car_type, g_class);
				if(wtyp == goods_manager_t::passengers)
				{
					city->set_private_car_trip(units_this_step, destination_town, private_cars);
					city->merke_passagier_ziel(destination_pos, color_idx_to_rgb(MAP_COL_PRIVATECAR));
				}
				else
				{
					// Mail
					city->add_transported_mail(units_this_step);
				}
			}

			set_return_trip = true;
			pax.set_zielpos(current_destination.location);
			// We cannot do this on arrival, as the ware packets do not remember their origin building.
			if(trip == commuting_trip)
			{
				first_origin->add_passengers_succeeded_commuting(units_this_step);
#ifdef DEBUG_MARCHETTI_CONSTANT
				if (trip_count == 0)
				{
					total_journey_times_this_month += best_journey_time;
					passengers_travelled_this_month += 1;
					if (tolerance + best_journey_time < 100)
					{
						passengers_travelled_this_month_with_tolerance_of_under_10_minutes++;
					}
				}
#endif
			}
			else if(trip == visiting_trip)
			{
				first_origin->add_passengers_succeeded_visiting(units_this_step);
#ifdef DEBUG_MARCHETTI_CONSTANT
				if (trip_count == 0)
				{
					total_journey_times_this_month += best_journey_time;
					passengers_travelled_this_month += 1;
					if (tolerance + best_journey_time < 100)
					{
						passengers_travelled_this_month_with_tolerance_of_under_10_minutes++;
					}
				}
#endif
			}
			else if(trip == mail_trip)
			{
				first_origin->add_mail_delivery_succeeded(units_this_step);
			}
#ifdef MULTI_THREAD
			mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
#endif
			add_to_waiting_list(pax, origin_pos.get_2d());
#ifdef MULTI_THREAD
			mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
#endif
			break;

		case on_foot:

			pax.set_zielpos(current_destination.location);

			if(tolerance < UINT32_MAX_VALUE)
			{
				tolerance -= walking_time;
				walking_tolerance -= walking_time;
			}

			// Walking passengers are not marked as "happy", as the player has not made them happy.

			if(settings.get_random_pedestrians() && wtyp == goods_manager_t::passengers)
			{
				pedestrian_t::generate_pedestrians_at(origin_pos, units_this_step, get_seconds_to_ticks(walking_time * 6));
			}

			if(city)
			{
				if(wtyp == goods_manager_t::passengers)
				{
					city->merke_passagier_ziel(destination_pos, color_idx_to_rgb(MAP_COL_WALKED));
					city->add_walking_passengers(units_this_step);
				}
				else
				{
					// Mail
					city->add_transported_mail(units_this_step);
				}
			}
			set_return_trip = true;

			// We cannot do this on arrival, as the ware packets do not remember their origin building.
			if(trip == commuting_trip)
			{
				first_origin->add_passengers_succeeded_commuting(units_this_step);
#ifdef DEBUG_MARCHETTI_CONSTANT
				if (trip_count == 0)
				{
					total_journey_times_this_month += best_journey_time;
					passengers_travelled_this_month += 1;
					if (tolerance + best_journey_time < 100)
					{
						passengers_travelled_this_month_with_tolerance_of_under_10_minutes++;
					}
				}
#endif
			}
			else if(trip == visiting_trip)
			{
				first_origin->add_passengers_succeeded_visiting(units_this_step);
#ifdef DEBUG_MARCHETTI_CONSTANT
				if (trip_count == 0)
				{
					total_journey_times_this_month += best_journey_time;
					passengers_travelled_this_month += 1;
					if (tolerance + best_journey_time < 100)
					{
						passengers_travelled_this_month_with_tolerance_of_under_10_minutes++;
					}
				}
#endif
			}
			else if (trip == mail_trip)
			{
				first_origin->add_mail_delivery_succeeded(units_this_step);
			}
#ifdef MULTI_THREAD
			mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);

			// Prevent deadlocks because of double-locking:
			// there is already a mutex lock in the add_to_waiting_list
#endif
			add_to_waiting_list(pax, origin_pos.get_2d());
			// Do nothing if trip == mail.
#ifdef MULTI_THREAD
			mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
			assert(mutex_error == 0);
#endif
			break;

		case overcrowded:

			if(city && wtyp == goods_manager_t::passengers)
			{
				city->merke_passagier_ziel(best_bad_destination, color_idx_to_rgb(MAP_COL_OVERCROWDED));
			}
#ifdef MULTI_THREAD
			if(start_halts[passenger_generation_thread_number].get_count() > 0)
			{
				start_halt = start_halts[passenger_generation_thread_number].get_element(best_bad_start_halt).halt;
#else
			if (start_halts.get_count() > 0)
			{
				start_halt = start_halts[best_bad_start_halt].halt;
#endif
				if(start_halt.is_bound())
				{
					start_halt->add_pax_unhappy(units_this_step);
				}
			}

			break;

		case too_slow:
			if(city && wtyp == goods_manager_t::passengers)
			{
				if(car_minutes >= best_journey_time && best_journey_time < UINT32_MAX_VALUE)
				{
					city->merke_passagier_ziel(best_bad_destination, color_idx_to_rgb(MAP_COL_TOO_SLOW));
				}
				else if(car_minutes < UINT32_MAX_VALUE)
				{
					city->merke_passagier_ziel(best_bad_destination, color_idx_to_rgb(MAP_COL_TOO_SLOW_USE_PRIVATECAR));
				}
				else
				{
					// This should not occur but occasionally does.
					goto no_route;
				}
			}
#ifdef MULTI_THREAD
			if(too_slow_already_set && !start_halts[passenger_generation_thread_number].empty())
			{
				// This will be dud for a private car trip.
				start_halt = start_halts[passenger_generation_thread_number].get_element(best_bad_start_halt).halt;
			}
#else
			if (too_slow_already_set && !start_halts.empty())
			{
				// This will be dud for a private car trip.
				start_halt = start_halts[best_bad_start_halt].halt;
			}
#endif
			if(start_halt.is_bound() && best_journey_time < UINT32_MAX_VALUE)
			{
				start_halt->add_pax_too_slow(units_this_step);
			}
			break;

		case no_route:
		case destination_unavailable:
		default:
no_route:
			if(city && wtyp == goods_manager_t::passengers)
			{
				if(route_status == destination_unavailable)
				{
					city->merke_passagier_ziel(first_destination.location, color_idx_to_rgb(MAP_COL_UNAVAILABLE));
				}
				else
				{
					city->merke_passagier_ziel(first_destination.location, color_idx_to_rgb(MAP_COL_NOROUTE));
				}
			}
#ifdef MULTI_THREAD
			if(route_status != destination_unavailable && start_halts[passenger_generation_thread_number].get_count() > 0)
			{
				start_halt = start_halts[passenger_generation_thread_number].get_element(best_bad_start_halt).halt;
#else
			if (route_status != destination_unavailable && start_halts.get_count() > 0)
			{
				start_halt = start_halts[best_bad_start_halt].halt;
#endif
				if(start_halt.is_bound())
				{
					if (trip == mail_trip)
					{
						start_halt->add_mail_no_route(units_this_step);
					}
					else
					{
						start_halt->add_pax_no_route(units_this_step);
					}
				}
			}
		};

#ifdef MULTI_THREAD
		mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
		assert(mutex_error == 0);
#endif
#ifdef FORBID_RETURN_TRIPS
		if(false)
#else
		if(set_return_trip)
#endif
		{
			// Calculate a return journey
			// This comes most of the time for free and also balances the flows of passengers to and from any given place.

			// NOTE: This currently does not re-do the whole start/end stop search done on the way out. This saves time, but might
			// cause anomalies with substantially asymmetric routes. Reconsider this some time.

			// Because passengers/mail now register as transported on delivery, these are needed
			// here to keep an accurate record of the proportion transported.
			stadt_t* const destination_town = get_city(current_destination.location);
			if(destination_town)
			{
#ifndef FORBID_SET_GENERATED_PASSENGERS
#ifdef MULTI_THREAD
				mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
#endif
				destination_town->set_generated_passengers(units_this_step, history_type + 1);
#ifdef MULTI_THREAD
				mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
#endif
#endif
			}
			else if(city)
			{
#ifndef FORBID_SET_GENERATED_PASSENGERS
#ifdef MULTI_THREAD
				mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
#endif
				city->set_generated_passengers(units_this_step, history_type + 1);
#ifdef MULTI_THREAD
				mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
#endif
#endif
				// Cannot add success figures for buildings here as cannot get a building from a koord.
				// However, this should not matter much, as equally not recording generated passengers
				// for all return journeys should still show accurate percentages overall.
			}

			ret_halt = pax.get_ziel();
			// Those who have driven out have to take thier cars back regardless of whether public transport is better - do not check again.
			bool return_in_private_car = route_status == private_car;
			bool return_on_foot = route_status == on_foot;

			if (!return_in_private_car && !return_on_foot)
			{
				if (!ret_halt.is_bound())
				{
#ifdef FORBID_SWITCHING_TO_RETURN_ON_FOOT
					if (false)
#else
					if (walking_time <= tolerance)
#endif
					{
						return_on_foot = true;
						goto return_on_foot;
					}
					else
					{
						// If the passengers cannot return, do not record them as having returned.
						continue;
					}
				}

				bool found_alternative_return_route = false;

				// Now try to add them to the target halt
				const bool return_halt_is_overcrowded = ret_halt->is_overcrowded(wtyp->get_index());

				bool direct_return_available = false;
				ware_t return_passengers(wtyp, ret_halt);
				return_passengers.set_class(pax.get_class());

#ifndef FORBID_FIND_ROUTE_FOR_RETURNING_PASSENGERS_1
				return_passengers.menge = units_this_step;
				// Overcrowding at the origin stop does not prevent a return to this stop.
				// best_bad_start_halt is actually the best start halt irrespective of overcrowding:
				// if the start halt is not overcrowded, this will be the actual start halt.
#ifdef MULTI_THREAD
				return_passengers.set_ziel(start_halts[passenger_generation_thread_number].get_element(best_bad_start_halt).halt);
#else
				return_passengers.set_ziel(start_halts[best_bad_start_halt].halt);
#endif
				return_passengers.set_zielpos(origin_pos.get_2d());
				return_passengers.is_commuting_trip = trip == commuting_trip;
				return_passengers.comfort_preference_percentage = pax.comfort_preference_percentage;

				// Passengers will always use the same return route as the route out if available.
				// (Passengers in real life are lazy, and this reduces compuational load)
				// We still need to do this even if the return halt is overcrowded so that we can
				// have accurate statistics.
				direct_return_available = ret_halt->find_route(return_passengers) < UINT32_MAX_VALUE;
#endif
				if (!direct_return_available)
				{
					// Try to return to one of the other halts near the origin (now the destination)
					uint32 return_journey_time = UINT32_MAX;
#ifdef MULTI_THREAD
					for(auto const nearby_halt : start_halts[passenger_generation_thread_number])
#else
					for(auto const nearby_halt : start_halts)
#endif
					{
						halthandle_t test_halt = nearby_halt.halt;
						haltestelle_t::connexion* cnx = test_halt->get_connexions(wtyp->get_catg_index(), return_passengers.get_class())->get(ret_halt);
						const uint32 jt = cnx ? cnx->journey_time : UINT32_MAX_VALUE;

						if (test_halt->is_enabled(wtyp) && (ret_halt == test_halt || jt < return_journey_time))
						{
							found_alternative_return_route = true;
							return_journey_time = jt;
							start_halt = test_halt;
						}
					}
				}

				bool can_return = direct_return_available;

				// Only mark the passengers as being unable to get to their
				// destination due to overcrowding if they could get to
				// their destination if the stop were not overcrowded.
				if(direct_return_available || found_alternative_return_route)
				{
					if (!direct_return_available)
					{
						return_passengers.set_ziel(start_halt);

#ifndef FORBID_FIND_ROUTE_FOR_RETURNING_PASSENGERS_2
						can_return = ret_halt->find_route(return_passengers) < UINT32_MAX_VALUE;
					}
#endif
					if (can_return)
					{
						if (!return_halt_is_overcrowded)
						{
#ifndef FORBID_STARTE_MIT_ROUTE_FOR_RETURNING_PASSENGERS
							ret_halt->starte_mit_route(return_passengers, pax.get_zielpos());
#endif
							if (current_destination.type == factory && (trip == commuting_trip || trip == mail_trip))
							{
								// This is somewhat anomalous, as we are recording that the passengers have departed, not arrived, whereas for cities, we record
								// that they have successfully arrived. However, this is not easy to implement for factories, as passengers do not store their ultimate
								// origin, so the origin factory is not known by the time that the passengers reach the end of their journey.
#ifdef MULTI_THREAD
								mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
								assert(mutex_error == 0);
#endif
								if (trip == mail_trip)
								{
									current_destination.building->get_fabrik()->book_stat(units_this_step, FAB_MAIL_DEPARTED);
								}
#ifdef MULTI_THREAD
								mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
								assert(mutex_error == 0);
#endif
							}
						}
						else
						{
							// Return halt crowded. Either return on foot or mark unhappy.
							if (walking_time <= tolerance)
							{
								return_on_foot = true;
							}
							else
							{
#ifdef MULTI_THREAD
								mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
								assert(mutex_error == 0);
#endif
								ret_halt->add_pax_unhappy(units_this_step);
#ifdef MULTI_THREAD
								mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
								assert(mutex_error == 0);
#endif
							}
						}
					}
				}
				else
				{
					// No route back by public transport.
					// Either walk or mark as no route.
					if(walking_time <= tolerance)
					{
						return_on_foot = true;
					}
					else
					{
#ifdef MULTI_THREAD
						mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
						assert(mutex_error == 0);
#endif
						ret_halt->add_pax_no_route(units_this_step);
#ifdef MULTI_THREAD
						mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
						assert(mutex_error == 0);
#endif
					}
				}
			}

			if(return_in_private_car)
			{
#ifdef MULTI_THREAD
				mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
#endif
				if(car_minutes < UINT32_MAX_VALUE)
				{
					// Do not check tolerance, as they must come back!
					if(wtyp == goods_manager_t::passengers)
					{
						if(destination_town)
						{
							destination_town->set_private_car_trip(units_this_step, city, 0);
						}
						else
						{
							// Industry, attraction or local
							city->set_private_car_trip(units_this_step, NULL, 0);
						}
					}
					else
					{
						// Mail
						if(destination_town)
						{
							destination_town->add_transported_mail(units_this_step);
						}
						else if(city)
						{
							city->add_transported_mail(units_this_step);
						}
					}
					const grund_t* gr_origin = lookup(origin_pos);
					koord adjusted_return_pos = origin_pos.get_2d();
					if (gr_origin)
					{
						const gebaeude_t* gb_origin = gr_origin->get_building();
						if (gb_origin)
						{
							adjusted_return_pos = gb_origin->get_first_tile()->get_pos().get_2d();
						}
					}

					city->generate_private_cars(current_destination.location, car_minutes, adjusted_return_pos, units_this_step, packet_car_type, g_class);
					if(current_destination.type == factory && trip == mail_trip)
					{
						current_destination.building->get_fabrik()->book_stat(units_this_step, FAB_MAIL_DEPARTED);
					}
				}
				else
				{
					if(ret_halt.is_bound())
					{
						ret_halt->add_pax_no_route(units_this_step);
					}
					if(city)
					{
						city->merke_passagier_ziel(origin_pos.get_2d(), color_idx_to_rgb(MAP_COL_NOROUTE));
					}
				}
#ifdef MULTI_THREAD
				mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
#endif
			}
return_on_foot:
			if(return_on_foot)
			{
#ifdef MULTI_THREAD
				mutex_error = pthread_mutex_lock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
#endif
				if(wtyp == goods_manager_t::passengers)
				{
					if (settings.get_random_pedestrians())
					{
						koord3d destination_pos_3d;
						destination_pos_3d.x = destination_pos.x;
						destination_pos_3d.y = destination_pos.y;
						destination_pos_3d.z = lookup_hgt(destination_pos);
						pedestrian_t::generate_pedestrians_at(destination_pos_3d, units_this_step, get_seconds_to_ticks(walking_time * 6));
					}
					if(destination_town)
					{
						destination_town->add_walking_passengers(units_this_step);
					}
					else if(city)
					{
						// Local, attraction or industry.
						city->merke_passagier_ziel(origin_pos.get_2d(), color_idx_to_rgb(MAP_COL_WALKED));
						city->add_walking_passengers(units_this_step);
					}
				}
				else
				{
					// Mail
					if(destination_town)
					{
						destination_town->add_transported_mail(units_this_step);
					}
					else if(city)
					{
						city->add_transported_mail(units_this_step);
					}
				}
				if(current_destination.type == factory && trip == mail_trip)
				{
					current_destination.building->get_fabrik()->book_stat(units_this_step, FAB_MAIL_DEPARTED);
				}
#ifdef MULTI_THREAD
				mutex_error = pthread_mutex_unlock(&karte_t::step_passengers_and_mail_mutex);
				assert(mutex_error == 0);
#endif
			}

		} // Set return trip
	} // Onward journeys (for loop)

	return (sint32)units_this_step;
}

karte_t::destination karte_t::find_destination(trip_type trip, uint8 g_class)
{
	destination current_destination;
	current_destination.type = karte_t::invalid;
	gebaeude_t* gb;

	switch(trip)
	{
	case commuting_trip:
		gb = pick_any_weighted(commuter_targets[g_class]);
		break;

	case visiting_trip:
		gb = pick_any_weighted(visitor_targets[g_class]);
		break;

	default:
	case mail_trip:
		gb = pick_any_weighted(mail_origins_and_targets);
	};
	if(!gb)
	{
		// Might happen if the relevant collection object is empty.
		current_destination.location = koord::invalid;
		return current_destination;
	}

	current_destination.location = gb->get_pos().get_2d();
	current_destination.building = gb;

	// Add the correct object type.
	fabrik_t* const fab = gb->get_fabrik();
	stadt_t* const city = gb->get_stadt();
	if(fab)
	{
		current_destination.type = karte_t::factory;
	}
	else if(city)
	{
		current_destination.type = karte_t::town;
	}
	else // Attraction (out of town)
	{
		current_destination.type = karte_t::attraction;
	}

	return current_destination;
}


// recalculates world statistics for older versions
void karte_t::restore_history()
{
	last_month_bev = -1;
	for(  int m=12-1;  m>0;  m--  ) {
		// now step all towns
		sint64 bev=0;
		sint64 total_pas = 1, trans_pas = 0;
		sint64 total_mail = 1, trans_mail = 0;
		sint64 total_goods = 1, supplied_goods = 0;
		for(auto const i : cities)
		{
			bev            += i->get_finance_history_month(m, HIST_CITIZENS);
			trans_pas      += i->get_finance_history_month(m, HIST_PAS_TRANSPORTED);
			trans_pas      += i->get_finance_history_month(m, HIST_PAS_WALKED);
			trans_pas      += i->get_finance_history_month(m, HIST_CITYCARS);
			total_pas      += i->get_finance_history_month(m, HIST_PAS_GENERATED);
			trans_mail     += i->get_finance_history_month(m, HIST_MAIL_TRANSPORTED);
			total_mail     += i->get_finance_history_month(m, HIST_MAIL_GENERATED);
			supplied_goods += i->get_finance_history_month(m, HIST_GOODS_RECEIVED);
			total_goods    += i->get_finance_history_month(m, HIST_GOODS_NEEDED);
		}

		// the inhabitants stuff
		if(last_month_bev == -1) {
			last_month_bev = bev;
		}
		finance_history_month[m][WORLD_GROWTH] = bev-last_month_bev;
		finance_history_month[m][WORLD_CITIZENS] = bev;
		last_month_bev = bev;

		// transportation ratio and total number
		finance_history_month[m][WORLD_PAS_RATIO] = (10000*trans_pas)/total_pas;
		finance_history_month[m][WORLD_PAS_GENERATED] = total_pas-1;
		finance_history_month[m][WORLD_MAIL_RATIO] = (10000*trans_mail)/total_mail;
		finance_history_month[m][WORLD_MAIL_GENERATED] = total_mail-1;
		finance_history_month[m][WORLD_GOODS_RATIO] = (10000*supplied_goods)/total_goods;
	}

	// update total transported, including passenger and mail
	for(  int m=min(MAX_WORLD_HISTORY_MONTHS,MAX_PLAYER_HISTORY_MONTHS)-1;  m>0;  m--  ) {
		// No longer available due to different units
		finance_history_month[m][WORLD_TRANSPORTED_GOODS] = 0;
	}

	sint64 bev_last_year = -1;
	for(  int y=min(MAX_WORLD_HISTORY_YEARS,MAX_CITY_HISTORY_YEARS)-1;  y>0;  y--  ) {
		// now step all towns (to generate passengers)
		sint64 bev=0;
		sint64 total_pas_year = 1, trans_pas_year = 0;
		sint64 total_mail_year = 1, trans_mail_year = 0;
		sint64 total_goods_year = 1, supplied_goods_year = 0;
		for(auto const i : cities) {
			bev                 += i->get_finance_history_year(y, HIST_CITIZENS);
			trans_pas_year      += i->get_finance_history_year(y, HIST_PAS_TRANSPORTED);
			trans_pas_year      += i->get_finance_history_year(y, HIST_PAS_WALKED);
			trans_pas_year      += i->get_finance_history_year(y, HIST_CITYCARS);
			total_pas_year      += i->get_finance_history_year(y, HIST_PAS_GENERATED);
			trans_mail_year     += i->get_finance_history_year(y, HIST_MAIL_TRANSPORTED);
			total_mail_year     += i->get_finance_history_year(y, HIST_MAIL_GENERATED);
			supplied_goods_year += i->get_finance_history_year(y, HIST_GOODS_RECEIVED);
			total_goods_year    += i->get_finance_history_year(y, HIST_GOODS_NEEDED);
		}

		// the inhabitants stuff
		if(bev_last_year == -1) {
			bev_last_year = bev;
		}
		finance_history_year[y][WORLD_GROWTH] = bev-bev_last_year;
		finance_history_year[y][WORLD_CITIZENS] = bev;
		bev_last_year = bev;

		// transportation ratio and total number
		finance_history_year[y][WORLD_PAS_RATIO] = (10000*trans_pas_year)/total_pas_year;
		finance_history_year[y][WORLD_PAS_GENERATED] = total_pas_year-1;
		finance_history_year[y][WORLD_MAIL_RATIO] = (10000*trans_mail_year)/total_mail_year;
		finance_history_year[y][WORLD_MAIL_GENERATED] = total_mail_year-1;
		finance_history_year[y][WORLD_GOODS_RATIO] = (10000*supplied_goods_year)/total_goods_year;
	}

	for(  int y=min(MAX_WORLD_HISTORY_YEARS,MAX_CITY_HISTORY_YEARS)-1;  y>0;  y--  ) {
		// No longer available due to different units
		finance_history_year[y][WORLD_TRANSPORTED_GOODS] = 0;
	}
	// fix current month/year
	update_history();
}


void karte_t::update_history()
{
	finance_history_year[0][WORLD_CONVOIS] = finance_history_month[0][WORLD_CONVOIS] = convoi_array.get_count();
	finance_history_year[0][WORLD_FACTORIES] = finance_history_month[0][WORLD_FACTORIES] = fab_list.get_count();

	// now step all towns (to generate passengers)
	sint64 bev = 0;
	sint64 jobs = 0;
	sint64 visitor_demand = 0;
	sint64 total_pas = 1, trans_pas = 0;
	sint64 total_mail = 1, trans_mail = 0;
	sint64 total_goods = 1, supplied_goods = 0;
	sint64 total_pas_year = 1, trans_pas_year = 0;
	sint64 total_mail_year = 1, trans_mail_year = 0;
	sint64 total_goods_year = 1, supplied_goods_year = 0;
	for(auto const i : cities) {
		bev							+= i->get_finance_history_month(0, HIST_CITIZENS);
		jobs						+= i->get_finance_history_month(0, HIST_JOBS);
		visitor_demand				+= i->get_finance_history_month(0, HIST_VISITOR_DEMAND);
		trans_pas					+= i->get_finance_history_month(0, HIST_PAS_TRANSPORTED);
		trans_pas					+= i->get_finance_history_month(0, HIST_PAS_WALKED);
		trans_pas					+= i->get_finance_history_month(0, HIST_CITYCARS);
		total_pas					+= i->get_finance_history_month(0, HIST_PAS_GENERATED);
		trans_mail					+= i->get_finance_history_month(0, HIST_MAIL_TRANSPORTED);
		total_mail					+= i->get_finance_history_month(0, HIST_MAIL_GENERATED);
		supplied_goods				+= i->get_finance_history_month(0, HIST_GOODS_RECEIVED);
		total_goods					+= i->get_finance_history_month(0, HIST_GOODS_NEEDED);
		trans_pas_year				+= i->get_finance_history_year( 0, HIST_PAS_TRANSPORTED);
		trans_pas_year				+= i->get_finance_history_year( 0, HIST_PAS_WALKED);
		trans_pas_year				+= i->get_finance_history_year( 0, HIST_CITYCARS);
		total_pas_year				+= i->get_finance_history_year( 0, HIST_PAS_GENERATED);
		trans_mail_year				+= i->get_finance_history_year( 0, HIST_MAIL_TRANSPORTED);
		total_mail_year				+= i->get_finance_history_year( 0, HIST_MAIL_GENERATED);
		supplied_goods_year			+= i->get_finance_history_year( 0, HIST_GOODS_RECEIVED);
		total_goods_year			+= i->get_finance_history_year( 0, HIST_GOODS_NEEDED);
	}

	finance_history_month[0][WORLD_GROWTH] = bev - last_month_bev;
	finance_history_year[0][WORLD_GROWTH] = bev - (finance_history_year[1][WORLD_CITIZENS]==0 ? finance_history_month[0][WORLD_CITIZENS] : finance_history_year[1][WORLD_CITIZENS]);

	// the inhabitants stuff
	finance_history_year[0][WORLD_TOWNS] = finance_history_month[0][WORLD_TOWNS] = cities.get_count();
	finance_history_year[0][WORLD_CITIZENS] = finance_history_month[0][WORLD_CITIZENS] = bev;
	finance_history_year[0][WORLD_JOBS] = finance_history_month[0][WORLD_JOBS] = jobs;
	finance_history_year[0][WORLD_VISITOR_DEMAND] = finance_history_month[0][WORLD_VISITOR_DEMAND] = visitor_demand;
	finance_history_month[0][WORLD_GROWTH] = bev - last_month_bev;
	finance_history_year[0][WORLD_GROWTH] = bev - (finance_history_year[1][WORLD_CITIZENS] == 0 ? finance_history_month[0][WORLD_CITIZENS] : finance_history_year[1][WORLD_CITIZENS]);

	// transportation ratio and total number
	finance_history_month[0][WORLD_PAS_RATIO] = (10000*trans_pas)/total_pas;
	finance_history_month[0][WORLD_PAS_GENERATED] = total_pas-1;
	finance_history_month[0][WORLD_MAIL_RATIO] = (10000*trans_mail)/total_mail;
	finance_history_month[0][WORLD_MAIL_GENERATED] = total_mail-1;
	finance_history_month[0][WORLD_GOODS_RATIO] = (10000*supplied_goods)/total_goods;

	finance_history_year[0][WORLD_PAS_RATIO] = (10000*trans_pas_year)/total_pas_year;
	finance_history_year[0][WORLD_PAS_GENERATED] = total_pas_year-1;
	finance_history_year[0][WORLD_MAIL_RATIO] = (10000*trans_mail_year)/total_mail_year;
	finance_history_year[0][WORLD_MAIL_GENERATED] = total_mail_year-1;
	finance_history_year[0][WORLD_GOODS_RATIO] = (10000*supplied_goods_year)/total_goods_year;

	// update total transported goods, NOT including passenger and mail
	sint64 transported = 0;
	sint64 transported_year = 0;
	for(  uint i=0;  i<MAX_PLAYER_COUNT;  i++ ) {
		if(  players[i]!=NULL  ) {
			players[i]->get_finance()->calc_finance_history();
			transported += players[i]->get_finance()->get_history_veh_month( TT_ALL, 0, ATV_TRANSPORTED_GOOD );
			transported_year += players[i]->get_finance()->get_history_veh_year( TT_ALL, 0, ATV_TRANSPORTED_GOOD );
		}
	}
	finance_history_month[0][WORLD_TRANSPORTED_GOODS] = transported;
	finance_history_year[0][WORLD_TRANSPORTED_GOODS] = transported_year;

	// Find the global average car ownership.
	// TODO: Consider whether we need separate graphs for each class of passenger here.

	sint64 average_car_ownership_percent = 0;

	for (uint8 i = 0; i < goods_manager_t::passengers->get_number_of_classes(); i++)
	{
		average_car_ownership_percent += get_private_car_ownership(get_timeline_year_month(), i);
	}
	average_car_ownership_percent /= goods_manager_t::passengers->get_number_of_classes();

	finance_history_month[0][WORLD_CAR_OWNERSHIP] = average_car_ownership_percent;


	// Average the annual figure
	sint64 car_ownership_sum = 0;
	for(uint8 months = 0; months < MAX_WORLD_HISTORY_MONTHS; months ++)
	{
		car_ownership_sum += finance_history_month[months][WORLD_CAR_OWNERSHIP];
	}
	finance_history_year[0][WORLD_CAR_OWNERSHIP] = car_ownership_sum / MAX_WORLD_HISTORY_MONTHS;
}


static sint8 median( sint8 a, sint8 b, sint8 c )
{
#if 0
	if(  a==b  ||  a==c  ) {
		return a;
	}
	else if(  b==c  ) {
		return b;
	}
	else {
		// noting matches
//		return (3*128+1 + a+b+c)/3-128;
		return -128;
	}
#elif 0
	if(  a<=b  ) {
		return b<=c ? b : max(a,c);
	}
	else {
		return b>c ? b : min(a,c);
	}
#else
		return (6*128+3 + a+a+b+b+c+c)/6-128;
#endif
}


uint8 karte_t::recalc_natural_slope( const koord k, sint8 &new_height ) const
{
	grund_t *gr = lookup_kartenboden(k);
	if(!gr) {
		return slope_t::flat;
	}
	else {
		const sint8 max_hdiff = ground_desc_t::double_grounds ? 2 : 1;

		sint8 corner_height[4];

		// get neighbour corner heights
		sint8 neighbour_height[8][4];
		get_neighbour_heights( k, neighbour_height );

		//check whether neighbours are foundations
		bool neighbour_fundament[8];
		for(  int i = 0;  i < 8;  i++  ) {
			grund_t *gr2 = lookup_kartenboden( k + koord::neighbours[i] );
			neighbour_fundament[i] = (gr2  &&  gr2->get_typ() == grund_t::fundament);
		}

		for(  uint8 i = 0;  i < 4;  i++  ) { // 0 = sw, 1 = se etc.
			// corner_sw (i=0): tests vs neighbour 1:w (corner 2 j=1),2:sw (corner 3) and 3:s (corner 4)
			// corner_se (i=1): tests vs neighbour 3:s (corner 3 j=2),4:se (corner 4) and 5:e (corner 1)
			// corner_ne (i=2): tests vs neighbour 5:e (corner 4 j=3),6:ne (corner 1) and 7:n (corner 2)
			// corner_nw (i=3): tests vs neighbour 7:n (corner 1 j=0),0:nw (corner 2) and 1:w (corner 3)

			sint16 median_height = 0;
			uint8 natural_corners = 0;
			for(  int j = 1;  j < 4;  j++  ) {
				if(  !neighbour_fundament[(i * 2 + j) & 7]  ) {
					natural_corners++;
					median_height += neighbour_height[(i * 2 + j) & 7][(i + j) & 3];
				}
			}
			switch(  natural_corners  ) {
				case 1: {
					corner_height[i] = (sint8)median_height;
					break;
				}
				case 2: {
					corner_height[i] = median_height >> 1;
					break;
				}
				default: {
					// take the average of all 3 corners (if no natural corners just use the artificial ones anyway)
					corner_height[i] = median( neighbour_height[(i * 2 + 1) & 7][(i + 1) & 3], neighbour_height[(i * 2 + 2) & 7][(i + 2) & 3], neighbour_height[(i * 2 + 3) & 7][(i + 3) & 3] );
					break;
				}
			}
		}

		// new height of that tile ...
		sint8 min_height = min( min( corner_height[0], corner_height[1] ), min( corner_height[2], corner_height[3] ) );
		sint8 max_height = max( max( corner_height[0], corner_height[1] ), max( corner_height[2], corner_height[3] ) );
		/* check for an artificial slope on a steep sidewall */
		bool not_ok = abs( max_height - min_height ) > max_hdiff  ||  min_height == -128;

		sint8 old_height = gr->get_hoehe();
		new_height = min_height;

		// now we must make clear, that there is no ground above/below the slope
		if(  old_height!=new_height  ) {
			not_ok |= lookup(koord3d(k,new_height))!=NULL;
			if(  old_height > new_height  ) {
				not_ok |= lookup(koord3d(k,old_height-1))!=NULL;
			}
			if(  old_height < new_height  ) {
				not_ok |= lookup(koord3d(k,old_height+1))!=NULL;
			}
		}

		if(  not_ok  ) {
			/* difference too high or ground above/below
			 * we just keep it as it was ...
			 */
			new_height = old_height;
			return gr->get_grund_hang();
		}

		const sint16 d1 = min( corner_height[0] - new_height, max_hdiff );
		const sint16 d2 = min( corner_height[1] - new_height, max_hdiff );
		const sint16 d3 = min( corner_height[2] - new_height, max_hdiff );
		const sint16 d4 = min( corner_height[3] - new_height, max_hdiff );
		return encode_corners(d1, d2, d3, d4);
	}
	return 0;
}


uint8 karte_t::calc_natural_slope( const koord k ) const
{
	if(is_within_grid_limits(k.x, k.y)) {

		const sint8 * p = &grid_hgts[k.x + k.y*(sint32)(get_size().x+1)];

		const int h1 = *p;
		const int h2 = *(p+1);
		const int h3 = *(p+get_size().x+2);
		const int h4 = *(p+get_size().x+1);

		const int mini = min(min(h1,h2), min(h3,h4));

		const int d1=h1-mini;
		const int d2=h2-mini;
		const int d3=h3-mini;
		const int d4=h4-mini;

		return encode_corners(d4, d3, d2, d1);
	}
	return 0;
}


bool karte_t::is_water(koord k, koord dim) const
{
	koord k_check;
	for(  k_check.x = k.x;  k_check.x < k.x + dim.x;  k_check.x++  ) {
		for(  k_check.y = k.y;  k_check.y < k.y + dim.y;  k_check.y++  ) {
			if(  !is_within_grid_limits( k_check + koord(1, 1) )  ||  max_hgt(k_check) > get_water_hgt(k_check)  ) {
				return false;
			}
		}
	}
	return true;
}


bool karte_t::square_is_free(koord k, sint16 w, sint16 h, int *last_y, climate_bits cl, uint16 regions_allowed, uint16 height) const
{
	if(k.x < 0  ||  k.y < 0  ||  k.x+w > get_size().x || k.y+h > get_size().y) {
		return false;
	}

	grund_t *gr = lookup_kartenboden(k);
	const sint16 platz_h = gr->get_grund_hang() ? max_hgt(k) : gr->get_hoehe();	// remember the max height of the first tile

	koord k_check;
	for(k_check.y=k.y+h-1; k_check.y>=k.y; k_check.y--)
	{
		for(k_check.x=k.x; k_check.x<k.x+w; k_check.x++)
		{
			const grund_t *gr = lookup_kartenboden(k_check);

			uint8 test_region = get_region(k_check);


			if ((1 << test_region & regions_allowed) == 0) //((regions_allowed & (1 << test_region + 1)) == 0)
			{
				return false;
			}

			// we can built, if: max height all the same, everything removable and no buildings there
			slope_t::type slope = gr->get_grund_hang();
			sint8 max_height = gr->get_hoehe() + slope_t::max_diff(slope);

			climate test_climate = get_climate(k_check);
			if(  cl & (1 << water_climate)  &&  test_climate != water_climate  )
			{
				bool neighbour_water = false;
				for(int i=0; i<8  &&  !neighbour_water; i++)
				{
					if(  is_within_limits(k_check + koord::neighbours[i])  &&  get_climate( k_check + koord::neighbours[i] ) == water_climate  )
					{
						neighbour_water = true;
					}
				}
				if(  neighbour_water  )
				{
					test_climate = water_climate;
				}
			}
			if(  (height >= max_height && (platz_h != max_height  ||  !gr->ist_natur()))  ||  gr->kann_alle_obj_entfernen(NULL) != NULL  ||
			     (cl & (1 << test_climate)) == 0  ||  ( slope && (lookup( gr->get_pos()+koord3d(0,0,1) ) ||
			     (slope_t::max_diff(slope)==2 && lookup( gr->get_pos()+koord3d(0,0,2) )) ))  )
			{
				if(  last_y  )
				{
					*last_y = k_check.y;
				}
				return false;
			}
		}
	}
	return true;
}


slist_tpl<koord> *karte_t::find_squares(sint16 w, sint16 h, sint16 edge_avoidance, climate_bits cl, uint16 regions_allowed, sint16 old_x, sint16 old_y) const
{
	slist_tpl<koord> * list = new slist_tpl<koord>();
	koord start;
	int last_y;

	// The parameter edge_avoidance is a number of tiles to keep away from the edge of the map.
	// The entire square must not be within the "buffer zone" at the edge of the map.
	// This is because it can be annoying to have cities crushed against the game border.
	//
	// Note that the parameters old_x and old_y are used only for enlarge_map (otherwise they're 0)
	//
	// -- Nathanael Nerode

	// Need to do SIGNED math.
	// Note: may be larger than map size, this is OK, caught by the for loop condition
	sint16 lowest_x = (sint16)0 + edge_avoidance;
	sint16 lowest_y = (sint16)0 + edge_avoidance;
	// Note: may be negative, this is OK, caught by the for loop condition
	sint16 highest_x_plus_one = get_size().x - edge_avoidance - w;
	sint16 highest_y_plus_one = get_size().y - edge_avoidance - h;

	// Expansion: areas formerly avoided because at map lower/right edge, aren't at map edge any more
	// So it's OK to add new cities to this former-edge part of the map *now*
	// However, don't find spaces in the left/top buffer zone of the map
	sint16 lowest_expansion_x = (sint16) max(old_x - edge_avoidance, lowest_x);
	sint16 lowest_expansion_y = (sint16) max(old_y - edge_avoidance, lowest_y);


DBG_DEBUG("karte_t::finde_plaetze()","for size (%i,%i) in map (%i,%i)",w,h,get_size().x,get_size().y );
	for(start.x = lowest_x; start.x < highest_x_plus_one; start.x++) {
		for(start.y = start.x < lowest_expansion_x ? lowest_expansion_y : lowest_y; start.y < highest_y_plus_one; start.y++) {
			if(square_is_free(start, w, h, &last_y, cl, regions_allowed)) {
				list->insert(start);
			}
			else {
				// Optimized for larger fields
				// The idea: if the bottom row doesn't work in 2x2,
				// we can continue 2 deeper - V. Meyer
				start.y = last_y;
			}
		}
	}
	return list;
}


/**
 * Play a sound, but only if near enough.
 * Sounds are muted by distance and clipped completely if too far away.
 */
bool karte_t::play_sound_area_clipped(koord const k, uint16 const idx, sound_type_t type, waytype_t cooldown_type )
{
	if (cooldown_type < 0)
	{
		// Ensure a valid input
		cooldown_type = ignore_wt;
	}

	// First check whether the relevant type of sound has played too recently to play again.
	// Do not use the cooldown timer where ignore_wt is the specified value.
	if (cooldown_type != ignore_wt && (sound_cooldown_timer[cooldown_type] >= ticks || sound_cooldown_timer[ignore_wt] >= ticks))
	{
		// The sound type has been played too recently - do not play again.
		return false;
	}

	if(is_sound && viewport && display_get_width() > 0 && get_tile_raster_width() > 0)
	{
		uint32 dist = koord_distance( k, zeiger->get_pos() );
		bool play = false;

		if(dist < 96)
		{
			// Higher numbers are more zoomed out, so 3 is normal zoom,
			// 0 is maximally zoomed in and 9 is maximally zoomed out
			uint32 zoom_distance = get_zoom_factor() + 1;
			dist += (zoom_distance * 2);

			uint8 const volume = (uint8)((255U * env_t::sound_distance_scaling) / (env_t::sound_distance_scaling + dist*dist));

			if (volume)
			{
				sound_play(idx, volume, type);
				play = true;
			}
		}

		if (play == true)
		{
			const sint64 minimum_offset = 2500;
			// Only reset the cooldown timer if the sound is played.
			const sint64 sound_offset = sim_async_rand(17500) + minimum_offset;

			// Do not allow any sound to play too soon after the last, but leave a
			// bigger (but randomised) gap between sounds of the same type.
			sound_cooldown_timer[cooldown_type] = ticks + sound_offset;
			sound_cooldown_timer[ignore_wt] = ticks + minimum_offset;
		}

		return play;
	}
	return false;
}


void karte_t::save(const char *filename, bool autosave, const char *version_str, const char *ex_version_str, const char* ex_revision_str, bool silent )
{
DBG_MESSAGE("karte_t::save()", "saving game to '%s'", filename);
	loadsave_t  file;
	std::string savename = filename;
	if (!env_t::networkmode || env_t::server)
	{
		// There are some problems with re-naming this temporary file.
		// Corruption is less of an issue when a client is saving a game from a network server,
		// so abandon this security in this instance to prevent the problems with re-naming causing
		// problems. This can be reversed if those problems be ever solved.
		savename[savename.length() - 1] = '_';
	}

	display_show_load_pointer( true );

	const loadsave_t::mode_t mode = autosave ? loadsave_t::autosave_mode : loadsave_t::save_mode;
	const int level = autosave ? loadsave_t::autosave_level : loadsave_t::save_level;
	loadsave_t::file_status_t status = file.wr_open( savename.c_str(), mode, level, env_t::objfilename.c_str(), version_str, ex_version_str, ex_revision_str );

	if(status != loadsave_t::FILE_STATUS_OK) {
		create_win(new news_img("Kann Spielstand\nnicht speichern.\n"), w_info, magic_none);
		dbg->error("karte_t::save()","cannot open file for writing! check permissions!");
	}
	else {
		save(&file,silent);
		const char *success = file.close();
		if(success) {
			static char err_str[512];
			sprintf( err_str, translator::translate("Error during saving:\n%s"), success );
			create_win( new news_img(err_str), w_time_delete, magic_none);
		}
		else {
			if (!env_t::networkmode || env_t::server)
			{
				const int renamed_correctly = dr_rename(savename.c_str(), filename);
				if (renamed_correctly)
				{
					dbg->error("karte_t::save()", "cannot open file for renaming: error %u. check permissions.", renamed_correctly);
				}
			}
			if(!silent) {
				create_win( new news_img("Spielstand wurde\ngespeichert!\n"), w_time_delete, magic_none);
				// update the filename, if no autosave
				settings.set_filename(filename);
			}
		}
		reset_interaction();
	}
	display_show_load_pointer( false );
}


void karte_t::save(loadsave_t *file, bool silent)
{
	bool needs_redraw = false;

	loadingscreen_t *ls = NULL;
DBG_MESSAGE("karte_t::save(loadsave_t *file)", "start");

	if(!silent) {
		ls = new loadingscreen_t( translator::translate("Saving map ..."), get_size().y );
	}
#ifdef MULTI_THREAD
	await_all_threads();
#endif
	// The private car route map save format stores list contents only for master
	// slots; copy-on-write of a shared master can leave a list without any master
	// (orphaned), so its contents would never be written. Promote a referencing
	// linked slot to master for each orphaned list so that all recorded routes
	// actually reach the file (representation-only change; see weg.cc). Must run
	// AFTER await_all_threads(), which completes parked searches and can create
	// new orphans.
	const uint32 orphaned_lists_repaired = weg_t::private_car_route_map::promote_orphaned_linked_slots();
	if (orphaned_lists_repaired > 0)
	{
		dbg->warning("karte_t::save", "Promoted %u linked private car route slots to master so that all recorded routes are saved", orphaned_lists_repaired);
	}
	// rotate the map until it can be saved completely
	for( int i=0;  i<4  &&  nosave_warning;  i++  ) {
		rotate90();
		needs_redraw = true;
	}
	// seems not successful
	if(nosave_warning) {
		// but then we try to rotate until only warnings => some buildings may be broken, but factories should be fine
		for( int i=0;  i<4  &&  nosave;  i++  ) {
			rotate90();
			needs_redraw = true;
		}
		if(  nosave  ) {
			dbg->error( "karte_t::save()","Map cannot be saved in any rotation!" );
			create_win( new news_img("Map may be not saveable in any rotation!"), w_info, magic_none);
			// still broken, but we try anyway to save it ...
		}
	}
	// only broken buildings => just warn
	if(nosave_warning) {
		dbg->error( "karte_t::save()","Some buildings may be broken by saving!" );
	}

	/* If the current tool is a two_click_tool, call cleanup() in order to delete dummy grounds (tunnel + monorail preview)
	 * THIS MUST NOT BE DONE IN NETWORK MODE!
	 */
	for(  uint8 sp_nr=0;  sp_nr<MAX_PLAYER_COUNT;  sp_nr++  ) {
		if (two_click_tool_t* tool = dynamic_cast<two_click_tool_t*>(selected_tool[sp_nr])) {
			tool->cleanup();
		}
	}

	file->set_buffered(true);

	rdwr_gamestate(file, ls);

	for(int i=0; i<MAX_PLAYER_COUNT; i++) {
// **** REMOVE IF SOON! *********
		if(file->is_version_less(101, 0)) {
			if(  i<8  ) {
				if(  players[i]  ) {
					players[i]->rdwr(file);
				}
				else {
					// simulate old ones ...
					player_t *player = new player_t( i );
					player->rdwr(file);
					delete player;
				}
			}
		}
		else {
			if(  players[i]  ) {
				players[i]->rdwr(file);
			}
		}
	}
DBG_MESSAGE("karte_t::save(loadsave_t *file)", "saved players");

	// saving messages
	if(  file->is_version_atleast(102, 5)  ) {
		msg->rdwr(file);
	}
DBG_MESSAGE("karte_t::save(loadsave_t *file)", "saved messages");

	// centered on what?
	sint32 dummy = viewport->get_world_position().x;
	file->rdwr_long(dummy);
	dummy = viewport->get_world_position().y;
	file->rdwr_long(dummy);

	if(file->is_version_atleast(99, 18))
	{
		// Most recent Standard version is 99018

		for (int year = 0; year < /*MAX_WORLD_HISTORY_YEARS*/ 12; year++)
		{
			for (int cost_type = 0; cost_type < MAX_WORLD_COST; cost_type++)
			{
				if(file->get_extended_version() < 12 && (cost_type == WORLD_JOBS || cost_type == WORLD_VISITOR_DEMAND || cost_type == WORLD_CAR_OWNERSHIP))
				{
					finance_history_year[year][cost_type] = 0;
				}
				else
				{
					file->rdwr_longlong(finance_history_year[year][cost_type]);
				}
			}
		}
		for (int month = 0; month < /*MAX_WORLD_HISTORY_MONTHS*/ 12; month++)
		{
			for (int cost_type = 0; cost_type < MAX_WORLD_COST; cost_type++)
			{
				if(file->get_extended_version() < 12 && (cost_type == WORLD_JOBS || cost_type == WORLD_VISITOR_DEMAND || cost_type == WORLD_CAR_OWNERSHIP))
				{
					finance_history_month[month][cost_type] = 0;
				}
				else
				{
					file->rdwr_longlong(finance_history_month[month][cost_type]);
				}
			}
		}
	}

	// finally a possible scenario
	scenario->rdwr( file );

	if(file->get_extended_version() >= 2)
	{
		file->rdwr_short(base_pathing_counter);
	}
	// Saves targeting a revision older than Extended revision 38 store the
	// industry density values in the 100-based unit; convert on writing
	// through local variables so the in-memory values are unchanged.
	const bool saving_before_revision_38 = !file->is_version_ex_atleast(15, 38);
	if(file->get_extended_version() >= 7 && file->get_extended_version() < 9 && file->is_version_less(110, 6)) {
		double old_proportion = (double)(saving_before_revision_38 ? industry_density_proportion / 10u : industry_density_proportion) / 10000.0;
		file->rdwr_double(old_proportion);
	}
	else if(file->get_extended_version() >= 9 && file->is_version_atleast(110, 6) && file->get_extended_version() < 11)
	{
		// Versions before 10.16 used an excessively low (and therefore inaccurate) integer for the industry density proportion.
		// Detect this by checking whether the highest bit is set (it will not be naturally, so will only be set if this is
		// 10.16 or higher, and not 11.0 and later, where we can assume that the numbers are correct and can be dealt with simply).
		uint32 idp = saving_before_revision_38 ? industry_density_proportion / 10u : industry_density_proportion;

		idp |= 0x8000;
		file->rdwr_long(idp);
	}
	else if(file->get_extended_version() >= 11)
	{
		uint32 idp = saving_before_revision_38 ? industry_density_proportion / 10u : industry_density_proportion;
		file->rdwr_long(idp);
	}

	if(  file->get_extended_version() >=9 && file->is_version_atleast(110, 0)  ) {
		if(file->get_extended_version() < 11)
		{
			// Was next_private_car_update_month
			uint8 dummy;
			file->rdwr_byte(dummy);
		}

		// Existing values now saved in order to prevent network desyncs
		file->rdwr_long(citycar_speed_average);
		if (file->is_version_ex_less(15, 44))
		{
			// Was recheck_road_connexions. Private car routes are now refreshed
			// continuously, so the flag had no effect and is no longer saved.
			bool dummy = false;
			file->rdwr_bool(dummy);
		}
		// The single values are still written so that a save targeting an older
		// revision stays loadable by it; class 0's values are used for them.
		uint32 single_city_road_time = generic_road_time_per_tile_city[0];
		uint32 single_intercity_road_time = generic_road_time_per_tile_intercity[0];
		if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 14)
		{
			file->rdwr_long(single_city_road_time);
			file->rdwr_long(single_intercity_road_time);
		}
		else
		{
			uint16 tmp = single_city_road_time < UINT32_MAX_VALUE ? (uint16)single_city_road_time : 65535;
			file->rdwr_short(tmp);
			tmp = (uint16)single_intercity_road_time;
			file->rdwr_short(tmp);
		}
		if (file->is_version_ex_atleast(15, 14))
		{
			for (uint8 g_class = 0; g_class < MAX_PASSENGER_CLASSES; g_class++)
			{
				file->rdwr_long(citycar_speed_average_by_class[g_class]);
				file->rdwr_long(generic_road_time_per_tile_city[g_class]);
				file->rdwr_long(generic_road_time_per_tile_intercity[g_class]);
			}
		}

		file->rdwr_long(max_road_check_depth);
		if(file->get_extended_version() < 10)
		{
			double old_density = (double)(saving_before_revision_38 ? actual_industry_density / 10u : actual_industry_density) / 100.0;
			file->rdwr_double(old_density);
		}
		else
		{
			uint32 aid = saving_before_revision_38 ? actual_industry_density / 10u : actual_industry_density;
			file->rdwr_long(aid);
		}
	}

	if(file->get_extended_version() >= 12)
	{
#ifdef MULTI_THREAD
		pthread_mutex_lock(&step_passengers_and_mail_mutex);
#endif
		file->rdwr_long(next_step_passenger);
		file->rdwr_long(next_step_mail);

#ifdef MULTI_THREAD
		pthread_mutex_unlock(&step_passengers_and_mail_mutex);
#endif

		if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 13)
		{
			if (env_t::networkmode)
			{
			if (env_t::server)
			{
				// Store the effective work-split size (clamped to >= 1) rather
				// than num_threads - 1, which would be 0 for threads = 1 and
				// would be silently discarded by the client-side adoption
				// (parallel_operations must be > 0 to take effect).
				sint32 po = get_parallel_operations();
				file->rdwr_long(po);
			}
				else
				{
					file->rdwr_long(parallel_operations);
				}
			}
			else
			{
				sint32 dummy = -1;
				file->rdwr_long(dummy);
			}
		}
	}

	if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 15)
	{
		uint32 count;
		sint64 ready;
		ware_t ware;
#ifdef MULTI_THREAD
		count = 0;
		for (sint32 i = 0; i < get_parallel_operations() + 2; i++)
		{
			count += transferring_cargoes[i].get_count();
		}
#else
		count = transferring_cargoes[0].get_count();
#endif

		file->rdwr_long(count);

		sint32 po;
#ifdef MULTI_THREAD
		po = get_parallel_operations() + 2;
#else
		po = 1;
#endif

		for (sint32 i = 0; i < po; i++)
		{
			for (uint32 j = 0; j < transferring_cargoes[i].get_count(); j++)
			{
				ready = transferring_cargoes[i][j].ready_time;
				ware = transferring_cargoes[i][j].ware;

				file->rdwr_longlong(ready);
				ware.rdwr(file);
			}
		}
	}

	if(  file->is_version_atleast(112, 8)  ) {
		xml_tag_t t( file, "motd_t" );

		dr_chdir( env_t::user_dir );
		// maybe show message about server
DBG_MESSAGE("karte_t::save(loadsave_t *file)", "motd filename %s", env_t::server_motd_filename.c_str() );
		if(  FILE *fmotd = dr_fopen( env_t::server_motd_filename.c_str(), "r" )  ) {
			struct stat st;
			stat( env_t::server_motd_filename.c_str(), &st );

			sint32 len = min( 32760, st.st_size+1 );
			char *motd = (char *)malloc( len );
			if (fread( motd, len-1, 1, fmotd ) != 1) {
				len = 1;
			}
			fclose( fmotd );
			motd[len-1] = 0;
			file->rdwr_str( motd, len );
			free( motd );
		}
		else {
			// no message
			plainstring motd("");
			file->rdwr_str( motd );
		}
	}

	if (file->get_extended_version() >= 15 || (file->get_extended_version() == 14 && file->get_extended_revision() >= 19))
	{
		if (file->get_extended_version() == 14 && file->get_extended_revision() < 20)
		{
			// Was city_heavy_step_index
			uint32 dummy = 0;
			file->rdwr_long(dummy);
		}
	}

	if (file->get_extended_version() >= 15 || (file->get_extended_version() == 14 && file->get_extended_revision() >= 20))
	{
		file->rdwr_long(weg_t::private_car_routes_currently_reading_element);
	}

	if ((file->get_extended_version() >= 15 || (file->get_extended_version() >= 14 && file->get_extended_revision() >= 8)) && get_settings().get_save_path_explorer_data())
	{
		path_explorer_t::rdwr(file);
	}

	if (file->get_extended_version() >= 15 || (file->get_extended_version() == 14 && file->get_extended_revision() >= 35))
	{
		uint32 count = cities_awaiting_private_car_route_check.get_count();
		file->rdwr_long(count);

		for (auto city : cities_awaiting_private_car_route_check)
		{
			koord location = city->get_pos();
			location.rdwr(file);
		}

		file->rdwr_long(cities_to_process);
	}

	// MUST be at the end of the load/save routine.
	// save all open windows (upon request)
	file->rdwr_byte( active_player_nr );
	rdwr_all_win(file);

	file->set_buffered(false);

	if(needs_redraw) {
		update_map();
	}
	if(!silent) {
		delete ls;
	}
}



void karte_t::rdwr_gamestate(loadsave_t *file, loadingscreen_t *ls)
{
	// do not set value for empty player
	uint8 old_players[MAX_PLAYER_COUNT];

	if (file->is_loading()) {
		// zum laden vorbereiten -> tablelle loeschen
		powernet_t::new_world();
		pumpe_t::new_world();
		senke_t::new_world();

		// jetzt geht das laden los
		dbg->warning("karte_t::load", "File version: %u, Extended version: %u, Extended revision: %u", file->get_version_int(), file->get_extended_version(), file->get_extended_revision());
		// makes a copy:
		settings = env_t::default_settings;
	}
	else {
		for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
			old_players[i] = settings.get_player_type(i);
			if(  players[i]==NULL  ) {
				settings.set_player_type(i, player_t::EMPTY);
			}
		}
	}

	settings.rdwr(file);

	if (file->is_loading()) {
		// Capture the comfort cost model stored in the save before the
		// simuconf overrides below can replace it.
		const comfort_routing_settings_t saved_comfort_settings = settings.get_comfort_routing_settings();

		if (settings.comfort_routing && !file->is_version_ex_atleast(15, 12))
		{
			// Saves from before walking comfort was part of the cost model
			// have route tables without the walking surcharge. Saves from
			// before the max_tolerable_walk_minutes setting have tables built
			// with the old coverage-derived walking limit. Either way, the
			// route tables must be rebuilt when comfort routing is on.
			path_explorer_t::set_must_refresh_on_loading();
		}

		// The path explorer block is present or absent according to the value
		// stored in this save. Capture it before the overrides below so that
		// the conditional read in load() follows the file layout.
		path_explorer_data_in_save = settings.get_save_path_explorer_data();

		// We may wish to override the settings saved in the file.
		// But not if we are a network client.
		if (  !env_t::networkmode || env_t::server  ) {
			bool read_progdir_simuconf = env_t::default_settings.get_progdir_overrides_savegame_settings();
			bool read_pak_simuconf = env_t::default_settings.get_pak_overrides_savegame_settings();
			bool read_userdir_simuconf = env_t::default_settings.get_userdir_overrides_savegame_settings();
			tabfile_t simuconf;
			std::string dummy;

			if (read_progdir_simuconf) {
				dr_chdir( env_t::data_dir );
				if(simuconf.open("config/simuconf.tab")) {
					printf("parse_simuconf() in program dir (%s) for override of save file: ", "config/simuconf.tab");
					settings.parse_simuconf( simuconf );
					simuconf.close();
				}
				dr_chdir( env_t::user_dir );
			}
			if (read_pak_simuconf) {
				dr_chdir( env_t::data_dir );
				std::string pak_simuconf = env_t::objfilename + "config/simuconf.tab";
				if(simuconf.open(pak_simuconf.c_str())) {
					printf("parse_simuconf() in pak dir (%s) for override of save file: ", pak_simuconf.c_str() );
					settings.parse_simuconf( simuconf );
					simuconf.close();
				}
				dr_chdir( env_t::user_dir );
			}
			if (read_userdir_simuconf) {
				dr_chdir( env_t::user_dir );
				std::string userdir_simuconf = "simuconf.tab";
				if(simuconf.open("simuconf.tab")) {
					printf("parse_simuconf() in user dir (%s) for override of save file: ", userdir_simuconf.c_str() );
					settings.parse_simuconf( simuconf );
					simuconf.close();
				}
			}
		}

		// A pre-15 save has no simplified_maintenance field. Its vehicles were
		// created under simplified maintenance, so the mode must stay on even
		// when a local simuconf.tab contains simplified_maintenance = 0.
		if (file->get_extended_version() < 15)
		{
			settings.set_simplified_maintenance(true);
		}

		if (settings.comfort_routing_settings_changed(saved_comfort_settings))
		{
			path_explorer_t::set_comfort_settings_overridden_on_loading();
		}

		loaded_rotation = settings.get_rotation();

		// some functions (finish_rd) need to know what version was loaded
		load_version.version = file->get_version_int();
		load_version.extended_version = file->get_extended_version();
		load_version.extended_revision = file->get_extended_revision();
	}
	else {
		for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
			settings.set_player_type(i, old_players[i]);
		}
	}

	if (file->is_version_ex_atleast(14, 51)) {
		simrand_rdwr(file);
	}

	if (file->is_loading()) {
		if(  env_t::networkmode  ) {
			// To have games synchronized, transfer random counter too
			// Superseded by simrand_rdwr in newer versions
			if (file->is_version_ex_less(14, 51)) {
				setsimrand(settings.get_random_counter(), 0xFFFFFFFFu );
			}
		}

		// Rebuild the town/street name lists from the saved name language in
		// both single-player and network mode: the lists must follow the game's
		// name language setting rather than each peer's UI language, and
		// generation is deterministic and seeded from the saved map settings
		// (calc_name_list_seed), so all peers hold identical lists. Note that
		// the server's post-load override of the name language ("language of
		// map becomes server language") deliberately does NOT rebuild the
		// lists: all peers' lists must follow the loaded save's setting.
		translator::init_custom_names(settings.get_name_language_id(), calc_name_list_seed(settings));

		if(  !env_t::networkmode  ||  (env_t::server  &&  socket_list_t::get_playing_clients()==0)  ) {
			if (settings.get_allow_player_change() && env_t::default_settings.get_use_timeline() < 2) {
				// not locked => eventually switch off timeline settings, if explicitly stated
				settings.set_use_timeline(env_t::default_settings.get_use_timeline());
				DBG_DEBUG("karte_t::load", "timeline: reset to %i", env_t::default_settings.get_use_timeline() );
			}
		}
		if (settings.get_beginner_mode()) {
			goods_manager_t::set_multiplier(settings.get_beginner_price_factor(), settings.get_meters_per_tile());
			settings.set_simplified_maintenance( true );
		}
		else {
			goods_manager_t::set_multiplier( 1000, settings.get_meters_per_tile() );
		}

		// The descriptors are process-global and are scaled in place, so the
		// scale factor that matters is the one they were last scaled with, not
		// the incoming world's pre-load setting. Re-derive them unconditionally:
		// set_scale() is idempotent because every descriptor is re-derived from
		// its stored base value.
		set_scale();

		world_maximum_height = settings.get_maximumheight();
		world_minimum_height = settings.get_minimumheight();

		groundwater = (sint8)(settings.get_groundwater());
		min_height = max_height = groundwater;
		DBG_DEBUG("karte_t::load()","groundwater %i",groundwater);

		if(  file->is_version_less(112, 7)  ) {
			// r7930 fixed a bug in init_height_to_climate
			// recover old behavior to not mix up climate when loading old savegames
			groundwater = settings.get_climate_borders()[0];
			init_height_to_climate();
			groundwater = settings.get_groundwater();
		}
		else {
			init_height_to_climate();
		}

		// just an initialisation for the loading
		season = (2+last_month/3)&3; // summer always zero
		snowline = settings.get_winter_snowline() + groundwater;

		DBG_DEBUG("karte_t::load", "settings loaded (size %i,%i) timeline=%i beginner=%i", settings.get_size_x(), settings.get_size_y(), settings.get_use_timeline(), settings.get_beginner_mode());

		// wird gecached, um den Pointerzugriff zu sparen, da
		// die size _sehr_ oft referenziert wird
		cached_grid_size.x = settings.get_size_x();
		cached_grid_size.y = settings.get_size_y();
		cached_size_max = max(cached_grid_size.x,cached_grid_size.y);
		cached_size.x = cached_grid_size.x-1;
		cached_size.y = cached_grid_size.y-1;
		viewport->set_x_off(0);
		viewport->set_y_off(0);

		// minimap_was_visible an neue welt anpassen
		minimap_t::get_instance()->init();

		ls->set_max( get_size().y*2+256 );
		init_tiles();


		// reinit pointer with new pointer object and old values
		zeiger = new zeiger_t(koord3d::invalid, NULL );

		hausbauer_t::new_world();
		factory_builder_t::new_world();

		DBG_DEBUG("karte_t::load", "init felder ok");
	}

	if(file->get_extended_version() <= 1)
	{
		uint32 old_ticks = (uint32)ticks;
		file->rdwr_long(old_ticks);
		ticks = old_ticks;
	}
	else
	{
		sint64 saved_ticks = ticks;
		file->rdwr_longlong(saved_ticks);
		ticks = saved_ticks;
	}
	file->rdwr_long(last_month);
	file->rdwr_long(last_year);

	if (file->is_loading()) {
		if(file->is_version_less(86, 6)) {
			last_year += env_t::default_settings.get_starting_year();
		}
		// old game might have wrong month
		last_month %= 12;
		// set the current month count
		set_ticks_per_world_month_shift(settings.get_bits_per_month());
		current_month = last_month + (last_year*12);
		season = (2+last_month/3)&3; // summer always zero
		next_month_ticks = ( (ticks >> karte_t::ticks_per_world_month_shift) + 1 ) << karte_t::ticks_per_world_month_shift;
		last_step_ticks = ticks;
		network_frame_count = 0;
		sync_steps = 0;
		steps = 0;
		sync_steps_barrier = sync_steps;
		step_mode = PAUSE_FLAG;

	DBG_MESSAGE("karte_t::load()","savegame loading at tick count %i",(sint64)ticks);
		recalc_average_speed(true);	// resets timeline without message spam
		// recalc_average_speed may have opened message windows
		destroy_all_win(true);

	DBG_MESSAGE("karte_t::load()", "init player");
		for(int i=0; i<MAX_PLAYER_COUNT; i++) {
			if(  file->is_version_atleast(101, 0)  ) {
				// since we have different kind of AIs
				delete players[i];
				players[i] = NULL;
				init_new_player(i, settings.player_type[i]);
			}
			else if(i<8) {
				// get the old player ...
				if(  players[i]==NULL  ) {
					init_new_player( i, (i==3) ? player_t::AI_PASSENGER : player_t::AI_GOODS );
				}
				settings.player_type[i] = players[i]->get_ai_id();
			}
		}
		// so far, player 1 will be active (may change in future)
		active_player = players[HUMAN_PLAYER_NR];
		active_player_nr = HUMAN_PLAYER_NR;
	}

	// rdwr tree ID mapping to restore tree IDs
	if (file->is_version_ex_atleast(14, 51)) {
		DBG_MESSAGE("karte_t::rdwr_gamestate()", "rdwr tree IDs");
		tree_builder_t::rdwr_tree_ids(file);
	}

	// rdwr cityrules for networkgames
	if(file->is_version_atleast(102, 3) && (file->get_extended_version() == 0 || file->get_extended_version() >= 9)) {
		bool do_rdwr = env_t::networkmode;
		file->rdwr_bool(do_rdwr);

		if(do_rdwr)
		{
			if (file->is_loading()) {
				// This stuff should not be in a saved game.  Unfortunately, due to the vagaries
				// of the poorly-designed network interface, it is.  Because it is, we need to override
				// it on demand.
				bool pak_overrides = env_t::default_settings.get_pak_overrides_savegame_settings();

				// First cityrules
				stadt_t::cityrules_rdwr(file);
				if (  !env_t::networkmode || env_t::server  ) {
					if (pak_overrides) {
						dr_chdir( env_t::data_dir );
						printf("stadt_t::cityrules_init in pak dir (%s) for override of save file: ", env_t::objfilename.c_str() );
						stadt_t::cityrules_init( env_t::objfilename );
						dr_chdir( env_t::user_dir );
					}
				}

				// Next privatecar and electricity
				if(file->get_extended_version() >= 9)
				{
					privatecar_rdwr(file);
					if (file->is_version_ex_atleast(15, 0))
					{
						staff_rdwr(file);
						fuel_rdwr(file);
						prices_rdwr(file);
					}
					stadt_t::electricity_consumption_rdwr(file);
					if(!env_t::networkmode || env_t::server)
					{
						if(pak_overrides)
						{
							dr_chdir(env_t::data_dir);
							printf("stadt_t::privatecar_init in pak dir (%s) for override of save file: ", env_t::objfilename.c_str());
							privatecar_init(env_t::objfilename);
							printf("stadt_t::staff_init in pak dir (%s) for override of save file: ", env_t::objfilename.c_str());
							staff_init(env_t::objfilename);
							printf("stadt_t::fuel_init in pak dir (%s) for override of save file: ", env_t::objfilename.c_str());
							fuel_init(env_t::objfilename);
							printf("stadt_t::prices_init in pak dir (%s) for override of save file: ", env_t::objfilename.c_str());
							prices_init(env_t::objfilename);
							printf("stadt_t::electricity_consumption_init in pak dir (%s) for override of save file: ", env_t::objfilename.c_str());
							stadt_t::electricity_consumption_init(env_t::objfilename);
							dr_chdir(env_t::user_dir);
						}
					}
				}

				// Finally speedbonus
				if(file->get_extended_version() < 13 && file->get_extended_revision() < 24 && file->is_version_atleast(102, 4) && (file->get_extended_version() == 0 || file->get_extended_version() >= 9))
				{
					// Retained for save game compatibility with older games saved with versions that still had the speed bonus.
					vehicle_builder_t::rdwr_speedbonus(file);
				}
			}
			else { // saving
				if(file->get_extended_version() >= 9)
				{
					stadt_t::cityrules_rdwr(file);
					privatecar_rdwr(file);
				}
				if (file->is_version_ex_atleast(15, 0))
				{
					staff_rdwr(file);
					fuel_rdwr(file);
					prices_rdwr(file);
				}
				stadt_t::electricity_consumption_rdwr(file);
				if(file->is_version_atleast(102, 4) && file->get_extended_version() < 13 && file->get_extended_revision() < 24 && (file->get_extended_version() == 0 || file->get_extended_version() >= 9)) {
					vehicle_builder_t::rdwr_speedbonus(file);
				}
			}
		}
	}

	if (file->is_loading()) {
		DBG_DEBUG("karte_t::load", "init %i cities", settings.get_city_count());
		cities.clear();
		cities.resize(settings.get_city_count());
		for (int i = 0; i < settings.get_city_count(); ++i) {
			stadt_t *s = new stadt_t(file);
			const sint32 population = s->get_einwohner();
			cities.append(s, population > 0 ? population : 1); // This has to be at least 1, or else the weighted vector will not add it. TODO: Remove this check once the population checking method is improved.
		}
	}
	else {
		for(auto const i : cities) {
			i->rdwr(file);
			if(!ls) {
				INT_CHECK("saving");
			}
		}
	DBG_MESSAGE("karte_t::save(loadsave_t *file)", "saved cities ok");
	}

	if (file->is_loading()) {
		DBG_MESSAGE("karte_t::load()","loading blocks");
		old_blockmanager_t::rdwr(this, file);
	}

	if (file->is_loading()) {
		DBG_MESSAGE("karte_t::load()","loading tiles");
		for (int y = 0; y < get_size().y; y++) {
			for (int x = 0; x < get_size().x; x++) {
				plan[x+y*cached_grid_size.x].rdwr(file, koord(x,y) );
			}
			if(file->is_eof()) {
				dbg->fatal("karte_t::load()","Savegame file mangled (too short)!");
			}
			ls->set_progress( y/2 );
		}
	}
	else {
		for(int j=0; j<get_size().y; j++) {
			for(int i=0; i<get_size().x; i++) {
				plan[i+j*cached_grid_size.x].rdwr(file, koord(i,j) );
			}
			if(!ls) {
				INT_CHECK("saving");
			}
			else {
				ls->set_progress(j);
			}
		}
	DBG_MESSAGE("karte_t::save(loadsave_t *file)", "saved tiles");

		if(  file->is_version_less(102, 2)  ) {
			// not needed any more
			for(int j=0; j<(get_size().y+1)*(sint32)(get_size().x+1); j++) {
				file->rdwr_byte(grid_hgts[j]);
			}
		DBG_MESSAGE("karte_t::save(loadsave_t *file)", "saved hgt");
		}
	}


	if (file->is_loading()) {
		if(file->is_version_less(99, 5)) {
			DBG_MESSAGE("karte_t::load()","loading grid for older versions");
			for (int y = 0; y <= get_size().y; y++) {
				for (int x = 0; x <= get_size().x; x++) {
					sint32 hgt;
					file->rdwr_long(hgt);
					// old height step was 16!
					set_grid_hgt_nocheck(x, y, hgt/16 );
				}
			}
		}
		else if(  file->is_version_less(102, 2)  )  {
			// hgt now bytes
			DBG_MESSAGE("karte_t::load()","loading grid for older versions");
			for( sint32 i=0;  i<(get_size().y+1)*(sint32)(get_size().x+1);  i++  ) {
				file->rdwr_byte(grid_hgts[i]);
			}
		}

		if(file->is_version_less(88, 9)) {
			DBG_MESSAGE("karte_t::load()","loading slopes from older version");
			// Hajo: load slopes for older versions
			// now part of the grund_t structure
			for (int y = 0; y < get_size().y; y++) {
				for (int x = 0; x < get_size().x; x++) {
					sint8 slope;
					file->rdwr_byte(slope);
					// convert slopes from old single height saved game
					slope = encode_corners(scorner_sw(slope), scorner_se(slope), scorner_ne(slope), scorner_nw(slope)) * env_t::pak_height_conversion_factor;
					access_nocheck(x, y)->get_kartenboden()->set_grund_hang(slope);
				}
			}
		}

		if(file->is_version_less(88, 1)) {
			// because from 88.01.4 on the foundations are handled differently
			for (int y = 0; y < get_size().y; y++) {
				for (int x = 0; x < get_size().x; x++) {
					koord k(x,y);
					grund_t *gr = access_nocheck(x, y)->get_kartenboden();
					if(  gr->get_typ()==grund_t::fundament  ) {
						gr->set_hoehe( max_hgt_nocheck(k) );
						gr->set_grund_hang( slope_t::flat );
						// transfer object to on new grund
						for(  int i=0;  i<gr->get_top();  i++  ) {
							gr->obj_bei(i)->set_pos( gr->get_pos() );
						}
					}
				}
			}
		}

		if(  file->is_version_less(112, 7)  ) {
			// set climates
			for(  sint16 y = 0;  y < get_size().y;  y++  ) {
				for(  sint16 x = 0;  x < get_size().x;  x++  ) {
					calc_climate( koord( x, y ), false );
				}
			}
		}
	}

	if (file->is_loading()) {
		// minimap_was_visible an neue welt anpassen
		DBG_MESSAGE("karte_t::load()", "init relief");
		win_set_world( this );
		minimap_t::get_instance()->init();
	}

	if (file->is_loading()) {
		sint32 fabs;
		file->rdwr_long(fabs);
		DBG_MESSAGE("karte_t::load()", "prepare for %i factories", fabs);

		for(sint32 i = 0; i < fabs; i++) {
			// list in gleicher rownfolge wie vor dem speichern wieder aufbauen
			fabrik_t *fab = new fabrik_t(file);
			if(fab->get_desc()) {
				fab_list.append(fab);
			}
			else {
				dbg->error("karte_t::load()","Unknown factory skipped!");
				delete fab;
			}
			if(i&7) {
				ls->set_progress( get_size().y/2+(128*i)/fabs );
			}
		}
	}
	else {
		sint32 fabs = fab_list.get_count();
		file->rdwr_long(fabs);
		for(auto const f : fab_list)
		{
			f->rdwr(file);
			if(!ls) {
				INT_CHECK("saving");
			}
		}
	DBG_MESSAGE("karte_t::save(loadsave_t *file)", "saved fabs");
	}

	second_hand_market->rdwr(file);
	DBG_MESSAGE("karte_t::rdwr_gamestate()", "rdwr second-hand market");

	if (file->is_version_ex_atleast(15, 28))
	{
		file->rdwr_byte(market_appetite);
		file->rdwr_byte(market_year_index);
		file->rdwr_long(market_appetite_assessment_month);
		for (uint8 i = 0; i < 5; i++)
		{
			file->rdwr_byte(market_failures[i]);
			file->rdwr_longlong(market_equity_raised[i]);
		}
	}
	else if (file->is_loading())
	{
		// Constructor defaults apply: neutral appetite and empty five-year rings.
	}

	if (file->is_loading()) {
		// load linemanagement status (and lines)
		// @author hsiegeln
		if (file->is_version_atleast(82, 4)  &&  file->is_version_less(88, 3)) {
			DBG_MESSAGE("karte_t::load()", "load linemanagement");
			get_player(0)->simlinemgmt.rdwr(file, get_player(0));
		}
		// end load linemanagement

		DBG_MESSAGE("karte_t::load()", "load stops");
		// now load the stops
		// (the players will be load later and overwrite some values,
		//  like the total number of stops build (for the numbered station feature)
		haltestelle_t::start_load_game();
		if(file->is_version_atleast(99, 8)) {
			sint32 halt_count;
			file->rdwr_long(halt_count);
			DBG_MESSAGE("karte_t::load()","%d halts loaded",halt_count);
			for(int i=0; i<halt_count; i++) {
				halthandle_t halt = haltestelle_t::create( file );
				if(!halt->existiert_in_welt()) {
					dbg->warning("karte_t::load()", "could not restore stop near %i,%i", halt->get_init_pos().x, halt->get_init_pos().y );
				}
				ls->set_progress( get_size().y/2+128+(get_size().y*i)/(2*halt_count) );
			}
			DBG_MESSAGE("karte_t::load()","%d halts loaded",halt_count);
		}
	}
	else {
		sint32 haltcount=haltestelle_t::get_alle_haltestellen().get_count();
		file->rdwr_long(haltcount);
		for(auto const s : haltestelle_t::get_alle_haltestellen())
		{
			s->rdwr(file);
		}
	DBG_MESSAGE("karte_t::save(loadsave_t *file)", "saved stops");
	}


	if (file->is_loading()) {
		DBG_MESSAGE("karte_t::load()", "load convois");
		uint16 convoi_nr = 65535;
		uint16 max_convoi = 65535;
		if(  file->is_version_atleast(101, 0)  ) {
			file->rdwr_short(convoi_nr);
			max_convoi = convoi_nr;
		}

		while(  convoi_nr-->0  ) {
			char buf[80];

			if(  file->is_version_less(101, 0)  ) {
				file->rd_obj_id(buf, 79);
				if (strcmp(buf, "Ende Convois") == 0) {
					break;
				}
			}
			convoi_t *cnv = new convoi_t(file);
			convoi_array.append(cnv->self);

			if(cnv->in_depot()) {
				grund_t * gr = lookup(cnv->get_pos());
				depot_t *dep = gr ? gr->get_depot() : 0;
				if(dep) {
					//cnv->enter_depot(dep);
					dep->convoi_arrived(cnv->self, false, true);
				}
				else {
					dbg->error("karte_t::load()", "no depot for convoi, blocks may now be wrongly reserved!");
					cnv->destroy();
				}
			}
			else {
				bool stepped_by_depot = false;

				if(  convoi_t::is_inside_depot_state(cnv->get_state())  ) {
					// Waiting or being maintained inside a depot: the depot's convoy list is not saved, so list the
					// convoy again (its vehicles were kept off the map in convoi_t::rdwr). Without this, depot_t::start_convoi
					// would refuse the convoy when it leaves and it would remain stuck.
					grund_t *gr = lookup(cnv->get_pos());
					depot_t *dep = gr ? gr->get_depot() : NULL;
					if(  dep  ) {
						dep->convoi_arrived(cnv->self, 0, true);
						if(  cnv->get_state()==convoi_t::MAINTENANCE  ||  cnv->get_state()==convoi_t::OVERHAUL  ) {
							// Stepped via depot_t::sync_step (paired with its maintenance-queue entry):
							// keep out of welt.sync so the countdown runs once per tick.
							stepped_by_depot = true;
						}
					}
				}

				if(  !stepped_by_depot  ) {
					sync.add( cnv );
				}
			}
			if(  (convoi_array.get_count()&7) == 0  ) {
				ls->set_progress( get_size().y+(get_size().y*convoi_array.get_count())/(2*max_convoi)+128 );
			}
		}
		// Pair maintenance queues with their convoys (queues load before convoys): drop stale
		// entries and re-queue maintain-state convoys the queue is missing, so every depot-stepped
		// convoy is queued exactly once and no queued convoy is stepped twice.
		for( auto dep : depot_t::get_depot_list() ) {
			dep->validate_maintenance_queue();
		}
		// Pair the halts' layover pools with their convoys (the pools load before the
		// convoys): rebuild from the convoys' own state, then drop stale entries, so
		// every layover convoy is registered exactly once and no entry survives for a
		// convoy that has left the stop or was saved mid-shunt. The front vehicle can
		// stand outside the stop, so find the halt from any of the convoy's vehicles.
		for( auto cnv : convoi_array ) {
			if(  cnv->get_state()==convoi_t::LAYOVER  ) {
				halthandle_t halt = cnv->get_laid_over_halt();
				if(  halt.is_bound()  ) {
					halt->add_laid_over( cnv );
				}
			}
		}
		for( auto halt : haltestelle_t::get_alle_haltestellen() ) {
			halt->validate_laid_over();
		}
DBG_MESSAGE("karte_t::load()", "%d convois/trains loaded", convoi_array.get_count());
	}
	else {
		// save number of convois
		if(  file->is_version_atleast(101, 0)  ) {
			uint16 i=convoi_array.get_count();
			file->rdwr_short(i);
		}
		for(auto const cnv : convoi_array)
		{
			// one MUST NOT call INT_CHECK here or else the convoi will be broken during reloading!
			cnv->rdwr(file);
		}
		if(  file->is_version_less(101, 0)  ) {
			file->wr_obj_id("Ende Convois");
		}
		if(!ls) {
			INT_CHECK("saving");
		}
	DBG_MESSAGE("karte_t::save(loadsave_t *file)", "saved %i convois",convoi_array.get_count());
	}
}

// store missing obj during load and their severity
void karte_t::add_missing_paks( const char *name, missing_level_t level )
{
	if(  missing_pak_names.get( name )==NOT_MISSING  ) {
		missing_pak_names.put( strdup(name), level );
	}
}


void karte_t::switch_server( bool start_server, bool port_forwarding )
{
	if(  !start_server  ) {
		// end current server session

		if(  env_t::server  ) {
			// take down server
			announce_server(karte_t::SERVER_ANNOUNCE_GOODBYE);
			// Give the worker a bounded chance to deliver the GOODBYE before the
			// network core is shut down.
			server_announce_wait_idle( 2000 );
			remove_port_forwarding( env_t::server );
		}
		network_core_shutdown();
		env_t::easy_server = 0;

		clear_random_mode( INTERACTIVE_RANDOM );
		step_mode = NORMAL;
		reset_timer();
		clear_command_queue();
		last_active_player_nr = active_player_nr;

		if(  port_forwarding  &&  env_t::fps<=15  ) {
			env_t::fps = 25;
		}
	}
	else {

		// convert current game into server game
		if(  env_t::server  ) {
			// kick all clients out
			network_reset_server();
		}
		else {
			// now start a server with defaults
			env_t::networkmode = network_init_server( env_t::server_port, env_t::listen );
			if(  env_t::networkmode  ) {

				// query IP and try to open ports on router
				char IP[256], altIP[256];
				if(  port_forwarding  &&  prepare_for_server( IP, altIP, env_t::server_port )  ) {
					// we have forwarded a port in router, so we can continue
					env_t::server_dns = IP;
					if(  env_t::server_name.empty()  ) {
						env_t::server_name = std::string("Server at ")+IP;
					}
					env_t::server_alt_dns = altIP;
					env_t::server_announce = 1;
					env_t::easy_server = 1;
					if(  env_t::fps>15  ) {
						env_t::fps = 15;
					}
				}

				reset_timer();
				clear_command_queue();

				// meaningless to use a locked map; there are passwords now
				settings.set_allow_player_change(true);
				// language of map becomes server language
				settings.set_name_language_iso(translator::get_lang()->iso_base);

				nwc_auth_player_t::init_player_lock_server(this);

				last_active_player_nr = active_player_nr;
			}
		}
	}
}


// LOAD, not save
// just the preliminaries, opens the file, checks the versions ...
bool karte_t::load(const char *filename)
{
	begin_world_change();
	dbg->message("karte_t::load", "suspending private car threads");
#ifdef MULTI_THREAD
	suspend_private_car_threads(); // Necessary here to prevent thread deadlocks.
#endif

	cbuffer_t name;
	bool ok = false;
	bool restore_player_nr = false;
	bool server_reload_pwd_hashes = false;
	mute_sound(true);
	display_show_load_pointer(true);
	loadsave_t file;
	time_interval_signals_to_check.clear();

	// clear hash table with missing paks (may cause some small memory loss though)
	missing_pak_names.clear();

	dbg->message("karte_t::load", "loading game from '%s'", filename);

	// reloading same game? Remember pos
	const koord oldpos = settings.get_filename()[0]>0  &&  strncmp(filename,settings.get_filename(),strlen(settings.get_filename()))==0 ? viewport->get_world_position() : koord::invalid;

	if(  strstart(filename, "net:")  ) {

		// probably finish network mode?
		if(  env_t::networkmode  ) {
			network_core_shutdown();
		}
		dr_chdir( env_t::user_dir );
		const char *err = network_connect(filename+4, this);
		if(err) {
			create_win( new news_img(err), w_info, magic_none );
			display_show_load_pointer(false);
			step_mode = NORMAL;
			return false;
		}
		else {
			env_t::networkmode = true;
			name.printf( "client%i-network.sve", network_get_client_id() );
			restore_player_nr = strcmp( last_network_game.c_str(), filename )==0;
			if(  !restore_player_nr  ) {
				last_network_game = filename;
			}
		}
	}
	else {
		// probably finish network mode first?
		if(  env_t::networkmode  ) {
			if(  env_t::server  ) {
				char fn[256];
				sprintf( fn, "server%d-network.sve", env_t::server );
				if(  strcmp(filename, fn) != 0  ) {
					// stay in networkmode, but disconnect clients
					dbg->warning("karte_t::load","disconnecting all clients");
					network_reset_server();
				}
				else {
					// read password hashes from separate file
					// as they are not in the savegame to avoid sending them over network
					server_reload_pwd_hashes = true;
				}
			}
			else {
				// check, if reload during sync
				char fn[256];
				sprintf( fn, "client%i-network.sve", network_get_client_id() );
				if(  strcmp(filename,fn)!=0  ) {
					// no sync => finish network mode
					dbg->warning("karte_t::load","finished network mode");
					network_disconnect();
					// closing the socket will tell the server, I am away too
				}
			}
		}
		name.append(filename);
	}

	if(file.rd_open(name) != loadsave_t::FILE_STATUS_OK) {

		if(file.get_version_int() == 0 || file.get_version_int() > loadsave_t::int_version(env_t::savegame_version_str, NULL).version) {
			dbg->warning("karte_t::load()", translator::translate("WRONGSAVE") );
			dbg->warning("karte_t::load()", "Version is %u (Ex %u.%u)", file.get_version_int(), file.get_extended_version(), file.get_extended_revision());
			create_win( new news_img("WRONGSAVE"), w_info, magic_none );
		}
		else {
			dbg->warning("karte_t::load()", translator::translate("Kann Spielstand\nnicht laden.\n") );
			create_win(new news_img("Kann Spielstand\nnicht laden.\n"), w_info, magic_none);
		}
	}
	else if(file.is_version_less(84, 6)) {
		// too old
		dbg->warning("karte_t::load()", translator::translate("WRONGSAVE") );
		create_win(new news_img("WRONGSAVE"), w_info, magic_none);
	}
	else {
		DBG_MESSAGE("karte_t::load()","Savegame version is %u", file.get_version_int());

		file.set_buffered(true);
		load(&file);

		if(  env_t::server  ) {
			// since the sync should have been the last command on the clients due to tcp, only clear command queue on the server
			clear_command_queue();

			step_mode = FIX_RATIO;

			// meaningless to use a locked map; there are passwords now
			settings.set_allow_player_change(true);
			// language of map becomes server language
			settings.set_name_language_iso(translator::get_lang()->iso_base);

			if(  server_reload_pwd_hashes  ) {
				char fn[256];
				sprintf( fn, "server%d-pwdhash.sve", env_t::server );
				loadsave_t pwdfile;
				if(  pwdfile.rd_open(fn) == loadsave_t::FILE_STATUS_OK  ) {
					rdwr_player_password_hashes( &pwdfile );
					// correct locking info
					nwc_auth_player_t::init_player_lock_server(this);
					pwdfile.close();
				}
				else
				{
					dbg->warning("karte_t::load()", "Could not load %s. Passwords will be reset", fn);
				}
			}
		}
		else if(  env_t::networkmode  ) {
			step_mode = PAUSE_FLAG|FIX_RATIO;
			switch_active_player( last_active_player_nr, true );
			if(  is_within_limits(oldpos)  ) {
				// go to position when last disconnected
				viewport->change_world_position( oldpos );
			}
		}
		else {
			step_mode = NORMAL;
		}

		ok = true;
		file.close();

		if(  !scenario->rdwr_ok()  ) {
			// error during loading of savegame of scenario
			const char* err = scenario->get_error_text();
			if (err == NULL) {
				err = "Loading scenario failed.";
			}
			create_win( new news_img( err ), w_info, magic_none);
			delete scenario;
			scenario = new scenario_t(this);
		}
		else if(  !env_t::networkmode  ||  !env_t::restore_UI  ) {
			// warning message about missing paks
			if(  !missing_pak_names.empty()  ) {

				cbuffer_t msg;
				msg.append("<title>");
				msg.append(translator::translate("Missing pakfiles"));
				msg.append("</title>\n");

				cbuffer_t error_paks;
				cbuffer_t warning_paks;

				cbuffer_t paklog;
				paklog.append( "\n" );
				for(auto const& i : missing_pak_names) {
					if (i.value <= MISSING_ERROR) {
						error_paks.append(translator::translate(i.key));
						error_paks.append("<br>\n");
						paklog.append( i.key );
						paklog.append("\n" );
					}
					else {
						warning_paks.append(translator::translate(i.key));
						warning_paks.append("<br>\n");
					}
				}

				if(  error_paks.len()>0  ) {
					msg.append("<h1>");
					msg.append(translator::translate("Pak which may cause severe errors:"));
					msg.append("</h1><br>\n");
					msg.append("<br>\n");
					msg.append( error_paks );
					msg.append("<br>\n");
					dbg->warning( "The following paks are missing and may cause errors", paklog );
				}

				if(  warning_paks.len()>0  ) {
					msg.append("<h1>");
					msg.append(translator::translate("Pak which may cause visual errors:"));
					msg.append("</h1><br>\n");
					msg.append("<br>\n");
					msg.append( warning_paks );
					msg.append("<br>\n");
				}

				help_frame_t *win = new help_frame_t();
				win->set_text( msg );
				create_win(win, w_info, magic_pakset_info_t);
			}
			// do not notify if we restore everything
			create_win( new news_img("Spielstand wurde\ngeladen!\n"), w_time_delete, magic_none);
		}
		set_dirty();

		reset_timer();
		recalc_average_speed(true);
		// The average car speeds are derived from the pakset and the current
		// timeline month, so recompute them from the timeline-filtered pools
		// rather than keeping values computed by an older build.
		set_citycar_speed_average();
		mute_sound(false);

		tool_t::update_toolbars();
		toolbar_last_used_t::last_used_tools->clear();
		set_tool( tool_t::general_tool[TOOL_QUERY], get_active_player() );
	}

	settings.set_filename(filename);
	display_show_load_pointer(false);

	calc_generic_road_time_per_tile_city();
	calc_generic_road_time_per_tile_intercity();
	calc_max_road_check_depth();

#ifdef DEBUG_MARCHETTI_CONSTANT
	passengers_generated_this_month = 0;
	total_journey_time_tolerance_this_month = 0;
	passengers_this_month_with_tolerance_of_over_10_hours = 0;
	passengers_this_month_with_tolerance_of_under_10_minutes = 0;
	passengers_this_month_with_tolerance_of_under_30_minutes = 0;
	passengers_this_month_with_tolerance_of_under_1_hour = 0;
	passengers_this_month_with_tolerance_of_under_3_hours = 0;

	passengers_travelled_this_month = 0;
	passengers_travelled_this_month_with_tolerance_of_under_10_minutes = 0;
	total_journey_times_this_month = 0;
#endif

	return ok;
}

#ifdef MULTI_THREAD
static pthread_mutex_t height_mutex = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
#endif

void karte_t::plans_finish_rd( sint16 x_min, sint16 x_max, sint16 y_min, sint16 y_max )
{
	sint8 min_h = 127, max_h = -128;
	for(  int y = y_min;  y < y_max;  y++  ) {
		for(  int x = x_min; x < x_max;  x++  ) {
			const planquadrat_t *plan = access_nocheck(x,y);
			const int boden_count = plan->get_boden_count();
			for(  int schicht = 0;  schicht < boden_count;  schicht++  ) {
				grund_t *gr = plan->get_boden_bei(schicht);
				if(  min_h > gr->get_hoehe()  ) {
					min_h = gr->get_hoehe();
				}
				else if(  max_h < gr->get_hoehe()  ) {
					max_h = gr->get_hoehe();
				}
				for(  int n = 0;  n < gr->get_top();  n++  ) {
					obj_t *obj = gr->obj_bei(n);
					if(obj) {
						obj->finish_rd();
					}
				}
				if(  load_version.version<=111000  &&  gr->ist_natur()  ) {
					gr->sort_trees();
				}
				gr->calc_image();
			}
		}
	}
	// update heights
#ifdef MULTI_THREAD
	pthread_mutex_lock( &height_mutex );
	if(  min_height > min_h  ) {
		min_height = min_h;
	}
	if(  max_height < max_h  ) {
		max_height = max_h;
	}
	pthread_mutex_unlock( &height_mutex );
#else
	min_height = min_h;
	max_height = max_h;
#endif
}

void karte_t::clear_checklist_history()
{
	// TODO: either explain or remove the use of pre-increment (++i)
	for(  int i=0;  i<LAST_CHECKLISTS_COUNT;  ++i  ) {
		last_checklists[i] = checklist_t();
	}
}

void karte_t::clear_checklist_rands()
{
	for(  int i = 0;  i < CHK_RANDS  ;  i++  ) {
		rands[i] = 0;
	}
}

void karte_t::clear_checklist_debug_sums()
{
	for(  int i = 0;  i < CHK_DEBUG_SUMS  ;  i++  ) {
		debug_sums[i] = 0;
	}
}

void karte_t::clear_all_checklists()
{
	clear_checklist_history();
	clear_checklist_rands();
	clear_checklist_debug_sums();
}

// Reconstruct the industry density proportion.
// @author: jamespetts, martin509
// Loading a game - must set this to zero here and recalculate.
void karte_t::recalc_idp() {
	uint32 consumer_density = 0;
	uint32 old_density = 0;
	uint32 weight;
	vector_tpl<const goods_desc_t*> goods_list; //list of goods that have consumer-only industries that accept them

	FOR(vector_tpl<fabrik_t*>, factory, fab_list)
	{
		const factory_desc_t* factory_type = factory->get_desc();
		if (!factory_type->is_electricity_producer())
		{
			// Power stations are excluded from the target weight:
			// a different system is used for them.
			weight = max(factory_type->get_distribution_weight(), 1); // To prevent divisions by zero
			// The all-industry total is retained only for the load-time
			// recalculation of pre-rework saves; it uses the same unit
			// as industry_density_contribution() so that the ratio in
			// the difference calculation below keeps its meaning.
			old_density += (1000 / weight);
			if (factory_type->is_consumer_only()) {
				consumer_density += industry_density_contribution(factory_type);
				for (uint32 i = 0; i < factory->get_input().get_count(); i++) {
					if (factory->get_input().get_count() > 0) {
						goods_list.append_unique(factory->get_input()[i].get_typ());
					}
				}
			}
		}
	}



	sint32 total_prod = 0;
	sint32 total_cons = 0;

	//get the average overproduction of inputs for consumers in the world for every single 'final' good
	for (auto const good : goods_list) {
		sint32 global_good_prod = factory_builder_t::get_global_production(good);
		if (global_good_prod > 0) {
			total_prod += global_good_prod;
			total_cons += factory_builder_t::get_global_consumption(good);
		}

	}
	// Guard against zero total consumption (e.g. a save whose chains are broken, so every
	// bottleneck-adjusted production is 0 and no good passes the filter above): fall back to
	// neutral 100% rather than dividing by zero.
	uint32 average_overproduction = 100;
	if (total_cons > 0) {
		average_overproduction = (uint32)(((sint64)total_prod*100) / ((sint64)total_cons));
	}

	uint32 target_density = (uint32)(((sint64)consumer_density * average_overproduction) / 100);

	if (old_density > 0) {
		// Compensate for an increase in consumers increasing the overall industry density of the world.
		// Signed 64-bit arithmetic throughout: the difference can exceed old_density (unbounded
		// overproduction scaling with small total_cons), which wrapped the unsigned subtraction
		// below to near UINT32_MAX and produced runaway industry growth.
		sint64 difference = (sint64)target_density - (sint64)consumer_density;
		sint64 adjusted = (((sint64)old_density - difference) * (sint64)target_density) / (sint64)old_density;
		target_density = adjusted > 0 ? (uint32)adjusted : 0;
	}
	// else: a save with no non-power factories; keep the uncompensated target density.

	const sint64 citizens = finance_history_month[0][WORLD_CITIZENS];
	if (citizens <= 0) {
		// No population figure to scale against (all densities are per million citizens):
		// leave the loaded proportion untouched rather than dividing by zero.
		return;
	}
	target_density = (uint32)(((uint64)target_density * 1000000ll) / citizens);

	if (industry_density_proportion == 0) { //if IDP isn't set, set it to whatever current consumer density is, or target density, whichever larger (to prevent shrinkage of consumers)
		industry_density_proportion = (uint32)(((uint64)consumer_density * 1000000ll) / citizens);
		industry_density_proportion = max(industry_density_proportion, target_density);
	}
	else { //if IDP is already set then it is likely greater than target density, but keep it as a lower bound just in case
		industry_density_proportion = min(industry_density_proportion, target_density);
	}

	//this assumes that new consumer industries being added will have a similar amount of consumption per distribution weight as usual
}

uint32 karte_t::industry_density_contribution(const factory_desc_t* desc) const
{
	// Power stations are excluded: a different system is used for them.
	// A factory with products is not a consumer-only industry.
	// The weight is clamped to prevent divisions by zero.
	if (desc->is_electricity_producer() || !desc->is_consumer_only()) {
		return 0;
	}
	return 1000u / (uint32)max(desc->get_distribution_weight(), 1);
}

void karte_t::recalc_actual_density() {
	actual_industry_density = 0;

	FOR(vector_tpl<fabrik_t*>, factory, fab_list)
	{
		actual_industry_density += industry_density_contribution(factory->get_desc());
	}
}

void karte_t::load(loadsave_t *file)
{
	begin_world_change();
	if(  env_t::networkmode  ) {
		clear_all_checklists();
	}

	intr_disable();
	dbg->message("karte_t::load()", "Prepare for loading" );
	dbg->message("karte_t::load()", "Time is now: %i", dr_time());
	for (uint8 sp_nr = 0; sp_nr < MAX_PLAYER_COUNT; sp_nr++) {
		if (two_click_tool_t* tool = dynamic_cast<two_click_tool_t*>(selected_tool[sp_nr])) {
			tool->cleanup();
		}
	}
	destroy_all_win(true);

	clear_random_mode(~LOAD_RANDOM);
	set_random_mode(LOAD_RANDOM);
	destroy();

	loadingscreen_t ls(translator::translate("Loading map ..."), 1, true, true );

	// Added by : Knightly
	path_explorer_t::initialise(this);

#ifdef MULTI_THREAD
	// The worker threads are NOT created here: they are created at the end of
	// the loading process (below), so that no worker can read world or settings
	// state while it is still being rewritten here.
#endif

	tile_counter = 0;
	simloops = 60;

	rdwr_gamestate(file, &ls);

	// now the player can be loaded
	for(int i=0; i<MAX_PLAYER_COUNT; i++) {
		if(  players[i]  ) {
			players[i]->rdwr(file);
			settings.player_active[i] = players[i]->is_active();
		}
		else {
			settings.player_active[i] = false;
		}
		ls.set_progress( (get_size().y*3)/2+128+8*i );
	}
DBG_MESSAGE("karte_t::load()", "players loaded");

	// loading messages
	if(  file->is_version_atleast(102, 5)  ) {
		msg->rdwr(file);
	}
	else if(  !env_t::networkmode  ) {
		msg->clear();
	}
DBG_MESSAGE("karte_t::load()", "messages loaded");

	// nachdem die welt jetzt geladen ist koennen die Blockstrecken neu
	// angelegt werden
	old_blockmanager_t::finish_rd(this);
	DBG_MESSAGE("karte_t::load()", "blocks loaded");

	sint32 mi,mj;
	file->rdwr_long(mi);
	file->rdwr_long(mj);
	DBG_MESSAGE("karte_t::load()", "Setting view to %d,%d", mi,mj);
	viewport->change_world_position( koord3d(mi,mj,0) );

	// right season for recalculations
	recalc_season_snowline(false);

DBG_MESSAGE("karte_t::load()", "%d ways loaded",weg_t::get_alle_wege().get_count());

	ls.set_progress( (get_size().y*3)/2+256 );

	world_xy_loop(&karte_t::plans_finish_rd, SYNCX_FLAG);

	if(  file->is_version_less(112, 7)  ) {
		// set transitions - has to be done after plans_finish_rd
		world_xy_loop(&karte_t::recalc_transitions_loop, 0);
	}

	ls.set_progress( (get_size().y*3)/2+256+get_size().y/8 );

DBG_MESSAGE("karte_t::load()", "laden_abschliesen for tiles finished" );

	// must finish loading cities first before cleaning up factories
	weighted_vector_tpl<stadt_t*> new_weighted_cities(cities.get_count() + 1);
	for(auto const s : cities) {
		s->finish_rd();
		new_weighted_cities.append(s, s->get_einwohner());
		INT_CHECK("simworld 1278");
	}
	swap(cities, new_weighted_cities);
	DBG_MESSAGE("karte_t::load()", "cities initialized");

	ls.set_progress( (get_size().y*3)/2+256+get_size().y/4 );

	DBG_MESSAGE("karte_t::load()", "clean up factories");
	for(auto const f : fab_list)
	{
		f->finish_rd();
	}

DBG_MESSAGE("karte_t::load()", "%d factories loaded", fab_list.get_count());

	ls.set_progress( (get_size().y*3)/2+256+get_size().y/3 );

	// resolve dummy stops into real stops first ...
	for(auto const i : haltestelle_t::get_alle_haltestellen())
	{
		if (i->get_owner() && i->existiert_in_welt()) {
			i->finish_rd(file->get_extended_version() < 10);
		}
	}

	// ... before removing dummy stops
	for(  vector_tpl<halthandle_t>::const_iterator i=haltestelle_t::get_alle_haltestellen().begin(); i!=haltestelle_t::get_alle_haltestellen().end();  ) {
		halthandle_t const h = *i;
		if (!h->get_owner() || !h->existiert_in_welt()) {
			// this stop was only needed for loading goods ...
			haltestelle_t::destroy(h);	// remove from list
		}
		else {
				++i;
		}
	}

	// Repair pass for stale halt list entries. Halts destroyed above that had no
	// tiles (e.g. dummy stops for buildings missing from the pakset) cannot clean
	// their cached tile halt lists, as the destructor's cleanup bounding box is
	// derived from the tiles; their unbound handles would otherwise survive into
	// simulation and crash halt list consumers. This pass is deterministic (fixed
	// map order, deterministic predicate), so all network peers loading the same
	// savegame perform it identically.
	uint32 purged_haltlist_entries = 0;
	for(  uint32 nr = 0;  nr < (uint32)cached_grid_size.x * (uint32)cached_grid_size.y;  nr++  ) {
		purged_haltlist_entries += plan[nr].purge_unbound_from_haltlist();
	}
	if(  purged_haltlist_entries > 0  ) {
		dbg->warning("karte_t::load()", "purged %u unbound halt handle(s) from tile haltlists (halts missing from the pakset or destroyed during loading)", purged_haltlist_entries);
		// The factories' nearby-halt lists were computed by finish_rd() BEFORE the
		// dummy stops above were destroyed and may retain the unbound handles, so
		// rebuild them from the now clean halt lists.
		FOR(vector_tpl<fabrik_t*>, const f, fab_list) {
			f->recalc_nearby_halts();
		}
	}

	ls.set_progress( (get_size().y*3)/2+256+(get_size().y*3)/8 );

	// adding lines and other stuff for convois
	for(unsigned i=0;  i<convoi_array.get_count();  i++ ) {
		convoihandle_t cnv = convoi_array[i];
		cnv->finish_rd();
		// was deleted during loading => use same position again
		if(!cnv.is_bound()) {
			i--;
		}
	}
	haltestelle_t::end_load_game();

	// register all line stops and change line types, if needed
	for(int i=0; i<MAX_PLAYER_COUNT ; i++) {
		if(  players[i]  ) {
			players[i]->finish_rd();
		}
	}


#if 0
	// reroute goods for benchmarking
	dt = dr_time();
	for(auto const i : haltestelle_t::get_alle_haltestellen())
	{
		sint16 dummy = 0x7FFF;
		i->reroute_goods(dummy);
	}
	DBG_MESSAGE("reroute_goods()","for all haltstellen_t took %ld ms", dr_time()-dt );
#endif

	// load history/create world history
	if(file->is_version_less(99, 18)) {
		restore_history();
	}
	else
	{
		for(int year = 0; year < MAX_WORLD_HISTORY_YEARS; year++)
		{
			for(int cost_type = 0; cost_type < MAX_WORLD_COST; cost_type++)
			{
				if(file->get_extended_version() < 12 && (cost_type == WORLD_JOBS || cost_type == WORLD_VISITOR_DEMAND || cost_type == WORLD_CAR_OWNERSHIP))
				{
					finance_history_year[year][cost_type] = 0;
				}
				else
				{
					file->rdwr_longlong(finance_history_year[year][cost_type]);
				}
			}
		}
		for(int month = 0; month < MAX_WORLD_HISTORY_MONTHS; month++)
		{
			for(int cost_type = 0; cost_type < MAX_WORLD_COST; cost_type++)
			{
				if(file->get_extended_version() < 12 && (cost_type == WORLD_JOBS || cost_type == WORLD_VISITOR_DEMAND || cost_type == WORLD_CAR_OWNERSHIP))
				{
					finance_history_year[month][cost_type] = 0;
				}
				else
				{
					file->rdwr_longlong(finance_history_month[month][cost_type]);
				}
			}
		}
		last_month_bev = finance_history_month[1][WORLD_CITIZENS];
	}

	// finally: do we run a scenario?
	if(file->is_version_atleast(99, 18)) {
		scenario->rdwr(file);
	}

	// restore locked state
	// network game this will be done in nwc_sync_t::do_command
	if(  !env_t::networkmode  ) {
		for(  uint8 i=0;  i<PLAYER_UNOWNED;  i++  ) {
			if(  players[i]  ) {
				players[i]->check_unlock( player_password_hash[i] );
			}
		}
	}

	// initialize lock info for local server player
	// if call from sync command, lock info will be corrected there
	if(  env_t::server  ) {
		nwc_auth_player_t::init_player_lock_server(this);
	}

	if(file->get_extended_version() >= 2)
	{
		file->rdwr_short(base_pathing_counter);
	}
	if( file->get_extended_version() >= 7 && file->get_extended_version() < 9 && file->is_version_less(110, 6) ) {
		double old_proportion = industry_density_proportion / 10000.0;
		file->rdwr_double(old_proportion);
		industry_density_proportion = old_proportion * 10000.0;
		DBG_MESSAGE("karte_t::load()", "old industry density proportion loaded: %ld", industry_density_proportion);
		// Saves before Extended revision 38 store the proportion in the
		// 100-based unit; convert it to the 1000-based unit before
		// recalc_idp() clamps it against the recomputed target.
		if (!file->is_version_ex_atleast(15, 38)) {
			industry_density_proportion *= 10u;
		}
		recalc_idp();
	}
	else if( file->get_extended_version() >= 9 && file->is_version_atleast(110, 6) ) {
		if(file->get_extended_version() > 15 || (file->get_extended_version() == 15 && file->get_extended_revision() >= 1))
		{
			// Saves written by the consumption-centric industry generation rework (revision 1+):
			// the stored proportion is already on the consumer-only basis, so no basis conversion is needed.
			file->rdwr_long(industry_density_proportion);
			if (!file->is_version_ex_atleast(15, 38)) {
				// Saves before Extended revision 38 store the proportion
				// in the 100-based unit; convert it to the 1000-based unit.
				industry_density_proportion *= 10u;
			}
			DBG_MESSAGE("karte_t::load()", "industry density proportion loaded : % ld", industry_density_proportion);

		}
		else if (file->get_extended_version() >= 11) {
			// Pre-rework saves (base ex-15 revision 0 and the 11.x-14.x series): the stored proportion
			// counts all industries, so convert it to the consumer-only basis.
			file->rdwr_long(industry_density_proportion);
			DBG_MESSAGE("karte_t::load()", "old industry density proportion loaded: %ld", industry_density_proportion);
			// Saves before Extended revision 38 store the proportion in the
			// 100-based unit; convert it to the 1000-based unit before
			// recalc_idp() clamps it against the recomputed target.
			if (!file->is_version_ex_atleast(15, 38)) {
				industry_density_proportion *= 10u;
			}
			recalc_idp();
		}
		else
		{
			// 9.x-10.x series: strip the 0x8000 new-format tag (or scale the old low-precision integer),
			// then convert to the consumer-only basis as above.
			uint32 idp = 0;
			file->rdwr_long(idp);
			idp = (idp & 0x8000) != 0 ? idp & 0x7FFF : idp * 150;
			industry_density_proportion = idp;
			DBG_MESSAGE("karte_t::load()", "older industry density proportion loaded: %ld", industry_density_proportion);
			// Saves before Extended revision 38 store the proportion in the
			// 100-based unit; convert it to the 1000-based unit before
			// recalc_idp() clamps it against the recomputed target.
			if (!file->is_version_ex_atleast(15, 38)) {
				industry_density_proportion *= 10u;
			}
			recalc_idp();
		}
	}
	else if(file->is_loading())
	{
		// Reconstruct the actual industry density.
		// @author: jamespetts
		// Loading a game - must set this to zero here and recalculate.
		actual_industry_density = 0;
		for(auto factory : fab_list)
		{
			actual_industry_density += industry_density_contribution(factory->get_desc());
		}
		industry_density_proportion = ((sint64)actual_industry_density * 1000000ll) / finance_history_month[0][WORLD_CITIZENS];
	}

	if(  file->get_extended_version() >=9 && file->is_version_atleast(110, 0)  ) {
		if(file->get_extended_version() < 11)
		{
			// Was next_private_car_update_month
			uint8 dummy;
			file->rdwr_byte(dummy);
		}

		// Existing values now saved in order to prevent network desyncs
		file->rdwr_long(citycar_speed_average);
		if (file->is_version_ex_less(15, 44))
		{
			// Was recheck_road_connexions. Private car routes are now refreshed
			// continuously, so the flag had no effect and is no longer saved.
			bool dummy = false;
			file->rdwr_bool(dummy);
		}
		uint32 single_city_road_time = UINT32_MAX_VALUE;
		uint32 single_intercity_road_time = UINT32_MAX_VALUE;
		if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 14)
		{
			file->rdwr_long(single_city_road_time);
			file->rdwr_long(single_intercity_road_time);
		}
		else
		{
			uint16 tmp = 0;
			file->rdwr_short(tmp);
			single_city_road_time = tmp == 65535 ? UINT32_MAX_VALUE : (uint32)tmp;
			file->rdwr_short(tmp);
			single_intercity_road_time = tmp == 65535 ? UINT32_MAX_VALUE : (uint32)tmp;
		}
		if (file->is_version_ex_atleast(15, 14))
		{
			for (uint8 g_class = 0; g_class < MAX_PASSENGER_CLASSES; g_class++)
			{
				file->rdwr_long(citycar_speed_average_by_class[g_class]);
				file->rdwr_long(generic_road_time_per_tile_city[g_class]);
				file->rdwr_long(generic_road_time_per_tile_intercity[g_class]);
			}
		}
		else
		{
			// Saves before revision 14 store one value per datum: apply it to
			// every passenger class.
			for (uint8 g_class = 0; g_class < MAX_PASSENGER_CLASSES; g_class++)
			{
				citycar_speed_average_by_class[g_class] = citycar_speed_average;
				generic_road_time_per_tile_city[g_class] = single_city_road_time;
				generic_road_time_per_tile_intercity[g_class] = single_intercity_road_time;
			}
		}
		file->rdwr_long(max_road_check_depth);
		if (file->get_extended_version() < 10)
		{
			double old_density = actual_industry_density / 100.0;
			file->rdwr_double(old_density);
			actual_industry_density = old_density * 100.0;
		}
		else
		{
			file->rdwr_long(actual_industry_density);
		}
		DBG_MESSAGE("karte_t::load()", "actual industry density loaded: %ld", actual_industry_density);
		if (!file->is_version_ex_atleast(15, 38))
		{
			// Saved by a build older than Extended save revision 38: the stored
			// value uses the 100-based unit and can also be on an old basis
			// (all industries, or with electricity producers counted) or
			// drifted, so rebuild it from the loaded factory list using the
			// one definition in the 1000-based unit. Saves from revision 38
			// onward hold the value the runtime adjust sites maintain under
			// the same definition and are honoured.
			recalc_actual_density();
			DBG_MESSAGE("karte_t::load()", "industry density rebuilt from the factory list: %ld", actual_industry_density);
		}
		if(  fab_list.empty() && file->is_version_less(111, 1)  ) {
			// Correct some older saved games where the actual industry density was over-stated.
			actual_industry_density = 0;
		}
	}

	if(file->get_extended_version() >= 12)
	{
#ifdef MULTI_THREAD
		// The mutex exists only while the worker threads are initialised;
		// during loading, the threads are created only at the end of this
		// function, so there is nothing to synchronise with here.
		if (threads_initialised)
		{
			pthread_mutex_lock(&step_passengers_and_mail_mutex);
		}
#endif
		file->rdwr_long(next_step_passenger);
		file->rdwr_long(next_step_mail);

#ifdef MULTI_THREAD
		if (threads_initialised)
		{
			pthread_mutex_unlock(&step_passengers_and_mail_mutex);
		}
#endif

#ifdef MULTI_THREAD
		// Value of get_parallel_operations() while the halt constructors ran
		// above; compared against the adopted value below.
		const sint32 po_before_halt_sizing = get_parallel_operations();
#endif
		if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 13)
		{
			if (env_t::networkmode)
			{
				if (env_t::server)
				{
					// As above: store the effective work-split size, clamped to >= 1.
					sint32 po = get_parallel_operations();
					file->rdwr_long(po);
					parallel_operations = 0;
				}
				else
				{
					file->rdwr_long(parallel_operations);
				}
			}
			else
			{
				sint32 dummy;
				file->rdwr_long(dummy);
				parallel_operations = -1;
			}
		}

#ifdef MULTI_THREAD
		// Halts constructed during this load were sized from the pre-adoption
		// parallel-operations value. The adopted value (server's work split on a
		// network client) drives all worker indexing and drain loops, so any
		// halt whose array is now too small must be grown; otherwise its cargo
		// would be read and written out of bounds by the passenger/mail
		// workers.
		{
			const sint32 new_slots = get_parallel_operations() + 2;
			// haltestelle_t::haltestelle_t(loadsave_t*) sized the arrays as
			// max(po_before + 2, env_t::num_threads + 1), so only grow.
			if (new_slots > max(po_before_halt_sizing + 2, env_t::num_threads + 1))
			{
				for (auto const halt : haltestelle_t::get_alle_haltestellen())
				{
					halt->resize_transferring_cargoes(new_slots);
				}
			}
		}
#endif
	}

#ifndef MULTI_THREAD
	delete[] transferring_cargoes;
	transferring_cargoes = new vector_tpl<transferring_cargo_t>[1];
#endif

	// The transferring cargoes must be staged in a local vector here: in
	// multi-threaded builds, the transferring_cargoes array is allocated by
	// init_threads(), which now runs only at the end of the loading process
	// (see below), so that no worker thread can read state that is still
	// being rewritten here.
	vector_tpl<transferring_cargo_t> loaded_transferring_cargoes;

	if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 15)
	{
		uint32 count = 0;
		sint64 ready;
		ware_t ware;

		file->rdwr_long(count);

		for (uint32 i = 0; i < count; i++)
		{
			file->rdwr_longlong(ready);
			ware.rdwr(file);

			transferring_cargo_t tc;
			tc.ready_time = ready;
			tc.ware = ware;
			// On re-loading, there is no need to distribute the
			// cargoes about different members of this array.
			loaded_transferring_cargoes.append(tc);
			fabrik_t* fab = fabrik_t::get_fab(tc.ware.get_zielpos());
			if (fab)
			{
				fab->update_transit(tc.ware, true);
			}
		}
	}

	// show message about server
	if(  file->is_version_atleast(112, 8)  ) {
		xml_tag_t t( file, "motd_t" );
		char msg[32766];
		file->rdwr_str( msg, 32766 );
		if(  *msg  &&  !env_t::server  ) {
			// if not empty ...
			help_frame_t *win = new help_frame_t();
			win->set_text( msg );
			create_win(win, w_info, magic_motd);
		}
	}

	if (file->get_extended_version() >= 15 || (file->get_extended_version() == 14 && file->get_extended_revision() >= 19))
	{
		if (file->get_extended_version() == 14 && file->get_extended_revision() < 20)
		{
			// Was city_heavy_step_index
			uint32 dummy = 0;
			file->rdwr_long(dummy);
		}
	}

	if (file->get_extended_version() >= 15 || (file->get_extended_version() == 14 && file->get_extended_revision() >= 20))
	{
		file->rdwr_long(weg_t::private_car_routes_currently_reading_element);
	}

	// Either reload the path explorer data or refresh the routing.
	bool path_explorer_data_saved = false;
	if ((file->get_extended_version() >= 15 || (file->get_extended_version() >= 14 && file->get_extended_revision() >= 8)) && path_explorer_data_in_save)
	{
		path_explorer_data_saved = true;
		path_explorer_t::rdwr(file);
	}

	if (!path_explorer_data_saved || path_explorer_t::must_refresh_on_loading)
	{
		path_explorer_t::full_instant_refresh();
	}
	else if (path_explorer_t::get_comfort_settings_overridden_on_loading())
	{
		// The simuconf overrides replaced the comfort cost model after the
		// saved route tables were built. Rebuild them under the new model.
		path_explorer_t::refresh_all_categories(false);
	}

	path_explorer_t::reset_must_refresh_on_loading();
	path_explorer_t::reset_comfort_settings_overridden_on_loading();

	cities_awaiting_private_car_route_check.clear();
	if (file->get_extended_version() >= 15 || (file->get_extended_version() == 14 && file->get_extended_revision() >= 35))
	{
		uint32 count = 0;
		file->rdwr_long(count);

		for (uint32 i = 0; i < count; i++)
		{
			koord location;
			location.rdwr(file);
			stadt_t* city = get_city(location);
			cities_awaiting_private_car_route_check.append(city);
		}

		file->rdwr_long(cities_to_process);

		// The saved counters must satisfy the rendezvous invariant
		// (cities_to_process == claims + running + suspended, with no worker
		// running at load, hence 0 <= cities_to_process <= queued cities).
		// Unrestorable values would deadlock the first step's
		// await_private_car_threads(), so repair them here deterministically
		// (all peers loading the same file compute the same repair).
		const uint32 queued_cities = cities_awaiting_private_car_route_check.get_count();
		const uint32 city_count = cities.get_count();
		if (count > city_count)
		{
			dbg->warning("karte_t::load", "Discarding corrupt private car route queue (queued %u cities, but the world has only %u cities); the routes will be re-recorded", count, city_count);
			cities_awaiting_private_car_route_check.clear();
			cities_to_process = 0;
		}
		else if (cities_to_process < 0 || cities_to_process > (sint32)queued_cities)
		{
			dbg->warning("karte_t::load", "Repairing corrupt private car route progress (cities_to_process %d with %u cities queued); the routes will be re-recorded", cities_to_process, queued_cities);
			cities_to_process = cities_to_process < 0 ? 0 : (sint32)queued_cities;
		}
	}

	// MUST be at the end of the load/save routine.
	if(  file->is_version_atleast(102, 4)  ) {
		file->rdwr_byte( active_player_nr );
		active_player = players[active_player_nr];
		if(  env_t::restore_UI  ) {
			/* restore all open windows
			 * otherwise it will be ignored
			 * which is save, since it is the end of file
			 */
			rdwr_all_win( file );
		}
	}

	// Check attractions' road connexions
	for(auto const i : world_attractions)
	{
		i->check_road_tiles(false);
	}

	file->set_buffered(false);
	clear_random_mode(LOAD_RANDOM);

	// loading finished, reset savegame version to current
	load_version = loadsave_t::int_version( env_t::savegame_version_str, NULL );

	load_version.extended_version = EX_VERSION_MAJOR;
	load_version.extended_revision = EX_VERSION_MINOR;

	for(auto const dep : depot_t::get_depot_list())
	{
		// This must be done here, as the cities have not been initialised on loading.
		dep->add_to_world_list();
	}

	pedestrian_t::check_timeline_pedestrians();

	for (uint32 i = 0; i <= noise_barrier_wt; i++)
	{
		sound_cooldown_timer[i] = 0;
	}

	calc_max_vehicle_speeds();

#ifdef MULTI_THREAD
	// Create the worker threads only now that every piece of state that they
	// might read has been loaded: all of the above writes then happen-before
	// (via pthread_create) any read by any worker, so that the workers cannot
	// race with the loading process. The private car workers are created
	// suspended so that they cannot start processing the loaded city queue
	// before the first step's start_private_car_threads (which clears the
	// suspend flag); until then they park on the start condition variable.
	route_t::suspend_private_car_routing = true;
	init_threads();
	// A savegame may carry linked (shared) destination lists in the element that
	// will now be written: flag them so that the workers copy-on-write them.
	weg_t::private_car_route_map::flag_shared_lists_loaded();
	// Determinism diagnostic for network-join verification (used by the
	// join-sync test): the semantic private car route hash as loaded, before any
	// post-load stepping. The server's reload and the client's load of the same
	// transferred file must produce identical values; a difference here means
	// that loading itself is asymmetric.
	if (env_t::verbose_debug >= log_t::LEVEL_WARN)
	{
		dbg->warning("karte_t::load", "Private car route hash after load: all=%08x (cities queued %u, cities_to_process %d)", private_car_route_semantic_hash(), cities_awaiting_private_car_route_check.get_count(), cities_to_process);
	}
#endif

	// Move the staged transferring cargoes into the array allocated above by
	// init_threads() (multi-threaded builds) or directly above (otherwise).
	FOR(vector_tpl<transferring_cargo_t>, const tc, loaded_transferring_cargoes)
	{
		transferring_cargoes[0].append(tc);
	}

	dbg->warning("karte_t::load()","loaded savegame from %i/%i, next month=%i, ticks=%i (per month=1<<%i)",last_month,last_year,next_month_ticks,(sint64)ticks,karte_t::ticks_per_world_month_shift);
}


// recalcs all ground tiles on the map
void karte_t::update_map_intern(sint16 x_min, sint16 x_max, sint16 y_min, sint16 y_max)
{
	if(  (loaded_rotation + settings.get_rotation()) & 1  ) {  // 1 || 3  // ~14% faster loop blocking rotations 1 and 3
		const int LOOP_BLOCK = 128;
		for(  int xx = x_min;  xx < x_max;  xx += LOOP_BLOCK  ) {
			for(  int yy = y_min;  yy < y_max;  yy += LOOP_BLOCK  ) {
				for(  int y = yy;  y < min(yy + LOOP_BLOCK, y_max);  y++  ) {
					for(  int x = xx;  x < min(xx + LOOP_BLOCK, x_max);  x++  ) {
						const int nr = y * cached_grid_size.x + x;
						for(  uint i = 0;  i < plan[nr].get_boden_count();  i++  ) {
							plan[nr].get_boden_bei(i)->calc_image();
						}
					}
				}
			}
		}
	}
	else {
		for(  int y = y_min;  y < y_max;  y++  ) {
			for(  int x = x_min;  x < x_max;  x++  ) {
				const int nr = y * cached_grid_size.x + x;
				for(  uint i = 0;  i < plan[nr].get_boden_count();  i++  ) {
					plan[nr].get_boden_bei(i)->calc_image();
				}
			}
		}
	}
}


// recalcs all ground tiles on the map
void karte_t::update_map()
{
	// calc_image() reads neighbouring tiles while the simulation workers run.
	// Park them first. await_private_car_threads() is used rather than
	// suspend_private_car_threads(): the latter waits for every queued city,
	// which would hang on the load path, where the queue has just been restored
	// and no worker has been started yet.
	await_convoy_threads();
	await_path_explorer();
	await_passengers_and_mail_threads();
#ifdef MULTI_THREAD
	await_private_car_threads();
#endif

	DBG_MESSAGE( "karte_t::update_map()", "" );
	world_xy_loop(&karte_t::update_map_intern, SYNCX_FLAG);
	set_dirty();
}

/**
 * return an index to a halt
 * optionally limit to that owned by player player
 * by default create a new halt if none found
 * -- create_halt==true is used during loading of *old* saved games
 */
halthandle_t karte_t::get_halt_koord_index(koord k, player_t *, bool create_halt)
{
	return create_halt ? haltestelle_t::create( k, NULL ) : halthandle_t();
}


void karte_t::update_underground()
{
	DBG_MESSAGE( "karte_t::update_underground_map()", "" );
	get_view()->clear_prepared();
	world_view_t::invalidate_all();
	set_dirty();
}

void karte_t::prepare_tiles(rect_t const &new_area, rect_t const &old_area) {
	if (new_area == old_area) {
		// area already prepared
		return;
	}

	size_t const prepare_rects_capacity = rect_t::MAX_FRAGMENT_DIFFERENCE_COUNT;
	rect_t prepare_rects[prepare_rects_capacity];
	size_t const prepare_rects_length = new_area.fragment_difference(old_area, prepare_rects, prepare_rects_capacity);

	// additional tiles to prepare for correct hiding behaviour
	sint16 const prefix_tiles_x = min(grund_t::MAXIMUM_HIDE_TEST_DISTANCE, new_area.origin.x);
	sint16 const prefix_tiles_y = min(grund_t::MAXIMUM_HIDE_TEST_DISTANCE, new_area.origin.y);

	for (size_t rect_index = 0 ; rect_index < prepare_rects_length ; rect_index++) {
		rect_t const &prepare_rect = prepare_rects[rect_index];

		sint16 x_start = prepare_rect.origin.x;
		sint16 const x_end = x_start + prepare_rect.size.x;
		if (x_start == new_area.origin.x) {
			x_start-= prefix_tiles_x;
		}

		sint16 y_start = prepare_rect.origin.y;
		sint16 const y_end = y_start + prepare_rect.size.y;
		if (y_start == new_area.origin.y) {
			y_start-= prefix_tiles_y;
		}

		for (sint16 y = y_start ; y < y_end ; y++) {
			for (sint16 x = x_start ; x < x_end ; x++) {
				const planquadrat_t &tile = plan[y * cached_grid_size.x + x];
				tile.update_underground();
			}
		}
	}
}

void karte_t::update_underground_intern( sint16 x_min, sint16 x_max, sint16 y_min, sint16 y_max )
{
	for(  sint16 y = y_min;  y < y_max;  y++  ) {
		for(  sint16 x = x_min; x < x_max;  x++  ) {
			const sint16 nr = y * cached_grid_size.x + x;
			plan[nr].get_kartenboden()->check_update_underground();
			// update tunnel tiles
			for(uint8 i=1; i<plan[nr].get_boden_count(); i++) {
				grund_t *gr = plan[nr].get_boden_bei(i);
				if (gr->ist_tunnel()) {
					gr->check_update_underground();
				}
			}
		}
	}
}

void karte_t::calc_climate(koord k, bool recalc)
{
	planquadrat_t *pl = access(k);
	if(  !pl  ) {
		return;
	}

	grund_t *gr = pl->get_kartenboden();
	if(  gr  ) {
		if(  !gr->is_water()  ) {
			bool beach = false;
			if(  gr->get_pos().z == groundwater  ) {
				for(  int i = 0;  i < 8 && !beach;  i++  ) {
					grund_t *gr2 = lookup_kartenboden( k + koord::neighbours[i] );
					if(  gr2 && gr2->is_water()  ) {
						beach = true;
					}
				}
			}
			pl->set_climate( beach ? desert_climate : get_climate_at_height( max( gr->get_pos().z, groundwater + 1 ) ) );
		}
		else {
			pl->set_climate( water_climate );
		}
		pl->set_climate_transition_flag(false);
		pl->set_climate_corners(0);
	}

	if(  recalc  ) {
		recalc_transitions(k);
		for(  int i = 0;  i < 8;  i++  ) {
			recalc_transitions( k + koord::neighbours[i] );
		}
	}
}

bool karte_t::is_near_land(sint16 x, sint16 y, uint16 distance){
	//adjust distance
	distance /= get_settings().get_meters_per_tile();

	//caching previous results
	static uint16 last_distance=0;
	static sint16 last_x=-1;
	static sint16 last_y=-1;
	static bool last_ret;
	if(last_x == x && last_y == y){
		if(distance>=last_distance && last_ret){
			return true;
		}
		if(distance==last_distance){
			return last_ret;
		}
	}
	last_x=x;
	last_y=y;
	last_distance=distance;

	sint16 minx = x - distance;
	sint16 maxx = x + distance;
	sint16 miny = y - distance;
	sint16 maxy = y + distance;
	if(minx < 0) minx=0;
	if(miny < 0) miny=0;
	if(maxx > cached_grid_size.x) maxx = cached_grid_size.x-1;
	if(maxy > cached_grid_size.x) maxy = cached_grid_size.y-1;
	sint32 dist_square=distance * distance;
	sint32 cx=x;
	sint32 cy=y;

	for(sint32 j=miny; j <= maxy; j++){
		for(sint32 i=minx; i <= maxx; i++){
			if(dist_square < (j-cy) * (j-cy) + (i-cx) * (i-cx)){
				continue;
			}
			if(lookup_hgt_nocheck(i,j) > get_water_hgt_nocheck(i,j)){
				last_ret=true;
				return true;
			}
		}
	}

	last_ret=false;
	return false;
}


// fills array with neighbour heights
void karte_t::get_neighbour_heights(const koord k, sint8 neighbour_height[8][4]) const
{
	for(  int i = 0;  i < 8;  i++  ) { // 0 = nw, 1 = w etc.
		planquadrat_t *pl2 = access( k + koord::neighbours[i] );
		if(  pl2  ) {
			grund_t *gr2 = pl2->get_kartenboden();
			slope_t::type slope_corner = gr2->get_grund_hang();
			for(  int j = 0;  j < 4;  j++  ) {
				neighbour_height[i][j] = gr2->get_hoehe() + corner_sw(slope_corner);
				slope_corner /= slope_t::southeast;
			}
		}
		else {
			switch(i) {
				case 0: // nw
					neighbour_height[i][0] = groundwater;
					neighbour_height[i][1] = max( lookup_hgt( k+koord(0,0) ), get_water_hgt( k ) );
					neighbour_height[i][2] = groundwater;
					neighbour_height[i][3] = groundwater;
				break;
				case 1: // w
					neighbour_height[i][0] = groundwater;
					neighbour_height[i][1] = max( lookup_hgt( k+koord(0,1) ), get_water_hgt( k ) );
					neighbour_height[i][2] = max( lookup_hgt( k+koord(0,0) ), get_water_hgt( k ) );
					neighbour_height[i][3] = groundwater;
				break;
				case 2: // sw
					neighbour_height[i][0] = groundwater;
					neighbour_height[i][1] = groundwater;
					neighbour_height[i][2] = max( lookup_hgt( k+koord(0,1) ), get_water_hgt( k ) );
					neighbour_height[i][3] = groundwater;
				break;
				case 3: // s
					neighbour_height[i][0] = groundwater;
					neighbour_height[i][1] = groundwater;
					neighbour_height[i][2] = max( lookup_hgt( k+koord(1,1) ), get_water_hgt( k ) );
					neighbour_height[i][3] = max( lookup_hgt( k+koord(0,1) ), get_water_hgt( k ) );
				break;
				case 4: // se
					neighbour_height[i][0] = groundwater;
					neighbour_height[i][1] = groundwater;
					neighbour_height[i][2] = groundwater;
					neighbour_height[i][3] = max( lookup_hgt( k+koord(1,1) ), get_water_hgt( k ) );
				break;
				case 5: // e
					neighbour_height[i][0] = max( lookup_hgt( k+koord(1,1) ), get_water_hgt( k ) );
					neighbour_height[i][1] = groundwater;
					neighbour_height[i][2] = groundwater;
					neighbour_height[i][3] = max( lookup_hgt( k+koord(1,0) ), get_water_hgt( k ) );
				break;
				case 6: // ne
					neighbour_height[i][0] = max( lookup_hgt( k+koord(1,0) ), get_water_hgt( k ) );
					neighbour_height[i][1] = groundwater;
					neighbour_height[i][2] = groundwater;
					neighbour_height[i][3] = groundwater;
				break;
				case 7: // n
					neighbour_height[i][0] = max( lookup_hgt( k+koord(0,0) ), get_water_hgt( k ) );
					neighbour_height[i][1] = max( lookup_hgt( k+koord(1,0) ), get_water_hgt( k ) );
					neighbour_height[i][2] = groundwater;
					neighbour_height[i][3] = groundwater;
				break;
			}

			/*neighbour_height[i][0] = groundwater;
			neighbour_height[i][1] = groundwater;
			neighbour_height[i][2] = groundwater;
			neighbour_height[i][3] = groundwater;*/
		}
	}
}


void karte_t::rotate_transitions(koord k)
{
	planquadrat_t *pl = access(k);
	if(  !pl  ) {
		return;
	}

	uint8 climate_corners = pl->get_climate_corners();
	if(  climate_corners != 0  ) {
		climate_corners = (climate_corners >> 1) | ((climate_corners & 1) << 3);
		pl->set_climate_corners( climate_corners );
	}
}


void karte_t::recalc_transitions_loop( sint16 x_min, sint16 x_max, sint16 y_min, sint16 y_max )
{
	for(  int y = y_min;  y < y_max;  y++  ) {
		for(  int x = x_min; x < x_max;  x++  ) {
			recalc_transitions( koord( x, y ) );
		}
	}
}


void karte_t::recalc_transitions(koord k)
{
	planquadrat_t *pl = access(k);
	if(  !pl  ) {
		return;
	}

	grund_t *gr = pl->get_kartenboden();
	if(  !gr->is_water()  ) {
		// get neighbour corner heights
		sint8 neighbour_height[8][4];
		get_neighbour_heights( k, neighbour_height );

		// look up neighbouring climates
		climate neighbour_climate[8];
		for(  int i = 0;  i < 8;  i++  ) { // 0 = nw, 1 = w etc.
			koord k_neighbour = k + koord::neighbours[i];
			if(  !is_within_limits(k_neighbour)  ) {
				k_neighbour = get_closest_coordinate(k_neighbour);
			}
			neighbour_climate[i] = get_climate( k_neighbour );
		}

		uint8 climate_corners = 0;
		climate climate0 = get_climate(k);

		slope_t::type slope_corner = gr->get_grund_hang();
		for(  uint8 i = 0;  i < 4;  i++  ) { // 0 = sw, 1 = se etc.
			// corner_sw (i=0): tests vs neighbour 1:w (corner 2 j=1),2:sw (corner 3) and 3:s (corner 4)
			// corner_se (i=1): tests vs neighbour 3:s (corner 3 j=2),4:se (corner 4) and 5:e (corner 1)
			// corner_ne (i=2): tests vs neighbour 5:e (corner 4 j=3),6:ne (corner 1) and 7:n (corner 2)
			// corner_nw (i=3): tests vs neighbour 7:n (corner 1 j=0),0:nw (corner 2) and 1:w (corner 3)
			sint8 corner_height = gr->get_hoehe() + corner_sw(slope_corner);

			climate transition_climate = water_climate;
			climate min_climate = arctic_climate;

			for(  int j = 1;  j < 4;  j++  ) {
				if(  corner_height == neighbour_height[(i * 2 + j) & 7][(i + j) & 3]) {
					climate climatej = neighbour_climate[(i * 2 + j) & 7];
					climatej > transition_climate ? transition_climate = climatej : 0;
					climatej < min_climate ? min_climate = climatej : 0;
				}
			}

			if(  min_climate == water_climate  ||  transition_climate > climate0  ) {
				climate_corners |= 1 << i;
			}
			slope_corner /= slope_t::southeast;
		}
		pl->set_climate_transition_flag( climate_corners != 0 );
		pl->set_climate_corners( climate_corners );
	}
	gr->calc_image();
}


uint8 karte_t::sp2num(player_t *player)
{
	if(  player==NULL  ) {
		return PLAYER_UNOWNED;
	}
	for(int i=0; i<MAX_PLAYER_COUNT; i++) {
		if(players[i] == player) {
			return i;
		}
	}
	dbg->fatal( "karte_t::sp2num()", "called with an invalid player!" );
}


void karte_t::load_heightfield(settings_t* const sets)
{
	sint16 w, h;
	sint8 *h_field = NULL;
	const sint8 min_h = sets->get_minimumheight();
	const sint8 max_h = sets->get_maximumheight();

	height_map_loader_t hml(min_h, max_h, env_t::height_conv_mode);

	if(hml.get_height_data_from_file(sets->heightfield.c_str(), (sint8)(sets->get_groundwater()), h_field, w, h, false )) {
		sets->set_size(w,h);
		// create map
		init(sets,h_field);
		free(h_field);
	}
	else {
		dbg->error("karte_t::load_heightfield()","Cant open file '%s'", sets->heightfield.c_str());
		create_win( new news_img("\nCan't open heightfield file.\n"), w_info, magic_none );
	}
}


void karte_t::mark_area( const koord3d pos, const koord size, const bool mark ) const
{
	for( sint16 y=pos.y;  y<pos.y+size.y;  y++  ) {
		for( sint16 x=pos.x;  x<pos.x+size.x;  x++  ) {
			grund_t *gr = lookup( koord3d(x,y,pos.z));
			if (!gr) {
				gr = lookup_kartenboden( x,y );
			}
			if(gr) {
				if(mark) {
					gr->set_flag(grund_t::marked);
				}
				else {
					gr->clear_flag(grund_t::marked);
				}
				gr->set_flag(grund_t::dirty);
			}
		}
	}
}


void karte_t::reset_timer()
{
	// Reset timers
	long last_tick_sync = dr_time();
	mouse_rest_time = last_tick_sync;
	sound_wait_time = AMBIENT_SOUND_INTERVALL;
	intr_set_last_time(last_tick_sync);

	if(  env_t::networkmode  &&  (step_mode&PAUSE_FLAG)==0  ) {
		step_mode = FIX_RATIO;
	}

	last_step_time = last_interaction = last_tick_sync;
	last_step_ticks = ticks;

	// reinit simloop counter
	for(  int i=0;  i<32;  i++  ) {
		last_step_nr[i] = steps;
	}

	if(  step_mode&PAUSE_FLAG  ) {
		intr_disable();
	}
	else if(step_mode==FAST_FORWARD) {
		next_step_time = last_tick_sync+1;
		idle_time = 0;
		set_frame_time( 1000 / env_t::ff_fps );
		time_multiplier = 16;
		intr_enable();
	}
	else if(step_mode==FIX_RATIO) {
		last_frame_idx = 0;
		fix_ratio_frame_time = 1000 / clamp(settings.get_frames_per_second(), env_t::min_fps, env_t::max_fps);
		next_step_time = last_tick_sync + fix_ratio_frame_time;
		set_frame_time( fix_ratio_frame_time );
		intr_disable();
		// other stuff needed to synchronize
		tile_counter = 0;
		pending_season_change = 1;
		pending_snowline_change = 1;
	}
	else {
		// make timer loop invalid
		for( int i=0;  i<32;  i++ ) {
			last_frame_ms[i] = 0x7FFFFFFFu;
			last_step_nr[i] = 0xFFFFFFFFu;
		}
		last_frame_idx = 0;
		simloops = 60;

		set_frame_time( 1000/env_t::fps );
		next_step_time = last_tick_sync+(3200/get_time_multiplier() );
		intr_enable();
	}
	DBG_MESSAGE("karte_t::reset_timer()","called, mode=$%X", step_mode);
}


void karte_t::reset_interaction()
{
	last_interaction = dr_time();
}


void karte_t::set_map_counter(uint32 new_map_counter)
{
	map_counter = new_map_counter;
	if(  env_t::server  ) {
		nwc_ready_t::append_map_counter(map_counter);
	}
}


uint32 karte_t::generate_new_map_counter() const
{
	return (uint32)dr_time();
}


// jump one year ahead
// (not updating history!)
void karte_t::step_year()
{
	DBG_MESSAGE("karte_t::step_year()","called");
//	ticks += 12*karte_t::ticks_per_world_month;
//	next_month_ticks += 12*karte_t::ticks_per_world_month;
	current_month += 12;
	last_year ++;
	reset_timer();
	recalc_average_speed(false);
}


// jump one or more months ahead
// (updating history!)
void karte_t::step_month( sint16 months )
{
	while(  months-->0  ) {
		new_month();
	}
	reset_timer();
}


sint32 karte_t::get_time_multiplier() const
{
	return step_mode==FAST_FORWARD ? env_t::max_acceleration : time_multiplier;
}



void karte_t::change_time_multiplier(sint32 delta)
{
	if(  step_mode == FAST_FORWARD  ) {
		if(  env_t::max_acceleration+delta > 2  ) {
			env_t::max_acceleration += delta;
		}
	}
	else {
		time_multiplier += delta;
		if(time_multiplier<=0) {
			time_multiplier = 1;
		}
		if(step_mode!=NORMAL) {
			step_mode = NORMAL;
			reset_timer();
		}
	}
}


void karte_t::set_pause(bool p)
{
	if (p)
	{
		private_car_route_check_complete = false;
	}
	bool pause = step_mode&PAUSE_FLAG;
	if(p!=pause) {
		step_mode ^= PAUSE_FLAG;
		if(p) {
			intr_disable();
		}
		else {
			reset_timer();
		}
	}
}


void karte_t::set_fast_forward(bool ff)
{
	if(  !env_t::networkmode  ) {
		if(  ff  ) {
			if(  step_mode==NORMAL  ) {
				step_mode = FAST_FORWARD;
				reset_timer();
			}
		}
		else {
			if(  step_mode==FAST_FORWARD  ) {
				step_mode = NORMAL;
				reset_timer();
			}
		}
	}
}


koord karte_t::get_closest_coordinate(koord outside_pos)
{
	outside_pos.clip_min(koord(0,0));
	outside_pos.clip_max(koord(get_size().x-1,get_size().y-1));

	return outside_pos;
}


/* creates a new player with this type */
const char *karte_t::init_new_player(uint8 new_player_in, uint8 type, bool new_world)
{
	if(  new_player_in>=PLAYER_UNOWNED  ||  get_player(new_player_in)!=NULL  ) {
		return "Id invalid/already in use!";
	}
	cbuffer_t buf;
	switch( type ) {
		case player_t::EMPTY: break;
		case player_t::HUMAN:
			players[new_player_in] = new player_t(new_player_in);
			if (!new_world) {
				buf.printf(translator::translate("Now %s was founded."), players[new_player_in]->get_name());
				msg->add_message(buf, koord::invalid, message_t::ai, PLAYER_FLAG | new_player_in, IMG_EMPTY);
			}
			break;
		case player_t::AI_GOODS:
			players[new_player_in] = new ai_goods_t(new_player_in);
			if (!new_world) {
				buf.printf(translator::translate("Now %s was founded. (Operating by Goods-AI)"), players[new_player_in]->get_name());
				msg->add_message(buf, koord::invalid, message_t::ai, PLAYER_FLAG | new_player_in, IMG_EMPTY);
			}
			break;
		case player_t::AI_PASSENGER:
			players[new_player_in] = new ai_passenger_t(new_player_in);
			if (!new_world) {
				buf.printf(translator::translate("Now %s was founded. (Operating by Passenger-AI)"), players[new_player_in]->get_name());
				msg->add_message(buf, koord::invalid, message_t::ai, PLAYER_FLAG | new_player_in, IMG_EMPTY);
			}
			break;
		default: return "Unknown AI type!";
	}
	settings.set_player_type(new_player_in, type);
	return NULL;
}


void karte_t::remove_player(uint8 player_nr)
{
	if ( player_nr!=PUBLIC_PLAYER_NR    &&  player_nr<PLAYER_UNOWNED  &&  players[player_nr]!=NULL) {
		players[player_nr]->complete_liquidation();
		delete players[player_nr];
		players[player_nr] = NULL;

		nwc_chg_player_t::company_removed(player_nr);

		// if default human, create new instace of it (to avoid crashes)
		if(  player_nr == HUMAN_PLAYER_NR   ) {
			players[0] = new player_t(HUMAN_PLAYER_NR);
		}

		// Reset all access rights
		for(sint32 i = 0; i < MAX_PLAYER_COUNT; i++)
		{
			if(players[i] != NULL && i != player_nr)
			{
				players[i]->set_allow_access_to(player_nr, i == 1); // Public player (no. 1) allows access by default, others do not allow by default.
			}
		}

		// if currently still active => reset to default human
		if(  player_nr == active_player_nr  ) {
			active_player_nr = HUMAN_PLAYER_NR;
			active_player = players[HUMAN_PLAYER_NR];
			if(  !env_t::server  ) {
				const scr_coord pos{ display_get_width()/2-128, 40 };
				create_win( pos, new news_img("Bankrott:\n\nDu bist bankrott.\n"), w_info, magic_none);
			}
		}
	}
}


/* goes to next active player */
void karte_t::switch_active_player(uint8 new_player, bool silent)
{
	for(  uint8 i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		if(  players[(i+new_player)%MAX_PLAYER_COUNT] != NULL  ) {
			new_player = (i+new_player)%MAX_PLAYER_COUNT;
			break;
		}
	}

	// nothing to do when the requested player is already active
	if(  new_player == active_player_nr  ) {
		return;
	}

	// Disable the signalbox overlay on the ground
	signalbox_t* old_selected = active_player->get_selected_signalbox();
	gebaeude_t* gb_old = (gebaeude_t*)old_selected;
	if (gb_old)
	{
		gb_old->display_coverage_radius(false);
	}

	koord3d old_zeiger_pos = zeiger->get_pos();

	// no cheating allowed?
	if (!settings.get_allow_player_change() && get_public_player()->is_locked()) {
		active_player_nr = HUMAN_PLAYER_NR;
		active_player = players[HUMAN_PLAYER_NR];
		if(new_player!=HUMAN_PLAYER_NR) {
			create_win( new news_img("On this map, you are not\nallowed to change player!\n"), w_time_delete, magic_none);
		}
	}
	else {
		zeiger->change_pos( koord3d::invalid ); // unmark area
		// exit active tool to remove pointers (for two_click_tool_t's, stop mover, factory linker)
		if(selected_tool[active_player_nr]) {
			selected_tool[active_player_nr]->exit(active_player);
		}
		active_player_nr = new_player;
		active_player = players[new_player];
		if(  !silent  ) {
			// tell the player
			cbuffer_t buf;
			buf.printf( translator::translate("Now active as %s.\n"), get_active_player()->get_name() );
			msg->add_message(buf, koord::invalid, message_t::ai | message_t::do_not_rdwr_flag, PLAYER_FLAG|get_active_player()->get_player_nr(), IMG_EMPTY);
		}

		// update menu entries
		tool_t::update_toolbars();
		set_dirty();
	}

	// init tool again
	selected_tool[active_player_nr]->flags = 0;
	selected_tool[active_player_nr]->init(active_player);
	// update pointer image / area
	selected_tool[active_player_nr]->init_cursor(zeiger);
	// set position / mark area
	zeiger->change_pos( old_zeiger_pos );
}


void karte_t::stop(bool exit_game)
{
	finish_loop = true;
	if (exit_game) {
		env_t::quit_simutrans = true;

		DBG_DEBUG("ev=SYSTEM_QUIT", "env_t::reload_and_save_on_quit=%d", env_t::reload_and_save_on_quit);

		// we may be requested to save the game before exit
		if(  env_t::server  &&  env_t::server_save_game_on_quit  ) {

			// to ensure only one attempt is made
			env_t::server_save_game_on_quit = false;

			// following code quite similar to nwc_sync_t::do_coomand
			dr_chdir( env_t::user_dir );

			// first save password hashes
			char fn[256];
			sprintf( fn, "server%d-pwdhash.sve", env_t::server );
			loadsave_t file;
			if(file.wr_open(fn, loadsave_t::zipped, 1, "hashes", SAVEGAME_VER_NR, EXTENDED_VER_NR, EXTENDED_REVISION_NR) == loadsave_t::FILE_STATUS_OK) {
				world->rdwr_player_password_hashes( &file );
				file.close();
			}

			// remove passwords before transfer on the server and set default client mask
			// they will be restored in karte_t::load
			uint16 unlocked_players = 0;
			for(  int i=0;  i<PLAYER_UNOWNED; i++  ) {
				player_t *player = world->get_player(i);
				if(  player==NULL  ||  player->access_password_hash().empty()  ) {
					unlocked_players |= (1<<i);
				}
				else {
					player->access_password_hash().clear();
				}
			}

			// save game
			sprintf( fn, "server%d-restore.sve", env_t::server );
			bool old_restore_UI = env_t::restore_UI;
			env_t::restore_UI = true;
			world->save( fn, false, SERVER_SAVEGAME_VER_NR, EXTENDED_VER_NR, EXTENDED_REVISION_NR, false);
			env_t::restore_UI = old_restore_UI;
		}
		else if(  env_t::reload_and_save_on_quit  &&  !env_t::networkmode  ) {
			// save current game, if not online
			bool old_restore_UI = env_t::restore_UI;
			env_t::restore_UI = true;

			// construct from pak name an autosave if requested
			std::string pak_name( "autosave-" );
			pak_name.append( env_t::objfilename );
			pak_name.erase( pak_name.length()-1 );
			pak_name.append( ".sve" );

			world->save( pak_name.c_str(), true, SAVEGAME_VER_NR, EXTENDED_VER_NR, EXTENDED_REVISION_NR, false);
			env_t::restore_UI = old_restore_UI;
		}
		destroy_all_win(true);
	}
}


void karte_t::network_game_set_pause(bool pause_, uint32 syncsteps_)
{
	if (env_t::networkmode) {
		time_multiplier = 16;// reset to normal speed
		sync_steps = syncsteps_;
		sync_steps_barrier = sync_steps;
		steps = sync_steps / settings.get_frames_per_step();
		network_frame_count = sync_steps % settings.get_frames_per_step();
		dbg->warning("karte_t::network_game_set_pause", "steps=%d sync_steps=%d pause=%d", steps, sync_steps, pause_);

		if (pause_) {
			if (!env_t::server) {
				reset_timer();
				step_mode = PAUSE_FLAG|FIX_RATIO;
			}
			else {
				// TODO
			}
		}
		else {
			step_mode = FIX_RATIO;
			reset_timer();
			if(  !env_t::server  ) {
				// allow server to run ahead the specified number of frames, plus an extra 50%. Better to catch up than be ahead.
				next_step_time = dr_time() + (settings.get_server_frames_ahead() + (uint32)env_t::additional_client_frames_behind) * fix_ratio_frame_time * 3 / 2;
			}
		}
	}
	else {
		set_pause(pause_);
	}
}

const char* karte_t::call_work(tool_t *tool, player_t *player, koord3d pos, bool &suspended)
{
	const char *err = NULL;
	bool network_safe_tool = tool->is_work_keeps_game_state() || tool->is_work_here_keeps_game_state(player, pos);
	if(  !env_t::networkmode  ||  network_safe_tool  ) {
		// do the work
		tool->flags |= tool_t::WFL_LOCAL;
		// check allowance by scenario
		if ((tool->flags & tool_t::WFL_NO_CHK) == 0 && get_scenario()->is_scripted()) {
			if (!get_scenario()->is_tool_allowed(player, tool->get_id(), tool->get_waytype())) {
				err = "";
			}
			else {
				err = get_scenario()->is_work_allowed_here(player, tool->get_id(), tool->get_waytype(), pos);
			}
		}
		if (err == NULL) {
			if (network_safe_tool) {
				err = tool->work(player, pos);
				suspended = false;
			}
			else {
				// queue tool for execution (will be only done when NOT in networkmode!)
				nwc_tool_t* nwc = new nwc_tool_t(player, tool, pos, get_steps(), get_map_counter(), false);
				command_queue_append(nwc);
				// reset tool
				tool->init(player);
				suspended = true;
			}
		}
		else {
			suspended = false;
		}
	}
	else {
		// queue tool for network
		nwc_tool_t *nwc = new nwc_tool_t(player, tool, pos, get_steps(), get_map_counter(), false);
		network_send_server(nwc);
		suspended = true;
		// reset tool
		tool->init(player);
	}
	return err;
}


const char* karte_t::call_work_api(tool_t *tool, player_t *player, koord3d pos, bool &suspended, bool called_from_api )
{
	suspended = false;
	const char *err = NULL;
	bool network_safe_tool = tool->is_work_keeps_game_state() || tool->is_work_here_keeps_game_state(player, pos);
	if(  !env_t::networkmode  ||  network_safe_tool  ) {
		// do the work
		tool->flags |= tool_t::WFL_LOCAL;
		// check allowance by scenario
		if ( (tool->flags & tool_t::WFL_NO_CHK) == 0  &&  get_scenario()->is_scripted()) {
			if (!get_scenario()->is_tool_allowed(player, tool->get_id(), tool->get_waytype()) ) {
				err = "";
			}
			else {
				err = get_scenario()->is_work_allowed_here(player, tool->get_id(), tool->get_waytype(), pos);
			}
		}
		if (err == NULL) {
			if (called_from_api  ||  network_safe_tool) {
				err = tool->work(player, pos);
				suspended = false;
			}
			else {
				// queue tool for execution (will be only done when NOT in networkmode!)
				nwc_tool_t* nwc = new nwc_tool_t(player, tool, pos, get_steps(), get_map_counter(), false);
				command_queue_append(nwc);
				// reset tool
				tool->init(player);
				suspended = true;
			}
		}
	}
	else {
		// queue tool for network
		nwc_tool_t *nwc = new nwc_tool_t(player, tool, pos, get_steps(), get_map_counter(), false);
		network_send_server(nwc);
		suspended = true;
		// reset tool
		tool->init(player);
	}
	return err;
}


static slist_tpl<network_world_command_t*> command_queue;

void karte_t::command_queue_append(network_world_command_t* nwc) const
{
	slist_tpl<network_world_command_t*>::iterator i = command_queue.begin();
	slist_tpl<network_world_command_t*>::iterator end = command_queue.end();
	while(i != end  &&  network_world_command_t::cmp(*i, nwc)) {
		++i;
	}
	command_queue.insert(i, nwc);
}


void karte_t::clear_command_queue() const
{
	while (!command_queue.empty()) {
		delete command_queue.remove_first();
	}
}


static void encode_URI(cbuffer_t& buf, char const* const text)
{
	for (char const* i = text; *i != '\0'; ++i) {
		char const c = *i;
		if (('A' <= c && c <= 'Z') ||
				('a' <= c && c <= 'z') ||
				('0' <= c && c <= '9') ||
				c == '-' || c == '.' || c == '_' || c == '~') {
			char const two[] = { c, '\0' };
			buf.append(two);
		} else {
			buf.printf("%%%02X", (unsigned char)c);
		}
	}
}


void karte_t::process_network_commands(sint32 *ms_difference)
{
	// did we receive a new command?
	uint32 ms = dr_time();
	sint32 time_to_next_step = (sint32)next_step_time - (sint32)ms;
	network_command_t *nwc = network_check_activity(time_to_next_step > 0 ? min( time_to_next_step, 5) : 0 );
	if(  nwc==NULL  &&  !network_check_server_connection()  ) {
		dbg->warning("karte_t::process_network_commands", "lost connection to server");
		network_disconnect();
		return;
	}

	// Knightly : send changed limits to server where necessary
	if (path_explorer_t::are_local_limits_changed()) {
		path_explorer_t::limit_set_t local_limits = path_explorer_t::get_local_limits();
		network_send_server(new nwc_routesearch_t(sync_steps, map_counter, local_limits, false));
		path_explorer_t::reset_local_limits_state();
		dbg->warning("karte_t::interactive", "nwc_routesearch_t object created and sent to server: sync_step=%u map_counter=%u limits=(%u, %u, %u, %llu, %u)",
			sync_steps, map_counter, local_limits.rebuild_connexions, local_limits.filter_eligible, local_limits.fill_matrix, local_limits.explore_paths, local_limits.reroute_goods);
	}

	// process the received command
	while(  nwc  ) {
		// check timing
		uint16 const nwcid = nwc->get_id();
		if(  nwcid == NWC_CHECK  ||  nwcid == NWC_STEP  ) {
			// pull out server sync step
			const uint32 server_sync_step = nwcid == NWC_CHECK ? dynamic_cast<nwc_check_t *>(nwc)->server_sync_step : dynamic_cast<nwc_step_t *>(nwc)->get_sync_step();

			// are we on time?
			*ms_difference = 0;
			const uint32 timems = dr_time();
			const sint32 time_to_next = (sint32)next_step_time - (sint32)timems; // +'ve - still waiting for next,  -'ve - lagging
			const sint64 frame_timediff = ((sint64)server_sync_step - sync_steps - settings.get_server_frames_ahead() - env_t::additional_client_frames_behind) * fix_ratio_frame_time; // +'ve - server is ahead,  -'ve - client is ahead
			const sint64 timediff = time_to_next + frame_timediff;

			if(frame_timediff <= -1000 || frame_timediff >= 1000) {
				dbg->warning("NWC_CHECK", "time difference to server %lli", frame_timediff );
			} else {
				dbg->message("NWC_CHECK", "time difference to server %lli", frame_timediff );
			}

			if(  frame_timediff < (0 - (sint64)settings.get_server_frames_ahead() - (sint64)env_t::additional_client_frames_behind) * (sint64)fix_ratio_frame_time / 2  ) {
				// running way ahead - more than half margin, simply set next_step_time ahead to where it should be
				next_step_time = (sint64)timems - frame_timediff;
			}
			else if(  frame_timediff < 0  ) {
				// running ahead
				if(  time_to_next > -frame_timediff  ) {
					// already waiting longer than how far we're ahead, so set wait time shorter to the time ahead.
					next_step_time = (sint64)timems - frame_timediff;
			}
			else if(  nwcid == NWC_CHECK  ) {
					// gentle slowing down
					*ms_difference = timediff;
				}
			}
			else if(  frame_timediff > 0  ) {
				// running behind
				if(  time_to_next > (sint32)fix_ratio_frame_time / 4  ) {
					// behind but we're still waiting for the next step time - get going.
					next_step_time = timems;
					*ms_difference = frame_timediff;
				}
				else if(  nwcid == NWC_CHECK  ) {
					// gentle catching up
					*ms_difference = timediff;
				}
			}

			if(  sync_steps_barrier < server_sync_step  ) {
				sync_steps_barrier = server_sync_step;
			}
		}

		// check random number generator states
		if(  env_t::server  &&  nwcid  ==  NWC_TOOL  ) {
			nwc_tool_t *nwt = dynamic_cast<nwc_tool_t *>(nwc);
			if(  nwt->is_from_initiator()  ) {
				if(  nwt->last_sync_step>sync_steps  ) {
					dbg->warning("karte_t::process_network_commands", "client was too fast (skipping command)" );
					delete nwc;
					nwc = NULL;
				}
				// out of sync => drop client (but we can only compare if nwt->last_sync_step is not too old)
				else if(  is_checklist_available(nwt->last_sync_step)  &&  LCHKLST(nwt->last_sync_step)!=nwt->last_checklist  ) {
					// lost synchronisation -> server kicks client out actively
					cbuffer_t buf;
					LCHKLST(nwt->last_sync_step).print(buf, "server");
					buf.append(" ");
					nwt->last_checklist.print(buf, "initiator");
					dbg->warning("karte_t::process_network_commands", "kicking client due to checklist mismatch : sync_step=%u %s", nwt->last_sync_step, buf.get_str());
					socket_list_t::remove_client( nwc->get_sender() );
					delete nwc;
					nwc = NULL;
				}
			}
		}

		// execute command, append to command queue if necessary
		if(nwc  &&  nwc->execute(this)) {
			// network_world_command_t's will be appended to command queue in execute
			// all others have to be deleted here
			delete nwc;

		}
		// fetch the next command
		nwc = network_get_received_command();
	}
	uint32 next_command_step = get_next_command_step();

	// Knightly : check if changed limits, if any, have to be transmitted to all clients
	if (env_t::server)
	{
		nwc_routesearch_t::check_for_transmission(this);
	}

	// send data
	ms = dr_time();
	network_process_send_queues( next_step_time>ms ? min( next_step_time-ms, 5) : 0 );

	// process enqueued network world commands
	while(  !command_queue.empty()  &&  (next_command_step<=sync_steps/*  ||  step_mode&PAUSE_FLAG*/)  ) {
		network_world_command_t *nwc = command_queue.remove_first();
		if (nwc) {
			do_network_world_command(nwc);
			delete nwc;
		}
		next_command_step = get_next_command_step();
	}
}

void karte_t::do_network_world_command(network_world_command_t *nwc)
{
	// want to execute something in the past?
	if (nwc->get_sync_step() != 0 && nwc->get_sync_step() < sync_steps) {
		if (!nwc->ignore_old_events()) {
			dbg->warning("karte_t:::do_network_world_command", "wanted to do_command(%s) in the past", nwc->get_name());
			network_disconnect();
		}
	}
	// check map counter
	else if (nwc->get_map_counter() != map_counter) {
		dbg->warning("karte_t:::do_network_world_command", "wanted to do_command(%s) from another world", nwc->get_name());
	}
	// check random counter?
	else if(  nwc->get_id()==NWC_CHECK  ) {
		nwc_check_t* nwcheck = (nwc_check_t*)nwc;
 		const uint32 server_sync_step = nwcheck->server_sync_step;

		// this was the random number at the previous sync step on the server
		const checklist_t &server_checklist = nwcheck->server_checklist;
		const checklist_t client_checklist = LCHKLST(server_sync_step);

		cbuffer_t buf;
		server_checklist.print(buf, "server");
		buf.append(" ");
		client_checklist.print(buf, "client");

		dbg->warning("karte_t:::do_network_world_command", "sync_step=%u  %s", server_sync_step, buf.get_str());

		if(client_checklist != server_checklist)
		{
			network_disconnect();
			// output warning / throw fatal error depending on heavy mode setting
			void (log_t::*outfn)(const char*, const char*, ...) = (env_t::network_heavy_mode == 2 ? &log_t::fatal : &log_t::warning);
			(dbg->*outfn)("karte_t:::do_network_world_command", "Disconnected due to checklist mismatch" );
		}
	}
	else {
		if(  nwc->get_id()==NWC_TOOL  ) {
			nwc_tool_t *nwt = dynamic_cast<nwc_tool_t *>(nwc);
			if(  is_checklist_available(nwt->last_sync_step)  &&  LCHKLST(nwt->last_sync_step)!=nwt->last_checklist  ) {
				// lost synchronisation ...
				cbuffer_t buf;
				nwt->last_checklist.print(buf, "server");
				buf.append(" ");
				LCHKLST(nwt->last_sync_step).print(buf, "executor");

				dbg->warning("karte_t:::do_network_world_command", "skipping command due to checklist mismatch : sync_step=%u %s", nwt->last_sync_step, buf.get_str());
				if(  !env_t::server  ) {
					network_disconnect();
				}
			}
		}
		nwc->do_command(this);
	}
}

uint32 karte_t::get_next_command_step()
{
	// when execute next command?
	if(  !command_queue.empty()  ) {
		return command_queue.front()->get_sync_step();
	}
	else {
		return 0xFFFFFFFFu;
	}
}

sint16 karte_t::get_sound_id(grund_t *gr)
{
	if(  gr->ist_natur()  ||  gr->is_water()  ) {
		sint16 id = NO_SOUND;
		if(  gr->get_pos().z >= get_snowline()  ) {
			id = sound_desc_t::climate_sounds[ arctic_climate ];
		}
		else {
			id = sound_desc_t::climate_sounds[get_climate( zeiger->get_pos().get_2d() )];
		}
		if (id != NO_SOUND) {
			return id;
		}
		// try, if there is another sound ready
		if(  zeiger->get_pos().z==groundwater  &&  !gr->is_water()  ) {
			return sound_desc_t::beach_sound;
		}
		else if(  gr->get_top()>0  &&  gr->obj_bei(0)->get_typ()==obj_t::baum  ) {
			return sound_desc_t::forest_sound;
		}
	}
	return NO_SOUND;
}


static void heavy_rotate_saves(const char *prefix, uint32 sync_steps, uint32 num_to_keep)
{
	dr_mkdir( SAVE_PATH_X "heavy");

	cbuffer_t name;
	name.printf(SAVE_PATH_X "heavy/heavy-%s-%04d.sve", prefix, sync_steps);
	world()->save(name, false, SERVER_SAVEGAME_VER_NR, EXTENDED_VER_NR, EXTENDED_REVISION_NR, true);

	if (sync_steps >= num_to_keep) {
		cbuffer_t old_name;
		old_name.printf(SAVE_PATH_X "heavy/heavy-%s-%04d.sve", prefix, sync_steps - num_to_keep);
		dr_remove(old_name);
	}
}


bool karte_t::interactive(uint32 quit_month)
{
	finish_loop = false;
	sync_steps = 0;
	sync_steps_barrier = sync_steps;

	network_frame_count = 0;
	vector_tpl<uint16>hashes_ok;	// bit set: this client can do something with this player

	if(  !scenario->rdwr_ok()  ) {
		// error during loading of savegame of scenario
		create_win( new news_img( scenario->get_error_text() ), w_info, magic_none);
		scenario->stop();
	}
	// only needed for network
	if(  env_t::networkmode  ) {
		clear_checklist_history();
	}
	sint32 ms_difference = 0;
	reset_timer();
	DBG_DEBUG4("karte_t::interactive", "welcome in this routine");

	if(  env_t::server  ) {
		step_mode |= FIX_RATIO;

		if (env_t::pause_server_no_clients) {
			set_pause(true);
		}
		else {
			reset_timer();
		}

		// Announce server startup to the listing server
		if(  env_t::server_announce  ) {
			announce_server( karte_t::SERVER_ANNOUNCE_HELLO );
		}
	}

	DBG_DEBUG4("karte_t::interactive", "start the loop");
	do {
		// check for too much time eaten by frame updates ...
		if(  step_mode==NORMAL  ) {
			DBG_DEBUG4("karte_t::interactive", "decide to play a sound");
			last_interaction = dr_time();
			if(  mouse_rest_time+sound_wait_time < last_interaction  ) {
				// we play an ambient sound, if enabled
				grund_t *gr = lookup(zeiger->get_pos());
				if(  gr  ) {
					sint16 id = get_sound_id(gr);
					if(  id!=NO_SOUND  ) {
						sound_play(id,255,AMBIENT_SOUND);
					}
				}
				sound_wait_time *= 2;
			}
			DBG_DEBUG4("karte_t::interactive", "end of sound");
		}

		// events are now checked during each screen update for quicker feedback on scrolling etc.
		if (env_t::quit_simutrans){
			break;
		}

		if(  env_t::networkmode  ) {
			process_network_commands(&ms_difference);

		}
		else {
			// we wait here for maximum 9ms
			// average is 5 ms, so we usually
			// are quite responsive
			DBG_DEBUG4("karte_t::interactive", "can I get some sleep?");
			INT_CHECK( "karte_t::interactive()" );
			const sint32 wait_time = (sint32)(next_step_time-dr_time());
			if(wait_time>2) {
				dr_sleep(2);
				INT_CHECK("karte_t::interactive()");
			}
			DBG_DEBUG4("karte_t::interactive", "end of sleep");

			// process enqueued network world commands
			while (!command_queue.empty()) {
				network_world_command_t* nwc = command_queue.remove_first();
				if (nwc) {
					nwc->do_command(this);
					delete nwc;
				}
			}
			INT_CHECK("karte_t::interactive()");
		}

		// time for the next step?
		uint32 time = dr_time(); // - (env_t::server ? 0 : 5000);
		if(  (sint32)next_step_time - (sint32)time <= 0  ) {
			if(  step_mode&PAUSE_FLAG  ) {
				// only update display
				sync_step(0, false, true);
				if (env_t::server && env_t::server_runs_background_tasks_when_paused && socket_list_t::get_playing_clients() == 0)
				{
					pause_step();
				}
				else
				{
					idle_time = 100;
					eventmanager->check_events();
				}
			}
			else if (env_t::networkmode && !env_t::server && sync_steps >= sync_steps_barrier) {
				sync_step(0, false, true);
				next_step_time = time + fix_ratio_frame_time;
			}
			else {
				if(  step_mode==FAST_FORWARD  ) {
					sync_step( 100, true, false );
					set_random_mode( STEP_RANDOM );
					step();
					clear_random_mode( STEP_RANDOM );
				}
				else if(  step_mode==FIX_RATIO  ) {
					if(  env_t::server  ) {
						next_step_time += fix_ratio_frame_time;
					}
					else {
						const sint32 lag_time = (sint32)time - (sint32)next_step_time;
						if(  lag_time > 0  ) {
							ms_difference += lag_time;
							next_step_time = time;
						}

						const sint32 nst_diff = clamp( ms_difference, -fix_ratio_frame_time * 2, fix_ratio_frame_time * 8 ) / 10; // allows timerate between 83% and 500% of normal
						next_step_time += fix_ratio_frame_time - nst_diff;
						ms_difference -= nst_diff;
					}
					sync_step( (fix_ratio_frame_time*time_multiplier)/16, true, true );
					if (++network_frame_count == settings.get_frames_per_step()) {
						// ever Nth frame (default: every 4th - can be set in simuconf.tab)
						set_random_mode( STEP_RANDOM );
						step();
						clear_random_mode( STEP_RANDOM );
						network_frame_count = 0;
					}
					sync_steps = steps * settings.get_frames_per_step() + network_frame_count;

					switch(env_t::network_heavy_mode) {
						case 0:
						default:
							LCHKLST(sync_steps) = checklist_t(sync_steps, (uint32)steps, network_frame_count, get_random_seed(), halthandle_t::get_next_check(), linehandle_t::get_next_check(), convoihandle_t::get_next_check(),
								rands, debug_sums
							);
							break;
						case 2:
							heavy_rotate_saves(env_t::server ? "server" : "client", sync_steps, 10);
							// fall-through
						case 1:
							LCHKLST(sync_steps) = checklist_t(get_gamestate_hash());
					}

					// some server side tasks
					if(  env_t::networkmode  &&  env_t::server  ) {
						// broadcast sync info regularly and when lagged
						const sint64 timelag = (sint32)dr_time() - (sint32)next_step_time;
						if(  (network_frame_count == 0  &&  timelag > fix_ratio_frame_time * settings.get_server_frames_ahead() / 2)  ||  (sync_steps % env_t::server_sync_steps_between_checks) == 0  ) {
							if(  timelag > fix_ratio_frame_time * settings.get_frames_per_step()  ) {
								// log when server is lagged more than one step
								dbg->warning("karte_t::interactive", "server lagging by %lli", timelag );
							}

							nwc_check_t* nwc = new nwc_check_t(sync_steps + 1, map_counter, LCHKLST(sync_steps), sync_steps);
							network_send_all(nwc, true);
						}
						else {
							// broadcast sync_step
							nwc_step_t* nwcstep = new nwc_step_t(sync_steps, map_counter);
							network_send_all(nwcstep, true);
						}
					}

					// no clients -> pause game
					if (  env_t::networkmode  &&  env_t::pause_server_no_clients  &&  socket_list_t::get_playing_clients() == 0  &&  !nwc_join_t::is_pending()  ) {
						set_pause(true);
					}
				}
				else {
					// Normal step mode
					INT_CHECK( "karte_t::interactive()" );
					set_random_mode( STEP_RANDOM );
					step();
					clear_random_mode( STEP_RANDOM );
					uint32 cur_time = dr_time();
					if (next_step_time > cur_time) {
						// slowly change idel time
						idle_time = ( (idle_time * 7) + (next_step_time - cur_time) ) / 8;
					}
					else {
						// but half if we are really far behind
						idle_time >>= 1;
					}
					INT_CHECK( "karte_t::interactive()" );
				}
			}
		}

		// Interval-based server announcements
		if (  env_t::server  &&  env_t::server_announce  &&  env_t::server_announce_interval > 0  &&
			dr_time() >= server_last_announce_time + (uint32)env_t::server_announce_interval * 1000  ) {
			announce_server( karte_t::SERVER_ANNOUNCE_HEARTBEAT );
		}

		// Report the result of the previous announcement, if any. This is done here,
		// on the main thread, because the worker thread must not touch the GUI.
		poll_server_announce_result();

		DBG_DEBUG4("karte_t::interactive", "point of loop return");
	} while(!finish_loop  &&  get_current_month()<quit_month);

	if(  get_current_month() >= quit_month  ) {
		env_t::quit_simutrans = true;
	}

	// On quit announce server as being offline
	if(  env_t::server  &&  env_t::server_announce  ) {
		announce_server( karte_t::SERVER_ANNOUNCE_GOODBYE );
		// Give the worker a bounded chance to deliver the GOODBYE before the network core
		// is shut down.
		server_announce_wait_idle( 5000 );
	}

	intr_enable();
	display_show_pointer(true);
	return finish_loop;
#undef LRAND
}


// Announce server to central listing server
// Status is one of:
// 0 - startup
// 1 - interval
// 2 - shutdown
void karte_t::announce_server(server_announce_type_t status)
{
	DBG_DEBUG( "announce_server()", "status: %i",  status );

	// Announce game info to server, format is:
	// st=on&dns=server.com&port=13353&rev=1234&pak=pak128&name=some+name&time=3,1923&size=256,256&active=[0-16]&locked=[0-16]&clients=[0-16]&towns=15&citizens=3245&factories=33&convoys=56&stops=17
	// (This is the data part of an HTTP POST)
	if(  env_t::server  &&  env_t::server_announce  ) {
		// in easy_server mode, we assume the IP may change frequently and thus query it before each announce
		cbuffer_t buf, altbuf;

		if(  env_t::easy_server  &&  status<2  &&  get_external_IP(buf,altbuf)  ) {
			// ipdate IP just in case
			if(  status == SERVER_ANNOUNCE_HEARTBEAT    &&  (env_t::server_dns.compare( buf )  ||  env_t::server_alt_dns.compare( altbuf ))  ) {
				announce_server( karte_t::SERVER_ANNOUNCE_GOODBYE );

				status = SERVER_ANNOUNCE_HELLO; // since starting with new IP

				// if we had uPnP, we may need to drill another hole in the firewall again; the delay is no problem, since all clients will be lost anyway
				char IP[256], altIP[256];
				prepare_for_server( IP, altIP, env_t::server_port );
			}

			// now update DNS info
			env_t::server_dns = (const char *)buf;
			env_t::server_alt_dns = (const char *)altbuf;
		}
		// Always send dns and port as these are used as the unique identifier for the server
		buf.clear();
		buf.append( "&dns=" );
		encode_URI( buf, env_t::server_dns.c_str() );
		buf.append( "&alt_dns=" );
		encode_URI( buf, env_t::server_alt_dns.c_str() );
		buf.printf( "&port=%u", env_t::server );
		// Always send announce interval to allow listing server to predict next announce
		buf.printf( "&aiv=%u", env_t::server_announce_interval );

		// Always send status, either online or offline
		if (  status == 0  ||  status == 1  ) {
			buf.append( "&st=1" );
		}
		else {
			buf.append( "&st=0" );
		}

#ifndef REVISION
#	define REVISION 0
#endif
		// Simple revision used for matching (integer)
		//buf.printf( "&rev=%d", (int)atol( QUOTEME(REVISION) ));
		buf.printf("&rev=%d", strtol(QUOTEME(REVISION), NULL, 16));
		// Complex version string used for display
		//buf.printf( "&ver=Simutrans %s (#%s) built %s", QUOTEME(VERSION_NUMBER), QUOTEME(REVISION), QUOTEME(VERSION_DATE) );
		// For some reason not yet clear, the above does not work. Attempt a simpler version for now, with only the revision.
		buf.printf("&ver=%x", strtol(QUOTEME(REVISION), NULL, 16));
		// Pakset version
		buf.append( "&pak=" );

		// Announce pak set, ideally get this from the copyright field of ground.Outside.pak
		char const* const copyright = ground_desc_t::outside->get_copyright();
		if (copyright && STRICMP("none", copyright) != 0) {
			// construct from outside object copyright string
			encode_URI( buf, copyright );
		}
		else {
			// construct from pak name
			std::string pak_name = env_t::objfilename;
			pak_name.erase( pak_name.length() - 1 );
			encode_URI( buf, pak_name.c_str() );
		}

		// TODO - change this to be the start date of the current map
		buf.printf( "&start=%u,%u", settings.get_starting_month() + 1, settings.get_starting_year() );
		// Add server name for listing
		buf.append( "&name=" );
		encode_URI( buf, env_t::server_name.c_str() );
		// Add server comments for listing
		buf.append( "&comments=" );
		encode_URI( buf, env_t::server_comments.c_str() );
		// Add server maintainer email for listing
		buf.append( "&email=" );
		encode_URI( buf, env_t::server_email.c_str() );
		// Add server pakset URL for listing
		buf.append( "&pakurl=" );
		encode_URI( buf, env_t::server_pakurl.c_str() );
		// Add server info URL for listing
		buf.append( "&infurl=" );
		encode_URI( buf, env_t::server_infurl.c_str() );

		// Now add the game data part
		uint8 active = 0, locked = 0;
		for(  uint8 i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
			if(  players[i]  &&  players[i]->get_ai_id()!=player_t::EMPTY  ) {
				active ++;
				if(  players[i]->is_locked()  ) {
					locked ++;
				}
			}
		}

		buf.printf( "&time=%u,%u",   (get_current_month() % 12) + 1, get_current_month() / 12 );
		buf.printf( "&size=%u,%u",   get_size().x, get_size().y );
		buf.printf( "&active=%u",    active );
		buf.printf( "&locked=%u",    locked );
		buf.printf( "&clients=%u",   socket_list_t::get_playing_clients() );
		buf.printf( "&towns=%u",     cities.get_count() );
		buf.printf( "&citizens=%u",  cities.get_sum_weight() );
		buf.printf( "&factories=%u", fab_list.get_count() );
		buf.printf( "&convoys=%u",   convoys().get_count());
		buf.printf( "&stops=%u",     haltestelle_t::get_alle_haltestellen().get_count() );

		queue_server_announce( buf );

		// Record time of this announce
		server_last_announce_time = dr_time();
	}
}


void karte_t::network_disconnect()
{
	// force disconnect
	dbg->warning("karte_t::network_disconnect()", "Lost synchronisation with server. Random flags: %d", get_random_mode());
	network_core_shutdown();

	clear_random_mode( INTERACTIVE_RANDOM );
	step_mode = NORMAL;
	reset_timer();
	clear_command_queue();
	create_win({ display_get_width()/2-128, 40 }, new news_img("Lost synchronisation\nwith server."), w_info, magic_none);
	ticker::add_msg( translator::translate("Lost synchronisation\nwith server."), koord::invalid, SYSCOL_TEXT );
	last_active_player_nr = active_player_nr;

	set_pause(true);
}

void karte_t::set_citycar_speed_average()
{
	const uint8 class_count = min(MAX_PASSENGER_CLASSES, goods_manager_t::passengers->get_number_of_classes());

	// A distribution-weighted mean over the cars available in the current
	// timeline month, not over every car in the pakset.
	citycar_speed_average = private_car_t::get_average_speed();
	if (citycar_speed_average == 0)
	{
		// No city cars - use default speed.
		citycar_speed_average = 50;
	}

	for (uint8 g_class = 0; g_class < class_count; g_class++)
	{
		const sint32 class_average = private_car_t::get_average_speed(g_class);
		// A class with no car of its own has no private car journeys at all, so
		// this value is only a placeholder; the global average keeps the
		// arithmetic well defined.
		citycar_speed_average_by_class[g_class] = class_average > 0 ? class_average : citycar_speed_average;
	}
}

void karte_t::calc_generic_road_time_per_tile_intercity()
{
	// This method is used only when private car connexion
	// checking is turned off.

	// Adapted from the method used to build city roads in the first place, written by Hajo.
	const way_desc_t* desc = settings.get_intercity_road_type(get_timeline_year_month());
	if(desc == NULL)
	{
		// Hajo: try some default (might happen with timeline ... )
		desc = way_builder_t::weg_search(road_wt, get_timeline_year_month(), 5, get_timeline_year_month(),type_flat, 25000000);
	}
	const uint8 class_count = min(MAX_PASSENGER_CLASSES, goods_manager_t::passengers->get_number_of_classes());
	for (uint8 g_class = 0; g_class < class_count; g_class++)
	{
		generic_road_time_per_tile_intercity[g_class] = (uint16)calc_generic_road_time_per_tile(desc, g_class);
	}
}

void karte_t::calc_generic_road_time_per_tile_city()
{
	const uint8 class_count = min(MAX_PASSENGER_CLASSES, goods_manager_t::passengers->get_number_of_classes());
	for (uint8 g_class = 0; g_class < class_count; g_class++)
	{
		generic_road_time_per_tile_city[g_class] = calc_generic_road_time_per_tile(NULL, g_class);
	}
}

sint32 karte_t::calc_generic_road_time_per_tile(const way_desc_t* desc, uint8 g_class)
{
	sint32 speed_average = g_class < MAX_PASSENGER_CLASSES ? citycar_speed_average_by_class[g_class] : citycar_speed_average;
	if(desc)
	{
		const sint32 road_speed_limit = desc->get_topspeed();
		if (speed_average > road_speed_limit)
		{
			speed_average = road_speed_limit;
		}
	}
	else if(city_road)
	{
		sint32 road_speed_limit;
		if (get_settings().get_town_road_speed_limit())
		{
			road_speed_limit = min(get_settings().get_town_road_speed_limit(), city_road->get_topspeed());
		}
		else
		{
			road_speed_limit = city_road->get_topspeed();
		}

		if (speed_average > road_speed_limit)
		{
			speed_average = road_speed_limit;
		}
	}

	// Reduce by 1/3 to reflect the fact that vehicles will not always
	// be able to maintain maximum speed even in uncongested environs,
	// and the fact that we are converting route distances to straight
	// line distances.
	speed_average *= 2;
	speed_average /= 3;

	if(speed_average == 0)
	{
		speed_average = 1;
	}

	return ((600 / speed_average) * settings.get_meters_per_tile()) / 100;
}

void karte_t::calc_max_road_check_depth()
{
	sint32 max_road_speed = 0;
	stringhashtable_tpl <way_desc_t *, N_BAGS_LARGE> * ways = way_builder_t::get_all_ways();

	if(ways != NULL)
	{
		for(auto const& iter : *ways)
		{
			if(iter.value->get_wtyp() != road_wt || iter.value->get_intro_year_month() > current_month || iter.value->get_retire_year_month() > current_month)
			{
				continue;
			}
			if(iter.value->get_topspeed() > max_road_speed)
			{
				max_road_speed = iter.value->get_topspeed();
			}
		}
		if(max_road_speed == 0)
		{
			max_road_speed = citycar_speed_average;
		}
	}
	else
	{
		max_road_speed = citycar_speed_average;
	}

	// unit of max_road_check_depth: (min/10 * 100) / (m/tile * 6) * km/h  --> tile * 1000 / 36
	max_road_check_depth = ((uint32)settings.get_range_visiting_tolerance() * 100) / (settings.get_meters_per_tile() * 6) * min(citycar_speed_average, max_road_speed);
}

static bool sort_ware_by_name(const goods_desc_t* a, const goods_desc_t* b)
{
	int diff = strcmp(translator::translate(a->get_name()), translator::translate(b->get_name()));
	return diff < 0;
}


// Returns a list of goods produced by factories that exist in current game
const vector_tpl<const goods_desc_t*> &karte_t::get_goods_list()
{
	if (goods_in_game.empty()) {
		// Goods list needs to be rebuilt

		// Reset last vehicle filter, in case goods list has changed
		gui_convoy_assembler_t::selected_filter = VEHICLE_FILTER_RELEVANT;

		for(auto const factory : get_fab_list())
		{
			for(auto const good : *factory->get_produced_goods())
			{
				goods_in_game.insert_unique_ordered(good, sort_ware_by_name);
			}
		}

		goods_in_game.insert_at(0, goods_manager_t::passengers);
		goods_in_game.insert_at(1, goods_manager_t::mail);
	}

	return goods_in_game;
}


player_t *karte_t::get_public_player() const
{
	return get_player(PUBLIC_PLAYER_NR);
}


void karte_t::add_building_to_world_list(gebaeude_t *gb, bool ordered)
{
	assert(gb);
	gb->set_in_world_list(true);
	if(gb != gb->get_first_tile())
	{
		return;
	}
	const building_desc_t *building = gb->get_tile()->get_desc();

	if (building->get_mail_demand_and_production_capacity() == 0 && building->get_population_and_visitor_demand_capacity() == 0 && building->get_employment_capacity() == 0)
	{
		// This building is no longer capable of dealing with passengers/mail: do not add it.
		gb->set_adjusted_jobs(0);
		gb->set_adjusted_mail_demand(0);
		gb->set_adjusted_visitor_demand(0);
		return;
	}

	if(gb->get_adjusted_population() > 0)
	{
		if(ordered)
		{
			passenger_origins.insert_ordered(gb, gb->get_adjusted_population(), stadt_t::compare_gebaeude_pos);
		}
		else
		{
			passenger_origins.append(gb, gb->get_adjusted_population());
		}
		passenger_step_interval = calc_adjusted_step_interval(passenger_origins.get_sum_weight(), get_settings().get_passenger_trips_per_month_hundredths());
	}

	const uint8 number_of_classes = goods_manager_t::passengers->get_number_of_classes();

	if(ordered)
	{

		if (building->get_class_proportions_sum() > 0)
		{
			for (uint8 i = 0; i < number_of_classes; i++)
			{
				visitor_targets[i].insert_ordered(gb, gb->get_adjusted_visitor_demand() * building->get_class_proportion(i) / building->get_class_proportions_sum(), stadt_t::compare_gebaeude_pos);
			}
		}
		else
		{
			for (uint8 i = 0; i < number_of_classes; i++)
			{
				visitor_targets[i].insert_ordered(gb, gb->get_adjusted_visitor_demand() / number_of_classes, stadt_t::compare_gebaeude_pos);
			}
		}

		if (building->get_class_proportions_sum_jobs() > 0)
		{
			for (uint8 i = 0; i < number_of_classes; i++)
			{
				commuter_targets[i].insert_ordered(gb, gb->get_adjusted_jobs() * building->get_class_proportion_jobs(i) / building->get_class_proportions_sum_jobs(), stadt_t::compare_gebaeude_pos);
			}
		}
		else
		{
			for (uint8 i = 0; i < number_of_classes; i++)
			{
				commuter_targets[i].insert_ordered(gb, gb->get_adjusted_jobs() / number_of_classes, stadt_t::compare_gebaeude_pos);
			}
		}
	}
	else
	{
		if (building->get_class_proportions_sum() > 0)
		{
			for (uint8 i = 0; i < number_of_classes; i++)
			{
				visitor_targets[i].append(gb, gb->get_adjusted_visitor_demand() * building->get_class_proportion(i) / building->get_class_proportions_sum());
			}
		}
		else
		{
			for (uint8 i = 0; i < number_of_classes; i++)
			{
				visitor_targets[i].append(gb, gb->get_adjusted_visitor_demand() / number_of_classes);
			}
		}

		if (building->get_class_proportions_sum_jobs() > 0)
		{
			for (uint8 i = 0; i < number_of_classes; i++)
			{
				commuter_targets[i].append(gb, gb->get_adjusted_jobs() * building->get_class_proportion_jobs(i) / building->get_class_proportions_sum_jobs());
			}
		}
		else
		{
			for (uint8 i = 0; i < number_of_classes; i++)
			{
				commuter_targets[i].append(gb, gb->get_adjusted_jobs() / number_of_classes);
			}
		}
	}

	if(gb->get_adjusted_mail_demand() > 0)
	{
		if(ordered)
		{
			mail_origins_and_targets.insert_ordered(gb, gb->get_adjusted_mail_demand(), stadt_t::compare_gebaeude_pos);
		}
		else
		{
			mail_origins_and_targets.append(gb, gb->get_adjusted_mail_demand());
		}
		mail_step_interval = calc_adjusted_step_interval(mail_origins_and_targets.get_sum_weight(), get_settings().get_mail_packets_per_month_hundredths());
	}
}

void karte_t::remove_building_from_world_list(gebaeude_t *gb)
{
	if (!gb || !gb->get_is_in_world_list())
	{
		return;
	}

	// We do not need to specify the type here, as we can try removing from all lists.
	passenger_origins.remove_all(gb);
	for (uint8 i = 0; i < goods_manager_t::passengers->get_number_of_classes(); i++)
	{
		commuter_targets[i].remove_all(gb);
		visitor_targets[i].remove_all(gb);
	}
	mail_origins_and_targets.remove_all(gb);

	passenger_step_interval = calc_adjusted_step_interval(passenger_origins.get_sum_weight(), get_settings().get_passenger_trips_per_month_hundredths());
	mail_step_interval = calc_adjusted_step_interval(mail_origins_and_targets.get_sum_weight(), get_settings().get_mail_packets_per_month_hundredths());

	gb->set_in_world_list(false);
}

void karte_t::update_weight_of_building_in_world_list(gebaeude_t *gb)
{
	gb = gb->access_first_tile();
	if(!gb || (gb->get_is_factory() && gb->get_fabrik() == NULL))
	{
		// The tile will be set to "is_factory" but the factory pointer will be NULL when
		// this is called from a field of a factory that is closing down.
		return;
	}

	if(passenger_origins.update(gb, gb->get_adjusted_population())){
		passenger_step_interval = calc_adjusted_step_interval(passenger_origins.get_sum_weight(), get_settings().get_passenger_trips_per_month_hundredths());
	}

	for (uint8 i = 0; i < goods_manager_t::passengers->get_number_of_classes(); i++)
	{
		commuter_targets[i].update(gb, (gb->get_tile()->get_desc()->get_class_proportions_sum_jobs() > 0 ? (gb->get_adjusted_jobs() * gb->get_tile()->get_desc()->get_class_proportion_jobs(i)) / gb->get_tile()->get_desc()->get_class_proportions_sum_jobs() : gb->get_adjusted_jobs()));

		visitor_targets[i].update(gb, (gb->get_tile()->get_desc()->get_class_proportions_sum() > 0 ? (gb->get_adjusted_visitor_demand() * gb->get_tile()->get_desc()->get_class_proportion(i)) / gb->get_tile()->get_desc()->get_class_proportions_sum() : gb->get_adjusted_visitor_demand()));
	}

	if(mail_origins_and_targets.update(gb, gb->get_adjusted_mail_demand())){
		mail_step_interval = calc_adjusted_step_interval(mail_origins_and_targets.get_sum_weight(), get_settings().get_mail_packets_per_month_hundredths());
	}
}

void karte_t::remove_all_building_references_to_city(stadt_t* city)
{
	for(auto building : passenger_origins)
	{
		if(building->get_stadt() == city)
		{
			building->set_stadt(NULL);
		}
	}

	for(auto building : mail_origins_and_targets)
	{
		if(building->get_stadt() == city)
		{
			building->set_stadt(NULL);
		}
	}

	for (uint8 i = 0; i < goods_manager_t::passengers->get_number_of_classes(); i++)
	{
		for(auto building : commuter_targets[i])
		{
			if (building->get_stadt() == city)
			{
				building->set_stadt(NULL);
			}
		}

		for(auto building : visitor_targets[i])
		{
			if (building->get_stadt() == city)
			{
				building->set_stadt(NULL);
			}
		}
	}
}

typedef vector_tpl<staff_cost_record_t> staff_cost_map;
vector_tpl<car_ownership_record_t> *karte_t::car_ownership;
inthashtable_tpl<uint8, staff_cost_map, N_BAGS_MEDIUM> karte_t::salaries;
vector_tpl<fuel_cost_record_t> karte_t::fuel[vehicle_desc_t::MAX_TRACTION_TYPE];
vector_tpl<fuel_duty_series_t> karte_t::fuel_duty;
uint16 karte_t::fuel_density[vehicle_desc_t::MAX_TRACTION_TYPE] = {};
vector_tpl<price_record_t> karte_t::prices[MAX_PRICE_TYPE];

sint16 karte_t::get_private_car_ownership(sint32 monthyear, uint8 g_class) const
{
	const uint8 number_of_passenger_classes = goods_manager_t::passengers->get_number_of_classes();
	if(monthyear == 0 || !car_ownership)
	{
		if (number_of_passenger_classes > 1 && g_class == number_of_passenger_classes - 1)
		{
			// By default, the highest class of passenger always has access to a private car where there are multiple classes of passengers
			// defined.
			return 100;
		}
		else
		{
			return default_car_ownership_percent;
		}
	}

	// Check for data
	if(car_ownership[g_class].get_count())
	{
		uint i=0;
		while(i < car_ownership[g_class].get_count() && monthyear >= car_ownership[g_class][i].year)
		{
			i++;
		}
		if(i == car_ownership[g_class].get_count())
		{
			return car_ownership[g_class][i-1].ownership_percent;
		}
		else if(i == 0)
		{
			return car_ownership[g_class][0].ownership_percent;
		}
		else
		{
			// Interpolate linear
			const sint32 delta_ownership_percent = car_ownership[g_class][i].ownership_percent - car_ownership[g_class][i-1].ownership_percent;
			const sint64 delta_years = car_ownership[g_class][i].year - car_ownership[g_class][i-1].year;
			return ((delta_ownership_percent * (monthyear-car_ownership[g_class][i-1].year)) / delta_years ) + car_ownership[g_class][i-1].ownership_percent;
		}
	}
	else
	{
		if (number_of_passenger_classes > 1 && g_class == number_of_passenger_classes - 1)
		{
			// By default, the highest class of passenger always has access to a private car where there are multiple classes of passengers
			// defined.
			return 100;
		}
		else
		{
			return default_car_ownership_percent;
		}
	}
}

void karte_t::privatecar_init(const std::string &objfilename)
{
	tabfile_t ownership_file;
	// first take user data, then user global data
	if(!ownership_file.open((objfilename+"config/privatecar.tab").c_str()))
	{
		dbg->message("stadt_t::privatecar_init()", "Error opening config/privatecar.tab.\nWill use default values." );
		return;
	}

	const uint8 number_of_passenger_classes = goods_manager_t::passengers->get_number_of_classes();

	tabfileobj_t contents;
	ownership_file.read(contents);
	car_ownership = new vector_tpl<car_ownership_record_t>[number_of_passenger_classes];

	/* init the values from line with the form year, proportion, year, proportion
	 * must be increasing order!
	 */
	bool wrote_any_data = false;
	for (uint8 cl = 0; cl < number_of_passenger_classes; cl++)
	{
		char buf[40];
		sprintf(buf, "car_ownership[%i]", cl);
		int *tracks = contents.get_ints(buf);
		if ((tracks[0] & 1) == 1)
		{
			dbg->message("stadt_t::privatecar_init()", "Ill formed line in config/privatecar.tab.\nWill use default value. Format is year,ownership percentage[ year,ownership percentage]!");
			car_ownership[cl].clear();
			delete[] tracks;
			return;
		}
		car_ownership[cl].resize(tracks[0] / 2);
		for (int i = 1; i < tracks[0]; i += 2)
		{
			car_ownership_record_t c(tracks[i], tracks[i + 1]);
			car_ownership[cl].append(c);
			wrote_any_data = true;
		}
		delete[] tracks;
	}

	if (wrote_any_data)
	{
		return;
	}

	for (uint8 cl = 0; cl < number_of_passenger_classes; cl++)
	{
		if (number_of_passenger_classes == 1 || cl < number_of_passenger_classes - 1)
		{
			int *tracks = contents.get_ints("car_ownership");
			if ((tracks[0] & 1) == 1)
			{
				dbg->message("stadt_t::privatecar_init()", "Ill formed line in config/privatecar.tab.\nWill use default value. Format is year,ownership percentage[ year,ownership percentage]!");
				car_ownership[cl].clear();
				delete[] tracks;
				return;
			}
			car_ownership[cl].resize(tracks[0] / 2);
			for (int i = 1; i < tracks[0]; i += 2)
			{
				car_ownership_record_t c(tracks[i], tracks[i + 1]);
				car_ownership[cl].append(c);
			}
			delete[] tracks;
		}
		else
		{
			// In the case of an old style privatecar.tab,
			// assume that the highest class (where there are
			// multiple passenger classes) always has access
			// to a private car at all times in history.
			car_ownership_record_t c(0, 100);
			car_ownership[cl].append(c);
			c.year = 5000;
			c.ownership_percent = 100;
			car_ownership[cl].append(c);
		}
	}
}

/**
* Reads/writes private car ownership data from/to a savegame
* called from karte_t::save and karte_t::load
* only written for networkgames
* @author jamespetts
*/
void karte_t::privatecar_rdwr(loadsave_t *file)
{
	if(file->get_extended_version() < 9)
	{
		 return;
	}

	uint8 number_of_passenger_classes = file->get_extended_version() >= 13 || file->get_extended_revision() >= 24 ? goods_manager_t::passengers->get_number_of_classes() : 1;

	if (file->get_extended_version() >= 13 || file->get_extended_revision() >= 24)
	{
		file->rdwr_byte(number_of_passenger_classes);
	}

	if(!car_ownership)
	{
		car_ownership = new vector_tpl<car_ownership_record_t>[number_of_passenger_classes];
	}

	for (uint8 cl = 0; cl < number_of_passenger_classes; cl++)
	{
		if (file->is_saving())
		{
			uint32 count = car_ownership[cl].get_count();
			file->rdwr_long(count);
			for(auto car_owner : car_ownership[cl])
			{
				file->rdwr_longlong(car_owner.year);
				file->rdwr_short(car_owner.ownership_percent);
			}
		}

		else
		{
			uint32 counter;
			file->rdwr_long(counter);
			sint64 year = 0;
			uint16 ownership_percent = 0;
			if(counter > 0)
			{
				car_ownership[cl].clear();
			}

			for (uint32 c = 0; c < counter; c++)
			{
				file->rdwr_longlong(year);
				file->rdwr_short(ownership_percent);
				if (cl < goods_manager_t::passengers->get_number_of_classes())
				{
					car_ownership_record_t cow(year / 12, ownership_percent);
					car_ownership[cl].append(cow);
				}
			}
		}
	}

	// The below is probably redundant, as the remaining classes will be filled in by whatever is in privatecar.tab
	/*
	if (file->is_loading() && number_of_passenger_classes < goods_manager_t::passengers->get_number_of_classes())
	{
		// Must fill in additional classes with data from the classes that we have when loading older games.
		for (uint8 cl = number_of_passenger_classes; cl < goods_manager_t::passengers->get_number_of_classes(); cl++)
		{
			car_ownership[cl].clear();
			if (cl < number_of_passenger_classes - 1)
			{
				for(auto car_own : car_ownership[number_of_passenger_classes - 1])
				{
					car_ownership[cl].append(car_own);
				}
			}
			else
			{
				// In the case of an old style privatecar.tab,
				// assume that the highest class (where there are
				// multiple passenger classes) always has access
				// to a private car at all times in history.
				car_ownership_record_t c(0, 100);
				car_ownership[cl].append(c);
				c.year = 5000;
				c.ownership_percent = 100;
				car_ownership[cl].append(c);
			}
		}
	}*/
}

sint64 karte_t::get_staff_salary(sint32 monthyear, uint8 staff_type) const
{
	if (monthyear == 0)
	{
		// Timeline off - normalise prices to those of 1900.
		monthyear = 1900 * 12;
	}

	// Check for data
	if (salaries.get(staff_type).get_count())
	{
		uint i = 0;
		while ((i < salaries.get(staff_type).get_count()) && (monthyear >= salaries.get(staff_type)[i].year))
		{
			i++;
		}
		if (i == salaries.get(staff_type).get_count())
		{
			return salaries.get(staff_type)[i - 1].salary;
		}
		else if (i == 0)
		{
			return salaries.get(staff_type)[0].salary;
		}
		else
		{
			// Interpolate linear
			const sint64 delta_salary = salaries.get(staff_type)[i].salary - salaries.get(staff_type)[i - 1].salary;
			const sint64 delta_years = salaries.get(staff_type)[i].year - salaries.get(staff_type)[i - 1].year;
			return ((delta_salary * (monthyear - salaries.get(staff_type)[i - 1].year)) / delta_years) + salaries.get(staff_type)[i - 1].salary;
		}
	}
	else
	{
		// For paksets with no staff costs defined, assume that these have been balanced not to use staff cost.
		return 0;
	}
}

void karte_t::get_staff_type_description_key(uint8 staff_type, char* buf, size_t buflen)
{
	snprintf(buf, buflen, "staff_type_%i_description", (sint32)staff_type);
}

const char* karte_t::get_staff_type_description(uint8 staff_type)
{
	// Staff types are pakset-defined numbers with no names in the data model, so
	// the descriptions live in the translation files under an indexed key. Where
	// the key is untranslated (translate returns the key unchanged), report no
	// description so callers can fall back to the plain "Staff type N" name.
	char key[48];
	get_staff_type_description_key(staff_type, key, sizeof(key));
	const char* const translated = translator::translate(key);
	return strcmp(translated, key) == 0 ? NULL : translated;
}

void karte_t::get_coupling_constraint_description_key(uint8 category, char* buf, size_t buflen)
{
	snprintf(buf, buflen, "coupling_constraint_%i_description", (sint32)category);
}

const char* karte_t::get_coupling_constraint_description(uint8 category)
{
	// Coupling constraint categories are pakset-defined numbers with no names
	// in the data model, so their descriptions live in the translation files
	// under an indexed key, exactly as staff type descriptions do. Where the
	// key is untranslated, report no description so callers can fall back to
	// the short name or the category number.
	char key[48];
	get_coupling_constraint_description_key(category, key, sizeof(key));
	const char* const translated = translator::translate(key);
	return strcmp(translated, key) == 0 ? NULL : translated;
}

void karte_t::get_coupling_constraint_name_key(uint8 category, char* buf, size_t buflen)
{
	snprintf(buf, buflen, "coupling_constraint_%i_name", (sint32)category);
}

const char* karte_t::get_coupling_constraint_name(uint8 category)
{
	char key[48];
	get_coupling_constraint_name_key(category, key, sizeof(key));
	const char* const translated = translator::translate(key);
	return strcmp(translated, key) == 0 ? NULL : translated;
}

void karte_t::get_coupling_constraint_glyph_key(uint8 category, char* buf, size_t buflen)
{
	snprintf(buf, buflen, "coupling_constraint_%i_glyph", (sint32)category);
}

void karte_t::get_way_constraint_name_key(waytype_t waytype, bool prohibitive, uint8 bit, char* buf, size_t buflen)
{
	snprintf(buf, buflen, "%s %i-%i", prohibitive ? "Prohibitive" : "Permissive", (sint32)waytype, (sint32)bit);
}

void karte_t::get_way_constraint_glyph_key(waytype_t waytype, bool prohibitive, uint8 bit, char* buf, size_t buflen)
{
	snprintf(buf, buflen, "way_constraint_%s_%i_%i_glyph", prohibitive ? "prohibitive" : "permissive", (sint32)waytype, (sint32)bit);
}

void karte_t::staff_init(const std::string& objfilename)
{
	tabfile_t staff_file;
	// first take user data, then user global data
	if(!staff_file.open((objfilename+"config/staff.tab").c_str()))
	{
		dbg->message("stadt_t::staff_init()", "Error opening config/staff.tab.\nWill use default values." );
		return;
	}

	tabfileobj_t contents;
	staff_file.read(contents);
	salaries.clear();

	/* init the values from line with the form year, proportion, year, proportion
	 * must be increasing order!
	 */
	for (uint8 i = 0; i < 255; i++)
	{
		char buf[40];
		sprintf(buf, "staff[%i]", i);
		int *tracks = contents.get_ints(buf);
		if ((tracks[0] & 1) == 1)
		{
			dbg->message("stadt_t::staff_init()", "Ill formed line in config/staff.tab.\nWill use default value. Format is staff[type]=[year],[salary].");
			continue;
		}

		vector_tpl<staff_cost_record_t> salary_record;

		for (uint32 j = 1; j < tracks[0]; j += 2)
		{
			staff_cost_record_t c(tracks[j], tracks[j + 1]);
			salary_record.append(c);
		}
		salaries.put(i, salary_record);
		delete[] tracks;
	}
}

void karte_t::staff_rdwr(loadsave_t* file)
{
	if (file->get_extended_version() < 15)
	{
		return;
	}

	for (uint8 i = 0; i < 255; i++)
	{
		if (file->is_saving())
		{
			uint32 count = salaries.get(i).get_count();
			file->rdwr_long(count);
			for (auto salary : salaries.get(i))
			{
				file->rdwr_longlong(salary.year);
				file->rdwr_longlong(salary.salary);
			}
		}

		else
		{
			salaries.clear();

			uint32 count;
			file->rdwr_long(count);

			vector_tpl<staff_cost_record_t> salary_record;

			for (uint32 j = 0; j < count; j++)
			{
				sint64 year;
				sint64 salary;

				file->rdwr_longlong(year);
				file->rdwr_longlong(salary);

				staff_cost_record_t scr(year / 12, salary);
				salary_record.append(scr);
			}
			salaries.put(i, salary_record);
		}
	}
}

sint64 karte_t::get_fuel_cost(sint32 monthyear, uint8 engine_type) const
{
	if (monthyear == 0)
	{
		// Timeline off - normalise prices to those of 1900.
		monthyear = 1900 * 12;
	}

	// Check for data
	if (fuel[engine_type].get_count())
	{
		uint i = 0;
		while ((i < (fuel[engine_type].get_count()) && (monthyear >= fuel[engine_type][i].year)))
		{
			i++;
		}
		if (i == (fuel[engine_type].get_count()))
		{
			return fuel[engine_type][i - 1].cost;
		}
		else if (i == 0)
		{
			return fuel[engine_type][0].cost;
		}
		else
		{
			// Interpolate linear
			const sint64 delta_cost = fuel[engine_type][i].cost - fuel[engine_type][i - 1].cost;
			const sint64 delta_years = fuel[engine_type][i].year - fuel[engine_type][i - 1].year;
			return ((delta_cost * (monthyear - fuel[engine_type][i - 1].year)) / delta_years) + fuel[engine_type][i - 1].cost;
		}
	}
	else
	{
		// For paksets with no fuel costs defined, assume that these have been balanced not to use fuel cost.
		return 0;
	}
}

void karte_t::fuel_init(const std::string& objfilename)
{
	tabfile_t fuel_file;
	// first take user data, then user global data
	if (!fuel_file.open((objfilename + "config/fuel.tab").c_str()))
	{
		dbg->message("stadt_t::fuel_init()", "Error opening config/fuel.tab.\nWill use default values.");
		return;
	}

	tabfileobj_t contents;
	fuel_file.read(contents);

	/* init the values from line with the form year, proportion, year, proportion
	 * must be increasing order!
	 */
	for (uint8 i = 0; i < vehicle_desc_t::MAX_TRACTION_TYPE; i++)
	{
		char buf[40];
		sprintf(buf, "fuel[%s]", vehicle_desc_t::get_engine_type_string(i));
		int* tracks = contents.get_ints(buf);
		if ((tracks[0] & 1) == 1)
		{
			dbg->message("stadt_t::fuel_init()", "Ill formed line in config/fuel.tab.\nWill use default value. Format is fuel[type]=[year],[cost].");
			fuel[i].clear();
			continue;
		}
		fuel[i].resize(tracks[0] / 2);
		for (uint32 j = 1; j < tracks[0]; j += 2)
		{
			fuel_cost_record_t c(tracks[j], tracks[j + 1]);
			fuel[i].append(c);
		}
		delete[] tracks;
	}

	// The mass density of each volume fuel, in grammes per litre. A mass-unit
	// fuel (steam, grammes) and an energy unit (electric, battery, fuel cell,
	// hydrogen) do not use it: their unit-to-kilogramme factor is fixed in
	// vehicle_desc_t::get_fuel_unit_mass_ratio. A volume fuel with no declared
	// density carries no modelled fuel mass.
	for (uint8 i = 0; i < vehicle_desc_t::MAX_TRACTION_TYPE; i++)
	{
		char buf[40];
		sprintf(buf, "fuel_density[%s]", vehicle_desc_t::get_engine_type_string(i));
		const int density = contents.get_int(buf, 0);
		if (density < 0 || density > 65535)
		{
			dbg->message("stadt_t::fuel_init()", "Ill formed fuel_density[%s] in config/fuel.tab; expected grammes per litre.", vehicle_desc_t::get_engine_type_string(i));
			fuel_density[i] = 0;
		}
		else
		{
			fuel_density[i] = (uint16)density;
		}
	}
}

static const char *fuel_duty_waytype_name(uint8 waytype)
{
	switch (waytype)
	{
		case road_wt:          return "road";
		case track_wt:         return "track";
		case water_wt:         return "water";
		case tram_wt:          return "tram_track";
		case narrowgauge_wt:   return "narrowgauge_track";
		case monorail_wt:      return "monorail_track";
		case maglev_wt:        return "maglev_track";
		case air_wt:           return "air";
		default:               return NULL;
	}
}

void karte_t::fuel_duty_init(const std::string &objfilename)
{
	fuel_duty.clear();
	tabfile_t prices_file(false); // fuel_duty[engine,waytype] keys are literal
	if (!prices_file.open((objfilename + "config/prices.tab").c_str()))
	{
		return;
	}
	tabfileobj_t contents;
	prices_file.read(contents);

	static const uint8 waytypes[] =
	{
		road_wt, track_wt, water_wt, tram_wt, narrowgauge_wt,
		monorail_wt, maglev_wt, air_wt
	};
	for (uint8 engine = 0; engine < vehicle_desc_t::MAX_TRACTION_TYPE; engine++)
	{
		for (uint8 w = 0; w < lengthof(waytypes); w++)
		{
			char key[64];
			snprintf(key, sizeof(key), "fuel_duty[%s,%s]",
				vehicle_desc_t::get_engine_type_string(engine),
				fuel_duty_waytype_name(waytypes[w]));
			int *records = contents.get_ints(key);
			if (records == NULL)
			{
				continue;
			}
			if (records[0] == 0)
			{
				delete[] records;
				continue;
			}
			if ((records[0] & 1) == 1)
			{
				dbg->message("karte_t::fuel_duty_init()", "Ill formed line %s in config/prices.tab. Format is [year],[amount].", key);
				delete[] records;
				continue;
			}
			fuel_duty_series_t series(engine, waytypes[w]);
			for (uint32 j = 1; j < (uint32)records[0]; j += 2)
			{
				series.series.append(fuel_cost_record_t(records[j], records[j + 1]));
			}
			fuel_duty.append(series);
			delete[] records;
		}
	}
}

bool karte_t::is_fuel_duty_defined(uint8 engine_type, uint8 waytype)
{
	for (uint32 i = 0; i < fuel_duty.get_count(); i++)
	{
		if (fuel_duty[i].engine == engine_type && fuel_duty[i].waytype == waytype && !fuel_duty[i].series.empty())
		{
			return true;
		}
	}
	return false;
}

sint64 karte_t::get_fuel_duty(sint32 monthyear, uint8 engine_type, uint8 waytype) const
{
	if (monthyear == 0)
	{
		// Timeline off - use the same 1900 normalisation as get_fuel_cost().
		monthyear = 1900 * 12;
	}
	for (uint32 s = 0; s < fuel_duty.get_count(); s++)
	{
		const fuel_duty_series_t &series = fuel_duty[s];
		if (series.engine != engine_type || series.waytype != waytype || series.series.empty())
		{
			continue;
		}
		uint32 i = 0;
		while (i < series.series.get_count() && monthyear >= series.series[i].year)
		{
			i++;
		}
		if (i == series.series.get_count())
		{
			return series.series[i - 1].cost;
		}
		if (i == 0)
		{
			return series.series[0].cost;
		}
		const sint64 delta_cost = series.series[i].cost - series.series[i - 1].cost;
		const sint64 delta_years = series.series[i].year - series.series[i - 1].year;
		if (delta_years == 0)
		{
			return series.series[i].cost;
		}
		return ((delta_cost * (monthyear - series.series[i - 1].year)) / delta_years) + series.series[i - 1].cost;
	}
	return 0;
}

void karte_t::fuel_rdwr(loadsave_t* file)
{
	if (file->get_extended_version() < 15)
	{
		if (file->is_loading())
		{
			fuel_duty.clear();
		}
		return;
	}

	for (uint8 i = 0; i < vehicle_desc_t::MAX_TRACTION_TYPE; i++)
	{
		if (file->is_saving())
		{
			uint32 count = fuel[i].get_count();
			file->rdwr_long(count);
			for (auto fuel_type : fuel[i])
			{
				file->rdwr_longlong(fuel_type.year);
				file->rdwr_longlong(fuel_type.cost);
			}
		}
		else
		{
			fuel[i].clear();

			uint32 count;
			file->rdwr_long(count);

			fuel[i].resize(count);

			for (uint32 j = 0; j < count; j++)
			{
				sint64 year;
				sint64 cost;

				file->rdwr_longlong(year);
				file->rdwr_longlong(cost);
				fuel_cost_record_t fcr(year / 12, cost);
				fuel[i].append(fcr);
			}
		}
	}

	if (file->is_version_ex_atleast(15, 31))
	{
		if (file->is_saving())
		{
			uint32 count = fuel_duty.get_count();
			file->rdwr_long(count);
			for (uint32 i = 0; i < fuel_duty.get_count(); i++)
			{
				uint8 engine = fuel_duty[i].engine;
				uint8 waytype = fuel_duty[i].waytype;
				uint32 records = fuel_duty[i].series.get_count();
				file->rdwr_byte(engine);
				file->rdwr_byte(waytype);
				file->rdwr_long(records);
				for (uint32 j = 0; j < fuel_duty[i].series.get_count(); j++)
				{
					file->rdwr_longlong(fuel_duty[i].series[j].year);
					file->rdwr_longlong(fuel_duty[i].series[j].cost);
				}
			}
		}
		else
		{
			fuel_duty.clear();
			uint32 count;
			file->rdwr_long(count);
			for (uint32 i = 0; i < count; i++)
			{
				uint8 engine;
				uint8 waytype;
				uint32 records;
				file->rdwr_byte(engine);
				file->rdwr_byte(waytype);
				file->rdwr_long(records);
				fuel_duty_series_t series(engine, waytype);
				for (uint32 j = 0; j < records; j++)
				{
					sint64 year;
					sint64 cost;
					file->rdwr_longlong(year);
					file->rdwr_longlong(cost);
					series.series.append(fuel_cost_record_t(year / 12, cost));
				}
				fuel_duty.append(series);
			}
		}
	}
	else if (file->is_loading())
	{
		fuel_duty.clear();
	}
}

void karte_t::prices_init(const std::string& objfilename)
{
	tabfile_t prices_file(false); // fuel_duty[engine,waytype] keys are literal
	// first take user data, then user global data
	if (!prices_file.open((objfilename + "config/prices.tab").c_str()))
	{
		dbg->message("stadt_t::prices_init()", "Error opening config/prices.tab.\nWill use default values.");
		fuel_duty.clear();
		return;
	}

	tabfileobj_t contents;
	prices_file.read(contents);

	/* init the values from line with the form year, proportion, year, proportion
	 * must be increasing order!
	 */
	for (uint8 i = 0; i < MAX_PRICE_TYPE; i++)
	{
		char buf[48];
		sprintf(buf, "%s", get_price_type_string(i));
		int* tracks = contents.get_ints(buf);
		if ((tracks[0] & 1) == 1)
		{
			dbg->message("stadt_t::prices_init()", "Ill formed line in config/prices.tab.\nWill use default value. Format is [price_type]=[year],[cost].");
			prices[i].clear();
			continue;
		}
		prices[i].resize(tracks[0] / 2);
		for (uint32 j = 1; j < tracks[0]; j += 2)
		{
			price_record_t c(tracks[j], tracks[j + 1]);
			prices[i].append(c);
		}
		delete[] tracks;
	}

	fuel_duty_init(objfilename);
}

void karte_t::prices_rdwr(loadsave_t* file)
{
	if (file->get_extended_version() < 15)
	{
		return;
	}

	// A save written before the required-yield series was added holds one
	// fewer block. Reading that block from the following data would corrupt
	// the stream, so both directions use the count of the saved version.
	const uint8 max_price_type = file->is_version_ex_atleast(15, 28)
		? (uint8)MAX_PRICE_TYPE
		: (uint8)price_type::base_rate + 1;
	for (uint8 i = 0; i < max_price_type; i++)
	{
		if (file->is_saving())
		{
			uint32 count = prices[i].get_count();
			file->rdwr_long(count);
			for (auto price_type : prices[i])
			{
				file->rdwr_longlong(price_type.year);
				file->rdwr_long(price_type.index);
			}
		}
		else
		{
			prices[i].clear();

			uint32 count;
			file->rdwr_long(count);

			prices[i].resize(count);

			for (uint32 j = 0; j < count; j++)
			{
				sint64 year;
				uint32 index;

				file->rdwr_longlong(year);
				file->rdwr_long(index);
				price_record_t pr(year / 12, index);
				prices[i].append(pr);
			}
		}
	}
}

sint64 karte_t::get_inflation_adjusted_price(sint32 monthyear, sint64 base_price, price_type pt) const
{
	if (monthyear == 0)
	{
		// Timeline off - return base price as we cannot apply inflation.
		return base_price;
	}

	sint64 index = 100;

	if (prices[pt].empty())
	{
		// If the specific price type has not been defined, use general
		pt = general;
	}

	sint64 adjusted_price = base_price;
	uint32 i = 0;

	// Check for data
	if (prices[pt].get_count())
	{
		while ((i < prices[pt].get_count()) && (monthyear >= (prices[pt][i].year)))
		{
			i++;
		}

		if (i == (prices[pt].get_count()))
		{
			index = prices[pt][i - 1].index;
		}
		else if (i == 0)
		{
			index = prices[pt][0].index;
		}
		else
		{
			// Interpolate linear
			const sint64 delta_index = (sint64)prices[pt][i].index - (sint64)prices[pt][i - 1].index;
			const sint64 delta_years = (sint64)prices[pt][i].year - (sint64)prices[pt][i - 1].year;
			index = ((delta_index * (monthyear - prices[pt][i - 1].year)) / delta_years) + (sint64)prices[pt][i - 1].index;
		}

		adjusted_price = (base_price * index) / 100ll;
	}

	return adjusted_price;
}

sint64 karte_t::get_land_value(koord3d k)
{
	// TODO: Have this based on a much more sophisticated
	// formula derived from local desirability, based on
	// transport success rates.

	// NOTE: settings.cst_buy_land and settings.cst_buy_city_land are *negative* numbers.
	const stadt_t* city = get_city(k.get_2d());
	const grund_t* gr = lookup_kartenboden(k.get_2d());
	sint64 land_cost = settings.cst_buy_land;
	if(city)
	{
		land_cost = settings.cst_buy_city_land;
		if(city->get_city_population() >= settings.get_capital_threshold_size())
		{
			land_cost *= 6;
		}
		else if(city->get_city_population() >= settings.get_city_threshold_size())
		{
			land_cost *= 4;
		}
		else
		{
			land_cost *= 3;
		}
	}

	sint64 cost = land_cost;
	if(city)
	{
		cost = get_inflation_adjusted_price(get_timeline_year_month(), cost, city_land);
	}
	else
	{
		cost = get_inflation_adjusted_price(get_timeline_year_month(), cost, country_land);

		if(k.z > get_groundwater() + 10)
		{
			// Mountainous areas are cheaper
			cost *= 70;
			cost /= 100;
		}
	}

	if(lookup_hgt(k.get_2d()) != k.z && gr)
	{
		// Elevated or underground way being built.
		// Check for building and pay wayleaves if necessary.
		const gebaeude_t* gb = obj_cast<gebaeude_t>(gr->first_obj());
		if(gb)
		{
			// Uses the same land cost as the purchase price above, including the city population multiplier where applicable.
			sint64 wayleave_cost = ((sint64)gb->get_tile()->get_desc()->get_level() * land_cost) / 5ll;
			if (city)
			{
				wayleave_cost = get_inflation_adjusted_price(get_timeline_year_month(), wayleave_cost, city_land);
			}
			else
			{
				wayleave_cost = get_inflation_adjusted_price(get_timeline_year_month(), wayleave_cost, country_land);
			}
			cost -= wayleave_cost;
		}
		// Building other than on the surface of the land is cheaper in any event.
		cost /= 2;
	}

	if(gr && gr->is_water())
	{
		// Water is cheaper than land.
		cost /= 4;
	}

	return cost;
}

double karte_t::get_forge_cost(waytype_t waytype, koord3d position)
{
	sint64 forge_cost = get_settings().get_forge_cost(waytype);
	const koord3d pos = position;

	for (int n = 0; n < 8; n++)
	{
		const koord kn = pos.get_2d().neighbours[n] + pos.get_2d();
		if (!is_within_grid_limits(kn))
		{
			continue;
		}
		const koord3d kn3d(kn, lookup_hgt(kn));
		const grund_t* gr_this_tile = lookup_kartenboden(pos.get_2d());
		const grund_t* gr_neighbour = lookup_kartenboden(kn);

		if (gr_this_tile && gr_this_tile->get_weg(waytype))
		{
			// There exists a way of the same waytype on this tile - no forge costs.
			forge_cost = 0;
			break;
		}
		else if (gr_neighbour && gr_neighbour->get_weg(waytype))
		{
			// This is a parallel way of the same type - reduce the forge cost.
			forge_cost *= get_settings().get_parallel_ways_forge_cost_percentage(waytype);
			forge_cost /= 100ll;
			break;
		}

	}
	return forge_cost;
}

bool karte_t::is_forge_cost_reduced(waytype_t waytype, koord3d position)
{
	const koord3d pos = position;
	bool is_cost_reduced = false;

	for (int n = 0; n < 8; n++)
	{
		const koord kn = pos.get_2d().neighbours[n] + pos.get_2d();
		if (!is_within_grid_limits(kn))
		{
			continue;
		}

		const koord3d kn3d(kn, lookup_hgt(kn));
		const grund_t* gr_neighbour = lookup_kartenboden(kn);

		if (gr_neighbour && gr_neighbour->get_weg(waytype))
		{
			// This is a parallel way of the same type - reduce the forge cost.
			is_cost_reduced = true;
			break;
		}
	}
	return is_cost_reduced;
}

sint64 karte_t::calc_monthly_job_demand() const
{
	sint64 value = (get_finance_history_month(0, karte_t::WORLD_CITIZENS) * get_settings().get_commuting_trip_chance_percent()) / get_settings().get_passenger_trips_per_month_hundredths();
	return value;
}

karte_t::runway_info karte_t::check_nearby_runways(koord pos)
{
	runway_info ri;
	ri.pos = koord::invalid;
	ri.direction = ribi_t::none;
	for (uint8 i = 0; i < 8; i++)
	{
		const grund_t* const gr = lookup_kartenboden(pos + koord::neighbours[i]);
		if (!gr)
		{
			continue;
		}
		runway_t* rw = (runway_t*)gr->get_weg(air_wt);
		if (rw && rw->get_desc()->get_styp() == type_runway && !(rw->get_owner_nr() == PLAYER_UNOWNED && rw->is_degraded() && rw->get_max_speed() == 0)) // Do not care about degraded, unowned runways
		{
			ri.pos = gr->get_pos().get_2d();
			// We must iterate through all directions in case there are multiple runways.
			ri.direction |= rw->get_ribi_unmasked();
		}
	}
	return ri;
}

bool karte_t::check_neighbouring_objects(koord pos)
{
	for (uint8 i = 0; i < 8; i++)
	{
		const grund_t* const gr = lookup_kartenboden(pos + koord::neighbours[i]);
		if (!gr)
		{
			continue;
		}
		if (gr->get_building() || gr->ist_bruecke() || gr->is_halt() || gr->get_depot() || gr->get_signalbox())
		{
			return false;
		}
		// There may be a bridge or elevated way above - check this.
		grund_t* gr_above = lookup(gr->get_pos() + koord3d(0, 0, 1));
		if (gr_above)
		{
			return false;
		}
		gr_above = lookup(gr->get_pos() + koord3d(0, 0, 2));
		if(gr_above)
		{
			return false;
		}

		if (gr->get_weg(road_wt) || gr->get_weg(track_wt) || gr->get_weg(water_wt) || gr->get_weg(overheadlines_wt) || gr->get_weg(monorail_wt) || gr->get_weg(maglev_wt) || gr->get_weg(narrowgauge_wt) || gr->get_weg(noise_barrier_wt) || gr->get_weg(powerline_wt))
		{
			// Exclude all but air types
			return false;
		}
	}
	return true;
}

uint8 karte_t::get_region(koord k, settings_t const* const sets)
{
	// Unfortunately, there is no easy to re-use the code from the non-static version here because
	// the non-static version must be const, whereas a static member function cannot be.
	uint8 region_number = 0;

	if (sets->regions.empty())
	{
		return 0;
	}

	uint32 current_region = 0;
	for(auto region : sets->regions)
	{
		if (k.x >= region.top_left.x && k.x < region.bottom_right.x && k.y >= region.top_left.y && k.y < region.bottom_right.y)
		{
			region_number = current_region;
		}
		current_region++;
	}

	return region_number;
}

uint8 karte_t::get_region(koord k) const
{
	uint8 region_number = 0;

	if (settings.regions.empty())
	{
		return 0;
	}

	uint32 current_region = 0;
	for(auto region : settings.regions)
	{
		if (k.x >= region.top_left.x && k.x < region.bottom_right.x && k.y >= region.top_left.y && k.y < region.bottom_right.y)
		{
			region_number = current_region;
		}
		current_region++;
	}

	return region_number;
}

std::string karte_t::get_region_name(koord k) const
{
	uint8 region_number = get_region(k);

	if (settings.regions.empty())
	{
		return std::string("");
	}

	return settings.regions[region_number].name;
}

void karte_t::calc_max_vehicle_speeds()
{
	max_convoy_speed_ground = 0;
	max_convoy_speed_air = 0;

	bool aircraft_in_service = false;

	// First, check maximum of players' convoys
	for (uint32 i = convoi_array.get_count(); i-- != 0;)
	{
		convoihandle_t cnv = convoi_array[i];
		const sint32 max_speed = speed_to_kmh(cnv->get_min_top_speed());
		if (cnv->front()->get_waytype() == air_wt)
		{
			aircraft_in_service = true;
			if (max_speed > max_convoy_speed_air)
			{
				max_convoy_speed_air = max_speed;
			}
		}
		else
		{
			if (max_speed > max_convoy_speed_ground)
			{
				max_convoy_speed_ground = max_speed;
			}
		}
	}

	// Secondly, check for maximum vehicle speeds to prevent anomalies
	// especially at the beginning of a game.

	sint32 max_available_speed_ground = 0;
	sint32 max_available_speed_air = 0;

	for (sint32 i = road_wt; i <= narrowgauge_wt; i++)
	{
		for(auto const info : vehicle_builder_t::get_info((waytype_t)i))
		{
			const sint32 max_speed = speed_to_kmh(info->get_topspeed());
			if (max_speed > max_available_speed_ground && info->get_power() > 0)
			{
				max_available_speed_ground = max_speed;
			}
		}
	}

	for(auto const info : vehicle_builder_t::get_info(air_wt))
	{
		const sint32 max_speed = speed_to_kmh(info->get_topspeed());
		if (max_speed > max_available_speed_air)
		{
			max_available_speed_air = max_speed;
		}
	}

	if (convoi_array.empty())
	{
		max_convoy_speed_ground = max_available_speed_ground;
	}

	if (!aircraft_in_service)
	{
		if (max_available_speed_air == 0)
		{
			max_available_speed_air = max_available_speed_ground;
		}

		max_convoy_speed_air = min(max_convoy_speed_ground * 3, min(max_available_speed_air, 895));
	}

	max_convoy_speed_ground = max(max_convoy_speed_ground, min(max_available_speed_ground / 3, 250));
	max_convoy_speed_air = max(max_convoy_speed_air, max_convoy_speed_ground);
}

uint32 karte_t::get_cities_awaiting_private_car_route_check_count() const
{
	return cities_awaiting_private_car_route_check.get_count();
}


uint32 karte_t::get_gamestate_hash()
{
	adler32_stream_t *stream = new adler32_stream_t;
	stream_loadsave_t ls(stream);

	rdwr_gamestate(&ls, NULL);
	return stream->get_hash();
}

sint16 karte_t::get_overdraft_rate_percent() const
{
	sint64 base_rate = get_inflation_adjusted_price(get_timeline_year_month(), 100, price_type::base_rate);
	sint16 overdraft_rate = (sint16)base_rate + get_settings().get_overdraft_percent_above_base_rate();
	return overdraft_rate;
}
