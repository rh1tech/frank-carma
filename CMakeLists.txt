#
# frank-carma — Carmageddon for RP2350, on frank-sdk
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
#
# Licensed under the GNU General Public License v3.0 or later.
# The game is dethrace (dethrace/, GPL-3.0), with BRender 1.3.2 (MIT).
#
# ./build.sh [BOARD] [cmake options]
#
# The boards and outputs are frank-shadowwarrior's: every frank-sdk board
# with a picture and 8 MB of PSRAM (M1 M2 PB NA NB FZ FN Z0 OP TW AF OL; TW is
# unstable in frank-sdk, -DFRANK_ALLOW_UNSTABLE=ON to build it), HDMI
# on each, VGA on M1, M2, PB and OP (-DFRANK_VIDEO_OUT=vga; -DFRANK_VGA_BACKEND=
# hstx|pio), composite on M2 (-DFRANK_VIDEO_OUT=composite); 504 MHz (TW:
# 378), or not overclocked (-DCG_OVERCLOCK=OFF: 378, or 252 where the output
# wants it). The board code (clocks, PSRAM, the console, recovery, video,
# sound, the microSD, USB) is frank-sdk's (the frank-sdk submodule).
#
cmake_minimum_required(VERSION 3.19)

set(CG_BOARDS M1 M2 PB NA NB FZ FN Z0 OP TW AF OL)
set(FRANK_BOARD "M2" CACHE STRING "Board: ${CG_BOARDS}")
string(TOUPPER "${FRANK_BOARD}" FRANK_BOARD)
if(NOT FRANK_BOARD IN_LIST CG_BOARDS)
    message(FATAL_ERROR "frank-carma: FRANK_BOARD must be one of ${CG_BOARDS}")
endif()

# The USB ports (frank-shadowwarrior's). Where the native port is the only
# USB host (M1, M2, PB, OP, NA, NB, TW, OL) it stays the keyboard/mouse/gamepad
# host: no console on M1/M2/PB/OP (their UART0 pins are the PS/2 mouse's), the
# UART on NA/NB (GPIO46, transmit only), TW (UART1, its CH340C) and OL. A
# bench build takes -DFRANK_CONSOLE=usb (no USB input; build.sh dev). FN, FZ
# and AF have a device-only native port: the host is PIO-USB.
# frank-carma: the SRAM is the renderer's, so the release builds carry
# no USB device console beside a USB host: Z0's native port is its host (as
# the M2's), FZ, FN and AF keep PIO-USB with no console.
if(NOT DEFINED FRANK_CONSOLE)
    if(FRANK_BOARD MATCHES "^(M1|M2|PB|OP|Z0|FZ|FN|AF)$")
        set(FRANK_CONSOLE none CACHE STRING "Console: usb, uart or none")
    elseif(FRANK_BOARD MATCHES "^(NA|NB|TW|OL)$")
        set(FRANK_CONSOLE uart CACHE STRING "Console: usb, uart or none")
    endif()
endif()
if(NOT DEFINED FRANK_USB_HOST AND FRANK_BOARD MATCHES "^(M1|M2|PB|OP|NA|NB|TW|OL|Z0)$")
    if(FRANK_CONSOLE STREQUAL "usb")
        set(FRANK_USB_HOST none CACHE STRING "USB host: native, pio or none")
    elseif(FRANK_BOARD STREQUAL "Z0")
        # both its USB-C sockets: the native one and the one marked PIO-USB
        set(FRANK_USB_HOST both CACHE STRING "USB host: native, pio, both or none")
    else()
        set(FRANK_USB_HOST native CACHE STRING "USB host: native, pio or none")
    endif()
endif()
# The microSD on SDIO boards (the Next, the Fruit Jam): SPI on its SDIO pins,
# as frank-test runs them; the SDIO driver's SRAM is the game's
if(FRANK_BOARD MATCHES "^(NA|NB|AF)$")
    set(FRANK_SD_SPI_ONLY ON CACHE BOOL "An SDIO board's microSD over SPI only" FORCE)
endif()

if(NOT FRANK_SDK)
    set(FRANK_SDK ${CMAKE_CURRENT_LIST_DIR}/frank-sdk)
