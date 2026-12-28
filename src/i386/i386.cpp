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

#include "i386.h"
#include "exec_memory.h"
#include "x87.h"
#include "../common/profiler.h"
#include "../common/trace_logger.h"
#include "../system/memory.h"
#include "../system/io.h"
#include "../common/state_serializer.h"

const u8 I386::k_szp_flags[256] =
{
    0x44, 0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x00, 0x00, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00, 0x04,
    0x00, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00, 0x04, 0x04, 0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x00,
    0x00, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00, 0x04, 0x04, 0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x00,
    0x04, 0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x00, 0x00, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00, 0x04,
    0x00, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00, 0x04, 0x04, 0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x00,
    0x04, 0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x00, 0x00, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00, 0x04,
    0x04, 0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x00, 0x00, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00, 0x04,
    0x00, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00, 0x04, 0x04, 0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x00,
    0x80, 0x84, 0x84, 0x80, 0x84, 0x80, 0x80, 0x84, 0x84, 0x80, 0x80, 0x84, 0x80, 0x84, 0x84, 0x80,
    0x84, 0x80, 0x80, 0x84, 0x80, 0x84, 0x84, 0x80, 0x80, 0x84, 0x84, 0x80, 0x84, 0x80, 0x80, 0x84,
    0x84, 0x80, 0x80, 0x84, 0x80, 0x84, 0x84, 0x80, 0x80, 0x84, 0x84, 0x80, 0x84, 0x80, 0x80, 0x84,
    0x80, 0x84, 0x84, 0x80, 0x84, 0x80, 0x80, 0x84, 0x84, 0x80, 0x80, 0x84, 0x80, 0x84, 0x84, 0x80,
    0x84, 0x80, 0x80, 0x84, 0x80, 0x84, 0x84, 0x80, 0x80, 0x84, 0x84, 0x80, 0x84, 0x80, 0x80, 0x84,
    0x80, 0x84, 0x84, 0x80, 0x84, 0x80, 0x80, 0x84, 0x84, 0x80, 0x80, 0x84, 0x80, 0x84, 0x84, 0x80,
    0x80, 0x84, 0x84, 0x80, 0x84, 0x80, 0x80, 0x84, 0x84, 0x80, 0x80, 0x84, 0x80, 0x84, 0x84, 0x80,
    0x84, 0x80, 0x80, 0x84, 0x80, 0x84, 0x84, 0x80, 0x80, 0x84, 0x84, 0x80, 0x84, 0x80, 0x80, 0x84
};

static const u32 k_i386_real_interrupt_entry_clocks = 33;

// Fixed and DX ports, INS and OUTS. VM86 takes the CPL > IOPL clocks on the 386
static const I386_Port_Clocks k_i386_port_clocks =
{
    { { 12, 6, 26, 26 }, { 13, 7, 27, 27 } },
    { { 10, 4, 24, 24 }, { 11, 5, 25, 25 } },
    { { 15, 9, 29, 29 }, { 14, 8, 28, 28 } },
    { { 13, 7, 27, 27 }, { 5, 6, 26, 26 } },
    { { 6, 6, 6, 6 }, { 12, 5, 5, 5 } }
};

// PRM486 Table 10.2, which the Intel486 family data book of 1995 gives the IntelDX4 too (Table 13-18)
static const I386_Port_Clocks k_i486_port_clocks =
{
    { { 14, 9, 29, 27 }, { 14, 8, 28, 27 } },
    { { 16, 11, 31, 29 }, { 16, 10, 30, 29 } },
    { { 17, 10, 32, 30 }, { 17, 10, 32, 30 } },
    { { 16, 10, 30, 29 }, { 17, 11, 31, 30 } },
    { { 8, 8, 8, 8 }, { 5, 5, 5, 5 } }
};

// Intel486 DX2 data book Table 10.2, core clocks: the I/O cycle runs on the bus at half the core clock
static const I386_Port_Clocks k_i486dx2_port_clocks =
{
    { { 17, 12, 32, 30 }, { 17, 11, 31, 30 } },
    { { 19, 14, 34, 32 }, { 19, 13, 33, 32 } },
    { { 20, 13, 35, 33 }, { 20, 13, 35, 33 } },
    { { 19, 13, 33, 32 }, { 20, 14, 34, 33 } },
    { { 11, 11, 11, 11 }, { 8, 8, 8, 8 } }
};

static const I386_Port_Clocks k_i586_port_clocks =
{
    { { 7, 4, 21, 19 }, { 7, 4, 21, 19 } },
    { { 12, 9, 26, 24 }, { 12, 9, 26, 24 } },
    { { 9, 6, 24, 22 }, { 13, 10, 27, 25 } },
    { { 11, 8, 25, 23 }, { 13, 10, 27, 25 } },
    { { 3, 3, 3, 3 }, { 4, 4, 4, 4 } }
};

I386::I386()
{
    InitPointer(m_memory);
    InitPointer(m_io);

#if defined(GT_DISABLE_DISASSEMBLER)
    InitPointer(m_disassembler_pages);
#else
    m_disassembler_pages = new I386_Disassembler_Record**[k_i386_disassembler_pages]();
#endif
    m_disassembler_generation = 0;
    m_run_to_breakpoint = 0;
    m_run_to_stack_pointer = 0;
    m_run_to_stack_selector = 0;
    m_run_to_stack_check = false;
    m_breakpoint_hit_address = 0;
    m_step_call_return_linear = 0;
    m_step_call = false;
    m_task_call_entered = false;
    m_run_to_breakpoint_enabled = false;
    m_breakpoint_hit = false;
    m_run_to_hit = false;
    m_skip_breakpoint = false;
    m_skip_breakpoint_address = 0;
    memset(&m_breakpoint_hit_info, 0, sizeof(m_breakpoint_hit_info));
    m_debugger_checks = false;
    m_debugger_memory_checks = false;
    m_debugger_io_checks = false;
    m_debugger_interrupt_checks = false;
    m_debugger_io_breaks = false;
    m_debugger_interrupt_breaks = false;
    m_debugger_exec_checks = false;
    m_execute_filter_all = false;
    memset(m_execute_filter, 0, sizeof(m_execute_filter));
    memset(&m_poll, 0, sizeof(m_poll));
    m_poll_batch = 0;
    m_poll_budget = 0;
    m_poll_steps = 0;
    m_poll_active = false;
    m_debugger_hit_pending = false;
    m_magic_breakpoint = false;
    memset(&m_last_exception, 0, sizeof(m_last_exception));
    m_irq_breakpoints = 0;
    m_irq_breakpoints_disabled = 0;
    m_external_line = -1;
    m_trace_logger = TraceLogger::GetDisabled();
    memset(&m_trace_source, 0, sizeof(m_trace_source));
    InitPointer(m_profiler);
    m_reset_edx = 0x00000300;
    m_cr0_fixed = 0x7FFFFFE0;
    InitPointer(m_x87);
    InitPointer(m_fpu_error_context);
    InitPointer(m_fpu_error_callback);
    m_i486 = false;
    m_i586 = false;
    m_i586_timing = false;
    m_mmx = false;
    m_i686 = false;
    m_cr4_writable = 0;
    m_run_mode = I386_TIMING_386;
    m_prefetch_enabled = false;
    m_prefetch_saved = false;
    m_prefetch_state = I386_PREFETCH_EMPTY;
    m_prefetch_size = 0;
    m_prefetch_origin = 0;
    m_prefetch_count = 0;
    memset(m_prefetch_bytes, 0, sizeof(m_prefetch_bytes));
    memset(m_prefetch_saved_bytes, 0, sizeof(m_prefetch_saved_bytes));
    m_game_blocks = false;
    m_game_interrupts = false;
    m_586_fraction = 0;
    m_586_site_weight = 0;
    m_586_site_mask = 0;
    m_586_fpu_free = 0;
    m_586_memory_wait = 0;
    m_586_wait = 0;
    memset(m_586_device_wait, 0, sizeof(m_586_device_wait));
    m_cpuid_features = 0;
    InitPointer(m_tsc_source);
    m_tsc_offset = 0;
    memset(m_msrs, 0, sizeof(m_msrs));
    Reset686MSRs();
    m_write_protect = false;
    m_alignment_check = false;
    m_tlb_read_mask = 0;
    m_tlb_write_mask = k_i386_tlb_dirty;
    m_cr0_writable = 0x8000001FU;
    m_eflags_ac = 0;
    m_eflags_extra = 0;
    m_cpuid = false;
    m_fast_imul = false;
    Init486Forms();
    Init586Forms();
    m_port_clocks = &k_i386_port_clocks;
    m_i486_timing = false;
    m_486_continuation = false;
    m_486_written = 0;
    m_586_pair = 0;
    m_486_extra = 0;
    memset(m_486_registers, 0, sizeof(m_486_registers));
    memset(&m_bus, 0, sizeof(m_bus));
    m_bus_timed = false;
    memset(&m_bus_table, 0, sizeof(m_bus_table));
    m_bus_table_valid = false;
    m_board_cache = true;
    m_board_cacheable = 1U << GT_BUS_DRAM;
    m_bus_line_mask = I386_BUS_LINES / 2 - 1;
    m_486_prefixes = 0;
    memset(m_tlb, 0, sizeof(m_tlb));
    m_tlb_fill_count = 0;
    m_tlb_kernel_count = 0;
    memset(m_tlb_test, 0, sizeof(m_tlb_test));
    memset(m_tlb_test_plru, 0, sizeof(m_tlb_test_plru));
    memset(m_bus_lines, 0xFF, sizeof(m_bus_lines));
    m_486_bus_clocks = 0;
    m_486_protected = false;
    memset(m_bus_cycle_counts, 0, sizeof(m_bus_cycle_counts));
    InitPointer(m_bus_decoded_ports);
    InitPointer(m_bus_page_class);
    m_trace_cpu = false;
    m_profiler_active = false;
    m_vblank_watch_read = false;
    m_vblank_watch_write = false;
    m_vblank_watch_address = 0;
    m_vblank_watch_hit = false;
    m_vblank_watch_armed = false;
    m_vblank_watch_misses = 0;

#if !defined(GT_DISABLE_DYNAREC)
    m_dynarec_enabled = false;
    m_dynarec_failed = false;
    InitPointer(m_dynarec_memory);
    InitPointer(m_dynarec_entry);
    InitPointer(m_dynarec_exit);
    InitPointer(m_dynarec_link);
    InitPointer(m_dynarec_page_link);
    m_dynarec_code_start = 0;
    m_dynarec_code_used = 0;
    InitPointer(m_dynarec_blocks);
    m_dynarec_block_count = 0;
    InitPointer(m_dynarec_hash);
    InitPointer(m_dynarec_bytes);
    m_dynarec_bytes_used = 0;
    InitPointer(m_dynarec_bus_runs);
    m_dynarec_bus_runs_used = 0;
    InitPointer(m_dynarec_sites);
    m_dynarec_sites_used = 0;
    InitPointer(m_dynarec_lives);
    m_dynarec_lives_used = 0;
    m_dynarec_leave_steps = 0;
    m_dynarec_leave_clocks = 0;
    InitPointer(m_dynarec_checks);
    m_dynarec_checks_used = 0;
    InitPointer(m_dynarec_incoming);
    m_dynarec_incoming_used = 0;
    InitPointer(m_dynarec_page_blocks);
    InitPointer(m_dynarec_page_granules);
    InitPointer(m_dynarec_page_heat);
    InitPointer(m_dynarec_page_writes);
    InitPointer(m_dynarec_page_cool);
    InitPointer(m_dynarec_page_backoff);
    InitPointer(m_dynarec_page_quiet);
    InitPointer(m_dynarec_page_overlaps);
    InitPointer(m_dynarec_page_live);
    InitPointer(m_dynarec_live_maps);
    m_dynarec_live_maps_used = 0;
    m_dynarec_slow_linear = 0;
    memset(m_dynarec_flags, 0, sizeof(m_dynarec_flags));
    m_dynarec_page_count = 0;
    InitPointer(m_dynarec_ram);
    m_dynarec_region_generation = 0;
    m_dynarec_ram_generation = 0;
    InitPointer(m_dynarec_page_bus);
    m_dynarec_page_bus_count = 0;
    m_dynarec_epoch = 0;
    m_dynarec_threshold = 0;
    m_dynarec_block_limit = 0;
    m_dynarec_flushes = 0;
    m_dynarec_invalidations = 0;
    m_dynarec_frame_compiles = 0;
    m_dynarec_frame_limit = 0xFFFFFFFFU;
    m_dynarec_pressure = 0;
    m_dynarec_cool_clocks = 0;
    m_dynarec_current = 0xFFFFFFFFU;
    m_dynarec_steps = 0;
    m_dynarec_link_block = 0xFFFFFFFFU;
    m_dynarec_link_slot = 0;
    m_dynarec_link_flags = 0;
    m_dynarec_link_window = 0;
    m_dynarec_dirty = false;
    m_dynarec_keep_entry = false;
    m_dynarec_alternate = 0;
    m_dynarec_alternate_eip = 0;
    m_dynarec_interrupt_pending = false;
    m_dynarec_clocks = 0;
    m_dynarec_remaining = 0;
    m_dynarec_wait = 0;
    m_dynarec_start = 0;
    m_dynarec_spill = 0;
#endif

    SetDynarecTuning(0, 0);
    Reset();
}

