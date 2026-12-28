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

#ifndef I386_DYNAREC_EMIT_H
#define I386_DYNAREC_EMIT_H

#include "i386.h"

#if !defined(GT_DISABLE_DYNAREC)

struct jit_node;
struct jit_state;

static const u8 k_dynarec_key_default32 = 0x01;
static const u8 k_dynarec_key_paging = 0x02;
static const u8 k_dynarec_key_stack32 = 0x04;
static const u8 k_dynarec_key_low_limits = 0x80;
// Above the CS limit: a block compiled again where a check of its bytes failed, and a hash of the bytes there
static const u64 k_dynarec_key_alternate = 0x8000000000000000ULL;
static const u64 k_dynarec_key_alternate_mask = 0xFFFFFF0000000000ULL;

// Blocks leave to the dispatcher with these flags: the m clocks of a transfer to count, a return for the debugger
// call stack, an exit at the natural end of the block and a static exit the dispatcher can link
static const u32 k_dynarec_exit_transfer = 0x01;
static const u32 k_dynarec_exit_return = 0x04;
static const u32 k_dynarec_exit_end = 0x08;
static const u32 k_dynarec_exit_link = 0x10;
static const u32 k_dynarec_exit_slot = 0x20;
static const u32 k_dynarec_exit_prefetch = 0x40;
static const u32 k_dynarec_exit_learned = 0x80;

// How a block starts with an interrupt shadow pending: it can't, the dispatcher counts it down before a first native
// that can't fall back, or the first instruction, a helper, counts it
static const u8 k_dynarec_shadow_none = 0;
static const u8 k_dynarec_shadow_count = 1;
static const u8 k_dynarec_shadow_keep = 2;

// Whether a transfer waited for its own code: never, always, or when the run's entry level is under stall_below
static const u8 k_dynarec_stall_never = 0;
static const u8 k_dynarec_stall_always = 1;
static const u8 k_dynarec_stall_below = 2;

class DynarecEmitter
{
public:
    DynarecEmitter(I386* cpu);
    static void InitLightning();
    bool EmitEntry(u8* code, u32 capacity, u32& code_size, u32& exit_offset, u32& link_offset, u32& page_offset);
    bool Compile(I386::DynarecBlock& block, u32 available, u32 instruction_limit, u8* code, u32 capacity, u32& code_size);
    int GetInstructionCount() const;
    u32 GetInstructionEIP(int index) const;

private:
    // From entry level s: stall max(0, knee - s) + floor bytes, exit level clamp(s + offset, low, high)
    struct BusRun
    {
        s32 knee;
        u32 floor;
        s32 offset;
        u32 low;
        u32 high;
        u32 add;
        u32 target;
        s32 stall_below;
        u8 stall;
        bool transfer;
        bool access;
        bool static_target;
    };

    // A rare path of a native, off its hot path: branches go to entry, the path comes back to resume
    struct ColdPath
    {
        u8 kind;
        jit_node* entry;
        jit_node* resume;
        jit_node* fallback;
        int host;
        int linear;
        int t;
        u32 value;
        uintptr_t flags;
        const I386::DynarecCheck* check;
        I386::DynarecSite* site;
    };

    struct X87Pending
    {
        int top;
        bool c1;
        bool pointers;
        u16 full;
        u16 empty;
        u16 opcode;
        u32 eip;
    };

    struct Instruction
    {
        I386::InstructionContext context;
        u8 kind;
        bool memory;
        bool ends_block;
        bool shadow;
        bool leave_on_fallback;
        bool x87_ready;
        u8 live_operands;
        u8 immediate_size;
        u8 displacement_size;
        u32 immediate_position;
        u32 displacement_position;
        const u8* host;
        u16 uses;
        u16 defs;
        u16 live;
        u16 live_all;
        u16 deferred;
        s8 flags_slot;
        u32 clocks;
        u32 taken_clocks;
        u32 bus_clocks;
        u32 before;
        u32 extra_before;
        const I386::DynarecCheck* next_check;
        u32 bus_bound;
        u32 bus_change;
        u32 bus_line;
        u32 bus_lines;
        u8 written;
        u32 bus_code_row;
        u32 transfer_target;
        u32 transfer_level;
        u32 transfer_add;
        bool transfer_static;
        bool transfer_known;
        BusRun bus_before;
        BusRun bus_after;
        BusRun bus_taken;
        jit_node* fallback;
        jit_node* resume;
        const I386::DynarecBusRun* settle;
        const I386::DynarecBusRun* after;
        I386::DynarecSite* site;
        u32 pair_before;
        u32 pair_after;
        u32 weight_before;
        u32 weight_after;
        u32 static_pairing;
        u32 static_packed;
        bool live_register;
        bool fpu_idle;
        X87Pending x87_before;
        X87Pending x87_after;
        jit_node* guard;
        u8 guard_count;
        u8 guard_first[4];
        u8 guard_length[4];
    };

