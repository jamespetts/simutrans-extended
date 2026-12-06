---
status: draft
verified: master @ 9f562f85e6 (profiling pipeline and profiling-method link; 2026-11-23); comfort routing @ ex-15 @ c1e914343 (2026-11-09); path-explorer sections @ 6447a1d2e (2026-11-07); reservation-index profiling and route-unreserve removal (2026-11-14); month-change profile @ ex-15 @ f74322b648 (2026-11-24); fuel-path cache and weighted-selection index @ ex-15 @ 1ddc256 (2026-11-24); road following @ ex-15 @ 2744482 plus working-tree stationary leader refresh (2026-11-30); rest @ ex-15-industry-growth-test @ 7c379b4; city growth mapgen oracle note @ ex-15 @ 61e6505a46 (2026-11-29); fuel input change and 2026-12-03 capture @ ex-15 @ 92fc5ec plus working tree; work-based fuel path unmeasured (2026-12-03 working tree)
---
# Performance & profiling

**Covers:** scripts/run-perf-suite.ps1, the automated Event Tracing for Windows (ETW) profiling
pipeline in scripts/perf/ (cpu-sample.wprp, etl-hotspots.cs, etl-lines.cs, pdb-sizes.cs,
etw-ctl.ps1, install-perf-task.ps1; analyzers deployed under ai/tools/perf/, symbol cache
ai/tools/symbols/, both gitignored), the profiling fixture (bb-10-sep-2023.sve + branch pakset
binaries in simutrans/), the MSVC "Profile" configuration, the DEBUG/PROFILE-only benchmark
command-line options (`-until`, `-times`, `-fast-network-sync` in simmain.cc), and the performance
hotspot inventory (play fixture and `-generate_map` worldgen).

Read [profiling-method](performance/profiling-method.md) before starting any hot-path profiling,
disassembly drill-down, object-size verification, or A/B performance comparison: it holds the
two-tier capture workflow (30 s source-line and Relative Virtual Address (RVA) diagnosis vs 120 s
canonical verification), `etl-lines` and `dumpbin` cache-miss attribution, CPU-bound throughput
comparison via unchanged-subsystem scaling, one-shot runtime distribution censuses, `pdb-sizes`,
and A/B build hygiene. Measured optimisation attempts that were rejected, with the reason and the
premise a retry would need, are recorded in
[failed-optimisations](performance/failed-optimisations.md); read it before starting a change in
the same area.

## Why this doc

Almost all live simulation code runs under `karte_t::step()` or `karte_t::sync_step()` and is
performance critical — full rules in [project-notes](project-notes.md) (memory bandwidth is the
biggest constraint on the huge maps now commonly played). Any change touching those paths needs a
*measured* performance check, not just reasoning. This doc defines the canonical way to measure and
lists the known hotspots so agents know where care is needed and where to look when profiling.
The network-play smoothness defect (burst–hang jerkiness) is the frame-pacing consequence of these
costs — serial `step()`/`sync_step` time against the fixed network frame budget: analysis, options
and the pacing-side measurement plan in [frame-pacing-smoothness](frame-pacing-smoothness.md).

## The canonical profiling suite

### Fixture

- **Savegame:** `bb-10-sep-2023.sve`, the gargantuan Bridgewater-Brunel server save, in the
  maintainer's `<user>\Documents\Simutrans\save\` directory [RECOLLECTION:2026-09-09]. A
  Bridgewater-Brunel-era map: route-search coordinates span at least ~7700 × ~2310 tiles
  [execution-verified 2026-09-09]; in-game date November 1993 [RECOLLECTION:2026-09-09]. The file
  is ~400 MB, zstd-compressed ("ZD" magic; loading requires a USE_ZSTD build). Not tracked in git;
  the suite hardlinks it into its sandbox (same volume), so there is exactly one copy on disk.
- **Pakset:** the built pakset binaries in the repo working directory `simutrans/` — use the right
  one for the branch: **master → `simutrans\pak128.Britain-Ex-0.9.4`; ex-15 →
  `simutrans\pak128.Britain-Ex`** [RECOLLECTION:2026-09-09]. An ex-15 pakset fatals in the object
  readers on master and vice versa (scripts/run-smoke-tests.ps1 header).
- **Month-boundary fixture:** `month-boundary.sve` (167 MB, same user save directory as above),
  positioned just before a month change — the fixture whose month boundary runs the
  industry-density infill (`factory_builder_t::increase_industry_density` from
  `karte_t::new_month`). Pass it with
  `-Save` (and `-Pakset` explicitly: the suite's branch→pakset default only recognises the
  `ex-15`/`master` branch names, so any other branch must pass `-Pakset` itself).
  Measured [EXECUTION-VERIFIED:2026-09-23 on ex-15-industry-growth-test @ 7c379b4, Profile
  (server) build, ETW-traced]: the first boundary after load ran the industry deficit path
  (actual 32 vs target 142) in ~3.7 s wall, closing actual to 56. ETW attribution: the time is
  construction-dominated (`build_chain_link`, `find_random_construction_site` placement search,
  `build_link`/`build_factory`; the `get_global_*`/`adjust_*` measurement layer is a small
  minority) — a single main-thread stall per deficit month while actual converges on target,
  not a recurring steady-state cost.
