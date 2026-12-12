---
status: draft
verified: ex-15 @ 3a6bf6293c plus working-tree policy line scope in the content-fitted picker, Show all revealing filter-rejected lines in grey (2026-12-12 working tree)
---
# Fleet management: policies

Parent: [fleet management](../fleet-management.md). This document defines the four user-set
policies for fleet management. The depot backlog alert is a baseline feature, not a policy. The
cascade chain is a requirement of the cascade feature itself, not a policy. `[CODE]` is verified
against the checked-out code; `[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

Four `player_t::fleet_policy_t` definitions and a bounded policy log are saved from Extended save
revision 29. A policy record now carries the policy number, the vehicle type it applies to, and a
line scope; those fields are saved from Extended save revision 40.
`player_t::step_fleet_policies()` evaluates automatic policies on a fixed 128-step phase. The
least-busy depot rule sets a due [Consist](../../glossary.md)'s home depot to the suitable depot
on its line with the fewest waiting jobs. The retirement rule holds matching Consists for a depot.
The Fleet tab's lower right pane lists the four policies for the selected type. Two policies are
toggled by a checkbox in their row, and `fleet_policy_frame_t` edits the settings of the two
policies that have more than one setting. Every edit is sent through `TOOL_FLEET_ACTION`. The
**Preview now...** control in the Vehicle retirement editor evaluates its rule: Advise mode opens an
alert with a **Review plan...** button, and Draft mode opens the plan table with the matching Consists.
The saved policy log is shown by `fleet_policy_log_frame_t`.

## Policy shape

A policy is a visible rule with four parts:

- a **trigger**, which is a real event or state;
- a **scope**, which is the set of Consists, types, lines or depots the policy may act on;
- an **action**, which is one of the fleet actions;
- a **reason**, which the policy records whenever it fires.

A policy never makes a hidden decision. It either advises, drafts a plan in the
[Consist plan table](consist-action-list.md), or applies the plan automatically. A policy whose
action is not a plan row, such as the least-busy depot choice, offers only the off and automatic
forms. The three active modes are:

- **Advise**: show an alert with the reason and a **Review plan...** button.
- **Draft**: place the plan in the Consist plan table for review; the player confirms it.
- **Automatic**: apply the plan in the simulation step and record it in the policy log. This is
  opt-in for each policy.

The editor for a policy with settings states the rule in plain language with the player's values
filled in. Every value is a real quantity: a date, a counter, a queue length, a cost, an age or a
stock count. There is no hidden score. Ties are broken by a stated rule, such as schedule order or
the lowest Consist id, so the same state always gives the same result.

## Type and line scope

Each `player_t::fleet_policy_t` entry is a **policy record**. A policy record has two scope fields.
`fleet_policy_t::type_name` names the vehicle type that the record applies to. An empty name is the global default; a non-empty name is a per-type record and
takes precedence over the global default for that type. `fleet_policy_t::all_lines` selects the
line scope: when it is set, the policy applies to every line; when it is clear,
`fleet_policy_t::line_ids` holds the ids of the lines it applies to. A per-type record with a
matching line id is the most specific record, followed by a per-type record for every line, then a
global record for the matching line, then a global record for every line.
`player_t::find_fleet_policy()` performs the lookup in that order.

The Fleet tab always edits the record for the selected type. If no per-type record exists, the pane
shows the global default and the first edit creates a per-type copy of it. A global record is
therefore a default for types that have no record, not a rule that keeps applying after a type has
its own record. `player_t::step_fleet_policies()` skips a global record for any type that has a
per-type record, so turning a per-type policy off really turns it off for that type.

The **Applies to** button in a policy row opens `fleet_picker_frame_t` with the line
`fleet_picker_model_t` in multi-select mode. The dialogue has the usual waytype tab strip, lists
the player's lines for the active waytype, and highlights every line that the policy currently
covers. Ctrl+click toggles one line, Shift+click selects a range, and a plain click selects one
line. The **All lines** row is the universal scope; selecting it deselects the individual lines.
While **Show all** is clear, the picker lists only the lines whose Consists contain the policy's
vehicle type; ticking **Show all** adds the other lines of the active waytype to the list,
greyed out and not selectable. The picker's sizing and selection preservation are in
[fleet management: interface](interface.md#picker-window-behaviour). **Save** sends the whole
policy record through `TOOL_FLEET_ACTION`, so the line
scope changes on every peer.

## 1. Least-busy depot maintenance (approved)

**Trigger:** a Consist is due for routine maintenance or an overhaul, its line has at least two
Consists, and the line's schedule contains a suitable depot.

**Data:** `depot_t::count_in_progress_depot_jobs()`, the length of
`depot_t::get_maintenance_queue()`, and the depot's
`building_desc_t::get_max_vehicles_under_maintenance()` capacity.

**Action:** set the Consist's home depot to the suitable depot on its line with the fewest waiting
jobs, ties by schedule order. The policy handles one due Consist per line on each policy step; later
steps handle the other due Consists. The policy respects `simline_t::max_convoys_at_depot`: a depot
at the line's limit is skipped. The Consist still travels normally; nothing is teleported.

**Why it is predictable:** the queue counts, the capacity and the chosen depot are recorded in the
policy log. There is no score.

**Modes:** off or automatic. The policy has no preview because the choice is a home depot change
rather than a Consist plan row.

## 2. Replacement stock preference (approved)

This is a standing preference rather than an event-driven policy. It decides which vehicle the game
takes when a replacement or a Depot Consist Order needs one.

**Directions:**

- **Stock first** (the default): take the oldest matching loose stock from the depot first, and buy
  new only when none is available. The existing replacement already searches the depot through the
  file-local `find_replacement_vehicle()` in `simconvoi.cc`, under the Depot Assembly availability
  rules, when `replace_data_t::get_allow_using_existing_vehicles()` is true [CODE].
- **New first**: buy new even when matching stock exists, leaving the stock for another use.
  This sets the replacement's `allow_using_existing_vehicles` to false.

**Scope:** a company default, with a per-plan override in the Consist plan table. The preview shows
how many target vehicles come from stock, how many are bought new, and the delivery cost for stock
taken from another depot. **New first** changes only whether depot stock is used. In-place upgrades
are governed by the replacement's retention and upgrade settings, so a player who wants genuinely
new vehicles also disables the in-place upgrade.

**Why it is predictable:** the split and the cost are shown before the plan is confirmed. There is
no hidden preference.

## 3. Vehicle retirement (approved)

The policy retires or replaces vehicles when their condition or their type's life reaches a
player-set state. It is not limited to the type retirement date.

**Trigger groups.** The policy fires when every enabled group matches. Within a group the player
chooses **any** or **all** of the enabled conditions.

- **Group A: Type retirement.** The vehicle's type is within N months of its retirement date
  (`vehicle_desc_t::get_retire_year_month()`). The group is optional.
- **Group B: Service state.** Routine maintenance is due (`vehicle_t::is_maintenance_needed()`), an
  overhaul is due (`vehicle_t::is_overhaul_due()`), or both. The player chooses any or all. The
  group is optional.
- **Group C: Condition.** Availability is below X percent (`vehicle_t::get_availability()`), total
  mileage is above Y kilometres (`vehicle_t::get_km_since_new()`), or both. The player chooses any
  or all. The group is optional.

At least one group must be enabled. The player's example, "the next overhaul or maintenance is due
and the vehicle is over X total kilometres or below Y percent availability", is Group B with **any**
(overhaul or maintenance) and Group C with **any** (mileage or availability). Group A is left off.

**Action:** the policy's Preview now... control drafts a plan for each matching Consist. Automatic mode
either sets a replacement recipe for **Replace**, or sends the Consist to a depot and stops it
loading. The player chooses between these two actions and, for **Replace**, the replacement type in
the policy.

**Exclusions:** a vehicle with a depot job is skipped, because it is already being worked on. A
vehicle in a Consist that is already in a depot is included, because it can be retired there. The
reason names the matching vehicle, the group and the measured value against the threshold.

**Why it is predictable:** every condition is a real measured value, the groups have a stated
any/all rule, and the drafted plan shows the affected Consists and vehicles.

**Modes:** advise, draft or automatic.

## 4. Overhaul, upgrade or replace (approved)

**Trigger:** a vehicle is due for an overhaul.

**Options compared:**

- **Overhaul**: `vehicle_t::get_overhaul_cost()` and the overhaul wait.
- **Upgrade in place**: when `vehicle_desc_t::get_upgrades_count()` is above zero and the target
  upgrade is available, `vehicle_desc_t::get_upgrade_price()` and the overhaul-equivalent wait.
  This is the existing in-place upgrade path in `convoi_t::replace_now()` [CODE `simconvoi.cc`].
- **Replace**: the player-chosen replacement type's `vehicle_desc_t::get_value()` less the old
  vehicle's `vehicle_t::calc_scrap_value()` or `vehicle_t::calc_sale_value()`.

The in-place upgrade uses the existing `convoi_t::replace_now()` path and therefore requires the
disposal choice to be something other than Retain, as the replacement window does. The policy
leaves the default Scrap choice in place when it sets an upgrade recipe.

**Policy options:**

- **Always overhaul**: take no special action; the normal depot visit overhauls the vehicle.
- **Upgrade in place if available**: set an in-place upgrade recipe whenever an upgrade exists.
- **Replace if the overhaul costs more than the vehicle's value**: compare
  `get_overhaul_cost()` with the vehicle's current value; set a replacement recipe when the overhaul
  is more expensive.
- **Choose the cheapest option**: compare the overhaul cost, the upgrade price and the replacement
  cost less scrap value, and choose the lowest. Equal costs follow the order in which the options are
  listed.

The policy does not choose the replacement type. The player sets it, and the policy only uses it.

**Why it is predictable:** the comparison is a set of real money and time figures. The policy
records which option it chose and why.

**Modes:** off or automatic. Automatic replacement is the most consequential, so the editor offers
it only through the **Apply this rule automatically** checkbox.

## 5. Depot backlog alert (baseline, not a policy)

The depot backlog is always reported. The Depot List names a depot whose waiting jobs exceed its
maintenance capacity, with the waiting count, the capacity and the least busy suitable alternative
on the affected lines. The Fleet Management window's Maintenance tab shows the same counts and
flag. The alert is not configurable and is not a policy. It is recorded in
[fleet management: interface](interface.md#depot-list-changes).

## 6. Cascade chain (part of the cascade feature, not a policy)

A cascade must let the player specify the chain from the outset. The chain is an ordered list of
steps, each with a source line, a target composition or type, a receiving depot and a recipient
line. The player defines the chain before filling in the per-Consist actions; the depot flow check
validates the chain; the Consist plan table then shows the per-Consist detail within each step.

The chain is described in [fleet management: cascade](cascade.md#cascade-chain). A later policy may
reuse a saved chain to draft the next cascade automatically, but the manual chain is part of the
cascade feature itself and is not a policy.

## Type policy pane

The lower half of the Fleet tab's right pane has one row for each of the four policies. Each row
has the policy name, an **Applies to** button, its current setting and a control. The one-sentence
description of what the rule does is the tooltip of the policy name, not a label beside it, so the
scope and setting controls have room. The **Current setting** header's tooltip states that the
checkbox or the **Configure...** button on the same row changes it. The four descriptions are:

- Least-busy depot maintenance: "Sets the home depot of a due Consist to the least-busy suitable depot on its line."
- Replacement stock preference: "Chooses whether replacements use depot stock or new vehicles."
- Vehicle retirement: "Retires or replaces vehicles that pass the chosen age, mileage or availability limits."
- Overhaul, upgrade or replace: "Chooses between an overhaul, an in-place upgrade and a replacement."

The **Least-busy depot maintenance** row has the checkbox **Automatic**. Ticking it stores
`mode_automatic` with `least_busy_depot = 1` and `automatic_confirmed = 1`; clearing it stores
`mode_off` and `least_busy_depot = 0`. The **Current setting** column shows **Off** or
**Automatic**, matching the checkbox label. The checkbox tooltip states that the selected line
scope is kept when the policy is turned off and on.

The **Replacement stock preference** row has the checkbox **Buy new first**. Ticking it stores
`mode_automatic` with `prefer_new_stock = 1` and `automatic_confirmed = 1`; clearing it stores
`mode_off` and `prefer_new_stock = 0`. The **Current setting** column shows **Stock first** when
the box is clear and **New first** when it is ticked. Stock first is the default replacement
behaviour.

Both rows send `TOOL_FLEET_ACTION` when the checkbox changes; neither has a separate Save step.
The record that the action sends names the selected type, so the change applies to that type only.
The **Applies to** button in either row opens the line-scope dialogue described under
[Type and line scope](#type-and-line-scope).

The **Configure...** button opens `fleet_policy_frame_t` for Vehicle retirement or Overhaul, upgrade
or replace. The editor is built for one policy: it shows the policy name, a plain-language
description and only the settings that policy uses. Every editor has a live **Policy summary** that
restates the rule with the current values, a **Save** button that sends `TOOL_FLEET_ACTION`, and a
**Cancel** button.

- **Vehicle retirement** shows the three condition groups, the action and the mode. The type group
  is `retirement_type_months_enabled` and `retirement_type_months`; the service group is
  `service_maintenance`, `service_overhaul` and `service_any`; the condition group is
  `condition_availability`, `availability_threshold`, `condition_mileage`, `mileage_threshold` and
  `condition_any`. The two action buttons (**Replace vehicles** and **Send to a depot**) store
  `action_replace` or `action_retire` in `retirement_action`; `action_retire` is presented as
  **Send to a depot** because
  `player_t::step_fleet_policies` holds the Consist at a depot for every
  disposal action. The mode buttons store `mode_off`, `mode_advise`, `mode_draft` or
  `mode_automatic`; **Advise** and **Draft** act only when **Preview now...** is pressed. **Automatic**
  requires the confirmation checkbox before the editor saves.
- **Overhaul, upgrade or replace** stores `overhaul_option` and, for the two options that need one,
  the replacement type. The four overhaul choices are mutually exclusive buttons. **Apply this rule
  automatically** stores `mode_automatic` with `automatic_confirmed = 1`; clearing it stores
  `mode_off`.

The replacement vehicle type is chosen with a `fleet_selector_t` whose button opens
`fleet_picker_frame_t` with the vehicle-type model; the selector shows the type's image and name,
and the picker has a
**No type selected** row. The picker omits types for which `vehicle_desc_t::is_obsolete()` is true
at the current month, except for the type already saved in the policy, so that a saved policy
keeps its target.

The **Policy log...** button at the bottom of the pane opens `fleet_policy_log_frame_t`. Its table
has the header **Month**, **Policy**, **Reason**, **Result** and **Affected**. It lists the last runs
newest first with the month, the policy, the reason stated by the policy, the result and the number
of affected Consists or vehicles. The number of retained entries is the same small bound as the
Disposal record. An empty log shows "No policy runs recorded." The log window replaces the log that
the removed Policies tab held.

## What not to automate

- Choosing the replacement type. The player names it in the policy.
- Scrapping or listing vehicles without review, unless the player explicitly selects the automatic
  mode for that policy.
- Buying new when matching stock exists, unless the player ticks **Buy new first**.
- Overriding a manual order on a Consist.
- Acting on a Consist outside the policy's stated scope.
- Any hidden suitability or efficiency score.

## Synchronisation and persistence

Policy definitions are per-player saved state. **Advise** and **Draft** are UI-only: the policy
produces a plan for the player to confirm, and the confirmed plan is an ordinary tool command. An
**Automatic** policy runs in the simulation step, on every peer, from the same saved policy and
state, so it must be deterministic and independent of the active player's client or window state.
The policy log records the last actions and their reasons, with the same save treatment as the
Disposal record.

The policy number, type name, all-lines flag and line-id list are written at the end of each
`fleet_policy_t` record from Extended save revision 40. A save made before revision 40 has only the
four global records, and the loader assigns their policy numbers from their index and gives them an
empty type name and an all-lines scope. The save revision is in `simversion.h`; the serialisation
rules are in [savegame versioning](../../savegame-versioning.md). Every edit travels through
`TOOL_FLEET_ACTION` action 11, whose parameter carries the policy number, the type name, the
all-lines flag and the comma-separated line ids, so every peer writes the same record.

## Open questions

- Should the policy log be part of the saved Disposal record or a separate per-player record?
- Should **Vehicle retirement** act on the whole Consist or only on the matching vehicles when a
  Consist contains a mix? The proposal drafts a plan for the Consist, and the player decides the
  scope in the plan.
- Should **Overhaul, upgrade or replace** include the vehicle's remaining life or availability in
  the comparison, or only money and time?
- Should **Overhaul, upgrade or replace** offer **Advise** and **Draft** modes, as **Vehicle
  retirement** does? `fleet_policy_frame_t` currently offers off and automatic only.
- Should an automatic policy that would scrap a vehicle require a second confirmation, even in
  automatic mode?
