//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Runtime fixture for consist exchanges at a stop. The laid-over pool of a halt
// is the loose stock that the halt stores for consist orders
// (haltestelle_t::get_laid_over_list()); a vehicle whose travel is not part of a
// running Convoy is loose stock. The Replace Flag is the per-slot setting
// consist_order_element_t::replace: it directs the position to be filled from
// the consist's other vehicles and the halt's laid-over pool instead of keeping
// the vehicle already in that position, and the matcher prefers a candidate
// that does not need replenishment. Four case kinds share the fixture
// builders:
//
//   fresh-preference and rotation-reload: a same-type rotation. The collector's
//   second order slot carries the Replace Flag, so the position must not keep
//   the tired vehicle already in it; the fully replenished pool vehicle is
//   taken instead.
//
//   electrification-boundary: a locomotive replacement at the boundary between
//   an electrified and an unelectrified section. The train arrives with an
//   electric locomotive and hauled coaches. The outbound boundary order names
//   the non-electric (steam or diesel) locomotive that waits in the halt's
//   pool, so the electric locomotive is displaced into the pool and the
//   non-electric locomotive is attached; the coaches are unchanged. The return
//   visit is a separate schedule entry with an order that names the electric
//   locomotive, so the non-electric locomotive is displaced and the electric
//   locomotive is reattached.
//
//   boundary-missing-candidate: the same boundary fixture without the donor,
//   so the outbound Replace order names a non-electric locomotive that stands
//   nowhere. The order fails with the named slot/type/reason warning, the train
//   keeps its electric consist, and the unelectrified section beyond the
//   boundary turns it back to the depot with the electrification-cause warning.
//   The runner asserts both warning texts in the log.
//
//   replenish-cycle: a collector with a Replace Flag slot after a tired vehicle
//   has stood loose at the stop for longer than its replenishment duration. A
//   replenishment point is a depot or a halt with a matching replenishment
//   facility (a building whose descriptor has building_desc_t::replenish_enable
//   for the halt's waytype). The replenishment duration is
//   vehicle_desc_t::get_replenishment_seconds() converted to ticks by
//   vehicle_t::get_replenishment_duration(). A halt refreshes loose stock that
//   is due for replenishment when a Convoy first visits it
//   (haltestelle_t::refresh_loose_stock_replenishment(), called from
//   convoi_t::hat_gehalten() before the stop's consist order is matched), so the
//   vehicle is still tired while it stands alone and is fresh when the
//   collector's Replace Flag slot runs. This case fails in setup on the fixture
//   pakset, which has no rail replenishment facility; the road horse-replenish
//   case covers the same rule with the StagingInn extension.
//
// The fresh-preference fixture builds a short single-track rail line with a
// depot at (1, 2) and a stop at (8, 2) with a passing loop whose platform is
// (8, 3). It uses one multiple-unit descriptor that can be coupled to itself,
// so the donor, the collector and the loose stock all use the same vehicle
// type. The donor consist is [d, fresh, tired]. Its order at the stop retains
// the leading d and releases the other two vehicles. The commit removes
// displaced vehicles from the rear, so the pool holds the tired vehicle first
// and the fresh vehicle second. The collector consist is [fresh, tired]. Its
// order at the stop is [d, d] with the Replace Flag on the second slot. The
// second position must not keep the tired vehicle already in it, and the fully
// replenished donor vehicle must be preferred over the tired donor vehicle that
// stands first in the pool.
//
// The case prints RUNTIME CASE <name> PASS or FAIL. The runner treats the
// process as finished when either marker appears. The rotation-reload case
// prints READY after the pool has formed, holds while a network client joins
// and the server reloads the save, then re-asserts the collector's Replace Flag
// and the pool from the loaded world before starting the collector.
//

local case_name = ::case_kind
local RELOAD = case_name == "rotation-reload"
local ELECTRIFICATION_BOUNDARY = case_name == "electrification-boundary"
local BOUNDARY_MISSING = case_name == "boundary-missing-candidate"
local REPLENISH_CYCLE = case_name == "replenish-cycle"

// The electrification boundary cases need a fixture date at which an overhead
// line is available; the plain empty world is the 1900-era save.
map.file = ELECTRIFICATION_BOUNDARY || BOUNDARY_MISSING ? "empty-16x16-1992.sve" : "empty-16x16.sve"

scenario.short_description = "Consist rotation runtime case: " + case_name
scenario.author = "Simutrans-Extended automated tests"
scenario.version = "0.1"

local DEPOT_POS = coord3d(1, 2, 0)
local DONOR_STOP_POS = coord3d(8, 2, 0)
local COLLECTOR_STOP_POS = coord3d(8, 3, 0)
local HALT_POS = DONOR_STOP_POS
local LINE_END_POS = coord3d(10, 2, 0)
local STOP_ENTRY_ID = 11
local DEPOT_ENTRY_ID = 12

// Electrification boundary fixture. The boundary stop is the main platform at
// (8, 2); the loop platform at (8, 3) holds the laid-over locomotives so that
// they do not stand on the platform the train uses. The line continues east to
// the unelectrified far stop at (12, 2).
local FAR_STOP_POS = coord3d(12, 2, 0)
local BOUNDARY_OUT_ENTRY_ID = 21
local FAR_ENTRY_ID = 22
local BOUNDARY_BACK_ENTRY_ID = 23
local BOUNDARY_DEPOT_ENTRY_ID = 24
local BOUNDARY_DONOR_STOP_ENTRY_ID = 25
local BOUNDARY_DONOR_DEPOT_ENTRY_ID = 26

// The fixture cannot read vehicle_desc_t::get_replenishment_seconds() from the
// script API, so the replenish-cycle case waits one and an eighth world months,
// which exceeds the replenishment duration of the fixture stock.
local REPLENISH_WAIT_MONTHS_NUMERATOR = 9
local REPLENISH_WAIT_MONTHS_DENOMINATOR = 8

local STEP_LIMIT = 20000

// A replenish-cycle wait covers more simulation steps than the other cases; the
// case allows 60,000 observations so that the wait fits.
local REPLENISH_STEP_LIMIT = 60000

local heartbeat_steps = 0

local fixture = {
	stage = "setup-pending",
	setup_started = false,
	completed = false,
	depot = null,
	donor = null,
	collector = null,
	vehicle = null,
	steps = 0,
	phase = "donor",
	// electrification-boundary
	train = null,
	non_electric = null,
	electric = null,
	coach_a = null,
	coach_b = null,
	// replenish-cycle
	replenish_start_tick = 0,
	replenish_wait_ticks = 0,
	replenish_facility = false
}


