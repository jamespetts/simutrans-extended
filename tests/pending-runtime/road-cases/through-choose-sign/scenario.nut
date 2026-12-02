//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// A road choose sign before a through stop: two convoys reserve the stop's stand at the sign, pull over on arrival and take the released stand in turn.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with road-harness.nut and empty-16x16.sve in the pakset scenario directory.
//

case_kind <- "through-choose-sign"
include("road-harness")
