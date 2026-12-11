---
status: draft
verified: ex-15 @ 94fc3d2235 plus working tree (2026-12-11)
---
# Cruise altitude

**Covers**: the pak keys that state each aircraft's cruising altitude in metres or feet, the
approximate mapping from that altitude to the game's visual flight level, and the true
altitude in the climb fuel charge. The engine implements `vehicle_desc_t::cruise_altitude`,
the feet conversion in makeobj, the visual mapping in `air_vehicle_t::calc_altitude_level`
and the climb-charge formula in `air_vehicle_t::get_climb_fuel_charge`. The pakset states a
cruise altitude on 213 of its 230 air objects; the remaining 17 use the fallback. The
`departing` case of `air_vehicle_t::hop` books the climb and ground charges when the mode has a
specific fuel consumption; a reference-form mode derives that consumption from `fuel_per_km`,
and the inner block checks the reference burn and reference mass. The visual level is
independent of the fuel fields. The fuel and mass context of the climb charge is in
[aircraft-fuel-mass](aircraft-fuel-mass.md); the pakset derivation is in
`New/ai/fuel/air-reaudit.md` section 3 and `New/ai/fuel/air-altitude-ground.md`.

## 1. The visual level and the real altitude

`air_vehicle_t::calc_altitude_level(speed_limit_kmh)` sets

```
speed_level = clamp(speed_limit_kmh / 33, 5, 30)
altitude_level = speed_level
if cruise_altitude != 0:
    altitude_level = clamp(5 + (cruise_altitude * 25 + 10,000) / 20,000, 5, 30)
landing_distance = speed_level - 1
```

`altitude_level` is a **rendering** height, in units of `TILE_HEIGHT_STEP` z steps. It exists
to draw the aircraft at a plausible height above the map and to time the visual climb and
descent. It is not a pressure altitude and it has no physical unit.

The climb charge must not treat the rendering height as the aircraft's altitude. At
`TILE_HEIGHT_STEP = 8`, the A320's speed-derived fallback level is 25, which is 200 m, while
the altitude stated for it is 11,918 m; the climb term would be understated by about a factor
of fifty. The pak key
therefore stores the real altitude separately, and `air_vehicle_t::hop` reads it for the
charge. The two quantities are independent: `calc_altitude_level` derives the visual level
from the altitude key and the design speed, and `air_vehicle_t::get_climb_fuel_charge` derives
the charge from the altitude key and the cruise speed. For an object with a non-zero altitude
the visual level does not enter the charge. For an object without the key, the charge formula
falls back to the visual level, as section 4 describes.

Every call to `calc_altitude_level` passes `desc->get_topspeed()`. The parameter is used only
by the speed-derived fallback level and by `landing_distance`; it is not a current speed
limit.

## 2. The field and the two pak keys

The pak keys are:

```
cruise_altitude_meters=<metres>
cruise_altitude_feet=<feet>
```

The internal field is `vehicle_desc_t::cruise_altitude`, a `uint16` in **metres**. Only the
metres value is stored and written to the pak; the feet key exists so that a pakset can state
the published figure in the unit it is published in, and `makeobj` converts it.

The conversion is exact: 1 ft = 0.3048 m, so

```
metres = (feet x 3048 + 5000) / 10000      // integer arithmetic, rounded to the nearest metre
```

The rules in `descriptor/writer/vehicle_writer.cc`, in `vehicle_writer_t::write_obj`, the
makeobj side that reads `.dat` files, are:

1. only `cruise_altitude_meters` -> use it;
2. only `cruise_altitude_feet` -> convert and round;
3. both -> convert the feet and compare with the metres value. If they differ by 1 m or less
   (rounding only), accept the metres value. If they differ by more than 1 m, report an error
   naming the object and refuse to build it: two different values for one measured quantity is
   a data error, and silently choosing one would hide it;
4. neither -> 0, and the engine takes the speed-based fallback in section 3.

Worked conversions: 35,000 ft = 10,668 m; 37,000 ft = 11,278 m; 25,000 ft = 7,620 m;
60,000 ft = 18,288 m.

The field is the **typical cruising altitude** of the type. It is a published physical quantity;
record the original feet (or metres) and the source in the pakset's row. Do not choose the
altitude to make the fuel charge fit: the absolute rule in the pakset's `AGENTS.md` forbids
writing a derived value into a measured field. If no published cruise altitude exists, the
pakset may use the published service ceiling and mark the row as an estimate, or leave both
keys out and accept the fallback; in the first case the field holds a proxy for the cruise
altitude, not the cruise altitude itself. Section 6 records the coverage and the rule the
pakset applied.

The same key is used for every air vehicle, including airships. An airship with `fuel_model=5`
takes no wing-lift climb charge, so the key affects only its visual level; that is still
useful, because an airship cruises far lower than an aeroplane and should be drawn lower.

## 3. The visual mapping

The game has 26 visual levels, 5 to 30. Map the altitude linearly onto them:

```
level = 5 + round(altitude_m / 20,000 x 25)
level = clamp(level, 5, 30)
```

