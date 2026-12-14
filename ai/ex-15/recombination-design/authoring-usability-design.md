---
status: draft
verified: ex-15 @ bf012e7db4 plus working tree (2026-12-13, Replace Flag implemented and rotation tested); Replace Flag player control @ working tree (2026-12-14)
---
# Consist recombination: authoring usability proposals

**Covers:** the files listed in [authoring usability](authoring-usability.md).

Parent: [authoring usability](authoring-usability.md). Runtime and terms:
[consist recombination](../../consist-recombination.md). GUI conventions:
[gui](../../gui.md). Feature status: [schedule and consists](../schedule-and-consists.md).

The Replace Flag control is implemented. `[PROPOSED]` marks a design that this
document proposes; `[OPEN]` marks a design question.

## Design proposals

### Operation marker on the stop row

Replace or supplement the trigger-number use of the row's `couple_order`
component with an operation marker: a formation glyph for an order, a down arrow
for "Couple at this stop", an up arrow for "Divide at this stop" and a yard glyph
for an order with no couple or uncouple flag, followed by the partner's line plate
or colour. The tooltip lists the order's slots and the target. The trigger
numbers remain editable in the "Consist re-formation" tab (`cont_settings_2`).
The row's `couple_order` component already draws a down triangle for
`condition_bitfield_receiver` and an up triangle for
`condition_bitfield_broadcaster`, so the operation marker uses distinct glyphs or
shares the cell with the trigger display. A "Front" label at the left end of the
slot row states that the row runs from the front of the train to the rear. This
makes every change point visible without opening the editor [PROPOSED].

### Loose stock panel in the order window

Add a read-only panel listing `haltestelle_t::get_laid_over()`, limited to the
consists that hold Loose Stock (those with an empty schedule), because the list
also holds scheduled consists in `convoi_t::LAYOVER`. Show vehicle type, owner,
loaded or empty state, remaining range or "Replenishing", and the Recipient. The
owner, loaded or empty state and Recipient are the data rendered by
`gui_halt_loose_vehicles_t`; remaining range is additional. A button on each row
adds the type as a slot or fills the selected slot; the order stores vehicle
types, not individual vehicles. This shows whether a same-type replacement has a
vehicle to take [PROPOSED].

### Arriving and final formation preview

Add an "Arriving" strip beside the order: the formation of a selected consist on
the line, or the consist the schedule window is bound to, with the vehicles the
order displaces and acquires marked. The preview labels the Arriving Formation as
representative when the schedule belongs to a line with several consists. This
removes the mental bookkeeping and makes the rule visible that
`convoi_t::match_consist_order` tries the vehicle already in the position first:
a same-type slot that the Arriving Formation already satisfies shows no change
[PROPOSED].

### Author operations, store end states

Add an operation bar above the order: "Attach", "Detach", "Replace" and "Keep the
rest". The player applies an operation to a starting formation (the representative
Arriving Formation); the editor compiles the operation into the existing end-state
list. "Keep the rest" expands to the representative types of the remaining
positions, so the order check and `schedule_t::parse_orders` keep the type
information they use for routing. The only new stored datum is the Replace Flag;
attach, detach and keep are authoring actions that leave an ordinary end-state
list [PROPOSED].

Compiling an operation from a representative formation is safe for a
consist-bound schedule. For a line-bound schedule whose consists have different
formations, "Keep the rest" compiled from one consist can name types that another
consist does not have. Restricting the operation bar to consist-bound schedules,
compiling "Keep the rest" to rule-based alternatives, and storing an order per
consist are the alternatives [OPEN].

The operations map onto the runtime's existing commit vocabulary: add, remove,
substitute and keep. They cover strengthening a train, leaving a Through Coach,
collecting a wagon, a horse or trailer rotation and a traction change without a
second saved representation of the formation [PROPOSED].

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
(`gui_vehicle_description_element_t` in `gui/consist_order_gui.cc`). The proposed
[operation bar](#author-operations-store-end-states) would also set the flag.

### Visible wait and named failure

An order with no couple or uncouple flag but with a Replace Flag can fail because
the pool is empty. The current failure is a warning and a departure with the old
traction. The options are a wait in `convoi_t::AWAITING_RECOMBINATION` for a
matching pool vehicle, bounded by the existing maximum-wait field
(`schedule_entry_t::waiting_time_shift`), or a departure
refusal that names the missing type. The second is the smaller change; the first is closer to a real
spare-locomotive working. Either way, `convoi_t::AWAITING_RECOMBINATION` should
get the alert icon that `convoi_t::AWAITING_TRIGGER` has in
`gui_convoiinfo_t::update_label`, and the consist information window
(`convoi_info_t::update_labels`) should name the target [OPEN].

### Replenish Loose Stock at a halt

Replenishment points (a halt with a replenishment facility or a depot; see
[range stops and replenishment](../range-stops-replenishment.md)) should restore
the range of Loose Stock, matching the rule for a vehicle stored in a depot. The
options are an immediate reset when a vehicle becomes loose at a replenishment
point (the simplified maintenance rule) or a completion time stored per vehicle
and checked before the vehicle is offered to a collecting order, as
`vehicle_t::depot_release_time` does for a vehicle stored in a depot. The second
is grounded in the real replenishment duration and keeps a just-arrived tired
horse out of the available pool. It is a simulation change and needs a design
decision and a saved-field decision [PROPOSED].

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

The Replace Flag's player control is implemented as the per-slot checkbox in the
consist-order slot card. The remaining work is:

1. The operation marker, the Loose Stock panel, the formation preview, the
   operation bar and the diagnostic alerts. These are interface-only and remove
   most of the discoverability and mental-state cost.
2. Replenishment of Loose Stock at a halt. This makes operation 1 in
   [authoring usability](authoring-usability.md#the-four-operations) mean what it
   says in normal maintenance mode and closes the simplified-maintenance gap.
3. The maintenance checks and the help recipes.

## Open questions

- Should a Replace Flag slot wait for a matching pool vehicle, or refuse the
  departure and name the missing type?
- Should the order check warn when a Replace Flag slot has no candidate other
  than the vehicle already in its position? `consist_order_t::check` treats a
  named vehicle type as available because it has no formation or pool-count data.
- Does a Replace Flag refer to the authored slot index or to the final physical
  position when an earlier optional slot is omitted?
  `convoi_t::match_consist_order` and `optional_consist_matcher_t` compare the
  vehicle already in the position at the authored index.
- Should "Keep the rest" expand to the representative specific types (precise for
  the path explorer; see [yh-path-explorer](../yh-path-explorer.md)) or to wildcard
  alternatives (flexible but empty of category information for
  `schedule_t::parse_orders`)?
- Should Loose Stock replenishment reuse `vehicle_t::depot_release_time`, or does
  that field have one owner, the depot pool, and therefore need a separate field?
- Does a direction-specific order belong in the order key, or is expanding the
  mirrored schedule the intended authoring route?
- The vehicle picker lists another player's vehicle types only when both players
  grant access, while the assembly rule requires only the owner of the leading
  powered vehicle to grant access to the other owners. Is the mutual-access gate
  on the picker the intended authoring rule for a Through Coach in a multiplayer
  game?
