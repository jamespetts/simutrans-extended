---
status: draft
verified: ex-15 @ 6ca2532a46; revised 2026-12-09 for the single-player AI Company first release
---
# Controller work plan and size

**Covers:** work packages, milestones, estimates, AI-coding-agent effort, risks and decisions for
the retained AI Company UI and the external LLM controller.

Read when estimating, sequencing or reviewing the first-release AI Company controller, or when
deciding how much of it an AI coding agent can implement. The architecture is in
[bot-api](../bot-api.md); the detailed scopes are in
[retained-ui-and-save-data](retained-ui-and-save-data.md), [runtime](runtime.md),
[squirrel-reuse](squirrel-reuse.md), [finance](finance.md), [planning](planning.md) and
[authority](authority.md).

Code claims are `[CODE ex-15 @ 6ca2532a46]` unless tagged otherwise. All estimates are
`[UNVERIFIED]` design estimates, not commitments.

## Assumptions

- One experienced C++ developer familiar with Simutrans-Extended and the
  [Squirrel API](../scripting-and-tests.md), or an AI coding agent with human review.
- The work is developed on `ex-15`, because it is a major feature and the branch is the primary
  work target.
- The estimates include code, tests, documentation and review. They exclude [pakset](../data-and-pak.md)
  work, LLM prompt engineering, deployment infrastructure and 15.x beta work.
- The developer has access to a Windows MSVC build, a Linux CI run and the existing test harness
  and pakset fixtures.
- The first release controls AI Companies in single-player games. The Deputy Manager is a later
  release.

## Work packages

| Package | Deliverable | Depends on |
| --- | --- | --- |
| W1. AI shells and UI | Delete the planner overrides; keep the `rdwr` blocks, fields and `notify_factory`; restore and repurpose the AI window; wire the active toggle | - |
| W2. Controller runtime and Local API | `bot/` module; multi-session manager; loopback newline-delimited JSON; JSON bridge; scheduling; `bot-api-<player_nr>.json` | - |
| W3. Squirrel capability library | Host-mode refactor; Query Functions; Action Functions; maintenance actions; route planning, site finding, tunnel, headquarters, depot and bounding-box bindings | W2 |
| W4. Finance API | Loan, bond, refinance, repayment, equity, buy-back and dividend actions; instrument and rate queries | W1, W2 |
| W5. AI window and Audit Log | Controller status, start/stop, token, recent actions and revoke in `ai_option_t`; Audit Log | W1, W2 |
| W6. MCP Adapter | MCP Adapter process; tool schemas; resource definitions; Local API client; error mapping; examples | W2 |
| W7. Verification and hardening | Save round-trip; controller attach/detach; finance cases; RNG; adversarial input; performance; GUI verification | W1 to W6 |
| W8. Documentation bridge | Local API `get_help`; help-page converter; MCP `simutrans://help/*` resources; API Overlay index | W2, queued player-doc update |

The empirical size comparison is in [size](size.md). In completed-feature terms, the
maintenance-and-finance first release is in the range of the Cost of capital plus Equity finance
packages, or the Fuel and movement physics package. It is larger than Road vehicle operations and
smaller than the full Consist recombination or Depot and Fleet Management clusters. The work
packages are sequenced by dependency; the plan does not use engineer-day figures as its size
claim.

W8 is listed separately because the player help pages are being updated as a separate queued task.
The documentation bridge can run alongside the read-only observer; the API Overlay content is
written with the player-doc update.

## Milestones

### A. Read-only AI observer

Goal: prove the multi-session runtime, the Local API, the Squirrel VM and the AI UI with read-only
queries.

- Delete the AI `step` overrides and the other planner-only overrides; keep `rdwr`, the fields and
  `notify_factory`.
- Keep the player-list AI entries and the active toggle. Restore the AI window entry point and add
  controller status, start/stop and the token.
