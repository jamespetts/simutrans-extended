//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//

// A descriptor name is stored in a text child reached through the
// obj_named_desc_t base. The Squirrel API stores a concrete descriptor pointer
// and retrieves it as the declared base type, so every base in the descriptor
// hierarchy must share the concrete object's address. A shifted base makes
// get_name() read the vtable and return machine code instead of the name.
function test_descriptor_get_name()
{
	local way = way_desc_x("wssri")
	ASSERT_TRUE(way != null)
	ASSERT_EQUAL(way.get_name(), "wssri")

	local vehicles = vehicle_desc_x.get_available_vehicles(wt_rail)
	ASSERT_GREATER(vehicles.len(), 1)

	local first_name = vehicles[0].get_name()
	ASSERT_GREATER(first_name.len(), 0)

	local different_name = false
	foreach (v in vehicles) {
		if (v.get_name() != first_name) {
			different_name = true
			break
		}
	}
	ASSERT_TRUE(different_name)
}
