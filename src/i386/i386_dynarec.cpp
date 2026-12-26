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
#include "i386_dynarec_emit.h"
#include "exec_memory.h"
#include "../common/profiler.h"
#include "../system/memory.h"

#if !defined(GT_DISABLE_DYNAREC)

static const u32 k_dynarec_none = 0xFFFFFFFFU;
static const u8 k_dynarec_counting = 0;
static const u8 k_dynarec_compiled = 1;
static const u8 k_dynarec_interpret = 2;
static const u8 k_dynarec_dead = 3;

// Where the dispatcher stands: inside a run of interpreted instructions, at a start that is counted, or where a block
// ran to its end, whose successor is hot already
static const u8 k_dynarec_entry_none = 0;
static const u8 k_dynarec_entry_count = 1;
static const u8 k_dynarec_entry_hot = 2;

static const u32 k_dynarec_block_bytes = 64;
static const u32 k_dynarec_max_watch_bytes = 512;
static const u32 k_dynarec_block_code = 64 * 1024;
static const u32 k_dynarec_min_code_size = 4 * 1024 * 1024;
static const u32 k_dynarec_bus_runs = GT_DYNAREC_MAX_BLOCKS * 4;
// Two per instruction of the longest block
static const u32 k_dynarec_max_bus_runs = 128;
static const u32 k_dynarec_sites = GT_DYNAREC_MAX_BLOCKS * 2;
static const u32 k_dynarec_max_sites = 64;
static const u32 k_dynarec_lives = GT_DYNAREC_MAX_BLOCKS * 2;
static const u32 k_dynarec_checks = GT_DYNAREC_MAX_BLOCKS * 4;
static const u32 k_dynarec_max_checks = 64;
static const u32 k_dynarec_incoming = GT_DYNAREC_MAX_BLOCKS * 4;
static const u32 k_dynarec_default_threshold = 8;
static const u32 k_dynarec_default_block_limit = 64;
static const u32 k_dynarec_frame_compiles = 500;
static const u32 k_dynarec_paged_compiles = 100;
static const u32 k_dynarec_paged_threshold = 64;
static const u32 k_dynarec_pressure_compiles = 100;
static const u32 k_dynarec_pressure_frames = 64;
static const u32 k_dynarec_pressure_threshold = 32;

// A RAM page whose code keeps being rewritten, or whose data is written very often through its checked path, runs in
// the interpreter for k_dynarec_cool_periods cooling periods, which gives it its fast writes back
// Each eviction doubles the next one, up to k_dynarec_max_backoff times, and each run of quiet periods with blocks as
// long as that cooling halves it again. The Pentium II, with more instructions per clock, is allowed twice the writes
static const u8 k_dynarec_hot_rewrites = 16;
static const u16 k_dynarec_hot_writes = 4096;
static const u16 k_dynarec_cool_periods = 8;
static const u8 k_dynarec_max_backoff = 7;
static const u64 k_dynarec_cool_period_clocks = 1 << 20;

// A page whose code a small write rewrote gets a map from a pool: a bit per rewritten byte (live), then a bit per live
// byte that a block of the page compiled as a constant (conflict). Blocks compiled over live bytes read those operands
// at run time or check the other bytes before their instruction, so later rewrites keep the blocks. A page that finds
// the pool full gets no live bytes
static const u32 k_dynarec_live_maps = 256;
static const u32 k_dynarec_live_words = 64;
static const u16 k_dynarec_live_none = 0xFFFF;

// A block watches its own bytes and the bytes of the transfer targets it timed when it was compiled
INLINE static const u8* GetDynarecWatchHost(const u8* host, u32 eip, u32 watch_eip)
{
    return host - (eip - watch_eip);
}

INLINE static u32 HashDynarecKey(const u8* host, u32 eip)
{
    u32 value = (u32)(uintptr_t)host ^ (eip * 0x9E3779B1U);
    return (value ^ (value >> 15)) & (GT_DYNAREC_MAX_BLOCKS - 1);
}

INLINE static u64 GetDynarecAlternateKey(const u8* host, u32 available)
{
    u32 count = MIN(available, 4U);
    u32 bytes = 0;

    for (u32 i = 0; i < count; i++)
        bytes |= (u32)host[i] << (i * 8);

    return k_dynarec_key_alternate | ((u64)(((bytes ^ count) * 0x9E3779B1U) >> 9) << 40);
}

void I386::EnableDynarec(bool enable)
{
    if (!enable && m_dynarec_enabled)
        FlushDynarec();

    m_dynarec_enabled = enable && !m_dynarec_failed;

    if (!m_dynarec_enabled || IsValidPointer(m_dynarec_memory))
        return;

    m_dynarec_memory = new ExecMemory();
    u32 code_size = GT_DYNAREC_CODE_SIZE;

    while (!m_dynarec_memory->Init(code_size) && (code_size > k_dynarec_min_code_size))
        code_size >>= 1;

    // Without executable memory the CPU stays in the interpreter, IsDynarecEnabled tells the frontend
    if (m_dynarec_memory->GetSize() == 0)
    {
        SafeDelete(m_dynarec_memory);
        m_dynarec_failed = true;
        m_dynarec_enabled = false;
        return;
    }

    DynarecEmitter::InitLightning();

    m_dynarec_blocks = new DynarecBlock[GT_DYNAREC_MAX_BLOCKS];
    m_dynarec_hash = new u32[GT_DYNAREC_MAX_BLOCKS];
    m_dynarec_bytes = new u8[GT_DYNAREC_MAX_BLOCKS * k_dynarec_block_bytes];
    m_dynarec_bus_runs = new DynarecBusRun[k_dynarec_bus_runs];
    m_dynarec_sites = new DynarecSite[k_dynarec_sites];
    m_dynarec_lives = new u16[k_dynarec_lives];
    m_dynarec_checks = new DynarecCheck[k_dynarec_checks];
    m_dynarec_incoming = new DynarecIncoming[k_dynarec_incoming];
    m_dynarec_region_generation = 0;

    // The entry function stays at the start of the code memory, flushes start after it
    DynarecEmitter emitter(this);
    u32 size = 0;
    u32 exit_offset = 0;
    u32 link_offset = 0;
    u32 page_offset = 0;

    m_dynarec_memory->BeginWrite();
    bool emitted = emitter.EmitEntry(m_dynarec_memory->GetWriteView(), k_dynarec_block_code, size, exit_offset, link_offset,
        page_offset);
    m_dynarec_memory->EndWrite(0, size);

    if (!emitted)
    {
        SafeDelete(m_dynarec_memory);
        m_dynarec_failed = true;
        m_dynarec_enabled = false;
        return;
    }

    m_dynarec_entry = (DynarecEntry)(void*)m_dynarec_memory->GetExecuteView();
    m_dynarec_exit = m_dynarec_memory->GetExecuteView() + exit_offset;
    m_dynarec_link = m_dynarec_memory->GetExecuteView() + link_offset;
    m_dynarec_page_link = m_dynarec_memory->GetExecuteView() + page_offset;
    m_dynarec_code_start = (size + 15) & ~15U;
    FlushDynarec();
}

bool I386::IsDynarecEnabled() const
{
    return m_dynarec_enabled;
}

