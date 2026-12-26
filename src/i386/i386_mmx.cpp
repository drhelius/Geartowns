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
#include "x87.h"

template<typename T>
static T MMXAdd(T a, T b)
{
    return (T)(a + b);
}

template<typename T>
static T MMXSubtract(T a, T b)
{
    return (T)(a - b);
}

template<typename T, int minimum, int maximum>
static T MMXAddSaturated(T a, T b)
{
    return (T)CLAMP((int)a + (int)b, minimum, maximum);
}

template<typename T, int minimum, int maximum>
static T MMXSubtractSaturated(T a, T b)
{
    return (T)CLAMP((int)a - (int)b, minimum, maximum);
}

template<typename T>
static T MMXEqual(T a, T b)
{
    return (T)(a == b ? -1 : 0);
}

template<typename T>
static T MMXGreater(T a, T b)
{
    return (T)(a > b ? -1 : 0);
}

static s16 MMXMultiplyHigh(s16 a, s16 b)
{
    return (s16)(((s32)a * b) >> 16);
}

static s16 MMXMultiplyLow(s16 a, s16 b)
{
    return (s16)((s32)a * b);
}

template<typename T, T (*operation)(T, T)>
static u64 MMXPacked(u64 a, u64 b)
{
    const int count = 8 / (int)sizeof(T);
    T x[count];
    T y[count];
    memcpy(x, &a, 8);
    memcpy(y, &b, 8);

    for (int i = 0; i < count; i++)
        x[i] = operation(x[i], y[i]);

    memcpy(&a, x, 8);
    return a;
}

template<typename T>
static u64 MMXShiftLeft(u64 a, u64 b)
{
    const int count = 8 / (int)sizeof(T);

    if (b >= sizeof(T) * 8)
        return 0;

    T x[count];
    memcpy(x, &a, 8);

    for (int i = 0; i < count; i++)
        x[i] = (T)(x[i] << b);

    memcpy(&a, x, 8);
    return a;
}

template<typename T, bool arithmetic>
static u64 MMXShiftRight(u64 a, u64 b)
{
    const int count = 8 / (int)sizeof(T);
    const u64 bits = sizeof(T) * 8;

    if (b >= bits)
    {
        if (!arithmetic)
            return 0;

        b = bits - 1;
    }

    T x[count];
    memcpy(x, &a, 8);

    for (int i = 0; i < count; i++)
        x[i] = (T)(x[i] >> b);

    memcpy(&a, x, 8);
    return a;
}

static u64 MMXAnd(u64 a, u64 b)
{
    return a & b;
}

static u64 MMXAndNot(u64 a, u64 b)
{
    return ~a & b;
}

static u64 MMXOr(u64 a, u64 b)
{
    return a | b;
}

static u64 MMXXor(u64 a, u64 b)
{
    return a ^ b;
}

static u64 MMXMove(u64, u64 b)
{
    return b;
}

static u64 MMXMultiplyAdd(u64 a, u64 b)
{
    u32 low = (u32)((s32)(s16)a * (s16)b) + (u32)((s32)(s16)(a >> 16) * (s16)(b >> 16));
    u32 high = (u32)((s32)(s16)(a >> 32) * (s16)(b >> 32)) + (u32)((s32)(s16)(a >> 48) * (s16)(b >> 48));
    return ((u64)high << 32) | low;
}

template<int bits, int minimum, int maximum>
static u64 MMXPack(u64 a, u64 b)
{
    const int half = bits / 2;
    const u64 mask = (1ULL << half) - 1;
    u64 result = 0;

    for (int i = 0; i < 64 / bits; i++)
    {
        s32 x = (s32)((s64)(a << (64 - bits - i * bits)) >> (64 - bits));
        s32 y = (s32)((s64)(b << (64 - bits - i * bits)) >> (64 - bits));
        result |= ((u64)CLAMP(x, minimum, maximum) & mask) << (i * half);
        result |= ((u64)CLAMP(y, minimum, maximum) & mask) << (32 + i * half);
    }

    return result;
}

template<int bits, bool high>
static u64 MMXUnpack(u64 a, u64 b)
{
    const u64 mask = (1ULL << bits) - 1;
    u64 result = 0;

    if (high)
    {
        a >>= 32;
        b >>= 32;
    }

    for (int i = 0; i < 32 / bits; i++)
    {
        result |= ((a >> (i * bits)) & mask) << (i * bits * 2);
        result |= ((b >> (i * bits)) & mask) << (i * bits * 2 + bits);
    }

    return result;
}

