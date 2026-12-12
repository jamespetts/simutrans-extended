---
status: draft
verified: ex-15 @ 6ca2532a46; revised 2026-12-09 for the existing AI UI and a single-player first release
---
# MCP/LLM company controller and bot API

**Covers:** the retained `ai_t`, `ai_goods_t` and `ai_passenger_t` player classes as save-compatible
shells; the existing AI player UI in `gui/player_frame_t.cc` and `gui/ai_option_t.cc`; the proposed
`bot/` module; the player-scoped Squirrel controller VM; the loopback Local API; the MCP Adapter;
the first-release AI Company authority model and the deferred Deputy Manager.

Read when planning or reviewing the replacement of the in-engine AI planners with an external
MCP/LLM controller, keeping the existing AI player UI, scoping the first single-player release,
assessing how much work an AI coding agent can carry, adding query or planning functions to the
Squirrel API, or designing the future multiplayer Deputy Manager.

Code claims are `[CODE ex-15 @ 6ca2532a46]` unless tagged otherwise. Design proposals are
`[UNVERIFIED]` and are not implemented. The decision to keep the AI UI and to defer the Deputy
Manager is user direction [USER-DIRECTION:2026-12-09].

## Purpose and target

The in-engine AI planners are not viable for Simutrans-Extended. The existing AI player *interface*
is worth keeping: the player list creates Goods AI and Passenger AI companies, the AI active toggle
enables and disables them, and the AI company's finance window has an AI configuration entry point.
The first release keeps that interface and replaces only the internal planner with an external
large language model (LLM) controller.

The first release controls **AI Companies in single-player games**. A second, later release adds a
**Deputy Manager** that acts inside a human player's company in a multiplayer game with a limited
authority. The Deputy Manager is deferred because it needs the multiplayer authority model, a
client-side command path and two-process network testing; none of those is required for an AI
Company controlled in a single-player game.

The replacement is not a 15.x beta target [USER-DIRECTION:2026-12-08]. The preliminary design does
not commit to a release.

## Terms

- **AI Company**: a company whose player type is `AI_GOODS` or `AI_PASSENGER`, created through the
  existing player list. The type values, the company classes and the savegame blocks are retained.
- **AI Company Controller**: the first-release Controller Session bound to an AI Company. It has
  the full authority of that company within a fixed tool allowlist. It cannot act as another
  company and cannot use map-editor, admin, scenario or test functions.
- **Controller Session**: the runtime binding between one Local API client connection, one AI
  Company and one player-scoped Squirrel VM. A session owns a request queue and an Audit Log. A
  session is local to one game process and is not saved.
- **Local API**: the loopback-only, newline-delimited JSON interface exposed by the game process.
  It is not the Simutrans network protocol and does not use `NETWORK_VERSION`.
- **MCP Adapter**: the separate process that exposes Model Context Protocol tools and resources to
  an LLM host and translates them into Local API calls.
- **Query Function**: a Squirrel function in the controller library that reads game state and
  returns a plain table. A Query Function changes no game state and consumes no synced random
  number.
- **Action Function**: a Squirrel function in the controller library that invokes one or more game
  tools through `command_x`, `depot_x`, `line_x`, `player_x` or `convoy_x`. An Action Function may
  change game state only through the game's command path.
- **Audit Log**: the session-local record of Action Function calls, their arguments, their
  estimated and booked costs, their results and their duration.
- **API Overlay**: the English, adapter-shipped additions to a player help topic that map the
  mechanics to tool names, arguments, units, limits and failure modes.
- **Deputy Manager** (future release): a Controller Session bound to a human player's company in a
  multiplayer game. It has a **Controller Scope**: the set of action categories, spending limits,
  rate limits and destructive-action permissions that the human grants. The Controller Scope is
  session-local and is enforced by the game process.

## Current position

`player/ai.h` defines `ai_t : public player_t`; `ai_goods_t` and `ai_passenger_t` derive from it.
`settings_t::player_type` stores `AI_GOODS` or `AI_PASSENGER`, and `karte_t::rdwr_gamestate`
recreates the class before calling `players[i]->rdwr(file)` [CODE]. The AI classes write a
version-conditioned state block after `player_t::rdwr` [CODE].

