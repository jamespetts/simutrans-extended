---
status: draft
verified: ex-15 @ ce97f6a556 plus working tree (multi-traction descriptor, extended version 15 pak format, runtime selection, battery recharge, depot table and Class 73/74/800/801 objects implemented 2026-11-30; moving-convoy runtime test pending); depot-state mode selection and null-schedule report guard (2026-12-01 working tree)
---
# Bi-Mode and Tri-Mode Vehicles

**Covers:** `descriptor/vehicle_desc.*`, `descriptor/reader/vehicle_reader.cc`,
`descriptor/writer/vehicle_writer.cc`, `vehicle/vehicle.*`, `vehicle/rail_vehicle.cc`,
`vehicle/road_vehicle.cc`, `convoy.cc/h`, `simconvoi.cc/h`, `simdepot.cc`,
`gui/components/gui_convoy_assembler.*`, `gui/convoi_detail_t.cc`,
`gui/vehiclelist_frame.cc`, `gui/vehicle_detail.cc`, `dataobj/consist_order_t.cc`.
Parent: [ex-15](../ex-15.md). Related: [vehicles-and-convoys](../vehicles-and-convoys.md),
[data-and-pak](../data-and-pak.md), [range-stops-replenishment](range-stops-replenishment.md),
[gui](../gui.md), [savegame-versioning](../savegame-versioning.md),
[sync-and-determinism](../sync-and-determinism.md).

## Terms

- **Traction Type** is a `vehicle_desc_t::engine_t` value such as electric, diesel or
  battery. A **Traction Mode** is one energy source and Traction Type declared for a
  vehicle descriptor. A mode has its own `engine_type`, power, tractive effort, gear, top
  speed, range, fuel rate (`fuel_per_km`), calibration speed, cut-off speed and way
  constraints.
- **Active Traction Mode** is the Traction Mode that a consist is currently using; the
  consist uses one mode for the whole train. **Mode Priority** is the declaration order
  of the Traction Modes, and index 0 has the highest priority.
- **Consumable Traction Mode** is a mode whose range decreases as the consist drives.
  Battery, diesel and the other fuelled modes are consumable. Electric mode draws from
  the electrified way and consumes no stored range.
- **General Way Constraint** applies in every Traction Mode; the existing
  `way_constraint_permissive[]` and `way_constraint_prohibitive[]` keys declare General
  Way Constraints. A **Mode Way Constraint** applies only while its Traction Mode is
  active.
- **Bi-Mode Vehicle** is a descriptor with two Traction Modes. **Tri-Mode Vehicle** is a
  descriptor with three Traction Modes.

## Single-Mode Descriptors

A descriptor that declares one traction mode keeps the existing scalar fields and the
extended version 14 pak layout. `vehicle_desc_t::loaded()` copies those fields into mode 0,
so the per-mode getters return the same values as the scalar getters. The consist mode
selection and the depot mode table are active for a descriptor with more than one mode or
with a mode-specific constraint.

## Descriptor Model

- A descriptor declares an ordered list of up to `MAX_TRACTION_MODES` (4) Traction Modes.
  Index 0 is the primary and highest-priority mode. A descriptor with electric traction
  declares electric at index 0; a descriptor with battery traction declares battery
  before every other mode except electric. The writer rejects a descriptor that breaks
  either rule, repeats a Traction Type, or names an unknown engine type.
- The existing single-value fields hold the mode 0 values. Each getter gains a mode-index
  overload (`get_power(uint8 mode)`, `get_range(uint8 mode)` and so on). The no-argument
  getters return the mode 0 value, so single-mode call sites stay unchanged.
  `get_traction_mode_count()` returns 1 for a single-mode descriptor and the declared
  count otherwise.
- `get_range()` returns the range of the first Consumable Traction Mode in priority order.
  A mode whose `range` is 0 makes `get_range()` return 0, meaning unlimited range.
  Electric modes do not contribute because their range depends on the route's
  electrification. A descriptor that declares two consumable modes loads with a warning
  and uses the first; the trimode work below extends the counter to one per consumable
  mode.
