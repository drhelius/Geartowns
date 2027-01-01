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

#include <fstream>
#include <sstream>
#include <time.h>
#include "geartowns_core.h"
#include "audio/audio.h"
#include "cdrom/cdrom.h"
#include "cdrom/cdrom_audio.h"
#include "cdrom/cdrom_media.h"
#include "drive/fdc.h"
#include "drive/scsi_controller.h"
#include "drive/hard_disk_image.h"
#include "drive/memory_card.h"
#include "media/firmware.h"
#include "media/media_file.h"
#include "input/input.h"
#include "input/key_map.h"
#include "input/host_keys.h"
#include "input/keyboard.h"
#include "common/memory_stream.h"
#include "common/profiler.h"
#include "common/trace_logger.h"
#include "common/state_serializer.h"
#include "media/media.h"
#include "media/game_db.h"
#include "system/memory.h"
#include "i386/i386.h"
#include "i386/x87.h"
#include "i386/x87_host.h"
#include "system/io.h"
#include "system/pic.h"
#include "system/pit.h"
#include "system/msm58321.h"
#include "system/system_control.h"
#include "system/scheduler.h"
#include "system/serial_port.h"
#include "system/machine_profiles.h"
#include "system/upd71071.h"
#include "system/load_detector.h"
#include "video/hires_crtc.h"
#include "video/video.h"
#include "osd/key_mapper.h"
#include "osd/virtual_keyboard.h"

static bool discard_state(const char* data, size_t size)
{
    UNUSED(data);
    UNUSED(size);
    return true;
}

GeartownsCore::GeartownsCore()
{
    InitPointer(m_audio);
    InitPointer(m_firmware);
    InitPointer(m_input);
    InitPointer(m_key_map);
    InitPointer(m_key_mapper);
    InitPointer(m_virtual_keyboard);
    InitPointer(m_media);
    InitPointer(m_memory);
    InitPointer(m_i386);
    InitPointer(m_x87);
    InitPointer(m_io);
    InitPointer(m_pic);
    InitPointer(m_pit);
    InitPointer(m_system_control);
    InitPointer(m_scheduler);
    InitPointer(m_video);
    InitPointer(m_cdrom_media);
    InitPointer(m_cdrom_audio);
    InitPointer(m_cdrom);
    InitPointer(m_fdc);
    InitPointer(m_scsi);
    InitPointer(m_memory_card);
    InitPointer(m_serial_port);
    InitPointer(m_keyboard);
    InitPointer(m_trace_logger);
    InitPointer(m_profiler);
    InitPointer(m_rtc);
    InitPointer(m_dma);
    InitPointer(m_load_detector);
    InitPointer(m_frame_buffer);
    m_frame_rendered = false;

    m_machine_settings.model = GT_MACHINE_MODEL1_2;
    m_machine_settings.cpu_mhz = GT_MACHINE_AUTO;
    m_machine_settings.ram_mb = GT_MACHINE_AUTO;
    m_machine_settings.fpu = GT_MACHINE_AUTO;
    m_machine_settings.midi_card = GT_MACHINE_AUTO;
    m_machine_settings.prefetch = 0;
    m_machine_settings.speed_mode = GT_MACHINE_AUTO;
    InitPointer(m_auto_entry);
    m_auto_three_mode = false;
    memset(m_firmware_sources, 0, sizeof(m_firmware_sources));

    for (int i = 0; i < GT_MACHINE_COUNT; i++)
        m_firmware_sources[i].set = -1;

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        m_hard_disk_write_protected[i] = false;
        m_hard_disk_pending[i] = false;
    }

    m_hard_disk_state_changes = 0;
    m_state_error[0] = 0;
    m_memory_card_state_changed = false;
    m_boot_device = GT_BOOT_DEVICE_AUTO;
    m_default_boot_device = GT_BOOT_DEVICE_AUTO;
    m_skipped_boot_device = GT_BOOT_DEVICE_AUTO;
    m_boot_device_requested = false;
    m_drive_letter_assignment = true;
    m_fast_hard_disk_timing = false;
    m_ram_size_locked = false;
    ResolveMachineConfig();
    m_machine_config = m_pending_machine_config;
    m_machine_report = m_pending_machine_report;
    memset(m_cmos_saved, 0, sizeof(m_cmos_saved));
    m_powered = false;
    m_paused = false;
    m_host_hotkeys = false;
    m_debug_step = GT_DEBUG_STEP_NONE;
    m_debug_step_resume = false;
    m_debug_interrupt_deferred = false;
    m_trace_stopped = false;
    m_trace_frame = 0xFFFFFFFF;
}

GeartownsCore::~GeartownsCore()
{
    SafeDelete(m_audio);
    SafeDelete(m_input);
    SafeDelete(m_key_mapper);
    SafeDelete(m_virtual_keyboard);
    SafeDelete(m_key_map);
    SafeDelete(m_media);
    SafeDelete(m_i386);
    SafeDelete(m_x87);
    SafeDelete(m_io);
    SafeDelete(m_pic);
    SafeDelete(m_pit);
    SafeDelete(m_system_control);
    SafeDelete(m_scheduler);
    SafeDelete(m_video);
    SafeDelete(m_cdrom);
    SafeDelete(m_cdrom_audio);
    SafeDelete(m_fdc);

    for (int i = 0; IsValidPointer(m_scsi) && (i < GT_MAX_HARD_DISKS); i++)
        CloseHardDisk(i);

    SafeDelete(m_scsi);
    SafeDelete(m_memory_card);
    SafeDelete(m_serial_port);
    SafeDelete(m_keyboard);
    SafeDelete(m_trace_logger);
    SafeDelete(m_profiler);
    SafeDelete(m_rtc);
    SafeDelete(m_dma);
    SafeDelete(m_load_detector);
    SafeDelete(m_memory);
    SafeDelete(m_firmware);
    SafeDelete(m_cdrom_media);
}

void GeartownsCore::Init()
{
    if (!IsValidPointer(m_cdrom_media))
        m_cdrom_media = new CdRomMedia();

    if (!IsValidPointer(m_cdrom_audio))
        m_cdrom_audio = new CdRomAudio(m_cdrom_media);

    if (!IsValidPointer(m_audio))
        m_audio = new Audio();

    if (!IsValidPointer(m_firmware))
        m_firmware = new Firmware();

    if (!IsValidPointer(m_input))
        m_input = new Input();

    if (!IsValidPointer(m_key_map))
        m_key_map = new KeyMap();

    if (!IsValidPointer(m_key_mapper))
        m_key_mapper = new KeyMapper();

    if (!IsValidPointer(m_virtual_keyboard))
        m_virtual_keyboard = new VirtualKeyboard();

    if (!IsValidPointer(m_media))
        m_media = new Media(m_cdrom_media);

    if (!IsValidPointer(m_memory))
        m_memory = new Memory();

    if (!IsValidPointer(m_i386))
        m_i386 = new I386();

    if (!IsValidPointer(m_x87))
        m_x87 = new X87();

    if (!IsValidPointer(m_io))
        m_io = new IO();

    if (!IsValidPointer(m_pic))
        m_pic = new PIC();

    if (!IsValidPointer(m_pit))
        m_pit = new PIT();

    if (!IsValidPointer(m_system_control))
        m_system_control = new SystemControl();

    if (!IsValidPointer(m_scheduler))
        m_scheduler = new Scheduler();

    if (!IsValidPointer(m_video))
        m_video = new Video();

    if (!IsValidPointer(m_cdrom))
        m_cdrom = new CdRom(m_cdrom_media, m_cdrom_audio);

    if (!IsValidPointer(m_fdc))
        m_fdc = new FDC();

    if (!IsValidPointer(m_scsi))
        m_scsi = new ScsiController();

    if (!IsValidPointer(m_memory_card))
        m_memory_card = new MemoryCard();

    if (!IsValidPointer(m_serial_port))
        m_serial_port = new SerialPort();

    if (!IsValidPointer(m_keyboard))
        m_keyboard = new Keyboard();

    if (!IsValidPointer(m_trace_logger))
        m_trace_logger = new TraceLogger();

    if (!IsValidPointer(m_profiler))
        m_profiler = new Profiler();

    if (!IsValidPointer(m_rtc))
        m_rtc = new MSM58321();

    if (!IsValidPointer(m_dma))
        m_dma = new UPD71071();

    if (!IsValidPointer(m_load_detector))
        m_load_detector = new LoadDetector();

    m_firmware->Init();
    m_scheduler->Init();
    m_memory->Init();
    m_cdrom_media->Init();
    m_cdrom_audio->Init();
    m_pic->Init();
    m_audio->Init(m_scheduler, m_cdrom_audio, m_pic, m_pit, m_memory);
    m_pit->Init(m_pic, m_scheduler, m_audio, m_serial_port);
    m_serial_port->Init(m_pic, m_pit, m_scheduler);
    m_system_control->Init(m_memory);
    m_system_control->SetBusModeCallback(this, BusModeCallback);
    m_cdrom->SetReadCallback(this, BootReadCallback);
    m_fdc->SetReadCallback(this, BootReadCallback);
    m_scsi->SetReadCallback(this, BootReadCallback);
    m_memory_card->SetReadCallback(this, BootReadCallback);
    m_video->Init(m_pic, m_pit, m_scheduler, m_memory, m_firmware->GetFontRom());
    m_dma->Init(m_memory, m_scheduler);
    m_cdrom->Init(m_pic, m_scheduler, m_dma, m_audio);
    m_fdc->Init(m_pic, m_scheduler, m_dma);
    m_scsi->Init(m_pic, m_scheduler, m_dma);
    m_memory_card->Init(m_memory);
    m_keyboard->Init(m_pic, m_scheduler);
    m_rtc->Init();
    m_io->Init(m_scheduler, m_audio, m_pic, m_pit, m_video, m_memory, m_system_control, m_cdrom, m_fdc, m_scsi,
        m_keyboard, m_input, m_rtc, m_dma, m_memory_card, m_serial_port);
    m_i386->Init(m_memory, m_io);
    m_i386->SetDecodedPorts(m_io->GetDecodedPorts());
    m_i386->SetTimeStampSource(m_scheduler->GetCyclesPointer());
    m_video->GetSprite()->SetBusCycleCounts(m_i386->GetBusCycleCounts());
    m_input->Init();
    m_key_map->Init(&GeartownsCore::KeyMapCallback, this);
    m_key_mapper->Init(m_key_map);
    m_virtual_keyboard->Init(m_key_map);
    m_trace_logger->Init(&m_scheduler->GetState()->clocks);
    m_trace_logger->SetPCSource(m_i386->GetCodeBasePointer(), m_i386->GetEIPPointer());
    m_profiler->Init(&m_scheduler->GetState()->clocks);
    m_i386->SetTraceLogger(m_trace_logger);
    m_i386->SetProfiler(m_profiler);
    m_memory->SetTraceLogger(m_trace_logger);
    m_system_control->SetTraceLogger(m_trace_logger);
    m_pic->SetTraceLogger(m_trace_logger);
    m_pit->SetTraceLogger(m_trace_logger);
    m_dma->SetTraceLogger(m_trace_logger);
    m_rtc->SetTraceLogger(m_trace_logger);
    m_video->SetTraceLogger(m_trace_logger);
    m_audio->SetTraceLogger(m_trace_logger);
    m_cdrom->SetTraceLogger(m_trace_logger);
    m_fdc->SetTraceLogger(m_trace_logger);
    m_scsi->SetTraceLogger(m_trace_logger);
    m_memory_card->SetTraceLogger(m_trace_logger);
    m_serial_port->SetTraceLogger(m_trace_logger);
    m_keyboard->SetTraceLogger(m_trace_logger);
    m_input->SetTraceLogger(m_trace_logger);
    m_load_detector->Init(m_cdrom, m_cdrom_audio, m_audio, m_input, m_keyboard);
    m_media->Init();
    Reset();
}

GT_Run_Result GeartownsCore::RunToFrame(u8* frame_buffer, s16* sample_buffer, int* sample_count, bool render)
{
    return RunToFrameTemplate<false>(frame_buffer, sample_buffer, sample_count, NULL, render);
}

GT_Run_Result GeartownsCore::RunToFrame(u8* frame_buffer, s16* sample_buffer, int* sample_count, GT_Debug_Run* debug,
    bool render)
{
#if defined(GT_DISABLE_DISASSEMBLER)
    return RunToFrameTemplate<false>(frame_buffer, sample_buffer, sample_count, debug, render);
#else
    return RunToFrameTemplate<true>(frame_buffer, sample_buffer, sample_count, debug, render);
#endif
}

template<bool debugger>
GT_Run_Result GeartownsCore::RunToFrameTemplate(u8* frame_buffer, s16* sample_buffer, int* sample_count,
    GT_Debug_Run* debug, bool render)
{
    m_frame_buffer = frame_buffer;
    m_frame_rendered = render;

    if (sample_count != NULL)
        *sample_count = 0;

    if (m_key_mapper->IsOpen())
    {
        if (render)
            m_key_mapper->Render(frame_buffer);

        return GT_RUN_FRAME_READY;
    }

    if (m_paused)
        return GT_RUN_PAUSED;

    if (!m_powered || !IsValidPointer(m_firmware) || !m_firmware->IsReady())
        return GT_RUN_NOT_READY;

    u64 frame_start = m_scheduler->GetClocks();
    m_i386->BeginDynarecFrame();
    m_video->BeginFrame(frame_buffer, render);

    bool debugging = debugger && IsValidPointer(debug);
    m_trace_logger->SetActive(debugging);

    if (unlikely(m_trace_logger->IsRecording()))
    {
        if (m_trace_stopped && !debug->step_debugger && !debug->step_over)
        {
            m_trace_logger->Mark(TRACE_MARK_CONTINUE, frame_start);
            m_trace_stopped = false;
        }

        if (m_video->GetState()->frame_count != m_trace_frame)
        {
            m_trace_frame = m_video->GetState()->frame_count;
            m_trace_logger->Mark(TRACE_MARK_FRAME, m_trace_frame);
        }
    }
    m_profiler->SetActive(debugging);
    m_i386->EnableDebuggerChecks(debugging);
    m_dma->SetDebugCallback(debugging && m_i386->HasDebuggerMemoryChecks() ? &GeartownsCore::DMADebugCallback : NULL,
        m_i386);

    if (debugging)
    {
        RunDebuggerFrame(frame_start, debug);

        if (m_video->IsFrameReady())
        {
            m_profiler->CountFrame();
            m_i386->UpdateVBlankWatch();
        }
    }
    else
        RunFrame(frame_start);

    EndFrame(frame_start, sample_buffer, sample_count);

    return GT_RUN_FRAME_READY;
}

