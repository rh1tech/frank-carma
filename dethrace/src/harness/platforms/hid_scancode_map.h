/*
 * frank-carma - USB HID keyboard usages to the PC scancodes the game
 * reads (generated from sdl2_scancode_map.h: SDL's scancodes are the HID
 * usages). drivers/usbhid reports the modifiers as 0xE0 Ctrl, 0xE1 Shift and
 * 0xE2 Alt, left and right merged: those are the left keys here.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef HID_SCANCODE_MAP_H
#define HID_SCANCODE_MAP_H

#include "dethrace_scancodes.h"

static const unsigned char hid_scancode_map[256] = {
    [0x29] = SCANCODE_ESCAPE, /* ESCAPE */
    [0x1E] = SCANCODE_1, /* 1 */
    [0x1F] = SCANCODE_2, /* 2 */
    [0x20] = SCANCODE_3, /* 3 */
    [0x21] = SCANCODE_4, /* 4 */
    [0x22] = SCANCODE_5, /* 5 */
    [0x23] = SCANCODE_6, /* 6 */
    [0x24] = SCANCODE_7, /* 7 */
    [0x25] = SCANCODE_8, /* 8 */
    [0x26] = SCANCODE_9, /* 9 */
    [0x27] = SCANCODE_0, /* 0 */
    [0x2D] = SCANCODE_MINUS, /* MINUS */
    [0x2E] = SCANCODE_EQUALS, /* EQUALS */
    [0x2A] = SCANCODE_BACK, /* BACKSPACE */
    [0x2B] = SCANCODE_TAB, /* TAB */
    [0x14] = SCANCODE_Q, /* Q */
    [0x1A] = SCANCODE_W, /* W */
    [0x08] = SCANCODE_E, /* E */
    [0x15] = SCANCODE_R, /* R */
    [0x17] = SCANCODE_T, /* T */
    [0x1C] = SCANCODE_Y, /* Y */
    [0x18] = SCANCODE_U, /* U */
    [0x0C] = SCANCODE_I, /* I */
    [0x12] = SCANCODE_O, /* O */
    [0x13] = SCANCODE_P, /* P */
    [0x2F] = SCANCODE_LBRACKET, /* LEFTBRACKET */
    [0x30] = SCANCODE_RBRACKET, /* RIGHTBRACKET */
    [0x28] = SCANCODE_RETURN, /* RETURN */
    [0x04] = SCANCODE_A, /* A */
    [0x16] = SCANCODE_S, /* S */
    [0x07] = SCANCODE_D, /* D */
    [0x09] = SCANCODE_F, /* F */
    [0x0A] = SCANCODE_G, /* G */
    [0x0B] = SCANCODE_H, /* H */
    [0x0D] = SCANCODE_J, /* J */
    [0x0E] = SCANCODE_K, /* K */
    [0x0F] = SCANCODE_L, /* L */
    [0x33] = SCANCODE_SEMICOLON, /* SEMICOLON */
    [0x34] = SCANCODE_APOSTROPHE, /* APOSTROPHE */
    [0x35] = SCANCODE_GRAVE, /* GRAVE */
    [0x31] = SCANCODE_BACKSLASH, /* BACKSLASH */
    [0x1D] = SCANCODE_Z, /* Z */
    [0x1B] = SCANCODE_X, /* X */
    [0x06] = SCANCODE_C, /* C */
    [0x19] = SCANCODE_V, /* V */
    [0x05] = SCANCODE_B, /* B */
    [0x11] = SCANCODE_N, /* N */
    [0x10] = SCANCODE_M, /* M */
    [0x36] = SCANCODE_COMMA, /* COMMA */
    [0x37] = SCANCODE_PERIOD, /* PERIOD */
    [0x38] = SCANCODE_SLASH, /* SLASH */
    [0x55] = SCANCODE_MULTIPLY, /* KP_MULTIPLY */
    [0x2C] = SCANCODE_SPACE, /* SPACE */
    [0x39] = SCANCODE_CAPITAL, /* CAPSLOCK */
    [0x3A] = SCANCODE_F1, /* F1 */
    [0x3B] = SCANCODE_F2, /* F2 */
    [0x3C] = SCANCODE_F3, /* F3 */
    [0x3D] = SCANCODE_F4, /* F4 */
    [0x3E] = SCANCODE_F5, /* F5 */
    [0x3F] = SCANCODE_F6, /* F6 */
    [0x40] = SCANCODE_F7, /* F7 */
    [0x41] = SCANCODE_F8, /* F8 */
    [0x42] = SCANCODE_F9, /* F9 */
    [0x43] = SCANCODE_F10, /* F10 */
    [0x53] = SCANCODE_NUMLOCK, /* NUMLOCKCLEAR */
    [0x47] = SCANCODE_SCROLL, /* SCROLLLOCK */
    [0x5F] = SCANCODE_NUMPAD7, /* KP_7 */
    [0x60] = SCANCODE_NUMPAD8, /* KP_8 */
    [0x61] = SCANCODE_NUMPAD9, /* KP_9 */
    [0x56] = SCANCODE_SUBTRACT, /* KP_MINUS */
    [0x5C] = SCANCODE_NUMPAD4, /* KP_4 */
    [0x5D] = SCANCODE_NUMPAD5, /* KP_5 */
    [0x5E] = SCANCODE_NUMPAD6, /* KP_6 */
    [0x57] = SCANCODE_ADD, /* KP_PLUS */
    [0x59] = SCANCODE_NUMPAD1, /* KP_1 */
    [0x5A] = SCANCODE_NUMPAD2, /* KP_2 */
    [0x5B] = SCANCODE_NUMPAD3, /* KP_3 */
    [0x62] = SCANCODE_NUMPAD0, /* KP_0 */
    [0x63] = SCANCODE_DECIMAL, /* KP_PERIOD */
    [0x64] = SCANCODE_OEM_102, /* NONUSBACKSLASH */
    [0x44] = SCANCODE_F11, /* F11 */
    [0x45] = SCANCODE_F12, /* F12 */
    [0x58] = SCANCODE_NUMPADENTER, /* KP_ENTER */
    [0x54] = SCANCODE_DIVIDE, /* KP_DIVIDE */
    [0x48] = SCANCODE_PAUSE, /* PAUSE */
    [0x4A] = SCANCODE_HOME, /* HOME */
    [0x52] = SCANCODE_UP, /* UP */
    [0x4B] = SCANCODE_PGUP, /* PAGEUP */
    [0x50] = SCANCODE_LEFT, /* LEFT */
    [0x4F] = SCANCODE_RIGHT, /* RIGHT */
    [0x4D] = SCANCODE_END, /* END */
    [0x51] = SCANCODE_DOWN, /* DOWN */
    [0x4E] = SCANCODE_PGDN, /* PAGEDOWN */
    [0x49] = SCANCODE_INSERT, /* INSERT */
    [0x4C] = SCANCODE_DELETE, /* DELETE */
    [0xE0] = SCANCODE_LCONTROL,
    [0xE1] = SCANCODE_LSHIFT,
    [0xE2] = SCANCODE_LALT,
};

#endif
