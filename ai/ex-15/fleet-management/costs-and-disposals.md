---
status: draft
verified: ex-15 working tree (2026-12-03; disposal records and fleet-level type detail implemented)
---
# Fleet management: costs and disposals

Parent: [fleet management](../fleet-management.md). This document defines the cost figures that the
Fleet Management window shows and the saved Disposal record. `[CODE]` is verified against the
checked-out tree; `[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

The disposal record is implemented as `player_t::disposal_record_t`. `player_t::rdwr()` saves up to
16 records from Extended save revision 29. `depot_t::sell_vehicle()` appends a scrap or refund
record, and the second-hand purchase in `tool_change_depot_t::init()` appends a sale record for the
seller. The Fleet tab shows owned counts and monthly fixed maintenance, and the type detail shows
owned value, monthly fixed cost, average age and the first in-place upgrade above a compact
specification table.

## Costs

The type detail is a two-column table built by `fleet_management_frame_t::fill_type_spec`. It shows
the purchase price, maintenance per km, fixed maintenance per month, fuel rate and fuel cost per km
for a single-mode vehicle, staff cost per month, initial overhaul cost, the overhaul intervals, the
maintenance interval, replenishment time, availability, range, maximum speed, weight, power and one
row per traction mode for a multi-mode vehicle. It does not use `gui_vehicle_spec_t`, because that
component's empty state carries the depot window's specification/livery switch and its coupling and
availability legend.

The action dialogue's cost preview follows the values that the tool books: the price of a new
target vehicle, the in-place upgrade price when retention is off, the scrap value of a removed
vehicle, the delivery charge of a cascade transfer and the change in monthly fixed maintenance.
Retained vehicles and loose stock taken from a depot add no purchase cost. The Fleet tab adds three
fleet-level values that the specification table cannot show:

- **Owned value**: the sum of `vehicle_desc_t::get_value()` over the Fleet Items of the type.
- **Monthly fixed maintenance**: the sum of `vehicle_t::get_fixed_cost(welt)` over the Fleet Items,
  which is the amount that the game actually books [CODE `convoi_t::get_fixed_cost()`;
  `depot_t::new_month()`].
- **Average age**: the mean of `world()->get_current_month() - vehicle_t::get_purchase_time()` over
  the Fleet Items.

Fuel and staff spend are booked at Consist level (`vehicle_t::book_fuel_consumption()` books to
`convoi_t::CONVOI_OPERATIONS` and `player_t::book_fuel_costs()`) [CODE], so the window cannot
attribute past fuel or staff spend to a type without new per-type accumulators. The per-kilometre
and monthly figures from the descriptor are shown instead [OPEN: whether per-type historical
accumulators are wanted].

## Disposal record

The Disposals tab shows the player's vehicles that are currently for sale and the recent disposals.
A Disposal record holds:

- the month;
- the Fleet Type, stored in memory as a `vehicle_desc_t` pointer and in the save as the descriptor
  name, so that the record survives a pakset change that removes the type;
- the number of vehicles;
- the outcome: scrapped, sold to another company, or refunded;
- the buyer's player number, when the outcome is a sale to another company;
- the amount;
- the depot position.

Vehicles have no identity, so a record describes types and counts, not individual vehicles.

## Storage and save

The record is saved with the game in `player_t::rdwr()`, because it belongs to one player and is
bounded to a small fixed number of entries [CODE `player/simplay.cc`]. The design keeps the most
recent 16 records per player in a ring buffer. A record is about 32 bytes in memory, including the
descriptor pointer and the depot position, so the log costs about 0.5 KB per player; the saved form
adds the descriptor name to each record. This is trivial against the size of a savegame and against
the rest of the player state.

The save revision increments from the current value 28 when the record is added [CODE
`simversion.h`; rules in [savegame versioning](../../savegame-versioning.md)]. The record is
append-only. Every disposal path appends exactly one record:

- `depot_t::sell_vehicle()` for a scrap or a refund;
- the second-hand sale completion for a sale to another company, including a completed liquidation
  sale.

The append happens inside the tool that performs the disposal, so every peer appends the same
record in the same order. The log is ordinary synced player state; it must be deterministic across
peers like every other field that `player_t::rdwr()` saves [CODE
[sync and determinism](../../sync-and-determinism.md)].

## Open questions

- Is 16 records the right bound, or should the player be able to choose a longer history?
- Should the record keep the depot identity as a coordinate or as a cached name, given that a depot
  can be renamed or deleted after the record is written?
