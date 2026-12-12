---
status: draft
verified: ex-15 @ 6ca2532a46; revised 2026-12-09 for AI Company authority and the deferred Deputy Manager
---
# Controller authority: AI Companies and the future Deputy Manager

**Covers:** `bot/scope.{cc,h}`, `bot/controller.{cc,h}`, `bot/audit.{cc,h}`,
`gui/ai_option_t.{cc,h}`, `karte_t::set_tool_api`, `karte_t::call_work_api`,
`script/api/api_command.cc`.

Read when defining the first-release AI Company authority model, the fixed tool allowlist, the
Audit Log, or the future Deputy Manager Controller Scope. The runtime is in [runtime](runtime.md);
the finance actions are in [finance](finance.md).

Code claims are `[CODE ex-15 @ 6ca2532a46]` unless tagged otherwise. Design proposals are
`[UNVERIFIED]` and are not implemented.

## First release: AI Company authority

[UNVERIFIED]

An AI Company is its own company. It has no human owner, so its Controller Session receives the
full authority of that company within a fixed tool allowlist. The first release has no
per-category Controller Scope and no spending budgets; those belong to the deferred Deputy
Manager.

The fixed allowlist permits:

- the company's own construction actions: ways, bridges, tunnels, station and stop buildings,
  depots, way objects, signals and signalboxes, headquarters, terraforming and demolition;
- vehicle purchase, [Consist](../glossary.md) assembly, depot start, sale, mothballing, removal
  and copying;
- line creation, schedule changes, target fleet size, Consist assignment and withdrawal;
- [Fleet Management](../ex-15/fleet-management.md) policies and replacement recipes;
- company and line renaming;
- [finance actions](finance.md): borrowing, bond issuance, refinancing, early repayment, outside
  equity, equity buy-back and the dividend policy;
- read-only access to the public world, other companies' public statistics, cities, industries,
  stops, lines, Consists and descriptors.

The fixed allowlist excludes:

- map-editor tools (`TOOL_CHANGE_CITY_SIZE`, `TOOL_BUILD_HOUSE`, `TOOL_BUILD_FACTORY`,
  `TOOL_CITY_CHAIN`, `TOOL_LINK_FACTORY`, `TOOL_STEP_YEAR`, `TOOL_FILL_TREES` and the other
  map-editing tools);
- admin and company-creation tools (`world.create_player`, `world.remove_player`, and the
  company-creation and AI-activation commands);
- `player_x.set_allow_access_to`, because `tool_access_t::init` changes the player encoded in
  `default_param` and ignores the acting player [CODE];
- `debug.pause`, the GUI and message functions, `halt_x.add_cargo`, `halt_x.clear_cargo`, and the
  `city_x`, `factory_x` and `settings_x` mutators;
- scenario-only test hooks and direct world mutators;
- any action as another player.

The `get_my_player` binding in `call_tool_init` and `call_work_api` gives the AI Company precedence
over any player argument in the script, so a controller script cannot spend another company's
money [CODE script/api/api_command.cc]. The command helpers that target a halt, line, Consist,
depot or headquarters also check the target owner through `player_t::check_owner` or an explicit
owner comparison; `set_allow_access_to` is the exception and is excluded [CODE simtool.cc].

The finance actions are command-backed `TOOL_CHANGE_PLAYER` commands. They act only when the
player encoded in the command equals the acting player and the company is unlocked [CODE
simtool.cc]. The engine enforces the [Credit Rating, Term-Debt Limit and equity
facility](../cost-of-capital.md), the dividend-policy bounds and the insolvency rules; the
controller cannot bypass them [CODE player/finance.cc].

## First-release controls

[UNVERIFIED]

The AI Company window provides:

- **Start and stop**: start or stop the Controller Session for this AI Company.
- **Status**: disabled, waiting for adapter, connected, suspended or stopped.
- **Port and token**: display and copy controls, plus the `bot-api-<player_nr>.json` path.
- **Recent actions**: the Audit Log tail.
- **Revoke**: stop the session, close the socket, clear the queue and invalidate the token.

The player-list AI active toggle starts and stops the same session; the saved `active` flag remains
the company's enable state.

The Audit Log records every Action Function call, including finance actions: timestamp, game date,
tool, arguments, estimated and booked cost, result, duration and Squirrel opcode count. It is
written to `bot-<player_nr>.log` in `env_t::user_dir`, is append-only and is not part of the
savegame. The AI window shows the tail.

A revoke stops the session immediately. A tool already sent to the local command queue cannot be
recalled; the one-action-at-a-time design limits the number of commands in flight. On a game load
or a network resync, the session stops; the AI Company is idle until the human starts a new
session.

## First-release threat model

[UNVERIFIED]

| Actor | Capability | Mitigation |
| --- | --- | --- |
| An LLM that makes a bad decision | Can use the full AI Company authority | Fixed allowlist, Audit Log, start/stop/revoke; the AI Company is not the human's company |
| A compromised or modified MCP Adapter | Can send any Local API request | Loopback bind, token, engine-side allowlist, strict argument validation |
| Another local user | Can connect if they find the token | Per-user token file, random token, one connection, source logging |
| A malicious `.nut` Action Function | Can call any registered helper | The fixed allowlist and the helper-level intent are independent of the script |
| A controller bug | Can spend the AI Company's money | The company is separate from the human; the Audit Log and the stop/revoke controls limit the damage |

Residual risks:

