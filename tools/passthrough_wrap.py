#!/usr/bin/env python3
"""Copy open-mpc's VST2 wrapper and pass master audio through as float.

The stock effect path turns the host floats into 16-bit and back. On a
master insert that colours the mix. This patched copy, used only to build
Recorder, copies the float buffers unchanged and calls mpc_tape_listen()
with them. The int16 engine path is left in place and not reached.

The patched file is written under vst/build/ and is not committed.
"""
import pathlib
import sys

ANCHOR = """    /* A conforming host passes real input to an effect, but a plugin scanner (and the device's own load
     * probe) may call processReplacing with in == NULL; treat a missing input channel as silence. */
    int have_in = in && in[0] && in[1];"""

NEEDLE = "static void run_block(AEffect *e, float **in, float **out, int32_t n, int accumulate) {"

RATE_ANCHOR = "    case effSetSampleRate: case effSetBlockSize: case effMainsChanged: return 1;"

RATE_REPLACE = """    case effSetSampleRate:
        if (o >= 8000.0f && o <= 192000.0f) mpc_tape_set_rate(w->dsp, (int)(o + 0.5f));
        return 1;
    case effSetBlockSize: case effMainsChanged: return 1;"""

DECL = """extern void mpc_tape_listen(void *inst, const float *inL, const float *inR, int frames, int rate);
extern void mpc_tape_set_rate(void *inst, int rate);

"""

INSERT = r"""    /* Recorder: the master bus is copied in float. mpc_tape_listen records it.
     * Do not fall through into f2s(): that quantises the mix to 16-bit. */
    {
        static const char rec_pass_mark[] = "recorder-float-passthrough";
        __asm__ __volatile__("" : : "r"(rec_pass_mark) : "memory");
        if (n > 0) {
            const float *inL = NULL, *inR = NULL;
            int have = in && in[0] && in[1] && out && out[0] && out[1];
            if (have) {
                inL = in[0];
                inR = in[1];
            }
            int rate = 0;
            VstTimeInfo *ti = w->master ? (VstTimeInfo *)w->master(&w->fx, audioMasterGetTime, 0, 0, 0, 0) : NULL;
            if (ti && ti->sampleRate >= 8000.0 && ti->sampleRate <= 192000.0)
                rate = (int)(ti->sampleRate + 0.5);
            mpc_tape_listen(w->dsp, inL, inR, n, rate);
            if (have) {
                if (!accumulate) {
                    if (in[0] != out[0]) memmove(out[0], in[0], (size_t)n * sizeof(float));
                    if (in[1] != out[1]) memmove(out[1], in[1], (size_t)n * sizeof(float));
                } else {
                    for (int32_t k = 0; k < n; k++) {
                        out[0][k] += in[0][k];
                        out[1][k] += in[1][k];
                    }
                }
            } else if (!accumulate && out && out[0] && out[1]) {
                memset(out[0], 0, (size_t)n * sizeof(float));
                memset(out[1], 0, (size_t)n * sizeof(float));
            }
        }
        ftz_restore(fpsave);
        return;
    }
"""


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: passthrough_wrap.py <vst2_wrap.c> <output.c>")
    src_path, dst_path = sys.argv[1], sys.argv[2]
    text = pathlib.Path(src_path).read_text(encoding="utf-8")
    if text.count(ANCHOR) != 1:
        sys.exit("passthrough patch: effect audio anchor not found exactly once in " + src_path)
    if text.count(NEEDLE) != 1:
        sys.exit("passthrough patch: effect run_block signature not found exactly once")
    if text.count(RATE_ANCHOR) != 1:
        sys.exit("passthrough patch: effSetSampleRate anchor not found exactly once")
    text = text.replace(NEEDLE, DECL + NEEDLE, 1)
    text = text.replace(ANCHOR, INSERT + ANCHOR, 1)
    text = text.replace(RATE_ANCHOR, RATE_REPLACE, 1)
    out = pathlib.Path(dst_path)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(text, encoding="utf-8")
    print("patched", out)


if __name__ == "__main__":
    main()
