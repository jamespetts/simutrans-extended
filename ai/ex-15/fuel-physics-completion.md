---
status: draft
verified: engine ex-15 @ 94fc3d2235 plus working tree (2026-12-11)
---
# Fuel and physics completion: the hard requirement

**Covers**: the chain from the engine features to a fully derived pakset balance, the definition of
done, the acceptance gates, and the rule that a failure to derive the balance is a blocker rather than
a waiver. The single-source rule is
[single-source-of-truth](single-source-of-truth.md), the physics invariant is
[physics-identities](physics-identities.md), the charge is [charge-method](charge-method.md), and the
water root-cause study is `water-physics-root-cause.md` when it lands.

A **consist** is the set of coupled vehicles the engine drives as one unit; the code uses the historic
name convoy (`convoi_t`, `convoy_t`, `simconvoi.cc`).

`[USER-DIRECTION:2026-12-04]` The chain must proceed to 100 per cent completion. The engine work is not
complete when the features compile; it is complete when the pakset can derive a working balance from
reality-based data. Any failure to derive that balance is a failure of the whole chain, and the
response is to fix the physics or the data model, not to fabricate a value or waive a gate.

**Status.** The engine implementation is in the working tree. The one force, the one live mass with
fuel, the per-medium active drag coefficient, the one charge equation, the time-based auxiliary, the
static range, the aircraft fuel mass and ground distance, and the identity harness are present. The
remaining gate is pakset data: the measured drag coefficients, auxiliary rates, reference burns,
masses, speeds and powers that the model reads, followed by the balance derivation of section 3. A
data value that cannot be derived from a measurement is a failure under section 5, not a reason to
change the engine.

## 1. The chain

1. **Root cause.** The water study establishes whether any vessel fails under reality-based data, and
   the general conditions for physically correct speeds.
2. **Engine summary.** The complete list of engine changes, each with its owner, its consumers, its
   test, and the data it needs.
3. **Engine implementation.** The engine agent implements every feature and provides the test hooks and
   the derivation inputs.
4. **Pakset implementation.** Every vehicle, mode and object is written from measured data with the
   right field, the right unit and the right source.
5. **Balance derivation.** The comparative checks, the deployment shares, the movement checks and the
   identity test are run and the numbers are derived, not asserted.
6. **Completion.** Every gate passes, or a failure is traced to a measurement boundary or a model gap
   and resolved with evidence.

No stage may be skipped, and no stage may pass by changing a measured value to fit a check.

## 2. The engine changes the chain requires

The list below is the engine model the working tree implements. The governing specification is
[one-force-design](one-force-design.md).

- **One force.** `convoy_t::calc_resistance_force` is the only resistance force. `convoy_t::calc_move`
  stores its work in `convoi_t::fuel_step_t`; `vehicle_t::calc_fuel_consumption` charges from that
  work. `convoi_t::get_fuel_medium_force` and the `fuel_*` fields of `weight_summary_t` are deleted.
- **One mass.** `vehicle_t::sum_weight` is the live mass: descriptor tare, cargo and fuel mass.
  `weight_summary_t::weight` is a private cache recomputed from it. `fuel_ref_weight` is a reference
  condition. Every consumable fuel has a per-mode fuel-mass state.
- **One drag.** One active quadratic coefficient per vehicle, selected by the fuel model:
  `air_resistance` on land, scaled linearly by live mass on air, `water_resistance` scaled by
  `(vessel displacement / reference mass)^(2/3)` on a displacement hull — the vessel displacement
  being the live total weight of the hull plus every vehicle coupled behind it up to the next hull —
  and `air_resistance` unscaled on a
  non-displacement hull or hovercraft. Land aggregates `cf_lead + k × Σcf_trailing` with `k` from
  `settings_t::get_trailing_drag_percent`; water sums every hull; air is one aircraft.
- **Separate rolling layers.** `vehicle_desc_t::rolling_resistance` is the vehicle's own coefficient
  and `get_friction_of_waytype` is the way's own coefficient. The two are additive: `adverse.fr`
  carries the mass-weighted vehicle coefficient and `weight_sin` carries the way base. The charge and
  `get_reference_fuel_per_km` read the one force, which includes both.
- **Load scaling.** The water coefficient scales with `(vessel displacement / reference mass)^(2/3)`,
  the vessel displacement being the hull plus the vehicles coupled behind it up to the next hull; an
  aircraft's
  coefficient scales linearly with live mass against the reference mass; a land vehicle's coefficient
  is unscaled.
- **One charge equation.** `fuel = specific consumption × positive work + auxiliary × time`. The
  specific consumption is a measured `fuel_per_kwh` per engine or motor output kWh, or a measured
  `fuel_per_km` at the reference condition converted through the one force. The direct form divides
  the rail work by `gear * power_output_ratio`; the reference form is already at the rail boundary.
  There is no charge-method selector. A loader compatibility path reads an old `fuel_per_kwh = 1`
  as the reference-burn form.