- **One-action overshoot**: the first release has no spending budget, so one action can spend more
  than the human expected. The AI Company's finance is separate from the human's, and the human
  can stop the session.
- **Already-sent command**: a revoke cannot recall a command already in the local queue.
- **No per-category scope**: the first release grants the full AI Company authority. The
  per-category Controller Scope is the Deputy Manager feature.

## Future release: Deputy Manager

[UNVERIFIED]

The Deputy Manager binds a Controller Session to a human player's company in a multiplayer game.
The human grants a Controller Scope: action categories, spending limits, rate limits, an optional
region and destructive-action permissions. The scope is session-local and is enforced by the game
process.

Proposed scope fields:

| Field | Meaning |
| --- | --- |
| `allow_observe` | Read-only Query Functions. Always granted for a connected session. |
| `allow_build_way` | Build roads, rail, tram, monorail, maglev, air and water ways |
| `allow_build_structure` | Build bridges, tunnels, way objects and signals |
| `allow_build_stop` | Build stations, stops, extensions, depots and headquarters |
| `allow_terraform` | Raise, lower, flatten and change the climate of tiles |
| `allow_buy_vehicle` | Buy vehicles and assemble [Consists](../glossary.md) |
| `allow_sell_vehicle` | Sell, scrap, mothball or remove vehicles |
| `allow_schedule` | Create, change or delete lines and schedules; assign Consists; set target fleet size |
| `allow_fleet_policy` | Set [Fleet Management](../ex-15/fleet-management.md) policies and replacement recipes |
| `allow_dispose_line` | Delete a line or remove a service |
| `allow_finance` | Borrow, refinance, repay, issue or buy back equity and set the dividend policy |
| `allow_company_admin` | Rename the company or its lines, change colours and liveries |
| `max_single_spend` | Maximum booked cost of one Action Function, in 1/100 credits |
| `max_month_spend` | Maximum net company expenditure in one game month, in 1/100 credits |
| `max_new_vehicles_month` | Maximum number of vehicles bought in one game month |
| `max_actions_minute` | Maximum Action Function calls per real minute |
| `allow_region` | Optional bounding box for construction and terraforming |

The default Deputy Scope is `allow_observe` only. The human grants the other categories
explicitly, including `allow_finance`; the recommended default withholds finance because borrowing
and equity change the company's capital structure and are better handled by the owner.

## Deputy enforcement points

[UNVERIFIED]

The Controller Scope is enforced in the game process, not in the MCP Adapter. The enforcement
points are `karte_t::set_tool_api` and `karte_t::call_work_api` [CODE simworld.cc]. The runtime
sets a current-session pointer around each Squirrel call and around every resume of a suspended
call, because a composite Action Function issues its next tool from that resume.

The C++ command helper sets `intent`, a `controller_action_t` with its Controller Scope category
and estimated cost, before it calls the tool. `bot_session_t::authorise(tool, player, pos, intent)`
checks:

1. The tool id is on the controller API allowlist for the intent's category.
2. The intent's category is granted.
3. The estimated cost fits `max_single_spend` and the remaining `max_month_spend`.
4. The position is inside `allow_region` when the category is construction or terraforming.
5. The action rate is below `max_actions_minute`.
6. The attempt is recorded in the Audit Log, whether allowed or refused.

The helper clears `intent` after the tool dispatch, so a later tool call that does not set a new
intent is refused. The finance helpers declare `allow_finance`; they also return the engine's own
refusal reason, so the scope and the finance rules are both enforced.

The multiplayer Deputy Manager has two additional properties:

- It runs inside the human's client. The client sends the tools through the normal `nwc_tool_t`
  path; the server sees the human's authenticated client. No server change and no company password
  are needed.
- The human can change the scope while connected and revoke the session at any time. A revoke
  cannot recall a tool already sent to the server.

## Deputy threat model and residual risks

[UNVERIFIED]

- **One-action overshoot**: a single action can exceed a spend limit by its own cost. The session
  suspends after the action and the human is notified.
- **Already-sent command**: a revoke cannot recall a command already sent to the server.
- **No server-side attribution**: the server sees the human's client; the Audit Log is the only
  record that the action came from the deputy.
- **No server-side scope**: a modified client could ignore the scope. The threat model assumes the
  human's client is trusted; the scope protects against the LLM and the adapter, not a modified
  game binary.
- **Read access to other companies**: the API can read other companies' public statistics, as the
  GUI can. The controller has no access to another company's password or private action path.

## Code size

[UNVERIFIED]

- First-release AI Company authority, Audit Log, start/stop and revoke and tests: about **300 to 500
  added code lines across 5 to 10 files**.
- Future Deputy Manager: Controller Scope, enforcement, deputy window, revoke and tests: about
  **1,000 to 2,000 added code lines across 10 to 20 files**, including the two-process network
  tests.

## Open questions

- Should the first release grant the AI Company full authority, or should it use a fixed subset of
  the future Controller Scope? The design recommends full authority within the fixed allowlist,
  because the company is not the human player's.
- Should the first release expose company takeover and the voluntary-takeover flag? The design
  recommends leaving takeover to the human; the finance actions are included.
- Should the Deputy Scope include finance by default? The design recommends withholding it by
  default; the human can grant it.
- Should the Audit Log be visible to the server operator in Deputy Mode? The design keeps it local
  to the client.
- Should a Deputy session survive a network resync by rebinding to the same player number? The
  design recommends a new session for safety.
