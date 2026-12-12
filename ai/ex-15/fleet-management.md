---
status: draft
verified: ex-15 @ 3a6bf6293c plus working-tree Fleet Management summary (2026-12-12 working tree): immediate List all for sale and Mothball stored actions, action-specific dialogues for the remaining actions and the shared policy line picker
---
# ex-15: fleet management

**Covers:** the design for a fleet management window, the renames of the existing Vehicle List to
Consist List and the Available Vehicle List to Vehicle catalogue, the extension of the Depot List,
fleet-wide type substitution, cascades, disposal records, user-set fleet policies, the consolidation
of the vehicle replacement window into the fleet management window, and the depot identity change.
The Fleet Management window is a primary window opened by the toolbar button and shortcut N. It has
the Fleet, Maintenance, Lines and Disposals tabs, a saved disposal record and saved per-type policy
definitions, a fleet-wide substitution tool, release to pool, and generated depot identities. The
Fleet tab's right pane holds the selected type's details above and its four policies below, with
the fleet action buttons at the bottom. The Replace window and its `replace_data_t` records use
Extended save revision 39; the policy type and line scope use revision 40. The Replace action
opens the graphical Replace window as its own window, with side-by-side previews of the current
Consist and the replacement, each with coupling colours, upgrade markers, counts and a tile
occupancy bar. Two tabs provide the per-Consist type mapping and whole-composition editing with
`gui_convoy_assembler_t`. The type is chosen by clicking a vehicle in the current preview; a
compulsory coupled set is highlighted and replaced as one group. The scope choices are This
consist, All lines, Specific line and Specific consist, the line and consist choices using
separate chooser dialogues. The window has five timing choices, Retain/Put up for sale/Scrap
disposal options, second-hand purchases, the home depot option with its name and position, and
Clear and Reinstate current consist for the composition. List all for sale and Mothball stored
act immediately on loose vehicles (vehicles in a depot that belong to no Consist), with the
affected count in their button tooltips; the
other actions open an action-specific dialogue that states what changes, what is affected and
what it costs. The Consist plan table holds ordered steps with one action per Consist and checks
the depot flow between steps. The lower half of the Fleet tab's right pane toggles two policies with
a checkbox control in their row, opens `fleet_policy_frame_t` for the two policies with further
settings, and opens the shared line picker (`fleet_picker_frame_t`) to choose whether each policy
applies to every line or to selected lines. The policy log is a separate
`fleet_policy_log_frame_t` window. The editor's
Preview now... control gives advice or places a draft plan into the table. `replace_frame_t` consumes a
saved record and destroys itself. Plans are one-shot and are not saved, so this part of the
feature is functionally incomplete; the replacement window is
removed unconditionally.

Read this before implementing the fleet management window, a fleet-wide substitution, a cascade,
a fleet policy, the Consist List or Vehicle catalogue renames, the replacement window consolidation,
or the depot identity change. The information architecture is in
[fleet management: interface](fleet-management/interface.md); the Fleet Status model and the depot
job type field are in [fleet management: fleet status](fleet-management/fleet-status.md); the
replacement window consolidation is in
[fleet management: replace window migration](fleet-management/replace-window-migration.md); the
cascade rules are in [fleet management: cascade](fleet-management/cascade.md); the user-set policies
are in [fleet management: policies](fleet-management/policies.md); costs and the
disposal record are in [fleet management: costs and disposals](fleet-management/costs-and-disposals.md);
the depot naming change is in [fleet management: depot identity](fleet-management/depot-identity.md);
the execution rules, implementation order and open questions are in
[fleet management: execution and plan](fleet-management/execution-and-plan.md).

Related designs: [depot consist formation](depot-consist-formation.md) (Depot Consist Orders, the
Target Fleet Size and the Line Management Fleet tab), [economy and vehicles](economy-and-vehicles.md)
(vehicle maintenance, overhauls and the second-hand market), [gui](../gui.md) (window mechanics and
the vehicle specification) and [vehicles and consists](../vehicles-and-convoys.md) (the Consist and
vehicle model).

Tags: `[CODE]` is verified against the checked-out code. `[PROPOSED]` is planned behaviour.
`[OPEN]` is a question that needs a user decision.

## Purpose

