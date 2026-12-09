#!/bin/bash
set -e


pushd simutrans
# -debug 1 keeps the suite's own prints and script errors but suppresses the
# per-step warning log, which dominates load and run time. -fast_forward runs
# the simulation as fast as the machine allows; the suite asserts API state, not
# wall-clock timing.
../simutrans-extended -use_workdir -objects pak128.britain-ex-nightly -lang en -scenario automated-tests -debug 1 -nomidi -nosound -fast_forward 2>&1 | ts -s | tee output.log &
pid=$!

result=1
# Optional overall timeout in seconds; the CI job has its own 10 minute limit.
timeout_seconds=${AUTOMATED_TESTS_TIMEOUT:-600}
start_time=$SECONDS

# The test scenario calls world.quit_game() after run_all_tests(), so the
# game exits by itself. Check the log markers before the process-exit check:
# a clean exit is a pass, not a crash.
while :
do
	sleep 1

	if [[ -n "$(grep 'Tests completed successfully.' output.log)" ]]
	then
		echo "Tests completed successfully."
		kill %1 2>/dev/null || true
		result=0
		break
	fi

	if [[ -n "$(grep 'TEST FAILED:' output.log)" ]]
	then
		# a single test reported an assertion or script failure
		echo "Test failed: $(grep 'TEST FAILED:' output.log | head -n 1)"
		kill %1 2>/dev/null || true
		result=1
		break
	fi

	# The startup warning "error [suspended] calling start" also occurs when
	# the first scripted tool call suspends normally and is resumed later.
	# The overall timeout below detects a call that is never resumed.

	if [[ -n "$(grep 'error \[Call function failed\] calling' output.log)" ||
	      -n "$(grep 'error \[Reading / compiling script failed] calling' output.log)" ||
	      -n "$(grep '</error>' output.log)" ]]
	then
		echo "Test failed: script error"
		kill %1 2>/dev/null || true
		result=1
		break
	fi

	if [[ ! -d /proc/$pid/ ]]
	then
		echo "Process exited without a completion marker (test failed)"
		result=1
		break
	fi

	if (( SECONDS - start_time >= timeout_seconds ))
	then
		echo "Test failed: timed out after ${timeout_seconds} seconds"
		kill %1 2>/dev/null || true
		result=1
		break
	fi
done

popd

exit $result
