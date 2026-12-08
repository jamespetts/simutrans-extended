---
status: draft
verified: engine ex-15 @ 39db47c223 plus the working tree
---
# The fuel charge method

**Covers**: how `vehicle_t::calc_fuel_consumption` computes the charge from the one resistance force;
how the specific consumption is taken from a measured `fuel_per_kwh` or derived from a measured
`fuel_per_km` at a reference condition; the water resistance coefficient; and the compatibility path
that lets an old pak load. The governing model is [one-force-design](one-force-design.md); the
single-source rule is [single-source-of-truth](single-source-of-truth.md).

A **consist** is the set of coupled vehicles the engine drives as one unit; the code uses the historic
name convoy (`convoi_t`, `convoy_t`, `simconvoi.cc`). A **waytype** is the kind of way a vehicle runs
on, the values of `waytype_t`.

## 1. The one charge equation

The charge is one equation:

```
fuel = specific consumption × positive work + auxiliary × time
```

`convoy_t::calc_move` computes the mechanical work of the step and stores it, with the distance,
duration, midpoint speed and the one resistance force, in `convoi_t::fuel_step_t`. The work is

```
work = ½ × mass × (v_end² − v_start²) + resistance × distance
```

where `resistance` is `convoy_t::calc_resistance_force(weight, mid_speed)` and `mass` is
`weight_summary_t::weight`. Each vehicle that supports the active traction mode takes a share of the
work through `convoi_t::get_fuel_traction_share`, applies its `regen_braking_percent` to braking work,
and charges the result through `vehicle_t::add_fuel_remainder`. The auxiliary term is charged
separately by `vehicle_t::charge_standing_aux` per unit time; it is not part of the work term.

The specific consumption has one of two measured forms:

- a measured `fuel_per_kwh` at the engine or motor output boundary; or
- a measured `fuel_per_km` at a reference speed and mass, converted through the one force:

  ```
  specific consumption = fuel_per_km × 3600 / R_ref
  ```

  where `R_ref` is `reference_resistance_force(desc, mode)`, the same law as the movement resistance
  evaluated at the reference mass and the mode's design speed.

The direct form is per engine or motor output kWh. The charge converts the rail work to output work
through the same transmission the movement uses: `transmission = (gear / GEAR_FACTOR) ×
(power_output_ratio / GEAR_FACTOR)`, `output work = rail work / transmission`, and
`fuel = fuel_per_kwh × output work + auxiliary × time`. A zero transmission means no drive and no work
charge. The `fuel_per_km` form is a vehicle burn at the reference condition and is not converted; its
derived consumption is per rail kWh, which cancels with the rail work. `get_reference_fuel_per_km`
divides the reference rail force by the same transmission for the direct form.

The **reference condition** is the speed and gross mass at which a `fuel_per_km` burn was measured.
`fuel_ref_weight` stores the reference mass; `get_mode_topspeed(mode)` stores the reference speed.

`vehicle_desc_t::get_specific_fuel_consumption` chooses by which measured field the pakset supplies.
The engine has no `legacy`, `work` or `medium` selector and no charge-method key. A mode that supplies
both non-zero is a data error: makeobj rejects it, naming the object and the mode, and the pakset must
state only the measured form it has. An already-compiled old pak with `fuel_per_kwh == 1` and a
non-zero `fuel_per_km` is read through the compatibility path described below.

### 1.1 The reference condition is not a stored force

`R_ref` is computed from the descriptor's reference mass and speed each time the derived consumption
is needed, and the result is cached in `vehicle_desc_t::mode_specific_fuel_consumption` and
`mode_reference_fuel_per_km`. It is not a second field and the pakset does not store it. The pakset
stores the measured reference burn and the reference mass and speed; the force is only the conversion
factor between the burn and the specific consumption.

## 2. The sentinel and why it is gone

The pre-package water and air charge used `fuel_per_kwh = 1` as a flag. The medium law divided the
per-kilometre burn by the flag to make a pseudo-force, and the charge multiplied by the flag again, so
the two occurrences cancelled and the fuel was `fuel_per_km × distance`:

```
fuel = fuel_per_kwh × (q_per_km × 3600 / fuel_per_kwh) × distance / 3,600,000
     = q_per_km × distance / 1000
```

The value never appeared in the result. It was a switch stored in a physical field, and it also
scaled the passenger hotel term, which made a fabricated value decide a real load. The one equation
removes the switch: the specific consumption is either measured or derived from a measurement, and
the charge is the same equation for every mode.

