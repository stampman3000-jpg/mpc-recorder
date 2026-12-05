#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define _FILE_OFFSET_BITS 64
/* Streams the master bus to a stereo PCM WAV.
 *
 * The audio thread meters the input and packs samples into a ring. A side
 * thread writes the file in chunks and keeps the WAV header true, so a power cut
 * leaves a file that still plays. Folder finding, the timestamped name, and the
 * header bytes follow Tributary's capture writer (mpc-tributary src/capture.c).
 * A master take is minutes long, so it is not buffered in RAM the way a
 * Tributary bar take is.
 *
 * Copyright (C) 2026 Stampman3000
 * This program is free software under the GNU General Public License, version 3.
 */
#include "recorder.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define REC_PATH 1024
#define REC_CHUNK 2048u
#define REC_MAX_WAV_DATA (UINT32_MAX - 36u)
#define REC_METER_MAX 32767

static const int k_minutes[] = { 5, 10, 20, 30, 60, 120 };
static const unsigned k_bits[] = { 24, 16, 8 };
enum {
    LEN_COUNT = sizeof k_minutes / sizeof k_minutes[0],
    BITS_COUNT = sizeof k_bits / sizeof k_bits[0]
};

enum { WHY_NONE = 0, WHY_USER, WHY_CAP, WHY_SPACE, WHY_SLOW, WHY_DISK };

struct rec {
    pthread_t thread;
    int thread_on;
    pthread_mutex_t mu;
    atomic_int quit;
    atomic_int hold;
    atomic_int mode;
    atomic_int armed;
    atomic_int stopping;
    atomic_int why;
    atomic_int note;
    atomic_int len_index;
    atomic_int len_used;
    atomic_int bits_index;
    atomic_int bits_used;
    atomic_int meter;
    atomic_int rate_now;
    atomic_int rec_rate;
    atomic_int in_audio;
    atomic_int need_open;
    atomic_uint taken;
    atomic_uint cap_frames;
    atomic_uint committed;
    atomic_uint wpos;
    atomic_uint rpos;
    atomic_uint rev;
    atomic_uint text_seq;
    long long margin;
    long long fake_free;
    unsigned test_cap;
    unsigned header_every;
    unsigned ring_cap;
    int meter_shown;
    uint32_t dither;
    unsigned open_cap;
    int open_rate;
    int out_rate;
    unsigned out_bits;
    unsigned every;
    unsigned last_header;
    unsigned wrote;
    uint8_t *ring;
    FILE *out;
    char drive[REC_PATH];
    char override[REC_PATH];
    char folder[REC_PATH];
    char file[REC_PATH];
    char text[256];
};

static int clamp_index(long index, int count) {
    if (index < 0) return 0;
    if (index >= count) return count - 1;
    return (int)index;
}

int rec_minutes(int index) {
    return k_minutes[clamp_index(index, LEN_COUNT)];
}

long long rec_cap_frames(int minutes, int rate) {
    if (minutes < 1 || rate < 8000 || rate > 192000) return 0;
    return (long long)minutes * 60LL * (long long)rate;
}

static unsigned frame_bytes_for_bits(unsigned bits) {
    if (bits != 24 && bits != 16 && bits != 8) return 0;
    return 2u * (bits / 8u);
}

long long rec_file_bytes(long long frames, unsigned bits) {
    unsigned frame_bytes = frame_bytes_for_bits(bits);
    if (!frame_bytes || frames < 0 || frames > (LLONG_MAX - 44) / frame_bytes) return -1;
    return frames * frame_bytes + 44;
}

int rec_space_for_start(long long free_bytes, long long file_bytes, long long margin) {
    if (free_bytes < 0) return REC_SPACE_UNKNOWN;
    if (file_bytes < 0 || margin < 0) return REC_SPACE_LOW;
    if (file_bytes > 9223372036854775807LL - margin) return REC_SPACE_LOW;
    if (free_bytes < file_bytes + margin) return REC_SPACE_LOW;
    return REC_SPACE_OK;
}

int rec_space_should_stop(long long free_bytes, long long margin, long long next_bytes) {
    if (free_bytes < 0) return 0;
    if (margin < 0) margin = 0;
    if (next_bytes < 0) next_bytes = 0;
    if (free_bytes < margin) return 1;
    if (next_bytes > free_bytes) return 1;
    return free_bytes - next_bytes < margin;
}

int rec_format_need(char *buf, int n, long long file_bytes, long long margin, long long free_bytes) {
    long long need, need_mb, free_mb;
    if (!buf || n < 8) return 0;
    if (file_bytes < 0) file_bytes = 0;
    if (margin < 0) margin = 0;
    need = file_bytes + margin;
    need_mb = (need + 1048576LL - 1) / 1048576LL;
    free_mb = free_bytes > 0 ? free_bytes / 1048576LL : 0;
    return snprintf(buf, (size_t)n, "Need %lld MB, %lld MB free", need_mb, free_mb);
}

int rec_format_clock(char *buf, int n, long long frames, int rate) {
    long long sec, min;
    if (!buf || n < 6) return 0;
    if (frames < 0) frames = 0;
    if (rate < 1) rate = 44100;
    sec = frames / rate;
    min = sec / 60;
    sec %= 60;
    return snprintf(buf, (size_t)n, "%02lld:%02lld", min, sec);
}

