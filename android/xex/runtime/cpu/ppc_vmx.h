#pragma once
#include <atomic>
#ifdef __aarch64__
#define __builtin_ia32_pshufb128 xex_pshufb
#define __builtin_ia32_pblendvb128 xex_blend
#define __builtin_ia32_maxps xex_max
#define __builtin_ia32_minps xex_min
#define __builtin_ia32_rcpps xex_rcp
#define __builtin_ia32_rsqrtps xex_rsqrt
#define __builtin_ia32_roundps xex_round
#define __builtin_ia32_packsswb128 xex_packsswb
#define __builtin_ia32_packuswb128 xex_packuswb
#define __builtin_ia32_packssdw128 xex_packssdw
#define __builtin_ia32_packusdw128 xex_packusdw
#define __builtin_ia32_pmaddwd128 xex_madd
#define __builtin_ia32_dpps xex_dot
#endif
// Vector unit helpers for the recompiled code. Registers hold their 16 bytes reversed (ppc_context.h): guest
// element i of n is host lane n - 1 - i, so lane wise operations need no shuffles and the 128 bit value reads as a
// host integer. Float operations take and give zeros for denormals, as the console's non Java mode does. The thread's
// MXCSR can't do it, scalar floats keep theirs: ppc_flush does.

typedef uint8_t Xexu8x16 __attribute__((vector_size(16)));
typedef int8_t Xexs8x16 __attribute__((vector_size(16)));
typedef uint16_t Xexu16x8 __attribute__((vector_size(16)));
typedef int16_t Xexs16x8 __attribute__((vector_size(16)));
typedef uint32_t Xexu32x4 __attribute__((vector_size(16)));
typedef int32_t Xexs32x4 __attribute__((vector_size(16)));
typedef float Xexf32x4 __attribute__((vector_size(16)));
typedef double Xexf64x2 __attribute__((vector_size(16)));
typedef char Xexc8x16 __attribute__((vector_size(16)));
typedef uint16_t Xexu16x4 __attribute__((vector_size(8)));
typedef int16_t Xexs16x4 __attribute__((vector_size(8)));
typedef int8_t Xexs8x8 __attribute__((vector_size(8)));

#define Xex_V(T, x) ((T)(x))

// logs once that a path whose console semantics are unconfirmed ran
Xex_HOST_API void ppc_note(const char* what);
#define Xex_NOTE_ONCE(what)        \
    do {                           \
        static std::atomic<bool> ppc_noted{false};     \
        if (!ppc_noted.exchange(true,std::memory_order_relaxed)) {          \
            ppc_note(what);        \
        }                          \
    } while (0)

inline XexVec ppc_reverse(XexVec v) {
    return __builtin_shufflevector(v, v, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0);
}

inline XexVec ppc_load_raw(const uint8_t* p) {
    XexVec v;
    std::memcpy(&v, p, 16);
    return v;
}

// lvx and the element loads: the aligned 16 bytes holding ea
inline XexVec ppc_lvx(uint8_t* base, uint32_t ea) { return ppc_reverse(ppc_load_raw(base + (ea & ~15u))); }
inline void ppc_stvx(uint8_t* base, uint32_t ea, XexVec v) {
    XexVec raw = ppc_reverse(v);
    std::memcpy(base + (ea & ~15u), &raw, 16);
}

// element stores write only the element at ea
inline void ppc_stvebx(uint8_t* base, uint32_t ea, XexVec v) { base[ea] = v[15 - (ea & 15)]; }
inline void ppc_stvehx(uint8_t* base, uint32_t ea, XexVec v) {
    ppc_st16(base + (ea & ~1u), Xex_V(Xexu16x8, v)[7 - ((ea >> 1) & 7)]);
}
inline void ppc_stvewx(uint8_t* base, uint32_t ea, XexVec v) {
    ppc_st32(base + (ea & ~3u), Xex_V(Xexu32x4, v)[3 - ((ea >> 2) & 3)]);
}

// host byte k of the reversed register, as a raw memory offset from ea's 16 byte block
inline XexVec ppc_down_from(uint32_t sh) {
    return XexVec{15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0} + uint8_t(sh);
}

inline XexVec ppc_lvsl(uint32_t ea) { return ppc_down_from(ea & 15); }
inline XexVec ppc_lvsr(uint32_t ea) { return ppc_down_from(16 - (ea & 15)); }

inline XexVec ppc_pshufb(XexVec v, XexVec idx) {
    return (XexVec)__builtin_ia32_pshufb128((Xexc8x16)v, (Xexc8x16)idx);
}

