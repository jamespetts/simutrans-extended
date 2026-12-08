---
status: draft
verified: engine ex-15 @ 39db47c223 plus the working tree
---
# Engine brief: coherent, reality-based fuel and physics

**Covers**: the consolidated engine changes required to make fuel and movement one coherent, physical
system that the pakset can balance from measured data. This is the implementation brief for the engine
agent. It summarises [fuel-physics-completion](fuel-physics-completion.md),
[single-source-of-truth](single-source-of-truth.md), [physics-identities](physics-identities.md),
[charge-method](charge-method.md), [consist-drag](consist-drag.md), [cruise-altitude](cruise-altitude.md),
[aircraft-fuel-mass](aircraft-fuel-mass.md), [standing-auxiliary](standing-auxiliary.md),
[movement-resistance-study](movement-resistance-study.md) and
[water-physics-root-cause](water-physics-root-cause.md). The engine implementation is in the working
tree; the remaining gate is the pakset data the model reads.

`[USER-DIRECTION:2026-12-04]` The chain must reach 100 per cent completion. The engine work is not done
when it compiles; it is done when the pakset can derive a working balance from reality-based data. A
failure to derive that balance is a blocker, not a waiver. Do not fabricate a value, do not use a
sentinel, and do not change a measured value to make a check pass.

Where this brief differs from [one-force-design](one-force-design.md), the design note governs. The
design note is the single reference for the engine model; this brief is the consolidated list of
changes and the order in which they are made. A **model parameter** is a coefficient of the model
rather than a measurement of the world, named as such and kept out of a physical field
([single-source-of-truth](single-source-of-truth.md) section 3).

## 1. The failures that set the requirement

`water-physics-root-cause.md` found three definite failures and one power datum defect:

| Object | Coded | Documented | Cause |
|---|---|---|---|
| `MVBalmoral` | 18.9 kn on 700 kW | 16.5 to 17 kn on 1,180 kW | coded speed too high |
| `PSComet` | 8.1 kn on 3 kW | about 5 kn on 3 kW | coded speed too high |
| `SeineNetterSteam` | 13.5 kn on 75 kW | 9 to 10 kn | coded speed too high, at the hull-speed wall |
| `TSSKingEdward` | 2,450 ihp | 3,500 ihp | coded power 30 per cent low |

Correcting the speed removes the first three failures; correcting the power removes the fourth. The
re-audit missed them because the Admiralty coefficient is proportional to speed cubed and the re-audit
audited power, not speed. The engine hid them because it overstates thrust by 1.5 to 2.2 times (no
propulsive efficiency) while the placeholder hull coefficient understates resistance by about 16 times;
the two errors partly cancel, so almost any power reaches the coded speed.

The fleet data have three further gaps: 37 of the 123 fuelled water objects have a live mass below 0.8
of `fuel_ref_weight`, the worst by a factor of ten; 117 water objects have `weight=0` because they are
holds; and no water object stores a waterline length. The pakset's `speed` has no provenance record at
all.

## 2. The engine defects that must be fixed

Each row names the code path, the required change and the test.