    bool Decode(u32 available, u32 instruction_limit);
    u32 GetCrossingBytes(u32 available) const;
    void Classify(Instruction& instruction);
    void SetNative(Instruction& instruction, u32 clocks, bool memory);
    void Set486Clocks(Instruction& instruction);
    void Set586Clocks(Instruction& instruction);
    void Store586Pair(u32 pair);
    void Emit586Fold(int clocks, int t1, int t2);
    bool CanCarry(int width) const;
    u8 GetOperandSegment(const I386::InstructionContext& c) const;
    bool UsesStackBase(const I386::InstructionContext& c) const;
    u32 GetAddressClocks(const I386::InstructionContext& c) const;
    u16 GetConditionFlags(int condition) const;
    bool GetTargetComponents(u32 target, u32& components);
    s32 SignExtend(u32 value, int width) const;
    void ComputeLiveness();
    void ComputeX87Ready();
    bool IsDeferrable(const Instruction& instruction) const;
    void AssignFlagSlots();
    void EmitMaterialize(int point);
    void StoreFlagRecord(const Instruction& instruction, int first, int second = -1, int third = -1);
    uintptr_t GetFlagForm(const Instruction& instruction, u16 bits) const;

    void ComputeBus();
    void ComputeBusBounds();
    u32 GetCheckClocks(int index) const;
    const I386::DynarecCheck* AddCheck(int index);
    void ComputeBusTransfer(Instruction& instruction);
    bool GetStaticTarget(const I386::InstructionContext& c, u32& target) const;
    BusRun AppendBus(const BusRun& run, const Instruction& instruction, bool transfer) const;
    static int GetBusAccesses(const I386::InstructionContext& c, u32* sizes, bool* writes);
    static void AddBusAccess(u32* sizes, bool* writes, int& count, u32 size, bool write);
    static u32 StepBusLevel(u32 level, s32 step, u32 prefetch);
    static u32 GetBusStall(const BusRun& run, u32 level);
    static u32 GetBusLevel(const BusRun& run, u32 level);
    void EmitBusRun(const BusRun& run, int carry);
    void EmitBusTransferRow(const BusRun& run);
    void EmitBusAccess(int host, int linear, int t1, int t2, u32 size, int access, jit_node* fallback = NULL,
        u32 first_mask = 0);
    void EmitBusAccessCall(int host, int linear, int t2, uintptr_t flags, const I386::DynarecCheck* check,
        jit_node* fallback, u32 first_mask);
    ColdPath* AddColdPath(u8 kind, jit_node* fallback);
    void EmitColdPaths(bool skip);
    void EmitColdPath(const ColdPath& cold);
    uintptr_t GetBusAccessFlags(u32 size, int access) const;
    const I386::DynarecBusRun* GetSettleRun(Instruction& instruction);
    const I386::DynarecBusRun* GetAfterRun(Instruction& instruction);
    I386::DynarecSite* GetSite(Instruction& instruction);
    void StoreOrSlow(Instruction& instruction, int width);
    void EmitBusDram(int row, int scratch, int t2, u32 size, int access);
    void EmitBusCheck(int host, int linear, int t, u32 size, jit_node* fallback);
    void EmitBusPiece(int host, int linear, int t, u32 size, int access);
    void StoreTemp(int index, int r);
    void LoadTemp(int r, int index);
    void Emit486Misaligned(int linear, int t, u32 size, int access);
    void Emit486FirstAGI(int t);
    void Store486Written(int written);
    void SetBusLines(const I386::InstructionContext& c);
    void EmitBusLines();

