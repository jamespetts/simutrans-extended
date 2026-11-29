---
status: draft
verified: ex-15 @ d06ca65d09 plus working tree, 2026-11-29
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
- **Range** is the maximum distance a vehicle can travel before it must be
  replenished, expressed by `vehicle_desc_t::get_range()` in kilometres.
- **Remaining range** is `vehicle_desc_t::get_range()` minus
  `vehicle_t::km_since_last_replenish`.
- **Limiting remaining range** is the smallest remaining range among the
  convoy's vehicles with a non-zero range.
- **Limiting replenishment time** is the longest
  `vehicle_desc_t::get_replenishment_seconds()` among the convoy's vehicles with a
  non-zero range.
- **Replenishment** is refuelling or otherwise restoring the vehicle's range. Its
  duration is `vehicle_desc_t::get_replenishment_seconds()`.
- **Replenishment point** is an unconditional depot entry or a halt with a
  matching replenishment facility. A conditional depot entry is not a
  replenishment point because it may be skipped.
- **Replenishment facility** is a halt containing a building whose descriptor has
  `building_desc_t::replenish_enable()` and whose
  `building_desc_t::get_finance_waytype()` equals the convoy's waytype.
- **Automatic range stop** is a replenishment point selected because the convoy
  cannot reach the next replenishment point within its limiting remaining range.
- **Forced range stop** is a halt marked `schedule_entry_t::force_range_stop`,
  requiring replenishment there whether or not the automatic calculation selects
  it.
- **Schedule polyline** is the sum of `shortest_distance()` for each consecutive
  pair of schedule entries in the Expanded Sequence, converted with
  `settings_t::get_meters_per_tile()`.
