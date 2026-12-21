//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Runtime fixture for automatic replenishment selection, the replenishment
// dwell and the conditional-skip interaction.
//
// The fixture builds a short road line with a depot at (1, 2) and one stop at
// (8, 2). The stop uses a station building whose descriptor has
// replenish_enable set, so it is a replenishment point. The convoy runs the
// schedule
//
//   entry 11: the stop at (8, 2)
//   entry 12: the depot at (1, 2), with reverse = 1
//
// The depot entry is the next replenishment point after the stop. The case
// sets the vehicle's distance since the last replenishment through the
// scenario-only convoy_x.set_replenishment_distance_for_testing() hook. A
// distance equal to the descriptor range leaves zero remaining range, so the
// convoy must replenish at the stop; zero distance leaves the full range, so
// it must pass without replenishing.
//
// Cases:
//   auto-needs:          zero remaining range; the convoy must enter
//                        REPLENISHING at the stop, wait for a positive dwell,
//                        reset the counter at completion and leave.
//   auto-pass:           full range; the convoy must not enter REPLENISHING.
//   conditional-needs:   the stop is conditionally skipped and the convoy is
//                        empty, but it still needs replenishment, so it must
//                        stop and replenish instead of skipping.
//   conditional-pass:    the stop is conditionally skipped and the convoy has
//                        the full range, so it must skip the stop.
//   forced:              the stop carries force_range_stop; the convoy must
//                        replenish even though its full range would pass.
//   simplified:          simplified maintenance is on. The schedule has one
//                        halt and a waypoint, and no depot. The convoy starts
//                        with half its range and must restore the full range at
//                        the halt without entering REPLENISHING or a depot
//                        state.
//
// The case prints RUNTIME CASE <name> PASS or FAIL. The runner treats the
// process as finished when either marker appears.
//

map.file = "empty-16x16.sve"

scenario.short_description = "Replenishment runtime case: " + ::case_kind
scenario.author = "Simutrans-Extended automated tests"
scenario.version = "0.1"

local case_name = ::case_kind
local SIMPLIFIED = case_name == "simplified"

local DEPOT_POS = coord3d(1, 2, 0)
local STOP_POS = coord3d(10, 2, 0)
local WAYPOINT_POS = coord3d(5, 2, 0)
local WAY_END_POS = STOP_POS
local STOP_ENTRY_ID = 11
local DEPOT_ENTRY_ID = 12
local WAYPOINT_ENTRY_ID = 13

local NEEDS_REPLENISHMENT = case_name == "auto-needs" || case_name == "conditional-needs" || case_name == "forced"
local CONDITIONAL = case_name == "conditional-needs" || case_name == "conditional-pass"
local FORCED = case_name == "forced"
local EXPECTS_STOP = case_name != "conditional-pass"
local STEP_LIMIT = 20000

local heartbeat_steps = 0

