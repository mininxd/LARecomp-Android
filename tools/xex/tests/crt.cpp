#include "cpu/ppc_ops.h"
#include <array>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
Xex_EXTERN_FUNC(xex_sub_823DA950);
Xex_EXTERN_FUNC(xex_sub_823D9890);
Xex_EXTERN_FUNC(__imp__xex_sub_823DA950);
Xex_EXTERN_FUNC(__imp__xex_sub_823D9890);
thread_local uint8_t* mcla_xex_memory_base=nullptr;
uint64_t mcla_xex_mmio_load(const uint8_t*,unsigned) { std::abort(); }
void mcla_xex_mmio_store(uint8_t*,uint64_t,unsigned) { std::abort(); }
void ppc_note(const char*) {}
void ppc_fpscr_changed(XexContext&) {}
[[noreturn]] void ppc_trap(XexContext&,uint32_t,const char*) { std::abort(); }
int main() {
    std::mt19937 random(545407);
    std::vector<uint8_t> before(65536),expected,actual;
    for (auto& b:before) b=uint8_t(random());
    for (unsigned op=0;op<2;++op) for (unsigned n=0;n<3000;++n) {
        unsigned size=n<512?n:random()%16385;
        unsigned dst=32+random()%64,src=32768+random()%64;
        expected=before;actual=before;
        XexContext a{},b{};
        a.r[1]=b.r[1]=64000;
        a.r[3]=b.r[3]=uint64_t(random())<<32|dst;
        a.r[4]=b.r[4]=op?random():(uint64_t(random())<<32|src);
        a.r[5]=b.r[5]=size;
        for (unsigned r=14;r<32;++r) a.r[r]=b.r[r]=uint64_t(random())<<32|random();
        auto original=op?__imp__xex_sub_823D9890:__imp__xex_sub_823DA950;
        auto native=op?xex_sub_823D9890:xex_sub_823DA950;
        original(a,expected.data()); native(b,actual.data());
        assert(expected==actual && a.r[3]==b.r[3]);
        for (unsigned r=14;r<32;++r) assert(a.r[r]==b.r[r]);
    }
    // Overlap deliberately takes the original forward-copy path, including
    // equal pointers and either ordering of source and destination.
    for (unsigned direction=0;direction<2;++direction) for (unsigned shift=0;shift<32;++shift) {
        expected=before;actual=before;XexContext a{},b{};
        a.r[1]=b.r[1]=64000;a.r[3]=b.r[3]=1024+(direction?shift:0);
        a.r[4]=b.r[4]=1024+(direction?0:shift);a.r[5]=b.r[5]=513;
        __imp__xex_sub_823DA950(a,expected.data());xex_sub_823DA950(b,actual.data());
        assert(expected==actual && a.r[3]==b.r[3]);
    }
    // The original writes sp-8 before reading source bytes, and reloads its
    // return value from that slot after copying. Exercise both alias cases.
    for (unsigned direction=0;direction<2;++direction) for (unsigned offset=0;offset<32;++offset) {
        expected=before;actual=before;XexContext a{},b{};
        a.r[1]=b.r[1]=64000;
        a.r[3]=b.r[3]=direction?1024:63976+offset;
        a.r[4]=b.r[4]=direction?63976+offset:1024;
        a.r[5]=b.r[5]=64;
        __imp__xex_sub_823DA950(a,expected.data());xex_sub_823DA950(b,actual.data());
        assert(expected==actual && a.r[3]==b.r[3]);
    }
}
