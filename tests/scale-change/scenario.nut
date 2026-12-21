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
	// Pin the distance scale so the absolute checks below do not depend on the
	// scale stored in the fixture save.
	check(set_meters_per_tile_for_testing(125), "setting 125 m/tile was refused")

	// The 1907 train-driver staff.tab value is 1,093 Simucents. The fixture
	// save runs at 20 bits/month, so calc_adjusted_monthly_figure applies
	// 2^(20-18) = 4 and divides by 1000/125 = 8, giving 546 after integer
	// truncation. The pakset's 22 bits/month would give 2,186.
	// karte_t::set_scale() must not apply a second distance conversion to the
	// salary table.
	local salary_125 = get_adjusted_staff_salary_for_testing(1907 * 12, 0)
	print("SCALE-CHANGE 125 staff0 monthly=" + salary_125)
	check(salary_125 == 546, "1907 train-driver monthly salary should be 546 Simucents at 20 bits/month, got " + salary_125)

	local w = way_desc_x("wssri")
	local l = way_desc_x("wssr_light")

	check(w != null, "wssri descriptor not found")
	check(l != null, "wssr_light descriptor not found")

	local w_cost_125 = w.get_cost()
	local w_maint_125 = w.get_maintenance()
	local l_cost_125 = l.get_cost()
	local l_maint_125 = l.get_maintenance()
	// Piers have no Squirrel descriptor class; the scenario-only hooks return
	// their scaled price and exact monthly maintenance by name. brickarch is a
	// pier in the installed pakset whose maintenance is non-zero.
	local p_cost_125 = get_pier_price_for_testing("brickarch")
	local p_maint_125 = get_pier_maintenance_milli_for_testing("brickarch")
	print("SCALE-CHANGE 125 wssri cost=" + w_cost_125 + " maint=" + w_maint_125 + " base_maint=" + w.get_base_maintenance() + " wssr_light cost=" + l_cost_125 + " maint=" + l_maint_125 + " brickarch cost=" + p_cost_125 + " maint_milli=" + p_maint_125)

	check(p_cost_125 > 0, "brickarch pier not found or has no price")
	check(p_maint_125 > 0, "brickarch pier maintenance is zero at 125 m/tile")

	check(set_meters_per_tile_for_testing(120), "setting 120 m/tile was refused")

	local salary_120 = get_adjusted_staff_salary_for_testing(1907 * 12, 0)
	print("SCALE-CHANGE 120 staff0 monthly=" + salary_120)
	check(salary_120 == salary_125, "staff salary changed with the distance scale")

	local w_cost_120 = w.get_cost()
	local w_maint_120 = w.get_maintenance()
	local l_cost_120 = l.get_cost()
	local l_maint_120 = l.get_maintenance()
	local p_cost_120 = get_pier_price_for_testing("brickarch")
	local p_maint_120 = get_pier_maintenance_milli_for_testing("brickarch")
	print("SCALE-CHANGE 120 wssri cost=" + w_cost_120 + " maint=" + w_maint_120 + " wssr_light cost=" + l_cost_120 + " maint=" + l_maint_120 + " brickarch cost=" + p_cost_120 + " maint_milli=" + p_maint_120)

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
	check(p_cost_120 < p_cost_125, "brickarch pier cost did not fall at 120 m/tile")
	check(p_cost_120 * 100 >= p_cost_125 * 95, "brickarch 120 m/tile cost is too low")
	check(p_cost_120 * 100 <= p_cost_125 * 97, "brickarch 120 m/tile cost is too high")
	check(p_maint_120 > 0, "brickarch pier maintenance is zero at 120 m/tile")
	check(p_maint_120 < p_maint_125, "brickarch pier maintenance did not fall at 120 m/tile")

	check(set_meters_per_tile_for_testing(125), "restoring 125 m/tile was refused")

	local salary_125b = get_adjusted_staff_salary_for_testing(1907 * 12, 0)
	print("SCALE-CHANGE 125b staff0 monthly=" + salary_125b)
	check(salary_125b == salary_125, "staff salary was not restored at 125 m/tile")

	local w_cost_125b = w.get_cost()
	local w_maint_125b = w.get_maintenance()
	local l_cost_125b = l.get_cost()
	local l_maint_125b = l.get_maintenance()
	local p_cost_125b = get_pier_price_for_testing("brickarch")
	local p_maint_125b = get_pier_maintenance_milli_for_testing("brickarch")
	print("SCALE-CHANGE 125b wssri cost=" + w_cost_125b + " maint=" + w_maint_125b + " wssr_light cost=" + l_cost_125b + " maint=" + l_maint_125b + " brickarch cost=" + p_cost_125b + " maint_milli=" + p_maint_125b)

	check(w_cost_125b == w_cost_125, "wssri cost was not restored at 125 m/tile")
	check(w_maint_125b == w_maint_125, "wssri maintenance was not restored at 125 m/tile")
	check(l_cost_125b == l_cost_125, "wssr_light cost was not restored at 125 m/tile")
	check(l_maint_125b == l_maint_125, "wssr_light maintenance was not restored at 125 m/tile")
	check(p_cost_125b == p_cost_125, "brickarch pier cost was not restored at 125 m/tile")
	check(p_maint_125b == p_maint_125, "brickarch pier maintenance was not restored at 125 m/tile")

	// End-to-end charge test. Eight tiles at 125 m/tile are one kilometre.
	// get_base_maintenance() rounds the adjusted per-kilometre figure
	// independently, while the charge sums the exact per-tile thousandths and
	// rounds once; the two rounding orders can differ by one unit. Before the
	// fractional part of each tile was carried, eight truncated 62-unit tiles
	// booked 248 instead of the exact 250, so a one-unit tolerance still
	// catches the truncation defect.
	local pl = player_x(0)
	check(pl.is_valid(), "player 0 is not valid")
	check(pl.get_current_maintenance_unadjusted() == 0, "player already had maintenance before the test way was built")
	local expected_km_maintenance = w.get_base_maintenance()
	local build_result = command_x.build_way(pl, coord3d(0, 0, 0), coord3d(0, 7, 0), w, true)
	check(build_result == null || build_result == "", "could not build the test way: " + build_result)
	local actual_km_maintenance = pl.get_current_maintenance_unadjusted()
	print("SCALE-CHANGE charge: expected=" + expected_km_maintenance + " actual=" + actual_km_maintenance)
	check(actual_km_maintenance >= expected_km_maintenance - 1 && actual_km_maintenance <= expected_km_maintenance + 1,
		"one kilometre of wssri should book " + expected_km_maintenance + " units per month within one unit, got " + actual_km_maintenance)

	local remover = command_x(tool_remover)
	for (local i = 0; i < 8; i++) {
		local remove_result = remover.work(pl, tile_x(0, i, 0))
		check(remove_result == null || remove_result == "", "could not remove test way tile " + i + ": " + remove_result)
	}
	check(pl.get_current_maintenance_unadjusted() == 0, "maintenance was not removed with the test way")

	print("SCALE-CHANGE PASS")
}

function get_rule_text(pl) { return "Do not touch." }
function get_goal_text(pl) { return "Run the distance-scale regression test." }
function get_info_text(pl) { return "Running the distance-scale regression test." }
function get_result_text(pl) { return "See the log." }
function is_tool_allowed(pl, tool_id, wt) { return true }
function is_scenario_completed(pl) { return -1 }