static const I386_MMX_Function k_mmx_functions[80] =
{
    // 0x60
    MMXUnpack<8, false>, MMXUnpack<16, false>, MMXUnpack<32, false>, MMXPack<16, -128, 127>,
    MMXPacked<s8, MMXGreater<s8> >, MMXPacked<s16, MMXGreater<s16> >, MMXPacked<s32, MMXGreater<s32> >, MMXPack<16, 0, 255>,
    MMXUnpack<8, true>, MMXUnpack<16, true>, MMXUnpack<32, true>, MMXPack<32, -32768, 32767>,
    NULL, NULL, MMXMove, MMXMove,

    // 0x70
    NULL, NULL, NULL, NULL,
    MMXPacked<u8, MMXEqual<u8> >, MMXPacked<u16, MMXEqual<u16> >, MMXPacked<u32, MMXEqual<u32> >, NULL,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,

    // 0xD0
    NULL, MMXShiftRight<u16, false>, MMXShiftRight<u32, false>, MMXShiftRight<u64, false>,
    NULL, MMXPacked<s16, MMXMultiplyLow>, NULL, NULL,
    MMXPacked<u8, MMXSubtractSaturated<u8, 0, 255> >, MMXPacked<u16, MMXSubtractSaturated<u16, 0, 65535> >, NULL, MMXAnd,
    MMXPacked<u8, MMXAddSaturated<u8, 0, 255> >, MMXPacked<u16, MMXAddSaturated<u16, 0, 65535> >, NULL, MMXAndNot,

    // 0xE0
    NULL, MMXShiftRight<s16, true>, MMXShiftRight<s32, true>, NULL,
    NULL, MMXPacked<s16, MMXMultiplyHigh>, NULL, NULL,
    MMXPacked<s8, MMXSubtractSaturated<s8, -128, 127> >, MMXPacked<s16, MMXSubtractSaturated<s16, -32768, 32767> >, NULL, MMXOr,
    MMXPacked<s8, MMXAddSaturated<s8, -128, 127> >, MMXPacked<s16, MMXAddSaturated<s16, -32768, 32767> >, NULL, MMXXor,

    // 0xF0
    NULL, MMXShiftLeft<u16>, MMXShiftLeft<u32>, MMXShiftLeft<u64>,
    NULL, MMXMultiplyAdd, NULL, NULL,
    MMXPacked<u8, MMXSubtract<u8> >, MMXPacked<u16, MMXSubtract<u16> >, MMXPacked<u32, MMXSubtract<u32> >, NULL,
    MMXPacked<u8, MMXAdd<u8> >, MMXPacked<u16, MMXAdd<u16> >, MMXPacked<u32, MMXAdd<u32> >, NULL
};

bool I386::OPCode0F_0x33()
{
    return OPCodes0F_RDPMC();
}

bool I386::IsMMX(u8 opcode)
{
    return (opcode >= 0x71 && opcode <= 0x73) || opcode == k_mmx_emms || opcode == k_mmx_movd_store ||
        opcode == k_mmx_movq_store || IsValidPointer(GetMMXFunction(opcode));
}

I386_MMX_Function I386::GetMMXFunction(u8 opcode)
{
    if (opcode >= 0xD0)
        return k_mmx_functions[opcode - 0xB0];

    return opcode >= 0x60 && opcode < 0x80 ? k_mmx_functions[opcode - 0x60] : NULL;
}

u8 I386::GetMMXOperation(const InstructionContext& c)
{
    if (c.opcode2 < 0x71 || c.opcode2 > 0x73)
        return c.opcode2;

    if (c.memory_operand || (c.reg != 2 && c.reg != 6 && (c.reg != 4 || c.opcode2 == 0x73)))
        return 0;

    return (u8)((c.reg == 2 ? 0xD0 : c.reg == 4 ? 0xE0 : 0xF0) | (c.opcode2 & 3));
}

u32 I386::GetMMXOperandSize(u8 opcode)
{
    return opcode <= 0x62 || opcode == k_mmx_movd_load || opcode == k_mmx_movd_store ? 4 : 8;
}

