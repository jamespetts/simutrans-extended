#!/usr/bin/env bash
#
# Assemble Simutrans-Extended-Complete.zip from the tracked simutrans/ data in an
# engine checkout and overlay directories containing platform binaries and a pakset.
#
# Usage: .github/assemble-complete-package.sh <engine-repo> <output.zip> <overlay-dir> [<overlay-dir> ...]
#
# Each overlay directory is copied into the package's simutrans/ directory. The
# caller supplies the Windows binaries, the Linux binaries and the extracted
# pakset directory as overlays. The script fails if a required data directory,
# binary or the pakset directory is missing after the overlays are copied.
set -euo pipefail

if [ "$#" -lt 3 ]; then
  echo "usage: $0 <engine-repo> <output.zip> <overlay-dir> [<overlay-dir> ...]" >&2
  exit 2
fi

repo=$1
output=$2
shift 2
if ! git -C "$repo" rev-parse --git-dir >/dev/null 2>&1; then
  echo "::error::Engine repository not found: $repo" >&2
  exit 1
fi
case "$output" in
  /*) ;;
  *) output="$PWD/$output" ;;
esac

staging=$(mktemp -d)
trap 'rm -rf "$staging"' EXIT

# Take only tracked files from the checked-out engine revision, so local build
# products and ignored files never enter the package.
git -C "$repo" archive HEAD simutrans | tar -x -C "$staging"

for overlay in "$@"; do
  if [ ! -d "$overlay" ]; then
    echo "::error::Overlay directory not found: $overlay" >&2
    exit 1
  fi
  cp -a "$overlay/." "$staging/simutrans/"
done

for path in \
  simutrans/config/simuconf.tab \
  simutrans/font \
  simutrans/text \
  simutrans/themes \
  simutrans/pak128.Britain-Ex \
  simutrans/simutrans-extended \
  simutrans/simutrans-extended.exe \
  simutrans/simutrans-extended-server \
  simutrans/simutrans-extended-server.exe \
  simutrans/makeobj-extended \
  simutrans/makeobj-extended.exe \
  simutrans/nettool-extended \
  simutrans/nettool-extended.exe
do
  if [ ! -e "$staging/$path" ]; then
    echo "::error::Required package path missing: $path" >&2
    exit 1
  fi
done

# Linux binaries need execute permission in the zip; artifact extraction can drop it.
chmod +x \
  "$staging/simutrans/simutrans-extended" \
  "$staging/simutrans/simutrans-extended-server" \
  "$staging/simutrans/makeobj-extended" \
  "$staging/simutrans/nettool-extended"

mkdir -p "$(dirname "$output")"
rm -f "$output"
(cd "$staging" && zip -r -q "$output" simutrans)
unzip -tq "$output" >/dev/null
echo "Created $output ($(du -h "$output" | cut -f1))"
