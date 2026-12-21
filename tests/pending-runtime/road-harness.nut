//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Road-vehicle operations runtime cases: same-tile following (queue), a vehicle
// passing a loading vehicle at a through stop, terminal stand capacity, a
// tractor and trailer exchange at a stop, and loose-stock replenishment at a
// halt. The trailer exchange runs the trailer-swap case (two trailer types) and
// the trailer-swap-same-type case (one trailer type with the Replace Flag). The
// replenishment case is horse-replenish.
//
// Terms used by these cases: the laid-over pool of a halt is the loose stock
// that the halt stores for consist orders (haltestelle_t::get_laid_over_list()),
// where loose stock is a vehicle whose travel is no longer part of a running
// Convoy. The Replace Flag is the per-slot setting
// consist_order_element_t::replace: it directs the position to be filled from the
// consist's other vehicles and the halt's laid-over pool instead of keeping the
// vehicle already in that position. The subject of a case is the Convoy whose
// vehicle performs the operation under test; the donor is the Convoy that leaves
// a vehicle in the pool before the subject arrives. A replenishment point is a
// depot or a halt with a matching replenishment facility (a building whose
// descriptor has building_desc_t::replenish_enable for the halt's waytype), and
// a halt refreshes loose stock that has been loose there for the vehicle's
// replenishment duration when a Convoy first visits it
// (haltestelle_t::refresh_loose_stock_replenishment()).
//
// A case selects itself by setting ::case_kind before including this file. The
// runner scripts/run-pending-runtime-tests.sh stages the case's scenario.nut,
// this file and empty-16x16.sve in the pakset scenario directory and runs one
// game process per case, so every case starts from the empty world.
//

map.file = "empty-16x16.sve"

scenario.short_description = "Road vehicle operations runtime case: " + ::case_kind
scenario.author = "Simutrans-Extended automated tests"
scenario.version = "0.1"

local case_name = ::case_kind

local DEPOT_POS = coord3d(1, 2, 0)
local ROAD_END = coord3d(12, 2, 0)
local MID_STOP = coord3d(10, 2, 0)
local STOP_POS = coord3d(5, 2, 0)
local TERMINAL_ROAD_END = coord3d(7, 2, 0)
local TERMINAL_CHOOSE_SIGN = coord3d(6, 2, 0)
local THROUGH_CHOOSE_SIGN = coord3d(4, 2, 0)
local REVERSE_WEST_STOP = coord3d(3, 2, 0)
local REVERSE_EAST_STOP = coord3d(7, 2, 0)
local REVERSE_EAST_DEPOT = coord3d(12, 2, 0)

// The moving-gap case uses a short road so that the follower meets the leader
// near the end of its route, where road overtaking is refused.
local GAP_ROAD_END = coord3d(14, 2, 0)
local GAP_MID_STOP = coord3d(12, 2, 0)

// The overtake case needs a long straight so that the faster vehicle catches
// the slower one well before the end of the route.
local LONG_ROAD_END = coord3d(14, 2, 0)
local LONG_MID_STOP = coord3d(12, 2, 0)

// The junction case uses an east-west trunk at y = 5 and a north branch at x = 7.
local JUNCTION_TRUNK_END = coord3d(14, 5, 0)
local JUNCTION_POS = coord3d(7, 5, 0)
local JUNCTION_BRANCH_END = coord3d(7, 1, 0)
local JUNCTION_DEPOT_POS = coord3d(1, 5, 0)
local JUNCTION_SECOND_STOP = coord3d(3, 5, 0)

// The crossroads case uses an east-west road at y = 5 and a north-south road at
// x = 7. Each arm ends in a depot, with a return stop inside it.
local CROSSROADS_POS = coord3d(7, 5, 0)
local CROSSROADS_WEST_END = coord3d(1, 5, 0)
local CROSSROADS_EAST_END = coord3d(14, 5, 0)
local CROSSROADS_NORTH_END = coord3d(7, 1, 0)
local CROSSROADS_SOUTH_END = coord3d(7, 9, 0)
local CROSSROADS_WEST_DEPOT = coord3d(1, 5, 0)
local CROSSROADS_EAST_DEPOT = coord3d(14, 5, 0)
local CROSSROADS_NORTH_DEPOT = coord3d(7, 1, 0)
local CROSSROADS_SOUTH_DEPOT = coord3d(7, 9, 0)
local CROSSROADS_WEST_STOP = coord3d(3, 5, 0)
local CROSSROADS_EAST_STOP = coord3d(12, 5, 0)
local CROSSROADS_NORTH_STOP = coord3d(7, 3, 0)
local CROSSROADS_SOUTH_STOP = coord3d(7, 7, 0)

// The junction-curve case has two adjacent junctions. Junction A at (5,5) is
// entered from the south by the first convoy, which turns east towards
// junction B at (6,5). B's east arm leads into a bend at (7,5) whose other arm
// runs south. The second convoy starts south of the bend and runs north
// through it, then west through B and A. The approaches to A and to the bend
// are both four tiles, so the two convoys reach the junction entries at about
// the same time and each one's exit tile then holds the other one.
local CURVE_A = coord3d(5, 5, 0)
local CURVE_B = coord3d(6, 5, 0)
local CURVE_BEND = coord3d(7, 5, 0)
local CURVE_WEST_END = coord3d(2, 5, 0)
local CURVE_B_NORTH_END = coord3d(6, 3, 0)
local CURVE_A_SOUTH_DEPOT = coord3d(5, 9, 0)
local CURVE_C_SOUTH_DEPOT = coord3d(7, 9, 0)
local CURVE_SOUTH_STOP = coord3d(7, 7, 0)

// The through-pass-oncoming case uses a two-way road between two depots, with
// a through stop in the middle, a second stop west of it for the westbound
// stream's first entry, and a terminal on a branch at each end.
local ONCOMING_ROAD_WEST = coord3d(1, 2, 0)
local ONCOMING_ROAD_EAST = coord3d(14, 2, 0)
local ONCOMING_STOP = coord3d(5, 2, 0)
local ONCOMING_WEST_STOP = coord3d(2, 2, 0)
local ONCOMING_EAST_BRANCH = coord3d(12, 2, 0)
local ONCOMING_EAST_TERMINAL = coord3d(12, 0, 0)
local ONCOMING_WEST_BRANCH = coord3d(3, 2, 0)
local ONCOMING_WEST_TERMINAL = coord3d(3, 0, 0)
local ONCOMING_STREAM_CONVOYS = 10

// Vehicle steps per carunit and per tile, from simunits.h. A vehicle
// descriptor's length is in carunits; a tile boundary is at the tile's step
// count, which is 256 on a straight tile.
local VEHICLE_STEPS_PER_CARUNIT = 16
local VEHICLE_STEPS_PER_TILE = 256

// The road replenishment case leaves a horse at the halt's laid-over pool long
// enough for its replenishment duration, then offers it to a collector whose
// second order slot carries the Replace Flag. The halt's replenishment facility
// is the StagingInn, a road station building that has replenish_enable() for the
// road waytype. The pool stand is a terminal on a short branch beside the
// collector's stop, so the loose horse does not stand on the collector's travel
// lane; the two stops merge into one halt.
local REPLENISH_STOP = coord3d(7, 2, 0)
local REPLENISH_POOL_STOP = coord3d(7, 3, 0)
local REPLENISH_DONOR_STOP_ENTRY_ID = 421
local REPLENISH_DONOR_DEPOT_ENTRY_ID = 422
local REPLENISH_STOP_ENTRY_ID = 431
local REPLENISH_DEPOT_ENTRY_ID = 432
// vehicle_desc_t::get_replenishment_seconds() is not readable from a script, so
// the case waits one and an eighth world months, which exceeds the measured
// replenishment duration of the fixture stock (road-horse-pony-single on
// pak128.Britain-Ex replenishes for 983,404 ticks, measured with a forced range
// stop at a StagingInn halt). The progress line records the bound.
local REPLENISH_WAIT_MONTHS_NUMERATOR = 9
local REPLENISH_WAIT_MONTHS_DENOMINATOR = 8

// A through stop for the trailer-swap case's start and swap halts. The donor's
// stand is a terminal on a short branch beside the swap stop, so the trailer it
// releases does not stand on the swap stop's travel lane; the two stops merge
// into one halt, so the released trailer is in the swap stop's laid-over pool.
local SWAP_START_STOP = coord3d(3, 2, 0)
local SWAP_STOP = coord3d(7, 2, 0)
local SWAP_POOL_STOP = coord3d(7, 3, 0)
local SWAP_DEST = coord3d(12, 2, 0)
local SWAP_START_ENTRY_ID = 401
local SWAP_OUT_ENTRY_ID = 402
local SWAP_DEST_ENTRY_ID = 403
local SWAP_BACK_ENTRY_ID = 404
local SWAP_DEPOT_ENTRY_ID = 405
local SWAP_DONOR_STOP_ENTRY_ID = 411
local SWAP_DONOR_DEPOT_ENTRY_ID = 412

// The fixture pakset, pak128.Britain-Ex, sets meters_per_tile to 125. The
// moving-gap lower bound is expressed at that scale; the road group is run
// against that pakset only.
local FIXTURE_METERS_PER_TILE = 125

local heartbeat_steps = 0

local fixture = {
	phase = "waiting-for-setup",
	setup_started = false,
	completed = false,
	depot = null,
	second_depot = null,
	convoys = [],
	started = [],
	observations = 0,
	saw_same_tile = false,
	max_on_stop_tile = 0,
	arrived_at_terminal = {},
	second_started = false,
	leading_at_end = false,
	following_at_end = false,
	// moving-gap
	saw_moving_pair = false,
	min_gap_seen = -1,
	min_gap_speed = 0,
	same_tile_observations = 0,
	// overtake
	slow_arrival = -1,
	fast_arrival = -1,
	// stop-release and terminal-turnover
	holder_cleared = false,
	// stop-wait
	stop_wait_holder_seen = false,
	stop_wait_holder_gone = false,
	stop_wait_follower_seen = false,
	stop_wait_terminal = null,
	// reverse-stop-wait
	reverse_wait_holder_reversing = false,
	reverse_wait_follower_started = false,
	reverse_wait_follower_entered = false,
	reverse_wait_follower_seen = false,
	reverse_wait_stop = null,
	reverse_wait_end = null,
	// through-choose-sign
	through_stopped = {},
	through_loading = {},
	through_left_stop = {},
	through_arrived = {},
	// reverse-through
	reversal_seen = false,
	reverse_westbound = false,
	stand_taken = false,
	holder_released_seen = false,
	fifth_started = false,
	holder_seen = false,
	four_seen = false,
	distinct_on_terminal = {},
	// through-pass-oncoming
	stream = [],
	holder_ready = false,
	stream_started = false,
	passer_started = false,
	cross_seen = false,
	holder_held = false,
	distinct_oncoming = {},
	// crossroads
	crossroads_destinations = [],
	crossroads_west_ids = [],
	crossroads_arrived = {},
	crossroads_max_on_junction = 0,
	crossroads_max_west_on_junction = 0,
	// junction-curve
	curve_destinations = [],
	curve_arrived = {},
	// trigger-wait
	trigger_seen = false,
	trigger_steps = 0,
	trigger_arrival_ticks = 0,
	trigger_wait_ticks = 0,
	trigger_left = false,
	// trailer-swap
	swap_phase = "donor",
	donor = null,
	cab = null,
	trailer_a = null,
	trailer_b = null,
	donor_release_tick = 0,
	// horse-replenish
	horse = null,
	rep_phase = "donor",
	replenish_loose_tick = 0,
	replenish_wait_ticks = 0
}