function fail(what)
{
	if (!fixture.completed)
	{
		fixture.completed = true
		print("RUNTIME CASE " + case_name + " FAIL: " + what)
		print("RUNTIME CASE " + case_name + " COMPLETE")
	}
	fixture.stage = "failed"
	return false
}


function pass()
{
	if (!fixture.completed)
	{
		fixture.completed = true
		print("RUNTIME CASE " + case_name + " PASS")
		print("RUNTIME CASE " + case_name + " COMPLETE")
	}
	fixture.stage = "done"
}


function check(ok, what)
{
	if (!ok)
	{
		return fail(what)
	}
	return true
}


function check_tool(result, what)
{
	if (result == null || result == true)
	{
		return true
	}
	return fail(what + ": " + result)
}


function depot_desc_for(waytype)
{
	foreach (building in building_desc_x.get_building_list(building_desc_x.depot))
	{
		if (building.get_type() == building_desc_x.depot && building.get_waytype() == waytype && building.is_available(world.get_time()))
		{
			return building
		}
	}
	return null
}


function make_entry(pos, unique_entry_id)
{
	local entry = schedule_entry_x(pos, 0, 0)
	entry.unique_entry_id = unique_entry_id
	return entry
}


// The depot entry at the end of the schedule. It is the reversing point: the
// convoy returns west after the stop and enters the depot.
function depot_entry()
{
	local entry = make_entry(DEPOT_POS, DEPOT_ENTRY_ID)
	entry.reverse = 1
	return entry
}


// A powered bidirectional rail vehicle with a non-zero range that couples to
// itself. Two instances can therefore form a consist, and a third instance can
// replace one of them at the stop.
function select_rotation_vehicle()
{
	foreach (desc in vehicle_desc_x.get_available_vehicles(wt_rail))
	{
		if (desc.get_power() == 0) { continue }
		if (desc.get_range() == 0) { continue }
		if (desc.needs_electrification()) { continue }
		if (!desc.is_bidirectional()) { continue }
		if (!desc.can_be_first() || !desc.can_be_last()) { continue }
		if (desc.get_successors().len() > 0) { continue }
		if (!vehicle_desc_x.is_coupling_allowed(desc, desc)) { continue }
		return desc
	}
	return null
}


// A consist order whose slots each name the same specific vehicle type. The
// replace flag is set on the slots listed in replace_slots.
function make_order(desc, slot_count, replace_slots)
{
	local order = consist_order_x()
	order.available_to_flags = 0
	local slots = []
	for (local i = 0; i < slot_count; i++)
	{
		local slot = consist_order_element_x()
		slot.catg = consist_order_element_x.any_catg
		local alternative = vehicle_description_x()
		alternative.specific_vehicle = desc
		slot.alternatives = [alternative]
		slot.replace = replace_slots.find(i) != null
		slots.append(slot)
	}
	order.slots = slots
	return order
}


// A consist order whose slot at position i names descs[i]. The Replace Flag is
// set on the slot positions listed in replace_slots.
function make_varied_order(descs, replace_slots)
{
	local order = consist_order_x()
	order.available_to_flags = 0
	local slots = []
	for (local i = 0; i < descs.len(); i++)
	{
		local slot = consist_order_element_x()
		slot.catg = consist_order_element_x.any_catg
		local alternative = vehicle_description_x()
		alternative.specific_vehicle = descs[i]
		slot.alternatives = [alternative]
		slot.replace = replace_slots.find(i) != null
		slots.append(slot)
	}
	order.slots = slots
	return order
}


function add_vehicles(pl, count)
{
	local before = fixture.depot.get_convoy_list().len()
	local cnv = null
	for (local i = 0; i < count; i++)
	{
		if (i == 0)
		{
			if (!check_tool(fixture.depot.append_vehicle(pl, convoy_x(0), fixture.vehicle), "add the first vehicle of the consist")) { return null }
			local list = fixture.depot.get_convoy_list()
			if (!check(list.len() == before + 1, "the depot holds " + list.len() + " consists after adding the first vehicle, expected " + (before + 1))) { return null }
			cnv = list[list.len() - 1]
		}
		else if (!check_tool(fixture.depot.append_vehicle(pl, cnv, fixture.vehicle), "add vehicle " + (i + 1) + " to the consist"))
		{
			return null
		}
	}
	return cnv
}


// Builds one consist whose vehicles are descs[0] (the front) onwards. The
// depot creates the convoy with the first vehicle, so the later vehicles are
// appended to the convoy returned from the first append.
function build_consist(pl, descs)
{
	local before = fixture.depot.get_convoy_list().len()
	local cnv = null
	for (local i = 0; i < descs.len(); i++)
	{
		if (i == 0)
		{
			if (!check_tool(fixture.depot.append_vehicle(pl, convoy_x(0), descs[i]), "add the first vehicle of the consist")) { return null }
			local list = fixture.depot.get_convoy_list()
			if (!check(list.len() == before + 1, "the depot holds " + list.len() + " consists after adding the first vehicle, expected " + (before + 1))) { return null }
			cnv = list[list.len() - 1]
		}
		else if (!check_tool(fixture.depot.append_vehicle(pl, cnv, descs[i]), "add vehicle " + (i + 1) + " to the consist"))
		{
			return null
		}
	}
	return cnv
}


function pool_vehicles()
{
	local halt = halt_x.get_halt(HALT_POS, player_x(0))
	local out = []
	if (halt == null)
	{
		return out
	}
	foreach (loose in halt.get_laid_over_list())
	{
		if (loose == null || !loose.is_valid())
		{
			continue
		}
		foreach (slot in loose.get_vehicle_snapshot())
		{
			out.append(slot)
		}
	}
	return out
}


// The reload case stores only scalars in the persistent root table. The
// collector's schedule and Replace Flag are in the savegame itself; the
// identifier locates the collector after the load.
function remember_reload_state()
{
	persistent.reload <- {
		kind = case_name,
		collector_id = fixture.collector.id
	}
}