I386::~I386()
{
    ClearDisassemblerPages();
    SafeDeleteArray(m_disassembler_pages);
#if !defined(GT_DISABLE_DYNAREC)
    SafeDelete(m_dynarec_memory);
    SafeDeleteArray(m_dynarec_blocks);
    SafeDeleteArray(m_dynarec_hash);
    SafeDeleteArray(m_dynarec_bytes);
    SafeDeleteArray(m_dynarec_bus_runs);
    SafeDeleteArray(m_dynarec_sites);
    SafeDeleteArray(m_dynarec_lives);
    SafeDeleteArray(m_dynarec_checks);
    SafeDeleteArray(m_dynarec_incoming);
    SafeDeleteArray(m_dynarec_page_blocks);
    SafeDeleteArray(m_dynarec_page_granules);
    SafeDeleteArray(m_dynarec_page_heat);
    SafeDeleteArray(m_dynarec_page_writes);
    SafeDeleteArray(m_dynarec_page_cool);
    SafeDeleteArray(m_dynarec_page_backoff);
    SafeDeleteArray(m_dynarec_page_quiet);
    SafeDeleteArray(m_dynarec_page_overlaps);
    SafeDeleteArray(m_dynarec_page_live);
    SafeDeleteArray(m_dynarec_live_maps);
    SafeDeleteArray(m_dynarec_page_bus);
#endif
}

void I386::Init(Memory* memory, IO* io)
{
    m_memory = memory;
    m_io = io;
#if !defined(GT_DISABLE_DYNAREC)
    m_memory->SetCodeWriteCallback(this, DynarecCodeWrite);
#endif

    m_disassembler_records.clear();
    m_disassembler_generation++;
    ClearDisassemblerPages();

    Reset();
}

void I386::Reset()
{
    InitPointer(m_read_pages);
    InitPointer(m_write_pages);
    InitPointer(m_bus_context);
    m_memory_generation = 0;
    m_io_start_cycles = 0;
    m_poll.batch = 0;
    m_poll_steps = 0;
    m_poll_active = false;
    m_state.execution_mode = I386_MODE_REAL;

    memset(&m_step, 0, sizeof(m_step));
    memset(&m_step_exception, 0, sizeof(m_step_exception));
    memset(m_state.registers, 0, sizeof(m_state.registers));
    memset(m_state.segments, 0, sizeof(m_state.segments));
    memset(&m_state.gdtr, 0, sizeof(m_state.gdtr));
    memset(&m_state.idtr, 0, sizeof(m_state.idtr));
    memset(&m_state.ldtr, 0, sizeof(m_state.ldtr));
    memset(&m_state.task_register, 0, sizeof(m_state.task_register));

    memset(m_state.debug_registers, 0, sizeof(m_state.debug_registers));
    memset(m_state.test_registers, 0, sizeof(m_state.test_registers));
    memset(m_cache_test_registers, 0, sizeof(m_cache_test_registers));
    memset(m_msrs, 0, sizeof(m_msrs));
    Reset686MSRs();
    m_state.cr4 = 0;
    m_586_fraction = 0;
    m_586_wait = 0;
    m_586_fpu_free = 0;
    m_tsc_offset = 0 - (IsValidPointer(m_tsc_source) ? *m_tsc_source : 0);

    memset(&m_exception, 0, sizeof(m_exception));

    memset(&m_state.repeat, 0, sizeof(m_state.repeat));
    memset(&m_string, 0, sizeof(m_string));
    memset(&m_instruction, 0, sizeof(m_instruction));
    memset(&m_instruction_defaults, 0, sizeof(m_instruction_defaults));
    m_instruction_defaults.segment_override = 0xFF;

    m_address_clocks = 0;
#if defined(GT_TESTS)
    m_instruction_restored = false;
#endif
    InitPointer(m_passive_bytes);
    m_passive_count = 0;
    m_passive_index = 0;
    m_debug_step = false;
    m_step_slow = false;
    m_slow_memory = false;
    m_low_limit_segments = 0;
    m_flat_segments = 0;
    m_aligned_segments = 0;
    m_user_mode = false;
    m_write_protect = false;
    m_alignment_check = false;
    m_tlb_read_mask = 0;
    m_tlb_write_mask = k_i386_tlb_dirty;
    m_486_written = 0;
    m_586_pair = 0;
    InitPointer(m_code_window);
    m_code_window_eip = 0;
    m_code_window_size = 0;
    InitPointer(m_fetch_pointer);
    m_fetch_remaining = 0;
    m_bus_queue = 0;
    m_prefetch_state = I386_PREFETCH_EMPTY;
    m_prefetch_origin = 0;
    m_prefetch_count = 0;
    m_bus_row = k_i386_bus_no_row;
    m_bus_components = 0;
    m_bus_fraction = 0;
    memset(m_bus_lines, 0xFF, sizeof(m_bus_lines));
    UpdateBusCode(GT_BUS_NONE, 0);

    memset(m_tlb, 0, sizeof(m_tlb));
    m_tlb_fill_count = 0;
    m_tlb_kernel_count = 0;
    memset(m_tlb_test, 0, sizeof(m_tlb_test));
    memset(m_tlb_test_plru, 0, sizeof(m_tlb_test_plru));

    // Decoded rows are debugger history and survive a machine reset
    m_disassembler_call_stack.clear();

    if (IsValidPointer(m_profiler))
        m_profiler->ResetStack();

    m_run_to_breakpoint_enabled = false;
    m_breakpoint_hit = false;
    m_run_to_hit = false;
    m_skip_breakpoint = false;
    m_breakpoint_hit_address = 0;
    m_debugger_hit_pending = false;
    UpdateExecuteFilter();
    ResetVBlankWatch();

    for (int i = 0; i < I386_SEGMENT_COUNT; i++)
        SetRealModeSegment((I386_Segment_Register)i, 0);

    SetRealModeSegment(I386_SEGMENT_CS, 0xF000);
    m_state.segments[I386_SEGMENT_CS].base = 0xFFFF0000;

    m_state.eip = 0x0000FFF0;
    m_state.eflags = I386_FLAG_FIXED;
    m_state.idtr.limit = 0x03FF;

    m_state.cr0 = m_cr0_fixed | (m_i486 ? 0x60000000U : 0);
    m_state.cr2 = 0;
    m_state.cr3 = 0;

    // A 387 asserts ERROR# while RESET ends, so the 386 starts with ET set
    if (IsValidPointer(m_x87))
    {
        m_x87->Reset();
        m_state.cr0 |= 0x10;
    }

    m_state.registers[I386_REG_EDX].value = m_reset_edx;
    m_state.debug_registers[6] = 0xFFFF1FF0;
    m_state.debug_registers[7] = 0x00000400;

    m_state.execution_mode = I386_MODE_REAL;
    m_state.current_privilege_level = 0;

    m_state.interrupt_shadow = I386_SHADOW_NONE;
    m_state.interrupt_shadow_steps = 0;

    m_state.halted = false;
    m_state.shutdown = false;
    m_state.nmi_blocked = false;
    m_external_event = false;

    m_debug_data_breakpoints = 0;
    m_state.last_exception_vector = 0xFF;
    m_last_exception.valid = false;

#if !defined(GT_DISABLE_DYNAREC)
    // Memory may have been rewritten without the CPU seeing it, so blocks check their bytes before running again
    m_dynarec_epoch++;
#endif

    UpdateSegmentFastPaths();
    UpdateDebugState();
    UpdateBusTiming();
}