- `get_traction_type()` returns the bitwise OR of `1 << engine_type(mode)` for every mode
  with `power(mode) > 0`; a descriptor with no powered mode returns 0.
  `get_way_constraints(mode)` returns the General Way Constraints combined with the Mode
  Way Constraints for `mode`; `get_way_constraints()` returns the General Way
  Constraints.
- `vehicle_desc_t::loaded()` builds `geared_power`, `geared_force`, `max_speed` and
  `force_threshold_speed` for every declared mode. The hot-path getters take the mode
  index and read the matching array.

## Pakset Encoding

A multi-mode object writes one line per mode-varying property. The `engine_type` value
declares the Traction Modes in priority order, and every other mode-varying line gives
its values in the same order:

```
engine_type=electric, battery, diesel
power=904, 400, 700
tractive_effort=77, 100, 122
gear=80, 64, 50
speed=225, 160, 200
range=0, 80, 2809
fuel_per_km=3568, 2100, 712
calibration_speed=225, 160, 200
```

- The mode-varying keys are `engine_type`, `power`, `tractive_effort`, `gear`, `speed`,
  `range`, `fuel_per_km`, `calibration_speed` and `cut_off_speed`. Each line holds either
  one value, which applies to every mode, or exactly one value per mode. `speed=200`
  therefore gives both modes of a two-mode object the same top speed. The writer rejects
  a line whose value count is neither 1 nor the number of modes, naming the key and both
  counts. Spaces after commas are optional. An absent value line other than `engine_type`
  keeps the existing single-mode default.
- A descriptor with one `engine_type` value is a single-mode descriptor and keeps the
  existing format. A descriptor with two or more values is a multi-mode descriptor. The
  writer uses the first value for the single-value `engine_type`, `power`,
  `tractive_effort`, `gear`, `speed`, `range`, `fuel_per_km`, `calibration_speed` and
  `cut_off_speed` fields in the main body of the pak node.
- `range` and `fuel_per_km` use the unit of each mode's `engine_type`, as the existing
  single-mode keys do. An electric mode writes `range=0`; the writer rejects a non-zero
  range on an electric mode, because a stored-energy electric vehicle declares a battery
  mode. A two-mode electric and diesel object therefore uses `range=0, 2809`.
- General Way Constraints keep the existing sparse keys:
  `way_constraint_permissive[bit]` and `way_constraint_prohibitive[bit]`. Mode Way
  Constraints insert `_mode` before the indices:
  `way_constraint_permissive_mode[mode][bit]` and
  `way_constraint_prohibitive_mode[mode][bit]`. The constraint keys keep the sparse bit
  form so each set bit is named directly. The mode index is 0-based and matches the
  `engine_type` order. For example, `way_constraint_permissive_mode[1][2]=2` applies
  constraint bit 2 while mode 1 is active. A general and a mode constraint may both be
  set for one bit; the active mode uses their union. A single-mode descriptor may also
  use `_mode[0]`: the writer then emits a one-record mode table so the constraint applies
  only while that mode is active, which leaves the vehicle free to be hauled through the
  restricted way in another mode.

## Pak Format

- `vehicle_writer_t` splits `engine_type` on commas to determine the mode count and
  parses every mode-varying key into one value, which it copies to every mode, or one
  value per mode. It fills the mode 0 values in the main body from the first value of
  each line.
- The writer emits extended version 15 for a descriptor with two or more Traction Modes,
  or with a mode-specific constraint on its single mode; a descriptor with neither keeps
  extended version 14, so existing paks keep their format. Version 15 appends, after
  `max_months_between_overhauls`: one `uint8` mode count, then for each mode in priority
  order `uint8 engine_type`, `uint32 power`,
  `uint16 tractive_effort`, `uint16 gear`, `uint16 topspeed`, `uint16 range`,
  `uint32 fuel_per_km`, `uint32 calibration_speed`, `uint32 cut_off_speed`,
  `uint8 permissive` and `uint8 prohibitive`. The two masks hold the mode's own
  constraints; the General Way Constraints stay in the main body.
