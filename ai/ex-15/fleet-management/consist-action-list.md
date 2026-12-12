---
status: draft
verified: ex-15 working tree (2026-12-03; table and multi-step editor implemented; 2026-12-12 step disposal and vehicle-source options, the single `fleet_picker_frame_t` and its models, mutually exclusive button groups and specification pane)
---
# Fleet management: proposed Consist plan table

Parent: [fleet management](../fleet-management.md). This document describes the **Consist plan
table**, the replacement for the Replace, Sell and Skip controls of the old replacement window. The
table is a per-Consist action list that holds one replacement step or an ordered cascade of steps.
`fleet_plan_frame_t` implements the table and its step editor; confirming the table sends one
`TOOL_FLEET_ACTION` command per row. `[CODE]` is verified against the checked-out tree;
`[PROPOSED]` is planned behaviour; `[OPEN]` needs a decision.

## The old Replace cycle

`replace_frame_t` has three number inputs labelled **Replace**, **Sell** and **Skip** under the
heading **Replace cycle** [CODE `gui/replace_frame.cc`]. The three numbers are not totals. They are
the lengths of a repeating pattern applied to the in-scope Consists in iteration order:

- with replace 2, sell 1 and skip 1, five identical Consists receive replace, replace, sell, skip,
  replace;
- the pattern restarts after the last count, so the final Consist is replaced even though the
  player may have expected the two remaining Consists to be kept;
- the order is the hidden iteration order, so the player cannot see which Consist will receive
  which action;
- the numbers do not have to add up to the number of Consists, so the outcome of the remainder is
  not obvious;
- the three input values are repeated for each Consist only in the preview counts, not in a list.

The old **Sell** action does not sell the Consist to another company. It sends the Consist to a
depot when it is empty and clears any replacement recipe [CODE `simtool.cc`, command `'T'`]. The
player then chooses **Scrap** or **List for sale** at the depot. The three disposal outcomes are
separate: **scrap** for `vehicle_t::calc_scrap_value()`, **refund** for a refundable second-hand
vehicle, and **listing** on the second-hand market, which needs another company and therefore a
multiplayer game.

## The proposal: a Consist plan table

The dialogue edits a **Consist plan**. A plan is an ordered list of **steps**. A step is one
replacement scope with one target, one timing and one default disposal:

- **scope**: a line, or a set of Consists;
- **target**: the replacement composition (By composition) or the type mapping (By type);
- **timing**: apply now, manual, at the next maintenance visit, or at the next overhaul visit;
- **default disposal** for the old vehicles of a **Replace** row: scrap, list for sale (multiplayer
  only), or retain in the depot;
- **purchases**: whether the step may take matching vehicles from depot stock, and whether its
  **Replace** rows may buy a matching second-hand vehicle from another company before buying a new
  one;
- **cascade destination**, when the step feeds a later step: the next step's receiving depot, and
  the next step's line as the recipient of the retained vehicles;
- **release destination**, when the step contains a **Release to pool** row: the receiving depot and
  the recipient line.

The default disposal applies to the step's **Replace** rows. A **Cascade** row always retains the
vehicles that it removes, and the tool command never buys second-hand vehicles for a Cascade row:
`simtool.cc` fixes both for action 1. The editor therefore enables the disposal and second-hand
controls only while the step has a Replace row, and states the limit in their tooltips and in the
cost line [CODE `simtool.cc`; `fleet_plan_frame_t::refresh_editor()`].

A one-step plan does the job of the old replacement window. A multi-step plan is a cascade. The
steps are ordered, and the table shows the flow from one step to the next.

### Actions

Each Consist row has one of five actions:

- **Replace**: replace the Consist with the step's target and dispose of the old vehicles
  according to the step's default disposal.
- **Cascade**: replace the Consist with the step's target, retain the old vehicles, transfer them
  to the next step's receiving depot for the `vehicle_t::calc_delivery_cost()` charge, and set
  their recipient to the next step's line so that the next step can use them. The action is
  available only on a step that has a later step.
- **Release to pool**: send the Consist to the step's release depot when it is empty, stop it
  loading, decompose it into the Depot Vehicle Pool on arrival, and set each vehicle's recipient to
  the step's recipient line. The Consist ceases to exist; its vehicles remain in the depot for the
  recipient line's Depot Consist Order or replacement. The action does not replace anything and
  does not choose a disposal outcome.
