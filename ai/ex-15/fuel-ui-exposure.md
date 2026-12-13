---
status: draft
verified: ex-15 @ 5461113ee4 plus working-tree multi-mode fuel-row audit (2026-12-13); earlier content at 95dcd9caa5 plus working-tree fuel UI, settings inputs, multi-mode presentation and timeline-disabled prices view (2026-12-06); prices window Recent and All time spans before the game start (2026-12-08 working tree)
---
# Fuel UI exposure

**Covers**: `gui/prices_frame.{h,cc}`, `gui/components/gui_chart.{h,cc}`,
`gui/convoi_detail_t.{h,cc}`, `gui/components/gui_convoy_assembler.{h,cc}`,
`gui/vehicle_detail.cc`, `gui/fleet_management_frame.cc`, `gui/consist_order_gui.cc`,
`gui/money_frame.{h,cc}`, `player/finance.{h,cc}`, `vehicle/vehicle.cc`,
`descriptor/vehicle_desc.h`, `dataobj/settings.{h,cc}`, `simutrans/text/en.tab`,
`simutrans/text/en/prices.txt`, and the fuel model documents linked below.

This document registers the model inputs and cost layers that change fuel burn or fuel
cost, and records where the user interface exposes each one. A **Fuel Balancing
Feature** is one such input or cost layer. The engine implementation is described in
[fuel consumption model](fuel-consumption-model.md).

## Terms

- **Consist**: the set of coupled vehicles the engine drives as one unit. The code uses
  the historic name convoy (`convoi_t`, `convoy_t`); see [glossary](../glossary.md).
- **Waytype**: the kind of transport infrastructure a vehicle uses, such as road, track,
  water, tram or air.
- **Fuel Duty**: an absolute tax per fuel unit, keyed by engine type and waytype in
  `config/prices.tab`. It is added to the **Net Fuel Price** defined in
  [fuel consumption model](fuel-consumption-model.md) section 13.
- **Net Fuel Price**: the price of the fuel itself in `config/fuel.tab`, excluding Fuel
  Duty and other taxes.
- **Reference Fuel per Kilometre**: the fuel burn at the reference speed and reference
  mass. `vehicle_desc_t::get_reference_fuel_per_km(mode)` returns it; see
  [fuel consumption model](fuel-consumption-model.md) section 6.2.
- **Auxiliary Fuel**: fuel drawn per hour for idling, heating, cooling, lighting and
  similar standing loads. See [standing auxiliary](standing-auxiliary.md).
- **Regenerative Braking**: the share of braking work credited back as fuel. See
  [fuel consumption model](fuel-consumption-model.md) section 8.
- **Fuel Mass** and **Tank Capacity**: the consumable fuel currently aboard a vehicle and
  the full-tank quantity. See [aircraft fuel mass](aircraft-fuel-mass.md).
- **Trailing Drag Percentage**: the share of a trailing vehicle's drag coefficient added
  to the leading vehicle's coefficient in a land consist. See
  [consist drag](consist-drag.md).
- **Main Curve**: in the Fuel prices graph, the solid curve showing Net Fuel Price plus
  Fuel Duty for the selected Waytype, or the Net Fuel Price alone when no Waytype button is
  pressed.
- **Ghost Curve**: in the Fuel prices graph, the pale curve showing Net Fuel Price alone.
  It uses the Main Curve's colour blended toward white and appears only in years whose
  Fuel Duty is above zero.
- **Descriptor**: a `vehicle_desc_t`, the pakset's definition of a vehicle type. A
  `vehicle_t` is one vehicle instance in the world and can hold live state, such as the fuel
  mass currently aboard, which a descriptor cannot.
- **Traction Mode**: one of a vehicle's alternative propulsion systems. A multi-mode vehicle
  declares more than one; each mode has its own engine type, power, speed, range and fuel
  figures. See [bimode vehicles](bimode-vehicles.md).

## Presentation surfaces

The fuel values for a vehicle type or a vehicle instance appear in five surfaces, which
differ in whether they hold a live `vehicle_t` or only a descriptor:

- The depot vehicle specification (`gui_vehicle_spec_t` in
  `gui/components/gui_convoy_assembler.cc`) is the purchase-decision view. It holds a
  descriptor for every entry and a `const vehicle_t *` for a vehicle in the assembled
  consist, loose stock and second-hand listings. A single-mode vehicle uses three columns:
  technical data, prices and operational data. A multi-mode vehicle replaces the single-mode
  speed, range, power, gear and fuel rows with a full-width traction-mode table.
- The consist details specification table (`gui_convoy_spec_table_t` in
  `gui/convoi_detail_t.cc`) has one column per vehicle in the consist. Its **Main** view is
  the code's `SPEC_TABLE_PHYSICS` view. It holds the consist handle and reads both
  descriptors and live vehicle state.
- The consist details selected-vehicle panel (`gui_vehicle_maintenance_t` in
  `gui/convoi_detail_t.cc`) holds one `vehicle_t *` and shows that vehicle's costs and
  condition.
- The vehicle detail window (`gui/vehicle_detail.cc`) holds only a descriptor.
- The Fleet Management type detail (`gui/fleet_management_frame.cc`) also holds only a
  descriptor.

The consist details specification table and the selected-vehicle panel show the consist's
active traction mode. The depot specification and Fleet Management show every mode of a
multi-mode vehicle. The vehicle detail window shows the first mode's reference fuel
consumption and regenerative braking.

## Current exposure

| Feature | Where the user sees it | Status |
|---|---|---|
| Net Fuel Price per engine type | Prices and rates window, Fuel prices section | Exposed |
| Fuel Duty rate | Prices and rates window: Main Curve, hovered band and Waytype buttons; timeline-disabled Fuel duty column | Exposed |
| Fuel Duty in per-kilometre fuel cost | Consist details, depot specification, Fleet Management, delivery charge | Exposed |
| Reference Fuel per Kilometre | Depot specification, consist details, Fleet Management, consist-order fuel rule | Exposed |
| Auxiliary Fuel | Depot specification, consist details, selected-vehicle panel, Fleet Management: cost per hour, with the cost basis in the tooltip | Exposed |
| Regenerative Braking | Depot specification, consist details, selected-vehicle panel, Fleet Management, vehicle detail window | Exposed |
| Fuel Mass and Tank Capacity | None | Deliberately not exposed |
| Reserved fuel settings | Settings > Extended > General Ex. | Exposed |
| Trailing Drag Percentage | Settings > Extended > General Ex. for road, track, monorail, maglev, tram and narrow gauge | Exposed |
| Multi-mode fuel values | Depot traction-mode table, consist details active mode, Fleet Management per mode | Exposed |
| Vehicle detail fuel values | Average fuel consumption and regenerative braking | Exposed |
| Fuel model parameters | None | Deliberately not exposed |
| Water bollard pull factor | Settings file only; not saved | Deliberately not exposed |
| Fuel prices without a timeline | Prices and rates window, current-values table | Exposed |

## Implemented: Fuel Duty in the Prices and rates window

**Files:** `gui/prices_frame.{h,cc}`, `gui/components/gui_chart.{h,cc}`,
`simutrans/text/en/prices.txt`.

- `prices_frame_t::build_series` creates a fuel series when
  `prices_frame_t::fuel_engine_defined` finds an own `fuel[...]` series or any
  `fuel_duty[engine,waytype]` series. A Fuel Duty series with no matching Net Fuel Price
  therefore still appears.
- `prices_frame_t::build_fuel_waytype_controls` collects the waytypes that have at least one
  Fuel Duty series. `prices_frame_t::build_fuel_waytype_buttons` creates one icon button per
  waytype on the table page and one on the graph page; the button image is the waytype skin
  from `skinverwaltung_t::get_waytype_skin`, and the tooltip is the translated waytype name.
  If the pakset has no skin for a waytype, the button uses the translated waytype name as
  text instead. The table page and the graph page have separate button rows because one
  component cannot live in two containers. The table page shows the buttons without a text
  label. The graph page labels them **Show fuel duty for** and attaches a tooltip:
  **Show fuel prices with and without fuel duty. Select a waytype to add its duty; select
  it again to remove it.**
- `prices_frame_t::toggle_fuel_waytype` keeps at most one button pressed in each row. Pressing
  the selected button again clears the selection and sets `fuel_duty_enabled` false, so both
  views show net fuel prices. Pressing any button selects that waytype and enables duty.
  `prices_frame_t::effective_fuel_duty` returns 0 while duty is disabled.