void I386::BeginDynarecFrame()
{
    m_dynarec_frame_compiles = 0;
    m_dynarec_frame_limit = m_dynarec_pressure != 0 ? k_dynarec_pressure_compiles : k_dynarec_frame_compiles;

    if (m_dynarec_pressure != 0)
        m_dynarec_pressure--;
}

void I386::GetDynarecInfo(I386_Dynarec_Info& info) const
{
    info.available = !m_dynarec_failed;
    info.enabled = m_dynarec_enabled;
    info.blocks = m_dynarec_block_count;
    info.code_used = m_dynarec_code_used;
    info.code_size = IsValidPointer(m_dynarec_memory) ? m_dynarec_memory->GetSize() : 0;
    info.flushes = m_dynarec_flushes;
    info.invalidations = m_dynarec_invalidations;
}

// Test hooks: blocks compile after threshold lookups and hold at most block_limit instructions
void I386::SetDynarecTuning(u32 threshold, u32 block_limit)
{
    m_dynarec_threshold = threshold != 0 ? threshold : k_dynarec_default_threshold;
    m_dynarec_block_limit = block_limit != 0 ? block_limit : k_dynarec_default_block_limit;
    FlushDynarec();
}

// Drops every block and gives every RAM page its CPU write pointers back
void I386::FlushDynarec()
{
    if (!IsValidPointer(m_dynarec_blocks))
        return;

    for (u32 page = 0; page < m_dynarec_page_count; page++)
    {
        if (m_dynarec_page_blocks[page] != k_dynarec_none)
            m_memory->SetCodePage(page, false);

        m_dynarec_page_blocks[page] = k_dynarec_none;
        m_dynarec_page_granules[page * 2] = 0;
        m_dynarec_page_granules[page * 2 + 1] = 0;
    }

    memset(m_dynarec_hash, 0xFF, GT_DYNAREC_MAX_BLOCKS * sizeof(u32));
    m_dynarec_block_count = 0;
    m_dynarec_bytes_used = 0;
    m_dynarec_bus_runs_used = 0;
    m_dynarec_sites_used = 0;
    m_dynarec_lives_used = 0;
    m_dynarec_checks_used = 0;
    m_dynarec_incoming_used = 0;
    m_dynarec_code_used = m_dynarec_code_start;
    m_dynarec_link_block = k_dynarec_none;
    m_dynarec_flushes++;
}

// A new RAM, or a new bus class for a page RAM code can run from, drops every block and sizes the page tables for the
// RAM; other region changes only drop the blocks outside RAM
void I386::CheckDynarecMemory()
{
    if (likely(m_memory->GetRegionGeneration() == m_dynarec_region_generation))
        return;

    m_memory->PrepareCPUMap();
    const u8* bus = m_memory->GetCPUPageBus();

    if (m_memory->GetRAMGeneration() == m_dynarec_ram_generation && IsValidPointer(bus) &&
        (m_dynarec_page_bus_count == 0 || memcmp(m_dynarec_page_bus, bus, m_dynarec_page_bus_count) == 0))
    {
        m_dynarec_region_generation = m_memory->GetRegionGeneration();
        RemoveDynarecROMBlocks();
        return;
    }

    FlushDynarec();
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
    m_dynarec_live_maps_used = 0;

    m_dynarec_ram = m_memory->GetWorkingRAM();
    u32 page_count = IsValidPointer(m_dynarec_ram) ? (u32)(m_memory->GetWorkingRAMSize() >> 12) : 0;
    m_dynarec_page_count = page_count;
    m_dynarec_region_generation = m_memory->GetRegionGeneration();
    m_dynarec_ram_generation = m_memory->GetRAMGeneration();
    SafeDeleteArray(m_dynarec_page_bus);
    m_dynarec_page_bus_count = IsValidPointer(bus) ? MAX(page_count, 0x110U) : 0;

    if (m_dynarec_page_bus_count != 0)
    {
        m_dynarec_page_bus = new u8[m_dynarec_page_bus_count];
        memcpy(m_dynarec_page_bus, bus, m_dynarec_page_bus_count);
    }

    if (page_count == 0)
        return;

    m_dynarec_page_blocks = new u32[page_count];
    m_dynarec_page_granules = new u64[page_count * 2];
    m_dynarec_page_heat = new u8[page_count];
    m_dynarec_page_writes = new u16[page_count];
    m_dynarec_page_cool = new u16[page_count];
    m_dynarec_page_backoff = new u8[page_count];
    m_dynarec_page_quiet = new u16[page_count];
    m_dynarec_page_overlaps = new u8[page_count];
    m_dynarec_page_live = new u16[page_count];
    m_dynarec_live_maps = new u64[k_dynarec_live_maps * k_dynarec_live_words * 2];
    memset(m_dynarec_page_blocks, 0xFF, page_count * sizeof(u32));
    memset(m_dynarec_page_live, 0xFF, page_count * sizeof(u16));
    memset(m_dynarec_page_granules, 0, page_count * 2 * sizeof(u64));
    memset(m_dynarec_page_heat, 0, page_count);
    memset(m_dynarec_page_writes, 0, page_count * sizeof(u16));
    memset(m_dynarec_page_cool, 0, page_count * sizeof(u16));
    memset(m_dynarec_page_backoff, 0, page_count);
    memset(m_dynarec_page_quiet, 0, page_count * sizeof(u16));
    memset(m_dynarec_page_overlaps, 0, page_count);
}

// The block's compiled bound first, then near the end of the slice its exact time
template<int timing>
INLINE bool I386::FitsDynarecBlock(const DynarecBlock& block, u64 used, u32 budget) const
{
    if (timing == I386_TIMING_586 && m_game_blocks)
        return used < budget;

    if ((timing & I386_TIMING_BUS) == 0)
        return used + block.fit_clocks < budget;

    return used + block.fit_clocks + GetBusPending() < budget || (s64)used + GetDynarecFit(*block.fit) < (s64)budget;
}