// Called by the scenario host after a savegame has been loaded. The join save
// and the fresh offline load both restore the committed collector schedule.
// Re-assert the Replace Flag from the loaded schedule and the donor's laid-over
// pool: this case tests their persistence, while fresh-preference tests the
// runtime rotation.
function resume_game()
{
	if (!RELOAD)
	{
		return
	}
	if (!("reload" in persistent) || typeof(persistent.reload) != "table")
	{
		fail("the savegame holds no persisted rotation state; it must be saved after the collector schedule is committed")
		return
	}
	local state = persistent.reload
	delete persistent.reload
	if (!check(state.kind == case_name, "the persisted state belongs to case " + state.kind + ", not " + case_name)) { return }

	fixture.setup_started = true
	fixture.stage = "observing"
	fixture.collector = convoy_x(state.collector_id)
	if (!check(fixture.collector.is_valid(), "the collector convoy " + state.collector_id + " named by the persisted state is not in the loaded world")) { return }

	local schedule = fixture.collector.get_schedule()
	if (!check(schedule != null, "the restored collector has no schedule")) { return }
	if (!check(STOP_ENTRY_ID in schedule.orders, "the restored collector schedule has no order at entry " + STOP_ENTRY_ID)) { return }
	local order = schedule.orders[STOP_ENTRY_ID]
	if (!check(order.slots.len() == 2, "the restored collector order has " + order.slots.len() + " slots, expected 2")) { return }
	if (!check(order.slots[0].replace == false, "the restored collector order has the Replace Flag on the leading slot")) { return }
	if (!check(order.slots[1].replace == true, "the restored collector order has lost the Replace Flag from the second slot")) { return }
	local loose = pool_vehicles()
	if (!check(loose.len() == 2, "the restored world's laid-over pool holds " + loose.len() + " vehicles, expected 2")) { return }

	fixture.phase = "done"
	print("RUNTIME CASE " + case_name + " RESTORED")
	pass()
}


function setup_fresh_preference(pl)
{
	// The fixture save predates Extended 15, so loading it enables simplified
	// maintenance. This case needs the normal replenishment model: the donor's
	// distance counters must survive its stop so that the pool holds one tired
	// and one fresh vehicle.
	if (!check(set_simplified_maintenance_for_testing(false), "disable simplified maintenance")) { return false }
	local way = way_desc_x.get_available_ways(wt_rail, st_flat)[0]
	if (!check(way != null, "no rail way is available")) { return false }

	if (!check_tool(command_x.build_way(pl, DEPOT_POS, LINE_END_POS, way, false), "build the line")) { return false }
	// A passing loop gives the loose vehicles their own platform, so they do
	// not block the collector's platform.
	if (!check_tool(command_x.build_way(pl, coord3d(6, 2, 0), coord3d(6, 3, 0), way, false), "build the loop entry")) { return false }
	if (!check_tool(command_x.build_way(pl, coord3d(6, 3, 0), coord3d(9, 3, 0), way, false), "build the loop")) { return false }
	if (!check_tool(command_x.build_way(pl, coord3d(9, 3, 0), coord3d(9, 2, 0), way, false), "build the loop exit")) { return false }
	local depot_desc = depot_desc_for(wt_rail)
	if (!check(depot_desc != null, "no rail depot is available")) { return false }
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc), "build the depot")) { return false }
	local depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(depot.is_valid(), "the depot at " + DEPOT_POS + " is not valid after building it")) { return false }
	fixture.depot = depot

	local station = null
	foreach (candidate in building_desc_x.get_available_stations(building_desc_x.station, wt_rail, good_desc_x.passenger))
	{
		station = candidate
		break
	}
	if (!check(station != null, "no rail station is available at the fixture date")) { return false }
	if (!check_tool(command_x(tool_build_station).work(pl, DONOR_STOP_POS, station.get_name()), "build the main platform")) { return false }
	if (!check_tool(command_x(tool_build_station).work(pl, COLLECTOR_STOP_POS, station.get_name()), "build the loop platform")) { return false }
	local main_halt = halt_x.get_halt(DONOR_STOP_POS, pl)
	local loop_halt = halt_x.get_halt(COLLECTOR_STOP_POS, pl)
	if (!check(main_halt != null && loop_halt != null, "one of the two platforms is not a halt")) { return false }
	if (!check(main_halt.id == loop_halt.id, "the two platforms are not one halt")) { return false }

	local vehicle = select_rotation_vehicle()
	if (!check(vehicle != null, "no powered rail vehicle that couples to itself and has a range is available")) { return false }
	fixture.vehicle = vehicle

	// The donor: [fresh, fresh, tired]. Its order at the stop retains the
	// leading vehicle and releases the other two, so the pool order is tired
	// first and fresh second.
	local donor = add_vehicles(pl, 3)
	if (donor == null) { return false }
	fixture.donor = donor
	if (!check(donor.set_replenishment_distance_for_testing(1, 0), "set the donor's first released vehicle to a fully replenished state")) { return false }
	if (!check(donor.set_replenishment_distance_for_testing(2, 1), "set the donor's second released vehicle to a tired state")) { return false }
	local donor_schedule = schedule_x(wt_rail, [make_entry(DONOR_STOP_POS, STOP_ENTRY_ID), depot_entry()])
	donor_schedule.orders.rawset(STOP_ENTRY_ID, make_order(vehicle, 1, []))
	if (!check_tool(donor.change_schedule(pl, donor_schedule), "commit the donor schedule")) { return false }

	// The collector: [fresh, tired]. The second slot has the Replace Flag, so
	// it must take a vehicle from elsewhere and prefer a fully replenished one.
	local collector = add_vehicles(pl, 2)
	if (collector == null) { return false }
	fixture.collector = collector
	if (!check(collector.set_replenishment_distance_for_testing(0, 0), "set the collector's leading vehicle to a fully replenished state")) { return false }
	if (!check(collector.set_replenishment_distance_for_testing(1, 1), "set the collector's trailing vehicle to a tired state")) { return false }
	local collector_schedule = schedule_x(wt_rail, [make_entry(COLLECTOR_STOP_POS, STOP_ENTRY_ID), depot_entry()])
	collector_schedule.orders.rawset(STOP_ENTRY_ID, make_order(vehicle, 2, [1]))
	if (!check_tool(collector.change_schedule(pl, collector_schedule), "commit the collector schedule")) { return false }

	if (!check_tool(depot.start_convoy(pl, donor), "start the donor")) { return false }

	fixture.stage = "observing"
	return true
}


