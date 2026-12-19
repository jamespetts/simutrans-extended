---
status: draft
verified: ex-15 @ d4be6374b3 (descriptor-name entry removed at d4be6374b3; remaining ex-15 code-inspection entries last re-checked 2026-12-13 at b5b6c1b5da; forum-derived rows unchecked); master rows @ 5ff46acbe4; restored loose-convoy entry (2026-12-14); combobox dropdown scrollbar entry checked 2026-12-17 at 094214846b and 2026-12-18 against the consist-order UI; help-page review defects recorded 2026-12-19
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

### Combobox dropdown popups can show both scrollbars — priority 3

- A `gui_combobox_t` (gui/components/gui_combobox.cc) is a text box with left and right arrow buttons that
  opens a list of choices; the text box and its arrows are the closed box. The open list (the popup) is its
  `gui_scrolled_list_t droplist` member, which becomes visible on the first left-button release inside the
  component (`gui_combobox_t::infowin_event`). The popup's rows are
  `gui_scrolled_list_t::const_text_scrollitem_t` objects held by `scroll_container_t`, the
  `gui_aligned_container_t` that the list scrolls.
- Both scrollbars are enabled for every popup: `gui_scrolled_list_t` derives from
  `gui_scrollpane_t(NULL, true)` (gui_scrolled_list.cc, constructor), the scrolling pane class in
  gui/components/gui_scrollpane.h, so `b_show_scroll_x` and `b_show_scroll_y` are both true and the pane draws
  the rows together with the two scrollbars. Every `gui_combobox_t` uses this default.
- The popup takes the closed box's width. `gui_combobox_t::set_size` calls
  `droplist.request_size(scr_size(this->size.w, droplist.get_size().h))`, and the open path in
  `gui_combobox_t::infowin_event` requests `scr_size(this->size.w, min(request_height, max(height_above, height_below)))`,
  where `request_height = min(max_size.h - closed_size.h, droplist.get_max_size().h)` and the member
  `max_size` defaults to `scr_size(0, 10*LINESPACE)`.
- The closed box's minimum width excludes the item labels. `gui_combobox_t::get_min_size` returns
  `bt_prev.get_min_size().w + bt_next.get_min_size().w + droplist.get_min_size().w + 2*D_H_SPACE + D_SCROLLBAR_WIDTH`.
  `gui_scrolled_list_t` uses `gui_scrollpane_t::get_min_size`, which starts from `comp->get_min_scroll_size()`:
  `scroll_container_t` and `gui_aligned_container_t` leave that at `gui_component_t::get_min_scroll_size()`
  = (0,0), so the branch that measures `comp->get_min_size()` (the widest row's `2*D_H_SPACE + text width`)
  is skipped and the result is the scrollbars' own minimum lengths (`scroll_x.get_min_size().w` and
  `scroll_y.get_min_size().h`). The closed box and the popup therefore keep the width that the surrounding
  table assigns to the closed box, whatever the length of the labels.
- The horizontal bar appears when the row container is wider than that width. The container's minimum width
  is the widest row's `get_min_size().w` plus `D_H_SPACE` of margin on each side
  (`gui_scrolled_list_t::reset_container_size`; `D_H_SPACE` and the other `D_` names below are the theme
  constants in gui/gui_theme.h). `gui_scrollpane_t::set_size` raises the container size to at least its
  minimum (`c_size.clip_lefttop(comp->get_min_size())`), `gui_scrollpane_t::recalc_sliders` passes the
  container width to `scrollbar_t::set_knob` as the total size and the pane width, less the vertical bar's
  width where that bar is visible, as the knob size, and `scrollbar_t::reposition_buttons` calls
  `set_visible(!full)` with `full = total_size <= knob_size`.