// RunFor with translated blocks: the interpreter steps whatever no block covers, with the same loop condition,
// step epilogue and interrupt checks, so the slice ends at the same instruction as in RunFor
template<int timing, bool queued>
I386_Run_Result I386::RunDynarec(u32 cycle_budget, GT_Bus_Access_Context& context, bool nmi_pending, bool intr_pending)
{
    I386_Run_Result total = {};
    total.instruction_completed = true;
    total.exception_vector = 0xFF;

    SetBusContext(context);
    UpdateStepMode();
    CheckDynarecMemory();
    m_dynarec_link_block = k_dynarec_none;

    u64 clocks = 0;
    u32 steps = 0;
    bool completed = true;
    bool interrupt_pending = nmi_pending || intr_pending;
    u8 entry = k_dynarec_entry_count;

    m_dynarec_interrupt_pending = interrupt_pending;

    while (clocks + context.wait_cycles < cycle_budget)
    {
        if (likely(!m_step_slow && !m_state.repeat.active && (m_state.eflags & (I386_FLAG_TF | I386_FLAG_RF)) == 0))
        {
            DynarecBlock* block = NULL;
            m_dynarec_keep_entry = false;

            // With an interrupt pending, a block starts only where it isn't ready and no shadow is pending, and leaves
            // where the shadow or IF could change that. With none pending, nothing makes one ready and shadows run in
            // blocks. The instruction at EIP runs next unless the pending bus time ends the slice first
            if ((likely(!interrupt_pending) ||
                (m_state.interrupt_shadow_steps == 0 && !IsInterruptReady(nmi_pending, intr_pending))) &&
                (!queued || CanRunPrefetchBlock(m_state.eip)))
                block = FindDynarecBlock(entry, (timing & I386_TIMING_BUS) == 0 ||
                    clocks + context.wait_cycles + GetBusPending() < cycle_budget);

            // A flush in the lookup drops the pending link
            u32 link = m_dynarec_link_block;
            m_dynarec_link_block = k_dynarec_none;

            // The exit of the previous block that led here becomes a jump, into another code window through the stub
            // that checks and opens the window
            if (link != k_dynarec_none && IsValidPointer(block))
                LinkDynarecBlock(link, m_dynarec_link_slot, (u32)(block - m_dynarec_blocks), m_dynarec_link_flags,
                    m_code_window_eip != m_dynarec_link_window);

            if (IsValidPointer(block) && FitsDynarecBlock<timing>(*block, clocks + context.wait_cycles, cycle_budget) &&
                (likely(m_state.interrupt_shadow_steps == 0) || EnterDynarecShadow(*block)) &&
                (timing != I386_TIMING_586 || !Pairs586Entry(*block)))
            {
                m_dynarec_remaining = (u32)(cycle_budget - clocks - context.wait_cycles);
                m_dynarec_wait = context.wait_cycles;
                m_dynarec_start = (u32)clocks + context.wait_cycles;
                m_dynarec_clocks = 0;
                m_dynarec_steps = 0;
                m_dynarec_dirty = false;
                m_dynarec_current = (u32)(block - m_dynarec_blocks);
                m_step.instruction_completed = true;
                m_step.end_batch = false;
                m_step.exception = false;

                if (queued)
                    EnterPrefetchBlock(m_state.eip);

                u32 exit = m_dynarec_entry(this, block->code);
                u32 last = m_dynarec_current;

                clocks += m_dynarec_clocks;
                steps += m_dynarec_steps;
                completed = m_step.instruction_completed;
                entry = (exit & k_dynarec_exit_end) != 0 ? k_dynarec_entry_hot : k_dynarec_entry_count;

                if ((exit & k_dynarec_exit_link) != 0)
                {
                    m_dynarec_link_block = last;
                    m_dynarec_link_slot = (exit & k_dynarec_exit_learned) != 0 ? 2 : (exit & k_dynarec_exit_slot) != 0 ? 1 : 0;
                    m_dynarec_link_window = m_code_window_eip;
                    m_dynarec_link_flags = exit;
                }

                m_dynarec_current = k_dynarec_none;

                // The 486 has no m clocks
                if (timing != I386_TIMING_486 && timing != I386_TIMING_586 && (exit & k_dynarec_exit_transfer) != 0)
                {
                    u32 components = (timing & I386_TIMING_486) != 0 ? 0 : GetNextInstructionComponents();
                    clocks += components;

                    if ((timing & I386_TIMING_BUS) != 0 && (exit & k_dynarec_exit_prefetch) != 0)
                        m_bus_queue = MIN(m_bus_queue + components * m_bus_code_rate, k_i386_bus_queue);
                    else if ((timing & I386_TIMING_BUS) != 0 && ((timing & I386_TIMING_486) == 0 || m_bus_code_cost != 0))
                    {
                        // A taken transfer whose target the block couldn't see, as AddBusTransfer sets the queue
                        u32 add = 0;
                        u32 linear = m_state.segments[I386_SEGMENT_CS].base + m_state.eip;
                        m_bus_queue = GetBusTransferLevel(linear, components, add);
                        m_bus_fraction += (s32)add;
                        clocks += CarryBusTime();
                    }
                }

#if !defined(GT_DISABLE_DISASSEMBLER)
                if ((exit & k_dynarec_exit_return) != 0)
                    TrackReturn(true);
#endif

                // A block that left before its first instruction, whose bytes changed, ran nothing that could end the
                // batch: the block for the bytes there now runs next
                if (unlikely(m_dynarec_steps == 0))
                    continue;

                if (unlikely(m_step.end_batch || context.end_batch || m_state.halted || m_state.shutdown))
                {
                    if (m_step.exception)
                        CopyStepException(total);

                    total.end_batch = true;
                    break;
                }

                if (unlikely(interrupt_pending) && IsInterruptReady(nmi_pending, intr_pending))
                    break;

                continue;
            }

            if (queued)
                BufferPrefetch(m_state.eip);

            if (!RunFastStep<timing, queued>(total, context, clocks, steps, completed, interrupt_pending, nmi_pending, intr_pending,
                cycle_budget))
                break;

            // Instructions that follow an interpreted one in sequence belong to the block that starts before them.
            // An entry that couldn't start a block, out of the code window or at an instruction that must be
            // interpreted, moves on to the next instruction
            u8 next = m_state.eip != m_instruction.next_eip ? k_dynarec_entry_count : k_dynarec_entry_none;
            entry = m_dynarec_keep_entry ? MAX(entry, next) : next;
        }
        else
        {
            entry = k_dynarec_entry_count;
            m_dynarec_link_block = k_dynarec_none;
            total.cycles = clocks;
            total.steps = steps;
            total.instruction_completed = completed;

            if (queued)
                BufferPrefetch(m_state.eip);

            bool more = RunForSlowStep<queued>(total, cycle_budget, nmi_pending, intr_pending);

            clocks = total.cycles;
            steps = total.steps;
            completed = total.instruction_completed;

            if (!more)
                break;
        }
    }

    if (queued)
        BufferPrefetch(m_state.eip);

    m_dynarec_cool_clocks += clocks;

    if (unlikely(m_dynarec_cool_clocks >= k_dynarec_cool_period_clocks))
        CoolDynarecPages();

    total.cycles = clocks + ((timing & I386_TIMING_BUS) != 0 ? CarryBusTime() : 0);
    total.steps = steps + m_poll_steps;
    total.instruction_completed = completed;
    m_poll_steps = 0;
    m_poll_active = false;
    return total;
}

template I386_Run_Result I386::RunDynarec<I386_TIMING_386, false>(u32 cycle_budget, GT_Bus_Access_Context& context,
    bool nmi_pending, bool intr_pending);
template I386_Run_Result I386::RunDynarec<I386_TIMING_BUS, false>(u32 cycle_budget, GT_Bus_Access_Context& context,
    bool nmi_pending, bool intr_pending);
template I386_Run_Result I386::RunDynarec<I386_TIMING_486, false>(u32 cycle_budget, GT_Bus_Access_Context& context,
    bool nmi_pending, bool intr_pending);
template I386_Run_Result I386::RunDynarec<I386_TIMING_486_BUS, false>(u32 cycle_budget, GT_Bus_Access_Context& context,
    bool nmi_pending, bool intr_pending);
template I386_Run_Result I386::RunDynarec<I386_TIMING_586, false>(u32 cycle_budget, GT_Bus_Access_Context& context,
    bool nmi_pending, bool intr_pending);
template I386_Run_Result I386::RunDynarec<I386_TIMING_386, true>(u32 cycle_budget, GT_Bus_Access_Context& context,
    bool nmi_pending, bool intr_pending);
