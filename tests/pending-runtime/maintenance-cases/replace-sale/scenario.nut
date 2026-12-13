//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Immediate replacement runtime case with the "put up for sale" disposal. The
// road Convoy starts on its line, an immediate replacement recipe is applied
// through the replacement tool, and the Consist must be rebuilt at the depot
// and resume service. The case first checks that the recipe parser preserved
// the sale choice; before the parser fix, sale was reconstructed as scrap.
//
// See maintenance-harness.nut for the fixture and the assertions.
//
// Run through scripts/run-pending-runtime-tests.sh:
//
//   PENDING_RUNTIME_CASES=replace-sale scripts/run-pending-runtime-tests.sh
//

case_kind <- "replace-sale"
maintenance_rail_case <- false
maintenance_replace_case <- true
maintenance_replace_disposal <- 1
include("maintenance-harness")