- **Expanded Sequence** is the schedule visits with the return leg listed
  separately; the compact schedule stores each stop once. The definition is in
  the Terms section of [depot-maintenance](depot-maintenance.md#terms).

## Settled design

### Range, selection and dwell

- Range is static and comes from the vehicle descriptor. Deriving it from
  simulated fuel consumption is rejected by design
  [FORUM:https://forum.simutrans.com/index.php/topic,14991.msg193647.html].
- At a replenishment point, the convoy computes the schedule-polyline distance to
  the next replenishment point. If that distance is greater than the limiting
  remaining range, it replenishes. Otherwise it passes the point without
  replenishing, to avoid unnecessary dwell.
- A forced range stop always causes the convoy to replenish when its halt has a
  matching facility. It does not depend on the distance rule.
- Replenishment applies to every vehicle with a non-zero range. The dwell is the
  longest `replenishment_seconds()` among those vehicles, and every one of their
  `km_since_last_replenish` counters resets. A vehicle with zero range neither
  replenishes nor contributes to the dwell.
- The selection is not cached. It is recomputed at each halt, after loading and
  unloading, and after a consist change, so a newly coupled short-range vehicle
  is taken into account before departure.
- Replenishment overlaps loading and unloading. Its duration extends the minimum
  stop dwell rather than cancelling ordinary loading
  [FORUM:https://forum.simutrans.com/index.php/topic,16980.msg161553.html].
- A depot is a replenishment point for maintenance, overhaul and storage visits,
  subject to the minimum stay in Depot replenishment below.

### Facilities and failure

- The facility query is waytype-matched. `haltestelle_t::can_replenish(waytype_t)`
  walks the halt tiles and returns true for a building with
  `replenish_enable()` whose `get_finance_waytype()` equals the convoy's waytype.
  A building with `ignore_wt` does not match.
- The schedule editor refuses to set `force_range_stop` on a halt without a
  matching facility. If the flag is already set, the control remains enabled so
  the player can clear it after a facility is removed.
- A halt entry cannot be both a forced range stop and conditionally skipped.
  `schedule_entry_t::conditional_skip` is the flag that skips a halt entry when
  the convoy has nothing to do there. The schedule editor prevents the
  combination. If a schedule contains both flags anyway, `force_range_stop` takes
  precedence and the entry is not skipped.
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
  smallest limiting full range among the convoys that serve it. Conditional depot
  entries are not guaranteed replenishment points and are not counted.
- The check uses the full range, because the schedule is a plan and the convoy
  replenishes at each replenishment point.
- The check runs when a line or convoy schedule is committed, when a convoy is
  assigned to a line, when a convoy's vehicles change, on replacement, and on
  depot assembly.
- A line schedule with no assigned convoy is allowed with a warning that the
  range check will run when a convoy is assigned. The check is enforced at the
  assignment.
- A consist order is validated before it is committed. The resulting convoy must
  be able to reach the next replenishment point. At a stop with a matching
  facility or at a depot, the comparison uses the full range; at a stop without
  one, it uses the remaining range. A refused order leaves every vehicle where it
  was and emits a `message_t::warnings` message.

### Depot replenishment

- A maintenance or overhaul visit lasts at least the vehicle's replenishment
  time. `vehicle_t::depot_job_duration` is the maximum of the existing duration
  and `vehicle_desc_t::get_replenishment_seconds()` converted with
  `karte_t::get_seconds_to_ticks()` for vehicles with a non-zero range. The
  existing `vehicle_t::maintain()` and `vehicle_t::overhaul()` resets remain valid
  because the queue prevents departure until the job completes.
- A storage visit uses `convoi_t::arrival_time` as the depot arrival time. On
  `convoi_t::start()`, the convoy resets `km_since_last_replenish` for every
  ranged vehicle if the visit lasted at least the limiting replenishment time. An
  early start leaves the counters unchanged and emits a `message_t::warnings`
  message naming the remaining range.
- `convoi_t::rdwr()` sets `arrival_time` to the load time when loading, so a
  storage replenishment timer restarts after a reload. This delays rather than
  shortens the wait and is accepted to avoid a new saved field.
- A vehicle moved to the Depot Vehicle Pool without a maintenance job uses the
  existing `vehicle_t::depot_release_time` to record its replenishment completion
  time, so an assembled convoy can tell whether it has been in the depot long
  enough.
- The depot window shows the remaining replenishment time and the range the
  convoy would have if started immediately.

### Replacement on replenishment

- `replace_data_t::on_replenish` defers the vehicle exchange to a depot. At the
  first replenishment after the order is set, the convoy calls
  `convoi_t::set_depot_when_empty(true)` and `convoi_t::set_no_load(true)`. It
  continues to unload, then goes to the next depot on its schedule.
  `replace_data_t::get_use_home_depot()` forces the home depot; otherwise the
  existing `convoi_t::go_to_depot()` search falls back to the nearest suitable
  depot and then `home_depot`.
- `convoi_t::replace_now()` uses the depot the convoy is in, not `home_depot`.
  The completion message uses that depot.
- `depot_t::convoi_arrived()` handles `on_replenish` without requiring the
  `maintain_or_overhaul` visit flag. `convoi_t::step()` in `INITIAL` handles a
  convoy that is already in a depot when the order is set.
- `gui/replace_frame.cc` exposes `on_replenish`.
- `convoi_t::replace_now()` must preserve `reverse_schedule` across
  `convoi_t::reset()`, which currently clears it.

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
- The lookahead distance is the schedule polyline. The consumed range remains the
  actual driven distance: `convoi_t::increment_odometer()` and
  `vehicle_t::step_km()` count what the convoy actually drives.

## Current implementation

### Range values and the out-of-range guard

- `convoi_t::calc_min_range()` sets `convoi_t::min_range` to the smallest non-zero
  descriptor range among the convoy's vehicles. A convoy of only zero-range
  vehicles has `min_range` zero and no range restriction.
- `convoi_t::prepare_for_routing()` skips waypoints to find the next halt or
  depot, adds the straight-line distance from the last stop to the current
  position, and compares that distance with `min_range`. Exceeding the range sets
  `convoi_t::OUT_OF_RANGE` and reports a vehicle problem.
- That guard is not the automatic range-stop system. It does not read
  `km_since_last_replenish`, does not use the Expanded Sequence, and compares the
  full descriptor range with distance.
- `vehicle_t::step_km()` increments `km_since_last_replenish` with the other
  distance counters. No range-selection code reads it yet.

### Schedule authoring, facilities and runtime

- `force_range_stop` is stored in `schedule_entry_t`, serialised in the schedule,
  editable in `gui/schedule_gui.cc`, and exposed to scripts as
  `schedule_entry_x.force_range_stop`.
- `building_desc_t::FLAG_REPLENISH_ENABLE` and
  `building_desc_t::replenish_enable()` exist. No halt method queries the flag.
- `vehicle_t::replenish()` sets the convoy state to `REPLENISHING`, resets
  `km_since_last_replenish`, and sets `wait_lock` from the descriptor's
  replenishment time. It has no callers. The convoy information window displays a
  `REPLENISHING` status and the remaining wait.
- Calling `vehicle_t::replenish()` separately for several vehicles would overwrite
  `wait_lock` each time. The runtime needs one convoy dwell value derived from the
  applicable vehicles.
- The completion path is safe: when the replenishment dwell expires,
  `convoi_t::step()` sets the state to `LOADING` before calling `laden()`. If
  `laden()` starts another replenishment dwell, the step returns without falling
  through to `SELF_DESTRUCT`.
- The path explorer currently treats `force_range_stop` as a through-journey
  boundary in `through_predicate_allows()` and `collect_downstream_stops()`. This
  is a path-explorer boundary, not replenishment execution.
- `replace_data_t::on_replenish` has no trigger code. `convoi_t::replace_now()`
  uses `home_depot` and `convoi_t::reset()` clears `reverse_schedule`.
- No depot storage timer exists. `convoi_t::start()` does not reset
  `km_since_last_replenish`, and `vehicle_t::depot_job_duration` does not yet
  include the replenishment time.

### Verification

The active scripted test suite checks the `force_range_stop` field and the
`OUT_OF_RANGE` and `REPLENISHING` state constants. It does not exercise automatic
selection, forced-stop display, facility detection, replenishment dwell,
out-of-range recovery, depot replenishment timing, replacement on replenishment or
save/reload.

## Implementation plan

1. Add `haltestelle_t::can_replenish(waytype_t)`, a limiting-remaining-range
   helper, the schedule-polyline distance helper and a walk to the next
   replenishment point over the Expanded Sequence.
2. Add the schedule feasibility check and the editor guards: refuse
   `force_range_stop` without a matching facility, prevent `force_range_stop`
   together with `conditional_skip`, validate line and convoy schedules at commit,
   and validate at line assignment.
3. Add the consist-order validation for the one-sided receive, split-off portion,
   paired exchange and depot assembly.
4. Add automatic selection and the convoy-level replenishment dwell, and remove
   `force_range_stop` from the path-explorer through-journey predicate.
5. Add depot replenishment timing: extend `depot_job_duration`, reuse
   `convoi_t::arrival_time` for storage visits, and show the remaining time and
   early-start range in the depot window.
6. Add replacement on replenishment: expose `on_replenish`, make
   `convoi_t::replace_now()` use the current depot, and preserve
   `reverse_schedule`.
7. Add the automatic and forced schedule indications and the line advisory.
8. Add behavioural tests for selection, forced stops, mixed-range consists,
   facility failure, dwell, re-combination, depot timing, replacement,
   save/reload and two-process determinism.

## Open questions

- What does `convoi_t::home_depot` represent in real operations, and should it be
  a player-set allocation rather than a coordinate set on depot construction,
  storage and re-formation? The field is used by replacement, `convoi_t::go_to_depot()`,
  aircraft recovery, the schedule GUI, convoy sorting and scripts. It changes
  when a convoy is stored at another depot, so it is not a stable allocation.
  Deciding whether it should be per convoy or per vehicle, and how it relates to
  the next depot on the schedule, needs a separate analysis.
