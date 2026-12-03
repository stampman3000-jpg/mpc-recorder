# Recorder

[![CI](https://github.com/stampman3000-jpg/mpc-recorder/actions/workflows/ci.yml/badge.svg)](https://github.com/stampman3000-jpg/mpc-recorder/actions/workflows/ci.yml)

![Recorder](screenshots/recorder.png)

A stereo master recorder for Akai MPC standalone. Put it on the main bus as an insert. The mix goes through untouched, and Record writes a 24-bit stereo WAV at the session sample rate.

It is free software under GPL-3.0-only. See `LICENSE`.

The picture is rendered offline from the packaged skin, with the screen in the middle of a take. It is not a photo of the MPC.

## Tested

- Gen 1 MPC One, MPC OS 3.10.1.12, the armv7 zip: loaded as a master insert and took real recordings. See `tested.json`.
- Gen 2 (aarch64) is built and packaged but has **not** been run on hardware. Reports are welcome.
- Other Gen 1 machines (Live, Live II, X, Key 61) use the same armv7 build and are untested.
- Needs MPC OS 3.x. There is no OS 2.x build.

## What it does

- Passes audio through with no gain, no filter, and no added delay. The open-mpc effect wrapper normally turns a bus into 16-bit on the way through. This build does not. It copies the host's floats and leaves them alone.
- **Max Length**, **Arm**, **Record**, and **Stop** are on the screen and on the first Q-Link column. The big word is **READY**, **ARMED**, **REC**, **SAVED**, or **ERROR**. The display shows elapsed time, time left, and a line that says where the file is or why it stopped.
- **Max Length** is 5, 10, 20, 30, or 60 minutes. It starts on 10. The time-left clock counts down, and the take stops itself on the last sample.
- Before Record, it checks the card. If the whole take plus 64 MB would not fit, it stays stopped and the line says how many MB it needs and how many are free.
- While it is rolling, it stops before the free space falls through that 64 MB margin. The file already written is closed properly.
- If the card cannot keep up, it stops and says **Disk too slow** instead of holding up the mix. The ring is about six seconds.
- The WAV header is rewritten about once a second and flushed to the card. A power cut should still leave a file you can load. You can lose the last second.

Record does nothing until Arm is on. Stop closes the file and drops Arm, so the next take is another Arm then Record.

## Where the file goes

On the same drive this copy of Recorder was loaded from, in a folder named `Recorder`. That sits beside Tributary's `Tributary Captures` folder. The status line shows the folder before and during a take, then shows the WAV filename after a normal stop. The folder is created when you press Record.

If that drive is not there, the line says **not plugged in** and Record will not start.

The name looks like `Recorder_20261202-201530.wav`. A second take in the same second gets `-2` on the end. It will not overwrite.

## Install

These steps are for an MPC One (32-bit) on OS 3.10, with the card mounted as `/media/EOS_DIGITAL`. They copy the plugin in. They do not restart the MPC. Run them only when you mean to.

Download the zip for your MPC from [Releases](https://github.com/stampman3000-jpg/mpc-recorder/releases): `Recorder-1.0.0-mpc-armv7.zip` on a Gen 1 (MPC One, Live, Live II, X, Key 61, Force) or `Recorder-1.0.0-mpc-aarch64.zip` on a Gen 2. You can also install it from the Open MPC Plugin Manager.

1. Unzip it. The plugin folder is `portable/Stampman3000 - VST - Recorder`.
2. Copy that folder to `VST2 Plugins` at the root of the SD card, USB stick, or internal drive.
3. On the MPC, turn on **Preferences → Enhancements → External Plugin Support** if it is not already on.
4. Load **Recorder** from **External VST Plugins → Stampman3000**, and insert it on the master.

A hand copy of a local build, over SSH, for the One:

```
ssh root@<MPC> "mkdir -p '/media/EOS_DIGITAL/VST2 Plugins/Stampman3000 - VST - Recorder'"
scp -O vst/build/recorder.so "root@<MPC>:/media/EOS_DIGITAL/VST2 Plugins/Stampman3000 - VST - Recorder/recorder.so.new"
ssh root@<MPC> "cd '/media/EOS_DIGITAL/VST2 Plugins/Stampman3000 - VST - Recorder' && mv recorder.so.new recorder.so && md5sum recorder.so"
tar -C vst/build/skin -cf - "Stampman3000 - VST - Recorder" | ssh root@<MPC> "tar -C '/media/EOS_DIGITAL/VST2 Plugins' -xf -"
```

Gen2 uses `vst/build/aarch64/recorder.so` and `pluginList-arm-64bit` if you still register by hand. The One uses `pluginList-arm`. OS 3.10.1 lists a folder that contains `plugin.json` without a hand edit. The zip from `tools/release.py` includes that file. A raw `vst/build` skin does not, until it is packed.

If the browser does not show it, back up `MPC.settings` and add one line inside `<VALUE name="pluginList-arm"><KNOWNPLUGINS>`, with the real path:

```
<PLUGIN name="Recorder" descriptiveName="Recorder" format="VST" category="Effect" manufacturer="Stampman3000" version="1.0" file="/media/EOS_DIGITAL/VST2 Plugins/Stampman3000 - VST - Recorder/recorder.so" uid="52656372" isInstrument="0" fileTime="0" infoUpdateTime="0" numInputs="2" numOutputs="2" isShell="0"/>
```

A new line needs one MPC restart. A Gen2 line is the same, in `pluginList-arm-64bit`, pointing at the aarch64 `.so`.

## On the screen

Q-links, first column, top to bottom:

1. **Max Length** — tap a position on the scale or turn the Q-Link to choose 5, 10, 20, 30, or 60 min. Starts on 10. The cap holds for the duration of the take.
2. **Arm** — turns the deck on. Nothing is written yet.
3. **Record** — starts the file. If Arm is off, the line says **Arm first**.
4. **Stop** — closes the file.

The big word is the state. Elapsed counts up. Left counts down from the cap. At 00:00 left, the take has stopped itself.

## Build

You need Docker, and a checkout of [open-mpc/mpc-vst-plugins](https://github.com/open-mpc/mpc-vst-plugins). The VST2 wrapper is not in this repo. `tools/build.sh` draws the skin with that checkout, then compiles a patched wrapper so the master stays full float. See `AGENTS.md` for the flags and the images.

```
sh test/run.sh
MPC_VST=/path/to/mpc-vst-plugins sh tools/build.sh
```

`test/run.sh` prints `ALL PASSED` and `PATCH OK`.

Outputs, not committed:

- `vst/build/recorder.so` — armv7, `pluginList-arm`
- `vst/build/aarch64/recorder.so` — aarch64, `pluginList-arm-64bit`

Pack a zip the catalogue tools understand (this does not upload anything):

```
"$MPC_VST/tools/release.py" --so vst/build/recorder.so \
  --skin "vst/build/skin/Stampman3000 - VST - Recorder" \
  --entry vst/build/pluginlist-entry.xml --version 1.0.0 \
  --about "Records the MPC master bus to a 24-bit stereo WAV." \
  --repo stampman3000-jpg/mpc-recorder --license GPL-3.0-only --id recorder \
  -o dist
```

Use `--so vst/build/aarch64/recorder.so` for the Gen2 zip. `--arch` is read from the `.so`.

## Credits

- Recorder, the MPC port, and the screen: Stampman3000.
- The folder rules, the timestamped file name, and the 24-bit WAV header follow [Tributary](https://github.com/stampman3000-jpg/mpc-tributary), also by Stampman3000, GPL-3.0-only. A Tributary take is a few bars held in memory. A master take is streamed, because an hour of 24-bit stereo does not fit in RAM.
- Wrapper, skin tools, and the plugin list: [Open MPC](https://github.com/open-mpc/mpc-vst-plugins).

☕ If this saves you time, you can [buy me a coffee](https://paypal.me/johnnybarter1).
