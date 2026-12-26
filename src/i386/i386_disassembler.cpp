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
#include "../common/profiler.h"
#include "../common/trace_logger.h"


#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "i386_names.h"
#include "x87.h"

static const char* k_i386_register8_names[8] =
{
    "al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"
};

static const char* k_i386_register16_names[8] =
{
    "ax", "cx", "dx", "bx", "sp", "bp", "si", "di"
};

static const char* k_i386_register32_names[8] =
{
    "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"
};

static const char* k_i386_segment_names[8] =
{
    "es", "cs", "ss", "ds", "fs", "gs", "?s", "?s"
};

static const char* k_i386_group1_names[8] =
{
    "add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"
};

static const char* k_i386_group2_names[8] =
{
    "rol", "ror", "rcl", "rcr", "shl", "shr", "sal", "sar"
};

static const char* k_i386_group3_names[8] =
{
    "test", "test", "not", "neg", "mul", "imul", "div", "idiv"
};

static const char* k_i386_group6_names[8] =
{
    "sldt", "str", "lldt", "ltr", "verr", "verw", NULL, NULL
};

struct I386_Disassembly_Context
{
    const I386_Decode_State* state;
    I386_Disassembler_Record* record;
    u16 cs;
    u32 cs_base;
    int mode;
    bool default32;
    bool i486;
    bool i586;
    bool mmx;
    bool i686;
    bool cpuid;
};

static void append_text(char* output, size_t output_size, size_t& length, const char* text)
{
    if (!IsValidPointer(text) || length >= output_size)
        return;

    size_t remaining = output_size - length;
    int written = snprintf(output + length, remaining, "%s", text);

    if (written < 0)
        return;

    if ((size_t)written >= remaining)
        length = output_size - 1;
    else
        length += (size_t)written;
}

static void append_format(char* output, size_t output_size, size_t& length, const char* format, ...)
{
    if (length >= output_size)
        return;

    size_t remaining = output_size - length;
    va_list arguments;

    va_start(arguments, format);
    int written = vsnprintf(output + length, remaining, format, arguments);
    va_end(arguments);

    if (written < 0)
        return;

    if ((size_t)written >= remaining)
        length = output_size - 1;
    else
        length += (size_t)written;
}

static const char* register_name(int width, int index)
{
    index &= 7;

    if (width == 8)
        return k_i386_register8_names[index];

    if (width == 16)
        return k_i386_register16_names[index];

    return k_i386_register32_names[index];
}

static void append_memory_term(char* expression, size_t expression_size, size_t& length, const char* term)
{
    if (length != 0)
        append_text(expression, expression_size, length, "+");

    append_text(expression, expression_size, length, term);
}

static void append_displacement(char* expression, size_t expression_size, size_t& length, s32 displacement, bool direct,
    bool unsigned_offset, int address_size)
{
    if (direct)
    {
        if (address_size == 2)
            append_format(expression, expression_size, length, "0x%04X", (u16)displacement);
        else
            append_format(expression, expression_size, length, "0x%08X", (u32)displacement);

        return;
    }

    if (displacement > 0 || (unsigned_offset && displacement != 0))
        append_format(expression, expression_size, length, "+0x%X", (u32)displacement);
    else if (displacement < 0)
        append_format(expression, expression_size, length, "-0x%X", 0U - (u32)displacement);
}

static void format_memory(const I386_Decode_State& state, int width, bool pointer, char* output, size_t output_size)
{
    char expression[96] = { };
    size_t expression_length = 0;
    bool direct = false;
    bool unsigned_offset = false;

    if (state.address_size == 2)
    {
        static const char* k_terms[8] =
        {
            "bx+si", "bx+di", "bp+si", "bp+di",
            "si", "di", "bp", "bx"
        };

        direct = state.mod == 0 && state.rm == 6;

        if (!direct)
            append_text(expression, sizeof(expression), expression_length, k_terms[state.rm & 7]);
    }
    else if (state.has_sib)
    {
        bool has_base = !(state.mod == 0 && state.sib_base == 5);

        if (has_base)
        {
            append_memory_term(expression, sizeof(expression), expression_length, register_name(32, state.sib_base));

            // Match the execution decoder's 386 no-index scaling behavior
            if (state.sib_index == 4 && state.sib_scale != 0)
                append_format(expression, sizeof(expression), expression_length, "*%u", 1U << state.sib_scale);
        }

        if (state.sib_index != 4)
        {
            char index[24];

            if (state.sib_scale == 0)
                snprintf(index, sizeof(index), "%s", register_name(32, state.sib_index));
            else
                snprintf(index, sizeof(index), "%s*%u", register_name(32, state.sib_index), 1U << state.sib_scale);

            append_memory_term(expression, sizeof(expression), expression_length, index);
        }

        direct = !has_base && state.sib_index == 4;
        unsigned_offset = !has_base && (state.two_byte || state.opcode != 0x8D);
    }
    else
    {
        direct = state.mod == 0 && state.rm == 5;

        if (!direct)
            append_memory_term(expression, sizeof(expression), expression_length, register_name(32, state.rm));
    }

    append_displacement(expression, sizeof(expression), expression_length, state.displacement, direct, unsigned_offset,
        state.address_size);

    size_t length = 0;

    if (pointer)
    {
        if (width == 8)
            append_text(output, output_size, length, "byte ptr ");
        else if (width == 16)
            append_text(output, output_size, length, "word ptr ");
        else if (width == 32)
            append_text(output, output_size, length, "dword ptr ");
        else if (width == 48)
            append_text(output, output_size, length, "fword ptr ");
        else if (width == 64)
            append_text(output, output_size, length, "qword ptr ");
        else if (width == 80)
            append_text(output, output_size, length, "tbyte ptr ");
    }

    if (state.segment_override < I386_SEGMENT_COUNT)
        append_format(output, output_size, length, "%s:", k_i386_segment_names[state.segment_override]);

    append_format(output, output_size, length, "[%s]", expression);
}

static void format_rm(const I386_Decode_State& state, int width, bool pointer, char* output, size_t output_size)
{
    if (!state.memory_operand)
    {
        snprintf(output, output_size, "%s", register_name(width, state.rm));
        return;
    }

    format_memory(state, width, pointer, output, output_size);
}

static u32 relative_target(const I386_Decode_State& state, bool short_offset)
{
    s32 displacement;

    if (short_offset)
        displacement = (s8)(u8)state.immediate;
    else if (state.operand_size == 2)
        displacement = (s16)(u16)state.immediate;
    else
        displacement = (s32)state.immediate;

    u32 target = state.next_eip + displacement;

    if (state.operand_size == 2)
        target = (u16)target;

    return target;
}

static void set_relative_target(I386_Disassembly_Context& context, bool short_offset, char* output, size_t output_size)
{
    u32 target = relative_target(*context.state, short_offset);

    context.record->jump = true;
    context.record->jump_target_known = true;
    context.record->jump_cs = context.cs;
    context.record->jump_eip = target;
    context.record->jump_linear = context.cs_base + target;

    if (context.state->operand_size == 2)
        snprintf(output, output_size, "0x%04X", target);
    else
        snprintf(output, output_size, "0x%08X", target);
}

static void format_moffs(const I386_Decode_State& state, int width, char* output, size_t output_size)
{
    size_t length = 0;

    if (width == 8)
        append_text(output, output_size, length, "byte ptr ");
    else if (width == 16)
        append_text(output, output_size, length, "word ptr ");
    else
        append_text(output, output_size, length, "dword ptr ");

    if (state.segment_override < I386_SEGMENT_COUNT)
        append_format(output, output_size, length, "%s:", k_i386_segment_names[state.segment_override]);

    if (state.address_size == 2)
        append_format(output, output_size, length, "[0x%04X]", (u16)state.immediate);
    else
        append_format(output, output_size, length, "[0x%08X]", state.immediate);
}

template<size_t count>
static const char* find_extended_format(const I386_Extended_Opcode_Name (&names)[count], u8 opcode)
{
    for (size_t i = 0; i < count; i++)
    {
        if (names[i].opcode == opcode)
            return names[i].name;
    }

    return NULL;
}

static const char* extended_format(u8 opcode, bool i486, bool i586, bool mmx, bool i686)
{
    const char* format = NULL;

    if (i686)
        format = find_extended_format(k_i686_extended_opcode_names, opcode);

    if (mmx && !IsValidPointer(format))
        format = find_extended_format(k_mmx_opcode_names, opcode);

    if (i586 && !IsValidPointer(format))
        format = find_extended_format(k_i586_extended_opcode_names, opcode);

    if (i486 && !IsValidPointer(format))
        format = find_extended_format(k_i486_extended_opcode_names, opcode);

    if (!IsValidPointer(format))
        format = find_extended_format(k_i386_extended_opcode_names, opcode);

    return IsValidPointer(format) ? format : "@invalid";
}

static bool select_x87_flag_format(const I386_Decode_State& state, char* selected, size_t selected_size)
{
    static const char* k_moves[8] =
    {
        "fcmovb", "fcmove", "fcmovbe", "fcmovu", "fcmovnb", "fcmovne", "fcmovnbe", "fcmovnu"
    };

    if (state.opcode < 0xD8 || state.opcode > 0xDF || !X87::IsFlagForm(state.opcode, state.modrm))
        return false;

    const char* name = state.reg < 4 ? k_moves[(state.opcode == 0xDB ? 4 : 0) + state.reg] :
        state.reg == 5 ? "fucomi" : "fcomi";

    snprintf(selected, selected_size, "%s%s st,st(%u)", name, state.opcode == 0xDF ? "p" : "", state.rm);
    return true;
}