template<bool queued>
NO_INLINE bool I386::ExecuteOPCodeDebug(const I386_State& before)
{
    m_debug_step = true;
    u16 old_task = m_state.task_register.selector;

    m_debug_data_breakpoints = 0;

    bool completed = ExecuteOPCode<queued>();
    m_debug_step = false;

    if (!completed)
        return false;

    if (m_step.instruction_completed && (m_state.eflags & I386_FLAG_RF) != 0)
    {
        bool preserve = !m_instruction.two_byte && m_instruction.opcode == 0xCF;

        if (m_state.task_register.selector != old_task)
            preserve = true;

        if (!preserve)
            m_state.eflags &= ~I386_FLAG_RF;
    }

    if (!m_step.exception)
    {
        bool single_step = m_step.instruction_completed &&
            (before.eflags & I386_FLAG_TF) != 0 &&
            m_state.task_register.selector == old_task &&
            (m_state.interrupt_shadow != I386_SHADOW_MOV_SS || m_state.interrupt_shadow_steps == 1);

        if (m_debug_data_breakpoints != 0 || single_step)
        {
            m_state.debug_registers[6] |= m_debug_data_breakpoints;

            if (single_step)
                m_state.debug_registers[6] |= 0x00004000U;

            RaiseException(1, I386_EXCEPTION_TRAP);
            m_exception.has_return_eip = true;
            m_exception.return_eip = m_state.eip;
            return false;
        }
    }

    return true;
}

// Delivers the exception raised by the step
// A failed delivery has already shut the CPU down
void I386::CompleteFault(u16 old_task)
{
    StepState& result = m_step;
    u8 vector = m_exception.vector;
    bool vm86 = m_state.execution_mode == I386_MODE_VM86;

    // The 486 ignores the faulting instruction's partial work
    m_step_exception = {};
    m_step_exception.cycles = m_i486_timing ? 0 : result.clocks;
    m_step_exception.instruction_completed = result.instruction_completed;
    m_step_exception.end_batch = result.end_batch;
    m_step_exception.exception_after_instruction =
        m_exception.exception_class == I386_EXCEPTION_TRAP || m_state.task_register.selector != old_task;

    ResolveException(*m_bus_context, m_step_exception);
    AddBusInterrupt(m_step_exception.cycles, false);

    if (m_i486_timing)
    {
        m_step_exception.cycles += Get486ExceptionClocks(vector, vm86);
        m_486_written = 0;
        m_586_pair = 0;
    }

    result.clocks = m_step_exception.cycles;
    result.exception = m_step_exception.exception;
    result.end_batch = m_step_exception.end_batch;
}

I386_Run_Result I386::GetStepInfo() const
{
    I386_Run_Result result = {};
    result.cycles = m_step.clocks;
    result.steps = m_step.steps;
    result.instruction_completed = m_step.instruction_completed;
    result.end_batch = m_step.end_batch;
    result.exception = m_step.exception;
    result.exception_vector = 0xFF;

    if (m_step.exception)
    {
        result.exception_vector = m_step_exception.exception_vector;
        result.exception_after_instruction = m_step_exception.exception_after_instruction;
        result.exception_return_cs = m_step_exception.exception_return_cs;
        result.exception_return_eip = m_step_exception.exception_return_eip;
        result.exception_return_base = m_step_exception.exception_return_base;
        result.exception_source_eip = m_step_exception.exception_source_eip;
    }

    return result;
}

I386_Run_Result I386::RunFor(u32 cycle_budget, GT_Bus_Access_Context& context, bool nmi_pending, bool intr_pending)
{
    m_poll_batch++;
    m_poll_budget = cycle_budget;
    m_poll_active = true;

    switch (m_run_mode)
    {
        case I386_TIMING_586:
            return RunTimed<I386_TIMING_586, false>(cycle_budget, context, nmi_pending, intr_pending);
        case I386_TIMING_486_BUS:
            return RunTimed<I386_TIMING_486_BUS, false>(cycle_budget, context, nmi_pending, intr_pending);
        case I386_TIMING_486:
            return RunTimed<I386_TIMING_486, false>(cycle_budget, context, nmi_pending, intr_pending);
        case I386_TIMING_BUS:
            return RunTimed<I386_TIMING_BUS, false>(cycle_budget, context, nmi_pending, intr_pending);
        case I386_TIMING_486_BUS | k_i386_run_queued:
            return RunTimed<I386_TIMING_486_BUS, true>(cycle_budget, context, nmi_pending, intr_pending);
        case I386_TIMING_486 | k_i386_run_queued:
            return RunTimed<I386_TIMING_486, true>(cycle_budget, context, nmi_pending, intr_pending);
        case I386_TIMING_BUS | k_i386_run_queued:
            return RunTimed<I386_TIMING_BUS, true>(cycle_budget, context, nmi_pending, intr_pending);
        case I386_TIMING_386 | k_i386_run_queued:
            return RunTimed<I386_TIMING_386, true>(cycle_budget, context, nmi_pending, intr_pending);
        default:
            return RunTimed<I386_TIMING_386, false>(cycle_budget, context, nmi_pending, intr_pending);
    }
}

template<int timing, bool queued>
I386_Run_Result I386::RunTimed(u32 cycle_budget, GT_Bus_Access_Context& context, bool nmi_pending, bool intr_pending)
{
#if !defined(GT_DISABLE_DYNAREC)
    if (m_dynarec_enabled)
        return RunDynarec<timing, queued>(cycle_budget, context, nmi_pending, intr_pending);
#endif

    I386_Run_Result total = {};
    total.instruction_completed = true;
    total.exception_vector = 0xFF;

    SetBusContext(context);
    UpdateStepMode();

    // The fast path keeps the totals in locals
    // They are synchronized around slow steps
    u64 clocks = 0;
    u32 steps = 0;
    bool completed = true;
    bool interrupt_pending = nmi_pending || intr_pending;

    while (clocks + context.wait_cycles < cycle_budget)
    {
        if (likely(!m_step_slow && !m_state.repeat.active && (m_state.eflags & (I386_FLAG_TF | I386_FLAG_RF)) == 0))
        {
            if (!RunFastStep<timing, queued>(total, context, clocks, steps, completed, interrupt_pending, nmi_pending, intr_pending,
                cycle_budget))
                break;
        }
        else
        {
            total.cycles = clocks;
            total.steps = steps;
            total.instruction_completed = completed;

            bool more = RunForSlowStep<queued>(total, cycle_budget, nmi_pending, intr_pending);

            clocks = total.cycles;
            steps = total.steps;
            completed = total.instruction_completed;

            if (!more)
                break;
        }
    }

    total.cycles = clocks + ((timing & I386_TIMING_BUS) != 0 ? CarryBusTime() : 0);
    total.steps = steps + m_poll_steps;
    total.instruction_completed = completed;
    m_poll_steps = 0;
    m_poll_active = false;
    return total;
}

// Debug, trace, halt and REP continuation steps
// returns false when the batch must end
template<bool queued>
NO_INLINE bool I386::RunForSlowStep(I386_Run_Result& total, u32 cycle_budget, bool nmi_pending, bool intr_pending)
{
    GT_Bus_Access_Context& context = *m_bus_context;
    m_io_start_cycles = (u32)total.cycles + context.wait_cycles + (m_bus_timed ? GetBusPending() : 0);

    if (m_bus_timed && m_io_start_cycles >= cycle_budget)
        return false;

    if (m_state.repeat.active && !IsInterruptReady(nmi_pending, intr_pending) && !m_state.halted && !m_state.shutdown)
    {
        u32 clocks = 0;
        u32 steps = RunRepeatBatch((u32)(cycle_budget - total.cycles - context.wait_cycles), clocks);

        if (steps != 0)
        {
            total.cycles += clocks;
            total.steps += steps;
            total.instruction_completed = m_step.instruction_completed;
            total.end_batch = total.end_batch || m_step.end_batch;

            // A shadow from the instruction before the REP ends with it, as on the slow path
            if (unlikely(m_state.interrupt_shadow_steps > 0) && m_step.instruction_completed)
            {
                CountInterruptShadow();
                return !m_step.end_batch && !IsInterruptReady(nmi_pending, intr_pending);
            }

            return !m_step.end_batch;
        }
    }

    if (unlikely(m_i486_timing))
        RunChecked486Step<queued>();
    else
        RunCheckedStep<false, queued>();

    const StepState& step = m_step;
    total.cycles += step.clocks;
    total.steps += step.steps;
    total.instruction_completed = step.instruction_completed;
    total.end_batch = total.end_batch || step.end_batch;

    if (step.exception)
        CopyStepException(total);

    return !(step.steps == 0 || step.end_batch || m_state.halted || m_state.shutdown ||
        IsInterruptReady(nmi_pending, intr_pending));
}

template bool I386::RunForSlowStep<false>(I386_Run_Result& total, u32 cycle_budget, bool nmi_pending, bool intr_pending);
template bool I386::RunForSlowStep<true>(I386_Run_Result& total, u32 cycle_budget, bool nmi_pending, bool intr_pending);

void I386::CopyStepException(I386_Run_Result& total) const
{
    total.exception = true;
    total.exception_vector = m_step_exception.exception_vector;
    total.exception_after_instruction = m_step_exception.exception_after_instruction;
    total.exception_return_cs = m_step_exception.exception_return_cs;
    total.exception_return_eip = m_step_exception.exception_return_eip;
    total.exception_return_base = m_step_exception.exception_return_base;
    total.exception_source_eip = m_step_exception.exception_source_eip;
}

void I386::UpdateStepMode()
{
    m_step_slow = m_state.halted || m_state.shutdown || m_trace_cpu || (m_state.debug_registers[7] & 0xFF) != 0;
}

// 8-bit encodings 4-7 are AH, CH, DH and BH
static u32 GetPollRegister(const u32* registers, int index, int width)
{
    if (width == 8)
        return index < 4 ? registers[index] & 0xFF : (registers[index & 3] >> 8) & 0xFF;

    return width == 16 ? registers[index] & 0xFFFF : registers[index];
}

static void SetPollRegister(u32* registers, int index, int width, u32 value)
{
    if (width == 8 && index < 4)
        registers[index] = (registers[index] & 0xFFFFFF00U) | (value & 0xFF);
    else if (width == 8)
        registers[index & 3] = (registers[index & 3] & 0xFFFF00FFU) | ((value & 0xFF) << 8);
    else if (width == 16)
        registers[index] = (registers[index] & 0xFFFF0000U) | (value & 0xFFFF);
    else
        registers[index] = value;
}