| # | Defect | Code path | Required change | Test |
|---|---|---|---|---|
| 1 | No modelled propulsive efficiency; `power` is shaft power | `convoi_t::get_force_summary`; `gear` in `descriptor/vehicle_desc.cc:464-465` | `gear` multiplies both power and force and stays the legacy combined multiplier. A propulsive efficiency is a per-mode `power_output_ratio`; a low-speed thrust derating is a per-mode `force_output_ratio`. Both are percentages stored in 64ths. | A vessel with the ratios set delivers the derated thrust at cruise and the derated bollard pull at rest; the two are checked. |
| 2 | The water force curve is a single placeholder, not a per-propulsion law | `vehicle_desc_t::get_power_force_ratio`, `descriptor/vehicle_desc.cc:347-406` | A propeller uses `min(F_limit, P / v)`, with the threshold at `P / F_limit`; a non-propeller uses a constant `F_limit` up to the design speed. `tractive_effort` supplies `F_limit` where the pakset has it; otherwise a named model parameter derives it from the effective power. Sail and animal craft supply a nominal force. | A horse boat, a paddle steamer and a screw ship each follow their own force curve; a sailing hull reaches its design speed with the nominal force. |
| 3 | Speed is truncated to whole metres per second | `convoi_t::get_force_summary`, `simconvoi.cc:10588`, `to_sint32()` | Interpolate between the two adjacent integer speeds in `float32e8_t`, or use the analytic force formula. The summary functions are 0.076 and 0.135 per cent of frame time; two extra lookups and a linear interpolation are far below measurement. No `float` or `double` is needed. | A hand-check at 1.5 m/s matches the continuous curve. |
| 4 | Every engine gets a 1 kN minimum force | `descriptor/vehicle_desc.cc:470` | Remove it for water, or document it as a model parameter and bound it. | A zero-power or wind-powered hull gets no engine force. |
| 5 | Braking ignores the drag | `convoy_t::calc_brake_distance`, `convoy.cc:282-297` | Include `adverse.cf × v²` in the brake force; the `Ff` term is commented out at line 294. The effect is small for rail at high speed (about 3 per cent of a 200 kN brake force at 225 km/h), larger for road, air and water. The present rail distances were tuned with the drag excluded; including it shortens them slightly and needs a small brake-force recalibration if the present distances are the anchor. | A ship's stopping distance shortens when the drag rises; the rail distance changes by the calculated amount. |
| 6 | The movement mass is not the displacement | `vehicle_t::get_total_weight`, `weight_summary_t::weight` | Use one live mass that includes fuel and the loaded displacement; the pakset must store light displacement as `weight` and deadweight as payload. | The mass used by movement equals the mass used by the charge, including fuel. |
| 7 | No waterline length | descriptor and `water_physics` | The Froude check needs a waterline length as a pakset data check. There is no simulation field for it and no runtime wave term. | `Fr = v / √(gL)` is computable for every water object from the data check. |
| 8 | One global water coefficient | `vehicle_desc_t::air_resistance`, `adverse_summary_t::cf` | Add `water_resistance` per vehicle for a displacement hull; `air_resistance` is the active coefficient for a hovercraft and a non-displacement hull. One active coefficient per vehicle; makeobj rejects an object that sets both. Water sums every hull and scales each by `(vessel displacement / reference mass)^(2/3)`, the vessel displacement being the hull plus the vehicles coupled behind it up to the next hull. | A tug with two barges sums three hull coefficients. |
| 9 | Hovercraft use the wrong medium law | `simconvoi.cc:10691-10693` | A hovercraft is a non-displacement hull and uses `air_resistance` unscaled as its active coefficient. There is no separate air-cushion law. | A hovercraft's active coefficient is its `air_resistance`. |
| 10 | Two resistance models | `convoi_t::get_fuel_medium_force` | Delete the water, air and land force laws; the charge reads the movement work. | The charge equals specific consumption x work + auxiliary. |
| 11 | The charge method was a sentinel | `vehicle_t::calc_fuel_consumption` | One charge equation: the specific consumption is a measured `fuel_per_kwh` per engine or motor output kWh, or is derived from a measured `fuel_per_km` at the reference condition through the one force. The direct form divides the rail work by `gear * power_output_ratio`; the reference form is already at the rail boundary. There is no `legacy/work/medium` key and no `fuel_per_kwh = 1`. A loader compatibility path reads an old `fuel_per_kwh = 1` as the reference-burn form. | A water object charges the same with no `fuel_per_kwh`. |
| 12 | The auxiliary is charged only while moving | `vehicle_t::update_bookkeeping`, `consume_fuel` | Charge the auxiliary per unit time in every active state; remove it from the movement frame. | A stopped locomotive books its hourly rate. |
| 13 | Aircraft mass excludes fuel | `vehicle_t::get_total_weight` | Add the fuel-mass state computed from the leg burn and the reserves; include it in movement and charge. | The A320 and 747 sector charges return to their measured values. |
| 14 | The aircraft climb uses a rendering height | `air_vehicle_t::hop` | Use the real `cruise_altitude_meters`/`_feet`; keep the visual level as a separate map. | The A320 climb is 151 km-equivalent, not 32. |
| 15 | Aircraft drag is one default | `vehicle_desc_t::air_resistance` | Give every aircraft a measured drag. Induced drag is not a separate term in [one-force-design](one-force-design.md). | The A320 and 747 drag ratio matches their mass ratio. |
| 16 | Battery and fuel-cell efficiency applied twice | `get_fuel_cost_per_unit` | Apply the round-trip efficiency once, in the charge or the price, not both. | A battery vehicle's cost is `energy × price`, not `energy / eta²`. |
| 17 | Range is on the retired consumption | `range` | `range` is a static descriptor value, re-derived from the tank capacity and the reference-condition charge by the pakset. There is no runtime dynamic range. | A full tank gives the range the reference charge implies. |
| 18 | Checksum, initial friction and reverse order | `vehicle_desc_t::calc_checksum`, `vehicle_t::current_friction`, `convoi_t::reverse_order` | Input the full rolling precision; initialise the friction for the vehicle's waytype; invalidate the summary on reversal. | A checksum distinguishes 0.0055 from 0.0060; a reversed consist uses the new lead's drag. |
| 19 | Rolling is averaged, not mass-weighted | `adverse_summary_t::add_vehicle` | Accumulate `Σ(rolling × mass)`; keep `fr` a coefficient. | A mixed consist's rolling force matches the sum. |
| 20 | The charge omitted the way base | `vehicle_desc_t::get_specific_fuel_consumption`, `get_reference_fuel_per_km`, `convoy_t::calc_resistance_force` | The way base is additive to the vehicle rolling coefficient. The charge and the reference derivation read the one force, which includes both. | A land charge at the reference condition equals the specific consumption times the work of the one force including the base. |
| 21 | The gradient ramp is undocumented | `vehicle_t::calc_drag_coefficient` | The ramp and its 13-per-mille flat decay stay as named game-geometry model parameters in [one-force-design](one-force-design.md). Do not convert tile heights to real metres or degrees. | The ramp is documented as game geometry. |

