#!/usr/bin/env bash
# Renders every preset in Assets/ and compares it with the reference in Tests/render/golden/<platform>/.
#
#   Tests/render/run.sh <path-to-blocks_render>           compare against the references
#   Tests/render/run.sh <path-to-blocks_render> --bless   replace this platform's references
#
# Each platform has its own references because the same preset renders with different samples on each one.
# Without a machine for one, take its renders from the CI run's "<os>-renders" artifact, uploaded when the tests fail.
#
# Set KEEP_RENDERS=1 to keep the new renders for listening; otherwise they're deleted on exit.
#
# Only bless after listening to what changed. A difference is the test working.
set -u

renderer="${1:?usage: run.sh <path-to-blocks_render> [--bless]}"
mode="${2:-}"
root="$(cd "$(dirname "$0")/../.." && pwd)"
if ! platform="$("$renderer" platform)"; then
  echo "$renderer did not name its platform. If the file exists, it may be out of date: rebuild blocks_render." >&2
  exit 2
fi
# A Windows build ends its lines with \r\n.
platform="${platform%$'\r'}"
golden="$root/Tests/render/golden/$platform"
if [ -n "$mode" ] && [ "$mode" != "--bless" ]; then
  echo "unknown option: $mode (usage: run.sh <path-to-blocks_render> [--bless])" >&2
  exit 2
fi
failed=0
if [ "$mode" != "--bless" ]; then
  # The explicit path is for macOS, whose mktemp ignores TMPDIR.
  out="$(mktemp -d "${TMPDIR:-/tmp}/blocks-render.XXXXXX")" || exit 2
  [ "${KEEP_RENDERS:-}" = "1" ] || trap 'rm -rf "$out"' EXIT
fi

for preset in "$root"/Assets/*.blocks; do
  name="$(basename "$preset" .blocks)"
  if [ "$mode" = "--bless" ]; then
    mkdir -p "$golden"
    "$renderer" render "$preset" "$golden/$name.flac" || failed=1
    continue
  fi
  "$renderer" render "$preset" "$out/$name.flac" > /dev/null || { echo "$name: FAIL, render exited with an error"; failed=1; continue; }
  if [ ! -f "$golden/$name.flac" ]; then
    echo "$name: FAIL, no $platform reference (run with --bless to create one)"
    failed=1
    continue
  fi
  "$renderer" compare "$out/$name.flac" "$golden/$name.flac" || failed=1
done

if [ "$mode" != "--bless" ]; then
  "$renderer" reverb-check || failed=1
  # Its sequenced modulation follows the host's position, so a lost clock changes the audio.
  "$renderer" playhead-check "$root/Assets/emily SEQ silicon greeting.blocks" || failed=1
  "$renderer" instance-check "$root"/Assets/*.blocks || failed=1
  "$renderer" add-remove-check "$root/Assets/phritz a kick.blocks" || failed=1
  "$renderer" modulation-check || failed=1
  "$renderer" modulatable-check || failed=1
  "$renderer" paste-check || failed=1
  "$renderer" preset-file-check || failed=1
  "$renderer" lfo-check || failed=1
  "$renderer" limit-check || failed=1
  "$renderer" unknown-check || failed=1
  "$renderer" reload-check || failed=1
  "$renderer" defaults-check || failed=1
  "$renderer" edit-check || failed=1

  for reference in "$golden"/*.flac; do
    [ -e "$reference" ] || continue
    name="$(basename "$reference" .flac)"
    if [ ! -f "$root/Assets/$name.blocks" ]; then
      echo "$name: FAIL, reference has no matching preset in Assets/ (delete it or restore the preset)"
      failed=1
    fi
  done
fi

[ "$mode" != "--bless" ] && [ "${KEEP_RENDERS:-}" = "1" ] && echo "renders kept in $out"
exit $failed
