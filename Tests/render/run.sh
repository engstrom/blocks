#!/usr/bin/env bash
# Renders every preset in Assets/ and compares it with the reference in Tests/render/golden/.
#
#   Tests/render/run.sh <path-to-blocks_render>           compare against the references
#   Tests/render/run.sh <path-to-blocks_render> --bless   replace the references
#
# Set KEEP_RENDERS=1 to keep the new renders for listening; otherwise they're deleted on exit.
#
# Only bless after listening to what changed. A difference is the test working.
set -u

renderer="${1:?usage: run.sh <path-to-blocks_render> [--bless]}"
mode="${2:-}"
root="$(cd "$(dirname "$0")/../.." && pwd)"
golden="$root/Tests/render/golden"
failed=0
if [ "$mode" != "--bless" ]; then
  out="$(mktemp -d)"
  [ "${KEEP_RENDERS:-}" = "1" ] || trap 'rm -rf "$out"' EXIT
fi

for preset in "$root"/Assets/*.blocks; do
  name="$(basename "$preset" .blocks)"
  if [ "$mode" = "--bless" ]; then
    mkdir -p "$golden"
    "$renderer" render "$preset" "$golden/$name.flac" || failed=1
    continue
  fi
  if [ ! -f "$golden/$name.flac" ]; then
    echo "$name: FAIL, no reference (run with --bless to create one)"
    failed=1
    continue
  fi
  "$renderer" render "$preset" "$out/$name.flac" > /dev/null || { echo "$name: FAIL, render exited with an error"; failed=1; continue; }
  "$renderer" compare "$out/$name.flac" "$golden/$name.flac" || failed=1
done

[ "$mode" != "--bless" ] && [ "${KEEP_RENDERS:-}" = "1" ] && echo "renders kept in $out"
exit $failed