static unsigned rd16(const uint8_t *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

int rec_wav_header(uint8_t hdr[44], uint32_t rate, uint32_t frames, unsigned bits) {
    unsigned frame_bytes = frame_bytes_for_bits(bits);
    if (!hdr || !frame_bytes || !rate || rate > UINT32_MAX / frame_bytes
        || frames > REC_MAX_WAV_DATA / frame_bytes) return -1;
    uint32_t data = frames * frame_bytes;
    memset(hdr, 0, 44);
    memcpy(hdr, "RIFF", 4);
    wr32(hdr + 4, 36u + data);
    memcpy(hdr + 8, "WAVEfmt ", 8);
    hdr[16] = 16;
    hdr[20] = 1;
    hdr[22] = 2;
    wr32(hdr + 24, rate);
    wr32(hdr + 28, rate * frame_bytes);
    hdr[32] = (uint8_t)frame_bytes;
    hdr[34] = (uint8_t)bits;
    memcpy(hdr + 36, "data", 4);
    wr32(hdr + 40, data);
    return 0;
}

int rec_wav_check(const uint8_t hdr[44], uint32_t expect_rate, unsigned bits, uint32_t *frames) {
    unsigned frame_bytes = frame_bytes_for_bits(bits);
    uint32_t rate, data, byterate;
    if (!hdr || !frame_bytes) return -1;
    if (memcmp(hdr, "RIFF", 4) || memcmp(hdr + 8, "WAVEfmt ", 8) || memcmp(hdr + 36, "data", 4)) return -1;
    if (rd32(hdr + 16) != 16 || rd16(hdr + 20) != 1 || rd16(hdr + 22) != 2) return -1;
    if (rd16(hdr + 32) != frame_bytes || rd16(hdr + 34) != bits) return -1;
    rate = rd32(hdr + 24);
    data = rd32(hdr + 40);
    byterate = rd32(hdr + 28);
    if (!rate || rate > UINT32_MAX / frame_bytes || (expect_rate && rate != expect_rate)) return -1;
    if (data % frame_bytes || data > REC_MAX_WAV_DATA) return -1;
    if (rd32(hdr + 4) != 36u + data) return -1;
    if (byterate != rate * frame_bytes) return -1;
    if (frames) *frames = data / frame_bytes;
    return 0;
}

static int32_t f_to_s24(float x) {
    int32_t s;
    if (x != x) x = 0.f;
    if (x > 1.f) x = 1.f;
    if (x < -1.f) x = -1.f;
    s = (int32_t)lrintf(x * 8388607.f);
    if (s > 8388607) s = 8388607;
    if (s < -8388608) s = -8388608;
    return s;
}

static void put24(uint8_t *d, int32_t s) {
    uint32_t u = (uint32_t)s;
    d[0] = (uint8_t)u;
    d[1] = (uint8_t)(u >> 8);
    d[2] = (uint8_t)(u >> 16);
}

static int dither_draw(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return (int)(*state >> 16);
}

static int32_t quantise_dithered(float x, int scale, uint32_t *dither) {
    /* Exact silence and clipped peaks keep their PCM codes. In between, the
     * difference of two uniform draws is triangular noise in +/-1 LSB. */
    if (x == 0.f || isnan(x)) return 0;
    if (x >= 1.f) return scale - 1;
    if (x <= -1.f) return -scale;
    int a = dither_draw(dither);
    int b = dither_draw(dither);
    float noise = (a - b) * (1.f / 65536.f);
    int32_t s = (int32_t)lrintf(x * scale + noise);
    if (s >= scale) return scale - 1;
    if (s < -scale) return -scale;
    return s;
}

void rec_pack_frame(uint8_t *dst, float left, float right, unsigned bits, uint32_t *dither) {
    if (bits == 24) {
        put24(dst, f_to_s24(left));
        put24(dst + 3, f_to_s24(right));
    } else if (bits == 16) {
        uint16_t l = (uint16_t)quantise_dithered(left, 32768, dither);
        uint16_t r = (uint16_t)quantise_dithered(right, 32768, dither);
        dst[0] = (uint8_t)l;
        dst[1] = (uint8_t)(l >> 8);
        dst[2] = (uint8_t)r;
        dst[3] = (uint8_t)(r >> 8);
    } else {
        dst[0] = (uint8_t)(quantise_dithered(left, 128, dither) + 128);
        dst[1] = (uint8_t)(quantise_dithered(right, 128, dither) + 128);
    }
}

int rec_update_wav(FILE *f, uint32_t rate, uint32_t frames, unsigned bits) {
    uint8_t hdr[44];
    if (!f || rec_wav_header(hdr, rate, frames, bits) != 0) return -1;
    if (fflush(f) != 0) return -1;
    if (fseeko(f, 0, SEEK_SET) != 0) return -1;
    if (fwrite(hdr, 1, 44, f) != 44) return -1;
    if (fseeko(f, (off_t)rec_file_bytes(frames, bits), SEEK_SET) != 0) return -1;
    if (fflush(f) != 0) return -1;
    if (fsync(fileno(f)) != 0) return -1;
    return 0;
}

static void bump(rec_t *r) {
    atomic_fetch_add_explicit(&r->rev, 1u, memory_order_release);
}

static void set_text_locked(rec_t *r, const char *s) {
    atomic_fetch_add_explicit(&r->text_seq, 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    snprintf(r->text, sizeof r->text, "%s", s ? s : "");
    atomic_fetch_add_explicit(&r->text_seq, 1u, memory_order_release);
}

static void copy_text(const rec_t *r, char *buf, int n) {
    char tmp[sizeof r->text];
    int i;
    if (!buf || n < 2) return;
    for (i = 0; i < 8; i++) {
        unsigned a = atomic_load_explicit(&r->text_seq, memory_order_acquire);
        if (a & 1u) continue;
        memcpy(tmp, r->text, sizeof tmp);
        tmp[sizeof tmp - 1] = '\0';
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&r->text_seq, memory_order_relaxed) == a) {
            snprintf(buf, (size_t)n, "%s", tmp);
            return;
        }
    }
    memcpy(tmp, r->text, sizeof tmp);
    tmp[sizeof tmp - 1] = '\0';
    snprintf(buf, (size_t)n, "%s", tmp);
}

static void cfg_lock(rec_t *r, long long *fake, long long *margin) {
    pthread_mutex_lock(&r->mu);
    if (fake) *fake = r->fake_free;
    if (margin) *margin = r->margin;
    pthread_mutex_unlock(&r->mu);
}

static int sane_rate(int rate) {
    if (rate < 8000 || rate > 192000) return 44100;
    return rate;
}

static int dir_ok(const char *path) {
    struct stat st;
    return path && path[0] && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void join_path(char *out, size_t n, const char *root, const char *leaf) {
    size_t k;
    if (!root || !root[0]) {
        snprintf(out, n, "%s", leaf);
        return;
    }
    k = strlen(root);
    if (k && root[k - 1] == '/') snprintf(out, n, "%s%s", root, leaf);
    else snprintf(out, n, "%s/%s", root, leaf);
}

/* A memory card can be named anything. Prefer one that already holds plugins.
 * Same walk as Tributary's media_root(). */
static int media_root(char *out, size_t n) {
    DIR *d = opendir("/media");
    char any[REC_PATH];
    struct dirent *e;
    if (!d) return -1;
    any[0] = '\0';
    while ((e = readdir(d))) {
        char p[REC_PATH], sub[REC_PATH];
        int plugins;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "/media/%s", e->d_name);
        if (!dir_ok(p)) continue;
        join_path(sub, sizeof sub, p, "VST2 Plugins");
        plugins = dir_ok(sub);
        join_path(sub, sizeof sub, p, "synths");
        plugins = plugins || dir_ok(sub);
        join_path(sub, sizeof sub, p, "Synths");
        plugins = plugins || dir_ok(sub);
        if (plugins) {
            snprintf(out, n, "%s", p);
            closedir(d);
            return 0;
        }
        if (!any[0]) snprintf(any, sizeof any, "%s", p);
    }
    closedir(d);
    if (!any[0]) return -1;
    snprintf(out, n, "%s", any);
    return 0;
}