- Add the `bot/` multi-session manager, Local API, JSON bridge and `bot-api-<player_nr>.json`.
- Add the Local API `get_help` method and the MCP `simutrans://help/index` and
  `simutrans://help/<topic>` resources, so the LLM can read the player mechanics from the first
  observer milestone.
- Add five Query Functions: `company_overview`, `get_finance`, `line_summaries`,
  `convoy_summaries` and `world_overview`.
- Add the MCP Adapter with the matching tools.
- Test on a single-player save with one Goods AI Company and one Passenger AI Company.

This milestone has no Action Functions. It validates the stack and gives the LLM an observation
surface for an AI Company.

### B. AI Company maintenance and finance

Goal: an LLM can run an AI Company's existing network and manage its capital.

- Add Action Functions for schedules, target fleet size, withdrawal, depot disposal, replacement
  and [Fleet Management](../ex-15/fleet-management.md) policies.
- Complete W4: loans, bonds, refinancing, repayment, equity, buy-back, dividend policy and the
  instrument read model.
- Add the AI window's status, start/stop, token, Audit Log and revoke controls.
- Write the API Overlays for the finance, schedule, depot and fleet topics alongside the queued
  player-doc update; the player page remains the mechanics source.
- Test an AI Company that starts with a small road network, borrows to expand, maintains its fleet
  and stays solvent for several game years.

This is the first release's core product. It keeps the existing AI interface and replaces the
internal planner.

### C. New construction

Goal: an LLM can plan and build new infrastructure for an AI Company.

- Bind `way_builder_t::calc_route`, `get_route`, `calc_costs`, `set_maximum` and `init_builder` to
  `way_planner_x`.
- Add the `site_finder` over `placefinder_t`, `command_x.build_tunnel`, the headquarters helper and
  the bounding-box terrain and entity queries.
- Add the composite `build_infrastructure` and `create_service` Action Functions, including bridge
  and tunnel decomposition.
- Define a signalling policy for the first rail milestone: roads and single-train rail, with
  signals at terminals and passing loops.
- Test a complete new line from a plan to a running service on a small map, then on the
  [gargantuan save](../performance.md).

### D. Deputy Manager (future release)

Goal: a human can grant a limited controller authority over their own company in a multiplayer
game.

- Add the Controller Scope categories, including `allow_finance`, and the spending, vehicle and
  rate limits.
- Add the enforcement at `karte_t::set_tool_api` and `karte_t::call_work_api`, with the
  helper-declared `controller_action_t` intent.
- Add the deputy window, suspend, revoke and the session timeout.
- Test the two-process client command path, the scope refusals and the finance refusals.

This milestone is not part of the first release. It reuses the first release's runtime and
Squirrel library.

## AI-coding-agent effort

[UNVERIFIED]

The first release is much more suitable for an AI coding agent than a design that includes the
multiplayer authority model and the two-process command path, because the first release has
neither.

An AI agent can carry:

- the mechanical deletion of the planner overrides while retaining `rdwr` and the fields;
- the AI window repurpose and the player-list active-toggle wiring;
- the `bot/` runtime, loopback socket, JSON parser/writer and request scheduler;
- the MCP Adapter, tool schemas and examples;
- the Local API `get_help` method, the help-page converter and the MCP help resources;
- Query and Action Functions over the existing API, including the finance helpers;
- the documentation and most of the tests.

An AI agent needs human-supervised iteration for:

- the savegame round-trip and the older-target-version check;
- the Squirrel async result capture and the tool-resumption slice;
- route planning and site finding, which are the largest and least certain C++ additions;
- the GUI layout and visual verification;
- the API Overlay content against the queued player-doc update;
- finance edge cases: credit-limit refusals, make-whole settlement, equity facility and
  dividend-policy bounds;
- performance tuning of the multi-session scheduler and the planners.