// Polling iterations that can't see a new value, an event or the batch end are counted instead of run
// Reads the loop's code passively when no code window is open, so skipping doesn't depend on host caches
void I386::SkipPolling(u16 port, int width)
{
    GT_Bus_Access_Context& context = *m_bus_context;
    PollState& poll = m_poll;
    u32 eip = m_instruction.start_eip;

    if (unlikely(m_prefetch_size != 0) && (IsPrefetchStale(m_instruction.next_eip) || m_prefetch_state == I386_PREFETCH_EMPTY))
    {
        poll.batch = 0;
        return;
    }

    if ((s64)eip > m_code_limit)
    {
        poll.batch = 0;
        return;
    }

    u32 linear = m_state.segments[I386_SEGMENT_CS].base + eip;
    u32 page_offset = linear & 0xFFF;
    u32 before = MIN(eip, page_offset);
    u32 after = (u32)MIN((u64)m_code_limit - eip + 1, (u64)(0x1000 - page_offset));
    u32 start = m_io_start_cycles;
    bool repeated = poll.batch == m_poll_batch && poll.linear == linear && poll.port == port && poll.width == width &&
        poll.eflags == m_state.eflags && start > poll.start_cycles;

    for (int i = 0; repeated && i < I386_REG_COUNT; i++)
        repeated = poll.registers[i] == m_state.registers[i].value;

    u64 period = ((u64)(start - poll.start_cycles) << 8) + m_586_fraction - poll.fraction;
    poll.start_cycles = start;
    poll.fraction = m_586_fraction;

    if (!repeated)
    {
        poll.batch = m_poll_batch;
        poll.linear = linear;
        poll.port = port;
        poll.width = (u8)width;
        poll.eflags = m_state.eflags;
        poll.code_size = 0;

        for (int i = 0; i < I386_REG_COUNT; i++)
            poll.registers[i] = m_state.registers[i].value;

        return;
    }

    if (context.end_batch || m_step.end_batch || m_step_slow || m_debugger_io_breaks ||
        (m_state.eflags & (I386_FLAG_TF | I386_FLAG_RF)) != 0 || m_state.interrupt_shadow_steps != 0 ||
        !IsValidPointer(context.poll_port))
        return;

    u32 idle = context.poll_port(context.synchronize_context, port, width);
    idle = start < m_poll_budget ? MIN(idle, m_poll_budget - 1 - start) : 0;
    u32 count = idle != 0 ? (u32)((((u64)idle << 8) + 255 - m_586_fraction) / period) : 0;

    if (count == 0)
        return;

    // The previous read must have run this same code
    u32 back = MIN(before, (u32)(I386_POLL_CODE_SIZE / 3));
    u32 code_eip = eip - back;
    u32 code_size = MIN(back + after, (u32)I386_POLL_CODE_SIZE);
    u8 buffer[I386_POLL_CODE_SIZE];
    const u8* code = buffer;

    if (eip - m_code_window_eip < m_code_window_size)
        code = m_code_window + (eip - m_code_window_eip) - back;
    else
    {
        u32 physical = 0;

        if (!TranslateCurrentPassive(linear - back, physical))
            return;

        for (u32 i = 0; i < code_size; i++)
        {
            if (!m_memory->TryPeekPhysical(physical + i, buffer[i]))
                return;
        }
    }

    bool same_code = poll.code_eip == code_eip && poll.code_size == code_size && memcmp(poll.code, code, code_size) == 0;

    if (!same_code)
    {
        poll.code_eip = code_eip;
        poll.code_size = code_size;
        memcpy(poll.code, code, code_size);
        return;
    }

    u32 steps = 0;

    if (!IsPollingLoop(port, steps))
        return;

    u64 skipped = count * period + m_586_fraction;
    u32 clocks = (u32)(skipped >> 8);
    m_step.clocks += clocks;
    m_586_fraction = (u32)skipped & 0xFF;
    m_poll_steps += count * steps;
    poll.start_cycles = start + clocks;
    poll.fraction = m_586_fraction;

    if (unlikely(m_debugger_io_checks))
        TracePoll(port, width, count, clocks);
}

// Runs the loop on the current registers: register operands only, no exit taken, one backward branch to the IN
bool I386::IsPollingLoop(u32 port, u32& steps)
{
    const PollState& poll = m_poll;
    u32 registers[I386_REG_COUNT];
    u32 eflags = m_state.eflags;
    u32 in_eip = m_instruction.start_eip;
    u32 eip = m_instruction.next_eip;
    bool default32 = m_default_size == 4;
    bool returned = false;

    for (int i = 0; i < I386_REG_COUNT; i++)
        registers[i] = m_state.registers[i].value;

    for (u32 count = 1; count <= k_i386_poll_max_instructions; count++)
    {
        u32 offset = eip - poll.code_eip;

        if (offset >= poll.code_size)
            return false;

        InstructionContext c;
        m_passive_bytes = poll.code + offset;
        m_passive_count = MIN(poll.code_size - offset, (u32)GT_I386_MAX_INSTRUCTION_LENGTH);
        m_passive_index = 0;

        if (!DecodeInstructionPassive(c, eip, default32) || c.lock || c.repeat != 0 || c.memory_operand)
            return false;

        if (returned && eip == in_eip)
        {
            bool dx = c.opcode == 0xEC || c.opcode == 0xED;

            if (c.two_byte || c.opcode != m_instruction.opcode || c.operand_size != m_instruction.operand_size ||
                (dx && (registers[I386_REG_EDX] & 0xFFFF) != port) || c.next_eip != m_instruction.next_eip ||
                (!dx && c.immediate != m_instruction.immediate))
                return false;

            steps = count;
            return true;
        }

        int width = c.operand_size * 8;
        u32 mask = width == 16 ? 0xFFFFU : 0xFFFFFFFFU;
        u8 opcode = c.opcode;
        u32 next = c.next_eip;
        u32 target = 0;
        int condition = -1;
        int operation = -1;
        int alu_width = width;
        int destination = -1;
        u32 source = 0;

        if (c.two_byte)
        {
            if (c.opcode2 < 0x80 || c.opcode2 > 0x8F)
                return false;

            condition = c.opcode2 & 15;
            target = (next + c.immediate) & mask;
        }
        else if (opcode >= 0x70 && opcode <= 0x7F)
        {
            condition = opcode & 15;
            target = (next + (u32)(s32)(s8)c.immediate) & mask;
        }
        else if (opcode == 0xEB || opcode == 0xE9)
        {
            condition = 16;
            target = (next + (opcode == 0xEB ? (u32)(s32)(s8)c.immediate : c.immediate)) & mask;
        }
        else if (opcode == 0x90)
        {
        }
        else if (opcode >= 0xB0 && opcode <= 0xBF)
        {
            // MOV r,imm
            if (opcode < 0xB8)
                SetPollRegister(registers, opcode & 7, 8, c.immediate);
            else
                SetPollRegister(registers, opcode & 7, width, c.immediate);
        }
        else if ((opcode == 0x88 || opcode == 0x89 || opcode == 0x8A || opcode == 0x8B) && (c.modrm >> 6) == 3)
        {
            // MOV between registers
            int move_width = (opcode & 1) == 0 ? 8 : width;
            int to = (opcode & 2) == 0 ? c.rm : c.reg;
            int from = (opcode & 2) == 0 ? c.reg : c.rm;
            SetPollRegister(registers, to, move_width, GetPollRegister(registers, from, move_width));
        }
        else if (opcode == 0xA8 || opcode == 0xA9)
        {
            operation = 8;
            alu_width = opcode == 0xA8 ? 8 : width;
            destination = I386_REG_EAX;
            source = c.immediate;
        }
        else if (opcode < 0x40 && (opcode & 7) >= 4 && (opcode & 7) <= 5)
        {
            // OR, AND, XOR and CMP of the accumulator with an immediate
            operation = opcode >> 3;
            alu_width = (opcode & 1) == 0 ? 8 : width;
            destination = I386_REG_EAX;
            source = c.immediate;
        }
        else if (opcode < 0x40 && (opcode & 7) <= 3 && (c.modrm >> 6) == 3)
        {
            // OR, AND, XOR and CMP between registers
            operation = opcode >> 3;
            alu_width = (opcode & 1) == 0 ? 8 : width;
            destination = (opcode & 2) == 0 ? c.rm : c.reg;
            source = GetPollRegister(registers, (opcode & 2) == 0 ? c.reg : c.rm, alu_width);
        }
        else if ((opcode == 0x84 || opcode == 0x85) && (c.modrm >> 6) == 3)
        {
            operation = 8;
            alu_width = opcode == 0x84 ? 8 : width;
            destination = c.rm;
            source = GetPollRegister(registers, c.reg, alu_width);
        }
        else if ((opcode >= 0x80 && opcode <= 0x83) && (c.modrm >> 6) == 3)
        {
            operation = c.reg;
            alu_width = opcode == 0x80 || opcode == 0x82 ? 8 : width;
            destination = c.rm;
            source = opcode == 0x83 ? (u32)(s32)(s8)c.immediate : c.immediate;
        }
        else if ((opcode == 0xF6 || opcode == 0xF7) && c.reg == 0 && (c.modrm >> 6) == 3)
        {
            operation = 8;
            alu_width = opcode == 0xF6 ? 8 : width;
            destination = c.rm;
            source = c.immediate;
        }
        else
            return false;

        if (operation >= 0)
        {
            // OR, AND, XOR, CMP and TEST, whose condition flags are all defined
            if (operation != 1 && operation != 4 && operation != 6 && operation != 7 && operation != 8)
                return false;

            u32 width_mask = alu_width == 8 ? 0xFFU : alu_width == 16 ? 0xFFFFU : 0xFFFFFFFFU;
            u32 sign = alu_width == 8 ? 0x80U : alu_width == 16 ? 0x8000U : 0x80000000U;
            u32 a = GetPollRegister(registers, destination, alu_width);
            u32 b = source & width_mask;
            u32 result = 0;

            eflags &= ~(I386_FLAG_CF | I386_FLAG_PF | I386_FLAG_ZF | I386_FLAG_SF | I386_FLAG_OF);

            if (operation == 7)
            {
                result = (a - b) & width_mask;

                if (a < b)
                    eflags |= I386_FLAG_CF;

                if (((a ^ b) & (a ^ result) & sign) != 0)
                    eflags |= I386_FLAG_OF;
            }
            else
            {
                result = operation == 1 ? (a | b) : operation == 6 ? (a ^ b) : (a & b);

                if (operation != 8)
                    SetPollRegister(registers, destination, alu_width, result);
            }

            eflags |= k_szp_flags[result & 0xFF] & I386_FLAG_PF;

            if (result == 0)
                eflags |= I386_FLAG_ZF;

            if ((result & sign) != 0)
                eflags |= I386_FLAG_SF;
        }

        if (condition >= 0)
        {
            bool taken = condition == 16 || EvaluateCondition(eflags, condition);
            bool backward = target <= c.start_eip;

            if (taken && backward && !returned && target <= in_eip)
            {
                returned = true;
                next = target;
            }
            else if (taken || backward)
                return false;
        }

        eip = next;
    }

    return false;
}

