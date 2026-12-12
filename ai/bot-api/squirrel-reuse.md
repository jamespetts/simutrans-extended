---
status: draft
verified: ex-15 @ 6ca2532a46; preliminary design 2026-12-09
---
# Reusing the Squirrel API for the controller

**Covers:** `script/script.{h,cc}`, `script/script_loader.{h,cc}`, `script/export_objs.cc`,
`script/api/*.cc`, `simutrans/script/script_base.nut`, `simutrans/script/ai_base.nut`,
`squirrel/sq_extensions.*`, `bauer/wegbauer.*`, `finder/placefinder.*`, `dataobj/route.*`.

Read when adding Query Functions or Action Functions, changing the player-scoped Squirrel
registration, or binding route planning, site finding, tunnel building or depot actions. The
runtime that hosts the VM is in [runtime](runtime.md); the authority model is in
[authority](authority.md).

Code claims are `[CODE ex-15 @ 6ca2532a46]` unless tagged otherwise. Design proposals are
`[UNVERIFIED]` and are not implemented.

## The two existing VM modes

`script_loader_t::start_vm` creates a `script_vm_t` (the Squirrel virtual machine described in
[scripting-and-tests](../scripting-and-tests.md)), loads `script_base.nut`, loads a host base
file, and calls `register_export_function(vm, is_scenario)` [CODE].

- **Scenario mode** (`is_scenario = true`): `scenario_t::load_script` starts the VM on the server,
  loads `scenario_base.nut`, binds the VM to `PLAYER_UNOWNED`, and uses scenario rules to allow or
  forbid tools. `scenario_t::step`, `new_month` and `new_year` queue script calls. Clients do not
  run the scenario VM; they request results through `nwc_scenario_t` [CODE].
- **Player-scoped mode** (`is_scenario = false`): `register_export_function` registers the same
  modules but omits the scenario-only functions, and `export_player` registers
  `player_x.self()`. `script_vm_t::set_my_player` stores the bound player number in the VM
  registry, and `script_api::get_my_player` reads it. No code starts this mode
  [CODE].

The controller uses the player-scoped mode in a [Controller Session](../bot-api.md#terms) bound to
the AI Company's `player_nr`. The scenario mode stays independent: a map's scenario script and a
Controller Session must not share a VM, because the scenario is map-authoring code bound to no
player and the controller is player-scoped action code.

## Why the player-scoped mode is the right base

[UNVERIFIED]

The player-scoped mode already provides the controller's most important security property. In
`call_tool_init` and `call_work_api`, the player returned by `get_my_player` takes precedence over
the `player` argument supplied by the script:

```
player_t *player = get_my_player(vm);
if (player == NULL) {
    player = v.player;
    tool->flags |= tool_t::WFL_NO_CHK;
}
```

A controller script therefore cannot pass another company's `player_x` to a tool and spend that
company's money. The bound player is used for every command-backed action [CODE
script/api/api_command.cc].

The mode also registers the read model, the command helpers and the schedule and Consist
mutators. The scenario-only test hooks (`book_cash`, `add_cargo`, the maintenance hooks, the
depot test hooks and the signalling test helpers) are absent. The controller does not need them
and must not have them.

## Capability filtering

[UNVERIFIED]

The boolean `is_scenario` argument is too coarse for the controller. The controller needs the
player-scoped read/write API but must not have the debug, GUI, scenario or administrative
functions. The design proposes a third registration mode:

```
enum script_host_t {
    HOST_SCENARIO,   // existing scenario mode
    HOST_CONTROLLER  // player-scoped controller mode
};
```

`register_export_function(vm, script_host_t host)` replaces the boolean. Each `export_*` function
checks the host. The controller mode registers:

- all read-only getters for world, city, factory, halt, line, Consist, player, tiles, descriptors
  and schedules;
- `player_x.self()`;
- the command-backed mutators in `command_x`, `depot_x`, `line_x`, `player_x` and `convoy_x` that
  the Action Functions use;