    void EmitBlock();
    void EmitShadowEnd();
    void StoreShadow(int steps, int shadow);
    void EmitLink(jit_node* exit);
    void EmitFallback(Instruction& instruction, int index, int last);
    void Exit(int steps, u32 clocks, u32 flags, const BusRun* run = NULL);
    void ExitLinked(int steps, u32 clocks, u32 flags, int slot, const BusRun* run);
    void ExitLearned(int steps, u32 clocks, u32 flags, const BusRun* run);
    void EmitExitTotals(int steps, u32 clocks, const BusRun* run);
    void EmitPageLink(jit_node* exit);
    void ExitTo(u32 target, int steps, u32 clocks, int slot, const BusRun* run);
    void StoreEIP(u32 eip);
    void StoreTarget(u32 target);
    uintptr_t GetStep() const;
    uintptr_t GetSlowStore() const;
    uintptr_t GetX87SlowStore() const;
    void CallStep(const I386::DynarecCheck* check, u32 native_clocks, u32 before,
        const I386::DynarecBusRun* settle, const I386::DynarecBusRun* revert, u32 memory, const Instruction& instruction,
        bool unknown = false);
    const I386::DynarecBusRun* AddBusRun(const BusRun& run);
    intptr_t Offset(const void* member) const;
    intptr_t RegisterOffset(int index, int width) const;
    void LoadU32(int r, int base, intptr_t offset);
    void Mask(int r, int width);
    void LoadRegister(int r, int index, int width);
    void StoreRegister(int index, int width, int r);
    void LoadHost(int r, int host, int width);
    void StoreHost(int host, int r, int width, int scratch);
    u8 EmitEffectiveOffset(int r, int t, const Instruction& instruction);
    void LoadLiveOperand(int r, const u8* host, u8 size);
    void EmitImmediate(int r, const Instruction& instruction, u32 value, int width, bool sign);
    void SetLiveRegister(Instruction& instruction);
    void SetLiveOperands(Instruction& instruction);
    void SetGuard(Instruction& instruction);
    void EmitGuard(Instruction& instruction);
    void EmitGuardFail(Instruction& instruction, int index);
    bool HasLiveBytes(u32 eip, u32 length) const;
    void AddLiveOperand(u32 first, u32 length);
    void GetOperandBytes(Instruction& instruction, const u8* bytes) const;
    bool CanLiveImmediate(const Instruction& instruction) const;
    bool IsLiveImmediate(const Instruction& instruction) const;
    void EmitLowLimitCheck(int r, int t, u8 segment, jit_node* fallback);
    void EmitLimitCheck(int r, int t1, int t2, u8 segment, u32 size, int access, jit_node* fallback);
    void EmitHostAddress(int r, int t1, int t2, int t3, u8 segment, u32 size, int access, jit_node* fallback, bool bus = true);
    void EmitOperandAddress(Instruction& instruction, int width, int access);
    void EmitSZP(int f, int t, int u, int result, int width, u16 needed);
    void EmitArithmeticFlags(bool subtract, int result, int left, int right, int f, int t, int width, u16 needed,
        bool carry_in_f);
    void EmitLogicFlags(Instruction& instruction, int result, int width);
    void MergeFlags(int f, int t, u32 mask);
    void EmitCondition(int r, int t, int condition);

