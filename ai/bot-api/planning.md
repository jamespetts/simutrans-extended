---
status: draft
verified: ex-15 @ 6ca2532a46; preliminary design 2026-12-09
---
# Controller planning and action bindings

**Covers:** `script/api/api_pathfinding.cc`, `bauer/wegbauer.{h,cc}`,
`finder/placefinder.{h,cc}`, `simtool.cc` (`tool_build_tunnel_t`,
`tool_change_depot_t`), `script/api/api_map_objects.cc`, `script/api/api_convoy.cc`,
`script/api/api_obj_desc.cc`, `dataobj/route.*`.

Read when adding route planning, site finding, tunnel building, depot disposal, Consist actions,
bounding-box queries or connectivity to the Squirrel API. The VM host and the Query and Action
Function model are in [squirrel-reuse](squirrel-reuse.md); the runtime is in [runtime](runtime.md).

Code claims are `[CODE ex-15 @ 6ca2532a46]` unless tagged otherwise. Design proposals are
`[UNVERIFIED]` and are not implemented.

## Route planning

`way_planner_x` already attaches a `way_builder_t` to a Squirrel instance and exposes
`set_build_types` and `is_allowed_step` [CODE]. Add bindings for the existing methods:

- `calc_route(start, end)` and `calc_route(start_list, end_list)`;
- `get_route()`, returning an array of `{x, y, z}` coordinates;
- `calc_costs()`, returning the way, bridge, tunnel and total cost breakdown;
- `set_maximum(n)`;
- `init_builder(bautyp, way_desc, tunnel_desc, bridge_desc)` with the descriptor objects.

`way_builder_t::calc_route` is a planning query; it does not build. `way_builder_t::build` mutates
the world and remains unavailable to the controller. The controller builds through
`command_x` [CODE].

## Site finding

`finder/placefinder.h` defines `placefinder_t::find_place(start, b, h, climate_bits,
allowed_regions, bool *r)`. It is engine code and is not exposed to Squirrel [CODE]. Add a
`site_finder` class that combines `placefinder_t` with the building constraints the controller
needs:

- station, depot, harbour and airport site search;
- a required way type and building descriptor;
- a rotation or a set of rotations;
- a maximum distance from a target;
- a land-use and cost report.

The AI helpers `ai_t::find_place`, `find_shore`, `find_harbour`,
`ai_passenger_t::find_place_for_hub` and `ai_goods_t::suche_platz1_platz2` belong to the in-engine
AI player system and are removed with it. The new `site_finder` reuses `placefinder_t` and the
engine's building checks; it does not copy the AI decision logic [CODE].

## Tunnel building

`command_x` has no tunnel builder. `tool_build_tunnel_t` exists and uses a two-click route
[CODE]. Add `command_x.build_tunnel(player, start, end, tunnel_desc, way_desc)` that follows the
same path as `build_bridge`. The controller needs it for a route that contains a tunnel segment.

## Depot disposal and fleet actions

`depot_x` exposes `append_vehicle` and `start_convoy` [CODE]. The depot tool supports selling a
Consist (`'v'`), mothballing a loose vehicle (`'m'`), selling a loose vehicle (`'s'`), removing a
loose vehicle (`'r'`), removing all loose vehicles to the end (`'R'`) and copying a Consist (`'c'`)
[CODE]. Add typed helpers for the actions the controller needs:

- `depot_x.sell_consist(consist)`;
- `depot_x.sell_vehicle(index)`;
- `depot_x.mothball_vehicle(index, bool)`;
- `depot_x.remove_vehicle(index)`;
- `depot_x.copy_consist(consist)`.

### Infrastructure renewal

Ways degrade with wear and are renewed automatically by `weg_t::renew()` when the owner can pay; a
degraded way loses speed and capacity [CODE]. The AI needs to see this coming. Add read getters to
`way_x` for `is_degraded()`, `get_creation_month_year()`, `get_last_renewal_monty_year()` and
`get_replacement_way()`, and an `infrastructure_summary(bbox)` Query Function that lists degraded
or near-degraded ways, their replacement way and the estimated renewal cost. The controller does
not need a renewal mutator: the engine renews the way, and the AI's decision is to keep enough cash
or replace the way deliberately.

## Headquarters

`TOOL_HEADQUARTER | GENERAL_TOOL` builds or upgrades a headquarters and is a general tool that
`command_x` can construct [CODE]. Add a typed `command_x.build_headquarter(player, pos)` helper and
include it in the controller allowlist under `allow_build_stop` or `allow_company_admin`. The ex-15
Depot Allowance depends on the headquarters level, so an AI Company needs this action to own more
than the base depot allowance ([headquarters depot allowance](../ex-15/headquarters-depot-allowance.md)).

## Consist actions

`convoy_x` exposes `change_schedule` and `toggle_withdraw` [CODE]. Add the actions that the
controller needs for maintenance and replacement:

- `convoy_x.reverse()`;
- `convoy_x.send_to_depot()`;
- `convoy_x.start_replacement(vehicle_desc, replace_at, autostart)` as a production helper, not
  only the `_for_testing` hook;
- `convoy_x.set_line(line)` already exists; verify that it covers the controller's line-assignment
  intent.

The `_for_testing` hooks remain scenario-only. The production helpers call the same
`convoi_t::call_convoi_tool` commands as the GUI.

