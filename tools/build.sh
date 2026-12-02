#!/bin/sh
# Build Recorder for MPC OS 3.x: skin and params from open-mpc, then both
# CPU .so files with the float passthrough wrapper.
#   MPC_VST=/path/to/mpc-vst-plugins sh tools/build.sh
set -eu
cd "$(dirname "$0")/.."
MPC_VST="${MPC_VST:-${OPEN_MPC:-}}"
if [ -z "$MPC_VST" ] || [ ! -f "$MPC_VST/tools/build_port.sh" ]; then
  echo "Set MPC_VST to a checkout of https://github.com/open-mpc/mpc-vst-plugins" >&2
  exit 1
fi

"$MPC_VST/tools/build_port.sh" "$PWD/vst/vst.json" all
python3 tools/passthrough_wrap.py "$MPC_VST/wrapper/vst2_wrap.c" vst/build/vst2_wrap.c

U="$(id -u):$(id -g)"
compile() {
  img="$1"
  plat="$2"
  out="$3"
  mkdir -p "$(dirname "$out")"
  docker run --rm --platform "$plat" -u "$U" \
    -v "$PWD":/src -v "$MPC_VST":/mv:ro -w /src "$img" \
    bash -euc "
      gcc -O2 -Wall -Wextra -Wno-unused-parameter -fPIC -shared -fvisibility=hidden -std=gnu11 \
          -pthread -Ivst/build -I/mv/wrapper \
          src/recorder.c src/engine.c vst/build/vst2_wrap.c \
          -pthread -lm -ldl -Wl,--no-undefined \
          -o '$out'
      strip '$out'
      echo \"exported: \$(readelf --dyn-syms -W '$out' | grep -E ' GLOBAL .* [0-9]+ [A-Za-z]' | grep -v UND | awk '{print \$8}' | tr '\n' ' ')\"
      echo \"highest glibc: \$(readelf -V '$out' | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)\"
    "
  if ! strings "$out" | grep -q recorder-float-passthrough; then
    echo "missing float passthrough marker in $out" >&2
    exit 1
  fi
}

# 32-bit ARM, MPC One / Live / X / Force. glibc 2.31 (bullseye) so the .so loads on OS 3.x.
compile arm32v7/gcc:11-bullseye linux/arm/v7 vst/build/recorder.so
# 64-bit ARM, MPC Gen2. bookworm is fine: Gen2 is OS 3.x only.
compile arm64v8/gcc:12-bookworm linux/arm64 vst/build/aarch64/recorder.so

echo "armv7:   vst/build/recorder.so"
echo "aarch64: vst/build/aarch64/recorder.so"
