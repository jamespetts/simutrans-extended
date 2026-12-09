//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//
// Depot overhaul followed by save/reload: the rail fixture's locomotive is
// made due for overhaul, the Consist runs its lap and enters OVERHAUL at the
// depot with its depot jobs queued. The case then prints
// "RUNTIME CASE maintenance-reload READY" and holds in OVERHAUL while a
// network client joins the server, so that the server saves its state, sends
// that save to the client and loads it again. After the load the case
// re-asserts the in-overhaul state with its depot jobs queued in the rebuilt
// maintenance queue, prints "RUNTIME CASE maintenance-reload RESTORED" and
// passes only after the restored Consist stays in OVERHAUL with a falling
// service wait. The preserved join save is then loaded by a fresh offline
// process, which must print RESTORED and PASS again.
//
// Run through scripts/run-pending-runtime-reload-tests.ps1 or .sh with the
// maintenance-reload selector, harness and scenario name; see those runners.
// This case is not part of scripts/run-pending-runtime-tests.sh.
//

case_kind <- "maintenance-reload"
maintenance_rail_case <- true
maintenance_overhaul_case <- true
maintenance_reload_case <- true
include("maintenance-harness")