function fail(what)
{
	if (!fixture.completed)
	{
		fixture.completed = true
		print("RUNTIME CASE " + case_name + " FAIL: " + what)
		print("RUNTIME CASE " + case_name + " COMPLETE")
	}
	fixture.phase = "failed"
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
	fixture.phase = "done"
	return true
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


function pos_text(pos)
{
	return "(" + pos.x + "," + pos.y + "," + pos.z + ")"
}


function same_pos(a, b)
{
	return a.x == b.x && a.y == b.y && a.z == b.z
}


function on_depot_tile(pos)
{
	foreach (d in depot_x.get_depot_list(player_x(0), wt_road))
	{
		if (same_pos(d.get_pos(), pos))
		{
			return true
		}
	}
	return false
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


function depot_desc_for(waytype)
{
	local list = building_desc_x.get_building_list(building_desc_x.depot)
	foreach (building in list)
	{
		if (building.get_type() == building_desc_x.depot && building.get_waytype() == waytype && building.is_available(world.get_time()))
		{
			return building
		}
	}
	return null
}


function make_entry(pos, unique_entry_id, load)
{
	local entry = schedule_entry_x(pos, 0, 0)
	entry.unique_entry_id = unique_entry_id
	entry.load = load
	return entry
}


// An entry with a maximum waiting time. The shift selects the wait as
// ticks_per_world_month >> (16 - shift); a larger shift waits longer.
function make_entry_wait(pos, unique_entry_id, load, wait_shift)
{
	local entry = make_entry(pos, unique_entry_id, load)
	entry.wait = wait_shift
	return entry
}


function road_vehicle_desc()
{
	local list = vehicle_desc_x.get_available_vehicles(wt_road)
	if (list.len() == 0)
	{
		return null
	}
	return list[0]
}


// The slowest and fastest road vehicle descriptors available in the current
// era, as [slow, fast]. A single pass is used because the script VM limits the
// work per call.
function slowest_and_fastest_descriptors()
{
	local list = vehicle_desc_x.get_available_vehicles(wt_road)
	if (list.len() == 0)
	{
		return null
	}
	local slow = list[0]
	local fast = list[0]
	foreach (d in list)
	{
		if (d.get_topspeed() < slow.get_topspeed())
		{
			slow = d
		}
		if (d.get_topspeed() > fast.get_topspeed())
		{
			fast = d
		}
	}
	return [slow, fast]
}


// The number of vehicle steps that the following rule keeps clear behind a
// moving leader for a follower at @p kmh. This mirrors road_space::following_gap:
// a one-metre standstill gap plus a 1.5 s reaction distance, converted from
// millimetres with the fixture's metres per tile and rounded up.
function moving_gap_steps(kmh)
{
	local millimetres = 1000 + (kmh * 1500 * 1000) / 3600
	local millimetres_per_tile = FIXTURE_METERS_PER_TILE * 1000
	return (millimetres * 256 + millimetres_per_tile - 1) / millimetres_per_tile
}


// Builds any passenger road stop at pos, trying the available station
// descriptors and rotations. Returns true on success.
function build_any_stop(pl, pos)
{
	local stops = building_desc_x.get_available_stations(building_desc_x.station, wt_road, good_desc_x.passenger)
	if (stops.len() == 0)
	{
		return false
	}
	foreach (stop in stops)
	{
		foreach (rotation in [0, 2, 8, 1, 4])
		{
			if (command_x.build_station(pl, pos, stop, rotation) == null)
			{
				return true
			}
		}
	}
	return false
}


// Builds a stop at pos that accepts traffic in both directions (not a
// terminal). A terminal only fits a single-direction road, so it is rejected
// by building on a straight road tile that has traffic in both directions;
// this helper is used where the test needs a through stop.
function build_through_stop(pl, pos)
{
	return build_any_stop(pl, pos)
}


// Builds a terminal (a road stop building with four layouts, and therefore
// four stands) at pos. The building descriptor's layout count is exposed as
// is_terminus(), so the correct descriptor is selected rather than assumed.
function build_terminal(pl, pos)
{
	local stops = building_desc_x.get_available_stations(building_desc_x.station, wt_road, good_desc_x.passenger)
	foreach (stop in stops)
	{
		if (!stop.is_terminus())
		{
			continue
		}
		foreach (rotation in [0, 2, 8, 1, 4])
		{
			if (command_x.build_station(pl, pos, stop, rotation) == null)
			{
				return true
			}
		}
	}
	return false
}


// Creates one convoy in @p depot with one vehicle and the given schedule.
// Returns the convoy, or null after reporting a failure.
function make_convoy_at(depot, pl, desc, entries, what)
{
	local before = convoy_ids()
	if (!check_tool(depot.append_vehicle(pl, convoy_x(0), desc), "add the vehicle of " + what))
	{
		return null
	}
	local cnv = find_new_convoy(before)
	if (!check(cnv != null, "the " + what + " convoy was not found after adding its vehicle"))
	{
		return null
	}
	local schedule = schedule_x(wt_road, entries)
	if (!check_tool(cnv.change_schedule(pl, schedule), "commit the schedule of " + what))
	{
		return null
	}
	return cnv
}


function make_convoy(pl, desc, entries, what)
{
	return make_convoy_at(fixture.depot, pl, desc, entries, what)
}


function front_slot(cnv)
{
	if (!cnv.is_valid())
	{
		return null
	}
	local slots = cnv.get_vehicle_snapshot()
	if (slots.len() == 0)
	{
		return null
	}
	return slots[0]
}


function length_steps(slot)
{
	return slot.desc.get_length() * VEHICLE_STEPS_PER_CARUNIT
}


// convoi_t::REVERSING in simconvoi.h. The overlap check below compares step
// positions on the assumption that both convoys face the same way; a convoy
// reversing at a dead end does not.
local CONVOI_STATE_REVERSING = 17

// convoi_t::SHUNTING in simconvoi.h. A consist order is applied while the
// Convoy is in this state, so a case that reads the final consist waits until
// the Convoy has left the stop.
local CONVOI_STATE_SHUNTING = 29


// Asserts that a follower does not overlap the vehicle in front: a vehicle
// whose front is behind another vehicle's front must stay behind that vehicle's
// rear, both when the two fronts share a tile and when the follower is on the
// tile immediately behind the leader's tile. Vehicles on the passing lane are
// skipped: their step coordinates describe the other lane.
function check_no_overlap(leader, follower)
{
	if (leader.is_loading() || follower.is_loading() || leader.is_in_depot() || follower.is_in_depot())
	{
		// A vehicle loading at a stand is in another lateral position, and a
		// convoy in a depot is not on the road at all.
		return true
	}
	local a = front_slot(leader)
	local b = front_slot(follower)
	if (a == null || b == null || on_depot_tile(a.pos) || on_depot_tile(b.pos))
	{
		return true
	}
	if (a.reversed || b.reversed)
	{
		// A convoy that has reversed at a dead end faces the other way. The
		// step ordering below assumes that both vehicles face the same way, so
		// it cannot compare their bodies after a reversal.
		return true
	}
	if (leader.get_state() == CONVOI_STATE_REVERSING || follower.get_state() == CONVOI_STATE_REVERSING
		|| leader.is_reverse_schedule() || follower.is_reverse_schedule())
	{
		// The convoys have reversed at the route end. The former follower is
		// now the leading vehicle in the return direction, so the step
		// ordering below no longer describes this pair.
		return true
	}
	if (a.pulled_over && !b.pulled_over)
	{
		// The leader is beside the travel lane.
		return true
	}
	if (a.overtaking || b.overtaking)
	{
		// The two vehicles are in different lanes. Their step coordinates are
		// not comparable while either is on the passing lane.
		return true
	}
	// The queue and moving-gap fixtures run east, so a follower one tile west of
	// the leader is at the tile boundary behind it. The leader's rear, in the
	// follower's tile coordinates, is the tile length plus its steps, less its
	// length. The follower's front must not pass that rear.
	if (a.pos.y == b.pos.y && a.pos.z == b.pos.z && a.pos.x == b.pos.x + 1)
	{
		local rear = VEHICLE_STEPS_PER_TILE + a.steps - length_steps(a)
		if (!check(b.steps <= rear,
			"vehicle of convoy " + follower.id + " at steps " + b.steps
			+ " on " + pos_text(b.pos) + " overlaps the rear (" + rear
			+ ") of the vehicle of convoy " + leader.id + " on the next tile "
			+ pos_text(a.pos)))
		{
			return false
		}
		return true
	}
	if (!same_pos(a.pos, b.pos))
	{
		return true
	}
	if (b.steps > a.steps)
	{
		// The follower is level with or ahead of the leader; only possible
		// while overtaking.
		return true
	}
	local rear = a.steps - length_steps(a)
	if (!check(b.steps <= rear,
		"vehicle of convoy " + follower.id + " at steps " + b.steps
		+ " (state " + follower.get_state() + ")"
		+ " overlaps the rear (" + rear + ") of the vehicle of convoy " + leader.id
		+ " (state " + leader.get_state() + ")"
		+ " on " + pos_text(a.pos)))
	{
		return false
	}
	return true
}


function setup_queue(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, ROAD_END, road, true), "build the straight road"))
	{
		return false
	}
	// The destination must accept two convoys in the same direction, so it is a
	// terminal with four stands rather than a through stop with one stand on
	// each side. A second halt gives the schedule two entries.
	if (!check(build_terminal(pl, ROAD_END), "build the terminal at the road end"))
	{
		return false
	}
	if (!check(build_through_stop(pl, MID_STOP), "build the mid-road stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	local a = make_convoy(pl, desc, [make_entry(ROAD_END, 11, 0), make_entry(MID_STOP, 12, 0)], "leading")
	local b = make_convoy(pl, desc, [make_entry(ROAD_END, 13, 0), make_entry(MID_STOP, 14, 0)], "following")
	if (a == null || b == null)
	{
		return false
	}
	fixture.convoys = [a, b]
	// Start both in the same step: the following convoy has to enter the
	// depot exit tile while the leading convoy is still on it.
	if (!check_tool(fixture.depot.start_convoy(pl, a), "start the leading convoy"))
	{
		return false
	}
	if (!check_tool(fixture.depot.start_convoy(pl, b), "start the following convoy"))
	{
		return false
	}
	fixture.started = [true, true]
	return true
}


function observe_queue()
{
	if (!check_no_overlap(fixture.convoys[0], fixture.convoys[1]))
	{
		return
	}
	local a = front_slot(fixture.convoys[0])
	local b = front_slot(fixture.convoys[1])
	if (a == null || b == null)
	{
		return
	}
	if ((fixture.observations % 100) == 0)
	{
		print("RUNTIME CASE " + case_name + ": leading at " + pos_text(a.pos) + " steps " + a.steps
			+ " state " + fixture.convoys[0].get_state() + "; following at " + pos_text(b.pos)
			+ " steps " + b.steps + " state " + fixture.convoys[1].get_state())
	}
	if (same_pos(a.pos, b.pos) && !same_pos(a.pos, DEPOT_POS))
	{
		fixture.saw_same_tile = true
	}
	if (same_pos(a.pos, ROAD_END))
	{
		fixture.leading_at_end = true
	}
	if (same_pos(b.pos, ROAD_END))
	{
		fixture.following_at_end = true
	}
	if (fixture.saw_same_tile && fixture.leading_at_end && fixture.following_at_end)
	{
		print("RUNTIME CASE " + case_name + ": both convoys reached " + pos_text(ROAD_END)
			+ "; following gap held on a shared tile")
		pass()
	}
}


function setup_single_run(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, ROAD_END, road, true), "build the straight road"))
	{
		return false
	}
	if (!check(build_terminal(pl, ROAD_END), "build the terminal at the road end"))
	{
		return false
	}
	if (!check(build_through_stop(pl, MID_STOP), "build the mid-road stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	local cnv = make_convoy(pl, desc, [make_entry(ROAD_END, 71, 0), make_entry(MID_STOP, 72, 0)], "single-run")
	if (cnv == null)
	{
		return false
	}
	fixture.convoys = [cnv]
	if (!check_tool(fixture.depot.start_convoy(pl, cnv), "start the single-run convoy"))
	{
		return false
	}
	return true
}


function observe_single_run()
{
	local cnv = fixture.convoys[0]
	local slot = front_slot(cnv)
	if (slot == null)
	{
		return
	}
	if ((fixture.observations % 100) == 0)
	{
		print("RUNTIME CASE " + case_name + ": convoy at " + pos_text(slot.pos) + " steps " + slot.steps
			+ " speed " + cnv.get_speed() + " state " + cnv.get_state())
	}
	if (same_pos(slot.pos, ROAD_END))
	{
		print("RUNTIME CASE " + case_name + ": convoy reached " + pos_text(ROAD_END))
		pass()
	}
}


// A convoy waits at a stop for a departure trigger that is never sent. The
// receiver bit is set and no broadcaster sends it, so the convoy must remain in
// AWAITING_TRIGGER. Before the fix for GitHub issue 701, the first
// convoi_t::sync_step() after arrival aborted with "Wrong state 27".
// The trigger-timeout case uses the same fixture with a maximum waiting time:
// it must leave AWAITING_TRIGGER once that wait has expired and continue to the
// road end.
local TRIGGER_TIMEOUT_SHIFT = 8

function setup_trigger_wait(pl)
{
	return setup_trigger_case(pl, 0)
}

function setup_trigger_timeout(pl)
{
	return setup_trigger_case(pl, TRIGGER_TIMEOUT_SHIFT)
}

function setup_trigger_case(pl, wait_shift)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, ROAD_END, road, true), "build the straight road"))
	{
		return false
	}
	if (!check(build_terminal(pl, ROAD_END), "build the terminal at the road end"))
	{
		return false
	}
	if (!check(build_through_stop(pl, STOP_POS), "build the trigger stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	local stop_entry = make_entry_wait(STOP_POS, 71, 0, wait_shift)
	stop_entry.conditional_depart_before_wait = true
	stop_entry.condition_bitfield_receiver = 1
	local cnv = make_convoy(pl, desc, [stop_entry, make_entry(ROAD_END, 72, 0)], case_name)
	if (cnv == null)
	{
		return false
	}
	fixture.convoys = [cnv]
	if (!check_tool(fixture.depot.start_convoy(pl, cnv), "start the " + case_name + " convoy"))
	{
		return false
	}
	return true
}


function observe_trigger_wait()
{
	local cnv = fixture.convoys[0]
	if (cnv == null || !cnv.is_valid())
	{
		return
	}
	local state = cnv.get_state()
	if (!fixture.trigger_seen)
	{
		if (state == convoy_state_awaiting_trigger)
		{
			fixture.trigger_seen = true
			fixture.trigger_steps = 0
			print("RUNTIME CASE " + case_name + ": convoy is awaiting a trigger at " + pos_text(cnv.get_pos()))
			return
		}
		local slot = front_slot(cnv)
		if (slot != null && slot.pos.x > STOP_POS.x)
		{
			fail("the convoy passed the trigger stop without entering AWAITING_TRIGGER (state " + state + ")")
		}
		return
	}
	++fixture.trigger_steps
	if (state != convoy_state_awaiting_trigger)
	{
		fail("the convoy left AWAITING_TRIGGER after " + fixture.trigger_steps + " observations (state " + state + ")")
		return
	}
	if (fixture.trigger_steps >= 100)
	{
		print("RUNTIME CASE " + case_name + ": convoy remained in AWAITING_TRIGGER for " + fixture.trigger_steps + " observations")
		pass()
	}
}


// The trigger-timeout case configures a maximum wait and sends no trigger. The
// convoy must stay in AWAITING_TRIGGER until the wait from its arrival has
// expired, then leave and continue to the road end.
function observe_trigger_timeout()
{
	local cnv = fixture.convoys[0]
	if (cnv == null || !cnv.is_valid())
	{
		return
	}
	local state = cnv.get_state()
	local now = world.get_time()

	if (!fixture.trigger_seen)
	{
		if (state == convoy_state_awaiting_trigger)
		{
			fixture.trigger_seen = true
			fixture.trigger_steps = 0
			fixture.trigger_arrival_ticks = cnv.get_arrival_time()
			fixture.trigger_wait_ticks = now.ticks_per_month >> (16 - TRIGGER_TIMEOUT_SHIFT)
			print("RUNTIME CASE " + case_name + ": convoy is awaiting a trigger at " + pos_text(cnv.get_pos())
				+ "; arrival " + fixture.trigger_arrival_ticks + ", configured wait " + fixture.trigger_wait_ticks + " ticks")
			return
		}
		local slot = front_slot(cnv)
		if (slot != null && slot.pos.x > STOP_POS.x)
		{
			fail("the convoy passed the trigger stop without entering AWAITING_TRIGGER (state " + state + ")")
		}
		return
	}

	if (!fixture.trigger_left)
	{
		if (state == convoy_state_awaiting_trigger)
		{
			++fixture.trigger_steps
			if (fixture.trigger_steps > 20000)
			{
				fail("the convoy remained in AWAITING_TRIGGER for " + fixture.trigger_steps + " observations, beyond the configured wait of " + fixture.trigger_wait_ticks + " ticks")
			}
			return
		}
		local elapsed = now.ticks - fixture.trigger_arrival_ticks
		if (!check(elapsed >= fixture.trigger_wait_ticks,
			"the convoy left AWAITING_TRIGGER after " + elapsed + " ticks, before the configured " + fixture.trigger_wait_ticks + " ticks"))
		{
			return
		}
		print("RUNTIME CASE " + case_name + ": convoy left AWAITING_TRIGGER after " + elapsed
			+ " ticks (configured " + fixture.trigger_wait_ticks + ") and is in state " + state)
		fixture.trigger_left = true
		return
	}

	observe_single_run()
}


function setup_moving_gap(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, GAP_ROAD_END, road, true), "build the moving-gap road"))
	{
		return false
	}
	if (!check(build_terminal(pl, GAP_ROAD_END), "build the terminal at the moving-gap road end"))
	{
		return false
	}
	if (!check(build_through_stop(pl, GAP_MID_STOP), "build the moving-gap mid stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local descs = slowest_and_fastest_descriptors()
	if (!check(descs != null, "no road vehicle descriptor is available"))
	{
		return false
	}
	local slow = descs[0]
	local fast = descs[1]
	if (!check(fast.get_topspeed() > slow.get_topspeed(),
		"the fastest road vehicle (" + fast.get_topspeed() + " km/h) is not faster than the slowest ("
		+ slow.get_topspeed() + " km/h)"))
	{
		return false
	}
	local leader = make_convoy(pl, slow, [make_entry(GAP_ROAD_END, 81, 0), make_entry(GAP_MID_STOP, 82, 0)], "slow leader")
	local follower = make_convoy(pl, fast, [make_entry(GAP_ROAD_END, 83, 0), make_entry(GAP_MID_STOP, 84, 0)], "fast follower")
	if (leader == null || follower == null)
	{
		return false
	}
	fixture.convoys = [leader, follower]
	if (!check_tool(fixture.depot.start_convoy(pl, leader), "start the slow leader"))
	{
		return false
	}
	fixture.started = [true, false]
	return true
}


function observe_moving_gap()
{
	local leader = fixture.convoys[0]
	local follower = fixture.convoys[1]
	local a = front_slot(leader)
	local b = front_slot(follower)
	if (a == null || b == null)
	{
		return
	}
	if (!fixture.second_started)
	{
		// Give the leader a head start, then start the fast follower so that it
		// catches the leader near the end of the route, where overtaking is
		// refused.
		if (a.pos.x >= 10 && leader.get_speed() > 0)
		{
			fixture.second_started = true
			if (!check_tool(fixture.depot.start_convoy(player_x(0), follower), "start the fast follower"))
			{
				return
			}
			print("RUNTIME CASE " + case_name + ": leader at " + pos_text(a.pos) + " speed "
				+ leader.get_speed() + "; starting the fast follower")
		}
		return
	}
	// The return leg begins once both convoys have reached the terminal. The
	// overlap and gap assertions describe the eastbound following pair only;
	// after the reversal the former follower is the leading vehicle.
	if (same_pos(a.pos, GAP_ROAD_END))
	{
		fixture.leading_at_end = true
	}
	if (same_pos(b.pos, GAP_ROAD_END))
	{
		fixture.following_at_end = true
	}
	if (!(fixture.leading_at_end && fixture.following_at_end))
	{
		if (!check_no_overlap(leader, follower))
		{
			return
		}
		if (same_pos(a.pos, b.pos) && !same_pos(a.pos, GAP_ROAD_END) && !leader.is_in_depot() && !follower.is_in_depot()
			&& !b.overtaking && leader.get_speed() > 0 && follower.get_speed() > 0
			&& b.steps <= a.steps && a.steps > 0)
		{
			++fixture.same_tile_observations;
			local gap = a.steps - length_steps(a) - b.steps;
			local kmh = follower.get_speed();
			fixture.saw_moving_pair = true;
			// Give the follower a settling period: the first observation on the
			// leader's tile can be before the following-speed rule has had a
			// step to act, or while an overtake attempt is being refused.
			if (fixture.same_tile_observations > 20)
			{
				// The follower may legitimately travel faster than the leader while
				// the gap is large; the rule is about what happens when it closes.
				// Check the speed only when the gap is near the equilibrium gap at
				// the leader's speed, where the follower should have settled.
				local leader_equilibrium = moving_gap_steps(leader.get_speed());
				if (gap < leader_equilibrium * 2)
				{
					// The follower must slow down to the leader's speed rather than
					// accelerate up to its own top speed and be stopped by the position
					// cap at the next tile boundary. The earlier behaviour kept the
					// follower's calculated speed at 50-80 km/h while it was physically
					// held behind a 5 km/h leader.
					if (!check(kmh <= leader.get_speed() + 15,
						"following vehicle at " + kmh + " km/h behind a " + leader.get_speed()
						+ " km/h leader with a gap of " + gap + " steps on " + pos_text(a.pos)
						+ ", more than 15 km/h above the leader's speed"))
					{
						return
					}
				}
				if (kmh <= leader.get_speed() + 15)
				{
					// A follower travelling at the leader's speed must also have
					// settled near the equilibrium gap. A much larger gap is the
					// regression where the follower waits for room for its top speed.
					if (!check(gap <= leader_equilibrium * 2 + 8,
						"following vehicle kept " + gap + " steps behind the leader on "
						+ pos_text(a.pos) + ", more than twice the equilibrium gap of "
						+ leader_equilibrium + " steps at the leader's speed"))
					{
						return
					}
				}
			}
			if (kmh >= 25)
			{
				local required = moving_gap_steps(kmh);
				// The leader moves on between its entry check and this observation,
				// so allow a small tolerance. The earlier 1000x scaling error gave
				// a gap of a few steps at every speed.
				if (!check(gap >= required - 8,
					"moving follower at " + kmh + " km/h kept " + gap + " steps behind the leader's rear on "
					+ pos_text(a.pos) + ", below the reaction bound of " + required + " steps"))
				{
					return
				}
			}
			if (fixture.min_gap_seen < 0 || gap < fixture.min_gap_seen)
			{
				fixture.min_gap_seen = gap
				fixture.min_gap_speed = kmh
			}
		}
		else
		{
			fixture.same_tile_observations = 0
		}
	}
	if ((fixture.observations % 100) == 0)
	{
		print("RUNTIME CASE " + case_name + ": leader at " + pos_text(a.pos) + " steps " + a.steps
			+ " speed " + leader.get_speed() + "; follower at " + pos_text(b.pos) + " steps " + b.steps
			+ " speed " + follower.get_speed())
	}
	if (same_pos(a.pos, GAP_ROAD_END))
	{
		fixture.leading_at_end = true;
	}
	if (same_pos(b.pos, GAP_ROAD_END))
	{
		fixture.following_at_end = true;
	}
	if (fixture.saw_moving_pair && fixture.leading_at_end && fixture.following_at_end)
	{
		print("RUNTIME CASE " + case_name + ": both convoys reached " + pos_text(GAP_ROAD_END)
			+ "; smallest moving gap " + fixture.min_gap_seen + " steps at " + fixture.min_gap_speed + " km/h")
		pass()
	}
}


function setup_through_pass(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, ROAD_END, road, true), "build the straight road"))
	{
		return false
	}
	if (!check(build_any_stop(pl, STOP_POS), "build the through stop"))
	{
		return false
	}
	if (!check(build_terminal(pl, ROAD_END), "build the terminal at the road end"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	// The stopping vehicle waits for a full load, which never arrives on the
	// empty fixture map, so it holds the stop for the observation window. The
	// passing vehicle runs through the stop tile to the terminal.
	local stopping = make_convoy(pl, desc, [make_entry(STOP_POS, 21, 100), make_entry(MID_STOP, 22, 0)], "stopping")
	local passing = make_convoy(pl, desc, [make_entry(ROAD_END, 23, 0), make_entry(MID_STOP, 24, 0)], "passing")
	if (stopping == null || passing == null)
	{
		return false
	}
	fixture.convoys = [stopping, passing]
	if (!check_tool(fixture.depot.start_convoy(pl, stopping), "start the stopping convoy"))
	{
		return false
	}
	fixture.started = [true, false]
	return true
}


function observe_through_pass()
{
	local stopping = fixture.convoys[0]
	local passing = fixture.convoys[1]
	local a = front_slot(stopping)
	local b = front_slot(passing)
	if (a == null || b == null)
	{
		return
	}
	if (!fixture.second_started)
	{
		// Wait until the stopping vehicle is loading at the stop before
		// starting the passing vehicle.
		if (same_pos(a.pos, STOP_POS) && stopping.is_loading())
		{
			fixture.second_started = true
			if (!check_tool(fixture.depot.start_convoy(player_x(0), passing), "start the passing convoy"))
			{
				return
			}
			print("RUNTIME CASE " + case_name + ": stopping convoy is loading at " + pos_text(STOP_POS)
				+ "; starting the passing convoy")
		}
		return
	}
	if ((fixture.observations % 100) == 0)
	{
		print("RUNTIME CASE " + case_name + ": passing convoy at " + pos_text(b.pos) + " steps " + b.steps
			+ " state " + passing.get_state() + "; stopping convoy at " + pos_text(a.pos) + " steps " + a.steps
			+ " state " + stopping.get_state())
	}
	if (same_pos(a.pos, STOP_POS) && same_pos(b.pos, STOP_POS) && !same_pos(b.pos, DEPOT_POS))
	{
		fixture.saw_same_tile = true
	}
	if (fixture.saw_same_tile && !same_pos(b.pos, STOP_POS))
	{
		print("RUNTIME CASE " + case_name + ": passing convoy crossed the stop tile while the stopping convoy loaded")
		pass()
	}
}


function setup_overtake(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, LONG_ROAD_END, road, true), "build the overtake road"))
	{
		return false
	}
	if (!check(build_terminal(pl, LONG_ROAD_END), "build the terminal at the overtake road end"))
	{
		return false
	}
	if (!check(build_through_stop(pl, LONG_MID_STOP), "build the overtake mid stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local descs = slowest_and_fastest_descriptors()
	if (!check(descs != null, "no road vehicle descriptor is available"))
	{
		return false
	}
	local slow = descs[0]
	local fast = descs[1]
	if (!check(fast.get_topspeed() > slow.get_topspeed(),
		"the fastest road vehicle (" + fast.get_topspeed() + " km/h) is not faster than the slowest ("
		+ slow.get_topspeed() + " km/h)"))
	{
		return false
	}
	local slow_cnv = make_convoy(pl, slow, [make_entry(LONG_ROAD_END, 91, 0), make_entry(LONG_MID_STOP, 92, 0)], "slow vehicle")
	local fast_cnv = make_convoy(pl, fast, [make_entry(LONG_ROAD_END, 93, 0), make_entry(LONG_MID_STOP, 94, 0)], "fast vehicle")
	if (slow_cnv == null || fast_cnv == null)
	{
		return false
	}
	fixture.convoys = [slow_cnv, fast_cnv]
	if (!check_tool(fixture.depot.start_convoy(pl, slow_cnv), "start the slow vehicle"))
	{
		return false
	}
	fixture.started = [true, false]
	return true
}


function observe_overtake()
{
	local slow_cnv = fixture.convoys[0]
	local fast_cnv = fixture.convoys[1]
	local a = front_slot(slow_cnv)
	local b = front_slot(fast_cnv)
	if (a == null || b == null)
	{
		return
	}
	if (!fixture.second_started)
	{
		if (a.pos.x >= 4 && slow_cnv.get_speed() > 0)
		{
			fixture.second_started = true
			if (!check_tool(fixture.depot.start_convoy(player_x(0), fast_cnv), "start the fast vehicle"))
			{
				return
			}
			print("RUNTIME CASE " + case_name + ": slow vehicle at " + pos_text(a.pos)
				+ "; starting the fast vehicle")
		}
		return
	}
	if (fixture.fast_arrival < 0 && !b.overtaking && (b.pos.x < a.pos.x || (same_pos(a.pos, b.pos) && b.steps <= a.steps))
		&& !same_pos(a.pos, LONG_ROAD_END))
	{
		// While the fast vehicle is in the traffic lane behind the slow one, it
		// must not overlap it. While overtaking, the step coordinates describe
		// the other lane and are not comparable.
		if (!check_no_overlap(slow_cnv, fast_cnv))
		{
			return
		}
	}
	if (fixture.slow_arrival < 0 && same_pos(a.pos, LONG_ROAD_END))
	{
		fixture.slow_arrival = fixture.observations;
		print("RUNTIME CASE " + case_name + ": slow vehicle reached " + pos_text(LONG_ROAD_END)
			+ " at observation " + fixture.slow_arrival)
	}
	if (fixture.fast_arrival < 0 && same_pos(b.pos, LONG_ROAD_END))
	{
		fixture.fast_arrival = fixture.observations;
		print("RUNTIME CASE " + case_name + ": fast vehicle reached " + pos_text(LONG_ROAD_END)
			+ " at observation " + fixture.fast_arrival)
	}
	if (fixture.slow_arrival >= 0 && fixture.fast_arrival >= 0)
	{
		if (!check(fixture.fast_arrival < fixture.slow_arrival,
			"the fast vehicle reached the destination after the slow vehicle (fast " + fixture.fast_arrival
			+ ", slow " + fixture.slow_arrival + "), so it did not overtake"))
		{
			return
		}
		print("RUNTIME CASE " + case_name + ": fast vehicle overtook the slow vehicle and arrived first")
		pass()
	}
}


function setup_junction(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, JUNCTION_DEPOT_POS, JUNCTION_TRUNK_END, road, true), "build the east-west trunk"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, JUNCTION_POS, JUNCTION_BRANCH_END, road, true), "build the north branch"))
	{
		return false
	}
	if (!check(build_terminal(pl, JUNCTION_TRUNK_END), "build the trunk-end terminal"))
	{
		return false
	}
	if (!check(build_through_stop(pl, JUNCTION_SECOND_STOP), "build the second stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, JUNCTION_DEPOT_POS, depot_desc_for(wt_road)), "build the west depot"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, JUNCTION_BRANCH_END, depot_desc_for(wt_road)), "build the north depot"))
	{
		return false
	}
	fixture.depot = depot_x(JUNCTION_DEPOT_POS.x, JUNCTION_DEPOT_POS.y, JUNCTION_DEPOT_POS.z)
	fixture.second_depot = depot_x(JUNCTION_BRANCH_END.x, JUNCTION_BRANCH_END.y, JUNCTION_BRANCH_END.z)
	if (!check(fixture.depot != null && fixture.second_depot != null, "a junction depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	local from_west = make_convoy_at(fixture.depot, pl, desc,
		[make_entry(JUNCTION_TRUNK_END, 101, 0), make_entry(JUNCTION_SECOND_STOP, 102, 0)], "west convoy")
	local from_north = make_convoy_at(fixture.second_depot, pl, desc,
		[make_entry(JUNCTION_TRUNK_END, 103, 0), make_entry(JUNCTION_SECOND_STOP, 104, 0)], "north convoy")
	if (from_west == null || from_north == null)
	{
		return false
	}
	fixture.convoys = [from_west, from_north]
	if (!check_tool(fixture.depot.start_convoy(pl, from_west), "start the west convoy"))
	{
		return false
	}
	if (!check_tool(fixture.second_depot.start_convoy(pl, from_north), "start the north convoy"))
	{
		return false
	}
	fixture.started = [true, true]
	return true
}


function observe_junction()
{
	local west = fixture.convoys[0]
	local north = fixture.convoys[1]
	local a = front_slot(west)
	local b = front_slot(north)
	if (a == null || b == null)
	{
		return
	}
	if ((fixture.observations % 100) == 0)
	{
		print("RUNTIME CASE " + case_name + ": west convoy at " + pos_text(a.pos) + " state " + west.get_state()
			+ "; north convoy at " + pos_text(b.pos) + " state " + north.get_state())
	}
	if (same_pos(a.pos, JUNCTION_TRUNK_END))
	{
		fixture.leading_at_end = true;
	}
	if (same_pos(b.pos, JUNCTION_TRUNK_END))
	{
		fixture.following_at_end = true;
	}
	if (fixture.leading_at_end && fixture.following_at_end)
	{
		print("RUNTIME CASE " + case_name + ": both convoys passed the junction and reached "
			+ pos_text(JUNCTION_TRUNK_END))
		pass()
	}
}


function setup_crossroads(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, CROSSROADS_WEST_END, CROSSROADS_EAST_END, road, true), "build the east-west road"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, CROSSROADS_NORTH_END, CROSSROADS_SOUTH_END, road, true), "build the north-south road"))
	{
		return false
	}
	if (!check(build_through_stop(pl, CROSSROADS_WEST_STOP), "build the west return stop"))
	{
		return false
	}
	if (!check(build_through_stop(pl, CROSSROADS_EAST_STOP), "build the east return stop"))
	{
		return false
	}
	if (!check(build_through_stop(pl, CROSSROADS_NORTH_STOP), "build the north return stop"))
	{
		return false
	}
	if (!check(build_through_stop(pl, CROSSROADS_SOUTH_STOP), "build the south return stop"))
	{
		return false
	}
	local depot_positions = [CROSSROADS_WEST_DEPOT, CROSSROADS_EAST_DEPOT, CROSSROADS_NORTH_DEPOT, CROSSROADS_SOUTH_DEPOT]
	local depots = []
	foreach (pos in depot_positions)
	{
		if (!check_tool(command_x.build_depot(pl, pos, depot_desc_for(wt_road)), "build a crossroads depot"))
		{
			return false
		}
		local depot = depot_x(pos.x, pos.y, pos.z)
		if (!check(depot != null, "a crossroads depot was not found after building"))
		{
			return false
		}
		depots.append(depot)
	}
	fixture.depot = depots[0]
	fixture.second_depot = depots[1]
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	// Two convoys leave the west depot in the same step. They follow the same
	// path through the junction, so they must be able to share the junction
	// tile. The other three approach from the remaining arms and must cross
	// without deadlocking against the westbound pair.
	local west_one = make_convoy_at(depots[0], pl, desc,
		[make_entry(CROSSROADS_EAST_STOP, 201, 0), make_entry(CROSSROADS_WEST_STOP, 202, 0)], "first west convoy")
	local west_two = make_convoy_at(depots[0], pl, desc,
		[make_entry(CROSSROADS_EAST_STOP, 203, 0), make_entry(CROSSROADS_WEST_STOP, 204, 0)], "second west convoy")
	local from_east = make_convoy_at(depots[1], pl, desc,
		[make_entry(CROSSROADS_WEST_STOP, 205, 0), make_entry(CROSSROADS_EAST_STOP, 206, 0)], "east convoy")
	local from_north = make_convoy_at(depots[2], pl, desc,
		[make_entry(CROSSROADS_SOUTH_STOP, 207, 0), make_entry(CROSSROADS_NORTH_STOP, 208, 0)], "north convoy")
	local from_south = make_convoy_at(depots[3], pl, desc,
		[make_entry(CROSSROADS_NORTH_STOP, 209, 0), make_entry(CROSSROADS_SOUTH_STOP, 210, 0)], "south convoy")
	if (west_one == null || west_two == null || from_east == null || from_north == null || from_south == null)
	{
		return false
	}
	fixture.convoys = [west_one, west_two, from_east, from_north, from_south]
	fixture.crossroads_destinations = [CROSSROADS_EAST_STOP, CROSSROADS_EAST_STOP,
		CROSSROADS_WEST_STOP, CROSSROADS_SOUTH_STOP, CROSSROADS_NORTH_STOP]
	fixture.crossroads_west_ids = [west_one.id, west_two.id]
	local starts = [ [depots[0], west_one], [depots[0], west_two], [depots[1], from_east],
		[depots[2], from_north], [depots[3], from_south] ]
	foreach (start in starts)
	{
		if (!check_tool(start[0].start_convoy(pl, start[1]), "start a crossroads convoy"))
		{
			return false
		}
		fixture.started.append(true)
	}
	return true
}