void GeartownsCore::RunFrame(u64 frame_start)
{
    if (unlikely(m_debug_interrupt_deferred))
    {
        m_debug_interrupt_deferred = false;
        GT_Bus_Access_Context context = BeginSlice();
        EnterPendingInterrupt(context);
    }

#if defined(X87_HOST_REGISTERS)
    X87_Host_Environment environment;
    bool restore = SetX87HostEnvironment(&environment);
#endif

    while (!IsFrameDone(frame_start))
    {
        u32 slice = m_scheduler->GetSliceClocks(GetFrameLimit(frame_start));
        u32 cycles = m_scheduler->GetSliceCycles(slice);
        GT_Bus_Access_Context context = BeginSlice();

        I386_Run_Result result = m_i386->RunFor(cycles, context, false, m_pic->IsInterruptPending());
        CompleteSlice(result, context, slice, false);
    }

#if defined(X87_HOST_REGISTERS)
    if (restore)
        RestoreX87HostEnvironment(&environment);
#endif
}

void GeartownsCore::RunDebuggerFrame(u64 frame_start, GT_Debug_Run* debug)
{
    if (BeginDebuggerFrame(debug))
        return;

    if (unlikely(m_debug_step != GT_DEBUG_STEP_NONE))
    {
        RunDebuggerSteps(frame_start, debug);
        return;
    }

    if (!m_i386->NeedsDebuggerSteps())
    {
        RunFrame(frame_start);
        return;
    }

    bool regular = debug->stop_on_breakpoint;
    bool run_to = debug->stop_on_run_to_breakpoint;

    while (!IsFrameDone(frame_start))
    {
        if (m_i386->CheckDebuggerBreakpoints(regular, run_to))
        {
            StopDebugger(debug, true);
            break;
        }

        u32 slice = m_scheduler->GetSliceClocks(GetFrameLimit(frame_start));
        GT_Bus_Access_Context context = BeginSlice();
        m_i386->RunInstruction(context);
        CompleteSlice(m_i386->GetStepInfo(), context, slice, regular);

        if (unlikely(m_i386->IsDebuggerHitPending()) && AcceptDebuggerHit(debug))
            break;
    }
}

NO_INLINE void GeartownsCore::RunDebuggerSteps(u64 frame_start, GT_Debug_Run* debug)
{
    bool regular = debug->stop_on_breakpoint;
    bool run_to = debug->stop_on_run_to_breakpoint;

    while (!IsFrameDone(frame_start))
    {
        if (m_i386->CheckDebuggerBreakpoints(regular, run_to) && BreakpointStopsDebugger(debug))
            break;

        if (m_debug_step == GT_DEBUG_STEP_INSTRUCTION)
        {
            if (RunDebuggerStep(frame_start, debug))
                break;

            continue;
        }

        u32 slice = m_scheduler->GetSliceClocks(GetFrameLimit(frame_start));
        GT_Bus_Access_Context context = BeginSlice();
        m_i386->RunInstruction(context);
        CompleteSlice(m_i386->GetStepInfo(), context, slice, regular);

        if (unlikely(m_i386->IsDebuggerHitPending()) && AcceptDebuggerHit(debug))
            break;
    }
}

NO_INLINE bool GeartownsCore::BeginDebuggerFrame(GT_Debug_Run* debug)
{
    debug->stopped = false;
    debug->breakpoint_hit = false;

    if (!debug->step_debugger && !debug->step_over)
        m_debug_step = GT_DEBUG_STEP_NONE;
    else if (debug->step_start || (m_debug_step == GT_DEBUG_STEP_NONE))
    {
        m_debug_step = GT_DEBUG_STEP_INSTRUCTION;
        m_debug_step_resume = false;
        m_i386->ClearRunToBreakpoint();
    }

    if (!m_debug_interrupt_deferred)
        return false;

    m_debug_interrupt_deferred = false;
    return RunDeferredInterrupt(debug);
}

// An IRQ handler that ran in the middle of the stepped instruction returned to it, so the step goes on
NO_INLINE bool GeartownsCore::BreakpointStopsDebugger(GT_Debug_Run* debug)
{
    if ((m_debug_step == GT_DEBUG_STEP_RETURN) && m_debug_step_resume && m_i386->RunToBreakpointHit())
    {
        m_i386->ClearBreakpointHit();
        m_debug_step = GT_DEBUG_STEP_INSTRUCTION;
        m_debug_step_resume = false;
        return false;
    }

    StopDebugger(debug, true);
    return true;
}

// One instruction of a step, returns true when the debugger stops
NO_INLINE bool GeartownsCore::RunDebuggerStep(u64 frame_start, GT_Debug_Run* debug)
{
    u16 stack_selector = 0;
    u32 stack_pointer = 0;

    if (debug->step_over)
        m_i386->GetStackPointer(stack_selector, stack_pointer);

    u32 slice = m_scheduler->GetSliceClocks(GetFrameLimit(frame_start));
    GT_Bus_Access_Context context = BeginSlice();
    m_i386->RunInstruction(context);

    u32 call_return_linear = 0;

    // Step Over runs a call or a software interrupt until it returns
    if (debug->step_over && m_i386->GetStepCall(call_return_linear))
    {
        m_i386->AddRunToBreakpoint(call_return_linear, stack_selector, stack_pointer);
        m_debug_step = GT_DEBUG_STEP_RETURN;
        m_debug_step_resume = false;
        CompleteSlice(m_i386->GetStepInfo(), context, slice, debug->stop_on_breakpoint);
        return unlikely(m_i386->IsDebuggerHitPending()) && AcceptDebuggerHit(debug);
    }

    u32 return_linear = m_i386->GetCurrentLinearPC();
    bool repeat = m_i386->IsRepeatActive();

    m_i386->GetStackPointer(stack_selector, stack_pointer);

    bool interrupted = CompleteSlice(m_i386->GetStepInfo(), context, slice, debug->stop_on_breakpoint);

    if (unlikely(m_i386->IsDebuggerHitPending()) && AcceptDebuggerHit(debug))
        return true;

    if (interrupted)
    {
        if (!StepInterrupt(debug, return_linear, stack_selector, stack_pointer, repeat))
            return false;
    }
    else if (m_i386->IsRepeatActive() || m_i386->Halted())
        return false;

    StopDebugger(debug, false);
    return true;
}

bool GeartownsCore::RunDeferredInterrupt(GT_Debug_Run* debug)
{
    u32 return_linear = m_i386->GetCurrentLinearPC();
    u16 stack_selector = 0;
    u32 stack_pointer = 0;

    m_i386->GetStackPointer(stack_selector, stack_pointer);

    GT_Bus_Access_Context context = BeginSlice();

    if (!EnterPendingInterrupt(context))
        return false;

    if (unlikely(m_i386->IsDebuggerHitPending()) && AcceptDebuggerHit(debug))
        return true;

    if ((m_debug_step == GT_DEBUG_STEP_INSTRUCTION) &&
        StepInterrupt(debug, return_linear, stack_selector, stack_pointer, true))
    {
        StopDebugger(debug, false);
        return true;
    }

    return false;
}

bool GeartownsCore::StepInterrupt(GT_Debug_Run* debug, u32 return_linear, u16 stack_selector, u32 stack_pointer,
    bool resume)
{
    if (!debug->step_over && !debug->skip_interrupts_on_step)
        return true;

    m_i386->AddRunToBreakpoint(return_linear, stack_selector, stack_pointer);
    m_debug_step = GT_DEBUG_STEP_RETURN;
    m_debug_step_resume = resume;
    return false;
}

NO_INLINE bool GeartownsCore::AcceptDebuggerHit(GT_Debug_Run* debug)
{
    if (!debug->stop_on_breakpoint)
    {
        m_i386->DiscardDebuggerHit();
        return false;
    }

    if (!m_i386->AcceptDebuggerHit())
        return false;

    m_debug_interrupt_deferred = true;
    StopDebugger(debug, true);
    return true;
}

void GeartownsCore::StopDebugger(GT_Debug_Run* debug, bool breakpoint)
{
    if (breakpoint || (!debug->step_debugger && !debug->step_over))
    {
        m_trace_logger->Mark(TRACE_MARK_STOP, m_scheduler->GetClocks(), 0, breakpoint ? 1 : 0);
        m_trace_stopped = true;
    }

    debug->stopped = true;
    debug->breakpoint_hit = breakpoint;
    m_debug_step = GT_DEBUG_STEP_NONE;
    m_i386->ClearRunToBreakpoint();
}

void GeartownsCore::EndFrame(u64 frame_start, s16* sample_buffer, int* sample_count)
{
    m_video->EndFrame();

    // Debugger memory views refresh once per executed frame or debugger step
    if (m_scheduler->GetClocks() != frame_start)
        m_memory->InvalidateDebugSnapshot();

    m_audio->Synchronize(m_scheduler->GetClocks());
    m_audio->EndFrame(sample_buffer, sample_count);
}

INLINE bool GeartownsCore::IsFrameDone(u64 frame_start) const
{
    return m_video->IsFrameReady() || (m_scheduler->GetClocks() >= GetFrameLimit(frame_start)) || !m_powered;
}

INLINE u64 GeartownsCore::GetFrameLimit(u64 frame_start) const
{
    return frame_start + (m_video->IsRunning() ? GT_MACHINE_CLOCKS_PER_FRAME * 4 : GT_MACHINE_CLOCKS_PER_FRAME);
}

INLINE GT_Bus_Access_Context GeartownsCore::BeginSlice()
{
    GT_Bus_Access_Context context = {};
    context.origin = GT_BUS_ORIGIN_CPU;
    context.clocks = m_scheduler->GetClocks();
    context.synchronize = &GeartownsCore::SynchronizeIOCallback;
    context.synchronize_memory = &GeartownsCore::SynchronizeMemoryCallback;
    context.poll_port = &GeartownsCore::PollPortCallback;
    context.trace_clocks = &GeartownsCore::TraceClocksCallback;
    context.synchronize_context = this;
    return context;
}

void GeartownsCore::DMADebugCallback(void* cpu, u32 address, u32 size, bool write)
{
    ((I386*)cpu)->RecordDebuggerDMA(address, size, write);
}

// A port access moves machine time up to the start of its instruction and then to the access, running the events
// due on the way. Events due by the start stop the instruction, so the CPU samples INTR before it
GT_Synchronize_Result GeartownsCore::SynchronizeIOCallback(void* core, GT_Bus_Access_Context& context, u32 start_cycles, u32 access_cycles)
{
    GeartownsCore* geartowns = (GeartownsCore*)core;
    Scheduler* scheduler = geartowns->m_scheduler;
    GT_Synchronize_Result result = GT_SYNC_NO_EVENTS;
    scheduler->AddCycles(start_cycles - context.synchronized_cycles);
    context.synchronized_cycles = start_cycles;

    if (scheduler->IsEventDue())
        result = GT_SYNC_EVENTS_AT_START;
    else
    {
        scheduler->AddCycles(access_cycles - start_cycles);
        context.synchronized_cycles = access_cycles;

        if (scheduler->IsEventDue())
            result = GT_SYNC_EVENTS_AT_ACCESS;
    }

    if (result != GT_SYNC_NO_EVENTS)
        geartowns->DispatchEvents();

    context.clocks = scheduler->GetClocks();
    return result;
}

// A memory access that a device must see in time moves machine time up to the start of its instruction
// Events due by then run before the access, and their IRQs wait for the end of the instruction
void GeartownsCore::SynchronizeMemoryCallback(void* core, GT_Bus_Access_Context& context)
{
    GeartownsCore* geartowns = (GeartownsCore*)core;
    Scheduler* scheduler = geartowns->m_scheduler;
    u32 start_cycles = geartowns->m_i386->GetStartCycles();

    if (start_cycles <= context.synchronized_cycles)
        return;

    scheduler->AddCycles(start_cycles - context.synchronized_cycles);
    context.synchronized_cycles = start_cycles;

    if (scheduler->IsEventDue())
    {
        context.end_batch = true;
        geartowns->DispatchEvents();
    }

    context.clocks = scheduler->GetClocks();
}

// CPU cycles from the read just synchronized while the port reads the same, without side effects or due events
u32 GeartownsCore::PollPortCallback(void* core, u16 port, int width)
{
    GeartownsCore* geartowns = (GeartownsCore*)core;
    Scheduler* scheduler = geartowns->m_scheduler;
    u64 stable = geartowns->m_io->GetReadStableUntil(port, width, scheduler->GetClocks());

    return scheduler->GetCyclesBefore(MIN(stable, scheduler->GetNextEventClocks()));
}

u64 GeartownsCore::TraceClocksCallback(void* core, u32 cycles)
{
    return ((GeartownsCore*)core)->m_scheduler->GetClocksAfter(cycles);
}

// A halted CPU idles through the slice
// Events due by the end of the slice run before the CPU samples INTR at its boundary
// The debugger holds the IRQ back when the slice hit a breakpoint, so it stops right after the instruction
// Returns whether an IRQ was entered
INLINE bool GeartownsCore::CompleteSlice(const I386_Run_Result& result, GT_Bus_Access_Context& context, u32 slice,
    bool hold_on_hit)
{
    bool idle = (result.steps == 0) && m_i386->Halted();

    if (idle)
        m_scheduler->AddClocks(slice);
    else
        m_scheduler->AddCycles((u32)(result.cycles + context.wait_cycles - context.synchronized_cycles));

    if (m_scheduler->IsEventDue())
        DispatchEvents();

    // The board answers a shutdown cycle by resetting the CPU
    if (unlikely(m_i386->Shutdown()))
        m_system_control->RequestCPUReset(k_system_control_reset_shutdown);

    if (unlikely(m_system_control->IsPowerOffPending()))
    {
        PowerOff();
        return false;
    }

    if (unlikely(m_system_control->IsCPUResetPending()))
    {
        ResetCPU();
        return false;
    }

    if (hold_on_hit && m_i386->IsDebuggerHitPending())
        return false;

    return EnterPendingInterrupt(context);
}

INLINE bool GeartownsCore::EnterPendingInterrupt(GT_Bus_Access_Context& context)
{
    if (!m_pic->IsInterruptPending() || !m_i386->CanAcceptMaskableInterrupt())
        return false;

    int line = 0;
    u8 vector = m_pic->AcknowledgeInterrupt(line);
    u32 interrupt_cycles = m_i386->EnterExternalInterrupt(vector, context, line);
    m_scheduler->AddCycles(interrupt_cycles);

    if (m_scheduler->IsEventDue())
        DispatchEvents();

    return true;
}

