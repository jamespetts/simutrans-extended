---
status: draft
verified: ex-15 @ d5d850173d (2026-12-18, consist-order representative selector, vehicle-picker insertion labels, choice-row recommendation layout and wizard button order)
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
- **Representative Consist.** The consist whose current formation the order window uses for
  "Copy existing" and for the Replace no-candidate warning. A consist-bound schedule uses its own
  consist; a line-bound schedule uses the consist chosen with the "Select consist..." button
  under the "Arriving formation (representative):" heading, or the line's first consist when
  that choice is absent or no longer runs on the line, or no consist when the line has none.
- **Powered Traction Unit.** A vehicle whose descriptor has `get_power() > 0` and
  `get_total_capacity() == 0`: a locomotive or a horse in a horse team.
- **Compulsory Companion.** A vehicle returned alongside a Powered Traction Unit by
  `get_compulsory_coupling_chain`, such as a locomotive's tender.
- **Traction Change Shortcut.** The `change_traction_frame_t` window opened from
  `consist_order_frame_t` by the "Change locomotive here..." or "Change horses here..." button.

## The authoring path

A stop entry has two tabs in `schedule_gui_t`: "Details" (`entry_setting_1`) and
"Consist re-formation" (`entry_setting_2`). The second holds "Modify consist at
this stop" (`bt_consist_order`), the lay-over, ignore-choose and trigger
controls, the couple controls (`bt_couple`, target mode and selector, target-entry
picker, reversed flag) and the divide controls (`bt_uncouple`). A depot entry has
a "Departure consist" tab (`cont_depot_order`); a waypoint has only "Details"
[CODE].

"Modify consist at this stop" opens `consist_order_frame_t`
(`gui/consist_order_gui.cc`), a singleton window with two panes. The left pane
holds the operation bar, the "Arriving formation" heading with its representative
selector, the arriving formation strip, the order and the order check; the right
pane holds the tabs "Loose stock", "Consist copier" and "Vehicle picker" and the
"Leftover vehicles" Recipient controls. The Recipient controls are the mutually exclusive
buttons "Same line or consist" and "Any line or consist", and the button
"Choose line or consist..."; the Choose button opens the shared
`fleet_picker_frame_t` window with `leftover_recipient_picker_model_t`, which
lists the lines and consists of the schedule's way type registered at the edited
stop. The chosen line or consist is shown beside the Choose button [CODE]. The
operation bar has "Copy existing", "Replace", "Attach", "Detach" and "Clear". Each slot card
is compact by default: it shows the position number, the vehicle images, a translated caption
under each specific-vehicle alternative, one full-word status label per active setting ("Replace",
"Optional", "Loaded only" or "Empty only") and a "Details" button that reveals the full controls
for that position ("Any vehicle may occupy this slot", "This slot may be omitted", "Replace the
vehicle here", the "Required load state" selector and the rule-alternative rows,
`gui_vehicle_description_element_t`). The shifter row above each card holds "<", "X", ">" and
"Select" (`gui_consist_order_shifter_t`); a click on the card background also selects the
position [CODE].

The cards wrap four per row (`ORDER_CARDS_PER_ROW`) and the order pane shows at most two card
rows (`ORDER_VISIBLE_ROWS`) before it scrolls vertically, so a long consist keeps the window
width. The window's minimum follows the active tab: `order_tab_panel_t` reports the active
page's minimum size plus the tab header, so the window opens at the size the visible page needs
and grows when a newly selected tab needs more room [CODE].

The heading above the operation bar introduces the Representative Consist, and the strip below
the operation bar shows that consist's current formation. A consist-bound schedule heads the strip
"Arriving formation: <name>" and shows no selector. A line-bound schedule heads it "Arriving
formation (representative):" and places a stacked `fleet_selector_t` beneath the heading: the
chosen consist's front-vehicle image above its name above a "Select consist..." button. The
button opens `fleet_picker_frame_t` with `representative_consist_picker_model_t`, which lists
the line's consists in the columns Consist, Line, Vehicles and Home depot.
`consist_order_frame_t::update_representative()` validates the stored choice against the line on
every call, falls back to the line's first consist, and writes the heading and selector when the
binding or the chosen consist changes [CODE].

