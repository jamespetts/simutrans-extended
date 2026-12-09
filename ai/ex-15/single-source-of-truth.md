---
status: draft
verified: engine ex-15 @ 39db47c223 plus the working tree; industry density unit 1000 at Extended save revision 38 (2026-12-09 working tree)
---
# Single source of truth for simulation data

**Covers**: the project-wide rule that every simulation quantity has exactly one definition and one
owner, the four kinds of value the rule recognises, the registry that records them, and the
enforcement that makes a second definition a build failure. The registry records the owners and tests
in the checked-out tree. The physics instance is [physics-identities](physics-identities.md).

A **consist** is the set of coupled vehicles the engine drives as one unit; the code uses the historic
name convoy (`convoi_t`, `convoy_t`, `simconvoi.cc`).

`[USER-DIRECTION:2026-12-04]` This rule is absolute. A second definition of a simulation quantity is
a defect to be removed, not a second opinion to be reconciled.

## 1. The rule

**Every simulation quantity has exactly one definition, in one place, owned by one function or field.
Every consumer reads that definition. No subsystem computes, stores, caches or serialises a second
copy that can differ from it.**

The rule applies to code, to the pak format, to the savegame, to `simuconf.tab` and to every
knowledge-base table that states a value. A quantity that appears twice is wrong even when the two
copies happen to agree, because they can diverge on the next change and nothing forces them to agree.

## 2. What counts as simulation data

Anything the simulation reads or writes to decide behaviour, cost, capacity, movement or state:

- physical quantities: mass, speed, distance, time, power, force, work, drag, rolling resistance,
  fuel, capacity, weight of cargo, temperature, altitude;
- economic quantities: price, cost, revenue, wage, maintenance, interest, tax, fare;
- temporal quantities: introduction and retirement dates, build dates, timetable times;
- state quantities: load, fuel aboard, condition, maintenance state, depot state, line assignment;
- derived quantities: range, endurance, fuel share, cost per kilometre, acceleration, top speed;
- model parameters: a coefficient that is not a measurement of the world, such as the share of a
  trailing vehicle's drag added to a consist or a reserve fraction.

## 3. The four kinds of value

The rule allows four kinds of value. Each has its own obligation.

1. **Owner.** The one place the quantity is defined. It is a function or a field that other code may
   read but not write, and it is the only input to every derived value. Example: the live mass is
   `vehicle_t::get_total_weight()` and `weight_summary_t::weight`.
2. **Derived value.** A value computed from owners, not stored independently. It may be cached for
   performance only if the cache is private, is invalidated by the owner, and cannot be written from
   outside. Example: acceleration from the force balance and the mass.
3. **Reference value.** A measured condition at which a measurement was taken, not a live value.
   It must be named as a reference, documented as the condition, and never used in place of the
   owner. Example: `fuel_ref_weight` is the mass at which `fuel_per_km` was measured; it is not the
   aircraft's live mass.
4. **Model parameter.** A coefficient of the model rather than a measurement of the world. It must be
   named and documented as a model parameter, kept in the model-parameter layer (`simuconf.tab` or a
   field whose name says so), and never written into a physical field. Example:
   `trailing_drag_percent`. Game-geometry constants are model parameters: `TILE_HEIGHT_STEP`, the
   visual flight level and the gradient ramp make no claim to a real quantity. Do not convert them to
   metres or degrees; the real aircraft altitude is a separate field, and the tile slope is not a real
   grade.

A value that does not fit one of these four is not allowed. In particular, a sentinel value in a
physical field, such as `fuel_per_kwh = 1` used as a switch, is a model parameter of the worst kind:
it is unnamed, undocumented and indistinguishable from a measurement.

## 4. The registry

The registry is the list of simulation quantities, their owners, their units, their consumers and
their identity test. It lives in this document and is the first place a new quantity is added.

