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

#include "emu.h"
#include "config.h"
#include "geartowns.h"
#include "drive/floppy_disk.h"
#include "rewind.h"

#define RUNAHEAD_IMPORT
#include "runahead.h"

static u8* runahead_buffer = NULL;
static s16* runahead_audio = NULL;
static size_t runahead_buffer_size = 0;
static u8* runahead_ram = NULL;
static u32 runahead_ram_size = 0;
static std::vector<I386_CallStackEntry> runahead_call_stack;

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

int runahead_get_frames(void)
{
    int frames = config_emulator.runahead;

    if ((frames <= 0) || emu_is_ffwd() || config_debug.debug || emu_is_vgm_recording())
        return 0;

    return frames;
}

void runahead_run(int frames, u8* frame_buffer, s16* sample_buffer, int* sample_count)
{
    GeartownsCore* core = emu_get_core();

    // Run the authoritative frame, keeping its audio while the real state advances.
    GT_Run_Result result = core->RunToFrame(frame_buffer, sample_buffer, sample_count);
    emu_update_load_ffwd(result);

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
    }

    midi->SetCapture(capture);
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
