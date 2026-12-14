//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Same-type rotation followed by save/reload. The donor releases a tired and a
// fresh vehicle into the pool, the case prints READY, and a loopback client
// joins so that the server saves, transfers and reloads its state. The loaded
// world must still carry the collector's Replace Flag in the second order slot.
// The case re-asserts the flag from the loaded schedule and passes; the runtime
// rotation itself is covered by the fresh-preference case. A fresh offline load
// of the join save repeats the restored assertion.
//
// Run scripts/run-pending-runtime-reload-tests.ps1 (Windows) or .sh with:
//   case rotation-reload
//   scenario pending-runtime-rotation-reload
//   selector tests/pending-runtime/rotation-reload/scenario.nut
//   harness tests/pending-runtime/rotation-harness.nut
//   harness name rotation-harness
//

case_kind <- "rotation-reload"
include("rotation-harness")
