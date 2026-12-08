---
status: draft
verified: engine ex-15 @ 39db47c223 plus the working tree; pakset `New` @ 2e423538d plus the working tree
---
# Movement resistance: the cost, benefit and extent of the seven corrections

**Covers**: `convoy.cc`, `convoy.h`, `simconvoi.cc`, `simconvoi.h`, `vehicle/vehicle.cc`,
`vehicle/vehicle.h`, `vehicle/water_vehicle.cc`, `vehicle/air_vehicle.cc`,
`descriptor/vehicle_desc.cc`, `descriptor/vehicle_desc.h`, `dataobj/settings.cc`, `simworld.cc`,
`simdepot.cc`, `gui/convoi_detail_t.cc`, `gui/convoi_info_t.cc`,
`gui/components/gui_convoy_assembler.cc`, `gui/vehicle_detail.cc`, `script/api/api_convoy.cc`, and
the pakset census described in section 4.

This note records the analysis behind the seven corrections in
[movement-resistance](movement-resistance.md) section 2. The one-force package is implemented in the
working tree; the governing model is [one-force-design](one-force-design.md). For each correction the
note states the analysis and the implemented position. Sections that describe code predating the
package remain analysis of the starting point and are not a description of the current engine.

The note answers one question for each of the seven corrections: what the code did, who reads the
result, what the correction changes, what it costs, how far the change reaches, and whether it should
be made now. The force balance itself is described in
[movement-resistance](movement-resistance.md); the single-source rule that motivates the work is
[single-source-of-truth](single-source-of-truth.md); the physics identity test is
[physics-identities](physics-identities.md); the drag aggregation specification is
[consist-drag](consist-drag.md); the charge that must stop computing its own force is
[charge-method](charge-method.md). The vehicle, consist and fuel-charge overview is
[vehicles-and-convoys](../vehicles-and-convoys.md); the threading and determinism constraints are
[sync-and-determinism](../sync-and-determinism.md).

## 1. The answer in one page

The seven items are numbered as in [movement-resistance](movement-resistance.md) section 2: item 1
rolling aggregation, item 2 the waytype base friction, item 3 the water hull law, item 4 the
aircraft drag and lift law, item 5 the gradient, item 6 the three aggregations, and item 7 the drag
aggregation.

1. **The performance fear is largely unfounded.** Every correction except the aircraft
   induced-drag term adds or removes a handful of integer operations inside loops that already run
   once per vehicle per tile crossing or once per frame per consist. The measured cost of the two
   summary functions that would change is 0.076 per cent and 0.135 per cent of frame time
   ([performance](../performance.md) section 4). No correction other than the aircraft induced-drag
   term can move frame time by a measurable amount. That term is the only one that could change an
   algorithm (the closed-form cubic speed solve), and even it affects only a window or the legacy
   fuel-charge path, because every aircraft in the pakset uses the work-based charge.

2. **The behavioural risk falls into three groups.** The first group is the drag aggregation
   (item 7), which changes the force on every multi-vehicle land consist, and the water and aircraft
   drag laws (items 3 and 4), which change the form of the resistance. The second is item 2, which
   changes the fuel charge and the per-kilometre cost by adding the way base that the movement already
   carried. The third is the gradient (item 5), which already encodes a deliberate, undocumented
   scaling of the map's steep tile geometry; replacing it with the geometric grade would make many
   existing lines unclimbable.

3. **Three corrections are definite defects.** The arithmetic mean (item 1), the lead-only drag
   (item 7) and the three incompatible aggregations (item 6) are wrong by the engine's own
   definitions, not matters of taste. Item 2 is a definite defect in the fuel charge: the charge and
   the reference derivation omitted the way base that the movement force includes. Two are model
   choices: the water hull law (item 3) and the aircraft drag law (item 4), settled by
   [one-force-design](one-force-design.md). One is an accepted approximation: the gradient ramp
   (item 5).

4. **The cheapest correct fix is smaller than the full set suggests.** Keeping
   `adverse_summary_t::fr` a *coefficient* and making it the mass-weighted mean, rather than turning
   it into a force, leaves `convoy_t::calc_max_weight`, `convoy_t::calc_max_starting_weight` and
   every GUI preview working unchanged. That is about ten lines in two functions plus one cache key.

5. **The expensive part is data, not code.** The pakset has 3,793 vehicle objects. Of them, 1,541
   carry `rolling_resistance` and 817 carry `air_resistance`; water carries neither. Converting the
   road drag table from the increment convention to standalone drag areas, and deriving physical
   rail drag for 2,327 track objects, is a larger task than every engine change in this note
   combined.

6. **Item 2 and item 7 both raise the land charge, and they are one change.** The way base is
   additive, so including it in the charge raises the reference force. On the Class 91 that takes
   check 6, the Class 91 service, from 0.53 to about 0.78. The per-medium drag rule raises the force
   further wherever a trailing vehicle carries a drag coefficient. Both act in the same direction,
   toward the measurement, and the one-force package applies both together.

7. **Water and air use their physical law in the movement.** The movement model carries a per-hull
   `water_resistance` for displacement hulls and a mass-scaled `air_resistance` for aircraft. The
   charge reads the same force, so the water and air fuel are no longer evaluated against a
   placeholder. This is the one-force rule applied to every medium, not an exemption for water or
   air.

## 2. Terms, units and tags

### 2.1 Terms

The **engine** is the checked-out `simutrans-extended-sources` tree. The **pakset** is the separate
data repository `PakBritain sources/New`: the `.dat` and `.png` files that makeobj compiles into the
`.pak` files the engine loads.

A **consist** is the set of coupled vehicles the engine drives as one unit. The user interface calls
it a consist; the C++ identifiers and file names use the historic word **convoy** (`convoi_t`,
`convoy_t`, `simconvoi.cc`). This note uses "consist" for the object and keeps the code names as they
are.

**The movement model** is the code that accelerates the consist: `convoy_t::calc_move` and every
function that reads the same force. **The charge** is the fuel charge computed by
`vehicle_t::calc_fuel_consumption` and the force it reads. The requirement that both read one
resistance force is called the **one-force rule** in this note. The rule is implemented: the charge
reads `convoi_t::fuel_step_t::work`, computed from `convoy_t::calc_resistance_force`.

**`simuconf.tab`** is the configuration file the engine reads at start-up, in the pakset's `config/`
folder. A **model parameter** is a coefficient of the model rather than a measurement of the world;
the single-source rule allows such a parameter only when it is named as one and kept out of a
physical field.

A **waytype** is the kind of way a vehicle runs on. The checked-out pakset uses seven: `track`,
`narrowgauge_track`, `tram_track`, `maglev_track`, `road`, `water` and `air`.

**Rolling resistance** is the force that opposes motion when a wheel or hull moves over its
support, excluding aerodynamic drag and gravity along a slope. The engine stores it as a
dimensionless **coefficient** `fr` in `vehicle_desc_t::rolling_resistance`, in units of
ten-thousandths: a stored 13 is `fr = 0.0013`. The rolling force is `fr × m × g`, where `m` is mass
in kilogrammes and `g` is gravitational acceleration, 9.80665 m/s².

**Air resistance** is stored as a **drag coefficient** `cf` in `vehicle_desc_t::air_resistance`, in
units of hundredths of a newton per metre per second squared: a stored 306 is `cf = 3.06`, and the
drag force at speed `v` is `cf × v²`. `cf` is related to the drag area `CdA` by
`cf = 0.5 × rho × Cd × A = 0.6125 × CdA` at air density `rho = 1.225 kg/m³`. **`CdA`** is the drag
coefficient multiplied by the frontal area, in square metres.

**Per mille** means one part in a thousand. A gradient of 50 per mille is a rise of 50 metres per
kilometre, or 5 per cent.

**`float32e8_t`** is the engine's fixed-point number type (`utils/float32e8_t.h`): a 32-bit
significand, a 10-bit exponent and a sign. Its multiply and divide truncate. It is used in the
physics path because it is integer-only and therefore identical on every machine, unlike
`double`, whose library functions may differ between compilers and platforms
([sync-and-determinism](../sync-and-determinism.md) section "Floating-point rules").

A **tile** is the map square. The pakset sets `meters_per_tile = 125` and `tile_height = 8`
(`New/config/simuconf.tab`). A **tile hop** is one move of a vehicle from one tile to the next; it
happens when the vehicle's within-tile step counter passes the tile boundary, not on every frame.
A **vehicle step** is 1/256 of a tile, 0.4883 m at the pakset's scale. A **tick** is the smallest
simulation time unit. A **frame** is one call to `karte_t::sync_step`; at the default 25 frames per
second and time multiplier 16 a frame is 40 ticks, about 0.22 s
([gate4-comparative-checks] in the pakset workspace,
`New/ai/fuel/gate4-comparative-checks.md`, section 2.2).

A **worker thread** is one of the threads a `MULTI_THREAD` build uses for route finding;
`MULTI_THREAD` is the compile-time option that enables them (`convoi_t::threaded_step`). A worker
reads the consist summaries but must not write the shared cache; the lazy getters return
thread-local temporaries while `convoy_summary_compute_thread_local` is set (`convoy.h:108-120`,
`convoy.cc:34-37`, `simconvoi.cc:1995-2019`).

A **descriptor** is the in-memory description of one pakset object, read from a `.dat` file and
compiled into a `.pak` by makeobj. A **pak** is the compiled set of descriptors and images a game
loads. A **descriptor checksum** is the hash of descriptor fields that network peers compare to detect
a pakset mismatch.

A **depot** is the building where vehicles are bought, sold, coupled and stored. A **line** is a
named group of consists that share a schedule. A **schedule** is the ordered list of stops and
waypoints a consist serves. A **delivery cost** is the money charged for carrying goods or
passengers between two points; it is computed in `vehicle_t::get_delivery_cost` from the per-km
running cost and the per-km fuel cost.

**Specific fuel consumption**, abbreviated **sfc**, is the fuel burned per unit of mechanical work.
The engine uses a measured `fuel_per_kwh`, in grammes, millilitres or watt-hours per kilowatt-hour
depending on the fuel, or derives the same quantity from a measured `fuel_per_km` at a reference
speed and mass through the one resistance force
(`vehicle_desc_t::get_specific_fuel_consumption`).

**Zero-lift drag** is the aerodynamic drag of an aircraft at the lift coefficient that supports no
weight; **induced drag** is the additional drag caused by producing lift, and it rises as speed
falls for a fixed mass. An aircraft's total drag is approximately the sum of the two.

The **eighteen comparative checks** are the eighteen measured fuel-consumption cases in the pakset
document `New/ai/fuel/gate4-comparative-checks.md` section 4. Each check reports the model divided by
an independent measurement. The present engine passes checks 15, 16 and 17 of the eighteen (section
4.2 of that document).

### 2.2 Units and conversions

- Speed: internal vehicle-speed units are 64/5 times km/h (`simunits.h:134-140`). The physics uses
  metres per second through `kmh2ms` and `ms2kmh`.
- Mass: the pakset `weight` key is in tonnes; `vehicle_t::get_total_weight()` returns kilogrammes.
- Force: newtons. Power: watts in the physics, kilowatts in the pakset.
- `float32e8_t` operations truncate, so two algebraically equal formulas can differ in their last
  bits. Every comparison in this note between a "present" and a "corrected" value is therefore an
  estimate, not a bit-exact prediction.

### 2.3 Tags

