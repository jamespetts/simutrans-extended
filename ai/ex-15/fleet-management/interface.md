---
status: draft
verified: ex-15 @ 6958d933ee plus working-tree Fleet Management interface including the single-window Replace window with the depot-parity specification viewport on both tabs, the full-width current preview while no replacement is chosen, and hover-driven specifications from the preview strips (2026-12-09 working tree)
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

The **Replace** button in the Consist information window (`gui/convoi_info_t.cc`) and the
**Replace vehicles** button in the Line Management window (`bt_replace`, source string
`replace_line_convoys`, in `gui/schedule_list.cc`) open the graphical Fleet Substitution window
with a preset for the Consist or line that the player started from. The substitution window is
separate; the Fleet Management window stays open if the player already has it open, and those two
entry points do not open it. The mapping of every old control and the preset contents are in
[fleet management: replace window migration](replace-window-migration.md).

A Consist that already carries a `replace_data_t` is planned to show an indicator in the Fleet
tab's expanded row that opens the substitution dialogue with the recipe loaded [PROPOSED]. The
Consist information window's **Replace** button already reads **Replacing** when the recipe is set
[CODE `gui/convoi_info_t.cc`].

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

- **Replace...** opens a Fleet Substitution with the selected type as the source. This is the same dialogue that the Consist information **Replace** and Line Management **Replace vehicles** buttons open, with a different preset scope and initial tab.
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

## Replace window

**Replace...** opens the graphical Replace window, `fleet_replace_frame_t`. It is one window
that holds the whole decision: the comparison preview, the mode tabs, the vehicle purchase
list on the Replace composition tab, the scope, the timing, the options, the cost, the
warnings and the action buttons. The scope, timing, options, cost, warnings and buttons stay
visible without scrolling; the only unbounded scrolling region is the vehicle list. The
Fleet Management window stays open if the player already has it open; the Consist
information and Line Management entry points do not open it.

The top of the window previews the two consists the decision compares, side by side in two
equal-width columns while a replacement exists. The left column, headed **Current consist:**, shows the representative
consist of the scope as side-view images with coupling-validity colours and upgrade markers,
and directly below them its vehicle count, station-tile count and
`gui_tile_occupancybar_t` length bar. The right column, headed **Replacement consist:**,
shows the replacement the same way, with its own counts and length bar directly below its
images. Each count therefore appears once, next to the images it describes. On the
Replace type tab the replacement images are the type mapping applied to the representative
consist, so the player sees the mapped consist before confirming. While no replacement is
chosen (no target type on the type tab, an empty composition on the composition tab, or no
consist in scope), the replacement column's heading, images and counts are hidden, so the
column collapses to zero width and the current strip uses the full window width; a one-line
note naming what is missing spans the full width on its own row below the current strip.
A consist longer than its strip scrolls horizontally inside it; the scrollbar occupies its own row
below the images
(`fleet_consist_strip_scrollpane_t`, shared with the action dialogue's strip), so it never
covers the vehicle bars and a strip keeps the same height whether or not it scrolls. On
the Replace composition tab a click on a vehicle in the Replacement consist strip
removes that vehicle from the composition, the same interaction as a click on the depot
window's formation strip; on the Replace type tab the strip shows the computed mapping and
ignores clicks.

Pointing at a vehicle in either preview strip highlights that vehicle in its strip and shows
its specification in the specification pane of the active page: the pane below the type
controls on the Replace type tab, and the assembler's pane below the purchase list on the
Replace composition tab. The current strip supplies an existing vehicle, so its
specification includes the condition rows (date manufactured, odometer, overhauls, remaining
range); the replacement strip supplies descriptors, shown as new purchases. While nothing is
hovered, the type page's pane shows the type being replaced, and the composition page's pane follows
the purchase list exactly as the depot window's pane does.
`fleet_replace_frame_t::update_hover_spec()` resolves the hovered image each frame from the
mouse position and the strip's scroll offset, and passes the vehicle to the assembler through
`gui_convoy_assembler_t::set_host_strip_hover()`, which feeds the same specification path the
depot's formation strip feeds.

Below the preview, `fleet_replace_tab_panel_t` holds the two mode pages. It derives from
`gui_tab_panel_t` and computes its minimum size from the active page only, because the two
pages have very different heights and a minimum covering both would leave the shorter page
mostly empty:

- **Replace type** maps one source type to one target type in each selected Consist. The
  other vehicles in the Consist keep their own types. The target list starts with **Choose
  a type**; a separate **Remove this type** checkbox removes the source type and leaves the
  other vehicles, and disables the target list while pressed. The source type's first
  in-place upgrade is preselected when one is available; an entry point that names a target
  preselects that target instead. The page ends with a line stating that the other vehicles
  stay as they are, followed by the same specification pane classes the composition page
  uses (`gui_vehicle_spec_t` inside `gui_vehicle_spec_scrollpane_t`), fitted to the screen by
  `fleet_replace_frame_t::fit_type_spec_to_screen()` under the same reserve, shrink and floor
  rules as `fit_arranger_to_screen()`.
- **Replace composition** replaces the whole Consist with a composition edited on the page
  itself. The page hosts the consist assembler `gui_convoy_assembler_t` directly, as
  `depot_frame_t` does: the vehicle action selector (Append, Insert and Upgrade; the Sell
  action is offered only in the depot window), the name and commodity filters, the category
  tabs and the vehicle purchase list. A click on a vehicle in the list adds it to the
  composition under the selected action; vehicles the company cannot afford are marked and
  refused, as in the depot window. The assembler's own formation preview section (strip,
  counts, summary and capacity pane) is hidden, because the window's Replacement consist
  column already shows the composition: the host interface method
  `gui_convoy_assembler_host_t::show_composition_preview()` returns false for this frame,
  and the assembler sets its formation section invisible. The specification viewport is the
  depot's `gui_vehicle_spec_scrollpane_t`: its reserve height
  (`max(D_DEFAULT_HEIGHT / 2, 30 * D_LABEL_HEIGHT + D_MARGIN_BOTTOM)`) shows the whole
  specification, including the capacity and loading-time rows, without scrolling, and
  horizontal scrolling is disabled, so the window's minimum width derives from the
  specification's three columns. Because the Replace window has more fixed controls than
  the depot window, `fleet_replace_frame_t::fit_arranger_to_screen()` gives
  `gui_convoy_assembler_t::fit_spec_viewport()` the screen height left over by those
  controls: the viewport keeps the full reserve wherever the screen allows it and shrinks
  only on a screen too short for both the reserve and the decision controls, down to a
  floor of four label lines (name, state and first figures row). It scrolls vertically
  inside itself only when the specification is taller than the viewport; the decision
  controls stay visible. On a screen too short even
  for that floor, the window content overflows past the window's bottom edge, as the depot
  window's content does. Every change to the
  composition reaches the window through the assembler
  host callback `update_data()`, which calls
  `fleet_replace_frame_t::set_replacement_composition()` with the assembler's vehicle list
  and composition preview images and then refreshes the cost; the preview, counts, tile bar
  and cost follow immediately. The window's Replace button is the single commit point.