In completed-feature terms, the read-only observer is smaller than Cost of capital. The
maintenance-and-finance release is about Cost of capital plus Equity finance, or the Fuel and
movement physics package. The new-construction release adds about another medium package. The
Deputy Manager is a small-medium addition with a disproportionate testing burden. These are
package comparisons, not calendar forecasts.

The bottleneck is not typing volume. It is the MSVC build and pakset load, the headless and Squirrel
test cycles, the need for human decisions on GUI and game behaviour, and the debugging of the
route planner. An AI agent should work in the milestones above, with a build and a focused test
after each package, rather than attempting the whole feature in one pass.

The Deputy Manager is the least AI-friendly part because it needs multiplayer permission tests,
two-process timing and desync checks. Deferring it is the single biggest reduction in AI risk.

## Dependencies and critical path

[UNVERIFIED]

- W1 (AI shells/UI) and W2 (runtime/Local API) can run in parallel.
- W3 (Squirrel library) depends on W2.
- W4 (finance) depends on W1 and W2; it can run in parallel with W3.
- W5 (AI window/Audit Log) depends on W1 and W2.
- W6 (MCP Adapter) depends on W2.
- W7 (verification) runs through every milestone.
- The Deputy Manager depends on the first release and on the two-process network test.

Critical path: **W2 result-capture spike -> W3 route/site bindings -> C new construction**.
The finance package is on a parallel path and should not delay the first maintainance release.

Early spikes:

1. **Squirrel async result capture.** A queued Squirrel call that suspends on a tool returns its
   value to the controller. Choose between `call_function_async` and the callback mechanism.
2. **Save round-trip.** Load an old-planner save with a Goods AI Company and a Passenger AI
   Company, save and reload, and compare the companies, lines, Consists and assets.
3. **Finance command round-trip.** Issue a loan, a bond and an equity issue; save and reload; repay
   and refinance; verify the instrument ids, cash and monthly bookings.
4. **RNG neutrality.** A Query Function that plans a road route leaves the synced random state
   unchanged.
5. **Multi-session scheduling.** Two AI Companies with active sessions do not starve each other or
   the simulation.

Each spike is a small, bounded task. If a spike fails, the affected milestone is re-scoped before
the main work continues.

## Risks

[UNVERIFIED]

| Risk | Impact | Mitigation |
| --- | --- | --- |
| AI window repurpose breaks the existing layout | UI regressions; visual artefacts | Keep the frame and mode checkboxes; add controls in a separate panel; run the GUI visual verification |
| Squirrel result capture is fragile | Controller cannot correlate results | Spike both implementations; one request per session |
| Route planner blocks the client | Frame stalls; poor AI decisions | C++ time budget; state limit; month-boundary planning; performance test |
| Finance edge cases are mishandled | Wrong debt, cash or dividend state | Use the engine's own refusal strings and limits; test each instrument and refusal |
| Save round-trip changes AI state | Older-target saves lose data | Keep `rdwr` and the fields unchanged; test old and new saves |
| AI Company overspends without a budget | The company fails | The AI Company is separate from the human; finance limits and the Audit Log; the human can stop the session |
| Water planning consumes `simrand` | Non-deterministic tests | Disable water planning in Query Functions; RNG test |
| Multi-session scheduler starves a session | One AI Company stops acting | Per-session slices; queue depth limits; timeout |
| LLM context is overloaded | Poor decisions; high token cost | Coarse tools; pagination; summaries; map grid instead of tile lists |
| Deputy Manager network tests fail | Future release slips | Deferred; the first release does not depend on it |

## What is touched

The first release touches:

- `player/ai.cc`, `player/ai_goods.cc`, `player/ai_passenger.cc`: delete the planner methods and
  the planner-only overrides; keep `rdwr`, the fields and `notify_factory`.
- `player/ai.h`, `player/ai_goods.h`, `player/ai_passenger.h`: keep the class declarations and
  saved fields; remove planner-only declarations.