Claims verified against the checked-out code carry `[CODE ex-15 @ 95dcd9caa5]`. Figures taken from
the recorded probe run carry `[EXECUTION-VERIFIED:2026-12-04]` and name the pakset document that
records them. Arithmetic worked in this study from `[CODE]` values and stated assumptions carries
`[UNVERIFIED]`, because it has not been run through the engine; the inputs and the formula are
stated so that the reader can reproduce it. Nothing in this note is a measurement made by this
study: no build was modified, and no probe was run.

## 3. The force balance as it stands

### 3.1 The one force expression

`convoy_t::calc_move` (`convoy.cc:349-549`) accelerates the consist against

```
F_resist = g × (adverse.fr × weight.weight_cos + weight.weight_sin) + adverse.cf × v²
```

at `convoy.cc:368` (the `Frs` term) and `convoy.cc:442-443` (the `Ff` term subtracted from the
tractive force). `Frs` is the code's name for the rolling-plus-slope force and `Ff` for the
aerodynamic drag force. `weight.weight_cos` is the sum of each vehicle's mass times the cosine of its
slope angle; the code sets it equal to the total mass (`convoy.cc:182`, `simconvoi.cc:10548`),
because the cosine is approximated as one. `weight.weight_sin` is the sum of each vehicle's mass
times its `vehicle_t::get_frictionfactor()` divided by 1000 (`convoy.cc:164-184`), and
`get_frictionfactor()` returns `vehicle_t::current_friction` (`vehicle.h:796`), the per-vehicle
accumulator computed by `vehicle_t::calc_drag_coefficient` (`vehicle.cc:2236-2295`).

`adverse.fr` is the mass-weighted mean of the per-vehicle `rolling_resistance`
(`adverse_summary_t::add_vehicle` accumulates `fr_numerator += rolling_resistance × mass`, and
`adverse_summary_t::finalize` divides by `mass_sum`). `adverse.cf` is the consist's active quadratic
drag coefficient: `active_drag_coefficient` selects one coefficient per vehicle from the vehicle's
fuel model, and `adverse_summary_t::finalize` aggregates it with one rule per medium. `weight_sin`
contains the way base resistance from `get_friction_of_waytype`, the gradient ramp and the curve term
that `vehicle_t::calc_drag_coefficient` accumulates into `vehicle_t::current_friction`.

The same expression is used, with different arguments, by:

- `convoy_t::calc_max_physical_speed`, which solves for the highest speed at which continuous power
  equals resistance power;
- `convoy_t::calc_max_speed`, the lower of that and the vehicles' nominal maximum;
- `convoy_t::calc_acceleration` and `convoy_t::calc_speed_holding_force`;
- `convoy_t::calc_min_braking_distance`, which includes the rolling-and-slope force and the drag;
- `convoy_t::calc_max_weight` and `convoy_t::calc_max_starting_weight`, which divide by
  `(adverse.fr + way base + gradient)`;
- `convoy_t::calc_move`'s long-frame shortcut, which caps the target speed with `calc_max_speed` when
  a frame covers 1,800 s or more of simulation time;
- `vehicle_t::calc_fuel_consumption`, which reads `convoi_t::fuel_step_t::work` computed from this
  force.

### 3.2 The summaries, their caches and their lifetimes

`adverse_summary_t` holds `cf`, `fr`, `br` (a brake-force factor) and `max_speed`
(`convoy.h:161-176`). It is a member of `convoy_t` (`convoy.h:282`) and is recomputed lazily by
`lazy_convoy_t::validate_adverse_summary` (`convoy.h:505-511`) when the `cd_adverse_summary` bit of
`is_valid` is clear. It is invalidated by `invalidate_adverse_summary` (`convoy.h:499-502`), which
also clears `cd_weight_summary`, `cd_braking_force` and `cd_max_physical_speed`.
`convoi_t::must_recalc_data` (`simconvoi.h:1531`) calls that invalidation, and
`vehicle_t::hop` calls `must_recalc_data` on every tile hop (`vehicle.cc:2005`), as do
`reposition_vehicle` (`vehicle.cc:1847`) and `set_layout_position` (`vehicle.cc:1870`).

`weight_summary_t` holds `weight`, `weight_cos`, `weight_sin` and five fuel-model fields
(`convoy.h:196-239`). It is recomputed by `convoi_t::update_weight_summary`
(`simconvoi.cc:10512-10560`) or `existing_convoy_t::update_weight_summary` (`convoy.cc:709-717`)
when `cd_weight_summary` is clear. The `existing_convoy_t` version calls
`weight_summary_t::add_vehicle(const vehicle_t &)` (`convoy.cc:186-191`, `convoy.cc:715`), which sets
only `weight`, `weight_cos` and `weight_sin`; it leaves the five fuel-model fields at their cleared
values. `existing_convoy_t` has no instantiation in the checked-out tree (section 4.1.1), so that
does not affect the running game, but it is a second, incomplete weight summary that a future use of
the class would expose.

Neither summary is saved. `convoi_t::rdwr` (`simconvoi.cc:5080` onward) writes the vehicle list,
speed, state, route, schedule and counters; it does not write `adverse` or `weight`, and `is_valid`
is initialised to zero by the `lazy_convoy_t` constructor (`convoy.h:636-639`). On load the
summaries are therefore recomputed on first use.

`vehicle_t::current_friction` is *not* saved either. The constructors initialise it to 4
(`vehicle.cc:1560`, `vehicle.cc:1625`), and `vehicle_t::rdwr_from_convoi` saves
`previous_direction` (`vehicle.cc:3021`) but not `current_friction`. Until the first `hop` after a
load, every vehicle therefore contributes a 4-per-mille term to `weight_sin`, whatever its waytype.
For a 500 t rail consist that is 19.6 kN of spurious resistance instead of 4.9 kN for the first
frame or frames.

`convoy_t::fuel_step_t` (`convoy.h:250-258`) holds the work, distance, duration, midpoint speed and
braking flag of the most recent `calc_move`. It is a per-frame transient, overwritten on the next
move, and not saved.

`vehicle_t::fuel_remainder_milli[]` and `fuel_used_this_trip` *are* saved
(`vehicle.cc:3483-3520`), so the thousandths carried across a save are preserved.

### 3.3 What the history shows

The git history distinguishes a tuning decision from an accident in the following places.

- The waytype constants `FR_TRACK = 0.0051` and `FR_ROAD = 0.015` were superseded by the per-vehicle
  `rolling_resistance` field, added in `464e6a66a3` (2011-10-15) and made the sole source in
  `296181fcfc` (2011-10-30). The source comment on the old constant says "should be 0.0015, but for
  game balance it is higher" (`convoy.h:92-93` as commented text). The per-vehicle field's default
  for track is 15 ten-thousandths, 0.0015 (`vehicle_desc.h:1489-1490`), so the field was introduced
  as the *full* physical coefficient, replacing a deliberately inflated tuning value.
- The first per-vehicle version assigned `fr` from the last vehicle added (`464e6a66a3`). Commit
  `296181fcfc` (2011-10-30) changed it to a sum divided by the vehicle count, with the message
  "Fixed: calculate average fr from all vehicles of the convoy." The mean was therefore a repair for
  an overwrite bug inside a design that treated `fr` as one coefficient applied to the total mass.
  It was never a mass-weighted quantity.
- `get_friction_of_waytype` and the flat-tile decay were already present before the per-vehicle
  field: `current_friction` has been initialised to the waytype base since at least 2011
  (`git show 143201d1c5a^:vehicle/simvehikel.cc`, `calc_drag_coefficient`). The base was therefore
  part of `weight_sin` before the per-vehicle coefficient existed. The per-vehicle field is the
  vehicle's own coefficient and the base is the way's own coefficient; the two are additive by
  design. The base is a model parameter, not a second copy of the vehicle coefficient.

The gradient ramp's constants were introduced as a deliberate approximation. The code comment at
`vehicle.cc:2270-2272` calls the road values a "HACK" adopted because road vehicles stalled on
hills, and states that hills are assumed "less steep for road vehicles as for anything else". The
ramp is therefore a tuning decision, not an accident, although it is not documented as a model
parameter and its memory (the 13-per-mille flat decay) is not described anywhere.

## 4. The seven items

Each item below follows the same order: current code path, consumers, behaviour impact,
performance, extent, implementation cost and risk, benefit, recommendation.

The worked examples use these checked-out pakset values:

| Case | Formation | Mass | Speed | `fr` per vehicle | `cf` lead / trail |
|---|---|---:|---:|---|---|
| Rail | `BR-Class91` + 9 × `BR-Mk4-TSO` + `BR-Mk4-DVT` | 487.0 t tare, 533.6 t loaded | 225 km/h | 0.0013 each | 1.08 / 1.60 each |
| Road | `LeylandDAF95Artic` + `LargeArticTrailerBulk` | 40.0 t (12 t + 28 t) | 85 km/h | 0.0055 / 0.009 (default) | 2.59 / 0.61 |
| Tram | `feltham` | 24.5 t (20 t + 64 passengers at 70 kg) | 65 km/h | 0.006 (default) | 1.60 (default) |
| Water | `MVBalmoral` | 300 t tare, 900 t laden | 35 km/h | 0.001 (default) | 25.0 (default) |
| Air | `airbus-a320` | 42.6 t tare, 56 t fuel reference | 828 km/h | 0.001 (default) | 1.00 (default) |

The figures are `[CODE ex-15 @ 95dcd9caa5]` for the code and
`[CODE New @ 2e423538d]` for the pakset values. All derived forces and powers below are
`[UNVERIFIED]`: they use the engine's formulas with `g = 9.80665` and the stated masses.

### 4.1 Item 1: rolling resistance is averaged, not mass-weighted

#### 4.1.1 Code path at the starting point

| Site | What it does |
|---|---|
| `convoy.cc:145` | `adverse_summary_t::add_vehicle(const vehicle_desc_t &b, bool is_leading)` adds `b.get_rolling_resistance()` to `fr`. |
| `convoy.cc:583` | `potential_convoy_t::update_adverse_summary` divides `fr` by the vehicle count. |
| `convoy.cc:693` | `existing_convoy_t::update_adverse_summary` divides `fr` by the vehicle count. |
| `simconvoi.cc:10497` | `convoi_t::update_adverse_summary` divides `fr` by the vehicle count. |
| `simconvoi.cc:10540` | `convoi_t::update_weight_summary` computes `weight.fuel_rolling += fr_i × kgs_i`, the correct mass-weighted sum, for the fuel charge. |

The value is cached in `adverse.fr`, invalidated by `invalidate_adverse_summary` (`convoy.h:499-502`),
and recomputed on the next `get_adverse_summary()`. It is not saved.

The `existing_convoy_t` implementation (`convoy.cc:682-695`) is compiled but has no instantiation in
the checked-out tree: the only references outside `convoy.h`/`convoy.cc` are a comment in
`convoi_t::calc_acceleration` (`simconvoi.cc:1133`) and a stale comment in
`gui/convoi_detail_t.cc:1888`. Its parallel implementation is nevertheless a consistency
obligation, because a later change that starts using the class would otherwise reintroduce the
mean.

#### 4.1.2 Consumers