- **Retire to depot**: send the Consist to a depot when it is empty and stop it loading; the player
  then chooses scrap or listing at the depot. This is the old **Sell** action, renamed to state
  what happens. It does not choose a disposal outcome.
- **Keep**: leave the Consist unchanged.

Rows default to **Replace**. The All buttons and the range control set the action for many rows at
once.

### Single step

```
Consists in this action: 6      Replace 2      Release 1      Retire 1      Keep 2
[All Replace] [All Release to pool] [All Retire to depot] [All Keep]
Release to: [Depot X v]   Recipient: [Line 8 Southern v]   Rows [ 1 ] to [ 2 ]: [Replace v] [Apply]

+----------------------------------------------------------------------------+
| #  | Consist            | Line       | Vehicles | Action            | Old vehicles go to        |
| 1  | (12) Class 47 ...  | 4 Northern |    8     | [Replace      v]  | Scrap                      |
| 2  | (14) Class 47 ...  | 4 Northern |    8     | [Replace      v]  | Scrap                      |
| 3  | (16) Class 47 ...  | 4 Northern |    8     | [Release to pool] | Depot X -> Line 8 Southern |
| 4  | (18) Class 47 ...  | 4 Northern |    8     | [Retire to depot] | This depot                 |
| 5  | (20) Class 47 ...  | 4 Northern |    8     | [Keep         v]  | -                          |
| 6  | (22) Class 47 ...  | 4 Northern |    8     | [Keep         v]  | -                          |
+----------------------------------------------------------------------------+
```

The release destination fields appear when a step has at least one **Release to pool** row. The
release depot receives the vehicles and the recipient line may take them; the table shows both in
the **Old vehicles go to** column. A step with no Release row hides the fields.

A single step covers the old line mode (all rows Replace with one target composition), the old
same-composition modes (the rows are the same-composition Consists) and a single-Consist plan. It
also covers the rebalancing case, where no vehicle is replaced and the whole step consists of
Release rows.

### Release to pool mechanism

The decompose-on-arrival mechanism, the receiving depot, the per-Consist release order and the
maintenance caveat are in [release to pool](release-to-pool.md).

### Multiple steps (cascade)