function observe_crossroads()
{
	local on_junction = 0
	local west_on_junction = 0
	for (local i = 0; i < fixture.convoys.len(); i++)
	{
		local slot = front_slot(fixture.convoys[i])
		if (slot == null)
		{
			continue
		}
		if (same_pos(slot.pos, CROSSROADS_POS))
		{
			on_junction++
			if (fixture.crossroads_west_ids.find(fixture.convoys[i].id) != null)
			{
				west_on_junction++
			}
		}
		if (same_pos(slot.pos, fixture.crossroads_destinations[i])
			&& !(fixture.convoys[i].id in fixture.crossroads_arrived))
		{
			fixture.crossroads_arrived[fixture.convoys[i].id] <- true
			print("RUNTIME CASE " + case_name + ": convoy " + fixture.convoys[i].id
				+ " reached " + pos_text(slot.pos))
		}
	}
	if (on_junction > fixture.crossroads_max_on_junction)
	{
		fixture.crossroads_max_on_junction = on_junction
	}
	if (west_on_junction > fixture.crossroads_max_west_on_junction)
	{
		fixture.crossroads_max_west_on_junction = west_on_junction
	}
	if ((fixture.observations % 200) == 0)
	{
		print("RUNTIME CASE " + case_name + ": on junction " + on_junction
			+ " (westbound " + west_on_junction + "), arrived " + fixture.crossroads_arrived.len()
			+ " of " + fixture.convoys.len())
	}
	if (fixture.crossroads_arrived.len() < fixture.convoys.len())
	{
		return
	}
	if (!check(fixture.crossroads_max_west_on_junction >= 2,
		"the two westbound convoys never shared the junction tile; maximum westbound on the junction was "
		+ fixture.crossroads_max_west_on_junction))
	{
		return
	}
	if (!check(fixture.crossroads_max_on_junction >= 2,
		"the junction never held more than one convoy at a time"))
	{
		return
	}
	print("RUNTIME CASE " + case_name + ": all " + fixture.convoys.len()
		+ " convoys crossed the junction; up to " + fixture.crossroads_max_on_junction
		+ " shared it, " + fixture.crossroads_max_west_on_junction + " of them westbound")
	pass()
}


