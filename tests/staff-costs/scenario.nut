//
// Building staff cost regression test.
//
// The synthetic building declares two staff of type 0 and half a staff member
// of type 1. The scenario checks the descriptor reader, builds the building,
// checks that the owner's building staff accumulator became non-zero, and
// removes it again to check that the booking is reversed.
//

map.file = "empty-16x16.sve"

function check(condition, message)
{
	if (!condition)
	{
		throw "STAFF-COST FAILED: " + message
	}
}

function start()
{
	local desc = building_desc_x("AI-Staff-Cost-Test")
	check(desc != null, "descriptor not found")
	check(desc.get_staff_hundredths(0) == 200, "staff type 0 was not read")
	check(desc.get_staff_hundredths(1) == 50, "staff type 1 was not read")
	check(desc.get_staff_hundredths(2) == 0, "absent staff type is not zero")

	local pl = player_x(1)
	check(pl.get_current_staff_cost() == 0, "initial staff cost is not zero")

	local builder = command_x(tool_build_house)
	local remover = command_x(tool_remover)
	local build_error = builder.work(pl, coord3d(2, 2, 0), "110AI-Staff-Cost-Test")
	check(build_error == null, "building was not built: " + build_error)

	local built_cost = pl.get_current_staff_cost()
	check(built_cost > 0, "built building did not add a staff cost")
	print("STAFF-COST built monthly cost=" + built_cost)

	check(remover.work(pl, coord3d(2, 2, 0)) == null, "building was not removed")
	check(pl.get_current_staff_cost() == 0, "removing the building did not reverse the staff cost")

	local multi_error = builder.work(pl, coord3d(4, 4, 0), "110AI-Staff-Cost-Multi")
	check(multi_error == null, "multi-tile building was not built: " + multi_error)
	local multi_cost = pl.get_current_staff_cost()
	check(multi_cost == built_cost, "multi-tile building was charged per tile")
	check(remover.work(pl, coord3d(4, 4, 0)) == null, "multi-tile building was not removed")
	check(pl.get_current_staff_cost() == 0, "removing the multi-tile building did not reverse the staff cost")

	print("STAFF-COST PASS")
}
