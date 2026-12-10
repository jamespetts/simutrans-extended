---
status: draft
verified: ex-15 @ 6958d933ee plus working-tree Consist plan relayout (2026-12-07; multi-step editor and charged depot transfer implemented); replacement stock search moved to `find_replacement_vehicle()` (2026-12-08 working tree)
---
# Fleet management: cascade

Parent: [fleet management](../fleet-management.md). This document defines a Cascade: an ordered
list of Fleet Substitutions in which the vehicles that one step removes from service supply a later
step. It covers the depot flow check, the treatment of detached flows, the paid transfer between
depots, and the progress report. The parent document defines a **Fleet Substitution** as a rule that
replaces one Fleet Type with another and a **Consist** as one `convoi_t`. `[CODE]` is verified
against the checked-out tree; `[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

## The problem

A Fleet Substitution retains the vehicles that it removes from a Consist in the depot where the
replacement happens (`convoi_t::replace_now()` appends them to that depot's
`depot_t::get_vehicle_list()`) [CODE `simconvoi.cc`]. A later step uses a retained vehicle only if
the vehicle is in the depot where that step's replacement happens, because
`convoi_t::replace_now()` searches only the depot passed to it, through the file-local
`find_replacement_vehicle()` in `simconvoi.cc` [CODE].

Two cascaded lines need not share a depot, and their depots need not be connected by track or road.
A cascade therefore has to answer three questions before it starts:

- which depots will release the vehicles of each step;
- which depots can supply the next step;
- what happens to a vehicle that is released in a depot that the next step cannot reach.

## Cascade chain

A cascade is defined as an explicit chain before any Consist is changed. The chain is the ordered
list of steps, and each step names:

- the **source line**;
- the **target** composition or type;
- the **receiving depot** for the next step;
- the **recipient line**.

The player adds the steps in order at the top of the editor and sees the chain as a summary, for
example `Line 4 Northern -> Line 8 Southern (Depot X) -> Line 12 Western (Depot Y)`. The chain is
the cascade: without it, the per-Consist rows are only a list of replacements. The depot flow check
runs on the chain before the per-Consist actions are filled in, so a chain with a detached flow is
reported before the player spends time on the detail.

A step that feeds a later step is one line, so the recipient is unambiguous. A final step may be a
set of Consists. The chain can be reordered or a step removed; the editor keeps the per-Consist
actions where the Consist is still in scope.

The manual chain is part of the cascade feature. Reusing a saved chain to draft the next cascade
automatically is a later addition and is not required for the feature to be a cascade.

## Steps and per-Consist actions

Each step in the chain has the fields listed in [Cascade chain](#cascade-chain). Within a step,
each Consist row has one action: **Replace**, **Cascade**, **Release to pool**, **Retire to depot**
or **Keep**. Only the **Cascade** rows feed the next step; they retain their old vehicles, transfer
them to the receiving depot and set their recipient to the next step's line. A **Replace** row
disposes of its old vehicles according to the step's default disposal and does not feed the
cascade. A **Release to pool** row sends the Consist to the release depot, decomposes it and sets the
recipient line; it neither replaces nor feeds the next cascade step. The step therefore does not set
a single disposal for every row; the action decides it.

The last step cannot use **Cascade**, because it has no later step. Its rows are **Replace**,
**Release to pool**, **Retire to depot** or **Keep**.

## Depot flow check

Before the action is confirmed, the editor computes the depot sets of each step:

- **release depots**: the depots on the source line's schedule, plus each in-scope Consist's home
  depot. These are the depots at which the replacement can happen.
- **use depots**: the depots on the schedule of the line used by the next step, plus its Consists'
  home depots. These are the depots at which the next step's replacement can draw on the pool.

The two sets describe a **direct flow** when they intersect. They describe a **detached flow** when
they do not. `fleet_plan_frame_t::check_flows()` marks each step as direct or detached in the flow
summary and shows a warning for a detached flow.

The check is a planning estimate, not a guarantee. The actual release depot is the depot at which
the Consist is replaced, which the runtime chooses; an emergency diversion or a home-depot
fallback can differ from the schedule's depot set. The editor states that the release depot is
estimated from the schedule, and the runtime reports the actual depot when the vehicles are
released.

## Release to pool

A **Release to pool** row is the cascade mechanism without a replacement target. The Consist goes
to the release depot when it is empty, the depot decomposes it on arrival, and each vehicle's
recipient is set to the release line. The Consist ceases to exist and its vehicles remain in the
depot for the recipient line. This is the action for a step that introduces no new stock but must
free vehicles for a later step or for another line. The action and the decompose-on-arrival
mechanism are approved. The release destination is per step, like the cascade destination, and the
mechanism is described in [release to pool](release-to-pool.md).

## Detached flows

A detached flow has two outcomes, and the player chooses per step:

- **Leave in place** (default). The retained vehicle stays in the depot where it was released. The
  next step cannot use it, so the next step buys new vehicles or reports a shortfall. Nothing is
  moved and nothing is charged.
- **Transfer to a receiving depot.** The player names the depot that the next step uses. The
  receiving depot must be one of the next step's use depots, because
  `convoi_t::replace_now()` searches only the depot where the next replacement happens; a depot
  outside that set would never be searched. When the vehicle is released, the game moves it to the
  named depot and charges `vehicle_t::calc_delivery_cost(release_depot, receiving_depot)` for each
  moved vehicle. This is the same charge that a second-hand vehicle purchase pays for delivery, and
  it is the only existing cross-depot vehicle movement in the game [CODE `simdepot.cc`;
  `vehicle_t::calc_delivery_cost()`]. The delivery charge is the approved rule; the transfer does
  not require the depots to be connected.

The transfer is a teleport with a charge, not a physical journey. The second-hand delivery is not
route-based, so the transfer does not require the depots to be connected. That is the approved rule,
chosen for consistency with a second-hand purchase.

If the player cannot afford a transfer when the vehicle is released, the vehicle stays at the
release depot, the transfer is not charged, and the owner receives a message that names the vehicle
type, the release depot and the receiving depot. The next step then has a shortfall.

## Transfer mechanics

The transfer destination belongs to the replacement recipe, not to the vehicle.
`replace_data_t::receiving_depot` is a `koord3d` field saved with the recipe from Extended save
revision 29, so no new per-vehicle state is needed. When
`convoi_t::replace_now()` retains an old vehicle and the recipe names a receiving depot:

1. If the receiving depot is the current depot, the vehicle stays.
2. If the receiving depot does not exist, is not suitable for the vehicle, or if the owner cannot
   afford the delivery charge, the vehicle stays at the current depot and the owner is notified.
3. Otherwise the vehicle leaves `depot_t::get_vehicle_list()` at the current depot, enters the
   receiving depot's list, takes the receiving depot's position, and the owner pays the delivery
   charge.

The receiving depot must satisfy `depot_t::is_suitable_for()` [CODE `simdepot.h`]. A depot that
cannot hold the vehicle's waytype or traction type cannot receive it.

The delivery charge is an operating cost of moving an owned vehicle, not part of a purchase. It is
booked through `player_t::book_vehicle_maintenance_one_off(amount, waytype)` with a negative amount,
as the overhaul booking does. That method records it in `ATV_VEHICLE_MAINTENANCE`, the operating
line that already carries one-off overhaul costs; no capital account is used [CODE
`player/simplay.cc`; `player/finance.cc`; `vehicle/vehicle.cc`].

## Progress

The cascade is issued as one action; it is not a saved plan object. Progress is derived from the
world:

- for each step, the number of in-scope Consists that still contain the source type;
- the number of retained source vehicles that are loose in depots;
- the number of retained source vehicles that reached the receiving depot;
- the number of target vehicles bought new because no retained vehicle was available.

The Fleet tab's type rows already count the Fleet Items by status, so the cascade's progress
reuses those counts rather than a separate counter.

## Editor

The cascade editor is `fleet_plan_frame_t`, the multi-step form of the
[Consist plan table](consist-action-list.md). It holds an ordered list of steps, each with a source
line, target and timing, a receiving depot and a recipient line, and one action per Consist row.
The editor is a resizable window. It stacks the flow summary above the step list and the Consist row
list, which sit side by side, and the step selectors and action buttons below the lists. The lists
take the spare height when the window is resized, so the selectors and buttons keep their natural
height. The flow summary shows each step's source line, receiving depot, recipient line and row
count. The depot flow check reports detached flows before confirmation.

`fleet_plan_frame_t::update_preview()` shows the purchase cost, delivery charges, scrap proceeds and
the change in monthly fixed maintenance per step and for the whole plan, together with the action
counts. The editor sends the steps as tool commands in step order when the player confirms.

## Open questions

- Should a detached flow block confirmation until the player chooses leave-in-place or a receiving
  depot, or may the player confirm with the default and accept the shortfall?
