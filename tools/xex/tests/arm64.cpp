#include "cpu/ppc_ops.h"
#include <cassert>
#include <cstdlib>
#include <cmath>
#include <cstdint>
#include <limits>

thread_local uint8_t* mcla_xex_memory_base=nullptr;
uint64_t mcla_xex_mmio_load(const uint8_t*,unsigned) { std::abort(); }
void mcla_xex_mmio_store(uint8_t*,uint64_t,unsigned) { std::abort(); }
void ppc_note(const char*) {}

int main() {
    // Reversed guest byte order and pshufb's high-bit zero rule.
    alignas(16) uint8_t bytes[32];
    for (unsigned i=0;i<32;++i) bytes[i]=uint8_t(i);
    uint8_t* base=bytes;
    assert(Xex_DISP(0xFFFFFFFFu,1)==base);
    auto v=ppc_lvx(bytes,0);
    for (unsigned i=0;i<16;++i) assert(v[i]==15-i);
    XexVec index{};
    for (unsigned i=0;i<16;++i) index[i]=uint8_t(0x70+i);
    auto shuffled=ppc_pshufb(v,index);
    for (unsigned i=0;i<16;++i) assert(shuffled[i]==v[i]);
    index[3]=0x83; assert(ppc_pshufb(v,index)[3]==0);
    ppc_stvx(bytes,16,v);
    for (unsigned i=0;i<16;++i) assert(bytes[16+i]==i);

    // Saturating packs: the guest's a and b halves occupy reversed host lanes.
    Xexs16x8 a{-400,400,-128,127,128,0,1,-1};
    Xexs16x8 b{0,255,256,-1,32767,-32768,42,10};
    auto packed=(Xexs8x16)ppc_vpkshss((XexVec)a,(XexVec)b);
    assert(packed[0]==0 && packed[1]==127 && packed[2]==127 && packed[3]==-1);
    assert(packed[8]==-128 && packed[9]==127 && packed[12]==127);

    // SSE min/max's second-operand NaN/equality behavior, used by upstream VMX.
    float nan=std::numeric_limits<float>::quiet_NaN();
    float32x4_t fa{nan,1.0f,0.0f,-2.0f}, fb{3.0f,nan,-0.0f,5.0f};
    auto mn=xex_min(fa,fb),mx=xex_max(fa,fb);
    assert(mn[0]==3 && std::isnan(mn[1]) && std::signbit(mn[2]) && mn[3]==-2);
    assert(mx[0]==3 && std::isnan(mx[1]) && std::signbit(mx[2]) && mx[3]==5);
    auto round=xex_round(float32x4_t{0.5f,1.5f,-0.5f,-1.5f},8);
    assert(round[0]==0 && round[1]==2 && round[2]==0 && round[3]==-2);
    auto dot=xex_dot(float32x4_t{nan,2,3,4},float32x4_t{nan,5,6,7},0xEF);
    for (unsigned i=0;i<4;++i) assert(dot[i]==56);
    auto sums=xex_madd(vdupq_n_s16(-32768),vdupq_n_s16(-32768));
    for (unsigned i=0;i<4;++i) assert(uint32_t(sums[i])==0x80000000u);

    // Endian memory helpers and real atomic success/failure paths.
    ppc_st32(bytes,0x12345678); assert(bytes[0]==0x12 && ppc_ld32(bytes)==0x12345678);
    XexContext ctx{}; ctx.reserve_addr=0; ctx.reserve_value=0x12345678;
    assert(ppc_store_conditional32(ctx,bytes,0,0xaabbccdd));
    assert(ppc_ld32(bytes)==0xaabbccdd);
    assert(!ppc_store_conditional32(ctx,bytes,0,1));
    ctx.reserve_addr=0;ctx.reserve_value=0;
    assert(!ppc_store_conditional32(ctx,bytes,0,1));
}
