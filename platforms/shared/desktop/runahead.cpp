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

#include <SDL3/SDL.h>
#include "emu.h"
#include "config.h"
#include "geartowns.h"
#include "drive/floppy_disk.h"
#include "rewind.h"
#include "system/scheduler.h"
#include "system/serial_port.h"
#include "gui_notifications.h"

#define RUNAHEAD_IMPORT
#include "runahead.h"

static const double k_runahead_max_load = 0.85;
static const double k_runahead_room_load = 0.78;
static const double k_runahead_max_sample = 2.0;
static const int k_runahead_lower_frames = 30;
static const int k_runahead_raise_frames = 120;
static const int k_runahead_max_raise_frames = 1920;
static const int k_runahead_settled_frames = 600;
static const int k_runahead_notify_frames = 300;

static u8* runahead_buffer = NULL;
static s16* runahead_audio = NULL;
static size_t runahead_buffer_size = 0;
static u8* runahead_ram = NULL;
static u32 runahead_ram_size = 0;
static std::vector<I386_CallStackEntry> runahead_call_stack;
static double runahead_frame_time = 0.0;
static double runahead_extra_cost = 1.0;
static int runahead_requested = 0;
static int runahead_allowed = 0;
static int runahead_trend = 0;
static int runahead_raise_wait = k_runahead_raise_frames;
static int runahead_raised_frames = k_runahead_settled_frames;
static int runahead_reduced_frames = 0;
static bool runahead_notified = false;

static double get_elapsed_time(Uint64 start);
static int limit_frames(int frames, double frame_time);
static void measure_extra_frames(int frames, double time);
static bool ensure_buffer(void);
static bool save_ram(Memory* memory);
static void restore_ram(Memory* memory);
static bool save_state(GeartownsCore* core, size_t* size);
static bool load_state(GeartownsCore* core, size_t size);

void runahead_init(void)
{
    runahead_audio = new s16[GT_AUDIO_BUFFER_SIZE];
    runahead_buffer = NULL;
    runahead_buffer_size = 0;
}

void runahead_destroy(void)
{
    SafeDeleteArray(runahead_audio);
    SafeDeleteArray(runahead_buffer);
    SafeDeleteArray(runahead_ram);
    runahead_buffer_size = 0;
    runahead_ram_size = 0;
}

void runahead_stop(void)
{
    if (IsValidPointer(emu_get_core()))
        emu_get_core()->GetMemory()->SetDirtyTracking(k_memory_dirty_runahead, false);
}

void runahead_reset(void)
{
    runahead_frame_time = 0.0;
    runahead_extra_cost = 1.0;
    runahead_allowed = runahead_requested;
    runahead_trend = 0;
    runahead_raise_wait = k_runahead_raise_frames;
    runahead_raised_frames = k_runahead_settled_frames;
    runahead_reduced_frames = 0;
}

int runahead_get_frames(void)
{
    int frames = config_emulator.runahead;

    if (frames <= 0)
        runahead_requested = 0;

    if ((frames <= 0) || emu_is_ffwd() || config_debug.debug || emu_is_vgm_recording())
        return 0;

    return frames;
}

