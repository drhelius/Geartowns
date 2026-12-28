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

#include <stdio.h>
#include <stdint.h>
#include "i386_dynarec_emit.h"
#include "exec_memory.h"
#include "x87.h"

#if !defined(GT_DISABLE_DYNAREC)

extern "C"
{
#include <lightning.h>
}

// Guest registers and flags live in I386_State. Generated code keeps the CPU in V0 and uses five scratch registers,
// the floor of every lightning backend
#define DR_CPU JIT_V0
#define DR_T0 JIT_R0
#define DR_T1 JIT_R1
#define DR_T2 JIT_R2
#define DR_T3 JIT_V1
#define DR_T4 JIT_V2

// Two more callee-saved registers for the x87 moves, which 64-bit hosts compile inline
#if __WORDSIZE == 64
static const bool k_dynarec_x87_moves = JIT_V_NUM >= 5;
#define DR_X0 JIT_V(3)
#define DR_X1 JIT_V(4)
#else
static const bool k_dynarec_x87_moves = false;
#define DR_X0 DR_T3
#define DR_X1 DR_T4
#endif

// A byte register written alone and read soon after with the rest of it stalls these hosts until the store completes
#if defined(__x86_64__) || defined(_M_X64)
static const bool k_dynarec_merge_bytes = k_dynarec_x87_moves;
#else
static const bool k_dynarec_merge_bytes = false;
#endif

#if defined(X87_HOST_REGISTERS)
static const bool k_dynarec_x87_host = k_dynarec_x87_moves;
#else
static const bool k_dynarec_x87_host = false;
#endif

#if defined(__aarch64__)
#define DR_F0 _V0
#define DR_F1 _V1
#else
#define DR_F0 JIT_F0
#define DR_F1 JIT_F1
#endif

static const jit_word_t k_dynarec_x87_mode_mask = 0x00A00F3F;
static const jit_word_t k_dynarec_x87_mode = 0x0020003F;
static const jit_word_t k_dynarec_x87_top_mask = 0x38000000;
// What a block knows of an x87 register's tag
enum DynarecX87Tag
{
    DYNAREC_X87_UNKNOWN,
    DYNAREC_X87_EMPTY,
    DYNAREC_X87_VALID
};

static const u16 k_dynarec_x87_extended = 0x0300;
static const u16 k_dynarec_x87_double = 0x0200;
static const u16 k_dynarec_x87_single = 0x0000;
static const u16 k_dynarec_x87_single_truncated = 0x0C00;

static const int k_dynarec_max_instructions = 64;
static const u8 k_dynarec_overlaps = 4;
static const u32 k_dynarec_max_bytes = 256;
static const u32 k_dynarec_max_clocks = 0xF000;
static const u32 k_dynarec_max_watch = 512;
// The live entries an instruction can add: an immediate, a ModR/M, a displacement and four guarded runs
static const u32 k_dynarec_instruction_lives = 7;
static const int k_dynarec_frame = 64;

// Conditional branches reach only 4 KiB on RISC-V and 32 KiB on PowerPC, so each fallback follows its instruction
#if defined(__riscv) || defined(__powerpc__)
static const bool k_dynarec_near_fallbacks = true;
#else
static const bool k_dynarec_near_fallbacks = false;
#endif
static const int k_dynarec_cold_paths = 128;
static const int k_dynarec_cold_margin = 32;

// Operands a native reads from its code bytes when it runs
static const u8 k_live_immediate = 0x01;
static const u8 k_live_displacement = 0x02;

static const u16 k_flags_all = I386_FLAG_CF | I386_FLAG_PF | I386_FLAG_AF | I386_FLAG_ZF | I386_FLAG_SF | I386_FLAG_OF;
static const u16 k_flags_inc_dec = I386_FLAG_PF | I386_FLAG_AF | I386_FLAG_ZF | I386_FLAG_SF | I386_FLAG_OF;

static const u8 k_alu_memory_clocks[8][4] =
{
    { 7, 7, 6, 6 }, { 6, 6, 7, 7 }, { 7, 7, 6, 6 }, { 6, 6, 7, 7 },
    { 6, 6, 7, 7 }, { 6, 6, 7, 7 }, { 6, 6, 7, 7 }, { 5, 5, 6, 6 }
};

enum Dynarec_Kind
{
    DYNAREC_NATIVE = 0,
    DYNAREC_HELPER,
    DYNAREC_HELPER_LAST
};

enum Dynarec_Cold
{
    DYNAREC_COLD_BUS = 0,
    DYNAREC_COLD_NO_PAGE,
    DYNAREC_COLD_SLOW_STORE,
    DYNAREC_COLD_LINE,
    DYNAREC_COLD_MISALIGNED,
    DYNAREC_COLD_LEAVE,
    DYNAREC_COLD_UNLINKED,
    DYNAREC_COLD_LINK,
    DYNAREC_COLD_X87_ROTATE
};

enum Dynarec_Access
{
    DYNAREC_READ = 0,
    DYNAREC_WRITE,
    DYNAREC_READ_WRITE
};

// Lightning keeps process-wide state, set up once for every core instance
void DynarecEmitter::InitLightning()
{
    static bool initialized = false;

    if (initialized)
        return;

    init_jit(NULL);
    initialized = true;
}

DynarecEmitter::DynarecEmitter(I386* cpu)
{
    m_cpu = cpu;
    InitPointer(_jit);
    InitPointer(m_block);
    InitPointer(m_block_start);
    m_count = 0;
    m_key = 0;
    m_timed = false;
    m_slow_ok = false;
    m_slow_store = false;
    m_slow_index = 0;
    m_slow_first_mask = 0;
    InitPointer(m_leave);
    m_leave_used = false;
    m_first_mask = 0;
    m_bus_code_row = 0;
    InitPointer(m_bus_next_check);
    m_bus_line_check = false;
    m_bus_line_next = 0;
    m_bus_line_first = 0;
    m_bus_line_count = 0;
    m_cold_count = 0;
}

// Decodes the block at the code window and translates it into code
// Returns false when its first instruction must run in the interpreter
bool DynarecEmitter::Compile(I386::DynarecBlock& block, u32 available, u32 instruction_limit, u8* code, u32 capacity,
    u32& code_size)
{
    m_block = &block;
    m_key = (u8)block.key;
    m_timed = m_cpu->m_bus_timed;
    m_i486 = m_cpu->m_i486_timing;
    m_i586 = m_cpu->m_i586_timing;
    m_586_pair = 0;
    m_586_agi = 0;
    m_586_fpu_idle = m_cpu->m_i686;
    m_x87_rounding = IsValidPointer(m_cpu->m_x87) ? m_cpu->m_x87->GetControlWord() & 0x0F00 : 0;

    if (m_x87_rounding != k_dynarec_x87_single && m_x87_rounding != k_dynarec_x87_single_truncated)
        m_x87_rounding = k_dynarec_x87_double;

    u32 mode = IsValidPointer(m_cpu->m_x87) ? m_cpu->m_x87->GetControlWord() |
        ((u32)m_cpu->m_x87->GetHostState()->status << 16) : 0;
    m_x87_extended = (mode & 0x0F00) == k_dynarec_x87_extended;
    m_x87_mode = (u32)k_dynarec_x87_mode | (m_x87_extended ? k_dynarec_x87_extended : m_x87_rounding);
    m_x87_tracked = k_dynarec_x87_host && (mode & k_dynarec_x87_mode_mask) == m_x87_mode;
    m_x87_top = m_x87_tracked ? (int)(mode >> 27) & 7 : -1;
    m_x87_checked = false;
    m_x87_deferred = m_x87_tracked && !m_x87_extended;
    ResetX87Pending();
    m_x87_synchronized = false;
    m_586_weight = 0;
    m_first_mask = 0;
    m_exit_pair = 0;
    m_exit_weight = 0;
    m_exit_written = -1;

    if (!Decode(available, instruction_limit))
        return false;

    ComputeLiveness();
    ComputeX87Ready();
    ComputeBus();

    const Instruction& first = m_instructions[0];
    block.shadow_entry = first.kind != DYNAREC_NATIVE ? k_dynarec_shadow_keep :
        !first.memory && first.guard_count == 0 ? k_dynarec_shadow_count : k_dynarec_shadow_none;
    block.first_pairing = m_i586 ? m_cpu->Get586Pairing(first.context,
        I386::Count486Prefixes(first.host, first.context.next_eip - first.context.start_eip)) : 0;
    block.first_named = m_i586 ? (u8)m_cpu->Get586Named(first.context) : 0;

    _jit = jit_new_state();
    EmitBlock();
    block.eip_limit = MAX(block.eip_limit, block.watch_eip + block.watch_length - 1);
    jit_realize();
    jit_set_data(NULL, 0, JIT_DISABLE_DATA | JIT_DISABLE_NOTE);
    jit_set_code(code, capacity);

    bool emitted = IsValidPointer(jit_emit());
    jit_word_t size = 0;

    if (emitted)
        jit_get_code(&size);

    jit_clear_state();
    jit_destroy_state();
    InitPointer(_jit);

    code_size = (u32)size;
    return emitted;
}

int DynarecEmitter::GetInstructionCount() const
{
    return m_count;
}

u32 DynarecEmitter::GetInstructionEIP(int index) const
{
    return m_instructions[index].context.start_eip;
}

// The C callable entry of generated code. It saves the callee-saved registers once and jumps to a block, blocks jump
// to each other in its frame and come back to its exit, which adds the steps and clocks the last block passes in R1
// and R2 to the totals of the run and returns the exit flags in R0
bool DynarecEmitter::EmitEntry(u8* code, u32 capacity, u32& code_size, u32& exit_offset, u32& link_offset,
    u32& page_offset)
{
    _jit = jit_new_state();
    jit_prolog();
    jit_frame(k_dynarec_frame);
    jit_node_t* cpu = jit_arg();
    jit_node_t* target = jit_arg();
    jit_getarg(DR_CPU, cpu);
    jit_getarg(JIT_R0, target);
    jit_jmpr(JIT_R0);

    jit_node_t* exit = jit_indirect();
    jit_live(JIT_R0);
    jit_live(JIT_R1);
    jit_live(JIT_R2);
    LoadU32(DR_T3, DR_CPU, Offset(&m_cpu->m_dynarec_steps));
    jit_addr(DR_T3, DR_T3, JIT_R1);
    jit_stxi_i(Offset(&m_cpu->m_dynarec_steps), DR_CPU, DR_T3);
    LoadU32(DR_T3, DR_CPU, Offset(&m_cpu->m_dynarec_clocks));
    jit_addr(DR_T3, DR_T3, JIT_R2);
    jit_stxi_i(Offset(&m_cpu->m_dynarec_clocks), DR_CPU, DR_T3);
    jit_retr(JIT_R0);
    jit_epilog();

    jit_prolog();
    jit_tramp(k_dynarec_frame);
    jit_node_t* link = jit_indirect();
    EmitLink(exit);
    jit_node_t* page = jit_indirect();
    EmitPageLink(exit);

    jit_realize();
    jit_set_data(NULL, 0, JIT_DISABLE_DATA | JIT_DISABLE_NOTE);
    jit_set_code(code, capacity);

    bool emitted = IsValidPointer(jit_emit());
    jit_word_t size = 0;

    if (emitted)
    {
        jit_get_code(&size);
        exit_offset = (u32)((u8*)jit_address(exit) - code);
        link_offset = (u32)((u8*)jit_address(link) - code);
        page_offset = (u32)((u8*)jit_address(page) - code);
    }

    jit_clear_state();
    jit_destroy_state();
    InitPointer(_jit);

    code_size = (u32)size;
    return emitted;
}

bool DynarecEmitter::Decode(u32 available, u32 instruction_limit)
{
    I386::DynarecBlock& block = *m_block;
    bool default32 = (m_key & k_dynarec_key_default32) != 0;
    u32 position = 0;
    u32 clocks = 0;
    u32 extra = 0;
    int limit = MIN((int)instruction_limit, k_dynarec_max_instructions);

    m_count = 0;
    block.eip_limit = 0;
    block.live = m_cpu->m_dynarec_lives_used;
    block.live_count = 0;
    block.call_eip = 0;
    block.call_next_eip = 0;

    const u8* ram = m_cpu->m_dynarec_ram;
    bool in_ram = block.host >= ram && block.host < ram + ((size_t)m_cpu->m_dynarec_page_count << 12);
    u8* overlaps = !m_i586 && in_ram ? &m_cpu->m_dynarec_page_overlaps[(block.host - ram) >> 12] : NULL;
    u32 crossing = m_i586 && in_ram ? GetCrossingBytes(available) : 0;
    bool counted = false;

    while (m_count < limit && position < available && position < k_dynarec_max_bytes &&
        block.live_count + k_dynarec_instruction_lives <= k_dynarec_max_lives)
    {
        Instruction& instruction = m_instructions[m_count];
        u32 eip = block.eip + position;

        if (IsValidPointer(overlaps) && m_count > 0 && !m_instructions[m_count - 1].shadow &&
            m_cpu->IsDynarecBlockStart(block.host + position, eip, block.key))
        {
            if (*overlaps >= k_dynarec_overlaps)
                break;

            if (!counted)
                (*overlaps)++;

            counted = true;
        }

        m_cpu->m_passive_bytes = block.host + position;
        m_cpu->m_passive_count = MIN(available + crossing - position, (u32)GT_I386_MAX_INSTRUCTION_LENGTH);
        m_cpu->m_passive_index = 0;

        if (!m_cpu->DecodeInstructionPassive(instruction.context, eip, default32))
            break;

        u32 length = instruction.context.next_eip - eip;

        if (position + length > k_dynarec_max_bytes)
            break;

        // The prefetch queue stays in the page of the block, whose writes the CPU sees
        if (m_cpu->m_prefetch_size != 0 && position + length + m_cpu->m_prefetch_size > available)
            break;

        // The disassembler may decode again from its own copy of the bytes, so the instruction keeps where they are
        instruction.host = block.host + position;
        GetOperandBytes(instruction, instruction.host);
        Classify(instruction);
        SetLiveRegister(instruction);

        // A native that leaves the block through its own exits can't end a shadow that a fallback still needs
        if (m_count > 0 && m_instructions[m_count - 1].shadow && instruction.kind == DYNAREC_NATIVE &&
            instruction.memory && instruction.ends_block)
            break;

        if (m_i586)
            Set586Clocks(instruction);
        else if (m_i486)
            Set486Clocks(instruction);

        if (position + length > available && instruction.kind != DYNAREC_NATIVE)
            break;

        if (m_i586 && m_count > 0 && !instruction.ends_block && (instruction.pair_after & (k_i586_open | k_i586_fmul)) != 0 &&
            (m_count + 1 == limit || position + length + GT_I386_MAX_INSTRUCTION_LENGTH > k_dynarec_max_bytes))
            break;

        if (clocks + instruction.clocks > k_dynarec_max_clocks)
            break;

        if (m_i586)
        {
            m_586_pair = instruction.pair_after;
            m_586_agi = instruction.written;
            m_586_weight = instruction.weight_after;
        }

#if !defined(GT_DISABLE_DISASSEMBLER)
        m_cpu->DisassembleInstruction(eip);
#endif

        SetLiveOperands(instruction);
        SetGuard(instruction);
        instruction.before = clocks;
        instruction.extra_before = extra + (m_i586 ? (instruction.weight_before + 255) >> 8 : 0);
        clocks += instruction.clocks;

        if (m_i586 && instruction.kind == DYNAREC_NATIVE)
        {
            const I386::InstructionContext& c = instruction.context;
            u32 accesses = I386::Get586Accesses(c);
            u32 device = 0;

            for (int k = 0; k < GT_BUS_CLASS_COUNT; k++)
                device = MAX(device, MAX(m_cpu->m_586_device_wait[k][0], m_cpu->m_586_device_wait[k][1]));

            extra += m_count == 0 && m_cpu->Get586Address(c) != 0 ? 1 : 0;
            extra += instruction.memory ? device * MAX(accesses, 1U) : 0;
            extra += !c.two_byte && c.opcode >= 0xD8 && c.opcode <= 0xDF && !instruction.fpu_idle ? 160 : 0;
        }
        // The most a 486 native can add at run time: its misaligned accesses, the AGI clock of a first instruction, a
        // true SETcc condition in a register and a multiplier's clocks, 10 plus its width
        else if (m_i486 && instruction.kind == DYNAREC_NATIVE)
        {
            const I386::InstructionContext& c = instruction.context;
            u32 sizes[8];
            bool writes[8];
            extra += instruction.memory ? 3 * (u32)MAX(GetBusAccesses(c, sizes, writes), 1) : 0;
            extra += m_count == 0 && I386::Get486Base(c) >= 0 ? 1 : 0;
            extra += c.two_byte && (c.opcode2 & 0xF0) == 0x90 && !instruction.memory ? 1 : 0;

            if (c.two_byte ? c.opcode2 == 0xAF : (c.opcode == 0xF6 || c.opcode == 0xF7) && (c.reg == 4 || c.reg == 5))
                extra += 10 + (c.opcode == 0xF6 ? 8 : c.operand_size * 8);

            // An x87 store of a zero or a division at full precision takes longer than the form's fewest clocks
            if (!c.two_byte && c.opcode >= 0xD8 && c.opcode <= 0xDF)
            {
                u32 fewest = 0;
                u32 most = 0;
                m_cpu->GetEscapeClocks(c, fewest, most);
                extra += most - fewest;
            }
        }
        position += length;
        m_count++;

        if (instruction.ends_block || instruction.live_register)
            break;
    }

    m_block->watch_eip = block.eip;
    m_block->watch_length = (u16)MIN(position, available);
    m_block->eip_limit = block.eip + position - 1;
    return m_count != 0;
}

// Bytes the last instruction of a page can take from the next one, when nothing can split both pages in memory: paging,
// video memory, ROM or A20. A guard compares them at each run, so writes to the next page don't need to reach the block
u32 DynarecEmitter::GetCrossingBytes(u32 available) const
{
    size_t offset = (m_block->host - m_cpu->m_dynarec_ram) + available;
    size_t page = offset >> 12;

    if ((m_block->key & k_dynarec_key_paging) != 0 || (offset & 0xFFF) != 0 || page >= m_cpu->m_dynarec_page_count ||
        (page & 0xFF) == 0 || (page >= 0xA0 && page < 0x100))
        return 0;

    s64 rest = m_cpu->m_code_limit - (m_block->eip + available - 1);
    return (u32)MIN(rest, (s64)GT_I386_MAX_INSTRUCTION_LENGTH - 1);
}

void DynarecEmitter::SetLiveRegister(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    const u8* bytes = instruction.host;
    const u8* ram = m_cpu->m_dynarec_ram;
    u8 opcode = c.opcode;

    instruction.live_register = false;

    if (instruction.kind != DYNAREC_NATIVE || c.two_byte || (c.modrm >> 6) != 3 ||
        !((opcode < 0x40 && (opcode & 7) <= 3) || (opcode >= 0x84 && opcode <= 0x8B)) ||
        bytes < ram || bytes >= ram + ((size_t)m_cpu->m_dynarec_page_count << 12))
        return;

    u32 modrm = ((u32)(bytes - ram) & 0xFFF) + instruction.displacement_position - 1;

    if (modrm > 0xFFF || !m_cpu->FindDynarecLive((u32)((bytes - ram) >> 12), modrm, 1))
        return;

    instruction.kind = DYNAREC_HELPER;
    instruction.memory = false;
    instruction.uses = 0;
    instruction.defs = 0;
    instruction.clocks = 0;
    instruction.taken_clocks = 0;
    instruction.live_register = true;
}

// Operands with a byte a rewrite of the page touched are read from the code bytes when the instruction runs: helpers
// decode all their bytes then, natives the immediates EmitImmediate takes and every displacement. A write inside one
// of them keeps the block, any other rewrite of its bytes removes it
void DynarecEmitter::SetLiveOperands(Instruction& instruction)
{
    const u8* bytes = instruction.host;
    const u8* ram = m_cpu->m_dynarec_ram;

    instruction.live_operands = 0;

    if (bytes < ram || bytes >= ram + ((size_t)m_cpu->m_dynarec_page_count << 12))
        return;

    u32 page = (u32)((bytes - ram) >> 12);
    u32 offset = (u32)(bytes - ram) & 0xFFF;
    u32 displacement = offset + instruction.displacement_position;

    if ((instruction.kind != DYNAREC_NATIVE || CanLiveImmediate(instruction)) && IsLiveImmediate(instruction))
    {
        instruction.live_operands |= k_live_immediate;
        AddLiveOperand(offset + instruction.immediate_position, instruction.immediate_size);
    }

    if (instruction.live_register)
        m_cpu->m_dynarec_lives[m_block->live + m_block->live_count++] = (u16)((displacement - 1) | k_dynarec_live_register);

    if (instruction.displacement_size != 0 && displacement + instruction.displacement_size <= 0x1000 &&
        m_cpu->FindDynarecLive(page, displacement, instruction.displacement_size))
    {
        instruction.live_operands |= k_live_displacement;
        AddLiveOperand(displacement, instruction.displacement_size);
    }
}

// Live bytes that no operand reads when the instruction runs, up to four runs of them: the block compares them with
// the bytes it compiled before the instruction, which makes their rewrites safe. Others stay constant bytes
void DynarecEmitter::SetGuard(Instruction& instruction)
{
    const u8* bytes = instruction.host;
    const u8* ram = m_cpu->m_dynarec_ram;
    u32 length = instruction.context.next_eip - instruction.context.start_eip;

    instruction.guard_count = 0;

    if (bytes < ram || bytes >= ram + ((size_t)m_cpu->m_dynarec_page_count << 12))
        return;

    u32 page = (u32)((bytes - ram) >> 12);
    u32 offset = (u32)(bytes - ram) & 0xFFF;
    u32 modrm = instruction.displacement_position - 1;
    u32 displacement_end = instruction.displacement_position + instruction.displacement_size;
    bool helper = instruction.kind != DYNAREC_NATIVE;
    int run = -1;

    if (offset + length > 0x1000)
    {
        instruction.guard_count = 1;
        instruction.guard_first[0] = (u8)(0x1000 - offset);
        instruction.guard_length[0] = (u8)(offset + length - 0x1000);
        return;
    }

    if (!m_cpu->FindDynarecLive(page, offset, length))
        return;

    for (u32 i = 0; i < length; i++)
    {
        bool operand = false;

        if (i >= instruction.displacement_position && i < displacement_end)
            operand = helper || (instruction.live_operands & k_live_displacement) != 0;
        else if (i >= instruction.immediate_position && instruction.immediate_size != 0)
            operand = helper || (instruction.live_operands & k_live_immediate) != 0;
        else if (i == modrm && instruction.live_register)
            operand = true;

        bool guard = !operand && m_cpu->FindDynarecLive(page, offset + i, 1);

        if (guard && run >= 0 && instruction.guard_first[run] + instruction.guard_length[run] == i)
            instruction.guard_length[run]++;
        else if (guard && instruction.guard_count < 4)
        {
            run = instruction.guard_count++;
            instruction.guard_first[run] = (u8)i;
            instruction.guard_length[run] = 1;
        }
        else
            run = -1;
    }

    for (int k = 0; k < instruction.guard_count; k++)
        AddLiveOperand(offset + instruction.guard_first[k], instruction.guard_length[k]);
}

void DynarecEmitter::EmitGuard(Instruction& instruction)
{
    instruction.guard = jit_forward();

    for (int k = 0; k < instruction.guard_count; k++)
    {
        u32 first = instruction.guard_first[k];
        u32 end = first + instruction.guard_length[k];

        while (first < end)
        {
            u32 size = end - first >= 4 ? 4 : end - first >= 2 ? 2 : 1;
            u32 value = 0;

            for (u32 i = 0; i < size; i++)
                value |= (u32)instruction.host[first + i] << (i * 8);

            jit_movi(DR_T0, (jit_word_t)(uintptr_t)(instruction.host + first));
            LoadHost(DR_T0, DR_T0, size * 8);
            jit_patch_at(jit_bnei(DR_T0, (jit_word_t)value), instruction.guard);
            first += size;
        }
    }
}

// The bytes changed since the block was compiled. The block stays, as patched code often comes back, and leaves before
// the instruction for a block compiled from the bytes there now. That block runs its own first instruction in the
// interpreter when it finds it changed too
void DynarecEmitter::EmitGuardFail(Instruction& instruction, int index)
{
    jit_link(instruction.guard);
    EmitX87Pending(instruction.x87_before);
    EmitMaterialize(index);
    StoreEIP(instruction.context.start_eip);
    m_exit_weight = instruction.weight_before;

    if (index == 0 && (m_block->key & k_dynarec_key_alternate) != 0)
    {
        CallStep(NULL, 0, instruction.before, GetSettleRun(instruction), NULL, instruction.weight_before, instruction,
            true);
        Exit(1, instruction.before, k_dynarec_exit_end);
        return;
    }

    // After a helper the interpreter's 486 and Pentium state stands
    const Instruction* previous = index > 0 ? &m_instructions[index - 1] : NULL;
    bool native = IsValidPointer(previous) && previous->kind == DYNAREC_NATIVE;
    u32 lines = m_bus_line_count;

    jit_movi(DR_T0, 1);
    jit_stxi_c(Offset(&m_cpu->m_dynarec_alternate), DR_CPU, DR_T0);
    jit_movi(DR_T0, (jit_word_t)instruction.context.start_eip);
    jit_stxi_i(Offset(&m_cpu->m_dynarec_alternate_eip), DR_CPU, DR_T0);
    m_exit_written = m_i486 && native ? previous->written : -1;
    m_exit_pair = native ? previous->pair_after : 0;
    m_bus_line_count = 0;
    Exit(index, instruction.before, k_dynarec_exit_end, m_timed && native ? &previous->bus_after : NULL);
    m_bus_line_count = lines;
    m_exit_written = -1;
}

// An immediate in RAM with a byte a rewrite of the page touched
bool DynarecEmitter::IsLiveImmediate(const Instruction& instruction) const
{
    const u8* bytes = instruction.host;
    const u8* ram = m_cpu->m_dynarec_ram;

    if (instruction.immediate_size == 0 || bytes < ram || bytes >= ram + ((size_t)m_cpu->m_dynarec_page_count << 12))
        return false;

    u32 immediate = ((u32)(bytes - ram) & 0xFFF) + instruction.immediate_position;

    return immediate + instruction.immediate_size <= 0x1000 &&
        m_cpu->FindDynarecLive((u32)((bytes - ram) >> 12), immediate, instruction.immediate_size);
}

// Page offset in the low 12 bits, length - 1 above
void DynarecEmitter::AddLiveOperand(u32 first, u32 length)
{
    I386::DynarecBlock& block = *m_block;
    m_cpu->m_dynarec_lives[block.live + block.live_count] = (u16)(first | ((length - 1) << 12));
    block.live_count++;
}

// The displacement follows ModR/M and SIB, the immediate takes the rest. MOV moffs has its offset as the displacement
void DynarecEmitter::GetOperandBytes(Instruction& instruction, const u8* bytes) const
{
    const I386::InstructionContext& c = instruction.context;
    u32 length = c.next_eip - c.start_eip;
    u32 position = 0;
    u32 displacement = 0;

    while (position < length && I386IsPrefixByte(bytes[position]))
        position++;

    position += c.two_byte ? 2 : 1;

    if (!c.two_byte && (c.opcode & 0xFC) == 0xA0)
        displacement = c.address_size;
    else if (m_cpu->OPCodeHasModRM(c.two_byte, c.two_byte ? c.opcode2 : c.opcode))
    {
        u8 mod = c.modrm >> 6;
        u8 rm = c.modrm & 7;
        position++;

        if (mod != 3 && c.address_size == 2)
            displacement = (mod == 0 && rm == 6) || mod == 2 ? 2 : mod == 1 ? 1 : 0;
        else if (mod != 3)
        {
            bool direct = mod == 0 && rm == 5;

            if (rm == 4)
            {
                position++;
                direct = mod == 0 && (c.sib & 7) == 5;
            }

            displacement = direct || mod == 2 ? 4 : mod == 1 ? 1 : 0;
        }
    }

    instruction.displacement_position = position;
    instruction.displacement_size = (u8)displacement;
    instruction.immediate_position = position + displacement;
    instruction.immediate_size = (u8)(position + displacement < length ? length - position - displacement : 0);
}

// The natives whose immediate EmitImmediate loads: ALU and TEST with one, MOV of one, PUSH of one and the shift counts
// EmitShiftCount reads
bool DynarecEmitter::CanLiveImmediate(const Instruction& instruction) const
{
    const I386::InstructionContext& c = instruction.context;
    u8 opcode = c.opcode;

    if (c.two_byte)
        return IsDoubleShiftCount(instruction);

    if (opcode < 0x40)
        return (opcode & 7) == 4 || (opcode & 7) == 5;

    if (opcode == 0xC0 || opcode == 0xC1)
        return c.reg != 2 && c.reg != 3;

    return (opcode >= 0x80 && opcode <= 0x83) || (opcode >= 0xB0 && opcode <= 0xBF) || opcode == 0xC6 ||
        opcode == 0xC7 || opcode == 0x68 || opcode == 0x6A || opcode == 0xA8 || opcode == 0xA9 ||
        ((opcode == 0xF6 || opcode == 0xF7) && c.reg <= 1);
}

void DynarecEmitter::LoadLiveOperand(int r, const u8* host, u8 size)
{
#if defined(__aarch64__) && !defined(GT_BIG_ENDIAN) && __WORDSIZE == 64
    if (m_block->live_count > 1)
    {
        intptr_t offset = host - m_instructions[m_count - 1].host;

        if (size == 1)
            jit_ldxi_uc(r, JIT_V(5), offset);
        else if (size == 2)
            jit_ldxi_us(r, JIT_V(5), offset);
        else
            LoadU32(r, JIT_V(5), offset);

        return;
    }
#endif

#if (defined(__x86_64__) || defined(_M_X64)) && __WORDSIZE == 64
    ExecMemory* memory = m_cpu->m_dynarec_memory;

    if (memory->GetWriteView() != memory->GetExecuteView())
    {
        jit_ldxi(r, DR_CPU, Offset(&m_cpu->m_dynarec_ram));
        jit_addi(r, r, host - m_cpu->m_dynarec_ram);
        LoadHost(r, r, size * 8);
        return;
    }

    if (size == 1)
        jit_ldi_uc(r, (jit_pointer_t)host);
    else if (size == 2)
        jit_ldi_us(r, (jit_pointer_t)host);
    else
        jit_ldi_ui(r, (jit_pointer_t)host);
#else
    jit_movi(r, (jit_word_t)(uintptr_t)host);
    LoadHost(r, r, size * 8);
#endif
}

// The constant value, or a live immediate read now, sign-extended from one byte when sign, masked to width
void DynarecEmitter::EmitImmediate(int r, const Instruction& instruction, u32 value, int width, bool sign)
{
    if ((instruction.live_operands & k_live_immediate) == 0)
    {
        jit_movi(r, (jit_word_t)value);
        return;
    }

    LoadLiveOperand(r, instruction.host + instruction.immediate_position, instruction.immediate_size);

    if (sign && instruction.immediate_size == 1)
    {
        jit_extr_c(r, r);
        Mask(r, width);
    }
}

// Flags written by an instruction and overwritten before anything can read them are not computed
// Exits, helpers and instructions that can run in the interpreter see every flag
// The flags each native computes. Hot liveness leaves out the fallbacks: a native keeps for them only a record of its
// operands, from which EmitMaterialize gives those paths the exact flags (live_all)
void DynarecEmitter::ComputeLiveness()
{
    u16 live_all = k_flags_all;
    u16 live_hot = k_flags_all;

    for (int i = m_count - 1; i >= 0; i--)
    {
        Instruction& instruction = m_instructions[i];
        bool defer = IsDeferrable(instruction);
        instruction.live_all = live_all;
        instruction.live = defer ? live_hot : live_all;
        instruction.deferred = defer ? (u16)(live_all & instruction.defs & ~live_hot) : 0;
        instruction.flags_slot = -1;

        if (instruction.kind != DYNAREC_NATIVE)
        {
            live_all = k_flags_all;
            live_hot = k_flags_all;
        }
        else
        {
            live_all = instruction.memory || instruction.shadow || instruction.guard_count != 0 ? k_flags_all :
                (u16)((live_all & ~instruction.defs) | instruction.uses);
            live_hot = (u16)((live_hot & ~instruction.defs) | instruction.uses);
        }
    }

    AssignFlagSlots();
}

// The first x87 instruction of a run checks that the FPU can run and has every exception masked, and its fallback leaves
// the block. Nothing up to the next helper or control instruction changes that
void DynarecEmitter::ComputeX87Ready()
{
    Instruction* checked = NULL;

    for (int i = 0; i < m_count; i++)
    {
        Instruction& instruction = m_instructions[i];
        const I386::InstructionContext& c = instruction.context;
        bool native = instruction.kind == DYNAREC_NATIVE;
        bool escape = native && !c.two_byte && c.opcode >= 0xD8 && c.opcode <= 0xDF;
        instruction.leave_on_fallback = escape && m_x87_tracked;
        instruction.x87_ready = escape && IsValidPointer(checked);

        if (instruction.x87_ready)
            checked->leave_on_fallback = true;
        else if (escape)
            checked = &instruction;

        if (!native || (escape && IsX87Control(c)))
            checked = NULL;
    }
}

// Natives whose flags DynarecFlags can rebuild: the ALU forms, TEST, NEG, INC, DEC, and the shifts and rotates by a
// constant or an inline count. One that falls back leaves its block, as the interpreter writes no record
bool DynarecEmitter::IsDeferrable(const Instruction& instruction) const
{
    const I386::InstructionContext& c = instruction.context;
    u8 opcode = c.opcode;

    if (instruction.kind != DYNAREC_NATIVE || instruction.defs == 0 || c.two_byte)
        return false;

    if (opcode < 0x40)
        return (opcode & 7) <= 5;

    if (opcode == 0xC0 || opcode == 0xC1 || opcode == 0xD0 || opcode == 0xD1 || opcode == 0xD3)
        return c.reg != 2 && c.reg != 3 && (!IsShiftCounted(instruction) || IsInlineShiftCount(instruction));

    if (opcode == 0xF6 || opcode == 0xF7)
        return c.reg <= 1 || c.reg == 3;

    return opcode <= 0x4F || (opcode >= 0x80 && opcode <= 0x85) || opcode == 0xA8 || opcode == 0xA9 || opcode == 0xFE ||
        opcode == 0xFF;
}

// Four records per block. A deferring native takes a slot no earlier one still needs, or computes all its flags
void DynarecEmitter::AssignFlagSlots()
{
    int slot_end[4] = { -1, -1, -1, -1 };

    for (int i = 0; i < m_count; i++)
    {
        Instruction& instruction = m_instructions[i];

        if (instruction.deferred == 0)
            continue;

        u16 owned = instruction.deferred;
        int end = i;

        for (int j = i + 1; j < m_count && owned != 0; j++)
        {
            const Instruction& next = m_instructions[j];
            end = j;
            owned &= next.kind == DYNAREC_NATIVE ? (u16)~next.defs : 0;
        }

        if (owned != 0)
            end = m_count;

        int slot = -1;

        for (int k = 0; k < 4 && slot < 0; k++)
        {
            if (slot_end[k] <= i)
                slot = k;
        }

        if (slot < 0)
        {
            instruction.live = instruction.live_all;
            instruction.deferred = 0;
            continue;
        }

        instruction.flags_slot = (s8)slot;
        slot_end[slot] = end;
    }
}

// A cold path at the start of instruction point (a fallback, or a block leaving past point - 1) first takes the flags
// that deferring natives before it left only in their records
void DynarecEmitter::EmitMaterialize(int point)
{
    static const u16 k_flags[6] = { I386_FLAG_CF, I386_FLAG_PF, I386_FLAG_AF, I386_FLAG_ZF, I386_FLAG_SF, I386_FLAG_OF };
    int owner[6] = { -1, -1, -1, -1, -1, -1 };

    for (int i = 0; i < point && i < m_count; i++)
    {
        const Instruction& instruction = m_instructions[i];

        for (int f = 0; f < 6; f++)
        {
            if (instruction.kind != DYNAREC_NATIVE)
                owner[f] = -1;
            else if ((instruction.defs & k_flags[f]) != 0)
                owner[f] = (instruction.deferred & k_flags[f]) != 0 ? i : -1;
        }
    }

    for (int i = 0; i < point && i < m_count; i++)
    {
        u16 bits = 0;

        for (int f = 0; f < 6; f++)
        {
            if (owner[f] == i)
                bits |= k_flags[f];
        }

        if (bits == 0)
            continue;

        jit_movi(DR_T2, (jit_word_t)(uintptr_t)&I386::DynarecFlags);
        jit_prepare();
        jit_pushargr(DR_CPU);
        jit_pushargi((jit_word_t)GetFlagForm(m_instructions[i], bits));
        jit_finishr(DR_T2);
    }
}

void DynarecEmitter::StoreFlagRecord(const Instruction& instruction, int first, int second, int third)
{
    if (instruction.flags_slot < 0)
        return;

    jit_stxi_i(Offset(&m_cpu->m_dynarec_flags[instruction.flags_slot][0]), DR_CPU, first);

    if (second >= 0)
        jit_stxi_i(Offset(&m_cpu->m_dynarec_flags[instruction.flags_slot][1]), DR_CPU, second);

    if (third >= 0)
        jit_stxi_i(Offset(&m_cpu->m_dynarec_flags[instruction.flags_slot][2]), DR_CPU, third);
}

uintptr_t DynarecEmitter::GetFlagForm(const Instruction& instruction, u16 bits) const
{
    static const u8 k_alu_kinds[8] = { 0, 2, 6, 7, 2, 1, 2, 1 };
    const I386::InstructionContext& c = instruction.context;
    u8 opcode = c.opcode;
    int width = c.operand_size * 8;
    u32 kind = 2;
    u32 operation = 0;
    u32 count = 0;

    if (opcode < 0x40)
    {
        kind = k_alu_kinds[opcode >> 3];
        width = (opcode & 1) == 0 ? 8 : width;
    }
    else if (opcode <= 0x4F)
        kind = opcode <= 0x47 ? 3 : 4;
    else if (opcode >= 0x80 && opcode <= 0x83)
    {
        kind = k_alu_kinds[c.reg];
        width = opcode == 0x80 || opcode == 0x82 ? 8 : width;
    }
    else if (opcode == 0x84 || opcode == 0xA8)
        width = 8;
    else if (opcode == 0xF6 || opcode == 0xF7)
    {
        kind = c.reg == 3 ? 1 : 2;
        width = opcode == 0xF6 ? 8 : width;
    }
    else if (opcode == 0xFE || opcode == 0xFF)
    {
        kind = c.reg == 0 ? 3 : 4;
        width = opcode == 0xFE ? 8 : width;
    }
    else if (opcode >= 0xC0)
    {
        kind = 5;
        operation = c.reg;
        count = IsShiftCounted(instruction) ? 0 : opcode >= 0xD0 ? 1 : c.immediate & 0x1F;
        width = opcode == 0xC0 || opcode == 0xD0 ? 8 : width;
    }

    u32 width_code = width == 8 ? 0 : width == 16 ? 1 : 2;
    return kind | (width_code << 3) | ((u32)instruction.flags_slot << 5) | (operation << 7) | (count << 10) |
        ((u32)bits << 15);
}

