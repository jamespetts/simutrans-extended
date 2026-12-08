---
status: draft
verified: ex-15 @ 39db47c223 plus working-tree one-force engine, vessel-grouped water drag scaling, fuel mass and revision 34 (2026-12-08)
---
# One-force physics design

**Covers**: the final engine model for mass, resistance, thrust, fuel and range; the pak data interfaces;
and the implementation sections. This note is the single design reference for the implementation. Where
it differs from [fuel-physics-engine-brief](fuel-physics-engine-brief.md), this note governs. The
single-source rule is [single-source-of-truth](single-source-of-truth.md); the identity test is
[physics-identities](physics-identities.md); the charge is [charge-method](charge-method.md); the
consist drag is [consist-drag](consist-drag.md).

`[USER-DIRECTION:2026-12-04]` The whole package is one final design. The implementation sections are
build order, not alternative designs. No section may leave two definitions of the same quantity alive
at the end of the package.

## Current implementation status

The engine implements sections 2.1 to 2.6. `vehicle_t::sum_weight` includes the per-mode fuel mass;
`convoy_t::calc_resistance_force` is the one force, with the mass-weighted vehicle rolling
coefficient, the additive way base, the gradient ramp and the selected drag coefficient;
`convoy_t::calc_move` stores the work as `dKE + R * distance`; `vehicle_t::calc_fuel_consumption`
charges specific consumption times positive work from that record, converting the rail work through
the transmission when the specific consumption is the direct `fuel_per_kwh` form; `vehicle_t::charge_standing_aux`
charges the general auxiliary by time; and the air phases use the physical altitude and the ground
fuel distance. The per-mode output ratios, the drag coefficient, the force-law selection, the
static range and the fuel-mass state are in the checked-out code. Save revisions 33 and 34 hold
`trailing_drag_percent[]` and the fuel mass with its burn fraction.

Section 3's pak interfaces are implemented in the vehicle format at extended version 20 and
`MAKEOBJ_VERSION` 60.27. Makeobj rejects a mode that states both `fuel_per_kwh` and `fuel_per_km`, and
rejects an object that states both `water_resistance` and a non-zero `air_resistance`. The engine keeps
the `fuel_per_kwh == 1` with `fuel_per_km` path only for already-compiled old paks. Tank capacity is
derived from `range` and the reference burn; the reverse direction, a measured capacity from which
`range` is derived, is not implemented.