## Bounding-box queries

A Query Function that loops over every tile in Squirrel is too slow and consumes too many opcodes.
Add C++ helpers that loop a bounding box and return compact arrays:

- `terrain_grid(bbox, step)`: ground type, height, water, city, industry, way and stop presence;
- `objects_in(bbox, kind)`: cities, factories, halts, depots or signals in the box;
- `halts_near(pos, radius)`, `cities_near(pos, radius)`, `factories_near(pos, radius)`.

These helpers read the world on the main thread and return plain tables. They do not consume
`simrand`.

## Vehicle catalogue

`vehicle_builder_t::vehicle_search` consumes `simrand` [CODE]. The controller must not call it in a
Query Function. `api_obj_desc.cc` already exposes
`vehicle_desc_x.get_available_vehicles(waytype)`, which returns the descriptor catalogue [CODE].
Use the catalogue and filter it in Squirrel; do not call `vehicle_search`.

## Connectivity

`route_t::calc_route` and the halt route search are engine code. Add a
`connectivity(a, b, waytype)` Query Function that checks whether a route exists and returns its
length, travel time and capacity. The AI helper `ai_t::is_connected` belongs to the removed AI
system; the new function uses `route_t` and `haltestelle_t::find_route` directly.

## RNG neutrality

[UNVERIFIED]

Query Functions must leave the synced random state unchanged. The synced random state is the state
of `simrand`, the deterministic random number generator used in network games; the rules are in
[sync-and-determinism](../sync-and-determinism.md). The known consumers in the planning path are:

- `way_builder_t::is_allowed_step` calls `simrand` for the water value of
  `way_builder_t::bautyp_t` [CODE]. Road, rail, tram, monorail, maglev and air planning do not call
  it.
- `vehicle_builder_t::vehicle_search` calls `simrand` [CODE]. `get_available_vehicles` does not.

The controller registers only road, rail, tram, monorail, maglev and air planning in Query
Functions for the first milestone. Water route planning is disabled: the water value of
`way_builder_t::bautyp_t` consumes `simrand`, and a client-side plan would consume the client's
synced random state. The test suite adds a scenario-only RNG probe or a deterministic outcome
comparison that runs a Query Function and then checks that the next `simrand` value is unchanged.

## Performance

[UNVERIFIED]

- `sq_call_restricted` and `sq_resumevm` bound Squirrel opcodes, not C++ time. A C++ planner or
  bounding-box query needs its own wall-clock and state-count budget.
- `way_builder_t` has a bounded search (`set_maximum`, `route_t::MAX_STEP`), but repeated plans can
  still take seconds on a large map. The controller caches plans for the duration of a planning
  session and runs them at month boundaries or while paused.
- Query Functions return paginated results. The adapter requests a page size and a cursor; the
  game does not build a 100,000-row table in one call.
- The [Audit Log](../bot-api.md#terms) records opcode count, duration and result size. The
  performance suite in [performance](../performance.md) provides the baseline for the client
  frame time.

## Testing

[UNVERIFIED]

- **Squirrel unit cases**: each Query Function returns the expected fields for a known fixture;
  each Action Function returns success or the expected error for a valid and an invalid argument.
- **Two-process command test**: a client-side controller VM issues a tool, the server executes it,
  the client VM resumes with the result, and a second client receives the same world change. This
  covers the `NWC_TOOL` callback path that the current suite has not exercised across processes
  [CODE].
- **RNG test**: a Query Function leaves the synced random state unchanged.
- **JSON round-trip test**: every Query Function result passes through the bridge and back without
  loss of integer precision or string content.
- **Adversarial input test**: malformed JSON, unknown tool, wrong argument type, out-of-range
  coordinate, invalid handle id and oversized result.
- **Performance test**: a representative query and a route plan on the gargantuan save fixture
  ([performance](../performance.md)) stay within the client pacing budget.

## Code size

[UNVERIFIED] The planning bindings are the largest C++ addition: about **2,000 to 4,000 added code
lines across 10 to 20 files**, including route planning, site finding, tunnel, depot and Consist
helpers, and bounding-box queries. The line count is about the size of Road vehicle operations
(+3,333 code lines, 46 files) and smaller than the Fuel and movement physics core (+5,447 code
lines, 34 files), but the route planner and site finder carry more risk per line because they are
engine algorithms rather than UI wiring.

## Open questions

- Should `way_planner_x` expose the planner as an object with `calc_route` methods, or should the
  controller call a single `plan_route` function? The design recommends methods on the existing
  object, because the object already owns the builder state.
- Should the controller plan water routes at all in the first milestone? The water value of
  `way_builder_t::bautyp_t` consumes `simrand`; a read-only plan must not.
- Should the controller build a planned route by decomposing it into existing tools, or should a
  new composite `build_route` command be added? The former preserves the network protocol; the
  latter is simpler but changes the command surface and needs a savegame/network review.
- How should a partially built composite action be represented? The design recommends a `parts`
  array with per-tool results and booked costs.
- Should the controller use `depot_x` helpers or a new typed depot action API? The design
  recommends extending `depot_x`, because it already owns the depot tool parameter encoding.
- Which Extended fields are missing from the read model? A field-level gap analysis against the
  GUI windows is still needed. The existing inventory is in
  [scripting-and-tests](../scripting-and-tests.md).