function observe_fresh_preference()
{
	++fixture.steps
	if (fixture.steps > STEP_LIMIT)
	{
		fail("the case did not finish within " + STEP_LIMIT + " observation steps")
		return
	}

	if (fixture.phase == "donor")
	{
		local loose = pool_vehicles()
		if (loose.len() < 2)
		{
			return
		}
		if (!check(loose.len() == 2, "the pool holds " + loose.len() + " vehicles after the donor call, expected 2")) { return }
		if (!check(loose[0].km_since_last_replenish > 0, "the first pooled vehicle is not in need of replenishment")) { return }
		if (!check(loose[1].km_since_last_replenish == 0, "the second pooled vehicle has " + loose[1].km_since_last_replenish + " km since replenishment, expected zero")) { return }
		if (RELOAD)
		{
			remember_reload_state()
			fixture.phase = "awaiting-reload"
			print("RUNTIME CASE " + case_name + " READY")
			return
		}
		if (!check_tool(fixture.donor.destroy(player_x(0)), "remove the donor after it released its vehicles")) { return }
		if (!check_tool(fixture.depot.start_convoy(player_x(0), fixture.collector), "start the collector after the donor released its vehicles")) { return }
		fixture.phase = "collector"
		return
	}

	if (fixture.phase == "collector")
	{
		local collector = fixture.collector
		if (collector == null || !collector.is_valid())
		{
			fail("the collector disappeared before it left the stop")
			return
		}
		// The order runs when the collector first stops, and the schedule
		// advances to the waypoint after the shunting delay and loading pass.
		if (collector.get_current_stop() != 1 || at_stop(collector.get_pos()))
		{
			return
		}
		local snapshot = collector.get_vehicle_snapshot()
		if (!check(snapshot.len() == 2, "the collector has " + snapshot.len() + " vehicles after the stop, expected 2")) { return }
		if (!check(snapshot[0].km_since_last_replenish == 0, "the collector's leading vehicle is not fully replenished")) { return }
		if (!check(snapshot[1].km_since_last_replenish == 0, "the collector's second vehicle has " + snapshot[1].km_since_last_replenish + " km since replenishment, expected the fully replenished pool vehicle")) { return }

		local loose = pool_vehicles()
		if (!check(loose.len() == 2, "the pool holds " + loose.len() + " vehicles after the collector call, expected 2")) { return }
		foreach (slot in loose)
		{
			if (!check(slot.km_since_last_replenish > 0, "a pooled vehicle is not in need of replenishment after the collector call")) { return }
		}
		pass()
	}
}


function at_stop(pos)
{
	return pos.y == COLLECTOR_STOP_POS.y && pos.x == COLLECTOR_STOP_POS.x
}


function pos_text(pos)
{
	return "(" + pos.x + "," + pos.y + "," + pos.z + ")"
}


function count_step()
{
	++fixture.steps
	local limit = REPLENISH_CYCLE ? REPLENISH_STEP_LIMIT : STEP_LIMIT
	if (fixture.steps > limit)
	{
		fail("the case did not finish within " + limit + " observation steps")
		return false
	}
	return true
}


// Builds the rail line from the depot at (1, 2), the passing loop, the depot
// and the two platforms of the halt at (8, 2)/(8, 3). If far_stop is set, the
// line runs east to line_end and a station is built there, which gives the
// electrification boundary case an unelectrified section beyond the boundary.
function build_rail_fixture(pl, line_end, far_stop)
{
	local way = way_desc_x.get_available_ways(wt_rail, st_flat)[0]
	if (!check(way != null, "no rail way is available")) { return false }
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, line_end, way, false), "build the line")) { return false }
	if (!check_tool(command_x.build_way(pl, coord3d(6, 2, 0), coord3d(6, 3, 0), way, false), "build the loop entry")) { return false }
	if (!check_tool(command_x.build_way(pl, coord3d(6, 3, 0), coord3d(9, 3, 0), way, false), "build the loop")) { return false }
	if (!check_tool(command_x.build_way(pl, coord3d(9, 3, 0), coord3d(9, 2, 0), way, false), "build the loop exit")) { return false }
	local depot_desc = depot_desc_for(wt_rail)
	if (!check(depot_desc != null, "no rail depot is available")) { return false }
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc), "build the depot")) { return false }
	local depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(depot.is_valid(), "the depot at " + pos_text(DEPOT_POS) + " is not valid after building it")) { return false }
	fixture.depot = depot

	local station = null
	foreach (candidate in building_desc_x.get_available_stations(building_desc_x.station, wt_rail, good_desc_x.passenger))
	{
		station = candidate
		break
	}
	if (!check(station != null, "no rail station is available at the fixture date")) { return false }
	if (!check_tool(command_x(tool_build_station).work(pl, DONOR_STOP_POS, station.get_name()), "build the main platform")) { return false }
	if (!check_tool(command_x(tool_build_station).work(pl, COLLECTOR_STOP_POS, station.get_name()), "build the loop platform")) { return false }
	if (far_stop && !check_tool(command_x(tool_build_station).work(pl, line_end, station.get_name()), "build the far stop")) { return false }
	local main_halt = halt_x.get_halt(DONOR_STOP_POS, pl)
	local loop_halt = halt_x.get_halt(COLLECTOR_STOP_POS, pl)
	if (!check(main_halt != null && loop_halt != null, "one of the two platforms is not a halt")) { return false }
	if (!check(main_halt.id == loop_halt.id, "the two platforms are not one halt")) { return false }
	return true
}


// Builds an overhead line from start to end with the tool's default electrified
// track object for the rail waytype. The scenario API's
// wayobj_desc_x.get_available_wayobjs() returns an empty list, so the fixture
// cannot select an overhead line descriptor; the tool's default is the only
// route available to a script. The empty parameter marks the call as a
// two-coordinate tool call and leaves the tool to choose its default object.
// The default may be refused over the depot tile, so the retry starts at the
// tile east of the depot: a Convoy that leaves a depot does not need the depot
// tile itself to be electrified.
function electrify(pl, start, end)
{
	local result = command_x(tool_build_wayobj).work(pl, start, end, "")
	if (result == null || result == true)
	{
		return true
	}
	local retry_start = coord3d(start.x + 1, start.y, start.z)
	local retry = command_x(tool_build_wayobj).work(pl, retry_start, end, "")
	if (retry == null || retry == true)
	{
		return true
	}
	return fail("build the overhead line from " + pos_text(start) + " to " + pos_text(end) + ": " + result
		+ " (retry from " + pos_text(retry_start) + ": " + retry + ")")
}