- The table shows Net Fuel Price plus Fuel Duty for the selected Waytype, or the Net Fuel
  Price alone when no button is pressed. The graph draws two curves per engine type: the Main
  Curve and the Ghost Curve. The Ghost Curve uses `display_blend_colors` with 60 per cent
  white, so it is the same hue as the Main Curve and paler. The series toggle shows or hides
  both curves together.
- `prices_frame_t::build_chart` calls `gui_chart_t::set_band` for each fuel pair. In
  `gui_chart_t::draw`, `gui_chart_t::find_band_curve` selects the pair whose nearer curve is
  closest to the pointer, and `gui_chart_t::draw_band` fills the vertical space between the
  two curves for that pair. The fill uses the Main Curve colour blended 30 per cent over the
  chart background. Only one band is filled at a time, so overlapping duty bands never merge.
  The pointer position is sampled from `get_mouse_pos()` during the draw, so the fill follows
  a hover without holding a mouse button.
- `prices_frame_t::update_values` writes `CHART_NO_VALUE` into the Ghost Curve table when the
  duty is zero. `gui_chart_t` treats `CHART_NO_VALUE` as an absent point: it draws no marker
  and breaks the line, so the Ghost Curve has a gap in those years. The band fill skips the
  same missing points.
- The graph page has no legend sentence; the **Show fuel duty for** label, its tooltip, the
  curve styles and the hovered band carry the meaning. The table page has no duty text label.
  The fuel note reads **Fuel cost per unit, including duty.** while duty is enabled. It reads
  **Fuel cost per unit, excluding duty.** while duty is disabled; a game with no duty history
  adds **No fuel duty history is available for this game.**
- Battery and fuel-cell traction with no own fuel price or duty series is covered by the
  electric series. A battery or fuel-cell series with its own price or duty uses
  `prices_frame_t::effective_fuel_cost` and `prices_frame_t::effective_fuel_duty`, which fall
  back to the electric series for whichever of the two is missing. This matches
  `vehicle_desc_t::get_fuel_cost_per_unit` and `vehicle_desc_t::get_fuel_duty_per_unit`.
- `prices_frame_t::update_fuel_series_visibility` hides an engine series for the selected
  Waytype when its price and duty are zero throughout the displayed span. The **Select all**
  button applies to visible series only. Changing the Waytype or the Recent/All time period
  re-evaluates visibility and preserves a manually hidden series while it remains available.
- The **Recent/All time** filter uses the years that the view displays. Recent covers the
  `YEARS_DISPLAYED` years ending with the current year; All time covers the fuel section from its
  earliest defined year to the current year. A fuel that had a price or duty only in earlier years
  therefore appears in either view that includes those years.
- A game with no Fuel Duty history shows **No fuel duty history is available for this game.**
  and no Waytype buttons. This covers both a pakset with no duty series and a save written
  before Extended save revision 31.

### Verification of the Prices and rates window

Checked on 2026-12-05 in a new game started in 1999 with pak128.Britain-Ex, the
`Profile|x64` build, and the first Waytype button (road) pressed. The Fuel prices graph
showed the Waytype buttons and both curves for diesel and petrol. The Main Curve read 119.35
for diesel and 126.90 for petrol; the Ghost Curve read 28.71 and 36.26. Hovering the diesel
curve filled the band between 28.71 and 119.35; hovering the petrol curve filled the band
between 36.26 and 126.90. The Main Curve read 11.12 for steam, 6.96 for electric and 57.84
for turbine; those engine types have no road duty, so their Ghost Curves were absent. The
displayed numbers use the fuel price unit defined in
[fuel consumption model](fuel-consumption-model.md) section 13.

The check also found a defect in the duty reader. The generic `tabfile_t` reader treated
the comma inside `fuel_duty[engine,waytype]` as a separator between alternative parameter
values and rewrote the key, so `karte_t::fuel_duty_init` found no keys and a new game loaded
no duty. `karte_t::prices_init` and `karte_t::fuel_duty_init` now pass `false` as the
`tabfile_t` constructor's `expand_parameters_` argument, which stores those keys literally.
A save written before [Extended save revision 31](fuel-consumption-model.md) has no duty
history; `demo.sve` is such a save, so it correctly shows the no-duty message.

## Implemented: timeline-disabled Prices and rates view

