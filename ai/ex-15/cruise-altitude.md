---
status: draft
verified: ex-15 @ 95dcd9caa5 plus working-tree one-force engine, fuel mass and revision 34 (2026-12-04)
---
# Cruise altitude

**Covers**: the pak keys that state each aircraft's cruising altitude in metres or feet, the
approximate mapping from that altitude to the game's visual flight level, and the use of the true
altitude in the climb fuel charge. The engine part is implemented: `vehicle_desc_t::cruise_altitude`,
the feet conversion in makeobj, the visual mapping in `air_vehicle_t::calc_altitude_level` and the
climb charge in `air_vehicle_t::get_climb_fuel_charge`. What remains is pakset data: a published
cruise altitude on every air object and the recomputed `fuel_per_km` values of section 6. The climb
charge it feeds is in [aircraft-fuel-mass](aircraft-fuel-mass.md); the pakset derivation it requires
is in `New/ai/fuel/air-reaudit.md` section 3.

The analysis below was written before the implementation. It remains the reasoning for the two keys
and the mapping; the current implemented description is in
[fuel-consumption-model](fuel-consumption-model.md).

## 1. The problem

`air_vehicle_t::calc_altitude_level(speed_limit_kmh)` sets

```
altitude_level = clamp(speed_limit_kmh / 33, 5, 30)
landing_distance = altitude_level - 1
```

`altitude_level` is a **rendering** height, in units of `TILE_HEIGHT_STEP` z steps. It exists to draw
the aircraft at a plausible height above the map and to time the visual climb and descent. It is not a
pressure altitude and it has no physical unit.

The climb charge in `air_vehicle_t::hop` nevertheless uses it as if it were metres:

```
const float32e8_t cruise_altitude((uint32)(altitude_level * TILE_HEIGHT_STEP));
const float32e8_t climb_height = cruise_altitude
    + cruise_speed * cruise_speed / (float32e8_t::two * fuel_g_accel);
```

With `TILE_HEIGHT_STEP = 8` and the pakset's `tile_height = 8`, the A320's climb height is 200 m, the
737-800's 204 m, the 747-400's 220 m and the ATR 42-500's 109 m. Their physical cruise altitudes are
7,600 to 11,000 m. The climb term is therefore about one fiftieth of the energy of a real climb, and
the pakset's `fuel_per_km` values absorb the difference. Section 3.3 of the pakset's air re-audit
quantifies it: with the physical altitude, the A320's climb charge rises from 32.0 to 151.4
km-equivalent and its `fuel_per_km` must fall by 5.7 per cent; the 737-800 and the ATR 42-500 fall by
about 11 per cent on their short sectors, and the 747-400 by 1.1 per cent on its 11,000 km sector.

## 2. The field and the two pak keys

The pak keys are:

```
cruise_altitude_meters=<metres>
cruise_altitude_feet=<feet>
```

The internal field is `vehicle_desc_t::cruise_altitude`, a `uint16` in **metres**. Only the metres
value is stored and written to the pak; the feet key exists so that a pakset can state the published
figure in the unit it is published in, and `makeobj` converts it.

The conversion is exact: 1 ft = 0.3048 m, so

```
metres = (feet × 3048 + 5000) / 10000      // integer arithmetic, rounded to the nearest metre
```

The rules in `descriptor/writer/vehicle_writer.cc`, in `vehicle_writer_t::write_obj`, the makeobj side
that reads `.dat` files, are implemented:

1. only `cruise_altitude_meters` → use it;
2. only `cruise_altitude_feet` → convert and round;
3. both → convert the feet and compare with the metres value. If they differ by 1 m or less (rounding
   only), accept the metres value. If they differ by more than 1 m, report an error naming the object
   and refuse to build it: two different values for one measured quantity is a data error, and
   silently choosing one would hide it;
4. neither → 0, and the engine takes the speed-based fallback in section 3.

Worked conversions: 35,000 ft = 10,668 m; 37,000 ft = 11,278 m; 25,000 ft = 7,620 m; 60,000 ft =
18,288 m.

The field is the **typical cruising altitude** of the type, not its service ceiling. It is a
published physical quantity; record the original feet (or metres) and the source in the pakset's row.
Do not choose the altitude to make the fuel charge fit: the absolute rule in the pakset's `AGENTS.md`
forbids writing a derived value into a measured field. If no published cruise altitude exists, use the
published service ceiling and say so, or leave both keys out and accept the fallback.

The same key is used for every air vehicle, including airships. An airship with `fuel_model=5` takes no
wing-lift climb charge, so the key affects only its visual level; that is still useful, because an
airship cruises far lower than an aeroplane and should be drawn lower.

## 3. The visual mapping

The game has 26 visual levels, 5 to 30. Map the altitude linearly onto them:

```
level = 5 + round(altitude_m / 20,000 × 25)
level = clamp(level, 5, 30)
```

The range 0 to 20,000 m covers every aircraft in the pakset, including the Concorde at about 18,000 m.
Each level is 800 m, so two aircraft within 800 m share a level; that is the coarseness the user
accepted. The function is monotonic, so the relative order of every pair of aircraft is preserved
until the top of the range, where 20,000 m and above share level 30.

Worked levels:

| Type | Cruise altitude | Level |
|---|---:|---:|
| Concorde | 18,000 m | 28 |
| Airbus A320 | 11,300 m | 19 |
| Boeing 747-400 | 10,700 m | 18 |
| ATR 42-500 | 7,600 m | 15 |
| de Havilland Tiger Moth | 1,500 m | 7 |
| LZ 127 airship | 200 m | 5 |

The level replaces the speed-derived value used for the drawing:

