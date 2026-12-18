---
status: draft
verified: ex-15 @ 094214846b plus working tree (2026-12-18, consist-order UI redesign: wrapped four-column card grid with a two-row vertical pane, active-tab window sizing, depot-style vehicle picker and insertion-mode buttons, traction choice-row table, depot-style traction type picker with a replacement count, and the rule picker's bound table, traction buttons and matching grid); ex-15 @ 646073946f plus working tree (2026-12-17, traction change shortcut, replacement pickers, spare vehicle selection window and consist terminology); ex-15 @ bf012e7db4 plus working tree (2026-12-13, Replace Flag implemented and rotation tested); Replace Flag player control @ working tree (2026-12-14); operation bar, Loose stock tab, stop-row marker and Loose Stock replenishment @ working tree (2026-12-14)
---
# Consist recombination: authoring usability proposals

**Covers:** the files listed in [authoring usability](authoring-usability.md).

Parent: [authoring usability](authoring-usability.md). Runtime and terms:
[consist recombination](../../consist-recombination.md). GUI conventions:
[gui](../../gui.md). Feature status: [schedule and consists](../schedule-and-consists.md).

The operation bar, two-pane order window, slot selection, Loose stock tab,
stop-row R/C/D marker, Replace no-candidate warning, traction change shortcut,
replacement pickers, `traction_spares_frame_t` and
`convoi_t::AWAITING_RECOMBINATION` alert are implemented. Loose Stock replenishes at a halt with a matching facility.
The counterpart-entry button, "Expand return stops", explicit "Keep the rest"
action and maintenance helpers remain. `[PROPOSED]` marks a design that this
document proposes; `[OPEN]` marks a design question.

## Design proposals

### Operation marker on the stop row

Implemented as a letter badge rather than the glyphs first proposed:
`gui_schedule_entry_t::set_reformation_marker` shows "R" for an order with
neither flag, "C" for a couple flag and "D" for an uncouple flag, and a tooltip
with the slot count, the Replace count and the target name. The trigger numbers
remain in the row's `couple_order` component, which draws a down triangle for
`condition_bitfield_receiver` and an up triangle for
`condition_bitfield_broadcaster`; the letter badge is distinct. The order window
also states "Front of consist -> rear" above the slot cards. A target line plate is
not implemented [CODE].

### Loose stock panel in the order window

Implemented as the "Loose stock" tab in `consist_order_frame_t`. It lists every
vehicle in `haltestelle_t::get_laid_over()`, including scheduled consists in
`convoi_t::LAYOVER`, and shows the vehicle type (with the owner as a tooltip),
load, readiness and Recipient. Readiness is "Ready", "Replenishing (time left)"
when `haltestelle_t::get_loose_vehicle_replenishment_remaining` is positive, or
"Needs replenishment (km left)" when the stop cannot replenish the type. "Use
type" adds the type as an alternative to the selected position, or adds a
position when none is selected; the order stores types, not individual vehicles.
The rows rebuild from a signature that includes the readiness, so the tab
changes when a vehicle becomes fresh [CODE].

### Arriving and final formation preview

Implemented as the Arriving formation strip (`gui_arriving_formation_t`) and the
Departure preview (`consist_order_frame_t::update_departure_preview`) in
`gui/consist_order_gui.cc`. The Arriving formation strip shows the formation of
the representative consist and labels it as representative for a line-bound
schedule. The Departure preview compares the order with that formation position
by position and marks each position as kept, exchanged, replaced or added, with
the first matching candidate and the alternating-slot explanation in its
tooltips and text. This makes visible the rule that
`convoi_t::match_consist_order` tries the vehicle already in the position first:
a same-type slot that the Arriving Formation already satisfies is kept [CODE].

### Author operations, store end states

Implemented in the order window: "Copy existing" copies the representative consist's
formation, and "Replace", "Attach", "Detach" and "Clear" apply to the selected position;
each slot card has a "Select" button. The operations compile into the existing
end-state list. An operation on an empty order fills first, so untouched
positions keep the representative types and `schedule_t::parse_orders` keeps its
category information. A separate "Keep the rest" button is not implemented; the
Departure preview shows the resulting formation [CODE].

Compiling an operation from a representative formation is safe for a
consist-bound schedule. For a line-bound schedule whose consists have different
formations, "Keep the rest" compiled from one consist can name types that another
consist does not have. Restricting the operation bar to consist-bound schedules,
compiling "Keep the rest" to rule-based alternatives, and storing an order per
consist are the alternatives [OPEN].

The operations map onto the runtime's existing commit vocabulary: add, remove,
substitute and keep. They cover strengthening a consist, leaving a Through Coach,
collecting a wagon, a horse or trailer rotation and a traction change without a
second saved representation of the formation [PROPOSED].

### Traction change shortcut and spare staging

Implemented as `change_traction_frame_t` (`gui/consist_order_gui.cc`), opened by the
"Change locomotive here..." or "Change horses here..." button in `consist_order_frame_t`. The
button is enabled when the representative consist has powered zero-capacity traction units
followed by an unpowered payload vehicle, and its horse label appears when the powered traction is
all bio. The window shows the replaced vehicles above a table of three fixed-height choice rows
(`traction_choice_row_t`), one for Same type, Different type... and Flexible.... Each row holds a
fixed-size preview, the choice button, a separate "Recommended" label and the wrapped
explanation, so a choice, type or rule changes only the preview graphics and the window keeps its
size. The recommended row is highlighted, and its label states the recommendation. Different
type... opens `traction_type_picker_t`; Flexible... opens
`traction_rule_picker_t`.

`traction_type_picker_t` is a depot-style picker: it hosts the depot window's vehicle list,
filters and hover specification in single-type mode (a click on a vehicle reports its type as the
chosen type instead of adding it to a composition) and offers only powered zero-capacity types
that can replace the analysed units. Its "Number of vehicles:" input sets how many vehicles of
the chosen type replace the analysed powered units, each built as one replacement chain with its
Compulsory Companions. `allocate_traction_copies` spreads the count over the analysed
`traction_change_group_t`s in proportion to their `max(1, powered_units)` and builds one chain
per powered unit when the count is zero or equal to that total.

`traction_rule_picker_t` presents the six bounds as one three-column table headed "Constraint",
"Minimum" and "Maximum", with a tick box per row. The traction type is chosen with one mutually
exclusive button per type plus "Any"; each button draws the theme's fuel symbol where one exists
and the translated type name otherwise. The matching types appear as pictures, with the full
specification of the type under the mouse. The rule always requires a powered zero-capacity
vehicle, and its built order adds optional companion slots for Compulsory Companions.

A mirrored schedule with Different type puts the new and original type in the same replaced slot
only when one chain replaces one powered unit; a larger count makes the chains separate positions.
Commit applies the order and opens `traction_spare_prompt_t` when fewer suitable spare chains wait
at the stop than `needed_units` (the chosen count, or one per powered unit when none is chosen,
times the line's consist count); its "Set up spare vehicles..." button opens
`traction_spares_frame_t`. That window lists suitable stored consists and loose vehicles in
connected owned depots, opens a depot window beside itself, and sends one special consist per
depot with `depot_t::call_depot_tool('T', ...)`. The special consist carries a one-entry schedule
with `schedule_entry_t::lay_over | schedule_entry_t::disassemble`; on arrival
`convoi_t::disassemble_at_stop` splits it into individual laid-over vehicles. The detailed
behaviour is in [authoring usability](authoring-usability.md#traction-change-shortcut-and-spare-staging)
[CODE].

### Replace flag

`consist_order_element_t::replace` is implemented: the slot does not keep the
vehicle already in its position. `convoi_t::match_consist_order`,
`optional_consist_matcher_t` and `paired_exchange_solver_t` omit that vehicle
from the slot's candidates; `paired_exchange_solver_t::build_candidates` excludes
it from the alternative's candidate list. Within each alternative, the matchers
try the candidates for which `vehicle_t::needs_replenishment()` is false before
the candidates for which it is true; the alternative order remains the first
criterion. The flag is the part of a rotation that an end-state
list cannot express: with the same type in the slot, the list is identical before
and after the swap, so the instruction is stored separately. It is also the
reliable way to draw a locomotive from the pool when the arriving locomotive
happens to satisfy the slot.

The flag is saved from Extended save revision 42
(`consist_order_t::rdwr`), carried in the schedule string and exposed to scripts
as `consist_order_element_x.replace`. The player sets the flag with the
"Replace the vehicle here" checkbox on the slot card
(`gui_vehicle_description_element_t` in `gui/consist_order_gui.cc`). The
operation bar's "Replace" button also sets the flag.

### Visible wait and named failure

An order with no couple or uncouple flag but with a Replace Flag can fail because
the pool is empty. The current failure is a warning and a departure with the old
traction. The options are a wait in `convoi_t::AWAITING_RECOMBINATION` for a
matching pool vehicle, bounded by the existing maximum-wait field
(`schedule_entry_t::waiting_time_shift`), or a departure
refusal that names the missing type. The second is the smaller change; the first is closer to a real
spare-locomotive working. The list alert is implemented:
`gui_convoiinfo_t::update_label` gives `convoi_t::AWAITING_RECOMBINATION` the same
alert icon as `convoi_t::AWAITING_TRIGGER`, and
`convoi_info_t::update_labels` names the target line or consist. Whether a
Replace Flag slot should wait or refuse remains open [OPEN].

### Replenish Loose Stock at a halt

Implemented. A vehicle in the Laid-Over Pool at a halt with a matching
replenishment facility becomes fresh after its replenishment duration.
`convoi_t::hat_gehalten` calls
`haltestelle_t::refresh_loose_stock_replenishment` on the first visit, before
matching; the elapsed time is the saved `vehicle_t::get_loose_since()` and the
duration is `vehicle_t::get_replenishment_duration()`. A due vehicle is reset
with `vehicle_t::reset_replenishment`. No new saved field is used. The "Loose
stock" tab shows "Ready", "Replenishing (time left)" or "Needs replenishment
(km left)" from the same predicate [CODE].

### Maintenance actions

- Add "Return to depot" and "Sell" actions to `gui_halt_loose_vehicles_t`. A
  single-vehicle action cannot reuse `haltestelle_t::evacuate_loose_vehicles`
  unchanged: that function moves every loose vehicle at the stop, discards each
  vehicle's cargo (`vehicle_t::discard_cargo()`) and charges the owner the
  teleport running cost. The action must decide whether the selected vehicle's
  through load is kept, unloaded at the stop or discarded, and how the movement
  is charged [PROPOSED].
- Add an order-check warning when no consist on the edited line has a named
  vehicle type, and when the counterpart entry of a couple or uncouple has no
  order [PROPOSED].
- Warn when a schedule edit removes or changes an entry that another live
  schedule names as a couple or uncouple target, reusing
  `schedule_gui_t::collect_referring_schedules` [PROPOSED].
- Add task recipes to `simutrans/text/en/consist_recombination.txt`: change
  traction at an electrification boundary, rotate spare horses or locomotives,
  leave and collect a Through Coach, and drop and collect a trailer [PROPOSED].

### Direction-specific change on a mirrored schedule

A mirrored entry applies its order on both visits. The cheap authoring route is a
schedule-editor action that expands the mirrored schedule into an explicit
out-and-back list with distinct entries and copies the orders, so each direction
gets its own change point. A per-order direction flag stored with the entry would
be a model change. Expanding the mirrored schedule needs no new saved field; it
creates ordinary schedule entries. A per-order direction flag changes the order
key and the schedule string [OPEN].

## Recommended order

The operation bar, two-pane order window, slot selection, Loose stock tab,
stop-row R/C/D marker, Replace no-candidate warning, AWAITING_RECOMBINATION
alert, Loose Stock replenishment, traction change shortcut, replacement pickers
and `traction_spares_frame_t` are implemented. The remaining work is:

1. The counterpart-entry button and the "Expand return stops" action. These
   shorten the paired-exchange and mirrored-schedule flows; the existing
   couple/uncouple selectors and two-alternative Replace slot already author
   those operations.
2. The arriving/final formation preview and an explicit "Keep the rest" action.
3. The runtime failure message that names the unfilled position and type, the
   maintenance checks and the help recipes.

## Open questions

- Should a Replace Flag slot wait for a matching pool vehicle, or refuse the
  departure and name the missing type?
- Should the Replace no-candidate warning also count the counterpart consist's
  vehicles for a couple or uncouple entry? The current warning counts the
  representative consist and the stop's pool, not a paired partner.
- Does a Replace Flag refer to the authored slot index or to the final physical
  position when an earlier optional slot is omitted?
  `convoi_t::match_consist_order` and `optional_consist_matcher_t` compare the
  vehicle already in the position at the authored index.
- Should "Keep the rest" expand to the representative specific types (precise for
  the path explorer; see [yh-path-explorer](../yh-path-explorer.md)) or to wildcard
  alternatives (flexible but empty of category information for
  `schedule_t::parse_orders`)?
- Does a direction-specific order belong in the order key, or is expanding the
  mirrored schedule the intended authoring route?
- The vehicle picker lists another player's vehicle types only when both players
  grant access, while the assembly rule requires only the owner of the leading
  powered vehicle to grant access to the other owners. Is the mutual-access gate
  on the picker the intended authoring rule for a Through Coach in a multiplayer
  game?
