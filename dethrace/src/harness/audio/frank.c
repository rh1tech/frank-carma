/*
 * frank-carma: the audio backend for the RP2350. S3's samples (8-bit
 * unsigned PCM, mono or stereo, any rate) play on MAX_VOICES voices with
 * their own pitch, left and right volume and looping; the mix runs on
 * core 1 into src/rp2350/cg_sound.c's ring (cg_sound_init).
 *
 * The game (core 0) only sets a voice's fields; a voice is started by
 * setting `active` last. Stopping one waits until core 1 is out of the
 * mixing block that may still read it (cg_core1_sync), as the sample's
 * memory may be freed right after. No CD audio, no Smacker stream (yet).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "harness/audio.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cg_platform.h"

#define MAX_VOICES 24
#define FRAC_BITS 16

typedef struct {
    const uint8_t* data;
    uint32_t frames;   // length in frames
    uint32_t pos;      // in frames, FRAC_BITS fraction
    uint32_t step;     // per output frame, FRAC_BITS fraction
    int vol_l, vol_r;  // 0..256
    uint8_t channels;
    uint8_t loop;
    volatile uint8_t active;
    void* owner;       // the tFrank_sample that started it
} tVoice;

// S3's type_struct_sample, a channel's: a voice while it plays
typedef struct {
    int voice;
    int rate;     // the sample's own rate
    int new_rate; // the rate it plays at
    int vol_l, vol_r;
} tFrank_sample;

static tVoice voices[MAX_VOICES];
static int output_rate = 22050;

static inline int clip16(int v) {
    return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}

// core 1: frames of interleaved 16-bit stereo
static void __attribute__((section(".time_critical.mix"))) Frank_Mix(int16_t* lr, int frames) {
    static int32_t acc[2 * 128];
    int i, v;

    if (frames > 128) {
        frames = 128;
    }
    memset(acc, 0, sizeof(int32_t) * 2 * frames);
    for (v = 0; v < MAX_VOICES; v++) {
        tVoice* vc = &voices[v];
        uint32_t pos, step, end;
        const uint8_t* d;
        int vl, vr;

        if (!vc->active) {
            continue;
        }
        d = vc->data;
        pos = vc->pos;
        step = vc->step;
        end = vc->frames << FRAC_BITS;
        vl = vc->vol_l;
        vr = vc->vol_r;
        for (i = 0; i < frames; i++) {
            uint32_t idx;
            if (pos >= end) {
                if (!vc->loop || end == 0) {
                    vc->active = 0;
                    break;
                }
                pos -= end;
            }
            idx = pos >> FRAC_BITS;
            if (vc->channels == 2) {
                acc[2 * i] += ((int)d[2 * idx] - 128) * vl;
                acc[2 * i + 1] += ((int)d[2 * idx + 1] - 128) * vr;
            } else {
                int s = (int)d[idx] - 128;
                acc[2 * i] += s * vl;
                acc[2 * i + 1] += s * vr;
            }
            pos += step;
        }
        vc->pos = pos;
    }
    // a voice at full volume peaks at 128 * 256: half scale; two of them full
    for (i = 0; i < 2 * frames; i++) {
        lr[i] = (int16_t)clip16(acc[i]);
    }
}

static void Frank_StopVoice(int v) {
    if (v < 0) {
        return;
    }
    if (voices[v].active) {
        voices[v].active = 0;
        cg_core1_sync();
    }
}

// the sample's voice, if it is still the one playing it
static int Frank_VoiceOf(tFrank_sample* s) {
    if (s->voice >= 0 && voices[s->voice].owner == s && voices[s->voice].active) {
        return s->voice;
    }
    return -1;
}

static void Frank_UpdateVoice(tFrank_sample* s) {
    tVoice* vc;

    if (s->voice < 0 || voices[s->voice].owner != s) {
        return;
    }
    vc = &voices[s->voice];
    vc->vol_l = s->vol_l;
    vc->vol_r = s->vol_r;
    if (s->new_rate > 0) {
        vc->step = (uint32_t)(((uint64_t)s->new_rate << FRAC_BITS) / (uint32_t)output_rate);
    }
}

tAudioBackend_error_code AudioBackend_Init(void) {
    output_rate = cg_sound_rate();
    memset(voices, 0, sizeof(voices));
    cg_sound_init(Frank_Mix);
    return eAB_success;
}

void AudioBackend_UnInit(void) {
    int v;

    for (v = 0; v < MAX_VOICES; v++) {
        voices[v].active = 0;
    }
    cg_core1_sync();
}

/* the CD music: the tracks as files on the card (src/rp2350/cg_music.c) */
tAudioBackend_error_code AudioBackend_InitCDA(void) {
    const int ok = cg_music_available();
    printf("music: CD tracks %s\n", ok ? "on the card" : "not found");
    return ok ? eAB_success : eAB_error;
}