// Natives are translated. Helpers run in the interpreter and the block goes on, which needs the instruction to
// leave CS, SS, IF, the mode and the debug state alone. Everything else runs in the interpreter as the last
// instruction of its block: transfers it can't follow, interrupts, system instructions, OUT, INS, OUTS and REP strings
void DynarecEmitter::Classify(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    u8 opcode = c.opcode;
    int width = c.operand_size * 8;
    bool memory = c.memory_operand;
    // Blocks are compiled for one mode, the key holds it
    bool real = m_cpu->m_state.execution_mode != I386_MODE_PROTECTED;

    instruction.kind = DYNAREC_HELPER_LAST;
    instruction.memory = false;
    instruction.ends_block = true;
    instruction.shadow = false;
    instruction.uses = 0;
    instruction.defs = 0;
    instruction.clocks = 0;
    InitPointer(instruction.fallback);
    InitPointer(instruction.resume);
    InitPointer(instruction.settle);
    InitPointer(instruction.after);
    InitPointer(instruction.site);
    InitPointer(instruction.guard);
    instruction.guard_count = 0;

    if (c.lock)
        return;

    instruction.ends_block = false;

    if (c.two_byte)
    {
        u8 opcode2 = c.opcode2;

        if (opcode2 >= 0x80 && opcode2 <= 0x8F)
        {
            // Jcc rel16/32
            SetNative(instruction, 3, false);
            instruction.ends_block = true;
            instruction.uses = GetConditionFlags(opcode2 & 15);
        }
        else if (opcode2 >= 0x90 && opcode2 <= 0x9F)
        {
            // SETcc r/m8. The 486's clocks depend on the condition, which the block adds at run time, except with its
            // cache off, where they also move the prefetch queue
            if (m_i486 && m_timed && m_cpu->m_bus_code_cost != 0)
                instruction.kind = DYNAREC_HELPER;
            else
            {
                SetNative(instruction, memory ? 5 : 4, memory);
                instruction.uses = GetConditionFlags(opcode2 & 15);
            }
        }
        else if (opcode2 == 0xA0 || opcode2 == 0xA8)
            // PUSH FS and GS
            SetNative(instruction, 2, true);
        else if ((opcode2 == 0xA1 || opcode2 == 0xA9) && real)
            // POP FS and GS, outside protected mode no descriptor is loaded
            SetNative(instruction, 7, true);
        else if ((opcode2 == 0xB4 || opcode2 == 0xB5) && memory && real &&
            !(m_timed && GetOperandSegment(c) == (opcode2 == 0xB4 ? I386_SEGMENT_FS : I386_SEGMENT_GS)))
            // LFS and LGS, as LES
            SetNative(instruction, 7, true);
        else if (opcode2 == 0xB6 || opcode2 == 0xB7 || opcode2 == 0xBE || opcode2 == 0xBF)
            SetNative(instruction, memory ? 6 : 3, memory);
        else if ((opcode2 == 0xA4 || opcode2 == 0xAC) && (c.immediate & 0x1F) != 0 &&
            (width == 32 || (c.immediate & 0x1F) <= 16) && !IsLiveImmediate(instruction))
        {
            // SHLD and SHRD by a constant count. A 16-bit count above 16 rotates and stays in the interpreter
            SetNative(instruction, memory ? 7 : 3, memory);
            instruction.defs = k_flags_all;
        }
        else if (IsDoubleShiftCount(instruction) && ((opcode2 & 1) != 0 || IsLiveImmediate(instruction)))
        {
            // By CL or a live count, zero falls back
            SetNative(instruction, memory ? 7 : 3, true);
            instruction.defs = k_flags_all;
        }
        else if (opcode2 == 0xAF && m_i486 && !(m_timed && m_cpu->m_bus_code_cost != 0))
        {
            // IMUL r,r/m on the 486, its multiplier's clocks added at run time, except where clocks move the prefetch
            // queue
            SetNative(instruction, 6 + (memory ? 3 : 0), memory);
            instruction.defs = k_flags_all;
        }
        else if (opcode2 == 0x02 || opcode2 == 0x03 || opcode2 == 0xA3 ||
            opcode2 == 0xAB || opcode2 == 0xB3 || opcode2 == 0xBB || opcode2 == 0xBA || opcode2 == 0xA4 ||
            opcode2 == 0xA5 || opcode2 == 0xAC || opcode2 == 0xAD || opcode2 == 0xAF || opcode2 == 0xBC ||
            opcode2 == 0xBD || opcode2 == 0xA1 || opcode2 == 0xA9 || opcode2 == 0xB4 || opcode2 == 0xB5)
            instruction.kind = DYNAREC_HELPER;
        else if (m_cpu->m_i486 && ((opcode2 & 0xFE) == 0xB0 || (opcode2 & 0xFE) == 0xC0 || (opcode2 & 0xF8) == 0xC8))
            instruction.kind = DYNAREC_HELPER;
        else if (m_cpu->m_i586 && (opcode2 == 0x31 || opcode2 == 0xC7))
            instruction.kind = DYNAREC_HELPER;
        else if (m_cpu->m_i686 && (opcode2 & 0xF0) == 0x40)
            instruction.kind = DYNAREC_HELPER;
        else if (m_cpu->m_mmx && I386::IsMMX(opcode2) && I386::GetMMXOperation(c) != 0)
        {
            if (k_dynarec_x87_moves)
                SetNative(instruction, 0, true);
            else
                instruction.kind = DYNAREC_HELPER;
        }
        else
            instruction.ends_block = true;

        return;
    }

    if (opcode < 0x40 && (opcode & 7) <= 5)
    {
        int operation = opcode >> 3;
        int form = opcode & 7;

        // 32-bit ADC and SBB take their carry from the bit above the width, which 32-bit hosts don't have
        if ((operation == 2 || operation == 3) && !CanCarry((form & 1) == 0 ? 8 : width))
        {
            instruction.kind = DYNAREC_HELPER;
            return;
        }

        SetNative(instruction, form <= 3 && memory ? k_alu_memory_clocks[operation][form] : 2, form <= 3 && memory);
        instruction.defs = k_flags_all;
        instruction.uses = operation == 2 || operation == 3 ? I386_FLAG_CF : 0;
        return;
    }

    switch (opcode)
    {
        case 0x06: case 0x0E: case 0x16: case 0x1E:
            // PUSH segment
            SetNative(instruction, 2, true);
            break;
        case 0x07: case 0x1F:
            // POP ES and DS, outside protected mode no descriptor is loaded
            if (real)
                SetNative(instruction, 7, true);
            else
                instruction.kind = DYNAREC_HELPER;

            break;
        case 0xC4: case 0xC5:
            // LES and LDS outside protected mode, see 8Eh for the operand's own segment
            if (memory && real &&
                !(m_timed && GetOperandSegment(c) == (opcode == 0xC4 ? I386_SEGMENT_ES : I386_SEGMENT_DS)))
                SetNative(instruction, 7, true);
            else
                instruction.kind = DYNAREC_HELPER;

            break;
        case 0x60: case 0x61:
            // PUSHA and POPA
            SetNative(instruction, opcode == 0x60 ? 18 : 24, true);
            break;
        case 0x8F:
            // POP r/m. ESP as the destination, or as the base of an address the interpreter computes with the
            // incremented stack pointer, stays in the interpreter
            if (c.reg != 0)
                instruction.ends_block = true;
            else if (memory ? UsesStackBase(c) : c.rm == I386_REG_ESP)
                instruction.kind = DYNAREC_HELPER;
            else
                SetNative(instruction, memory ? 5 : 4, true);

            break;
        case 0x27: case 0x2F: case 0x37: case 0x3F:
            // DAA, DAS, AAA, AAS
        case 0x62:
            // BOUND
        case 0x9E: case 0x9F:
            // SAHF, LAHF
        case 0xD4: case 0xD5: case 0xD6: case 0xD7:
            // AAM, AAD, SALC, XLAT
            instruction.kind = DYNAREC_HELPER;
            break;
        case 0x69: case 0x6B:
        {
            // IMUL r,r/m,imm: the immediate is the multiplier, so its clocks are known. A live one runs in the
            // interpreter, which reads it
            u32 multiplier = opcode == 0x6B ? (u32)SignExtend(c.immediate, 8) : c.immediate;

            if (IsLiveImmediate(instruction))
            {
                instruction.kind = DYNAREC_HELPER;
                break;
            }

            SetNative(instruction, m_cpu->GetMultiplyClocks(m_cpu->GetMultiplySteps(multiplier, width, true), memory),
                memory);
            instruction.defs = k_flags_all;
            break;
        }
        case 0xC8:
            // ENTER without nesting. Protected mode's segments and pages stay in the interpreter, and so does the bus time
            // of a 16-bit push on a 32-bit stack, which it takes from the EBP after it
            if ((c.immediate2 & 0x1F) == 0 && m_cpu->m_state.execution_mode != I386_MODE_PROTECTED &&
                !(m_timed && width == 16 && (m_key & k_dynarec_key_stack32) != 0))
                SetNative(instruction, 10, true);
            else
                instruction.kind = DYNAREC_HELPER;

            break;
        case 0x9B:
            // WAIT
            SetNative(instruction, 6, true);
            break;
        case 0xC9:
            // LEAVE
            SetNative(instruction, 4, true);
            break;
        case 0xD2: case 0xD3:
            // Shifts and rotates by CL, a count of zero falls back. The rotates through carry run in the interpreter
            if (c.reg != 2 && c.reg != 3)
            {
                SetNative(instruction, memory ? 7 : 3, true);
                instruction.defs = c.reg <= 1 ? (u16)(I386_FLAG_CF | I386_FLAG_OF) : k_flags_all;
            }
            else
                instruction.kind = DYNAREC_HELPER;

            break;
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
            // ESC: the 486's x87 forms EmitEscape takes, the others in the interpreter
            if (IsEscapeNative(c))
                SetNative(instruction, 0, true);
            else
                instruction.kind = DYNAREC_HELPER;

            break;
        case 0x8C:
            // MOV r/m,Sreg
            if (c.reg < I386_SEGMENT_COUNT)
                SetNative(instruction, 2, memory);
            else
                instruction.ends_block = true;

            break;
        case 0x8E:
            // MOV Sreg,r/m for the data segments. SS changes the stack size and CS is invalid. Outside protected mode
            // no descriptor is loaded and the register form starts a shadow. The bus model times the access with the
            // segment the instruction leaves, so one that loads its own operand's segment stays a helper
            if (c.reg != I386_SEGMENT_SS && c.reg != I386_SEGMENT_CS && c.reg < I386_SEGMENT_COUNT && real &&
                !(memory && m_timed && GetOperandSegment(c) == c.reg))
            {
                SetNative(instruction, memory ? 5 : 2, memory);
                instruction.shadow = !memory;
            }
            else if (c.reg != I386_SEGMENT_SS && c.reg != I386_SEGMENT_CS && c.reg < I386_SEGMENT_COUNT)
                instruction.kind = DYNAREC_HELPER;
            else
                instruction.ends_block = true;

            break;
        case 0xAA: case 0xAB: case 0xAC: case 0xAD:
            // STOS and LODS of one element, repeated ones continue in RunRepeatBatch
            if (c.repeat == 0)
                SetNative(instruction, opcode <= 0xAB ? 4 : 5, true);
            else
                instruction.ends_block = true;

            break;
        case 0xA4: case 0xA5:
            // MOVS of one element
            if (c.repeat == 0)
                SetNative(instruction, 7, true);
            else
                instruction.ends_block = true;

            break;
        case 0xA6: case 0xA7: case 0xAE: case 0xAF:
            // CMPS and SCAS
            if (c.repeat == 0)
                instruction.kind = DYNAREC_HELPER;
            else
                instruction.ends_block = true;

            break;
        case 0xE0: case 0xE1: case 0xE2: case 0xE3:
            // LOOPNE, LOOPE, LOOP and JCXZ
            SetNative(instruction, opcode == 0xE3 ? 5 : 11, false);
            instruction.ends_block = true;
            instruction.uses = opcode <= 0xE1 ? I386_FLAG_ZF : 0;
            break;
        case 0xE4: case 0xE5: case 0xEC: case 0xED:
            // IN, DynarecStep leaves the block when the read ends the batch
            instruction.kind = DYNAREC_HELPER;
            break;
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
            // INC/DEC r16/32
            SetNative(instruction, 2, false);
            instruction.defs = k_flags_inc_dec;
            break;
        case 0x9C:
            // PUSHF, which can fault in virtual 8086 mode
            if (m_cpu->m_state.execution_mode == I386_MODE_VM86)
                instruction.kind = DYNAREC_HELPER;
            else
            {
                SetNative(instruction, 4, true);
                instruction.uses = k_flags_all;
            }

            break;
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
            // PUSH r16/32
        case 0x68: case 0x6A:
            // PUSH imm
            SetNative(instruction, 2, true);
            break;
        case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
            // POP r16/32. Timed POP ESP stays interpreted: its bus time reads the stack from ESP
            if (opcode == 0x5C && (m_timed || m_i486))
                instruction.kind = DYNAREC_HELPER;
            else
                SetNative(instruction, 4, true);
            break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
        case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F:
            // Jcc rel8
            SetNative(instruction, 3, false);
            instruction.ends_block = true;
            instruction.uses = GetConditionFlags(opcode & 15);
            break;
        case 0x80: case 0x81: case 0x82: case 0x83:
            // Group 1 r/m,imm
            if ((c.reg == 2 || c.reg == 3) && !CanCarry(opcode == 0x80 || opcode == 0x82 ? 8 : width))
                instruction.kind = DYNAREC_HELPER;
            else
            {
                SetNative(instruction, memory ? (c.reg == 7 ? 5 : 7) : 2, memory);
                instruction.defs = k_flags_all;
                instruction.uses = c.reg == 2 || c.reg == 3 ? I386_FLAG_CF : 0;
            }

            break;
        case 0x84: case 0x85:
            // TEST r/m,r
            SetNative(instruction, memory ? 5 : 2, memory);
            instruction.defs = k_flags_all;
            break;
        case 0x86: case 0x87:
            // XCHG r/m,r
            if (m_cpu->m_magic_breakpoint && (opcode == 0x87) && (c.modrm == 0xDB))
                instruction.ends_block = true;
            else
                SetNative(instruction, memory ? 5 : 3, memory);
            break;
        case 0x88: case 0x89:
            // MOV r/m,r
            SetNative(instruction, 2, memory);
            break;
        case 0x8A: case 0x8B:
            // MOV r,r/m
            SetNative(instruction, memory ? 4 : 2, memory);
            break;
        case 0x8D:
            // LEA, the register form is invalid
            if (memory)
                SetNative(instruction, 2, false);
            else
                instruction.kind = DYNAREC_HELPER;

            break;
        case 0x90:
            // NOP
            SetNative(instruction, 3, false);
            break;
        case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
            // XCHG eAX,r
            SetNative(instruction, 3, false);
            break;
        case 0x98:
            // CBW/CWDE
            SetNative(instruction, 3, false);
            break;
        case 0x99:
            // CWD/CDQ
            SetNative(instruction, 2, false);
            break;
        case 0xA0: case 0xA1:
            // MOV accumulator,moffs
            SetNative(instruction, 4, true);
            break;
        case 0xA2: case 0xA3:
            // MOV moffs,accumulator
            SetNative(instruction, 2, true);
            break;
        case 0xA8: case 0xA9:
            // TEST accumulator,imm
            SetNative(instruction, 2, false);
            instruction.defs = k_flags_all;
            break;
        case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
        case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
            // MOV r,imm
            SetNative(instruction, 2, false);
            break;
        case 0xC0: case 0xC1: case 0xD0: case 0xD1:
        {
            // Rotates and shifts by a constant, the rotates through carry run in the interpreter. A live count is read
            // when the instruction runs, as D2 and D3 read CL
            int shift_width = opcode == 0xC0 || opcode == 0xD0 ? 8 : width;
            u32 count = opcode >= 0xD0 ? 1 : (c.immediate & 0x1F);

            if (opcode <= 0xC1 && c.reg != 2 && c.reg != 3 && IsLiveImmediate(instruction))
            {
                SetNative(instruction, memory ? 7 : 3, true);
                instruction.defs = c.reg <= 1 ? (u16)(I386_FLAG_CF | I386_FLAG_OF) : k_flags_all;
            }
            else if (count != 0 && (c.reg <= 1 || (c.reg >= 4 && count <= (u32)shift_width)))
            {
                SetNative(instruction, memory ? 7 : 3, memory);
                instruction.defs = c.reg <= 1 ? (u16)(I386_FLAG_CF | I386_FLAG_OF) : k_flags_all;
            }
            else
                instruction.kind = DYNAREC_HELPER;

            break;
        }
        case 0xC2: case 0xC3:
            // RET near
            SetNative(instruction, 10, true);
            instruction.ends_block = true;
            break;
        case 0xC6: case 0xC7:
            // MOV r/m,imm
            if (c.reg == 0)
                SetNative(instruction, 2, memory);
            else
                instruction.kind = DYNAREC_HELPER;

            break;
        case 0xE8:
            // CALL near
            SetNative(instruction, 7, true);
            instruction.ends_block = true;
            break;
        case 0xE9: case 0xEB:
            // JMP near and short
            SetNative(instruction, 7, false);
            instruction.ends_block = true;
            break;
        case 0xF5:
            // CMC
            SetNative(instruction, 2, false);
            instruction.uses = I386_FLAG_CF;
            instruction.defs = I386_FLAG_CF;
            break;
        case 0xF6: case 0xF7:
            // Group 3. MUL and IMUL on the 486 add their multiplier's clocks at run time, except where clocks move the
            // prefetch queue. DIV and IDIV fall back where the handler faults or loops
            if (c.reg <= 3)
            {
                static const u8 k_memory_extra[4] = { 3, 3, 4, 4 };
                SetNative(instruction, 2 + (memory ? k_memory_extra[c.reg] : 0), memory);
                instruction.defs = c.reg <= 1 || c.reg == 3 ? k_flags_all : 0;
            }
            else if (c.reg <= 5 && m_i486 && !(m_timed && m_cpu->m_bus_code_cost != 0))
            {
                SetNative(instruction, 6 + (memory ? 3 : 0), memory);
                instruction.defs = k_flags_all;
            }
            else if (c.reg >= 6)
            {
                static const u8 k_divide_clocks[3][2] = { { 14, 19 }, { 22, 27 }, { 38, 43 } };
                int size = opcode == 0xF6 ? 0 : width == 16 ? 1 : 2;
                SetNative(instruction, k_divide_clocks[size][c.reg - 6] + (memory && c.reg == 6 ? 3 : 0), true);
                instruction.defs = k_flags_all;
            }
            else
                instruction.kind = DYNAREC_HELPER;

            break;
        case 0xF8: case 0xF9:
            // CLC, STC
            SetNative(instruction, 2, false);
            instruction.defs = I386_FLAG_CF;
            break;
        case 0xFA: case 0xFB:
            // CLI and STI. Outside real mode a CPL above IOPL faults, which the fallback takes. STI starts a shadow
            SetNative(instruction, 3, m_cpu->m_state.execution_mode != I386_MODE_REAL);
            instruction.shadow = opcode == 0xFB;
            break;
        case 0xFC: case 0xFD:
            // CLD, STD
            SetNative(instruction, 2, false);
            break;
        case 0xFE: case 0xFF:
            // Group 4 and 5: INC and DEC natively, near indirect transfers and PUSH in the interpreter
            if (c.reg <= 1)
            {
                SetNative(instruction, memory ? 6 : 2, memory);
                instruction.defs = k_flags_inc_dec;
            }
            else if (opcode == 0xFF && (c.reg == 2 || c.reg == 4))
            {
                SetNative(instruction, memory ? 10 : 7, true);
                instruction.ends_block = true;
            }
            else if (opcode == 0xFF && c.reg == 6)
                SetNative(instruction, memory ? 5 : 2, true);
            else
                instruction.ends_block = true;

            break;
        default:
            instruction.ends_block = true;
            break;
    }
}

// The memory operand's segment, as CalculateEffectiveOffset picks it
u8 DynarecEmitter::GetOperandSegment(const I386::InstructionContext& c) const
{
    u8 mod = c.modrm >> 6;
    u8 rm = c.modrm & 7;
    bool stack = false;

    if (c.segment_override != 0xFF)
        return c.segment_override;

    if (c.address_size == 2)
        stack = rm == 2 || rm == 3 || (rm == 6 && mod != 0);
    else if (rm == 4)
        stack = (mod != 0 || (c.sib & 7) != 5) && ((c.sib & 7) == I386_REG_EBP || (c.sib & 7) == I386_REG_ESP);
    else
        stack = (mod != 0 || rm != 5) && rm == I386_REG_EBP;

    return stack ? (u8)I386_SEGMENT_SS : (u8)I386_SEGMENT_DS;
}

// ESP as the base of a 32-bit address
bool DynarecEmitter::UsesStackBase(const I386::InstructionContext& c) const
{
    u8 mod = c.modrm >> 6;

    return c.address_size == 4 && (c.modrm & 7) == 4 && (c.sib & 7) == I386_REG_ESP && (mod != 0 || (c.sib & 7) != 5);
}

bool DynarecEmitter::CanCarry(int width) const
{
#if __WORDSIZE == 64
    UNUSED(width);
    return true;
#else
    return width < 32;
#endif
}

void DynarecEmitter::SetNative(Instruction& instruction, u32 clocks, bool memory)
{
    instruction.kind = DYNAREC_NATIVE;
    instruction.memory = memory;
    instruction.clocks = clocks + (instruction.context.memory_operand ? GetAddressClocks(instruction.context) : 0);
    instruction.taken_clocks = instruction.clocks;
}

// The 486 clocks of a native as Apply486Clocks counts them: the form, its prefixes and the AGI clock against the
// instruction before it in the block. Helpers count their own in DynarecStep
void DynarecEmitter::Set486Clocks(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    instruction.written = I386::Get486Written(c);

    if (instruction.kind != DYNAREC_NATIVE)
        return;

    u32 prefixes = I386::Count486Prefixes(m_cpu->m_passive_bytes, c.next_eip - c.start_eip);
    int base = I386::Get486Base(c);
    u32 agi = base >= 0 && m_count > 0 && (m_instructions[m_count - 1].written & (1 << base)) != 0 ? 1 : 0;
    bool set = c.two_byte && c.opcode2 >= 0x90 && c.opcode2 <= 0x9F;

    // SETcc's clocks with its condition false, EmitSETcc adds the difference of a true one. The multiplies by r/m add
    // theirs at run time, IMUL by an immediate knows them. ESC counts the x87's fewest, DynarecEscape adds the rest
    bool escape = !c.two_byte && c.opcode >= 0xD8 && c.opcode <= 0xDF;
    u32 most = 0;
    u32 form = 0;

    if (escape)
        m_cpu->GetEscapeClocks(c, form, most);
    else
        form = m_cpu->Get486Clocks(c, false);
    bool multiply = c.two_byte ? c.opcode2 == 0xAF : (c.opcode == 0xF6 || c.opcode == 0xF7) && (c.reg == 4 || c.reg == 5);

    if (form == k_i486_data)
        form = multiply ? 0 : m_cpu->Get486DataClocks(c);

    u32 taken = escape ? form : m_cpu->Get486Clocks(c, true);

    if (taken == k_i486_data)
        taken = form;

    instruction.bus_clocks = (set ? (c.memory_operand ? 4 : 3) : form) + prefixes;
    instruction.clocks = instruction.bus_clocks + agi;
    instruction.taken_clocks = taken + prefixes + agi;
}

void DynarecEmitter::Set586Clocks(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    u32 prefixes = I386::Count486Prefixes(m_cpu->m_passive_bytes, c.next_eip - c.start_eip);
    u32 pairing = m_cpu->Get586Pairing(c, prefixes);
    u32 written = I386::Get486Written(c);
    u32 stall_prefixes = m_cpu->Count586Prefixes(c, prefixes);
    u32 accesses = I386::Get586Accesses(c);
    u32 named = m_cpu->Get586Named(c);
    u32 address = m_cpu->Get586Address(c);
    bool packs = named <= 0xFF && address <= 0xFF && written <= 0xFF && stall_prefixes <= 0xF && accesses <= 0xF;
    instruction.static_pairing = packs ? pairing : k_i586_unknown;
    instruction.static_packed = named | (address << 8) | (written << 16) | (accesses << 24) | (stall_prefixes << 28);
    u32 implicit = (pairing & (k_i586_push | k_i586_pop)) != 0 ? 1U << I386_REG_ESP : 0;
    u32 kind = pairing >> 24;
    bool native = instruction.kind == DYNAREC_NATIVE;
    bool escape = !c.two_byte && c.opcode >= 0xD8 && c.opcode <= 0xDF;
    bool loop = !c.two_byte && c.opcode >= 0xE0 && c.opcode <= 0xE3;
    bool jump = loop || (c.two_byte ? (c.opcode2 & 0xF0) == 0x80 : (c.opcode & 0xF0) == 0x70);
    u32 clocks = 0;
    u32 taken = 0;
    instruction.fpu_idle = m_586_fpu_idle;

    if (escape)
    {
        u32 busy = 0;
        clocks = m_cpu->Get586EscapeClocks(c, busy);
        taken = clocks;

        if (!m_cpu->Is586FPUFree(c))
            m_586_fpu_idle = busy == 0;
    }
    else if (native || kind == k_i586_uv || kind == k_i586_pu)
    {
        clocks = m_cpu->Get586Clocks(c, false);
        taken = loop ? m_cpu->Get586Clocks(c, true) : clocks;

        if (clocks == k_i486_keep)
        {
            clocks = m_cpu->Get486Clocks(c, false);
            taken = m_cpu->Get486Clocks(c, true);

            if (clocks == k_i486_data)
                clocks = m_cpu->Get486DataClocks(c);

            if (taken == k_i486_data)
                taken = clocks;

            if (clocks == k_i486_keep || taken == k_i486_keep)
            {
                clocks = 0;
                taken = 0;

                if (native)
                    instruction.kind = DYNAREC_HELPER;

                native = false;
            }
        }
    }

    u32 charged = 0;
    u32 charged_taken = 0;
    u32 state = I386::Pair586(m_586_pair, pairing, written | implicit, clocks, named, charged);
    I386::Pair586(m_586_pair, pairing, written | implicit, taken, named, charged_taken);
    bool paired = (state & k_i586_paired) != 0;
    u32 stalls = stall_prefixes + (m_count > 0 && (m_586_agi & address) != 0 ? 1 : 0);
    u32 penalty = m_cpu->Get586Penalty(paired && !loop);
    bool backward = jump && I386::Is586Backward(c);

    instruction.pair_before = m_586_pair;
    instruction.pair_after = state & ~k_i586_paired;
    instruction.weight_before = m_586_weight;
    instruction.weight_after = m_586_weight + (native ? m_cpu->Get586Weight(c, accesses) : 0);
    instruction.written = (u8)(paired ? m_586_agi | written : written);

    if (instruction.live_register)
    {
        instruction.static_pairing = k_i586_checked;
        instruction.static_packed = instruction.pair_after;
    }

    if (!native)
        return;

    instruction.clocks = charged + stalls + (jump && backward ? penalty : 0);
    instruction.taken_clocks = charged_taken + stalls + (jump && !backward ? penalty : 0);
    instruction.bus_clocks = instruction.clocks;
}

void DynarecEmitter::Store586Pair(u32 pair)
{
    jit_movi(DR_T0, (jit_word_t)pair);
    jit_stxi_i(Offset(&m_cpu->m_586_pair), DR_CPU, DR_T0);
}

void DynarecEmitter::Emit586Fold(int clocks, int t1, int t2)
{
    if (!m_i586 || m_exit_weight == 0)
        return;

    intptr_t fraction = Offset(&m_cpu->m_586_fraction);

    jit_ldxi_i(t1, DR_CPU, fraction);
    jit_addi(t1, t1, (jit_word_t)m_exit_weight);
    jit_andi(t2, t1, 0xFF);
    jit_stxi_i(fraction, DR_CPU, t2);
    jit_rshi_u(t1, t1, 8);
    jit_addr(clocks, clocks, t1);
}

// The base and index clock of the 386 effective address unit, as DecodeOperands counts it
u32 DynarecEmitter::GetAddressClocks(const I386::InstructionContext& c) const
{
    u8 mod = c.modrm >> 6;
    u8 rm = c.modrm & 7;

    if (c.address_size == 2)
        return rm <= 3 ? 1 : 0;

    if (rm == 4)
        return ((c.sib >> 3) & 7) != 4 && (mod != 0 || (c.sib & 7) != 5) ? 1 : 0;

    return 0;
}

// The m clocks of a transfer whose target instruction lies in the code window, counted from the same bytes
// GetNextInstructionComponents reads there. The block watches those bytes too and needs them inside the CS limit
bool DynarecEmitter::GetTargetComponents(u32 target, u32& components)
{
    u32 offset = target - m_cpu->m_code_window_eip;

    if (offset >= m_cpu->m_code_window_size)
        return false;

    u32 count = MIN(m_cpu->m_code_window_size - offset, (u32)GT_I386_MAX_INSTRUCTION_LENGTH);
    bool truncated = true;
    u32 counted = m_cpu->CountTargetComponents(m_cpu->m_code_window + offset, count, truncated);

    u32 start = MIN(m_block->watch_eip, target);
    u32 end = MAX(m_block->watch_eip + m_block->watch_length, target + count);
    u32 watch_end = m_block->watch_eip + m_block->watch_length;

    // Live bytes in the target could change its components under the block, and live bytes the span adds to what it
    // watches would remove it at every rewrite: such a target is counted when the transfer runs
    if (truncated || end - start > k_dynarec_max_watch || HasLiveBytes(target, count) ||
        (start < m_block->watch_eip && HasLiveBytes(start, m_block->watch_eip - start)) ||
        (end > watch_end && HasLiveBytes(watch_end, end - watch_end)))
        return false;

    components = counted;
    m_block->watch_eip = start;
    m_block->watch_length = (u16)(end - start);
    m_block->eip_limit = MAX(m_block->eip_limit, target + count - 1);
    return true;
}

// Whether the bytes hold a byte the page saw rewritten or a byte of an operand the block reads live, which covers all
// of the operand
bool DynarecEmitter::HasLiveBytes(u32 eip, u32 length) const
{
    const u8* ram = m_cpu->m_dynarec_ram;
    const u8* host = m_cpu->m_code_window + (eip - m_cpu->m_code_window_eip);

    if (host < ram || host >= ram + ((size_t)m_cpu->m_dynarec_page_count << 12))
        return false;

    u32 first = (u32)(host - ram) & 0xFFF;
    u32 last = first + length - 1;

    if (m_cpu->FindDynarecLive((u32)((host - ram) >> 12), first, length))
        return true;

    for (u32 i = 0; i < m_block->live_count; i++)
    {
        u16 live = m_cpu->m_dynarec_lives[m_block->live + i];
        u32 live_first = live & 0xFFF;
        u32 live_last = (live & k_dynarec_live_register) == k_dynarec_live_register ? live_first :
            live_first + (live >> 12);

        if (live_first <= last && first <= live_last)
            return true;
    }

    return false;
}

u16 DynarecEmitter::GetConditionFlags(int condition) const
{
    static const u16 k_condition_flags[8] =
    {
        I386_FLAG_OF, I386_FLAG_CF, I386_FLAG_ZF, I386_FLAG_CF | I386_FLAG_ZF,
        I386_FLAG_SF, I386_FLAG_PF, I386_FLAG_SF | I386_FLAG_OF, I386_FLAG_SF | I386_FLAG_OF | I386_FLAG_ZF
    };

    return k_condition_flags[(condition >> 1) & 7];
}

// A run restarts after each helper
void DynarecEmitter::ComputeBus()
{
    BusRun empty = { 0, 0, 0, 0, k_i386_bus_queue, 0, 0, 0, 0, false, false, false };
    BusRun run = empty;

    for (int i = 0; i < m_count; i++)
    {
        Instruction& instruction = m_instructions[i];
        const I386::InstructionContext& c = instruction.context;

        instruction.bus_before = run;
        instruction.bus_code_row = m_timed ? m_cpu->GetBusCodeRow(c.start_eip, c.next_eip - c.start_eip) : 0;
        instruction.transfer_static = false;
        instruction.transfer_known = false;

        if (!m_timed)
            continue;

        if (instruction.kind == DYNAREC_NATIVE)
        {
            ComputeBusTransfer(instruction);
            instruction.bus_after = AppendBus(run, instruction, false);
            instruction.bus_taken = AppendBus(run, instruction, true);
            run = instruction.bus_after;
        }
        else
        {
            instruction.bus_after = empty;
            instruction.bus_taken = empty;
            run = empty;
        }
    }
}

// The most bus time a run leaves pending at each instruction's start, in whole clocks: its stall from an empty queue,
// and what its natives' accesses and new code lines can add at run time. A helper leaves the run's time counted
void DynarecEmitter::ComputeBusBounds()
{
    const I386::BusTiming& bus = m_cpu->m_bus;
    u32 cost = m_cpu->m_bus_code_cost;
    bool lines = m_timed && cost == 0 && bus.line_fill != 0;
    u32 change = MAX(bus.dram_change[0], bus.dram_change[1]);
    u32 base = m_cpu->m_bus_code_base;
    u32 line_next = 0;
    u32 run_change = 0;
    u32 run_line = 0;
    u32 run_lines = 0;

    for (int i = 0; i < m_count; i++)
    {
        Instruction& instruction = m_instructions[i];
        const I386::InstructionContext& c = instruction.context;
        const BusRun& run = instruction.bus_before;
        u64 worst = (u64)GetBusStall(run, 0) * cost + run.add + run_change + (u64)run_lines * bus.line_fill;
        u32 first = MAX((c.start_eip + base) >> 4, line_next);
        u32 end = (c.next_eip - 1 + base) >> 4;

        instruction.bus_bound = m_timed ? (u32)((worst + 0xFFFF) >> 16) : 0;
        instruction.bus_change = run_change;
        instruction.bus_line = run_line;
        instruction.bus_lines = run_lines;
        line_next = MAX(line_next, end + 1);

        if (instruction.kind != DYNAREC_NATIVE)
        {
            run_change = 0;
            run_lines = 0;
            continue;
        }

        run_change += instruction.memory ? 2 * change : 0;

        if (lines && end >= first)
        {
            run_line = run_lines == 0 ? first : run_line;
            run_lines += end - first + 1;
        }
    }
}

u32 DynarecEmitter::GetCheckClocks(int index) const
{
    const Instruction& instruction = m_instructions[index];
    return instruction.before + instruction.extra_before + instruction.bus_bound;
}

// From the pool CompileDynarecBlock reserved
const I386::DynarecCheck* DynarecEmitter::AddCheck(int index)
{
    const Instruction& instruction = m_instructions[index];
    const BusRun& run = instruction.bus_before;
    u32 cost = m_timed ? m_cpu->m_bus_code_cost : 0;
    I386::DynarecCheck& check = m_cpu->m_dynarec_checks[m_cpu->m_dynarec_checks_used++];
    check.clocks = GetCheckClocks(index);
    check.exec = instruction.before + instruction.extra_before;
    check.knee = m_timed ? run.knee : 0;
    check.cost = cost;
    check.add = m_timed ? run.floor * cost + run.add + instruction.bus_change : 0;
    check.line = instruction.bus_line;
    check.lines = m_timed ? instruction.bus_lines : 0;
    return &check;
}

void DynarecEmitter::ComputeBusTransfer(Instruction& instruction)
{
    u32 target = 0;
    u32 components = 0;

    instruction.transfer_static = GetStaticTarget(instruction.context, target);
    instruction.transfer_target = target;
    instruction.transfer_level = 0;
    instruction.transfer_add = 0;
    // The 486 has no m clocks
    instruction.transfer_known = instruction.transfer_static && (m_i486 || GetTargetComponents(target, components));

    if (!instruction.transfer_known)
        return;

    instruction.transfer_target = target;
    instruction.transfer_level = m_cpu->GetBusTransferLevel(target + m_cpu->m_bus_code_base, components,
        instruction.transfer_add);
}

bool DynarecEmitter::GetStaticTarget(const I386::InstructionContext& c, u32& target) const
{
    int width = c.operand_size * 8;
    s32 displacement = 0;

    if (c.two_byte)
    {
        if ((c.opcode2 & 0xF0) != 0x80)
            return false;

        displacement = SignExtend(c.immediate, width);
    }
    else if ((c.opcode & 0xF0) == 0x70 || (c.opcode & 0xFC) == 0xE0 || c.opcode == 0xEB)
        displacement = SignExtend(c.immediate, 8);
    else if (c.opcode == 0xE8 || c.opcode == 0xE9)
        displacement = SignExtend(c.immediate, width);
    else
        return false;

    target = c.next_eip + (u32)displacement;

    if (c.operand_size == 2)
        target &= 0xFFFF;

    return true;
}

DynarecEmitter::BusRun DynarecEmitter::AppendBus(const BusRun& run, const Instruction& instruction, bool transfer)
    const
{
    const I386::InstructionContext& c = instruction.context;
    const I386::BusTiming& bus = m_cpu->m_bus;
    u32 sizes[8];
    bool writes[8];
    int count = GetBusAccesses(c, sizes, writes);
    u32 data = 0;

    for (int i = 0; i < count; i++)
        data += (m_cpu->GetBusCycles(sizes[i]) << 8) | 1;

    u32 accesses = data & 0xFF;
    u32 cycles = data >> 8;
    u32 length = (c.next_eip - c.start_eip) << 8;
    u32 need = m_cpu->GetBusCodeNeed(c.next_eip, c.next_eip - c.start_eip);
    // The 486's AGI clock waits for an address, not for the bus
    u32 clocks = m_i486 ? instruction.bus_clocks : instruction.clocks;
    u32 free = clocks > accesses * 2 ? clocks - accesses * 2 : 0;
    u32 prefetch = free * m_cpu->m_bus_code_rate;

    BusRun result;
    u32 low_stall = GetBusStall(run, 0) + (need > GetBusLevel(run, 0) ? need - GetBusLevel(run, 0) : 0);
    u32 high_stall = GetBusStall(run, k_i386_bus_queue) + (need > GetBusLevel(run, k_i386_bus_queue) ?
        need - GetBusLevel(run, k_i386_bus_queue) : 0);

    if (low_stall - high_stall >= k_i386_bus_queue)
    {
        result.knee = (s32)low_stall;
        result.floor = 0;
    }
    else
    {
        result.knee = (s32)(low_stall - high_stall);
        result.floor = high_stall;
    }

    // The level moves by clamp(x + prefetch - length, prefetch + need - length, queue), so the clamps compose
    s32 step = (s32)prefetch - (s32)length;
    result.offset = run.offset + step;
    result.low = StepBusLevel(run.low, step, prefetch + need - length);
    result.high = StepBusLevel(run.high, step, prefetch + need - length);
    result.add = run.add + cycles * bus.cycle_refresh + ((cycles - accesses) << 17);
    result.target = 0;
    result.stall_below = 0;
    result.stall = k_dynarec_stall_never;
    result.transfer = transfer;
    result.access = false;
    result.static_target = false;

    for (int i = 0; i < count; i++)
        result.add += m_cpu->GetBusDramFold(sizes[i], !writes[i], writes[i], instruction.bus_code_row, m_i486);

    // For a target outside the code window the dispatcher sets the queue
    // The instruction stalled when its level, clamp(s + offset, low, high) of the run before it, was under need
    if (transfer)
    {
        result.offset = 0;
        result.low = instruction.transfer_level;
        result.high = instruction.transfer_level;
        result.add += bus.refill + instruction.transfer_add;
        result.target = instruction.transfer_target;
        result.access = count != 0;
        result.static_target = instruction.transfer_static;
        result.stall = run.low >= need ? k_dynarec_stall_never : run.high < need ? k_dynarec_stall_always : k_dynarec_stall_below;
        result.stall_below = (s32)need - run.offset;
    }

    // Code the 486's cache serves keeps no queue level, as in the interpreter
    if (m_cpu->m_bus_code_cost == 0)
    {
        result.knee = 0;
        result.floor = 0;
        result.offset = 0;
        result.low = 0;
        result.high = k_i386_bus_queue;
        result.stall = k_dynarec_stall_never;
        result.stall_below = 0;
    }

    return result;
}