**Files:** `gui/prices_frame.{h,cc}`, `simutrans/text/en/prices.txt`.

`prices_frame_t` checks `welt->get_timeline_year_month()` in its constructor. When the
timeline is disabled, `prices_frame_t::build_simple_view` replaces the Tables and Graphs tabs
with one current-values table and no charts:

- The table has the columns **Item**, **Current value** and **Fuel duty**. Section header
  rows separate price indices, fuel prices and staff wages.
- Price indices show `welt->get_inflation_adjusted_price(0, 100, price_type)` as a
  percentage. With a month year of 0 the accessor returns the base value, so every index
  reads 100 per cent.
- Fuel prices show `prices_frame_t::effective_fuel_cost(0, engine_type)` plus
  `prices_frame_t::effective_fuel_duty(0, engine_type, fuel_waytype)`; the duty column shows
  the duty component or `-`. The Waytype buttons stand above the table and
  `prices_frame_t::update_simple_values` refreshes the values when the selection changes.
- Staff wages show `welt->get_staff_salary(0, staff_type)`.
- Interest and tax rates are omitted. Their values are read through
  `welt->get_inflation_adjusted_price(monthyear, 100, price_type)`, which returns the base
  value for a month year of 0, so the pakset's rates are unavailable without a timeline. The
  view states this in a label.
- The view adds the label **The timeline is disabled, so only current values are shown.**
  and uses `simple_scrolly` for vertical and horizontal scrolling.

## Implemented: Fuel Duty in per-kilometre fuel cost

**Files:** `gui/convoi_detail_t.{h,cc}`, `gui/components/gui_convoy_assembler.cc`,
`gui/fleet_management_frame.cc`, `vehicle/vehicle.cc`.

The displayed fuel cost per kilometre is the sum of:

```
net fuel cost per kilometre = get_fuel_cost_per_unit(mode) * get_reference_fuel_per_km(mode) / fuel_unit_cost_divider
fuel duty per kilometre    = get_fuel_duty_per_unit(mode) * get_reference_fuel_per_km(mode) / fuel_unit_cost_divider
```

- `gui/convoi_detail_t.cc` adds the `SPEC_FUEL_DUTY` row, labelled **of which fuel duty**,
  after the **Fuel cost per km** row. The consist summary totals both rows. Both rows use the
  active traction mode and show the mode's design speed in the `@` suffix.
- `gui_vehicle_maintenance_t` shows the same two values for the selected vehicle, using the
  active traction mode and the mode's design speed.
- `gui/components/gui_convoy_assembler.cc` shows the total in **Fuel cost** and adds an
  **of which fuel duty** row in the single-mode depot specification. The multi-mode
  traction table adds a **Fuel duty** column after **Fuel cost**. The single-mode
  specification also shows the **Fuel rate** before the fuel cost.
- `gui/fleet_management_frame.cc` shows **Fuel cost per km** as the total and adds an
  **of which fuel duty** row for a single-mode vehicle. A multi-mode vehicle shows
  **Fuel cost** and **of which fuel duty** in its per-mode row.
- `vehicle_t::calc_delivery_cost` adds the duty component to the fuel cost used for the
  delivery charge, so the displayed and charged delivery figures agree.
- The depot specification does not use a tooltip for the split. The duty is a visible row
  or column, because the purchase price is available without hovering the vehicle icon.

## Implemented: Fuel Duty in the Finances window

**Files:** `gui/money_frame.{h,cc}`, `player/finance.{h,cc}`.

- The accrual profit-and-loss view and its chart show **Tax and fuel duty** and **of which
  fuel duty**, using `ATV_FUEL_DUTY` for all transport types.
  `finance_t::book_fuel_duty` records Fuel Duty separately from the net fuel cost booked by
  `finance_t::book_fuel_costs`.
- The cash-flow **Fuel** series uses `ATV_FUEL_COST` only, so it shows net fuel and electricity
  cost without Fuel Duty. The transport-type selector cannot show duty in the cash-flow view.

## Implemented: per-vehicle fuel rows

**Files:** `gui/components/gui_convoy_assembler.{h,cc}`, `gui/convoi_detail_t.{h,cc}`,
`gui/vehicle_detail.cc`, `gui/fleet_management_frame.cc`, `descriptor/vehicle_desc.h`,
`simutrans/text/en.tab`.

