---
status: draft
verified: ex-15 (2026-12-02; forced-depot release order and decompose-on-arrival implemented); Recipient-enforced depot assembly (2026-12-19)
---
# Fleet management: release to pool

Parent: [fleet management](../fleet-management.md). This document defines the approved **Release to
pool** action: how a Consist is decomposed into the Depot Vehicle Pool on release, how the receiving
depot is chosen, and how the vehicles are reserved for the recipient line. `[CODE]` is verified
against the checked-out tree.

## The mechanism

The old **Sell** action only sends a Consist to a depot; it leaves the Consist assembled and the
player disassembles or disposes of it by hand. **Release to pool** is the automatic version:

- the action sets `no_load` and `depot_when_empty` on the Consist, so it finishes its current trip
  without taking new cargo and goes to the release depot when it is empty;
- on arrival, `depot_t::disassemble_convoi(cnv, false)` moves every vehicle into
  `depot_t::get_vehicle_list()` and destroys the `convoi_t` [CODE `simdepot.cc`];
- each moved vehicle gets `vehicle_t::loose_recipient_id` and
  `vehicle_t::loose_recipient_flags` set to the recipient line, so the recipient line's Depot
  Consist Order or replacement can take it [CODE `vehicle/vehicle.h`];
- the vehicles remain owned by the player and still incur their monthly fixed maintenance. Nothing
  is scrapped or listed.

If the recipient is **Any**, the recipient fields are cleared so that any line may take the
vehicles.

## The receiving depot

`go_to_depot()` currently prefers the next depot on the Consist's schedule and otherwise falls back
to the home depot or the nearest suitable depot; it cannot be given a specific depot [CODE
`simconvoi.cc`]. The release action therefore adds an optional target-depot argument to
`convoi_t::go_to_depot()`. When the target is set, the function tests that depot first for
suitability and a route and uses it before the existing fallbacks. If the target is not suitable or
has no route, the action reports and leaves the Consist unchanged; it does not silently release the
vehicles at a different depot.

If the Consist is already in the release depot when the plan is applied, the release happens
immediately.

## The release order

The release order is per Consist: the receiving depot, the recipient line and a flag. It is saved
with the Consist and cleared when the release happens, when the player clears the order, or when
the Consist is sold or destroyed. If the recipient line is deleted before the release, the existing
reference sweep clears the recipient to Any and the release proceeds.

The release order is the only saved state that the plan table adds. The rest of the plan is a
one-shot action.

## Maintenance and the line

The release does not itself maintain the vehicles. They become loose pool vehicles, and the
stored-vehicle rule in [depot consist formation](../depot-consist-formation.md) applies when that
rule is implemented; `depot_t::sync_step()` does not yet queue a stored vehicle whose work becomes
due [CODE]. If they are due for maintenance or overhaul, the plan table's due state column warns
before the release.

The line's deployed count falls when the Consist enters the depot, so the Target Fleet Size may
dispatch a held or new Consist in its place.