// A non-electric locomotive, an electric locomotive and two coaches of
// different types such that each locomotive couples to both coaches and the
// first coach couples to the second. The two distinct coach types make the
// hauled vehicles identifiable by descriptor in the consist assertions.
function select_electrification_stock()
{
	local non_electrics = []
	local electrics = []
	local coaches = []
	foreach (desc in vehicle_desc_x.get_available_vehicles(wt_rail))
	{
		if (desc.get_power() > 0 && desc.get_total_capacity() == 0 && desc.get_successors().len() == 0
			&& desc.can_be_first() && desc.can_be_last())
		{
			if (desc.needs_electrification())
			{
				electrics.append(desc)
			}
			else
			{
				non_electrics.append(desc)
			}
			continue
		}
		if (desc.get_power() == 0 && desc.can_be_last() && desc.get_successors().len() == 0
			&& desc.get_total_capacity() > 0)
		{
			local freight = desc.get_freight()
			if (freight != null && freight.is_equal(good_desc_x.passenger))
			{
				coaches.append(desc)
			}
		}
	}
	// The search is bounded so that the script VM work limit is not reached
	// when no compatible stock exists; the bound covers every coach type in the
	// fixture paksets.
	local limit = min(coaches.len(), 40)
	for (local i = 0; i < limit; i++)
	{
		for (local j = 0; j < limit; j++)
		{
			if (i == j) { continue }
			local coach_a = coaches[i]
			local coach_b = coaches[j]
			if (!vehicle_desc_x.is_coupling_allowed(coach_a, coach_b)) { continue }
			local non_electric = null
			foreach (desc in non_electrics)
			{
				if (vehicle_desc_x.is_coupling_allowed(desc, coach_a) && vehicle_desc_x.is_coupling_allowed(desc, coach_b))
				{
					non_electric = desc
					break
				}
			}
			if (non_electric == null) { continue }
			local electric = null
			foreach (desc in electrics)
			{
				if (vehicle_desc_x.is_coupling_allowed(desc, coach_a) && vehicle_desc_x.is_coupling_allowed(desc, coach_b))
				{
					electric = desc
					break
				}
			}
			if (electric == null) { continue }
			return { non_electric = non_electric, electric = electric, coach_a = coach_a, coach_b = coach_b }
		}
	}
	return null
}


function setup_electrification_boundary(pl)
{
	if (!check(set_simplified_maintenance_for_testing(false), "disable simplified maintenance")) { return false }
	if (!build_rail_fixture(pl, FAR_STOP_POS, true)) { return false }
	if (!electrify(pl, DEPOT_POS, DONOR_STOP_POS)) { return false }
	local boundary_way = tile_x(DONOR_STOP_POS.x, DONOR_STOP_POS.y, DONOR_STOP_POS.z).get_way(wt_rail)
	if (!check(boundary_way != null && boundary_way.is_electrified(),
		"the boundary stop tile " + pos_text(DONOR_STOP_POS) + " is not electrified after building the overhead line")) { return false }
	local east = coord3d(DONOR_STOP_POS.x + 3, DONOR_STOP_POS.y, DONOR_STOP_POS.z)
	local east_way = tile_x(east.x, east.y, east.z).get_way(wt_rail)
	if (!check(east_way != null && !east_way.is_electrified(),
		"the tile " + pos_text(east) + " east of the boundary is electrified, so the fixture has no unelectrified section")) { return false }

	local stock = select_electrification_stock()
	if (!check(stock != null, "no non-electric locomotive, electric locomotive and two passenger coaches with compatible couplings are available"))
	{
		return false
	}
	fixture.non_electric = stock.non_electric
	fixture.electric = stock.electric
	fixture.coach_a = stock.coach_a
	fixture.coach_b = stock.coach_b

	// The donor leaves one non-electric locomotive in the pool at the loop
	// platform. Two vehicles of the type are added so that the order can retain
	// the leading one, which keeps the donor a powered consist.
	fixture.vehicle = stock.non_electric
	local donor = add_vehicles(pl, 2)
	if (donor == null) { return false }
	fixture.donor = donor
	local donor_stop_entry = make_entry(COLLECTOR_STOP_POS, BOUNDARY_DONOR_STOP_ENTRY_ID)
	local donor_depot_entry = make_entry(DEPOT_POS, BOUNDARY_DONOR_DEPOT_ENTRY_ID)
	donor_depot_entry.reverse = 1
	local donor_schedule = schedule_x(wt_rail, [donor_stop_entry, donor_depot_entry])
	donor_schedule.orders.rawset(BOUNDARY_DONOR_STOP_ENTRY_ID, make_order(stock.non_electric, 1, []))
	if (!check_tool(donor.change_schedule(pl, donor_schedule), "commit the donor schedule")) { return false }

	// The train: [electric, coach_a, coach_b]. The outbound boundary order names
	// the non-electric locomotive, so the electric locomotive is displaced. The
	// return boundary order names the electric locomotive, so the non electric
	// locomotive is displaced instead. The two coaches are unchanged.
	local train = build_consist(pl, [stock.electric, stock.coach_a, stock.coach_b])
	if (train == null) { return false }
	fixture.train = train
	local out_entry = make_entry(DONOR_STOP_POS, BOUNDARY_OUT_ENTRY_ID)
	local far_entry = make_entry(FAR_STOP_POS, FAR_ENTRY_ID)
	far_entry.reverse = 1
	local back_entry = make_entry(DONOR_STOP_POS, BOUNDARY_BACK_ENTRY_ID)
	local train_depot_entry = make_entry(DEPOT_POS, BOUNDARY_DEPOT_ENTRY_ID)
	train_depot_entry.reverse = 1
	local train_schedule = schedule_x(wt_rail, [out_entry, far_entry, back_entry, train_depot_entry])
	train_schedule.orders.rawset(BOUNDARY_OUT_ENTRY_ID,
		make_varied_order([stock.non_electric, stock.coach_a, stock.coach_b], [0]))
	train_schedule.orders.rawset(BOUNDARY_BACK_ENTRY_ID,
		make_varied_order([stock.electric, stock.coach_a, stock.coach_b], [0]))
	if (!check_tool(train.change_schedule(pl, train_schedule), "commit the train schedule")) { return false }

	if (!check_tool(fixture.depot.start_convoy(pl, donor), "start the donor")) { return false }
	fixture.phase = "donor"
	fixture.stage = "observing"
	return true
}