bool I386::Halted() const
{
    return m_state.halted;
}

bool I386::Shutdown() const
{
    return m_state.shutdown;
}

bool I386::CanAcceptMaskableInterrupt() const
{
    return !m_state.shutdown && (m_state.eflags & I386_FLAG_IF) != 0 && m_state.interrupt_shadow == I386_SHADOW_NONE;
}

bool I386::CanAcceptNMI() const
{
    return !m_state.shutdown && !m_state.nmi_blocked && m_state.interrupt_shadow != I386_SHADOW_MOV_SS;
}

u32 I386::EnterExternalInterrupt(u8 vector, GT_Bus_Access_Context& context, int line)
{
    SetBusContext(context);
    m_io_start_cycles = 0;
    m_state.halted = false;

    // An interrupted REP restarts with RF set, so its instruction breakpoint doesn't hit again
    if (m_state.repeat.active)
        m_state.eflags |= I386_FLAG_RF;

    m_state.repeat.active = false;
    m_state.last_exception_vector = vector;

    u64 clocks = k_i386_real_interrupt_entry_clocks;

    // The PICs' two locked acknowledge cycles come before the gate, an NMI has none
    if (line >= 0)
        m_bus_fraction += (s32)m_bus.acknowledge;

    // The debugger sees which IRQ line supplied the vector
    m_external_line = line;
    bool entered = EnterInterrupt(vector, m_state.eip, context, false, false, 0, false, true, &clocks);
    m_external_line = -1;

    if (entered)
    {
        AddBusInterrupt(clocks, false);

        // The 486 counts INT+11 for an external interrupt and INT+3 for NMI
        if (m_i486_timing)
        {
            clocks += line >= 0 ? 11 : 3;
            m_486_written = 0;
            m_586_pair = 0;
        }

        return (u32)clocks;
    }

    if (m_exception.pending)
    {
        I386_Pending_Exception exception = m_exception;
        memset(&m_exception, 0, sizeof(m_exception));

        I386_Run_Result result = {};
        result.cycles = clocks;
        result.instruction_completed = true;
        result.exception_vector = 0xFF;

        DeliverException(exception, m_state.eip, context, result);
        return (u32)result.cycles;
    }
    else
    {
        if (unlikely(m_trace_logger->IsEventEnabled(TRACE_CPU_INTERRUPT, TRACE_CPU_INTERRUPT_SHUTDOWN)))
            TraceCPUEvent(TRACE_CPU_INTERRUPT_SHUTDOWN, 0, 0, m_state.cr2, m_state.registers[I386_REG_ESP].value);

        m_state.shutdown = true;
    }

    return (u32)clocks;
}

u32 I386::EnterNMI(GT_Bus_Access_Context& context)
{
    u32 clocks = EnterExternalInterrupt(k_i386_nmi_vector, context);
    m_state.nmi_blocked = true;
    return clocks;
}

void I386::CopyState(I386_State& state) const
{
    state = m_state;
}

// Moving CS:EIP away from a stop forgets it, so the old stop address hits normally when reached again
bool I386::SetState(const I386_State& state)
{
    bool moved = state.eip != m_state.eip ||
        state.segments[I386_SEGMENT_CS].selector != m_state.segments[I386_SEGMENT_CS].selector ||
        state.segments[I386_SEGMENT_CS].base != m_state.segments[I386_SEGMENT_CS].base;
    bool repeat = m_state.repeat.active;

    m_state = state;
    UpdateExecutionMode();
    SanitizeState();
    FlushTLB();
    UpdateBusTiming();

    if (moved || repeat != m_state.repeat.active)
        m_prefetch_state = I386_PREFETCH_EMPTY;

    if (moved)
        ClearBreakpointHit();

    return true;
}

void I386::SaveState(std::ostream& stream)
{
    StateSerializer serializer(stream);
    Serialize(serializer, GT_SAVESTATE_VERSION);
}

void I386::LoadState(std::istream& stream, int version)
{
    StateSerializer serializer(stream);
    m_bus_components = 0;
    Serialize(serializer, version);
    m_state.cr0 = (m_state.cr0 & m_cr0_writable) | m_cr0_fixed;
    SanitizeState();
}

void I386::SerializeSegment(StateSerializer& serializer, I386_Segment& segment)
{
    G_SERIALIZE(serializer, segment.selector);
    G_SERIALIZE(serializer, segment.attributes);
    G_SERIALIZE(serializer, segment.base);
    G_SERIALIZE(serializer, segment.limit);
    G_SERIALIZE(serializer, segment.dpl);
}

void I386::SerializeDescriptorTable(StateSerializer& serializer, I386_Descriptor_Table& table)
{
    G_SERIALIZE(serializer, table.base);
    G_SERIALIZE(serializer, table.limit);
}

void I386::Serialize(StateSerializer& serializer, int version)
{
    for (int i = 0; i < I386_REG_COUNT; i++)
        G_SERIALIZE(serializer, m_state.registers[i].value);

    G_SERIALIZE(serializer, m_state.eip);
    G_SERIALIZE(serializer, m_state.eflags);

    for (int i = 0; i < I386_SEGMENT_COUNT; i++)
        SerializeSegment(serializer, m_state.segments[i]);

    SerializeDescriptorTable(serializer, m_state.gdtr);
    SerializeDescriptorTable(serializer, m_state.idtr);
    SerializeSegment(serializer, m_state.ldtr);
    SerializeSegment(serializer, m_state.task_register);
    G_SERIALIZE(serializer, m_state.cr0);
    G_SERIALIZE(serializer, m_state.cr2);
    G_SERIALIZE(serializer, m_state.cr3);
    G_SERIALIZE_ARRAY(serializer, m_state.debug_registers, 8);
    G_SERIALIZE_ARRAY(serializer, m_state.test_registers, 2);
    G_SERIALIZE(serializer, m_state.current_privilege_level);
    G_SERIALIZE(serializer, m_state.interrupt_shadow);
    G_SERIALIZE(serializer, m_state.interrupt_shadow_steps);
    G_SERIALIZE(serializer, m_state.last_exception_vector);
    G_SERIALIZE(serializer, m_state.halted);
    G_SERIALIZE(serializer, m_state.shutdown);
    G_SERIALIZE(serializer, m_state.nmi_blocked);
    G_SERIALIZE(serializer, m_state.repeat.active);
    G_SERIALIZE(serializer, m_state.repeat.start_eip);
    G_SERIALIZE(serializer, m_state.repeat.next_eip);
    G_SERIALIZE(serializer, m_state.repeat.opcode);
    G_SERIALIZE(serializer, m_state.repeat.operand_size);
    G_SERIALIZE(serializer, m_state.repeat.address_size);
    G_SERIALIZE(serializer, m_state.repeat.repeat);
    G_SERIALIZE(serializer, m_state.repeat.segment_override);

    if (version >= GT_SAVESTATE_TLB_VERSION)
    {
        for (int i = 0; i < I386_TLB_SIZE; i++)
        {
            G_SERIALIZE(serializer, m_tlb[i].linear_page);
            G_SERIALIZE(serializer, m_tlb[i].physical_page);
            G_SERIALIZE(serializer, m_tlb[i].flags);
        }
    }

    for (int i = 0; i < I386_TLB_TEST_SIZE; i++)
    {
        G_SERIALIZE(serializer, m_tlb_test[i].linear_page);
        G_SERIALIZE(serializer, m_tlb_test[i].physical_page);
        G_SERIALIZE(serializer, m_tlb_test[i].flags);
    }

    G_SERIALIZE_ARRAY(serializer, m_tlb_test_plru, I386_TLB_TEST_SETS);

    // Earlier states hold the 32 entries and the tree of the old organization, which are the test array's, and the
    // table takes their translations
    if (version < GT_SAVESTATE_TLB_VERSION)
    {
        memset(m_tlb, 0, sizeof(m_tlb));

        for (int i = 0; i < I386_TLB_TEST_SIZE; i++)
        {
            if ((m_tlb_test[i].flags & k_i386_tlb_valid) != 0)
                GetTLBEntry(m_tlb_test[i].linear_page) = m_tlb_test[i];
        }
    }
    G_SERIALIZE(serializer, m_bus_queue);
    G_SERIALIZE(serializer, m_bus_row);
    G_SERIALIZE(serializer, m_bus_fraction);
    G_SERIALIZE_ARRAY(serializer, m_cache_test_registers, 3);
    G_SERIALIZE(serializer, m_486_written);

    if (version >= GT_SAVESTATE_LINES_VERSION)
        G_SERIALIZE_ARRAY(serializer, m_bus_lines, m_bus_line_mask + 1);
    else
        memset(m_bus_lines, 0xFF, sizeof(m_bus_lines));

    if (m_i586)
    {
        G_SERIALIZE(serializer, m_state.cr4);
        G_SERIALIZE(serializer, m_tsc_offset);
        G_SERIALIZE_ARRAY(serializer, m_msrs, I386_MSR_COUNT);
        G_SERIALIZE(serializer, m_586_pair);
        G_SERIALIZE(serializer, m_586_fraction);

        u64 fpu_free = m_586_fpu_free + m_tsc_offset;
        G_SERIALIZE(serializer, fpu_free);

        if (serializer.IsLoading())
        {
            u64 now = GetTimeStamp() - m_tsc_offset;
            m_586_fpu_free = fpu_free - m_tsc_offset;

            if (m_586_fpu_free > now && m_586_fpu_free - now > k_i586_fpu_busy)
                m_586_fpu_free = 0;
        }
    }

    if (m_i686)
        G_SERIALIZE_ARRAY(serializer, m_686_msrs, I686_MSR_COUNT);

    SerializePrefetch(serializer, version);
}