void runahead_run(int frames, u8* frame_buffer, s16* sample_buffer, int* sample_count)
{
    GeartownsCore* core = emu_get_core();

    // Run the authoritative frame, keeping its audio while the real state advances.
    Uint64 start = SDL_GetPerformanceCounter();
    GT_Run_Result result = core->RunToFrame(frame_buffer, sample_buffer, sample_count);
    double frame_time = get_elapsed_time(start);
    emu_update_load_ffwd(result);

    frames = limit_frames(frames, frame_time);

    if (frames == 0)
    {
        runahead_stop();
        return;
    }

    start = SDL_GetPerformanceCounter();

    // Allocate the reusable snapshot buffer on first use.
    if (!IsValidPointer(runahead_buffer) && !ensure_buffer())
        return;

    size_t saved_size = runahead_buffer_size;

    if (!save_ram(core->GetMemory()))
        return;

    if (!save_state(core, &saved_size))
    {
        // The state outgrew the buffer. Grow it once
        // and skip speculation this frame; later frames reuse the larger buffer.
        ensure_buffer();
        return;
    }

    runahead_call_stack = core->GetI386()->GetDisassemblerCallStack();

    u64 floppy_position[GT_MAX_FLOPPY_DRIVES];
    for (int i = 0; i < GT_MAX_FLOPPY_DRIVES; i++)
        floppy_position[i] = core->GetFloppy(i)->Checkpoint();

    // Run the speculative frames with the same input, discarding their audio
    // and MIDI and keeping only the last rendered frame.
    MidiOut* midi = core->GetAudio()->GetMidiOut();
    MidiOut::MidiOut_Capture capture = midi->GetCapture();
    midi->SetCapture(MidiOut::MIDI_OUT_CAPTURE_OFF);
    core->GetSerialPort()->BeginSpeculation();

    for (int i = 0; i < frames; i++)
    {
        int discarded_samples = 0;
        bool render = (i == (frames - 1));
        core->RunToFrame(frame_buffer, runahead_audio, &discarded_samples, render);
    }

    for (int i = 0; i < GT_MAX_FLOPPY_DRIVES; i++)
    {
        if (!core->GetFloppy(i)->Restore(floppy_position[i]))
        {
            Log("Run-ahead: failed to restore floppy %d, disabling run-ahead", i + 1);
            config_emulator.runahead = 0;
        }
    }

    rewind_trim_floppy_history();

    if (!core->IsPoweredOn())
    {
        midi->SetCapture(capture);
        core->GetSerialPort()->EndSpeculation(core->GetScheduler()->GetClocks());
        return;
    }

    // Roll back to the authoritative frame. If restoring ever fails, the
    // authoritative state is unrecoverable, so keep the (valid) speculative
    // state as the new timeline and disable run-ahead. Emulation continues
    // without interruption.
    if (!load_state(core, saved_size))
    {
        emu_debug_state_restored();
        Log("Run-ahead: failed to restore state, disabling run-ahead");
        config_emulator.runahead = 0;
    }
    else
    {
        restore_ram(core->GetMemory());
        core->GetI386()->SetDisassemblerCallStack(runahead_call_stack);
        measure_extra_frames(frames, get_elapsed_time(start));
    }

    midi->SetCapture(capture);
    core->GetSerialPort()->EndSpeculation(core->GetScheduler()->GetClocks());
}

static double get_elapsed_time(Uint64 start)
{
    return (double)(SDL_GetPerformanceCounter() - start) / (double)SDL_GetPerformanceFrequency();
}

static int limit_frames(int frames, double frame_time)
{
    if (frames != runahead_requested)
    {
        runahead_requested = frames;
        runahead_notified = false;
        runahead_reset();
    }

    double frame_rate = emu_get_frame_rate();
    runahead_frame_time += (MIN(frame_time, k_runahead_max_sample / frame_rate) - runahead_frame_time) * 0.1;
    double load = runahead_frame_time * frame_rate;
    double next_load = load * (1.0 + (runahead_allowed + 1) * runahead_extra_cost);

    if ((runahead_allowed > 0) && (load * (1.0 + runahead_allowed * runahead_extra_cost) > k_runahead_max_load))
        runahead_trend = MIN(runahead_trend, 0) - 1;
    else if ((runahead_allowed < frames) && (next_load < k_runahead_room_load))
        runahead_trend = MAX(runahead_trend, 0) + 1;
    else
        runahead_trend = 0;

    if (runahead_raised_frames < k_runahead_settled_frames)
        runahead_raised_frames++;

    if (runahead_trend <= -k_runahead_lower_frames)
    {
        bool settled = runahead_raised_frames >= k_runahead_settled_frames;
        runahead_raise_wait = settled ? k_runahead_raise_frames : MIN(runahead_raise_wait * 2, k_runahead_max_raise_frames);
        runahead_allowed--;
        runahead_trend = 0;
    }
    else if (runahead_trend >= runahead_raise_wait)
    {
        runahead_allowed++;
        runahead_raised_frames = 0;
        runahead_trend = 0;
    }

    runahead_reduced_frames = runahead_allowed < frames ? runahead_reduced_frames + 1 : 0;

    if ((runahead_reduced_frames >= k_runahead_notify_frames) && !runahead_notified)
    {
        gui_notify(gui_NotificationWarning, ICON_MD_SPEED, "Run-Ahead reduced",
            "This computer can't run that many frames ahead at full speed", "runahead");
        runahead_notified = true;
    }

    return runahead_allowed;
}

