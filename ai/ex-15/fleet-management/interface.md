---
status: draft
verified: ex-15 @ 6958d933ee plus working-tree policy editor, policy row checkboxes and Consist plan relayout (2026-12-07)
---
# Fleet management: interface

Parent: [fleet management](../fleet-management.md). This document describes the windows, tabs,
columns and action dialogues for the fleet management design. `[CODE]` is verified against the
checked-out tree; `[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

The Fleet Management frame and its five pages are implemented. The Fleet page has the type list,
name, waytype and status filters, the selected type's detail and Fleet Item rows. The four other
pages use the same row component for their lists and show a message when their list is empty. Fleet
actions are chosen from an action selector and opened with its Go button; the action window is
`fleet_action_frame_t`, which carries the target type or composition, line and depot selectors,
timing and transport options, an affected-count and cost preview and warnings, then sends
`TOOL_FLEET_ACTION`. The Maintenance page has Prioritise and Deprioritise buttons; the Policies page
toggles two policies with a checkbox control in their row and opens `fleet_policy_frame_t` for the
two policies with further settings.

## Window set

| Window | Class | One row is | Change |
|---|---|---|---|
| Consist List | `convoi_frame_t` (`gui/convoi_frame.cc`) | one Consist | Renamed from Vehicle List. Content unchanged. |
| Vehicle catalogue | `vehiclelist_frame_t` (`gui/vehiclelist_frame.cc`) | one purchasable vehicle type | Renamed from Available Vehicle List. Content unchanged. |
| Fleet Management | new `fleet_management_frame_t` | one Fleet Type | New primary window. |
| Depot List | `depotlist_frame_t` (`gui/depotlist_frame.cc`) | one depot | Gains maintenance-queue columns. |
| Depot stock | `depot_stock_frame_t` (`gui/depot_frame.cc`) | one loose vehicle or one depot job | Unchanged; opened from the depot window, the Fleet Management window and the Depot List queue summary. |
| Line Management | `schedule_list_gui_t` (`gui/schedule_list.cc`) | one Consist of one line | Unchanged. |
| Replacement window | `replace_frame_t` (`gui/replace_frame.cc`) | one replacement recipe | Removed as an authoring surface; the Fleet Substitution dialogue replaces it. A loader-only class remains for saves made with the window open. |

The Fleet Management window is a per-player singleton, keyed like the Line Management window with
a new magic value `magic_fleet_management + player_nr` [CODE pattern in `simtool-dialogs.h`,
`dialog_lines_t`]. It is opened from a toolbar button and a menu entry, and it is saved and
restored with the other windows through `get_rdwr_id()` and `rdwr()`; the mechanism is in
[gui](../../gui.md#window-persistence-saverestore). It saves its window size, the active tab and
the filter settings. It does not save the selected Fleet Type, because that type may be disposed of
while the window is closed.

The window has five tabs: Fleet, Maintenance, Lines, Disposals and Policies. The Policies tab is
described in [fleet management: policies](policies.md#policies-tab).

## Entry points

The **Replace type** button in the Consist information window (`gui/convoi_info_t.cc`) and the
**Replace vehicles** button in the Line Management window (`bt_replace`, source string
`replace_line_convoys`, in `gui/schedule_list.cc`) open the Fleet Management window instead of a
separate replacement dialogue, with a Fleet Substitution preset for the Consist or line that the
player started from.
When the Fleet Management window is already open, the existing window comes to the front, switches
to the Fleet tab and opens the substitution dialogue with the new preset rather than creating a
second window. The mapping of every old control and the preset contents are in
[fleet management: replace window migration](replace-window-migration.md).

A Consist that already carries a `replace_data_t` shows an indicator in the Fleet tab's expanded
row. The Consist information window's **Replace type** button already reads **Replacing** when the
recipe is set [CODE `gui/convoi_info_t.cc`]. Selecting the indicator opens the same substitution
dialogue with the recipe loaded, so an old replacement can be inspected, edited or cleared.

## Shared layout

The window uses the existing table and tab layout: a `gui_tab_panel_t` with one page per tab, the
theme margins `D_MARGIN_LEFT`, `D_MARGIN_RIGHT` and `D_V_SPACE`, and the existing compact header
component `gui_table_header_t`. Counts use `gui_label_buf_t` with the theme colours. A status
count of zero uses `SYSCOL_TEXT_INACTIVE`. A count that needs attention uses the same colour that
the Depot stock state box uses for that state [CODE `gui/depot_frame.cc`].

The window is resizable in both directions. The Fleet and Lines tabs split into a left list and a
right detail pane. The left pane keeps the width that its columns need; the detail pane takes the
spare width. The list and the detail each scroll vertically. The Maintenance, Disposals and Policies
tabs use the full width.

## Fleet tab

The Fleet page has two panes. The left pane lists the active player's Fleet Types and the right pane shows the selected type's detail. The left pane is filtered by a name filter, a waytype tab strip (`gui_waytype_tab_panel_t`) and a status filter. Its columns are:

| Column | Value |
|---|---|
| Type | The vehicle's base side-view image and the translated `vehicle_desc_t` name. |
| Owned | The number of Fleet Items of the type. |
| In service | Fleet Items with Fleet Status **In service**. |
| Attention | The number of Fleet Items for which `vehicle_t::is_maintenance_needed()` or `vehicle_t::is_overhaul_due()` is true, in the critical colour when above zero. |
| Cost/month | The sum of `world()->calc_adjusted_monthly_figure(vehicle_t::get_fixed_cost(world()))` over the Fleet Items. |

The header row and the data rows use the same fixed widths: Type 220 pixels, Owned 60, In service 70, Attention 90 and Cost/month 90. The Attention header carries the explanation "Vehicles due for maintenance or an overhaul" as a tooltip. A player with no vehicles sees an empty list.

### Type detail

Selecting a type fills the right pane. The pane scrolls vertically and contains, in order:

- The type name.
- A plain-language count of where its vehicles are, for example "7 owned: 6 in service, 1 stored".
- A **Fleet status** table with one row for each Fleet Status and its count. A count of zero is shown in the inactive colour.
- **Lines** and **Depots** labels that name the lines and depots that use the type, or "none".
- **Owned value** (`Owned` multiplied by `vehicle_desc_t::get_value()`), **Monthly fixed cost**, **Average age** and **Upgrade**. The Upgrade value names the target type and the number of owned vehicles when `vehicle_desc_t::get_upgrades_count()` is above zero [CODE `vehicle_t::get_auto_upgrade()`].
- A **Vehicles** table with one row per Fleet Item: Where (the Consist name, or the depot identity when loose), Fleet status, Age, Odometer, Since overhaul and Job. The Job column is empty when the Fleet Item has no depot job.
- A **Show specification** toggle and the compact specification table from
  `fleet_management_frame_t::fill_type_spec`: price, maintenance per km, fixed maintenance per month, fuel, staff, overhaul, availability, range, speed, weight, power and one row per traction mode.

The detail pane does not use `gui_vehicle_spec_t`, because that component's empty state carries the depot window's specification/livery switch and its coupling and availability legend.

### Actions

Three buttons sit under the type list: **Replace...**, **Send to depot** and **Scrap...**. A **More actions:** selector and its **Go** button list the remaining eight actions: **Cascade...**, **Withdraw all**, **List all for sale**, **Retire all**, **Release to pool**, **Mothball stored**, **Overhaul due** and **Upgrade where possible**. The buttons and the selector are disabled until a type is selected.

- **Replace...** opens a Fleet Substitution with the selected type as the source. This is the same dialogue that the Consist information **Replace type** and Line Management **Replace vehicles** buttons open, with a different preset scope.
- **Cascade...** opens the Consist plan table with the chain editor at the top. The selected type presets the first step; the player adds the remaining steps and the receiving depots before filling in the per-Consist actions.
- **Send to depot** sends every Consist that contains the type to a depot without holding it.
- **Scrap...** sends every Consist that contains the type to a depot and scraps the type on arrival; loose vehicles of the type are scrapped immediately.
- **Withdraw all** sends every Consist that contains the type to a depot and holds it there, without disposing of the vehicles.
- **List all for sale** lists loose vehicles of the type on the second-hand market. It is available only in a multiplayer game and only when at least one loose vehicle of the type exists; a Consist must be sent to a depot first.
- **Retire all** sends every Consist that contains the type to a depot when it is empty and stops it loading, without choosing a disposal outcome.
- **Release to pool** sends every Consist that contains the type to a named depot, decomposes it there and sets the recipient of its vehicles to a named line.
- **Mothball stored** mothballs every loose Fleet Item of the type in the scope.
- **Overhaul due** sends every Consist that contains a Fleet Item of the type that is due for an overhaul to a depot, and prioritises the resulting depot jobs.
- **Upgrade where possible** orders an in-place upgrade for every Fleet Item that has one; the upgrade is applied at the Fleet Item's next depot visit.

An action that is impossible for the selection is planned to be disabled, with a tooltip that names the reason, for example "The selected type is not stored loose in any depot" [PROPOSED].

## Action dialogue

Every fleet action opens one dialogue before it changes anything. The dialogue has three modes:
**By type**, which maps one source type to one target type; **By composition**, which applies an
ordered vehicle list to the selected Consist; and **Line composition**, which applies the same list
to every Consist of a line. The composition editor is `gui_convoy_assembler_t`. Above it the
current Consist is shown as side-view images with coupling-validity colours, upgrade markers, the
vehicle count, the station-tile count and a `gui_tile_occupancybar_t` length bar. The dialogue has
four parts:

1. **What changes.** The source type, the target type or "Nothing", the scope and the surfaces.
   A Fleet Substitution dialogue adds the disposal choice, the retention choice, the timing choice
   and, for a Cascade step, the receiving depot. The dialogue has three modes: **By type** for
   fleet-wide type swaps, **By composition** for a Consist's complete target composition (with the
   current Consist images, coupling colours, station tiles and tile occupancy bar that the old
   replacement window shows), and **Line composition** for one target composition applied to every
   Consist on a line. The modes are in
   [fleet management: replace window migration](replace-window-migration.md).
2. **What is affected.** The counts of Consists, Fleet Items, lines, depots and Depot Consist Order
   slots that the action changes. The counts come from the read-only inventory, so they describe
   the state when the window was last refreshed.
3. **What it costs.** The purchase cost of the target vehicles, the scrap value, refund value or
   asking price of the source vehicles, and the change in monthly fixed maintenance. Amounts use
   `world()->calc_adjusted_monthly_figure()` where the game books a monthly figure, so the preview
   matches the booking.
4. **Warnings.** Every compulsory coupled set that the substitution breaks; every Consist whose
   remaining vehicles would fail `convoi_t::check_validity()`; every Depot Consist Order that would
   lose its last alternative; a line with more than one traction type; each Consist already in a
   depot that the action will skip; and whether the player can afford the purchases.

The confirm button is disabled while a warning that makes the action invalid is present. The
action sends one tool command. The window shows the per-reason result counts after the command
has run.

The dialogue stacks its parts in one column: the summary line, a two-column options table, the
current Consist and the composition editor, the option checkboxes, the cost line, the warnings and
the Confirm and Cancel buttons. The selectors in the options table have a fixed width. The
composition editor is inside a vertical scroll viewport, so a tall purchase list does not push the
Confirm button off the screen. The receiving depot and recipient line selectors are shown only for a
Cascade step or Release to pool; a plain substitution hides them.

The **Cascade...** button opens `fleet_plan_frame_t`, the Consist plan table. It holds one row per
in-scope Consist with the actions **Replace**, **Cascade**, **Release to pool**, **Retire to depot**
and **Keep**, and an ordered list of steps for a cascade. The flow check lists the release depots
and the next step's use depots and marks a step with a detached flow. The receiving-depot picker for
a step is restricted to the next step's use depots. The window stacks its parts in one column: the
flow summary and the detached-flow warning, the step list and Consist row list side by side, the
step selectors, the step buttons, the buttons that set every row's action, the cost line and the
confirmation buttons. It is resizable in both directions; the two lists take the spare height so
that the selectors and buttons keep their natural height. See
[fleet management: Consist plan table](consist-action-list.md).

## Maintenance tab

The tab has a six-column header: **Type**, **Depot**, **Job**, **Queue**, **Remaining** and
**Consist**. It lists every depot job of the active player, across all depots, with one summary row
per depot and one row per job:

- **Depot summary.** The depot identity in the Type column, "Depot summary" in the Depot column, the
  maintenance places in use and the capacity from
  `depot_t::count_in_progress_depot_jobs()` and
  `building_desc_t::get_max_vehicles_under_maintenance()` in the Job column, the number of queued
  jobs in the Queue column and the number of loose Fleet Items in the Remaining column. Opening the
  Depot stock window from this row is planned.
- **Job row.** The Fleet Type, the depot identity, the job type from
  `vehicle_t::get_depot_job_type()`, the queue position, the remaining time and the Consist name or
  `Loose`. The job state from `vehicle_t::get_depot_job_state()` is included in the waiting,
  in-progress and completed summary counts.

The rows are ordered by depot position and then by queue position. In simplified maintenance mode
the job rows are replaced by the notice "Maintenance queue disabled in simplified maintenance
mode." and the depot summary keeps the loose vehicle count [CODE
`settings_t::get_simplified_maintenance()`]. A player with no depot jobs sees "No depot jobs."

The least-busy suitable alternative and the backlog flag on the Maintenance page are planned. The
Depot List shows the waiting count and capacity with a warning colour and tooltip.

The tab has **Prioritise** and **Deprioritise** buttons that send the existing
`TOOL_CHANGE_DEPOT` subcommands `'p'` and `'P'` for the selected Consist's job
[CODE `depot_t::prioritise_for_maintenance()` and `depot_t::depriortise_for_maintenance()`].

## Lines tab

The tab has two panes. The left pane lists every line of the player with five columns:

| Column | Value |
|---|---|
| Line | `simline_t::get_name()`, with the line colour. |
| Consists | The line's Target Fleet Size (`simline_t::get_target_convoy_count()`) when it is non-zero, otherwise the number of Consists currently assigned to the line. |
| Required | The mandatory slots multiplied by the number of Consists, or a minimum-maximum range when the Depot Consist Order has optional slots. |
| Shortfall | `Required` less the number of owned vehicles that match any slot of the order, never below zero. |
| Note | `Depot order` when the line has at least one Depot Consist Order, otherwise `Uses its existing consists`. |

Selecting a line fills the right pane. A line with no Depot Consist Order shows "This line has no Depot Consist Order. It re-uses its existing consists." A line with an order shows the line name and a **Depot Consist Orders** section per depot entry. Each slot has a row with Slot, Required, Per Consist, Required total, Owned, In service, In depots and Shortfall. A slot with no matching owned vehicle is shown in the critical colour.

## Disposals tab

The tab has two sections, each with its own header and empty-state message:

- **For sale**: Month, Type, Asking price and Depot for each of the player's `second_hand_listing_t` entries. An empty section says "No vehicles are offered for sale."
- **Recent disposals**: Month, Type, Count, Outcome, Amount, Depot and Buyer for the Disposal records. An empty section says "No vehicles have been disposed of recently." The table keeps the most recent 16 records per player (`player_t::max_disposal_records`).

## Depot List changes

The Depot List gains these columns per depot:

- maintenance places in use and capacity, and the queued job count in `depotlist_stats_t`;
- loose Fleet Items and Consists assembled in the depot in the existing vehicle and Consist columns.

Waiting, in-progress and completed job counts, Consists under maintenance, for-sale listings and the
longest remaining job time are planned columns. A depot whose queued jobs exceed its maintenance
capacity shows that count and the capacity in `depotlist_stats_t::lb_maintenance` with a warning
colour and a tooltip that names the backlog. The depot identity is the row name, and the row opens
the depot window through `depotlist_stats_t::infowin_event()`.

## Window renames and headings

The Consist List and Vehicle catalogue renames, the depot window heading and the text and
translation rules are in [window renames and headings](window-renames.md).
