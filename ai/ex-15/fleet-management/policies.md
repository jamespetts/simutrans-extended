---
status: draft
verified: ex-15 working tree (2026-12-03; saved definitions, automatic rules and policy editor implemented)
---
# Fleet management: policies

Parent: [fleet management](../fleet-management.md). This document defines the approved user-set
policies for fleet management. Policies 1 to 4 are approved with the amendments recorded below.
The depot backlog alert is a baseline feature, not a policy. The cascade chain is a requirement of
the cascade feature itself, not a policy. `[CODE]` is verified against the checked-out code;
`[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

Four `player_t::fleet_policy_t` definitions and a bounded policy log are saved from Extended save
revision 29. `player_t::step_fleet_policies()` evaluates automatic policies on a fixed 128-step
phase. The least-busy depot rule sets a due Consist's home depot to the suitable depot on its line
with the fewest waiting jobs. The retirement rule holds matching Consists for a depot. The Policies
page lists the definitions and log, and `fleet_policy_frame_t` edits the mode, thresholds and
condition choices through `TOOL_FLEET_ACTION`. Its Run now control evaluates a policy: Advise mode
opens an alert with a Review plan button, and Draft mode opens the plan table with the matching
Consists.

## Policy shape

A policy is a visible rule with four parts:

- a **trigger**, which is a real event or state;
- a **scope**, which is the set of Consists, types, lines or depots the policy may act on;
- an **action**, which is one of the fleet actions;
- a **reason**, which the policy records whenever it fires.

A policy never makes a hidden decision. It either advises, drafts a plan in the
[Consist plan table](consist-action-list.md), or applies the plan automatically. A policy whose
action is not a plan row, such as the least-busy depot choice, offers only the advise and automatic
forms. A policy can also be switched **Off**. The three active modes are:

- **Advise**: show an alert with the reason and a **Review plan** button.
- **Draft**: place the plan in the Consist plan table for review; the player confirms it.
- **Automatic**: apply the plan in the simulation step and record it in the policy log. This is
  opt-in for each policy.

The policy editor states the rule in one sentence with the player's values filled in. Every value
is a real quantity: a date, a counter, a queue length, a cost, an age or a stock count. There is no
hidden score. Ties are broken by a stated rule, such as schedule order or the lowest Consist id, so
the same state always gives the same result.

## 1. Least-busy depot maintenance (approved)

**Trigger:** a Consist is due for routine maintenance or an overhaul, and its line has more than one
suitable depot on its schedule.

**Data:** `depot_t::count_in_progress_depot_jobs()`, the length of
`depot_t::get_maintenance_queue()`, and the depot's
`building_desc_t::get_max_vehicles_under_maintenance()` capacity.

**Action:** set the Consist's next depot target to the suitable depot with the fewest waiting jobs,
ties by schedule order. The policy respects `simline_t::max_convoys_at_depot`: a depot at the
line's limit is skipped. The Consist still travels normally; nothing is teleported.

**Why it is predictable:** the queue counts, the capacity and the chosen depot are shown. There is
no score. A line with one suitable depot has no choice and the policy does nothing.

**Modes:** advise or automatic. The action is a depot target, not a plan row, so it has no draft
step.

## 2. Stock before new, or new before stock (approved)

This is a standing preference rather than an event-driven policy. It decides which vehicle the game
takes when a replacement or a Depot Consist Order needs one.

**Directions:**

- **Prefer existing stock** (the current default): take the oldest matching loose stock from the
  depot first, and buy new only when none is available. The existing replacement already searches
  the depot through `depot_t::find_oldest_newest()` when
  `replace_data_t::get_allow_using_existing_vehicles()` is true [CODE `simconvoi.cc`].
- **Prefer new stock**: buy new even when matching stock exists, leaving the stock for another use.
  This is the converse that the approval asks for. It sets the replacement's
  `allow_using_existing_vehicles` to false.

**Scope:** a company default, with a per-plan override in the Consist plan table. The preview shows
how many target vehicles come from stock, how many are bought new, and the delivery cost for stock
taken from another depot. The converse changes only whether depot stock is used. In-place upgrades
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

**Action:** the policy's Run now control drafts a plan for each matching Consist. Automatic mode
sets a replacement recipe for **Replace** or holds the Consist at a depot for **Retire to depot**,
**Scrap** and **List for sale**; the player chooses the action and the replacement type in the
policy.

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

The in-place upgrade uses the existing `convoi_t::replace_now()` path and therefore requires
`replace_data_t::get_retain_in_depot()` to be false, as the replacement window does. The policy
sets that option when it drafts an upgrade.

**Policy modes:**

- **Prefer overhaul**: take no special action; the normal depot visit overhauls the vehicle.
- **Upgrade if available**: set an in-place upgrade recipe whenever an upgrade exists.
- **Replace when the overhaul costs more than the vehicle is worth**: compare
  `get_overhaul_cost()` with the vehicle's current value; set a replacement recipe when the overhaul
  is more expensive.
- **Best value**: compare the overhaul cost, the upgrade price and the replacement cost less scrap
  value, and choose the lowest. Equal costs follow the order in which the options are listed.

The policy does not choose the replacement type. The player sets it, and the policy only uses it.

**Why it is predictable:** the comparison is a set of real money and time figures. The policy
records which option it chose and why.

**Modes:** advise, draft or automatic. Automatic replacement is the most consequential, so the
editor offers it only with an explicit confirmation.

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

## Policies tab

The tab has a policy table and a policy log. Each policy row has the policy name, a one-sentence
description of what the rule does, its mode (**Off**, **Advise**, **Draft** or **Automatic**) and a
**Configure** button. The four descriptions are:

- Least-busy depot maintenance: "Sends each maintenance job to the depot with the shortest queue."
- Stock before new: "Uses matching loose vehicles before buying new ones."
- Vehicle retirement: "Retires or replaces vehicles that pass the chosen age, mileage or availability limits."
- Overhaul, upgrade or replace: "Chooses between an overhaul, an in-place upgrade and a replacement."

The **Configure** button opens `fleet_policy_frame_t`, which edits the mode, replacement type,
thresholds and condition choices and states the enabled conditions in one sentence. Its **Run now**
button evaluates the rule against the current world: **Advise** opens an alert with a **Review
plan** button, and **Draft** opens the matching Consists in `fleet_plan_frame_t`. An **Automatic**
policy applies its rules in the simulation step and appends a line to the policy log.

The policy log table follows the policy table under its own header **Month**, **Policy**, **Reason**,
**Result** and **Affected**. It lists the last runs newest first with the month, the policy, the
reason stated by the policy, the result and the number of affected Consists or vehicles. The number
of retained entries is the same small bound as the Disposal record. An empty log shows "No policy
runs recorded."

## What not to automate

- Choosing the replacement type. The player names it in the policy.
- Scrapping or listing vehicles without review, unless the player explicitly selects the automatic
  mode for that policy.
- Buying new when matching stock exists, unless the player selects **Prefer new stock**.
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

## Open questions

- Should the policy log be part of the saved Disposal record or a separate per-player record?
- Should **Vehicle retirement** act on the whole Consist or only on the matching vehicles when a
  Consist contains a mix? The proposal drafts a plan for the Consist, and the player decides the
  scope in the plan.
- Should **Overhaul, upgrade or replace** include the vehicle's remaining life or availability in
  the comparison, or only money and time?
- Should an automatic policy that would scrap a vehicle require a second confirmation, even in
  automatic mode?