The planners run from `ai_goods_t::step` and `ai_passenger_t::step`. They use `way_builder_t`,
`simlinemgmt_t` and `schedule_t`, and do not use the Extended systems added after their design.
Their building actions call `tool_t::general_tool[tool]->work(this, pos)` directly rather than the
`nwc_tool_t` command path [CODE].

The existing AI UI is described in
[retained-ui-and-save-data](bot-api/retained-ui-and-save-data.md): the player-list Goods AI and
Passenger AI entries, the AI active toggle, the `ai_option_t` window and the AI company messages.
The Squirrel API has a scenario mode and an unused player-scoped mode; the player-scoped mode binds
a Squirrel virtual machine (VM, `script_vm_t`) to one player and is the controller's foundation
[CODE].

## Target architecture

The controller runs inside the game process, not on the game server:

```
single-player game process

MCP host (LLM)
    |
    | MCP
    v
MCP Adapter (separate process)
    |
    | Local API: loopback, newline-delimited JSON, token
    v
AI Company Controller Session (one per AI Company)
  - player-scoped Squirrel VM, bound to the AI Company's player_nr
  - request queue
  - Audit Log
    |
    +--> Query Function ---> read world state
    |
    +--> Action Function ---> command_x / depot_x ---> local nwc_tool_t queue
```

The first release has three boundaries:

- **MCP is not the game protocol.** The MCP Adapter speaks Model Context Protocol to the LLM host
  and the Local API to the game. The game does not implement MCP; the Local API is a small
  newline-delimited JSON protocol.
- **The Local API is loopback-only.** It binds to `127.0.0.1`, requires a per-session token, and
  accepts one client per session. It is disabled by default.
- **The AI Company Controller acts through the game's command path.** In a single-player game the
  existing local command queue executes the tool. The controller never writes simulation state
  directly.

One Controller Session is created per AI Company. The manager supports several AI Companies at
once, each with its own Local API port, token and `bot-api-<player_nr>.json` file. The MCP Adapter
can connect to one or more of them. A future Deputy Manager uses the same runtime with a different
bound player and a Controller Scope.

## First release: AI Companies in single player

[UNVERIFIED]

The first release keeps the existing AI interface and replaces the planner behind it:

- The `ai_t`, `ai_goods_t` and `ai_passenger_t` classes remain as save-compatible shells. Their
  `rdwr` methods, fields and player type values are unchanged. The planner code, the `step`
  overrides, the `finish_rd` planner initialisation and the vehicle-problem overrides are removed.
  `ai_goods_t::notify_factory` remains so that the saved forbidden-connection list stays consistent
  when a factory is deleted.
- The player list still offers "Goods AI" and "Passenger AI", and the AI active toggle still
  enables and disables an AI Company. The AI active toggle starts and stops the Controller Session
  for that company.
- The "Configure AI" window is restored for AI companies and repurposed. The four transport-mode
  checkboxes remain and become preferred-mode hints that the controller can query; the
  `construction_speed` control is removed from the window, but the field remains serialized. The
  window gains controller status, start and stop controls, the Local API port and token, and the
  Audit Log tail.
- The controller binds to the AI Company's `player_nr`. The company's own money, assets and
  maintenance are used. The controller cannot act as the human player or as another company.
- The AI Company has the full authority of its own company within a fixed tool allowlist,
  including [finance actions](bot-api/finance.md): borrowing, bond issuance, refinancing,
  early repayment, outside equity, equity buy-back and the dividend policy. The first release has
  no per-category Controller Scope and no spending budgets; those belong to the deferred Deputy
  Manager.
- The controller can read the company's [Credit Rating and Term-Debt Limit](cost-of-capital.md), soft
  and hard credit limits, loan and equity instruments, marginal issue rates, make-whole settlement,
  buy-back prices, equity facility, dividend target and reserve floor. The engine computes the rates
  and enforces the limits; the controller does not invent them.