template I386_Run_Result I386::RunDynarec<I386_TIMING_BUS, true>(u32 cycle_budget, GT_Bus_Access_Context& context,
    bool nmi_pending, bool intr_pending);
template I386_Run_Result I386::RunDynarec<I386_TIMING_486, true>(u32 cycle_budget, GT_Bus_Access_Context& context,
    bool nmi_pending, bool intr_pending);
template I386_Run_Result I386::RunDynarec<I386_TIMING_486_BUS, true>(u32 cycle_budget, GT_Bus_Access_Context& context,
    bool nmi_pending, bool intr_pending);

// A block starts with a shadow pending only while no interrupt is pending. A helper first counts the shadow down
// itself, a first native without memory operands can't fall back, so it is counted here
INLINE bool I386::EnterDynarecShadow(const DynarecBlock& block)
{
    if (block.shadow_entry == k_dynarec_shadow_keep)
        return true;

    if (block.shadow_entry != k_dynarec_shadow_count || m_state.interrupt_shadow_steps != 1)
    {
        m_dynarec_keep_entry = true;
        return false;
    }

    CountInterruptShadow();
    return true;
}

// The block at CS:EIP when it is compiled, valid and inside the code window, which opens as StartInstruction opens it
// Entry points are counted and compiled once they get hot, successors of blocks that ran to their end right away
// fetch: the instruction at EIP runs next, as OpenCodeWindow takes it
INLINE I386::DynarecBlock* I386::FindDynarecBlock(u8 entry, bool fetch)
{
    u32 eip = m_state.eip;

    if (unlikely(eip - m_code_window_eip >= m_code_window_size))
        OpenCodeWindow(eip, fetch);

    u32 offset = eip - m_code_window_eip;

    if (unlikely(offset >= m_code_window_size))
    {
        m_dynarec_keep_entry = true;
        return NULL;
    }

    const u8* host = m_code_window + offset;

    // A cooling page has no blocks and compiles none
    if (host >= m_dynarec_ram && host < m_dynarec_ram + ((size_t)m_dynarec_page_count << 12) &&
        m_dynarec_page_cool[(host - m_dynarec_ram) >> 12] != 0)
        return NULL;

    u64 key = ((u64)m_state.segments[I386_SEGMENT_CS].limit << 8) |
        (m_default_size == 4 ? k_dynarec_key_default32 : 0) |
        ((m_state.cr0 & 0x80000000U) != 0 ? k_dynarec_key_paging : 0) | (m_stack32 ? k_dynarec_key_stack32 : 0) |
        (m_low_limit_segments != 0 ? k_dynarec_key_low_limits : 0) | (IsFlat() ? k_dynarec_key_flat : 0) |
        (u8)(m_state.execution_mode << 3);

    // A block left here because bytes it checked changed: the block for the bytes there now
    if (unlikely(m_dynarec_alternate != 0))
    {
        m_dynarec_alternate = 0;

        if (eip == m_dynarec_alternate_eip)
            key |= GetDynarecAlternateKey(host, m_code_window_size - offset);
    }

    u32 index = LookupDynarecBlock(host, eip, key);

    if (index == k_dynarec_none)
    {
        if (entry == k_dynarec_entry_none)
            return NULL;

        if (m_dynarec_block_count == GT_DYNAREC_MAX_BLOCKS)
        {
            FlushDynarec();
            m_dynarec_pressure = k_dynarec_pressure_frames;
        }

        u32 hash = HashDynarecKey(host, eip);
        index = m_dynarec_block_count++;
        DynarecBlock& block = m_dynarec_blocks[index];
        block.host = host;
        block.eip = eip;
        block.key = key;
        block.state = k_dynarec_counting;
        block.hits = 0;
        block.page = k_dynarec_none;
        block.link[0].code = NULL;
        block.link[0].block = k_dynarec_none;
        block.link[1].code = NULL;
        block.link[1].block = k_dynarec_none;
        block.link[2].code = NULL;
        block.link[2].block = k_dynarec_none;
        block.incoming = k_dynarec_none;
        block.hash_next = m_dynarec_hash[hash];
        m_dynarec_hash[hash] = index;
    }

    DynarecBlock& block = m_dynarec_blocks[index];

    if (unlikely(block.state != k_dynarec_compiled))
    {
        // Code loaded in bursts compiles over several frames, the blocks over a frame's budget wait in the interpreter
        if (block.state == k_dynarec_counting && entry != k_dynarec_entry_none &&
            (++block.hits >= (m_dynarec_pressure != 0 ? k_dynarec_pressure_threshold : m_dynarec_threshold) ||
            entry == k_dynarec_entry_hot) &&
            m_dynarec_frame_compiles < m_dynarec_frame_limit)
            CompileDynarecBlock(block, m_code_window_size - offset);

        m_dynarec_keep_entry = block.state == k_dynarec_interpret;

        if (block.state != k_dynarec_compiled)
            return NULL;

        // The first block of a RAM page refreshes the CPU memory pointers, which closes the code window
        if (unlikely(eip - m_code_window_eip >= m_code_window_size))
        {
            OpenCodeWindow(eip, fetch);
            offset = eip - m_code_window_eip;

            if (offset >= m_code_window_size || m_code_window + offset != host)
                return NULL;
        }
    }

    if (unlikely(block.epoch != m_dynarec_epoch) && !VerifyDynarecBlock(block))
        return NULL;

    u32 watch_offset = block.watch_eip - m_code_window_eip;

    if (unlikely(watch_offset >= m_code_window_size || watch_offset + block.watch_length > m_code_window_size ||
        block.eip_limit > m_state.segments[I386_SEGMENT_CS].limit))
        return NULL;

    return &block;
}

u32 I386::LookupDynarecBlock(const u8* host, u32 eip, u64 key) const
{
    u32 index = m_dynarec_hash[HashDynarecKey(host, eip)];

    while (index != k_dynarec_none)
    {
        const DynarecBlock& block = m_dynarec_blocks[index];

        if (block.host == host && block.eip == eip && block.key == key)
            return index;

        index = block.hash_next;
    }

    return index;
}

bool I386::IsDynarecBlockStart(const u8* host, u32 eip, u64 key) const
{
    u32 index = LookupDynarecBlock(host, eip, key & ~k_dynarec_key_alternate_mask);
    return index != k_dynarec_none && m_dynarec_blocks[index].state == k_dynarec_compiled;
}

