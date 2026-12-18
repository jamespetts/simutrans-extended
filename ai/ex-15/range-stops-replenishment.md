---
status: draft
verified: ex-15 @ 06431bfd2a plus working tree (2026-12-18; replenishment helpers, schedule commit checks including conditional depot entries, automatic selection and dwell, runtime fixture, depot range display, depot storage replenishment completion and blocked early start, pool release times, automatic schedule markers, line advisory, per-mode replenishment counters and revision 27 serialisation; plain scheduled depot replenishment, out-of-range depot recovery and remaining-range warning; replacement on replenishment and the single-window Replace window authoring surface; simplified-maintenance halt replenishment, over-range halt-leg check and tests; per-Traction-Type replenishment capability and building extended version 11; Route distance lookahead including convoy worker threads, schedule and conditional depot checks, exhausted-range warning and pause-safe route searches)
---
# ex-15 range stops and replenishment

**Covers:** `vehicle/vehicle.*`, `vehicle/air_vehicle.*`, `simconvoi.cc`
(range checks, `REPLENISHING` and replacement), `simdepot.*` (depot timing),
`dataobj/schedule_entry.h`, `dataobj/schedule.cc`, `gui/schedule_gui.*`,
`gui/depot_frame.*`, `dataobj/replace_data.h`, `descriptor/vehicle_desc.h`,
`descriptor/building_desc.h` and `path_explorer.cc`. Parent:
[schedule-and-consists](schedule-and-consists.md).

Read this before implementing automatic range-stop detection, replenishment
dwell, replenishment facilities, depot replenishment timing or replacement on
replenishment. Simutrans vocabulary is defined in the [glossary](../glossary.md).

## Terms

- **Convoy** is the historic and code name for the object represented by `convoi_t`;
  the user interface calls it a **Consist**.