// lvlx: the bytes from ea to its block end, left aligned, zeros after; indices past 15 get bit 7, which zeroes
inline XexVec ppc_lvlx(uint8_t* base, uint32_t ea) {
    XexVec t = ppc_down_from(ea & 15);
    XexVec idx = t | ((XexVec)(t > 15) & uint8_t(0x80));
    return ppc_pshufb(ppc_load_raw(base + (ea & ~15u)), idx);
}

// lvrx: the bytes from the block start to ea, right aligned, zeros before; t - 16 wraps to bit 7 for those
inline XexVec ppc_lvrx(uint8_t* base, uint32_t ea) {
    if (!(ea & 15)) return XexVec{};  // no bytes: the block at ea is never read, and may be unmapped
    XexVec idx = ppc_down_from(ea & 15) - uint8_t(16);
    return ppc_pshufb(ppc_load_raw(base + (ea & ~15u)), idx);
}

// lvlx or lvrx of an unaligned load's halves: a and b hold them, or whatever else those addresses gave
inline XexVec ppc_joined(uint8_t* base, uint32_t left, uint32_t right, XexVec a, XexVec b) {
    return right - left == 16 ? ppc_reverse(ppc_load_raw(base + left)) : a | b;
}

inline void ppc_stvlx(uint8_t* base, uint32_t ea, XexVec v) {
    XexVec raw = ppc_reverse(v);
    std::memcpy(base + ea, &raw, 16 - (ea & 15));
}
inline void ppc_stvrx(uint8_t* base, uint32_t ea, XexVec v) {
    XexVec raw = ppc_reverse(v);
    uint32_t sh = ea & 15;
    std::memcpy(base + (ea & ~15u), (const uint8_t*)&raw + 16 - sh, sh);
}

// vperm: guest byte s of a:b is host byte 15 - s of a or of b, so the index is ~s & 15; bit 4 picks b
inline XexVec ppc_vperm(XexVec a, XexVec b, XexVec c) {
    XexVec idx = ~c & uint8_t(15);
    XexVec from_b = (XexVec)(Xex_V(Xexu16x8, c) << 3);  // bit 4 to bit 7, the blend selector
    return (XexVec)__builtin_ia32_pblendvb128((Xexc8x16)ppc_pshufb(a, idx), (Xexc8x16)ppc_pshufb(b, idx),
                                              (Xexc8x16)from_b);
}

inline XexVec ppc_vsel(XexVec a, XexVec b, XexVec c) { return (a & ~c) | (b & c); }

// the reversed register is the guest's 128 bit big endian value as a host integer
inline unsigned __int128 ppc_u128(XexVec v) {
    unsigned __int128 x;
    std::memcpy(&x, &v, 16);
    return x;
}
inline XexVec ppc_vec(unsigned __int128 x) {
    XexVec v;
    std::memcpy(&v, &x, 16);
    return v;
}
// shift counts come from the guest's last byte, host byte 0
inline XexVec ppc_vsl(XexVec a, XexVec b) { return ppc_vec(ppc_u128(a) << (b[0] & 7)); }
inline XexVec ppc_vsr(XexVec a, XexVec b) { return ppc_vec(ppc_u128(a) >> (b[0] & 7)); }
inline XexVec ppc_vslo(XexVec a, XexVec b) {
    uint32_t n = (b[0] >> 3) & 15;
    return n ? ppc_vec(ppc_u128(a) << (8 * n)) : a;
}
inline XexVec ppc_vsro(XexVec a, XexVec b) {
    uint32_t n = (b[0] >> 3) & 15;
    return n ? ppc_vec(ppc_u128(a) >> (8 * n)) : a;
}

// lane wise integer arithmetic
#define Xex_VEC2(name, T, expr) \
    inline XexVec ppc_##name(XexVec va, XexVec vb) { \
        T a = (T)va;                                \
        T b = (T)vb;                                \
        return (XexVec)(expr);                      \
    }
