---
status: draft
verified: none
---
# Coupling and crew test

**Covers:** `tests/coupling-and-crew/`, `scripts/run-coupling-and-crew-test.ps1`, the
vehicle crew and coupling getters in `script/api/api_obj_desc.cc`, the convoy crew
and salary getters and test hooks in `script/api/api_convoy.cc`, and the scenario-only
`player_x.get_vehicle_staff_cost_for_testing()` hook in `script/api/api_player.cc`.

The terms coupling face, coupling category and per-consist staff type are defined in
[coupling-and-crew](../ex-15/coupling-and-crew.md#terms); active service is defined in
[coupling-and-crew](../ex-15/coupling-and-crew.md#charging).

## Purpose

The test proves the vehicle descriptor coupling-constraint and per-consist staff
tails through makeobj and the vehicle reader, the coupling pairing rule, the
per-consist crew rule and the salary rule that charges wages only in active
service.

## Fixture

`tests/coupling-and-crew/` contains synthetic rail vehicles named `AI-CrewTest-*`.
`loco.dat`, `coach.dat`, `coach2.dat`, `senior.dat`, `wagon.dat`, `aircoach.dat`,
`turnable.dat`, `doubleloco.dat`, `distinctloco.dat` and `pipe.dat` declare
the `coupling_constraint_provides`, `coupling_constraint_requires`,
`coupling_constraint_requires_any` and `consist_staff` keys, together with the
`drivers`, `staff_hundredths`, `multiple_working_type` and partner-list fields.
The runner generates the eight 128x128 direction images per vehicle, compiles all
`.dat` files into `ai-coupling-and-crew-test.pak` with a makeobj build that
understands Extended vehicle version 23, stages the pak and `scenario.nut`
into `simutrans/pak128.Britain-Ex` with `tests/empty-16x16.sve`, and removes the
staged files afterwards. The scenario builds a rail way and depot on the empty
map and creates consists through `depot_x.append_vehicle`.

## Assertions

- Every synthetic vehicle descriptor loads and its drivers, per-vehicle staff,
  per-consist staff, total per-consist staff, `vehicle_desc_t::multiple_working_type`
  and six coupling masks read back with the declared values. Both synthetic vehicles
  load at Extended vehicle version 23 with 32-bit masks; `vehicle_reader_t` also accepts
  the 16-bit masks of versions 21 and 22.
- The pairing rule: `AI-CrewTest-Coach` accepts `AI-CrewTest-Pipe`, which provides
  category 2 out of the coach's requires-one-of set `{2,3}`; `AI-CrewTest-Wagon`
  provides neither category and is refused; `AI-CrewTest-AirCoach` requires both
  categories `{0,3}` and refuses the pipe; the partner list of
  `AI-CrewTest-Turnable` decides its faces; a turned-round `AI-CrewTest-Turnable`
  presents the opposite face at each end.
- The crew rule: a consist with `AI-CrewTest-Loco`, `AI-CrewTest-Coach`,
  `AI-CrewTest-Coach2` and `AI-CrewTest-Senior` needs one driver, one locomotive
  fireman and the largest declared per-consist number (two), not the sum; a
  one-driver `AI-CrewTest-Loco` ahead of a two-driver `AI-CrewTest-DoubleLoco` of
  the same multiple-working type needs one driver, and the reverse order needs two,
  because the leading vehicle of the type supplies the driver group; distinct
  multiple-working types count separately; the per-vehicle cells add up to each
  consist total; and assembling consists in the depot books no wages.
- The salary rule: `convoi_t::backdate_salary_point_for_testing()` moves
  `convoi_t::last_salary_point_ticks` back by a long interval; booking the period
  then books no wages in `INITIAL`, `EDIT_SCHEDULE`, `LAYOVER`, `MAINTENANCE` or
  `OVERHAUL`; active service books a positive amount; a shorter active interval is
  charged in proportion to its ticks; leaving active service settles the accrued
  service time; returning to service discards the non-service interval; and
  changing the vehicle set in the depot books no non-service time.

## Running

From the repository root:

```
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run-coupling-and-crew-test.ps1
```

By default the runner uses `simutrans\Simutrans-Extended-debug.exe`,
`simutrans\Makeobj-Extended.exe` and the pakset `simutrans\pak128.Britain-Ex`.
`-Exe` and `-Makeobj` select other executables, including a Profile build;
`-DataDir` gives the directory that holds the pakset when the executable is not
inside `simutrans`. The makeobj build must understand Extended vehicle version
23. The runner prints `CREW-TEST PASS` through the scenario and exits with
`PASS: coupling and crew test` only after that marker.