// Only main RAM and ROM pages are compiled, everything else runs in the interpreter
NO_INLINE void I386::CompileDynarecBlock(DynarecBlock& block, u32 available)
{
    if (m_dynarec_frame_compiles >= k_dynarec_paged_compiles && (block.key & k_dynarec_key_paging) != 0 &&
        block.hits < k_dynarec_paged_threshold)
        return;

    u32 page = k_dynarec_none;

    if (block.host >= m_dynarec_ram && block.host < m_dynarec_ram + ((size_t)m_dynarec_page_count << 12))
        page = (u32)((block.host - m_dynarec_ram) >> 12);
    else if (!m_memory->IsReadOnlyHost(block.host))
    {
        block.state = k_dynarec_interpret;
        return;
    }

    m_dynarec_frame_compiles++;

    if (m_dynarec_code_used + k_dynarec_block_code > m_dynarec_memory->GetSize() ||
        m_dynarec_bytes_used + k_dynarec_max_watch_bytes > GT_DYNAREC_MAX_BLOCKS * k_dynarec_block_bytes ||
        m_dynarec_bus_runs_used + k_dynarec_max_bus_runs > k_dynarec_bus_runs ||
        m_dynarec_sites_used + k_dynarec_max_sites > k_dynarec_sites ||
        m_dynarec_lives_used + k_dynarec_max_lives > k_dynarec_lives ||
        m_dynarec_checks_used + k_dynarec_max_checks > k_dynarec_checks)
    {
        FlushDynarec();
        m_dynarec_pressure = k_dynarec_pressure_frames;
        return;
    }

    DynarecEmitter emitter(this);
    u32 code_size = 0;
    u32 bus_runs = m_dynarec_bus_runs_used;
    u32 sites = m_dynarec_sites_used;
    u32 checks = m_dynarec_checks_used;

    m_dynarec_memory->BeginWrite();
    bool compiled = emitter.Compile(block, available, m_dynarec_block_limit,
        m_dynarec_memory->GetWriteView() + m_dynarec_code_used, k_dynarec_block_code, code_size);
    m_dynarec_memory->EndWrite(m_dynarec_code_used, code_size);

    if (!compiled)
    {
        m_dynarec_bus_runs_used = bus_runs;
        m_dynarec_sites_used = sites;
        m_dynarec_checks_used = checks;
        block.state = k_dynarec_interpret;
        return;
    }

    block.code = m_dynarec_memory->GetExecuteView() + m_dynarec_code_used;
    block.state = k_dynarec_compiled;
    block.epoch = m_dynarec_epoch;
    block.copy = m_dynarec_bytes_used;
    block.page = page;
    memcpy(m_dynarec_bytes + block.copy, GetDynarecWatchHost(block.host, block.eip, block.watch_eip), block.watch_length);
    m_dynarec_bytes_used += (block.watch_length + 3) & ~3U;
    m_dynarec_lives_used += block.live_count;
    m_dynarec_code_used += (code_size + 15) & ~15U;

    if (page != k_dynarec_none)
        AddDynarecPageBlock((u32)(&block - m_dynarec_blocks));

    // Instructions inside the block were counted while they ran in the interpreter. They only become blocks of
    // their own if something keeps jumping to them
    for (int i = 1; i < emitter.GetInstructionCount(); i++)
    {
        u32 eip = emitter.GetInstructionEIP(i);
        u32 inner = LookupDynarecBlock(block.host + (eip - block.eip), eip, block.key);

        if (inner != k_dynarec_none && m_dynarec_blocks[inner].state == k_dynarec_counting)
            m_dynarec_blocks[inner].hits = 0;
    }
}

// Linked blocks were compiled for the same CS limit
void I386::LinkDynarecBlock(u32 from, u8 slot, u32 to, u32 flags, bool page)
{
    DynarecBlock& block = m_dynarec_blocks[from];
    DynarecBlock& next = m_dynarec_blocks[to];

    if (block.state != k_dynarec_compiled || block.key != next.key)
        return;

    u32 linear = m_state.segments[I386_SEGMENT_CS].base + next.eip;

    if (page && GetReadHost(linear, 1) != next.host)
        return;

    DynarecLink& link = block.link[slot];

    if (link.block != to)
    {
        if (m_dynarec_incoming_used == k_dynarec_incoming)
            ClearDynarecLinks();

        DynarecIncoming& incoming = m_dynarec_incoming[m_dynarec_incoming_used];
        incoming.from = (from << 2) | slot;
        incoming.next = next.incoming;
        next.incoming = m_dynarec_incoming_used++;
    }

    if (page)
    {
        next.page_tlb = NULL;

        if ((m_state.cr0 & 0x80000000U) != 0)
        {
            const TLBEntry& entry = GetTLBEntry(linear);
            next.page_tlb = &entry;
            next.page_host = entry.read_page;
            next.page_linear = entry.linear_page;
            next.page_physical = entry.physical_page;
        }

        next.page_window = m_code_window;
        next.page_window_eip = m_code_window_eip;
        next.page_window_size = m_code_window_size;
        next.page_cs_base = m_state.segments[I386_SEGMENT_CS].base;
        next.page_generation = m_memory_generation;
        next.page_bus_base = m_bus_code_base;
        next.page_bus_cost = m_bus_code_cost;
        next.page_bus_rate = m_bus_code_rate;
        next.page_bus_dram = m_bus_code_dram;
    }

    link.code = page ? m_dynarec_page_link : next.code;
    link.fit = next.fit_clocks;
    link.block = to;
    link.epoch = next.epoch;
    link.eip = next.eip;
    link.flags = flags;
}

void I386::RemoveDynarecROMBlocks()
{
    for (u32 i = 0; i < m_dynarec_block_count; i++)
    {
        if (m_dynarec_blocks[i].state == k_dynarec_compiled && m_dynarec_blocks[i].page == k_dynarec_none)
            RemoveDynarecBlock(i);
    }
}

void I386::ClearDynarecLinks()
{
    for (u32 i = 0; i < m_dynarec_block_count; i++)
    {
        DynarecBlock& block = m_dynarec_blocks[i];
        block.link[0].code = NULL;
        block.link[0].block = k_dynarec_none;
        block.link[1].code = NULL;
        block.link[1].block = k_dynarec_none;
        block.link[2].code = NULL;
        block.link[2].block = k_dynarec_none;
        block.incoming = k_dynarec_none;
    }

    m_dynarec_incoming_used = 0;
}

// After a state load or a reset the bytes of a block may have changed without a write the CPU saw
bool I386::VerifyDynarecBlock(DynarecBlock& block)
{
    const u8* host = GetDynarecWatchHost(block.host, block.eip, block.watch_eip);
    const u8* copy = m_dynarec_bytes + block.copy;
    bool same = memcmp(host, copy, block.watch_length) == 0;

    // Live operands may differ from the copy, the block reads them
    if (!same && block.live_count != 0)
    {
        same = true;

        for (u32 i = 0; i < block.watch_length && same; i++)
        {
            u32 offset = (u32)(host + i - m_dynarec_ram) & 0xFFF;
            same = host[i] == copy[i] || IsDynarecLiveWrite(block, offset, offset, true);
        }
    }

    if (same)
    {
        block.epoch = m_dynarec_epoch;
        return true;
    }

    u32 index = (u32)(&block - m_dynarec_blocks);
    u32 page = block.page;
    RemoveDynarecBlock(index);

    if (page != k_dynarec_none && m_dynarec_page_blocks[page] == k_dynarec_none)
        m_memory->SetCodePage(page, false);

    return false;
}

// The first block of a RAM page takes the CPU write pointers away from it, so every write to it reaches Memory,
// which reports it to InvalidateDynarecCode
void I386::AddDynarecPageBlock(u32 index)
{
    DynarecBlock& block = m_dynarec_blocks[index];
    u32 page = block.page;
    u32 first = (u32)(GetDynarecWatchHost(block.host, block.eip, block.watch_eip) - m_dynarec_ram) & 0xFFF;
    u32 last = first + block.watch_length - 1;

    for (u32 granule = first >> 5; granule <= (last >> 5); granule++)
        m_dynarec_page_granules[page * 2 + (granule >> 6)] |= 1ULL << (granule & 63);

    AddDynarecConflicts(page, block);

    bool first_block = m_dynarec_page_blocks[page] == k_dynarec_none;
    block.page_next = m_dynarec_page_blocks[page];
    m_dynarec_page_blocks[page] = index;

    if (first_block)
    {
        m_memory->SetCodePage(page, true);
        RefreshMemoryPointers();
    }
}

