---
status: draft
verified: ex-15 @ 42524aebf0 (2026-12-01 working tree, Target Fleet Size dispatch, withdrawal and manual-start semantics; other sections not rechecked); whole-Consist disposal open question (2026-12-01 working tree); withdrawal alert message @ e3990e001d plus working tree (2026-12-08)
---
# Depot consist formation: fleet size and withdrawal

Parent: [depot consist formation](../depot-consist-formation.md). This document defines the Target
Fleet Size, dispatch, Withdrawal and automatic adjustment. Tags: `[CODE]` is verified against the
checked-out tree; `[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

## Terms used here

The parent document defines [Consist, Convoy, Deployed Convoy, Held Convoy, Target Fleet Size,
Depot Consist Order and Depot Vehicle Pool](../depot-consist-formation.md#terms). In this document:

- **Withdrawal** is the instruction that sends a Deployed Convoy to a depot and holds it there as a
  Held Convoy, reducing the number of Deployed Convoys by one.
- **Load factor** is the ratio of loaded distance to capacity distance. The passenger load factor is
  `LINE_PAX_DISTANCE / LINE_CAPACITY` in tenths of a percent, where `LINE_CAPACITY` is booked only
  for passenger vehicles. The goods load factor is `LINE_PAYLOAD_DISTANCE / LINE_GOODS_CAPACITY`,
  where `LINE_GOODS_CAPACITY` is booked only for freight vehicles. Mail has its own
  `LINE_MAIL_DISTANCE` and is excluded from both.

## Target Fleet Size

### Definition

The Target Fleet Size is the number of Deployed Convoys a line aims to keep running. It is stored
per line as `simline_t::target_convoy_count` and defaults to 0. A target
of 0 means that the line has no target; every assembled Consist is started and every Convoy
completing maintenance resumes service.

A Deployed Convoy is a line-bound Convoy that:

- is not withdrawn;
- has at least one vehicle;
- is not in `INITIAL`;
- is not in a state covered by `convoi_t::is_inside_depot_state()` (`ENTERING_DEPOT`,
  `MAINTENANCE`, `OVERHAUL` or `AWAITING_TRIGGER`) [CODE `simconvoi.h`].

A Convoy in `ROUTING_1`, `ROUTE_JUST_FOUND` or `LEAVING_DEPOT` is counted as Deployed because it
is about to re-enter service; counting it prevents a second Consist being dispatched for the same
gap. A Convoy in `NO_ROUTE` is counted as Deployed but the owner receives the existing route
problem report. A Convoy in `LAYOVER` or `LOADING` is Deployed.

The count is a count of Convoys, not vehicles. The length of each Consist is controlled by the
Depot Consist Order, not by the target. This keeps the two controls separate: the target says how
many Convoys the line runs; the order says how long each Consist is.

The target counts Deployed Convoys, not the total fleet. A line with target N and M Held
Convoys has a total fleet of N + M Convoys, plus any Convoy under maintenance. This is the meaning
that makes "send a spare when the deployed count is below the target" work. A player who wants
to stop the line uses the existing withdraw or delete controls; a target of 0 means no target, not
zero service.

### Below the target: dispatch

Every depot departure checks the target:

1. Count the line's Deployed Convoys.
2. If the count is below the target, or the target is 0, start the Convoy.
3. If the count is at or above the target, hold the Convoy as a Held Convoy in the depot.

This applies to an Original Convoy completing maintenance as well as to a New Convoy assembled
from the Depot Vehicle Pool. The result is a rotation: when a Deployed Convoy enters a depot,
the count falls and a Held Convoy or a New Convoy can take its place; when the maintenance Convoy
is ready, it becomes a Held Convoy if the line is already at target. The line therefore keeps a
stable number of Convoys in service and a pool of spares in depots.

A Convoy that the player withdrew manually is skipped by `simline_t::dispatch_held_convoy()`, which
requires `convoi_t::get_withdraw()` to be false, so raising the target does not release a manual
withdrawal [CODE `simline.cc`]. The paragraph on manual starts under
[Changing the target](#changing-the-target) describes how the player releases it.

A Held Convoy is a line-bound `convoi_t` in `INITIAL`, with a valid Consist, schedule and line. It
is not in `under_maintenance`. It pays fixed costs through `convoi_t::new_month()` [CODE
`simconvoi.cc`]. The player can start it manually at any time; a manual start ignores the target.

When a Deployed Convoy enters a depot, the line dispatches a Held Convoy from any depot,
lowest `convoihandle_t` id first, if it can find a route to the Held Convoy's next schedule entry.
If no Held Convoy can run, the line assembles a New Convoy from the Depot Vehicle Pool if an order
is satisfiable. If neither is possible, the line stays below the target until one can.

### Above the target: withdrawal

When the number of Deployed Convoys exceeds the target, the line withdraws Convoys one at a time
until the count is at or below the target [CODE `simline_t::withdraw_excess_convoys()`]. A Withdrawal instructs the chosen Convoy to go
to a suitable depot at the next opportunity and to be held there as a Held Convoy. The Convoy
remains Deployed and keeps serving until it enters the depot; it is not teleported or stopped in
place. The count therefore falls when the Convoy enters the depot, not when the Withdrawal is
issued.

A Withdrawal calls the existing maintenance-type `convoi_t::go_to_depot()` path for the chosen
Convoy, so the Convoy keeps its line and schedule and enters the depot as a maintenance visit. The
depot chooses the next depot entry on the Convoy's schedule. Where the schedule has no depot entry,
it uses the existing nearest-suitable-depot search and then `home_depot`. On arrival, a Convoy that
the target withdrew is held as a Held Convoy if the line has reached its target. The per-Convoy
`withdrawal_pending` flag records that the hold is target-driven, so `depot_t::should_hold_convoy()`
also holds the Convoy when the target is 0, and `depot_t::start_convoi()` clears the flag when a
raised target makes the Convoy eligible again [CODE `simdepot.cc`].

The manual withdraw controls set a separate flag. The Convoy detail window's **withdraw** button and
the line's **Withdraw All** button call `convoi_t::set_withdraw(true)`, which sets
`convoi_t::withdraw`, `convoi_t::withdrawal_pending` and `convoi_t::no_load`, and sends an empty
Convoy to the next depot on its schedule for a maintenance-type visit; a loaded Convoy goes when it
becomes empty [CODE `simconvoi.cc`]. The Convoy is held there rather than sold.
`depot_t::should_hold_convoy()` holds a Convoy whose `withdraw` flag is set before it compares the
target with the Deployed count, so a manual withdrawal holds the Convoy even on a line that is
below its target or has no target [CODE `simdepot.cc`]. How a held Consist should be sold,
scrapped or replaced is an open question in
[decisions and plan](decisions-and-plan.md#open-questions).

Both kinds of withdrawal are reported: `depot_t::hold_convoy()` posts one message naming the Consist
and the depot when a withdrawal takes effect. The conditions that distinguish a withdrawal from the
other reasons for which a Consist is held are in
[fleet management: depot identity](../fleet-management/depot-identity.md#depot-work-messages) [CODE
`simdepot.cc`].

#### Choosing which Convoy to withdraw

The choice is deterministic and is made from synced state [CODE `simline_t::withdraw_one_convoy()`].
The priority is lexicographic, from highest to lowest:

1. **A Convoy already due or urgently due for maintenance or overhaul.** It needs a depot visit
   anyway; sending it now removes it from service without a separate diversion. The maintenance
   need is `convoi_t::is_maintenance_urgently_needed()`, `convoi_t::is_maintenance_needed()` and
   `convoi_t::is_overhaul_due()`. Among these, the most overdue first.
2. **A Convoy that is already scheduled or routed to a depot.** It will leave the deployed count
   without a new instruction; do not divert another Convoy first.
3. **The Convoy farthest from its next scheduled depot.** A Convoy far from the next depot on its
   schedule serves more of its route before it can be withdrawn, so more passengers and cargo reach
   their intended stops instead of being discharged at the depot. The cost is that the line stays
   above target for longer and the Convoy may run further before it reaches the depot. Where the
   schedule has no depot entry, the distance to the nearest suitable depot is used instead. The
   user chose this priority on 2026-11-25
   [RECOLLECTION:2026-11-25 user statement].
4. **The least loaded Convoy.** Its withdrawal removes the least-used capacity. The implementation
   uses `convoi_t::get_loading_level()` ascending, which is the Convoy's current load percentage.
5. **Lowest `convoihandle_t` id.** The final tie-break for determinism.

The priority uses integer values and no floating point. The maintenance flags, the load factor in
tenths of a percent, the scheduled distance in tiles and the Convoy id are all integer. A weighted
score is not recommended because the weights would be arbitrary tuning values; a lexicographic rule
is easier to explain and to reproduce on every peer.

If no Convoy can be withdrawn because all are already in a depot or heading to one, the line stays
above the target until one arrives. This is a temporary condition, not an error.

### Changing the target

Raising the target immediately makes Held Convoys eligible for dispatch, and makes a New Convoy
eligible for assembly. If no Held Convoy or pool vehicles are available, the line stays below the
target until they are.

Raising the target releases a Convoy that an earlier lowering of the target withdrew:
`depot_t::start_convoi()` clears `convoi_t::withdrawal_pending` when it starts such a Convoy, and
`convoi_t::start()` clears `convoi_t::no_load` [CODE]. It does not release a manual withdrawal,
because `withdraw` remains set and `simline_t::dispatch_held_convoy()` skips that Convoy.

A manual start of one Convoy from a depot resumes that Convoy. `depot_t::start_convoi()` calls
`convoi_t::set_withdraw(false)` when the start comes from the local player (`local_execution` is
true), which clears both `convoi_t::withdraw` and `convoi_t::withdrawal_pending`; `convoi_t::start()`
clears `no_load` [CODE `simdepot.cc`; `simconvoi.cc`]. The depot's **Start all** control does not
clear a manual withdrawal: `depot_t::start_all_convoys()` starts only the Convoys that the target and
the withdrawal flags allow, so a manually withdrawn Convoy stays held until the player starts that
Convoy itself. A bulk start therefore stays subject to the Target Fleet Size, while the start of one
Convoy is a directed instruction to run that Convoy.

Lowering the target starts the Withdrawal rule above. The line does not remove or destroy a Convoy;
it withdraws Convoys until the deployed count is at or below the new target. A Convoy already
serving continues to its next safe point, so passengers and cargo are not stranded.

The target is a dispatch and withdrawal target, not an instantaneous hard cap. The line may remain
above the target while a Withdrawal is in progress, and it may remain below the target when no Held
Convoy or vehicles are available.

### Control

The line management window's **Fleet** tab has a **Target consists** number control and a **Fleet
status** table showing:

- Deployed Convoys;
- Held Convoys;
- Convoys under maintenance or overhaul;
- the total assigned fleet;
- the monthly fixed cost of the Held Convoys and the Depot Vehicle Pool (the "Held/pool cost" row).

The control commits through `TOOL_CHANGE_LINE` case `'n'`; it does not mutate `simline_t` from the
GUI [CODE]; see [sync and determinism](../../sync-and-determinism.md). The field is saved per line.

## Automatic adjustment of the target

The user decision is to implement automatic adjustment with the feature, not defer it
[RECOLLECTION:2026-11-25 user statement]. The line management window's Fleet tab is the control
surface.

The Fleet tab also has an optional frequency synchronisation: when it is enabled, the line's
schedule spacing and measured round-trip time determine the target, and the automatic policy is
turned off. The formula, the per-stop shift controls and the cross-schedule trace are in
[fleet and schedule-spacing synchronisation](fleet-spacing-sync.md).

### Load factors

The passenger load factor is `simline_t::get_load_factor_pax_last_month()`,
`get_load_factor_pax_last_two_months()` and `get_load_factor_pax_year()`, in tenths of a percent
from `LINE_PAX_DISTANCE` and `LINE_CAPACITY` [CODE `simline.cc`]. `LINE_CAPACITY` is booked only for
vehicles whose cargo type is `goods_manager_t::passengers`, so it is seat-km and does not mix seats
with tonnes [CODE `simconvoi.cc`].

The goods load factor is `LINE_PAYLOAD_DISTANCE / LINE_GOODS_CAPACITY`. `LINE_GOODS_CAPACITY` is a
line counter booked for freight vehicles, but not for passenger or mail vehicles. It uses
`vehicle_t::get_cargo_max() * vehicle_t::get_cargo_type()->get_weight_per_unit() * distance`, the
same units as `LINE_PAYLOAD_DISTANCE`, so the ratio is a true loaded-fraction on a mixed line. Mail
is excluded because `LINE_MAIL_DISTANCE` measures it separately. The counter is saved under
`EX_SAVE_MINOR` 24; older saves load it as zero and return a goods load factor of zero until a
month of data exists.

The line chart gains a **Freight capacity** curve next to **Freight-km**, with its own colour
(`COL_LIGHT_BROWN`) and translation entry in `simutrans/text/en.tab`. **Seat-km** remains the
passenger capacity curve. The chart's saved filter-button states are migrated so that an older
save's buttons keep their meaning.

The getters are implemented by `simline_t::get_load_factor(first_month, month_count,
payload_type, capacity_type)`. `get_load_factor_pax_last_two_months()` and
`get_load_factor_goods_last_two_months()` aggregate months 1 and 2, the two most recent complete
months.

### Policy

A per-line policy adjusts the Target Fleet Size from observed demand
[CODE `simline_t::adjust_fleet_policy()`]:

- `fleet_policy`: off or automatic;
- `fleet_target_min` and `fleet_target_max`: the bounds the policy may set; the lower bound is 1
  while the policy is active, because 0 means that the line has no target;
- `fleet_add_threshold` and `fleet_add_months`: if the load factor is at or above the threshold for
  the month count, increase the target by 1, up to the upper bound;
- `fleet_remove_threshold` and `fleet_remove_months`: if the load factor is at or below the
  threshold for the month count, decrease the target by 1, down to the lower bound;
- `fleet_months_above` and `fleet_months_below`: the consecutive-month counters, saved under
  `EX_SAVE_MINOR` 24;
- hysteresis requires `add_threshold > remove_threshold`; the tool and the Fleet tab reject a pair
  that does not satisfy this.

The policy runs from `simline_t::new_month()` after the monthly history roll, so months 1 and 2 are
the two most recent complete months. Increasing the target dispatches one Held Convoy. Decreasing
the target calls `simline_t::withdraw_excess_convoys()`.

Increasing the target allows a Held Convoy to be dispatched or a New Convoy to be assembled.
Decreasing the target starts the Withdrawal rule. Neither direction destroys a Convoy in service.

The thresholds and month counts are player-set policy values, not simulated physical quantities.
The demand measurement is the line's load factor, which is a real quantity. The policy therefore
fits the realism principle in [high-level design goals](../../high-level-design-goals.md): it
models a company's fleet management rule, not an arbitrary tuning constant.

### Mixed lines and directionality

- **Mixed lines.** A line that carries passengers and goods has two load factors. The policy should
  use the higher of the two, so that a full passenger service is not reduced because the goods
  capacity is empty, and vice versa. A weighted combined factor would need comparable units; the
  higher-of-two rule is simpler. The separate `LINE_GOODS_CAPACITY` counter makes both factors
  accurate.
- **Directionality.** The load factor is a round-trip average. A line that is full in one direction
  and empty in the other has a moderate average, even though the peak direction needs more capacity.
  The manual target lets the player cover the peak; a directional policy would need per-direction
  statistics, which do not exist. The policy uses the round-trip average for the first version.
- **Window.** The policy uses `get_load_factor_pax_last_two_months()` and
  `get_load_factor_goods_last_two_months()`, which aggregate months 1 and 2 of the financial
  history. The current, incomplete month is excluded. Two months smooth a single unusual month
  without making the policy slow to respond. The window is fixed, not a per-line setting.

### Limitations

- **Consist length.** The policy changes the number of Convoys, not the length of each Consist. A
  player who wants longer Consists in the peak can author optional slots in the Depot Consist Order.
  A demand-driven consist length is a separate future feature.
- **Spare cost.** Every Held Convoy pays fixed costs. The Fleet tab shows the monthly fixed cost of
  the held stock so the player can judge whether the spare capacity is worth it. Mothballing a
  stored vehicle reduces its fixed cost but removes it from the pool; the controls are in the
  **Depot stock** window, described in
  [gui](../../gui.md#depot-stock-and-maintenance-window). See also
  [economy and vehicles](../economy-and-vehicles.md).
- **Seasonal demand.** A future seasonal demand model can change the target or the thresholds. The
  Target Fleet Size is the interface for that model; the fleet design itself does not model seasons.

## Open questions

- Should the target be per line or per line and direction? The proposal is per line.
- Should mail have its own load factor and automatic policy? The current design measures passengers
  and freight only; mail has separate statistics.