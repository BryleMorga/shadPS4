// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/cpu/aarch64_jit.h"

#include <Zydis/Zydis.h>

#include <cstring>
#include <optional>
#include <utility>

#if defined(__aarch64__) && (defined(__linux__) || defined(__ANDROID__))
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace Core::Arm64Jit {
namespace {

constexpr u32 StatePointerRegister = 9;
constexpr u32 ValueRegister = 10;
constexpr u32 StackPointerRegister = 11;
constexpr u32 ReturnAddressRegister = 12;

void Emit(std::vector<u32>& code, u32 instruction) {
    code.push_back(instruction);
}

void EmitMovImmediate(std::vector<u32>& code, u32 reg, u64 value) {
    for (u32 shift = 0; shift < 64; shift += 16) {
        const u32 imm16 = static_cast<u32>((value >> shift) & 0xffff);
        const u32 base = shift == 0 ? 0xd2800000 : 0xf2800000;
        Emit(code, base | ((shift / 16) << 21) | (imm16 << 5) | reg);
    }
}

void EmitLoad64(std::vector<u32>& code, u32 target, u32 base, u32 offset) {
    Emit(code, 0xf9400000 | ((offset / 8) << 10) | (base << 5) | target);
}

void EmitStore64(std::vector<u32>& code, u32 source, u32 base, u32 offset) {
    Emit(code, 0xf9000000 | ((offset / 8) << 10) | (base << 5) | source);
}

std::optional<u8> GetGuestRegister(ZydisRegister reg) {
    switch (reg) {
    case ZYDIS_REGISTER_RAX:
        return 0;
    case ZYDIS_REGISTER_RCX:
        return 1;
    case ZYDIS_REGISTER_RDX:
        return 2;
    case ZYDIS_REGISTER_RBX:
        return 3;
    case ZYDIS_REGISTER_RSP:
        return 4;
    case ZYDIS_REGISTER_RBP:
        return 5;
    case ZYDIS_REGISTER_RSI:
        return 6;
    case ZYDIS_REGISTER_RDI:
        return 7;
    case ZYDIS_REGISTER_R8:
        return 8;
    case ZYDIS_REGISTER_R9:
        return 9;
    case ZYDIS_REGISTER_R10:
        return 10;
    case ZYDIS_REGISTER_R11:
        return 11;
    case ZYDIS_REGISTER_R12:
        return 12;
    case ZYDIS_REGISTER_R13:
        return 13;
    case ZYDIS_REGISTER_R14:
        return 14;
    case ZYDIS_REGISTER_R15:
        return 15;
    default:
        return std::nullopt;
    }
}

TranslationResult Failure(TranslationError error, VAddr address) {
    return {
        .error = error,
        .error_address = address,
    };
}

} // namespace

TranslationResult TranslateBlock(std::span<const u8> bytes, VAddr guest_address) {
    ZydisDecoder decoder{};
    ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);

    std::vector<u32> code;
    Emit(code, 0xd503245f);
    Emit(code, 0xaa0003e0 | StatePointerRegister);
    size_t offset{};
    while (offset < bytes.size()) {
        ZydisDecodedInstruction instruction{};
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT]{};
        const auto status = ZydisDecoderDecodeFull(&decoder, bytes.data() + offset,
                                                  bytes.size() - offset, &instruction, operands);
        const VAddr instruction_address = guest_address + offset;
        if (!ZYAN_SUCCESS(status)) {
            return Failure(TranslationError::InvalidInstruction, instruction_address);
        }

        if (instruction.mnemonic == ZYDIS_MNEMONIC_MOV &&
            instruction.operand_count_visible == 2 &&
            operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER &&
            operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && operands[0].size == 64 &&
            operands[1].size == 64) {
            const auto guest_reg = GetGuestRegister(operands[0].reg.value);
            if (!guest_reg) {
                return Failure(TranslationError::UnsupportedInstruction, instruction_address);
            }
            EmitMovImmediate(code, ValueRegister, operands[1].imm.value.u);
            EmitStore64(code, ValueRegister, StatePointerRegister,
                        static_cast<u32>(*guest_reg * sizeof(u64)));
        } else if (instruction.mnemonic == ZYDIS_MNEMONIC_RET &&
                   instruction.operand_count_visible == 0) {
            constexpr u32 GuestRspOffset = static_cast<u32>(4 * sizeof(u64));
            constexpr u32 GuestRipOffset = static_cast<u32>(16 * sizeof(u64));
            EmitLoad64(code, StackPointerRegister, StatePointerRegister, GuestRspOffset);
            EmitLoad64(code, ReturnAddressRegister, StackPointerRegister, 0);
            Emit(code, 0x91000000 | (8u << 10) | (StackPointerRegister << 5) |
                           StackPointerRegister);
            EmitStore64(code, StackPointerRegister, StatePointerRegister, GuestRspOffset);
            EmitStore64(code, ReturnAddressRegister, StatePointerRegister, GuestRipOffset);
            Emit(code, 0xd65f03c0);
            return {
                .error = TranslationError::None,
                .end_address = instruction_address + instruction.length,
                .code = std::move(code),
            };
        } else {
            return Failure(TranslationError::UnsupportedInstruction, instruction_address);
        }
        offset += instruction.length;
    }
    return Failure(TranslationError::MissingReturn, guest_address + offset);
}

ExecutionError ExecuteBlock(const TranslationResult& translation, GuestState& state) {
    if (!translation.Succeeded() || translation.code.empty()) {
        return ExecutionError::InvalidBlock;
    }
#if defined(__aarch64__) && (defined(__linux__) || defined(__ANDROID__))
    const long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        return ExecutionError::AllocationFailed;
    }
    const size_t code_size = translation.code.size() * sizeof(u32);
    const size_t allocation_size =
        ((code_size + static_cast<size_t>(page_size) - 1) / static_cast<size_t>(page_size)) *
        static_cast<size_t>(page_size);
    void* memory =
        mmap(nullptr, allocation_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED) {
        return ExecutionError::AllocationFailed;
    }
    std::memcpy(memory, translation.code.data(), code_size);
    auto* begin = static_cast<char*>(memory);
    __builtin___clear_cache(begin, begin + code_size);
    if (mprotect(memory, allocation_size, PROT_READ | PROT_EXEC) != 0) {
        const int release_result = munmap(memory, allocation_size);
        return release_result == 0 ? ExecutionError::ProtectionFailed
                                   : ExecutionError::ReleaseFailed;
    }

    using NativeBlock = void (*)(GuestState*);
    reinterpret_cast<NativeBlock>(memory)(&state);
    return munmap(memory, allocation_size) == 0 ? ExecutionError::None
                                                : ExecutionError::ReleaseFailed;
#else
    (void)state;
    return ExecutionError::UnsupportedHost;
#endif
}

} // namespace Core::Arm64Jit