    void EmitNative(Instruction& instruction, int index);
    void EmitALU(Instruction& instruction, int operation, int form, int width, u32 immediate);
    void EmitTest(Instruction& instruction, int width);
    void EmitIncDecRegister(Instruction& instruction, int index, int width, bool decrement);
    void EmitIncDecRM(Instruction& instruction, int width, bool decrement);
    void EmitGroup3(Instruction& instruction, int width);
    void EmitEnter(Instruction& instruction, int width);
    void EmitLeave(Instruction& instruction, int width);
    bool IsDoubleShiftCount(const Instruction& instruction) const;
    bool IsShiftCounted(const Instruction& instruction) const;
    bool IsInlineShiftCount(const Instruction& instruction) const;
    void EmitInlineShiftCount(Instruction& instruction);
    void EmitShiftCount(Instruction& instruction, int width);
    bool IsEscapeNative(const I386::InstructionContext& c) const;
    void EmitEscape(Instruction& instruction);
    void EmitLoad64(int r, int address, int temp);
    void EmitStore64(int address, int r, int temp, int temp2);
    u8 EmitEscapeOperand(Instruction& instruction, u32 size, int access);
    bool IsX87Load(const I386::InstructionContext& c) const;
    void EmitX87Load(Instruction& instruction, u32 first_mask);
    bool IsX87Store(const I386::InstructionContext& c) const;
    void EmitX87Store(Instruction& instruction, u32 first_mask);
    void EmitX87StoreState(const I386::InstructionContext& c, u8 segment);
    void EmitX87SlowStore(Instruction& instruction, u32 first_mask, u8 segment, bool direct, jit_node* done);
    u32 GetX87Form(const I386::InstructionContext& c) const;
    bool EmitX87Wait(Instruction& instruction, u32 first_mask);
    bool IsX87Direct(const I386::InstructionContext& c) const;
    bool IsX87Control(const I386::InstructionContext& c) const;
    void EmitX87Direct(Instruction& instruction, u32 first_mask);
    void EmitX87HostOperand(int target, int r, u32 size, bool integer, jit_node* slow);
    void LoadX87Exponent(int r, int address);
    void StoreX87Exponent(int address, int r);
    void EmitX87HostMark(int address, int base, int temp);
    void EmitX87HostStore(bool wide, jit_node* slow);
    bool IsX87HostArithmetic(const I386::InstructionContext& c) const;
    bool IsX87HostDivision(const I386::InstructionContext& c) const;
    void EmitX87HostArithmetic(Instruction& instruction, u8 segment, jit_node* slow);
    void EmitX87HostExact(int operation, jit_node* slow);
    void EmitX87DirectCall(Instruction& instruction, u8 segment, int host);
    void EmitX87Pointers(const I386::InstructionContext& c, u8 segment);
    void EmitWait(Instruction& instruction);
    void EmitX87Ready(jit_node* fallback);
    void EmitLoadControlWord(Instruction& instruction);
    bool IsX87Move(const I386::InstructionContext& c) const;
    void EmitX87Move(Instruction& instruction);
    bool IsX87Tracked(const I386::InstructionContext& c) const;
    void EmitX87Tracked(Instruction& instruction, u32 first_mask);
    void EmitX87TrackedMove(Instruction& instruction);
    void EmitX87TrackedLoad(Instruction& instruction, u32 first_mask);
    void EmitX87TrackedStore(Instruction& instruction, u32 first_mask);
    void EmitX87TrackedArithmetic(Instruction& instruction, u32 first_mask);
    void EmitX87TrackedStoreState(const I386::InstructionContext& c, u8 segment);
    void EmitX87State(const I386::InstructionContext& c, int segment, int top, int valid, int empty, bool rounding);
    void CheckX87Tag(int physical, bool empty, jit_node* fallback);
    void CheckX87Double(int physical, jit_node* slow);
    void StoreX87Double(int physical);
    void ExitX87Slow(Instruction& instruction);
    void SetX87State(int segment, int top, int valid, int empty, bool rounding);
    void UpdateX87State(const Instruction& instruction);
    bool NeedsX87State(const Instruction& instruction) const;
    static bool IsX87Pending(const X87Pending& pending);
    void ResetX87Pending();
    void EmitX87StatusAndTag(const I386::InstructionContext& c, int top, int valid, int empty, bool clear);
    void DeferX87State(const I386::InstructionContext& c, int top, int valid, int empty, bool clear);
    void EmitX87Pending(const X87Pending& pending);
    void ForgetX87State();
    void ForgetX87Registers();
    void LoadX87Operands(int target, int source);
    static intptr_t GetX87Register(int physical);
    static intptr_t GetX87Exponent(int physical);
    void EmitX87Tag(int tag, int physical, bool empty, jit_node* fallback);
    void SetX87Tag(int tag, int physical, bool empty);
    void EmitX87Address(int r, int base, int physical);
    void EmitMMX(Instruction& instruction);
    void LoadShiftCount(int r, const Instruction& instruction);
    void EmitMultiply(Instruction& instruction, int width, u32 form, u32 multiplier);
    void EmitDivide(Instruction& instruction, int width);
    void EmitMove(Instruction& instruction, int width, bool load);
    void EmitMoveImmediate(Instruction& instruction, int width);
    void EmitMoveOffset(Instruction& instruction, int width, bool load);
    void EmitLEA(Instruction& instruction, int width);
    void EmitMOVX(Instruction& instruction, int source_width, bool sign_extend);
    void EmitExchange(Instruction& instruction, int width);
    void EmitSETcc(Instruction& instruction);
    void EmitShift(Instruction& instruction, int width, u32 count);
    void EmitShiftFlags(int operation, int width, u16 needed);
    void EmitDoubleShift(Instruction& instruction, int width, u32 count);
    void EmitDoubleShiftCount(Instruction& instruction);
    void EmitDoubleShiftFlags(bool right, int width, u16 needed);
    void EmitPush(Instruction& instruction, int width, int store_width);
    void EmitPop(Instruction& instruction, int index, int width);
    void EmitPushSegment(Instruction& instruction, int segment);
    void EmitPopSegment(Instruction& instruction, int segment);
    void EmitMoveFromSegment(Instruction& instruction, int width);
    void EmitMoveToSegment(Instruction& instruction, int index);
    void EmitSegmentLoad(int segment, int value);
    void EmitShadowStart(Instruction& instruction, int index, int shadow);
    void EmitString(Instruction& instruction);
    void EmitInterruptFlag(Instruction& instruction, int index);
    void EmitPushRM(Instruction& instruction, int width);
    void EmitPopRM(Instruction& instruction, int width);
    void EmitLoadFarPointer(Instruction& instruction, int segment);
    void EmitPushAll(Instruction& instruction);
    void EmitPopAll(Instruction& instruction);
    void EmitMoveString(Instruction& instruction);
    void EmitStringStep(int index, int address_width, int delta);
    void EmitJcc(Instruction& instruction, int index, int condition, s32 displacement);
    void EmitLoop(Instruction& instruction, int index, s32 displacement);
    void EmitJump(Instruction& instruction, int index, s32 displacement);
    void EmitCall(Instruction& instruction, int index, int width);
    void EmitIndirectTransfer(Instruction& instruction, int index, int width, bool call);
    void EmitReturn(Instruction& instruction, int index, int width, u16 release);

private:
    I386* m_cpu;
    jit_state* _jit;
    I386::DynarecBlock* m_block;
    jit_node* m_block_start;
    u8 m_key;
    int m_count;
    jit_node* m_leave;
    bool m_leave_used;
    bool m_timed;
    bool m_slow_ok;
    bool m_slow_store;
    int m_slow_index;
    u32 m_slow_first_mask;
    bool m_i486;
    bool m_i586;
    u32 m_586_pair;
    u8 m_586_agi;
    bool m_586_fpu_idle;
    bool m_x87_synchronized;
    u16 m_x87_rounding;
    bool m_x87_tracked;
    bool m_x87_extended;
    u32 m_x87_mode;
    bool m_x87_checked;
    int m_x87_top;
    u8 m_x87_tags[8];
    bool m_x87_doubles[8];
    bool m_x87_c1_clear;
    bool m_x87_host_set;
    bool m_x87_cs_set;
    int m_x87_segment;
    bool m_x87_deferred;
    X87Pending m_x87_pending;
    u32 m_586_weight;
    u32 m_first_mask;
    u32 m_exit_pair;
    u32 m_exit_weight;
    int m_exit_written;
    u32 m_bus_code_row;
    const I386::DynarecCheck* m_bus_next_check;
    bool m_bus_line_check;
    u32 m_bus_line_next;
    u32 m_bus_line_first;
    u32 m_bus_line_count;
    ColdPath m_cold[128];
    int m_cold_count;
    Instruction m_instructions[64];
};

#endif

#endif /* I386_DYNAREC_EMIT_H */
