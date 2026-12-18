---
status: draft
verified: ex-15 @ 39db47c223 plus working-tree one-force engine, vessel-grouped water drag scaling, fuel mass and revision 34 (2026-12-08); working-tree Fuel Duty Prices curves and per-kilometre duty rows, with literal duty keys checked in a new 1999 game (2026-12-05); whole-consist estimate functional-incompleteness label (2026-12-08 working tree); air climb/ground booking @ ex-15 94fc3d2235 plus working tree (2026-12-11); Route distance leg load @ d5d850173d plus working tree (2026-12-18)
---
# Fuel consumption model

**Covers**: the fuel charge in `vehicle/vehicle.cc`, `convoy.cc`, `simconvoi.cc`, `descriptor/vehicle_desc.{h,cc}`, `descriptor/reader/vehicle_reader.cc`, `descriptor/writer/vehicle_writer.cc`, `simworld.{h,cc}`, `player/finance.{h,cc}`, `player/simplay.{h,cc}`, `gui/money_frame.{h,cc}`, `gui/prices_frame.cc`, `gui/components/gui_convoy_assembler.cc`, `gui/convoi_detail_t.cc`, `gui/fleet_management_frame.cc`, `gui/consist_order_gui.cc`, `script/api/api_const.cc`, `script/api/api_player.cc`, and the pak keys listed in section 11.

**Status**: implemented in the checked-out tree. This article describes the current charge. Read [vehicles-and-convoys](../vehicles-and-convoys.md) and [bimode-vehicles](bimode-vehicles.md) for the surrounding machinery, and [savegame-versioning](../savegame-versioning.md) before touching section 15.

## 1. Purpose

Fuel follows the mechanical work that the movement model performs, through one resistance force and one work quantity, plus a per-mode auxiliary draw over time. The same equation applies to every traction mode and every waytype; the waytype enters only through the coefficients of the one resistance force. A pak that states a reference burn `fuel_per_km` instead of a specific consumption `fuel_per_kwh` converts that burn through the same force, so the measured reference figure is reproduced by construction.

## 2. Terms

- **Mechanical work**: force multiplied by distance, in joules. Positive mechanical work is work done by the traction equipment on the vehicle. Negative mechanical work is work removed from the vehicle by braking or by descending a gradient.
- **Resistance force**: the single force in `convoy_t::calc_move` that opposes the consist's motion.
- **Specific fuel consumption**: the fuel or energy drawn by one traction mode per kilowatt-hour of positive mechanical work. Unit: watt-hours for `electric`, `battery`, `fuel_cell` and `hydrogene`; millilitres for `diesel`, `petrol`, `bio` and `turbine`; grammes for `steam`.
- **Auxiliary rate**: fuel or energy drawn per hour for purposes other than propulsion: engine idling, cooling, heating, lighting, air conditioning and boiler standby.
- **Reference condition**: the speed and gross mass at which a `fuel_per_km` burn was measured. The reference speed is the mode's `speed`; the reference mass is `vehicle_desc_t::get_fuel_ref_weight_kg()`.
- **Fuel mass**: the mass of consumable fuel currently aboard a vehicle, held per traction mode in `vehicle_t::fuel_mass_kg[]` and included in `vehicle_t::sum_weight`.
- **Tank capacity**: the whole fuel units a full tank holds, derived from the mode's `range` and its reference burn.
- **Consist**: the set of coupled vehicles the engine drives as one unit. The historic code name is convoy; the identifiers `convoi_t` and `convoy_t` are unchanged.
- **Active mode**: the traction mode selected by `convoi_t::select_traction_mode_for_way`.

## 3. The charge in one page

`convoy_t::calc_move` remains the authority for speed and distance. It stores one `convoy_t::fuel_step_t` for the step: the work in joules, the distance in metres, the duration in seconds, the midpoint speed, the resistance force and whether any sub-step braked. `vehicle_t::calc_fuel_consumption` reads that record; it does not recompute the physics per vehicle.

For a step with initial speed `v0`, final speed `v1`, mass `m` kilogrammes and distance `dx` metres:

```
R   = g * (fr * m + base_way * m + grade * m) + cf * v_mid^2
dKE = 0.5 * m * (v1 * v1 - v0 * v0)
W   = dKE + R * dx
```

`fr` is the mass-weighted mean vehicle rolling coefficient, `base_way` is the way base coefficient, `grade` is the gradient ramp and `cf` is the active drag coefficient. The four terms are explained in section 4. For each vehicle `i` whose descriptor supports the active mode:

```
W_positive = (braking or W <= 0) ? 0 : W
W_braking  = (braking or W <= 0) ? max(0, -W) : 0
Q_i = s_i * sfc_i * (W_positive - regen_i * W_braking) / 3600000
```

`Q_i` is in the mode's fuel unit. `s_i` is the vehicle's share of the consist's available tractive force at the midpoint speed, and is one when exactly one vehicle supports the active mode. `sfc_i` is the mode's specific fuel consumption, `regen_i` is `regen_braking_percent / 100`. The result is multiplied by the distance share (section 9), rounded to thousandths of a unit, and added to the mode's accumulator.

The auxiliary is separate and is charged by time in section 7:

```
Q_aux_i = aux_i * dt / 3600
```

The charge changes no movement, acceleration, braking distance, gradient speed or timetable behaviour.

## 4. The one resistance force

### 4.1 The force

`convoy_t::calc_resistance_force(weight, v)` returns

```
R = g * (adverse.fr * weight.weight_cos + weight.weight_sin) + adverse.cf * v * v
```

`weight.weight_cos` and `weight.weight_sin` are built by `weight_summary_t::add_weight` from each vehicle's `get_total_weight()` and `get_frictionfactor()`. `vehicle_t::get_frictionfactor()` returns `current_friction`, which `vehicle_t::calc_drag_coefficient` keeps at or above `get_friction_of_waytype(waytype)` and raises on grades, curves and water locks. Consequently:

- `adverse.fr` is `sum(rolling_resistance_k * m_k) / sum(m_k)`, the mass-weighted vehicle rolling coefficient.
- `weight_sin / m` includes the way base coefficient `get_friction_of_waytype(waytype)` (4 for road, 1 otherwise) plus the gradient ramp. The way base is therefore additive to the vehicle rolling coefficient, not a duplicate of it.
- The gradient ramp is a named model of the game's flat and fixed-angle tiles. It is not a real gradient in metres or degrees, and it must not be converted to one.

The water lock and curve additions are game-geometry parameters in `water_vehicle_t::calc_drag_coefficient`: 15 per mille for a lock and a doubling on a curve. They enter the same `weight_sin` term.

### 4.2 The active drag coefficient

One quadratic coefficient is selected per vehicle by `vehicle_desc_t::get_fuel_model()`, not by testing which descriptor field is non-zero. `convoy.cc`, `active_drag_coefficient`, implements the selection:

- `fuel_model_land`, `fuel_model_non_displacement_hull` and `fuel_model_lighter_than_air`: `air_resistance`, unscaled.
- `fuel_model_aerodynamic`: `air_resistance * m / m_ref`, a linear mass approximation of the lift-dependent drag.
- `fuel_model_displacement_hull`: `water_resistance * (m / m_ref)^(2/3)` when the pak declares `water_resistance`, where `m` is the vessel's displacement: the live total weight of the hull plus every vehicle coupled behind it up to the next hull; otherwise the compatibility fallback `air_resistance`.

A water object that declares no `water_resistance` therefore keeps the pre-key behaviour. A pak that declares both `water_resistance` and a non-zero `air_resistance` is rejected by makeobj.

### 4.3 Consist aggregation

`adverse_summary_t::add_vehicle` accumulates every vehicle's active coefficient. `adverse_summary_t::finalize` then applies one rule per medium:

- Land: `cf = cf_lead + (trailing_drag_percent / 100) * sum(cf_trailing)`. `settings_t::trailing_drag_percent[]` defaults to 20 per cent for rail, road, tram, monorail and narrow gauge; the keys are per waytype in `simuconf.tab` and the array is saved at Extended save revision 33.
- Water: the sum of every hull's effective coefficient when at least one vehicle declares `water_resistance`; otherwise the leading hull's coefficient, unchanged. Every hull displaces water independently, so a barge train adds its hull drags in full, each hull scaled by its own vessel's displacement — the hull plus the vehicles coupled behind it up to the next hull. `adverse_summary_t::add_vehicle` groups the vehicles this way and `adverse_summary_t::finalize` closes the last group.
- Air: one aircraft, with `cf = air_resistance * m / m_ref`.

