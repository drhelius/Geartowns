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

#ifndef I386_MEMORY_INLINE_H
#define I386_MEMORY_INLINE_H

#include "../system/memory.h"

INLINE u32 I386::LoadHost(const u8* data, int width) const
{
    if (width == 32)
        return read_u32_le(data);

    if (width == 16)
        return read_u16_le(data);

    return data[0];
}

INLINE void I386::StoreHost(u8* data, u32 value, int width)
{
    if (width == 32)
        write_u32_le(data, value);
    else if (width == 16)
        write_u16_le(data, (u16)value);
    else
        data[0] = (u8)value;
}

// Every entry point that can access guest memory refreshes the host page pointers first
// The memory map can only change between CPU calls or through I/O and memory handlers, which end the batch
INLINE void I386::SetBusContext(GT_Bus_Access_Context& context)
{
    m_bus_context = &context;

    if (unlikely(m_memory_generation != m_memory->GetMapGeneration()))
        RefreshMemoryPointers();

    UpdateMemoryMode();
}

// Data breakpoints, debugger memory breakpoints, write observers and the alignment check disable the memory fast paths
INLINE void I386::UpdateMemoryMode()
{
    bool slow = (m_state.debug_registers[7] & 0xFF) != 0 || m_debugger_memory_checks ||
        (IsValidPointer(m_bus_context) && IsValidPointer(m_bus_context->observe_memory_write)) || m_alignment_check;

    if (unlikely(slow != m_slow_memory))
        SetSlowMemory(slow);
}

// Cached TLB host pages are only valid for the privilege level they were checked against
INLINE void I386::UpdateUserMode()
{
    bool user = m_state.execution_mode == I386_MODE_VM86 || m_state.current_privilege_level == 3;

    if (unlikely(user != m_user_mode))
        SetUserMode(user);
}

INLINE void I386::UpdateAlignmentCheck()
{
    bool check = m_user_mode && (m_state.cr0 & 0x00040000U) != 0 && (m_state.eflags & m_eflags_ac) != 0;

    if (unlikely(check != m_alignment_check))
    {
        m_alignment_check = check;
        UpdateMemoryMode();
    }
}

INLINE void I386::CloseCodeWindow()
{
    m_code_window_size = 0;
}

// Direct mapped: a hit changes nothing, so fast paths and compiled code need only the entry and its tag
INLINE I386::TLBEntry& I386::GetTLBEntry(u32 linear)
{
    return m_tlb[(linear >> 12) & (I386_TLB_SIZE - 1)];
}

INLINE const I386::TLBEntry& I386::GetTLBEntry(u32 linear) const
{
    return m_tlb[(linear >> 12) & (I386_TLB_SIZE - 1)];
}

// Where the prefetch queue starts when the next instruction is at an EIP, from where it was last filled
INLINE u32 I386::GetPrefetchStart(u32 next) const
{
    return next - (next - m_prefetch_origin) % (m_prefetch_size - k_i386_prefetch_keep);
}

INLINE bool I386::IsTLBHit(const TLBEntry& entry, u32 linear) const
{
    return (entry.flags & k_i386_tlb_valid) != 0 && entry.linear_page == (linear & 0xFFFFF000U);
}

// TLB host pages are only cached for valid entries the current privilege level may use
INLINE const u8* I386::GetReadHost(u32 linear, u32 size)
{
    if (unlikely((linear & 0xFFF) + size > 0x1000))
        return NULL;

    const u8* page;

    if ((m_state.cr0 & 0x80000000U) == 0)
        page = m_read_pages[linear >> 12];
    else
    {
        const TLBEntry& entry = GetTLBEntry(linear);

        if (entry.linear_page != (linear & 0xFFFFF000U))
            return NULL;

        page = entry.read_page;
    }

    return IsValidPointer(page) ? page + (linear & 0xFFF) : NULL;
}

INLINE u8* I386::GetWriteHost(u32 linear, u32 size)
{
    if (unlikely((linear & 0xFFF) + size > 0x1000))
        return NULL;

    u8* page;

    if ((m_state.cr0 & 0x80000000U) == 0)
        page = m_write_pages[linear >> 12];
    else
    {
        const TLBEntry& entry = GetTLBEntry(linear);

        if (entry.linear_page != (linear & 0xFFFFF000U))
            return NULL;

        page = entry.write_page;
    }

    return IsValidPointer(page) ? page + (linear & 0xFFF) : NULL;
}