// The data accesses of a native, in the order and with the sizes AddBusTime takes them
int DynarecEmitter::GetBusAccesses(const I386::InstructionContext& c, u32* sizes, bool* writes)
{
    u8 pattern = I386::GetBusPattern(c);
    u32 size = (pattern & k_i386_bus_byte) != 0 ? 1 : (pattern & k_i386_bus_word) != 0 ? 2 : c.operand_size;
    int count = 0;

    switch (pattern & k_i386_bus_pattern_mask)
    {
        case I386_BUS_READ:
        case I386_BUS_WRITE:
        case I386_BUS_RMW:
            if (!c.memory_operand)
                break;

            if ((pattern & k_i386_bus_pattern_mask) != I386_BUS_WRITE)
                AddBusAccess(sizes, writes, count, size, false);

            if ((pattern & k_i386_bus_pattern_mask) != I386_BUS_READ)
                AddBusAccess(sizes, writes, count, size, true);

            break;
        case I386_BUS_POP:
        case I386_BUS_RET:
        case I386_BUS_MOFFS_READ:
        case I386_BUS_LEAVE:
            AddBusAccess(sizes, writes, count, size, false);
            break;
        case I386_BUS_PUSH:
        case I386_BUS_ENTER:
        case I386_BUS_CALL:
        case I386_BUS_MOFFS_WRITE:
            AddBusAccess(sizes, writes, count, size, true);
            break;
        case I386_BUS_PUSH_READ:
        case I386_BUS_CALL_RM:
            if (c.memory_operand)
                AddBusAccess(sizes, writes, count, size, false);

            AddBusAccess(sizes, writes, count, size, true);
            break;
        case I386_BUS_JUMP_RM:
            if (c.memory_operand)
                AddBusAccess(sizes, writes, count, size, false);

            break;
        case I386_BUS_POP_WRITE:
            AddBusAccess(sizes, writes, count, size, false);

            if (c.memory_operand)
                AddBusAccess(sizes, writes, count, size, true);

            break;
        case I386_BUS_READ_FAR:
            if (c.memory_operand)
            {
                AddBusAccess(sizes, writes, count, size, false);
                AddBusAccess(sizes, writes, count, 2, false);
            }

            break;
        case I386_BUS_ESC:
            // Only natives list their accesses, and ESC is one only with an FPU
            if (c.memory_operand)
            {
                bool write = false;
                u32 operand = X87::GetMemoryOperandSize(c.opcode, c.modrm, c.operand_size == 4, write);

                for (u32 done = 0; done < operand && count < 8; done += 4)
                    AddBusAccess(sizes, writes, count, MIN(operand - done, 4U), write);
            }

            break;
        case I386_BUS_PUSHA:
        case I386_BUS_POPA:
            for (int i = 0; i < 8; i++)
                AddBusAccess(sizes, writes, count, size, (pattern & k_i386_bus_pattern_mask) == I386_BUS_PUSHA);

            break;
        case I386_BUS_STRING:
        {
            // The element of MOVS, LODS and STOS
            u32 width = (c.opcode & 1) != 0 ? c.operand_size : 1;

            if ((c.opcode & 0xFE) != 0xAA)
                AddBusAccess(sizes, writes, count, width, false);

            if ((c.opcode & 0xFE) != 0xAC)
                AddBusAccess(sizes, writes, count, width, true);

            break;
        }
        default:
            break;
    }

    return count;
}

void DynarecEmitter::AddBusAccess(u32* sizes, bool* writes, int& count, u32 size, bool write)
{
    sizes[count] = size;
    writes[count] = write;
    count++;
}

u32 DynarecEmitter::StepBusLevel(u32 level, s32 step, u32 prefetch)
{
    s32 value = MAX((s32)level + step, (s32)prefetch);
    return MIN((u32)value, k_i386_bus_queue);
}

u32 DynarecEmitter::GetBusStall(const BusRun& run, u32 level)
{
    s32 knee = run.knee - (s32)level;
    return (knee > 0 ? (u32)knee : 0) + run.floor;
}

u32 DynarecEmitter::GetBusLevel(const BusRun& run, u32 level)
{
    s32 value = (s32)level + run.offset;
    value = MAX(value, (s32)run.low);
    return MIN((u32)value, run.high);
}

// What the entry level can't change is folded at compile time. Transfers carry whole clocks. T0 to T2 scratch
void DynarecEmitter::EmitBusRun(const BusRun& run, int carry)
{
    intptr_t queue = Offset(&m_cpu->m_bus_queue);
    intptr_t fraction = Offset(&m_cpu->m_bus_fraction);
    u32 cost = m_cpu->m_bus_code_cost;
    bool stall = run.knee > 0;
    bool fixed = run.low == run.high;

    // Code the 486's cache serves keeps no queue level: only the fraction moves
    if (cost == 0)
    {
        if (!run.transfer && run.add == 0)
            return;

        jit_ldxi_i(DR_T2, DR_CPU, fraction);

        if (run.add != 0)
            jit_addi(DR_T2, DR_T2, (jit_word_t)run.add);

        if (run.transfer)
        {
            jit_rshi(carry, DR_T2, 16);
            jit_andi(DR_T2, DR_T2, 0xFFFF);
        }

        jit_stxi_i(fraction, DR_CPU, DR_T2);
        return;
    }

    if (stall || !fixed)
        LoadU32(DR_T0, DR_CPU, queue);

    jit_ldxi_i(DR_T2, DR_CPU, fraction);

    if (stall)
    {
        jit_rsbi(DR_T1, DR_T0, (jit_word_t)run.knee);

        if (run.knee < (s32)k_i386_bus_queue)
        {
            jit_node_t* positive = jit_bgti(DR_T1, 0);
            jit_movi(DR_T1, 0);
            jit_patch(positive);
        }

        jit_muli(DR_T1, DR_T1, (jit_word_t)cost);
        jit_addr(DR_T2, DR_T2, DR_T1);
    }

    u32 add = run.floor * cost + run.add;

    if (add != 0)
        jit_addi(DR_T2, DR_T2, (jit_word_t)add);

    if (run.transfer && run.access && run.stall != k_dynarec_stall_never && m_cpu->m_bus.transfer_row != 0)
        EmitBusTransferRow(run);

    if (run.transfer)
    {
        jit_rshi(carry, DR_T2, 16);
        jit_andi(DR_T2, DR_T2, 0xFFFF);
    }

    jit_stxi_i(fraction, DR_CPU, DR_T2);

    if (fixed)
    {
        jit_movi(DR_T0, (jit_word_t)run.low);
        jit_stxi_i(queue, DR_CPU, DR_T0);
        return;
    }

    if (run.offset != 0)
        jit_addi(DR_T0, DR_T0, (jit_word_t)run.offset);

    if (run.offset < (s32)run.low)
    {
        jit_node_t* above = jit_bgei(DR_T0, (jit_word_t)run.low);
        jit_movi(DR_T0, (jit_word_t)run.low);
        jit_patch(above);
    }

    if ((s32)k_i386_bus_queue + run.offset > (s32)run.high)
    {
        jit_node_t* below = jit_blei(DR_T0, (jit_word_t)run.high);
        jit_movi(DR_T0, (jit_word_t)run.high);
        jit_patch(below);
    }

    jit_stxi_i(queue, DR_CPU, DR_T0);
}

void DynarecEmitter::EmitBusTransferRow(const BusRun& run)
{
    u32 base = m_cpu->m_bus_code_base;
    jit_node_t* waited = NULL;
    jit_node_t* same = NULL;

    if (run.stall == k_dynarec_stall_below)
    {
        LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_bus_queue));
        waited = jit_bgei(DR_T0, (jit_word_t)run.stall_below);
    }

    LoadU32(DR_T3, DR_CPU, Offset(&m_cpu->m_bus_row));
    jit_andi(DR_T3, DR_T3, (jit_word_t)(~k_i386_bus_row_stored));
    jit_ldxi(DR_T1, DR_CPU, Offset(&m_cpu->m_bus_page_class));

    if (run.static_target)
    {
        u32 physical = run.target + base;
        same = jit_beqi(DR_T3, (jit_word_t)(physical >> 10));
        jit_ldxi_uc(DR_T1, DR_T1, (jit_word_t)(physical >> 12));
    }
    else
    {
        LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_state.eip));
        jit_addi(DR_T0, DR_T0, (jit_word_t)base);
        Mask(DR_T0, 32);
        jit_rshi_u(DR_T0, DR_T0, 10);
        same = jit_beqr(DR_T0, DR_T3);
        jit_rshi_u(DR_T0, DR_T0, 2);
        jit_ldxr_uc(DR_T1, DR_T1, DR_T0);
    }

    jit_node_t* other = jit_bnei(DR_T1, GT_BUS_DRAM);
    jit_addi(DR_T2, DR_T2, (jit_word_t)m_cpu->m_bus.transfer_row);
    jit_patch(other);
    jit_patch(same);

    if (IsValidPointer(waited))
        jit_patch(waited);
}

// Aligned DRAM adds only near-row or row-change time, the rest calls DynarecBusAccess. Clobbers linear, t1, t2
void DynarecEmitter::EmitBusAccess(int host, int linear, int t1, int t2, u32 size, int access, jit_node* fallback,
    u32 first_mask)
{
    const I386::BusTiming& bus = m_cpu->m_bus;
    u32 ram_size = m_cpu->m_dynarec_page_count << 12;
    ColdPath& cold = *AddColdPath(DYNAREC_COLD_BUS, fallback);
    cold.host = host;
    cold.linear = linear;
    cold.t = t2;
    cold.value = first_mask;
    cold.flags = GetBusAccessFlags(size, access);
    cold.check = IsValidPointer(fallback) ? m_bus_next_check : NULL;

    // The 486's cache serves DRAM at no cost: only accesses outside it go to the helper. Without it, misaligned
    // accesses do too
    if (!bus.dram_free && size > 1)
    {
        jit_andi(t1, linear, (jit_word_t)(size - 1));
        jit_patch_at(jit_bnei(t1, 0), cold.entry);
    }

    jit_ldxi(t1, DR_CPU, Offset(&m_cpu->m_dynarec_ram));
    jit_subr(t1, host, t1);
    jit_patch_at(jit_bgei_u(t1, (jit_word_t)ram_size), cold.entry);

    if (!bus.dram_free)
        EmitBusDram(t1, linear, t2, size, access);

    cold.resume = jit_label();
}

// No instruction adds more than the margin, which EmitBlock keeps free before each
DynarecEmitter::ColdPath* DynarecEmitter::AddColdPath(u8 kind, jit_node* fallback)
{
    ColdPath& cold = m_cold[m_cold_count++];
    cold.kind = kind;
    cold.entry = jit_forward();
    InitPointer(cold.resume);
    cold.fallback = fallback;
    cold.host = -1;
    cold.linear = -1;
    cold.t = -1;
    cold.value = 0;
    cold.flags = 0;
    InitPointer(cold.check);
    InitPointer(cold.site);
    return &cold;
}

// After the block's fallbacks. Where conditional branches reach only a few KiB, or once the pool runs low, between
// instructions behind a jump
void DynarecEmitter::EmitColdPaths(bool skip)
{
    if (m_cold_count == 0)
        return;

    jit_node_t* over = skip ? jit_jmpi() : NULL;

    for (int i = 0; i < m_cold_count; i++)
        EmitColdPath(m_cold[i]);

    m_cold_count = 0;

    if (IsValidPointer(over))
        jit_patch(over);
}

void DynarecEmitter::EmitColdPath(const ColdPath& cold)
{
    jit_link(cold.entry);

    switch (cold.kind)
    {
        case DYNAREC_COLD_BUS:
            EmitBusAccessCall(cold.host, cold.linear, cold.t, cold.flags, cold.check, cold.fallback, cold.value);
            break;
        case DYNAREC_COLD_NO_PAGE:
            jit_stxi_i(Offset(&m_cpu->m_dynarec_slow_linear), DR_CPU, cold.linear);
            jit_movi(cold.host, 0);
            break;
        case DYNAREC_COLD_SLOW_STORE:
            jit_movi(DR_T2, (jit_word_t)GetSlowStore());
            jit_prepare();
            jit_pushargr(DR_CPU);
            jit_pushargr(DR_T1);
            jit_pushargi((jit_word_t)(uintptr_t)cold.site);
            jit_finishr(DR_T2);
            jit_retval(DR_T0);
            jit_patch_at(jit_beqi(DR_T0, 2), cold.fallback);
            jit_patch_at(jit_beqi(DR_T0, 0), cold.resume);
            EmitX87Pending(m_instructions[cold.value - 1].x87_after);
            EmitMaterialize((int)cold.value);
            m_leave_used = true;
            jit_patch_at(jit_jmpi(), m_leave);
            return;
        case DYNAREC_COLD_LEAVE:
            if (cold.flags == 0)
                EmitX87Pending(m_instructions[cold.value - 1].x87_after);

            EmitMaterialize((int)cold.value);
            m_leave_used = true;
            jit_patch_at(jit_jmpi(), m_leave);
            return;
        case DYNAREC_COLD_X87_ROTATE:
            jit_prepare();
            jit_pushargr(DR_CPU);
            jit_pushargi((jit_word_t)cold.flags);
            jit_pushargi(k_dynarec_x87_mode_mask);
            jit_finishi((jit_pointer_t)&I386::DynarecX87Rotate);
            jit_retval(DR_T0);
            jit_patch_at(jit_beqi(DR_T0, 0), cold.fallback);
            break;
        case DYNAREC_COLD_UNLINKED:
            jit_movi(JIT_R0, (jit_word_t)cold.value);
            jit_movi(JIT_R1, 0);
            jit_movi(JIT_R2, 0);
            jit_movi(DR_T3, (jit_word_t)(uintptr_t)m_cpu->m_dynarec_exit);
            jit_jmpr(DR_T3);
            return;
        case DYNAREC_COLD_LINK:
            jit_movi(JIT_R0, (jit_word_t)cold.value);
            jit_movi(DR_T4, (jit_word_t)(uintptr_t)m_cpu->m_dynarec_link);
            jit_jmpr(DR_T4);
            return;
        case DYNAREC_COLD_LINE:
        {
            intptr_t fraction = Offset(&m_cpu->m_bus_fraction);
            jit_movi(DR_T0, (jit_word_t)cold.value);
            jit_stxi_i(Offset(&m_cpu->m_bus_lines[cold.value & m_cpu->m_bus_line_mask]), DR_CPU, DR_T0);
            jit_ldxi_i(DR_T0, DR_CPU, fraction);
            jit_addi(DR_T0, DR_T0, (jit_word_t)m_cpu->m_bus.line_fill);
            jit_stxi_i(fraction, DR_CPU, DR_T0);
            break;
        }
        default:
        {
            intptr_t clock_total = Offset(&m_cpu->m_dynarec_clocks);
            LoadU32(cold.t, DR_CPU, clock_total);
            jit_addi(cold.t, cold.t, (jit_word_t)cold.value);
            jit_stxi_i(clock_total, DR_CPU, cold.t);
            break;
        }
    }

    jit_patch_at(jit_jmpi(), cold.resume);
}

// The time of an aligned DRAM access past its fold: near-row or row-change time. row holds the access's offset in RAM on
// entry, scratch and t2 are clobbered
void DynarecEmitter::EmitBusDram(int row, int scratch, int t2, u32 size, int access)
{
    const I386::BusTiming& bus = m_cpu->m_bus;
    intptr_t fraction = Offset(&m_cpu->m_bus_fraction);
    intptr_t row_member = Offset(&m_cpu->m_bus_row);
    bool read = access != DYNAREC_WRITE;
    bool write = access != DYNAREC_READ;
    u32 code = m_bus_code_row & k_i386_bus_code_row;
    u32 shift = m_bus_code_row >> 31;
    u32 near_add = (read ? bus.dram_near[0] : 0) + (write ? bus.dram_near[1] : 0);
    u32 far_add = (read ? bus.dram_far[0] >> shift : 0) + (write ? bus.dram_far[1] >> shift : 0);
    u32 change_add = read ? bus.dram_change[0] : bus.dram_change[1];
    int t1 = row;
    int linear = scratch;

    jit_rshi_u(t1, t1, 10);

    if (code != k_i386_bus_code_row && far_add != near_add)
    {
        jit_node_t* far_row = jit_bnei(t1, (jit_word_t)code);
        jit_ldxi_i(t2, DR_CPU, fraction);
        jit_subi(t2, t2, (jit_word_t)((s32)far_add - (s32)near_add));
        jit_stxi_i(fraction, DR_CPU, t2);
        jit_patch(far_row);
    }

    if (change_add != 0)
    {
        LoadU32(linear, DR_CPU, row_member);

        if (bus.store_load != 0 && !read)
            jit_andi(linear, linear, (jit_word_t)(~k_i386_bus_row_stored));

        jit_node_t* same = jit_beqr(linear, t1);
        jit_node_t* stored = NULL;

        // A load right after a 2-cycle store to this row saves store_load outside the code's row
        if (bus.store_load != 0 && read)
        {
            jit_ori(t2, t1, (jit_word_t)k_i386_bus_row_stored);
            jit_node_t* changed = jit_bner(linear, t2);

            if (code != k_i386_bus_code_row)
            {
                jit_node_t* near_row = jit_beqi(t1, (jit_word_t)code);
                jit_ldxi_i(t2, DR_CPU, fraction);
                jit_subi(t2, t2, (jit_word_t)bus.store_load);
                jit_stxi_i(fraction, DR_CPU, t2);
                jit_patch(near_row);
            }

            stored = jit_jmpi();
            jit_patch(changed);
        }

        jit_ldxi_i(t2, DR_CPU, fraction);
        jit_addi(t2, t2, (jit_word_t)change_add);
        jit_stxi_i(fraction, DR_CPU, t2);
        jit_patch(same);

        if (IsValidPointer(stored))
            jit_patch(stored);
    }

    if (write && bus.store_load != 0 && m_cpu->GetBusCycles(size) > 1)
        jit_ori(t1, t1, (jit_word_t)k_i386_bus_row_stored);

    jit_stxi_i(row_member, DR_CPU, t1);
}

// The access the run couldn't fold: DynarecBusAccess counts it as the interpreter does. While more of the block runs
// before its next check, an access that leaves the slice budget short of it falls back instead
void DynarecEmitter::EmitBusAccessCall(int host, int linear, int t2, uintptr_t flags, const I386::DynarecCheck* check,
    jit_node* fallback, u32 first_mask)
{
    jit_stxi(Offset(&m_cpu->m_dynarec_spill), DR_CPU, host);
    jit_movi(t2, m_i486 ? (jit_word_t)(uintptr_t)&I386::DynarecBusAccess<true> :
        (jit_word_t)(uintptr_t)&I386::DynarecBusAccess<false>);
    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargr(linear);
    jit_pushargi((jit_word_t)flags);
    jit_pushargi((jit_word_t)(uintptr_t)check);
    jit_pushargi((jit_word_t)first_mask);
    jit_finishr(t2);

    if (IsValidPointer(check))
        jit_retval(t2);

    jit_ldxi(host, DR_CPU, Offset(&m_cpu->m_dynarec_spill));

    if (IsValidPointer(check))
        jit_patch_at(jit_bnei(t2, 0), fallback);
}

// DynarecBusAccess's flags for an access of the instruction being emitted
uintptr_t DynarecEmitter::GetBusAccessFlags(u32 size, int access) const
{
    u32 code = m_bus_code_row & k_i386_bus_code_row;
    u32 shift = m_bus_code_row >> 31;

    return size | (access == DYNAREC_WRITE ? 0x08 : 0) | (access == DYNAREC_READ_WRITE ? 0x10 : 0) |
        (code != k_i386_bus_code_row ? 0x20 | ((uintptr_t)code << 8) : 0) | (shift != 0 ? 0x40 : 0);
}

// Checks run before anything is written. A native instruction whose checks fail runs in the interpreter
// instead, from its start: those fallbacks and the helpers are where the slice budget is checked again
void DynarecEmitter::EmitBlock()
{
    int last = m_count - 1;

    ComputeBusBounds();

    // Checks bound the 486's run time extras and the run's pending bus time by their maximum
    const I386::DynarecCheck* next = AddCheck(last);

    for (int i = last; i >= 0; i--)
    {
        Instruction& instruction = m_instructions[i];
        instruction.next_check = i == last ? NULL : next;

        if (instruction.kind != DYNAREC_NATIVE && i != last)
            next = AddCheck(i);
    }

    m_block->fit = next;
    m_block->fit_clocks = next->clocks;
    m_block->link[0].code = NULL;
    m_block->link[0].block = 0xFFFFFFFFU;
    m_block->link[1].code = NULL;
    m_block->link[1].block = 0xFFFFFFFFU;

    // Blocks run in the frame of the entry function, with the CPU in V0
    jit_prolog();
    jit_tramp(k_dynarec_frame);
    jit_movi(DR_T0, (jit_word_t)(u32)(m_block - m_cpu->m_dynarec_blocks));
    jit_stxi_i(Offset(&m_cpu->m_dynarec_current), DR_CPU, DR_T0);
    m_block_start = jit_label();
#if defined(__aarch64__) && !defined(GT_BIG_ENDIAN) && __WORDSIZE == 64
    if (m_block->live_count > 1)
        jit_movi(JIT_V(5), (jit_word_t)(uintptr_t)m_instructions[m_count - 1].host);
#endif
    m_leave = jit_forward();
    m_leave_used = false;
    m_cold_count = 0;

    // The AGI clock of the first instruction against the one before the block, counted past its last fallback
    int first_base = m_i486 && !m_i586 && m_instructions[0].kind == DYNAREC_NATIVE ?
        I386::Get486Base(m_instructions[0].context) : -1;
    m_first_mask = m_i586 && m_instructions[0].kind == DYNAREC_NATIVE ? m_cpu->Get586Address(m_instructions[0].context) :
        first_base >= 0 ? 1U << first_base : 0;
    m_bus_line_check = m_timed && m_cpu->m_bus_code_cost == 0 && m_cpu->m_bus.line_fill != 0;
    m_bus_line_next = 0;

    for (int i = 0; i < m_count; i++)
    {
        Instruction& instruction = m_instructions[i];
        const I386::InstructionContext& context = instruction.context;
        m_x87_synchronized &= context.two_byte || context.opcode < 0xD8 || context.opcode > 0xDF;
        m_bus_code_row = instruction.bus_code_row;
        m_bus_next_check = instruction.next_check;
        SetBusLines(instruction.context);

        if (NeedsX87State(instruction))
        {
            EmitX87Pending(m_x87_pending);
            ResetX87Pending();
        }

        instruction.x87_before = m_x87_pending;
        instruction.x87_after = m_x87_pending;

        if (k_dynarec_near_fallbacks || m_cold_count > k_dynarec_cold_paths - k_dynarec_cold_margin)
            EmitColdPaths(true);

        if (instruction.guard_count != 0)
        {
            EmitGuard(instruction);

            if (k_dynarec_near_fallbacks)
            {
                jit_node_t* pass = jit_jmpi();
                EmitGuardFail(instruction, i);
                jit_patch(pass);
            }
        }

        UpdateX87State(instruction);

        if (instruction.kind == DYNAREC_NATIVE)
        {
            // The instruction after one that can start a shadow counts it down once it completes, unless it starts
            // one itself. A fallback has counted it already
            bool shadow = i > 0 && m_instructions[i - 1].shadow && !instruction.shadow;

            if (shadow && instruction.ends_block)
                EmitShadowEnd();

            if (instruction.memory)
            {
                instruction.fallback = jit_forward();
                instruction.resume = jit_forward();
            }
            else if (i == 0)
                Emit486FirstAGI(DR_T0);

            m_exit_written = m_i486 ? instruction.written : -1;
            m_exit_pair = instruction.pair_after;
            m_exit_weight = instruction.weight_after;
            m_slow_ok = !shadow;
            m_slow_index = i;
            EmitNative(instruction, i);
            instruction.x87_after = m_x87_pending;
            m_slow_ok = false;

            // A fallback counts it in the interpreter and goes on after
            if (shadow && !instruction.ends_block)
                EmitShadowEnd();

            m_exit_written = -1;

            if (!instruction.ends_block)
                EmitBusLines();

            m_bus_line_count = 0;

            if (instruction.memory && k_dynarec_near_fallbacks)
            {
                if (!instruction.ends_block)
                    jit_patch_at(jit_jmpi(), instruction.resume);

                EmitFallback(instruction, i, last);
            }

            if (instruction.memory)
                jit_link(instruction.resume);
        }
        else
        {
            m_bus_line_count = 0;

            if (m_i486 && i > 0)
                Store486Written(m_instructions[i - 1].written);

            if (m_i586 && i > 0)
                Store586Pair(instruction.pair_before);

            m_exit_weight = instruction.weight_before;
            StoreEIP(instruction.context.start_eip);
            CallStep(instruction.next_check, 0, instruction.before, m_timed ? AddBusRun(instruction.bus_before) : NULL, NULL,
                instruction.weight_before, instruction);

            if (instruction.kind == DYNAREC_HELPER_LAST)
                Exit(i + 1, instruction.before, k_dynarec_exit_end);
            else
            {
                jit_node_t* next = jit_beqi(JIT_R0, 0);
                Exit(i + 1, instruction.before, 0);
                jit_patch(next);
            }
        }
    }

    const Instruction& end = m_instructions[last];

    // With a shadow pending the dispatcher takes the next block, links don't count shadows down
    if (!end.ends_block)
    {
        EmitX87Pending(m_x87_pending);
        StoreEIP(end.context.next_eip);
        m_exit_written = m_i486 && end.kind == DYNAREC_NATIVE ? end.written : -1;
        m_exit_pair = end.pair_after;
        m_exit_weight = end.weight_after;

        if (end.shadow || (m_i586 && (end.pair_after & (k_i586_open | k_i586_fmul)) != 0))
            Exit(m_count, end.before + end.clocks, k_dynarec_exit_end,
                m_timed && end.kind == DYNAREC_NATIVE ? &end.bus_after : NULL);
        else
            ExitLinked(m_count, end.before + end.clocks, k_dynarec_exit_end, 0,
                m_timed && end.kind == DYNAREC_NATIVE ? &end.bus_after : NULL);

        m_exit_written = -1;
    }

    for (int i = 0; i < m_count; i++)
    {
        Instruction& instruction = m_instructions[i];

        if (IsValidPointer(instruction.fallback) && !k_dynarec_near_fallbacks)
            EmitFallback(instruction, i, last);

        if (IsValidPointer(instruction.guard) && !k_dynarec_near_fallbacks)
            EmitGuardFail(instruction, i);
    }

    EmitColdPaths(false);

    // Instructions after which the block can't go on leave here, with what their C entry counted
    if (m_leave_used)
    {
        jit_link(m_leave);
        jit_movi(JIT_R0, (jit_word_t)k_dynarec_exit_end);
        LoadU32(JIT_R1, DR_CPU, Offset(&m_cpu->m_dynarec_leave_steps));
        LoadU32(JIT_R2, DR_CPU, Offset(&m_cpu->m_dynarec_leave_clocks));
        jit_movi(DR_T3, (jit_word_t)(uintptr_t)m_cpu->m_dynarec_exit);
        jit_jmpr(DR_T3);
    }
}

// The shadow had one step left, which this instruction took
void DynarecEmitter::EmitShadowEnd()
{
    StoreShadow(0, I386_SHADOW_NONE);
}

void DynarecEmitter::StoreShadow(int steps, int shadow)
{
    I386_State& state = m_cpu->m_state;

    jit_movi(DR_T0, steps);
    jit_stxi_c(Offset(&state.interrupt_shadow_steps), DR_CPU, DR_T0);
    jit_movi(DR_T0, shadow);

    if (sizeof(state.interrupt_shadow) == 4)
        jit_stxi_i(Offset(&state.interrupt_shadow), DR_CPU, DR_T0);
    else
        jit_stxi_c(Offset(&state.interrupt_shadow), DR_CPU, DR_T0);
}

// The interpreter runs the instruction from its start when one of its checks fails, then the block goes on after it
// or leaves, always when its flags are in a record
// Timed: the step applies the run so far, then reverts it if the block goes on, as later exits count it all
void DynarecEmitter::EmitFallback(Instruction& instruction, int index, int last)
{
    jit_link(instruction.fallback);
    EmitX87Pending(instruction.x87_before);
    EmitMaterialize(index);
    StoreEIP(instruction.context.start_eip);

    if (m_i486 && index > 0)
        Store486Written(m_instructions[index - 1].written);

    if (m_i586 && index > 0)
        Store586Pair(instruction.pair_before);

    m_exit_weight = instruction.weight_after;
    bool resume = !instruction.ends_block && !instruction.leave_on_fallback && instruction.deferred == 0;
    const I386::DynarecBusRun* settle = GetSettleRun(instruction);
    const I386::DynarecBusRun* revert = resume ? GetAfterRun(instruction) : NULL;
    CallStep(instruction.next_check, instruction.clocks, instruction.before, settle, revert,
        instruction.weight_before | 0x80000000U, instruction);

    if (instruction.ends_block)
    {
        Exit(index + 1, instruction.before + instruction.clocks, k_dynarec_exit_end);
        return;
    }

    if (resume)
    {
        jit_node_t* stop = jit_bnei(JIT_R0, 0);
        jit_patch_at(jit_jmpi(), instruction.resume);
        jit_patch(stop);
    }

    Exit(index + 1, instruction.before + instruction.clocks, index == last ? k_dynarec_exit_end : 0);
}

// The run before the instruction, which its fallback and its slow store apply to find the time of its access
const I386::DynarecBusRun* DynarecEmitter::GetSettleRun(Instruction& instruction)
{
    if (m_timed && !IsValidPointer(instruction.settle))
        instruction.settle = AddBusRun(instruction.bus_before);

    return instruction.settle;
}

// What the instruction's slow store and its reopen pass to C, where the block may leave after it
I386::DynarecSite* DynarecEmitter::GetSite(Instruction& instruction)
{
    if (IsValidPointer(instruction.site))
        return instruction.site;

    I386::DynarecSite& site = m_cpu->m_dynarec_sites[m_cpu->m_dynarec_sites_used++];
    site.check = instruction.next_check;
    site.run = GetAfterRun(instruction);
    site.settle = GetSettleRun(instruction);
    site.access = 0;
    site.first_mask = 0;
    site.before = instruction.before;
    site.eip = instruction.context.next_eip;
    site.steps = (u32)(&instruction - m_instructions) + 1;
    site.clocks = instruction.before + instruction.clocks;
    site.line_first = m_bus_line_first;
    site.line_count = m_timed ? m_bus_line_count : 0;
    site.line_fill = m_cpu->m_bus.line_fill;
    site.written = m_exit_written;
    site.pair = m_exit_pair;
    site.weight = instruction.weight_before;
    site.weight_after = m_exit_weight;
    instruction.site = &site;
    return &site;
}

const I386::DynarecBusRun* DynarecEmitter::GetAfterRun(Instruction& instruction)
{
    if (m_timed && !IsValidPointer(instruction.after))
        instruction.after = AddBusRun(instruction.bus_after);

    return instruction.after;
}

// Leaves for the dispatcher through the exit of the entry function, with the steps and clocks of the block up to here
void DynarecEmitter::Exit(int steps, u32 clocks, u32 flags, const BusRun* run)
{
    if (m_exit_written >= 0)
        Store486Written(m_exit_written);

    if (m_i586 && m_exit_written >= 0)
        Store586Pair(m_exit_pair);

    if (IsValidPointer(run))
    {
        EmitBusLines();
        EmitBusRun(*run, DR_T3);
    }

    jit_movi(JIT_R2, (jit_word_t)clocks);

    if (IsValidPointer(run) && run->transfer)
        jit_addr(JIT_R2, JIT_R2, DR_T3);

    Emit586Fold(JIT_R2, JIT_R0, JIT_R1);
    jit_movi(JIT_R0, (jit_word_t)flags);
    jit_movi(JIT_R1, (jit_word_t)steps);
    jit_movi(DR_T3, (jit_word_t)(uintptr_t)m_cpu->m_dynarec_exit);
    jit_jmpr(DR_T3);
}

void DynarecEmitter::EmitExitTotals(int steps, u32 clocks, const BusRun* run)
{
    intptr_t step_total = Offset(&m_cpu->m_dynarec_steps);
    intptr_t clock_total = Offset(&m_cpu->m_dynarec_clocks);

    if (m_exit_written >= 0)
        Store486Written(m_exit_written);

    if (m_i586 && m_exit_written >= 0)
        Store586Pair(m_exit_pair);

    if (IsValidPointer(run))
    {
        EmitBusLines();
        EmitBusRun(*run, DR_T3);
    }

    LoadU32(DR_T0, DR_CPU, step_total);
    jit_addi(DR_T0, DR_T0, (jit_word_t)steps);
    jit_stxi_i(step_total, DR_CPU, DR_T0);
    LoadU32(DR_T1, DR_CPU, clock_total);
    jit_addi(DR_T1, DR_T1, (jit_word_t)clocks);

    if (IsValidPointer(run) && run->transfer)
        jit_addr(DR_T1, DR_T1, DR_T3);
    else if (m_timed)
    {
        intptr_t fraction = Offset(&m_cpu->m_bus_fraction);
        jit_ldxi_i(DR_T3, DR_CPU, fraction);
        jit_rshi(DR_T4, DR_T3, 16);
        jit_andi(DR_T3, DR_T3, 0xFFFF);
        jit_stxi_i(fraction, DR_CPU, DR_T3);
        jit_addr(DR_T1, DR_T1, DR_T4);
    }

    Emit586Fold(DR_T1, DR_T2, DR_T3);
    jit_stxi_i(clock_total, DR_CPU, DR_T1);
}

// A static exit to the block at the EIP just stored. Once the dispatcher links the slot, the exit goes straight into
// that block while the slot's epoch is current and the slice budget covers the block's compiled bound
void DynarecEmitter::ExitLinked(int steps, u32 clocks, u32 flags, int slot, const BusRun* run)
{
    u32 exit_flags = flags | k_dynarec_exit_link | (slot != 0 ? k_dynarec_exit_slot : 0);

    EmitExitTotals(steps, clocks, run);

    ColdPath& link = *AddColdPath(DYNAREC_COLD_LINK, NULL);
    link.value = exit_flags;

    jit_movi(DR_T3, (jit_word_t)(uintptr_t)&m_block->link[slot]);
    jit_ldxi(DR_T4, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, code));
    jit_patch_at(jit_beqi(DR_T4, 0), link.entry);
    LoadU32(DR_T2, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, epoch));
    LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_dynarec_epoch));
    jit_patch_at(jit_bner(DR_T2, DR_T0), link.entry);
    LoadU32(DR_T2, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, fit));
    jit_addr(DR_T2, DR_T2, DR_T1);
    LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_dynarec_remaining));
    jit_patch_at(jit_bger_u(DR_T2, DR_T0), link.entry);
    jit_jmpr(DR_T4);
}

void DynarecEmitter::ExitLearned(int steps, u32 clocks, u32 flags, const BusRun* run)
{
    if (m_cpu->m_prefetch_size != 0)
    {
        LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_state.eip));
        jit_stxi_i(Offset(&m_cpu->m_prefetch_origin), DR_CPU, DR_T0);
    }

    if (!m_i486)
    {
        Exit(steps, clocks, flags, run);
        return;
    }

    u32 exit_flags = flags | k_dynarec_exit_link | k_dynarec_exit_learned;

    EmitExitTotals(steps, clocks, run);

#if !defined(GT_DISABLE_DISASSEMBLER)
    if ((flags & k_dynarec_exit_return) != 0)
    {
        jit_movi(DR_T3, (jit_word_t)(uintptr_t)&I386::DynarecReturn);
        jit_prepare();
        jit_pushargr(DR_CPU);
        jit_finishr(DR_T3);
        LoadU32(DR_T1, DR_CPU, Offset(&m_cpu->m_dynarec_clocks));
        exit_flags &= ~k_dynarec_exit_return;
    }
#endif

    ColdPath& unlinked = *AddColdPath(DYNAREC_COLD_UNLINKED, NULL);
    unlinked.value = exit_flags;

    if (m_timed)
    {
        ColdPath& fetched = *AddColdPath(DYNAREC_COLD_UNLINKED, NULL);
        fetched.value = exit_flags & ~(k_dynarec_exit_link | k_dynarec_exit_learned);
        LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_bus_code_cost));
        jit_patch_at(jit_bnei(DR_T0, 0), fetched.entry);
    }

    jit_movi(DR_T3, (jit_word_t)(uintptr_t)&m_block->link[2]);
    jit_ldxi(DR_T4, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, code));
    jit_patch_at(jit_beqi(DR_T4, 0), unlinked.entry);
    LoadU32(DR_T2, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, eip));
    LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_state.eip));
    jit_patch_at(jit_bner(DR_T2, DR_T0), unlinked.entry);
    LoadU32(DR_T2, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, epoch));
    LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_dynarec_epoch));
    jit_patch_at(jit_bner(DR_T2, DR_T0), unlinked.entry);
    LoadU32(DR_T2, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, fit));
    jit_addr(DR_T2, DR_T2, DR_T1);
    LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_dynarec_remaining));
    jit_patch_at(jit_bger_u(DR_T2, DR_T0), unlinked.entry);
    jit_jmpr(DR_T4);
}

// A jump to its own block start loops while the budget fits, writes to its code leave through a helper first. The loop
// just brought its code lines in, and a static jump leaves a known queue level, so its run to the first check is exact
void DynarecEmitter::ExitTo(u32 target, int steps, u32 clocks, int slot, const BusRun* run)
{
    if (target != m_block->eip)
    {
        ExitLinked(steps, clocks, k_dynarec_exit_end, slot, run);
        return;
    }

    intptr_t step_total = Offset(&m_cpu->m_dynarec_steps);
    intptr_t clock_total = Offset(&m_cpu->m_dynarec_clocks);

    if (m_exit_written >= 0)
        Store486Written(m_exit_written);

    if (m_i586 && m_exit_written >= 0)
        Store586Pair(m_exit_pair);

    if (IsValidPointer(run))
    {
        EmitBusLines();
        EmitBusRun(*run, DR_T3);
    }

    LoadU32(DR_T0, DR_CPU, step_total);
    jit_addi(DR_T0, DR_T0, (jit_word_t)steps);
    jit_stxi_i(step_total, DR_CPU, DR_T0);
    LoadU32(DR_T0, DR_CPU, clock_total);
    jit_addi(DR_T0, DR_T0, (jit_word_t)clocks);

    if (IsValidPointer(run) && run->transfer)
        jit_addr(DR_T0, DR_T0, DR_T3);

    const I386::DynarecCheck* fit = m_block->fit;
    u32 level = IsValidPointer(run) && run->low == run->high ? run->low : 0;
    s32 stall = fit->knee - (s32)level;
    u64 bus = (u64)(stall > 0 ? stall : 0) * fit->cost + fit->add;
    u32 loop = MIN(fit->exec + (u32)((bus + 0xFFFF) >> 16), m_block->fit_clocks);

    Emit586Fold(DR_T0, DR_T1, DR_T2);
    jit_stxi_i(clock_total, DR_CPU, DR_T0);
    jit_addi(DR_T0, DR_T0, (jit_word_t)loop);

    if (m_timed && !(IsValidPointer(run) && run->transfer))
    {
        jit_ldxi_i(DR_T1, DR_CPU, Offset(&m_cpu->m_bus_fraction));
        jit_rshi(DR_T1, DR_T1, 16);
        jit_addr(DR_T0, DR_T0, DR_T1);
    }

    LoadU32(DR_T1, DR_CPU, Offset(&m_cpu->m_dynarec_remaining));
    jit_node_t* full = jit_bger_u(DR_T0, DR_T1);
    jit_patch_at(jit_jmpi(), m_block_start);
    jit_patch(full);

    if (m_timed)
    {
        jit_movi(DR_T3, (jit_word_t)(uintptr_t)&I386::DynarecFits);
        jit_prepare();
        jit_pushargr(DR_CPU);
        jit_pushargi((jit_word_t)(uintptr_t)m_block);
        jit_finishr(DR_T3);
        jit_retval(JIT_R0);
        jit_node_t* short_budget = jit_beqi(JIT_R0, 0);
        jit_patch_at(jit_jmpi(), m_block_start);
        jit_patch(short_budget);
    }

    u32 weight = m_exit_weight;
    m_exit_weight = 0;
    Exit(0, 0, k_dynarec_exit_end | k_dynarec_exit_link | (slot != 0 ? k_dynarec_exit_slot : 0));
    m_exit_weight = weight;
}