INLINE void GeartownsCore::DispatchEvents()
{
    m_trace_logger->SetDispatching(true);

    while (m_scheduler->IsEventDue())
    {
        u64 clocks = m_scheduler->GetClocks();

        switch (m_scheduler->PopEvent())
        {
            case SCHEDULER_EVENT_PIT:
                m_pit->HandleEvent(clocks);
                break;
            case SCHEDULER_EVENT_VIDEO:
                m_video->HandleEvent(clocks);
                break;
            case SCHEDULER_EVENT_CDROM:
                m_cdrom->HandleEvent(clocks);
                break;
            case SCHEDULER_EVENT_FDC:
                m_fdc->HandleEvent(clocks);
                break;
            case SCHEDULER_EVENT_SCSI:
                m_scsi->HandleEvent(clocks);
                break;
            case SCHEDULER_EVENT_KEYBOARD:
                m_keyboard->HandleEvent(clocks);
                break;
            case SCHEDULER_EVENT_DMA:
                // The DMA owns the bus for each unit it moves, so the CPU loses that time
                m_scheduler->AddClocks(m_dma->HandleEvent(clocks));
                break;
            case SCHEDULER_EVENT_AUDIO:
                m_audio->HandleEvent(clocks);
                break;
            case SCHEDULER_EVENT_MIDI:
                m_audio->HandleMidiEvent(clocks);
                break;
            case SCHEDULER_EVENT_SERIAL:
                m_serial_port->HandleEvent(clocks);
                break;
            default:
                break;
        }
    }

    m_trace_logger->SetDispatching(false);
}

bool GeartownsCore::PowerOn()
{
    SearchFirmware();

    if (!LoadMachineFirmware(false, true))
        return false;

    Reset();
    m_powered = true;
    return true;
}

void GeartownsCore::PowerOff()
{
    if (IsValidPointer(m_virtual_keyboard))
        m_virtual_keyboard->Close();

    m_powered = false;
    FlushHardDisks();

    if (IsValidPointer(m_i386))
        m_i386->ResetDisassembler();
}

void GeartownsCore::SetMachineSettings(const GT_Machine_Settings& settings)
{
    m_machine_settings = settings;
    ResolveMachineConfig();

    if (!IsMachineConfigPending())
        m_machine_report = m_pending_machine_report;
}

void GeartownsCore::LatchAutoMedia()
{
    const GT_DB_Entry* cdrom = IsValidPointer(m_media) ? m_media->GetGameDBEntry() : NULL;
    const GT_DB_Entry* floppy = NULL;
    m_auto_three_mode = false;

    for (int i = 0; IsValidPointer(m_fdc) && (i < FDC_DRIVES); i++)
    {
        FloppyDisk* disk = GetFloppy(i);

        if (!disk->IsInserted())
            continue;

        if (!IsValidPointer(floppy) && (disk->GetDataCRC() != 0))
            floppy = Media::FindFloppyEntry(disk->GetDataCRC());

        if ((disk->GetMedia() == FLOPPY_MEDIA_2HD) && (disk->GetRPM() == 300))
            m_auto_three_mode = true;
    }

    bool uses_floppy = !IsValidPointer(cdrom) || ((cdrom->flags & GT_GAMEDB_FLOPPY_MASK) != 0);
    m_auto_entry = (IsValidPointer(floppy) && uses_floppy) ? floppy : cdrom;
    ResolveMachineConfig();

    if (!IsMachineConfigPending())
        m_machine_report = m_pending_machine_report;
}

bool GeartownsCore::IsMachineConfigPending()
{
    return (m_pending_machine_config.model != m_machine_config.model) ||
        (m_pending_machine_config.cpu != m_machine_config.cpu) ||
        (m_pending_machine_config.ram_size != m_machine_config.ram_size) ||
        (m_pending_machine_config.floppy_drives != m_machine_config.floppy_drives) ||
        (m_pending_machine_config.cpu_clock_rate != m_machine_config.cpu_clock_rate) ||
        (m_pending_machine_config.scsi != m_machine_config.scsi) ||
        (m_pending_machine_config.fpu != m_machine_config.fpu) ||
        (m_pending_machine_config.midi_card != m_machine_config.midi_card) ||
        (m_pending_machine_config.prefetch != m_machine_config.prefetch) ||
        (m_pending_machine_config.speed_mode != m_machine_config.speed_mode);
}

bool GeartownsCore::GetFloppyNotice(GT_Floppy_Notice& notice)
{
    const GT_DB_Entry* entry = m_auto_entry;
    notice.warning = false;
    notice.line_count = 0;

    if (!IsValidPointer(entry) || ((entry->flags & GT_GAMEDB_FLOPPY_MASK) == 0))
        return false;

    for (int i = 0; i < m_machine_config.floppy_drives; i++)
    {
        if (GetFloppy(i)->IsInserted())
            return false;
    }

    notice.warning = (entry->flags & (GT_GAMEDB_FLOPPY_BOOT | GT_GAMEDB_FLOPPY_REQUIRED |
        GT_GAMEDB_FLOPPY_PROTECTED)) != 0;

    if ((entry->flags & GT_GAMEDB_FLOPPY_BOOT) != 0)
        snprintf(notice.lines[notice.line_count++], GT_MACHINE_WARNING_SIZE,
            "%s boots from its floppy disk, insert it in Floppy 1", entry->title);
    else if ((entry->flags & GT_GAMEDB_FLOPPY_REQUIRED) != 0)
        snprintf(notice.lines[notice.line_count++], GT_MACHINE_WARNING_SIZE,
            "%s needs its floppy disk, insert it in Floppy 1", entry->title);
    else if ((entry->flags & GT_GAMEDB_FLOPPY_OPTIONAL) != 0)
        snprintf(notice.lines[notice.line_count++], GT_MACHINE_WARNING_SIZE,
            "%s came with an optional floppy disk, it runs without it", entry->title);

    if ((entry->flags & GT_GAMEDB_FLOPPY_PROTECTED) != 0)
        snprintf(notice.lines[notice.line_count++], GT_MACHINE_WARNING_SIZE,
            "Its original floppy disk is copy protected");

    return true;
}

bool GeartownsCore::GetDatabaseModel(GT_Machine_Model& model) const
{
    if (!IsValidPointer(m_auto_entry))
        return false;

    model = (GT_Machine_Model)m_auto_entry->model;
    return true;
}

bool GeartownsCore::GetDatabaseController(int port, GT_Controller_Type& type) const
{
    if (!IsValidPointer(m_auto_entry) || (port < 0) || (port >= GT_MAX_GAMEPADS))
        return false;

    switch ((port == GT_CONTROLLER_1) ? m_auto_entry->port_1 : m_auto_entry->port_2)
    {
        case GT_GAMEDB_PORT_NONE:
            type = GT_CONTROLLER_NONE;
            return true;
        case GT_GAMEDB_PORT_PAD:
            type = GT_CONTROLLER_ORIGINAL_GAMEPAD;
            return true;
        case GT_GAMEDB_PORT_MARTY_PAD:
            type = GT_CONTROLLER_MARTY_GAMEPAD;
            return true;
        case GT_GAMEDB_PORT_6_BUTTON_PAD:
            type = GT_CONTROLLER_6_BUTTON_GAMEPAD;
            return true;
        case GT_GAMEDB_PORT_MOUSE:
            type = GT_CONTROLLER_MOUSE;
            return true;
        default:
            return false;
    }
}

bool GeartownsCore::LoadBios(const char* directory_path)
{
    std::string previous = m_firmware_folder;
    m_firmware_folder = IsValidPointer(directory_path) ? directory_path : "";

    if (ReloadFirmware())
        return true;

    m_firmware_folder = previous;
    SearchFirmware();
    return false;
}

void GeartownsCore::UnloadBios()
{
    m_powered = false;
    m_firmware_folder.clear();

    for (int i = 0; i < GT_MACHINE_COUNT; i++)
        m_model_firmware_folders[i].clear();

    SearchFirmware();

    if (IsValidPointer(m_firmware))
        m_firmware->Unload();

    if (IsValidPointer(m_i386))
        m_i386->ResetDisassembler();
}

void GeartownsCore::SetModelFirmwareFolder(GT_Machine_Model model, const char* directory_path)
{
    m_model_firmware_folders[model] = IsValidPointer(directory_path) ? directory_path : "";
}

bool GeartownsCore::ReloadFirmware()
{
    SearchFirmware();

    if (!LoadMachineFirmware(true, true))
        return false;

    if (m_powered)
        Reset();

    return true;
}

GT_CMOS_File_Result GeartownsCore::LoadCMOSFile(const char* path, GT_Machine_Model model)
{
    std::vector<u8> data;
    GT_CMOS_File_Result result = GT_CMOS_FILE_NONE;
    m_memory->ResetCMOS(model);

    if (IsValidPointer(path) && (path[0] != 0) && MediaFile::ReadFile(path, 0x10000, &data))
        result = m_memory->LoadCMOSFile(data.data(), data.size(), model) ? GT_CMOS_FILE_LOADED :
            GT_CMOS_FILE_INVALID;

    memcpy(m_cmos_saved, m_memory->GetCMOS(), GT_CMOS_SIZE);
    return result;
}

GT_CMOS_File_Result GeartownsCore::SaveCMOSFileIfChanged(const char* path)
{
    const u8* cmos = m_memory->GetCMOS();

    if (memcmp(cmos, m_cmos_saved, GT_CMOS_SIZE) == 0)
        return GT_CMOS_FILE_UNCHANGED;

    u8 data[GT_CMOS_FILE_SIZE];
    m_memory->SaveCMOSFile(data);

    if (!MediaFile::WriteFileAtomic(path, data, GT_CMOS_FILE_SIZE))
        return GT_CMOS_FILE_FAILED;

    memcpy(m_cmos_saved, cmos, GT_CMOS_SIZE);
    return GT_CMOS_FILE_SAVED;
}

bool GeartownsCore::LoadMedia(const char* file_path)
{
    if (!IsValidPointer(m_media))
        return false;

    bool ok = m_media->LoadMedia(file_path);
    m_cdrom->NotifyMediaChanged();
    return ok;
}

#if defined(GT_ENABLE_PHYSICAL_CDROM)
bool GeartownsCore::LoadPhysicalCdRom(const char* device_id)
{
    if (!IsValidPointer(m_media))
        return false;

    bool ok = m_media->LoadPhysicalCdRom(device_id);
    m_cdrom->NotifyMediaChanged();
    return ok;
}
#endif

void GeartownsCore::EjectMedia()
{
    if (!IsValidPointer(m_media))
        return;

    m_media->Reset();
    m_cdrom->NotifyMediaChanged();
}

void GeartownsCore::ResetMedia()
{
    Reset();
}

bool GeartownsCore::InsertFloppy(int drive, const u8* data, u32 size, bool write_protected, u32 base_crc, u32 data_crc, const u8* source, u32 source_size)
{
    return IsValidPointer(m_fdc) &&
        m_fdc->InsertDisk(drive, data, size, write_protected, base_crc, data_crc, source, source_size);
}

void GeartownsCore::EjectFloppy(int drive)
{
    if (IsValidPointer(m_fdc))
        m_fdc->EjectDisk(drive);
}

void GeartownsCore::SwapFloppies()
{
    if (IsValidPointer(m_fdc))
        m_fdc->SwapDisks();
}

bool GeartownsCore::ImportFloppyRaw(int drive, const u8* raw, u32 size)
{
    return IsValidPointer(m_fdc) && m_fdc->ImportDiskRaw(drive, raw, size);
}

FloppyDisk* GeartownsCore::GetFloppy(int drive)
{
    return IsValidPointer(m_fdc) ? m_fdc->GetDisk(drive) : NULL;
}

bool GeartownsCore::AttachHardDisk(int id, const char* path, bool write_protected, const char* working_path)
{
    if ((id < 0) || (id >= GT_MAX_HARD_DISKS) || !IsValidPointer(path) || !IsValidPointer(m_scsi))
        return false;

    if (m_powered)
    {
        HardDiskImage probe;

        if (!probe.Open(path, true))
            return false;

        const HardDiskImage* image = m_scsi->GetDisk(id)->GetImage();
        m_hard_disk_paths[id] = path;
        m_hard_disk_working_paths[id] = IsValidPointer(working_path) ? working_path : "";
        m_hard_disk_write_protected[id] = write_protected;
        m_hard_disk_pending[id] = !image->IsOpen() || (strcmp(image->GetPath(), path) != 0) ||
            (image->IsWriteProtected() != write_protected);
    }
    else
    {
        m_hard_disk_pending[id] = false;

        if (!m_scsi->GetDisk(id)->Attach(path, write_protected, working_path))
            return false;

        MarkHardDisk(id);
    }

    ResolveMachineConfig();

    if (!IsMachineConfigPending())
        m_machine_report = m_pending_machine_report;

    return true;
}

void GeartownsCore::DetachHardDisk(int id)
{
    if ((id < 0) || (id >= GT_MAX_HARD_DISKS) || !IsValidPointer(m_scsi))
        return;

    if (m_powered)
    {
        m_hard_disk_paths[id].clear();
        m_hard_disk_pending[id] = m_scsi->GetDisk(id)->IsAttached();
    }
    else
    {
        m_hard_disk_pending[id] = false;
        CloseHardDisk(id);
    }

    ResolveMachineConfig();

    if (!IsMachineConfigPending())
        m_machine_report = m_pending_machine_report;
}

void GeartownsCore::SetHardDiskMarkFolder(const char* folder)
{
    m_hard_disk_mark_folder = IsValidPointer(folder) ? folder : "";
}

void GeartownsCore::CloseHardDisk(int id)
{
    HardDiskImage* image = m_scsi->GetDisk(id)->GetImage();

    if (image->IsOpen() && image->Flush())
        image->SaveEndMark(m_hard_disk_mark_folder.c_str());

    m_scsi->GetDisk(id)->Detach();
}

void GeartownsCore::MarkHardDisk(int id)
{
    m_scsi->GetDisk(id)->GetImage()->LoadEndMark(m_hard_disk_mark_folder.c_str());
}

bool GeartownsCore::FlushHardDisks()
{
    bool ok = true;

    for (int i = 0; IsValidPointer(m_scsi) && (i < GT_MAX_HARD_DISKS); i++)
        ok = m_scsi->GetDisk(i)->GetImage()->Flush() && ok;

    return ok;
}

