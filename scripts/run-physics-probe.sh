#!/usr/bin/env bash
#
# Simutrans-Extended physics identity harness runner.
#
# Runs the engine with -physics_probe against a compiled pakset. The harness
# builds the formations in ai/ex-15/physics-identities.md in memory, runs one
# real movement frame and one real charge for each, and checks the mass,
# rolling, way-base, drag, force, work, charge, traction-share and sign
# identities. It exits 0 only when every check passes.
#
# The engine must be a build that contains physics_probe.cc (the normal engine
# binary does). The pakset must be compiled for the same object version as the
# engine; in CI this is the pinned commit in tests/pakset-pin.tab.
#
# Usage: run-physics-probe.sh [options]
#   --exe PATH           simutrans binary (default: <repo>/simutrans-extended)
#   --workdir DIR        transient work directory (default: <repo>/ai/temp/physics-probe)
#   --pakset NAME        pakset dir name under <repo>/simutrans/ (default: pak128.Britain-Ex)
#   --objects NAME       -objects name / pakset link name in workdir (default: pak128.Britain-Ex)
#   --timeout SECONDS    watchdog (default: 900)
#   --clean              remove the workdir and exit
#
# All transient state lives under ai/temp/ (gitignored). A missing named object
# skips only that scenario; the harness prints PHYSICS-PROBE: SKIP for it.

set -u
set -o pipefail

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(dirname -- "$script_dir")

EXE=""
WORKDIR=""
PAKSET="pak128.Britain-Ex"
OBJECTS="pak128.Britain-Ex"
TIMEOUT_S=900
CLEAN=0

usage() {
	cat <<EOF
Usage: run-physics-probe.sh [options]
  --exe PATH           simutrans binary (default: <repo>/simutrans-extended)
  --workdir DIR        transient work directory (default: <repo>/ai/temp/physics-probe)
  --pakset NAME        pakset dir name under <repo>/simutrans/ (default: $PAKSET)
  --objects NAME       -objects name / pakset link name in workdir (default: $OBJECTS)
  --timeout SECONDS    watchdog (default: $TIMEOUT_S)
  --clean              remove the workdir and exit
EOF
}

while [[ $# -gt 0 ]]; do
	case "$1" in
		--exe) EXE="$2"; shift 2 ;;
		--workdir) WORKDIR="$2"; shift 2 ;;
		--pakset) PAKSET="$2"; shift 2 ;;
		--objects) OBJECTS="$2"; shift 2 ;;
		--timeout) TIMEOUT_S="$2"; shift 2 ;;
		--clean) CLEAN=1; shift ;;
		-h|--help) usage; exit 0 ;;
		*) echo "FAIL: unknown argument: $1"; usage; exit 1 ;;
	esac
done

[[ -n "$EXE" ]]     || EXE="$repo/simutrans-extended"
[[ -n "$WORKDIR" ]] || WORKDIR="$repo/ai/temp/physics-probe"

if [[ "$CLEAN" -eq 1 ]]; then
	[[ -d "$WORKDIR" ]] && rm -rf -- "$WORKDIR"
	echo "CLEAN: removed $WORKDIR"
	exit 0
fi

[[ -f "$EXE" ]] || { echo "FAIL: missing engine binary $EXE"; exit 1; }
# The script changes to the work directory before running the engine, so the
# executable path must be absolute.
EXE=$(cd -- "$(dirname -- "$EXE")" && pwd)/$(basename -- "$EXE")
pak_target="$repo/simutrans/$PAKSET"
[[ -d "$pak_target" ]] || { echo "FAIL: missing pakset $pak_target"; exit 1; }

# Idempotent workdir setup. The engine needs config, text, font and themes
# beside the pakset link.
mkdir -p "$WORKDIR"
ln -sfn -- "$pak_target" "$WORKDIR/$OBJECTS"
for d in config text font themes; do
	ln -sfn -- "$repo/simutrans/$d" "$WORKDIR/$d"
done

cd "$WORKDIR" || exit 1

export ASAN_OPTIONS="${ASAN_OPTIONS:-print_stacktrace=1 abort_on_error=1 detect_leaks=0}"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1 abort_on_error=1}"
export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-dummy}"
export SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-dummy}"

rm -f -- physics-probe.csv probe.out probe.err
timeout -k 5 "$TIMEOUT_S" "$EXE" \
	-set_workdir "$WORKDIR" -singleuser -objects "$OBJECTS" \
	-generate_map -map_size 64,64 -map_seed 1 \
	-map_towns 0 -map_factories 0 -map_attractions 0 -map_water_level -2 \
	-nosound -nomidi -lang en -physics_probe \
	> "$WORKDIR/probe.out" 2> "$WORKDIR/probe.err"
code=$?

if [[ $code -eq 124 || $code -eq 137 ]]; then
	echo "RESULT: FAIL (physics probe timed out after ${TIMEOUT_S}s)"
	exit 1
fi

grep -E '^PHYSICS-PROBE: (RESULT|SKIP|exit status)' -- "$WORKDIR/probe.out" || true
grep -E '^PHYSICS-PROBE: FAIL' -- "$WORKDIR/probe.out" | head -40 || true

if [[ $code -ne 0 ]]; then
	echo "RESULT: FAIL (physics probe exit code $code; see $WORKDIR/physics-probe.csv and probe.out)"
	exit 1
fi

echo "RESULT: PASS (physics probe)"
exit 0
