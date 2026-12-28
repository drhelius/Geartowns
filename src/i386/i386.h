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

#ifndef I386_H
#define I386_H

#include <iostream>
#include <map>
#include <vector>
#include "../common/common.h"
#include "../common/debug_memory.h"
#include "dynarec_platform.h"

#define I386_TLB_SIZE 512
#define I386_TLB_KERNEL_SIZE 64
#define I386_TLB_TEST_SETS 8
#define I386_TLB_TEST_WAYS 4
#define I386_TLB_TEST_SIZE (I386_TLB_TEST_SETS * I386_TLB_TEST_WAYS)
#define I386_POLL_CODE_SIZE 48
#define I386_BUS_LINES 1024
#define I386_MSR_COUNT 0x14
#define I686_MSR_COUNT 53
#define I686_MSR_LIMIT 0x300
#define I386_PREFETCH_SIZE 32

class Memory;
class Profiler;
class TraceLogger;
struct GT_Trace_Entry;
class IO;
class ExecMemory;
class DynarecEmitter;
class X87;
struct I486_Form;

enum I386_Register
{
    I386_REG_EAX = 0,
    I386_REG_ECX,
    I386_REG_EDX,
    I386_REG_EBX,
    I386_REG_ESP,
    I386_REG_EBP,
    I386_REG_ESI,
    I386_REG_EDI,
    I386_REG_COUNT
};

enum I386_Segment_Register
{
    I386_SEGMENT_ES = 0,
    I386_SEGMENT_CS,
    I386_SEGMENT_SS,
    I386_SEGMENT_DS,
    I386_SEGMENT_FS,
    I386_SEGMENT_GS,
    I386_SEGMENT_COUNT
};

static const char* const k_i386_reg8_names[8] = { "AL", "CL", "DL", "BL", "AH", "CH", "DH", "BH" };
static const char* const k_i386_reg16_names[I386_REG_COUNT] = { "AX", "CX", "DX", "BX", "SP", "BP", "SI", "DI" };
static const char* const k_i386_reg32_names[I386_REG_COUNT] = { "EAX", "ECX", "EDX", "EBX", "ESP", "EBP", "ESI", "EDI" };
static const char* const k_i386_sreg_names[I386_SEGMENT_COUNT] = { "ES", "CS", "SS", "DS", "FS", "GS" };

enum I386_Execution_Mode
{
    I386_MODE_REAL = 0,
    I386_MODE_PROTECTED,
    I386_MODE_VM86
};

enum I386_Exception_Class
{
    I386_EXCEPTION_FAULT = 0,
    I386_EXCEPTION_TRAP,
    I386_EXCEPTION_ABORT
};

enum I386_Interrupt_Shadow
{
    I386_SHADOW_NONE = 0,
    I386_SHADOW_STI,
    I386_SHADOW_MOV_SS
};

// The run loop instances, a bit for the bus model and one for the 486's T1 clocks: today's 386, the 386 with the bus
// model, the 486 with its cache on and the 486 with every access on the bus, and the Pentium, with no bus model
enum I386_Timing
{
    I386_TIMING_386 = 0,
    I386_TIMING_BUS = 1,
    I386_TIMING_486 = 2,
    I386_TIMING_486_BUS = 3,
    I386_TIMING_586 = 4
};

// Nothing fetched ahead, bytes that equal memory while compiled code runs, or bytes held apart from it
enum I386_Prefetch_State
{
    I386_PREFETCH_EMPTY = 0,
    I386_PREFETCH_IMPLICIT,
    I386_PREFETCH_BUFFERED
};

enum I386_Call_Type
{
    I386_CALL = 0,
    I386_CALL_SOFTWARE_INTERRUPT,
    I386_CALL_HARDWARE_INTERRUPT,
    I386_CALL_EXCEPTION
};

enum I386_Segment_Attributes
{
    I386_SEGMENT_PRESENT = 0x0001,
    I386_SEGMENT_READABLE = 0x0002,
    I386_SEGMENT_WRITABLE = 0x0004,
    I386_SEGMENT_EXECUTABLE = 0x0008,
    I386_SEGMENT_DEFAULT_32 = 0x0010,
    I386_SEGMENT_EXPAND_DOWN = 0x0020,
    I386_SEGMENT_GRANULAR = 0x0040,
    I386_SEGMENT_SYSTEM = 0x0080,
    I386_SEGMENT_CONFORMING = 0x0100,
    I386_SEGMENT_ACCESSED = 0x0200,
    I386_SEGMENT_TYPE_SHIFT = 12,
    I386_SEGMENT_TYPE_MASK = 0xF000
};

enum I386_Flags
{
    I386_FLAG_CF = 0x00000001,
    I386_FLAG_FIXED = 0x00000002,
    I386_FLAG_PF = 0x00000004,
    I386_FLAG_AF = 0x00000010,
    I386_FLAG_ZF = 0x00000040,
    I386_FLAG_SF = 0x00000080,
    I386_FLAG_TF = 0x00000100,
    I386_FLAG_IF = 0x00000200,
    I386_FLAG_DF = 0x00000400,
    I386_FLAG_OF = 0x00000800,
    I386_FLAG_IOPL = 0x00003000,
    I386_FLAG_NT = 0x00004000,
    I386_FLAG_RF = 0x00010000,
    I386_FLAG_VM = 0x00020000,
    I386_FLAG_AC = 0x00040000,
    I386_FLAG_ID = 0x00200000
};

struct I386_Segment
{
    u16 selector;
    u16 attributes;
    u32 base;
    u32 limit;
    u8 dpl;
};

struct I386_Descriptor_Table
{
    u32 base;
    u16 limit;
};

// Clocks of the port instructions in real mode, protected mode with CPL <= IOPL and with CPL > IOPL, and VM86 mode
struct I386_Port_Clocks
{
    u8 in[2][4];
    u8 out[2][4];
    u8 single[2][4];
    u8 repeat[2][4];
    u8 element[2][4];
};

struct I386_Pending_Exception
{
    bool pending;
    bool has_error_code;
    bool has_return_eip;
    bool has_double_fault_eip;
    u8 vector;
    u8 exception_class;
    u32 error_code;
    u32 return_eip;
    u32 double_fault_eip;
};

struct I386_Repeat_State
{
    bool active;
    u32 start_eip;
    u32 next_eip;
    u8 opcode;

    u8 operand_size;
    u8 address_size;
    u8 repeat;
    u8 segment_override;
};

struct I386_State
{
    u32_union registers[I386_REG_COUNT];
    u32 eip;
    u32 eflags;

    I386_Segment segments[I386_SEGMENT_COUNT];

    I386_Descriptor_Table gdtr;
    I386_Descriptor_Table idtr;
    I386_Segment ldtr;
    I386_Segment task_register;

    u32 cr0;
    u32 cr2;
    u32 cr3;
    u32 cr4;

    u32 debug_registers[8];
    u32 test_registers[2];

    I386_Execution_Mode execution_mode;
    u8 current_privilege_level;
    I386_Interrupt_Shadow interrupt_shadow;
    u8 interrupt_shadow_steps;
    u8 last_exception_vector;

    bool halted;
    bool shutdown;
    bool nmi_blocked;

    I386_Repeat_State repeat;
};

struct I386_Run_Result
{
    u64 cycles;
    u32 steps;
    bool instruction_completed;
    bool end_batch;
    bool exception;
    u8 exception_vector;
    bool exception_after_instruction;
    u16 exception_return_cs;
    u32 exception_return_eip;
    u32 exception_return_base;
    u32 exception_source_eip;
};

struct I386_Debug_Segment_State
{
    u16 selector;
    u32 base;
    u32 limit;
    u32 access;
    u8 dpl;
    bool present;
};

struct I386_Debug_State
{
    u32 eax;
    u32 ebx;
    u32 ecx;
    u32 edx;
    u32 esi;
    u32 edi;
    u32 ebp;
    u32 esp;
    u32 eip;
    u32 eflags;

    u32 cr0;
    u32 cr2;
    u32 cr3;

    I386_Debug_Segment_State segment[I386_SEGMENT_COUNT];
};

struct I386_Decode_State
{
    u32 start_eip;
    u32 next_eip;

    u32 effective_offset;
    s32 displacement;

    u32 immediate;
    u32 immediate2;

    u8 bytes[GT_I386_MAX_INSTRUCTION_LENGTH];
    u8 length;
    u8 opcode;
    u8 opcode2;

    u8 modrm;
    u8 sib;
    u8 mod;
    u8 reg;
    u8 rm;

    u8 operand_size;
    u8 address_size;
    u8 segment;
    u8 segment_override;
    u8 repeat;

    u8 sib_scale;
    u8 sib_index;
    u8 sib_base;

    bool two_byte;
    bool lock;
    bool has_modrm;
    bool has_sib;
    bool memory_operand;
    bool invalid_lock;
};

struct I386_Trace_Source
{
    u32 eip;
    u32 eflags;
    u32 ds_base;
    u16 cs;
    u16 ds;
    u16 es;
    u8 mode;
    u8 cpl;
};

struct I386_Disassembler_Record
{
    u16 cs;
    u32 eip;
    u32 linear;
    char name[128];
    char bytes[GT_I386_MAX_INSTRUCTION_LENGTH * 3 + 1];
    char segment[16];
    u8 opcodes[GT_I386_MAX_INSTRUCTION_LENGTH];
    int size;
    I386_Execution_Mode mode;
    bool default32;
    bool text_pending;
    bool invalid;
    u8 operands_offset;

    bool jump;
    bool jump_far;
    bool jump_target_known;
    bool subroutine;
    bool returns;
    bool unconditional;

    u16 jump_cs;
    u32 jump_eip;
    u32 jump_linear;
    bool references_target;

    char auto_symbol[64];
    u32 jump_references;
    u32 call_references;
    bool label_executed;
};

INLINE bool I386IsPrefixByte(u8 value)
{
    return (value == 0x26) || (value == 0x2E) || (value == 0x36) || (value == 0x3E) || (value == 0x64) ||
        (value == 0x65) || (value == 0x66) || (value == 0x67) || (value == 0xF0) || (value == 0xF2) || (value == 0xF3);
}

inline int I386OpcodeIndex(const I386_Disassembler_Record* record)
{
    int index = 0;

    while ((index < record->size) && I386IsPrefixByte(record->opcodes[index]))
        index++;

    return index;
}

inline int I386PortOperand(const I386_Disassembler_Record* record, bool& immediate)
{
    int index = I386OpcodeIndex(record);
    immediate = false;

    if (record->invalid || index >= record->size)
        return -1;

    u8 opcode = record->opcodes[index];
    immediate = (opcode >= 0xE4) && (opcode <= 0xE7);

    if (immediate)
        return (index + 1 < record->size) ? record->opcodes[index + 1] : -1;

    bool string_io = (opcode == 0x6C) || (opcode == 0x6D) || (opcode == 0x6E) || (opcode == 0x6F);
    return (((opcode >= 0xEC) && (opcode <= 0xEF)) || string_io) ? -2 : -1;
}

// INT n, INT3, INTO and ICEBP, -1 for anything else
inline int I386InterruptVector(const I386_Disassembler_Record* record)
{
    int index = I386OpcodeIndex(record);

    if (record->invalid || index >= record->size)
        return -1;

    switch (record->opcodes[index])
    {
        case 0xCD:
            return (index + 1 < record->size) ? record->opcodes[index + 1] : -1;
        case 0xCC:
            return 3;
        case 0xCE:
            return 4;
        case 0xF1:
            return 1;
        default:
            return -1;
    }
}

enum I386_Breakpoint_Type
{
    I386_BREAKPOINT_EXECUTE = 0x01,
    I386_BREAKPOINT_READ = 0x02,
    I386_BREAKPOINT_WRITE = 0x04
};

enum I386_Breakpoint_Space
{
    I386_BREAKPOINT_LINEAR = 0,
    I386_BREAKPOINT_PHYSICAL,
    I386_BREAKPOINT_IO,
    I386_BREAKPOINT_SPACE_COUNT
};

