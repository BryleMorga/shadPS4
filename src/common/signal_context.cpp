// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/arch.h"
#include "common/signal_context.h"

#include <cstddef>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#elif defined(__FreeBSD__)
#include <machine/npx.h>
#include <sys/ucontext.h>
#else
#include <sys/ucontext.h>
#endif

namespace Common {

#if defined(ARCH_ARM64) && (defined(__linux__) || defined(__ANDROID__))
namespace {

constexpr u32 EsrContextMagic = 0x45535201;
constexpr u32 DataAbortLowerEl = 0x24;
constexpr u32 DataAbortCurrentEl = 0x25;
constexpr u32 InstructionAbortLowerEl = 0x20;
constexpr u32 InstructionAbortCurrentEl = 0x21;
constexpr u64 EsrWriteNotRead = 1u << 6;

u64 GetArm64Esr(const ucontext_t* context) {
    const auto* reserved = context->uc_mcontext.__reserved;
    constexpr size_t reserved_size = sizeof(context->uc_mcontext.__reserved);
    size_t offset{};
    while (offset + 2 * sizeof(u32) <= reserved_size) {
        u32 magic{};
        u32 size{};
        std::memcpy(&magic, reserved + offset, sizeof(magic));
        std::memcpy(&size, reserved + offset + sizeof(magic), sizeof(size));
        if (magic == 0 && size == 0) {
            break;
        }
        if (size < 2 * sizeof(u32) || size > reserved_size - offset) {
            break;
        }
        if (magic == EsrContextMagic && size >= 2 * sizeof(u64)) {
            u64 esr{};
            std::memcpy(&esr, reserved + offset + 2 * sizeof(u32), sizeof(esr));
            return esr;
        }
        offset += (size + 15) & ~size_t{15};
    }
    return 0;
}

u32 GetArm64ExceptionClass(const ucontext_t* context) {
    return static_cast<u32>((GetArm64Esr(context) >> 26) & 0x3f);
}

} // namespace
#endif

void* GetRip(void* ctx) {
#if defined(_WIN32)
    return (void*)((EXCEPTION_POINTERS*)ctx)->ContextRecord->Rip;
#elif defined(__APPLE__) && defined(ARCH_X86_64)
    return (void*)((ucontext_t*)ctx)->uc_mcontext->__ss.__rip;
#elif defined(__APPLE__) && defined(ARCH_ARM64)
    return (void*)((ucontext_t*)ctx)->uc_mcontext->__ss.__pc;
#elif defined(__FreeBSD__)
    return (void*)((ucontext_t*)ctx)->uc_mcontext.mc_rip;
#elif defined(ARCH_X86_64)
    return (void*)((ucontext_t*)ctx)->uc_mcontext.gregs[REG_RIP];
#elif defined(ARCH_ARM64) && (defined(__linux__) || defined(__ANDROID__))
    return reinterpret_cast<void*>(((ucontext_t*)ctx)->uc_mcontext.pc);
#else
#error "Unsupported architecture"
#endif
}

bool IsWriteError(void* ctx) {
#if defined(_WIN32)
    return ((EXCEPTION_POINTERS*)ctx)->ExceptionRecord->ExceptionInformation[0] == 1;
#elif defined(__APPLE__) && defined(ARCH_X86_64)
    return ((ucontext_t*)ctx)->uc_mcontext->__es.__err & 0x2;
#elif defined(__APPLE__) && defined(ARCH_ARM64)
    return ((ucontext_t*)ctx)->uc_mcontext->__es.__esr & 0x40;
#elif defined(__FreeBSD__) && defined(ARCH_X86_64)
    return ((ucontext_t*)ctx)->uc_mcontext.mc_err & 0x2;
#elif defined(ARCH_X86_64)
    return ((ucontext_t*)ctx)->uc_mcontext.gregs[REG_ERR] & 0x2;
#elif defined(ARCH_ARM64) && (defined(__linux__) || defined(__ANDROID__))
    const auto* context = static_cast<ucontext_t*>(ctx);
    const u32 exception_class = GetArm64ExceptionClass(context);
    return (exception_class == DataAbortLowerEl || exception_class == DataAbortCurrentEl) &&
           (GetArm64Esr(context) & EsrWriteNotRead);
#else
#error "Unsupported architecture"
#endif
}

bool IsExecuteError(void* ctx) {
#if defined(_WIN32)
    return ((EXCEPTION_POINTERS*)ctx)->ExceptionRecord->ExceptionInformation[0] == 0xf;
#elif defined(__APPLE__) && defined(ARCH_X86_64)
    return ((ucontext_t*)ctx)->uc_mcontext->__es.__err & 0x10;
#elif defined(__FreeBSD__) && defined(ARCH_X86_64)
    return ((ucontext_t*)ctx)->uc_mcontext.mc_err & 0x10;
#elif defined(ARCH_X86_64)
    return ((ucontext_t*)ctx)->uc_mcontext.gregs[REG_ERR] & 0x10;
#elif defined(ARCH_ARM64) && (defined(__linux__) || defined(__ANDROID__))
    const u32 exception_class = GetArm64ExceptionClass(static_cast<ucontext_t*>(ctx));
    return exception_class == InstructionAbortLowerEl ||
           exception_class == InstructionAbortCurrentEl;
#else
#error "Unsupported architecture"
#endif
}

} // namespace Common
