---
status: draft
verified: engine ex-15 @ 94fc3d2235 plus working tree (2026-12-11)
---
# Standing auxiliary fuel

**Covers**: the per-mode `aux_fuel_per_hour` rate, the per-unit-time charge that
`vehicle_t::charge_standing_aux` applies, the states in which it accrues, and the pakset data it
needs. The charge equation is specified in [charge-method](charge-method.md); the governing model is
[one-force-design](one-force-design.md).

A **consist** is the set of coupled vehicles the engine drives as one unit. The code uses the historic
name convoy (`convoi_t`, `convoy_t`, `simconvoi.cc`); this note keeps the code name when it names a
function.

## 1. The rate

`aux_fuel_per_hour` is a general per-mode parameter in
`vehicle_desc_t::traction_mode_t::aux_fuel_per_hour`. It is in the mode's fuel unit per hour (grammes,
millilitres or watt-hours, as the fuel series uses), and its default is 0.
`vehicle_desc_t::get_aux_fuel_per_hour(mode)` returns the stored value; a mode whose pakset entry
declares no rate burns no auxiliary.

There is no derived default in the engine. The pre-package engine derived rates for steam, electric,
tram, road and diesel, added a passenger hotel term of `0.4 × capacity × fuel_per_kwh`, and removed a
water-specific `alpha` share from the water charge. All three are gone. The pakset sets
`aux_fuel_per_hour` from a measurement; the engine does not compute a rate from capacity, waytype,
engine type or a specific consumption.

## 2. The charge

`convoi_t::sync_step` calls `vehicle_t::charge_standing_aux(seconds)` for every vehicle in the convoy
in an active service state. The function returns without charging for a mode the vehicle does not
support, and for a mothballed vehicle; otherwise the charge is:

```
charge = aux_fuel_per_hour × seconds / 3600
```

`vehicle_t::charge_standing_aux(seconds)` computes that value, converts it to thousandths of the
mode's fuel unit, and passes it to `vehicle_t::add_fuel_remainder`. The remainder machinery carries
the sub-unit fraction and the signed credit, and `vehicle_t::burn_fuel_mass` reduces the per-mode fuel
mass by the whole units. The charge is in the fuel units of the mode, the same units as the rate.

The charge is time-based. It does not read `fuel_step_t::distance`, so a frame whose vehicle-step
count rounds down does not undercharge it, and a stopped vehicle accrues it.

## 3. The states in which it accrues

`convoi_t::sync_step` charges the auxiliary when the convoy state is not `INITIAL`, `EDIT_SCHEDULE`,
`LAYOVER`, `MAINTENANCE` or `OVERHAUL`. That excludes:

- depot storage and a convoy not yet in service (`INITIAL`);
- schedule editing (`EDIT_SCHEDULE`);
- a layover (`LAYOVER`);
- depot maintenance and overhaul (`MAINTENANCE`, `OVERHAUL`).

`vehicle_t::charge_standing_aux` also returns without charging when `vehicle_t::is_mothballed` is
true. The charge therefore accrues in the active service states, including loading, waiting for a
departure trigger or clearance, and replenishing while `wait_lock` holds the convoy. A locomotive
simmering at a platform, a train standing for a long connection and a bus idling at a terminus all
book their hourly rate.

## 4. The movement frame does not charge it

`vehicle_t::calc_fuel_consumption` charges only the work term:

```
charge = distance share × specific consumption × traction share × (positive work − regen credit)
```

It does not add an auxiliary term and does not multiply one by the distance share. The auxiliary is
charged only by `vehicle_t::charge_standing_aux`, so a frame that both moves and stands does not book
it twice.

## 5. The aircraft ground term is a distance, not a rate

The pre-package air charge applied 12 per cent of the cruise hourly burn while an aircraft was not
flying. That rate is removed. An aircraft instead stores `ground_fuel_km`, a per-vehicle distance in
kilometres at the reference cruise burn, and `air_vehicle_t::hop` charges it once at departure:

```
ground charge = reference fuel per km × (live mass / reference mass) × ground_fuel_km
```

`ground_fuel_km` is a named model parameter (a coefficient of the model rather than a measurement of
the world), not a second tank. It is charged at the transition into flight together with the one-off
climb charge; it is not charged per unit time and it does not use `aux_fuel_per_hour`.

## 6. The pakset data

The pakset supplies a measured `aux_fuel_per_hour` for each mode that has one. The gate-4 arithmetic
in the pakset's `New/ai/fuel/gate4-comparative-checks.md` records the measured remainders; the
evidence rules in `New/ai/evidence-standards.md` govern the rows. A mode with no measured rate keeps
0, which charges nothing. A value chosen to make a check pass is not a measurement and is not
allowed.

The pakset also supplies `ground_fuel_km` for each aircraft that has a measured or derived taxi and
ground burn. An aircraft without the key charges no ground term.

## 7. Acceptance tests

1. A vehicle with `aux_fuel_per_hour` standing still for one hour books exactly that rate, less the
   whole-unit remainder.
2. The same vehicle moving for one hour books the work charge plus the same hourly auxiliary, not
   twice the auxiliary.
3. A mothballed vehicle, a vehicle in a depot, a convoy in layover and a convoy in schedule editing
   book no auxiliary.
4. A vehicle loading, or waiting for a departure trigger or clearance, books its auxiliary while
   `wait_lock` holds the convoy.
5. Save and reload preserves the auxiliary remainder; a long stop does not lose the fractional part.
6. An aircraft charges the reference burn per kilometre, scaled by live mass against the reference
   mass, times `ground_fuel_km` once at departure, and no 12 per cent rate while taxiing.