enum I386_Hit_Request
{
    I386_HIT_REQUEST_NONE = 0,
    I386_HIT_REQUEST_MAGIC,
    I386_HIT_REQUEST_PROGRAM
};

enum I386_Breakpoint_State
{
    I386_BREAKPOINT_STATE_NONE = 0,
    I386_BREAKPOINT_STATE_ENABLED,
    I386_BREAKPOINT_STATE_DISABLED
};

enum I386_Interrupt_Source
{
    I386_INTERRUPT_ANY = 0,
    I386_INTERRUPT_EXCEPTION,
    I386_INTERRUPT_HARDWARE,
    I386_INTERRUPT_SOFTWARE,
    I386_INTERRUPT_SOURCE_COUNT
};

struct I386_Breakpoint
{
    bool enabled;
    u32 address1;
    u32 address2;
    bool range;
    u8 type;
    u8 space;
};

struct I386_Interrupt_Breakpoint
{
    bool enabled;
    u8 vector;
    u8 source;
};

struct I386_Breakpoint_Hit
{
    bool interrupt;
    bool dma;
    u8 type;
    u8 space;
    u32 address;
    u32 size;
    u8 vector;
    u8 source;
    u8 line;
    u16 ax;
    u8 request;
};

struct I386_Dynarec_Info
{
    bool available;
    bool enabled;
    u32 blocks;
    u32 code_used;
    u32 code_size;
    u32 flushes;
    u32 invalidations;
};

struct I386_Exception_Info
{
    bool valid;
    u8 vector;
    bool has_error_code;
    u32 error_code;
    u16 cs;
    u32 eip;
};

struct I386_CallStackEntry
{
    u16 src_cs;
    u16 dest_cs;
    u16 back_cs;
    u32 src;
    u32 dest;
    u32 back;
    u32 src_linear;
    u32 dest_linear;
    u32 back_linear;
    u16 stack_selector;
    u32 stack_pointer;
    bool interrupt;
    bool src_code32;
    bool dest_code32;
    u8 type;
    u8 vector;
};

class StateSerializer;

typedef void (*I386_FPU_Error_Fn)(void* context);
typedef u64 (*I386_MMX_Function)(u64 a, u64 b);

class I386
{
public:
    I386();
    ~I386();
    void Init(Memory* memory, IO* io = NULL);
    void Reset();
    void SetCPU(const GT_Machine_CPU_Info& info);
    void SetResetSignature(u32 signature);
    void SetTimeStampSource(const u64* cycles);
    void SetGameTiming(bool blocks, bool interrupts);
    bool IsI486() const;
    bool IsI586() const;
    u32 GetWritableCR4() const;
    u64 GetTimeStamp() const;
    bool PeekMSR(u32 index, u64& value) const;
    void SetPrefetchQueue(bool enabled);
    bool IsPrefetchQueueEnabled() const;
    void SetFPU(X87* fpu);
    void SetFPUErrorCallback(void* context, I386_FPU_Error_Fn callback);
    void SetBusTiming(const GT_Machine_Bus_Timing* timing, const GT_Machine_Bus_Waits* waits, int bus_width,
        u32 cpu_clock_rate, u32 model_clock_rate);
    void SetBoardCache(bool enabled, u32 cacheable);
    bool IsBusTimed() const;
    bool IsBusCached() const;
    u32 GetBusPortWait(bool write) const;
    void SetDecodedPorts(const u8* ports);
    const u32* GetBusCycleCounts() const;
    u32 RunInstruction(GT_Bus_Access_Context& context);
    I386_Run_Result GetStepInfo() const;
    I386_Run_Result RunFor(u32 cycle_budget, GT_Bus_Access_Context& context, bool nmi_pending, bool intr_pending);
    u32 GetStartCycles() const;
    const u32* GetStartCyclesPointer() const;

    bool Halted() const;
    bool Shutdown() const;

    bool CanAcceptMaskableInterrupt() const;
    bool CanAcceptNMI() const;
    u32 EnterExternalInterrupt(u8 vector, GT_Bus_Access_Context& context, int line = -1);
    u32 EnterNMI(GT_Bus_Access_Context& context);

    I386_State* GetState();
    const u32* GetCacheTestRegisters() const;
    void SetCacheTestRegister(int index, u32 value);
    void CopyState(I386_State& state) const;
    bool SetState(const I386_State& state);

    void SaveState(std::ostream& stream);
    void LoadState(std::istream& stream, int version = GT_SAVESTATE_VERSION);

    u8 GetLastExceptionVector() const;
    const I386_Exception_Info& GetLastException() const;
#if defined(GT_TESTS)
    bool CopyDecodeState(I386_Decode_State& state);
#endif

    void SetTraceLogger(TraceLogger* trace_logger);
    void SetProfiler(Profiler* profiler);

    bool TryPeekLogical(I386_Segment_Register segment, u32 offset, u8& value) const;
    bool TryPeekLogical(u16 selector, u32 offset, u8& value) const;
    bool TryPeekLinear(u32 linear, u8& value) const;
    bool TryTranslateLinear(u32 linear, u32& physical) const;
    bool DebugTranslateLogical(I386_Segment_Register segment, u32 offset, GT_Debug_Memory_Translation& translation) const;
    bool DebugTranslateLogical(u16 selector, u32 offset, GT_Debug_Memory_Translation& translation) const;
    bool DebugTranslateLinear(u32 linear, GT_Debug_Memory_Translation& translation) const;

    bool CopyDebugState(I386_Debug_State& state) const;
    bool GetDebugRegisterValue(const char* name, u32& value) const;
    bool GetDebugPartialRegisterValue(const char* name, u32& value) const;

    I386_Disassembler_Record* Disassemble(u32 eip);
    I386_Disassembler_Record* Disassemble(const I386_Segment& code_segment, u32 eip);
    bool DisassemblePassive(const I386_Segment& code_segment, u32 eip, I386_Disassembler_Record& record);
    void DisassembleAhead(int count);
    void DisassembleAhead(u32 start_eip, int count, int depth = 0);
    I386_Disassembler_Record* GetDisassemblerRecord(u32 linear);
    void FormatDisassemblerRecordText(u32 linear);
    bool IsDisassemblerRecordCurrent(const I386_Disassembler_Record& record, const I386_Segment& code_segment) const;
    const std::map<u32, I386_Disassembler_Record>& GetDisassemblerRecords() const;
    u32 GetDisassemblerGeneration() const;
    void ClearDisassemblerRecords();
    void ResetDisassembler();
    void ResetDebuggerExecutionState();

    void ResetBreakpoints();
    void AddBreakpoint(u32 address);
    void AddBreakpoint(u32 start_address, u32 end_address);
    bool AddBreakpoint(u32 start_address, u32 end_address, u8 type, u8 space);
    void AddRunToBreakpoint(u32 address);
    void AddRunToBreakpoint(u32 address, u16 stack_selector, u32 stack_pointer);
    bool AddStepOutBreakpoint();
    void ClearRunToBreakpoint();
    void RemoveBreakpoint(u32 address, u32 end_address = 0);
    bool RemoveBreakpoint(u32 start_address, u32 end_address, u8 type, u8 space);
    bool IsBreakpoint(u32 address) const;
    I386_Breakpoint_State GetBreakpointState(u32 address) const;
    std::vector<I386_Breakpoint>* GetBreakpoints();
    void SetBreakpoints(const std::vector<I386_Breakpoint>& breakpoints,
        const std::vector<I386_Interrupt_Breakpoint>& interrupt_breakpoints);
    bool AddInterruptBreakpoint(u8 vector, u8 source);
    bool RemoveInterruptBreakpoint(u8 vector, u8 source);
    std::vector<I386_Interrupt_Breakpoint>* GetInterruptBreakpoints();
    void SetIRQBreakpoint(int line, bool set);
    void EnableIRQBreakpoint(int line, bool enabled);
    bool IsIRQBreakpoint(int line) const;
    bool IsIRQBreakpointEnabled(int line) const;
    u16 GetIRQBreakpoints() const;
    u16 GetDisabledIRQBreakpoints() const;
    void SetIRQBreakpoints(u16 lines, u16 disabled);
    void SetVBlankWatch(bool read, bool write, u32 address);
    void UpdateVBlankWatch();
    void EnableDebuggerChecks(bool enable);
    bool CheckDebuggerBreakpoints(bool regular, bool run_to);
    bool IsDebuggerHitPending() const;
    bool NeedsDebuggerSteps() const;
    bool HasDebuggerMemoryChecks() const;
    const u32* GetCodeBasePointer() const;
    const u32* GetEIPPointer() const;
    u64 GetTraceClocks() const;
    bool FormatInstruction(const u8* bytes, u32 size, u16 cs, u32 eip, u32 linear, u8 mode, bool default32, char* text,
        size_t text_size);
    bool AcceptDebuggerHit();
    void DiscardDebuggerHit();
    void SetMagicBreakpoint(bool enabled);
    bool IsMagicBreakpoint() const;
    void RequestDebuggerBreak(u8 request);
    bool GetBreakpointHitAddress(u32& address) const;
    bool GetBreakpointHit(I386_Breakpoint_Hit& hit) const;
    bool RunToBreakpointHit() const;
    void ClearBreakpointHit();
    void SkipBreakpointAtPC();
    void RecordDebuggerDMA(u32 physical, u32 size, bool write);

    const std::vector<I386_CallStackEntry>& GetDisassemblerCallStack() const;
    void SetDisassemblerCallStack(const std::vector<I386_CallStackEntry>& call_stack);
    bool GetStepCall(u32& return_linear) const;
    u32 GetCurrentLinearPC() const;
    void GetStackPointer(u16& selector, u32& pointer) const;
    bool IsRepeatActive() const;

    void EnableDynarec(bool enable);
    bool IsDynarecEnabled() const;
    void GetDynarecInfo(I386_Dynarec_Info& info) const;
    void BeginDynarecFrame();
    void SetDynarecTuning(u32 threshold, u32 block_limit);

private:
    friend class DynarecEmitter;

    struct StepState
    {
        u64 clocks;
        u32 steps;
        bool instruction_completed;
        bool end_batch;
        bool exception;
    };

    struct PollState
    {
        u32 batch;
        u32 linear;
        u32 start_cycles;
        u32 fraction;
        u32 registers[I386_REG_COUNT];
        u32 eflags;
        u32 code_eip;
        u32 code_size;
        u8 code[I386_POLL_CODE_SIZE];
        u16 port;
        u8 width;
    };

    struct InstructionContext
    {
        u32 start_eip;
        u32 next_eip;

        u32 effective_offset;
        s32 displacement;

        u32 immediate;
        u32 immediate2;

        u8 operand_size;
        u8 address_size;
        u8 segment_override;
        u8 repeat;
        bool two_byte;
        bool lock;
        bool memory_operand;
        u8 segment;

        u8 opcode;
        u8 opcode2;
        u8 modrm;
        u8 sib;
        u8 reg;
        u8 rm;
#if !defined(GT_DISABLE_DISASSEMBLER)
        u8 call_return_size;
#endif
    };

    struct Static586
    {
        u32 pairing;
        u32 named;
        u32 address;
        u32 accesses;
        u32 prefixes;
        u8 written;
    };

    struct StringContext
    {
        u8 width;
        u8 address_width;
        u8 source_segment;
        u8 index_mask;
        u8 iteration_clocks;
        bool repeated;
        bool executed;
        bool copy;
        u32 source_offset;
        u32 destination_offset;
    };

    // A batch never leaves a page on either side
    struct BusRepeat
    {
        u32 source;
        u32 destination;
        u8 source_class;
        u8 destination_class;
        u64 element[2];
        u64 slow;
    };

    struct BusPortWait
    {
        u32 first;
        u32 span;
        u32 wait[2];
    };

