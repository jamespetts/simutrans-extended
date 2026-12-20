---
status: reviewed
verified: ex-15 @ ad1815c (rest); ex-15 @ 957d5ced8, Squirrel restoration (scripting note); revenue classification @ 872055d188 (2026-11-24); maintenance series split and toll/powerline indexing (2026-11-29); building and vehicle staff costs (2026-11-29); fuel accounting and accrual inclusion and multi-traction vehicles (2026-11-30); second-hand market and coupled-set listing (2026-11-30); stock entries and force-new purchase (2026-12-01); per-mode replenishment counters and Replenishment Method (2026-12-02); equity finance state (2026-12-02); fleet management state (2026-12-02); fleet management action, plan and policy editors, composition editor, flow check and Lines expansion (2026-12-03); per-mode fuel remainders and revision 30 (2026-12-03); work-based fuel charge, fuel duty and revision 31 (2026-12-03); signed fuel credit at revision 32 and single air-resistance source (2026-12-04); ex-15 @ 95dcd9caa5: one-force charge, fuel mass and reserves at revision 34, trailing drag at revision 33 and vehicle pak version 20 (2026-12-04); bridge way maintenance (2026-12-07); headquarters depot allowance and revision 35 (2026-12-07); dividend policy bounds and revision 36 (2026-12-08); vessel-grouped displacement hull drag scaling (2026-12-08); in-engine AI replacement direction (2026-12-08); industry density unit 1000 and Extended save revision 38 (2026-12-09); replacement disposal choices and second-hand purchase preference at Extended save revision 39 (2026-12-11); halt road save conversion at Extended save revision 41 (2026-12-13); simplified-maintenance halt replenishment (2026-12-13); consist-order Replace Flag at Extended save revision 42 (2026-12-13); consist-order Replace Flag player control (2026-12-14); loose stock replenishment at a halt (2026-12-14); traction change shortcut, spare vehicle selection window and disassembly flag @ ex-15 @ 646073946f (2026-12-17); route distance cache and depot destination range checks (2026-12-18); help documentation rule (2026-12-19); vehicle crew counting note (2026-12-20)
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
- (ex-15) Outside capital, the dividend instruction, the market rating and the shared
  market appetite are synced state saved at Extended save revision 28. All rating and appetite
  arithmetic is integer. [equity finance](cost-of-capital/equity-finance.md) [CODE 2026-12-02]
- (ex-15) Fleet Management state is saved at Extended save revision 29: the depot job
  type is packed into the job-state byte, and disposal records, policy definitions and the policy
  log belong to each player. `TOOL_FLEET_ACTION` carries selectors and one Consist id so that a
  plan row changes one Consist on every peer. Advise and Draft policies are evaluated only in the
  interface; Automatic policies run in `player_t::step_fleet_policies()`. The replacement disposal
  choice and second-hand purchase preference are saved in `replace_data_t` at Extended save
  revision 39. [fleet management](ex-15/fleet-management.md) [CODE 2026-12-11]
- (ex-15) The per-mode fuel remainders (`vehicle_t::fuel_remainder_milli[]`)
  are saved at Extended save revision 30; a save at revision 29 or earlier loads them as zero.
  They are signed from revision 32: a negative value is a regenerative credit carried forward,
  and revisions 30-31 stored the non-negative fractional part as an unsigned short.
  [CODE 2026-12-04]
- (ex-15) The fuel charge uses per-mode `fuel_per_kwh`, `fuel_per_km`,
  `aux_fuel_per_hour` and `regen_braking_percent`, and per-vehicle `fuel_ref_weight` and
  `fuel_model` (vehicle pak format version 20). A direct `fuel_per_kwh` is per engine or motor
  output kWh; the charge divides the rail work by `gear * power_output_ratio`. A reference
  `fuel_per_km` is a vehicle burn at the reference condition and is not converted. Fuel duty is a sparse additive series in
  `config/prices.tab`, booked to `ATV_FUEL_DUTY`, and saved at Extended save revision 31; an older
  save loads zero duty. The reference burn and the reference mass that read descriptor child nodes
  are cached on first use after loading, not in `vehicle_desc_t::loaded()`. [CODE 2026-12-04]
- (ex-15 only) `finance_t::maintenance[]` stores nominal totals per price series: every building, including
  all halt types and station extensions, and transformers use `buildings`; ways, bridges, tunnels, wayobjects,
  roadsigns, piers and powerlines use `infrastructure`. The month change applies each series once.
  [CODE ex-15, maintenance series split, 2026-11-29]
- (ex-15) Ways on bridges book their own per-tile way maintenance in addition to the
  bridge's structure maintenance; a bridge descriptor's maintenance is the structure-only amount.
  [CODE 2026-12-07]
- (ex-15) Simplified maintenance replenishes range at every halt and treats no depot as
  a replenishment point; `convoi_t::hat_gehalten()` calls `convoi_t::complete_replenishment()` on
  arrival, so a pre-15 save needs no depot. `on_replenish` replacement is unavailable. [range-stops-replenishment](ex-15/range-stops-replenishment.md) [CODE 2026-12-13]