local fixture = {
	stage = "setup-pending",
	setup_started = false,
	completed = false,
	depot = null,
	convoy_id = 0,
	range = 0,
	steps = 0,
	saw_stop = false,
	saw_replenishing = false,
	left_depot = false,
	first_wait = 0,
	last_wait = 0,
	left_stop = false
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


function convoy_ids()
{
	local ids = []
	foreach (cnv in world.get_convoy_list())
	{
		if (cnv.is_valid())
		{
			ids.append(cnv.id)
		}
	}
	return ids
}


function find_new_convoy(before)
{
	foreach (cnv in world.get_convoy_list())
	{
		if (cnv.is_valid() && before.find(cnv.id) == null)
		{
			return cnv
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


// A powered road vehicle whose Traction Type the replenishing station accepts,
// with a non-zero descriptor range and no successor requirement. The range is
// needed because the selection reads the remaining range, not a cached test
// value.
function select_vehicle(smallest_range, accepted_traction_types)
{
	local best = null
	foreach (desc in vehicle_desc_x.get_available_vehicles(wt_road))
	{
		if (desc.get_range() == 0) { continue }
		if (desc.get_power() == 0) { continue }
		if (desc.needs_electrification()) { continue }
		if ((desc.get_traction_types() & accepted_traction_types) == 0) { continue }
		if (desc.get_successors().len() > 0) { continue }
		if (!desc.can_be_first() || !desc.can_be_last()) { continue }
		if (!smallest_range) { return desc }
		if (desc.get_range() < 10) { continue }
		if (best == null || desc.get_range() < best.get_range()) { best = desc }
	}
	return best
}


// The first station building with replenish_enable for road passengers. The
// pakset provides the StagingInn with the flag; its timeline window ends before
// the fixture date, so the fixture builds it through the generic station tool
// rather than the date-filtered helper.
function select_replenishing_station()
{
	foreach (station in building_desc_x.get_building_list(building_desc_x.station))
	{
		if (station.get_type() == building_desc_x.station && station.get_waytype() == wt_road && station.replenish_enable())
		{
			return station
		}
	}
	return null
}


function setup()
{
	local pl = player_x(0)
	local way = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(way != null, "no road way is available")) { return false }

	if (!check_tool(command_x.build_way(pl, DEPOT_POS, WAY_END_POS, way, false), "build the line")) { return false }
	local depot_desc = depot_desc_for(wt_road)
	if (!check(depot_desc != null, "no road depot is available")) { return false }
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc), "build the depot")) { return false }
	local depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(depot.is_valid(), "the depot at " + DEPOT_POS + " is not valid after building it")) { return false }
	fixture.depot = depot

	local station = select_replenishing_station()
	if (!check(station != null, "no road station building with replenish_enable is present in the pakset")) { return false }
	local station_built = false
	local station_error = null
	foreach (rotation in [0, 1, 2, 3])
	{
		try
		{
			local result = command_x(tool_build_station).work(pl, STOP_POS, station.get_name() + "," + rotation)
			if (result == null)
			{
				station_built = true
				break
			}
			station_error = result
		}
		catch (e)
		{
			station_error = e
		}
	}
	if (!check(station_built, "build the replenishing stop at " + STOP_POS + ": " + station_error)) { return false }
	// The fixture save predates Extended 15, so loading it enables simplified
	// maintenance. Set the mode explicitly for both kinds of case.
	if (!check(set_simplified_maintenance_for_testing(SIMPLIFIED), "set simplified maintenance to " + SIMPLIFIED)) { return false }

	local vehicle = select_vehicle(SIMPLIFIED, station.replenish_types())
	if (!check(vehicle != null, "no powered road vehicle with a non-zero range accepted by the replenishing station is available")) { return false }

	local before = convoy_ids()
	if (!check_tool(depot.append_vehicle(pl, convoy_x(0), vehicle), "put the vehicle in the depot")) { return false }
	local cnv = find_new_convoy(before)
	if (!check(cnv != null, "the convoy was not found after adding its vehicle")) { return false }
	fixture.convoy_id = cnv.id
	fixture.range = vehicle.get_range()

	if (!SIMPLIFIED)
	{
		// Full range for the pass cases, zero remaining range for the need cases.
		local distance = NEEDS_REPLENISHMENT ? fixture.range : 0
		if (!check(cnv.set_replenishment_distance_for_testing(0, distance), "set the distance since the last replenishment")) { return false }
	}
	local stop_entry = make_entry(STOP_POS, STOP_ENTRY_ID)
	stop_entry.conditional_skip = CONDITIONAL
	stop_entry.force_range_stop = FORCED
	local schedule = null
	local expected_entries = 2
	if (SIMPLIFIED)
	{
		// A legacy-style schedule with no depot entry. The waypoint keeps the
		// schedule valid without adding a second halt.
		schedule = schedule_x(wt_road, [stop_entry, make_entry(WAYPOINT_POS, WAYPOINT_ENTRY_ID)])
	}
	else
	{
		local depot_entry = make_entry(DEPOT_POS, DEPOT_ENTRY_ID)
		depot_entry.reverse = 1
		schedule = schedule_x(wt_road, [stop_entry, depot_entry])
	}
	if (!check_tool(cnv.change_schedule(pl, schedule), "commit the convoy schedule")) { return false }
	local back = cnv.get_schedule()
	if (!check(back != null && back.entries.len() == expected_entries,
		"the committed schedule has " + (back == null ? 0 : back.entries.len()) + " entries, expected " + expected_entries)) { return false }
	if (!check(back.entries[0].force_range_stop == FORCED, "the stop entry's force_range_stop flag is not " + FORCED)) { return false }
	if (!check(back.entries[0].conditional_skip == CONDITIONAL, "the stop entry's conditional_skip flag is not " + CONDITIONAL)) { return false }

	if (!check_tool(depot.start_convoy(pl, cnv), "start the convoy")) { return false }

	if (SIMPLIFIED)
	{
		// Start the first leg with half the range left. The depot departure
		// refuels the consist; this setting makes the first halt the point
		// that must restore the range.
		local distance = fixture.range - (fixture.range / 2)
		if (!check(cnv.set_replenishment_distance_for_testing(0, distance), "set the distance since the last replenishment")) { return false }
	}

	fixture.stage = "observing"
	return true
}


