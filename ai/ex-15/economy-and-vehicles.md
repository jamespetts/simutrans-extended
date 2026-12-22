---
status: reviewed
verified: depot overhaul cost row (2026-12-22); ex-15 @ 0d41455e7; maintenance article and status, revenue classification and cargo policy @ 8ad14f9615 (2026-11-24); livery fallback @ 6656e7dce0 (2026-11-24); efe5757b13 (2026-11-25, per-line maintenance settings and simplified-maintenance compensation); maintenance series split, toll/powerline indexing and inflation audit (2026-11-29); on_replenish trigger @ d06ca65d09 (2026-11-29); building and vehicle staff costs and depot vehicle specification (2026-11-29); depot stock window queue priority and mothball controls (2026-11-29); consist terminology policy (2026-11-30); vehicle max_months_between_overhauls @ 25251e5f01 (2026-11-30); replacement timing controls, line Fleet and Depots tabs and depot storage replenishment timing (2026-11-30); availability time-share maintenance formula (2026-11-30); single overhaul due test (2026-11-30); overhaul-limit display in the depot specification and consist details (2026-11-30); staff-count accessors and maintenance-cost wording (2026-11-30); ATV_FUEL_COST and fuel-cost display (2026-11-30); replacer/overhaul interface status @ ce97f6a556 (2026-11-30); second-hand vehicle market (2026-11-30); coupled-set listing and purchase (2026-11-30); second-hand 2nd badge, status line and adjacent new/second-hand placement (2026-12-01); stock entries and force-new purchase (2026-12-01); overhauls and depot-visits status, replacer pooling note (2026-12-01); replacement execution from convoi_t::step() (2026-12-01); starting-money year scaling outside prices.tab (2026-12-01); conditional depot replenishment visits (2026-12-02); fuel charge inputs and per-mode remainders, save revision 30 (2026-12-03); work-based fuel charge, fuel duty and save revision 31 (2026-12-03); signed fuel remainder and save revision 32 (2026-12-04); Fuel Duty Prices curves and per-kilometre duty rows (2026-12-05); upgrade availability UI and replacer functional-incompleteness classification (2026-12-08); replacer order-insensitive matching, stock availability filters, skipped-order reports, replacement on replenishment and removal of depotless replacement from scope (2026-12-08); single-window Replace window as the authoring surface (2026-12-09); replacement disposal choices, second-hand purchase preference and coupled-set grouped replacement, save revision 39 (2026-12-11); coupling constraints and per-consist staff, service-only staff wages and integrated depot staff rows (2026-12-20)
---
# ex-15 feature status: economy, vehicles & replacer

**Covers:** descriptor/vehicle_desc.*, vehicle/vehicle.*, vehicle/air_vehicle.cc, simdepot.cc,
simconvoi.cc (maintenance/replace/finance), simtool.cc (depot disposal and second-hand tools),
dataobj/replace_data.h, gui/replace_frame.*, gui/convoi_detail_t.*, gui/depot_frame.*,
gui/components/gui_convoy_assembler.* (depot vehicle list and specification),
gui/prices_frame.*, simworld.{cc,h} (prices/fuel), player/finance.cc, dataobj/settings.*
(maintenance intervals and scrap percentage), descriptor/{reader,writer}/vehicle_*.cc,
building_desc (depot capacity).

Per-feature registry for the 15.x programme. Intent sources: forum threads 16980/17852/14991/22054
(post URLs inline); parent doc: [ex-15](../ex-15.md). Untagged claims are [CODE] at the frontmatter
value.

Detailed routine-maintenance status, defect links and outstanding design decisions:
[depot-maintenance](depot-maintenance.md) — read when working on availability, depot visits,
maintenance queues, maintenance duration, overhauls or overhaul finance on ex-15.

## Usage-based (wear) maintenance — IMPLEMENTED

