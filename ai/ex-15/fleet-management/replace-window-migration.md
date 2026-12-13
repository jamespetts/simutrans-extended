---
status: draft
verified: ex-15 working tree, single-window Replace window with disposal choices, second-hand purchases and compulsory coupled sets, loader-only old replacement window (2026-12-11 working tree); replacement recipe tool-string round trip and Scrap slot clearing (2026-12-13 working tree)
---
# Fleet management: replace window migration

Parent: [fleet management](../fleet-management.md). This document defines how the existing vehicle
replacement window (`gui/replace_frame.cc`) is replaced by the graphical Fleet Substitution window
(`fleet_replace_frame_t`). It maps every control, records the retention default, the savegame
compatibility rules and the functionality check that the consolidation must preserve.
`[CODE]` is verified against the checked-out tree; `[PROPOSED]` is planned behaviour; `[OPEN]` is
unresolved.

The Fleet Management **Replace type...** action authors a substitution through
`TOOL_FLEET_ACTION` and opens the graphical Fleet Substitution window. The **Cascade...** action
opens the Consist plan table. The Consist information and Line Management buttons open the same
substitution window with a preset. `replace_frame_t` is constructed by `rdwr_all_win()` to consume
a saved record and then destroys itself; no button creates it. Fleet Management reproduces the
Consist image comparison and tile occupancy bar with `gui_convoy_assembler_t` and a separate
current-Consist image list.

## Decision

The separate replacement window is removed as an authoring surface. The graphical Fleet
Substitution window becomes the only place where a player authors a replacement. The
**Replace** button in the Consist information window (`gui/convoi_info_t.cc`) and the
**Replace vehicles** button in the Line Management window (`bt_replace`, source string
`replace_line_convoys`, in `gui/schedule_list.cc`) open that window with a substitution that is
preset for the Consist or line that the player started from. The Fleet Management window stays
open if the player already has it open; those entry points do not open it.

The data model keeps its existing fields and its save format. The cascade design adds one optional
receiving-depot field to `replace_data_t` and increments the save revision; apart from that field,
`convoi_t::replace_now()` keeps its execution rules.

## Substitution modes

