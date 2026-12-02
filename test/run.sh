#!/bin/sh
# Host checks for the cap, the free-space rules, and the WAV header.
# The patch check needs a checkout of open-mpc/mpc-vst-plugins.
set -eu
cd "$(dirname "$0")/.."
out="${TMPDIR:-/tmp}/recorder_test"
cc -std=gnu11 -O1 -Wall -Wextra -pthread -o "$out" test/recorder_test.c src/recorder.c -lm
"$out"

MPC_VST="${MPC_VST:-${OPEN_MPC:-}}"
if [ -z "$MPC_VST" ] && [ -f ../open-mpc/wrapper/vst2_wrap.c ]; then
  MPC_VST="$(cd ../open-mpc && pwd)"
fi
if [ -n "$MPC_VST" ] && [ -f "$MPC_VST/wrapper/vst2_wrap.c" ]; then
  patched="${TMPDIR:-/tmp}/vst2_wrap_recorder.c"
  python3 tools/passthrough_wrap.py "$MPC_VST/wrapper/vst2_wrap.c" "$patched"
  grep -q recorder-float-passthrough "$patched"
  grep -q mpc_tape_listen "$patched"
  echo "PATCH OK"
else
  echo "SKIP patch check: set MPC_VST to open-mpc/mpc-vst-plugins" >&2
  exit 1
fi
