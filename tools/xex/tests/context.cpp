#include "xex_bridge.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <cfenv>
int main() {
    PPCContext host{};
    host.fpscr.InitHost();
    XexContext input{},output{};
    for (unsigned i=0;i<32;++i) {
        input.r[i]=0xF123456789ABCDEFuLL+i;
        uint64_t bits=0x7FF8000012340000uLL+i;
        std::memcpy(&input.f[i],&bits,8);
    }
    for (unsigned i=0;i<128;++i) for (unsigned j=0;j<16;++j) input.v[i][j]=uint8_t(i*17+j);
    for (unsigned i=0;i<8;++i) input.cr[i]={bool(i&1),bool(i&2),bool(i&4),true};
    input.ctr=0xB123456789ABCDEFuLL;input.lr=0xC123456789ABCDEFuLL;
    input.xer_ca=1;input.xer_ov=1;input.xer_so=1;input.vscr_sat=1;input.msr=0x2008000;
    for (unsigned mode=0;mode<8;++mode) {
        input.fpscr=mode;
        mcla::xex::ToHost(input,host);
        assert(host.r0.u64==input.r[0] && host.r3.u64==input.r[3] && host.r31.u64==input.r[31]);
        assert(std::memcmp(&host.f1,&input.f[1],8)==0);
        assert(std::memcmp(host.v97.u8,&input.v[97],16)==0);
        assert(host.cr6.gt==input.cr[6].gt && host.cr6.eq==input.cr[6].eq);
        mcla::xex::FromHost(host,output);
        assert(std::memcmp(input.r,output.r,sizeof(input.r))==0);
        assert(std::memcmp(input.f,output.f,sizeof(input.f))==0);
        assert(std::memcmp(input.v,output.v,sizeof(input.v))==0);
        assert(std::memcmp(input.cr,output.cr,sizeof(input.cr))==0);
        assert(input.ctr==output.ctr && input.lr==output.lr && input.fpscr==output.fpscr);
        assert(input.xer_ca==output.xer_ca && input.xer_ov==output.xer_ov && input.xer_so==output.xer_so);
        assert(input.vscr_sat==output.vscr_sat && input.msr==output.msr);
    }
    host.fpscr.storeFromGuest(0);host.fpscr.disableFlushMode();
}