// Takes the exit flags in R0 and the link slot in T3, with the steps and clocks already counted, when the slot isn't
// linked for this epoch or the slice budget doesn't cover the linked block's compiled bound: then the run from the
// current queue level and the lines it misses decide
void DynarecEmitter::EmitLink(jit_node* exit)
{
    jit_live(JIT_R0);
    jit_live(DR_T3);

    jit_ldxi(DR_T4, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, code));
    jit_node_t* unlinked = jit_beqi(DR_T4, 0);
    LoadU32(JIT_R1, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, epoch));
    LoadU32(JIT_R2, DR_CPU, Offset(&m_cpu->m_dynarec_epoch));
    jit_node_t* stale = jit_bner(JIT_R1, JIT_R2);
    LoadU32(DR_T4, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, block));
    jit_muli(JIT_R2, DR_T4, (jit_word_t)sizeof(I386::DynarecBlock));
    jit_movi(JIT_R1, (jit_word_t)(uintptr_t)m_cpu->m_dynarec_blocks);
    jit_addr(JIT_R2, JIT_R2, JIT_R1);
    jit_stxi(Offset(&m_cpu->m_dynarec_spill), DR_CPU, JIT_R0);
    jit_movi(DR_T4, (jit_word_t)(uintptr_t)&I386::DynarecFits);
    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargr(JIT_R2);
    jit_finishr(DR_T4);
    jit_retval(JIT_R1);
    jit_ldxi(JIT_R0, DR_CPU, Offset(&m_cpu->m_dynarec_spill));
    jit_node_t* short_budget = jit_beqi(JIT_R1, 0);
    jit_ldxi(JIT_R2, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, code));
    jit_jmpr(JIT_R2);

    jit_patch(unlinked);
    jit_patch(stale);
    jit_patch(short_budget);
    jit_movi(JIT_R1, 0);
    jit_movi(JIT_R2, 0);
    jit_patch_at(jit_jmpi(), exit);
}

void DynarecEmitter::EmitPageLink(jit_node* exit)
{
    jit_live(DR_T3);

    LoadU32(DR_T4, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, block));
    jit_muli(JIT_R2, DR_T4, (jit_word_t)sizeof(I386::DynarecBlock));
    jit_movi(JIT_R1, (jit_word_t)(uintptr_t)m_cpu->m_dynarec_blocks);
    jit_addr(JIT_R2, JIT_R2, JIT_R1);
    LoadU32(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_generation));
    LoadU32(JIT_R0, DR_CPU, Offset(&m_cpu->m_memory_generation));
    jit_node_t* remapped = jit_bner(JIT_R1, JIT_R0);
    LoadU32(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_cs_base));
    LoadU32(JIT_R0, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_CS].base));
    jit_node_t* moved = jit_bner(JIT_R1, JIT_R0);

    // With paging the target's page must still be in the TLB, with the host page the privilege level may read. Two
    // physical pages can share a host page
    jit_ldxi(DR_T4, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_tlb));
    jit_node_t* unpaged = jit_beqi(DR_T4, 0);
    LoadU32(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_linear));
    LoadU32(JIT_R0, DR_T4, (jit_word_t)offsetof(I386::TLBEntry, linear_page));
    jit_node_t* replaced = jit_bner(JIT_R1, JIT_R0);
    jit_ldxi(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_host));
    jit_ldxi(JIT_R0, DR_T4, (jit_word_t)offsetof(I386::TLBEntry, read_page));
    jit_node_t* unreadable = jit_bner(JIT_R1, JIT_R0);
    LoadU32(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_physical));
    LoadU32(JIT_R0, DR_T4, (jit_word_t)offsetof(I386::TLBEntry, physical_page));
    jit_node_t* aliased = jit_bner(JIT_R1, JIT_R0);
    jit_patch(unpaged);

    jit_ldxi(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_window));
    jit_stxi(Offset(&m_cpu->m_code_window), DR_CPU, JIT_R1);
    LoadU32(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_window_eip));
    jit_stxi_i(Offset(&m_cpu->m_code_window_eip), DR_CPU, JIT_R1);
    LoadU32(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_window_size));
    jit_stxi_i(Offset(&m_cpu->m_code_window_size), DR_CPU, JIT_R1);
    LoadU32(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_bus_base));
    jit_stxi_i(Offset(&m_cpu->m_bus_code_base), DR_CPU, JIT_R1);
    LoadU32(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_bus_cost));
    jit_stxi_i(Offset(&m_cpu->m_bus_code_cost), DR_CPU, JIT_R1);
    LoadU32(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_bus_rate));
    jit_stxi_i(Offset(&m_cpu->m_bus_code_rate), DR_CPU, JIT_R1);
    jit_ldxi_uc(JIT_R1, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, page_bus_dram));
    jit_stxi_c(Offset(&m_cpu->m_bus_code_dram), DR_CPU, JIT_R1);
    jit_ldxi(JIT_R2, JIT_R2, (jit_word_t)offsetof(I386::DynarecBlock, code));
    jit_jmpr(JIT_R2);

    jit_patch(remapped);
    jit_patch(moved);
    jit_patch(replaced);
    jit_patch(unreadable);
    jit_patch(aliased);
    LoadU32(JIT_R0, DR_T3, (jit_word_t)offsetof(I386::DynarecLink, flags));
    jit_movi(JIT_R1, 0);
    jit_movi(JIT_R2, 0);
    jit_patch_at(jit_jmpi(), exit);
}

void DynarecEmitter::StoreEIP(u32 eip)
{
    jit_movi(DR_T0, (jit_word_t)eip);
    jit_stxi_i(Offset(&m_cpu->m_state.eip), DR_CPU, DR_T0);
}

// A taken transfer fills the prefetch queue at its target
void DynarecEmitter::StoreTarget(u32 target)
{
    StoreEIP(target);

    if (m_cpu->m_prefetch_size != 0)
        jit_stxi_i(Offset(&m_cpu->m_prefetch_origin), DR_CPU, DR_T0);
}

uintptr_t DynarecEmitter::GetStep() const
{
    if (m_cpu->m_prefetch_size != 0)
        return m_cpu->m_i486_timing ? (uintptr_t)&I386::DynarecStep<true, true> :
            (uintptr_t)&I386::DynarecStep<false, true>;

    return m_cpu->m_i486_timing ? (uintptr_t)&I386::DynarecStep<true, false> :
        (uintptr_t)&I386::DynarecStep<false, false>;
}

uintptr_t DynarecEmitter::GetSlowStore() const
{
    if (m_cpu->m_prefetch_size != 0)
        return m_i486 ? (uintptr_t)&I386::DynarecSlowStore<true, true> :
            (uintptr_t)&I386::DynarecSlowStore<false, true>;

    return m_i486 ? (uintptr_t)&I386::DynarecSlowStore<true, false> :
        (uintptr_t)&I386::DynarecSlowStore<false, false>;
}

uintptr_t DynarecEmitter::GetX87SlowStore() const
{
    if (m_cpu->m_prefetch_size != 0)
        return m_i486 ? (uintptr_t)&I386::DynarecX87SlowStore<true, true> :
            (uintptr_t)&I386::DynarecX87SlowStore<false, true>;

    return m_i486 ? (uintptr_t)&I386::DynarecX87SlowStore<true, false> :
        (uintptr_t)&I386::DynarecX87SlowStore<false, false>;
}

// Helpers are reached through a register, so the code runs from any executable view
void DynarecEmitter::CallStep(const I386::DynarecCheck* check, u32 native_clocks, u32 before,
    const I386::DynarecBusRun* settle, const I386::DynarecBusRun* revert, u32 memory, const Instruction& instruction,
    bool unknown)
{
    jit_movi(DR_T3, (jit_word_t)GetStep());
    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargi((jit_word_t)(uintptr_t)check);
    jit_pushargi((jit_word_t)native_clocks);
    jit_pushargi((jit_word_t)before);
    jit_pushargi((jit_word_t)(uintptr_t)settle);
    jit_pushargi((jit_word_t)(uintptr_t)revert);
    jit_pushargi((jit_word_t)memory);
    jit_pushargi((jit_word_t)(m_i586 && !unknown ? instruction.static_pairing : k_i586_unknown));
    jit_pushargi((jit_word_t)(m_i586 && !unknown ? instruction.static_packed : 0));
    jit_finishr(DR_T3);
    jit_retval(JIT_R0);
}

// From the pool CompileDynarecBlock reserved, NULL for an empty run
const I386::DynarecBusRun* DynarecEmitter::AddBusRun(const BusRun& run)
{
    if (run.knee <= 0 && run.floor == 0 && run.offset == 0 && run.low == 0 && run.high == k_i386_bus_queue && run.add == 0)
        return NULL;

    u32 cost = m_cpu->m_bus_code_cost;
    I386::DynarecBusRun& entry = m_cpu->m_dynarec_bus_runs[m_cpu->m_dynarec_bus_runs_used++];
    entry.knee = run.knee;
    entry.cost = cost;
    entry.offset = run.offset;
    entry.low = run.low;
    entry.high = run.high;
    entry.add = run.floor * cost + run.add;
    return &entry;
}

intptr_t DynarecEmitter::Offset(const void* member) const
{
    return (intptr_t)((const u8*)member - (const u8*)m_cpu);
}

void DynarecEmitter::LoadU32(int r, int base, intptr_t offset)
{
#if __WORDSIZE == 64
    jit_ldxi_ui(r, base, offset);
#else
    jit_ldxi_i(r, base, offset);
#endif
}

void DynarecEmitter::Mask(int r, int width)
{
    if (width == 8)
        jit_andi(r, r, 0xFF);
    else if (width == 16)
        jit_andi(r, r, 0xFFFF);
#if __WORDSIZE == 64
    else
        jit_extr_ui(r, r);
#endif
}

intptr_t DynarecEmitter::RegisterOffset(int index, int width) const
{
    I386_State& state = m_cpu->m_state;

    if (width == 32)
        return Offset(&state.registers[index].value);

    if (width == 16)
        return Offset(&state.registers[index].low);

    return index < 4 ? Offset(&state.registers[index].byte0) : Offset(&state.registers[index & 3].byte1);
}

void DynarecEmitter::LoadRegister(int r, int index, int width)
{
    intptr_t offset = RegisterOffset(index, width);

    if (width == 32)
        LoadU32(r, DR_CPU, offset);
    else if (width == 16)
        jit_ldxi_us(r, DR_CPU, offset);
    else
        jit_ldxi_uc(r, DR_CPU, offset);
}

void DynarecEmitter::StoreRegister(int index, int width, int r)
{
    intptr_t offset = RegisterOffset(index, width);

    if (width == 32)
        jit_stxi_i(offset, DR_CPU, r);
    else if (width == 16)
        jit_stxi_s(offset, DR_CPU, r);
    else if (k_dynarec_merge_bytes)
    {
        bool high = index >= 4;
        offset = RegisterOffset(index & 3, 32);
        LoadU32(DR_X0, DR_CPU, offset);
        jit_andi(DR_X0, DR_X0, high ? ~0xFF00 : ~0xFF);
        jit_extr_uc(DR_X1, r);

        if (high)
            jit_lshi(DR_X1, DR_X1, 8);

        jit_orr(DR_X0, DR_X0, DR_X1);
        jit_stxi_i(offset, DR_CPU, DR_X0);
    }
    else
        jit_stxi_c(offset, DR_CPU, r);
}

// Guest memory is little-endian on every host. Stores write the low bits of r, and scratch holds the swapped value
// on big-endian hosts
void DynarecEmitter::LoadHost(int r, int host, int width)
{
    if (width == 8)
    {
        jit_ldr_uc(r, host);
        return;
    }

#if defined(GT_DYNAREC_UNALIGNED)
    jit_unldr_u(r, host, width / 8);
#else
    if (width == 16)
        jit_ldr_us(r, host);
    else
#if __WORDSIZE == 64
        jit_ldr_ui(r, host);
#else
        jit_ldr_i(r, host);
#endif
#endif

#if defined(GT_BIG_ENDIAN)
    if (width == 16)
        jit_bswapr_us(r, r);
    else
        jit_bswapr_ui(r, r);
#endif
}

void DynarecEmitter::StoreHost(int host, int r, int width, int scratch)
{
    if (width == 8)
    {
        jit_str_c(host, r);
        return;
    }

    int value = r;

#if defined(GT_BIG_ENDIAN)
    if (width == 16)
        jit_bswapr_us(scratch, r);
    else
        jit_bswapr_ui(scratch, r);

    value = scratch;
#else
    UNUSED(scratch);
#endif

#if defined(GT_DYNAREC_UNALIGNED)
    jit_unstr(host, value, width / 8);
#else
    if (width == 16)
        jit_str_s(host, value);
    else
        jit_str_i(host, value);
#endif
}

// Effective offset from ModR/M, SIB and displacement, as CalculateEffectiveOffset computes it
u8 DynarecEmitter::EmitEffectiveOffset(int r, int t, const Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    u8 mod = c.modrm >> 6;
    u8 rm = c.modrm & 7;
    bool stack = false;
    bool initialized = false;

    if (c.address_size == 2)
    {
        static const s8 k_base[8] = { I386_REG_EBX, I386_REG_EBX, I386_REG_EBP, I386_REG_EBP, -1, -1, I386_REG_EBP,
            I386_REG_EBX };
        static const s8 k_index[8] = { I386_REG_ESI, I386_REG_EDI, I386_REG_ESI, I386_REG_EDI, I386_REG_ESI,
            I386_REG_EDI, -1, -1 };

        int base = rm == 6 && mod == 0 ? -1 : k_base[rm];
        int index = k_index[rm];

        if (base >= 0)
        {
            LoadRegister(r, base, 16);
            initialized = true;
            stack = base == I386_REG_EBP;
        }

        if (index >= 0)
        {
            LoadRegister(initialized ? t : r, index, 16);

            if (initialized)
                jit_addr(r, r, t);

            initialized = true;
        }
    }
    else
    {
        if (rm == 4)
        {
            u8 base = c.sib & 7;
            u8 index = (c.sib >> 3) & 7;
            u8 scale = c.sib >> 6;
            bool has_base = mod != 0 || base != 5;

            stack = has_base && (base == I386_REG_EBP || base == I386_REG_ESP);

            if (has_base)
            {
                LoadRegister(r, base, 32);
                initialized = true;

                // Without an index register a non-zero scale applies to the base
                if (index == 4 && scale != 0)
                    jit_lshi(r, r, scale);
            }

            if (index != 4)
            {
                int index_register = initialized ? t : r;
                LoadRegister(index_register, index, 32);

                if (scale != 0)
                    jit_lshi(index_register, index_register, scale);

                if (initialized)
                    jit_addr(r, r, t);

                initialized = true;
            }
        }
        else if (mod != 0 || rm != 5)
        {
            LoadRegister(r, rm, 32);
            initialized = true;
            stack = rm == I386_REG_EBP;
        }
    }

    // A live displacement is read from the code bytes, one byte sign-extended
    if ((instruction.live_operands & k_live_displacement) != 0)
    {
        int d = initialized ? t : r;
        LoadLiveOperand(d, instruction.host + instruction.displacement_position, instruction.displacement_size);

        if (instruction.displacement_size == 1)
            jit_extr_c(d, d);

        if (initialized)
            jit_addr(r, r, d);
    }
    else if (!initialized)
        jit_movi(r, (jit_word_t)(u32)c.displacement);
    else if (c.displacement != 0)
        jit_addi(r, r, (jit_word_t)c.displacement);

    Mask(r, c.address_size * 8);

    if (c.segment_override != 0xFF)
        return c.segment_override;

    return stack ? I386_SEGMENT_SS : I386_SEGMENT_DS;
}

void DynarecEmitter::EmitLowLimitCheck(int r, int t, u8 segment, jit_node* fallback)
{
    if ((m_key & k_dynarec_key_low_limits) == 0)
        return;

    LoadU32(t, DR_CPU, Offset(&m_cpu->m_low_limits[segment]));
    jit_patch_at(jit_bltr_u(r, t), fallback);
}

// The access inside its segment's limits, r has the offset
void DynarecEmitter::EmitLimitCheck(int r, int t1, int t2, u8 segment, u32 size, int access, jit_node* fallback)
{
    intptr_t read_limit = Offset(&m_cpu->m_read_limits[segment]);
    intptr_t write_limit = Offset(&m_cpu->m_write_limits[segment]);

    EmitLowLimitCheck(r, t2, segment, fallback);

#if __WORDSIZE == 64
    jit_addi(t1, r, (jit_word_t)(size - 1));

    if (access != DYNAREC_WRITE)
    {
        jit_ldxi_l(t2, DR_CPU, read_limit);
        jit_patch_at(jit_bgtr(t1, t2), fallback);
    }

    if (access != DYNAREC_READ)
    {
        jit_ldxi_l(t2, DR_CPU, write_limit);
        jit_patch_at(jit_bgtr(t1, t2), fallback);
    }
#else
#if defined(GT_BIG_ENDIAN)
    const intptr_t low = 4;
    const intptr_t high = 0;
#else
    const intptr_t low = 0;
    const intptr_t high = 4;
#endif
    // A limit above 32 bits is -1, the checked path. The access end must not carry out of 32 bits
    jit_movr(t1, r);
    jit_patch_at(jit_boaddi_u(t1, (jit_word_t)(size - 1)), fallback);

    if (access != DYNAREC_WRITE)
    {
        jit_ldxi_i(t2, DR_CPU, read_limit + high);
        jit_patch_at(jit_bnei(t2, 0), fallback);
        jit_ldxi_i(t2, DR_CPU, read_limit + low);
        jit_patch_at(jit_bgtr_u(t1, t2), fallback);
    }

    if (access != DYNAREC_READ)
    {
        jit_ldxi_i(t2, DR_CPU, write_limit + high);
        jit_patch_at(jit_bnei(t2, 0), fallback);
        jit_ldxi_i(t2, DR_CPU, write_limit + low);
        jit_patch_at(jit_bgtr_u(t1, t2), fallback);
    }
#endif
}

// The fast path of ReadMemory, WriteMemory or GetRMWHost for size bytes at segment:offset
// r holds the offset on entry and the host address on exit, t1 to t3 are scratch
void DynarecEmitter::EmitHostAddress(int r, int t1, int t2, int t3, u8 segment, u32 size, int access,
    jit_node* fallback, bool bus)
{
    u8 key = (k_i386_flat_segments & (1 << segment)) != 0 ? m_key & (k_dynarec_key_flat | k_dynarec_key_aligned) : 0;
    bool tagged = (m_key & k_dynarec_key_paging) != 0 && sizeof(I386::TLBEntry) == 32;

    if (key != 0)
        EmitLowLimitCheck(r, t2, segment, fallback);
    else
        EmitLimitCheck(r, t1, t2, segment, size, access, fallback);

    if (key == k_dynarec_key_flat)
        jit_movr(t1, r);
    else
    {
        LoadU32(t1, DR_CPU, Offset(&m_cpu->m_state.segments[segment].base));
        jit_addr(t1, t1, r);
        Mask(t1, 32);
    }

    if (size > 1 && !tagged)
    {
        jit_andi(t2, t1, 0xFFF);
        jit_patch_at(jit_bgti(t2, (jit_word_t)(0x1000 - size)), fallback);
    }

    if ((m_key & k_dynarec_key_paging) == 0)
    {
        jit_rshi_u(t2, t1, 12);
        jit_lshi(t2, t2, sizeof(void*) == 8 ? 3 : 2);

        if (access == DYNAREC_READ_WRITE)
        {
            jit_ldxi(t3, DR_CPU, Offset(&m_cpu->m_read_pages));
            jit_ldxr(t3, t3, t2);
            jit_ldxi(r, DR_CPU, Offset(&m_cpu->m_write_pages));
            jit_ldxr(r, r, t2);
            jit_patch_at(jit_bner(r, t3), fallback);
        }
        else
        {
            jit_ldxi(t3, DR_CPU, Offset(access == DYNAREC_READ ? (const void*)&m_cpu->m_read_pages :
                (const void*)&m_cpu->m_write_pages));
            jit_ldxr(t3, t3, t2);
        }
    }
    else if (tagged)
    {
        // The page's entry, as GetTLBEntry. The tag leaves the offset in the page, another page or one past the end
        // leaves more, which falls back for the interpreter to walk the tables
        intptr_t entry = Offset(&m_cpu->m_tlb[0]);
        jit_rshi_u(t2, t1, 7);
        jit_andi(t2, t2, (I386_TLB_SIZE - 1) << 5);
        jit_addr(t2, t2, DR_CPU);
        LoadU32(t3, t2, entry + (jit_word_t)offsetof(I386::TLBEntry, linear_page));
        jit_xorr(r, t3, t1);
        jit_patch_at(jit_bgti_u(r, (jit_word_t)(0x1000 - size)), fallback);
        jit_ldxi(t3, t2, entry + (jit_word_t)(access == DYNAREC_WRITE ? offsetof(I386::TLBEntry, write_page) :
            offsetof(I386::TLBEntry, read_page)));

        if (access == DYNAREC_READ_WRITE)
        {
            jit_ldxi(t2, t2, entry + (jit_word_t)offsetof(I386::TLBEntry, write_page));
            jit_patch_at(jit_bner(t2, t3), fallback);
        }
    }
    else
    {
        jit_rshi_u(t2, t1, 12);
        jit_andi(t2, t2, I386_TLB_SIZE - 1);
        jit_muli(t2, t2, (jit_word_t)sizeof(I386::TLBEntry));
        jit_addr(t2, t2, DR_CPU);
        jit_addi(t2, t2, Offset(&m_cpu->m_tlb[0]));
        LoadU32(t3, t2, (jit_word_t)offsetof(I386::TLBEntry, linear_page));
        jit_andi(r, t1, 0xFFFFF000);
        jit_patch_at(jit_bner(t3, r), fallback);

        if (access == DYNAREC_READ_WRITE)
        {
            jit_ldxi(t3, t2, (jit_word_t)offsetof(I386::TLBEntry, read_page));
            jit_ldxi(r, t2, (jit_word_t)offsetof(I386::TLBEntry, write_page));
            jit_patch_at(jit_bner(r, t3), fallback);
        }
        else
            jit_ldxi(t3, t2, (jit_word_t)(access == DYNAREC_READ ? offsetof(I386::TLBEntry, read_page) :
                offsetof(I386::TLBEntry, write_page)));
    }

    bool slow = m_slow_store && access == DYNAREC_WRITE;
    ColdPath* no_page = slow ? AddColdPath(DYNAREC_COLD_NO_PAGE, NULL) : NULL;

    if (IsValidPointer(no_page))
    {
        no_page->linear = t1;
        no_page->host = r;
        jit_patch_at(jit_beqi(t3, 0), no_page->entry);
    }
    else
        jit_patch_at(jit_beqi(t3, 0), fallback);

    if (!tagged)
        jit_andi(r, t1, 0xFFF);

    jit_addr(r, r, t3);

    if (IsValidPointer(no_page))
        no_page->resume = jit_label();

    u32 first_mask = bus && m_i486 ? m_first_mask : 0;
    m_slow_first_mask = first_mask;

    if (bus && m_i486)
    {
        Emit486FirstAGI(t2);
        Emit486Misaligned(t1, t2, size, access);
    }

    if (bus && m_timed)
    {
        jit_node_t* counted = slow ? jit_beqi(r, 0) : NULL;
        EmitBusAccess(r, t1, t2, t3, size, access, fallback, first_mask);

        if (IsValidPointer(counted))
            jit_patch(counted);
    }
}

// 3 clocks for each access of a misaligned 486 operand, past the last check that can fall back to the interpreter
void DynarecEmitter::Emit486Misaligned(int linear, int t, u32 size, int access)
{
    if (size <= 1 || m_i586)
        return;

    ColdPath& cold = *AddColdPath(DYNAREC_COLD_MISALIGNED, NULL);
    cold.t = t;
    cold.value = access == DYNAREC_READ_WRITE ? 6 : 3;
    jit_andi(t, linear, (jit_word_t)(size - 1));
    jit_patch_at(jit_bnei(t, 0), cold.entry);
    cold.resume = jit_label();
}

// Once, for the block's first instruction, whose base the instruction before the block may have written
void DynarecEmitter::Emit486FirstAGI(int t)
{
    u32 mask = m_first_mask;

    if (mask == 0)
        return;

    intptr_t clock_total = Offset(&m_cpu->m_dynarec_clocks);
    jit_ldxi_uc(t, DR_CPU, Offset(&m_cpu->m_486_written));
    jit_andi(t, t, (jit_word_t)mask);
    jit_node_t* free_base = jit_beqi(t, 0);
    LoadU32(t, DR_CPU, clock_total);
    jit_addi(t, t, 1);
    jit_stxi_i(clock_total, DR_CPU, t);
    jit_patch(free_base);
    m_first_mask = 0;
}

void DynarecEmitter::Store486Written(int written)
{
    jit_movi(DR_T0, (jit_word_t)written);
    jit_stxi_c(Offset(&m_cpu->m_486_written), DR_CPU, DR_T0);
}

// The instruction's lines that no earlier instruction of the block brought into the 486's cache. Those still hit: a
// block spans far less than the cache
void DynarecEmitter::SetBusLines(const I386::InstructionContext& c)
{
    u32 base = m_cpu->m_bus_code_base;
    u32 first = MAX((c.start_eip + base) >> 4, m_bus_line_next);
    u32 last = (c.next_eip - 1 + base) >> 4;

    m_bus_line_first = first;
    m_bus_line_count = m_bus_line_check && last >= first ? last - first + 1 : 0;
    m_bus_line_next = MAX(m_bus_line_next, last + 1);
}

// As AddBusCodeLines, once the instruction can't fall back: where it goes on, or before the bus run of its exits
void DynarecEmitter::EmitBusLines()
{
    for (u32 i = 0; i < m_bus_line_count; i++)
    {
        u32 line = m_bus_line_first + i;
        ColdPath& miss = *AddColdPath(DYNAREC_COLD_LINE, NULL);
        miss.value = line;
        LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_bus_lines[line & m_cpu->m_bus_line_mask]));
        jit_patch_at(jit_bnei(DR_T0, (jit_word_t)line), miss.entry);
        miss.resume = jit_label();
    }
}

// SZP of a masked result ORed into f, for the flags in needed. t and u are scratch
void DynarecEmitter::EmitSZP(int f, int t, int u, int result, int width, u16 needed)
{
    u16 szp = needed & (I386_FLAG_PF | I386_FLAG_ZF | I386_FLAG_SF);

    if ((szp & I386_FLAG_PF) != 0)
    {
        jit_movi(u, (jit_word_t)(uintptr_t)I386::k_szp_flags);

        if (width == 8)
        {
            jit_ldxr_uc(t, u, result);

            if (szp != (I386_FLAG_PF | I386_FLAG_ZF | I386_FLAG_SF))
                jit_andi(t, t, szp);

            jit_orr(f, f, t);
            return;
        }

        jit_andi(t, result, 0xFF);
        jit_ldxr_uc(t, u, t);
        jit_andi(t, t, I386_FLAG_PF);
        jit_orr(f, f, t);
    }

    if ((szp & I386_FLAG_ZF) != 0)
    {
        jit_eqi(t, result, 0);
        jit_lshi(t, t, 6);
        jit_orr(f, f, t);
    }

    if ((szp & I386_FLAG_SF) != 0)
    {
        jit_rshi_u(t, result, width - 1);
        jit_lshi(t, t, 7);
        jit_orr(f, f, t);
    }
}

// Add and Sub flags in needed, from masked operands and result, merged into EFLAGS. left is clobbered
// The carry comes from comparing the operands, or is already in f for ADC and SBB
void DynarecEmitter::EmitArithmeticFlags(bool subtract, int result, int left, int right, int f, int t, int width,
    u16 needed, bool carry_in_f)
{
    if ((needed & I386_FLAG_CF) == 0)
        jit_movi(f, 0);
    else if (!carry_in_f)
    {
        if (subtract)
            jit_ltr_u(f, left, right);
        else
            jit_ltr_u(f, result, left);
    }

    if ((needed & I386_FLAG_AF) != 0)
    {
        jit_xorr(t, left, right);
        jit_xorr(t, t, result);
        jit_andi(t, t, I386_FLAG_AF);
        jit_orr(f, f, t);
    }

    if ((needed & I386_FLAG_OF) != 0)
    {
        if (subtract)
        {
            jit_xorr(t, left, right);
            jit_xorr(left, left, result);
        }
        else
        {
            jit_xorr(t, left, result);
            jit_xorr(left, right, result);
        }

        jit_andr(t, t, left);
        jit_rshi_u(t, t, width - 1);
        jit_andi(t, t, 1);
        jit_lshi(t, t, 11);
        jit_orr(f, f, t);
    }

    EmitSZP(f, t, left, result, width, needed);
    MergeFlags(f, t, needed);
}

void DynarecEmitter::MergeFlags(int f, int t, u32 mask)
{
    intptr_t eflags = Offset(&m_cpu->m_state.eflags);

    LoadU32(t, DR_CPU, eflags);
    jit_andi(t, t, (jit_word_t)(u32)~mask);
    jit_orr(t, t, f);
    jit_stxi_i(eflags, DR_CPU, t);
}

// 0 or 1 in r for a Jcc or SETcc condition, as CheckCondition evaluates it
void DynarecEmitter::EmitCondition(int r, int t, int condition)
{
    LoadU32(r, DR_CPU, Offset(&m_cpu->m_state.eflags));

    switch (condition >> 1)
    {
        case 0:
            jit_rshi_u(r, r, 11);
            break;
        case 1:
            break;
        case 2:
            jit_rshi_u(r, r, 6);
            break;
        case 3:
            jit_andi(r, r, I386_FLAG_CF | I386_FLAG_ZF);
            jit_nei(r, r, 0);
            break;
        case 4:
            jit_rshi_u(r, r, 7);
            break;
        case 5:
            jit_rshi_u(r, r, 2);
            break;
        case 6:
            jit_rshi_u(t, r, 4);
            jit_xorr(r, r, t);
            jit_rshi_u(r, r, 7);
            break;
        default:
            jit_rshi_u(t, r, 4);
            jit_xorr(t, t, r);
            jit_andi(t, t, I386_FLAG_SF);
            jit_andi(r, r, I386_FLAG_ZF);
            jit_orr(r, r, t);
            jit_nei(r, r, 0);
            break;
    }

    jit_andi(r, r, 1);

    if ((condition & 1) != 0)
        jit_xori(r, r, 1);
}

void DynarecEmitter::EmitNative(Instruction& instruction, int index)
{
    const I386::InstructionContext& c = instruction.context;
    u8 opcode = c.opcode;
    int width = c.operand_size * 8;

    if (c.two_byte)
    {
        u8 opcode2 = c.opcode2;

        if (opcode2 >= 0x80 && opcode2 <= 0x8F)
            EmitJcc(instruction, index, opcode2 & 15, SignExtend(c.immediate, width));
        else if (opcode2 >= 0x90 && opcode2 <= 0x9F)
            EmitSETcc(instruction);
        else if (opcode2 == 0xA0 || opcode2 == 0xA8)
            EmitPushSegment(instruction, opcode2 == 0xA0 ? I386_SEGMENT_FS : I386_SEGMENT_GS);
        else if (opcode2 == 0xA1 || opcode2 == 0xA9)
            EmitPopSegment(instruction, opcode2 == 0xA1 ? I386_SEGMENT_FS : I386_SEGMENT_GS);
        else if (opcode2 == 0xA4 || opcode2 == 0xAC)
        {
            if ((instruction.live_operands & k_live_immediate) != 0)
                EmitDoubleShiftCount(instruction);
            else
                EmitDoubleShift(instruction, width, c.immediate & 0x1F);
        }
        else if (opcode2 == 0xA5 || opcode2 == 0xAD)
            EmitDoubleShiftCount(instruction);
        else if (opcode2 == 0xB4 || opcode2 == 0xB5)
            EmitLoadFarPointer(instruction, opcode2 == 0xB4 ? I386_SEGMENT_FS : I386_SEGMENT_GS);
        else if (opcode2 == 0xAF)
            EmitMultiply(instruction, width, 0x200 | (c.reg << 12), 0);
        else if (I386::IsMMX(opcode2))
            EmitMMX(instruction);
        else
            EmitMOVX(instruction, opcode2 == 0xB6 || opcode2 == 0xBE ? 8 : 16, opcode2 >= 0xBE);

        return;
    }

    if (opcode < 0x40 && (opcode & 7) <= 5)
    {
        int form = opcode & 7;
        int alu_width = (form & 1) == 0 ? 8 : width;

        if (form >= 4)
            EmitALU(instruction, opcode >> 3, form, alu_width, c.immediate);
        else
            EmitALU(instruction, opcode >> 3, form, alu_width, 0);

        return;
    }

    switch (opcode)
    {
        case 0x06: case 0x0E: case 0x16: case 0x1E:
            EmitPushSegment(instruction, opcode >> 3);
            break;
        case 0x07: case 0x1F:
            EmitPopSegment(instruction, opcode >> 3);
            break;
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
            EmitIncDecRegister(instruction, opcode & 7, width, opcode >= 0x48);
            break;
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
            LoadRegister(DR_T4, opcode & 7, width);
            EmitPush(instruction, width, width);
            break;
        case 0x9B:
            EmitWait(instruction);
            break;
        case 0x9C:
            LoadU32(DR_T4, DR_CPU, Offset(&m_cpu->m_state.eflags));

            if (width == 32)
                jit_andi(DR_T4, DR_T4, 0xFFFF | m_cpu->m_eflags_extra);

            EmitPush(instruction, width, width);
            break;
        case 0x68:
            EmitImmediate(DR_T4, instruction, c.immediate, width, false);
            EmitPush(instruction, width, width);
            break;
        case 0x69:
            EmitMultiply(instruction, width, 0x400 | (c.reg << 12), c.immediate);
            break;
        case 0x6B:
            EmitMultiply(instruction, width, 0x400 | (c.reg << 12), (u32)SignExtend(c.immediate, 8));
            break;
        case 0x6A:
            EmitImmediate(DR_T4, instruction, (u32)(s32)(s8)c.immediate & (width == 16 ? 0xFFFFU : 0xFFFFFFFFU), width,
                true);
            EmitPush(instruction, width, width);
            break;
        case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
            EmitPop(instruction, opcode & 7, width);
            break;
        case 0x60:
            EmitPushAll(instruction);
            break;
        case 0x61:
            EmitPopAll(instruction);
            break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
        case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F:
            EmitJcc(instruction, index, opcode & 15, SignExtend(c.immediate, 8));
            break;
        case 0x80: case 0x82:
            EmitALU(instruction, c.reg, 0, 8, c.immediate & 0xFF);
            break;
        case 0x81:
            EmitALU(instruction, c.reg, 1, width, c.immediate);
            break;
        case 0x83:
            EmitALU(instruction, c.reg, 1, width, (u32)SignExtend(c.immediate, 8));
            break;
        case 0x84: case 0x85:
            EmitTest(instruction, opcode == 0x84 ? 8 : width);
            break;
        case 0x86: case 0x87:
            EmitExchange(instruction, opcode == 0x86 ? 8 : width);
            break;
        case 0x88: case 0x89: case 0x8A: case 0x8B:
            EmitMove(instruction, (opcode & 1) == 0 ? 8 : width, opcode >= 0x8A);
            break;
        case 0x8C:
            EmitMoveFromSegment(instruction, width);
            break;
        case 0x8D:
            EmitLEA(instruction, width);
            break;
        case 0x8E:
            EmitMoveToSegment(instruction, index);
            break;
        case 0x8F:
            EmitPopRM(instruction, width);
            break;
        case 0x90:
            break;
        case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
            LoadRegister(DR_T0, opcode & 7, width);
            LoadRegister(DR_T1, I386_REG_EAX, width);
            StoreRegister(opcode & 7, width, DR_T1);
            StoreRegister(I386_REG_EAX, width, DR_T0);
            break;
        case 0x98:
            if (width == 16)
            {
                LoadRegister(DR_T0, 0, 8);
                jit_extr_c(DR_T0, DR_T0);
                StoreRegister(I386_REG_EAX, 16, DR_T0);
            }
            else
            {
                LoadRegister(DR_T0, I386_REG_EAX, 16);
                jit_extr_s(DR_T0, DR_T0);
                StoreRegister(I386_REG_EAX, 32, DR_T0);
            }

            break;
        case 0x99:
            LoadRegister(DR_T0, I386_REG_EAX, width);
            jit_rshi_u(DR_T0, DR_T0, width - 1);
            jit_negr(DR_T0, DR_T0);
            StoreRegister(I386_REG_EDX, width, DR_T0);
            break;
        case 0xA0: case 0xA1: case 0xA2: case 0xA3:
            EmitMoveOffset(instruction, (opcode & 1) == 0 ? 8 : width, opcode <= 0xA1);
            break;
        case 0xA8: case 0xA9:
        {
            int test_width = opcode == 0xA8 ? 8 : width;
            LoadRegister(DR_T1, I386_REG_EAX, test_width);
            EmitImmediate(DR_T2, instruction, c.immediate, test_width, false);
            jit_andr(DR_T1, DR_T1, DR_T2);
            StoreFlagRecord(instruction, DR_T1);
            EmitLogicFlags(instruction, DR_T1, test_width);
            break;
        }
        case 0xA4: case 0xA5:
            EmitMoveString(instruction);
            break;
        case 0xAA: case 0xAB: case 0xAC: case 0xAD:
            EmitString(instruction);
            break;
        case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
            EmitImmediate(DR_T0, instruction, c.immediate & 0xFF, 8, false);
            StoreRegister(opcode & 7, 8, DR_T0);
            break;
        case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
            EmitImmediate(DR_T0, instruction, c.immediate, width, false);
            StoreRegister(opcode & 7, width, DR_T0);
            break;
        case 0xC0: case 0xD0:
            if ((instruction.live_operands & k_live_immediate) != 0)
                EmitShiftCount(instruction, 8);
            else
                EmitShift(instruction, 8, opcode == 0xD0 ? 1 : c.immediate & 0x1F);
            break;
        case 0xC1: case 0xD1:
            if ((instruction.live_operands & k_live_immediate) != 0)
                EmitShiftCount(instruction, width);
            else
                EmitShift(instruction, width, opcode == 0xD1 ? 1 : c.immediate & 0x1F);
            break;
        case 0xC2: case 0xC3:
            EmitReturn(instruction, index, width, opcode == 0xC2 ? (u16)c.immediate : 0);
            break;
        case 0xC4: case 0xC5:
            EmitLoadFarPointer(instruction, opcode == 0xC4 ? I386_SEGMENT_ES : I386_SEGMENT_DS);
            break;
        case 0xC6: case 0xC7:
            EmitMoveImmediate(instruction, opcode == 0xC6 ? 8 : width);
            break;
        case 0xC8:
            EmitEnter(instruction, width);
            break;
        case 0xC9:
            EmitLeave(instruction, width);
            break;
        case 0xD2:
            EmitShiftCount(instruction, 8);
            break;
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
            EmitEscape(instruction);
            break;
        case 0xD3:
            EmitShiftCount(instruction, width);
            break;
        case 0xE0: case 0xE1: case 0xE2: case 0xE3:
            EmitLoop(instruction, index, SignExtend(c.immediate, 8));
            break;
        case 0xE8:
            EmitCall(instruction, index, width);
            break;
        case 0xE9:
            EmitJump(instruction, index, SignExtend(c.immediate, width));
            break;
        case 0xEB:
            EmitJump(instruction, index, SignExtend(c.immediate, 8));
            break;
        case 0xF5: case 0xF8: case 0xF9: case 0xFC: case 0xFD:
        {
            // CMC, CLC, STC, CLD and STD
            intptr_t eflags = Offset(&m_cpu->m_state.eflags);
            u32 bit = (opcode & 0x04) != 0 ? I386_FLAG_DF : I386_FLAG_CF;

            LoadU32(DR_T0, DR_CPU, eflags);

            if (opcode == 0xF5)
                jit_xori(DR_T0, DR_T0, I386_FLAG_CF);
            else if ((opcode & 1) != 0)
                jit_ori(DR_T0, DR_T0, (jit_word_t)bit);
            else
                jit_andi(DR_T0, DR_T0, (jit_word_t)(u32)~bit);

            jit_stxi_i(eflags, DR_CPU, DR_T0);
            break;
        }
        case 0xF6: case 0xF7:
            if (c.reg == 4 || c.reg == 5)
                EmitMultiply(instruction, opcode == 0xF6 ? 8 : width, c.reg == 5 ? 0x100 : 0, 0);
            else if (c.reg >= 6)
                EmitDivide(instruction, opcode == 0xF6 ? 8 : width);
            else
                EmitGroup3(instruction, opcode == 0xF6 ? 8 : width);

            break;
        case 0xFA: case 0xFB:
            EmitInterruptFlag(instruction, index);
            break;
        case 0xFE: case 0xFF:
            if (c.reg == 6)
                EmitPushRM(instruction, width);
            else if (c.reg == 2 || c.reg == 4)
                EmitIndirectTransfer(instruction, index, width, c.reg == 2);
            else
                EmitIncDecRM(instruction, opcode == 0xFE ? 8 : width, c.reg == 1);

            break;
        default:
            break;
    }
}