function setup_junction_curve(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	// The west arm and the two junctions.
	if (!check_tool(command_x.build_way(pl, CURVE_WEST_END, CURVE_B, road, true), "build the west arm to junction B"))
	{
		return false
	}
	// The south arm of junction A.
	if (!check_tool(command_x.build_way(pl, CURVE_A, CURVE_A_SOUTH_DEPOT, road, true), "build the south arm of junction A"))
	{
		return false
	}
	// The third arm of junction B and the bend C.
	if (!check_tool(command_x.build_way(pl, CURVE_B, CURVE_B_NORTH_END, road, true), "build the north arm of junction B"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, CURVE_B, CURVE_BEND, road, true), "build the bend approach from junction B"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, CURVE_BEND, CURVE_C_SOUTH_DEPOT, road, true), "build the south road from the bend"))
	{
		return false
	}
	if (!check(build_terminal(pl, CURVE_WEST_END), "build the west terminal"))
	{
		return false
	}
	if (!check(build_through_stop(pl, CURVE_SOUTH_STOP), "build the south stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, CURVE_A_SOUTH_DEPOT, depot_desc_for(wt_road)), "build the junction A depot"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, CURVE_C_SOUTH_DEPOT, depot_desc_for(wt_road)), "build the bend depot"))
	{
		return false
	}
	fixture.depot = depot_x(CURVE_A_SOUTH_DEPOT.x, CURVE_A_SOUTH_DEPOT.y, CURVE_A_SOUTH_DEPOT.z)
	fixture.second_depot = depot_x(CURVE_C_SOUTH_DEPOT.x, CURVE_C_SOUTH_DEPOT.y, CURVE_C_SOUTH_DEPOT.z)
	if (!check(fixture.depot != null && fixture.second_depot != null, "a junction-curve depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	// The second entry of each schedule is behind the first one on the way
	// back, so the outbound leg is the path through both junctions. The case
	// finishes when the first entry is reached.
	local from_south = make_convoy_at(fixture.depot, pl, desc,
		[make_entry(CURVE_SOUTH_STOP, 301, 0), make_entry(CURVE_B, 302, 0)], "junction convoy")
	local through_bend = make_convoy_at(fixture.second_depot, pl, desc,
		[make_entry(CURVE_WEST_END, 303, 0), make_entry(CURVE_BEND, 304, 0)], "bend convoy")
	if (from_south == null || through_bend == null)
	{
		return false
	}
	fixture.convoys = [from_south, through_bend]
	fixture.curve_destinations = [CURVE_SOUTH_STOP, CURVE_WEST_END]
	if (!check_tool(fixture.depot.start_convoy(pl, from_south), "start the junction convoy"))
	{
		return false
	}
	if (!check_tool(fixture.second_depot.start_convoy(pl, through_bend), "start the bend convoy"))
	{
		return false
	}
	fixture.started = [true, true]
	return true
}


function observe_junction_curve()
{
	for (local i = 0; i < fixture.convoys.len(); i++)
	{
		local slot = front_slot(fixture.convoys[i])
		if (slot == null)
		{
			continue
		}
		if (same_pos(slot.pos, fixture.curve_destinations[i])
			&& !(fixture.convoys[i].id in fixture.curve_arrived))
		{
			fixture.curve_arrived[fixture.convoys[i].id] <- true
			print("RUNTIME CASE " + case_name + ": convoy " + fixture.convoys[i].id
				+ " reached " + pos_text(slot.pos))
		}
	}
	if ((fixture.observations % 200) == 0)
	{
		local a = front_slot(fixture.convoys[0])
		local b = front_slot(fixture.convoys[1])
		if (a != null && b != null)
		{
			print("RUNTIME CASE " + case_name + ": junction convoy at " + pos_text(a.pos)
				+ " speed " + fixture.convoys[0].get_speed() + "; bend convoy at "
				+ pos_text(b.pos) + " speed " + fixture.convoys[1].get_speed()
				+ "; arrived " + fixture.curve_arrived.len() + " of " + fixture.convoys.len())
		}
	}
	if (fixture.curve_arrived.len() < fixture.convoys.len())
	{
		return
	}
	print("RUNTIME CASE " + case_name + ": both convoys left the adjacent junctions and reached their destinations")
	pass()
}


function setup_terminal(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, TERMINAL_ROAD_END, road, true), "build the terminal road"))
	{
		return false
	}
	// Only a terminal (a road stop building with four layouts) can be built on
	// the single-direction dead end, so a successful build identifies one.
	if (!check(build_terminal(pl, TERMINAL_ROAD_END), "build the terminal on the dead end"))
	{
		return false
	}
	if (!check(build_through_stop(pl, STOP_POS), "build the second stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	for (local i = 0; i < 5; i++)
	{
		local cnv = make_convoy(pl, desc, [make_entry(TERMINAL_ROAD_END, 31 + i, 100), make_entry(STOP_POS, 41 + i, 0)], "terminal convoy " + (i + 1))
		if (cnv == null)
		{
			return false
		}
		fixture.convoys.append(cnv)
	}
	foreach (cnv in fixture.convoys)
	{
		if (!check_tool(fixture.depot.start_convoy(pl, cnv), "start a terminal convoy"))
		{
			return false
		}
		fixture.started.append(true)
	}
	return true
}


function observe_terminal()
{
	local on_tile = 0
	foreach (cnv in fixture.convoys)
	{
		local slot = front_slot(cnv)
		if (slot != null && same_pos(slot.pos, TERMINAL_ROAD_END))
		{
			on_tile++
			if (!(cnv.id in fixture.arrived_at_terminal))
			{
				fixture.arrived_at_terminal[cnv.id] <- true
			}
		}
	}
	if (on_tile > fixture.max_on_stop_tile)
	{
		fixture.max_on_stop_tile = on_tile
	}
	if (!check(on_tile <= 4, on_tile + " convoys are on the terminal tile, but a terminal has four stands"))
	{
		return
	}
	// Four stands must all be usable: four convoys reach the terminal, and the
	// fifth waits off the tile.
	local count = 0
	foreach (id, seen in fixture.arrived_at_terminal)
	{
		count++
	}
	if (count >= 4 && on_tile == 4)
	{
		print("RUNTIME CASE " + case_name + ": four convoys are on the terminal tile; the fifth waits; maximum seen "
			+ fixture.max_on_stop_tile)
		pass()
	}
}


// Builds a road choose sign at pos. The sign tool reduces the direction to the
// first set direction of the road it is built on in the order north, east,
// south, west, so a straight east-west road gets an eastward-facing choose
// sign, which eastbound convoys use.
function build_choose_sign(pl, pos)
{
	local signs = sign_desc_x.get_available_signs(wt_road)
	foreach (sign in signs)
	{
		if (sign.is_choose_sign())
		{
			return check_tool(command_x.build_sign_at(pl, pos, sign), "build the road choose sign")
		}
	}
	return fail("no road choose sign is available")
}


function setup_terminal_choose_sign(pl)
{
	if (!setup_terminal(pl))
	{
		return false
	}
	return build_choose_sign(pl, TERMINAL_CHOOSE_SIGN)
}


function observe_terminal_choose_sign()
{
	local on_tile = 0
	local stood = 0
	local loading = 0
	local distinct = {}
	local vehicles = ""
	foreach (cnv in fixture.convoys)
	{
		local slot = front_slot(cnv)
		if (slot == null)
		{
			continue
		}
		if (!same_pos(slot.pos, TERMINAL_ROAD_END))
		{
			continue
		}
		on_tile++
		vehicles = vehicles + " [" + cnv.id + " stand " + slot.stand_mask
			+ " state " + cnv.get_state() + " steps " + slot.steps + "]"
		if (slot.stand_mask != 0)
		{
			stood++
			distinct[slot.stand_mask] <- true
			if (cnv.is_loading())
			{
				loading++
			}
		}
	}
	if (!check(on_tile <= 4, on_tile + " convoys are on the terminal tile, but a terminal has four stands"))
	{
		return
	}
	if ((fixture.observations % 200) == 0)
	{
		print("RUNTIME CASE " + case_name + ": on tile " + on_tile + ", stood " + stood
			+ ", loading " + loading + ", distinct stands " + distinct.len() + vehicles)
	}
	if (distinct.len() == 4 && loading == 4)
	{
		// Four convoys hold four different stands at the same time, so the
		// choose sign has not reduced the terminal to one usable stand.
		print("RUNTIME CASE " + case_name + ": four convoys hold four distinct terminal stands and load through the choose sign")
		pass()
	}
}


// A choose sign before a through stop: each convoy must reserve the stop's
// stand at the sign, record the same stand again on arrival, pull over and
// load. The second convoy must wait at the sign while the first holds the
// only stand in their direction, then take the released stand.
function setup_through_choose_sign(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, TERMINAL_ROAD_END, road, true), "build the through-stop road"))
	{
		return false
	}
	if (!check(build_through_stop(pl, STOP_POS), "build the through stop"))
	{
		return false
	}
	if (!check(build_terminal(pl, TERMINAL_ROAD_END), "build the terminal beyond the stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	if (!check(build_choose_sign(pl, THROUGH_CHOOSE_SIGN), "build the choose sign before the stop"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	for (local i = 0; i < 2; i++)
	{
		local cnv = make_convoy(pl, desc,
			[make_entry_wait(STOP_POS, 171 + i, 100, 8), make_entry(TERMINAL_ROAD_END, 181 + i, 0)],
			"through-sign convoy " + (i + 1))
		if (cnv == null)
		{
			return false
		}
		fixture.convoys.append(cnv)
	}
	foreach (cnv in fixture.convoys)
	{
		if (!check_tool(fixture.depot.start_convoy(pl, cnv), "start a through-sign convoy"))
		{
			return false
		}
		fixture.started.append(true)
	}
	return true
}


function observe_through_choose_sign()
{
	local all_left = true
	local all_arrived = true
	foreach (cnv in fixture.convoys)
	{
		local slot = front_slot(cnv)
		if (slot == null)
		{
			all_left = false
			all_arrived = false
			continue
		}
		if (same_pos(slot.pos, STOP_POS) && cnv.is_loading())
		{
			fixture.through_stopped[cnv.id] <- true
			if (slot.stand_mask == 0 || !slot.pulled_over)
			{
				fail("convoy " + cnv.id + " is loading at the through stop without a recorded stand"
					+ " (stand " + slot.stand_mask + ", pulled over " + slot.pulled_over + ")")
				return
			}
			if (!(cnv.id in fixture.through_loading))
			{
				fixture.through_loading[cnv.id] <- true
				print("RUNTIME CASE " + case_name + ": convoy " + cnv.id + " holds stand "
					+ slot.stand_mask + " and is pulled over at the through stop")
			}
		}
		if ((cnv.id in fixture.through_stopped) && !same_pos(slot.pos, STOP_POS) && !on_depot_tile(slot.pos))
		{
			fixture.through_left_stop[cnv.id] <- true
		}
		if (!(cnv.id in fixture.through_left_stop))
		{
			all_left = false
		}
		if (same_pos(slot.pos, TERMINAL_ROAD_END))
		{
			fixture.through_arrived[cnv.id] <- true
		}
		if (!(cnv.id in fixture.through_arrived))
		{
			all_arrived = false
		}
	}
	if ((fixture.observations % 200) == 0)
	{
		print("RUNTIME CASE " + case_name + ": loading " + fixture.through_loading.len()
			+ ", left the stop " + fixture.through_left_stop.len()
			+ ", arrived " + fixture.through_arrived.len() + " of " + fixture.convoys.len())
	}
	if (all_left && all_arrived)
	{
		print("RUNTIME CASE " + case_name + ": both convoys held the released through-stop stand and reached the terminal")
		pass()
	}
}


function setup_stop_release(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, ROAD_END, road, true), "build the straight road"))
	{
		return false
	}
	if (!check(build_through_stop(pl, STOP_POS), "build the through stop"))
	{
		return false
	}
	if (!check(build_terminal(pl, ROAD_END), "build the terminal at the road end"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	// The holder waits for a full load and departs when its maximum wait
	// expires. The second vehicle is started only after the holder has left,
	// so that its route to the stop finds the released stand.
	local holder = make_convoy(pl, desc,
		[make_entry_wait(STOP_POS, 111, 100, 8), make_entry(ROAD_END, 112, 0)], "stand holder")
	local second = make_convoy(pl, desc,
		[make_entry(STOP_POS, 113, 100), make_entry(ROAD_END, 114, 0)], "second vehicle")
	if (holder == null || second == null)
	{
		return false
	}
	fixture.convoys = [holder, second]
	if (!check_tool(fixture.depot.start_convoy(pl, holder), "start the stand holder"))
	{
		return false
	}
	fixture.started = [true, false]
	return true
}


function observe_stop_release()
{
	local holder = fixture.convoys[0]
	local second = fixture.convoys[1]
	local a = front_slot(holder)
	local b = front_slot(second)
	if (a == null || b == null)
	{
		return
	}
	if (!fixture.holder_seen)
	{
		if (same_pos(a.pos, STOP_POS) && holder.is_loading() && a.stand_mask != 0)
		{
			fixture.holder_seen = true
			print("RUNTIME CASE " + case_name + ": holder is loading at the stand at " + pos_text(STOP_POS)
				+ " (stand mask " + a.stand_mask + ")")
		}
		return
	}
	if (!fixture.holder_cleared)
	{
		// The holder must have left the stop tile itself: while it is still on
		// the tile its stand reservation has not yet been released.
		if (!same_pos(a.pos, STOP_POS) && !holder.is_loading())
		{
			fixture.holder_cleared = true
			if (!check_tool(fixture.depot.start_convoy(player_x(0), second), "start the second vehicle after the stand was released"))
			{
				return
			}
			print("RUNTIME CASE " + case_name + ": holder left the stop; starting the second vehicle")
		}
		return
	}
	if (same_pos(b.pos, STOP_POS) && second.is_loading() && b.stand_mask != 0)
	{
		print("RUNTIME CASE " + case_name + ": second vehicle is loading at the released stand at "
			+ pos_text(STOP_POS) + " (stand mask " + b.stand_mask + ")")
		pass()
	}
}


// A holder loads at a through stop and a second convoy scheduled to stop at
// the same stop follows it. The stop has one stand for this direction, so the
// follower must wait on the tile before the stop until the holder leaves and
// then pull into the released stand. It must not enter the stop tile while the
// holder holds the stand and stop in the travel lane beside it.
function setup_stop_wait(pl)
{
	local westbound = case_name == "stop-wait-westbound"
	// The westbound variant starts at the road end and runs back to the first
	// tile, so that the holder stops at the middle of the halt tile rather than
	// at its end, and gives the terminal the dead-end tile at the far end.
	local depot_pos = westbound ? ROAD_END : DEPOT_POS
	local terminal_pos = westbound ? DEPOT_POS : ROAD_END
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, ROAD_END, road, true), "build the straight road"))
	{
		return false
	}
	if (!check(build_through_stop(pl, STOP_POS), "build the through stop"))
	{
		return false
	}
	if (!check(build_terminal(pl, terminal_pos), "build the terminal at the road end"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, depot_pos, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(depot_pos.x, depot_pos.y, depot_pos.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	// Both convoys wait for a full load, which never arrives in the empty
	// fixture world. The holder therefore keeps the stand for the maximum wait,
	// and the follower reaches the stop while the stand is still held.
	local holder = make_convoy(pl, desc,
		[make_entry_wait(STOP_POS, 211, 100, 8), make_entry(terminal_pos, 212, 0)], "stop holder")
	local follower = make_convoy(pl, desc,
		[make_entry_wait(STOP_POS, 213, 100, 8), make_entry(terminal_pos, 214, 0)], "stop follower")
	if (holder == null || follower == null)
	{
		return false
	}
	fixture.convoys = [holder, follower]
	fixture.stop_wait_terminal = terminal_pos
	// Start both in the same step. The holder leaves the depot first and takes
	// the stand; the follower is close behind it.
	if (!check_tool(fixture.depot.start_convoy(pl, holder), "start the stop holder"))
	{
		return false
	}
	if (!check_tool(fixture.depot.start_convoy(pl, follower), "start the stop follower"))
	{
		return false
	}
	fixture.started = [true, true]
	return true
}


function observe_stop_wait()
{
	local holder = fixture.convoys[0]
	local follower = fixture.convoys[1]
	local a = front_slot(holder)
	local b = front_slot(follower)
	if (a == null || b == null)
	{
		return
	}
	if (!fixture.stop_wait_holder_seen)
	{
		if (same_pos(a.pos, STOP_POS) && holder.is_loading() && a.stand_mask != 0)
		{
			fixture.stop_wait_holder_seen = true
			print("RUNTIME CASE " + case_name + ": holder is loading at the stand at "
				+ pos_text(STOP_POS) + " (stand mask " + a.stand_mask + ")")
		}
		return
	}
	if (!fixture.stop_wait_holder_gone)
	{
		if (same_pos(b.pos, STOP_POS))
		{
			print("RUNTIME CASE " + case_name + ": follower entered the stop tile while the holder held the stand"
				+ " (stand mask " + b.stand_mask + ", loading " + follower.is_loading() + ")")
			fail("the follower entered the stop tile while the holder held the stand")
			return
		}
		if (!same_pos(a.pos, STOP_POS) && !holder.is_loading())
		{
			fixture.stop_wait_holder_gone = true
			print("RUNTIME CASE " + case_name + ": holder left the stop; waiting for the follower to take the stand")
		}
		return
	}
	if (same_pos(b.pos, STOP_POS) && follower.is_loading() && b.stand_mask != 0)
	{
		if (!fixture.stop_wait_follower_seen)
		{
			fixture.stop_wait_follower_seen = true
			print("RUNTIME CASE " + case_name + ": follower is loading at the released stand at "
				+ pos_text(STOP_POS) + " (stand mask " + b.stand_mask + ")")
		}
	}
	if (fixture.stop_wait_follower_seen && same_pos(b.pos, fixture.stop_wait_terminal))
	{
		print("RUNTIME CASE " + case_name + ": follower reached "
			+ pos_text(fixture.stop_wait_terminal) + " after using the stand")
		pass()
	}
}


// A holder loads at a through stop whose schedule entry reverses, and a second
// convoy scheduled to stop at the same stop follows it. While the holder is
// loading, the follower must wait on the tile before the stop. Once the holder
// has reversed, it stands on the other side of the road, so the follower must
// enter the stop and load while the holder is still on the stop tile; it must
// not wait until the holder has left the tile in the opposite direction.
function setup_reverse_stop_wait(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, ROAD_END, road, true), "build the straight road"))
	{
		return false
	}
	if (!check(build_through_stop(pl, STOP_POS), "build the reversing stop"))
	{
		return false
	}
	if (!check(build_terminal(pl, ROAD_END), "build the terminal at the road end"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	fixture.reverse_wait_stop = STOP_POS
	fixture.reverse_wait_end = ROAD_END
	// The holder reverses at the stop and returns to the depot, so its next
	// schedule entry is the depot. The follower is created and started once the
	// holder is standing at the stop in its arrival direction, so that it
	// reaches the stop while the holder is still there and the two do not
	// compete for the depot exit.
	local stop_entry = make_entry_wait(STOP_POS, 311, 100, 9)
	stop_entry.reverse = 1
	local holder = make_convoy(pl, desc,
		[stop_entry, make_entry(DEPOT_POS, 312, 0)], "reversing holder")
	if (holder == null)
	{
		return false
	}
	fixture.convoys = [holder]
	if (!check_tool(fixture.depot.start_convoy(pl, holder), "start the reversing holder"))
	{
		return false
	}
	fixture.started = [true]
	return true
}


function observe_reverse_stop_wait()
{
	local holder = fixture.convoys[0]
	local a = front_slot(holder)
	if (a == null)
	{
		if ((fixture.observations % 200) == 0)
		{
			print("RUNTIME CASE " + case_name + ": holder has no front slot")
		}
		return
	}
	if ((fixture.observations % 200) == 0)
	{
		print("RUNTIME CASE " + case_name + ": holder at " + pos_text(a.pos) + " state "
			+ holder.get_state() + " loading " + holder.is_loading() + " stand " + a.stand_mask)
	}
	if (!fixture.reverse_wait_follower_started)
	{
		// Start the follower as soon as the holder is standing at the stop in
		// its arrival direction, so that the follower reaches the stop before
		// the holder reverses.
		if (same_pos(a.pos, fixture.reverse_wait_stop) && a.stand_mask != 0
			&& holder.get_state() != CONVOI_STATE_REVERSING)
		{
			local desc = road_vehicle_desc()
			local follower = make_convoy(player_x(0), desc,
				[make_entry_wait(fixture.reverse_wait_stop, 314, 100, 8), make_entry(fixture.reverse_wait_end, 315, 0)],
				"reversing follower")
			if (follower == null)
			{
				return
			}
			print("RUNTIME CASE " + case_name + ": holder is at the stop in its arrival direction; starting the follower")
			fixture.convoys.append(follower)
			if (!check_tool(fixture.depot.start_convoy(player_x(0), follower), "start the reversing follower"))
			{
				return
			}
			fixture.reverse_wait_follower_started = true
		}
		return
	}
	local follower = fixture.convoys[1]
	local b = front_slot(follower)
	if (b == null)
	{
		return
	}
	if ((fixture.observations % 200) == 0)
	{
		print("RUNTIME CASE " + case_name + ": holder at " + pos_text(a.pos) + " state "
			+ holder.get_state() + " loading " + holder.is_loading() + " stand " + a.stand_mask
			+ "; follower at " + pos_text(b.pos) + " state " + follower.get_state()
			+ " loading " + follower.is_loading() + " stand " + b.stand_mask)
	}
	if (!fixture.reverse_wait_holder_reversing
		&& same_pos(a.pos, fixture.reverse_wait_stop) && holder.get_state() != CONVOI_STATE_REVERSING
		&& same_pos(b.pos, fixture.reverse_wait_stop))
	{
		fail("the follower entered the stop tile before the holder reversed")
		return
	}
	if (same_pos(a.pos, fixture.reverse_wait_stop) && holder.get_state() == CONVOI_STATE_REVERSING)
	{
		if (!fixture.reverse_wait_holder_reversing)
		{
			fixture.reverse_wait_holder_reversing = true
			print("RUNTIME CASE " + case_name + ": holder is reversing at the stop")
		}
	}
	if (fixture.reverse_wait_holder_reversing
		&& same_pos(a.pos, fixture.reverse_wait_stop) && same_pos(b.pos, fixture.reverse_wait_stop))
	{
		if (b.stand_mask == 0)
		{
			fail("the follower entered the stop while the holder was reversing but holds no stand")
			return
		}
		fixture.reverse_wait_follower_entered = true
		if (follower.is_loading() && !fixture.reverse_wait_follower_seen)
		{
			fixture.reverse_wait_follower_seen = true
			print("RUNTIME CASE " + case_name + ": follower is loading at the stop while the holder is still on it"
				+ " (stand mask " + b.stand_mask + ")")
		}
	}
	if (!fixture.reverse_wait_follower_entered && same_pos(b.pos, fixture.reverse_wait_stop)
		&& follower.is_loading() && b.stand_mask != 0)
	{
		fail("the follower loaded at the stop only after the holder had left it")
		return
	}
	if (fixture.reverse_wait_follower_entered && same_pos(b.pos, fixture.reverse_wait_end))
	{
		print("RUNTIME CASE " + case_name + ": follower reached " + pos_text(fixture.reverse_wait_end))
		pass()
	}
}


function setup_reverse_through(pl)
{
	local westbound = case_name == "reverse-through-westbound"
	local second_stop = westbound ? REVERSE_EAST_STOP : REVERSE_WEST_STOP
	local depot_pos = westbound ? REVERSE_EAST_DEPOT : DEPOT_POS
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, ROAD_END, road, true), "build the straight road"))
	{
		return false
	}
	if (!check(build_through_stop(pl, STOP_POS), "build the reversing stop"))
	{
		return false
	}
	if (!check(build_through_stop(pl, second_stop), "build the stop beyond the reversing stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, depot_pos, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(depot_pos.x, depot_pos.y, depot_pos.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	// The maximum wait ends the stop; no passengers are generated in the
	// empty world, so the vehicle would otherwise wait indefinitely. The wait
	// must exceed road_reverse_time_seconds (30 s) so that the loading phase
	// ends before the reversal delay; a shorter wait would send the vehicle
	// straight into REVERSING at arrival.
	local stop_entry = make_entry_wait(STOP_POS, 111, 100, 9)
	stop_entry.reverse = 1
	local cnv = make_convoy(pl, desc,
		[stop_entry, make_entry(second_stop, 112, 0)], "reversing vehicle")
	if (cnv == null)
	{
		return false
	}
	fixture.convoys = [cnv]
	fixture.reverse_westbound = westbound
	if (!check_tool(fixture.depot.start_convoy(pl, cnv), "start the reversing vehicle"))
	{
		return false
	}
	fixture.started = [true]
	return true
}


function observe_reverse_through()
{
	local cnv = fixture.convoys[0]
	local a = front_slot(cnv)
	if (a == null)
	{
		return
	}

	if (same_pos(a.pos, STOP_POS) && cnv.is_loading())
	{
		if (a.stand_mask == 0)
		{
			fail("the reversing vehicle is loading at the stop without holding its stand")
			return
		}
		if (!fixture.holder_seen)
		{
			fixture.holder_seen = true
			print("RUNTIME CASE " + case_name + ": loading at the reversing stop with stand mask "
				+ a.stand_mask)
		}
		return
	}
	// After loading, the vehicle waits at the stop for the reversal. The stand
	// must remain held while it is still on the stop tile so that it stays
	// drawn at the kerb.
	if (fixture.holder_seen && same_pos(a.pos, STOP_POS) && a.speed == 0 && !cnv.is_loading())
	{
		if (a.stand_mask == 0)
		{
			fail("the reversing vehicle lost its stand while still on the stop tile")
			return
		}
		if (!a.pulled_over)
		{
			// Following traffic, including private cars, passes a vehicle only
			// when this flag says that it is beside the travel lane.
			fail("the reversing vehicle is not reported as pulled over while waiting at its stand")
			return
		}
		if (!fixture.reversal_seen)
		{
			fixture.reversal_seen = true
			print("RUNTIME CASE " + case_name + ": holding stand " + a.stand_mask
				+ " while waiting to reverse")
		}
		return
	}
	local left_the_stop = fixture.reverse_westbound ? a.pos.x > STOP_POS.x : a.pos.x < STOP_POS.x
	if (fixture.reversal_seen && left_the_stop)
	{
		print("RUNTIME CASE " + case_name + ": reversed away from the stop at " + pos_text(a.pos))
		pass()
	}
}


function setup_terminal_turnover(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, TERMINAL_ROAD_END, road, true), "build the terminal road"))
	{
		return false
	}
	if (!check(build_terminal(pl, TERMINAL_ROAD_END), "build the terminal on the dead end"))
	{
		return false
	}
	if (!check(build_through_stop(pl, STOP_POS), "build the second stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	for (local i = 0; i < 5; i++)
	{
		local cnv = make_convoy(pl, desc,
			[make_entry_wait(TERMINAL_ROAD_END, 121 + i, 100, 10), make_entry(STOP_POS, 131 + i, 0)], "terminal convoy " + (i + 1))
		if (cnv == null)
		{
			return false
		}
		fixture.convoys.append(cnv)
	}
	// Start the first four; the fifth waits in the depot until a stand is
	// released.
	for (local i = 0; i < 4; i++)
	{
		if (!check_tool(fixture.depot.start_convoy(pl, fixture.convoys[i]), "start terminal convoy " + (i + 1)))
		{
			return false
		}
		fixture.started.append(true)
	}
	fixture.started.append(false)
	return true
}


function observe_terminal_turnover()
{
	local stood = 0
	local on_tile = 0
	for (local i = 0; i < fixture.convoys.len(); i++)
	{
		local slot = front_slot(fixture.convoys[i])
		if (slot != null && same_pos(slot.pos, TERMINAL_ROAD_END))
		{
			on_tile++
			if (slot.stand_mask != 0)
			{
				stood++
				if (!(fixture.convoys[i].id in fixture.distinct_on_terminal))
				{
					fixture.distinct_on_terminal[fixture.convoys[i].id] <- true
				}
			}
		}
	}
	if (stood > fixture.max_on_stop_tile)
	{
		fixture.max_on_stop_tile = stood
	}
	if ((fixture.observations % 200) == 0)
	{
		local text = "RUNTIME CASE " + case_name + ": on tile " + on_tile + ", stood " + stood + ":"
		for (local i = 0; i < fixture.convoys.len(); i++)
		{
			local s = front_slot(fixture.convoys[i])
			if (s != null)
			{
				text = text + " [" + i + " " + pos_text(s.pos) + " state " + fixture.convoys[i].get_state()
					+ " mask " + s.stand_mask + " speed " + fixture.convoys[i].get_speed() + "]"
			}
		}
		print(text)
	}
	if (!check(stood <= 4, stood + " convoys hold stands on the terminal tile, but a terminal has four stands"))
	{
		return
	}
	if (!fixture.four_seen)
	{
		if (stood == 4)
		{
			fixture.four_seen = true
			print("RUNTIME CASE " + case_name + ": four convoys hold the four terminal stands")
		}
		return
	}
	if (!fixture.fifth_started)
	{
		// Wait until a stand is free, then start the fifth convoy. A vehicle
		// may be on the terminal tile in the travel lane without holding a
		// stand, so the count that matters is the stood count.
		if (stood < 4)
		{
			fixture.fifth_started = true
			if (!check_tool(fixture.depot.start_convoy(player_x(0), fixture.convoys[4]), "start the fifth terminal convoy after a stand was released"))
			{
				return
			}
			print("RUNTIME CASE " + case_name + ": a stand was released; starting the fifth convoy ("
				+ on_tile + " vehicles on the tile, " + stood + " at stands)")
		}
		return
	}
	local fifth = fixture.convoys[4]
	local slot = front_slot(fifth)
	if (slot != null && same_pos(slot.pos, TERMINAL_ROAD_END) && fifth.is_loading() && slot.stand_mask != 0)
	{
		local count = 0
		foreach (id, seen in fixture.distinct_on_terminal)
		{
			count++
		}
		print("RUNTIME CASE " + case_name + ": the fifth convoy took the released stand; "
			+ count + " distinct convoys used the terminal stands, at most " + fixture.max_on_stop_tile + " at once")
		pass()
	}
}


function setup_save_reload_stand(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, ROAD_END, road, true), "build the straight road"))
	{
		return false
	}
	if (!check(build_through_stop(pl, STOP_POS), "build the through stop"))
	{
		return false
	}
	if (!check(build_terminal(pl, ROAD_END), "build the terminal at the road end"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	// The vehicle waits for a full load with a long maximum wait, so that the
	// join's save and reload happen while it still holds the stand. It departs
	// naturally after the reload and runs to the terminal.
	local holder = make_convoy(pl, desc,
		[make_entry_wait(STOP_POS, 141, 100, 12), make_entry(ROAD_END, 142, 0)], "reload holder")
	if (holder == null)
	{
		return false
	}
	fixture.convoys = [holder]
	if (!check_tool(fixture.depot.start_convoy(pl, holder), "start the reload holder"))
	{
		return false
	}
	return true
}


function observe_save_reload_stand()
{
	local cnv = fixture.convoys[0]
	local slot = front_slot(cnv)
	if (slot == null)
	{
		return
	}
	if (fixture.phase == "ready")
	{
		// Wait for resume_game() to restore the state.
		return
	}
	if (fixture.phase == "restored")
	{
		if (same_pos(slot.pos, ROAD_END))
		{
			print("RUNTIME CASE " + case_name + ": restored vehicle reached " + pos_text(ROAD_END))
			pass()
		}
		return
	}
	if (same_pos(slot.pos, STOP_POS) && cnv.is_loading() && slot.stand_mask != 0)
	{
		persistent.reload <- { kind = case_name, convoy_id = cnv.id, stand_mask = slot.stand_mask }
		fixture.phase = "ready"
		print("RUNTIME CASE " + case_name + " READY: vehicle " + cnv.id + " is loading at stand mask "
			+ slot.stand_mask + " at " + pos_text(STOP_POS))
	}
}


// Called by scenario_t::rdwr after a savegame has been loaded. The reload case
// reconstructs the vehicle from the persisted id and checks that the saved
// stand mask and pulled-over state survived the load.
function resume_game()
{
	if (case_name != "save-reload-stand")
	{
		return
	}
	if (!("reload" in persistent) || typeof(persistent.reload) != "table")
	{
		fail("the savegame holds no persisted reload state; it must be saved while the vehicle holds the stand")
		return
	}
	local state = persistent.reload
	delete persistent.reload

	fixture.setup_started = true
	fixture.phase = "restored"
	local cnv = convoy_x(state.convoy_id)
	if (!check(cnv.is_valid(), "the convoy " + state.convoy_id + " named by the persisted state is not in the loaded world"))
	{
		return
	}
	fixture.convoys = [cnv]
	local slot = front_slot(cnv)
	if (!check(slot != null && same_pos(slot.pos, STOP_POS), "the restored vehicle is not at the stop " + pos_text(STOP_POS)))
	{
		return
	}
	if (!check(slot.stand_mask == state.stand_mask,
		"the restored stand mask " + slot.stand_mask + " differs from the saved mask " + state.stand_mask))
	{
		return
	}
	if (!check(slot.pulled_over, "the restored vehicle holds a stand but is not pulled over"))
	{
		return
	}
	print("RUNTIME CASE " + case_name + " RESTORED: vehicle " + state.convoy_id + " is loading at stand mask "
		+ slot.stand_mask + " at " + pos_text(STOP_POS))
}


function setup_through_pass_oncoming(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, ONCOMING_ROAD_WEST, ONCOMING_ROAD_EAST, road, true), "build the two-way road"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, ONCOMING_EAST_BRANCH, ONCOMING_EAST_TERMINAL, road, true), "build the east terminal branch"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, ONCOMING_WEST_BRANCH, ONCOMING_WEST_TERMINAL, road, true), "build the west terminal branch"))
	{
		return false
	}
	if (!check(build_terminal(pl, ONCOMING_EAST_TERMINAL), "build the east terminal"))
	{
		return false
	}
	if (!check(build_terminal(pl, ONCOMING_WEST_TERMINAL), "build the west terminal"))
	{
		return false
	}
	if (!check(build_through_stop(pl, ONCOMING_STOP), "build the through stop"))
	{
		return false
	}
	if (!check(build_through_stop(pl, ONCOMING_WEST_STOP), "build the westbound stream stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, ONCOMING_ROAD_WEST, depot_desc_for(wt_road)), "build the eastbound depot"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, ONCOMING_ROAD_EAST, depot_desc_for(wt_road)), "build the westbound depot"))
	{
		return false
	}
	fixture.depot = depot_x(ONCOMING_ROAD_WEST.x, ONCOMING_ROAD_WEST.y, ONCOMING_ROAD_WEST.z)
	fixture.second_depot = depot_x(ONCOMING_ROAD_EAST.x, ONCOMING_ROAD_EAST.y, ONCOMING_ROAD_EAST.z)
	if (!check(fixture.depot != null && fixture.second_depot != null, "an oncoming-case depot was not found after building"))
	{
		return false
	}
	local desc = road_vehicle_desc()
	if (!check(desc != null, "no road vehicle is available"))
	{
		return false
	}
	// The holder waits for a full load, which never arrives, so it holds the
	// through stop and stays pulled over for the whole observation window.
	local holder = make_convoy_at(fixture.depot, pl, desc,
		[make_entry(ONCOMING_STOP, 151, 100), make_entry(ONCOMING_EAST_TERMINAL, 152, 0)], "eastbound holder")
	// The passer starts behind the holder and crosses the stop tile on its way
	// to the east terminal.
	local passer = make_convoy_at(fixture.depot, pl, desc,
		[make_entry(ONCOMING_EAST_TERMINAL, 153, 0), make_entry(ONCOMING_WEST_STOP, 154, 0)], "eastbound passer")
	if (holder == null || passer == null)
	{
		return false
	}
	// The westbound stream leaves the far depot, passes the through stop
	// without stopping and stows briefly at the west stop before turning to
	// the west terminal. Ten convoys give a platoon long enough to cover the
	// passer's crossing of the stop tile.
	for (local i = 0; i < ONCOMING_STREAM_CONVOYS; i++)
	{
		local cnv = make_convoy_at(fixture.second_depot, pl, desc,
			[make_entry(ONCOMING_WEST_STOP, 161 + i, 0), make_entry(ONCOMING_WEST_TERMINAL, 181 + i, 0)], "westbound stream " + (i + 1))
		if (cnv == null)
		{
			return false
		}
		fixture.stream.append(cnv)
	}
	fixture.convoys = [holder, passer]
	if (!check_tool(fixture.depot.start_convoy(pl, holder), "start the eastbound holder"))
	{
		return false
	}
	fixture.started = [true, false]
	return true
}


function observe_through_pass_oncoming()
{
	local holder = fixture.convoys[0]
	local passer = fixture.convoys[1]
	local a = front_slot(holder)
	local b = front_slot(passer)
	if (a == null || b == null)
	{
		return
	}
	if (!fixture.holder_ready)
	{
		if (same_pos(a.pos, ONCOMING_STOP) && holder.is_loading() && a.pulled_over)
		{
			fixture.holder_ready = true
			print("RUNTIME CASE " + case_name + ": holder is loading, pulled over at " + pos_text(ONCOMING_STOP))
		}
		return
	}
	if (!fixture.stream_started)
	{
		fixture.stream_started = true
		foreach (cnv in fixture.stream)
		{
			if (!check_tool(fixture.second_depot.start_convoy(player_x(0), cnv), "start a westbound stream convoy"))
			{
				return
			}
		}
		print("RUNTIME CASE " + case_name + ": westbound stream started (" + fixture.stream.len() + " convoys)")
		return
	}
	if (!fixture.passer_started)
	{
		// Start the passer when the leading westbound convoy is about to
		// reach the stop, so that the platoon covers the stop while the
		// passer crosses it. The stream travels west, so the leading convoy
		// has the smallest x among the moving convoys that have left the
		// depot.
		local lead_x = -1
		foreach (cnv in fixture.stream)
		{
			local s = front_slot(cnv)
			if (s != null && cnv.get_speed() > 0 && !on_depot_tile(s.pos)
				&& (lead_x < 0 || s.pos.x < lead_x))
			{
				lead_x = s.pos.x
			}
		}
		if (lead_x >= 0 && lead_x <= 9)
		{
			fixture.passer_started = true
			if (!check_tool(fixture.depot.start_convoy(player_x(0), passer), "start the eastbound passer"))
			{
				return
			}
			print("RUNTIME CASE " + case_name + ": westbound lead reached x " + lead_x + "; starting the eastbound passer")
		}
		return
	}
	// The holder must keep the stand and the pulled-over position while the
	// passer crosses.
	if (same_pos(b.pos, ONCOMING_STOP) && holder.is_loading() && a.pulled_over)
	{
		fixture.holder_held = true
	}
	local oncoming_here = 0
	foreach (cnv in fixture.stream)
	{
		local s = front_slot(cnv)
		if (s != null && same_pos(s.pos, ONCOMING_STOP))
		{
			if (!(cnv.id in fixture.distinct_oncoming))
			{
				fixture.distinct_oncoming[cnv.id] <- true
			}
			oncoming_here++
		}
	}
	if (same_pos(b.pos, ONCOMING_STOP))
	{
		if (b.overtaking)
		{
			fail("the eastbound passer moved into the opposite carriageway (overtaking) on the stop tile")
			return
		}
		if (oncoming_here > 0)
		{
			fixture.cross_seen = true
			if ((fixture.observations % 100) == 0 || !fixture.saw_same_tile)
			{
				print("RUNTIME CASE " + case_name + ": passer on the stop tile with " + oncoming_here
					+ " westbound convoy(s) oncoming; passer overtaking false")
			}
			fixture.saw_same_tile = true
		}
	}
	if ((fixture.observations % 200) == 0)
	{
		print("RUNTIME CASE " + case_name + ": passer at " + pos_text(b.pos) + " state " + passer.get_state()
			+ " overtaking " + b.overtaking + "; oncoming at the stop " + oncoming_here
			+ "; distinct oncoming seen " + fixture.distinct_oncoming.len())
	}
	if (same_pos(b.pos, ONCOMING_EAST_TERMINAL))
	{
		fixture.following_at_end = true
	}
	if (fixture.following_at_end)
	{
		local distinct = fixture.distinct_oncoming.len()
		if (!check(fixture.cross_seen, "the passer reached the terminal without sharing the stop tile with a westbound convoy"))
		{
			return
		}
		if (!check(fixture.holder_held, "the holder was not loading and pulled over while the passer crossed the stop"))
		{
			return
		}
		if (!check(distinct >= 3, "only " + distinct + " distinct westbound convoys were seen at the stop, so the stream was not continuous"))
		{
			return
		}
		print("RUNTIME CASE " + case_name + ": passer crossed the stop with oncoming traffic; "
			+ distinct + " distinct westbound convoys used the stop tile")
		pass()
	}
}


// A consist order whose slot at position i names descs[i]. The Replace Flag is
// set on the slot positions listed in replace_slots. The order's recipient is
// the Any setting (no recipient id and no flags), so a vehicle it releases can
// be collected by another Convoy at the same halt.
function make_road_order(descs, replace_slots)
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


// Builds one convoy whose vehicles are descs[0] (the front) onwards in depot.
function build_consist_at(depot, pl, descs, what)
{
	local before = convoy_ids()
	local cnv = null
	for (local i = 0; i < descs.len(); i++)
	{
		if (i == 0)
		{
			if (!check_tool(depot.append_vehicle(pl, convoy_x(0), descs[i]), "add the first vehicle of " + what))
			{
				return null
			}
			cnv = find_new_convoy(before)
			if (!check(cnv != null, "the " + what + " convoy was not found after adding its first vehicle"))
			{
				return null
			}
		}
		else if (!check_tool(depot.append_vehicle(pl, cnv, descs[i]), "add vehicle " + (i + 1) + " of " + what))
		{
			return null
		}
	}
	return cnv
}


// The vehicles standing loose in the laid-over pool of the halt at pos.
function pool_vehicles_at(pl, pos)
{
	local halt = halt_x.get_halt(pos, pl)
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


// A powered road vehicle that can lead and haul, and a trailer type that it can
// couple to. For the distinct-type variant the two trailers are of different
// types; for the same-type variant both are the same type, so the Replace Flag
// is what displaces the trailer already in the position.
function select_trailer_stock(distinct)
{
	local cabs = []
	local trailers = []
	foreach (desc in vehicle_desc_x.get_available_vehicles(wt_road))
	{
		if (desc.needs_electrification()) { continue }
		if (desc.get_power() > 0)
		{
			if (desc.get_total_capacity() > 0 && desc.can_be_first() && desc.can_be_last() && desc.get_successors().len() == 0)
			{
				cabs.append(desc)
			}
			continue
		}
		if (desc.can_be_last() && desc.get_total_capacity() > 0 && desc.get_successors().len() == 0)
		{
			trailers.append(desc)
		}
	}
	foreach (cab in cabs)
	{
		local first = null
		foreach (trailer in trailers)
		{
			if (!vehicle_desc_x.is_coupling_allowed(cab, trailer)) { continue }
			if (first == null)
			{
				first = trailer
				if (!distinct)
				{
					// The same-type variant uses one descriptor for both
					// trailers, so no second descriptor is needed.
					return { cab = cab, trailer_a = first, trailer_b = first }
				}
				continue
			}
			if (first.is_equal(trailer)) { continue }
			return { cab = cab, trailer_a = first, trailer_b = trailer }
		}
	}
	return null
}


// A cab arrives at the swap stop with trailer A. The swap order keeps the cab
// and takes trailer B from the stop's pool, so trailer A becomes loose. The
// destination order detaches trailer B. The cab returns to the swap stop and
// collects trailer A.
function setup_trailer_swap(pl)
{
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, SWAP_DEST, road, true), "build the trailer-swap road"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, coord3d(5, 2, 0), coord3d(5, 3, 0), road, true), "build the pool-stop branch"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, coord3d(5, 3, 0), SWAP_POOL_STOP, road, true), "build the pool-stop road"))
	{
		return false
	}
	if (!check(build_through_stop(pl, SWAP_START_STOP), "build the start stop"))
	{
		return false
	}
	if (!check(build_through_stop(pl, SWAP_STOP), "build the swap stop"))
	{
		return false
	}
	if (!check(build_terminal(pl, SWAP_POOL_STOP), "build the donor's pool stop"))
	{
		return false
	}
	if (!check(build_terminal(pl, SWAP_DEST), "build the terminal beyond the swap stop"))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local swap_halt = halt_x.get_halt(SWAP_STOP, pl)
	local pool_halt = halt_x.get_halt(SWAP_POOL_STOP, pl)
	if (!check(swap_halt != null && pool_halt != null, "the swap stop or the donor's pool stop is not a halt"))
	{
		return false
	}
	if (!check(swap_halt.id == pool_halt.id, "the donor's pool stop is not part of the swap stop's halt"))
	{
		return false
	}

	local distinct = case_name == "trailer-swap"
	local stock = select_trailer_stock(distinct)
	if (!check(stock != null,
		"no powered road vehicle and " + (distinct ? "two trailer types" : "a trailer type") + " with compatible couplings are available"))
	{
		return false
	}
	fixture.cab = stock.cab
	fixture.trailer_a = stock.trailer_a
	fixture.trailer_b = stock.trailer_b

	// The donor leaves trailer B in the pool at the swap stop. Its order keeps
	// the cab alone, so the trailer is released and the donor remains powered.
	local donor = build_consist_at(fixture.depot, pl, [stock.cab, stock.trailer_b], "donor")
	if (donor == null)
	{
		return false
	}
	local donor_stop_entry = make_entry(SWAP_POOL_STOP, SWAP_DONOR_STOP_ENTRY_ID, 0)
	local donor_depot_entry = make_entry(DEPOT_POS, SWAP_DONOR_DEPOT_ENTRY_ID, 0)
	donor_depot_entry.reverse = 1
	local donor_schedule = schedule_x(wt_road, [donor_stop_entry, donor_depot_entry])
	donor_schedule.orders.rawset(SWAP_DONOR_STOP_ENTRY_ID, make_road_order([stock.cab], []))
	if (!check_tool(donor.change_schedule(pl, donor_schedule), "commit the donor schedule"))
	{
		return false
	}
	fixture.donor = donor

	// The subject: [cab, trailer A] from the depot. It passes the start stop,
	// swaps at the swap stop, runs to the terminal, returns to the swap stop and
	// collects trailer A.
	local subject = build_consist_at(fixture.depot, pl, [stock.cab, stock.trailer_a], "subject")
	if (subject == null)
	{
		return false
	}
	fixture.convoys = [subject]
	local start_entry = make_entry(SWAP_START_STOP, SWAP_START_ENTRY_ID, 0)
	local out_entry = make_entry(SWAP_STOP, SWAP_OUT_ENTRY_ID, 0)
	local dest_entry = make_entry(SWAP_DEST, SWAP_DEST_ENTRY_ID, 0)
	dest_entry.reverse = 1
	local back_entry = make_entry(SWAP_STOP, SWAP_BACK_ENTRY_ID, 0)
	local depot_entry = make_entry(DEPOT_POS, SWAP_DEPOT_ENTRY_ID, 0)
	depot_entry.reverse = 1
	local subject_schedule = schedule_x(wt_road, [start_entry, out_entry, dest_entry, back_entry, depot_entry])
	subject_schedule.orders.rawset(SWAP_OUT_ENTRY_ID, make_road_order([stock.cab, stock.trailer_b], [1]))
	subject_schedule.orders.rawset(SWAP_DEST_ENTRY_ID, make_road_order([stock.cab], []))
	subject_schedule.orders.rawset(SWAP_BACK_ENTRY_ID, make_road_order([stock.cab, stock.trailer_a], []))
	if (!check_tool(subject.change_schedule(pl, subject_schedule), "commit the subject schedule"))
	{
		return false
	}

	if (!check_tool(fixture.depot.start_convoy(pl, donor), "start the donor"))
	{
		return false
	}
	fixture.swap_phase = "donor"
	return true
}