/* Strip the plugin folder back to the card root. Same rules as Tributary. */
void rec_set_drive(rec_t *r, const char *data_dir) {
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    if (atomic_load_explicit(&r->mode, memory_order_acquire) == REC_MODE_REC) {
        pthread_mutex_unlock(&r->mu);
        return;
    }
    r->drive[0] = '\0';
    if (!data_dir || !data_dir[0]) {
        pthread_mutex_unlock(&r->mu);
        return;
    }
    snprintf(r->drive, sizeof r->drive, "%s", data_dir);
    for (int hop = 0; hop < 6; hop++) {
        size_t n = strlen(r->drive);
        char *sl;
        const char *base;
        int strip;
        size_t bl;
        while (n > 1 && r->drive[n - 1] == '/') r->drive[--n] = '\0';
        sl = strrchr(r->drive, '/');
        if (!sl || sl == r->drive) break;
        base = sl + 1;
        strip = !strcmp(base, ".") || !strcmp(base, "VST2 Plugins")
                || !strcmp(base, "Synths") || !strcmp(base, "synths")
                || strstr(base, " - VST - ") || strstr(base, " - MPC - ");
        bl = strlen(base);
        if (!strip && bl > 3 && !strcmp(base + bl - 3, ".so")) strip = 1;
        if (!strip) break;
        *sl = '\0';
    }
    pthread_mutex_unlock(&r->mu);
}

static int resolve_dir_from(const char *override, const char *drive, char *out, size_t n) {
    char root[REC_PATH];
    if (override && override[0]) {
        snprintf(out, n, "%s", override);
        return 0;
    }
    /* Same card Tributary uses for "Tributary Captures", sibling folder. */
    if (drive && drive[0]) {
        join_path(out, n, drive, "Recorder");
        return 0;
    }
    if (media_root(root, sizeof root) == 0) {
        join_path(out, n, root, "Recorder");
        return 0;
    }
    if (dir_ok("/storage")) {
        snprintf(out, n, "/storage/Recorder");
        return 0;
    }
    return -1;
}

static void show_folder_resolve(rec_t *r) {
    char override[REC_PATH], drive[REC_PATH], dir[REC_PATH];
    pthread_mutex_lock(&r->mu);
    snprintf(override, sizeof override, "%s", r->override);
    snprintf(drive, sizeof drive, "%s", r->drive);
    pthread_mutex_unlock(&r->mu);
    if (resolve_dir_from(override, drive, dir, sizeof dir) != 0) {
        pthread_mutex_lock(&r->mu);
        r->folder[0] = '\0';
        atomic_store_explicit(&r->note, REC_NOTE_PLUG, memory_order_relaxed);
        set_text_locked(r, "not plugged in");
        pthread_mutex_unlock(&r->mu);
        return;
    }
    pthread_mutex_lock(&r->mu);
    snprintf(r->folder, sizeof r->folder, "%s", dir);
    atomic_store_explicit(&r->note, REC_NOTE_FOLDER, memory_order_relaxed);
    set_text_locked(r, r->folder);
    pthread_mutex_unlock(&r->mu);
}

/* Zero-syscall folder display for UI-thread calls under the wrapper lock. */
static void show_folder_cached_locked(rec_t *r) {
    if (r->override[0]) {
        snprintf(r->folder, sizeof r->folder, "%s", r->override);
    } else if (r->drive[0]) {
        join_path(r->folder, sizeof r->folder, r->drive, "Recorder");
    }
    if (r->folder[0]) {
        atomic_store_explicit(&r->note, REC_NOTE_FOLDER, memory_order_relaxed);
        set_text_locked(r, r->folder);
    } else {
        atomic_store_explicit(&r->note, REC_NOTE_PLUG, memory_order_relaxed);
        set_text_locked(r, "not plugged in");
    }
}

static long long free_bytes(rec_t *r, const char *path) {
    long long fake;
    struct statvfs v;
    unsigned long blk;
    cfg_lock(r, &fake, NULL);
    if (fake >= 0) return fake;
    if (!path || statvfs(path, &v) != 0) return -1;
    blk = v.f_frsize ? v.f_frsize : v.f_bsize;
    if (!blk) return -1;
    if ((uint64_t)v.f_bavail > (uint64_t)LLONG_MAX / (uint64_t)blk) return LLONG_MAX;
    return (long long)((uint64_t)v.f_bavail * (uint64_t)blk);
}

static unsigned ring_mask(const rec_t *r) { return r->ring_cap - 1u; }

static unsigned ring_used(rec_t *r) {
    unsigned w = atomic_load_explicit(&r->wpos, memory_order_acquire);
    unsigned rd = atomic_load_explicit(&r->rpos, memory_order_relaxed);
    unsigned used = w - rd;
    if (used > r->ring_cap) used = r->ring_cap;
    return used;
}

static unsigned ring_space(rec_t *r) {
    unsigned rd = atomic_load_explicit(&r->rpos, memory_order_acquire);
    unsigned w = atomic_load_explicit(&r->wpos, memory_order_relaxed);
    unsigned used = w - rd;
    if (used > r->ring_cap) return 0;
    return r->ring_cap - used;
}

static void ring_copy_out(rec_t *r, unsigned rd, uint8_t *dst, unsigned n, unsigned frame_bytes) {
    unsigned cap = r->ring_cap;
    unsigned i0 = rd & ring_mask(r);
    unsigned first = cap - i0;
    if (first > n) first = n;
    memcpy(dst, r->ring + (size_t)i0 * frame_bytes, (size_t)first * frame_bytes);
    if (n > first) memcpy(dst + (size_t)first * frame_bytes, r->ring, (size_t)(n - first) * frame_bytes);
}

static void ring_copy_in(rec_t *r, unsigned w, const uint8_t *src, unsigned n, unsigned frame_bytes) {
    unsigned cap = r->ring_cap;
    unsigned i0 = w & ring_mask(r);
    unsigned first = cap - i0;
    if (first > n) first = n;
    memcpy(r->ring + (size_t)i0 * frame_bytes, src, (size_t)first * frame_bytes);
    if (n > first) memcpy(r->ring, src + (size_t)first * frame_bytes, (size_t)(n - first) * frame_bytes);
}