A loader compatibility path remains for an old pak. When `fuel_per_kwh == 1` and `fuel_per_km != 0`,
`vehicle_desc_t::get_specific_fuel_consumption` reads the object as the reference-burn form and emits
a warning. The path is not a design option and is not exposed to a pakset author.

## 3. The force the charge reads

### 3.1 The one resistance force

`convoy_t::calc_resistance_force` is

```
resistance = g × (adverse.fr × weight_cos + weight_sin) + adverse.cf × v²
```

`adverse.fr` is the mass-weighted mean of `vehicle_desc_t::rolling_resistance`. `weight_sin` carries
`get_friction_of_waytype` and the gradient and curve terms accumulated in
`vehicle_t::current_friction`. `adverse.cf` is the consist's active quadratic coefficient.
`convoy_t::fuel_step_t::resistance` records the same value for the identity harness; the charge reads
the work computed from it.

### 3.2 The land force includes both rolling layers

On land the movement force contains:

- the mass-weighted vehicle coefficient `adverse.fr`, from `vehicle_desc_t::rolling_resistance`;
- the way base resistance, `get_friction_of_waytype`, which returns 4 per mille for `road_wt` and
  1 per mille for every other waytype;
- the gradient and curve term in `weight_sin`;
- the quadratic drag `adverse.cf × v²`.

The vehicle coefficient and the way base are separate additive quantities. The base is the way's own
coefficient, not a duplicate of the vehicle's. The charge reads `fuel_step_t::work`, so it pays both
layers once, and `vehicle_desc_t::get_reference_fuel_per_km` derives the reference burn through
`reference_resistance_force`, which also includes both.

### 3.3 One work quantity, one charge

The pre-package engine had a movement force in `convoy_t::calc_move` and a separate fuel force in
`convoi_t::get_fuel_medium_force`. The fuel force is deleted. The charge reads the work of the one
force, the movement and braking read the same force, and the reference derivation evaluates the same
law at the reference condition. No subsystem computes a second resistance.

### 3.4 The resistance requirements the one force meets

- **Rolling aggregation.** `adverse_summary_t::finalize` divides the accumulated
  `rolling_resistance × mass` by the accumulated mass, so a mixed consist pays each vehicle's
  coefficient weighted by its own mass.
- **Way base.** The way base is additive to the vehicle coefficient and is present in the movement,
  the charge and the reference derivation. Its values are model parameters.
- **Water.** A displacement hull uses `water_resistance`; a non-displacement hull and a hovercraft
  use `air_resistance`; every hull contributes to the consist coefficient; each hull's coefficient
  scales by `(vessel displacement / reference mass)^(2/3)`, the vessel being the hull plus the
  vehicles coupled behind it up to the next hull (section 3.5.2).
- **Air.** `air_resistance` is the active coefficient, scaled linearly by live mass against the
  reference mass. Induced drag is outside the design.
- **Gradient.** The tile ramp and its 13-per-mille flat decay are named game-geometry model
  parameters.
- **Drag aggregation.** Land uses `cf_lead + k × Σcf_trailing`, with `k` from
  `settings_t::get_trailing_drag_percent`; water sums every hull; air is one aircraft.
- **One work quantity.** `convoi_t::fuel_step_t::work` is the sole input to the work term of the
  charge.

### 3.5 The water resistance design

#### 3.5.1 One active coefficient per vehicle

A displacement hull stores its quadratic coefficient in `water_resistance`, a `uint32` in hundredths
of a newton per metre per second squared. A hovercraft and a non-displacement hull store their
coefficient in `air_resistance`. The active coefficient is selected by `vehicle_desc_t::get_fuel_model`
in `active_drag_coefficient`, not by testing which descriptor field is non-zero. Makeobj rejects an
object that sets both `water_resistance` and `air_resistance` to a non-zero value.

There is no separate above-water air-drag component for a ship. A ship's active coefficient is its
hull coefficient; a hovercraft's is its air-cushion coefficient.

#### 3.5.2 The consist coefficient

For a consist of displacement hulls, `adverse.cf` is the sum of every hull's effective coefficient:

```
cf_consist = Σ_v stored_water_resistance_v × (m_v / m_ref_v)^(2/3)
```

