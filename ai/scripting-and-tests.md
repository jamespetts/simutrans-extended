---
status: draft
verified: ex-15 @ d921be1fa0 (2026-11-24, maintenance-test API, test hook and overhaul case); maintenance cash rounding tolerance and split/cross-convoy cases @ efe5757b13 (2026-11-25); maintenance-due and simplified-maintenance scenario hooks plus mirror case @ 427ce77f8d (2026-11-28); ex-15 @ 97029f453 (2026-11-14, scripting remainder); ex-15 @ 0692167b6 (2026-11-15, signalling API additions in the inventory); ex-15 @ bf157b7a7, pick-up goods API (2026-11-17, scenario cargo API and snapshot fields); ex-15 @ dafe7031e, test tooling (2026-11-18, suite options and timings); test-harness facts as cited; suite count 81/81 (2026-11-14), 82/82 (2026-11-24), 83/83 and 84/84 (2026-11-27), 86/86 (2026-12-01); ex-15 @ a201bf056d, crossroads road case (2026-11-23); ex-15 @ f41b00399f (2026-11-25, trigger-wait road case); maintenance-withdraw case @ c0fe14eb93 (2026-11-25); ex-15 @ 4d9aeccb6e, service-frequency and trigger-timeout cases (2026-11-27); player finance history and halt statistics APIs (2026-11-27); building staff cost test (2026-11-29); replenishment runtime fixture and commit guard (2026-11-29); ATV_FUEL_COST and get_fuel_costs (2026-11-30); ATV_FUEL_DUTY and get_fuel_duty (2026-12-03); depot-order stop-table test, mothball assembly case and schedule/convoy capability API (2026-12-01); maintenance-withdraw, fleet-target and mirror runtime cases re-verified (2026-12-01); manual-withdraw case, raised-target re-dispatch and is_no_load / set_withdrawal_pending_for_testing (2026-12-01); replace and withdraw-clean cases with the replacement test hooks (2026-12-01); terminal-choose-sign road case and road stop stand allocation (2026-12-01); through-choose-sign road case (2026-12-02); per-mode replenishment test hook (2026-12-02); equity finance API and initial-state case (2026-12-02); conditional depot replenishment acceptance in the schedule guard test (2026-12-02; suite 87/87); road stop-wait and reverse-stop-wait cases (2026-12-07); depot-alert assertions in the maintenance-overhaul and manual-withdraw cases @ e3990e001d (2026-12-08, maintenance group 13/13 on Optimised debug x64 with pak128.Britain-Ex); in-engine AI replacement direction (2026-12-08); automated-test auto-quit and depot headquarters setup (2026-12-09); industry density contribution case and suite 88/88 (2026-12-09); simplified-maintenance replenishment runtime case and schedule test, suite 89/89 (2026-12-13); descriptor-name regression case and suite 90/90 @ d4be6374b3 (2026-12-13); replacement recipe round-trip and non-leading type main-suite cases, suite 92/92, and the replace and replace-sale runtime cases (2026-12-13); consist-order Replace Flag, `fresh-preference` rotation case and suite 93/93 (2026-12-13); rotation reload case (2026-12-14); per-Traction-Type replenishment API (`building_desc_x.replenish_types`, `vehicle_desc_x.get_traction_types`, `halt_x.can_replenish_for`) (2026-12-14); depot-order-recipient case (2026-12-19); coupling and crew test, crew and salary API and scenario hooks (2026-12-20); ex-15 @ 8afa7660f8 (2026-12-21, Squirrel ASan+UBSan job schedule); ex-15 @ fa01b666f3 (2026-12-21, headless suite completion and scenario host read path); ex-15 @ 8c4b31b656 (2026-12-21, raw-revenue fare test hook)
---
# Scripting & tests

**Covers:** script/ (Squirrel virtual machine (VM) host and application programming interface
(API)), squirrel/ (vendored language source), tests/ (all_tests.nut, test_*.nut,
test_helpers.nut, scenario.nut, empty-16x16.sve), scripting-and-tests/ (per-feature test docs),
gui/scenario_frame/scenario_info (→ [gui](gui.md)).

## Overview

- `script_vm_t` owns a Squirrel VM and a Squirrel thread used for queued calls.
  `script_loader_t::start_vm` loads `simutrans/script/script_base.nut`, loads a host-specific base
  file, then calls
  `register_export_function(vm, is_scenario)` to register the C++ API.
- Two host modes exist in the current API registration: scenario (`is_scenario = true`,
  `scenario_base.nut`, hosted by `scenario_t`) and player-scoped (`is_scenario = false`,
  `ai_base.nut`, written for an AI player). The in-engine AI player classes are retained as
  save-compatible shells; their planners are replaced by the external controller. The
  player-scoped VM is retained as the controller VM for the external MCP/LLM interface; the
  planned controller registration adds a capability filter
  ([bot-api/squirrel-reuse](bot-api/squirrel-reuse.md)). Only the scenario host is wired today:
  `scenario_t::load_script` starts the VM, `scenario_t::step`/`new_month`/`new_year` queue calls,
  `dynamic_string` serves results to clients, and `nwc_scenario_t` carries scenario
  requests/results over the network.
- No caller starts the player-scoped VM today: `simutrans/script/ai_base.nut` defines `start`,
  `step`, `resume_game`, `new_month` and `new_year`, and `register_export_function(vm, false)`
  registers `player.self()`, but no code calls `start_vm("ai_base.nut", ..., false)`. The planned
  controller runtime is its first caller, so the mode has no runtime coverage until the
  controller tests exercise it.
- `script/export_objs.cc` registers the modules: city, control, convoy, factory, goods
  descriptors, GUI, halt, line, map objects, player, schedule, settings, simple values, string
  methods, tiles, world, pathfinding and commands.
- `script/api/api_command.cc` provides `call_tool_init` and `call_tool_work`. `call_tool_init`
  creates a `tool_t`, sets `WFL_SCRIPT`, and routes it through `karte_t::set_tool_api`;
  `call_tool_work` initialises the tool and calls `karte_t::call_work_api` for the work phase.

## Status

- Scripting is compiled into the game on all three build routes: the MSVC project, the Makefile and
  the CMake source list.
- The scenario host executes read-only queries and tool calls. A suspended tool call is resumed
  with its result by `nwc_tool_t::do_command` as described below.
