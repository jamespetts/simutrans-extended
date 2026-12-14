//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Same-type rotation case: a collector whose trailing vehicle is tired takes a
// fully replenished vehicle of the same type from the stop's laid-over pool.
// The second order slot carries the Replace Flag, and the pool holds the tired
// candidate first, so the case fails if the matcher keeps either the vehicle
// already in the position or the first pool candidate.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with rotation-harness.nut and empty-16x16.sve in the pakset scenario
// directory.
//

case_kind <- "fresh-preference"
include("rotation-harness")