"Copy existing" replaces the order with the current formation of the representative
consist and selects its first position. "Replace" toggles
`consist_order_element_t::replace` on the selected position. "Attach" adds the
vehicle selected in the "Vehicle picker" at the selected position, or appends a
position when none is selected. "Detach" removes the selected position from the
order; the displaced vehicle follows the "Leftover vehicles" setting. The
"Loose stock" tab (`update_loose_stock`) lists the vehicles in
`haltestelle_t::get_laid_over()` with their load, readiness and Recipient; "Use
type" adds the vehicle type to the selected position [CODE].

The order row states "Front of consist -> rear" above the slot cards, and the
schedule stop row shows an R/C/D badge (`gui_schedule_entry_t::set_reformation_marker`)
with a tooltip for the slot count, Replace count and target. The trigger numbers
remain in the row's `couple_order` component [CODE].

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

The list runs from the front of the consist to the rear in the direction of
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

## Traction change shortcut and spare staging

`consist_order_frame_t::update_change_traction_button` enables the "Change locomotive here..."
button (`bt_change_traction`) when the representative consist has at least one group of Powered
Traction Units and Compulsory Companions returned by `get_compulsory_coupling_chain`, followed by at
least one unpowered vehicle with `get_total_capacity() > 0`. When every powered descriptor in those
groups has only the `vehicle_desc_t::bio` traction type bit, the button reads "Change horses here...";
otherwise it reads "Change locomotive here...". The button is below the Arriving formation strip in
the left pane [CODE].

The button opens `change_traction_frame_t` (`magic_change_traction`). Its top strip shows the
vehicles that will be replaced. The frame title is "Change locomotive here" or "Change horses
here"; the opening button keeps the trailing ellipsis. Below the strip, each choice is one
fixed-height row of a choice table, a `traction_choice_row_t` holding a fixed-size preview
`gui_traction_strip_t`, the choice button with the "Recommended" label centred directly beneath
it, and the wrapped explanation. The button column is as wide as the widest of the three choice
buttons and the translated "Recommended" label. The rows alternate the
`SYSCOL_LIST_BACKGROUND_EVEN` and `SYSCOL_LIST_BACKGROUND_ODD` colours, a `SYSCOL_SHADOW` line
separates them, a recommended row uses `SYSCOL_TD_BACKGROUND_HIGHLIGHT` and the selected row an
accent border in `SYSCOL_TEXT_STRONG`. Every cell keeps its size and the label's line is
reserved on every row, so a choice, type or rule changes only the preview graphics and the row
heights and window size stay as they are. A recommendation appears as the row's "Recommended"
label; the choice button's tooltip states the reason. Cancel sits at the bottom left and Commit
at the bottom right.
<br>- "Same type" keeps the original types and sets `consist_order_element_t::replace` on the
replaced slots. It is recommended when the edited entry is a range stop for the
representative consist (`traction_entry_is_range_stop`), the stop is a replenishment point, and a
powered descriptor in a replaced group has `get_range() > 0` and
`get_replenishment_seconds() > 900`.
<br>- "Different type..." opens `traction_type_picker_t` (`magic_traction_type_picker`). The
picker hosts the depot window's `gui_convoy_assembler_t` in single-type mode (a click on a vehicle
reports its type as the chosen type instead of adding it to a composition), so the player
chooses from the depot's vehicle images, tabs, filters and hover specification pane. Its list
holds only powered vehicle types with `get_total_capacity() == 0` that satisfy
`traction_order_valid` with one replacement chain per analysed Powered Traction Unit. A
replacement chain is the chosen type together with its Compulsory Companions, in
`get_compulsory_coupling_chain` front-to-rear order. A "Number of vehicles:" input (`num_count`)
sets how many vehicles of the chosen type replace the analysed powered units; it starts at
`max(1, analysis.powered_units)`, and its upper limit is the larger of that starting value and
`max(8, min(99, default * 4))`. "Choose" is disabled with a message while the chosen type and
number fail `traction_order_valid`;
`change_traction_frame_t::set_chosen_type` stores them as `chosen_type` and `chosen_count`, and
`traction_replacement_spec_t::target_count` carries the count to the order builder, where zero
means one chain per powered unit. `allocate_traction_copies` distributes the count over the
analysed `traction_change_group_t`s in proportion to each group's `max(1, powered_units)`, using
the largest remainder for the integer split; a group that receives no copy loses its position,
and a count of zero or of all analysed powered units gives one chain per powered unit.
`build_traction_order` and `build_replacement_preview` both use that distribution.
This choice is recommended when `traction_entry_is_electrification_boundary` is true on a
rail way type: every leg from schedule entry 0 to the edited entry has the same route electrification
state and the next leg has the opposite state.
<br>- "Flexible..." opens `traction_rule_picker_t` (`magic_traction_rule_picker`). Its bounds
form one three-column table headed "Constraint", "Minimum" and "Maximum" with the rows power,
tractive effort, top speed, range, weight and axle load; each row's tick box enables its two
`rule_bound_numberinput_t` inputs. The traction type is chosen with one mutually exclusive state
button per type plus "Any" (`engine_selection`, -1 for any); each button draws the theme's fuel
symbol where one exists and the translated type name otherwise. The rule always requires a
powered vehicle with no payload capacity. The picker shows the matching types as pictures in
`gui_vehicle_type_grid_t`, with the full specification of the type under the mouse below them,
and enables OK only while no minimum exceeds its maximum and at least one type matches. The
preview row uses `gui_traction_strip_t` with `TRANSPARENT50_FLAG` to show one matching example in
half transparency. The built order has a rule-based traction slot and `companion_slots` optional
rule-based slots for Compulsory Companions, so a companion fills a slot when the matched type
needs one and the slot is omitted otherwise. This choice is recommended when the line-bound
schedule's consists have different traction types (`traction_stop_has_varied_line_consists`), or
when the stop's laid-over pool has at least two compatible powered types and no single type
supplies all `analysis.powered_units` units.

