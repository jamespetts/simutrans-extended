---
status: draft
verified: engine ex-15 @ 39db47c223 plus the working tree
---
# Movement resistance: the movement force and the fuel charge

**Covers**: the force that `convoy_t::calc_move` accelerates the consist against, the charge's
dependence on that force, and the way the implemented one-force model resolves the defects that once
made a separate fuel force seem necessary. The governing model is
[one-force-design](one-force-design.md); the single-source rule is
[single-source-of-truth](single-source-of-truth.md); the identity test is
[physics-identities](physics-identities.md).

## 1. What the movement model computes

A **consist** is the set of coupled vehicles the engine drives as one unit; the code uses the historic
name convoy (`convoi_t`, `convoy_t`, `simconvoi.cc`). A **waytype** is the kind of way a vehicle runs
on: `track`, `road`, `tram_track`, `water`, `air` and the other values of `waytype_t`. A **model
parameter** is a coefficient of the model rather than a measurement of the world; it is named as such
and kept out of a physical field ([single-source-of-truth](single-source-of-truth.md) section 3).

`convoy_t::calc_move` accelerates the consist against

```
resistance = g × (adverse.fr × weight_cos + weight_sin) + adverse.cf × v²
```

where:

- `adverse.fr` is the mass-weighted mean of `vehicle_desc_t::rolling_resistance`, the vehicle's own
  rolling coefficient: `adverse_summary_t::finalize` divides `fr_numerator` by `mass_sum`.
- `weight_sin` is the sum of each vehicle's mass times its `vehicle_t::current_friction` divided by
  1000. `current_friction` is initialised from `get_friction_of_waytype` and carries the way base
  resistance plus the gradient and curve terms that `vehicle_t::calc_drag_coefficient` accumulates.
  `current_friction` is in per mille, one part in a thousand.
- `adverse.cf` is the consist's active quadratic drag coefficient, selected per vehicle by
  `active_drag_coefficient` from the vehicle's fuel model and aggregated by `adverse_summary_t::finalize`
  with one rule per medium.

The fuel charge reads the same force. `convoy_t::calc_move` stores the mechanical work, distance,
duration and midpoint speed in `convoy_t::fuel_step_t`, using
`convoy_t::calc_resistance_force(weight, mid_speed)`. `vehicle_t::calc_fuel_consumption` charges from
`fuel_step_t::work`, not from a fuel-only force. `convoi_t::get_fuel_medium_force` no longer exists.

## 2. The defects and how the one force resolves them

### 2.1 Rolling resistance is mass-weighted

`adverse_summary_t::add_vehicle` accumulates `fr_numerator += rolling_resistance × mass` and
`mass_sum += mass`; `adverse_summary_t::finalize` sets `fr = fr_numerator / mass_sum`. The force
multiplies that coefficient by `weight_cos`, which is the total mass because the cosine of the slope
is approximated as one. A mixed consist therefore pays each vehicle's coefficient weighted by that
vehicle's mass, which is the quantity the charge pays.

### 2.2 The way base resistance is additive to the vehicle rolling coefficient

`get_friction_of_waytype` returns 4 per mille for `road_wt` and 1 per mille for every other waytype.
It is the way's own coefficient. `vehicle_desc_t::rolling_resistance` is the vehicle's own
coefficient. Movement adds both: `adverse.fr` carries the mass-weighted vehicle coefficient and
`weight_sin` carries the way base as part of `current_friction`. On level track the total rolling
coefficient is `adverse.fr + base / 1000`.

The two are separate contributions, not two copies of one quantity. The pakset values (0.0055 for a
lorry, 0.0013 for the Class 91) are the vehicle coefficient, and the way base is a model parameter
for the support: 4 per mille models the higher rolling loss of a road surface and 1 per mille the
lower loss of rail, tram, maglev, water and air support. The values are not measurements of a
particular vehicle.

The charge and the reference derivation include the base. `vehicle_desc_t::get_specific_fuel_consumption`
derives a specific consumption from `fuel_per_km` through `reference_resistance_force`, and that
function evaluates the same law as `convoy_t::calc_resistance_force`: the vehicle rolling coefficient,
the additive way base and the active drag coefficient. The charge at the reference condition and the
charge away from it therefore both read the whole resistance the vehicle meets.

### 2.3 Water has a hull-resistance coefficient

A displacement hull uses `vehicle_desc_t::water_resistance` as its quadratic coefficient, scaled by
`(vessel displacement / reference mass)^(2/3)`. The vessel displacement is the live total weight of
the hull plus every vehicle coupled behind it up to the next hull, so cargo carried by the vehicles
coupled behind a hull raises that hull's drag. `adverse_summary_t::finalize` sums every hull's
effective coefficient when the consist carries a `water_resistance` key, so a tug and its barges each
contribute. A non-displacement hull and a hovercraft use `air_resistance`, unscaled. A water vehicle
without the key keeps the pre-key behaviour: the leading hull's `air_resistance`, load-invariant. The
charge reads the same coefficient through the one force.