- The player help pages remain the mechanics source. The MCP Adapter composes them with an English
  [API Overlay](bot-api/documentation.md) per topic, so the LLM reads the same mechanics as the
  player plus the tool names, units, limits and failure modes.
- After a save and load, the AI Company exists as before and the Controller Session is gone. The
  human restarts the session from the AI window. The company is idle until then.

The savegame result is important: because the AI classes and their `rdwr` blocks remain, a savegame
written by a build with the old planners loads without a compatibility shim, and a savegame written
by the new build keeps the same AI state block. There is no new player type, no separate
compatibility class and no `EX_SAVE_MINOR` bump for the AI change. The save block's planner fields
are unused by the controller; they are retained so that the format and any older-build round-trip
stay intact.

## Future release: Deputy Manager

[UNVERIFIED]

The Deputy Manager reuses the same runtime with a human player's company and a Controller Scope
granted by that player. It runs inside the human's multiplayer client, sends tools through
`nwc_tool_t`, and needs no server change or company password. The human can change the scope or
revoke the session at any time. The scope, enforcement and threat model are in
[authority](bot-api/authority.md). Deferring it removes the multiplayer authority model, the
two-process network test and the hardest security questions from the first release.

## Why the Squirrel API is the foundation

The player-scoped Squirrel VM is the natural controller runtime because it already has the
properties the controller needs [CODE]:

- It is bound to one player. `player.self()` returns that player, and `call_tool_init` and
  `call_work_api` give the bound player precedence over any player argument in the script. A
  controller script cannot spend another company's money.
- Query Functions and Action Functions use the same API and command path as the scenario tests.
  Tool calls suspend the VM, and the command result resumes it with the tool's error string.
- `sq_call_restricted` and `sq_resumevm` bound the number of Squirrel opcodes per call. The queued
  call mechanism resumes a long query or a tool call across main-loop iterations, and the VM runs
  on the main thread, so no new thread or lock is needed for world access.

The gaps are specific and can be closed without changing the architecture:

- the player-scoped registration needs a capability filter so that controller scripts cannot call
  scenario, debug, GUI, map-editor, admin or test-only functions;
- the VM needs a request/response result path for asynchronously resumed calls;
- the API needs route planning, site finding, tunnel building, headquarters building, depot
  disposal and bounding-box queries ([planning](bot-api/planning.md)), and finance actions and
  instrument queries ([finance](bot-api/finance.md));
- the API needs a machine-readable conversion from plain Squirrel tables to JSON.

The design deliberately does not let the LLM write Squirrel. The controller library is fixed,
reviewed code. The LLM selects a named Query Function or Action Function and supplies typed
arguments. This keeps the authority model enforceable and prevents an LLM-generated script from
bypassing the fixed allowlist. The details are in
[squirrel-reuse](bot-api/squirrel-reuse.md).

## Constraints

- **Determinism.** Query Functions must not call `simrand` or `sim_async_rand`
  ([sync-and-determinism](sync-and-determinism.md)), and must not mutate synced state. Action
  Functions must use the command path. The controller runs only on the main thread.
- **Savegame stability.** The AI classes, their fields and their `rdwr` blocks remain. The AI change
  adds no savegame field and no version bump. The planner fields are retained but unused.
- **Performance.** The Local API is polled from the existing main loop. Query Functions have an
  opcode budget and a result-size limit. C++ planners have a time budget. Heavy planning runs at
  month boundaries or while the game is paused, not in the per-step path.
- **Security.** The Local API is loopback-only and token-authenticated. The fixed tool allowlist is
  enforced in the game process, not in the MCP Adapter. Arguments are validated in the game
  process. The Audit Log is written to the user data directory, not to the savegame.
- **Presentation.** Every new user-facing string goes through `translator::translate` exactly
  once. The AI window is a normal `gui_frame_t` and follows [gui](gui.md).

## Size

