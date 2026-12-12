---
status: draft
verified: ex-15 @ 6958d933ee plus working-tree policy editor (2026-12-07; redesigned policy editor and implemented scope); two-tab Replace window (2026-12-08 working tree); four-tab Fleet Management window with per-type policies in the Fleet right pane and a separate policy log window (2026-12-11 working tree); Consist plan window with the single `fleet_picker_frame_t` and its models, and step disposal and vehicle-source options (2026-12-12 working tree)
---
# Fleet management: execution and plan

Parent: [fleet management](../fleet-management.md). This document records how a fleet action is
executed and synchronised, the implementation order and the open questions. The windows and
controls are in [fleet management: interface](interface.md); the replacement window consolidation
is in [fleet management: replace window migration](replace-window-migration.md); the cascade rules
are in [fleet management: cascade](cascade.md); the depot naming change is in
[fleet management: depot identity](depot-identity.md). `[CODE]` is verified against the checked-out
tree; `[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

## Current state

The Fleet Management frame, the depot identity change, the Fleet Status field and the saved records
are implemented. `TOOL_FLEET_ACTION` carries the action, player number, source and target type
names, line id, depot position, flags, timing, recipient line, policy settings, policy target type,
Consist id and composition names in fields separated by `|`. A substitution sets a per-Consist
`replace_data_t` through `convoi_t::call_convoi_tool()` and changes the specific alternatives in the
player's Depot Consist Orders. A composition substitution builds the same recipe from the ordered
vehicle names in the last field, which the assembler supplies. Release to pool uses
`convoi_t::go_to_depot()` with a forced depot and decomposition in `depot_t::convoi_arrived()`.
Automatic fleet policies run from `player_t::step_fleet_policies()` on a fixed 128-step phase;
Advise and Draft are evaluated only in `fleet_policy_frame_t`. The Consist plan table sends one tool
command per row in display order, with the Consist id field restricting each command to one Consist.
`fleet_plan_frame_t::check_flows()` compares the release and use depots of adjacent steps. Plans are
one-shot.

The Consist plan window selects a line, a vehicle type or a receiving depot through the one
`fleet_picker_frame_t` with the line, vehicle-type or depot `fleet_picker_model_t`, and it shows
the selected vehicle in the depot's `gui_vehicle_spec_t`.
Each step carries a disposal for its Replace rows and a replacement vehicle source, which the window
sends as `fleet_flag_retain`, `fleet_flag_sell`, `fleet_flag_scrap`, `fleet_flag_force_new` and
`fleet_flag_second_hand`. **Use depot stock first** sends neither purchase flag, **Buy new first**
sends `fleet_flag_force_new` and **Buy second-hand first** sends `fleet_flag_second_hand`. A Cascade
row is action 1: `simtool.cc` fixes its disposal to `replace_data_t::disposal_retain` and clears
`purchase_second_hand` for it, so the disposal and the second-hand option apply to a step's Replace
rows only.

## Execution and synchronisation

The window never changes the world directly. It builds a read-only inventory for display and for
the action preview, then sends a tool command; every peer applies the command. The rules are in
[sync and determinism](../../sync-and-determinism.md).

Per-Consist and per-line changes can use the existing `TOOL_CHANGE_CONVOI` and `TOOL_CHANGE_LINE`
commands. A company-wide substitution needs to select its targets on each peer, so it uses one new
tool command that carries selector values rather than object pointers: vehicle type names (the
same names that `vehicle_builder_t::get_info()` accepts in the depot purchase command), line ids,
depot coordinates and status flags. Each peer evaluates the selectors over `welt->convoys()`,
`depot_t::get_depot_list()` and `player_t::simlinemgmt` in their stored order, so the set of
affected objects is identical on every peer.

A bulk action can partly fail: a Consist may be unable to reach a depot, a target type may not
couple to the remaining vehicles, a cascade transfer may be unaffordable, or the company may be
unable to afford the purchases. The action applies what it can, leaves the rest unchanged, and
reports one summary message with the count of each failure reason. The window keeps the last report
until the next action.

## Phasing

1. **Depot identity.** The shared name creation helper and name registry, the generated depot name,
   the depot window type heading, the overhaul and withdrawal messages and the Depot stock button
   state. This is independent of the rest and can be implemented first.
2. **Consist List and Vehicle catalogue renames.** The `cl_title` and `vh_title` values and the
   `convoi.txt` help file. Text only.
3. **Fleet inventory, Fleet tab and job type.** The read-only type list, the Fleet Status model,
   the `vehicle_t::depot_job_type` field with its padding check and save packing, the type detail
   and the Depot List queue columns.
4. **Maintenance tab.** Read-only company-wide depot job list.
5. **Lines tab.** Required Fleet and shortfall, read-only.
6. **Fleet Substitution core.** Running Consists and Depot Consist Orders first, then depot stock.
7. **Replace window consolidation.** The graphical Replace window with its Replace type and Replace
   composition tabs, the Consist information and Line Management presets, the This consist/All
   lines/line scope, the five timing choices, the full cost preview, the current-Consist visual
   comparison, and the old window as a loader-only class.
8. **Release to pool and cascade editor.** The per-Consist release order, the optional target-depot
   argument to `convoi_t::go_to_depot()`, the decompose on arrival in `depot_t::convoi_arrived()`,
   the explicit cascade chain, the multi-step table and the depot flow check.
9. **Disposal records.** The saved log and the listing controls.
10. **Policies.** The policy framework, the Fleet tab's lower policy pane and its line-scope
    dialogue, the policy editor and Preview now... control, the policy log window, the four approved
    policies and the baseline depot backlog alert.

## Open questions

### Replacement and cascade

- Should the Consist plan table keep all five Consist actions, or should any action be removed? The
  actions and their execution are in [the Consist plan table](consist-action-list.md).
- Should an unconfirmed draft in the substitution dialogue be restored after a save and load?
- When can the loader-only `replace_frame_t` be removed?
- Should a substitution remove a Depot Consist Order slot that loses its last alternative, or
  refuse the substitution and report the slot?
- Does a substitution recipe need to be re-evaluated against the Consist's composition at the depot
  visit rather than fixed when the action is issued?
- Should a future version add saved, named cascade plans? The current editor is one-shot.
- Should `simtool.cc` honour `fleet_flag_second_hand` for a Cascade row? The plan window's
  **Buy second-hand first** option therefore applies to the step's Replace rows only.
- Should a Cascade row dispose of the vehicles that the next step cannot use? Action 1 currently
  retains every vehicle that the row removes.
- Should `TOOL_FLEET_ACTION` gain an action that buys vehicles into a depot without replacing a
  Consist, so a cascade step can introduce new vehicles on its own? Today a new vehicle enters the
  fleet as the replacement type of a Replace or Cascade row.
- Should the fleet management window show other players' fleets when the active player is the
  public player, as the Consist List does?

### Policies

The policy-specific open questions, the condition groups for vehicle retirement and the
overhaul/upgrade/replace comparison are in
[fleet management: policies](policies.md#open-questions).

### Status and reporting

- Should a Fleet Item loaded from an older save with a job but no job type be reported as **In
  maintenance**, or should the window show a distinct **In depot work** status?
- Should per-type historical fuel and staff cost accumulators be added, or are descriptor figures
  sufficient?
- Which depots count for the "available in depots" column: all depots, or only those on the line's
  schedule?
- Should the Disposal record keep the depot as a coordinate or as a cached name, and is 16 records
  the right bound?

### Depot identity

- Should the world name registry be a `karte_t` member or a static instance in `simname.cc`?
- Should the "no town" fallback use a depot-specific phrase instead of `land stop`?
- Should a depot rename to a name that another halt or depot already uses be refused?
