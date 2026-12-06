---
status: draft
verified: ex-15 working tree (2026-12-02; job type packing, save revision 29 and Fleet Status derivation implemented)
---
# Fleet management: fleet status

Parent: [fleet management](../fleet-management.md). This document defines the Fleet Status values
and the `vehicle_t::depot_job_type` field that distinguishes routine maintenance from an overhaul
for a vehicle that is loose in a depot. The parent document defines a **Fleet Item** as one
`vehicle_t` and a **Consist** as one `convoi_t`. `[CODE]` is verified against the checked-out tree;
`[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

## Fleet Status values

Every Fleet Item has exactly one Fleet Status. The statuses are evaluated in the order listed, and
the first matching status applies:

1. **For sale.** A `second_hand_listing_t` in `second_hand_market_t` references the Fleet Item and
   the listing's `seller_nr` is the player.
2. **Mothballed.** `vehicle_t::get_is_mothballed()` is true.
3. **Under overhaul.** The Fleet Item's depot job is an overhaul, or the Fleet Item is in a
   Consist whose state is `convoi_t::OVERHAUL`.
4. **In maintenance.** The Fleet Item's depot job is routine maintenance, or the Fleet Item is in a
   Consist whose state is `convoi_t::MAINTENANCE`.
5. **Replenishing.** The Fleet Item has a future `vehicle_t::get_depot_release_time()` and no depot
   job, or the Fleet Item is in a Consist whose state is `convoi_t::REPLENISHING`.
6. **Stored.** The Fleet Item is loose in `depot_t::get_vehicle_list()`, or is in a Consist whose
   state is `convoi_t::INITIAL`, and it has no depot job, is not mothballed and is not for sale.
7. **Laid over.** The Fleet Item is in a Consist whose state is `convoi_t::LAYOVER`,
   `convoi_t::AWAITING_TRIGGER` or `convoi_t::AWAITING_RECOMBINATION`.
8. **In service.** Every other Fleet Item. This includes a Consist that is entering or leaving a
   depot, and a Consist with no route or an emergency stop, which carry a separate warning.

## Why a job type is needed

`vehicle_t` records a depot job through four fields: `depot_release_time`, `depot_job_state`,
`depot_queue_index` and `depot_job_duration` [CODE `vehicle/vehicle.h`]. The job state has the
values `depot_job_none`, `depot_job_waiting`, `depot_job_in_progress` and `depot_job_complete`
[CODE]. The fields do not record whether the work is routine maintenance or an overhaul.

For a vehicle that stays in its Consist, the Consist state `convoi_t::MAINTENANCE` or
`convoi_t::OVERHAUL` supplies the answer. For a vehicle that Decomposition moves to the Depot
Vehicle Pool, the Consist state no longer describes it, and `depot_t::convoi_arrived()` gives both
groups the same job shape [CODE `simdepot.cc`]. Statuses 3 and 4 therefore cannot be told apart for
a loose vehicle without one new value.

Replenishment needs no new job type. `depot_t::queue_pool_vehicle_maintenance()` writes the
replenishment completion time into `vehicle_t::depot_release_time` when the vehicle has no depot
work, and the Fleet Status reads that value [CODE `simdepot.cc`].

The job accessors set and clear the type together with the state. `vehicle_t::set_depot_job()` gains
the type as an argument, and `vehicle_t::clear_depot_job()` resets it to none, so a job cannot exist
without a type after the change. `depot_t::convoi_arrived()` passes the type for each group that it
creates: overhaul for `vehicles_to_overhaul` and maintenance for `vehicles_to_maintain`
[CODE `simdepot.cc`].

## The field and its memory cost

The proposed field is `uint8 depot_job_type`, declared immediately after `depot_job_state`, with
the values none, maintenance and overhaul [PROPOSED]. The existing group, before the field is added,
lays out as follows on the x64 ABIs that the project builds with:

| Field | Offset from the start of the group | Size |
|---|---|---|
| `sint64 depot_release_time` | 0 | 8 |
| `uint8 depot_job_state` | 8 | 1 |
| padding | 9 | 3 |
| `uint32 depot_queue_index` | 12 | 4 |
| `sint64 depot_job_duration` | 16 | 8 |

The three bytes at offsets 9 to 11 are padding that the compiler inserts so that
`depot_queue_index` starts on a four-byte boundary. `uint8 depot_job_type` occupies offset 9, one of
those padding bytes. `depot_queue_index` stays at offset 12 and `depot_job_duration` stays at offset
16, so `sizeof(vehicle_t)` does not change. The four fields are in the same `protected:` section and
no `#pragma pack` applies, so the declaration order is preserved.

The implementation must verify the claim on both supported compilers rather than relying on the
table. Record `sizeof(vehicle_t)` and the address difference between `&v.depot_job_state` and
`&v.depot_queue_index` for a test instance before and after the change, in a build for each
compiler, and compare the two values. `offsetof()` is not used because `vehicle_t` is not a
standard-layout class. If a compiler lays the fields out differently, the field becomes a separate
byte outside the padding and the memory cost is one byte per vehicle.

## Save format

`vehicle_t::rdwr` writes `depot_release_time`, `depot_job_state`, `depot_queue_index` and
`depot_job_duration` from Extended save version 15.24 [CODE `vehicle/vehicle.cc`]. The job state
uses two bits. The design packs the job type into the same byte:

- on save, write `depot_job_state | (depot_job_type << 2)`;
- on load, set `depot_job_state = packed & 3` and `depot_job_type = (packed >> 2) & 3`.

A save written before the change has zero in bits 2 to 7, so it loads with job type 0. Type 0 means
unknown; when a job exists, the window reports the Fleet Item as **In maintenance**, which is the
commonest case. A save written after the change carries the actual type. The record size does not
change, and the save revision increments from the current value 28 because the meaning of the saved
byte changes [CODE `simversion.h`; rules in [savegame versioning](../../savegame-versioning.md)].

If the packing is rejected, the alternative is a separate `rdwr_byte` gated at the new save
revision. That adds one byte per vehicle to the save.

## Open questions

- Should the unknown value be reported as **In maintenance**, or should the window show a distinct
  **In depot work** status for a Fleet Item loaded from an older save with a job but no type?
