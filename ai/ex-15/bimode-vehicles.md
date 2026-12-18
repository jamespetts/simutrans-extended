---
status: draft
verified: ex-15 @ 570bd5cc2c (route-search traction-mode selection through `test_driver_t::check_next_tile_for_route`, 2026-12-02; tri-mode per-mode replenishment counters, per-Traction-Type Replenishment Method, extended version 16 recharge flag and save revision 27, 2026-12-02; multi-mode range cell shows `unlimited` with an electric-mode tooltip, mode fuel symbol in its own icon column with a fixed gap, electric bolt and table height covering every mode row, 2026-12-02; multi-traction descriptor, extended version 15 pak format, runtime selection, depot table and Class 73/74/800/801 objects implemented 2026-11-30; fuel charge inputs and per-mode remainders, save revision 30, 2026-12-03; work-based fuel charge and fuel duty, save revision 31, 2026-12-03; signed fuel remainder, save revision 32, and vehicle pak format version 18, 2026-12-04; `vehicle_desc_t::produces_exhaust` smoke suppression for every non-combustion Traction Type, 2026-12-06; Performance tab Traction Mode selector and mode-aware comparison curves, 2026-12-06; non-steam smoke limited to movement and acceleration, 2026-12-07; make_smoke per-vehicle guard that a vehicle with no powered Traction Mode of the active Traction Type emits no smoke, 2026-12-08; convoi detail active-mode status and engine functional-completeness classification, 2026-12-08; legacy `fuel_per_km` charge description corrected at 5461113ee4, 2026-12-13; departure-only range handling and two-pass mode selection @ bb6447b6f8 (2026-12-18)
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
- **Replenishment Method** is how a Traction Mode regains the range that it consumes.
  `vehicle_desc_t::replenish_at_stop` refills the mode at a replenishment point (defined
  in [range-stops-replenishment](range-stops-replenishment.md)) or a depot visit;
  `vehicle_desc_t::replenish_from_electrified_way` recharges the mode while the consist
  draws electric power from an electrified way. Battery and fuel cell Traction Types use
  the second method; every other Traction Type uses the first.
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
- `get_range()` returns the combined range of the Consumable Traction Modes: the sum
  of their declared ranges, because the modes are alternatives. A Consumable Traction
  Mode whose `range` is 0 makes `get_range()` return 0, meaning unlimited range.
  Electric modes do not contribute because their range depends on the route's
  electrification. `get_range(mode)` returns one mode's declared range.
- `is_consumable_traction_mode(mode)` is true for a powered mode whose Traction Type is
  not electric. `get_mode_replenish_method(mode)` returns the mode's Replenishment
  Method. `get_recharge_from_electrified_way()` returns the descriptor's
  `recharge_from_electrified_way` value, which enables or disables the
  `replenish_from_electrified_way` method for the vehicle.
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
- `recharge_from_electrified_way` is a per-vehicle key with the values 0 and 1, default
  1. A value of 1 lets every mode whose Replenishment Method is
  `replenish_from_electrified_way` recharge while the consist runs on electric power. A
  value of 0 makes those modes refill only at a replenishment point or a depot, for a
  vehicle whose charging equipment cannot draw from the electrified way.

## Pak Format

- `vehicle_writer_t` splits `engine_type` on commas to determine the mode count and
  parses every mode-varying key into one value, which it copies to every mode, or one
  value per mode. It fills the mode 0 values in the main body from the first value of
  each line.
- The writer emits extended version 14 for a single-mode descriptor with no
  mode-specific constraint and no `recharge_from_electrified_way` key. It emits
  extended version 15 for a descriptor with two or more Traction Modes or a
  mode-specific constraint on its single mode. It emits extended version 16 for a
  descriptor that declares `recharge_from_electrified_way`; version 16 carries the
  version 15 mode table (one record for a single-mode descriptor) and then one `uint8`
  recharge flag. Version 15 appends, after `max_months_between_overhauls`: one `uint8`
  mode count, then for each mode in priority order `uint8 engine_type`, `uint32 power`,
  `uint16 tractive_effort`, `uint16 gear`, `uint16 topspeed`, `uint16 range`,
  `uint32 fuel_per_km`, `uint32 calibration_speed`, `uint32 cut_off_speed`,
  `uint8 permissive` and `uint8 prohibitive`. The two masks hold the mode's own
  constraints; the General Way Constraints stay in the main body.
- `vehicle_reader_t` reads the version 14 layout and then the traction-mode tail,
  replacing the mode 0 values with the full mode list. It bounds-checks the tail and calls
  `dbg->fatal` when it is truncated. For extended version 16 it then reads the recharge
  flag; a version 15 or earlier pak loads with the flag set to 1.
  `vehicle_desc_t::calc_checksum` includes the mode count, every per-mode value, both
  constraint masks and the recharge flag. The reader rejects a version above 16. A
  version 15 or 16 pak requires a game build that reads that version, so the pakset
  conversion follows the reader implementation. An older makeobj reads the first numeric
  value of each comma list and treats the whole `engine_type` string as one name, so
  `MAKEOBJ_VERSION` in `simversion.h` increments and the pakset build uses the matching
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
  vehicle has remaining range for the mode or the mode has unlimited range. When every
  supported mode has exhausted its range, a second pass selects the first supported mode
  whose electrification and way constraints apply, so an exhausted mode continues to move
  between stops.
- `convoi_t::select_traction_mode_for_way()` treats a Convoy in `INITIAL` or an inside-depot
  state (`convoi_t::is_inside_depot_state()`) as in the depot, even when the front vehicle's tile
  still carries the depot way. Depot electrification and way constraints therefore do not fail the
  selection during depot assembly.
- A powered vehicle that does not support the selected mode contributes no power and no
  tractive effort and is still hauled. `select_traction_mode_for_way()` returns false without
  changing the convoy state only when no supported mode satisfies the way's electrification
  and way constraints; range exhaustion never changes the state or stops the convoy.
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
- The consist details Performance tab has a **Traction mode** selector listing the
  engine types available in the consist. It defaults to the active Traction Mode. The
  selected mode supplies the theoretical empty-load and full-load acceleration curves, the
  maximum-speed reference line, and the acceleration time and distance labels. The actual
  acceleration curve and starting acceleration use the live consist and its current mode.
  `potential_convoy_t` takes the engine type in its constructor so the comparison curves
  and labels use the same mode.
- `vehicle_t::calc_speed_limit` uses the active mode for the way's electrified speed
  limit. The electrification checks in `rail_vehicle_t::check_next_tile`,
  `road_vehicle_t::check_next_tile` and `simconvoi.cc` use `needs_electrification()` for
  route feasibility and `is_using_electric_power()` for speed limits and tolls; each call
  site is audited because the current code uses `convoi_t::is_electric` for both
  questions.
- `vehicle_t::make_smoke` suppresses the descriptor's smoke by two per-vehicle
  tests evaluated against the consist's active Traction Mode.
  `vehicle_desc_t::produces_exhaust()` returns false for every Traction Type that
  does not burn fuel in the vehicle: electric, battery, fuel cell, hydrogen and sail.
  The descriptor's `vehicle_desc_t::get_mode_index()` returns 0xFF for an active
  Traction Type the vehicle does not declare, and `vehicle_desc_t::is_consumable_traction_mode()`
  returns false for 0xFF and for a declared mode whose power is zero; such a vehicle
  contributes no tractive effort, books no fuel and emits no smoke, however the rest
  of the consist runs. Steam emits the descriptor's smoke
  continuously while the vehicle is moving; diesel, bio,
  petrol and turbine emit it only while the vehicle is accelerating. Smoke also requires
  `convoi_t::has_moved_since_smoke()`, so a vehicle held stationary emits none. The
  acceleration test is `convoi_t::is_accelerating()`, which reports whether
  `convoi_t::calc_acceleration()` increased the speed in its most recent movement update.
  `vehicle_t::check_way_constraints` uses
  `desc->get_way_constraints(active_mode)`.
  `convoi_t::check_way_constraints_of_all_vehicles` uses the active-mode constraints of
  every supporting vehicle and the General Way Constraints of every other vehicle. The
  runtime entry check through `rail_vehicle_t::check_next_tile` and
  `road_vehicle_t::check_next_tile` uses the selected mode.
- `route_t` calls `test_driver_t::check_next_tile_for_route` during a route search.
  `test_driver_t::check_next_tile_for_route` defaults to `check_next_tile`; the
  `rail_vehicle_t` and `road_vehicle_t` overrides call
  `convoi_t::check_way_constraints_for_route_search`. That method tries every Traction
  Type that at least one powered vehicle supports, skips electric mode when the way is
  not electrified, applies the General Way Constraints combined with the Mode Way
  Constraints to each vehicle that supports it and the General Way Constraints alone to
  every other vehicle, and admits the way when one Traction Type passes. A consist with
  no powered vehicle keeps `convoi_t::check_way_constraints_of_all_vehicles`.

### Range, replenishment and fuel

- `vehicle_t::km_since_last_replenish[MAX_TRACTION_MODES]` holds one counter per Traction
  Mode. `vehicle_t::step_km()` advances the active mode's counter when
  `vehicle_desc_t::is_consumable_traction_mode(mode)` is true, so a bi-mode electric and
  diesel vehicle consumes diesel range only on non-electrified track and a tri-mode
  vehicle consumes battery range only while the battery mode is active.
- `vehicle_desc_t::get_mode_replenish_method(mode)` returns the Replenishment Method of
  the mode's Traction Type. Battery and fuel cell modes have
  `vehicle_desc_t::replenish_from_electrified_way`; every other Traction Type has
  `vehicle_desc_t::replenish_at_stop`. While the consist uses electric power on an
  electrified way and `vehicle_desc_t::get_recharge_from_electrified_way()` is true,
  `vehicle_t::replenish_from_electric_way(ticks)` restores every mode with the
  electrified-way method at the standard replenishment rate: the full range over
  `vehicle_desc_t::get_replenishment_seconds()`. `vehicle_t::replenish_ticks[mode]` holds
  each mode's fractional recharge progress.
- A `vehicle_desc_t::replenish_at_stop` mode refills only at a replenishment point or a
  depot visit. `convoi_t::complete_replenishment()` and the resets in
  `vehicle_t::maintain()` and `vehicle_t::overhaul()` clear every counter and recharge
  fraction.
- `convoi_t::needs_replenishment_here()`, `convoi_t::all_ranged_vehicles_replenished()`
  and `convoi_t::complete_replenishment()` use `vehicle_t::needs_replenishment()`,
  `vehicle_t::has_limited_range()` and `vehicle_t::get_remaining_range()`. The limiting
  replenishment time remains the longest `get_replenishment_seconds()` among vehicles
  with a limited range.
- `convoi_t::calc_min_range()` uses the combined `vehicle_desc_t::get_range()` and
  `convoi_t::get_min_remaining_range()` uses `vehicle_t::get_remaining_range()`, so a
  non-electrified gap is coverable by the sum of a vehicle's consumable ranges.
  `convoi_t::get_min_remaining_range_steps()` converts that range into the
  [Odometer step budget](range-stops-replenishment.md#terms) used by replenishment
  selection.
- `vehicle_t::calc_fuel_consumption(steps)` charges the active mode. A mode with a
  non-zero `fuel_per_kwh` uses the work-based charge in
  [fuel consumption model](fuel-consumption-model.md); a mode with zero `fuel_per_kwh` and a
  non-zero `fuel_per_km` uses the `fuel_per_km` charge at the mode's design speed. The
  work-based charge uses the `convoy_t::fuel_step_t` that `convoy_t::calc_move` stores for the movement
  step, the active mode's `fuel_per_kwh`, `aux_fuel_per_hour` and
  `regen_braking_percent`, and the vehicle's share of the consist's tractive force.
  It keeps a separate signed accumulator for each mode in
  `vehicle_t::fuel_remainder_milli[]`, measured in thousandths of the unit in
  which that mode's fuel is measured, so a mode switch never converts one
  mode's remainder into another's unit. A negative value is a regenerative
  credit carried forward from a braking or descending frame. `vehicle_t::book_fuel_consumption()` uses
  the active mode's `get_fuel_cost_per_unit(mode)` and books fuel duty to
  `ATV_FUEL_DUTY`. The single `fuel_used_this_trip` accumulator is booked and
  cleared on every mode change, so each energy source is charged at its own unit
  cost.

## Savegame and Network Behaviour

- `vehicle_t::rdwr_from_convoi` serialises `km_since_last_replenish[]` and
  `replenish_ticks[]` from Extended save revision 27. A save at revision 26 or earlier
  holds one counter, which loads into the first Consumable Traction Mode and leaves the
  other modes at zero.
- `vehicle_t::rdwr_from_convoi` serialises `fuel_remainder_milli[]` from Extended
  save revision 30. A save at revision 29 or earlier loads every remainder as zero.
  From revision 32 each value is a signed long; revisions 30 and 31 stored the
  non-negative fractional part as an unsigned short, and a negative credit is
  written as zero when the save target is one of those revisions.
- `convoi_t::traction_mode` is a transient cache derived from the front vehicle's current
  way, the vehicle descriptors and the per-mode counters; `convoi_t::recalc_metrics()`
  rebuilds it after loading. Mode selection draws no random numbers and is identical on
  every peer. Mode changes occur in the single-threaded convoy step, before the
  route-search worker window reads the cached traction summary.

## Depot and Vehicle Information

- `gui_vehicle_spec_t::update` keeps the current three-column layout for a single-mode
  vehicle. For a multi-mode vehicle it replaces the single `Max. speed`, `Range`, `Power`
  and `Gear` rows in the technical column and the single fuel row in the price column with
  one full-width table below the three columns. The columns are `Mode`,
  `Power / tractive effort`, `Max. speed`, `Range`, `Fuel rate` and `Fuel cost`. Each mode
  is one row in priority order. An icon column carries the mode's fuel symbol with a fixed
  gap before the `Mode` cell, which holds the priority number and the existing
  `vehicle_builder_t::engine_type_names` text. Electric mode uses the small
  `skinverwaltung_t::electricity` bolt rather than the large `vehicle_fuel_electric` table
  symbol.
- The name line shows `(Electric / Battery / Diesel)` in priority order; a single-mode
  vehicle keeps the current `(Electric)` form. A mode whose `range` is 0 shows `unlimited`
  in the `Range` cell; an electric mode's cell has a tooltip stating that electric mode
  draws from the electrified way, so its range is unlimited while the way is electrified.
  A mode with a range limit shows the descriptor range in kilometres.
- Mode Way Constraints appear in the existing constraint area as one wrapped row that
  groups the modes that declare them. The fixed-height `gui_vehicle_spec_scrollpane_t`
  viewport keeps its
  current height: the removed single-mode rows pay for the mode table in the common two-
  and three-mode cases. A specification with Mode Way Constraints may scroll, which
  the fixed viewport supports.
- `gui/vehiclelist_frame.cc`, `gui/consist_order_gui.cc` and `dataobj/consist_order_t.cc`
  match a descriptor against any of its modes. An engine-type filter matches any declared
  mode; power, range and fuel filters match when any mode is inside the requested range.
  `gui/vehicle_detail.cc` shows the descriptor's primary mode because it has no consist
  context. `gui/convoi_detail_t.cc` shows the consist's active mode in the specification,
  fuel and comparison rows, and rebuilds the specification when the active mode changes.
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
  are implemented. The engine behaviour is functionally complete; the
  remaining work recorded in this section is test execution and the Class 93/99 pakset
  objects.
- The compiled test pak contains 19 extended-version-15 vehicle nodes: the Class 73, the
  Class 74, six Class 800 motor cars, the Class 801 MiddleComposite and the ten
  single-mode Class 801 cars with mode-specific constraints. The reader loaded the nine
  multi-mode nodes with the expected mode counts and powers (74 1,720/485, 73 1,059/447,
  six 800 904/700 and 801 904/560). The whole train directory compiles without a
  duplicate, priority or value-count failure.
- A six-object test pak (73, 74, 800, 801, Class 33 and Class 491) and a full rebuilt
  `trains.pak` (all train objects, 82 MB) each replace `trains.pak` in the installed pakset,
  and `-generate_map` passes with either, so the extended version 15 descriptors and their
  cross-references load in a world.
- The `Debug|x64` MSVC build of `Simutrans-Extended.vcxproj` compiles and links with the
  per-mode counters, the Replenishment Method map and the revision 27 serialisation.
- A four-object test pak compiled with the matching makeobj produced one extended
  version 14 single-mode object, one extended version 15 three-mode object and two
  extended version 16 objects that declare `recharge_from_electrified_way`; the game
  loaded the version 16 pak as an addon and `-generate_map` passed. The pre-revision-27
  `tests/demo.sve` loads and simulates with the new build, exercising the single-counter
  read path.
- A moving-convoy test loaded `range-test.sve`, applied the three-entry line schedule,
  started the Class 99 consist and observed it run from the electric depot through the
  electrified section and across the non-electrified section to the next stop.
  The per-mode recharge fixture, the revision 27 savegame round trip, the determinism
  run and the depot layout check have not been executed.

## Open Questions

- Should schedule feasibility treat a fully electrified route as unlimited range instead
  of using the off-wire range?
- Should sound be selectable per mode through child nodes, in addition to the current
  smoke suppression in the Traction Types that do not burn fuel?
- Does the existing `weg_t::get_max_speed(bool)` argument mean "the vehicle needs
  electrification" at every call site? `rail_vehicle_t::check_next_tile` passes the
  inverse of `convoi_t::needs_electrification()`, while `vehicle_t::calc_speed_limit`
  passes `desc->get_engine_type() == electric`. The call sites are audited during the
  electrification work.
