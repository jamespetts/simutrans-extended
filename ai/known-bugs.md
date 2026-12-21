---
status: draft
verified: ex-15 @ d4be6374b3 (descriptor-name entry removed at d4be6374b3; remaining ex-15 code-inspection entries last re-checked 2026-12-13 at b5b6c1b5da; forum-derived rows unchecked); master rows @ 5ff46acbe4 (including the combobox scrollbar entry added 2026-12-19 and the one-way-sign ownership-check entry reclassified to master 2026-12-19); help-page review defects recorded 2026-12-19; signal connector null-tile, radius-0 signalbox reassignment and signal-connector restore-magic entries removed 2026-12-19; depot assembly Recipient entry removed 2026-12-19; depot-order-mothball test defect entry removed 2026-12-20; Load Height Map entry removed 2026-12-19; settings dialogue labels entry removed 2026-12-19; upgrade-cost monthly-scaling and renewal-cost halving entries removed 2026-12-19; bankruptcy setting typo entry removed 2026-12-19; consist-reversal validity entry removed 2026-12-20 after re-scoping to the window call sites and the fix; vehicle-related help-review UI defects entry removed 2026-12-19; object-information removal-cost sign entry removed 2026-12-19; consist-list No route filter entry removed 2026-12-19; City List faded electricity symbol entry removed 2026-12-19; English UI text defects entry removed 2026-12-20; same-player activation entry removed 2026-12-20; industry-generation dead-code entry removed 2026-12-20; world-generation consumers translation gap entry recorded 2026-12-20; vehicle-orientation GUI checks entry removed 2026-12-20 after the fix; display_filled_circle_rgb entry removed 2026-12-20; gui_table_cell_t::set_flexible width overwrite recorded 2026-12-21; pakset-reported engine defects triaged 2026-12-21 at ex-15 @ 3d9dac5b53, with the air-resistance zero-substitution defect retained in P2 and the journey-time field-width and fuel-charge model questions under Open questions; AddressSanitizer static-initialisation question removed, Linux Squirrel-suite hang at test_player_lines and test_convoy_type_replacement_recipe failure recorded 2026-12-21 at ex-15 @ 8afa7660f8
---
# Known bugs (open only)

Registry of OPEN bugs. Hard rule: only open bugs are listed — when a bug is fixed, its
entry (and any dedicated bug doc) is DELETED; fixed bugs are never kept or moved within
this doc family (rule in [conventions](conventions.md)). Fix history lives in git (`FIX:` commits).
If a bug remains open only on particular branches, describe only its current defect on those
branches. Do not record fixes, fixed-branch comparisons or fix-verification results.

**Trust level (user decision, 2026-09-06):** this doc is NOT user-reviewed and will not be
interactively reviewed: the entries derive from third-party forum reports rather than the
user's own knowledge, and are too numerous to walk through. Consequences:

- Treat every entry as an unverified lead ([FORUM] provenance per the scan note below),
  never as established fact. The implicit `[CODE]` default for untagged prose in a `draft`
  doc does NOT apply to this doc's entries.
- Do not set `status: reviewed` on this doc. Entries gain confidence individually through
  triage against the code (then re-rank, expand, or delete them).

Structure: simple bugs are one table row in the priority sections below; complex bugs get a
detailed entry (or a dedicated doc, `bug-<slug>.md` in `ai/`) plus a row pointing to it.

## Priority scale

- **0 — critical showstopper (reserved):** e.g. startup crash, savegame corruption, network
  desync in live games, data loss.
- **1 — high:** crash, hang/freeze, desync, savegame load failure, live-server problem,
  money duplication/exploit; or a strong candidate to escalate to 0.
- **2 — medium:** real functional defect with gameplay impact, no crash/data loss.
- **3 — low:** minor or UI/diagnostic issue, easy workaround.
- **4 — very low / backlog:** cosmetic, packaging, likely-stale, or in a deprioritised area.

Rank on discovery; re-rank on triage.

## Forum-scan provenance & caveats