s32 DynarecEmitter::SignExtend(u32 value, int width) const
{
    if (width == 8)
        return (s32)(s8)(u8)value;

    if (width == 16)
        return (s32)(s16)(u16)value;

    return (s32)value;
}

// Host address of the memory operand in T0, from the offset of the effective address
void DynarecEmitter::EmitOperandAddress(Instruction& instruction, int width, int access)
{
    u8 segment = EmitEffectiveOffset(DR_T0, DR_T1, instruction);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, (u32)width / 8, access, instruction.fallback);
}

// ADD, OR, AND, SUB, XOR and CMP. Forms 0 and 1 write r/m, 2 and 3 write reg, 4 and 5 are the accumulator with an
// immediate. Group 1 comes as form 1 with its immediate
void DynarecEmitter::EmitALU(Instruction& instruction, int operation, int form, int width, u32 immediate)
{
    const I386::InstructionContext& c = instruction.context;
    bool group1 = c.opcode >= 0x80 && c.opcode <= 0x83;
    bool memory = (form <= 3 || group1) && c.memory_operand;
    bool compare = operation == 7;
    u32 mask = width == 8 ? 0xFF : width == 16 ? 0xFFFF : 0xFFFFFFFFU;

    if (memory)
    {
        bool destination_rm = form <= 1 || group1;
        EmitOperandAddress(instruction, width, destination_rm && !compare ? DYNAREC_READ_WRITE : DYNAREC_READ);

        if (group1)
        {
            LoadHost(DR_T1, DR_T0, width);
            EmitImmediate(DR_T2, instruction, immediate & mask, width, c.opcode == 0x83);
        }
        else if (destination_rm)
        {
            LoadHost(DR_T1, DR_T0, width);
            LoadRegister(DR_T2, c.reg, width);
        }
        else
        {
            LoadHost(DR_T2, DR_T0, width);
            LoadRegister(DR_T1, c.reg, width);
        }
    }
    else if (group1)
    {
        LoadRegister(DR_T1, c.rm, width);
        EmitImmediate(DR_T2, instruction, immediate & mask, width, c.opcode == 0x83);
    }
    else if (form <= 1)
    {
        LoadRegister(DR_T1, c.rm, width);
        LoadRegister(DR_T2, c.reg, width);
    }
    else if (form <= 3)
    {
        LoadRegister(DR_T1, c.reg, width);
        LoadRegister(DR_T2, c.rm, width);
    }
    else
    {
        LoadRegister(DR_T1, I386_REG_EAX, width);
        EmitImmediate(DR_T2, instruction, immediate & mask, width, c.opcode == 0x83);
    }

    u16 needed = instruction.live & instruction.defs;
    bool carry = operation == 2 || operation == 3;
    bool logic = operation == 1 || operation == 4 || operation == 6;

    // ADC and SBB take the carry in, and the carry out comes from the bit above the width
    if (carry)
    {
        LoadU32(DR_T4, DR_CPU, Offset(&m_cpu->m_state.eflags));
        jit_andi(DR_T4, DR_T4, I386_FLAG_CF);
    }

    if (!logic)
        StoreFlagRecord(instruction, DR_T1, DR_T2, carry ? DR_T4 : -1);

    switch (operation)
    {
        case 0:
            jit_addr(DR_T3, DR_T1, DR_T2);
            break;
        case 1:
            jit_orr(DR_T3, DR_T1, DR_T2);
            break;
        case 2:
            jit_addr(DR_T3, DR_T1, DR_T2);
            jit_addr(DR_T3, DR_T3, DR_T4);
            break;
        case 3:
            jit_subr(DR_T3, DR_T1, DR_T2);
            jit_subr(DR_T3, DR_T3, DR_T4);
            break;
        case 4:
            jit_andr(DR_T3, DR_T1, DR_T2);
            break;
        case 6:
            jit_xorr(DR_T3, DR_T1, DR_T2);
            break;
        default:
            jit_subr(DR_T3, DR_T1, DR_T2);
            break;
    }

    // Stores take the low bits, so the result keeps the bit above the width for the carry out until it is masked
    if (!compare)
    {
        if (memory && (form <= 1 || group1))
            StoreHost(DR_T0, DR_T3, width, DR_T4);
        else if (form <= 1 || group1)
            StoreRegister(c.rm, width, DR_T3);
        else if (form <= 3)
            StoreRegister(c.reg, width, DR_T3);
        else
            StoreRegister(I386_REG_EAX, width, DR_T3);
    }

    if (carry && (needed & I386_FLAG_CF) != 0)
    {
        jit_rshi_u(DR_T4, DR_T3, width);
        jit_andi(DR_T4, DR_T4, 1);
    }

    Mask(DR_T3, width);

    if (logic)
        StoreFlagRecord(instruction, DR_T3);

    if (needed == 0)
        return;

    if (logic)
        EmitLogicFlags(instruction, DR_T3, width);
    else
    {
        if (carry)
            jit_movr(DR_T0, DR_T4);

        EmitArithmeticFlags(operation == 3 || operation >= 5, DR_T3, DR_T1, DR_T2, DR_T0, DR_T4, width, needed, carry);
    }
}

// Logic flags of a masked result: CF, AF and OF clear
void DynarecEmitter::EmitLogicFlags(Instruction& instruction, int result, int width)
{
    u16 needed = instruction.live & k_flags_all;

    if (needed == 0)
        return;

    int f = result == DR_T0 ? DR_T1 : DR_T0;
    int t = result == DR_T2 ? DR_T1 : DR_T2;
    int u = result == DR_T4 ? DR_T1 : DR_T4;

    jit_movi(f, 0);
    EmitSZP(f, t, u, result, width, needed);
    MergeFlags(f, t, needed);
}

void DynarecEmitter::EmitTest(Instruction& instruction, int width)
{
    const I386::InstructionContext& c = instruction.context;

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, width, DYNAREC_READ);
        LoadHost(DR_T3, DR_T0, width);
    }
    else
        LoadRegister(DR_T3, c.rm, width);

    LoadRegister(DR_T2, c.reg, width);
    jit_andr(DR_T3, DR_T3, DR_T2);
    StoreFlagRecord(instruction, DR_T3);
    EmitLogicFlags(instruction, DR_T3, width);
}

void DynarecEmitter::EmitIncDecRegister(Instruction& instruction, int index, int width, bool decrement)
{
    LoadRegister(DR_T1, index, width);
    jit_movi(DR_T2, 1);

    if (decrement)
        jit_subr(DR_T3, DR_T1, DR_T2);
    else
        jit_addr(DR_T3, DR_T1, DR_T2);

    Mask(DR_T3, width);
    StoreRegister(index, width, DR_T3);
    StoreFlagRecord(instruction, DR_T1);

    u16 needed = instruction.live & instruction.defs;

    if (needed != 0)
        EmitArithmeticFlags(decrement, DR_T3, DR_T1, DR_T2, DR_T0, DR_T4, width, needed, false);
}

void DynarecEmitter::EmitIncDecRM(Instruction& instruction, int width, bool decrement)
{
    const I386::InstructionContext& c = instruction.context;

    if (!c.memory_operand)
    {
        EmitIncDecRegister(instruction, c.rm, width, decrement);
        return;
    }

    EmitOperandAddress(instruction, width, DYNAREC_READ_WRITE);
    LoadHost(DR_T1, DR_T0, width);
    jit_movi(DR_T2, 1);

    if (decrement)
        jit_subr(DR_T3, DR_T1, DR_T2);
    else
        jit_addr(DR_T3, DR_T1, DR_T2);

    Mask(DR_T3, width);
    StoreHost(DR_T0, DR_T3, width, DR_T4);
    StoreFlagRecord(instruction, DR_T1);

    u16 needed = instruction.live & instruction.defs;

    if (needed != 0)
        EmitArithmeticFlags(decrement, DR_T3, DR_T1, DR_T2, DR_T0, DR_T4, width, needed, false);
}

// TEST, NOT and NEG
void DynarecEmitter::EmitGroup3(Instruction& instruction, int width)
{
    const I386::InstructionContext& c = instruction.context;
    u8 reg = c.reg;

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, width, reg <= 1 ? DYNAREC_READ : DYNAREC_READ_WRITE);
        LoadHost(DR_T2, DR_T0, width);
    }
    else
        LoadRegister(DR_T2, c.rm, width);

    if (reg <= 1)
    {
        EmitImmediate(DR_T3, instruction, c.immediate, width, false);
        jit_andr(DR_T3, DR_T2, DR_T3);
        StoreFlagRecord(instruction, DR_T3);
        EmitLogicFlags(instruction, DR_T3, width);
        return;
    }

    if (reg == 2)
        jit_comr(DR_T3, DR_T2);
    else
        jit_negr(DR_T3, DR_T2);

    Mask(DR_T3, width);

    if (c.memory_operand)
        StoreHost(DR_T0, DR_T3, width, DR_T4);
    else
        StoreRegister(c.rm, width, DR_T3);

    u16 needed = instruction.live & instruction.defs;

    if (reg == 3)
    {
        jit_movi(DR_T1, 0);
        StoreFlagRecord(instruction, DR_T1, DR_T2);

        if (needed != 0)
            EmitArithmeticFlags(true, DR_T3, DR_T1, DR_T2, DR_T0, DR_T4, width, needed, false);
    }
}

// A store whose page has no host memory (DRAM with blocks, VRAM behind its handlers, MMIO) calls DynarecSlowStore,
// which counts and makes it as the interpreter would, or falls back before anything changes. A write that ends the
// batch or removes this block leaves after the instruction
void DynarecEmitter::StoreOrSlow(Instruction& instruction, int width)
{
    if (!m_slow_store)
    {
        StoreHost(DR_T0, DR_T1, width, DR_T2);
        return;
    }

    I386::DynarecSite& site = *GetSite(instruction);
    site.access = (u32)(GetBusAccessFlags((u32)width / 8, DYNAREC_WRITE) | (m_timed ? 0x80 : 0));
    site.first_mask = m_slow_first_mask;

    ColdPath& cold = *AddColdPath(DYNAREC_COLD_SLOW_STORE, instruction.fallback);
    cold.site = &site;
    cold.value = (u32)(m_slow_index + 1);
    jit_patch_at(jit_beqi(DR_T0, 0), cold.entry);
    StoreHost(DR_T0, DR_T1, width, DR_T2);
    cold.resume = jit_label();
}

// The new stack top is checked too: one past the segment's start, or in another page than the push in virtual 8086
// mode, goes to the interpreter
void DynarecEmitter::EmitEnter(Instruction& instruction, int width)
{
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;
    intptr_t esp = RegisterOffset(I386_REG_ESP, 32);
    u32 frame = instruction.context.immediate & 0xFFFF;

    LoadU32(DR_T0, DR_CPU, esp);
    jit_subi(DR_T0, DR_T0, width / 8);
    Mask(DR_T0, stack32 ? 32 : 16);

    if (frame != 0)
    {
        jit_patch_at(jit_blti_u(DR_T0, frame), instruction.fallback);

        if ((m_key & k_dynarec_key_paging) != 0)
        {
            LoadU32(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_SS].base));
            jit_addr(DR_T1, DR_T1, DR_T0);
            jit_andi(DR_T1, DR_T1, 0xFFF);
            jit_patch_at(jit_blti_u(DR_T1, frame), instruction.fallback);
        }
    }

    LoadRegister(DR_T4, I386_REG_EBP, width);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, (u32)width / 8, DYNAREC_WRITE, instruction.fallback);
    StoreHost(DR_T0, DR_T4, width, DR_T1);
    LoadU32(DR_T0, DR_CPU, esp);
    jit_subi(DR_T1, DR_T0, width / 8);

    if (!stack32 && width == 32)
    {
        jit_andi(DR_T1, DR_T1, 0xFFFF);
        jit_andi(DR_T0, DR_T0, ~(jit_word_t)0xFFFF);
        jit_orr(DR_T1, DR_T1, DR_T0);
    }

    StoreRegister(I386_REG_EBP, width, DR_T1);
    jit_subi(DR_T1, DR_T1, frame);
    StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T1);
}

// LEAVE: the frame's saved EBP read at EBP, ESP past it
void DynarecEmitter::EmitLeave(Instruction& instruction, int width)
{
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;

    LoadRegister(DR_T0, I386_REG_EBP, stack32 ? 32 : 16);
    jit_movr(DR_T4, DR_T0);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, (u32)width / 8, DYNAREC_READ, instruction.fallback);
    LoadHost(DR_T1, DR_T0, width);
    jit_addi(DR_T4, DR_T4, width / 8);
    StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T4);
    StoreRegister(I386_REG_EBP, width, DR_T1);
}

// Shifts by CL or by a live immediate
bool DynarecEmitter::IsShiftCounted(const Instruction& instruction) const
{
    u8 opcode = instruction.context.opcode;
    return opcode == 0xD2 || opcode == 0xD3 || (instruction.live_operands & k_live_immediate) != 0;
}

// Doubleword shifts, where the count is below the width, in 64-bit host registers
bool DynarecEmitter::IsInlineShiftCount(const Instruction& instruction) const
{
#if __WORDSIZE == 64
    const I386::InstructionContext& c = instruction.context;
    return (c.opcode == 0xC1 || c.opcode == 0xD3) && c.operand_size == 4 && c.reg != 2 && c.reg != 3;
#else
    UNUSED(instruction);
    return false;
#endif
}

void DynarecEmitter::EmitInlineShiftCount(Instruction& instruction)
{
#if __WORDSIZE == 64
    const I386::InstructionContext& c = instruction.context;
    int operation = c.reg;
    u16 needed = instruction.live & instruction.defs;

    LoadShiftCount(DR_T4, instruction);
    jit_patch_at(jit_beqi(DR_T4, 0), instruction.fallback);

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, 32, DYNAREC_READ_WRITE);
        LoadHost(DR_T1, DR_T0, 32);
    }
    else
    {
        Emit486FirstAGI(DR_T0);
        LoadRegister(DR_T1, c.rm, 32);
    }

    // T2 carry, T3 result
    switch (operation)
    {
        case 0:
            jit_lshr(DR_T3, DR_T1, DR_T4);
            jit_rshi_u(DR_T2, DR_T3, 32);
            jit_orr(DR_T3, DR_T3, DR_T2);
            jit_andi(DR_T2, DR_T3, 1);
            break;
        case 1:
            jit_lshi(DR_T3, DR_T1, 32);
            jit_orr(DR_T3, DR_T3, DR_T1);
            jit_rshr_u(DR_T3, DR_T3, DR_T4);
            jit_rshi_u(DR_T2, DR_T3, 31);
            jit_andi(DR_T2, DR_T2, 1);
            break;
        case 5:
        case 7:
            if (operation == 7)
                jit_extr_i(DR_T3, DR_T1);
            else
                jit_movr(DR_T3, DR_T1);

            if ((needed & I386_FLAG_CF) != 0)
            {
                jit_lshi(DR_T2, DR_T3, 1);
                jit_rshr_u(DR_T2, DR_T2, DR_T4);
                jit_andi(DR_T2, DR_T2, 1);
            }

            if (operation == 7)
                jit_rshr(DR_T3, DR_T3, DR_T4);
            else
                jit_rshr_u(DR_T3, DR_T3, DR_T4);

            break;
        default:
            jit_lshr(DR_T3, DR_T1, DR_T4);
            jit_rshi_u(DR_T2, DR_T3, 32);
            jit_andi(DR_T2, DR_T2, 1);
            break;
    }

    Mask(DR_T3, 32);
    StoreFlagRecord(instruction, DR_T1, DR_T4);

    if (c.memory_operand)
        StoreHost(DR_T0, DR_T3, 32, DR_T4);
    else
        StoreRegister(c.rm, 32, DR_T3);

    EmitShiftFlags(operation, 32, needed);
#else
    UNUSED(instruction);
#endif
}

// Shifts and rotates by CL or by a live count through RotateShift, as OPCodes_Group2 runs them. A count of zero leaves
// the operand and the flags and falls back before anything is counted
void DynarecEmitter::EmitShiftCount(Instruction& instruction, int width)
{
    const I386::InstructionContext& c = instruction.context;

    if (IsInlineShiftCount(instruction))
    {
        EmitInlineShiftCount(instruction);
        return;
    }

    LoadShiftCount(DR_T1, instruction);
    jit_patch_at(jit_beqi(DR_T1, 0), instruction.fallback);

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, width, DYNAREC_READ_WRITE);
        jit_movr(DR_T4, DR_T0);
        LoadHost(DR_T1, DR_T0, width);
    }
    else
    {
        Emit486FirstAGI(DR_T0);
        LoadRegister(DR_T1, c.rm, width);
    }

    LoadShiftCount(DR_T3, instruction);
    jit_movi(DR_T2, (jit_word_t)(uintptr_t)&I386::DynarecShift);
    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargr(DR_T1);
    jit_pushargr(DR_T3);
    jit_pushargi((jit_word_t)(width | (c.reg << 8)));
    jit_finishr(DR_T2);
    jit_retval(DR_T1);

    if (c.memory_operand)
        StoreHost(DR_T4, DR_T1, width, DR_T2);
    else
        StoreRegister(c.rm, width, DR_T1);
}

// The 486's defined x87 forms with no operand or one of 2, 4 or 8 bytes: not the environments and saves, which can
// unmask exceptions. Their clocks vary at run time, so not where they move the prefetch queue
bool DynarecEmitter::IsEscapeNative(const I386::InstructionContext& c) const
{
    if (!m_i486 || !IsValidPointer(m_cpu->m_x87) || m_cpu->m_x87->GetFlavor() != X87_FLAVOR_80486 ||
        !X87::IsDefined(c.opcode, c.modrm) || (m_timed && m_cpu->m_bus_code_cost != 0))
        return false;

    if (!c.memory_operand)
        return true;

    bool write = false;
    u32 size = X87::GetMemoryOperandSize(c.opcode, c.modrm, c.operand_size == 4, write);

    return size == 2 || size == 4 || size == 8 || (size == 10 && IsX87Direct(c));
}

// The interpreter for CR0.EM or TS, an unmasked exception or a pending error, then the operand through the native
// path and DynarecEscape
void DynarecEmitter::EmitEscape(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    u32 size = 0;
    bool write = false;
    u32 first_mask = m_first_mask;

    if (IsX87Tracked(c))
    {
        EmitX87Tracked(instruction, first_mask);
        return;
    }

    if (!instruction.x87_ready)
    {
        LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_state.cr0));
        jit_andi(DR_T0, DR_T0, 0x0C);
        jit_patch_at(jit_bnei(DR_T0, 0), instruction.fallback);
        EmitX87Ready(instruction.fallback);
    }
    else if (IsX87Move(c))
    {
        jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
        jit_ldxi_us(DR_T1, DR_T0, X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, status));
    }

    if (IsX87Move(c))
    {
        EmitX87Move(instruction);
        return;
    }

    if (c.memory_operand && c.opcode == 0xD9 && c.reg == 5)
    {
        EmitLoadControlWord(instruction);
        return;
    }

    if (IsX87Load(c))
    {
        EmitX87Load(instruction, first_mask);
        return;
    }

    if (IsX87Store(c))
    {
        EmitX87Store(instruction, first_mask);
        return;
    }

    if (IsX87Direct(c))
    {
        EmitX87Direct(instruction, first_mask);
        return;
    }

    if (c.memory_operand)
    {
        size = X87::GetMemoryOperandSize(c.opcode, c.modrm, c.operand_size == 4, write);
        u8 segment = EmitEscapeOperand(instruction, size, write ? DYNAREC_WRITE : DYNAREC_READ);
        size |= (u32)segment << 8;
    }
    else
        jit_movi(DR_T0, 0);

    u32 fewest = 0;
    u32 most = 0;

    if (m_i586)
    {
        fewest = instruction.before;
        most = instruction.before;
        jit_movi(DR_T1, (jit_word_t)instruction.weight_before);
        jit_stxi_i(Offset(&m_cpu->m_586_site_weight), DR_CPU, DR_T1);
        jit_movi(DR_T1, (jit_word_t)first_mask);
        jit_stxi_i(Offset(&m_cpu->m_586_site_mask), DR_CPU, DR_T1);
    }
    else
        m_cpu->GetEscapeClocks(c, fewest, most);

    u32 form = c.opcode | ((u32)c.modrm << 8) | ((size & 0xF) << 16) | (c.operand_size == 4 ? 1U << 20 : 0) |
        (m_cpu->m_state.execution_mode == I386_MODE_PROTECTED ? 1U << 21 : 0) | (write ? 1U << 22 : 0) |
        (fewest != most ? 1U << 23 : 0) | ((size >> 8) << 24);

    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargr(DR_T0);
    jit_pushargi((jit_word_t)form);
    jit_pushargi((jit_word_t)c.start_eip);
    jit_pushargi((jit_word_t)fewest);
    jit_finishi((jit_pointer_t)&I386::DynarecEscape);
}

void DynarecEmitter::EmitLoad64(int r, int address, int temp)
{
    LoadHost(r, address, 32);
    jit_addi(address, address, 4);
    LoadHost(temp, address, 32);
    jit_lshi(temp, temp, 32);
    jit_orr(r, r, temp);
}

void DynarecEmitter::EmitStore64(int address, int r, int temp, int temp2)
{
    StoreHost(address, r, 32, temp);
    jit_rshi_u(temp2, r, 32);
    jit_addi(address, address, 4);
    StoreHost(address, temp2, 32, temp);
}

u8 DynarecEmitter::EmitEscapeOperand(Instruction& instruction, u32 size, int access)
{
    u8 segment = EmitEffectiveOffset(DR_T0, DR_T1, instruction);
    StoreTemp(0, DR_T0);

    if (size <= 4)
        EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, size, access, instruction.fallback);
    else
    {
        // Two 4-byte accesses, as TransferCoprocessorOperand moves the operand on the 486
        EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, size, access, instruction.fallback, false);
        EmitBusCheck(DR_T0, DR_T1, DR_T2, 4, instruction.fallback);
        StoreTemp(1, DR_T0);
        StoreTemp(2, DR_T1);
        Emit486FirstAGI(DR_T2);
        EmitBusPiece(DR_T0, DR_T1, DR_T2, 4, access);
        LoadTemp(DR_T0, 1);
        LoadTemp(DR_T1, 2);
        jit_addi(DR_T0, DR_T0, 4);
        jit_addi(DR_T1, DR_T1, 4);
        EmitBusPiece(DR_T0, DR_T1, DR_T2, 4, access);
        LoadTemp(DR_T0, 1);
    }

    return segment;
}

bool DynarecEmitter::IsX87Load(const I386::InstructionContext& c) const
{
    if (!k_dynarec_x87_moves || !c.memory_operand || c.reg != 0 ||
        (c.opcode != 0xD9 && c.opcode != 0xDD && c.opcode != 0xDB && c.opcode != 0xDF))
        return false;

    if (m_i586)
        return true;

    u32 fewest = 0;
    u32 most = 0;
    m_cpu->GetEscapeClocks(c, fewest, most);
    return fewest == most;
}

void DynarecEmitter::EmitX87Load(Instruction& instruction, u32 first_mask)
{
    const I386::InstructionContext& c = instruction.context;
    intptr_t state = X87::GetStateOffset();
    intptr_t status = state + (intptr_t)offsetof(X87::X87_State, status);
    intptr_t tag = state + (intptr_t)offsetof(X87::X87_State, tag);
    intptr_t significand = (intptr_t)offsetof(X87::X87_Register, significand);
    intptr_t exponent = (intptr_t)offsetof(X87::X87_Register, sign_exponent);
    bool integer = c.opcode == 0xDB || c.opcode == 0xDF;
    u32 size = c.opcode == 0xDD ? 8 : c.opcode == 0xDF ? 2 : 4;
    u8 segment = EmitEscapeOperand(instruction, size, DYNAREC_READ);
    jit_node* slow = jit_forward();
    jit_node* done = jit_forward();

    if (size != 8)
        StoreTemp(1, DR_T0);

    if (size == 8)
        EmitLoad64(DR_T4, DR_T0, DR_T1);
    else
        LoadHost(DR_T4, DR_T0, (int)size * 8);

    jit_node* zero = NULL;

    if (k_dynarec_x87_host)
        EmitX87HostOperand(DR_X0, DR_T4, size, integer, slow);
    else if (integer)
    {
        if (size == 2)
            jit_extr_s(DR_T4, DR_T4);
#if __WORDSIZE == 64
        else
            jit_extr_i(DR_T4, DR_T4);
#endif

        jit_movi(DR_X0, 0);
        jit_movi(DR_X1, 0);
        zero = jit_beqi(DR_T4, 0);
        jit_node* positive = jit_bgti(DR_T4, 0);
        jit_movi(DR_X1, 0x8000);
        jit_negr(DR_T4, DR_T4);
        jit_patch(positive);
        jit_clzr(DR_T1, DR_T4);
        jit_lshr(DR_X0, DR_T4, DR_T1);
        jit_rsbi(DR_T1, DR_T1, 16383 + 63);
        jit_orr(DR_X1, DR_X1, DR_T1);
    }
    else
    {
        int mantissa_bits = size == 8 ? 52 : 23;
        jit_word_t field = size == 8 ? 0x7FF : 0xFF;
        jit_word_t bias = size == 8 ? 16383 - 1023 : 16383 - 127;

        jit_rshi_u(DR_X1, DR_T4, size * 8 - 16);
        jit_andi(DR_X1, DR_X1, 0x8000);
        jit_movi(DR_X0, 0);
        jit_lshi(DR_T1, DR_T4, 64 - (int)size * 8 + 1);
        zero = jit_beqi(DR_T1, 0);
        jit_rshi_u(DR_T2, DR_T4, mantissa_bits);
        jit_andi(DR_T2, DR_T2, field);
        jit_patch_at(jit_beqi(DR_T2, 0), slow);
        jit_patch_at(jit_beqi(DR_T2, field), slow);
        jit_addi(DR_T2, DR_T2, bias);
        jit_orr(DR_X1, DR_X1, DR_T2);
        jit_lshi(DR_X0, DR_T4, 64 - mantissa_bits);
        jit_rshi_u(DR_X0, DR_X0, 1);
        jit_movi(DR_T1, (jit_word_t)0x8000000000000000ULL);
        jit_orr(DR_X0, DR_X0, DR_T1);
    }

    if (IsValidPointer(zero))
        jit_patch(zero);

    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    jit_ldxi_us(DR_T1, DR_T0, status);
    jit_rshi_u(DR_T2, DR_T1, 11);
    jit_andi(DR_T2, DR_T2, 7);
    jit_ldxi_us(DR_T3, DR_T0, tag);
    jit_addi(DR_T2, DR_T2, 7);
    jit_andi(DR_T2, DR_T2, 7);
    jit_lshi(DR_T4, DR_T2, 1);
    jit_rshr_u(DR_T4, DR_T3, DR_T4);
    jit_andi(DR_T4, DR_T4, 3);
    jit_patch_at(jit_bnei(DR_T4, 3), slow);

    if (m_i586 && !instruction.fpu_idle)
    {
        EmitX87Wait(instruction, first_mask);
        jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
        jit_ldxi_us(DR_T1, DR_T0, status);
        jit_rshi_u(DR_T2, DR_T1, 11);
        jit_addi(DR_T2, DR_T2, 7);
        jit_andi(DR_T2, DR_T2, 7);
    }

    jit_lshi(DR_T4, DR_T2, 1);
    jit_movi(DR_T0, 3);
    jit_lshr(DR_T4, DR_T0, DR_T4);
    jit_comr(DR_T4, DR_T4);
    jit_andr(DR_T3, DR_T3, DR_T4);
    jit_andi(DR_T1, DR_T1, ~0x3A00);
    jit_lshi(DR_T4, DR_T2, 11);
    jit_orr(DR_T1, DR_T1, DR_T4);
    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    jit_stxi_s(status, DR_T0, DR_T1);
    jit_stxi_s(tag, DR_T0, DR_T3);
    EmitX87Address(DR_T4, DR_T0, DR_T2);
    jit_stxi(significand, DR_T4, DR_X0);

    if (k_dynarec_x87_host)
        EmitX87HostMark(DR_T4, DR_T0, DR_T1);
    else
        jit_stxi_s(exponent, DR_T4, DR_X1);

    jit_movi(DR_T1, (jit_word_t)(((c.opcode & 7) << 8) | c.modrm));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, opcode), DR_T0, DR_T1);
    jit_ldxi_us(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_CS].selector));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, instruction_selector), DR_T0, DR_T1);
    jit_movi(DR_T1, (jit_word_t)c.start_eip);
    jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, instruction_offset), DR_T0, DR_T1);
    jit_ldxi_us(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[segment].selector));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, operand_selector), DR_T0, DR_T1);
    LoadTemp(DR_T1, 0);
    jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, operand_offset), DR_T0, DR_T1);
    jit_patch_at(jit_jmpi(), done);
    jit_link(slow);

    if (m_i586)
        EmitX87Wait(instruction, first_mask);

    EmitX87DirectCall(instruction, segment, 1);
    jit_link(done);
}

bool DynarecEmitter::IsX87Store(const I386::InstructionContext& c) const
{
    if (!k_dynarec_x87_moves || !c.memory_operand || (c.reg != 2 && c.reg != 3) || (c.opcode != 0xD9 && c.opcode != 0xDD))
        return false;

    if (m_i586)
        return true;

    u32 fewest = 0;
    u32 most = 0;
    m_cpu->GetEscapeClocks(c, fewest, most);
    return fewest == most;
}

void DynarecEmitter::EmitX87Store(Instruction& instruction, u32 first_mask)
{
    const I386::InstructionContext& c = instruction.context;
    intptr_t state = X87::GetStateOffset();
    intptr_t status = state + (intptr_t)offsetof(X87::X87_State, status);
    intptr_t tag = state + (intptr_t)offsetof(X87::X87_State, tag);
    intptr_t significand = (intptr_t)offsetof(X87::X87_Register, significand);
    intptr_t exponent = (intptr_t)offsetof(X87::X87_Register, sign_exponent);
    bool wide = c.opcode == 0xDD;
    int mantissa_bits = wide ? 52 : 23;
    jit_word_t bias = wide ? 16383 - 1023 : 16383 - 127;
    jit_word_t largest = wide ? 2046 : 254;
    bool slow_store = m_slow_ok && !wide;
    m_slow_store = slow_store;
    u8 segment = EmitEscapeOperand(instruction, wide ? 8 : 4, DYNAREC_WRITE);
    m_slow_store = false;
    jit_node* slow = jit_forward();
    jit_node* slow_host = slow_store ? jit_forward() : NULL;
    jit_node* done = jit_forward();

    StoreTemp(3, DR_T0);
    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    jit_ldxi_us(DR_T1, DR_T0, status);
    jit_rshi_u(DR_T2, DR_T1, 11);
    jit_andi(DR_T2, DR_T2, 7);
    jit_ldxi_us(DR_T3, DR_T0, tag);
    jit_lshi(DR_T4, DR_T2, 1);
    jit_rshr_u(DR_T4, DR_T3, DR_T4);
    jit_andi(DR_T4, DR_T4, 3);
    jit_patch_at(jit_beqi(DR_T4, 3), slow);
    EmitX87Address(DR_T4, DR_T0, DR_T2);
    jit_ldxi(DR_X0, DR_T4, significand);

    if (k_dynarec_x87_host)
        EmitX87HostStore(wide, slow);
    else
    {
        jit_ldxi_us(DR_X1, DR_T4, exponent);

        jit_andi(DR_T4, DR_X1, 0x7FFF);
        jit_andi(DR_X1, DR_X1, 0x8000);
        jit_lshi(DR_X1, DR_X1, wide ? 48 : 16);
        jit_node* nonzero = jit_bnei(DR_T4, 0);
        jit_patch_at(jit_bnei(DR_X0, 0), slow);
        jit_node* zero = jit_jmpi();
        jit_patch(nonzero);
        jit_patch_at(jit_bgei(DR_X0, 0), slow);
        jit_subi(DR_T4, DR_T4, bias);
        jit_patch_at(jit_blei(DR_T4, 0), slow);
        jit_patch_at(jit_bgti(DR_T4, largest), slow);
        jit_andi(DR_T0, DR_X0, (jit_word_t)((1ULL << (63 - mantissa_bits)) - 1));
        jit_patch_at(jit_bnei(DR_T0, 0), slow);
        jit_lshi(DR_T4, DR_T4, mantissa_bits);
        jit_orr(DR_X1, DR_X1, DR_T4);
        jit_lshi(DR_X0, DR_X0, 1);
        jit_rshi_u(DR_X0, DR_X0, 64 - mantissa_bits);
        jit_orr(DR_X1, DR_X1, DR_X0);
        jit_patch(zero);
    }

    if (m_i586)
        EmitX87Wait(instruction, first_mask);

    LoadTemp(DR_T0, 3);

    if (slow_store)
        jit_patch_at(jit_beqi(DR_T0, 0), slow_host);

    if (wide)
        EmitStore64(DR_T0, DR_X1, DR_T1, DR_T2);
    else
        StoreHost(DR_T0, DR_X1, 32, DR_T1);

    EmitX87StoreState(c, segment);
    jit_patch_at(jit_jmpi(), done);
    jit_link(slow);

    if (slow_store)
    {
        LoadTemp(DR_T0, 3);
        jit_node* host = jit_bnei(DR_T0, 0);
        EmitX87SlowStore(instruction, first_mask, segment, true, done);
        jit_patch(host);
    }

    if (m_i586)
        EmitX87Wait(instruction, first_mask);

    EmitX87DirectCall(instruction, segment, 3);

    if (slow_store)
    {
        jit_patch_at(jit_jmpi(), done);
        jit_link(slow_host);
        EmitX87SlowStore(instruction, first_mask, segment, false, done);
    }

    jit_link(done);
}

void DynarecEmitter::EmitX87StoreState(const I386::InstructionContext& c, u8 segment)
{
    intptr_t state = X87::GetStateOffset();
    intptr_t status = state + (intptr_t)offsetof(X87::X87_State, status);
    intptr_t tag = state + (intptr_t)offsetof(X87::X87_State, tag);
    bool pop = c.reg == 3;

    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));

    if (m_x87_checked)
    {
        EmitX87TrackedStoreState(c, segment);
        return;
    }

    if (k_dynarec_x87_host)
    {
        jit_stxi(state + (intptr_t)offsetof(X87::X87_State, rounding_operands), DR_T0, DR_X0);
        jit_movi(DR_T1, c.opcode == 0xD9 ? (jit_word_t)X87::k_rounding_store : 0);
        jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, rounding), DR_T0, DR_T1);
    }

    jit_ldxi_us(DR_T1, DR_T0, status);
    jit_andi(DR_T1, DR_T1, ~0x0200);

    if (pop)
    {
        jit_rshi_u(DR_T2, DR_T1, 11);
        jit_andi(DR_T2, DR_T2, 7);
        jit_ldxi_us(DR_T3, DR_T0, tag);
        jit_lshi(DR_T4, DR_T2, 1);
        jit_movi(DR_X0, 3);
        jit_lshr(DR_T4, DR_X0, DR_T4);
        jit_orr(DR_T3, DR_T3, DR_T4);
        jit_stxi_s(tag, DR_T0, DR_T3);
        jit_addi(DR_T2, DR_T2, 1);
        jit_andi(DR_T2, DR_T2, 7);
        jit_andi(DR_T1, DR_T1, ~0x3800);
        jit_lshi(DR_T2, DR_T2, 11);
        jit_orr(DR_T1, DR_T1, DR_T2);
    }

    jit_stxi_s(status, DR_T0, DR_T1);
    jit_movi(DR_T1, (jit_word_t)(((c.opcode & 7) << 8) | c.modrm));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, opcode), DR_T0, DR_T1);
    jit_ldxi_us(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_CS].selector));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, instruction_selector), DR_T0, DR_T1);
    jit_movi(DR_T1, (jit_word_t)c.start_eip);
    jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, instruction_offset), DR_T0, DR_T1);
    jit_ldxi_us(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[segment].selector));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, operand_selector), DR_T0, DR_T1);
    LoadTemp(DR_T1, 0);
    jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, operand_offset), DR_T0, DR_T1);
}