static void select_x87_format(const I386_Decode_State& state, char* selected, size_t selected_size)
{
    static const char* k_memory_formats[8][8] =
    {
        { "fadd {M32}", "fmul {M32}", "fcom {M32}", "fcomp {M32}", "fsub {M32}", "fsubr {M32}", "fdiv {M32}",
            "fdivr {M32}" },
        { "fld {M32}", NULL, "fst {M32}", "fstp {M32}", "fldenv {M}", "fldcw {M16}", "fnstenv {M}", "fnstcw {M16}" },
        { "fiadd {M32}", "fimul {M32}", "ficom {M32}", "ficomp {M32}", "fisub {M32}", "fisubr {M32}", "fidiv {M32}",
            "fidivr {M32}" },
        { "fild {M32}", NULL, "fist {M32}", "fistp {M32}", NULL, "fld {M80}", NULL, "fstp {M80}" },
        { "fadd {M64}", "fmul {M64}", "fcom {M64}", "fcomp {M64}", "fsub {M64}", "fsubr {M64}", "fdiv {M64}",
            "fdivr {M64}" },
        { "fld {M64}", NULL, "fst {M64}", "fstp {M64}", "frstor {M}", NULL, "fnsave {M}", "fnstsw {M16}" },
        { "fiadd {M16}", "fimul {M16}", "ficom {M16}", "ficomp {M16}", "fisub {M16}", "fisubr {M16}", "fidiv {M16}",
            "fidivr {M16}" },
        { "fild {M16}", NULL, "fist {M16}", "fistp {M16}", "fbld {M80}", "fild {M64}", "fbstp {M80}", "fistp {M64}" }
    };

    if (state.memory_operand)
    {
        const char* format = k_memory_formats[state.opcode - 0xD8][state.reg];
        snprintf(selected, selected_size, "%s", IsValidPointer(format) ? format : "@invalid");
        return;
    }

    u8 index = state.rm;

    if (state.opcode == 0xD8)
    {
        static const char* k_names[8] = { "fadd", "fmul", "fcom", "fcomp", "fsub", "fsubr", "fdiv", "fdivr" };

        if (state.reg == 2 || state.reg == 3)
            snprintf(selected, selected_size, "%s st(%u)", k_names[state.reg], index);
        else
            snprintf(selected, selected_size, "%s st,st(%u)", k_names[state.reg], index);

        return;
    }

    if (state.opcode == 0xD9)
    {
        static const char* k_d9_e0_names[8] = { "fchs", "fabs", NULL, NULL, "ftst", "fxam", NULL, NULL };
        static const char* k_d9_e8_names[8] = { "fld1", "fldl2t", "fldl2e", "fldpi", "fldlg2", "fldln2", "fldz", NULL };
        static const char* k_d9_f0_names[16] =
        {
            "f2xm1", "fyl2x", "fptan", "fpatan", "fxtract", "fprem1", "fdecstp", "fincstp",
            "fprem", "fyl2xp1", "fsqrt", "fsincos", "frndint", "fscale", "fsin", "fcos"
        };

        if (state.reg == 0)
            snprintf(selected, selected_size, "fld st(%u)", index);
        else if (state.reg == 1)
            snprintf(selected, selected_size, "fxch st(%u)", index);
        else if (state.reg == 3)
            snprintf(selected, selected_size, "fstp1 st(%u)", index);
        else if (state.modrm == 0xD0)
            snprintf(selected, selected_size, "fnop");
        else if (state.modrm >= 0xE0 && state.modrm <= 0xE7 && IsValidPointer(k_d9_e0_names[index]))
            snprintf(selected, selected_size, "%s", k_d9_e0_names[index]);
        else if (state.modrm >= 0xE8 && state.modrm <= 0xEF && IsValidPointer(k_d9_e8_names[index]))
            snprintf(selected, selected_size, "%s", k_d9_e8_names[index]);
        else if (state.modrm >= 0xF0)
            snprintf(selected, selected_size, "%s", k_d9_f0_names[state.modrm - 0xF0]);
        else
            snprintf(selected, selected_size, "@invalid");

        return;
    }

    if (state.opcode == 0xDA && state.modrm == 0xE9)
    {
        snprintf(selected, selected_size, "fucompp");
        return;
    }

    if (state.opcode == 0xDB && state.modrm >= 0xE0 && state.modrm <= 0xE4)
    {
        static const char* k_names[5] = { "fneni", "fndisi", "fnclex", "fninit", "fnsetpm" };

        snprintf(selected, selected_size, "%s", k_names[state.modrm - 0xE0]);
        return;
    }

    if (state.opcode == 0xDC)
    {
        static const char* k_names[8] = { "fadd", "fmul", "fcom2", "fcomp3", "fsubr", "fsub", "fdivr", "fdiv" };

        if (state.reg == 2 || state.reg == 3)
            snprintf(selected, selected_size, "%s st(%u)", k_names[state.reg], index);
        else
            snprintf(selected, selected_size, "%s st(%u),st", k_names[state.reg], index);

        return;
    }

    if (state.opcode == 0xDD)
    {
        static const char* k_names[8] = { "ffree", "fxch4", "fst", "fstp", "fucom", "fucomp", NULL, NULL };

        if (IsValidPointer(k_names[state.reg]))
            snprintf(selected, selected_size, "%s st(%u)", k_names[state.reg], index);
        else
            snprintf(selected, selected_size, "@invalid");

        return;
    }

    if (state.opcode == 0xDE)
    {
        static const char* k_names[8] = { "faddp", "fmulp", NULL, NULL, "fsubrp", "fsubp", "fdivrp", "fdivp" };

        if (state.modrm == 0xD9)
            snprintf(selected, selected_size, "fcompp");
        else if (state.reg == 2)
            snprintf(selected, selected_size, "fcomp5 st(%u)", index);
        else if (IsValidPointer(k_names[state.reg]))
            snprintf(selected, selected_size, "%s st(%u),st", k_names[state.reg], index);
        else
            snprintf(selected, selected_size, "@invalid");

        return;
    }

    if (state.opcode == 0xDF)
    {
        static const char* k_names[4] = { "ffreep", "fxch7", "fstp8", "fstp9" };

        if (state.modrm == 0xE0)
            snprintf(selected, selected_size, "fnstsw ax");
        else if (state.reg < 4)
            snprintf(selected, selected_size, "%s st(%u)", k_names[state.reg], index);
        else
            snprintf(selected, selected_size, "@invalid");

        return;
    }

    snprintf(selected, selected_size, "@invalid");
}

static const char* select_group_format(const I386_Decode_State& state, const char* format, char* selected,
    size_t selected_size, bool i486)
{
    if (strcmp(format, "@x87") == 0)
        select_x87_format(state, selected, selected_size);
    else if (strcmp(format, "@g1b") == 0)
        snprintf(selected, selected_size, "%s {Eb},{Ib}", k_i386_group1_names[state.reg]);
    else if (strcmp(format, "@g1v") == 0)
        snprintf(selected, selected_size, "%s {Ev},{Iv}", k_i386_group1_names[state.reg]);
    else if (strcmp(format, "@g1s") == 0)
        snprintf(selected, selected_size, "%s {Ev},{Is}", k_i386_group1_names[state.reg]);
    else if (strcmp(format, "@g2bi") == 0)
        snprintf(selected, selected_size, "%s {Eb},{Ib}", k_i386_group2_names[state.reg]);
    else if (strcmp(format, "@g2vi") == 0)
        snprintf(selected, selected_size, "%s {Ev},{Ib}", k_i386_group2_names[state.reg]);
    else if (strcmp(format, "@g2b1") == 0)
        snprintf(selected, selected_size, "%s {Eb},1", k_i386_group2_names[state.reg]);
    else if (strcmp(format, "@g2v1") == 0)
        snprintf(selected, selected_size, "%s {Ev},1", k_i386_group2_names[state.reg]);
    else if (strcmp(format, "@g2bc") == 0)
        snprintf(selected, selected_size, "%s {Eb},cl", k_i386_group2_names[state.reg]);
    else if (strcmp(format, "@g2vc") == 0)
        snprintf(selected, selected_size, "%s {Ev},cl", k_i386_group2_names[state.reg]);
    else if (strcmp(format, "@g3b") == 0)
        snprintf(selected, selected_size, state.reg <= 1 ? "%s {Eb},{Ib}" : "%s {Eb}", k_i386_group3_names[state.reg]);
    else if (strcmp(format, "@g3v") == 0)
        snprintf(selected, selected_size, state.reg <= 1 ? "%s {Ev},{Iv}" : "%s {Ev}", k_i386_group3_names[state.reg]);
    else if (strcmp(format, "@g4") == 0)
    {
        if (state.reg <= 1)
            snprintf(selected, selected_size, "%s {Eb}", state.reg == 0 ? "inc" : "dec");
        else
            snprintf(selected, selected_size, "@invalid");
    }
    else if (strcmp(format, "@g5") == 0)
    {
        static const char* k_formats[8] =
        {
            "inc {Ev}", "dec {Ev}", "call {Ev}", "call {FAR}{Mp}", "jmp {Ev}", "jmp {FAR}{Mp}", "push {Ev}", "@invalid"
        };

        snprintf(selected, selected_size, "%s", k_formats[state.reg]);
    }
    else if (strcmp(format, "@g6") == 0)
    {
        const char* name = k_i386_group6_names[state.reg];

        if (IsValidPointer(name))
            snprintf(selected, selected_size, "%s {Ew}", name);
        else
            snprintf(selected, selected_size, "@invalid");
    }
    else if (strcmp(format, "@g7") == 0)
    {
        static const char* k_formats[8] =
        {
            "sgdt {Ms}", "sidt {Ms}", "lgdt {Ms}", "lidt {Ms}", "smsw {EwRv}", "@invalid", "lmsw {Ew}", "@invalid"
        };

        snprintf(selected, selected_size, "%s", i486 && state.reg == 7 ? "invlpg {M}" : k_formats[state.reg]);
    }
    else if (strncmp(format, "@mmx", 4) == 0)
    {
        const char* name = state.reg == 2 ? "psrl" : state.reg == 4 && format[4] != 'q' ? "psra" :
            state.reg == 6 ? "psll" : NULL;

        if (IsValidPointer(name) && !state.memory_operand)
            snprintf(selected, selected_size, "%s%c {Qq},{Ib}", name, format[4]);
        else
            snprintf(selected, selected_size, "@invalid");
    }
    else if (strcmp(format, "@g8") == 0)
    {
        static const char* k_names[8] = { NULL, NULL, NULL, NULL, "bt", "bts", "btr", "btc" };

        if (IsValidPointer(k_names[state.reg]))
            snprintf(selected, selected_size, "%s {Ev},{Ib}", k_names[state.reg]);
        else
            snprintf(selected, selected_size, "@invalid");
    }
    else
        return format;

    return selected;
}