- The catalogue was compiled on 2026-09-06 from a full scan of the forum bug board
  [FORUM:https://forum.simutrans.com/index.php/board,152.0.html] (all 7 listing pages),
  filtered to topics whose most recent post is on or after 1 January 2022. Older open
  reports remain on the board but are excluded here to keep the registry small; add them
  individually if triage makes one relevant.
- Open status = board placement: solved reports are moved to the closed board (73), so
  remaining topics are presumed open. NOT individually verified; verify against code when
  triaging.
- Ranks are provisional: assigned from topic titles and metadata only; thread bodies were
  not read. Descriptions are the topic titles. Re-rank and expand on triage.
- Excluded: guidance/meta stickies, moved-topic redirects, junk posts, OTRP-fork-specific
  reports, patch/pull-request threads, pure question threads.

## Detailed entries

### Await gaps around map operations on master — priority 2

- `karte_t::enlarge_map` (live caller: `enlarge_map_frame_t` in gui/enlarge_map_frame_t.cc)
  disables interrupts and awaits the path explorer, but does not await the convoy or
  passenger/mail threads before reallocating and swapping `plan`/`grid_hgts`/`water_hgts`;
  convoy workers started at the end of the previous step are awaited only at the start of the
  next step, so overlap is not excluded by the code [CODE master @ 5ff46acbe4].
- `karte_t::update_map` performs no awaits (live caller: `tool_rotate90_t::init` in simtool.cc,
  after `karte_t::rotate90` has already awaited all threads); it recalculates images and no
  concurrent writer of the same image fields was found, but this is not exhaustively proven
  [CODE master @ 5ff46acbe4].
- Enlarge-map is UI-disabled in network mode, so network exposure would need a future non-UI code
  path (→ [sync-and-determinism](sync-and-determinism.md)); single-player exposure is a
  crash/corruption risk. Re-rank 1 if triage shows a sync-critical or live crash path.

### threads = 1 crashes multi-threaded builds on master (divide by zero) — priority 2

- On master, with simuconf `threads = 1` on a MULTI_THREAD build,
  `karte_t::get_parallel_operations()` (simworld.cc) returns `env_t::num_threads - 1` = 0 (on a
  network server, load sets `parallel_operations` to 0, so the num_threads-derived value is
  used), but `init_threads()` still creates workers. `step_passengers_and_mail_threaded` divides
  `next_step_passenger` by `get_parallel_operations()` [CODE master @ 5ff46acbe4].
- The passenger-generation division runs every step, so a worker reaching it crashes with
  0xC0000094 (integer divide by zero).
- Ranked 2 rather than the scale default of 1 for crashes: the trigger requires the non-default
  `threads = 1` setting on a multi-threaded build (default 4; non-MT builds force 1 but take the
  `#ifndef MULTI_THREAD` path and are unaffected). Re-rank to 1 if threads=1 on MT builds is
  considered a supported configuration.

### Halt connexions skipped on load when goods categories change on master — priority 2

- `haltestelle_t::rdwr` (simhalt.cc) sets `path_explorer_t::set_must_refresh_on_loading()`
  when the saved `iteration_limit` differs from the current pakset. The comment states the data
  must still be read to advance the file position, but the loading branch reads
  `connexions_map_count` and the connexion entries only when
  `path_explorer_t::get_must_refresh_on_loading()` is false [CODE master @ 5ff46acbe4].
- Consequence: file position desynchronises for all data after halts (convoys, players,
  finance history, path explorer, private-car queue) whenever the pakset's goods
  categories or classes changed since saving. Symmetric across peers with identical
  file and pakset, so not a network join vector; single-player load corruption.

### Server ignores nettool shutdown for 30+ minutes on the gargantuan fixture — priority 2

- Loading bb-10-sep-2023.sve (the performance-suite fixture) as a loopback server and issuing an
  authenticated nettool shutdown: the shutdown is *accepted* (nettool exits 0) but the game kept
  simulating for 34+ minutes afterwards (window live, one core pinned) until killed
  [EXECUTION-VERIFIED:2026-09-10]. demo.sve exits cleanly in 15 s under the same procedure.
- Hypothesis: a very long post-load server step (the mass reroute wave after loading this save —
  see [performance](performance.md)) delays the quit check — UNVERIFIED.
- Production relevance: shutdown/save latency on rotation of very large server saves. Also blocks
  any clean-exit automation against this fixture; kill-based capture is unaffected.
- nettool itself works (mingw build, auth + shutdown verified on demo.sve)
  [EXECUTION-VERIFIED:2026-09-10].

### MSVC "single threaded" configurations silently compile multi-threaded — priority 4

- "Release (single threaded)|x64" defines `MULTI_THREAD=0` and "Debug (single threaded new)|x64"
  defines plain `MULTI_THREAD`; all code guards are `#ifdef MULTI_THREAD`, so both silently
  compile the multi-threaded code (Simutrans-Extended.vcxproj) [CODE master @ 78a4bb3b9].
- User decision 2026-09-07: leave unfixed for now — very low priority; fix-or-delete undecided
  [RECOLLECTION:2026-09-07] (→ [threading](threading.md)).

### recalc_transitions climate-byte data race (TSan mapgen) — priority 3

- `karte_t::recalc_transitions_loop` calls `karte_t::recalc_transitions` under `world_xy_loop`;
  `karte_t::recalc_transitions` reads neighbouring tiles' `planquadrat_t::climate_data` byte via
  `get_climate()` (simplan.h:129, neighbour read at simworld.cc:11571) while another slice's worker
  read-modify-writes the same byte via `set_climate_transition_flag()` (simplan.h:146, own-tile
  write at simworld.cc:11601); `grund_t::calc_image()`'s neighbour-climate reads
  (boden/grund.cc:1264) share the exposure. Root cause: climate (bits 0-2), transition flag (bit 3)
  and corners (bits 4-7) share one `uint8` (simplan.h:49), so the `world_xy_loop` callback writes
  state other slices read — violating the map-loop invariant (→ [threading](threading.md)). Same
  code on both branches [CODE ex-15 @ b5b6c1b5da; CODE master @ 0e5d0be48].
- Observed as an intermittent TSan-smoke failure (mapgen `small-s5` abort after 3 race
  reports; neighbouring runs with identical code go green — timing-dependent row-boundary
  overlap). Value-benign in practice: the writer preserves the climate bits, per-tile results
  are deterministic, and the race cannot deadlock (no waits, locks, or control-flow dependence
  in the callback); non-sanitizer builds are unaffected. Only the non-blocking TSan job fails.
- Open questions: (1) whether to fix at all — removes UB and CI noise, but the defect is
  benign and the failing gate is non-blocking; (2) if so, how — Option A: serialize the two
  `world_xy_loop(&karte_t::recalc_transitions_loop, 0)` calls (simworld.cc:3344 new-world
  path, simworld.cc:10652 old-save load path; ~5 lines, strictly fewer threaded moving parts)
  vs Option B: two-phase parallel compute/apply (keeps parallelism but is complicated by
  `calc_image()`'s own neighbour reads, which would need snapshot plumbing or a serial apply).

### Service-frequency cache keys keep only the low 8 bits of the halt ID on master — priority 2

- `haltestelle_t::service_frequency_specifier` (simhalt.h) stores the destination halt ID in
  `uint8 y`, but halt IDs are 16-bit. Each halt's `service_frequencies` cache is therefore keyed
  by (category, destination ID mod 256), so destinations whose IDs share a low byte share one
  cached service frequency. `ALWAYS_CACHE_SERVICE_INTERVAL` is defined, so the cache is used
  [CODE master @ 6194cd341].
- Effect on routing: when a halt pair has no waiting-time samples, `get_average_waiting_time`
  estimates the wait as half the service frequency from `get_service_frequency`, which can
  return another destination's cached value. The path explorer's connexion rebuild uses this
  fallback for connexion weights.
- The cache is not saved (`haltestelle_t::rdwr` clears it) and is filled lazily, including through
  the connexion rebuild's fallback. Which colliding destination's value is stored depends on query
  order after loading, so save/reload or resuming a rebuild can change route results.
- Every peer saves and reloads when a client joins (`nwc_sync_t`). Peers that execute the same
  query order keep identical caches, while a peer that continues without reloading can diverge.

### `meters_per_tile` changes do not invalidate saved route data — priority 2

- `settings_t::parse_simuconf` can set `meters_per_tile` (from `meters_per_tile` or the legacy
  `distance_per_tile` key), and the load-time simuconf override block in
  `karte_t::rdwr_gamestate` applies it after `settings.rdwr(file)`. `karte_t::rdwr_gamestate`
  then calls `karte_t::set_scale()` unconditionally, and `settings_t::set_meters_per_tile`
  notifies the live world, so the process-global object descriptors and settings-derived
  values follow the loaded scale [CODE ex-15 @ b5b6c1b5da]. Descriptor scaling:
  [scale-factoring](scale-factoring.md#descriptor-scaling). `set_scale()` does not, however,
  request a path-explorer refresh.
- The path explorer tables are loaded later by `path_explorer_t::rdwr` and are reused as-is
  when their saved `refresh_requested` flag is false. Their times were computed under the scale
  in force when the tables were built (walking times from
  `walking_time_tenths_from_distance`, journey times from the connexion rebuild), so they stay
  at that scale. The comfort-routing load hook compares only the comfort model, so a
  scale-only override does not trigger it
  [CODE ex-15 @ b5b6c1b5da].
- The settings window's "Simuconf.tab" and "Default.sve" resets replace the live settings and
  then call `karte_t::set_scale()` (as does the window's close action), so the descriptors are
  re-derived when the reset changes `meters_per_tile` [CODE ex-15 @ b5b6c1b5da]. A reset can
  still change the scale to the `settings_t` constructor default 250 when the simuconf does
  not set `meters_per_tile` or `distance_per_tile`; the descriptors follow, but the route
  tables do not.
- Effect: route times and next-transfer choices continue to reflect the old scale while
  vehicle movement and other scale-derived values use the new scale. The descriptors and
  monthly figures are consistent with the live settings. No crash or save corruption is known.
- To investigate / decide: whether `meters_per_tile` should be changeable for an existing
  world at all. It feeds distance, speed and walking-time calculations, descriptor scaling,
  the goods multiplier, cost and maintenance scaling, and route recording; the full set of
  caches derived from it has not been audited. Candidate remedies are (a) reject or ignore
  `meters_per_tile` changes in the load-time override and the settings-frame reset for an
  existing world, or (b) request a path-explorer refresh and audit every scale-derived cache
  whenever it changes. The descriptor scaling itself is now handled at all of these entry
  points. This needs a user decision; recorded 2026-11-11 during the comfort-routing load-hook
  review.
- Ranked 2: real functional defect with gameplay impact, no crash or data loss. On the load
  path the trigger requires the save's stored scale to differ from the world it replaces, or
  an enabled simuconf override that changes it (the shipped game config disables the overrides
  with `pak_overrides_savegame_settings = 0`); the settings-window reset path can change the
  scale to the constructor default 250 even without such a key.

### `float32e8_t` numeric edge cases — priority 3

- **Negative shift in `exp2()` on master.** `float32e8_t::exp2()` (utils/float32e8_t.cc) logs
  an error when `e > EXPONENT_BITS` (10) but continues, then computes
  `sint16 e1 = e > 0 ? m >> (32 - e) : 0`. For `33 <= e <= 1023` the shift count is negative,
  which is undefined behaviour; for `11 <= e <= 32` the shift is defined but outside the
  documented input range. `exp2()` is reached through `float32e8_t::pow` from `signed_power` in
  `convoy_t::calc_max_physical_speed`; the argument is `expo * log2(base)`, and normal convoy
  values keep it below about 25, so no trigger has been demonstrated. Latent undefined behaviour
  in a hot physics path [CODE master @ 5ff46acbe4].
- **Non-canonical zero from `operator /`.** When the numerator's mantissa is zero and the
  divisor's is not, `operator /` takes the normal path and returns a value with `m == 0` but an
  arbitrary exponent and sign. `is_zero()` still reports zero, but `operator ==` compares `m`,
  `e` and `ms`, so the quotient can compare unequal to `float32e8_t::zero`.
  `convoy_t::calc_move` (convoy.cc) uses `== float32e8_t::zero` for its `bf`, `speed_ratio` and
  `fvsoll` "calculate once" guards; a non-canonical zero causes a repeated calculation, not a
  different numeric result. No gameplay effect is known [CODE ex-15 @ 1ddc256].
- **Exponent narrowing.** `operator *` and `operator /` assign `e ± x.e` (an `int` expression)
  to the `sint16` member `r.e`. With valid exponents (-1023..1023) the value is -2046..2046 and
  fits. Values outside that range require a corrupt saved exponent; the conversion is then
  implementation-defined, not undefined. `r.e++` on the quotient path is bounded by the
  following `MAX_EXPONENT` check. Robustness only [CODE ex-15 @ 1ddc256].

## P0 — critical showstoppers

None assigned. Desync/crash entries in P1 are candidates for escalation to 0 if triage
confirms they affect current builds in live games.

## P1 — high

| Forum report | Last active | Notes |
|---|---|---|
| Route unreservation reads beyond the way list on master (not a forum report: code triage) | — | `unreserve_route_threaded` (simworld.cc) computes `weg_t::get_all_ways_count() - 1` before checking for an empty list, and its per-worker end is `min((thread_number + 1) * fraction - 1, max_count)`; when the way count is not greater than `karte_t::get_parallel_operations()`, `fraction` is 0 and the subtraction underflows. `min` narrows the unsigned value to `int`, so the bound becomes `UINT32_MAX`; `convoi_t::unreserve_route_range` (simconvoi.cc) then indexes `weg_t::get_alle_wege()` through that end without bounding it by the live vector size. |
| First-join desync then clean rejoin (not a forum report: investigation 2026-09-30; see also 22203 below) | — | detailed investigation → [bug-first-join-desync](bug-first-join-desync.md); isolated to single-convoy speed divergence 3 frames after unpause; cause not yet isolated |
| ["Lost synchronisation with server" report thread](https://forum.simutrans.com/index.php/topic,20355.0.html) | 2024 | sticky umbrella thread for desync reports; triage individual cases |
| ["Wrong theme loaded" crash on start](https://forum.simutrans.com/index.php/topic,24061.0.html) | 2026 | startup crash; candidate 0 if reproducible on current builds; see also 21907 |
| [Crash while modifying line](https://forum.simutrans.com/index.php/topic,23706.0.html) | 2026 | |
| [Corrupted save game](https://forum.simutrans.com/index.php/topic,23613.0.html) | 2025 | candidate 0 if reproducible |
| [B-B crashes when two people are chatting simultaneously](https://forum.simutrans.com/index.php/topic,23625.0.html) | 2025 | live Bridgewater-Brunel server crash; candidate 0 if still occurring |
| [Fails to run with 'No fonts found!' error](https://forum.simutrans.com/index.php/topic,23403.0.html) | 2025 | startup failure; platform scope unverified |
| [All industries lose connections without warning, usually a crash after](https://forum.simutrans.com/index.php/topic,22871.0.html) | 2024 | data loss + crash |
| [Strange behaviour possibly causing desync](https://forum.simutrans.com/index.php/topic,22405.0.html) | 2024 | desync |
| [[734f8e3] Desync immediately first time try to join the server](https://forum.simutrans.com/index.php/topic,22203.0.html) | 2024 | desync |
| [Thread deadlocks](https://forum.simutrans.com/index.php/topic,23021.0.html) | 2024 | threading family; three mechanisms eliminated since: load-time races corrupting private-car barrier accounting (load-race fix), convoy workers racing the sync step (map-reader hardening 2026-09-13), and unrestorable private-car counters from a corrupt save deadlocking the first step's await (load-time validation [CODE master @ 1b0aa7159]) — if deadlocks persist on the server, the barrier-accounting fragility (→ [threading](threading.md) known problems) is the remaining documented suspect; the corrupt-counter writer fault (wild write vs external damage) is deferred to ASan |
| [Game crashes when trying to upgrade Merchant Navy class through replace function](https://forum.simutrans.com/index.php/topic,22385.0.html) | 2024 | |
| [Listserver unavailability causes online game freezes](https://forum.simutrans.com/index.php/topic,22278.0.html) | 2023 | master only: `karte_t::announce_server()` posts synchronously on the main loop, so an unavailable list server can stall the game |
| [[ex-15] Crash when loading saved game saved with ex-15 branch](https://forum.simutrans.com/index.php/topic,22201.0.html) | 2023 | ex-15 branch |
| [Potential crash when editing line while line management window is open](https://forum.simutrans.com/index.php/topic,21917.0.html) | 2022 | |
| [Intermittent hangup when clicking on minimap](https://forum.simutrans.com/index.php/topic,21927.0.html) | 2022 | |
| [Crashes when deleting dead-end road](https://forum.simutrans.com/index.php/topic,22037.0.html) | 2022 | |
| ["Wrong theme loaded" crash at startup](https://forum.simutrans.com/index.php/topic,21907.0.html) | 2022 | likely same family as 24061 |
| [[ex-15] Hovering over the "move signals" button crashes the game](https://forum.simutrans.com/index.php/topic,21714.0.html) | 2022 | ex-15 branch |

| [[assert] factorylist_stats_t.cc assert(max_capacity>0)](https://forum.simutrans.com/index.php/topic,21535.0.html) | 2022 | |
| [Crashes related to road vehicle routing](https://forum.simutrans.com/index.php/topic,21491.0.html) | 2022 | |

## P2 — medium

| Forum report | Last active | Notes |
|---|---|---|
| Squirrel scenario suite hangs at `test_player_lines` on Linux headless builds (not a forum report: execution 2026-12-21) | — | Both `run-tests-asan-ubsan` and `run-tests-tsan` in `Automated Tests` run 50872034321 print `[44/93] test_player_lines` and then produce no further output; `scripts/run-automated-tests.sh` reports a 600-second timeout and kills the still-running game (ASan job step exit 124; TSan job step exit 1). No AddressSanitizer or ThreadSanitizer report appears. `tests/tests/test_player.nut:166` calls `player_x.create_line(wt_road)`, which returns `call_tool_init` from `player_create_line()` (`script/api/api_player.cc:199`); the Squirrel VM suspends until the queued tool command returns a result. The clean Windows `Debug|x64` ASan build completes test 44 and stops at test 88 under both `-set_workdir -singleuser` and `-use_workdir`. Blocks the Squirrel scenario suite on Linux. [CODE ex-15 @ 8afa7660f8; EXECUTION-VERIFIED:2026-12-21] |
| `vehicle_desc_t::get_air_resistance()` replaces explicit zero with the waytype default (not a forum report: code inspection 2026-12-08, re-checked 2026-12-21) | — | The writer stores `air_resistance=0` when the pak sets that key, and the reader stores the decoded value directly, but `descriptor/vehicle_desc.h:1519` returns `get_air_default(wtyp) * float32e8_t::centi` whenever `air_resistance.is_zero()`. An unpowered cargo hold or zero-length compartment therefore cannot declare zero quadratic drag: on `water_wt` each such section adds `25.0 N/(m/s)^2` to the consist's `cf_all` (`convoy.cc:156-179`). The comment in `get_air_resistance()` cites a divide by zero in `convoy_t::calc_max_physical_speed()`, which solves the speed by bisection without dividing by the drag coefficient. Pak128.Britain-Ex writes `air_resistance=1` on its water holds and two Garratt middle sections as a workaround. [CODE ex-15 @ 3d9dac5b53] |
| Newly created convoys can read an uninitialised arrival time on master (not a forum report: code inspection 2026-11-13) | — | `convoi_t::init()` does not initialise `convoi_t::arrival_time`; `convoi_t::check_departure()` and the `EDIT_SCHEDULE` path read that member, so a newly created convoy that reaches either path before `laden()` assigns it has undefined behaviour [CODE master @ 5ff46acbe4] |
| `meters_per_tile` changes do not invalidate saved route data (not a forum report: code inspection 2026-11-11) | — | detailed entry above; load-time simuconf override leaves the path explorer tables at the old scale; the settings-window reset and close call `karte_t::set_scale()`, which re-derives descriptors but does not refresh the path explorer route tables, and a reset can change the scale to the `settings_t` default (250 m/tile) when the simuconf sets neither `meters_per_tile` nor `distance_per_tile`; possible remedy is to disallow changing the scale for an existing world |
| Service-frequency cache keys keep only the low 8 bits of the halt ID on master (not a forum report: code inspection) | — | detailed entry above; colliding destination IDs produce incorrect waiting-time fallbacks and query-order-dependent route results |
| Halt connexions skipped on load when goods categories change on master (not a forum report: code inspection 2026-09-30) | — | detailed entry above; load corruption when pakset categories change; symmetric, not a join vector |
| threads = 1 crashes multi-threaded builds on master (divide by zero) (not a forum report: found during determinism triage 2026-09-13) | — | detailed entry above; master only; non-default config only |
| Industry density cap fails open when actual exceeds target on master (not a forum report: code inspection 2026-12-08) | — | master only: unsigned subtraction `get_target_industry_density() - get_actual_industry_density()` wraps in `factory_builder_t::increase_industry_density`, so `do_not_add_beyond_target_density` stops bounding; detailed entry → [bug-industry-generation](bug-industry-generation.md) |
| Await gaps around map operations on master (not a forum report: code triage) | — | detailed entry above; `karte_t::enlarge_map` does not await the convoy or passenger/mail threads before reallocating the map arrays, and `karte_t::update_map` performs no awaits; single-player crash/corruption risk |
| Server ignores nettool shutdown for 30+ minutes on the gargantuan fixture (not a forum report: execution 2026-09-10) | — | detailed entry above; nettool reports success but the loopback server keeps simulating for 34+ minutes; blocks clean-exit automation on that save |
| [Bug with replacing signals](https://forum.simutrans.com/index.php/topic,23958.0.html) | 2026 | |
| [48,000 jobs and no production](https://forum.simutrans.com/index.php/topic,23771.0.html) | 2026 | industry simulation |
| ["Passengers intended for a building that has been deleted" warning](https://forum.simutrans.com/index.php/topic,23862.0.html) | 2026 | |
| [No signal at station leads to 1km/h trains](https://forum.simutrans.com/index.php/topic,23852.0.html) | 2026 | |
| [Pax stay on train](https://forum.simutrans.com/index.php/topic,23727.0.html) | 2025 | |
| [Industries don't consume electricity](https://forum.simutrans.com/index.php/topic,23649.0.html) | 2025 | |
| [Island town spreading to far away shore](https://forum.simutrans.com/index.php/topic,23614.0.html) | 2025 | town growth |
| [Underground waterway tunnels](https://forum.simutrans.com/index.php/topic,23481.0.html) | 2025 | |
| [City growth behaving erratically with altered settings](https://forum.simutrans.com/index.php/topic,23419.0.html) | 2025 | |
| [After demolishing underground signal cabins, you can't restore the land](https://forum.simutrans.com/index.php/topic,23199.0.html) | 2024 | |
| [Zero goods in Stops list](https://forum.simutrans.com/index.php/topic,23082.0.html) | 2024 | |
| [2 speed limit bugs: mothballed roads or railways; and fords](https://forum.simutrans.com/index.php/topic,22440.0.html) | 2024 | |
| [Feedback on "Upgrade" fix](https://forum.simutrans.com/index.php/topic,22841.0.html) | 2024 | verify what residual defect remains |
| [[pak192.comic.ext] Trains running at 1 km/h even in track circuit block mode](https://forum.simutrans.com/index.php/topic,22155.0.html) | 2024 | pakset context; may be code-level |
| [Unexpected/incorrect wait times at airports](https://forum.simutrans.com/index.php/topic,22448.0.html) | 2023 | |
| [Pricing is confused](https://forum.simutrans.com/index.php/topic,22442.0.html) | 2023 | |
| [Erratic behavior with "cannot delete public way without diversionary route"](https://forum.simutrans.com/index.php/topic,22441.0.html) | 2023 | |
| [Rail vehicles in drive-by-sight reserve junctions unnecessarily far in advance](https://forum.simutrans.com/index.php/topic,22312.0.html) | 2023 | |
| [Roads cannot be autobuilt up elevated slopes](https://forum.simutrans.com/index.php/topic,22417.0.html) | 2023 | |
| [Coupling constraint issues with locomotives](https://forum.simutrans.com/index.php/topic,22334.0.html) | 2023 | |
| [Rivers with public right of way cannot be upgraded to canals](https://forum.simutrans.com/index.php/topic,21005.0.html) | 2023 | |
| [Can't build underground signalboxes](https://forum.simutrans.com/index.php/topic,19461.0.html) | 2023 | |
| [Reloading changes convoy reversing/shunting behaviour](https://forum.simutrans.com/index.php/topic,22310.0.html) | 2023 | save/load consistency |
| [Maximum in transit can be zero](https://forum.simutrans.com/index.php/topic,19947.0.html) | 2023 | |
| [Clicking "replace" in the vehicle window immediately deducts cost of new vehicle](https://forum.simutrans.com/index.php/topic,22206.0.html) | 2023 | |
| [Building and removing crossing with tram track results in different maintenance](https://forum.simutrans.com/index.php/topic,22073.0.html) | 2023 | |
| [Vehicles not following waypoints in order](https://forum.simutrans.com/index.php/topic,22126.0.html) | 2022 | |
| [Can't delete stop if foreign tram tracks present](https://forum.simutrans.com/index.php/topic,21711.0.html) | 2022 | |
| [Electricity networks are buggy](https://forum.simutrans.com/index.php/topic,21713.0.html) | 2022 | |
| [Building convoys in depot shows/hides vehicles randomly](https://forum.simutrans.com/index.php/topic,21637.0.html) | 2022 | |
| ["End of signalling" signs cause 1km/h and bugged drive-by-sight mechanics](https://forum.simutrans.com/index.php/topic,21693.0.html) | 2022 | |
| [Signal reservations not clearing](https://forum.simutrans.com/index.php/topic,21797.0.html) | 2022 | |
| [Fruits refuse initially to fully load on convoy from orchard](https://forum.simutrans.com/index.php/topic,21862.0.html) | 2022 | |
| [Max Intransit off by consumption factor](https://forum.simutrans.com/index.php/topic,21829.0.html) | 2022 | |
| [Some small producers fail to deliver goods to the stations](https://forum.simutrans.com/index.php/topic,21671.0.html) | 2022 | |
| [New market without any suppliers](https://forum.simutrans.com/index.php/topic,21815.0.html) | 2022 | |
| [Fishing port and docks do not interact as expected](https://forum.simutrans.com/index.php/topic,21796.0.html) | 2022 | |
| [Can make signal box partly overlap rails](https://forum.simutrans.com/index.php/topic,19027.0.html) | 2022 | |
| [Docking at wrong port](https://forum.simutrans.com/index.php/topic,21724.0.html) | 2022 | |
| [Trains ignoring or forgetting about token block/single staff signalling](https://forum.simutrans.com/index.php/topic,21689.0.html) | 2022 | |
| [The market has too much power](https://forum.simutrans.com/index.php/topic,21692.0.html) | 2022 | economy simulation |
| [Calculation of "max. comfortable journey time" when comfort is 240 or more](https://forum.simutrans.com/index.php/topic,21697.0.html) | 2022 | |
| [Bridges and roads autobuild inappropriately](https://forum.simutrans.com/index.php/topic,21675.0.html) | 2022 | |
| [Builder's Yards and Quarries](https://forum.simutrans.com/index.php/topic,21666.0.html) | 2022 | title vague; verify content on triage |
| [Makeobj Extended doesn't run](https://forum.simutrans.com/index.php/topic,21635.0.html) | 2022 | makeobj tool |
| [Line colours depend on SDL2 (was: command line server build failed)](https://forum.simutrans.com/index.php/topic,21452.0.html) | 2022 | two issues in one thread |
| [Discrepancies in calc_adjusted_monthly_figure](https://forum.simutrans.com/index.php/topic,21443.0.html) | 2022 | statistics |
| [Multitile signalbox refuses to be built on artificial flat slopes](https://forum.simutrans.com/index.php/topic,21429.0.html) | 2022 | |
| [Overtaking algorithm is broken at a railroad crossing](https://forum.simutrans.com/index.php/topic,21030.0.html) | 2022 | |
| [Choose Sign sends train to occupied platform (reproducible)](https://forum.simutrans.com/index.php/topic,21151.0.html) | 2022 | reported reproducible |

## P3 — low

| Forum report | Last active | Notes |
|---|---|---|
| Squirrel scenario test `test_convoy_type_replacement_recipe` fails with recipe length 3 (not a forum report: execution 2026-12-21) | — | `tests/tests/test_replacement.nut:127` asserts that replacing the coach by type returns a two-vehicle replacement recipe (locomotive and target type) but receives three descriptors (`'3 == 2'`). `find_replacement_test_vehicles()` selects `target` as the first available rail vehicle whose name differs from the coach and whose `get_successors().len() == 0`; `get_successors()` (`script/api/api_obj_desc.cc:354`) returns trailer entries only. A target that has a compulsory preceding vehicle and no trailers yields two descriptors from `get_compulsory_coupling_chain()` (`simdepot.cc:113`): the preceding vehicle and the target. `build_type_replacement_recipe()` (`simdepot.cc:156`) substitutes both for the coach, so the result has three descriptors: the locomotive, the target's compulsory preceding vehicle and the target. The suite (`tests/scenario.nut`) stops at test 88 of 93 under a clean `Debug|x64` build against the `pak128.Britain-Ex` pakset; no AddressSanitizer report occurs. Test fixture or assertion correction required. [CODE ex-15 @ 50d8379372; EXECUTION-VERIFIED:2026-12-21] |
| `float32e8_t` numeric edge cases (not a forum report: code inspection 2026-11-24) | — | detailed entry above; negative shift in `exp2()` on master, non-canonical zero from `operator /`, and exponent narrowing with corrupt saved exponents; no demonstrated trigger with valid pak/save values |
| Toolbar scroll arrows are not clickable (not a forum report: third-party usability transcript) | — | `gui/tool_selector.cc`: `tool_selector_t::draw` draws `gui_theme_t::arrow_button_left_img`, `arrow_button_right_img`, `arrow_button_up_img` and `arrow_button_down_img`; `tool_selector_t::infowin_event` handles dragging and icon hits only, so a click on an arrow activates the icon under it, and wheel events are not handled. Workaround: drag the toolbar. Proposed change and context → [gui/usability-considerations](gui/usability-considerations.md) [CODE ex-15 @ b5b6c1b5da] |
| Combobox dropdown popups can show both scrollbars on master (not a forum report: code inspection 2026-12-19) | — | On master, `gui_combobox_t` (gui/components/gui_combobox.cc) opens its `gui_scrolled_list_t droplist` at the closed box's width in `gui_combobox_t::infowin_event`. `gui_combobox_t::get_min_size` derives that closed width from `droplist.get_min_size()`, which is `gui_scrollpane_t::get_min_size`; because `get_min_scroll_size()` is (0,0) for the list's row container, that function reports only the scrollbars' minimum sizes and ignores the labels. The row container is wider than the popup, so `gui_scrollpane_t::set_size` shows the horizontal bar, whose deduction from the client height then makes the vertical bar visible; each bar makes the other more likely. The items stay selectable, so this is a display defect only [CODE master @ 5ff46acbe4] |
| recalc_transitions climate-byte data race (not a forum report: TSan CI triage) | — | detailed entry above; both branches; intermittent non-blocking-TSan failure only, value-benign, cannot deadlock; whether/how to fix open |
| Walking connexion replaced by a slower line connexion on master (not a forum report: code inspection) | - | The halt's runtime `connexions_map` deduplication compares `journey_time` alone, so a line whose ride is shorter than the walk replaces the walking connexion even when waiting makes it slower door to door; `get_preferred_line` and `starte_mit_route` then make passengers wait for the line. [CODE master @ 6194cd341]; gameplay impact not measured |
| MSVC "single threaded" configurations compile multi-threaded code (not a forum report) | — | found by code inspection 2026-09-06 [CODE master @ 78a4bb3b9]: Simutrans-Extended.vcxproj "Release (single threaded)\|x64" defines `MULTI_THREAD=0`, "Debug (single threaded new)\|x64" defines plain `MULTI_THREAD`; all guards are `#ifdef`, so both build MT code — misleads debugging/bisection. Details → [threading](threading.md) |
| `gui_table_cell_t::set_flexible()` writes a boolean into the label width (not a forum report: code inspection 2026-12-21) | — | `gui_table_cell_t::set_flexible(bool horizontally, bool vertically)` (gui/components/gui_table.h) assigns `fixed_width = !horizontally` and `fixed_height = !vertically`. `gui_table_cell_t` declares no `fixed_width` member, so the assignment writes the inherited `gui_label_t::fixed_width`, which is a pixel width: `set_flexible(false, ...)` sets the cell's minimum width to one pixel, and `set_flexible(true, ...)` sets it to zero. The vertical flag is likewise written to the width value, so vertical flexibility never changes. Current callers pair `set_flexible(false, ...)` with `set_fixed_width()`, which overwrites the value, so the defect is latent. A caller that needs a fixed width must use `gui_label_t::set_fixed_width()`; the vertical flag has no correct behaviour [CODE ex-15 @ b57a988cd6] |
| Depot livery selector retains schemes from earlier vehicle lists (not a forum report: code inspection 2026-12-21) | — | `gui_convoy_assembler_t::clear_vectors()` (gui/components/gui_convoy_assembler.cc) does not clear `livery_scheme_indices`, and `gui_convoy_assembler_t::build_vehicle_lists()` only appends scheme indices that are not already contained. A livery scheme available for a vehicle listed earlier therefore stays in the selector after a filter change leaves only vehicles with no matching livery, so the selector offers a choice that no listed vehicle can use [CODE ex-15 @ 8afa7660f8] |
| [UI: can't jump to stop from Stops list](https://forum.simutrans.com/index.php/topic,23391.0.html) | 2025 | |
| [Minimum loading percentage display in schedule UI](https://forum.simutrans.com/index.php/topic,22781.0.html) | 2024 | |
| [Bug in Listbox when changing schedules](https://forum.simutrans.com/index.php/topic,22202.0.html) | 2023 | |
| [Minimap panning movement is weird](https://forum.simutrans.com/index.php/topic,21688.0.html) | 2022 | |
| [Icons in convoy list are gone](https://forum.simutrans.com/index.php/topic,21690.0.html) | 2022 | |
| [No "No Route" warnings if problem with low bridges](https://forum.simutrans.com/index.php/topic,21725.0.html) | 2022 | missing diagnostic |
| [Illegal teleport pedestrian](https://forum.simutrans.com/index.php/topic,19106.0.html) | 2022 | |
| [Available Vehicles List does not correctly filter vehicles by traction type](https://forum.simutrans.com/index.php/topic,21559.0.html) | 2022 | |
| [Unable to compile Extended in Arch's MinGW cross-compilation toolchain](https://forum.simutrans.com/index.php/topic,21401.0.html) | 2022 | likely stale — CI MinGW builds pass; verify |
| [The lines of the combobox collapse and overlap in one line](https://forum.simutrans.com/index.php/topic,21776.0.html) | 2022 | |
| [Line Management Charts — wrong maximum numbers](https://forum.simutrans.com/index.php/topic,21691.0.html) | 2022 | |
| Factory Legend goods filter is disabled for Passengers (not a forum report: help review 2026-12-19) | — | `gui/factory_legend.cc` tests `!old_catg_index` as "no filter", but the Passengers category `INDEX_PAS` is 0, so selecting Passengers turns off greying and Hide mismatch for every category. [CODE ex-15 @ 474998b59d] |
| Freeplay button loses its scenario condition on redraw (not a forum report: help review 2026-12-19) | — | `gui/player_frame_t.cc` `draw()` overwrites the scenario condition on the Freeplay button. [CODE ex-15 @ 474998b59d] |
| One-way sign lane settings lack an ownership check on master (not a forum report: help review 2026-12-19) | — | On master, `tool_change_roadsign_t::init` (`simtool.cc`) does not check ownership before changing a one-way sign's lane settings. [CODE master @ 5ff46acbe4] |

## P4 — very low / backlog

| Forum report | Last active | Notes |
|---|---|---|
| [Heavy steel elevated support icon flickers on zooming](https://forum.simutrans.com/index.php/topic,22186.0.html) | 2023 | |
| [Duplicate drawing in the depot dialog](https://forum.simutrans.com/index.php/topic,21214.0.html) | 2022 | |
| [Date format setting is not reflected in some dialogs](https://forum.simutrans.com/index.php/topic,21502.0.html) | 2022 | |
| [Can break the slope (shore) texture](https://forum.simutrans.com/index.php/topic,21425.0.html) | 2022 | |
| [Erroneous commit tag in game window](https://forum.simutrans.com/index.php/topic,21100.0.html) | 2022 | |
| [Padded city chart numbers (jobs/visitor demand)](https://forum.simutrans.com/index.php/topic,21236.0.html) | 2022 | |
| Dead/broken container utilities in tpl/ (not a forum report: code inspection 2026-09-07) | — | koord_pair_hashtable_tpl: `comp()` returns bool (violates the hashtable diff contract → wrong "absent" results) and its companion iterator class cannot compile; quickstone_tpl `(T*,bool)` ctor scan loop increments instead of decrements (both unused); freelist_tpl/freelist_iter_tpl unused, iter variant uncompilable. Fix-or-delete undecided (→ [utilities](utilities.md)) [CODE master @ d91fc8fce] |
| Profiling suite `-LineFilter` produces an empty line section (not a forum report: execution 2026-11-24) | — | A comma-separated `-LineFilter` value passed through `powershell -File` produces an empty line section; the observed symptom is consistent with `etl-lines.exe` receiving one unmatched filter string. Workaround: run `ai\tools\perf\etl-lines.exe` manually with each substring as a separate argument. Documented in [performance/profiling-method](performance/profiling-method.md) |
| Dead utils/ files (not a forum report: code inspection 2026-09-07) | — | notification.h (zero includes), snprintf.h (uncompilable PHP-derived stub), dbg_weightmap.* (never-defined DEBUG_WEIGHTMAPS gate, .cc unbuilt), dumb-log.cc (test-only log_t impl), omzet2.c (legacy font converter, unbuilt). User decision 2026-09-07: delete when convenient [RECOLLECTION:2026-09-07]. Note: dumb-log.cc is pulled in by tpl/test_piecewise_linear_tpl.cc (also unbuilt) — deleting it means deleting or rewiring that test (→ [utilities](utilities.md)) [CODE master @ d91fc8fce] |
| Display Settings tooltip hard-codes a pakset key (not a forum report: help review 2026-12-19) | — | `gui/display_settings.cc` hard-codes "Toggle with the v key." in a tooltip although tool shortcuts come from `menuconf.tab`. [CODE ex-15 @ 474998b59d] |
| Dead `OUT_OF_RANGE` convoy state remains handled by windows (not a forum report: help review 2026-12-19) | — | `convoi_t::OUT_OF_RANGE` is never assigned, but several windows and strings still handle it. [CODE ex-15 @ 474998b59d] |
| Prices window tooltip says "sampled every few years" (not a forum report: help review 2026-12-19) | — | `gui/prices_frame.cc` uses a vague sampling description in a tooltip; the help page states the actual sampling rule. [CODE ex-15 @ 474998b59d] |
| Stop waiting indicator allocates one alert image per category (not a forum report: help review 2026-12-19) | — | `gui_halt_waiting_indicator_t` adds one `img_alert` member to the table per category, so the no-service triangle can appear in only one row. [CODE ex-15 @ 474998b59d] |
| `schiene_t::priority` is never set (not a forum report: help review 2026-12-19) | — | The yellow priority state exists in `schiene_t` but nothing assigns it. [CODE ex-15 @ 474998b59d] |
| Ticker click hit test ignores a bottom menu bar (not a forum report: help review 2026-12-19) | — | The ticker click hit test uses bottom-screen coordinates irrespective of the `Toolbar position` setting, so it is offset when the menu bar is at the bottom. [CODE ex-15 @ 474998b59d] |
| World-generation "No. of Consumers" label has no translation in most languages (not a forum report: code inspection 2026-12-20) | — | ex-15; `gui/welt.cc` labels the new-world industry-count setting with the English literal `No. of Consumers`. Only `simutrans/text/en.tab` carries that key: twelve other language files still carry the obsolete `No. of Factories` key, so those languages show the English label. Supplying translations needs a translator pass → [translations](translations.md) [CODE ex-15 @ cf821d9fb8] |

## Open questions

- Which catalogue entries are actually already fixed but unmoved from the board?
  Verify per entry on triage; delete from the registry when confirmed fixed.
- Which P1 desync/crash entries still reproduce on current master/ex-15 builds?
- Should the `uint16` tenths-of-a-minute journey-time fields be widened beyond the 65,535-tenth (6,553.5-minute, about 4.55-day) limit, and should makeobj reject values above that limit? `descriptor/vehicle_desc.h:408-409` and `descriptor/writer/vehicle_writer.cc:26-60,1766-1773` store `maximum_comfortable_journey` and `maximum_tolerable_journey` as `uint16` tenths, and `read_comfort_time()` casts `atoi(minutes) * 10` and `atoi(tenths)` to `uint16` without a range check, so a 10-day passage (144,000 tenths) wraps modulo 65,536 to 12,928 tenths, or 1,292.8 minutes. The city-car fields `citycar_desc_t::maximum_comfortable_journey` and `citycar_desc_t::maximum_tolerable_journey` have the same `uint16` storage and cast in `read_citycar_time()` (`descriptor/citycar_desc.h:51-52`, `descriptor/writer/citycar_writer.cc:16-40,116-117`). Pak128.Britain-Ex caps ocean liner tolerable time at 6,553 minutes, which fits the current field. [CODE ex-15 @ 3d9dac5b53]
- Should the engine's fuel charge use a load-dependent specific consumption curve instead of one constant `fuel_per_kwh` per mode? `vehicle_t::calc_fuel_consumption` reads one `desc->get_specific_fuel_consumption(mode_index)` (`vehicle/vehicle.cc:5304`) and charges `distance_share * sfc * traction_share * charge_work / 3600000` (`vehicle/vehicle.cc:5371-5377`), after converting output work through `get_transmission_factor()` when the specific consumption is per output kWh (`vehicle/vehicle.cc:5360-5370`). Five comparative checks in Pak128.Britain-Ex measure part-load and duty-cycle rises that the constant cannot express; the pakset records the question in `New/ai/fuel/gate-status.md`. [CODE ex-15 @ 3d9dac5b53]