- **Range** is the maximum distance a vehicle can travel on its stored energy before
  it must be replenished, in kilometres. `vehicle_desc_t::get_range()` returns the sum
  of the ranges of the vehicle's [Consumable Traction
  Modes](bimode-vehicles.md#terms), or zero when a mode has no range limit or the vehicle
  has no consumable mode; zero means unlimited range.
- **Remaining range** is `vehicle_t::get_remaining_range()`: for every Consumable
  Traction Mode with a declared range, the declared range less that mode's
  `vehicle_t::km_since_last_replenish(mode)`, summed over the modes and clamped at
  zero.
- **Limiting remaining range** is the smallest remaining range among the convoy's
  vehicles with a non-zero range.
- **Limiting replenishment time** is the longest
  `vehicle_desc_t::get_replenishment_seconds()` among the convoy's vehicles with a
  non-zero range.
- **Replenishment** is refuelling or otherwise restoring the vehicle's range. Its
  duration is `vehicle_desc_t::get_replenishment_seconds()`. A mode's
  [Replenishment Method](bimode-vehicles.md#terms) states whether the mode is restored
  at a replenishment point or from the electrified way.
- **Storage visit** is a depot visit whose flags include `schedule_entry_t::store`,
  so `convoi_t::enter_depot()` records the arrival in `convoi_t::arrival_time` and
  the Convoy remains in `convoi_t::INITIAL` until it is started.
- **Conditional depot entry** is a schedule entry at a depot whose
  `schedule_entry_t::conditional_skip` flag is set. The convoy takes the visit
  when it needs maintenance or replenishment there.
- **Replenishment point** is a depot entry, including a conditional depot
  entry, or a halt with a matching replenishment facility. In simplified
  maintenance mode every halt is a replenishment point and no depot is one; see
  [Simplified maintenance](#simplified-maintenance).
- **Replenishment facility** is a halt containing a building whose descriptor has
  a nonzero `building_desc_t::get_replenish_types()` mask that includes at least
  one of the convoy's Traction Types, and whose
  `building_desc_t::get_finance_waytype()` equals the convoy's waytype. The mask
  has one bit per `vehicle_desc_t::engine_t`, so a road stop that replenishes bio
  traction does not replenish a diesel vehicle. A building pak from before
  extended version 11 with only `FLAG_REPLENISH_ENABLE` is read with every
  Traction Type bit set.
- **Automatic range stop** is a replenishment point selected because the convoy
  cannot reach the next replenishment point within its limiting remaining range.
- **Forced range stop** is a halt marked `schedule_entry_t::force_range_stop`,
  requiring replenishment there whether or not the automatic calculation selects
  it.
- **Schedule polyline** is the sum of `shortest_distance()` for each consecutive
  pair of schedule entries in the Expanded Sequence, converted with
  `settings_t::get_meters_per_tile()`.
- **Route distance** is the length in metres of a path found by `route_t::calc_route()`
  or `route_t::calc_ocean_route()` between two positions. The path is walked tile by
  tile: a straight tile adds
  `VEHICLE_STEPS_PER_TILE` vehicle steps and a diagonal tile adds
  `vehicle_base_t::get_diagonal_vehicle_steps_per_tile()` vehicle steps; the total
  vehicle steps are multiplied by `settings_t::get_meters_per_tile()` and divided by
  `VEHICLE_STEPS_PER_TILE`.
- **Expanded Sequence** is the schedule visits with the return leg listed
  separately; the compact schedule stores each stop once. The definition is in
  the Terms section of [depot-maintenance](depot-maintenance.md#terms).

## Settled design

### Range, selection and dwell

- Range is static and comes from the vehicle descriptor. Deriving it from
  simulated fuel consumption is rejected by design
  [FORUM:https://forum.simutrans.com/index.php/topic,14991.msg193647.html].
- At a replenishment point, the convoy measures the Route distance along the
  Expanded Sequence from that visit to the next replenishment point. If that
  distance is greater than the limiting remaining range, it replenishes. Otherwise
  it passes the point without replenishing, to avoid unnecessary dwell. A leg with
  no route falls back to the Schedule polyline distance for that leg.
- A forced range stop always causes the convoy to replenish when its halt has a
  matching facility. It does not depend on the distance rule.
- Replenishment applies to every vehicle with a limited range. The dwell is the
  longest `replenishment_seconds()` among those vehicles, and every one of their
  per-mode counters resets. A vehicle with unlimited range neither replenishes nor
  contributes to the dwell.
- `convoi_t::find_next_replenishment_distance_cached()` caches the Route distance
  from a schedule visit to the next replenishment point by schedule, visit index and
  direction, so repeated checks during a stop do not repeat route searches. The
  cache is invalidated by `convoi_t::hat_gehalten()` when the halt id differs from
  `convoi_t::last_stop_id`, and by `convoi_t::set_schedule()` and
  `convoi_t::recalc_metrics()` on schedule or consist changes. The cache is
  transient and is not serialised; a loaded convoy starts with an empty cache and
  computes the same Route distance from the saved state. A lookup on a convoy
  worker thread computes the Route distance directly and bypasses the cache. The
  selection comparison itself is evaluated on each call, so a newly coupled
  short-range vehicle and a replenished counter are taken into account before
  departure.
- Replenishment overlaps loading and unloading. Its duration extends the minimum
  stop dwell rather than cancelling ordinary loading
  [FORUM:https://forum.simutrans.com/index.php/topic,16980.msg161553.html].
- The dwell is derived from the existing `convoi_t::arrival_time`,
  `convoi_t::wait_lock`, `convoi_t::current_loading_time` and the
  `REPLENISHING` state. The counters reset when the dwell completes, so the
  selection remains true while the convoy is at the stop.
- A forced range stop whose ranged vehicles are all already replenished has
  nothing to restore and starts no dwell.
- A depot is a replenishment point in normal maintenance. A maintenance or
  overhaul visit lasts at least the limiting replenishment time; a storage visit
  restores the counters once its limiting replenishment time has elapsed while
  the Convoy remains in the depot; a conditional depot entry taken for range
  is a maintenance visit. An ordinary scheduled depot entry also restores the
  counters when the next leg exceeds the remaining range; it has no separate
  dwell. In simplified maintenance mode a depot is an ordinary stop and every
  halt replenishes range without a dwell; see
  [Simplified maintenance](#simplified-maintenance).

### Facilities and failure

- The facility query is matched by waytype and Traction Type.
  `haltestelle_t::can_replenish(waytype_t, uint16 traction_types)` walks the halt
  tiles and returns true for a building whose `get_replenish_types()` mask
  intersects the supplied Traction Type mask and whose `get_finance_waytype()`
  equals the convoy's waytype; a zero supplied mask matches any replenishment
  facility of the waytype. `haltestelle_t::can_replenish(waytype_t)` is the
  any-Traction-Type query used by scripts. A building with `ignore_wt` does not
  match.
- The schedule editor refuses to set `force_range_stop` on a halt without a
  matching facility. If the flag is already set, the control remains enabled so
  the player can clear it after a facility is removed.
- A halt entry cannot be both a forced range stop and conditionally skipped.
  `schedule_entry_t::conditional_skip` is the flag that skips a halt entry when
  the convoy has nothing to do there. The schedule editor prevents the
  combination. If a schedule contains both flags anyway, `force_range_stop` takes
  precedence and the entry is not skipped.
- A conditional halt with a matching facility is a replenishment point. The
  conditional skip is not applied when the convoy needs to replenish there:
  replenishment is something to do even with no cargo. A forced range stop is
  never skipped.
- A conditional depot entry is a replenishment point. The convoy takes the
  visit when it needs maintenance or when its remaining range does not cover
  the Route distance to the next replenishment point. The last halt before the
  depot discharges the load before the visit.
- If a forced stop is reached without a matching facility, the convoy emits a
  `message_t::warnings` message at arrival naming the convoy, halt and waytype,
  and continues. If the next facility is then unreachable, the range failure
  applies.
- If no facility is reachable within the limiting remaining range, the convoy
  enters `convoi_t::OUT_OF_RANGE`, emits a specific `message_t::warnings` message
  naming the limiting vehicle and the next facility, and the existing
  `convoi_t::emergency_go_to_depot()` recovery applies.
- Pakset placement expresses the refuelling practice. Road and rail refuelling is
  normally a depot or garage operation, so a pakset that follows the normal
  practice does not place `replenish_enable` on road or rail station buildings.
  Aircraft and ship replenishment normally happens at the stand or berth. A road
  or rail halt facility is a deliberate service stop, and its cost is the
  replenishment dwell.

### Schedule feasibility and consist orders

- A schedule must not contain a gap between replenishment points greater than the
  smallest limiting full range among the convoys that serve it.
- The check uses the full range, because the schedule is a plan and the convoy
  replenishes at each replenishment point. Where a convoy is available,
  `convoi_t::check_schedule_replenishment_range()` sums the Route distance of each
  leg and falls back to the Schedule polyline per leg when no route exists. A line
  with no assigned convoy passes a zero range and receives a warning that the
  check will run when a convoy is assigned. In simplified maintenance mode every
  halt is a replenishment point, so the check measures each leg between
  consecutive halts and a schedule with no depot is valid when every leg is
  within range.
- The check runs when a line or convoy schedule is committed, when a convoy is
  assigned to a line, when a convoy's vehicles change, on replacement, and on
  depot assembly.
- A line schedule with no assigned convoy is allowed with a warning that the
  range check will run when a convoy is assigned. The check is enforced at the
  assignment.
- A consist order is validated before it is committed. The resulting convoy must
  be able to reach the next replenishment point. At a stop with a matching
  facility or at a depot, the comparison uses the full range; at a stop without
  one, it uses the remaining range. In simplified maintenance mode every halt
  is a replenishment point, so the comparison uses the full range at every halt
  and measures the leg to the next halt. A refused order leaves every vehicle
  where it was and emits a `message_t::warnings` message.

### Depot replenishment

- A maintenance or overhaul visit lasts at least the vehicle's replenishment
  time. `vehicle_t::depot_job_duration` is the maximum of the existing duration
  and `vehicle_desc_t::get_replenishment_seconds()` converted with
  `karte_t::get_seconds_to_ticks()` for vehicles with a non-zero range. The
  existing `vehicle_t::maintain()` and `vehicle_t::overhaul()` resets remain valid
  because the queue prevents departure until the job completes.
- A storage visit uses `convoi_t::arrival_time` as the depot arrival time.
  `convoi_t::get_stored_replenishment_remaining()` returns the ticks left before
  the range is restored. While the Convoy is in `convoi_t::INITIAL`,
  `convoi_t::complete_stored_replenishment()` runs in `convoi_t::step()` and
  resets `km_since_last_replenish` for every ranged vehicle once the visit has
  lasted at least the limiting replenishment time. The restore therefore
  completes automatically while the Convoy remains in the depot.
- A start attempt before the storage visit has lasted the limiting replenishment
  time is refused: `convoi_t::start()` returns false without changing state, and
  `depot_t::start_convoi()` leaves the Convoy in the depot and its lists. For a
  local start attempt, `depot_t::start_convoi()` opens a window naming the
  remaining time and remaining range.
- `convoi_t::rdwr()` sets `arrival_time` to the load time when loading, so a
  storage replenishment timer restarts after a reload. This delays rather than
  shortens the wait and is accepted to avoid a new saved field.
- A vehicle moved to the Depot Vehicle Pool without a maintenance job uses the
  existing `vehicle_t::depot_release_time` to record its replenishment completion
  time, so an assembled convoy can tell whether it has been in the depot long
  enough.
- The depot window shows the range the convoy has now (the full range after the
  storage visit completes), its limiting replenishment time and, for a storage
  visit, the time remaining before its range is restored.

### Simplified maintenance

When `settings_t::get_simplified_maintenance()` is true, range replenishment is
implicit at every halt:

- `schedule_t::is_replenishment_point()` returns true for every halt and false
  for every depot. A depot is an ordinary stop in this mode.
- `convoi_t::hat_gehalten()` calls `convoi_t::complete_replenishment()` once on
  arrival at each halt. That call resets every ranged vehicle's per-mode
  counters and loads fuel for the next leg between halts.
- `convoi_t::laden()` does not enter `convoi_t::REPLENISHING`, so there is no
  replenishment dwell. A leg longer than the range remains a schedule defect:
  `convoi_t::prepare_for_routing()` reports it as `convoi_t::OUT_OF_RANGE`.
- `convoi_t::start()` replenishes a stored consist on departure without the
  storage replenishment wait. `depot_t::queue_pool_vehicle_maintenance()` sets
  no `vehicle_t::depot_release_time` for a vehicle moved to the Depot Vehicle
  Pool.
- `schedule_t::check_replenishment_range()` applies the per-leg range check to
  each leg between consecutive halts. The check therefore accepts a schedule
  with no depot, and the per-leg range limit remains in force.
- `replace_data_t::on_replenish` is unavailable. `depot_t::convoi_arrived()`
  ignores a loaded order with that timing, and the Replace windows fall back to
  manual timing. The trigger is disabled because the mode has no replenishment
  event.
- The fuel mass remains a live quantity: the tank is reloaded for each leg
  instead of draining to empty and remaining empty. A pre-revision-34 vehicle
  starts empty and takes its first load at its first halt.

### Replacement on replenishment

- `replace_data_t::on_replenish` defers the vehicle exchange to a depot. At the
  first replenishment after the order is set, the convoy calls
  `convoi_t::set_depot_when_empty(true)` and `convoi_t::set_no_load(true)`. It
  continues to unload, then goes to the next depot on its schedule.
  `replace_data_t::get_use_home_depot()` forces the home depot; otherwise the
  existing `convoi_t::go_to_depot()` search falls back to the nearest suitable
  depot and then `home_depot`. Simplified maintenance has no replenishment
  event, so `depot_t::convoi_arrived()` ignores this timing and the Replace
  windows disable it in that mode.
- `convoi_t::replace_now()` uses the depot the convoy is in, not `home_depot`.
  The completion message uses that depot.
- `depot_t::convoi_arrived()` handles `on_replenish` without requiring the
  `maintain_or_overhaul` visit flag. `convoi_t::step()` in `INITIAL` handles a
  convoy that is already in a depot when the order is set.
- The Replace window (`fleet_replace_frame_t`) exposes `on_replenish` as one of
  the five choices under **When**.
- `convoi_t::replace_now()` preserves `reverse_schedule` across
  `convoi_t::reset()`.

### Through journeys and presentation

- `force_range_stop` is not a through-journey boundary. It is removed from
  `path_explorer_t::compartment_t::through_predicate_allows()` and
  `path_explorer_t::compartment_t::collect_downstream_stops()`. The payload stays
  aboard unless the same schedule entry also carries
  `schedule_entry_t::discharge_payload`.
- A convoy-bound schedule view shows automatic markers derived from that
  convoy's actual remaining range.
- A line-bound schedule view shows an advisory derived from
  `simline_t::get_min_range()`, assuming a full-range start at the first entry. If
  every assigned convoy has the same `min_range`, the markers are shown without a
  caveat. Otherwise the view says the markers are an advisory for the most
  restrictive convoy. With no assigned convoy, the view shows no automatic
  markers and says why.
- Forced markers remain visible in both views. Automatic and forced markers use
  distinct indications; the recorded design proposes black for an automatic stop
  and dark red for a forced stop
  [FORUM:https://forum.simutrans.com/index.php/topic,17852.msg193779.html].
- Range selection and schedule feasibility use the Route distance of the driven
  route. The automatic range-stop markers in the schedule editor and the line
  advisory use the Schedule polyline through
  `schedule_t::find_next_replenishment_point()`; forced markers use
  `schedule_entry_t::force_range_stop` directly. The consumed range remains the
  driven distance: `convoi_t::increment_odometer()` and `vehicle_t::step_km()` count
  what the convoy actually drives.

## Current implementation

### Range values and the out-of-range guard

- `convoi_t::calc_min_range()` sets `convoi_t::min_range` to the smallest non-zero
  descriptor range among the convoy's vehicles. A convoy of only zero-range
  vehicles has `min_range` zero and no range restriction.
- `convoi_t::prepare_for_routing()` skips waypoints to find the next halt or
  depot, adds the straight-line distance from the last stop to the current
  position, and compares that distance with `min_range`. Exceeding the range sets
  `convoi_t::OUT_OF_RANGE` and reports a vehicle problem. When the convoy is
  already in `OUT_OF_RANGE`, has a limited range and `get_min_remaining_range()` is
  zero, `prepare_for_routing()` returns false, leaving the convoy in
  `OUT_OF_RANGE`; the recovery path in `convoi_t::step()` then sends it to a depot.
- `convoi_t::prepare_for_routing()` is a separate guard from the automatic
  range-stop system: it reads `convoi_t::min_range` and compares straight-line
  distance, without reading `km_since_last_replenish` or using the Expanded
  Sequence.
- `convoi_t::go_to_depot()` tests depot reachability against
  `convoi_t::get_min_remaining_range()`, using `convoi_t::has_limited_range()` to
  distinguish an unlimited Convoy from one whose remaining range is zero. A
  Consist whose range is exhausted cannot drive to a depot, so the function
  reports failure and `convoi_t::emergency_go_to_depot()` teleports it. When the
  current schedule entry is already a depot carrying the requested visit flag,
  the function keeps that entry instead of inserting a duplicate. The
  range-exhaustion teleport is `convoi_t::emergency_go_to_depot()` called with
  `maintain` false; it calls `convoi_t::enter_depot()` with
  `schedule_entry_t::store`, so `convoi_t::arrival_time` records the arrival and
  the range is restored by `convoi_t::complete_stored_replenishment()` after the
  limiting replenishment time; a start attempt before then is refused as
  described under [Storage visit](#terms).
- `player_t::report_vehicle_problem()` derives the destination of an
  `OUT_OF_RANGE` message from the schedule's current visit. When
  `convoi_t::has_limited_range()` is true and `get_min_remaining_range()` is zero,
  it reports "Vehicle %s has exhausted its range before reaching %s." Otherwise it
  reports the straight-line distance from the last stop to the destination and the
  excess over the limiting remaining range.
- `vehicle_t::step_km()` increments `km_since_last_replenish[mode]` for the active mode
  when the mode is consumable, and `vehicle_t::get_km_since_last_replenish()` exposes
  the total over the modes with a range limit. `convoi_t::get_min_remaining_range()`
  reduces `vehicle_t::get_remaining_range()` to the smallest remaining range among the
  convoy's vehicles with a limited range.
- A multi-mode vehicle carries one counter per Traction Mode, so electric running on the
  wires consumes no diesel or battery range. While the active mode is electric on an
  electrified way and `vehicle_desc_t::get_recharge_from_electrified_way()` is true,
  `vehicle_t::replenish_from_electric_way()` restores every mode whose Replenishment
  Method is `vehicle_desc_t::replenish_from_electrified_way` at the standard rate: the
  full range over `vehicle_desc_t::get_replenishment_seconds()`. Battery and fuel cell
  Traction Types have that method; the diesel Traction Type uses
  `vehicle_desc_t::replenish_at_stop` and refills only at a replenishment point or a
  depot. The counters and the per-mode recharge fractions are serialised from save
  revision 27. Multi-traction runtime: [bimode-vehicles](bimode-vehicles.md).

### Schedule authoring, facilities and runtime

- `force_range_stop` is stored in `schedule_entry_t`, serialised in the schedule,
  editable in `gui/schedule_gui.cc`, and exposed to scripts as
  `schedule_entry_x.force_range_stop`.
- `schedule_t::is_replenishment_point()` classifies an entry as a depot entry
  or a halt where `haltestelle_t::can_replenish()` matches the queried waytype
  and Traction Type mask. The mask comes from `convoi_t::get_traction_types()`
  for consist-bound work and from `simline_t::get_traction_types()` for
  line-bound work; zero means any facility of the waytype.
  `schedule_t::find_next_replenishment_point()` returns the next such visit with
  the Schedule polyline distance along the Expanded Sequence in metres. The
  schedule editor's automatic range markers use the same mask and polyline
  distance; the forced range stop control uses the same mask.
- `convoi_t::get_route_leg_metres()` calculates the Route distance of one leg:
  `route_t::calc_ocean_route()` first for a long ocean water leg, and
  `route_t::calc_route()` with the route parameters that `convoi_t::drive_to()` uses
  for the leading vehicle's waytype. Those parameters are the convoy tile length
  for road, the true tile length plus 8888 for a reversing rail destination, and
  zero for other waytypes. On the main thread it calls
  `karte_t::await_convoy_threads()` first, disables interrupts around the search
  and restores the previous interrupt state with `intr_is_enabled()`. On a convoy
  worker thread (`convoi_t::threaded_step()`) it skips the await and leaves the
  main-thread interrupt flag untouched; the worker has its own route-search node
  pool and marker slot, so `convoi_t::drive_to()` evaluates conditional skip
  entries through `convoi_t::needs_replenishment_here()` with the same Route
  distance as the main thread. A leg with no route returns false and the caller
  falls back to the Schedule polyline.
- `convoi_t::find_next_replenishment_distance_cached()` walks the Expanded
  Sequence, sums `convoi_t::get_route_leg_metres()` for each leg to the next
  replenishment point, and caches the result in
  `convoi_t::replenishment_lookahead_cache[]` by schedule, index and direction.
  `convoi_t::hat_gehalten()` invalidates the cache when the halt id differs from
  `convoi_t::last_stop_id`, `convoi_t::set_schedule()` and
  `convoi_t::recalc_metrics()` invalidate it on a schedule or consist change, and
  `convoi_t::reset()` and `convoi_t::init()` initialize it. A convoy worker thread
  bypasses the cache and computes the Route distance directly.
- `gui/schedule_gui.cc` enables the `force_range_stop` control only when the halt
  has a matching facility or the entry already carries the flag, so a stale flag
  can be cleared after the facility is removed. Setting either flag clears the
  other.
- `gui_schedule_entry_t::set_range_stop_marker()` shows
  `skinverwaltung_t::refuel` image id 0 for an automatic stop and image id 1 for
  a forced stop. `schedule_gui_stats_t::update_range_stop_markers()` computes the
  automatic markers from the Expanded Sequence on each draw, using
  `schedule_t::is_replenishment_point()` and
  `schedule_t::find_next_replenishment_point()`. A Consist-bound view starts at
  the Consist's current schedule position and direction and uses
  `convoi_t::get_min_remaining_range()`; a line-bound view starts at entry 0 with
  `simline_t::get_min_range()`. `schedule_gui_t::update_range_stop_note()` reports
  "No consist assigned" for a line with no convoys and "(advisory)" when the
  line's convoys have different minimum ranges.
- `convoi_t::check_schedule_replenishment_range()` and
  `schedule_t::check_replenishment_range()` compare every replenishment-point gap
  in the Expanded Sequence with the full range. `simtool.cc` calls the convoy
  member for a convoy schedule change, a line assignment and a line schedule
  change, with `convoi_t::get_min_range()` or `simline_t::get_min_range()`. The
  convoy member measures each leg with `convoi_t::get_route_leg_metres()`. A line
  with no assigned convoy passes a zero range and warns that the check will run
  when a convoy is assigned.
- `vehicle_t::reset_replenishment()` resets every mode's distance counter and recharge
  fraction; the convoy owns the dwell and state. Loose-stock replenishment queries
  the halt with the loose vehicle's `vehicle_desc_t::get_traction_type()` mask.
- `convoi_t::needs_replenishment_at()` applies the selection rule to a schedule
  visit: a forced stop replenishes unless every ranged vehicle is already
  replenished; otherwise a replenishment point is taken when the distance from
  the convoy's current position, through that visit, to the next replenishment
  point exceeds the limiting remaining range. The distance from the visit to the
  next replenishment point comes from
  `convoi_t::find_next_replenishment_distance_cached()`.
  `convoi_t::needs_replenishment_here()` supplies the distance from
  `front()->get_pos()` to the current schedule entry.
  `convoi_t::get_limiting_replenishment_time()` supplies the dwell and
  `convoi_t::all_ranged_vehicles_replenished()` supports the forced rule.
  `convoi_t::get_next_leg_metres()` returns the Route distance from the current
  visit to the next replenishment point; `convoi_t::get_depot_to_entry_metres()`
  measures the depot-to-entry leg with `convoi_t::get_route_leg_metres()` and
  falls back to the Schedule polyline.
- `convoi_t::laden()` starts `REPLENISHING` and raises `wait_lock` to the limiting
  replenishment time. `convoi_t::check_departure()` uses the later of
  `current_loading_time` and the replenishment time as the departure deadline.
  When the dwell expires, `convoi_t::step()` calls
  `convoi_t::complete_replenishment()`, which resets the counters, and returns the
  convoy to `LOADING`.
- `convoi_t::advance_schedule()` does not skip a conditional halt or a
  conditional depot entry when `needs_replenishment_here()` is true, and never
  skips a forced range stop. `convoi_t::update_conditional_depot_state()` takes
  a conditional depot visit at the last halt before the depot when
  `needs_replenishment_at()` is true; `convoi_t::find_next_depot_visit()`
  supplies the depot index, direction and Route distance for that check and
  for `convoi_t::is_last_halt_before_depot()`. `convoi_t::turn_at_skipped_depot()`
  applies the same range test to a conditional depot ahead of a mirrored
  schedule and also measures its distance with `convoi_t::get_route_leg_metres()`.
  The through-journey boundary test in
  `path_explorer_t::compartment_t::through_predicate_allows()` and
  `path_explorer_t::compartment_t::collect_downstream_stops()` excludes
  `force_range_stop`.
- `replace_data_t::on_replenish` is implemented. The halt trigger is in the
  `REPLENISHING` branch of `convoi_t::step()`; `depot_t::convoi_arrived()`
  handles a depot replenishment point and gives the Consist a recipe marked
  automatic; `convoi_t::replace_now()` preserves `reverse_schedule`.
- A maintenance or overhaul visit lasts at least
  `vehicle_t::get_replenishment_duration()`. `depot_t::convoi_arrived()` stores
  the maximum of that duration and `vehicle_t::get_maintenance_duration()` or
  `vehicle_t::get_overhaul_duration()` in `vehicle_t::depot_job_duration`.
- A storage visit records its arrival in `convoi_t::arrival_time` when
  `convoi_t::enter_depot()` receives `schedule_entry_t::store`; every other
  depot visit clears it to `WAIT_INFINITE`. While the Convoy is in
  `convoi_t::INITIAL`, `convoi_t::step()` calls
  `convoi_t::complete_stored_replenishment()`, which resets
  `km_since_last_replenish` for every ranged vehicle once the visit has lasted
  at least the limiting replenishment time.
  `convoi_t::get_stored_replenishment_remaining()` supplies the remaining
  ticks. `convoi_t::start()` returns false while that value is positive, and
  `depot_t::start_convoi()` checks the value before it clears a withdrawal,
  advances the schedule or removes the Convoy from the depot lists. A local
  start attempt before completion opens a window naming the remaining time and
  remaining range.
  Loading a save sets `convoi_t::arrival_time` to the load time, so a storage
  timer restarts after a reload; this delays rather than shortens the wait.
- An ordinary scheduled depot entry has neither `store` nor
  `maintain_or_overhaul`. `convoi_t::enter_depot()` calls
  `convoi_t::complete_replenishment()` for such a visit when
  `convoi_t::needs_replenishment_here()` is true. This is the runtime
  counterpart of `schedule_t::is_replenishment_point()` counting every depot
  entry, and it has no separate dwell.
- A vehicle moved to the Depot Vehicle Pool without a maintenance job records
  its replenishment completion in `vehicle_t::depot_release_time`.
  `depot_t::try_assemble_convoy()` and `depot_t::try_assemble_depot_orders()`
  leave such a vehicle out of the available pool until that time.
- The depot consist specification in `gui/components/gui_convoy_assembler.cc`
  shows the current remaining range, the limiting replenishment time and, for a
  stored Consist, the time remaining before its range is restored.
  `depot_stock_frame_t` shows a loose vehicle with a future
  `depot_release_time` as "Replenishing range".

### Simplified maintenance runtime

- `schedule_t::is_replenishment_point()` returns true for every halt and false
  for every depot while `settings_t::get_simplified_maintenance()` is true.
- `convoi_t::hat_gehalten()` calls `convoi_t::complete_replenishment()` once on
  the first arrival at each halt when the consist has a limited range.
- `convoi_t::laden()` skips the `REPLENISHING` transition in this mode.
- `convoi_t::start()` resets the range counters of a stored consist on departure
  and the existing departure refuel loads the next leg; there is no storage
  wait.
- `depot_t::queue_pool_vehicle_maintenance()` leaves
  `vehicle_t::depot_release_time` clear for a pool vehicle, so the vehicle is
  available immediately.
- `depot_t::convoi_arrived()` treats `replace_data_t::on_replenish` as
  unavailable.
- The depot specification and the consist details specification grey the
  replenishment-time row and its header. The schedule window hides the
  automatic and forced range-stop markers and disables the forced range stop
  control; a forced flag already stored on a schedule remains clearable. The
  minimum-range label explains that range limits the distance between
  consecutive stops.

### Verification

The active suite checks the `force_range_stop` field, the `OUT_OF_RANGE` and
`REPLENISHING` constants, and the schedule commit guard
(`test_schedule_replenishment_range_guard`), including the acceptance of a
conditional depot entry as a replenishment point. It also runs
`test_schedule_simplified_maintenance_replenishment`, which checks that a
no-depot schedule with two halts is accepted when every halt-to-halt leg is
within range and refused when a leg exceeds it
[EXECUTION-VERIFIED:2026-12-18, 93 of 93 tests, Profile x64]. The pending-runtime
fixture (`tests/pending-runtime/replenishment-cases/`) covers automatic
selection, the dwell and counter reset, the no-replenishment path, the
conditional-skip interaction, forced stops and the `simplified` case, which
checks implicit halt replenishment without `REPLENISHING` or a depot visit
[EXECUTION-VERIFIED:2026-12-13, `simplified` case PASS]; details:
[replenishment test doc](../scripting-and-tests/replenishment.md). It does not
cover mixed-range consists, facility failure, out-of-range recovery, depot
replenishment timing and refused early starts, replacement, the simplified-mode
storage departure and Depot Vehicle Pool release timing, save/reload or
two-process determinism. The conditional depot replenishment decision, and the
automatic and forced schedule markers, have no runtime test.

## Remaining implementation

1. Add behavioural tests for mixed-range consists, facility failure,
   re-combination, depot timing, the conditional depot replenishment decision,
   replacement (including replacement on replenishment), the simplified-mode
   storage departure and Depot Vehicle Pool release timing, save/reload and
   two-process determinism.

## Open questions

- Does the automatic range-stop calculation follow a schedule that sets
  `schedule_entry_t::reverse` at an intermediate stop? The marker walk and
  `schedule_t::find_next_replenishment_point()` use `schedule_t::increment_index()`
  with the current direction, which does not inspect the per-entry `reverse` flag.
  A schedule that reverses at an intermediate stop may therefore be measured along
  the wrong sequence. No test covers such a schedule.
- What does `convoi_t::home_depot` represent in real operations, and should it be
  a player-set allocation rather than a coordinate set on depot construction,
  storage and re-formation? The field is used by replacement, `convoi_t::go_to_depot()`,
  aircraft recovery, the schedule GUI, convoy sorting and scripts. It changes
  when a convoy is stored at another depot, so it is not a stable allocation.
  Deciding whether it should be per convoy or per vehicle, and how it relates to
  the next depot on the schedule, needs a separate analysis.
- Does a conditional depot entry remain a valid replenishment point when
  `simline_t::has_depot_maintenance_slot()` refuses the visit or an overhaul is
  unaffordable? The schedule commit check counts the entry as a replenishment
  point, while `convoi_t::advance_schedule()` can skip it for either reason. No
  test covers the interaction.