**Status.** Rows 3, 4, 6 to 8, 10 to 14 and 16 to 20 are fixes. Row 20 is a fix: the charge and the
reference derivation omitted the way base, and both now read the one force that includes it. The
rolling semantics are not a decision: `vehicle_desc_t::rolling_resistance` is the vehicle's own
coefficient and `get_friction_of_waytype` is the way's own coefficient, and the two are additive.

Rows 1, 2, 5, 9, 15 and 21 record model choices settled in
[one-force-design](one-force-design.md): the per-mode output ratios, the propeller and non-propeller
force laws, drag included in braking, the active drag coefficient selected by fuel model, no induced
drag, and the gradient ramp kept as a game-geometry model parameter. Rows 6, 7 and 8 also need
pakset data.

### 2.1 Model choices recorded

The choices below are settled in [one-force-design](one-force-design.md); the list records the answer
each row needs.

1. **Output ratios.** `power_output_ratio` and `force_output_ratio` are per-mode percentages stored in
   64ths. `gear` stays the legacy combined multiplier. A propulsive efficiency is a
   `power_output_ratio`.
2. **Per-propulsion force law.** A propeller uses `min(F_limit, P / v)`; a non-propeller uses a
   constant `F_limit` up to the design speed. `tractive_effort` supplies `F_limit` where the pakset
   has it; otherwise a named model parameter derives it from the effective power.
3. **Braking.** The brake force includes the drag. `convoy_t::calc_min_braking_distance` uses the same
   resistance force as the movement.
4. **Hovercraft.** A hovercraft uses `air_resistance` unscaled, as a non-displacement hull. There is no
   separate air-cushion law.