void I386::RemoveDynarecBlock(u32 index)
{
    DynarecBlock& block = m_dynarec_blocks[index];
    u32 hash = HashDynarecKey(block.host, block.eip);
    u32* link = &m_dynarec_hash[hash];

    while (*link != index)
        link = &m_dynarec_blocks[*link].hash_next;

    *link = block.hash_next;

    if (block.page != k_dynarec_none)
    {
        link = &m_dynarec_page_blocks[block.page];

        while (*link != index)
            link = &m_dynarec_blocks[*link].page_next;

        *link = block.page_next;
    }

    if (index == m_dynarec_current)
        m_dynarec_dirty = true;

    for (u32 i = block.incoming; i != k_dynarec_none; i = m_dynarec_incoming[i].next)
    {
        u32 from = m_dynarec_incoming[i].from;
        DynarecLink& link = m_dynarec_blocks[from >> 2].link[from & 3];

        if (link.block == index)
        {
            link.code = NULL;
            link.block = k_dynarec_none;
        }
    }

    block.incoming = k_dynarec_none;
    block.state = k_dynarec_dead;
    block.page = k_dynarec_none;
    m_dynarec_invalidations++;
}

void I386::DynarecCodeWrite(void* context, u32 offset, u32 size, bool changed)
{
    ((I386*)context)->InvalidateDynarecCode(offset, size, changed);
}

// A write to a RAM page with blocks removes the blocks whose bytes it overlaps
void I386::InvalidateDynarecCode(u32 offset, u32 size, bool changed)
{
    u32 end = offset + size;

    for (u32 page = offset >> 12; page <= ((end - 1) >> 12) && page < m_dynarec_page_count; page++)
    {
        if (m_dynarec_page_blocks[page] == k_dynarec_none)
            continue;

        u32 first = MAX(offset, page << 12) & 0xFFF;
        u32 last = (MIN(end, (page + 1) << 12) - 1) & 0xFFF;

        // Rewriting live operands is what blocks read them for, so those writes don't heat the page either
        if (m_dynarec_page_live[page] != k_dynarec_live_none && IsDynarecSafeWrite(page, first, last))
            continue;

        if (++m_dynarec_page_writes[page] >= (m_i686 ? 2 * k_dynarec_hot_writes : k_dynarec_hot_writes))
        {
            EvictDynarecPage(page);
            continue;
        }

        // A write that leaves memory as it was can't change translated code, but it still heats the page
        if (!changed)
            continue;

        bool hit = false;

        for (u32 granule = first >> 5; granule <= (last >> 5); granule++)
            hit = hit || (m_dynarec_page_granules[page * 2 + (granule >> 6)] & (1ULL << (granule & 63))) != 0;

        if (!hit)
            continue;

        bool removed = false;
        bool live = false;
        u32 index = m_dynarec_page_blocks[page];
        m_dynarec_page_granules[page * 2] = 0;
        m_dynarec_page_granules[page * 2 + 1] = 0;

        while (index != k_dynarec_none)
        {
            DynarecBlock& block = m_dynarec_blocks[index];
            u32 next = block.page_next;
            u32 block_first = (u32)(GetDynarecWatchHost(block.host, block.eip, block.watch_eip) - m_dynarec_ram) & 0xFFF;
            u32 block_last = block_first + block.watch_length - 1;

            if (block_first <= last && first <= block_last && !IsDynarecLiveWrite(block, first, last, true))
            {
                RemoveDynarecBlock(index);
                removed = true;
            }
            else
            {
                live = live || (block_first <= last && first <= block_last);

                for (u32 granule = block_first >> 5; granule <= (block_last >> 5); granule++)
                    m_dynarec_page_granules[page * 2 + (granule >> 6)] |= 1ULL << (granule & 63);
            }

            index = next;
        }

        // Only a walk that removed blocks can clear conflicts
        if (removed)
            UpdateDynarecConflicts(page);

        // A small rewrite may be an operand, which the next compile takes as live. One that blocks kept because they
        // read it live is one, which makes its next write safe. A repeated string instruction copies code instead
        bool learned = false;

        if ((removed || live) && last - first < 4 && !m_string.copy)
        {
            learned = !IsDynarecLive(page, first, last);
            AddDynarecLive(page, first, last - first + 1);
            learned = learned && IsDynarecLive(page, first, last);
        }

        // Only rewritten code heats a page, data next to code in its granules doesn't, nor a rewrite that made its
        // bytes live
        if (removed && !learned && ++m_dynarec_page_heat[page] >= k_dynarec_hot_rewrites)
            EvictDynarecPage(page);
        else if (m_dynarec_page_blocks[page] == k_dynarec_none)
            m_memory->SetCodePage(page, false);
    }
}

void I386::UpdateDynarecConflicts(u32 page)
{
    u16 map = m_dynarec_page_live[page];

    if (map == k_dynarec_live_none)
        return;

    memset(&m_dynarec_live_maps[(map * 2 + 1) * k_dynarec_live_words], 0, k_dynarec_live_words * sizeof(u64));

    for (u32 index = m_dynarec_page_blocks[page]; index != k_dynarec_none; index = m_dynarec_blocks[index].page_next)
        AddDynarecConflicts(page, m_dynarec_blocks[index]);
}

// A write inside one of the block's live operands, page offsets
bool I386::IsDynarecLiveWrite(const DynarecBlock& block, u32 first, u32 last, bool values) const
{
    for (u32 i = 0; i < block.live_count; i++)
    {
        u16 live = m_dynarec_lives[block.live + i];
        u32 start = live & 0xFFF;

        if ((live & k_dynarec_live_register) == k_dynarec_live_register)
        {
            if (values && first == start && last == start && IsDynarecRegisterWrite(block, start))
                return true;
        }
        else if (first >= start && last <= start + (live >> 12))
            return true;
    }

    return false;
}

bool I386::IsDynarecRegisterWrite(const DynarecBlock& block, u32 offset) const
{
    const u8* watch = GetDynarecWatchHost(block.host, block.eip, block.watch_eip);
    u32 index = (offset - ((u32)(watch - m_dynarec_ram) & 0xFFF)) & 0xFFF;

    return index < block.watch_length && ((watch[index] ^ m_dynarec_bytes[block.copy + index]) & 0xF8) == 0;
}

void I386::AddDynarecLive(u32 page, u32 first, u32 length)
{
    u16 map = m_dynarec_page_live[page];

    if (map == k_dynarec_live_none)
    {
        if (m_dynarec_live_maps_used == k_dynarec_live_maps)
            return;

        map = (u16)m_dynarec_live_maps_used++;
        m_dynarec_page_live[page] = map;
        memset(&m_dynarec_live_maps[map * 2 * k_dynarec_live_words], 0, 2 * k_dynarec_live_words * sizeof(u64));
    }

    u64* live = &m_dynarec_live_maps[map * 2 * k_dynarec_live_words];

    for (u32 i = first; i < first + length; i++)
        live[i >> 6] |= 1ULL << (i & 63);
}

