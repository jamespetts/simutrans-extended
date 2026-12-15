---
status: draft
verified: ex-15 @ bdfdc8311 (odometer passage); other content ex-15 @ 1c8d9cadf plus working tree (2026-11-14); convoi_t::destroy teardown and depot-list removal @ c0fe14eb93 plus working tree (2026-11-25); consist terminology @ 9f0c02daf0 plus working tree (2026-11-27); vehicle max_months_between_overhauls @ 25251e5f01 (2026-11-30); single overhaul due test and multi-traction runtime (2026-11-30 working tree); multi-traction planned status corrected (2026-12-01 working tree); per-mode replenishment counters, Replenishment Method and revision 27 (2026-12-02 working tree); conditional depot replenishment visits (2026-12-02 working tree); route-search traction-mode selection (2026-12-02 working tree); depot re-entry and stored-convoy start invariant (2026-12-02 working tree); fuel charge inputs, per-mode remainders and revision 30 (2026-12-03 working tree); work-based fuel charge, fuel duty and revision 31 (2026-12-03 working tree); signed fuel remainder and revision 32 (2026-12-04 working tree); exhaust smoke movement and acceleration gating (2026-12-07 working tree); depot name registry lifetime and truncation of over-long depot names @ 438a3ff298 (2026-12-09); simplified-maintenance halt replenishment (2026-12-13 working tree); depot maintenance queue bar display (2026-12-15 working tree)
---
# Vehicles, consists & convoys

**Covers:** vehicle/, bauer/vehikelbauer.*, convoy.cc/h + convoihandle_t.h, simconvoi.*, simdepot.*, simname.*, simline.* + linehandle_t.h, simlinemgmt.*, dataobj/consist_order_t.* (ex-15 only), gui/consist_order_gui.*, gui/components/gui_convoy_assembler.* (→ [gui](gui.md)), descriptor/vehicle_desc.*, descriptor/writer/vehicle_writer.cc, descriptor/reader/vehicle_reader.cc.

## Terminology

**Consist** is the user-interface term for the object represented by `convoi_t`: the coupled
formation of vehicles that moves as one unit, with its schedule, line membership, name and state.
**Convoy** is the historic name for the same object, retained in the C++ identifiers, file names
and this knowledge base. The ordered list of vehicles is the Consist's vehicle sequence; a
**Consist Order** is the ordered vehicle slots a schedule entry requires. Definitions:
[glossary](glossary.md).

## Initial facts

- This is the most-churned area of ex-15: the convoy system (`simconvoi.cc`) and consist ordering (`gui/consist_order_gui.cc`) dominate the branch's own commit history [CODE].
- `dataobj/consist_order_t.{cc,h}` exists only on ex-15 (added vs. master) — consist ordering is the principal in-progress ex-15 feature here [CODE].
- `simconvoi.h` is widely included across the codebase [CODE].

## Mirrored schedules and skipped depots (ex-15)