5. **Aircraft induced drag.** `air_resistance` is the quadratic coefficient, scaled linearly by live
   mass. Induced drag, a wingspan field and a quartic solve are outside the design.
6. **Gradient.** The tile ramp is a named game-geometry model parameter. Do not convert tile heights
   to metres or degrees.
7. **Water resistance.** One active coefficient per vehicle: `water_resistance` for a displacement
   hull, `air_resistance` for a hovercraft and a non-displacement hull. Water sums every hull and
   scales each by `(vessel displacement / reference mass)^(2/3)`, the vessel displacement being the
   hull plus the vehicles coupled behind it up to the next hull.
8. **No temporary exception.** Water and air use their physical coefficient in the movement and the
   charge reads the same force.
9. **The speed-dependent rolling term.** The pre-package charge's 0.06 newtons per tonne per metre per
   second term is not part of the one force. If a bearing-loss term of that kind is wanted, it must be
   added to the one force as a named model parameter. See
   [movement-resistance-study](movement-resistance-study.md) section 10.

The user decisions in [movement-resistance-study](movement-resistance-study.md) section 8.1 and
[water-physics-root-cause](water-physics-root-cause.md) section 14 are the same choices at greater
length; the list above is the implementation set.

## 3. The data the pakset must supply

- **Water**: documented maximum speed with a source; shaft or indicated power at that speed; light
  displacement as `weight`; deadweight as payload; waterline length; hull form or block coefficient;
  bollard pull or a named model parameter; `tractive_effort` for horse, sail and paddle craft; the
  propulsive efficiency or `gear` value; `water_resistance`.
- **Land**: measured specific fuel consumption; rolling resistance; drag; mass; auxiliary.
- **Air**: measured sector burn or specific consumption; drag; operating empty weight; fuel capacity or
  range; cruise altitude; reserves; `ground_fuel_km`.
- **Fuel**: net price series, duty series, density, and the reserve parameters.

## 4. The tests and gates

- The physics identity test: mass, drag, rolling, force, work, share, unit and sign identities on the
  scenario matrix.
- A hand-computed force and charge per waytype.
- A movement test that every powered mechanical vehicle reaches its design speed with its installed
  power; sail and bio craft are validated against the design speed and the nominal force, not the
  installed-power test.
- The eighteen comparative checks, inside their bands or a measurement-boundary restatement.
- The twenty-five deployment fuel shares, inside their historical bands on measured revenue.
- The pakset evidence gate and the no-fabricated-value rule, with the game-geometry exception.

## 5. The order of work

1. **Data audit**: speed, power, mass and waterline length for every water object; then the land and
   air data. Correct the data, not the model. This remains the pakset work.
2. **The decided fixes**: the speed interpolation (3), the 1 kN floor (4), the mass (6), the
   checksum/initial friction/reversal (18), the mass-weighted rolling (19) and the way base in the
   charge (20). These are in the working tree.
3. **One-force architecture**: the fuel force is deleted, the charge reads the movement work, the
   standing auxiliary is time-based, and the specific consumption has one equation with two measured
   inputs. This is in the working tree.
4. **Water**: the per-vehicle `water_resistance`, the consist sum, the load scaling and the hull-speed
   data check. This is in the working tree; the coefficients are pakset data.
5. **Air**: the fuel mass, the cruise altitude, the mass-scaled drag and the `ground_fuel_km`
   departure charge. This is in the working tree; the values are pakset data.
6. **Balance derivation**: run the identity test, the movement test, the eighteen checks and the
   deployment shares; record every residual. This is the remaining gate, together with the pakset
   data the model reads.

## 6. What not to do

- Do not add a second force, mass, drag, rolling or fuel field.
- Do not use a sentinel in a physical field.
- Do not write a fabricated value where a field purports to represent a measurement.
- Do not convert game geometry (tile heights, visual flight levels, the gradient ramp) to real metres
  or degrees.
- Do not change a measured value to make a ratio equal one.
- Do not declare the work complete on a compiling build.
