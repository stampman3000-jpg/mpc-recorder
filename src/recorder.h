/* Stereo master recorder. The audio thread meters samples and packs a ring.
 * Folder finding, timestamped names, and the 24-bit WAV header follow
 * Tributary's capture writer (src/capture.c in mpc-tributary).
 * Copyright (C) 2026 Stampman3000
 * This program is free software under the GNU General Public License, version 3.
 */
#ifndef RECORDER_H
#define RECORDER_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define REC_RING_FRAMES 262144u
#define REC_MARGIN_BYTES (64LL * 1024 * 1024)
#define REC_MAX_FRAME_BYTES 6u

enum {
    REC_MODE_IDLE = 0,
    REC_MODE_ARMED,
    REC_MODE_REC,
    REC_MODE_SAVED,
    REC_MODE_ERROR
};

enum {
    REC_SPACE_OK = 0,
    REC_SPACE_LOW = 1,
    REC_SPACE_UNKNOWN = 2
};

enum {
    REC_NOTE_FOLDER = 0,
    REC_NOTE_ARM,
    REC_NOTE_PLUG,
    REC_NOTE_NOFOLDER,
    REC_NOTE_SPACE,
    REC_NOTE_CHECK,
    REC_NOTE_SAVED,
    REC_NOTE_CAP,
    REC_NOTE_SPACE_STOP,
    REC_NOTE_SLOW,
    REC_NOTE_DISK,
    REC_NOTE_EMPTY
};

typedef struct rec rec_t;

/* Length knob: 0..5 is 5, 10, 20, 30, 60, 120 minutes. Out of range clamps. */
int rec_minutes(int index);
long long rec_cap_frames(int minutes, int rate);
long long rec_file_bytes(long long frames, unsigned bits);

/* free_bytes < 0 means the check itself failed.
 * Start needs room for the whole file and still leave `margin` bytes.
 * During a take, stop before a write that would leave less than `margin`. */
int rec_space_for_start(long long free_bytes, long long file_bytes, long long margin);
int rec_space_should_stop(long long free_bytes, long long margin, long long next_bytes);
int rec_format_need(char *buf, int n, long long file_bytes, long long margin, long long free_bytes);
int rec_format_clock(char *buf, int n, long long frames, int rate);

/* Return 0 on success. Only 8-, 16-, and 24-bit stereo PCM are supported. */
int rec_wav_header(uint8_t hdr[44], uint32_t rate, uint32_t frames, unsigned bits);
/* `expect_rate` of 0 accepts any rate. */
int rec_wav_check(const uint8_t hdr[44], uint32_t expect_rate, unsigned bits, uint32_t *frames);
/* The 8- and 16-bit paths use the caller's dither state. */
void rec_pack_frame(uint8_t *dst, float left, float right, unsigned bits, uint32_t *dither);
/* Rewrite the header so it matches `frames` already written after it, then fsync. */
int rec_update_wav(FILE *f, uint32_t rate, uint32_t frames, unsigned bits);

rec_t *rec_create(const char *data_dir);
void rec_destroy(rec_t *r);
void rec_set_drive(rec_t *r, const char *data_dir);
void rec_set_override(rec_t *r, const char *folder);
void rec_note_rate(rec_t *r, int rate);

int rec_arm(rec_t *r, int on);
int rec_record(rec_t *r);
void rec_stop(rec_t *r);

/* Audio thread. Reads the floats and does not write them. No file, no lock. */
void rec_listen(rec_t *r, const float *left, const float *right, int frames, int rate);
void mpc_tape_listen(void *inst, const float *left, const float *right, int frames, int rate);
void mpc_tape_set_rate(void *inst, int rate);

void rec_set_param(void *inst, const char *key, const char *val);
int rec_get_param(void *inst, const char *key, char *buf, int n);

int rec_mode(const rec_t *r);
int rec_armed(const rec_t *r);
int rec_note(const rec_t *r);
unsigned rec_taken(const rec_t *r);
unsigned rec_committed(const rec_t *r);
int rec_wait(rec_t *r, int ms);

/* Test hooks. Ignored once a take is rolling, except free-space and the writer hold. */
void rec_test_set_cap_frames(rec_t *r, unsigned frames);
void rec_test_set_margin(rec_t *r, long long bytes);
void rec_test_set_free(rec_t *r, long long bytes);
void rec_test_set_header_every(rec_t *r, unsigned frames);
void rec_test_set_ring(rec_t *r, unsigned frames);
void rec_test_hold_writer(rec_t *r, int hold);

#endif