- The vertical bar then follows from the horizontal bar. The open path caps the requested height at
  `droplist.get_max_size().h`, which is `gui_aligned_container_t::get_max_size()` of the rows: each row's
  `LINESPACE` plus spacing and margins, equal to the container's minimum height. `gui_scrollpane_t::set_size`
  subtracts `D_SCROLLBAR_HEIGHT` from the pane height left for the rows (the client area) while the horizontal
  bar is visible, while `c_size.clip_lefttop(comp->get_min_size())` keeps the container at its content height,
  so the content is taller than the client area and the vertical bar is shown. A popup holding two rows
  therefore shows both bars as soon as its widest label is wider than the closed box. The defect
  was reported from a two-item selector in the Modify consist window (third-party usability
  transcript); the mechanism applies to any `gui_combobox_t` popup whose labels are wider than the
  width that the surrounding table gives the closed box.
- Each bar makes the other more likely: a vertical bar removes `D_SCROLLBAR_WIDTH` from the client width
  (`recalc_sliders` then compares the content width with `size.w - D_SCROLLBAR_WIDTH`), so a height-limited
  popup shows the horizontal bar for a label that fits the full pane width, and each bar keeps the space
  that the other needs [CODE ex-15 @ 094214846b].
- Design requirement: a combobox popup holds a fixed list of short single-line labels, and the popup fits
  them. It widens to the widest label within the window bounds, requests the height that its rows need, and
  shows a vertical bar only where the available window height is smaller than the list. Each label fits the
  popup's width.
- Priority 3: the popup's items remain selectable with the mouse, the arrow buttons or the up and down keys,
  so the defect costs legibility and display correctness only.

### `recheck_road_connexions` flag is written but never read — priority 3

- Every road-building/removal tool path (`wegbauer.cc`, `tunnelbauer.cc`, `brueckenbauer.cc`,
  several sites in `simtool.cc`, one in `simcity.cc`) calls
  `karte_t::set_recheck_road_connexions()`, but nothing ever reads the flag: its only other
  occurrences are the clear in `new_month()` and its unconditional save and load `rdwr_bool`
  calls in simworld.cc.
  The intended "re-check private car routes
  promptly after the road network changes" trigger therefore never fires; recorded private
  car route data instead persists until the natural refresh cycle completes
  [CODE ex-15 @ b5b6c1b5da; the calls to `karte_t::set_recheck_road_connexions()` are identical
  on master @ 5ff46acbe4].
- Consequence: after road construction or removal, stale private-car route entries persist
  until the current refresh cycle finishes (up to a full cycle, or two for complete purging).
  Moving cars detect deleted ways at drive time and fall back to wandering, so the visible
  impact is limited to delayed route availability — hence priority 3.
- To investigate: whether the flag was meant to force `refresh_private_car_routes()` early
  (and whether reviving that is desirable now that refresh cycles run continuously), or
  whether the flag and its rdwr should be removed as dead code. Any rdwr removal is
  version-conditional — see [savegame-versioning](savegame-versioning.md).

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

### Depot assembly ignores the Recipient — priority 2

- `depot_t::try_assemble_convoy()` and `depot_t::try_assemble_depot_orders()` build the available
  list from `depot_t::vehicles` through `depot_t::vehicle_is_available_for_depot_assembly()`, which
  rejects an incomplete depot job, a future `vehicle_t::depot_release_time`, and a mothballed
  vehicle (simdepot.cc) [CODE ex-15 @ b5b6c1b5da]. The helper does not filter
  `vehicle_t::loose_recipient_id`.
- Consequence: a vehicle whose `vehicle_t::loose_recipient_id` reserves it to another line or
  Convoy can be selected into a Depot Consist Order.
  `convoi_t::get_recombination_available_vehicles()` applies the recipient filter to the stop's
  laid-over pool, so the depot path is inconsistent with the stop path.
- The design defines an Available Vehicle as one whose Recipient permits the assembling Convoy;
  [depot-consist-formation](ex-15/depot-consist-formation.md) records the gap.

### Restored loose convoy dropped when its front tile is outside the halt — priority 2