```
if (desc->get_cruise_altitude() > 0) {
    altitude_level = clamp(5 + (desc->get_cruise_altitude() * 25 + 10,000) / 20,000, 5, 30);
} else {
    altitude_level = clamp(speed_limit_kmh / 33, 5, 30);
}
```

**`landing_distance` stays on the speed-derived value.** It is not a height: it sets `touchdown =
route.get_count() + landing_distance - 1`, the block reservation from `touchdown - landing_distance`
and the holding-pattern position. Those are approach-spacing game mechanics, and changing them with a
cosmetic altitude would alter runway occupancy and separation for every aircraft. Keep

```
landing_distance = clamp(speed_limit_kmh / 33, 5, 30) - 1
```

independently of the new field, so the approach behaviour is unchanged. This is the separation the
user's "approximate" allows: the drawing follows the real altitude, the approach spacing stays as it
is.

`air_vehicle_t::calc_altitude_level` is called when a route is planned (the `calc_route` path), when
a vehicle is created or loaded, and when the flight state changes to `flying`; the argument remains
for the landing distance and the fallback.

A linear map makes jet aircraft visually lower than the present speed-derived values (the A320 moves
from 25 to 19). The height is relative to the local terrain and the aircraft is still drawn well above
it, so the change is cosmetic. If a later pakset wants the jets drawn higher, the range and the level
count are the two constants to change, in one function.

The level is a **rendering map**, not a real altitude. It makes no claim to metres or to a pressure
altitude; the real value is `vehicle_desc_t::cruise_altitude`, used by the climb charge. Do not convert
the level back to metres, and do not replace the map with a physical altitude scale. The same applies
to the tile height: `TILE_HEIGHT_STEP` and the slope geometry are game units, not a real grade, and
must not be converted to degrees.

## 4. The climb charge

The charge uses the field, not the visual level:

```
climb_height = altitude_m + v² / (2 g)
climb        = 0.65 × lift_to_drag × climb_height / 1,000
charge       = fuel_per_km × (m / fuel_ref_weight) × climb
```

with `lift_to_drag` 17 for turbine and 14 for every other engine, `v` the cruise speed in metres per
second and `g` 9.80665 m/s². If `cruise_altitude` is 0, the engine falls back to
`altitude_level * TILE_HEIGHT_STEP`.

This separates the two quantities: the charge uses the exact metres, the drawing uses the quantised
level. The visual coarseness therefore cannot affect the fuel.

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
| The climb charge | `air_vehicle_t::get_climb_fuel_charge`, called from the `departing` case of `hop` |
| The fallback | `altitude_level * TILE_HEIGHT_STEP` when the field is 0 |

The savegame does not need a new field: `altitude_level` is derived when the vehicle is created and
reloaded, and the descriptor comes from the pak. A save loaded with a pak that has no key takes the
fallback.

## 6. The pakset consequence

The field changes the climb charge for every aircraft, so every air `fuel_per_km` row must be
recomputed. The engine part is in place; this pakset pass remains. The air re-audit's section 3.3
gives the method and the size: the A320 falls 5.7 per cent, the 737-800 and ATR 42-500 about 11 per
cent, the 747-400 1.1 per cent, and the effect is largest on short sectors. The recomputation is a
single systematic pass:

1. add `cruise_altitude_feet` (or `cruise_altitude_meters`) to every air object from its published
   figure;
2. recompute each `fuel_per_km` as `b × 1,250 × D / (D + K + T)` with `K` from the physical altitude;
3. leave `fuel_ref_weight` and `weight` alone except for the reference-sector consistency rule in
   [aircraft-fuel-mass](aircraft-fuel-mass.md) section 6.

Until that pass is done, the values in the pakset are the ones inverted from the rendering height, and
turning on the field without recomputing them would overcharge every sector by the climb difference.

## 7. Acceptance tests

1. Every aircraft draws at a level consistent with its published altitude: the Concorde above the
   A320, the A320 above the 747-400, the 747-400 above the ATR, the ATR above a biplane, the airship
   lowest.
2. Two aircraft 800 m apart may share a level; the order is never reversed.
3. An object with no key draws at the old speed-derived level and charges the old climb term.
4. The A320's climb charge is 151.4 km-equivalent at 11,000 m, not 32.0, and its recomputed
   `fuel_per_km` keeps the 1,900 km sector at 1.00 of the published burn.
5. The visual level and the charge do not change each other: editing the level range moves the
   drawing only, and editing the altitude field moves both the drawing and the charge.
6. The approach spacing is unchanged: `landing_distance` still follows the speed formula, so runway
   reservations and holding patterns are the same as before for every aircraft.
7. A feet-only object converts exactly: 35,000 ft stores 10,668 m and 37,000 ft stores 11,278 m; a
   metres-only object stores its value unchanged.
8. An object stating both keys agrees within 1 m after conversion and builds; one that disagrees by
   more fails the makeobj build with an error naming the object.

## 8. Open questions

1. **Typical cruise or service ceiling.** This note uses the typical cruise altitude because the
   charge is the energy to reach the operating height. A service ceiling would raise the charge and
   require a larger downward revision of `fuel_per_km`. The user's wording, "cruising altitude",
   points to the typical figure.
2. **The top of the visual range.** 20,000 m covers every present object; a future hypersonic type
   would clamp at level 30. The range is one constant.
3. **Airship visual height.** Airships should be drawn much lower than aeroplanes. The linear map
   already does that (the LZ 127 at 200 m is level 5), but a large airship at 1,000 m would be level 6,
   which may look too low against a tall map. This is cosmetic and can be tuned in the same function.