function observe_electrification_boundary()
{
	if (!count_step()) { return }

	if (fixture.phase == "donor")
	{
		local loose = pool_vehicles()
		if (loose.len() < 1) { return }
		if (!check(loose.len() == 1, "the pool holds " + loose.len() + " vehicles after the donor call, expected 1")) { return }
		if (!check(loose[0].desc != null && loose[0].desc.is_equal(fixture.non_electric),
			"the pooled vehicle is not the non-electric locomotive")) { return }
		if (!check_tool(fixture.donor.destroy(player_x(0)), "remove the donor after it released the locomotive")) { return }
		if (!check_tool(fixture.depot.start_convoy(player_x(0), fixture.train), "start the train after the donor released the locomotive")) { return }
		fixture.phase = "outbound"
		return
	}

	local train = fixture.train
	if (train == null || !train.is_valid())
	{
		fail("the train disappeared before the case finished")
		return
	}
	local snapshot = train.get_vehicle_snapshot()

	if (fixture.phase == "outbound")
	{
		if (snapshot.len() != 3 || snapshot[0].desc == null || !snapshot[0].desc.is_equal(fixture.non_electric))
		{
			return
		}
		if (!check(snapshot[1].desc != null && snapshot[1].desc.is_equal(fixture.coach_a)
			&& snapshot[2].desc != null && snapshot[2].desc.is_equal(fixture.coach_b),
			"the hauled vehicles changed at the boundary: the consist is "
			+ (snapshot[1].desc != null ? snapshot[1].desc.get_name() : "null") + ", "
			+ (snapshot[2].desc != null ? snapshot[2].desc.get_name() : "null")
			+ ", expected " + fixture.coach_a.get_name() + ", " + fixture.coach_b.get_name())) { return }
		local loose = pool_vehicles()
		if (!check(loose.len() == 1, "the pool holds " + loose.len() + " vehicles after the outbound boundary call, expected 1")) { return }
		if (!check(loose[0].desc != null && loose[0].desc.is_equal(fixture.electric),
			"the displaced vehicle in the pool is not the electric locomotive")) { return }
		print("RUNTIME CASE " + case_name + ": the non-electric locomotive replaced the electric locomotive at "
			+ pos_text(DONOR_STOP_POS) + "; the electric locomotive is in the pool")
		fixture.phase = "beyond"
		return
	}

	if (fixture.phase == "beyond")
	{
		if (snapshot.len() != 3 || snapshot[0].desc == null || !snapshot[0].desc.is_equal(fixture.non_electric))
		{
			fail("the train left the boundary with a consist that does not hold the non-electric locomotive at the front")
			return
		}
		if (snapshot[0].pos.x >= FAR_STOP_POS.x - 1)
		{
			if (!check(snapshot[1].desc.is_equal(fixture.coach_a) && snapshot[2].desc.is_equal(fixture.coach_b),
				"the hauled vehicles changed on the unelectrified section")) { return }
			print("RUNTIME CASE " + case_name + ": the non-electric locomotive hauled the coaches beyond the boundary to "
				+ pos_text(snapshot[0].pos))
			fixture.phase = "return"
		}
		return
	}

	if (fixture.phase == "return")
	{
		if (snapshot.len() != 3 || snapshot[0].desc == null || !snapshot[0].desc.is_equal(fixture.electric))
		{
			return
		}
		if (!check(snapshot[1].desc != null && snapshot[1].desc.is_equal(fixture.coach_a)
			&& snapshot[2].desc != null && snapshot[2].desc.is_equal(fixture.coach_b),
			"the hauled vehicles changed at the return boundary call")) { return }
		local loose = pool_vehicles()
		if (!check(loose.len() == 1, "the pool holds " + loose.len() + " vehicles after the return boundary call, expected 1")) { return }
		if (!check(loose[0].desc != null && loose[0].desc.is_equal(fixture.non_electric),
			"the displaced vehicle in the pool is not the non-electric locomotive")) { return }
		print("RUNTIME CASE " + case_name + ": the electric locomotive replaced the non-electric locomotive at "
			+ pos_text(DONOR_STOP_POS) + "; the non-electric locomotive is in the pool")
		pass()
	}
}


// boundary-missing-candidate: the same train, schedule and outbound Replace
// order as electrification-boundary, but no donor leaves a non-electric
// locomotive in the pool. The order fails at the boundary and the warning must
// name the slot, the type and the no-other-candidate reason (the runner
// asserts the message text). The train keeps its electric consist, cannot
// route beyond the electrification boundary, and the NO_ROUTE handling in
// convoi_t::step sends it to the depot with the electrification cause and the
// locomotive-change remedy (also asserted by the runner).
function setup_boundary_missing_candidate(pl)
{
	if (!build_rail_fixture(pl, FAR_STOP_POS, true)) { return false }
	if (!electrify(pl, DEPOT_POS, DONOR_STOP_POS)) { return false }
	local boundary_way = tile_x(DONOR_STOP_POS.x, DONOR_STOP_POS.y, DONOR_STOP_POS.z).get_way(wt_rail)
	if (!check(boundary_way != null && boundary_way.is_electrified(),
		"the boundary stop tile " + pos_text(DONOR_STOP_POS) + " is not electrified after building the overhead line")) { return false }
	local east = coord3d(DONOR_STOP_POS.x + 3, DONOR_STOP_POS.y, DONOR_STOP_POS.z)
	local east_way = tile_x(east.x, east.y, east.z).get_way(wt_rail)
	if (!check(east_way != null && !east_way.is_electrified(),
		"the tile " + pos_text(east) + " east of the boundary is electrified, so the fixture has no unelectrified section")) { return false }

	local stock = select_electrification_stock()
	if (!check(stock != null, "no non-electric locomotive, electric locomotive and two passenger coaches with compatible couplings are available"))
	{
		return false
	}
	fixture.non_electric = stock.non_electric
	fixture.electric = stock.electric
	fixture.coach_a = stock.coach_a
	fixture.coach_b = stock.coach_b

	local train = build_consist(pl, [stock.electric, stock.coach_a, stock.coach_b])
	if (train == null) { return false }
	fixture.train = train
	local out_entry = make_entry(DONOR_STOP_POS, BOUNDARY_OUT_ENTRY_ID)
	local far_entry = make_entry(FAR_STOP_POS, FAR_ENTRY_ID)
	far_entry.reverse = 1
	local back_entry = make_entry(DONOR_STOP_POS, BOUNDARY_BACK_ENTRY_ID)
	local train_depot_entry = make_entry(DEPOT_POS, BOUNDARY_DEPOT_ENTRY_ID)
	train_depot_entry.reverse = 1
	local train_schedule = schedule_x(wt_rail, [out_entry, far_entry, back_entry, train_depot_entry])
	// The Replace slot names the non-electric locomotive, which stands nowhere:
	// not in the train and not at the stop.
	train_schedule.orders.rawset(BOUNDARY_OUT_ENTRY_ID,
		make_varied_order([stock.non_electric, stock.coach_a, stock.coach_b], [0]))
	if (!check_tool(train.change_schedule(pl, train_schedule), "commit the train schedule")) { return false }

	if (!check_tool(fixture.depot.start_convoy(pl, train), "start the train")) { return false }
	fixture.phase = "outbound"
	fixture.stage = "observing"
	return true
}