- **Month-change fixture:** `month-change-test.sve` (189 MB, in the same user save directory
  as above), saved immediately before a month boundary, on a map with 3,403 halts
  [EXECUTION-VERIFIED:2026-11-24 ex-15 @ f74322b648]. Use it for the cost of `karte_t::new_month()`
  as a whole: pass it with `-Save` and profile the first month boundary after load. Cost profile:
  the "Month-change cost" subsection under Hotspots.
- Loading the fixture with the master pakset produces no missing-object warnings (the pakset fully
  covers the 2023 save); ~30 one-time startup menu errors (tunnel-builder lookups) are expected
  noise, not yet investigated [RECOLLECTION:2026-09-09 user: do not investigate now].

### Build configuration

- **`"Profile|x64"`** (graphical) and **`"Profile (server)|x64"`** (headless, `COLOUR_DEPTH=0`) in
  Simutrans-Extended.vcxproj are the profiling builds, release-like in every respect: `MaxSpeed`,
  `NDEBUG`, `MultiThreadedDLL`, no `DEBUG` and no `MSG_LEVEL` — so all `DBG_*` logging macros
  compile to nothing (zero logging overhead in hot paths), asserts are off, no `DEBUG_FREELIST`
  allocator instrumentation — while **`PROFILE`** is defined so `-until`/`-times` exist, and link
  PDBs are generated for profiler symbol resolution. Outputs:
  `simutrans\Simutrans-Extended-Profile.exe` / `Simutrans-Extended-Profile-server.exe` (+ .pdb).
  Both wired into the .sln.
- Profiling must run against release-like builds: debug-defined builds bias results
  [RECOLLECTION:2026-09-09]. **"Optimised debug|x64" is for optimised *debugging*, not
  profiling**: it is optimised code, but `DEBUG=3` compiles `DBG_*` macro calls into hot paths
  (runtime level-gated, still called), keeps asserts active and `DEBUG_FREELIST` on.
- `-until` and `-times` are compiled **only in DEBUG/PROFILE builds** (simmain.cc,
  `#if defined DEBUG || defined PROFILE` blocks); the suite script pre-flights the exe's `-h`
  output for this.
- Command line build (project-level; no solution needed):
  `MSBuild.exe Simutrans-Extended.vcxproj "/p:Configuration=Profile" "/p:Platform=x64" /m`
- **Verify `revision.h` after MSVC builds**: the pre-build `revision.jse` trims whitespace and
  accepts 7–12 hex digits of git output, writing the revision into `revision.h`. The embedded
  revision identifies the profiled build in every run's log header — check it matches
  `git rev-parse --short HEAD` before trusting a profiling session.
  [execution-verified 2026-09-09]

### Running the suite

