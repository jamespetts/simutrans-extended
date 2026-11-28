//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Regression test for the distance-scale state of the process-global transport
// descriptors. The map is loaded at the pakset's 125 m/tile scale. The test then
// changes the live world's settings to 120 m/tile and back to 125 m/tile through
// the scenario-only set_meters_per_tile_for_testing hook. Descriptor prices must
// follow the settings in both directions.
//

map.file = "empty-16x16.sve"

function check(condition, message)
{
	if (!condition)
	{
		throw "SCALE-CHANGE FAILED: " + message
	}
}

function start()
{
	local w = way_desc_x("wssri")
	local l = way_desc_x("wssr_light")

	check(w != null, "wssri descriptor not found")
	check(l != null, "wssr_light descriptor not found")

	local w_cost_125 = w.get_cost()
	local w_maint_125 = w.get_maintenance()
	local l_cost_125 = l.get_cost()
	local l_maint_125 = l.get_maintenance()
	print("SCALE-CHANGE 125 wssri cost=" + w_cost_125 + " maint=" + w_maint_125 + " wssr_light cost=" + l_cost_125 + " maint=" + l_maint_125)

	check(set_meters_per_tile_for_testing(120), "setting 120 m/tile was refused")

	local w_cost_120 = w.get_cost()
	local w_maint_120 = w.get_maintenance()
	local l_cost_120 = l.get_cost()
	local l_maint_120 = l.get_maintenance()
	print("SCALE-CHANGE 120 wssri cost=" + w_cost_120 + " maint=" + w_maint_120 + " wssr_light cost=" + l_cost_120 + " maint=" + l_maint_120)

	// The stored price is base_cost * meters_per_tile / 1000, so the 120 world
	// must be 120/125 = 0.96 of the 125 world. Allow for integer rounding in the
	// timeline price index and in the maintenance conversion.
	check(w_cost_120 < w_cost_125, "wssri cost did not fall at 120 m/tile")
	check(w_cost_120 * 100 >= w_cost_125 * 95, "wssri 120 m/tile cost is too low")
	check(w_cost_120 * 100 <= w_cost_125 * 97, "wssri 120 m/tile cost is too high")
	check(l_cost_120 < l_cost_125, "wssr_light cost did not fall at 120 m/tile")
	check(l_cost_120 * 100 >= l_cost_125 * 95, "wssr_light 120 m/tile cost is too low")
	check(l_cost_120 * 100 <= l_cost_125 * 97, "wssr_light 120 m/tile cost is too high")
	check(w_maint_120 <= w_maint_125, "wssri maintenance rose at 120 m/tile")
	check(l_maint_120 <= l_maint_125, "wssr_light maintenance rose at 120 m/tile")

	check(set_meters_per_tile_for_testing(125), "restoring 125 m/tile was refused")

	local w_cost_125b = w.get_cost()
	local w_maint_125b = w.get_maintenance()
	local l_cost_125b = l.get_cost()
	local l_maint_125b = l.get_maintenance()
	print("SCALE-CHANGE 125b wssri cost=" + w_cost_125b + " maint=" + w_maint_125b + " wssr_light cost=" + l_cost_125b + " maint=" + l_maint_125b)

	check(w_cost_125b == w_cost_125, "wssri cost was not restored at 125 m/tile")
	check(w_maint_125b == w_maint_125, "wssri maintenance was not restored at 125 m/tile")
	check(l_cost_125b == l_cost_125, "wssr_light cost was not restored at 125 m/tile")
	check(l_maint_125b == l_maint_125, "wssr_light maintenance was not restored at 125 m/tile")

	print("SCALE-CHANGE PASS")
}

function get_rule_text(pl) { return "Do not touch." }
function get_goal_text(pl) { return "Run the distance-scale regression test." }
function get_info_text(pl) { return "Running the distance-scale regression test." }
function get_result_text(pl) { return "See the log." }
function is_tool_allowed(pl, tool_id, wt) { return true }
function is_scenario_completed(pl) { return -1 }