bool GeartownsCore::IsHardDiskPending(int id) const
{
    return (id >= 0) && (id < GT_MAX_HARD_DISKS) && m_hard_disk_pending[id];
}

const char* GeartownsCore::GetPendingHardDiskPath(int id) const
{
    return IsHardDiskPending(id) ? m_hard_disk_paths[id].c_str() : "";
}

bool GeartownsCore::IsPendingHardDiskWriteProtected(int id) const
{
    return IsHardDiskPending(id) && m_hard_disk_write_protected[id];
}

u32 GeartownsCore::GetHardDiskStateChanges() const
{
    return m_hard_disk_state_changes;
}

const char* GeartownsCore::GetStateError() const
{
    return m_state_error;
}

bool GeartownsCore::FailState(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(m_state_error, sizeof(m_state_error), format, args);
    va_end(args);
    Error("%s", m_state_error);
    return false;
}

bool GeartownsCore::InsertMemoryCard(const u8* data, u32 size, bool write_protected)
{
    return IsValidPointer(m_memory_card) && m_memory_card->Insert(data, size, write_protected);
}

void GeartownsCore::EjectMemoryCard()
{
    if (IsValidPointer(m_memory_card))
        m_memory_card->Eject();
}

bool GeartownsCore::IsMemoryCardStateChanged() const
{
    return m_memory_card_state_changed;
}

void GeartownsCore::SetBootDevice(GT_Boot_Device device)
{
    m_boot_device = ((device >= GT_BOOT_DEVICE_AUTO) && (device < GT_BOOT_DEVICE_COUNT)) ? device : GT_BOOT_DEVICE_AUTO;
    m_boot_device_requested = true;
    ResolveMachineConfig();

    if (!IsMachineConfigPending())
        m_machine_report = m_pending_machine_report;
}

GT_Boot_Device GeartownsCore::GetBootDevice() const
{
    return m_boot_device_requested ? m_boot_device : m_default_boot_device;
}

void GeartownsCore::SetDefaultBootDevice(GT_Boot_Device device)
{
    bool valid = (device >= GT_BOOT_DEVICE_AUTO) && (device < GT_BOOT_DEVICE_COUNT);
    m_default_boot_device = valid ? device : GT_BOOT_DEVICE_AUTO;
    ResolveMachineConfig();

    if (!IsMachineConfigPending())
        m_machine_report = m_pending_machine_report;
}

GT_Boot_Device GeartownsCore::GetSkippedBootDevice() const
{
    return m_skipped_boot_device;
}

bool GeartownsCore::IsBootDeviceSupported(GT_Machine_Model model) const
{
    return (model != GT_MACHINE_MODEL1_2) && (model != GT_MACHINE_MARTY);
}

bool GeartownsCore::IsBootDeviceAvailable(GT_Boot_Device device) const
{
    if (device == GT_BOOT_DEVICE_AUTO)
        return true;

    if (!IsBootDeviceSupported(m_pending_machine_config.model))
        return false;

    if (device == GT_BOOT_DEVICE_CDROM)
        return IsValidPointer(m_media) && m_media->IsReady();

    if ((device == GT_BOOT_DEVICE_FLOPPY_0) || (device == GT_BOOT_DEVICE_FLOPPY_1))
    {
        int drive = device - GT_BOOT_DEVICE_FLOPPY_0;
        return IsValidPointer(m_fdc) && (drive < m_pending_machine_config.floppy_drives) &&
            m_fdc->GetDisk(drive)->IsInserted();
    }

    if (device == GT_BOOT_DEVICE_MEMORY_CARD)
        return IsValidPointer(m_memory_card) && m_memory_card->IsInserted();

    int id = device - GT_BOOT_DEVICE_HARD_DISK_0;

    if (!IsValidPointer(m_scsi))
        return false;

    return m_hard_disk_pending[id] ? !m_hard_disk_paths[id].empty() : m_scsi->GetDisk(id)->IsAttached();
}

void GeartownsCore::EnableDriveLetterAssignment(bool enabled)
{
    m_drive_letter_assignment = enabled;
}

void GeartownsCore::EnableFastHardDiskTiming(bool enabled)
{
    m_fast_hard_disk_timing = enabled;
    ApplyHardDiskTiming();
}

bool GeartownsCore::IsFastHardDiskTimingEnabled() const
{
    return m_fast_hard_disk_timing;
}

int GeartownsCore::GetDatabaseMidiSynth() const
{
    if (!IsValidPointer(m_auto_entry))
        return -1;

    if ((m_auto_entry->flags & GT_GAMEDB_MIDI_MT32) != 0)
        return GT_MIDI_SYNTH_MT32;

    return (m_auto_entry->flags & GT_GAMEDB_MIDI_GM) != 0 ? GT_MIDI_SYNTH_GM : -1;
}

void GeartownsCore::LockRAMSize(bool locked)
{
    m_ram_size_locked = locked;
    ResolveMachineConfig();

    if (!IsMachineConfigPending())
        m_machine_report = m_pending_machine_report;
}

void GeartownsCore::ApplyBootDevice()
{
    static const GT_Keys k_digits[5] = { GT_KEY_0, GT_KEY_1, GT_KEY_2, GT_KEY_3, GT_KEY_4 };
    GT_Keys keys[3] = { GT_KEY_NONE, GT_KEY_NONE, GT_KEY_NONE };
    GT_Boot_Device device = GetBootDevice();
    m_skipped_boot_device = GT_BOOT_DEVICE_AUTO;

    if (!m_boot_device_requested && !IsBootDeviceAvailable(device))
    {
        m_skipped_boot_device = device;
        device = GT_BOOT_DEVICE_AUTO;
    }

    int count = device != GT_BOOT_DEVICE_AUTO ? 2 : 0;

    if (device == GT_BOOT_DEVICE_CDROM)
    {
        keys[0] = GT_KEY_C;
        keys[1] = GT_KEY_D;
    }
    else if ((device == GT_BOOT_DEVICE_FLOPPY_0) || (device == GT_BOOT_DEVICE_FLOPPY_1))
    {
        keys[0] = GT_KEY_F;
        keys[1] = k_digits[device - GT_BOOT_DEVICE_FLOPPY_0];
    }
    else if (device == GT_BOOT_DEVICE_MEMORY_CARD)
    {
        keys[0] = GT_KEY_I;
        keys[1] = GT_KEY_C;
        keys[2] = GT_KEY_M;
        count = 3;
    }
    else if (device >= GT_BOOT_DEVICE_HARD_DISK_0)
    {
        keys[0] = GT_KEY_H;
        keys[1] = k_digits[device - GT_BOOT_DEVICE_HARD_DISK_0];
    }

    m_keyboard->SetBootKeys(keys, count);
    m_boot_device = GT_BOOT_DEVICE_AUTO;
    m_boot_device_requested = false;
}

void GeartownsCore::BootReadCallback(void* context)
{
    static_cast<GeartownsCore*>(context)->m_keyboard->ClearBootKeys();
}

HardDiskImage* GeartownsCore::GetHardDisk(int id)
{
    return (IsValidPointer(m_scsi) && (id >= 0) && (id < GT_MAX_HARD_DISKS)) ? m_scsi->GetDisk(id)->GetImage() : NULL;
}

bool GeartownsCore::HasHardDisks()
{
    for (int i = 0; IsValidPointer(m_scsi) && (i < GT_MAX_HARD_DISKS); i++)
    {
        if (m_hard_disk_pending[i] ? !m_hard_disk_paths[i].empty() : m_scsi->GetDisk(i)->IsAttached())
            return true;
    }

    return false;
}

void GeartownsCore::ApplyHardDisks()
{
    for (int i = 0; IsValidPointer(m_scsi) && (i < GT_MAX_HARD_DISKS); i++)
    {
        if (!m_hard_disk_pending[i])
            continue;

        if (!m_scsi->GetDisk(i)->GetImage()->Flush())
        {
            Error("The hard disk on SCSI ID %d stays attached until its changes are saved", i);
            continue;
        }

        m_hard_disk_pending[i] = false;
        CloseHardDisk(i);

        if (!m_hard_disk_paths[i].empty() && m_scsi->GetDisk(i)->Attach(m_hard_disk_paths[i].c_str(),
            m_hard_disk_write_protected[i], m_hard_disk_working_paths[i].c_str()))
            MarkHardDisk(i);
    }
}

void GeartownsCore::AssignDriveLetters()
{
    static const u8 k_partition_signature[6] = { 0x95, 0x78, 0x8E, 0x6D, 0x92, 0xCA };
    u8 table[k_hard_disk_block_size];

    if (!m_drive_letter_assignment || !m_machine_config.scsi || !IsValidPointer(m_scsi))
        return;

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        ScsiDisk* disk = m_scsi->GetDisk(i);
        u16 partitions = 0;

        if (!disk->IsAttached() || !disk->GetImage()->ReadBlock(1, table) ||
            (memcmp(table, k_partition_signature, sizeof(k_partition_signature)) != 0))
            continue;

        // LBA 1 lists ten partitions of 30h bytes from 20h, type 1 is MS-DOS
        for (int partition = 0; partition < 10; partition++)
        {
            if (table[0x20 + (partition * 0x30) + 1] == 0x01)
                partitions = SET_BIT(partitions, partition);
        }

        if (m_memory->AssignCMOSDriveLetters(i, partitions))
            Log("Drive letters assigned to the hard disk on SCSI ID %d", i);
    }
}

void GeartownsCore::DebugWritePort(u16 port, u32 value, int size)
{
    GT_Bus_Access_Context context = BeginSlice();

    if (unlikely(m_trace_logger->IsEventEnabled(TRACE_IO, TRACE_IO_WRITE)))
    {
        GT_Trace_Entry* entry = m_trace_logger->Begin(TRACE_IO, TRACE_IO_WRITE);
        entry->flags |= TRACE_ENTRY_DEBUGGER;
        entry->io.value = value;
        entry->io.port = port;
        entry->io.size = (u8)(size >> 3);
    }

    if (size == 8)
        m_io->Write8(port, (u8)value, context);
    else if (size == 16)
        m_io->Write16(port, (u16)value, context);
    else
        m_io->Write32(port, value, context);

    m_memory->InvalidateDebugSnapshot();
}

bool GeartownsCore::KeyPressed(GT_Keys key)
{
    return IsValidPointer(m_keyboard) && m_keyboard->KeyPressed(key);
}

void GeartownsCore::KeyReleased(GT_Keys key)
{
    if (IsValidPointer(m_keyboard))
        m_keyboard->KeyReleased(key);
}

void GeartownsCore::ReleaseAllKeys()
{
    if (IsValidPointer(m_keyboard))
        m_keyboard->ReleaseAllKeys();
}

void GeartownsCore::HostKeyPressed(u16 usage)
{
    bool mod = m_key_map->IsHostKeyDown(k_host_key_left_hotkey_mod) || m_key_map->IsHostKeyDown(k_host_key_right_hotkey_mod);

    if (m_host_hotkeys && mod && ((usage == k_host_key_f1) || (usage == k_host_key_f2) || (usage == k_host_key_f4)))
    {
        if (usage == k_host_key_f2)
            m_key_map->SetEnabled(!m_key_map->IsEnabled());
        else if (usage == k_host_key_f4)
            m_virtual_keyboard->Toggle(0);
        else if (m_key_mapper->IsOpen())
            m_key_mapper->Close();
        else
        {
            m_virtual_keyboard->Close();
            m_key_mapper->Open();
        }

        m_key_map->IgnoreHostKey(usage);
        m_key_map->DiscardDeferredHostKeys();
        return;
    }

    m_key_map->HostKeyPressed(usage);

    if (m_key_mapper->IsOpen())
        m_key_mapper->HostKey(usage, true);
}

void GeartownsCore::HostKeyReleased(u16 usage)
{
    m_key_map->HostKeyReleased(usage);

    if (m_key_mapper->IsOpen())
        m_key_mapper->HostKey(usage, false);
}

void GeartownsCore::ReleaseAllHostKeys()
{
    m_virtual_keyboard->ReleaseAll();
    m_key_map->ReleaseAll();
    m_key_mapper->ReleaseHostKeys();
}

void GeartownsCore::DiscardDeferredHostKeys()
{
    m_key_map->DiscardDeferredHostKeys();
}

void GeartownsCore::EnableHostHotkeys(bool enable)
{
    m_host_hotkeys = enable;
}

void GeartownsCore::KeyMapCallback(void* core, GT_Keys key, bool pressed)
{
    GeartownsCore* geartowns = static_cast<GeartownsCore*>(core);

    if (pressed)
        geartowns->KeyPressed(key);
    else
        geartowns->KeyReleased(key);
}

bool GeartownsCore::SaveState(const char* path, int index, bool screenshot)
{
    using namespace std;

    if (!m_powered)
    {
        Error("Machine is not powered on when trying to save state");
        return false;
    }

    string full_path = GetSaveStatePath(path, index);
    string temp_path = full_path + ".tmp";
    Debug("Saving state to %s...", full_path.c_str());

    ofstream stream;
    open_ofstream_utf8(stream, temp_path.c_str(), ios::out | ios::binary);

    if (!stream.is_open())
    {
        Error("Failed to open save state file for writing: %s", temp_path.c_str());
        return false;
    }

    size_t size = 0;

    if (!SaveState(stream, size, screenshot, true))
    {
        stream.close();
        remove_file_utf8(temp_path.c_str());
        Error("Failed to save state to file: %s", full_path.c_str());
        return false;
    }

    stream.close();

    if (!stream.good() || !MediaFile::MoveIntoPlace(temp_path.c_str(), full_path.c_str()))
    {
        remove_file_utf8(temp_path.c_str());
        Error("Failed to write save state file: %s", full_path.c_str());
        return false;
    }

    Log("Saved state to %s", full_path.c_str());
    return true;
}

bool GeartownsCore::SaveState(u8* buffer, size_t& size, bool screenshot, bool media)
{
    using namespace std;

    Debug("Saving state to buffer [%zu bytes]...", size);

    if (!m_powered)
    {
        Error("Machine is not powered on when trying to save state");
        return false;
    }

    if (!IsValidPointer(buffer))
    {
        callback_stream stream(discard_state);

        if (!SaveState(stream, size, screenshot, media))
        {
            Error("Failed to save state to stream to calculate size");
            return false;
        }

        return true;
    }

    memory_stream direct_stream(reinterpret_cast<char*>(buffer), size);

    if (!SaveState(direct_stream, size, screenshot, media))
    {
        Error("Failed to save state to buffer");
        return false;
    }

    if (!direct_stream.good())
    {
        Error("Failed to save state to buffer: output buffer is too small");
        return false;
    }

    size = direct_stream.size();
    return true;
}