| Consumer | How it reads the value |
|---|---|
| Movement acceleration | `convoy_t::calc_move` `Frs` at `convoy.cc:368`; also `calc_speed_holding_force` (`convoy.h:278`). |
| Top speed | `convoy_t::calc_max_physical_speed` `Frs` at `convoy.cc:197`. |
| Braking distance | `convoy_t::calc_min_braking_distance` `Frs` at `convoy.cc:293`. |
| Hill speed | The equilibrium speed of `calc_move` on a gradient; no separate function. |
| Maximum pullable weight | `convoy_t::calc_max_weight` and `calc_max_starting_weight` (`convoy.cc:264`, `convoy.cc:270`). |
| Fuel charge | `vehicle_t::calc_fuel_consumption` reads `convoi_t::fuel_step_t::work`, which is computed from the force that uses `adverse.fr`. |
| Depot and purchase screens | `simdepot.cc:1885-1890`, `gui/components/gui_convoy_assembler.cc:1073-1080`, `gui/convoi_detail_t.cc:261-264`, `gui/vehicle_detail.cc:363-370`. |
| GUI force chart | `gui/convoi_detail_t.cc:1957-1978` reads `cnv->get_adverse_summary().fr`. |
| GUI consist summary | `gui/components/gui_convoy_assembler.cc:2670`, `2813-2824`, which divides `get_resistance_summary()` by the vehicle count to display an average. |
| "Can this consist move?" | `convoi_t::is_unpowered` (`simconvoi.cc:6539-6542`) returns true when `calc_max_speed` is zero; called at depot start (`simdepot.cc:1865`, `simdepot.cc:2983`). |

The recorded average speed used by timetables (`CONVOI_AVERAGE_SPEED`) and the line planner's
nominal top speed (`simline_t::get_min_top_speed_kmh`, `simline.cc:1133-1138`) do not read the
resistance directly. The engine has no computer player that plans lines; the planning consumers are
the player's tools, which read nominal and recorded speeds.

#### 4.1.3 Behaviour impact

The arithmetic mean in `adverse.fr` is correct only when every vehicle has the same `fr`. The
pakset's declared values span
0.0010 to 0.0182, so mixed consists are affected. The error is not a constant bias: it changes sign
with the load distribution.

Rail, tram, water and air are mostly unaffected because vehicles within a consist usually share a
coefficient. The pakset's track values are 0.0010 to 0.0066, with 464 objects at 0.0013, 187 at
0.0019 and 65 at 0.0018. An 80 t steam locomotive at 0.0019 with eight 40 t coaches at 0.0013 gives
a mean of 0.0016 against a mass-weighted 0.0014, an overstatement of about 13 per cent of the rolling
force.

Road is the significant case. A 40 t combination of a 12 t tractor at 0.0055 and a 28 t trailer at
the 0.009 default has a mean of 0.00725 and a mass-weighted value of 0.00795. The mean understates
the rolling force by 9 per cent:

```
mean:          0.00725 × 40,000 × 9.80665 = 2,844 N
mass-weighted: 0.00795 × 40,000 × 9.80665 = 3,118 N
```

With the payload on the tractor instead (33 t at 0.0055 + 7 t at 0.009), the mean overstates by 18
per cent. Two loadings with the same total mass therefore produce the same mean but different true
rolling resistance, which the mean cannot express. That is a qualitative defect, not only a
magnitude error.

The direction of the fix is to raise the road combination's rolling force by 9 per cent in the
payload-on-trailer case and lower it by 18 per cent in the payload-on-tractor case. The fuel charge
already uses the mass-weighted value, so the fix also removes a divergence between the charge and
the movement that exists today on every mixed road combination.

#### 4.1.4 Performance impact

`update_adverse_summary` runs once per summary invalidation, which is at most once per vehicle per
tile hop. The change replaces one add per vehicle plus one divide per summary with one multiply and
one add per vehicle plus one divide per summary. That is two extra `float32e8_t` operations per
vehicle per tile crossing. A ten-vehicle consist crossing one 125 m tile every few seconds adds a
few dozen operations per second. The measured cost of the neighbouring
`convoi_t::update_weight_summary`, which does more work per vehicle, is 0.076 per cent of frame time
([performance](../performance.md) section 4) `[EXECUTION-VERIFIED:2026-12-03]`. The delta is below
the measurement's resolution. `[UNVERIFIED]`

The one place where the change can produce a wrong answer rather than a slightly different one is the
`calc_max_physical_speed` cache. `convoi_t::calc_max_physical_speed`
compares only `weight.weight`, `weight.weight_cos` and `weight.weight_sin` with the cached summary
(`simconvoi.cc:10447-10453`). A mass-weighted `fr` depends on the per-vehicle mass distribution, so
two loadings with the same total mass and the same `weight_sin` can produce different `fr` and the
same cache key. The key must include the rolling numerator (or the computed `fr`). Without that, the
top speed, the acceleration preview and the legacy fuel charge can use a stale value after a load
shift between vehicles of different `fr`.

#### 4.1.5 Extent

- 1,541 of 3,793 vehicle objects declare `rolling_resistance`; the rest take the waytype default
  (`descriptor/vehicle_desc.h:1484-1504`).
- By waytype: 814 track, 648 road, 73 narrow gauge, 6 tram. No water or air object declares it.
- Every multi-vehicle consist whose vehicles do not all share a coefficient is affected. That is
  routine for road combinations and possible for mixed rail, tram and narrow-gauge formations.
- No savegame, network or pak-format change. The quantity is recomputed on load; the descriptor
  checksum covers `rolling_resistance` only coarsely (see item 2, section 4.2.5).
- No pakset recalibration: the field's meaning does not change.

#### 4.1.6 Implementation cost and risk

About ten lines: accumulate a numerator and a denominator in `adverse_summary_t`, divide once in each
of the three `update_adverse_summary` functions, and extend the `calc_max_physical_speed` cache key.
No new field, no version bump, no migration.

Risks:

1. The cache key, as above. This is the only way the change can produce a wrong answer rather than a
   slightly different one.
2. `adverse_summary_t::fr` is read directly by the GUI force chart (`gui/convoi_detail_t.cc:1957`)
   and passed as the `Frs` argument of `calc_speed_holding_force`, which expects a force in newtons.
   The chart already mixes a coefficient with a force; the change does not fix or worsen that, but a
   reader may mistake the new value for a force. Keep the field a coefficient.
3. The GUI consist summary divides `get_resistance_summary()` by the vehicle count
   (`gui/components/gui_convoy_assembler.cc:2813-2824`). That summary is computed independently from
   `potential_convoy_t::get_resistance_summary` (`convoy.cc:620-628`), so after the change the
   displayed average and the simulation's `adverse.fr` would differ. The display must be changed to
   read `adverse.fr`, or to display the mass-weighted value, in the same commit.

#### 4.1.7 Benefit

- Makes the movement force and the charge use the same rolling aggregate. The charge reads
  `fuel_step_t::work`, computed from that force, so a mixed consist cannot pay a different rolling
  coefficient from the one it moves against.
- Makes the resistance depend on where the load is, which is physically required and is the quantity
  the fuel charge pays.
- No user-visible change other than slightly different acceleration and hill speed on mixed road
  combinations.

#### 4.1.8 Recommendation

**Implemented independently.** It is a definite defect, it needed no semantic decision, it has no data
cost, and it is small. It is covered by the rolling-identity assertion of
[physics-identities](physics-identities.md) section 3 and by the mass-weighted aggregation in
`adverse_summary_t::finalize`.

### 4.2 Item 2: the way base resistance is additive to the vehicle rolling coefficient

#### 4.2.1 Current code path

| Site | What it does |
|---|---|
| `get_friction_of_waytype` | Returns 4 per mille for `road_wt` and 1 per mille for every other waytype. |
| `vehicle_t::calc_drag_coefficient` | Initialises `vehicle_t::current_friction` from that base and ramps it for the gradient and the curve. |
| `weight_summary_t::add_weight` | Accumulates `mass × current_friction / 1000` into `weight_sin`. |
| `convoy_t::calc_rolling_and_slope_force` | Computes `g × (adverse.fr × weight_cos + weight_sin)`. |
| `reference_resistance_force` in `descriptor/vehicle_desc.cc` | Computes `g × (rolling_resistance × mass + base × mass) + cf × v²` at the reference mass and speed. |
| `vehicle_t::calc_fuel_consumption` | Charges the specific consumption times `convoi_t::fuel_step_t::work`, which `convoy_t::calc_move` computes from `convoy_t::calc_resistance_force`. |

`adverse.fr` is the mass-weighted vehicle rolling coefficient. `weight_sin` carries the way base,
the gradient and the curve. Movement adds the two rolling layers by evaluating both in the same
force: the total on level track is `g × (adverse.fr + base / 1000) × mass`. The charge reads the same
force once through `fuel_step_t::work`. Neither layer is a duplicate of the other.

No part of this is saved. `current_friction` is recomputed on each tile hop; `adverse.fr`, `cf` and
`weight_sin` are cached in the consist summaries and recomputed on invalidation.

#### 4.2.2 Consumers

| Consumer | How it reads the base |
|---|---|
| Every movement force | `weight_sin` in `calc_move`, `calc_max_physical_speed`, `calc_min_braking_distance` and `calc_acceleration`. |
| Maximum pullable and starting weight | The denominator `adverse.fr + base / 1000 + gradient` in `calc_max_weight` and `calc_max_starting_weight`. |
| Depot "can it move?" | `convoi_t::is_unpowered` through `calc_max_speed`. |
| Depot and purchase previews | `get_current_friction()` supplies the base to `weight_summary_t(mass, friction)`, so a preview shows the same force the consist will meet. |
| Fuel charge | `convoi_t::fuel_step_t::work`, computed from the one force, so the charge pays the base once. |
| Reference fuel per km | `reference_resistance_force` includes the base, so `get_reference_fuel_per_km` and every per-km fuel cost display include it. |
| GUI speed and friction labels | `gui/convoi_info_t.cc` reads the current maximum from the live weight summary and prints `front()->get_frictionfactor()`. |

#### 4.2.3 Behaviour impact

The base is a separate additive coefficient, so the composition of the rolling part is:

| Case | Vehicle `fr` | Way base | Total coefficient | Base share of the rolling part |
|---|---:|---:|---:|---:|
| Rail, `fr` 0.0013 | 0.0013 | 0.001 | 0.0023 | 43% |
| Road, `fr` 0.0055 | 0.0055 | 0.004 | 0.0095 | 42% |
| Road, mean 0.00725 | 0.00725 | 0.004 | 0.01125 | 36% |
| Tram, default 0.006 | 0.006 | 0.001 | 0.007 | 14% |
| Water, default 0.001 | 0.001 | 0.001 | 0.002 | 50% |
| Air, default 0.001 | 0.001 | 0.001 | 0.002 | 50% |

The base share is the fraction of the rolling force that the way contributes. It is not an
overstatement of the vehicle coefficient: both quantities are separate, and the engine applies both
because the vehicle runs on the way.

At cruise the force divides as follows. The total, vehicle rolling, way base and drag columns are
computed from the coefficients in the table above and the drag part of the section 3.1 force; the base
column is `total rolling × base / (fr + base)`:

| Case | Total force | Vehicle rolling | Way base | Drag |
|---|---:|---:|---:|---:|
| Rail, 533.6 t at 225 km/h | 16,255 N | 6,803 N | 5,233 N | 4,219 N |
| Road, 40 t at 85 km/h | 5,857 N | 2,556 N | 1,859 N | 1,442 N |
| Tram, 24.5 t at 65 km/h | 2,202 N | 1,443 N | 241 N | 518 N |
| Water, 900 t at 35 km/h | 20,015 N | 8,827 N | 8,827 N | 2,362 N |
| Air, A320 56 t at 828 km/h | 53,998 N | 549 N | 549 N | 52,900 N |

