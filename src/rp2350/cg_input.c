/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Input: the USB HID keyboard, mouse and gamepads, PS/2 and NES pads where
 * the board has them (frank-sdk's frank_input) and keys sent on the console (any
 * build: "~C key 28 1~" holds Enter, "~C tap 28~" taps it), polled on the
 * game core. Keys go to the harness (platforms/frank.c) as HID usages.
 *
 * A gamepad drives with the game's keypad keys (the default key map): the
 * d-pad's left and right steer, south (Xbox A) accelerates, west brakes;
 * the d-pad's up and down are the arrows (the menus, the camera). See
 * pad_map.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cg_platform.h"
#include "pico/stdlib.h"
#include "frank/input.h"

static cg_key_cb_t key_cb;
static int mouse_dx, mouse_dy, mouse_buttons;
static int any_key;

void cg_input_set_key_callback(cg_key_cb_t cb) {
    key_cb = cb;
}

static void send_key(int hid, int down) {
#ifdef CG_KEYLOG
    printf("key %02x %s\n", hid, down ? "down" : "up");
#endif
    if (down) any_key = 1;
    if (key_cb) key_cb(hid, down);
}

/* ---- keys from the console: taps are released a few polls later ---- */

#define MAX_TAPS 8
static struct {
    uint8_t hid;
    uint8_t polls;
} taps[MAX_TAPS];

static void tap_key(int hid, int polls) {
    for (int i = 0; i < MAX_TAPS; i++)
        if (!taps[i].polls) {
            taps[i].hid = (uint8_t)hid;
            taps[i].polls = (uint8_t)(polls > 0 ? polls : 3);
            send_key(hid, 1);
            return;
        }
}

static void taps_poll(void) {
    for (int i = 0; i < MAX_TAPS; i++)
        if (taps[i].polls && !--taps[i].polls) send_key(taps[i].hid, 0);
}

/* "key HID 0|1", "tap HID [polls]" (hex usages); others: cg_port.c */
int cg_input_command(const char *line) {
    unsigned hid, arg;
    int n;
    if (sscanf(line, "key %x %u", &hid, &arg) == 2) {
        send_key((int)hid & 0xff, arg != 0);
        return 1;
    }
    if ((n = sscanf(line, "tap %x %u", &hid, &arg)) >= 1) {
        tap_key((int)hid & 0xff, n == 2 ? (int)arg : 0);
        return 1;
    }
    return 0;
}

/* ---- gamepads: buttons to keys ---- */

static const struct {
    uint32_t bit;
    uint8_t hid;
} pad_map[] = {
    {FRANK_PAD_UP, 0x52},     /* up arrow: the menus, the camera */
    {FRANK_PAD_DOWN, 0x51},   /* down arrow: the menus, the camera */
    {FRANK_PAD_LEFT, 0x5C},   /* keypad 4: steer left */
    {FRANK_PAD_RIGHT, 0x5E},  /* keypad 6: steer right */
    {FRANK_PAD_SOUTH, 0x60},  /* A / cross: keypad 8, accelerate */
    {FRANK_PAD_WEST, 0x5A},   /* X / square: keypad 2, brake, reverse */
    {FRANK_PAD_EAST, 0x2C},   /* B / circle: space, the handbrake */
    {FRANK_PAD_NORTH, 0x2A},  /* Y / triangle: Backspace, repair */
    {FRANK_PAD_L1, 0x06},     /* C: the cockpit view */
    {FRANK_PAD_R1, 0x49},     /* Insert: recover the car */
    {FRANK_PAD_START, 0x28},  /* Enter */
    {FRANK_PAD_SELECT, 0x29}, /* Escape */
};

static uint32_t pad_held;

static void pad_poll(void) {
    uint32_t b = frank_input_pad(0);
    uint32_t changed = b ^ pad_held;
    if (!changed) return;
    for (unsigned i = 0; i < sizeof(pad_map) / sizeof(pad_map[0]); i++)
        if (changed & pad_map[i].bit) send_key(pad_map[i].hid, (b & pad_map[i].bit) != 0);
    pad_held = b;
}

/* From the waits for core 1, every 2 ms: a mouse's reports come one for each
 * request, and one is requested when the last was taken. Taken once a frame,
 * each was a frame old, and the pointer trailed the hand. */
static uint32_t usb_last;
void cg_wait_poll(void) {
    const uint32_t now = time_us_32();
    if (now - usb_last < 2000) return;
    usb_last = now;
    platform_usb_poll();
}

void cg_input_poll(void) {
    platform_usb_poll();
    usb_last = time_us_32();
    cg_console_poll();
    taps_poll();

    frank_key_t ev;
    while (frank_input_key(&ev)) send_key(ev.key, ev.down);

    int dx, dy, wheel;
    uint8_t buttons;
    if (frank_input_mouse(&dx, &dy, &wheel, &buttons)) {
        mouse_dx += dx;
        mouse_dy -= dy; /* frank-sdk: up is +, the screen: down */
        if (buttons & ~mouse_buttons & 7) any_key = 1;
        mouse_buttons = buttons & 7;
    }
    pad_poll();
}

/* movement since the last call, buttons held (bit 0 left, 1 right) */
void cg_input_mouse(int *dx, int *dy, int *buttons) {
    /* the engine halves them: an odd count waits for the next, or a slow hand
     * moved nothing */
    *dx = mouse_dx / 2 * 2;
    *dy = mouse_dy / 2 * 2;
    *buttons = mouse_buttons;
    mouse_dx -= *dx;
    mouse_dy -= *dy;
}

/* a key or button went down since the last call */
int cg_input_any_key(void) {
    int k = any_key;
    any_key = 0;
    return k;
}