- `convoi_t::advance_schedule` skips `conditional_skip` entries. A depot entry is taken when the
  convoy needs maintenance or range replenishment. In simplified maintenance mode every halt is a
  replenishment point and a depot entry is not taken for range; see
  [range-stops-replenishment](ex-15/range-stops-replenishment.md#simplified-maintenance).
- `convoi_t::turn_at_skipped_depot()` (top of `hat_gehalten`) handles skipped depots at the **start or end of a
  mirrored schedule only**: if all entries up to the turning point are skipped depots, it sets `reverse_schedule` to
  the post-turn direction, so the current stop acts as the schedule end and is served once. It needs 3+ entries and
  does nothing for mid-schedule skips (plain advancing is correct there) or skipped non-depot stops.
- Loading depends on it: `haltestelle_t::fetch_goods` loads nothing for a stop the convoy returns to.
- Decided once on arrival, after `laden()`'s journey-time statistics (keyed on arrival direction). [CODE ex-15 @ 7534ddc74]

## Depot maintenance visits (ex-15)

- A scheduled depot entry with `conditional_skip` is visited when the convoy needs maintenance or
  range replenishment (`convoi_t::advance_schedule`); `enter_depot` converts the flag into
  `maintain_or_overhaul`.
- Urgently overdue convoys set no_load and divert to a depot via `emergency_go_to_depot(false, true)`
  at the first stop after the threshold (`convoi_t::step`); see
  [ex-15 economy registry](ex-15/economy-and-vehicles.md).
- `depot_t::convoi_arrived`: `delete_entry` removes the temporary schedule entry; only a `store`
  visit detaches the convoy from its line — a maintain/overhaul visit keeps it and resumes at the
  current schedule entry. A vehicle becomes due for overhaul when any one of its distance,
  flight-cycle (takeoff) or time limits is exceeded; `vehicle_t::is_overhaul_due()` is the single
  test. [CODE ex-15 @ e440e8710]
- `depot_t::display_status` draws the maintenance queue bar in the main view from
  `depot_t::count_in_progress_depot_jobs()` and the waiting jobs in
  `depot_t::maintenance_queue`; the display conditions and colours are in
  [gui](gui.md#depot-labels-and-maintenance-bar-in-the-main-view).

## Multi-traction vehicles [CODE 2026-11-30 working tree]

- `vehicle_desc_t` stores up to `vehicle_desc_t::MAX_TRACTION_MODES` (4) traction
  modes in priority order. The scalar `engine_type`, `power`, `tractive_effort`,
  `gear`, `topspeed`, `range`, `fuel_per_km`, `calibration_speed` and
  `cut_off_speed` fields hold mode 0; the per-mode getters take a mode index.
  `get_range()` returns the sum of the ranges of the consumable modes (the powered
  non-electric modes), with zero meaning unlimited, and `get_traction_type()` ORs the
  powered modes. `is_consumable_traction_mode(mode)` and
  `get_mode_replenish_method(mode)` describe one mode.
- `convoi_t::select_traction_mode_for_way` selects the consist's active mode
  before the leading vehicle checks the next tile. The priority is electric,
  battery, fuel cell, hydrogen, diesel, petrol, bio, turbine, steam, sail. A mode
  is usable when a powered vehicle supports it, the way is electrified for
  electric mode, every supporting vehicle passes its mode-specific way
  constraints, and at least one supporting vehicle has remaining range. Vehicles
  that do not support the selected mode contribute no power and are hauled.
- `convoi_t::traction_mode` and `traction_types` are transient caches; they are
  rebuilt by `convoi_t::recalc_metrics()` after loading. The mode is not
  serialised. `convoi_t::needs_electrification()` is true when the consist has no
  non-electric powered mode; `convoi_t::is_electric` and
  `convoi_t::is_using_electric_power()` describe the active mode.
- `route_t` calls `test_driver_t::check_next_tile_for_route` during a route search.
  The default implementation forwards to `check_next_tile`; `rail_vehicle_t` and
  `road_vehicle_t` override it to call
  `convoi_t::check_way_constraints_for_route_search`, which admits a tile when one of
  the consist's traction modes can traverse it rather than requiring the active mode to
  traverse it. The runtime entry check still uses the active mode.
- `vehicle_t::km_since_last_replenish` holds one counter per traction mode.
  `vehicle_t::step_km` advances the active mode's counter only while that mode is
  consumable, so a bi-mode electric and diesel vehicle consumes diesel range only off
  the wires. `vehicle_t::replenish_from_electric_way` restores every mode whose
  Replenishment Method is `vehicle_desc_t::replenish_from_electrified_way` (battery and
  fuel cell) at the standard replenishment rate while the consist uses electric power;
  `vehicle_desc_t::get_recharge_from_electrified_way()` is the per-vehicle switch for
  that method. Every other mode refills at a replenishment point or depot.
- `vehicle_t::calc_fuel_consumption` charges the active mode for the distance
  actually travelled. The charge follows the one force as specified in
  [ex-15/fuel-consumption-model](ex-15/fuel-consumption-model.md):
  `convoy_t::calc_move` stores one `convoy_t::fuel_step_t` for the movement
  step, holding the one resistance force, the work `dW = dKE + R * dx`, distance,
  duration and midpoint speed. Each vehicle that supports the active mode
  receives its share of the work, multiplied by the mode's specific
  consumption, less its `regen_braking_percent` share of negative work. A
  non-zero `fuel_per_kwh` is per engine or motor output kWh, so the rail work is
  divided by `gear * power_output_ratio`; a zero `fuel_per_kwh` with a non-zero
  `fuel_per_km` derives the specific consumption through the same force at the
  reference condition. The auxiliary is a separate per-time charge from
  `aux_fuel_per_hour`, not part of the work term. The whole charge is prorated by the
  vehicle's actual distance over the step distance, without a cap, so a frame
  that rounds its step count down and a later frame that drives the carried
  remainder together charge the work once. Whole units accumulate in
  `fuel_used_this_trip`, while `vehicle_t::fuel_remainder_milli[]` keeps one
  signed accumulator per mode across movement updates, calls to
  `vehicle_t::book_fuel_consumption` and mode switches; a negative value is a
  regenerative credit that offsets later frames.
  `vehicle_t::book_fuel_consumption` converts the accumulated whole units to money
  and books the net fuel cost to `ATV_FUEL_COST` and the fuel duty to
  `ATV_FUEL_DUTY`. `vehicle_desc_t::get_reference_fuel_per_km` supplies the
  cruise figure used by delivery cost, consist orders and the vehicle windows;
  a land vehicle with the work-based charge has no stored `fuel_per_km`, so the
  figure is derived from `fuel_per_kwh`, the force law, the reference mass and the transmission
  (`gear * power_output_ratio`), so the displayed figure uses the engine or motor output boundary.
  `convoi_t::get_power_summary`, `convoi_t::get_force_summary` and
  `vehicle_summary_t::add_vehicle` use the active mode; a vehicle that does not
  support it contributes no power, tractive effort or fuel.
- Range-stop planning uses the combined range of the consumable modes and their
  per-mode counters, so an electric, battery and diesel vehicle can cross a
  non-electrified gap up to the battery range plus the diesel range.
- `gui_vehicle_spec_t` shows the per-mode table; see [gui](gui.md). The pak keys
  and the extended version 15 to 18 tails are in [data-and-pak](data-and-pak.md). The
  design record is [bimode-vehicles](ex-15/bimode-vehicles.md).

## Exhaust smoke

- `vehicle_t::make_smoke()` adds an exhaust cloud (`wolke_t`) only when
  `vehicle_desc_t::get_smoke()` returns non-null, `convoi_t::has_moved_since_smoke()`
  is true, and the vehicle itself drives the Consist in its [Active Traction
  Mode](ex-15/bimode-vehicles.md#terms) with a Traction Type that burns fuel in the
  vehicle. `vehicle_desc_t::produces_exhaust()` rejects electric, battery, fuel-cell,
  hydrogen and sail traction. `vehicle_desc_t::is_consumable_traction_mode()` applied
  to the vehicle descriptor's mode index for the active Traction Type rejects a vehicle
  that has no powered mode of that Traction Type: such a vehicle contributes no
  tractive effort, books no fuel and emits no smoke.
- A steam engine emits smoke continuously while the Consist is moving. Diesel, petrol,
  bio and turbine traction emit smoke only while the Consist is accelerating:
  `convoi_t::calc_acceleration()` records whether its movement update increased the speed
  in `convoi_t::accelerating`, and `vehicle_t::make_smoke()` reads that value through
  `convoi_t::is_accelerating()`. `convoi_t::accelerating` is derived each movement update
  and is not saved.
- `convoi_t::sync_step()` calls `vehicle_t::make_smoke()` for each vehicle periodically
  in the `convoi_t::DRIVING` and `convoi_t::LEAVING_DEPOT` states, and clears
  `convoi_t::moved_since_smoke` after each emission. `convoi_t::sync_step()` sets that
  flag when the leading vehicle actually drives distance, so a Consist held stationary in
  a traffic jam, at a signal or at a crossing emits no smoke. No other state calls
  `vehicle_t::make_smoke()`.

## Depot storage & convoy teardown [CODE ex-15 @ 343b6b9cb]

- `depot_t` (simdepot.*) holds two things: `vehicles` (`slist_tpl<vehicle_t*>` of stored,
  un-convoied vehicles) and `convois` (convoys assembled inside the depot, state INITIAL).
  Stored vehicles are NOT on the map: they carry `obj_t::not_on_map` ("e.g. vehicles in a
  depot"); `depot_t::append_vehicle` sets the vehicle's pos to the depot when moving it into a
  convoy. Per-vehicle ownership is preserved through all depot list operations.
- Depot names are indexed in the `name_registry_t` (`simname.h`) returned by
  `karte_t::get_world_names()`. The registry's `entries` table (`stringhashtable_tpl`) stores
  `const char *` keys that point into each depot's `depot_t::name` buffer, so the registry does not
  own the strings and a key becomes invalid when its depot is destroyed. `depot_t::set_name`
  replaces the depot's entry and truncates a name that does not fit the 127-byte `depot_t::name`
  buffer; `depot_t::~depot_t` removes the entry unless the name is `"unnamed"`
  or `welt->is_destroying()` is true; and `karte_t::destroy` clears the registry after all depots
  are gone. The registry is not saved: the load constructor calls `depot_t::rdwr` to read each name
  and then adds it. [CODE ex-15 @ 438a3ff298]
- Suitability: `depot_t::is_suitable_for(vehicle, traction_types)` (checks same owner and
  waytype inside, plus suitable traction); `depot_t::find_depot(start, depot_type, player, next)`
  is a next/previous cycle finder used by depot-window navigation and `emergency_go_to_depot`,
  NOT a nearest-depot search. Nearest by straight line:
  `depot_t::find_nearest_depot(pos, vehicle)` (used for displaced convoys' home depots and the
  loose-vehicle evacuation on stop deletion); `convoi_t::go_to_depot` selects its target by
  route search.
- Convoy → stored vehicles: `depot_t::disassemble_convoi(cnv, sell)` loops
  `cnv->remove_vehicle_at(0)` (`discard_cargo`, `set_leading(false)`, `set_last(false)`,
  append to `vehicles`), removes the convoy from the depot lists and calls
  `cnv->self_destruct()`. Single-vehicle variants: `remove_vehicle`/`remove_vehicles_to_end`
  (convoy → `vehicles`); `append_vehicle` (`vehicles` → convoy); `sell_vehicle`
  (`book_new_vehicle(sale value)`, `book_vehicle_number(-1)`, `before_delete()`, delete).
- `convoi_t::remove_vehicle_at(i)` only detaches (`set_convoi(NULL)` + array compaction +
  `recalc_metrics`); it does NOT remove the vehicle from the map or release reservations.
- On-map convoy teardown (`convoi_t::self_destruct` → `destroy()` next step; `destroy()` awaits
  convoy threads and the path explorer, removes the convoy from any depot's `convois` and
  `under_maintenance` lists, then per vehicle: `set_last(true)`, `leave_tile()` (releases
  crossings and removes the object from the ground), crossing release, `set_flag(not_on_map)`,
  `discard_cargo()`, `cleanup(owner)`, `delete`), booking `owner->book_new_vehicle(
  calc_sale_value())` once and `book_vehicle_number(-1)` per vehicle. `book_convoi_number(-1)`
  is booked only `if (front())` — an emptied convoy books nothing (matching: convoys created
  outside the depot tools book no `+1`). `calc_sale_value()` is the sum over vehicles, so an
  emptied convoy books 0. `leave_tile()` does NOT release `schiene_t` reservations: `destroy()`
  calls `unreserve_route()` to clear this convoy's reservation bucket and deregisters the convoy
  from its stop's layover pool (removal attempted unconditionally).
- A convoy entering a depot is kept off the map: `convoi_t::enter_depot()` removes each vehicle from its tile, sets `obj_t::not_on_map` and then places every vehicle on the depot tile. The placement matters for `convoi_t::emergency_go_to_depot()`, which teleports the convoy to a depot: `convoi_t::get_pos()` and `convoi_t::sync_step()` identify the depot from the leading vehicle's position, so retaining a track position leaves the convoy in `MAINTENANCE` or `OVERHAUL` outside the depot. A convoy whose vehicles still carry `obj_t::not_on_map` must be released by `depot_t::start_convoi()` before `convoi_t::vorfahren()` puts it on tiles: `convoi_t::step()` case `ROUTE_JUST_FOUND` holds it in `INITIAL` when the start is refused, because `convoi_t::start()` is the code that clears that flag [CODE ex-15 working tree 2026-12-02].
- Per-km cost: `vehicle_t::get_running_cost(welt)` is the wear- and inflation-adjusted per-km
  figure; driving books it via `convoi_t::add_running_cost` → `player_t::book_running_costs`
  (negative amounts = cost; also books way tolls and convoy-level CONVOI_* accounts).
  Distance recording for movement is `convoi_t::increment_odometer` (per `steps_per_km`):
  `v.step_km(km)` advances `km_since_new` / `km_since_last_overhaul` /
  `km_since_last_maintenance` / `km_since_last_replenish` (which drive maintenance-due
  (`vehicle_t::is_maintenance_needed`), overdue-overhaul availability/cost decay and
  replenishment range), plus `book(km, CONVOI_DISTANCE)`, `owner->book_convoy_distance`,
  `total_distance_traveled` and per-way-owner way-usage (`departures[].increment_way_distance`).
  The accumulator behind this conversion is
  `convoi_t::steps_since_last_odometer_increment`; it retains the sub-kilometre remainder
  after each booking, and `increment_way_distance` on `departure_data_t` receives only the
  distance in whole booked kilometres (`km * settings_t::get_steps_per_km()`), so that the
  next booking does not count it a second time.

## Planned sections

- Convoy lifecycle & state machine (simconvoi/convoy split — why two files? verify).
- Consist ordering: data model, GUI, save/load (ex-15; → [ex-15](ex-15.md) registry).
- Lines vs. convoys (simline/simlinemgmt); line replacement work (ex-15 branches exist) [CODE].
- Depots (simdepot; depot GUI → [gui](gui.md)).
- Vehicle physics hooks: braking/acceleration (Extended-specific — verify scope) [PRIOR → verify].
- Descriptors & makeobj side → [data-and-pak](data-and-pak.md).
- Multi-traction vehicles and per-mode performance, range and fuel: [bimode-vehicles](ex-15/bimode-vehicles.md).
- Load/save coupling → [savegame-versioning](savegame-versioning.md).

## Performance hotspots

Measured on the gargantuan fixture (method and full inventory: [performance](performance.md))
[EXECUTION-VERIFIED:2026-09-10 master @ d40847e90]:
- Convoy physics/stepping is a top cost: `convoi_t::sync_step` 22.4% incl; `calc_acceleration`
  18.9% incl / 8.3% self; `vehicle_base_t::do_drive` 10.0% incl; `convoy_t::calc_move` 6.1% incl;
  `calc_min_braking_distance` 3.0% incl; the sync-safe fixed-point `float32e8_t` operators ~7%
  self combined.
- ex-15 legacy fuel path (canonical 120 s capture, `Profile (server)|x64`):
  `vehicle_t::calc_fuel_consumption` is 2.26% inclusive. The legacy branch runs for every powered
  vehicle each time the vehicle moves to the next tile and asks `convoi_t::calc_max_physical_speed`
  for the convoy-level maximum physical speed; that method caches the result for the current
  `weight_summary_t`. The work-based branch, selected by a non-zero `fuel_per_kwh`, does not ask
  that method; a canonical measurement of it is not yet recorded. `convoi_t::calc_acceleration`
  is the largest convoy cost at 10.1% inclusive. `vehicle_desc_t::get_air_resistance()`
  substitutes the waytype default for a stored zero, and `convoi_t::update_adverse_summary()` uses
  the front vehicle's drag coefficient when no vehicle is flagged leading, so `adverse.cf` is
  never zero for a convoy with vehicles [EXECUTION-VERIFIED:2026-11-24 ex-15 @ 1ddc256].
- Loading a large save triggers a mass reroute wave in the first steps.

## Open questions

- How complete is consist ordering on ex-15 (registry will answer, code-first)?
- Should a Consist that is not in a depot be copyable? A separate player request asks for a "copy
  consist" feature on a running Consist; `depot_t::copy_convoi()` currently copies only a Consist
  in a depot. The fleet-management implications are in
  [depot consist formation](ex-15/depot-consist-formation/decisions-and-plan.md#open-questions).
- How should a Consist be sold or replaced? Withdrawal holds a Consist in a depot; disposal now
  has a scrap/refund outcome and a second-hand listing outcome, and the replacement path disposes
  of the old vehicles separately. The design is deferred to the depot-based fleet management
  system described in
  [depot consist formation](ex-15/depot-consist-formation/decisions-and-plan.md#open-questions).
  [RECOLLECTION:2026-12-01 user statement]