The one-force change altered the charge and the reference derivation, not the movement. For a mode
with a measured `fuel_per_kwh`, the charge at the reference condition rises in proportion to the
force including the base over the force without it. On the Class 91 the ratio is
16,255 / 11,022 = 1.475, so check 6 rises from 0.532 to about 0.785 `[UNVERIFIED]` (the arithmetic
uses the forces above and the recorded model of 8,829.7 Wh/km against the 16,610 Wh/km measurement).
For a land mode that stores a measured `fuel_per_km`, `get_reference_fuel_per_km` derives the
reference burn through the base-inclusive force, so the reference charge is unchanged by construction
and the charge away from the reference follows the full force.

#### 4.2.4 Performance impact

The reference force is computed once per mode and cached in
`vehicle_desc_t::mode_reference_fuel_per_km` and `mode_specific_fuel_consumption`. The movement
already evaluated the base before the one-force package, so there is no per-frame cost. The base is
an integer addition in a loop that already runs once per vehicle per invalidation. `[UNVERIFIED]`

#### 4.2.5 Extent

- Every vehicle on every waytype, because `weight_sin` is built for every vehicle and
  `reference_resistance_force` runs for every mode.
- The base values are 4 per mille for road and 1 per mille for the other six checked-out waytypes.
- The reference derivation feeds every per-km fuel cost display and the delivery cost, so those now
  include the base.
- No savegame, network or pak-format change. The base is not stored; it is a model parameter.
- The descriptor checksum inputs the rolling coefficient at a scale of 1e-8
  (`rolling_resistance × 100000000`), so a change within a hundredth is detected.

#### 4.2.6 Implementation cost and risk

The implementation is the `reference_resistance_force` function plus the charge's use of
`fuel_step_t::work`. It is present in the checked-out tree.

The risk is semantic rather than mechanical. Treating the base as a duplicate of the vehicle
coefficient and removing it from the charge would lower every land charge and every per-km cost
below the force the vehicle meets. Treating it as a duplicate and removing it from the movement would
change every vehicle's acceleration. Neither is the model. The base is a model parameter for the
support, and a change to its value re-derives every land reference burn.

#### 4.2.7 Benefit

- The charge, the reference burn and the per-km cost include the whole resistance the vehicle meets.
- The movement and the charge read one force with one set of layers, so a change to the base cannot
  move one without the other.
- The base stays a named model parameter rather than being folded into a measurement.

#### 4.2.8 Recommendation

**Keep the base additive.** `vehicle_desc_t::rolling_resistance` is the vehicle's own coefficient and
`get_friction_of_waytype` is the way's own coefficient. Both belong in the movement force, and both
belong in the charge and the reference derivation through `reference_resistance_force`. Do not
remove the base from `weight_sin`, and do not subtract it in the charge.


### 4.3 Item 3: water has no hull-resistance law in the movement model

#### 4.3.1 Code path at the starting point

| Site | What it does |
|---|---|
| `vehicle/water_vehicle.cc:179-197` | `water_vehicle_t::calc_drag_coefficient` sets `current_friction` to the 1-per-mille base, adds 15 in a lock, and doubles it in a curve. |
| `convoy.cc:145` | The water vehicle's `rolling_resistance` default is 10 ten-thousandths, 0.001 (`descriptor/vehicle_desc.h:1496-1497`). |
| `convoy.cc:140-143` | `cf` is the leading vessel's `air_resistance`; water objects declare none, so the default is 2500 hundredths, 25.0 (`descriptor/vehicle_desc.h:1472`). |
| `simconvoi.cc:10674-10699` | `convoi_t::get_fuel_medium_force` computes the water law: `q_prop_per_km = (1 − alpha) × fuel_per_km × (mass / fuel_ref_weight)^(2/3) × (v / v_ref)^2`, then `q × 3600 / sfc`. |
| `simconvoi.cc:10550-10559` | `convoi_t::update_weight_summary` computes `fuel_water_mass_factor = (mass / fuel_ref_weight)^(2/3)` once per loading change. |

The movement therefore accelerates a ship against `g × m × (0.001 + 0.001) + 25 × v²`. The charge
uses a displacement^(2/3) × speed² law with a 5 or 10 per cent auxiliary share. The two are not the
same function at any speed. Rail, road, tram and air are unaffected by this item, because the water
branch of the charge and the water `calc_drag_coefficient` apply only to `water_wt`.

Nothing in this item is a separate stored quantity. `vehicle_t::current_friction` is set per tile hop,
`adverse.cf` and `adverse.fr` are cached with the adverse summary and invalidated per hop, and
`weight_summary_t::fuel_water_mass_factor` is cached and invalidated by a loading change. None is
saved.

#### 4.3.2 Consumers

| Consumer | How it reads the water resistance |
|---|---|
| Movement acceleration | `convoy_t::calc_move` with the movement `Frs` and `cf`. |
| Top speed | `convoy_t::calc_max_physical_speed`; for most ships the descriptor speed binds first. |
| Braking distance | `Frs` only; `cf` is ignored. |
| Fuel charge | The separate water law in `get_fuel_medium_force`. |
| GUI speed and acceleration | The same functions through `potential_convoy_t` and `convoi_t`. |
| Range | The stored `range` field; it does not read the resistance. |

#### 4.3.3 Behaviour impact

The present movement resistance for `MVBalmoral` at 900 t and 35 km/h is 20.0 kN, of which 17.7 kN
is the game's rolling and 2.4 kN the quadratic drag term from the `air_resistance` field, whose water
default is 25.0 and whose physical meaning is not documented. The charge's reference burn is 3,560 mL/km at
35 km/h and the reference mass is 900 t, so at that condition `q = 3,204 mL/km`. At a diesel lower
heating value of 42.7 MJ/kg, a density of 0.8 kg/L and an assumed 40 per cent tank-to-propeller
efficiency, that burn implies 43.8 kN of thrust. The movement resistance is therefore about 46 per
cent of the thrust the fuel pays for. `[UNVERIFIED]`

The decomposition matters. The 43.8 kN is the total thrust the burn pays for. The movement already
carries 17.7 kN of friction (the 1-per-mille waytype base plus the 1-per-mille rolling default at
900 t). If `air_resistance` is meant to be the **total** water drag and the friction term should be
removed, the coefficient is `43.8 kN / 9.72² = 460`. If the field is meant to be the **quadratic**
part and the 17.7 kN friction stays, the quadratic part is 26.1 kN and the coefficient is
`26.1 kN / 9.72² = 276`. Adding a 460 coefficient while keeping the 17.7 kN friction would give
61.5 kN; the coefficient must therefore describe the part of the water resistance that the friction
terms do not. The base and the water rolling default are separate additive layers, so the coefficient
is the quadratic hull drag that remains above them, not a replacement for them.

At 300 t the same law scales with displacement: about 21 kN for the total form against the present
8.2 kN. The direction is a large increase in resistance for every ship.

The consequence for top speed: `MVBalmoral` has 700 kW and reaches its descriptor speed of 35 km/h
with 20 kN (195 kW). With 44 kN it needs 428 kW, still inside 700 kW, so the descriptor speed still
binds. A low-powered coaster or a tug with barges may become power-limited, which changes its
timetable.

Braking does not read `cf`: `convoy_t::calc_brake_distance` uses `Frs` only (`convoy.cc:293-297`).
Raising the water drag would make a ship accelerate against a force it does not brake against, so the
same change must add the drag to the brake force. The fuel at the reference condition is unchanged if
the coefficient is calibrated to the measured burn; off-reference it follows the new speed curve, so a
ship that becomes slower burns less per kilometre at its lower speed.

Towed barges make the aggregation question acute. `tug-barges.dat` constrains a tug to tow up to
several `TugBarge*` hulls. Each barge displaces water independently, so its hull resistance adds in
full; the wake-interference fraction of item 7 does not apply. A water drag rule must therefore use
the sum of the hull coefficients, not the leading value plus a fraction of the trailing values.

#### 4.3.4 Performance impact

The hull coefficient can be computed from the mass factor that `update_weight_summary` already
computes (`fuel_water_mass_factor`), so `calc_move` needs one multiply and one add per time slice,
not a `pow`. That is two operations per slice per water consist, and water consists are a small
share of the moving objects. `[UNVERIFIED]`

If instead the coefficient is computed per frame from displacement, it needs one `pow` per frame per
ship. That is avoidable by caching it in `weight_summary_t`, as the mass factor already is.

#### 4.3.5 Extent

- 342 water objects, of which 157 are powered; 123 carry the `fuel_per_kwh = 1` medium flag.
- No water object declares `air_resistance` or `rolling_resistance`; all 342 use the defaults.
- Multi-hull consists are possible (tugs and barges), so the aggregation rule must be right for
  water, not only for the single-vessel case.
- No savegame or network change. A new pak field for a hull coefficient would need a pak-format
  version bump; a single model parameter in `simuconf.tab` would not.
- The pakset would need a hull coefficient for each powered hull, or one model parameter plus the
  displacement already stored as `weight`. That is a recalibration of 157 objects.

#### 4.3.6 Implementation cost and risk

Two viable designs:

1. **A single water `cf` per consist**, computed as `k_hull × (mass)^(2/3)` and stored in
   `adverse.cf`. The charge then reads the same `cf`. One model parameter `k_hull`, no per-object
   data, but every ship with the same displacement gets the same resistance, so the per-object
   differences in hull form are lost.
2. **A per-object hull coefficient** in the descriptor, with the consist sum. More accurate, needs a
   new pak field and 157 values.

Both change how every ship accelerates. Risk is high for ship movement and for the water check. If
the hull law is calibrated to the measured burn, check 16 stays at about 1.0 by construction; if the
hull law is derived independently, check 16 becomes a genuine test of the movement law. Either way
the ship will now experience the force it pays for, which is the intended benefit but must be
checked against the pakset's ship timetables.

#### 4.3.7 Benefit

- Removes a divergence of about 2.2 between the force a ship accelerates against and the force its
  fuel pays for.
- Makes the water fuel law a real specific consumption derived from a real force, instead of a
  pseudo-force divided by a sentinel.
- Removes the need for `fuel_per_kwh = 1` on 123 water objects once the explicit charge method
  exists.

#### 4.3.8 Recommendation

**Decide first; defer the implementation.** The decision is whether to add a hull law to movement
(physical, larger change) or to accept the game friction and derive the fuel from it (documented
approximation, smaller change). The single-source rule forbids keeping two laws indefinitely, so one
of the two must be chosen. Deferring is acceptable only with a recorded exception and an owner. Do
not delete the water branch of `get_fuel_medium_force` before the movement law exists. The practical
design that keeps the quadratic form and the existing constant is in
[charge-method](charge-method.md) section 3.5.

#### 4.3.9 The low-power limit: horse-drawn boats

The water `cf` is not only a hull coefficient; it is the coefficient that lets the lowest-powered
craft move. `BoatHorsesSingle` is a 0.7 t horse boat that pulls an 18 t `BoxBoat`, so the moving mass
is 18.7 t. Its `speed` is 7 km/h (1.944 m/s) and its `power` is 1 kW, representing one horse.

At 7 km/h the resistance is the 0.002 base and rolling friction plus `cf × v²`:

| `cf` | Drag, N | Total resistance, N | Power required, W | Margin on 1 kW |
|---:|---:|---:|---:|---:|
| 25.0, the present default | 94 | 461 | 897 | +10 per cent |
| 1.86, the present default scaled to 18.7 t | 7 | 374 | 727 | +27 per cent |
| 34.2, the motor-ship total coefficient scaled to 18.7 t | 129 | 495 | 963 | +4 per cent |
| 460, the `MVBalmoral` coefficient applied globally | 1,739 | 2,106 | 4,094 | −76 per cent |

The present 25.0 leaves the horse boat a 10 per cent margin. Scaling the motor-ship coefficient by
displacement^(2/3) gives about 34 and still leaves 4 per cent. A single global 460 makes the horse
boat fail. Scaling the present 25 down to the horse boat's displacement gives only 1.86 and
over-lightens it, which shows that the present value is a global compromise, not a scaled physical
coefficient.

**Correction from the water root-cause study.** The margins in the table are the present game's, with
the 0.002 placeholder friction and the truncated force curve. Under the physical model the loaded
18.7 t horse boat at 7 km/h needs 277 N, or 538 W at the towline, so the 1 kW horse has an 86 per cent
margin (`water-physics-root-cause.md` section 7.1). The conclusion stands — a single global coefficient
cannot serve both the horse boat and the ferry — but the horse boat is not the low-end failure; the fly
boat is.

This is the reason the coefficient is what it is: it is a balance value across a propulsion range from
a 1 kW horse to a 700 kW ferry, not a measured hull coefficient. A physically correct model must scale
the resistance with displacement and hull form, and must supply the real propulsion for each type
(horse, sail, steam, diesel). A single constant cannot do both, and the horse boat is the low-end test
that any replacement must pass.

The historical horse-drawn canal boat moved at about 4 km/h, not 7. The present 7 km/h with 1 kW and
18.7 t is already at the edge; if the design speed is too high, that is a data question to settle
before the resistance law is changed.

## 4.4 Item 4: air has no cruise drag and lift model in the movement, and the drag is lead-only

#### 4.4.1 Code path at the starting point

| Site | What it does |
|---|---|
| `vehicle/air_vehicle.h:183` | `air_vehicle_t::calc_drag_coefficient` is an empty override. |
| `vehicle/air_vehicle.cc:1356` | `air_vehicle_t::hop` sets `current_friction` directly: 28 decaying to 1 during departure (`1215`, `1231`), 4 circling (`1270`), 8 on approach (`1299`), 16 taxiing (`1317`), a landing-roll value derived from the aircraft's top speed (`1323`), 16 on the ground (`1345`). |
| `convoy.cc:140-143` | `cf` is the leading aircraft's `air_resistance`. |
| `descriptor/vehicle_desc.h:1476` | The air default is 100 hundredths, `cf = 1.00`. |
| `simconvoi.cc:10701-10716` | The air charge is `q_per_km = fuel_per_km × mass / fuel_ref_weight`, then `q × 3600 / sfc`; it does not use `cf` at all. |
| `vehicle/air_vehicle.cc:1237-1264` | The climb charge is a one-off at the transition to flight, computed from the reference burn, the mass ratio, the lift-to-drag ratio and the climb height. |

The movement therefore accelerates an aircraft in flight against `g × m × 0.002 + cf × v²` with a
single `cf = 1.00` for 187 of the 230 aircraft objects. It has no term that depends on mass, and no
term that depends on the lift coefficient. Rail, road, tram and water are unaffected by this item,
because the air branch of the charge and the `air_vehicle_t` friction values apply only to `air_wt`.

`vehicle_t::current_friction` is set directly by `air_vehicle_t::hop` and is not saved; `adverse.cf`
is cached with the adverse summary and invalidated per hop; the air charge's `fuel_per_km` and
`fuel_ref_weight` are descriptor fields read on each call. None of the resistance quantities is
saved.

#### 4.4.2 Consumers

| Consumer | How it reads the air resistance |
|---|---|
| Movement acceleration | `convoy_t::calc_move`. |
| Top speed | `convoy_t::calc_max_physical_speed`; no aircraft is power-limited today (see below). |
| Braking distance | `Frs` only; `cf` is ignored. |
| Fuel charge | The separate mass-scaled cruise law, plus the one-off climb charge. |
| Taxi fuel | `vehicle_t::get_fuel_aux_rate` charges 12 per cent of the cruise hourly burn while not flying (`vehicle/vehicle.cc:4965-4982`). |
| GUI speed and acceleration | The same functions. |

#### 4.4.3 Behaviour impact

The present movement drag is `1.00 × v²` for every aircraft that does not declare a value. At the
A320's cruise speed of 230 m/s that is 52.9 kN. At the 747-400's 251.9 m/s it is 63.5 kN. The two
aircraft differ in mass by a factor of 4.8 and in fuel-implied thrust by a factor of 3.7, but the
movement gives them almost the same drag. At an assumed 35 per cent overall efficiency, the A320's
movement drag is about 19 per cent above its fuel-implied thrust; the 747's is about 41 per cent of
it. `[UNVERIFIED]`

The fuel charge, by contrast, is linear in mass: `q ∝ mass`. So an aircraft's movement drag is
constant with load while its charge rises with load. A heavy A320 at 60.6 t pays 8 per cent more
fuel than at the 56 t reference but experiences the same drag; an empty A320 at 42.6 t pays 24 per
cent less and still experiences the same drag.

Adding a physical model requires two terms: a zero-lift term `cf0 × v²` and an induced term
`k_induced × mass² / v²`, where `k_induced = 2 × g² / (rho × pi × span² × Oswald efficiency)`. At
cruise the induced term is small — about 6 per cent of total drag for the A320 at the reference mass
on a typical airliner lift-to-drag ratio — so the visible effect on cruise fuel is small
`[UNVERIFIED]`. At low speed and high mass it is large, which matters for take-off and climb.

The aggregation is harmless for air in practice: every air object declares
`Constraint[Next][0]=none` and `Constraint[Prev][0]=none`, so an air consist is one aircraft. The
lead-only rule does not lose a trailing aircraft's drag because there is no trailing aircraft.

#### 4.4.4 Performance impact

The zero-lift term is a constant multiply per slice, no cost. The induced term adds a division by
`v²` per slice, and it changes the form of `calc_max_physical_speed`'s equation from a cubic to a
quartic, for which the engine has no closed-form helper. That is the only correction in this note
that could change an algorithm.

The cost is avoidable in practice. Every aircraft in the pakset has far more installed power than
its cruise drag: the A320's 43.2 MW against 12.4 MW of movement drag power, the 747's 185.6 MW
against 17.3 MW. No aircraft is power-limited, so `calc_max_physical_speed` never binds for air.
Its result is used for the GUI speed label and for the legacy charge path, and every air object has
`fuel_per_kwh = 1`, so the legacy path never runs for air. An iterative solve would therefore cost
one GUI calculation per frame while the window is open, not a simulation cost.

#### 4.4.5 Extent

- 230 air objects, all powered; 43 declare `air_resistance` (values 25 to 67 hundredths), 187 use the
  1.00 default.
- 230 carry `fuel_per_kwh = 1` and a real `fuel_per_km`.
- Single-aircraft consists, so item 7's aggregation does not apply to air in the checked-out pakset.
- No savegame or network change. A measured `air_resistance` for the 187 objects is a data-only
  change with no format change.
- A new induced-drag parameter would be a model parameter in `simuconf.tab`, not a pak field.

#### 4.4.6 Implementation cost and risk

The cheap part is data: give every aircraft a measured `air_resistance` derived from published `Cd`
and frontal area, as the pakset document `New/ai/fuel/road-air-drag.md` does
for road. That is a pakset pass over 187 objects, no code.

The expensive part is the induced-drag term. It needs a span or `CdA` per object, a mass input at
every force evaluation, and either a quartic solve or an accepted approximation in
`calc_max_physical_speed`. The risk is that the aircraft's acceleration and climb behaviour change
substantially, and that the charge's mass exponent changes from 1 to a mix of 0 and 2, which changes
every air check's response to load.

#### 4.4.7 Benefit

- Removes a factor-of-2.4 understatement of drag for a large aircraft and the complete absence of
  mass dependence in the movement force.
- Makes the air charge's mass scaling derive from a physical drag law rather than a separate linear
  scaling.
- Gives the 187 aircraft without a declared drag a measured value, which is a data improvement even
  if the law is not changed.

#### 4.4.8 Recommendation

**Decide first; split the data fix from the law fix.** The data pass (measured `air_resistance` for
every aircraft) can be done now and is independent of the engine. The law change (induced drag and
the quartic solve) should be deferred until the movement checks for air are defined, because no
aircraft is power-limited and the visible cruise effect is small. Do not keep the fuel's linear mass
scaling as the permanent answer; record it as an exception with an owner.

### 4.5 Item 5: the gradient is a tile-ramp proxy

#### 4.5.1 Code path at the starting point

| Site | What it does |
|---|---|
| `vehicle/vehicle.cc:2261` | Reads the tile's `slope_t::type` from `gr->get_weg_hang()`. |
| `vehicle/vehicle.cc:2265` | `slope_height` is 1 or 2 from `is_one_high(hang)`. |
| `vehicle/vehicle.cc:2273-2277` | Constants: `abf_1 = 40` (rail) or 18 (road); `abf_2 = 80` or 35; `acf_1 = 23` or 10; `acf_2 = 47` or 19. |
| `vehicle/vehicle.cc:2281` | Uphill: `current_friction = min(base + abf, current_friction + acf)`. |
| `vehicle/vehicle.cc:2286-2288` | Downhill: `current_friction = max(base − 24 or 48, current_friction − 14 or 28)`. |
| `vehicle/vehicle.cc:2293` | Flat: `current_friction = max(base, current_friction − 13)`. |
| `convoy.cc:164-184` | `weight_sin` accumulates `mass × current_friction / 1000`, so the ramp becomes a force `g × m × ramp/1000`. |
| `convoy.cc:533-536` | The fuel charge's slope term is `g × (weight_sin − base/1000 × weight)`, so it uses the same ramp minus the base. |

The sequence of `current_friction` values these three rules produce is called the **ramp** in this
note.

No vertical scale in metres is defined. The only place the checked-out code converts a height to
metres is the aircraft climb charge, which uses `altitude_level × TILE_HEIGHT_STEP` as metres
(`vehicle/air_vehicle.cc:1254-1256`). If that conversion is the intended scale, one height unit is
one metre and a one-height step is 8 m over 125 m, 64 per mille.

#### 4.5.2 Consumers

| Consumer | How it reads the gradient |
|---|---|
| Movement acceleration | `weight_sin` in `calc_move`. |
| Hill speed | The equilibrium speed of `calc_move`; `calc_max_speed` at the current friction. |
| Braking distance | `weight_sin` in `calc_min_braking_distance`. |
| Fuel charge | The slope term in `convoy.cc:534-536`, for land only (`fuel_has_slope` is false for water and air, `simconvoi.cc:10519-10520`). |
| Depot and GUI previews | `weight_summary_t(mass, friction)` with the base friction as the slope. |
| `current_friction` display | `gui/convoi_info_t.cc:929-934`. |

#### 4.5.3 Behaviour impact

The `current_friction` ramp has a magnitude and a memory.

Magnitude on a single one-height step: starting from the 1-per-mille base, the first uphill tile
gives `min(1 + 40, 1 + 23) = 24` per mille for rail and `min(4 + 18, 4 + 10) = 14` for road. A
sustained climb reaches 41 (rail) or 22 (road) after two tiles. The geometric grade, if one height
unit is one metre, is 64 per mille. The ramp therefore understates a sustained rail climb by 36 per
cent and a road climb by 66 per cent.