static int write_some(rec_t *r, unsigned n) {
    uint8_t tmp[REC_MAX_FRAME_BYTES * REC_CHUNK];
    unsigned frame_bytes = frame_bytes_for_bits(r->out_bits);
    unsigned rd = atomic_load_explicit(&r->rpos, memory_order_relaxed);
    ring_copy_out(r, rd, tmp, n, frame_bytes);
    size_t got = fwrite(tmp, frame_bytes, n, r->out);
    if (got != n) {
        if (got > 0) {
            r->wrote += (unsigned)got;
            atomic_store_explicit(&r->committed, r->wrote, memory_order_release);
            atomic_store_explicit(&r->rpos, rd + (unsigned)got, memory_order_release);
        }
        return -1;
    }
    r->wrote += n;
    atomic_store_explicit(&r->committed, r->wrote, memory_order_release);
    atomic_store_explicit(&r->rpos, rd + n, memory_order_release);
    return 0;
}

static void ask_stop(rec_t *r, int why) {
    int expected = WHY_NONE;
    atomic_compare_exchange_strong_explicit(&r->why, &expected, why,
        memory_order_acq_rel, memory_order_relaxed);
    /* Keep the producer gated through close. Record clears it for the next take. */
    atomic_store_explicit(&r->stopping, 1, memory_order_seq_cst);
}

static void sleep_ms_tiny(int ms) {
    struct timespec ts = { 0, (long)ms * 1000L * 1000L };
    nanosleep(&ts, NULL);
}

static void wait_audio_idle(rec_t *r) {
    while (atomic_load_explicit(&r->in_audio, memory_order_seq_cst) > 0)
        sleep_ms_tiny(1);
}

static int pick_and_open(const char *dir, char *path, size_t n, FILE **out_f) {
    time_t now = time(NULL);
    struct tm tm;
    char stamp[32];
    size_t dl = strlen(dir);
    localtime_r(&now, &tm);
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    for (int i = 0; i < 1000; i++) {
        char leaf[64];
        int fd;
        int nw = i == 0
            ? snprintf(leaf, sizeof leaf, "Recorder_%s.wav", stamp)
            : snprintf(leaf, sizeof leaf, "Recorder_%s-%d.wav", stamp, i + 1);
        if (nw < 1 || nw >= (int)sizeof leaf || dl + 1u + (size_t)nw >= n) return -1;
        memcpy(path, dir, dl);
        path[dl] = '/';
        memcpy(path + dl + 1, leaf, (size_t)nw + 1u);
        fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0644);
        if (fd >= 0) {
            FILE *f = fdopen(fd, "wb+");
            if (!f) {
                close(fd);
                unlink(path);
                return -1;
            }
            *out_f = f;
            return 0;
        }
        if (errno != EEXIST) return -1;
    }
    return -1;
}

static void fail_open(rec_t *r, int note, const char *msg) {
    ask_stop(r, WHY_DISK);
    wait_audio_idle(r);
    pthread_mutex_lock(&r->mu);
    atomic_store_explicit(&r->need_open, 0, memory_order_relaxed);
    atomic_store_explicit(&r->note, note, memory_order_relaxed);
    set_text_locked(r, msg);
    atomic_store_explicit(&r->mode, REC_MODE_ERROR, memory_order_release);
    bump(r);
    pthread_mutex_unlock(&r->mu);
}

static int open_take(rec_t *r) {
    char override[REC_PATH], drive[REC_PATH], dir[REC_PATH], path[REC_PATH];
    char msg[128];
    unsigned cap, bits, header_every;
    int rate, space;
    long long fileb, margin, freeb;
    FILE *f = NULL;

    pthread_mutex_lock(&r->mu);
    snprintf(override, sizeof override, "%s", r->override);
    snprintf(drive, sizeof drive, "%s", r->drive);
    cap = r->open_cap;
    rate = r->open_rate;
    bits = k_bits[atomic_load_explicit(&r->bits_used, memory_order_relaxed)];
    header_every = r->header_every;
    margin = r->margin;
    pthread_mutex_unlock(&r->mu);

    if (resolve_dir_from(override, drive, dir, sizeof dir) != 0) {
        fail_open(r, REC_NOTE_PLUG, "not plugged in");
        return -1;
    }
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        fail_open(r, REC_NOTE_NOFOLDER, "No folder");
        return -1;
    }
    fileb = rec_file_bytes(cap, bits);
    freeb = free_bytes(r, dir);
    space = rec_space_for_start(freeb, fileb, margin);
    if (space != REC_SPACE_OK) {
        if (space == REC_SPACE_UNKNOWN) {
            fail_open(r, REC_NOTE_CHECK, "Cannot check free space");
        } else {
            rec_format_need(msg, (int)sizeof msg, fileb, margin, freeb);
            fail_open(r, REC_NOTE_SPACE, msg);
        }
        return -1;
    }
    if (pick_and_open(dir, path, sizeof path, &f) != 0) {
        fail_open(r, REC_NOTE_DISK, "Could not write");
        return -1;
    }
    if (rec_update_wav(f, (uint32_t)rate, 0, bits) != 0) {
        fclose(f);
        unlink(path);
        fail_open(r, REC_NOTE_DISK, "Could not write");
        return -1;
    }

    r->out = f;
    r->out_rate = rate;
    r->out_bits = bits;
    r->every = header_every ? header_every : (unsigned)rate;
    if (r->every < 1) r->every = 1;
    r->last_header = 0;
    r->wrote = 0;
    snprintf(r->file, sizeof r->file, "%s", path);

    pthread_mutex_lock(&r->mu);
    snprintf(r->folder, sizeof r->folder, "%s", dir);
    atomic_store_explicit(&r->need_open, 0, memory_order_release);
    if (atomic_load_explicit(&r->mode, memory_order_relaxed) == REC_MODE_REC) {
        atomic_store_explicit(&r->note, REC_NOTE_FOLDER, memory_order_relaxed);
        set_text_locked(r, r->folder);
        bump(r);
    }
    pthread_mutex_unlock(&r->mu);
    return 0;
}

