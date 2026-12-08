---
status: draft
verified: ex-15 @ 39db47c223 plus the working-tree one-force engine, water drag coefficient, vessel-grouped displacement scaling, output ratios, fuel mass and revision 34 (2026-12-08); pakset New @ 2e423538d plus the 2026-12-03 water re-audit applied in the working tree (36 PHYSICS comments); probe scripts under ai/temp/water-root-cause/ (scratch, not committed)
---
# Water physics: the root cause of the ship speed failures

**Covers**: the water branch of the movement resistance in `convoy.cc`, `convoy.h`, `simconvoi.cc`,
`descriptor/vehicle_desc.cc`, `descriptor/vehicle_desc.h`, `descriptor/writer/vehicle_writer.cc` and
`vehicle/water_vehicle.cc`; the one-force water charge in `vehicle_t::calc_fuel_consumption` and
`convoy_t::calc_move`; and the 345
water vehicle objects in the pakset folders `New/boats/`, `New/boats/holds/`, `New/boats/boats192/`
and `New/boats/boats224/`.

This is a study. No engine source, `.dat` file, configuration file or tracked document was changed
to produce it. The census, the engine force-curve reproduction and the hull model are scripts in
`ai/temp/water-root-cause/` (`parse_boats.py`, `engine_check.py`, `admiralty.py`, `hull_model.py`,
`fleet.py`, `named.py`); their outputs are `boats-census.csv`, `engine-force-curve.csv`,
`admiralty.csv`, `fleet-screen.csv`.

The documents this one builds on are [movement-resistance](movement-resistance.md),
[movement-resistance-study](movement-resistance-study.md) sections 4.3, 5.3 and 5.9,
[charge-method](charge-method.md), [physics-identities](physics-identities.md) and
[single-source-of-truth](single-source-of-truth.md); on the pakset side,
`New/ai/fuel/water-reaudit.md`, `New/ai/fuel/water-derivation.md` and
`New/ai/fuel/gate4-comparative-checks.md`.

## Current implementation status

The engine parts this study diagnoses are implemented in the checked-out tree:
`vehicle_desc_t::water_resistance` (a `uint32` in hundredths, extended vehicle version 19) with the
`(m / m_ref)^(2/3)` displacement scaling, where `m` is the live mass of the vessel: the hull plus
every vehicle coupled behind it up to the next hull (section 9); the water propeller law
`min(F_limit, P / v)` and the
non-propeller constant-force law, selected by engine type; interpolated force accessors with no 1 kN
floor; per-mode `power_output_ratio` and `force_output_ratio`; water aggregation that sums every
hull's coefficient when `water_resistance` is present; `cf * v^2` in
`convoy_t::calc_min_braking_distance`; and the one-force charge, which reads the work that
`convoy_t::calc_move` records. `vehicle_t::sum_weight` includes the fuel mass, so movement and charge
share one mass.