static void expand_token(const char* token, I386_Disassembly_Context& context, char* output, size_t output_size)
{
    const I386_Decode_State& state = *context.state;
    int operand_width = state.operand_size * 8;

    if (strcmp(token, "Eb") == 0)
        format_rm(state, 8, true, output, output_size);
    else if (strcmp(token, "Ew") == 0)
        format_rm(state, 16, true, output, output_size);
    else if (strcmp(token, "EwRv") == 0)
        format_rm(state, state.memory_operand ? 16 : operand_width, true, output, output_size);
    else if (strcmp(token, "Ev") == 0)
        format_rm(state, operand_width, true, output, output_size);
    else if (strcmp(token, "E?") == 0)
        format_rm(state, operand_width, false, output, output_size);
    else if (strcmp(token, "Ed") == 0)
        format_rm(state, 32, true, output, output_size);
    else if (strcmp(token, "Pq") == 0)
        snprintf(output, output_size, "mm%u", state.reg);
    else if ((strcmp(token, "Qq") == 0 || strcmp(token, "Qd") == 0) && !state.memory_operand)
        snprintf(output, output_size, "mm%u", state.rm);
    else if (strcmp(token, "Qq") == 0)
        format_memory(state, 64, true, output, output_size);
    else if (strcmp(token, "Qd") == 0)
        format_memory(state, 32, true, output, output_size);
    else if (strcmp(token, "M") == 0)
        format_memory(state, 0, false, output, output_size);
    else if (strcmp(token, "M16") == 0)
        format_memory(state, 16, true, output, output_size);
    else if (strcmp(token, "M32") == 0)
        format_memory(state, 32, true, output, output_size);
    else if (strcmp(token, "M64") == 0)
        format_memory(state, 64, true, output, output_size);
    else if (strcmp(token, "M80") == 0)
        format_memory(state, 80, true, output, output_size);
    else if (strcmp(token, "Ma") == 0)
        format_memory(state, operand_width * 2, true, output, output_size);
    else if (strcmp(token, "Mp") == 0)
        format_memory(state, operand_width + 16, true, output, output_size);
    else if (strcmp(token, "Ms") == 0)
        format_memory(state, 48, true, output, output_size);
    else if (strcmp(token, "Gb") == 0)
        snprintf(output, output_size, "%s", register_name(8, state.reg));
    else if (strcmp(token, "Gw") == 0)
        snprintf(output, output_size, "%s", register_name(16, state.reg));
    else if (strcmp(token, "Gv") == 0)
        snprintf(output, output_size, "%s", register_name(operand_width, state.reg));
    else if (strcmp(token, "Rd") == 0)
        snprintf(output, output_size, "%s", register_name(32, state.rm));
    else if (strcmp(token, "Sw") == 0)
        snprintf(output, output_size, "%s", k_i386_segment_names[state.reg]);
    else if (strcmp(token, "Cd") == 0)
        snprintf(output, output_size, "cr%u", state.reg);
    else if (strcmp(token, "Dd") == 0)
        snprintf(output, output_size, "dr%u", state.reg);
    else if (strcmp(token, "Td") == 0)
        snprintf(output, output_size, "tr%u", state.reg);
    else if (strcmp(token, "FAR") == 0)
        snprintf(output, output_size, "far ");
    else if (strcmp(token, "r8") == 0)
        snprintf(output, output_size, "%s", register_name(8, state.opcode));
    else if (strcmp(token, "rV") == 0)
        snprintf(output, output_size, "%s", register_name(operand_width, state.two_byte ? state.opcode2 : state.opcode));
    else if (strcmp(token, "eAX") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "ax" : "eax");
    else if (strcmp(token, "Ib") == 0)
        snprintf(output, output_size, "0x%02X", (u8)state.immediate);
    else if (strcmp(token, "Ib2") == 0)
        snprintf(output, output_size, "0x%02X", (u8)state.immediate2);
    else if (strcmp(token, "Iw") == 0)
        snprintf(output, output_size, "0x%04X", (u16)state.immediate);
    else if (strcmp(token, "Iv") == 0)
    {
        if (operand_width == 16)
            snprintf(output, output_size, "0x%04X", (u16)state.immediate);
        else
            snprintf(output, output_size, "0x%08X", state.immediate);
    }
    else if (strcmp(token, "Is") == 0)
    {
        s8 value = (s8)(u8)state.immediate;

        if (value < 0)
            snprintf(output, output_size, "-0x%02X", (u32)(0 - (s32)value));
        else
            snprintf(output, output_size, "0x%02X", (u32)value);
    }
    else if (strcmp(token, "Jb") == 0)
        set_relative_target(context, true, output, output_size);
    else if (strcmp(token, "Jv") == 0)
        set_relative_target(context, false, output, output_size);
    else if (strcmp(token, "Ap") == 0)
    {
        context.record->jump = true;
        context.record->jump_far = true;
        context.record->jump_cs = (u16)state.immediate2;
        context.record->jump_eip = operand_width == 16 ? (u16)state.immediate : state.immediate;

        if (context.mode != I386_MODE_PROTECTED)
        {
            context.record->jump_target_known = true;
            context.record->jump_linear = ((u32)context.record->jump_cs << 4) + context.record->jump_eip;
        }

        snprintf(output, output_size, "0x%04X:0x%0*X", context.record->jump_cs, operand_width == 16 ? 4 : 8,
            context.record->jump_eip);
    }
    else if (strcmp(token, "Ob") == 0)
        format_moffs(state, 8, output, output_size);
    else if (strcmp(token, "Ov") == 0)
        format_moffs(state, operand_width, output, output_size);
    else if (strcmp(token, "PUSHA") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "pusha" : "pushad");
    else if (strcmp(token, "POPA") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "popa" : "popad");
    else if (strcmp(token, "CBW") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "cbw" : "cwde");
    else if (strcmp(token, "CWD") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "cwd" : "cdq");
    else if (strcmp(token, "PUSHF") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "pushf" : "pushfd");
    else if (strcmp(token, "POPF") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "popf" : "popfd");
    else if (strcmp(token, "IRET") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "iret" : "iretd");
    else if (strcmp(token, "INSv") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "insw" : "insd");
    else if (strcmp(token, "OUTSv") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "outsw" : "outsd");
    else if (strcmp(token, "MOVSv") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "movsw" : "movsd");
    else if (strcmp(token, "CMPSv") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "cmpsw" : "cmpsd");
    else if (strcmp(token, "STOSv") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "stosw" : "stosd");
    else if (strcmp(token, "LODSv") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "lodsw" : "lodsd");
    else if (strcmp(token, "SCASv") == 0)
        snprintf(output, output_size, "%s", operand_width == 16 ? "scasw" : "scasd");
    else if (strcmp(token, "JCXZ") == 0)
        snprintf(output, output_size, "%s", state.address_size == 2 ? "jcxz" : "jecxz");
    else
        snprintf(output, output_size, "{%s}", token);
}

static void mark_control_flow(const I386_Decode_State& state, I386_Disassembler_Record& record)
{
    u8 opcode = state.two_byte ? state.opcode2 : state.opcode;

    if (state.two_byte)
        return;

    if (opcode == 0x9A || opcode == 0xE8 || (opcode == 0xFF && (state.reg == 2 || state.reg == 3)))
        record.subroutine = true;

    if (opcode == 0xC2 || opcode == 0xC3 || opcode == 0xCA || opcode == 0xCB || opcode == 0xCF)
    {
        record.returns = true;
        record.unconditional = true;
    }

    if (opcode == 0xE9 || opcode == 0xEA || opcode == 0xEB || (opcode == 0xFF && (state.reg == 4 || state.reg == 5)))
    {
        record.jump = true;
        record.unconditional = true;
    }

    if (opcode == 0xFF && (state.reg == 2 || state.reg == 3))
        record.jump = true;
}

// Encoding rules only: protected-mode instructions keep their mnemonic in other modes, because look-ahead
// disassembly cannot know the mode the code will run in
static bool valid_encoding(const I386_Decode_State& state, bool i486, bool i586, bool cpuid)
{
    if (state.invalid_lock)
        return false;

    if (state.two_byte)
    {
        switch (state.opcode2)
        {
            case 0x01:
                return (state.reg > 3 && state.reg != 7) || state.memory_operand;
            case 0x07:
                return !i486;
            case 0x10:
            case 0x11:
            case 0x12:
            case 0x13:
                return !i586;
            case 0x20:
            case 0x22:
                return state.reg == 0 || state.reg == 2 || state.reg == 3 || (i586 && state.reg == 4);
            case 0x24:
            case 0x26:
                return !i586 && state.reg >= (i486 ? 3 : 6);
            case 0xA2:
                return cpuid;
            case 0xC7:
                return state.memory_operand && state.reg == 1;
            case 0xB2:
            case 0xB4:
            case 0xB5:
                return state.memory_operand;
        }
    }
    else
    {
        switch (state.opcode)
        {
            case 0x62:
            case 0x8D:
            case 0xC4:
            case 0xC5:
                return state.memory_operand;
            case 0x8C:
                return state.reg < I386_SEGMENT_COUNT;
            case 0x8E:
                return state.reg < I386_SEGMENT_COUNT && state.reg != I386_SEGMENT_CS;
            case 0x8F:
            case 0xC6:
            case 0xC7:
                return state.reg == 0;
            case 0xFF:
                return (state.reg != 3 && state.reg != 5) || state.memory_operand;
        }
    }

    return true;
}

static bool operand_size_hidden(const I386_Decode_State& state)
{
    if (state.two_byte)
    {
        u8 opcode = state.opcode2;

        return opcode == 0xA0 || opcode == 0xA1 || opcode == 0xA8 || opcode == 0xA9 ||
            (opcode >= 0x80 && opcode <= 0x8F) || (opcode == 0x01 && state.reg <= 3);
    }

    switch (state.opcode)
    {
        case 0x06:
        case 0x07:
        case 0x0E:
        case 0x16:
        case 0x17:
        case 0x1E:
        case 0x1F:
        case 0x68:
        case 0x6A:
        case 0x9A:
        case 0xC2:
        case 0xC3:
        case 0xC8:
        case 0xC9:
        case 0xCA:
        case 0xCB:
        case 0xE0:
        case 0xE1:
        case 0xE2:
        case 0xE3:
        case 0xE8:
        case 0xE9:
        case 0xEA:
        case 0xEB:
            return true;
        case 0xD9:
        case 0xDD:
            return state.memory_operand && (state.reg == 4 || state.reg == 6);
    }

    return (state.opcode & 0xF0) == 0x70;
}

static void format_instruction(I386_Disassembly_Context& context, char* output, size_t output_size)
{
    const I386_Decode_State& state = *context.state;
    const char* format = state.two_byte ? extended_format(state.opcode2, context.i486, context.i586, context.mmx, context.i686) :
        k_i386_opcode_names[state.opcode];
    char selected[96];

    if (context.i686 && select_x87_flag_format(state, selected, sizeof(selected)))
        format = selected;
    else
        format = select_group_format(state, format, selected, sizeof(selected), context.i486);

    if (!valid_encoding(state, context.i486, context.i586, context.cpuid))
        format = "@invalid";

    context.record->invalid = format[0] == '@';

    size_t length = 0;

    if (context.record->invalid)
    {
        append_text(output, output_size, length, "db ");

        for (u32 i = 0; i < state.length; i++)
            append_format(output, output_size, length, i == 0 ? "0x%02X" : ",0x%02X", state.bytes[i]);

        return;
    }

    if (state.lock)
        append_text(output, output_size, length, "lock ");

    if (state.repeat == 2)
        append_text(output, output_size, length, "repne ");
    else if (state.repeat == 3)
        append_text(output, output_size, length, "rep ");

    mark_control_flow(state, *context.record);

    if ((state.operand_size == 4) != context.default32 && operand_size_hidden(state))
        append_format(output, output_size, length, "data%d ", state.operand_size * 8);

    // Instructions with implicit memory or counter registers show the address size and segment they use
    // An override on an instruction without memory operands shows too
    // The ES:DI destination of a string doesn't take one
    if (!state.two_byte)
    {
        u8 opcode = state.opcode;
        bool string_source = opcode == 0x6E || opcode == 0x6F || (opcode >= 0xA4 && opcode <= 0xA7) ||
            opcode == 0xAC || opcode == 0xAD || opcode == 0xD7;
        bool string_destination = opcode == 0x6C || opcode == 0x6D || opcode == 0xAA || opcode == 0xAB ||
            opcode == 0xAE || opcode == 0xAF;
        bool counter = opcode >= 0xE0 && opcode <= 0xE2;
        bool moffs = opcode >= 0xA0 && opcode <= 0xA3;

        if ((string_source || string_destination || counter) && (state.address_size == 4) != context.default32)
            append_format(output, output_size, length, "addr%d ", state.address_size * 8);

        if (state.segment_override < I386_SEGMENT_COUNT &&
            (string_source || (!state.memory_operand && !moffs && !string_destination)))
            append_format(output, output_size, length, "%s ", k_i386_segment_names[state.segment_override]);
    }
    else if (state.segment_override < I386_SEGMENT_COUNT && !state.memory_operand)
        append_format(output, output_size, length, "%s ", k_i386_segment_names[state.segment_override]);

    const char* cursor = format;

    while (*cursor != 0)
    {
        if (*cursor != '{')
        {
            char value[2] = { *cursor, 0 };

            append_text(output, output_size, length, value);
            cursor++;
            continue;
        }

        const char* end = strchr(cursor + 1, '}');

        if (!IsValidPointer(end))
        {
            append_text(output, output_size, length, cursor);
            break;
        }

        char token[16];
        size_t token_length = (size_t)(end - cursor - 1);

        if (token_length >= sizeof(token))
            token_length = sizeof(token) - 1;

        memcpy(token, cursor + 1, token_length);
        token[token_length] = 0;

        char expanded[128] = { };

        expand_token(token, context, expanded, sizeof(expanded));
        append_text(output, output_size, length, expanded);
        cursor = end + 1;
    }
}