- (ex-15) The Depot Allowance per Headquarters Level is parsed from
  `depots_allowed_with_hq_level[level]` and saved in `settings_t` at Extended save revision 35; a
  missing level or the value `unlimited` makes that level and all later levels unlimited.
  [headquarters-depot-allowance](ex-15/headquarters-depot-allowance.md) [CODE 2026-12-07]
- (ex-15) The dividend policy is bounded by
  `settings_t::minimum_dividend_payout_percent` and
  `settings_t::maximum_dividend_reserve_floor_months`, saved at Extended save revision 36. A
  policy command outside the bounds is refused by `finance_t::set_dividend_policy`; a loaded
  policy and the preset buttons are clamped to them.
  [equity finance](cost-of-capital/equity-finance.md) [CODE 2026-12-08]
- (ex-15) Industry density unit is `1000 / max(distribution_weight, 1)` from Extended save
  revision 38; a pre-38 save loads with proportion and override multiplied by 10 and actual density rebuilt;
  a simuconf override is read in the legacy 100-based unit, converted on read. [industry](industry.md) [CODE 2026-12-09]
- (ex-15) A revision-40-or-earlier savegame that stores `halt_mode` road value -1 loads
  the road as `oneway_mode` when its saved `ribi_mask_oneway` removed an unmasked `ribi` direction,
  otherwise as `twoway_mode` with the mask cleared; revision 41 and later never store -1. [CODE 2026-12-13]