The same coefficient feeds acceleration, the maximum-physical-speed solve, `calc_acceleration`, `calc_max_weight` and `calc_min_braking_distance`, which includes `adverse.cf * v^2`. The charge reads the same force through `fuel_step_t`, so there is no second resistance value.

## 5. Specific consumption

`vehicle_desc_t::get_specific_fuel_consumption(mode)` returns the mode's specific consumption in the mode's fuel unit per engine or motor output kilowatt-hour for the direct form, or per rail kilowatt-hour for the derived reference form. It has two measured forms and no method selector:

- A non-zero `fuel_per_kwh` is used directly, at the engine or motor output boundary.
- A zero `fuel_per_kwh` with a non-zero `fuel_per_km` is converted through the one force:

```
sfc = fuel_per_km * 3600 / R_ref
```

`R_ref` is `reference_resistance_force`, the same law as section 4 evaluated with one vehicle at its reference mass and design speed:

```
R_ref = g * (rolling_resistance * m_ref + base_way * m_ref) + cf_ref * v_ref^2
```

At the reference condition the charge per kilometre is therefore exactly `fuel_per_km`, because `sfc * R_ref / 3600 = fuel_per_km`. No coefficient is free to fit the result.

`cf_ref` is the model's reference coefficient: `water_resistance` for a displacement hull, `air_resistance` otherwise. At `m_ref` the displacement and aerodynamic mass scalings are one.

A mode with neither a specific consumption nor a reference burn charges nothing. The derivation is cached per mode and recomputed when `vehicle_desc_t::loaded()` runs.

**The direct form is at the engine or motor output.** The charge converts the rail work to output work through the same transmission the movement uses:

```
transmission = (gear / GEAR_FACTOR) * (power_output_ratio / GEAR_FACTOR)
output_work  = fuel_step.work / transmission
fuel         = fuel_per_kwh * output_work + auxiliary * time
```

`GEAR_FACTOR` is 64. A zero transmission means the vehicle supplies no drive, so there is no output work to charge. The `fuel_per_km` reference form is a vehicle burn at the reference condition and is not converted; its derived consumption is per rail kilowatt-hour, which cancels with the rail work. `get_reference_fuel_per_km` divides the reference rail force by the same transmission for the direct form, so the displayed and booked fuel per kilometre use the output boundary too.

**Old-pak compatibility.** An already-compiled older pak may carry `fuel_per_kwh = 1` on water and air as a marker for the work-based path while its measured value is `fuel_per_km`. When `fuel_per_kwh == 1` and `fuel_per_km != 0`, the engine derives the consumption from `fuel_per_km` and logs a warning. This is a loader compatibility path for existing paks; a new pak build may state only one measured form, and makeobj rejects a mode with both non-zero, naming the object and the mode.

## 6. Fuel mass, tank and reserves

### 6.1 The fuel-mass state

Every vehicle with a consumable fuel carries one mass per traction mode in `vehicle_t::fuel_mass_kg[]`. The state is not aircraft specific. Three rules keep it single:

1. `vehicle_t::recalculate_sum_weight` sets `sum_weight = desc->get_weight() + get_cargo_weight() + get_fuel_mass_kg()`. The live mass used by the movement force and by the charge is this one quantity.
2. `vehicle_t::burn_fuel_mass` deducts whole kilogrammes as the charge is booked and keeps the sub-kilogramme part in `fuel_burn_fraction[]`; the engine therefore does not lose a fraction of a kilogramme per frame.
3. `convoi_t::invalidate_weight_summary` is called when the live fuel mass has moved by 100 kg from the value at the last summary, so the cached summary is at most 99 kg stale.

`fuel_mass_kg[]` and `fuel_burn_fraction[]` are saved at Extended save revision 34. A save at revision 33 or earlier loads an empty tank and refuels at the next replenishment point.

A mode whose engine type is electric, battery, fuel cell or hydrogen carries no consumable mass: its unit is energy, and its mass contribution is the fixed installation, which this state does not model. Steam uses grammes, and the volume fuels use `fuel_density` (section 6.3).

### 6.2 Tank capacity and the reference burn

`vehicle_desc_t::get_tank_capacity(mode)` is

```
tank = range * get_reference_fuel_per_km(mode)
```

in whole fuel units, capped at `UINT32_MAX_VALUE`. A mode whose `range` is zero declares no finite tank and carries no modelled fuel mass, because no replenishment event would restore it.