Memory: after a sustained rail climb, the ramp decays by 13 per mille per flat tile: 41, 28, 15, 2,
1. A 500 t train therefore pays 137 kN of "slope" resistance on the first flat tile after a climb,
74 kN on the second, 10 kN on the third and 5 kN on the fourth. On truly level track the slope force
should be zero. The decay is a smoothing model, not a physical law, and it mischarges level track
after every climb. The fuel charge inherits it because it uses the same `weight_sin` minus the base.

Changing to the geometric grade would raise a sustained rail climb from 41 to 64 per mille, a factor
of 1.56, and a road climb from 22 to 64, a factor of 2.9. For a 500 t train the climb force would
rise from 201 kN to 314 kN. Many existing trains would stall. The road constants are already halved
relative to rail by the stall "HACK" (`vehicle.cc:2270-2272`), which shows that the present values are
close to the limit of what the stock can climb.

#### 4.5.4 Performance impact

Computing the grade per tile adds one subtraction of two z coordinates and one multiply or divide per
vehicle per tile hop, in the same function that already runs per hop. It removes the per-vehicle
`current_friction` accumulator if the curve term is moved to a separate field. That is
performance-neutral. `[UNVERIFIED]`

The change would remove a hidden unsaved state: `current_friction` is initialised to 4 on load and
is not saved, so the first frame after a load uses the wrong slope. A per-tile grade computed from
the map would remove that artefact.

#### 4.5.5 Extent

- Every vehicle on every sloped tile, on all seven waytypes. Water uses a 15-per-mille lock term
  instead of the ramp; air sets its own values.
- The fuel charge's slope term for every land vehicle.
- No savegame or network change if the grade is recomputed from the map. A new per-vehicle field for
  the grade would not need saving either.
- If the vertical scale is defined as a model parameter, it belongs in `simuconf.tab` and needs no
  pak change.

#### 4.5.6 Implementation cost and risk

Keeping the ramp and documenting it costs a comment and a knowledge-base paragraph. Replacing it
with the geometric grade costs a new per-vehicle grade term, changes to `weight_summary_t`, the fuel
slope term, the GUI, and a pakset-wide recalibration of hill performance. The regression risk of the
replacement is high: it changes which lines are climbable and therefore the viability of existing
networks and saved games.

#### 4.5.7 Benefit

The ramp's benefit to correctness is negative: it is not the geometric grade. Its benefit is
gameplay: it scales the map's steep tile geometry to values the stock can climb, and its decay
smooths the step change. The replacement's benefit is physical correctness and the removal of the
level-track mischarge.

#### 4.5.8 Recommendation