`scripts/run-perf-suite.ps1` (Windows; mirrors the run-smoke-tests.ps1 sandbox pattern — junctioned
pakset/font/text/themes, suite simuconf, hardlinked fixture, `-set_workdir … -singleuser`; it never
touches the user's Simutrans profile). **Suite state is persistent under `ai\temp\perf\`** (sandbox
workdir + `results\<stamp>-<mode>\` with summary.txt + simu.log [+ trace.etl]); it is exempt from
the AGENTS.md rule-8 session-end clearing of `ai\temp/` [RECOLLECTION:2026-09-09 user decision].
The pakset fixture is the live per-branch pakset directory in `simutrans/` — rebuilds are accepted
as part of the fixture's evolution [RECOLLECTION:2026-09-09 user decision]. The same save fixture
is intended for ex-15 (loaded through the 14.x savegame upgrade path, with the ex-15 pakset);
verified there 2026-09-11 (ex-15 @ 60228c088 + uncommitted haltlist guards, 120 s server-paced
window): the fixture loads through the upgrade path and a full traced Capture passes. Note the
ex-15 pakset lacks the `TimingPoint` building: 437 buildings are removed at load via the
missing-desc path, so the ex-15 world state differs slightly from master's
[EXECUTION-VERIFIED:2026-09-11].

| Mode | Command line core | Measures |
|---|---|---|
| `Load` | `-until 0 -debug 3` | Load cost: pakset + savegame load, at most one sim step, clean exit. Wall time of the whole run. (graphical build) |
| `Capture` | `-server <port> -debug 1` | Server workload: load, then run as a server at its normal pace (FIX_RATIO; the savegame's own settings drive frame/step pacing; loopback-only, no clients) for `-WindowSec`, then kill. Default exe: headless Profile (server) build (no display cost); `-Graphical` selects the graphical Profile build. |
| `CaptureGui` | `-debug 1` | Client workload: load, then run as an offline client at normal single-player pace (display + simulation — the way players actually run) for `-WindowSec`, then kill. Use for graphics-code hotspots. (graphical build) |
| `Times` | `-times -until 0 -debug 3` | Built-in drawing micro-benchmarks (show_times in simmain.cc) on the loaded world; results parsed into the summary. (graphical build) |

- `-until YEAR.MONTH` quits at a month boundary and switches the game to fast-forward
  (`-until 0` = load-then-exit). DEBUG/PROFILE builds only. **Fast-forward is never used for
  profiling** — it distorts realistic pacing (and never applies to network mode); it is only a
  tool for reaching a point in game time quickly [RECOLLECTION:2026-09-09].
- **Load completion is detected from a working-set/read-I/O plateau** (quiet growth above floors,
  three consecutive samples, and a minimum load time — mid-load allocation lulls must not trigger
  it; page-fault image reads trickle on after load, so the working-set signal is the reliable one).
  The run stays at `-debug 1` throughout so logging never perturbs the profile (see the logging
  caveat). The window starts after the plateau + `-SettleSec` (default 20 s) margin. Load takes on
  the order of 1.5 minutes on the maintainer's machine [EXECUTION-VERIFIED 2026-09-09].
- `-threads` is pinned explicitly (default 4, the env default) for run-to-run comparability.

### Logging caveat

The game log flushes every line (`init_logging(…, force_flush=true)`). While the sim runs, direct
`dbg->warning` route-search diagnostics (`route_t::intern_calc_route` "Problem with heuristic",
dataobj/route.cc) stream continuously at `-debug ≥ 2` [execution-verified 2026-09-09]. Hence
**capture runs use `-debug 1`** (near-silent); `-debug 3` only for Load/Times runs where the sim is
not (meaningfully) running. In DEBUG-defined builds the problem is far worse: `DBG_*` macro calls
are compiled in and flood the log (a single post-load step produced ~155k log lines in the
"Optimised debug" build vs ~2.5k in the Profile build) [execution-verified 2026-09-09] — another
reason profiling uses the Profile configuration.

### Automated profiling pipeline (-Trace)

`-Mode Capture|CaptureGui -Trace [-TracePhase Window|Load]` runs a complete profile
non-interactively [EXECUTION-VERIFIED:2026-09-10]:

1. The suite starts a sampled-CPU ETW capture (WPT `wpr.exe` + the custom sampled-only profile
   `scripts/perf/cpu-sample.wprp` — no context-switch events, ~10× smaller traces than the
   builtin "CPU" profile). `-TracePhase Window` (default) traces the steady-state window after
   the load plateau + settle; `-TracePhase Load` traces from process start to the plateau, for
   load-cost work.
2. Elevation: ETW kernel sessions need admin and the suite shell is non-elevated, so wpr
   start/stop go through the **SimPerfEtw scheduled task** (one-time elevated install:
   `scripts/perf/install-perf-task.ps1`; command/status-file protocol in ai/temp/perf/). Use the
   WPT wpr.exe — the inbox wpr (System32) has a broken `-stop` (RPC_E_CHANGED_MODE) on this
   machine [EXECUTION-VERIFIED:2026-09-10].
3. At window end the TraceEvent function analyzer (source `scripts/perf/etl-hotspots.cs`; deployed
   with its managed + native DLLs in `ai/tools/perf/`) writes `hotspots-self.csv`,
   `hotspots-incl.csv`, and `hotspots-threads.csv` into the results dir and the top-10 self list
   into `summary.txt`. Passing `-LineFilter <substrings>` also runs `ai/tools/perf/etl-lines.exe`
   (source `scripts/perf/etl-lines.cs`), which streams the raw Event Trace Log (`.etl`) directly
   against the local Program Database (`.pdb`) in under one second and writes source-line and
   Relative Virtual Address (RVA) counts to `hotspots-lines.txt`. Passing `-FastLinesOnly` skips
   `etl-hotspots.exe` for fast exploratory iterations; passing `-KeepEtl` retains `trace.etl` for
   repeated queries instead of deleting it on success. Analyzer caveats, both handled in the
   checked-in source: Debug Interface Access (DIA)-based PDB parsing needs TraceEvent's native
   DLLs (`amd64\msdia140.dll` etc.) beside the exe, and the Microsoft symbol servers reject
   .NET 4.0's default TLS 1.0 (TLS 1.2 is forced in `etl-hotspots.cs`; `etl-lines.cs` does not
   contact symbol servers).
4. Comparing runs: on a CPU-bound server capture (`bb-10-sep-2023.sve`), total CPU remains at
   one saturated core after a main-thread speedup because the server runs more steps per second,
   and inlining shifts self-% between caller and callee. Measure whole-simulation throughput gain
   from the inclusive-sample ratio of several independent unchanged per-step and per-sync-step
   functions (such as `karte_t::step`, `step_passengers_and_mail_threaded`,
   `convoi_t::calc_acceleration`, and `float32e8_t::operator*`) across identical-window canonical
   captures, and divide the optimised function's samples by that factor for per-step cost. Full
   procedure, disassembly skid rules, and A/B build hygiene:
   [profiling-method](performance/profiling-method.md).
- gprof is unusable on this toolchain: mingw64 gcc 16.2 `-pg` emits zero instrumentation
  (no mcount/fentry calls) [EXECUTION-VERIFIED:2026-09-10].
- **Visual Studio Performance Profiler** remains the manual fallback for interactive drill-down
  (launch/attach against the Profile builds; PDBs next to the exe). PerfView CLI has no analysis
  commands (GUI-only) [EXECUTION-VERIFIED:2026-09-10].
- **Window length:** 30 s with `-SettleSec 10 -FastLinesOnly` (~30k main-thread samples) is
  sufficient for fast line/RVA diagnosis during tuning; use the default 120 s full `-Trace`
  window for final A/B verification [EXECUTION-VERIFIED:2026-11-23]. Much longer runs are only
  needed to observe long-cycle behaviour (e.g. a complete path-explorer run), which is rare and
  better studied on a small map (the CI demo fixture) [RECOLLECTION:2026-09-09].

## Mapgen profiling (`-generate_map`)

Alternative profiling target to the play fixture: headless world generation, fully deterministic
from `-map_seed` (all RNG streams seeded, simmain.cc) — an identical seed yields an identical
`MAP-GEN:` result line across server/GUI and release/optimised-debug builds. That line, plus the
instrumentation counters below, is the oracle for proving a change output-invariant
[EXECUTION-VERIFIED:2026-09-18].

Canonical profiling case: `-generate_map -map_size 1024,1024 -map_seed 42 -map_towns 50
-map_factories 8 -map_attractions 4 -map_water_level -2`, pak128.Britain-Ex-0.9.4,
`Profile (server)|x64`. Invariant line at mapgen-perf-fixes @ 652568623:
`MAP-GEN: PASS size=1024x1024 seed=42 towns=50 (cities=42 factories=13)`.

The line is an output-invariance oracle only when the map-generation inputs are
unchanged. City growth settings in `cityrules.tab` are part of those inputs and change the
city-growth output. The canonical case uses `city_growth_margin = 0`, the engine fallback.
Set it to 0 when comparing against the invariant line, or record a new baseline for the
pakset under test. City growth settings and the growth margin:
[city-growth](city-growth.md).

Runner hygiene [EXECUTION-VERIFIED:2026-09-18]:
- Delete `settings-extended.xml` from the working directory before every run (map settings
  persist between runs); DEBUG-config builds use `settings-extended-debug.xml` instead (simmain.cc).
- MSBuild silently skips a source file whose timestamp is older than its `.obj` — PowerShell
  `Copy-Item` preserves timestamps, so fix them after restoring A/B sources from a copy.
- Profile the `Profile` configuration: at `-debug ≥ 3` worldgen floods `way_builder_t::init_builder`
  log lines (~19k on the 42-city map; simcity.cc constructs a `way_builder_t` per direction only
  to call `check_slope`), and per-line log flushing dominates unoptimised Debug builds.

Instrumentation: `MAP-GEN-T` phase timings and `MAPGEN-D` per-city growth counters exist as
LOCAL-ONLY commits on `mapgen-perf-fixes` (2a99f36c5/a3e08150b, 479523d90 — strip before PR;
counter fields documented at `stadt_t::growth_diag_t`). DEBUG||PROFILE-gated, no RNG consumed,
counter-identical across repeat runs. For ETW, trace the whole generation via the pipeline above
and analyse while the PDB still matches the binary being profiled.

Current cost structure (canonical case; init ≈ 69 s) [EXECUTION-VERIFIED:2026-09-18]:
- City growth ≈ 60 s (~87%), of which the largest city (16.5k buildings) ≈ 46–48 s;
  `create_rivers` ≈ 7 s; every other phase ≲ 1%.
- Growth hotspots (ETW, self % of in-process samples): `stadt_t::bewerte_loc` 28.9 (rule-entry
  loop over candidates × rules × rotations), `stadt_t::build` 10.2 (candidate-collection sweep:
  every `build()` call re-collects all natur tiles in bounds), `simrand` 10.0 (rule gate draws —
  these define the output and cannot be removed without changing it), `stadt_t::reset_city_borders`
  9.0 (runs on every building success), `stadt_t::compute_loc_flags` 6.1, `grund_t::get_weg` 5.5.
- Next targets in that order: the candidate-collection sweep, then `reset_city_borders` batching.

City-growth structure needed to work on it safely [CODE ex-15 @ 61e6505a46; base structure at mapgen-perf-fixes @ 652568623]:
- Growth uses an exhaustive candidate sweep with enlarge-bounds-on-failure — the deliberate
  Extended divergence (7bd1947ea). Standard's `build()` (checked at its current master, 2026-09)
  is the single-random-tile algorithm, which survives in Extended only as the
  `quick_city_growth=1` path; no upstream port of the sweep exists.
- The `bewerte_loc` tile predicates (public road, fundament/house, natur, slope, stop) are
  memoised per sweep (`stadt_t::loc_cache_*`, rect = bounds + city_growth_margin + 3,
  sweeps with ≥ 64 candidates).
  INVARIANT for anyone touching `build()`/`build_road`: the cache is valid only while no tile
  mutates — any tile mutation during a sweep (terraformation, excess-road removal, road/bridge
  construction) must deactivate it for the rest of the call; the current deactivation points are
  the flatten/water-remediation block and the head of the `connection_roads` mutation cluster in
  `build_road`.
- `city_growth_margin` widens the candidate sweep and the `loc_cache` rectangle by the margin
  on each side (see `stadt_t::activate_loc_cache()`), so a non-zero value raises both costs.
  The margin's placement rules are in [city-growth](city-growth.md).
- Failed sweeps enlarge the bounds (up to 4× per `build()`); enlarged rows are marked
  `set_city(this)` and only unmarked on building *success* (`reset_city_borders`) — the resulting
  bounds leak is open (→ [known-bugs](known-bugs.md)). Mild stalls at hilly sites (≈1–2 s per
  affected city at 1024²) are accepted behaviour; a stall cap was rejected as contrary to growth
  design intent.
- Rule gating: a rule is evaluated when `simrand(8 + distribution_weight) == 0`; weight −8 =
  guaranteed and consumes no RNG (`simrand(0)` draws nothing). Pakset `.chance` and
  `.distribution_weight` keys are both read (→ [city-growth](city-growth.md)).
- Output caveats: generated town/factory counts differ from the requested numbers
  (→ [known-bugs](known-bugs.md)); two `bewerte_loc` legend-vs-code mismatches are cosmetic and
  fixing them would change output: 'S' passes private-road tiles, and 'U'/'u' are inverted
  relative to the cityrules.tab legend.

## Hotspots

Measured 2026-09-10 on the canonical fixture via the -Trace pipeline (server-paced Capture,
120 s window, threads=4, master @ d40847e90; 262,784 CPU samples, 57% in the game module)
[EXECUTION-VERIFIED:2026-09-10]. Thread attribution (`hotspots-threads.csv`, root-most game
frame per stack; second capture, same parameters, master @ 4b2b927a7): main thread 73.9%;
workers: `step_passengers_and_mail_threaded` 4.6%,
`display_region_thread` 3.4%, `dr_flush_screen` 2.6%, `step_individual_convoy_threaded` 1.7%,
`check_road_connexions_threaded` 1.5%; the `<no resolved game frame>` bucket (stack-truncated,
unattributable time) is 0.001%. `pthreadvc2!?`/`msvcr100!?` frames are the nameless thread-start
roots of pthread-win32 worker threads (no PDBs): ~24% incl but 0.13% self — inert, not lost time
[EXECUTION-VERIFIED:2026-09-10]. Percentages below are share of matched in-game samples; "incl"
counts a function for every stack it appears in, "self" counts only leaf frames. Treat
everything under `step()`/`sync_step()` as hot (project-notes). Domain mechanics:
[simulation-core](simulation-core.md), [routing-and-scheduling](routing-and-scheduling.md),
[vehicles-and-convoys](vehicles-and-convoys.md), [threading](threading.md),
[rendering](rendering.md). The structural/design-style causes of these costs and the feasible
data-oriented alternatives: [data-layout-and-design-style](data-layout-and-design-style.md).

**ex-15 comparison** (first ex-15 capture, same fixture/window/threads, ex-15 @ 60228c088 with
uncommitted haltlist guards; 358,011 samples, 47% in game module) [EXECUTION-VERIFIED:2026-09-11]:
`sync_list_t::sync_step` drops to 12.8% self (23.7%) and `private_car_t::sync_step` to 4.2%
(9.0%). Single run each and the ex-15 world state differed (437 missing TimingPoint buildings
removed at load) — repeat before acting on the deltas.

1. **Synced-object stepping — `karte_t::sync_list_t::sync_step` (simworld.cc).** 23.7% self /
   67.3% incl (`karte_t::sync_step` overall 69.5% incl). The dominant single leaf cost: the
   per-step walk over the synced moving-object lists itself, before the objects' own sync_step
   bodies — a raw iteration/memory-bandwidth cost on a map with this many moving objects.
2. **Convoy physics & stepping — `convoi_t` (simconvoi.cc), `vehicle_base_t`/`convoy_t`.**
   `convoi_t::sync_step` 22.4% incl; `calc_acceleration` 18.9% incl / 8.3% self;
   `vehicle_base_t::do_drive` 10.0% incl; `convoy_t::calc_move` 6.1% incl;
   `convoy_t::calc_min_braking_distance` 3.0% incl; the sync-safe fixed-point `float32e8_t`
   operators ~7% self combined (`operator*` 4.9%, `operator+` 1.2%, `operator/` 0.6%).
   Immediately after loading the fixture there is a mass reroute wave (the first step emits
   ~10⁵ route-search log lines at -debug ≥ 2 in DEBUG builds) [EXECUTION-VERIFIED:2026-09-09].
   **ex-15 fuel path.** The legacy charge, used by a mode whose `fuel_per_kwh` is zero, was
   2.26% inclusive on the earlier canonical 120 s capture. A 2026-12-03 capture on the same
   fixture (Profile (server), 4 threads, 120 s window, 337,376 ETW samples) measured 2.490%
   inclusive / 0.239% self with the legacy inputs. The legacy inputs appear as
   `convoy_t::calc_effective_target_speed` 0.277%, `checked_fuel_multiplication` 0.035%,
   `convoi_t::get_weight_summary` 0.135% and `convoi_t::update_weight_summary` 0.076%
   (inclusive figures overlap). The checked multiplication fell from 0.265% to 0.035% when the
   division-based overflow check was replaced by a 128-bit multiply check; the full
   weight-summary lookup is small on this fixture. The legacy function runs for every powered
   vehicle each time the vehicle moves to the next tile and asks
   `convoi_t::calc_max_physical_speed` for the convoy-level value with the convoy's current
   `weight_summary_t`; that method caches the result for the current `weight_summary_t` and
   clears it when the summaries it depends on are invalidated (`cd_max_physical_speed` in
   `convoy.h`). The cubic solution runs `signed_power`, `float32e8_t::exp2` and
   `float32e8_t::log2`, so the cache is significant; an equivalence check over 280,396 hits found
   no difference.

   The work-based charge, used when `fuel_per_kwh` is non-zero, does not call
   `calc_max_physical_speed` or `calc_effective_target_speed`. `convoy_t::calc_move` computes one
   `fuel_step_t` per movement step (kinetic-energy change, cached medium force and slope force),
   and `vehicle_t::calc_fuel_consumption` splits it by the vehicle's tractive share and distance.
   The land rolling sum, water mass factor and air drag sum are cached in `weight_summary_t` on
   loading changes. A fresh canonical measurement of this path is not yet recorded; the legacy
   figures above do not describe it [EXECUTION-VERIFIED:2026-11-24 ex-15 @ 1ddc256 (2.26% legacy);
   2026-12-03 ex-15 @ 92fc5ec plus working tree (2.490% legacy inputs)].
3. **City traffic — `private_car_t::sync_step` 18.6% incl / 9.0% self (`hop_check` 7.4% incl);
   `pedestrian_t::sync_step` 1.2% self.**

   **ex-15 road following** (canonical fixture, Profile (server), 4 threads, 120 s window; two
   captures) [EXECUTION-VERIFIED:2026-11-30 ex-15 @ 2744482 plus working-tree stationary leader
   refresh]: `road_space::following_limit` is 32.3-33.4% self and 33.4-33.6% inclusive of matched
   in-game samples, `private_car_t::do_drive` is 44.4-44.7% inclusive, and
   `road_vehicle_t::do_drive` is 2.8% inclusive. The function scans the road users on the current
   and next tile and returns after `karte_t::get_road_occupancy()` when neither tile has another
   road user. It runs for every moving road user each sync step, for every stopped private car
   through `private_car_t::try_resume_behind_leader`, and for a stationary road convoy that holds
   a cached `road_vehicle_t::following_leader` record. The private-car calls dominate the total;
   the convoy refresh adds one occupancy-gated scan per stationary convoy per sync step.
4. **Passenger generation — `stadt_t` (simcity.cc) / `karte_t`.**
   `karte_t::generate_passengers_or_mail` 4.8% incl (`step_passengers_and_mail_threaded` 4.9%
   incl), `karte_t::find_destination` 3.0% incl. Monthly cadence; city *growth* is not hot
   [RECOLLECTION:2026-09-09, consistent with the measured absence of growth functions].
5. **Map/ground access — `grund_t::get_weg` 3.4% self, `karte_t::lookup` 2.4% self,
   `grund_t::get_neighbour` 2.6% incl, `planquadrat_t::get_boden_in_hoehe` 1.0% self.**
   Raw lookup cost over huge maps; parts of the tile walk are multi-threaded — machinery and its
   fragility: [threading](threading.md).
6. **Halt cargo handling — `karte_t::check_transferring_cargoes` 2.6% incl / 2.6% self
   (`haltestelle_t`, simhalt.cc).** Moderate, not dominant.
7. **Route search (A\*) — `route_t::intern_calc_route` (dataobj/route.cc).** Minor in *steady
   state* on this fixture: `route_t::find_route` ~1.2% self in the measured window — the
   continuous heuristic-failure diagnostics (`heur` ~10× `cost`
   [EXECUTION-VERIFIED:2026-09-09]) do not translate into a top steady-state cost. Concentrated
   in the post-load reroute wave instead. `max_route_steps` (simuconf, default 1.5M) bounds
   search memory.
8. **Path explorer — `path_explorer_t` (path_explorer.{h,cc}).** Centralised, steppable
   routing database; budgeted per step via `limit_set_t`; runs concurrently and governs how
   quickly in-game routes update, not framerate [RECOLLECTION:2026-09-09]. The routing search is one
   Dijkstra per origin over an expanded `(halt, arriving transport)` state graph built from the
   full connexion-rebuild candidate list (177,672 candidates against 108,542 deduplicated connexions on
   the gargantuan passenger class). The finished and working matrices are 6 B/cell. The budget
   unit is origins per step: `default_explore_paths` is 16; the controller targets
   `path_explorer_time_midpoint` (64 ms code default; the shipped simuconf sets 128 ms). At the
   default 8192-step request interval the duty cycle depends on server speed and pass duration;
   the controller is dormant between requests and budget-capped during a pass. A complete
   rebuild with no per-step time limit on the gargantuan fixture (load excluded) measures
   **≈68 s**; peak working set 3,880 MB; peak private bytes 3,911 MB (two runs, median). The
   routing search is 10.5-11.7 s per large passenger class with the three-thread pool
   (1.55-1.71x over single-thread). The current search uses dynamic origin claiming, a value
   heap and a grouped edge stream; an instrumented full run measures 80.2 s and the large-class
   wall about 12.5 s. The engine's
   times matched a standalone Dijkstra over the same candidate list on all 27,989,638 finite
   pairs (zero differences; 0.13% tie-order next-transfer differences). Through candidates
   across couplings are direct connexion-rebuild edges; they measured within run-to-run noise (0/10/50
   couplings, 2026-11-07). Query cost was 0.5% incl on the gargantuan fixture (`path_explorer_threaded`
   0.007%) [EXECUTION-VERIFIED:2026-09-10]. User datum 2026-11-06: CPU cores are underused
   during normal gameplay even on large maps, and route staleness is a real in-game problem, so
   extra path-explorer threads and higher CPU load to shorten the rebuild cycle are worthwhile,
   subject to the sync rules [RECOLLECTION:2026-11-06]. A mid-refresh revision-9 save carries the
   finished matrix only; a load restarts the current compartment and keeps the previous finished
   matrix; the measured join loss is ≈8-9 s expected / ≈17-18 s worst at
   128 ms and 5.6 steps/s. Optimisation options →
   [path-explorer-optimisation](path-explorer-optimisation.md).

9. **Display — simview/simgraph pipeline.** Secondary in server-paced running on this fixture
    (`main_view_t::display_region` 4.9% incl), but dominated a CaptureGui window on the small
    demo map (73% incl) — display share is workload-dependent; use CaptureGui + -Trace for
    graphics-code hotspots, `Times` mode for micro-benchmarks. Details: [rendering](rendering.md).
10. **Savegame load — `karte_t::load` (simworld.cc) + loadsave/io layers.** ~78 s to the load
    plateau for this fixture [EXECUTION-VERIFIED:2026-09-10]; dominates server rotations and
    client joins. Profile with `-TracePhase Load`. Measured load-phase split on `bb6-apr-2010.sve`:
    zstd decompression ~61% incl (`ZSTD_decompressSequences_default` ~52%), main-thread world load
    ~22% incl (`plans_finish_rd` ~13%, largely `grund_t::calc_back_image` ~6% and
    `wasser_t::calc_image_internal` ~6.5%), pakset/startup ~3%. Linking the optimised `x64_Release`
    zstd cut Load wall time on `bb6-apr-2010.sve` from 42 s to 16 s (~2.6×); world-load image
    computation is then the leading in-phase cost [EXECUTION-VERIFIED:2026-09-20].

### Weighted-selection index (`weighted_vector_tpl<T>::at_weight`)

`weighted_vector_tpl<gebaeude_t*>::at_weight` selects the origin and destination building for
every passenger and mail packet. Each node stores the cumulative weight beside the element
pointer (16 bytes per node). A parallel coarse array stores the start weight of every 16th node
(0.25 bytes per node). `at_weight` binary-searches the small dense array and then scans at most
16 nodes; the selected node is the last one whose cumulative weight is at most the target. Every
mutation updates only the coarse entries from the changed index onward. The function is 1.62% self on
the canonical 120 s capture. An equivalence check over the canonical world-generation case found
no difference [EXECUTION-VERIFIED:2026-11-24 ex-15 @ 1ddc256].

### Month-change cost (`karte_t::new_month()`)

Measured 2026-11-24 on `month-change-test.sve`: `Profile (server)|x64`, threads 4, canonical
Capture (`scripts/run-perf-suite.ps1 -Mode Capture -Save month-change-test.sve`), first month
boundary after load [EXECUTION-VERIFIED:2026-11-24 ex-15 @ f74322b648]. The phase list of
`karte_t::new_month()` is in [simulation-core](simulation-core.md); the waiting-times update in
the halts phase is in [routing-and-scheduling](routing-and-scheduling.md).

The whole month change costs 172-178 ms, all of it a single main-thread stall. Phase times (ms),
in order; each label names the code region that it encloses: history 0, ways 33-37, maxspeeds 1,
minimap 0, players 12-13, convois 35-36, factories 13-14, factory-close 0, industry-infill 0,
attractions 11, cities 26-28, electricity 0, halts 41-42, depots 0, scenario 0, new-year 0,
builders 0, substations 0, recalc-speed 1, toolbars 0, pax-weights 0, road-times 0, pedestrians 0,
path-explorer 0.

Inside the halts phase, over the 3,403 halts, the waiting-times ageing loop takes 36 ms;
`check_nearby_halts()` and the financial-history roll take single-digit milliseconds. The ageing
loop iterates 156,431 entries of `haltestelle_t::waiting_times`, of which 129,762 are stale (month
counter at least 1, meaning that no sample has been stored since the previous month change). For
each stale entry it asks `get_service_frequency()` for the entry's (goods category, destination
halt) pair; during the update those values come from a per-halt batch table
(`build_service_frequency_batch()`) that computes every pair in one pass over the registered
lines. Each registered line's contribution to the service frequency (its round-trip timing, calls
at this halt, and the interval derived from them) does not depend on the destination, so the batch
pass computes it once per line [EXECUTION-VERIFIED:2026-11-24 ex-15 @ f74322b648].

Cross-cutting rules that protect these paths: Simutrans `tpl/`/`utils/` containers instead of std
(profiled faster for these workloads) [project-notes](project-notes.md); plain integers over floats
in sync-critical code (also faster) [project-notes](project-notes.md); multi-threaded simulation
must not be perturbed without reading [threading](threading.md) and
[sync-and-determinism](sync-and-determinism.md).

### SIMD applicability — summary

The simulation has no SIMD kernel. The routing search is a scalar graph search.
Outside the path explorer there is no drop-in SIMD target in the current code shape, and
integer-only SIMD is the determinism ceiling for synced code. Constraints and per-hotspot
verdicts: [simd-applicability](simd-applicability.md).

### Path explorer optimisation — summary

The routing search is one Dijkstra per origin over the expanded `(halt, arriving transport)` state graph
built from the full connexion-rebuild candidate list. Finished and working matrices are 6 B/cell; the O(H²)
memory limit remains. Measured on the gargantuan fixture: a complete rebuild with no per-step time
limit takes ≈68 s; the routing search takes 10.5-11.7 s per large passenger class with three pool
threads; peak working set is 3,880 MB and peak private bytes 3,911 MB. The engine's times matched a
standalone Dijkstra over the same candidate list on all 27,989,638 finite pairs (0.13% tie-order
next-transfer differences). The current search uses a grouped edge stream, a value heap and dynamic
origin claiming; an instrumented full run measures 80.2 s and the large-class wall about 12.5 s.
A GPU backend for the graph search is unassessed. Per-packet route search at decision time is not
used. Full assessment: [path-explorer-optimisation](path-explorer-optimisation.md).

## Open questions

- Exact fixture map dimensions and object counts (convoys, halts, cities, ways) — worth recording
  once extracted for hotspot reasoning; not yet measured.
- Why is `sync_list_t::sync_step` itself (not the objects it steps) 23.7% *self*? Candidates:
  list iteration cost at this object count, cache misses on the node walk, or inlining
  attribution artefacts. Investigate before attempting optimisation.

- Path-explorer measurement questions: the current full refresh, routing-search per-class time, pool
  scaling, RAM and accuracy are measured (≈68 s gargantuan rebuild; 10.5-11.7 s per large
  passenger class; 3,880 MB peak working set / 3,911 MB private; exact times against a
  standalone expanded-state Dijkstra). The current search uses dynamic origin claiming, a value
  heap and a grouped edge stream; the instrumented full run is 80.2 s and the large-class wall
  about 12.5 s. The client join/revision-9 roundtrip passes (285 common route hashes over 120 s).
  Comfort-based route choice adds about 20% to a complete rebuild of the route tables with no
  per-step time limit on the gargantuan fixture: 57.1 s with it off versus 68.6 s with it on
  (median of two runs, four threads). The added cost is the search-time rule that prevents a
  passenger from changing transport only to get a fresh comfortable-time allowance for the next
  leg; its ride-time lookup is cached per search state. On `pe-without-paths.sve` the same rebuild
  took about 15 s off and 22 s on.
  Open: exact mid-pass resume versus restart-on-load; the O(H²) memory
  limit → [path-explorer-optimisation](path-explorer-optimisation.md).
- The A\* heuristic failures on this map (heur ~10× cost, diagnostics fire continuously at
  -debug ≥ 2): artefact or improvable? Steady-state route search is only ~1% self, so this is a
  post-load-wave problem, not a steady-state one; investigate with a Load-phase or
  immediate-post-load trace before touching the heuristic.
- How much of the `check_road_connexions_threaded` cost is the private-car route
  recording's per-class path walk? For every recorded destination the search walks
  the path once and sums the journey time at each passenger class's average car
  speed as well as at the global average speed used by the search; the route-map
  backtrace is a separate walk. The recorded 1.5% thread-attribution figure does
  not separate the per-class walk; measure with the canonical suite before
  treating it as a small part of the route-check cost.
- The ~30 startup tunnel-builder menu errors with pak128.Britain-Ex-0.9.4 on current master:
  possibly pakset/menuconf mismatch; worth investigating later
  [RECOLLECTION:2026-09-09 user: not now].
- Mapgen: source of the Optimised-debug factory-placement config-sensitivity. Town placement
  returning fewer towns than requested (42 of 50 on the canonical 1024² seed-42 case) is
  accepted as intended: the placement search gives up after a bounded effort when no suitable
  space is found [RECOLLECTION:2026-11-24 user]. Keep placement-based test asserts bounded
  accordingly.
- Month change: the largest phases after the halts phase (convois, ways, cities and factories) are
  the candidates for the next reduction; and whether the 156,431-entry waiting-time map walk
  itself is worth restructuring.
- The main-thread object-list and way accessors (`objlist_t::bei_main_thread` and the
  `grund_t::obj_bei_main_thread`/`get_weg_main_thread` variants) remove the `objlist_t` seqlock
  from road movement code. On MSVC x64 their measured effect is within run-to-run noise, where
  uncontended atomic loads on a cached line cost about the same as plain loads. Whether they
  help GCC/Clang or weakly ordered targets is unmeasured.