On a mirrored schedule, a Different type replacement that gives one replacement chain to one
analysed Powered Traction Unit puts the new type and the original type as alternatives in the
replaced slot, so the order works in both directions; a larger count builds the chains as
separate positions. Commit (`change_traction_frame_t::do_commit`) builds the end-state order with
`build_traction_order`, keeps every non-replaced slot, copies the previous order's `available_to`
recipient setting, calls `consist_order_frame_t::apply_traction_order` and selects the replaced
positions. Cancel closes the window without changing the order. The order reaches the schedule
when the order window and schedule window close, as with an order edited directly [CODE].

Commit then calls `traction_count_stop_units` to compare the complete suitable spare replacement
chains waiting in `haltestelle_t::get_laid_over()` with `needed_units`, which is
`target_count * line_consist_count` for a Different type choice with a non-zero count and
`max(1, analysis.powered_units) * line_consist_count` otherwise, where `line_consist_count` is
`simline_t::count_convoys()` for a line-bound schedule and 1 otherwise. If fewer are waiting,
`traction_spare_prompt_t`
(`magic_traction_spare_prompt`) offers "Set up spare vehicles..." when
`haltestelle_t::can_lay_over()` is true. That button opens `traction_spares_frame_t`
(`magic_traction_spares`). `traction_spares_frame_t` lists owned depots of the schedule's way type
that have a route to the destination stop (`traction_route_exists_for_vehicle`), suitable stored
consists made only of matching zero-capacity traction and companions, and loose vehicles grouped
with `get_compulsory_coupling_chain`. "Open depot" opens `depot_frame_t` beside the window; "Select"
toggles each unit; "Send" calls `depot_t::call_depot_tool('T', ...)` for each depot with selected
units, so each depot sends one special consist in a front-to-rear order that passes the coupling
check. `tool_change_depot_t::init()` case `'T'` requires that the destination
`haltestelle_t::can_lay_over()` is true and writes a one-entry schedule with
`schedule_entry_t::lay_over | schedule_entry_t::disassemble`. On arrival,
`convoi_t::disassemble_at_stop` splits the special consist into one laid-over convoy per vehicle
with the Any recipient setting and destroys the emptied convoy; the vehicles wait as loose stock
for the order [CODE].

Closing or retargeting `consist_order_frame_t` destroys `change_traction_frame_t`,
`traction_type_picker_t`, `traction_rule_picker_t`, `traction_spare_prompt_t` and
`traction_spares_frame_t`. These transient windows do not persist in the window restore block.

## The four operations

| Operation | Expressible | Limit |
| --- | --- | --- |
| 1. Swap tired horses for fresh horses of the same type | Yes, with a Replace Flag slot | The released horse replenishes while it waits only at a stop with a matching replenishment facility; the collecting consist also replenishes on departure |
| 2. Change electric to diesel traction and back | Yes, with a Replace slot naming the wanted locomotive type, or with a two-alternative Replace slot | A mirrored schedule applies the same order on both visits; a two-alternative slot alternates while the pool holds one spare, or use separate entries for each direction |
| 3. Swap one loaded trailer for another loaded trailer | Yes, with Replace or a different trailer type | The detached trailer's Recipient defaults to the releasing consist; change it to "Any line or consist" for a shared pool |
| 4. Move a Through Coach from an express to a local | Yes, with a Paired Exchange or asynchronous release and collection | A Paired Exchange needs both consists at the stop; the asynchronous pattern does not |

