//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// A westbound holder loads at a through stop while a second convoy scheduled
// to stop at the same stop approaches from behind. The follower must wait on
// the tile before the stop and pull into the released stand, not enter the
// stop tile and stop in the travel lane beside the holder. The westbound
// vehicle stops at the middle of the halt tile rather than at its end.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with road-harness.nut and empty-16x16.sve in the pakset scenario directory.
//

case_kind <- "stop-wait-westbound"
include("road-harness")