bool GeartownsCore::GetMaxSaveStateSize(size_t& size)
{
    return SaveState(NULL, size, false);
}

bool GeartownsCore::SaveState(std::ostream& stream, size_t& size, bool screenshot, bool media)
{
    if (!m_powered)
    {
        Error("Machine is not powered on when trying to save state");
        return false;
    }

    Debug("Serializing save state...");

    StateSerializer serializer(stream);
    Serialize(serializer, m_machine_config, GT_SAVESTATE_VERSION);

    GT_SaveState_Media state_media = {};

    for (int i = 0; i < FDC_DRIVES; i++)
    {
        state_media.floppy_inserted[i] = m_fdc->GetDisk(i)->IsInserted();
        state_media.floppy_crc[i] = m_fdc->GetDisk(i)->GetBaseCRC();
    }

    state_media.cdrom_inserted = m_media->IsReady();
    if (state_media.cdrom_inserted && !m_media->GetStateCRC(&state_media.cdrom_crc))
        return FailState("Unable to identify the CD-ROM disc");

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        const HardDiskImage* image = m_scsi->GetDisk(i)->GetImage();
        state_media.hard_disk_attached[i] = m_scsi->GetDisk(i)->IsAttached();
        state_media.hard_disk_blocks[i] = image->GetBlocks();
        state_media.hard_disk_session[i] = image->GetSession();
        state_media.hard_disk_write[i] = image->GetLastWrite();
    }

    state_media.memory_card_inserted = m_memory_card->IsInserted();
    state_media.memory_card_size = m_memory_card->GetSize();
    state_media.memory_card_session = m_memory_card->GetSession();
    state_media.memory_card_write = m_memory_card->GetLastWrite();

    SerializeMedia(serializer, state_media, GT_SAVESTATE_VERSION);

    m_scheduler->SaveState(stream);
    m_memory->SaveState(stream, media);
    m_i386->SaveState(stream);
    m_audio->SaveState(stream);
    m_input->SaveState(stream);
    m_pic->SaveState(stream);
    m_pit->SaveState(stream);
    m_system_control->SaveState(stream);
    m_video->SaveState(stream);
    m_cdrom->SaveState(stream);
    m_cdrom_audio->SaveState(stream);
    m_fdc->SaveState(stream, media);
    m_keyboard->SaveState(stream);
    m_rtc->SaveState(stream);
    m_dma->SaveState(stream);
    m_scsi->SaveState(stream);
    m_x87->SaveState(stream);
    m_memory_card->SaveState(stream);
    m_serial_port->SaveState(stream);

    if (stream.fail())
    {
        Error("Failed to serialize save state");
        return false;
    }

#if defined(__LIBRETRO__)
    GT_SaveState_Header_Libretro header;
    header.magic = GT_SAVESTATE_MAGIC;
    header.version = GT_SAVESTATE_VERSION;
    Debug("Save state header magic: 0x%08X", header.magic);
    Debug("Save state header version: %u", header.version);
#else
    GT_SaveState_Header header;
    memset(&header, 0, sizeof(header));
    header.magic = GT_SAVESTATE_MAGIC;
    header.version = GT_SAVESTATE_VERSION;
    header.timestamp = (s64)time(NULL);
    strncpy_fit(header.rom_name, m_media->GetFileName(), sizeof(header.rom_name));
    header.rom_crc = state_media.cdrom_crc;
    strncpy_fit(header.emu_build, GT_VERSION, sizeof(header.emu_build));

    Debug("Save state header magic: 0x%08X", header.magic);
    Debug("Save state header version: %u", header.version);
    Debug("Save state header timestamp: %lld", (long long)header.timestamp);
    Debug("Save state header rom name: %s", header.rom_name);
    Debug("Save state header rom crc: 0x%08X", header.rom_crc);
    Debug("Save state header emu build: %s", header.emu_build);

    if (screenshot && IsValidPointer(m_frame_buffer) && !m_key_mapper->IsOpen())
    {
        header.screenshot_width = (u16)m_video->GetFrameWidth();
        header.screenshot_height = (u16)m_video->GetFrameHeight();
        header.screenshot_size = header.screenshot_width * header.screenshot_height * 4;
        stream.write(reinterpret_cast<const char*>(m_frame_buffer), header.screenshot_size);
    }
    else
    {
        header.screenshot_size = 0;
        header.screenshot_width = 0;
        header.screenshot_height = 0;
    }

    Debug("Save state header screenshot size: %u", header.screenshot_size);
    Debug("Save state header screenshot width: %u", header.screenshot_width);
    Debug("Save state header screenshot height: %u", header.screenshot_height);
#endif

    std::streampos position = stream.tellp();

    if (position == std::streampos(-1))
    {
        Error("Failed to calculate save state size");
        return false;
    }

    size = static_cast<size_t>(position) + sizeof(header);

#if !defined(__LIBRETRO__)
    header.size = static_cast<u32>(size);
    Debug("Save state header size: %u", header.size);
#endif

    stream.write(reinterpret_cast<const char*>(&header), sizeof(header));

    if (stream.fail())
    {
        Error("Failed to write save state header");
        return false;
    }

    return true;
}

bool GeartownsCore::LoadState(const char* path, int index)
{
    using namespace std;

    bool ret = false;
    m_state_error[0] = 0;
    string full_path = GetSaveStatePath(path, index);
    Debug("Loading state from %s...", full_path.c_str());

    ifstream stream;
    open_ifstream_utf8(stream, full_path.c_str(), ios::in | ios::binary);

    if (!stream.fail())
    {
        ret = LoadState(stream);

        if (ret)
            Log("Loaded state from %s", full_path.c_str());
        else
            Error("Failed to load state from %s", full_path.c_str());
    }
    else
        FailState("Save state file doesn't exist: %s", full_path.c_str());

    stream.close();
    return ret;
}

bool GeartownsCore::LoadState(const u8* buffer, size_t size, GT_SaveState_Media* media)
{
    Debug("Loading state from buffer [%zu bytes]...", size);

    if (!m_powered)
        return FailState("Machine is not powered on when trying to load state");

    if (!IsValidPointer(buffer) || size == 0)
        return FailState("Invalid load state buffer");

    memory_input_stream direct_stream(reinterpret_cast<const char*>(buffer), size);
    return LoadState(direct_stream, media);
}

bool GeartownsCore::LoadState(std::istream& stream, GT_SaveState_Media* media)
{
    using namespace std;
    m_state_error[0] = 0;

    if (!m_powered)
        return FailState("Machine is not powered on when trying to load state");

    GT_SaveState_Header_Libretro header = {};

    stream.seekg(0, ios::end);
    size_t size = static_cast<size_t>(stream.tellg());

#if !defined(__LIBRETRO__)
    bool is_desktop_savestate = false;
    GT_SaveState_Header desktop_header = {};

    if (ReadSaveStateHeader(stream, size, &desktop_header))
    {
        header.magic = desktop_header.magic;
        header.version = desktop_header.version;
        is_desktop_savestate = true;
        Debug("Loading desktop save state");
    }
#endif

    if (header.magic != GT_SAVESTATE_MAGIC && size >= sizeof(header))
    {
        stream.seekg(size - sizeof(header), ios::beg);
        stream.read(reinterpret_cast<char*>(&header), sizeof(header));
    }

    stream.clear();
    stream.seekg(0, ios::beg);

    Debug("Load state header magic: 0x%08X", header.magic);
    Debug("Load state header version: %u", header.version);

    if (header.magic != GT_SAVESTATE_MAGIC)
        return FailState("Not a save state file");

    if ((header.version < GT_SAVESTATE_MIN_VERSION) || (header.version > GT_SAVESTATE_VERSION))
        return FailState("Invalid save state version: %u", header.version);

    u32 disc_crc = 0;

    if (header.version < GT_SAVESTATE_AUDIO_CD_VERSION)
        disc_crc = m_media->GetCRC();
    else if (m_media->IsReady() && !m_media->GetStateCRC(&disc_crc))
        return FailState("Unable to identify the CD-ROM disc");

#if !defined(__LIBRETRO__)
    if (is_desktop_savestate)
    {
        Debug("Load state header size: %u", desktop_header.size);
        Debug("Load state header timestamp: %lld", (long long)desktop_header.timestamp);
        Debug("Load state header rom name: %s", desktop_header.rom_name);
        Debug("Load state header rom crc: 0x%08X", desktop_header.rom_crc);
        Debug("Load state header screenshot size: %u", desktop_header.screenshot_size);
        Debug("Load state header screenshot width: %u", desktop_header.screenshot_width);
        Debug("Load state header screenshot height: %u", desktop_header.screenshot_height);
        Debug("Load state header emu build: %s", desktop_header.emu_build);

        if (desktop_header.size != size)
            return FailState("Invalid save state size: %u", desktop_header.size);

        if (desktop_header.rom_crc != disc_crc)
            return FailState("Invalid save state media crc: 0x%08X", desktop_header.rom_crc);
    }
#endif

    Debug("Unserializing save state...");

    GT_Machine_Config machine_config = m_machine_config;
    StateSerializer serializer(stream);
    Serialize(serializer, machine_config, header.version);
    SanitizeMachineConfig(machine_config);

    // The CPU speed may differ, the hardware may not
    // The running machine keeps its own configuration either way
    bool same_machine = (m_machine_config.model == machine_config.model) &&
        (m_machine_config.cpu == machine_config.cpu) && (m_machine_config.ram_size == machine_config.ram_size) &&
        (m_machine_config.floppy_drives == machine_config.floppy_drives) &&
        (m_machine_config.scsi == machine_config.scsi) && (m_machine_config.fpu == machine_config.fpu) &&
        (m_machine_config.midi_card == machine_config.midi_card) && (m_machine_config.prefetch == machine_config.prefetch);

    if (!same_machine)
        return FailState("Save state is for another machine configuration");

    GT_SaveState_Media state_media = {};
    SerializeMedia(serializer, state_media, header.version);

    if (stream.fail())
        return FailState("Failed to unserialize save state");

    state_media.valid = true;

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        ScsiDisk* disk = m_scsi->GetDisk(i);

        if ((state_media.hard_disk_attached[i] != disk->IsAttached()) ||
            (disk->IsAttached() && (state_media.hard_disk_blocks[i] != disk->GetImage()->GetBlocks())))
        {
            return FailState("Save state is for another hard disk on SCSI ID %d", i);
        }
    }

    if ((state_media.memory_card_inserted != m_memory_card->IsInserted()) ||
        (m_memory_card->IsInserted() && (state_media.memory_card_size != m_memory_card->GetSize())))
    {
        return FailState("Save state is for another IC memory card");
    }

    bool mount = IsValidPointer(media);

    if (mount)
        *media = state_media;

    for (int i = 0; i < FDC_DRIVES; i++)
    {
        FloppyDisk* disk = m_fdc->GetDisk(i);
        bool other_disk = state_media.floppy_inserted[i] ?
            (disk->IsInserted() ? state_media.floppy_crc[i] != disk->GetBaseCRC() : mount) :
            (mount && disk->IsInserted());

        if (other_disk)
            return FailState("Save state is for another disk in floppy drive %d", i + 1);
    }

    if ((state_media.cdrom_inserted != m_media->IsReady()) ||
        (state_media.cdrom_inserted && (state_media.cdrom_crc != disc_crc)))
        return FailState("Save state is for another CD-ROM disc");

    m_scheduler->LoadState(stream, header.version);
    m_memory->LoadState(stream, header.version);
    m_i386->LoadState(stream, header.version);
    m_audio->LoadState(stream, header.version);
    m_input->LoadState(stream);
    m_pic->LoadState(stream);
    m_pit->LoadState(stream, header.version);
    m_system_control->LoadState(stream, header.version);
    m_video->LoadState(stream, header.version);
    m_cdrom->LoadState(stream, header.version);
    m_cdrom_audio->LoadState(stream, header.version);
    m_fdc->LoadState(stream, header.version);
    m_keyboard->LoadState(stream, header.version);
    m_rtc->LoadState(stream);
    m_dma->LoadState(stream, header.version);
    m_scsi->LoadState(stream, header.version);
    m_x87->LoadState(stream);
    m_memory_card->LoadState(stream, header.version);

    if (header.version >= GT_SAVESTATE_SERIAL_VERSION)
        m_serial_port->LoadState(stream);
    else
        m_serial_port->LoadOlderState(m_system_control->GetState()->port_0a0c != 0);

    if (stream.fail())
        return FailState("Failed to unserialize save state");

    m_hard_disk_state_changes = 0;

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        HardDiskImage* image = m_scsi->GetDisk(i)->GetImage();

        if (state_media.hard_disk_attached[i] &&
            !image->Restore(state_media.hard_disk_session[i], state_media.hard_disk_write[i]))
            m_hard_disk_state_changes = SET_BIT(m_hard_disk_state_changes, i);
    }

    m_memory_card_state_changed = state_media.memory_card_inserted &&
        !m_memory_card->Restore(state_media.memory_card_session, state_media.memory_card_write);

    ApplyBusTiming();
    ApplyCdRomSpeed();
    m_trace_logger->Mark(TRACE_MARK_STATE_LOAD, m_scheduler->GetClocks());
    return true;
}

bool GeartownsCore::GetSaveStateHeader(int index, const char* path, GT_SaveState_Header* header)
{
    using namespace std;

    if (!IsValidPointer(header))
        return false;

    string full_path = GetSaveStatePath(path, index);
    Debug("Loading state header from %s...", full_path.c_str());

    ifstream stream;
    open_ifstream_utf8(stream, full_path.c_str(), ios::in | ios::binary);

    if (stream.fail())
    {
        Debug("Save state file doesn't exist: %s", full_path.c_str());
        stream.close();
        return false;
    }

    stream.seekg(0, ios::end);
    size_t savestate_size = static_cast<size_t>(stream.tellg());
    bool valid = ReadSaveStateHeader(stream, savestate_size, header);
    stream.close();

    if (!valid)
    {
        Error("Invalid save state header in %s", full_path.c_str());
        return false;
    }

    if (header->size != savestate_size)
    {
        Error("Invalid save state size: %u", header->size);
        return false;
    }

    return true;
}