Each existing window shows one level of a company's vehicles. The Consist List
(`gui/convoi_frame.cc`, source string `cl_title`) shows one row per Consist. The Line Management
window (`gui/schedule_list.cc`) shows the Consists of one line. The Depot List
(`gui/depotlist_frame.cc`) shows one row per depot. The Depot stock window
(`depot_stock_frame_t` in `gui/depot_frame.cc`) shows the loose vehicles and the maintenance queue
of one depot. The Vehicle catalogue (`gui/vehiclelist_frame.cc`, source string `vh_title`) shows the
vehicle types that the pakset offers for purchase.

No window shows the vehicles that the company owns grouped by type across the whole company, with
their states, the lines that use them and the depots that maintain them. The fleet management
window supplies that view. It is a primary window at the same level as the Line Management window.
It does not replace the Consist List, the Line Management window, the Depot List or the Depot stock
window.

The existing Vehicle List window is renamed to **Consist List** (the source string `cl_title`) so
that the two windows divide the work by object: the Consist List manages Consists as operational
units, and the fleet management window manages the vehicles that Consists and depots contain. The
existing Available Vehicle List is renamed to **Vehicle catalogue** (the source string `vh_title`),
which describes it as the catalogue of vehicle types that the pakset offers, rather than a list of
the vehicles that the player owns.

The existing vehicle replacement window (`gui/replace_frame.cc`) is replaced by the fleet
management window's Fleet Substitution dialogue. The replacement data and its timing rules are
unchanged; only the authoring window moves. The mapping is in
[fleet management: replace window migration](fleet-management/replace-window-migration.md).

## Terms

- **Consist** is the object represented by `convoi_t`: the coupled formation that has a schedule,
  a line membership, a name and a state. The term and its relation to the historic name Convoy are
  defined in [vehicles and consists](../vehicles-and-convoys.md).
- **Depot Consist Order** is the `consist_order_t` stored for a depot schedule entry. It describes
  the Consist that is to leave the depot. The data model, the assembly rules and the Target Fleet
  Size are in [depot consist formation](depot-consist-formation.md).
- **Fleet** is every vehicle owned by one player, wherever it is: in a Consist, loose in a depot
  (`depot_t::get_vehicle_list()`), or listed on the second-hand market (`second_hand_market_t`).
- **Fleet Type** is one `vehicle_desc_t` of which the player owns at least one vehicle.
- **Fleet Item** is one `vehicle_t`.
- **Fleet Status** is the single value from the closed set in
  [fleet management: fleet status](fleet-management/fleet-status.md) that describes one Fleet Item.
- **Fleet Substitution** is a rule that replaces one Fleet Type (the source type) with another (the
  target type), or removes it, in every in-scope place where the source type is used or required.
- **Cascade** is an ordered list of Fleet Substitutions, each with its own scope, authored as one
  plan so that vehicles that one step removes from service can supply a later step.
- **Release to pool** is the action that sends a Consist to a depot, decomposes it into the Depot
  Vehicle Pool, and sets the recipient of its vehicles to a named line, without replacing anything.
- **Disposal** is the removal of a Fleet Item from the Fleet. It has three outcomes:
  **scrap** disposes of the vehicle for `vehicle_t::calc_scrap_value()`; **refund** returns a
  refundable second-hand vehicle to its seller; **listing** offers a loose vehicle on the
  second-hand market for another company to buy. A listing needs another company, so the listing
  actions are available only in a multiplayer game. The umbrella term is used only where all three
  outcomes are possible; an action that means one of them names that outcome.
- **Disposal record** is one entry in the list of recent disposals.
- **Required Fleet** is the set of Fleet Types and counts that the line schedules and their Depot
  Consist Orders require.
- **Depot identity** is a depot's own name, as opposed to its building type name. The building
  type name is the name of the building descriptor, for example `Rail depot (electric)`.

## Fleet inventory

The fleet management window derives the Fleet from three sources:

- `welt->convoys()` for every Fleet Item in a Consist;
- `depot_t::get_depot_list()` followed by `depot_t::get_vehicle_list()` for every loose Fleet Item;
- `welt->get_second_hand_market()->get_listings()` for every Fleet Item for sale.

The window selects the entries whose owner is the active player, groups the Fleet Items by
`vehicle_t::get_desc()`, and counts the Fleet Statuses. The three sources are exclusive, because a
Fleet Item leaves one source when it enters another: a decomposed Consist's vehicles leave the
Consist and join `depot_t::get_vehicle_list()`, and a listed vehicle leaves the depot list for the
market [CODE `simdepot.cc`; `convoi_t::replace_now()`]. Counts are derived on each refresh; they are
not stored. The window recomputes the inventory at most once per second while it is open, as the
Line Management Fleet tab does for its depot blocks [CODE `gui/schedule_list.cc`].

