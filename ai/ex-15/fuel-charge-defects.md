---
status: draft
verified: ex-15 @ 94fc3d2235 plus working tree (2026-12-11)
---
# Fuel charge corrections and open questions

**Covers**: the corrections that the pakset's 18-service comparative run required in the charge
described in [fuel-consumption-model](fuel-consumption-model.md), and the questions that run
leaves open. The run and its measurements are in the pakset knowledge base at
`New/ai/fuel/gate4-comparative-checks.md`; the engine probe is `New/ai/fuel/calibration_probe.h`,
and the raw output is in the pakset's `ai/temp/gate4-raw/`.

## 1. Corrections in the checked-out engine

### 1.1 The reference force converts the reference speed from km/h

`reference_resistance_force` in `descriptor/vehicle_desc.cc` reads
`vehicle_desc_t::get_mode_topspeed(mode)`, which is in kilometres per hour, and converts it with
`kmh2ms`. It does not pass the field to `speed_to_v`, which expects the internal vehicle-speed unit
(64/5 times km/h). The reference force is a conversion factor between the measured burn and the
specific consumption, not a movement state, so the direct km/h conversion is the correct one.

The reference force uses the reference mass `get_fuel_ref_weight_kg()` and the same resistance law as
the movement: the vehicle rolling coefficient, the additive way base and the active drag coefficient.
The auxiliary is not part of it; `aux_fuel_per_hour` is charged separately per unit time.

### 1.2 Aircraft climb converts the cruise speed from km/h

`air_vehicle_t::get_climb_fuel_charge`, called from `air_vehicle_t::hop` on the transition from
`departing` to `flying`, converts `get_mode_topspeed(mode_index)` with
`float32e8_t((uint32)get_mode_topspeed(mode_index)) * kmh2ms` before squaring it for the kinetic part
of `climb_height`. For the A320 the cruise speed is 230.0 m/s and the kinetic climb height is
2,697 m. For the 747-400 it gives the corresponding cruise-speed term.

### 1.3 The distance share is not capped

`vehicle_t::calc_fuel_consumption` charges the vehicle's share of the frame's work as
`steps / meters_to_steps(fuel_step.distance)`, without a cap at one. `vehicle_base_t::do_drive`
moves whole vehicle steps and `convoi_t::sync_step` carries the sub-step remainder in `sp_soll`.
A frame whose step count rounds down therefore charges its fraction, and the frame that drives
the carried remainder charges the corresponding extra fraction. The work is neither lost nor
charged twice, and a consist held at a signal charges only the distance it drives.

### 1.4 Regenerative credit is carried

`vehicle_t::add_fuel_remainder` treats a negative total as a credit: it stores the whole negative
amount in the mode's `vehicle_t::fuel_remainder_milli[]` entry and books no whole units. Later
charges consume the credit before any whole unit is booked. A braking frame whose regenerative
share exceeds its charge therefore offsets future consumption instead of being clamped to zero.
The accumulator is signed and saturates at the minimum `sint32` value.

### 1.5 One active drag coefficient per vehicle

`active_drag_coefficient` selects one quadratic coefficient per vehicle from the vehicle's fuel model:

- land: `air_resistance`;
- air: `air_resistance × live mass / fuel_ref_weight`;
- displacement hull: `water_resistance`, scaled by `(vessel displacement / reference mass)^(2/3)`,
  the vessel being the hull plus the vehicles coupled behind it up to the next hull, or
  `air_resistance` when the vehicle has no water key;
- non-displacement hull and hovercraft: `air_resistance`, unscaled.

`adverse_summary_t::finalize` aggregates the coefficients with one rule per medium: land uses
`cf_lead + k × Σcf_trailing`, with `k` from `settings_t::get_trailing_drag_percent`; water sums every
hull; air is one aircraft. The charge reads the movement force, so the movement and the fuel cannot
disagree about the coefficient.

**Consequence for the pakset.** The land rule multiplies each trailing vehicle's stored coefficient by
`k`, so each object must store a standalone coefficient. A trailer whose value was written as an
increment must be re-expressed as a standalone drag before the engine's rule reads it as intended. The
road table's tractor and semi-trailer values are the relevant case; the pakset document
`New/ai/fuel/gate4-comparative-checks.md` section 6 records the steady 85 km/h ratio with both
vehicles read.

## 2. The charge in one paragraph