**Leave, and document as an accepted approximation.** The ramp is a deliberate, code-commented
scaling of a map geometry that has no defined vertical scale. Making it a named model parameter with
a stated calibration (for example, "a one-height step is a 41-per-mille rail grade and a 22-per-mille
road grade") and correcting the level-track memory are smaller and safer than replacing it with the
geometric grade. If the user wants the physical grade, that is a separate movement-recalibration
project with its own hill-speed checks, not part of the fuel-force fix.

### 4.6 Item 6: the three summaries use three different aggregations

#### 4.6.1 Code path at the starting point

| Quantity | Aggregation | Site |
|---|---|---|
| Rolling `fr` | Arithmetic mean over the vehicle count | `convoy.cc:145`, `convoy.cc:583`, `convoy.cc:693`, `simconvoi.cc:10497` |
| Drag `cf` | Leading vehicle only | `convoy.cc:140-143`, fallback `simconvoi.cc:10486-10496` |
| `weight_sin` | Mass-weighted sum of per-vehicle friction | `convoy.cc:164-184` |
| `weight_cos` | Total mass (cosine approximated as 1) | `convoy.cc:182` |
| Fuel rolling | Mass-weighted sum of `fr × mass` | `simconvoi.cc:10540` |
| Brake factor `br` | First vehicle added, by waytype | `convoy.cc:103-138` |

There is no single "consist resistance" object. The movement force is assembled from three
quantities with three different aggregation rules, and the fuel charge assembles a fourth from its
own fields. All four are cached: `fr` and `cf` in the adverse summary, the rolling sum and the mass
factor in the weight summary, and the ramp in `vehicle_t::current_friction`. All are invalidated per
tile hop, and none is saved.

#### 4.6.2 Consumers

Item 6 has no consumers of its own. Its effect is the sum of items 1, 2, 5 and 7. It matters because
any attempt to define one resistance function must first decide the aggregation of each term.

#### 4.6.3 Behaviour impact

The inconsistency is visible in a single example. A road combination with a 12 t tractor at 0.0055
and a 28 t trailer at 0.009 has:

- a mean rolling coefficient of 0.00725, applied to 40 t;
- a mass-weighted rolling coefficient of 0.00795, applied to 40 t;
- a `weight_sin` built from per-vehicle friction, which on level ground is the 4-per-mille base for
  both vehicles;
- a drag coefficient from the tractor alone, 2.59.

The four terms use three different weights (vehicle count, mass, lead position). There is no
principled reason for the difference; each is a separate historical repair.

#### 4.6.4 Performance impact

None by itself. The aggregations are computed in the same loops that item 1 and item 7 change.

#### 4.6.5 Extent

Every multi-vehicle consist. No data, savegame or format change.

#### 4.6.6 Implementation cost and risk

The cost is the cost of items 1, 2 and 7. The risk is that a partial fix leaves two aggregations that
still disagree, which is harder to reason about than the present three.

#### 4.6.7 Benefit

A single consist-resistance concept is the precondition for the physics identity test
([physics-identities](physics-identities.md) section 3) and for the single-source registry row
"Resistance force". Without it, the test has nothing to compare.

#### 4.6.8 Recommendation

**Fold into items 1 and 7; make no separate change.** Item 1 fixes rolling aggregation, item 7 fixes
drag aggregation, and item 5's decision fixes the slope term. After those, the three terms are all
mass-weighted or position-based by a stated rule, and the concept exists.

### 4.7 Item 7: drag aggregation is the leading value only

#### 4.7.1 Code path at the starting point

| Site | What it does |
|---|---|
| `convoy.cc:140-143` | `adverse_summary_t::add_vehicle(const vehicle_desc_t &b, bool is_leading)` sets `cf = b.get_air_resistance()` only when `is_leading` is true. |
| `simconvoi.cc:10486-10496` | `convoi_t::update_adverse_summary` substitutes the front vehicle's value when no vehicle is flagged leading, to avoid a zero divisor in the cubic solve. |
| `convoy.cc:579` | `potential_convoy_t::update_adverse_summary` passes `i == 0` as `is_leading`, so the first vehicle in the stored order is leading. |
| `convoy.cc:689` | `existing_convoy_t::update_adverse_summary` passes the runtime `vehicle_t::is_leading()` flag. |
| `simconvoi.cc:10484` | `convoi_t::update_adverse_summary` passes the runtime flag through `adverse.add_vehicle(**i)`. |

`adverse.cf` is cached with the adverse summary, invalidated per tile hop, and not saved.

`convoi_t::reverse_order` (`simconvoi.cc:4910-4930`) and `convoi_t::execute_reverse_order`
(`simconvoi.cc:4932` onward) reorder the vehicle array and set the leading flags, but neither calls
`recalc_metrics` nor `must_recalc_data`. A consist reversed at a terminus therefore keeps the old
leading vehicle's `cf` until the next tile hop or the next `recalc_metrics`. The drag specification's
acceptance test 5 ([consist-drag](consist-drag.md) section 8) requires the opposite.

#### 4.7.2 Consumers

| Consumer | How it reads the drag |
|---|---|
| Movement acceleration | `Ff = sgn(v) × adverse.cf × v²` at `convoy.cc:442`. |
| Top speed | `p3` and `q2` in `convoy.cc:241-242`; `calc_max_weight` at `convoy.cc:258`. |
| Braking distance | Not read: `Ff` is commented out at `convoy.cc:294`. |
| Fuel charge (land) | `get_adverse_summary().cf × v²` at `simconvoi.cc:10670`. |
| Fuel charge (water, air) | Not read: the water and air branches use their own laws. |
| GUI force chart | `calc_speed_holding_force`, which reads `adverse.cf` (`convoy.h:278`). |
| GUI speed label | `calc_max_speed`. |

#### 4.7.3 Behaviour impact

The change from the leading value to the specified `cf_lead + k × Σcf_trailing` raises the drag of
every multi-vehicle consist. Here `cf_lead` is the leading vehicle's `air_resistance`, `Σcf_trailing`
is the sum of every other vehicle's `air_resistance`, and `k` is the trailing-drag fraction
(`trailing_drag_percent / 100`). The magnitude depends on the formation and on whether the pakset's
values are standalone drag areas or increments.

With the present pakset values:

| Case | Present `cf` | `k = 0.2` | Change in drag at cruise |
|---|---:|---:|---:|
| Rail, Class 91 + 9 coaches + DVT | 1.08 | 4.28 | 4.0× |
| Road, tractor + semi-trailer | 2.59 | 2.71 | 1.05× |
| Tram, single car | 1.60 | 1.60 | 1.00× |
| Water, single vessel | 25.0 | 25.0 | 1.00× |
| Water, tug + 2 barges | 25.0 | 35.0 | 1.40× (but see below) |

The road case shows why the data convention matters. The tractor's 259 is a standalone drag
(0.6125 × 4.224 × 100), and the trailer's 61 is an increment (0.6125 × 1.000 × 100). The present
sum of the two is 3.20, which is the physical combination drag. The `k = 0.2` formula with those
values gives 2.71, which is *less* than the physical value, because it multiplies an increment by
0.2. Only after the trailer is re-expressed as a standalone 306 does the formula give 3.20. The
engine and the pakset must therefore switch together, and the pakset conversion must precede or
accompany the engine change.

For rail, the present values are tuning values, not drag areas. `cf` 1.08 for the locomotive and
1.60 for each coach are 1.05 to 1.40 for the 60 objects that declare a value and 1.60 for the rest.
The `k = 0.2` formula raises the consist from 1.08 to 4.28, a 4× increase, but the physical drag for
a nine-coach train is larger still: about 13 m² of `CdA`, `cf` 7.96 for a nine-coach formation or
9.18 for the eleven-vehicle Class 91 formation. The engine change alone therefore moves the rail
fuel check in the right direction but does not complete it; the physical rail drag table does.

Water needs a different factor. A towed barge displaces water independently and is not shielded by
the tug's wake, so its hull resistance adds in full. `k = 0.2` would understate a two-barge tow by a
large factor. A per-waytype `k` with `k = 1` for water is the minimum correct rule.

#### 4.7.4 Performance impact

One multiply and one add per trailing vehicle per summary recomputation. That is the same order as
item 1 and is below the measurement's resolution. `[UNVERIFIED]`

The real risk is not cost but invalidation. `adverse.cf` must be recomputed when:

- the formation changes (already invalidated through `recalc_metrics` on coupling and uncoupling);
- the leading flag changes (not invalidated today, see section 4.7.1);
- `trailing_drag_percent` changes at runtime (there is no notification path; a settings change
  currently applies at load, so a live change would need an explicit invalidation or a restart).

#### 4.7.5 Extent

- 817 of 3,793 vehicle objects declare `air_resistance`: 703 of 704 road, 60 of 2,327 track, 43 of
  230 air, 11 of 22 maglev. Water declares none and uses 25.0.
- Every multi-vehicle consist on rail, road, tram, narrow-gauge, maglev and water. Air consists are
  single-aircraft in the checked-out pakset.
- The pakset conversion is large: 703 road values from the increment convention to standalone drag,
  and a physical rail drag table for the track vehicles that can lead or trail. That is the largest
  data task in this note.
- No savegame change: `cf` is recomputed. No new pak field if the existing `air_resistance` is
  re-expressed; a new `trailing_drag_percent` key in `simuconf.tab` is a configuration change, not a
  pak-format change.
- A descriptor checksum change if any `air_resistance` value changes: `vehicle_desc_t::calc_checksum`
  inputs `ar` correctly (`descriptor/vehicle_desc.cc:828-830`), so peers with different drag values
  are detected.

#### 4.7.6 Implementation cost and risk

About 15 lines in `adverse_summary_t::add_vehicle` and the three `update_adverse_summary` functions,
plus the `trailing_drag_percent` setting (constructor default, `parse_simuconf`, version-guarded
`rdwr`) and the `reverse_order` invalidation. The larger cost is the pakset conversion and the rail
drag derivation.

Risks:

1. **Engine and pakset out of step.** The present road values are increments; the engine formula
   multiplies trailing values by `k`. Switching the engine first charges every trailer one fifth of
   its drag. The conversion must be in the same release.
2. **Rail values are tuning values.** Using them in the formula produces a 4× drag increase that is
   still below the physical value; the movement check must decide the final table.
3. **Water towage.** `k = 0.2` is wrong for water; a per-waytype factor is required.
4. **Reversal staleness.** Without an invalidation in `reverse_order`, a reversed consist keeps the
   old drag until the next hop.
5. **The zero-drag fallback.** If `trailing_drag_percent` is zero and no vehicle is flagged leading,
   `cf` is zero and `calc_max_physical_speed` divides by zero. Keep the fallback or guard the solve.
6. **The cache key.** `calc_max_physical_speed`'s cached weight comparison does not include `cf`;
   it relies on `cd_max_physical_speed` being cleared with the adverse summary. Ensure the new
   invalidation paths clear it.

#### 4.7.7 Benefit

- Removes the largest single understatement of resistance for long trains: checks 5 and 6 read 0.53
  of their measurements largely because a long train's drag is taken from the leading vehicle alone.
- Completes the road drag: the steady 85 km/h ratio moves from 0.913 to 0.994 when both the tractor
  and the trailer are read (`[EXECUTION-VERIFIED:2026-12-04]`, pakset document
  `New/ai/fuel/gate4-comparative-checks.md` section 6).
- Makes the drag one quantity read by movement, the land charge and the GUI, which is the user's
  stated direction. Water and air join only when their movement laws exist (items 3 and 4).

#### 4.7.8 Recommendation

**Fix now, in one change with the pakset conversion.** It is a definite defect and the user has
already directed the one-drag rule. Do not ship the engine change alone. Decide `k` per waytype
before writing code, with `k = 1` for water. Add the `reverse_order` invalidation and the
`trailing_drag_percent` setting at the same time.

## 5. Cross-issue interactions

### 5.1 Rolling layers, aggregation and the base meet in one expression

`Frs = g × (adverse.fr × weight_cos + weight_sin)` is the only place the layers meet. `adverse.fr`
is the mass-weighted mean of the vehicle `rolling_resistance`; `weight_sin` carries the way base,
the gradient and the curve. The two rolling layers are additive, so the effective coefficient on
level track is `adverse.fr + base / 1000`. `adverse.fr` stays a coefficient: `calc_max_weight`,
`calc_max_starting_weight`, the GUI force chart and the fuel charge all read it as one, and the
charge reads the resulting force rather than a second copy. Because `weight_cos` equals the total
mass, the mass weighting is exact.

### 5.2 The way base in the charge moves the Class 91 check toward the measurement

The eighteen checks compare the charge to a measurement. The charge and the movement both read one
force, and that force includes the way base. At the Class 91 cruise condition the reference force
divides as follows. The "without base" row is the force the pre-package charge and reference
derivation used; the "with base" row is the implemented force.

| State | Cruise force | Check 6 estimate |
|---|---:|---:|
| Charge without the way base (pre-package) | 11,022 N | 0.532 |
| Charge with the additive base (implemented) | 16,255 N | about 0.78 |
| Add the per-medium drag rule | higher, by the drag table's amount | further toward 1.0 |

The ratio between the first two rows is 16,255 / 11,022 = 1.475. The estimate applies the ratio to
the recorded model of 8,829.7 Wh/km against the 16,610 Wh/km measurement, so
0.532 × 1.475 is about 0.785 `[UNVERIFIED]`. The third row is not restated as a number here because
it depends on the pakset's rail drag table; its direction is an increase in the same force.

### 5.3 Water: hull law, drag and the fuel reference are one decision

The water charge's reference force is defined as the medium function at the reference mass and
speed ([charge-method](charge-method.md) section 3.1). If the movement's water force is the game
friction and the charge's is a hull law, the reference force is an evaluation of a fuel-only model.
Moving the hull law into movement makes the reference force a real force, and the derived specific
consumption a real fuel per unit work. Moving only the charge, or only the movement, keeps the
duplicate. **The water hull law, the water drag aggregation (`k = 1`) and the water reference
condition must be decided together.**

### 5.4 Air: drag, mass and climb are one decision

The air charge scales with `weight_summary_t::weight`, which excludes fuel
([aircraft-fuel-mass](aircraft-fuel-mass.md)). The movement drag has no mass term at all. Adding an
induced-drag term makes the movement drag mass-dependent, and the mass it uses must be the same mass
the charge uses, or the two diverge again. The climb charge is a third mass-dependent term. **Decide
the aircraft mass model before adding induced drag.**

### 5.5 Gradient and fuel work share one term

The fuel charge and the movement both read `weight_sin`, which carries the way base, the gradient and
the curve. The charge gets it through `convoy_t::fuel_step_t::work`, computed by
`convoy_t::calc_resistance_force`, so neither layer subtracts the base. The 13-per-mille flat decay
means both charge climbing work on level track after a climb, as a deliberate model parameter. A
change to the ramp changes the movement and the charge together. **The gradient decision belongs to
both layers, and both read the one accumulator.**

### 5.6 Summary aggregation, threading and cache invalidation

The summaries are read on worker threads through thread-local copies (`convoy.h:108-120`,
`convoy.h:484-489`, `convoy.h:516-521`). The copies are pure functions of the vehicle set, which
cannot change during the worker window, so item 1 and item 7 do not introduce a race. They do
introduce two cache-key problems:

1. `calc_max_physical_speed` compares only `weight`, `weight_cos` and `weight_sin`
   (`simconvoi.cc:10447-10453`). A mass-weighted `fr` needs the rolling numerator in the key.
2. `adverse.cf` depends on the leading flag and on `trailing_drag_percent`. `reverse_order` does not
   invalidate it, and a runtime settings change has no notification path.

### 5.7 The reference fuel per km reads the one force law

`vehicle_desc_t::get_reference_fuel_per_km` derives a reference burn through
`reference_resistance_force`, which evaluates the same law as `convoy_t::calc_resistance_force`: the
vehicle rolling coefficient, the additive way base and the active drag coefficient at the reference
mass and speed. It feeds the per-km fuel cost displayed in the depot, vehicle detail, fleet management
and consist order windows, and it feeds the delivery cost. Because it reads the one force, the
displayed and booked cost per km cannot diverge from the charge by omitting a resistance layer.

### 5.8 The charge has no separate speed-dependent rolling term

The charge reads `convoi_t::fuel_step_t::work`, which is the one force's work. The pre-package
charge added a `B_linear` term of 0.06 newtons per tonne per metre per second for every non-road land
waytype; that term is not part of the one force and is not charged. A speed-dependent rolling loss is
therefore not modelled. If a measured loss of that kind is wanted, it must be added to the one force
as a named model parameter so that movement and charge both read it.

### 5.9 Why water and air need the physical law in movement

The water hull coefficient and the air cruise drag are not extra physics kept alongside the movement
model. They are the movement's resistance law for those media. A displacement hull's movement
resistance uses `water_resistance`, scaled by `(vessel displacement / reference mass)^(2/3)` — the
vessel displacement being the live total weight of the hull plus every vehicle coupled behind it up to
the next hull; an aircraft uses
`air_resistance`, scaled linearly by live mass; a hovercraft uses `air_resistance`. The charge reads
the same force, so the fuel follows the resistance the vehicle meets.

A water vehicle without a `water_resistance` key keeps the pre-key behaviour: the leading hull's
`air_resistance`, load-invariant. A water vehicle with the key uses the per-hull coefficient and the
consist sums every hull. The air model's linear mass scaling is the stated approximation; a full
induced-drag term is outside the design. A measured `air_resistance` for each aircraft remains a
pakset data task, and the movement reads whatever the descriptor supplies.

## 6. Performance census

The "current cost" column gives the measured share of frame time where a measurement exists, and
"not measured" where it does not. The measured figures are from the gargantuan fixture in
[performance](../performance.md) section 4 and are `[EXECUTION-VERIFIED:2026-09-10 / 2026-12-03]`.
They are inclusive shares of the same capture and overlap: `calc_acceleration` includes `calc_move`,
which includes the summary getters. They are not additive. The deltas are `[UNVERIFIED]`
operation-count estimates.

| Hot path | Frequency | Current cost | Item 1 delta | Item 2 delta | Item 3 delta | Item 4 delta | Item 5 delta | Item 7 delta |
|---|---|---|---|---|---|---|---|---|
| `vehicle_t::calc_drag_coefficient` | once per vehicle per tile hop | not measured; inside `do_drive` 10.0% incl | 0 | −1 add, −1 term | 0 | 0 | +1 sub, +1 mul/div | 0 |
| `convoi_t::update_adverse_summary` | once per invalidation (≤ once per vehicle per tile hop) | not measured | +2 ops/vehicle | 0 | 0 | 0 | 0 | +1 mul, +1 add per trailing vehicle |
| `convoi_t::update_weight_summary` | once per invalidation | 0.076% incl | 0 | 0 | 0 | 0 | 0 | 0 |
| `convoi_t::get_weight_summary` | once per frame per consist | 0.135% incl | 0 | 0 | 0 | 0 | 0 | 0 |
| `convoy_t::calc_move` | once per frame per moving consist; 1 slice per 2 s of sim time | 6.1% incl | 0 | 0 | +1 mul, +1 add per slice (water only) | +1 div, +1 mul per slice (air only) | 0 (uses `weight_sin`) | 0 (reads `adverse.cf`) |
| `convoi_t::calc_acceleration` | once per frame per moving consist | 18.9% incl / 8.3% self | 0 | 0 | 0 | 0 | 0 | 0 |
| `convoy_t::calc_min_braking_distance` | 1-2 per frame per moving consist | 3.0% incl | 0 | 0 | 0 | 0 | 0 | 0 |
| `convoi_t::calc_max_physical_speed` | per powered vehicle per tile hop on the legacy charge; per frame in the GUI; long-frame shortcut | not measured | cache key only | 0 | 0 | possible iterative solve (GUI and legacy only) | 0 | 0 |
| `convoi_t::get_fuel_medium_force` | once per frame per moving consist with a work-based mode | inside `calc_move` | 0 | 0 | 0 | 0 | 0 | 0 |
| `vehicle_t::calc_fuel_consumption` | once per vehicle per frame while moving | 2.490% incl (legacy path) | 0 | 0 | 0 | 0 | 0 | 0 |
| `gui_acceleration_time_label_t::draw` | per frame while the convoy detail window is open | not measured; O(speed × vehicles) | 0 | 0 | 0 | 0 | 0 | 0 |

What the table shows:

- The only simulation-path changes are a handful of integer operations inside loops that already
  iterate over the vehicles or the time slices. The measured summary functions are 0.076 and 0.135
  per cent; even doubling their cost is below 0.3 per cent.
- `calc_move` is 6.1 per cent inclusive, and the added operations are 1-2 per slice, not per
  vehicle. A slice is 2 s of simulation time; at the default frame of 0.22 s there are about 9
  frames per slice, so the added cost is amortised over 9 frames.
- The only algorithmic change is the aircraft induced-drag term's effect on
  `calc_max_physical_speed`. It is avoidable because no aircraft is power-limited, and the function
  is not on the work-based fuel path.
- The GUI acceleration labels are O(speed × vehicles) per frame and are already the most expensive
  consumer per frame, but they run only while a window is open. Item 1 changes their input, not
  their complexity.
- None of the changes allocates memory, adds a virtual call, or changes the number of branches in the
  per-vehicle loops. The only new branch is the per-waytype selection of the trailing factor or the
  hull law, which tests a value the code has already loaded.

## 7. Cost/benefit table

The scales are defined first, then applied.

**Behaviour impact (0-3).** 0: no behaviour change; 1: only previews or rare formations; 2: most
consists change by less than 20 per cent of force; 3: most consists change by more than 20 per cent,
or the form of the resistance law changes.

**Performance impact (0-3).** 0: below measurement resolution; 1: below 0.1 per cent of frame time;
2: 0.1 to 1 per cent; 3: above 1 per cent or an algorithmic change on a hot path.

**Implementation cost (0-3).** 0: no code; 1: fewer than 50 lines and no new field; 2: 50 to 300
lines, or a new field, or many consumer changes; 3: a new format, solver, thread interaction or
migration.

**Data/pakset impact (0-3).** 0: none; 1: comments or a handful of values; 2: a recalibration of a
few hundred values; 3: more than 1,000 values or a new pak field.

**Regression risk (0-3).** 0: none; 1: low chance, confined to a display or a rare formation; 2:
moderate chance, confined to one waytype or to previews; 3: high chance, or affects every waytype,
savegame or network.

**Benefit (0-3).** 0: none; 1: removes a duplicate with no visible effect; 2: improves a check or a
visible figure; 3: makes a check pass or removes a large error.

| Item | Behaviour | Performance | Impl. cost | Data impact | Regression | Benefit | Recommendation |
|---|---:|---:|---:|---:|---:|---:|---|
| 1. Mass-weighted rolling | 2 | 0 | 1 | 0 | 2 | 2 | Fix now, independently |
| 2. Way base in the charge | 1 | 0 | 1 | 0 | 1 | 2 | Implemented: base additive and included |
| 3. Water hull law | 3 | 0 | 2-3 | 3 | 3 | 3 | Implemented: per-hull coefficient |
| 4. Air drag and lift | 2 | 0-2 | 3 | 2 | 3 | 3 | Implemented: mass-scaled coefficient; no induced drag |
| 5. Gradient | 3 | 0 | 2 | 2 | 3 | 1 | Kept as a model parameter |
| 6. Aggregation concept | 0 | 0 | 0 | 0 | 0 | 1 | Folded into 1 and 7 |
| 7. Drag aggregation | 3 | 0 | 2 | 3 | 3 | 3 | Implemented with the per-medium rule |

The table's ordering is deliberate. Items 1 and 7 are definite and cheap in code (item 7 is
expensive in data); item 2 is a charge and reference correction that leaves the movement unchanged;
items 3 and 4 are the per-medium laws; item 5 is a deliberate approximation that the design keeps;
item 6 has no independent cost or benefit.

