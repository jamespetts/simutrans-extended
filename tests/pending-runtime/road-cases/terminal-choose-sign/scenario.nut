//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// A road choose sign on the approach to a terminal must not reduce the terminal to one usable stand: four convoys hold four different stands and all four load at once.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with road-harness.nut and empty-16x16.sve in the pakset scenario directory.
//

case_kind <- "terminal-choose-sign"
include("road-harness")
