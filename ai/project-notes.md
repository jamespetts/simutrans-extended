---
status: reviewed
verified: ex-15 @ ad1815c (rest); ex-15 @ 957d5ced8 plus working-tree Squirrel restoration (scripting note); revenue classification @ 872055d188 (2026-11-24); maintenance series split and toll/powerline indexing (2026-11-29); building and vehicle staff costs (2026-11-29); fuel accounting and accrual inclusion and multi-traction vehicles (2026-11-30 working tree); second-hand market and coupled-set listing (2026-11-30 working tree); stock entries and force-new purchase (2026-12-01 working tree); per-mode replenishment counters and Replenishment Method (2026-12-02 working tree); equity finance state (2026-12-02 working tree)
---
# Project general notes

Short cross-cutting notes that are easy to miss — read at the start of most tasks
(AGENTS.md). Kept deliberately brief per [documentation-architecture](documentation-architecture.md)
rule 3; extended by user statements. Each note ≤3 lines, with tags/anchors.

- **No floating point in sync-critical code.** Unconstrained floating-point arithmetic is not
  portable across Windows/Linux/Mac and toolchains (libm transcendentals, FMA contraction,
  excess precision), so floats in synced code desync. Use plain integers wherever possible
  (strongly preferred for performance); `float32e8_t` (utils/float32e8_t.h) only where sync-critical
  code genuinely needs decimals (e.g. physics; much slower than float/int). double/float are safe
  only where results never need to stay in sync between peers [RECOLLECTION:2026-09-07; class and
  physics use CODE ex-15 @ 1b236a4f1: convoy.h, simunits.h]. Full constraint: [project-architecture](project-architecture.md).
  
- This code is old. Raw pointers are common. However, we now target C++14. Do not update the old code to the new standard
  without a stronger justification that the old code is in an old style. Only an actual bug, serious vulnerability or new
  feature can justify a rewrite. Any necessary rewrite should carefully consider performance.
   
- Saved games are fragile and versioned per datum. See [savegame-versioning](savegame-versioning.md) for details. 

- (ex-15 only) No booking of cost or revenue may use base-level .dat prices, or any function of them, that
  bypasses inflation adjustment (`karte_t::get_inflation_adjusted_price`, config/prices.tab; the API does not
  exist on master). [RECOLLECTION:2026-09-07; mechanism CODE ex-15 @ 91d9b252e] Status/audit: [ex-15 economy registry](ex-15/economy-and-vehicles.md).
- (ex-15 working tree) Outside capital, the dividend instruction, the market rating and the shared
  market appetite are synced state saved at Extended save revision 28. All rating and appetite
  arithmetic is integer. [equity finance](cost-of-capital/equity-finance.md) [CODE 2026-12-02]
- (ex-15 only) `finance_t::maintenance[]` stores nominal totals per price series: every building, including
  all halt types and station extensions, and transformers use `buildings`; ways, bridges, tunnels, wayobjects,
  roadsigns, piers and powerlines use `infrastructure`. The month change applies each series once.
  [CODE ex-15 plus working-tree maintenance series split, 2026-11-29]
- (ex-15 only) Policy amounts with no dedicated prices.tab series use `general`: the private car toll,
  the non-revenue component of player way tolls, and powerline revenue. Tolls apportioned from actual
  fare revenue are not indexed again. [CODE ex-15 plus working-tree toll and powerline indexing, 2026-11-29]
- (ex-15 only) Building staff is a per-player headcount accumulator
  (`finance_t::staff_hundredths[TT_MAX][MAX_STAFF_TYPES]`), charged from `staff.tab` by
  `finance_t::get_staff_costs_with_bits` without a prices.tab index. Vehicle and building staff
  both book to `ATV_STAFF_COST`. [CODE ex-15 plus working-tree staff costs, 2026-11-29]

- (ex-15 only) Vehicle purchases are capital expenditure; all later vehicle work (maintenance,
  overhauls, automatic upgrades) is revenue expenditure, never capitalised. Rule:
  [ex-15 economy registry](ex-15/economy-and-vehicles.md). [RECOLLECTION:2026-11-24 user statement]
- (ex-15 working tree) Multi-traction vehicles: `vehicle_desc_t` stores up to four modes;
  `convoi_t::traction_mode` is a transient cache selected in priority order; the single
  `km_since_last_replenish` counter tracks the first consumable mode and a battery recharges on
  electrified track at the standard replenishment rate. [CODE 2026-11-30 working tree;
  [bimode-vehicles](ex-15/bimode-vehicles.md)]
