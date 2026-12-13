#pragma once
#include <intrin.h>
#include <cstdlib>
#include <cstring>
#include <immintrin.h>

#ifdef __AVX__
#error "Build the dispatcher for baseline x64. Do not enable AVX globally."
#endif

// CPUID.01H:ECX and CPUID.07H:EBX bits used by the accelerated kernels.
constexpr unsigned bit_SSE3=1u, bit_SSSE3=1u<<9, bit_FMA=1u<<12,
    bit_SSE4_1=1u<<19, bit_SSE4_2=1u<<20, bit_OSXSAVE=1u<<27,
    bit_AVX=1u<<28, bit_F16C=1u<<29;
constexpr unsigned bit_AVX2=1u<<5, bit_AVX512F=1u<<16;
enum class Isa { SSE2, AVX2, AVX512 };
inline constexpr Isa select_isa(unsigned leaf1, unsigned leaf7, unsigned xcr0) {
    constexpr unsigned needed = bit_OSXSAVE | bit_AVX | bit_F16C | bit_FMA |
                                bit_SSE3 | bit_SSSE3 | bit_SSE4_1 | bit_SSE4_2;
    // XMM and YMM must be saved by the OS. AVX-512 also requires opmask and both ZMM states.
    if ((leaf1 & needed) != needed || !(leaf7 & bit_AVX2) || (xcr0 & 0x06) != 0x06)
        return Isa::SSE2;
    return (leaf7 & bit_AVX512F) && (xcr0 & 0xe0) == 0xe0 ? Isa::AVX512 : Isa::AVX2;
}

static_assert(select_isa(~0u, ~0u, 0xe6) == Isa::AVX512);
static_assert(select_isa(~0u, ~0u, 0x06) == Isa::AVX2);
static_assert(select_isa(~0u, ~bit_AVX512F, 0xe6) == Isa::AVX2);
static_assert(select_isa(~bit_OSXSAVE, ~0u, 0xe6) == Isa::SSE2);
static_assert(select_isa(~bit_F16C, ~0u, 0xe6) == Isa::SSE2);
static_assert(select_isa(~0u, ~0u, 0x02) == Isa::SSE2);

inline Isa detect_isa() {
    int regs[4]{};
    __cpuid(regs, 0);
    if (regs[0]<7) return Isa::SSE2;
    __cpuidex(regs, 1, 0);
    const unsigned leaf1=regs[2];
    if (!(leaf1 & bit_OSXSAVE)) return Isa::SSE2;
    __cpuidex(regs, 7, 0);
    Isa isa=select_isa(leaf1, unsigned(regs[1]), unsigned(_xgetbv(0)));
    // Test ceilings can only disable features, never enable unsupported instructions.
    if (auto limit = std::getenv("LYRICS_VOICE_MAX_ISA")) {
        if (!std::strcmp(limit, "sse2")) return Isa::SSE2;
        if (!std::strcmp(limit, "avx2") && isa == Isa::AVX512) return Isa::AVX2;
    }
    return isa;
}
inline const Isa active_isa = detect_isa();
inline const char *isa_name() {
    return active_isa == Isa::AVX512 ? "AVX-512" : active_isa == Isa::AVX2 ? "AVX2" : "SSE2";
}

// Keep the intrinsic-only paths out of baseline callers (including /O2 builds).
#define VOICE_AVX512 __declspec(noinline)
#define VOICE_AVX2 __declspec(noinline)