function observe_trailer_swap()
{
	local subject = fixture.convoys[0]
	if (subject == null || !subject.is_valid())
	{
		fail("the subject convoy disappeared")
		return
	}
	local distinct = case_name == "trailer-swap"
	if ((fixture.observations % 200) == 0)
	{
		local donor = fixture.donor
		local donor_slot = donor != null && donor.is_valid() ? front_slot(donor) : null
		local subject_slot = front_slot(subject)
		print("RUNTIME CASE " + case_name + ": phase " + fixture.swap_phase
			+ ", swap pool " + pool_vehicles_at(player_x(0), SWAP_STOP).len()
			+ ", subject " + (subject_slot == null ? "no front" : (pos_text(subject_slot.pos) + " state " + subject.get_state()
				+ " stop " + subject.get_current_stop() + " vehicles " + subject.get_vehicle_snapshot().len()))
			+ ", donor " + (donor_slot == null ? "gone" : (pos_text(donor_slot.pos) + " state " + donor.get_state())))
	}

	if (fixture.swap_phase == "donor")
	{
		local loose = pool_vehicles_at(player_x(0), SWAP_STOP)
		if (loose.len() < 1)
		{
			return
		}
		if (!check(loose.len() == 1, "the swap stop's pool holds " + loose.len() + " vehicles after the donor call, expected 1"))
		{
			return
		}
		if (!check(loose[0].desc != null && loose[0].desc.is_equal(fixture.trailer_b), "the pooled vehicle is not trailer B"))
		{
			return
		}
		if (!check(loose[0].loose_recipient_is_any, "the pooled trailer B is not available to any line or consist"))
		{
			return
		}
		fixture.donor_release_tick = loose[0].collection_loose_since
		if (!check(fixture.donor_release_tick > 0, "the pooled trailer B was not marked loose"))
		{
			return
		}
		if (!check_tool(fixture.donor.destroy(player_x(0)), "remove the donor after it released trailer B"))
		{
			return
		}
		if (!check_tool(fixture.depot.start_convoy(player_x(0), subject), "start the subject after the donor released trailer B"))
		{
			return
		}
		fixture.swap_phase = "outbound"
		return
	}

	if (fixture.swap_phase == "outbound")
	{
		// The schedule cursor advances past the start stop to the swap stop, and
		// past the swap stop when the swap order has run. The order is applied
		// while the convoy is SHUNTING, so the consist is read only after the
		// convoy has left the stop.
		local slot = front_slot(subject)
		if (slot == null || subject.get_current_stop() < 2 || same_pos(slot.pos, SWAP_STOP)
			|| subject.get_state() == CONVOI_STATE_SHUNTING)
		{
			return
		}
		local snapshot = subject.get_vehicle_snapshot()
		if (!check(snapshot.len() == 2, "the subject has " + snapshot.len() + " vehicles after the swap stop, expected 2"))
		{
			return
		}
		if (!check(snapshot[0].desc != null && snapshot[0].desc.is_equal(fixture.cab), "the cab left the swap stop without its cab at the front"))
		{
			return
		}
		if (!check(snapshot[1].desc != null && snapshot[1].desc.is_equal(fixture.trailer_b), "the subject did not take trailer B from the pool"))
		{
			return
		}
		local loose = pool_vehicles_at(player_x(0), SWAP_STOP)
		if (!check(loose.len() == 1, "the swap stop's pool holds " + loose.len() + " vehicles after the swap, expected trailer A"))
		{
			return
		}
		if (distinct)
		{
			if (!check(loose[0].desc != null && loose[0].desc.is_equal(fixture.trailer_a), "the displaced trailer in the swap stop's pool is not trailer A"))
			{
				return
			}
		}
		else if (!check(loose[0].collection_loose_since > fixture.donor_release_tick,
			"the pooled trailer became loose at tick " + loose[0].collection_loose_since
			+ ", which is not later than the donor's release at tick " + fixture.donor_release_tick
			+ ", so the subject kept trailer A instead of taking trailer B"))
		{
			return
		}
		if (!check(loose[0].loose_recipient_is_any, "the displaced trailer A is not available to any line or consist"))
		{
			return
		}
		print("RUNTIME CASE " + case_name + ": the cab swapped to trailer B and trailer A is in the swap stop's pool")
		fixture.swap_phase = "destination"
		return
	}

	if (fixture.swap_phase == "destination")
	{
		// The cursor passes the destination entry after its order has run. The
		// detached trailer stands at the terminal, so the consist is read after
		// the cab has left the terminal tile.
		local slot = front_slot(subject)
		if (slot == null || subject.get_current_stop() < 3 || same_pos(slot.pos, SWAP_DEST)
			|| subject.get_state() == CONVOI_STATE_SHUNTING)
		{
			return
		}
		local snapshot = subject.get_vehicle_snapshot()
		if (!check(snapshot.len() == 1, "the subject has " + snapshot.len() + " vehicles after the destination, expected the cab alone"))
		{
			return
		}
		if (!check(snapshot[0].desc != null && snapshot[0].desc.is_equal(fixture.cab), "the subject's remaining vehicle after the destination is not the cab"))
		{
			return
		}
		local loose = pool_vehicles_at(player_x(0), SWAP_DEST)
		if (!check(loose.len() == 1, "the destination's pool holds " + loose.len() + " vehicles after the destination call, expected trailer B"))
		{
			return
		}
		if (!check(loose[0].desc != null && loose[0].desc.is_equal(fixture.trailer_b), "the detached trailer at the destination is not trailer B"))
		{
			return
		}
		if (!check(loose[0].loose_recipient_is_any, "the detached trailer B is not available to any line or consist"))
		{
			return
		}
		print("RUNTIME CASE " + case_name + ": the cab detached trailer B at the destination")
		fixture.swap_phase = "return"
		return
	}

	if (fixture.swap_phase == "return")
	{
		// The cursor passes the return swap entry after its order has run, and
		// the consist is read after the convoy has left the stop.
		local slot = front_slot(subject)
		if (slot == null || subject.get_current_stop() < 4 || same_pos(slot.pos, SWAP_STOP)
			|| subject.get_state() == CONVOI_STATE_SHUNTING)
		{
			return
		}
		local snapshot = subject.get_vehicle_snapshot()
		if (!check(snapshot.len() == 2, "the subject has " + snapshot.len() + " vehicles after the return swap stop, expected the cab and trailer A; consist" + consist_text(subject)))
		{
			return
		}
		// The cab reversed at the destination terminal, so the return leg is
		// driven in reverse and the vehicle array is in the reversed order. The
		// case therefore asserts the vehicle set here; the array order of a
		// reversing departure is covered by the rail departure-reversal case.
		if (!check(snapshot_contains(snapshot, fixture.cab), "the cab is not in the consist after the return swap stop; consist" + consist_text(subject)))
		{
			return
		}
		if (!check(snapshot_contains(snapshot, fixture.trailer_a), "trailer A is not in the consist after the return swap stop; consist" + consist_text(subject)))
		{
			return
		}
		local loose = pool_vehicles_at(player_x(0), SWAP_STOP)
		if (!check(loose.len() == 0, "the swap stop's pool holds " + loose.len() + " vehicles after the return collection, expected none"))
		{
			return
		}
		print("RUNTIME CASE " + case_name + ": the cab collected trailer A at the return visit")
		pass()
	}
}


