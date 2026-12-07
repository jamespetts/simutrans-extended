//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// A holder reverses at a through stop while a second convoy scheduled to stop
// at the same stop waits behind it. Once the holder has reversed it stands on
// the other side of the road, so the follower must enter the stop and load
// while the holder is still on the stop tile.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with road-harness.nut and empty-16x16.sve in the pakset scenario directory.
//

case_kind <- "reverse-stop-wait"
include("road-harness")