- the new planning, site-finding and bounding-box functions.

The controller mode does not register:

- `debug.pause`, `debug.is_paused` and `debug.set_pause_on_error`;
- the GUI functions that open windows, and the message-adding functions (`add_message`,
  `add_message_at`, `add_ai_message_at`);
- `world.create_player`, `world.remove_player` and the player-creation commands;
- scenario rules, scenario persistent state and scenario callbacks;
- the scenario-only test hooks;
- direct world mutators such as `halt_x.add_cargo` and `halt_x.clear_cargo`;
- the `city_x` mutators (`set_name`, `set_citygrowth_enabled`, `change_size`) and the
  `factory_x.set_name` mutator;
- the `settings_x` mutators;
- `player_x.book_cash` and the finance test getters.

`player_x.set_allow_access_to` is excluded because `tool_access_t::init` changes the player encoded
in `default_param` and ignores the acting player [CODE]. The controller must not expose a command
whose target is not checked against the bound player. The other command helpers either check the
target owner through `player_t::check_owner` or act on the bound player.

The engine's fixed allowlist is the second line of defence in the first release; the future Deputy
Manager adds the Controller Scope. The registration filter prevents a controller script from
reaching a function that is not part of the controller API; the allowlist prevents an allowed
function from using a forbidden tool or target. The authority model is in
[authority](authority.md).

`command_x` can construct any general tool id, so the registration filter alone does not bound the
tool surface. The engine's tool allowlist in `bot_session_t::authorise` rejects a tool id that the
controller API does not include. In the future Deputy Manager, the Controller Scope check also
rejects a category that the human did not grant.

## Query Functions

[UNVERIFIED]

A Query Function is a Squirrel function in `simutrans/script/bot/query.nut` that returns a plain
table. It reads live world state through the existing API and builds a snapshot. It does not
mutate state, open a window or consume `simrand`.

Proposed first Query Functions:

| Function | Data |
| --- | --- |
| `company_overview()` | Cash, assets, debt, credit limits, monthly and yearly history, contract counts |
| `line_summaries()` | Id, name, way type, revenue, cost, profit, capacity, load, service frequency, Consist count |
| `line_detail(line_id)` | Schedule entries, stops, Consists, per-stop waiting cargo and halt statistics |
| `stop_summaries()` | Id, name, position, owner, waiting cargo, line membership, halt statistics |
| `convoy_summaries()` | Id, name, line, state, position, vehicle snapshot, condition, maintenance and replacement state |
| `depot_summaries()` | Id, position, way type, Consist list, loose vehicle stock |
| `world_overview()` | Date, map size, season, city and industry counts, player list |
| `city_summaries(bbox, min_population)` | Id, name, position, population, growth, attractions, industries |
| `industry_summaries(bbox, goods)` | Id, position, production, consumption, storage, connected halts |
| `terrain_grid(bbox, step)` | Coarse tile grid: ground type, height, water, city, industry, way and stop presence |
| `infrastructure_summary(bbox)` | Degraded ways, last renewal, replacement way and estimated renewal cost |
| `connectivity(a, b, waytype)` | Whether a route exists, its length, travel time and capacity |

The entity identity scheme is:

- players: `player_nr`;
- lines: `linehandle_t` id;
- Consists: `convoihandle_t` id;
- halts: `halthandle_t` id;
- cities, factories and tiles: coordinates in the map's original rotation, because the API
  transforms coordinates through `coordinate_transform_t` [CODE].

The functions return whole credits for money unless the field name ends in `_hundredths`.
Distances are kilometres or tiles as named. Times are game ticks or a game date as named.
Coordinates are `{x, y, z}` tables. This avoids the mixed units that the raw API exposes.

The existing `convoy_x.get_vehicle_snapshot()` is the model for a value-object snapshot: it
returns one table per vehicle and does not expose a `vehicle_t` pointer
[CODE].

## Action Functions

[UNVERIFIED]