void AudioBackend_UnInitCDA(void) {
}

void* AudioBackend_AllocateSampleTypeStruct(void) {
    tFrank_sample* s;

    s = malloc(sizeof(tFrank_sample));
    if (s == NULL) {
        return NULL;
    }
    s->voice = -1;
    s->rate = 0;
    s->new_rate = 0;
    s->vol_l = s->vol_r = 256;
    return s;
}

tAudioBackend_error_code AudioBackend_PlaySample(void* type_struct_sample, int channels, void* data, int size, int rate, int loop) {
    tFrank_sample* s = type_struct_sample;
    tVoice* vc;
    int v;

    if (s == NULL || data == NULL || size <= 0 || rate <= 0) {
        return eAB_error;
    }
    // its own voice again, else a free one
    v = Frank_VoiceOf(s);
    Frank_StopVoice(v);
    if (v < 0) {
        for (v = 0; v < MAX_VOICES && voices[v].active; v++) {
        }
        if (v == MAX_VOICES) {
            return eAB_error;
        }
    }
    s->voice = v;
    vc = &voices[v];
    vc->owner = s;
    s->rate = rate;
    if (s->new_rate <= 0) {
        s->new_rate = rate;
    }
    vc->data = data;
    vc->channels = channels == 2 ? 2 : 1;
    vc->frames = (uint32_t)size / vc->channels;
    vc->pos = 0;
    vc->loop = loop != 0;
    Frank_UpdateVoice(s);
    __asm volatile("dmb" ::: "memory");
    vc->active = 1;
    return eAB_success;
}

int AudioBackend_SoundIsPlaying(void* type_struct_sample) {
    tFrank_sample* s = type_struct_sample;

    return s != NULL && Frank_VoiceOf(s) >= 0;
}

tAudioBackend_error_code AudioBackend_StopSample(void* type_struct_sample) {
    tFrank_sample* s = type_struct_sample;

    if (s != NULL) {
        Frank_StopVoice(Frank_VoiceOf(s));
    }
    return eAB_success;
}

// unused: SetVolumeSeparate succeeds, so S3 does not fall back to these
tAudioBackend_error_code AudioBackend_SetVolume(void* type_struct_sample, int volume) {
    return eAB_error;
}

tAudioBackend_error_code AudioBackend_SetPan(void* type_struct_sample, int pan) {
    return eAB_error;
}

tAudioBackend_error_code AudioBackend_SetFrequency(void* type_struct_sample, int original_rate, int new_rate) {
    tFrank_sample* s = type_struct_sample;

    if (s == NULL) {
        return eAB_error;
    }
    s->new_rate = new_rate;
    Frank_UpdateVoice(s);
    return eAB_success;
}

// S3's volumes: 0..255 each side
tAudioBackend_error_code AudioBackend_SetVolumeSeparate(void* type_struct_sample, int left_volume, int right_volume) {
    tFrank_sample* s = type_struct_sample;

    if (s == NULL) {
        return eAB_error;
    }
    s->vol_l = left_volume < 0 ? 0 : left_volume > 255 ? 256 : left_volume;
    s->vol_r = right_volume < 0 ? 0 : right_volume > 255 ? 256 : right_volume;
    Frank_UpdateVoice(s);
    return eAB_success;
}

tAudioBackend_error_code AudioBackend_PlayCDA(int track) {
    if (cg_music_play(track)) return eAB_success;
    printf("music: track %d did not start\n", track);
    return eAB_error;
}

tAudioBackend_error_code AudioBackend_StopCDA(void) {
    cg_music_stop();
    return eAB_success;
}

int AudioBackend_CDAIsPlaying(void) {
    return cg_music_playing();
}

tAudioBackend_error_code AudioBackend_SetCDAVolume(int volume) {
    cg_music_set_volume(volume);
    return eAB_success;
}

// Used by smackw32
tAudioBackend_stream* AudioBackend_StreamOpen(int bitdepth, int channels, unsigned int sample_rate) {
    return NULL;
}

tAudioBackend_error_code AudioBackend_StreamWrite(tAudioBackend_stream* stream_handle, const unsigned char* data, unsigned long size) {
    return eAB_error;
}

tAudioBackend_error_code AudioBackend_StreamClose(tAudioBackend_stream* stream_handle) {
    return eAB_error;
}