static void uppercase_intel_identifiers(char* text)
{
    for (size_t i = 0; text[i] != 0; i++)
    {
        if (text[i] < 'a' || text[i] > 'z')
            continue;

        if (text[i] == 'x' && i > 0 && text[i - 1] == '0')
            continue;

        text[i] = (char)(text[i] - 'a' + 'A');
    }
}

static bool set_auto_symbol(I386_Disassembler_Record& record, bool subroutine)
{
    // A location first reached by a jump becomes a subroutine once something calls it
    bool upgrade = subroutine && strncmp(record.auto_symbol, "LOC_", 4) == 0;

    if (record.auto_symbol[0] != 0 && !upgrade)
        return false;

    snprintf(record.auto_symbol, sizeof(record.auto_symbol), "%s_%08X", subroutine ? "SUB" : "LOC", record.linear);
    return true;
}

I386_Disassembler_Record* I386::Disassemble(u32 eip)
{
    return Disassemble(m_state.segments[I386_SEGMENT_CS], eip);
}

I386_Disassembler_Record* I386::Disassemble(const I386_Segment& code_segment, u32 eip)
{
    u32 linear = code_segment.base + eip;

    I386_Disassembler_Record* current = GetDisassemblerRecord(linear);

    if (IsValidPointer(current) && current->eip == eip && IsDisassemblerRecordCurrent(*current, code_segment))
        return current;

    I386_Disassembler_Record decoded;

    m_disassembler_generation++;

    if (!FormatDisassemblerRecord(code_segment, eip, decoded))
    {
        if (IsValidPointer(current))
        {
            // Preserve symbols, but stop exposing the old instruction as valid
            ReleaseLabelReference(*current);
            current->name[0] = 0;
            current->size = 0;
        }

        return NULL;
    }

    u64 new_end = (u64)linear + decoded.size;
    u32 max_previous_length = GT_I386_MAX_INSTRUCTION_LENGTH - 1;
    u32 first_overlap = linear >= max_previous_length ? linear - max_previous_length : 0;
    std::map<u32, I386_Disassembler_Record>::iterator existing = m_disassembler_records.lower_bound(first_overlap);

    // Drop the records of other instructions that overlap the new one
    // A record with a label keeps it as a symbol-only record
    while (existing != m_disassembler_records.end() && (u64)existing->first < new_end)
    {
        u64 existing_end = (u64)existing->first + existing->second.size;
        bool overlaps = existing->first != linear && existing->second.size > 0 && existing_end > linear;

        if (overlaps)
        {
            ReleaseLabelReference(existing->second);

            if (existing->second.auto_symbol[0] != 0)
            {
                existing->second.name[0] = 0;
                existing->second.size = 0;
                existing++;
            }
            else
            {
                SetDisassemblerRecord(existing->first, NULL);
                existing = m_disassembler_records.erase(existing);
            }
        }
        else
            existing++;
    }

    I386_Disassembler_Record& record = m_disassembler_records[linear];

    SetDisassemblerRecord(linear, &record);
    ReleaseLabelReference(record);
    memcpy(decoded.auto_symbol, record.auto_symbol, sizeof(decoded.auto_symbol));
    decoded.jump_references = record.jump_references;
    decoded.call_references = record.call_references;
    decoded.label_executed = record.label_executed;
    record = decoded;

    if (record.linear == 0xFFFFFFF0U && record.auto_symbol[0] == 0)
    {
        snprintf(record.auto_symbol, sizeof(record.auto_symbol), "RESET");
        record.label_executed = true;
    }

    if (record.jump && record.jump_target_known)
        AddLabelReference(record);

    return &record;
}

void I386::AddLabelReference(I386_Disassembler_Record& source)
{
    I386_Disassembler_Record& target = GetOrCreateDisassemblerRecord(source.jump_linear, source.jump_cs, source.jump_eip);

    if (source.subroutine)
        target.call_references++;
    else
        target.jump_references++;

    source.references_target = true;
    set_auto_symbol(target, source.subroutine);
}

void I386::ReleaseLabelReference(I386_Disassembler_Record& source)
{
    if (!source.references_target)
        return;

    source.references_target = false;

    std::map<u32, I386_Disassembler_Record>::iterator target = m_disassembler_records.find(source.jump_linear);

    if (target == m_disassembler_records.end())
        return;

    I386_Disassembler_Record& label = target->second;
    u32& references = source.subroutine ? label.call_references : label.jump_references;

    if (references > 0)
        references--;

    if (label.label_executed)
        return;

    m_disassembler_generation++;

    if (label.call_references == 0 && label.jump_references == 0)
    {
        label.auto_symbol[0] = 0;

        if (label.size == 0 && label.name[0] == 0)
        {
            SetDisassemblerRecord(target->first, NULL);
            m_disassembler_records.erase(target);
        }
    }
    else if (label.call_references == 0 && strncmp(label.auto_symbol, "SUB_", 4) == 0)
        snprintf(label.auto_symbol, sizeof(label.auto_symbol), "LOC_%08X", label.linear);
}

// Decodes into a caller record without touching the record map, symbols or the cache
bool I386::DisassemblePassive(const I386_Segment& code_segment, u32 eip, I386_Disassembler_Record& record)
{
    return FormatDisassemblerRecord(code_segment, eip, record);
}

bool I386::FormatDisassemblerRecord(const I386_Segment& code_segment, u32 eip, I386_Disassembler_Record& record)
{
    I386_Decode_State state;

    memset(&record, 0, sizeof(record));

    if (!DecodeInstructionForDebugger(code_segment, eip, state))
        return false;

    record.cs = code_segment.selector;
    record.eip = eip;
    record.linear = code_segment.base + eip;
    record.size = state.length;
    record.mode = m_state.execution_mode;
    record.default32 = (code_segment.attributes & I386_SEGMENT_DEFAULT_32) != 0;

    u32 position = 0;

    while (position < state.length && I386IsPrefixByte(state.bytes[position]))
        position++;

    position += (state.two_byte ? 2 : 1) + (state.has_modrm ? 1 : 0) + (state.has_sib ? 1 : 0);
    record.operands_offset = (u8)MIN(position, (u32)state.length);

    memcpy(record.opcodes, state.bytes, state.length);
    snprintf(record.segment, sizeof(record.segment), "%04X", record.cs);
    FormatDisassemblerText(state, record, code_segment.base);
    return true;
}

void I386::FormatDisassemblerText(const I386_Decode_State& state, I386_Disassembler_Record& record, u32 cs_base)
{
    hex_encode(state.bytes, state.length, record.bytes, sizeof(record.bytes), true, ' ');

    I386_Disassembly_Context context;
    context.state = &state;
    context.record = &record;
    context.cs = record.cs;
    context.cs_base = cs_base;
    context.mode = record.mode;
    context.default32 = record.default32;
    context.i486 = m_i486;
    context.i586 = m_i586;
    context.mmx = m_mmx;
    context.i686 = m_i686;
    context.cpuid = m_cpuid;

    format_instruction(context, record.name, sizeof(record.name));
    uppercase_intel_identifiers(record.name);
}

bool I386::UpdateDisassemblerRecordBytes(I386_Disassembler_Record& record, const u8* bytes)
{
    if (record.jump || record.subroutine || record.returns)
        return false;

    if (memcmp(bytes, record.opcodes, record.operands_offset) != 0)
    {
        u32 modrm = (u32)record.operands_offset - 1;
        u32 position = 0;
        I386_Decode_State state;

        if (memcmp(bytes, record.opcodes, modrm) != 0 || (bytes[modrm] & 0xC0) != 0xC0 ||
            ((bytes[modrm] ^ record.opcodes[modrm]) & 0xF8) != 0 ||
            !DecodeInstructionBytes(bytes, (u32)record.size, record.eip, record.default32, state) ||
            state.length != record.size || !state.has_modrm)
            return false;

        while (position < state.length && I386IsPrefixByte(state.bytes[position]))
            position++;

        if (position + (state.two_byte ? 2 : 1) != modrm)
            return false;
    }

    memcpy(record.opcodes, bytes, (size_t)record.size);
    record.text_pending = true;
    return true;
}

void I386::FormatDisassemblerRecordText(u32 linear)
{
    I386_Disassembler_Record* record = GetDisassemblerRecord(linear);

    if (!IsValidPointer(record) || !record->text_pending)
        return;

    I386_Decode_State state;

    record->text_pending = false;

    if (DecodeInstructionBytes(record->opcodes, (u32)record->size, record->eip, record->default32, state))
        FormatDisassemblerText(state, *record, record->linear - record->eip);
}

// A record created only for a symbol has no instruction yet
I386_Disassembler_Record& I386::GetOrCreateDisassemblerRecord(u32 linear, u16 cs, u32 eip)
{
    std::map<u32, I386_Disassembler_Record>::iterator record = m_disassembler_records.lower_bound(linear);

    if (record == m_disassembler_records.end() || record->first != linear)
    {
        m_disassembler_generation++;
        record = m_disassembler_records.insert(record, std::make_pair(linear, I386_Disassembler_Record()));
        record->second.cs = cs;
        record->second.eip = eip;
        record->second.linear = linear;
        SetDisassemblerRecord(linear, &record->second);
    }

    return record->second;
}

void I386::DisassembleAhead(int count)
{
    DisassembleAhead(m_state.eip, count);
}

void I386::DisassembleAhead(u32 start_eip, int count, int depth)
{
    // Retain the main span and share one extra span across all branch paths
    int branch_budget = count;

    DisassembleAhead(m_state.segments[I386_SEGMENT_CS], start_eip, count, depth, branch_budget);
}