`vehicle_desc_t::get_fuel_unit_name(engine_type)` returns the display unit of a mode's fuel:
`Wh` for electric, battery, fuel-cell and hydrogen traction, `mL` for diesel, petrol and bio
traction, `g` for steam and `units` otherwise. The fuel rate rows append `/km` to that unit.
The displayed auxiliary fuel value is money per hour; the tooltips state that it is the cost
of the fuel drawn per hour at the mode's fuel price including fuel duty.

- **Depot specification, single-mode.** The technical column shows **Regenerative braking**
  (`get_regen_braking_percent(0)`, per cent). The prices column shows **Fuel rate**
  (`get_reference_fuel_per_km(0)`, unit per kilometre), **Fuel cost**, **of which fuel duty**
  and, when the mode draws auxiliary fuel, **Auxiliary fuel cost per hour**. The Fuel rate
  tooltip names the mode's design speed (`get_mode_topspeed(0)`) and the model's reference
  mass (`get_fuel_ref_weight_kg()`). The auxiliary fuel cost per hour is
  `(get_fuel_cost_per_unit(0) + get_fuel_duty_per_unit(0)) * get_aux_fuel_per_hour(0) /
  get_fuel_unit_cost_divider()`; its tooltip states that the cost uses the mode's fuel price
  including duty.
- **Depot specification, multi-mode.** The traction-mode table has the columns **Mode**,
  **Power / tractive effort**, **Max. speed**, **Range**, **Fuel rate**, **Fuel cost**,
  **Fuel duty**, **Auxiliary fuel cost** and **Regenerative braking**. The fuel rate uses
  `g/km` for steam. A mode whose reference fuel per kilometre is zero shows `-` in the
  **Fuel rate** column, matching the **Fuel rate** row in the single-mode specification. The
  auxiliary fuel cost is money per hour; its tooltip states the cost basis.
- **Consist details specification table.** The **Main** view adds the rows **Auxiliary fuel
  cost per hour** and **Regenerative braking** (`get_regen_braking_percent(mode)`). The
  auxiliary fuel cost uses the same formula as the depot prices column; its header tooltip
  explains the cost basis. The fuel rate, fuel cost and fuel duty rows
  use the active traction mode. A multi-mode vehicle's **Traction type** cell appends
  ` (n/total)`, and its header tooltip states that the consist shows the mode in use. The
  rated-speed row uses the display mode. Its header tooltip explains that the value is the
  speed the vehicle can sustain while hauling the heaviest load it can start from rest on
  level track at full power.
- **Selected-vehicle panel.** Adds **Auxiliary fuel cost per hour** and **Regenerative
  braking** rows and uses the active traction mode for the fuel cost, fuel duty, auxiliary
  fuel cost and regenerative braking values.
- **Vehicle detail window.** Shows exactly two fuel rows: **Average fuel consumption**
  (`get_reference_fuel_per_km(0)`, unit per kilometre) and **Regenerative braking**
  (`get_regen_braking_percent(0)`, per cent). The window holds only a descriptor, so it shows
  no live fuel mass or fuel cost.
- **Fleet Management type detail.** A single-mode vehicle shows the fuel rate, fuel cost,
  fuel duty, auxiliary fuel cost and regenerative braking rows. A multi-mode vehicle shows
  one row per mode with the mode's power, speed, range, fuel rate, auxiliary fuel cost,
  regenerative braking, fuel cost and fuel duty.

## Implemented: fuel settings

**Files:** `gui/settings_stats.cc`, `dataobj/settings.{h,cc}`.

