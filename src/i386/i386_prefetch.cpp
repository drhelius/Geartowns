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
#include "i386_inline.h"
#include "i386_memory_inline.h"
#include "i386_decode_inline.h"
#include "../common/state_serializer.h"
#include "../system/memory.h"

// The bytes the 386 and the 486 fetch ahead. A write to an instruction already in the queue leaves the old one to run,
// until a transfer drops the queue or it moves on. It fills from the origin and slides once only its last four bytes
// are left, so the origin and the next instruction give where it starts. Positions are EIPs, as CS only changes with a
// drop. Compiled code keeps the origin alone, in the implicit state, where the bytes are the memory's

void I386::SetPrefetchQueue(bool enabled)
{
    m_prefetch_enabled = enabled;
    UpdatePrefetchQueue();
}

bool I386::IsPrefetchQueueEnabled() const
{
    return m_prefetch_size != 0;
}

void I386::UpdatePrefetchQueue()
{
    u32 size = !m_prefetch_enabled || m_i586 ? 0 : m_i486 ? 32 : 16;

    if (size != m_prefetch_size)
    {
#if !defined(GT_DISABLE_DYNAREC)
        FlushDynarec();
#endif
        m_prefetch_size = size;
        m_prefetch_state = I386_PREFETCH_EMPTY;
    }

    UpdateRunMode();
}

void I386::UpdateRunMode()
{
    int timing = m_i586_timing ? I386_TIMING_586 : (m_i486_timing ? I386_TIMING_486 : 0) | (m_bus_timed ? I386_TIMING_BUS : 0);
    m_run_mode = (u8)(timing | (m_prefetch_size != 0 ? k_i386_run_queued : 0));
}

const u8* I386::GetPrefetchHost(u32 eip, u32& size) const
{
    u32 offset = eip - m_code_window_eip;

    if (offset < m_code_window_size)
    {
        size = MIN(size, m_code_window_size - offset);
        return m_code_window + offset;
    }

    if ((s64)eip > m_code_limit)
        return NULL;

    u32 linear = m_state.segments[I386_SEGMENT_CS].base + eip;
    u32 physical = linear;

    if ((m_state.cr0 & 0x80000000U) != 0)
    {
        const TLBEntry& entry = m_tlb[(linear >> 12) & (I386_TLB_SIZE - 1)];
        bool user = m_state.execution_mode == I386_MODE_VM86 || m_state.current_privilege_level == 3;

        if (!IsTLBHit(entry, linear) || (user && (entry.flags & k_i386_tlb_user) == 0))
            return NULL;

        physical = entry.physical_page;
    }

    const u8* page = m_read_pages[physical >> 12];

    if (!IsValidPointer(page))
        return NULL;

    u32 page_offset = linear & 0xFFF;
    size = MIN(size, 0x1000 - page_offset);
    size = (u32)MIN((u64)size, (u64)m_code_limit - eip + 1);
    return page + page_offset;
}

void I386::FillPrefetch(u32 start)
{
    while (m_prefetch_count < m_prefetch_size)
    {
        u32 size = m_prefetch_size - m_prefetch_count;
        const u8* host = GetPrefetchHost(start + m_prefetch_count, size);

        if (!IsValidPointer(host))
            return;

        memcpy(m_prefetch_bytes + m_prefetch_count, host, size);
        m_prefetch_count += size;
    }
}

INLINE void I386::SavePrefetch()
{
    if (m_prefetch_saved)
        return;

    memcpy(m_prefetch_saved_bytes, m_prefetch_bytes, sizeof(m_prefetch_saved_bytes));
    m_prefetch_saved = true;
}

void I386::SlidePrefetch(u32 next)
{
    u32 stride = m_prefetch_size - k_i386_prefetch_keep;

    SavePrefetch();
    m_prefetch_count = m_prefetch_count > stride ? m_prefetch_count - stride : 0;
    memmove(m_prefetch_bytes, m_prefetch_bytes + stride, m_prefetch_count);
    m_prefetch_origin = next - stride;
    FillPrefetch(next);
}