// A readable description of a convoy's vehicle order, for failure messages and
// progress lines. Each slot is shown as the descriptor name and whether the
// vehicle is reversed.
function consist_text(cnv)
{
	if (cnv == null || !cnv.is_valid())
	{
		return "invalid";
	}
	local text = ""
	foreach (slot in cnv.get_vehicle_snapshot())
	{
		text = text + " [" + (slot.desc != null ? slot.desc.get_name() : "null")
			+ (slot.reversed ? " reversed" : "") + " at " + pos_text(slot.pos) + " steps " + slot.steps + "]"
	}
	return text;
}


// True when desc appears in the slots of a vehicle snapshot.
function snapshot_contains(slots, desc)
{
	foreach (slot in slots)
	{
		if (slot.desc != null && slot.desc.is_equal(desc))
		{
			return true
		}
	}
	return false
}


// A powered road vehicle that can be coupled to another of its own type and has
// a non-zero range, so that it can be left tired in the laid-over pool and
// replenished there. A horse-drawn vehicle is preferred because a horse left at
// a coaching inn is the operation the case models; any qualifying vehicle is
// used if the pakset has no horse.
function select_replenish_vehicle()
{
	local fallback = null
	foreach (desc in vehicle_desc_x.get_available_vehicles(wt_road))
	{
		if (desc.get_power() == 0 || desc.get_total_capacity() != 0 || desc.get_range() == 0)
		{
			continue
		}
		if (!desc.can_be_first() || !desc.can_be_last())
		{
			continue
		}
		if (!vehicle_desc_x.is_coupling_allowed(desc, desc))
		{
			continue
		}
		if (desc.get_name().find("horse") != null)
		{
			return desc
		}
		if (fallback == null)
		{
			fallback = desc
		}
	}
	return fallback
}


