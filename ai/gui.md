---
status: draft
verified: depot overhaul cost row (2026-12-22); depot livery selector visibility (2026-12-21); ex-15 @ dbe500d4ca (2026-12-19, combobox popup sizing); ex-15 @ 0868c37d73 (2026-12-19, vehicle detail upgrade navigation); ex-15 @ 5311f00c6d (2026-12-19, settings dialogue labels and tooltips); ex-15 @ d5d850173d (2026-12-18, consist-order representative selector, vehicle-picker insertion labels, choice-row recommendation layout and wizard button order); ex-15 @ 86a1a8bcd4 (secondary dialogue geometry memory); coupling constraints, per-consist staff displays and integrated depot staff summary rows (2026-12-20); depot specification constraint tables, Pulls and capacity rows, scroll bar retention and full-width six-column consist summary (2026-12-21); ex-15 @ b57a988cd6 (2026-12-21, fixed-height depot specification pane, full-width coupling block, introduction-date row and candidate-notice row); aligned-container background fill clipped to the active clip rectangle (2026-12-21); capacity and comfort rows separated, class numbers omitted and comfort legend entry removed (2026-12-21); toolbar scrolling @ master 910084ee49, ex-15 067b7abc86 (2026-12-21); ex-15 @ 1c08fc7286 (2026-12-21, message ticker geometry and hit test); ex-15 @ 8c4b31b656 (2026-12-21, Old Railway (large size) default theme)
---
# GUI

**Covers:** gui/ (incl. gui/components/), gui/simwin.*, gui/gui_theme.*, themes.src/,
simutrans/themes/ (assets); launch/menu glue simmenu/simticker/simmesg (root →
[simulation-core](simulation-core.md)); drawing primitives → [rendering](rendering.md).

Read when touching windows, frames, GUI components, themes, or any user-interface work; for
image-free dialog-geometry verification see [gui-layout-dump](gui/layout-dump.md), for the
rendered-pixel screenshot feedback loop see [gui-visual-feedback](gui/visual-feedback.md), and
for planned accessibility, first-run and explanation work see
[usability-considerations](gui/usability-considerations.md).

## Mandatory visual verification

Visual verification is mandatory for every UI design change. A UI design change is any change to
a window, frame, dialogue, page, table or widget layout. The procedure is: build the changed code
with `SIMUTRANS_UI_AUTOMATION`; launch it with a savegame
that reaches the changed window; capture the window with `SIMUTRANS_UI_SHOT`; inspect the PNG for
clipping, overlap, misalignment, truncated text and controls that cannot be seen together; change
the code and repeat. The design is complete when every control and text that the player needs for
the task is visible together at the window's default size, and any remaining scrolling is confined
to a list or detail pane whose row count is unbounded or optional. Rebuilding and recapturing
after each layout change is part of the design iteration. The build gates, environment variables,
run recipe and iteration procedure are in [the visual feedback guide](gui/visual-feedback.md).

## Component model

- `gui_component_t` (components/gui_component.h) is the base of every widget. It holds a
  parent-relative `pos` and `size`; flags `visible`, `rigid` (invisible but reserves space)
  and `focusable`; and virtual `draw(scr_coord offset)`, `infowin_event(const event_t*)`,
  `getroffen` (hit test), `get_min_size`/`get_max_size`, `get_client`, `is_marginless`.
  `draw` is pure virtual; `align_to` positions one component relative to another.
- Geometry is parent-relative: a component's absolute screen position is its `pos` plus every
  ancestor container's `pos` plus the window's screen position.

## Containers and table layout

- `gui_container_t` (components/gui_container.h) owns `vector_tpl<gui_component_t*> components`
  and tracks `comp_focus`.
- `gui_aligned_container_t` emulates an HTML table: `set_table_layout(columns,rows)`,
  `add_table`, `add_component(comp[,span])`, `end_table`, `take_component`/`new_component`
  (ownership), theme-derived margins/spacing, alignment flags, `force_equal_columns`.
  `set_size` derives column widths and row heights from children's min sizes, distributes
  extra space only into cells whose `get_max_size()` is unbounded, then recursively assigns
  each child's `pos`/`size`. Spanned cells use an internal `placeholder`.
  `set_shrink_to_min(true)` makes `get_max_size()` return the table's minimum size, so a
  table placed in a larger cell keeps its rows compact instead of distributing the spare
  height between them. `gui_aligned_container_t::draw` fills a table background
  (`show_back_ground_color`) with `SYSCOL_TABLE_BACKGROUND` over the intersection of the
  table's rectangle and the active clip rectangle (`display_get_clip_wh`), then clamps the
  clipped rectangle to the drawing-coordinate range. A framed table that scrolls partly
  above or to the left of its clip rectangle therefore keeps its background within its
  frame, clear of the content below or beside it.
- **Draw order is reverse child order.** `gui_container_t::draw` visits
  `components[n-1] … components[0]`, so **index 0 is drawn last (topmost)** and also receives
  mouse events first (`infowin_event` scans forward). There is no z-index field. The focused
  component is drawn last of all.
- **One component instance, one parent.** `add_component` stores the bare pointer and each
  parent overwrites the child's `pos`/`size` on resize, so adding the same widget (e.g. a
  shared note label) to two containers corrupts geometry in one view — use a separate
  instance per container [CODE ex-15 @ d6bf8f3e7: gui/prices_frame.cc `note_table`/`note_chart`].
- `gui_scrolled_list_t::reset_container_size()` gives its row container `D_H_SPACE` horizontal and
  `D_V_SPACE` vertical margins. The horizontal inset keeps a checkered or selected row background
  off the list skin's left and right borders at every scroll position. The vertical inset reserves
  the same clearance at the start and end of the content, so the first and last row backgrounds do
  not cover the top or bottom border when the list is scrolled fully to that end.

## Frames, windows and widgets

- `gui_frame_t` (gui_frame.h) derives (protected) from `gui_aligned_container_t` and adds a
  title bar (`D_TITLEBAR_HEIGHT`), `windowsize`/`min_windowsize`, resize modes, owner colour,
  and `rdwr()`/`get_rdwr_id()` for persistence. Its own `pos` is set to `(0, titlebar height)`.
- `fleet_management_frame_t` (gui/fleet_management_frame.cc) is the per-player Fleet Management
  window. It is opened by `dialog_fleet_management_t` from the toolbar button or shortcut N, uses
  `magic_fleet_management + player_nr`, and saves its size, active tab, waytype tab, status filter
  and name filter. The Fleet and Lines tabs use a two-pane master-detail layout: a `gui_scrolled_list_t`
  of rows on the left and a scrolling detail container on the right. The Fleet rows are `fleet_row_t`
  objects under a fixed `fleet_header`; the header and rows share one set of column widths, and the
  Type column width is the widest visible type image, raised to the width that the Type sort header
  needs. The Type cell shows only the vehicle image; the translated type name is the tooltip of the
  whole row.
  The Fleet tab's right pane holds the selected type's details, its four policies and the eleven
  fleet action buttons. The type detail reuses `gui_vehicle_spec_t` with
  `set_compact_width(true)`: the technical, price and operational columns sit side by side, with the
  MUST USE and MAY USE constraints below the operational rows in the right column. Compact mode
  keeps every glyph column that the depot window shows (electric traction uses the small electricity
  bolt) and omits the per-grade staff rows, the extra minimum-width margin and the longest label
  wording; the depot window keeps the full three-column form. The detail adds the specification at
  its full height so the detail pane scrolls as one page. The column headers of the Fleet,
  Maintenance, Lines, Disposals and Fleet Item tables are sortable, and every sort-header table fits
  its columns to its translated header titles, so no title is clipped; the Maintenance and Lines
  tables also fit their widest cell text. The action window is
  `fleet_action_frame_t`, the [Consist](glossary.md) plan table is
  `fleet_plan_frame_t`, and the policy editor for the two policies with further settings is
  `fleet_policy_frame_t`. The other two policies are toggled by a checkbox in their row of the
  Fleet tab's lower policy pane; a policy's line scope opens `fleet_picker_frame_t` with the
  line model in multi-select mode, and `fleet_policy_log_frame_t` shows the saved log. `fleet_plan_frame_t` is resizable in both
  directions and stacks its parts in one column; its two scrolling lists are held in
  `fleet_plan_lists_t`, which accepts any height so that the lists take the spare height and the
  controls below them keep their natural height. `fleet_action_frame_t` hosts
  the consist assembler `gui_convoy_assembler_t` through `gui_convoy_assembler_host_t` inside
  a `gui_scrollpane_t` viewport. Any such replacement host makes the assembler hide its
  composition summary (`cont_convoi_spec`) and capacity pane (`scrolly_convoi_capacity`).
  The specification viewport `scroll_vspec` (`gui_vehicle_spec_scrollpane_t`) does not scroll
  horizontally; the host window's minimum width derives from the specification's three
  columns plus the coupling block. The depot window uses the pane's fixed reserve height
  (`max(D_DEFAULT_HEIGHT / 2, 30 * D_LABEL_HEIGHT + D_MARGIN_BOTTOM)`), so hovering a
  vehicle never changes the layout: a specification taller than the reserve scrolls inside
  the pane, and the pane's vertical bar is usable because the pointer over the pane keeps
  the specification in place (`update_vehicle_info_text` returns early while
  `scroll_vspec.getroffen(mouse_pos - pos)` is true). The depot's vehicle list gives up
  height for the pane down to a one-row minimum, and the window opens with three rows of
  vehicles in total. The window never opens taller than the space between the toolbar and
  the status bar, because a window that is taller than that cannot be moved fully into view.
  The Replace window has more
  fixed controls than the depot window, so
  `gui_convoy_assembler_t::fit_spec_viewport()` sizes the viewport to the current
  specification content plus `D_MARGIN_BOTTOM`, capped by the height that the fixed
  controls leave for a one-row vehicle list, with a floor of four label lines. The vehicle
  list takes the remaining height, up to its content height. When its content is taller
  than that space, the list keeps a one-row minimum and scrolls vertically inside it. The
  vehicle tab panel (`convoy_assembler_tab_panel_t`) reports the active tab's content
  height, and the assembler notifies the host after a list rebuild or a tab change, so
  filtering the list or switching tabs refits the window. The
  window opens at the resulting total height, clamped to the usable screen, so the
  specification and the vehicle list use their content heights instead of a fixed reserve.
  The Replace window (`fleet_replace_frame_t`) is one window:
  it previews the current consist and the replacement consist side by side, each with its
  own counts and tile occupancy bar (while no replacement is chosen, the current strip
  takes the full window width instead), and its Replace composition tab hosts the same assembler
  directly. That frame returns false from `gui_convoy_assembler_host_t::show_composition_preview()`,
  which additionally hides the assembler's whole formation preview section, because the
  window's Replacement consist column shows the composition; a click on that column's strip
  removes the clicked vehicle through `gui_convoy_assembler_t::image_from_convoi_list()`.
  Both tabs carry a specification pane, and `fleet_replace_frame_t::update_hover_spec()`
  resolves the vehicle under the mouse in the window's preview strips each frame and passes
  it to `gui_convoy_assembler_t::set_host_strip_hover()`, so hovering a preview vehicle
  shows its specification exactly as hovering the depot's formation strip does.
  The window layout is described in
  [fleet management: interface](ex-15/fleet-management/interface.md#replace-window).
  The specification that `fleet_management_frame_t::fill_type_detail` adds to the Fleet type
  detail, and the depot's specification (`gui_vehicle_spec_t`), list the fuel rate, the fuel cost
  per kilometre including fuel duty, an
  `of which fuel duty` row, auxiliary fuel cost per hour (the tooltip explains
  the cost basis) and regenerative braking for a single-mode vehicle. For a
  multi-mode vehicle, the traction-mode table has one row per mode with the
  mode's power, speed and range, fuel rate, auxiliary fuel cost, regenerative
  braking, fuel cost and fuel duty. Auxiliary fuel and regenerative braking are
  defined in [fuel UI exposure](ex-15/fuel-ui-exposure.md).
- Fleet Management's object choices use `fleet_selector_t` and `fleet_picker_frame_t`
  (gui/fleet_management_frame.*). `fleet_selector_t` is one selected object in a form: for a
  vehicle type or a Consist it shows the type's side-view image or the Consist's front-vehicle
  image; for a line it shows the line's colour plate from `gui_line_lettercode_t`; for a depot it
  shows the `gui_depotbox_t` glyph. The horizontal form puts the glyph or image, the object's
  name and a `button_t::roundbox` in one row; the button text is **Choose vehicle type...**,
  **Choose consist...**, **Choose line...** or **Choose depot...** by object class. The
  constructor's `stacked` argument selects a one-column form with the glyph or image above the
  name above the button, and its `choose_text` argument replaces the default button text in
  either form. The selector for a line-bound consist-order schedule is the stacked form with the
  button text **Select consist...**. A picker that lists consists with a Home depot column fills
  that cell from `fleet_consist_home_depot_text` (gui/fleet_management_frame.*), which writes the
  home depot's name and map coordinates, the map coordinates alone when no depot stands at that
  position, or the translated **Not set** when the consist records no home depot;
  `fleet_consist_picker_model_t` and `representative_consist_picker_model_t` both call it.
  `fleet_picker_frame_t` is the one picker window for every object class. A `fleet_picker_model_t`
  supplies the object-specific parts: the title, column headers and widths, the candidate rows,
  the current selection, the optional filter criterion and the report back to the host. There are
  four models in `gui/fleet_management_frame.cc`: vehicle type, Consist, line and depot. The frame
  itself owns the fixed header whose columns are
  sort buttons, the `gui_scrolled_list_t` of `fleet_row_t` rows, the optional waytype tab strip,
  the optional **Show all** control, `Choose` and `Cancel`, and the liveness record that prevents
  a picker from calling a host window the player has closed. Multi-select is a constructor
  parameter: the same frame enables `gui_scrolled_list_t::enable_multiple_selection()` for a
  multiple-line choice and leaves it off for a single-object choice. A filter is a
  `fleet_line_filter_t` or `fleet_consist_filter_t` passed to the model, so the Replace window,
  the action window and the policy line scope use the same filter and **Show all** mechanism
  with different acceptance criteria. The Replace window's scope pickers, `fleet_action_frame_t`'s
  line and depot pickers, `fleet_plan_frame_t`'s step pickers, `fleet_policy_frame_t`'s
  replacement-type picker and the policy line-scope picker all use this one class and its models.
  Mutually exclusive choices in these windows are `button_t::roundbox_state` buttons;
  `button_t::square_automatic` checkboxes are used only for independent options.
- The window manager is gui/simwin.*: `create_win`/`destroy_win`/`top_win`/`modal_dialogue`;
  `magic_numbers` identify singleton and per-player windows; `wintype` flags are `w_info`,
  `w_do_not_delete`, `w_no_overlap`, `w_time_delete`; `win_get_magic` finds an open window by
  id; `rdwr_all_win` persists savable windows.
- `modal_dialogue` runs its own event loop and, when given a `karte_t*`, calls
  `karte_t::sync_step()` and `karte_t::step()` on that world. It does not call them after the
  modal window has been closed by an action in `check_pos_win`, while another window is open
  over the modal, or while the world is being destroyed or is already stepping. This keeps a
  new-map or load action from replacing the map in the middle of a step.
- components/ holds the widget library: buttons, labels, checkboxes, combo boxes, scroll
  panes, tab panels, charts, list rows, the convoy assembler, and so on.
- `button_t::draw` (components/gui_button.cc) adds `D_H_SPACE` to the gap between the
  text area and a button image placed on the right.

## Toolbars

`tool_selector_t` (gui/tool_selector.*) draws the icons of the main menu bar and of each floating toolbar. When more tools exist than fit in the window, `tool_selector_t::draw` draws an arrow at the edge in the direction of the tools that are out of view. `tool_selector_t::infowin_event` tests the four arrow rectangles on a left-button release and calls `tool_selector_t::scroll_tools`, which moves `tool_icon_disp_start` by one icon and clamps it to the number of tools. A wheel event calls the same function with a step of minus one for `IS_WHEELUP` and plus one for `IS_WHEELDOWN`. The hit test and the draw path share `has_left_arrow`, `has_up_arrow`, `has_right_arrow` and `has_down_arrow`, so an arrow that is drawn has a matching hit test. Dragging still scrolls the toolbar through the existing `offset` mechanism. `tool_selector_t::scroll_tools` resets `offset` to zero on every step, so a drag that left a partially visible icon snaps to whole icons and the arrow at the opposite edge becomes visible again.

## Message ticker

The message ticker is the strip that shows scrolling messages between the main view and the status bar. `ticker::get_start_y()` (simticker.*) returns its top screen row: `win_get_statusbar_height()` when `env_t::menupos` is `MENU_BOTTOM`, otherwise `display_get_height() - TICKER_HEIGHT - win_get_statusbar_height()`. `ticker::draw()` and `ticker::redraw()` draw the strip from that row.

When the ticker has messages, `check_pos_win()` (gui/simwin.cc) consumes pointer events in the rows from `ticker::get_start_y()` up to but excluding `ticker::get_start_y() + TICKER_HEIGHT`. A left click in those rows centres the main view on `ticker::get_welt_pos()` when that position lies within the map limits. Under `USE_SOFTPOINTER`, `display_flush_buffer()` (display/simgraph16.cc) uses the same rows to call `ticker::set_redraw_all(true)` when the pointer is over the strip.

## Combobox popups

A `gui_combobox_t` (gui/components/gui_combobox.cc) draws a closed box with a text field and left and right arrow buttons. Its popup is the `gui_scrolled_list_t droplist`, which becomes visible on the first left-button release inside the component (`gui_combobox_t::infowin_event`). When the popup opens, its width is the larger of the closed box's width and the row container's minimum width from `gui_scrolled_list_t::get_content_min_width()` plus `D_SCROLLBAR_WIDTH` (the theme constant in gui/gui_theme.h) to reserve space for the vertical bar. The width is capped at the distance from the popup's left edge to the right edge of the window returned by `win_get_top()`. The popup is left-aligned with the closed box. Horizontal scrolling is disabled on the droplist (`gui_combobox_t` calls `droplist.set_show_scroll_x(false)`), so the popup shows a vertical bar only when the space available for the list is smaller than the height of its rows. `gui_combobox_t::set_size` keeps the popup's width while it is open, because the `gui_aligned_container_t` that holds the combobox re-lays out the closed box on later draws.

## Enlarge the Map window

`enlarge_map_frame_t` (`gui/enlarge_map_frame_t.cc`) adds land to a running world. `enlarge_map_frame_t::action_triggered` copies the Number of big cities, Number of city clusters and City cluster size inputs to `env_t::number_of_big_cities`, `env_t::number_of_clusters` and `env_t::cluster_size` before calling `karte_t::enlarge_map`, and restores the running game's values afterwards. `karte_t::distribute_cities` and `stadt_t::random_place` read those settings when placing the new towns. `enlarge_map_frame_t::update_preview` fills `info_x_size` and `info_y_size` with the new map's width and height in kilometres from `settings_t::get_meters_per_tile`, and limits Number of city clusters to one third of Number of cities. An edit to `inp_number_of_towns` sets `changed_number_of_towns`; until that edit, `enlarge_map_frame_t::update_preview` recalculates the city count from the change in map area, and afterwards the entered count stays in place.

## Depot header

The depot title row shows the depot name input, the electrification bolt when the
depot's way is electrified, the fuel symbol for the depot's traction type, and the
traction-type text. `depot_frame_t::init` resolves the fuel symbol with
`get_engine_fuel_symbol`; a depot that accepts several traction types uses the
generic `skinverwaltung_t::vehicle_fuel` drop, and a single electric depot uses
the small `skinverwaltung_t::electricity` bolt rather than the 21x27
`vehicle_fuel_electric` table symbol. A depot with no powered traction types hides
the fuel symbol.

## Depot livery selector

The depot window's livery selector (`livery_selector`, a `gui_combobox_t` in
`gui/components/gui_convoy_assembler.*`) lists the livery schemes that are
available in the current year and supply a livery for at least one vehicle type
in the purchase list. `gui_convoy_assembler_t::build_vehicle_lists()` rebuilds
that list and hides the whole row when the list is empty. The row is the
`cont_livery` container, which holds the `Livery scheme:` label, the selector and
the `lb_livery_counter` label. A combobox with no elements draws its two arrows
over one another, so leaving the empty selector visible shows overlapping
arrows.