u32 I386::GetMMXPairing(const InstructionContext& c)
{
    u8 operation = GetMMXOperation(c);
    bool immediate = c.opcode2 >= 0x71 && c.opcode2 <= 0x73;
    bool store = operation == k_mmx_movd_store || operation == k_mmx_movq_store;
    bool pack = operation < k_mmx_movd_load && (operation <= 0x63 || operation >= 0x67);
    u32 pairing = k_i586_mmx;

    if (pack || (operation >= 0xD0 && (operation & 0xF) >= 1 && (operation & 0xF) <= 3))
        pairing |= k_i586_mmx_shift;

    if (operation == 0xD5 || operation == 0xE5 || operation == 0xF5)
        pairing |= k_i586_mmx_multiply;

    if (c.memory_operand || operation == k_mmx_movd_load || operation == k_mmx_movd_store)
        pairing |= k_i586_mmx_memory;

    if (store)
        pairing |= k_i586_mmx_read | ((u32)c.reg << 8);
    else if (!c.memory_operand && !immediate && operation != k_mmx_movd_load)
        pairing |= k_i586_mmx_read | ((u32)c.rm << 8);

    if (!store)
        pairing |= k_i586_mmx_written | ((u32)(immediate ? c.rm : c.reg) << 4);
    else if (!c.memory_operand && operation == k_mmx_movq_store)
        pairing |= k_i586_mmx_written | ((u32)c.rm << 4);

    return pairing;
}

bool I386::OPCodes0F_MMX()
{
    if (!m_mmx)
        return OPCodes_Invalid();

    const InstructionContext& c = m_instruction;
    bool shift = c.opcode2 >= 0x71 && c.opcode2 <= 0x73;

    if (!DecodeAndStart(c.opcode2 != k_mmx_emms, shift ? 1 : 0, 1, 1))
        return false;

    u8 operation = GetMMXOperation(c);

    if ((m_state.cr0 & 0x04) != 0 || operation == 0)
        return RaiseException(6, I386_EXCEPTION_FAULT);

    if ((m_state.cr0 & 0x08) != 0)
        return RaiseException(7, I386_EXCEPTION_FAULT);

    if (IsFPUErrorRaised())
        return RaiseException(16, I386_EXCEPTION_FAULT);

    X87::X87_State& state = *m_x87->GetState();
    bool store = operation == k_mmx_movd_store || operation == k_mmx_movq_store;
    u32 size = GetMMXOperandSize(operation);
    u8 operand[8] = {};

    if (c.memory_operand && !CheckCoprocessorOperand(size, store))
        return false;

    if (store)
    {
        u64 value = state.registers[c.reg].significand;

        if (c.memory_operand)
        {
            write_u64_le(operand, value);

            if (!TransferCoprocessorOperand(operand, size, true))
                return false;
        }
        else if (size == 4)
            m_state.registers[c.rm].value = (u32)value;
        else
            m_x87->SetMMXRegister(c.rm, value);
    }
    else if (operation != k_mmx_emms)
    {
        u64 source = 0;

        if (shift)
            source = c.immediate;
        else if (c.memory_operand)
        {
            if (!TransferCoprocessorOperand(operand, size, false))
                return false;

            source = read_u64_le(operand);
        }
        else
            source = operation == k_mmx_movd_load ? m_state.registers[c.rm].value : state.registers[c.rm].significand;

        u8 destination = shift ? c.rm : c.reg;
        m_x87->SetMMXRegister(destination, GetMMXFunction(operation)(state.registers[destination].significand, source));
    }

    m_x87->SetMMXState(operation == k_mmx_emms);
    CommitEIP(m_instruction);
    return true;
}

bool I386::OPCodes0F_RDPMC()
{
    if (!m_mmx)
        return OPCodes_Invalid();

    if (!DecodeAndStart(false, 0, 6, 6))
        return false;

    u32 index = m_state.registers[I386_REG_ECX].value;

    if (((m_state.cr4 & k_i386_cr4_pce) == 0 && m_state.current_privilege_level != 0) || index > 1)
        return RaiseException(13, I386_EXCEPTION_FAULT, true, 0);

    u64 value = 0;
    ReadMSR((m_i686 ? k_i686_msr_counter : k_i586_msr_counter) + index, value);
    m_state.registers[I386_REG_EAX].value = (u32)value;
    m_state.registers[I386_REG_EDX].value = (u32)(value >> 32) & 0xFF;
    CommitEIP(m_instruction);
    return true;
}