void I386::SanitizeState()
{
    m_bus_queue = MIN(m_bus_queue, k_i386_bus_queue);
    m_bus_fraction &= 0xFFFF;
    m_state.eflags |= I386_FLAG_FIXED;
    m_state.current_privilege_level &= 3;
    m_state.cr4 = m_state.cr4 & m_cr4_writable;

    if (m_state.interrupt_shadow > I386_SHADOW_MOV_SS)
        m_state.interrupt_shadow = I386_SHADOW_NONE;

    m_state.interrupt_shadow_steps = MIN(m_state.interrupt_shadow_steps, (u8)2);
    m_external_event = false;

    m_debug_data_breakpoints = 0;
    m_step = {};
    m_step_exception = {};
    ResetVBlankWatch();

#if !defined(GT_DISABLE_DYNAREC)
    m_dynarec_epoch++;
#endif

    memset(&m_exception, 0, sizeof(m_exception));
    memset(&m_string, 0, sizeof(m_string));
    memset(&m_instruction, 0, sizeof(m_instruction));

    if (m_state.repeat.active)
    {
        if (m_state.repeat.operand_size != 4)
            m_state.repeat.operand_size = 2;

        if (m_state.repeat.address_size != 4)
            m_state.repeat.address_size = 2;

        if (m_state.repeat.segment_override >= I386_SEGMENT_COUNT)
            m_state.repeat.segment_override = 0xFF;

        m_instruction.start_eip = m_state.repeat.start_eip;
        m_instruction.next_eip = m_state.repeat.next_eip;
        m_instruction.opcode = m_state.repeat.opcode;
        m_instruction.operand_size = m_state.repeat.operand_size;
        m_instruction.address_size = m_state.repeat.address_size;
        m_instruction.repeat = m_state.repeat.repeat;
        m_instruction.segment_override = m_state.repeat.segment_override;
    }

#if defined(GT_TESTS)
    // A restored REP continuation has no fetched bytes to report until the next decode
    m_instruction_restored = m_state.repeat.active;
#endif
    m_fetch_remaining = 0;
    m_address_clocks = 0;
    CloseCodeWindow();

    // Host pages stay NULL until first use, and the valid entries are the fills a flush clears
    u8 flags = k_i386_tlb_valid | k_i386_tlb_user | k_i386_tlb_writable | k_i386_tlb_dirty | k_i386_tlb_pwt |
        k_i386_tlb_pcd;
    m_tlb_fill_count = 0;
    m_tlb_kernel_count = 0;

    for (int i = 0; i < I386_TLB_SIZE; i++)
    {
        TLBEntry& entry = m_tlb[i];
        entry.linear_page &= 0xFFFFF000U;
        entry.physical_page &= 0xFFFFF000U;
        entry.flags &= flags;
        InitPointer(entry.read_page);
        InitPointer(entry.write_page);

        if ((entry.flags & k_i386_tlb_valid) != 0 && ((entry.linear_page >> 12) & (I386_TLB_SIZE - 1)) != (u32)i)
            entry.flags = 0;

        if ((entry.flags & k_i386_tlb_valid) != 0)
            m_tlb_fills[m_tlb_fill_count++] = (u16)i;
    }

    for (int i = 0; i < I386_TLB_TEST_SIZE; i++)
    {
        m_tlb_test[i].linear_page &= 0xFFFFF000U;
        m_tlb_test[i].physical_page &= 0xFFFFF000U;
        m_tlb_test[i].flags &= flags;
        InitPointer(m_tlb_test[i].read_page);
        InitPointer(m_tlb_test[i].write_page);
    }

    for (int set = 0; set < I386_TLB_TEST_SETS; set++)
        m_tlb_test_plru[set] &= 7;

    u8 privilege = m_state.current_privilege_level;

    InitPointer(m_bus_context);
    UpdateMemoryMode();
    UpdateExecutionMode();

    // CPL differs from the CS RPL between setting PE and the far jump
    if (m_state.execution_mode == I386_MODE_PROTECTED)
    {
        m_state.current_privilege_level = privilege;
        UpdateUserMode();
    }

    UpdateWriteProtect();
    UpdateAlignmentCheck();

    if (m_state.repeat.active)
        PrepareString();

    UpdateDebugState();
}

u8 I386::GetLastExceptionVector() const
{
    return m_state.last_exception_vector;
}

// Only exceptions the CPU raised, unlike the last vector in the state, which interrupts also update
const I386_Exception_Info& I386::GetLastException() const
{
    return m_last_exception;
}

#if defined(GT_TESTS)
bool I386::CopyDecodeState(I386_Decode_State& state)
{
    u8 bytes[GT_I386_MAX_INSTRUCTION_LENGTH];
    u32 length = m_instruction_restored ? 0 : m_instruction.next_eip - m_instruction.start_eip;
    u32 linear = m_state.segments[I386_SEGMENT_CS].base + m_instruction.start_eip;
    length = MIN(length, (u32)GT_I386_MAX_INSTRUCTION_LENGTH);

    for (u32 i = 0; i < length; i++)
    {
        if (!TryPeekLinear(linear + i, bytes[i]))
        {
            length = i;
            break;
        }
    }

    // The default size is recovered from the decoded size and the prefixes actually present
    bool operand_override = false;

    for (u32 i = 0; i < length && I386IsPrefixByte(bytes[i]); i++)
        operand_override = operand_override || bytes[i] == 0x66;

    bool default32 = (m_instruction.operand_size == 4) != operand_override;
    InstructionContext decoded;

    m_passive_bytes = bytes;
    m_passive_count = length;
    m_passive_index = 0;

    if (length == 0 || !DecodeInstructionPassive(decoded, m_instruction.start_eip, default32))
    {
        // Partially decoded instruction: report the prefix and opcode state of the execution context
        decoded = m_instruction;
        decoded.memory_operand = false;
        decoded.immediate = 0;
        decoded.immediate2 = 0;
    }
    else if (decoded.memory_operand)
    {
        decoded.effective_offset = m_instruction.effective_offset;
        decoded.segment = m_instruction.segment;
    }

    decoded.start_eip = m_instruction.start_eip;
    decoded.next_eip = m_instruction.next_eip;

    FillDecodeState(decoded, bytes, length, state);
    return state.length != 0;
}
#endif

void I386::SetCPU(const GT_Machine_CPU_Info& info)
{
    bool i486 = info.family >= 4;
    bool i586 = info.family >= 5;
    bool i686 = info.family >= 6;
    u32 line_mask = info.cache_kb != 0 ? (u32)info.cache_kb * 64 - 1 : I386_BUS_LINES / 2 - 1;

    // Compiled blocks keep the code lines' tags and the multiplier's clocks
    if ((i486 != m_i486) || (i586 != m_i586) || (i686 != m_i686) || (info.mmx != m_mmx) ||
        (line_mask != m_bus_line_mask) || (info.fast_imul != m_fast_imul) || (info.cpuid != m_cpuid))
    {
#if !defined(GT_DISABLE_DYNAREC)
        FlushDynarec();
#endif
        ClearDisassemblerRecords();
    }

    m_i486 = i486;
    m_i586 = i586;
    m_i686 = i686;
    m_mmx = info.mmx;
    m_i486_timing = i486;
    m_i586_timing = i586;
    m_port_clocks = !m_i486_timing ? &k_i386_port_clocks : i586 ? &k_i586_port_clocks : info.bus_ratio == 2 ?
        &k_i486dx2_port_clocks : &k_i486_port_clocks;
    m_reset_edx = info.reset_edx;
    m_cr0_fixed = info.cr0_fixed;
    m_cr0_writable = i486 ? 0xE005002FU : 0x8000001FU;
    m_cr4_writable = i586 ? k_i386_cr4_writable | (info.mmx ? k_i386_cr4_pce : 0) : 0;
    m_eflags_ac = i486 ? I386_FLAG_AC : 0;
    m_eflags_extra = m_eflags_ac | (info.cpuid ? I386_FLAG_ID : 0);
    m_cpuid = info.cpuid;
    m_cpuid_features = i586 ? 0x000001B0 | (info.mmx ? 0x00800000 : 0) | (i686 ? 0x00009000 : 0) : 0;
    m_fast_imul = info.fast_imul;
    m_bus_line_mask = line_mask;
    UpdatePrefetchQueue();
}

void I386::SetFPU(X87* fpu)
{
    m_x87 = fpu;
}

// A board that takes ERROR# to an IRQ, as the AT does, keeps it from the CPU unless a 486 sets CR0.NE
void I386::SetFPUErrorCallback(void* context, I386_FPU_Error_Fn callback)
{
    m_fpu_error_context = context;
    m_fpu_error_callback = callback;
}

void I386::SetTraceLogger(TraceLogger* trace_logger)
{
    m_trace_logger = TraceLogger::Resolve(trace_logger);
}

void I386::SetProfiler(Profiler* profiler)
{
    m_profiler = profiler;
}

void I386::SetRealModeSegment(I386_Segment_Register segment, u16 selector)
{
    I386_Segment& state = m_state.segments[segment];
    state.selector = selector;
    state.base = (u32)selector << 4;
    state.limit = 0xFFFF;
    state.dpl = 0;
    state.attributes = I386_SEGMENT_PRESENT | I386_SEGMENT_READABLE;

    if (segment == I386_SEGMENT_CS)
        state.attributes |= I386_SEGMENT_EXECUTABLE;
    else
        state.attributes |= I386_SEGMENT_WRITABLE;

    UpdateSegmentFastPaths(state);
}

void I386::SetVM86Segment(I386_Segment_Register segment, u16 selector)
{
    SetRealModeSegment(segment, selector);
    m_state.segments[segment].attributes &= ~(I386_SEGMENT_TYPE_MASK | I386_SEGMENT_ACCESSED);
    m_state.segments[segment].attributes |= I386_SEGMENT_SYSTEM | (2U << I386_SEGMENT_TYPE_SHIFT);
    m_state.segments[segment].dpl = 3;
    UpdateSegmentFastPaths(m_state.segments[segment]);
}

// A real mode CS load only sets the selector and base, so the cached limit, access rights and D/B stay
// A direct far JMP also rewrites the access rights to present, DPL 0, system type 2, keeping G and D/B
// Accesses read type 2 as writable data, so code that sets PE without a far jump can still write through CS
void I386::LoadRealCodeSegment(u16 selector, bool direct_jump)
{
    I386_Segment& state = m_state.segments[I386_SEGMENT_CS];
    state.selector = selector;
    state.base = (u32)selector << 4;

    if (direct_jump)
    {
        state.attributes = (state.attributes & (I386_SEGMENT_GRANULAR | I386_SEGMENT_DEFAULT_32)) |
            I386_SEGMENT_PRESENT | I386_SEGMENT_SYSTEM | I386_SEGMENT_READABLE | I386_SEGMENT_WRITABLE |
            (2U << I386_SEGMENT_TYPE_SHIFT);
        state.dpl = 0;
    }

    UpdateSegmentFastPaths();
}