The player builds an order with the operation bar and the slot cards in
`consist_order_frame_t`: "Copy existing" copies the representative consist's formation,
"Replace" toggles the Replace Flag on the selected position, "Attach" adds the
picker selection and "Detach" removes the selected position. "Use type" in the
"Loose stock" tab adds a vehicle type from the stop's Laid-Over Pool. The
Replace Flag is also available through the script API
(`consist_order_element_x.replace`).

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

Loose Stock at a halt replenishes while it waits when the halt has a matching
replenishment facility. `convoi_t::hat_gehalten` calls
`haltestelle_t::refresh_loose_stock_replenishment` on the first visit to the
stop, before the order is matched. A loose vehicle whose saved
`vehicle_t::get_loose_since()` is at least its
`vehicle_t::get_replenishment_duration()` old, at a stop for which
`haltestelle_t::can_replenish` is true, has its range counters reset; no new
saved field is used. The matchers then see a fully replenished candidate and the
Replace Flag prefers it. In normal maintenance mode `convoi_t::laden` also
replenishes the collecting consist after the recombination; in simplified
maintenance mode (defined in
[range stops and replenishment](../range-stops-replenishment.md))
`convoi_t::hat_gehalten` calls `complete_replenishment` before the recombination
[CODE].

Cost: the player fills the order from the arriving formation with "Copy existing",
selects the horse position and presses Replace, or presses "Change horses here..." and commits
the Same type choice. The released horse becomes fresh after its
replenishment duration if the stop replenishes its transport type; the next
order then prefers it. The expanded slot card also carries the "Replace the vehicle here"
checkbox.

### 2. Electric and diesel locomotive change

The operation works at one change point in one direction. The order's locomotive
slot names the diesel type or a diesel rule; the arriving electric locomotive
does not satisfy the slot, so `convoi_t::match_consist_order` takes the diesel
from the Laid-Over Pool. The electric locomotive is displaced into the pool as
Loose Stock with the Recipient from the order [CODE].

Authoring: press "Change locomotive here..." and use "Different type..." and
Commit, or open the schedule, select the stop, open "Consist re-formation",
press "Modify consist at this stop", press "Copy existing", select the locomotive
position, press Replace, and add the wanted locomotive type as a second
alternative in the "Vehicle picker" ("Add another type for position"). The slot then
lists both traction types with the Replace Flag; the arriving type is excluded and the
other type is taken from the pool.

The spare locomotive must already be at the stop. A prior order can seed it; a
realistic first run attaches the diesel to the electric-hauled consist and drops
the electric at the boundary [CODE]. The shortcut's spare prompt helps stage the
spare from a connected depot. A line with several consists that all draw
the same spare can exhaust the pool because an order with neither flag has no
wait state [CODE].