| Quantity | Owner | Unit | Consumers | Identity test |
|---|---|---|---|---|
| Live mass | `vehicle_t::sum_weight` through `get_total_weight()`; `weight_summary_t::weight` is a private cache | kg | movement, fuel, range | `mass` in `physics_probe.cc`: the summary mass equals the descriptor tare or loaded mass plus the fuel load, and the charge's work embeds that mass |
| Vehicle rolling coefficient | `vehicle_desc_t::rolling_resistance`, mass-weighted into `adverse_summary_t::fr` | ten-thousandths | movement, fuel, GUI | `rolling_force`: `g × Σ(rolling_i × m_i) / Σm_i × weight_cos` equals `g × adverse.fr × weight_cos` |
| Way base resistance | `get_friction_of_waytype`, in `vehicle_t::current_friction` and `weight_summary_t::weight_sin` | per mille (one part in a thousand) | movement, fuel, reference derivation, previews | `friction_sum`: `((Σ(mass × current_friction)) + 500) / 1000` equals `weight_sin`; the probe states that `current_friction` contains base + grade + curve |
| Drag coefficient | one active coefficient per vehicle from `active_drag_coefficient`: `water_resistance` for a displacement hull scaled by the vessel's displacement (the hull plus the vehicles coupled behind it up to the next hull, summed from `get_total_weight()`), `air_resistance` otherwise; cached in `adverse_summary_t::cf` | hundredths of N/(m/s)²; `water_resistance` is a `uint32` | movement, fuel, braking | `drag_coefficient`: the design's per-vehicle coefficient and consist aggregation equal `adverse.cf` |
| Fuel mass | `vehicle_t::fuel_mass_kg[]` per mode, included in `sum_weight`; `vehicle_t::get_fuel_mass_kg()` | kg | movement, range | `mass`, `fuel_mass_sum` and `fuel_save_mass`: the fuel load is part of the live mass and survives save and reload |
| Resistance force | `convoy_t::calc_resistance_force`, recorded in `convoi_t::fuel_step_t::resistance` | N | movement, fuel, braking | `force`: the force stored for the charge is the force the movement subtracts from traction |
| Mechanical work | `convoi_t::fuel_step_t::work` | J | fuel | `work` and `charge_sum`: the charge equals specific consumption × work at its boundary + auxiliary × time |
| Speed | `convoi_t::get_akt_speed()`, converted once by `speed_to_kmh` / `kmh_to_speed` | internal units, km/h at the boundary | movement, fuel, display | `force` and `work` at the matrix speed exercise the one conversion; the unit check is hand-computed per waytype |
| Distance | `settings_t::meters_to_steps`, `steps_to_meters` | m, steps | movement, fuel, range | `work`: the work uses the distance the movement drove |
| Time | `settings_t::ticks_to_seconds` | ticks, s | movement, fuel, timetables | `standing_auxiliary`: one frame's seconds produce the hourly rate |
| Power | `vehicle_desc_t::get_mode_power`, with `power_output_ratio` | kW | movement, fuel | `force` and `solver`: one value per mode |
| Capacity | `vehicle_desc_t::get_capacity` | units | load, revenue, mass | `mass`: loaded mass equals the sum of cargo weights |
| Specific fuel consumption | `vehicle_desc_t::get_specific_fuel_consumption`, from `fuel_per_kwh` or `fuel_per_km` through `reference_resistance_force` | per engine or motor output kWh for `fuel_per_kwh`; per rail kWh for the derived reference form | fuel | `charge_sum`: one equation for every mode |
| Transmission factor | `vehicle_desc_t::get_transmission_factor`, `gear × power_output_ratio / GEAR_FACTOR²` | dimensionless | movement effective power, fuel output work | `charge_sum`: the charge uses the same factor as the movement |
| Reference burn | `fuel_per_km`, read by `get_reference_fuel_per_km` | per km at the reference speed and mass | fuel derivation, ranges, per-km cost | `charge_sum` and `sector_sum`: the derived consumption reproduces the measured burn at the reference force |
| Auxiliary rate | `vehicle_desc_t::aux_fuel_per_hour` per mode, read by `vehicle_t::get_fuel_aux_rate` | fuel units per hour | fuel | `standing_auxiliary`: charged once per unit time, and not in a depot, layover or mothballed state |
| Range | `range`, a static descriptor value; `get_range()` sums the consumable modes | km | range stops, replenishment, schedule validation, consist orders, depot | static: no runtime range; the pakset records whether `range` or the tank capacity is the measured quantity and derives the other from the reference charge |
| Traction share | `convoi_t::get_fuel_traction_share` | fraction of the consist's force | fuel | `share_sum`: the per-vehicle shares sum to one within rounding |
| Actual Industry Density | `karte_t::actual_industry_density`; the per-type quantity has one definition, `karte_t::industry_density_contribution`, used by every adjust site and every rebuild | density units (a sum of `1000 / max(distribution weight, 1)` per consumer-only, non-power factory) | infill (`karte_t::new_month`, `stadt_t::check_bau_factory`, `factory_builder_t::increase_industry_density`), the `fabrik_t::new_month` upgrade gate (eligibility allowance and average upgrade density), the target baseline (`karte_t::new_month`) | the maintained value equals the sum of `industry_density_contribution` over `fab_list`: `karte_t::recalc_actual_density` is that sum, and a save from Extended save revision 38 upward stores the maintained value and is honoured unmodified on load; the all-industry total inside `karte_t::recalc_idp` is the one inline copy of the arithmetic, in the same 1000-based unit, retained only for the load-time recalculation of saves written before the consumption-centric industry generation rework |

