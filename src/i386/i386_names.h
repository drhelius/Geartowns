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

#ifndef I386_NAMES_H
#define I386_NAMES_H

static const char* k_i386_opcode_names[256] =
{
/*          0                      1                      2                      3 */
/* 0x00 */  "add {Eb},{Gb}",       "add {Ev},{Gv}",       "add {Gb},{Eb}",       "add {Gv},{Ev}",
/* 0x04 */  "add al,{Ib}",         "add {eAX},{Iv}",      "push es",             "pop es",
/* 0x08 */  "or {Eb},{Gb}",        "or {Ev},{Gv}",        "or {Gb},{Eb}",        "or {Gv},{Ev}",
/* 0x0C */  "or al,{Ib}",          "or {eAX},{Iv}",       "push cs",             "@escape",

/* 0x10 */  "adc {Eb},{Gb}",       "adc {Ev},{Gv}",       "adc {Gb},{Eb}",       "adc {Gv},{Ev}",
/* 0x14 */  "adc al,{Ib}",         "adc {eAX},{Iv}",      "push ss",             "pop ss",
/* 0x18 */  "sbb {Eb},{Gb}",       "sbb {Ev},{Gv}",       "sbb {Gb},{Eb}",       "sbb {Gv},{Ev}",
/* 0x1C */  "sbb al,{Ib}",         "sbb {eAX},{Iv}",      "push ds",             "pop ds",

/* 0x20 */  "and {Eb},{Gb}",       "and {Ev},{Gv}",       "and {Gb},{Eb}",       "and {Gv},{Ev}",
/* 0x24 */  "and al,{Ib}",         "and {eAX},{Iv}",      "@prefix",             "daa",
/* 0x28 */  "sub {Eb},{Gb}",       "sub {Ev},{Gv}",       "sub {Gb},{Eb}",       "sub {Gv},{Ev}",
/* 0x2C */  "sub al,{Ib}",         "sub {eAX},{Iv}",      "@prefix",             "das",

/* 0x30 */  "xor {Eb},{Gb}",       "xor {Ev},{Gv}",       "xor {Gb},{Eb}",       "xor {Gv},{Ev}",
/* 0x34 */  "xor al,{Ib}",         "xor {eAX},{Iv}",      "@prefix",             "aaa",
/* 0x38 */  "cmp {Eb},{Gb}",       "cmp {Ev},{Gv}",       "cmp {Gb},{Eb}",       "cmp {Gv},{Ev}",
/* 0x3C */  "cmp al,{Ib}",         "cmp {eAX},{Iv}",      "@prefix",             "aas",

/* 0x40 */  "inc {rV}",            "inc {rV}",            "inc {rV}",            "inc {rV}",
/* 0x44 */  "inc {rV}",            "inc {rV}",            "inc {rV}",            "inc {rV}",
/* 0x48 */  "dec {rV}",            "dec {rV}",            "dec {rV}",            "dec {rV}",
/* 0x4C */  "dec {rV}",            "dec {rV}",            "dec {rV}",            "dec {rV}",

/* 0x50 */  "push {rV}",           "push {rV}",           "push {rV}",           "push {rV}",
/* 0x54 */  "push {rV}",           "push {rV}",           "push {rV}",           "push {rV}",
/* 0x58 */  "pop {rV}",            "pop {rV}",            "pop {rV}",            "pop {rV}",
/* 0x5C */  "pop {rV}",            "pop {rV}",            "pop {rV}",            "pop {rV}",

/* 0x60 */  "{PUSHA}",             "{POPA}",              "bound {Gv},{Ma}",     "arpl {Ew},{Gw}",
/* 0x64 */  "@prefix",             "@prefix",             "@prefix",             "@prefix",
/* 0x68 */  "push {Iv}",           "imul {Gv},{Ev},{Iv}", "push {Is}",           "imul {Gv},{Ev},{Is}",
/* 0x6C */  "insb",                "{INSv}",              "outsb",               "{OUTSv}",

/* 0x70 */  "jo {Jb}",             "jno {Jb}",            "jb {Jb}",             "jae {Jb}",
/* 0x74 */  "je {Jb}",             "jne {Jb}",            "jbe {Jb}",            "ja {Jb}",
/* 0x78 */  "js {Jb}",             "jns {Jb}",            "jp {Jb}",             "jnp {Jb}",
/* 0x7C */  "jl {Jb}",             "jge {Jb}",            "jle {Jb}",            "jg {Jb}",

/* 0x80 */  "@g1b",                "@g1v",                "@g1b",                "@g1s",
/* 0x84 */  "test {Eb},{Gb}",      "test {Ev},{Gv}",      "xchg {Eb},{Gb}",      "xchg {Ev},{Gv}",
/* 0x88 */  "mov {Eb},{Gb}",       "mov {Ev},{Gv}",       "mov {Gb},{Eb}",       "mov {Gv},{Ev}",
/* 0x8C */  "mov {EwRv},{Sw}",     "lea {Gv},{M}",        "mov {Sw},{Ew}",       "pop {Ev}",

/* 0x90 */  "nop",                 "xchg {eAX},{rV}",     "xchg {eAX},{rV}",     "xchg {eAX},{rV}",
/* 0x94 */  "xchg {eAX},{rV}",     "xchg {eAX},{rV}",     "xchg {eAX},{rV}",     "xchg {eAX},{rV}",
/* 0x98 */  "{CBW}",               "{CWD}",               "call {FAR}{Ap}",      "wait",
/* 0x9C */  "{PUSHF}",             "{POPF}",              "sahf",                "lahf",

/* 0xA0 */  "mov al,{Ob}",         "mov {eAX},{Ov}",      "mov {Ob},al",         "mov {Ov},{eAX}",
/* 0xA4 */  "movsb",               "{MOVSv}",             "cmpsb",               "{CMPSv}",
/* 0xA8 */  "test al,{Ib}",        "test {eAX},{Iv}",     "stosb",               "{STOSv}",
/* 0xAC */  "lodsb",               "{LODSv}",             "scasb",               "{SCASv}",

/* 0xB0 */  "mov {r8},{Ib}",       "mov {r8},{Ib}",       "mov {r8},{Ib}",       "mov {r8},{Ib}",
/* 0xB4 */  "mov {r8},{Ib}",       "mov {r8},{Ib}",       "mov {r8},{Ib}",       "mov {r8},{Ib}",
/* 0xB8 */  "mov {rV},{Iv}",       "mov {rV},{Iv}",       "mov {rV},{Iv}",       "mov {rV},{Iv}",
/* 0xBC */  "mov {rV},{Iv}",       "mov {rV},{Iv}",       "mov {rV},{Iv}",       "mov {rV},{Iv}",

/* 0xC0 */  "@g2bi",               "@g2vi",               "ret {Iw}",            "ret",
/* 0xC4 */  "les {Gv},{Mp}",       "lds {Gv},{Mp}",       "mov {Eb},{Ib}",       "mov {Ev},{Iv}",
/* 0xC8 */  "enter {Iw},{Ib2}",    "leave",               "retf {Iw}",           "retf",
/* 0xCC */  "int3",                "int {Ib}",            "into",                "{IRET}",

/* 0xD0 */  "@g2b1",               "@g2v1",               "@g2bc",               "@g2vc",
/* 0xD4 */  "aam {Ib}",            "aad {Ib}",            "salc",                "xlat",
/* 0xD8 */  "@x87",                "@x87",                "@x87",                "@x87",
/* 0xDC */  "@x87",                "@x87",                "@x87",                "@x87",

/* 0xE0 */  "loopne {Jb}",         "loope {Jb}",          "loop {Jb}",           "{JCXZ} {Jb}",
/* 0xE4 */  "in al,{Ib}",          "in {eAX},{Ib}",       "out {Ib},al",         "out {Ib},{eAX}",
/* 0xE8 */  "call {Jv}",           "jmp {Jv}",            "jmp {FAR}{Ap}",       "jmp {Jb}",
/* 0xEC */  "in al,dx",            "in {eAX},dx",         "out dx,al",           "out dx,{eAX}",

/* 0xF0 */  "@prefix",             "icebp",               "@prefix",             "@prefix",
/* 0xF4 */  "hlt",                 "cmc",                 "@g3b",                "@g3v",
/* 0xF8 */  "clc",                 "stc",                 "cli",                 "sti",
/* 0xFC */  "cld",                 "std",                 "@g4",                 "@g5"
};