## Depot labels and maintenance bar in the main view

`grund_t::display_overlay` draws a depot name above every depot when
`env_t::show_depot_names` is true. The flag defaults to true for new games and is
a display preference stored in the game's settings, so a savegame made with the
flag off keeps that choice. `tool_show_depot_name_t` (simtool.h) toggles the flag,
and the **Show depot names** checkbox in `label_settings_t`, on the
Tooltips/overlays tab of `color_gui_t` (gui/display_settings.cc), sets it for the
session.

Depot names use `display_text_label`, the function that draws stop names. The
label therefore follows the label-visibility bit `env_t::show_names & 1` and the
label style in `env_t::show_names >> 2`. The label appears for every depot
regardless of its owner.

`depot_t::display_status` (simdepot.cc) draws a vertical maintenance bar when the
station waiting-bar bit `env_t::show_names & 2` is set and
`settings_t::get_simplified_maintenance()` is false. The bar uses the
`haltestelle_t::display_status` style: a `D_WAITINGBAR_WIDTH` wide bar with grey
edges, above the depot name. Its lower green segment is proportional to the
count from `depot_t::count_in_progress_depot_jobs()`, which counts the vehicles
in `depot_t::maintenance_queue` whose job is in progress. The scale is
`max(1, building_desc_t::get_max_vehicles_under_maintenance())`, the depot's
maintenance places. The upper segment represents vehicles waiting in the queue:
its length is proportional to the number of waiting vehicles, and its colour is
`COL_CAUTION` while the queue is shorter than 1.3 times the number in progress,
`COL_WARNING` from 1.3 up to twice that number, and `COL_DANGER` at twice or
more. With a waiting queue and no vehicle in progress, the upper segment is
`COL_DANGER`. When both counts are zero, `depot_t::display_status` returns before
drawing.

## Depot vehicle specification

The specification below the depot vehicle list is `gui_vehicle_spec_t`
(gui/components/gui_convoy_assembler.*). The main view has three columns:
technical data on the left, prices in the middle and operational data on the
right. The technical column shows the maximum speed, weight, axle load, way wear
factor, brake force, rolling resistance, range, runway length, power, gear and
regenerative braking percentage. Its headings use `gui_table_header_with_symbol_t`
where the theme provides a symbol (`tooltip_speed`, `tooltip_weight`,
`tooltip_durability`, `tooltip_distance`, `vehicle_range`, `tooltip_length`,
`vehicle_fuel_electric` and `vehicle_fuel`) and keep the same 22-pixel symbol
padding when a heading has no symbol, so the labels stay aligned. For a powered
vehicle, a `Pulls:` heading with the `tooltip_weight` symbol is followed by
indented rows, one for each distinct speed, in the form `At <speed> km/h:` and
`<weight> t`: the first row gives the weight the vehicle can haul at its highest
speed (`min_weight` at `max_speed`) and, where the lower speed differs, a second
row gives the heavier weight it can start from rest (`max_weight` at
`min_speed`). Each speed occupies its own row, with no ellipsis between them.