- `haltestelle_t::validate_laid_over()` removes a saved laid-over convoy when
  `haltestelle_t::get_halt(cnv->get_pos(), cnv->get_owner()) != self` (simhalt.cc). A convoy
  entering layover through `convoi_t::enter_layover()` is registered with the halt even when its
  front vehicle stands outside the halt's station coverage, as the rear of a long train can.
- Consequence: loading a save that contains such a pool removes the loose convoy from the halt's
  laid-over list. The convoy remains in the world in `convoi_t::LAYOVER` at the stop, but no
  consist order at that halt can draw on it and the stop's loose-vehicle list does not show it.
- Exposed by `tests/pending-runtime/rotation-reload` on 2026-12-14: the donor's loose pair stood
  with its front at (7, 2), one tile west of the station building at (8, 2), and the restored pool
  held 0 vehicles. The reload case asserts the Replace Flag only; the pool persistence remains
  open. [CODE 2026-12-14; EXECUTION-VERIFIED:2026-12-14]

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
| Newly created convoys can read an uninitialised arrival time on master (not a forum report: code inspection 2026-11-13) | — | `convoi_t::init()` does not initialise `convoi_t::arrival_time`; `convoi_t::check_departure()` and the `EDIT_SCHEDULE` path read that member, so a newly created convoy that reaches either path before `laden()` assigns it has undefined behaviour [CODE master @ 5ff46acbe4] |
| `meters_per_tile` changes do not invalidate saved route data (not a forum report: code inspection 2026-11-11) | — | detailed entry above; load-time simuconf override leaves the path explorer tables at the old scale; the settings-window reset and close call `karte_t::set_scale()`, which re-derives descriptors but does not refresh the path explorer route tables, and a reset can change the scale to the `settings_t` default (250 m/tile) when the simuconf sets neither `meters_per_tile` nor `distance_per_tile`; possible remedy is to disallow changing the scale for an existing world |
| Service-frequency cache keys keep only the low 8 bits of the halt ID on master (not a forum report: code inspection) | — | detailed entry above; colliding destination IDs produce incorrect waiting-time fallbacks and query-order-dependent route results |
| Halt connexions skipped on load when goods categories change on master (not a forum report: code inspection 2026-09-30) | — | detailed entry above; load corruption when pakset categories change; symmetric, not a join vector |
| threads = 1 crashes multi-threaded builds on master (divide by zero) (not a forum report: found during determinism triage 2026-09-13) | — | detailed entry above; master only; non-default config only |
| Industry density cap fails open when actual exceeds target on master (not a forum report: code inspection 2026-12-08) | — | master only: unsigned subtraction `get_target_industry_density() - get_actual_industry_density()` wraps in `factory_builder_t::increase_industry_density`, so `do_not_add_beyond_target_density` stops bounding; detailed entry → [bug-industry-generation](bug-industry-generation.md) |
| Await gaps around map operations on master (not a forum report: code triage) | — | detailed entry above; `karte_t::enlarge_map` does not await the convoy or passenger/mail threads before reallocating the map arrays, and `karte_t::update_map` performs no awaits; single-player crash/corruption risk |
| Depot assembly ignores the Recipient (not a forum report: code inspection) | — | detailed entry above; `depot_t::vehicle_is_available_for_depot_assembly()` does not apply the Recipient rule, so a vehicle reserved to another line or Convoy can be selected into a Depot Consist Order; definitions → [depot-consist-formation](ex-15/depot-consist-formation.md) |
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
| Signal Connector window dereferences a missing signal tile (not a forum report: help review 2026-12-19) | — | `gui/signal_connector_gui.cc` `draw` and `map_rotate90` call `welt->lookup(sig_pos)` without a null check, so removing the signal or rotating the map while the window is open can dereference null. The window's help text is `signal_connector.txt`. [CODE ex-15 @ 474998b59d] |
| Load Height Map OK and Enter do not load the selected map (not a forum report: help review 2026-12-19) | — | `gui/load_relief_frame.cc`: confirming the box has no load action, and the constructor clears `sets->heightfield`, discarding a previously chosen height map. The help page `load_relief.txt` states the current behaviour. [CODE ex-15 @ 474998b59d] |

