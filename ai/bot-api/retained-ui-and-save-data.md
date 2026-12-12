---
status: draft
verified: ex-15 @ 6ca2532a46; revised 2026-12-09 for the retained AI UI and save data
---
# Retaining the AI UI and save data

**Covers:** `player/ai.h`, `player/ai.cc`, `player/ai_goods.{h,cc}`,
`player/ai_passenger.{h,cc}`, `gui/ai_option_t.{cc,h}`, `gui/player_frame_t.cc`,
`gui/money_frame.cc`, `dataobj/settings.{h,cc}`, `simworld.cc`.

Read when implementing the first-release change that keeps the existing AI player interface and
replaces the internal planner with an external controller. The controller architecture is in
[bot-api](../bot-api.md); the runtime is in [runtime](runtime.md).

Code claims are `[CODE ex-15 @ 6ca2532a46]` unless tagged otherwise. Design proposals are
`[UNVERIFIED]` and are not implemented.

## What stays

[UNVERIFIED]

The first release keeps the AI player types, the company classes and the existing UI:

- The player type values `AI_GOODS` and `AI_PASSENGER` remain. There is no new external-controller
  player type.
- The `ai_t`, `ai_goods_t` and `ai_passenger_t` classes remain in the player hierarchy. They keep
  their fields and their version-conditioned `rdwr` blocks. `karte_t::rdwr_gamestate` continues to
  create them from `settings_t::player_type` before calling `players[i]->rdwr(file)` [CODE].
- The player-list entries "Goods AI" and "Passenger AI" remain in `gui/player_frame_t.cc`, and the
  AI active toggle remains for AI companies [CODE].
- The AI company's "Operating by Goods-AI" and "Operating by Passenger-AI" messages remain
  [CODE].
- The `ai_option_t` window remains as the AI company's configuration window. Its entry point is
  the AI company's finance window `headquarter` button in `gui/money_frame.cc`. The draw path
  currently disables that button for AI players, so the first-release UI work restores it
  [CODE].
- The AI company's `player_t::get_ai_id` continues to return `AI_GOODS` or `AI_PASSENGER`, so the
  player list, the server list and the savegame type byte are unchanged [CODE].

## What changes in the AI classes

[UNVERIFIED]

The planners are the obsolete part: they use `way_builder_t`, `simlinemgmt_t` and `schedule_t` and
do not use [Consist Orders](../glossary.md), [depot maintenance and
overhaul](../ex-15/depot-maintenance.md), [replenishment](../ex-15/range-stops-replenishment.md),
[Fleet Management](../ex-15/fleet-management.md), [signalling](../signals-and-blocks.md) or [cost
of capital](../cost-of-capital.md) [CODE].

The decision layer is removed; the save-compatible state remains:

- Delete `ai_goods_t::step` and `ai_passenger_t::step`. The classes inherit the empty
  `player_t::step`, so an AI Company makes no decisions when no controller is attached [CODE].
- Delete `ai_goods_t::new_year`, `ai_goods_t::set_active`, `ai_passenger_t::set_active`,
  `ai_goods_t::report_vehicle_problem`, `ai_passenger_t::report_vehicle_problem` and
  `ai_passenger_t::finish_rd`. These methods only reset or initialise planner state. The base
  `player_t` methods handle finance, solvency and vehicle-problem reporting [CODE].
- Keep `ai_goods_t::notify_factory`. It removes a deleted factory from the saved
  forbidden-connection list, so the list stays consistent across a factory deletion [CODE].
- Keep every `rdwr` body and every serialized field. The controller does not read the planner
  fields; they exist so that the save block stays byte-compatible with saves written by earlier
  builds and with saves written to an older target version.
- Keep the `road_transport`, `rail_transport`, `ship_transport` and `air_transport` flags. The
  first-release controller exposes them to the LLM as preferred-mode hints. Keep
  `construction_speed` as a serialized field, but remove its control from the AI window; it has no
  effect on the controller.

The classes are therefore save-compatible shells and preferred-mode records, not planners. The
external controller is bound to the AI Company by its `player_nr`; it is not part of the player
class and adds no player state.

## The AI window

[UNVERIFIED]

The `ai_option_t` window keeps its title and its finance-window entry point. Its contents change:

- The four transport-mode checkboxes remain and edit the saved preferred-mode flags. The controller
  reads them through a new `player_x.get_preferred_modes()` getter returning `{road, rail, ship,
  air}`; the flags are hints, and the controller may depart from them.
