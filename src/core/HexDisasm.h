// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-24: the hex editor's disassembler, with Capstone: bytes as the instructions of x86 (16, 32,
// 64 bits), ARM and Thumb, AArch64, MIPS, RISC-V and PowerPC; bytes that are no instruction
// shown as data. And what an executable (ELF, PE, Mach-O) says for it: its architecture, its
// entry point, and where its segments are loaded, to turn file offsets into addresses and back.
// In plumacodecs, as the other tools with a library of their own.

#pragma once

#include <QByteArray>
#include <QString>

#include <optional>
#include <vector>

namespace plumacode {

class ByteBuffer;

namespace disasm {

enum class Arch { X86_16, X86_32, X86_64, Arm, Thumb, Arm64, Mips32, Mips32Be, Mips64, RiscV32, RiscV64, Ppc64 };
const std::vector<Arch>& allArchs();
QString archName(Arch arch);

struct Instruction {
    qint64 offset = 0;
    quint64 address = 0;
    int size = 0;
    QString mnemonic;
    QString operands;
    bool data = false;               // bytes that are no instruction
    bool branch = false;             // a jump or a call
    std::optional<quint64> target;   // where it goes, when the instruction says
};

// At most `maxCount` instructions of `code`, which is at `offset` in the file and at `address`
// in memory. `att`: x86 in AT&T syntax instead of Intel's.
std::vector<Instruction> disassemble(Arch arch, QByteArrayView code, qint64 offset, quint64 address, int maxCount, bool att = false);

// What an executable says.
struct Segment {
    qint64 offset = 0;
    qint64 size = 0;
    quint64 address = 0;
};
struct Executable {
    QString format;  // "ELF", "PE", "Mach-O"
    std::optional<Arch> arch;
    std::optional<qint64> entryOffset;
    std::vector<Segment> segments;
    // The address of a file offset, and the offset of an address, by the segments.
    std::optional<quint64> addressOf(qint64 offset) const;
    std::optional<qint64> offsetOf(quint64 address) const;
};
std::optional<Executable> readExecutable(const ByteBuffer& buffer);

}  // namespace disasm
}  // namespace plumacode
