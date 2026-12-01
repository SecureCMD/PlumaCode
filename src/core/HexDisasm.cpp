// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/HexDisasm.h"

#include <capstone/capstone.h>

#include <memory>

#include "core/ByteBuffer.h"

namespace plumacode::disasm {

namespace {

std::pair<cs_arch, int> capstoneMode(Arch arch) {
    switch (arch) {
    case Arch::X86_16: return {CS_ARCH_X86, CS_MODE_16};
    case Arch::X86_32: return {CS_ARCH_X86, CS_MODE_32};
    case Arch::X86_64: return {CS_ARCH_X86, CS_MODE_64};
    case Arch::Arm: return {CS_ARCH_ARM, CS_MODE_ARM};
    case Arch::Thumb: return {CS_ARCH_ARM, CS_MODE_THUMB};
    case Arch::Arm64: return {CS_ARCH_ARM64, CS_MODE_ARM};
    case Arch::Mips32: return {CS_ARCH_MIPS, CS_MODE_MIPS32 | CS_MODE_LITTLE_ENDIAN};
    case Arch::Mips32Be: return {CS_ARCH_MIPS, CS_MODE_MIPS32 | CS_MODE_BIG_ENDIAN};
    case Arch::Mips64: return {CS_ARCH_MIPS, CS_MODE_MIPS64 | CS_MODE_LITTLE_ENDIAN};
    case Arch::RiscV32: return {CS_ARCH_RISCV, CS_MODE_RISCV32 | CS_MODE_RISCVC};
    case Arch::RiscV64: return {CS_ARCH_RISCV, CS_MODE_RISCV64 | CS_MODE_RISCVC};
    case Arch::Ppc64: return {CS_ARCH_PPC, CS_MODE_64 | CS_MODE_BIG_ENDIAN};
    }
    return {CS_ARCH_X86, CS_MODE_64};
}

// The immediate operand of a jump or call: where it goes.
std::optional<quint64> branchTarget(Arch arch, const cs_insn& insn) {
    const cs_detail* d = insn.detail;
    if (!d) return std::nullopt;
    switch (arch) {
    case Arch::X86_16:
    case Arch::X86_32:
    case Arch::X86_64:
        for (int i = 0; i < d->x86.op_count; ++i)
            if (d->x86.operands[i].type == X86_OP_IMM) return quint64(d->x86.operands[i].imm);
        break;
    case Arch::Arm:
    case Arch::Thumb:
        for (int i = 0; i < d->arm.op_count; ++i)
            if (d->arm.operands[i].type == ARM_OP_IMM) return quint64(quint32(d->arm.operands[i].imm));
        break;
    case Arch::Arm64:
        for (int i = 0; i < d->arm64.op_count; ++i)
            if (d->arm64.operands[i].type == ARM64_OP_IMM) return quint64(d->arm64.operands[i].imm);
        break;
    case Arch::Mips32:
    case Arch::Mips32Be:
    case Arch::Mips64:
        for (int i = 0; i < d->mips.op_count; ++i)
            if (d->mips.operands[i].type == MIPS_OP_IMM) return quint64(d->mips.operands[i].imm);
        break;
    case Arch::RiscV32:
    case Arch::RiscV64:
        // Capstone gives RISC-V's branch offsets relative to the instruction.
        for (int i = 0; i < d->riscv.op_count; ++i)
            if (d->riscv.operands[i].type == RISCV_OP_IMM) return insn.address + quint64(d->riscv.operands[i].imm);
        break;
    case Arch::Ppc64:
        for (int i = 0; i < d->ppc.op_count; ++i)
            if (d->ppc.operands[i].type == PPC_OP_IMM) return quint64(d->ppc.operands[i].imm);
        break;
    }
    return std::nullopt;
}

}  // namespace

const std::vector<Arch>& allArchs() {
    static const std::vector<Arch> all{Arch::X86_16, Arch::X86_32, Arch::X86_64, Arch::Arm,     Arch::Thumb,   Arch::Arm64,
                                       Arch::Mips32, Arch::Mips32Be, Arch::Mips64, Arch::RiscV32, Arch::RiscV64, Arch::Ppc64};
    return all;
}

QString archName(Arch arch) {
    switch (arch) {
    case Arch::X86_16: return QStringLiteral("x86, 16-bit");
    case Arch::X86_32: return QStringLiteral("x86, 32-bit");
    case Arch::X86_64: return QStringLiteral("x86-64");
    case Arch::Arm: return QStringLiteral("ARM");
    case Arch::Thumb: return QStringLiteral("ARM Thumb");
    case Arch::Arm64: return QStringLiteral("AArch64 (ARM64)");
    case Arch::Mips32: return QStringLiteral("MIPS32, little endian");
    case Arch::Mips32Be: return QStringLiteral("MIPS32, big endian");
    case Arch::Mips64: return QStringLiteral("MIPS64, little endian");
    case Arch::RiscV32: return QStringLiteral("RISC-V 32");
    case Arch::RiscV64: return QStringLiteral("RISC-V 64");
    case Arch::Ppc64: return QStringLiteral("PowerPC 64, big endian");
    }
    return {};
}

std::vector<Instruction> disassemble(Arch arch, QByteArrayView code, qint64 offset, quint64 address, int maxCount, bool att) {
    std::vector<Instruction> out;
    const auto [csArch, csMode] = capstoneMode(arch);
    csh handle = 0;
    if (cs_open(csArch, cs_mode(csMode), &handle) != CS_ERR_OK) return out;
    cs_option(handle, CS_OPT_DETAIL, CS_OPT_ON);
    cs_option(handle, CS_OPT_SKIPDATA, CS_OPT_ON);  // bytes that are no instruction, as data
    if (att && (arch == Arch::X86_16 || arch == Arch::X86_32 || arch == Arch::X86_64)) cs_option(handle, CS_OPT_SYNTAX, CS_OPT_SYNTAX_ATT);
    cs_insn* insn = cs_malloc(handle);
    const auto* bytes = reinterpret_cast<const uint8_t*>(code.data());
    size_t left = size_t(code.size());
    uint64_t at = address;
    while (int(out.size()) < maxCount && cs_disasm_iter(handle, &bytes, &left, &at, insn)) {
        Instruction i;
        i.offset = offset + qint64(insn->address - address);
        i.address = insn->address;
        i.size = int(insn->size);
        i.mnemonic = QString::fromLatin1(insn->mnemonic);
        i.operands = QString::fromLatin1(insn->op_str);
        i.data = insn->id == 0;
        if (!i.data && insn->detail) {
            i.branch = cs_insn_group(handle, insn, CS_GRP_JUMP) || cs_insn_group(handle, insn, CS_GRP_CALL);
            if (i.branch) i.target = branchTarget(arch, *insn);
        }
        out.push_back(std::move(i));
    }
    cs_free(insn, 1);
    cs_close(&handle);
    return out;
}

// --- Executables ---------------------------------------------------------------------------

std::optional<quint64> Executable::addressOf(qint64 offset) const {
    for (const Segment& s : segments)
        if (offset >= s.offset && offset < s.offset + s.size) return s.address + quint64(offset - s.offset);
    return std::nullopt;
}

std::optional<qint64> Executable::offsetOf(quint64 address) const {
    for (const Segment& s : segments)
        if (address >= s.address && address < s.address + quint64(s.size)) return s.offset + qint64(address - s.address);
    return std::nullopt;
}

namespace {

class Bytes {
public:
    Bytes(const ByteBuffer& b, bool big) : buffer_(b), big_(big) {}
    std::optional<quint64> u(qint64 at, int n) const {
        if (at < 0 || n <= 0 || at + n > buffer_.size()) return std::nullopt;
        const QByteArray b = buffer_.read(at, n);
        quint64 v = 0;
        for (int i = 0; i < n; ++i) v = v << 8 | uchar(b[big_ ? i : n - 1 - i]);
        return v;
    }
    void setBig(bool big) { big_ = big; }

private:
    const ByteBuffer& buffer_;
    bool big_;
};

constexpr int kMaxSegments = 512;

std::optional<Executable> readElf(const ByteBuffer& buffer) {
    const QByteArray ident = buffer.read(0, 16);
    if (ident.size() < 16) return std::nullopt;
    const bool wide = ident[4] == 2;
    Bytes r(buffer, ident[5] == 2);
    Executable e;
    e.format = QStringLiteral("ELF");
    const auto machine = r.u(18, 2);
    if (!machine) return std::nullopt;
    switch (*machine) {
    case 3: e.arch = Arch::X86_32; break;
    case 0x3E: e.arch = Arch::X86_64; break;
    case 0x28: e.arch = Arch::Arm; break;
    case 0xB7: e.arch = Arch::Arm64; break;
    case 8: e.arch = wide ? Arch::Mips64 : ident[5] == 2 ? Arch::Mips32Be : Arch::Mips32; break;
    case 0xF3: e.arch = wide ? Arch::RiscV64 : Arch::RiscV32; break;
    case 0x15: e.arch = Arch::Ppc64; break;
    default: break;
    }
    const auto entry = r.u(24, wide ? 8 : 4);
    const auto phoff = r.u(wide ? 32 : 28, wide ? 8 : 4);
    const auto phentsize = r.u(wide ? 54 : 42, 2);
    const auto phnum = r.u(wide ? 56 : 44, 2);
    if (phoff && phentsize && phnum) {
        for (quint64 i = 0; i < std::min<quint64>(*phnum, kMaxSegments); ++i) {
            const qint64 at = qint64(*phoff + i * *phentsize);
            if (r.u(at, 4) != std::optional<quint64>(1)) continue;  // PT_LOAD
            const auto offset = r.u(at + (wide ? 8 : 4), wide ? 8 : 4);
            const auto vaddr = r.u(at + (wide ? 16 : 8), wide ? 8 : 4);
            const auto filesz = r.u(at + (wide ? 32 : 16), wide ? 8 : 4);
            if (offset && vaddr && filesz) e.segments.push_back({qint64(*offset), qint64(*filesz), *vaddr});
        }
    }
    if (entry) e.entryOffset = e.offsetOf(*entry);
    return e;
}

std::optional<Executable> readPe(const ByteBuffer& buffer) {
    Bytes r(buffer, false);
    const auto pe = r.u(0x3C, 4);
    if (!pe || r.u(qint64(*pe), 4) != std::optional<quint64>(0x4550)) return std::nullopt;
    const qint64 coff = qint64(*pe) + 4;
    Executable e;
    e.format = QStringLiteral("PE");
    switch (r.u(coff, 2).value_or(0)) {
    case 0x14C: e.arch = Arch::X86_32; break;
    case 0x8664: e.arch = Arch::X86_64; break;
    case 0x1C0: e.arch = Arch::Arm; break;
    case 0x1C4: e.arch = Arch::Thumb; break;
    case 0xAA64: e.arch = Arch::Arm64; break;
    default: break;
    }
    const auto sections = r.u(coff + 2, 2);
    const auto optionalSize = r.u(coff + 16, 2);
    const qint64 opt = coff + 20;
    const auto magic = r.u(opt, 2);
    if (!sections || !optionalSize || !magic) return e;
    const bool plus = *magic == 0x20B;
    const auto entry = r.u(opt + 16, 4);
    const auto imageBase = plus ? r.u(opt + 24, 8) : r.u(opt + 28, 4);
    const qint64 table = opt + qint64(*optionalSize);
    for (quint64 i = 0; i < std::min<quint64>(*sections, kMaxSegments); ++i) {
        const qint64 at = table + qint64(i) * 40;
        const auto va = r.u(at + 12, 4);
        const auto rawSize = r.u(at + 16, 4);
        const auto rawPtr = r.u(at + 20, 4);
        if (va && rawSize && rawPtr) e.segments.push_back({qint64(*rawPtr), qint64(*rawSize), imageBase.value_or(0) + *va});
    }
    if (entry) e.entryOffset = e.offsetOf(imageBase.value_or(0) + *entry);
    return e;
}

std::optional<Executable> readMachO(const ByteBuffer& buffer) {
    Bytes r(buffer, false);
    const auto magic = r.u(0, 4);
    if (!magic || (*magic != 0xFEEDFACE && *magic != 0xFEEDFACF)) return std::nullopt;  // thin, little endian
    const bool wide = *magic == 0xFEEDFACF;
    Executable e;
    e.format = QStringLiteral("Mach-O");
    switch (r.u(4, 4).value_or(0)) {
    case 7: e.arch = Arch::X86_32; break;
    case 0x01000007: e.arch = Arch::X86_64; break;
    case 12: e.arch = Arch::Arm; break;
    case 0x0100000C: e.arch = Arch::Arm64; break;
    default: break;
    }
    const auto count = r.u(16, 4);
    qint64 at = wide ? 32 : 28;
    std::optional<quint64> entryOff;
    for (quint64 i = 0; count && i < std::min<quint64>(*count, kMaxSegments); ++i) {
        const auto cmd = r.u(at, 4);
        const auto size = r.u(at + 4, 4);
        if (!cmd || !size || *size < 8) break;
        if (*cmd == 0x19 || *cmd == 1) {  // LC_SEGMENT_64, LC_SEGMENT
            const bool w = *cmd == 0x19;
            const auto vmaddr = r.u(at + 24, w ? 8 : 4);
            const auto fileoff = r.u(at + (w ? 40 : 32), w ? 8 : 4);
            const auto filesize = r.u(at + (w ? 48 : 36), w ? 8 : 4);
            if (vmaddr && fileoff && filesize && *filesize > 0) e.segments.push_back({qint64(*fileoff), qint64(*filesize), *vmaddr});
        } else if (*cmd == 0x80000028) {  // LC_MAIN: the entry as a file offset
            entryOff = r.u(at + 8, 8);
        }
        at += qint64(*size);
    }
    if (entryOff) e.entryOffset = qint64(*entryOff);
    return e;
}

}  // namespace

std::optional<Executable> readExecutable(const ByteBuffer& buffer) {
    const QByteArray head = buffer.read(0, 4);
    if (head == "\x7F" "ELF") return readElf(buffer);
    if (head.startsWith("MZ")) return readPe(buffer);
    return readMachO(buffer);
}

}  // namespace plumacode::disasm
