/* Cap, free space, and WAV header checks. No MPC, no network.
 * Copyright (C) 2026 Stampman3000
 * This program is free software under the GNU General Public License, version 3.
 */
#include "../src/recorder.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int failures = 0;

static void check(int ok, const char *what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

static void sleep_ms(int ms) {
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static int wait_committed(rec_t *r, unsigned n, int ms) {
    for (int t = 0; t <= ms; t += 5) {
        if (rec_committed(r) >= n) return 1;
        sleep_ms(5);
    }
    return 0;
}

static rec_t *make_rec(const char *dir) {
    rec_t *r = rec_create(NULL);
    if (!r) return NULL;
    rec_set_override(r, dir);
    rec_note_rate(r, 44100);
    rec_test_set_free(r, 1LL << 40);
    rec_test_set_margin(r, 1024 * 1024);
    return r;
}

static int push_n(rec_t *r, int n, int *seq, int check_untouched) {
    while (n > 0) {
        int c = n > 128 ? 128 : n;
        float L[128], R[128], Lb[128], Rb[128];
        for (int i = 0; i < c; i++) {
            int k = *seq + i;
            L[i] = (float)(k % 17) / 17.f;
            R[i] = (float)((k % 13) - 6) / 7.f;
        }
        memcpy(Lb, L, sizeof L);
        memcpy(Rb, R, sizeof R);
        rec_listen(r, L, R, c, 44100);
        if (check_untouched && (memcmp(L, Lb, sizeof L) || memcmp(R, Rb, sizeof R))) return 0;
        *seq += c;
        n -= c;
    }
    return 1;
}

static int wav_count(const char *dir) {
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    if (!d) return -1;
    while ((e = readdir(d))) {
        size_t L = strlen(e->d_name);
        if (L > 4 && strcmp(e->d_name + L - 4, ".wav") == 0) n++;
    }
    closedir(d);
    return n;
}

static int only_wav(const char *dir, char *out, size_t n) {
    DIR *d = opendir(dir);
    struct dirent *e;
    int found = 0;
    if (!d) return -1;
    while ((e = readdir(d))) {
        size_t L = strlen(e->d_name);
        if (L > 4 && strcmp(e->d_name + L - 4, ".wav") == 0) {
            snprintf(out, n, "%s/%s", dir, e->d_name);
            found++;
        }
    }
    closedir(d);
    return found == 1 ? 0 : -1;
}

static int load_wav(const char *path, uint32_t rate, uint8_t **data, uint32_t *frames) {
    FILE *f = fopen(path, "rb");
    uint8_t hdr[44];
    uint32_t n = 0;
    if (!f) return -1;
    if (fread(hdr, 1, 44, f) != 44 || rec_wav_check(hdr, rate, &n) != 0) {
        fclose(f);
        return -1;
    }
    *frames = n;
    *data = malloc((size_t)n * 6u);
    if (n && (!*data || fread(*data, 6, n, f) != n)) {
        free(*data);
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

static void test_table(void) {
    char b[32];
    check(rec_minutes(-3) == 5, "minutes clamp low");
    check(rec_minutes(0) == 5, "minutes 5");
    check(rec_minutes(1) == 10, "minutes 10");
    check(rec_minutes(2) == 20, "minutes 20");
    check(rec_minutes(3) == 30, "minutes 30");
    check(rec_minutes(4) == 60, "minutes 60");
    check(rec_minutes(9) == 60, "minutes clamp high");
    check(rec_cap_frames(10, 44100) == 44100LL * 600, "10 min at 44.1 is 600 seconds");
    check(rec_cap_frames(60, 48000) == 48000LL * 3600, "60 min at 48k");
    check(rec_cap_frames(0, 44100) == 0, "zero minutes is refused");
    check(rec_file_bytes(10) == 104, "ten frames plus a 44-byte header");
    rec_format_clock(b, sizeof b, 0, 44100);
    check(strcmp(b, "00:00") == 0, "clock zero");
    rec_format_clock(b, sizeof b, 44100, 44100);
    check(strcmp(b, "00:01") == 0, "clock one second");
    rec_format_clock(b, sizeof b, 44100LL * 70, 44100);
    check(strcmp(b, "01:10") == 0, "clock 1:10");
    rec_format_clock(b, sizeof b, 44100LL * 600, 44100);
    check(strcmp(b, "10:00") == 0, "clock 10:00");
    rec_format_clock(b, sizeof b, 44100LL * 3600, 44100);
    check(strcmp(b, "60:00") == 0, "clock 60:00");
}

static void test_space_math(void) {
    long long file = rec_file_bytes(1000);
    long long margin = 64LL * 1024 * 1024;
    char b[80];
    check(rec_space_for_start(file + margin, file, margin) == REC_SPACE_OK, "exact room for the take plus the margin");
    check(rec_space_for_start(file + margin - 1, file, margin) == REC_SPACE_LOW, "one byte short refuses the take");
    check(rec_space_for_start(-1, file, margin) == REC_SPACE_UNKNOWN, "a failed check is not treated as empty");
    check(rec_space_should_stop(1000, 1000, 6) == 1, "a chunk that would eat the margin stops");
    check(rec_space_should_stop(1006, 1000, 6) == 0, "a chunk that leaves the margin continues");
    check(rec_space_should_stop(999, 1000, 0) == 1, "already under the margin stops");
    check(rec_space_should_stop(-1, 1000, 6) == 0, "an unknown reading does not kill a running take");
    rec_format_need(b, sizeof b, 1048576, 1048576, 512 * 1024);
    check(strcmp(b, "Need 2 MB, 0 MB free") == 0, "need message rounds the requirement up");
    rec_format_need(b, sizeof b, 10 * 1048576LL, 0, 10 * 1048576LL);
    check(strcmp(b, "Need 10 MB, 10 MB free") == 0, "need message shows whole megabytes free");
}

static void test_pack_and_header(const char *dir) {
    uint8_t d[6], hdr[44], got[12];
    uint32_t frames = 7;
    char path[512];
    FILE *f;
    rec_pack_frame(d, 0.f, 0.f);
    check(d[0] == 0 && d[1] == 0 && d[2] == 0 && d[3] == 0 && d[4] == 0 && d[5] == 0, "silence packs to zero");
    rec_pack_frame(d, 1.f, -1.f);
    check(d[0] == 0xff && d[1] == 0xff && d[2] == 0x7f, "full scale left is 24-bit max");
    check(d[3] == 0x01 && d[4] == 0x00 && d[5] == 0x80, "full scale right is 24-bit min-plus-one");
    rec_pack_frame(d, 0.5f, -0.5f);
    check(d[0] == 0x00 && d[1] == 0x00 && d[2] == 0x40, "half scale rounds to 0x400000");
    check(d[3] == 0x00 && d[4] == 0x00 && d[5] == 0xc0, "negative half scale rounds to 0xc00000");

    snprintf(path, sizeof path, "%s/hdr.wav", dir);
    f = fopen(path, "wb+");
    check(f != NULL, "header test file opens");
    if (!f) return;
    check(rec_update_wav(f, 48000, 0) == 0, "empty header writes");
    check(fseeko(f, 0, SEEK_SET) == 0 && fread(hdr, 1, 44, f) == 44, "empty header reads back");
    check(rec_wav_check(hdr, 48000, &frames) == 0 && frames == 0, "empty header is a valid 48 kHz wav");
    {
        uint8_t a[6], b[6];
        rec_pack_frame(a, 0.f, 0.f);
        rec_pack_frame(b, 1.f, -1.f);
        check(fseeko(f, 44, SEEK_SET) == 0, "seek to the data");
        check(fwrite(a, 1, 6, f) == 6 && fwrite(b, 1, 6, f) == 6, "two frames written under the old header");
        check(rec_update_wav(f, 48000, 2) == 0, "header updated to 2 frames");
        fclose(f);
        f = fopen(path, "rb+");
        check(f && fread(hdr, 1, 44, f) == 44 && rec_wav_check(hdr, 48000, &frames) == 0 && frames == 2,
              "reopen sees 2 frames at 48 kHz");
        check(f && fread(got, 1, 12, f) == 12 && memcmp(got, a, 6) == 0 && memcmp(got + 6, b, 6) == 0,
              "header rewrite kept the samples");
        if (f) {
            uint8_t extra[12];
            memcpy(extra, a, 6);
            memcpy(extra + 6, a, 6);
            check(fseeko(f, 0, SEEK_END) == 0 && fwrite(extra, 1, 12, f) == 12, "two more frames appended");
            check(rec_update_wav(f, 48000, 4) == 0, "header updated to 4 frames");
            fclose(f);
        }
        f = fopen(path, "rb");
        check(f && fread(hdr, 1, 44, f) == 44 && rec_wav_check(hdr, 48000, &frames) == 0 && frames == 4,
              "second update still parses");
        check(f && fread(got, 1, 12, f) == 12 && memcmp(got, a, 6) == 0 && memcmp(got + 6, b, 6) == 0,
              "first samples survive the second header update");
        if (f) fclose(f);
    }
}

static void test_screen_defaults(const char *dir) {
    rec_t *r = make_rec(dir);
    char b[64];
    check(r != NULL, "recorder starts");
    if (!r) return;
    check(rec_get_param(r, "word", b, sizeof b) > 0 && strcmp(b, "READY") == 0, "opens on READY");
    check(rec_get_param(r, "left", b, sizeof b) > 0 && strcmp(b, "10:00") == 0, "default cap is 10:00");
    check(rec_get_param(r, "elapsed", b, sizeof b) > 0 && strcmp(b, "00:00") == 0, "elapsed starts at zero");
    rec_set_param(r, "len", "4");
    check(rec_get_param(r, "left", b, sizeof b) > 0 && strcmp(b, "60:00") == 0, "60 min shows 60:00 left");
    rec_set_param(r, "len", "0");
    check(rec_get_param(r, "left", b, sizeof b) > 0 && strcmp(b, "05:00") == 0, "5 min shows 05:00 left");
    rec_set_param(r, "state", "len=3\n");
    check(rec_get_param(r, "len", b, sizeof b) > 0 && strcmp(b, "3") == 0, "saved length restores");
    check(rec_get_param(r, "left", b, sizeof b) > 0 && strcmp(b, "30:00") == 0, "restored length is 30:00");
    check(rec_record(r) == -1 && rec_note(r) == REC_NOTE_ARM, "record before arm is refused");
    check(rec_mode(r) == REC_MODE_IDLE, "refusing record leaves the deck ready");
    check(wav_count(dir) == 0, "refusing record writes no file");
    rec_destroy(r);
}

static void test_cap_and_live_header(const char *dir) {
    rec_t *r = make_rec(dir);
    char path[512], word[32], msg[256];
    uint8_t *data = NULL;
    uint32_t frames = 0;
    int seq = 0;
    int hdr_ok = 0;
    check(r != NULL, "cap recorder starts");
    if (!r) return;
    rec_test_set_cap_frames(r, 300);
    rec_test_set_header_every(r, 64);
    check(rec_arm(r, 1) == 1, "arm");
    check(rec_record(r) == 0 && rec_mode(r) == REC_MODE_REC, "record starts");
    rec_set_param(r, "len", "4");
    check(rec_get_param(r, "len", word, sizeof word) > 0 && strcmp(word, "1") == 0, "length stays put while recording");
    check(push_n(r, 200, &seq, 1), "audio buffers are not modified");
    check(wait_committed(r, 64, 2000), "writer committed at least one header interval");
    check(only_wav(dir, path, sizeof path) == 0, "one wav appeared");
    for (int i = 0; i < 50 && !hdr_ok; i++) {
        uint8_t hdr[44];
        FILE *f = fopen(path, "rb");
        uint32_t n = 0;
        if (f && fread(hdr, 1, 44, f) == 44 && rec_wav_check(hdr, 44100, &n) == 0 && n >= 64 && n <= rec_committed(r))
            hdr_ok = 1;
        if (f) fclose(f);
        if (!hdr_ok) sleep_ms(20);
    }
    check(hdr_ok, "header stays valid while the take is still running");
    check(push_n(r, 200, &seq, 1), "rest of the capped take");
    check(rec_wait(r, 3000) == REC_MODE_SAVED, "cap stops the take");
    check(rec_note(r) == REC_NOTE_CAP, "the stop says it hit the cap");
    check(rec_get_param(r, "word", word, sizeof word) > 0 && strcmp(word, "SAVED") == 0, "screen says SAVED");
    check(rec_get_param(r, "message", msg, sizeof msg) > 0 && strcmp(msg, "Hit the cap") == 0, "cap message");
    check(rec_armed(r) == 0, "arm drops when the file is closed");
    check(rec_taken(r) == 300, "exactly 300 frames were captured");
    check(load_wav(path, 44100, &data, &frames) == 0 && frames == 300, "saved wav is 300 frames, 44.1 kHz, 24-bit");
    if (data && frames == 300) {
        uint8_t expect[6];
        rec_pack_frame(expect, 0.f, (float)(0 - 6) / 7.f);
        /* seq 0: k % 17 == 0 so left is 0; (0 % 13) - 6 = -6 */
        check(memcmp(data, expect, 6) == 0, "first saved frame matches the input");
        rec_pack_frame(expect, (float)(299 % 17) / 17.f, (float)((299 % 13) - 6) / 7.f);
        check(memcmp(data + 299 * 6, expect, 6) == 0, "last saved frame is the cap, not a later one");
    }
    free(data);
    seq = 0;
    push_n(r, 128, &seq, 1);
    check(rec_taken(r) == 300, "audio after the cap is not recorded");
    rec_destroy(r);
}

static void test_space_refuse(const char *dir) {
    rec_t *r = make_rec(dir);
    char msg[128];
    long long file, margin, freeb;
    check(r != NULL, "space recorder starts");
    if (!r) return;
    rec_test_set_cap_frames(r, 1000);
    margin = 64LL * 1024 * 1024;
    rec_test_set_margin(r, margin);
    file = rec_file_bytes(1000);
    freeb = file + margin - 1;
    rec_test_set_free(r, freeb);
    check(rec_arm(r, 1) == 1, "arm before a short card");
    check(rec_record(r) == 0, "record request hands off to writer without blocking");
    check(rec_wait(r, 3000) == REC_MODE_ERROR, "short card refuses to start and goes to ERROR");
    check(rec_note(r) == REC_NOTE_SPACE, "the note is low space");
    check(rec_get_param(r, "message", msg, sizeof msg) > 0 && strstr(msg, "Need") && strstr(msg, "MB free"),
          "the message says how much space is needed");
    check(wav_count(dir) == 0, "a refused take leaves no wav");
    rec_destroy(r);
}

static void test_space_stop(const char *dir) {
    rec_t *r = make_rec(dir);
    char path[512], msg[128];
    uint8_t *data = NULL;
    uint32_t frames = 0;
    int seq = 0;
    long long margin = 1024 * 1024;
    check(r != NULL, "running-space recorder starts");
    if (!r) return;
    rec_test_set_cap_frames(r, 100000);
    rec_test_set_header_every(r, 32);
    rec_test_set_margin(r, margin);
    rec_test_set_free(r, 1LL << 40);
    check(rec_arm(r, 1) == 1 && rec_record(r) == 0, "take starts with room to spare");
    check(push_n(r, 96, &seq, 1), "some audio before the card fills");
    check(wait_committed(r, 32, 2000), "some audio reached disk");
    rec_test_set_free(r, margin);
    check(rec_wait(r, 3000) == REC_MODE_SAVED, "low space stops the take");
    check(rec_note(r) == REC_NOTE_SPACE_STOP, "the note says space stopped it");
    check(rec_get_param(r, "message", msg, sizeof msg) > 0 && strstr(msg, "kept free"), "message names the margin");
    check(only_wav(dir, path, sizeof path) == 0, "the partial take is still a file");
    check(load_wav(path, 44100, &data, &frames) == 0 && frames >= 32 && frames < 100000, "partial wav plays and is short of the cap");
    free(data);
    rec_destroy(r);
}

static void test_slow_disk(const char *dir) {
    rec_t *r = make_rec(dir);
    char path[512];
    uint8_t *data = NULL;
    uint32_t frames = 0;
    int seq = 0;
    check(r != NULL, "slow-disk recorder starts");
    if (!r) return;
    rec_test_set_ring(r, 1024);
    rec_test_set_cap_frames(r, 100000);
    rec_test_hold_writer(r, 1);
    sleep_ms(30);
    check(rec_arm(r, 1) == 1 && rec_record(r) == 0, "take starts with the writer paused");
    check(push_n(r, 2000, &seq, 1), "push more than the ring holds");
    check(rec_taken(r) == 1024, "the ring stops accepting once it is full");
    rec_test_hold_writer(r, 0);
    check(rec_wait(r, 3000) == REC_MODE_SAVED, "a full ring ends the take");
    check(rec_note(r) == REC_NOTE_SLOW, "the note says the disk was too slow");
    check(only_wav(dir, path, sizeof path) == 0, "slow stop still leaves a wav");
    check(load_wav(path, 44100, &data, &frames) == 0 && frames == 1024, "the wav is exactly the audio that fit in the ring");
    free(data);
    rec_destroy(r);
}

static void test_two_files(const char *dir) {
    char first[512], second[512];
    int seq = 0;
    rec_t *r = make_rec(dir);
    check(r != NULL, "second-take recorder starts");
    if (!r) return;
    rec_test_set_cap_frames(r, 64);
    rec_test_set_header_every(r, 32);
    check(rec_arm(r, 1) == 1 && rec_record(r) == 0, "first take");
    push_n(r, 64, &seq, 0);
    check(rec_wait(r, 3000) == REC_MODE_SAVED, "first take saves");
    check(only_wav(dir, first, sizeof first) == 0, "first name");
    check(rec_arm(r, 1) == 1 && rec_record(r) == 0, "second take");
    seq = 0;
    push_n(r, 64, &seq, 0);
    check(rec_wait(r, 3000) == REC_MODE_SAVED, "second take saves");
    check(wav_count(dir) == 2, "second take does not overwrite the first");
    {
        DIR *d = opendir(dir);
        struct dirent *e;
        int n = 0;
        second[0] = 0;
        while (d && (e = readdir(d))) {
            size_t L = strlen(e->d_name);
            char full[512];
            if (L < 5 || strcmp(e->d_name + L - 4, ".wav")) continue;
            snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
            if (strcmp(full, first) != 0) {
                snprintf(second, sizeof second, "%s", full);
                n++;
            }
        }
        if (d) closedir(d);
        check(n == 1 && second[0] && strcmp(first, second) != 0, "the two names differ");
        check(strstr(second, "Recorder_") != NULL, "names start with Recorder_");
    }
    rec_destroy(r);
}

static void test_destroy_mid_take(const char *dir) {
    rec_t *r = make_rec(dir);
    char path[512];
    uint8_t *data = NULL;
    uint32_t frames = 0;
    int seq = 0;
    check(r != NULL, "mid-take destroy recorder starts");
    if (!r) return;
    rec_test_set_cap_frames(r, 100000);
    check(rec_arm(r, 1) == 1 && rec_record(r) == 0, "mid-take destroy starts");
    check(push_n(r, 256, &seq, 1), "push audio before destroy");
    rec_destroy(r);
    check(only_wav(dir, path, sizeof path) == 0, "destroy mid-take leaves one wav");
    check(load_wav(path, 44100, &data, &frames) == 0 && frames == 256, "destroy mid-take finalises the header");
    free(data);
}

static void test_rate_change_mid_take(const char *dir) {
    rec_t *r = make_rec(dir);
    char path[512];
    uint8_t *data = NULL;
    uint32_t frames = 0;
    float L[128], R[128];
    int seq = 0;
    check(r != NULL, "rate-change recorder starts");
    if (!r) return;
    rec_test_set_cap_frames(r, 100000);
    check(rec_arm(r, 1) == 1 && rec_record(r) == 0, "rate-change take starts at 44.1 kHz");
    check(push_n(r, 128, &seq, 1), "push 128 frames at 44.1 kHz");
    for (int i = 0; i < 128; i++) { L[i] = 0.25f; R[i] = -0.25f; }
    rec_listen(r, L, R, 128, 48000);
    check(rec_wait(r, 3000) == REC_MODE_SAVED, "sample rate change stops the take cleanly");
    check(only_wav(dir, path, sizeof path) == 0, "rate-change leaves one wav");
    check(load_wav(path, 44100, &data, &frames) == 0 && frames == 128, "saved wav kept original 44.1 kHz rate and frames");
    free(data);
    rec_destroy(r);
}

static void test_stop_before_audio(const char *dir) {
    rec_t *r = make_rec(dir);
    check(r != NULL, "empty-stop recorder starts");
    if (!r) return;
    rec_test_hold_writer(r, 1);
    sleep_ms(15);
    check(rec_arm(r, 1) == 1 && rec_record(r) == 0, "record returns without waiting for writer");
    rec_stop(r);
    rec_test_hold_writer(r, 0);
    check(rec_wait(r, 3000) == REC_MODE_IDLE, "stopping before audio returns to IDLE");
    check(rec_note(r) == REC_NOTE_EMPTY, "empty stop note");
    check(wav_count(dir) == 0, "stopping before audio creates no wav");
    rec_destroy(r);
}

int main(void) {
    char tmpl[] = "/tmp/recorder-test-XXXXXX";
    char *dir = mkdtemp(tmpl);
    char sub[256];
    if (!dir) {
        perror("mkdtemp");
        return 1;
    }
    test_table();
    test_space_math();
    test_pack_and_header(dir);
    snprintf(sub, sizeof sub, "%s/screen", dir);
    mkdir(sub, 0755);
    test_screen_defaults(sub);
    snprintf(sub, sizeof sub, "%s/cap", dir);
    mkdir(sub, 0755);
    test_cap_and_live_header(sub);
    snprintf(sub, sizeof sub, "%s/refuse", dir);
    mkdir(sub, 0755);
    test_space_refuse(sub);
    snprintf(sub, sizeof sub, "%s/runspace", dir);
    mkdir(sub, 0755);
    test_space_stop(sub);
    snprintf(sub, sizeof sub, "%s/slow", dir);
    mkdir(sub, 0755);
    test_slow_disk(sub);
    snprintf(sub, sizeof sub, "%s/two", dir);
    mkdir(sub, 0755);
    test_two_files(sub);
    snprintf(sub, sizeof sub, "%s/destroy", dir);
    mkdir(sub, 0755);
    test_destroy_mid_take(sub);
    snprintf(sub, sizeof sub, "%s/rate", dir);
    mkdir(sub, 0755);
    test_rate_change_mid_take(sub);
    snprintf(sub, sizeof sub, "%s/empty", dir);
    mkdir(sub, 0755);
    test_stop_before_audio(sub);
    {
        char cmd[512];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
        if (system(cmd) != 0) fprintf(stderr, "cleanup failed\n");
    }
    if (failures) {
        printf("%d FAILED\n", failures);
        return 1;
    }
    printf("ALL PASSED\n");
    return 0;
}