- (ex-15 only) Fuel is booked to `ATV_FUEL_COST` by `vehicle_t::book_fuel_consumption`; staff
  is booked to `ATV_STAFF_COST`. Both are included in `ATV_EXPENDITURE`, so accrual operating
  costs include them. [CODE 2026-11-30 working tree]
- (ex-15 only) Second-hand listings are world state owned by `second_hand_market_t`
  (`simdepot.*`): a listed vehicle leaves `depot_t::vehicles` but remains the seller's asset
  and still incurs fixed maintenance at `second_hand_listing_t::origin_depot`. A vehicle is
  listed and bought together with the vehicle types it must run with; for example, a steam
  locomotive and its tender are listed and bought as one set. The depot purchase
  list shows one entry per loose vehicle type; it sends `'a'` or `'i'` to
  reuse the oldest loose vehicle, while the new entry sends `'A'` or `'I'` to buy
  new. The market, the per-vehicle second-hand purchase fields and
  `settings_t::scrap_value_percent` are saved from Extended save revision 26.
  [CODE 2026-12-01 working tree]

- Use simrand() for a random number with a seed that can be synchronised among server/clients in a network game (i.e. for
  all RNG that needs to be deterministic among clients/server in a network game to stay in sync). Use sim_async_rand()
  for when this is definitely *not* necessary (e.g. RNG for a UI feature that does not need to be shared).
  Full rules: [sync-and-determinism](sync-and-determinism.md).
  
- The codebase is very large. Simulation changes can have complex and far-reaching effects that can be hard to predict
  without a very thorough understanding of the code. Use the document system to gain that understanding.
  
- Some of the simulation code is performance critical because, although this is an old game, we now commonly play with huge
  maps. Memory bandwidth is the biggest constraint, followed by CPU power and raw memory in that order. Treat all code that
  runs under step() or sync_step() (i.e. almost all live simulation code) as performance critical unless you can prove 
  otherwise. This means:  performance can justify less readable code, or code that needs more work to get right 
  (e.g. no duplicated checks) in these areas. *Always* give detailed consideration to the performance impact of *any* 
  change that runs under step() or sync_step(). How to measure this and where the hotspots are: [performance](performance.md).

- The engine is OOP-dominant; data-oriented design exists only as local hot-path optimisations. Structural causes of the
  hot-path costs and feasible DOD directions: [data-layout-and-design-style](data-layout-and-design-style.md). [CODE master @ fd4a025a2]

- Memory use is a first-class constraint: reducing it justifies a change even when the performance gain is small, and
  small performance gains are worthwhile when the coding cost is modest. [RECOLLECTION:2026-11-06]

- CPU cores are underused during normal gameplay even on large maps, and route staleness is a real in-game problem.
  More path-explorer threads and higher CPU load to shorten rebuild cycles are worthwhile, subject to the sync rules in
  [threading](threading.md) and [sync-and-determinism](sync-and-determinism.md). [RECOLLECTION:2026-11-06]

- Use the Simutrans container and utility classes (tpl/, utils/) instead of std (etc.) equivalents
  for new code: they are profiled to be faster for this game's workloads. Inventory + gotchas:
  [utilities](utilities.md). [RECOLLECTION:2026-09-07]

- Simutrans-Extended is multi-threaded with pthreads. It has unique (i.e. not in Standard) multi-threading for simulation
  code. These are bespoke designs that can be fragile but considerably improve performance. Modify only with great care.
  Network desyncs are a huge risk with even slightly incorrect multi-threading of simulation code.
  Mechanics/rules: [threading](threading.md); sync rules: [sync-and-determinism](sync-and-determinism.md).

- Squirrel is compiled in and its application programming interface (API) is broad
  (world/city/factory/halt/line/convoy/player/tiles/descriptors), but no AI
  script host is wired. The scenario host resumes suspended tool calls through `nwc_tool_t::callback_id`; schedule and
  consist-order data are script-accessible, while other Extended fields remain incomplete. [scripting-and-tests](scripting-and-tests.md).

- User-facing text: `translator::translate("English literal")` — the key IS the English text; missing or format-mismatched
  translations silently fall back to it. Details: [translations](translations.md). [CODE master @ 84b8345a4]