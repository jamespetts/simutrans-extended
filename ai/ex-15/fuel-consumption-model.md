---
status: draft
verified: ex-15 @ 57e06b3232 plus the working tree
---
# Fuel consumption model: implementation note

**Covers:** the planned changes to `vehicle/vehicle.*`, `convoy.cc/h`, `simconvoi.*`,
`descriptor/vehicle_desc.*`, `descriptor/reader/vehicle_reader.cc`,
`descriptor/writer/vehicle_writer.cc`, and the depot and consist fuel-cost displays.

Parent: [ex-15](../ex-15.md). Related: [bimode-vehicles](bimode-vehicles.md),
[vehicles-and-convoys](../vehicles-and-convoys.md), [data-and-pak](../data-and-pak.md),
[sync-and-determinism](../sync-and-determinism.md),
[savegame-versioning](../savegame-versioning.md), and [performance](../performance.md).

**Status:** planned. The existing code remains authoritative until the implementation is reviewed
and enabled. The pakset calibration procedure is in
`PakBritain sources/New/ai/fuel/calibration-spec.md` in the sibling pakset workspace.

## 1. Purpose

The planned model separates the empirical ordinary-running coefficient from rated full-output fuel
flow. It retains the existing speed-based part-load approximation rather than integrating mechanical
work for Ordinary Running, so calibration remains compatible with sparse service evidence.

It uses one Reference Physical Speed for every Traction Mode, retains load and gradient sensitivity,
caps Ordinary Running at Rated Fuel Flow, retains fractional fuel between updates, and enables
regeneration only on vehicles that declare the capability.

## 2. Terms