void I386::DisassembleAhead(const I386_Segment& code_segment, u32 start_eip, int count, int depth, int& branch_budget)
{
    if (count <= 0 || depth > 3)
        return;

    u32 eip = start_eip;

    for (int i = 0; i < count; i++)
    {
        if (depth > 0)
        {
            if (branch_budget <= 0)
                break;

            branch_budget--;
        }

        I386_Disassembler_Record* record = Disassemble(code_segment, eip);

        if (!IsValidPointer(record) || record->size <= 0)
            break;

        bool follow_jump = record->jump && record->jump_target_known;
        bool jump_far = record->jump_far;
        bool unconditional = record->unconditional;
        u16 jump_cs = record->jump_cs;
        u32 jump_eip = record->jump_eip;
        u32 instruction_size = (u32)record->size;
        const I386_Segment& current_code = m_state.segments[I386_SEGMENT_CS];
        bool current_instruction = eip == m_state.eip && code_segment.selector == current_code.selector &&
            code_segment.base == current_code.base && code_segment.limit == current_code.limit &&
            code_segment.attributes == current_code.attributes;

        if (follow_jump && (jump_far || jump_eip != eip))
        {
            int branch_count = count / 2;

            if (jump_far && current_instruction && m_state.execution_mode != I386_MODE_PROTECTED)
            {
                I386_Segment target_segment = code_segment;

                target_segment.selector = jump_cs;
                target_segment.base = (u32)jump_cs << 4;

                if (m_state.execution_mode == I386_MODE_VM86)
                {
                    target_segment.limit = 0xFFFF;
                    target_segment.attributes = I386_SEGMENT_PRESENT | I386_SEGMENT_READABLE |
                        I386_SEGMENT_EXECUTABLE | I386_SEGMENT_SYSTEM | (2U << I386_SEGMENT_TYPE_SHIFT);
                    target_segment.dpl = 3;
                }

                DisassembleAhead(target_segment, jump_eip, branch_count, depth + 1, branch_budget);
            }
            else if (!jump_far)
                DisassembleAhead(code_segment, jump_eip, branch_count, depth + 1, branch_budget);
        }

        if (unconditional)
            break;

        eip += instruction_size;
    }
}

void I386::DisassembleExecuted(const I386_Segment& code, u32 eip)
{
    u32 linear = code.base + eip;
    I386_Disassembler_Record* record = GetDisassemblerRecord(linear);

    if (IsValidPointer(record) && record->eip == eip && record->size > 0 && record->cs == code.selector &&
        record->mode == m_state.execution_mode && record->default32 == ((code.attributes & I386_SEGMENT_DEFAULT_32) != 0))
    {
        const u8* bytes = PeekReadHost(linear, (u32)record->size);

        if (IsValidPointer(bytes))
        {
            if (memcmp(bytes, record->opcodes, (size_t)record->size) == 0 || UpdateDisassemblerRecordBytes(*record, bytes))
                return;
        }
        else if (IsDisassemblerRecordCurrent(*record, code))
            return;
    }

    Disassemble(code, eip);
}

void I386::SetDisassemblerRecord(u32 linear, I386_Disassembler_Record* record)
{
    if (!IsValidPointer(m_disassembler_pages))
        m_disassembler_pages = new I386_Disassembler_Record**[k_i386_disassembler_pages]();

    I386_Disassembler_Record**& page = m_disassembler_pages[linear >> 12];

    if (!IsValidPointer(page))
        page = new I386_Disassembler_Record*[k_i386_disassembler_page_size]();

    page[linear & (k_i386_disassembler_page_size - 1)] = record;
}

void I386::ClearDisassemblerPages()
{
    if (!IsValidPointer(m_disassembler_pages))
        return;

    for (u32 i = 0; i < k_i386_disassembler_pages; i++)
        SafeDeleteArray(m_disassembler_pages[i]);
}

// Same selector, decoding mode and bytes as when the record was formatted
bool I386::IsDisassemblerRecordCurrent(const I386_Disassembler_Record& record, const I386_Segment& code_segment) const
{
    if (record.size <= 0 || record.cs != code_segment.selector || record.mode != m_state.execution_mode ||
        record.default32 != ((code_segment.attributes & I386_SEGMENT_DEFAULT_32) != 0) ||
        (code_segment.attributes & I386_SEGMENT_PRESENT) == 0 || (u64)record.eip + record.size - 1 > code_segment.limit)
        return false;

    u8 queued[GT_I386_MAX_INSTRUCTION_LENGTH];
    u32 count = 0;

    if (PeekNextPrefetch(code_segment, record.eip, queued, count))
        return (u32)record.size <= count && memcmp(queued, record.opcodes, (size_t)record.size) == 0;

    u32 physical = 0;

    // An instruction inside one page is checked through a single translation
    if ((record.linear & 0xFFF) + (u32)record.size <= 0x1000 && TryTranslateLinear(record.linear, physical))
    {
        const u8* bytes = m_memory->GetPhysicalReadSpan(physical, (u32)record.size);

        if (IsValidPointer(bytes))
            return memcmp(bytes, record.opcodes, (size_t)record.size) == 0;
    }

    for (int i = 0; i < record.size; i++)
    {
        u8 value = 0;

        if (!TryPeekLinear(record.linear + (u32)i, value) || value != record.opcodes[i])
            return false;
    }

    return true;
}

I386_Disassembler_Record* I386::GetDisassemblerRecord(u32 linear)
{
    if (!IsValidPointer(m_disassembler_pages))
        return NULL;

    I386_Disassembler_Record** page = m_disassembler_pages[linear >> 12];

    return IsValidPointer(page) ? page[linear & (k_i386_disassembler_page_size - 1)] : NULL;
}

const std::map<u32, I386_Disassembler_Record>& I386::GetDisassemblerRecords() const
{
    return m_disassembler_records;
}

// Changes whenever a record or its label is added, changed or removed
u32 I386::GetDisassemblerGeneration() const
{
    return m_disassembler_generation;
}

void I386::ClearDisassemblerRecords()
{
    m_disassembler_records.clear();
    m_disassembler_generation++;
    ClearDisassemblerPages();
}

void I386::ResetDisassembler()
{
    ClearDisassemblerRecords();
    ResetDebuggerExecutionState();
}

void I386::ResetDebuggerExecutionState()
{
    m_disassembler_call_stack.clear();

    if (IsValidPointer(m_profiler))
        m_profiler->ResetStack();

    m_run_to_breakpoint = 0;
    m_run_to_breakpoint_enabled = false;
    m_run_to_stack_check = false;
    m_breakpoint_hit = false;
    m_run_to_hit = false;
    m_skip_breakpoint = false;
    m_breakpoint_hit_address = 0;
    m_debugger_hit_pending = false;
    m_last_exception.valid = false;
    UpdateExecuteFilter();
}

void I386::ResetBreakpoints()
{
    m_breakpoints.clear();
    m_interrupt_breakpoints.clear();
    m_irq_breakpoints = 0;
    m_irq_breakpoints_disabled = 0;
    m_run_to_breakpoint_enabled = false;
    m_breakpoint_hit = false;
    m_run_to_hit = false;
    m_debugger_hit_pending = false;
    EnableDebuggerChecks(m_debugger_checks);
}

void I386::AddBreakpoint(u32 address)
{
    AddBreakpoint(address, address, I386_BREAKPOINT_EXECUTE, I386_BREAKPOINT_LINEAR);
}

void I386::AddBreakpoint(u32 start_address, u32 end_address)
{
    AddBreakpoint(start_address, end_address, I386_BREAKPOINT_EXECUTE, I386_BREAKPOINT_LINEAR);
}

// Execute breakpoints exist in linear and physical space, and I/O ports are 16 bits
bool I386::AddBreakpoint(u32 start_address, u32 end_address, u8 type, u8 space)
{
    type &= I386_BREAKPOINT_EXECUTE | I386_BREAKPOINT_READ | I386_BREAKPOINT_WRITE;

    if (type == 0 || space >= I386_BREAKPOINT_SPACE_COUNT)
        return false;

    if ((type & I386_BREAKPOINT_EXECUTE) != 0 && (type != I386_BREAKPOINT_EXECUTE || space == I386_BREAKPOINT_IO))
        return false;

    if (end_address < start_address)
    {
        u32 temporary = start_address;
        start_address = end_address;
        end_address = temporary;
    }

    if (space == I386_BREAKPOINT_IO && end_address > 0xFFFF)
        return false;

    bool range = start_address != end_address;

    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        I386_Breakpoint& existing = m_breakpoints[i];

        if (existing.address1 == start_address && existing.address2 == end_address && existing.range == range &&
            existing.type == type && existing.space == space)
        {
            existing.enabled = true;
            EnableDebuggerChecks(m_debugger_checks);
            return true;
        }
    }

    I386_Breakpoint breakpoint;

    breakpoint.enabled = true;
    breakpoint.address1 = start_address;
    breakpoint.address2 = end_address;
    breakpoint.range = range;
    breakpoint.type = type;
    breakpoint.space = space;
    m_breakpoints.push_back(breakpoint);
    EnableDebuggerChecks(m_debugger_checks);
    return true;
}

void I386::AddRunToBreakpoint(u32 address)
{
    m_run_to_breakpoint = address;
    m_run_to_breakpoint_enabled = true;
    m_run_to_stack_check = false;
    UpdateExecuteFilter();
}

// Stops at the address only once the stack pointer is back at or above the given one in the same stack segment
// so a recursive call returning through the same address doesn't stop
void I386::AddRunToBreakpoint(u32 address, u16 stack_selector, u32 stack_pointer)
{
    m_run_to_breakpoint = address;
    m_run_to_breakpoint_enabled = true;
    m_run_to_stack_selector = stack_selector;
    m_run_to_stack_pointer = stack_pointer;
    m_run_to_stack_check = true;
    UpdateExecuteFilter();
}

// The return of the innermost call or interrupt pops the stack above the pointer it had on entry
bool I386::AddStepOutBreakpoint()
{
    if (m_disassembler_call_stack.empty())
        return false;

    const I386_CallStackEntry& entry = m_disassembler_call_stack.back();

    if (entry.stack_pointer != 0xFFFFFFFFU)
        AddRunToBreakpoint(entry.back_linear, entry.stack_selector, entry.stack_pointer + 1);
    else
        AddRunToBreakpoint(entry.back_linear);

    return true;
}

void I386::ClearRunToBreakpoint()
{
    m_run_to_breakpoint_enabled = false;
    m_run_to_stack_check = false;
    UpdateExecuteFilter();
}

void I386::RemoveBreakpoint(u32 address, u32 end_address)
{
    RemoveBreakpoint(address, end_address == 0 ? address : end_address, I386_BREAKPOINT_EXECUTE, I386_BREAKPOINT_LINEAR);
}

bool I386::RemoveBreakpoint(u32 start_address, u32 end_address, u8 type, u8 space)
{
    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        const I386_Breakpoint& breakpoint = m_breakpoints[i];

        if (breakpoint.address1 == start_address && breakpoint.address2 == end_address && breakpoint.type == type &&
            breakpoint.space == space)
        {
            m_breakpoints.erase(m_breakpoints.begin() + i);

            if (m_breakpoint_hit && !m_run_to_hit && !m_breakpoint_hit_info.interrupt &&
                (m_breakpoint_hit_info.request == I386_HIT_REQUEST_NONE) && ((m_breakpoint_hit_info.type & type) != 0) &&
                (m_breakpoint_hit_info.space == space) && (m_breakpoint_hit_info.address >= start_address) &&
                (m_breakpoint_hit_info.address <= end_address))
                ClearBreakpointHit();

            EnableDebuggerChecks(m_debugger_checks);
            return true;
        }
    }

    return false;
}

