---
status: draft
verified: ex-15 working tree (2026-12-03; Fleet Substitution dialogue and loader-only window implemented)
---
# Fleet management: replace window migration

Parent: [fleet management](../fleet-management.md). This document defines how the existing vehicle
replacement window (`gui/replace_frame.cc`) is replaced by the Fleet Management window's Fleet
Substitution dialogue. It maps every control, records the retention default, the savegame
compatibility rules and the functionality check that the consolidation must preserve.
`[CODE]` is verified against the checked-out tree; `[PROPOSED]` is planned behaviour; `[OPEN]` is
unresolved.

The Fleet Management **Replace type...** action authors a substitution through
`TOOL_FLEET_ACTION`, and the **Cascade...** action opens the Consist plan table. The Consist
information and Line Management buttons open a preset in that dialogue. `replace_frame_t` is
constructed by `rdwr_all_win()` to consume a saved record and then destroys itself; no button
creates it. Fleet Management reproduces the Consist image comparison and tile occupancy bar with
`gui_convoy_assembler_t` and a separate current-Consist image list.

## Decision

The separate replacement window is removed as an authoring surface. The Fleet Management window's
Fleet Substitution dialogue becomes the only place where a player authors a replacement. The
**Replace type** button in the Consist information window (`gui/convoi_info_t.cc`) and the
**Replace vehicles** button in the Line Management window (`bt_replace`, source string
`replace_line_convoys`, in `gui/schedule_list.cc`) open the Fleet Management window with a
substitution that is preset for the Consist or line that the player started from. When the window is
already open, the existing window comes to the front and loads the preset instead of creating a
second window.

The data model keeps its existing fields and its save format. The cascade design adds one optional
receiving-depot field to `replace_data_t` and increments the save revision; apart from that field,
`convoi_t::replace_now()` keeps its execution rules.

## Substitution modes

The Fleet Substitution dialogue has three modes. The modes exist because the old window does three
different jobs, and a single type-by-type editor cannot express all of them.

### By type