    // Bus timing in 1/65536 clocks, queue levels in 1/256 bytes
    struct BusTiming
    {
        u32 width;
        u32 cycle_refresh;
        u32 refill;
        u32 misalign;
        u32 dram_far[2];
        u32 dram_near[2];
        u32 dram_change[2];
        u32 transfer_row;
        u32 store_load;
        u32 cycle[GT_BUS_CLASS_COUNT][2];
        u32 access_wait[GT_BUS_CLASS_COUNT][2][4];
        u32 slow[GT_BUS_CLASS_COUNT][2];
        u32 fmr_word[2];
        u32 code_cost[GT_BUS_CLASS_COUNT];
        u32 code_rate[GT_BUS_CLASS_COUNT];
        u32 read486[GT_BUS_CLASS_COUNT];
        u32 split[GT_BUS_CLASS_COUNT];
        u32 busy[GT_BUS_CLASS_COUNT];
        bool dram_free;
        u32 cache[3];
        u32 line_fill;
        u32 string_row;
        u32 string_read;
        u32 io[2];
        u32 io_free_write;
        u32 segment_load[2];
        u32 acknowledge;
        BusPortWait io_blocks[GT_MACHINE_PORT_WAIT_BLOCKS];
    };

    struct TimingCursor
    {
        u32 eip;
        u32 linear_page;
        u32 physical_page;
        const u8* data;
        u8 remaining;
        u8 length;
        bool translated;
    };

    struct Descriptor
    {
        u32 low;
        u32 high;
        u32 address;
        u32 base;
        u32 limit;
        u16 selector;
        u16 attributes;
        u8 access;
        u8 type;
        u8 dpl;
        bool system;
        bool present;
    };

    struct TaskState
    {
        u32 registers[I386_REG_COUNT];
        u32 eip;
        u32 eflags;
        u32 cr3;
        u16 segments[I386_SEGMENT_COUNT];
        u16 ldtr;
        bool tss32;
        bool debug_trap;
    };

    enum I386_Shift_Operation
    {
        I386_SHIFT_ROL = 0,
        I386_SHIFT_ROR,
        I386_SHIFT_RCL,
        I386_SHIFT_RCR,
        I386_SHIFT_SHL,
        I386_SHIFT_SHR,
        I386_SHIFT_SAL,
        I386_SHIFT_SAR
    };

    enum I386_Shift_Count
    {
        I386_SHIFT_COUNT_IMMEDIATE = 0,
        I386_SHIFT_COUNT_ONE,
        I386_SHIFT_COUNT_CL
    };

    enum I386_Task_Switch
    {
        I386_TASK_SWITCH_JMP = 0,
        I386_TASK_SWITCH_CALL,
        I386_TASK_SWITCH_IRET,
        I386_TASK_SWITCH_INTERRUPT
    };

    // Each linear page has one TLB entry, at its low page number bits, and the test registers an array of their own
    // indexed set * I386_TLB_TEST_WAYS + way. The tag and the D/U/W attributes are the hardware entry
    // The host pages are cached for the current privilege level and are NULL for invalid entries
    struct TLBEntry
    {
        u32 linear_page;
        u32 physical_page;
        u8 flags;
        const u8* read_page;
        u8* write_page;
    };

#if !defined(GT_DISABLE_DYNAREC)
    typedef u32 (*DynarecEntry)(I386* cpu, const u8* code);

    // A block's next check: its clocks with the most bus time that can be pending there, and the run, queue cost and
    // code lines that give that time from the current queue level and line tags
    struct DynarecCheck
    {
        u32 clocks;
        u32 exec;
        s32 knee;
        u32 cost;
        u32 add;
        u32 line;
        u32 lines;
    };

    struct DynarecLink
    {
        const u8* code;
        u32 fit;
        u32 block;
        u32 epoch;
        u32 eip;
        u32 flags;
    };

    struct DynarecIncoming
    {
        u32 from;
        u32 next;
    };

    // Blocks are found by the host address of their first byte, their EIP and a key with the decoding state they
    // assume in the low byte and the CS limit they were decoded for above it
    // Translated blocks are listed in their RAM page, the others are only counted until they get hot
    struct DynarecBlock
    {
        const u8* host;
        u64 key;
        u32 eip;
        u8 state;
        u16 watch_length;
        u32 watch_eip;
        u32 hits;
        u32 fit_clocks;
        const DynarecCheck* fit;
        u32 eip_limit;
        u8 shadow_entry;
        u8 live_count;
        u32 live;
        u32 epoch;
        u32 copy;
        u32 hash_next;
        u32 page;
        u32 page_next;
        u32 call_eip;
        u32 call_next_eip;
        DynarecLink link[3];
        u32 incoming;
        const TLBEntry* page_tlb;
        const u8* page_host;
        u32 page_linear;
        u32 page_physical;
        const u8* page_window;
        u32 page_window_eip;
        u32 page_window_size;
        u32 page_cs_base;
        u32 page_generation;
        u32 page_bus_base;
        u32 page_bus_cost;
        u32 page_bus_rate;
        bool page_bus_dram;
        u32 first_pairing;
        u8 first_named;
        const u8* code;
    };

    // A helper step's run: stall max(0, knee - s) * cost + add clocks, level clamp(s + offset, low, high)
    struct DynarecBusRun
    {
        s32 knee;
        u32 cost;
        s32 offset;
        u32 low;
        u32 high;
        u32 add;
    };

    // An instruction whose block may leave after it from C: a slow store's arguments, and what Exit would count
    struct DynarecSite
    {
        const DynarecCheck* check;
        const DynarecBusRun* run;
        const DynarecBusRun* settle;
        u32 access;
        u32 first_mask;
        u32 before;
        u32 eip;
        u32 steps;
        u32 clocks;
        u32 line_first;
        u32 line_count;
        u32 line_fill;
        s32 written;
        u32 pair;
        u32 weight;
        u32 weight_after;
    };
#endif

    typedef bool (I386::*opcode_member_ptr)();
    typedef bool (*opcodeptr)(I386*);

    template<opcode_member_ptr Opcode>
    static bool OPCodeThunk(I386* cpu)
    {
        return (cpu->*Opcode)();
    }

    static const opcodeptr k_opcodes[256];
    static const opcodeptr k_opcodes_0f[256];
    static const u8 k_opcode_encoding[512];
    static const u8 k_bus_patterns[512];
    static const u8 k_bus_groups[9][8];
    static const u8 k_szp_flags[256];

private:
    static void SerializeSegment(StateSerializer& serializer, I386_Segment& segment);
    static void SerializeDescriptorTable(StateSerializer& serializer, I386_Descriptor_Table& table);
    void Serialize(StateSerializer& serializer, int version);
    void SanitizeState();

    template<bool i486, bool queued>
    u32 RunCheckedStep();
    template<bool queued>
    void RunChecked486Step();
    u32 RunInstruction486(GT_Bus_Access_Context& context);
    template<bool queued>
    bool RunForSlowStep(I386_Run_Result& total, u32 cycle_budget, bool nmi_pending, bool intr_pending);
    template<int timing, bool queued>
    bool RunFastStep(I386_Run_Result& total, GT_Bus_Access_Context& context, u64& clocks, u32& steps,
        bool& completed, bool interrupt_pending, bool nmi_pending, bool intr_pending, u32 cycle_budget);
    bool IsInterruptReady(bool nmi_pending, bool intr_pending) const;
    void DisassembleNextInstruction();
    void DisassembleInstruction(u32 eip);
    NO_INLINE void DisassembleExecuted(const I386_Segment& code, u32 eip);
    void SetDisassemblerRecord(u32 linear, I386_Disassembler_Record* record);
    void ClearDisassemblerPages();
    void PushCallStack(u16 src_cs, u32 src_base, bool src_code32, u32 src, u32 back, I386_Call_Type type, u8 vector);
    void PopCallStack();
    bool TrackCall(bool completed, u16 cs, u32 base, bool code32);
    bool TrackReturn(bool completed);
    bool DeferIO();
    bool SynchronizeIOAccess();
    u32 RunRepeatBatch(u32 budget, u32& clocks);
    u32 RunRepeatAccesses(const u8* input, u8* output, u32 source, u32 destination, u32 elements, u32 size,
        u32 iteration_clocks, bool move, bool reverse);
    void CompleteFault(u16 old_task);
#if !defined(GT_DISABLE_DYNAREC)
    template<int timing, bool queued>
    I386_Run_Result RunDynarec(u32 cycle_budget, GT_Bus_Access_Context& context, bool nmi_pending, bool intr_pending);
    void FlushDynarec();
    bool EnterDynarecShadow(const DynarecBlock& block);
    DynarecBlock* FindDynarecBlock(u8 entry, bool fetch);
    u32 LookupDynarecBlock(const u8* host, u32 eip, u64 key) const;
    bool IsDynarecBlockStart(const u8* host, u32 eip, u64 key) const;
    u32 CountTargetComponents(const u8* bytes, u32 count, bool& truncated) const;
    void CompileDynarecBlock(DynarecBlock& block, u32 available);
    bool VerifyDynarecBlock(DynarecBlock& block);
    void AddDynarecPageBlock(u32 index);
    void LinkDynarecBlock(u32 from, u8 slot, u32 to, u32 flags, bool page);
    void ClearDynarecLinks();
    void RemoveDynarecROMBlocks();
    void RemoveDynarecBlock(u32 index);
    void InvalidateDynarecCode(u32 offset, u32 size, bool changed);
    void EvictDynarecPage(u32 page);
    bool IsDynarecLiveWrite(const DynarecBlock& block, u32 first, u32 last, bool values) const;
    bool IsDynarecRegisterWrite(const DynarecBlock& block, u32 offset) const;
    bool IsDynarecSafeWrite(u32 page, u32 first, u32 last) const;
    void UpdateDynarecConflicts(u32 page);
    void AddDynarecConflicts(u32 page, const DynarecBlock& block);
    void AddDynarecLive(u32 page, u32 first, u32 length);
    bool FindDynarecLive(u32 page, u32 first, u32 length) const;
    bool IsDynarecLive(u32 page, u32 first, u32 last) const;
    void CoolDynarecPages();
    void CheckDynarecMemory();
    static void DynarecCodeWrite(void* context, u32 offset, u32 size, bool changed);
    s64 GetDynarecFit(const DynarecCheck& check) const;
    template<int timing>
    bool FitsDynarecBlock(const DynarecBlock& block, u64 used, u32 budget) const;
    static uintptr_t DynarecFits(I386* cpu, uintptr_t block);
    template<bool i486, bool queued>
    static uintptr_t DynarecStep(I386* cpu, uintptr_t check, uintptr_t native_clocks, uintptr_t before,
        uintptr_t settle, uintptr_t revert, uintptr_t memory, uintptr_t pairing, uintptr_t packed);
    bool Pairs586Entry(const DynarecBlock& block);
    void Fold586To(u32 weight);
    s32 GetDynarecBusTime(const DynarecBusRun& run, u32 level) const;
    static void DynarecLoadSegment(I386* cpu, uintptr_t segment, uintptr_t selector);
    template<bool i486>
    static uintptr_t DynarecBusAccess(I386* cpu, uintptr_t linear, uintptr_t access, uintptr_t check,
        uintptr_t first_mask);
    u32 GetDynarec486Clocks(u32 linear, u32 size, bool both, uintptr_t first_mask) const;
    static uintptr_t DynarecShift(I386* cpu, uintptr_t value, uintptr_t count, uintptr_t form);
    static void DynarecFlags(I386* cpu, uintptr_t form);
    void LeaveDynarecSite(const DynarecSite& site);
    template<bool i486>
    static void DynarecMultiply(I386* cpu, uintptr_t value, uintptr_t other, uintptr_t form);
    static uintptr_t DynarecDivideSlow(I386* cpu, uintptr_t value, uintptr_t form);
    static void DynarecDivide(I386* cpu, uintptr_t value, uintptr_t form);
    static void DynarecEscape(I386* cpu, uintptr_t host, uintptr_t form, uintptr_t eip, uintptr_t fewest);
    static void Dynarec586Wait(I386* cpu, uintptr_t before, uintptr_t weight, uintptr_t busy, uintptr_t first_mask);
    static void DynarecX87Settle(I386* cpu);
    static void DynarecX87Synchronize(I386* cpu);
    static uintptr_t DynarecX87Rotate(I386* cpu, uintptr_t mode, uintptr_t mask);
    static void DynarecX87Direct(I386* cpu, uintptr_t host, uintptr_t form);
    template<bool i486, bool queued>
    static uintptr_t DynarecX87SlowStore(I386* cpu, uintptr_t form, uintptr_t site);
    void GetEscapeClocks(const InstructionContext& c, u32& fewest, u32& most) const;
    template<bool i486, bool queued>
    static uintptr_t DynarecSlowStore(I386* cpu, uintptr_t value, uintptr_t site);
#if !defined(GT_DISABLE_DISASSEMBLER)
    static void DynarecCall(I386* cpu);
    static void DynarecReturn(I386* cpu);
#endif
#endif
    template<int timing, bool queued>
    I386_Run_Result RunTimed(u32 cycle_budget, GT_Bus_Access_Context& context, bool nmi_pending, bool intr_pending);
    void CopyStepException(I386_Run_Result& total) const;
    void CountInterruptShadow();
    void SkipPolling(u16 port, int width);
    void TracePoll(u16 port, int width, u32 count, u32 cycles);
    bool IsPollingLoop(u32 port, u32& steps);
    void UpdateStepMode();
    template<bool queued>
    bool ExecuteOPCode();
    template<bool queued>
    bool ExecuteOPCodeDebug(const I386_State& before);

