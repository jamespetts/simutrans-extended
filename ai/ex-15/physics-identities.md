---
status: draft
verified: engine ex-15 @ 39db47c223 plus the working tree
---
# Physics identities

**Covers**: the invariant that each physical quantity has exactly one definition, the identity harness
that checks it on a scenario matrix, and the one force that the movement and the charge share. The
harness is implemented in `physics_probe.cc`. The project-wide rule that this note implements for
physics is [single-source-of-truth](single-source-of-truth.md). The charge is specified in
[charge-method](charge-method.md) and [fuel-consumption-model](fuel-consumption-model.md).

A **consist** is the set of coupled vehicles the engine drives as one unit; the code uses the historic
name convoy (`convoi_t`, `convoy_t`, `simconvoi.cc`). A **waytype** is the kind of way a vehicle runs
on, the values of `waytype_t`.

## 1. The failure this prevents

The failure this prevents is a fuel charge that computes its own resistance force, mass and drag in
parallel with the movement code. The two can disagree, and the fuel can match a measured burn while
the vehicle does not experience the resistance it is paying for. That is what the pre-package charge
did, and the same boundary failure produced `air_resistance` against `fuel_air_resistance`, `weight`
against `fuel_ref_weight`, and the per-vehicle `rolling_resistance` against the movement's
`adverse.fr` plus `weight_sin`.

The reason such a charge can survive review is that its test compares the charge to its own
arithmetic. That comparison is circular: it proves the charge matches the force the fuel layer chose,
not that the force is the one the vehicle moves against.

## 2. The rule

**One physical quantity, one source.** A subsystem reads the source; it does not compute a second
copy. The sources are:

| Quantity | Single source | Consumers |
|---|---|---|
| Mass | `vehicle_t::sum_weight` through `get_total_weight()`, cached as `weight_summary_t::weight`; includes tare, cargo and fuel mass | movement, fuel, range |
| Vehicle rolling coefficient | `vehicle_desc_t::rolling_resistance`, mass-weighted into `adverse_summary_t::fr` | movement, fuel |
| Way base resistance | `get_friction_of_waytype`, carried in `vehicle_t::current_friction` and `weight_summary_t::weight_sin` | movement, fuel, reference derivation |
| Drag coefficient | one active coefficient per vehicle from `active_drag_coefficient`: `water_resistance` for a displacement hull, `air_resistance` otherwise; a hull's water scaling mass is its vessel's displacement, the hull plus the vehicles coupled behind it up to the next hull; `adverse_summary_t::cf` | movement, fuel |
| Resistance force | `convoy_t::calc_resistance_force`, recorded in `convoi_t::fuel_step_t::resistance` | movement, fuel |
| Mechanical work | `convoi_t::fuel_step_t::work` | fuel |
| Specific fuel consumption | `vehicle_desc_t::get_specific_fuel_consumption`: `fuel_per_kwh` per engine or motor output kWh, or `fuel_per_km` through `reference_resistance_force` per rail kWh | fuel |
| Transmission factor | `vehicle_desc_t::get_transmission_factor`: `gear × power_output_ratio / GEAR_FACTOR²` | movement effective power, fuel output work |
| Reference burn | `fuel_per_km` | fuel derivation only |
| Auxiliary rate | `aux_fuel_per_hour` | fuel |

`fuel_per_km` is a measured reference condition, not a second charge path. The engine derives the
specific fuel consumption from it and the reference force; it does not store a second resistance.

## 3. The identities the test asserts

For every scenario in the matrix:

1. **Mass identity.** The mass used by the movement force equals the mass used by the fuel charge,
   including payload and fuel, to the kilogramme.
2. **Drag identity.** The drag coefficient used by the movement force equals the one used by the fuel
   charge. A trailing vehicle contributes exactly once. A mass-scaled displacement hull contributes
   once, at its vessel's displacement: the live mass of the hull plus the vehicles coupled behind it,
   up to the next hull.
3. **Rolling identity.** The rolling force uses the same vehicle rolling coefficient in the movement
   and the charge, and the same way base. `adverse.fr` is the mass-weighted mean of
   `vehicle_desc_t::rolling_resistance`; `weight_sin` carries `get_friction_of_waytype` together with
   the gradient and curve. On level track the total rolling coefficient is
   `adverse.fr + base / 1000`, and the rolling force is the sum of the two layers. The harness checks
   the vehicle layer with `rolling_force` and the base layer with `friction_sum`; neither layer is
   omitted and neither is counted twice.
4. **Force identity.** The resistance force stored for the charge is the same value the movement force
   balance subtracts from the tractive force in the same step.
5. **Work identity.** The work charge equals the specific fuel consumption multiplied by the work
   at the specific consumption's boundary, to the last booked unit. For the direct `fuel_per_kwh`
   form that boundary is the engine or motor output, so the rail `fuel_step_t::work` is divided by
   the transmission factor; for the `fuel_per_km` reference form the derived consumption is already
   per rail kWh. The auxiliary is a separate charge for the step's duration, not part of the work
   term.