- **Traction Mode** and **Active Traction Mode** have the definitions in
  [bimode-vehicles](bimode-vehicles.md#terms).
- **Reference Traction Mode** is the first declared Traction Mode of a vehicle whose `power` is
  greater than zero. It is fixed by the descriptor and does not follow the Active Traction Mode.
- **Reference Physical Speed** (`V_ref`) is the physical speed calculated from the current gross
  load, current gradient and current resistance, using every powered vehicle's Reference Traction
  Mode. It is a model parameter, not a vehicle speed limit.
- **Ordinary Running** is movement while the movement controller is holding a permitted speed below
  the physical limit. **Full Output** is movement while the controller is accelerating towards a
  higher permitted speed or is holding the physical limit.
- **Rated Fuel Flow** (`R`) is fuel per simulated hour at Full Output. Its unit follows the active
  mode: ml/hour for liquid fuel, g/hour for coal, or Wh/hour for electrical energy.
- **Regeneration Credit** is energy recovered by a capable electric or battery vehicle and retained
  for later traction consumption by that same vehicle and mode. It is an accounting credit, not a
  simulation of grid export or a dynamic fuel inventory.

## 3. Current code constraints

`vehicle_t::calc_fuel_consumption` calls `convoi_t::calc_max_physical_speed` with
`convoi_t::get_sum_weight()` and `convoi_t::get_current_friction()`, excluding freight and current
gradient. It also truncates integer intermediate results on movement updates.

`convoy_t::calc_move` calculates an effective target from the requested target, vehicle speed limit
and `adverse.max_speed`; the fuel function currently tests the requested target directly. The planned
Full Output test uses the effective target so that steady running at a way or vehicle limit is
Ordinary Running.

## 4. Planned charge formula

For each powered vehicle in the Active Traction Mode, define:

```text
H = fuel_per_km x calibration_speed       (ordinary-running coefficient)
R = resolved rated fuel flow              (fuel units/hour)
C = cut_off_speed                         (km/hour)
v = current speed                         (km/hour, v > 0)
```

The charge per kilometre is:

```text
Full Output:
    Q = R / v

Ordinary Running:
    A = min(R, (H / V_ref) x max(v, C))
    Q = A / v
```

`A` is the Ordinary Running fuel flow per simulated hour. Above the cutoff, and below the rated-flow
cap, the charge is `H / V_ref` per kilometre. Below the cutoff, the uncapped hourly flow is
`H x C / V_ref`. The `min` applies the Rated Fuel Flow cap before division by speed.

Properties:

- Full Output consumes `R` per simulated hour.
- Ordinary Running never exceeds `R` per simulated hour.
- The cutoff gives a minimum moving hourly flow when `C > 0`.
- Coasting and braking in Ordinary Running retain the ordinary charge.
- Zero speed produces no distance-based charge; standing fuel is outside this feature. If
  `V_ref <= 0`, the consist cannot start. If a positive-speed update nevertheless reaches the fuel
  function, use Full Output rather than dividing by zero.

The rated-flow cap is part of the model. Omitting it would allow an ordinary rate to exceed the
rated rate and could make entering Full Output reduce hourly consumption.

## 5. Reference Physical Speed

Calculate `V_ref` once per consist using the cubic equation in
`convoy_t::calc_max_physical_speed`, with these inputs:

- power and starting force from every powered vehicle's Reference Traction Mode, whether active or
  not;
- the minimum top speed of those Reference Traction Modes;
- `convoi_t::get_weight_summary()`, including freight and current gradient.

Refactor the cubic solution into a helper accepting continuous power and starting force. The active
and reference calculations share that helper. Add a separate `V_ref` cache keyed by the weight and
reference summaries; invalidate it with the existing vehicle, adverse and weight summaries. The
active and reference physical-speed caches are distinct.

For the first migration stage only, retain the existing empty-weight and nominal-friction inputs so
that single-mode charges can be compared directly. Switch to `get_weight_summary()` in a separately
reviewed stage with before-and-after operating-cost reports.

## 6. Full Output detection

Extract the effective-target calculation used by `convoy_t::calc_move` into a shared helper. The
helper applies the requested target, `adverse.max_speed` and the vehicle speed limit with consistent
internal-speed units.

A powered vehicle uses Full Output when either:

- current speed is below that effective target; or
- current speed is at or above the Active Traction Mode's physical limit for the current load.

Otherwise it uses Ordinary Running. Braking therefore uses Ordinary Running, and regenerative
braking is handled separately below.

The implementation must not add a second, different target-speed calculation in the fuel function.

## 7. Descriptor fields and defaults

All three new keys accept either one value, which applies to every Traction Mode, or one value per
mode in declaration order.

| Key | Unit and values | Omitted behaviour |
|---|---|---|
| `fuel_rated_per_hour` | Unsigned fuel units per simulated hour | Resolve `R` as `fuel_per_km x calibration_speed` for that mode. This is the legacy estimate, not a claim of a measured rating. |
| `regenerative_braking` | `0` or `1` | Default `0`: no regeneration. |
| `regenerative_braking_efficiency` | Integer percentage `0..100` of recoverable mechanical work returned as electrical energy | Default `0`. A mode with `regenerative_braking=1` must declare a value greater than zero. |

Rules:

- `fuel_rated_per_hour` is an optional override. General derivations from power, efficiency and
  specific fuel consumption belong in the pakset calibration tooling, not in duplicated hand-edited
  values without provenance.
- For a powered mode, `H` and resolved `R` are either both zero or both greater than zero. An
  unpowered mode has both zero.
- Regeneration is valid only for `electric` and `battery` Traction Types. A multi-mode vehicle can
  regenerate in one of those modes and not in another.
- The writer rejects an invalid value count, an efficiency above 100, regeneration on another
  Traction Type, or enabled regeneration with zero efficiency.

## 8. Pak format

Append a vehicle Extended object version after the current recharge-flag version. The writer emits
it when any key in section 7 is declared. Its tail carries a one-record table for a single-mode
descriptor or the declared multi-mode table, then the recharge flag and, per mode:

```text
uint32 fuel_rated_per_hour       (UINT32_MAX_VALUE means omitted)
uint8  regenerative_braking
uint8  regenerative_braking_efficiency
```

The reader maps an omitted rated flow to `H`. Earlier paks use `R = H` and zero regeneration. Reject
a truncated tail or later unknown version. Include every new value in
`vehicle_desc_t::calc_checksum`, increment `MAKEOBJ_VERSION`, and use the matching makeobj. Old
engines reject the new object version; the new engine reads old paks with the defaults above.

## 9. Fractional accounting and booking

Replace per-update truncation with deterministic integer arithmetic at a fixed sub-unit precision:

- use 64-bit intermediates for every product and division;
- retain a per-mode fractional remainder in milli-units of that mode's fuel;
- add the new exact milli-unit quantity to the previous remainder and carry only the part below one
  whole fuel unit into the next update;
- keep the existing whole-unit `fuel_used_this_trip` booking path and its fuel-price conversion;
- retain each mode's remainder across a mode switch, so a remainder in Wh is never converted into a
  remainder in ml or another mode's unit.

The current `fuel_used_this_trip` value remains serialised. The per-mode fractional remainders and
Regeneration Credits are new synced state and require a matching savegame revision, constructor
defaults, load defaults and save/load tests. Present the `EX_SAVE_MINOR` change for review before
editing `simversion.h` or the version-selection arrays.

All arithmetic must use integers or the existing deterministic `float32e8_t` physics type. Do not
introduce `float` or `double` into synced calculations.

## 10. Regenerative braking

Regeneration is a separate accounting stage after the distance-based gross charge has been
calculated.

For each movement-integration interval, the movement code computes the tractive energy balance from
current gross mass, initial and final speed, distance, gradient and resistance:

```text
delta_K = 0.5 x mass x (final_speed^2 - initial_speed^2)
delta_U = mass x g x sin(gradient) x distance
W_res   = (mass x g x rolling_coefficient + quadratic_coefficient x speed^2) x distance
W_tract = delta_K + delta_U + W_res
```

Use consistent SI units and the existing fixed-point physics types. The mass and gradient inputs come
from `weight_summary_t`; `weight_sin` supplies the aggregate mass-times-sine term. The rolling and
quadratic coefficients are `adverse.fr` and `adverse.cf`. Use the speed and distance already used by
each integration interval's resistance calculation. Do not net acceleration and braking across a
larger update. Resistance work is always an energy loss and never creates a credit.

When braking with `W_tract < 0`, `-W_tract` is recoverable mechanical work. For each capable vehicle,
cap recovered work at its effective power in the Active Traction Mode multiplied by the interval
duration, using the descriptor power and conversion of `convoi_t::get_power_summary`. Allocate the
capped recovery among capable active vehicles in proportion to that power. Apply
`regenerative_braking_efficiency` once to convert mechanical work to Wh at the vehicle's electrical
boundary.

For each capable vehicle and mode:

- add recovered energy to its Regeneration Credit;
- apply the credit to later gross traction consumption for that same vehicle and mode;
- do not apply the credit to another vehicle, another mode, or any future standing or auxiliary
  charge;
- never book a negative fuel quantity or a cash payment from the credit;
- preserve the credit over booking points and mode switches.

The credit is not connected to `range`, `km_since_last_replenish` or replenishment dwell. Those
systems retain their static-range design.

Regeneration can be implemented and reviewed after the two-rate charge and fractional accounting are
working. Until that stage, every descriptor keeps `regenerative_braking=0`.

## 11. Depot and consist displays

`gui_vehicle_spec_t` and `gui_convoy_spec_table_t` call a shared estimator using the potential
consist, current fuel prices and the planned formula. For each available Traction Mode, show:

```text
Ordinary Running, empty, level:        fuel cost per km
Ordinary Running, fully loaded, level: fuel cost per km
Full Output:                           fuel cost per hour
Regenerative braking:                  yes or no
```

The empty and loaded rows are display conditions, not historical calibration duties. They exclude
stop-start cycles and regeneration savings. For a vehicle not yet assigned to a consist, show its
ordinary coefficient and Rated Fuel Flow as consist-dependent values. A running consist's information
window shows realised fuel cost per kilometre from accounting history where available.

All new user-facing strings go through `translator::translate` exactly once.

## 12. Implementation stages

1. Add descriptor defaults and pak reading/writing, with no pakset overrides enabled.
2. Add the shared Reference Physical Speed and rated-flow cap. Use the legacy weight inputs for the
   first comparison build.
3. Add fractional accounting and the effective-target correction.
4. Add the depot and consist estimates.
5. Validate the charge-preserving migration and publish per-class before-and-after reports.
6. Switch `V_ref` to current gross load and gradient as a separately reviewed behaviour change.
7. Add regenerative-braking fields and Regeneration Credit after the energy-balance tests pass.
8. Enable reviewed pakset overrides and calibration changes.

## 13. Acceptance tests

The implementation must demonstrate:

- old paks load with `R = H` and zero regeneration; new paks round-trip every per-mode value and
  reject malformed tails and invalid values;
- migration reproduces the previous continuous charge for representative single-mode objects in
  every sector;
- Ordinary Running never exceeds Rated Fuel Flow, including a nonzero cutoff below `V_ref` and
  during overload;
- comparable modes imply the same mechanical work at equal speed, gross load and gradient while
  below their rated-flow caps; a cap transition is detected and reported;
- mixed-traffic cases respond to current gross load and gradient without service-specific
  calibration; coasting and non-regenerative braking retain the ordinary charge;
- regeneration is off by default, capability-specific, bounded by recoverable work and power,
  conserved across booking and mode switches, and never produces a negative booking;
- update subdivision, frame rate and tile scale preserve totals within the documented milli-unit
  rounding; save/load and network joins preserve remainders and credits exactly;
- identical server and client runs remain in sync, depot estimates equal the shared estimator, and
  the performance suite shows no material regression in fuel or consist physics.

The existing `New/ai/fuel/rail_audit.py` journey harness is not an oracle for these tests. An
acceptance harness must use the actual movement and fuel code paths, including `gear`, the uncapped
physical-speed calculation and replacement rather than addition of the Full Output charge.

## Performance hotspots

`convoi_t::sync_step`, `convoy_t::calc_move` and `vehicle_t::calc_fuel_consumption` are measured hot
paths. Cache `V_ref` at consist level, reuse movement summaries and measure the additional
reference-speed solve and regeneration balance on large games.

## Open questions

Standing or auxiliary hourly charges require separate evidence. Historical residual and vehicle-choice sensitivity bands are pakset calibration decisions, not engine defaults.
