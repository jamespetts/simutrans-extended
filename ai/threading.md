---
status: reviewed
verified: master @ 5ff46acbe4; ex-15 @ fb06d1452f plus working-tree server-list selection
---
# Threading

**Covers:** utils/simthread.*; every thread in the game binary: simulation workers (the
threading regions of simworld.cc/h, `convoi_t::threaded_step` in simconvoi.cc, path_explorer.*,
private-car route searching in dataobj/route.* and route data in boden/wege/weg.*), the map-loop
workers (`karte_t::world_xy_loop`), display helpers (display/simview.cc, per-thread clipping in
simgraph16.cc), save/load I/O (dataobj/loadsave.cc); thread_local state; the lock/barrier
inventory. Determinism rules for threaded simulation work (work-split identity, seeding,
fixed-order merging, checklist coupling) → [sync-and-determinism](sync-and-determinism.md);
never duplicated here. Platform/build topics → [build-and-toolchain](build-and-toolchain.md).

## Rules (non-sync; read first)

1. Non-main threads mutate shared game state only inside explicitly bounded start→await (or
   lifecycle) windows, and every such write is protected either by a named mutex or by barrier
   discipline guaranteeing no main-thread consumer runs concurrently. Track, per thread class,
   WHAT shared state it writes and WHEN it may run (its window boundaries) — the inventory is
   below. Workers additionally compute into per-thread buffers or thread-local structures that
   the main thread merges in fixed order at await points; the network-safety rules for that
   split/merge/seed pattern → [sync-and-determinism](sync-and-determinism.md)
   [CODE master @ 78a4bb3b9; user correction RECOLLECTION:2026-09-07].
2. Non-simulation threads mutate shared state only inside lifecycle windows where the main
   thread is blocked or the simulation is not stepping: `world_xy_loop` callbacks write
   plan/ground/object state during load, rotation and map updates (the main thread participates
   in the loop and blocks); they run under `INTERACTIVE_RANDOM` — `simrand()` is forbidden in
   anything they call. Display helpers write the shared image cache and `grund_t` dirty flags
   inside the display barriers; save/load I/O moves bytes only [CODE master @ 78a4bb3b9].
3. Main-thread code that modifies data a running worker reads must await that worker first
   (`await_convoy_threads` / `await_private_car_threads` / `await_path_explorer` /
   `await_passengers_and_mail_threads`). `karte_t::await_all_threads()` is the full stop used
   before saving (`karte_t::save`), map rotation (`karte_t::rotate90`) and, on ex-15, map
   enlargement (`karte_t::enlarge_map`); world teardown goes through `destroy_threads()`
   directly. Existing precedents: way/signal modification (weg.cc, roadsign.cc,
   `grund_t::weg_entfernen`), halt/depot/tool changes visible to the path explorer (simhalt.cc,
   simdepot.cc, simtool.cc), GUI reads of route data (gui/settings_stats.cc), image recalculation
   (`karte_t::update_map`, ex-15), and centrally for convoy lifetime: `convoi_t::destroy()` and
   the `convoi_t(player_t*)` constructor (quickstone table reallocation + `convoi_array`
   mutation). Exception: while a convoy or private-car window
   is open, vehicle hops and object deletions in `sync_step` do not need this await for tile
   object lists — the map-reader protection below makes those reads safe. Structural changes to
   ways, signs, depots, halts and tiles still always require the await.
4. Do not invent new thread lifecycles. Simulation workers are created once by
   `karte_t::init_threads()`, park on barriers, are released/awaited by matched barrier waits,
   and are only ever torn down by `karte_t::destroy_threads()`. New threaded simulation work
   must follow the same pattern plus the sync-doc rules.
5. Barriers (`simthread_barrier_*`) synchronise phases; mutexes protect shared aggregates.
   Every participant of a barrier must execute the same number of waits per cycle; the wait
   counts are hand-balanced ("having N of these is intentional" comments) and fragile — see
   Known problems.

## Build configuration

- `MULTI_THREAD`: make builds via config.template (`MULTI_THREAD = 1`); CMake via
  `SIMUTRANS_MULTI_THREAD` (default ON where pthreads is found) defining `MULTI_THREAD=1`; MSVC
  via per-configuration preprocessor definitions in Simutrans-Extended.vcxproj. All code guards
  are `#ifdef MULTI_THREAD` — no value-based `#if` anywhere.
- Feature guards (simworld.h, active only under MULTI_THREAD): `MULTI_THREAD_PASSENGER_GENERATION`,
  `MULTI_THREAD_CONVOYS`, `MULTI_THREAD_PATH_EXPLORER`; each can be disabled by uncommenting its
  `FORBID_*` companion at the same place (several further commented-out FORBID_* desync-testing
  switches live there).
- `env_t::num_threads`: simuconf.tab `threads` / command-line `-threads`, clamped 1..`MAX_THREADS`
  (12, simconst.h); default 4 in MT builds; forced 1 in non-MT builds. All peers must run the same
  `threads` value (checklist) → [sync-and-determinism](sync-and-determinism.md).
