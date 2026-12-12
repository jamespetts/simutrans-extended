---
status: reviewed
verified: none
---
# Knowledge base index

Retrieval protocol: choose docs from the **read when** keys below; load only what the task
needs; never bulk-load this folder. Claim tags and doc rules: [conventions](conventions.md).
Agent hard rules: [../AGENTS.md](../AGENTS.md).

Simulation and presentation domain docs each carry a **Performance hotspots** section: the
measured hot spots for that area in summary, so performance-aware work does not require reading
[performance](performance.md) (which holds the full inventory, the profiling method, and the
measured provenance) first.

Note: the documents may be nested. Only top level documents are shown here.

## Orientation

- [project-overview](project-overview.md) — read when context is needed on what this project is, where it came from, and how it relates to Standard Simutrans.
- [glossary](glossary.md) — read when Simutrans/Extended vocabulary is unclear in code, comments, or conversation.
- [repo-map](repo-map.md) — read before navigating the tree; to tell real source from clutter, ignored artefacts, or dead legacy files.
- [external-forks](external-forks.md) — read when comparing our branches with an external fork (the Ranran `simutrans-extended-plus` fork), assessing whether fork work is already upstreamed, or checking that work's savegame/determinism properties.
- [conventions](conventions.md) — read before writing/updating any doc.
- [claim-tags](claim-tags.md) — read before interpreting claims or statuses.
- [project-notes](project-notes.md) — read at the start of most code tasks: short cross-cutting notes that are easy to miss.
- [known-bugs](known-bugs.md) — read when starting any bug-fix task, triaging a failure, or after fixing any bug (the list must be updated); open bugs only, priority-ranked; entries are unverified forum-derived leads (doc exempt from user review — never mark reviewed).
- [project-architecture](project-architecture.md) — read when designing new systems or making cross-cutting changes: mandatory architectural constraints and invariants.
- [documentation-architecture](documentation-architecture.md) — read before authoring or restructuring any KB doc: what belongs in docs vs. code; visibility, size and canonical-location rules.
- [ex-15](ex-15.md) — read for ANY work on the ex-15 branch: the next major version, feature status, branch topology, contributors.

## Design & planning

- [high-level-design-goals](high-level-design-goals.md) — read when doing any design work on a feature: the project's normative design goals (realism, economics, multiplayer balance) that new features must serve.
- [project-roadmap](project-roadmap.md) — read when planning what features to add in what order: registry of planned features with balance-critical/simple/15.x markers; also check after implementing a feature to close its entry (per [conventions](conventions.md)).
- [road-vehicle-operations](road-vehicle-operations.md) — read when planning or reviewing road vehicle queueing, stop pull-over, terminal stand capacity, motorway lane positions, private car occupancy, or private car information links.
- [bot-api](bot-api.md) — read when planning the replacement of the in-engine AI planners with an external MCP/LLM controller, keeping the existing AI player UI and player types, scoping the single-player AI Company first release, assessing how much work an AI coding agent can carry, defining a future deputy manager, adding query, finance or planning functions to the Squirrel API, or automating a company in a single-player or network game.
- [data-layout-and-design-style](data-layout-and-design-style.md) — read when choosing or reviewing a container/data layout, wondering whether a path is OOP or data-oriented, or considering restructuring a hot path for cache/bandwidth reasons.
- [simd-applicability](simd-applicability.md) — read when considering SIMD/intrinsics work in any simulation code path: baseline-ISA and determinism constraints, per-hotspot verdicts, and the absence of a simulation SIMD kernel.
- [path-explorer-optimisation](path-explorer-optimisation.md) — read when doing ANY work on path-explorer (routing database) performance or memory, changing route semantics, or considering per-packet routing, SIMD or GPU for routing: the expanded-state per-origin Dijkstra, full connexion-rebuild candidates, state graph, pool, revision-9 savegame, measurements and future work.
- [frame-pacing-smoothness](frame-pacing-smoothness.md) — read when investigating network-play jerkiness (burst–hang pattern), frame/step cadence, client pacing margins/clamps, or when proposing changes to FIX_RATIO pacing or the pacing tunables: mechanism, root-cause analysis and assessed improvement options.

## Build, data & infrastructure

- [build-and-toolchain](build-and-toolchain.md) — read when compiling anything, touching build files/CI, packaging releases or nightlies, dealing with the Bridgewater-Brunel VPS/server pipeline, or dealing with backend libraries (SDL, PNG, zlib, ICU).
- [vps-migration](vps-migration.md) — read when planning or starting the Bridgewater-Brunel VPS migration, setting up OpenCode/AI-assisted server configuration on a new server, or reproducing the test harness off GitHub CI. Future plan (not started); delivered as interactive step-by-step configuration sessions with the user.
- [savegame-versioning](savegame-versioning.md) — MANDATORY read before touching load/save code, simversion.h, rdwr methods, or anything version-negotiation related (AGENTS.md rule 5).
- [data-and-pak](data-and-pak.md) — read when touching descriptors (desc classes), pak/pakset data, makeobj, settings, or the dataobj/ layer.
- [translations](translations.md) — read when adding, changing or debugging any user-facing text: translation keys, language (.tab) files, Simutranslator workflow, city/street name lists, in-game help pages, or pak-embedded object texts; deeper subdocs are keyed from it.
- [network](network.md) — read when changing the networking system itself: transport/packets, command framework, connection lifecycle, frame sync & pacing, checklist mechanics, admin/nettools, announcement. Change-restricted (AGENTS.md rule 5). For ordinary simulation-code work you normally need sync-and-determinism instead.