    void UpdatePrefetchQueue();
    void UpdateRunMode();
    bool ExecuteQueuedOPCode();
    bool StartQueuedInstruction();
    bool FetchPrefetch8(InstructionContext& instruction, u8& value);
    void OpenPrefetch(u32 next, u32 available);
    void FillPrefetch(u32 start);
    void SavePrefetch();
    void SlidePrefetch(u32 next);
    u32 GetPrefetchStart(u32 next) const;
    const u8* GetPrefetchHost(u32 eip, u32& size) const;
    bool DropsPrefetch(const InstructionContext& c) const;
    bool MatchesPrefetch(u32 next) const;
    bool IsPrefetchStale(u32 next) const;
    u32 PeekPrefetch(u8* bytes) const;
    bool PeekNextPrefetch(const I386_Segment& code_segment, u32 eip, u8* bytes, u32& count) const;
    u32 GetPrefetchComponents() const;
    void SerializePrefetch(StateSerializer& serializer, int version);
#if !defined(GT_DISABLE_DISASSEMBLER)
    void DisassemblePrefetch();
#endif
#if !defined(GT_DISABLE_DYNAREC)
    bool CanRunPrefetchBlock(u32 next) const;
    void EnterPrefetchBlock(u32 next);
    void BufferPrefetch(u32 next);
    void KeepPrefetch(u32 next, const u8* bytes);
    bool ExecuteImplicitOPCode();
    bool ResumePrefetchBlock(u32 next);
#endif

    void SetRealModeSegment(I386_Segment_Register segment, u16 selector);
    void SetVM86Segment(I386_Segment_Register segment, u16 selector);
    void LoadRealCodeSegment(u16 selector, bool direct_jump);
    void UpdateSegmentFastPaths();
    void UpdateSegmentFastPaths(const I386_Segment& segment);
    void UpdateSegmentFastPath(int index);
    u8 GetDynarecSegmentKey() const;
    void UpdateExecutionMode();
    void UpdateDebugState() const;

    u32 GetRegister(int index, int width) const;
    void SetRegister(int index, int width, u32 value);
    u8 GetRegister8(int index) const;
    void SetRegister8(int index, u8 value);
    u32 GetMask(int width) const;
    u32 GetSignBit(int width) const;
    u32 Truncate(u64 value, int width) const;
    s32 SignExtend(u32 value, int width) const;

    bool StartInstruction();
    void OpenCodeWindow(u32 eip, bool fetch);
    void CloseCodeWindow();
    bool DispatchOPCode();
    bool DispatchOPCode0F();
    bool PrefixSegment(u8 segment);
    bool PrefixOperandSize();
    bool PrefixAddressSize();
    bool PrefixLock();
    bool PrefixRepeat(u8 repeat);
    template<bool passive>
    bool FetchCode8(InstructionContext& instruction, u8& value);
    template<bool passive>
    bool FetchCode16(InstructionContext& instruction, u16& value);
    template<bool passive>
    bool FetchCode32(InstructionContext& instruction, u32& value);
    bool FetchCodeSlow8(InstructionContext& instruction, u8& value);
    bool FetchCodeMemory8(InstructionContext& instruction, u8& value, const u8* queued);
    template<bool passive>
    bool DecodeModRM(InstructionContext& instruction);
    template<bool passive>
    bool DecodeImmediate(InstructionContext& instruction);
    void CalculateEffectiveOffset(InstructionContext& instruction);
    bool DecodeOperands(bool modrm, int immediate_size);
    bool DecodeOperandsSlow(bool modrm, int immediate_size);
    bool HasDirectOperands(bool modrm, int immediate_size) const;
    u32 GetOperandsLength(bool modrm, int immediate_size, const u8* window, u32 available) const;
    bool StartExecution(u32 clocks);
    bool DecodeAndStart(bool modrm, int immediate_size, u32 register_clocks, u32 memory_clocks);
    void CommitEIP(const InstructionContext& instruction);
    bool BranchTo(u32 target, int width);
    bool IsLockAllowed(const InstructionContext& instruction) const;
    bool OPCodeHasModRM(bool two_byte, u8 opcode) const;
    static int GetEncodedImmediateSize(u8 encoding, u8 opcode, u8 reg, int operand_size, int address_size);
    int GetImmediateSize(bool two_byte, u8 opcode, u8 reg, int operand_size, int address_size) const;
    bool DecodeInstructionPassive(InstructionContext& instruction, u32 eip, bool default32);
    void FillDecodeState(const InstructionContext& instruction, const u8* bytes, u32 length, I386_Decode_State& state) const;

    u32 GetMultiplySteps(u32 multiplier, int width, bool signed_multiplier) const;
    u32 GetMultiplyClocks(u32 steps, bool memory_operand) const;
    u32 GetBitScanClocks(u32 value, int width, bool reverse) const;
    u32 GetStringClocks(bool continuation) const;
    u32 GetTaskSwitchClocks(const Descriptor& descriptor, const TaskState& state, int switch_type, bool via_gate) const;
    u32 GetNextInstructionComponents() const;
    u32 GetNextInstructionComponentsChecked() const;
    u32 CountInstructionComponents(const u8* bytes, u32 count, bool& truncated) const;
    bool TranslateCodePassive(u32 linear, u32& physical) const;
    bool FetchTimingByte(TimingCursor& cursor, u8& value) const;

    u32 Add(u32 left, u32 right, u32 carry, int width);
    u32 Sub(u32 left, u32 right, u32 borrow, int width);
    u32 Logic(u32 value, int width);
    u32 ALU(int operation, u32 left, u32 right, int width);
    void SetSZP(u32 value, int width);
    u32 GetSZP(u32 value, int width) const;
    void SetMultiplyFlags(u32 multiplicand, u32 multiplier, u32 steps, int width, bool signed_multiplier);
    u32 MultiplyRM(int width, u32 operand, bool signed_multiplier);
    u32 MultiplyRegister(int reg, int width, u32 source);
    void MultiplyImmediate(int reg, int width, u32 source, u32 multiplier, u32 steps);
    bool IsDivideSlow(int width, u32 operand, bool signed_divide) const;
    bool CheckCondition(int condition) const;
    static bool EvaluateCondition(u32 eflags, int condition);
    template<int width> u32 RotateShift(u32 value, int shift_operation, u32 count);

    void SetBusContext(GT_Bus_Access_Context& context);
    void UpdateMemoryMode();
    void UpdateUserMode();
    void SetSlowMemory(bool slow);
    void SetUserMode(bool user);
    void UpdateAlignmentCheck();
    void UpdateWriteProtect();
    void UpdateTLBMasks();
    void LoadCR0(u32 value);
    void RefreshMemoryPointers();
    const u8* GetReadHost(u32 linear, u32 size);
    const u8* PeekReadHost(u32 linear, u32 size) const;
    u8* GetWriteHost(u32 linear, u32 size);
    u8* GetRMWHost(int segment, u32 offset, int width);
    u32 LoadHost(const u8* data, int width) const;
    void StoreHost(u8* data, u32 value, int width);
    u32 ReadPhysical(u32 physical, u32 size, GT_Bus_Access_Context& context);
    void WritePhysical(u32 physical, u32 value, u32 size, GT_Bus_Access_Context& context);
    bool ReadRM(const InstructionContext& instruction, int width, GT_Bus_Access_Context& context, u32& value);
    bool WriteRM(const InstructionContext& instruction, int width, u32 value, GT_Bus_Access_Context& context);
    bool ReadMemory(int segment, u32 offset, int width, GT_Bus_Access_Context& context, u32& value, bool stack = false);
    bool WriteMemory(int segment, u32 offset, int width, u32 value, GT_Bus_Access_Context& context, bool stack = false);
    bool ReadMemorySlow(int segment, u32 offset, int width, GT_Bus_Access_Context& context, u32& value, bool stack);
    bool WriteMemorySlow(int segment, u32 offset, int width, u32 value, GT_Bus_Access_Context& context, bool stack);
    bool ReadLinear(u32 linear, int width, GT_Bus_Access_Context& context, u32& value, bool supervisor);
    bool WriteLinear(u32 linear, int width, u32 value, GT_Bus_Access_Context& context, bool supervisor);
    bool ProbeMemory(int segment, u32 offset, u32 size, bool write, GT_Bus_Access_Context& context);
    bool CheckMemoryAccess(int segment, u32 offset, u32 size, bool write, GT_Bus_Access_Context& context);
    bool CheckLinearAccess(u32 linear, u32 size, bool write, GT_Bus_Access_Context& context, bool supervisor = false);
    bool LogicalToLinear(int segment, u32 offset, u32 size, bool write, bool stack, u32& linear, bool execute = false);
    bool LogicalToLinearProtected(int segment, u32 offset, u32 size, bool write, bool stack, bool execute, u32& linear);
    bool TranslateLinear(u32 linear, bool write, GT_Bus_Access_Context& context, u32& physical, bool supervisor = false);
    bool TranslateLinearPaged(u32 linear, bool write, GT_Bus_Access_Context& context, u32& physical, bool supervisor);
    bool TranslateRepeatPage(u32 linear, u32 size, bool write, u32& physical);
    bool TranslatePagedPassive(u32 linear, u32& physical) const;
    bool TranslateLinearForDebugger(u32 linear, u32& physical, u32& pde_address, u32& pte_address, u32& page_flags,
        char* reason, size_t reason_size) const;
    bool ReadPhysical32Passive(u32 physical, u32& value) const;
    const I386_Segment* FindSegment(u16 selector) const;
    static bool IsValidSegmentOffset(const I386_Segment& segment, u32 offset);

