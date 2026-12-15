//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// A consist order failure that names the slot, type and reason, and the
// electrification route failure that names its cause and remedy: a train with
// an electric locomotive arrives at the electrification boundary with an
// outbound order whose Replace slot names a non-electric locomotive, but no
// such vehicle stands in the train or at the stop. The order fails, the
// warning names position 1, the missing type and the no-other-candidate
// reason, and the train keeps its consist. It then cannot route beyond the
// boundary; the NO_ROUTE self-healing posts the electrification cause with the
// locomotive-change remedy and sends the train back to the depot. The script
// asserts the unchanged consist and the depot return; the runner asserts the
// two warning texts in the log.
//
// Run through scripts/run-pending-runtime-tests.sh, which stages this file
// with rotation-harness.nut and the fixture maps in the pakset scenario
// directory. The case needs the 1992 fixture map, because the plain empty world
// predates the overhead line that the case builds.
//

case_kind <- "boundary-missing-candidate"
include("rotation-harness")