bool GeartownsCore::GetSaveStateScreenshot(int index, const char* path, GT_SaveState_Screenshot* screenshot)
{
    using namespace std;

    if (!IsValidPointer(screenshot) || !IsValidPointer(screenshot->data) || screenshot->size == 0)
    {
        Error("Invalid save state screenshot buffer");
        return false;
    }

    string full_path = GetSaveStatePath(path, index);
    Debug("Loading state screenshot from %s...", full_path.c_str());

    ifstream stream;
    open_ifstream_utf8(stream, full_path.c_str(), ios::in | ios::binary);

    if (stream.fail())
    {
        Error("Save state file doesn't exist: %s", full_path.c_str());
        stream.close();
        return false;
    }

    stream.seekg(0, ios::end);
    size_t savestate_size = static_cast<size_t>(stream.tellg());
    GT_SaveState_Header header;

    if (!ReadSaveStateHeader(stream, savestate_size, &header) || (header.size != savestate_size))
    {
        Error("Invalid save state header");
        stream.close();
        return false;
    }

    if (header.screenshot_size == 0)
    {
        Debug("No screenshot data");
        stream.close();
        return false;
    }

    if ((header.screenshot_width == 0) || (header.screenshot_height == 0) ||
        (header.screenshot_width > GT_MAX_FRAME_BUFFER_WIDTH) || (header.screenshot_height > GT_MAX_FRAME_BUFFER_HEIGHT) ||
        (header.screenshot_size != (u32)header.screenshot_width * header.screenshot_height * 4))
    {
        Error("Invalid screenshot dimensions %ux%u for %u bytes", header.screenshot_width, header.screenshot_height, header.screenshot_size);
        stream.close();
        return false;
    }

    if (screenshot->size < header.screenshot_size)
    {
        Error("Invalid screenshot buffer size %u < %u", screenshot->size, header.screenshot_size);
        stream.close();
        return false;
    }

    if (header.size < sizeof(header) + header.screenshot_size)
    {
        Error("Invalid screenshot offset");
        stream.close();
        return false;
    }

    screenshot->size = header.screenshot_size;
    screenshot->width = header.screenshot_width;
    screenshot->height = header.screenshot_height;

    stream.seekg(header.size - sizeof(header) - screenshot->size, ios::beg);
    stream.read(reinterpret_cast<char*>(screenshot->data), screenshot->size);
    bool success = !stream.fail();
    stream.close();
    return success;
}

void GeartownsCore::Serialize(StateSerializer& serializer, GT_Machine_Config& config, int version)
{
    G_SERIALIZE(serializer, config.model);
    G_SERIALIZE(serializer, config.cpu);
    G_SERIALIZE(serializer, config.ram_size);
    G_SERIALIZE(serializer, config.floppy_drives);
    G_SERIALIZE(serializer, config.cpu_clock_rate);
    G_SERIALIZE(serializer, config.scsi);
    G_SERIALIZE(serializer, config.fpu);

    if (version >= GT_SAVESTATE_MIDI_VERSION)
        G_SERIALIZE(serializer, config.midi_card);
    else
        config.midi_card = false;

    if (version >= GT_SAVESTATE_PREFETCH_VERSION)
        G_SERIALIZE(serializer, config.prefetch);
}

void GeartownsCore::SerializeMedia(StateSerializer& serializer, GT_SaveState_Media& media, u32 version)
{
    for (int i = 0; i < FDC_DRIVES; i++)
    {
        G_SERIALIZE(serializer, media.floppy_inserted[i]);
        G_SERIALIZE(serializer, media.floppy_crc[i]);
    }

    G_SERIALIZE(serializer, media.cdrom_inserted);
    G_SERIALIZE(serializer, media.cdrom_crc);

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        G_SERIALIZE(serializer, media.hard_disk_attached[i]);
        G_SERIALIZE(serializer, media.hard_disk_blocks[i]);
        G_SERIALIZE(serializer, media.hard_disk_session[i]);
        G_SERIALIZE(serializer, media.hard_disk_write[i]);
    }

    if (version < 30)
        return;

    G_SERIALIZE(serializer, media.memory_card_inserted);
    G_SERIALIZE(serializer, media.memory_card_size);
    G_SERIALIZE(serializer, media.memory_card_session);
    G_SERIALIZE(serializer, media.memory_card_write);
}

void GeartownsCore::SanitizeMachineConfig(GT_Machine_Config& config)
{
    bool known_model = ((int)config.model >= 0) && ((int)config.model < GT_MACHINE_COUNT);

    if (!known_model || !k_machine_profiles[config.model].emulated)
        config.model = GT_MACHINE_MODEL1_2;

    const GT_Machine_Profile& profile = k_machine_profiles[config.model];
    const u8* sizes = profile.ram_sizes_mb;
    u64 megabyte = 1024 * 1024;
    u64 ram_mb = config.ram_size == 0 ? (u64)profile.ram_default_mb : ((u64)config.ram_size + megabyte - 1) / megabyte;
    int size = 0;

    while ((sizes[size + 1] != 0) && (sizes[size] < ram_mb))
        size++;

    config.cpu = profile.cpu;
    config.ram_size = (u32)(sizes[size] * megabyte);
    config.floppy_drives = profile.floppy_drives;
    config.fpu = (profile.fpu == GT_MACHINE_FPU_INTEGRATED) || (config.fpu && (profile.fpu != GT_MACHINE_FPU_NONE));
    config.scsi = ((profile.features & GT_MACHINE_FEATURE_SCSI) != 0) ||
        (config.scsi && (config.model == GT_MACHINE_MODEL1_2));

    config.midi_card = config.midi_card && (config.model != GT_MACHINE_MARTY);
    config.prefetch = config.prefetch && (k_machine_cpus[profile.cpu].family < 5);

    if ((profile.features & GT_MACHINE_FEATURE_SPEED_CONTROL) == 0)
        config.speed_mode = GT_MACHINE_AUTO;

    if (config.cpu_clock_rate == 0)
        config.cpu_clock_rate = profile.cpu_clock_rate;
}

std::string GeartownsCore::GetSaveStatePath(const char* path, int index)
{
    using namespace std;

    if ((index < 0) && IsValidPointer(path))
        return path;

    string full_path = m_media->GetFilePath();

    if ((index >= 0) && IsValidPointer(path))
    {
        full_path = path;
        append_path_component(full_path, m_media->GetFileName());
    }

    if (m_media->GetMediaInfo().folder)
        full_path += ".state";
    else if (path_has_extension(full_path))
        full_path = path_strip_extension(full_path) + ".state";

    return index < 0 ? full_path : full_path + int_to_string(index);
}

bool GeartownsCore::ReadSaveStateHeader(std::istream& stream, size_t size, GT_SaveState_Header* header)
{
    if (size < sizeof(GT_SaveState_Header))
        return false;

    stream.seekg(size - sizeof(GT_SaveState_Header), std::ios::beg);
    stream.read(reinterpret_cast<char*>(header), sizeof(GT_SaveState_Header));
    header->rom_name[sizeof(header->rom_name) - 1] = 0;
    header->emu_build[sizeof(header->emu_build) - 1] = 0;
    return !stream.fail() && (header->magic == GT_SAVESTATE_MAGIC);
}

void GeartownsCore::GetRuntimeInfo(GT_Runtime_Info& runtime_info)
{
    runtime_info.screen_width = IsValidPointer(m_video) ? m_video->GetFrameWidth() : GT_FRAME_BUFFER_WIDTH;
    runtime_info.screen_height = IsValidPointer(m_video) ? m_video->GetFrameHeight() : GT_FRAME_BUFFER_HEIGHT;
    runtime_info.display_width = IsValidPointer(m_video) ? m_video->GetDisplayWidth() : GT_FRAME_BUFFER_WIDTH;
    runtime_info.display_height = IsValidPointer(m_video) ? m_video->GetDisplayHeight() : GT_FRAME_BUFFER_HEIGHT;
    runtime_info.frame_time = (float)((GT_MACHINE_CLOCKS_PER_FRAME * 1000.0) / GT_MACHINE_CLOCK_RATE);

    // A running CRTC paces frames at its VSYNC rate
    if (IsValidPointer(m_video) && m_video->IsRunning())
        runtime_info.frame_time = m_video->GetFrameTime();

    bool key_mapper_open = IsValidPointer(m_key_mapper) && m_key_mapper->IsOpen();

    if (key_mapper_open)
    {
        runtime_info.screen_width = m_key_mapper->GetWidth();
        runtime_info.screen_height = m_key_mapper->GetHeight();
        runtime_info.display_width = m_key_mapper->GetDisplayWidth();
        runtime_info.display_height = m_key_mapper->GetDisplayHeight();
    }

    runtime_info.pixel_clock = 0.0f;
    runtime_info.line_rate = 0.0f;
    runtime_info.source_lines = runtime_info.screen_height;
    runtime_info.interlaced = false;
    runtime_info.field_parity = 0;
    runtime_info.system_type = 0;
    runtime_info.video_mode = 0;

    if (IsValidPointer(m_video))
    {
        runtime_info.system_type = m_video->IsNTSCField() ? 1 : 0;

        if (!key_mapper_open)
        {
            const Video::Video_Frame_Info& frame_info = m_video->GetFrameInfo();

            if ((frame_info.clock_rate > 0) && (frame_info.line_clocks > 0))
            {
                double clock_rate = (double)frame_info.clock_rate;
                runtime_info.pixel_clock = (float)(clock_rate / frame_info.dots_per_texel / 1000000.0);
                runtime_info.line_rate = (float)(clock_rate / frame_info.line_clocks / 1000.0);
            }

            runtime_info.interlaced = frame_info.interlaced;
            runtime_info.field_parity = (int)frame_info.field;
            runtime_info.video_mode = frame_info.hires ? 1 : 0;
        }
    }

    runtime_info.sample_rate = GT_AUDIO_SAMPLE_RATE;
    runtime_info.media_ready = IsValidPointer(m_media) && m_media->IsReady();
    runtime_info.bios_ready = IsValidPointer(m_firmware) && m_firmware->IsReady();
    runtime_info.paused = m_paused;
}

bool GeartownsCore::UpdateLoadDetection()
{
    if (!m_powered || m_key_mapper->IsOpen())
        return false;

    return m_load_detector->Update(m_frame_buffer, m_video->GetFrameWidth(), m_video->GetFrameHeight(), m_frame_rendered);
}

void GeartownsCore::ResetLoadDetection()
{
    m_load_detector->Reset();
}

void GeartownsCore::Reset()
{
    if (IsValidPointer(m_virtual_keyboard))
        m_virtual_keyboard->Close();

    m_paused = false;
    m_debug_step = GT_DEBUG_STEP_NONE;
    m_debug_step_resume = false;
    m_debug_interrupt_deferred = false;
    ApplyHardDisks();
    ResolveMachineConfig();
    LoadMachineFirmware(false, false);
    ApplyMachineConfig();
    AssignDriveLetters();

    if (IsValidPointer(m_scheduler))
        m_scheduler->Reset();

    if (IsValidPointer(m_profiler))
        m_profiler->Reset();

    if (IsValidPointer(m_memory))
    {
        m_memory->Reset();
        m_memory->SetCMOSSpeedMode(m_machine_config.speed_mode);
    }

    if (IsValidPointer(m_io))
        m_io->Reset();

    if (IsValidPointer(m_pic))
        m_pic->Reset();

    if (IsValidPointer(m_pit))
        m_pit->Reset();

    if (IsValidPointer(m_system_control))
        m_system_control->Reset();

    if (IsValidPointer(m_video))
        m_video->Reset();

    if (IsValidPointer(m_cdrom))
        m_cdrom->Reset();

    if (IsValidPointer(m_cdrom_audio))
        m_cdrom_audio->Reset();

    if (IsValidPointer(m_fdc))
        m_fdc->Reset();

    if (IsValidPointer(m_scsi))
        m_scsi->Reset();

    if (IsValidPointer(m_memory_card))
        m_memory_card->Reset(!m_powered);

    if (IsValidPointer(m_serial_port))
        m_serial_port->Reset();

    if (IsValidPointer(m_keyboard))
    {
        m_keyboard->Reset();
        ApplyBootDevice();
    }

    if (IsValidPointer(m_rtc))
        m_rtc->Reset(m_scheduler->GetClocks());

    if (IsValidPointer(m_dma))
        m_dma->Reset();

    InitMemoryMap();

    if (IsValidPointer(m_i386))
        m_i386->Reset();

    if (IsValidPointer(m_audio))
        m_audio->Reset();

    if (IsValidPointer(m_input))
        m_input->Reset();

    if (IsValidPointer(m_load_detector))
        m_load_detector->Reset();

    ApplyBusTiming();
    ApplyCdRomSpeed();
}

// Only the CPU restarts and the low memory view returns to its boot setup, memory and devices keep their state
void GeartownsCore::ResetCPU()
{
    m_trace_logger->Mark(TRACE_MARK_RESET, m_scheduler->GetClocks(), 0, 1);
    m_system_control->AcknowledgeCPUReset();
    m_memory->ResetMapping();
    m_video->ResetFMRView();
    m_i386->Reset();
}

