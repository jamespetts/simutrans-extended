---
status: draft
verified: engine ex-15 @ 95dcd9caa5 plus the working tree; pakset New @ 2e423538d plus the working tree
---
# Fuel specific consumption boundary: per engine/motor kWh

**Covers**: the unit boundary of `fuel_per_kwh`, the conversion of rail work to output work in
the charge, and the pakset migration.

## Problem

`vehicle_t::calc_fuel_consumption` charges `fuel_per_kwh × fuel_step.work`. `fuel_step.work`
is measured at the rail. `fuel_per_kwh` is therefore implicitly **per rail kWh**.

The pakset derives that figure as `BSFC / density / transmission`, while `gear` independently
applies a transmission multiplier to `power` and `tractive_effort`. The two can disagree. On
the Class 99, `gear=50` and `fuel_per_kwh=282` (derived at 0.85 transmission) imply 50 per cent
and 85 per cent transmission, a **1.70×** mismatch. That is two owners for one physical
quantity and a violation of the single-source rule.

## Decision

`fuel_per_kwh` is **per kWh at the engine or motor output**, not per rail kWh. The engine
converts the rail work to output work through the same transmission factor that the movement
uses:

```
transmission = gear/100 × power_output_ratio/100
output_work  = fuel_step.work / transmission
fuel         = fuel_per_kwh × output_work + auxiliary × time
```

If `gear` is used for a continuous rating or another derating rather than pure transmission,
add a separate per-mode `transmission_efficiency` and use that same value in the movement and
the charge. A continuous-rating factor must not be used as the fuel transmission.

## Current implementation

The engine implements the boundary. `vehicle_desc_t::get_transmission_factor(mode)` returns
`(gear / GEAR_FACTOR) * (power_output_ratio / GEAR_FACTOR)`, with `GEAR_FACTOR` 64.
`vehicle_t::calc_fuel_consumption` divides the rail work by that factor when the mode uses the
stored `fuel_per_kwh`; a zero factor means no drive and no work charge. The `fuel_per_km` reference
form is a vehicle burn at the reference condition and is not divided. `get_reference_fuel_per_km`
divides the reference rail force by the same factor for the direct form, so the displayed and
booked fuel per kilometre use the output boundary too.

The physics probe reports 2,398 checks: 2,316 pass, 0 fail and 82 not applicable; the per-vehicle
charge check uses the transmission. The pakset migration below is not yet applied, so the current
land `fuel_per_kwh` values still represent the old rail boundary and will overcharge until they are
converted.

## Pakset migration

Convert every land `fuel_per_kwh` to the output boundary by multiplying by the transmission
factor:

- diesel: 282 mL per rail kWh at 0.85 → **239.5 mL per engine kWh** (`200 g/kWh / 0.835 kg/L`);
- electric: 1,316 Wh per rail kWh at 0.80 → **1,053 Wh per motor kWh**.

`fuel_per_km` on water and air remains a vehicle burn at the reference condition; the pakset
must state whether its conversion is at the rail or output boundary and keep it consistent.
The pakset will apply the migration only after the in-game acceleration and fuel tests pass.

## Tests

1. A diesel locomotive with a known BSFC and known rail work charges
   `BSFC / density × output_work`; no double transmission.
2. Acceleration and fuel for the same train imply the same transmission within the stated
   uncertainty.
3. A bimode in both modes does the same mechanical work and differs only by specific
   consumption and auxiliary.
4. The existing physics identity and charge tests pass; the per-vehicle charge check uses the
   same transmission as the movement. The diesel/electric pair at the same duty remains a pakset
   migration check, because the two modes have different masses and installed power.

## Why this boundary

It makes one kWh mean one thing: kWh at the engine or motor output. The movement and the
charge read the same transmission, and the pakset no longer has to encode the same loss twice.