    const TLBEntry* FindTLBHost(u32 linear, bool write);
    TLBEntry& GetTLBEntry(u32 linear);
    const TLBEntry& GetTLBEntry(u32 linear) const;
    bool IsTLBHit(const TLBEntry& entry, u32 linear) const;
    void CacheTLBPages(TLBEntry& entry);
    void RefreshTLBPages(TLBEntry& entry, bool write);
    void DropTLBHostPages();
    void DropTLBKernelPages();
    void FlushTLB();
    void FillTestTLB(u32 linear_page, u32 physical_page, u8 flags);
    void WriteTestTLB(u32 set, u32 way, u32 linear_page, u32 physical_page, u8 flags);
    int FindTestTLBWay(u32 set, u32 linear_page) const;
    int GetTestTLBVictim(u32 set) const;
    void TouchTestTLBWay(u32 set, u32 way);
    bool InvalidateTLBPage(u32 linear);
    void TestTLB();
    void TestTLB486();
    void Capture486Step();
    void Apply486Clocks();
    static void Init486Forms();
    void Apply586Clocks(const Static586* known = NULL);
    static void Init586Forms();
    u32 Get586Clocks(const InstructionContext& c, bool taken) const;
    u32 Get586EscapeClocks(const InstructionContext& c, u32& busy) const;
    u32 Get586Pairing(const InstructionContext& c, u32 prefixes) const;
    u32 Get586Named(const InstructionContext& c) const;
    u32 Get586Address(const InstructionContext& c) const;
    static u32 Get586Accesses(const InstructionContext& c);
    u32 Get586Weight(const InstructionContext& c, u32 accesses) const;
    u32 Get586Penalty(bool paired) const;
    u32 Count586Prefixes(const InstructionContext& c, u32 prefixes) const;
    static bool Is586Backward(const InstructionContext& c);
    static u32 Pair586(u32 state, u32 pairing, u32 written, u32 clocks, u32 named, u32& charged);
    u32 Wait586FPU(u32 start, u32 busy);
    bool Is586FPUFree(const InstructionContext& c) const;
    u32 Fold586Memory(u32 weight);
    void UpdateBus586(const BusTiming& bus);
    static const I486_Form& Get486Form(const InstructionContext& c, u8& flags);
    u32 Get486FormClocks(const I486_Form& form, const InstructionContext& c, bool protected_mode) const;
    static u8 Get486FormWritten(const I486_Form& form, u8 flags, const InstructionContext& c);
    static int Get486FormBase(u8 flags, const InstructionContext& c);
    u32 Get486Clocks(const InstructionContext& c, bool taken) const;
    u32 Get486StringClocks(const InstructionContext& c, bool continuation) const;
    u32 Get486DataClocks(const InstructionContext& c) const;
    u32 Get486MultiplyClocks(u32 multiplier, int width, bool signed_multiplier) const;
    u32 Peek486Operand(const InstructionContext& c, int width) const;
    bool Is486Taken(const InstructionContext& c) const;
    static bool Has486Index(const InstructionContext& c);
    static int Get486Base(const InstructionContext& c);
    static u8 Get486Written(const InstructionContext& c);
    static u32 Count486Prefixes(const u8* bytes, u32 length);
    u32 Get486Misaligned() const;
    u32 Get486MisalignedOther(u8 pattern, u32 size, u32 linear) const;
    u32 Get486ExceptionClocks(u8 vector, bool vm86) const;
    u32 GetPortMode() const;

    template<int width> bool StackPush(u32 value);
    template<int width> bool StackPop(u32& value);
    bool StackPushSized(u32 value, int width, GT_Bus_Access_Context& context, int write_width = 0);
    bool StackPopSized(u32& value, int width, GT_Bus_Access_Context& context, int read_width = 0);
    u32 GetStackPointer() const;
    void SetStackPointer(u32 value);
    int GetStackAddressSize() const;
    u32 GetFarTransferLimit() const;
    bool StackHasRoom(u32 limit, u16 attributes, u32 stack, u32 bytes) const;

    static u8 GetBusPattern(const InstructionContext& instruction);
    u32 GetBusCycles(u32 size) const;
    u32 GetBusDramFold(u32 size, bool read, bool write, u32 code_row, bool i486) const;
    bool TranslateCurrentPassive(u32 linear, u32& physical) const;
    u8 GetBusPhysical(u32 linear, u32& physical) const;
    void UpdateBusCode(u8 bus_class, u32 code_base);
    u32 GetBusCodeRow(u32 eip, u32 length) const;
    u32 GetBusCodeNeed(u32 next_eip, u32 length) const;
    void AddBusCodeLines(u32 start_eip, u32 next_eip);
    void AddBusCodeLine(u32 line);
    u32 GetTransferComponents();
    u32 GetBusTransferLevel(u32 linear, u32 components, u32& add) const;
    u32 GetBusTransferRow(u32 eip) const;
    void UpdateBusTiming();
    void ApplyBusCache(BusTiming& bus) const;
    template<bool i486>
    void AddBusTime();
    template<bool i486>
    void AddBusQueue(u32 data, bool transfer, u32 clocks);
    void AddBusTransfer(bool access);
    template<bool i486>
    u32 AddBusInstructionAccesses(u8 pattern, u32 code_row, bool& transfer);
    template<bool i486>
    u32 AddBusAccess(u32 linear, u32 size, int write, u32 code_row);
    void AddBusStringElement(u32 iteration);
    u32 AddBusStringAccess(u32 linear, u32 size, int write, bool load);
    void AddBusTransferAccesses(u32 reads, u32 writes, u32 size);
    void AddBusInterrupt(u64& clocks, bool error_code);
    void PrepareBusRepeat(BusRepeat& repeat, u32 source, u32 destination, u32 size, bool move, bool reverse, u32 iteration) const;
    u64 GetBusRepeatSplit(u32 linear, u32 size, u32& cycles, u8 bus_class) const;
    u64 GetBusRepeatTime(const BusRepeat& repeat, u32 elements) const;
    u32 CountBusRepeatChanges(const BusRepeat& repeat, u32 elements, u32 size, bool move, bool reverse, u32& row) const;
    u32 LimitBusRepeat(const BusRepeat& repeat, u32 elements, u32 size, bool move, bool reverse, u32 budget, u32 iteration) const;
    u32 AddBusRepeat(const BusRepeat& repeat, u32 elements, u32 size, bool move, bool reverse);
    u32 GetBusSlowAccess(u32 physical, u32 size, bool write) const;
    void AddBusSlowAccess(u32 physical, u32 size, bool write);
    u32 CarryBusTime();
    u32 GetBusPending() const;
    void AddBusPortWait(u16 port, int write);
    bool CheckStackFrame(u32 base, u16 attributes, u32 stack, u32 items, int width, bool supervisor,
        GT_Bus_Access_Context& context);

    bool LoadSegment(int segment, u16 selector, GT_Bus_Access_Context& context, bool pop = false);
    bool LoadRealSegment(int segment, u16 selector);
    bool LoadProtectedSegment(int segment, u16 selector, GT_Bus_Access_Context& context);
    bool ReadDescriptor(u16 selector, Descriptor& descriptor, GT_Bus_Access_Context& context, u8 fault_vector = 13);
    bool ReadDescriptorNoFault(u16 selector, Descriptor& descriptor, GT_Bus_Access_Context& context, bool& valid);
    bool ReadGDTDescriptor(u16 selector, Descriptor& descriptor, GT_Bus_Access_Context& context, u8 fault_vector = 13);
    bool ReadDescriptorWords(u32 address, GT_Bus_Access_Context& context, u32& low, u32& high);
    bool IsLDTUsable() const;
    void DecodeDescriptor(u16 selector, u32 address, u32 low, u32 high, Descriptor& descriptor) const;
    void LoadDescriptorCache(u16 selector, const Descriptor& descriptor, I386_Segment& segment);
    void ClearSegmentCache(u16 selector, I386_Segment& segment);
    bool SetDescriptorAccessed(const Descriptor& descriptor, GT_Bus_Access_Context& context);
    bool SetDescriptorType(const Descriptor& descriptor, u8 type, GT_Bus_Access_Context& context);
    void ValidateDataSegmentsForPrivilege(u8 privilege);

    bool FarTransfer(u16 selector, u32 offset, int width, bool direct_jump = false);
    bool ProtectedFarTransfer(u16 selector, u32 offset, int width, bool call, u32 return_eip,
        GT_Bus_Access_Context& context, u64& clocks, bool indirect);
    bool ProtectedFarReturn(int width, u16 adjustment, GT_Bus_Access_Context& context, u64& clocks);
    bool ProtectedInterruptReturn(int width, GT_Bus_Access_Context& context, u64& clocks);
    bool TaskSwitch(u16 selector, const Descriptor& descriptor, int switch_type, u32 return_eip,
        GT_Bus_Access_Context& context, u64& clocks, bool via_gate, bool has_error_code = false, u32 error_code = 0,
        bool fault = false);
    bool TaskReturn(u32 return_eip, GT_Bus_Access_Context& context, u64& clocks);
    bool ReadTaskState(const Descriptor& descriptor, TaskState& state, GT_Bus_Access_Context& context);
    bool SaveTaskState(const I386_Segment& task, u32 return_eip, u32 saved_eflags, GT_Bus_Access_Context& context);
    bool LoadTaskSegments(const TaskState& state, GT_Bus_Access_Context& context);

    bool RaiseException(u8 vector, u8 exception_class, bool has_error_code = false, u32 error_code = 0);
    bool ResolveException(GT_Bus_Access_Context& context, I386_Run_Result& result);
    bool DeliverException(const I386_Pending_Exception& exception, u32 return_eip, GT_Bus_Access_Context& context,
        I386_Run_Result& result);
    bool CausesDoubleFault(u8 first, u8 second) const;
    bool EnterInterrupt(u8 vector, u32 return_eip, GT_Bus_Access_Context& context, bool software = false,
        bool has_error_code = false, u32 error_code = 0, bool fault = false, bool external = false, u64* clocks = NULL,
        I386_Run_Result* run_result = NULL);
    bool EnterProtectedInterrupt(u8 vector, u32 return_eip, GT_Bus_Access_Context& context, bool software,
        bool has_error_code, u32 error_code, bool fault, u64* clocks, I386_Run_Result* run_result,
        u32& saved_return_eip);
    bool ReadInterruptDescriptor(u8 vector, Descriptor& descriptor, GT_Bus_Access_Context& context);
    bool ReadPrivilegeStack(u8 privilege, u32& stack, u16& selector, GT_Bus_Access_Context& context);
    bool CheckIOPermission(u16 port, int width, GT_Bus_Access_Context& context, bool& allowed);
    u8 GetIOPrivilegeLevel() const;
    bool CheckInstructionBreakpoint();
    void RecordDataBreakpoints(u32 linear, u32 size, bool write);
    void RecordDebuggerAccess(u32 linear, u32 size, bool write);
    void ResetVBlankWatch();
    void RecordDebuggerIO(u16 port, u32 value, u32 size, bool write);
    void RecordDebuggerInterrupt(u8 vector, bool software, bool external, u32 from, bool has_error_code, u32 error_code);
    void SaveTraceSource();
    NO_INLINE GT_Trace_Entry* TraceCPUEvent(u8 event, u8 cause, u32 old_value, u32 new_value, u32 extra);
    NO_INLINE void TraceDeniedIO(u16 port, int width, bool write);
    NO_INLINE GT_Trace_Entry* TraceException(u8 event, const I386_Pending_Exception& exception, u32 return_eip,
        u8 next_vector);
    bool ExecuteIRET();
    void TraceInterrupt(u8 vector, u8 event, u8 line, u32 from, bool has_error_code, u32 error_code);
    void TraceInterruptText(u8 vector, GT_Trace_Entry* entry) const;
    void TraceInstruction();
    void RecordDebuggerHit(bool interrupt, u8 type, u8 space, u32 address, u32 size, u8 vector, u8 source,
        u8 line = 0xFF, bool dma = false);
    bool IsRunToStackReached() const;
    bool CheckExecuteBreakpoints(bool regular, bool run_to);
    void UpdateExecuteFilter();

    bool DecodeInstructionForDebugger(const I386_Segment& code_segment, u32 eip, I386_Decode_State& state);
    bool DecodeInstructionBytes(const u8* bytes, u32 count, u32 eip, bool default32, I386_Decode_State& state);
    bool FormatDisassemblerRecord(const I386_Segment& code_segment, u32 eip, I386_Disassembler_Record& record);
    void FormatDisassemblerText(const I386_Decode_State& state, I386_Disassembler_Record& record, u32 cs_base);
    bool UpdateDisassemblerRecordBytes(I386_Disassembler_Record& record, const u8* bytes);
    I386_Disassembler_Record& GetOrCreateDisassemblerRecord(u32 linear, u16 cs, u32 eip);
    void AddLabelReference(I386_Disassembler_Record& source);
    void ReleaseLabelReference(I386_Disassembler_Record& source);
    void DisassembleAhead(const I386_Segment& code_segment, u32 start_eip, int count, int depth, int& branch_budget);