endif()
include(${FRANK_SDK}/cmake/board.cmake)

# The video output (frank-sdk FRANK_VIDEO_OUT): HDMI everywhere, VGA on M1, M2
# PB and OP, composite on M2.
set(FRANK_VIDEO_OUT "hdmi" CACHE STRING "Video output: hdmi, vga or composite")
if(FRANK_VIDEO_OUT STREQUAL "vga" AND NOT FRANK_BOARD MATCHES "^(M1|M2|PB|OP)$")
    message(FATAL_ERROR "frank-carma: VGA is on M1, M2, PB and OP")
endif()
if(FRANK_VIDEO_OUT STREQUAL "composite" AND NOT FRANK_BOARD STREQUAL "M2")
    message(FATAL_ERROR "frank-carma: composite is on M2")
endif()

# Clocks (frank-shadowwarrior's). Overclocked: 504 MHz, or the board's highest
# (TW: 378). Not: 378, or 252 where that is all the output takes (PIO HDMI
# divides clk_sys by a whole number of 252 MHz: M1, Z0; TW's 378 is already
# its top). Every 640x480 output needs clk_sys a multiple of 126 MHz. The
# PSRAM and flash take the board file's tuned values at its own clock.
option(CG_OVERCLOCK "Overclocked (504 MHz) instead of 378 MHz" ON)
set(_pio_hdmi OFF)
if(FRANK_VIDEO_OUT STREQUAL "hdmi" AND (FRANK_BOARD_VIDEO_BACKEND STREQUAL "pio" OR FRANK_HDMI_BACKEND STREQUAL "pio"
        OR FRANK_HDMI_BACKEND STREQUAL "murm"))
    set(_pio_hdmi ON)
endif()
if(FRANK_VIDEO_OUT STREQUAL "composite" AND NOT CG_OVERCLOCK)
    message(STATUS "frank-carma: composite runs at 504 MHz only: overclocked")   # frank-sdk gotchas/composite-504-only
    set(CG_OVERCLOCK ON)
endif()
if(CG_OVERCLOCK)
    if(FRANK_BOARD STREQUAL "TW")
        set(CG_CPU_MHZ 378)
    else()
        set(CG_CPU_MHZ 504)
    endif()
elseif(FRANK_BOARD STREQUAL "TW" OR _pio_hdmi)
    set(CG_CPU_MHZ 252)
else()
    set(CG_CPU_MHZ 378)
endif()
# CG_MHZ: this clock (252, 378 or 504) instead of the choice above (a
# release's extra variants: Z0's and TW's DVI at 378 and 252 too)
set(CG_MHZ "" CACHE STRING "clk_sys in MHz (252, 378, 504) instead of CG_OVERCLOCK's")
if(CG_MHZ)
    set(CG_CPU_MHZ ${CG_MHZ})
endif()
if(CG_CPU_MHZ GREATER_EQUAL 504)
    set(CG_VREG VREG_VOLTAGE_1_65)
elseif(CG_CPU_MHZ GREATER_EQUAL 378)
    set(CG_VREG VREG_VOLTAGE_1_50)
else()
    set(CG_VREG VREG_VOLTAGE_1_10)
endif()
# the image's name: <board>_frank-carma_<output>_<MHz>.uf2 (vgapio: VGA on PIO;
# dvi: frank-sdk's murm, plain DVI over PIO)
set(CG_OUT_NAME ${FRANK_VIDEO_OUT})
if(FRANK_VIDEO_OUT STREQUAL "vga" AND FRANK_VGA_BACKEND STREQUAL "pio")
    set(CG_OUT_NAME vgapio)
endif()
if(FRANK_VIDEO_OUT STREQUAL "hdmi" AND FRANK_HDMI_BACKEND STREQUAL "murm")
    set(CG_OUT_NAME dvi)
endif()
set(CG_IMAGE frank-carma_${CG_OUT_NAME}_${CG_CPU_MHZ})
message(STATUS "frank-carma: ${FRANK_BOARD}, ${FRANK_VIDEO_OUT}, ${CG_CPU_MHZ} MHz, console ${FRANK_CONSOLE}")