void GeartownsCore::ResolveMachineConfig()
{
    GT_Machine_Config& config = m_pending_machine_config;
    GT_Machine_Report& report = m_pending_machine_report;
    const GT_DB_Entry* entry = m_auto_entry;
    bool auto_model = m_machine_settings.model < 0;
    bool auto_cpu = m_machine_settings.cpu_mhz <= 0;
    bool auto_ram = m_machine_settings.ram_mb <= 0;
    bool auto_fpu = m_machine_settings.fpu < 0;
    bool auto_midi = m_machine_settings.midi_card < 0;
    bool auto_speed = m_machine_settings.speed_mode < 0;
    bool database = auto_model && IsValidPointer(entry);
    bool prefer_pcm16 = database && ((entry->flags & GT_GAMEDB_PREFER_PCM16) != 0);
    GT_Machine_Model named = database ? (GT_Machine_Model)entry->model : GT_MACHINE_MODEL1_2;

    for (int i = 0; prefer_pcm16 && (i < GT_MACHINE_RELEASE_ORDER_COUNT); i++)
    {
        GT_Machine_Model model = k_machine_release_order[i];

        if (((k_machine_profiles[named].features & GT_MACHINE_FEATURE_PCM16) == 0) &&
            ((k_machine_profiles[model].features & GT_MACHINE_FEATURE_PCM16) != 0) && CanAutoSelect(model))
            named = model;
    }

    // A 486 title without its machine's firmware stays on a 486
    if (database && ((entry->flags & GT_GAMEDB_CPU_486) != 0) && !CanAutoSelect(named) && CanAutoSelect(GT_MACHINE_HR))
        named = GT_MACHINE_HR;

    bool three_mode = auto_model && m_auto_three_mode && !k_machine_profiles[named].three_mode_floppy;
    GT_Machine_Model fallback = GT_MACHINE_MODEL1_2;
    u32 megabyte = 1024 * 1024;

    for (int i = 0; three_mode && (i < GT_MACHINE_RELEASE_ORDER_COUNT); i++)
    {
        if (!k_machine_profiles[named].three_mode_floppy)
            named = k_machine_release_order[i];
    }

    for (int i = 0; (i < GT_MACHINE_RELEASE_ORDER_COUNT) && !CanAutoSelect(fallback); i++)
    {
        if (CanAutoSelect(k_machine_release_order[i]))
            fallback = k_machine_release_order[i];
    }

    config.model = !auto_model ? (GT_Machine_Model)m_machine_settings.model : CanAutoSelect(named) ? named : fallback;
    config.cpu_clock_rate = auto_cpu ? 0 : (u32)m_machine_settings.cpu_mhz * 1000000;
    config.ram_size = auto_ram ? 0 : (u32)m_machine_settings.ram_mb * megabyte;
    config.scsi = HasHardDisks();
    config.fpu = !auto_fpu && (m_machine_settings.fpu != 0);
    config.midi_card = !auto_midi && (m_machine_settings.midi_card != 0);
    config.prefetch = m_machine_settings.prefetch > 0;
    config.speed_mode = auto_speed ? GT_MACHINE_AUTO : m_machine_settings.speed_mode != 0 ? 1 : 0;
    report.model = auto_model ? GT_MACHINE_SOURCE_DEFAULT : GT_MACHINE_SOURCE_USER;
    report.cpu_clock = auto_cpu ? GT_MACHINE_SOURCE_MODEL : GT_MACHINE_SOURCE_USER;
    report.ram = auto_ram ? GT_MACHINE_SOURCE_MODEL : GT_MACHINE_SOURCE_USER;
    report.fpu = auto_fpu ? GT_MACHINE_SOURCE_MODEL : GT_MACHINE_SOURCE_USER;
    report.midi_card = auto_midi ? GT_MACHINE_SOURCE_DEFAULT : GT_MACHINE_SOURCE_USER;
    report.speed_mode = auto_speed ? GT_MACHINE_SOURCE_MODEL : GT_MACHINE_SOURCE_USER;
    report.fallback = auto_model && (config.model != named);
    report.title = IsValidPointer(entry) ? entry->title : NULL;
    report.warning_count = 0;

    if (database)
        report.model = GT_MACHINE_SOURCE_DATABASE;

    if (three_mode)
        report.model = GT_MACHINE_SOURCE_FLOPPY;

    if (database && auto_cpu && (entry->cpu_mhz > 0))
    {
        config.cpu_clock_rate = entry->cpu_mhz * 1000000;
        report.cpu_clock = GT_MACHINE_SOURCE_DATABASE;
    }

    if (database && auto_ram && (entry->ram_mb > 0))
    {
        config.ram_size = entry->ram_mb * megabyte;
        report.ram = GT_MACHINE_SOURCE_DATABASE;
    }

    if (database && auto_fpu && ((entry->flags & GT_GAMEDB_FPU) != 0))
    {
        config.fpu = true;
        report.fpu = GT_MACHINE_SOURCE_DATABASE;
    }

    if (IsValidPointer(entry) && auto_midi && ((entry->flags & GT_GAMEDB_MIDI_CARD) != 0))
    {
        config.midi_card = true;
        report.midi_card = GT_MACHINE_SOURCE_DATABASE;
    }

    if ((report.model == GT_MACHINE_SOURCE_DATABASE) && auto_speed &&
        (k_machine_cpus[k_machine_profiles[config.model].cpu].family >= 4))
    {
        config.speed_mode = 1;
        report.speed_mode = GT_MACHINE_SOURCE_DATABASE;
    }

    SanitizeMachineConfig(config);

    if (!auto_fpu && (m_machine_settings.fpu != 0) && !config.fpu)
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "This machine has no socket for an FPU");

    if (!auto_midi && (m_machine_settings.midi_card != 0) && !config.midi_card)
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "This machine has no slot for a MIDI card");

    if ((m_machine_settings.speed_mode > 0) &&
        ((k_machine_profiles[config.model].features & GT_MACHINE_FEATURE_SPEED_CONTROL) == 0))
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "This machine has no high-speed mode");

    GT_Boot_Device boot_device = GetBootDevice();
    bool hard_disk_device = (boot_device >= GT_BOOT_DEVICE_HARD_DISK_0) &&
        (boot_device <= GT_BOOT_DEVICE_HARD_DISK_4) && (m_boot_device_requested || IsBootDeviceAvailable(boot_device));
    bool hard_disk_boot = hard_disk_device || (IsValidPointer(entry) && ((entry->flags & GT_GAMEDB_HDD) != 0));

    if (auto_ram && config.scsi && HasHardDisks() && (!database || hard_disk_boot) && (config.ram_size < 4 * megabyte))
    {
        config.ram_size = 4 * megabyte;
        report.ram = GT_MACHINE_SOURCE_HARD_DISK;
        SanitizeMachineConfig(config);
    }

    if (m_ram_size_locked && m_powered && (config.ram_size != m_machine_config.ram_size))
    {
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "Restart the content to change the RAM from %u MB to %u MB", m_machine_config.ram_size / megabyte,
            config.ram_size / megabyte);
        config.ram_size = m_machine_config.ram_size;
        report.ram = m_machine_report.ram;
    }

    if (m_ram_size_locked && m_powered && (config.midi_card != m_machine_config.midi_card))
    {
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "Restart the content to %s the MIDI card", config.midi_card ? "fit" : "remove");
        config.midi_card = m_machine_config.midi_card;
        report.midi_card = m_machine_report.midi_card;
    }

    if ((database || three_mode) && (config.model != named))
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE, k_machine_profiles[named].emulated ?
            "Needs an %s, no firmware found for it" : "Needs an %s, not emulated yet", k_machine_profiles[named].name);
    else if (m_auto_three_mode && !k_machine_profiles[config.model].three_mode_floppy)
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "This machine has no drive for 1.44 MB floppy disks");

    if (!IsValidPointer(entry))
        return;

    if (config.ram_size < entry->ram_mb * megabyte)
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "Needs %d MB, this machine has %u MB", entry->ram_mb, config.ram_size / megabyte);

    if (config.cpu_clock_rate < entry->cpu_mhz * 1000000u)
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "Needs %d MHz, this machine runs at %u MHz", entry->cpu_mhz, config.cpu_clock_rate / 1000000);

    if (((entry->flags & GT_GAMEDB_CPU_486) != 0) && (k_machine_cpus[config.cpu].family < 4))
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "Needs a 486 CPU, this machine has an %s", k_machine_cpus[config.cpu].name);

    if (((entry->flags & GT_GAMEDB_FPU) != 0) && !config.fpu)
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "Needs an FPU, this machine has none");

    if (((entry->flags & GT_GAMEDB_MIDI_CARD) != 0) && !config.midi_card)
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "Needs a MIDI card, this machine has none");

    if (((entry->flags & GT_GAMEDB_HDD) != 0) && !HasHardDisks())
        snprintf(report.warnings[report.warning_count++], GT_MACHINE_WARNING_SIZE,
            "Installs to a hard disk, attach a hard disk image");
}

bool GeartownsCore::CanAutoSelect(GT_Machine_Model model)
{
    GT_Firmware_Source_Type type = m_firmware_sources[model].type;
    return k_machine_profiles[model].emulated && (type != GT_FIRMWARE_SOURCE_NONE) &&
        (type != GT_FIRMWARE_SOURCE_OTHER_SET);
}

void GeartownsCore::SearchFirmware()
{
    Firmware::FindSources(m_firmware_folder.c_str(), m_model_firmware_folders, m_firmware_sources);
    ResolveMachineConfig();

    if (!IsMachineConfigPending())
        m_machine_report = m_pending_machine_report;
}

bool GeartownsCore::LoadMachineFirmware(bool force, bool report)
{
    if (!IsValidPointer(m_firmware))
        return false;

    GT_Machine_Model model = m_pending_machine_config.model;
    const GT_Firmware_Source& source = m_firmware_sources[model];
    const GT_Firmware_Source& loaded = m_firmware->GetSource();

    if (source.type == GT_FIRMWARE_SOURCE_NONE)
    {
        if (report)
            Error("No firmware found for %s", k_machine_profiles[model].name);

        return false;
    }

    if (!force && m_firmware->IsReady() && (loaded.zip == source.zip) && (loaded.crc == source.crc) &&
        (strcmp(loaded.path, source.path) == 0))
        return true;

    if (!m_firmware->LoadSource(source))
        return false;

    if (IsValidPointer(m_i386))
        m_i386->ResetDisassembler();

    return true;
}

void GeartownsCore::ApplyMachineConfig()
{
    m_machine_config = m_pending_machine_config;
    m_machine_report = m_pending_machine_report;
    const GT_Machine_Profile& profile = k_machine_profiles[m_machine_config.model];

    if (IsValidPointer(m_scheduler))
        m_scheduler->SetCPUClockRate(m_machine_config.cpu_clock_rate);

    if (IsValidPointer(m_profiler))
        m_profiler->SetCPUClockRate(m_machine_config.cpu_clock_rate);

    if (IsValidPointer(m_memory))
        m_memory->SetMainRAMSize(m_machine_config.ram_size);

    if (IsValidPointer(m_pit))
        m_pit->SetFeatures(profile.features);

    if (IsValidPointer(m_video))
    {
        m_video->SetFeatures(profile.features);
        m_video->SetTiming(*profile.video_timing);
    }

    if (IsValidPointer(m_system_control))
    {
        bool serial_rom = IsValidPointer(m_firmware) && m_firmware->IsReady() &&
            !m_firmware->GetInfo(GT_FIRMWARE_SERIAL).synthetic;
        m_system_control->SetMachineID(profile.machine_id);
        m_system_control->SetSerialRom(serial_rom ? m_firmware->GetSerialRom() : NULL);
        m_system_control->SetFeatures(profile.features);
        m_system_control->SetCPUClockRate(m_machine_config.cpu_clock_rate);
    }

    if (IsValidPointer(m_i386))
    {
        const GT_Machine_CPU_Info& cpu = k_machine_cpus[m_machine_config.cpu];
        m_x87->Init(cpu.family >= 4 ? X87_FLAVOR_80486 : X87_FLAVOR_80387);
        m_i386->SetCPU(cpu);
        m_i386->SetPrefetchQueue(m_machine_config.prefetch);
        m_i386->SetFPU(m_machine_config.fpu ? m_x87 : NULL);
    }

    if (IsValidPointer(m_fdc))
    {
        m_fdc->SetInternalDrives(m_machine_config.floppy_drives);
        m_fdc->SetThreeMode(profile.three_mode_floppy);
        m_fdc->SetFeatures(profile.features);
    }

    if (IsValidPointer(m_scsi))
    {
        m_scsi->SetFitted(m_machine_config.scsi);
        m_scsi->SetFeatures(profile.features);
    }

    if (IsValidPointer(m_memory_card))
    {
        m_memory_card->SetFeatures(profile.features);
        m_memory_card->SetWindowSize(k_machine_maps[profile.map].memory_card_size);
    }

    if (IsValidPointer(m_serial_port))
        m_serial_port->SetFeatures(profile.features);

    if (IsValidPointer(m_dma))
        m_dma->SetFeatures(profile.features);

    if (IsValidPointer(m_cdrom))
        m_cdrom->SetFeatures(profile.features);

    if (IsValidPointer(m_audio))
    {
        m_audio->SetFeatures(profile.features);
        m_audio->SetMidiCard(m_machine_config.midi_card);
    }

    if (IsValidPointer(m_io))
        m_io->UpdateDecodedPorts();
}

void GeartownsCore::ApplyBusTiming()
{
    if (!IsValidPointer(m_i386) || !IsValidPointer(m_system_control))
        return;

    ApplyHardDiskTiming();

    const GT_Machine_Profile& profile = k_machine_profiles[m_machine_config.model];
    const GT_Machine_Bus_Timing* timing = profile.bus_timing;
    const SystemControl::SystemControl_State* state = m_system_control->GetState();
    const GT_Machine_Bus_Waits* waits = IsValidPointer(timing) ? timing->compatible : NULL;
    GT_Machine_Bus_Waits ports;
    u32 cpu_clock_rate = m_machine_config.cpu_clock_rate;

    if (IsValidPointer(timing) && timing->mode == GT_MACHINE_BUS_SPEED_PORT && state->high_speed)
        waits = timing->fast;
    else if (IsValidPointer(timing) && timing->mode == GT_MACHINE_BUS_WAIT_PORTS)
    {
        ports = *timing->compatible;
        ports.dram_cycle[0] = ports.dram_cycle[1] = (u16)((state->port_05e2 & 0x0F) << 8);
        ports.vram_cycle[0] = ports.vram_cycle[1] = (u16)((state->port_05e6 & 0x0F) << 8);
        ports.sprite_cycle[0] = ports.sprite_cycle[1] = ports.vram_cycle[0];
        waits = &ports;
    }

    // The HR's board lets the 486 cache only in high-speed mode with CMEN set: main memory and the ROMs, and VRAM with
    // VCMEN. Sprite RAM, the FM-R planes, wave RAM, the CMOS and the ports always take the bus
    bool cache_control = (profile.features & GT_MACHINE_FEATURE_CACHE_CONTROL) != 0;
    u32 cacheable = (1U << GT_BUS_DRAM) | (1U << GT_BUS_ROM) | (!cache_control || (state->port_05ee & 0x01) != 0 ? 1U << GT_BUS_VRAM : 0);
    m_i386->SetBoardCache(!cache_control || (state->high_speed && (state->port_00c0 & 0x01) != 0), cacheable);
    const GT_Machine_CPU_Info& cpu = k_machine_cpus[m_machine_config.cpu];
    m_i386->SetBusTiming(timing, waits, cpu.bus_width, cpu_clock_rate, profile.cpu_clock_rate / cpu.bus_ratio);
    m_memory->SetHostVideoPages(!m_i386->IsI586());

    u32 microsecond = cpu_clock_rate / 1000000;
    u32 cycle = 2 + m_i386->GetBusPortWait(true);
    bool port_waits = m_i386->IsBusTimed() || m_i386->IsI586();
    m_system_control->SetWriteWait(!port_waits ? microsecond : microsecond > cycle ? microsecond - cycle : 0);
}