The Fleet has no per-vehicle identifier: `vehicle_t` carries no persistent number [CODE]. The
window must therefore order Fleet Items deterministically for display (Consist id then position in
the Consist, then depot position then position in `depot_t::get_vehicle_list()`) and must not carry
a Fleet Item reference across refreshes.

## Fleet Substitution

A Fleet Substitution changes one Fleet Type into another wherever the player chooses. It has these
parts:

- the **source type** A and the **target type** B, where B may be "nothing" to remove A;
- a **scope**: the whole company, a set of lines, a set of depots, or a set of Consists;
- the **surfaces** to change: running Consists, depot stock and Depot Consist Orders;
- a **disposal** for the A vehicles that leave service: retain them in the depot, scrap them, or
  list them for sale in a multiplayer game;
- a **timing** for running Consists: at the next maintenance visit, at the next overhaul visit,
  or immediately.

### Running Consists

For each in-scope Consist that contains A, the action builds a `replace_data_t` whose replacement
list is the Consist's current vehicle list with every A replaced in position by B, and with the A
entries removed when B is "nothing". The action attaches the recipe to the Consist through the
existing replacement path [CODE `dataobj/replace_data.h`; `convoi_t::replace_now()` in
`simconvoi.cc`]. The replacement window's controls move into the Fleet Substitution dialogue, so
there is one authoring surface and one data model.

`convoi_t::replace_now()` already supports a replacement list of a different length from the
current Consist: it reuses matching vehicles that are already coupled, takes matching vehicles
from the depot, upgrades in place, buys new vehicles, and then scraps or retains every remaining
old vehicle [CODE]. Removing A is therefore a replacement with B absent.

The action gives each affected Consist its own recipe with `replace_data_t::clone_for_convoy()`, so
that one Consist's visit does not advance the recipe for another [CODE `dataobj/replace_data.h`].
The graphical Replace window defaults to `replace_data_t::immediate` for every entry point,
including the Consist, line and Fleet tab presets [CODE `open_fleet_substitution()`;
`fleet_management_frame_t::send_action()`]. The action dialogue for the fleet
actions that open one keeps `replace_data_t::on_maintenance` as its default.

### Depot stock

For each in-scope depot, the action applies the disposal to every loose A vehicle:

- **Retain** changes nothing; the vehicles stay in `depot_t::get_vehicle_list()`.
- **Scrap** calls `depot_t::sell_vehicle()`, which scraps the vehicle for
  `vehicle_t::calc_scrap_value()`. For a refundable second-hand vehicle the same method returns the
  vehicle to its seller instead of scrapping it.
- **List for sale** calls `second_hand_market_t::list_vehicle()` for the vehicle's compulsory
  coupled set, as the Depot stock window does. Another company must buy the listing, so this
  surface is available only in a multiplayer game.

Replacing loose stock with B is a separate choice, because the player may want to use existing B
stock rather than buy new. The action offers "replace loose stock where B is available" and
"leave loose stock" [PROPOSED].

### Depot Consist Orders

For each in-scope line schedule, the action edits every Depot Consist Order slot:

- a specific-vehicle alternative that names A becomes B;
- when the slot already contains B as another alternative, the A alternative is removed instead of
  duplicated;
- rule-based and wildcard alternatives are not changed, because they do not name A;
- a slot left with no alternative is removed from the order, and the order is reported as changed
  at that slot [OPEN: whether removing the slot or leaving the order invalid is preferable].

Without this step, a Consist that is re-formed from a Depot Consist Order would reintroduce A after
the running Consists had been converted.

### Compulsory coupled sets

A vehicle type may have compulsory coupling partners, so that a locomotive and its tender must run
together. A substitution that changes one member and not the other produces an invalid Consist.
The Replace type tab highlights the whole set that contains the clicked vehicle and replaces it as
one group, and the tool command uses the same helper, `build_type_replacement_recipe()`, so the
preview and the execution agree [CODE `simdepot.cc`; `fleet_management_frame.cc`;
`simtool.cc`]. The runtime validity check (`convoi_t::check_validity()`) remains the final guard.

### Disposal default and in-place upgrades