void DynarecEmitter::EmitX87SlowStore(Instruction& instruction, u32 first_mask, u8 segment, bool direct, jit_node* done)
{
    const I386::InstructionContext& c = instruction.context;
    I386::DynarecSite& site = *GetSite(instruction);
    site.access = (u32)(GetBusAccessFlags(4, DYNAREC_WRITE) | (m_timed ? 0x80 : 0));
    site.first_mask = m_slow_first_mask;

    if (direct && m_i586 && !m_cpu->Is586FPUFree(c))
        EmitX87Wait(instruction, first_mask);

    if (direct)
        jit_movi(DR_T2, (jit_word_t)GetX87SlowStore());
    else
        jit_movi(DR_T2, (jit_word_t)GetSlowStore());

    jit_prepare();
    jit_pushargr(DR_CPU);

    if (direct)
        jit_pushargi((jit_word_t)GetX87Form(c));
    else
        jit_pushargr(DR_X1);

    jit_pushargi((jit_word_t)(uintptr_t)&site);
    jit_finishr(DR_T2);
    jit_retval(DR_T0);
    jit_patch_at(jit_beqi(DR_T0, 2), instruction.fallback);
    StoreTemp(2, DR_T0);

    if (direct)
        EmitX87Pointers(c, segment);
    else
        EmitX87StoreState(c, segment);

    ColdPath& cold = *AddColdPath(DYNAREC_COLD_LEAVE, NULL);
    cold.value = (u32)(m_slow_index + 1);
    cold.flags = direct ? 1 : 0;
    LoadTemp(DR_T0, 2);
    jit_patch_at(jit_bnei(DR_T0, 0), cold.entry);
    jit_patch_at(jit_jmpi(), done);
}

u32 DynarecEmitter::GetX87Form(const I386::InstructionContext& c) const
{
    return c.opcode | ((u32)c.modrm << 8) | (c.memory_operand ? 1U << 16 : 0) | (c.operand_size == 4 ? 1U << 17 : 0) |
        (m_cpu->m_state.execution_mode == I386_MODE_PROTECTED ? 1U << 18 : 0);
}

bool DynarecEmitter::EmitX87Wait(Instruction& instruction, u32 first_mask)
{
    u32 busy = 0;
    m_cpu->Get586EscapeClocks(instruction.context, busy);

    if (instruction.fpu_idle && busy == 0)
        return false;

#if __WORDSIZE == 64
    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_tsc_source));
    jit_ldr(DR_T0, DR_T0);
    jit_ldxi(DR_T1, DR_CPU, Offset(&m_cpu->m_bus_context));
    LoadU32(DR_T1, DR_T1, (intptr_t)offsetof(GT_Bus_Access_Context, synchronized_cycles));
    jit_subr(DR_T0, DR_T0, DR_T1);
    LoadU32(DR_T1, DR_CPU, Offset(&m_cpu->m_dynarec_start));
    jit_addr(DR_T0, DR_T0, DR_T1);
    LoadU32(DR_T1, DR_CPU, Offset(&m_cpu->m_dynarec_clocks));
    jit_addr(DR_T0, DR_T0, DR_T1);
    jit_addi(DR_T0, DR_T0, (jit_word_t)instruction.before - (first_mask != 0 ? 1 : 0));
    jit_ldxi(DR_T1, DR_CPU, Offset(&m_cpu->m_586_fpu_free));
    jit_node* free = busy == 0 ? jit_bler_u(DR_T1, DR_T0) : NULL;
#endif

    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargi((jit_word_t)instruction.before);
    jit_pushargi((jit_word_t)instruction.weight_before);
    jit_pushargi((jit_word_t)busy);
    jit_pushargi((jit_word_t)first_mask);
    jit_finishi((jit_pointer_t)&I386::Dynarec586Wait);

#if __WORDSIZE == 64
    if (IsValidPointer(free))
        jit_patch(free);
#endif

    return true;
}

bool DynarecEmitter::IsX87Direct(const I386::InstructionContext& c) const
{
    u8 reg = (c.modrm >> 3) & 7;
    bool arithmetic = c.opcode == 0xD8 || c.opcode == 0xDC || c.opcode == 0xDA || c.opcode == 0xDE;
    bool store = c.memory_operand && (c.opcode == 0xDB || c.opcode == 0xDF) &&
        (reg == 2 || reg == 3 || (c.opcode == 0xDF && reg == 7));
    bool compare = !c.memory_operand && c.opcode == 0xDD && c.modrm >= 0xE0 && c.modrm < 0xF0;
    bool extended = m_i586 && c.memory_operand && c.opcode == 0xDB && (reg == 5 || reg == 7);

    if (!arithmetic && !store && !compare && !extended)
        return false;

    if (m_i586)
    {
        u32 busy = 0;
        m_cpu->Get586EscapeClocks(c, busy);
        return busy == 0;
    }

    u32 fewest = 0;
    u32 most = 0;
    m_cpu->GetEscapeClocks(c, fewest, most);
    return fewest == most;
}

void DynarecEmitter::EmitX87Direct(Instruction& instruction, u32 first_mask)
{
    const I386::InstructionContext& c = instruction.context;
    u8 segment = 0;

    if (c.memory_operand)
    {
        bool write = false;
        u32 size = X87::GetMemoryOperandSize(c.opcode, c.modrm, c.operand_size == 4, write);
        segment = EmitEscapeOperand(instruction, size, write ? DYNAREC_WRITE : DYNAREC_READ);
        StoreTemp(1, DR_T0);
    }

    if (m_i586)
        EmitX87Wait(instruction, first_mask);

    if (!k_dynarec_x87_host || !IsX87HostArithmetic(c))
    {
        EmitX87DirectCall(instruction, segment, 1);
        return;
    }

    jit_node* slow = jit_forward();
    jit_node* done = jit_forward();
    EmitX87HostArithmetic(instruction, segment, slow);
    jit_patch_at(jit_jmpi(), done);
    jit_link(slow);
    EmitX87DirectCall(instruction, segment, 1);
    jit_link(done);
}

void DynarecEmitter::EmitX87HostOperand(int target, int r, u32 size, bool integer, jit_node* slow)
{
#if __WORDSIZE == 64
    if (integer)
    {
        if (size == 2)
            jit_extr_s(r, r);
        else
            jit_extr_i(r, r);

        jit_extr_d(DR_F1, r);
        jit_movr_d_w(target, DR_F1);
        return;
    }

    jit_rshi_u(DR_T2, r, size == 8 ? 52 : 23);
    jit_andi(DR_T2, DR_T2, size == 8 ? 0x7FF : 0xFF);
    jit_subi(DR_T2, DR_T2, 1);
    jit_node* normal = jit_blti_u(DR_T2, size == 8 ? 0x7FE : 0xFE);
    jit_lshi(DR_T1, r, size == 8 ? 1 : 33);
    jit_patch_at(jit_bnei(DR_T1, 0), slow);
    jit_patch(normal);

    if (size == 8)
        jit_movr(target, r);
    else
    {
        jit_movr_w_f(DR_F1, r);
        jit_extr_f_d(DR_F1, DR_F1);
        jit_movr_d_w(target, DR_F1);
    }
#else
    UNUSED(target);
    UNUSED(r);
    UNUSED(size);
    UNUSED(integer);
    UNUSED(slow);
#endif
}

void DynarecEmitter::EmitX87HostMark(int address, int base, int temp)
{
    jit_movi(temp, 0x10000);
    jit_stxi_i((intptr_t)offsetof(X87::X87_Register, sign_exponent), address, temp);
    jit_stxi_i(X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, host), base, temp);
    jit_movi(temp, 0);
    jit_stxi_i(X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, rounding), base, temp);
}

void DynarecEmitter::EmitX87HostStore(bool wide, jit_node* slow)
{
#if __WORDSIZE == 64
    jit_ldxi_us(DR_T1, DR_T4, (intptr_t)offsetof(X87::X87_Register, host));
    jit_patch_at(jit_beqi(DR_T1, 0), slow);

    if (wide)
    {
        jit_movr(DR_X1, DR_X0);
        return;
    }

    jit_rshi_u(DR_T1, DR_X0, 52);
    jit_andi(DR_T1, DR_T1, 0x7FF);
    jit_subi(DR_T1, DR_T1, 1023 - 126);
    jit_node* normal = jit_blti_u(DR_T1, 253);
    jit_lshi(DR_T1, DR_X0, 1);
    jit_patch_at(jit_bnei(DR_T1, 0), slow);
    jit_patch(normal);
    jit_andi(DR_T1, DR_X0, 0x1FFFFFFF);
    jit_node* exact = jit_beqi(DR_T1, 0);
    LoadU32(DR_T1, DR_T0, X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, control));
    jit_andi(DR_T1, DR_T1, k_dynarec_x87_mode_mask & ~0x0300);
    jit_patch_at(jit_bnei(DR_T1, k_dynarec_x87_mode), slow);
    jit_patch(exact);
    jit_movr_w_d(DR_F0, DR_X0);
    jit_extr_d_f(DR_F0, DR_F0);
    jit_movr_f_w(DR_X1, DR_F0);
    jit_extr_ui(DR_X1, DR_X1);
#else
    UNUSED(wide);
    UNUSED(slow);
#endif
}

bool DynarecEmitter::IsX87HostArithmetic(const I386::InstructionContext& c) const
{
    int operation = (c.modrm >> 3) & 7;

    return (operation == 0 || operation == 1 || operation == 4 || operation == 5) &&
        (c.opcode == 0xD8 || c.opcode == 0xDC || (c.opcode == 0xDE && !c.memory_operand));
}

bool DynarecEmitter::IsX87HostDivision(const I386::InstructionContext& c) const
{
    return ((c.modrm >> 3) & 7) >= 6 &&
        (c.opcode == 0xD8 || c.opcode == 0xDC || (c.opcode == 0xDE && !c.memory_operand));
}

void DynarecEmitter::EmitX87HostArithmetic(Instruction& instruction, u8 segment, jit_node* slow)
{
#if __WORDSIZE == 64
    const I386::InstructionContext& c = instruction.context;
    intptr_t state = X87::GetStateOffset();
    intptr_t operands = state + (intptr_t)offsetof(X87::X87_State, rounding_operands);
    intptr_t mark = (intptr_t)offsetof(X87::X87_Register, host);
    int operation = (c.modrm >> 3) & 7;

    if (!c.memory_operand && c.opcode != 0xD8 && operation >= 4)
        operation ^= 1;

    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    LoadU32(DR_T3, DR_T0, state + (intptr_t)offsetof(X87::X87_State, control));
    jit_andi(DR_T1, DR_T3, k_dynarec_x87_mode_mask);
    jit_patch_at(jit_bnei(DR_T1, k_dynarec_x87_mode | m_x87_rounding), slow);
    jit_rshi_u(DR_T2, DR_T3, 27);
    jit_andi(DR_T2, DR_T2, 7);
    jit_ldxi_us(DR_T3, DR_T0, state + (intptr_t)offsetof(X87::X87_State, tag));
    EmitX87Tag(DR_T3, DR_T2, false, slow);
    EmitX87Address(DR_T1, DR_T0, DR_T2);
    jit_ldxi_us(DR_T4, DR_T1, mark);
    jit_patch_at(jit_beqi(DR_T4, 0), slow);
    jit_ldxi(DR_X0, DR_T1, 0);

    if (c.memory_operand)
    {
        u32 size = c.opcode == 0xDC ? 8 : 4;
        StoreTemp(2, DR_T1);
        LoadTemp(DR_T3, 1);

        if (size == 8)
            EmitLoad64(DR_T4, DR_T3, DR_T1);
        else
            LoadHost(DR_T4, DR_T3, 32);

        EmitX87HostOperand(DR_X1, DR_T4, size, false, slow);
        LoadTemp(DR_T4, 2);
    }
    else
    {
        jit_addi(DR_T4, DR_T2, c.modrm & 7);
        jit_andi(DR_T4, DR_T4, 7);
        StoreTemp(2, DR_X0);
        EmitX87Tag(DR_T3, DR_T4, false, slow);
        LoadTemp(DR_X0, 2);
        EmitX87Address(DR_T4, DR_T0, DR_T4);
        jit_ldxi_us(DR_X1, DR_T4, mark);
        jit_patch_at(jit_beqi(DR_X1, 0), slow);

        if (c.opcode == 0xD8)
        {
            jit_ldxi(DR_X1, DR_T4, 0);
            jit_movr(DR_T4, DR_T1);
        }
        else
        {
            jit_movr(DR_X1, DR_X0);
            jit_ldxi(DR_X0, DR_T4, 0);
        }
    }

    jit_movr_w_d(DR_F0, operation == 5 ? DR_X1 : DR_X0);
    jit_movr_w_d(DR_F1, operation == 5 ? DR_X0 : DR_X1);

    if (operation == 0)
        jit_addr_d(DR_F0, DR_F0, DR_F1);
    else if (operation == 1)
        jit_mulr_d(DR_F0, DR_F0, DR_F1);
    else
        jit_subr_d(DR_F0, DR_F0, DR_F1);

    jit_movr_d_w(DR_T1, DR_F0);

    if (m_x87_rounding != k_dynarec_x87_double)
    {
        jit_andi(DR_T3, DR_T1, 0x1FFFFFFF);

        if (m_x87_rounding == k_dynarec_x87_single)
        {
            jit_patch_at(jit_beqi(DR_T3, 0x10000000), slow);
            jit_addi(DR_T1, DR_T1, 0x10000000);
        }
        else
        {
            jit_node* inexact = jit_bnei(DR_T3, 0);
            EmitX87HostExact(operation, slow);
            jit_patch(inexact);
        }

        jit_andi(DR_T1, DR_T1, ~(jit_word_t)0x1FFFFFFF);
        jit_movr_w_d(DR_F0, DR_T1);
    }

    jit_rshi_u(DR_T3, DR_T1, 52);
    jit_andi(DR_T3, DR_T3, 0x7FF);
    jit_subi(DR_T3, DR_T3, 2);
    jit_node* normal = jit_blei_u(DR_T3, 0x7FC);
    jit_lshi(DR_T1, DR_T1, 1);
    jit_patch_at(jit_bnei(DR_T1, 0), slow);

    if (operation == 1)
    {
        jit_lshi(DR_T1, DR_X0, 1);
        jit_node* zero = jit_beqi(DR_T1, 0);
        jit_lshi(DR_T1, DR_X1, 1);
        jit_patch_at(jit_bnei(DR_T1, 0), slow);
        jit_patch(zero);
    }
    else
    {
        jit_xorr(DR_T1, DR_X0, DR_X1);
        jit_lshi(DR_T1, DR_T1, 1);
        jit_patch_at(jit_bnei(DR_T1, 0), slow);
    }

    jit_patch(normal);
    jit_stxi_d(0, DR_T4, DR_F0);

    // Truncated results never round up, so nothing is left to settle
    if (m_x87_rounding != k_dynarec_x87_single_truncated)
    {
        jit_stxi(operands, DR_T0, DR_X0);
        jit_stxi(operands + 8, DR_T0, DR_X1);
    }

    jit_movi(DR_T1, m_x87_rounding | (operation + 1));
    jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, rounding), DR_T0, DR_T1);

    if (c.opcode == 0xDE)
    {
        jit_ldxi_us(DR_T3, DR_T0, state + (intptr_t)offsetof(X87::X87_State, tag));
        SetX87Tag(DR_T3, DR_T2, true);
        jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, tag), DR_T0, DR_T3);
        jit_ldxi_us(DR_T1, DR_T0, state + (intptr_t)offsetof(X87::X87_State, status));
        jit_andi(DR_T1, DR_T1, ~0x3800);
        jit_addi(DR_T2, DR_T2, 1);
        jit_andi(DR_T2, DR_T2, 7);
        jit_lshi(DR_T2, DR_T2, 11);
        jit_orr(DR_T1, DR_T1, DR_T2);
        jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, status), DR_T0, DR_T1);
    }

    EmitX87Pointers(c, segment);
#else
    UNUSED(instruction);
    UNUSED(segment);
    UNUSED(slow);
#endif
}

void DynarecEmitter::EmitX87HostExact(int operation, jit_node* slow)
{
#if __WORDSIZE == 64
    if (operation == 1)
    {
        jit_orr(DR_T3, DR_X0, DR_X1);
        jit_andi(DR_T3, DR_T3, 0x1FFFFFFF);
        jit_patch_at(jit_bnei(DR_T3, 0), slow);
        return;
    }

    int first = operation == 5 ? DR_X1 : DR_X0;
    int second = operation == 5 ? DR_X0 : DR_X1;

    jit_movr_w_d(DR_F1, first);
    jit_subr_d(DR_F1, DR_F1, DR_F0);
    jit_movr_d_w(DR_T3, DR_F1);
    jit_xorr(DR_T3, DR_T3, second);
    jit_lshi(DR_T3, DR_T3, 1);
    jit_patch_at(jit_bnei(DR_T3, 0), slow);
    jit_movr_w_d(DR_F1, second);

    if (operation == 0)
        jit_subr_d(DR_F1, DR_F1, DR_F0);
    else
        jit_addr_d(DR_F1, DR_F1, DR_F0);

    jit_movr_d_w(DR_T3, DR_F1);
    jit_xorr(DR_T3, DR_T3, first);
    jit_lshi(DR_T3, DR_T3, 1);
    jit_patch_at(jit_bnei(DR_T3, 0), slow);
#else
    UNUSED(operation);
    UNUSED(slow);
#endif
}

void DynarecEmitter::EmitX87DirectCall(Instruction& instruction, u8 segment, int host)
{
    const I386::InstructionContext& c = instruction.context;
    EmitX87Pointers(c, segment);

    if (c.memory_operand)
        LoadTemp(DR_T1, host);
    else
        jit_movi(DR_T1, 0);

    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargr(DR_T1);
    jit_pushargi((jit_word_t)GetX87Form(c));
    jit_finishi((jit_pointer_t)&I386::DynarecX87Direct);
}

void DynarecEmitter::EmitX87Pointers(const I386::InstructionContext& c, u8 segment)
{
    intptr_t state = X87::GetStateOffset();

    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    jit_movi(DR_T1, (jit_word_t)(((c.opcode & 7) << 8) | c.modrm));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, opcode), DR_T0, DR_T1);
    jit_ldxi_us(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_CS].selector));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, instruction_selector), DR_T0, DR_T1);
    jit_movi(DR_T1, (jit_word_t)c.start_eip);
    jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, instruction_offset), DR_T0, DR_T1);

    if (c.memory_operand)
    {
        jit_ldxi_us(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[segment].selector));
        jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, operand_selector), DR_T0, DR_T1);
        LoadTemp(DR_T1, 0);
        jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, operand_offset), DR_T0, DR_T1);
    }
}

intptr_t DynarecEmitter::GetX87Register(int physical)
{
    return X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, registers) +
        (intptr_t)(physical * (int)sizeof(X87::X87_Register)) + (intptr_t)offsetof(X87::X87_Register, significand);
}

intptr_t DynarecEmitter::GetX87Exponent(int physical)
{
    return X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, registers) +
        (intptr_t)(physical * (int)sizeof(X87::X87_Register)) + (intptr_t)offsetof(X87::X87_Register, sign_exponent);
}

void DynarecEmitter::ForgetX87State()
{
    m_x87_checked = false;
    m_x87_top = -1;
}

// All but TOP and the selectors, where a C++ operation that may have failed goes on in the block
void DynarecEmitter::ForgetX87Registers()
{
    memset(m_x87_tags, 0, sizeof(m_x87_tags));
    memset(m_x87_doubles, 0, sizeof(m_x87_doubles));
    m_x87_c1_clear = false;
    m_x87_host_set = false;
}

bool DynarecEmitter::IsX87Tracked(const I386::InstructionContext& c) const
{
    return m_x87_tracked && m_x87_top >= 0 && ((IsX87Move(c) && c.opcode != 0xDF) || IsX87Load(c) || IsX87Store(c) ||
        (IsX87Direct(c) && IsX87HostArithmetic(c)) ||
        (!m_x87_extended && IsX87HostDivision(c) && (m_i586 || IsX87Direct(c))));
}

// What the instruction does to the known state when EmitX87Tracked doesn't take it
void DynarecEmitter::UpdateX87State(const Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    bool native = instruction.kind == DYNAREC_NATIVE;

    if (m_x87_top < 0)
        return;

    if (c.two_byte)
    {
        if (I386::IsMMX(c.opcode2) || c.opcode2 == 0xAE)
            ForgetX87State();

        if (!native || c.opcode2 == 0xA1 || c.opcode2 == 0xA9 || c.opcode2 == 0xB2 || c.opcode2 == 0xB4 || c.opcode2 == 0xB5)
            m_x87_segment = -1;

        return;
    }

    if (c.opcode < 0xD8 || c.opcode > 0xDF)
    {
        if (!native || c.opcode == 0x07 || c.opcode == 0x17 || c.opcode == 0x1F || c.opcode == 0x8E || c.opcode == 0xC4 ||
            c.opcode == 0xC5)
            m_x87_segment = -1;

        return;
    }

    if (native && IsX87Tracked(c))
        return;

    int reg = (c.modrm >> 3) & 7;
    int i = c.modrm & 7;
    bool memory = c.memory_operand;
    int write = -1;
    int pops = 0;
    bool known = native;

    if (memory)
    {
        if (c.opcode == 0xD8 || c.opcode == 0xDC || c.opcode == 0xDA || c.opcode == 0xDE)
        {
            write = reg == 2 || reg == 3 ? -1 : 0;
            pops = reg == 3 ? 1 : 0;
        }
        else if (c.opcode == 0xDB || c.opcode == 0xDF)
        {
            known = known && (reg == 2 || reg == 3 || reg == 7);
            pops = reg == 2 ? 0 : 1;
        }
        else
            known = false;
    }
    else if (c.opcode == 0xD8)
    {
        write = reg == 2 || reg == 3 ? -1 : 0;
        pops = reg == 3 ? 1 : 0;
    }
    else if (c.opcode == 0xDC && reg != 2 && reg != 3)
        write = i;
    else if (c.opcode == 0xDE && reg != 2 && reg != 3)
    {
        write = i;
        pops = 1;
    }
    else if (c.opcode == 0xDE && c.modrm == 0xD9)
        pops = 2;
    else if (c.opcode == 0xDD && c.modrm >= 0xE0 && c.modrm < 0xF0)
        pops = c.modrm >= 0xE8 ? 1 : 0;
    else if (c.opcode == 0xD9 && (c.modrm == 0xE4 || c.modrm == 0xE5))
        pops = 0;
    else if (c.opcode == 0xD9 && (c.modrm == 0xFA || c.modrm == 0xFC))
        write = 0;
    else if (!(c.opcode == 0xDF && c.modrm == 0xE0))
        known = false;

    if (!known)
    {
        ForgetX87State();
        return;
    }

    if (write >= 0)
    {
        m_x87_tags[(m_x87_top + write) & 7] = DYNAREC_X87_VALID;
        m_x87_doubles[(m_x87_top + write) & 7] = false;
    }

    for (; pops > 0; pops--)
    {
        m_x87_tags[m_x87_top] = DYNAREC_X87_EMPTY;
        m_x87_top = (m_x87_top + 1) & 7;
    }

    m_x87_c1_clear = false;
    m_x87_host_set = false;
    m_x87_cs_set = false;
    m_x87_segment = -1;
}

void DynarecEmitter::CheckX87Tag(int physical, bool empty, jit_node* fallback)
{
    if (m_x87_tags[physical] == (empty ? DYNAREC_X87_EMPTY : DYNAREC_X87_VALID))
        return;

    if (m_x87_deferred && m_x87_tags[physical] != DYNAREC_X87_UNKNOWN)
    {
        jit_patch_at(jit_jmpi(), fallback);
        return;
    }

    jit_word_t mask = 3 << (physical * 2);
    jit_ldxi_us(DR_T1, DR_T0, X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, tag));
    jit_andi(DR_T1, DR_T1, mask);

    if (empty)
        jit_patch_at(jit_bnei(DR_T1, mask), fallback);
    else
        jit_patch_at(jit_beqi(DR_T1, mask), fallback);

    m_x87_tags[physical] = empty ? DYNAREC_X87_EMPTY : DYNAREC_X87_VALID;
}

void DynarecEmitter::CheckX87Double(int physical, jit_node* slow)
{
    CheckX87Tag(physical, false, slow);

    if (m_x87_doubles[physical])
        return;

    jit_ldxi_us(DR_T1, DR_T0, GetX87Exponent(physical) + (intptr_t)offsetof(X87::X87_Register, host) -
        (intptr_t)offsetof(X87::X87_Register, sign_exponent));
    jit_patch_at(jit_beqi(DR_T1, 0), slow);
    m_x87_doubles[physical] = true;
}

void DynarecEmitter::StoreX87Double(int physical)
{
    if (m_x87_doubles[physical] && m_x87_host_set)
        return;

    jit_movi(DR_T1, 0x10000);

    if (!m_x87_doubles[physical])
        jit_stxi_i(GetX87Exponent(physical), DR_T0, DR_T1);

    if (!m_x87_host_set)
        jit_stxi_i(X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, host), DR_T0, DR_T1);

    m_x87_doubles[physical] = true;
    m_x87_host_set = true;
}

void DynarecEmitter::EmitX87StatusAndTag(const I386::InstructionContext& c, int top, int valid, int empty,
    bool clear)
{
    intptr_t state = X87::GetStateOffset();
    intptr_t status = state + (intptr_t)offsetof(X87::X87_State, status);
    intptr_t tag = state + (intptr_t)offsetof(X87::X87_State, tag);

    if (top != m_x87_top || clear)
    {
        jit_ldxi_us(DR_T1, DR_T0, status);
        jit_andi(DR_T1, DR_T1, ~(jit_word_t)((top != m_x87_top ? 0x3800 : 0) | (clear ? 0x0200 : 0)));

        if (top != m_x87_top && top != 0)
            jit_ori(DR_T1, DR_T1, top << 11);

        jit_stxi_s(status, DR_T0, DR_T1);
    }

    if (clear)
    {
        jit_movi(DR_T1, 0);
        jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, rounding), DR_T0, DR_T1);
    }

    bool fill = valid >= 0 && m_x87_tags[valid] != DYNAREC_X87_VALID;

    if (fill || empty >= 0)
    {
        jit_ldxi_us(DR_T1, DR_T0, tag);

        if (fill)
            jit_andi(DR_T1, DR_T1, ~(jit_word_t)(3 << (valid * 2)));

        if (empty >= 0)
            jit_ori(DR_T1, DR_T1, 3 << (empty * 2));

        jit_stxi_s(tag, DR_T0, DR_T1);
    }

    jit_movi(DR_T1, (jit_word_t)(((c.opcode & 7) << 8) | c.modrm));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, opcode), DR_T0, DR_T1);
    jit_movi(DR_T1, (jit_word_t)c.start_eip);
    jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, instruction_offset), DR_T0, DR_T1);
}

// The state after the instruction, with the x87 in T0. Clobbers T1
void DynarecEmitter::EmitX87State(const I386::InstructionContext& c, int segment, int top, int valid, int empty,
    bool rounding)
{
    intptr_t state = X87::GetStateOffset();
    bool clear = !rounding && !m_x87_c1_clear;

    if (m_x87_deferred)
        DeferX87State(c, top, valid, empty, clear);
    else
        EmitX87StatusAndTag(c, top, valid, empty, clear);

    if (!m_x87_cs_set)
    {
        jit_ldxi_us(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_CS].selector));
        jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, instruction_selector), DR_T0, DR_T1);
    }

    if (segment < 0)
        return;

    if (m_x87_segment != segment)
    {
        jit_ldxi_us(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[segment].selector));
        jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, operand_selector), DR_T0, DR_T1);
    }

    LoadTemp(DR_T1, 0);
    jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, operand_offset), DR_T0, DR_T1);
}

void DynarecEmitter::DeferX87State(const I386::InstructionContext& c, int top, int valid, int empty, bool clear)
{
    if (top != m_x87_top)
        m_x87_pending.top = top;

    if (clear)
    {
        m_x87_pending.c1 = true;
        jit_movi(DR_T1, 0);
        jit_stxi_i(X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, rounding), DR_T0, DR_T1);
    }

    if (valid >= 0)
    {
        m_x87_pending.full |= (u16)(3 << (valid * 2));
        m_x87_pending.empty &= (u16)~(3 << (valid * 2));
    }

    if (empty >= 0)
    {
        m_x87_pending.empty |= (u16)(3 << (empty * 2));
        m_x87_pending.full &= (u16)~(3 << (empty * 2));
    }

    m_x87_pending.pointers = true;
    m_x87_pending.opcode = (u16)(((c.opcode & 7) << 8) | c.modrm);
    m_x87_pending.eip = c.start_eip;
}

bool DynarecEmitter::IsX87Pending(const X87Pending& pending)
{
    return pending.top >= 0 || pending.c1 || pending.pointers || pending.full != 0 || pending.empty != 0;
}

void DynarecEmitter::ResetX87Pending()
{
    memset(&m_x87_pending, 0, sizeof(m_x87_pending));
    m_x87_pending.top = -1;
}

bool DynarecEmitter::NeedsX87State(const Instruction& instruction) const
{
    const I386::InstructionContext& c = instruction.context;

    if (instruction.kind != DYNAREC_NATIVE || instruction.ends_block)
        return true;

    if (c.two_byte)
        return I386::IsMMX(c.opcode2) || c.opcode2 == 0xAE;

    return c.opcode >= 0xD8 && c.opcode <= 0xDF && !IsX87Tracked(c);
}

void DynarecEmitter::EmitX87Pending(const X87Pending& pending)
{
    if (!IsX87Pending(pending))
        return;

    intptr_t state = X87::GetStateOffset();
    intptr_t status = state + (intptr_t)offsetof(X87::X87_State, status);
    intptr_t tag = state + (intptr_t)offsetof(X87::X87_State, tag);

    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));

    if (pending.top >= 0 || pending.c1)
    {
        jit_ldxi_us(DR_T1, DR_T0, status);
        jit_andi(DR_T1, DR_T1, ~(jit_word_t)((pending.top >= 0 ? 0x3800 : 0) | (pending.c1 ? 0x0200 : 0)));

        if (pending.top > 0)
            jit_ori(DR_T1, DR_T1, pending.top << 11);

        jit_stxi_s(status, DR_T0, DR_T1);
    }

    if (pending.full != 0 || pending.empty != 0)
    {
        jit_ldxi_us(DR_T1, DR_T0, tag);

        if (pending.full != 0)
            jit_andi(DR_T1, DR_T1, ~(jit_word_t)pending.full);

        if (pending.empty != 0)
            jit_ori(DR_T1, DR_T1, pending.empty);

        jit_stxi_s(tag, DR_T0, DR_T1);
    }

    if (pending.pointers)
    {
        jit_movi(DR_T1, pending.opcode);
        jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, opcode), DR_T0, DR_T1);
        jit_movi(DR_T1, (jit_word_t)pending.eip);
        jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, instruction_offset), DR_T0, DR_T1);
    }
}

void DynarecEmitter::SetX87State(int segment, int top, int valid, int empty, bool rounding)
{
    if (valid >= 0)
        m_x87_tags[valid] = DYNAREC_X87_VALID;

    if (empty >= 0)
        m_x87_tags[empty] = DYNAREC_X87_EMPTY;

    m_x87_top = top;
    m_x87_c1_clear = !rounding;
    m_x87_cs_set = true;

    if (segment >= 0)
        m_x87_segment = segment;
}

// Past a C++ operation the known state may not hold: the block ends after the instruction
void DynarecEmitter::ExitX87Slow(Instruction& instruction)
{
    if (!m_slow_ok)
        EmitShadowEnd();

    EmitMaterialize(m_slow_index + 1);
    StoreEIP(instruction.context.next_eip);
    Exit(m_slow_index + 1, instruction.before + instruction.clocks, k_dynarec_exit_end,
        m_timed ? &instruction.bus_after : NULL);
}

void DynarecEmitter::EmitX87Tracked(Instruction& instruction, u32 first_mask)
{
    const I386::InstructionContext& c = instruction.context;

    if (!instruction.x87_ready)
    {
        LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_state.cr0));
        jit_andi(DR_T0, DR_T0, 0x0C);
        jit_patch_at(jit_bnei(DR_T0, 0), instruction.fallback);
    }

    if (!m_x87_checked)
    {
        jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
        LoadU32(DR_T1, DR_T0, X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, control));
        jit_andi(DR_T1, DR_T1, k_dynarec_x87_mode_mask | k_dynarec_x87_top_mask);
        ColdPath& rotate = *AddColdPath(DYNAREC_COLD_X87_ROTATE, instruction.fallback);
        rotate.flags = (uintptr_t)m_x87_mode | ((uintptr_t)m_x87_top << 27);
        jit_patch_at(jit_bnei(DR_T1, (jit_word_t)rotate.flags), rotate.entry);
        rotate.resume = jit_label();
        ForgetX87Registers();
        m_x87_checked = true;
        m_x87_cs_set = false;
        m_x87_segment = -1;
    }

    if (IsX87Move(c))
        EmitX87TrackedMove(instruction);
    else if (IsX87Load(c))
        EmitX87TrackedLoad(instruction, first_mask);
    else if (IsX87Store(c))
        EmitX87TrackedStore(instruction, first_mask);
    else
        EmitX87TrackedArithmetic(instruction, first_mask);
}

// Both operands of an arithmetic instruction as integers. X1 already holds one from memory
void DynarecEmitter::LoadX87Operands(int target, int source)
{
    jit_ldxi(DR_X0, DR_T0, GetX87Register(target));

    if (source >= 0)
        jit_ldxi(DR_X1, DR_T0, GetX87Register(source));
}

void DynarecEmitter::EmitX87TrackedMove(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    jit_node* fallback = instruction.fallback;
    int first = m_x87_top;
    int other = (m_x87_top + (c.modrm & 7)) & 7;
    int top = m_x87_top;
    int valid = -1;
    int empty = -1;

    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));

    if (c.opcode == 0xD9 && c.modrm < 0xC8)
    {
        // FLD ST(i)
        top = (m_x87_top + 7) & 7;
        valid = top;
        CheckX87Tag(other, false, fallback);
        CheckX87Tag(top, true, fallback);
        jit_ldxi(DR_T1, DR_T0, GetX87Register(other));
        jit_stxi(GetX87Register(top), DR_T0, DR_T1);
    }
    else if (c.opcode == 0xD9 && c.modrm < 0xD0)
    {
        // FXCH
        CheckX87Tag(other, false, fallback);
        CheckX87Tag(first, false, fallback);
        jit_ldxi(DR_T1, DR_T0, GetX87Register(first));
        jit_ldxi(DR_T2, DR_T0, GetX87Register(other));
        jit_stxi(GetX87Register(first), DR_T0, DR_T2);
        jit_stxi(GetX87Register(other), DR_T0, DR_T1);

        if (!m_x87_doubles[first] || !m_x87_doubles[other])
        {
            LoadU32(DR_T1, DR_T0, GetX87Exponent(first));
            LoadU32(DR_T2, DR_T0, GetX87Exponent(other));
            jit_stxi_i(GetX87Exponent(first), DR_T0, DR_T2);
            jit_stxi_i(GetX87Exponent(other), DR_T0, DR_T1);
            bool mark = m_x87_doubles[first];
            m_x87_doubles[first] = m_x87_doubles[other];
            m_x87_doubles[other] = mark;
        }
    }
    else if (c.opcode == 0xDD)
    {
        // FST and FSTP ST(i)
        CheckX87Tag(first, false, fallback);

        if (other != first)
        {
            valid = other;
            jit_ldxi(DR_T1, DR_T0, GetX87Register(first));
            jit_stxi(GetX87Register(other), DR_T0, DR_T1);
        }

        if (c.modrm >= 0xD8)
        {
            empty = first;
            top = (m_x87_top + 1) & 7;
        }
    }
    else if (c.modrm == 0xE0 || c.modrm == 0xE1)
    {
        // FCHS and FABS
        CheckX87Double(first, fallback);
        jit_ldxi(DR_T1, DR_T0, GetX87Register(first));

        if (c.modrm == 0xE0)
            jit_xori(DR_T1, DR_T1, (jit_word_t)0x8000000000000000ULL);
        else
            jit_andi(DR_T1, DR_T1, (jit_word_t)0x7FFFFFFFFFFFFFFFLL);

        jit_stxi(GetX87Register(first), DR_T0, DR_T1);
    }
    else
    {
        // FLD1 and FLDZ
        top = (m_x87_top + 7) & 7;
        valid = top;
        CheckX87Tag(top, true, fallback);
        jit_movi(DR_T1, c.modrm == 0xE8 ? (jit_word_t)0x3FF0000000000000ULL : 0);
        jit_stxi(GetX87Register(top), DR_T0, DR_T1);
        StoreX87Double(top);
    }

    // The copies take their source's format
    int source = c.opcode == 0xD9 && c.modrm < 0xC8 ? other : c.opcode == 0xDD && valid >= 0 ? first : -1;

    if (source >= 0 && m_x87_doubles[source])
        StoreX87Double(valid);
    else if (source >= 0)
    {
        LoadU32(DR_T1, DR_T0, GetX87Exponent(source));
        jit_stxi_i(GetX87Exponent(valid), DR_T0, DR_T1);
        m_x87_doubles[valid] = false;
    }

    EmitX87State(c, -1, top, valid, empty, false);
    SetX87State(-1, top, valid, empty, false);
}

void DynarecEmitter::EmitX87TrackedLoad(Instruction& instruction, u32 first_mask)
{
#if __WORDSIZE == 64
    const I386::InstructionContext& c = instruction.context;
    bool integer = c.opcode == 0xDB || c.opcode == 0xDF;
    u32 size = c.opcode == 0xDD ? 8 : c.opcode == 0xDF ? 2 : 4;
    u8 segment = EmitEscapeOperand(instruction, size, DYNAREC_READ);
    int top = (m_x87_top + 7) & 7;
    bool can_fail = !integer || m_x87_tags[top] != DYNAREC_X87_EMPTY;
    jit_node* slow = can_fail ? jit_forward() : NULL;

    if (can_fail && size != 8)
        StoreTemp(1, DR_T0);

    if (size == 8)
        EmitLoad64(DR_T4, DR_T0, DR_T1);
    else
        LoadHost(DR_T4, DR_T0, (int)size * 8);

    EmitX87HostOperand(DR_X0, DR_T4, size, integer, slow);
    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    CheckX87Tag(top, true, slow);

    if (m_i586 && !instruction.fpu_idle)
    {
        EmitX87Wait(instruction, first_mask);
        jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    }

    jit_stxi(GetX87Register(top), DR_T0, DR_X0);
    StoreX87Double(top);
    EmitX87State(c, segment, top, top, -1, false);

    if (can_fail)
    {
        jit_node* done = jit_forward();
        jit_patch_at(jit_jmpi(), done);
        jit_link(slow);
        EmitX87Pending(instruction.x87_before);

        if (m_i586)
            EmitX87Wait(instruction, first_mask);

        EmitX87DirectCall(instruction, segment, 1);
        ExitX87Slow(instruction);
        jit_link(done);
    }

    SetX87State(segment, top, top, -1, false);
#else
    UNUSED(instruction);
    UNUSED(first_mask);
#endif
}

void DynarecEmitter::EmitX87TrackedStoreState(const I386::InstructionContext& c, u8 segment)
{
    intptr_t state = X87::GetStateOffset();
    bool pop = c.reg == 3;
    bool rounding = c.opcode == 0xD9 && m_x87_rounding != k_dynarec_x87_single_truncated;

    if (rounding)
    {
        jit_stxi(state + (intptr_t)offsetof(X87::X87_State, rounding_operands), DR_T0, DR_X0);
        jit_movi(DR_T1, (jit_word_t)X87::k_rounding_store);
        jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, rounding), DR_T0, DR_T1);
    }

    EmitX87State(c, segment, pop ? (m_x87_top + 1) & 7 : m_x87_top, -1, pop ? m_x87_top : -1, rounding);
}

