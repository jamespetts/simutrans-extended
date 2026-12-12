---
status: draft
verified: ex-15 @ 6ca2532a46; preliminary design 2026-12-09
---
# Controller runtime, Local API and MCP adapter

**Covers:** the proposed `bot/controller.{cc,h}`, `bot/local_api.{cc,h}`, `bot/json.{cc,h}`,
`bot/session.{cc,h}` and `bot/audit.{cc,h}`; `simmain.cc` command-line handling;
`karte_t::interactive`; the `script_vm_t` call path; the proposed `tools/mcp/` adapter.

Read when implementing the Controller Session, the Local API, the JSON bridge, the main-loop
scheduling, the request queue or the MCP Adapter boundary. The authority model is in
[authority](authority.md); the Squirrel library is in [squirrel-reuse](squirrel-reuse.md). The
terms Controller Session, Local API, MCP Adapter, Audit Log, Query Function and Action Function are
defined in [bot-api](../bot-api.md#terms).

Code claims are `[CODE ex-15 @ 6ca2532a46]` unless tagged otherwise. Design proposals are
`[UNVERIFIED]` and are not implemented.

## Components

[UNVERIFIED]

The Squirrel VM is the `script_vm_t` instance described in
[scripting-and-tests](../scripting-and-tests.md).

| Component | Responsibility |
| --- | --- |
| `bot_controller_t` | Manages the Controller Sessions, starts and stops them per AI Company, and dispatches requests to each session's Squirrel VM |
| `bot_session_t` | Holds the bound AI Company player number, the Audit Log, the request queue and the VM state; the future Deputy Manager adds the Controller Scope |
| `bot_local_api_t` | Owns one loopback listening socket per session, accepts one client per socket, authenticates the token, frames newline-delimited JSON and queues requests |
| `bot_json` | Strict JSON parser and writer for primitives, arrays and tables; rejects instances and functions |
| `bot_audit_t` | Appends action records to the session log and keeps a bounded in-memory list for the AI window |
| `bot_scope_t` | Future Deputy Manager only: holds the Controller Scope and answers authorisation queries |
| `gui/ai_option_t` | Existing AI window, repurposed for controller status, start/stop, token, Audit Log and revoke |

The module name `bot/` distinguishes the controller runtime from `script/api/`, which holds the
Squirrel bindings, and from `network/`, which holds the game network protocol.

## Session lifecycle

[UNVERIFIED]

1. The human starts the controller for an AI Company from the AI window or the player-list AI
   active toggle. The bound player is the AI Company's `player_nr`; the first release does not
   start a controller for a human player's company.
2. `bot_controller_t::start` generates a random token from `sim_async_rand` or the platform random
   source, not `simrand`, opens a loopback listener on an ephemeral port, writes
   `bot-api-<player_nr>.json` in `env_t::user_dir`, and creates a `script_vm_t` with the controller
   base file.
3. `script_vm_t::set_my_player` binds the VM to the AI Company's player number.
4. The MCP Adapter reads one or more `bot-api-<player_nr>.json` files or receives the port and
   token from its configuration, connects to each session, sends `hello`, and receives the session
   description.
5. The adapter sends `call` requests. `bot_local_api_t` queues each request; the main loop
   dispatches at most one request per session at a time.
6. On revoke, game load, game exit or socket loss, `bot_controller_t::stop` closes that session's
   socket, stops the VM, clears the queue and removes its `bot-api-<player_nr>.json`. Commands
   already in the local command queue execute normally.

The controller manager supports one session per AI Company and several AI Companies at the same
time. Each session has its own port, token, VM and Audit Log. The MCP Adapter can manage several
sessions; a `call` names the session by its file, port or a session identifier in the `hello`
exchange.

The session is not saved. A load creates a new world and invalidates every `player_t` pointer and
every [quickstone handle](../project-architecture.md), so every session stops on `karte_t::load`
and on the network resync load. The human starts a new session for each AI Company after the load.
This is deliberate: a saved session could hold stale player numbers or scopes that the human no
longer remembers granting.

Each `bot-api-<player_nr>.json` file contains the port, the token, the AI Company player number,
the game process identifier and the controller base revision. On POSIX systems it is created with
mode `0600`. On Windows it is created in the per-user profile directory. The file is removed on a
clean stop.

## Main-loop integration and threading

[UNVERIFIED]

`bot_local_api_t::poll` is a non-blocking method called from `karte_t::interactive` once per
iteration, before the simulation step. The manager polls each active session's listening socket;
each `poll` accepts at most one connection, reads complete lines, writes queued responses and
returns. It does not touch world state.

`bot_controller_t::step` is called from the same loop after `poll`. It gives each active session a
bounded slice and dispatches at most one request per session. If a session's VM suspends on a tool
call or on the opcode budget, that session resumes on a later iteration. A request remains in
flight until the VM returns a result, the request times out, or the session is stopped. The
per-session slices keep one busy AI Company from starving the others or the simulation.

All world access therefore happens on the main thread. The network layer is also single-threaded
and polled from the main loop [CODE]. The controller follows the same pattern. It adds no worker
thread, mutex or condition variable, so it adds no new threading class and no new lock-order risk.

The controller does not change the game's pause state or speed. Queries run while the game is
paused. Actions are accepted while the game is paused; the local command queue processes them. A
future Deputy Manager session in a network game would use the server's stamped command time.

## Request and response protocol

[UNVERIFIED]

The Local API is newline-delimited JSON over a TCP socket bound to `127.0.0.1`. One line is one
JSON object. The maximum line length is 1 MiB. The protocol version is an integer in the `hello`
exchange.

```
C: {"id":1,"method":"hello","params":{"token":"...","protocol":1}}
S: {"id":1,"result":{"protocol":1,"player":3,"mode":"ai_company","company":"..."}}
C: {"id":2,"method":"call","params":{"tool":"company_overview","args":{}}}
S: {"id":2,"result":{"status":"ok","data":{...}}}
C: {"id":3,"method":"call","params":{"tool":"build_line","args":{...}}}
S: {"id":3,"result":{"status":"pending","action_id":7}}
C: {"id":4,"method":"get_action","params":{"action_id":7}}
S: {"id":4,"result":{"status":"ok","data":{...}}}
```

Methods:

- `hello`: authenticate and describe the session.
- `call`: invoke a named Query Function or Action Function with a JSON object of arguments.
- `get_action`: read the state and result of a pending action.
- `cancel`: request cancellation of a pending action. A tool already sent to the server cannot be
  cancelled; the response states that.
- `resume`: resume a session suspended by the timeout or by the human's suspend control.
- `get_help`: read a player help topic for the MCP help resources.
- `ping`: keepalive and liveness check.
- `close`: close the session.

Errors use `{"id":n,"error":{"code":"...","message":"..."}}`. Codes distinguish a malformed
request, an unauthorised action, an unknown tool, an invalid argument, a busy session and a script
error. The adapter maps them to MCP errors.

The adapter serialises requests: one `call` in flight per session. This matches the single VM and
avoids interleaving tool calls. A second `call` while one is in flight receives a `busy` error
unless the first call returned `pending`; in that case the adapter polls `get_action`.

The action result is a table with `ok`, `error`, `data` and, for composite actions, `parts`. Each
part reports the sub-action, its result and its booked cost. A composite action that partially
succeeds returns `ok: false` with the successful and failed parts listed. The controller does not
attempt an automatic rollback; the LLM decides whether to repair or remove the partial work.

## JSON bridge

[UNVERIFIED]

Query Functions and Action Functions return plain Squirrel tables, arrays, strings, integers,
booleans and null. The C++ bridge converts those values to JSON. It rejects instances, functions,
userdata and cyclic tables. It applies a maximum depth of 16 and a maximum encoded size of 1 MiB.

JSON arguments are converted to Squirrel primitives. The bridge accepts integer-valued JSON
numbers only; a fractional number is an error because the game's quantities are integers. Strings
are length-limited. Coordinates are accepted as `{x, y, z}` objects and converted to `koord3d`.
Object handles are accepted as integer ids; the `.nut` function validates the id against the
current world.

The bridge does not expose raw C++ pointers or `userdata` to the adapter. A Query Function that
walks an entity must build a snapshot table; the existing `convoy_x.get_vehicle_snapshot` is the
pattern [CODE].

A dedicated JSON library is not selected. The design recommends a small, strict parser and writer
in `bot/json.{cc,h}` because the accepted schema is narrow and the input is untrusted. A vendored
single-header library is an acceptable alternative if it is tested against malformed input. The
choice is an open question.

## Squirrel call and result path

[UNVERIFIED]

The current `script_vm_t` is designed for scenario callbacks, not request/response. A queued call
that suspends on a tool returns the string `"suspended"`; the return value is delivered to a
registered callback or discarded. The controller needs the result of the specific call it
started.

The design proposes one of two implementations, to be chosen by a spike:

1. Add `script_vm_t::call_function_async` and `script_vm_t::get_last_result`. The async call stores
   the call's return value in a VM registry slot when `intern_resume_call` completes it. The
   controller reads and clears the slot. This is the smaller change and matches the single-call
   request model.
2. Use `script_vm_t::prepare_callback` with a C++ callback that stores the result in the session.
   This reuses the existing scenario callback machinery but adds a callback lifetime and
   cancellation problem.

The spike must verify that a player-scoped VM receives the tool result through the local command
queue in the first release. The future Deputy Manager adds a separate two-process test of the
`NWC_TOOL` callback path; the current suite has not exercised that path across processes [CODE].

## Request scheduling and budgets

[UNVERIFIED]

- One request in flight per session. The queue depth is bounded (for example, 16 requests). A full
  queue returns `busy`.
- Squirrel calls use an opcode budget. `script_vm_t::intern_call_function` passes 10,000 Squirrel
  VM instructions (opcodes) to `sq_call_restricted`, and `intern_resume_call` passes 10,000 to
  `sq_resumevm` [CODE]. The controller uses the same order of magnitude and
  resumes across frames. A Query Function that needs more work is paginated or rewritten as a C++
  bounding-box helper.
- C++ planners receive a wall-clock budget and a maximum number of expanded states. A plan that
  exceeds the budget returns a `timeout` result with the partial route or a failure reason. The
  controller does not block the client for an unbounded time.
- Heavy planning runs at a month boundary or while the game is paused. The adapter exposes the
  game date so the LLM can choose when to plan.
- The Audit Log records the opcode count, wall-clock duration and result size of every call. This
  gives the data needed to tune the budgets.

## Failure handling

[UNVERIFIED]

| Event | Behaviour |
| --- | --- |
| Malformed JSON or oversized line | Close the connection; log the reason; do not change the game |
| Wrong token | Close the connection after a short delay; log the source address |
| Unknown tool or invalid argument | Return an error to the adapter; no game action |
| Fixed allowlist refusal, or Controller Scope refusal in the future Deputy Manager | Return `unauthorised` with the refused tool or category; log the attempt |
| Squirrel script error | Return `script_error` with the script stack; keep the session alive unless the VM is corrupted |
| Tool returns an error | Return the tool's error string in the action result; the VM remains usable |
| Tool timeout | Return `pending`; the adapter polls `get_action`; a later timeout returns `timeout` |
| Socket loss | Stop the session; the company becomes idle |
| Game load or network resync | Stop the session; remove `bot-api-<player_nr>.json`; require a new session |
| Human revoke | Stop the session immediately; close the socket; clear the queue |
| Game exit | Stop the session; remove `bot-api-<player_nr>.json`; flush the Audit Log |

A session that stops does not alter the company. Existing Consists continue to run. The human can
start a new session and resume control.

## MCP adapter boundary

[UNVERIFIED]

The MCP Adapter is a separate process. It owns the Model Context Protocol (MCP) handshake, tool
schemas, resource definitions, prompt text and LLM-facing error messages. It connects to each
session's Local API with the port and token from `bot-api-<player_nr>.json` or its own
configuration. One adapter can manage several AI Company sessions.

The adapter exposes coarse tools, not one tool per game action. A proposed first set:

- **Company and finance reads**: `observe_company`, `get_finance`, `world_overview`.
- **Finance actions**: `issue_loan`, `repay_loan`, `refinance_loan`, `issue_equity`,
  `buy_back_equity`, `set_dividend_policy`.
- **Network reads**: `list_lines`, `get_line`, `list_stops`, `list_vehicles`.
- **World and planning**: `list_cities`, `list_industries`, `plan_route`, `find_site`.
- **Actions**: `build_infrastructure`, `create_service`, `adjust_service`, `dispose_assets`.
- **Session**: `get_action`, `get_audit_log`.

The adapter also exposes resources for slow-changing data: the company overview, the line list
and a coarse terrain grid. It exposes the player help pages as `simutrans://help/index` and
`simutrans://help/<topic>`, composed with the English API Overlays; see
[documentation](documentation.md). Resources are optional for the first milestone; tools are
sufficient for the action path.

The adapter does not enforce the first-release fixed allowlist or the future Controller Scope. It
may hide tools that the authority forbids, but the game process is the authority. A modified
adapter must not be able to exceed the allowlist or the scope.

## Deployment

[UNVERIFIED]

- **First release, single-player AI Company**: the game process hosts the Local API and one
  Controller Session per AI Company. The adapter runs on the same machine. The AI Company is the
  existing Goods AI or Passenger AI company created through the player list.
- **Future Deputy Manager**: the human's client process hosts the Local API and the Controller
  Session. The adapter runs on the human's machine. The client sends the tools to the server. The
  server requires no change.
- **Standalone headless AI competitor**: a headless client process hosts the Controller Session
  and joins a server as an ordinary client. It authenticates with a company password. The adapter
  may run on the same machine as the headless client. This variant is a later milestone.
- **Remote control of a server**: out of scope for the first design. A remote controller would
  need a server-side authority model, transport security and multi-tenant isolation.

## Code size

[UNVERIFIED] The runtime is about **2,000 to 3,000 added code lines across 10 to 15 files**,
including the multi-session manager, the loopback socket, the JSON bridge and the scheduler. That
is comparable to the Cost of capital package's code change. The result-capture spike is included.
The two-process tool-resumption test belongs to the future Deputy Manager verification in
[plan](plan.md).

## Open questions

- Should the Local API use TCP over loopback or stdio? TCP allows the adapter to run as an
  independent process and survives an adapter restart; stdio ties the adapter's lifetime to the
  game process. The design recommends TCP.
- Should the controller base file be `simutrans/script/controller_base.nut` or a renamed
  `ai_base.nut`? The design recommends a new name so that the external controller and the retained
  AI player classes are not confused.
- Should the Local API use one listener per AI Company or one listener with a session identifier?
  The design recommends one listener per AI Company for isolation and simple token handling.
- Should a session survive a network resync by rebinding to the same player number, or require the
  human to restart it? The design recommends requiring a restart for safety.
