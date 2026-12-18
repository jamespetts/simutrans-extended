---
status: draft
verified: ex-15 @ bb6447b6f8, revision 34 (2026-12-18; Route distance cache leg load)
---
# Aircraft fuel mass

**Covers**: the fuel mass that every vehicle with a consumable fuel carries, computed from the leg it
is about to fly, the engine's own burn model and a reserve set in `simuconf.tab`. The mass is part of
the aircraft's movement mass and of the mass by which the fuel charge scales, so the two cannot
diverge. The engine implements `vehicle_t::fuel_mass_kg[]`, `vehicle_t::refuel_for_leg`,
`settings_t` and `config/fuel.tab`. The pakset supplies `fuel_density` for diesel, petrol and turbine
fuel in `config/fuel.tab`; the reference sectors and the recomputed rows are recorded in the pakset's
`New/ai/fuel/` files. The charge the mass feeds is described in
[fuel-consumption-model](fuel-consumption-model.md); the consist drag that uses the same mass is in
[consist-drag](consist-drag.md); the climb term's altitude is in
[cruise-altitude](cruise-altitude.md).

The implemented leg load is simpler than the average-mass solve of section 3: it is the reference
burn for the leg distance plus the two reserves, capped at the tank. Section 3 records the solve that
would account for the falling mass; it is not the algorithm in the checked-out code.

## 1. Why the feature is needed

The air charge is `fuel_per_km * m / m_ref`, where `m` is the consist mass and `m_ref` is
`vehicle_desc_t::get_fuel_ref_weight_kg()`. Before the fuel-mass state, the engine computed `m` as
the vehicle `weight` plus the payload and did not add the fuel. The `weight` is the published
operating empty weight (OEW), so an aircraft was charged on its tare plus payload and the ratio was
short of one by the fuel's share of the reference mass: 0.942 for the Airbus A320 on a 1,900 km
sector and 0.771 for the Boeing 747-400 on the 8,000 km sector in the pakset probe.

The forbidden fix is to write a mid-cruise mass into `weight`. The absolute rule in the pakset's
`AGENTS.md` reserves that field for the measured OEW. The implemented fix is the fuel-mass state:
the aircraft carries the fuel it will burn, the mass falls as it burns, and both the movement code
and the charge read that mass.

## 2. The state

`vehicle_t` holds one mass per traction mode:

```
uint32 fuel_mass_kg[vehicle_desc_t::MAX_TRACTION_MODES];
```

It has three uses, and all three read the same value:

1. `vehicle_t::recalculate_sum_weight` sets `sum_weight = desc->get_weight() + get_cargo_weight() +
   get_fuel_mass_kg()`, so the aircraft's own mass is tare + payload + fuel.
2. `convoi_t::update_weight_summary` reads `get_total_weight()`, so the convoy mass used by
   `convoy_t::calc_move`, `convoi_t::calc_max_physical_speed`, `convoy_t::calc_acceleration` and the
   brake calculation includes it.
3. The charge's mass ratio `m / m_ref` in `vehicle_t::calc_fuel_consumption` and in the air climb and
   ground charges reads the same live mass.

The fuel mass decreases when `vehicle_t::add_fuel_remainder` books the charge. `burn_fuel_mass`
converts the booked fuel units to kilogrammes through `get_fuel_unit_mass_ratio`, keeps the
sub-kilogramme part in `fuel_burn_fraction[]`, and deducts whole kilogrammes from `fuel_mass_kg[]`.
It is set by `vehicle_t::refuel_for_leg` at a depot departure or a replenishment point (section 3).
`convoi_t::invalidate_weight_summary()` is called when the value changes by 100 kg or more, so the
cached physical-speed solve and the cached summary are refreshed without invalidating every frame.

The field is saved in `vehicle_t::rdwr_fuel_mass`, at Extended save revision 34. A save written
before the field existed loads it as zero: the aircraft then charges its tare mass until its next
refuelling.

## 3. The fuel load for the next leg

