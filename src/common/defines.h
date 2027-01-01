/*
 * Geartowns - FM Towns Emulator
 * Copyright (C) 2026  Ignacio Sanchez

 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see http://www.gnu.org/licenses/
 *
 */

#ifndef DEFINES_H
#define DEFINES_H

#if !defined(EMULATOR_BUILD)
    #define EMULATOR_BUILD "undefined"
#endif

#define GT_VERSION EMULATOR_BUILD

#define GT_TITLE "Geartowns"
#define GT_TITLE_ASCII "" \
"   ____                 _                          \n" \
"  / ___| ___  __ _ _ __| |_ _____      ___ __  ___ \n" \
" | |  _ / _ \\/ _` | '__| __/ _ \\ \\ /\\ / / '_ \\/ __|\n" \
" | |_| |  __/ (_| | |  | || (_) \\ V  V /| | | \\__ \\\n" \
"  \\____|\\___|\\__,_|_|   \\__\\___/ \\_/\\_/ |_| |_|___/\n"


#if defined(DEBUG)
    #define GT_DEBUG 1
#endif

#define GT_MAX_GAMEPADS 2
#define GT_MAX_FLOPPY_DRIVES 2
#define GT_MAX_HARD_DISKS 7

// Port instructions end the CPU's batch, since port writes here don't report what they change
#define GT_IO_ENDS_BATCH

#define GT_MAX_PATH 4096

#define GT_FIRMWARE_SYSTEM_SIZE (256 * 1024)
#define GT_FIRMWARE_SYSTEM_BOOT_SIZE (32 * 1024)
#define GT_FIRMWARE_OS_SIZE (512 * 1024)
#define GT_FIRMWARE_FONT_SIZE (256 * 1024)
#define GT_FIRMWARE_DICTIONARY_SIZE (512 * 1024)
#define GT_FIRMWARE_FONT20_SIZE (512 * 1024)
#define GT_FIRMWARE_SERIAL_SIZE 32
#define GT_FIRMWARE_EXTENSION_SIZE (2 * 1024 * 1024)
#define GT_FIRMWARE_EXTENSION_MAP_SIZE (GT_FIRMWARE_EXTENSION_SIZE + 512 * 1024)
#define GT_MAIN_RAM_SIZE (2 * 1024 * 1024)
#define GT_CMOS_SIZE (8 * 1024)
#define GT_CMOS_FILE_MAGIC 0x4347
#define GT_CMOS_FILE_VERSION 1
#define GT_CMOS_FILE_HEADER_SIZE 4
#define GT_CMOS_FILE_SIZE (GT_CMOS_FILE_HEADER_SIZE + GT_CMOS_SIZE)

#define GT_FRAME_BUFFER_WIDTH 640
#define GT_FRAME_BUFFER_HEIGHT 480
#define GT_MAX_FRAME_BUFFER_WIDTH 1024
#define GT_MAX_FRAME_BUFFER_HEIGHT 768

#define GT_AUDIO_SAMPLE_RATE 44100
#define GT_AUDIO_BUFFER_SIZE 8192
#define GT_AUDIO_QUEUE_SIZE 1600

#define GT_MASTER_CLOCK_RATE 32000000
#define GT_MACHINE_CLOCK_RATE (GT_MASTER_CLOCK_RATE / 2)
#define GT_SOUND_CLOCK_RATE (GT_MASTER_CLOCK_RATE / 4)
#define GT_VIDEO_FRAME_RATE 60
#define GT_MACHINE_CLOCKS_PER_FRAME ((GT_MACHINE_CLOCK_RATE + GT_VIDEO_FRAME_RATE - 1) / GT_VIDEO_FRAME_RATE)
#define GT_NO_EVENT 0xFFFFFFFFFFFFFFFFULL
#define GT_MACHINE_AUTO -1
#define GT_MACHINE_WARNING_COUNT 12
#define GT_MACHINE_WARNING_SIZE 192

#define GT_I386_MAX_INSTRUCTION_LENGTH 15

#define GT_SAVESTATE_VERSION 43
#define GT_SAVESTATE_MIN_VERSION 24
#define GT_SAVESTATE_8254_VERSION 32
#define GT_SAVESTATE_LINES_VERSION 36
#define GT_SAVESTATE_TLB_VERSION 37
#define GT_SAVESTATE_TSC_VERSION 38
#define GT_SAVESTATE_MIDI_VERSION 39
#define GT_SAVESTATE_8253_HELD_VERSION 40
#define GT_SAVESTATE_AUDIO_CD_VERSION 41
#define GT_SAVESTATE_PREFETCH_VERSION 42
#define GT_SAVESTATE_SERIAL_VERSION 43
#define GT_SAVESTATE_MAGIC 0x47545354

#if !defined(NULL)
    #define NULL 0
#endif

#define SafeDelete(pointer) if(pointer != NULL) {delete pointer; pointer = NULL;}
#define SafeDeleteArray(pointer) if(pointer != NULL) {delete [] pointer; pointer = NULL;}

#define InitPointer(pointer) ((pointer) = NULL)
#define IsValidPointer(pointer) ((pointer) != NULL)

#define UNUSED(expr) (void)(expr)

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(value, min, max) MIN(MAX(value, min), max)

#if defined(MSB_FIRST) || defined(__BIG_ENDIAN__) || (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
    #define GT_BIG_ENDIAN
#else
    #define GT_LITTLE_ENDIAN
#endif

#if defined(__GNUC__) || defined(__clang__)
    #define INLINE inline __attribute__((always_inline))
    #define NO_INLINE __attribute__((noinline))
#elif defined(_MSC_VER)
    #define INLINE __forceinline
    #define NO_INLINE __declspec(noinline)
#else
    #define INLINE inline
    #define NO_INLINE
#endif

#if !defined(GT_DEBUG)
    #if defined(__GNUC__) || defined(__clang__)
        #if !defined(__OPTIMIZE__) && !defined(__OPTIMIZE_SIZE__)
            #warning "Compiling without optimizations."
            #define GT_NO_OPTIMIZATIONS
        #endif
    #elif defined(_MSC_VER)
        #if !defined(NDEBUG)
            #pragma message("Compiling without optimizations.")
            #define GT_NO_OPTIMIZATIONS
        #endif
    #endif
#endif

#if defined(__GNUC__) || defined(__clang__)
    #define likely(x)   __builtin_expect(!!(x), 1)
    #define unlikely(x) __builtin_expect(!!(x), 0)
#else
    #define likely(x)   (x)
    #define unlikely(x) (x)
#endif

#if defined(__has_cpp_attribute)
  #if __has_cpp_attribute(fallthrough)
    #define FALLTHROUGH [[fallthrough]]
  #elif __has_cpp_attribute(clang::fallthrough)
    #define FALLTHROUGH [[clang::fallthrough]]
  #elif __has_cpp_attribute(gnu::fallthrough)
    #define FALLTHROUGH [[gnu::fallthrough]]
  #endif
#endif

// MSVC older toolsets
#ifndef FALLTHROUGH
  #if defined(_MSC_VER) && !defined(__clang__)
    #include <sal.h>
    #ifdef __fallthrough
      #define FALLTHROUGH __fallthrough
    #else
      #define FALLTHROUGH ((void)0) /* fall through */
    #endif
  #else
    // Safe no-op for compilers without a recognized attribute
    #define FALLTHROUGH ((void)0) /* fall through */
  #endif
#endif

#endif /* DEFINES_H */