    template<int operation, int form, int width> bool OPCodes_ALU();
    template<int width, bool sign_extend> bool OPCodes_ALU_Immediate();
    template<int width, bool load> bool OPCodes_MOV_RM();
    template<int width> bool OPCodes_MOV_Immediate();
    template<int width, bool decrement> bool OPCodes_INC_DEC_Register();
    template<int condition, bool near_jump> bool OPCodes_Jcc();
    template<int width> bool OPCodes_PUSH_Register();
    template<int width> bool OPCodes_POP_Register();
    template<int width> bool OPCodes_PUSH_Immediate();
    template<int width> bool OPCodes_CALL_Near();
    template<int width> bool OPCodes_RET_Near();
    template<int width> bool OPCodes_TEST_RM();
    template<int width> bool OPCodes_LEA();
    template<int width> bool OPCodes_MOV_RM_Immediate();
    template<int width, int source> bool OPCodes_Group2();
    template<int width> bool OPCodes_Group3();
    template<int width> bool OPCodes_Group5();

    bool OPCodes_Invalid();
    bool OPCodes_PUSH_Segment();
    bool OPCodes_POP_Segment();
    bool OPCodes_DAA();
    bool OPCodes_DAS();
    bool OPCodes_AAA();
    bool OPCodes_AAS();
    bool OPCodes_PUSHA();
    bool OPCodes_POPA();
    bool OPCodes_BOUND();
    bool OPCodes_ARPL();
    bool OPCodes_IMUL_Immediate();
    bool OPCodes_String();
    bool OPCodes_XCHG_RM();
    bool OPCodes_MOV_RM_Segment();
    bool OPCodes_MOV_Segment_RM();
    bool OPCodes_POP_RM();
    bool OPCodes_NOP();
    bool OPCodes_XCHG_Accumulator();
    bool OPCodes_CBW_CWDE();
    bool OPCodes_CWD_CDQ();
    bool OPCodes_CALL_Far();
    bool OPCodes_WAIT();
    bool OPCodes_PUSHF();
    bool OPCodes_POPF();
    bool OPCodes_SAHF();
    bool OPCodes_LAHF();
    bool OPCodes_MOV_Moffs();
    bool OPCodes_TEST_Accumulator();
    bool OPCodes_LES_LDS();
    bool OPCodes_ENTER();
    bool OPCodes_LEAVE();
    bool OPCodes_RET_Far();
    bool OPCodes_INT();
    bool OPCodes_IRET();
    bool OPCodes_AAM();
    bool OPCodes_AAD();
    bool OPCodes_SALC();
    bool OPCodes_XLAT();
    bool OPCodes_Escape();
    bool EscapeCoprocessor();
    bool IsFPUErrorRaised() const;
    static bool IsMMX(u8 opcode);
    static I386_MMX_Function GetMMXFunction(u8 opcode);
    static u8 GetMMXOperation(const InstructionContext& c);
    static u32 GetMMXOperandSize(u8 operation);
    static u32 GetMMXPairing(const InstructionContext& c);
    bool CheckCoprocessorOperand(u32 size, bool write);
    bool TransferCoprocessorOperand(u8* data, u32 size, bool write);
    bool OPCodes_LOOP();
    bool OPCodes_JCXZ();
    bool OPCodes_IN();
    bool OPCodes_OUT();
    bool OPCodes_JMP_Near();
    bool OPCodes_JMP_Far();
    bool OPCodes_JMP_Short();
    bool OPCodes_HLT();
    bool OPCodes_CMC();
    bool OPCodes_CLC();
    bool OPCodes_STC();
    bool OPCodes_CLI();
    bool OPCodes_STI();
    bool OPCodes_CLD();
    bool OPCodes_STD();
    bool OPCodes_Group4();

    bool OPCodes_TEST_RM_Immediate(int width, u32 operand);
    bool OPCodes_NOT_RM(int width, u32 operand);
    bool OPCodes_NEG_RM(int width, u32 operand);
    bool OPCodes_MUL_RM(int width, u32 operand);
    bool OPCodes_IMUL_RM(int width, u32 operand);
    bool OPCodes_DIV_RM(int width, u32 operand);
    bool RaiseUnsignedDivideError(int width, u32 high, u32 low, u32 divisor);
    bool OPCodes_IDIV_RM(int width, u32 operand);
    bool SignedDivideLoop(int width, u64 dividend, u32 divisor);
    void SetSignedDivideFlags(bool negative_dividend, s32 remainder, s32 divisor, int width);
    bool OPCodes_INC_DEC_RM(int width, bool decrement);
    bool OPCodes_INC_RM(int width);
    bool OPCodes_DEC_RM(int width);
    bool OPCodes_Near_Transfer_RM(int width, bool call);
    bool OPCodes_CALL_Near_RM(int width);
    bool OPCodes_JMP_Near_RM(int width);
    bool OPCodes_Far_Transfer_Memory(int width, bool call);
    bool OPCodes_CALL_Far_Memory(int width);
    bool OPCodes_JMP_Far_Memory(int width);
    bool OPCodes_PUSH_RM(int width);

    bool ExecuteStringElement(bool& repeat);
    bool ContinueRepeat();
    void PrepareString();
    bool OPCodes_INS(int width, u32 destination_offset);
    bool OPCodes_OUTS(int width, int source_segment, u32 source_offset);
    bool OPCodes_MOVS(int width, int source_segment, u32 source_offset, u32 destination_offset);
    bool OPCodes_CMPS(int width, int source_segment, u32 source_offset, u32 destination_offset);
    bool OPCodes_STOS(int width, u32 destination_offset);
    bool WriteStringElement(int width, u32 destination_offset, u32 value);
    bool OPCodes_LODS(int width, int source_segment, u32 source_offset);
    bool OPCodes_SCAS(int width, u32 destination_offset);

    bool OPCodes0F_Group6();
    bool OPCodes0F_Group7();
    bool OPCodes0F_LAR_LSL();
    bool OPCodes0F_CLTS();
    bool OPCodes0F_LOADALL();
    bool OPCodes0F_MOV_Special();
    bool OPCodes0F_SETcc();
    bool OPCodes0F_PUSH_FS_GS();
    bool OPCodes0F_POP_FS_GS();
    bool OPCodes0F_Bit_Register();
    bool OPCodes0F_BitOperation(int operation, u32 bit_index);
    bool OPCodes0F_DoubleShift();
    bool OPCodes0F_IMUL();
    bool OPCodes0F_LoadFarPointer();
    template<int width, int source_width, bool sign_extend> bool OPCodes0F_MOVX();
    bool OPCodes0F_Group8();
    bool OPCodes0F_BitScan();
    bool OPCodes0F_INVD();
    bool OPCodes0F_CPUID();
    bool OPCodes0F_CMPXCHG();
    bool OPCodes0F_XADD();
    bool OPCodes0F_BSWAP();
    bool OPCodes0F_RDTSC();
    bool OPCodes0F_MSR();
    bool OPCodes0F_CMPXCHG8B();
    bool OPCodes0F_MMX();
    bool OPCodes0F_RDPMC();
    bool OPCodes0F_CMOVcc();
    u64 ReadTimeStamp() const;
    bool ReadMSR(u32 index, u64& value) const;
    bool GetMSR(u32 index, u64 stamp, u64& value) const;
    bool WriteMSR(u32 index, u64 value);
    void Reset686MSRs();
    static int Get686MSR(u32 index);
    static u32 Get686Uops(const InstructionContext& c);
    static u32 Get686Weight(const InstructionContext& c);
    bool Write686MSR(u32 index, u64 value);

    bool StoreSystemSelector(InstructionContext& instruction, GT_Bus_Access_Context& context, u16 selector);
    bool LoadSystemSelector(InstructionContext& instruction, GT_Bus_Access_Context& context, bool load_task_register);
    bool VerifySegmentPermission(InstructionContext& instruction, GT_Bus_Access_Context& context, bool write);
    bool StoreDescriptorTable(InstructionContext& instruction, GT_Bus_Access_Context& context, bool interrupt_table);
    bool LoadDescriptorTable(InstructionContext& instruction, GT_Bus_Access_Context& context, bool interrupt_table);
    bool MoveControlRegister(u8 special_index, u8 general_index, bool write_special, u32 value);
    bool MoveDebugRegister(u8 special_index, u8 general_index, bool write_special, u32 value);
    bool MoveTestRegister(u8 special_index, u8 general_index, bool write_special, u32 value);
    bool OPCodes_SLDT();
    bool OPCodes_STR();
    bool OPCodes_LLDT();
    bool OPCodes_LTR();
    bool OPCodes_VERR();
    bool OPCodes_VERW();
    bool OPCodes_SGDT();
    bool OPCodes_SIDT();
    bool OPCodes_LGDT();
    bool OPCodes_LIDT();
    bool OPCodes_SMSW();
    bool OPCodes_LMSW();
    bool OPCodes_INVLPG();