6. **Share identity.** In a consist with more than one powered vehicle, the per-vehicle traction
   shares sum to one within rounding; no work is charged twice or lost.
7. **Unit identity.** A hand-computed scenario for each waytype reproduces the charge: 20 km/h for a
   displacement hull, 225 km/h for a rail vehicle, 85 km/h for a road combination, cruise for an
   aircraft. This catches a kilometres-per-hour value used where metres per second are expected.
8. **Sign identity.** A braking frame's regenerative credit is carried in the signed remainder and is
   not lost; a stopped vehicle still charges its time-based auxiliary.

## 4. The test

`physics_probe.cc` is the engine-side identity harness. It builds each formation in memory from the
loaded pakset descriptors, runs the real `convoy_t::calc_move` and `vehicle_t::calc_fuel_consumption`,
and compares what the simulation used with values computed from the descriptors and the harness's
controlled vehicle state. It does not call a getter on the summary being checked to build the expected
value.

Invoke it with `-physics_probe` after `-generate_map`:

```
simutrans-extended -use_workdir -singleuser -objects pak128.Britain-Ex \
    -generate_map -map_size 64,64 -map_towns 0 -nosound -nomidi \
    -physics_probe
```

`scripts/run-physics-probe.sh` wraps the same invocation and is the runner the CI job
`.github/workflows/smoke-harness.yml` calls. The process exits with status 0 when every check passes
and 1 when any check fails. A missing named object skips only the scenarios that name it.

The scenario matrix:

| Medium | Cases |
|---|---|
| Rail | `rail-class91` (Class 91 + 9 Mk4 + DVT, 225 km/h, 5 per mille), `rail-steam` (LMS Black Five + tender + 7 Mk1, 65 km/h, 5 per mille), `rail-emu` (Class 357 four-car, 120 km/h, 5 per mille), `rail-emu-car` (Class 357 driving car, 120 km/h, 5 per mille) |
| Road | `road-artic` (Leyland DAF 95 + semi-trailer, 85 km/h, 50 per mille), `road-bus` (Routemaster, 45 km/h, 50 per mille) |
| Tram | `tram` (Merryweather, 30 km/h, 50 per mille) |
| Water | `water-hull` (MV Balmoral, 20 km/h), `water-tug` (diesel tug + 2 barges, 12 km/h), `water-hold-ship` (Blackwall Frigate hull + bulk hold, 12 km/h), `water-hold-ferry` (BTC Lord Warden + mail hold, 25 km/h), `water-hovercraft` (AP1-88, 90 km/h), `water-comet` (PS Comet, 15 km/h), `water-seiner` (Seine netter, 25 km/h), `water-king-edward` (TSS King Edward, 38 km/h) |
| Air | `air-a320` (Airbus A320, 828 km/h), `air-747` (Boeing 747-400, 907 km/h) |

Each case runs empty and loaded, in the accelerating, cruising and braking phases, at the matrix
speed. A land case runs on level track and, where the matrix states a gradient, on that gradient. The
water cases have no gradient variant. The air cases add the climb, ground and sector checks, which run
once per formation on the loaded level cruising scenario.

The harness asserts identities 1 to 8. The named checks are `mass`, `rolling_force`, `friction_sum`,
`drag_coefficient`, `standing_auxiliary`, `force`, `work`, `charge_sum`, `share_sum`, `sign_credit`,
the save checks and the air phase checks. A failed check names the scenario, the quantity and both
values.

## 5. The implemented state

The one force and the harness are in the checked-out tree:

1. `convoi_t::get_fuel_medium_force` is deleted, together with the `fuel_*` fields of
   `weight_summary_t`. No force calculation remains in the fuel layer.
2. `convoi_t::fuel_step_t::work` is computed from the resistance the movement uses:
   `adverse.cf × v² + g × (adverse.fr × weight_cos + weight_sin)`, integrated over the step plus the
   change in kinetic energy.
3. The charge reads `fuel_step_t::work`, `weight_summary_t` and `adverse_summary_t`. The specific
   consumption is the measured `fuel_per_kwh`, or a value derived from the measured `fuel_per_km` and
   the reference force.
4. The harness runs on the matrix and is the registered test for the quantities in section 2.

The remaining work is pakset data, not a second force.

## 6. Why it cannot silently recur

- The second force function is deleted, not merely bypassed. A new one would have to be written and
  reviewed, and the rule in the engine's `AGENTS.md` defines it as a defect.
- The identity harness runs in CI through `scripts/run-physics-probe.sh` and the smoke-harness
  workflow. A reintroduced second model fails it on the first scenario where the two disagree.
- The quantities table is the registry. A new physical quantity is added there with its single source
  and its identity before any code reads it.

## 7. The honest limit

No process makes a class of error impossible. A test can be weakened, skipped or written to compare
the model with itself, which is how the earlier parallel physics survived. The guarantee is therefore
not mathematical: it is that the comparison is between the movement force and the charge, that it is
run regularly, and that deleting the second force removes the place where a divergence could hide. The
test must compare two independent computations, not one computation with its own output.