- `gui/ai_option_t.{cc,h}`: repurpose the existing AI window.
- `gui/player_frame_t.cc`: keep the AI entries; wire the active toggle to the session manager.
- `gui/money_frame.cc`: restore the AI window entry point for AI companies.
- New `bot/` module: `controller`, `session`, `local_api`, `json`, `audit`; `bot/scope` is future.
- New finance bindings in `script/api/api_player.cc` (the `player_x` class).
- Host-mode refactor and new bindings in `script/export_objs.cc`, `script/script_loader.cc`,
  `script/api/api_control.cc`, `script/api/api_gui.cc`, `script/api/api_command.cc`,
  `script/api/api_map_objects.cc`, `script/api/api_convoy.cc` and `script/api/api_pathfinding.cc`.
- `simutrans/script/controller_base.nut` and `simutrans/script/bot/*.nut`.
- `tools/mcp/` for the adapter and `ai/bot-api/overlays/` for the API Overlays; the Local API
  `get_help` handler in the `bot/` module.
- A `karte_t::interactive` poll call and a `simmain.cc` command-line option.
- Build entries in `cmake/SimutransSourceList.cmake`, `Makefile` and `Simutrans-Extended.vcxproj`.
- Test cases in `tests/` and a Python integration test under `tools/mcp/tests/` or `scripts/`.

The first release adds no savegame field, no player type, no network command and no
`NETWORK_VERSION` change. The AI player types, classes, save blocks and UI entries remain.

The future Deputy Manager adds `bot/scope`, the deputy window, the client-side deployment and the
two-process tests.

## Decisions required

The design recommends the following:

1. **Keep the existing AI UI and player types** (recommended). The player-list entries, the AI
   active toggle, the AI window and the AI company messages stay. Only the internal planner is
   replaced.
2. **First release is single-player AI Companies only** (recommended). The Deputy Manager is a
   later release.
3. **Keep the AI classes as save-compatible shells** (recommended). No new player type, no
   separate compatibility class and no `EX_SAVE_MINOR` bump.
4. **Full AI Company authority within a fixed allowlist** (recommended). The first release has no
   per-category Controller Scope; the AI Company is not the human player's company.
5. **Finance is part of the first release** (recommended). The AI Company can borrow, issue bonds
   and equity, refinance, repay, buy back equity and set the dividend policy.
6. **Keep the transport-mode checkboxes as preferred-mode hints** (recommended). Remove the
   construction-speed control from the window but keep the field serialized.
7. **One Controller Session per AI Company** (recommended). The manager supports several
   companies; each session has its own port, token and Audit Log.
8. **MCP Adapter language**: Python for the prototype (recommended), Node.js or C++ later. The
   choice affects packaging, not the engine design.
9. **Documentation source**: use the player help pages as the mechanics source and a separate
   English API Overlay (recommended), rather than hidden API sections in the translated player
   files. The player-doc update is a separate queued task.

## Out of scope

- The Deputy Manager and the Controller Scope.
- A server-hosted, multi-tenant controller service with remote authentication, isolation and rate
  limiting.
- A new demand model or origin-destination matrix.
- Automatic multi-track signalling design.
- LLM-generated Squirrel or arbitrary tool parameters.
- Changes to the game's economy, physics or balance to suit the controller.
- Company takeover by the AI Company in the first release; the finance actions are included.
- A pakset-specific controller or pakset work.

## Recommended first steps

1. Run the Squirrel async result-capture spike. If it fails, fix the result path before building
   the action library.
2. Run the save round-trip spike with an old-planner save that contains a Goods AI Company and a
   Passenger AI Company. Confirm that retaining `rdwr` and the fields is sufficient.
3. Build Milestone A: delete the planner overrides, keep the save data, restore the AI window and
   add the multi-session runtime, Local API, JSON bridge and five read tools.
4. Add the finance package and the maintenance actions, then review the results with the user
   before starting the route-planning bindings.