// The donor leaves a tired horse in the pool at the halt. The case waits until
// the horse has stood there for longer than its replenishment duration, then
// starts the collector. The collector's second slot carries the Replace Flag,
// so it must take the replenished pool horse rather than keep its own tired
// horse. The halt refreshes loose stock on the collector's first visit to it, so
// the horse is still tired while it stands alone and fresh when the order runs.
function setup_horse_replenish(pl)
{
	// The fixture save predates Extended 15, so loading it enables simplified
	// maintenance. This case needs the normal replenishment model: the tired
	// counters must survive the donor's stop so that the released horse is still
	// tired in the pool.
	if (!check(set_simplified_maintenance_for_testing(false), "disable simplified maintenance"))
	{
		return false
	}
	local road = way_desc_x.get_available_ways(wt_road, st_flat)[0]
	if (!check(road != null, "no flat road is available"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, DEPOT_POS, coord3d(10, 2, 0), road, true), "build the replenishment road"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, coord3d(5, 2, 0), coord3d(5, 3, 0), road, true), "build the pool-stop branch"))
	{
		return false
	}
	if (!check_tool(command_x.build_way(pl, coord3d(5, 3, 0), REPLENISH_POOL_STOP, road, true), "build the pool-stop road"))
	{
		return false
	}
	if (!check(build_through_stop(pl, REPLENISH_STOP), "build the replenishment stop"))
	{
		return false
	}
	// The StagingInn is a road station building with replenish_enable(), so the
	// halt that contains it can replenish road vehicles. It is a terminus, so it
	// is built on the dead end of the branch.
	//
	// The fixture map is year 1930 and the StagingInn's last year is 1844, so the
	// station tool's script helper (command_x.build_station) refuses it as
	// retired. The halt's replenishment query does not depend on the building's
	// timeline window, so the fixture builds the descriptor through the generic
	// tool call, which has no availability gate. A pakset whose road
	// replenishment facility is available at the fixture date would not need
	// this construction.
	local inn = null
	foreach (desc in building_desc_x.get_building_list(building_desc_x.station))
	{
		if (desc.get_type() == building_desc_x.station && desc.get_waytype() == wt_road && desc.replenish_enable())
		{
			inn = desc
			break
		}
	}
	if (!check(inn != null, "no road station building with replenish_enable() is available in the pakset"))
	{
		return false
	}
	local inn_built = false
	local inn_error = null
	foreach (rotation in [0, 1, 2, 3])
	{
		try {
			command_x(tool_build_station).work(pl, REPLENISH_POOL_STOP, inn.get_name() + "," + rotation)
			inn_built = true
			break
		}
		catch (e) {
			inn_error = e
		}
	}
	if (!check(inn_built, "build the " + inn.get_name() + " replenishment stop at "
		+ pos_text(REPLENISH_POOL_STOP) + ": " + inn_error))
	{
		return false
	}
	if (!check_tool(command_x.build_depot(pl, DEPOT_POS, depot_desc_for(wt_road)), "build the road depot"))
	{
		return false
	}
	fixture.depot = depot_x(DEPOT_POS.x, DEPOT_POS.y, DEPOT_POS.z)
	if (!check(fixture.depot != null, "the road depot was not found after building"))
	{
		return false
	}
	local stop_halt = halt_x.get_halt(REPLENISH_STOP, pl)
	local pool_halt = halt_x.get_halt(REPLENISH_POOL_STOP, pl)
	if (!check(stop_halt != null && pool_halt != null, "the collector's stop or the replenishment stop is not a halt"))
	{
		return false
	}
	if (!check(stop_halt.id == pool_halt.id, "the replenishment stop is not part of the collector's halt"))
	{
		return false
	}
	if (!check(stop_halt.can_replenish(wt_road),
		"the halt at " + pos_text(REPLENISH_STOP) + " cannot replenish road vehicles after building the "
		+ inn.get_name() + " stop"))
	{
		return false
	}

	local horse = select_replenish_vehicle()
	if (!check(horse != null, "no powered road vehicle with a non-zero range that couples to itself is available"))
	{
		return false
	}
	fixture.horse = horse

	// The donor: [horse, horse]. Its order keeps the leading horse and releases
	// the other, which is set tired before the release.
	local donor = build_consist_at(fixture.depot, pl, [horse, horse], "replenishment donor")
	if (donor == null)
	{
		return false
	}
	fixture.donor = donor
	if (!check(donor.set_replenishment_distance_for_testing(0, 0), "set the donor's retained horse to a fully replenished state"))
	{
		return false
	}
	if (!check(donor.set_replenishment_distance_for_testing(1, 1), "set the donor's released horse to a tired state"))
	{
		return false
	}
	local donor_stop_entry = make_entry(REPLENISH_POOL_STOP, REPLENISH_DONOR_STOP_ENTRY_ID, 0)
	local donor_depot_entry = make_entry(DEPOT_POS, REPLENISH_DONOR_DEPOT_ENTRY_ID, 0)
	donor_depot_entry.reverse = 1
	local donor_schedule = schedule_x(wt_road, [donor_stop_entry, donor_depot_entry])
	donor_schedule.orders.rawset(REPLENISH_DONOR_STOP_ENTRY_ID, make_road_order([horse], []))
	if (!check_tool(donor.change_schedule(pl, donor_schedule), "commit the donor schedule"))
	{
		return false
	}

	// The subject: [horse, horse]. Its second slot carries the Replace Flag, so
	// the position must be refilled with the replenished pool horse.
	local subject = build_consist_at(fixture.depot, pl, [horse, horse], "replenishment subject")
	if (subject == null)
	{
		return false
	}
	fixture.convoys = [subject]
	if (!check(subject.set_replenishment_distance_for_testing(0, 0), "set the subject's leading horse to a fully replenished state"))
	{
		return false
	}
	if (!check(subject.set_replenishment_distance_for_testing(1, 1), "set the subject's trailing horse to a tired state"))
	{
		return false
	}
	local stop_entry = make_entry(REPLENISH_STOP, REPLENISH_STOP_ENTRY_ID, 0)
	local depot_entry = make_entry(DEPOT_POS, REPLENISH_DEPOT_ENTRY_ID, 0)
	depot_entry.reverse = 1
	local subject_schedule = schedule_x(wt_road, [stop_entry, depot_entry])
	subject_schedule.orders.rawset(REPLENISH_STOP_ENTRY_ID, make_road_order([horse, horse], [1]))
	if (!check_tool(subject.change_schedule(pl, subject_schedule), "commit the subject schedule"))
	{
		return false
	}

	if (!check_tool(fixture.depot.start_convoy(pl, donor), "start the donor"))
	{
		return false
	}
	fixture.rep_phase = "donor"
	return true
}