The range 0 to 20,000 m covers every aircraft in the pakset, including the Concorde at about
18,000 m. Each level is 800 m, so two aircraft within 800 m share a level; that is the
coarseness the user accepted. The function is monotonic, so the relative order of every pair
of aircraft is preserved until the top of the range, where 20,000 m and above share level 30.

Worked levels:

| Type | Cruise altitude | Level |
|---|---|---:|
| Concorde | 18,000 m | 28 |
| Airbus A320 | 11,918 m | 20 |
| Boeing 747-400 | 10,668 m | 18 |
| ATR 42-500 | 7,600 m | 15 |
| de Havilland Tiger Moth | 1,500 m | 7 |
| LZ 127 airship | 198 m | 5 |

The altitude key replaces the speed-derived value used for the drawing:

```
speed_level = clamp(speed_limit_kmh / 33, 5, 30);
if (desc->get_cruise_altitude() != 0) {
    altitude_level = clamp(5 + (desc->get_cruise_altitude() * 25 + 10,000) / 20,000, 5, 30);
} else {
    altitude_level = speed_level;
}
```

The implementation uses `min(30, max(5, ...))`; the `clamp` above is shorthand. Every call
passes `desc->get_topspeed()` as the argument, so the fallback is based on the type's design
speed, not on the current speed or the line's speed limit.

**`landing_distance` stays on the speed-derived value.** It is not a height: it sets
`touchdown = route.get_count() + landing_distance - 1`, the block reservation from
`touchdown - landing_distance` and the holding-pattern position. Those are approach-spacing
game mechanics, and changing them with a cosmetic altitude would alter runway occupancy and
separation for every aircraft. Keep

```
landing_distance = clamp(speed_limit_kmh / 33, 5, 30) - 1
```

independently of the cruise-altitude field, so the approach behaviour is unchanged. This is the
approximation the design allows: the drawing follows the real altitude, the approach spacing
stays on the speed formula.

The map is coarser than the speed-derived fallback: the A320 is level 20 at 11,918 m and
would be level 25 at its design speed. The height is relative to the local terrain and the
aircraft is still drawn well above it, so the change is cosmetic. If a later pakset wants the
jets drawn higher, the range and the level count are the two constants to change, in one
function.

The level is a **rendering map**, not a real altitude. It makes no claim to metres or to a
pressure altitude; the real value is `vehicle_desc_t::cruise_altitude`, used by the climb
charge. Do not convert the level back to metres, and do not replace the map with a physical
altitude scale. The same applies to the tile height: `TILE_HEIGHT_STEP` and the slope geometry
are game units, not a real grade, and must not be converted to degrees.

## 4. The climb charge

The formula uses the field when it is non-zero; the visual level is only the fallback:

```
climb_height = altitude_m + v^2 / (2 g)
climb        = 0.65 x lift_to_drag x climb_height / 1,000
charge       = fuel_per_km x (m / fuel_ref_weight) x climb
```

with `lift_to_drag` 17 for turbine and 14 for every other engine, `v` the cruise speed in
metres per second and `g` 9.80665 m/s^2. If `cruise_altitude` is 0, the formula uses
`altitude_level * TILE_HEIGHT_STEP`, the speed-derived visual height.

The formula is implemented in `air_vehicle_t::get_climb_fuel_charge`. `air_vehicle_t::hop`
calls it from the `departing` case, together with
`air_vehicle_t::get_ground_fuel_charge`, when the mode has a specific fuel consumption:

```cpp
if (mode_index != 0xFF && !desc->get_specific_fuel_consumption(mode_index).is_zero())
```

`get_specific_fuel_consumption` returns the stored `fuel_per_kwh` when the mode states it
(except the old `fuel_per_kwh == 1` compatibility marker, which the engine reads as the
reference form), and derives the consumption from `fuel_per_km` and the reference force when the
mode states the reference form. The inner block then requires a non-zero `get_reference_fuel_per_km(mode_index)`
and a non-zero `get_fuel_ref_weight_kg()`. A reference-form air pak therefore books the climb
charge, and the ground charge when the pak declares `ground_fuel_km`, from its `fuel_per_km`; it
does not need a `fuel_per_kwh` value. An air mode that states only
`fuel_per_kwh` has no reference burn for these formulas, so the inner check skips them; a mode
that states both is rejected by makeobj.

For an object with a non-zero altitude, the charge uses the exact metres and the drawing uses
the quantised level; the visual coarseness cannot affect the fuel. For an object without the
key, both the drawing and the charge formula fall back to the speed-derived level, which is
the height the 17 objects in section 6 were computed with.

## 5. Code map

