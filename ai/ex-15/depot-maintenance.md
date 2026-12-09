---
status: draft
verified: ex-15 @ 8ad14f9615 (2026-11-24, maintenance article and status, revenue classification, cargo policy, 2016 depot-visit intent, early decision and last-halt discharge); livery fallback @ 6656e7dce0 (2026-11-24); maintenance test hook and overhaul runtime case @ d921be1fa0 (2026-11-24); efe5757b13 (2026-11-25, per-line depot limit, consist overhaul grouping, simplified-maintenance wear bypass and purchase-price compensation, replacement delay, automatic release of maintained vehicles, cross-consist combination, sync-list fix); maintenance-queue lifecycle and withdrawal case @ c0fe14eb93 plus working tree (2026-11-25); mirrored conditional-depot early-turn reset and expanded-cycle iteration @ 427ce77f8d plus working tree (2026-11-28); depot stock window, condition rows, queue priority and mothball controls (2026-11-29); consist terminology policy (2026-11-30); vehicle max_months_between_overhauls @ 25251e5f01 (2026-11-30); line Fleet and Depots tabs, replacement timing controls, simplified-maintenance gating in the depot specification and Depot stock window, the pre-15 simplified-maintenance force after simuconf overrides and depot storage replenishment timing (2026-11-30 working tree); availability time-share maintenance formula (2026-11-30 working tree); single overhaul due test and Flight-cycle terminology (2026-11-30 working tree); time-based and flight-cycle overhaul-limit display (2026-11-30 working tree); Next overhaul label, staff-type breakdown rows and maintenance-cost wording (2026-11-30 working tree); Fleet tab maintenance controls and Consists tab status @ ce97f6a556 (2026-11-30); per-slot Fleet breakdown (2026-11-30 working tree); second-hand market (2026-11-30 working tree); depot-order composition and two-train test status (2026-12-01 working tree); replacement execution from convoi_t::step() and disposal open questions (2026-12-01 working tree); conditional depot replenishment visits (2026-12-02 working tree); overhaul alert message @ e3990e001d plus working tree (2026-12-08); maintained-Consist depot listing (2026-12-09 working tree)
---
# ex-15 depot maintenance and vehicle availability

**Covers:** `vehicle/vehicle.*`, `vehicle/air_vehicle.*`, `simconvoi.cc` (maintenance,
depot arrival and departure), `simdepot.*`, `simline.*` (per-line maintenance settings),
`descriptor/vehicle_desc.h`,
`descriptor/reader/vehicle_reader.cc`, `descriptor/writer/vehicle_writer.cc`,
`dataobj/settings.*` (maintenance intervals), `gui/convoi_detail_t.*`,
`gui/convoi_info_t.*`, `gui/depot_frame.*`, `gui/schedule_list.*` (Fleet and
Depots tabs), `gui/replace_frame.*` (replacement timing), `gui/components/gui_convoy_assembler.cc`
(depot consist specification), `player/finance.h` and `player/simplay.cc`
(maintenance booking). Parent:
[economy-and-vehicles](economy-and-vehicles.md).

