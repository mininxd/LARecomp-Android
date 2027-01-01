#pragma once
#include <arm_neon.h>

// SSE operations used by the upstream VMX helpers, expressed with ARM64 NEON.
// Types are Clang's 128-bit vectors, so these conversions preserve every bit.
inline int8x16_t xex_pshufb(int8x16_t a, int8x16_t b) {
    return (int8x16_t)vqtbl1q_u8((uint8x16_t)a, vandq_u8((uint8x16_t)b, vdupq_n_u8(0x8f)));
}
inline int8x16_t xex_blend(int8x16_t a, int8x16_t b, int8x16_t mask) {
    return vbslq_s8(vcltq_s8(mask, vdupq_n_s8(0)), b, a);
}
// SSE min/max select the second operand for equal values and unordered pairs.
inline float32x4_t xex_min(float32x4_t a, float32x4_t b) { return vbslq_f32(vcltq_f32(a,b),a,b); }
inline float32x4_t xex_max(float32x4_t a, float32x4_t b) { return vbslq_f32(vcgtq_f32(a,b),a,b); }
inline float32x4_t xex_rcp(float32x4_t a) { return vrecpeq_f32(a); }
inline float32x4_t xex_rsqrt(float32x4_t a) { return vrsqrteq_f32(a); }
inline float32x4_t xex_round(float32x4_t a, int mode) {
    switch (mode & 3) {
    case 0: return vrndnq_f32(a);
    case 1: return vrndmq_f32(a);
    case 2: return vrndpq_f32(a);
    default: return vrndq_f32(a);
    }
}
inline int8x16_t xex_packsswb(int16x8_t a, int16x8_t b) { return vcombine_s8(vqmovn_s16(a),vqmovn_s16(b)); }
inline uint8x16_t xex_packuswb(int16x8_t a, int16x8_t b) { return vcombine_u8(vqmovun_s16(a),vqmovun_s16(b)); }
inline int16x8_t xex_packssdw(int32x4_t a, int32x4_t b) { return vcombine_s16(vqmovn_s32(a),vqmovn_s32(b)); }
inline uint16x8_t xex_packusdw(int32x4_t a, int32x4_t b) { return vcombine_u16(vqmovun_s32(a),vqmovun_s32(b)); }
inline int32x4_t xex_madd(int16x8_t a, int16x8_t b) {
    return vpaddq_s32(vmull_s16(vget_low_s16(a),vget_low_s16(b)),vmull_s16(vget_high_s16(a),vget_high_s16(b)));
}
inline float32x4_t xex_dot(float32x4_t a, float32x4_t b, int mask) {
    float32x4_t products{};
    for (int i=0;i<4;++i) if (mask & (1 << (i+4))) products[i]=a[i]*b[i];
    float sum=(products[0]+products[1])+(products[2]+products[3]);
    float32x4_t out{};
    for (int i=0;i<4;++i) if (mask & (1 << i)) out[i]=sum;
    return out;
}
