//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Loose-stock replenishment at a road halt. A horse is released tired into the
// laid-over pool of a halt with a StagingInn station extension, whose descriptor
// has replenish_enable() for the road waytype. The case waits until the horse
// has stood for longer than its replenishment duration, then starts a collector
// whose second order slot carries the Replace Flag. A halt refreshes loose stock
// that is due for replenishment when a Convoy first visits it, so the horse is
// still tired while it stands alone and is fresh when the slot runs. The case
// asserts that the collector took the replenished horse and left its own tired
// horse in the pool.
//
// vehicle_desc_t::get_replenishment_seconds() is not readable from a script, so
// the waiting bound is one 128th of a world month (8200 ticks), which exceeds
// the replenishment duration of the fixture stock.
//
// The rail variant, which needs a rail replenishment facility that this pakset
// does not have, is rotation-cases/replenish-cycle.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with road-harness.nut and empty-16x16.sve in the pakset scenario directory.
//

case_kind <- "horse-replenish"
include("road-harness")