// A write whose bytes are all live and that no block of the page compiled as constant bytes removes nothing
bool I386::IsDynarecSafeWrite(u32 page, u32 first, u32 last) const
{
    const u64* live = &m_dynarec_live_maps[m_dynarec_page_live[page] * 2 * k_dynarec_live_words];
    const u64* conflict = live + k_dynarec_live_words;

    for (u32 i = first; i <= last; i++)
    {
        u64 bit = 1ULL << (i & 63);

        if ((live[i >> 6] & bit) == 0 || (conflict[i >> 6] & bit) != 0)
            return false;
    }

    return true;
}

// The page's live bytes the block compiled as constant bytes
void I386::AddDynarecConflicts(u32 page, const DynarecBlock& block)
{
    u16 map = m_dynarec_page_live[page];

    if (map == k_dynarec_live_none)
        return;

    const u64* live = &m_dynarec_live_maps[map * 2 * k_dynarec_live_words];
    u64* conflict = &m_dynarec_live_maps[(map * 2 + 1) * k_dynarec_live_words];
    u32 first = (u32)(GetDynarecWatchHost(block.host, block.eip, block.watch_eip) - m_dynarec_ram) & 0xFFF;
    u32 last = MIN(first + block.watch_length - 1, 0xFFFU);

    for (u32 i = first; i <= last; i++)
    {
        if (live[i >> 6] == 0)
        {
            i |= 63;
            continue;
        }

        u64 bit = 1ULL << (i & 63);

        if ((live[i >> 6] & bit) != 0 && !IsDynarecLiveWrite(block, i, i, false))
            conflict[i >> 6] |= bit;
    }
}

// Whether an operand holds a live byte
bool I386::FindDynarecLive(u32 page, u32 first, u32 length) const
{
    u16 map = m_dynarec_page_live[page];

    if (map == k_dynarec_live_none)
        return false;

    const u64* live = &m_dynarec_live_maps[map * 2 * k_dynarec_live_words];

    for (u32 i = first; i < first + length; i++)
    {
        if ((live[i >> 6] & (1ULL << (i & 63))) != 0)
            return true;
    }

    return false;
}

bool I386::IsDynarecLive(u32 page, u32 first, u32 last) const
{
    u16 map = m_dynarec_page_live[page];

    if (map == k_dynarec_live_none)
        return false;

    const u64* live = &m_dynarec_live_maps[map * 2 * k_dynarec_live_words];

    for (u32 i = first; i <= last; i++)
    {
        if ((live[i >> 6] & (1ULL << (i & 63))) == 0)
            return false;
    }

    return true;
}

void I386::EvictDynarecPage(u32 page)
{
    while (m_dynarec_page_blocks[page] != k_dynarec_none)
        RemoveDynarecBlock(m_dynarec_page_blocks[page]);

    m_dynarec_page_granules[page * 2] = 0;
    m_dynarec_page_granules[page * 2 + 1] = 0;
    m_dynarec_page_cool[page] = (u16)(k_dynarec_cool_periods << m_dynarec_page_backoff[page]);
    m_memory->SetCodePage(page, false);

    if (m_dynarec_page_backoff[page] < k_dynarec_max_backoff)
        m_dynarec_page_backoff[page]++;
}

void I386::CoolDynarecPages()
{
    m_dynarec_cool_clocks = 0;

    for (u32 page = 0; page < m_dynarec_page_count; page++)
    {
        if (m_dynarec_page_heat[page] != 0 || m_dynarec_page_writes[page] != 0)
            m_dynarec_page_quiet[page] = 0;
        else if (m_dynarec_page_cool[page] == 0 && m_dynarec_page_backoff[page] != 0 &&
            m_dynarec_page_blocks[page] != k_dynarec_none &&
            ++m_dynarec_page_quiet[page] >= (k_dynarec_cool_periods << m_dynarec_page_backoff[page]))
        {
            m_dynarec_page_backoff[page]--;
            m_dynarec_page_quiet[page] = 0;
        }

        if (m_dynarec_page_cool[page] != 0)
            m_dynarec_page_cool[page]--;

        m_dynarec_page_heat[page] = 0;
        m_dynarec_page_writes[page] = 0;
    }
}

// Runs one instruction of a block in the interpreter, as the fast loop of RunFor does
// Returns zero while the block can go on: nothing ended the batch, the code window and the block are still valid
// and the slice budget covers every instruction up to the next check
template<bool i486, bool queued>
uintptr_t I386::DynarecStep(I386* cpu, uintptr_t check, uintptr_t native_clocks, uintptr_t before,
    uintptr_t settle, uintptr_t revert, uintptr_t memory, uintptr_t pairing, uintptr_t packed)
{
    StepState& step = cpu->m_step;
    u16 old_task = cpu->m_state.task_register.selector;
    u32 level = cpu->m_bus_queue;

    u32 folded = (u32)memory & 0x7FFFFFFFU;

    if (i486 && cpu->m_i586_timing)
        cpu->m_dynarec_clocks += cpu->Fold586Memory(folded);

    if (settle != 0)
    {
        const DynarecBusRun& run = *(const DynarecBusRun*)settle;
        s32 value = MIN(MAX((s32)level + run.offset, (s32)run.low), (s32)run.high);
        cpu->m_bus_fraction += cpu->GetDynarecBusTime(run, level);
        cpu->m_bus_queue = (u32)value;
    }

    cpu->m_io_start_cycles = cpu->m_dynarec_start + cpu->m_dynarec_clocks + (u32)before +
        (cpu->m_bus_timed ? cpu->GetBusPending() : 0);

    step.clocks = 0;
    step.instruction_completed = true;
    step.end_batch = false;
    step.exception = false;

    // An instruction that turns the 486's cache on or off counts as its slice began
    bool timed = cpu->m_bus_timed;

    if (i486)
        cpu->Capture486Step();

    if (unlikely(!cpu->ExecuteOPCode<queued>()))
        cpu->CompleteFault(old_task);
    else if (i486 && cpu->m_i586_timing && (step.instruction_completed || cpu->m_state.repeat.active))
    {
        Static586 known;
        known.pairing = (u32)pairing;
        known.named = (u32)packed & 0xFF;
        known.address = ((u32)packed >> 8) & 0xFF;
        known.written = (u8)(packed >> 16);
        known.accesses = ((u32)packed >> 24) & 0xF;
        known.prefixes = ((u32)packed >> 28) & 0xF;
        cpu->Apply586Clocks((u32)pairing < k_i586_checked ? &known : NULL);
    }
    else if (i486 && (step.instruction_completed || cpu->m_state.repeat.active))
    {
        cpu->Apply486Clocks();

        if (timed)
            cpu->AddBusTime<true>();
    }
    else if (cpu->m_bus_timed && (step.instruction_completed || cpu->m_state.repeat.active))
        cpu->AddBusTime<false>();

    if (unlikely(cpu->m_state.interrupt_shadow_steps > 0) && step.instruction_completed)
        cpu->CountInterruptShadow();

    if (i486 && cpu->m_i586_timing)
    {
        if (((u32)memory & 0x80000000U) != 0)
        {
            u32 accesses = (u32)pairing < k_i586_checked ? ((u32)packed >> 24) & 0xF : Get586Accesses(cpu->m_instruction);
            folded += cpu->Get586Weight(cpu->m_instruction, accesses);
        }

        cpu->m_586_fraction -= folded;
    }

    cpu->m_dynarec_clocks += (u32)step.clocks - (u32)native_clocks;

    const GT_Bus_Access_Context& context = *cpu->m_bus_context;
    const DynarecCheck* next = (const DynarecCheck*)check;
    s64 used = (s64)(s32)cpu->m_dynarec_clocks;
    s64 pending = cpu->m_bus_timed ? (s64)(cpu->m_bus_fraction >> 16) : 0;
    s64 remaining = (s64)cpu->m_dynarec_remaining;

    // After a helper the next run starts, so the exact time holds. A native's settled run is in the fraction already
    bool fits = used + (IsValidPointer(next) ? (s64)next->clocks : 0) + pending < remaining ||
        (IsValidPointer(next) && revert == 0 && cpu->m_bus_timed && used + cpu->GetDynarecFit(*next) < remaining);

    // A shadow the instruction started, such as a real mode load of a data segment register, leaves the block while
    // an interrupt is pending in the slice. Otherwise the next instruction counts it down
    if (step.end_batch || step.exception || context.end_batch || cpu->m_state.halted || cpu->m_state.shutdown ||
        !step.instruction_completed || cpu->m_state.repeat.active ||
        (cpu->m_state.interrupt_shadow_steps != 0 && cpu->m_dynarec_interrupt_pending) ||
        cpu->m_dynarec_dirty || context.wait_cycles != cpu->m_dynarec_wait || !fits ||
        ((u32)pairing == k_i586_checked && cpu->m_586_pair != (u32)packed))
        return 1;

    // A step can close the code window, as a host page dropped by a privilege change does. The next instruction opens it
    // again as StartInstruction would, and the block goes on while the window still covers its bytes. Before a check the budget
    // covers that instruction, so it runs next, in the block or in the dispatcher
    if (unlikely(cpu->m_code_window_size == 0))
    {
        const DynarecBlock& block = cpu->m_dynarec_blocks[cpu->m_dynarec_current];
        cpu->OpenCodeWindow(cpu->m_state.eip, IsValidPointer(next));
        u32 watch_offset = block.watch_eip - cpu->m_code_window_eip;

        if (watch_offset >= cpu->m_code_window_size || watch_offset + block.watch_length > cpu->m_code_window_size ||
            cpu->m_code_window + (block.eip - cpu->m_code_window_eip) != block.host)
            return 1;
    }

    if (queued && !cpu->ResumePrefetchBlock(cpu->m_state.eip))
        return 1;

    if (revert != 0)
    {
        cpu->m_bus_fraction -= cpu->GetDynarecBusTime(*(const DynarecBusRun*)revert, level);
        cpu->m_bus_queue = level;
    }

    return 0;
}