# The action replay buffer (15 MB on a PC): its history in bytes
set(CG_REPLAY_BYTES "1048576" CACHE STRING "Action replay buffer in bytes (0: no replay)")

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)

project(frank-carma C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# version.txt holds "MAJOR MINOR" (release.sh writes it): "1 1" is 1.01. A
# change to it configures every build directory again.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/version.txt)
file(READ "${CMAKE_CURRENT_LIST_DIR}/version.txt" CG_VERSION_RAW)
string(STRIP "${CG_VERSION_RAW}" CG_VERSION_RAW)
string(REGEX REPLACE "[ \t]+" ";" CG_VERSION_PARTS "${CG_VERSION_RAW}")
list(GET CG_VERSION_PARTS 0 CG_VERSION_MAJOR)
list(GET CG_VERSION_PARTS 1 CG_VERSION_MINOR)
math(EXPR CG_VERSION_MINOR "${CG_VERSION_MINOR}")
if(CG_VERSION_MINOR LESS 10)
    set(CG_VERSION "${CG_VERSION_MAJOR}.0${CG_VERSION_MINOR}")
else()
    set(CG_VERSION "${CG_VERSION_MAJOR}.${CG_VERSION_MINOR}")
endif()
message(STATUS "frank-carma ${CG_VERSION} for ${FRANK_BOARD} (${FRANK_BOARD_NAME})")

pico_sdk_init()

add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

# The USB console's file and screenshot transfers (src/rp2350/cdc_xfer.c,
# tools/console.py) are the SDK's stdio_usb's: a USB console beside a USB
# host (PIO-USB) is frank-sdk's own CDC, without them.
set(CG_CDC_XFER OFF)
if(FRANK_CONSOLE STREQUAL "usb" AND FRANK_USB_HOST STREQUAL "none")
    set(CG_CDC_XFER ON)
endif()

set(CG_DEFINES
    FRANK_CPU_MHZ=${CG_CPU_MHZ}
    FRANK_VREG=${CG_VREG}
    CG_VERSION="${CG_VERSION}"
    CG_BOARD_ID="${FRANK_BOARD}"
    CG_BOARD_NAME="${FRANK_BOARD_NAME}"
    $<$<BOOL:${CG_CDC_XFER}>:CG_USB_CONSOLE=1>
)

# ---------------------------------------------------------------------
# The game: dethrace (DETHRACE, S3, harness) on BRender 1.3.2 (software
# renderer), each upstream target compiled as upstream does
# (cmake/dethrace_sources.cmake, tools/gen_dethrace_cmake.py).
# ---------------------------------------------------------------------
# dethrace/: the submodule third_party/dethrace with patches/dethrace.patch
execute_process(COMMAND ${CMAKE_CURRENT_LIST_DIR}/tools/engine.py apply RESULT_VARIABLE _r)
if(_r)
    message(FATAL_ERROR "frank-carma: dethrace/ could not be made (tools/engine.py)")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS patches/dethrace.patch)
set(DT_DIR ${CMAKE_CURRENT_LIST_DIR}/dethrace)
include(cmake/dethrace_sources.cmake)

# BRender's default hooks: upstream's static library lets the game's
# (src/DETHRACE/main.c) take their place; here everything is linked
list(REMOVE_ITEM DT_FW_SOURCES ${DT_DIR}/lib/BRender-v1.3.2/core/fw/brbhook.c)

# the rasteriser on core 1
list(APPEND DT_PENTPRIM_SOURCES ${DT_DIR}/lib/BRender-v1.3.2/drivers/pentprim/frank_queue.c)

# include directories upstream gets through target_link_libraries
list(APPEND DT_SMACKW32_INCS ${DT_DIR}/lib/libsmacker)

# the network (BSD sockets): src/rp2350/frank_net.c stubs it out (game code:
# it is built with the game's headers)
list(REMOVE_ITEM DT_DETHRACE_SOURCES ${DT_DIR}/src/DETHRACE/pc-all/allnet.c)
list(APPEND DT_DETHRACE_SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/rp2350/frank_net.c)