void DynarecEmitter::EmitX87TrackedStore(Instruction& instruction, u32 first_mask)
{
#if __WORDSIZE == 64
    const I386::InstructionContext& c = instruction.context;
    bool wide = c.opcode == 0xDD;
    bool pop = c.reg == 3;
    bool slow_store = m_slow_ok && !wide;
    m_slow_store = slow_store;
    u8 segment = EmitEscapeOperand(instruction, wide ? 8 : 4, DYNAREC_WRITE);
    m_slow_store = false;
    jit_node* slow = jit_forward();
    jit_node* slow_host = slow_store ? jit_forward() : NULL;
    jit_node* done = jit_forward();

    StoreTemp(3, DR_T0);
    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    CheckX87Double(m_x87_top, slow);
    jit_ldxi(DR_X0, DR_T0, GetX87Register(m_x87_top));

    if (wide)
        jit_movr(DR_X1, DR_X0);
    else
    {
        jit_rshi_u(DR_T1, DR_X0, 52);
        jit_andi(DR_T1, DR_T1, 0x7FF);
        jit_subi(DR_T1, DR_T1, 1023 - 126);
        jit_node* normal = jit_blti_u(DR_T1, 253);
        jit_lshi(DR_T1, DR_X0, 1);
        jit_patch_at(jit_bnei(DR_T1, 0), slow);
        jit_patch(normal);

        if (m_x87_rounding == k_dynarec_x87_single_truncated)
        {
            jit_andi(DR_T1, DR_X0, 0x1FFFFFFF);
            jit_patch_at(jit_bnei(DR_T1, 0), slow);
        }

        jit_movr_w_d(DR_F0, DR_X0);
        jit_extr_d_f(DR_F0, DR_F0);
        jit_movr_f_w(DR_X1, DR_F0);
        jit_extr_ui(DR_X1, DR_X1);
    }

    if (m_i586)
        EmitX87Wait(instruction, first_mask);

    LoadTemp(DR_T0, 3);

    if (slow_store)
        jit_patch_at(jit_beqi(DR_T0, 0), slow_host);

    if (wide)
        EmitStore64(DR_T0, DR_X1, DR_T1, DR_T2);
    else
        StoreHost(DR_T0, DR_X1, 32, DR_T1);

    EmitX87StoreState(c, segment);
    jit_patch_at(jit_jmpi(), done);
    jit_link(slow);
    EmitX87Pending(instruction.x87_before);
    jit_node* left = jit_forward();

    if (slow_store)
    {
        LoadTemp(DR_T0, 3);
        jit_node* host = jit_bnei(DR_T0, 0);
        EmitX87SlowStore(instruction, first_mask, segment, true, left);
        jit_patch(host);
    }

    if (m_i586)
        EmitX87Wait(instruction, first_mask);

    EmitX87DirectCall(instruction, segment, 3);
    jit_link(left);

    if (m_x87_extended)
        jit_patch_at(jit_jmpi(), done);
    else
        ExitX87Slow(instruction);

    if (slow_store)
    {
        jit_link(slow_host);
        EmitX87SlowStore(instruction, first_mask, segment, false, done);
    }

    jit_link(done);
    SetX87State(segment, pop ? (m_x87_top + 1) & 7 : m_x87_top, -1, pop ? m_x87_top : -1,
        !wide && m_x87_rounding != k_dynarec_x87_single_truncated);

    if (m_x87_extended)
        ForgetX87Registers();
#else
    UNUSED(instruction);
    UNUSED(first_mask);
#endif
}

void DynarecEmitter::EmitX87TrackedArithmetic(Instruction& instruction, u32 first_mask)
{
#if __WORDSIZE == 64
    const I386::InstructionContext& c = instruction.context;
    intptr_t state = X87::GetStateOffset();
    intptr_t operands = state + (intptr_t)offsetof(X87::X87_State, rounding_operands);
    int operation = (c.modrm >> 3) & 7;
    int other = (m_x87_top + (c.modrm & 7)) & 7;
    int target = c.memory_operand || c.opcode == 0xD8 ? m_x87_top : other;
    int source = c.memory_operand ? -1 : target == other ? m_x87_top : other;
    bool truncated = m_x87_rounding == k_dynarec_x87_single_truncated;
    bool rounding = !truncated && !m_x87_extended;
    int segment = -1;

    if (!c.memory_operand && c.opcode != 0xD8 && operation >= 4)
        operation ^= 1;

    if (c.memory_operand)
    {
        segment = EmitEscapeOperand(instruction, c.opcode == 0xDC ? 8 : 4, DYNAREC_READ);
        StoreTemp(1, DR_T0);
    }

    bool waited = m_i586 && EmitX87Wait(instruction, first_mask);
    jit_node* slow = jit_forward();
    jit_node* exact = jit_forward();
    jit_node* rounded = jit_forward();
    jit_node* zero = jit_forward();
    jit_node* store = jit_forward();
    jit_node* done = jit_forward();

    if (c.memory_operand)
    {
        if (waited)
            LoadTemp(DR_T0, 1);

        if (c.opcode == 0xDC)
            EmitLoad64(DR_T4, DR_T0, DR_T1);
        else
            LoadHost(DR_T4, DR_T0, 32);

        EmitX87HostOperand(DR_X1, DR_T4, c.opcode == 0xDC ? 8 : 4, false, slow);
    }

    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    CheckX87Double(target, slow);

    if (source >= 0)
        CheckX87Double(source, slow);

    if (!truncated)
        LoadX87Operands(target, source);

    // The target of a reversed operation goes second, F0 is always the first source too
    bool reversed = operation == 5 || operation == 7;
    int second = reversed ? DR_F0 : DR_F1;

    if (source >= 0)
        jit_ldxi_d(second, DR_T0, GetX87Register(source));
    else if (reversed || c.opcode == 0xDC)
        jit_movr_w_d(second, DR_X1);

    jit_ldxi_d(reversed ? DR_F1 : DR_F0, DR_T0, GetX87Register(target));

    if (operation == 0)
        jit_addr_d(DR_F0, DR_F0, DR_F1);
    else if (operation == 1)
        jit_mulr_d(DR_F0, DR_F0, DR_F1);
    else if (operation >= 6)
        jit_divr_d(DR_F0, DR_F0, DR_F1);
    else
        jit_subr_d(DR_F0, DR_F0, DR_F1);

    jit_movr_d_w(DR_T1, DR_F0);

    if (m_x87_extended)
        EmitX87HostExact(operation, slow);
    else if (m_x87_rounding != k_dynarec_x87_double)
    {
        jit_andi(DR_T3, DR_T1, 0x1FFFFFFF);

        if (truncated)
            jit_patch_at(jit_beqi(DR_T3, 0), operation >= 6 ? slow : exact);
        else
        {
            jit_patch_at(jit_beqi(DR_T3, 0x10000000), slow);
            jit_addi(DR_T1, DR_T1, 0x10000000);
        }

        jit_andi(DR_T1, DR_T1, ~(jit_word_t)0x1FFFFFFF);
    }

    jit_link(rounded);
    jit_rshi_u(DR_T3, DR_T1, 52);
    jit_andi(DR_T3, DR_T3, 0x7FF);
    jit_subi(DR_T3, DR_T3, 2);
    jit_patch_at(jit_bgti_u(DR_T3, 0x7FC), zero);
    jit_link(store);
    jit_stxi(GetX87Register(target), DR_T0, DR_T1);

    if (rounding)
    {
        jit_stxi(operands, DR_T0, operation == 7 ? DR_X1 : DR_X0);
        jit_stxi(operands + 8, DR_T0, operation == 7 ? DR_X0 : DR_X1);
        jit_movi(DR_T1, m_x87_rounding | (MIN(operation, 6) + 1));
        jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, rounding), DR_T0, DR_T1);
    }

    int top = c.opcode == 0xDE ? (m_x87_top + 1) & 7 : m_x87_top;
    int empty = c.opcode == 0xDE ? m_x87_top : -1;
    EmitX87State(c, segment, top, -1, empty, rounding);
    jit_patch_at(jit_jmpi(), done);

    if (truncated)
    {
        jit_link(exact);
        LoadX87Operands(target, source);
        EmitX87HostExact(operation, slow);
        jit_patch_at(jit_jmpi(), rounded);
    }

    // A zero is right from a zero factor or from equal terms
    jit_link(zero);

    if (operation >= 6)
        jit_patch_at(jit_jmpi(), slow);

    jit_lshi(DR_T3, DR_T1, 1);
    jit_patch_at(jit_bnei(DR_T3, 0), slow);

    if (truncated)
        LoadX87Operands(target, source);

    if (operation == 1)
    {
        jit_lshi(DR_T3, DR_X0, 1);
        jit_patch_at(jit_beqi(DR_T3, 0), store);
        jit_lshi(DR_T3, DR_X1, 1);
    }
    else
    {
        jit_xorr(DR_T3, DR_X0, DR_X1);
        jit_lshi(DR_T3, DR_T3, 1);
    }

    jit_patch_at(jit_beqi(DR_T3, 0), store);
    jit_link(slow);
    EmitX87Pending(instruction.x87_before);
    EmitX87DirectCall(instruction, segment < 0 ? 0 : (u8)segment, 1);

    if (!m_x87_extended)
        ExitX87Slow(instruction);

    jit_link(done);
    SetX87State(segment, top, -1, empty, rounding);

    if (m_x87_extended)
        ForgetX87Registers();
#else
    UNUSED(instruction);
    UNUSED(first_mask);
#endif
}

// FLD ST(i), FXCH, FST and FSTP ST(i), FCHS, FABS, FLD1, FLDZ and FNSTSW AX: no arithmetic, so compiled on the x87's
// state as X87::Execute runs them
bool DynarecEmitter::IsX87Move(const I386::InstructionContext& c) const
{
    u8 modrm = c.modrm;

    if (!k_dynarec_x87_moves || c.memory_operand)
        return false;

    if (c.opcode == 0xD9)
        return modrm < 0xD0 || modrm == 0xE0 || modrm == 0xE1 || modrm == 0xE8 || modrm == 0xEE;

    if (c.opcode == 0xDD)
        return modrm >= 0xD0 && modrm < 0xE0;

    return c.opcode == 0xDF && modrm == 0xE0;
}

// FLDCW as X87::ExecuteMemory loads it, where the new mask leaves no exception flag unmasked: one that would becomes an
// error pending, which the interpreter signals
void DynarecEmitter::EmitLoadControlWord(Instruction& instruction)
{
    intptr_t state = X87::GetStateOffset();
    intptr_t control = state + (intptr_t)offsetof(X87::X87_State, control);
    intptr_t status = state + (intptr_t)offsetof(X87::X87_State, status);

    u8 segment = EmitEffectiveOffset(DR_T0, DR_T1, instruction);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, 2, DYNAREC_READ, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, 2, instruction.fallback);
    LoadHost(DR_T3, DR_T0, 16);
    jit_ldxi(DR_T4, DR_CPU, Offset(&m_cpu->m_x87));
    jit_ldxi_us(DR_T2, DR_T4, status);
    jit_andi(DR_T2, DR_T2, 0x3F);
    jit_orr(DR_T2, DR_T2, DR_T3);
    jit_xorr(DR_T2, DR_T2, DR_T3);
    jit_andi(DR_T2, DR_T2, 0x3F);
    jit_patch_at(jit_bnei(DR_T2, 0), instruction.fallback);

    Emit486FirstAGI(DR_T2);
    EmitBusPiece(DR_T0, DR_T1, DR_T2, 2, DYNAREC_READ);
    jit_andi(DR_T3, DR_T3, (jit_word_t)(u16)~0xE0C0);
    jit_ori(DR_T3, DR_T3, 0x0040);
    jit_stxi_s(control, DR_T4, DR_T3);
    jit_ldxi_us(DR_T2, DR_T4, status);
    jit_andi(DR_T2, DR_T2, (jit_word_t)(u16)~0x8080);
    jit_stxi_s(status, DR_T4, DR_T2);
}

// FLDENV, FLDCW, FNSTENV, FRSTOR and FNSAVE, FNCLEX and FNINIT: the control or status word written whole
bool DynarecEmitter::IsX87Control(const I386::InstructionContext& c) const
{
    if (c.memory_operand)
        return (c.opcode == 0xD9 || c.opcode == 0xDD) && c.reg >= 4 && c.reg <= 6;

    return c.opcode == 0xDB && c.reg == 4;
}

void DynarecEmitter::EmitWait(Instruction& instruction)
{
    if (m_x87_checked)
        return;

    LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_state.cr0));
    jit_andi(DR_T0, DR_T0, 0x0A);
    jit_patch_at(jit_beqi(DR_T0, 0x0A), instruction.fallback);

    if (!IsValidPointer(m_cpu->m_x87))
        return;

    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    jit_ldxi_us(DR_T0, DR_T0, X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, status));
    jit_andi(DR_T0, DR_T0, 0x0080);
    jit_patch_at(jit_bnei(DR_T0, 0), instruction.fallback);
}

// Every x87 exception masked and none pending, so no native raises one, calls the error callback or skips a store. T0
// holds the x87 and T1 its status word after it
void DynarecEmitter::EmitX87Ready(jit_node* fallback)
{
    intptr_t state = X87::GetStateOffset();

    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    jit_ldxi_us(DR_T1, DR_T0, state + (intptr_t)offsetof(X87::X87_State, control));
    jit_andi(DR_T1, DR_T1, 0x3F);
    jit_patch_at(jit_bnei(DR_T1, 0x3F), fallback);
    jit_ldxi_us(DR_T1, DR_T0, state + (intptr_t)offsetof(X87::X87_State, status));
    jit_andi(DR_T2, DR_T1, 0x0080);
    jit_patch_at(jit_bnei(DR_T2, 0), fallback);
}

// Past EmitX87Ready: T0 holds the x87, T1 its status word, T2 TOP and T3 the tag word. A stack fault goes to the
// interpreter
void DynarecEmitter::EmitX87Move(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    u8 modrm = c.modrm;
    int i = modrm & 7;
    intptr_t state = X87::GetStateOffset();
    intptr_t status = state + (intptr_t)offsetof(X87::X87_State, status);
    intptr_t tag = state + (intptr_t)offsetof(X87::X87_State, tag);
    jit_node* fallback = instruction.fallback;

    // FNSTSW AX, a control form: no pointers, no C1
    if (c.opcode == 0xDF)
    {
        if (k_dynarec_x87_host)
        {
            jit_ldxi_i(DR_T2, DR_T0, state + (intptr_t)offsetof(X87::X87_State, rounding));
            jit_node* settled = jit_beqi(DR_T2, 0);
            jit_prepare();
            jit_pushargr(DR_CPU);
            jit_finishi((jit_pointer_t)&I386::DynarecX87Settle);
            jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
            jit_ldxi_us(DR_T1, DR_T0, status);
            jit_patch(settled);
            LoadU32(DR_T2, DR_T0, state + (intptr_t)offsetof(X87::X87_State, rotation));
            jit_lshi(DR_T2, DR_T2, 11);
            jit_addr(DR_T2, DR_T2, DR_T1);
            jit_andi(DR_T2, DR_T2, 0x3800);
            jit_andi(DR_T1, DR_T1, ~0x3800);
            jit_orr(DR_T1, DR_T1, DR_T2);
        }

        StoreRegister(I386_REG_EAX, 16, DR_T1);
        return;
    }

    jit_rshi_u(DR_T2, DR_T1, 11);
    jit_andi(DR_T2, DR_T2, 7);
    jit_ldxi_us(DR_T3, DR_T0, tag);

    bool push = c.opcode == 0xD9 && (modrm < 0xC8 || modrm == 0xE8 || modrm == 0xEE);
    bool pop = c.opcode == 0xDD && modrm >= 0xD8;

    // The registers it reads must hold a value, and a push needs ST(7) empty
    if (!(c.opcode == 0xD9 && (modrm == 0xE8 || modrm == 0xEE)))
    {
        int read = c.opcode == 0xD9 && modrm < 0xD0 ? i : 0;
        jit_addi(DR_T4, DR_T2, read);
        jit_andi(DR_T4, DR_T4, 7);
        EmitX87Tag(DR_T3, DR_T4, false, fallback);

        if (c.opcode == 0xD9 && modrm >= 0xC8 && modrm < 0xD0)
            EmitX87Tag(DR_T3, DR_T2, false, fallback);
    }

    if (push)
    {
        jit_addi(DR_T4, DR_T2, 7);
        jit_andi(DR_T4, DR_T4, 7);
        EmitX87Tag(DR_T3, DR_T4, true, fallback);
    }

    // Nothing falls back from here. C1 clears, TOP moves on a push or a pop
    jit_andi(DR_T1, DR_T1, push || pop ? ~0x3A00 : ~0x0200);

    if (c.opcode == 0xD9 && modrm < 0xC8)
    {
        // FLD ST(i): ST(i) by the old TOP into the new ST(0)
        jit_addi(DR_T4, DR_T2, i);
        jit_andi(DR_T4, DR_T4, 7);
        jit_addi(DR_T2, DR_T2, 7);
        jit_andi(DR_T2, DR_T2, 7);
        SetX87Tag(DR_T3, DR_T2, false);
        EmitX87Address(DR_X0, DR_T0, DR_T4);
        EmitX87Address(DR_X1, DR_T0, DR_T2);
    }
    else if (c.opcode == 0xD9 && modrm < 0xD0)
    {
        // FXCH
        jit_addi(DR_T4, DR_T2, i);
        jit_andi(DR_T4, DR_T4, 7);
        SetX87Tag(DR_T3, DR_T2, false);
        SetX87Tag(DR_T3, DR_T4, false);
        EmitX87Address(DR_X0, DR_T0, DR_T2);
        EmitX87Address(DR_X1, DR_T0, DR_T4);
    }
    else if (c.opcode == 0xDD)
    {
        // FST and FSTP ST(i): ST(0) into ST(i), then the pop empties ST(0)
        jit_addi(DR_T4, DR_T2, i);
        jit_andi(DR_T4, DR_T4, 7);
        SetX87Tag(DR_T3, DR_T4, false);

        if (pop)
            SetX87Tag(DR_T3, DR_T2, true);

        EmitX87Address(DR_X0, DR_T0, DR_T2);
        EmitX87Address(DR_X1, DR_T0, DR_T4);

        if (pop)
        {
            jit_addi(DR_T2, DR_T2, 1);
            jit_andi(DR_T2, DR_T2, 7);
        }
    }
    else if (modrm == 0xE0 || modrm == 0xE1)
    {
        // FCHS and FABS
        SetX87Tag(DR_T3, DR_T2, false);
        EmitX87Address(DR_X0, DR_T0, DR_T2);
    }
    else
    {
        // FLD1 and FLDZ
        jit_addi(DR_T2, DR_T2, 7);
        jit_andi(DR_T2, DR_T2, 7);
        SetX87Tag(DR_T3, DR_T2, false);
        EmitX87Address(DR_X1, DR_T0, DR_T2);
    }

    if (push || pop)
    {
        jit_lshi(DR_T4, DR_T2, 11);
        jit_orr(DR_T1, DR_T1, DR_T4);
    }

    jit_stxi_s(status, DR_T0, DR_T1);
    jit_stxi_s(tag, DR_T0, DR_T3);

    intptr_t significand = (intptr_t)offsetof(X87::X87_Register, significand);
    intptr_t exponent = (intptr_t)offsetof(X87::X87_Register, sign_exponent);

    if (c.opcode == 0xD9 && modrm >= 0xC8 && modrm < 0xD0)
    {
        jit_ldxi(DR_T1, DR_X0, significand);
        jit_ldxi(DR_T2, DR_X1, significand);
        jit_stxi(significand, DR_X0, DR_T2);
        jit_stxi(significand, DR_X1, DR_T1);
        LoadX87Exponent(DR_T1, DR_X0);
        LoadX87Exponent(DR_T2, DR_X1);
        StoreX87Exponent(DR_X0, DR_T2);
        StoreX87Exponent(DR_X1, DR_T1);
    }
    else if (c.opcode == 0xDD || (c.opcode == 0xD9 && modrm < 0xC8))
    {
        jit_ldxi(DR_T1, DR_X0, significand);
        jit_stxi(significand, DR_X1, DR_T1);
        LoadX87Exponent(DR_T1, DR_X0);
        StoreX87Exponent(DR_X1, DR_T1);
    }
    else if (modrm == 0xE0 || modrm == 0xE1)
    {
        if (k_dynarec_x87_host)
        {
            jit_ldxi_us(DR_T1, DR_X0, (intptr_t)offsetof(X87::X87_Register, host));
            jit_lshi(DR_T1, DR_T1, 63);
            jit_ldxi(DR_T2, DR_X0, significand);

            if (modrm == 0xE1)
                jit_andr(DR_T1, DR_T1, DR_T2);

            jit_xorr(DR_T2, DR_T2, DR_T1);
            jit_stxi(significand, DR_X0, DR_T2);
        }

        LoadX87Exponent(DR_T1, DR_X0);

        if (modrm == 0xE0)
            jit_xori(DR_T1, DR_T1, 0x8000);
        else
            jit_andi(DR_T1, DR_T1, ~0x8000);

        StoreX87Exponent(DR_X0, DR_T1);
    }
    else if (k_dynarec_x87_host)
    {
        jit_movi(DR_T1, modrm == 0xE8 ? (jit_word_t)0x3FF0000000000000ULL : 0);
        jit_stxi(significand, DR_X1, DR_T1);
        EmitX87HostMark(DR_X1, DR_T0, DR_T1);
    }
    else
    {
        jit_movi(DR_T1, modrm == 0xE8 ? (jit_word_t)0x8000000000000000ULL : 0);
        jit_stxi(significand, DR_X1, DR_T1);
        jit_movi(DR_T1, modrm == 0xE8 ? 0x3FFF : 0);
        jit_stxi_s(exponent, DR_X1, DR_T1);
    }

    if (k_dynarec_x87_host)
    {
        jit_movi(DR_T1, 0);
        jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, rounding), DR_T0, DR_T1);
    }

    // X87::UpdatePointers
    jit_movi(DR_T1, (jit_word_t)(((c.opcode & 7) << 8) | modrm));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, opcode), DR_T0, DR_T1);
    jit_ldxi_us(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_CS].selector));
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, instruction_selector), DR_T0, DR_T1);
    jit_movi(DR_T1, (jit_word_t)c.start_eip);
    jit_stxi_i(state + (intptr_t)offsetof(X87::X87_State, instruction_offset), DR_T0, DR_T1);
}

// Branches to fallback unless the physical register's tag is, or isn't, empty. Clobbers X0 and X1
void DynarecEmitter::EmitX87Tag(int tag, int physical, bool empty, jit_node* fallback)
{
    jit_lshi(DR_X0, physical, 1);
    jit_movi(DR_X1, 3);
    jit_lshr(DR_X1, DR_X1, DR_X0);
    jit_andr(DR_X0, tag, DR_X1);

    if (empty)
        jit_patch_at(jit_bner(DR_X0, DR_X1), fallback);
    else
        jit_patch_at(jit_beqr(DR_X0, DR_X1), fallback);
}

// The physical register's tag as X87::Write leaves it, or empty as X87::Pop does. Clobbers X0 and X1
void DynarecEmitter::SetX87Tag(int tag, int physical, bool empty)
{
    jit_lshi(DR_X0, physical, 1);
    jit_movi(DR_X1, 3);
    jit_lshr(DR_X1, DR_X1, DR_X0);

    if (empty)
        jit_orr(tag, tag, DR_X1);
    else
    {
        jit_comr(DR_X1, DR_X1);
        jit_andr(tag, tag, DR_X1);
    }
}

void DynarecEmitter::LoadX87Exponent(int r, int address)
{
    if (k_dynarec_x87_host)
        LoadU32(r, address, (intptr_t)offsetof(X87::X87_Register, sign_exponent));
    else
        jit_ldxi_us(r, address, (intptr_t)offsetof(X87::X87_Register, sign_exponent));
}

void DynarecEmitter::StoreX87Exponent(int address, int r)
{
    if (k_dynarec_x87_host)
        jit_stxi_i((intptr_t)offsetof(X87::X87_Register, sign_exponent), address, r);
    else
        jit_stxi_s((intptr_t)offsetof(X87::X87_Register, sign_exponent), address, r);
}

void DynarecEmitter::EmitX87Address(int r, int base, int physical)
{
    intptr_t registers = X87::GetStateOffset() + (intptr_t)offsetof(X87::X87_State, registers);

    if (sizeof(X87::X87_Register) == 16)
        jit_lshi(r, physical, 4);
    else
        jit_muli(r, physical, (jit_word_t)sizeof(X87::X87_Register));

    jit_addr(r, r, base);
    jit_addi(r, r, registers);
}

void DynarecEmitter::EmitMMX(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    intptr_t state = X87::GetStateOffset();
    intptr_t status = state + (intptr_t)offsetof(X87::X87_State, status);
    intptr_t registers = state + (intptr_t)offsetof(X87::X87_State, registers);
    intptr_t significand = (intptr_t)offsetof(X87::X87_Register, significand);
    intptr_t exponent = (intptr_t)offsetof(X87::X87_Register, sign_exponent);
    u8 operation = I386::GetMMXOperation(c);
    bool immediate = operation != c.opcode2;
    bool empty = operation == k_mmx_emms;
    bool store = operation == k_mmx_movd_store || operation == k_mmx_movq_store;
    bool move = operation == k_mmx_movd_load || operation == k_mmx_movq_load;
    bool wide = I386::GetMMXOperandSize(operation) == 8;
    int destination = immediate || store ? c.rm : c.reg;
    intptr_t source = registers + (intptr_t)(c.rm * sizeof(X87::X87_Register));
    intptr_t target = registers + (intptr_t)(destination * sizeof(X87::X87_Register));

    if (store)
        source = registers + (intptr_t)(c.reg * sizeof(X87::X87_Register));

    if (k_dynarec_x87_host && !m_x87_synchronized)
    {
        jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
        jit_ldxi_i(DR_T0, DR_T0, state + (intptr_t)offsetof(X87::X87_State, host));
        jit_node* synchronized = jit_beqi(DR_T0, 0);
        jit_prepare();
        jit_pushargr(DR_CPU);
        jit_finishi((jit_pointer_t)&I386::DynarecX87Synchronize);
        jit_patch(synchronized);
        m_x87_synchronized = true;
    }

    LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_state.cr0));
    jit_andi(DR_T0, DR_T0, 0x0C);
    jit_patch_at(jit_bnei(DR_T0, 0), instruction.fallback);
    jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    jit_ldxi_us(DR_T1, DR_T0, status);
    jit_andi(DR_T1, DR_T1, 0x0080);
    jit_patch_at(jit_bnei(DR_T1, 0), instruction.fallback);

    if (c.memory_operand)
    {
        EmitEscapeOperand(instruction, wide ? 8 : 4, store ? DYNAREC_WRITE : DYNAREC_READ);

        if (store)
        {
            jit_ldxi(DR_T1, DR_CPU, Offset(&m_cpu->m_x87));
            jit_ldxi(DR_X1, DR_T1, source + significand);

            if (wide)
                EmitStore64(DR_T0, DR_X1, DR_T1, DR_T2);
            else
                StoreHost(DR_T0, DR_X1, 32, DR_T1);
        }
        else if (wide)
            EmitLoad64(DR_X1, DR_T0, DR_T1);
        else
            LoadHost(DR_X1, DR_T0, 32);

        jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
    }
    else if (immediate)
        jit_movi(DR_X1, (jit_word_t)c.immediate);
    else if (operation == k_mmx_movd_load)
        LoadRegister(DR_X1, c.rm, 32);
    else if (!empty)
        jit_ldxi(DR_X1, DR_T0, source + significand);

    if (store && !c.memory_operand && !wide)
        StoreRegister(c.rm, 32, DR_X1);

    jit_ldxi_us(DR_T1, DR_T0, status);
    jit_andi(DR_T1, DR_T1, ~0x3800);
    jit_stxi_s(status, DR_T0, DR_T1);
    jit_movi(DR_T1, empty ? 0xFFFF : 0);
    jit_stxi_s(state + (intptr_t)offsetof(X87::X87_State, tag), DR_T0, DR_T1);

    if (empty || (store && (c.memory_operand || !wide)))
        return;

    if (immediate && (operation == k_mmx_shift_right || operation == k_mmx_shift_left))
    {
        jit_ldxi(DR_X1, DR_T0, target + significand);

        if (c.immediate > 63)
            jit_movi(DR_X1, 0);
        else if (operation == k_mmx_shift_right)
            jit_rshi_u(DR_X1, DR_X1, (jit_word_t)c.immediate);
        else
            jit_lshi(DR_X1, DR_X1, (jit_word_t)c.immediate);
    }
    else if (!store && !move)
    {
        jit_ldxi(DR_T2, DR_T0, target + significand);

        switch (operation)
        {
            case k_mmx_and:
                jit_andr(DR_X1, DR_X1, DR_T2);
                break;
            case k_mmx_and_not:
                jit_comr(DR_T2, DR_T2);
                jit_andr(DR_X1, DR_X1, DR_T2);
                break;
            case k_mmx_or:
                jit_orr(DR_X1, DR_X1, DR_T2);
                break;
            case k_mmx_xor:
                jit_xorr(DR_X1, DR_X1, DR_T2);
                break;
            default:
                jit_prepare();
                jit_pushargr(DR_T2);
                jit_pushargr(DR_X1);
                jit_finishi((jit_pointer_t)I386::GetMMXFunction(operation));
                jit_retval(DR_X1);
                jit_ldxi(DR_T0, DR_CPU, Offset(&m_cpu->m_x87));
                break;
        }
    }

    jit_stxi(target + significand, DR_T0, DR_X1);
    jit_movi(DR_T1, 0xFFFF);
    jit_stxi_s(target + exponent, DR_T0, DR_T1);
}

// CL for D2, D3 and the odd double shifts, the live immediate for C0, C1 and the even ones, masked to 5 bits
void DynarecEmitter::LoadShiftCount(int r, const Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;

    if (c.two_byte ? (c.opcode2 & 1) != 0 : c.opcode == 0xD2 || c.opcode == 0xD3)
        LoadRegister(r, I386_REG_ECX, 8);
    else
        EmitImmediate(r, instruction, c.immediate & 0xFF, 8, false);

    jit_andi(r, r, 0x1F);
}

// MUL, IMUL r/m, IMUL r,r/m and IMUL r,r/m,imm through DynarecMultiply, form as it takes it
void DynarecEmitter::EmitMultiply(Instruction& instruction, int width, u32 form, u32 multiplier)
{
    const I386::InstructionContext& c = instruction.context;

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, width, DYNAREC_READ);
        LoadHost(DR_T1, DR_T0, width);
    }
    else
        LoadRegister(DR_T1, c.rm, width);

    jit_movi(DR_T2, m_i486 ? (jit_word_t)(uintptr_t)&I386::DynarecMultiply<true> :
        (jit_word_t)(uintptr_t)&I386::DynarecMultiply<false>);
    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargr(DR_T1);
    jit_pushargi((jit_word_t)multiplier);
    jit_pushargi((jit_word_t)(form | (u32)width));
    jit_finishr(DR_T2);
}

// DIV and IDIV: the divisor read without counting, the interpreter for a divide that faults or loops, then the 486
// extras and the access counted past that last fallback, as EmitReturn does, and the divide
void DynarecEmitter::EmitDivide(Instruction& instruction, int width)
{
    const I386::InstructionContext& c = instruction.context;
    u32 form = (u32)width | (c.reg == 7 ? 0x100 : 0);
    u32 size = (u32)width / 8;
    u32 first_mask = m_i486 ? m_first_mask : 0;

    if (c.memory_operand)
    {
        u8 segment = EmitEffectiveOffset(DR_T0, DR_T1, instruction);
        EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, size, DYNAREC_READ, instruction.fallback, false);
        jit_movr(DR_T3, DR_T0);
        jit_stxi_i(Offset(&m_cpu->m_dynarec_slow_linear), DR_CPU, DR_T1);
        LoadHost(DR_T4, DR_T0, width);
    }
    else
        LoadRegister(DR_T4, c.rm, width);

    jit_movi(DR_T2, (jit_word_t)(uintptr_t)&I386::DynarecDivideSlow);
    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargr(DR_T4);
    jit_pushargi((jit_word_t)form);
    jit_finishr(DR_T2);
    jit_retval(DR_T0);
    jit_patch_at(jit_bnei(DR_T0, 0), instruction.fallback);

    if (m_i486)
        Emit486FirstAGI(DR_T2);

    if (c.memory_operand)
    {
        LoadU32(DR_T1, DR_CPU, Offset(&m_cpu->m_dynarec_slow_linear));

        if (m_i486)
            Emit486Misaligned(DR_T1, DR_T2, size, DYNAREC_READ);

        if (m_timed)
            EmitBusAccess(DR_T3, DR_T1, DR_T2, DR_T0, size, DYNAREC_READ, instruction.fallback, first_mask);
    }

    jit_movi(DR_T2, (jit_word_t)(uintptr_t)&I386::DynarecDivide);
    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargr(DR_T4);
    jit_pushargi((jit_word_t)form);
    jit_finishr(DR_T2);
}

void DynarecEmitter::EmitMove(Instruction& instruction, int width, bool load)
{
    const I386::InstructionContext& c = instruction.context;

    if (!c.memory_operand)
    {
        LoadRegister(DR_T0, load ? c.rm : c.reg, width);
        StoreRegister(load ? c.reg : c.rm, width, DR_T0);
        return;
    }

    m_slow_store = m_slow_ok && !load;
    EmitOperandAddress(instruction, width, load ? DYNAREC_READ : DYNAREC_WRITE);

    if (load)
    {
        LoadHost(DR_T1, DR_T0, width);
        StoreRegister(c.reg, width, DR_T1);
    }
    else
    {
        LoadRegister(DR_T1, c.reg, width);
        StoreOrSlow(instruction, width);
    }

    m_slow_store = false;
}

void DynarecEmitter::EmitMoveImmediate(Instruction& instruction, int width)
{
    const I386::InstructionContext& c = instruction.context;

    if (!c.memory_operand)
    {
        EmitImmediate(DR_T0, instruction, c.immediate, width, false);
        StoreRegister(c.rm, width, DR_T0);
        return;
    }

    m_slow_store = m_slow_ok;
    EmitOperandAddress(instruction, width, DYNAREC_WRITE);
    EmitImmediate(DR_T1, instruction, c.immediate, width, false);
    StoreOrSlow(instruction, width);
    m_slow_store = false;
}

void DynarecEmitter::EmitMoveOffset(Instruction& instruction, int width, bool load)
{
    const I386::InstructionContext& c = instruction.context;
    u8 segment = c.segment_override == 0xFF ? (u8)I386_SEGMENT_DS : c.segment_override;

    // The offset is the instruction's displacement for live operands
    if ((instruction.live_operands & k_live_displacement) != 0)
        LoadLiveOperand(DR_T0, instruction.host + instruction.displacement_position, instruction.displacement_size);
    else
        jit_movi(DR_T0, (jit_word_t)c.immediate);

    m_slow_store = m_slow_ok && !load;
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, (u32)width / 8, load ? DYNAREC_READ : DYNAREC_WRITE,
        instruction.fallback);

    if (load)
    {
        LoadHost(DR_T1, DR_T0, width);
        StoreRegister(I386_REG_EAX, width, DR_T1);
    }
    else
    {
        LoadRegister(DR_T1, I386_REG_EAX, width);
        StoreOrSlow(instruction, width);
    }

    m_slow_store = false;
}

void DynarecEmitter::EmitLEA(Instruction& instruction, int width)
{
    EmitEffectiveOffset(DR_T0, DR_T1, instruction);
    StoreRegister(instruction.context.reg, width, DR_T0);
}

void DynarecEmitter::EmitMOVX(Instruction& instruction, int source_width, bool sign_extend)
{
    const I386::InstructionContext& c = instruction.context;

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, source_width, DYNAREC_READ);
        LoadHost(DR_T1, DR_T0, source_width);
    }
    else
        LoadRegister(DR_T1, c.rm, source_width);

    if (sign_extend)
    {
        if (source_width == 8)
            jit_extr_c(DR_T1, DR_T1);
        else
            jit_extr_s(DR_T1, DR_T1);
    }

    StoreRegister(c.reg, c.operand_size * 8, DR_T1);
}

void DynarecEmitter::EmitExchange(Instruction& instruction, int width)
{
    const I386::InstructionContext& c = instruction.context;

    if (!c.memory_operand)
    {
        LoadRegister(DR_T1, c.rm, width);
        LoadRegister(DR_T2, c.reg, width);
        StoreRegister(c.rm, width, DR_T2);
        StoreRegister(c.reg, width, DR_T1);
        return;
    }

    EmitOperandAddress(instruction, width, DYNAREC_READ_WRITE);
    LoadHost(DR_T1, DR_T0, width);
    LoadRegister(DR_T2, c.reg, width);
    StoreHost(DR_T0, DR_T2, width, DR_T3);
    StoreRegister(c.reg, width, DR_T1);
}

void DynarecEmitter::EmitSETcc(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, 8, DYNAREC_WRITE);
        EmitCondition(DR_T1, DR_T2, c.opcode2 & 15);
        jit_str_c(DR_T0, DR_T1);
    }
    else
    {
        EmitCondition(DR_T1, DR_T2, c.opcode2 & 15);
        StoreRegister(c.rm, 8, DR_T1);
    }

    // On the 486 a true condition takes a clock more in a register and one less in memory
    if (m_i486 && !m_i586)
    {
        intptr_t clock_total = Offset(&m_cpu->m_dynarec_clocks);
        LoadU32(DR_T2, DR_CPU, clock_total);

        if (c.memory_operand)
            jit_subr(DR_T2, DR_T2, DR_T1);
        else
            jit_addr(DR_T2, DR_T2, DR_T1);

        jit_stxi_i(clock_total, DR_CPU, DR_T2);
    }
}

// ROL, ROR, SHL, SHR, SAL and SAR by a constant count, as RotateShift computes them. Shifts take counts from 1 to
// the width, rotates any count from 1 to 31
void DynarecEmitter::EmitShift(Instruction& instruction, int width, u32 count)
{
    const I386::InstructionContext& c = instruction.context;
    u8 operation = c.reg;
    u16 needed = instruction.live & instruction.defs;

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, width, DYNAREC_READ_WRITE);
        LoadHost(DR_T1, DR_T0, width);
    }
    else
        LoadRegister(DR_T1, c.rm, width);

    // T2 carry, T3 result
    if (operation <= 1)
    {
        u32 rotate = count & (width - 1);

        if (rotate == 0)
            jit_movr(DR_T3, DR_T1);
        else if (operation == 0)
        {
            jit_lshi(DR_T3, DR_T1, (jit_word_t)rotate);
            jit_rshi_u(DR_T2, DR_T1, (jit_word_t)(width - rotate));
            jit_orr(DR_T3, DR_T3, DR_T2);
            Mask(DR_T3, width);
        }
        else
        {
            jit_rshi_u(DR_T3, DR_T1, (jit_word_t)rotate);
            jit_lshi(DR_T2, DR_T1, (jit_word_t)(width - rotate));
            jit_orr(DR_T3, DR_T3, DR_T2);
            Mask(DR_T3, width);
        }

        if (operation == 0)
            jit_andi(DR_T2, DR_T3, 1);
        else
            jit_rshi_u(DR_T2, DR_T3, width - 1);
    }
    else if (operation == 5)
    {
        jit_rshi_u(DR_T2, DR_T1, (jit_word_t)(count - 1));
        jit_andi(DR_T2, DR_T2, 1);
        jit_rshi_u(DR_T3, DR_T1, (jit_word_t)count);
    }
    else if (operation == 7)
    {
        if (count < (u32)width)
        {
            jit_rshi_u(DR_T2, DR_T1, (jit_word_t)(count - 1));
            jit_andi(DR_T2, DR_T2, 1);
        }
        else
            jit_rshi_u(DR_T2, DR_T1, width - 1);

        if (width == 8)
            jit_extr_c(DR_T3, DR_T1);
        else if (width == 16)
            jit_extr_s(DR_T3, DR_T1);
#if __WORDSIZE == 64
        else
            jit_extr_i(DR_T3, DR_T1);
#else
        else
            jit_movr(DR_T3, DR_T1);
#endif

        jit_rshi(DR_T3, DR_T3, (jit_word_t)MIN(count, (u32)width - 1));
        Mask(DR_T3, width);
    }
    else
    {
        jit_rshi_u(DR_T2, DR_T1, (jit_word_t)(width - count));
        jit_andi(DR_T2, DR_T2, 1);
        jit_lshi(DR_T3, DR_T1, (jit_word_t)count);
        Mask(DR_T3, width);
    }

    if (c.memory_operand)
        StoreHost(DR_T0, DR_T3, width, DR_T4);
    else
        StoreRegister(c.rm, width, DR_T3);

    StoreFlagRecord(instruction, DR_T1);
    EmitShiftFlags(operation, width, needed);
}