function observe_horse_replenish()
{
	local subject = fixture.convoys[0]
	if (subject == null || !subject.is_valid())
	{
		fail("the subject convoy disappeared")
		return
	}
	local horse = fixture.horse
	if ((fixture.observations % 200) == 0)
	{
		local slot = front_slot(subject)
		print("RUNTIME CASE " + case_name + ": phase " + fixture.rep_phase
			+ ", pool " + pool_vehicles_at(player_x(0), REPLENISH_STOP).len()
			+ ", subject " + (slot == null ? "no front" : (pos_text(slot.pos) + " state " + subject.get_state()
				+ " stop " + subject.get_current_stop())))
	}

	if (fixture.rep_phase == "donor")
	{
		local loose = pool_vehicles_at(player_x(0), REPLENISH_STOP)
		if (loose.len() < 1)
		{
			return
		}
		if (!check(loose.len() == 1, "the halt's pool holds " + loose.len() + " vehicles after the donor call, expected 1"))
		{
			return
		}
		if (!check(loose[0].desc != null && loose[0].desc.is_equal(horse), "the pooled vehicle is not the horse type"))
		{
			return
		}
		if (!check(loose[0].km_since_last_replenish > 0,
			"the pooled horse has " + loose[0].km_since_last_replenish + " km since replenishment, expected a tired vehicle"))
		{
			return
		}
		if (!check(loose[0].collection_loose_since > 0, "the pooled horse was not marked loose"))
		{
			return
		}
		fixture.replenish_loose_tick = loose[0].collection_loose_since
		fixture.replenish_wait_ticks = (world.get_time().ticks_per_month * REPLENISH_WAIT_MONTHS_NUMERATOR)
			/ REPLENISH_WAIT_MONTHS_DENOMINATOR
		print("RUNTIME CASE " + case_name + ": the tired horse is loose at the halt since tick "
			+ fixture.replenish_loose_tick + "; waiting " + fixture.replenish_wait_ticks + " ticks")
		if (!check_tool(fixture.donor.destroy(player_x(0)), "remove the donor after it released the horse"))
		{
			return
		}
		fixture.rep_phase = "waiting"
		return
	}

	if (fixture.rep_phase == "waiting")
	{
		local loose = pool_vehicles_at(player_x(0), REPLENISH_STOP)
		if (loose.len() != 1)
		{
			fail("the halt's pool holds " + loose.len() + " vehicles while waiting, expected the released horse")
			return
		}
		local now = world.get_time().ticks
		if (now - fixture.replenish_loose_tick < fixture.replenish_wait_ticks)
		{
			return
		}
		// The halt refreshes loose stock only when a Convoy first visits it, not
		// while the vehicle stands alone. The horse must therefore still be
		// tired at this point; if it is already fresh, the case would not
		// distinguish a visit-triggered refresh from continuous replenishment.
		if (!check(loose[0].km_since_last_replenish > 0,
			"the loose horse was replenished while it stood alone at the halt, before any Convoy visited it"))
		{
			return
		}
		print("RUNTIME CASE " + case_name + ": the horse has stood for "
			+ (now - fixture.replenish_loose_tick) + " ticks and is still tired; starting the collector")
		if (!check_tool(fixture.depot.start_convoy(player_x(0), subject), "start the collector"))
		{
			return
		}
		fixture.rep_phase = "collector"
		return
	}

	if (fixture.rep_phase == "collector")
	{
		local slot = front_slot(subject)
		if (slot == null || subject.get_current_stop() < 1 || same_pos(slot.pos, REPLENISH_STOP)
			|| subject.get_state() == CONVOI_STATE_SHUNTING)
		{
			return
		}
		local snapshot = subject.get_vehicle_snapshot()
		if (!check(snapshot.len() == 2, "the subject has " + snapshot.len() + " vehicles after the stop, expected 2"))
		{
			return
		}
		if (!check(snapshot[0].desc != null && snapshot[0].desc.is_equal(horse)
			&& snapshot[1].desc != null && snapshot[1].desc.is_equal(horse),
			"the subject's consist is not two horses after the stop; consist" + consist_text(subject)))
		{
			return
		}
		if (!check(snapshot[0].km_since_last_replenish == 0, "the subject's leading horse is not fully replenished"))
		{
			return
		}
		if (!check(snapshot[1].km_since_last_replenish == 0,
			"the replenished pool horse in the second position still has " + snapshot[1].km_since_last_replenish
			+ " km since replenishment, expected the halt to have replenished it before the Replace Flag slot ran"))
		{
			return
		}
		local loose = pool_vehicles_at(player_x(0), REPLENISH_STOP)
		if (!check(loose.len() == 1, "the halt's pool holds " + loose.len() + " vehicles after the collection, expected 1"))
		{
			return
		}
		if (!check(loose[0].desc != null && loose[0].desc.is_equal(horse), "the displaced vehicle in the pool is not the horse type"))
		{
			return
		}
		if (!check(loose[0].km_since_last_replenish > 0,
			"the displaced horse in the pool is not the subject's tired horse (it has "
			+ loose[0].km_since_last_replenish + " km since replenishment)"))
		{
			return
		}
		print("RUNTIME CASE " + case_name + ": the collector took the replenished horse and left its tired horse in the pool")
		pass()
	}
}


function build_headquarters_for_testing(pl, level)
{
	local list = building_desc_x.get_building_list(building_desc_x.headquarter)
	if (list.len() == 0)
	{
		return false
	}
	list.sort(@(a, b) a.get_headquarter_level() <=> b.get_headquarter_level())
	local builder = command_x(tool_headquarter)
	local positions = [coord3d(14, 13, 0), coord3d(13, 13, 0), coord3d(12, 13, 0), coord3d(14, 12, 0)]
	local pos = null
	foreach (candidate in positions)
	{
		if (builder.work(pl, candidate, list[0].get_name()) == null)
		{
			pos = candidate
			break
		}
	}
	if (pos == null)
	{
		return false
	}
	for (local current = 1; current < level; ++current)
	{
		if (builder.work(pl, pos, list[current].get_name()) != null)
		{
			return false
		}
	}
	return pl.get_headquarter_level() >= level
}


function setup()
{
	local pl = player_x(0)
	if (case_name == "junction" || case_name == "crossroads"
		|| case_name == "junction-curve" || case_name == "through-pass-oncoming")
	{
		if (!check(build_headquarters_for_testing(pl, 1), "build a headquarters for the multiple road depots"))
		{
			return false
		}
	}
	if (case_name == "horse-replenish")
	{
		return setup_horse_replenish(pl)
	}
	if (case_name == "trailer-swap" || case_name == "trailer-swap-same-type")
	{
		return setup_trailer_swap(pl)
	}
	if (case_name == "queue")
	{
		return setup_queue(pl)
	}
	if (case_name == "single-run")
	{
		return setup_single_run(pl)
	}
	if (case_name == "trigger-wait")
	{
		return setup_trigger_wait(pl)
	}
	if (case_name == "trigger-timeout")
	{
		return setup_trigger_timeout(pl)
	}
	if (case_name == "moving-gap")
	{
		return setup_moving_gap(pl)
	}
	if (case_name == "overtake")
	{
		return setup_overtake(pl)
	}
	if (case_name == "junction")
	{
		return setup_junction(pl)
	}
	if (case_name == "crossroads")
	{
		return setup_crossroads(pl)
	}
	if (case_name == "junction-curve")
	{
		return setup_junction_curve(pl)
	}
	if (case_name == "stop-release")
	{
		return setup_stop_release(pl)
	}
	if (case_name == "stop-wait" || case_name == "stop-wait-westbound")
	{
		return setup_stop_wait(pl)
	}
	if (case_name == "reverse-stop-wait")
	{
		return setup_reverse_stop_wait(pl)
	}
	if (case_name == "reverse-through" || case_name == "reverse-through-westbound")
	{
		return setup_reverse_through(pl)
	}
	if (case_name == "terminal-turnover")
	{
		return setup_terminal_turnover(pl)
	}
	if (case_name == "save-reload-stand")
	{
		return setup_save_reload_stand(pl)
	}
	if (case_name == "through-pass")
	{
		return setup_through_pass(pl)
	}
	if (case_name == "through-pass-oncoming")
	{
		return setup_through_pass_oncoming(pl)
	}
	if (case_name == "terminal-stands")
	{
		return setup_terminal(pl)
	}
	if (case_name == "terminal-choose-sign")
	{
		return setup_terminal_choose_sign(pl)
	}
	if (case_name == "through-choose-sign")
	{
		return setup_through_choose_sign(pl)
	}
	return fail("unknown road runtime case: " + case_name)
}


function observe()
{
	++fixture.observations
	if (fixture.observations > (case_name == "horse-replenish" ? 60000 : 20000))
	{
		fail("timed out after " + fixture.observations + " observations in phase " + fixture.phase)
		return
	}
	if (case_name == "horse-replenish")
	{
		observe_horse_replenish()
	}
	else if (case_name == "trailer-swap" || case_name == "trailer-swap-same-type")
	{
		observe_trailer_swap()
	}
	else if (case_name == "queue")
	{
		observe_queue()
	}
	else if (case_name == "single-run")
	{
		observe_single_run()
	}
	else if (case_name == "trigger-wait")
	{
		observe_trigger_wait()
	}
	else if (case_name == "trigger-timeout")
	{
		observe_trigger_timeout()
	}
	else if (case_name == "moving-gap")
	{
		observe_moving_gap()
	}
	else if (case_name == "overtake")
	{
		observe_overtake()
	}
	else if (case_name == "junction")
	{
		observe_junction()
	}
	else if (case_name == "crossroads")
	{
		observe_crossroads()
	}
	else if (case_name == "junction-curve")
	{
		observe_junction_curve()
	}
	else if (case_name == "stop-release")
	{
		observe_stop_release()
	}
	else if (case_name == "stop-wait" || case_name == "stop-wait-westbound")
	{
		observe_stop_wait()
	}
	else if (case_name == "reverse-stop-wait")
	{
		observe_reverse_stop_wait()
	}
	else if (case_name == "reverse-through" || case_name == "reverse-through-westbound")
	{
		observe_reverse_through()
	}
	else if (case_name == "terminal-turnover")
	{
		observe_terminal_turnover()
	}
	else if (case_name == "save-reload-stand")
	{
		observe_save_reload_stand()
	}
	else if (case_name == "through-pass")
	{
		observe_through_pass()
	}
	else if (case_name == "through-pass-oncoming")
	{
		observe_through_pass_oncoming()
	}
	else if (case_name == "terminal-stands")
	{
		observe_terminal()
	}
	else if (case_name == "terminal-choose-sign")
	{
		observe_terminal_choose_sign()
	}
	else if (case_name == "through-choose-sign")
	{
		observe_through_choose_sign()
	}
}


function get_goal_text(pl)
{
	return ttext("Run the selected road-vehicle operations runtime case and assert its end state.")
}


function get_info_text(pl)
{
	local msg = ttext("Road vehicle operations runtime case {name}: {phase}")
	msg.name = case_name
	msg.phase = fixture.phase
	return msg
}


function get_result_text(pl)
{
	return get_info_text(pl)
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
		fixture.phase = "observing"
		print("RUNTIME CASE " + case_name + ": setup complete")
		return 0
	}
	if (fixture.phase == "failed")
	{
		return -1
	}
	if (fixture.phase == "done")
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
	if (fixture.phase == "done")
	{
		return 100
	}
	if (fixture.phase == "failed")
	{
		return -1
	}
	return 0
}