static void finish(rec_t *r, int why) {
    unsigned wrote = r->wrote;
    char base_buf[128];
    const char *base;
    char msg[256];
    long long margin = 0;
    int mode = REC_MODE_SAVED;
    int note = REC_NOTE_SAVED;
    int hdr_ok = 1;
    cfg_lock(r, NULL, &margin);
    if (r->out) {
        if (wrote > 0) hdr_ok = rec_update_wav(r->out, (uint32_t)r->out_rate, wrote, r->out_bits) == 0;
        fclose(r->out);
        r->out = NULL;
    }
    if (!hdr_ok) why = WHY_DISK;
    base = strrchr(r->file, '/');
    base = base ? base + 1 : r->file;
    if (!base[0]) base = "Recorder.wav";
    {
        size_t bl = strlen(base);
        if (bl >= sizeof base_buf) bl = sizeof base_buf - 1;
        memcpy(base_buf, base, bl);
        base_buf[bl] = '\0';
    }
    if (wrote == 0) {
        if (r->file[0]) unlink(r->file);
        if (why == WHY_USER || why == WHY_NONE) {
            mode = REC_MODE_IDLE;
            note = REC_NOTE_EMPTY;
            snprintf(msg, sizeof msg, "Nothing recorded");
        } else if (why == WHY_SPACE) {
            mode = REC_MODE_ERROR;
            note = REC_NOTE_SPACE_STOP;
            snprintf(msg, sizeof msg, "Stopped, %lld MB kept free", margin / 1048576LL);
        } else {
            mode = REC_MODE_ERROR;
            note = REC_NOTE_DISK;
            snprintf(msg, sizeof msg, "Could not write");
        }
    } else if (why == WHY_CAP) {
        note = REC_NOTE_CAP;
        if (r->test_cap)
            snprintf(msg, sizeof msg, "Hit the cap");
        else
            snprintf(msg, sizeof msg, "Hit the %d min cap", rec_minutes(atomic_load_explicit(&r->len_used, memory_order_relaxed)));
    } else if (why == WHY_SPACE) {
        note = REC_NOTE_SPACE_STOP;
        snprintf(msg, sizeof msg, "Stopped, %lld MB kept free", margin / 1048576LL);
    } else if (why == WHY_SLOW) {
        note = REC_NOTE_SLOW;
        snprintf(msg, sizeof msg, "Disk too slow");
    } else if (why == WHY_DISK) {
        note = REC_NOTE_DISK;
        snprintf(msg, sizeof msg, "Could not write. %s", base_buf);
    } else {
        note = REC_NOTE_SAVED;
        snprintf(msg, sizeof msg, "%s", base_buf);
    }
    r->file[0] = '\0';
    r->wrote = 0;
    pthread_mutex_lock(&r->mu);
    atomic_store_explicit(&r->armed, 0, memory_order_relaxed);
    atomic_store_explicit(&r->note, note, memory_order_relaxed);
    atomic_store_explicit(&r->need_open, 0, memory_order_relaxed);
    set_text_locked(r, msg);
    atomic_store_explicit(&r->mode, mode, memory_order_release);
    bump(r);
    pthread_mutex_unlock(&r->mu);
}

static void *writer_main(void *arg) {
    rec_t *r = arg;
    int space_ticks = 0;
#if defined(__linux__)
    pthread_setname_np(pthread_self(), "rec-writer");
#elif defined(__APPLE__)
    pthread_setname_np("rec-writer");
#endif
    for (;;) {
        int mode, quit, why, stop;
        unsigned n;
        long long margin;
        quit = atomic_load_explicit(&r->quit, memory_order_acquire);
        mode = atomic_load_explicit(&r->mode, memory_order_acquire);
        if (quit && mode != REC_MODE_REC) break;
        if (atomic_load_explicit(&r->hold, memory_order_acquire) && !quit) {
            sleep_ms_tiny(2);
            continue;
        }
        if (mode != REC_MODE_REC) {
            space_ticks = 0;
            if (quit) break;
            sleep_ms_tiny(2);
            continue;
        }
        if (quit) ask_stop(r, WHY_USER);
        if (atomic_load_explicit(&r->need_open, memory_order_acquire)) {
            stop = atomic_load_explicit(&r->stopping, memory_order_seq_cst);
            if (stop) {
                if (atomic_load_explicit(&r->in_audio, memory_order_seq_cst) > 0) {
                    sleep_ms_tiny(1);
                    continue;
                }
                if (ring_used(r) == 0) {
                    why = atomic_load_explicit(&r->why, memory_order_acquire);
                    finish(r, why ? why : WHY_USER);
                    continue;
                }
            }
            if (open_take(r) != 0) continue;
        }
        if (!r->out) {
            sleep_ms_tiny(2);
            continue;
        }
        stop = atomic_load_explicit(&r->stopping, memory_order_seq_cst);
        if (stop && atomic_load_explicit(&r->in_audio, memory_order_seq_cst) > 0) {
            sleep_ms_tiny(1);
            continue;
        }
        n = ring_used(r);
        if (n > REC_CHUNK) n = REC_CHUNK;
        if (stop) {
            why = atomic_load_explicit(&r->why, memory_order_acquire);
            if (!n || why == WHY_SPACE || why == WHY_DISK) {
                finish(r, why ? why : WHY_USER);
                continue;
            }
        }
        if (n || ++space_ticks >= 25) {
            unsigned next_bytes = (n ? n : REC_CHUNK) * frame_bytes_for_bits(r->out_bits);
            space_ticks = 0;
            cfg_lock(r, NULL, &margin);
            if (rec_space_should_stop(free_bytes(r, r->folder), margin, next_bytes)) {
                if (stop) finish(r, WHY_SPACE);
                else ask_stop(r, WHY_SPACE);
                continue;
            }
        }
        if (!n) {
            sleep_ms_tiny(2);
            continue;
        }
        if (write_some(r, n) != 0) {
            if (stop) finish(r, WHY_DISK);
            else ask_stop(r, WHY_DISK);
            continue;
        }
        if (!stop && r->wrote - r->last_header >= r->every) {
            if (rec_update_wav(r->out, (uint32_t)r->out_rate, r->wrote, r->out_bits) != 0) {
                ask_stop(r, WHY_DISK);
            } else {
                r->last_header = r->wrote;
            }
        }
    }
    return NULL;
}

static int ensure_thread(rec_t *r) {
    pthread_attr_t ta;
    struct sched_param sp;
    int rc;
    if (r->thread_on) return 0;
    atomic_store_explicit(&r->quit, 0, memory_order_relaxed);
    memset(&sp, 0, sizeof sp);
    pthread_attr_init(&ta);
    pthread_attr_setinheritsched(&ta, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&ta, SCHED_OTHER);
    pthread_attr_setschedparam(&ta, &sp);
    rc = pthread_create(&r->thread, &ta, writer_main, r);
    pthread_attr_destroy(&ta);
    if (rc != 0) rc = pthread_create(&r->thread, NULL, writer_main, r);
    if (rc != 0) return -1;
    r->thread_on = 1;
    return 0;
}