bool I386::IsBreakpoint(u32 address) const
{
    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        const I386_Breakpoint& breakpoint = m_breakpoints[i];

        if (!breakpoint.range && breakpoint.address1 == address && breakpoint.type == I386_BREAKPOINT_EXECUTE)
            return true;
    }

    return false;
}

// Execute breakpoints that cover the linear address, or the physical address it maps to now, enabled ones first
I386_Breakpoint_State I386::GetBreakpointState(u32 address) const
{
    I386_Breakpoint_State state = I386_BREAKPOINT_STATE_NONE;
    u32 physical = 0;
    int physical_valid = -1;

    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        const I386_Breakpoint& breakpoint = m_breakpoints[i];

        if (breakpoint.type != I386_BREAKPOINT_EXECUTE)
            continue;

        u32 compare = address;

        if (breakpoint.space == I386_BREAKPOINT_PHYSICAL)
        {
            if (physical_valid < 0)
                physical_valid = TryTranslateLinear(address, physical) ? 1 : 0;

            if (physical_valid == 0)
                continue;

            compare = physical;
        }

        if (compare < breakpoint.address1 || compare > breakpoint.address2)
            continue;

        if (breakpoint.enabled)
            return I386_BREAKPOINT_STATE_ENABLED;

        state = I386_BREAKPOINT_STATE_DISABLED;
    }

    return state;
}

std::vector<I386_Breakpoint>* I386::GetBreakpoints()
{
    return &m_breakpoints;
}

void I386::SetBreakpoints(const std::vector<I386_Breakpoint>& breakpoints,
    const std::vector<I386_Interrupt_Breakpoint>& interrupt_breakpoints)
{
    m_breakpoints = breakpoints;
    m_interrupt_breakpoints = interrupt_breakpoints;
    EnableDebuggerChecks(m_debugger_checks);
}

bool I386::AddInterruptBreakpoint(u8 vector, u8 source)
{
    if (source >= I386_INTERRUPT_SOURCE_COUNT)
        return false;

    for (size_t i = 0; i < m_interrupt_breakpoints.size(); i++)
    {
        if (m_interrupt_breakpoints[i].vector == vector && m_interrupt_breakpoints[i].source == source)
            return true;
    }

    I386_Interrupt_Breakpoint breakpoint;
    breakpoint.enabled = true;
    breakpoint.vector = vector;
    breakpoint.source = source;
    m_interrupt_breakpoints.push_back(breakpoint);
    EnableDebuggerChecks(m_debugger_checks);
    return true;
}

bool I386::RemoveInterruptBreakpoint(u8 vector, u8 source)
{
    for (size_t i = 0; i < m_interrupt_breakpoints.size(); i++)
    {
        if (m_interrupt_breakpoints[i].vector == vector && m_interrupt_breakpoints[i].source == source)
        {
            m_interrupt_breakpoints.erase(m_interrupt_breakpoints.begin() + i);

            if (m_breakpoint_hit && !m_run_to_hit && m_breakpoint_hit_info.interrupt &&
                (m_breakpoint_hit_info.vector == vector) && (m_breakpoint_hit_info.source == source))
                ClearBreakpointHit();

            EnableDebuggerChecks(m_debugger_checks);
            return true;
        }
    }

    return false;
}

std::vector<I386_Interrupt_Breakpoint>* I386::GetInterruptBreakpoints()
{
    return &m_interrupt_breakpoints;
}

// IRQ breakpoints follow the line the PIC acknowledges, so they survive a change of the vector bases
// A line can be set and disabled, like the other breakpoints
void I386::SetIRQBreakpoint(int line, bool set)
{
    if (line < 0 || line > 15)
        return;

    u16 bit = (u16)(1U << line);

    if (set)
        m_irq_breakpoints |= bit;
    else
        m_irq_breakpoints &= (u16)~bit;

    m_irq_breakpoints_disabled &= (u16)~bit;
    EnableDebuggerChecks(m_debugger_checks);
}

void I386::EnableIRQBreakpoint(int line, bool enabled)
{
    if (!IsIRQBreakpoint(line))
        return;

    u16 bit = (u16)(1U << line);

    if (enabled)
        m_irq_breakpoints_disabled &= (u16)~bit;
    else
        m_irq_breakpoints_disabled |= bit;

    EnableDebuggerChecks(m_debugger_checks);
}

bool I386::IsIRQBreakpoint(int line) const
{
    return line >= 0 && line <= 15 && (m_irq_breakpoints & (1U << line)) != 0;
}

bool I386::IsIRQBreakpointEnabled(int line) const
{
    return IsIRQBreakpoint(line) && (m_irq_breakpoints_disabled & (1U << line)) == 0;
}

u16 I386::GetIRQBreakpoints() const
{
    return m_irq_breakpoints;
}

u16 I386::GetDisabledIRQBreakpoints() const
{
    return m_irq_breakpoints_disabled;
}

void I386::SetIRQBreakpoints(u16 lines, u16 disabled)
{
    m_irq_breakpoints = lines;
    m_irq_breakpoints_disabled = disabled & lines;
    EnableDebuggerChecks(m_debugger_checks);
}

// The trace logger asks at each VSYNC whether the frame that just ended saw the watched access
void I386::SetVBlankWatch(bool read, bool write, u32 address)
{
    if (m_vblank_watch_read == read && m_vblank_watch_write == write && m_vblank_watch_address == address)
        return;

    m_vblank_watch_read = read;
    m_vblank_watch_write = write;
    m_vblank_watch_address = address;
    ResetVBlankWatch();
    EnableDebuggerChecks(m_debugger_checks);
}

// Runs at each VSYNC, the first one after arming only arms the check
void I386::UpdateVBlankWatch()
{
    if (!m_vblank_watch_read && !m_vblank_watch_write)
        return;

    bool missed = m_vblank_watch_armed && !m_vblank_watch_hit;
    m_vblank_watch_armed = true;
    m_vblank_watch_hit = false;
    m_vblank_watch_misses = missed ? m_vblank_watch_misses + 1 : 0;

    if (!missed || !m_trace_logger->IsEventEnabled(TRACE_VIDEO, TRACE_VIDEO_MISSED_VBLANK))
        return;

    GT_Trace_Entry* entry = m_trace_logger->Begin(TRACE_VIDEO, TRACE_VIDEO_MISSED_VBLANK);
    entry->video.param = m_vblank_watch_address;
    entry->video.value = (u16)MIN(m_vblank_watch_misses, 0xFFFFU);
    entry->video.raw = (m_vblank_watch_read ? 0x01 : 0x00) | (m_vblank_watch_write ? 0x02 : 0x00);
}

void I386::ResetVBlankWatch()
{
    m_vblank_watch_hit = false;
    m_vblank_watch_armed = false;
    m_vblank_watch_misses = 0;
}

// The debugger run loop enables the access checks each frame, so enable toggles from the GUI apply on the next one
// Without enabled data, I/O or interrupt breakpoints every check stays off and memory keeps its fast paths
void I386::EnableDebuggerChecks(bool enable)
{
    bool trace = enable;

    m_debugger_checks = enable;
    m_debugger_memory_checks = enable && (m_vblank_watch_read || m_vblank_watch_write);
    m_debugger_io_checks = trace && m_trace_logger->IsEnabled(TRACE_IO);
    m_debugger_interrupt_checks = trace && m_trace_logger->IsEnabled(TRACE_CPU_INTERRUPT);
    m_debugger_io_breaks = false;
    m_debugger_interrupt_breaks = false;
    m_trace_cpu = trace && m_trace_logger->IsEnabled(TRACE_CPU);
    m_profiler_active = enable && IsValidPointer(m_profiler) && m_profiler->IsEnabled();

    UpdateExecuteFilter();

    if (!enable)
        return;

    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        const I386_Breakpoint& breakpoint = m_breakpoints[i];

        if (!breakpoint.enabled || breakpoint.type == I386_BREAKPOINT_EXECUTE)
            continue;

        if (breakpoint.space == I386_BREAKPOINT_IO)
            m_debugger_io_breaks = true;
        else
            m_debugger_memory_checks = true;
    }

    for (size_t i = 0; i < m_interrupt_breakpoints.size(); i++)
    {
        if (m_interrupt_breakpoints[i].enabled)
            m_debugger_interrupt_breaks = true;
    }

    if ((m_irq_breakpoints & ~m_irq_breakpoints_disabled) != 0)
        m_debugger_interrupt_breaks = true;

    m_debugger_io_checks = m_debugger_io_checks || m_debugger_io_breaks;
    m_debugger_interrupt_checks = m_debugger_interrupt_checks || m_debugger_interrupt_breaks;
}

// A halted CPU starts no instruction, and the elements of a REP after the first belong to the instruction already checked
// RF marks an instruction restarted after an interrupt or a fault, which doesn't hit its breakpoint again like on DR0-DR3
bool I386::CheckExecuteBreakpoints(bool regular, bool run_to)
{
    if (m_state.halted)
        return false;

    u32 address = GetCurrentLinearPC();

    if (m_skip_breakpoint)
    {
        m_skip_breakpoint = false;

        if (m_skip_breakpoint_address == address)
            return false;
    }

    // Resuming from the stop address executes that instruction once without stopping again
    if (m_breakpoint_hit && m_breakpoint_hit_address == address)
    {
        m_breakpoint_hit = false;
        m_run_to_hit = false;
        return false;
    }

    if (m_state.repeat.active)
        return false;

    if (run_to && m_run_to_breakpoint_enabled && address == m_run_to_breakpoint && IsRunToStackReached())
    {
        m_run_to_breakpoint_enabled = false;
        m_run_to_stack_check = false;
        UpdateExecuteFilter();
        m_breakpoint_hit = true;
        m_run_to_hit = true;
        m_breakpoint_hit_address = address;
        return true;
    }

    if (!regular || (m_state.eflags & I386_FLAG_RF) != 0)
        return false;

    // Physical execute breakpoints follow the code through the current page mapping
    u32 physical = 0;
    int physical_valid = -1;

    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        const I386_Breakpoint& breakpoint = m_breakpoints[i];

        if (!breakpoint.enabled || breakpoint.type != I386_BREAKPOINT_EXECUTE)
            continue;

        u32 compare = address;

        if (breakpoint.space == I386_BREAKPOINT_PHYSICAL)
        {
            if (physical_valid < 0)
                physical_valid = TryTranslateLinear(address, physical) ? 1 : 0;

            if (physical_valid == 0)
                continue;

            compare = physical;
        }

        bool hit = breakpoint.range ? compare >= breakpoint.address1 && compare <= breakpoint.address2 :
            compare == breakpoint.address1;

        if (hit)
        {
            m_breakpoint_hit = true;
            m_run_to_hit = false;
            m_breakpoint_hit_address = address;
            m_breakpoint_hit_info.interrupt = false;
            m_breakpoint_hit_info.dma = false;
            m_breakpoint_hit_info.type = I386_BREAKPOINT_EXECUTE;
            m_breakpoint_hit_info.space = breakpoint.space;
            m_breakpoint_hit_info.address = compare;
            m_breakpoint_hit_info.size = 1;
            m_breakpoint_hit_info.line = 0xFF;
            m_breakpoint_hit_info.request = I386_HIT_REQUEST_NONE;
            return true;
        }
    }

    return false;
}

