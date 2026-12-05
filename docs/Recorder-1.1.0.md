# Recorder 1.1.0

- **Max Length** adds **2 HR** alongside 5, 10, 20, 30, and 60 minutes. The time-left clock starts at `120:00` for a two-hour take. The default is still 10 minutes.
- **WAV Format** adds 16-bit and 8-bit stereo PCM at the session sample rate. The default is still 24-bit stereo PCM. For 16-bit and 8-bit, triangular (TPDF) dither is added before rounding. Exact digital silence keeps its silence code, which is 128 (`0x80`) in unsigned 8-bit WAV. Tap a format key above the transport or use the top Q-Link in the second column before Record.
- **Input** shows the peak of the two incoming channels below the state word. It moves while the insert is idle, armed, or recording, so you can check the signal before starting a take.

The Arm / Record / Stop flow, `Recorder` folder, 64 MB free-space margin, and bit-exact float passthrough carry forward. Record locks the length and format for the take. Projects saved with 1.0.0 restore their length and use 24-bit PCM.

Classic WAV has a 4 GiB RIFF size limit. Recorder shows **Too long** if the selected cap and format would exceed it. At 44.1, 48, and 96 kHz, two hours fits in all three formats. At 192 kHz, two hours fits at 8-bit and is refused at 16-bit and 24-bit. WAV is the only output format in 1.1.0. MP3 remains out of scope.

Recorder 1.1.0 has host tests and catalogue builds for Gen 1 (armv7) and Gen 2 (aarch64) on MPC OS 3.x. It was tested on a Gen 1 MPC One running MPC OS 3.10.1.12 (5 Dec 2026): the input meter moves while idle, 2 HR shows `120:00`, and short 16-bit and 8-bit takes play back. The Gen 2 build has not been run on hardware.