rec_t *rec_create(const char *data_dir) {
    rec_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    if (pthread_mutex_init(&r->mu, NULL) != 0) {
        free(r);
        return NULL;
    }
    r->ring = calloc(REC_RING_FRAMES, REC_MAX_FRAME_BYTES);
    if (!r->ring) {
        pthread_mutex_destroy(&r->mu);
        free(r);
        return NULL;
    }
    r->margin = REC_MARGIN_BYTES;
    r->fake_free = -1;
    r->ring_cap = REC_RING_FRAMES;
    atomic_store_explicit(&r->len_index, 1, memory_order_relaxed);
    atomic_store_explicit(&r->bits_index, 0, memory_order_relaxed);
    atomic_store_explicit(&r->rate_now, 44100, memory_order_relaxed);
    atomic_store_explicit(&r->mode, REC_MODE_IDLE, memory_order_relaxed);
    rec_set_drive(r, data_dir);
    show_folder_resolve(r);
    if (ensure_thread(r) != 0) {
        free(r->ring);
        pthread_mutex_destroy(&r->mu);
        free(r);
        return NULL;
    }
    return r;
}

void rec_destroy(rec_t *r) {
    if (!r) return;
    atomic_store_explicit(&r->hold, 0, memory_order_release);
    if (atomic_load_explicit(&r->mode, memory_order_acquire) == REC_MODE_REC)
        ask_stop(r, WHY_USER);
    atomic_store_explicit(&r->quit, 1, memory_order_release);
    if (r->thread_on) {
        pthread_join(r->thread, NULL);
        r->thread_on = 0;
    }
    if (r->out) {
        fclose(r->out);
        r->out = NULL;
    }
    pthread_mutex_destroy(&r->mu);
    free(r->ring);
    free(r);
}

void rec_set_override(rec_t *r, const char *folder) {
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    if (atomic_load_explicit(&r->mode, memory_order_acquire) == REC_MODE_REC) {
        pthread_mutex_unlock(&r->mu);
        return;
    }
    r->override[0] = '\0';
    if (folder) snprintf(r->override, sizeof r->override, "%s", folder);
    pthread_mutex_unlock(&r->mu);
    show_folder_resolve(r);
}

void rec_note_rate(rec_t *r, int rate) {
    if (!r || rate < 8000 || rate > 192000) return;
    atomic_store_explicit(&r->rate_now, rate, memory_order_relaxed);
    if (atomic_load_explicit(&r->mode, memory_order_acquire) == REC_MODE_REC) {
        int cur = atomic_load_explicit(&r->rec_rate, memory_order_relaxed);
        if (cur >= 8000 && rate != cur) ask_stop(r, WHY_USER);
    }
}

int rec_arm(rec_t *r, int on) {
    int mode;
    if (!r) return 0;
    pthread_mutex_lock(&r->mu);
    mode = atomic_load_explicit(&r->mode, memory_order_acquire);
    if (!on) {
        atomic_store_explicit(&r->armed, 0, memory_order_relaxed);
        if (mode == REC_MODE_REC) ask_stop(r, WHY_USER);
        else {
            atomic_store_explicit(&r->mode, REC_MODE_IDLE, memory_order_release);
            show_folder_cached_locked(r);
        }
        bump(r);
        pthread_mutex_unlock(&r->mu);
        return 0;
    }
    if (mode == REC_MODE_REC) {
        pthread_mutex_unlock(&r->mu);
        return 1;
    }
    atomic_store_explicit(&r->armed, 1, memory_order_relaxed);
    atomic_store_explicit(&r->mode, REC_MODE_ARMED, memory_order_release);
    show_folder_cached_locked(r);
    bump(r);
    pthread_mutex_unlock(&r->mu);
    return 1;
}

int rec_record(rec_t *r) {
    int rate, len, bits;
    unsigned cap, max_frames;
    long long frames;
    if (!r) return -1;
    pthread_mutex_lock(&r->mu);
    if (atomic_load_explicit(&r->mode, memory_order_acquire) == REC_MODE_REC) {
        pthread_mutex_unlock(&r->mu);
        return 0;
    }
    if (!atomic_load_explicit(&r->armed, memory_order_acquire)) {
        atomic_store_explicit(&r->note, REC_NOTE_ARM, memory_order_relaxed);
        set_text_locked(r, "Arm first");
        bump(r);
        pthread_mutex_unlock(&r->mu);
        return -1;
    }
    rate = sane_rate(atomic_load_explicit(&r->rate_now, memory_order_relaxed));
    len = atomic_load_explicit(&r->len_index, memory_order_relaxed);
    bits = atomic_load_explicit(&r->bits_index, memory_order_relaxed);
    max_frames = REC_MAX_WAV_DATA / frame_bytes_for_bits(k_bits[bits]);
    cap = r->test_cap;
    if (!cap) {
        frames = rec_cap_frames(rec_minutes(len), rate);
        if (frames < 1 || frames > max_frames) {
            atomic_store_explicit(&r->note, REC_NOTE_DISK, memory_order_relaxed);
            atomic_store_explicit(&r->mode, REC_MODE_ERROR, memory_order_release);
            set_text_locked(r, "Too long");
            bump(r);
            pthread_mutex_unlock(&r->mu);
            return -1;
        }
        cap = (unsigned)frames;
    } else if (cap > max_frames) {
        cap = max_frames;
    }
    r->open_cap = cap;
    r->open_rate = rate;
    atomic_store_explicit(&r->rec_rate, rate, memory_order_relaxed);
    atomic_store_explicit(&r->wpos, 0, memory_order_relaxed);
    atomic_store_explicit(&r->rpos, 0, memory_order_relaxed);
    atomic_store_explicit(&r->taken, 0, memory_order_relaxed);
    atomic_store_explicit(&r->committed, 0, memory_order_relaxed);
    atomic_store_explicit(&r->cap_frames, cap, memory_order_relaxed);
    atomic_store_explicit(&r->len_used, len, memory_order_relaxed);
    atomic_store_explicit(&r->bits_used, bits, memory_order_relaxed);
    atomic_store_explicit(&r->why, WHY_NONE, memory_order_relaxed);
    atomic_store_explicit(&r->stopping, 0, memory_order_relaxed);
    atomic_store_explicit(&r->need_open, 1, memory_order_release);
    show_folder_cached_locked(r);
    atomic_store_explicit(&r->mode, REC_MODE_REC, memory_order_release);
    bump(r);
    pthread_mutex_unlock(&r->mu);
    return 0;
}