void GeartownsCore::ApplyCdRomSpeed()
{
    if (!IsValidPointer(m_cdrom) || !IsValidPointer(m_system_control))
        return;

    const SystemControl::SystemControl_State* state = m_system_control->GetState();
    bool drive = (k_machine_profiles[m_machine_config.model].features & GT_MACHINE_FEATURE_CD_DOUBLE_SPEED) != 0;
    m_cdrom->SetDoubleSpeed(drive && state->high_speed && ((state->port_04c8 & 0x01) != 0));
}

void GeartownsCore::ApplyHardDiskTiming()
{
    if (!IsValidPointer(m_scsi) || !IsValidPointer(m_dma) || !IsValidPointer(m_system_control))
        return;

    u32 unit = m_system_control->GetState()->high_speed ? k_scsi_high_speed_dma_fifths : k_upd71071_unit_fifths;
    m_scsi->SetFastTiming(m_fast_hard_disk_timing);
    m_dma->SetUnitClocks(k_scsi_dma_channel, m_fast_hard_disk_timing ? k_scsi_fast_timing_dma_fifths : unit);
}

void GeartownsCore::BusModeCallback(void* context)
{
    GeartownsCore* core = static_cast<GeartownsCore*>(context);
    core->ApplyBusTiming();
    core->ApplyCdRomSpeed();
}

void GeartownsCore::InitHiResMemoryMap(const GT_Machine_Memory_Map& map)
{
    u32 vram_flags = GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE | GT_DEBUG_REGION_VIDEO | GT_DEBUG_REGION_MAPPED;
    u8* vram = m_video->GetVRAM();
    u8* upper_vram = vram + VIDEO_VRAM_SIZE;

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_VRAM_HIRES_LAYER0, "VRAM High-Res Layer 0", vram, vram,
        VIDEO_VRAM_SIZE, map.vram_hires_layer0, vram_flags))
        Error("Unable to map the high-res VRAM layer 0");

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_VRAM_HIRES_LAYER1, "VRAM High-Res Layer 1", upper_vram, upper_vram,
        VIDEO_VRAM_SIZE, map.vram_hires_layer1, vram_flags))
        Error("Unable to map the high-res VRAM layer 1");

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_VRAM_HIRES_ONE_PAGE, "VRAM High-Res One-Page",
        VIDEO_HIRES_VRAM_SIZE, map.vram_hires_one_page, vram_flags, m_video, Video::ReadHiresOnePageCallback,
        Video::WriteHiresOnePageCallback, Video::ReadHiresOnePageCallback) ||
        !m_memory->SetRegionData(GT_DEBUG_REGION_VRAM_HIRES_ONE_PAGE, vram, vram))
        Error("Unable to map the high-res one-page VRAM");

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_VRAM_HIRES_PACK, "VRAM High-Res Pack View",
        k_hires_crtc_pack_view_size - VIDEO_HIRES_VRAM_SIZE, map.vram_hires_one_page + VIDEO_HIRES_VRAM_SIZE,
        vram_flags & ~(u32)GT_DEBUG_REGION_MAPPED, m_video, Video::ReadHiresPackCallback, Video::WriteHiresPackCallback,
        Video::ReadHiresPackCallback))
        Error("Unable to register the high-res pack view");

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_FONT20_ROM, "20-Dot Font ROM", m_firmware->GetFont20Rom(), NULL,
        GT_FIRMWARE_FONT20_SIZE, map.font20_rom,
        GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_ROM | GT_DEBUG_REGION_MAPPED))
        Error("Unable to map the 20-dot font ROM");
}

void GeartownsCore::InitMemoryMap()
{
    if (!IsValidPointer(m_memory) || !IsValidPointer(m_firmware) || !m_firmware->IsReady())
        return;

    u32 rom_flags = GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_EXECUTABLE | GT_DEBUG_REGION_ROM | GT_DEBUG_REGION_MAPPED;
    u32 ram_flags = GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE | GT_DEBUG_REGION_EXECUTABLE |
        GT_DEBUG_REGION_MAPPED;
    const GT_Machine_Profile& profile = k_machine_profiles[m_machine_config.model];
    const GT_Machine_Memory_Map& map = k_machine_maps[profile.map];
    const u8* system_rom = m_firmware->GetSystemRom();
    const u8* boot_rom = system_rom + GT_FIRMWARE_SYSTEM_SIZE - GT_FIRMWARE_SYSTEM_BOOT_SIZE;
    u8* main_ram = m_memory->GetMainRAM();

    m_memory->SetPhysicalAddressMask(map.address_mask);
    m_memory->SetDMAWindows(map.dma_windows);

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_SYSTEM_ROM, "System ROM", system_rom, NULL,
        GT_FIRMWARE_SYSTEM_SIZE, map.system_rom, rom_flags))
        Error("Unable to map the system ROM");

    u32 boot_rom_flags = (rom_flags & ~GT_DEBUG_REGION_MAPPED) | GT_DEBUG_REGION_OVERLAY;

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_SYSTEM_ROM_LOW_ALIAS, "Boot ROM Window", boot_rom,
        NULL, GT_FIRMWARE_SYSTEM_BOOT_SIZE, 0x000F8000U, boot_rom_flags))
        Error("Unable to register the low system ROM alias");

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_MAIN_RAM, "Main RAM", main_ram, main_ram,
        m_memory->GetMainRAMSize(), 0, ram_flags))
        Error("Unable to map main RAM");

    u32 vram_flags = GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE | GT_DEBUG_REGION_VIDEO;
    u32 sprite_ram_flags = GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE | GT_DEBUG_REGION_MAPPED;
    u8* vram = m_video->GetVRAM();
    u8* sprite_ram = m_video->GetSpriteRAM();

    // Canonical VRAM for raw debugger access, the bus reaches it through the two views
    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_VRAM, "VRAM", vram, vram, m_video->GetVRAMSize(), 0, vram_flags))
        Error("Unable to register VRAM");

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_VRAM_TWO_PAGE, "VRAM Two-Page", VIDEO_VRAM_SIZE,
        map.vram_two_page, vram_flags | GT_DEBUG_REGION_MAPPED, m_video, Video::ReadVRAMTwoPageCallback,
        Video::WriteVRAMTwoPageCallback, Video::PeekVRAMTwoPageCallback) ||
        !m_memory->SetRegionWideHandlers(GT_DEBUG_REGION_VRAM_TWO_PAGE, Video::WriteVRAMTwoPage16Callback,
        Video::WriteVRAMTwoPage32Callback))
        Error("Unable to map the two-page VRAM view");

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_VRAM_SINGLE_PAGE, "VRAM Single-Page", VIDEO_VRAM_SIZE,
        map.vram_single_page, vram_flags | GT_DEBUG_REGION_MAPPED, m_video, Video::ReadVRAMSinglePageCallback,
        Video::WriteVRAMSinglePageCallback, Video::PeekVRAMSinglePageCallback) ||
        !m_memory->SetRegionWideHandlers(GT_DEBUG_REGION_VRAM_SINGLE_PAGE, Video::WriteVRAMSinglePage16Callback,
        Video::WriteVRAMSinglePage32Callback))
        Error("Unable to map the single-page VRAM view");

    if ((profile.features & GT_MACHINE_FEATURE_HIRES_CRTC) != 0)
        InitHiResMemoryMap(map);

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_SPRITE_RAM, "Sprite RAM", VIDEO_SPRITE_RAM_SIZE, map.sprite_ram,
        sprite_ram_flags, m_video, Video::ReadSpriteRAMCallback, Video::WriteSpriteRAMCallback, NULL) ||
        !m_memory->SetRegionWideHandlers(GT_DEBUG_REGION_SPRITE_RAM, Video::WriteSpriteRAM16Callback,
        Video::WriteSpriteRAM32Callback) ||
        !m_memory->SetRegionData(GT_DEBUG_REGION_SPRITE_RAM, sprite_ram, sprite_ram))
        Error("Unable to map sprite RAM");

    u32 data_rom_flags = GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_ROM | GT_DEBUG_REGION_MAPPED;

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_OS_ROM, "OS ROM", m_firmware->GetOsRom(), NULL,
        GT_FIRMWARE_OS_SIZE, map.os_rom, rom_flags))
        Error("Unable to map the OS ROM");

    if ((map.extension_rom != 0) && !m_memory->RegisterDebugRegion(GT_DEBUG_REGION_EXTENSION_ROM, "Extension ROM",
        m_firmware->GetExtensionRom(), NULL, GT_FIRMWARE_EXTENSION_MAP_SIZE, map.extension_rom, rom_flags))
        Error("Unable to map the extension ROM");

    u32 card_flags = GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE;

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_MEMORY_CARD_WINDOW, "IC Memory Card Window",
        map.memory_card_size, map.memory_card, card_flags, m_memory_card, MemoryCard::ReadWindowCallback,
        MemoryCard::WriteWindowCallback, MemoryCard::ReadWindowCallback))
        Error("Unable to register the memory card window");

    if ((map.memory_card_bank != 0) && ((profile.features & GT_MACHINE_FEATURE_JEIDA4) != 0) &&
        !m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_MEMORY_CARD_BANK_WINDOW, "IC Memory Card Bank Window",
        map.memory_card_size, map.memory_card_bank, card_flags, m_memory_card, MemoryCard::ReadBankWindowCallback,
        MemoryCard::WriteBankWindowCallback, MemoryCard::ReadBankWindowCallback))
        Error("Unable to register the memory card bank window");

    // 24 KiB of byte RAM, 0486h bits 1-3 write-protect its 8 KiB blocks
    if ((map.backup_ram != 0) && !m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_BACKUP_RAM, "Backup RAM",
        k_memory_backup_ram_size, map.backup_ram, GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE |
        GT_DEBUG_REGION_MAPPED, m_memory, Memory::ReadBackupRAMCallback, Memory::WriteBackupRAMCallback,
        Memory::ReadBackupRAMCallback))
        Error("Unable to map the backup RAM");

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_DICTIONARY_ROM, "Dictionary ROM", m_firmware->GetDictionaryRom(),
        NULL, GT_FIRMWARE_DICTIONARY_SIZE, map.dictionary_rom, data_rom_flags))
        Error("Unable to map the dictionary ROM");

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_FONT_ROM, "Font ROM", m_firmware->GetFontRom(), NULL,
        GT_FIRMWARE_FONT_SIZE, map.font_rom, data_rom_flags))
        Error("Unable to map the font ROM");

    u8* cmos = m_memory->GetCMOS();

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_CMOS, "CMOS RAM", cmos, cmos, GT_CMOS_SIZE, map.cmos,
        GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE | GT_DEBUG_REGION_MAPPED))
        Error("Unable to map CMOS RAM");

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_PCM_WINDOW, "PCM Bank Window", 0x1000, map.pcm_window,
        GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE | GT_DEBUG_REGION_MAPPED | GT_DEBUG_REGION_MMIO |
        GT_DEBUG_REGION_AUDIO, m_audio, Audio::ReadWaveWindowCallback, Audio::WriteWaveWindowCallback,
        Audio::PeekWaveWindowCallback))
        Error("Unable to map the PCM wave RAM window");

    // On the Marty a 16-bit cycle to the window reaches only its even byte
    if (((profile.features & GT_MACHINE_FEATURE_PCM_BYTE_LANE) != 0) &&
        (!m_memory->SetRegionWideReadHandlers(GT_DEBUG_REGION_PCM_WINDOW, Audio::ReadWaveWindow16Callback,
        Audio::ReadWaveWindow32Callback) || !m_memory->SetRegionWideHandlers(GT_DEBUG_REGION_PCM_WINDOW,
        Audio::WriteWaveWindow16Callback, Audio::WriteWaveWindow32Callback)))
        Error("Unable to set the PCM wave RAM window's 16-bit cycles");

    u8* wave_ram = m_audio->GetRF5C68()->GetState()->wave_ram;

    // All 64 KiB of wave RAM for raw debugger access
    // The CPU only reaches it through the 4 KiB window
    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_PCM_RAM, "PCM Wave RAM", wave_ram, wave_ram,
        RF5C68_WAVE_RAM_SIZE, 0, GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE | GT_DEBUG_REGION_AUDIO))
        Error("Unable to register PCM wave RAM");

    // The low windows are overlays that the mapping latches switch on and off
    u32 overlay_flags = GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_WRITABLE | GT_DEBUG_REGION_OVERLAY;

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_DICTIONARY_ROM_LOW_WINDOW, "Dictionary Window",
        m_firmware->GetDictionaryRom(), NULL, 0x8000, 0x000D0000U,
        GT_DEBUG_REGION_READABLE | GT_DEBUG_REGION_ROM | GT_DEBUG_REGION_OVERLAY))
        Error("Unable to register the low dictionary ROM window");

    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_CMOS_LOW_WINDOW, "CMOS Window", cmos, cmos,
        GT_CMOS_SIZE, 0x000D8000U, overlay_flags))
        Error("Unable to register the low CMOS RAM window");

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_FMR_PLANES, "FM-R VRAM Planes", 0x8000, 0x000C0000U,
        overlay_flags | GT_DEBUG_REGION_VIDEO, m_video, Video::ReadFMRPlanesCallback, Video::WriteFMRPlanesCallback,
        Video::PeekFMRPlanesCallback))
        Error("Unable to register the FM-R VRAM planes");

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_FMR_TEXT, "FM-R Text RAM", 0x7000, 0x000C8000U,
        overlay_flags | GT_DEBUG_REGION_VIDEO, m_video, Video::ReadFMRTextCallback, Video::WriteFMRTextCallback,
        Video::PeekFMRTextCallback))
        Error("Unable to register the FM-R text window");

    if (!m_memory->RegisterHandlerRegion(GT_DEBUG_REGION_FMR_REGISTERS, "FM-R Registers", 0x1000, 0x000CF000U,
        overlay_flags | GT_DEBUG_REGION_MMIO, m_video, Video::ReadFMRRegisterCallback, Video::WriteFMRRegisterCallback,
        Video::PeekFMRRegisterCallback))
        Error("Unable to register the FM-R registers");

    // Registered after the dictionary and CMOS windows so they take priority over it
    if (!m_memory->RegisterDebugRegion(GT_DEBUG_REGION_FMR_VIEW, "FM-R Unmapped", NULL, NULL, 0x20000,
        0x000D0000U, GT_DEBUG_REGION_OVERLAY))
        Error("Unable to register the FM-R view");

    m_memory->ResetMapping();
    m_memory_card->UpdateWindows();
    m_video->UpdateVRAMMapping();
}
