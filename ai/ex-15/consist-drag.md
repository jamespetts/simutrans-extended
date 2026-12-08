---
status: draft
verified: ex-15 @ 39db47c223 plus working-tree one-force engine, vessel-grouped water drag scaling, fuel mass and revision 34 (2026-12-08)
---
# Consist drag

**Covers**: how the engine combines the active drag coefficient of the vehicles in a consist, and the
rule that the resulting drag is used by both the movement code and the fuel charge. The engine part
is implemented in `convoy.cc` (`adverse_summary_t`, `active_drag_coefficient`), `settings_t` and the
vehicle format; the analysis below was written before the implementation. What remains is pakset
data: a standalone drag value for every object, and the rail and road recalibration of section 6.
The charge is described in [fuel-consumption-model](fuel-consumption-model.md); the aircraft mass
that the drag acts on is in [aircraft-fuel-mass](aircraft-fuel-mass.md).

`[USER-DIRECTION:2026-12-04]` One drag. The movement code and the fuel charge must read the same
coefficient. A separate fuel-only drag field is not allowed, because it lets one vehicle assert two
different resistances and lets a value fitted to fuel be checked against nothing. The engine has one
coefficient per vehicle and one aggregation per consist.

## 1. The field

A **consist** is the set of coupled vehicles that the engine drives as one unit (the code and the
engine's knowledge base also call it a convoy). The **leading** vehicle is the front one in the
direction of travel; every other vehicle is **trailing**.

`vehicle_desc_t::air_resistance` is a per-vehicle integer in hundredths of a newton per metre per
second squared. It is the vehicle's **standalone drag area** in the standard form

```
cf = 0.5 * rho * Cd * A          [N / (m/s)^2]
stored = round(cf * 100) = round(61.25 * CdA)
```

with `rho = 1.225 kg/m^3`, `Cd` the drag coefficient and `A` the frontal area in square metres. A
stored 306 is `cf 3.06`, which is `CdA 5.0 m^2`. The field keeps this meaning for every object,
whether it is leading or trailing.

A displacement hull uses `water_resistance` instead, a `uint32` in the same hundredth units. The
aggregation below applies to whichever coefficient the vehicle's `fuel_model` selects: `water_resistance`
for a displacement hull, `air_resistance` for a hovercraft, aircraft or land vehicle. A water object
that declares no `water_resistance` keeps the pre-key behaviour and uses `air_resistance`.

## 2. The consist formula

```
cf_consist = cf_lead + k * sum(cf_trailing)
```

where `cf_lead` is the leading vehicle's active value, `cf_trailing` is every other vehicle's active
value and `k` is a per-waytype fraction set in `simuconf.tab`:

```
trailing_drag_percent_road = 20
trailing_drag_percent_track = 20
```

The implementation is `settings_t::trailing_drag_percent[10]`, an array indexed by waytype. The
constructor sets 20 per cent for every waytype and 100 per cent for water and air; the reader accepts
`trailing_drag_percent_road`, `_track`, `_water`, `_monorail`, `_maglev`, `_tram` and `_narrowgauge`.
The array is saved at Extended save revision 33: a save written before it loads the constructor
defaults. `k` is a model of wake interference, not a measured property of any vehicle, which is why
it belongs in the user's configuration rather than in a `.dat` file or in the savegame's pakset
values.

A single-vehicle consist has no trailing terms, so it pays its own full drag with no factor applied.
Water aggregates by summing every hull's effective coefficient in full (section 5); air is one
aircraft.

## 3. Why not simply sum the field

A trailing vehicle is not in clean air. Its standalone drag area is what it would have on its own; behind
another vehicle most of its frontal area is shielded and it adds only the gap, the exposed bogies, the
skin friction and the tail wake. Summing the standalone values would overstate a train by three to
four times:

- a nine-coach train, each vehicle at `CdA` 5 m², sums to 45 m²;
- the physical total is about 13 m²: the lead's 5 m² plus eight increments of about 1 m².

The proportion reproduces that: `5 + 0.2 × 8 × 5 = 13 m²`, or `cf 7.96`, which at 225 km/h is
31 kN of drag. A lead-only coefficient of 1.08 charges about 4 kN, about half the measured
consumption of the Class 91 and Class 390 services.

## 4. What the factor should be

The measured increments divided by the standalone drag give:

| Case | Increment | Standalone | Implied `k` |
|---|---:|---:|---:|
| Semi-trailer, close-coupled, 11 to 12 m | 1.00 m² | 5.0 m² | 0.20 |
| Rail coach behind another | 0.5 to 1.0 m² | about 5 m² | 0.10 to 0.20 |
| Drawbar trailer behind a rigid lorry | 1.9 m² | about 6 m² | 0.32 |

A single value of 0.20 fits the close-coupled cases and understates the drawbar trailer. The
alternative is a per-waytype default (`trailing_drag_percent[rail]` and `[road]`) or a per-object
override; a single global value with the drawbar case recorded as an approximation is the simplest
start. The value is set once from the aerodynamic evidence and is not adjusted to make a fuel check
pass.

## 5. Where it is applied

The sum is computed in `adverse_summary_t::add_vehicle` and resolved in
`adverse_summary_t::finalize`, which `convoi_t::update_adverse_summary` calls when the formation or a
descriptor changes. `convoy.cc`, `active_drag_coefficient`, selects each vehicle's active
coefficient from `fuel_model`. The implemented rules are:

- Land: `cf_lead + (trailing_drag_percent[waytype] / 100) * cf_trailing_sum`.
- Water: `cf_all` when at least one vehicle declares `water_resistance`, so every hull contributes in
  full; otherwise the leading hull's coefficient, unchanged. In `cf_all` a displacement hull with a
  positive reference mass contributes `water_resistance * (M / m_ref)^(2/3)`, where `M` is the
  vessel's displacement: the live total weight of the hull plus every vehicle coupled behind it up to
  the next hull. Cargo carried by the vehicles behind a hull therefore raises that hull's drag, and
  in a tug-with-barges consist each barge hull scales by the live mass of that barge and its cargo.
  The hull's vessel group is open while vehicles are being added: `add_vehicle` closes it at the next
  hull, `finalize` closes it at the end of the consist, and vehicles coupled ahead of the first hull
  fall into the first group. The caller must therefore add vehicles in consist order, front first,
  which `convoi_t::update_adverse_summary` and `potential_convoy_t::update_adverse_summary` both do.
- Air: `air_resistance * mass_sum / m_ref` when the leading descriptor has a reference mass, otherwise
  `air_resistance`.

Every consumer then reads `get_adverse_summary().cf`:

- `convoy_t::calc_move`, for acceleration, gradient speed and braking distance;
- `convoi_t::calc_max_physical_speed` and `convoy_t::calc_acceleration`;
- `convoy_t::calc_min_braking_distance`, as `cf * v^2`;
- `convoy_t::calc_resistance_force`, whose work the fuel charge reads through `fuel_step_t`.

There is no second value and no fuel-only field. This is the user direction at the head of the note.

## 6. The pakset migration

The field must hold standalone drag on every object. The engine now applies `k` to every trailing
value, so the pakset's present road table, written in the increment convention, charges a trailer one
fifth of its intended drag until it is re-expressed:

- semi-trailer 61 -> about 306 (5.0 m^2), which `k = 0.2` turns back into 61;
- 13 to 14 m semi-trailer 70 -> about 352 (5.75 m^2);
- 1955 semi-trailer 80 -> about 398 (6.5 m^2);
- Eagle trailer 86 -> about 429 (7.0 m^2);
- drawbar trailer 116 -> about 582 (9.5 m^2);
- pre-1930 drawbar trailer 98 -> about 490 (8.0 m^2);
- mechanical-horse trailer 67 -> about 337 (5.5 m^2);
- articulated-bus rear section 61 -> about 306 (5.0 m^2).

Rail needs a physical derivation of its own. The sixty objects that carry `air_resistance` hold 1.05
to 1.40 and the rest take the 1.60 waytype default; those are movement tuning values, not measured
drag areas. A derivation like `New/ai/fuel/road-air-drag.md` must produce a standalone drag area for
every locomotive, multiple-unit car and coach, from published `Cd` and frontal area or from the
class's geometry, and the coach value is its standalone drag, not its increment.

**The lead-shielding residual.** A close-coupled trailer also reduces the towing vehicle's own base
drag by filling its wake. The ICCT measurement gives the tractor 4.22 m² in the combination against
about 4.9 m² bobtail. One value per object cannot be both the standalone and the in-combination
figure. The pakset should use the standalone value for objects that can lead alone and state the
residual for objects that are constrained to a combination; the effect is about 0.7 m² on a 40-tonne
tractor, which the factor can absorb only approximately. This is a recorded approximation of the
proportion model, not a hidden fudge.

## 7. Movement consequence

The same drag drives acceleration, hill-climbing speed and braking distance, so replacing the tuning
values changes how every train and lorry drives. The change is feasible with the pakset's physical
powers: a 508 t electric train at 225 km/h with `cf 7.96` needs about 1.9 MW of drag power and 0.4 MW
of rolling, well inside a Class 91's 4.7 MW, and a 372 t steam train at 65 km/h needs about 0.14 MW
against a 0.75 MW locomotive. The check to run is not whether the trains still move, but whether the
timetables and hill speeds the pakset was tuned for still hold; that is a movement-physics check, and
it must pass before the new values are committed.

This movement check belongs to the drag-value recalibration. The fuel-force change is implemented:
the charge reads the movement resistance, so it moves with acceleration and top speed. Replacing the
drag values therefore changes both, and the recalibration must test both.

## 8. Acceptance tests

1. A single vehicle charges its own full `air_resistance`.
2. A two-vehicle road combination charges the tractor plus `k` times the semi-trailer's standalone
   value, and the steady 85 km/h lorry figure is 0.994 of the DfT measurement.
3. A nine-coach train charges `cf` about 7.96 and 31 kN at 225 km/h, and the Class 91 sector returns
   from 0.532 to about 1.0 of the RSSB figure.
4. Changing `trailing_drag_percent` changes both the acceleration and the fuel charge by the same
   proportion; there is no path where one moves and the other does not.
5. Reversing a consist or reforming it at a depot recomputes the summary; a vehicle moved from the
   front to the middle changes from its full value to `k` times it.
6. A save written before the array existed loads the default array: 20 per cent for land waytypes and
   100 per cent for water and air.
7. A hull with cargo-carrying vehicles coupled behind it pays `water_resistance * (M / m_ref)^(2/3)`
   with `M` the live mass of the hull and those vehicles, so loading them raises the drag and the
   work-based charge and lowers the maximum physical speed; a tug with loaded barges still scales each
   barge by that barge's own displacement.

## 9. Open questions

1. **The per-waytype value.** The engine has one factor per waytype, defaulting to 20 per cent for
   land. The drawbar trailer implies 0.32 and the rail coach 0.15. Is 20 per cent right for each
   land waytype, or does a per-object override belong in a later design?
2. **The lead's in-combination drag.** See section 6. Should a tractor that cannot run bobtail carry
   its in-combination share rather than its standalone drag, accepting a position-dependent meaning
   for that class alone?
3. **Very long trains.** The wake develops over the first few vehicles, so the second coach's
   increment is larger than the tenth's. A constant fraction ignores that; the error is small against
   the service averages but is worth measuring if a formation-level test becomes available.