void rec_stop(rec_t *r) {
    int mode;
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    atomic_store_explicit(&r->armed, 0, memory_order_relaxed);
    mode = atomic_load_explicit(&r->mode, memory_order_acquire);
    if (mode == REC_MODE_REC) ask_stop(r, WHY_USER);
    else {
        atomic_store_explicit(&r->mode, REC_MODE_IDLE, memory_order_release);
        show_folder_cached_locked(r);
    }
    bump(r);
    pthread_mutex_unlock(&r->mu);
}

/* Like Tributary, the peak rises immediately and falls by 1/16 per block.
 * Keep the hold for the filmstrip and bump the revision on visible steps. */
static void note_meter(rec_t *r, const float *left, const float *right, int frames) {
    const float *channels[] = {left, right};
    float peak = 0.f;
    for (int channel = 0; channel < 2; channel++) {
        const float *samples = channels[channel];
        if (!samples) continue;
        for (int i = 0; i < frames; i++) {
            float level = fabsf(samples[i]);
            if (level > peak) peak = level;
        }
    }
    int peak_level = peak >= 1.f ? REC_METER_MAX : (int)(peak * REC_METER_MAX);
    int held = atomic_load_explicit(&r->meter, memory_order_relaxed);
    int next = peak_level > held ? peak_level : held - (held >> 4);
    atomic_store_explicit(&r->meter, next, memory_order_relaxed);
    int shown = next * 100 / REC_METER_MAX;
    if (shown != r->meter_shown) {
        r->meter_shown = shown;
        bump(r);
    }
}

void rec_listen(rec_t *r, const float *left, const float *right, int frames, int rate) {
    unsigned have, cap, room, space, n, w, bits, frame_bytes;
    int take_rate;
    int hit_cap = 0, hit_slow = 0;
    if (!r || frames < 1) return;
    note_meter(r, left, right, frames);
    if (atomic_load_explicit(&r->mode, memory_order_acquire) != REC_MODE_REC) {
        if (rate >= 8000 && rate <= 192000)
            atomic_store_explicit(&r->rate_now, rate, memory_order_relaxed);
        return;
    }
    atomic_fetch_add_explicit(&r->in_audio, 1, memory_order_seq_cst);
    if (atomic_load_explicit(&r->mode, memory_order_seq_cst) != REC_MODE_REC
        || atomic_load_explicit(&r->stopping, memory_order_seq_cst)) {
        atomic_fetch_sub_explicit(&r->in_audio, 1, memory_order_release);
        return;
    }
    take_rate = atomic_load_explicit(&r->rec_rate, memory_order_relaxed);
    if (rate >= 8000 && rate <= 192000 && rate != take_rate) {
        atomic_store_explicit(&r->rate_now, rate, memory_order_relaxed);
        ask_stop(r, WHY_USER);
        atomic_fetch_sub_explicit(&r->in_audio, 1, memory_order_release);
        return;
    }
    have = atomic_load_explicit(&r->taken, memory_order_relaxed);
    cap = atomic_load_explicit(&r->cap_frames, memory_order_relaxed);
    if (have >= cap) {
        ask_stop(r, WHY_CAP);
        atomic_fetch_sub_explicit(&r->in_audio, 1, memory_order_release);
        return;
    }
    room = cap - have;
    if ((unsigned)frames > room) {
        frames = (int)room;
        hit_cap = 1;
    }
    space = ring_space(r);
    if ((unsigned)frames > space) {
        frames = (int)space;
        hit_slow = 1;
    }
    bits = k_bits[atomic_load_explicit(&r->bits_used, memory_order_relaxed)];
    frame_bytes = frame_bytes_for_bits(bits);
    w = atomic_load_explicit(&r->wpos, memory_order_relaxed);
    n = 0;
    while (n < (unsigned)frames) {
        unsigned step = (unsigned)frames - n;
        uint8_t tmp[REC_MAX_FRAME_BYTES * 128];
        unsigned i;
        if (step > 128) step = 128;
        for (i = 0; i < step; i++) {
            float l = left ? left[n + i] : 0.f;
            float rr = right ? right[n + i] : 0.f;
            rec_pack_frame(tmp + (size_t)i * frame_bytes, l, rr, bits, &r->dither);
        }
        ring_copy_in(r, w + n, tmp, step, frame_bytes);
        n += step;
    }
    if (n) {
        unsigned taken = have + n;
        atomic_store_explicit(&r->wpos, w + n, memory_order_release);
        atomic_store_explicit(&r->taken, taken, memory_order_release);
        if (taken / take_rate != have / take_rate || (cap - taken) / take_rate != (cap - have) / take_rate)
            bump(r);
    }
    if (hit_slow) ask_stop(r, WHY_SLOW);
    else if (hit_cap || have + n >= cap) ask_stop(r, WHY_CAP);
    atomic_fetch_sub_explicit(&r->in_audio, 1, memory_order_release);
}

void mpc_tape_listen(void *inst, const float *left, const float *right, int frames, int rate) {
    rec_listen(inst, left, right, frames, rate);
}

void mpc_tape_set_rate(void *inst, int rate) {
    rec_note_rate(inst, rate);
}

static int key_is(const char *key, const char *name) {
    return key && name && strcmp(key, name) == 0;
}

static void set_options(rec_t *r, const char *len, const char *bits) {
    pthread_mutex_lock(&r->mu);
    if (atomic_load_explicit(&r->mode, memory_order_acquire) != REC_MODE_REC) {
        int changed = 0;
        if (len) {
            int idx = clamp_index(strtol(len, NULL, 10), LEN_COUNT);
            changed |= atomic_exchange_explicit(&r->len_index, idx, memory_order_relaxed) != idx;
        }
        if (bits) {
            int idx = clamp_index(strtol(bits, NULL, 10), BITS_COUNT);
            changed |= atomic_exchange_explicit(&r->bits_index, idx, memory_order_relaxed) != idx;
        }
        if (changed) bump(r);
    }
    pthread_mutex_unlock(&r->mu);
}

void rec_set_param(void *inst, const char *key, const char *val) {
    rec_t *r = inst;
    if (!r || !key || !val) return;
    if (key_is(key, "pad") || key_is(key, "meter")) return;
    if (key_is(key, "len")) {
        set_options(r, val, NULL);
        return;
    }
    if (key_is(key, "bits")) {
        set_options(r, NULL, val);
        return;
    }
    if (key_is(key, "arm")) {
        rec_arm(r, atoi(val) ? 1 : 0);
        return;
    }
    if (key_is(key, "rec")) {
        if (atoi(val)) rec_record(r);
        return;
    }
    if (key_is(key, "stop")) {
        if (atoi(val)) rec_stop(r);
        return;
    }
    if (key_is(key, "state")) {
        const char *len = strstr(val, "len=");
        const char *bits = strstr(val, "bits=");
        /* A chunk from 1.0.0 saved the length alone. */
        if (len || bits) set_options(r, len ? len + 4 : NULL, bits ? bits + 5 : "0");
    }
}

