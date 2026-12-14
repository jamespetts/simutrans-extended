//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Loose-stock replenishment cycle with rail stock: a tired rail vehicle is left
// loose at a halt that can replenish its transport type. The halt refreshes the
// range of loose stock that has stood for its replenishment duration when a
// Convoy first visits it, so a later collector whose second order slot carries
// the Replace Flag takes the replenished vehicle. The rotation half (the
// collector takes a replenished pool vehicle in preference to a tired
// candidate) is covered by the fresh-preference case.
//
// The fixture pakset, pak128.Britain-Ex, has no rail station building or station
// extension with replenish_enable() for the rail waytype, so a rail halt cannot
// be a replenishment point and this case fails in setup with that message. It is
// kept as the rail coverage for a pakset that adds such a facility. The road
// horse-replenish case covers the same rule with the StagingInn stop.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with rotation-harness.nut and empty-16x16.sve in the pakset scenario
// directory.
//

case_kind <- "replenish-cycle"
include("rotation-harness")