In code-size terms, the first release with maintenance and finance is roughly **6,000 to 9,000
added code lines across 30 to 50 files**, with about **1,000 to 2,000 lines of old planner code
deleted**. That is about the size of the **Cost of capital plus Equity finance** packages, or the
**Fuel and movement physics** package. It is larger than **Road vehicle operations** and smaller
than the full **Consist recombination** or **Depot and Fleet Management** clusters.

The new-construction release is estimated at **8,000 to 12,000 added code lines across 40 to 60
files**, closer to the full Fuel and movement physics or Consist recombination sets. The
documentation bridge is a small additional layer; the player-doc content update is a separate
queued task.

The measured comparison, counting rules and caveats are in [size](bot-api/size.md). The work
packages and AI-agent effort are in [plan](bot-api/plan.md).

## What is not in scope for the first release

- The Deputy Manager and the Controller Scope. These are the next release, described in
  [authority](bot-api/authority.md).
- A server-hosted multi-tenant controller service with remote authentication, isolation and rate
  limiting.
- A demand model or origin-destination matrix (the controller uses existing city, industry, halt
  and line statistics as proxies), and automatic multi-track signalling design.
- A general-purpose scripting interface for the LLM, changes to the game's simulation rules,
  economy or balance to suit the controller, or pakset-specific work.

## Document map

- [retained-ui-and-save-data](bot-api/retained-ui-and-save-data.md) - what stays in the AI classes and the UI, and why the savegame format does not change.
- [runtime](bot-api/runtime.md) - the Controller Session, the Local API, the JSON bridge, scheduling and the MCP Adapter boundary.
- [squirrel-reuse](bot-api/squirrel-reuse.md) - the player-scoped Squirrel registration and the Query Function and Action Function model.
- [finance](bot-api/finance.md) - borrowing, bonds, refinancing, equity, dividend policy and the instrument read model.
- [documentation](bot-api/documentation.md) - using the player help pages as the mechanics source and composing them with English API Overlays.
- [size](bot-api/size.md) - measured comparison with the feature packages completed since September 2026 and the controller's estimated code size.
- [planning](bot-api/planning.md) - route planning, site finding, tunnels, headquarters, depot disposal, Consist actions, bounding-box queries and connectivity.
- [authority](bot-api/authority.md) - first-release AI Company authority, the fixed allowlist and the future Deputy Manager scope.
- [plan](bot-api/plan.md) - work packages, milestones, estimates, AI-agent effort, risks and decisions.

## Open questions

- Should the AI Company Controller have full authority over its company in the first release, or
  should it reuse a fixed subset of the future Controller Scope? The design recommends full
  authority within the fixed allowlist, because the company is not the human player's.
- Should the four transport-mode checkboxes remain as preferred-mode hints? The design recommends
  keeping them; they are existing saved data and constrain the LLM.
- Which Extended fields are missing from the Squirrel read model? A field-level gap analysis
  against the GUI windows is still needed.

## Provenance

Code facts verified against ex-15 @ 6ca2532a46: `player/ai.h`, `player/ai.cc`,
`player/ai_goods.{h,cc}`, `player/ai_passenger.{h,cc}`, `player/simplay.{h,cc}`,
`gui/ai_option_t.{cc,h}`, `gui/ai_selector.{cc,h}`, `gui/player_frame_t.cc`, `gui/money_frame.cc`,
`dataobj/settings.{h,cc}`, `dataobj/gameinfo.{h,cc}`, `simworld.cc`, `simtool.cc`,
`script/export_objs.cc`, `script/script.{h,cc}`, `script/script_loader.cc`,
`script/api/api_command.cc`, `script/api/api_player.cc`, `script/api/api_map_objects.cc`,
`script/api/api_pathfinding.cc`, `network/network_cmd_ingame.cc`, `network/network_cmd.h`,
`bauer/wegbauer.h`, `finder/placefinder.h`, `simutrans/script/ai_base.nut` and the build source
lists. Deployment choices, the AI window contents, the fixed allowlist, the Local API, the MCP
Adapter and all work estimates are design proposals, not implemented behaviour. Keeping the AI UI
and deferring the Deputy Manager are user direction [USER-DIRECTION:2026-12-09].