void I386::OpenPrefetch(u32 next, u32 available)
{
    u32 offset = next - GetPrefetchStart(next);
    u32 count = m_prefetch_count > offset ? m_prefetch_count - offset : 0;

    m_fetch_pointer = m_prefetch_bytes + offset;
    m_fetch_remaining = MIN(MIN(count, m_prefetch_size - k_i386_prefetch_keep - offset - 1), available);
}

bool I386::FetchPrefetch8(InstructionContext& instruction, u8& value)
{
    u32 eip = instruction.next_eip;
    u32 length = eip - instruction.start_eip;
    u32 offset = eip - m_code_window_eip;

    u32 position = eip - GetPrefetchStart(eip);
    bool held = m_prefetch_state == I386_PREFETCH_BUFFERED && position < m_prefetch_count;

    if (offset < m_code_window_size && length < GT_I386_MAX_INSTRUCTION_LENGTH)
    {
        value = m_code_window[offset];
        m_fetch_remaining = MIN(m_code_window_size - offset, (u32)GT_I386_MAX_INSTRUCTION_LENGTH - length) - 1;
        instruction.next_eip++;
    }
    else
    {
        InitPointer(m_fetch_pointer);
        m_fetch_remaining = 0;

        if (!FetchCodeMemory8(instruction, value, held ? m_prefetch_bytes + position : NULL))
            return false;

        if (!held && !IsValidPointer(m_fetch_pointer))
        {
            SavePrefetch();
            m_prefetch_state = I386_PREFETCH_EMPTY;
            return true;
        }
    }

    u32 available = m_fetch_remaining;
    u32 next = eip + 1;

    if (m_prefetch_state == I386_PREFETCH_EMPTY)
    {
        m_prefetch_state = I386_PREFETCH_BUFFERED;
        m_prefetch_origin = eip;
        m_prefetch_count = 0;
    }

    u32 start = GetPrefetchStart(eip);
    offset = eip - start;

    if (offset >= m_prefetch_count)
    {
        m_prefetch_count = offset;
        FillPrefetch(start);
    }

    if (offset < m_prefetch_count)
        value = m_prefetch_bytes[offset];

    if (offset + 1 == m_prefetch_size - k_i386_prefetch_keep)
        SlidePrefetch(next);

    OpenPrefetch(next, available);
    return true;
}

bool I386::StartQueuedInstruction()
{
    InstructionContext& instruction = m_instruction;
    u32 eip = m_state.eip;

    instruction.start_eip = eip;
    instruction.next_eip = eip;
    instruction.immediate = 0;
    memcpy(&instruction.operand_size, &m_instruction_defaults.operand_size, 8);
#if !defined(GT_DISABLE_DISASSEMBLER)
    instruction.call_return_size = 0;
#endif
#if defined(GT_TESTS)
    m_instruction_restored = false;
#endif
    m_address_clocks = 0;

    if (eip - m_code_window_eip >= m_code_window_size)
        OpenCodeWindow(eip, true);

    u32 offset = eip - m_code_window_eip;
    m_fetch_remaining = 0;

    if (offset < m_code_window_size && m_prefetch_state == I386_PREFETCH_BUFFERED)
        OpenPrefetch(eip, MIN(m_code_window_size - offset, (u32)GT_I386_MAX_INSTRUCTION_LENGTH));

    return DispatchOPCode();
}

NO_INLINE bool I386::ExecuteQueuedOPCode()
{
#if !defined(GT_DISABLE_DYNAREC)
    if (m_prefetch_state == I386_PREFETCH_IMPLICIT)
        return ExecuteImplicitOPCode();
#endif

    u8 state = m_prefetch_state;
    u32 origin = m_prefetch_origin;
    u32 count = m_prefetch_count;
    m_prefetch_saved = false;

    if (!StartQueuedInstruction())
        return false;

    if (!m_step.instruction_completed)
    {
        if (!m_state.repeat.active)
        {
            m_prefetch_state = state;
            m_prefetch_origin = origin;
            m_prefetch_count = count;

            if (m_prefetch_saved)
                memcpy(m_prefetch_bytes, m_prefetch_saved_bytes, sizeof(m_prefetch_bytes));
        }

        return true;
    }

    const InstructionContext& c = m_instruction;

    if (DropsPrefetch(c))
        m_prefetch_state = I386_PREFETCH_EMPTY;
    else if (!m_i486 && !c.two_byte && c.opcode >= 0xE0 && c.opcode <= 0xE2 && IsPrefetchStale(m_state.eip))
        m_step.clocks = m_step.clocks - GetNextInstructionComponents() + GetPrefetchComponents();

    return true;
}