### 2.4 Air uses the active air-resistance coefficient scaled by live mass

`vehicle_desc_t::air_resistance` is the aircraft's quadratic coefficient. In flight the consist's
active coefficient is `air_resistance × mass / fuel_ref_weight`, so the drag follows the live mass.
The aggregation is one aircraft, because an air consist has one section. The charge reads the same
coefficient through the one force. Induced drag is not part of the model: the linear mass scaling is
the stated approximation.

### 2.5 The gradient is a named model parameter

`vehicle_t::current_friction` rises on an uphill tile and decays by 13 per mille on a flat tile; the
decay and the uphill constants are game-geometry model parameters, not a conversion of tile height to
metres or degrees. `one-force-design` section 2.2 keeps the accumulator and the decay deliberately.
The movement and the charge both read `weight_sin`, so they inherit the same gradient term.

### 2.6 The summaries use one aggregation per medium

The consist resistance is assembled from three quantities: the mass-weighted rolling coefficient, the
mass-weighted friction accumulator and the per-vehicle active drag coefficient. The drag aggregation is
`cf_lead + k × Σcf_trailing` on land, with `k` from `settings_t::get_trailing_drag_percent`; the sum of
every hull on water; and one aircraft on air. All three feed the one force.

## 3. Why the parallel fuel model existed

The work-based charge needed a resistance force that was mass-weighted, per-vehicle and available for
every waytype. At the time the charge was written, the movement summaries did not provide one: rolling
was averaged, water and air had no physical law, and drag was lead-only. The fuel layer computed its
own force instead of correcting the summaries. That produced the duplicate quantities listed in
[charge-method](charge-method.md) section 3.4 and the process failure described in section 6. The one
force now supplies the quantity, and the fuel force is deleted.

## 4. The decisions recorded

1. **Rolling semantics.** `rolling_resistance` is the vehicle's own coefficient. The way base is a
   separate coefficient owned by `get_friction_of_waytype`. The two are additive; neither is an
   increment over the other.
2. **Rolling aggregation.** `adverse_summary_t::fr` is the mass-weighted mean, `Σ(fr_i × m_i) / Σm_i`.
3. **Waytype base resistance.** A single constant per waytype is a model parameter: 4 per mille for
   road and 1 per mille for the other waytypes. It stays in `get_friction_of_waytype`, in `weight_sin`
   and in the charge.
4. **Water hull law.** A displacement hull uses `water_resistance`; a hovercraft and a
   non-displacement hull use `air_resistance`; every hull is summed; each hull's coefficient scales by
   `(vessel displacement / reference mass)^(2/3)`, the vessel being the hull plus the vehicles coupled
   behind it up to the next hull. The charge reads the same force.
5. **Air drag.** `air_resistance` is the quadratic coefficient, scaled linearly by live mass against
   the reference mass. The charge reads the same force. A full induced-drag term is outside the model.
6. **Drag aggregation.** Land uses the leading coefficient plus a per-waytype share of the trailing
   coefficients; water sums every hull; air is one aircraft.
7. **Gradient.** The tile ramp and its 13-per-mille flat decay stay, as named game-geometry model
   parameters. The design does not convert tile heights to metres or degrees.

## 5. The order of work

The order is complete in the checked-out tree:

1. The decisions above are recorded in [one-force-design](one-force-design.md).
2. The movement force and its summaries carry the mass-weighted rolling coefficient, the additive way
   base and the per-vehicle active drag coefficient.
3. The fuel force is deleted. `vehicle_t::calc_fuel_consumption` reads
   `convoi_t::fuel_step_t::work`, which is computed from the one resistance force.
4. The specific consumption has one equation with two measured forms: `fuel_per_kwh` per engine or
   motor output kWh, with the rail work divided by `gear * power_output_ratio`, or `fuel_per_km` at a
   reference condition converted through the reference resistance force.
5. The identity test is implemented in `physics_probe.cc` and run with the `-physics_probe` flag
   ([physics-identities](physics-identities.md) section 4). The remaining gate is the pakset data: the
   measured rates, drag coefficients and reference burns that the model reads.

## 6. The process failure

The defects were visible in the code but were not written up as decisions. The fuel model worked
around them, and the workaround became a second physics. The single-source rule now requires that a
gap in an owner is raised as a decision, not bypassed with a second copy. The one force has a single
owner in `convoy_t::calc_resistance_force`, and the identity test compares it with the work the charge
reads, so a reintroduced second force fails a registered check rather than passing unnoticed.