- A version 15 reader reads the existing version 14 layout and then the tail, replacing
  the mode 0 values with the full mode list. `vehicle_reader_t` bounds-checks the tail and
  calls `dbg->fatal` when it is truncated; it rejects a version above 15.
  `vehicle_desc_t::calc_checksum` includes the mode count, every per-mode value and both
  constraint masks. A version 15 pak requires a game build that reads version 15, so the
  pakset conversion follows the reader implementation. An older makeobj reads the first
  numeric value of each comma list and treats the whole `engine_type` string as one name,
  so `MAKEOBJ_VERSION` in `simversion.h` increments and the pakset build uses the matching
  makeobj.

## Runtime Model

### Mode selection

- `convoi_t` gains one active Traction Mode, stored as `vehicle_desc_t::engine_t` (or an
  equivalent small integer). `convoi_t::select_traction_mode_for_way(const weg_t *way)` runs
  before the leading vehicle checks the next tile. It selects the first mode in priority
  order for which at least one powered vehicle has `power(mode) > 0`, the next way is
  electrified when the mode is electric, every supporting vehicle passes
  `missing_way_constraints_t(desc->get_way_constraints(mode),
  next_way->get_way_constraints()).check_next_tile()`, and at least one supporting
  vehicle has remaining range for the mode or the mode has unlimited range.
- `convoi_t::select_traction_mode_for_way()` treats a Convoy in `INITIAL` or an inside-depot
  state (`convoi_t::is_inside_depot_state()`) as in the depot, even when the front vehicle's tile
  still carries the depot way. Depot electrification and way constraints therefore do not fail the
  selection during depot assembly.
- A powered vehicle that does not support the selected mode contributes no power and no
  tractive effort and is still hauled. A mode whose range is exhausted is skipped. When
  no mode is usable, the convoy enters `convoi_t::OUT_OF_RANGE`, emits a warning naming
  the affected vehicle and mode, and uses `convoi_t::emergency_go_to_depot()`.
- A mode change on a tile boundary calls `convoi_t::book_fuel_consumption()` before the
  switch, changes `convoi_t::traction_mode`, then calls `invalidate_vehicle_summary()`.
- `convoi_t::needs_electrification()` returns true only when no powered vehicle has a
  non-electric mode; it answers "may this consist enter a non-electrified way at all?".
  `convoi_t::is_using_electric_power()` returns true when the active mode is electric;
  `convoi_t::is_electric` is the cached bool with the same value. `convoi_t::recalc_metrics()`
  recomputes the traction-type mask and selects a mode for the current tile when the
  current mode is no longer supported.

### Physics and performance

- `convoi_t::get_force_summary` and `convoi_t::get_power_summary` pass the active engine
  type to `vehicle_desc_t::get_effective_force_index_for_engine(speed, type)` and
  `get_effective_power_index_for_engine(speed, type)`. The descriptor maps the type to its
  mode index and returns zero for a vehicle that does not support it.
- `vehicle_summary_t::add_vehicle(desc, engine_type)` uses the descriptor's top speed for
  that engine type, or the primary top speed when the vehicle does not support it.
  `convoi_t::update_vehicle_summary` passes the active engine type. The consist maximum
  speed follows the selected mode's top speed.
- `vehicle_t::calc_speed_limit` uses the active mode for the way's electrified speed
  limit. The electrification checks in `rail_vehicle_t::check_next_tile`,
  `road_vehicle_t::check_next_tile` and `simconvoi.cc` use `needs_electrification()` for
  route feasibility and `is_using_electric_power()` for speed limits and tolls; each call
  site is audited because the current code uses `convoi_t::is_electric` for both
  questions.
- `vehicle_t::make_smoke` suppresses the descriptor's smoke while the active mode is
  electric. `vehicle_t::check_way_constraints` uses
  `desc->get_way_constraints(active_mode)`.
  `convoi_t::check_way_constraints_of_all_vehicles` uses the active-mode constraints of
  every supporting vehicle and the General Way Constraints of every other vehicle. The
  route-search check admits a tile when at least one mode can traverse it; the runtime
  entry check uses the selected mode.