int rec_get_param(void *inst, const char *key, char *buf, int n) {
    rec_t *r = inst;
    int mode, rate, idx;
    unsigned taken, cap;
    if (!r || !key || !buf || n < 2) return 0;
    mode = atomic_load_explicit(&r->mode, memory_order_acquire);
    if (key_is(key, "pad")) return snprintf(buf, (size_t)n, "0");
    if (key_is(key, "len")) {
        idx = mode == REC_MODE_REC
            ? atomic_load_explicit(&r->len_used, memory_order_relaxed)
            : atomic_load_explicit(&r->len_index, memory_order_relaxed);
        return snprintf(buf, (size_t)n, "%d", idx);
    }
    if (key_is(key, "bits")) {
        idx = mode == REC_MODE_REC
            ? atomic_load_explicit(&r->bits_used, memory_order_relaxed)
            : atomic_load_explicit(&r->bits_index, memory_order_relaxed);
        return snprintf(buf, (size_t)n, "%d", idx);
    }
    if (key_is(key, "arm"))
        return snprintf(buf, (size_t)n, "%d", atomic_load_explicit(&r->armed, memory_order_relaxed) ? 1 : 0);
    if (key_is(key, "rec") || key_is(key, "stop")) return snprintf(buf, (size_t)n, "0");
    if (key_is(key, "word")) {
        const char *w = "READY";
        if (mode == REC_MODE_ARMED) w = "ARMED";
        else if (mode == REC_MODE_REC) w = "REC";
        else if (mode == REC_MODE_SAVED) w = "SAVED";
        else if (mode == REC_MODE_ERROR) w = "ERROR";
        return snprintf(buf, (size_t)n, "%s", w);
    }
    if (key_is(key, "elapsed") || key_is(key, "left")) {
        taken = atomic_load_explicit(&r->taken, memory_order_relaxed);
        cap = atomic_load_explicit(&r->cap_frames, memory_order_relaxed);
        if (mode == REC_MODE_REC || mode == REC_MODE_SAVED) {
            rate = atomic_load_explicit(&r->rec_rate, memory_order_relaxed);
            if (rate < 8000) rate = atomic_load_explicit(&r->rate_now, memory_order_relaxed);
        } else {
            rate = atomic_load_explicit(&r->rate_now, memory_order_relaxed);
        }
        rate = sane_rate(rate);
        if (key_is(key, "elapsed")) {
            if (mode != REC_MODE_REC && mode != REC_MODE_SAVED) taken = 0;
            return rec_format_clock(buf, n, (long long)taken, rate);
        }
        if (mode == REC_MODE_SAVED) return rec_format_clock(buf, n, 0, rate);
        if (mode != REC_MODE_REC) {
            idx = atomic_load_explicit(&r->len_index, memory_order_relaxed);
            return rec_format_clock(buf, n, rec_cap_frames(rec_minutes(idx), rate), rate);
        }
        if (taken > cap) taken = cap;
        return rec_format_clock(buf, n, (long long)(cap - taken), rate);
    }
    if (key_is(key, "message")) {
        copy_text(r, buf, n);
        return (int)strlen(buf) > 0 ? (int)strlen(buf) : 1;
    }
    if (key_is(key, "meter")) {
        int held = atomic_load_explicit(&r->meter, memory_order_relaxed);
        return snprintf(buf, (size_t)n, "%.4f", held / (double)REC_METER_MAX);
    }
    if (key_is(key, "display_rev"))
        return snprintf(buf, (size_t)n, "%u", atomic_load_explicit(&r->rev, memory_order_acquire));
    if (key_is(key, "state")) {
        pthread_mutex_lock(&r->mu);
        int len = atomic_load_explicit(&r->len_index, memory_order_relaxed);
        int bits = atomic_load_explicit(&r->bits_index, memory_order_relaxed);
        pthread_mutex_unlock(&r->mu);
        return snprintf(buf, (size_t)n, "len=%d\nbits=%d\n", len, bits);
    }
    return 0;
}

int rec_mode(const rec_t *r) {
    return r ? atomic_load_explicit(&r->mode, memory_order_acquire) : REC_MODE_IDLE;
}
int rec_armed(const rec_t *r) {
    return r ? atomic_load_explicit(&r->armed, memory_order_acquire) : 0;
}
int rec_note(const rec_t *r) {
    return r ? atomic_load_explicit(&r->note, memory_order_acquire) : REC_NOTE_FOLDER;
}
unsigned rec_taken(const rec_t *r) {
    return r ? atomic_load_explicit(&r->taken, memory_order_acquire) : 0;
}
unsigned rec_committed(const rec_t *r) {
    return r ? atomic_load_explicit(&r->committed, memory_order_acquire) : 0;
}

int rec_wait(rec_t *r, int ms) {
    int step = 5;
    if (!r) return REC_MODE_IDLE;
    for (int waited = 0; waited <= ms; waited += step) {
        int mode = atomic_load_explicit(&r->mode, memory_order_acquire);
        if (mode != REC_MODE_REC) return mode;
        struct timespec ts = { 0, step * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    return atomic_load_explicit(&r->mode, memory_order_acquire);
}

void rec_test_set_cap_frames(rec_t *r, unsigned frames) {
    if (!r || atomic_load_explicit(&r->mode, memory_order_acquire) == REC_MODE_REC) return;
    r->test_cap = frames;
}
void rec_test_set_margin(rec_t *r, long long bytes) {
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    r->margin = bytes < 0 ? 0 : bytes;
    pthread_mutex_unlock(&r->mu);
}
void rec_test_set_free(rec_t *r, long long bytes) {
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    r->fake_free = bytes;
    pthread_mutex_unlock(&r->mu);
}
void rec_test_set_header_every(rec_t *r, unsigned frames) {
    if (!r || atomic_load_explicit(&r->mode, memory_order_acquire) == REC_MODE_REC) return;
    r->header_every = frames;
}
void rec_test_set_ring(rec_t *r, unsigned frames) {
    if (!r || atomic_load_explicit(&r->mode, memory_order_acquire) == REC_MODE_REC) return;
    if (frames < 128 || frames > REC_RING_FRAMES || (frames & (frames - 1u)) != 0) return;
    r->ring_cap = frames;
}
void rec_test_hold_writer(rec_t *r, int hold) {
    if (!r) return;
    atomic_store_explicit(&r->hold, hold ? 1 : 0, memory_order_release);
}