    bool OPCode0x00(); bool OPCode0x01(); bool OPCode0x02(); bool OPCode0x03();
    bool OPCode0x04(); bool OPCode0x05(); bool OPCode0x06(); bool OPCode0x07();
    bool OPCode0x08(); bool OPCode0x09(); bool OPCode0x0A(); bool OPCode0x0B();
    bool OPCode0x0C(); bool OPCode0x0D(); bool OPCode0x0E(); bool OPCode0x0F();
    bool OPCode0x10(); bool OPCode0x11(); bool OPCode0x12(); bool OPCode0x13();
    bool OPCode0x14(); bool OPCode0x15(); bool OPCode0x16(); bool OPCode0x17();
    bool OPCode0x18(); bool OPCode0x19(); bool OPCode0x1A(); bool OPCode0x1B();
    bool OPCode0x1C(); bool OPCode0x1D(); bool OPCode0x1E(); bool OPCode0x1F();
    bool OPCode0x20(); bool OPCode0x21(); bool OPCode0x22(); bool OPCode0x23();
    bool OPCode0x24(); bool OPCode0x25(); bool OPCode0x26(); bool OPCode0x27();
    bool OPCode0x28(); bool OPCode0x29(); bool OPCode0x2A(); bool OPCode0x2B();
    bool OPCode0x2C(); bool OPCode0x2D(); bool OPCode0x2E(); bool OPCode0x2F();
    bool OPCode0x30(); bool OPCode0x31(); bool OPCode0x32(); bool OPCode0x33();
    bool OPCode0x34(); bool OPCode0x35(); bool OPCode0x36(); bool OPCode0x37();
    bool OPCode0x38(); bool OPCode0x39(); bool OPCode0x3A(); bool OPCode0x3B();
    bool OPCode0x3C(); bool OPCode0x3D(); bool OPCode0x3E(); bool OPCode0x3F();
    bool OPCode0x40(); bool OPCode0x41(); bool OPCode0x42(); bool OPCode0x43();
    bool OPCode0x44(); bool OPCode0x45(); bool OPCode0x46(); bool OPCode0x47();
    bool OPCode0x48(); bool OPCode0x49(); bool OPCode0x4A(); bool OPCode0x4B();
    bool OPCode0x4C(); bool OPCode0x4D(); bool OPCode0x4E(); bool OPCode0x4F();
    bool OPCode0x50(); bool OPCode0x51(); bool OPCode0x52(); bool OPCode0x53();
    bool OPCode0x54(); bool OPCode0x55(); bool OPCode0x56(); bool OPCode0x57();
    bool OPCode0x58(); bool OPCode0x59(); bool OPCode0x5A(); bool OPCode0x5B();
    bool OPCode0x5C(); bool OPCode0x5D(); bool OPCode0x5E(); bool OPCode0x5F();
    bool OPCode0x60(); bool OPCode0x61(); bool OPCode0x62(); bool OPCode0x63();
    bool OPCode0x64(); bool OPCode0x65(); bool OPCode0x66(); bool OPCode0x67();
    bool OPCode0x68(); bool OPCode0x69(); bool OPCode0x6A(); bool OPCode0x6B();
    bool OPCode0x6C(); bool OPCode0x6D(); bool OPCode0x6E(); bool OPCode0x6F();
    bool OPCode0x70(); bool OPCode0x71(); bool OPCode0x72(); bool OPCode0x73();
    bool OPCode0x74(); bool OPCode0x75(); bool OPCode0x76(); bool OPCode0x77();
    bool OPCode0x78(); bool OPCode0x79(); bool OPCode0x7A(); bool OPCode0x7B();
    bool OPCode0x7C(); bool OPCode0x7D(); bool OPCode0x7E(); bool OPCode0x7F();
    bool OPCode0x80(); bool OPCode0x81(); bool OPCode0x82(); bool OPCode0x83();
    bool OPCode0x84(); bool OPCode0x85(); bool OPCode0x86(); bool OPCode0x87();
    bool OPCode0x88(); bool OPCode0x89(); bool OPCode0x8A(); bool OPCode0x8B();
    bool OPCode0x8C(); bool OPCode0x8D(); bool OPCode0x8E(); bool OPCode0x8F();
    bool OPCode0x90(); bool OPCode0x91(); bool OPCode0x92(); bool OPCode0x93();
    bool OPCode0x94(); bool OPCode0x95(); bool OPCode0x96(); bool OPCode0x97();
    bool OPCode0x98(); bool OPCode0x99(); bool OPCode0x9A(); bool OPCode0x9B();
    bool OPCode0x9C(); bool OPCode0x9D(); bool OPCode0x9E(); bool OPCode0x9F();
    bool OPCode0xA0(); bool OPCode0xA1(); bool OPCode0xA2(); bool OPCode0xA3();
    bool OPCode0xA4(); bool OPCode0xA5(); bool OPCode0xA6(); bool OPCode0xA7();
    bool OPCode0xA8(); bool OPCode0xA9(); bool OPCode0xAA(); bool OPCode0xAB();
    bool OPCode0xAC(); bool OPCode0xAD(); bool OPCode0xAE(); bool OPCode0xAF();
    bool OPCode0xB0(); bool OPCode0xB1(); bool OPCode0xB2(); bool OPCode0xB3();
    bool OPCode0xB4(); bool OPCode0xB5(); bool OPCode0xB6(); bool OPCode0xB7();
    bool OPCode0xB8(); bool OPCode0xB9(); bool OPCode0xBA(); bool OPCode0xBB();
    bool OPCode0xBC(); bool OPCode0xBD(); bool OPCode0xBE(); bool OPCode0xBF();
    bool OPCode0xC0(); bool OPCode0xC1(); bool OPCode0xC2(); bool OPCode0xC3();
    bool OPCode0xC4(); bool OPCode0xC5(); bool OPCode0xC6(); bool OPCode0xC7();
    bool OPCode0xC8(); bool OPCode0xC9(); bool OPCode0xCA(); bool OPCode0xCB();
    bool OPCode0xCC(); bool OPCode0xCD(); bool OPCode0xCE(); bool OPCode0xCF();
    bool OPCode0xD0(); bool OPCode0xD1(); bool OPCode0xD2(); bool OPCode0xD3();
    bool OPCode0xD4(); bool OPCode0xD5(); bool OPCode0xD6(); bool OPCode0xD7();
    bool OPCode0xD8(); bool OPCode0xD9(); bool OPCode0xDA(); bool OPCode0xDB();
    bool OPCode0xDC(); bool OPCode0xDD(); bool OPCode0xDE(); bool OPCode0xDF();
    bool OPCode0xE0(); bool OPCode0xE1(); bool OPCode0xE2(); bool OPCode0xE3();
    bool OPCode0xE4(); bool OPCode0xE5(); bool OPCode0xE6(); bool OPCode0xE7();
    bool OPCode0xE8(); bool OPCode0xE9(); bool OPCode0xEA(); bool OPCode0xEB();
    bool OPCode0xEC(); bool OPCode0xED(); bool OPCode0xEE(); bool OPCode0xEF();
    bool OPCode0xF0(); bool OPCode0xF1(); bool OPCode0xF2(); bool OPCode0xF3();
    bool OPCode0xF4(); bool OPCode0xF5(); bool OPCode0xF6(); bool OPCode0xF7();
    bool OPCode0xF8(); bool OPCode0xF9(); bool OPCode0xFA(); bool OPCode0xFB();
    bool OPCode0xFC(); bool OPCode0xFD(); bool OPCode0xFE(); bool OPCode0xFF();

    bool OPCode0F_0x00(); bool OPCode0F_0x01(); bool OPCode0F_0x02(); bool OPCode0F_0x03();
    bool OPCode0F_0x06(); bool OPCode0F_0x07(); bool OPCode0F_0x08(); bool OPCode0F_0x09();
    bool OPCode0F_0x10(); bool OPCode0F_0x11(); bool OPCode0F_0x12();
    bool OPCode0F_0x13(); bool OPCode0F_0x20(); bool OPCode0F_0x21(); bool OPCode0F_0x22();
    bool OPCode0F_0x23(); bool OPCode0F_0x24(); bool OPCode0F_0x26(); bool OPCode0F_0x30();
    bool OPCode0F_0x31(); bool OPCode0F_0x32(); bool OPCode0F_0x33(); bool OPCode0F_0x80();
    bool OPCode0F_0x81(); bool OPCode0F_0x82(); bool OPCode0F_0x83(); bool OPCode0F_0x84();
    bool OPCode0F_0x85(); bool OPCode0F_0x86(); bool OPCode0F_0x87(); bool OPCode0F_0x88();
    bool OPCode0F_0x89(); bool OPCode0F_0x8A(); bool OPCode0F_0x8B(); bool OPCode0F_0x8C();
    bool OPCode0F_0x8D(); bool OPCode0F_0x8E(); bool OPCode0F_0x8F(); bool OPCode0F_0x90();
    bool OPCode0F_0x91(); bool OPCode0F_0x92(); bool OPCode0F_0x93(); bool OPCode0F_0x94();
    bool OPCode0F_0x95(); bool OPCode0F_0x96(); bool OPCode0F_0x97(); bool OPCode0F_0x98();
    bool OPCode0F_0x99(); bool OPCode0F_0x9A(); bool OPCode0F_0x9B(); bool OPCode0F_0x9C();
    bool OPCode0F_0x9D(); bool OPCode0F_0x9E(); bool OPCode0F_0x9F(); bool OPCode0F_0xA0();
    bool OPCode0F_0xA1(); bool OPCode0F_0xA2(); bool OPCode0F_0xA3(); bool OPCode0F_0xA4(); bool OPCode0F_0xA5();
    bool OPCode0F_0xA8(); bool OPCode0F_0xA9(); bool OPCode0F_0xAB(); bool OPCode0F_0xAC();
    bool OPCode0F_0xAD(); bool OPCode0F_0xAF(); bool OPCode0F_0xB0(); bool OPCode0F_0xB1();
    bool OPCode0F_0xB2(); bool OPCode0F_0xB3();
    bool OPCode0F_0xB4(); bool OPCode0F_0xB5(); bool OPCode0F_0xB6(); bool OPCode0F_0xB7();
    bool OPCode0F_0xBA(); bool OPCode0F_0xBB(); bool OPCode0F_0xBC(); bool OPCode0F_0xBD();
    bool OPCode0F_0xBE(); bool OPCode0F_0xBF(); bool OPCode0F_0xC0(); bool OPCode0F_0xC1();
    bool OPCode0F_0xC7();
    bool OPCode0F_0xC8(); bool OPCode0F_0xC9(); bool OPCode0F_0xCA(); bool OPCode0F_0xCB();
    bool OPCode0F_0xCC(); bool OPCode0F_0xCD(); bool OPCode0F_0xCE(); bool OPCode0F_0xCF();

private:
    const u8* const* m_read_pages;
    u8* const* m_write_pages;
    u32 m_memory_generation;
    u32 m_io_start_cycles;
    bool m_slow_memory;
    bool m_user_mode;
    u8 m_default_size;
    bool m_stack32;
    s64 m_code_limit;
    s64 m_read_limits[I386_SEGMENT_COUNT];
    s64 m_write_limits[I386_SEGMENT_COUNT];
    u32 m_low_limits[I386_SEGMENT_COUNT];
    u8 m_low_limit_segments;
    u8 m_flat_segments;
    u8 m_aligned_segments;
    GT_Bus_Access_Context* m_bus_context;
    StepState m_step;

    I386_State m_state;
    bool m_external_event;

    u8 m_debug_data_breakpoints;

    I386_Pending_Exception m_exception;
    StringContext m_string;

    const u8* m_code_window;
    u32 m_code_window_eip;
    u32 m_code_window_size;
    const u8* m_fetch_pointer;
    u32 m_fetch_remaining;
    u8 m_address_clocks;
    bool m_debug_step;
    bool m_step_slow;
    InstructionContext m_instruction;
    InstructionContext m_instruction_defaults;

    Memory* m_memory;
    IO* m_io;

#if defined(GT_TESTS)
    bool m_instruction_restored;
#endif
    const u8* m_passive_bytes;
    u32 m_passive_count;
    u32 m_passive_index;

    I386_Run_Result m_step_exception;

    mutable I386_Debug_State m_debug_state;

    u8 m_segment_access_flags[I386_SEGMENT_COUNT];

#if !defined(GT_DISABLE_DYNAREC)
    bool m_dynarec_enabled;
    bool m_dynarec_failed;
    ExecMemory* m_dynarec_memory;
    DynarecEntry m_dynarec_entry;
    const u8* m_dynarec_exit;
    const u8* m_dynarec_link;
    const u8* m_dynarec_page_link;
    u32 m_dynarec_code_start;
    u32 m_dynarec_code_used;
    DynarecBlock* m_dynarec_blocks;
    u32 m_dynarec_block_count;
    u32* m_dynarec_hash;
    u8* m_dynarec_bytes;
    u32 m_dynarec_bytes_used;
    DynarecBusRun* m_dynarec_bus_runs;
    u32 m_dynarec_bus_runs_used;
    DynarecCheck* m_dynarec_checks;
    DynarecIncoming* m_dynarec_incoming;
    u32 m_dynarec_incoming_used;
    DynarecSite* m_dynarec_sites;
    u32 m_dynarec_sites_used;
    u16* m_dynarec_lives;
    u32 m_dynarec_lives_used;
    u32 m_dynarec_leave_steps;
    u32 m_dynarec_leave_clocks;
    u32 m_dynarec_checks_used;
    u32* m_dynarec_page_blocks;
    u64* m_dynarec_page_granules;
    u8* m_dynarec_page_heat;
    u16* m_dynarec_page_writes;
    u16* m_dynarec_page_cool;
    u8* m_dynarec_page_backoff;
    u16* m_dynarec_page_quiet;
    u8* m_dynarec_page_overlaps;
    u16* m_dynarec_page_live;
    u64* m_dynarec_live_maps;
    u32 m_dynarec_live_maps_used;
    u32 m_dynarec_slow_linear;
    u32 m_dynarec_flags[4][3];
    u32 m_dynarec_page_count;
    const u8* m_dynarec_ram;
    u32 m_dynarec_region_generation;
    u32 m_dynarec_ram_generation;
    u8* m_dynarec_page_bus;
    u32 m_dynarec_page_bus_count;
    u32 m_dynarec_epoch;
    u32 m_dynarec_threshold;
    u32 m_dynarec_block_limit;
    u32 m_dynarec_flushes;
    u32 m_dynarec_invalidations;
    u32 m_dynarec_frame_compiles;
    u32 m_dynarec_frame_limit;
    u32 m_dynarec_pressure;
    u64 m_dynarec_cool_clocks;
    u32 m_dynarec_current;
    u32 m_dynarec_steps;
    u32 m_dynarec_link_block;
    u8 m_dynarec_link_slot;
    u32 m_dynarec_link_flags;
    u32 m_dynarec_link_window;
    bool m_dynarec_dirty;
    bool m_dynarec_keep_entry;
    u8 m_dynarec_alternate;
    u32 m_dynarec_alternate_eip;
    bool m_dynarec_interrupt_pending;
    u32 m_dynarec_clocks;
    u32 m_dynarec_remaining;
    u32 m_dynarec_wait;
    u32 m_dynarec_start;
    uintptr_t m_dynarec_spill;
    uintptr_t m_dynarec_temp[4];
#endif

