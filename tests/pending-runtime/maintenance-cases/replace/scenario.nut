//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Immediate replacement runtime case: the road Convoy starts on its line, an
// immediate replacement recipe is applied through the replacement tool, and the
// Consist must be rebuilt at the depot and resume service. The case uses the
// scrap disposal, so it also covers the path that deletes the old vehicles
// before the replacement is appended. The replace-sale case covers the sale
// disposal and the recipe parser's preservation of it. Both cases cover
// replace_data_t::sprintf_replace()/sscanf_replace() and the depot replacement
// path together.
//
// See maintenance-harness.nut for the fixture and the assertions.
//
// Run through scripts/run-pending-runtime-tests.sh:
//
//   PENDING_RUNTIME_CASES=replace scripts/run-pending-runtime-tests.sh
//

case_kind <- "replace"
maintenance_rail_case <- false
maintenance_replace_case <- true
include("maintenance-harness")