## 8. Recommended sequence and decision points

### 8.1 Decisions recorded

1. **Rolling semantics.** `rolling_resistance` is the vehicle's own coefficient. The way base is a
   separate coefficient owned by `get_friction_of_waytype`. The two are additive; neither is an
   increment over the other.
2. **Way base.** Keep `get_friction_of_waytype` as a model parameter: 4 per mille for road and
   1 per mille for every other waytype. Keep it in `weight_sin` and in `get_current_friction`, and
   include it in the charge and `get_reference_fuel_per_km` through `reference_resistance_force`.
3. **Water.** A displacement hull uses `water_resistance`; a non-displacement hull and a hovercraft
   use `air_resistance`; the consist sums every hull; each hull's coefficient scales by
   `(vessel displacement / reference mass)^(2/3)`, the vessel displacement being the hull plus the
   vehicles coupled behind it up to the next hull. The charge reads the same force.
4. **Air.** `air_resistance` is the quadratic coefficient, scaled linearly by live mass against the
   reference mass. Induced drag is outside the model.
5. **Gradient.** Keep the ramp as a named game-geometry model parameter. Do not convert tile heights
   to metres or degrees.
6. **Drag aggregation.** One rule per medium: `cf_lead + k × Σcf_trailing` on land, with `k` from
   `settings_t::get_trailing_drag_percent`; the sum of every hull on water; one aircraft on air.
7. **The temporary exception.** There is none. Water and air use their physical coefficient in the
   movement and the charge reads the same force.

### 8.2 What remains a data task

- The aircraft `air_resistance` data pass for the objects without a measured value. No code.
- Measured `rolling_resistance` for road objects that still take the cross-ply default.
- The measured auxiliary rates, reference burns and drag coefficients the one force reads.

### 8.3 The land bundle

The land bundle is implemented as one change:

- The way base is additive in the movement and in the charge, and `get_reference_fuel_per_km` reads
  `reference_resistance_force`, which includes it.
- The consist drag is `cf_lead + k × Σcf_trailing`, with `k` from
  `settings_t::get_trailing_drag_percent`.
- The land charge reads `convoi_t::fuel_step_t::work`; the land branch of
  `get_fuel_medium_force` and the function itself are deleted.
- `vehicle_desc_t::get_specific_fuel_consumption` has one equation with two measured inputs: a
  measured `fuel_per_kwh`, or a measured `fuel_per_km` converted through the reference force.

The water bundle is implemented as the per-vehicle `water_resistance` coefficient with the consist sum
and the displacement scaling. The air bundle is implemented as the mass-scaled `air_resistance`,
`cruise_altitude` and the per-vehicle `ground_fuel_km`.

### 8.4 The order of work

The phases are complete in the checked-out tree:

1. The decisions in section 8.1 are recorded. No further decision is outstanding.
2. Item 1 and the checksum correction are in place. The aircraft drag data pass is pakset data and
   remains a data task.
3. The land bundle of section 8.3 is in place, and the identity test runs on it.
4. The gradient ramp is named as a model parameter in [one-force-design](one-force-design.md).
5. Water is in place with its per-hull coefficient and the identity harness's water scenarios.
6. Air is in place with the fuel-mass state, the cruise altitude, the mass-scaled drag and the ground
   fuel distance.

### 8.5 Test coverage

- The physics identity test is implemented in `physics_probe.cc` and run with the `-physics_probe`
  flag after `-generate_map`, or through `scripts/run-physics-probe.sh`
  ([physics-identities](physics-identities.md) section 4). It compares the movement force with the
  charge on the scenario matrix.
- The engine's scenario tests live in `tests/*.nut` and are run by an in-game scenario. They do not
  assert a movement force, a summary value or a top speed.
- The eighteen comparative checks are the only measured fuel coverage. They are a probe, not a build
  test, and they do not assert movement.
- The movement checks that the drag recalibration needs - hill speeds and timetable feasibility - are
  a manual comparison. The identity harness's scenario matrix covers the force and charge identities,
  not timetable feasibility.

## 9. What not to do

1. **Do not reintroduce a second force.** The charge must read the movement force. A new
   `get_fuel_*_force`, a fuel-only `cf`, or a fuel-only rolling sum is the defect the single-source
   rule exists to prevent.
2. **Do not put a combination total in a per-vehicle field.** Giving the Class 91 the whole train's
   `cf`, or giving a tractor the combination's drag, makes the field depend on the vehicle's
   position. It breaks reversal, re-formation and the depot preview, and it cannot be checked
   against the object's own geometry.
3. **Do not use a sentinel in a physical field.** The `fuel_per_kwh = 1` sentinel is removed from
   the pakset. Do not add a zero `air_resistance` meaning "no drag", a zero `rolling_resistance`
   meaning "use the default", or a negative value meaning "unset". `get_air_resistance` already
   substitutes a default for a stored zero, so zero cannot express anything.
4. **Do not change a measured value to make a check pass.** The specific fuel consumption, the
   reference burn, the masses and the drag areas are measurements. If a check fails after the force
   is corrected, the cause is the force or the check's duty cycle, not the measurement.
5. **Do not turn `adverse.fr` into a force without changing all four of its consumers.** The
   coefficient is used by `calc_max_weight`, `calc_max_starting_weight`, the GUI force chart and the
   fuel charge. A force in a coefficient field is a unit error waiting to happen.
6. **Do not add a second gradient owner.** If a new per-vehicle grade field is added, `current_friction`
   must stop carrying the gradient in the same change. Two fields that both claim to be the slope
   will diverge.
7. **Do not switch the engine's drag formula before the pakset's road values are standalone.** The
   present 61 on the semi-trailer is an increment; `k × 61` is one fifth of the drag the trailer
   causes.
8. **Do not use `k = 0.2` for water towage.** A barge is not in the tug's wake.
9. **Do not make `calc_max_physical_speed` iterative for air without first confirming that no
   aircraft is power-limited.** Today none is, so the iterative solve is avoidable.
10. **Do not use `double` in the physics path.** The fixed-point type is there for cross-platform
    determinism; a `double` drag term would reintroduce the class of desync the integer physics was
    introduced to remove.
11. **Do not write a second force for water or air.** Their coefficient is in the movement force and
    the charge reads the same force. A fuel-only hull or cruise law would reintroduce the duplicate.

## 10. Open questions

1. **The `current_friction` comment.** The comment in `convoy.cc` says 50 corresponds to 28 per
   mille; the arithmetic makes 50 equal to 50 per mille. Which is intended?
2. **A speed-dependent rolling term.** The pre-package charge added 0.06 newtons per tonne per metre
   per second on non-road land waytypes; the one force does not include it. Is that a real
   bearing-loss term that should be added to the one force as a named model parameter, or a fitting
   term that is correctly gone?
3. **The trailer's rolling coefficient.** 648 of 704 road objects declare `rolling_resistance`; the
   semi-trailers do not, so they take the 0.009 cross-ply default although they run on radial tyres
   (pakset document `New/ai/fuel/road-air-drag.md` section 8, question 2). Is that a data gap to fix
   before the road checks are judged?
4. **The load-time `current_friction` value.** It is initialised from `get_friction_of_waytype` and
   is not saved. Should the first frame after a load use the flat-way value for the vehicle's own
   waytype, or is the transient acceptable?
5. **The water `air_resistance` default.** The water default is 2500 hundredths, `cf = 25.0`. A
   displacement hull with `water_resistance` no longer reads it; a hovercraft and a non-displacement
   hull read it as their active coefficient. Is 25.0 a measured air-cushion drag, a wave-making
   approximation, or a generic water tuning value? It should be traced to its introduction and either
   named as a model parameter or replaced by a measured coefficient.
