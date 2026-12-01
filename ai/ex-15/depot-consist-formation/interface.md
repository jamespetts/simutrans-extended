---
status: draft
verified: ex-15 @ ce97f6a556 (2026-11-30, Fleet and Depots tab contents checked against gui/schedule_list.cc; Recipient and remaining-work claims corrected); per-slot breakdown (2026-11-30 working tree); second-hand sale controls (2026-11-30 working tree); coupled-set listing (2026-11-30 working tree); stock entries and force-new purchase (2026-12-01 working tree); whole-Consist disposal open question (2026-12-01 working tree)
---
# Depot consist formation: interface

Parent: [depot consist formation](../depot-consist-formation.md). This document describes the
Recipient, sale and per-line depot limit controls, the Fleet and Depots tabs, and the planned
Consists tab Maintenance column and depot pool view. Tags: `[CODE]` is verified against the
checked-out tree; `[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

## Recipient, sale and the per-line depot limit

These three features are separate from the Target Fleet Size and are often confused with it.

### Recipient

Each vehicle in the Depot Vehicle Pool has one Recipient, stored in `vehicle_t::loose_recipient_id`
and `vehicle_t::loose_recipient_flags` [CODE `vehicle/vehicle.h`]. The Recipient is the line or
Convoy that may take the vehicle:

- **Same line** (default): any Convoy of the line that released the vehicle may take it. This is
  what makes the two-train combination work: the carriages released by one train are available to
  the other train of the same line.
- **Any**: any line using the depot may take the vehicle. This is opt-in cross-line pooling.
- **Named line or Convoy**: only that line or Convoy may take the vehicle.

The Depot Consist Order's `available_to` setting controls the Recipient of the vehicles that the
order releases [CODE `dataobj/consist_order_t.h`]. The player can also change the Recipient of a
wagon in a laid-over Consist at a halt in the halt detail window (`gui_halt_loose_vehicles_t` in
`gui/halt_detail.cc`) [CODE]. A depot pool view (a window listing the loose vehicles in a depot)
that lets the player change a vehicle's Recipient is not implemented. The Recipient does not change
the vehicle's owner or livery.

### Sale, scrap, second-hand and move during work

The depot sell action disposes of each vehicle through `depot_t::sell_vehicle()`.
`depot_t::get_disposal_value()` selects the disposal value:

- **Refund**: a new vehicle that has never been driven and is still at its full
  value is refunded at `vehicle_desc_t::get_value()`. A second-hand vehicle is
  refunded at `vehicle_t::second_hand_price` while
  `vehicle_t::second_hand_refundable` is true, the seller can afford the amount
  and a suitable seller depot exists. The refund returns the vehicle to the
  seller's depot. `depot_frame_t::set_resale_value()` labels the button
  "Refund" when every vehicle in the selected Consist is refundable.
- **Scrap**: every other vehicle is sold for
  `vehicle_t::calc_scrap_value()`. Scrap is allowed while the vehicle's
  maintenance or overhaul work is in progress; the remaining work is abandoned.

The [Depot stock window](../../gui.md#depot-stock-and-maintenance-window) also
offers a loose vehicle to other players. The For sale checkbox sends
`TOOL_CHANGE_DEPOT` subcommand `'h'` with the asking price. The tool lists the
whole compulsory coupled set, so a locomotive and its tender are offered
together; `depot_t::get_vehicle_group_for_sale()` returns the set. The vehicles
leave `depot_t::vehicles` and are owned by `second_hand_market_t`; their rows
remain in the stock table with the checkboxes ticked until they are sold or
withdrawn. Unticking sends `'j'` and withdraws the whole set. Second-hand
listing is allowed only when every vehicle in the set is an Available Vehicle
and its Release Time has been reached, because a buyer must not receive a
vehicle that is still in works.

The depot purchase list also shows a separate entry for each loose vehicle type
in the depot, beside the new entry of the same type. Selecting the entry for a
loose vehicle sends `'a'` or `'i'` and reuses the oldest matching loose vehicle;
the new entry sends `'A'` or `'I'` and buys a new vehicle even when stock exists.

Moving a vehicle to another Convoy or depot while its work is in progress is refused; the work
state is not transferable. An Available Vehicle can be moved. A scrap sale during work deletes the
vehicle and therefore also removes any pending order that named it; the order becomes unsatisfiable
and is reported. How a whole Consist should be sold, scrapped or replaced is an open question in
[decisions and plan](decisions-and-plan.md#open-questions).

### Per-line depot limit

`simline_t::max_convoys_at_depot` limits how many of a line's Convoys may hold a maintenance place
at one depot at the same time [CODE `simline.cc`]. It is not the Target Fleet Size and it is not the
depot's physical vehicle capacity:

- The Target Fleet Size controls how many Convoys the line runs.
- The per-line depot limit controls how many of the line's Convoys may be in one depot for
  maintenance at once. The default is 1.
- The depot's `building_desc_t::get_max_vehicles_under_maintenance()` controls how many vehicles the
  depot can work on at once and lengthens the visit when a Convoy is larger.

A Held Convoy and the Depot Vehicle Pool do not count against the per-line depot limit, because
they are not seeking a maintenance place. The maintenance-cover example with two Convoys of one line
needs a per-line limit of at least 2 when the depot entry is conditional; otherwise the second
Convoy skips the depot. The Fleet tab's "Depot maintenance places per line" number input and Apply
button commit `TOOL_CHANGE_LINE` command `'D'`; the control is disabled while
`settings_t::get_simplified_maintenance()` is true.

## Interface

### Depot schedule entry

A depot entry in the schedule window shows a **Departure consist** tab instead of the stop
settings tabs [CODE `gui/schedule_gui.cc`]. The tab has the **Modify consist at this stop** button
(the shared `modify_consist` string), which opens the existing `consist_order_frame_t`, and a
status line that reads "Departure consist: unchanged" when the order is blank and "Departure
consist: order set" when it is not. The tooltip identifies the order as the depot's departure
consist. A depot-specific button label is not implemented.

### Fleet tab

The line management window has a **Fleet** tab immediately after the **Consists** tab (the
`"Convoys"` source string in `gui/schedule_list.cc`, translated to "Consists" in
`simutrans/text/en.tab`) [CODE `gui/schedule_list.cc`]. From top to bottom it has:

1. **Target consists** number input and **Apply** button, then **Depot maintenance places per
   line** number input and **Apply** button. The **Target consists** input sets
   `simline_t::target_convoy_count` through `TOOL_CHANGE_LINE` case `'n'`; the **Depot maintenance
   places per line** input sets `simline_t::max_convoys_at_depot` through case `'D'`. The
   depot-limit controls are disabled while `settings_t::get_simplified_maintenance()` is true, with
   the tooltip "Disabled in simplified maintenance mode."
2. **Fleet status** table with the header row "Fleet status | Consists" and one count row each for
   Deployed, Held, Under maintenance, Total assigned, Pool consists available and Maximum that can
   run now, followed by "Held/pool cost: <amount> per month". The **Pool consists available** value
   is the estimated number of complete Consists that the Depot Consist Orders can form from the
   depots on the line's schedule. The **Maximum that can run now** value is Deployed plus Held plus
   Pool consists available.
3. **Automatically adjust consists to match demand** switch; a **Load factor** table with columns
   Last Month and Last two months and rows Passengers, Goods and Used for adjustment; the "Add one
   consist when load factor is at least ... % for ... consecutive months" and "Remove one consist
   when load factor is at most ... % for ... consecutive months" controls; the "Keep the target
   between ... and ... consists (maximum 0 = no limit)" controls; **Target consists now** and
   **Next change** readouts; and the **Apply automatic adjustment** button. The **Used for
   adjustment** row is the higher of the passenger and goods two-month load factors and is the value
   the policy uses.
4. **Spacing (departures/month)** input with the clock interval beside it; **Use the same shift at
   every stop** switch and shift input; **Schedule frequency sets the number of consists** switch;
   one shift input for each timed stop when the same-shift switch is off; **Apply spacing** button;
   and the "Requires: N consists" readout. The behaviour is in
   [fleet and schedule-spacing synchronisation](fleet-spacing-sync.md).
5. One block for each depot entry in the line's schedule. A slot is one position in the Depot
   Consist Order; a required slot is a slot that is not optional, and an optional slot may be left
   unfilled. The first row reads "<depot>: order set or no order, N under maintenance, N pool (N
   available), up to N consist(s)". The available count
   excludes a vehicle with unfinished depot work or a future `vehicle_t::depot_release_time`. The
   "up to" count is the smallest number of available vehicles matching any required slot of the
   entry's Depot Consist Order, capped by the number of complete Consists that the available
   vehicles can fill at one vehicle per slot (`available / required_slots`); it is a practical greedy
   count, not an optimal packing. Optional slots do not reduce the count. If the order has no
   required slots, the estimate is the number of available vehicles. A depot entry without an
   order is greyed out with the tooltip "This depot has no departure consist order. Add one on the
   depot's schedule entry to re-form trains here."
   For an entry with an order, the block continues with:
   - a status line: "All required slots can be filled now.", "All required slots can be filled when
     maintenance finishes.", "First required slot without a matching vehicle: N", or "The order has
     no required slots.";
   - one row for each slot, showing "Slot N (<category>[, optional])" and "N available, N in
     maintenance". A required slot with no match is red; a slot with only maintenance matches is
     weak; an optional slot with no match is inactive. The tooltip lists the matching vehicle names
     under "Available" and "In maintenance";
   - a **Held consists: N** row when the depot holds Held Convoys of the line, with their names in
     the tooltip.
   The per-slot matching checks each slot against the vehicles in the depot. It does not check
   coupling, power or the order's front and rear constraints; the runtime matcher applies those
   when it forms the Consist.
6. **Vehicles due for overhaul** table with columns Vehicle, Consist and Due. Each row is one
   vehicle for which `vehicle_t::is_overhaul_due()` is true in a Consist assigned to the line. In
   simplified maintenance mode the table is replaced by "Overhaul tracking is disabled in simplified
   maintenance mode."

The reasons a Consist cannot be dispatched or withdrawn are not shown. The depot queue position is
in the separate **Depot stock** window (`depot_stock_frame_t` in `gui/depot_frame.cc`), and the
**Depots** tab shows each schedule depot's queue summary and the state and remaining time of each
of the line's Consists in it. The Fleet tab rebuilds the depot blocks at most once per second while
it is open, so the counts and slot matches can lag a live vehicle change by up to one second.

### Consists tab

The **Consists** tab has no **Maintenance** column [CODE `gui/schedule_list.cc`]. A proposed
read-only column, not implemented, would show for each `convoi_t` on the line the compact state
and, where relevant, the remaining work:

- `DEPLOYED`;
- `ENTERING DEPOT`;
- `MAINTENANCE` with the remaining wait, the vehicle queue position and how many of the Convoy's
  vehicles are still unreleased;
- `OVERHAUL` with the same per-vehicle information;
- `AWAITING TRIGGER`;
- `HELD` (an `INITIAL` Convoy) with the depot and the reason it is held;
- `REPLENISHING` or `SHUNTING` when those states apply;
- `NO ROUTE` with the existing problem report.

The proposed column is read-only. It answers "where is each train in the maintenance cycle?" without
opening each Convoy's detail window.

### Learnability

The consist-order editor is powerful but assumes the player already understands slots,
alternatives, rules, optional slots and recipients. A player who only wants to change which
carriages a locomotive hauls should not need to learn the rule editor. The depot formation feature
must have a simple default and a clear explanation of the one rule that matters:

> A depot entry with no departure consist leaves the train as it is. A depot entry with a
> departure consist breaks the train up on arrival and forms a new train from the vehicles in the
> depot when the order can be satisfied.

The default is a Blank Depot Consist Order, so a player who ignores the feature sees no change in
operation. The controls are opt-in. The schedule window's depot entry shows "Departure
consist: unchanged" or "Departure consist: order set" beside the shared **Modify consist at this
stop** button. A simpler editor and a depot-specific button label are not implemented.

### Remaining interface work

The Fleet tab and the **Depot stock** window are implemented. The **Consists** tab **Maintenance**
column, a depot pool view and the Fleet tab's explanations of why a Consist cannot be dispatched or
withdrawn are not implemented. The depot pool view would show the vehicles in a depot and let the
player change each vehicle's Recipient; the **Depot stock** window in
[gui](../../gui.md#depot-stock-and-maintenance-window) is a separate window and is not that view.

The remaining interface design uses this document's grouping and content as its starting point and
must produce:

- a legible, well-laid-out, inviting design that fits the existing Simutrans window style;
- controls grouped by task, with the task's primary values first and the supporting detail second;
- an explanation of every non-obvious value, especially the difference between the target, the
  per-line depot limit and the depot's vehicle capacity;
- the additional information a player needs: overhaul due dates, maintenance queue position, the
  age and value of spare stock, the monthly cost of spares, the load factor history, and the
  reason a depot is greyed out;
- a check that every control has a tooltip and an in-game help link, and that all strings go
  through `translator::translate`.

## Open questions

- Should the depot pool view label the sell action "Scrap" until the secondhand market exists, or
  offer both scrap and listing immediately? The proposal uses the sell path as scrap and adds
  listing when the market exists.
- Should the Fleet tab's "Maximum that can run now" count only complete Consists, or also the
  maximum if the player lengthens or shortens the orders? The implemented count uses the required
  slots under the current orders.
- Should the replacement window's "replace instead of overhaul" and the Depot Consist Order share
  a single authoring screen eventually? The proposal keeps them separate.
- Which additional fleet values should the Fleet tab show: vehicle age, value, overhaul due date,
  load-factor history, monthly spare cost, or depot distance? The interface design decides the
  final set within the grouping and content described in this document.