The pakset data and measurements remain: a measured `water_resistance` for every displacement hull
and `air_resistance` for every hovercraft; a measured bollard pull (`tractive_effort`) or nominal
force for the powered craft that currently take the 10 m/s default; a propulsive coefficient in
`power_output_ratio`; corrected design speeds (the physics probe's one current failure is `PSComet`);
a physical `weight` and `fuel_ref_weight` pair; and, for a per-boat hull check, waterline length and
hull form. The analysis below is the evidence for those data corrections; the current engine
description is in [fuel-consumption-model](fuel-consumption-model.md) and
[consist-drag](consist-drag.md).

## 1. The answer in one page

**Yes, boats fail.** Three boats fail the physical test even at the most favourable assumptions the
model admits: `MVBalmoral`, `PSComet` and `SeineNetterSteam`. The first two have documented
dimensions; the third is at the hull-speed wall, where no displacement model has a solution. Each
fails because its coded speed exceeds its documented or type maximum speed, not because the
resistance law is wrong. A second group carries a power datum that disagrees with the documented
figure: `TSSKingEdward` has 1,827 kW (2,450 ihp), 30 per cent below the documented 3,500 ihp; it passes
the movement test only because the engine omits the propulsive efficiency, and its fuel is 30 per cent
low. A third group is at the boundary: `PSWaverley2` and `RMSColumba` pass at the favourable
bound and fail at the nominal one, and `ClydeSteamer`, `TSSQueenMary`, `TyneFerry` and
`SeineNetterDiesel` cannot be settled because their waterline length is an estimate. A fifth
group, the 26 sailing hulls and 8 animal- and oar-powered craft, has no installed power at all: their
`power` field is a wind or muscle stand-in. A separate condition affects every boat without a declared
bollard pull: the engine's propeller law takes a force limit of one tenth of the rated power, so 121 of
the 157 powered objects cannot deliver rated power at their coded speed, and 76 cannot deliver half of
it, until the pakset supplies `tractive_effort`.

The root cause is not the resistance law. It is that **the water objects were never given a
physically consistent set of propulsion data**, and the placeholder coefficient
`air_resistance = 25.0` was the single free parameter that made an unaudited fleet move at its coded
speeds. The engine now has the water law and the one-force charge; the data gap remains. Specifically:

1. **The coded speed is above the documented maximum speed for all three failing boats.** The
   Admiralty coefficient the pakset's water re-audit used is proportional to speed cubed, so it
   reported a power defect when the defect was in `speed`. Correcting the speed removes the failure
   in all three cases: `MVBalmoral` at 16.5 kn on 1,180 kW, `PSComet` at 5 kn on 3 kW and
   `SeineNetterSteam` at 9.5 kn on 75 kW each satisfy the model at a ratio of 0.72 to 1.00.
2. **The force limit is a model default, not a bollard pull.** A water propeller craft uses
   `min(F_limit, P / v)`. `F_limit` is the declared `tractive_effort`; when none is declared,
   `get_power_force_ratio` returns 10 and the limit is `P / 10`. That default gives a constant force
   below 10 m/s and constant power above it. 122 of the 157 powered water objects have a coded speed
   below 36 km/h (10 m/s) and no `tractive_effort`, so their rated power is not reachable below the
   threshold. At 8 km/h the default limit delivers 22 per cent of rated power, at 15 km/h 42 per cent
   and at 20 km/h 56 per cent. The engine law is correct; the missing datum is a measured bollard pull
   or a nominal force for each craft.
3. **The propulsive efficiency is a pak key left at its default.** `get_force_summary` applies
   `power_output_ratio` and `force_output_ratio`, both 100 by default. The pakset's ship `power` is
   the installed shaft power, so a ship with the ratios at 100 has its thrust overstated by `1/η`,
   which is 1.5 to 2.2. The engine applies the ratio once; the pakset must set it.
4. **The movement mass and the fuel mass are one quantity.** `vehicle_t::sum_weight` includes the
   per-mode fuel mass, and the charge scales by that same live mass. The remaining data error is that
   `weight` is the hull mass and excludes the displacement of the towed or payload holds; 37 of the
   123 fuelled objects have a live mass below 0.8 of their fuel reference mass, the worst by a factor
   of ten. Correcting `weight` and `fuel_ref_weight` remains a pakset task.
5. **The pakset stores no waterline length.** A hull-resistance law needs the waterline length, the
   wetted surface and the displacement. The pakset stores a `length` that is a graphics and depot
   footprint (a 23.1 m `BR-Mk4-TSO` coach has `length=13`, and `MVBalmoral` at 62.03 m overall has
   `length=12`), not a physical length. No per-boat physical check is possible without new data.
6. **One coefficient cannot serve the fleet.** The coefficient that would reproduce each boat's
   friction floor ranges from 26.7 to 1,131 in the pakset's units for the 50 objects where it is
   positive (median 122); for the other 53 the game's 2-per-mille friction is already greater than the
   physical friction, so no positive coefficient is needed. The present default is 25.0. A global 460,
   the `MVBalmoral` total coefficient, is about 13 times too high for a Clyde puffer and 2.5 times too
   low for the largest ferry.

The horse boat is **not** the limiting case. Under the physical model, the loaded 18.7 t horse boat at
7 km/h needs 277 N, or 538 W at the towline; the 1 kW horse has an 86 per cent margin. The
`movement-resistance-study` section 4.3.9 figure of a 10 per cent margin came from the game's
placeholder friction and force limit, not from physics. The pakset's declared 30 kN
`tractive_effort` for the horse boat is a separate game device that the non-propeller law now applies
as a constant force (section 3.2).

## 2. Terms and units

Terms are defined here for the whole document.

**Pakset** is the data repository `PakBritain sources/New`: the `.dat` and `.png` files that makeobj
compiles into the `.pak` files the engine loads. A **descriptor** is the in-memory description of one
pakset object. A **waytype** is the kind of way a vehicle runs on; the water waytype is `water_wt`.
A **consist** is the set of coupled vehicles the engine drives as one unit; the C++ identifiers use
the historic word "convoy" (`convoi_t`, `convoy_t`, `simconvoi.cc`).

The **movement model** is `convoy_t::calc_move` (`convoy.cc:349-549`) and the functions that supply
its force. The **charge** is the fuel consumption computed by `vehicle_t::calc_fuel_consumption` from
the work that `convoy_t::calc_move` records in `fuel_step_t`. The **one-force rule** is the
requirement that both read the same resistance force.

**Displacement** is the mass of water the hull displaces when floating, which equals the mass of the
vessel and everything in it; it is written Δ and measured in tonnes. **Waterline length** is the
length of the hull at the water surface, written L and measured in metres. **Beam** is the maximum
width, B. **Draught** is the submerged depth, T. The **block coefficient** is
`Cb = ∇ / (L × B × T)`, where `∇` is the submerged volume in cubic metres; it measures how full the
hull is. **Wetted surface** is the area of hull in contact with water, S, in square metres.

The **Froude number** is `Fr = V / √(g × L)`, with V the speed in metres per second and g 9.80665
m/s². It is the ratio of inertial to gravitational force and it governs wave-making. **Hull speed** is
the speed at which a displacement hull's wave-making resistance rises steeply, at `Fr` near 0.40 to
0.50; above it a displacement hull cannot be driven economically, and the model in section 5 treats
`Fr = 0.50` as a wall.

The **ITTC-57 line** is the flat-plate frictional resistance correlation adopted by the International
Towing Tank Conference in 1957: `Cf = 0.075 / (log10(Re) − 2)²`, with the Reynolds number
`Re = V × L / ν` and the kinematic viscosity of sea water `ν = 1.19 × 10⁻⁶ m²/s` at 15 °C. A
**form factor** `(1 + k)` multiplies the flat-plate friction to account for the three-dimensional
hull; 1.20 is used here.

The **propulsive coefficient** η is the ratio of the useful thrust power `R × V` to the shaft power
delivered by the engine. It combines hull efficiency, propeller or paddle efficiency and mechanical
losses. It is a property of the installation, not of the hull.

**Bollard pull** is the thrust a vessel develops at zero speed with the engine at its rated output; it
is a measured quantity in kilonewtons.

The **Admiralty coefficient** is `C = Δ^(2/3) × V_kn³ / P_ihp`, with displacement in tonnes, speed in
knots and power in indicated horsepower. A high C means an efficient hull for its speed. The bands
used by the pakset's water re-audit are 280-420 for a screw cargo or passenger steamer of 1840-1950,
300-500 for a paddle excursion steamer, 130-290 for a shallow-draught river steamer and 150-250 for a
fast catamaran or surface-effect ship. Those bands are the re-audit's own test, not a published
standard.

**Specific fuel consumption**, abbreviated **sfc**, is the fuel burned per unit of mechanical work.

Two bounds are defined in this document. The **favourable bound** evaluates the model with the most
favourable propulsive coefficient plausible for the hull (η = 0.65) and the wetted surface reduced by
20 per cent, and compares the resulting force with the force the engine delivers. A boat that fails
at the favourable bound fails under every assumption the model admits. The **nominal bound** uses
η = 0.55 and the central wetted surface. A boat that passes at the nominal bound certainly reaches its
speed; between the two bounds the case is undecided by the available data.

Claims are tagged per `ai/conventions.md` and `New/ai/claim-tags.md`: `[CODE …]` verified against the
checked-out code, `[MEASURED]` taken from a measurement, `[STATED]` taken from a named source,
`[DERIVED]` produced by stated arithmetic, `[INFERRED]` concluded from the evidence without a direct
measurement, `[UNVERIFIED]` and `[ESTIMATE]` as those documents define them.

## 3. The engine path, hand-checked

### 3.1 The chain from `power` to thrust

`convoi_t::get_force_summary` (`simconvoi.cc`) sums
`vehicle_desc_t::get_effective_force_index_for_engine(v, traction_mode)` over the consist, where `v`
is the speed in metres per second as a `float32e8_t`, and passes the sum to
`power_index_to_power(index, get_global_force_factor_percent())`. The accessor interpolates between
the two adjacent whole-metre-per-second rows, so the force no longer jumps at each integer speed.

`vehicle_desc_t::loaded` (`descriptor/vehicle_desc.cc`) builds the force and power tables:

```
ratio     = power / tractive_effort            (kW / kN, numerically m/s)
            or 10 if either is zero
threshold = round(ratio)                        (integer m/s)
g_power   = power_kW * gear * power_output_ratio / 64
g_force   = tractive_effort_kN * gear * force_output_ratio / 64
if g_force == 0: g_force = g_power / ratio      (no minimum force)
force_index[v] = min(g_force, g_power / v)  for a water propeller craft
               = g_force                    for a water non-propeller craft
               = g_power / v                for other craft above the threshold
               = g_force                    for other craft at or below it
power_index[v] = g_power                    for other craft above the threshold
               = g_force * v                for other craft at or below it
```

`gear`, `power_output_ratio` and `force_output_ratio` are all stored in 64ths, so the ratios divide
once. `power_index_to_power` (`convoy.h`) multiplies by `global_factor_percent * 10 / 64`. With both
global factors at 100, as `New/config/simuconf.tab` sets them
(`global_power_factor_percent=100`, `global_force_factor_percent=100`), the scale is 15.625, so
`force_index * 15.625` is newtons and `power_index * 15.625` is watts. `gear` is written by makeobj as
`(percentage * 64) / 100`, so `gear=100` means 1.0.

For water, `is_water_propeller` selects the law by engine type: a screw or paddle craft uses
`min(F_limit, P / v)` and a sailing hull, animal craft or hovercraft uses a constant `F_limit` up to
the design speed. A craft that declares `tractive_effort` sets `F_limit` to its bollard pull; a craft
that declares none takes the power-to-force ratio, whose default is 10 m/s. `[CODE ex-15 @
95dcd9caa5]`

**Unit check.** For a 700 kW engine with `gear=64`, `g_power = 44,800`. Above the threshold,
`force_index = 44,800 / v`, and `44,800 / 9.72 × 15.625 = 72,016 N`. The constant-power law is
`P / v = 700,000 / 9.72 = 72,016 N`. The units are consistent; there is no unit error in this path
of the kind that produced the 163.84-fold water fuel defect
(`New/ai/fuel/gate4-engine-defects.md` section 1, where `speed_to_v` was applied to a km/h field
and gave a 12.8-fold error in speed and 163.84-fold in the squared ratio; the current
`simconvoi.cc:10689` uses `float32e8_t(reference_speed) * kmh2ms` and is correct). `[CODE ex-15 @
95dcd9caa5]`

### 3.2 Four worked cases

The following are computed from the current law with the pakset's configuration and are
`[DERIVED]`:

| Case | `power` | `tractive_effort` | `gear` | coded speed | `ratio` | `threshold` | `g_force` | force at coded speed | ideal `P/v` | power delivered |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 700 kW ferry, no `tractive_effort` | 700 | 0 | 64 | 9.72 m/s | 10 | 10 | 4,480 | 72.0 kN | 72.0 kN | 700 kW |
| 1 kW horse boat, `tractive_effort=30` | 1 | 30 | 64 | 1.944 m/s | 0.0333 | design speed (non-propeller) | 1,920 | 30.0 kN | 0.514 kN | 58 kW at the declared force |
| 100 kW barge, no `tractive_effort` | 100 | 0 | 64 | 2.22 m/s | 10 | 10 | 640 | 10.0 kN | 45.0 kN | 22 kW |
| 3 kW launch, no `tractive_effort` | 3 | 0 | 64 | 4.17 m/s | 10 | 10 | 19.2 | 0.30 kN | 0.72 kN | 1.25 kW |

**The propeller threshold.** A screw or paddle craft uses `min(F_limit, P / v)`, where `F_limit` is
the declared `tractive_effort` or, when none is declared, `P / 10` from
`get_power_force_ratio`. The 10 m/s default is a named model parameter, not the vessel's bollard
pull, so a craft that declares no `tractive_effort` has a constant-force branch that is an arbitrary
tenth of its power. 122 of the 157 powered water objects have a coded speed below 36 km/h and no
`tractive_effort`, so the pakset must supply a measured bollard pull for them to deliver rated power
below 10 m/s. The engine law is correct; the nominal force is the missing data.

**The speed sampling.** `get_effective_force_index_for_engine(const float32e8_t &, engine_t)`
interpolates between the two adjacent integer-metre-per-second rows, so the force no longer jumps at
each integer speed. The float overload is the one `convoi_t::get_force_summary` uses.

**The force floor.** `g_force` has no minimum. A 3 kW engine whose ratio is 10 produces 0.3 kN, not
the former 1 kN, so a low-powered craft no longer produces more than its rated power.

**The non-propeller law.** `BoatHorsesSingle` declares `tractive_effort=30` and a non-propeller
engine type (`bio`), so the law holds 30 kN up to its design speed. At 1.944 m/s that is 58 kW from a
1 kW rated engine. The 30 kN is a game device, not a measured horse pull; the pakset must replace it
with a nominal force of about 0.5-0.8 kN, which is what a horse delivers on a towpath. `[INFERRED]`

### 3.3 The propulsive efficiency

`convoi_t::get_force_summary` now applies each mode's `power_output_ratio` and `force_output_ratio`.
With both at their default 100, the engine still returns `Σ power_i / v` with no factor between
`power` and thrust, and the `power` field is treated as the **thrust power** at the point where the
force is applied. For rail and road that is correct: the pakset `power` is the power at the wheel rim.
For water it is not: `New/ai/fuel/water-derivation.md` section 1.9 states that the ship `power` is
"the real installed power", that is the shaft or brake power at the engine, and the propeller or
paddle converts it to thrust at the propulsive coefficient η.

The physical relation is `T = η × P_shaft / V`. Setting the pakset `power` to the installed shaft
power and leaving `power_output_ratio` at 100 therefore overstates the thrust of every ship by `1/η`,
which is 1.5 to 2.2 for the coefficients of section 5.1:

| Vessel | Installed power | η | Physically available thrust at 9.72 m/s | Engine thrust at 9.72 m/s | Overstatement |
|---|---:|---:|---:|---:|---:|
| `MVBalmoral` | 700 kW | 0.55 | 39.6 kN | 72.0 kN | 1.82× |
| `MVBalmoral` at the documented 1,180 kW | 1,180 kW | 0.55 | 66.8 kN | 121.4 kN | 1.82× |

The implemented remedy is the per-mode `power_output_ratio`: a pak sets it to η and the engine applies
it once to the power and, if the low-speed thrust is also derated, to `force_output_ratio`. The
pakset's ships leave both at 100, so the overdrive remains a data omission. The tables in section 6
therefore compare the required **thrust** power with the installed **shaft** power and are optimistic
by `1/η` until the ratios are set. The true shortfall of `MVBalmoral` at its coded speed is not 1.69
but about 3.1 at η = 0.55, and the ships that pass at the favourable bound do so only because the
favourable bound reduces η to 0.65 while the engine still grants them 1.0. `[CODE; DERIVED]`

**The ratio choice.** A switch from `gear` to `power_output_ratio` loses none of the old meaning:
both are 64ths, and `gear` still scales both power and force. The decision is the value of η per
vessel and whether a single constant ratio is adequate for a speed-dependent propeller coefficient.
That is a data and model decision, not an engine defect.

### 3.4 What the hand-check establishes and what it does not

The units, the gear factor, the global factors and the constant-power law are all correct. There is
no second 164-fold unit error in the movement path. The engine defects the study found are now
corrected in the checked-out law: the force-table sampling interpolates, the 1 kN floor is gone, and
water has a propeller law selected by engine type. The remaining issues are the *shape* of the force
limit (the 10 m/s default is not a bollard pull) and the *missing efficiency* (the pakset leaves
`power_output_ratio` at 100). Both are data: a measured `tractive_effort` or `power_output_ratio` per
vessel. A unit error would have been found by dimensional analysis; these are found only by comparing
the curve with a propeller characteristic.

The curve is now a per-propulsion law: `tractive_effort` expresses a constant force for horse and
paddle craft, a sailing hull uses the same constant-force abstraction with no wind model, and the
propeller curve applies to screw ships. The 10 m/s threshold remains the default for objects without
a `tractive_effort`, so the pakset must supply a nominal force or bollard pull where the default is
not the vessel's real limit.

## 4. The fleet census

### 4.1 Counts

`parse_boats.py` reads all 124 `.dat` files in the four water folders and yields 345 records, which
matches the 345 that `New/ai/fuel/water-reaudit.md` section 2 reports. Three of the 345 are not
vessels: `mail-boot` is a road mail container and `railway-mail-locker` is two track mail lockers. The
remaining 342 are `water` waytype. Of those:

| Group | Objects | What they are |
|---|---:|---|
| Steam | 52 | coal-fired reciprocating and turbine steamers and their variants |
| Diesel | 65 | motor ships, ferries, tugs, barges, hovercraft |
| Petrol | 6 | the AP1-88 and BHT hovercraft |
| Sail | 90 | 26 sailing hulls and 64 sail-rigged holds |
| Bio | 8 | 2 horse teams and 6 oared skiff wherries |
| No `engine_type` | 121 | holds, dumb barges, tub boats, box boats |
| **Total** | **342** | |

157 objects carry `power > 0`: 123 mechanical (52 steam, 65 diesel, 6 petrol) and 34 non-mechanical
(26 sail, 8 bio). 123 objects carry `fuel_per_km > 0` and all 123 now carry a `fuel_ref_weight`.
`[CODE New @ 2e423538d plus working tree; DERIVED from the census]`

### 4.2 Power provenance

Of the 123 mechanical objects, 32 have had their `power` rewritten by the water re-audit (each carries
a `# PHYSICS:` comment). Seventeen of those 32 are graded `ESTIMATE` in
`New/ai/fuel/water-reaudit.md` section 3.1. The remaining 91 mechanical objects carry a power that is
documented or inherited from a documented model. The 34 sail and bio objects carry a `power` that is
**not an installed power**: the Blackwall frigate hull has 1,450 kW, the East Indiaman 1,270 kW, the
windjammer 1,200 kW, the clipper 800 kW, and `BoatHorsesFly` 46 kW for two horses. Those values are
wind and muscle stand-ins so that the movement model can move the objects. `[CODE; INFERRED]`

The `speed` field has no provenance record anywhere in the pakset, and the water re-audit did not
audit it. This is the gap that section 6 shows to be decisive.

### 4.3 The mass divergence

`vehicle_t::get_total_weight()` returns the hull mass plus the current cargo
(`vehicle/vehicle.cc:1464`). For water objects the hull mass is `weight` and the cargo is the payload
of the object and of every attached hold. 37 of the 123 fuelled objects have a live mass below 0.8 of
`fuel_ref_weight`; the worst are `HandysizeCars` at 0.10, `BantamPusher` and `SteamBargeTug` at 0.17,
`HSS-1500` at 0.18 and `ClanLineSteamer` at 0.38. 117 water objects have `weight = 0`; all are holds,
so a hold contributes payload but no structural mass. `[DERIVED from the census]`

The consequence is that the force the ship accelerates against uses one mass and the force its fuel
pays for used another. The engine now holds one live mass, `vehicle_t::sum_weight`, which includes
the per-mode fuel mass; the remaining divergence is the pakset's `weight` and `fuel_ref_weight`
pair, which still has to be corrected for the 37 objects.

### 4.4 The missing waterline length

The pakset's `length` field is a graphics and depot footprint in 1/64-tile units of about 1.9 m each
at the pakset's 125 m tile: `BR-Mk4-TSO` has `length=13` for a 23.1 m coach, and `MVBalmoral` has
`length=12` for a 62.03 m overall ship. `length` is not a physical length and cannot be used as L. The
pakset revision this study reads declares no waterline length, beam, draught or hull coefficient for a
water object. **It therefore contains none of the four quantities a hull-resistance law needs**, and
`water_resistance` in the engine has no per-object values yet. `[CODE]`

## 5. An independent resistance model

### 5.1 The three terms

The model used in this study is:

```
R_friction = 0.5 × ρ × S × V² × Cf(Re) × (1 + k)      ITTC-57 line, (1+k) = 1.20
R_wave     = 0.5 × ρ × S × V² × K × Fr³ / (1 − (Fr/0.50)⁴)
R_air      = 0.5 × ρ_air × Cd × A × V²                 Cd = 0.8, A = 0.10 × L × B
R_total    = R_friction + R_wave + R_air
P_required = R_total × V / η
```

with `ρ = 1,025 kg/m³`, `ρ_air = 1.225 kg/m³`, `S = 2.5 × √(∇ × L)` and `Fr` as defined in section
2. The wave term is a stated engineering equivalent, not a towing-tank regression: it has the
required property that it rises steeply as `Fr` approaches 0.50 and is negligible below `Fr` 0.15, and
it has one coefficient `K` per hull form. `K` is calibrated so that the model reproduces one
documented ship exactly: `MVBalmoral` at 16.5 kn on 1,180 kW shaft, which gives `K = 0.0330` at
`Cb = 0.58`. The coefficient is scaled by `(Cb/0.58)²` for other hull forms. `[DERIVED]`

The wetted-surface formula `S = 2.5 √(∇L)` is a standard equivalent; for `MVBalmoral` it gives 552 m²
against 548 m² from the Holtrop-Mennen statistical formula with the same L, B, T and Cb, so the two
agree within 1 per cent on the calibration hull. For a narrow, shallow hull (`Cb` 0.5, L/B 9) the
formula over-predicts by roughly 10 per cent; that is inside the ±20 per cent uncertainty carried into
the favourable bound.

The propulsive coefficient is the largest uncertainty. The values used are η = 0.50 for a
reciprocating paddle or screw steamer, 0.55 for a twin-screw diesel ferry or cargo ship, 0.45 for a
low-speed puffer or narrowboat and 1.00 for a horse, where the "shaft power" is the towline power.
The favourable bound uses η = 0.65 and the nominal bound η = 0.55, so the band covers the plausible
range.

### 5.2 Validation on documented ships

The table gives the model's required shaft power against the documented power at the documented
speed, using the type's η from section 5.1: 0.50 for the screw steamers, 0.45 for the paddle steamers
and the puffer, 1.00 for the horse. `L`, `B` and displacement are the documented values where stated.
`[DERIVED; inputs STATED as cited]`

| Ship | Displacement t | L m | Speed kn | Power kW | Model P_req kW | Ratio | Source |
|---|---:|---:|---:|---:|---:|---:|---|
| SS Great Western (1838) | 2,300 | 71.6 | 8.5 | 559 | 211 | 0.38 | `New/ai/fuel/water-reaudit.md` §3.1, §5 |
| SS Great Britain (1843) | 3,674 | 98.0 | 12.0 | 746 | 846 | 1.13 | same |
| SS Great Eastern (1858) | 32,160 | 211.0 | 14.0 | 5,966 | 4,912 | 0.82 | same |
| PS Waverley (1899) | 698 | 71.63 | 19.7 | 907 | 3,182 | 3.51 | `water-reaudit.md` §3.3 |
| RMS Columba (1878) | 1,116 | 91.87 | 21.06 | 1,641 | 4,229 | 2.58 | same |
| Clyde puffer (*Basuto*) | 147 | 20.1 | 8.1 | 75 | 41 | 0.54 | `water-reaudit.md` §5 |
| MV Balmoral (1949) | 700 | 58.27 | 16.5 | 1,180 | 1,179 | 1.00 | calibration point |
| Horse boat + box boat | 18.7 | 18.3 | 3.78 | 1.0 | 0.5 | 0.54 | this study |

The residuals are informative.

- The screw steamers give ratios from 0.38 to 1.13. The model under-predicts Great Western because
  her 750 hp is the engine's rated power and the 8.5 kn service speed used about 60 per cent of it; at
  her best speed of 9.5 kn the ratio is 0.53. Great Britain at 1.13 is the closest agreement in the
  set, and Great Eastern at 0.82 is consistent with an engine run below its rated output. The friction
  term is therefore correct to within the uncertainty of the wetted surface and the load factor.
- `PS Waverley` and `RMS Columba` do not agree. Both are paddle steamers at `Fr` 0.36-0.38 whose
  documented powers come from a nominal-horsepower conversion (304 nhp × 4 = 1,216 ihp for Waverley)
  or from a single secondary source (2,200 hp for Columba). For Waverley, the friction term alone at
  η = 0.65 needs 966 kW, more than the 907 kW coded; at η = 0.55 it needs 1,142 kW (1,531 ihp). A
  three-to-four ihp-per-nhp conversion is therefore too low, and six ihp per nhp would reconcile the
  ship with the model. **This is an open question about the power datum, not a failure of the
  resistance model**, and it is the single largest unresolved case in the set.
- `SS Great Britain` at 1.13 is within the model's band.

### 5.3 Comparison with the Admiralty bands

Screening all 123 fuelled objects with the Admiralty coefficient and the re-audit's bands flags 91 of
them, 74 per cent. The reason is that C varies as the cube of speed, so a slow craft always gives a
low C: every 8 km/h barge and narrowboat falls below 280, and every hovercraft falls above 1,780. The
Admiralty coefficient is only a test between ships of the same type and the same speed regime. The
re-audit applied it correctly to the early steamers, where it exposed genuine power errors, but its
bands cannot be applied fleet-wide. `[DERIVED from admiralty.csv]`

Within the regime where it is valid, the coefficient and the three-term model agree. For a 700 t,
58 m hull at 16.5 kn on 1,180 kW, C = 224 and the model requires exactly 1,180 kW. For a 3,500 t,
1869 cargo steamer at 20 km/h on 700 ihp, C = 415 and the friction term alone requires 319 kW at
η = 0.55 against 522 kW installed. The two methods are consistent to within the η uncertainty.

## 6. The flagged boats

### 6.1 The table

The table gives the 14 displacement objects where the model's answer is a failure or close enough to
the boundary that a documented waterline length would settle it; the last seven rows are the nearest
cases that pass. Three columns carry the test. **Required force** is the model's `R_total` at the
coded speed with η = 0.55, the nominal value for a screw ship. **Favourable required force** is the
same quantity with η = 0.65 and the wetted surface reduced by 20 per cent, which is the most favourable
combination the model allows. **Delivered force** is the thrust `convoi_t::get_force_summary` returns
at the coded speed under the code of section 3. A boat whose favourable requirement still exceeds the
delivered force fails under every assumption. `[DERIVED]`

| Object | Displacement t | L m | L source | Coded speed | Installed power | Required force | Favourable required force | Delivered force | Verdict |
|---|---:|---:|---|---:|---:|---:|---:|---:|---|
| `MVBalmoral` | 700 | 58.27 | STATED | 18.9 kn | 700 kW | 147 kN | 118 kN | 70 kN | fails by 1.69× at the favourable bound |
| `PSComet` | 29 | 13.3 | STATED | 8.1 kn | 3 kW | 2.3 kN | 1.8 kN | 0.3 kN | fails by 6× at the favourable bound |
| `SeineNetterSteam` | 95 | ~20 | ESTIMATE | 13.5 kn | 75 kW | 236 kN | 189 kN | 7.5 kN | no solution at `Fr` 0.50 |
| `ClydeSteamer` | 320 | ~42 | ESTIMATE | 26 km/h | 224 kW | 31.1 kN | 25.1 kN | 22.4 kN | fails by 1.12× at the favourable bound |
| `TyneFerry` | 50 | ~24 | ESTIMATE | 25 km/h | 100 kW | 26.4 kN | 21.2 kN | 10.0 kN | fails by 2.12× if L is 24 m |
| `SeineNetterDiesel` | 95 | ~20 | ESTIMATE | 30 km/h | 200 kW | 580 kN | 464 kN | 20.0 kN | no solution at `Fr` 0.60 |
| `TSSKingEdward` | 650 | 76.35 | STATED | 20.48 kn | 1,827 kW | 148 kN | 119 kN | 173 kN | passes the force test; the coded power is 30 per cent below the documented figure |
| `PSWaverley2` | 698 | 71.63 | STATED | 19.7 kn | 907 kW | 101 kN | 81 kN | 90 kN | passes at the favourable bound |
| `RMSColumba` | 1,116 | 91.87 | STATED | 21.06 kn | 1,641 kW | 169 kN | 136 kN | 152 kN | passes at the favourable bound |
| `TSSQueenMary` | 1,100 | ~90 | ESTIMATE | 39 km/h | 1,984 kW | 187 kN | 151 kN | 183 kN | passes at the favourable bound |
| `PSPremier` (2) | 200 | ~36 | ESTIMATE | 20 km/h | 89 kW | 10.9 kN | 8.8 kN | 8.9 kN | on the boundary |
| `PSIndustry` (3) | 50 | ~23 | ESTIMATE | 15 km/h | 22 kW | 2.5 kN | 2.0 kN | 2.2 kN | passes at the favourable bound |
| `ClydeCargoSteamerHull` | 3,500 | ~94 | ESTIMATE | 20 km/h | 522 kW | 52.0 kN | 42.0 kN | 52.2 kN | passes at the favourable bound |
| `WoodenPaddleTug` | 90 | ~23 | ESTIMATE | 15 km/h | 37 kW | 3.5 kN | 2.9 kN | 3.7 kN | passes |

Three boats fail under every assumption the model admits: `MVBalmoral`, `PSComet` and
`SeineNetterSteam`. `ClydeSteamer`, `TyneFerry` and `SeineNetterDiesel` fail at the favourable bound
as well, but their waterline length is an estimate, so their verdict is conditional on that length.
`TSSKingEdward` passes the force test, but only because the missing propulsive efficiency of section
3.3 hides a 30 per cent power shortfall, and it is in the table because its power datum disagrees with
the documented figure. The last seven rows pass at the favourable bound and are not failures, though
`PSPremier` is on the boundary and `PSWaverley2` and `RMSColumba` would fail if the propulsive
coefficient were below about 0.6.

Every ratio in the table is optimistic by `1/η`, because the engine treats the installed shaft power
as thrust power (section 3.3). At η = 0.55 the true shortfall of `MVBalmoral` is 3.1 rather than 1.69,
and the ships that pass at the favourable bound do so only because the favourable bound assumes a
better propeller than the one the engine implicitly grants them. `[DERIVED]`

The verdict is insensitive to the wave coefficient for the first three. `MVBalmoral`'s favourable
requirement of 118 kN is 1.69 times the engine's 70 kN, and the friction term alone at 700 t and
58.27 m is 48.8 kN, so no choice of wave coefficient can bring the requirement below the delivered
force. `PSComet`'s delivered 0.3 kN is below even its friction term of 1.2 kN. `SeineNetterSteam` is
at the hull-speed wall, where the wave term is unbounded. `[DERIVED]`

### 6.2 `MVBalmoral`

Real data, `[STATED]` from [National Historic Ships](https://www.nationalhistoricships.org.uk/register/128/balmoral)
and [The Balmoral specification](https://www.thebalmoral.org.uk/specification/): length overall
62.03 m, length between perpendiculars 58.27 m, beam 9.76 m, draught 2.02 m, 736 gross register
tonnage, 78 tonnes deadweight, maximum speed 17 knots, service speed 12 knots. The 2003 machinery is
two Grenaa diesels of 800 hp each, 1,180 kW total; the [MAIB report on the 2004 grounding](https://assets.publishing.service.gov.uk/media/547c70ab40f0b602440000bf/Balmoral.pdf)
gives 2 × 800 hp and 12 knots service. The original 1949 machinery was two Newbury Sirron diesels;
its rated power is not established by the sources read.

The pakset has `speed=35` km/h (18.9 kn), `power=700` kW, `weight=300` t and `fuel_ref_weight=900` t
(`New/boats/mv-balmoral.dat:10-20`). Three of those four are wrong or unverified:

- 35 km/h is 11 per cent above the documented maximum of 17 kn (31.5 km/h).
- 700 kW is 41 per cent below the documented installed power of 1,180 kW. The 1949 machinery may
  have been smaller, so 700 kW may be right for the *original* ship and wrong for the object's
  service life, which runs to 1968; the original rating is an open question.
- 900 t is an ESTIMATE derived as 736 GT × 1.22. A block-coefficient estimate from the documented
  dimensions gives 58.27 × 9.76 × 2.02 × 0.55 × 1.025 = 645 t at Cb 0.55, or 704 t at Cb 0.60, and
  the 78 t deadweight is consistent with a loaded displacement of about 700 t. 900 t is 28 per cent
  high.

The model requires 2,598 kW at 18.9 kn but exactly 1,180 kW at 16.5 kn. With 700 kW the model gives
27.3 km/h (14.7 kn); with 1,180 kW it gives 30.6 km/h (16.5 kn). **The object as coded cannot reach
its coded speed, and the cause is the pair (speed too high, power too low), not the resistance
model.** `[DERIVED]`

### 6.3 `PSComet`

Real data, `[STATED]` from [PS Comet](https://en.wikipedia.org/wiki/PS_Comet) citing Spratt (1958)
and from [Grace's Guide](https://www.gracesguide.co.uk/PS_Comet): length overall 43 ft 6 in (13.3 m),
beam 11 ft 4 in (3.45 m), depth 5 ft 9 in (1.75 m), 25-28 tons burthen, one engine of 3 nominal
horsepower later increased to 4 nhp, single cylinder 12.5 in × 16 in. Speed: "about five knots",
"five to six miles an hour", and "almost 7 knots" in one account after the paddle wheels were
changed.

The pakset has `speed=15` km/h (8.1 kn), `power=3` kW, `fuel_ref_weight=29` t. 15 km/h is above every
documented figure. At the documented 5 kn (9.3 km/h) the model requires 2.8 kW against 3 kW installed:
a ratio of 0.93. At 6 kn it requires 5.1 kW. **The 3 kW power is right; the speed is the error.** The
model gives about 5.2 kn at 3 kW, which is the documented five knots. `[DERIVED]`

### 6.4 `SeineNetterSteam`

The pakset has `speed=25` km/h (13.5 kn), `power=75` kW (100 ihp), `fuel_ref_weight=95` t. A steam
drifter or seiner of 95 t did 9-10 knots, not 13.5. At 13.5 kn the Admiralty coefficient is 509, above
the re-audit's own 280-420 band; at 9.5 kn it is 178, which is normal for a small vessel whose
relative wetted surface is high. The model requires about 50 kW at 9.5 kn against 75 kW installed, a
ratio of 0.66; at 13.5 kn it is at `Fr` 0.50 and the displacement model has no solution. **The speed is
the error; the 100 ihp power is consistent with the hull.** The documented maximum speed of this model
has not been established from a primary source; it is an open question. `[INFERRED]`

### 6.5 The two paddle steamers at the boundary

`PSWaverley2` and `RMSColumba` do not fail under every assumption, but they fail at the nominal one,
and the outcome depends entirely on data the re-audit itself grades as estimates. At the coded speed
the model requires 101 kN for Waverley against 90 kN delivered (ratio 1.13 at η = 0.55), and 169 kN
for Columba against 152 kN delivered (ratio 1.12). At η = 0.65 with the wetted surface reduced by
20 per cent the requirements fall to 81 kN and 136 kN, and both pass. The two uncertain quantities
are:

- the ihp/nhp ratio for a compound diagonal paddle engine, which the re-audit assumes to be 3-4 and
  the model suggests should be about 6;
- the wetted surface of a very fine, shallow paddle hull, which the `2.5√(∇L)` formula may
  over-predict by 15-25 per cent.

Neither can be settled without a measured indicator diagram or a lines plan. They are recorded as
open questions, not as failures.

### 6.6 `TSSKingEdward`: a power datum the re-audit treated inconsistently

`TSSKingEdward` is the 1901 Parsons turbine steamer, the first commercial turbine ship. The documented
particulars are `[STATED]` from [TS King Edward](https://en.wikipedia.org/wiki/TS_King_Edward): length
250 ft 6 in (76.35 m), beam 30.1 ft (9.17 m), draught about 7 ft (2.13 m), displacement 650 t,
3,500 indicated horsepower and 399 nominal horsepower, trial speed 20.48 kn and service average
18.5 kn.

The pakset has `speed=38` km/h (20.5 kn) and `power=1,827` kW, which is 2,450 ihp. The coded speed
matches the trial speed, but the coded power is 30 per cent below the documented 3,500 ihp. The water
re-audit derived the fuel from 2,450 ihp and recorded the pakset figure as the basis
(`New/ai/fuel/water-derivation.md` section 2, model `TSSKingEdward`), whereas for the three Brunel
ships the same audit replaced the pakset power with the documented figure. **The re-audit has no
stated rule for when the pakset power is authoritative and when it is wrong, and `TSSKingEdward` is
the case where the two treatments disagree.**

The ship does not fail the movement test, because the engine's missing propulsive efficiency hides the
shortfall: at 1,827 kW and 10.54 m/s the engine gives 173 kN of thrust, against the model's requirement
of 144 kN. With a propulsive coefficient of 0.55 the same 20.5 kn needs 2,759 kW (3,700 ihp), so the
coded 2,450 ihp is 1.5 times short in reality and the coded fuel is 30 per cent low. **This is the
clearest single example of the pattern: a power datum 30 per cent below the documented value passes the
movement test only because the engine overstates thrust.** `[DERIVED]`

## 7. The low-power craft

### 7.1 The horse boat

`BoatHorsesSingle` is 1 kW, `tractive_effort=30` kN, and pulls `BoxBoatBulk` (1 t hull, 17 t coal), so
the moving mass is 18.7 t. At 7 km/h (1.944 m/s) the physical model gives:

| Term | Force |
|---|---:|
| ITTC friction, S = 45.6 m², Re = 3.1 × 10⁷, Cf = 0.00250, form 1.20 | 259 N |
| Wave, Fr = 0.145, K = 0.0414 | 11 N |
| Air | 7 N |
| **Total** | **277 N** |
| Power at the towline | 538 W |

The 1 kW horse therefore has an 86 per cent margin at 7 km/h in deep water. In a shallow canal
(depth/draught about 2) the friction term rises by 30-50 per cent, giving 780-880 W, still inside
1 kW. **The horse boat passes the physical test.** With a `cf` of 25 the game drag adds 94 N to the
367 N of the game friction, but the declared `tractive_effort` of 30 kN dominates both.

The earlier study's "10 per cent margin" came from dividing 461 N by the *ideal* 1 kW / 1.944 m/s
= 514 N. The engine applies the declared 30 kN as a constant nominal force under the non-propeller
law, which is about 100 times the physical requirement. That 30 kN is a game device, not a measured
horse pull; the pakset must replace it. `[DERIVED; CODE]`

The maximum resistance each low-power craft can overcome with its stated power, at its coded speed,
is `P / v` in the ideal case and the engine's table value in the game:

| Object | Power | Coded speed | Ideal thrust `P/v` | Engine thrust at coded speed | Physical resistance at coded speed |
|---|---:|---:|---:|---:|---:|
| `BoatHorsesSingle` + `BoxBoatBulk` | 1 kW | 7 km/h | 514 N | 30,000 N | 277 N |
| `BoatHorsesFly` + `Flyboat` | 46 kW | 18 km/h | 9,200 N | 4,600 N | 4,400 N |
| `skiff-wherry` (12 passengers) | 2 kW | 3 km/h | 2,400 N | 200 N | ~10 N |

### 7.2 The fly boat: the real low-power failure

`BoatHorsesFly` is `power=46` kW, `speed=18` km/h, and pulls a 10 t `Flyboat` with up to 15 t of
cargo, so about 26.4 t. The physical model at 18 km/h (`Fr` 0.412) needs 22.2 kW, so the coded
46 kW is more than enough: **the object is internally consistent, and it is not physical.** Two horses
deliver about 1.5 kW at the towline. With 1.5 kW the model gives 9.4 km/h, which is the historical
fly-boat speed. The 46 kW is a stand-in for about 30 horses.

This is the one case where the low-power craft does fail a reality-based test, and the cause is not
the resistance model or the coded speed: it is that `power` on a bio object is a game quantity, not a
measured one. The same applies to the 26 sailing hulls, whose 70-1,450 kW values are wind stand-ins.

### 7.3 The conclusion for the low end

A physically correct model does **not** make the horse boats fail. It makes the 46 kW fly boat and the
26 sailing hulls fail the installed-power test, because their `power` is not an installed power. That
is a category error in the test, not a physical failure: sail and animal craft should be excluded from
the installed-power test and validated against the design speed and hull resistance with a nominal
force, which is a model parameter and needs no wind distribution. The limiting case for a single global
coefficient is therefore not the horse boat; it is the range of hull forms from a 0.65-block canal
boat to a 0.50-block ferry, which section 6.1's equivalent-coefficient spread of 26.7 to 1,131
describes.

## 8. The high-speed craft

The hovercraft and fast ferries are not displacement hulls and are outside the model of section 5.
The correct law for an air-cushion vehicle at cruise is aerodynamic drag plus cushion drag:

```
R ≈ 0.5 × ρ_air × Cd × A × V² + R_cushion(V)
P ≈ R × V, so P ∝ V³ and fuel per kilometre ∝ V²
```

For `HSS-1500` at 70 km/h (19.4 m/s) with a 126.6 m hull, `Fr = 0.55`; for `Incat112m` at 80 km/h
(22.2 m/s) with a 100 m hull, `Fr = 0.70`; for the `AP1-88` at 90 km/h (25 m/s) with a 25 m hull,
`Fr = 1.6`. All are beyond the displacement wall, and applying the displacement law to them produces
the meaningless coefficients in section 5.3. They are out of scope for the hull test but remain in
scope for the force curve and the charge.

One finding does belong here. `fuel_model` now selects the drag coefficient and its mass scaling,
not a speed exponent. `fuel_model = 2` (displacement hull) uses `water_resistance * (m/m_ref)^(2/3)`,
where `m` is the vessel displacement defined in section 9;
`fuel_model = 3` (non-displacement hull) uses `air_resistance` unscaled. Both charge work against
quadratic drag, so both give fuel per kilometre proportional to `V^2` at a fixed mass, which is the
hovercraft cruise relation. A hovercraft belongs on law 3, because its resistance is aerodynamic and
does not scale with displacement; the six petrol hovercraft on law 3 are correct, and the three diesel
hovercraft on law 2 should move to law 3. `[CODE; DERIVED]`

## 9. The multi-hull case

`adverse_summary_t::finalize` sums every hull's active coefficient when at least one vehicle declares
`water_resistance`; a pak without the key keeps the leading hull's coefficient. A tug with six
`TugBarge` hulls therefore accelerates against all six hull drags when the pak supplies
`water_resistance`. A pak that still relies on the fallback accelerates against one hull's drag.

Each barge displaces water independently, so its hull resistance adds in full. The consist
coefficient is

```
cf_consist = sum_i k_hull * displacement_i^(2/3)
```

and not `cf_lead`. The engine attributes displacement to each hull in consist order: a hull displaces
the live mass of itself plus every vehicle coupled behind it up to the next hull, so cargo carried by
the vehicles coupled behind a hull raises that hull's drag and the work-based charge. For a
`DieselTug` (40 t) with three loaded `TugBarge` hulls (27.5 t hull + 75 t cargo each, 307.5 t total):

| Speed | Lead-only drag at `cf = 25` | Sum of hull drags at `k_hull = 4.94` |
|---|---:|---:|
| 8 km/h (2.22 m/s) | 124 N | 1,888 N |
| 20 km/h (5.56 m/s) | 772 N | 11.8 kN |

At 20 km/h the error is 11.0 kN, which is 20 per cent of the 54 kN of thrust the installed power would
give at constant power, and 37 per cent of the 30 kN the force curve actually delivers at that speed
(the 10 m/s threshold of section 3.2 caps a 300 kW engine at 30 kN). The aggregation rule must be a sum
for water, not the leading value plus a fraction. `[CODE; DERIVED]`

The same consist also exposes the mass defect of section 4.3: `TugBarge` has `weight=27.5` and
`DieselBarge` has `weight=20`, but 117 holds have `weight=0`, so a consist assembled from holds has
payload without structure.

## 10. The brake force

`convoy_t::calc_min_braking_distance` uses `Frs`, the quadratic drag and the brake force:

```
const float32e8_t Ff = adverse.cf * vv;
const float32e8_t F = get_braking_force();
return (weight.weight / 2) * (vv / (F + Frs + Ff));
```

The brake force itself is `BR_WATER = 0.1` newtons per kilogramme (`convoy.cc`), that is 0.1 m/s² of
deceleration. For `MVBalmoral` at 700 t and 9.72 m/s the brake force is 70 kN and `Frs` is 13.7 kN,
giving 395 m without drag (the distance is independent of the mass, because both the inertia and the
brake force are proportional to it). Including the present `cf = 25` drag of 2.4 kN changes it to
386 m. Including the physical drag of 147 kN at that speed, from section 6.1, changes it to 143 m,
which the planner now predicts. `[CODE; DERIVED]`

## 11. The fuel link

The charge is the specific fuel consumption times the work. With `q` the fuel per kilometre, `F` the
resistance force and `d` the distance:

```
sfc = q_ref × 3600 / F_ref
fuel = sfc × F × d / 3,600,000 = q_ref × (F / F_ref) × d / 1000
```

At the reference condition `F = F_ref`, so the fuel per kilometre is exactly `q_ref`, the measured
burn: the reference reproduces the published figure by construction, with no free parameter. Off the
reference condition the fuel follows the physical resistance curve. `[DERIVED]`

The engine implements this link: the specific consumption is `q_ref * 3600 / F_ref`, where `F_ref` is
the same resistance function evaluated at `fuel_ref_weight` and `speed`, and the charge is that
specific consumption times the positive work from `convoy_t::calc_move`. The former separate water
law, which applied `(1 - alpha)` and a speed exponent, is deleted. The difference between a
friction-only law and the one force off the reference condition is the wave term's steeper rise; at
`SRInvicta`'s 24 to 21 knots the friction-only law predicted a 23.44 per cent saving and the measured
saving is 22-23.8 per cent (`New/ai/fuel/gate4-comparative-checks.md` section 5.4), so a
friction-dominated hull at `Fr` 0.3-0.4 is consistent with the measurement. A hull with a larger wave
share would show a larger saving.

Two conditions must still hold for the charge to reproduce the measured burns:

1. **The reference mass must be the movement mass at the reference load.** `q_ref` is defined at
   `fuel_ref_weight` and at `speed`; the movement force at that condition must use the same mass. For
   `MVBalmoral` the loaded movement mass is about 353 t (300 t hull, 500 passengers at 70 kg and 150
   mail units) against a `fuel_ref_weight` of 900 t; for `ClanLineSteamer` it is 320 t plus cargo
   against 13,870 t. Section 4.3 lists the 37 objects where the two differ by more than 20 per cent.
2. **The hull coefficient must be measured.** The charge now uses `water_resistance` and the
   displacement scaling, so the pakset must supply the coefficient and the reference displacement.

## 12. Does any boat fail, and why

### 12.1 The verdict

**Yes.** The failures fall into six classes.

| Class | Objects | What fails | Root cause |
|---|---:|---|---|
| Coded speed above the documented maximum, with a power that does not cover it | 3 (`MVBalmoral`, `PSComet`, `SeineNetterSteam`) | Cannot reach the coded speed under every assumption | `speed` field never audited; the Admiralty screen reads speed cubed and reports a power defect |
| Coded power below the documented power | 1 (`TSSKingEdward`, 2,450 ihp against 3,500 ihp) | Passes the movement test only because of the missing efficiency; fuel 30 per cent low | No rule in the re-audit for when the pakset power is authoritative |
| Coded speed at or beyond the hull-speed wall, waterline length estimated | 3 (`ClydeSteamer`, `TyneFerry`, `SeineNetterDiesel`) | Fails at the nominal assumption; the verdict depends on an estimated length | `speed` field never audited; no length datum |
| `power` is not installed power | 34 (26 sail, 8 bio) | The stated power is wind or muscle | Pakset has no wind or animal propulsion law |
| Movement mass below fuel reference mass | 37 of 123 fuelled | Movement and charge use different forces | `weight` is hull mass, not displacement; holds have zero mass |
| No waterline length | 123 fuelled | No per-boat physical check is possible | Pakset field missing |
| No propulsive efficiency | 123 fuelled | Thrust overstated by 1.5-2.2× | `get_force_summary` applies `power_output_ratio`, which the pakset leaves at 100 while `power` is shaft power |
| Force limit is not a bollard pull | 121 of 157 powered | Up to 78 per cent of rated power unavailable at the coded speed | `get_power_force_ratio` returns 10 for water; thrust is capped at `P/10` below 10 m/s until `tractive_effort` is supplied |

The eight classes have one common cause. **The water objects were built to a game convention, not to a
physical one, and the placeholder `air_resistance = 25.0` is the parameter that made the convention
work.** The engine now has a hull coefficient and a one-force charge; the remaining failures are the
data the convention hid. Until the pakset records the four quantities a hull law needs (waterline
length, displacement as distinct from hull mass, wetted surface or hull coefficient, and bollard
pull), no resistance law can be validated per boat, and any single coefficient is necessarily a
compromise across a 40-fold range.

### 12.2 What does not fail

The resistance model itself is not the cause. Every boat for which a documented maximum speed and a
documented installed power exist satisfies the model within its uncertainty once those two values are
used:

- `MVBalmoral` at 16.5 kn on 1,180 kW: ratio 1.00.
- `PSComet` at 5 kn on 3 kW: ratio 0.93.
- `SeineNetterSteam` at 9.5 kn on 75 kW: ratio 0.72.
- `TSSKingEdward` at 20.48 kn on 3,500 ihp (2,611 kW): ratio 1.06, a 6 per cent shortfall inside the
  uncertainty of the wetted surface and the propulsive coefficient.
- `ClydePuffer` at 8.1 kn on 75 kW: ratio 0.54.
- `SSGreatWestern`, `SSGreatEastern`, `SSGreatBritain`: ratios 0.38, 0.82, 1.13.
- The horse boat at 7 km/h on 1 kW: ratio 0.54.

The physics is not the problem. The data are.

## 13. The conditions for physically correct speeds

Every one of the following must hold for every powered water object. They are stated as conditions,
not as recommendations.

**Data conditions.**

1. **Speed.** `speed` equals the documented maximum speed the vessel reached in service, not a
   rounded or aspirational figure, and the source is recorded. This is the pakset's own convention:
   `New/ai/fuel/water-derivation.md` section 1.2 states that "the pakset `speed` is the maximum speed
   the ship can reach in the game".
2. **Power.** `power` equals the measured shaft or indicated power at that speed, converted at the
   stated factor (0.7457 kW per ihp), and the source is recorded. Where the engine is rated at a
   different speed, the rated power and the service power are distinguished.
3. **Displacement.** `weight` is the light displacement and the payload is the deadweight, so that
   the loaded mass equals the documented laden displacement. The fuel reference mass and the movement
   mass at the reference load are then the same number.
4. **Waterline length.** A new field holds the waterline length in metres, or a hull coefficient from
   which it is derived. `length` is not it.
5. **Hull form.** A block coefficient, or a per-object resistance coefficient, is recorded.
6. **Bollard pull.** `tractive_effort` holds the measured bollard pull, or the engine computes it from
   a named model parameter.

**Model conditions.**

7. **One force.** The movement and the charge read one resistance function
   `R(V, Δ, L, Cb) = R_f + R_w + R_a`, and the specific fuel consumption is derived from the measured
   burn and that function at the reference condition.
8. **One mass.** The mass that enters `R` is the mass that enters `F = m a` and the mass that enters
   the charge.
9. **A propeller curve for water.** The engine selects `min(F_limit, P / v)` for a screw or paddle
   craft and a constant `F_limit` for a non-propeller craft. `F_limit` is the declared
   `tractive_effort`, or `P / 10` from `get_power_force_ratio` when none is declared. Above the
   threshold the constant-power law applies.
10. **A propulsive efficiency.** The engine applies the mode's `power_output_ratio` between `power`
    and thrust, and `force_output_ratio` to the low-speed force. A pak that leaves both at 100 while
    `power` is shaft power over-drives every ship by `1/η`, which is 1.5 to 2.2.
11. **No truncation.** `get_effective_force_index_for_engine(const float32e8_t &, engine_t)`
    interpolates between the two adjacent whole-metre-per-second rows.
12. **The drag is in the brake.** `calc_min_braking_distance` includes `adverse.cf × v²`.

**Validation conditions.**

13. **The favourable bound.** For every displacement object, the model's force at the coded speed
    with η = 0.65 and the wetted surface reduced by 20 per cent must not exceed the force the engine
    delivers. A failure is a data error or an engine error, never a modelling approximation.
14. **The Admiralty test within type and speed regime.** Both the power and the speed must be the
    same pair (both maximum or both service); the coefficient is not applied across speed regimes.
15. **A propulsion-specific check.** Paddle steamers against the ihp/nhp ratio and the paddle
    efficiency; screw ships against the propeller law; hovercraft against aerodynamic drag with
    `P ∝ V³`; sail against the design speed and hull resistance, with a nominal force as a model parameter and no wind distribution; animal and oar craft against measured
    towline or oar power.

## 14. The decision and the sequence

### 14.1 The decision

The engine adopts **making water physical**. The choice below records the alternative that was
rejected; the remaining work is the data, not the model.

- **Option A, physical.** The engine has the hull law, the data conditions of section 13, and the
  charge derived from the same force. Cost: 157 objects of research and the new pak data. The engine
  changes in `get_power_force_ratio`, `get_force_summary`, `calc_move`, `calc_min_braking_distance`
  and the fuel path are implemented.
- **Option B, declared approximation.** Keep the game force, name `cf` and the 2-per-mille friction
  as model parameters, derive the charge from that force, and record the exception. Cost: the charge
  changes by the ratio between the two laws (the `MVBalmoral` charge falls by 39-54 per cent,
  [movement-resistance-study](movement-resistance-study.md) section 5.9), so the measured burns would
  no longer be reproduced. Option B also has to settle the propulsive efficiency of section 3.3.
- **The incoherent option**, two laws, is what the one-force change removes. The single-source rule
  forbids it.

**Option A is the implemented direction.** Option B fails the user's standard, because a ship that
accelerates against 20 kN and pays for 32-44 kN is not physical whatever the documentation says, and
because the measured burns would have to be abandoned.

### 14.2 The sequence, with cost and risk

| Step | Change | Cost | Risk | Why it must be in this position |
|---|---|---|---|---|
| 1 | Audit `speed` for all 157 powered objects against documented maxima | 157 values, research-heavy; no code | Low; changes timetables | The three failures are speed errors; nothing else can be validated first |
| 2 | Add waterline length and hull coefficient to the pak format and fill 123 objects | New field, format version bump, 123 values | Medium; pak-format change | The hull law cannot be evaluated without it |
| 3 | Fix `get_power_force_ratio` for water, the speed sampling in `get_force_summary` and the propulsive efficiency (implemented) | Done in the engine; the pakset values remain | Medium; every ship accelerates differently | Must precede the hull law, or the law will be calibrated against a wrong force curve |
| 4 | Correct `weight` to light displacement for the 37 objects | 37 values, some research | Medium; changes acceleration and gradient response | Must precede the fuel link |
| 5 | Replace `cf` with the hull law and the consist sum | ~40 lines, one cached coefficient | High; the form of the resistance changes | The core change |
| 6 | Add `cf × v²` to `calc_min_braking_distance` | 1 line | Low | Must ship with step 5 |
| 7 | Derive the sfc from the measured burn and the movement force (implemented; the separate water branch is deleted) | Done in the engine | Medium; the charge follows the new force | Last, because it depends on all of the above |

Steps 1 and 2 are research and data and can proceed in parallel with any remaining engine work. Steps
3, 5, 6 and 7 are implemented: the water law, the drag aggregation, the brake term and the one-force
charge. Step 1 (the speed audit), step 2 (the hull data) and step 4 (the mass correction) remain
pakset work, and the computed hull coefficient still has to be filled for every object.

The performance cost is negligible: the hull coefficient is one cached multiply and one add per time
slice per water consist, as [movement-resistance-study](movement-resistance-study.md) section 4.3.4
already establishes.

### 14.3 What must not be done

- Do not write a computed mid-speed or mid-load resistance into `air_resistance` for the whole fleet
  to make the speeds come out. That is the error the pakset's `AGENTS.md` records for the 2026-12-03
  air pass and forbids.
- Do not apply a single global `cf`. The equivalent coefficient ranges from 26.7 to 1,131 for the 50
  objects where it is positive; any single value fails most of the fleet.
- Do not change `power` to make the Admiralty coefficient land in its band while the speed stays
  wrong. That is what produced the three failures.

## 15. Open questions

1. **What was `MVBalmoral`'s original 1949 machinery rating?** The 2003 Grenaa engines are 1,180 kW;
   the Newbury Sirron rating is not in the sources read. The object's service life is 1949-1968, so
   the original rating is the right datum.
2. **What is the documented maximum speed of a 95 t steam seiner of 1864?** The 9.5 kn used here is a
   type value, not a measurement.
3. **What is the true ihp/nhp ratio for the 1899 Waverley's compound diagonal engine?** The friction
   term alone at η = 0.55 needs 1,531 ihp; the re-audit's conversion gives 1,216 ihp.
4. **What is the wetted surface of a fine paddle hull?** The `2.5√(∇L)` estimate may over-predict by
   15-25 per cent; a lines plan would settle it.
5. **Which speed should a ship object carry: service or maximum?** The pakset convention is maximum,
   but the fuel figures were derived at the coded speed and would change if it were corrected.
6. **Should the three diesel hovercraft move to `fuel_model = 3`?** The coefficient selection says
   yes: a hovercraft is non-displacement and its drag is aerodynamic, so it takes `air_resistance`
   unscaled. The six petrol hovercraft are already on law 3.
7. **What is the bollard pull of each powered vessel?** No water object records one except the
   horse boat, and its 30 kN is a game device.
8. **How should sail thrust be modelled?** A wind distribution and a sail area, or a declared game
   abstraction, are the two coherent answers; the present 70-1,450 kW `power` values are neither.
9. **When is the pakset power authoritative and when is it wrong?** `TSSKingEdward` keeps 2,450 ihp
   against a documented 3,500 ihp while the Brunel ships were corrected to their documented figures.
   The rule needs to be stated before the next power pass.

## 16. Provenance

| Item | Source | Tag |
|---|---|---|
| Force and power tables, output ratios, water propeller and non-propeller laws, interpolation, global factors | `descriptor/vehicle_desc.cc`, `vehicle_desc_t::loaded`, `get_effective_force_index_for_engine`; `convoy.h`, `power_index_to_power`; `simconvoi.cc`, `convoi_t::get_force_summary` | CODE |
| `tractive_effort` and `weight` of the horse boat | `New/boats/boat-horse.dat` | CODE |
| Gear and output-ratio conversion 64 = 1.0 | `descriptor/writer/vehicle_writer.cc`; `descriptor/vehicle_desc.h`, `GEAR_FACTOR` | CODE |
| Water drag aggregation, brake term, one-force charge | `convoy.cc`, `adverse_summary_t`, `calc_resistance_force`, `calc_min_braking_distance`; `simconvoi.cc`, `convoi_t::get_fuel_step`; `vehicle/vehicle.cc`, `calc_fuel_consumption` | CODE |
| Water friction and gradient | `vehicle/water_vehicle.cc:179-197`; `vehicle/vehicle.cc:2221-2230` | CODE |
| 345 objects, 157 powered, 123 fuelled, 117 zero-mass holds | `parse_boats.py` over `New/boats/**.dat` | CODE / DERIVED |
| 32 power rewrites, 17 `ESTIMATE` | `New/ai/fuel/water-reaudit.md` §3.1; `# PHYSICS:` comments | CODE |
| Admiralty bands and the three flagged vessels | `New/ai/fuel/water-reaudit.md` §1, §3.3 | STATED |
| `MVBalmoral` dimensions, tonnage, 1,180 kW, 17 kn / 12 kn | [National Historic Ships](https://www.nationalhistoricships.org.uk/register/128/balmoral); [The Balmoral specification](https://www.thebalmoral.org.uk/specification/); [MAIB report 14/2005](https://assets.publishing.service.gov.uk/media/547c70ab40f0b602440000bf/Balmoral.pdf) | STATED |
| `PSComet` dimensions, 3-4 nhp, 5-7 kn | [PS Comet](https://en.wikipedia.org/wiki/PS_Comet); [Grace's Guide](https://www.gracesguide.co.uk/PS_Comet) | STATED |
| `TSSKingEdward` dimensions, 650 t, 3,500 ihp, 20.48 kn | [TS King Edward](https://en.wikipedia.org/wiki/TS_King_Edward), citing Parsons (1911) and Denny's 1901 trial records | STATED |
| `PSWaverley2`, `RMSColumba`, puffer, Brunel ship data | `New/ai/fuel/water-reaudit.md` §3.3, §5, citing the articles listed there | STATED (secondary) |
| ITTC-57 line and form factor | ITTC Recommended Procedure 7.5-02-02-01, 1957 line; formula as stated in section 2 | STATED |
| Wetted-surface formula and `K = 0.0330` | `hull_model.py`, calibrated on `MVBalmoral` | DERIVED |
| All ratios, favourable-bound values, brake distances, multi-hull sums | `fleet.py`, `named.py`, `table.py` | DERIVED |

The theory-of-mind audit was performed on this document. It found and corrected six faults. Four were
in the text: the undefined "floor test" and "ceiling test" (replaced by the favourable bound and the
nominal bound, defined in section 2); the undefined "Admiralty coefficient" (now defined in section 2);
the ambiguous phrase "the engine gives 70 kN" (now stated as the force at the coded speed from the
interpolated table); and the earlier study's "10 per cent margin" for the horse boat, which section 7.1
shows to depend on the ideal `P/v` force rather than the declared nominal force. Two were in the
analysis itself: the first draft compared a required force divided by the propulsive coefficient with
a delivered force, which overstated the requirement by `1/η` and produced a list of eight boats that
the engine, not the hull, was said to defeat; and the first draft omitted the missing propulsive
efficiency of section 3.3, which is the reason the placeholder coefficient appeared to work. Both are
corrected in the tables above.