- **Standing auxiliary.** `aux_fuel_per_hour` is a general per-mode rate, default 0, set by the
  pakset. `vehicle_t::charge_standing_aux` charges it per unit time in active service states and not
  in a depot, layover or mothballed state.
- **Aircraft climb and ground.** The published cruise altitude in metres, with the feet key converted
  in makeobj. `ground_fuel_km` is a per-vehicle distance charged once at departure. The visual level
  is a separate, approximate mapping.
- **Aircraft fuel mass.** The load is computed from the leg distance, the reference burn and the
  reserves in `simuconf.tab`; a fuel density in `config/fuel.tab` converts volume or mass; the
  fuel-mass state is included in the live mass and the charge.
- **Water resistance.** The per-vehicle `water_resistance` coefficient, the consist sum, the
  displacement scaling and the hull-speed data check are in place; the coefficients are pakset data.
- **Range.** `range` is a static descriptor value used by range stops, replenishment, schedule
  validation, consist orders and depot displays. The pakset derives it from the tank capacity and the
  reference-condition charge, or derives the capacity from it. There is no runtime dynamic range.
- **Efficiency.** The battery and fuel-cell round-trip efficiency is applied once, in the energy
  quantity or the price.
- **Gradient.** The ramp and its 13-per-mille flat decay are named game-geometry model parameters.
  Tile heights are not converted to metres or degrees.
- **Braking.** `convoy_t::calc_min_braking_distance` includes the drag and reads the same resistance
  force as the movement.
- **The adjacent defects.** The rolling-resistance checksum inputs the coefficient at a 1e-8 scale;
  `current_friction` is initialised from `get_friction_of_waytype`; reversal invalidates the summary.
- **Tests.** The physics identity harness in `physics_probe.cc`, run with the `-physics_probe` flag,
  implements the mass, rolling, way-base, drag, force, work, charge, share and sign checks on the
  scenario matrix ([physics-identities](physics-identities.md) section 4).

## 3. The definition of done

The chain is complete only when all of the following hold. The engine items in section 2 are present
in the working tree; the gates below are the pakset and balance work that remains.

1. **No duplicate quantity.** The single-source registry has one row per quantity; the physics identity
   test passes on the built binary; no second force, mass, drag, rolling or fuel field survives.
2. **No fabricated value where a real quantity is claimed.** Every value in a field that purports to
   represent a measured quantity is measured or derived from a measurement, with the grade, source and
   conversion recorded. No sentinel and no value chosen to pass a check. The rule does not apply to
   game-geometry fields that make no claim to a real quantity: tile height steps, the visual flight
   level and the slope ramp are model parameters, named and documented as such, and must not be
   converted to real metres or degrees. The real aircraft altitude is a separate field; the visual
   level is a rendering map. The tile slope is game geometry, not a 45-degree grade.
3. **Every vehicle moves.** Every powered vehicle reaches its design speed with its installed power
   under the physical resistance. Low-power craft, including the horse boats, are explicitly checked.
4. **The fuel follows the work.** At the reference condition the charge reproduces the measured burn;
   at other speeds and loads it follows the physical resistance. The specific consumption is derived
   from the measured data.
5. **The comparative checks pass.** All eighteen checks are inside their bands, or a failure is shown
   to be a measurement-boundary mismatch and the anchor is restated with evidence. No check is waived
   by changing a measured pakset value.
6. **The deployment shares pass.** The twenty-five deployment fuel shares fall inside their historical
   bands on measured revenue, not on the pakset's present fares where those are known to be wrong.
7. **The economics are single-counted.** Fuel price, duty, efficiency and the cost-per-unit path apply
   each conversion once.
8. **Coverage is complete.** Every vehicle, mode, object and deployment is covered; no item is deferred
   except a user-approved exception with an owner, a reason and a review date.
9. **The derivation is reproducible.** The scripts, CSVs and sources are in the repository and re-run to
   the same numbers.

## 4. What the engine delivers

- The features above, each with its test.
- The identity harness in `physics_probe.cc`, with the scenario matrix, as the run target
  `scripts/run-physics-probe.sh` and the CI job that invokes it.
- A hand-computed force and charge per waytype, so a unit error is caught.
- The data interfaces the pakset needs: the keys, the reference conditions, the density, the reserves,
  the drag components and the mass factors.
- A report of every limitation that prevents the balance, with the evidence, before hand-back. A
  limitation is not a waiver.

## 5. What failure means

If the pakset cannot derive a balance from reality-based data after the engine work, the chain has
failed. The response is, in order:

1. Prove the failure is not a data error: re-check the power, speed, mass, drag and fuel against the
   sources.
2. Prove it is not a unit or aggregation error: run the hand-computed case.
3. If the model cannot express the phenomenon, extend the model. If the measurement cannot support the
   check, restate the check with evidence.
4. Never change a measured value to make a ratio equal one. That is the failure the absolute rule in
   the pakset `AGENTS.md` forbids, and it would invalidate the whole chain.

The completion report states, for each gate, the number, the source of the target, and the remaining
residual. A gate that cannot be met is reported as a failure with its cause, not as an acceptable
approximation.
