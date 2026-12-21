---
status: draft
verified: ex-15 @ 8c4b31b656, 2026-12-21 (replenishing station and vehicle selection; simplified-maintenance mode set explicitly; six-case replenishment group)
---
# Replenishment scripting and tests

**Covers:** `tests/pending-runtime/replenishment-harness.nut`,
`tests/pending-runtime/replenishment-cases/`, `scripts/run-pending-runtime-tests.sh`,
`tests/tests/test_schedule.nut` (`test_schedule_replenishment_range_guard`,
`test_schedule_simplified_maintenance_replenishment`),
`script/api/api_convoy.cc`, `script/api/api_obj_desc.cc`, `script/api/api_halt.cc`
and `simutrans/script/script_base.nut` (`vehicle_slot_x`). Parent:
[scripting-and-tests](../scripting-and-tests.md). Feature and runtime:
[ex-15/range-stops-replenishment](../ex-15/range-stops-replenishment.md).

## Terms

The vocabulary used here is defined in the Terms section of
[ex-15/range-stops-replenishment](../ex-15/range-stops-replenishment.md#terms):
**Convoy**, **Range**, **Remaining range**, **Limiting remaining range**,
**Limiting replenishment time**, **Replenishment**, **Conditional depot entry**,
**Replenishment point**, **Replenishment facility**, **Automatic range stop**,
**Forced range stop**, **Schedule polyline** and **Expanded Sequence**.

A **runtime case** is one scenario directory under
`tests/pending-runtime/replenishment-cases/`. The shared harness builds the
fixture, observes the running simulation once per sync step through
`is_scenario_completed()` and prints `RUNTIME CASE <case> PASS` or
`RUNTIME CASE <case> FAIL: <assertion>`.

## Scope

The active Squirrel suite (`tests/all_tests.nut`) contains two replenishment
tests in `tests/tests/test_schedule.nut`. `test_schedule_replenishment_range_guard`
asserts that a schedule with no replenishment point is refused for a non-zero
range and accepted for a zero range, and that a conditional depot entry is
accepted as a replenishment point for a range that covers the depot-to-depot
loop. `test_schedule_simplified_maintenance_replenishment` enables simplified
maintenance and asserts that a schedule with two halts and no depot is refused
when a halt-to-halt leg exceeds the range and accepted when every leg is within
range. Neither test runs a convoy. The suite clears the simplified mode before
each run because the fixture save predates Extended 15 and loading it forces the
mode on.

The runtime behaviour needs a moving convoy, so it lives in the separate
pending-runtime fixture. That fixture is not part of the active suite and no CI
job runs it. Each case runs in its own game process, so cases cannot contaminate
one another.

## Fixture

`replenishment-harness.nut` builds a short road line from the depot at (1, 2)
to the terminal stop at (10, 2). The stop uses the first station building in
`building_desc_x.get_building_list(building_desc_x.station)` whose waytype is
road and whose descriptor has `replenish_enable()` set. The shipped pakset's
road station building with this flag is the StagingInn, whose timeline ends in
1844; because the fixture year is 1930, the harness builds it with the generic
`command_x(tool_build_station).work()` call, which has no date filter. The
convoy has one powered road vehicle whose descriptor reports
a non-zero `get_range()` and whose `vehicle_desc_x.get_traction_types()` mask
intersects the stop building's `building_desc_x.replenish_types()` mask. The
schedule is the stop followed by the depot entry with `reverse = 1`; the depot
entry is the next replenishment point after the stop.

The case sets the vehicle's distance since the last replenishment through the
scenario-only `convoy_x.set_replenishment_distance_for_testing(index, km)` hook.
Setting that distance equal to the descriptor range leaves zero remaining range,
so the convoy must replenish at the stop. Setting it to zero leaves the full
range, so the automatic distance rule passes the stop without replenishing.

The harness uses `convoy_x.get_pos()` for the stop arrival, `convoy_x.get_state()`
for `REPLENISHING`, `convoy_x.get_service_wait_ticks()` for the dwell and
`convoy_x.get_min_remaining_range()` for the counter reset. It does not use the
`vehicle_slot_x` snapshot.

The fixture save predates Extended 15, so loading it enables simplified
maintenance. The harness therefore sets `settings_t::simplified_maintenance`
explicitly in every case through `set_simplified_maintenance_for_testing()`:
on for `simplified` and off for the other five cases.

The `simplified` case uses the same depot and terminal stop at (10, 2). It
commits a schedule with one halt and a waypoint and no depot, and starts the
convoy with half its range. At the halt,
`convoi_t::hat_gehalten()` must restore the full range without entering
`REPLENISHING` or a depot state. The over-range halt-leg refusal is covered by
the active `test_schedule_simplified_maintenance_replenishment` test, not by
this runtime case.

## Cases

An **ordinary stop** is a stop entry without `conditional_skip` or
`force_range_stop`. A **conditionally skipped stop** is a stop entry with
`schedule_entry_t::conditional_skip` set.

| Case | Setup | Assertion |
|---|---|---|
| `auto-needs` | zero remaining range, ordinary stop | The convoy enters `REPLENISHING`, reports a positive dwell that does not increase, leaves with its full range restored, and departs. |
| `auto-pass` | full range, ordinary stop | The convoy stops and leaves without entering `REPLENISHING`. |
| `conditional-needs` | zero remaining range, conditionally skipped stop, empty convoy | The convoy does not skip the stop; it enters `REPLENISHING` and restores its range. |
| `conditional-pass` | full range, conditionally skipped stop, empty convoy | The convoy skips the stop and advances its schedule cursor to the depot entry without entering `REPLENISHING`. |
| `forced` | full range, `force_range_stop` set | The convoy enters `REPLENISHING` and restores its range despite the automatic distance rule. |
| `simplified` | simplified maintenance on; one halt; no depot; half range | The convoy reaches the halt, restores its full range, and never enters `REPLENISHING` or a depot state. |

## Running

The runtime group needs a debug or Profile build and a pakset containing a road
station building with `replenish_enable` (the shipped `pak128.Britain-Ex`
StagingInn has the flag). From the repository root in Git Bash:

```
PENDING_RUNTIME_BINARY=./Simutrans-Extended-Profile.exe \
PENDING_RUNTIME_OBJECTS=pak128.Britain-Ex \
PENDING_RUNTIME_GROUPS=replenishment \
PENDING_RUNTIME_JOBS=1 \
scripts/run-pending-runtime-tests.sh
```

`PENDING_RUNTIME_CASES` selects individual cases. The runner stages each case
under the pakset's `scenario/pending-runtime-<case>/` directory and removes it
after the run. On Windows, `stop_game()` calls `taskkill.exe` so that the game
window closes when the case ends; a POSIX `kill` alone does not close it.

## Verification

The active suite passes 93 of 93 tests with the Debug x64 build on 2026-12-21.
All six pending-runtime replenishment cases pass with the same build.
[EXECUTION-VERIFIED:2026-12-21, Debug x64, replenishment group]

## Not covered

The fixture does not cover mixed-range consists, per-mode counters, the
electrified-way recharge of battery and fuel cell modes, facility failure,
out-of-range recovery, a plain scheduled depot visit, depot replenishment
timing, the conditional depot replenishment decision, replacement on
replenishment, the simplified-mode storage departure and Depot Vehicle Pool
release timing, save/reload or two-process determinism. Depot storage
replenishment timing, the plain scheduled depot visit and the conditional depot
replenishment decision are implemented but have no runtime case; replacement on
replenishment is implemented but has no runtime case.
The remaining implementation work is listed in
[ex-15/range-stops-replenishment](../ex-15/range-stops-replenishment.md#implementation-plan).