- Intent: running cost rises with km since last overhaul (integer sigmoid), capped at
  max_running_cost; availability decays on the same curve
  [FORUM:https://forum.simutrans.com/index.php/topic,16980.msg161553.html,
  https://forum.simutrans.com/index.php/topic,17852.msg200693.html].
- .dat parameters: runningcost, max_running_cost (reader default running_cost×3),
  availability_decay_start_km, max_distance_between_overhauls, starting_availability,
  minimum_availability, maintenance_interval_km; aircraft analogues: max_takeoffs,
  availability_decay_start_takeoffs (`air_vehicle_t::get_availability` on takeoff cycles).
- `vehicle_t::get_running_cost(welt)` / `get_availability()`: sigmoid interpolation between the
  bounds (integer fixed-point `sigmoid()` in utils/simrandom.h — see below). Both are
  inflation-adjusted: the underlying `vehicle_desc_t::get_running_cost/get_max_running_cost`
  use `karte_t::get_inflation_adjusted_price`.
- Booking uses the wear-adjusted cost: `convoi_t::increment_odometer` bills
  `vehicle_t::get_running_cost` (not the descriptor-level cost), so the usage-based increase reaches
  the finances.
- The curve is driven by the integer fixed-point `sigmoid()` (utils/simrandom.h): a cubic
  smoothstep on [0, upper_bound] returning [0, `SIGMOID_SCALE`] (`SIGMOID_SCALE = 100000`),
  integer-only so it is network-safe (→ [sync-and-determinism](../sync-and-determinism.md)).
  Every caller divides the result by `SIGMOID_SCALE` to map the range, so the scale is shared
  rather than duplicated. `get_availability`/`get_running_cost` interpolate from the decay-start
  distance to `max_distance_between_overhauls`; the aircraft analogue interpolates from
  `availability_decay_start_takeoffs` to `max_takeoffs` [EXECUTION-VERIFIED:2026-09-20, exact
  fixed-point values and saturation checked by a transient test].
- REQUIREMENT: no booking of cost or revenue may use base-level .dat prices, or any function of
  them, that bypasses inflation adjustment [RECOLLECTION:2026-09-07]. A full audit of all booking
  paths against this requirement is outstanding (open question below).

## Vehicle overhauls — IMPLEMENTED

- .dat: initial_overhaul_cost (reader default base_cost/5), max_overhaul_cost,
  overhauls_before_max_cost, max_distance_between_overhauls, max_months_between_overhauls,
  max_takeoffs, overhaul_month_tenths (depot time; writer defaults per waytype/engine),
  auto_upgrade_index.
- `vehicle_t::is_overhaul_due()` is the single test for the three overhaul limits. It
  returns true when the distance since the last overhaul exceeds
  `max_distance_between_overhauls`, when the months since the last overhaul exceed
  `max_months_between_overhauls`, or when the aircraft flight-cycle count (one takeoff and
  landing per cycle) exceeds `max_takeoffs`. The limits are alternatives, and 0 disables
  each one. `vehicle_t::get_months_since_last_overhaul()` counts in-game months from the
  purchase month or the last overhaul, including months in service, in depot storage and
  unused. `air_vehicle_t::get_takeoffs_since_last_overhaul()` returns the takeoff count;
  every other vehicle returns 0. Availability and running cost remain driven by distance or
  flight-cycle count.
- `vehicle_t::overhaul()`: resets km counters and the active-service counter, increments overhaul
  count, calculates the escalating cost before the increment (sigmoid over overhauls_before_max_cost
  between the inflation-adjusted initial and max costs), charges the negated cost through
  `player_t::book_vehicle_maintenance_one_off()` (no monthly scaling; revenue expenditure, not
  capital expenditure, per [cost-of-capital](../cost-of-capital.md)), applies auto-upgrade
  (`get_auto_upgrade` → set_desc; upgrade price used instead; preserves maintenance history), then
  `update_livery()` to the latest available livery in the current livery scheme. If that
  livery scheme has no livery for the vehicle and is no longer available, `update_livery()`
  uses the first livery scheme in the order returned by `settings_t::get_livery_schemes()`
  with a livery for the vehicle, or the `"default"` livery. Own vehicles only: in a convoy whose vehicles
  belong to more than one player, a vehicle owned by a player other than the convoy's owner
  keeps its livery ([schedule-and-consists](schedule-and-consists.md)). `overhaul_time`
  records the overhaul month and is the start of the
  [Time-based overhaul limit](depot-maintenance.md#terms).
- Affordability: `vehicle_t::can_afford_overhaul()` uses `finance_t::can_afford()` for the
  overhaul or upgrade price. A scheduled conditional depot entry is skipped before routing when an
  overhaul is unaffordable and the convoy is not urgently overdue; an urgently overdue convoy enters
  the depot, performs no unaffordable overhaul and remains there in `INITIAL`.
- Deferral: do_not_overhaul per-vehicle flag (excluded at depot); overdue penalty = running cost
  stays at max and availability at minimum beyond the interval, lengthening the next maintenance.
- Depot integration: `depot_t::convoi_arrived` sorts vehicles into vehicles_to_overhaul /
  vehicles_to_maintain; convoy states OVERHAUL / MAINTENANCE.
- GUI: convoy detail maintenance tab — per-vehicle rows: last overhaul date and count; the
  overhaul counter closest to its limit, whether distance, months or flight cycles; the
  three-segment overhaul bar; cost and delta percentage; do_not_overhaul and
  do_not_auto_upgrade toggles; and the auto-upgrade target. The maintenance tab and the costs
  table show the vehicle's fuel cost per km, using the same `fuel.tab` calculation as the
  depot specification. The
  [depot vehicle specification](../gui.md#depot-vehicle-specification) shows the initial
  overhaul cost in the price column, an `Overhaul cost` row beneath the overhaul interval rows
  showing the vehicle's current overhaul cost (`vehicle_t::get_overhaul_cost()`) or a new
  vehicle's initial cost, one overhaul interval row for each configured limit and the current
  count against each configured limit for an existing vehicle.
- Upgrade availability: `vehicle_desc_t::has_available_upgrade()` returns the state for the
  requested month. The convoy detail specification marks a vehicle whose upgrade is available
  and shows `Available` or `Yet`, and the vehicle list has a filter for types with an available
  upgrade. `auto_upgrade_index` applies the automatic upgrade at the first overhaul after the
  target becomes available.
- Open questions: whether to track a specific conditional depot when a schedule has more than
  one, the per-line depot limit, and the calibration of independently timed vehicles are detailed
  in [depot-maintenance](depot-maintenance.md). The replacer's `on_maintenance` and `on_overhaul`
  timing integrates replacement with overhaul visits; integration with Depot Consist Orders is
  future work.

## Depot visits & availability — IMPLEMENTED

- The depot time depends on active-service time and availability.
  `vehicle_t::get_maintenance_duration()` returns
  `active_service_time * (100 - availability) / availability`, the maintenance
  share of the active-service-plus-maintenance cycle; `convoi_t::sync_step()`
  accumulates that time while the convoy is in an active state, and
  `vehicle_t::rdwr_from_convoi()` saves the counter under Extended save revision
  21. `convoi_t::enter_depot()` and
  `convoi_t::ziel_erreicht()` preserve the wait. The settled rules, remaining decisions and
  resumption order are in [depot-maintenance](depot-maintenance.md). Maintenance is
  non-interruptible (`convoi_t::start` proceeds only from INITIAL/ROUTING states).
- Depot queue: `depot_t::under_maintenance` holds the Convoys that the depot steps;
  `depot_t::maintenance_queue` holds their vehicles in queue order. Each vehicle has
  `depot_job_state`, `depot_release_time`, `depot_queue_index` and `depot_job_duration`, saved
  under Extended save revision 24. `depot_t::start_depot_jobs()`,
  `depot_t::complete_depot_jobs()` and `depot_t::reproject_depot_jobs()` run the queue. Capacity
  .dat `max_vehicles_under_maintenance` (default 4, `building_tile_desc_t`) is counted per
  vehicle.
- Triggers: maintenance_interval_km per vehicle, else months-based settings
  (maintenance_interval_months default 12, extended_maintenance_interval_months default 18);
  simplified_maintenance disables the convoy-level requirements, bypasses the wear-driven
  availability and running-cost changes and applies the `100 / starting_availability` capital-cost
  compensation in `vehicle_desc_t::get_value()`. The exact rules are in
  [depot-maintenance](depot-maintenance.md).
- Per-line limits: `simline_t::max_convoys_at_depot` (default 1) and
  `simline_t::overhaul_grouping_percentage` (default 90) are saved per line under Extended save
  revision 23. The first decides whether a convoy may take a depot maintenance place; the second
  decides which nearly due vehicles join an overhaul visit. Details are in
  [depot-maintenance](depot-maintenance.md).
- Skippable scheduled depot entry: `conditional_skip` on a depot entry takes it when the convoy
  needs maintenance or range replenishment. `convoi_t::update_conditional_depot_state()` takes a
  range replenishment visit at the last halt before the depot. `convoi_t::enter_depot` adds
  `maintain_or_overhaul` to the visit flags for such entries (no stored per-entry flag), so
  `depot_t::convoi_arrived` overhauls (`is_overhaul_due()`, not `do_not_overhaul`) or maintains
  each vehicle and resets its counters. Entries are auto-appended with `conditional_skip` only
  (`convoi_t::create_schedule`, line-from-depot tool).
- After maintenance, `convoi_t::step` advances the schedule past the depot entry (if current) and
  sets `ROUTING_1`; `LEAVING_DEPOT` follows via `depot_t::start_convoi`.
- Stepping home: convoys in `MAINTENANCE`/`OVERHAUL` are kept out of `welt.sync` and stepped once
  via `depot_t::sync_step`; `convoi_t::start` re-adds (remove-before-add; `sync_list_t::remove`
  clears all occurrences). `validate_maintenance_queue` pairs queues with convoys at load (drops
  stale entries, re-queues missing ones without touching `wait_lock`).
- Old-save warts (no migration; few affected saves): schedules written before the flag fix keep a
  spurious `ignore_choose` bit on auto-appended depot entries; pre-15 saves have no maintenance
  queue (rebuilt by the validator).
- Urgent maintenance — IMPLEMENTED: `is_maintenance_urgently_needed()` (1.5× km interval, or past
  `extended_maintenance_interval_months`) sets no_load and diverts to a depot via
  `emergency_go_to_depot(false, true)` at the first stop after the threshold (`convoi_t::step`);
  the existing teleport/no-depot fallbacks apply. A maintain/overhaul visit keeps the line and
  resumes at the current schedule entry; only `store` visits detach it (`depot_t::convoi_arrived`).
- Status text: `MAINTENANCE`, `OVERHAUL` and `REPLENISHING` display a translated status and the
  remaining wait in the convoy information window.
- `depot_t::prioritise_for_maintenance()` and `depot_t::depriortise_for_maintenance()` are called
  through `TOOL_CHANGE_DEPOT` subcommands `'p'` and `'P'`; they move a Consist's waiting vehicles to
  the front or back of the waiting jobs in `depot_t::maintenance_queue`. The cargo policy at a
  maintenance visit and
  the per-line depot limit are open questions in [depot-maintenance](depot-maintenance.md).

## Staff costs — IMPLEMENTED

- staff.tab: wages per staff type per year with linear interpolation; read by
  `karte_t::staff_init` and returned by `karte_t::get_staff_salary` (Jun 2022
  [FORUM:https://forum.simutrans.com/index.php/topic,17852.msg200693.html]).
- Vehicle staff: `vehicle_desc_t::staff_hundredths` (fractional staff in hundredths, rounded up
  once per consist), `drivers` and `consist_staff`. Drivers are counted once per distinct
  non-zero `multiple_working_type`, at the number declared by the leading vehicle of that type in
  the consist, and a vehicle whose type is zero pays its own; per-consist staff are paid at the
  largest number that any vehicle declares. `convoi_t::book_salaries` prorates wages by the ticks spent in active
  service, calls `player_t::book_staff_costs` to debit the owner, and records the cost in
  `ATV_STAFF_COST`; `convoi_t::get_salaries` returns `sint64` and prices the monthly headcount.
  `convoi_t::is_in_active_service()` defines active service as every state other than depot
  storage (`INITIAL`), schedule editing (`EDIT_SCHEDULE`), layover (`LAYOVER`), maintenance
  (`MAINTENANCE`) and overhaul (`OVERHAUL`); waiting at a stop is active service.
  `convoi_t::set_state()` settles the wages accrued in active service before a transition into
  a non-service state and starts a new salary period when service resumes, so time out of
  service is not charged. The salary period is also closed before a vehicle-set change
  (`convoi_t::add_vehicle`, `remove_vehicle` and `remove_vehicle_at` call `book_salaries`) and
  monthly in `convoi_t::new_month()`; `convoi_t::get_salaries_for_ticks()` computes the amount
  from the service ticks directly and rounds once, so a period closed early loses less than one
  Simucent. New consists start their period at creation.
  `convoi_t::get_staff_count()` returns the paid headcount for one staff type and supplies
  the per-type term in `get_salaries()`; `convoi_t::get_vehicle_staff_count()` returns one
  vehicle's paid headcount for a type, showing a driver or a per-consist person on the one
  vehicle that represents its group.
  The [depot vehicle specification](../gui.md#depot-vehicle-specification) expands the
  monthly staff cost into one row per staff type with the paid headcount and monthly wage;
  the consist details costs table uses the same rows before its staff cost row.
- Per-consist staff, the driver rule by multiple-working type and vehicle coupling categories:
  [coupling-and-crew](coupling-and-crew.md).
- Building staff: `building_desc_t::staff_hundredths` reads `.dat` keys `staff[N]` and
  `staff_hundredths[N]` for the whole building (not per tile). `gebaeude_t::book_staff`
  books the descriptor counts once into `finance_t::staff_hundredths[TT_MAX][MAX_STAFF_TYPES]`;
  `finance_t::get_staff_costs_with_bits` multiplies each nonzero type by
  `karte_t::get_staff_salary`, applies `karte_t::calc_adjusted_monthly_figure` and divides
  by 100 to whole Simucents. Staff.tab is absolute, so no prices.tab series is applied. The monthly charge is
  booked to `ATV_STAFF_COST`; construction, load, demolition, ownership transfer and
  headquarters upgrade move the booking through `gebaeude_t::book_staff`,
  `unbook_staff` and `transfer_staff`.
- Open: Matthew's staff-as-objects alternative has no recorded resolution
  [FORUM:https://forum.simutrans.com/index.php/topic,16980.msg200606.html].

## Fuel consumption — IMPLEMENTED

- fuel.tab: absolute unit prices per fuel/engine type per year (unit-agnostic);
  `karte_t::fuel_init` / get_fuel_cost (linear interpolation) / fuel_rdwr.
- `vehicle_t::calc_fuel_consumption` / consume_fuel / book_fuel_consumption. The charge is the
  one equation in [fuel consumption model](fuel-consumption-model.md): `convoy_t::calc_move` stores
  the step's mechanical work, distance, duration and midpoint speed from the one resistance force,
  and the vehicle charge is its share of the work times the mode's specific consumption, plus the
  auxiliary rate and the distance proration. A non-zero `fuel_per_kwh` is per engine or motor output
  kWh, so the rail work is divided by `gear * power_output_ratio`; a zero `fuel_per_kwh` with a
  non-zero `fuel_per_km` derives the specific consumption through the one force at the reference
  condition; a mode with neither charges nothing. The signed remainder is retained per mode across
  movement updates, calls to `vehicle_t::book_fuel_consumption` and mode switches; a negative value
  is a regenerative credit that offsets later frames.
  `book_fuel_consumption` books the net cost to `convoi_t::CONVOI_OPERATIONS` and to the owner's
  `ATV_FUEL_COST` through `player_t::book_fuel_costs`, and the duty to `ATV_FUEL_DUTY` through
  `player_t::book_fuel_duty`. Both are part of `ATV_EXPENDITURE`, so accrual operating costs
  include them; the cash accounting `COST_VEHICLE_RUN` line also includes them and the finance
  window has a separate Fuel graph and a Fuel duty line in the accrual tax group.
- Fuel duty is a sparse additive series in `config/prices.tab` under
  `fuel_duty[engine,waytype]`, read by `karte_t::fuel_duty_init` without a prices index and
  interpolated by `karte_t::get_fuel_duty`. It is saved from Extended save revision 31; older
  saves load zero duty. The charge is the duty for the active mode's engine type and the
  vehicle's waytype (battery and fuel-cell modes without their own series use the electric
  duty after the round-trip efficiency), multiplied by the whole fuel units consumed and
  divided by `settings_t::get_fuel_unit_cost_divider()`.
- Design decision: static averaged calibration preferred over full dynamic simulation (dynamic-only
  would misprice low-power vehicles)
  [FORUM:https://forum.simutrans.com/index.php/topic,14991.msg174482.html].
- The UI exposure of Fuel Duty and the other fuel model inputs and cost layers is registered in
  [fuel UI exposure](fuel-ui-exposure.md).

## prices.tab: inflation, interest, corporation tax — IMPLEMENTED

- config/prices.tab: percentage factors indexed by year per price type, plus a "general" fallback;
  linear interpolation; 100 = current .dat prices. `karte_t::get_inflation_adjusted_price`;
  `price_type` enum: general, passenger_fare, mail_rate, goods_rate, vehicle_purchase,
  vehicle_maintenance, buildings, infrastructure, city_land, country_land, corporation_tax,
  base_rate.
- Applied across: vehicle running/fixed/upgrade costs & purchase; fares (goods_desc get_base_fare/
  get_total_fare); way/bridge/tunnel/signal/roadsign/wayobject maintenance & construction;
  buildings/depots/stations; all cst_* settings; corporation tax (player/finance.cc); land values;
  overdraft interest (base_rate + overdraft_percent_above_base_rate setting).
- Land purchase (`karte_t::get_land_value`): `cst_buy_land` outside city limits and
  `cst_buy_city_land` inside them (`cost_buy_land` and `cost_buy_city_land` in simuconf, both
  scaled by the pakset's meters per tile and stored negative). Inside a city the base is
  multiplied by 3 (below `city_threshold_size`), 4 (below `capital_threshold_size`) or 6 (at or
  above it); the same multiplied base feeds the wayleave deduction for elevated or underground
  ways (a wayleave is the payment for the right to pass over or under a building). The purchase
  price and the wayleave are each adjusted by the `country_land` or `city_land` price index.
- prices_rdwr gated extended ≥ 15; pakset-dir override re-read on load. Forum confirms implemented
  on 15.x [FORUM:https://forum.simutrans.com/index.php/topic,22054.msg207373.html].
- Fuel and staff prices sit outside prices.tab (absolute yearly prices in their own .tab files); fuel duty is an absolute additive series inside prices.tab.

## Vehicle replacer enhancements — FUNCTIONALLY INCOMPLETE

- (a) Stored vehicles pooled across all of a player's depots — ABSENT: `convoi_t::replace_now()`
  takes existing stock only from the depot the Consist has entered, through the file-local
  `find_replacement_vehicle()` in `simconvoi.cc`; `gui/replace_frame.cc` carries a comment
  acknowledging the limitation. The Depot Vehicle Pool is per depot, so it does not provide
  cross-depot pooling. Still required for 15.x [RECOLLECTION:2026-09-07; roadmap <15>].
- (b) Replacement timing — IMPLEMENTED: `replace_data_t::replacement_time` enum (immediate,
  on_replenish, on_maintenance, on_overhaul, manual, automatic), rdwr ≥ 15; every replacement
  requires the Consist to be in a depot (`depot_t::convoi_arrived()` marks the visit and
  `convoi_t::step()` executes the replacement). The depot visit is by design: buying new
  vehicles requires a depot, and the replacement is a depot operation. The Replace window
  exposes five timings under **When**: `replace_data_t::immediate`, `manual`, `on_replenish`,
  `on_maintenance` and `on_overhaul`. On replenishment, the first replenishment point after the order
  is set is the trigger: at a halt the Consist finishes unloading, takes on no new load and goes
  to the next depot, using the replacement's Use home depot setting; at a depot the exchange
  happens there → [range-stops-replenishment](range-stops-replenishment.md). The trigger gives
  the Consist its own recipe marked automatic, so a shared recipe is not advanced for the other
  Consists. `convoi_t::replace_now()` preserves `reverse_schedule` across its `reset()`.
- Replacement staggering — PARTIAL: exists only as the replace/sell/skip "Replace cycle" across
  matching Consists.
- (c) Order-insensitive matching of identical consists — IMPLEMENTED:
  `convoi_t::has_same_vehicles` counts each vehicle descriptor in both Consists, so the same
  types in any order, including a reversed order, match. The replace window's
  `same_consist_for_player` and `same_consist_for_this_line` modes use it.
- (d) Replace all convoys on a line regardless of composition — IMPLEMENTED:
  replace_frame_t::all_convoys_of_this_line mode (line-mode constructor, magic_replace_line),
  opened from line management (schedule_list bt_replace); merged from the ex-15-line-replacement
  lineage; completion message when the line's replacing count reaches 0.
- Replacement stock availability — IMPLEMENTED: `convoi_t::replace_now()` takes a loose vehicle
  only when `depot_t::vehicle_is_available_for_depot_assembly()` is true (not mothballed, its
  depot job complete, its Release Time passed) and its Recipient permits the replacing Consist.
  The Release Time is `vehicle_t::get_depot_release_time()`, the tick at which the depot job
  completes. The Recipient is `vehicle_t::loose_recipient_id`, the line or convoy that may take
  the loose vehicle; that check is in the file-local `find_replacement_vehicle()` in
  `simconvoi.cc`. `depot_t::find_oldest_newest()` is left unfiltered because it is also used to
  sell vehicles and to test obsolete stock.
- Skipped Depot Consist Order report — IMPLEMENTED: when a replacement visit also has a schedule
  Depot Consist Order, `depot_t::convoi_arrived()` posts a warning naming the Consist and the
  depot, and `gui/replace_frame.cc` shows "Depot Consist Order may be skipped" with an
  explanatory tooltip.
- Replacer↔overhaul interaction ("replace instead of overhaul") — IMPLEMENTED:
  `depot_t::convoi_arrived()` records that the visit replaces the Consist and discards the old
  vehicles' maintenance work when `replace_at` is `replace_data_t::on_overhaul` or
  `replace_data_t::on_maintenance`; `convoi_t::step()` then executes `replace_now()`.
  `on_maintenance` triggers on any maintenance visit, including a visit made only for overhauls;
  `on_overhaul` requires at least one vehicle due for overhaul. The replacement window sets either
  value through its replacement timing buttons; both are disabled while
  `settings_t::get_simplified_maintenance()` is true. The broader integration with Depot Consist
  Orders is future work in
  [replacement integration](depot-consist-formation/replacement-integration.md).

## Second-hand vehicle market — IMPLEMENTED

The world's market is `second_hand_market_t`; each entry is a
`second_hand_listing_t`. Both are declared in `simdepot.h` and implemented in
`simdepot.cc`. `karte_t::get_second_hand_market()` returns the market. The
market and its listings are synchronised world state.

- **Values.** `vehicle_t::calc_sale_value()` is the recommended second-hand
  price and the value used by `player_t::calc_assets()`. The scrap value is
  `vehicle_t::calc_scrap_value()`: `settings_t::get_scrap_value_percent()` of
  `vehicle_desc_t::get_value()`. The percentage is read from the simuconf key
  `scrap_value_percent`; its default is 5.
- **Disposal in a depot.** `depot_t::sell_vehicle()` obtains the disposal value
  from `depot_t::get_disposal_value()`. A new vehicle that has never been driven
  and is still at its full value is refunded at `vehicle_desc_t::get_value()`,
  which is the existing full refund. A second-hand vehicle is refunded at
  `vehicle_t::second_hand_price` while `vehicle_t::second_hand_refundable` is
  true, the seller can afford that amount and a suitable depot owned by the
  seller exists. The refund transfers the amount from the seller to the buyer
  and returns the vehicle to the seller's depot. The buyer's delivery charge is
  not refunded. Every other vehicle is scrapped for
  `vehicle_t::calc_scrap_value()`. `convoi_t::disassemble_convoi(cnv, true)`
  disposes of each vehicle through `depot_t::sell_vehicle()`.
- **Coupled sets.** `get_compulsory_coupling_chain()`, declared in `simdepot.h`,
  returns the vehicle types that must run together with a type, in front-to-rear
  order. A neighbouring type joins the chain only when each type names the other
  as its sole coupling partner (`vehicle_desc_t::get_leader()` and
  `vehicle_desc_t::get_trailer()` both resolve to the neighbour), so the chain is
  the same from any member. A steam locomotive and its tender are the paradigm
  case: the locomotive's sole trailer is the tender and the tender's sole leader
  is the locomotive. In Pak128.Britain, the `GWR-King` and `GWR-King-Tender`
  follow this pattern.
  `depot_t::get_vehicle_group_for_sale()` applies the chain to the loose vehicles
  in one depot; `second_hand_market_t::get_coupled_listings()` applies it to the
  listings of one seller at one depot, choosing the listing whose id is closest
  to the selected listing when a type has several listings.
- **Listing.** In the
  [Depot stock window](../gui.md#depot-stock-and-maintenance-window), each loose
  vehicle row has a For sale checkbox and a Price number input. Ticking the
  checkbox sends `TOOL_CHANGE_DEPOT` subcommand `'h'` with the clicked vehicle's
  index in `depot_t::vehicles` and its price. The tool lists every vehicle in the
  compulsory coupled set, using `vehicle_t::calc_sale_value()` for the
  companions, so a locomotive cannot be listed without its tender and a tender
  cannot be listed without its locomotive. The vehicles leave
  `depot_t::vehicles` and are owned by the market while the rows remain in the
  stock table with their checkboxes ticked. Unticking sends `'j'` and returns the
  whole coupled set to `depot_t::vehicles`. Editing the price of a listed vehicle
  sends `'k'`. A vehicle with depot work, a
  `vehicle_t::depot_release_time` in the future, or the mothball flag set cannot
  be listed, and the For sale checkbox is disabled unless every vehicle in the
  coupled set is available in the same depot. The suggested price is
  `vehicle_t::calc_sale_value()`.
- **Possession costs.** A listed vehicle remains the seller's asset in
  `player_t::calc_assets()` at `vehicle_t::calc_sale_value()`. `depot_t::new_month()`
  charges its monthly fixed maintenance to the seller while
  `second_hand_listing_t::origin_depot` is that depot.
- **Replacement purchases and disposals.** A replacement recipe can set
  `replace_data_t::purchase_second_hand`, the **Allow second-hand purchases**
  option in the Replace window. When `convoi_t::replace_now()` needs to buy a
  target type, it first looks for a complete compulsory set from another company
  and buys it at the listing prices, with the same accounting as an ordinary
  second-hand purchase. A replacement whose disposal choice is
  `replace_data_t::disposal_sale` lists each removed vehicle on the market at
  `vehicle_t::calc_sale_value()`; the seller keeps the fixed cost until another
  company buys it. Both settings are saved in `replace_data_t` from Extended save
  revision 39 [CODE `buy_second_hand_replacement_set()` in `simconvoi.cc`;
  `replace_data_t::rdwr()`].
- **Stock entries.** The depot vehicle list also shows one entry per loose
  vehicle type in the depot, placed beside the new entry of the same type, or
  after the tab's other entries when no new entry is shown. The stock entry
  carries the count badge
  (`gui_image_list_t::image_data_t::count`) with the number in stock, uses the
  oldest matching vehicle's current livery and condition, and shows `Already
  owned stock` and a `Sale value:` row
  (`vehicle_t::calc_sale_value()`). Selecting it sends `'a'` or `'i'`, which
  reuses the oldest matching loose vehicle. The entry for a new vehicle sends
  `'A'` (append) or `'I'` (insert), which forces a new purchase even when stock
  exists; an append purchase also buys the vehicle's compulsory coupled
  companions.
- **Buying.** The depot vehicle list has New and Secondhand checkboxes
  (`gui_convoy_assembler_t::show_new` and
  `gui_convoy_assembler_t::show_second_hand`). A second-hand entry represents one
  `second_hand_listing_t` in the vehicle's current livery. It carries a compact
  `2nd` text badge at the top-left of its image and is placed next to the new
  entry of the same vehicle type, so both versions are visible together when the
  New and Secondhand filters are on. Its visibility uses the selected vehicle's
  own coupling check, so a tender listing is hidden where a new tender would be
  hidden; the locomotive listing carries the coupled set. The vehicle
  specification states `New vehicle`, `Already owned stock` or `Second-hand
  vehicle` below the name. The
  [depot vehicle specification](../gui.md#depot-vehicle-specification) names the
  seller and listing date below the vehicle name, shows the sale price and the
  delivery cost, and shows a `Coupled vehicles (N):` row and the combined total
  when the listing has companions. The delivery cost is
  `vehicle_t::calc_delivery_cost(second_hand_listing_t::origin_depot, buying depot)`:
  the sum of `vehicle_t::get_running_cost()` and the vehicle's fuel cost per
  kilometre, multiplied by the straight-line distance rounded up to whole
  kilometres. The buyer pays the sale price to the seller and the delivery cost
  to the running-cost account; the seller receives the sale price.
  `TOOL_CHANGE_DEPOT` subcommand `'H'` performs the purchase. The tool buys the
  whole compulsory coupled set returned by
  `second_hand_market_t::get_coupled_listings()`, so a locomotive and its tender
  are bought together and a locomotive whose tender is not listed cannot be
  bought. It transfers ownership, records `vehicle_t::second_hand_price`,
  `vehicle_t::second_hand_seller_nr` and
  `vehicle_t::second_hand_return_depot` for each vehicle, and sets
  `vehicle_t::second_hand_refundable`. A mothballed listing is returned to
  service on purchase and the buyer pays one month's fixed maintenance through
  `vehicle_t::un_mothball()`. The buyer must be able to afford the combined sale
  prices, delivery costs and return-to-service charges, and the combined set
  must fit the Convoy length limit. A general message names the seller, the
  vehicle, the buyer and the sale price for each vehicle; it is visible to every
  player and coloured with the seller's player colour. The consist-order rule
  editor's `Available vehicles` pool
  includes second-hand vehicle types offered by other players, alongside the
  player's fleet and vehicles buyable new.
- **Refund eligibility.** `vehicle_t::set_driven()`, `vehicle_t::maintain()`,
  `vehicle_t::overhaul()` and listing the vehicle again clear the second-hand
  purchase record, so a used, maintained, overhauled or relisted vehicle is
  scrapped rather than refunded.
- **Liquidation.** `player_t::begin_liquidation()` calls
  `second_hand_market_t::list_player_vehicles()`. That method converts existing
  player listings to liquidation listings at `vehicle_t::calc_sale_value()` and
  lists the player's loose vehicles and stored consists. `depot_t::convoi_arrived()`
  lists the vehicles of an arriving consist of a company in liquidation. A
  liquidation listing records `initial_price`, `floor_price`, `start_month` and
  `end_month`. `second_hand_market_t::new_month()` changes its `price` linearly
  from `initial_price` to
  `floor_price = min(2 * vehicle_t::calc_scrap_value(), initial_price / 2)` over
  the months to `end_month`, then removes the listing.
  `player_t::complete_liquidation()` removes remaining listings and deletes their
  vehicles. `player_t::take_over()` transfers the target company's listings to
  the taking-over company; a transferred liquidation listing becomes a player
  listing at its current price.
- **Save data.** Extended save revision 26 adds the market block in
  `karte_t::rdwr_gamestate()` after the factory block, the second-hand fields in
  `vehicle_t::rdwr_from_convoi()`, `settings_t::scrap_value_percent`, and the
  New and Secondhand flags in `depot_frame_t::rdwr()`.

## Other vehicle features

- Mothballing — vehicle_t::mothball / un_mothball / get_is_mothballed (rdwr ≥ 15); mothballed
  vehicles excluded from re-combination pools. Simulation side implemented (Jan 2023
  [FORUM:https://forum.simutrans.com/index.php/topic,17852.msg202994.html]); the flag's readers run
  (fixed-cost booking in simconvoi.cc, depot handling in simdepot.cc). The
  [depot stock window](../gui.md#depot-stock-and-maintenance-window) calls mothball() and
  un_mothball() through `TOOL_CHANGE_DEPOT` subcommand `'m'` for a vehicle in `depot_t::vehicles`;
  the checkbox is disabled for a vehicle still coupled to a Consist, with bio traction
  (`vehicle_desc_t::engine_t::bio`, animal haulage) or with depot work in the queue. Cost mechanics
  verified as intended: the vehicle is taken out of monthly fixed
  costs and one month's fixed maintenance is charged at each transition
  (`add_maintenance`/`book_vehicle_maintenance` in mothball/un_mothball).
- Self-contained catering — self_contained_catering .dat flag: catering serves only that vehicle
  rather than the whole consist. Implemented (Jun 2022
  [FORUM:https://forum.simutrans.com/index.php/topic,17852.msg200693.html]).

## Inflation audit — 2026-11-29

The audit of every cost and revenue booking path found the following maintenance defects and
fixed them [CODE ex-15 @ d06ca65d09, maintenance series split]:

- Recurring map-object maintenance was stored as one net total and multiplied by the
  `infrastructure` index at the month change, while settings-derived building and transformer
  maintenance had already been multiplied by `buildings` at booking. `finance_t::maintenance[]`
  now stores a nominal total per price series; the month change applies `buildings` to the
  buildings total and `infrastructure` to the infrastructure total once. All buildings,
  including every halt type and station extension, and transformers use `buildings`; ways,
  bridges, tunnels, wayobjects, roadsigns, piers and powerlines use `infrastructure`.
- One-off building compensation and surcharge paths now use
  `building_desc_t::get_maintenance_milli_nominal()` and apply the `buildings` index once.
- Way, bridge, tunnel and wayobject make-public compensation now uses the `infrastructure`
  index; it previously used `buildings` or applied no index.
- The station, dock, roadstop, air terminal and post office construction multipliers now use
  `buildings`; they previously used `infrastructure`.
- The transformer construction tooltip, station/post-office removal costs and headquarters
  maintenance no longer apply a second index.
- The takeover transfer copies both maintenance series and no longer adds the source `TT_ALL`
  total to `TT_OTHER` and `TT_ALL` as well.
- The private car toll (`settings_t::get_private_car_toll_per_km()`) and powerline revenue
  (`leitung_t`'s `einkommen` booking) now use the `general` price series.
- The way toll's way-cost component now uses the `general` price series. The running-cost
  component is already based on the inflation-adjusted running cost and is not indexed again.
  The tolls apportioned from actual fare revenue and the port charges are also not indexed
  again because that revenue is already inflated.
- The separate calibration question of whether a monthly way-maintenance amount should be used
  as a per-kilometre toll remains; the series decision is now settled as `general`.

Starting money is deliberately outside the `prices.tab` series.
`settings_t::get_starting_money` returns `settings_t::starting_money`, a single amount that
does not vary with the year, when that member is positive; otherwise it returns the entry for
the requested year from the `starting_money[]` entries of the pakset `simuconf.tab`. Neither
amount is indexed through `prices.tab`. `finance_t` seeds `account_balance` from that figure,
`player_t::calc_takeover_cost` refunds it for the target's founding year, and the net-wealth
warning in `gui/money_frame.cc` compares against it.