### Range, replenishment and fuel

- `vehicle_t::km_since_last_replenish` is the single replenishment counter. It advances
  only while the active mode is the vehicle's first Consumable Traction Mode, so a
  bi-mode electric and diesel vehicle consumes diesel range only on non-electrified
  track. The counter and `vehicle_desc_t::get_range()` supply the existing range-stop
  calculation without a savegame change.
- While the active mode is electric and the tracked consumable mode is battery,
  `convoi_t::step()` counts the replenishment counter down at the standard replenishment
  rate: the full range is restored over `vehicle_desc_t::get_replenishment_seconds()`.
  The decrement is `range * ticks / replenishment_ticks`, clamped at zero. A diesel tank
  does not refill on the wires.
- `convoi_t::needs_replenishment_here()`, `convoi_t::all_ranged_vehicles_replenished()`
  and `convoi_t::complete_replenishment()` keep their existing counter semantics. The
  limiting replenishment time remains the longest `get_replenishment_seconds()` among
  vehicles with a non-zero `get_range()`.
- `vehicle_t::calc_fuel_consumption(steps)` uses the active mode's `fuel_per_km`,
  `calibration_speed` and `cut_off_speed`. `vehicle_t::book_fuel_consumption()` uses the
  active mode's `get_fuel_cost_per_unit(mode)`. The single `fuel_used_this_trip`
  accumulator is booked and cleared on every mode change, so each energy source is
  charged at its own unit cost.
- A future trimode with battery and diesel has two consumable modes and needs one counter
  per mode. That work adds `range_remaining[]` to `vehicle_t` and a savegame revision;
  the electro-diesel and electric-battery vehicles in this phase use the single counter.

## Savegame and Network Behaviour

- This phase adds no savegame state. `convoi_t::traction_mode` is a transient cache
  derived from the front vehicle's current way, the vehicle descriptors and
  `km_since_last_replenish`; `convoi_t::recalc_metrics()` rebuilds it after loading.
  Mode selection draws no random numbers and is identical on every peer. Mode changes
  occur in the single-threaded convoy step, before the route-search worker window reads
  the cached traction summary.
- The future trimode work that adds per-consumable-mode counters serialises those
  counters and increases `EX_SAVE_MINOR`, with the matching entry in
  `gui/settings_stats.cc`. That change is restricted by AGENTS.md rule 5 and is
  presented to the user before it is made.

## Depot and Vehicle Information

- `gui_vehicle_spec_t::update` keeps the current three-column layout for a single-mode
  vehicle. For a multi-mode vehicle it replaces the single `Max. speed`, `Range`, `Power`
  and `Gear` rows in the technical column and the single fuel row in the price column with
  one full-width table below the three columns. The columns are `Mode`,
  `Power / tractive effort`, `Max. speed`, `Range`, `Fuel rate` and `Fuel cost`. Each mode
  is one row in priority order, prefixed with its priority number and using the existing
  `vehicle_builder_t::engine_type_names` text and fuel symbol.
- The name line shows `(Electric / Battery / Diesel)` in priority order; a single-mode
  vehicle keeps the current `(Electric)` form. An electric mode's range cell shows
  `unlimited on electrified way`; a consumable mode's range cell shows the descriptor
  range in kilometres.
- Mode Way Constraints appear in the existing constraint area as one wrapped row that
  groups the modes that declare them. The fixed-height `gui_vehicle_spec_scrollpane_t`
  viewport keeps its
  current height: the removed single-mode rows pay for the mode table in the common two-
  and three-mode cases. The layout is checked at the default window size and with the
  large Old Railway theme; a specification with Mode Way Constraints may scroll, which
  the fixed viewport already supports.
- `gui/vehiclelist_frame.cc`, `gui/consist_order_gui.cc` and `dataobj/consist_order_t.cc`
  match a descriptor against any of its modes. An engine-type filter matches any declared
  mode; power, range and fuel filters match when any mode is inside the requested range.
  `gui/vehicle_detail.cc` and `gui/convoi_detail_t.cc` still show the primary mode; an
  active-mode row for a running consist is outstanding.