- Broken MSVC "single threaded" configurations: "Release (single threaded)|x64" defines
  `MULTI_THREAD=0` and "Debug (single threaded new)|x64" defines plain `MULTI_THREAD`; since all
  guards are `#ifdef`, both silently compile the multi-threaded code
  (→ [known-bugs](known-bugs.md)).
- Non-MT MSVC builds: simtypes.h defines `thread_local` away (empty); pre-VS2015 MT builds map it
  to `__declspec(thread)` (utils/simthread.h). makeobj/nettool are single-threaded.

## Primitives (utils/simthread.*)

- Barriers only: `simthread_barrier_t` = native pthread barrier where POSIX provides it
  (`_USE_POSIX_BARRIERS`), else a mutex+condvar fallback (simthread.cc; needed on macOS — the
  header force-defines `_XOPEN_SOURCE 600` on non-Apple POSIX for this). There is no
  thread-spawn helper: every spawn site is a raw `pthread_create`.
- Semaphores (`sem_t`) are used once: x-direction pacing inside `world_xy_loop` (`SYNCX_FLAG`).

## Worker inventory

po = `karte_t::get_parallel_operations()` (own `parallel_operations` when threads are up, or in
network clients which adopt the server's saved value; else `env_t::num_threads - 1`).

### Simulation workers (simworld.cc, created by `karte_t::init_threads`)

Joinable; each loops {barrier wait → work → barrier wait(s)} until `terminating_threads` (set by
`destroy_threads()`, which then trips every barrier once and joins via `clean_threads`), except
`check_road_connexions_threaded`, which loops on a condition variable instead. Barrier
participant counts are set in `init_threads` (comments explain the +1/+2 variants). Main-thread
`start_*` helpers release a subsystem with one barrier wait and set its `*_threads_working` flag;
`await_*` helpers match the workers' waits and clear it.

| Worker fn | × | Work | Synchronisation |
|---|---|---|---|
| `check_road_connexions_threaded` | po | city private-car route checks (`stadt_t::check_all_private_car_routes`), dequeued from `cities_awaiting_private_car_route_check` | completion rendezvous under `private_car_route_mutex` (queue, city road connexions, suspend flag, counters below) + cond vars `private_car_start_cond`/`private_car_done_cond` |
| `step_passengers_and_mail_threaded` | po+1 | passenger/mail generation, quota-split; per-thread seed `setsimrand(325651 + random_counter·thread_number)`; thread numbers 1..po+1 (0 = main thread, which does not generate) | `step_passengers_and_mail_barrier` (po+2); `step_passengers_and_mail_mutex` |
| `step_individual_convoy_threaded` | po | `convoi_t::threaded_step()` — route finding only, only in state `ROUTING_2` (set only by the single-threaded `convoi_t::step()`); strides over `convoys_next_step`; map reads protected by the map-reader mechanism (below) | `step_convoys_barrier_internal` (po+1) |
| `step_convoys_threaded` (master) | 1 | fills `convoys_next_step` (backwards convoy order) | `step_convoys_barrier_external` (2: master+main), internal barrier |
| `path_explorer_threaded` | 1 | `path_explorer_t::step()`; gated by thread_local `allow_path_explorer_on_this_thread`. On ex-15 it is also the lead of the routing-search pool: per origin batch it computes the origins for the step, releases the helpers, claims origins from the shared batch alongside them, waits, and alone advances `origin_index`, `iterations_processed` and `total_iterations` | `path_explorer_barrier` (2); `path_explorer_await_mutex` (protects concurrent awaiters) |
| `path_explorer_helper_threaded` (ex-15 only) | po−1 | routing-search origins claimed from the shared batch (`path_explorer_t::compartment_t::pool_worker` → `run_origin_batch` → `run_origin`); each thread writes only the rows of the origins it claimed (times, next transfers) of the working matrix and uses its own Dijkstra scratch; the full candidate list and expanded state graph are read-only during a batch | `compartment_t::pool_mutex` + cond vars `pool_start_cond`/`pool_done_cond`, `pool_generation`, `pool_outstanding`; `compartment_t::pool_work_mutex` + `pool_next_origin`/`pool_end_origin` for the claim; created in `init_threads`, stopped by `shutdown_thread_pool()` after `await_path_explorer()` in `destroy_threads`, joined, then `destroy_thread_pool()` [CODE ex-15 @ 6447a1d2e] |

- Private-car rendezvous protocol (all under `private_car_route_mutex`): each step the main
  thread publishes up to `parallel_operations - 1` cities (`cities_to_process`,
  `private_car_cycle_claims_remaining`) and `start_private_car_threads()` clears the suspend
  flag, bumps `private_car_generation`, moves parked cities to the running count, sets
  `private_car_step_outstanding = claims + previously-parked`, and broadcasts
  `private_car_start_cond`. Workers claim cities atomically, decrement
  `private_car_step_outstanding` on each completion or mid-search park, and broadcast
  `private_car_done_cond`; `await_private_car_threads()` waits for it to reach zero. Moving
  the suspended→running count transition onto the main thread at start/suspend time is
  load-bearing: workers only wake some time after the broadcast, so an await that consulted
  the live parked counter could release the step while resumed searches were still running
  (observed 2026-09-16 under client/server CPU contention; the one-step route-hash
  divergences it produced reconverged but proved the window). A permanent invariant check in
  `await_private_car_threads()` logs an error if it releases with work outstanding.
- Private-car route searches park mid-search: after `max_route_tiles_to_process_in_a_step`
  (settings; separate paused-server value) route.cc calls `karte_t::private_car_suspend_point()`,
  which parks the worker on `private_car_start_cond` until the next start's generation change,
  so long searches do not block the frame indefinitely. If `route_t::suspend_private_car_routing`
  is set the search runs to completion instead, so save/refresh/destroy see a quiescent state.
- `route_t::suspend_private_car_routing` (plain bool, accessed only under
  `private_car_route_mutex` or before threads start) blocks the private-car workers;
  `karte_t::suspend_private_car_threads()` = await → move parked cities to the running count →
  set flag under `private_car_route_mutex` → broadcast start_cond → wait `cities_to_process == 0`
  (all published cities run to completion); the flag clears at the next start.
- City stepping (`stadt_t::step`, which can build roads and buildings) runs after
  `await_private_car_threads()` in `karte_t::step()`, so growth cannot overlap the workers'
  route-search window.
### Map-loop workers (`karte_t::world_xy_loop`, simworld.cc)

Lazily spawned DETACHED on first call (`spawned_world_threads`), reused for every later call;
split map rows into `env_t::num_threads` slices; `SYNCX_FLAG` adds `sem_t` pacing so threads
advance in x-lockstep (≤64 columns per block); start/end barriers per call; the calling thread
runs the last slice itself. Runs under `INTERACTIVE_RANDOM`. Users: `plans_finish_rd` (savegame
load; min/max-height aggregation guarded by recursive `height_mutex`), `recalc_transitions_loop`,
map-creation loops (`perlin_hoehe_loop`), `rotate90_plans` (rotation, after `await_all_threads`),
`update_map_intern` (image recalculation; `weg_calc_image_mutex`). (The season/snowline tile loop
in `karte_t::step` is a MAIN-THREAD loop, not a `world_xy_loop` user.) These threads are never
joined (process lifetime).

**Invariant:** callbacks run concurrently on row-slices and may read tile state in adjacent
slices (e.g. `recalc_transitions_loop` reads neighbour slope/height via `grund_t::get_neighbour`),
so a callback must only write state that callbacks on other slices never read — in practice
per-tile display state. Water tile height/slope are set in the `wasser_t` constructor and
maintained by `planquadrat_t::correct_water()`; `wasser_t::calc_image_internal` must not write
them (writing them raced with neighbour reads during multithreaded map generation).

### Display helpers (display/simview.cc)

`display_region_thread`: spawned DETACHED once at the first multithreaded frame
(`spawned_threads`); screen split into vertical strips; per-thread clip index (`thread_num`) →
per-thread clipping state `clips[MAX_THREADS]` (simgraph16.cc; `CLIP_NUM_*` macros in
display/clip_num.h thread the parameter through the whole display call chain; the MT builds of
`display_after`/`display_overlay` signatures differ accordingly); `display_barrier_start/end`
bracket each frame; the main thread draws the last strip. Tooltips/overlays (`display_overlay`)
are drawn single-threaded after the threaded pass. Smart-cursor pause protocol (`hide_mutex`,
`hiding_cond`, `waiting_cond`) halts all display threads to draw the cursor region single-threaded.
Never joined (process lifetime).

### Save/load I/O (dataobj/loadsave.cc)

One joinable thread per buffered `loadsave_t` session (`set_buffered`): `save_thread`
flushes/compresses the second buffer while the main thread fills the first, or `load_thread`
fills/decompresses ahead; `loadsave_barrier` (2) + `loadsave_mutex`; load errors/EOF are
communicated via `readdata_flag` under `readdata_mutex`/`readdata_cond` (ASCII protocol diagram
in the file). Joined when buffering ends. Moves and compresses bytes only — no game-state work.

### Server announcement (simworld.cc, ex-15)

`queue_server_announce()` starts one detached process-lifetime thread,
`server_announce_thread_func`, on the first announcement to the server list. The thread
waits on `server_announce_cond` for a payload and configured list-server address copied by
the main thread, calls `network_http_post_list_server()` and records the result for
`poll_server_announce_result()` on the main thread. The queue holds one request; a newer
request replaces an older pending one. The worker reads only its copied payload, the copied
configured list-server address and the network layer; it reads no world or simulation state.
`server_announce_wait_idle()` gives the worker a bounded time to finish before
`network_core_shutdown()`. The worker exists only in `MULTI_THREAD` builds; other builds
post synchronously. On master at 78a4bb3b9, `karte_t::announce_server()` performs the POST
on the main thread. [CODE ex-15 @ fb06d1452f plus working tree]

### Not threaded

Game network I/O and command processing run on the main thread (`karte_t::interactive` →
`process_network_commands` → [network](network.md)). On ex-15, announcements are the
exception described above. Sound/music: no game-spawned threads (backend-internal audio
threads, e.g. SDL, only). GUI/events: main thread.

## Shared-state mutation inventory

What non-main threads write beyond per-thread buffers (rule 1); locks → Lock inventory, windows → Worker inventory [CODE master @ 78a4bb3b9, 2026-09-07 inventory]. ✗ = unprotected (barrier discipline only).

- Private-car workers: `stadt_t::connected_cities/industries/attractions` (private_car_route_mutex; via `add_road_connexion` in `route_t::find_route` checker mode); `stadt_t::private_car_route_finding_in_progress` (✗; no reader found — Known problems); `weg_t::private_car_routes` writing element + backtrace statics (route_map_mtx); `karte_t::cities_to_process`/`cities_awaiting_private_car_route_check` (the workers under the mutex; the main thread's step-head queue bookkeeping — the refresh decision and the `cities_to_process` write — takes the same mutex). `connected_*` READERS (`stadt_t::check_road_connexion_to`, called from passenger generation) hold no lock — safety rests on the await placement before passenger generation plus the mid-search suspend mechanism, not on the mutex.
- Passenger/mail workers (under step_passengers_and_mail_mutex in `karte_t::generate_passengers_or_mail`): city history counters, gebaeude statistics, halt unhappy/no-route counters (`add_pax_unhappy` also books finance + `recalc_status` when not networked), fabrik mail-departed stats, checklist-fed `add_to_debug_sums`; `next_step_passenger/mail` after the barrier. `haltestelle_t::resort_freight_info` (`add_to_waiting_list`) is set from workers outside any mutex but is `std::atomic<bool>` — a result-benign latch (always set true; only ever reset by the main-thread re-sort).
- Convoy workers (via `threaded_step`→`drive_to`; route finding only): convoy route/state fields (incl. `wait_lock_next_step`, `allow_clear_reservation`), schedule/line-entry reverse flags; `simlinemgmt_t::update_line` (under `step_convois_mutex`, after `await_path_explorer`); `simline_t::set_state`; plus `convoys_next_step` (master worker). Workers do NOT touch: (a) the message system — route-finding failures are recorded in the convoy via `convoi_t::defer_message` and posted by the main thread in `convoi_t::step`; (b) halt position and way reservations (`haltestelle_t` tile reservation slots, `schiene_t::reserved`) — a convoy's held reservations are released on the main thread by `vehicle_t::release_target_reservations()` from `convoi_t::prepare_for_routing()` (the single funnel for all ROUTING_2 entries) and from `convoi_t::finish_rd()` (convoys loaded in ROUTING_2), and the vehicle `calc_route` functions contain no reservation code; `convoi_t::unreserve_route()` is main-thread-only: it mutates the world reservation buckets and the ways in them without synchronisation [CODE master @ 79e91affc; reservation index 2026-11-14]. Their map READS (objlists, ways, signs, depots, ownership) are protected by the map-reader mechanism (below), not by a mutex.
- Path-explorer worker (✗ throughout, except the limits below): halt cargo lists, connexion swaps + resort flags, schedule counts, reroute flags (`prepare_goods_list`/`swap_connexions`/`set_schedule_count`/`set_reroute_goods_next_step`); line/convoy average-journey-time entry removal; path_explorer_t statics other than the iteration and time limits. The active iteration limits (`limit_rebuild_connexions`, `limit_filter_eligible`, `limit_fill_matrix`, `limit_explore_paths`, `limit_reroute_goods`), their per-peer adaptive copies (`local_rebuild_connexions`, `local_filter_eligible`, `local_fill_matrix`, `local_explore_paths`, `local_reroute_goods`), `local_limits_changed`, `use_limits` and the absolute time limits (`time_midpoint`, `time_lower_limit`, `time_upper_limit`, `time_threshold`) are protected by `compartment_t::limits_mutex`: the main thread reaches them only through the `compartment_t` accessor functions, and `compartment_t::step()` copies them under that mutex at entry so its loops use the snapshot [CODE plus working tree 2026-12-02]. Routing-search pool helpers (ex-15 only) write only the working-matrix rows of the origins they claim (times, next transfers); the full candidate list and expanded state graph are read-only during a batch; the lead alone updates the origin index and iteration totals, so results and saved state do not depend on the number of threads [CODE ex-15 @ 6447a1d2e].
- Map-loop workers (main thread blocked inside the loop; simulation not stepping): plan/ground/object state via callbacks — `plans_finish_rd` (load; object finish_rd into global lists under the gebaeude/label/leitung2 mutexes; player-finance way maintenance/length booking under load_mutex; heights under height_mutex), `perlin_hoehe_loop`, `recalc_transitions_loop`, `rotate90_plans`, `update_map_intern`.
- Display workers (display barriers; may overlap convoy/path-explorer workers, never main-thread simulation code): simgraph16 shared image cache, `grund_t::dirty` (smart cursor), hide/pause state (hide_mutex), framebuffer.
- Save/load threads: byte buffers + flags only — no game state.

## Lifecycle & startup order

- `karte_t::init()` (new map): `init_threads()` at the end.
- `karte_t::load(loadsave_t*)`: `destroy()` (which begins with `suspend_private_car_threads()` +
  `destroy_threads()`) → the whole load runs with NO simulation workers alive (the await/suspend
  helpers no-op on their flags; the in-load mutex users are guarded by
  `private_car_route_mutex_initialised` / `threads_initialised`; transferring cargoes are staged
  through a function-local vector because `transferring_cargoes` is allocated only by
  `init_threads()`) → once all worker-visible state is final (settings incl. `parallel_operations`
  adopted from the save by network clients, the city queue, `cities_to_process`, RNG state), the
  workers are created ONCE at the end of load: `route_t::suspend_private_car_routing = true` →
  `init_threads()` (the workers park on `private_car_start_cond` because the flag is set) →
  `weg_t::private_car_route_map::flag_shared_lists_loaded()` (marks lists referenced by linked
  slots in the loaded writing element as shared, so the workers copy-on-write them). The pre-set
   suspend flag closes the private-car workers' first-iteration pickup gate (they would otherwise
   start processing the loaded city queue immediately, unpaced and racing the load tail);
   processing starts at the first step's `start_private_car_threads`, which clears the flag.
   Loaded private-car counters must satisfy the rendezvous invariant (`cities_to_process` ==
   claims + running + suspended; with no worker running at load, `0 <= cities_to_process` <=
   queued cities); `karte_t::load()` validates the queue block and repairs it deterministically
   (discard the block if the count exceeds the city count, clamp the counter into range), with a
   warning, so unrestorable file values cannot deadlock the first step's await
   [CODE master @ 7655609c9; EXECUTION-VERIFIED on a save carrying an unrestorable counter with
   an empty queue: repaired with a warning, then stepped normally].
  `pthread_create` orders all load-time writes before any worker read. `karte_t::load(filename)`
  additionally calls `suspend_private_car_threads()` first ("Necessary here to prevent thread
  deadlocks").
- Invariant: workers are born into a fully-formed world. `karte_t::load()` must not create the
  workers before all state they read is final, and nothing after the spawn point may write
  worker-visible state (the transferring-cargoes copy into `transferring_cargoes[0]` is safe:
  workers do not touch it before their first barrier release).
- `destroy_threads()`: awaits convoy/path-explorer/passenger subsystems, sets
  `terminating_threads`, trips every barrier once to release parked workers, joins all, destroys
  barriers/mutexes, frees the per-thread buffer arrays, resets flags.
- Display, map-loop threads: detached, process lifetime. Save/load thread: per file session.

## Per-step choreography (placement only — sync rules in the sync doc)

In `karte_t::step()`: **`await_convoy_threads` and `await_path_explorer` FIRST** (before the
month check — the convoy workers must be parked before `new_month` rewrites convoy state and
before any map mutation; the path explorer must be parked before `new_month`'s factory intransit
gating reads its progress state) → `new_month` →
season/snowline tile loop (before any workers start: it recalculates images and may delete
objects) → queue cities → `start_private_car_threads` → `await_path_explorer` (no-op
safeguard; the explorer was already parked at the head) → single-threaded `convoi_t::step()` loop → city
stepping → `await_private_car_threads` → `weg_t::apply_travel_time_updates` →
`start_passengers_and_mail_threads` → citizen accounting → `await_passengers_and_mail_threads` →
merge thread-created private cars/pedestrians into the world in fixed buffer order → factories,
power, players, halts → periodic path-explorer category refresh → `check_transferring_cargoes` →
`start_path_explorer` → `start_convoy_threads` (last; "END OF THREADABLE AREA" follows).
`karte_t::pause_step()` (paused background server) runs a reduced version of the same cycle.
Convoy threads therefore run across the following `sync_step()`/display until the next step's
await — this window is safe only because of the map-reader protection below. Checkpoint and
debug-sum placement (rands[]/debug_sums[]) → [sync-and-determinism](sync-and-determinism.md).

## Map-reader protection (convoy/private-car windows)

Convoy route-finding and private-car workers read tile object lists (`objlist_t`) and the objects
they point to while the main thread mutates them (`sync_step` vehicle hops, object deletion).
The mechanism making this safe has three parts:

1. **Seqlock on `objlist_t`** (dataobj/objlist.h): a `mutation_version` counter bumped around
   every structural mutation; readers (`bei`/`suche`/`ist_da`/`get_leitung`/`get_convoi_vehicle`)
   retry while it changes. `optr` is a single tagged word (inline-object bit + pointer) and arrays
   are self-describing (element 0 = capacity), so a speculative mid-mutation read can never go out
   of bounds or form a wild pointer; the seqlock then discards torn results. All shared accesses
   use atomic accessors (OLIST_ATOMIC_*) so no data race exists. `optr` is additionally the
   *publication point* for array contents (release-store/acquire-load), which orders the plain
   fresh-array initialisation writes against reader content accesses. Writer is always the main
   thread. The writer must never re-enter the list as a reader inside its own mutation window:
   a read while `mutation_version` is odd spins forever in the retry loop, so a writer whose
   call path re-reads the same list self-deadlocks single-threaded. In particular, object
   destructors must never run inside `mutation_begin`/`mutation_end` (destructors execute
   arbitrary code — e.g. `gebaeude_t::~gebaeude_t` re-reads the list via `check_road_tiles`),
   so `loesche_alle()` unlinks each object under the lock and deletes it only after
   `mutation_end()` [CODE master @ 90a0b3ad4]. Debug builds bound every retry loop
   (`OLIST_SPIN_CHECK`) and fatal with the reader name instead of hanging, so a stuck writer
   fails fast [CODE master @ 70bb63703].
2. **Reclamation quarantine (freelist_t)**: while any map-reader window is open
   (`begin_map_reader_window` in `start_convoy_threads`/`start_private_car_threads`),
   `putback_node` and object deallocation (`obj_t::operator delete` → `deferred_delete`) do not
   recycle memory but park it; `end_map_reader_window` flushes when the last window closes
   (quiescent point: all simulation workers parked). A stale worker pointer therefore always refers
   to valid memory for the rest of the window. NOTE: the quarantine intercepts `putback_node`
   BEFORE its size normalisation — the stored size must be the caller's original, because the
   flush re-enters `putback_node` and it must normalise exactly once.
3. **Convoy lifetime**: `convoi_t::destroy()` awaits `await_convoy_threads()` and
   `await_path_explorer()` first (no-op when workers are parked), so a convoy can never be
   freed or its handle-table reallocated mid-window (liquidation, `remove_player`, depot
   tools), and the path explorer cannot read a deleted schedule or a convoy-list entry that
   the destruction removes. The `convoi_t(player_t*)` constructor calls
   `await_convoy_threads()` first.
   `convoi_t::state`, `obj_t::flags`, `grund_t::flags`, `vehicle_base_t::disp_lane`,
   `vehicle_t::sum_weight` and `karte_t::path_explorer_working` are `std::atomic` because they
   are legitimately read by workers while written by the main thread (single-writer each).
   Convoy workers read `vehicle_t::sum_weight` through `convoi_t::update_weight_summary()` during
   route finding. The main thread's `convoi_t::sync_step()` runs in the same window and charges the
   [standing auxiliary](ex-15/standing-auxiliary.md): `vehicle_t::charge_standing_aux()` passes the
   charge to `vehicle_t::add_fuel_remainder()`, which calls `vehicle_t::burn_fuel_mass()` to reduce
   `vehicle_t::sum_weight`.

What is NOT covered by this: value-level staleness of advisory reads is accepted (route finding may
use a just-hopped vehicle's stale tile position); reservation-dependent *choose-signal* searches
cannot run threaded at all (the
`is_choosing` flag and the waiting states are only ever active in the single-threaded parts, and
`ROUTING_2` is mutually exclusive with them, so `check_next_tile`'s `can_reserve` reads are dead in
the threaded context). Reservation state itself (halt position slots, `schiene_t::reserved`) is
outside the map-reader mechanism entirely — it is main-thread-only (see the convoy-workers entry in
the inventory) [CODE master @ 79e91affc].

## Per-thread state & buffers

- Buffer arrays allocated in `init_threads()` with `parallel_operations + 2` entries:
  `private_cars_added_threaded`, `pedestrians_added_threaded`, `transferring_cargoes`,
  `start_halts`, `destination_list`; `marker_t::markers` with `parallel_operations * 2`
  (main thread uses `marker_t::the_instance`; convoy workers index `markers[thread_number]`,
  private-car workers `markers[thread_number + po]`, selected via thread_local
  `karte_t::marker_index`; UINT32_MAX_VALUE = main).
- thread_local: `karte_t::marker_index`, `karte_t::passenger_generation_thread_number`;
  `route_t::_nodes[MAX_NODES_ARRAY=2]`/`_nodes_in_use` (per-thread A* node pools —
  `INIT_NODES`/`GET_NODES`/`RELEASE_NODES`/`TERM_NODES`; workers must call `TERM_NODES` before
  exiting — done in their loops), `route_t::MAX_STEP`/`max_used_steps`; the simrandom Mersenne
  state + `random_origin` + `noise_seed` (+`thread_seed` under DEBUG_SIMRAND_CALLS);
  `path_explorer_t::allow_path_explorer_on_this_thread`; the debug-string buffers of
  `koord3d::get_str/get_fullstr` (koord3d.cc) and `koord::get_str/get_fullstr` (koord.cc —
  workers reach them via route-search heuristic warnings); `convoy_summary_compute_thread_local`
  (convoy.cc/h — set around `convoi_t::threaded_step`: while set, the lazy convoy summary getters
  compute into thread_local temporaries instead of the convoy's shared cache, because the main
  thread reads/writes that cache concurrently; values are a pure function of the vehicle set).
- `async_rand_seed` (utils/simrandom.cc) is thread_local: passenger workers' startup
  `setsimrand()` would otherwise write the shared global concurrently (one of the TSan-flagged
  load-time races). It feeds only `sim_async_rand()` (unsynced UI randomness), so per-thread
  streams are semantically fine.
- weg_t private-car route data is double-buffered: `private_car_routes[2][…]` reading/writing
  element; `swap_private_car_routes_currently_reading_element()` only from single-threaded
  context (`karte_t::refresh_private_car_routes`, after suspending the private-car threads).
  Writes go through `private_car_route_map::route_map_mtx` via the backtrace functions and are
  order-independent by construction: each is a pure set union into the tile's own destination
  list, with copy-on-write if that list is shared (a per-list `shared` flag, set only by the
  merge or at load, never cleared between refreshes — an overestimate costs only an occasional
  unnecessary copy). Identical destination lists are merged to share storage by
  `merge_duplicate_destination_lists()`: single-threaded, after the per-step await and once
  per refresh before the swap, processing only the slots written since the last call (a dirty
  list filled under `route_map_mtx`, sorted by tile coordinate before processing so the result
  is identical on every network peer). Stored lists are never freed between refreshes, so way
  deletion mid-cycle needs no bookkeeping; `karte_t::destroy()` clears all of it
  (`clear_transient_state()` — the dirty list holds way pointers, which dangle when a server
  reloads its world in-process on a client join).

## Lock inventory (game code)

- One flag is `std::atomic<bool>` rather than mutex-protected, because workers read it
  outside any mutex window while the main thread writes it: `karte_t::terminating_threads`
  (top-of-loop reads in `check_road_connexions_threaded` vs the write in `destroy_threads()`).
  Further atomics for legitimate cross-window read/write sharing (all single-writer):
  `karte_t::path_explorer_working` (also written by convoy workers via `await_path_explorer` from
  `drive_to`), `karte_t::ticks` (std::atomic<sint64>; the path explorer worker reads it through
  `karte_t::get_ticks()` as the refresh start time while the main thread advances it in
  `karte_t::sync_step`), `convoi_t::state`, `obj_t::flags` (own byte since the owner nibble split),
  `grund_t::flags`, `vehicle_base_t::disp_lane`, `haltestelle_t::resort_freight_info`,
  `leitung_t::net` (std::atomic<powernet_t*> — map-loop workers read/write it under inconsistent
  mutexes during threaded load; the atomic makes the accessor pair race-free regardless).
- Simulation aggregates: `karte_t::private_car_route_mutex` (ERRORCHECK type; route queue, city
  road connexions in route.cc, city-queue bookkeeping in `karte_t::step`/`pause_step`, and the
  whole private-car rendezvous state — publish/claim counters, generation, outstanding-work
  counter, suspend flag — with cond vars `private_car_start_cond`/`private_car_done_cond`), `karte_t::step_passengers_and_mail_mutex` (also
  held around rdwr of `next_step_passenger`/`next_step_mail`), `path_explorer_await_mutex`
  (file-static), `path_explorer_t::compartment_t::pool_mutex` (ex-15 only; routing-search pool batch,
  generation and outstanding-helper counter, with cond vars `pool_start_cond`/`pool_done_cond`
  [CODE ex-15 @ f3be628dc]), `path_explorer_t::compartment_t::limits_mutex` (ex-15; the active and
  local iteration limits, the local-change flag, `use_limits` and the absolute time limits shared
  by the path explorer worker and the main thread's network command processing and GUI
  diagnostics [CODE plus working tree 2026-12-02]), `step_convois_mutex` (simconvoi.cc; schedule/reverse-flag updates from
  `threaded_step` contexts), `weg_t::private_car_route_map::route_map_mtx`, `netlist_mutex`
  (powernet.cc), `load_mutex` (player/simplay.cc, `book_maintenance` and `book_way_length` — both reached from `finish_rd` during the threaded `plans_finish_rd`), `freelist_mutex`
  (dataobj/freelist.cc — every freelist alloc/free, and the map-reader quarantine vectors; tpl/freelist_tpl.h's own mutex code sits
  under a never-defined `MULTI_THREADx` guard and is dead).
- Display/image: simgraph16 `rezoom_img_mutex[MAX_THREADS]` + `recode_img_mutex`; recursive
  `calc_image` mutexes (weg, wayobj, tunnel, bruecke, crossing, leitung2); `height_mutex`
  (simworld.cc, `plans_finish_rd`); gebaeude `sync_mutex`/`add_to_city_mutex`; label
  `add_label_mutex`; leitung2 `verbinde_mutex`/`pumpe_list_mutex`/`senke_list_mutex`.
- Display frame: `hide_mutex` + `hiding_cond`/`waiting_cond` (smart cursor).
- Save/load: `loadsave_mutex`, `readdata_mutex` + `readdata_cond`.

## Known problems

- The path-explorer progress fields read by `gui/display_settings.cc` (`path_explorer_t::processing`,
  `path_explorer_t::current_compartment_category`, `path_explorer_t::current_compartment_class`
  and each compartment's `current_phase`) are written by the path-explorer worker without
  synchronisation. The reads are display-only and every value stays in range, so the worst case is
  a stale or mismatched progress label; the headless TSan smoke fixture does not open the window.
  [CODE plus working tree 2026-12-02]
- Barrier-wait multiplicity ("having two/three of these is intentional") must balance exactly
  across all participants; nothing documents the accounting; fragility evidenced by the deadlock
  family above.
- Await gaps around map operations on master (→ [known-bugs](known-bugs.md) P2):
  `karte_t::enlarge_map`'s live path awaits the path explorer but not the convoy/passenger
  threads before reallocating and swapping the plan arrays; `karte_t::update_map` performs no
  awaits [CODE master @ 5ff46acbe4].
- `stadt_t::private_car_route_finding_in_progress` is written by workers without a mutex,
  persisted, and has no reader — dead state [CODE master @ 78a4bb3b9].
- Comfort routing's stop waiting-count read (`haltestelle_t::get_wait_comfort` ->
  `get_ware_summe`) needs no mutex: every main-thread change to a halt's `cargo` (its
  waiting passenger and goods lists) runs inside `karte_t::step`. That function awaits the path
  explorer at the start of the step and starts it only at the end of the step, after those
  changes; `sync_step` does not load or unload cargo. The explorer's `prepare_goods_list` still
  publishes an empty `cargo` vector from its worker thread while the UI may read the same
  pointer. That is a data race in the C++ memory-model sense; it predates comfort routing and
  is harmless in practice because the published vector is empty. Recorded in
  [comfort-routing](path-explorer-optimisation/comfort-routing.md) [CODE ex-15 @ c1e914343
  plus working tree].
- MSVC "single threaded" configurations compile MT code (Build configuration) — user decision
  2026-09-07: very low priority, leave for now; fix-or-delete undecided
  (→ [known-bugs](known-bugs.md) P4).
- Packed-struct atomics: atomic builtins on members of a `GCC_PACKED` struct are tracked as
  alignment 1, so GCC/clang emit libatomic calls (`__atomic_load_8`/`__atomic_store_8`) for
  word-sized accesses — unlinked (no `-latomic`) and slow. Route word-sized atomic accesses to
  packed-struct members through inline helper functions whose parameters carry natural alignment
  (precedent: `olist_atomic_load_word`/`olist_atomic_store_word` in dataobj/objlist.h).
- Sync-critical caveats (multi-city private-car threading) →
  [sync-and-determinism](sync-and-determinism.md).

## Provenance

Private-car worker sections (worker inventory row, rendezvous protocol, suspension, lifecycle
order, route-map double-buffering, lock inventory entries) verified against
private-car-mt-network @ f69b873ca, 2026-09-16 [CODE; validated by the demo network battery
(30/30 identical per-step route-hash sequences), a loopback client-server run with checklist
comparison every sync step (10,065 steps, zero divergence), gargantuan-fixture A/B runs
(1534/1534 identical), and a green TSan smoke CI run]. The remainder verified against master @
f0263252a [CODE; CI verified green for the TSan and ASan smoke jobs at
that sha, 2026-09-13]. Earlier base: master @ 07ad4ef13 (which includes: the map-reader hardening — objlist seqlock,
freelist reclamation quarantine, step-head `await_convoy_threads`, season-loop reorder, convoy
lifetime awaits, atomic `state`/flags/`disp_lane`/`path_explorer_working`, verified by 26
crash-free byte-identical network smoke runs on the demo fixture where the prior local crash rate
was ~1 in 6; and the load-threading fix — workers created at
the end of `karte_t::load`; atomic `terminating_threads`/`suspend_private_car_routing`;
thread_local `async_rand_seed`; stray-unlock removal;
the `book_way_length` `load_mutex` fix; the step-head city-queue mutex; atomic
`resort_freight_info`). The load-time
TSan race family recorded here before that fix is deleted per the known-bugs rule; history
lives in git. On ex-15 @ 23271d64e plus the working-tree reservation-clearing change, the worker
set, barrier counts, lifecycle calls, feature guards, primitives and thread_local declarations are
structurally the same as recorded here; ex-15's convoy and path-explorer internals differ heavily,
but the threading model does not [CODE ex-15 @ 23271d64e plus working tree].
Simulation-worker threading is Extended-specific ([project-notes](project-notes.md));
display/save-load/map-loop threading predates the fork [PRIOR — coarse; not verified against
Standard sources]. Walkthrough 2026-09-07: rules 3–5, build configuration, primitives, worker
inventory and lifecycle confirmed as recorded (worker/barrier numbers could not be confirmed
from memory — they rest on agent code verification [CODE]); rules 1–2 rewritten from a code
inventory of non-main-thread mutations after a user correction [RECOLLECTION:2026-09-07].

## Performance attribution

Worker-thread CPU shares on the gargantuan fixture (root-frame attribution; method and full
inventory: [performance](performance.md)) [EXECUTION-VERIFIED:2026-09-10 master @ d40847e90]:
main thread 73.9%; `step_passengers_and_mail_threaded` 4.6%;
`display_region_thread` 3.4%; `dr_flush_screen` 2.6%; `step_individual_convoy_threaded` 1.7%;
`check_road_connexions_threaded` 1.5%.

## Open questions

- Passenger/mail generation split: `init_threads()` creates `parallel_operations + 1` worker
  threads (po = `get_parallel_operations()`, normally `num_threads - 1`), numbered 1..po+1, but
  each worker divides the per-step quota (`next_step_passenger`/`next_step_mail`) by po — not
  po+1 — and the remainder and small-quantity fallback branches are assigned to thread number 0,
  which no worker holds (the main thread never generates inside the threaded window). Defect, or
  benign because the quota accumulators self-correct and preserve the long-run generation rate?
  User could not confirm from memory (asked 2026-09-06); verify at triage.