# the harness: its core, with the frank platform, OS and audio backends
set(DT_HARNESS_SOURCES
    ${DT_DIR}/src/harness/harness_trace.c
    ${DT_DIR}/src/harness/harness.c
    ${DT_DIR}/src/harness/platforms/frank.c
    ${DT_DIR}/src/harness/os/frank.c
    ${DT_DIR}/src/harness/audio/frank.c
)
set(DT_HARNESS_DEFS ${DT_S3_DEFS} DETHRACE_PLATFORM_FRANK)
set(DT_HARNESS_INCS
    ${DT_DIR}/src/harness
    ${DT_DIR}/src/harness/include
    ${DT_DIR}
    ${DT_DIR}/lib/inih
    ${DT_S3_INCS}
    ${CMAKE_CURRENT_BINARY_DIR}/harness
)
set(DETHRACE_VERSION "frank-${CG_VERSION}")
configure_file(${DT_DIR}/src/harness/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/harness/version.h @ONLY)
list(APPEND DT_TARGETS HARNESS)

# 1997 C: no warnings. The game expects signed chars (ARM's are unsigned).
# -fsingle-precision-constant: the FPU is single precision only.
set(DT_COMMON_OPTIONS -w -fpermissive -ffunction-sections -fsigned-char -fno-strict-aliasing -fsingle-precision-constant -O2)

set(DT_FLASH_OPT "" CACHE STRING "Optimisation of the game code run from flash")
set(DT_RASTER_OPT "" CACHE STRING "Optimisation of the rasteriser (pentprim, in SRAM)")
set(DT_OBJECTS)
foreach(t ${DT_TARGETS})
    string(TOLOWER ${t} lt)
    add_library(dt_${lt} OBJECT ${DT_${t}_SOURCES})
    target_compile_definitions(dt_${lt} PRIVATE ${DT_${t}_DEFS} FRANK_CARMA=1 ${CG_DEFINES}
        CG_REPLAY_BYTES=${CG_REPLAY_BYTES})
    # the frank backends see src/rp2350 (cg_platform.h), no SDK headers
    target_include_directories(dt_${lt} PRIVATE ${DT_${t}_INCS} src/rp2350 src/rp2350/compat)
    target_compile_options(dt_${lt} PRIVATE ${DT_COMMON_OPTIONS})
    # code run from flash: small, for the 16 KB XIP cache; pentprim runs
    # from SRAM (memmap_carma.ld), fast
    if(NOT t STREQUAL "PENTPRIM")
        target_compile_options(dt_${lt} PRIVATE ${DT_FLASH_OPT})
    else()
        target_compile_options(dt_${lt} PRIVATE ${DT_RASTER_OPT})
    endif()
    list(APPEND DT_OBJECTS $<TARGET_OBJECTS:dt_${lt}>)
endforeach()
# dethrace's main() is called from ours
set_source_files_properties(${DT_DIR}/src/DETHRACE/main.c TARGET_DIRECTORY dt_dethrace
    PROPERTIES COMPILE_DEFINITIONS "main=dethrace_main")

add_executable(frank-carma
    src/common/font6x8.c
    src/rp2350/main.c
    src/rp2350/platform.c
    src/rp2350/cg_port.c
    src/rp2350/cg_video.c
    src/rp2350/cg_shell.c
    src/rp2350/cg_sound.c
    src/rp2350/cg_music.c
    src/rp2350/cg_input.c
    src/rp2350/cg_fs.c
    src/rp2350/cg_prof.c
    src/rp2350/cg_fastmath.c
    ${DT_OBJECTS}
)
if(CG_CDC_XFER)
    # files and screenshots over the USB CDC console (tools/console.py)
    target_sources(frank-carma PRIVATE src/rp2350/cdc_xfer.c)
    target_include_directories(frank-carma PRIVATE $<TARGET_PROPERTY:pico_stdio_usb,INTERFACE_INCLUDE_DIRECTORIES>)
endif()
# IRQ code must stay in SRAM: stop GCC from turning copy loops into calls
# to newlib's memcpy/memset.
set_source_files_properties(src/rp2350/cg_video.c src/rp2350/cg_shell.c src/rp2350/cg_sound.c
    PROPERTIES COMPILE_OPTIONS "-fno-tree-loop-distribute-patterns")
