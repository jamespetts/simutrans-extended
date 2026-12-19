//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Depot maintenance runtime case: a rail convoy visits a depot with a
// non-blank Depot Consist Order whose released vehicles are reserved to
// another line. On arrival the convoy decomposes and the non-Lead vehicles go
// to the Depot Vehicle Pool with that recipient. Depot Assembly must not draw
// them into the original Convoy, because their recipient does not permit it;
// the Lead Vehicle stays in the depot alone.
//
// See maintenance-harness.nut for the fixture and the assertions.
//
// Run through scripts/run-pending-runtime-tests.sh:
//
//   PENDING_RUNTIME_CASES=depot-order-recipient scripts/run-pending-runtime-tests.sh
//

case_kind <- "depot-order-recipient"
maintenance_rail_case <- true
maintenance_depot_order_recipient_case <- true
include("maintenance-harness")