`convoy_t::calc_move` stores the frame's mechanical work, distance, duration, midpoint speed and the
one resistance force in `convoi_t::fuel_step_t`. Each vehicle that supports the active mode takes its
share of the force, multiplies by the mode's specific consumption, subtracts its
`regen_braking_percent` share of negative work, applies the distance share, and adds the result to the
mode's signed remainder. The specific consumption is a measured `fuel_per_kwh` per engine or motor
output kWh, or a value derived from a measured `fuel_per_km` at the reference condition through the
one force. The direct form divides the rail work by `gear * power_output_ratio`; the reference form is
already at the rail boundary. The auxiliary is charged separately per unit time by
`vehicle_t::charge_standing_aux`. Whole units are booked to
`ATV_FUEL_COST` and, where the pakset defines a duty series, to `ATV_FUEL_DUTY`. The full
specification is in [fuel-consumption-model](fuel-consumption-model.md).

## 3. Open questions

1. **Regenerative meter boundary.** Is the declared `regen_braking_percent` a share of the braking
   work at the wheels, net of conversion losses, and should the credit be limited by line
   receptivity? The pakset sets 35 on electric stock introduced from 1990 and 0 elsewhere.
2. **Gradient term.** `vehicle_t::calc_drag_coefficient` ramps `current_friction` by 23 per uphill
   tile and decays by 13 per flat tile. The map has only level, up and down steps, so the ramp is a
   proxy for a step function. Should the slope work use the tile's actual height change divided by
   `meters_per_tile`? Do the ramp constants reproduce the same work as the height change on a
   representative climb and descent? A frame that spans a gradient boundary currently charges the
   whole frame at one friction value.
3. **Auxiliary rate.** `aux_fuel_per_hour` is a measured per-mode value, default 0, set by the
   pakset. The engine has no derived steam, electric, tram, road or diesel default, no passenger
   hotel term and no water `alpha` share. Which modes have a measured rate, and what the rate is, is
   the open question. The time-based charge is specified in
   [standing-auxiliary](standing-auxiliary.md).
4. **Split quantities.** Several physical quantities still have two representations. The main ones
   are:
   - The specific consumption is one equation with two measured inputs. A mode stores a measured
     `fuel_per_kwh` at the engine or motor output, or a measured `fuel_per_km` that the engine
     converts through the reference resistance force. The direct form divides the rail work by
     `gear * power_output_ratio`. The `fuel_per_kwh = 1` sentinel is removed from the pakset; the
     engine keeps a loader compatibility path that reads it as the reference-burn form with a
     warning. A mode with both non-zero is a data error.
   - `weight` against `fuel_ref_weight`: `fuel_ref_weight` is the reference mass at which
     `fuel_per_km` was measured, not a live mass. The live mass is `vehicle_t::sum_weight`, which
     includes the per-mode fuel mass. Movement and the charge read the same live mass.
   - Rolling resistance: `rolling_resistance` is the vehicle's own coefficient and
     `get_friction_of_waytype` is the way's own coefficient. Both layers are in the one force, so a
     recalibration changes acceleration and hill speed by design; it is not a split.
   - Range: `range` is a static descriptor value that the pakset derives from the tank capacity and
     the reference-condition charge. It is not a runtime dynamic value.
   - Battery and fuel-cell cost: the mode's `fuel_per_kwh` already includes the round trip, and
     `vehicle_desc_t::get_fuel_cost_per_unit` charges the electricity price once, unscaled. The
     efficiency is not applied twice.

## 4. Effect on the pakset comparative checks

The table records the direction each correction moves the check. The figures are the
booked-to-arithmetic or model-to-measurement ratios from the pakset run; they are not a
recalibration.

| Correction | Checks that move | Direction |
|---|---|---|
| Water speed unit | SS Great Western | 128 to 1.00 against the 60.0 kg/km target (1.09 against the crossing's 54.79 kg/km equivalent) |
| Air climb unit | A320, 747-400 | +1.6 per cent and +0.5 per cent on the sector |
| Distance share | all, most at low speed | +0.2 to +14 per cent |
| Regenerative credit | Class 357, Class 390 | −1 to −17 per cent on stop-start |
| One active drag coefficient | 40 t lorry and every land check | The charge reads the movement force and the per-medium aggregation. The road table must store a standalone coefficient on each object so that the trailing share applies to a physical value. |

The road figure is the important consequence of the single source: the fuel charge no longer adds
a second, larger drag coefficient. A pakset object whose `air_resistance` is the movement default
will under-record fuel air drag until the pakset sets a physical value.