A plain Fleet Substitution defaults to Retain, the least destructive and most reversible
disposal choice. Because it retains, `convoi_t::replace_now()` does not upgrade a vehicle in
place; it keeps the removed vehicles and buys any new vehicles. A Cascade step also retains,
because retention supplies the next step. The player can choose Retain, Put up for sale or
Scrap in either case. The reasoning and the control mapping are in
[fleet management: replace window migration](fleet-management/replace-window-migration.md).

### Multi-Consist plan

When the substitution affects more than one Consist, the dialogue lists each Consist with an action:
**Replace**, **Cascade**, **Release to pool**, **Retire to depot** or **Keep**. Retire to depot
sends the Consist to a depot when it is empty and stops it loading, so that the player can scrap or
list its vehicles there; it does not choose the disposal outcome. Release to pool sends the Consist
to a named depot, decomposes it there and sets the recipient of its vehicles to a named line. Release
to pool is approved; the rest of the plan table is presented for approval in
[fleet management: proposed Consist plan table](fleet-management/consist-action-list.md).

## Cascade

A Cascade is an ordered list of Fleet Substitutions. The player defines the chain from the outset:
each step names the source line, the target composition or type, the receiving depot and the
recipient line. The chain is validated before the per-Consist actions are filled in. Each step can
retain the vehicles that it removes, and a later step can use them instead of buying new. The design
checks the depot sets of each step, treats a flow that no shared depot can carry as detached, and
offers either to leave the vehicles in place or to move them to a named receiving depot for the
`vehicle_t::calc_delivery_cost()` charge that the second-hand market uses. A step can also contain
**Release to pool** rows, which free vehicles for a later step without introducing new stock. The
chain, the steps, the depot flow check, the transfer rules and the progress report are in
[fleet management: cascade](fleet-management/cascade.md).

## Policies

The Fleet Management window supports user-set policies: visible rules with a trigger, a scope, an
action and a reason. A policy advises, drafts a plan in the Consist plan table, or applies the plan
automatically. The approved policies are least-busy depot maintenance, replacement stock preference
(stock first or new first), vehicle retirement on a player-set combination of type retirement,
service state, availability and mileage, and overhaul/upgrade/replace. Each policy belongs to one
vehicle type; a global record is the default for types that have no record of their own. A policy
applies either to every line or to a chosen set of lines. The depot backlog alert is a baseline
feature, not a policy. The cascade chain is a requirement of the cascade feature itself. The
policies, their triggers, their modes, their type and line scope and the policy log are in
[fleet management: policies](fleet-management/policies.md).

## Required Fleet

The Lines tab reports, for each line, the vehicles that the line's Depot Consist Orders require.
The calculation is:

- one requirement row for each slot of each Depot Consist Order;
- the number of Consists that will use the order is the line's Target Fleet Size
  (`simline_t::get_target_convoy_count()`) when it is non-zero, and otherwise the number of
  Consists currently assigned to the line;
- the required count for the slot is the number of Consists, because each Consist fills the slot
  once;
- an optional slot contributes to a minimum count (required slots only) and a maximum count (all
  slots);
- a slot whose alternatives name specific types is attributed to those types;
- a rule-based or wildcard slot is reported as "any vehicle matching the rule", with the number of
  owned vehicles that match; it cannot be attributed to one type.

The tab then compares the required count with the owned count, the count available in depots and
the count already in service, and reports the shortfall.

The Target Fleet Size basis is the approved rule. A line with no target therefore aims to keep the
Consists it currently has, and a line with a target aims to reach it.

## Fleet Status

Every Fleet Item has exactly one Fleet Status. The status names, their derivation, and the
`vehicle_t::depot_job_type` field that distinguishes routine maintenance from an overhaul for a
loose vehicle are in [fleet management: fleet status](fleet-management/fleet-status.md). The field
uses existing padding in `vehicle_t`, so it does not increase the in-memory size of a vehicle.

## Costs and disposals

The type detail shows the same cost and interval figures as the depot specification in a compact
two-column table, and the Fleet tab adds the owned value and the monthly fixed maintenance of the
owned fleet. The Disposals tab shows current listings and the recent sold or scrapped vehicles; the
Disposal record is saved with the game. The figures, the record fields and the size bound are in
[fleet management: costs and disposals](fleet-management/costs-and-disposals.md).

## Execution and plan

A fleet action is executed through a tool command and synchronised across peers. The execution
rules, the implementation order and the open questions are in
[fleet management: execution and plan](fleet-management/execution-and-plan.md).