function at_stop(pos)
{
	return pos.y == STOP_POS.y && pos.x >= STOP_POS.x - 1 && pos.x <= STOP_POS.x
}


function observe()
{
	++fixture.steps
	if (fixture.steps > STEP_LIMIT)
	{
		fail("the convoy did not complete its stop within " + STEP_LIMIT + " observation steps")
		return
	}

	local cnv = convoy_x(fixture.convoy_id)
	if (!cnv.is_valid())
	{
		fail("the convoy disappeared")
		return
	}
	local this_at_stop = at_stop(cnv.get_pos())

	if (SIMPLIFIED)
	{
		local state = cnv.get_state()
		if (state == convoy_state_replenishing)
		{
			fail("the convoy entered REPLENISHING at a halt in simplified maintenance mode")
			return
		}
		if (state == convoy_state_out_of_range)
		{
			fail("the convoy entered OUT_OF_RANGE before reaching the first halt")
			return
		}
		if (!fixture.left_depot)
		{
			if (state == convoy_state_initial)
			{
				return
			}
			fixture.left_depot = true
		}
		if (state == convoy_state_initial || state == convoy_state_maintenance || state == convoy_state_overhaul)
		{
			fail("the convoy reached a depot state in simplified maintenance mode: " + state)
			return
		}
		if (this_at_stop && state != convoy_state_driving)
		{
			if (!check(cnv.get_min_remaining_range() == fixture.range,
				"the first halt did not restore the range: " + cnv.get_min_remaining_range() + " km of " + fixture.range + " km remain"))
			{
				return
			}
			pass()
		}
		return
	}

	// A conditional stop with no replenishment need is skipped before the
	// convoy reaches it. The schedule cursor advances to the depot entry.
	if (!EXPECTS_STOP && !fixture.saw_stop && cnv.get_current_stop() == 1)
	{
		pass()
		return
	}

	if (this_at_stop)
	{
		fixture.saw_stop = true
		if (cnv.get_state() == convoy_state_replenishing)
		{
			fixture.saw_replenishing = true
			local wait = cnv.get_service_wait_ticks()
			if (fixture.first_wait == 0)
			{
				fixture.first_wait = wait
				fixture.last_wait = wait
				if (!check(wait > 0, "the convoy entered REPLENISHING with a service wait of " + wait + " ticks"))
				{
					return
				}
			}
			else
			{
				if (!check(wait >= 0, "the convoy is in REPLENISHING but reports no service wait"))
				{
					return
				}
				if (!check(wait <= fixture.last_wait, "the remaining replenishment wait rose from " + fixture.last_wait + " to " + wait + " ticks"))
				{
					return
				}
				fixture.last_wait = wait
			}
		}
	}

	if (fixture.saw_stop && !this_at_stop && !fixture.left_stop)
	{
		fixture.left_stop = true
		if (NEEDS_REPLENISHMENT)
		{
			if (!check(fixture.saw_replenishing, "the convoy left the replenishing stop without entering REPLENISHING"))
			{
				return
			}
			if (!check(fixture.first_wait > 0, "the replenishment dwell was not observed"))
			{
				return
			}
			if (!check(cnv.get_min_remaining_range() == fixture.range, "the convoy left the stop with remaining range " + cnv.get_min_remaining_range() + " km, expected its full range of " + fixture.range + " km"))
			{
				return
			}
		}
		else if (!check(!fixture.saw_replenishing, "the convoy replenished at a stop when its full range made that unnecessary"))
		{
			return
		}
		pass()
	}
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
	local msg = ttext("Replenishment runtime case {name}: {stage}")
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
		print("RUNTIME CASE " + case_name + ": setup complete; convoy " + fixture.convoy_id + " created")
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
