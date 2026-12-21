---
status: draft
verified: ex-15 @ 3d9dac5b53, Fleet Management fixes (2026-12-13): sort headers that auto-size to fit their translated titles on every table, content-fitted and sortable Lines and Maintenance tables, content-fitted picker windows with preserved selection and scroll, Show all revealing filter-rejected candidates in grey, the immediate List all for sale and Mothball stored actions with counted tooltips, the persistent Fleet Item sort-header container and the framed operational specification column; the single-type replacement list ignores append compatibility (2026-12-13); the Vehicles table states units, shows ages over one year as years above months in shaded alternating rows and fits its columns to cell text (2026-12-21)
---
# Fleet management: interface

Parent: [fleet management](../fleet-management.md). This document describes the windows, tabs,
columns and action dialogues for the fleet management design. `[CODE]` is verified against the
checked-out tree; `[PROPOSED]` is planned behaviour; `[OPEN]` is unresolved.

The Fleet Management frame and its four pages are implemented. The Fleet page has the type list,
the name, waytype and status filters, and a right pane split into the selected type's details above
and its policies below. The other three pages use the same row component for their lists and show a
message when their list is empty. Fleet actions are buttons at the bottom of the Fleet page's right
pane; every button has a tooltip and opens an action window. The action window is
`fleet_action_frame_t`, which builds a form for the action: a line selector for an action that
changes Consists, receiving-depot and recipient-line selectors for Release to pool, Use home
depot for Send to depot, or timing, removal-disposal and home-depot controls for Upgrade where
possible. It shows an affected-count and cost preview and warnings, then sends
`TOOL_FLEET_ACTION`. The Maintenance page has Prioritise and Deprioritise buttons.

## Window set

| Window | Class | One row is | Change |
|---|---|---|---|
| Consist List | `convoi_frame_t` (`gui/convoi_frame.cc`) | one Consist | Renamed from Vehicle List. Content unchanged. |
| Vehicle catalogue | `vehiclelist_frame_t` (`gui/vehiclelist_frame.cc`) | one purchasable vehicle type | Renamed from Available Vehicle List. Content unchanged. |
| Fleet Management | new `fleet_management_frame_t` | one Fleet Type | New primary window. |
| Depot List | `depotlist_frame_t` (`gui/depotlist_frame.cc`) | one depot | Gains maintenance-queue columns. |
| Depot stock | `depot_stock_frame_t` (`gui/depot_frame.cc`) | one loose vehicle (a vehicle in a depot that belongs to no Consist) or one depot job | Unchanged; opened from the depot window, the Fleet Management window and the Depot List queue summary. |
| Line Management | `schedule_list_gui_t` (`gui/schedule_list.cc`) | one Consist of one line | Unchanged. |
| Replacement window | `replace_frame_t` (`gui/replace_frame.cc`) | one replacement recipe | Removed as an authoring surface; the Fleet Substitution dialogue replaces it. A loader-only class remains for saves made with the window open. |

