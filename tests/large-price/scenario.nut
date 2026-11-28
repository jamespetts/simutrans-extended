//
// Synthetic large-price descriptor test. The pak is built by
// scripts/run-large-price-test.ps1 and copied into the pakset for the run.
//
// The two descriptors of each type declare capital prices above 2^31 in their
// .dat files. The two vehicles also declare fixed and overhaul costs above 2^31.
// The script checks the appended 64-bit values in the compiled pak, so it covers
// the writers, and this scenario covers the readers.
//
// The scenario-only hooks get_vehicle_fixed_cost_for_testing(),
// get_vehicle_initial_overhaul_cost_for_testing() and
// get_vehicle_max_overhaul_cost_for_testing() call the same descriptor getters
// as the game. They prove that the reader read the extended-version-13 vehicle
// tail at the right offsets, not merely that the writer put the bytes at the end
// of the node. Those getters apply timeline inflation (and distance scaling), so
// the checks compare thresholds and the ratio of the two vehicles instead of
// exact pakset values.
//
// Piers have no Squirrel descriptor class, so the pier reader is covered by the
// compiled-pak check only; the scenario cannot look up a pier descriptor.
//
// The scenario-only get_tunnel_*_for_testing() hooks apply the same distance
// conversions as tunnel_builder_t::get_total_cost and get_total_maintenance, so
// the scenario also proves that the extended-version-4 tunnel maintenance tail
// was read and that the sub-costs and sub-maintenances follow a scale change.
// get_tunnel_subsea_cost_inflated_for_testing() additionally applies the
// infrastructure price index through
// tunnel_builder_t::get_inflation_adjusted_amount, so the scenario checks that
// construction books the inflation-adjusted sub-cost.
//

map.file = "empty-16x16.sve"

function check(condition, message)
{
	if (!condition)
	{
		throw "LARGE-PRICE FAILED: " + message
	}
}

function check_large_pair(label, a, b, ratio_low, ratio_high)
{
	print("LARGE-PRICE " + label + " A cost=" + a + " B cost=" + b)
	check(a > 0, label + " A cost is not positive")
	check(b > 0, label + " B cost is not positive")
	check(a >= 2147483648, label + " A cost is below 2^31")
	check(b >= 2147483648, label + " B cost is below 2^31")

	// The timeline is active in this fixture, so get_cost() applies the same
	// inflation factor to both descriptors. A ratio outside the expected
	// bounds means the reader used the low 32 bits left in the old field
	// instead of the appended 64-bit value.
	check(b > a * ratio_low, label + " B cost ratio is too low: the 64-bit field was not read")
	check(b < a * ratio_high, label + " B cost ratio is too high")
}