# not the game's include directories: its graphics.h and others would shadow
# frank-sdk's (the composite output's graphics.h)
target_include_directories(frank-carma PRIVATE src/common src/rp2350 src/rp2350/compat
    ${DT_DIR}/src/harness/include ${DT_DIR}/lib/BRender-v1.3.2/drivers/pentprim)
target_compile_definitions(frank-carma PRIVATE ${DT_DETHRACE_DEFS} ${CG_DEFINES} FRANK_CARMA=1
    PICO_MALLOC_PANIC=0    # the game's allocations report a failure, they do not panic
    FRANK_SRAM_SMALL=0     # every malloc in PSRAM: the SRAM is the renderer's (frank_sram_malloc for SRAM)
    PICO_HEAP_SIZE=0       # no 2 KB .heap in SRAM: the heap is frank-sdk's
    FRANK_CORE1_STACK=2048 # core 1: the video interrupt, the rasteriser, the sound mix: 692 bytes used at most (a race, "~C core1~")
    FRANK_CONSOLE_LINE=256
    # the microSD over SPI: clk_peri 126 MHz / 4 = 31.5 MHz (frank-sdk's default,
    # 30, gives 21 MHz; the game streams its tracks and sounds from the card)
    SDCARD_CLK_FAST_MHZ=42
    # SRAM for the renderer's hot code: no 640x480 line buffers (the game is
    # 320x200), psx_video's widest line 640, the sound ring 1024 frames (23 ms
    # at 44.1 kHz; core 1 tops it up every 2 ms)
    FRANK_VIDEO_NO_HIRES=1
    PSXV_MAX_W=640
    FRANK_AUDIO_RING=1024
    # PIO-USB's endpoints: a keyboard, a mouse and a pad, behind a hub, need
    # about a dozen (its 32 take 6 KB of SRAM the renderer needs: FZ, AF)
    $<$<STREQUAL:${FRANK_USB_HOST},pio>:PIO_USB_EP_POOL_CNT=12>
    # the sound's default output: HDMI with an HDMI picture, else the board's DAC
    $<$<STREQUAL:${FRANK_VIDEO_OUT},hdmi>:CG_AUDIO_DEFAULT_HDMI=1>)
target_compile_options(frank-carma PRIVATE -fsigned-char)
target_link_libraries(frank-carma
    pico_stdlib pico_multicore pico_sync hardware_dma hardware_xip_cache hardware_flash
    frank_video frank_audio frank_storage frank_input)
frank_firmware(frank-carma NAME ${CG_IMAGE})
# the game's memory map (memmap_carma.ld: frank-sdk's symbols, the game's data
# in PSRAM, the rasteriser and the hottest functions in SRAM)
pico_set_linker_script(frank-carma ${CMAKE_CURRENT_SOURCE_DIR}/memmap_carma.ld)
set_property(TARGET frank-carma APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/memmap_carma.ld)
target_link_options(frank-carma PRIVATE
    -Wl,--no-enum-size-warning
    -Wl,--wrap=__aeabi_f2d
)
# the hottest game functions to SRAM (tools/hot_link.sh, tools/hot_funcs.txt);
# the next hottest too (tools/hot_funcs_extra.txt, 8 KB) where the SRAM has the
# room: not FZ, AF (their codec) nor FN (PIO-USB), nor composite (its buffers)
set(_hot_extra ON)
if(FRANK_BOARD MATCHES "^(FZ|AF|FN)$" OR FRANK_VIDEO_OUT STREQUAL "composite")
    set(_hot_extra OFF)
endif()
option(CG_HOT_EXTRA "The next hottest functions in SRAM too (tools/hot_funcs_extra.txt)" ${_hot_extra})
if(CG_HOT_EXTRA)
    set_property(TARGET frank-carma PROPERTY RULE_LAUNCH_LINK "${CMAKE_CURRENT_SOURCE_DIR}/tools/hot_link.sh --extra")
else()
    set_property(TARGET frank-carma PROPERTY RULE_LAUNCH_LINK ${CMAKE_CURRENT_SOURCE_DIR}/tools/hot_link.sh)
endif()
set_property(TARGET frank-carma APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/hot_funcs.txt
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/hot_funcs_extra.txt)