The **Apply to** selector chooses **This consist** (when the window was opened from a
Consist), **All lines**, or a named line. On the Replace type tab the action covers every
selected Consist that contains the source type. On the Replace composition tab it covers
every selected Consist. The selector's tooltip states which rule the active tab uses.

The window opens at max(940, its content minimum width) pixels, clamped to the display
width less 20 pixels. On both pages the minimum width comes from the three columns of the
page's specification pane, the same rule as the depot window; on a display narrower
than those columns, they extend past the window edge exactly as they do in the depot
window. The height follows `fleet_replace_frame_t::fitted_tab_height()`: the Replace type
page opens at its content height, its controls plus the specification viewport at its fitted
height, and the Replace composition page opens at the usable screen height (the display
height minus the game menu bar and status bar, the same usable
height that `gui_frame_t::get_limited_min_windowsize()` and `create_win()` enforce), so the
vehicle list fills the height the controls and the viewport leave. While the player
has not resized the window, `fleet_replace_frame_t::refit_height()` refits the height on
every tab change and content change, for example when the warning line count changes. A
window the player has resized keeps the chosen height, raised to the active page's minimum
when the player switches to a taller page. The frame is resizable in both directions.

The **When** buttons are mutually exclusive: **Immediately**, **Manually**, **On
maintenance**, **On overhaul** and **On replenishment**. The replenishment timing is defined
in [range stops and replenishment](../range-stops-replenishment.md); the player help page
`simutrans/text/en/replace.txt` describes all five. The maintenance and overhaul buttons are
disabled while `settings_t::get_simplified_maintenance()` is true.

The option checkboxes are **Retain in depot**, **Buy new instead of using stock** and **Use
home depot**. The cost line states the number of vehicles and Consists affected, the
purchase, upgrade and sale amounts, the change in monthly fixed cost and the net cost. The
Replace button is disabled while the target is unset, the composition is empty, a removal
would leave a Consist with no vehicles, a target type equals the source type, no Consist
matches the scope, or the company cannot afford the net cost. The replacement sends one tool
command: action 0 for Replace type and action 12 for Replace composition.

The window covers the full function of the generic dialogue it replaced:

| Function | Replace window |
|---|---|
| Type to type, keeping each Consist's other vehicles | Replace type tab, `build_type_recipe()` |
| Remove a type, keeping the rest | Replace type tab, **Remove this type** |
| Whole composition for one Consist | Replace composition tab, **This consist** scope |
| Whole composition for every Consist of a line | Replace composition tab, named line scope |
| Whole composition for every Consist of the company | Replace composition tab, **All lines** |
| Type mapping on a line or all lines | Replace type tab, **Apply to** |
| Timing immediate, manual, maintenance, overhaul | **When** buttons; replenishment is added |
| Retain, buy-new preference, home depot | Option checkboxes |
| Purchase, upgrade, sale, monthly fixed and net cost | Cost line |
| Invalid removal, empty composition, no match, affordability | Warning line and disabled Replace |
| One Consist preset from the Consist information window | **Apply to: This consist** |

The fields that the old dialogue showed but the Replace window omits are **delivery** and **order
slots**. Both are always zero or irrelevant for a type or composition replacement: delivery belongs
to Cascade and Release to pool, and an order slot is a Depot Consist Order field. No replacement
capability depends on them.

## Other fleet actions

The nine actions other than Replace and Cascade use one generic confirmation dialogue. It states what changes, what is
affected, what it costs and any warnings. The dialogue stacks its parts in one column: the
summary line, a two-column options table, the current Consist and the consist assembler where the
action uses one, the option checkboxes, the cost line, the warnings and the Confirm and Cancel
buttons. Converting these actions to action-specific forms that show only the selectors they use
remains planned work [PROPOSED].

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