| Concern | Function or field |
|---|---|
| The value | `vehicle_desc_t::cruise_altitude`, a `uint16` in metres |
| The `.dat` keys and the feet conversion | `descriptor/writer/vehicle_writer.cc`, `vehicle_writer_t::write_obj` (makeobj) |
| The pak read and write | `descriptor/reader/vehicle_reader.cc` (engine, extended version 19), `descriptor/writer/vehicle_writer.cc` (makeobj) |
| The pakset checksum | `vehicle_desc_t::calc_checksum`, so two paks that differ only in altitude are detected as different |
| The visual level | `air_vehicle_t::calc_altitude_level`, `vehicle/air_vehicle.h` |
| The height used for drawing | `air_vehicle_t::target_height`, `flying_height`, `move` |
| The approach spacing (unchanged) | `air_vehicle_t::landing_distance`, set from the speed formula |
| The climb-charge formula | `air_vehicle_t::get_climb_fuel_charge` |
| The ground-charge formula | `air_vehicle_t::get_ground_fuel_charge` |
| The departure booking condition | `air_vehicle_t::hop`, `!desc->get_specific_fuel_consumption(mode_index).is_zero()` |
| The fuel booking accumulator | `vehicle_t::add_fuel_charge` |
| The fallback | `altitude_level * TILE_HEIGHT_STEP` when the field is 0 |

The savegame does not need a new field: `altitude_level` is derived when the vehicle is
created and reloaded, and the descriptor comes from the pak. A save loaded with a pak that has
no key takes the fallback.

## 6. The pakset data

The pakset states a cruise altitude on 213 of its 230 air objects. All 230 state a non-zero
`fuel_per_km`, `fuel_ref_weight`, `air_resistance` and `ground_fuel_km`, so every one satisfies
the departure booking condition in section 4. 48 use a published cruise
altitude (the pakset's grade `DERIVED`, medium confidence; Concorde high), 150 use a published
service ceiling (grade `ESTIMATE`, low), and 15 use the figure of the type they were derived from
(grade `ESTIMATE`, very low). The remaining 17 have no published cruise altitude or ceiling and
state no key: the Boeing 727 family, the Douglas DC-8-10, the Fokker F27 family and the mail
monoplane. Those 17 keep the fallback altitude, and their `fuel_per_km` is unchanged, so with the
fallback climb booked their sector burn is preserved at the value they were computed with.

A **documented type** has a published sector burn; a **modelled type** has none, and its
`fuel_per_km` is the drag-thrust cruise flow at the reference mass.

For a documented type, `fuel_per_km` was recomputed as

```
q_new = b x 1,250 x D / (D + K + T)
```

where `b` is the published sector burn in kilogrammes per kilometre, `D` the reference sector
in kilometres, `K` the climb kilometre-equivalent from the stated altitude and `T` the stated
`ground_fuel_km`. The intended charge `q x (D + K + T)` therefore reproduces the published
sector burn. The formula applies only to documented types. The per-object arithmetic, source and
grade are in the pakset's `New/ai/fuel/air-altitude-ground.md` and its CSV; the published
sector burns and the model are in `New/ai/fuel/air-reaudit.md`.

## 7. Acceptance tests

1. Every aircraft with a cruise altitude draws at a level consistent with its stated altitude:
   the Concorde above the A320, the A320 above the 747-400, the 747-400 above the ATR, the
   ATR above a biplane, the airship lowest.
2. Two aircraft 800 m apart may share a level; the order is never reversed.
3. An object with no key draws at the speed-derived level. Its climb formula falls back to
   `altitude_level * TILE_HEIGHT_STEP`, and its ground charge, where the pak states
   `ground_fuel_km`, is booked at departure with the climb charge (section 4).
4. At the reference mass, the A320's `get_climb_fuel_charge` result is 161.5 km-equivalent at
   11,918 m, not 32.0 at the visual-height fallback. The pakset's recomputed `fuel_per_km` is
   3,325 mL/km, down from 3,544; the booked 1,900 km sector total includes the climb and ground
   terms.
5. The visual level and the charge formula do not change each other: editing the level range
   moves the drawing only, and editing the altitude field moves both the drawing and the
   charge formula.
6. The approach spacing is unchanged: `landing_distance` still follows the speed formula, so
   runway reservations and holding patterns are determined by the speed formula, not by the
   visual altitude.
7. A feet-only object converts exactly: 35,000 ft stores 10,668 m and 37,000 ft stores
   11,278 m; a metres-only object stores its value unchanged.
8. An object stating both keys agrees within 1 m after conversion and builds; one that
   disagrees by more than 1 m fails the makeobj build with an error naming the object.
9. An air object that states only `fuel_per_km` books one climb charge, and one ground charge where
   the pak states `ground_fuel_km`, per departure, and the sector total matches the intended
   `q x (D + K + T)`.

## 8. Open questions

1. **Typical cruise or service ceiling.** The pakset uses a published cruise altitude where
   one exists, the service ceiling where one exists without a cruise figure, and a family
   analogue where neither exists, graded `ESTIMATE` for the last two; a ceiling is a different
   quantity from a typical cruise altitude, so those rows are a data-quality compromise. The
   pakset's absolute rule against fabricated measured values forbids choosing either to make the
   fuel charge fit.
2. **The top of the visual range.** 20,000 m covers every present object; a future hypersonic
   type would clamp at level 30. The range is one constant.
3. **Airship visual height.** Airships are drawn much lower than aeroplanes. The linear map
   already does that (the LZ 127 at 198 m is level 5), but a large airship at 1,000 m would be
   level 6, which may look too low against a tall map. This is cosmetic and can be tuned in
   the same function.
