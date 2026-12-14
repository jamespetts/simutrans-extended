//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Tractor and trailer exchange with one trailer type. The cab arrives at the
// swap stop with trailer A. The swap order keeps the cab and names the same
// trailer type with the Replace Flag, so the position must not keep trailer A:
// trailer B is taken from the stop's laid-over pool and trailer A becomes
// loose. The cab takes trailer B to the destination terminal, where a one-slot
// order detaches it; the cab returns to the swap stop and collects trailer A.
// Because both trailers have the same type, the case identifies the displaced
// trailer by the tick at which it became loose.
//
// The two-type variant is the trailer-swap case.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with road-harness.nut and empty-16x16.sve in the pakset scenario directory.
//

case_kind <- "trailer-swap-same-type"
include("road-harness")