The remaining work is pakset data and measurement, not engine structure: measured
`water_resistance` for every displacement hull and `air_resistance` for every hovercraft, measured
`aux_fuel_per_hour`, `fuel_density` for each volume fuel, the corrected design speeds (the physics
probe's one current failure is `PSComet`), the air reference sectors and recomputed `fuel_per_km`,
and the reserve assumptions. The studies in [consist-drag](consist-drag.md),
[aircraft-fuel-mass](aircraft-fuel-mass.md), [cruise-altitude](cruise-altitude.md) and
[water-physics-root-cause](water-physics-root-cause.md) remain the analysis behind the design; the
current implemented description is [fuel-consumption-model](fuel-consumption-model.md) and
[data-and-pak](../data-and-pak.md).

Section 4's build order is complete except the pakset data in its final item and the completion
gates in [fuel-physics-completion](fuel-physics-completion.md). This document stays `draft` until
the user reviews it in an interactive walkthrough.

## 1. Terms

- **Consist**: the set of coupled vehicles the engine drives as one unit. The code uses the historic
  name convoy (`convoi_t`, `convoy_t`, `simconvoi.cc`).
- **Resistance force**: the single force in `convoy_t::calc_move` that opposes the consist's motion.
- **Charge**: the fuel booked by `vehicle_t::calc_fuel_consumption`.
- **Vehicle rolling resistance**: `vehicle_desc_t::rolling_resistance`, the vehicle's own coefficient.
- **Way base resistance**: `get_friction_of_waytype(waytype_t)`, the way's own coefficient. It is
  additive to the vehicle rolling resistance, not a duplicate of it.
- **Output ratio**: a multiplier between the descriptor's rated power or low-speed force and the
  effective value delivered at the wheel, rail, propeller or fan.
- **Fuel mass**: the mass of consumable fuel currently aboard a vehicle.
- **Reference condition**: the speed and gross mass at which a `fuel_per_km` burn was measured.

## 2. The model

### 2.1 One live mass

`vehicle_t::sum_weight` is the single live mass: tare, cargo and fuel mass. `weight_summary_t::weight`
is a private cache recomputed from it. `fuel_ref_weight` is a reference condition, not a live mass.

Every vehicle with a consumable fuel has a fuel-mass state. The state is saved; it is not aircraft
specific. At a replenishment point the fuel load covers the next leg plus the reserves, capped at the
tank capacity. The tank capacity and the descriptor `range` have one owner per mode: either `range` is
the measured endurance and the capacity is derived from it and the reference burn, or the capacity is
measured and `range` is derived. The pakset records which.

`config/fuel.tab` gains a density per engine type so that a fuel volume or mass converts to
kilogrammes. The reserve parameters are general (`fuel_reserve_percent`, `fuel_reserve_minutes`,
`fuel_reserve_speed_kmh`), not aircraft-specific. Electric and battery modes have a fixed installation
mass, not a consumable fuel mass.

### 2.2 One resistance force

```
R = g x (fr_vehicle x m + base_way x m + grade x m + curve x m)
    + cf_effective x v^2
```

- `fr_vehicle` is the mass-weighted mean of the vehicle `rolling_resistance` values.
- `base_way` is the way base resistance, the same for every vehicle on that waytype.
- `grade` and `curve` are the `current_friction` ramp terms. They are a deliberate game abstraction of
  real gradients on flat and fixed-angle tiles; keep the accumulator and its 13-per-mille flat decay as
  named game-geometry model parameters. Do not convert tiles to metres or degrees.
- `cf_effective` is one quadratic coefficient per vehicle. The active coefficient is selected by the
  vehicle's fuel model, not by testing which field is non-zero, because a water vehicle also carries a
  non-zero default `air_resistance`:
  - land: `air_resistance`, the standalone drag coefficient.
  - air: `air_resistance x (m / fuel_ref_weight)`, a linear mass approximation of the lift-dependent
    drag. The air re-audit uses the same linear mass model; a full induced-drag term is not part of
    this design.
  - displacement hull: `water_resistance x (m / fuel_ref_weight)^(2/3)`, where `m` is the vessel's
    displacement: the live total weight of the hull plus every vehicle coupled behind it up to the
    next hull.
  - non-displacement hull and hovercraft: `air_resistance`, unscaled.
- The consist aggregation is one rule per medium:
  - land: `cf_lead + k x sum(cf_trailing)`, with `k` per waytype (0.2 for rail and road, a stated
    value for tram and maglev).
  - water: the sum of every hull's effective coefficient (`k = 1`).
  - air: one aircraft.
- `convoy_t::calc_min_braking_distance` includes `cf_effective x v^2`, so the planner uses the same
  force as the movement.

### 2.3 One thrust law

`gear` remains the legacy multiplier and applies to both power and force. New paks use two per-mode
output ratios:

```
effective power = power x gear x power_output_ratio
effective low-speed force = tractive_effort x gear x force_output_ratio
```

`power_output_ratio` and `force_output_ratio` are percentages, stored in 64ths like `gear`. A new pak
leaves `gear` at 100 and sets the ratios it needs. A propulsive efficiency is a `power_output_ratio`;
if the low-speed thrust is also derated, `force_output_ratio` carries that.

The force curve has two variants selected by the vehicle's propulsion classification:

- **Propeller**: `T(v) = min(F_limit, P / v)`, with the threshold at `P / F_limit`. A screw or paddle
  vessel uses this with its shaft power and its bollard pull or a named default.
- **Non-propeller**: a constant `F_limit` up to the design speed. A sailing hull, an animal craft and
  a hovercraft use this with a nominal force. The nominal force is a named model parameter, not a
  measurement.

`F_limit` is `tractive_effort` where the pakset supplies it. Where it does not, the engine uses a named
model parameter to derive it from the effective power. Sail and animal craft must supply a nominal
force; the installed-power test does not apply to them.

The 1 kN minimum force and the whole-metre-per-second truncation are removed. The force table is
interpolated between the two adjacent integer speeds, or evaluated analytically.

### 2.4 One charge equation

```
fuel = specific consumption x positive work + auxiliary x time
```

There is no charge-method selector. The specific consumption has one of two measured forms:

- a measured `fuel_per_kwh` at the engine or motor output boundary; or
- a measured `fuel_per_km` at a reference speed and mass, converted through the one resistance force:
  `specific consumption = fuel_per_km x 3600 / R_ref`, where `R_ref` is the same resistance function
  evaluated at the reference mass and speed.

The direct `fuel_per_kwh` form is per engine or motor output kWh, so the engine converts the rail
work to output work through the same transmission the movement uses:
`transmission = (gear / GEAR_FACTOR) x (power_output_ratio / GEAR_FACTOR)`,
`output work = rail work / transmission`, and `fuel = fuel_per_kwh x output work + auxiliary x time`.
A zero transmission means no drive and no work charge. The `fuel_per_km` form is a vehicle burn at the
reference condition and is not converted; its derived consumption is per rail kWh, which cancels with
the rail work. `get_reference_fuel_per_km` uses the same transmission for the direct form.

The engine chooses by which measured field the pakset provides. A mode with both non-zero is a data
error, and makeobj rejects it, naming the object and the mode. The old per-kilometre charge is
removed. A loader compatibility path for already-compiled older paks reads a `fuel_per_kwh` of 1 with
a non-zero `fuel_per_km` as the reference-burn form; it is not a design option and is not available to
a new pak build.

The auxiliary is a general per-mode `aux_fuel_per_hour`, default 0, set by the pakset. It is charged
per unit time in every active service state, not only while moving, and not in a depot, while laid
over, while mothballed, or before entry into service. It is removed from the movement-frame charge so
it is not booked twice. There is no passenger or freight category term, no water-specific alpha, and no
derived steam, electric, tram or hotel default in the engine.

`fuel_per_kwh = 1` disappears. `convoi_t::get_fuel_medium_force` and the `fuel_*` fields of
`weight_summary_t` are deleted. The charge reads `convoi_t::fuel_step_t::work`, which is computed from
the one resistance force.

The battery and fuel-cell round-trip efficiency is applied once, in the energy quantity or in the
price, and the duty path uses the same basis.

### 2.5 One range

`range` stays a static descriptor value used by range stops, replenishment, schedule validation,
consist orders and depot displays. The pakset re-derives it from the tank capacity and the
reference-condition charge, or derives the capacity from it. There is no runtime dynamic range.

### 2.6 Air phases

The air charge uses the measured sector terms already in the air re-audit:

- **Cruise**: the drag work at cruise speed and live mass.
- **Climb**: `0.65 x lift_to_drag x (h + v^2 / (2g))` kilometres-equivalent, with the real cruise
  altitude `h` and the same live mass. The 0.65 factor is a named model parameter for descent recovery
  and low-altitude inefficiency.
- **Taxi and ground**: a non-flying rate derived from the measured sector or a named model parameter,
  not an unexplained 12 per cent hard-coded value.
- **Circling and descent**: the same drag law at the phase speed. Descent energy recovery is in the
  0.65 factor; no second phase coefficient is introduced.

## 3. Pak data interfaces

- `power_output_ratio` and `force_output_ratio`, per mode, percent.
- `water_resistance` for a displacement hull; `air_resistance` for a hovercraft, aircraft or land
  vehicle. `water_resistance` is stored as `uint32` hundredths of a newton per metre per second
  squared, because a large displacement hull's coefficient can exceed the `uint16` range of
  `air_resistance`. One active coefficient per vehicle; makeobj rejects an object that sets both.
- `cruise_altitude_meters` or `cruise_altitude_feet`, converted in makeobj.
- `ground_fuel_km` per vehicle: the air re-audit's non-flying (taxi and ground) fuel expressed as
  a distance at the reference cruise burn. It is charged once at departure, so the sector burn is
  cruise plus climb plus ground. It is a named model parameter, not a second tank.
- `aux_fuel_per_hour`, per mode, measured, default 0.
- `fuel_density` per engine type in `config/fuel.tab`.
- General reserve keys in `simuconf.tab`.
- No `waterline_length_m` field. The Froude check is a pakset data check, not a simulation quantity.
- `fuel_per_km` is the propulsion burn at the reference speed and mass. If a published figure includes
  auxiliary, the pakset records the propulsion-only figure and a separate `aux_fuel_per_hour`.
- No `fuel_per_kwh = 1` sentinel.

## 4. Implementation sections

Each section is a separate implementation pass with its own subagent and its own summary. Each
section must compile and pass the identity harness before the next starts.

1. **Descriptor and data interfaces.** Output ratios, the single drag coefficient, cruise altitude,
   auxiliary default, reader/writer, checksum and pak version.
2. **Identity harness.** The scenario matrix and independent checks for mass, vehicle rolling, way
   base, drag, force, work, traction share, charge and sign.
3. **One force and charge core.** Movement, summaries, braking, the charge equation, the reference
   fuel derivation, the GUI and depot consumers, speed interpolation, the checksum, the initial
   friction and the reversal invalidation.
4. **General fuel mass and auxiliary.** The fuel-mass state, leg load, density, reserves,
   replenishment integration, time-based auxiliary, battery and fuel-cell efficiency, save revision.
5. **Water.** The hull coefficient, displacement scaling, force law, lock and curve handling, charge.
6. **Air.** The linear mass drag, real altitude, phase model, charge.
7. **Range, savegame, documentation and completion.** The static range derivation, serialisation,
   the knowledge-base updates and the completion gates.

## 5. What not to do

- Do not add a second force, mass, drag, auxiliary or range.
- Do not hard-code a passenger, freight, water or aircraft special case where a general parameter
  expresses the distinction.
- Do not use `gear` for a new meaning. It stays the legacy combined multiplier.
- Do not add induced drag, a wingspan field or a quartic solve in this design.
- Do not keep an interim law. The design is final; the sections are build order.
- Do not write a fabricated value where a field claims to be a measurement.

## 6. Open questions

- Does the pakset have a measured taxi and ground rate for every air type, or must the 12 per cent
  figure remain a named model parameter until the data exist?
- For which water and land objects is `range` the measured endurance and for which is the tank
  capacity the measured quantity?
- Which vehicles have a measured `aux_fuel_per_hour`, and which will take zero until measured?