- `depot_t::is_suitable_for` continues to compare the depot's traction-type mask with
  `vehicle_desc_t::get_traction_type()`, now the OR of the powered modes, so a multi-mode
  vehicle is available in a depot that supports any one of its modes.
  `gui_convoy_assembler_t::append_to_vehicle_tab` puts a multi-mode passenger vehicle in
  the general railcar or locomotive tab, because it can leave a non-electrified depot.
  `convoi_t::get_traction_types()` includes only vehicles with `get_power() > 0`.

## Pakset Objects

The first conversion covers the Class 73, Class 74, Class 800 and Class 801. The Class 801
uses its one emergency diesel engine as a low-power diesel mode on
`BR-801MiddleComposite`; the other 801 cars stay electric-only.

- **BR-800 motor cars**: electric 904 kW / 77 kN / gear 80, diesel 700 kW / 122 kN /
  gear 50, both at 200 km/h. Electric 3,568 Wh/km, diesel 712 mL/km, diesel range
  1,896 km from a 1,350 L tank per generator unit.
- **BR-Class73**: electric 1,059 kW / 178 kN / gear 80, diesel 447 kW / 160 kN / gear 50,
  both at 145 km/h. Electric 5,155 Wh/km, diesel 715 mL/km, diesel range 2,162 km from a
  340 imperial gallon tank.
- **BR-Class74**: electric 1,720 kW / 211 kN / gear 80, diesel 485 kW / 178 kN / gear 50,
  both at 145 km/h. Electric 8,373 Wh/km, diesel 776 mL/km, diesel range 1,640 km from a
  280 imperial gallon tank. Reuses the Class 71 graphics.
- **BR-801**: electric 904 kW / 77 kN / gear 80 at 225 km/h and 3,172 Wh/km;
  `BR-801MiddleComposite` also has diesel 560 kW / 98 kN / gear 50 at 225 km/h,
  507 mL/km and 2,663 km range.
- **Later**: BR-Class93 electric 4,600 kW / diesel 900 kW / battery 400 kW / 80 kWh;
  BR-Class99 electric 6,170 kW / diesel 1,790 kW / 3,000 L.

The 73/74 electric modes carry the third-rail constraint as a mode constraint; the
800/801 electric modes carry the 25 kV overhead-line constraint as a mode constraint.
The diesel modes are unconstrained.

## Verification

- The descriptor, reader/writer, runtime, depot specification and the four pakset objects
  are implemented in the working tree.
- The compiled test pak contains 19 extended-version-15 vehicle nodes: the Class 73, the
  Class 74, six Class 800 motor cars, the Class 801 MiddleComposite and the ten
  single-mode Class 801 cars with mode-specific constraints. The reader loaded the nine
  multi-mode nodes with the expected mode counts and powers (74 1,720/485, 73 1,059/447,
  six 800 904/700 and 801 904/560). The whole train directory compiles without a
  duplicate, priority or value-count failure.
- A six-object test pak (73, 74, 800, 801, Class 33 and Class 491) and a full rebuilt
  `trains.pak` (all train objects, 82 MB) each replace `trains.pak` in the installed pakset,
  and `-generate_map` passes with either, so the extended version 15 descriptors and their
  cross-references load in a world. The moving-convoy runtime test, battery recharge
  fixture, determinism run and depot layout check have not been executed; an in-game depot
  test is the next step.

## Open Questions

- Should schedule feasibility treat a fully electrified route as unlimited range instead
  of using the off-wire range?
- Should sound be selectable per mode through child nodes, in addition to the current
  smoke suppression in electric mode?
- Does the existing `weg_t::get_max_speed(bool)` argument mean "the vehicle needs
  electrification" at every call site? `rail_vehicle_t::check_next_tile` passes the
  inverse of `convoi_t::needs_electrification()`, while `vehicle_t::calc_speed_limit`
  passes `desc->get_engine_type() == electric`. The call sites are audited during the
  electrification work.