Every owner in this table exists in the checked-out tree. The identity column names the check that
`physics_probe.cc` runs; the checks are run by the `-physics_probe` flag and by
`scripts/run-physics-probe.sh`, and the scenario matrix is in
[physics-identities](physics-identities.md) section 4.

## 5. Enforcement

A rule in a document is not enforcement. These five mechanisms make a second definition visible and
blocking.

1. **Private owners.** The raw fields are private; only the owner's accessor is public. A subsystem
   cannot reach a second copy because it cannot reach the field.
2. **Registry first.** A new simulation quantity has a registry row, with its owner, unit, consumers
   and identity test, before code reads it. A change without a row is rejected in review.
3. **Identity test.** A test asserts each row's identity on a scenario matrix: empty and full, level
   and gradient, accelerating, cruising and braking, single and multiple vehicles, every waytype. The
   implementation is `physics_probe.cc`, run with `-physics_probe`; it exits nonzero on a failed check
   and names the scenario, the quantity and both values. The matrix is in
   [physics-identities](physics-identities.md) section 4.
4. **Schema rejection.** The pak loader rejects a second key for the same quantity; the savegame
   loader rejects a duplicate field and recomputes every cache on load; `simuconf.tab` has one key per
   model parameter. A duplicate is an error, not a warning.
5. **Mandatory run.** `scripts/run-physics-probe.sh` runs the identity harness, and the CI job
   `.github/workflows/smoke-harness.yml` invokes it. A change to a registered quantity states the
   owner and the test in its commit message.

## 6. Exceptions

An exception is allowed only when one of the four kinds genuinely cannot express the case. It is
declared in the registry with its reason, its owner, its invalidation rule and the user's approval.
The three legitimate cases are:

- a **reference condition**, named `_ref`, documented as the condition of a measurement, and never
  used as a live value;
- a **private cache**, recomputed from the owner and never writable from outside;
- a **historical snapshot**, such as a recorded past price, named as a snapshot and never used as the
  current value.

Anything else is a defect. "It is convenient", "the two agree today" and "the second copy is faster"
are not exceptions.

## 7. The honest limit

No rule can make a determined change impossible; a test can be weakened, deleted or written to
compare a value with itself, which is how the present parallel physics survived. What this rule
changes is the default: a second definition now requires deleting a private owner, failing a
registered test, or bypassing a schema check, each of which is visible in review. The guarantee is
structural visibility and a failing build, not mathematical impossibility. The test must compare two
independent computations, never one computation with its own output.