#define Xex_VEC_INT_FAMILY(suffix, U, S, bits)                                                     \
    Xex_VEC2(vaddu##suffix##m, U, a + b)                                                           \
    Xex_VEC2(vsubu##suffix##m, U, a - b)                                                           \
    Xex_VEC2(vaddu##suffix##s, U, __builtin_elementwise_add_sat(a, b))                             \
    Xex_VEC2(vsubu##suffix##s, U, __builtin_elementwise_sub_sat(a, b))                             \
    Xex_VEC2(vadds##suffix##s, S, __builtin_elementwise_add_sat(a, b))                             \
    Xex_VEC2(vsubs##suffix##s, S, __builtin_elementwise_sub_sat(a, b))                             \
    Xex_VEC2(vmaxu##suffix, U, __builtin_elementwise_max(a, b))                                    \
    Xex_VEC2(vminu##suffix, U, __builtin_elementwise_min(a, b))                                    \
    Xex_VEC2(vmaxs##suffix, S, __builtin_elementwise_max(a, b))                                    \
    Xex_VEC2(vmins##suffix, S, __builtin_elementwise_min(a, b))                                    \
    Xex_VEC2(vavgu##suffix, U, (a >> 1) + (b >> 1) + ((a | b) & 1))                                \
    Xex_VEC2(vavgs##suffix, S, (a >> 1) + (b >> 1) + ((a | b) & 1))                               \
    Xex_VEC2(vsl##suffix, U, a << (b & (bits - 1)))                                                \
    Xex_VEC2(vsr##suffix, U, a >> (b & (bits - 1)))                                                \
    Xex_VEC2(vsra##suffix, S, a >> (b & (bits - 1)))                                               \
    Xex_VEC2(vrl##suffix, U, (a << (b & (bits - 1))) | (a >> ((bits - (b & (bits - 1))) & (bits - 1)))) \
    Xex_VEC2(vcmpequ##suffix, U, a == b)                                                           \
    Xex_VEC2(vcmpgtu##suffix, U, a > b)                                                            \
    Xex_VEC2(vcmpgts##suffix, S, a > b)
Xex_VEC_INT_FAMILY(b, Xexu8x16, Xexs8x16, 8)
Xex_VEC_INT_FAMILY(h, Xexu16x8, Xexs16x8, 16)
Xex_VEC_INT_FAMILY(w, Xexu32x4, Xexs32x4, 32)
Xex_VEC2(vaddcuw, Xexu32x4, (a + b < a) & 1)
Xex_VEC2(vsubcuw, Xexu32x4, (a >= b) & 1)

// even elements are the guest's, which sit in the high half of each wide host lane
Xex_VEC2(vmuleub, Xexu16x8, (a >> 8) * (b >> 8))
Xex_VEC2(vmuloub, Xexu16x8, (a & 0xFF) * (b & 0xFF))
Xex_VEC2(vmulesb, Xexs16x8, (a >> 8) * (b >> 8))
Xex_VEC2(vmulosb, Xexs16x8, ((a << 8) >> 8) * ((b << 8) >> 8))
Xex_VEC2(vmuleuh, Xexu32x4, (a >> 16) * (b >> 16))
Xex_VEC2(vmulouh, Xexu32x4, (a & 0xFFFF) * (b & 0xFFFF))
Xex_VEC2(vmulesh, Xexs32x4, (a >> 16) * (b >> 16))
Xex_VEC2(vmulosh, Xexs32x4, ((a << 16) >> 16) * ((b << 16) >> 16))

// denormals become zeros, with their sign
inline XexVec ppc_flush(XexVec v) {
    Xexu32x4 u = (Xexu32x4)v;
    return (XexVec)((u & 0x7F800000u) == 0 ? u & 0x80000000u : u);
}

// floating point; the recompiler flushes the operands that can hold denormals, the results are flushed here
Xex_VEC2(vaddfp, Xexf32x4, ppc_flush((XexVec)(a + b)))
Xex_VEC2(vsubfp, Xexf32x4, ppc_flush((XexVec)(a - b)))
Xex_VEC2(vmulfp, Xexf32x4, ppc_flush((XexVec)(a * b)))
Xex_VEC2(vmaxfp, Xexf32x4, __builtin_ia32_maxps(a, b))
Xex_VEC2(vminfp, Xexf32x4, __builtin_ia32_minps(a, b))
Xex_VEC2(vcmpeqfp, Xexf32x4, a == b)
Xex_VEC2(vcmpgefp, Xexf32x4, a >= b)
Xex_VEC2(vcmpgtfp, Xexf32x4, a > b)
// bit 31: not a <= b, bit 30: not a >= -b; NaN sets both
Xex_VEC2(vcmpbfp, Xexf32x4, (~Xex_V(Xexu32x4, a <= b) & 0x80000000u) | (~Xex_V(Xexu32x4, a >= -b) & 0x40000000u))

// vmaddfp rounds once like the console; without FMA a single product is exact in double, so one rounding to
// double then one to single stays within the single result's last bit
inline XexVec ppc_vfma(XexVec va, XexVec vc, XexVec vb) {
    Xexf32x4 a = (Xexf32x4)va;
    Xexf32x4 b = (Xexf32x4)vb;
    Xexf32x4 c = (Xexf32x4)vc;
#ifdef __FMA__
    return (XexVec)__builtin_elementwise_fma(a, c, b);
#else
    Xexf64x2 lo = __builtin_convertvector(__builtin_shufflevector(a, a, 0, 1), Xexf64x2) *
                      __builtin_convertvector(__builtin_shufflevector(c, c, 0, 1), Xexf64x2) +
                  __builtin_convertvector(__builtin_shufflevector(b, b, 0, 1), Xexf64x2);
    Xexf64x2 hi = __builtin_convertvector(__builtin_shufflevector(a, a, 2, 3), Xexf64x2) *
                      __builtin_convertvector(__builtin_shufflevector(c, c, 2, 3), Xexf64x2) +
                  __builtin_convertvector(__builtin_shufflevector(b, b, 2, 3), Xexf64x2);
    typedef float F2 __attribute__((vector_size(8)));
    F2 l = __builtin_convertvector(lo, F2);
    F2 h = __builtin_convertvector(hi, F2);
    return (XexVec)__builtin_shufflevector(l, h, 0, 1, 2, 3);
#endif
}
inline XexVec ppc_vmaddfp(XexVec a, XexVec c, XexVec b) { return ppc_flush(ppc_vfma(a, c, b)); }
inline XexVec ppc_vnmsubfp(XexVec a, XexVec c, XexVec b) {
    return ppc_flush((XexVec)(-(Xexf32x4)ppc_vfma(a, c, (XexVec)(-(Xexf32x4)b))));
}

// estimates, as the console's are; the host ones meet the same precision and flush by themselves
inline XexVec ppc_vrefp(XexVec b) { return (XexVec)__builtin_ia32_rcpps((Xexf32x4)b); }
inline XexVec ppc_vrsqrtefp(XexVec b) { return (XexVec)__builtin_ia32_rsqrtps((Xexf32x4)b); }
inline XexVec ppc_vexptefp(XexVec vb) {
    Xexf32x4 b = (Xexf32x4)vb;
    Xexf32x4 r = {__builtin_exp2f(b[0]), __builtin_exp2f(b[1]), __builtin_exp2f(b[2]), __builtin_exp2f(b[3])};
    return ppc_flush((XexVec)r);
}
inline XexVec ppc_vlogefp(XexVec vb) {
    Xexf32x4 b = (Xexf32x4)vb;
    return (XexVec)Xexf32x4{__builtin_log2f(b[0]), __builtin_log2f(b[1]), __builtin_log2f(b[2]), __builtin_log2f(b[3])};
}

// rounding modes of roundps: nearest 0, down 1, up 2, toward zero 3; 8 keeps it quiet
inline XexVec ppc_vrfin(XexVec b) { return (XexVec)__builtin_ia32_roundps((Xexf32x4)b, 8); }
inline XexVec ppc_vrfim(XexVec b) { return (XexVec)__builtin_ia32_roundps((Xexf32x4)b, 9); }
inline XexVec ppc_vrfip(XexVec b) { return (XexVec)__builtin_ia32_roundps((Xexf32x4)b, 10); }
inline XexVec ppc_vrfiz(XexVec b) { return (XexVec)__builtin_ia32_roundps((Xexf32x4)b, 11); }

// fixed point conversions scale by 2^uimm and saturate; NaN converts to 0
inline XexVec ppc_vcfsx(XexVec b, uint32_t uimm) {
    return (XexVec)(__builtin_convertvector((Xexs32x4)b, Xexf32x4) * (1.0f / float(1u << uimm)));
}
inline XexVec ppc_vcfux(XexVec b, uint32_t uimm) {
    return (XexVec)(__builtin_convertvector((Xexu32x4)b, Xexf32x4) * (1.0f / float(1u << uimm)));
}
inline int32_t ppc_sat_s32(float x) {
    if (x != x) return 0;
    if (x >= 2147483648.0f) return INT32_MAX;
    if (x < -2147483648.0f) return INT32_MIN;
    return int32_t(x);
}
inline uint32_t ppc_sat_u32(float x) {
    if (!(x > 0.0f)) return 0;
    if (x >= 4294967296.0f) return 0xFFFFFFFFu;
    return uint32_t(x);
}
inline XexVec ppc_vctsxs(XexVec vb, uint32_t uimm) {
    Xexf32x4 b = (Xexf32x4)vb * float(1u << uimm);
    return (XexVec)Xexs32x4{ppc_sat_s32(b[0]), ppc_sat_s32(b[1]), ppc_sat_s32(b[2]), ppc_sat_s32(b[3])};
}
inline XexVec ppc_vctuxs(XexVec vb, uint32_t uimm) {
    Xexf32x4 b = (Xexf32x4)vb * float(1u << uimm);
    return (XexVec)Xexu32x4{ppc_sat_u32(b[0]), ppc_sat_u32(b[1]), ppc_sat_u32(b[2]), ppc_sat_u32(b[3])};
}

// packs: the guest's a fills the high half, which is the host's upper lanes, so b goes first
inline XexVec ppc_vpkuhum(XexVec a, XexVec b) {
    return __builtin_shufflevector(b, a, 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30);
}
inline XexVec ppc_vpkuwum(XexVec a, XexVec b) {
    return (XexVec)__builtin_shufflevector((Xexu16x8)b, (Xexu16x8)a, 0, 2, 4, 6, 8, 10, 12, 14);
}
inline XexVec ppc_vpkshss(XexVec a, XexVec b) {
    return (XexVec)__builtin_ia32_packsswb128((Xexs16x8)b, (Xexs16x8)a);
}
inline XexVec ppc_vpkshus(XexVec a, XexVec b) {
    return (XexVec)__builtin_ia32_packuswb128((Xexs16x8)b, (Xexs16x8)a);
}
inline XexVec ppc_vpkuhus(XexVec a, XexVec b) {
    Xexu16x8 x = __builtin_elementwise_min((Xexu16x8)a, Xexu16x8{} + 255);
    Xexu16x8 y = __builtin_elementwise_min((Xexu16x8)b, Xexu16x8{} + 255);
    return (XexVec)__builtin_ia32_packuswb128((Xexs16x8)y, (Xexs16x8)x);
}
inline XexVec ppc_vpkswss(XexVec a, XexVec b) {
    return (XexVec)__builtin_ia32_packssdw128((Xexs32x4)b, (Xexs32x4)a);
}
inline XexVec ppc_vpkswus(XexVec a, XexVec b) {
    return (XexVec)__builtin_ia32_packusdw128((Xexs32x4)b, (Xexs32x4)a);
}
inline XexVec ppc_vpkuwus(XexVec a, XexVec b) {
    Xexu32x4 x = __builtin_elementwise_min((Xexu32x4)a, Xexu32x4{} + 65535);
    Xexu32x4 y = __builtin_elementwise_min((Xexu32x4)b, Xexu32x4{} + 65535);
    return (XexVec)__builtin_ia32_packusdw128((Xexs32x4)y, (Xexs32x4)x);
}

// unpacks: the guest's high half is the host's upper lanes
inline XexVec ppc_vupkhsb(XexVec b) {
    Xexs8x8 high = __builtin_shufflevector((Xexs8x16)b, (Xexs8x16)b, 8, 9, 10, 11, 12, 13, 14, 15);
    return (XexVec)__builtin_convertvector(high, Xexs16x8);
}
inline XexVec ppc_vupklsb(XexVec b) {
    Xexs8x8 low = __builtin_shufflevector((Xexs8x16)b, (Xexs8x16)b, 0, 1, 2, 3, 4, 5, 6, 7);
    return (XexVec)__builtin_convertvector(low, Xexs16x8);
}
inline XexVec ppc_vupkhsh(XexVec b) {
    return (XexVec)__builtin_convertvector(__builtin_shufflevector((Xexs16x8)b, (Xexs16x8)b, 4, 5, 6, 7), Xexs32x4);
}
inline XexVec ppc_vupklsh(XexVec b) {
    return (XexVec)__builtin_convertvector(__builtin_shufflevector((Xexs16x8)b, (Xexs16x8)b, 0, 1, 2, 3), Xexs32x4);
}

// 1:5:5:5 pixels: a 32 bit pixel's top bit of its high byte and the top five bits of the others
inline uint16_t ppc_pack_pixel(uint32_t p) {
    return uint16_t((p >> 9 & 0x8000) | (p >> 9 & 0x7C00) | (p >> 6 & 0x03E0) | (p >> 3 & 0x001F));
}
inline XexVec ppc_vpkpx(XexVec va, XexVec vb) {
    Xexu32x4 a = (Xexu32x4)va;
    Xexu32x4 b = (Xexu32x4)vb;
    Xexu16x8 r;
    for (int i = 0; i < 4; i++) {
        r[i] = ppc_pack_pixel(b[i]);
        r[i + 4] = ppc_pack_pixel(a[i]);
    }
    return (XexVec)r;
}
inline uint32_t ppc_unpack_pixel(uint16_t p) {
    uint32_t a = (p & 0x8000) ? 0xFF000000u : 0;
    return a | uint32_t(p >> 10 & 0x1F) << 16 | uint32_t(p >> 5 & 0x1F) << 8 | (p & 0x1F);
}
inline XexVec ppc_vupkpx(XexVec vb, int first) {
    Xexu16x8 b = (Xexu16x8)vb;
    return (XexVec)Xexu32x4{ppc_unpack_pixel(b[first]), ppc_unpack_pixel(b[first + 1]),
                            ppc_unpack_pixel(b[first + 2]), ppc_unpack_pixel(b[first + 3])};
}
inline XexVec ppc_vupkhpx(XexVec b) { return ppc_vupkpx(b, 4); }
inline XexVec ppc_vupklpx(XexVec b) { return ppc_vupkpx(b, 0); }

inline int64_t ppc_clamp(int64_t v, int64_t lo, int64_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// multiply sums: a word lane's sub elements stay inside it, so the host lanes add up the same
template <typename T>
inline int64_t ppc_lane(XexVec v, int i) {
    T x[16 / sizeof(T)];
    std::memcpy(x, &v, 16);
    return int64_t(x[i]);
}
template <typename A, typename B>
inline XexVec ppc_msum(XexVec a, XexVec b, XexVec c, bool sat_signed, bool sat_unsigned) {
    constexpr int n = 4 / sizeof(A);
    Xexs32x4 r;
    for (int w = 0; w < 4; w++) {
        int64_t s = ppc_lane<int32_t>(c, w);
        if (sat_unsigned) s = int64_t(uint32_t(s));
        for (int k = 0; k < n; k++) s += ppc_lane<A>(a, w * n + k) * ppc_lane<B>(b, w * n + k);
        if (sat_signed) s = ppc_clamp(s, INT32_MIN, INT32_MAX);
        if (sat_unsigned) s = ppc_clamp(s, 0, 0xFFFFFFFFll);
        r[w] = int32_t(s);
    }
    return (XexVec)r;
}
inline XexVec ppc_vmsumubm(XexVec a, XexVec b, XexVec c) { return ppc_msum<uint8_t, uint8_t>(a, b, c, false, false); }
inline XexVec ppc_vmsummbm(XexVec a, XexVec b, XexVec c) { return ppc_msum<int8_t, uint8_t>(a, b, c, false, false); }
inline XexVec ppc_vmsumuhm(XexVec a, XexVec b, XexVec c) { return ppc_msum<uint16_t, uint16_t>(a, b, c, false, false); }
inline XexVec ppc_vmsumuhs(XexVec a, XexVec b, XexVec c) { return ppc_msum<uint16_t, uint16_t>(a, b, c, false, true); }
inline XexVec ppc_vmsumshm(XexVec a, XexVec b, XexVec c) {
    return (XexVec)((Xexs32x4)__builtin_ia32_pmaddwd128((Xexs16x8)a, (Xexs16x8)b) + (Xexs32x4)c);
}
inline XexVec ppc_vmsumshs(XexVec a, XexVec b, XexVec c) { return ppc_msum<int16_t, int16_t>(a, b, c, true, false); }
inline XexVec ppc_vsum4ubs(XexVec a, XexVec b) { return ppc_msum<uint8_t, uint8_t>(a, XexVec{} + 1, b, false, true); }
inline XexVec ppc_vsum4sbs(XexVec a, XexVec b) { return ppc_msum<int8_t, uint8_t>(a, XexVec{} + 1, b, true, false); }
inline XexVec ppc_vsum4shs(XexVec a, XexVec b) {
    return ppc_msum<int16_t, int16_t>(a, (XexVec)(Xexs16x8{} + 1), b, true, false);
}
inline int32_t ppc_sat64(int64_t s) { return int32_t(ppc_clamp(s, INT32_MIN, INT32_MAX)); }
// guest words 1 and 3 are host lanes 2 and 0
inline XexVec ppc_vsum2sws(XexVec va, XexVec vb) {
    Xexs32x4 a = (Xexs32x4)va;
    Xexs32x4 b = (Xexs32x4)vb;
    return (XexVec)Xexs32x4{ppc_sat64(int64_t(a[0]) + a[1] + b[0]), 0, ppc_sat64(int64_t(a[2]) + a[3] + b[2]), 0};
}
inline XexVec ppc_vsumsws(XexVec va, XexVec vb) {
    Xexs32x4 a = (Xexs32x4)va;
    Xexs32x4 b = (Xexs32x4)vb;
    return (XexVec)Xexs32x4{ppc_sat64(int64_t(a[0]) + a[1] + a[2] + a[3] + b[0]), 0, 0, 0};
}

// multiply high: (a * b) >> 15, rounded for vmhraddshs, plus c, saturated
inline XexVec ppc_vmhadd(XexVec va, XexVec vb, XexVec vc, int round) {
    Xexs16x8 a = (Xexs16x8)va;
    Xexs16x8 b = (Xexs16x8)vb;
    Xexs16x8 c = (Xexs16x8)vc;
    Xexs16x8 r;
    for (int i = 0; i < 8; i++) {
        int32_t v = ((int32_t(a[i]) * b[i] + round) >> 15) + c[i];
        r[i] = int16_t(ppc_clamp(v, -32768, 32767));
    }
    return (XexVec)r;
}
inline XexVec ppc_vmhaddshs(XexVec a, XexVec b, XexVec c) { return ppc_vmhadd(a, b, c, 0); }
inline XexVec ppc_vmhraddshs(XexVec a, XexVec b, XexVec c) { return ppc_vmhadd(a, b, c, 0x4000); }
inline XexVec ppc_vmladduhm(XexVec a, XexVec b, XexVec c) {
    return (XexVec)((Xexu16x8)a * (Xexu16x8)b + (Xexu16x8)c);
}

// compare record forms: cr6 lt when every lane is true, eq when none is
inline XexCr ppc_vcr6(XexVec v) {
    unsigned __int128 x = ppc_u128(v);
    return {x == ~(unsigned __int128)0, false, x == 0, false};
}
// vcmpbfp.: eq when every lane is within its bounds
inline XexCr ppc_vcr6_bounds(XexVec v) { return {false, false, ppc_u128(v) == 0, false}; }

// VSCR: non Java mode (NJ, bit 16) is always on; SAT is kept
inline XexVec ppc_mfvscr(const XexContext& ctx) { return (XexVec)Xexu32x4{ctx.vscr_sat | 0x10000u, 0, 0, 0}; }
inline void ppc_mtvscr(XexContext& ctx, XexVec v) { ctx.vscr_sat = Xex_V(Xexu32x4, v)[0] & 1; }

// VMX128 dot products: guest x, y, z are host lanes 3, 2, 1; the sum goes to every lane
Xex_VEC2(vmsum3fp, Xexf32x4, ppc_flush((XexVec)__builtin_ia32_dpps(a, b, 0xEF)))
Xex_VEC2(vmsum4fp, Xexf32x4, ppc_flush((XexVec)__builtin_ia32_dpps(a, b, 0xFF)))

// IEEE half precision
inline float ppc_half_to_float(uint32_t h) {
    uint32_t sign = (h & 0x8000) << 16;
    uint32_t exp = (h >> 10) & 0x1F;
    uint32_t man = h & 0x3FF;
    uint32_t bits;
    if (exp == 0x1F) {
        bits = sign | 0x7F800000 | man << 13;
    } else if (exp) {
        bits = sign | (exp + 112) << 23 | man << 13;
    } else if (man) {
        int e = 113;
        while (!(man & 0x400)) {
            man <<= 1;
            e--;
        }
        bits = sign | uint32_t(e) << 23 | (man & 0x3FF) << 13;
    } else {
        bits = sign;
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
inline uint32_t ppc_float_to_half(float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    uint32_t sign = (bits >> 16) & 0x8000;
    uint32_t abs = bits & 0x7FFFFFFF;
    if (abs > 0x7F800000) return sign | 0x7E00;
    if (abs >= 0x477FF000) return sign | 0x7C00;  // rounds past the largest half
    if (abs < 0x38800000) {  // half subnormal or zero
        float v;
        std::memcpy(&v, &abs, 4);
        return sign | uint32_t(__builtin_rintf(v * 16777216.0f));
    }
    uint32_t r = abs - 0x38000000 + 0xFFF + ((abs >> 13) & 1);  // round to nearest even
    return sign | (r >> 13);
}

// D3D formats of vupkd3d128 and vpkd3d128: values travel as floats whose low mantissa bits hold the field, around
// 1.0 (colours unpacked, a 2 bit w) or 3.0 (everything else); guest word 3 is host lane 0
inline uint32_t ppc_biased(int32_t v) { return uint32_t(0x40400000 + v); }
inline int32_t ppc_unbias(uint32_t bits, int32_t lo, int32_t hi) {
    return int32_t(ppc_clamp(int64_t(int32_t(bits)) - 0x40400000, lo, hi));
}
inline uint32_t ppc_float_bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

inline XexVec ppc_vupkd3d(XexVec vb, uint32_t type) {
    Xexu32x4 s = (Xexu32x4)vb;
    uint32_t w3 = s[0];
    uint32_t w2 = s[1];
    uint32_t one = 0x3F800000;
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t z = 0;
    uint32_t w = one;
    switch (type) {
        case 0:  // D3DCOLOR, ARGB
            Xex_NOTE_ONCE("vupkd3d128 D3DCOLOR component order");
            x = one | (w3 >> 16 & 0xFF);
            y = one | (w3 >> 8 & 0xFF);
            z = one | (w3 & 0xFF);
            w = one | (w3 >> 24);
            break;
        case 1:  // NORMSHORT2
            Xex_NOTE_ONCE("vupkd3d128 NORMSHORT2");
            x = ppc_biased(int16_t(w3 >> 16));
            y = ppc_biased(int16_t(w3));
            break;
        case 2:  // NORMPACKED32, 10 signed bits each from x up, then w
            x = ppc_biased(int32_t(w3 << 22) >> 22);
            y = ppc_biased(int32_t(w3 << 12) >> 22);
            z = ppc_biased(int32_t(w3 << 2) >> 22);
            w = one | (w3 >> 30);
            break;
        case 3:  // FLOAT16_2
            x = ppc_float_bits(ppc_half_to_float(w3 >> 16));
            y = ppc_float_bits(ppc_half_to_float(w3 & 0xFFFF));
            break;
        case 4:  // NORMSHORT4
            Xex_NOTE_ONCE("vupkd3d128 NORMSHORT4");
            x = ppc_biased(int16_t(w2 >> 16));
            y = ppc_biased(int16_t(w2));
            z = ppc_biased(int16_t(w3 >> 16));
            w = ppc_biased(int16_t(w3));
            break;
        case 5:  // FLOAT16_4
            x = ppc_float_bits(ppc_half_to_float(w2 >> 16));
            y = ppc_float_bits(ppc_half_to_float(w2 & 0xFFFF));
            z = ppc_float_bits(ppc_half_to_float(w3 >> 16));
            w = ppc_float_bits(ppc_half_to_float(w3 & 0xFFFF));
            break;
        default:
            Xex_NOTE_ONCE("vupkd3d128 unknown type");
            break;
    }
    return (XexVec)Xexu32x4{w, z, y, x};
}

// The packed word (or two for 64 bit types) sits in guest word 3 (or 2 and 3), the vector turns left by
// rotate words and only the packed words replace vD's.
inline XexVec ppc_vpkd3d(XexVec vd, XexVec vb, uint32_t type, uint32_t words, uint32_t rotate) {
    Xexu32x4 s = (Xexu32x4)vb;
    Xexf32x4 f = (Xexf32x4)vb;
    uint32_t packed[4] = {0, 0, 0, 0};  // guest order
    switch (type) {
        case 0:  // D3DCOLOR, ARGB
            Xex_NOTE_ONCE("vpkd3d128 D3DCOLOR");
            packed[3] = uint32_t(ppc_unbias(s[0], 0, 255)) << 24 | uint32_t(ppc_unbias(s[3], 0, 255)) << 16 |
                        uint32_t(ppc_unbias(s[2], 0, 255)) << 8 | uint32_t(ppc_unbias(s[1], 0, 255));
            break;
        case 1:  // NORMSHORT2
            Xex_NOTE_ONCE("vpkd3d128 NORMSHORT2");
            packed[3] = uint32_t(ppc_unbias(s[3], -32767, 32767)) << 16 | (ppc_unbias(s[2], -32767, 32767) & 0xFFFF);
            break;
        case 2:  // NORMPACKED32
            packed[3] = uint32_t(ppc_unbias(s[0], 0, 3)) << 30 | (ppc_unbias(s[1], -511, 511) & 0x3FF) << 20 |
                        (ppc_unbias(s[2], -511, 511) & 0x3FF) << 10 | (ppc_unbias(s[3], -511, 511) & 0x3FF);
            break;
        case 3:  // FLOAT16_2
            packed[3] = ppc_float_to_half(f[3]) << 16 | ppc_float_to_half(f[2]);
            break;
        case 4:  // NORMSHORT4
            Xex_NOTE_ONCE("vpkd3d128 NORMSHORT4");
            packed[2] = uint32_t(ppc_unbias(s[3], -32767, 32767)) << 16 | (ppc_unbias(s[2], -32767, 32767) & 0xFFFF);
            packed[3] = uint32_t(ppc_unbias(s[1], -32767, 32767)) << 16 | (ppc_unbias(s[0], -32767, 32767) & 0xFFFF);
            break;
        case 5:  // FLOAT16_4
            packed[2] = ppc_float_to_half(f[3]) << 16 | ppc_float_to_half(f[2]);
            packed[3] = ppc_float_to_half(f[1]) << 16 | ppc_float_to_half(f[0]);
            break;
        default:
            Xex_NOTE_ONCE("vpkd3d128 unknown type");
            break;
    }
    Xexu32x4 d = (Xexu32x4)vd;
    uint32_t first = words == 2 ? 2 : 3;
    for (uint32_t g = first; g < 4; g++) d[3 - ((g - rotate) & 3)] = packed[g];
    return (XexVec)d;
}