The player first defines the chain at the top of the editor: the ordered list of steps, each with
its source line, target, receiving depot and recipient line. The chain is validated before the
per-Consist rows are filled in, and the per-Consist rows are the detail within each step. The chain
is described in [fleet management: cascade](cascade.md#cascade-chain).

```
Chain: Line 4 Northern -> Line 8 Southern (Depot X) -> Line 12 Western (Depot Y)
Plan: 3 steps       [Add step] [Remove step] [Move up] [Move down]

Step 1  Line 4 Northern       Target: Class 90 + Mk3 set       Timing: On maintenance
        Cascade to: Step 2, Depot X (delivery per vehicle)     Recipient: Line 8 Southern
+----------------------------------------------------------------------------+
| #  | Consist            | Vehicles | Action          | Old vehicles go to            |
| 1  | (12) Class 47 ...  |    8     | [Cascade    v]  | Step 2 at Depot X (delivery)  |
| 2  | (14) Class 47 ...  |    8     | [Cascade    v]  | Step 2 at Depot X (delivery)  |
| 3  | (16) Class 47 ...  |    8     | [Keep       v]  | -                             |
+----------------------------------------------------------------------------+

Step 2  Line 8 Southern       Target: Class 47 + Mk1 set       Timing: On maintenance
        Cascade to: Step 3, Depot Y (delivery per vehicle)     Recipient: Line 12 Western
+----------------------------------------------------------------------------+
| #  | Consist            | Vehicles | Action          | Old vehicles go to            |
| 1  | (20) Class 33 ...  |    6     | [Cascade    v]  | Step 3 at Depot Y (delivery)  |
| 2  | (22) Class 33 ...  |    6     | [Keep       v]  | -                             |
+----------------------------------------------------------------------------+

Step 3  Line 12 Western       Target: Class 33 + Mk1 set       Timing: On maintenance
        Default disposal: Scrap
        Release to: Depot Z   Recipient: Line 15 Eastern
+----------------------------------------------------------------------------+
| #  | Consist            | Vehicles | Action            | Old vehicles go to            |
| 1  | (30) Class 25 ...  |    5     | [Replace      v]  | Scrap                         |
| 2  | (32) Class 25 ...  |    5     | [Release to pool] | Depot Z -> Line 15 Eastern    |
+----------------------------------------------------------------------------+

Plan: 3 steps       Replace 1      Cascade 3      Release 1      Retire 0      Keep 2
[Confirm plan]      Replacement cost: ...   Delivery charges: ...   Scrap proceeds: ...
```

The table is the cascade editor. The old separate cascade page is not needed: adding a step,
ordering it, and setting the **Cascade to** destination expresses the flow. The flow summary shows
each step's source line, its cascade destination, the receiving depot, the recipient line and the
number of Consists that feed the next step. The same table holds a plan with no replacement at all,
where every row is **Release to pool** or **Keep**, so rebalancing uses the same screen as
cascading.

### Cascade flow rules

- A **Cascade** row retains the old vehicles, transfers them to the next step's receiving depot and
  sets their recipient to the next step's line. The next step can then take them through
  `convoi_t::replace_now()`'s existing depot search instead of buying new
  [CODE `simdepot.cc`; `convoi_t::replace_now()`].
- A step's receiving depot must be one of the next step's use depots, because
  `convoi_t::replace_now()` searches only the depot where the next replacement happens. The picker
  is restricted to those depots, and the [cascade depot flow check](cascade.md) reports a detached
  flow before the plan is confirmed.
- The recipient is the next step's line. The per-vehicle recipient fields
  (`vehicle_t::loose_recipient_id` and `vehicle_t::loose_recipient_flags`) already support a line
  recipient [CODE `vehicle/vehicle.h`]. The Recipient filter in depot assembly is not implemented
  yet, so the cascade depends on the Recipient work described in
  [depot consist formation: interface](../depot-consist-formation/interface.md).
- A step with several lines would make the recipient ambiguous. A cascade source step is therefore
  limited to one line. A multi-line step can still be a final step, or a one-step plan, but it
  cannot feed a later step.
- The transfer is the delivery charge, booked to operating as described in [cascade](cascade.md).
  A transfer that the player cannot afford leaves the vehicle at the release depot and is reported.
- The last step cannot use **Cascade**, because it has no later step. Its rows are **Replace**,
  **Retire to depot** or **Keep**.

## How it achieves the same outcome as the old cycle

The old cycle partitions the in-scope Consists into replaced, retired and kept. The table partitions
the same set into the same outcomes and shows the partition instead of hiding it in a repeating
pattern. All-replace, all-retire and all-keep are one button. A mixed plan is a few row choices or
three range applications. The exact repeating order is not reproduced, because it has no
operational meaning for identical Consists and the player can choose the rows deliberately.

The table is also more capable than the old cycle: it can hold several steps, so one plan can move
stock from a primary line to a secondary line and from there to a third, which the old window could
not express at all.

## Execution and determinism

The plan carries one entry per in-scope Consist per step: the Consist id, the action and the step's
target, disposal, timing, purchase options, cascade destination and release destination.
`fleet_plan_frame_t` sends the entries in step order and row display order, each as one
`TOOL_FLEET_ACTION` command with the Consist id in its own field. Every peer applies the commands to
the same Consist ids, so the plan does not depend on iteration order for correctness. A Consist that
no longer exists is skipped and reported. A Consist already in a depot is skipped by **Replace**,
**Cascade** and **Retire to depot**; a **Release to pool** row releases it immediately.

**Replace** uses the existing `TOOL_CHANGE_CONVOI` command `'R'` with the step's target recipe.
**Cascade** uses `'R'` with the step's target recipe, the retaining `replace_data_t` and the
receiving depot. **Release to pool** sets the per-Consist release order (receiving depot, recipient
line and flag) and sends the Consist to that depot with `no_load` and `depot_when_empty`; the depot
decomposes it on arrival. **Retire to depot** uses the equivalent of command `'T'` with the retire
state set rather than toggled, so applying the plan twice does not reverse it. **Keep** sends
nothing [CODE `simtool.cc`]. The replace and retire paths keep their existing depot-when-empty,
no-load and clear behaviour.

The step's disposal becomes `fleet_flag_retain`, `fleet_flag_sell` or `fleet_flag_scrap`;
the **Buy new first** source button adds `fleet_flag_force_new` and **Buy second-hand first** adds
`fleet_flag_second_hand`; **Use depot stock first** adds neither. `TOOL_FLEET_ACTION` builds the same `replace_data_t` from those flags
that the Replace window builds. A Cascade row is action 1, for which `simtool.cc` sets
`disposal_retain` and clears `purchase_second_hand`; the editor does not set
`fleet_flag_second_hand` for a Cascade row and states the limit in the step block.

## Cost preview

The plan preview separates the money:

- **Replacement cost** for the **Replace** and **Cascade** rows, using the same calculation as
  `replace_frame_t::calc_total_cost()` and the value that the execution books for removed vehicles
  (zero for a retained vehicle, `calc_scrap_value()` for a scrap, or the asking price for a
  second-hand listing); the step's **Buy new first** and **Buy second-hand first** source choices
  are passed to `estimate_recipe()`, and a **Cascade** row is costed with retain and without
  second-hand, which is what `simtool.cc` does for action 1;
- **Delivery charges** for the **Cascade** rows, from
  `vehicle_t::calc_delivery_cost(release, receiving)` for each moved vehicle;
- **Scrap proceeds** for the **Replace** rows whose default disposal is scrap;
- **Release to pool** rows have no immediate money effect: the vehicles remain owned and still incur
  their monthly fixed maintenance. The line loses the Consist's capacity and the recipient line
  gains the vehicles;
- **Retire to depot** and **Keep** rows have no immediate money effect. A retired Consist's eventual
  scrap or listing value is decided at the depot and is not counted in the preview.

`fleet_plan_frame_t::update_preview()` shows purchase cost, upgrade cost, delivery charges, scrap
proceeds, the monthly fixed-maintenance change and action counts per step and for the whole plan.

## Trade-offs

- The table is larger than the old cycle. A single step keeps the simple case close to the old
  window; extra steps are added only for a cascade.
- A cascade needs the Recipient filter in depot assembly before the flow is fully enforced. Until
  then the vehicles are in the receiving depot and the next step can use them, but another line
  could also take them.
- The plan is one-shot. Progress is derived, and no named plan is saved [OPEN].
- A **Release to pool** row adds one small piece of saved state: the per-Consist release order. It
  is the only state in the plan table that survives the action, and it is cleared when the release
  happens or the order is cancelled.
- The in-scope set for a composition plan is usually a handful to a few dozen identical Consists,
  so the list stays manageable.

## Candidate extensions

Further uses of the same data and the same table, not part of this proposal, are in
[fleet management: candidate extensions](candidate-extensions.md).

## Open questions

The table has the five actions **Replace**, **Cascade**, **Release to pool**, **Retire to depot**
and **Keep**. The multi-step form is the cascade editor: the chain is defined at the outset with
ordered steps, each with a source line, target, receiving depot and recipient line. The editor
sends the steps as one plan on confirmation.

- Should the cascade and release destinations be set per step or per row? The editor uses per step.
- Should **Release to pool** accept a specific Consist as the recipient as well as a line? The
  existing recipient fields support both; the editor uses a line.
- Is **Retire to depot** the right meaning, or should the plan choose **Scrap** or **List for sale**
  directly and apply it on arrival? The step disposal now chooses scrap, sale or retain for a
  **Replace** row; a **Retire to depot** row still decides at the depot.
- Should **simtool.cc** honour the second-hand flag for a **Cascade** row, or is a Cascade row's
  stock deliberately limited to depot stock and new vehicles? Today action 1 clears
  `purchase_second_hand`.
- Should a **Cascade** row offer a disposal for the vehicles that the next step cannot use? Today
  action 1 always retains every removed vehicle.
- Should the range control be included, or are the All buttons and per-row choices enough?
- Should the table also be shown in **By type** mode, where it would let the player exclude
  individual Consists from a fleet-wide substitution?
- Should a future version add saved, named plans? The current editor is one-shot.
