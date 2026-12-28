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

#ifndef X87_INLINE_H
#define X87_INLINE_H

#include <stddef.h>
#include "x87.h"

INLINE X87::X87_State* X87::GetState()
{
    Synchronize();
    return &m_state;
}

INLINE X87::X87_State* X87::GetHostState()
{
    return &m_state;
}

INLINE intptr_t X87::GetStateOffset()
{
    return (intptr_t)offsetof(X87, m_state);
}

INLINE void X87::SettleStatus()
{
    if (m_state.rounding != 0)
    {
        m_state.status = (u16)((m_state.status & ~0x0200) | (IsRoundedUp() ? 0x0200 : 0));
        m_state.rounding = 0;
    }
}

INLINE u16 X87::GetControlWord() const
{
    return m_state.control;
}

INLINE X87_Flavor X87::GetFlavor() const
{
    return m_flavor;
}

INLINE bool X87::IsErrorPending() const
{
    return (m_state.status & 0x0080) != 0;
}

INLINE u16 X87::GetStatusWord() const
{
    u16 status = (u16)((m_state.status & ~0x3800) | ((m_state.status + (m_state.rotation << 11)) & 0x3800));

    if (m_state.rounding == 0)
        return status;

    return (u16)((status & ~0x0200) | (IsRoundedUp() ? 0x0200 : 0));
}

INLINE void X87::Unrotate()
{
    if (m_state.rotation != 0)
        Rotate((int)m_state.rotation);
}

INLINE int X87::GetTop() const
{
    return (m_state.status >> 11) & 7;
}

INLINE void X87::SetTop(int top)
{
    m_state.status = (u16)((m_state.status & ~0x3800) | ((top & 7) << 11));
}

INLINE int X87::GetTag(int index) const
{
    return (m_state.tag >> (((GetTop() + index) & 7) * 2)) & 3;
}

INLINE void X87::SetTag(int index, int tag)
{
    int shift = ((GetTop() + index) & 7) * 2;
    m_state.tag = (u16)((m_state.tag & ~(3 << shift)) | ((tag & 3) << shift));
}

INLINE bool X87::IsEmpty(int index) const
{
    return GetTag(index) == 3;
}

INLINE X87::X87_Register X87::FromHost(const X87_Register& value)
{
    if (value.host == 0)
        return value;

    X87_Register result;
    u32 exponent = (u32)(value.significand >> 52) & 0x7FF;
    result.significand = exponent != 0 ? 0x8000000000000000ULL | (value.significand << 11) : 0;
    result.sign_exponent = (u16)(((value.significand >> 48) & 0x8000) | (exponent != 0 ? exponent + 16383 - 1023 : 0));
    result.host = 0;
    return result;
}

INLINE void X87::ToHost(X87_Register& value)
{
    u32 exponent = (value.sign_exponent & 0x7FFF) - (16383 - 1023);
    bool zero = (value.sign_exponent & 0x7FFF) == 0 && value.significand == 0;

    if (!zero && (exponent - 1 >= 0x7FE || (value.significand >> 63) == 0 || (value.significand & 0x7FF) != 0))
        return;

    value.significand = ((u64)(value.sign_exponent & 0x8000) << 48) |
        (zero ? 0 : ((u64)exponent << 52) | ((value.significand << 1) >> 12));
    value.host = 1;
}

INLINE X87::X87_Register X87::Read(int index) const
{
    return FromHost(m_state.registers[(GetTop() + index) & 7]);
}

INLINE void X87::Write(const X87_Register& value, int index)
{
    X87_Register& target = m_state.registers[(GetTop() + index) & 7];
    target = value;
    target.host = 0;

#if defined(X87_HOST_REGISTERS)
    if (m_flavor == X87_FLAVOR_80486)
    {
        ToHost(target);
        m_state.host |= target.host;
    }
#endif

    SetTag(index, 0);
}

INLINE void X87::Push()
{
    SetTop(GetTop() - 1);
}

INLINE void X87::Pop()
{
    SetTag(0, 3);
    SetTop(GetTop() + 1);
}

INLINE void X87::SetMMXState(bool empty)
{
    SetTop(0);
    m_state.tag = empty ? 0xFFFF : 0;
}

INLINE void X87::SetMMXRegister(int index, u64 value)
{
    m_state.registers[index].significand = value;
    m_state.registers[index].sign_exponent = 0xFFFF;
    m_state.registers[index].host = 0;
}

INLINE void X87::SetConditionCodes(u16 codes)
{
    m_state.status = (u16)((m_state.status & ~0x4700) | codes);
}

INLINE void X87::ClearC1()
{
    m_state.status &= ~0x0200;
}

#endif /* X87_INLINE_H */
