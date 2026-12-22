---
status: draft
verified: ex-15 @ 3d9dac5b53 (2026-12-11; disposal records, fleet-level type detail, replacement disposal, second-hand prices and the simplified-maintenance capital cost difference implemented; Average age display states its unit and uses years and months over one year, 2026-12-21; depot overhaul cost row, 2026-12-22)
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
specification table. The Maintenance tab shows the capital cost difference between normal and
simplified maintenance in both modes, as described below.

## Costs

The type detail adds the type's title row and `fleet_management_frame_t::type_vehicle_spec`, a
`gui_vehicle_spec_t` with `set_compact_width(true)` built for the type with the first Fleet Item as
its vehicle instance, above the Vehicles table. The specification shows the purchase price, maintenance per km,
fixed maintenance per month, fuel rate and fuel cost per km for a single-mode vehicle, staff cost
per month, initial overhaul cost, the overhaul intervals, the `Overhaul cost` row for the first
Fleet Item, the maintenance interval, replenishment time, availability, range, maximum speed,
weight, power and one row per traction mode for a multi-mode vehicle
([GUI](../../gui.md#depot-vehicle-specification)).

The action dialogue's cost preview follows the values that the tool books: the price of a new
target vehicle or a second-hand listing, the in-place upgrade price when the disposal choice is not
Retain, the scrap value of a removed vehicle, the delivery charge of a cascade transfer and the
change in monthly fixed maintenance. Retained vehicles, vehicles put up for sale and loose stock
taken from a depot add no purchase cost; a vehicle put up for sale adds no proceeds until it sells.
The Fleet tab adds three
fleet-level values that the specification table cannot show:

- **Owned value**: the sum of `vehicle_desc_t::get_value()` over the Fleet Items of the type.
- **Monthly fixed maintenance**: the sum of `vehicle_t::get_fixed_cost(welt)` over the Fleet Items,
  which is the amount that the game actually books [CODE `convoi_t::get_fixed_cost()`;
  `depot_t::new_month()`].
- **Average age**: the mean of `world()->get_current_month() - vehicle_t::get_purchase_time()` over
  the Fleet Items. The Fleet tab shows a mean of one year or less in months with one decimal place,
  and a longer mean in years and months rounded to the nearest month.

Fuel and staff spend are booked at Consist level (`vehicle_t::book_fuel_consumption()` books to
`convoi_t::CONVOI_OPERATIONS` and `player_t::book_fuel_costs()`) [CODE], so the window cannot
attribute past fuel or staff spend to a type without new per-type accumulators. The per-kilometre
and monthly figures from the descriptor are shown instead [OPEN: whether per-type historical
accumulators are wanted].

## Simplified maintenance capital cost

`vehicle_desc_t::get_value()` returns the normal purchase value, except in simplified maintenance
mode, where it returns `100 / starting availability` of that value rounded up. The normal model
needs the extra cover because a vehicle spends time in maintenance; the simplified model does not
simulate those visits, so it charges the cover in the purchase price instead.
`vehicle_desc_t::get_value_without_simplified_maintenance()` returns the normal value. The
Maintenance tab sums the difference over every owned vehicle and shows it above the job list; in
simplified maintenance mode the same figure replaces the notice that the queue is disabled [CODE
`vehicle_desc.cc`; `fleet_management_frame_t::fill_maintenance()`].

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

The record is saved as part of the player state; `simversion.h` is the authority for the current
save revision, and the serialisation rules are in
[savegame versioning](../../savegame-versioning.md). The record is append-only. Every disposal path
appends exactly one record:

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