void I386::UpdateExecutionMode()
{
    if ((m_state.eflags & I386_FLAG_VM) != 0)
    {
        m_state.execution_mode = I386_MODE_VM86;
        m_state.current_privilege_level = 3;
    }
    else if ((m_state.cr0 & 1) != 0)
    {
        m_state.execution_mode = I386_MODE_PROTECTED;
        m_state.current_privilege_level = m_state.segments[I386_SEGMENT_CS].selector & 3;
    }
    else
    {
        m_state.execution_mode = I386_MODE_REAL;
        m_state.current_privilege_level = 0;
    }

    UpdateUserMode();
    UpdateSegmentFastPaths();
}

bool I386::CheckInstructionBreakpoint()
{
    u32 linear = m_state.segments[I386_SEGMENT_CS].base + m_instruction.start_eip;
    u8 matches = 0;

    for (int i = 0; i < 4; i++)
    {
        u32 enable = (m_state.debug_registers[7] >> (i * 2)) & 3;
        u32 operation = (m_state.debug_registers[7] >> (16 + i * 4)) & 3;

        if (enable != 0 && operation == 0 && m_state.debug_registers[i] == linear)
            matches |= 1U << i;
    }

    if (matches == 0)
        return true;

    m_state.debug_registers[6] |= matches;
    return RaiseException(1, I386_EXCEPTION_FAULT);
}

bool I386::LoadRealSegment(int segment, u16 selector)
{
    if (segment < 0 || segment >= I386_SEGMENT_COUNT)
        return RaiseException(6, I386_EXCEPTION_FAULT);

    if (m_state.execution_mode != I386_MODE_REAL)
    {
        SetRealModeSegment((I386_Segment_Register)segment, selector);
        return true;
    }

    // A real mode data segment load only sets the selector and base, so the cached limit and type stay
    // Unreal mode relies on it, and so does code that leaves protected mode with an expand-down stack
    I386_Segment& state = m_state.segments[segment];
    state.selector = selector;
    state.base = (u32)selector << 4;
    state.attributes |= I386_SEGMENT_PRESENT;
    UpdateSegmentFastPaths(state);
    return true;
}

bool I386::FarTransfer(u16 selector, u32 offset, int width, bool direct_jump)
{
    u32 target = width == 16 ? (u16)offset : offset;

    if (target > GetFarTransferLimit())
        return RaiseException(13, I386_EXCEPTION_FAULT, true, 0);

    if (m_state.execution_mode == I386_MODE_REAL)
        LoadRealCodeSegment(selector, direct_jump);
    else
        SetRealModeSegment(I386_SEGMENT_CS, selector);

    m_state.eip = target;
    m_state.repeat.active = false;
    return true;
}

bool I386::RaiseException(u8 vector, u8 exception_class, bool has_error_code, u32 error_code)
{
    if (m_exception.pending)
        return false;

    m_exception.pending = true;
    m_exception.has_error_code = has_error_code;
    m_exception.has_return_eip = false;
    m_exception.has_double_fault_eip = false;
    m_exception.vector = vector;
    m_exception.exception_class = exception_class;
    m_exception.error_code = (m_external_event && has_error_code && vector >= 10 && vector <= 13) ? error_code | 1 : error_code;
    m_exception.return_eip = 0;
    m_state.last_exception_vector = vector;
    return false;
}

bool I386::ResolveException(GT_Bus_Access_Context& context, I386_Run_Result& result)
{
    if (!m_exception.pending)
        return true;

    I386_Pending_Exception exception = m_exception;
    memset(&m_exception, 0, sizeof(m_exception));

    u32 return_eip = exception.has_return_eip ? exception.return_eip :
        exception.exception_class == I386_EXCEPTION_FAULT ? m_instruction.start_eip : m_instruction.next_eip;

    m_state.repeat.active = false;
    return DeliverException(exception, return_eip, context, result);
}

bool I386::CausesDoubleFault(u8 first, u8 second) const
{
    bool first_contributory = first == 0 || first == 9 || (first >= 10 && first <= 13);
    bool second_contributory = second == 0 || second == 9 || (second >= 10 && second <= 13);

    if (first == 14)
        return second_contributory || (m_i486 && second == 14);

    // Unlike Intel's table, a #PF while delivering #TS is a double fault on the 386, other contributory faults are not
    return first_contributory && (second_contributory || (!m_i486 && first == 10 && second == 14));
}

bool I386::DeliverException(const I386_Pending_Exception& exception, u32 return_eip,
    GT_Bus_Access_Context& context, I386_Run_Result& result)
{
    I386_Pending_Exception current = exception;
    u32 current_return_eip = return_eip;

    while (true)
    {
        // Every debug exception goes through the same microcode, which clears DR7.GD
        if (current.vector == 1)
            m_state.debug_registers[7] &= ~0x00002000U;

        u64 entry_clocks = k_i386_real_interrupt_entry_clocks;
        u16 return_cs = m_state.segments[I386_SEGMENT_CS].selector;

        if (unlikely(m_trace_logger->IsEventEnabled(TRACE_CPU_INTERRUPT, TRACE_CPU_INTERRUPT_RAISE)))
            TraceException(TRACE_CPU_INTERRUPT_RAISE, current, current_return_eip, 0xFF);

        bool ok = EnterInterrupt(current.vector, current_return_eip, context, false, current.has_error_code,
            current.error_code, current.exception_class == I386_EXCEPTION_FAULT, false, &entry_clocks, &result);

        result.cycles += entry_clocks;

        if (ok)
        {
            result.exception = true;
            result.exception_vector = current.vector;
            result.end_batch = !m_game_interrupts;
            m_state.last_exception_vector = current.vector;
            m_last_exception.valid = true;
            m_last_exception.vector = current.vector;
            m_last_exception.has_error_code = current.has_error_code;
            m_last_exception.error_code = current.error_code;
            m_last_exception.cs = return_cs;
            m_last_exception.eip = current_return_eip;
            return true;
        }

        if (!m_exception.pending)
        {
            if (unlikely(m_trace_logger->IsEventEnabled(TRACE_CPU_INTERRUPT, TRACE_CPU_INTERRUPT_SHUTDOWN)))
                TraceException(TRACE_CPU_INTERRUPT_SHUTDOWN, current, current_return_eip, 0xFF);

            m_state.shutdown = true;
            return false;
        }

        I386_Pending_Exception next = m_exception;
        memset(&m_exception, 0, sizeof(m_exception));

        // A #PF while delivering #PF shuts the 386 down instead of raising #DF
        if (current.vector == 8 || (!m_i486 && current.vector == 14 && next.vector == 14))
        {
            if (unlikely(m_trace_logger->IsEventEnabled(TRACE_CPU_INTERRUPT, TRACE_CPU_INTERRUPT_SHUTDOWN)))
                TraceException(TRACE_CPU_INTERRUPT_SHUTDOWN, current, current_return_eip, next.vector);

            m_state.shutdown = true;
            return false;
        }

        if (unlikely(m_trace_logger->IsEventEnabled(TRACE_CPU_INTERRUPT, TRACE_CPU_INTERRUPT_RAISE)))
            TraceException(TRACE_CPU_INTERRUPT_RAISE, current, current_return_eip, next.vector)->flags |=
                TRACE_CPU_FLAG_FAILED;

        if (CausesDoubleFault(current.vector, next.vector))
        {
            if (current.has_double_fault_eip)
                current_return_eip = current.double_fault_eip;

            memset(&current, 0, sizeof(current));
            current.pending = true;
            current.has_error_code = true;
            current.vector = 8;
            current.exception_class = I386_EXCEPTION_ABORT;
            current.error_code = 0;
        }
        else
        {
            current = next;

            if (next.has_return_eip)
                current_return_eip = next.return_eip;
        }
    }
}

#if !defined(GT_DISABLE_DISASSEMBLER)
static INLINE I386_Call_Type get_call_type(bool software, bool external)
{
    if (software)
        return I386_CALL_SOFTWARE_INTERRUPT;

    return external ? I386_CALL_HARDWARE_INTERRUPT : I386_CALL_EXCEPTION;
}
#endif

bool I386::EnterInterrupt(u8 vector, u32 return_eip, GT_Bus_Access_Context& context, bool software,
    bool has_error_code, u32 error_code, bool fault, bool external, u64* clocks, I386_Run_Result* run_result)
{
    m_prefetch_state = I386_PREFETCH_EMPTY;

    u16 return_cs = m_state.segments[I386_SEGMENT_CS].selector;
    u32 return_base = m_state.segments[I386_SEGMENT_CS].base;
#if !defined(GT_DISABLE_DISASSEMBLER)
    bool return_code32 = (m_state.segments[I386_SEGMENT_CS].attributes & I386_SEGMENT_DEFAULT_32) != 0;
#endif
    u32 source_eip = m_state.eip;

    if (unlikely(m_debugger_interrupt_checks))
        SaveTraceSource();

    if (m_state.execution_mode != I386_MODE_REAL)
    {
        bool previous_external = m_external_event;
        u32 saved_return_eip = return_eip;
        m_external_event = external;

        bool result = EnterProtectedInterrupt(vector, return_eip, context, software, has_error_code, error_code,
            fault, clocks, run_result, saved_return_eip);

        m_external_event = previous_external;

        if (result && IsValidPointer(run_result))
        {
            run_result->exception_return_cs = return_cs;
            run_result->exception_return_base = return_base;
            run_result->exception_source_eip = source_eip;
        }

#if !defined(GT_DISABLE_DISASSEMBLER)
        if (result)
            PushCallStack(return_cs, return_base, return_code32, source_eip, saved_return_eip,
                get_call_type(software, external), vector);
#endif

        if (result && unlikely(m_debugger_interrupt_checks))
            RecordDebuggerInterrupt(vector, software, external, return_base + source_eip, has_error_code, error_code);

        return result;
    }

    UNUSED(fault);

    if (m_i486_timing && IsValidPointer(clocks))
        *clocks = 26;

    u32 table_offset = (u32)vector * 4;

    if ((u64)table_offset + 3 > m_state.idtr.limit)
        return RaiseException(8, I386_EXCEPTION_ABORT);

    u32 address = m_state.idtr.base + table_offset;
    u32 physical = 0;

    if (!TranslateLinear(address, false, context, physical))
        return false;

    u16 new_ip = m_memory->Read16Physical(physical, context);
    u16 new_cs = m_memory->Read16Physical(physical + 2, context);

    if (!StackPushSized(m_state.eflags, 16, context))
        return false;

    if (!StackPushSized(m_state.segments[I386_SEGMENT_CS].selector, 16, context))
        return false;

    if (!StackPushSized(return_eip, 16, context))
        return false;

    m_state.eflags &= ~(I386_FLAG_IF | I386_FLAG_TF);
    LoadRealCodeSegment(new_cs, false);
    m_state.eip = new_ip;
    m_state.halted = false;

    if (IsValidPointer(run_result))
    {
        run_result->exception_return_cs = return_cs;
        run_result->exception_return_eip = (u16)return_eip;
        run_result->exception_return_base = return_base;
        run_result->exception_source_eip = source_eip;
    }

#if !defined(GT_DISABLE_DISASSEMBLER)
    PushCallStack(return_cs, return_base, return_code32, source_eip, (u16)return_eip, get_call_type(software, external),
        vector);
#endif

    if (unlikely(m_debugger_interrupt_checks))
        RecordDebuggerInterrupt(vector, software, external, return_base + source_eip, false, 0);

    return true;
}

