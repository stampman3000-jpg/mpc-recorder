Global rules: also follow ~/agents/AGENTS.md (Johnny's shared rules for all agents).

# Agents

For the next agent. Stampman3000 is a hobby builder. Explain in plain language, and keep a change small enough that he can hear it on the MPC. The README is the page for people. This file is the map and the rules.

## What this is

Recorder is a stereo insert effect. It is meant to sit on the MPC master bus. The mix passes through untouched, and Arm / Record / Stop write a stereo PCM WAV at the session sample rate. The format is 24-bit by default, with 16-bit and 8-bit options. Max Length is 5, 10, 20, 30, or 60 minutes, or 2 hours. The default is 10 minutes. The take stops at the cap, or earlier if the card would drop below a 64 MB margin. Record refuses a length and format that would exceed the classic WAV 4 GiB limit.

Recorder 1.0.0 passed hardware takes on a Gen 1 MPC One (armv7), OS 3.10.1.12. Gen 2 (aarch64) is packaged and untested on hardware. Recorder 1.1.0 is awaiting a hardware pass. `tested.json` records completed device tests.

## Where the code is

- `src/recorder.c` is the recorder. The audio thread measures the input peak on every block and packs the ring only while recording. Length and bit depth lock at Record. A side thread writes up to 2048 frames at a time and rewrites and syncs the WAV header about once a second so a power cut leaves a playable file. The last second can be missing. A full ring (about six seconds at 44.1 kHz, less if a test shrinks it) stops the take with "Disk too slow" while the mix keeps playing.
- Folder finding, the timestamped name, and the 44-byte header follow Tributary's `src/capture.c`. The folder is `Recorder` on the same card as `Tributary Captures`, beside it, not inside it. Names look like `Recorder_20261202-201530.wav`. A second take in the same second gets `-2`.
- `src/engine.c` is the open-mpc engine. `process()` only copies int16 and does not record. The real audio path is `mpc_tape_listen()` in `recorder.c`.
- `tools/passthrough_wrap.py` copies `wrapper/vst2_wrap.c` from the open-mpc checkout and inserts the float copy. The stock effect wrapper quantises the bus to 16-bit. Do not ship a binary built from the unpatched wrapper. `strings recorder.so` must contain `recorder-float-passthrough`.
- `vst/` is the description `tools/build_port.sh` reads: `vst.json`, `params.json`, `params.lock`, `layout.conf`. The wrapper source stays in the open-mpc checkout. `vst/build/` is compiler output, including the patched wrapper, and is not committed.
- `vst/skin_post.py` draws the Bench faceplate and sprites. The six Max Length keys and the three WAV Format keys each share a focus stop. The first Q-Link column holds length and transport. WAV Format uses the top Q-Link in the second column. The peak meter uses Open MPC's display-only filmstrip under the state word, and the clocks and status use native Value labels.
- Parameter 0 is `pad`. The MPC host slams parameter 0 to the end of its range and back on insert and on STOP. `pad` ignores that. Do not put Length at index 0, and do not reorder `params.lock`.
- `test/recorder_test.c` checks the minute table, RIFF limits, PCM packing and headers, format-aware free space, settings restore, the meter, the cap, and writer stops. `test/run.sh` also checks that the passthrough patch still matches this open-mpc wrapper.

## Build

Docker has to be running. `MPC_VST` (or `OPEN_MPC`) points at a checkout of https://github.com/open-mpc/mpc-vst-plugins. The patch was written against commit `186718df51cddce58b607988171bd2dce3bb2ae5`. If `tools/passthrough_wrap.py` exits because the anchor moved, stop and read the new `run_block` before changing the patch. Do not quietly fall back to the int16 path.

```
sh test/run.sh
MPC_VST=/path/to/mpc-vst-plugins sh tools/build.sh
```

`test/run.sh` must print `ALL PASSED` and `PATCH OK`.

`tools/build.sh` runs `build_port.sh` for the skin and `params.h`, then compiles again with the patched wrapper. Flags, both times:

- `-O2 -Wall -Wextra -Wno-unused-parameter -fPIC -shared -fvisibility=hidden -std=gnu11`
- `-pthread -Ivst/build -I$MPC_VST/wrapper`
- link `-pthread -lm -ldl -Wl,--no-undefined`

Images:

- armv7, `pluginList-arm`: `arm32v7/gcc:11-bullseye`, `--platform linux/arm/v7`. Output `vst/build/recorder.so`.
- aarch64, `pluginList-arm-64bit`: `arm64v8/gcc:12-bookworm`, `--platform linux/arm64`. Output `vst/build/aarch64/recorder.so`.

The build needs glibc from those images (2.31 on the 32-bit one). This is MPC OS 3.x. Do not add an OS 2.x target.

Do not commit `vst/build/`, `dist/`, `*.so`, `*.zip`, or any other binary.

## Test

```
sh test/run.sh
```

A real master insert still needs the MPC. The host test does not load the plugin in the official SDK host-sim.

CI runs the host checks and builds both targets before `python3 tools/ci_release_check.py` packages and validates the workflow artifacts.

## Release

Do not create a GitHub remote, push, or cut a release unless Johnny asks. When he does, catalogue zips go through the open-mpc checkout:

```
"$MPC_VST/tools/release.py" --so vst/build/recorder.so \
    --skin "vst/build/skin/Stampman3000 - VST - Recorder" \
    --entry vst/build/pluginlist-entry.xml --version 1.1.0 \
    --about "Records the MPC master bus to a stereo WAV in 24, 16, or 8 bits." \
    --repo stampman3000-jpg/mpc-recorder --license GPL-3.0-only --id recorder \
    -o dist
"$MPC_VST/tools/catalog_check.py" dist/Recorder-1.1.0-mpc-armv7.zip --catalog
```

Repeat `release.py` for `vst/build/aarch64/recorder.so` and check the aarch64 zip, or use `OPEN_MPC="$MPC_VST" python3 tools/ci_release_check.py` for both. The catalogue reads `*-mpc-armv7.zip` unless the entry says otherwise. Keep the uid `Recr` (`52656372`) and the file name `recorder.so` fixed.

Never replace or delete a published release zip. A fix gets a new version beside the old one.

## Rules

- Run builds, tests, file edits, local git commits, and local Docker without asking.
- Stop and ask before touching the MPC (ssh, scp, deploy, addin install), git push, creating or changing remotes, GitHub releases, opening pull requests, or anything public.
- Git commits are `Stampman3000 <stampman3000@gmail.com>`. Do not put a home address or a personal email in the repo. The GPL text's FSF address stays; it is the licence.
- Never commit `vst/build/`, `dist/`, binaries, zips, or `.so` files.
- Do not reorder parameters. Append only, and keep `vst/params.lock`.
- The mix must stay bit-exact. No gain, no filter, no added latency. Do not remove the passthrough patch.
- No network, and no loading code at runtime (`dlopen`, `system`, sockets).
- Keep the licence GPL-3.0-only. The writer descends from Tributary, which is GPL-3.0-only.
- Never delete, replace, or re-upload a published release zip.
- Do not rewrite history. No force-push, and no rebase or amend of commits that are already on a remote.