## Simulation

- [sync-and-determinism](sync-and-determinism.md) — MANDATORY read when touching ANY code that changes simulation state (step()/sync_step() work, tools, RNG, threading of simulation work, rdwr of synced state): the rules that keep server/clients in sync. Sync-sensitive (AGENTS.md rule 5).
- [threading](threading.md) — MANDATORY read when touching the threading MACHINERY itself: adding/removing/reconfiguring threads, thread lifecycle and the start_*/await_* helpers, barriers/mutexes/semaphores, thread_local state, per-thread buffers, display/save/map-loop threads, diagnosing races/deadlocks/hangs, MULTI_THREAD build configuration. Routine simulation changes that merely run within the existing threaded patterns do NOT need this doc — the rules for threaded simulation work live in [sync-and-determinism](sync-and-determinism.md), which is sufficient there.
- [simulation-core](simulation-core.md) — read when touching root-level sim*.cc/h: world, main loop, stepping, tools, interaction, events, messages, units, memory, debug.
- [scale-factoring](scale-factoring.md) — read when touching per-month or per-tile quantities (industry production/consumption, demand, fixed maintenance, fares) or the `meters_per_tile`/`bits_per_month`/`base_*` scale settings: how nominal pakset figures are converted to the actual game scale, and which figures are pakset-specific.
- [world-and-ground](world-and-ground.md) — read when touching the map/plan, ground tiles, ways, climates, terraforming, or place-finding.
- [objects](objects.md) — read when touching obj/: things placed on tiles (buildings, signals, signs, trees, pedestrians, city cars, labels, piers, etc.).
- [vehicles-and-convoys](vehicles-and-convoys.md) - read when touching vehicles, consists, convoys, depots, lines, or vehicle descriptors. **ex-15 hotspot.**
- [consist-recombination](consist-recombination.md) - read when touching coupling, uncoupling, consist orders, locomotive changes, through coaches, pick-up goods wagon collection, or the runtime re-formation of consists. **ex-15 hotspot.**
- [industry](industry.md) — read when touching factories/industries: factory descriptors & goods, the industry-density system, chain building and inter-factory linking, contracts mode, the production/consumption model, closure & upgrade, or industry generation. Keys its own nested docs.
- [city-growth](city-growth.md) - read when touching city growth, city borders, `cityrules.tab`, city building placement, or city special buildings: growth loop, border rectangle, candidate rules, growth margin, savegame/network and performance.
- [economy-and-passengers](economy-and-passengers.md) - read when touching passenger/mail generation, players/finance, or fares. City growth and city borders: [city-growth](city-growth.md). Factories/industries and goods: [industry](industry.md).
- [cost-of-capital](cost-of-capital.md) — read when touching company borrowing, the Credit Rating, loans and bonds, the Asset Ledger or Tax Written-Down Pool, classifying expenditure as revenue or capital (including vehicle overhauls and upgrades), or the split of way replacement costs between Revenue Renewal and Capital Improvement.
- [routing-and-scheduling](routing-and-scheduling.md) — read when touching path exploration, routing, stops (halts), connections, or schedules. **ex-15 hotspot.**
- [signals-and-blocks](signals-and-blocks.md) — read when touching signals, signalboxes, reservations, block working, or train movement authority. Sync-sensitive (AGENTS.md rule 5).

## Presentation & platform

- [gui](gui.md) - read when touching windows, frames, GUI components, themes, or any user-interface work; every UI design change requires the mandatory visual verification procedure.
- [rendering](rendering.md) — read when touching drawing, graphics backends, images, colours, or the viewport.
- [scripting-and-tests](scripting-and-tests.md) — read when touching the Squirrel VM or API, scenarios, or the automated tests in tests/, when assessing what world state a script can read, or when locating a feature's scripting and testing doc under scripting-and-tests/.
- [performance](performance.md) — read when doing ANY performance work, profiling or benchmarking, or when a change touches code that runs under step()/sync_step(): the canonical profiling suite (gargantuan-save fixture, scripts/run-perf-suite.ps1) and the full hotspot inventory. Per-area hotspot summaries live in the domain docs themselves (see the protocol note above).
- [utilities](utilities.md) — read when touching tpl/ containers, utils/, sys/ platform backends, sound/music, or unicode/ICU. Threading → [threading](threading.md).
