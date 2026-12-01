//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Manual withdrawal runtime case: one line-bound Convoy runs under a line target
// of 2, so the target comparison in depot_t::should_hold_convoy() is false at
// every depot departure. The case withdraws the running Convoy with the Convoy
// detail window's withdraw control. The Convoy must still be held in INITIAL
// after its depot visit, stay in the depot's convoy list, and resume service
// when the player starts it from the depot.
//
// See maintenance-harness.nut for the fixture and the assertions.
//
// Run through scripts/run-pending-runtime-tests.sh:
//
//   PENDING_RUNTIME_CASES=manual-withdraw scripts/run-pending-runtime-tests.sh
//

case_kind <- "manual-withdraw"
maintenance_rail_case <- true
maintenance_manual_withdraw_case <- true
include("maintenance-harness")
