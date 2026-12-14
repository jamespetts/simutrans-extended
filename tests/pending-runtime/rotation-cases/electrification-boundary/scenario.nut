//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Locomotive replacement at an electrification boundary: a train arrives at
// the boundary stop with an electric locomotive and two coaches. The outbound
// boundary order names a non-electric (steam) locomotive that waits in the
// stop's laid-over pool, so the electric locomotive is displaced into the pool
// and the steam locomotive is attached. The train runs beyond the boundary on
// the unelectrified section and returns. Its return boundary entry is a
// separate schedule entry, not a mirrored one, and names the electric
// locomotive, so the steam locomotive is displaced and the electric
// locomotive is reattached. The two coaches are unchanged throughout.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with rotation-harness.nut and the fixture maps in the pakset scenario
// directory. The case needs the 1992 fixture map, because the plain empty world
// predates the overhead line that the case builds.
//

case_kind <- "electrification-boundary"
include("rotation-harness")
