//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Manual withdrawal on the road fixture runtime case: the road Convoy is
// dispatched by the line's target, withdrawn while it is running, and held in
// INITIAL. The case enables simplified maintenance and clears the vehicle's
// maintenance distances, then starts the Convoy from the depot and checks that
// it resumes service.
//
// See maintenance-harness.nut for the fixture and the assertions.
//
// Run through scripts/run-pending-runtime-tests.sh:
//
//   PENDING_RUNTIME_CASES=withdraw-clean scripts/run-pending-runtime-tests.sh
//

case_kind <- "withdraw-clean"
maintenance_rail_case <- false
maintenance_manual_withdraw_case <- true
maintenance_withdraw_clean_case <- true
include("maintenance-harness")