- The active Squirrel suite completes on the Windows `Debug|x64` build and on the headless
  (`COLOUR_DEPTH=0`, `BACKEND=posix`) build with `pak128.Britain-Ex`, including the schedule,
  consist-order, convoy-observation, maintenance-read-model, player-finance-history and
  signalling API tests.
  [EXECUTION-VERIFIED:2026-11-14, 81 of 81 tests; 2026-11-24, 82 of 82 tests; 2026-11-27, 83 of
  83 tests then 84 of 84 tests; 2026-11-29, 84 of 84 after the building and vehicle staff changes,
  then 85 of 85 after the replenishment commit guard; 2026-12-01, 86 of 86 after the depot-order
  stop-table test; 2026-12-21, 93 of 93 tests on the Windows `Debug|x64` build and on the headless
  build; all run with `-nomidi`].
- The API was ported from Standard. Extended schedule entries and complete consist orders are
  script-accessible, but other Extended fields remain incomplete, including parts of the
  line/convoy/replacement read model. Use the exported declarations in `script/api/` as the
  authority for what each object exposes.
- The convoy maintenance read model is script-accessible:
  `convoy_x.get_vehicle_snapshot()` includes `km_since_last_maintenance`,
  `km_since_last_overhaul`, `km_since_last_replenish`, `availability`,
  `overhaul_count`, `overhaul_cost` (the amount an overhaul or automatic upgrade
  would book), `do_not_overhaul`, `do_not_auto_upgrade`, `mothballed`,
  `maintenance_needed` and `overhaul_needed`;
  `convoy_x.get_service_wait_ticks()` returns the remaining
  maintenance, overhaul or replenishment wait and -1 in other states.
  `convoy_x.is_no_load()` reports `convoi_t::no_load`, the flag that a
  withdrawal sets and that `convoi_t::start()` clears.
  `convoy_x.set_withdrawal_pending_for_testing(pending)` is a scenario-only hook
  that sets `convoi_t::withdrawal_pending` and `convoi_t::no_load`, the two flags
  that `simline_t::withdraw_one_convoy()` writes for a target-driven Withdrawal.
  It refuses in the same network circumstances as the distance hook.
  `convoy_x.set_maintenance_distances_for_testing(index, km_maintenance, km_overhaul)`
  is a scenario-only test hook. It sets the same distance counters that normal
  gameplay advances in `vehicle_t::step_km()`, so a test can make a vehicle due
  for maintenance or an overhaul without travelling the pakset distance. The
  call refuses an invalid vehicle index. In a network game it refuses on a
  client and on a server while any client is connected, because the change
  would not travel as a network command.
  `vehicle_desc_x.get_starting_availability()` and
  `vehicle_desc_x.get_minimum_availability()` expose the descriptor availability bounds.
  `convoy_x.set_maintenance_due_for_testing(index, urgent)` is a scenario-only
  hook that makes routine maintenance due now. It uses the descriptor's
  kilometre interval when it has one and the saved `last_maintenance_month`
  otherwise; `urgent` selects the overdue threshold. It refuses in the same
  network circumstances as the distance hook.
  `convoy_x.set_min_range_for_testing(range_km)` sets the cached full range that
  the schedule commit guard reads, and
  `convoy_x.set_replenishment_distance_for_testing(index, km)` sets one vehicle's
  distance since the last replenishment for every consumable traction mode with a
  range limit, the counters that normal gameplay advances in `vehicle_t::step_km()`.
  Both are scenario-only and refuse in the
  same network circumstances. `convoy_x.get_total_raw_revenue_for_testing()` returns the sum
  of the Convoy's stored `CONVOI_REVENUE` history in Simucents before display rounding, for
  fare assertions whose positive fare rounds to zero in `convoy_x.get_revenue()`.
  `convoy_x.get_staff_count(staff_type)`, `get_consist_staff_count(staff_type)`,
  `get_vehicle_staff_count(index, staff_type)` and `get_salaries(percentage)`
  expose the crew counts and monthly salaries; `vehicle_desc_x` exposes
  `get_drivers`, `get_staff_hundredths`, `get_consist_staff`,
  `get_total_consist_staff`, `get_multiple_working_type`, `get_coupling_mask`,
  `can_lead`, `can_follow` and `can_couple`. The scenario-only salary hooks
  `convoy_x.set_state_for_testing(state)`,
  `convoy_x.backdate_salary_point_for_testing(elapsed_ticks)` and
  `convoy_x.book_salaries_for_testing()`, and the scenario-only
  `player_x.get_vehicle_staff_cost_for_testing()`, support the coupling and crew
  test; the salary hooks refuse in the same network circumstances as the other
  mutating test hooks. The scenario-only global
  `set_simplified_maintenance_for_testing(value)` toggles
  `settings_t::simplified_maintenance`; pre-15 saves load with that setting
  forced true. The mode suppresses every `convoi_t::is_maintenance_needed()`
  result and treats every halt as a replenishment point, so a case that
  exercises the conditional-depot decision must turn it off. The
  `replenishment-cases/simplified` case turns it on to check halt
  replenishment without a depot.
  The pending-runtime `maintenance-dwell` case uses these fields. It sets the `reverse`
  field of its depot schedule entry to 1; without that value the case's convoy passed the
  depot tile and looped between the stop and the depot instead of entering it. The
  road vehicles available at the fixture's date all report 100% starting and minimum
  availability, so a routine maintenance visit there has a zero wait; the case detects the
  visit from the reset of `km_since_last_maintenance` at the depot tile and reserves its
  dwell assertions for a vehicle that reports lower availability. The
  `maintenance-dwell-rail` case uses the powered non-electric locomotive whose descriptor
  reports 65% starting and 40% minimum availability, followed by a low-availability
  carriage; the convoy also contains the tender that `vehicle_builder_t::build()` adds for
  that locomotive. Its visit produced a 23,555-tick wait, which fell to 55 ticks over 236
  observation steps before the convoy left, and all three vehicles reported zero km since
  the last maintenance [EXECUTION-VERIFIED:2026-11-24]. The `maintenance-overhaul` case uses
  the same rail fixture and the test hook: it sets the locomotive's distance since the last
  overhaul above the descriptor's overhaul interval, so the depot visit books an overhaul.
  It asserts the incremented overhaul count, the zero odometer, the reset to the
  descriptor's starting availability and a cash fall of the vehicle's `overhaul_cost`
  within a bound that allows the per-kilometre running costs booked on the final approach
  and the one-currency-unit rounding of the script cash interface. The case reports its
  result when the overhaul state is entered and does not wait for the
  overhaul duration [EXECUTION-VERIFIED:2026-11-24]. The case also asserts the
  overhaul alert: the runner requires a logged `message_t::add_msg()` line
  containing `overhauled at <depot>, costing `, where `<depot>` is the fixture
  depot identity that `maintenance-harness.nut` prints during setup, and requires
  that no logged message reports a Consist entering a depot. The alert read
  `Consist (1) GWR railmotor 0-4-0T has had one vehicle overhauled at land stop 1
  Depot, costing 333.96¢.` and the case's independent cash measure of the same
  visit was 33,396 Simucents, which is the amount that the message states
  [EXECUTION-VERIFIED:2026-12-08, Optimised debug x64,
  pak128.Britain-Ex]. The `depot-order` case
  authors a three-slot Depot Consist Order, observes the original Convoy
  decompose to its Lead Vehicle, and asserts that Depot Assembly re-forms the
  three-vehicle Consist in the order's vehicle order before the Convoy leaves.
  The `depot-order-exclude` case names only the first two vehicles and leaves
  an overhauled third vehicle in the Depot Vehicle Pool while the original
  Convoy departs [EXECUTION-VERIFIED:2026-11-25]. The `depot-order-mothball`
  case adds a loose spare vehicle to the Depot Vehicle Pool, mothballs it, and
  authors an order that needs it. When the Lead Vehicle's depot job is complete,
  the case asserts that the original Convoy still has only its Lead Vehicle; it
  then releases the spare and asserts that Depot Assembly forms the ordered
  Consist. The case fails if the assembly selects the mothballed vehicle
  [EXECUTION-VERIFIED:2026-12-01, with and without the mothball filter]. The
  `depot-order-recipient` case gives the depot order a named line as the
  recipient of its released vehicles. It asserts that the original Convoy stays
  in the depot with its Lead Vehicle and that the recipient-reserved vehicles
  remain in the Depot Vehicle Pool [EXECUTION-VERIFIED:2026-12-19]. The
  `fleet-target` case uses the road fixture, because two Convoys on the rail
  fixture's single track wait for each other and the Convoy that the target
  withdraws cannot reach the depot. It raises a line's
  [Target Fleet Size](ex-15/depot-consist-formation.md#terms) from 0 to 1 and 2,
  asserts that the lowest-id [Held Convoy](ex-15/depot-consist-formation.md#terms)
  is dispatched each time, lowers the target to 1 and asserts that one
  [Deployed Convoy](ex-15/depot-consist-formation.md#terms) is withdrawn to the depot and held,
  then raises the target to 2 again and asserts that every Convoy that the lower
  target held leaves `INITIAL` and clears the no-load flag that the withdrawal set.
  Before the second raise the case calls
  `convoy_x.set_withdrawal_pending_for_testing(true)` on each held Convoy: the
  fixture's depot visits are long and can overlap, so the target comparison can
  release the Convoy that the target withdrew before the case observes it. The
  hook writes the same two flags that `simline_t::withdraw_one_convoy()` writes,
  and the raised-target dispatch must clear both.
  A Convoy that the target withdrew becomes a Held Convoy when its depot visit
  ends. The case waits up to
  `SERVICE_STEP_LIMIT` (20,000 calls of `is_scenario_completed()`) for that visit, because
  `depot_t::convoi_arrived()` sets each vehicle's depot job duration to the longer of its
  maintenance or overhaul duration and `vehicle_t::get_replenishment_duration()`
  [EXECUTION-VERIFIED:2026-12-01, including the raised-target re-dispatch]. The
  `manual-withdraw` case runs one Convoy under a target of 2, so the target
  comparison in `depot_t::should_hold_convoy()` alone would release the Convoy
  after its depot visit. It withdraws the running Convoy with
  `convoy_x.toggle_withdraw()`, asserts that the Convoy is held in `INITIAL` and
  stays in the depot's convoy list, then starts it from the depot and asserts that
  the start clears `convoi_t::withdraw` and `convoi_t::no_load`
  [EXECUTION-VERIFIED:2026-12-01]. The case also asserts the withdrawal alert: the
  runner requires a logged `message_t::add_msg()` line containing `withdrawn from
  service at <depot>.` for the fixture depot identity, and no logged message
  reporting a Consist entering a depot. The run logs one such alert, for the hold
  that ends the depot visit. The state test in `depot_t::hold_convoy()` that keeps
  one withdrawal to one message has no case coverage, because no case holds an
  already-held Consist a second time [EXECUTION-VERIFIED:2026-12-08]. The
  `maintenance-withdraw` case withdraws a Convoy while it is in the maintenance
  queue and asserts that the Convoy is held in `INITIAL` and stays in the depot's
  convoy list after the depot visit ends; its wait uses the same limit for the
  same reason [EXECUTION-VERIFIED:2026-12-01]. The `replace` case starts the road
  Convoy, builds an immediate replacement with
  `convoy_x.start_replacement_for_testing(desc, 0, true)`, sends the Consist
  to the depot and asserts that the replacement recipe is consumed, the replaced
  Consist leaves `INITIAL` and resumes service, and, when the pakset offers a
  second suitable road vehicle, the leading vehicle uses the requested
  descriptor. The hook builds the recipe and sends it through the same
  `replace_data_t::sprintf_replace()` and `convoi_t::call_convoi_tool('R')` path
  as the replacement window, so the case covers the replacement timing encoding
  as well as the depot replacement [EXECUTION-VERIFIED:2026-12-01]. The
  pending-runtime `replace-sale` case applies the sale disposal through the same
  hook and asserts the parsed disposal before the depot visit; the `replace`
  case keeps the scrap disposal. The main suite has two synchronous replacement
  cases that do not need a simulation step:
  `test_convoy_replacement_recipe_fields` calls
  `convoy_x.replacement_recipe_round_trip_for_testing(disposal, second_hand,
  receiving_depot, replace_at)` and checks retain, sale and scrap, the
  second-hand flag, the receiving depot and the timing;
  `test_convoy_type_replacement_recipe` calls
  `convoy_x.get_type_replacement_for_testing(source, target)` and
  `convoy_x.get_type_removal_for_testing(source)` on a two-vehicle rail Consist
  and checks that a non-leading coach type is replaced while the locomotive
  stays, and that a removal keeps the locomotive. The
  `withdraw-clean` case repeats the manual withdrawal on the road fixture with
  simplified maintenance and cleared maintenance distances
  [EXECUTION-VERIFIED:2026-12-01]. The `mirror` case uses a
  Mirrored Schedule (defined in [depot-maintenance](ex-15/depot-maintenance.md#terms))
  with a depot entry that carries `schedule_entry_t::conditional_skip` at the
  first entry, followed by four ordinary stops. The
  fixture switches the Convoy's cached full range off with
  `convoy_x.set_min_range_for_testing(0)` before the schedule commit so that
  the case covers the conditional depot skip decision rather than range
  selection. The depot entry carries `conditional_skip`; no stop has a
  replenishment facility.
  The case then injects passengers at the far turning point so the convoy calls
  at the ordinary stops, makes maintenance due at the first return-leg stop after
  the turning-point decision, and asserts that the convoy visits the conditional
  depot after `convoi_t::turn_at_skipped_depot()` turns the convoy early at the
  last halt. It passes with the early-turn reset and fails without it
  [EXECUTION-VERIFIED:2026-12-01].
- The schedule and convoy read model exposes `schedule_x.has_consist_orders()`,
  `schedule_x.carries_category(catg)`, `schedule_x.min_class_carried(catg)`,
  `convoy_x.carries_category(catg)` and `convoy_x.carries_class(catg, class)`. The
  scenario-only depot hooks `add_mothballed_vehicle_for_testing`, `get_vehicle_count`,
  `is_vehicle_mothballed` and `set_vehicle_mothballed_for_testing`, together with
  `convoy_x.is_depot_job_complete_for_testing(index)`, support the `depot-order-mothball`
  case. The replacement case uses the scenario-only hooks
  `convoy_x.start_replacement_for_testing(desc, replace_at, autostart)`,
  `convoy_x.start_replacement_full_for_testing(desc, replace_at, autostart, disposal,
  second_hand, receiving_depot)`, `convoy_x.has_replacement_for_testing()`,
  `convoy_x.front_is_desc_for_testing(desc)`, `convoy_x.send_to_depot_for_testing()` and the
  parsed-recipe getters `get_replace_disposal_for_testing()`,
  `get_replace_second_hand_for_testing()`, `get_replace_receiving_depot_for_testing()` and
  `get_replace_at_for_testing()`. The synchronous main-suite cases use
  `convoy_x.replacement_recipe_round_trip_for_testing()`,
  `convoy_x.get_type_replacement_for_testing(source, target)` and
  `convoy_x.get_type_removal_for_testing(source)`. The main-suite `test_schedule_depot_order_not_stop_order` case authors a stop order
  and a depot order together and asserts that the depot order contributes neither its goods
  category nor its lower passenger class to the stop tables. It also asserts that a
  depot-only order leaves `has_consist_orders()` false and that the convoy falls back to
  the passenger vehicles it actually carries.
- The `service-frequency` pending-runtime case runs the maintenance line for two laps, so the
  convoy leaves a stop and then leaves the depot between the laps. It asserts that
  `simline_t::get_service_frequency` reports a positive lap time after the second stop departure,
  which requires the depot departure to preserve the timestamps that
  `convoi_t::get_average_round_trip_time` averages [EXECUTION-VERIFIED:2026-11-27]. Service
  frequency is defined in
  [routing-and-scheduling/schedule-spacing](routing-and-scheduling/schedule-spacing.md#service-frequency-and-statistics).
- The player-scoped host mode has no caller today. It was written for an AI player and has not
  been exercised; the controller runtime is its first user. The current non-scenario registration
  includes debug, GUI and direct-mutator functions that a controller must not have, so the
  controller registration adds a capability filter
  ([bot-api/squirrel-reuse](bot-api/squirrel-reuse.md)). Expect latent assumptions (global
  `welt`, null scenario, GUI calls, `get_my_player` returning null) until the controller tests
  exercise the mode.

## Scripted tool completion

`call_tool_init` and `call_tool_work` assign a unique `tool_t::callback_id` when they suspend the
Squirrel virtual machine and register that virtual machine in `suspended_scripts_t`. `nwc_tool_t`
carries the identifier through construction, copying and packet serialisation. After executing the
tool, `nwc_tool_t::do_command` calls `suspended_scripts_t::tell_return_value` only on the
originating peer: an init-phase call returns a Boolean and a work-phase call returns its null or
error-string result. An init-phase tool call that reaches `do_command` reports successful execution
rather than exposing `tool_t::init`'s separate has-further-work meaning. Interactive tool-result
handling is suppressed when a script is waiting for the result.

`scenario_t::init` still logs `error [suspended] calling start` when the first scripted tool
suspends normally during `start`; that warning alone does not show that a call failed to resume.
The overall test timeout catches an unresumed call. The scripted NWC_TOOL packet addition has not
had a two-process network execution test.

`set_tool_api` appends a server-local `nwc_tool_t` to the command queue without broadcasting, and
`nwc_tool_t::clone` clears `WFL_SCRIPT` for commands not sent by the server; the path is therefore
not a safe model for multiplayer-synchronised scripted actions. Network mechanics:
[network](network.md); sync rules: [sync-and-determinism](sync-and-determinism.md).

## Read/write split and determinism

- The API contains getters, command-backed mutators and direct mutators. `line_x.change_schedule`
  and `convoy_x.change_schedule` use the existing tool path, including the network packet-size
  check. A direct mutator on a network client changes local state without a network command and
  desynchronises the client. A bot or query VM must register only getters and command-backed
  mutators appropriate to that VM's location.
- `call_tool_init`/`call_tool_work` set `WFL_SCRIPT`; `nwc_tool_t::clone` clears it for commands
  not sent by the server, so client scripts do not bypass the normal player-authentication check.
- `halt_x.add_cargo` and `halt_x.clear_cargo` mutate the saved world directly rather than
  travelling as a network command. They exist for scenario setup, which runs on the server only,
  and both are refused unless the game is offline or is a server with no connected client. A
  direct mutation with a client connected would not be applied by that client and would
  desynchronise; a client that joins later receives the server's complete saved state. The
  injected packet is an ordinary `ware_t` on the halt's waiting list, so the savegame format is
  unchanged.
- RNG: script/query code must not consume `simrand`. `way_builder_t::is_allowed_step` consumes it
  only in the river bautyp; `vehicle_builder_t::vehicle_search` consumes it. Read-only planner
  queries should be audited and tested to leave the RNG seed unchanged.
- `set_tool_api` does not broadcast; do not use it as the action path for a network bot. Actions
  belong on `welt->set_tool()` from a client, or on a server-local command that goes through
  `clone()` and the broadcast path.

### Scenario cargo setup

`halt_x.add_cargo` and `halt_x.clear_cargo` are scenario-authoring calls, not player actions: they
have no cost, ownership check or tool. `add_cargo(goods, amount, destination, next_transfer,
arrival_time[, origin, destination_pos, class])` appends one ordinary cargo packet to the halt's
waiting list and returns `true`; invalid input raises a Squirrel error instead. The optional
arguments after `arrival_time` are, in order, the origin halt (default: this halt), the delivery
position (default: the destination halt's basis position) and the cargo class (default:
0; it must be below `goods_desc_t::get_number_of_classes()`). The packet's fields are:

| argument | `ware_t` field | behaviour |
| --- | --- | --- |
| `goods` | `index`, through the `goods_desc_t` | must be a known goods descriptor |
| `amount` | `menge` | must be a positive 32-bit quantity; repeated calls append separate packets rather than merging |
| `destination` | `ziel` | the ultimate destination halt, which must handle the cargo kind |
| `next_transfer` | `zwischenziel` | the halt at which the packet must leave its next convoy; an unbound halt (for example `halt_x(0)`) means `destination` |
| `arrival_time` | `arrival_time` | stored unchanged; `add_ware_to_halt(ware, true)` does not replace it with the current tick |
| `origin` | `origin` | the halt at which the journey began; an unbound halt means this halt; the fare calculation uses it for the distance from the origin that the recorded leg does not cover |
| `destination_pos` | `zielpos` | normally the consumer industry's position; it must be within the map |
| `class` | `g_class` | zero for goods |

`haltestelle_t::add_cargo` sets `last_transfer` to this halt through `add_ware_to_halt`,
`is_commuting_trip` to false, and leaves `comfort_preference_percentage` at the value that
`ware_t::ware_t(const goods_desc_t*)` gives, which is zero. That is harmless for freight, which does
not use it; a passenger packet created this way does not carry the value that
`karte_t::generate_passengers_and_mail` assigns (between 100 and the configured maximum), and the API
has no argument for it. It also calls `fabrik_t::update_transit(ware, true)`, like the halt save
loader, so a consumer's in-transit statistic includes the packet. The halt's storage capacity is not
checked: an over-capacity packet is accepted and the halt's ordinary overcrowding state follows.

`halt_x.clear_cargo()` removes all waiting and transferring packets at the halt without booking
revenue or a refund. It decrements the consumers' in-transit statistics, clears the halt's
current-wait snapshot (`current_waiting_times`) while leaving the retained `waiting_times` samples
alone, sets `resort_freight_info` and calls `recalc_status()`. It returns `true`.

Both calls change the saved world directly and are refused while a network client is connected, as
described in the read/write split above. The injected packet is ordinary saved halt cargo, so
`add_cargo` adds no savegame field; `clear_cargo` removes saved packets but adds no field either.

## API inventory

- World: time, map size, season, players, attraction/label/convoy lists, monthly and yearly
  statistics (citizens, growth, towns, factories, convoys, city cars, passenger/mail/goods ratios
  and totals). The scenario host can also create and remove players through existing commands.
  The scenario-only `world.quit_game()` sets `env_t::quit_simutrans` for automated test scenarios.
  Industry density is exposed through `get_actual_industry_density`,
  `get_target_industry_density`, `get_industry_density_proportion` and
  `get_industry_density_contribution(desc)`.
- City: name, position, bounds, growth, citizens, buildings, city cars, generated and transported
  passenger/mail, monthly and yearly history.
- Factory: name, position, production, power, electric/passenger/mail boosts, passenger/mail
  statistics, tile list, halt list, transformer, field count, descriptor, goods
  storage/received/consumed/in transit/delivered/produced. Factory descriptors expose
  `is_consumer_only` and `get_distribution_weight`; a factory instance exposes `get_desc()`.
- Halt: name, owner, the full monthly financial-history series (visitors, commuters, waiting
  cargo units, happy, unhappy, no-route, too-slow and too-waiting passengers, convoys arrived,
  mail delivered, mail no-route, mail handling volume and goods handling volume) through named
  getters and `get_stat` with the `halt_stats` constants; line list, convoy list, read-only
  laid-over convoy list, tile list, factory list, freight to destination, capacity and
  `can_replenish(waytype)`.
  `add_cargo` places a normal cargo packet with an explicit routing and arrival time, and
  `clear_cargo` discards the halt's waiting cargo; both are scenario-setup calls.
- Line: name, owner, schedule, goods category, capacity, convoy count, revenue, cost, profit,
  distance, way tolls, convoy list, waytype.
- Convoy: name, position, owner, waytype, schedule and current entry, state, reversal, capacity,
  revenue, cost, profit, distance, tolls, line, speed, loading level, home depot, obsolete vehicles,
  withdrawal, depot state, waiting state, tile length, `get_min_remaining_range` and the crew
  figures `get_staff_count`, `get_consist_staff_count`, `get_vehicle_staff_count` and
  `get_salaries`.
  `get_vehicle_snapshot` returns value
  objects containing each slot's descriptor, owner, reversal, cargo quantity, capacity, `pos`,
  `route_index`, `steps`, `steps_next` and `speed` (the convoy's current speed in km/h), plus the
  road-specific `stand_mask` (the four-bit stop-stand reservation, or zero), `pulled_over`
  (whether the road vehicle is beside the travel lane at a stand: loading, laid over or
  stopped at the stand) and `overtaking`
  (whether the road convoy is in the passing lane; false for other waytypes); it also carries
  the loose recipient (`loose_recipient_id`
  and the `loose_recipient_is_convoy`, `loose_recipient_is_same` and `loose_recipient_is_any` flags),
  the earliest `ware_t::arrival_time` among the vehicle's packets and the collection credit ticks
  (`collection_loose_since`, `collection_time`). `get_vehicles` separately retains the Standard
  descriptor-list interface. `get_current_loading_time` returns the loading time assigned at the
  current stop, and `get_arrival_time` the convoy's arrival tick there. `get_working_method` returns
  the working method of a convoy whose front vehicle derives from `rail_vehicle_t`, or -1 for any
  other convoy. The scenario-only `set_maintenance_distances_for_testing` test hook is described
  with the maintenance read model above.
- Player: construction, distance-based vehicle running costs, monthly vehicle maintenance, new
  vehicles, income, infrastructure maintenance, assets, cash, net wealth, cash-flow profit,
  operating profit, margin, powerline revenue, transported passengers/mail/goods, convoy count,
  way tolls, interest, tax, depreciation, loan repayment, tax allowance, secured debt, the soft
  and hard credit limits, the accrual profit, and generic monthly and yearly history access,
  plus outside capital (`get_outside_equity`, `get_equity_count`), the market rating and appetite,
  the payout target, reserve floor, equity facility and required yield, the line list and
  way-access permissions (`set_allow_access_to`, `allows_access_to`).
- Tiles: ground, slope, way, depot, halt, objects, neighbours, climate, height. For rail ways,
  `way_x` exposes `get_reserved_convoi`, `get_reservation_type`, `get_reserved_direction` and
  `can_reserve`, which accepts a convoy and an optional direction.
- Descriptors: vehicles, buildings, ways, bridges, tunnels, goods, signals, way objects; costs,
  capacities, availability, intro/retire dates. A vehicle descriptor exposes its base sale price,
  its running cost per km at the current date, its monthly maintenance, its total and overcrowded
  capacity, its minimum and maximum loading times, its range (`get_range`) and its powered
  Traction Type mask (`get_traction_types`). A vehicle descriptor also exposes its
  crew declarations (`get_drivers`, `get_staff_hundredths`, `get_consist_staff`,
  `get_total_consist_staff`, `get_multiple_working_type`) and its coupling faces
  (`get_coupling_mask`, `can_lead`, `can_follow`, `can_couple`). A halt exposes `can_replenish_for(waytype,
  traction_types)` for the Traction Type mask query as well as the any-Traction-Type
  `can_replenish(waytype)`.
  Signal descriptors expose `get_permissive`,
  `get_has_call_on`, `get_has_selective_choose`, `get_working_method`, `get_aspects`,
  `get_normal_danger`, `get_double_block`, `is_station_signal`, `get_max_distance_to_signalbox`,
  `get_signal_group` and `get_allow_underground` (0 = above ground only, 1 = underground only,
  2 = both); the existing `is_choose_sign` and `is_end_choose_signal` identify choose and
  end-of-choose signs. Building descriptors expose `is_signalbox`, `get_radius`,
  `get_clusters`, `replenish_enable` and `replenish_types`, the mask of
  Traction Types that the building can replenish.
- Signalboxes and signalling commands: `signalbox_x` exposes `get_capacity`, `get_signal_count`,
  `get_signal_list`, `can_add_more_signals` and `can_add_signal`. `command_x.build_signalbox`
  builds a signalbox with an optional rotation; the signalbox form of
  `command_x.build_sign_at` attaches a signal to an explicit `signalbox_x`, and the
  three-argument form remains for signals that need no box. Scripted builds do not use the
  player's selected signalbox. `command_x.can_build_signalbox_at` returns null for a valid
  site or the signalbox tool's error message otherwise, including the player's funds check;
  `command_x.signalbox_get_price` returns the amount in 1/100 credits that the player pays,
  including land value. Both take an explicit rotation and do not consume `simrand`.
- Pathfinding: `way_planner_x` exposes `set_build_types` and `is_allowed_step`, plus a binary
  heap. It does not expose `way_builder_t::calc_route`, `get_route`, `calc_costs` or `build`.
  The engine's full route planner is therefore unavailable to scripts. Planning implications:
  [bot-api](bot-api.md).
- Schedules: `schedule_x` preserves the entry list, schedule-level timing/direction settings,
  `current_stop` and consist orders. A `schedule_entry_x` exposes every `schedule_entry_t` field.
  Its Standard aliases (`load`, `wait`) and Extended names are synchronised, as are raw `flags`
  and the named flag properties. The `orders` table is keyed by `unique_entry_id`;
  `consist_order_x` contains ordered `consist_order_element_x` slots, whose alternatives carry
  either a specific vehicle or every `vehicle_description_element` rule/range field. Recipient
  settings, the per-slot `optional` and `replace` flags and the per-alternative
  `load_requirement` are preserved.
  Conversion rejects duplicate or dangling identifiers, incompatible categories and other malformed
  data rather than silently discarding data.

### Player finance history

`player_x` exposes both `finance_t` history arrays. `get_common_history(index, monthly)` reads
the whole-company array, indexed by the `accounting_types_common` constants; it corresponds to
`finance_t::get_history_com_month` and `finance_t::get_history_com_year`.
`get_vehicle_history(index, transport_type, monthly)` reads the per-transport-type array, indexed
by the `accounting_types_vehicles` constants and the `transport_types` constants; it corresponds
to `finance_t::get_history_veh_month` and `finance_t::get_history_veh_year`. Both return one
entry per stored month or year (`MAX_PLAYER_HISTORY_MONTHS` or `MAX_PLAYER_HISTORY_YEARS`), with
index 0 for the current month or year. Money entries are converted to whole credits; counts,
distances, quantities and percentages are returned as stored. An invalid index or transport type
returns an empty array.

The accrual profit and loss view in the finance window is reproducible from these series: revenue
is `atv_revenue_transport`, operating costs are `atv_expenditure`, operating profit is
`atv_operating_profit`, depreciation is `atc_depreciation`, interest is `atc_interest` and tax is
`atc_tax`. `get_profit_after_depreciation_and_tax` returns the bottom row, operating profit after
depreciation, interest and tax. `get_profit` remains the cash-flow profit: it deducts
construction and vehicle purchase and includes interest, but deducts neither depreciation nor
tax.

`get_vehicle_maint` reads the distance-based running-cost series (`atv_running_cost`); the name is
historical. `get_running_costs` reads the same series under an accurate name,
`get_vehicle_maintenance` reads the monthly maintenance charge (`atv_vehicle_maintenance`), and
`get_fuel_costs` reads the fuel and electricity series (`atv_fuel_cost`), and `get_fuel_duty`
reads the fuel-duty series (`atv_fuel_duty`). Fuel, fuel duty and staff costs are all included
in `atv_expenditure`.

Halts, cities and the world keep no company money series. The halt financial history holds usage
counts (visitors, commuters, waiting cargo, happy/unhappy/no-route/too-slow/too-waiting
passengers, convoys arrived, mail and goods handling), exposed as described in the Halt entry
above, and `karte_t::finance_history_month` holds world statistics such as population and factory
counts. Neither is a company money array.

## Remaining Standard compatibility gaps

The comparison reference for the restoration is Standard `aburch/simutrans` commit
`eb7dafc31b1046420d5ed4c33824d8749bb54175`. The interface is adapted to Extended rather than
importing Standard-only mechanics. Remaining work includes:

- `world.generate_goods`, whose Standard implementation depends on Standard's routing signatures
  and passenger-routing side effects;
- Standard's station-layout transformation, conditional bridge-end search and optional
  pathfinder bridge parameters, which need individual mappings to Extended's builder interfaces;
- `rules.clear_player`, which needs an equivalent per-player operation on `scenario_t`, and the
  global `get_tool_key` method, which needs an adapter for Extended's keycode representation;
- individual revenue, halt-permission, target-city and descriptor query mappings; the current
  exported declarations remain authoritative for these.

## Scenario host and test suite

- Tests are Squirrel scripts run through an in-game scenario (`tests/scenario.nut` and
  `tests/all_tests.nut`); they need a built binary and a pakset.
- The scenario calls `world.quit_game()` after `run_all_tests()` in both `start` and
  `resume_game`, so the game exits by itself when the suite finishes, whether it passed or
  failed. `world.quit_game` is registered only for scenario scripts by
  `export_world(vm, true)`; it sets `env_t::quit_simutrans` and does not itself save. The shell runner
  `scripts/run-automated-tests.sh` checks `output.log` for `Tests completed successfully.` or
  `TEST FAILED:` before it treats the process exit as a crash.
- The `test_industry_density_contribution` case checks every factory descriptor's
  `world.get_industry_density_contribution(desc)` against `1000 / max(distribution weight, 1)` for a
  consumer-only, non-electricity type and zero otherwise, checks that
  `world.get_actual_industry_density()` equals the sum over `factory_list_x()`, and builds and
  removes a consumer-only factory to check the exact contribution delta. It also checks the target
  formula when the map has citizens and a nonzero proportion.
- The fixture save predates Extended 15, so loading it forces simplified maintenance.
  `run_all_tests()` clears the setting with `set_simplified_maintenance_for_testing(false)` so
  the suite tests the normal maintenance and replenishment model unless a test enables the mode.
- The `test_descriptor_get_name` case checks that `way_desc_x("wssri").get_name()` returns
  `wssri` and that the available rail vehicle descriptors have non-empty, non-identical names.
  It guards the rule that the Squirrel API retrieves a descriptor through the declared base
  class without adjusting the stored pointer: `obj_named_desc_t` must sit at offset zero of
  every named descriptor. `obj_named_desc_t` carries a virtual destructor for that reason;
  `obj_desc_t` itself has no virtual functions.
- The suite covers way, halt, factory, player, terraform, schedules and consist orders, and
  other subsystems; `tests/all_tests.nut` is the authority for the current test list. The test
  runner reports the first `TEST FAILED:` result and stops because subsequent tests would see the
  world modified by the failed test. The optional `AUTOMATED_TESTS_TIMEOUT` environment variable
  controls its overall watchdog.
- Suite runs use `-fast_forward`, which starts the simulation in fast-forward mode instead of
  advancing it at wall-clock speed; the `fast_forward` simuconf setting
  (`env_t::max_acceleration`) caps the step rate. The tests assert game-time state, so this changes
  only how long a run takes; `karte_t::set_fast_forward` ignores the flag in network mode.
  `-debug 1` keeps the
  script's own `print` output and the engine's error lines, but suppresses the per-step warning
  log; the suite does not assert warning text. A full run took about 4 seconds end to end,
  including the pakset load, against about 56 seconds at `-debug 2` without fast-forward
  [EXECUTION-VERIFIED:2026-11-18, ex-15 @ dafe7031e, test tooling, Debug x64].
- The direct Windows recipe uses a `simutrans/pak128.Britain-Ex/scenario/automated-tests`
  directory junction pointing to the repository's `tests/` directory. With working directory
  `simutrans/`, invoke `Simutrans-Extended-debug.exe -use_workdir -objects pak128.Britain-Ex
  -lang en -scenario automated-tests -debug 1 -nomidi -nosound -fast_forward`. Standard error
  contains the test progress and assertion markers. Remove the directory junction after the run.
- CI: the Squirrel scenario suite runs on push/PR under ASan/UBSan (`run-tests-asan-ubsan` in
  `run-tests.yml`, via `scripts/run-automated-tests.sh`). The TSan variant of the Squirrel
  scenario suite (`run-tests-tsan`) runs only on demand (`workflow_dispatch`, `squirrel_tests`
  input) and tests threading separately. The suite completes all 93 tests on the Linux headless
  build in `run-tests-asan-ubsan`, and on the Windows `Debug|x64` build
  [EXECUTION-VERIFIED:2026-12-21, ex-15 @ fa01b666f3, Automated Tests run 50879459931].
- Push/PR CI also gates on the smoke harness: smoke plus network determinism on
  `tests/demo.sve` via `scripts/run-smoke-tests.sh`, with the pakset pinned in
  `tests/pakset-pin.tab`. The TSan smoke flavour is its own workflow, `tsan-smoke.yml`.
  Mechanics: [build-and-toolchain](build-and-toolchain.md).
- World generation is covered by `scripts/run-mapgen-tests.sh`: a nine-case size/seed/town-count
  matrix driving headless `-generate_map` (`-map_size`, `-map_seed`, `-map_towns`,
  `-map_factories`, `-map_attractions`, `-map_water_level`). Pass = exit 0, `MAP-GEN: PASS`
  line and no failure markers; hangs fail via the per-run watchdog. `-map_seed` seeds all RNG
  streams, so one seed gives an identical `MAP-GEN:` result line across server/GUI and
  release/debug builds. Delete `settings-extended.xml` from the workdir before every run;
  factory placement remains config-sensitive in DEBUG builds ([performance](performance.md)).
- Smoke-harness network determinism oracle: the two loopback runs are compared on their
  per-step semantic private-car route-hash sequences, not on byte-identity of the final saves.
  Route-map list indices are allocated in thread-timing-dependent order, so byte-different
  `final.sve` files can be semantically identical; the byte comparison is informational only.
  The Windows local runner `scripts/run-smoke-tests.ps1` follows the same rule.
- Network-join gate: `scripts/run-join-sync-test.sh` and `join-sync.yml` replay a loopback
  server/client join on the Bridgewater-Brunel fixture `bb6-apr-2010.sve`. One MULTI_THREAD
  headless binary plays both roles; headless clients work because `-load net:` ends in
  `network_connect()` and uses only socket/file IO. Oracles: desync/kick log markers,
  per-step semantic route hashes over common steps (last occurrence per step wins on the
  server because the join pause re-derives the step counter), checklist-pair mismatches, and
  generic failure markers. The fixture is not in the repo: the workflow reads
  `BB_SYNC_FIXTURE_URL` (optional `BB_SYNC_FIXTURE_SHA256`) and SKIPs while unset.

### Test cadence

A suite is a gate, not an edit loop:

- During iteration, run only the case or the smallest subset that can observe the changed branch.
  The pending-runtime fixture runner starts several cases at once because its worlds are tiny and
  each case has its own process, log and watchdog; do not start two separate runner invocations at
  once, because the work directory, ports and watchdog ownership are shared between invocations.
  The selection rules and measured costs are in
  [consist-recombination](scripting-and-tests/consist-recombination.md).
- Run the full suite for a package once, when the package's behaviour is complete and before it is
  committed or pushed. Do not repeat a full suite that already passed in the same session when only
  test or scenario code has changed since; record the earlier result instead.
- Stop a run that can no longer produce new evidence and keep its partial log. Completing a suite
  for its own sake is not a reason to spend the machine time.
- Prefer a deterministic fixture that supplies the required state directly over one that waits for
  the state to emerge through production, traffic or a long simulation. The direct fixture is both
  faster and reproducible.
- Kill stale game processes before a run so that a previous process cannot hold the work directory
  or a port.

The per-feature cases, their selection rules and their measured costs are in the feature's test
doc, for example [consist-recombination](scripting-and-tests/consist-recombination.md).

## Feature test docs

Testing details for a feature live in that feature's own test doc, keyed here. They do not belong in
this master doc or in the general feature doc; the feature doc links to its test doc from a short
Tests section. See [documentation-architecture](documentation-architecture.md) for the policy.

- [consist-recombination](scripting-and-tests/consist-recombination.md) — read when running,
  extending or debugging the recombination runtime fixture (`tests/pending-runtime/`), its harnesses,
  cases or reload runners.
- [staff-costs](scripting-and-tests/staff-costs.md) — read when running, extending or debugging the
  building staff cost test, its synthetic building pak or its accumulator assertions.
- [coupling-and-crew](scripting-and-tests/coupling-and-crew.md) — read when running, extending or
  debugging the coupling constraint and per-consist staff test, its synthetic vehicle pak, its
  descriptor, pairing, crew and salary assertions, or the scenario hooks it uses.
- [replenishment](scripting-and-tests/replenishment.md) — read when running, extending or debugging
  the automatic replenishment, dwell, conditional-skip, forced-stop and simplified-maintenance
  runtime cases (`replenishment-cases/`) or the schedule commit guard and simplified-maintenance
  schedule tests.
- [equity-finance](scripting-and-tests/equity-finance.md) — read when running, extending or
  debugging the outside-capital initial-state case or the remaining dividend and rating
  acceptance cases.
- [road-vehicle-operations implementation](road-vehicle-operations/implementation.md#tests) — read
  when running the `road-cases/` group of the pending-runtime fixture (`single-run`,
  `trigger-wait`, `trigger-timeout`, `moving-gap`, `overtake`, `junction`, `crossroads`,
  `junction-curve`, `queue`, `stop-release`, `stop-wait`, `stop-wait-westbound`,
  `reverse-stop-wait`, `reverse-through`, `reverse-through-westbound`,
  `terminal-stands`, `terminal-turnover`, `terminal-choose-sign`, `through-choose-sign`,
  `through-pass`, `through-pass-oncoming`), the `save-reload-stand` reload case, or extending the
  road-space, stop-stand and private-car tests.

## Writing new tests

- Follow the existing `tests/test_*.nut` conventions and use `test_helpers.nut`.
- Tests may call tools during `start`; each such call suspends the test until its command executes
  and supplies a result.
- For state that develops over simulation time, use a state machine driven by the scenario
  callbacks rather than assuming a tool call advances all the way to a later stop.
  `scenario_t::step` queues `is_scenario_completed` for each player; explicitly select the player
  whose checks should run once.
- Depot tests that build more than one depot for one player call
  `build_headquarters_for_testing(pl, 1)` before the first depot, because the test pakset's
  `depots_allowed_with_hq_level` table allows one depot at headquarters level 0. The helper builds
  a level-1 headquarters and returns its position;
  `remove_headquarters_for_testing(public_pl, pl, pos)` removes it during cleanup.

## Open questions

- Does the player-scoped host mode work in a network client? The future Deputy Manager would reuse
  it, but its tool-resumption path has not been exercised across two processes; the controller plan
  makes this a Deputy Manager spike ([bot-api/plan](bot-api/plan.md)).
- Should a case cover the message suppression in `depot_t::hold_convoy()` for a Consist that is
  already held and is held again? `depot_t::start_all_convoys()` calls `depot_t::start_convoi(cnv,
  false)` for every Consist in the depot, and for a withdrawn Consist already in `convoi_t::INITIAL`
  that reaches `depot_t::hold_convoy()` a second time. `simline_t::dispatch_held_convoy()` excludes a
  Consist whose `convoi_t::withdraw` is set, so it is not the route. No current case presses the
  depot window's start-all control on a withdrawn Consist.
- Which remaining Extended fields need script interfaces? A full gap analysis against the GUI is
  still needed; schedule and consist-order coverage does not make the rest of the API complete.
- Should `halt_x.add_cargo` expose `comfort_preference_percentage` for passenger and mail packets?
  The current call leaves it at zero, which is not the value that generated passengers receive.
- join-sync on ex-15: the fixture is a 14.x-era save; loading it with the ex-15 engine and the
  ex-15 pakset pin is unverified. If it fails, restrict `join-sync.yml` to master or host a
  branch-specific fixture.
- join-sync runner sizing: both engine processes hold the whole BB map simultaneously; the
  standard 16 GB / 4-core GitHub runner has not been measured against this fixture.

## Provenance

Scripting findings at ex-15 @ c082c94ae: `script/script.cc`, `script/script_loader.cc`,
`script/export_objs.cc`, `script/api/*`, `script/api_param.cc`,
`simutrans/script/script_base.nut`, `dataobj/scenario.cc`, `dataobj/schedule.cc`,
`dataobj/consist_order_t.h`, `network/network_cmd_ingame.cc`, `player/simplay.cc`,
`player/simplay.h`, `simmenu.h`, `simmain.cc`, `simtool.cc`, `simtool.h`, `bauer/hausbauer.cc`
and the build source lists. The signalling API additions are `signalbox_x`, the signal,
signal-descriptor, convoy, way and vehicle-slot getters, the signal-construction commands, the
signalbox site-validity and price queries, and the signed object-type parameter handling. The
player finance history additions are `player_x::get_common_history`,
`player_x::get_vehicle_history`, the named accrual getters, the `accounting_types_common`,
`accounting_types_vehicles` and `transport_types` constant groups in `script/api/api_const.cc`,
and the descriptor running-cost getter in `script/api/api_obj_desc.cc`; the series themselves are
`finance_t` in `player/finance.h` and the accrual rows are defined by
`money_frame_t::get_accrual_value` in `gui/money_frame.cc`. The halt statistics additions are
`halt_x::get_stat`, the missing named getters and the `halt_stats` constant group in
`script/api/api_halt.cc` and `script/api/api_const.cc`; the series are `haltestelle_t::book` and
`haltestelle_t::get_finance_history` in `simhalt.h` and `simhalt.cc`.
The API breadth is a code inventory; only the explicitly marked tests and fixture outcomes are
execution-verified. The `-fast_forward` command-line option is in `simmain.cc` (after the world is
loaded, `args.has_arg("-fast_forward")` calls `karte_t::set_fast_forward(true)`);
`scripts/run-automated-tests.sh` passes it with `-debug 1` and `-nosound`. Fixture-specific
provenance is in [consist-recombination](scripting-and-tests/consist-recombination.md).
Other test-harness and CI facts retain their cited provenance (master @ 78a4bb3b9 / ex-15 @
91d9b252e; mapgen @ 0954e8c3c; smoke/join facts as cited there).