## P3 — low

| Forum report | Last active | Notes |
|---|---|---|
| `float32e8_t` numeric edge cases (not a forum report: code inspection 2026-11-24) | — | detailed entry above; negative shift in `exp2()` on master, non-canonical zero from `operator /`, and exponent narrowing with corrupt saved exponents; no demonstrated trigger with valid pak/save values |
| `recheck_road_connexions` flag is written but never read (not a forum report: code inspection 2026-09-15) | — | detailed entry above; road construction and removal never trigger the early private-car route refresh, so stale route entries persist until the normal refresh cycle |
| Toolbar scroll arrows are not clickable (not a forum report: third-party usability transcript) | — | `gui/tool_selector.cc`: `tool_selector_t::draw` draws `gui_theme_t::arrow_button_left_img`, `arrow_button_right_img`, `arrow_button_up_img` and `arrow_button_down_img`; `tool_selector_t::infowin_event` handles dragging and icon hits only, so a click on an arrow activates the icon under it, and wheel events are not handled. Workaround: drag the toolbar. Proposed change and context → [gui/usability-considerations](gui/usability-considerations.md) [CODE ex-15 @ b5b6c1b5da] |
| Settings dialogue labels are raw configuration keys (not a forum report: third-party usability transcript) | — | `gui/settings_stats.h`: `INIT_NUM`, `INIT_BOOL`, `INIT_COST`, `INIT_LB` and `INIT_COLOR` call `gui_label_t::set_text_pointer`, which does not translate; many keys (e.g. `frames_per_second`, `max_route_steps`) have no entry in `simutrans/text/en.tab` or `simutrans/pak128.Britain-Ex/text/en.tab`, so they are displayed verbatim. `gui_numberinput_t::draw` adds only a numeric-range tooltip. Display/localisation only. Context → [gui/usability-considerations](gui/usability-considerations.md) [CODE ex-15 @ b5b6c1b5da] |
| Combobox dropdown popups can show both scrollbars (not a forum report: third-party usability transcript) | — | detailed entry above; a `gui_combobox_t` popup takes the closed box's width and the list's minimum width ignores the row labels, so the row container overflows horizontally and the horizontal bar then forces the vertical bar on any popup whose labels are wider than the closed box. Workaround: click the item, use the arrow buttons or the up and down keys [CODE ex-15 @ 094214846b] |
| recalc_transitions climate-byte data race (not a forum report: TSan CI triage) | — | detailed entry above; both branches; intermittent non-blocking-TSan failure only, value-benign, cannot deadlock; whether/how to fix open |
| Walking connexion replaced by a slower line connexion on master (not a forum report: code inspection) | - | The halt's runtime `connexions_map` deduplication compares `journey_time` alone, so a line whose ride is shorter than the walk replaces the walking connexion even when waiting makes it slower door to door; `get_preferred_line` and `starte_mit_route` then make passengers wait for the line. [CODE master @ 6194cd341]; gameplay impact not measured |
| MSVC "single threaded" configurations compile multi-threaded code (not a forum report) | — | found by code inspection 2026-09-06 [CODE master @ 78a4bb3b9]: Simutrans-Extended.vcxproj "Release (single threaded)\|x64" defines `MULTI_THREAD=0`, "Debug (single threaded new)\|x64" defines plain `MULTI_THREAD`; all guards are `#ifdef`, so both build MT code — misleads debugging/bisection. Details → [threading](threading.md) |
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
| Upgrade-cost display monthly-scales one-off costs (not a forum report: code inspection 2026-10-03) | — | `gui/way_info.cc:585,591` applies `calc_adjusted_monthly_figure` to one-off construction costs while the booking paths do not monthly-scale them, so displayed upgrade costs mismatch actual charges [CODE ex-15 @ b5b6c1b5da] |
| `simuconf.tab` bankruptcy setting name misspelt (not a forum report: help review 2026-12-19) | — | `simutrans/config/simuconf.tab` contains `allow_bankruptcyallow_bankruptcy`, so the intended setting is never read. [CODE ex-15 @ 474998b59d] |
| Enlarge the Map has inert controls (not a forum report: help review 2026-12-19) | — | `gui/enlarge_map_frame_t.cc`: Number of big cities and Number of city clusters save and immediately restore `env_t::number_of_big_cities` and `env_t::number_of_clusters`, and City cluster size never writes the local `cluster_size` into `env_t::cluster_size`; the size labels `info_x_size` and `info_y_size` are never filled. `enlarge_map.txt` states that the three controls have no effect. [CODE ex-15 @ 474998b59d] |
| Factory Legend goods filter is disabled for Passengers (not a forum report: help review 2026-12-19) | — | `gui/factory_legend.cc` tests `!old_catg_index` as "no filter", but the Passengers category `INDEX_PAS` is 0, so selecting Passengers turns off greying and Hide mismatch for every category. [CODE ex-15 @ 474998b59d] |
| Signal box reassignment refuses a radius-0 box (not a forum report: help review 2026-12-19) | — | `signalbox_t::transfer_signal` lacks the `radius > 0` guard, so a box with radius 0 refuses every reassignment even though it can hold signals. [CODE ex-15 @ 474998b59d] |
| Stop windows: swapped time labels and non-clickable destination rows (not a forum report: help review 2026-12-19) | — | `gui/halt_info.cc` swaps the hard-coded "Transshipment time:" and "Transfer time:" labels between goods and passenger/mail rows; `gui/halt_detail.cc` returns early in `infowin_event` for Group by destination rows so they cannot be clicked; `gui/halt_list_frame` opened from a city keeps the public service company after Reset and therefore normally shows no stops. [CODE ex-15 @ 474998b59d] |
| Message Centre copy-to-clipboard copies the oldest messages (not a forum report: help review 2026-12-19) | — | `gui/message_frame_t.cc` copies the oldest 22 messages instead of the latest twenty. [CODE ex-15 @ 474998b59d] |
| Freeplay button loses its scenario condition on redraw (not a forum report: help review 2026-12-19) | — | `gui/player_frame_t.cc` `draw()` overwrites the scenario condition on the Freeplay button. [CODE ex-15 @ 474998b59d] |
| Vehicle-related help-review UI defects (not a forum report: help review 2026-12-19) | — | `gui/vehiclelist_frame_t.cc` has an off-by-one `unknown` traction entry that duplicates `unpowered`; `vehicle_detail_t` upgrade entries do nothing when opened from the consist-order window; `vehicle_class_manager` uses 0-based class numbers in one tab and 1-based in another; `gebaeude_t::show_info` ignores `no_info_window()`; the Ground Object Builder displays removal cost with the opposite sign from the charge. [CODE ex-15 @ 474998b59d] |
| Pier height dialogue opens showing 2 (not a forum report: help review 2026-12-19) | — | `gui/pier_rotation_select.cc`: `pier_height_select_t` initialises `height_inp` with a minimum of 2 and never sets it to the stored height, so the field always opens showing 2. [CODE ex-15 @ 474998b59d] |
| Traffic-light phase budget can underflow (not a forum report: help review 2026-12-19) | — | `roadsign_t::set_ticks_*` can underflow when one traffic-light phase exceeds the remaining 256-second budget. [CODE ex-15 @ 474998b59d] |
| One-way sign lane settings lack an ownership check (not a forum report: help review 2026-12-19) | — | `tool_change_roadsign_t::init` does not check ownership before changing a one-way sign's lane settings. [CODE ex-15 @ 474998b59d] |
| Consist List No route filter omits too-complex routes (not a forum report: help review 2026-12-19) | — | `convoi_frame_t::passes_filter` tests only `NO_ROUTE`, while the row icon and name colour also treat `NO_ROUTE_TOO_COMPLEX` as no route. [CODE ex-15 @ 474998b59d] |
| City List faded electricity symbol compares a city with world demand (not a forum report: help review 2026-12-19) | — | The faded electricity symbol is triggered by comparing a city's power received with one ninetieth of the world's demand. [CODE ex-15 @ 474998b59d] |
| English UI text defects found by the help review (not a forum report: help review 2026-12-19) | — | `en.tab`: `Free Capacity` displays as "Spare passenger km"; `Infrastructures` displays as "Infrastucture"; the `Staff` entry is missing so the Finances `Staff` button shows `%107_CITY_SYLL`; `traveling_post_office` uses American spelling; `Convoy tooltips` keeps the historic word; a shifted English block renders the monument filter as "Departed" and the city-building population line as "City industries"; `Maglevdepot`, `Narrowgaugedepot`, `fab_stuck`, `Scenario_msg` and `Eigenbesitz` are missing; several labels (`hl_btn_sort_order`, `Side view`, `Capacity`, `Max. speed`, `Axle load:`, `Intro. date`, `Retire date`, `Show future`, `Show available`) have no entry and show their keys. [CODE ex-15 @ 474998b59d] |
| Attraction List compares a yearly arrival count with a monthly demand (not a forum report: help review 2026-12-19) | — | The Attraction List brackets the whole-year passenger arrival count against the monthly visitor demand. [CODE ex-15 @ 474998b59d] |