// From the carry in T2 and the result in T3
void DynarecEmitter::EmitShiftFlags(int operation, int width, u16 needed)
{
    if (needed == 0)
        return;

    // T0 flags, T1 and T4 scratch. SAR clears OF, ROR and SHR take it from the two top bits of the result, ROL,
    // SHL and SAL from the top bit and the carry. Shifts set AF
    if ((needed & I386_FLAG_CF) != 0)
        jit_movr(DR_T0, DR_T2);
    else
        jit_movi(DR_T0, 0);

    if ((needed & I386_FLAG_AF) != 0)
        jit_ori(DR_T0, DR_T0, I386_FLAG_AF);

    if ((needed & I386_FLAG_OF) != 0 && operation != 7)
    {
        jit_rshi_u(DR_T1, DR_T3, width - 1);

        if (operation == 1 || operation == 5)
        {
            jit_rshi_u(DR_T4, DR_T3, width - 2);
            jit_xorr(DR_T1, DR_T1, DR_T4);
            jit_andi(DR_T1, DR_T1, 1);
        }
        else
            jit_xorr(DR_T1, DR_T1, DR_T2);

        jit_lshi(DR_T1, DR_T1, 11);
        jit_orr(DR_T0, DR_T0, DR_T1);
    }

    EmitSZP(DR_T0, DR_T1, DR_T4, DR_T3, width, needed);
    MergeFlags(DR_T0, DR_T1, needed);
}

// SHLD and SHRD by a count from 1 to the width, as OPCodes0F_DoubleShift computes them: CF is the last bit out, AF
// set, OF the top bit against CF for SHLD and against the bit below it for SHRD
void DynarecEmitter::EmitDoubleShift(Instruction& instruction, int width, u32 count)
{
    const I386::InstructionContext& c = instruction.context;
    bool right = c.opcode2 == 0xAC;
    u16 needed = instruction.live & instruction.defs;

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, width, DYNAREC_READ_WRITE);
        LoadHost(DR_T1, DR_T0, width);
    }
    else
        LoadRegister(DR_T1, c.rm, width);

    LoadRegister(DR_T2, c.reg, width);

    // T1 destination, T2 source, T3 result, T4 carry
    if (right)
    {
        jit_rshi_u(DR_T3, DR_T1, (jit_word_t)count);
        jit_lshi(DR_T4, DR_T2, (jit_word_t)(width - count));
    }
    else
    {
        jit_lshi(DR_T3, DR_T1, (jit_word_t)count);
        jit_rshi_u(DR_T4, DR_T2, (jit_word_t)(width - count));
    }

    jit_orr(DR_T3, DR_T3, DR_T4);
    Mask(DR_T3, width);
    jit_rshi_u(DR_T4, DR_T1, (jit_word_t)(right ? count - 1 : width - count));
    jit_andi(DR_T4, DR_T4, 1);

    if (c.memory_operand)
        StoreHost(DR_T0, DR_T3, width, DR_T2);
    else
        StoreRegister(c.rm, width, DR_T3);

    EmitDoubleShiftFlags(right, width, needed);
}

// Doubleword double shifts by CL or a live count, in 64-bit host registers
bool DynarecEmitter::IsDoubleShiftCount(const Instruction& instruction) const
{
#if __WORDSIZE == 64
    const I386::InstructionContext& c = instruction.context;
    return c.two_byte && (c.opcode2 & 0xF6) == 0xA4 && c.operand_size == 4;
#else
    UNUSED(instruction);
    return false;
#endif
}

void DynarecEmitter::EmitDoubleShiftCount(Instruction& instruction)
{
#if __WORDSIZE == 64
    const I386::InstructionContext& c = instruction.context;
    bool right = c.opcode2 >= 0xAC;

    LoadShiftCount(DR_T4, instruction);
    jit_patch_at(jit_beqi(DR_T4, 0), instruction.fallback);

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, 32, DYNAREC_READ_WRITE);
        LoadHost(DR_T1, DR_T0, 32);
    }
    else
        LoadRegister(DR_T1, c.rm, 32);

    LoadRegister(DR_T2, c.reg, 32);

    // T1 both operands, T3 result, T4 carry
    if (right)
    {
        jit_lshi(DR_T2, DR_T2, 32);
        jit_orr(DR_T1, DR_T1, DR_T2);
        jit_rshr_u(DR_T3, DR_T1, DR_T4);
        jit_subi(DR_T4, DR_T4, 1);
        jit_rshr_u(DR_T4, DR_T1, DR_T4);
        jit_andi(DR_T4, DR_T4, 1);
    }
    else
    {
        jit_lshi(DR_T1, DR_T1, 32);
        jit_orr(DR_T1, DR_T1, DR_T2);
        jit_subi(DR_T4, DR_T4, 1);
        jit_lshr(DR_T1, DR_T1, DR_T4);
        jit_rshi_u(DR_T4, DR_T1, 63);
        jit_rshi_u(DR_T3, DR_T1, 31);
    }

    Mask(DR_T3, 32);

    if (c.memory_operand)
        StoreHost(DR_T0, DR_T3, 32, DR_T2);
    else
        StoreRegister(c.rm, 32, DR_T3);

    EmitDoubleShiftFlags(right, 32, instruction.live & instruction.defs);
#else
    UNUSED(instruction);
#endif
}

// From the result in T3 and the carry in T4
void DynarecEmitter::EmitDoubleShiftFlags(bool right, int width, u16 needed)
{
    if (needed == 0)
        return;

    // T0 flags, T1 and T2 scratch
    if ((needed & I386_FLAG_CF) != 0)
        jit_movr(DR_T0, DR_T4);
    else
        jit_movi(DR_T0, 0);

    if ((needed & I386_FLAG_AF) != 0)
        jit_ori(DR_T0, DR_T0, I386_FLAG_AF);

    if ((needed & I386_FLAG_OF) != 0)
    {
        jit_rshi_u(DR_T1, DR_T3, width - 1);

        if (right)
        {
            jit_rshi_u(DR_T2, DR_T3, width - 2);
            jit_xorr(DR_T1, DR_T1, DR_T2);
            jit_andi(DR_T1, DR_T1, 1);
        }
        else
            jit_xorr(DR_T1, DR_T1, DR_T4);

        jit_lshi(DR_T1, DR_T1, 11);
        jit_orr(DR_T0, DR_T0, DR_T1);
    }

    EmitSZP(DR_T0, DR_T1, DR_T2, DR_T3, width, needed);
    MergeFlags(DR_T0, DR_T1, needed);
}

// StackPushSized of the value in T4, which writes store_width bits: ESP only changes after the write
void DynarecEmitter::EmitPush(Instruction& instruction, int width, int store_width)
{
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;
    intptr_t esp = RegisterOffset(I386_REG_ESP, 32);

    LoadU32(DR_T0, DR_CPU, esp);
    jit_subi(DR_T0, DR_T0, width / 8);
    Mask(DR_T0, stack32 ? 32 : 16);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, (u32)width / 8, DYNAREC_WRITE, instruction.fallback);
    StoreHost(DR_T0, DR_T4, store_width, DR_T1);
    LoadU32(DR_T0, DR_CPU, esp);
    jit_subi(DR_T0, DR_T0, width / 8);
    StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T0);
}

void DynarecEmitter::EmitPop(Instruction& instruction, int index, int width)
{
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;

    LoadRegister(DR_T0, I386_REG_ESP, stack32 ? 32 : 16);
    jit_movr(DR_T4, DR_T0);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, (u32)width / 8, DYNAREC_READ, instruction.fallback);
    LoadHost(DR_T1, DR_T0, width);
    jit_addi(DR_T4, DR_T4, width / 8);
    StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T4);
    StoreRegister(index, width, DR_T1);
}

void DynarecEmitter::EmitPushSegment(Instruction& instruction, int segment)
{
    int width = instruction.context.operand_size * 8;

    jit_ldxi_us(DR_T4, DR_CPU, Offset(&m_cpu->m_state.segments[segment].selector));
    EmitPush(instruction, width, 16);
}

// The interpreter reads 16 bits, the stack checks and the bus model take the operand size
void DynarecEmitter::EmitPopSegment(Instruction& instruction, int segment)
{
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;
    int width = instruction.context.operand_size * 8;

    LoadRegister(DR_T0, I386_REG_ESP, stack32 ? 32 : 16);
    jit_movr(DR_T4, DR_T0);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, (u32)width / 8, DYNAREC_READ, instruction.fallback);
    LoadHost(DR_T1, DR_T0, 16);
    jit_addi(DR_T4, DR_T4, width / 8);
    StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T4);
    jit_movr(DR_T4, DR_T1);
    EmitSegmentLoad(segment, DR_T4);
}

// A register takes the selector zero-extended to the operand size, memory 16 bits
void DynarecEmitter::EmitMoveFromSegment(Instruction& instruction, int width)
{
    const I386::InstructionContext& c = instruction.context;
    intptr_t selector = Offset(&m_cpu->m_state.segments[c.reg].selector);

    if (!c.memory_operand)
    {
        jit_ldxi_us(DR_T0, DR_CPU, selector);
        StoreRegister(c.rm, width, DR_T0);
        return;
    }

    EmitOperandAddress(instruction, 16, DYNAREC_WRITE);
    jit_ldxi_us(DR_T1, DR_CPU, selector);
    StoreHost(DR_T0, DR_T1, 16, DR_T2);
}

void DynarecEmitter::EmitMoveToSegment(Instruction& instruction, int index)
{
    const I386::InstructionContext& c = instruction.context;

    if (c.memory_operand)
    {
        EmitOperandAddress(instruction, 16, DYNAREC_READ);
        LoadHost(DR_T4, DR_T0, 16);
    }
    else
        LoadRegister(DR_T4, c.rm, 16);

    EmitSegmentLoad(c.reg, DR_T4);

    if (!c.memory_operand)
        EmitShadowStart(instruction, index, I386_SHADOW_STI);
}

// value in T4, the call keeps it and DR_CPU
void DynarecEmitter::EmitSegmentLoad(int segment, int value)
{
    jit_movi(DR_T3, (jit_word_t)(uintptr_t)&I386::DynarecLoadSegment);
    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_pushargi((jit_word_t)segment);
    jit_pushargr(value);
    jit_finishr(DR_T3);
}

// The shadow after its instruction's own step, one left. While an interrupt is pending in the slice the block leaves
// here, and the dispatcher counts the next step with its interrupt checks
void DynarecEmitter::EmitShadowStart(Instruction& instruction, int index, int shadow)
{
    StoreShadow(1, shadow);
    jit_ldxi_uc(DR_T0, DR_CPU, Offset(&m_cpu->m_dynarec_interrupt_pending));
    jit_node_t* none = jit_beqi(DR_T0, 0);
    EmitX87Pending(instruction.x87_after);
    EmitMaterialize(index + 1);
    StoreEIP(instruction.context.next_eip);
    Exit(index + 1, instruction.before + instruction.clocks, k_dynarec_exit_end, m_timed ? &instruction.bus_after : NULL);
    jit_patch(none);
}

// LODS and STOS of one element, as ExecuteStringElement runs it. DF steps the index down
void DynarecEmitter::EmitString(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    bool store = (c.opcode & 0xFE) == 0xAA;
    int width = (c.opcode & 1) != 0 ? c.operand_size * 8 : 8;
    int address_width = c.address_size * 8;
    int index = store ? I386_REG_EDI : I386_REG_ESI;
    u8 segment = store ? (u8)I386_SEGMENT_ES : c.segment_override == 0xFF ? (u8)I386_SEGMENT_DS : c.segment_override;

    LoadRegister(DR_T0, index, address_width);
    jit_movr(DR_T4, DR_T0);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, (u32)width / 8, store ? DYNAREC_WRITE : DYNAREC_READ,
        instruction.fallback);

    if (store)
    {
        LoadRegister(DR_T1, I386_REG_EAX, width);
        StoreHost(DR_T0, DR_T1, width, DR_T2);
    }
    else
    {
        LoadHost(DR_T1, DR_T0, width);
        StoreRegister(I386_REG_EAX, width, DR_T1);
    }

    jit_movr(DR_T1, DR_T4);
    EmitStringStep(index, address_width, width / 8);
}

// The index in T1 steps by delta, down with DF. T0 is scratch
void DynarecEmitter::EmitStringStep(int index, int address_width, int delta)
{
    u32 shift = delta == 1 ? 1 : delta == 2 ? 2 : 3;

    LoadU32(DR_T0, DR_CPU, Offset(&m_cpu->m_state.eflags));
    jit_andi(DR_T0, DR_T0, I386_FLAG_DF);
    jit_nei(DR_T0, DR_T0, 0);
    jit_lshi(DR_T0, DR_T0, (jit_word_t)shift);
    jit_addi(DR_T1, DR_T1, delta);
    jit_subr(DR_T1, DR_T1, DR_T0);
    StoreRegister(index, address_width, DR_T1);
}

void DynarecEmitter::EmitInterruptFlag(Instruction& instruction, int index)
{
    intptr_t eflags = Offset(&m_cpu->m_state.eflags);

    LoadU32(DR_T0, DR_CPU, eflags);

    if (IsValidPointer(instruction.fallback))
    {
        jit_rshi_u(DR_T1, DR_T0, 12);
        jit_andi(DR_T1, DR_T1, 3);
        jit_ldxi_uc(DR_T2, DR_CPU, Offset(&m_cpu->m_state.current_privilege_level));
        jit_patch_at(jit_bgtr_u(DR_T2, DR_T1), instruction.fallback);
    }

    if (instruction.context.opcode == 0xFA)
        jit_andi(DR_T0, DR_T0, (jit_word_t)(u32)~I386_FLAG_IF);
    else
        jit_ori(DR_T0, DR_T0, I386_FLAG_IF);

    jit_stxi_i(eflags, DR_CPU, DR_T0);

    if (instruction.context.opcode == 0xFB)
        EmitShadowStart(instruction, index, I386_SHADOW_STI);
}

// Natives with several accesses check them all before they count or change anything, and each must take EmitBusDram's
// path, so none falls back once the first is counted. Their rows change at most twice, as ComputeBusBounds bounds
void DynarecEmitter::EmitBusCheck(int host, int linear, int t, u32 size, jit_node* fallback)
{
    if (!m_timed)
        return;

    jit_ldxi(t, DR_CPU, Offset(&m_cpu->m_dynarec_ram));
    jit_subr(t, host, t);
    jit_patch_at(jit_bgei_u(t, (jit_word_t)(m_cpu->m_dynarec_page_count << 12)), fallback);

    if (!m_cpu->m_bus.dram_free && size > 1)
    {
        jit_andi(t, linear, (jit_word_t)(size - 1));
        jit_patch_at(jit_bnei(t, 0), fallback);
    }
}

// One access of such a native: its misaligned 486 clocks and its DRAM time. Clobbers host and linear
void DynarecEmitter::EmitBusPiece(int host, int linear, int t, u32 size, int access)
{
    if (m_i486)
        Emit486Misaligned(linear, t, size, access);

    if (m_timed && !m_cpu->m_bus.dram_free)
    {
        jit_ldxi(t, DR_CPU, Offset(&m_cpu->m_dynarec_ram));
        jit_subr(t, host, t);
        EmitBusDram(t, linear, host, size, access);
    }
}

void DynarecEmitter::StoreTemp(int index, int r)
{
    jit_stxi(Offset(&m_cpu->m_dynarec_temp[index]), DR_CPU, r);
}

void DynarecEmitter::LoadTemp(int r, int index)
{
    jit_ldxi(r, DR_CPU, Offset(&m_cpu->m_dynarec_temp[index]));
}

// PUSH r/m reads its operand, then pushes it
void DynarecEmitter::EmitPushRM(Instruction& instruction, int width)
{
    const I386::InstructionContext& c = instruction.context;
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;
    intptr_t esp = RegisterOffset(I386_REG_ESP, 32);
    u32 size = (u32)width / 8;

    if (!c.memory_operand)
    {
        LoadRegister(DR_T4, c.rm, width);
        EmitPush(instruction, width, width);
        return;
    }

    u8 segment = EmitEffectiveOffset(DR_T0, DR_T1, instruction);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, size, DYNAREC_READ, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);
    LoadHost(DR_T4, DR_T0, width);
    StoreTemp(0, DR_T0);
    StoreTemp(1, DR_T1);

    LoadU32(DR_T0, DR_CPU, esp);
    jit_subi(DR_T0, DR_T0, size);
    Mask(DR_T0, stack32 ? 32 : 16);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, size, DYNAREC_WRITE, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);
    StoreHost(DR_T0, DR_T4, width, DR_T2);
    StoreTemp(2, DR_T0);
    StoreTemp(3, DR_T1);

    Emit486FirstAGI(DR_T2);
    LoadTemp(DR_T0, 0);
    LoadTemp(DR_T1, 1);
    EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_READ);
    LoadTemp(DR_T0, 2);
    LoadTemp(DR_T1, 3);
    EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_WRITE);

    LoadU32(DR_T0, DR_CPU, esp);
    jit_subi(DR_T0, DR_T0, size);
    StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T0);
}

// POP r/m pops, then writes its operand, whose address doesn't use ESP
void DynarecEmitter::EmitPopRM(Instruction& instruction, int width)
{
    const I386::InstructionContext& c = instruction.context;
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;
    u32 size = (u32)width / 8;

    if (!c.memory_operand)
    {
        EmitPop(instruction, c.rm, width);
        return;
    }

    LoadRegister(DR_T0, I386_REG_ESP, stack32 ? 32 : 16);
    jit_movr(DR_T4, DR_T0);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, size, DYNAREC_READ, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);
    StoreTemp(0, DR_T0);
    StoreTemp(1, DR_T1);
    LoadHost(DR_T2, DR_T0, width);
    StoreTemp(2, DR_T2);

    u8 segment = EmitEffectiveOffset(DR_T0, DR_T1, instruction);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, size, DYNAREC_WRITE, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);
    LoadTemp(DR_T2, 2);
    StoreHost(DR_T0, DR_T2, width, DR_T3);
    StoreTemp(2, DR_T0);
    StoreTemp(3, DR_T1);

    Emit486FirstAGI(DR_T2);
    LoadTemp(DR_T0, 0);
    LoadTemp(DR_T1, 1);
    EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_READ);
    LoadTemp(DR_T0, 2);
    LoadTemp(DR_T1, 3);
    EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_WRITE);

    jit_addi(DR_T4, DR_T4, size);
    StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T4);
}

// LES, LDS, LFS and LGS: the offset, then the selector after it, in one page and without a 16-bit wrap
void DynarecEmitter::EmitLoadFarPointer(Instruction& instruction, int segment)
{
    const I386::InstructionContext& c = instruction.context;
    u32 size = c.operand_size;
    int width = (int)size * 8;

    u8 operand = EmitEffectiveOffset(DR_T0, DR_T1, instruction);

    if (c.address_size == 2)
        jit_patch_at(jit_bgti_u(DR_T0, (jit_word_t)(0xFFFF - size - 1)), instruction.fallback);

    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, operand, size + 2, DYNAREC_READ, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);
    LoadHost(DR_T4, DR_T0, width);
    StoreTemp(0, DR_T0);
    StoreTemp(1, DR_T1);
    jit_addi(DR_T2, DR_T0, size);
    LoadHost(DR_T2, DR_T2, 16);
    StoreTemp(2, DR_T2);

    Emit486FirstAGI(DR_T2);
    LoadTemp(DR_T0, 0);
    LoadTemp(DR_T1, 1);
    EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_READ);
    LoadTemp(DR_T0, 0);
    LoadTemp(DR_T1, 1);
    jit_addi(DR_T0, DR_T0, size);
    jit_addi(DR_T1, DR_T1, size);
    EmitBusPiece(DR_T0, DR_T1, DR_T2, 2, DYNAREC_READ);

    StoreRegister(c.reg, width, DR_T4);
    LoadTemp(DR_T4, 2);
    EmitSegmentLoad(segment, DR_T4);
}

// The eight stores of PUSHA in one stack check, from the new ESP up as the bus model takes them. A 16-bit stack must
// not wrap
void DynarecEmitter::EmitPushAll(Instruction& instruction)
{
    static const int k_order[8] = { I386_REG_EDI, I386_REG_ESI, I386_REG_EBP, I386_REG_ESP, I386_REG_EBX, I386_REG_EDX,
        I386_REG_ECX, I386_REG_EAX };
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;
    intptr_t esp = RegisterOffset(I386_REG_ESP, 32);
    int width = instruction.context.operand_size * 8;
    u32 size = (u32)width / 8;

    LoadU32(DR_T0, DR_CPU, esp);
    jit_subi(DR_T0, DR_T0, 8 * size);
    Mask(DR_T0, stack32 ? 32 : 16);

    if (!stack32)
        jit_patch_at(jit_bgti_u(DR_T0, (jit_word_t)(0x10000 - 8 * size)), instruction.fallback);

    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, 8 * size, DYNAREC_WRITE, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);

    for (u32 i = 0; i < 8; i++)
    {
        LoadRegister(DR_T2, k_order[i], width);
        jit_addi(DR_T3, DR_T0, (jit_word_t)i * size);
        StoreHost(DR_T3, DR_T2, width, DR_T4);
    }

    StoreTemp(0, DR_T0);
    Emit486FirstAGI(DR_T2);

    if (m_i486 && !m_i586)
    {
        intptr_t clock_total = Offset(&m_cpu->m_dynarec_clocks);
        jit_andi(DR_T2, DR_T1, (jit_word_t)(size - 1));
        jit_node_t* aligned = jit_beqi(DR_T2, 0);
        LoadU32(DR_T2, DR_CPU, clock_total);
        jit_addi(DR_T2, DR_T2, 8 * 3);
        jit_stxi_i(clock_total, DR_CPU, DR_T2);
        jit_patch(aligned);
    }

    for (u32 i = 0; i < 8 && m_timed && !m_cpu->m_bus.dram_free; i++)
    {
        LoadTemp(DR_T0, 0);
        jit_addi(DR_T0, DR_T0, (jit_word_t)i * size);
        jit_ldxi(DR_T2, DR_CPU, Offset(&m_cpu->m_dynarec_ram));
        jit_subr(DR_T2, DR_T0, DR_T2);
        EmitBusDram(DR_T2, DR_T1, DR_T3, size, DYNAREC_WRITE);
    }

    LoadU32(DR_T0, DR_CPU, esp);
    jit_subi(DR_T0, DR_T0, 8 * size);
    StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T0);
}

// POPA skips ESP, but with a 32-bit operand and a 16-bit stack takes its high half, as the interpreter does
void DynarecEmitter::EmitPopAll(Instruction& instruction)
{
    static const int k_order[8] = { I386_REG_EDI, I386_REG_ESI, I386_REG_EBP, -1, I386_REG_EBX, I386_REG_EDX,
        I386_REG_ECX, I386_REG_EAX };
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;
    int width = instruction.context.operand_size * 8;
    u32 size = (u32)width / 8;

    LoadRegister(DR_T0, I386_REG_ESP, stack32 ? 32 : 16);

    if (!stack32)
        jit_patch_at(jit_bgti_u(DR_T0, (jit_word_t)(0x10000 - 8 * size)), instruction.fallback);

    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, 8 * size, DYNAREC_READ, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);

    for (u32 i = 0; i < 8; i++)
    {
        if (k_order[i] < 0 && (width != 32 || stack32))
            continue;

        jit_addi(DR_T3, DR_T0, (jit_word_t)i * size);
        LoadHost(DR_T2, DR_T3, width);

        if (k_order[i] >= 0)
            StoreRegister(k_order[i], width, DR_T2);
        else
        {
            jit_rshi_u(DR_T2, DR_T2, 16);
            jit_stxi_s(Offset(&m_cpu->m_state.registers[I386_REG_ESP].high), DR_CPU, DR_T2);
        }
    }

    StoreTemp(0, DR_T0);
    Emit486FirstAGI(DR_T2);

    if (m_i486 && !m_i586)
    {
        intptr_t clock_total = Offset(&m_cpu->m_dynarec_clocks);
        jit_andi(DR_T2, DR_T1, (jit_word_t)(size - 1));
        jit_node_t* aligned = jit_beqi(DR_T2, 0);
        LoadU32(DR_T2, DR_CPU, clock_total);
        jit_addi(DR_T2, DR_T2, 8 * 3);
        jit_stxi_i(clock_total, DR_CPU, DR_T2);
        jit_patch(aligned);
    }

    for (u32 i = 0; i < 8 && m_timed && !m_cpu->m_bus.dram_free; i++)
    {
        LoadTemp(DR_T0, 0);
        jit_addi(DR_T0, DR_T0, (jit_word_t)i * size);
        jit_ldxi(DR_T2, DR_CPU, Offset(&m_cpu->m_dynarec_ram));
        jit_subr(DR_T2, DR_T0, DR_T2);
        EmitBusDram(DR_T2, DR_T1, DR_T3, size, DYNAREC_READ);
    }

    LoadRegister(DR_T0, I386_REG_ESP, stack32 ? 32 : 16);
    jit_addi(DR_T0, DR_T0, 8 * size);
    StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T0);
}

// MOVS of one element: the read, then the write
void DynarecEmitter::EmitMoveString(Instruction& instruction)
{
    const I386::InstructionContext& c = instruction.context;
    int width = (c.opcode & 1) != 0 ? c.operand_size * 8 : 8;
    int address_width = c.address_size * 8;
    u32 size = (u32)width / 8;
    u8 source = c.segment_override == 0xFF ? (u8)I386_SEGMENT_DS : c.segment_override;

    LoadRegister(DR_T0, I386_REG_ESI, address_width);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, source, size, DYNAREC_READ, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);
    LoadHost(DR_T4, DR_T0, width);
    StoreTemp(0, DR_T0);
    StoreTemp(1, DR_T1);

    LoadRegister(DR_T0, I386_REG_EDI, address_width);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_ES, size, DYNAREC_WRITE, instruction.fallback, false);
    EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);
    StoreHost(DR_T0, DR_T4, width, DR_T2);
    StoreTemp(2, DR_T0);
    StoreTemp(3, DR_T1);

    Emit486FirstAGI(DR_T2);
    LoadTemp(DR_T0, 0);
    LoadTemp(DR_T1, 1);
    EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_READ);
    LoadTemp(DR_T0, 2);
    LoadTemp(DR_T1, 3);
    EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_WRITE);

    LoadRegister(DR_T1, I386_REG_ESI, address_width);
    EmitStringStep(I386_REG_ESI, address_width, (int)size);
    LoadRegister(DR_T1, I386_REG_EDI, address_width);
    EmitStringStep(I386_REG_EDI, address_width, (int)size);
}

void DynarecEmitter::EmitJcc(Instruction& instruction, int index, int condition, s32 displacement)
{
    const I386::InstructionContext& c = instruction.context;
    u32 target = c.next_eip + (u32)displacement;

    if (c.operand_size == 2)
        target &= 0xFFFF;

    m_block->eip_limit = MAX(m_block->eip_limit, target);

    // The 486 has no m clocks
    if (m_i486)
    {
        EmitCondition(DR_T0, DR_T1, condition);
        jit_node_t* jump = jit_bnei(DR_T0, 0);
        StoreEIP(c.next_eip);
        ExitLinked(index + 1, instruction.before + instruction.clocks, k_dynarec_exit_end, 0,
            m_timed ? &instruction.bus_after : NULL);
        jit_patch(jump);
        StoreTarget(target);
        ExitTo(target, index + 1, instruction.before + instruction.taken_clocks, 1, m_timed ? &instruction.bus_taken : NULL);
        return;
    }

    u32 components = 0;
    bool known = GetTargetComponents(target, components);

    EmitCondition(DR_T0, DR_T1, condition);
    jit_node_t* taken = jit_bnei(DR_T0, 0);
    StoreEIP(c.next_eip);
    ExitLinked(index + 1, instruction.before + 3, k_dynarec_exit_end, 0, m_timed ? &instruction.bus_after : NULL);
    jit_patch(taken);
    StoreTarget(target);

    const BusRun* run = m_timed ? &instruction.bus_taken : NULL;

    if (known)
        ExitTo(target, index + 1, instruction.before + 7 + components, 1, run);
    else
        Exit(index + 1, instruction.before + 7, k_dynarec_exit_transfer | k_dynarec_exit_end, run);
}

// LOOPcc leaves the flags alone and adds the next instruction's m clocks either way, JCXZ only when it jumps
void DynarecEmitter::EmitLoop(Instruction& instruction, int index, s32 displacement)
{
    const I386::InstructionContext& c = instruction.context;
    u8 opcode = c.opcode;
    int count_width = c.address_size * 8;
    u32 target = c.next_eip + (u32)displacement;

    if (c.operand_size == 2)
        target &= 0xFFFF;

    m_block->eip_limit = MAX(m_block->eip_limit, target);

    u32 target_components = 0;
    bool target_known = m_i486 || GetTargetComponents(target, target_components);
    u32 next_components = 0;
    bool next_known = m_i486 || opcode == 0xE3 || GetTargetComponents(c.next_eip, next_components);
    u32 next_clocks = m_i486 ? instruction.clocks : opcode == 0xE3 ? 5 : 11;
    u32 target_clocks = m_i486 ? instruction.taken_clocks : opcode == 0xE3 ? 9 : 11;
    jit_node_t* taken = NULL;

    LoadRegister(DR_T0, I386_REG_ECX, count_width);

    if (opcode == 0xE3)
        taken = jit_beqi(DR_T0, 0);
    else
    {
        jit_subi(DR_T0, DR_T0, 1);
        Mask(DR_T0, count_width);
        StoreRegister(I386_REG_ECX, count_width, DR_T0);

        if (opcode == 0xE2)
            taken = jit_bnei(DR_T0, 0);
        else
        {
            jit_node_t* zero = jit_beqi(DR_T0, 0);
            EmitCondition(DR_T0, DR_T1, opcode == 0xE1 ? 4 : 5);
            taken = jit_bnei(DR_T0, 0);
            jit_patch(zero);
        }
    }

    StoreEIP(c.next_eip);

    // Not taken, the m clocks are free bus time, prefetched when the dispatcher counts them
    Instruction next = instruction;
    next.clocks = next_clocks + next_components;
    BusRun next_run = m_timed ? AppendBus(instruction.bus_before, next, false) : instruction.bus_after;
    const BusRun* run = m_timed ? &next_run : NULL;

    if (next_known)
        ExitLinked(index + 1, instruction.before + next_clocks + next_components, k_dynarec_exit_end, 0, run);
    else
        Exit(index + 1, instruction.before + next_clocks, k_dynarec_exit_transfer | k_dynarec_exit_end |
            (m_timed ? k_dynarec_exit_prefetch : 0), run);

    jit_patch(taken);
    StoreTarget(target);
    run = m_timed ? &instruction.bus_taken : NULL;

    if (target_known)
        ExitTo(target, index + 1, instruction.before + target_clocks + target_components, 1, run);
    else
        Exit(index + 1, instruction.before + target_clocks, k_dynarec_exit_transfer | k_dynarec_exit_end, run);
}

void DynarecEmitter::EmitJump(Instruction& instruction, int index, s32 displacement)
{
    const I386::InstructionContext& c = instruction.context;
    u32 target = c.next_eip + (u32)displacement;

    if (c.operand_size == 2)
        target &= 0xFFFF;

    m_block->eip_limit = MAX(m_block->eip_limit, target);

    if (m_i486)
    {
        StoreTarget(target);
        ExitTo(target, index + 1, instruction.before + instruction.clocks, 1, m_timed ? &instruction.bus_taken : NULL);
        return;
    }

    u32 components = 0;
    bool known = GetTargetComponents(target, components);

    StoreTarget(target);

    const BusRun* run = m_timed ? &instruction.bus_taken : NULL;

    if (known)
        ExitTo(target, index + 1, instruction.before + 7 + components, 1, run);
    else
        Exit(index + 1, instruction.before + 7, k_dynarec_exit_transfer | k_dynarec_exit_end, run);
}

void DynarecEmitter::EmitCall(Instruction& instruction, int index, int width)
{
    const I386::InstructionContext& c = instruction.context;
    u32 target = c.next_eip + c.immediate;

    if (width == 16)
        target &= 0xFFFF;

    m_block->eip_limit = MAX(m_block->eip_limit, target);
    m_block->call_eip = c.start_eip;

    u32 components = 0;
    bool known = m_i486 || GetTargetComponents(target, components);
    m_block->call_next_eip = width == 16 ? c.next_eip & 0xFFFF : c.next_eip;

    jit_movi(DR_T4, (jit_word_t)(width == 16 ? c.next_eip & 0xFFFF : c.next_eip));
    EmitPush(instruction, width, width);
    StoreTarget(target);

#if !defined(GT_DISABLE_DISASSEMBLER)
    // The debugger call stack takes the call before the link
    jit_movi(DR_T3, (jit_word_t)(uintptr_t)&I386::DynarecCall);
    jit_prepare();
    jit_pushargr(DR_CPU);
    jit_finishr(DR_T3);
#endif

    const BusRun* run = m_timed ? &instruction.bus_taken : NULL;

    if (known)
        ExitLinked(index + 1, instruction.before + instruction.clocks + components, k_dynarec_exit_end, 1, run);
    else
        Exit(index + 1, instruction.before + instruction.clocks, k_dynarec_exit_transfer | k_dynarec_exit_end, run);
}

void DynarecEmitter::EmitIndirectTransfer(Instruction& instruction, int index, int width, bool call)
{
    const I386::InstructionContext& c = instruction.context;
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;
    intptr_t esp = RegisterOffset(I386_REG_ESP, 32);
    u32 size = (u32)width / 8;
    u32 next_eip = width == 16 ? c.next_eip & 0xFFFF : c.next_eip;

    if (c.memory_operand)
    {
        u8 segment = EmitEffectiveOffset(DR_T0, DR_T1, instruction);
        EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, segment, size, DYNAREC_READ, instruction.fallback, false);
        EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);
        StoreTemp(0, DR_T0);
        StoreTemp(1, DR_T1);
        LoadHost(DR_T1, DR_T0, width);
    }
    else
        LoadRegister(DR_T1, c.rm, width);

    LoadU32(DR_T2, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_CS].limit));
    jit_patch_at(jit_bgtr_u(DR_T1, DR_T2), instruction.fallback);
    jit_stxi_i(Offset(&m_cpu->m_state.eip), DR_CPU, DR_T1);

    if (call)
    {
        m_block->call_eip = c.start_eip;
        m_block->call_next_eip = next_eip;
        jit_movi(DR_T4, (jit_word_t)next_eip);
    }

    if (call && !c.memory_operand)
        EmitPush(instruction, width, width);
    else if (call)
    {
        LoadU32(DR_T0, DR_CPU, esp);
        jit_subi(DR_T0, DR_T0, size);
        Mask(DR_T0, stack32 ? 32 : 16);
        EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, size, DYNAREC_WRITE, instruction.fallback, false);
        EmitBusCheck(DR_T0, DR_T1, DR_T2, size, instruction.fallback);
        StoreHost(DR_T0, DR_T4, width, DR_T2);
        StoreTemp(2, DR_T0);
        StoreTemp(3, DR_T1);

        Emit486FirstAGI(DR_T2);
        LoadTemp(DR_T0, 0);
        LoadTemp(DR_T1, 1);
        EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_READ);
        LoadTemp(DR_T0, 2);
        LoadTemp(DR_T1, 3);
        EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_WRITE);

        LoadU32(DR_T0, DR_CPU, esp);
        jit_subi(DR_T0, DR_T0, size);
        StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T0);
    }
    else
    {
        Emit486FirstAGI(DR_T2);

        if (c.memory_operand)
        {
            LoadTemp(DR_T0, 0);
            LoadTemp(DR_T1, 1);
            EmitBusPiece(DR_T0, DR_T1, DR_T2, size, DYNAREC_READ);
        }
    }

#if !defined(GT_DISABLE_DISASSEMBLER)
    if (call)
    {
        jit_movi(DR_T3, (jit_word_t)(uintptr_t)&I386::DynarecCall);
        jit_prepare();
        jit_pushargr(DR_CPU);
        jit_finishr(DR_T3);
    }
#endif

    ExitLearned(index + 1, instruction.before + instruction.clocks, k_dynarec_exit_transfer | k_dynarec_exit_end,
        m_timed ? &instruction.bus_taken : NULL);
}

void DynarecEmitter::EmitReturn(Instruction& instruction, int index, int width, u16 release)
{
    bool stack32 = (m_key & k_dynarec_key_stack32) != 0;

    LoadRegister(DR_T0, I386_REG_ESP, stack32 ? 32 : 16);
    jit_movr(DR_T4, DR_T0);
    EmitHostAddress(DR_T0, DR_T1, DR_T2, DR_T3, I386_SEGMENT_SS, (u32)width / 8, DYNAREC_READ, instruction.fallback, false);
    LoadHost(DR_T1, DR_T0, width);
    LoadU32(DR_T2, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_CS].limit));
    jit_patch_at(jit_bgtr_u(DR_T1, DR_T2), instruction.fallback);
    Emit486FirstAGI(DR_T2);

    // Counted past the CS limit check, the last that can fall back
    if (m_timed)
    {
        jit_stxi_i(Offset(&m_cpu->m_state.eip), DR_CPU, DR_T1);
        LoadU32(DR_T1, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_SS].base));
        jit_addr(DR_T1, DR_T1, DR_T4);
        Mask(DR_T1, 32);

        if (m_i486)
            Emit486Misaligned(DR_T1, DR_T2, (u32)width / 8, DYNAREC_READ);

        EmitBusAccess(DR_T0, DR_T1, DR_T2, DR_T3, (u32)width / 8, DYNAREC_READ);
        jit_addi(DR_T4, DR_T4, (jit_word_t)(width / 8 + release));
        StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T4);
    }
    else
    {
        if (m_i486)
        {
            LoadU32(DR_T2, DR_CPU, Offset(&m_cpu->m_state.segments[I386_SEGMENT_SS].base));
            jit_addr(DR_T2, DR_T2, DR_T4);
            Mask(DR_T2, 32);
            Emit486Misaligned(DR_T2, DR_T3, (u32)width / 8, DYNAREC_READ);
        }

        jit_addi(DR_T4, DR_T4, (jit_word_t)(width / 8 + release));
        StoreRegister(I386_REG_ESP, stack32 ? 32 : 16, DR_T4);
        jit_stxi_i(Offset(&m_cpu->m_state.eip), DR_CPU, DR_T1);
    }

    ExitLearned(index + 1, instruction.before + instruction.clocks,
        k_dynarec_exit_transfer | k_dynarec_exit_return | k_dynarec_exit_end, m_timed ? &instruction.bus_taken : NULL);
}

#endif