`m_v` is the vessel's displacement, not the hull object's own mass: the sum of
`vehicle_t::get_total_weight()` over the hull and every vehicle coupled behind it up to the next
hull. Cargo carried by the vehicles behind a hull therefore raises the hull's drag; a tug hauling
barges scales each hull by the displacement of its own vessel. `adverse_summary_t::add_vehicle` opens
a hull's group when the hull is added and `adverse_summary_t::finalize` closes the last one; the
callers `convoi_t::update_adverse_summary` and `potential_convoy_t::update_adverse_summary` add
vehicles in consist order, front first, so that the grouping follows the coupling order.
A hull whose fuel reference mass is zero (`fuel_ref_weight` absent and the descriptor's
`get_max_loading_weight()` zero) contributes the stored coefficient unscaled.

A hovercraft or non-displacement hull contributes its `air_resistance` unscaled; a consist of one
such craft is the single coefficient. A tug and its barges each contribute their own resistance; the
wake-interference share that land uses does not apply. `adverse_summary_t::finalize` sums every hull
when the consist carries a `water_resistance` key. A water vehicle without the key keeps the pre-key
behaviour: the leading hull's `air_resistance`, load-invariant.

#### 3.5.3 The auxiliary is not a water share

The pre-package water charge removed a 5 or 10 per cent auxiliary share (`alpha`) before deriving the
propulsion. That split is removed. The auxiliary is the general per-mode `aux_fuel_per_hour`, default
0, charged per unit time by `vehicle_t::charge_standing_aux`. There is no passenger, freight or water
category term in the charge.

#### 3.5.4 The fuel link

The charge reads the water force through `fuel_step_t::work`. The specific consumption is derived from
the measured `fuel_per_km` and `R_ref`, which is the same water force at the reference mass and speed.
The derived value is internal; the measured `fuel_per_km` stays the input.

#### 3.5.5 What this does not model

The coefficient is one quadratic value per hull at the reference condition, scaled by displacement. It
does not model the wave-making rise near hull speed, which is a function of the Froude number and
waterline length. The runtime wave term is not part of the model. The data-time check is

```
Fr = v_design / √(g × L_waterline)
```

and a displacement hull with `Fr` above about 0.45 is flagged because its design speed is at or
beyond the hull-speed range. The check needs a waterline length, which is a pakset data check rather
than a simulation field.

## 4. Backward compatibility

An old pak loads through the existing descriptor reader:

- a water vehicle with no `water_resistance` uses the leading hull's `air_resistance`, load-invariant;
- a mode with `fuel_per_kwh == 1` and a non-zero `fuel_per_km` is read as the reference-burn form;
- a mode with a non-zero `fuel_per_kwh` other than the sentinel uses it directly;
- a mode with `fuel_per_kwh == 0` and a non-zero `fuel_per_km` derives the consumption through the
  reference force.

There is no `fuel_charge` key to add or remove. The compatibility path is a reader behaviour, not a
pakset option.

## 5. The pakset consequence

- Remove `fuel_per_kwh = 1` from the water and air objects. The charge already derives from
  `fuel_per_km`, so the booked fuel after the change equals the fuel before it.
- Set `aux_fuel_per_hour` to a measured rate where one exists; leave it at 0 where none is measured.
- Set `water_resistance` on displacement hulls and `air_resistance` on hovercrafts and
  non-displacement hulls, from a measured or derived coefficient.
- Set `ground_fuel_km` on aircraft for the taxi and ground burn.
- Keep `range` a static descriptor value: record whether it or the tank capacity is the measured
  quantity, and derive the other from the reference burn.

## 6. Acceptance tests

1. A water object with `water_resistance` charges from the one force at the reference condition and
   follows the resistance at another speed and load.
2. A hovercraft with `air_resistance` uses that coefficient; a ship does not add a separate
   above-water component.
3. An old water or air object with `fuel_per_kwh = 1` and a measured `fuel_per_km` charges the same as
   under the pre-package engine.
4. A water object that sets both `water_resistance` and `air_resistance` fails the makeobj build.
5. A vehicle standing for one hour charges `aux_fuel_per_hour` and no `alpha` share; a vehicle in a
   depot, layover or mothballed state charges no auxiliary.
6. The charge equals `specific consumption × positive work + auxiliary × time` on every waytype.

## 7. What this does not change

The measured reference burns, masses, speeds and powers are inputs, not outputs. The charge equation
does not alter a measurement to fit a check. The water coefficient, the aircraft coefficient and the
auxiliary rate are pakset data; a value that cannot be derived from a measurement is a data gap, not
a reason to change the equation.