bool I386::DropsPrefetch(const InstructionContext& c) const
{
    u8 opcode = c.opcode;

    if (c.two_byte)
        return c.opcode2 == 0x07 || ((c.opcode2 & 0xF0) == 0x80 && Is486Taken(c));

    if ((opcode >= 0x70 && opcode <= 0x7F) || (opcode >= 0xE0 && opcode <= 0xE3))
        return Is486Taken(c);

    switch (opcode)
    {
        case 0x9A:
        case 0xC2:
        case 0xC3:
        case 0xCA:
        case 0xCB:
        case 0xCC:
        case 0xCD:
        case 0xCF:
        case 0xE8:
        case 0xE9:
        case 0xEA:
        case 0xEB:
            return true;
        case 0xFF:
            return c.reg >= 2 && c.reg <= 5;
        default:
            return false;
    }
}

bool I386::MatchesPrefetch(u32 next) const
{
    u32 offset = next - GetPrefetchStart(next);

    while (offset < m_prefetch_count)
    {
        u32 size = m_prefetch_count - offset;
        const u8* host = GetPrefetchHost(next, size);

        if (!IsValidPointer(host) || memcmp(m_prefetch_bytes + offset, host, size) != 0)
            return false;

        offset += size;
        next += size;
    }

    return true;
}

bool I386::IsPrefetchStale(u32 next) const
{
    return m_prefetch_state == I386_PREFETCH_BUFFERED && !MatchesPrefetch(next);
}

u32 I386::PeekPrefetch(u8* bytes) const
{
    const I386_Segment& code = m_state.segments[I386_SEGMENT_CS];
    u32 eip = m_state.eip;
    u32 offset = eip - GetPrefetchStart(eip);
    u32 count = 0;

    while (count < GT_I386_MAX_INSTRUCTION_LENGTH && IsValidSegmentOffset(code, eip + count))
    {
        if (offset + count < m_prefetch_count)
            bytes[count] = m_prefetch_bytes[offset + count];
        else if (!TryPeekLinear(code.base + eip + count, bytes[count]))
            break;

        count++;
    }

    return count;
}

bool I386::PeekNextPrefetch(const I386_Segment& code_segment, u32 eip, u8* bytes, u32& count) const
{
    if (m_prefetch_state != I386_PREFETCH_BUFFERED || m_state.repeat.active || eip != m_state.eip ||
        code_segment.base != m_state.segments[I386_SEGMENT_CS].base)
        return false;

    count = PeekPrefetch(bytes);
    return true;
}

#if !defined(GT_DISABLE_DISASSEMBLER)
void I386::DisassemblePrefetch()
{
    if (likely(!IsPrefetchStale(m_state.eip)))
        DisassembleInstruction(m_state.eip);
    else
        Disassemble(m_state.eip);
}
#endif

#if !defined(GT_DISABLE_DYNAREC)
bool I386::CanRunPrefetchBlock(u32 next) const
{
    return m_prefetch_state != I386_PREFETCH_BUFFERED ||
        (m_prefetch_count == m_prefetch_size && MatchesPrefetch(next));
}

void I386::EnterPrefetchBlock(u32 next)
{
    if (m_prefetch_state == I386_PREFETCH_EMPTY)
        m_prefetch_origin = next;

    m_prefetch_state = I386_PREFETCH_IMPLICIT;
}

void I386::BufferPrefetch(u32 next)
{
    if (m_prefetch_state != I386_PREFETCH_IMPLICIT)
        return;

    if (m_prefetch_origin == next)
    {
        m_prefetch_state = I386_PREFETCH_EMPTY;
        return;
    }

    u32 offset = next - GetPrefetchStart(next);
    m_prefetch_state = I386_PREFETCH_BUFFERED;
    m_prefetch_count = offset;
    FillPrefetch(next - offset);
}