static void measure_extra_frames(int frames, double time)
{
    if (runahead_frame_time <= 0.0)
        return;

    double extra_time = runahead_frame_time * runahead_extra_cost;
    extra_time += (MIN(time / frames, k_runahead_max_sample / emu_get_frame_rate()) - extra_time) * 0.1;
    runahead_extra_cost = extra_time / runahead_frame_time;
}

static bool save_ram(Memory* memory)
{
    u8* ram = memory->GetMainRAM();
    u32 size = memory->GetMainRAMSize();
    const u8* pages = memory->GetDirtyPages();
    u32 count = MIN(memory->GetDirtyPageCount(), size >> 12);
    memory->SetDirtyTracking(k_memory_dirty_runahead, true);

    if (!memory->IsDirtyMapValid(k_memory_dirty_runahead) || (runahead_ram_size != size))
    {
        if (runahead_ram_size != size)
        {
            SafeDeleteArray(runahead_ram);
            runahead_ram = new (std::nothrow) u8[size];
            runahead_ram_size = IsValidPointer(runahead_ram) ? size : 0;
        }

        if (!IsValidPointer(runahead_ram))
        {
            Log("Run-ahead: failed to allocate %u bytes, disabling run-ahead", size);
            config_emulator.runahead = 0;
            return false;
        }

        memcpy(runahead_ram, ram, size);
        memory->ClearDirtyPages(k_memory_dirty_runahead);
        return true;
    }

    for (u32 page = 0; page < count; page++)
    {
        if (pages[page] & k_memory_dirty_runahead)
            memcpy(runahead_ram + ((size_t)page << 12), ram + ((size_t)page << 12), 4096);
    }

    memcpy(runahead_ram + ((size_t)count << 12), ram + ((size_t)count << 12), size - (count << 12));
    memory->ClearDirtyPages(k_memory_dirty_runahead);
    return true;
}

static void restore_ram(Memory* memory)
{
    u8* ram = memory->GetMainRAM();
    u32 size = memory->GetMainRAMSize();
    const u8* pages = memory->GetDirtyPages();
    u32 count = MIN(memory->GetDirtyPageCount(), size >> 12);

    if ((size != runahead_ram_size) || !memory->IsDirtyMapValid(k_memory_dirty_runahead))
        count = 0;

    for (u32 page = 0; page < count; page++)
    {
        if (pages[page] & k_memory_dirty_runahead)
            memcpy(ram + ((size_t)page << 12), runahead_ram + ((size_t)page << 12), 4096);
    }

    memcpy(ram + ((size_t)count << 12), runahead_ram + ((size_t)count << 12), MIN(size, runahead_ram_size) - (count << 12));
    memory->ClearDirtyPages(k_memory_dirty_runahead);
}

static bool save_state(GeartownsCore* core, size_t* size)
{
    core->GetMemory()->SetStateRAM(false);
    bool saved = core->SaveState(runahead_buffer, *size, false);
    core->GetMemory()->SetStateRAM(true);
    return saved;
}

static bool load_state(GeartownsCore* core, size_t size)
{
    core->GetMemory()->SetStateRAM(false);
    bool loaded = core->LoadState(runahead_buffer, size);
    core->GetMemory()->SetStateRAM(true);
    return loaded;
}

static bool ensure_buffer(void)
{
    size_t needed = 0;
    GeartownsCore* core = emu_get_core();
    core->GetMemory()->SetStateRAM(false);
    bool sized = core->SaveState(NULL, needed, false);
    core->GetMemory()->SetStateRAM(true);

    if (!sized || (needed == 0))
        return false;

    // The buffer is allocated once and only ever grows, so it is reused every
    // frame without per-frame allocations.
    if (IsValidPointer(runahead_buffer) && (runahead_buffer_size >= needed))
        return true;

    u8* new_buffer = new (std::nothrow) u8[needed];

    if (!IsValidPointer(new_buffer))
    {
        Log("Run-ahead: failed to allocate %zu bytes, disabling run-ahead", needed);
        config_emulator.runahead = 0;
        return false;
    }

    SafeDeleteArray(runahead_buffer);
    runahead_buffer = new_buffer;
    runahead_buffer_size = needed;
    return true;
}