void I386::TraceInstruction()
{
    const I386_Segment& code = m_state.segments[I386_SEGMENT_CS];
    u32 linear = code.base + m_state.eip;

    if (!m_trace_logger->IsCodeTraced(linear))
        return;

    GT_Trace_Entry* entry = m_trace_logger->BeginRaw(TRACE_CPU, 0, m_trace_logger->GetClocks());
    entry->cpu.linear = linear;
    entry->cpu.eip = m_state.eip;
    entry->cpu.eflags = m_state.eflags;
    entry->cpu.cs = code.selector;
    entry->cpu.ds = m_state.segments[I386_SEGMENT_DS].selector;
    entry->cpu.es = m_state.segments[I386_SEGMENT_ES].selector;
    entry->cpu.ss = m_state.segments[I386_SEGMENT_SS].selector;
    entry->cpu.fs = m_state.segments[I386_SEGMENT_FS].selector;
    entry->cpu.gs = m_state.segments[I386_SEGMENT_GS].selector;
    entry->cpu.mode = (u8)m_state.execution_mode;
    entry->cpu.cpl = m_state.current_privilege_level;
    entry->cpu.default32 = (code.attributes & I386_SEGMENT_DEFAULT_32) != 0 ? 1 : 0;
    entry->cpu.size = 0;

    for (int i = 0; i < I386_REG_COUNT; i++)
        entry->cpu.registers[i] = m_state.registers[i].value;

#if !defined(GT_DISABLE_DISASSEMBLER)
    const I386_Disassembler_Record* record = GetDisassemblerRecord(linear);

    if (IsValidPointer(record) && record->size > 0)
    {
        entry->cpu.size = (u8)MIN(record->size, GT_I386_MAX_INSTRUCTION_LENGTH);
        memcpy(entry->cpu.opcodes, record->opcodes, entry->cpu.size);
        return;
    }
#endif

    while (entry->cpu.size < GT_I386_MAX_INSTRUCTION_LENGTH &&
        TryPeekLinear(linear + entry->cpu.size, entry->cpu.opcodes[entry->cpu.size]))
        entry->cpu.size++;
}

void I386::TracePoll(u16 port, int width, u32 count, u32 cycles)
{
    if (!m_trace_logger->IsEventEnabled(TRACE_IO, TRACE_IO_POLL) || !m_trace_logger->IsPortTraced(port, TRACE_IO_POLL))
        return;

    GT_Trace_Entry* entry = m_trace_logger->Begin(TRACE_IO, TRACE_IO_POLL, GetTraceClocks());
    entry->io.value = GetRegister(I386_REG_EAX, width);
    entry->io.port = port;
    entry->io.size = (u8)(width >> 3);
    entry->io.count = count;
    entry->io.cycles = cycles;
}

bool I386::CopyDebugState(I386_Debug_State& state) const
{
    UpdateDebugState();
    state = m_debug_state;
    return true;
}

bool I386::GetDebugRegisterValue(const char* name, u32& value) const
{
    UpdateDebugState();

    if (strings_equal_ignore_case(name, "EAX"))
        value = m_debug_state.eax;
    else if (strings_equal_ignore_case(name, "EBX"))
        value = m_debug_state.ebx;
    else if (strings_equal_ignore_case(name, "ECX"))
        value = m_debug_state.ecx;
    else if (strings_equal_ignore_case(name, "EDX"))
        value = m_debug_state.edx;
    else if (strings_equal_ignore_case(name, "ESI"))
        value = m_debug_state.esi;
    else if (strings_equal_ignore_case(name, "EDI"))
        value = m_debug_state.edi;
    else if (strings_equal_ignore_case(name, "EBP"))
        value = m_debug_state.ebp;
    else if (strings_equal_ignore_case(name, "ESP"))
        value = m_debug_state.esp;
    else if (strings_equal_ignore_case(name, "EIP"))
        value = m_debug_state.eip;
    else if (strings_equal_ignore_case(name, "EFLAGS"))
        value = m_debug_state.eflags;
    else if (strings_equal_ignore_case(name, "CR0"))
        value = m_debug_state.cr0;
    else if (strings_equal_ignore_case(name, "CR2"))
        value = m_debug_state.cr2;
    else if (strings_equal_ignore_case(name, "CR3"))
        value = m_debug_state.cr3;
    else
        return GetDebugPartialRegisterValue(name, value);

    return true;
}

bool I386::GetDebugPartialRegisterValue(const char* name, u32& value) const
{
    for (int i = 0; i < I386_REG_COUNT; i++)
    {
        if (strings_equal_ignore_case(name, k_i386_reg16_names[i]))
        {
            value = m_state.registers[i].value & 0xFFFF;
            return true;
        }

        if (strings_equal_ignore_case(name, k_i386_reg8_names[i]))
        {
            value = (m_state.registers[i & 3].value >> (i < 4 ? 0 : 8)) & 0xFF;
            return true;
        }
    }

    for (int i = 0; i < I386_SEGMENT_COUNT; i++)
    {
        if (strings_equal_ignore_case(name, k_i386_sreg_names[i]))
        {
            value = m_state.segments[i].selector;
            return true;
        }
    }

    if (strings_equal_ignore_case(name, "IP"))
        value = m_state.eip & 0xFFFF;
    else if (strings_equal_ignore_case(name, "FLAGS"))
        value = m_state.eflags & 0xFFFF;
    else
        return false;

    return true;
}

void I386::UpdateDebugState() const
{
    memset(&m_debug_state, 0, sizeof(m_debug_state));

    m_debug_state.eax = m_state.registers[I386_REG_EAX].value;
    m_debug_state.ebx = m_state.registers[I386_REG_EBX].value;
    m_debug_state.ecx = m_state.registers[I386_REG_ECX].value;
    m_debug_state.edx = m_state.registers[I386_REG_EDX].value;
    m_debug_state.esi = m_state.registers[I386_REG_ESI].value;
    m_debug_state.edi = m_state.registers[I386_REG_EDI].value;
    m_debug_state.ebp = m_state.registers[I386_REG_EBP].value;
    m_debug_state.esp = m_state.registers[I386_REG_ESP].value;
    m_debug_state.eip = m_state.eip;
    m_debug_state.eflags = m_state.eflags;
    m_debug_state.cr0 = m_state.cr0;
    m_debug_state.cr2 = m_state.cr2;
    m_debug_state.cr3 = m_state.cr3;

    for (int i = 0; i < I386_SEGMENT_COUNT; i++)
    {
        m_debug_state.segment[i].selector = m_state.segments[i].selector;
        m_debug_state.segment[i].base = m_state.segments[i].base;
        m_debug_state.segment[i].limit = m_state.segments[i].limit;
        m_debug_state.segment[i].access = m_state.segments[i].attributes;
        m_debug_state.segment[i].dpl = m_state.segments[i].dpl;
        m_debug_state.segment[i].present = (m_state.segments[i].attributes & I386_SEGMENT_PRESENT) != 0;
    }
}

void I386::FillDecodeState(const InstructionContext& instruction, const u8* bytes, u32 length,
    I386_Decode_State& state) const
{
    memset(&state, 0, sizeof(state));

    state.start_eip = instruction.start_eip;
    state.next_eip = instruction.next_eip;
    state.length = (u8)length;
    memcpy(state.bytes, bytes, length);
    state.opcode = instruction.opcode;
    state.opcode2 = instruction.two_byte ? instruction.opcode2 : 0;
    state.operand_size = instruction.operand_size;
    state.address_size = instruction.address_size;
    state.repeat = instruction.repeat;
    state.two_byte = instruction.two_byte;
    state.lock = instruction.lock;
    state.segment_override = instruction.segment_override;

    // ModR/M is only reported when its byte was fetched
    u32 position = 0;

    while (position < length && I386IsPrefixByte(bytes[position]))
        position++;

    position += instruction.two_byte ? 2 : 1;

    state.has_modrm = length > position &&
        OPCodeHasModRM(instruction.two_byte, instruction.two_byte ? instruction.opcode2 : instruction.opcode);

    if (state.has_modrm)
    {
        state.modrm = instruction.modrm;
        state.mod = instruction.modrm >> 6;
        state.reg = instruction.reg;
        state.rm = instruction.rm;
        state.memory_operand = instruction.memory_operand;
        state.segment = instruction.memory_operand ? instruction.segment : (u8)I386_SEGMENT_DS;

        if (instruction.memory_operand)
        {
            state.displacement = instruction.displacement;
            state.effective_offset = instruction.effective_offset;
            state.has_sib = instruction.address_size == 4 && instruction.rm == 4;

            if (state.has_sib)
            {
                state.sib = instruction.sib;
                state.sib_scale = instruction.sib >> 6;
                state.sib_index = (instruction.sib >> 3) & 7;
                state.sib_base = instruction.sib & 7;
            }
        }
    }

    if (GetImmediateSize(state.two_byte, state.two_byte ? state.opcode2 : state.opcode, state.reg,
        state.operand_size, state.address_size) != 0)
        state.immediate = instruction.immediate;

    if (!state.two_byte && (state.opcode == 0xC8 || state.opcode == 0x9A || state.opcode == 0xEA))
        state.immediate2 = instruction.immediate2;
}
