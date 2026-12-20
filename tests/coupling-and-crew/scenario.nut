//
// Coupling constraints and per-consist staff regression test.
//
// The synthetic pak declares coupling constraint categories and per-consist
// staff on named vehicle types. The scenario checks the descriptor reader and
// the pairing rule, builds consists in a depot to check the crew rule, and
// exercises the salary rule through the state transitions with the
// scenario-only salary test hooks, without advancing the world time.
//

map.file = "empty-16x16.sve"

function check(condition, message)
{
	if (!condition)
	{
		print("CREW-TEST FAILED: " + message)
		world.quit_game()
		throw "CREW-TEST FAILED: " + message
	}
}

function check_tool(result, what)
{
	if (result == null || result == true)
	{
		return
	}
	print("CREW-TEST FAILED: " + what + ": " + result)
	world.quit_game()
	throw "CREW-TEST FAILED: " + what + ": " + result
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

function build_rail_depot(pl)
{
	local rail = way_desc_x.get_available_ways(wt_rail, st_flat)[0]
	check(rail != null, "no rail way available")
	check_tool(command_x.build_way(pl, coord3d(1, 1, 0), coord3d(6, 1, 0), rail, false), "build rail way")

	local depot_desc = null
	local list = building_desc_x.get_building_list(building_desc_x.depot)
	foreach (building in list)
	{
		if (building.get_type() == building_desc_x.depot && building.get_waytype() == wt_rail && building.is_available(world.get_time()))
		{
			depot_desc = building
			break
		}
	}
	check(depot_desc != null, "no rail depot available")
	check_tool(command_x.build_depot(pl, coord3d(1, 1, 0), depot_desc), "build rail depot")
	local depot = depot_x(1, 1, 0)
	check(depot != null, "depot not found after building")
	return depot
}

function create_consist(depot, pl, descriptors, what)
{
	local before = convoy_ids()
	check_tool(depot.append_vehicle(pl, convoy_x(0), descriptors[0]), "add the first vehicle of the " + what)
	local cnv = find_new_convoy(before)
	check(cnv != null, "the " + what + " was not found after adding its first vehicle")
	for (local i = 1; i < descriptors.len(); i++)
	{
		check_tool(depot.append_vehicle(pl, cnv, descriptors[i]), "add vehicle " + (i + 1) + " of the " + what)
	}
	check(cnv.get_vehicles().len() == descriptors.len(), "the " + what + " has " + cnv.get_vehicles().len() + " vehicles, expected " + descriptors.len())
	return cnv
}

function sum_vehicle_staff(cnv, staff_type)
{
	local sum = 0
	local count = cnv.get_vehicles().len()
	for (local i = 0; i < count; i++)
	{
		sum += cnv.get_vehicle_staff_count(i, staff_type)
	}
	return sum
}

// The tool calls in start() suspend the script until the tool command has run.
// scenario_t::step calls this function every step and its queued call resumes
// the suspended script.
function is_scenario_completed(pl)
{
	return 0
}

function start()
{
	// --- Pak format and descriptor reader ---
	local loco = vehicle_desc_x("AI-CrewTest-Loco")
	local coach = vehicle_desc_x("AI-CrewTest-Coach")
	local coach2 = vehicle_desc_x("AI-CrewTest-Coach2")
	local senior = vehicle_desc_x("AI-CrewTest-Senior")
	local wagon = vehicle_desc_x("AI-CrewTest-Wagon")
	local aircoach = vehicle_desc_x("AI-CrewTest-AirCoach")
	local turnable = vehicle_desc_x("AI-CrewTest-Turnable")
	local doubleloco = vehicle_desc_x("AI-CrewTest-DoubleLoco")
	local distinctloco = vehicle_desc_x("AI-CrewTest-DistinctLoco")
	local pipe = vehicle_desc_x("AI-CrewTest-Pipe")

	check(loco != null && coach != null && coach2 != null && senior != null, "crew descriptor not loaded")
	check(wagon != null && aircoach != null && turnable != null, "coupling descriptor not loaded")
	check(doubleloco != null && distinctloco != null && pipe != null, "additional descriptor not loaded")

	// Version 21 coupling-tail vehicle.
	check(loco.get_drivers(0) == 1, "loco driver count was not read")
	check(loco.get_staff_hundredths(1) == 100, "loco per-vehicle staff was not read")
	check(loco.get_consist_staff(2) == 0, "loco has unexpected per-consist staff")
	check(loco.get_multiple_working_type() == 11, "loco multiple working type was not read")
	check(loco.get_coupling_mask(false, 0) == 1, "loco front provides mask was not read")
	check(loco.get_coupling_mask(false, 1) == 0, "loco front requires mask was not read")
	check(loco.get_coupling_mask(true, 0) == 1, "loco rear provides mask was not read")
	check(loco.get_coupling_mask(true, 1) == 1, "loco rear requires mask was not read")

	// Version 22 coupling- and staff-tail vehicle.
	check(coach.get_consist_staff(2) == 1, "coach per-consist staff was not read")
	check(coach.get_total_consist_staff() == 1, "coach total per-consist staff was not read")
	check(coach.get_coupling_mask(false, 0) == 3, "coach front provides mask was not read")
	check(coach.get_coupling_mask(false, 1) == 1, "coach front requires mask was not read")
	check(coach.get_coupling_mask(false, 2) == 12, "coach front requires-any mask was not read")
	check(coach.get_coupling_mask(true, 0) == 3, "coach rear provides mask was not read")
	check(senior.get_consist_staff(2) == 2, "senior per-consist staff was not read")
	check(senior.get_total_consist_staff() == 2, "senior total per-consist staff was not read")
	check(doubleloco.get_multiple_working_type() == 11 && doubleloco.get_drivers(0) == 2, "double loco declarations were not read")
	check(distinctloco.get_multiple_working_type() == 22 && distinctloco.get_drivers(0) == 2, "distinct loco declarations were not read")
	check(pipe.get_coupling_mask(false, 0) == 5, "pipe provides mask was not read")
	check(pipe.get_coupling_mask(false, 1) == 1, "pipe requires mask was not read")
	check(pipe.get_coupling_mask(false, 2) == 0, "pipe requires-any mask was not read")
	check(aircoach.get_coupling_mask(false, 1) == 9, "air coach requires mask was not read")

	// --- Pairing rule ---
	// requires_any: the coach accepts a neighbour that provides category 2 of
	// {2, 3}, and refuses one that provides neither.
	check(coach.can_lead(pipe, false, false), "coach must accept a neighbour providing one of requires_any")
	check(pipe.can_follow(coach, false, false), "pipe must accept the coach")
	check(coach.can_couple(pipe, false, false, true), "coach and pipe must couple")
	check(!coach.can_lead(wagon, false, false), "coach must refuse a neighbour providing none of requires_any")
	check(!coach.can_couple(wagon, false, false, true), "coach and wagon must not couple")
	// requires: every listed category is required.
	check(!aircoach.can_couple(pipe, false, false, true), "air coach must refuse a neighbour missing required category 3")
	check(aircoach.can_couple(aircoach, false, false, true), "two air coaches must couple")
	// A face with a partner list decides by that list alone.
	check(!turnable.can_follow(wagon, false, false), "turnable front partner list must refuse a vehicle not on the list")
	check(turnable.can_follow(coach, false, false), "turnable front partner list must accept the coach")
	check(turnable.can_lead(loco, false, false), "turnable rear partner list must accept the loco")
	check(!turnable.can_lead(coach, false, false), "turnable rear partner list must refuse the coach")
	// A vehicle stood turned round presents its other face at each end.
	check(!turnable.can_follow(coach, true, false), "reversed turnable front must refuse the coach")
	check(turnable.can_follow(loco, true, false), "reversed turnable front must accept the loco")
	check(!turnable.can_lead(loco, true, false), "reversed turnable rear must refuse the loco")
	check(turnable.can_lead(coach, true, false), "reversed turnable rear must accept the coach")
	check(coach.can_couple(turnable, false, false, true), "coach and upright turnable must couple")
	check(!coach.can_couple(turnable, false, true, true), "coach and reversed turnable must not couple")

	// --- Depot consists and crew rule ---
	local pl = player_x(0)
	check(pl.is_valid(), "player 0 is not valid")
	local depot = build_rail_depot(pl)
	local cost_before_consists = -pl.get_vehicle_staff_cost_for_testing()

	local cnv_a = create_consist(depot, pl, [loco, coach, coach2, senior], "crew consist")
	check(cnv_a.get_staff_count(0) == 1, "crew consist driver count should be 1, got " + cnv_a.get_staff_count(0))
	check(cnv_a.get_staff_count(1) == 1, "crew consist staff type 1 count should be 1, got " + cnv_a.get_staff_count(1))
	check(cnv_a.get_staff_count(2) == 2, "crew consist per-consist staff should be the largest declared number 2, got " + cnv_a.get_staff_count(2))
	check(cnv_a.get_staff_count(3) == 0, "absent staff type is not zero")
	check(cnv_a.get_consist_staff_count(2) == 2, "per-consist part should be 2")
	check(cnv_a.get_consist_staff_count(0) == 0, "driver is not per-consist staff")
	check(cnv_a.get_vehicle_staff_count(3, 2) == 2, "the largest per-consist declaration belongs to the senior vehicle")
	check(cnv_a.get_vehicle_staff_count(1, 2) == 0 && cnv_a.get_vehicle_staff_count(2, 2) == 0, "per-consist staff must be shown once")
	for (local k = 0; k < 4; k++)
	{
		check(sum_vehicle_staff(cnv_a, k) == cnv_a.get_staff_count(k), "per-vehicle cells do not add up for staff type " + k)
	}

	// Same multiple-working type: the leading locomotive supplies the driver
	// group, so the trailing locomotive's larger declaration is not counted.
	local cnv_b = create_consist(depot, pl, [loco, doubleloco], "same multiple-working consist")
	check(cnv_b.get_staff_count(0) == 1, "same multiple-working type should use the leading loco driver count 1, got " + cnv_b.get_staff_count(0))
	check(cnv_b.get_staff_count(1) == 2, "per-vehicle staff should be summed, got " + cnv_b.get_staff_count(1))
	check(cnv_b.get_vehicle_staff_count(0, 0) == 1 && cnv_b.get_vehicle_staff_count(1, 0) == 0, "the leading loco carries the driver group")
	for (local k = 0; k < 2; k++)
	{
		check(sum_vehicle_staff(cnv_b, k) == cnv_b.get_staff_count(k), "per-vehicle cells do not add up for staff type " + k)
	}

	// Reversing the order makes the double loco the leading member of the group,
	// so its two declared drivers are the group's drivers.
	local cnv_b_rev = create_consist(depot, pl, [doubleloco, loco], "reversed multiple-working consist")
	check(cnv_b_rev.get_staff_count(0) == 2, "reversed multiple-working type should use the leading double loco drivers 2, got " + cnv_b_rev.get_staff_count(0))
	check(cnv_b_rev.get_vehicle_staff_count(0, 0) == 2 && cnv_b_rev.get_vehicle_staff_count(1, 0) == 0, "the leading double loco carries the driver group")
	for (local k = 0; k < 2; k++)
	{
		check(sum_vehicle_staff(cnv_b_rev, k) == cnv_b_rev.get_staff_count(k), "reversed per-vehicle cells do not add up for staff type " + k)
	}

	// Distinct non-zero multiple-working types each need their own driver group.
	local cnv_c = create_consist(depot, pl, [loco, distinctloco], "distinct multiple-working consist")
	check(cnv_c.get_staff_count(0) == 3, "distinct multiple-working types should need 1 + 2 drivers, got " + cnv_c.get_staff_count(0))
	check(cnv_c.get_staff_count(1) == 2, "per-vehicle staff on distinct locos should be 2, got " + cnv_c.get_staff_count(1))
	for (local k = 0; k < 2; k++)
	{
		check(sum_vehicle_staff(cnv_c, k) == cnv_c.get_staff_count(k), "per-vehicle cells do not add up for staff type " + k)
	}

	local cost_after_consists = -pl.get_vehicle_staff_cost_for_testing()
	check(cost_after_consists == cost_before_consists, "assembling consists in the depot booked staff wages: " + (cost_after_consists - cost_before_consists))

	// --- Salary rule ---
	check(cnv_a.get_salaries(100) > 0, "monthly staff salary should be positive")
	local base_cost = cost_after_consists

	// No state outside active service charges wages, even when the salary point
	// is moved back by a long interval.
	local non_service_states = [
		convoy_state_initial,
		convoy_state_edit_schedule,
		convoy_state_layover,
		convoy_state_maintenance,
		convoy_state_overhaul
	]
	foreach (state in non_service_states)
	{
		check(cnv_a.set_state_for_testing(state), "setting state " + state + " failed")
		check(cnv_a.get_state() == state, "state was not set to " + state)
		check(cnv_a.backdate_salary_point_for_testing(50000), "backdating salary point failed")
		check(cnv_a.book_salaries_for_testing(), "booking salaries failed")
		check(-pl.get_vehicle_staff_cost_for_testing() == base_cost, "wages were booked in non-service state " + state)
	}

	// Active service charges wages for the elapsed active-service ticks.
	check(cnv_a.set_state_for_testing(convoy_state_driving), "entering active service failed")
	check(cnv_a.get_state() == convoy_state_driving, "state was not set to driving")
	check(-pl.get_vehicle_staff_cost_for_testing() == base_cost, "entering active service booked the non-service interval")
	check(cnv_a.backdate_salary_point_for_testing(50000), "backdating salary point in service failed")
	check(cnv_a.book_salaries_for_testing(), "booking salaries in service failed")
	local after_50000 = -pl.get_vehicle_staff_cost_for_testing()
	local booked_50000 = after_50000 - base_cost
	check(booked_50000 > 0, "no wages were booked for active service")

	// A shorter active interval is charged proportionally (to within rounding).
	check(cnv_a.backdate_salary_point_for_testing(25000), "backdating second salary interval failed")
	check(cnv_a.book_salaries_for_testing(), "booking second salary interval failed")
	local after_25000 = -pl.get_vehicle_staff_cost_for_testing()
	local booked_25000 = after_25000 - after_50000
	local difference = booked_50000 - 2 * booked_25000
	if (difference < 0)
	{
		difference = -difference
	}
	check(booked_25000 > 0, "no wages were booked for the second active interval")
	check(difference <= 20, "salary is not proportional to active-service ticks: " + booked_50000 + " vs " + booked_25000)

	// Leaving active service settles the accrued service time before the state changes.
	check(cnv_a.backdate_salary_point_for_testing(40000), "backdating pre-transition interval failed")
	check(cnv_a.set_state_for_testing(convoy_state_initial), "leaving active service failed")
	local after_leave = -pl.get_vehicle_staff_cost_for_testing()
	local booked_leave = after_leave - after_25000
	check(booked_leave > 0, "leaving active service did not settle accrued wages")

	// Time spent out of service is not charged when service resumes.
	check(cnv_a.backdate_salary_point_for_testing(500000), "backdating non-service interval failed")
	check(cnv_a.set_state_for_testing(convoy_state_driving), "returning to active service failed")
	check(-pl.get_vehicle_staff_cost_for_testing() == after_leave, "returning to service booked the non-service interval")
	check(cnv_a.book_salaries_for_testing(), "booking immediately after returning failed")
	check(-pl.get_vehicle_staff_cost_for_testing() == after_leave, "booking after returning to service included the non-service interval")

	// A vehicle-set change while out of service does not charge the non-service interval.
	check(cnv_a.set_state_for_testing(convoy_state_initial), "leaving active service after return failed")
	local before_add = -pl.get_vehicle_staff_cost_for_testing()
	check(cnv_a.backdate_salary_point_for_testing(50000), "backdating before depot vehicle change failed")
	check_tool(depot.append_vehicle(pl, cnv_a, pipe), "add vehicle to a consist in the depot")
	check(-pl.get_vehicle_staff_cost_for_testing() == before_add, "changing the vehicle set in the depot booked non-service time")

	// Restore the state so the simulation does not step the consist in a test state.
	check(cnv_a.set_state_for_testing(convoy_state_initial), "restoring the initial state failed")

	print("CREW-TEST PASS")
	world.quit_game()
}