An Action Function is a Squirrel function in `simutrans/script/bot/action.nut` that calls one or
more command helpers. It returns a table with `ok`, `error`, `cost` and `parts`.

The existing command helpers cover most maintenance actions:

| Intent | Helper |
| --- | --- |
| Build a way segment | `command_x.build_way(player, start, end, way_desc, straight, keep_city_roads)` |
| Build a road | `command_x.build_road(...)` |
| Build a bridge | `command_x.build_bridge(player, start, end, bridge_desc)` |
| Build a station | `command_x.build_station(player, pos, building_desc, rotation)` |
| Build a depot | `command_x.build_depot(player, pos, building_desc)` |
| Build a signal or sign | `command_x.build_sign_at(player, pos, sign_desc)` |
| Build a signalbox | `command_x.build_signalbox(player, pos, building_desc, rotation)` |
| Terraform | `command_x.set_slope`, `command_x.restore_slope`, `command_x.grid_raise`, `command_x.grid_lower` |
| Create a line | `player_x.create_line(waytype)` |
| Change a schedule | `line_x.change_schedule(schedule)` or `convoy_x.change_schedule(schedule)` |
| Delete a line | `line_x.destroy()` |
| Append a vehicle to a depot Consist | `depot_x.append_vehicle(player, consist, vehicle_desc)` |
| Start a depot Consist | `depot_x.start_convoy(consist)` |
| Withdraw a Consist | `convoy_x.toggle_withdraw()` |

The missing helpers are the subject of the next section. The existing helpers already use the
tool path, and the tool path already suspends and resumes the VM [CODE].

### Composite actions

A composite Action Function issues several tools in sequence. Each tool call suspends the VM until
the game returns its result. The function records each result in `parts` and stops on the first
failure unless the caller asked it to continue. The function does not roll back; the LLM receives
the partial result and decides what to do.

Two composite actions are central:

- `build_infrastructure`: decompose a planned route into plain-way, bridge and tunnel segments,
  build each segment with the matching tool, then build the stops, depots and signals. A planned
  route from `way_builder_t` is a polyline; `tool_build_way_t` recomputes its own route and does
  not accept a polyline [CODE]. The decomposition must therefore be explicit.
- `create_service`: create the line, set the schedule, buy and assemble the vehicles, assign them
  to the line and start them. The existing helpers cover each step; the composite function orders
  them and reports partial success.

## Planning and action bindings

The API gaps that the controller must close are route planning, site finding, tunnel building,
depot disposal, Consist actions, bounding-box queries and connectivity. Their bindings, RNG rules,
performance budgets and tests are in [planning](planning.md).

Finance actions and the instrument read model are a separate gap: the engine already implements
them as `TOOL_CHANGE_PLAYER` commands, but the Squirrel API exposes no mutators. Their bindings and
tests are in [finance](finance.md).

## Code size

[UNVERIFIED] The host-mode refactor, Query and Action model and capability filter are about
**1,500 to 2,500 added code lines across 10 to 20 files**, including the Squirrel bindings and the
`.nut` library. That is about the size of the Cost of capital package in code lines, but the VM
result path and the capability filter are subtle and need tests. The planning, finance and depot
bindings are sized in [planning](planning.md) and [finance](finance.md).

## Open questions

- Which Extended fields are missing from the read model? A field-level gap analysis against the
  GUI windows is still needed. The existing inventory is in
  [scripting-and-tests](../scripting-and-tests.md).
- Should the controller host mode be a third `script_host_t` value, as proposed, or a separate
  registration function? The enum keeps the capability decisions in one place.
- Should Query Functions return flat tables, as proposed, or typed value objects? Flat tables are
  cheaper to serialise and do not expose engine pointers.
- Should the controller VM use the existing `suspended_scripts_t` registry for tool results, or a
  separate result registry keyed by the Controller Session? The existing registry is keyed by a
  unique id and already carries the result to the originating VM; a separate registry would make
  session cancellation simpler.