// The low byte of each enabled execute breakpoint and of the run-to, so most instructions skip the check
// Physical breakpoints and long ranges match any address
// Everything that stops or records between instructions, with none of it a debugger frame runs like any other
bool I386::NeedsDebuggerSteps() const
{
    return m_breakpoint_hit || m_debugger_hit_pending || m_debugger_exec_checks || m_debugger_memory_checks ||
        m_debugger_io_breaks || m_debugger_interrupt_breaks || m_trace_cpu || m_profiler_active;
}

bool I386::HasDebuggerMemoryChecks() const
{
    return m_debugger_memory_checks;
}

const u32* I386::GetCodeBasePointer() const
{
    return &m_state.segments[I386_SEGMENT_CS].base;
}

const u32* I386::GetEIPPointer() const
{
    return &m_state.eip;
}

u64 I386::GetTraceClocks() const
{
    const GT_Bus_Access_Context* context = m_bus_context;

    if (!m_poll_active || !IsValidPointer(context) || !IsValidPointer(context->trace_clocks))
        return m_trace_logger->GetClocks();

    u32 cycles = m_io_start_cycles > context->synchronized_cycles ? m_io_start_cycles - context->synchronized_cycles : 0;
    return context->trace_clocks(context->synchronize_context, cycles);
}

void I386::UpdateExecuteFilter()
{
    memset(m_execute_filter, 0, sizeof(m_execute_filter));
    m_execute_filter_all = false;
    m_debugger_exec_checks = m_run_to_breakpoint_enabled;

    if (m_run_to_breakpoint_enabled)
        m_execute_filter[(m_run_to_breakpoint & 0xFF) >> 3] |= (u8)(1U << (m_run_to_breakpoint & 7));

    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        const I386_Breakpoint& breakpoint = m_breakpoints[i];

        if (!breakpoint.enabled || breakpoint.type != I386_BREAKPOINT_EXECUTE)
            continue;

        m_debugger_exec_checks = true;

        u32 last = breakpoint.range ? breakpoint.address2 : breakpoint.address1;

        if (breakpoint.space != I386_BREAKPOINT_LINEAR || last - breakpoint.address1 >= 0xFF)
        {
            m_execute_filter_all = true;
            continue;
        }

        for (u32 address = breakpoint.address1; ; address++)
        {
            m_execute_filter[(address & 0xFF) >> 3] |= (u8)(1U << (address & 7));

            if (address == last)
                break;
        }
    }
}

// A stack segment change on the way back, like a task switch, falls back to the address alone
bool I386::IsRunToStackReached() const
{
    if (!m_run_to_stack_check)
        return true;

    u16 selector = 0;
    u32 pointer = 0;

    GetStackPointer(selector, pointer);
    return selector != m_run_to_stack_selector || pointer >= m_run_to_stack_pointer;
}

// A data, I/O or interrupt hit stops after the instruction or the interrupt entry that caused it
bool I386::AcceptDebuggerHit()
{
    if (!m_debugger_hit_pending)
        return false;

    m_debugger_hit_pending = false;
    m_breakpoint_hit = true;
    m_run_to_hit = false;
    m_breakpoint_hit_address = GetCurrentLinearPC();
    return true;
}

// With breakpoints disabled a data, I/O or interrupt hit doesn't stop the debugger
void I386::DiscardDebuggerHit()
{
    m_debugger_hit_pending = false;
}

bool I386::GetBreakpointHitAddress(u32& address) const
{
    if (!m_breakpoint_hit || m_run_to_hit)
        return false;

    address = m_breakpoint_hit_address;
    return true;
}

bool I386::GetBreakpointHit(I386_Breakpoint_Hit& hit) const
{
    if (!m_breakpoint_hit || m_run_to_hit)
        return false;

    hit = m_breakpoint_hit_info;
    return true;
}

bool I386::RunToBreakpointHit() const
{
    return m_breakpoint_hit && m_run_to_hit;
}

// The run loop goes on from a hit it handled without stopping
void I386::ClearBreakpointHit()
{
    m_breakpoint_hit = false;
    m_run_to_hit = false;
}

void I386::SkipBreakpointAtPC()
{
    u32 address = GetCurrentLinearPC();

    m_skip_breakpoint = !m_breakpoint_hit && (GetBreakpointState(address) == I386_BREAKPOINT_STATE_ENABLED);
    m_skip_breakpoint_address = address;
}

void I386::RecordDebuggerHit(bool interrupt, u8 type, u8 space, u32 address, u32 size, u8 vector, u8 source, u8 line, bool dma)
{
    if (m_debugger_hit_pending)
        return;

    m_debugger_hit_pending = true;
    m_breakpoint_hit_info.interrupt = interrupt;
    m_breakpoint_hit_info.dma = dma;
    m_breakpoint_hit_info.type = type;
    m_breakpoint_hit_info.space = space;
    m_breakpoint_hit_info.address = address;
    m_breakpoint_hit_info.size = size;
    m_breakpoint_hit_info.vector = vector;
    m_breakpoint_hit_info.source = source;
    m_breakpoint_hit_info.line = line;
    m_breakpoint_hit_info.ax = m_state.registers[I386_REG_EAX].low;
    m_breakpoint_hit_info.request = I386_HIT_REQUEST_NONE;
}

void I386::SetMagicBreakpoint(bool enabled)
{
    if (m_magic_breakpoint == enabled)
        return;

    m_magic_breakpoint = enabled;

#if !defined(GT_DISABLE_DYNAREC)
    FlushDynarec();
#endif
}

bool I386::IsMagicBreakpoint() const
{
    return m_magic_breakpoint;
}

void I386::RequestDebuggerBreak(u8 request)
{
    if (m_debugger_hit_pending)
        return;

    RecordDebuggerHit(false, I386_BREAKPOINT_EXECUTE, I386_BREAKPOINT_LINEAR, GetCurrentLinearPC(), 1, 0, 0);
    m_breakpoint_hit_info.request = request;
    m_step.end_batch = true;
}

// Physical breakpoints see the first byte's page; an access split across pages reports that page's address
void I386::RecordDebuggerAccess(u32 linear, u32 size, bool write)
{
    u8 type = write ? I386_BREAKPOINT_WRITE : I386_BREAKPOINT_READ;
    u32 physical = linear;
    bool physical_valid = (m_state.cr0 & 0x80000000U) == 0;

    if ((write ? m_vblank_watch_write : m_vblank_watch_read) && m_vblank_watch_address >= linear &&
        m_vblank_watch_address - linear < size)
        m_vblank_watch_hit = true;

    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        const I386_Breakpoint& breakpoint = m_breakpoints[i];

        if (!breakpoint.enabled || (breakpoint.type & type) == 0 || breakpoint.space == I386_BREAKPOINT_IO)
            continue;

        u32 address = linear;

        if (breakpoint.space == I386_BREAKPOINT_PHYSICAL)
        {
            if (!physical_valid)
            {
                u32 pde = 0;
                u32 pte = 0;
                u32 flags = 0;
                char reason[64];

                if (!TranslateLinearForDebugger(linear, physical, pde, pte, flags, reason, sizeof(reason)))
                    continue;

                physical_valid = true;
            }

            address = physical;
        }

        if (address <= breakpoint.address2 && address + size - 1 >= breakpoint.address1)
        {
            RecordDebuggerHit(false, type, breakpoint.space, address, size, 0, 0);
            return;
        }
    }
}

// DMA units reach physical memory directly, so linear breakpoints only see them while paging is off
void I386::RecordDebuggerDMA(u32 physical, u32 size, bool write)
{
    if (!m_debugger_memory_checks)
        return;

    u8 type = write ? I386_BREAKPOINT_WRITE : I386_BREAKPOINT_READ;
    bool paging = (m_state.cr0 & 0x80000000U) != 0;

    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        const I386_Breakpoint& breakpoint = m_breakpoints[i];

        if (!breakpoint.enabled || (breakpoint.type & type) == 0 || breakpoint.space == I386_BREAKPOINT_IO ||
            (breakpoint.space == I386_BREAKPOINT_LINEAR && paging))
            continue;

        if (physical <= breakpoint.address2 && physical + size - 1 >= breakpoint.address1)
        {
            RecordDebuggerHit(false, type, breakpoint.space, physical, size, 0, 0, 0xFF, true);
            return;
        }
    }
}

void I386::RecordDebuggerIO(u16 port, u32 value, u32 size, bool write)
{
    u8 type = write ? I386_BREAKPOINT_WRITE : I386_BREAKPOINT_READ;
    u8 event = write ? TRACE_IO_WRITE : TRACE_IO_READ;

    if (m_trace_logger->IsEventEnabled(TRACE_IO, event) && m_trace_logger->IsPortTraced(port, event))
    {
        GT_Trace_Entry* entry = m_trace_logger->Begin(TRACE_IO, event);
        entry->io.value = value;
        entry->io.port = port;
        entry->io.size = (u8)size;

        if (IsValidPointer(m_bus_decoded_ports) && !IS_SET_BIT(m_bus_decoded_ports[port >> 3], port & 7))
            entry->flags |= TRACE_ENTRY_UNMAPPED;
    }

    for (size_t i = 0; i < m_breakpoints.size(); i++)
    {
        const I386_Breakpoint& breakpoint = m_breakpoints[i];

        if (!breakpoint.enabled || (breakpoint.type & type) == 0 || breakpoint.space != I386_BREAKPOINT_IO)
            continue;

        if (port <= breakpoint.address2 && (u32)port + size - 1 >= breakpoint.address1)
        {
            RecordDebuggerHit(false, type, I386_BREAKPOINT_IO, port, size, 0, 0);
            return;
        }
    }
}

void I386::RecordDebuggerInterrupt(u8 vector, bool software, bool external, u32 from, bool has_error_code, u32 error_code)
{
    u8 source = software ? I386_INTERRUPT_SOFTWARE : external ? I386_INTERRUPT_HARDWARE : I386_INTERRUPT_EXCEPTION;
    u8 line = external && m_external_line >= 0 ? (u8)m_external_line : 0xFF;

    u8 event = software ? TRACE_CPU_INTERRUPT_SOFTWARE : external ? TRACE_CPU_INTERRUPT_HARDWARE : TRACE_CPU_INTERRUPT_EXCEPTION;

    if (m_trace_logger->IsEventEnabled(TRACE_CPU_INTERRUPT, event) &&
        (!software || m_trace_logger->IsSoftwareInterruptTraced(vector, m_state.registers[I386_REG_EAX].low)))
        TraceInterrupt(vector, event, line, from, has_error_code, error_code);

    for (size_t i = 0; i < m_interrupt_breakpoints.size(); i++)
    {
        const I386_Interrupt_Breakpoint& breakpoint = m_interrupt_breakpoints[i];

        if (breakpoint.enabled && breakpoint.vector == vector &&
            (breakpoint.source == I386_INTERRUPT_ANY || breakpoint.source == source))
        {
            RecordDebuggerHit(true, 0, 0, vector, 0, vector, source, line);
            return;
        }
    }

    if (line != 0xFF && IsIRQBreakpointEnabled(line))
        RecordDebuggerHit(true, 0, 0, vector, 0, vector, source, line);
}

