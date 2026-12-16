# Recorder

Put Recorder on the MPC master to print a stereo WAV while the full-float mix passes through untouched.

[![CI](https://github.com/stampman3000-jpg/mpc-recorder/actions/workflows/ci.yml/badge.svg)](https://github.com/stampman3000-jpg/mpc-recorder/actions/workflows/ci.yml)

![Recorder 1.0.0](screenshots/recorder.png)

The picture shows the 1.0.0 deck during a take. Recorder writes at the session sample rate and defaults to 24-bit stereo PCM.

## Compatibility

- Recorder **1.1.0** was tested on a Gen1 **MPC One running MPC OS 3.10.1.12**. The meter moves while idle, the 2 HR length reads 120:00, and short 16-bit and 8-bit takes play back. Recorder 1.0.0 was tested there too. [Hardware test log](tested.json)
- Gen 2 (aarch64) is built and packaged but has **not** been run on hardware. Reports are welcome.
- Other Gen 1 machines (Live, Live II, X, Key 61) use the same armv7 build and are untested.
- Needs MPC OS 3.x. There is no OS 2.x build.

## What it does

- Passes audio through with no gain, no filter, and no added delay. The open-mpc effect wrapper normally turns a bus into 16-bit on the way through. This build does not. It copies the host's floats and leaves them alone.
- **Max Length**, **Arm**, **Record**, and **Stop** are on the screen and on the first Q-Link column. The big word is **READY**, **ARMED**, **REC**, **SAVED**, or **ERROR**. The display shows elapsed time, time left, and a line that says where the file is or why it stopped.
- **Max Length** offers 5, 10, 20, 30, or 60 minutes, or 2 hours. It starts on 10 minutes. The time-left clock counts down, and the take stops itself on the last sample.
- **WAV Format** offers 24-bit, 16-bit, and 8-bit stereo PCM. Record locks the length and format for the take. If that combination would exceed the classic WAV 4 GiB limit at the session rate, the status line says **Too long**.
- The **Input** meter below the state word shows incoming signal as soon as audio reaches the insert. Check it before you arm.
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

Find Recorder in the OpenMPC Plugin Manager or download **1.1.0**. [Recorder catalogue page](https://open-mpc.github.io/p/recorder.html) · [Plugin Manager setup](https://open-mpc.github.io/install.html) · [Recorder 1.1.0](https://github.com/stampman3000-jpg/mpc-recorder/releases/tag/v1.1.0)

The local 1.2.0 build can also be copied by hand on **MPC OS 3.10.1 or later**.

1. Unzip `Recorder-1.2.0-mpc-armv7.zip` for **Gen1** or `Recorder-1.2.0-mpc-aarch64.zip` for **Gen2**.
2. Copy the whole `portable/Stampman3000 - VST - Recorder` folder into `VST2 Plugins` at the root of your drive. Turn on **Enable Enhancements** and **External Plugin Support** in **Preferences → Enhancements**.
3. Load **Recorder** from **External VST Plugins → Stampman3000** and insert it on the master.

For the legacy MPC OS 3.x installer, use `INSTALL.md` in the archive.

## On the screen

Recorder 1.2.0 enlarges the WAV Format keys, Input legend and peak meter on the Bench screen.

Q-links, first column, top to bottom:

1. **Max Length** — tap 5, 10, 20, 30, 60, or **2 HR** on the scale, or turn the Q-Link. This sets the cap for the next take.
2. **Arm** — turns the deck on. Nothing is written yet.
3. **Record** — starts the file. If Arm is off, the line says **Arm first**.
4. **Stop** — closes the file.

Tap a **WAV Format** key above the transport or turn the top Q-Link in the second column to change the bit depth before Record. Elapsed counts up and Time Left counts down from the cap. The two-hour cap starts at `120:00`.

## Build

You need Docker, and a checkout of [open-mpc/mpc-vst-plugins](https://github.com/open-mpc/mpc-vst-plugins). The VST2 wrapper is not in this repo. `tools/build.sh` draws the skin with that checkout, then compiles a patched wrapper so the master stays full float. See `AGENTS.md` for the flags and the images.

```
sh test/run.sh
MPC_VST=/path/to/mpc-vst-plugins sh tools/build.sh
```

`test/run.sh` checks the WAV formats, settings restore, input meter, and recording limits. It prints `ALL PASSED` and `PATCH OK`.

Outputs, not committed:

- `vst/build/recorder.so` — armv7, `pluginList-arm`
- `vst/build/aarch64/recorder.so` — aarch64, `pluginList-arm-64bit`

After building, pack and validate both catalogue zips locally.

```sh
OPEN_MPC="$MPC_VST" python3 tools/ci_release_check.py
```

See the [Recorder 1.1.0 release notes](docs/Recorder-1.1.0.md) for the PCM formats and size limits.

## Credits

- Recorder, the MPC port, and the screen: Stampman3000.
- The folder rules, timestamped file names, WAV header, and peak meter follow Tributary, also by Stampman3000, GPL-3.0-only. Recorder streams takes through a fixed-size ring so long recordings fit in memory. [Tributary](https://github.com/stampman3000-jpg/mpc-tributary)
- Wrapper, skin tools, and the plugin list: [Open MPC](https://github.com/open-mpc/mpc-vst-plugins), MIT. The compiled plugin includes its VST2 wrapper, so its notice is in [NOTICE.md](NOTICE.md).

Recorder is GPL-3.0-only. [Licence](LICENSE)

If Recorder saves you a take, you can [buy me a coffee](https://paypal.me/johnnybarter1).

## More from Stampman3000

- **Instruments** — [Twenty](https://github.com/stampman3000-jpg/twenty) ([catalogue](https://open-mpc.github.io/p/twenty.html)), [Phase](https://github.com/stampman3000-jpg/phase) ([catalogue](https://open-mpc.github.io/p/phase.html)), [OP3000](https://github.com/stampman3000-jpg/op3000) ([catalogue](https://open-mpc.github.io/p/op3000.html)), [Sidboy](https://github.com/stampman3000-jpg/sidboy) ([catalogue](https://open-mpc.github.io/p/sidboy.html)), [Resonator](https://github.com/stampman3000-jpg/mpc-resonator) ([catalogue](https://open-mpc.github.io/p/resonator.html))
- **Effects and recording** — [Twenty FX](https://github.com/stampman3000-jpg/twenty) ([catalogue](https://open-mpc.github.io/p/twenty-fx.html)), [Voxman](https://github.com/stampman3000-jpg/voxman) ([catalogue](https://open-mpc.github.io/p/voxman.html)), [Voxboy](https://github.com/stampman3000-jpg/voxman) ([catalogue](https://open-mpc.github.io/p/voxboy.html)), [Tributary](https://github.com/stampman3000-jpg/mpc-tributary) ([catalogue](https://open-mpc.github.io/p/tributary.html)), [Stream](https://github.com/stampman3000-jpg/mpc-stream) ([catalogue](https://open-mpc.github.io/p/stream.html))
- **Sequencing and clips** — [TrackBoy](https://github.com/stampman3000-jpg/trackboy) ([catalogue](https://open-mpc.github.io/p/trackboy.html)), [Groover](https://github.com/stampman3000-jpg/groover) ([catalogue](https://open-mpc.github.io/p/groover.html)), [MPC Clip Bridge](https://github.com/stampman3000-jpg/mpc-clip-bridge) ([catalogue](https://open-mpc.github.io/p/clip-bridge.html))
