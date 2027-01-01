// MCLA XDK CRT bulk memory operations. Addresses were identified from the
// supplied image's byte/word copy and replicated-byte store loops, then checked
// against their generated bodies. Volatile registers are caller-owned; r3 and
// the memcpy stack scratch write retain the guest behavior.
#include "cpu/ppc_ops.h"
#include <cstring>

Xex_EXTERN_FUNC(__imp__xex_sub_823DA950);
Xex_EXTERN_FUNC(__imp__xex_sub_823D9890);

namespace {
bool OrdinaryRange(uint32_t address,uint32_t size) {
    uint64_t end=uint64_t(address)+size;
    return end<=0x100000000ull && !(address<0x80000000u && end>0x7F000000u);
}
}

Xex_FUNC(xex_sub_823DA950) {
    uint32_t destination=uint32_t(ctx.r[3]),source=uint32_t(ctx.r[4]),size=uint32_t(ctx.r[5]);
    bool overlap=uint64_t(destination)<uint64_t(source)+size && uint64_t(source)<uint64_t(destination)+size;
    // Distinct physical windows may name overlapping backing bytes. Keep
    // the original forward-copy loop for those aliases.
    bool physical_aliases=destination>=0xA0000000u && source>=0xA0000000u;
    if (!OrdinaryRange(destination,size) || !OrdinaryRange(source,size) || overlap || physical_aliases) {
        __imp__xex_sub_823DA950(ctx,base);
        return;
    }
    // This CRT entry stores the return pointer in its caller-provided scratch slot.
    Xex_ST64(uint32_t(ctx.r[1])-8,ctx.r[3]);
    if (size) std::memcpy(base+destination,base+source,size);
    ctx.r[3]=Xex_LD64(uint32_t(ctx.r[1])-8);
}

Xex_FUNC(xex_sub_823D9890) {
    uint32_t destination=uint32_t(ctx.r[3]),size=uint32_t(ctx.r[5]);
    if (!OrdinaryRange(destination,size)) {
        __imp__xex_sub_823D9890(ctx,base);
        return;
    }
    if (size) std::memset(base+destination,uint8_t(ctx.r[4]),size);
}
