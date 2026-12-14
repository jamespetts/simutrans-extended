---
status: draft
verified: ex-15 @ bf012e7db4 plus working tree (2026-12-13, Replace Flag implemented and rotation tested); Replace Flag player control @ working tree (2026-12-14)
---
# Consist recombination: authoring usability

**Covers:** `gui/schedule_gui.*`, `gui/consist_order_gui.*`,
`gui/halt_detail.cc` (`gui_halt_loose_vehicles_t`), `dataobj/consist_order_t.*`,
`dataobj/schedule.cc` (`schedule_t::get_couple_target`), `simconvoi.cc`
(`convoi_t::match_consist_order`, `optional_consist_matcher_t`,
`paired_exchange_solver_t`, `convoi_t::hat_gehalten`,
`convoi_t::process_consist_order`, `convoi_t::commit_recombined_consist`,
`convoi_t::commit_paired_exchange`), and the player help pages in
`simutrans/text/en/`.

Parent: [recombination design](../recombination-design.md). Runtime and terms:
[consist recombination](../../consist-recombination.md). GUI conventions:
[gui](../../gui.md). Feature status: [schedule and consists](../schedule-and-consists.md).

## Terms

Consist, Consist Order (End-State Order), Division, Paired Exchange, Laid-Over
Pool, Loose Stock, Recipient and Through Coach are defined in
[consist recombination: terms](../../consist-recombination.md#terms).

This document adds:

- **Change Point.** A schedule entry at which the formation that leaves the stop
  differs from the formation that arrived. A change point needs a consist order,
  a couple or uncouple flag, or both.
- **Arriving Formation.** The vehicles a consist has when it stops at a change
  point, before its order runs.
- **Replace Flag.** A per-slot setting that prevents the matching code from keeping the vehicle
  already in that order position. It is stored in `consist_order_element_t::replace` and
  implemented under [Replace flag](authoring-usability-design.md#replace-flag).

## The authoring path

A stop entry has two tabs in `schedule_gui_t`: "Details" (`entry_setting_1`) and
"Consist re-formation" (`entry_setting_2`). The second holds "Modify consist at
this stop" (`bt_consist_order`), the lay-over, ignore-choose and trigger
controls, the couple controls (`bt_couple`, target mode and selector, target-entry
picker, reversed flag) and the divide controls (`bt_uncouple`). A depot entry has
a "Departure consist" tab (`cont_depot_order`); a waypoint has only "Details"
[CODE].

"Modify consist at this stop" opens `consist_order_frame_t`
(`gui/consist_order_gui.cc`), a singleton window with the tabs "Consist copier"
and "Vehicle picker". The order is drawn as one horizontal row of slot cards
(`cont_order_overview_t`; `scroll_order` is a `gui_scrollpane_t` constructed with
horizontal scrolling and no vertical scrolling), so a long train is a wide row
of narrow cards. Each slot card carries the checkboxes "Any vehicle may occupy
this slot", "This slot may be omitted" and "Replace the vehicle here", and the
"Required load state" selector (`gui_vehicle_description_element_t`) [CODE].

The order is an end state: the ordered vehicles the consist must have from that
stop onward. A later entry with no order leaves the formation as it is. The order
is written into the schedule window's working copy when `consist_order_frame_t`
closes (`consist_order_frame_t::save_order`); the copy reaches the line or consist
only when the schedule window closes (`schedule_gui_t::infowin_event`,
`WIN_CLOSE`).
`consist_order_frame_t::retarget` runs only when the player presses "Modify
consist at this stop" again, so the order window keeps its entry [CODE].

The help pages explain the mechanisms: `consist_recombination.txt`,
`couple_divide.txt`, `consist_order.txt` and `loose_vehicles.txt` [CODE].

## What the player must state

At each change point the player states:

- the full ordered list of vehicles after the stop, one slot per position; each
  slot holds one or more prioritised alternatives, either a specific
  `vehicle_desc_t` or a rule (`vehicle_description_element`), with optional slots
  (`consist_order_element_t::optional`) and a loaded or empty requirement
  (`vehicle_description_element::load_requirement`);
- for a couple or uncouple entry, the target line or consist, the target's schedule
  entry (`target_unique_entry_couple` or `target_unique_entry_uncouple`) and, for
  a mirrored target schedule, the direction flag;
- the Recipient of vehicles the order releases (`available_to_id`,
  `available_to_flags`).

The list runs from the front of the train to the rear in the direction of
travel; on a consist that is running reversed, this is the reverse of the
on-screen vehicle order. The order check (`consist_order_t::check`, displayed by
`consist_order_frame_t::update_order_check`) reports the first structural problem
with the affected position; it is advisory and never blocks a save. It treats a
named vehicle as available, because a couple order may draw that vehicle from
another consist [CODE].

`consist_order_t::set_convoy_order`, the action of "Copy consist order", copies
the selected consist's vehicle types as specific alternatives. That is the
shortest authoring path for a full formation, and it produces an order that names
those types [CODE].

The counts below are approximate, derived from the widget sequence [UNVERIFIED].

## The four operations

| Operation | Expressible | Limit |
| --- | --- | --- |
| 1. Swap tired horses for fresh horses of the same type | Yes, with a Replace Flag slot | The Laid-Over Pool must hold a fully replenished horse, or the collecting consist must replenish the consist on departure |
| 2. Change electric to diesel traction and back | One direction per change point | A mirrored schedule applies the same order on both visits; the Laid-Over Pool needs a spare locomotive |
| 3. Swap one loaded trailer for another loaded trailer | Yes, with a Replace Flag slot | The load-state difference is no longer needed to distinguish the trailers |
| 4. Move a Through Coach from an express to a local | Yes | A Paired Exchange needs both consists at the stop; the asynchronous release and collection pattern is robust |

The player sets the Replace Flag with the "Replace the vehicle here" checkbox
on the slot card in `consist_order_frame_t`
(`gui_vehicle_description_element_t`, `gui/consist_order_gui.cc`), or through the
script API (`consist_order_element_x.replace`).

### 1. Stagecoach horse rotation

The operation is a same-type substitution: the arriving horse and the replacement
horse have the same `vehicle_desc_t`. Without a Replace Flag, the
`convoi_t::match_consist_order` rule that tries the vehicle already in the
position first (`shadow_consist[i]`) keeps the tired horse. A slot carrying the
Replace Flag omits that vehicle: `convoi_t::match_consist_order`,
`optional_consist_matcher_t` and `paired_exchange_solver_t` fill the position from
the consist's other vehicles and the Laid-Over Pool, and try a candidate for which
`vehicle_t::needs_replenishment()` is false before one for which it is true
[CODE].

A plain uncouple cannot provide the operation: a retained portion must pass the
power check in `convoi_t::match_consist_order`, and a stagecoach body without
its horse is unpowered. Two consecutive entries at the same halt cannot be
authored: `schedule_t::cleanup()` removes a consecutive duplicate position when
the schedule window closes. A second recombination at the same halt would also
be skipped because `convoi_t::hat_gehalten` sets `recombination_pending` only
when `first_run` is true [CODE]. The Replace Flag avoids both problems.

Loose Stock at a halt has no replenishment state of its own. In normal
maintenance mode `convoi_t::laden` replenishes the consist after the
recombination, so a pooled horse is refuelled when the next leg needs it; the
horse left behind keeps its counter until the collecting consist's replenishment
resets it. In simplified maintenance mode (defined in
[range stops and replenishment](../range-stops-replenishment.md))
`convoi_t::hat_gehalten` calls `complete_replenishment` before the recombination
and `convoi_t::laden` performs none, so a pooled horse runs one leg on its stored
counter [CODE].

Cost: the model supports the operation with a Replace Flag slot. The pool must
hold a fully replenished horse or the collecting consist must replenish the
consist on departure. The player sets the flag with the "Replace the vehicle
here" checkbox on the slot card; the control is described under
[Replace flag](authoring-usability-design.md#replace-flag).

### 2. Electric and diesel locomotive change

The operation works at one change point in one direction. The order's locomotive
slot names the diesel type or a diesel rule; the arriving electric locomotive
does not satisfy the slot, so `convoi_t::match_consist_order` takes the diesel
from the Laid-Over Pool. The electric locomotive is displaced into the pool as
Loose Stock with the Recipient from the order [CODE].

Authoring costs about 14 to 18 interactions: open the schedule, select the stop,
open "Consist re-formation", press "Modify consist at this stop", copy a consist,
remove the locomotive slot, add the diesel type at position 1 in "Vehicle
picker", and close the order and schedule windows [UNVERIFIED].

The spare locomotive must already be at the stop. A prior order can seed it; a
realistic first run attaches the diesel to the electric-hauled train and drops
the electric at the boundary [CODE]. A line with several consists that all draw
the same spare can exhaust the pool because an order with neither flag has no
wait state [CODE].

A mirrored schedule applies the entry's order on every visit, so a single diesel
order keeps the diesel on the return leg and never collects the electric
locomotive. At a through stop, a schedule that lists the stop twice with mirroring
off gives each direction its own entry [CODE]; at a terminal the entry is the same
visit in both directions, and a direction-specific order would be a model change.

If the pool has no diesel, `convoi_t::report_consist_order_failed` posts one
warning and the consist continues unchanged. The departure route search then
refuses a non-electrified tile for the electric locomotive
(`rail_vehicle_t::check_next_tile_internal`), so the train stops in
`convoi_t::NO_ROUTE` [CODE].

Mental state: which traction is at each end, that the pool holds the other
traction, and that the return direction needs its own order.

### 3. Lorry trailer exchange

The tractor unit is powered, so a plain uncouple with a tractor-only order
passes the power check. The destination detach works: tick "Divide at this stop"
with no target and author a one-slot order [CODE]. That entry costs about 10 to
12 interactions.

The first-stop swap uses a Replace Flag slot. Without the flag the arriving
trailer satisfies the slot and is kept; with the flag the matcher takes another
trailer of the type from the pool. A trailer has no consumable traction mode, so
`vehicle_t::needs_replenishment()` is false and the replenishment preference has
no effect; the flag alone selects a different vehicle [CODE].

The two-entry workaround is skipped by the `first_run` rule under operation 1;
the Replace Flag removes the need for it [CODE].

The detached trailer at the destination becomes Loose Stock. Its default
Recipient is the tractor unit's own consist, because the tractor has no line;
another tractor can collect it only after the Recipient is changed to "Any line
or consist" or to a named line or consist [CODE].

Cost: the model supports the destination detach and the loaded-trailer swap with
a Replace Flag slot. The player sets the flag with the "Replace the vehicle
here" checkbox on the slot card; the control is described under
[Replace flag](authoring-usability-design.md#replace-flag).
Mental state: which trailer is at which stop, and which Recipient each left
trailer carries.

### 4. Through coach from an express to a local

Two authoring patterns exist [CODE].

**Paired Exchange.** The express's stop entry carries "Divide at this stop" and
names the local's line or consist; the local's entry carries "Couple at this
stop" and names the express. Each entry's order is its own final formation. Both
entries must be at the same stop and use the same way type; the receiver waits in
`convoi_t::AWAITING_RECOMBINATION` without a timeout, while the target divides
immediately when the receiver is absent. Authoring both schedules costs about 30
to 34 interactions and requires the two services to meet.

**Asynchronous release and collection.** The express marks "Divide at this stop"
with no target and its order omits the Through Coach; its "Leftover vehicles"
setting names the local's line as the Recipient. The local's order adds the coach
type from "Vehicle picker" and has no `couple` flag, so it draws the coach from the
Laid-Over Pool when it next calls. This pattern needs no meeting and costs about
21 to 25 interactions. The local must have a free slot in its order that the
coach can fill, and the coach must be in the pool with a permissive Recipient.

The second pattern is the robust one, and the interface presents it as a side
effect of the "Leftover vehicles" control rather than as a way to attach a coach
to another service. Mental state: both formations, the coach type, the local's
free slot, and the coach's Recipient.

## Findings

### Discoverability

- The stop row carries no marker for an order, a `couple` flag or an `uncouple`
  flag. `gui_schedule_entry_t::update_label` sets the row's `couple_order`
  component from the trigger bitfields `condition_bitfield_receiver` and
  `condition_bitfield_broadcaster`, so those numbers are triggers. A player
  cannot see from the stop list which stops re-form, take or give vehicles [CODE].
- The slot row has no front or rear marker. The order runs from the front of the
  train to the rear in the direction of travel; on a consist that is running
  reversed, that is the reverse of the on-screen formation. A player editing a
  reversed formation can take the left-hand end for the front [CODE].
- The feature is three levels deep: schedule window, "Consist re-formation" tab,
  "Modify consist at this stop". A player who never opens the second tab does not
  meet the feature. The tab label names the mechanism, not a task such as
  changing locomotives or leaving carriages [CODE].
- The stop's Loose Stock is not visible in the order window. The "Consist copier"
  list defaults to "This line only" when the order window is opened at a halt
  (`bt_filter_line_convoy.pressed = halt.is_bound()`), and the filter panel is
  collapsed behind "Consist filter options"
  (`cont_convoy_filter.set_visible(false)`). The consist that
  `convoi_t::commit_recombined_consist` creates for displaced vehicles has an
  empty schedule and is not in `haltestelle_t::registered_convoys`, because
  `convoi_t::register_stops` registers the stops of a schedule, so the "Narrow
  down to consists that use this stop" filter would not list it either.
  The Laid-Over Pool (`haltestelle_t::get_laid_over()`) also holds scheduled
  consists in `convoi_t::LAYOVER`, which keep their line and schedule [CODE].
- The order check does not say that the vehicle already in a position satisfies
  the slot and will be kept, or that a Replace Flag slot will take a different
  vehicle. A consist-bound schedule knows its consist, so it could compare the
  order with that formation; a line-bound schedule could compare it with a
  selected consist [CODE].

### Effort

- An order is a complete end state of specific types: a one-vehicle change
  reproduces the whole formation. There is no "keep the rest" action or
  before-and-after preview [CODE].
- The list is one card per position and scrolls horizontally [CODE].
- Closing the order window does not apply the order to the line or consist; the
  schedule window's close does. The "(*)" marker beside the Modify consist button
  is the only indication that the working copy holds an order [CODE].
- The order window keeps its old entry when the schedule window selects another
  stop; the stop name in the order window is the only cue [CODE].

### Runtime feedback

- An order with neither flag that cannot be completed posts one warning
  (`convoi_t::report_consist_order_failed`) naming the consist and stop but not
  the position or the missing vehicle type, and the consist continues unchanged
  [CODE].
- A consist in `convoi_t::AWAITING_RECOMBINATION` shows no alert in the consist
  list row (`gui_convoiinfo_t::update_label`), unlike
  `convoi_t::AWAITING_TRIGGER`. The information window
  (`convoi_info_t::update_labels`) shows the caution text "Waiting for a coupling
  partner." without naming the target. In the consist lists, a jammed auxiliary
  service therefore looks like an ordinary stopped train [CODE].
- Loose Stock cannot be retrieved from a stop. `gui_halt_loose_vehicles_t` lets
  the player change Recipients only; `haltestelle_t::evacuate_loose_vehicles`
  runs only when the stop is destroyed. A trailer left at a stop stays there
  until a service collects it or the stop is deleted [CODE].

### Maintenance

- Specific-type orders break when the fleet is replaced or upgraded, because the
  order names the old type; the Replace system does not sweep consist orders
  (see [remote implications](remote-implications.md#player-cognitive-overhead),
  C2). The order check treats a named vehicle as available, so it does not report
  the stale type [CODE].
- Editing or deleting a target entry silently converts an uncouple entry that names a target into a
  plain uncouple or leaves the source waiting. The referring marker
  (`gui_schedule_entry_t::set_referring`) is built when the editor opens and does
  not guard the edit (C1) [CODE].
- A lineless consist's released vehicles default to a Recipient of that same
  consist, so a pool shared between several lineless stagecoaches or lorries
  needs an explicit "Any line or consist" or named line or consist setting
  [CODE].

The proposals that follow from these findings are in [authoring usability proposals](authoring-usability-design.md).

