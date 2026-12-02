/*
 * frank-carma: the platform for the RP2350 (FRANK M2 board), in
 * place of SDL. The 8-bit frames of the virtualframebuffer device are
 * copied into the HDMI framebuffers (src/rp2350/cg_video.c, 320x200,
 * letterboxed on 640x480), the palette is latched at vsync, keys
 * and the mouse come from USB HID and the console (cg_input.c).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"
#include "harness/config.h"
#include "harness/hooks.h"
#include "harness/trace.h"
#include "hid_scancode_map.h"

#include "cg_platform.h"

static void (*gKeyHandler_func)(void);

// 32 bytes, 1 bit per key. Matches dos executable behavior
static br_uint_32 key_state[8];

static int render_width = 320, render_height = 200;
static int mouse_x, mouse_y, mouse_buttons;

static void Frank_Harness_SetScancode(int scancode, int down) {
    if (down) {
        key_state[scancode >> 5] |= (1u << (scancode & 0x1F));
    } else {
        key_state[scancode >> 5] &= ~(1u << (scancode & 0x1F));
    }
}

static void Frank_Harness_KeyEvent(int hid_usage, int down) {
    int scancode = hid_scancode_map[hid_usage & 0xff];

    if (scancode == 0) {
        return;
    }
    Frank_Harness_SetScancode(scancode, down);
    if (gKeyHandler_func != NULL) {
        gKeyHandler_func();
    }
}

static void Frank_Harness_ProcessWindowMessages(void) {
    int dx, dy;

    cg_input_poll();
    cg_input_mouse(&dx, &dy, &mouse_buttons);
    // HID counts are fine-grained: halve them for the 320x200 screen
    mouse_x += dx / 2;
    mouse_y += dy / 2;
    if (mouse_x < 0) {
        mouse_x = 0;
    } else if (mouse_x >= render_width) {
        mouse_x = render_width - 1;
    }
    if (mouse_y < 0) {
        mouse_y = 0;
    } else if (mouse_y >= render_height) {
        mouse_y = render_height - 1;
    }
}

static void Frank_Harness_SetKeyHandler(void (*handler_func)(void)) {
    gKeyHandler_func = handler_func;
}

static void Frank_Harness_GetKeyboardState(br_uint_32* buffer) {
    memcpy(buffer, key_state, sizeof(key_state));
}

static int Frank_Harness_GetMouseButtons(int* pButton1, int* pButton2) {
    *pButton1 = mouse_buttons & 1;
    *pButton2 = (mouse_buttons >> 1) & 1;
    return 0;
}

static int Frank_Harness_GetMousePosition(int* pX, int* pY) {
    *pX = mouse_x;
    *pY = mouse_y;
    return 0;
}

static int Frank_Harness_SetWindowPos(void* hWnd, int x, int y, int nWidth, int nHeight) {
    return 0;
}

static void Frank_Harness_DestroyWindow(void) {
}

static int Frank_Harness_ShowCursor(int show) {
    return 0;
}

static void Frank_Harness_Sleep(br_uint_32 dwMilliseconds) {
    cg_sleep_ms(dwMilliseconds);
}

static br_uint_32 Frank_Harness_GetTicks(void) {
    return cg_ticks_ms();
}

static int Frank_Harness_ShowErrorMessage(char* title, char* message) {
    fprintf(stderr, "%s: %s\n", title, message);
    cg_shell_error(title, "Press any key to restart");
    cg_con_printf("%s\n", message);
    return 0;
}

static void Frank_Harness_CreateWindow(const char* title, int width, int height, tHarness_window_type window_type) {
    render_width = width;
    render_height = height;
    mouse_x = width / 2;
    mouse_y = height / 2;
    if (width != CG_W || height != CG_GAME_H) {
        LOG_PANIC2("unsupported screen (320x200 only), width %d", width);
    }
}

// the rasteriser's queue (pentprim/frank_queue.c) and the game's state
// (common/graphics.c)
extern void FrankPrimPresent(const void* src);
extern void FrankPrimDrain(void);
extern int FrankGameRacing(void);

static void Frank_Harness_Swap(br_pixelmap* back_buffer) {
    static uint8_t* staging;
    const uint8_t* src;
    int y;

    Frank_Harness_ProcessWindowMessages();

    // core 1 copies the frame to the screen when the scanout is outside the
    // picture (cg_video.c), after what it still has to draw into it; the
    // game's next writes into the back buffer wait for that: at once out of
    // a race (the menus draw anywhere), at the start of the next frame in a
    // race (RenderAFrame), after the game logic
    src = (const uint8_t*)back_buffer->pixels;
    if (back_buffer->row_bytes != CG_W || back_buffer->width != CG_W || back_buffer->height < CG_H) {
        if (staging == NULL) {
            staging = malloc(CG_W * CG_H);
        }
        for (y = 0; y < CG_H && y < back_buffer->height; y++) {
            memcpy(staging + y * CG_W, (const uint8_t*)back_buffer->pixels + y * back_buffer->row_bytes, CG_W);
        }
        src = staging;
    }
    FrankPrimPresent(src);
    if (FrankGameRacing()) {
        extern void FrankPhase(int pNext);
        FrankPhase(3);
    }
    cg_video_frame();
    cg_frame_done();
    if (!FrankGameRacing() || src == staging) {
        FrankPrimDrain();
    }
}

static void Frank_Harness_PaletteChanged(br_colour entries[256]) {
    uint8_t rgb[768];
    int i;

    for (i = 0; i < 256; i++) {
        rgb[3 * i + 0] = BR_RED(entries[i]);
        rgb[3 * i + 1] = BR_GRN(entries[i]);
        rgb[3 * i + 2] = BR_BLU(entries[i]);
    }
    cg_video_set_palette(rgb, 3);
}

static void Frank_Harness_GetViewport(int* x, int* y, float* width_multipler, float* height_multiplier) {
    *x = 0;
    *y = 0;
    *width_multipler = 1.0f;
    *height_multiplier = 1.0f;
}

static int Frank_Harness_Platform_Init(tHarness_platform* platform) {
    platform->ProcessWindowMessages = Frank_Harness_ProcessWindowMessages;
    platform->Sleep = Frank_Harness_Sleep;
    platform->GetTicks = Frank_Harness_GetTicks;
    platform->ShowCursor = Frank_Harness_ShowCursor;
    platform->SetWindowPos = Frank_Harness_SetWindowPos;
    platform->DestroyWindow = Frank_Harness_DestroyWindow;
    platform->SetKeyHandler = Frank_Harness_SetKeyHandler;
    platform->GetKeyboardState = Frank_Harness_GetKeyboardState;
    platform->GetMousePosition = Frank_Harness_GetMousePosition;
    platform->GetMouseButtons = Frank_Harness_GetMouseButtons;
    platform->ShowErrorMessage = Frank_Harness_ShowErrorMessage;

    platform->CreateWindow_ = Frank_Harness_CreateWindow;
    platform->Swap = Frank_Harness_Swap;
    platform->PaletteChanged = Frank_Harness_PaletteChanged;
    platform->GL_GetProcAddress = NULL;
    platform->GetViewport = Frank_Harness_GetViewport;

    cg_input_set_key_callback(Frank_Harness_KeyEvent);
    return 0;
}

const tPlatform_bootstrap FRANK_bootstrap = {
    "frank",
    "FRANK RP2350 board: HDMI, USB HID",
    ePlatform_cap_software,
    Frank_Harness_Platform_Init,
};