## P4 — very low / backlog

| Forum report | Last active | Notes |
|---|---|---|
| Clicking the already-active player repeats the activation message and re-runs the selected tool's exit/init (not a forum report: third-party usability transcript) | — | `simworld.cc`: `karte_t::switch_active_player` has no same-player early return, so selecting the current company emits `Now active as %s.` and calls `selected_tool[active_player_nr]->exit()` then `init()`; cosmetic message plus avoidable tool reset. Context → [gui/usability-considerations](gui/usability-considerations.md) [CODE ex-15 @ b5b6c1b5da] |
| [Heavy steel elevated support icon flickers on zooming](https://forum.simutrans.com/index.php/topic,22186.0.html) | 2023 | |
| [Duplicate drawing in the depot dialog](https://forum.simutrans.com/index.php/topic,21214.0.html) | 2022 | |
| [Date format setting is not reflected in some dialogs](https://forum.simutrans.com/index.php/topic,21502.0.html) | 2022 | |
| [Can break the slope (shore) texture](https://forum.simutrans.com/index.php/topic,21425.0.html) | 2022 | |
| [Erroneous commit tag in game window](https://forum.simutrans.com/index.php/topic,21100.0.html) | 2022 | |
| [Padded city chart numbers (jobs/visitor demand)](https://forum.simutrans.com/index.php/topic,21236.0.html) | 2022 | |
| Dead/broken container utilities in tpl/ (not a forum report: code inspection 2026-09-07) | — | koord_pair_hashtable_tpl: `comp()` returns bool (violates the hashtable diff contract → wrong "absent" results) and its companion iterator class cannot compile; quickstone_tpl `(T*,bool)` ctor scan loop increments instead of decrements (both unused); freelist_tpl/freelist_iter_tpl unused, iter variant uncompilable. Fix-or-delete undecided (→ [utilities](utilities.md)) [CODE master @ d91fc8fce] |
| Profiling suite `-LineFilter` produces an empty line section (not a forum report: execution 2026-11-24) | — | A comma-separated `-LineFilter` value passed through `powershell -File` produces an empty line section; the observed symptom is consistent with `etl-lines.exe` receiving one unmatched filter string. Workaround: run `ai\tools\perf\etl-lines.exe` manually with each substring as a separate argument. Documented in [performance/profiling-method](performance/profiling-method.md) |
| Dead utils/ files (not a forum report: code inspection 2026-09-07) | — | notification.h (zero includes), snprintf.h (uncompilable PHP-derived stub), dbg_weightmap.* (never-defined DEBUG_WEIGHTMAPS gate, .cc unbuilt), dumb-log.cc (test-only log_t impl), omzet2.c (legacy font converter, unbuilt). User decision 2026-09-07: delete when convenient [RECOLLECTION:2026-09-07]. Note: dumb-log.cc is pulled in by tpl/test_piecewise_linear_tpl.cc (also unbuilt) — deleting it means deleting or rewiring that test (→ [utilities](utilities.md)) [CODE master @ d91fc8fce] |
| Industry-generation rework: retained dead code and diagnostic noise (not a forum report: code inspection 2026-12-13 re-check) | — | ex-15 (rework merged); `karte_t::init` declares an unused `consecutive_producer_failures` counter, superseded code is commented out rather than deleted, and load-time `DBG_MESSAGE` noise remains; the gui/welt.cc and language-.tab claims were not re-verified in the 2026-12-13 re-check; detailed entry → [bug-industry-generation](bug-industry-generation.md) |
| `display_filled_circle_rgb` omits the rightmost pixel on Bresenham scanlines (not a forum report: visual and code inspection 2026-12-13) | — | In `display/simgraph16.cc`, `display_filled_circle_rgb(x0, y0, radius, colval)` draws width `radius + radius + 1` on `y == y0`, whereas the octant scanlines inside its loop call `display_fb_internal` with width `x + x` and `y + y` (1 pixel shorter on the right than `x + x + 1` and `y + y + 1`), leaving `(x0 + radius, y0)` protruding 1 pixel on the right edge. Affects `gui/components/gui_schedule_item.cc` and `gui/minimap.cc`; `gui_lane_use_glyph_t` in `gui/overtaking_mode.cc` draws circles with `draw_filled_circle_scanlines()` instead. [CODE ex-15 @ b5b6c1b5da; CODE master @ 5ff46acbe4] |
| Display Settings tooltip hard-codes a pakset key (not a forum report: help review 2026-12-19) | — | `gui/display_settings.cc` hard-codes "Toggle with the v key." in a tooltip although tool shortcuts come from `menuconf.tab`. [CODE ex-15 @ 474998b59d] |
| Beginner-mode tooltip is stale (not a forum report: help review 2026-12-19) | — | `gui/welt.cc` says beginner mode affects `crossconnect_factories`, while the setting changes the goods price multiplier and `just_in_time`. [CODE ex-15 @ 474998b59d] |
| Signal Connector magic maps to an Options window on restore (not a forum report: help review 2026-12-19) | — | `gui/simwin.cc` maps the signal-connector window magic to `optionen_gui_t` when restoring windows; the mapping is unreachable in normal play but wrong. [CODE ex-15 @ 474998b59d] |
| Dead `OUT_OF_RANGE` convoy state remains handled by windows (not a forum report: help review 2026-12-19) | — | `convoi_t::OUT_OF_RANGE` is never assigned, but several windows and strings still handle it. [CODE ex-15 @ 474998b59d] |
| Prices window tooltip says "sampled every few years" (not a forum report: help review 2026-12-19) | — | `gui/prices_frame.cc` uses a vague sampling description in a tooltip; the help page states the actual sampling rule. [CODE ex-15 @ 474998b59d] |
| Stop waiting indicator allocates one alert image per category (not a forum report: help review 2026-12-19) | — | `gui_halt_waiting_indicator_t` adds one `img_alert` member to the table per category, so the no-service triangle can appear in only one row. [CODE ex-15 @ 474998b59d] |
| `schiene_t::priority` is never set (not a forum report: help review 2026-12-19) | — | The yellow priority state exists in `schiene_t` but nothing assigns it. [CODE ex-15 @ 474998b59d] |
| Ticker click hit test ignores a bottom menu bar (not a forum report: help review 2026-12-19) | — | The ticker click hit test uses bottom-screen coordinates irrespective of the `Toolbar position` setting, so it is offset when the menu bar is at the bottom. [CODE ex-15 @ 474998b59d] |

## Open questions

- Which catalogue entries are actually already fixed but unmoved from the board?
  Verify per entry on triage; delete from the registry when confirmed fixed.
- Which P1 desync/crash entries still reproduce on current master/ex-15 builds?
