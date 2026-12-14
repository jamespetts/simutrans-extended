//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Runtime fixture for a same-type rotation at a stop: a consist order slot that
// carries the Replace Flag must not keep the vehicle already in the position.
// The position is filled from the stop's laid-over pool, and a fully
// replenished candidate is preferred over one that needs replenishment.
//
// The fixture builds a short single-track rail line with a depot at (1, 2) and
// a stop at (8, 2). It uses one multiple-unit descriptor that can be coupled to
// itself, so the donor, the collector and the loose stock all use the same
// vehicle type.
//
// The donor consist is [d, fresh, tired]. Its order at the stop retains the
// leading d and releases the other two vehicles. The commit removes displaced
// vehicles from the rear, so the pool holds the tired vehicle first and the
// fresh vehicle second.
//
// The collector consist is [fresh, tired]. Its order at the stop is [d, d] with
// the Replace Flag on the second slot. The second position must not keep the
// tired vehicle already in it, and the fully replenished donor vehicle must be
// preferred over the tired donor vehicle that stands first in the pool.
//
// The case asserts that the collector leaves the stop with the fresh donor
// vehicle in the second position, and that the pool afterwards holds the
// collector's tired vehicle and the donor's tired vehicle.
//
// The case prints RUNTIME CASE <name> PASS or FAIL. The runner treats the
// process as finished when either marker appears. The rotation-reload case
// prints READY after the pool has formed, holds while a network client joins
// and the server reloads the save, then re-asserts the collector's Replace Flag
// and the pool from the loaded world before starting the collector.
//

map.file = "empty-16x16.sve"

scenario.short_description = "Consist rotation runtime case: " + ::case_kind
scenario.author = "Simutrans-Extended automated tests"
scenario.version = "0.1"

local case_name = ::case_kind
local RELOAD = case_name == "rotation-reload"

local DEPOT_POS = coord3d(1, 2, 0)
local DONOR_STOP_POS = coord3d(8, 2, 0)
local COLLECTOR_STOP_POS = coord3d(8, 3, 0)
local HALT_POS = DONOR_STOP_POS
local LINE_END_POS = coord3d(10, 2, 0)
local STOP_ENTRY_ID = 11
local DEPOT_ENTRY_ID = 12

local STEP_LIMIT = 20000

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
	phase = "donor"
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
		else if (!check_tool(fixture.depot.append_vehicle(pl, cnv, fixture.vehicle), "add vehicle " + (i + 1) + " of the consist"))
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
// Re-assert the Replace Flag from the loaded schedule and stop: this case tests
// the flag's persistence, while fresh-preference tests the runtime rotation.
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

	fixture.phase = "done"
	print("RUNTIME CASE " + case_name + " RESTORED")
	pass()
}


function setup()
{
	local pl = player_x(0)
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


function observe()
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