static_assert(sizeof(k_i386_opcode_names) / sizeof(k_i386_opcode_names[0]) == 256,
    "The 80386 primary disassembly table must contain 256 entries");

struct I386_Extended_Opcode_Name
{
    u8 opcode;
    const char* name;
};

static const I386_Extended_Opcode_Name k_i386_extended_opcode_names[] =
{
    { 0x00, "@g6" },                 // Group 6: SLDT/STR/LLDT/LTR/VERR/VERW
    { 0x01, "@g7" },                 // Group 7: SGDT/SIDT/LGDT/LIDT/SMSW/LMSW
    { 0x02, "lar {Gv},{Ew}" },       // LAR r16/32,r/m16
    { 0x03, "lsl {Gv},{Ew}" },       // LSL r16/32,r/m16
    { 0x06, "clts" },                // CLTS
    { 0x07, "loadall" },             // LOADALL
    { 0x10, "umov {Eb},{Gb}" },      // UMOV r/m8,r8
    { 0x11, "umov {Ev},{Gv}" },      // UMOV r/m16/32,r16/32
    { 0x12, "umov {Gb},{Eb}" },      // UMOV r8,r/m8
    { 0x13, "umov {Gv},{Ev}" },      // UMOV r16/32,r/m16/32
    { 0x20, "mov {Rd},{Cd}" },       // MOV r32,CRn
    { 0x21, "mov {Rd},{Dd}" },       // MOV r32,DRn
    { 0x22, "mov {Cd},{Rd}" },       // MOV CRn,r32
    { 0x23, "mov {Dd},{Rd}" },       // MOV DRn,r32
    { 0x24, "mov {Rd},{Td}" },       // MOV r32,TRn
    { 0x26, "mov {Td},{Rd}" },       // MOV TRn,r32

    { 0x80, "jo {Jv}" },
    { 0x81, "jno {Jv}" },
    { 0x82, "jb {Jv}" },
    { 0x83, "jae {Jv}" },
    { 0x84, "je {Jv}" },
    { 0x85, "jne {Jv}" },
    { 0x86, "jbe {Jv}" },
    { 0x87, "ja {Jv}" },
    { 0x88, "js {Jv}" },
    { 0x89, "jns {Jv}" },
    { 0x8A, "jp {Jv}" },
    { 0x8B, "jnp {Jv}" },
    { 0x8C, "jl {Jv}" },
    { 0x8D, "jge {Jv}" },
    { 0x8E, "jle {Jv}" },
    { 0x8F, "jg {Jv}" },

    { 0x90, "seto {Eb}" },
    { 0x91, "setno {Eb}" },
    { 0x92, "setb {Eb}" },
    { 0x93, "setae {Eb}" },
    { 0x94, "sete {Eb}" },
    { 0x95, "setne {Eb}" },
    { 0x96, "setbe {Eb}" },
    { 0x97, "seta {Eb}" },
    { 0x98, "sets {Eb}" },
    { 0x99, "setns {Eb}" },
    { 0x9A, "setp {Eb}" },
    { 0x9B, "setnp {Eb}" },
    { 0x9C, "setl {Eb}" },
    { 0x9D, "setge {Eb}" },
    { 0x9E, "setle {Eb}" },
    { 0x9F, "setg {Eb}" },

    { 0xA0, "push fs" },             // PUSH FS
    { 0xA1, "pop fs" },              // POP FS
    { 0xA3, "bt {Ev},{Gv}" },        // BT r/m16/32,r16/32
    { 0xA4, "shld {Ev},{Gv},{Ib}" }, // SHLD r/m16/32,r16/32,imm8
    { 0xA5, "shld {Ev},{Gv},cl" },   // SHLD r/m16/32,r16/32,CL
    { 0xA8, "push gs" },             // PUSH GS
    { 0xA9, "pop gs" },              // POP GS
    { 0xAB, "bts {Ev},{Gv}" },       // BTS r/m16/32,r16/32
    { 0xAC, "shrd {Ev},{Gv},{Ib}" }, // SHRD r/m16/32,r16/32,imm8
    { 0xAD, "shrd {Ev},{Gv},cl" },   // SHRD r/m16/32,r16/32,CL
    { 0xAF, "imul {Gv},{Ev}" },      // IMUL r16/32,r/m16/32

    { 0xB2, "lss {Gv},{Mp}" },       // LSS r16/32,m16:16/32
    { 0xB3, "btr {Ev},{Gv}" },       // BTR r/m16/32,r16/32
    { 0xB4, "lfs {Gv},{Mp}" },       // LFS r16/32,m16:16/32
    { 0xB5, "lgs {Gv},{Mp}" },       // LGS r16/32,m16:16/32
    { 0xB6, "movzx {Gv},{Eb}" },     // MOVZX r16/32,r/m8
    { 0xB7, "movzx {Gv},{Ew}" },     // MOVZX r16/32,r/m16
    { 0xBA, "@g8" },                 // BT/BTS/BTR/BTC r/m16/32,imm8
    { 0xBB, "btc {Ev},{Gv}" },       // BTC r/m16/32,r16/32
    { 0xBC, "bsf {Gv},{Ev}" },       // BSF r16/32,r/m16/32
    { 0xBD, "bsr {Gv},{Ev}" },       // BSR r16/32,r/m16/32
    { 0xBE, "movsx {Gv},{Eb}" },     // MOVSX r16/32,r/m8
    { 0xBF, "movsx {Gv},{Ew}" }      // MOVSX r16/32,r/m16
};

