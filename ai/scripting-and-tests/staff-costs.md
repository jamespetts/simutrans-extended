---
status: draft
verified: ex-15 @ 303c3ec325 plus working-tree building staff costs, 2026-11-29
---
# Building staff cost test

**Covers:** `tests/staff-costs/`, `scripts/run-staff-cost-test.ps1`, and the
scenario-only `player.get_current_staff_cost()` hook in `script/api/api_player.cc`.

## Purpose

The test proves the building-staff descriptor tail, the Squirrel descriptor
getter, and the player's building-staff accumulator lifecycle. It does not test
vehicle salaries.

## Fixture

`tests/staff-costs/building.dat` declares a one-tile attraction and
`building-multi.dat` a 2x2 attraction, both with `staff[0]=2` and
`staff_hundredths[1]=50`. The runner generates a 128x128 opaque image, compiles
both buildings into `ai-staff-cost-test.pak` with `Makeobj-Extended.exe`, and
stages the pak and `scenario.nut` into `simutrans/pak128.Britain-Ex` for the
run. The staged files are removed afterwards.

## Assertions

- `building_desc_x("AI-Staff-Cost-Test").get_staff_hundredths(0)` is 200.
- `get_staff_hundredths(1)` is 50 and an absent type returns 0.
- `player_x(1).get_current_staff_cost()` is zero before construction.
- `tool_build_house` builds the one-tile fixture; the owner's current staff cost
  becomes positive.
- `tool_remover` removes it; the current staff cost returns to zero.
- The 2x2 fixture produces the same staff cost as the one-tile fixture, proving
  that the descriptor count is charged once per building rather than per tile.
  Removal returns the cost to zero again.

## Running

From the repository root:

```
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run-staff-cost-test.ps1
```

The runner needs a Debug or Profile build and `simutrans\Makeobj-Extended.exe`.
It prints `STAFF-COST built monthly cost=...` and exits with `PASS: building
staff cost test` only after `STAFF-COST PASS`.