bool I386::FormatInstruction(const u8* bytes, u32 size, u16 cs, u32 eip, u32 linear, u8 mode, bool default32,
    char* text, size_t text_size)
{
#if !defined(GT_DISABLE_DISASSEMBLER)
    I386_Disassembler_Record* record = GetDisassemblerRecord(linear);

    if (IsValidPointer(record) && record->size == (int)size && record->eip == eip && record->cs == cs &&
        (u8)record->mode == mode && record->default32 == default32 && memcmp(record->opcodes, bytes, size) == 0)
    {
        FormatDisassemblerRecordText(linear);
        strncpy_fit(text, record->name, text_size);
        return true;
    }

    I386_Decode_State state;

    if (size == 0 || !DecodeInstructionBytes(bytes, size, eip, default32, state))
        return false;

    I386_Disassembler_Record scratch = I386_Disassembler_Record();
    scratch.cs = cs;
    scratch.eip = eip;
    scratch.linear = linear;
    scratch.mode = (I386_Execution_Mode)mode;
    scratch.default32 = default32;
    scratch.size = state.length;
    FormatDisassemblerText(state, scratch, linear - eip);
    strncpy_fit(text, scratch.name, text_size);
    return true;
#else
    UNUSED(bytes);
    UNUSED(size);
    UNUSED(cs);
    UNUSED(eip);
    UNUSED(linear);
    UNUSED(mode);
    UNUSED(default32);
    UNUSED(text);
    UNUSED(text_size);
    return false;
#endif
}

GT_Trace_Entry* I386::TraceCPUEvent(u8 event, u8 cause, u32 old_value, u32 new_value, u32 extra)
{
    GT_Trace_Entry* entry = m_trace_logger->Begin(TRACE_CPU_INTERRUPT, event, GetTraceClocks());
    entry->cpu_event.old_value = old_value;
    entry->cpu_event.new_value = new_value;
    entry->cpu_event.extra = extra;
    entry->cpu_event.cause = cause;
    entry->cpu_event.cs = m_state.segments[I386_SEGMENT_CS].selector;
    entry->cpu_event.eip = m_state.eip;
    entry->cpu_event.modes = (u8)m_state.execution_mode | (u8)(m_state.current_privilege_level << 4);
    return entry;
}

GT_Trace_Entry* I386::TraceException(u8 event, const I386_Pending_Exception& exception, u32 return_eip, u8 next_vector)
{
    GT_Trace_Entry* entry = TraceCPUEvent(event, exception.exception_class, exception.error_code, m_state.cr2,
        m_state.registers[I386_REG_ESP].value);
    entry->cpu_event.eip = return_eip;
    entry->cpu_event.vector = exception.vector;
    entry->cpu_event.vector2 = next_vector;
    entry->cpu_event.has_error_code = exception.has_error_code ? 1 : 0;
    return entry;
}

void I386::TraceDeniedIO(u16 port, int width, bool write)
{
    if (!m_trace_logger->IsPortTraced(port, TRACE_IO_DENIED))
        return;

    GT_Trace_Entry* entry = m_trace_logger->Begin(TRACE_IO, TRACE_IO_DENIED, GetTraceClocks());
    entry->io.port = port;
    entry->io.size = (u8)(width >> 3);
    entry->io.reason = (u8)((write ? 0x01 : 0x00) | (m_state.execution_mode == I386_MODE_VM86 ||
        (m_state.execution_mode == I386_MODE_PROTECTED && m_state.current_privilege_level > GetIOPrivilegeLevel()) ?
        0x02 : 0x00));
}

void I386::SaveTraceSource()
{
    m_trace_source.eip = m_state.eip;
    m_trace_source.eflags = m_state.eflags;
    m_trace_source.ds_base = m_state.segments[I386_SEGMENT_DS].base;
    m_trace_source.cs = m_state.segments[I386_SEGMENT_CS].selector;
    m_trace_source.ds = m_state.segments[I386_SEGMENT_DS].selector;
    m_trace_source.es = m_state.segments[I386_SEGMENT_ES].selector;
    m_trace_source.mode = (u8)m_state.execution_mode;
    m_trace_source.cpl = m_state.current_privilege_level;
}

void I386::TraceInterrupt(u8 vector, u8 event, u8 line, u32 from, bool has_error_code, u32 error_code)
{
    const I386_Trace_Source& source = m_trace_source;
    GT_Trace_Entry* entry = m_trace_logger->Begin(TRACE_CPU_INTERRUPT, event, GetTraceClocks());

    entry->pc = from;
    entry->interrupt.from = from;
    entry->interrupt.to = GetCurrentLinearPC();
    entry->interrupt.error_code = error_code;
    entry->interrupt.eflags = source.eflags;
    entry->interrupt.from_eip = source.eip;
    entry->interrupt.to_eip = m_state.eip;
    entry->interrupt.ax = m_state.registers[I386_REG_EAX].low;
    entry->interrupt.bx = m_state.registers[I386_REG_EBX].low;
    entry->interrupt.cx = m_state.registers[I386_REG_ECX].low;
    entry->interrupt.dx = m_state.registers[I386_REG_EDX].low;
    entry->interrupt.si = m_state.registers[I386_REG_ESI].low;
    entry->interrupt.di = m_state.registers[I386_REG_EDI].low;
    entry->interrupt.ds = source.ds;
    entry->interrupt.es = source.es;
    entry->interrupt.from_cs = source.cs;
    entry->interrupt.to_cs = m_state.segments[I386_SEGMENT_CS].selector;
    entry->interrupt.vector = vector;
    entry->interrupt.line = line;
    entry->interrupt.has_error_code = has_error_code ? 1 : 0;
    entry->interrupt.modes = (u8)(source.mode | ((u8)m_state.execution_mode << 4));
    entry->interrupt.cpls = (u8)(source.cpl | (m_state.current_privilege_level << 4));

    if (event == TRACE_CPU_INTERRUPT_SOFTWARE)
        TraceInterruptText(vector, entry);
}

void I386::TraceInterruptText(u8 vector, GT_Trace_Entry* entry) const
{
    if (vector != 0x21)
        return;

    u8 function = (u8)(entry->interrupt.ax >> 8);
    u16 offset = entry->interrupt.dx;
    u8 terminator = 0;

    switch (function)
    {
        case 0x09:
            terminator = '$';
            break;
        case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x41: case 0x43: case 0x4B: case 0x4E: case 0x56:
        case 0x5A: case 0x5B:
            break;
        case 0x6C:
            offset = entry->interrupt.si;
            break;
        default:
            return;
    }

    u32 linear = m_trace_source.ds_base + offset;

    for (int i = 0; i < GT_TRACE_INTERRUPT_TEXT_SIZE - 1; i++)
    {
        u8 value = 0;

        if (!TryPeekLinear(linear + i, value) || value == terminator)
            break;

        entry->interrupt.text[i] = printable_char(value);
    }
}

const std::vector<I386_CallStackEntry>& I386::GetDisassemblerCallStack() const
{
    return m_disassembler_call_stack;
}

void I386::SetDisassemblerCallStack(const std::vector<I386_CallStackEntry>& call_stack)
{
    m_disassembler_call_stack = call_stack;
}

void I386::PushCallStack(u16 src_cs, u32 src_base, bool src_code32, u32 src, u32 back, I386_Call_Type type, u8 vector)
{
    I386_CallStackEntry entry;
    bool interrupt = type != I386_CALL;

    entry.interrupt = interrupt;
    entry.type = (u8)type;
    entry.vector = vector;
    entry.src_cs = src_cs;
    entry.src_code32 = src_code32;
    entry.src = src;
    entry.src_linear = src_base + src;
    entry.dest_cs = m_state.segments[I386_SEGMENT_CS].selector;
    entry.dest_code32 = (m_state.segments[I386_SEGMENT_CS].attributes & I386_SEGMENT_DEFAULT_32) != 0;
    entry.dest = m_state.eip;
    entry.dest_linear = m_state.segments[I386_SEGMENT_CS].base + entry.dest;
    entry.back_cs = src_cs;
    entry.back = back;
    entry.back_linear = src_base + back;
    GetStackPointer(entry.stack_selector, entry.stack_pointer);

    // The newest 256 to 511 frames: a full stack drops its older half at once, not a frame per call
    if (m_disassembler_call_stack.size() == 511)
        m_disassembler_call_stack.erase(m_disassembler_call_stack.begin(), m_disassembler_call_stack.begin() + 256);

    m_disassembler_call_stack.push_back(entry);

    if (unlikely(m_profiler_active))
        m_profiler->Enter(entry.dest_linear, interrupt, vector);

    // Step over runs through calls and software interrupts
    if (type == I386_CALL || type == I386_CALL_SOFTWARE_INTERRUPT)
    {
        m_step_call = true;
        m_step_call_return_linear = entry.back_linear;
    }

    I386_Disassembler_Record* target = GetDisassemblerRecord(entry.dest_linear);

    if (!IsValidPointer(target))
        target = &GetOrCreateDisassemblerRecord(entry.dest_linear, entry.dest_cs, entry.dest);

    if (!interrupt)
    {
        if (set_auto_symbol(*target, true))
            m_disassembler_generation++;
    }
    else if (target->auto_symbol[0] == 0)
    {
        snprintf(target->auto_symbol, sizeof(target->auto_symbol), "INT_%02X", vector);
        m_disassembler_generation++;
    }

    target->label_executed = true;
}

void I386::PopCallStack()
{
    u32 target = GetCurrentLinearPC();
    size_t size = m_disassembler_call_stack.size();
    size_t count = 1;

    for (size_t i = size; i > 0; i--)
    {
        if (m_disassembler_call_stack[i - 1].back_linear == target)
        {
            count = size - (i - 1);
            break;
        }
    }

    for (size_t i = 0; i < count; i++)
    {
        m_disassembler_call_stack.pop_back();

        if (unlikely(m_profiler_active))
            m_profiler->Return();
    }
}

bool I386::GetStepCall(u32& return_linear) const
{
    return_linear = m_step_call_return_linear;
    return m_step_call;
}

u32 I386::GetCurrentLinearPC() const
{
    return m_state.segments[I386_SEGMENT_CS].base + m_state.eip;
}

// A 16-bit stack only uses SP
void I386::GetStackPointer(u16& selector, u32& pointer) const
{
    const I386_Segment& stack = m_state.segments[I386_SEGMENT_SS];

    selector = stack.selector;
    pointer = m_state.registers[I386_REG_ESP].value;

    if ((stack.attributes & I386_SEGMENT_DEFAULT_32) == 0)
        pointer &= 0xFFFF;
}

bool I386::IsRepeatActive() const
{
    return m_state.repeat.active;
}