void I386::KeepPrefetch(u32 next, const u8* bytes)
{
    if (m_prefetch_origin == next)
    {
        m_prefetch_state = I386_PREFETCH_EMPTY;
        return;
    }

    u32 offset = next - GetPrefetchStart(next);
    m_prefetch_state = I386_PREFETCH_BUFFERED;
    m_prefetch_count = m_prefetch_size;
    memcpy(m_prefetch_bytes + offset, bytes, m_prefetch_size - offset);
}

static INLINE bool IsPortRead(const u8* code)
{
    u32 length = 0;

    while (length < GT_I386_MAX_INSTRUCTION_LENGTH - 1 && I386IsPrefixByte(code[length]))
        length++;

    return (code[length] & 0xF6) == 0xE4;
}

// In the implicit state an instruction runs from memory, and the queue is built only where it changed the bytes that
// follow it or their page
bool I386::ExecuteImplicitOPCode()
{
    u32 eip = m_state.eip;
    u32 offset = eip - m_code_window_eip;
    u8 bytes[k_i386_prefetch_ahead];

    if ((u64)offset + sizeof(bytes) > m_code_window_size || IsPortRead(m_code_window + offset))
    {
        BufferPrefetch(eip);
        return ExecuteQueuedOPCode();
    }

    const u8* code = m_code_window + offset;
    memcpy(bytes, code, sizeof(bytes));
    bool executed = StartInstruction();

    if (m_prefetch_state != I386_PREFETCH_IMPLICIT)
        return executed;

    bool completed = m_step.instruction_completed;

    if (completed && DropsPrefetch(m_instruction))
        m_prefetch_state = I386_PREFETCH_EMPTY;
    else if (!completed || m_code_window_size == 0 || m_memory_generation != m_memory->GetMapGeneration() ||
        memcmp(bytes, code, sizeof(bytes)) != 0)
    {
        u32 next = m_state.repeat.active ? m_state.repeat.next_eip : m_state.eip;
        KeepPrefetch(next, bytes + (next - eip));
    }

    return executed;
}

bool I386::ResumePrefetchBlock(u32 next)
{
    if (!CanRunPrefetchBlock(next))
        return false;

    EnterPrefetchBlock(next);
    return true;
}
#endif

void I386::SerializePrefetch(StateSerializer& serializer, int version)
{
    if (version < GT_SAVESTATE_PREFETCH_VERSION)
    {
        m_prefetch_state = I386_PREFETCH_EMPTY;
        return;
    }

    u8 bytes[I386_PREFETCH_SIZE] = { };
    u32 origin = 0;
    u32 count = 0;

    if (serializer.IsSaving() && m_prefetch_state == I386_PREFETCH_BUFFERED)
    {
        u32 next = m_state.repeat.active ? m_state.repeat.next_eip : m_state.eip;
        u32 offset = next - GetPrefetchStart(next);
        origin = next - offset - (m_prefetch_size - k_i386_prefetch_keep);
        count = m_prefetch_count;

        if (count > offset)
            memcpy(bytes + offset, m_prefetch_bytes + offset, count - offset);
    }

    G_SERIALIZE(serializer, m_prefetch_state);
    G_SERIALIZE(serializer, origin);
    G_SERIALIZE(serializer, count);
    G_SERIALIZE_ARRAY(serializer, bytes, I386_PREFETCH_SIZE);

    if (serializer.IsSaving())
        return;

    m_prefetch_origin = origin;
    m_prefetch_count = count;
    memcpy(m_prefetch_bytes, bytes, sizeof(m_prefetch_bytes));

    u32 distance = (m_state.repeat.active ? m_state.repeat.next_eip : m_state.eip) - origin;
    u32 stride = m_prefetch_size - k_i386_prefetch_keep;

    if (m_prefetch_state != I386_PREFETCH_BUFFERED || m_prefetch_size == 0 || count > m_prefetch_size ||
        distance < stride || distance >= stride * 2)
        m_prefetch_state = I386_PREFETCH_EMPTY;
}
