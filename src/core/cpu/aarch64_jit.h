// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>

#include "common/types.h"

namespace Core::Arm64Jit {

enum class TranslationError {
    None,
    InvalidInstruction,
    UnsupportedInstruction,
    MissingReturn,
};

struct TranslationResult {
    TranslationError error{TranslationError::None};
    VAddr error_address{};
    VAddr end_address{};
    std::vector<u32> code;

    [[nodiscard]] bool Succeeded() const {
        return error == TranslationError::None;
    }
};

struct GuestState {
    std::array<u64, 16> gpr{};
    VAddr rip{};
    u64 rflags{};
};
static_assert(offsetof(GuestState, rip) == 16 * sizeof(u64));

enum class ExecutionError {
    None,
    InvalidBlock,
    UnsupportedHost,
    AllocationFailed,
    ProtectionFailed,
    ReleaseFailed,
};

TranslationResult TranslateBlock(std::span<const u8> bytes, VAddr guest_address);
ExecutionError ExecuteBlock(const TranslationResult& translation, GuestState& state);

} // namespace Core::Arm64Jit