A mirrored schedule applies the entry's order on every visit. A two-alternative
Replace slot alternates the two traction types while the pool holds one spare of
each; if both types stand in the pool, the first alternative is chosen, so the
pool must not hold a second locomotive of the first type. A schedule that lists
the stop twice with mirroring off gives each direction its own entry and its own
order. The "Expand return stops" action proposed in the
[design](authoring-usability-design.md#pair-integrity-and-mirrored-schedules) is
not implemented [CODE].

If the pool has no diesel, `convoi_t::report_consist_order_failed` posts one
warning and the consist continues unchanged. The departure route search then
refuses a non-electrified tile for the electric locomotive
(`rail_vehicle_t::check_next_tile_internal`), so the consist stops in
`convoi_t::NO_ROUTE` [CODE].

Mental state: which traction is at each end, that the pool holds the other
traction, and that the return direction needs its own order.

### 3. Lorry trailer exchange

The tractor unit is powered, so a plain order that omits the trailer passes the
power check. The destination detach works: press "Copy existing", select the trailer
position and press Detach; the order becomes the tractor alone. The entry does not
need the "Divide at this stop" flag.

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

Cost: the model supports the destination detach and the loaded-trailer swap. The
player fills the order, selects the trailer and presses Replace for a same-type
swap, or Detach and Attach for a different trailer type; at the destination the
player selects the trailer and presses Detach. The "Leftover vehicles" block sets
the Recipient. The "Loose stock" tab shows the pool and the Recipient before the
order runs.
Mental state: which trailer is at which stop, and which Recipient each left
trailer carries.

### 4. Through coach from an express to a local

Two authoring patterns exist [CODE].

**Paired Exchange.** The express's stop entry carries "Divide at this stop" and
names the local's line or consist; the local's entry carries "Couple at this
stop" and names the express. Each entry's order is its own final formation. Both
entries must be at the same stop and use the same way type; the receiver waits in
`convoi_t::AWAITING_RECOMBINATION` without a timeout, while the target divides
immediately when the receiver is absent. The order window's Detach and Attach
controls make each side's formation one "Copy existing" plus a Detach or Attach; the
schedule editor's "Consist re-formation" tab still establishes the reciprocal
couple/uncouple targets. The counterpart-entry button proposed in the
[design](authoring-usability-design.md#pair-integrity-and-mirrored-schedules) is
not implemented. The two services must meet.

**Asynchronous release and collection.** The express marks "Divide at this stop"
with no target and its order omits the Through Coach; its "Leftover vehicles"
setting names the local's line as the Recipient. The local's order adds the coach
type from "Vehicle picker" and has no `couple` flag, so it draws the coach from the
Laid-Over Pool when it next calls. This pattern needs no meeting. The "Loose
stock" tab shows the coach type and its Recipient, and "Use type" adds it to the
local's order. The local must have a free slot in its order that the coach can
fill, and the coach must be in the pool with a permissive Recipient.

The second pattern is the robust one, and the interface presents it as a side
effect of the "Leftover vehicles" control rather than as a way to attach a coach
to another service. Mental state: both formations, the coach type, the local's
free slot, and the coach's Recipient.

## Findings

### Discoverability

- Most operations are three levels deep: schedule window, "Consist re-formation" tab,
  "Modify consist at this stop". A player who never opens the second tab does not
  meet those controls. The "Change locomotive here..." or "Change horses here..."
  button in the Modify consist window provides the traction-change path directly for
  an eligible consist [CODE].
- The "Consist copier" still defaults to "This line only" at a halt
  (`bt_filter_line_convoy.pressed = halt.is_bound()`), and its filter panel is
  collapsed behind "Consist filter options"
  (`cont_convoy_filter.set_visible(false)`). The consist that
  `convoi_t::commit_recombined_consist` creates for displaced vehicles has an
  empty schedule and is not in `haltestelle_t::registered_convoys`, because
  `convoi_t::register_stops` registers the stops of a schedule, so the "Narrow
  down to consists that use this stop" filter would not list it either.
  The "Loose stock" tab lists the pool directly [CODE].
- The order check warns when a Replace slot has no other matching vehicle in the
  representative consist or the stop's pool, and the "Loose stock" tab shows the
  candidates it can draw on. The Arriving formation strip and Departure preview show
  the representative formation and whether each position is kept, exchanged, replaced
  or added [CODE].

### Effort

- An order is a complete end state of specific types. "Copy existing" copies the
  representative consist's whole formation; an operation on an empty order fills
  first, so positions the player does not edit keep the representative types.
  There is no separate "Keep the rest" action; the Departure preview shows the
  effect on the formation [CODE].
- The list holds one card per position, wrapped four cards per row; the order pane shows two
  card rows and scrolls vertically, and a horizontal bar appears only while a card is expanded
  [CODE].
- Closing the order window writes the order into the schedule window's working
  copy and refreshes the "(*)" marker beside "Modify consist"; the copy reaches
  the line or consist only when the schedule window closes [CODE].
- The order window keeps its old entry when the schedule window selects another
  stop; the stop name in the order window is the only cue [CODE].

### Runtime feedback

- An order with neither flag that cannot be completed posts one warning
  (`convoi_t::report_consist_order_failed`) naming the consist and stop but not
  the position or the missing vehicle type, and the consist continues unchanged
  [CODE].
- A consist in `convoi_t::AWAITING_RECOMBINATION` now shows the same alert icon
  in the consist list row (`gui_convoiinfo_t::update_label`) as
  `convoi_t::AWAITING_TRIGGER`, and the information window
  (`convoi_info_t::update_labels`) names the target line or consist. A named
  target that never arrives still waits without a timeout; the alert and the
  named target are the cue [CODE].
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

