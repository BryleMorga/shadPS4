// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>

#include <gtest/gtest.h>

#include "core/cpu/aarch64_jit.h"

namespace {

using Core::Arm64Jit::ExecutionError;
using Core::Arm64Jit::GuestState;
using Core::Arm64Jit::TranslateBlock;
using Core::Arm64Jit::TranslationError;

constexpr std::array<u8, 11> MovImmediateAndReturn{
    0x48, 0xb8, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0xc3,
};

TEST(Arm64Jit, TranslatesMovImmediateAndRet) {
    const auto translation = TranslateBlock(MovImmediateAndReturn, 0x1000);

    ASSERT_TRUE(translation.Succeeded());
    EXPECT_EQ(translation.end_address, 0x100b);
    EXPECT_EQ(translation.code, (std::vector<u32>{
                                    0xd503245f,
                                    0xaa0003e9,
                                    0xd28ef10a,
                                    0xf2aaacca,
                                    0xf2c6688a,
                                    0xf2e2244a,
                                    0xf900012a,
                                    0xf940112b,
                                    0xf940016c,
                                    0x9100216b,
                                    0xf900112b,
                                    0xf900412c,
                                    0xd65f03c0,
                                }));
}

TEST(Arm64Jit, RejectsUnsupportedInstructionWithoutCode) {
    constexpr std::array<u8, 12> bytes{
        0x48, 0xb8, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x90, 0xc3,
    };

    const auto translation = TranslateBlock(bytes, 0x2000);

    EXPECT_EQ(translation.error, TranslationError::UnsupportedInstruction);
    EXPECT_EQ(translation.error_address, 0x200a);
    EXPECT_TRUE(translation.code.empty());
    GuestState state{};
    EXPECT_EQ(ExecuteBlock(translation, state), ExecutionError::InvalidBlock);
}

TEST(Arm64Jit, RejectsTruncatedInstruction) {
    constexpr std::array<u8, 4> bytes{0x48, 0xb8, 0x01, 0x02};

    const auto translation = TranslateBlock(bytes, 0x3000);

    EXPECT_EQ(translation.error, TranslationError::InvalidInstruction);
    EXPECT_EQ(translation.error_address, 0x3000);
    EXPECT_TRUE(translation.code.empty());
}

TEST(Arm64Jit, RequiresReturnTerminator) {
    constexpr std::array<u8, 10> bytes{
        0x48, 0xb8, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
    };

    const auto translation = TranslateBlock(bytes, 0x4000);

    EXPECT_EQ(translation.error, TranslationError::MissingReturn);
    EXPECT_EQ(translation.error_address, 0x400a);
    EXPECT_TRUE(translation.code.empty());
}

TEST(Arm64Jit, ExecutesTranslatedBlockOrRejectsUnsupportedHost) {
    constexpr u64 guest_return_address = 0x12345678;
    const auto translation = TranslateBlock(MovImmediateAndReturn, 0x5000);
    ASSERT_TRUE(translation.Succeeded());
    GuestState state{};
    std::array<u64, 1> guest_stack{guest_return_address};
    state.gpr[4] = reinterpret_cast<VAddr>(guest_stack.data());

#if defined(__aarch64__) && (defined(__linux__) || defined(__ANDROID__))
    ASSERT_EQ(ExecuteBlock(translation, state), ExecutionError::None);
    EXPECT_EQ(state.gpr[0], 0x1122334455667788);
    EXPECT_EQ(state.gpr[4], reinterpret_cast<VAddr>(guest_stack.data()) + sizeof(u64));
    EXPECT_EQ(state.rip, guest_return_address);
#else
    EXPECT_EQ(ExecuteBlock(translation, state), ExecutionError::UnsupportedHost);
#endif
}

} // namespace