- (ex-15) A consist-order slot carries a Replace Flag saved at Extended save revision
  42 and set by the "Replace the vehicle here" checkbox on a consist-order slot: the slot does not
  keep the vehicle already in its position and prefers a fully replenished candidate. [consist recombination](consist-recombination.md#matching-and-commit) [CODE 2026-12-14]
- (ex-15) Route distances between schedule Route stops are cached in
  `route_distance_cache_t`: one shared cache per line, one per lineless convoy, saved from
  Extended save revision 43; older saves load empty and fill lazily. Range selection compares
  cached route steps with the Odometer step budget, and range exhaustion gates replenishment at
  stops rather than stopping a convoy between halts. `convoi_t::go_to_depot()` treats a depot
  as a new destination and refuses a depot whose route exceeds the Odometer step budget.
  [range stops and replenishment](ex-15/range-stops-replenishment.md)
- (ex-15) Loose stock at a halt with a matching replenishment facility becomes fresh
  after its replenishment duration: `convoi_t::hat_gehalten` calls
  `haltestelle_t::refresh_loose_stock_replenishment` before matching, using the saved
  `collection_loose_since` and the descriptor duration. No new saved field.
  [consist recombination](consist-recombination.md#matching-and-commit) [CODE 2026-12-14]
- (ex-15) `schedule_entry_t::disassemble` is bit 20 of the existing 32-bit entry
  `flags`. `tool_change_depot_t::init()` case `'T'` writes it, with `lay_over`, on the one-entry
  schedule of a spare consist sent to a `haltestelle_t::can_lay_over()` stop; on arrival
  `convoi_t::disassemble_at_stop` splits the vehicles into individual laid-over convoys with
  recipient Any. The flag uses the existing save and schedule string serialisation of `flags`.
  [consist recombination](consist-recombination.md#spare-vehicle-delivery-and-disassembly)
  [CODE 2026-12-17]
- (ex-15 only) Policy amounts with no dedicated prices.tab series use `general`: the private car toll,
  the non-revenue component of player way tolls, and powerline revenue. Tolls apportioned from actual
  fare revenue are not indexed again. [CODE ex-15, toll and powerline indexing, 2026-11-29]
- (ex-15 only) Building staff is a per-player headcount accumulator
  (`finance_t::staff_hundredths[TT_MAX][MAX_STAFF_TYPES]`), charged from `staff.tab` by
  `finance_t::get_staff_costs_with_bits` without a prices.tab index. Vehicle and building staff
  both book to `ATV_STAFF_COST`. [CODE ex-15, staff costs, 2026-11-29]

- (ex-15 only) Vehicle purchases are capital expenditure; all later vehicle work (maintenance,
  overhauls, automatic upgrades) is revenue expenditure, never capitalised. Rule:
  [ex-15 economy registry](ex-15/economy-and-vehicles.md). [RECOLLECTION:2026-11-24 user statement]
- (ex-15) Multi-traction vehicles: `vehicle_desc_t` stores up to four modes;
  `convoi_t::traction_mode` is a transient cache selected in priority order; each mode has its
  own `km_since_last_replenish` counter, and battery and fuel cell modes recharge from the
  electrified way at the standard rate unless the pak sets
  `recharge_from_electrified_way=0`. [CODE 2026-12-02;
  [bimode-vehicles](ex-15/bimode-vehicles.md)]
- (ex-15 only) Fuel is booked to `ATV_FUEL_COST` by `vehicle_t::book_fuel_consumption`; staff
  is booked to `ATV_STAFF_COST`. Both are included in `ATV_EXPENDITURE`, so accrual operating
  costs include them. [CODE 2026-11-30]
- (ex-15 only) Second-hand listings are world state owned by `second_hand_market_t`
  (`simdepot.*`): a listed vehicle leaves `depot_t::vehicles` but remains the seller's asset
  and still incurs fixed maintenance at `second_hand_listing_t::origin_depot`. A vehicle is
  listed and bought together with the vehicle types it must run with; for example, a steam
  locomotive and its tender are listed and bought as one set. The depot purchase
  list shows one entry per loose vehicle type; it sends `'a'` or `'i'` to
  reuse the oldest loose vehicle, while the new entry sends `'A'` or `'I'` to buy
  new. The market, the per-vehicle second-hand purchase fields and
  `settings_t::scrap_value_percent` are saved from Extended save revision 26.
  [CODE 2026-12-01]

- (ex-15) Vehicle crew is counted once, in `convoi_t::get_staff_count()`: drivers by distinct non-zero
  `multiple_working_type` (the leading vehicle of that type supplies its declared number; a type of
  0 pays each vehicle), `staff_hundredths` summed and rounded up once, and `consist_staff` at the
  largest declared number. No window may recompute a headcount.
  [coupling-and-crew](ex-15/coupling-and-crew.md) [CODE 2026-12-20]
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

- Squirrel is compiled in with a broad application programming interface (API)
  (world/city/factory/halt/line/convoy/player/tiles/descriptors). The scenario host resumes
  suspended tool calls through `nwc_tool_t::callback_id`; schedule and consist-order data are
  script-accessible, while other Extended fields remain incomplete. [scripting-and-tests](scripting-and-tests.md).
- The in-engine AI planners are to be replaced by an external MCP/LLM controller. The AI types,
  classes, save blocks and UI stay as save-compatible shells; the first release controls AI
  Companies in single player, with the deputy manager later. [bot-api](bot-api.md). [USER-DIRECTION:2026-12-09]

- User-facing text: `translator::translate("English literal")` — the key IS the English text; missing or format-mismatched
  translations silently fall back to it. Details: [translations](translations.md). [CODE master @ 84b8345a4]
- Help documentation: when modifying or changing any user-facing feature, control or behaviour,
  update the affected help page under `simutrans/text/en/` in the same task; load the
  `help-text-writing` skill before writing, editing or reviewing any help page or help dialogue. [USER-DIRECTION:2026-12-19]

- (ex-15) The fuel charge is one force, one work quantity and one equation:
  `fuel = specific consumption * positive work + auxiliary * time`; `convoy_t::calc_move` stores the
  work from the one resistance force and the charge reads it. [fuel-consumption-model](ex-15/fuel-consumption-model.md) [CODE 2026-12-04]
- (ex-15) Per-mode `fuel_mass_kg[]` is part of `vehicle_t::sum_weight`; a mode's tank is
  `range * reference fuel per km`, and `refuel_for_leg` loads the next replenishment leg plus both
  `fuel_reserve_*` settings, capped at the tank. Saved with the burn fraction at revision 34. [CODE 2026-12-04]
- (ex-15) Only consumable modes carry fuel mass: `fuel_density[engine]` in
  `config/fuel.tab` (grammes per litre) converts volume fuel, steam uses grammes, and electric,
  battery, fuel-cell and hydrogen modes carry a fixed installation. [CODE 2026-12-04]
- (ex-15) `aux_fuel_per_hour` is a measured per-mode value, default 0, charged by
  `vehicle_t::charge_standing_aux` in every active service state except `INITIAL`, `EDIT_SCHEDULE`,
  `LAYOVER`, `MAINTENANCE` and `OVERHAUL`; the engine derives no default. [CODE 2026-12-04]
- (ex-15) `fuel_model` selects the active drag coefficient: `water_resistance` scaled by
  the vessel's displacement (the hull plus the vehicles coupled behind it up to the next hull) for a
  displacement hull, mass-scaled `air_resistance` for aerodynamic, and unscaled `air_resistance`
  for land, hovercraft and lighter than air. `trailing_drag_percent[]` is saved at revision 33. [CODE 2026-12-08]
- (ex-15) Vehicle pak extended version 20 and `MAKEOBJ_VERSION` 60.27 add the per-mode
  output ratios, `water_resistance`, the two cruise-altitude keys and `ground_fuel_km`; see
  [data-and-pak](data-and-pak.md). [CODE 2026-12-04]
- (ex-15) The engine physics is in place; the balance gate remains pakset data: measured
  `water_resistance`, `aux_fuel_per_hour`, `fuel_density`, corrected air speeds and reference
  sectors. `-physics_probe` reports the remaining failures. [fuel-physics-completion](ex-15/fuel-physics-completion.md) [CODE 2026-12-04]
- **Game geometry is not a measurement.** Tile heights (`TILE_HEIGHT_STEP`), the visual flight level
  and the gradient ramp are model parameters. Do not convert them to real metres or degrees; the real
  aircraft altitude is the separate `cruise_altitude` field, and the tile slope is not a real grade.
  The no-fabricated-value rule applies to fields that purport to represent a measured quantity, not
  to these named model parameters. `[USER-DIRECTION:2026-12-04]`