    std::map<u32, I386_Disassembler_Record> m_disassembler_records;
    u32 m_disassembler_generation;
    I386_Disassembler_Record*** m_disassembler_pages;
    std::vector<I386_Breakpoint> m_breakpoints;
    std::vector<I386_Interrupt_Breakpoint> m_interrupt_breakpoints;
    u16 m_irq_breakpoints;
    u16 m_irq_breakpoints_disabled;
    int m_external_line;
    std::vector<I386_CallStackEntry> m_disassembler_call_stack;
    I386_Breakpoint_Hit m_breakpoint_hit_info;
    bool m_debugger_checks;
    bool m_debugger_memory_checks;
    bool m_debugger_io_checks;
    bool m_debugger_interrupt_checks;
    bool m_debugger_io_breaks;
    bool m_debugger_interrupt_breaks;
    bool m_debugger_exec_checks;
    bool m_execute_filter_all;
    u8 m_execute_filter[32];
    bool m_debugger_hit_pending;
    bool m_magic_breakpoint;
    I386_Exception_Info m_last_exception;
    TraceLogger* m_trace_logger;
    I386_Trace_Source m_trace_source;
    Profiler* m_profiler;
    u32 m_reset_edx;
    bool m_trace_cpu;
    bool m_profiler_active;
    bool m_vblank_watch_read;
    bool m_vblank_watch_write;
    u32 m_vblank_watch_address;
    bool m_vblank_watch_hit;
    bool m_vblank_watch_armed;
    u32 m_vblank_watch_misses;

    u32 m_run_to_breakpoint;
    u32 m_run_to_stack_pointer;
    u16 m_run_to_stack_selector;
    bool m_run_to_stack_check;
    u32 m_breakpoint_hit_address;
    u32 m_step_call_return_linear;
    bool m_step_call;
    bool m_task_call_entered;
    bool m_run_to_breakpoint_enabled;
    bool m_breakpoint_hit;
    bool m_run_to_hit;
    bool m_skip_breakpoint;
    u32 m_skip_breakpoint_address;

    BusTiming m_bus;
    bool m_bus_timed;
    bool m_i486_timing;
    u32 m_bus_queue;
    u32 m_bus_row;
    u32 m_bus_components;
    s32 m_bus_fraction;
    u32 m_bus_cycle_counts[GT_BUS_CLASS_COUNT][2];
    const u8* m_bus_decoded_ports;
    u32 m_bus_code_base;
    u32 m_bus_code_cost;
    u32 m_bus_code_rate;
    bool m_bus_code_dram;
    const u8* m_bus_page_class;

    PollState m_poll;
    u32 m_poll_batch;
    u32 m_poll_budget;
    u32 m_poll_steps;
    bool m_poll_active;
    u32 m_cr0_fixed;
    X87* m_x87;
    void* m_fpu_error_context;
    I386_FPU_Error_Fn m_fpu_error_callback;
    bool m_i486;
    bool m_write_protect;
    bool m_alignment_check;
    u8 m_tlb_read_mask;
    u8 m_tlb_write_mask;
    u32 m_cr0_writable;
    u32 m_eflags_ac;
    u32 m_eflags_extra;
    bool m_cpuid;
    bool m_fast_imul;
    u32 m_cache_test_registers[3];
    bool m_i586;
    bool m_i586_timing;
    bool m_game_blocks;
    bool m_game_interrupts;
    u32 m_586_pair;
    u32 m_586_fraction;
    u32 m_586_memory_wait;
    u32 m_586_wait;
    u32 m_586_device_wait[GT_BUS_CLASS_COUNT][2];
    u64 m_586_fpu_free;
    u32 m_586_site_weight;
    u32 m_586_site_mask;
    u32 m_cpuid_features;
    const u64* m_tsc_source;
    u64 m_tsc_offset;
    u64 m_msrs[I386_MSR_COUNT];
    const I386_Port_Clocks* m_port_clocks;
    bool m_486_continuation;
    u8 m_486_written;
    u32 m_486_extra;
    u32 m_486_registers[I386_REG_COUNT];
    BusTiming m_bus_table;
    bool m_bus_table_valid;
    bool m_board_cache;
    u32 m_486_bus_clocks;
    bool m_486_protected;
    u8 m_486_prefixes;
    u32 m_board_cacheable;
    u32 m_bus_line_mask;
    u32 m_bus_lines[I386_BUS_LINES];

    // Last, so the fields compiled code reads keep short offsets. The fills list the entries made valid since a flush,
    // the kernel ones those whose host pages give the supervisor more than a user
    TLBEntry m_tlb[I386_TLB_SIZE];
    u16 m_tlb_fills[I386_TLB_SIZE];
    u32 m_tlb_fill_count;
    u16 m_tlb_kernel[I386_TLB_KERNEL_SIZE];
    u32 m_tlb_kernel_count;
    TLBEntry m_tlb_test[I386_TLB_TEST_SIZE];
    u8 m_tlb_test_plru[I386_TLB_TEST_SETS];

    u8 m_run_mode;
    bool m_prefetch_enabled;
    bool m_prefetch_saved;
    u8 m_prefetch_state;
    u32 m_prefetch_size;
    u32 m_prefetch_origin;
    u32 m_prefetch_count;
    u8 m_prefetch_bytes[I386_PREFETCH_SIZE];
    u8 m_prefetch_saved_bytes[I386_PREFETCH_SIZE];
    u32 m_cr4_writable;
    bool m_mmx;
    bool m_i686;
    u64 m_686_msrs[I686_MSR_COUNT];
};

static const u32 k_i386_poll_max_instructions = 16;
static const u8 k_i386_nmi_vector = 2;
static const int k_i386_run_queued = 8;
static const u32 k_i386_prefetch_keep = 4;
static const u32 k_i386_prefetch_ahead = I386_PREFETCH_SIZE + 16;
static const u32 k_i386_disassembler_pages = 0x100000;
static const u32 k_i386_disassembler_page_size = 0x1000;

static const u8 k_i386_flat_segments = (1 << I386_SEGMENT_ES) | (1 << I386_SEGMENT_SS) | (1 << I386_SEGMENT_DS);
static const u8 k_dynarec_key_flat = 0x20;
static const u8 k_dynarec_key_aligned = 0x40;
static const u8 k_i386_segment_fast_read = 0x01;
static const u8 k_i386_segment_fast_write = 0x02;
static const u8 k_i386_segment_fast_execute = 0x04;

static const u32 k_i486_keep = 0xFFFFFFFFU;
static const u32 k_i486_data = 0xFFFFFFFEU;

static const u8 k_i386_tlb_valid = 0x01;
static const u32 k_i386_cr4_tsd = 0x00000004;
static const u32 k_i386_cr4_pce = 0x00000100;
static const u32 k_i386_cr4_writable = 0x0000005F;
static const u32 k_i586_msr_counter = 0x12;
static const u32 k_i686_msr_counter = 0xC1;
static const u32 k_i686_mispredict = 3;
static const u32 k_i586_fpu_busy = 70;
static const u32 k_i586_open = 0x01;
static const u32 k_i586_push = 0x02;
static const u32 k_i586_pop = 0x04;
static const u32 k_i586_fx = 0x08;
static const u32 k_i586_rmw = 0x10;
static const u32 k_i586_fmul = 0x20;
static const u32 k_i586_paired = 0x40;
static const u32 k_i586_fxch = 0x80;
static const u32 k_i586_single = 0x100;
static const u32 k_i586_alone = 0x200;
static const u8 k_mmx_movd_load = 0x6E;
static const u8 k_mmx_emms = 0x77;
static const u8 k_mmx_movd_store = 0x7E;
static const u8 k_mmx_movq_store = 0x7F;
static const u8 k_mmx_movq_load = 0x6F;
static const u8 k_mmx_shift_right = 0xD3;
static const u8 k_mmx_and = 0xDB;
static const u8 k_mmx_and_not = 0xDF;
static const u8 k_mmx_or = 0xEB;
static const u8 k_mmx_xor = 0xEF;
static const u8 k_mmx_shift_left = 0xF3;
static const int k_i586_mmx_position = 10;
static const u32 k_i586_mmx = 0x01;
static const u32 k_i586_mmx_shift = 0x02;
static const u32 k_i586_mmx_multiply = 0x04;
static const u32 k_i586_mmx_memory = 0x08;
static const u32 k_i586_mmx_written = 0x80;
static const u32 k_i586_mmx_read = 0x800;
static const u32 k_i586_np = 0;
static const u32 k_i586_uv = 1;
static const u32 k_i586_pu = 2;
static const u32 k_i586_pv = 3;
static const u32 k_i586_unknown = 0xFFFFFFFFU;
static const u32 k_i586_checked = 0xFFFFFFFEU;
static const u16 k_dynarec_live_register = 0xF000;
static const u32 k_dynarec_max_lives = 128;
static const u8 k_i386_tlb_user = 0x02;
static const u8 k_i386_tlb_writable = 0x04;
static const u8 k_i386_tlb_dirty = 0x08;
static const u8 k_i386_tlb_pwt = 0x10;
static const u8 k_i386_tlb_pcd = 0x20;

static const u32 k_i386_bus_queue = 16 << 8;
static const u32 k_i486_bus_read = 2U << 16;
static const u32 k_i386_bus_no_row = 0xFFFFFFFFU;
static const u32 k_i386_bus_row_stored = 0x80000000U;
static const u32 k_i386_bus_code_row = 0x7FFFFFFFU;
static const u32 k_i386_bus_acknowledge_ns = 2000;

enum I386_Bus_Pattern
{
    I386_BUS_NONE = 0,
    I386_BUS_READ,
    I386_BUS_WRITE,
    I386_BUS_RMW,
    I386_BUS_PUSH,
    I386_BUS_POP,
    I386_BUS_PUSH_READ,
    I386_BUS_POP_WRITE,
    I386_BUS_MOFFS_READ,
    I386_BUS_MOFFS_WRITE,
    I386_BUS_STRING,
    I386_BUS_CALL,
    I386_BUS_RET,
    I386_BUS_JUMP,
    I386_BUS_JCC,
    I386_BUS_LOOP,
    I386_BUS_CALL_RM,
    I386_BUS_JUMP_RM,
    I386_BUS_FAR,
    I386_BUS_PUSHA,
    I386_BUS_POPA,
    I386_BUS_ENTER,
    I386_BUS_LEAVE,
    I386_BUS_XLAT,
    I386_BUS_READ_FAR,
    I386_BUS_BOUND,
    I386_BUS_DESC_READ,
    I386_BUS_DESC_WRITE,
    I386_BUS_ESC,
    I386_BUS_GROUP = 32
};

static const u8 k_i386_bus_pattern_mask = 0x3F;
static const u8 k_i386_bus_byte = 0x40;
static const u8 k_i386_bus_word = 0x80;

static const u8 k_i386_immediate_byte = 1;
static const u8 k_i386_immediate_word = 2;
static const u8 k_i386_immediate_enter = 3;
static const u8 k_i386_immediate_operand = 4;
static const u8 k_i386_immediate_far = 5;
static const u8 k_i386_immediate_address = 6;
static const u8 k_i386_immediate_group3 = 7;
static const u8 k_i386_immediate_mask = 0x0F;
static const u8 k_i386_encoding_prefix = 0x40;
static const u8 k_i386_encoding_modrm = 0x80;

#include "i386_memory_inline.h"
#include "i386_inline.h"
#include "i386_decode_inline.h"
#include "i386_bus_inline.h"
#include "i386_run_inline.h"

#endif /* I386_H */
