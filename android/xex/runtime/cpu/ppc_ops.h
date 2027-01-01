#pragma once
#include <cmath>
#include <csetjmp>
#include <cstdint>
#include <cstring>
#include <limits>

#include "ppc_context.h"

// Android links the generated code and host into one ELF library.
#define Xex_HOST_API __attribute__((visibility("default")))
#define Xex_HOST_EXPORT __attribute__((visibility("default")))
#define Xex_WEAK_FUNC(name, impl) extern "C" __attribute__((weak, alias(#impl))) void name(XexContext& __restrict, uint8_t*);
#ifdef __aarch64__
#include "arm64_intrinsics.h"
#endif

#define Xex_FUNC(name) extern "C" Xex_HOST_EXPORT void name(XexContext& __restrict ctx, uint8_t* base)
// a function too branchy for LLVM's register coalescer, which slows down faster than linearly with labels
#define Xex_UNOPTIMISED_FUNC(name) \
    extern "C" Xex_HOST_EXPORT __attribute__((optnone, noinline)) void name(XexContext& __restrict ctx, uint8_t* base)
#define Xex_EXTERN_FUNC(name) extern "C" void name(XexContext& __restrict ctx, uint8_t* base)
// [xex] trace: logs the caller and arguments on entry, r3 on return
#define Xex_TRACED_FUNC(name, impl, va)                                       \
    extern "C" void name##_traced(XexContext& __restrict ctx, uint8_t* base) { \
        ppc_trace(ctx, va, true);                                             \
        impl(ctx, base);                                                      \
        ppc_trace(ctx, va, false);                                            \
    }                                                                         \
    Xex_WEAK_FUNC(name, name##_traced)

// The Android service layer owns the GPU MMIO window.
extern thread_local uint8_t* mcla_xex_memory_base;
uint64_t mcla_xex_mmio_load(const uint8_t* pointer, unsigned size);
void mcla_xex_mmio_store(uint8_t* pointer, uint64_t value, unsigned size);
inline bool mcla_xex_is_mmio(const uint8_t* p) {
    uintptr_t offset=reinterpret_cast<uintptr_t>(p)-reinterpret_cast<uintptr_t>(mcla_xex_memory_base);
    return offset>=0x7F000000u && offset<0x80000000u;
}

// guest memory: big endian, at base + a 32 bit address
#define Xex_LD8(a) ppc_ld8(base + (uint32_t)(a))
#define Xex_LD16(a) ppc_ld16(base + (uint32_t)(a))
#define Xex_LD32(a) ppc_ld32(base + (uint32_t)(a))
#define Xex_LD64(a) ppc_ld64(base + (uint32_t)(a))
#define Xex_ST8(a, v) ppc_st8(base + (uint32_t)(a), (uint8_t)(v))
#define Xex_ST16(a, v) ppc_st16(base + (uint32_t)(a), (uint16_t)(v))
#define Xex_ST32(a, v) ppc_st32(base + (uint32_t)(a), (uint32_t)(v))
#define Xex_ST64(a, v) ppc_st64(base + (uint32_t)(a), (uint64_t)(v))
// Effective addresses wrap at 32 bits. The Android service mapping does not
// require the Windows runtime's extra aliases beyond the 4 GiB window.
#define Xex_DISP(r, d) (base + (uint32_t)((uint32_t)(r) + (d)))
// spin loops and other threads' writes: memory is reread after every backward branch
#define Xex_BARRIER() __asm__ volatile("" ::: "memory")

inline uint8_t ppc_ld8(const uint8_t* p) { return mcla_xex_is_mmio(p) ? uint8_t(mcla_xex_mmio_load(p,1)) : *p; }
inline void ppc_st8(uint8_t* p, uint8_t v) { if (mcla_xex_is_mmio(p)) mcla_xex_mmio_store(p,v,1); else *p=v; }
inline uint16_t ppc_ld16(const uint8_t* p) {
    if (mcla_xex_is_mmio(p)) return uint16_t(mcla_xex_mmio_load(p,2));
    uint16_t v;
    std::memcpy(&v, p, 2);
    return __builtin_bswap16(v);
}
inline uint32_t ppc_ld32(const uint8_t* p) {
    if (mcla_xex_is_mmio(p)) return uint32_t(mcla_xex_mmio_load(p,4));
    uint32_t v;
    std::memcpy(&v, p, 4);
    return __builtin_bswap32(v);
}
inline uint64_t ppc_ld64(const uint8_t* p) {
    if (mcla_xex_is_mmio(p)) return uint64_t(mcla_xex_mmio_load(p,8));
    uint64_t v;
    std::memcpy(&v, p, 8);
    return __builtin_bswap64(v);
}
inline void ppc_st16(uint8_t* p, uint16_t v) {
    if (mcla_xex_is_mmio(p)) { mcla_xex_mmio_store(p,v,2); return; }
    v = __builtin_bswap16(v);
    std::memcpy(p, &v, 2);
}
inline void ppc_st32(uint8_t* p, uint32_t v) {
    if (mcla_xex_is_mmio(p)) { mcla_xex_mmio_store(p,v,4); return; }
    v = __builtin_bswap32(v);
    std::memcpy(p, &v, 4);
}
inline void ppc_st64(uint8_t* p, uint64_t v) {
    if (mcla_xex_is_mmio(p)) { mcla_xex_mmio_store(p,v,8); return; }
    v = __builtin_bswap64(v);
    std::memcpy(p, &v, 8);
}

// floating point registers hold doubles; singles convert on load and store
#define Xex_LDF32(a) ppc_ldf32(base + (uint32_t)(a))
#define Xex_LDF64(a) ppc_ldf64(base + (uint32_t)(a))
#define Xex_STF32(a, v) ppc_stf32(base + (uint32_t)(a), (v))
#define Xex_STF64(a, v) ppc_stf64(base + (uint32_t)(a), (v))

inline uint64_t ppc_bits(double v) {
    uint64_t b;
    std::memcpy(&b, &v, 8);
    return b;
}
inline double ppc_double(uint64_t b) {
    double v;
    std::memcpy(&v, &b, 8);
    return v;
}
inline double ppc_ldf32(const uint8_t* p) {
    uint32_t b = ppc_ld32(p);
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}
inline double ppc_ldf64(const uint8_t* p) { return ppc_double(ppc_ld64(p)); }
inline void ppc_stf32(uint8_t* p, double v) {
    float f = float(v);
    uint32_t b;
    std::memcpy(&b, &f, 4);
    ppc_st32(p, b);
}
inline void ppc_stf64(uint8_t* p, double v) { ppc_st64(p, ppc_bits(v)); }

// stwcx./stdcx.: a store while the reservation lwarx/ldarx took still holds the value it read
inline bool ppc_store_conditional32(XexContext& ctx, uint8_t* base, uint32_t a, uint32_t v) {
    if (ctx.reserve_addr != a) return false;
    ctx.reserve_addr = 0xFFFFFFFF;
    uint32_t expected = __builtin_bswap32(uint32_t(ctx.reserve_value));
    uint32_t desired = __builtin_bswap32(v);
    return __atomic_compare_exchange_n((uint32_t*)(base + a), &expected, desired, false, __ATOMIC_SEQ_CST,
                                       __ATOMIC_SEQ_CST);
}
inline bool ppc_store_conditional64(XexContext& ctx, uint8_t* base, uint32_t a, uint64_t v) {
    if (ctx.reserve_addr != a) return false;
    ctx.reserve_addr = 0xFFFFFFFF;
    uint64_t expected = __builtin_bswap64(ctx.reserve_value);
    uint64_t desired = __builtin_bswap64(v);
    return __atomic_compare_exchange_n((uint64_t*)(base + a), &expected, desired, false, __ATOMIC_SEQ_CST,
                                       __ATOMIC_SEQ_CST);
}

// condition register fields from a compare
inline XexCr ppc_cmps(int64_t a, int64_t b, bool so) { return {a < b, a > b, a == b, so}; }
inline XexCr ppc_cmpu(uint64_t a, uint64_t b, bool so) { return {a < b, a > b, a == b, so}; }
inline XexCr ppc_cmpf(double a, double b) { return {a < b, a > b, a == b, a != a || b != b}; }

// mfcr and mtcrf: field 0 is the top nibble, lt gt eq so from bit 3 down
inline uint32_t ppc_cr_bits(XexCr c) { return uint32_t(c.lt) << 3 | uint32_t(c.gt) << 2 | uint32_t(c.eq) << 1 | c.so; }
inline XexCr ppc_cr_field(uint32_t v) { return {(v & 8) != 0, (v & 4) != 0, (v & 2) != 0, (v & 1) != 0}; }

inline uint64_t ppc_mask64(uint32_t mb, uint32_t me) {
    uint64_t begin = ~0ull >> mb;
    uint64_t end = ~0ull << (63 - me);
    return mb <= me ? begin & end : begin | end;
}

// rlw* rotate the low word with a copy of it in the high word, so a wrapping mask keeps rotated bits up there
inline uint64_t ppc_rotl32(uint64_t v, uint32_t n) {
    uint32_t r = __builtin_rotateleft32(uint32_t(v), n);
    return uint64_t(r) << 32 | r;
}

inline uint64_t ppc_cntlzw(uint64_t v) { return uint32_t(v) ? __builtin_clz(uint32_t(v)) : 32; }
inline uint64_t ppc_cntlzd(uint64_t v) { return v ? __builtin_clzll(v) : 64; }

// shifts by a register take 6 (words) or 7 (doublewords) bits of it, larger counts give zero
inline uint64_t ppc_slw(uint64_t v, uint64_t n) { return n & 0x20 ? 0 : uint32_t(uint32_t(v) << (n & 0x1F)); }
inline uint64_t ppc_srw(uint64_t v, uint64_t n) { return n & 0x20 ? 0 : uint32_t(v) >> (n & 0x1F); }
inline uint64_t ppc_sld(uint64_t v, uint64_t n) { return n & 0x40 ? 0 : v << (n & 0x3F); }
inline uint64_t ppc_srd(uint64_t v, uint64_t n) { return n & 0x40 ? 0 : v >> (n & 0x3F); }

// algebraic shifts set CA when a negative value loses one bits; counts of the word size or more give all sign bits
inline uint64_t ppc_sraw(uint64_t v, uint64_t n, uint8_t& ca) {
    int32_t x = int32_t(v);
    uint32_t s = n & 0x20 ? 31 : n & 0x1F;
    uint32_t lost = n & 0x20 ? uint32_t(x) : uint32_t(x) & ((1u << s) - 1);
    ca = x < 0 && lost != 0;
    return uint64_t(int64_t(x >> s));
}
inline uint64_t ppc_srad(uint64_t v, uint64_t n, uint8_t& ca) {
    int64_t x = int64_t(v);
    uint32_t s = n & 0x40 ? 63 : n & 0x3F;
    uint64_t lost = n & 0x40 ? uint64_t(x) : uint64_t(x) & ((1ull << s) - 1);
    ca = x < 0 && lost != 0;
    return uint64_t(x >> s);
}

// carrying adds: a + b + carry in, CA out
// CA is the carry out of the low 32 bits, as in 32 bit mode
inline uint64_t ppc_add_carry(uint64_t a, uint64_t b, uint64_t cin, uint8_t& ca) {
    ca = uint8_t((uint64_t(uint32_t(a)) + uint32_t(b) + cin) >> 32);
    return a + b + cin;
}

// divide by zero and INT_MIN / -1 give 0 instead of a host fault; the hardware leaves the result undefined
inline uint64_t ppc_divw(uint64_t a, uint64_t b) {
    int32_t x = int32_t(a);
    int32_t y = int32_t(b);
    if (y == 0 || (x == INT32_MIN && y == -1)) return 0;
    return uint32_t(x / y);
}
inline uint64_t ppc_divwu(uint64_t a, uint64_t b) { return uint32_t(b) ? uint32_t(a) / uint32_t(b) : 0; }
inline uint64_t ppc_divd(uint64_t a, uint64_t b) {
    int64_t x = int64_t(a);
    int64_t y = int64_t(b);
    if (y == 0 || (x == INT64_MIN && y == -1)) return 0;
    return uint64_t(x / y);
}
inline uint64_t ppc_divdu(uint64_t a, uint64_t b) { return b ? a / b : 0; }

inline uint64_t ppc_mulhd(uint64_t a, uint64_t b) { return uint64_t((__int128(int64_t(a)) * int64_t(b)) >> 64); }
inline uint64_t ppc_mulhdu(uint64_t a, uint64_t b) { return uint64_t((unsigned __int128)a * b >> 64); }

// single precision results: the double result rounded to single
inline double ppc_single(double v) { return double(float(v)); }
// single multiply add, rounded once as the console does when every operand holds a single; ordered compares so the
// host compiler drops the check for operands it knows are singles
inline double ppc_fmadds(double a, double c, double b) {
    float fa = float(a);
    float fc = float(c);
    float fb = float(b);
    bool singles = !(fa < a || fa > a) && !(fc < c || fc > c) && !(fb < b || fb > b);
    if (singles) return __builtin_fmaf(fa, fc, fb);
    return double(float(__builtin_fma(a, c, b)));
}

// fsel: a >= 0 picks c, anything else (NaN too) picks b
inline double ppc_fsel(double a, double b, double c) { return a >= 0.0 ? c : b; }

// fres and frsqrte are estimates on the console too; the host estimates are at least as precise
typedef float XexFloat4 __attribute__((vector_size(16)));
inline double ppc_fres(double v) {
#ifdef __aarch64__
    return vgetq_lane_f32(vrecpeq_f32(vdupq_n_f32(float(v))),0);
#else
    return __builtin_ia32_rcpss(XexFloat4{float(v),0,0,0})[0];
#endif
}
inline double ppc_frsqrte(double v) {
#ifdef __aarch64__
    return vgetq_lane_f32(vrsqrteq_f32(vdupq_n_f32(float(v))),0);
#else
    return __builtin_ia32_rsqrtss(XexFloat4{float(v),0,0,0})[0];
#endif
}

// conversions to integer saturate, NaN gives the most negative value; the integer sits in the low bits
inline double ppc_fctiw_value(double r) {
    int32_t i = INT32_MIN;
    if (r >= 2147483647.0) i = INT32_MAX;
    else if (r > -2147483649.0) i = int32_t(r);
    return ppc_double(uint32_t(i));
}
inline double ppc_fctiwz(double v) { return ppc_fctiw_value(__builtin_trunc(v)); }
inline double ppc_fctiw(double v) { return ppc_fctiw_value(__builtin_rint(v)); }
inline double ppc_fctid_value(double r) {
    int64_t i = INT64_MIN;
    if (r >= 9223372036854775807.0) i = INT64_MAX;
    else if (r >= -9223372036854775808.0) i = int64_t(r);
    return ppc_double(uint64_t(i));
}
inline double ppc_fctidz(double v) { return ppc_fctid_value(__builtin_trunc(v)); }
inline double ppc_fctid(double v) { return ppc_fctid_value(__builtin_rint(v)); }
inline double ppc_fcfid(double v) { return double(int64_t(ppc_bits(v))); }

// trap conditions: lt gt eq signed, then lt gt unsigned
inline bool ppc_trap_if(uint32_t to, int64_t a, int64_t b) {
    return ((to & 16) && a < b) || ((to & 8) && a > b) || ((to & 4) && a == b) ||
           ((to & 2) && uint64_t(a) < uint64_t(b)) || ((to & 1) && uint64_t(a) > uint64_t(b));
}

// dcbz clears a 32 byte line, dcbz128 a 128 byte one
inline void ppc_dcbz(uint8_t* base, uint32_t a, uint32_t line) { std::memset(base + (a & ~(line - 1)), 0, line); }

// runtime services, implemented in cpu/dispatch.cpp
Xex_HOST_API void ppc_icall(XexContext& ctx, uint8_t* base, uint32_t target);
Xex_HOST_API void ppc_jump_ctr(XexContext& ctx, uint8_t* base);
// kernel/exceptions.cpp: goes on where lr points when a catch block leaves to there, else returns
Xex_HOST_API void ppc_resume(XexContext& ctx, uint8_t* base);
[[noreturn]] Xex_HOST_API void ppc_trap(XexContext& ctx, uint32_t va, const char* what);
Xex_HOST_API void ppc_debug_print(uint8_t* base, uint32_t text, uint32_t size);
Xex_HOST_API void ppc_trace(XexContext& ctx, uint32_t va, bool entry);
Xex_HOST_API void ppc_syscall(XexContext& ctx, uint8_t* base);
Xex_HOST_API uint64_t ppc_mfspr(XexContext& ctx, uint32_t spr);
Xex_HOST_API void ppc_mtspr(XexContext& ctx, uint32_t spr, uint64_t v);
Xex_HOST_API uint64_t ppc_timebase();
// after FPSCR changes: its rounding mode goes to the host
Xex_HOST_API void ppc_fpscr_changed(XexContext& ctx);
// xdk/setjmp.cpp: the host buffer of the frame calling the guest's setjmp on its guest buffer
Xex_HOST_API void ppc_jump_mark(uint32_t buffer, jmp_buf* frame);

// a call through a code pointer: the runtime's table of functions, one slot a code word from code_base
inline void ppc_call(XexContext& ctx, uint8_t* base, uint32_t target, uint32_t code_base, uint32_t words) {
    uint32_t slot = (target - code_base) >> 2;
    XexFunc* fn = slot < words && !(target & 3) ? ctx.table[slot] : nullptr;
    if (fn) fn(ctx, base);
    else ppc_icall(ctx, base, target);
}

inline void ppc_import(XexContext& ctx, uint8_t* base, uint32_t slot) { ctx.imports[slot](ctx, base); }

#include "ppc_vmx.h"
