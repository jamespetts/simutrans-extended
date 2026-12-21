//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//

// Standing coverage for the vehicle replacer. The tests here are synchronous:
// they build a Consist in a depot and inspect the replacement recipe without
// advancing the simulation. The depot replacement itself is covered by the
// pending-runtime `replace` and `replace-sale` cases.


// Returns a rail locomotive, a coach that can follow it, and a second coach
// type that can also follow the locomotive.
function find_replacement_test_vehicles()
{
	local list = vehicle_desc_x.get_available_vehicles(wt_rail)
	local loco = null
	local coach = null

	foreach (a in list) {
		if (!a.can_be_first()) { continue }
		foreach (b in list) {
			if (vehicle_desc_x.is_coupling_allowed(a, b) && b.can_be_last()) {
				loco = a
				coach = b
				break
			}
		}
		if (loco != null) { break }
	}

	ASSERT_TRUE(loco != null)
	ASSERT_TRUE(coach != null)

	// The recipe builder maps a descriptor to a descriptor; the target does
	// not have to couple to the test Consist, which only contains the
	// locomotive and the coach. A type with no predecessors and no successors
	// is not part of a compulsory coupled set, so replacing the coach with it
	// yields one entry per slot. A type with a compulsory predecessor would
	// bring that predecessor into the recipe as well.
	local target = null
	foreach (c in list) {
		if (c.get_name() != coach.get_name() && c.get_name() != loco.get_name()
			&& c.get_predecessors().len() == 0 && c.get_successors().len() == 0) {
			target = c
			break
		}
	}
	ASSERT_TRUE(target != null)

	return [loco, coach, target]
}


// Builds a two-vehicle rail Consist in a depot and returns the depot and
// Consist. The caller removes both.
function build_replacement_test_convoy(pl, loco, coach)
{
	local rail_desc = way_desc_x.get_available_ways(wt_rail, st_flat)[0]
	ASSERT_EQUAL(command_x.build_way(pl, coord3d(13, 1, 0), coord3d(13, 3, 0), rail_desc, true), null)
	ASSERT_EQUAL(command_x.build_depot(pl, coord3d(13, 1, 0), get_depot_by_wt(wt_rail)), null)

	local depot = depot_x(13, 1, 0)
	ASSERT_TRUE(depot != null)
	ASSERT_TRUE(depot.append_vehicle(pl, convoy_x(0), loco))
	local cnv = depot.get_convoy_list()[0]
	ASSERT_TRUE(cnv != null)
	ASSERT_TRUE(depot.append_vehicle(pl, cnv, coach))
	ASSERT_EQUAL(cnv.get_vehicles().len(), 2)

	return [depot, cnv]
}


function remove_replacement_test_convoy(pl, depot, cnv)
{
	ASSERT_TRUE(cnv.destroy(pl))
	ASSERT_EQUAL(command_x(tool_remover).work(pl, coord3d(13, 1, 0)), null)
	ASSERT_EQUAL(command_x(tool_remove_way).work(pl, coord3d(13, 1, 0), coord3d(13, 3, 0), "" + wt_rail), null)
	RESET_ALL_PLAYER_FUNDS()
}


// The replacement recipe must survive the tool string unchanged. In
// particular, the disposal choice and the fields after it must be read back
// rather than inferred from the legacy retain flag: before that parser fix,
// "put up for sale" was reconstructed as scrap.
function test_convoy_replacement_recipe_fields()
{
	local pl = player_x(0)
	RESET_ALL_PLAYER_FUNDS()
	local vehicles = find_replacement_test_vehicles()
	local loco = vehicles[0]
	local coach = vehicles[1]
	local target = vehicles[2]
	local built = build_replacement_test_convoy(pl, loco, coach)
	local cnv = built[1]

	// disposal 1 = put up for sale, second-hand preferred, named receiving depot.
	ASSERT_TRUE(cnv.replacement_recipe_round_trip_for_testing(1, true, coord3d(13, 1, 0), 0))

	// disposal 2 = scrap, no second-hand, no receiving depot, maintenance timing.
	ASSERT_TRUE(cnv.replacement_recipe_round_trip_for_testing(2, false, coord3d(-1, -1, -1), 2))

	// disposal 0 = retain, which uses the legacy retain flag but must still
	// preserve the explicit fields that follow it.
	ASSERT_TRUE(cnv.replacement_recipe_round_trip_for_testing(0, false, coord3d(-1, -1, -1), 5))

	remove_replacement_test_convoy(pl, built[0], cnv)
}


// A type replacement must be able to name a non-leading vehicle type. The
// replacement window's type list used to offer only head-capable types; this
// checks the recipe builder that the window passes the chosen types to.
function test_convoy_type_replacement_recipe()
{
	local pl = player_x(0)
	RESET_ALL_PLAYER_FUNDS()
	local vehicles = find_replacement_test_vehicles()
	local loco = vehicles[0]
	local coach = vehicles[1]
	local target = vehicles[2]
	local built = build_replacement_test_convoy(pl, loco, coach)
	local cnv = built[1]

	// The coach is not the leading vehicle. Replacing its type must keep the
	// locomotive in front and put the target type in the coach's slot.
	local recipe = cnv.get_type_replacement_for_testing(coach, target)
	ASSERT_EQUAL(recipe.len(), 2)
	ASSERT_EQUAL(recipe[0].get_name(), loco.get_name())
	ASSERT_EQUAL(recipe[1].get_name(), target.get_name())

	// No target removes the source type and keeps the rest.
	local removal = cnv.get_type_removal_for_testing(coach)
	ASSERT_EQUAL(removal.len(), 1)
	ASSERT_EQUAL(removal[0].get_name(), loco.get_name())

	remove_replacement_test_convoy(pl, built[0], cnv)
}