static const I386_Extended_Opcode_Name k_i486_extended_opcode_names[] =
{
    { 0x08, "invd" },                // INVD
    { 0x09, "wbinvd" },              // WBINVD
    { 0xA2, "cpuid" },               // CPUID
    { 0xB0, "cmpxchg {Eb},{Gb}" },   // CMPXCHG r/m8,r8
    { 0xB1, "cmpxchg {Ev},{Gv}" },   // CMPXCHG r/m16/32,r16/32
    { 0xC0, "xadd {Eb},{Gb}" },      // XADD r/m8,r8
    { 0xC1, "xadd {Ev},{Gv}" },      // XADD r/m16/32,r16/32
    { 0xC8, "bswap {rV}" },          // BSWAP r32
    { 0xC9, "bswap {rV}" },
    { 0xCA, "bswap {rV}" },
    { 0xCB, "bswap {rV}" },
    { 0xCC, "bswap {rV}" },
    { 0xCD, "bswap {rV}" },
    { 0xCE, "bswap {rV}" },
    { 0xCF, "bswap {rV}" }
};

static const I386_Extended_Opcode_Name k_i586_extended_opcode_names[] =
{
    { 0x30, "wrmsr" },
    { 0x31, "rdtsc" },
    { 0x32, "rdmsr" },
    { 0xAA, "rsm" },
    { 0xC7, "cmpxchg8b {M64}" }
};