One row per Fleet Type. The player sets a target type, or "nothing", for each source type, and
chooses the scope and the surfaces. This is the fleet-wide mode described in
[fleet management](../fleet-management.md#fleet-substitution). It cannot change the number of
vehicles in a Consist, because each source row maps to one target.

### By composition

The player edits an ordered vehicle list in `gui_convoy_assembler_t`, which the action dialogue
hosts through `gui_convoy_assembler_host_t`. Switching to a composition mode presets the assembler
from the first in-scope Consist. The old window's Consist-level work appears in the action dialogue:

- the **current Consist** is shown above the assembler as side-view images with the
  coupling-validity colours, upgrade markers, vehicle count, station-tile count and the
  `gui_tile_occupancybar_t` length bar, built by `fleet_action_frame_t::set_current_convoy()`;
- the scope options are **Only this Consist**, **all Consists of the company with the same
  composition**, and **all Consists of the line with the same composition**, matching the old
  `only_this_convoy`, `same_consist_for_player` and `same_consist_for_this_line` modes;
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
| **Full replace**, **Replace but stay**, **Mark for replacing** | Preserved as the three action buttons with the same labels |
| Only this Consist / all same-composition Consists / all same-composition Consists on the line | Preserved as **By composition** scopes |
| Replace all Consists on a line with one composition | Preserved as **Line composition** mode |
| Replace / sell / skip cycle | Replaced by the **Consist plan table**; see [the Consist plan table](consist-action-list.md) |
| Retain in depot, Use home depot, Use existing vehicles | Preserved as the `fleet_flag_retain`, `fleet_flag_home_depot` and `fleet_flag_force_new` options |
| Replace manually / On maintenance / On overhaul | Preserved as timing options in `fleet_action_frame_t::cb_timing` |
| Maintenance and overhaul timing disabled in simplified maintenance mode | Preserved, with the same tooltip |
| Net cost preview, including kept vehicles, upgrades and removed vehicles | `fleet_action_frame_t::update_preview()` shows purchases, in-place upgrades, delivery charges, scrap proceeds and the monthly fixed-cost change |
| Reset, Clear, Details | The **Clear** and **Details** controls are planned; switching composition modes resets the assembler from the source Consist |
| Affordability check before marking | Preserved; the preview checks the scope total and each execution checks again |
| Consist already in a depot is skipped | Preserved; the dialogue reports the skipped Consist |
| Window state restored after save and load | The confirmed recipe is saved on the Consist. An unconfirmed draft in the dialogue is not restored [OPEN] |

The check found three features that a type-by-type editor alone would have lost: line-wide
whole-composition replacement, the replace/sell/skip cycle, and the current-versus-replacement
visual check with the station-tile length bar. The three modes above preserve the first and third.
The cycle is replaced by the **Consist plan table** proposal in
[the proposal](consist-action-list.md), which is presented for approval before the design is
committed.

The cost preview keeps the old calculation for kept vehicles, in-place upgrades and new purchases.
For removed vehicles it uses the value that the execution actually books: zero for a retained
vehicle, `calc_scrap_value()` for a scrap, or the asking price for a second-hand listing. The old
preview used `vehicle_t::calc_sale_value()` for every removed vehicle, including a retained one,
which could overstate the refund [CODE `replace_frame_t::calc_total_cost()`;
`convoi_t::replace_now()`].

## Entry points and presets

| Entry point | Preset mode | Preset scope | Preset source rows | Preset target |
|---|---|---|---|---|
| Consist information **Replace type** | By composition | that Consist | the Consist's current composition | the same composition, so the player edits only what changes |
| Line Management **Replace vehicles** | Line composition | that line | the line's Consists | an empty composition for the player to build |
| Fleet tab **Replace type...** | By type | the selected type's scope | the selected type | the same type |

The player can switch mode before confirming. Switching from By composition to By type keeps the
source rows that the composition produced; switching from By type to By composition builds the
assembler from the selected Consist or from the first Consist in scope.

## Control mapping

| Existing control (`replace_frame_t`) | Fleet Substitution equivalent |
|---|---|
| `cb_replace_target` mode `only_this_convoy` | By composition scope: this Consist |
| `cb_replace_target` mode `same_consist_for_player` | By composition scope: all Consists of the company with the same composition |
| `cb_replace_target` mode `same_consist_for_this_line` | By composition scope: all Consists of the line with the same composition |
| `cb_replace_target` mode `all_convoys_of_this_line` | Line composition mode |
| `gui_convoy_assembler_t` target composition | The same component, hosted by `fleet_action_frame_t` |
| `numinp[state_replace]`, `numinp[state_sell]`, `numinp[state_skip]` | Consist plan table in `fleet_plan_frame_t` |
| `bt_autostart` (**Full replace**) | Action: send to depot, replace, restart |
| `bt_depot` (**Replace but stay**) | Action: send to depot, replace, hold |
| `bt_mark` (**Mark for replacing**) | Action: mark with the selected timing, do not send now |
| `bt_replace_at_manual`, `bt_replace_at_maintenance`, `bt_replace_at_overhaul` | Timing: manual, at the next maintenance visit, at the next overhaul visit |
| `bt_retain_in_depot` | Disposal: retain |
| `bt_use_home_depot` | Option: use the home depot |
| `bt_allow_using_existing_vehicles` | Option: use existing stock |
| `bt_reset` | Reset the target rows to the current composition |
| `bt_clear` | Clear the replacement recipe from the Consist (`convoi_t` tool `'X'`) |
| `lb_money` and `calc_total_cost()` | The action dialogue's cost preview |
| `bt_details` | The **Details** button beside the current Consist images |

The Fleet Substitution dialogue keeps `replace_data_t::on_replenish` unconnected, as the existing
window does; the option is not offered.

The actions use the existing `TOOL_CHANGE_CONVOI` commands `'R'` (set the replacement recipe), `'D'`
(send to the depot when empty and do not load) and `'X'` (clear the recipe), so the
depot-when-empty, no-load and clear behaviour is unchanged [CODE `simtool.cc`].

The old window coerces `immediate` and `automatic` to `manual`, so a newly opened replacement
defaults to manual and replaces when the Consist is next sent to a depot. A substitution opened
from the Consist information window keeps that default. A substitution opened from the Fleet tab
defaults to `on_maintenance`, as the parent document describes.

In simplified maintenance mode, the old window disables the **On maintenance** and **On overhaul**
timing choices with the tooltip "Disabled in simplified maintenance mode." [CODE
`replace_frame_t::update_replace_at_buttons()`; `settings_t::get_simplified_maintenance()`]. The
substitution dialogue keeps that rule.

## Retention and in-place upgrades

`convoi_t::replace_now()` uses an in-place upgrade only when
`replace_data_t::get_retain_in_depot()` is false, because a retained vehicle is needed for a
cascade [CODE comment in `simconvoi.cc`]. Retention therefore has a real cost: a plain replacement
that retains buys new vehicles where it could have upgraded in place.

The default follows whether the player asked for a cascade:

- a plain Fleet Substitution keeps the current default of `retain_in_depot` false, so it upgrades in
  place where it can and scraps the remaining old vehicles;
- a Cascade step sets `retain_in_depot` to true, because retention is the operation that supplies
  the next step;
- the player can switch retention on or off in either case, and the preview shows the cost
  difference between the upgrade in place and the purchase of new vehicles.

This keeps the existing replacement behaviour for a player who did not ask for a cascade, and it
does not charge that player for a capability that only a cascade uses.

## Savegame and window compatibility

`replace_data_t` is saved on each Consist and executes without the window, so removing the window
does not lose a pending replacement. One compatibility point remains:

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