function start()
{
	print("LARGE-PRICE timeline=" + world.use_timeline())
	check(set_meters_per_tile_for_testing(1000), "setting 1000 m/tile was refused")

	local a = vehicle_desc_x("AI-Large-Price-Test-A")
	local b = vehicle_desc_x("AI-Large-Price-Test-B")
	check(a != null, "AI-Large-Price-Test-A descriptor not found")
	check(b != null, "AI-Large-Price-Test-B descriptor not found")
	check_large_pair("vehicle", a.get_cost(), b.get_cost(), 3, 4)

	// The descriptor API exposes only the capital cost, so the fixed and
	// overhaul costs use the scenario-only hooks. They call the same getters as
	// the game, which apply timeline inflation and distance scaling; the ratio
	// of the two vehicles is therefore the pakset ratio.
	local af = get_vehicle_fixed_cost_for_testing("AI-Large-Price-Test-A")
	local bf = get_vehicle_fixed_cost_for_testing("AI-Large-Price-Test-B")
	check_large_pair("vehicle fixed cost", af, bf, 2, 3)

	local ai = get_vehicle_initial_overhaul_cost_for_testing("AI-Large-Price-Test-A")
	local bi = get_vehicle_initial_overhaul_cost_for_testing("AI-Large-Price-Test-B")
	check_large_pair("vehicle initial overhaul cost", ai, bi, 2, 3)

	local am = get_vehicle_max_overhaul_cost_for_testing("AI-Large-Price-Test-A")
	local bm = get_vehicle_max_overhaul_cost_for_testing("AI-Large-Price-Test-B")
	check_large_pair("vehicle max overhaul cost", am, bm, 2, 3)

	local wa = way_desc_x("AI-Large-Price-Way-A")
	local wb = way_desc_x("AI-Large-Price-Way-B")
	check(wa != null, "AI-Large-Price-Way-A descriptor not found")
	check(wb != null, "AI-Large-Price-Way-B descriptor not found")
	check_large_pair("way", wa.get_cost(), wb.get_cost(), 3, 4)

	local ba = bridge_desc_x("AI-Large-Price-Bridge-A")
	local bb = bridge_desc_x("AI-Large-Price-Bridge-B")
	check(ba != null, "AI-Large-Price-Bridge-A descriptor not found")
	check(bb != null, "AI-Large-Price-Bridge-B descriptor not found")
	check_large_pair("bridge", ba.get_cost(), bb.get_cost(), 2, 3)

	local ta = tunnel_desc_x("AI-Large-Price-Tunnel-A")
	local tb = tunnel_desc_x("AI-Large-Price-Tunnel-B")
	check(ta != null, "AI-Large-Price-Tunnel-A descriptor not found")
	check(tb != null, "AI-Large-Price-Tunnel-B descriptor not found")
	check_large_pair("tunnel", ta.get_cost(), tb.get_cost(), 2, 3)

	local oa = wayobj_desc_x("AI-Large-Price-Wayobj-A")
	local ob = wayobj_desc_x("AI-Large-Price-Wayobj-B")
	check(oa != null, "AI-Large-Price-Wayobj-A descriptor not found")
	check(ob != null, "AI-Large-Price-Wayobj-B descriptor not found")
	check_large_pair("way object", oa.get_cost(), ob.get_cost(), 2, 3)

	local sa = sign_desc_x("AI-Large-Price-Sign-A")
	local sb = sign_desc_x("AI-Large-Price-Sign-B")
	check(sa != null, "AI-Large-Price-Sign-A descriptor not found")
	check(sb != null, "AI-Large-Price-Sign-B descriptor not found")
	check_large_pair("roadsign", sa.get_cost(), sb.get_cost(), 2, 3)

	local bda = building_desc_x("AI-Large-Price-Building-A")
	local bdb = building_desc_x("AI-Large-Price-Building-B")
	check(bda != null, "AI-Large-Price-Building-A descriptor not found")
	check(bdb != null, "AI-Large-Price-Building-B descriptor not found")
	check_large_pair("building", bda.get_cost(), bdb.get_cost(), 2, 3)

	// Building C omits cost. Its price must load as the 64-bit sentinel, not
	// as the 32-bit PRICE_MAGIC value. The sentinel is far above the largest
	// value that could result from treating PRICE_MAGIC as a real price.
	local bdc = building_desc_x("AI-Large-Price-Building-C")
	check(bdc != null, "AI-Large-Price-Building-C descriptor not found")
	print("LARGE-PRICE building C omitted-cost value=" + bdc.get_cost())
	check(bdc.get_cost() > 9000000000000000000, "omitted building cost did not use the 64-bit sentinel")

	// Ground objects have no Squirrel descriptor class. The staged pak is
	// loaded by the engine before this scenario runs, so a reader that cannot
	// parse the appended field would have aborted the load; the compiled-pak
	// check in scripts/run-large-price-test.ps1 verifies the written bytes.

	// A pier descriptor has no Squirrel class, so the pier reader is covered
	// only by the compiled-pak check in scripts/run-large-price-test.ps1.

	// The tunnel sub-costs and sub-maintenances are pakset per-tile amounts
	// authored at 1000 m/tile. The scenario-only hooks apply the same
	// conversions as tunnel_builder_t::get_total_cost and
	// tunnel_builder_t::get_total_maintenance, so at the 1000 m/tile scale set
	// at the start of this run they must return the pakset values exactly.
	// The maintenance values are above UINT32_MAX, so this proves that the
	// reader read the extended-version-4 maintenance tail.
	print("LARGE-PRICE tunnel A subsea cost=" + get_tunnel_subsea_cost_for_testing("AI-Large-Price-Tunnel-A")
		+ " maint_milli=" + get_tunnel_subsea_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A")
		+ " subwaterline cost=" + get_tunnel_subwaterline_cost_for_testing("AI-Large-Price-Tunnel-A")
		+ " maint_milli=" + get_tunnel_subwaterline_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A"))
	check(get_tunnel_subsea_cost_for_testing("AI-Large-Price-Tunnel-A") == 3000000000,
		"tunnel A subsea cost is not the pakset value at 1000 m/tile")
	check(get_tunnel_subsea_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A") == 5000000000000,
		"tunnel A subsea maintenance is not the pakset value at 1000 m/tile")
	check(get_tunnel_subwaterline_cost_for_testing("AI-Large-Price-Tunnel-A") == 4000000000,
		"tunnel A sub-waterline cost is not the pakset value at 1000 m/tile")
	check(get_tunnel_subwaterline_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A") == 6000000000000,
		"tunnel A sub-waterline maintenance is not the pakset value at 1000 m/tile")

	// Construction then applies the infrastructure price index to the scaled
	// sub-cost, as obj_desc_transport_infrastructure_t::get_value() does to the
	// base price. The fixture runs with the timeline on, so the booked value
	// must exceed the nominal scaled value.
	local sub_cost_nominal_1000 = get_tunnel_subsea_cost_for_testing("AI-Large-Price-Tunnel-A")
	local sub_cost_inflated_1000 = get_tunnel_subsea_cost_inflated_for_testing("AI-Large-Price-Tunnel-A")
	print("LARGE-PRICE tunnel A subsea cost nominal=" + sub_cost_nominal_1000 + " inflated=" + sub_cost_inflated_1000)
	check(sub_cost_inflated_1000 > sub_cost_nominal_1000,
		"tunnel A inflated subsea cost is not above the nominal scaled cost")

	// The sub-costs and sub-maintenances follow the live distance scale: a
	// 125 -> 120 -> 125 m/tile change moves them by 120/125 = 0.96 and
	// restores them exactly. Allow for integer rounding.
	check(set_meters_per_tile_for_testing(125), "setting 125 m/tile was refused")
	local sub_cost_125 = get_tunnel_subsea_cost_for_testing("AI-Large-Price-Tunnel-A")
	local sub_cost_inflated_125 = get_tunnel_subsea_cost_inflated_for_testing("AI-Large-Price-Tunnel-A")
	local sub_maint_125 = get_tunnel_subsea_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A")
	local water_cost_125 = get_tunnel_subwaterline_cost_for_testing("AI-Large-Price-Tunnel-A")
	local water_maint_125 = get_tunnel_subwaterline_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A")
	print("LARGE-PRICE 125 tunnel A subsea cost=" + sub_cost_125 + " inflated=" + sub_cost_inflated_125
		+ " maint_milli=" + sub_maint_125
		+ " subwaterline cost=" + water_cost_125 + " maint_milli=" + water_maint_125)
	check(sub_cost_125 > 0, "tunnel A subsea cost is zero at 125 m/tile")
	check(sub_cost_inflated_125 > sub_cost_125,
		"tunnel A inflated subsea cost is not above the nominal scaled cost at 125 m/tile")
	check(sub_maint_125 > 0, "tunnel A subsea maintenance is zero at 125 m/tile")
	check(water_cost_125 > 0, "tunnel A sub-waterline cost is zero at 125 m/tile")
	check(water_maint_125 > 0, "tunnel A sub-waterline maintenance is zero at 125 m/tile")

	check(set_meters_per_tile_for_testing(120), "setting 120 m/tile was refused")
	local sub_cost_120 = get_tunnel_subsea_cost_for_testing("AI-Large-Price-Tunnel-A")
	local sub_cost_inflated_120 = get_tunnel_subsea_cost_inflated_for_testing("AI-Large-Price-Tunnel-A")
	local sub_maint_120 = get_tunnel_subsea_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A")
	local water_cost_120 = get_tunnel_subwaterline_cost_for_testing("AI-Large-Price-Tunnel-A")
	local water_maint_120 = get_tunnel_subwaterline_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A")
	print("LARGE-PRICE 120 tunnel A subsea cost=" + sub_cost_120 + " inflated=" + sub_cost_inflated_120
		+ " maint_milli=" + sub_maint_120
		+ " subwaterline cost=" + water_cost_120 + " maint_milli=" + water_maint_120)
	check(sub_cost_120 * 100 >= sub_cost_125 * 95, "tunnel A 120 m/tile subsea cost is too low")
	check(sub_cost_120 * 100 <= sub_cost_125 * 97, "tunnel A 120 m/tile subsea cost is too high")
	check(sub_cost_inflated_120 > sub_cost_120,
		"tunnel A inflated subsea cost is not above the nominal scaled cost at 120 m/tile")
	check(sub_cost_inflated_120 * 100 >= sub_cost_inflated_125 * 95,
		"tunnel A 120 m/tile inflated subsea cost is too low")
	check(sub_cost_inflated_120 * 100 <= sub_cost_inflated_125 * 97,
		"tunnel A 120 m/tile inflated subsea cost is too high")
	check(sub_maint_120 > 0, "tunnel A subsea maintenance is zero at 120 m/tile")
	check(sub_maint_120 * 100 >= sub_maint_125 * 95, "tunnel A 120 m/tile subsea maintenance is too low")
	check(sub_maint_120 * 100 <= sub_maint_125 * 97, "tunnel A 120 m/tile subsea maintenance is too high")
	check(water_cost_120 * 100 >= water_cost_125 * 95, "tunnel A 120 m/tile sub-waterline cost is too low")
	check(water_cost_120 * 100 <= water_cost_125 * 97, "tunnel A 120 m/tile sub-waterline cost is too high")
	check(water_maint_120 > 0, "tunnel A sub-waterline maintenance is zero at 120 m/tile")
	check(water_maint_120 * 100 >= water_maint_125 * 95, "tunnel A 120 m/tile sub-waterline maintenance is too low")
	check(water_maint_120 * 100 <= water_maint_125 * 97, "tunnel A 120 m/tile sub-waterline maintenance is too high")

	check(set_meters_per_tile_for_testing(125), "restoring 125 m/tile was refused")
	check(get_tunnel_subsea_cost_for_testing("AI-Large-Price-Tunnel-A") == sub_cost_125,
		"tunnel A subsea cost was not restored at 125 m/tile")
	check(get_tunnel_subsea_cost_inflated_for_testing("AI-Large-Price-Tunnel-A") == sub_cost_inflated_125,
		"tunnel A inflated subsea cost was not restored at 125 m/tile")
	check(get_tunnel_subsea_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A") == sub_maint_125,
		"tunnel A subsea maintenance was not restored at 125 m/tile")
	check(get_tunnel_subwaterline_cost_for_testing("AI-Large-Price-Tunnel-A") == water_cost_125,
		"tunnel A sub-waterline cost was not restored at 125 m/tile")
	check(get_tunnel_subwaterline_maintenance_milli_for_testing("AI-Large-Price-Tunnel-A") == water_maint_125,
		"tunnel A sub-waterline maintenance was not restored at 125 m/tile")

	print("LARGE-PRICE PASS")
}

function get_rule_text(pl) { return "Do not touch." }
function get_goal_text(pl) { return "Run the large-price regression test." }
function get_info_text(pl) { return "Running the large-price regression test." }
function get_result_text(pl) { return "See the log." }
function is_tool_allowed(pl, tool_id, wt) { return true }
function is_scenario_completed(pl) { return -1 }