The middle column begins with the capacity block, which uses the same
four-column row style as the price rows: a symbol cell, a label cell and two
value cells. For a vehicle with capacity, the header row shows the freight
category symbol, `Capacity:`, the total normal capacity, the freight mass and
the category name. Each accommodation class with capacity adds a row with an
empty symbol cell, the accommodation name in the label cell, the class capacity
right-aligned in the first value cell and an empty second value cell; the class
number is omitted. An overcrowded-capacity row with `SYMBOL_OVERCROWDING` and
`overcrowded_capacity` follows where present. A single-class freight vehicle with
a mixed-load prohibition shows a mixed-load prohibition row in place of the
class rows. For a passenger vehicle with at least one class with capacity, a
`Comfort:` header row follows the class rows and any overcrowded-capacity row:
the comfort symbol occupies the symbol cell, `Comfort:` the label cell, and `Max.
comfortable` and `Max. tolerable` the two value cells, carrying the tooltips
`Max. comfortable journey time` and `Max. tolerable journey time`. Each
passenger class with capacity then adds a comfort row with an empty symbol cell,
the accommodation name in the label cell and the maximum comfortable and
tolerable journey times in the two value cells. A vehicle with no capacity shows
the goods symbol and `this_vehicle_carries_no_good` in weak text. A non-zero
maximum loading time adds a `Loading time:` row with `skinverwaltung_t::waiting_time`
and the minimum and maximum times; a catering level adds a `Catering level:` row
with `skinverwaltung_t::passengers`, or a travelling post office row with
`skinverwaltung_t::mail`. The purchase price, or
the upgrade price, the refund or scrap value, or the second-hand sale price
according to the selected action, follows below, then distance-based and fixed maintenance, the
fuel rate, the fuel cost, the duty component, the auxiliary fuel cost per hour,
the staff cost and the initial overhaul cost. The fuel rate is the reference fuel consumption
per kilometre at the mode's design speed (`vehicle_desc_t::get_mode_topspeed(mode)`)
and the model's reference mass (`vehicle_desc_t::get_fuel_ref_weight_kg()`); its
tooltip names both. The fuel cost is the net fuel price plus fuel duty for the
vehicle's waytype; the single-mode specification adds an `of which fuel duty`
row below it when the duty is above zero. The auxiliary fuel cost per hour
appears when the mode draws auxiliary fuel. A second-hand listing adds delivery cost and total
rows below the sale price, and a return-to-service row for a mothballed listing.
When the listing has companion vehicles that must run with it (see
[the second-hand vehicle market](ex-15/economy-and-vehicles.md#second-hand-vehicle-market--implemented)),
a `Coupled vehicles (N):` row shows their combined sale, delivery and
return-to-service cost, and the Total includes that amount. The Total label is
indented by extra padding and its value uses `SYSCOL_TEXT`, so indentation rather
than colour marks the total.
The staff cost is followed by one row per staff type with the paid
headcount and monthly wage. Headcount is
`vehicle_desc_t::get_staff_hundredths()` rounded up per type plus
`vehicle_desc_t::get_drivers()`, matching the per-type rounding in
`convoi_t::get_salaries`; those two kinds of staff make up the `staff_cost` row.
A staff type that the type declares in `vehicle_desc_t::consist_staff` adds
`(per consist)` to its row label, shows the declared number of people in the
count cell and a dash in place of the wage, with a tooltip stating that the
consist pays that type once.

The right column places the way constraints in a three-column table
`constraint_table`: a symbol cell and a two-column label area. Group headings
use `gui_table_header_t` with `SYSCOL_TH_BACKGROUND_LEFT`; item rows use
`gui_table_cell_buf_t` with `SYSCOL_TD_BACKGROUND` and 22-pixel left padding, so
item labels sit indented under their heading. Way constraints explain
`MUST USE:` (the permissive mask, with an item for a tall vehicle's bridge
clearance) under the `skinverwaltung_t::alerts` image 4, `MAY USE:` (the
prohibitive mask) under image 0, and `Mode constraints:` under image 4 with one
row per constraint of each traction mode that declares mode-specific
constraints, labelled `<mode>: <constraint>`. Item names come from the
translated `karte_t::get_way_constraint_name_key()` text (`Permissive
<waytype>-<bit>` or `Prohibitive <waytype>-<bit>`), and the item symbol comes
from `get_way_constraint_symbol()`, which resolves the pakset translation key
`way_constraint_permissive_<waytype>_<bit>_glyph` or
`way_constraint_prohibitive_<waytype>_<bit>_glyph` to a menu skin image.

The coupling conditions are a separate full-width block below the three
columns, built by `add_coupling_constraint_columns()` and added only when
`vehicle_desc_t::has_coupling_constraints()` is true. The block is a two-column
table with one row per face. The first cell holds the `Front coupling:` or
`Rear coupling:` heading with the `skinverwaltung::reverse_arrows` image and
keeps the width of its text; the second cell holds that face's groups table,
which has a label column and three item columns, each an icon cell and a name
cell. Each of the `Requires:`, `Requires one of:` and `Provides:` groups in that
order puts its heading in the label column of its first row and up to three
categories along that row; further categories continue in the next rows, whose
label cell is empty. The three item columns share the window width, so a type
with many categories costs one row per three categories. A category carries the
glyph from `get_coupling_constraint_symbol()` (translation key
`coupling_constraint_<n>_glyph` resolved to a menu skin image), the short name
from `karte_t::get_coupling_constraint_name()` (translation key
`coupling_constraint_<n>_name`), or the category number where the pakset names
none; when `karte_t::get_coupling_constraint_description()` supplies a long
description different from the short name, the row uses it as a tooltip.
`add_coupling_constraint_item()` draws one category for both this block and
`add_coupling_constraint_rows()`, the three-column form that
`vehicle_detail_t` uses. The item icon reserves the icon slot horizontally
only, so a block with many rows stays about one text line per row.
[coupling-and-crew](ex-15/coupling-and-crew.md) describes the rule and the keys.

`gui_convoy_assembler_t::update_vehicle_info_text` rebuilds the specification when
the vehicle under the pointer changes and then calls
`gui_convoy_assembler_t::fit_spec_width()`, which widens the depot window and its
minimum width through `depot_frame_t::grow_width()` when the specification is
wider than the viewport; the viewport does not scroll sideways. The window only
grows, up to the display width. While the pointer is over `scroll_vspec`,
`update_vehicle_info_text` leaves the last shown specification in place instead
of clearing it when no vehicle list entry is hovered, so the player can read the
specification after leaving the list.

Immediately below the vehicle name, the specification states `New vehicle` for a
purchase-list entry that buys a new vehicle, `Already owned stock` for a loose
vehicle already in the depot (loose stock), or `Second-hand vehicle` for a market
listing. A vehicle already in a Consist has none of these lines. An entry for
loose stock shows a `Sale value:` row, the vehicle's
`vehicle_t::calc_sale_value()`, instead of a purchase price. For a second-hand listing, a further line shows `Seller: <company>` and
`Listed: <year-month>`. The `Seller:` and `Listed:` labels use
`SYSCOL_OUT_OF_PRODUCTION`; the company name uses the seller's player colour,
`color_idx_to_rgb(seller->get_player_color1() + env_t::gui_player_color_dark)`,
matching the company name in other windows. A further line shows
`Available: <n>`, the number of vehicles of the same type offered for sale by
other companies in the world market, with a tooltip explaining the count. The
count is separate from the vehicle count badge in the purchase list, which
second-hand entries do not show.

The operational column shows the introduction and retirement dates, an
availability bar with the numeric availability, the way constraints and, when
the descriptor provides them, the minimum availability, one overhaul interval
row for each configured limit, the overhaul cost, the maintenance interval and
the replenishment time for vehicles with a non-zero range. The overhaul interval
rows show the distance limit in kilometres, the time limit in months and the
aircraft flight-cycle limit in flight cycles, where a flight cycle is one takeoff
and landing. A descriptor limit of 0 disables that limit. When the descriptor
configures at least one overhaul interval and the overhaul cost is non-zero, an
`Overhaul cost` row follows the overhaul interval rows. It shows
`vehicle_t::get_overhaul_cost()` for an existing vehicle instance, including a
loose stock vehicle or a second-hand listing, and
`vehicle_desc_t::get_initial_overhaul_cost()` for a new-vehicle entry. The
replenishment time is shown as `H:MM:SS`, or `M:SS` below one hour, by
`karte_t::sprintf_time_secs`. The row is shown for every vehicle with a non-zero
range; a descriptor with a zero replenishment time shows `0:00`. Overhaul and
maintenance distances are formatted with `number_to_string`, which applies the
configured thousands separator. For a vehicle in a depot convoy, and for an entry
for loose stock or a second-hand listing, availability is the hovered vehicle
instance's `vehicle_t::get_availability()`; for a new-vehicle entry it is
`vehicle_desc_t::get_starting_availability()`.

A multi-mode vehicle replaces the single `Max. speed`, `Range`, `Power`, `Gear`
and fuel rows with a full-width traction-mode table below the three columns. The
table has one header row and one row per declared mode in priority order, with
an icon column and the columns `Mode`, `Power / tractive effort`, `Max. speed`,
`Range`, `Fuel rate`, `Fuel cost`, `Fuel duty`, `Auxiliary fuel cost` and
`Regenerative braking`. The `Fuel cost` column is the net fuel price plus fuel
duty; `Fuel duty` is the duty component and is part of that total. `Auxiliary
fuel cost` is money per hour and its tooltip explains the cost basis;
`Regenerative braking` is a percentage. The
icon column carries the mode's fuel symbol; the Mode cell carries the mode number
and the translated `vehicle_builder_t::engine_type_names` text. The column
spacing leaves a fixed gap between the icon and the mode text. Electric mode uses
the small `skinverwaltung_t::electricity` bolt rather than the large
`vehicle_fuel_electric` table symbol. A range of zero shows `unlimited`; an
electric mode's cell has a tooltip that electric mode draws from the electrified
way, so its range is unlimited while the way is electrified. The fuel rate uses
`Wh/km` for electric, battery, fuel-cell and hydrogen modes, `mL/km` for diesel,
petrol and bio modes and `g/km` for steam. Mode Way Constraints appear in the
constraint table under `Mode constraints:` as one row per constraint of each
mode that declares them. The removed
single-mode rows make room for the table in the common two- and three-mode cases.

`gui_vehicle_spec_scrollpane_t` reserves the larger of half `D_DEFAULT_HEIGHT` and
30 label rows plus `D_MARGIN_BOTTOM`. The reserve includes one overhaul interval
row per configured limit (distance, time and flight cycles), the overhaul cost
row, the condition rows, one extra row and the margin, keeping the common
three-column specification, including an overcrowded-capacity row and the
coupling block, from showing a vertical scrollbar at the default window size. A
taller specification scrolls inside the fixed viewport; the depot window keeps
this fixed height so that the
layout does not change while the pointer moves across the vehicle list.

`gui_vehicle_spec_t` also shows rows describing the condition of the hovered
vehicle when it is an existing `vehicle_t` in a consist in the depot, a loose
vehicle in the depot, or a second-hand listing. The rows show the date manufactured
(`vehicle_t::get_purchase_time()`), the odometer
(`vehicle_t::get_km_since_new()`), the current wear-adjusted running cost
(`vehicle_t::get_running_cost()`), the last overhaul date and count
(`vehicle_t::get_overhaul_time()`, `vehicle_t::get_overhaul_count()`); for each
configured overhaul limit, the current count against that limit
(`vehicle_t::get_km_since_last_overhaul()`,
`vehicle_t::get_months_since_last_overhaul()` and
`vehicle_t::get_takeoffs_since_last_overhaul()`); the distance since the last
maintenance (`vehicle_t::get_km_since_last_maintenance()`) and since the last
replenishment (the full `vehicle_desc_t::get_range()` less
`vehicle_t::get_remaining_range()`); the remaining range for a vehicle with a non-zero
`vehicle_desc_t::get_range()`, from `vehicle_t::get_remaining_range()`; whether
`vehicle_t::is_overhaul_due()` is true; and a `Mothballed` row when
`vehicle_t::get_is_mothballed()` is true. A new-vehicle entry in the purchase
list has no instance and shows only the descriptor values.

When `settings_t::get_simplified_maintenance()` is true, the availability row
shows the disabled notice instead of the availability bar, and the overhaul
interval rows, overhaul cost row, maintenance interval, replenishment time,
minimum availability, initial overhaul cost, last overhaul, Next overhaul rows,
since-last-maintenance and Overhaul due cells use `SYSCOL_TEXT_INACTIVE` with the
tooltip "Disabled in simplified maintenance mode." The range and
since-last-replenishment rows remain active because range still limits the
distance between consecutive stops.

For a consist in the depot, the `Range` row shows
`convoi_t::get_min_remaining_range()` and `convoi_t::get_min_range()` as
"remaining / full km". The replenishment row shows the longest
`vehicle_desc_t::get_replenishment_seconds()` among the consist's ranged
vehicles, formatted with `karte_t::sprintf_time_secs`; the stored-consist
countdown uses `convoi_t::get_limiting_replenishment_time()` and is also shown
in that clock format. For a consist in
`convoi_t::INITIAL` with a recorded `convoi_t::arrival_time`, the row also shows
the time remaining before its range is restored, or "Ready". The Range tooltip
states that the remaining value is the range the consist would have if started
now. In simplified maintenance mode the replenishment-time row shows "-" and is
inactive, and a stored consist shows "Ready" because `convoi_t::start()`
replenishes it immediately.

`gui_availability_bar_t` (gui/components/gui_speedbar.*) fills the whole track
to the supplied availability percentage in one colour: red below 25 percent,
orange below 50, yellow below 75 and green at or above 75. At 100 percent the
whole bar is green. The caller draws the numeric value beside the bar; the bar
itself carries no text.

The price table and the operational availability and interval rows use small
theme symbols in a separate icon column; the range row places its symbol beside
the value. The symbols are `VehiclePrice`, `VehicleMaintenance`, `VehicleStaff`,
the fuel symbols, `VehicleAvailability`, `VehicleOverhaul`, `VehicleRange` and
`VehicleReplenishment`, registered in `simskin.cc`. They are backed by cells 5.0
to 5.7, 6.2 to 6.7 and 7.2 to 7.4 of the theme's `symbols.png`; the large Old
Railway theme uses `symbols-large.png`. `VehiclePrice` and `VehicleStaff` reuse reduced
versions of the existing `TooltipCost` and `StaffCost` artwork.
`VehicleMaintenance` is a dedicated spanner. `VehicleOverhaul` is a gear inside
a circular arrow, representing the recurring overhaul cycle.

The fuel row selects its symbol from the vehicle's traction type:
`VehicleFuelSteam` is a coal pile; `VehicleFuelDiesel`, `VehicleFuelPetrol` and
`VehicleFuelTurbine` are black, dark brown and kerosene-coloured drops;
`VehicleFuelBio` is a hay pile; `VehicleFuelFuelCell` is a fuel-cell stack;
`VehicleFuelHydrogen` is a pale blue drop; `VehicleFuelBattery` is a battery;
electric traction uses `VehicleElectric`, a reduced table-size version of the
existing red `Electricity` bolt. `VehicleFuel` is
the generic amber drop for a powered vehicle with an unrecognised traction type;
sailing traction shows no fuel symbol.

The general themes use a modern palette, the two Old Railway themes a brass and
sepia palette, and the two high-contrast themes a black, white and yellow
palette. A theme without a symbol shows the text without it, and rows without a
symbol keep an empty icon cell so the columns stay aligned.

`gui_vehicle_spec_scrollpane_t` holds the specification at a fixed height: the
larger of half `D_DEFAULT_HEIGHT` and 30 label rows plus `D_MARGIN_BOTTOM`, or the
height that `gui_convoy_assembler_t::fit_spec_viewport()` gives it in the Replace
window. A specification taller than the viewport scrolls inside it, with the
vertical bar appearing; the horizontal bar stays hidden. The minimum
width is the specification content width plus `D_H_SPACE`, so the frame widens
to fit the three columns instead of clipping or scrolling sideways.
`gui_convoy_assembler_t::set_default_spec` shows the first vehicle of the active
tab after the vehicle lists are rebuilt, so the frame's minimum size is
calculated with a populated specification from the start. The convoy
specification table also shows the selected convoy's remaining range
(`convoi_t::get_min_remaining_range()`), the smallest non-zero
`vehicle_desc_t::get_range()` in the convoy, and its limiting replenishment time
(`convoi_t::get_limiting_replenishment_time()`) when the convoy contains a
vehicle with a non-zero range. In simplified maintenance mode the replenishment
time header and value are inactive and the value shows "-"; the range row stays
active. The term limiting replenishment time is defined
in [range-stops-replenishment](ex-15/range-stops-replenishment.md).

### Assembled consist summary symbols

`formation_section` has two rows. The first row holds the formation strip and
vehicle counts on the left and the class manager button and fare-capacity pane on
the right. The second row holds `cont_convoi_spec`, whose summary table
`convoi_spec_table` spans the full width of the window. `convoi_spec_table` has
six columns, three label/value pairs, in five fixed rows:
- Row 1: `Cost:`, `maintenance`, `Max. speed:`.
- Row 2: `Time to max. speed:`, `Weight:`, `Power:`.
- Row 3: `Max. axle load:`, `Max. brake force:`, `Way wear factor`.
- Row 4: `lb_convoi_brake_distance` spanning two cells, `Rolling resistance:`,
  `Range`.
- Row 5: `Staff:`, total headcount, `staff_cost`, total monthly staff cost,
  `replenishment_seconds`, replenishment value.

The summary reads `Max. speed:` from `lb_convoi_speed`: when `min_speed` equals
`max_speed` it shows `min_speed km/h`; otherwise it shows
`min_speed km/h (max. max_speed km/h)` through the translation key
`" %d km/h (max. %d km/h)"`, where `min_speed` is the speed the consist can hold
at its maximum load, or at the heaviest load it can start from rest when it
cannot start fully laden, and `max_speed` is the highest speed it can reach on
the flat.
`lb_convoi_accel_time` is filled in `update_convoi` from
`convoy_t::calc_acceleration_time()` at `min_speed` with the tare and fully laden
weights; it shows one `%.2f sec` value when both times agree, a
`tare - laden` range otherwise, and `Unreachable` when the time is zero. The
translation keys for the `Time to max. speed:` heading and both tooltips are in
`simutrans/text/en.tab`.

`gui_convoy_assembler_t::add_consist_spec_header` adds the headers of
`convoi_spec_table`. It uses `gui_table_header_with_symbol_t` when the theme
defines the symbol: `skinverwaltung_t::vehicle_price` for Cost,
`vehicle_maintenance` for maintenance, `tooltip_speed` for maximum speed and the
time to reach it, `tooltip_weight` for weight and maximum axle load,
`vehicle_fuel_electric` for power, `tooltip_distance` for maximum brake force,
`tooltip_durability` for the way wear factor, `tooltip_speed` for rolling
resistance, `vehicle_range` for range, `vehicle_replenishment` for time to
replenish and `vehicle_staff` for the staff headcount. The helper reserves the
22-pixel symbol column with `set_padding`, so the text starts after the icon. It
uses the symbol only when its visible width and height are at most
`LINEASCENT + 2`; larger theme symbols, such as the tooltip symbols, are omitted
so the compact summary rows stay at text height. A theme without a suitable
symbol shows the text without an icon.

The staff heading cells in row 5 are the static `convoi_staff_total` and
`convoi_staff_cost_total` cells. `gui_convoy_assembler_t::update_convoi_staff`
updates their values on every rebuild and appends one dynamic row per staff type
whose `convoi_t::get_staff_count()` is not zero: its name in column 0 with the
staff type description as its tooltip, its headcount in column 1, `(per consist)`
in column 2 where `convoi_t::get_consist_staff_count()` equals the whole figure,
its monthly wage in column 3, and two empty cells in columns 4 and 5 to complete
the six-column row. Counts and wages are left-aligned like the other summary
values; the name and `(per consist)` reserve the 22-pixel symbol column like the
other rows. The dynamic cells are kept in `convoi_staff_components` and removed
from `convoi_spec_table` before a rebuild; the rows are rebuilt only when the
month, headcounts or per-consist flags change.

## Depot candidate notice

The row under the depot vehicle list that reported the axle-load limit is the
member `lb_candidate_notice` (`gui_label_buf_t`).
`gui_convoy_assembler_t::update_candidate_notice` fills it for the entry under the
pointer. A candidate that the current action cannot add names the category that
the candidate requires and the adjacent end does not provide, or the category
that the adjacent vehicle requires and the candidate does not provide, or says
that it cannot couple to this vehicle; a candidate that cannot stand at the end
of an empty composition says so. Category names come from
`append_coupling_category_names()`, which uses
`karte_t::get_coupling_constraint_name()` and the category number where the
pakset supplies no short name. An entry whose only obstacle is the axle load
reads `too heavy`.

## Consist details window

`gui_convoy_spec_table_t` (gui/convoi_detail_t.*) uses
`gui_table_header_with_symbol_t` for the first-column row labels that have a
specification symbol: range, replenishment time, power, fuel per km, auxiliary
fuel cost per hour, regenerative braking, distance-based maintenance cost, fixed
maintenance cost, fuel cost, maintenance interval, overhaul interval, overhaul
cost, staff cost and value. The fuel per km row also draws the traction-specific
fuel symbol for the active mode in each vehicle cell; the fuel cost row shows the
net fuel price plus fuel duty per kilometre at the mode's design speed, and the
`of which fuel duty` row below it shows the duty component and its consist total.
The auxiliary fuel cost row shows money per hour, with the cost basis in its
header tooltip, and the regenerative braking row shows a percentage. Both rows
use the active mode.
`gui_convoy_spec_table_t` and `gui_vehicle_maintenance_t` read the consist's
active traction mode (`convoi_t::get_traction_mode()`) through
`vehicle_desc_t::get_mode_index()` and fall back to the first mode when a vehicle
does not have that mode. A multi-mode vehicle's Traction type cell appends the
active mode's 1-based number and the mode count as ` (n/total)`, and its header
tooltip states that the table shows the mode in use.
The rated-speed row follows the active mode. Its header tooltip explains that
the value is the speed the vehicle can sustain while hauling the heaviest load it can start
from rest on level track at full power. The selected-vehicle
panel uses the active mode for its fuel cost, fuel duty, auxiliary fuel cost and
regenerative braking rows. The staff cost row shows
each vehicle's monthly wage and the consist total in the summary column. It is
preceded by one row per staff type used by the consist, showing the paid
headcount per vehicle (`convoi_t::get_vehicle_staff_count()`) and the consist
total (`convoi_t::get_staff_count()`); the total rounds the combined hundredths
once per type, so it can differ from the sum of the vehicle cells for per-vehicle
staff, while the driver and per-consist cells add up to the total. A staff type
for which `convoi_t::get_consist_staff_count()` is not zero carries
`(per consist)` in its row header.
`gui_vehicle_maintenance_t` uses
`gui_availability_bar_t` for the per-vehicle availability bar, beside the
numeric percentage. Its overhaul-progress row is labelled **Next overhaul**;
the tooltip explains that the row shows the counter closest to its limit as
current / limit and that the bar shows the proportion of that limit used.

The fuel-symbol choice is shared with the depot specification through
`get_vehicle_fuel_symbol` (simskin.*), so both windows use the same
traction-to-symbol mapping.

`gui_convoy_spec_table_t::add_payload_table_header` gives the payload rows the
same symbol treatment through `get_payload_row_symbol`:
`skinverwaltung_t::goods` for mixed-load prohibition, `passengers` for the
catering level, `mail` for travelling post office, `waiting_time` for minimum and
maximum loading time, and `comfort` for maximum comfortable and tolerable journey
time. The constraints rows use `alerts` for too tall for low bridges and
`reverse_arrows` for tilting equipment. The staff-cost cell is a
`gui_staff_cost_cell_t`, which owns a `cbuffer_t` containing one line per staff
grade and exposes it as a tooltip; `gui_label_t::set_tooltip` stores the pointer,
so the cell owns the text.

The window opens at a height that fits the active tab. For a consist in a depot
the Details tab is active; `convoi_detail_t::init` records `tabstate` and calls
`convoi_detail_t::set_tab_opened`, whose `CD_TAB_SPEC_TABLE` case uses the
specification table's actual minimum height rather than the scroll pane's capped
minimum. The height is capped at the display height. The **Show images** option
defaults off because the formation panel above the tabs already shows the train;
enabling it rebuilds the table and resizes the window.

## Vehicle detail window

`vehicle_detail_t` (gui/vehicle_detail.cc) is the descriptor-only reference
window opened from the vehicle list and the consist-order editor. Its
maintenance table shows the purchase price, maintenance costs, average fuel
consumption per kilometre and regenerative braking percentage. The fuel
consumption is `vehicle_desc_t::get_reference_fuel_per_km(0)` with the unit from
`vehicle_desc_t::get_fuel_unit_name()`, at the first mode's design speed and the
model's reference mass. The window holds no `vehicle_t`, so it shows no live fuel
mass or fuel cost.

A type with coupling constraints also shows the categories of both faces below
the access row and above the specification tabs, in a three-column table with the
same rows as the depot specification: `vehicle_detail_t::update_components()`
calls `add_coupling_constraint_rows(&cont_coupling, veh_type)`, so the face
headings, `Requires:`, `Requires one of:` and `Provides:` group rows and
category rows with the pakset symbol, short name and description tooltip match
`gui_vehicle_spec_t`. `cont_coupling` is hidden when the type declares no
coupling constraint.

`vehicle_detail_t` has an upgrade tab listing the vehicle types that the
displayed vehicle type can upgrade from and to. Clicking a listed type calls
`vehicle_detail_t::set_pending_vehicle` on the window that contains the row;
the next draw calls `vehicle_detail_t::set_vehicle` with the queued type, so
that window switches to the clicked vehicle type. The deferral keeps the
clicked row alive while its own event is handled, because `set_vehicle`
rebuilds the upgrade tab. This applies to a window opened from the vehicle list
and to one opened from the consist-order editor.

## Depot stock and maintenance window

The **Depot stock** button in `depot_frame_t` opens `depot_stock_frame_t`
(gui/depot_frame.cc). The window has two scroll areas that expand when the window
is enlarged. The first shows one compact row per vehicle in `depot_t::vehicles`,
the depot's loose vehicle list, and one row per `second_hand_listing_t` whose
`second_hand_listing_t::seller_nr` is the depot owner and whose
`second_hand_listing_t::origin_depot` is this depot. A row shows the vehicle's
own side-view image in its current livery, the vehicle name, an availability bar
and percentage, the overhaul counter closest to its own limit (distance, months
or flight cycles), a colour-coded state box, a mothball checkbox with one
month's fixed maintenance beside it, a For sale checkbox and a Price number
input. The Since overhaul cell shows the counter with the greatest fraction
of its limit and names that limit's unit. It uses `COL_DANGER` when
`vehicle_t::is_overhaul_due()` is true. Its tooltip repeats the due state and
explains the choice; outside simplified maintenance mode, a vehicle with no
overhaul limit shows "no overhauls required" in weak text. The name cell starts
at a minimum width and takes any
extra horizontal space when the window is widened; the full name is also available
as a mouseover. The state box is green for an available or completed vehicle,
yellow for a vehicle waiting for a maintenance place or replenishing its range,
orange for work in progress, grey for a mothballed vehicle and
`SYSCOL_OUT_OF_PRODUCTION` for a vehicle offered for sale; its tooltip names the
state. A loose vehicle with no maintenance job but a future
`vehicle_t::depot_release_time` is replenishing and is not yet available to a
depot consist order.
`gui_colorbox_t::draw` shows the tooltip for both framed and unframed boxes, so a
plain colour box is still explained on mouseover. A mothballed vehicle's name uses
`SYSCOL_TEXT_INACTIVE`; a listed vehicle's name uses
`SYSCOL_OUT_OF_PRODUCTION`.

When `settings_t::get_simplified_maintenance()` is true, the Depot stock window
greys the Availability and Since overhaul headers and values, replaces the
availability bar with "n/a", sets the capacity readout to "n/a", and greys the
maintenance-queue headers. The queue shows "Maintenance queue disabled in
simplified maintenance mode." instead of "No maintenance jobs". The mothball
control, the State box and replenishment states remain active.

The mothball checkbox sends `TOOL_CHANGE_DEPOT` subcommand `'m'` with the
vehicle's index in that list; `tool_change_depot_t::init` calls
`vehicle_t::mothball()` or `vehicle_t::un_mothball()`. `vehicle_t::mothball()`
refuses a vehicle that is still coupled to a consist or has bio traction
(`vehicle_desc_t::engine_t::bio`, animal haulage), so the checkbox is disabled for
those vehicles and for a vehicle with depot work in the queue. The amount shown
beside the checkbox is `world()->calc_adjusted_monthly_figure(vehicle_t::get_fixed_cost(welt))`.
`mothball()` and `un_mothball()` pass `get_fixed_cost(welt)` to
`player_t::book_vehicle_maintenance()`, which applies the same
`calc_adjusted_monthly_figure()` adjustment, so the displayed amount matches the
amount actually booked.

The For sale checkbox sends `TOOL_CHANGE_DEPOT` subcommand `'h'` with the
clicked vehicle's index in `depot_t::vehicles` and the Price value.
`depot_t::get_vehicle_group_for_sale()` adds every vehicle in the clicked
vehicle's compulsory coupled set (defined under
[the second-hand vehicle market](ex-15/economy-and-vehicles.md#second-hand-vehicle-market--implemented)),
so the locomotive and its tender are listed together. The group leaves
`depot_t::vehicles` and is owned by `second_hand_market_t`; each row remains with
its checkbox ticked. Clicking a ticked checkbox sends `'j'` and returns the
whole coupled set to `depot_t::vehicles`. Changing the Price of a listed vehicle
sends `'k'`. The suggested price is `vehicle_t::calc_sale_value()` in whole
currency units. The Price arrows change the value by `get_price_step()`: one
percent of the suggested price, rounded down to 1, 2 or 5 times a power of ten,
with a minimum of one currency unit. The **Reset** button beside the Price input
restores the suggested price and, for a listed vehicle, sends `'k'` with the new
price. The checkbox is disabled when any vehicle in the coupled set is missing
from the depot's loose vehicle list, has depot work, has a future
`vehicle_t::depot_release_time`, or has the mothball flag set; the mothball
checkbox is disabled for a listed vehicle. A listed vehicle remains the
seller's asset and still incurs its monthly fixed maintenance through
`depot_t::new_month()`.

The second area lists each consist in `depot_t::under_maintenance` and each loose
vehicle job in `depot_t::maintenance_queue` with the same compact row shape: the
first vehicle's side-view image, the name, a state box, the queue position, the
remaining time, and the up and down priority buttons. The number of vehicles in
progress against `building_desc_t::get_max_vehicles_under_maintenance()` is shown
as `in progress/capacity` beside a maintenance spanner. The arrow buttons send
`TOOL_CHANGE_DEPOT` subcommands `'p'` and `'P'`.

Both tables have a compact single-line header row. The loose-vehicle headers are
Vehicle, Availability, Since overhaul, State, Mothball, For sale and Price; the
queue headers are Job, State, Order, Remaining and Priority. Every header except
Vehicle has a tooltip; the Mothball tooltip explains that both transitions charge
one month's fixed maintenance, the State tooltip lists the possible states, the
Since overhaul tooltip explains that the cell shows the counter closest to its
limit, and the For sale and Price tooltips explain the listing controls.
`gui_stock_table_t`
keeps its natural row heights but takes extra width from the window. It pins the
header widths while the column widths are distributed and stretches the headers
to their columns afterwards, so only the name column absorbs the extra width.
`rebuild()` recalculates the scroll-pane sizes after a row changes; without that,
toggling the mothball checkbox leaves the pane with a stale content size and it
can draw a partially scrolled or blank list.
`depot_t::prioritise_for_maintenance()` and
`depot_t::depriortise_for_maintenance()` call
`depot_t::move_consist_jobs_in_queue`, which moves the consist's waiting vehicles
to the front or back of the waiting jobs in `maintenance_queue`, renumbers
`vehicle_t::depot_queue_index` in queue order and calls
`depot_t::refresh_depot_queue()`. Jobs already in progress keep their place and
release time (`vehicle_t::get_depot_release_time()`). The mothball, sale and
queue controls commit through the tool system described in
[sync and determinism](sync-and-determinism.md), so every peer applies them; the
window is display-only otherwise.

`gui_depot_stock_scrollpane_t` gives each pane a minimum height of six or seven
label rows and no maximum height, so the frame's table layout gives extra window
height to the panes instead of keeping them at a fixed height.

`gui_image_list_t::draw` draws a vehicle count or locomotive number inside a
solid black badge at the top-left of the vehicle image, with
`SYSCOL_TD_TEXT_SELECTED` text. The badge is inside the cell, so the top of a
scroll pane cannot clip it, and the black background keeps a thin serif digit
legible. A new-vehicle entry leaves `gui_image_list_t::image_data_t::count` at
zero, so it has no count badge. An entry for loose stock uses `count` for the
number of vehicles of that type in the depot. A second-hand entry sets
`gui_image_list_t::image_data_t::second_hand` instead; `gui_image_list_t::draw`
draws a compact `2nd` badge in the same black badge style at the top-left of its
image, and the entry has no count badge. The badge is text, not a theme symbol,
so it stays small and legible over the vehicle image. The entries for loose
stock and the second-hand entries are inserted next to the new entry of the
same vehicle type, so the new, loose-stock and second-hand versions are adjacent
when the relevant filters are on; an entry with no matching new entry is
appended after the tab's other entries. Entries for loose stock follow the New
filter because they are an alternative to buying new.

## Line management Fleet tab

`schedule_list_gui_t` (`gui/schedule_list.cc`) adds maintenance controls to the
line management window. The **Fleet** tab has a **Depot maintenance places per
line** number input and Apply button. The number is
`simline_t::max_convoys_at_depot`: the maximum number of the line's consists that
may hold a maintenance place at one depot at the same time. The Apply button
commits `TOOL_CHANGE_LINE` command `'D'`. The input and button are disabled while
`settings_t::get_simplified_maintenance()` is true, with the tooltip "Disabled in
simplified maintenance mode."

The same tab has a **Vehicles due for overhaul** table. Each row is one vehicle
for which `vehicle_t::is_overhaul_due()` is true in a consist assigned to the
line. The columns are Vehicle, Consist and Due. The Due cell names each exceeded
limit: distance since the last overhaul against
`vehicle_desc_t::get_max_distance_between_overhauls()`, months since the last
overhaul against `vehicle_desc_t::get_max_months_between_overhauls()`, or flight
cycles against `vehicle_desc_t::get_max_takeoffs()` for an aircraft. In
simplified maintenance mode the table is replaced by the notice "Overhaul
tracking is disabled in simplified maintenance mode."

The tab also has the **Target consists** control, the **Fleet status** table
(Deployed, Held, Under maintenance, Total assigned, Pool consists available,
Maximum that can run now, and the held/pool monthly cost), the **Automatically
adjust consists to match demand** policy controls, the schedule-spacing controls
and a block for each depot entry in the schedule. A depot block has the counts
row. A block for an entry with an order also has a status line, one row per slot
with the count of available and in-maintenance vehicles, and a **Held consists**
row. The slot tooltips list the matching vehicle names. The layout is in
[interface](ex-15/depot-consist-formation/interface.md#fleet-tab); the spacing
behaviour is in [fleet and schedule-spacing synchronisation](ex-15/depot-consist-formation/fleet-spacing-sync.md).
The **Consists** tab (the `"Convoys"` source string) has no **Maintenance** column.

## Line management Staff tab

The **Staff** tab (`TAB_STAFF`, the last value of `info_tab_index_t`) shows the crew that the line's
consists need. `schedule_list_gui_t::update_staff_tab` fills `cont_staff`, a
`gui_line_staff_table_t` (`gui/components/gui_line_staff_table.cc`) inside the scroll pane
`scroll_staff`, when the selected line changes and once a second while the tab is open.

`gui_line_staff_table_t` is also added to the line detail of the Fleet Management window
(`fleet_management_frame_t::fill_line_detail`). The table has one row per staff type whose total is
not zero: the staff symbol (`skinverwaltung_t::vehicle_staff`), the staff type name built from the
`Staff type %i` key, with `karte_t::get_staff_type_description` as the tooltip when the pakset
supplies one, the number of the line's consists that need the type, the number of people and the
monthly cost. The last row totals the people and the cost. People and cost per type are the sum
over the line's consists of `convoi_t::get_staff_count(type)`, priced at
`karte_t::get_staff_salary` for the current month and adjusted once with
`karte_t::calc_adjusted_monthly_figure`. The component contains only the header and rows; the
counting rule and the states in which crew are paid are documented in the Line Management help
page, `simutrans/text/en/linemanagement.txt`.

## Line management Depots tab

The **Depots** tab lists each distinct depot in the line's schedule. The depot
icon is a `button_t` of type `button_t::depot_automatic` with
`depot_t::get_pos()` as its target position, so a left click moves the map and
the pointer to the depot. The row also shows the depot name, its map
coordinates, and the number of the line's consists currently in it.

A queue line below the depot row reports the maintenance places in use and the
total from `depot_t::count_in_progress_depot_jobs()` and the depot building's
`get_max_vehicles_under_maintenance()`, the waiting and completed jobs in
`depot_t::maintenance_queue`, and the number of loose vehicles in the depot. In
simplified maintenance mode this line is replaced by the notice "Maintenance
queue disabled in simplified maintenance mode."

Each of the line's consists in the depot then has a row with an open-window
button (`gui_convoi_button_t`), the consist name, its state and the remaining
maintenance time. The state names are Stored, Maintenance, Overhaul, Entering
depot, Leaving depot, Awaiting departure trigger, Replenishing, Shunting and In
depot. A maintenance or overhaul row also shows how many of its vehicles are in
progress, waiting and complete. A stored consist shows the remaining storage
replenishment time from `convoi_t::arrival_time`, or "Ready" when the time has
elapsed. The tab has an **Overhaul grouping percentage** number input and Apply
button that commit `TOOL_CHANGE_LINE` command `'O'`; the value is
`simline_t::overhaul_grouping_percentage`. The input and button are disabled in
simplified maintenance mode.

`schedule_list_gui_t::update_fleet_tab` and
`schedule_list_gui_t::update_depots_tab` rebuild their tabs' dynamic rows while
the tab is open, after `gui_tab_panel_t::set_size` has sized the tab. A
component that a rebuild adds keeps its constructed position at the container
origin until `gui_aligned_container_t::set_size` places it, and
`gui_scrollpane_t` calls that function only when the pane's own size is set. A
rebuild therefore ends by passing the tab's scroll pane (`scroll_fleet` or
`scroll_depots`) to `relayout_scrollpane`, which applies the pane's current
size twice: the first call lays the rebuilt components out, and the second call
recomputes the scrollbar visibility from the content's new size.

## Schedule editor entry rows and target selectors

Every stop row in the schedule editor window (`schedule_gui_t`, including the line-bound
`line_management_gui_t` subclass) shows a go-to-position button (`gui_schedule_entry_t::bt_pos`,
the glyph that jumps the map to the entry's coordinates) immediately before its coordinate
label (`gui_schedule_entry_t::lb_pos`). `schedule_gui_stats_t::update_schedule()` measures the
widest coordinate string among the schedule's entries and calls
`gui_schedule_entry_t::set_pos_text_width()` on every row with that width. The coordinate label
is right-aligned in a fixed width equal to that maximum plus `D_H_SPACE`, so the go-to-position
glyph occupies the same horizontal position in every row, and the space between the glyph and
the opening bracket of the coordinate text is at least `D_H_SPACE` and grows as the coordinate
text gets shorter.

The couple-target, uncouple-target and trigger-target controls in the right-hand pane of the
schedule window are `fleet_selector_t` rows. Each target has a line selector and a Consist
selector; the **Line** and **Consist** mode buttons show the selector that matches the active
mode and hide the other. A selector shows the selected line's colour plate or the selected
Consist's front-vehicle image, the object's name, and a button labelled **Choose line...** or
**Choose consist...**. The button is enabled only while its order is armed (`couple`,
`uncouple` or `send_trigger`) and `haltestelle_t::get_halt()` returns a bound handle for the
selected entry. Choosing opens `fleet_picker_frame_t` with
`schedule_target_picker_model_t`. The model lists the lines or Consists of the schedule's
waytype registered at the current stop (`haltestelle_t::registered_lines` or
`haltestelle_t::registered_convoys`); the line list excludes `old_line`, the line being edited.
A **No line** or **No consist** row clears the stored target. The picker reports the choice to
`schedule_gui_t::apply_picked_target()`, and `schedule_gui_t::refresh_target_selectors()` writes
the stored target and enabled state to the six selectors after each selection, arm change and
mode change.

## Schedule range-stop markers

`gui_schedule_entry_t::set_range_stop_marker(bool automatic, bool forced)` sets
the marker on a schedule row. A forced range stop uses
`skinverwaltung_t::refuel` image id 1 and the existing forced-stop tooltip. An
automatic range stop uses image id 0 and a tooltip explaining that the
remaining range does not reach the next replenishment point. A forced stop takes precedence; the
image is visible while either state applies.

`schedule_gui_stats_t::update_range_stop_markers()` recomputes the automatic
markers on every draw from `range_stop_full_km`, `range_stop_start_index` and
`range_stop_start_reversed`. It walks one Expanded Sequence from the start visit
with `schedule_t::increment_index()`. At each replenishment point it reads the
next replenishment distance in vehicle steps from
`route_distance_cache_t::sum_to_next_replenishment()` when the live cache matches
the displayed schedule, and otherwise calls
`schedule_t::find_next_replenishment_point_steps()`; the GUI never modifies the
cache. It marks the point automatic when the distance exceeds the remaining step
budget, or when there is no next replenishment point; an automatic point resets
the remaining step budget to the full range, otherwise the distance is subtracted.
The row cache compares the new automatic and forced flags and only redraws the
marker when they change.

A consist-bound view sets the full range from `convoi_t::get_min_range()`, the
remaining step budget from `convoi_t::get_min_remaining_range_steps()`, the start
visit from the consist's current schedule position and the direction from
`convoi_t::get_reverse_schedule()`. A line-bound view sets the full range from
`simline_t::get_min_range()` and starts at entry 0 with the full range in steps.
A line with no consist shows no automatic markers and displays "No consist
assigned" in place of the range label, with a tooltip explaining why. A line
whose consists have different minimum ranges displays "(advisory)" beside the
range label and a tooltip stating that the markers use the most restrictive
consist. Forced markers remain visible in both views.

When `settings_t::get_simplified_maintenance()` is true,
`schedule_gui_stats_t::update_range_stop_markers()` hides both automatic and
forced markers, and the forced range stop control is disabled with the tooltip
"Disabled in simplified maintenance mode." A forced flag that a stored schedule
already carries remains clearable with the tooltip "Range stops have no effect in
simplified maintenance mode; clear the flag to remove it." The minimum-range
label stays visible with a tooltip stating that every stop replenishes range and
that the value is the maximum distance between consecutive stops. The refuelling
icon beside the label is hidden.

## Schedule referring list

`schedule_gui_t::collect_referring_schedules()` scans every player's line schedules and every
lineless convoy schedule for a couple or uncouple target whose line or convoy id is the edited
object. A convoy on a line is skipped because it carries a copy of the line's schedule; the line
is marked once. Each referenced schedule-entry row gets a `gui_schedule_entry_t::set_referring()`
marker built from the first referring object: `gui_line_lettercode_t referring_plate` shows that
line's plate and colour, or the owner's player colour for a lineless convoy. A `+N` badge follows
when more than one schedule targets the same entry. Hovering the marker sets a tooltip with every
referring line or convoy, its owner, the referring entry and stop, and the couple/uncouple type.
The scan runs when the editor is built. It does not change simulation state, saved state or the
network.

## Replacement timing

The Replace window (`fleet_replace_frame_t`) has five mutually exclusive timing
buttons under the label **When**: **Immediately**, **Manually**, **On
maintenance**, **On overhaul** and **On replenishment**. The **Replace** button
sends the selected value in the `TOOL_FLEET_ACTION` command; the tool builds the
`replace_data_t` and applies it through the replacement path. **Immediately**
sends the selected Consists to a depot when they are empty and restarts them
after the replacement. The maintenance and overhaul buttons are disabled while
`settings_t::get_simplified_maintenance()` is true, with the tooltip "Disabled in
simplified maintenance mode."; the window opens with **Manually** selected in
that mode. The old `gui/replace_frame.cc` class is constructed only to read a
saved window record, so its four timing buttons and "Mark for replacing" button
are not an authoring surface.

## Lane use dialogue

`lane_use_frame_t` (`gui/overtaking_mode.*`) is the **Lane use** dialogue,
opened and toggled by `dialog_lane_use_t` (`DIALOG_LANE_USE` in `simmenu.h` and
`simtool-dialogs.h`) from the road toolbar button or its shortcut key (`:` in
`simutrans/pak128.Britain-Ex/config/menuconf.tab`). While `lane_use_frame_t`
is open, `strasse_t::show_masked_ribi` (the static flag controlling whether road
lane-use outlines and direction arrows are drawn on the map) is true and the
world is marked dirty, so the map displays the road lane-use and signal-direction
overlay (`strasse_t::display_overlay`, `strasse_t::get_outline_colour` and
`roadsign_t::display_overlay`); closing the dialogue resets
`strasse_t::show_masked_ribi` to false.

The dialogue selects the shared UI construction setting
`tool_build_way_t::default_lane_use_mode` (accessed via
`tool_build_way_t::get_lane_use_mode()` and `set_lane_use_mode()`, defaulting to
`invalid_mode`, `"do not change the mode for existing ways"`, translated as
**Keep mode for existing ways** in `simutrans/text/en.tab`). Local road way,
city-road, road bridge and road tunnel tools (`tool_build_way_t`,
`tool_build_cityroad`, `tool_build_bridge_t` and `tool_build_tunnel_t` in
`simtool.cc`) read this setting in `draw_after()`, in `mark_tiles()` for drag
previews, and when writing `rdwr_custom_data()` for non-scripted commands;
scripted calls keep each tool's own `invalid_mode` default.

The dialogue uses four mutually exclusive `button_t::roundbox_state` buttons
paired with clickable `gui_lane_use_glyph_t` signs: British traffic-sign glyphs
for **One way** (blue rectangle with upward white arrow), **Two way** (red
triangle with opposing horizontal arrows) and **No overtaking** (red circle with
a black car and a red car side by side), and a neutral equals badge for **Keep
mode for existing ways**. A divider and legend at the bottom identify the blue
(`oneway_mode`, colour index `22` in `strasse_t::overtaking_mode_to_color`) and
orange (`prohibited_mode`, `COL_ORANGE + 1`) overlay outlines.
`lane_use_frame_t::get_default_pos()` places the dialogue below and to the
right of the road toolbar (`tool_selector_t`), using the open toolbar's live
position, its remembered position from `win_get_remembered_pos()`, or the
position where `toolbar_t::init()` would open it from the main menu bar via
`tool_selector_t::get_tool_icon_center()`, clamped inside the display so it
stays clear of toolbars and the mouse cursor.

In the Way Information window (`gui/way_info.cc`), `gui_way_detail_info_t`
displays the road's state as `Lane use: <mode>` in `lb_lane_use`, with a
tooltip explaining how to open **Lane use** from Road tools. Context help lives
in `simutrans/text/en/overtaking_mode_frame.txt` and `simutrans/text/en/way_info.txt`.

## Settings dialogue tabs

`settings_frame_t` (gui/settings_frame.cc, gui/settings_stats.*) has the base tabs
General, Display, Economy, Routing, Extended, Costs and Climate Control. The Extended
tab has sub-tabs General Ex. and Passengers. Extended-specific settings belong in the
Extended tab, not in the base tabs: General Ex. for world, physics and maintenance
settings, and Passengers for passenger generation, comfort, catering and related
revenue settings. The `INIT_*` and `READ_*` sequences are paired by type (numbers and
buttons have separate iterators), so adding a control requires the matching reader in
the same relative order. General Ex. includes the fuel settings `fuel_unit_cost_divider`,
`fuel_reserve_percent`, `fuel_reserve_minutes`, `fuel_reserve_speed_kmh` and the six
`trailing_drag_percent_*` values for road, track, monorail, maglev, tram and narrow gauge.
The labels are short English descriptions: `settings_stats_t` passes each key to
`gui_label_t::set_text`, and `simutrans/text/en.tab` maps the key to its English label.
Each setting's label or checkbox has a `tooltip_t` whose first line names the exact
`simuconf.tab` parameter and whose second line describes what the parameter controls.
The tooltip on a row with two number inputs names both parameters and describes both.
`settings_tooltip_label_t` supplies the structured tooltip for labels because
`gui_label_t::set_tooltip` accepts only a plain-text pointer.

## Tooltips

- `tool_t::build_tooltip(tooltip_t&, const player_t*)` (simmenu.h) adds the lines of a
  tool's tooltip. The default implementation adds `get_tooltip(player)` as one line, so
  unconverted tools keep their existing text. `tool_build_way_t::build_tooltip`
  (simtool.cc) adds the name, way cost, forge cost, total, maintenance, speed, axle
  load, durability and restrictions of the way (a transport line such as a track or
  road) selected by the tool. `tool_build_bridge_t`, `tool_build_tunnel_t`,
  `tool_build_wayobj_t`, `tool_build_station_t`, `tool_build_depot_t`,
  `tool_build_pier_t`, `tool_build_pier_auto_t`, `tool_build_roadsign_t`,
  `tool_signalbox_t` and `tool_headquarter_t` override it with their own cost,
  maintenance and capability lines. `tool_build_bridge_t::build_tooltip` and
  `tool_build_tunnel_t::build_tooltip` also describe the way that the structure
  will carry. Each resolves the way with `bridge_builder_t::get_way_desc` or
  `tunnel_builder_t::get_way_desc`, passing
  `tool_build_way_t::defaults[desc->get_waytype() & 63]`, where `desc` is the
  tool's `bridge_desc_t` or `tunnel_desc_t`, and adds a `Way: <name>` line whose
  symbol is selected by `tooltip_way_symbol` from `way_desc_t::get_wtyp()`, with
  `way_desc_t::is_tram()` selecting the tram line glyph. The `Way cost` line
  repeats that symbol; `Bridge cost` and `Tunnel cost` use the structures symbol,
  and `Total` uses the total symbol.
  The cost lines are indented as components and end in a `Total` line with
  `total = true`: the bridge tooltip shows `Bridge cost` and `Way cost` per
  tile; the tunnel tooltip shows `Tunnel cost` and `Way cost` per kilometre,
  with the way's per-tile price converted using
  `settings_t::get_meters_per_tile()`. The bridge tooltip's maintenance line is
  the bridge structure's own per-tile maintenance. A way on the bridge books its
  own maintenance separately; the bridge tooltip does not add it to that line.
  The tunnel tooltip also adds one capability line for subsea construction (a
  tunnel length built beneath the sea): `Subsea construction permitted` with
  `TOOLTIP_SYMBOL_SUBSEA_ALLOWED` when `tunnel_desc_t::get_subsea_allowed()` is
  true, or `Subsea construction prohibited` with
  `TOOLTIP_SYMBOL_SUBSEA_PROHIBITED` otherwise. When
  `tunnel_desc_t::get_subsea_allowed()` is true and
  `tunnel_desc_t::get_subsea_maintenance()` is nonzero, the base maintenance
  line and an indented `Subsea maintenance` line become the components of a
  maintenance group. A nonzero `tunnel_desc_t::get_subwaterline_maintenance()`
  adds an indented `Below-waterline maintenance` component to the same group.
  The group ends in a total line with `total = true` whose label states the
  condition under which the total applies: `Total if built under the sea`,
  `Total if built below the waterline`, or `Total if built under the sea and
  below the waterline`. A tunnel that is not under the sea pays only the base
  `Maintenance` line. Each line in the group is stated per kilometre and per
  month, and the group uses the same component/total layout as the capital
  costs.
  `bridge_builder_t::get_way_desc` uses the supplied way unless it cannot be
  laid on a bridge, then the bridge descriptor's own way, then
  `way_builder_t::weg_search` with the bridge's top speed.
  `tunnel_builder_t::get_way_desc` uses the supplied way, the last way built of
  the tunnel's way type in single-player games, or `way_builder_t::weg_search`
  with the tunnel's speed, axle load and wear capacity. If those limits exclude
  every way, it repeats the search with the tunnel's top speed and no time or
  limit filter, matching the fallback in `way_builder_t::build_tunnel_tile()`.
  It does not read `tunnel_desc_t::get_way_desc()`, because the way descriptor
  stored in a tunnel descriptor is not encoded reliably and can be garbled.
  If no specific way is resolved, `tooltip_add_way_type_line` (simtool.cc) adds
  a `Way: <way type>` line using the waytype name and glyph.
  `tool_build_bridge_t::do_work` and `tool_build_tunnel_t::do_work` resolve the
  way through the same functions on their two-click paths before building, so
  each tooltip names the way that path will use. `tool_build_pier_auto_t` is
  the elevated support tool; its tooltip adds the phrase "elevated support" to
  the pier name.
- `tool_build_station_t::build_tooltip` shows the station building's cost,
  monthly maintenance, staff breakdown and passenger, mail, goods or storage
  capacity. When `building_desc_t::get_replenish_types()` is nonzero it appends
  one line for each replenishable Traction Type, with
  `tooltip_replenish_symbol(engine_type)` as the glyph and the text
  `Replenishes <engine type> traction`. A mask containing every Traction Type
  collapses to one line, `Replenishes all traction types`, with the generic
  replenishment glyph. A pakset building that names the Traction Types
  explicitly therefore shows only those types, so a road stop for hay shows
  the bio glyph and not diesel or petrol.
- `tool_build_depot_t::build_tooltip` shows the depot name icon, cost, monthly
  maintenance and the building staff breakdown. When `player_t::count_depots()`
  has reached the finite Depot Allowance from
  `settings_t::get_depots_allowed_with_hq_level(player->get_headquarters_level())`,
  `tooltip_t::set_disabled()` marks those lines as disabled, so their text uses
  `SYSCOL_TEXT_INACTIVE`; the tooltip then adds a `Can be built now` line with
  `TOOLTIP_SYMBOL_DEPOT` and a `TOOLTIP_SYMBOL_RESTRICTION` line naming the
  headquarters action that raises the Depot Allowance. `tool_headquarter_t::build_tooltip`
  adds a `Depots` section with `Can be built now` and an after-upgrade line
  (labelled `Can be built after building the HQ` when there is no headquarters,
  otherwise `Can be built after upgrade`), each computed as the Depot Allowance
  less the owned depot count, or `Unlimited` when the Depot Allowance is
  `settings_t::DEPOTS_UNLIMITED`. The tool strip icon and the tooltip title icon
  are the theme image `TooltipHQ` when the theme provides it; otherwise
  `tool_headquarter_t::get_icon` falls back to the pakset headquarters cursor.
  The lines after the staff breakdown are
  `Current HQ level: none` or `Current HQ level: <n>`, then
  `Level after building the HQ: <n>` or `Level after upgrade: <n>`, so the
  existing and post-build levels are separate.
  The Depot Allowance rules are in
  [headquarters depot allowance](ex-15/headquarters-depot-allowance.md).
  `money_frame_t::update` (the Finances window's build HQ button) and
  `headquarter_info_t::update` (the headquarters window's upgrade HQ button) call
  `tool_headquarter_t::build_tooltip` and pass the result to `button_t::set_tooltip(const tooltip_t&)`,
  so both windows show the same structured tooltip instead of the legacy single-line
  `tool_headquarter_t::get_tooltip` text.
- `tooltip_t` (gui/tooltip.h) holds ordered `tooltip_line_t` values. Each line has a
  `tooltip_symbol_t`, an optional custom `image_id`, translated text and a `disabled`
  flag. Helpers: `add`, `add_icon`, `add_value` and `add_money`. `add_money` takes
  the amount in Simucents and displays it as a positive amount
  ([glossary](glossary.md#money)); `add_value` takes an integer and an optional unit.
  Each helper returns the appended line, so a caller can set the line's layout fields
  in the same statement. `set_disabled()` marks every line already added.
- `tooltip_line_t` has four layout fields. `indent` is an indentation level; the
  renderer uses 24 pixels per level. `title` draws a full-width separator below the
  line and extra space after it. `total` draws half-width separators above and below
  the line and extra space on both sides. `disabled` draws the text in
  `SYSCOL_TEXT_INACTIVE`. Capital costs use `indent = 1` for the
  component lines and `total = true` for the total, so the total is visibly a
  composite of the lines above it and is separated from the lines below it. This
  applies where a tooltip shows capital cost components and their total.
- `tooltip_t::draw` (gui/tooltip.cc) draws a speech bubble: a rounded filled body with
  a one-pixel border, a highlight line, a one-pixel shadow and a triangular tail
  pointing at the anchor. The tail is drawn on the side nearest the anchor. The
  renderer clamps the bubble to the screen, wraps text at spaces and aligns
  continuation lines under the text column. The renderer leaves three pixels between
  lines and six pixels after a title line. A total line has six pixels before it and
  twelve pixels after it when another line follows. The body uses
  `env_t::tooltip_color`, the border a darker blend, and the text
  `env_t::tooltip_textcolor`. The `modern.tab` and `theme-large.tab` theme tabs set
  `tooltip_background_color` to `#D6ECF7`, a light blue from the theme palette.
- `win_set_tooltip` has two overloads. The `tooltip_t` overload registers a delayed
  structured tooltip for the tool strip (the strip of tool icons drawn by
  `tool_selector_t`) and for `button_t` instances that hold a structured tooltip.
  The `const char*` overload wraps the text in a one-line `tooltip_t` and registers
  the same delayed form for button, label and other widget tooltips. A line created
  by the one-line form has `TOOLTIP_SYMBOL_NONE`, so its text starts at the left
  padding, and its tail points at the mouse position.
  `win_set_static_tooltip` accepts either form and registers the immediate tooltip
  used by the drag estimate (the floating cost box shown while dragging a way
  route); the static tooltip follows the mouse. `win_display_flush` (gui/simwin.cc)
  draws `tooltip_t::draw` output inside its existing clip; the delayed form also
  follows the delay and duration rules.
- `button_t` stores either a one-line text tooltip or a structured `tooltip_t`.
  `button_t::set_tooltip(const char*)` selects the text form and clears the
  structured form; `button_t::set_tooltip(const tooltip_t&)` selects the structured
  form and clears the text form. `button_t::draw` registers whichever form is
  selected with `win_set_tooltip`.
- `Max. length` and `Max. height` use `TOOLTIP_SYMBOL_LENGTH` and
  `TOOLTIP_SYMBOL_HEIGHT`: a horizontal or vertical ruler with outward
  arrowheads at both ends. The height symbol also marks
  `Max. height above grade` in `tool_build_pier_t::build_tooltip` and
  `tool_build_pier_auto_t::build_tooltip`.
- Speed and weight lines show `Unlimited` when the descriptor value is 999 or more.
  `tooltip_add_limited_value` (simtool.cc) applies this rule to way, bridge, tunnel,
  way object, pier, elevated support and road sign tooltips.
- Tooltip maintenance lines use `tooltip_maint` through
  `tooltip_maintenance_label` (simtool.cc). `tooltip_maint` displays `Maintenance`;
  when the active language does not define it, the helper falls back to the
  `Maintenance` key. The `Maintenance` key itself stays paired with
  `Inf. maintenance` for the finance window and any other caller that uses it.
- Maintenance amounts use the price series that the finance booking uses for the same
  object. A price series is the `price_type` row that `karte_t::get_inflation_adjusted_price`
  uses to index `config/prices.tab` (for example `buildings` or `infrastructure`).
  `tooltip_adjusted_maintenance` and the text-tooltip helpers
  `tooltip_with_price_maintenance` and `tooltip_with_price_maintenance_level`
  (simtool.cc) take a `price_type` argument from the calling tool and a maintenance amount in
  thousandths of a Simucent, the fixed-point unit described in
  [scale-factoring](scale-factoring.md).
- Every building passes `buildings`, including bus stops, station platforms, bus terminals,
  docks, station extensions, signalboxes, depots and headquarters. `building_desc_t` resolves
  a descriptor that omits maintenance (`PRICE_MAGIC`) through
  `building_desc_t::get_maintenance_milli_nominal()`, so callers pass the nominal amount and
  apply the index once. Ways, bridges, tunnels, way objects, roadsigns, piers and powerlines
  pass `infrastructure`; transformers pass `buildings` [CODE simtool.cc:154,172,2931]. The
  station, dock, roadstop, air terminal and post office construction multipliers also use
  `buildings`.
- `tool_build_depot_t` uses the `cost` of a depot's `building_desc_t` for the construction
  price when the pakset sets one, and otherwise `settings_t::get_cost_depot_*()` multiplied by
  `building_desc_t::get_level()`. The same value is used by both tooltips, the affordability
  check and the booking.
- `finance_t::get_maintenance_with_bits` (player/finance.cc) applies `buildings` to the
  `MS_BUILDINGS` total and `infrastructure` to the `MS_INFRASTRUCTURE` total. The finance
  window's halt, depot and signalbox rows (gui/money_frame.cc) use `buildings`; its way,
  electrification and sign rows use `infrastructure`. The two series share the same value at
  1900 and diverge at other dates.
- `tool_build_way_t::mark_tiles` (simtool.cc) builds the drag estimate from
  `way_cost_breakdown_t`, returned by `way_builder_t::calc_costs` (bauer/wegbauer.cc).
  The breakdown has `way`, `forge`, `land`, `trees`, `objects`, `terraforming`,
  `structures` and `total` fields. The drag tooltip always shows way, forge, land and
  trees, and adds the other lines only when nonzero. The total is the same value used
  by the affordability check in `tool_build_way_t::do_work`. The bridge, tunnel, way
  object and road sign drag estimates use the same bubble; the bridge and road sign
  estimates build their own component lists because they do not use `calc_costs`.
  The bridge drag estimate resolves the way with
  `bridge_builder_t::get_way_desc`, adds a `Way: <name>` line, includes the way
  price across the bridge length and shows `Bridge cost`, `Way cost` and `Total`
  as indented components. The `Way` and `Way cost` lines use the waytype glyph.
  When the way descriptor is unresolved it adds the
  `Way: <way type>` fallback line described above. The tunnel drag estimate adds
  a `Total maintenance` line after its capital `Total`. The line is the sum of
  `tunnel_builder_t::get_total_maintenance()` over the tunnel route tiles,
  excluding tiles that already carry a tunnel of the same descriptor, so it
  states the tunnel's total monthly maintenance, including any subsea additions
  and any additions for tunnel tiles below the waterline.
- Building staff tooltips use `tooltip_add_staff_breakdown` (simtool.cc). It
  adds a plain `Staff` title line, one indented `add_money` line per staff type
  using the short `Staff type N` name and headcount, then that type's monthly
  wage, and a final `Total staff wages` line with `total = true`. Each staff
  type line uses `TOOLTIP_SYMBOL_STAFF`; the title does not. The engine has one
  generic `StaffCost` glyph, not per-grade artwork, so every staff type line
  repeats that glyph. The long `staff_type_N_description` text is reserved for
  the prices table tooltip, where the reader needs the grade definition. Staff
  is a whole-building value, so it is not multiplied by the tile count. The symbol
  resolves to `skinverwaltung_t::staff_cost`, the theme key `StaffCost`; a theme
  without that image shows a text-only line.
- The line symbols that have dedicated theme images are theme `menu` images
  registered in `simskin.cc`: `TooltipCost`, `TooltipForge`,
  `TooltipMaintenance`, `TooltipSpeed`, `TooltipWeight`, `TooltipDurability`,
  `TooltipLand`, `TooltipTrees`, `TooltipStructures`, `TooltipRestriction`,
  `TooltipTotal`, `TooltipDistance`, `TooltipWayRoad`, `TooltipWayTrack`,
  `TooltipWayNarrowgauge`, `TooltipWayTram`, `TooltipWayMonorail`,
  `TooltipWayMaglev`, `TooltipWayWater`, `TooltipWayAir`,
  `TooltipWayPowerline`, `TooltipLength`, `TooltipHeight`,
  `TooltipSubseaAllowed`, `TooltipSubseaProhibited`, `TooltipDepot`,
  `TooltipHQ`, `TooltipReplenish`, `TooltipReplenishSteam`,
  `TooltipReplenishDiesel`, `TooltipReplenishElectric`,
  `TooltipReplenishBio`, `TooltipReplenishSail`,
  `TooltipReplenishFuelCell`, `TooltipReplenishHydrogen`,
  `TooltipReplenishBattery`, `TooltipReplenishPetrol` and
  `TooltipReplenishTurbine`. The shipped
  theme sources map them to cells of `tooltip-symbols.png`, except
  `oldrailway`, which uses its own sepia palette in `tooltip-symbols.png`
  and `tooltip-symbols-large.png`. The sheet has 64-pixel cells in four
  columns; the cell addresses are the same in both files
  (`tooltip-symbols.*` in the common themes and `tooltip-symbols-large.*` in
  the large old railway theme). `tooltip-symbols.0.0` to
  `tooltip-symbols.2.2` hold the original symbols,
  `tooltip-symbols.3.0` to `tooltip-symbols.5.2` hold the way and size symbols.
  `tooltip-symbols.6.0` holds the symbol for permitted subsea construction, a
  side profile of choppy water, `tooltip-symbols.6.1` holds the symbol for
  prohibited subsea construction, the same water with a red cross through it,
  `tooltip-symbols.6.2` holds the depot glyph (a shed with a large door and two
  rails) and `tooltip-symbols.6.3` holds the headquarters glyph (a flagged office
  building). The large old railway sheet uses `tooltip-symbols-large.6.2` and
  `tooltip-symbols-large.6.3`.
  `tooltip-symbols.7.0` to `tooltip-symbols.9.2` hold the replenishment glyphs
  in engine type order: `.7.0` steam (coal pile), `.7.1` diesel (black drop),
  `.7.2` electric (bolt), `.7.3` bio (a pile of hay), `.8.0` sail,
  `.8.1` fuel cell, `.8.2` hydrogen (pale blue drop), `.8.3` battery,
  `.9.0` petrol (brown drop), `.9.1` turbine (kerosene-coloured drop) and
  `.9.2` the generic replenishment canister used when a building replenishes
  every Traction Type. These cells extend the sheet to 640 pixels high; the
  common themes share the standard sheet and the old railway theme uses the
  sepia version in both its `tooltip-symbols.png` and
  `tooltip-symbols-large.png` sheets.
  `tooltip_way_symbol` (gui/tooltip.cc) maps `road_wt`,
  `track_wt`, `narrowgauge_wt`, `tram_wt`, `monorail_wt`, `maglev_wt`,
  `water_wt`, `air_wt` and `powerline_wt` to the road, railway, narrow-gauge
  railway, tram line, monorail, maglev, canal, runway and powerline glyphs;
  any other way type uses `TOOLTIP_SYMBOL_NONE`.
  `tooltip_replenish_symbol` maps `vehicle_desc_t::engine_t` values to the
  matching replenishment glyph, falling back to the generic replenishment
  glyph for unknown values. Every `Way cost` line in the
  way, bridge and tunnel tooltips and drag estimates uses the glyph of the way
  whose cost it shows; the forge cost line keeps `TooltipForge`.
  `StaffCost` is a separate `menu` image in `symbols.png` (cell `symbols.7.7`
  in the shipped theme sources), not in `tooltip-symbols.png`.
  The cost symbol is a gold coin with a low-contrast cent sign. The restriction
  symbol is a red warning triangle; its visible area is slightly larger than the
  24-pixel round symbols, so it remains legible in a large theme.
  `TooltipDistance` falls back to `skinverwaltung_t::travel_time`,
  `TooltipSpeed` to `skinverwaltung_t::fastforwardsymbol`, `TooltipLand` to
  `skinverwaltung_t::intown`, `TooltipTotal` to
  `skinverwaltung_t::tooltip_cost` and `TooltipRestriction` to cell 2 of
  `skinverwaltung_t::alerts`; a theme that defines none of the images shows no
  symbol for that line. A theme that does not define a `TooltipWay*`,
  `TooltipLength` or `TooltipHeight` image shows that line without a symbol.
  The time, passenger, mail, goods and power symbols use
  `skinverwaltung_t::service_frequency`, `skinverwaltung_t::passengers`,
  `skinverwaltung_t::mail`, `skinverwaltung_t::goods` and
  `skinverwaltung_t::electricity` respectively.

## Prices and rates window

`prices_frame_t` (gui/prices_frame.*) shows the history of price indices, interest and
tax rates, fuel costs, fuel duty and staff wages. Two top-level tabs, **Tables** and **Graphs**, each have
one sub-tab per group of series: Price indices, Interest and tax rates, Fuel prices and Staff
wages. A group with no defined series has no sub-tab. The active sub-tab is shared between the
two pages: selecting a group on one page selects the same group on the other, so switching
between **Tables** and **Graphs** keeps the displayed group. `prices_frame_t::build_series`
creates one
`series_t` per displayed series and sizes the chart value tables once, because the chart curves
hold pointers into those tables.

When `welt->get_timeline_year_month()` is 0, `prices_frame_t::build_simple_view` replaces the
Tables and Graphs tabs with one current-values table. The table has the columns `Item`,
`Current value` and `Fuel duty` and section rows for price indices, fuel prices and staff
wages. Price indices read 100 per cent because `karte_t::get_inflation_adjusted_price(0, ...)`
returns the base value. Fuel prices use `prices_frame_t::effective_fuel_cost(0, ...)` and
`prices_frame_t::effective_fuel_duty(0, ...)`; the Waytype buttons stand above the table and
`prices_frame_t::update_simple_values` refreshes the duty column when the selection changes.
Interest and tax rates are omitted with a label, because the same accessor cannot supply the
pakset rates without a timeline. The view has no charts.

The Fuel prices section has a row of waytype icon buttons on both the table page and the graph
page, using separate `button_t` instances because one component cannot live in two containers.
The buttons list the waytypes for which the pakset defines at least one fuel-duty series; each
button uses `skinverwaltung_t::get_waytype_skin` for its image and the translated waytype name
for its tooltip. The table page shows the buttons without a text label. The graph page labels
them **Show fuel duty for** and gives the label a tooltip stating that prices are shown with and
without fuel duty and that the selected button can be pressed again to remove the duty.
`prices_frame_t::toggle_fuel_waytype` keeps at most one button pressed in each row; pressing the
selected button clears the selection, and `prices_frame_t::effective_fuel_duty` then returns 0.
The table shows the net fuel price plus the selected fuel duty, or the net price alone when no
button is pressed. The graph shows two curves per engine type: the Main Curve for the net price
plus duty, and the Ghost Curve for the net price alone. The Ghost Curve uses the same colour
blended 60 per cent toward white and is absent in years whose duty is zero; `gui_chart_t` treats
`CHART_NO_VALUE` as a missing point and breaks the line there. The series toggle shows or hides
the Main Curve and the Ghost Curve together. `prices_frame_t::build_chart` registers each pair
with `gui_chart_t::set_band`. In `gui_chart_t::draw`, `gui_chart_t::find_band_curve` selects the
pair whose nearer curve is closest to the pointer, and `gui_chart_t::draw_band` fills the area
between the two curves for that pair with the series colour blended 30 per cent over the chart
background. Only one band is filled at a time, so overlapping duty bands do not merge; the
pointer is sampled with `get_mouse_pos()` during the draw, so no mouse button is needed. The
graph has no legend sentence; the curve styles, the hovered band and the **Show fuel duty for**
control carry the meaning. The fuel note reads **Fuel cost per unit, including duty.** while duty
is enabled. It reads **Fuel cost per unit, excluding duty.** while duty is disabled; a game with
no duty history adds **No fuel duty history is available for this game.** An engine type appears
when it has
its own `fuel[...]` series or any `fuel_duty[engine,waytype]` series; battery and fuel-cell
traction with no series of its own uses the electric price and duty. A series whose price and
duty are zero throughout the displayed span is hidden for the selected waytype, and the
Recent/All time period re-evaluates that visibility. A game with no fuel-duty history shows a
message in place of the buttons. This covers a pakset with no duty series and a save written
before Extended save revision 31.

Each table sub-tab contains a `prices_frame_t::section_t::page`. The page has a fixed head
(`section_t::head`) holding the note (the line stating the units, such as "Percentages of the
1750 value"), the **Select all** and **Select none** buttons and the series toggle buttons, and
below it a scroll pane (`section_t::scrolly`) holding the grid of year rows. The head stays in
place when the grid is scrolled sideways. Each table series toggle button sets the visibility of
that series' header and cells. An invisible cell reserves no space, so
`prices_frame_t::action_triggered` calls `prices_frame_t::update_table_columns`, which passes
one plus the number of pressed toggles to `gui_aligned_container_t::set_table_layout` on the
grid; without that column count the year rows would not break at the right places. **Select
all** and **Select none** show or hide every series column in the active sub-tab.

`prices_frame_t::update_toggle_columns` sets the column count of the toggle row
(`section_t::toggle_row`) from the head width and the widest toggle button's minimum width, so
the buttons fill each row and wrap to the next. `prices_frame_t::set_windowsize` runs that
calculation for every section whenever the window is resized. `prices_frame_t::fit_to_content`
sizes the window to the active sub-tab: the width is the wider of the head and the grid, and
never narrower than the row of sub-tab buttons; the height is the head plus the full grid of
year rows, so every displayed year is visible without a vertical scrollbar. A window for a
table wider than the display stops at the display width, and the grid scrolls horizontally. If
the laid-out grid still reports a vertical scrollbar, `fit_to_content` adds one scrollbar height
plus one line spacing to the window height, for up to two passes, and stops at the display
height. A remaining vertical scrollbar also widens the window by the scrollbar width where the
display allows, so the grid keeps the `D_MARGIN_LEFT` and `D_MARGIN_RIGHT` margins inside the
scroll pane. It runs on the first draw and whenever the user changes a top-level or sub-tab.

The Graphs tab shows the same series as chart curves; its toggle buttons call
`gui_chart_t::show_curve` and `gui_chart_t::hide_curve` through
`prices_frame_t::action_triggered`. Table and graph visibility are independent. The chart
drawing itself is described under [Charts](#charts). The Recent and All time buttons select the
`YEARS_DISPLAYED` years ending with the current year, or the whole history from the section's
earliest defined year sampled to about `YEARS_DISPLAYED` points. Both views take their values from
the pakset's price, fuel and staff series; where a series starts after the first displayed year,
its earliest value applies. The price indices are percentages of the game's first year in both
views.

## Financing window

`loan_frame_t` (gui/loan_frame.*) is the **Financing** window, reached from the Financing
button in the finance window. A `gui_tab_panel_t` holds two pages. `debt_page` contains the
credit assessment, the debt graph, the Term Instrument table and the borrowing form.
`equity_page` contains the outside-capital display; its model and the meaning of its values
are in [equity finance](cost-of-capital/equity-finance.md). `loan_frame_t::rdwr` persists the
active tab through `gui_tab_panel_t::rdwr`.

Both pages put the action buttons in the table rows that they affect. The debt table has
`bt_repay[]` and `bt_refinance[]` after its eight data columns, under one `Action` header;
the equity table has a narrow spacer column followed by `bt_buyback[]` under an `Action`
header. `loan_frame_t::action_triggered` finds the pressed button by index and sends the
matching `TOOL_CHANGE_PLAYER` command, so no separate instrument selection control is
needed. The equity table's Issue column has a fixed width of 48 pixels, leaving room for
the action column. Headers use `compact_financing_header_t`, which reduces the vertical
padding of `gui_table_header_t` to one line.

The equity page uses the same layout conventions as the debt page: a four-column summary
grid, a compact table for the four rating inputs, grouped controls for the dividend policy,
a `gui_chart_t`, a scrolled table of capital issues, and a form for issuing capital. The
summary includes the annual policy dividend on all outstanding capital. Preset buttons use
`button_t::box_state_automatic | button_t::flexible` with distinct background colours, and
their pressed state is recomputed from
`finance_t::get_dividend_policy()` in `loan_frame_t::update_policy_buttons`, matching the
term buttons on the debt page. `update_policy_buttons` disables the preset buttons when
the company has no outside capital and enables them once an issue exists. The payout-target
label carries a `(%)` suffix, and its tooltip states the trade-off between current dividends,
retained cash and the future dividend record. `displayed_policy` holds the locally chosen
values while `policy_change_pending` is set; `loan_frame_t::draw` adopts the applied policy
from `finance_t` once the queued command has executed, so the controls keep the value that
the player selected.

Both charts have toggles: `chart_toggles[]` for secured debt, interest and repaid principal,
and `equity_chart_toggles[]` for dividends paid and capital issued. The curve identifiers
are stored in `chart_curve_ids[]` and `equity_curve_ids[]`. `loan_frame_t::update_chart_toggles`
calls `gui_chart_t::show_curve` or `gui_chart_t::hide_curve` from the matching visibility
flags. The summary values, rating inputs, policy controls, chart toggles, table headers,
row buttons and issue forms carry tooltips through `gui_component_t::set_tooltip` or the
overloads on the individual component classes.

`loan_frame_t::get_inflation_adjusted_default` indexes a base amount of 100,000 SimuCredits
through the `general` price series and rounds it to the nearest hundred thousand. The borrowing
amount and the new-capital amount start from this value, and `loan_frame_t::draw` moves the
value with the month change while the displayed value still equals the previous default.
Dates in both tables use `translator::get_month_name` followed by the year.

The issue, buy-back and policy controls commit through `TOOL_CHANGE_PLAYER`; they never
alter the finance object from the interface thread.

## Charts

- `gui_chart_t` (components/gui_chart.h, components/gui_chart.cc) draws one or more curves
  from caller-owned value arrays. `add_curve` receives the value array and the stride, offset
  and element count that select one series from it, together with the curve's colour, unit
  type, marker shape and conversion procedure. The `show_value` argument enables the
  current-value readout: the label that shows the value at the first displayed point of a curve.
- `CHART_NO_VALUE` is the value that marks an absent point. `gui_chart_t::draw` skips its marker
  and tooltip and breaks the line at that point; `gui_chart_t::calc_gui_chart_values` ignores it
  when it derives the axis range. The Fuel prices Ghost Curve uses it for years whose duty is zero.
- `gui_chart_t::draw` reserves `chart_offset.x` at the left for the y-axis values: 100 pixels,
  or one sixth of the component width when the width is below `D_DEFAULT_WIDTH`. It reserves
  10 pixels at the right and `4 + LINESPACE` pixels below the framed plotting rectangle, which
  is `chart_size`.
- The `ltr` setting selects whether the chart follows `env_t::left_to_right_graphs`; the
  default value 1 follows the setting. In right-to-left orientation the first displayed point
  is at the left edge of `chart_size`, so the readout is drawn in the left margin outside the
  frame. In left-to-right orientation the first displayed point is at the right edge, so the
  readout is anchored 8 pixels to the right of the point and stays at the point's vertical
  position.
- The left-to-right readout boxes are collected by `gui_chart_t::draw` and drawn by
  `draw_chart_value_boxes()` (components/gui_chart.cc). `gui_frame_t::draw` calls that function
  at the end of the frame's draw, after the drop shadow; the window border is drawn before the
  frame content, so both are below the boxes. Because the call belongs to the owning frame's
  draw pass, a window drawn later still covers them.
- Boxes that would overlap are sorted by their natural vertical position and each is moved
  down until there is a 2-pixel gap below the previous box. The boxes keep their natural
  positions where possible. If the resulting column would pass the bottom of `chart_size`, the
  whole column is moved up to end at the chart bottom; a column taller than the chart therefore
  extends above it. This keeps the readouts from covering each other.

## Actions

- Widgets derive from `gui_action_creator_t` and hold `action_listener_t*` listeners. On
  interaction they call `call_listeners(value_t)`, dispatching
  `action_triggered(creator, value)`; returning true stops further listeners. Frames implement
  `action_listener_t` to handle their own widgets. (components/gui_action_creator.h,
  components/action_listener.h)

## Theme

- On startup, `simu_main` (`simmain.cc`) tries the theme named by `-theme`, then the theme
  recorded in `env_t::default_theme`, and then `simutrans/themes/oldrailway-large.tab` as the
  default theme when no earlier theme loads. The Display Settings help page
  (`simutrans/text/en/display.txt`) names Old Railway (large size) as the default theme.
- `gui_theme_t` (gui_theme.h) holds static colours, element sizes, margins/spacing and the
  stretchable skin tiles. The `D_*` macros (`D_BUTTON_WIDTH`, `D_MARGIN_LEFT`, `D_H_SPACE`,
  `D_TITLEBAR_HEIGHT`, …) are the sanctioned way to size and position dialogue elements for a
  scalable interface; raw pixel constants are discouraged. `themes_init` reads `theme.tab`;
  `init_gui_defaults`/`init_gui_from_images` populate sizes from skin images.
- A theme `.tab` file may set `font_name` and `font_size`. `themes_init` resolves
  `font_name` against the directory containing the `.tab` file and loads the named font with
  `display_load_font`, which makes it the active font (`env_t::fontname`). A theme without
  `font_name` leaves the active font unchanged.
- `themes_init` applies `font_size` before loading the theme font, so a theme that sets both
  uses the requested size for its own font. The active font size (`env_t::fontsize`) persists
  between themes; a theme without `font_size` uses the active size.
- The shared theme fonts are in `themes.src/fonts/`; `themes.src/build_themes.sh` installs
  them to `simutrans/themes/fonts/` beside the theme tabs. The Modern, Aero, Flat, High
  Contrast, Simutrans New, Purple Night and Silver themes use
  `fonts/LiberationSans-Bold.ttf`. Simutrans Classic uses `fonts/Prop-Latin1.bdf`, the
  original Simutrans bitmap font; its fixed-size bitmap means the large Simutrans Classic
  theme keeps the same text size, and its `.tab` comments out `font_size`. Old Railway uses
  `fonts/LiberationSerif-Bold.ttf`; its large variant sets `font_size = 16`. Liberation Sans
  and Liberation Serif are licensed under the SIL Open Font License; `Prop-Latin1.bdf` is
  covered by the project's Artistic License. The Old Railway small theme uses 12-pixel
  `gui_frame_left`, `gui_frame_top`, `gui_frame_right` and `gui_frame_bottom` values; its
  border is thicker than the default, and the default 8-pixel margins left the text against
  the border.
- An edit field draws its text inside the border of the theme's `editfield` image.
  `gui_theme_t::gui_edit_text_padding` is the largest width or height among the four
  corner tiles of that 3x3 image, plus one pixel, with a minimum of two pixels.
  `gui_textinput_t` uses the value for drawing, clipping and mouse-to-caret mapping,
  including `gui_hidden_textinput_t`, so a theme with a thick border keeps glyphs
  clear of it.
- `gui_numberinput_t::get_min_size` reserves the wider of
  `max_numbertext_width + 2 * gui_theme_t::gui_edit_text_padding` and
  `gui_textinput_t::get_min_size().w`, then adds
  `D_ARROW_LEFT_WIDTH + D_ARROW_RIGHT_WIDTH + D_H_SPACE`. The text field keeps a
  usable width when the maximum value has few digits, as in the
  `Number of city clusters:` input in `welt_gui_t` and `enlarge_map_frame_t`.
- The Old Railway themes use dark brass `#6F5418` for `gui_color_text_title` on the
  window and table backgrounds. The brighter brass `#B08838` remains
  `gui_highlight_color` for borders and accents.
- The Old Railway window background uses `back-dark.png` and `back-large-dark.png` with
  main paper `#E4DAB8` and highlight `#E7DECA`. Tables and lists keep their `#F0E8C8`
  and `#E8E2D2` surfaces; edit fields keep `#FAF7EE`. The window paper is therefore
  darker than the table rows, and the edit fields are the lightest surfaces.
- The Old Railway ticker background is the light ledger paper `#F0E8C8`, while the
  status bar below it stays `#183020`. Ticker messages keep the player or message
  colour supplied by `message_t::node::get_player_color`, so dark player colours
  remain legible on the light strip.

## Tooling

- [gui-layout-dump](gui/layout-dump.md) — read when verifying dialog geometry (positions,
  overlap, clipping, z-order) without a rendered image. Design; not yet implemented.
- [gui-visual-feedback](gui/visual-feedback.md) — read when iterating dialog design with real
  screenshots: `SIMUTRANS_UI_AUTOMATION` build gates, env vars, run recipe, loop procedure.

## Usability considerations

[usability-considerations](gui/usability-considerations.md) records accessibility, first-run and
explanation considerations: real toolbar scroll controls, translated settings labels and tooltips,
a visible route to the existing help text, a tutorial, a clickable balance, line-list and
new-game-dialogue controls, and the line-status legend. It also records which complaints from
the source usability report are already addressed in Extended.

## Window persistence (save/restore)

- `rdwr_all_win(loadsave_t*)` (gui/simwin.cc) saves and restores open windows. It runs at the
  very end of `karte_t::rdwr` (after `active_player_nr`) and is NOT part of
  `karte_t::rdwr_gamestate`: window state is client-local UI state and never enters the desync
  hash. The load side runs only when `env_t::restore_UI` is set (karte_t::load) [CODE].
- A window is saved iff its `gui_frame_t::get_rdwr_id()` returns anything but `magic_reserved`.
  Record layout: id, position, `wintype` byte, sticky/locked/rollup flags, then the window's own
  `rdwr()` (its window size and content). Records are written in `wins` order (z-order) and
  terminated by `magic_none`. The block is gated at Extended 15; a record may carry its own
  revision gate where its content changed — such records are skipped entirely for older save
  targets (example: the consist-order window and rule editor records) [CODE].
- A dialogue can opt into persistent screen position and size by overriding
  `gui_frame_t::get_geometry_id()` in gui/gui_frame.h. `gui/simwin.cc` stores both in settings.xml
  through `saved_win_positions` and `saved_windowsizes`, and `create_win` applies a stored position
  over the caller's default when `env_t::remember_window_positions` is set. Dialogues without a
  geometry id keep the `guess_magic_number` behaviour [CODE].
- Restore (the load side of `rdwr_all_win`) switches on the id: each case default-constructs the
  window, `create_win` places it, then `w->rdwr(file)` fills it. `rdwr()` may create its own real
  window and destroy the dummy it was called on (the `magic_schedule_rdwr_dummy` /
  `magic_line_schedule_rdwr_dummy` pattern); the sticky/rollup flags are then applied to the
  window created last [CODE].
- Two magic styles. A window keyed by a live-object pointer (convoy/line schedule windows, keyed
  `(ptrdiff_t)cnv->get_schedule()` / `(ptrdiff_t)line.get_rep()`) serialises its target handle
  (`convoi_t::rdwr_convoihandle_t` / `simline_t::rdwr_linehandle_t`) and re-binds after loading.
  A static singleton serialises under a reserved "rdwr dummy" id
  (`magic_consist_order_rdwr_dummy`, "only used to load/save") and re-keys the restored instance
  with `win_set_magic`, or directly under its live id (the rule editor) [CODE].
- Restore runs strictly in save order, so a window whose `rdwr()` binds to another window's
  state must be saved after its target: `rdwr_all_win` writes the consist-order window record
  (which binds to its owner schedule window's editing copy) and the rule editor record (which
  binds to the consist-order window's working order) after all other windows, irrespective of
  z-order [CODE].
- Failure policy on restore: when the owner window, entry or halt cannot be resolved, the
  window destroys itself with a `dbg->error` (drop-on-failure) rather than half-binding. Note
  `destroy_win` deletes synchronously outside event handling and defers via the kill list inside
  event handling/draw, so a self-destroying `rdwr()`/`update()` must touch nothing afterwards [CODE].
- Commit-path rule: windows edit working copies (the schedule GUIs' editing copies, the
  consist-order window's working `consist_order_t`); only the commit path sends tools, and
  restore must never mutate synced state → [sync-and-determinism](sync-and-determinism.md) [CODE].
- `consist_order_frame_t` is a two-pane window whose minimum size follows the active tab: the tab
  panel is `order_tab_panel_t`, a `gui_tab_panel_t` subclass whose `get_min_size` returns the
  active page's minimum size plus the tab header from `gui_tab_panel_t::get_header_min_size()`,
  rather than the widest and tallest of every page. The window therefore opens at the size the
  visible page needs and grows when a newly selected tab needs more room.
  The left pane holds the operation bar ("Copy existing", "Replace", "Attach", "Detach",
  "Clear"), the Arriving formation heading (`lb_representative`) with the representative
  selector, the Arriving formation strip (`gui_arriving_formation_t`), the "Change locomotive
  here..." button (`bt_change_traction`), the order pane, the Departure preview and the order
  check with its explanation (`lb_order_check` and `order_check_buf`). Each slot card carries a
  shifter row with "<", "X", ">" and "Select" (`gui_consist_order_shifter_t`); a click on the
  card background also selects the position. `bt_change_traction` changes to "Change horses
  here..." when every powered descriptor in the replaced traction groups has only the
  `vehicle_desc_t::bio` traction type bit, and is enabled only when the consist has powered
  zero-capacity traction units followed by an unpowered payload vehicle.
  `consist_order_frame_t::update_representative()` resolves the consist whose formation the
  window shows on every call: a consist-bound schedule uses `owner->get_cnv()`, and a line-bound
  schedule uses the stored `representative_convoy` while the line still runs it, otherwise the
  line's first consist, otherwise no consist. It writes the heading and the selector only when the
  schedule binding or the chosen consist changes. A line-bound schedule shows the heading
  **Arriving formation (representative):** and, beneath it, `representative_selector`: a stacked
  `fleet_selector_t` whose image is the chosen consist's front vehicle, whose name is the
  consist name and whose button reads **Select consist...**. While the line has no consist, the
  selector shows the translated **No consist assigned**. The button opens
  `fleet_picker_frame_t` with `representative_consist_picker_model_t`, a `fleet_picker_model_t`
  in gui/consist_order_gui.cc whose title is **Choose the arriving consist**. The picker lists
  the line's consists in the columns Consist, Line, Vehicles and Home depot (initial widths 240,
  140, 75 and 190; minimum width 700), marks the chosen consist as selected and shows a disabled
  **No consist is available.** row when the line has none. The model's `report` calls
  `consist_order_frame_t::set_representative_consist`, which stores the choice;
  `consist_order_frame_t::update_representative()` validates the choice on its next call and
  updates the arriving strip on that call. A consist-bound schedule shows **Arriving formation:
  <name>** and hides the selector. The heading's tooltip states that a click on a vehicle in the
  strip selects its position; for a line-bound schedule it adds that orders at earlier stops may
  change the formation that arrives.
  The order pane (`scroll_order`) lays the cards in wrapped rows:
  `cont_order_overview_t::init_table` (gui/consist_order_gui.cc) places one
  `gui_consist_order_element_t` per position in a table of `ORDER_CARDS_PER_ROW` (four) columns
  inside one scroll pane, so a long order wraps onto further rows and leaves the window width as
  it is. The pane is capped at the height of `ORDER_VISIBLE_ROWS` (two) card rows
  and scrolls vertically for the rest; a horizontal bar is enabled only while at least one card is
  expanded, because the compact grid fits the pane width. While the Vehicle picker tab is active,
  the picker's "+" insertion marker occupies one cell at its position while **Insert as new
  position** is chosen, and every position at and after it moves back one place. A card is
  compact by default and its
  "Details" button reveals the full control set for that position. Every card shows the position
  number, the vehicle images and a translated caption under each specific-vehicle alternative
  (fixed width, with the full name in the tooltip); the compact form adds, on separate lines, one
  full-word label per active setting: "Replace", "Optional", "Loaded only" or "Empty only", with
  "-" when no setting is active. The full control set is "Any vehicle may occupy this slot",
  "This slot may be omitted", "Replace the vehicle here", the "Required load state" selector and
  one Edit/Remove row per rule-based alternative (`gui_vehicle_description_element_t`).
  The Departure preview (`update_departure_preview`) sits under the order pane and uses the
  same four-column wrap: one group per position with the picture, the translated vehicle name
  and the full state word "Kept", "Replaced", "Added" or "Exchanged", all carrying the
  position's tooltip. It scrolls vertically inside `DEPARTURE_VISIBLE_ROWS` (two) position
  rows and has no horizontal bar; the sentence below it names the vehicles left at the stop
  and the line or consist that may take them.
  Pressing `bt_change_traction` opens the transient `change_traction_frame_t`
  (`magic_change_traction`), which shows the replaced vehicles in `gui_traction_strip_t` above a
  table of three fixed-height choice rows, one row for "Same type", "Different type..." and
  "Flexible...". The frame title is the translation key "Change locomotive here" or "Change
  horses here"; the opening button `bt_change_traction` uses the same words with a trailing
  ellipsis. Each row is a `traction_choice_row_t` holding a fixed-size preview
  `gui_traction_strip_t`, the choice button with the **Recommended** label centred directly
  beneath it, and the wrapped explanation. The button column is as wide as the widest of the
  three choice buttons and the translated **Recommended** label; the label's line is reserved on
  every row, so a recommendation changes neither the row height nor the position of a control. The
  rows use the alternating
  `SYSCOL_LIST_BACKGROUND_EVEN` and `SYSCOL_LIST_BACKGROUND_ODD` colours and a
  `SYSCOL_SHADOW` separator line. A recommended row uses `SYSCOL_TD_BACKGROUND_HIGHLIGHT`,
  and the selected row an accent border in `SYSCOL_TEXT_STRONG`. The preview cell and the
  button/label stack keeps its size on every row, so selecting a choice or choosing a type
  or rule changes only the graphic and never the row heights or the window size. Cancel sits at
  the bottom left and Commit at the bottom right.
  Its "Different type..." and "Flexible..." choices open the transient `traction_type_picker_t`
  (`magic_traction_type_picker`) and `traction_rule_picker_t` (`magic_traction_rule_picker`)
  windows. `traction_type_picker_t` is a depot-style picker: through `gui_convoy_assembler_host_t`
  it hosts `gui_convoy_assembler_t` in single-type mode (a click on a vehicle reports its type as
  the chosen type instead of adding it to a composition) with the depot's images, tabs, filters
  and hover specification pane, and offers only powered zero-capacity types that satisfy
  `traction_order_valid`. Its "Number of vehicles:" input (`gui_numberinput_t num_count`) sets
  how many vehicles of the chosen type replace the analysed powered units, and "Choose" is
  disabled with an explanatory message when the type and number fail `traction_order_valid`.
  `traction_rule_picker_t` shows the six rule-bound rows as one three-column table headed
  "Constraint", "Minimum" and "Maximum" with fixed-width `rule_bound_numberinput_t` inputs; the
  traction type is chosen with mutually exclusive buttons ("Any" and one per
  `vehicle_desc_t::engine_t` value) that draw the theme's fuel symbol where one exists and the
  translated type name otherwise; the matching types appear as pictures in
  `gui_vehicle_type_grid_t` (gui/components/gui_convoy_assembler.*), whose specification pane
  shows the full specification of the type under the mouse.
  A recommendation is shown by the row's **Recommended** label, which is visible only on a
  recommended row, and the choice button's tooltip states the reason; the button text states the
  choice.
  Committing applies a new order through `consist_order_frame_t::apply_traction_order` and, when
  the stop has fewer suitable spare traction units than the change needs, opens the transient
  `traction_spare_prompt_t` (`magic_traction_spare_prompt`). Its "Set up spare vehicles..." button,
  enabled only when `haltestelle_t::can_lay_over()` is true, opens `traction_spares_frame_t`
  (`magic_traction_spares`), which lists suitable stored consists and loose vehicles by connected
  depot. Its "Open depot" button creates the depot frame (`depot_frame_t`, keyed by
  `(ptrdiff_t)depot`) in a non-overlapping position beside `traction_spares_frame_t`, and its
  "Send" button calls `depot_t::call_depot_tool('T', ...)`. Closing `consist_order_frame_t` destroys these
  transient windows. None of these transient frames overrides `get_rdwr_id()`, so they are not
  written to the window restore block.
  The right pane holds the "Loose stock", "Consist copier" and "Vehicle picker" tabs and the
  "Leftover vehicles" block, which sets
  which line or consist may take the vehicles the order releases.
  The block has the mutually exclusive buttons "Same line or consist" and "Any line or
  consist", and the button "Choose line or consist..." opens `fleet_picker_frame_t` with
  `leftover_recipient_picker_model_t`, a `fleet_picker_model_t` that lists the lines and
  consists of the schedule's way type registered at the edited stop. The chosen line or
  consist appears beside the button; a stored named line or consist that no longer uses the stop
  reverts to "Same line or consist".
  The "Loose stock" tab (`update_loose_stock`) lists `haltestelle_t::get_laid_over()` with
  load, readiness, the line or consist that may take the vehicle and a "Use type" button; its
  rows rebuild from a signature that includes the readiness. It sits in the scroll pane
  `scroll_loose_stock`, whose content container is a `content_min_scroll_container_t`; that
  container reports a non-zero minimum scroll size, so the pane is as wide as the table it holds.
  The "Consist copier" shows the selected consist in `scrollx_convoy_image`, a horizontal
  scroll pane around `consist_preview_t`; that component's non-zero minimum scroll size makes
  the pane use the image's own size, so a long consist scrolls sideways inside the window.
  The "Vehicle picker" tab embeds the depot window's `gui_convoy_assembler_t picker_assembler`
  in single-type mode at compact specification width (`set_compact_spec(true)`), so a click on a
  vehicle chooses its type rather than adding it to a composition.
  `consist_order_frame_t` implements `gui_convoy_assembler_host_t`: `single_type_accepts`
  applies the tab's filters and `picker_type_connects` (coupling to the positions before and
  after the target), and rejects in Alternative mode a type that the target position already
  lists; `single_type_selected` records the choice and marks it with
  `set_selected_type`, `update_data` refreshes the controls without rebuilding the lists,
  `set_windowsize` calls `set_panel_width` so the list wraps at the window width, and
  `fit_picker_assembler_to_screen` sizes the specification viewport to the screen height left
  after the window's other controls.
  The tab's insertion controls are two mutually exclusive `button_t::roundbox_state` buttons,
  **Insert as new position** and **Add another type for position** (the member
  `insert_alternative`, read through `is_alternative_mode()`), the heading **Add the chosen
  vehicle type:**, the "Position" label with `numimp_append_target`, the buttons "Add vehicle",
  "Add rule slot" and "Change to this type", and a `gui_label_buf_t` sentence
  (`lb_insert_meaning`) that `init_input_value_range` rewrites to state what the chosen number
  does. **Insert as new position**
  accepts 1 to the position count plus one and inserts a new position there, moving later
  positions back; **Add another type for position** accepts 1 to the position count, is disabled
  while the order is empty, adds the chosen type as another type that may fill that position, and
  disables "Add rule slot" while it is active. The sentence reads "The chosen vehicle type is
  added as another type that may fill position %u." in the another-type mode, "The selected
  vehicle is inserted as new position %u; later positions move back one place." for a new
  position before the end, and "The selected vehicle is added at the end as position %u." at the
  end. "Change to this type" acts on the position selected in the operation bar. The schedule
  stop row shows an R/C/D operation badge
  (`gui_schedule_entry_t::set_reformation_marker`) beside the trigger display [CODE].

## Open questions

- `gui_chart_t::set_ltr`: the comment above the declaration in `gui_chart.h` describes value 2
  as left-to-right, but the condition in `gui_chart_t::draw` maps value 2 to right-to-left. No
  caller passes 2. Decide whether value 2 should follow the comment or the code, or remove the
  unused values.
- Cross-window stacking, draw order and hit-testing in gui/simwin.* — document.
- Conventions of the list-frame/*_stats pattern (many `*list_frame_t` + `*_stats_t` pairs).
- themes.src → skin_desc pipeline (→ [data-and-pak](data-and-pak.md)).
- Is a subfolder split warranted (components vs. frames vs. lists)? Decide during a breadth pass.