`get_reference_fuel_per_km(mode)` returns the stored `fuel_per_km` when it is non-zero. For a land mode with only `fuel_per_kwh`, it derives the solo cruise figure from the specific consumption and `R_ref` at the design speed and reference mass, using `reference_resistance_force`, and divides `R_ref` by the transmission factor when the specific consumption is the direct output-boundary form; the conversion is cached after the descriptor's child nodes are linked. Water and air keep their stored reference burn, so a water or air mode with no stored `fuel_per_km` has no tank and carries no fuel mass.

### 6.3 Density

`config/fuel.tab` may hold `fuel_density[engine]` in grammes per litre. `karte_t::fuel_init` reads it into `karte_t::fuel_density[]`. `vehicle_desc_t::get_fuel_unit_mass_ratio` turns a fuel unit into kilogrammes:

- steam: one thousandth of a gramme is 1e-6 kg;
- diesel, petrol, bio and turbine: one thousandth of a millilitre is `density / 1e9` kg.

A volume fuel with no declared density, and an energy mode, carries no modelled fuel mass rather than a guessed one. The density is a property of the fuel, not of a vehicle, so it is not a pak vehicle key.

### 6.4 The leg load and the reserves

`vehicle_t::refuel_for_leg(leg_metres, leg_known)` loads for the leg to the next replenishment point, not the next stop. `convoi_t::get_next_leg_metres` measures the [Route distance](range-stops-replenishment.md#terms) of each leg to the next replenishment point and falls back to the [Schedule polyline](range-stops-replenishment.md#terms) for a leg with no route. At a depot departure the depot-to-first-entry distance is added.

With `b` the mode's reference burn per kilometre, `d` the leg in metres, and the three general settings:

```
trip_milli    = b * d
percent_milli = trip_milli * fuel_reserve_percent / 100
time_milli    = b * fuel_reserve_speed_kmh * fuel_reserve_minutes * 1000 / 60
target_kg     = get_fuel_mass_kg(mode, trip_milli + percent_milli + time_milli)
```

`fuel_reserve_speed_kmh` zero means the mode's design speed. The defaults are 5 per cent, 30 minutes and zero in `settings_t`; a pakset or player may set `fuel_reserve_percent`, `fuel_reserve_minutes` and `fuel_reserve_speed_kmh` in `simuconf.tab`.

The target is capped at the tank. Refuelling **tops up**: fuel already aboard above the target is kept, and a mass above a reduced tank is clamped to the tank. When no further replenishment point is known, the target is the full tank. `convoi_t::complete_replenishment` calls the helper at a replenishment point; `air_vehicle_t` and the depot departure path reach the same helper through `convoi_t`.

### 6.5 The remaining-range interaction

`range` remains the static descriptor value used by `has_limited_range`, `vehicle_t::km_since_last_replenish[]`, range stops, replenishment, schedule validation, consist orders and depot displays. The live fuel mass does not set a dynamic range and an empty tank does not itself stop the vehicle: `burn_fuel_mass` stops at zero and the existing range and replenishment system is what requires the vehicle to refuel. A vehicle created new or loaded from a pre-revision-34 save starts with no fuel mass and takes its first load at its first depot departure or replenishment point.

## 7. The auxiliary

`aux_fuel_per_hour` is a per-mode measured rate, default 0. There is no derived passenger, steam, electric, tram, water or hotel default in the engine: a mode whose pakset declares no rate burns no auxiliary.

`vehicle_t::charge_standing_aux(seconds)` is called from `convoi_t::sync_step` for every vehicle in an active service state. The states excluded are `INITIAL`, `EDIT_SCHEDULE`, `LAYOVER`, `MAINTENANCE` and `OVERHAUL`; loading, waiting and replenishing while `wait_lock` holds the convoy are included. A vehicle is charged only when its descriptor supports the active mode, and a mothballed vehicle is not charged.

The auxiliary is removed from the movement-frame charge, so a frame that both moves and stands does not book it twice. It accrues with the signed remainder in the same way as the work charge.

## 8. Regenerative braking and fractional accounting

`regen_braking_percent` is applied to the negative branch of the work. It represents energy returned to the line or battery, net of conversion losses, so a value of about 35 corresponds to a modern alternating-current multiple unit. A braking step whose regenerative share exceeds its charge adds the excess to the mode's signed `fuel_remainder_milli[]` entry, which offsets later frames. No frame books a negative charge, and a regenerative credit does not add fuel mass.

`fuel_remainder_milli[]` is one signed accumulator per mode, kept across movement updates, mode switches and calls to `vehicle_t::book_fuel_consumption`. A non-negative value is the fractional part of the next whole unit in thousandths. A negative value is a regenerative credit in thousandths. The accumulator saturates at the minimum `sint32` value rather than overflowing. A vehicle whose mode changes books the outgoing mode first.

## 9. The distance share

`convoy_t::calc_move` computes the work and distance for the whole tick, but `vehicle_base_t::do_drive` moves only whole vehicle steps and carries the sub-step remainder in `sp_soll`. `calc_fuel_consumption` therefore charges each vehicle in proportion to the distance actually driven divided by the step's stored distance:

```
distance_share = steps_driven / meters_to_steps(fuel_step.distance)
```

The share is not capped. It exceeds one only when a frame drives a remainder carried from an earlier frame. A frame whose step count rounds down charges its fraction, and the later frame that drives the carry charges the corresponding extra fraction. The work is neither lost nor charged twice, and a consist held at a signal charges only the distance it actually drives.

## 10. Battery and fuel-cell efficiency

The battery or fuel-cell round-trip efficiency is applied once, in the energy quantity. The mode's `fuel_per_kwh` is the measured energy drawn per engine or motor output kilowatt-hour and already includes the round trip. The charge converts the rail work through the transmission before it applies that figure, so the round trip is not applied twice. `vehicle_desc_t::get_fuel_cost_per_unit` and `get_fuel_duty_per_unit` therefore charge the electricity price and duty once, unscaled. A mode with its own `fuel[...]` series uses that series; otherwise it buys electricity.

The vehicle keys `battery_round_trip_efficiency` and `fuel_cell_round_trip_efficiency` are pakset authoring aids for deriving `fuel_per_kwh`. The engine stores and checksums them but does not apply them, so the loss is not counted twice.

## 11. Air phases

The air charge uses the same one force for cruise, circling and descent:

- **Cruise and circling**: the drag work at the phase speed and live mass, through `convoy_t::calc_move`.
- **Climb**: one charge on the transition into flight,

```
Q_climb = fuel_per_km_ref * (m / m_ref) * 0.65 * lift_to_drag
        * (cruise_altitude_m + v_cruise^2 / (2 * g)) / 1000
```

  where `lift_to_drag` is 17 for `turbine` and 14 for every other engine, `cruise_altitude_m` is `vehicle_desc_t::get_cruise_altitude()` and `v_cruise` is the mode's design speed in metres per second. The 0.65 factor is a named model parameter for descent recovery and low-altitude inefficiency. A pak with no altitude key falls back to `altitude_level * TILE_HEIGHT_STEP`. A `fuel_model_lighter_than_air` vehicle takes no wing-lift climb charge.
- **Ground**: one charge at departure, `Q_ground = fuel_per_km_ref * (m / m_ref) * ground_fuel_km_tenths / 10`, when the pak declares `ground_fuel_km`.

The charges are booked when the mode has a specific fuel consumption, tested by
`!desc->get_specific_fuel_consumption(mode_index).is_zero()` in the `departing` case of
`air_vehicle_t::hop`. The formula also requires a non-zero `get_reference_fuel_per_km(mode_index)`
and a non-zero `get_fuel_ref_weight_kg()`, both checked inside the block. A reference-form air pak
derives the specific consumption from `fuel_per_km` and the reference force, so it books the
climb charge, and the ground charge where the pak declares `ground_fuel_km`, without a
`fuel_per_kwh` value. An air mode that states only `fuel_per_kwh` has no reference
burn for these formulas, so the inner check skips them. The visual level is independent:
`air_vehicle_t::calc_altitude_level` reads the altitude field directly, as
[cruise-altitude](cruise-altitude.md) describes. Descent needs no separate term: its work is negative
and the regenerative share, where the mode declares one, is the only credit.

## 12. Pak keys and defaults

All vehicle keys are optional. `fuel_per_kwh`, `aux_fuel_per_hour` and `regen_braking_percent` are per mode and may hold one value or one per mode. A mode with `fuel_per_kwh = 0` and a non-zero `fuel_per_km` derives its specific consumption from the reference burn (section 5); a mode with neither charges nothing.

| Key | Scope | Unit | Default | Notes |
|---|---|---|---|---|
| `fuel_per_kwh` | mode | Wh, mL or g per engine or motor output kWh | `0` | Used directly when non-zero; the charge divides the rail work by `gear * power_output_ratio` before applying it. The value 1 with a non-zero `fuel_per_km` is the old-pak compatibility marker |
| `fuel_per_km` | mode | Wh, mL or g per km | `0` | Reference burn at the mode's `speed` and `fuel_ref_weight` |
| `aux_fuel_per_hour` | mode | Wh, mL or g per hour | `0` | Zero means no auxiliary |
| `regen_braking_percent` | mode | integer 0-100 | `0` | Stored as one byte; makeobj clamps to 100 |
| `fuel_ref_weight` | vehicle | tonnes | `0` | `0` means `get_max_loading_weight() / 1000` |
| `fuel_model` | vehicle | integer enum | `0` | `0` selects by waytype; see below |
| `power_output_ratio` | mode | percent | `100` | Stored in 64ths, like `gear` |
| `force_output_ratio` | mode | percent | `100` | Stored in 64ths, like `gear` |
| `water_resistance` | vehicle | hundredths of N/(m/s)^2 | `0` | `uint32`; displacement hulls only |
| `cruise_altitude_meters` | vehicle | metres | `0` | Air only |
| `cruise_altitude_feet` | vehicle | feet | `0` | Converted to metres in makeobj |
| `ground_fuel_km` | vehicle | kilometres | `0` | Stored as tenths of a kilometre |

`fuel_model` values: 0 select by waytype (water becomes a displacement hull, air becomes aerodynamic, everything else land); 1 land; 2 displacement hull; 3 non-displacement hull; 4 aerodynamic; 5 lighter than air.

`power_output_ratio` and `force_output_ratio` are the effective-power and effective-low-speed-force multipliers. `gear` remains the legacy combined multiplier and applies to both; a new pak leaves `gear` at 100 and uses the two ratios. The ratio of the two sets the speed at which the force curve changes from constant force to constant power.

The runway keys and their validation are in [data-and-pak](../data-and-pak.md): `cruise_altitude_feet` converts as `(feet * 3048 + 5000) / 10000` and the two altitude keys must agree within one metre; `ground_fuel_km` is stored in tenths and rejects a negative value or one above 6553.5 km; `water_resistance` and a non-zero `air_resistance` are mutually exclusive.

`config/fuel.tab` holds one net-of-tax price series per engine type and, optionally, `fuel_density[engine]` in grammes per litre. `simuconf.tab` holds `trailing_drag_percent_*` and the three `fuel_reserve_*` settings.

## 13. Fuel price series and fuel duty

### 13.1 Net fuel price

`config/fuel.tab` holds **net-of-tax** prices: the price of the fuel itself, excluding fuel duty, value added tax and any carbon levy. `vehicle_desc_t::get_fuel_cost_per_unit` returns that net figure, and `ATV_FUEL_COST` records it. The per-kilometre fuel cost displays add `vehicle_desc_t::get_fuel_duty_per_unit` to that figure and show the duty component separately, as registered in [fuel UI exposure](fuel-ui-exposure.md).

**There is one price series per engine type and no waytype dimension.** `karte_t::fuel_init` and `vehicle_desc_t::get_fuel_cost_per_unit` use that single series.

The pakset chooses one basis per product rather than a basis per waytype. Marine fuel is a different
specification from road diesel (about half the price of distillate in 2000), so shipping fuel is
overstated in eras when heavy fuel oil was cheap; industrial bulk electricity costs less than small
non-domestic electricity, so a pak whose electricity users are all traction users should use the
industrial series.

**Hydrogen.** `hydrogene` is an ordinary engine type: `get_fuel_cost_per_unit` reads
`fuel[hydrogene]` with no round-trip efficiency fallback and no special case. A pak that omits the
series gets a vehicle that costs nothing to run, the same treatment `sail` and `bio` receive at zero.

### 13.2 Fuel duty as a separate tax

Fuel duty is a separate additive charge in `config/prices.tab` under keys of the form `fuel_duty[engine,waytype]`, for example `fuel_duty[diesel,road]`. Each key holds a `year,value` series in the same unit as the corresponding `fuel[...]` series, so a duty of 52.95 pence per litre is stored as `10166`. **The default is 0.**

The waytype dimension survives in the duty keys alone, because a duty is defined by who pays it. `config/prices.tab` is otherwise parsed as percentage indices through `get_inflation_adjusted_price`; a duty is an absolute amount that is added, so `karte_t::fuel_duty_init` reads the keys in a separate reader that does not inflate them and does not allocate a `price_type`. `karte_t::prices_init` and `karte_t::fuel_duty_init` pass `false` as the `tabfile_t` constructor's `expand_parameters_` argument, so the comma inside `fuel_duty[engine,waytype]` is stored literally; the generic reader would otherwise rewrite the bracketed pair into generated keys and the duty lookup would find nothing.

### 13.3 Accounting

Duty is booked to `ATV_FUEL_DUTY`, immediately after `ATV_FUEL_COST` in `accounting_type_vehicles`. It is excluded from the generic reset loop and is reset explicitly in `finance_t::roll_history_month` and `finance_t::roll_history_year`. It is included in operating expenditure beside `ATV_STAFF_COST` and `ATV_FUEL_COST`, so duty reduces operating profit and is deducted before corporation tax.

`finance_t::book_fuel_duty` and `player_t::book_fuel_duty` mirror `book_fuel_costs`. The company books
the duty per transport type; the public player receives the same amount through `player_t::book_tax`.
`ATC_TAX` is not used, because it is company-level, cannot be broken down by transport type, and is
booked after profit is computed. The accruals window groups the duty with corporation tax and shows an
"of which fuel duty" reconciliation line.

### 13.4 Amount charged

The charge per booking is the duty for the active mode's engine type and the vehicle's waytype, multiplied by the whole fuel units consumed and divided by `settings_t::get_fuel_unit_cost_divider()`. A vehicle that switched mode pays the duty of the mode it was using. A battery or fuel-cell mode with no duty series of its own uses the electric duty at the same unscaled basis as the electricity price.

## 14. Call sites that use the reference figure

`vehicle_desc_t::get_reference_fuel_per_km(mode)` supplies a non-zero cruise figure to delivery cost, consist orders and the vehicle windows. It returns the stored `fuel_per_km`; for a land mode with only `fuel_per_kwh`, it derives the solo cruise figure as described in section 6.2.

- `vehicle_t::calc_delivery_cost` multiplies `get_fuel_cost_per_unit() * get_reference_fuel_per_km()`.
- `vehicle_t::matches_consist_order_element` applies the `min_fuel_per_km` and `max_fuel_per_km` test to `get_reference_fuel_per_km()`.
- `gui/consist_order_gui.cc` uses the reference figure for `line_fuel`.
- `gui/fleet_management_frame.cc` uses the reference figure for the fuel rate and fuel cost rows, and adds the duty component to the fuel cost row. The steam fuel-rate unit is `"g/km"`.
- `gui/components/gui_convoy_assembler.cc` uses the reference figure for the per-mode fuel rate and cost columns, adds the duty component to the fuel cost column, and shows the duty component in its own row or column.
- `gui/convoi_detail_t.cc` uses the reference figure for the vehicle line and both fuel cost calculations, and shows the duty component in the `SPEC_FUEL_DUTY` row. The vehicle line shows the mode's unit (`Wh/km`, `mL/km`, `g/km` or `units/km`).

**Remaining work — functionally incomplete.** The convoy assembler and the consist details window still quote one vehicle's reference figure; a whole-consist estimate is not implemented. The task is recorded with its acceptance conditions in [project-roadmap](../project-roadmap.md#whole-consist-fuel-estimate-in-the-vehicle-windows). The charge itself uses the whole consist and is not affected.

The UI exposure of every fuel model input and cost layer, including the Fuel Duty curves and
per-kilometre duty rows, is registered in [fuel UI exposure](fuel-ui-exposure.md).

## 15. Savegame and network

- `karte_t::fuel_rdwr` serialises the engine-type price series and, from Extended save revision 31, the sparse `fuel_duty` series. An earlier save loads an empty duty series.
- `settings_t::rdwr` saves `trailing_drag_percent[]` from Extended save revision 33; an earlier save uses the constructor defaults.
- `vehicle_t::rdwr_fuel_mass` saves `fuel_mass_kg[]` and `fuel_burn_fraction[]` from Extended save revision 34. An earlier save loads an empty tank.
- `vehicle_t::fuel_remainder_milli[]` is saved from Extended save revision 30 and is signed from revision 32.

`fuel_density` is configuration, not savegame state. Follow [savegame-versioning](../savegame-versioning.md) and [sync-and-determinism](../sync-and-determinism.md). The charge consumes no random numbers.

## 16. Performance

The measured baseline is in [performance](../performance.md): `vehicle_t::calc_fuel_consumption` is 2.490 per cent inclusive of server CPU on the canonical fixture.

The charge calls neither `calc_max_physical_speed` nor `calc_effective_target_speed` and calls no transcendental function while a consist is moving. It computes:

- the resistance force and the work once per consist per movement step in `convoy_t::calc_move`;
- the active drag coefficient and its mass scaling once per loading change, in `convoi_t::update_weight_summary`;
- the per-vehicle traction share only when more than one vehicle supports the active mode;
- the auxiliary once per vehicle per sync step, with a zero rate returning immediately.

The fuel mass invalidates the cached weight summary only after a 100 kg change, so the physical-speed solve is not rerun every frame.

## 17. Checks

The engine-side checks below are the review checklist. The canonical performance measurement and the pakset comparative checks remain open.

1. Flat ground produces zero gradient work for every waytype, and the way base appears once in `weight_sin`.
2. A consist braking from line speed to a stand charges no positive traction fuel, and a consist accelerating from that stand charges work equal to the change in kinetic energy plus resistance, within rounding.
3. Two traction modes of one vehicle hauling the same load at the same speed imply the same work; their charges differ only by the specific consumption, the transmission and the fuel price.
4. A mode with `fuel_per_kwh = 0` and a non-zero `fuel_per_km` reproduces the reference burn at the reference condition.
5. A direct `fuel_per_kwh` mode charges `fuel_per_kwh * (rail work / (gear * power_output_ratio))`, and `get_reference_fuel_per_km` uses the same factor; a diesel/electric pair at the same duty differs only by specific consumption and auxiliary.
6. An aircraft burns its cruise figure in steady flight, more per kilometre on a short sector than a long one, and less when flying empty.
7. A vessel burns its reference figure at the design speed and reference mass, less when light, and less per kilometre when slowed.
8. A full tank holds `range * reference_fuel_per_km` whole units, the fuel mass equals that load through the density ratio, and the live mass falls as it burns.
9. A refuel never reduces fuel already aboard, never exceeds the tank, and loads the leg to the next replenishment point plus both reserves.
10. A vehicle standing in an active state for one hour books `aux_fuel_per_hour`, and a vehicle in a depot or laid over books no auxiliary.

## 18. Maglev electrification

The pakset models its maglev stock as `engine_type=electric`, because a guideway delivers power by construction. `weg_t::set_desc` sets `IS_ELECTRIFIED` on a `maglev_wt` way when the way is created or loaded. The flag is derived state: `weg_t::rdwr` restores only `HAS_SIDEWALK`, so the flag is rebuilt on every load and needs no savegame revision.

`weg_t::get_max_speed(bool needs_electrification)` guards the way-object lookup. A maglev guideway has no overhead-line way object, so the function returns the way's own `max_speed` when the lookup is empty. An electric maglev consist therefore traverses a plain guideway tile without a separate electrification object, and `convoi_t::needs_electrification()` reports maglev stock as electrified.

The pakset side is in `New/ai/fuel/consumption-recalibration.md` section 5.5.

## 19. Coordination with the pakset

The pakset recalibration is specified in the pakset knowledge base at `New/ai/fuel/consumption-recalibration.md`. It expects the keys, defaults and force law stated in sections 4 to 12 here: `fuel_per_kwh`, `fuel_per_km`, `aux_fuel_per_hour`, `regen_braking_percent`, `fuel_ref_weight`, `fuel_model`, one net-of-tax price series per engine type in `config/fuel.tab`, `fuel_density` for each volume fuel, and sparse additive duty series in `config/prices.tab`. The engine side is implemented in the checked-out tree; the pakset values remain a separate pakset task.

The charge reads the consist's one drag coefficient, so the pakset states one drag value and both the movement model and the fuel charge use it.

## 20. Open questions

- Should the gradient work use the tile's actual height change divided by `meters_per_tile`, rather than the `current_friction` ramp? A frame that spans a gradient boundary charges the whole frame at one friction value.
- Is the declared `regen_braking_percent` a share of the braking work at the wheels, net of conversion losses, and should the credit be limited by line receptivity?
- Which vehicles have a measured `aux_fuel_per_hour`, and which will take zero until measured?
- Is the air mass scaling `air_resistance * m / m_ref` adequate, or does a full induced-drag term belong in a later design?
