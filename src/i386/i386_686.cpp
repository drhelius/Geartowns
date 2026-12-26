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
#include "i386_opcodes_inline.h"

static const u32 k_i686_msr_apic_base = 0x1B;
static const u32 k_i686_msr_update_trigger = 0x79;
static const u32 k_i686_msr_mtrr_cap = 0xFE;
static const u32 k_i686_msr_l2_trigger = 0x11A;
static const u32 k_i686_msr_fast_strings = 0x1E0;

struct I686_MSR_Range
{
    u16 first;
    u16 count;
};

static const I686_MSR_Range k_i686_msrs[] =
{
    { 0x000, 2 },
    { k_i686_msr_apic_base, 1 },
    { 0x02A, 1 },
    { 0x033, 1 },
    { 0x088, 4 },
    { k_i686_msr_counter, 2 },
    { k_i686_msr_mtrr_cap, 1 },
    { 0x116, 1 },
    { 0x118, 2 },
    { 0x11B, 1 },
    { 0x11E, 1 },
    { 0x186, 2 },
    { 0x1D9, 1 },
    { 0x1DB, 4 },
    { k_i686_msr_fast_strings, 1 },
    { 0x200, 16 },
    { 0x250, 1 },
    { 0x258, 2 },
    { 0x268, 8 },
    { 0x2FF, 1 }
};

void I386::Reset686MSRs()
{
    memset(m_686_msrs, 0, sizeof(m_686_msrs));
    m_686_msrs[Get686MSR(k_i686_msr_apic_base)] = 0xFEE00100;
    m_686_msrs[Get686MSR(k_i686_msr_mtrr_cap)] = 0x508;
    m_686_msrs[Get686MSR(k_i686_msr_fast_strings)] = 0x04;
}

int I386::Get686MSR(u32 index)
{
    int slot = 0;

    for (size_t i = 0; i < sizeof(k_i686_msrs) / sizeof(k_i686_msrs[0]); i++)
    {
        u32 offset = index - k_i686_msrs[i].first;

        if (offset < k_i686_msrs[i].count)
            return slot + (int)offset;

        slot += k_i686_msrs[i].count;
    }

    return -1;
}

bool I386::Write686MSR(u32 index, u64 value)
{
    if (index == k_i686_msr_update_trigger || index == k_i686_msr_l2_trigger)
        return true;

    int slot = Get686MSR(index);

    if (slot < 0 || index == k_i686_msr_mtrr_cap)
        return false;

    if (index - k_i686_msr_counter < 2)
        value = (u64)(s64)(s32)value & 0xFFFFFFFFFFULL;

    m_686_msrs[slot] = value;
    return true;
}

bool I386::OPCodes0F_CMOVcc()
{
    if (!m_i686)
        return OPCodes_Invalid();

    if (!DecodeAndStart(true, 0, 1, 1))
        return false;

    int width = m_instruction.operand_size * 8;
    u32 value = 0;

    if (!ReadRM(m_instruction, width, *m_bus_context, value))
        return false;

    if (CheckCondition(m_instruction.opcode2))
        SetRegister(m_instruction.reg, width, value);

    CommitEIP(m_instruction);
    return true;
}