function observe_boundary_missing_candidate()
{
	if (!count_step()) { return }

	local train = fixture.train
	if (train == null || !train.is_valid())
	{
		fail("the train disappeared before the case finished")
		return
	}

	local pos = train.get_pos()
	if (fixture.phase == "return" && pos.x == DEPOT_POS.x && pos.y == DEPOT_POS.y)
	{
		print("RUNTIME CASE " + case_name + ": the failed boundary order left the consist unchanged and the electrification route failure sent the train back to the depot at "
			+ pos_text(DEPOT_POS))
		pass()
		return
	}

	local snapshot = train.get_vehicle_snapshot()
	if (!check(snapshot.len() == 3, "the train has " + snapshot.len() + " vehicles after the failed order, expected 3")) { return }
	// The invariant is the vehicle set, not its sequence: when the train
	// turns back, shunting re-forms the sequence and flips the vehicles'
	// facing (observed: loco, coach_b, coach_a, all reversed).
	local expected = [fixture.electric, fixture.coach_a, fixture.coach_b]
	local unmatched = false
	foreach (slot in snapshot)
	{
		local idx = null
		foreach (j, want in expected)
		{
			if (slot.desc != null && slot.desc.is_equal(want)) { idx = j; break }
		}
		if (idx == null) { unmatched = true; break }
		expected.remove(idx)
	}
	if (unmatched)
	{
		local seen = ""
		foreach (slot in snapshot)
		{
			seen += " [" + (slot.desc != null ? slot.desc.get_name() : "null")
				+ " rev=" + slot.reversed + " at " + pos_text(slot.pos) + "]"
		}
		fail("the failed boundary order changed the consist:" + seen
			+ "; expected electric=" + fixture.electric.get_name()
			+ " coach_a=" + fixture.coach_a.get_name() + " coach_b=" + fixture.coach_b.get_name())
		return
	}

	if (fixture.phase == "outbound" && snapshot[0].pos.x >= DONOR_STOP_POS.x)
	{
		fixture.phase = "return"
	}
}


// True when the pakset offers a rail station building or station extension that
// replenishes a Convoy. The loose-stock case needs such a building to make its
// stop a replenishment point.
function rail_replenishment_facility_available()
{
	foreach (candidate in building_desc_x.get_available_stations(building_desc_x.station, wt_rail, good_desc_x.passenger))
	{
		if (candidate.replenish_enable()) { return true }
	}
	foreach (candidate in building_desc_x.get_building_list(building_desc_x.station_extension))
	{
		if (candidate.replenish_enable() && candidate.get_waytype() == wt_rail) { return true }
	}
	return false
}


function setup_replenish_cycle(pl)
{
	if (!check(set_simplified_maintenance_for_testing(false), "disable simplified maintenance")) { return false }
	// This pakset has no rail station building or station extension with
	// replenish_enable() for the rail waytype, so a rail halt cannot be a
	// replenishment point. The road horse-replenish case covers the same rule
	// with the StagingInn extension, which replenishes road vehicles.
	if (!check(rail_replenishment_facility_available(),
		"the fixture pakset has no rail replenishment facility (no station building or station extension with replenish_enable() for the rail waytype), so the rail halt cannot be a replenishment point; the road horse-replenish case covers loose-stock replenishment with a StagingInn stop"))
	{
		return false
	}
	if (!build_rail_fixture(pl, LINE_END_POS, false)) { return false }
	fixture.replenish_facility = true
	local vehicle = select_rotation_vehicle()
	if (!check(vehicle != null, "no powered rail vehicle that couples to itself and has a range is available")) { return false }
	fixture.vehicle = vehicle

	// The donor: [d, d]. Its order at the main platform retains the leading
	// vehicle and releases the trailing one, which is set tired before the
	// release.
	local donor = add_vehicles(pl, 2)
	if (donor == null) { return false }
	fixture.donor = donor
	if (!check(donor.set_replenishment_distance_for_testing(0, 0), "set the donor's retained vehicle to a fully replenished state")) { return false }
	if (!check(donor.set_replenishment_distance_for_testing(1, 1), "set the donor's released vehicle to a tired state")) { return false }
	local donor_stop_entry = make_entry(DONOR_STOP_POS, STOP_ENTRY_ID)
	local donor_depot_entry = make_entry(DEPOT_POS, DEPOT_ENTRY_ID)
	donor_depot_entry.reverse = 1
	local donor_schedule = schedule_x(wt_rail, [donor_stop_entry, donor_depot_entry])
	donor_schedule.orders.rawset(STOP_ENTRY_ID, make_order(vehicle, 1, []))
	if (!check_tool(donor.change_schedule(pl, donor_schedule), "commit the donor schedule")) { return false }

	// The collector: [fresh, tired]. The second slot has the Replace Flag, so
	// it must take the replenished pool vehicle rather than keep the tired
	// vehicle already in the position.
	local collector = add_vehicles(pl, 2)
	if (collector == null) { return false }
	fixture.collector = collector
	if (!check(collector.set_replenishment_distance_for_testing(0, 0), "set the collector's leading vehicle to a fully replenished state")) { return false }
	if (!check(collector.set_replenishment_distance_for_testing(1, 1), "set the collector's trailing vehicle to a tired state")) { return false }
	local collector_stop_entry = make_entry(COLLECTOR_STOP_POS, STOP_ENTRY_ID)
	local collector_depot_entry = make_entry(DEPOT_POS, DEPOT_ENTRY_ID)
	collector_depot_entry.reverse = 1
	local collector_schedule = schedule_x(wt_rail, [collector_stop_entry, collector_depot_entry])
	collector_schedule.orders.rawset(STOP_ENTRY_ID, make_order(vehicle, 2, [1]))
	if (!check_tool(collector.change_schedule(pl, collector_schedule), "commit the collector schedule")) { return false }

	if (!check_tool(fixture.depot.start_convoy(pl, donor), "start the donor")) { return false }
	fixture.phase = "waiting"
	fixture.stage = "observing"
	return true
}