- The `construction_speed` number input is removed. The field remains serialized.
- A controller status area shows whether a Controller Session is running for this AI Company, the
  Local API port, the token and the `bot-api-<player_nr>.json` path.
- Start and stop controls start and stop the Controller Session. The AI active toggle in the
  player list performs the same start and stop action.
- The Audit Log tail shows the most recent actions and their results.
- A revoke control stops the session and invalidates the token.

The window is client-local. It sends no network command and its controller state is not saved. In a
network game the first release does not start an AI Company Controller; the window shows that the
controller is available only in single-player. The multiplayer Deputy Manager is a later release
([authority](authority.md)).

## The AI active toggle and multiple AI Companies

[UNVERIFIED]

The player-list active toggle currently changes `player_t::active` through
`karte_t::change_player_tool(karte_t::toggle_player_active, ...)` [CODE]. The first release makes
the toggle the controller enable switch:

- Turning an AI Company on starts a Controller Session for that company.
- Turning it off stops the session.
- The saved `active` flag remains in `settings_t::player_active`; after a load, an active AI Company
  shows "controller disconnected" until the human starts a session.
- Each AI Company has its own Controller Session and its own Local API port and token. The manager
  supports several AI Companies at once. The MCP Adapter can connect to one or more of them.

If the player-list toggle is not suitable for starting and stopping the session (for example,
because the network command path changes `active` on every peer), the first release can use the AI
window's start and stop controls as the authoritative switch and keep the toggle as the saved
enable flag. The design leaves this as an implementation choice.

## Savegame effect

[UNVERIFIED]

The savegame format does not change:

- The player type byte remains `AI_GOODS` or `AI_PASSENGER`.
- The AI class `rdwr` block remains in the same position and with the same version conditions.
- No new player type, no separate compatibility class and no `EX_SAVE_MINOR` bump are needed for
  the AI change.
- A save written by a build with the old planners loads through the same classes and the same
  `rdwr` code.
- A save written by the new build keeps the same AI block. The planner fields contain whatever the
  last old planner wrote, or the values loaded from the save; the controller ignores them.

The only savegame-related work is verification: load a save with a Goods AI Company and a
Passenger AI Company, save it again, reload it, and confirm that the companies, lines, Consists and
assets are unchanged. This is much smaller than a compatibility shim because the classes and blocks
are retained.

## Tests

[UNVERIFIED]

1. Load a savegame written by a build with the old planners, with one Goods AI Company and one
   Passenger AI Company. Confirm that both companies and their assets load and that no controller
   is running.
2. Start a Controller Session for one AI Company, perform a read-only query and a simple build
   action, save, reload, and confirm that the company and its assets are unchanged.
3. Save the same game targeting an older supported version and load it with a build that contains
   the old AI classes. The AI block must remain readable.
4. Create a new AI Company through the player list. Confirm that the type, name, colour and
   starting money match the existing behaviour, and that the company is idle until a session
   starts.
5. Turn the AI active toggle off and on. Confirm that the Controller Session stops and starts.
6. Open the AI window from the AI company's finance window. Confirm that the status, port, token,
   start, stop and revoke controls are usable.
7. Confirm that the AI Company Controller cannot act as the human player or another AI Company.

## Code size

[UNVERIFIED] The AI shell and UI change is small in added code: about **300 to 500 added code
lines across 5 to 10 files**, with roughly **1,000 to 2,000 lines of planner code deleted**. It is
larger than the City growth margin rule change but smaller than the Staff costs package in added
code. The deletion and the window layout need care. The item most likely to need revision is the
window layout if the existing `ai_option_t` needs more space for the controller status and Audit
Log.

## Open questions

- Should the AI active toggle start and stop the Controller Session, or only set the saved enable
  flag while the AI window's start/stop controls own the session? The design recommends the
  window controls own the session and the toggle mirrors the saved enable flag if the network
  command path makes direct session control awkward.
- Should the four transport-mode checkboxes remain as preferred-mode hints, or should the repurposed
  window remove them? The design recommends keeping them; they are existing saved data and give the
  LLM useful constraints.
- Should `ai_goods_t::notify_factory` remain, or should the forbidden-connection list be cleared on
  load? The design recommends keeping it for save fidelity.
- Should the AI Company's planner fields be cleared on load to make it explicit that they are
  unused, or left exactly as loaded for a faithful re-save? The design recommends leaving them
  exactly as loaded.