The generic confirmation dialogue used by the actions other than Replace has three modes. The
Replace action opens the two-tab window described in
[interface](interface.md#replace-window): **Replace type** maps one source type to one target type
in each Consist, and **Replace composition** edits the whole target composition. The rest of this
section describes the generic dialogue and the mapping from the old replacement window.

### By type

One row per Fleet Type. The player sets a target type, or "nothing", for each source type, and
chooses the scope. This is the fleet-wide mode described in
[fleet management](../fleet-management.md#fleet-substitution). A type that belongs to a
compulsory coupled set is replaced together with its companions, and a chosen target type
brings its own companions, so replacing such a set can change the number of vehicles in the
Consist.

### By composition

The player edits an ordered vehicle list in the consist assembler `gui_convoy_assembler_t`,
which the Replace window hosts through `gui_convoy_assembler_host_t`. The Replace window
hosts the same assembler on its Replace composition tab and previews the composition beside
the current consist; see [interface](interface.md#replace-window). Switching to a composition
mode presets the assembler from the first in-scope Consist. The old window's Consist-level work
appears in the Replace window and the plan table:

- the **current Consist** is shown in the Replace window's Current consist strip as side-view
  images with the coupling-validity colours, upgrade markers, vehicle count, station-tile count
  and the `gui_tile_occupancybar_t` length bar;
- the Replace window's scope choices are **This consist**, **All lines**, **Specific line**,
  **Specific consist** and **Current line**, with the line and consist choices using the shared
  line and Consist pickers. The other fleet actions no longer carry a composition mode or a
  current-Consist strip;
- the **Consist plan table** in `fleet_plan_frame_t` replaces the old Replace cycle. Each in-scope
  Consist has one action from that table (Replace, Cascade, Release to pool, Retire to depot or
  Keep). It opens from the **Cascade...** button;
- the assembler is restricted to vehicle types that the player's depots of the waytype can handle,
  by the traction-type filter that the old window builds from `depot_t::get_depot_list()` [CODE
  `replace_frame_t::init_traction_types()`].

### Line composition

The player builds one target composition and applies it to every Consist on the line, whatever the
current composition. This is the old `all_convoys_of_this_line` mode, opened by the **Replace
vehicles** button. It shows the line's Consist count and vehicle count and the multiple-traction
warning that the old window shows, and it keeps the help text that explains that the replacement
applies to every Consist on the line [CODE `replace_frame_t::update_data()`; `init_table()`]. It
does not offer the replace cycle, because the old line mode only replaces.

## Functionality check

Every old feature is checked against the consolidated design:

| Old feature | Consolidated design |
|---|---|
| Current Consist images, coupling colours, upgrade markers | Shown in **By composition** mode |
| Vehicle count, station tiles, tile occupancy bar | Shown in **By composition** mode |
| Line button, line name, line vehicle count | Preserved in **Line composition** mode and in the preset header |
| Multiple-traction warning for a line | Preserved in **Line composition** mode |
| Full vehicle assembler with filters and prices | `gui_convoy_assembler_t` in **By composition** and **Line composition** modes |
| Traction-type filter from the player's depots | Applied in both composition modes by `fleet_action_frame_t::init_traction_types()` |
| Electrification filter from the Consist or line | Applied in both composition modes from the source Consist's tile |
| **Full replace**, **Replace but stay**, **Mark for replacing** | Replaced by the single **Replace** button with the **When** timing. The replacement restarts the Consist when it is complete; a separate hold-in-depot outcome is not offered |
| Only this Consist / all same-composition Consists / all same-composition Consists on the line | Preserved as **This consist**, **All lines**, **Specific line** and **Specific consist** |
| Replace all Consists on a line with one composition | Preserved as **Specific line** |
| Replace / sell / skip cycle | Replaced by the **Consist plan table**; see [the Consist plan table](consist-action-list.md) |
| Retain in depot, Use home depot, Use existing vehicles | Preserved as the `fleet_flag_retain`, `fleet_flag_home_depot` and `fleet_flag_force_new` options; Retain is one of the **Disposal options** |
| New disposal choice and second-hand purchase | Persisted in `replace_data_t` at Extended save revision 39 |
| Replace manually / On maintenance / On overhaul | Preserved as timing options in `fleet_action_frame_t::cb_timing` |
| Maintenance and overhaul timing disabled in simplified maintenance mode | Preserved, with the same tooltip |
| Net cost preview, including kept vehicles, upgrades and removed vehicles | `fleet_replace_frame_t::update_preview()` shows purchases, in-place upgrades, delivery charges, scrap proceeds, second-hand prices and the monthly fixed-cost change |
| Reset, Clear, Details | **Clear** and **Reinstate current consist** are implemented on the Replace composition tab; the specification pane shows the figures that the old Details button exposed |
| Affordability check before marking | Preserved; the preview checks the scope total and each execution checks again |
| Consist already in a depot is skipped | Preserved; the dialogue reports the skipped Consist |
| Window state restored after save and load | The confirmed recipe is saved on the Consist. An unconfirmed draft in the dialogue is not restored [OPEN] |

The check found three features that a type-by-type editor alone would have lost: line-wide
whole-composition replacement, the replace/sell/skip cycle, and the current-versus-replacement
visual check with the station-tile length bar. The graphical assembler preserves the first and
third. The cycle is replaced by the **Consist plan table** proposal in
[the proposal](consist-action-list.md), which is presented for approval before the design is
committed.

The cost preview keeps the old calculation for kept vehicles, in-place upgrades and new purchases.
For removed vehicles it books the value that the execution actually books: zero for a retained
vehicle, `vehicle_t::calc_scrap_value()` for a scrap, and zero for a vehicle put up for sale until
another company buys it. A second-hand purchase is priced at the listing price plus its delivery
cost instead of the new price. The old preview used `vehicle_t::calc_sale_value()` for every removed
vehicle, including a retained one, which could overstate the refund [CODE
`replace_frame_t::calc_total_cost()`; `convoi_t::replace_now()`; `estimate_recipe()`].

## Entry points and presets

| Entry point | Initial tab | Preset scope | Preset target |
|---|---|---|---|
| Consist information **Replace** | Replace composition | This consist | the Consist's current composition |
| Line Management **Replace vehicles** | Replace composition | that line | the representative Consist's composition |
| Fleet tab **Replace type...** | Replace type | All lines | the source type's first upgrade, or Choose a type |

The initial tab and scope come from the entry point. A Consist or line entry point opens the
composition tab, because the player starts from a concrete Consist and the old replacement window
edited the whole composition. The Fleet tab's type action opens the type tab, because that action
is a fleet-wide type mapping. Both tabs remain available, and **Apply to** can widen a one-Consist
preset to All lines or a named line.

## Control mapping

| Existing control (`replace_frame_t`) | Fleet Substitution equivalent |
|---|---|
| `cb_replace_target` mode `only_this_convoy` | **Apply to: This consist** |
| `cb_replace_target` mode `same_consist_for_player` | **Apply to: All lines** |
| `cb_replace_target` mode `same_consist_for_this_line` | **Apply to: Specific line** |
| `cb_replace_target` mode `all_convoys_of_this_line` | **Apply to: Specific line** |
| `gui_convoy_assembler_t` target composition | The same component, hosted by `fleet_replace_frame_t` |
| `cb_target` target type dropdown | The same `gui_convoy_assembler_t` in single-type mode on the Replace type tab; a click chooses the type |
| `numinp[state_replace]`, `numinp[state_sell]`, `numinp[state_skip]` | Consist plan table in `fleet_plan_frame_t` |
| `bt_autostart` (**Full replace**) | The **Replace** action with **When: Immediately** |
| `bt_depot` (**Replace but stay**) | Not offered as a separate outcome; the new Consist restarts after the replacement |
| `bt_mark` (**Mark for replacing**) | The **Replace** action with a timing other than Immediately; the Consist is not sent now |
| `bt_replace_at_manual`, `bt_replace_at_maintenance`, `bt_replace_at_overhaul` | Timing: manual, at the next maintenance visit, at the next overhaul visit |
| `bt_retain_in_depot` | **Disposal options: Retain** |
| `bt_use_home_depot` | Option: use the home depot, with its name and position beside the button |
| `bt_allow_using_existing_vehicles` | Vehicle source: **Use depot stock first**; **Buy new first** and **Buy second-hand first** are the other two choices |
| `bt_reset` | **Reinstate current consist** on the Replace composition tab |
| `bt_clear` | **Clear** on the Replace composition tab; the replacement recipe is cleared from the Consist with `convoi_t` tool `'X'` [PROPOSED] |
| `lb_money` and `calc_total_cost()` | The action dialogue's cost preview |
| `bt_details` | The **Details** button beside the current Consist images [PROPOSED: the specification pane shows the same figures] |

The Fleet Substitution dialogue's timing list has `immediate`, `manual`,
`on_maintenance`, `on_overhaul` and `on_replenish`.

The Replace window sends one `TOOL_FLEET_ACTION` command: action 0 for Replace type and action 12
for Replace composition. On every peer the tool builds a `replace_data_t` and calls
`convoi_t::call_convoi_tool('R', ...)`, the same path as the old window's `TOOL_CHANGE_CONVOI`
command `'R'`. An immediate replacement then sends the Consist to a depot when it is empty and
stops it loading, so the depot-when-empty and no-load behaviour is unchanged [CODE `simtool.cc`].

The Replace window opens with **Immediately** selected for every entry point: the selected
Consists go to a depot when they are empty and are replaced there. The player can choose
another timing. When simplified maintenance mode is on, the **On maintenance** and **On
overhaul** choices are disabled, because those visits cannot happen while the mode suppresses
them; the window still opens with the usable Immediate choice.

In simplified maintenance mode, the old window disables the **On maintenance** and **On overhaul**
timing choices with the tooltip "Disabled in simplified maintenance mode." [CODE
`replace_frame_t::update_replace_at_buttons()`; `settings_t::get_simplified_maintenance()`]. The
substitution dialogue keeps that rule.

## Disposal and in-place upgrades

`replace_data_t` owns the disposal choice in one `disposal` field. `get_retain_in_depot()`
reports whether that choice is `disposal_retain`, so the existing callers keep their
behaviour [CODE `replace_data.h`].

`convoi_t::replace_now()` uses an in-place upgrade only when the disposal choice is not
Retain, because a retained vehicle is needed for a cascade [CODE comment in
`simconvoi.cc`]. Retention therefore has a real cost: a plain replacement that retains buys
new vehicles where it could have upgraded in place. A vehicle that is upgraded in place is
not left for sale or scrap, so the disposal choice applies to the vehicles that remain after
the in-place upgrades.

The default is Retain:

- Retain is the least destructive and most reversible outcome, so a plain Fleet
  Substitution retains the removed vehicles. Because it retains, it does not upgrade in
  place, and may buy new vehicles where an upgrade was available;
- a Cascade step also retains, because retention supplies the next step;
- the player can choose Retain, Put up for sale or Scrap in either case, and the preview
  shows the cost difference between the upgrade in place and the purchase of new vehicles.

This keeps the existing replacement behaviour for a player who did not ask for a cascade, and
it does not charge that player for a capability that only a cascade uses.

### Recipe tool string

The window commits a replacement through `replace_data_t::sprintf_replace()` and the convoi
replacement command `'R'`, which reconstructs the recipe with `sscanf_replace()`. The `~` terminator is
followed by the receiving depot, the disposal choice and the second-hand preference. The parser
skips the `~` before testing for the `|` that starts those fields; without that step it ignores
them, falls back to the legacy `retain` boolean and reconstructs **Put up for sale** as Scrap
[CODE `dataobj/replace_data.cc`].

The Scrap disposal deletes each old vehicle before the replacement vehicles are appended. The
deletion clears the vehicle array slot, because `convoi_t::front()` reads `vehicle[0]` regardless
of `vehicle_count` and the following `depot_t::append_vehicle()` calls `convoi_t::add_vehicle()`,
which would otherwise pass the freed vehicle to `update_default_name()` [CODE `simconvoi.cc`].

## Coupled sets

A compulsory coupled set is a group of vehicle types that must run together, such as a
steam locomotive and its tender. `get_compulsory_coupling_chain()` returns the set in
front-to-rear order [CODE `simdepot.h`]. `build_type_replacement_recipe()` replaces a
complete set with the complete set of the chosen target type, and leaves a partial set
unchanged. `get_compulsory_coupling_positions()` returns the image positions of the set that
contains a clicked vehicle, so the Current consist strip highlights the whole set. The
Replace type preview, the tool command and the execution all use the same helper, so the
group that the window shows is the group that `convoi_t::replace_now()` receives [CODE
`simtool.cc` action 0; `fleet_replace_frame_t::update_replace_preview()`].

## Second-hand purchases

The **Buy second-hand first** option sets `replace_data_t::purchase_second_hand`.
When a replacement needs to buy a target type, `convoi_t::replace_now()` first looks for a
complete compulsory set of that type offered by another company on the second-hand market.
It buys the set at the listing prices, pays the delivery cost and transfers the vehicles to
the buyer, using the same accounting as the depot window's second-hand purchase [CODE
`buy_second_hand_replacement_set()`]. The option is unavailable when no complete matching
set is offered, and while **Buy new first** is selected.

## Savegame and window compatibility

`replace_data_t` is saved on each Consist and executes without the window, so removing the window
does not lose a pending replacement. The disposal choice and the second-hand preference are
saved in the Consist's `replace_data_t` record from Extended save revision 39. A save written
before revision 39 loads with the old rule: a retained vehicle is retained and every other
removed vehicle is scrapped [CODE `replace_data_t::rdwr()`; `simversion.h`]. One window
compatibility point remains:

- `rdwr_all_win()` restores a window whose `get_rdwr_id()` is `magic_replace + cnv_id` or
  `magic_replace_line + line_id` by constructing `replace_frame_t()` and reading its `rdwr()` record
  [CODE `gui/simwin.cc`; `gui/replace_frame.cc`]. A savegame made while the replacement window was
  open therefore contains a record that the new code cannot ignore without reading it, because the
  record length is not stored.
- `replace_frame_t` keeps `rdwr()` and the fields that the record contains. `rdwr_all_win()`
  constructs it for the two magic values, and `replace_frame_t::rdwr()` destroys the window after
  reading the record. No button creates it. The class and the two magic values can be removed when
  the project no longer needs to load saves made with the old window.

The Fleet Management window shows each Consist that has a `replace_data_t` with an indicator and
lets the player edit or clear it, so a replacement authored in an older save is still visible.

## Open questions

- Should the unconfirmed draft in the substitution dialogue be restored after a save and load, as
  the old window restored its mode, cycle counts and options?
- Should the Consist plan table be shown in By type mode, and should the old cycle be kept as an
  alternative? The approval questions are in [the Consist plan table](consist-action-list.md).
- Should the replacement window remain available behind a setting for players who prefer it, or is
  the consolidation unconditional?
- Should the loader-only `replace_frame_t` be removed at the next savegame major revision, when
  saves made with the visible window are no longer supported?