Read this when working on routine depot maintenance, availability, maintenance
queues, overhaul timing or overhaul finance. Vehicle wear curves, staff costs,
fuel costs and prices are described in the parent registry. Range stops and
replenishment (refuelling or otherwise restoring a vehicle's range) are part of
the same maintenance feature programme but have their own implementation work:
see [range-stops-replenishment](range-stops-replenishment.md).
Replacement scheduling is also separate: see the vehicle-replacer section in
[economy-and-vehicles](economy-and-vehicles.md).

## Terms

- **Affordability** means that `finance_t::can_afford()` returns true for the
  price of the work. It respects the soft credit limit returned by
  `finance_t::get_soft_credit_limit()` and the `insolvent_purchases_allowed` and
  freeplay settings.
- **Availability** is the percentage of its working life for which a vehicle is
  fit for revenue service rather than in routine maintenance. Working life here
  means the maintenance cycle: active service plus routine maintenance. Storage,
  layover and overhaul time are outside the cycle.
- **Consist** is the current name for the object represented by `convoi_t`: the
  coupled formation of vehicles. **Convoy** is its historic and code name. The user
  interface and all new work use Consist; see the [glossary](../glossary.md#vehicles-and-operations).
- **Livery** is a vehicle's configured paint scheme.
- **Livery scheme** is a named set of liveries with introduction and retirement
  dates, represented by `livery_scheme_t`.
- **Depot maintenance place** is the right of one convoy of a line to use a depot's
  maintenance capacity at a time. `simline_t::max_convoys_at_depot` sets how many of a
  line's convoys may hold a place at each depot.
- **Overhaul group** is the set of vehicles that `depot_t::convoi_arrived()` classifies for
  `vehicle_t::overhaul()` on one depot visit.
- **Overhaul grouping percentage** is the fraction of its own overhaul interval that a
  vehicle must have covered to join an overhaul visit caused by another vehicle in the same
  convoy. It is stored per line and as a global setting.
- **Mirrored Schedule** is a schedule whose entries are traversed forward to the
  last entry and then backward to the first, so every intermediate stop is
  visited once in each direction per cycle. The **Expanded Sequence** is the
  sequence of visits with the return leg listed separately; the compact
  schedule stores each stop once.
- **Routine maintenance** is the periodic depot work derived from availability.
- **Overhaul** is the less frequent major work that resets the `km_since_last_overhaul`
  and flight-cycle counters, records the overhaul month (which restarts the
  Time-based overhaul limit), resets availability to its starting value and can
  apply an automatic upgrade.
- **Time-based overhaul limit** is the maximum number of in-game months from purchase or the
  last overhaul to the next overhaul, set by the vehicle descriptor field
  `max_months_between_overhauls`. The count starts at the month of purchase and restarts
  at each overhaul.
- **Flight-cycle limit** is the maximum number of aircraft takeoffs and landings between
  overhauls, set by the vehicle descriptor field `max_takeoffs`. A flight cycle is one
  takeoff and landing; the aircraft counter is `air_vehicle_t::number_of_takeoffs`. The
  user interface labels the count and the limit "flight cycles".
- **Urgent maintenance** is the overdue threshold that diverts a convoy to a
  depot instead of waiting for its next scheduled depot entry.
- **Active-service time** is the time that a vehicle spends available to operate
  rather than in storage, maintenance, overhaul or layover. The simulation
  counts driving, loading, waiting for a load or a signal, shunting and
  replenishment as active service; it excludes depot storage, layover,
  maintenance and overhaul. `convoi_t::sync_step()` implements this boundary.

## Settled design

### Availability, wear and maintenance due

- Running cost increases and availability decreases as the distance since the
  last overhaul increases from `availability_decay_start_km` to
  `max_distance_between_overhauls`. Aircraft use
  `availability_decay_start_takeoffs` and `max_takeoffs` for the equivalent
  progression. Both are bounded by descriptor values; there is no separate
  tuning curve to invent.
- Routine maintenance is due after `maintenance_interval_km`, or after the
  `maintenance_interval_months` setting when that descriptor value is zero.
  `simplified_maintenance` suppresses the requirement.
- Urgent maintenance is due at 1.5 times the kilometre interval, or after
  `extended_maintenance_interval_months` when the vehicle uses the months-based
  interval. An urgently overdue convoy stops loading and is sent to a depot at
  its first stop through `convoi_t::emergency_go_to_depot()`. That function
  teleports to a depot when no route exists and sells the convoy when no suitable depot exists.
- Deferring an overhaul is permitted with `do_not_overhaul`. The vehicle then
  remains at maximum running cost and minimum availability; those penalties are
  the intended cost of deferral, not an extra tuning rule.

### Depot visits

- A schedule entry at a depot may carry `conditional_skip`. The entry is skipped
  unless the convoy needs maintenance or range replenishment. When simplified
  maintenance is disabled, new schedules created from a depot append such an
  entry automatically. A schedule is not required to contain a depot; urgent
  maintenance covers a convoy without one. The replenishment rules are in
  [range-stops-replenishment](range-stops-replenishment.md).
- Arrival at a conditionally skipped depot entry sets
  `maintain_or_overhaul` in the temporary visit flags through
  `convoi_t::enter_depot`. The flag is not stored on the schedule entry.
- A maintenance or overhaul visit keeps the convoy attached to its line and
  resumes at the current schedule position. Only a `store` visit detaches the
  convoy from its line.
- A maintenance or overhaul visit discards the load. `depot_t::convoi_arrived()`
  calls `vehicle_t::discard_cargo()` for every vehicle. This is correct: the
  vehicle must be empty for maintenance, and an urgently overdue convoy cannot
  continue in service with its load
  [RECOLLECTION:2026-11-24 user statement]. The general depot rule is that a
  vehicle entering a depot leaves its ordinary route and its cargo is lost
  [FORUM:https://forum.simutrans.com/index.php/topic,13206.0.html].
- When one vehicle needs routine maintenance, all vehicles in the convoy are
  maintained on that visit. Vehicles due for overhaul are placed in the overhaul
  group unless `do_not_overhaul` is set; the remainder are maintained normally.
  A vehicle that is not yet due but has covered at least the line's overhaul
  grouping percentage of its own interval joins the overhaul group; see
  Overhauls and upgrades.
- Depot capacity `max_vehicles_under_maintenance` is counted per vehicle, not
  per Convoy. Each vehicle in a maintenance or overhaul visit has its own job,
  queue position and release time on `vehicle_t` (`depot_job_state`,
  `depot_release_time`, `depot_queue_index`, `depot_job_duration`). The depot
  starts up to `max_vehicles_under_maintenance` jobs at once and starts the next
  waiting job when a place frees. A Convoy leaves when all of its vehicles are
  complete. `depot_t::prioritise_for_maintenance()` and
  `depot_t::depriortise_for_maintenance()` move a Consist's waiting vehicles to the
  front or back of the waiting jobs in `depot_t::maintenance_queue` through
  `depot_t::move_consist_jobs_in_queue()`, renumber `vehicle_t::depot_queue_index`
  in queue order and call `depot_t::refresh_depot_queue()`. A job already in
  progress keeps its place and release time. The depot stock window commits these
  operations through `TOOL_CHANGE_DEPOT` subcommands `'p'` and `'P'`.
- A line stores `simline_t::max_convoys_at_depot`, the maximum number of its
  convoys that may hold a depot maintenance place at the same depot at the same time.
  `convoi_t::advance_schedule()` checks `simline_t::has_depot_maintenance_slot()`
  before committing to a conditional depot entry, and
  `convoi_t::turn_at_skipped_depot()` uses the same test. A convoy counts
  against the limit while its current schedule entry is that depot tile (it is
  approaching the depot) or while its position is that depot tile (it is
  maintained, overhauled or held for an unaffordable overhaul). This count is
  conservative: a convoy that has already decided to skip the entry still
  counts until its schedule moves past it. A convoy that finds no place
  skips the entry and remains in service. Urgent maintenance bypasses the limit;
  a range replenishment visit respects it. The value defaults to 1 and is saved
  per line under Extended save revision 23.
  The Fleet tab of the line management window (`gui/schedule_list.cc`) sets it
  through `TOOL_CHANGE_LINE` command `'D'`; the control is disabled while
  `settings_t::get_simplified_maintenance()` is true, because simplified
  maintenance creates no maintenance visits.
- Maintenance cannot be interrupted once started. `convoi_t::start()` accepts
  only the stored or routing states, so a Consist under maintenance cannot be
  started through the ordinary depot controls,
  `convoi_t::open_schedule_window()` refuses a Consist in `MAINTENANCE` or
  `OVERHAUL`, and `convoi_t::go_to_depot()` returns false in those states.
  Opening the schedule editor sets the Consist state to
  `EDIT_SCHEDULE`, and `depot_t::sync_step()` drops a Consist from
  `under_maintenance` as soon as the Consist state is neither `MAINTENANCE`
  nor `OVERHAUL`, so an opened editor would strand the unfinished depot jobs.
- A Consist in `MAINTENANCE` or `OVERHAUL` is in
  `depot_t::under_maintenance` and absent from `depot_t::convois`.
  `depot_t::convois` is the stored-Consist list that the depot window
  (`gui/depot_frame.cc`) lists and edits and that the scripting API
  `depot_x::get_convoy_list()` returns, so a Consist being maintained or
  overhauled appears in neither place as a stored Consist.
  `depot_t::convoi_arrived()` adds a Consist to `depot_t::convois` only in
  another state, and at most once for each Consist.
  `depot_t::hold_convoy()` adds a Consist to `depot_t::convois` when the
  Consist is held and `depot_t::hold_convoy()` sets the Consist state to
  `INITIAL`. `convoi_t::step()` adds a Consist to `depot_t::convois` before
  setting `ROUTING_1` at the end of a maintenance or overhaul visit, and
  `depot_t::sync_step()` adds a Consist found in `ROUTING_1`, `ROUTING_2` or
  `ROUTE_JUST_FOUND` standing on the depot tile to `depot_t::convois` as the
  `under_maintenance` entry is dropped. `depot_t::start_convoi()` accepts a
  Consist in either list and removes the Consist from both lists when the
  Consist starts. `depot_t::is_deletable()` refuses deletion of the depot
  while `depot_t::vehicles` is non-empty or while a Consist with vehicles is
  in `convois` or in `under_maintenance`, so a Consist in the depot holds the
  depot in existence in every one of those states. After a load,
  `depot_t::rebuild_maintenance_queue()` collects job vehicles from
  `depot_t::vehicles`, from the Consists in `convois`, and from the Consists
  in `under_maintenance` that are absent from `convois`.
- A convoy's entry in `depot_t::under_maintenance` lasts while the convoy is in
  `MAINTENANCE` or `OVERHAUL`. `depot_t::sync_step()` removes an entry whose
  convoy has been destroyed or has left those states before it steps the
  remaining entries. `convoi_t::sync_step()` asks the depot whether the Convoy's
  vehicles are complete and how long remains; it does not count `wait_lock` down
  itself in those states. `convoi_t::destroy()` removes a convoy that is
  destroyed while queued from the depot lists before the destructor invalidates
  the depot's reference to it. Without those removals, the next depot sync step
  would dereference a destroyed convoy.

### Maintenance duration

Availability is the share of a vehicle's working life spent fit for revenue
service rather than in routine maintenance (see [Terms](#terms)). If
`active_service_time` is the time spent in active service, that time is the
availability share of the active-service-plus-maintenance cycle, so the
maintenance time is the remaining share converted to the same basis:

`maintenance_time = active_service_time * (100 - availability) / availability` `[CODE]`

At 100% availability the wait is zero. At 80% availability every 100 ticks of
active service require 25 ticks of maintenance, so the vehicle is available for
80% of the cycle. `vehicle_t::get_maintenance_duration()` clamps availability to
the range 1 to 100, so a malformed value of 0 produces the wait for 1%
availability rather than a division by zero.

The 2017 design record contains two examples that instead treat
`(100 - availability)` as a percentage of active-service time: 90% availability
after 10 hours in service gives 1 hour in the depot, and the forum discussion
gives 75% availability after 1 hour as 15 minutes. Those examples are
arithmetically inconsistent with availability as a time share and with the
`100 / availability` purchase-price compensation in
`vehicle_desc_t::get_value()`; the implementation follows the definition and the
purchase-price formula. The 75% example is in the maintenance discussion
[FORUM:https://forum.simutrans.com/index.php/topic,16980.msg161553.html]; the
90% example is in the depot-visits section of
[project-roadmap](../project-roadmap.md).

`vehicle_t::get_maintenance_duration()` computes this duration from the
per-vehicle `active_service_time` counter. `convoi_t::sync_step()` adds the
sync-step interval to every vehicle in the convoy while the convoy is in an
active state: driving, loading, waiting for a load or a signal, shunting,
replenishing and schedule waiting. The counter is excluded while the convoy is
in `INITIAL`, `EDIT_SCHEDULE`, `LAYOVER`, `MAINTENANCE` or `OVERHAUL`.
`vehicle_t::maintain()` and `vehicle_t::overhaul()` reset the counter. The
counter is serialised in `vehicle_t::rdwr()` under Extended save revision 21
([savegame-versioning](../savegame-versioning.md)); older saves start at zero.

`convoi_t::enter_depot()` and `convoi_t::ziel_erreicht()` preserve the wait for a
maintenance or overhaul visit. Other depot visits clear it.

### Overhauls and upgrades

- Each vehicle becomes due for overhaul when any one of its distance,
  Time-based overhaul limit or Flight-cycle limit is exceeded.
  `vehicle_t::is_overhaul_due()` is the single test. It returns true when any
  one of these conditions holds:
  `km_since_last_overhaul` exceeds `max_distance_between_overhauls`;
  `vehicle_t::get_months_since_last_overhaul()` exceeds
  `max_months_between_overhauls`; or
  `vehicle_t::get_takeoffs_since_last_overhaul()` exceeds `max_takeoffs`. The
  three limits are alternatives, and a descriptor value of 0 disables that
  limit. `air_vehicle_t::get_takeoffs_since_last_overhaul()` returns
  `number_of_takeoffs`; every other vehicle returns 0. The counters are
  independent, so a vehicle can be due on more than one at once. The month count
  starts at the month of purchase stored in `overhaul_time` and restarts in
  `vehicle_t::overhaul()`. It counts in-game months whether the vehicle is in
  service, stored in a depot or unused. The Time-based overhaul limit affects
  only when an overhaul becomes due; availability and running cost remain driven
  by distance or flight-cycle count. There is no consist-wide or line-wide rule
  that makes a vehicle due; the grouping rule below only decides which vehicles
  join a visit.
- When a convoy enters a depot with `maintain_or_overhaul` and at least one
  vehicle is due, `depot_t::convoi_arrived()` also places every other vehicle in
  the overhaul group when it has covered at least the line's
  `overhaul_grouping_percentage` of its own overhaul interval (or flight-cycle
  count for aircraft), unless `do_not_overhaul` is set or its owner cannot afford the
  overhaul. The test is `vehicle_t::is_overhaul_nearly_due()`, which compares
  each of the vehicle's three counters with its own limit in one place; the
  flight-cycle counter is non-zero only for aircraft. The percentage defaults to 90, is
  read from `settings_t::overhaul_grouping_percentage` and simuconf for new
  lines and lineless convoys, and is saved per line under Extended save revision
  23. 0 disables grouping. Grouping applies only within one convoy, not across a
  line or the player's fleet. The Depots tab of the line management window sets
  it through `TOOL_CHANGE_LINE` command `'O'`; the control is disabled while
  `settings_t::get_simplified_maintenance()` is true.
- An overhaul resets the distance, flight-cycle and maintenance counters,
  records the overhaul month (which restarts the Time-based overhaul limit),
  resets availability through those counters and increments the overhaul count.
- `initial_overhaul_cost`, `max_overhaul_cost` and
  `overhauls_before_max_cost` define the escalating overhaul price.
  `vehicle_desc_t::get_initial_overhaul_cost()` and
  `vehicle_desc_t::get_max_overhaul_cost()` apply the `vehicle_maintenance`
  price index. `vehicle_t::overhaul()` calculates the price before incrementing
  `overhauls`, so the first overhaul uses `initial_overhaul_cost` and each
  later overhaul uses the next point on the escalation curve. The payment is
  recorded in `ATV_VEHICLE_MAINTENANCE`; see Maintenance accounting. The visit posts one alert for
  the Consist naming the depot, the number of vehicles overhauled and the sum of those payments:
  [fleet management: depot identity](fleet-management/depot-identity.md#depot-work-messages).
- An overhaul is revenue expenditure ([cost-of-capital](../cost-of-capital.md))
  and is a one-off cost
  [FORUM:https://forum.simutrans.com/index.php/topic,16980.msg161553.html]. It
  must not be treated as a recurring monthly fixed cost or as capital
  expenditure.
- On an overhaul visit, a replacement configured with
  `replace_data_t::on_overhaul` replaces the whole Consist before the overhaul
  loop when the overhaul group is non-empty. `depot_t::convoi_arrived()` records
  that the visit replaces the Consist, discards the maintenance work for the old
  vehicles and leaves the Consist in `INITIAL`; `convoi_t::step()` executes
  `convoi_t::replace_now()` on the next step, outside
  `vehicle_t::do_drive()`, using the depot that the Consist entered.
  `replace_data_t` describes one complete replacement Consist; the overhaul group
  is the trigger, not the set of vehicles replaced. `on_maintenance` remains a
  trigger for any maintenance visit. The replacement window exposes
  `on_maintenance` and `on_overhaul` as timing choices; the "Mark for replacing"
  button sends the selected timing in `replace_data_t::replacement_time`. The
  current path does not queue maintenance work for the new Consist on the same
  visit and does not add a separate shunting delay; see the open questions in
  [decisions and plan](depot-consist-formation/decisions-and-plan.md#open-questions).
- When `auto_upgrade_index` resolves and `do_not_auto_upgrade` is false, the
  overhaul applies the upgrade and charges the upgrade price instead of the
  ordinary overhaul price. The upgrade charge is also revenue expenditure.
  Maintenance history is retained. The upgrade keeps the overhaul duration,
  because it runs inside `vehicle_t::overhaul()`.
- An automatic upgrade is not accounted for as a replacement transaction: the
  old vehicle is not sold and the upgrade price is not split between revenue and
  capital. The whole charge is revenue expenditure. A replacement model is not
  planned for 15.x [RECOLLECTION:2026-11-24 user statement].
- An overhaul updates an owned vehicle to the latest available livery in the
  current livery scheme. In a convoy whose vehicles belong to more than one
  player, a vehicle owned by a player other than the convoy's owner keeps its
  livery.
- When the scheme selected by `convoi_t::get_livery_scheme_index()` has no
  livery available for the vehicle and the scheme is no longer available (that
  is, `livery_scheme_t::is_available()` returns false),
  `vehicle_t::update_livery()` calls
  `livery_scheme_t::get_latest_available_livery()` for each scheme in the order
  returned by `settings_t::get_livery_schemes()` and uses the first non-null
  result. If every scheme returns null, it uses the `"default"` livery.
  `vehicle_builder_t::build()` and
  `gui_convoy_assembler_t::get_latest_available_livery_image_id()` use the same
  search order.

### Maintenance accounting

`player_t::book_vehicle_maintenance()` records a signed amount in
`ATV_VEHICLE_MAINTENANCE` and adjusts the account balance by that amount. Fixed
monthly costs and mothballing charges are passed as negative amounts.
`player_t::book_vehicle_maintenance_one_off()` records a one-off payment without
applying `calc_adjusted_monthly_figure()`. `vehicle_t::overhaul()` passes the
negated overhaul or upgrade price to that method. An overhaul is revenue
expenditure: the payment reduces `ATV_OPERATING_PROFIT` and does not enter the
Asset Ledger or the Tax Written-Down Pool
([cost-of-capital](../cost-of-capital.md)). Unlike a way replacement, there is
no vehicle classifier that splits the charge between revenue and capital.

The pending-runtime `maintenance-overhaul` case sets the overhaul distance through
`convoy_x.set_maintenance_distances_for_testing()`, then asserts that the visit
increments the overhaul count, resets `km_since_last_overhaul`, returns availability
to the descriptor's starting value, and reduces cash by the vehicle's `overhaul_cost`
within a bound that allows the running costs booked on the final approach. The
scenario-only hook and the case are recorded in
[scripting-and-tests](../scripting-and-tests.md) [EXECUTION-VERIFIED:2026-11-24].

If an overhaul or automatic upgrade is unaffordable, `vehicle_t::overhaul()`
returns false without changing the vehicle. A scheduled conditional depot entry
is skipped before routing when an overhaul is unaffordable and
`convoi_t::is_maintenance_urgently_needed()` is false
(`convoi_t::advance_schedule()`). A convoy for which that test is true still
enters the depot, performs no maintenance work and is set to `INITIAL`, so it
remains in the depot until the player can pay.

Fixed maintenance continues during layover; `convoi_t::new_month()` charges it
and `convoi_t::sync_step()` discounts only salaries while the convoy is in
`LAYOVER`.

### Simplified maintenance

The project decision for 15.x is to keep `simplified_maintenance` as a switch and
to make it internally consistent. When the setting is true:

- `convoi_t::is_maintenance_needed()`,
  `convoi_t::is_maintenance_urgently_needed()` and
  `convoi_t::is_overhaul_due()` return false.
- `convoi_t::create_schedule()` and the depot line-creation path do not append
  the automatic conditional depot entry.
- `vehicle_t::get_availability()` and `air_vehicle_t::get_availability()` return
  the descriptor's starting availability; `vehicle_t::get_running_cost()`
  returns the descriptor's base running cost; and
  `vehicle_t::is_wear_affecting_vehicle()` returns false. `vehicle_t::step_km()`
  still advances the distance counters, so the getters would resume the
  accumulated wear if the setting were later turned off.
- `vehicle_desc_t::get_value()` multiplies the inflation-adjusted price by
  `100 / starting_availability`, rounded up. This is the cost-balancing
  compensation: a vehicle that is available for only part of its working life
  costs as much as the number of vehicles needed to cover that life. The
  multiplier applies to purchase, sale and asset value because all three read
  `get_value()`. It does not apply to `vehicle_desc_t::get_upgrade_price()`.
- The forum text says that a 75%-available vehicle costs 25% more, but its
  stated `1 / availability` formula produces 33.3% more. The stated formula is
  implemented; the example is arithmetically inconsistent. The original
  material is
  [FORUM:https://forum.simutrans.com/index.php/topic,16980.msg161553.html].
- Pre-15 saves load with `simplified_maintenance` forced true. The force runs
  after the simuconf overrides in `karte_t::rdwr_gamestate()`, so a local
  `simuconf.tab` containing `simplified_maintenance = 0` cannot turn the mode off
  for such a save. Their existing vehicles are valued by the multiplier whenever
  `vehicle_desc_t::get_value()` is called, so their sale and asset values change.
  This is the legacy-save policy.

  The line management Fleet tab disables the per-line depot maintenance limit
  and shows the notice "Overhaul tracking is disabled in simplified maintenance
  mode." in place of the vehicles-due-for-overhaul list. The Depots tab disables
  the overhaul grouping percentage and replaces the depot queue summary with the
  notice "Maintenance queue disabled in simplified maintenance mode." The
  replacement window disables the `on_maintenance` and `on_overhaul` timing
  choices. The depot vehicle specification greys the availability row, the
  overhaul and maintenance intervals, the minimum availability, the initial
  overhaul cost, the last-overhaul and since-maintenance condition rows and the
  Overhaul due row; the availability bar is replaced by the disabled notice.
  Replenishment rows stay active because replenishment is independent of
  maintenance. The **Depot stock** window greys its Availability and Since
  overhaul columns, shows "n/a" for availability and capacity, greys the
  maintenance-queue headers and replaces the empty queue text with "Maintenance
  queue disabled in simplified maintenance mode." The mothball control, the
  State box and replenishment states remain active. Every disabled display has
  the tooltip "Disabled in simplified maintenance mode."

The mode is therefore cheaper to operate but more expensive to buy. It is not
precisely economically comparable to full maintenance, and play-testing is
needed to confirm that the formula balances.

### Depot Consist Orders on a mixed visit

`depot_t::convoi_arrived()` handles a mixed maintenance and overhaul visit through the Depot Consist
Order. A blank order leaves the Convoy together; the per-vehicle queue releases each vehicle when
its own work is complete, and the Convoy leaves when all of its vehicles are released. A non-blank
order decomposes the Convoy on arrival: the Lead Vehicle stays in the Original Convoy and every
other vehicle waits in the Depot Vehicle Pool. `depot_t::try_assemble_convoy()` re-forms the
Consist from the pool when the order can be satisfied.

The behaviour, the recipient rules and the failure modes are in
[depot consist formation](depot-consist-formation.md#decomposition) and
[Depot Assembly](depot-consist-formation.md#depot-assembly). `depot-order` and
`depot-order-exclude` in `tests/pending-runtime/maintenance-cases/` cover the order path. The
two-train pooling case is deferred until a two-locomotive fixture exists.

## Decisions, deferrals and open questions

This section records the decisions taken for 15.x, the work intentionally
deferred, and the remaining open questions. Recommendations are not decisions
and are marked `[UNVERIFIED]`.

### Early decision for scheduled maintenance visits (implemented; schedule-index deferred)

The 2016 design records a requirement, not a complete algorithm. Its stated purpose
is to avoid convoys dumping cargo on a depot visit
[FORUM:https://forum.simutrans.com/index.php/topic,15473.0.html]:

- the decision to visit a depot, and the reservation of a maintenance spot at that
  depot, is made each time the convoy skips the depot on its schedule, rather than
  when it arrives;
- each depot automatically services one convoy per line at a time;
- each depot has a maximum number of convoys that it can service at once;
- all depot visits use the same rules, including a manual Go To Depot and a future
  Upgrade order;
- Jamespetts noted that consideration would also need to be given to a mechanism
  that stops goods, passengers and mail bound for a stop beyond the depot from
  loading onto the convoy.

The thread does not define the exact decision point or the reservation mechanism; its
author deferred a separate discussion of depot visit behaviour.

The early decision is implemented:

- The decision is stored in three spare bits of the byte that holds
  `is_choosing` and `last_stop_was_depot` in `convoi_t`:
  `conditional_depot_present`, `conditional_depot_decided` and
  `conditional_depot_visit`. The bits add no size to `convoi_t`.
- `convoi_t::reset_conditional_depot_state()` runs when the schedule is set,
  when a line schedule update is applied, and when the convoy enters a depot. It
  records whether the schedule has a conditional depot and clears the decision.
- `convoi_t::update_conditional_depot_state()` runs at every halt before loading.
  The first halt after the reset evaluates, once, the maintenance predicate:
  `convoi_t::is_maintenance_needed()` and either
  `convoi_t::is_maintenance_urgently_needed()` or
  `convoi_t::can_afford_overhaul_visit()`. At the last halt before a conditional
  depot, the same call takes the visit when
  `convoi_t::needs_replenishment_at()` finds that the remaining range does not
  cover the distance to the next replenishment point. The maintenance result is
  binding for the next conditional depot; the range check can additionally take
  the visit at the last halt, and the last-halt discharge empties the convoy
  before a replenishment visit. Urgent maintenance overrides a skip in
  `convoi_t::advance_schedule()` and `convoi_t::turn_at_skipped_depot()`.
- `haltestelle_t::fetch_goods()` walks the schedule from the current stop. If the
  decision is to visit, the walk stops at the first `conditional_skip` depot entry
  and refuses the packet. Cargo whose next transfer or destination is before the
  depot still loads. The filter applies only when the loading schedule is the
  convoy's own schedule; a split-off portion loaded against a target schedule is
  not covered. A range replenishment visit sets the same decision flag.
- `convoi_t::find_next_depot_visit()` supplies the depot index, direction and
  schedule distance to `convoi_t::update_conditional_depot_state()` and
  `convoi_t::is_last_halt_before_depot()`.
- `convoi_t::is_last_halt_before_depot()` identifies the last halt before a depot.
  While the decision is to visit, `convoi_t::unload_individual_vehicle_at()` is
  called with `force_discharge`, so the convoy is emptied at that halt and arrives
  at the depot empty. This is the safety net for cargo loaded before the decision
  and for a later conditional depot that the state does not track.
- The state is saved as one byte under Extended save revision 22. Older saves start
  undecided and evaluate at the next halt.
- A Mirrored Schedule is treated as its Expanded Sequence. When
  `convoi_t::turn_at_skipped_depot()` turns the convoy early because the
  conditional depot entries ahead will be skipped, it calls
  `convoi_t::reset_conditional_depot_state()` before returning. The skipped
  depot entry is never reached, so this reset is the equivalent of the skip
  reset in `convoi_t::advance_schedule()`; the next halt evaluates the next
  visit. The scan in `convoi_t::turn_at_skipped_depot()` and the walks in
  `convoi_t::is_last_halt_before_depot()`, `convoi_t::clear_estimated_times()`
  and `convoi_t::book_departure_time()` use the full expanded cycle length
  (`2 * entry count - 2`), so a depot or halt on the return leg is reached. This
  makes a Mirrored Schedule behave like an explicit schedule that lists the
  return leg as separate entries.

The decision covers only the next conditional depot. A schedule may contain more
than one; later entries keep the late decision in
`convoi_t::advance_schedule()`, which also takes the visit when
`convoi_t::needs_replenishment_here()` is true. Tracking a specific depot would
need a schedule-index byte. The project maintainer has deferred that byte until player
feedback from a completed 15.x shows that schedules with more than one
conditional depot need it. This is an intentional deferral, not an open design
question; the last-halt set-down remains the protection.

The per-line limit that decides whether a convoy may take a depot maintenance
place is recorded in the Depot visits section above.

### Composition of consists from non-identical rolling stock

Depot Consist Orders define composition from non-identical rolling stock: each slot names a goods
category and a prioritised list of specific vehicles or rules; `consist_order_t::check()` reports a
broken coupling chain, missing power or an invalid end; and `depot_t::try_assemble_convoy()` and
`depot_t::try_form_new_convoy()` match the slots from the Depot Vehicle Pool with
`convoi_t::match_consist_order()`. The pool may hold vehicles from more than two Convoys. The player
authors the order, and an unsatisfied slot leaves the Convoy in the depot with a report.

### Resale value and the second-hand market

`vehicle_t::calc_sale_value()` depreciates by age and by whether the vehicle has
been driven; it does not consider wear or overhaul history. It is the suggested
asking price for a second-hand listing and the asset value used by
`player_t::calc_assets()`.

`vehicle_t::calc_scrap_value()` is the fallback disposal value: a percentage of
`vehicle_desc_t::get_value()` set by `settings_t::get_scrap_value_percent()`.
`depot_t::get_disposal_value()` decides between a refund and scrap for a vehicle
in a depot. The market, listing, purchase, delivery charge, refund and
liquidation rules are described in the
[second-hand vehicle market](economy-and-vehicles.md#second-hand-vehicle-market--implemented)
section of the economy registry.

## User-interface work

The **Depot stock** window (`depot_stock_frame_t` in `gui/depot_frame.cc`) shows
the loose vehicles in `depot_t::vehicles`, the seller's `second_hand_listing_t`
entries at that depot, and the maintenance jobs in `depot_t::maintenance_queue`.
It provides the mothball checkbox for a loose vehicle (`TOOL_CHANGE_DEPOT`
subcommand `'m'`), the one month's fixed maintenance that the transition charges
beside it, the For sale checkbox and Price input (`'h'`, `'j'` and `'k'`), and
the queue-priority arrows for a Consist (`'p'` and `'P'`). The window is
described in [gui](../gui.md#depot-stock-and-maintenance-window).

The line management window (`schedule_list_gui_t` in `gui/schedule_list.cc`) has
a **Fleet** tab and a **Depots** tab. The Fleet tab has the Target consists
control, the Fleet status table, the automatic adjustment policy and the
schedule-spacing controls; [interface](depot-consist-formation/interface.md#fleet-tab)
gives the full layout. Its maintenance controls are:

- a per-line depot maintenance limit number input and Apply button, which commit
  `TOOL_CHANGE_LINE` command `'D'` with the value of
  `simline_t::max_convoys_at_depot`;
- a **Vehicles due for overhaul** table. It lists every vehicle for which
  `vehicle_t::is_overhaul_due()` is true in a Consist assigned to the line,
  with the vehicle name, the Consist name and the due reason. The due reason
  shows the distance, month or flight-cycle count against its limit, separately or
  together when more than one limit is exceeded.

A Fleet tab depot block with an order gives the counts and an estimate of the
complete Consists that each [Depot Consist Order](depot-consist-formation.md#terms)
can form from its non-optional slots, then a status line, one row per slot with
the available and in-maintenance matches, and a Held consists row. The slot
tooltips list the matching vehicle names. The Consists tab has no Maintenance
column.

The Depots tab adds:

- one block for each depot in the line's schedule. The depot icon is a
  `button_t` of type `button_t::depot_automatic` whose target position is
  `depot_t::get_pos()`, so a left click moves the map and pointer to the depot.
  The block also shows the depot's map coordinates, the number of the line's
  Consists currently in it, and a queue summary with the number of maintenance
  places in use, the total, the waiting jobs, the completed jobs and the number
  of loose pool vehicles;
- one row for each of the line's Consists in the depot, with a button that opens
  the Consist detail window, the Consist name, its state, and the remaining
  maintenance time. For a stored Consist the row shows the remaining storage
  replenishment time or "Ready";
- a per-line overhaul grouping percentage number input and Apply button, which
  commit `TOOL_CHANGE_LINE` command `'O'` with the value of
  `simline_t::overhaul_grouping_percentage`.

The replacement window (`gui/replace_frame.cc`) has three timing choices:
`replace_data_t::manual`, `replace_data_t::on_maintenance` and
`replace_data_t::on_overhaul`. The "Mark for replacing" button sends the
selected value through `replace_data_t::sprintf_replace()`. `on_replenish` is
not offered because it has no trigger code; see
[range-stops-replenishment](range-stops-replenishment.md).

The depot vehicle specification (`gui_vehicle_spec_t` in
`gui/components/gui_convoy_assembler.cc`) shows one overhaul interval row for
each limit configured on the vehicle descriptor: the distance limit, the
Time-based overhaul limit and the Flight-cycle limit. For an existing vehicle it
also shows one **Next overhaul** row per configured limit, with the current
count against that limit. The consist details maintenance
widget (`gui_vehicle_maintenance_t` in `gui/convoi_detail_t.cc`) labels its
progress row **Next overhaul** and shows the counter closest to its own limit as
current / limit in that limit's unit, with a bar for the same counter. The row
tooltip explains that the next overhaul is due when any overhaul limit is
exceeded. Both displays use `vehicle_t::is_overhaul_due()` for the due state.

The consist details costs table adds one row per staff type used by the consist
immediately before the staff cost row. Each row shows the paid headcount on each
vehicle and the consist total; the total rounds the combined hundredths once per
staff type, so it can differ from the sum of the vehicle cells.
`convoi_t::get_vehicle_staff_count()` supplies a vehicle's value and
`convoi_t::get_staff_count()` supplies the total; the total also drives
`convoi_t::get_salaries()`.

The **Since overhaul** column of the Depot stock window shows the same closest
counter and uses `COL_DANGER` when `vehicle_t::is_overhaul_due()` is true. A
vehicle whose closest counter is its Time-based overhaul limit shows a month
count.

## Open questions

- How should availability values outside the range 1 to 100 be validated?
  `vehicle_t::get_maintenance_duration()` clamps them to that range, and
  `vehicle_desc_t::get_value()` treats a zero starting availability as 100, but
  the descriptor reader rejects neither zero nor a value above 100.
- Do the depot trigger states named
  `conditional_depart_before_wait` and `conditional_depart_after_wait` implement
  the recorded before-wait and after-wait meanings? The design meanings are
  explicit; this is an implementation verification, not an open mechanic.
- The maintenance countdown and queue survive save/reload: the `maintenance-reload`
  pending-runtime reload case holds a Consist in `OVERHAUL` with its depot jobs
  queued while a network client joins the server, so the server saves and reloads
  its state mid-overhaul and the preserved join save then loads offline. Both
  loads re-assert the Consist in `OVERHAUL`, absent from `depot_t::convois`, with
  every vehicle in the rebuilt `depot_t::maintenance_queue`. Exact tick equality
  of the countdown across a load has no case; the case asserts a positive service
  wait that does not rise after the load, and priority renumbering after a load
  has no case.
- Does the `100 / starting_availability` purchase-price compensation balance?
  The recorded formula and the recorded 75% example disagree; the formula is
  implemented, but no play-test has compared simplified and realistic modes.
- Does the per-line depot limit behave correctly when a convoy is held in
  `INITIAL` for an unaffordable overhaul? The convoy counts against the limit
  and urgent maintenance bypasses it, but no runtime case tests the interaction.
- Does the 90% grouping rule produce the intended number of overhauls in a mixed
  consist? The rule is implemented, but no runtime case sets two vehicles at
  different distances.
- Is one closest-counter value enough in the Depot stock window's **Since
  overhaul** column? The column shows the counter with the greatest fraction of
  its limit and the tooltip names the choice. Showing every configured counter
  would need a second line or a wider column.
- The scheduled-depot edge cases in the Open questions section of
  [schedule-and-consists](schedule-and-consists.md) remain separate defects.

## Resumption order

1. Add behavioural tests for the per-line depot limit, the 90% grouping rule,
   the replacement delay, duration, queue progress, urgent diversion,
   affordability and the reordered maintenance queue.
2. Verify save/reload and two-process determinism of the new line and settings
   fields, the active-service counter, the queue and the overhaul financial
   state.
3. Re-run the checks with vehicles that have moved between consists, so each
   vehicle keeps its own maintenance and active-service history.
4. Reconsider a cross-convoy overhaul exchange and a schedule-index byte only
   after player feedback from a completed 15.x.
