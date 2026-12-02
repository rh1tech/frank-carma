/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The CD music: the game's audio tracks as files on the card,
 * /carma/MUSIC/Track02.wav .. Track08.wav (the desktop dethrace's MUSIC/
 * TrackNN.ogg, here IMA ADPCM WAV, 22050 Hz stereo: 4 bits a sample, 48 MB
 * for the CD's seven tracks; 16-bit PCM WAV at 22050 Hz plays too).
 * dethrace's audio backend (harness/audio/frank.c) starts, stops and asks
 * about them as about a CD drive's (AudioBackend_*CDA); when a track ends
 * the game starts the next.
 *
 * Core 0 reads and decodes (cg_music_service: each frame, and each file
 * read of the game's, so a track's load does not starve it) into a ring of
 * 16-bit stereo frames in PSRAM, about 3 s ahead; core 1's mixer adds the
 * ring to the game's sounds at 22050 Hz (cg_music_mix), before the FIR.
 * FatFs is used from core 0 only.
 */

#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "hardware/sync.h"
#include "pico.h"
#include "cg_platform.h"

#define RING 65536u /* frames, a power of two: 3 s at 22050 Hz */
static uint32_t ring[RING] __attribute__((section(".psram_bss.cg_music")));
static volatile uint32_t ring_w, ring_r; /* written by core 0, read by core 1 */
static volatile bool playing;            /* a track is open or its ring not drained */
static volatile bool eof;                /* the file is all in the ring */
static volatile int volume = 255;        /* 0..255 (the game's CD volume) */
/* a stop: core 1 (the ring's reader) moves its position here at its next mix */
static volatile bool flush_req;
static volatile uint32_t flush_to;

static FIL fil;
static bool open;
static int fmt;          /* 1: PCM, 0x11: IMA ADPCM */
static unsigned block;   /* ADPCM: bytes a block (both channels) */
static unsigned per_block; /* ADPCM: frames a block */
static uint32_t data_left; /* bytes of the data chunk not read yet */
static uint8_t buf[2048] __attribute__((section(".psram_bss.cg_music")));

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

bool cg_music_available(void) {
    FILINFO fi;
    return f_stat(CG_BASEDIR "/MUSIC/Track02.wav", &fi) == FR_OK;
}

static void close_file(void) {
    if (open) f_close(&fil);
    open = false;
}

void cg_music_stop(void) {
    playing = false;
    close_file();
    eof = true;
    flush_to = ring_w; /* nothing left to play */
    __dmb();
    flush_req = true;
}

/* The RIFF header: "fmt " (PCM or IMA ADPCM, 22050 Hz, stereo) and the
 * start of "data". */
static bool read_header(void) {
    uint8_t h[12];
    UINT got;
    if (f_read(&fil, h, 12, &got) != FR_OK || got != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return false;
    bool have_fmt = false;
    for (;;) {
        uint8_t c[8];
        if (f_read(&fil, c, 8, &got) != FR_OK || got != 8) return false;
        const uint32_t size = le32(c + 4);
        if (!memcmp(c, "fmt ", 4)) {
            uint8_t f[20] = {0};
            const UINT n = size < sizeof(f) ? size : sizeof(f);
            if (f_read(&fil, f, n, &got) != FR_OK || got != n) return false;
            if (size > n && f_lseek(&fil, f_tell(&fil) + (size - n)) != FR_OK) return false;
            fmt = le16(f);
            const unsigned ch = le16(f + 2), rate = le32(f + 4), bits = le16(f + 14);
            block = le16(f + 12);
            if (ch != 2 || rate != 22050) return false;
            if (fmt == 1 && bits == 16) {
                have_fmt = true;
            } else if (fmt == 0x11 && bits == 4 && block > 8 && block <= sizeof(buf)) {
                per_block = size >= 20 ? le16(f + 18) : (block - 8) + 1;
                have_fmt = true;
            } else {
                return false;
            }
        } else if (!memcmp(c, "data", 4)) {
            data_left = size;
            return have_fmt;
        } else if (f_lseek(&fil, f_tell(&fil) + size + (size & 1)) != FR_OK) {
            return false;
        }
    }
}

bool cg_music_play(int track) {
    cg_music_stop();
    char path[48];
    snprintf(path, sizeof(path), CG_BASEDIR "/MUSIC/Track%02d.wav", track);
    if (f_open(&fil, path, FA_READ) != FR_OK) return false;
    open = true;
    if (!read_header()) {
        printf("music: %s is not a 22050 Hz stereo PCM or IMA ADPCM WAV\n", path);
        close_file();
        return false;
    }
    eof = false;
    __dmb();
    playing = true;
    cg_music_service();
    printf("music: track %d (%s, %lu KB)\n", track, fmt == 0x11 ? "IMA ADPCM" : "PCM", (unsigned long)(data_left >> 10));
    return true;
}

bool cg_music_playing(void) { return playing; }

void cg_music_set_volume(int v) { volume = v < 0 ? 0 : v > 255 ? 255 : v; }

/* ---- IMA ADPCM (the Microsoft WAV layout: a block's header per channel,
 * then 4 bytes of the left channel, 4 of the right, ...) ---- */
static const int16_t step_table[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385,
    24623, 27086, 29794, 32767};
static const int8_t index_table[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

static inline int16_t adpcm_step(int *pred, int *index, unsigned nib) {
    const int step = step_table[*index];
    int diff = step >> 3;
    if (nib & 1) diff += step >> 2;
    if (nib & 2) diff += step >> 1;
    if (nib & 4) diff += step;
    if (nib & 8) diff = -diff;
    int p = *pred + diff;
    *pred = p > 32767 ? 32767 : p < -32768 ? -32768 : p;
    int i = *index + index_table[nib];
    *index = i < 0 ? 0 : i > 88 ? 88 : i;
    return (int16_t)*pred;
}

static inline void put(uint32_t w, int16_t l, int16_t r) {
    ring[w & (RING - 1)] = (uint16_t)l | (uint32_t)(uint16_t)r << 16;
}

/* one block into the ring at w; frames written */
static unsigned decode_block(const uint8_t *b, unsigned n, uint32_t w) {
    int pl = (int16_t)le16(b), il = b[2] > 88 ? 88 : b[2];
    int pr = (int16_t)le16(b + 4), ir = b[6] > 88 ? 88 : b[6];
    unsigned out = 0;
    put(w + out++, (int16_t)pl, (int16_t)pr);
    int16_t l8[8], r8[8];
    for (unsigned off = 8; off + 8 <= n && out < per_block; off += 8) {
        for (int k = 0; k < 4; k++) {
            l8[2 * k] = adpcm_step(&pl, &il, b[off + k] & 15);
            l8[2 * k + 1] = adpcm_step(&pl, &il, b[off + k] >> 4);
            r8[2 * k] = adpcm_step(&pr, &ir, b[off + 4 + k] & 15);
            r8[2 * k + 1] = adpcm_step(&pr, &ir, b[off + 4 + k] >> 4);
        }
        for (int k = 0; k < 8 && out < per_block; k++) put(w + out++, l8[k], r8[k]);
    }
    return out;
}

/* core 0: the ring topped up from the file */
void cg_music_service(void) {
    static bool busy;
    if (!open || busy) return;
    busy = true;
    for (;;) {
        if (flush_req) break; /* the reader has not moved to the stop yet */
        const uint32_t w = ring_w, room = RING - (w - ring_r);
        const unsigned want = fmt == 0x11 ? block : sizeof(buf);
        const unsigned frames = fmt == 0x11 ? per_block : want / 4;
        if (room < frames + 1) break;
        if (!data_left) {
            close_file();
            eof = true;
            break;
        }
        const UINT n = data_left < want ? data_left : want;
        UINT got = 0;
        if (f_read(&fil, buf, n, &got) != FR_OK || got == 0) {
            close_file();
            eof = true;
            break;
        }
        data_left -= got;
        unsigned out;
        if (fmt == 0x11) {
            out = decode_block(buf, got, w);
        } else {
            out = got / 4;
            for (unsigned i = 0; i < out; i++) ring[(w + i) & (RING - 1)] = le32(buf + 4 * i);
        }
        __dmb();
        ring_w = w + out;
    }
    busy = false;
}

static inline int16_t __not_in_flash_func(sat)(int32_t v) {
    return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
}

/* core 1: the music added to n frames of the mix (interleaved L, R) */
void __not_in_flash_func(cg_music_mix)(int16_t *lr, int n) {
    if (flush_req) {
        ring_r = flush_to;
        __dmb();
        flush_req = false;
    }
    if (!playing) return;
    uint32_t r = ring_r;
    const uint32_t w = ring_w;
    const int v = volume;
    int i = 0;
    for (; i < n && r != w; i++, r++) {
        const uint32_t f = ring[r & (RING - 1)];
        lr[2 * i] = sat(lr[2 * i] + ((int16_t)f * v >> 8));
        lr[2 * i + 1] = sat(lr[2 * i + 1] + ((int16_t)(f >> 16) * v >> 8));
    }
    ring_r = r;
    if (r == w && eof) playing = false; /* the track's end: the game starts the next */
}