static const I386_Extended_Opcode_Name k_i686_extended_opcode_names[] =
{
    { 0x0B, "ud2" },
    { 0x40, "cmovo {Gv},{Ev}" },
    { 0x41, "cmovno {Gv},{Ev}" },
    { 0x42, "cmovb {Gv},{Ev}" },
    { 0x43, "cmovae {Gv},{Ev}" },
    { 0x44, "cmove {Gv},{Ev}" },
    { 0x45, "cmovne {Gv},{Ev}" },
    { 0x46, "cmovbe {Gv},{Ev}" },
    { 0x47, "cmova {Gv},{Ev}" },
    { 0x48, "cmovs {Gv},{Ev}" },
    { 0x49, "cmovns {Gv},{Ev}" },
    { 0x4A, "cmovp {Gv},{Ev}" },
    { 0x4B, "cmovnp {Gv},{Ev}" },
    { 0x4C, "cmovl {Gv},{Ev}" },
    { 0x4D, "cmovge {Gv},{Ev}" },
    { 0x4E, "cmovle {Gv},{Ev}" },
    { 0x4F, "cmovg {Gv},{Ev}" }
};

static const I386_Extended_Opcode_Name k_mmx_opcode_names[] =
{
    { 0x33, "rdpmc" },
    { 0x60, "punpcklbw {Pq},{Qd}" },
    { 0x61, "punpcklwd {Pq},{Qd}" },
    { 0x62, "punpckldq {Pq},{Qd}" },
    { 0x63, "packsswb {Pq},{Qq}" },
    { 0x64, "pcmpgtb {Pq},{Qq}" },
    { 0x65, "pcmpgtw {Pq},{Qq}" },
    { 0x66, "pcmpgtd {Pq},{Qq}" },
    { 0x67, "packuswb {Pq},{Qq}" },
    { 0x68, "punpckhbw {Pq},{Qq}" },
    { 0x69, "punpckhwd {Pq},{Qq}" },
    { 0x6A, "punpckhdq {Pq},{Qq}" },
    { 0x6B, "packssdw {Pq},{Qq}" },
    { 0x6E, "movd {Pq},{Ed}" },
    { 0x6F, "movq {Pq},{Qq}" },
    { 0x71, "@mmxw" },
    { 0x72, "@mmxd" },
    { 0x73, "@mmxq" },
    { 0x74, "pcmpeqb {Pq},{Qq}" },
    { 0x75, "pcmpeqw {Pq},{Qq}" },
    { 0x76, "pcmpeqd {Pq},{Qq}" },
    { 0x77, "emms" },
    { 0x7E, "movd {Ed},{Pq}" },
    { 0x7F, "movq {Qq},{Pq}" },
    { 0xD1, "psrlw {Pq},{Qq}" },
    { 0xD2, "psrld {Pq},{Qq}" },
    { 0xD3, "psrlq {Pq},{Qq}" },
    { 0xD5, "pmullw {Pq},{Qq}" },
    { 0xD8, "psubusb {Pq},{Qq}" },
    { 0xD9, "psubusw {Pq},{Qq}" },
    { 0xDB, "pand {Pq},{Qq}" },
    { 0xDC, "paddusb {Pq},{Qq}" },
    { 0xDD, "paddusw {Pq},{Qq}" },
    { 0xDF, "pandn {Pq},{Qq}" },
    { 0xE1, "psraw {Pq},{Qq}" },
    { 0xE2, "psrad {Pq},{Qq}" },
    { 0xE5, "pmulhw {Pq},{Qq}" },
    { 0xE8, "psubsb {Pq},{Qq}" },
    { 0xE9, "psubsw {Pq},{Qq}" },
    { 0xEB, "por {Pq},{Qq}" },
    { 0xEC, "paddsb {Pq},{Qq}" },
    { 0xED, "paddsw {Pq},{Qq}" },
    { 0xEF, "pxor {Pq},{Qq}" },
    { 0xF1, "psllw {Pq},{Qq}" },
    { 0xF2, "pslld {Pq},{Qq}" },
    { 0xF3, "psllq {Pq},{Qq}" },
    { 0xF5, "pmaddwd {Pq},{Qq}" },
    { 0xF8, "psubb {Pq},{Qq}" },
    { 0xF9, "psubw {Pq},{Qq}" },
    { 0xFA, "psubd {Pq},{Qq}" },
    { 0xFC, "paddb {Pq},{Qq}" },
    { 0xFD, "paddw {Pq},{Qq}" },
    { 0xFE, "paddd {Pq},{Qq}" }
};

#endif /* I386_NAMES_H */
