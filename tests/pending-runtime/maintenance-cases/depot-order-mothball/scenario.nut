//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Depot maintenance runtime case: a line-bound rail convoy visits a depot with
// a Depot Consist Order that needs a spare vehicle from the Depot Vehicle Pool.
// The spare is mothballed. The assembly must not use it: the original convoy
// keeps its Lead Vehicle and the spare stays in the pool. When the case
// releases the spare, the assembly forms the ordered consist and departs.
//
// See maintenance-harness.nut for the fixture and the assertions.
//
// Run through scripts/run-pending-runtime-tests.sh:
//
//   PENDING_RUNTIME_CASES=depot-order-mothball scripts/run-pending-runtime-tests.sh
//

case_kind <- "depot-order-mothball"
maintenance_rail_case <- true
maintenance_depot_order_mothball_case <- true
include("maintenance-harness")
