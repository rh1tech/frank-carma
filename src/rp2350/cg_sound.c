/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Sound output, on frank-sdk's audio (frank/audio.h: HDMI, the board's I2S
 * DAC or codec, PWM; one ring of 16-bit stereo frames, L | R << 16, that
 * the output drains at its rate). The mixer (dethrace's audio backend,
 * harness/audio/frank.c) runs on core 1, between the video interrupts, at
 * CG_SAMPLE_RATE (22050 Hz, the game's sounds' own rate); each block goes
 * through a 2x low-pass FIR to 44.1 kHz (80 taps, the even half of a 4x
 * design: flat to 8 kHz, -55 dB from 12.5 kHz) and into the ring, kept
 * full. The FIR keeps the images of the 22 kHz sound out of the DACs with
 * no filter of their own (the M2's TDA1387: a harsh, overdriven edge,
 * frank-diablo).
 *
 * Core 0 never waits for the mixer: a game frame that takes long (loading a
 * track) does not starve the sound, only what the game asks to play waits.
 */

#include <stdio.h>
#include <arm_acle.h>
#include <string.h>

#include "frank/audio.h"
#include "hardware/sync.h"
#include "pico.h"
#include "hardware/timer.h"
#include "cg_platform.h"

#define CG_SAMPLE_RATE 22050 /* the mix */
#define OUT_RATE (2 * CG_SAMPLE_RATE)
#define MIX_BLOCK 128

static cg_mix_fn_t mixer;
static volatile bool started;
static volatile uint32_t tone_frames; /* "tone": a 1 kHz test tone instead of the mix */
static uint32_t tone_phase;
static uint32_t frames_out;

/* the 2x FIR: phases 0 and 2 of a 4x, 20 taps each (frank-diablo's) */
#define TAPS 20
static const int16_t fir[2][TAPS] __attribute__((aligned(4))) = {
    {35, -101, 212, -365, 531, -651, 615, -198, -1423, 29912, 6316, -3509, 2337, -1552, 972, -556, 280, -119, 38, -6},
    {0, 11, -62, 193, -464, 955, -1779, 3170, -5906, 15918, 24686, -5579, 2339, -998, 349, -51, -56, 67, -43, 17},
};
/* the last TAPS frames of each channel, each one at hist_pos and
 * hist_pos + TAPS (a window without a wrap), the newest last */
static int16_t hist[2][2 * TAPS];
static uint32_t hist_pos;

static inline uint32_t ld2(const int16_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static inline int16_t __not_in_flash_func(sat16)(int32_t v) {
    return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
}

/* MIX_BLOCK frames at 22050 Hz (interleaved L, R) to 2 * MIX_BLOCK at 44.1 kHz */
static void __not_in_flash_func(upsample)(const int16_t *in, uint32_t *out) {
    uint32_t h = hist_pos;
    for (int i = 0; i < MIX_BLOCK; i++) {
        h = h + 1 == TAPS ? 0 : h + 1;
        hist[0][h] = hist[0][h + TAPS] = in[2 * i];
        hist[1][h] = hist[1][h + TAPS] = in[2 * i + 1];
        const int16_t *wl = &hist[0][h + 1], *wr = &hist[1][h + 1];
        for (int ph = 0; ph < 2; ph++) {
            /* two taps an instruction (SMLAD: the M33's dual 16-bit
             * multiply-accumulate); the windows' words may be unaligned,
             * which the M33 loads as they are */
            const int16_t *c = fir[ph];
            int32_t l = 1 << 14, r = 1 << 14;
            for (int k = 0; k < TAPS; k += 2) {
                const uint32_t cc = ld2(c + k);
                l = (int32_t)__smlad(cc, ld2(wl + k), (uint32_t)l);
                r = (int32_t)__smlad(cc, ld2(wr + k), (uint32_t)r);
            }
            out[2 * i + ph] = (uint16_t)sat16(l >> 15) | (uint32_t)(uint16_t)sat16(r >> 15) << 16;
        }
    }
    hist_pos = h;
}

/* core 1, thread mode (its idle loop): the ring kept full */
void __not_in_flash_func(cg_sound_core1)(void) {
    static int16_t block[MIX_BLOCK * 2];
    static uint32_t out[MIX_BLOCK * 2];
    cg_mix_fn_t mix = mixer;
    if (!started || (!mix && !tone_frames)) return;
    /* the ring looked at every 2 ms, not on each turn of core 1's loop
     * (between every few of the rasteriser's primitives): a block is 5.8 ms */
    static uint32_t last_check;
    const uint32_t now = time_us_32();
    if (now - last_check < 2000) return;
    last_check = now;
    while (frank_audio_free() >= 2 * MIX_BLOCK) {
        if (tone_frames) {
            /* a triangle wave, 1 kHz, -12 dBFS */
            for (int i = 0; i < MIX_BLOCK; i++) {
                tone_phase += (uint32_t)(1000ull * 65536 * 65536 / CG_SAMPLE_RATE);
                int32_t t = (int32_t)(tone_phase >> 16);
                int v = (t < 32768 ? t : 65535 - t) / 2 - 8192;
                block[2 * i] = block[2 * i + 1] = (int16_t)v;
            }
            tone_frames = tone_frames > MIX_BLOCK ? tone_frames - MIX_BLOCK : 0;
        } else {
            mix(block, MIX_BLOCK);
            cg_music_mix(block, MIX_BLOCK); /* the CD music (cg_music.c) */
        }
        upsample(block, out);
        frank_audio_write(out, 2 * MIX_BLOCK);
        frames_out += 2 * MIX_BLOCK;
    }
}

/* "-hdmisound" in /carma/args.txt (main.c): the sound on HDMI */
bool cg_hdmi_sound;

/* the output, on core 0: the board's default (frank-sdk FRANK_AUDIO_AUTO:
 * its DAC or codec, else PWM, else HDMI), with the picture in plain DVI,
 * which every monitor shows; HDMI when args.txt asks for it and there is an
 * HDMI picture (DEL held at power-on: not this boot, frank-sdk) */
static void start_output(void) {
    if (started) return;
#if CG_AUDIO_DEFAULT_HDMI
    const frank_audio_out_t want = cg_hdmi_sound ? FRANK_AUDIO_HDMI : FRANK_AUDIO_AUTO;
#else
    const frank_audio_out_t want = FRANK_AUDIO_AUTO;
#endif
    if (frank_audio_init(want, OUT_RATE) < 0 && frank_audio_init(FRANK_AUDIO_AUTO, OUT_RATE) < 0) {
        printf("sound: no output\n");
        return;
    }
    printf("sound: %s, %d Hz (the mix %d Hz)\n", frank_audio_name(), OUT_RATE, CG_SAMPLE_RATE);
    __dmb();
    started = true;
}

/* the output rate the mixer resamples to */
int cg_sound_rate(void) {
    return CG_SAMPLE_RATE;
}

void cg_sound_init(cg_mix_fn_t mix) {
    memset(hist, 0, sizeof(hist));
    __dmb();
    mixer = mix;
    start_output();
}

void cg_sound_service(void) {
}

/* the console's "tone": seconds of a 1 kHz test tone */
void cg_sound_tone(int seconds) {
    start_output();
    tone_frames = (uint32_t)seconds * CG_SAMPLE_RATE;
}

/* frames the output has played (its own rate) */
uint32_t cg_sound_frames_played(void) {
    return frank_audio_consumed();
}
