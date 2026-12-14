//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Tractor and trailer exchange with two trailer types. A cab arrives at the
// swap stop with trailer A. The swap order keeps the cab and takes trailer B of
// a different type from the stop's laid-over pool, so trailer A becomes loose.
// The cab takes trailer B to the destination terminal and a one-slot order
// there detaches trailer B. The cab returns to the swap stop and collects
// trailer A. The case asserts the vehicle sequence at each stage, the contents
// of both stops' pools, and the recipient setting of each released trailer.
//
// The same-type variant, which relies on the Replace Flag instead of a type
// difference, is the trailer-swap-same-type case.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with road-harness.nut and empty-16x16.sve in the pakset scenario directory.
//

case_kind <- "trailer-swap"
include("road-harness")