// Physical accesses from the CPU slow paths: plainly mapped pages directly, everything else through Memory
// Writes stay in Memory while data breakpoints or write observers are active
INLINE u32 I386::ReadPhysical(u32 physical, u32 size, GT_Bus_Access_Context& context)
{
    const u8* page = m_read_pages[physical >> 12];

    if (likely(IsValidPointer(page) && (physical & 0xFFF) <= 0x1000 - size))
        return LoadHost(page + (physical & 0xFFF), (int)size * 8);

    if (m_bus_timed)
        AddBusSlowAccess(physical, size, false);
    else if (m_i586_timing)
        m_586_wait += m_586_device_wait[m_bus_page_class[physical >> 12]][0];

    if (size == 1)
        return m_memory->Read8Physical(physical, context);

    if (size == 2)
        return m_memory->Read16Physical(physical, context);

    return m_memory->Read32Physical(physical, context);
}

INLINE void I386::WritePhysical(u32 physical, u32 value, u32 size, GT_Bus_Access_Context& context)
{
    u8* page = m_write_pages[physical >> 12];

    if (likely(IsValidPointer(page) && !m_slow_memory && (physical & 0xFFF) <= 0x1000 - size))
    {
        StoreHost(page + (physical & 0xFFF), value, (int)size * 8);
        return;
    }

    if (m_bus_timed)
        AddBusSlowAccess(physical, size, true);
    else if (m_i586_timing)
        m_586_wait += m_586_device_wait[m_bus_page_class[physical >> 12]][1];

    if (size == 1)
        m_memory->Write8Physical(physical, (u8)value, context);
    else if (size == 2)
        m_memory->Write16Physical(physical, (u16)value, context);
    else
        m_memory->Write32Physical(physical, value, context);
}

// Segment limits are -1 while data breakpoints or write observers require the checked path
INLINE bool I386::ReadMemory(int segment, u32 offset, int width, GT_Bus_Access_Context& context, u32& value, bool stack)
{
    u32 size = (u32)width >> 3;

    if (likely((s64)((u64)offset + size - 1) <= m_read_limits[segment] && offset >= m_low_limits[segment]))
    {
        const u8* data = GetReadHost(m_state.segments[segment].base + offset, size);

        if (likely(IsValidPointer(data)))
        {
            value = LoadHost(data, width);
            return true;
        }
    }

    return ReadMemorySlow(segment, offset, width, context, value, stack);
}

INLINE bool I386::WriteMemory(int segment, u32 offset, int width, u32 value, GT_Bus_Access_Context& context, bool stack)
{
    u32 size = (u32)width >> 3;

    if (likely((s64)((u64)offset + size - 1) <= m_write_limits[segment] && offset >= m_low_limits[segment]))
    {
        u8* data = GetWriteHost(m_state.segments[segment].base + offset, size);

        if (likely(IsValidPointer(data)))
        {
            StoreHost(data, value, width);
            return true;
        }
    }

    return WriteMemorySlow(segment, offset, width, value, context, stack);
}

INLINE u8* I386::GetRMWHost(int segment, u32 offset, int width)
{
    u32 size = (u32)width >> 3;
    s64 end = (s64)((u64)offset + size - 1);

    if (end > m_read_limits[segment] || end > m_write_limits[segment] || offset < m_low_limits[segment])
        return NULL;

    u32 linear = m_state.segments[segment].base + offset;
    const u8* read = GetReadHost(linear, size);
    u8* write = GetWriteHost(linear, size);
    return read == write ? write : NULL;
}

INLINE u8 I386::GetDynarecSegmentKey() const
{
    if (m_state.execution_mode != I386_MODE_PROTECTED)
        return 0;

    if ((m_flat_segments & k_i386_flat_segments) == k_i386_flat_segments)
        return k_dynarec_key_flat;

    return (m_aligned_segments & k_i386_flat_segments) == k_i386_flat_segments ? k_dynarec_key_aligned : 0;
}

// Stack accesses use the cached SS size. ESP only changes after the access succeeds
template<int width>
INLINE bool I386::StackPush(u32 value)
{
    u32 offset = m_state.registers[I386_REG_ESP].value - width / 8;

    if (!m_stack32)
        offset &= 0xFFFF;

    if (!WriteMemory(I386_SEGMENT_SS, offset, width, value, *m_bus_context, true))
        return false;

    if (m_stack32)
        m_state.registers[I386_REG_ESP].value = offset;
    else
        m_state.registers[I386_REG_ESP].low = (u16)offset;

    return true;
}

template<int width>
INLINE bool I386::StackPop(u32& value)
{
    u32 offset = m_stack32 ? m_state.registers[I386_REG_ESP].value : m_state.registers[I386_REG_ESP].low;

    if (!ReadMemory(I386_SEGMENT_SS, offset, width, *m_bus_context, value, true))
        return false;

    offset += width / 8;

    if (m_stack32)
        m_state.registers[I386_REG_ESP].value = offset;
    else
        m_state.registers[I386_REG_ESP].low = (u16)offset;

    return true;
}

#endif /* I386_MEMORY_INLINE_H */