- **Reserved fuel.** Settings > Extended > General Ex. has `fuel_reserve_percent` (0-1000),
  `fuel_reserve_minutes` (0-10080) and `fuel_reserve_speed_kmh` (0-1000, where 0 means the
  mode's design speed). The fields are saved at Extended save revision 34, and
  `vehicle_t::refuel_for_leg` applies them to every mode with a finite tank.
- **Trailing drag.** The same tab has `trailing_drag_percent_road`, `_track`, `_monorail`,
  `_maglev`, `_tram` and `_narrowgauge`, each 0-100 per cent. The array is saved at Extended
  save revision 33 and used in `adverse_summary_t::finalize`. Water sums every hull in full
  and air is one aircraft, so the factor has no effect there; the settings expose the six
  land waytypes only. The parser's `trailing_drag_percent_water` key is removed.
- The General Ex. page labels each row with its `simuconf.tab` key name.

## Already tracked or deliberately not exposed

- **Fuel Mass and Tank Capacity.** A live per-mode **Fuel aboard** row is not exposed. A
  vehicle's consumable fuel mass is an operational detail, and a row for it would duplicate
  the static range without adding a purchase or operating decision. The static range row
  remains the operational limit.
- **Fuel model diagnostics.** The vehicle detail window does not show the resolved fuel
  model, reference speed and mass, drag coefficient, fuel density or whether the consumption
  is a stored `fuel_per_km` or derived from `fuel_per_kwh`.
- **Water bollard pull factor.** `settings_t::water_bollard_pull_factor_percent` is read from
  `simuconf.tab` and used in `descriptor/vehicle_desc.cc` for propeller water craft without a
  declared `tractive_effort`. It is not in `settings_t::rdwr` and has no UI.
- **Whole-consist fuel estimate**: [project roadmap](../project-roadmap.md#whole-consist-fuel-estimate-in-the-vehicle-windows)
  records that the convoy assembler and consist details show one vehicle's reference
  figure instead of a consist estimate. The helper should include Auxiliary Fuel,
  Regenerative Braking and Fuel Duty.
- **Battery and fuel-cell round-trip efficiency**: `battery_round_trip_efficiency` and
  `fuel_cell_round_trip_efficiency` are pakset authoring aids. The engine stores and
  checksums them but does not apply them, because `fuel_per_kwh` already includes the
  round trip. They stay out of the settings UI.

## Checks

- The depot specification shows the fuel rate, auxiliary fuel cost per hour, regenerative
  braking and fuel cost at the mode's design speed. A multi-mode vehicle shows one row per
  mode with the fuel rate, auxiliary fuel cost and regenerative braking columns; steam rates
  use `g/km`, and a mode whose reference fuel per kilometre is zero shows `-` in the
  **Fuel rate** column. The consist details rated-speed tooltip names the traction mode shown
  for the vehicle.
- The consist details table shows the active traction mode, the ` (n/total)` label and the
  auxiliary fuel cost and regenerative braking rows; a mode change refreshes the table. The
  window opens at a height that shows the Details tab rows when that tab is active.
- The vehicle detail window shows average fuel consumption and regenerative braking, and no
  auxiliary fuel cost, fuel cost or fuel mass.
- The Fleet Management type detail shows the single-mode fuel rows and, for a multi-mode
  vehicle, one row per mode with the fuel values.
- Settings > Extended > General Ex. shows the three reserved-fuel inputs and the six
  trailing-drag inputs, and the values persist in a save.
- With the timeline disabled, the Prices and rates window shows the current-values table,
  the Waytype buttons and the Fuel duty column, with no Tables or Graphs tabs.
- With a Fuel Duty series, the Fuel prices table shows gross values and the graph shows the
  Main Curve plus the Ghost Curve, with gaps where duty is zero.
- The Waytype buttons change both the table and the graph, and at most one button is pressed.
- Pressing the selected Waytype button again clears the selection; both views then show net
  fuel prices and no Ghost Curve or band.
- Hovering a fuel curve fills only that series' duty band; overlapping bands do not merge.
- The depot, consist and Fleet Management fuel cost includes duty and shows the duty row or
  column.

## Open questions

- Should a battery or fuel-cell engine type with no own price and no own duty get a
  separate series, or is the electric series sufficient? The current rule uses the
  electric series and adds no duplicate engine series.
- Should the Waytype buttons list a waytype whose Fuel Duty series exists but is zero
  throughout the displayed span? The current rule lists it because the series is defined,
  then hides engine series that have no price or duty for it.
- Should `vehicle_t::calc_delivery_cost` include Fuel Duty? It currently does, matching
  the displayed per-kilometre fuel cost.
- Should the timeline-disabled Prices and rates view show interest and tax rates? The
  current view omits them because `karte_t::get_inflation_adjusted_price(0, ...)` returns
  the base value and cannot supply the pakset rates.
- Should the game allow live editing of `config/fuel.tab` and `config/prices.tab`? The
  current window is a read-only display of pakset data.
