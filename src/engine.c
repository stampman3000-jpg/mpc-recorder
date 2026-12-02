/* VST glue. The master floats go through mpc_tape_listen(), not this int16 path.
 * Copyright (C) 2026 Stampman3000
 * This program is free software under the GNU General Public License, version 3.
 */
#include "recorder.h"
#include "engine.h"

#include <string.h>

static void *eng_create(const char *data_dir) { return rec_create(data_dir); }
static void eng_destroy(void *inst) { rec_destroy(inst); }

static void eng_midi(void *inst, const uint8_t *msg, int len) {
    (void)inst;
    (void)msg;
    (void)len;
}

static void eng_render(void *inst, int16_t *out, int frames) {
    (void)inst;
    if (out && frames > 0) memset(out, 0, (size_t)frames * 2u * sizeof(int16_t));
}

/* Used only if the wrapper was not patched. Copies the block and does not record. */
static void eng_process(void *inst, const int16_t *in, int16_t *out, int frames) {
    (void)inst;
    if (!out || frames < 1) return;
    if (in && in != out) memcpy(out, in, (size_t)frames * 2u * sizeof(int16_t));
}

static const mpc_engine_t ENG = {
    eng_create,
    eng_destroy,
    eng_midi,
    rec_set_param,
    rec_get_param,
    eng_render,
    eng_process,
    NULL
};

const mpc_engine_t *mpc_engine(void) { return &ENG; }