function observe_replenish_cycle()
{
	if (!count_step()) { return }

	if (fixture.phase == "waiting")
	{
		local loose = pool_vehicles()
		if (loose.len() < 1) { return }
		if (!check(loose.len() == 1, "the pool holds " + loose.len() + " vehicles after the donor call, expected 1")) { return }
		if (!check(loose[0].km_since_last_replenish > 0, "the pooled vehicle is not in need of replenishment")) { return }
		if (!check(loose[0].collection_loose_since > 0, "the pooled vehicle was not marked loose")) { return }
		fixture.replenish_start_tick = loose[0].collection_loose_since
		fixture.replenish_wait_ticks = (world.get_time().ticks_per_month * REPLENISH_WAIT_MONTHS_NUMERATOR)
			/ REPLENISH_WAIT_MONTHS_DENOMINATOR
		print("RUNTIME CASE " + case_name + ": the tired vehicle is loose at the replenishment point since tick "
			+ fixture.replenish_start_tick + "; waiting " + fixture.replenish_wait_ticks + " ticks")
		if (!check_tool(fixture.donor.destroy(player_x(0)), "remove the donor after it released the vehicle")) { return }
		fixture.phase = "replenishing"
		return
	}

	if (fixture.phase == "replenishing")
	{
		local loose = pool_vehicles()
		if (loose.len() != 1)
		{
			fail("the pool holds " + loose.len() + " vehicles while waiting, expected the released vehicle")
			return
		}
		local elapsed = world.get_time().ticks - fixture.replenish_start_tick
		if (elapsed < fixture.replenish_wait_ticks)
		{
			return
		}
		// A halt refreshes loose stock only when a Convoy first visits it, not
		// while the vehicle stands alone. The vehicle must therefore still be
		// tired at this point.
		if (!check(loose[0].km_since_last_replenish > 0,
			"the loose vehicle was replenished while it stood alone at the halt, before any Convoy visited it"))
		{
			return
		}
		print("RUNTIME CASE " + case_name + ": the vehicle has stood for " + elapsed + " ticks and is still tired; starting the collector")
		if (!check_tool(fixture.depot.start_convoy(player_x(0), fixture.collector), "start the collector"))
		{
			return
		}
		fixture.phase = "collector"
		return
	}

	if (fixture.phase == "collector")
	{
		local collector = fixture.collector
		if (collector == null || !collector.is_valid())
		{
			fail("the collector disappeared before it left the stop")
			return
		}
		if (collector.get_current_stop() != 1 || at_stop(collector.get_pos()))
		{
			return
		}
		local snapshot = collector.get_vehicle_snapshot()
		if (!check(snapshot.len() == 2, "the collector has " + snapshot.len() + " vehicles after the stop, expected 2")) { return }
		if (!check(snapshot[0].km_since_last_replenish == 0, "the collector's leading vehicle is not fully replenished")) { return }
		if (!check(snapshot[1].km_since_last_replenish == 0,
			"the replenished pool vehicle in the second position still has " + snapshot[1].km_since_last_replenish
			+ " km since replenishment, expected the halt to have replenished it before the Replace Flag slot ran")) { return }
		local loose = pool_vehicles()
		if (!check(loose.len() == 1, "the pool holds " + loose.len() + " vehicles after the collector call, expected 1")) { return }
		if (!check(loose[0].km_since_last_replenish > 0, "the displaced vehicle in the pool is not the collector's tired vehicle")) { return }
		pass()
	}
}


function setup()
{
	if (ELECTRIFICATION_BOUNDARY)
	{
		return setup_electrification_boundary(player_x(0))
	}
	if (BOUNDARY_MISSING)
	{
		return setup_boundary_missing_candidate(player_x(0))
	}
	if (REPLENISH_CYCLE)
	{
		return setup_replenish_cycle(player_x(0))
	}
	return setup_fresh_preference(player_x(0))
}


function observe()
{
	if (ELECTRIFICATION_BOUNDARY)
	{
		observe_electrification_boundary()
		return
	}
	if (BOUNDARY_MISSING)
	{
		observe_boundary_missing_candidate()
		return
	}
	if (REPLENISH_CYCLE)
	{
		observe_replenish_cycle()
		return
	}
	observe_fresh_preference()
}


function get_rule_text(pl)
{
	return ttext("Don't touch.")
}


function get_goal_text(pl)
{
	return ttext("Wait for the runtime case to finish.")
}


function get_info_text(pl)
{
	local msg = ttext("Consist rotation runtime case {name}: {stage}")
	msg.name = case_name
	msg.stage = fixture.stage
	return msg
}


function get_result_text(pl)
{
	return get_info_text(pl)
}


function is_tool_allowed(pl, tool_id, wt)
{
	return true
}


function is_scenario_completed(pl)
{
	if (pl != 0)
	{
		return 0
	}
	++heartbeat_steps
	if ((heartbeat_steps % 200) == 0)
	{
		print("RUNTIME CASE " + case_name + ": heartbeat step " + heartbeat_steps)
	}
	if (!fixture.setup_started)
	{
		fixture.setup_started = true
		local ok = false
		try {
			ok = setup()
		}
		catch (e) {
			fail("setup raised an error: " + e)
			return -1
		}
		if (!ok)
		{
			return -1
		}
		print("RUNTIME CASE " + case_name + ": setup complete")
		return 0
	}
	if (fixture.stage == "failed")
	{
		return -1
	}
	if (fixture.stage == "done")
	{
		return 100
	}
	try {
		observe()
	}
	catch (e) {
		fail("observation raised an error: " + e)
		return -1
	}
	if (fixture.stage == "done")
	{
		return 100
	}
	if (fixture.stage == "failed")
	{
		return -1
	}
	return 0
}