The implemented load is `vehicle_t::refuel_for_leg(leg_metres, leg_known)`. It is called at a depot
departure and at a replenishment point. The leg `d` is the [Route distance](range-stops-replenishment.md#terms)
from the current visit to the next replenishment point, not the next stop;
`convoi_t::get_next_leg_metres` reads the cached route leg in vehicle steps, converts it to
metres with `settings_t::get_meters_per_tile()` and `VEHICLE_STEPS_PER_TILE`, and uses the
coordinate-based step estimate when a cache leg is unavailable. The depot departure path adds
the depot-to-first-entry distance.

The inputs are:

| Symbol | Meaning | Source |
|---|---|---|
| `W0` | tare + payload, without fuel | `desc->get_weight()` plus the cargo weight |
| `b` | cruise burn per kilometre in fuel units | `vehicle_desc_t::get_reference_fuel_per_km(mode)` |
| `rho` | fuel density in kilogrammes per fuel unit | `fuel_density[engine]` in `config/fuel.tab` (section 5) |
| `d` | leg distance in metres | `convoi_t::get_next_leg_metres` |
| `m_ref` | reference gross mass in kilogrammes | `vehicle_desc_t::get_fuel_ref_weight_kg()` |
| `p` | contingency and alternate reserve as a fraction of trip fuel | `fuel_reserve_percent` in `simuconf.tab` |
| `h` | final reserve | `fuel_reserve_minutes` at `fuel_reserve_speed_kmh`, section 4 |
| `T` | trip fuel | `b * d` thousandths of the mode's fuel unit |
| `R` | total reserve | `p * T + h`, in the same thousandths |

The implemented target is `T + R`, converted to kilogrammes and capped at the tank:

```
trip_milli    = b * d
percent_milli = trip_milli * p / 100
time_milli    = b * fuel_reserve_speed_kmh * fuel_reserve_minutes * 1000 / 60
target_kg     = get_fuel_mass_kg(mode, trip_milli + percent_milli + time_milli)
```

The load is capped at the tank, which is `range * b`. `refuel_for_leg` tops up: fuel already aboard
above the target is kept, so a vehicle that has just refuelled for a longer leg is not defuelled.
When no further replenishment point is known, the target is the full tank.

**The average-mass solve.** The charge model is linear in mass, so a more exact load would solve the
burn at the leg's average mass. This document's original derivation is retained for the pakset
analysis, but it is not the algorithm in the engine:

```
T = c * (W0 + h) / (1 - c/2 - c * p)
R = p * T + h
F = T + R
```

with `c = b * rho * d / m_ref`. It is the basis of the reference-sector rule in section 6; the
implemented leg load uses the reference burn at the start mass and leaves the falling mass to the
charge, which books the burn as it happens.

Worked example, Airbus A320, 1,900 km sector:

- `b = 3.778` litres/km, `rho = 0.800` kg/litre, so `b × rho = 3.022` kg/km;
- `W0 = 53.1 t`, `m_ref = 56 t`, `d = 1,900 km`, `c = 0.1025`;
- `p = 0.05`; `h = 0.5 h × 3.022 kg/km × 400 km/h = 0.604 t`;
- `T = 5.834 t`, `R = 0.896 t`, `F = 6.73 t`;
- average mass `= 53.1 + 0.896 + 2.917 = 56.91 t`, which is 1.016 of `m_ref`.

The charge therefore scales by about 1.02 over the sector instead of 0.948, and the A320's 0.942
returns to the measurement. The tank cap is `5,700 × 3.778 × 0.8 = 17.2 t`, well above 6.73 t.

## 4. Reserves and the `simuconf.tab` keys

Real reserves are taxi fuel, trip fuel, contingency, alternate, final reserve and any extra. The
feature models them with two terms: a percentage of the trip fuel for contingency and alternate, and
a time at a reference speed for the final reserve. Both are general settings, not air-specific, and
are set in `simuconf.tab` and read with `tabfileobj_t::get_int`.

| Key | Unit | Default | Meaning |
|---|---|---:|---|
| `fuel_reserve_percent` | per cent of trip fuel | 5 | contingency and alternate |
| `fuel_reserve_minutes` | minutes | 30 | final reserve at the reserve speed |
| `fuel_reserve_speed_kmh` | km/h | 0 | speed at which the final reserve is burned; 0 means the mode's design speed |

The reserve burn is `b * rho * fuel_reserve_speed_kmh`, in kilogrammes per hour. The taxi and ground
burn is not part of the reserve: the pak states it as `ground_fuel_km`, and
`air_vehicle_t::get_ground_fuel_charge` charges it once at departure.

The keys are fields of `settings_t`, with a default in the constructor, a read in
`settings_t::parse_simuconf` and a version-guarded write in `settings_t::rdwr`. They belong in the
user's `simuconf.tab`, not the savegame's pakset values, because they are the player's modelling
choice, not a property of any aircraft.

## 5. Fuel density

The air `fuel_per_km` is in fuel units, and the unit for turbine fuel is the litre (`config/fuel.tab`
declares it). The mass needs a density. The implemented key is a per-product entry in
`config/fuel.tab`:

```
fuel_density[diesel]=840
fuel_density[petrol]=745
fuel_density[turbine]=800
```

in grammes per litre, so 800 is 0.800 kg/litre. `karte_t::fuel_init` reads it and
`vehicle_desc_t::get_fuel_unit_mass_ratio` converts the volume. A fuel priced by mass sets 1,000. A
volume fuel with no declared density carries no modelled fuel mass. The existing `fuel.tab` header
already states the unit of each product, so the density belongs beside it; the price series does not
change.

Without the density the fuel mass would be 25 per cent too high, because one litre of jet fuel is
0.8 kg, not 1 kg.

## 6. One reference sector

`fuel_ref_weight` is a derived reference, not a measured physical property: it is the gross mass at
which `fuel_per_km` is quoted. The rule is

```
fuel_ref_weight = OEW + payload + reserve + half the reference-sector trip fuel
```

and the reference sector must be the same distance in three places: the derivation of
`fuel_per_km`, the derivation of `fuel_ref_weight`, and any comparative check that uses the pair.
The reserve in this rule is the one assumed when the pakset value is derived, recorded in the row's
basis; a player who changes `fuel_reserve_percent` shifts the actual reference mass by the same small
amount, which is accepted because the reserve is a few per cent of the mass.

The pakset's current rows use `OEW + payload + half the trip fuel` and omit the reserve, so they are
1 to 3 per cent low. They also mix sector lengths: the 747-400's `fuel_per_km` is derived over
11,000 km, which is the reference sector its `fuel_ref_weight` uses, while the gate's check 18 flies
8,000 km. A shorter sector carries less fuel, so the mass is below `m_ref` and the charge per
kilometre is below the long-sector average; the gate's anchor is the long-sector figure. The check
should use the reference sector, or the anchor should be restated for 8,000 km. This is a pakset and
gate-bookkeeping correction, not a reason to change `weight`.

## 7. Code map

| Concern | Function or field |
|---|---|
| Store the mass | `vehicle_t::fuel_mass_kg[]`, `fuel_burn_fraction[]`, `vehicle_t::rdwr_fuel_mass` |
| Include it in movement and charge | `vehicle_t::recalculate_sum_weight`, `vehicle_t::get_total_weight`, `convoi_t::update_weight_summary` |
| Set the load | `vehicle_t::refuel_for_leg`, called from `convoi_t::complete_replenishment` and the depot departure path |
| Burn it | `vehicle_t::burn_fuel_mass`, from `vehicle_t::add_fuel_remainder` |
| Invalidate the cache | `convoi_t::invalidate_weight_summary` |
| Reserves | `settings_t::fuel_reserve_percent`, `fuel_reserve_minutes`, `fuel_reserve_speed_kmh` |
| Density | `config/fuel.tab`, `karte_t::fuel_init`, `vehicle_desc_t::get_fuel_unit_mass_ratio` |
| Charge mass | `vehicle_t::calc_fuel_consumption`, the air climb and ground charges |

## 8. The pakset side

- `weight` stays the published OEW. The feature does not touch it.
- `fuel_ref_weight` stays the reference gross mass, recomputed by the rule in section 6 if the
  reserve term was omitted. It is a derived value, not a measurement.
- `fuel_per_km` stays the measured cruise burn at `fuel_ref_weight`.
- `range` must be the trip range on a full tank at the reference mass; the feature uses it as the
  tank cap. If the pakset's `range` includes reserves, the cap is overstated and should be restated.
- No value is fabricated to make a ratio equal one. If the charge after the feature is still low, the
  reference sector and the reserve assumptions are the place to look, not `weight`.

## 9. Acceptance tests

1. A320 on 1,900 km: the computed load is about 6.7 t; the booked sector burn returns from 0.942 to
   about 1.00 of the published figure; the aircraft's mass at landing is the reserve.
2. 747-400 on its reference sector: the trip fuel is about 126 t and the load about 135 t; the
   booked burn returns to about 1.0. On 8,000 km the mass is below `m_ref` by design, and the check
   states the figure for that sector.
3. A 500 km hop: the load is small, the charge ratio stays within the band, and no fuel-mass
   arithmetic divides by zero.
4. Take-off and climb use the fuelled mass: the take-off run is longer and the climb charge is
   computed from `get_total_weight()` including the fuel.
5. Save and reload: `fuel_mass_kg` survives, and a save written before the field existed loads with
   zero and refuels at the next replenishment point.
6. A leg longer than `range`: the load is capped, the aircraft does not divide by zero, and the
   existing out-of-fuel behaviour applies.

## 10. Open questions

1. **Refuel or carry for the rotation.** The specification refuels at every stop for the next leg.
   Aircraft on a multi-stop rotation may instead carry fuel for several legs; the per-leg rule is
   simpler and matches the way the engine charges each hop.
2. **Water.** Ships have the same split between `weight` and `fuel_ref_weight`. The same fuel-mass
   state would close it. This note covers aircraft first because the pakset's air values are already
   derived at a reference mass; water would need its own reference-sector check.
3. **Battery and hydrogen aircraft.** They have no liquid fuel. Their mass should include the battery
   or tank mass, which is a fixed installation, not a consumable; they are out of scope here.
4. **Airships.** Their `fuel_ref_weight` is the engine mass (5 t plus payload), a deliberate game
   compromise recorded in the pakset's air re-audit. The feature applies uniformly and does not
   resolve that compromise.
