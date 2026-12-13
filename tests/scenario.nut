//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//


map.file = "empty-64x64.sve"

scenario.short_description = "Automated tests"
scenario.author = "ceeac"
scenario.version = "0.1"


//
// Includes
//

include("test_helpers")
include("all_tests")


//
// test runner stuff
//

local num_tests_done = 0
local num_tests = all_tests.len()
local error_msg = null


function run_all_tests()
{
	num_tests_done = 0
	error_msg = null

	// The fixture save predates Extended 15, so loading it forces simplified
	// maintenance. The suite tests the normal maintenance and replenishment
	// model unless a test enables the simplified mode itself.
	set_simplified_maintenance_for_testing(false)

	print("============================================================")
	print("== Running tests ... =======================================")
	print("============================================================")

	local failed = false
	foreach (i,test_func in all_tests) {
		local func_name = test_func.getinfos().name
		print("[" + (num_tests_done+1) + "/" + num_tests + "] " + func_name)
		try {
			test_func() // run the test
			++num_tests_done
		}
		catch (e) {
			// report the failing test by name, then stop: later tests would run on a dirty map
			local msg = "TEST FAILED: " + func_name + ": " + e
			print(msg)
			error_msg = msg
			failed = true
			break
		}
	}

	if (!failed) {
		print("Tests completed successfully.")
	}

}


//
// Required for scenario
//

function get_rule_text(pl)
{
	return ttext("Don't touch.")
}


function get_goal_text(pl)
{
	return ttext("Wait for all tests to pass.")
}


function get_info_text(pl)
{
	if (error_msg != null) {
		// an error ocurred
		return error_msg
	}

	local msg = ttext("{ndone}/{ntests} completed.")
	msg.ndone = num_tests_done
	msg.ntests = num_tests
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


function start()
{
	run_all_tests()
	world.quit_game()
}


function resume_game()
{
	run_all_tests()
	world.quit_game()
}


function is_scenario_completed(pl)
{
	if (error_msg != null) {
		return -1
	}
	else if (num_tests == 0) {
		return 100
	}

	return (100*num_tests_done) / num_tests
}