The Fleet Management window is a per-player singleton, keyed like the Line Management window with
a new magic value `magic_fleet_management + player_nr` [CODE pattern in `simtool-dialogs.h`,
`dialog_lines_t`]. It is opened from a toolbar button and a menu entry, and it is saved and
restored with the other windows through `get_rdwr_id()` and `rdwr()`; the mechanism is in
[gui](../../gui.md#window-persistence-saverestore). It saves its window size, the active tab and
the filter settings. It does not save the selected Fleet Type, because that type may be disposed of
while the window is closed.

The window has four tabs: Fleet, Maintenance, Lines and Disposals. The per-type policies that the
removed Policies tab held are in the lower half of the Fleet tab's right pane, and the policy log is
a separate `fleet_policy_log_frame_t` window. Both are described in
[fleet management: policies](policies.md#type-policy-pane).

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
theme margins `D_MARGIN_LEFT`, `D_MARGIN_RIGHT` and `D_V_SPACE`, the existing compact header
component `gui_table_header_t` for a fixed header, and `table_sort_button_t` for a sortable one.
Counts use `gui_label_buf_t` with the theme colours. A status
count of zero uses `SYSCOL_TEXT_INACTIVE`. A count that needs attention uses the same colour that
the Depot stock state box uses for that state [CODE `gui/depot_frame.cc`].

The window is resizable in both directions. The Fleet and Lines tabs split into a left list and a
right detail pane. The left pane keeps the width that its columns need; the right pane takes the
spare width. The list and the detail each scroll vertically. On the Fleet tab the right pane has
three stacked regions: the selected type's existing details in the upper half, its policies in the
lower half, and the eleven fleet action buttons in a fixed grid at the bottom. The Maintenance and
Disposals tabs use the full width.

Every column header in the Fleet Type, Fleet Item, Maintenance, Lines and Disposals tables is a
`table_sort_button_t`. A first click sorts by that column and a second click reverses the order. The
pressed header draws the sort arrow. The header text is left-aligned, and the data cells use the same
fixed width and the same left text origin, so a header and its data cannot drift apart.

Every table with sort headers sizes each column to at least its title plus the sort arrow, measured
by `table_sort_button_t::get_text_width()` in `gui/components/gui_table.h`, so a translated title is
never clipped. A column never shrinks below its default width. The Fleet tab's Type column is also at
least as wide as the widest visible type image. The Lines and Maintenance tables also fit the widest
text that their cells draw (`fleet_text_cell_width()` for a text cell and `fleet_number_text()` for a
numeric cell, both in `gui/fleet_management_frame.cc`). When a fit changes a column width, the header
is rebuilt from the new widths, and the Lines and Maintenance tables also call
`reset_min_windowsize()` on the window, so the window's minimum width follows the content and the
header stays over its data. A sort click changes no width, so it never replaces the header row that
is dispatching it.

## Fleet tab

The Fleet page has two panes. The left pane lists the active player's Fleet Types and the right pane shows the selected type's detail. The left pane is filtered by a name filter, a waytype tab strip (`gui_waytype_tab_panel_t`) and a status filter. Its columns are:

| Column | Value |
|---|---|
| Type | The vehicle's base side-view image. The translated `vehicle_desc_t` name is not drawn; it is the tooltip of the whole row. A pakset with no image for the type shows the name instead, so the row is never blank. |
| Owned | The number of Fleet Items of the type. |
| In service | Fleet Items with Fleet Status **In service**. |
| Due | The number of Fleet Items for which `vehicle_t::is_maintenance_needed()` or `vehicle_t::is_overhaul_due()` is true, in the critical colour when above zero. |
| Cost/month | The sum of the monthly `vehicle_t::get_fixed_cost(world())` and the monthly staff cost from `vehicle_desc_t::get_staff_cost()` over the Fleet Items. |
| Cost/km | The sum over the Fleet Items of `vehicle_t::get_running_cost(world())` and the fuel cost per kilometre from the type's fuel price, fuel duty and reference fuel consumption at the design speed of its first traction mode. |

The Type column is at least as wide as the widest side-view image among the types that are listed,
plus `D_H_SPACE`, and at least as wide as the **Type** header. The count columns have default widths
of Owned 60 pixels, In service 55, Due 50, Cost/month 70 and Cost/km 70, and each is raised to the
width that its sort header needs, so a longer translation of a header widens its column instead of
clipping. The headers use the abbreviated forms **Type**, **Owned**, **In svc**, **Due**,
**Cost/mo** and **Cost/km** [CODE `fleet_column_titles`]; every header carries a tooltip that names
the quantity it shows. Every column header is left-aligned and sortable. A player with no vehicles
sees an empty list.

The header and the rows share one origin and one width per column. The list page has no horizontal margin, because the marginless list starts at the page's left edge while a margin would move the header to the right. Each row has no spacing between its columns, and its first cell is exactly the Type column width: the type image takes its natural width and the label takes the rest. An image at least as wide as the column is omitted and the name takes the full column, so no image can widen the first cell and shift the count columns. The scrolled-list row container is inset by `D_H_SPACE` horizontally and `D_V_SPACE` vertically, so a checkered or selected row background does not cover the list skin's side borders and the top and bottom borders remain visible at the start and end of the content. The once-per-second rebuild replaces every row object; the `win_set_tooltip` call for the type name uses the row's `vehicle_desc_t` as its owner rather than the row object, so the tooltip delay does not restart on each rebuild.

### Type detail

Selecting a type fills the upper half of the right pane. That half scrolls vertically and contains, in order:

- The type's base side-view image and translated name.
- The depot specification component `gui_vehicle_spec_t`, showing the same figures,
  glyphs, staff breakdown, price, fuel, capacity and condition rows as the depot window. The
  Fleet tab sets `gui_vehicle_spec_t::set_compact_width(true)`. Compact mode keeps the three-column
  layout: technical data, prices and operational data sit side by side, with the MUST USE and MAY USE
  constraints below the operational rows in the right column. All three columns carry a table
  frame and the same inner margin [CODE `gui_vehicle_spec_t::update()` in
  `gui/components/gui_convoy_assembler.cc`]. It keeps every glyph column that the
  depot window shows (price, maintenance, fuel, staff, overhaul, availability, replenishment and
  range); electric traction uses the same small electricity bolt as the depot header. Compact mode
  also omits the component's extra `D_BUTTON_WIDTH` minimum-width margin and the per-grade staff
  rows (the total staff cost remains), and it abbreviates the longest row labels. The depot window
  keeps the full labels, per-grade staff rows and its own margins. The specification is added to the detail table at its full height. The detail pane scrolls
  as one page, so the specification never has an inner scrollbar.
- A **Vehicles** table with one row per Fleet Item: Where (the Consist name, or the depot identity when loose), Fleet status, Age, Odometer, Since overhaul and Job. Age, Odometer and Since overhaul state their units in each cell. An age of one year or less appears in months on one line; a longer age appears on two lines, with years above months, and its row is taller. Odometer appears in kilometres. Since overhaul appears in kilometres when the Fleet Type uses a distance overhaul interval, in months when it uses a time overhaul interval, and is empty when the Fleet Type has no overhaul interval. The Job column is empty when the Fleet Item has no depot job. The data cells have a shaded background and table borders, and consecutive rows alternate between `SYSCOL_TD_BACKGROUND` and `SYSCOL_TD_BACKGROUND_SUM`. Its six column headers are sort buttons; a first click sorts by that column and a second click reverses the order. The header row lives in the persistent member container `item_header`, which survives the once-per-second detail rebuild, so a sort button stays alive while its click is being dispatched. Each header's tooltip names the quantity that the column shows.
- A plain-language count of where its vehicles are, for example "7 owned: 6 in service, 1 stored".
- **Owned value** (`Owned` multiplied by `vehicle_desc_t::get_value()`), **Monthly fixed cost**, **Monthly staff cost**, **Average age** and **Upgrade**. The staff cost is the fleet total of the per-vehicle figure that `vehicle_desc_t::get_staff_cost()` returns and that the specification shows for one vehicle. Average age states its unit: a mean of one year or less appears in months with one decimal place, and a longer mean appears in years and months rounded to the nearest month. The Upgrade value names the target type and the number of owned vehicles when `vehicle_desc_t::get_upgrades_count()` is above zero [CODE `vehicle_t::get_auto_upgrade()`].
- A **Fleet status** breakdown in four columns, so the eight statuses occupy two rows rather than eight.
- **Lines** and **Depots** labels that name the lines and depots that use the type, or "none".

The vehicle table's columns have default widths of Where 500 pixels, Fleet status 120, Age 110,
Odometer 110, Since overhaul 110 and Job 140, and each is raised to the width that its sort header
or its widest cell text needs. Both lines of a two-line Age cell are measured.

### Type policies

The lower part of the right pane lists the four policies for the selected type. It keeps its
content height and gives the remaining height to the type detail, so it does not leave an empty
half-pane. It is described in [fleet management: policies](policies.md#type-policy-pane).

### Actions

Eleven action buttons sit in a fixed grid at the very bottom of the right pane: **Replace type...**,
**Cascade...**, **Withdraw all...**, **Scrap all...**, **List all for sale**, **Retire all...**,
**Release to pool...**, **Mothball stored**, **Overhaul due...**, **Send to depot...** and
**Upgrade where possible...**. A button whose label ends with three dots opens a further window
that asks for the details of the action; a button without three dots acts immediately. Each button
has a tooltip that states what it does. The tooltips of **List all for sale** and **Mothball stored**
also state how many loose vehicles of the type they would change
[CODE `fleet_management_frame_t::fill_type_detail()`]. The buttons are disabled until a type is selected.

- **Replace type...** opens a Fleet Substitution with the selected type as the source. This is the same dialogue that the Consist information **Replace** and Line Management **Replace vehicles** buttons open, with a different preset scope and initial tab.
- **Cascade...** opens the Consist plan table with the chain editor at the top. The selected type presets the first step; the player adds the remaining steps and the receiving depots before filling in the per-Consist actions.
- **Send to depot...** sends every Consist that contains the type to a depot without holding it.
- **Scrap all...** sends every Consist that contains the type to a depot and scraps the type on arrival; loose vehicles of the type are scrapped immediately.
- **Withdraw all...** sends every Consist that contains the type to a depot and holds it there, without disposing of the vehicles.
- **List all for sale** acts immediately: it offers every loose vehicle of the type on the second-hand market. Only another company can buy, so with no other company in the game no vehicle is listed.
- **Retire all...** sends every Consist that contains the type to a depot when it is empty and stops it loading, without choosing a disposal outcome.
- **Release to pool...** sends every Consist that contains the type to a named depot, decomposes it there and sets the recipient of its vehicles to a named line.
- **Mothball stored** acts immediately: it mothballs every loose vehicle of the type that is not already mothballed.
- **Overhaul due...** sends every Consist that contains a Fleet Item of the type that is due for an overhaul to a depot, and prioritises the resulting depot jobs.
- **Upgrade where possible...** orders an in-place upgrade for every Fleet Item that has one; the upgrade is applied at the Fleet Item's next depot visit.

An action that is impossible for the selection is planned to be disabled, with a tooltip that names the reason, for example "The selected type is not stored loose in any depot" [PROPOSED].

## Replace window

**Replace type...** opens the graphical Replace window, `fleet_replace_frame_t`. It is one window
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
window's formation strip. On the Replace type tab a click on a vehicle in the Current
consist strip selects it as the vehicle to replace: the clicked vehicle and every
vehicle that forms its [compulsory coupled set](replace-window-migration.md#coupled-sets)
are drawn with the selection background, and the whole set is replaced as one group [CODE
`fleet_replace_frame_t::select_source_vehicle()`; `get_compulsory_coupling_positions()`].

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
depot's formation strip feeds. Each strip's hit test is restricted to its scroll pane's
viewport: `gui_image_list_t::index_at()` measures hits against the list's full content width,
which extends past the viewport when the consist overflows it. The restriction assigns a
hover over the Replacement consist column to that column even while the current consist
overflows its own viewport.

Below the preview, `fleet_replace_tab_panel_t` holds the two mode pages. It derives from
`gui_tab_panel_t` and computes its minimum size from the active page only, because the two
pages have very different heights and a minimum covering both would leave the shorter page
mostly empty:

- **Replace type** maps one source type to one target type in each selected Consist. The
  other vehicles in the Consist keep their own types. The source type is chosen by
  clicking a vehicle in the Current consist strip, which highlights the whole compulsory
  coupled set that contains it. Until a vehicle is selected, a line above the controls
  states that a vehicle must be selected and the Replace button stays disabled. The page
  hosts the same depot interface as the composition page, `gui_convoy_assembler_t`, in
  single-type mode: the same vehicle list, filters, category tabs and specification pane.
  The list ignores append and insert coupling compatibility, because a click chooses a type
  rather than a position in a composition, so a non-leading type such as a coach is offered
  and selectable [CODE `gui_convoy_assembler_t::build_vehicle_lists()`;
  `gui_convoy_assembler_t::update_data()`]. A click on a vehicle chooses it as the replacement type and selects **Replace with a
  type**; a label above the interface names the chosen type. **Replace with a type** and
  **Remove this type** are mutually exclusive buttons. **Remove this type** removes the
  source set and leaves the other vehicles. The target defaults to the first in-place upgrade of the front member
  of the selected set; an entry point that names a target preselects that target instead.
  A line above the list states that the other vehicles stay as they are. The
  specification pane is the assembler's own `gui_vehicle_spec_scrollpane_t`, sized to its
  content by `fleet_replace_frame_t::fit_assembler_to_screen()` under the same content,
  cap and scroll rules as the composition page [CODE
  `fleet_replace_frame_t::update_type_selection()`;
  `gui_convoy_assembler_t::set_single_type_mode()`].
- **Replace composition** replaces the whole Consist with a composition edited on the page
  itself. The page begins with the **Clear** button, which empties the replacement
  composition, and the **Reinstate current consist** button, which copies the current
  Consist into it. The page hosts the consist assembler `gui_convoy_assembler_t` directly, as
  `depot_frame_t` does: the vehicle action selector (Append, Insert and Upgrade; the Sell
  action is offered only in the depot window), the name and commodity filters, the category
  tabs and the vehicle purchase list. A click on a vehicle in the list adds it to the
  composition under the selected action; vehicles the company cannot afford are marked and
  refused, as in the depot window. The assembler's own formation preview section (strip,
  counts, summary and capacity pane) is hidden, because the window's Replacement consist
  column already shows the composition: the host interface method
  `gui_convoy_assembler_host_t::show_composition_preview()` returns false for this frame,
  and the assembler sets its formation section invisible. The specification viewport is the
  depot's `gui_vehicle_spec_scrollpane_t`, with horizontal scrolling disabled, so the
  window's minimum width derives from the specification's three columns. Because the
  Replace window has more fixed controls than the depot window,
  `fleet_replace_frame_t::fit_assembler_to_screen()` calls
  `gui_convoy_assembler_t::fit_spec_viewport()` with the height that those controls leave.
  The viewport is sized to the current specification content plus `D_MARGIN_BOTTOM`, capped
  by the height that leaves a one-row vehicle list, with a floor of four label lines (name,
  state and first figures row); a specification taller than the viewport scrolls vertically
  inside it. The vehicle list takes the remaining height up to its content height and
  scrolls vertically when its content is taller. The window opens at the resulting total
  height, clamped to the usable screen. On a screen too short even for the four-line floor
  and one vehicle row, the window content overflows past the window's bottom edge, as the
  depot window's content does. Every change to the
  composition reaches the window through the assembler
  host callback `update_data()`, which calls
  `fleet_replace_frame_t::set_replacement_composition()` with the assembler's vehicle list
  and composition preview images and then refreshes the cost; the preview, counts, tile bar
  and cost follow immediately. The window's Replace button is the single commit point.

The **Apply to** controls are five mutually exclusive buttons: **This consist** (when the
window was opened from a Consist), **Current line**, **All lines**, **Specific line** and
**Specific consist**. **Current line** covers every Consist on the line of the Consist the
window opened with. A line selector and a Consist selector sit in a separate row below the
buttons. Each selector is a `fleet_selector_t`: it shows the line's colour plate (the
`gui_line_lettercode_t` plate that carries the line colour and letter code) or the Consist's
front-vehicle image, the object's name, and a button labelled **Choose line...** or
**Choose consist...**. The two selectors stay in place; each picker button is enabled only
while its scope button is selected, so the row does not move when the selection changes.
The buttons open `fleet_picker_frame_t` with the line or Consist
`fleet_picker_model_t`, which lists the lines with their Consist and vehicle
counts, or the other Consists with their line, vehicle count and home depot. While a
replacement is selected and **Show all** is clear, the picker lists only the lines or Consists
that the current replacement could affect, as `fleet_replace_frame_t::replacement_affects()`
and `fleet_replace_frame_t::replacement_affects_line()` define it. Ticking **Show all** adds
the remaining candidates to the list, greyed out and not selectable; with no replacement
selected, every candidate can be chosen. Each applicable row can be selected
while the Replace window is open, and selecting a row enables **Choose** [CODE
`fleet_row_t::is_focusable()`; `fleet_row_t::get_focus()`]. Each header is a
sort button; clicking it sorts by that column, and clicking it again reverses the order. A
column grows to fit its widest cell text and the window grows with the columns, as described
in [Picker window behaviour](#picker-window-behaviour); a value that still clips
carries its full text in a tooltip. The parent window always names the current scope
below its **Apply to** row: the entry Consist, its line, **All lines**, or the chosen line
or Consist [CODE `fleet_replace_frame_t::update_scope_controls()`]. Choosing a line or
Consist changes the scope and the Consist whose composition the window shows; the chosen
source and target types, the replacement composition, the disposal options and the timing
stay as they are [CODE `fleet_replace_frame_t::set_scope_line()`;
`fleet_replace_frame_t::set_scope_consist()`]. A scope that names a line or Consist with no
choice made leaves the Replace button disabled and the warning line names the missing
choice; a scope with no Consist that the replacement would change leaves the Replace button
disabled and the warning line states that the replacement would change no Consist in that
scope. On the Replace type tab the action covers every selected Consist that contains the
source type. On the Replace composition tab it covers every selected Consist [CODE
`fleet_replace_frame_t::replacement_affects()`;
`fleet_replace_frame_t::replacement_affects_line()`].

The window opens at max(940, its content minimum width) pixels, clamped to the display
width less 20 pixels. On both pages the minimum width comes from the three columns of the
page's specification pane, the same rule as the depot window; on a display narrower
than those columns, they extend past the window edge exactly as they do in the depot
window. The height follows `fleet_replace_frame_t::fitted_tab_height()`: both pages open at
their content minimum height, clamped to the usable screen height (the display height minus
the game menu bar and status bar, the same usable height that
`gui_frame_t::get_limited_min_windowsize()` and `create_win()` enforce). The content minimum
is the controls plus the specification viewport at its content height plus the vehicle list
at its content height. When that total would exceed the usable screen, the vehicle list is
capped to the height that remains and scrolls vertically. The window therefore opens at the
height its content needs, and the vehicle list grows when the player resizes the frame, up
to its content height. While the player
has not resized the window, `fleet_replace_frame_t::refit_height()` refits the height on
every tab change and content change, for example when the warning line count changes. A
window the player has resized keeps the chosen height, raised to the active page's minimum
when the player switches to a taller page. The frame is resizable in both directions.

The **When** buttons are mutually exclusive: **Immediately**, **Manually**, **On
maintenance**, **On overhaul** and **On replenishment**. The window opens with **Immediately**
selected. The replenishment timing is defined
in [range stops and replenishment](../range-stops-replenishment.md); the player help page
`simutrans/text/en/replace.txt` describes all five. The maintenance and overhaul buttons are
disabled while `settings_t::get_simplified_maintenance()` is true.

The **Disposal options** are three mutually exclusive buttons: **Retain**, **Put up for
sale** and **Scrap**. Retain is the default because it is the least destructive and most
reversible outcome. It keeps a removed vehicle in the depot for later use. Put up for
sale lists it on the second-hand market at `vehicle_t::calc_sale_value()`; it remains owned
and keeps its fixed cost until another company buys it. Scrap books
`vehicle_t::calc_scrap_value()` and removes it. The vehicle source is three mutually
exclusive buttons: **Use depot stock first** (the default), **Buy new first** and **Buy
second-hand first**. **Use home depot** remains an independent checkbox. The name
and position of the current preview Consist's home depot are shown next to Use home depot.
Buy second-hand first is disabled and its tooltip states the reason while no other
company offers a suitable vehicle, while no replacement is chosen, or while Buy new first
is selected [CODE `fleet_replace_frame_t::update_second_hand_availability()`;
`can_buy_second_hand()`]. The cost line states the number of vehicles and Consists affected,
the purchase, upgrade and sale amounts, the change in monthly fixed cost and the net cost.
The Replace button is disabled while the source or target is unset on the type tab, the
composition is empty, a removal would leave a Consist with no vehicles, no Consist matches
the scope, a named line or Consist has not been chosen, or the company cannot afford the net
cost. The replacement sends one tool command: action 0 for Replace type and action 12 for
Replace composition.

The window covers the full function of the generic dialogue it replaced:

| Function | Replace window |
|---|---|
| Type to type, keeping each Consist's other vehicles | Replace type tab, `build_type_replacement_recipe()` |
| Select the source type and its compulsory coupled set | Click a vehicle in the Current consist strip |
| Remove a type, keeping the rest | Replace type tab, **Remove this type** |
| Whole composition for one Consist | Replace composition tab, **This consist** scope |
| Whole composition for every Consist of a line | Replace composition tab, **Specific line** scope |
| Whole composition for every Consist of the company | Replace composition tab, **All lines** |
| Whole composition for one other Consist | Replace composition tab, **Specific consist** scope |
| Type mapping on a line or all lines | Replace type tab, **Apply to** |
| Clear or restore the replacement composition | **Clear** and **Reinstate current consist** |
| Timing immediate, manual, maintenance, overhaul | **When** buttons; replenishment is added |
| Retain, sale, scrap, buy-new, second-hand and home depot | **Disposal options**, the three vehicle-source buttons and **Use home depot** |
| Purchase, upgrade, sale, monthly fixed and net cost | Cost line |
| Invalid removal, empty composition, no match, affordability | Warning line and disabled Replace |
| One Consist preset from the Consist information window | **Apply to: This consist** |

The fields that the old dialogue showed but the Replace window omits are **delivery** and **order
slots**. Both are always zero or irrelevant for a type or composition replacement: delivery belongs
to Cascade and Release to pool, and an order slot is a Depot Consist Order field. No replacement
capability depends on them.

## Other fleet actions

The seven actions other than Replace, Cascade, List all for sale and Mothball stored use
`fleet_action_frame_t`. It states what
changes, what is affected, what it costs and any warnings. The dialogue adds only the controls
that the action uses: an action that changes Consists has a **Line** selector. That selector is
multi-select: Ctrl+click toggles one line, Shift+click selects a range, and **All lines** covers
the whole company. While **Show all** is clear, its picker lists only the lines whose Consists
contain the selected vehicle type; ticking **Show all** adds the other lines to the list,
greyed out and not selectable. **Release to pool...** adds a **Receiving depot**
selector and a **Recipient line** selector; **Send to depot...** adds **Use home depot**; and
**Upgrade where possible...** adds the **When** buttons, the **Removed vehicles** buttons and
**Use home depot**. The dialogue carries no target-type selector, composition assembler,
current-consist strip or mode selector, because none of the seven actions uses them; the timing
and disposal controls appear only
for Upgrade. The summary line, the selectors,
the cost line, the warnings and the Confirm and Cancel buttons stack in one column [CODE
`fleet_action_frame_t`; `fleet_action_frame_t::update_preview()`].

The **Cascade...** button opens `fleet_plan_frame_t`, the Consist plan table. It holds one row per
in-scope Consist with the actions **Replace**, **Cascade**, **Release to pool**, **Retire to depot**
and **Keep**, and an ordered list of steps for a cascade. The flow check lists the release depots
and the next step's use depots and marks a step with a detached flow. The receiving-depot picker for
a step is restricted to the next step's use depots. The window stacks its parts in one column: the
flow summary and the detached-flow warning, the step list and the Consist row list side by side,
one step block, the specification of the selected vehicle, the buttons that set every row's action,
the cost line and the confirmation buttons. The step list and the Consist row list each have a fixed
header and fixed column widths, and every vehicle type in them carries its base side-view image. The
step block selects the source line, source type, replacement type, receiving depot and recipient
line through `fleet_selector_t` selectors. Their buttons open `fleet_picker_frame_t` with the
line, vehicle-type or depot `fleet_picker_model_t`; the source type picker offers **Any type**
and the replacement type picker offers **Nothing** as their empty rows. The timing, the
disposal of the vehicles that a Replace row removes, the replacement vehicle source and the
selected row's action are groups of mutually exclusive buttons. The vehicle source is **Use depot
stock first** (the default), **Buy new first** or **Buy second-hand first**. The specification pane
uses the depot's own `gui_vehicle_spec_t` and `gui_vehicle_spec_scrollpane_t`. It is resizable in
both directions; the two lists take the spare height so that the step block and buttons keep their
natural height. The layout, the pickers and the execution limits of the disposal and purchase
options are in [fleet management: cascade](cascade.md#editor); the step fields are in
[fleet management: Consist plan table](consist-action-list.md).

## Picker window behaviour

`fleet_picker_frame_t` is the one picker window for lines, Consists, vehicle types and depots;
a `fleet_picker_model_t` supplies the candidates, the columns and the choice semantics of one
object class. The behaviour below is shared by every picker.

- **Sizing.** `fleet_picker_frame_t::refit_size()` runs on every list rebuild. The window
  height fits the fixed parts (title bar, waytype tabs, **Show all**, header, buttons and
  margins) plus the summed row heights, and the width fits the model's
  `fleet_picker_model_t::get_minimum_width()`; both are clamped to the display. A column whose
  widest cell text does not fit grows to the text's natural width, measured across every listed
  row, and the header buttons grow with it; columns only grow, so ticking **Show all** can widen
  them further. The list is a
  `fleet_picker_list_t`, a `gui_scrolled_list_t` whose `get_max_size()` returns `scr_size::inf`,
  so it takes all spare height inside the window. The window is resizable in both directions,
  and a size the player has set by resizing is preserved: the refit changes a dimension only
  while it still equals the last fitted size (`fitted_width`, `fitted_height`). The first
  `draw()` fits again, because `create_win()` in gui/simwin.cc enlarges every window without a
  stored size to at least `D_DEFAULT_WIDTH` x `D_DEFAULT_HEIGHT` after the constructor's fit;
  that first-draw fit records the size actually reached as the baseline.
- **Selection and scroll preservation.** `refresh_list()` captures the identity of the
  selected rows and the focus row before the rebuild, using one key per row from
  `fleet_picker_model_t::append_row_keys()`: rows for fixed choices such as **All lines**,
  **Any type** and **Nothing** use 0, line and Consist rows use the object's id plus 1, and
  vehicle-type and depot rows use the pointer to the `vehicle_desc_t` or `depot_t`. After the
  rebuild it restores the rows whose keys survive, then restores the scroll offset after the
  refit. The first fill selects the saved choice of the host — the window that opened the
  picker — instead.
- **Filtering.** The waytype tabs are a hard filter: only candidates of the active waytype are
  listed. A host filter criterion, such as the vehicle type an action or a replacement covers,
  limits the list to the candidates it accepts while **Show all** is clear. Ticking **Show all**
  adds the rejected candidates to the list, drawn with `SYSCOL_TEXT_INACTIVE`; they take no
  focus and are excluded from the reported choice [CODE `fleet_row_t::set_disabled()`;
  `fleet_line_picker_model_t::report()`].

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

The six column headers are sortable. The first click sorts by that column and the second reverses
the order. Each column is as wide as the largest of its default width, its widest cell text and the
width that its sort header needs, so a header title and the text under it are never clipped. A
selected row stays selected across the once-per-second rebuild, so the queue-order buttons keep a
target. The initial sort is by the Type column; the player can re-sort by any other column.

In simplified maintenance mode the tab replaces the queue notice with the capital cost that
simplified maintenance adds to the fleet. The figure is the sum over the player's vehicles of
`vehicle_desc_t::get_value() - vehicle_desc_t::get_value_without_simplified_maintenance()`: the
normal model values a vehicle at its purchase price, while the simplified model values it at
100 / starting availability of that price, because the normal model buys cover for the time a
vehicle spends being maintained [CODE `vehicle_desc.cpp`; `fleet_management_frame_t::fill_maintenance()`].
The same figure is shown in normal maintenance mode for comparison. A player with no depot jobs
sees "No depot jobs."

The least-busy suitable alternative and the backlog flag on the Maintenance page are planned. The
Depot List shows the waiting count and capacity with a warning colour and tooltip.

The tab has **Prioritise** and **Deprioritise** buttons that send the existing
`TOOL_CHANGE_DEPOT` subcommands `'p'` and `'P'` for the selected row's job. The buttons are disabled
in simplified maintenance mode, where no queue exists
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

Every column header is a sort button; the first click sorts by that column and the second click
reverses the order. Each column is as wide as the largest of its default width, its widest cell text
and the width that its sort header needs, so a line name and a header title are never clipped. The
Note column sorts by the text that it displays; the Required column sorts by its minimum and then by
its maximum.

Selecting a line fills the right pane. A line with no Depot Consist Order shows "This line has no Depot Consist Order. It re-uses its existing consists." A line with an order shows the line name and a **Depot Consist Orders** section per depot entry. Each slot has a row with Slot, Required, Per Consist, Required total, Owned, In service, In depots and Shortfall. A slot with no matching owned vehicle is shown in the critical colour.

## Disposals tab

The tab has two sections, each with its own header and empty-state message. Both headers are
sortable by every column, with the same first-click-sorts and second-click-reverses behaviour as
the Fleet tab:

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