template uintptr_t I386::DynarecStep<false, false>(I386* cpu, uintptr_t check, uintptr_t native_clocks, uintptr_t before,
    uintptr_t settle, uintptr_t revert, uintptr_t memory, uintptr_t pairing, uintptr_t packed);
template uintptr_t I386::DynarecStep<true, false>(I386* cpu, uintptr_t check, uintptr_t native_clocks, uintptr_t before,
    uintptr_t settle, uintptr_t revert, uintptr_t memory, uintptr_t pairing, uintptr_t packed);
template uintptr_t I386::DynarecStep<false, true>(I386* cpu, uintptr_t check, uintptr_t native_clocks, uintptr_t before,
    uintptr_t settle, uintptr_t revert, uintptr_t memory, uintptr_t pairing, uintptr_t packed);
template uintptr_t I386::DynarecStep<true, true>(I386* cpu, uintptr_t check, uintptr_t native_clocks, uintptr_t before,
    uintptr_t settle, uintptr_t revert, uintptr_t memory, uintptr_t pairing, uintptr_t packed);

bool I386::Pairs586Entry(const DynarecBlock& block)
{
    u32 state = m_586_pair;
    u32 charged = 0;

    if ((state & block.first_pairing & k_i586_fmul) == 0 && ((state & k_i586_open) == 0 ||
        (Pair586(state, block.first_pairing, 0, 0, block.first_named, charged) & k_i586_paired) == 0))
        return false;

    m_dynarec_keep_entry = true;
    return true;
}

void I386::Fold586To(u32 weight)
{
    m_dynarec_clocks += Fold586Memory(weight);
    m_586_fraction -= weight;
}

// The clocks to a check with the bus time pending there, as the run before it reaches it from the current queue level,
// with the code lines it misses now. The check's clocks bound this for any level and line, and are tried first
s64 I386::GetDynarecFit(const DynarecCheck& check) const
{
    s32 stall = check.knee - (s32)m_bus_queue;
    s64 fraction = (s64)m_bus_fraction + (s64)(stall > 0 ? stall : 0) * check.cost + check.add;

    for (u32 i = 0; i < check.lines; i++)
    {
        u32 line = check.line + i;

        if (m_bus_lines[line & m_bus_line_mask] != line)
            fraction += m_bus.line_fill;
    }

    return (s64)check.exec + (fraction >> 16);
}

// A data segment load of a real mode or VM86 block, which can't fault
void I386::DynarecLoadSegment(I386* cpu, uintptr_t segment, uintptr_t selector)
{
    cpu->LoadRealSegment((int)segment, (u16)selector);
}

// For the link code and loops of blocks once the compiled bound doesn't fit
uintptr_t I386::DynarecFits(I386* cpu, uintptr_t block)
{
    const DynarecBlock& target = *(const DynarecBlock*)block;
    return (s64)(s32)cpu->m_dynarec_clocks + cpu->GetDynarecFit(*target.fit) < (s64)cpu->m_dynarec_remaining ? 1 : 0;
}

s32 I386::GetDynarecBusTime(const DynarecBusRun& run, u32 level) const
{
    s32 stall = run.knee - (s32)level;
    return (s32)((u32)MAX(stall, 0) * run.cost + run.add);
}

#if !defined(GT_DISABLE_DISASSEMBLER)
void I386::DynarecReturn(I386* cpu)
{
    cpu->TrackReturn(true);
}

// The debugger call stack entry of a translated CALL
void I386::DynarecCall(I386* cpu)
{
    const I386_Segment& code = cpu->m_state.segments[I386_SEGMENT_CS];
    const DynarecBlock& caller = cpu->m_dynarec_blocks[cpu->m_dynarec_current];
    cpu->PushCallStack(code.selector, code.base, (code.attributes & I386_SEGMENT_DEFAULT_32) != 0, caller.call_eip,
        caller.call_next_eip, I386_CALL, 0);
}
#endif

#else

void I386::EnableDynarec(bool enable)
{
    UNUSED(enable);
}

bool I386::IsDynarecEnabled() const
{
    return false;
}

void I386::BeginDynarecFrame()
{
}

void I386::GetDynarecInfo(I386_Dynarec_Info& info) const
{
    memset(&info, 0, sizeof(info));
}

void I386::SetDynarecTuning(u32 threshold, u32 block_limit)
{
    UNUSED(threshold);
    UNUSED(block_limit);
}

#endif
