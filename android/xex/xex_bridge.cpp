#include "xex_bridge.h"
#include "cpu/ppc_ops.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <vector>

extern XexFunc* const MclaXexImports[];
thread_local uint8_t* mcla_xex_memory_base=nullptr;
namespace {
struct Frame { PPCContext* host; XexContext* guest; Frame* parent; };
thread_local Frame* active=nullptr;
std::once_flag once;
std::vector<XexFunc*> table;
void Init() {
    table.resize((XexCodeEnd-XexCodeBase)/4);
    for (auto m=XexFuncMappings;m->guest;++m) {
        if (m->guest<XexCodeBase || m->guest>=XexCodeEnd || (m->guest&3))
            throw std::runtime_error("XEXRecomp mapping outside image");
        table[(m->guest-XexCodeBase)/4]=m->host;
    }
    REXLOG_INFO("CPU: Xbox360XEXRecomp e15b096; ReXGlue Android services; {} code slots",table.size());
}
constexpr PPCRegister PPCContext::* r_members[]={&PPCContext::r0,&PPCContext::r1,&PPCContext::r2,&PPCContext::r3,&PPCContext::r4,&PPCContext::r5,&PPCContext::r6,&PPCContext::r7,&PPCContext::r8,&PPCContext::r9,&PPCContext::r10,&PPCContext::r11,&PPCContext::r12,&PPCContext::r13,&PPCContext::r14,&PPCContext::r15,&PPCContext::r16,&PPCContext::r17,&PPCContext::r18,&PPCContext::r19,&PPCContext::r20,&PPCContext::r21,&PPCContext::r22,&PPCContext::r23,&PPCContext::r24,&PPCContext::r25,&PPCContext::r26,&PPCContext::r27,&PPCContext::r28,&PPCContext::r29,&PPCContext::r30,&PPCContext::r31};
constexpr PPCRegister PPCContext::* f_members[]={&PPCContext::f0,&PPCContext::f1,&PPCContext::f2,&PPCContext::f3,&PPCContext::f4,&PPCContext::f5,&PPCContext::f6,&PPCContext::f7,&PPCContext::f8,&PPCContext::f9,&PPCContext::f10,&PPCContext::f11,&PPCContext::f12,&PPCContext::f13,&PPCContext::f14,&PPCContext::f15,&PPCContext::f16,&PPCContext::f17,&PPCContext::f18,&PPCContext::f19,&PPCContext::f20,&PPCContext::f21,&PPCContext::f22,&PPCContext::f23,&PPCContext::f24,&PPCContext::f25,&PPCContext::f26,&PPCContext::f27,&PPCContext::f28,&PPCContext::f29,&PPCContext::f30,&PPCContext::f31};
constexpr PPCVRegister PPCContext::* v_members[]={&PPCContext::v0,&PPCContext::v1,&PPCContext::v2,&PPCContext::v3,&PPCContext::v4,&PPCContext::v5,&PPCContext::v6,&PPCContext::v7,&PPCContext::v8,&PPCContext::v9,&PPCContext::v10,&PPCContext::v11,&PPCContext::v12,&PPCContext::v13,&PPCContext::v14,&PPCContext::v15,&PPCContext::v16,&PPCContext::v17,&PPCContext::v18,&PPCContext::v19,&PPCContext::v20,&PPCContext::v21,&PPCContext::v22,&PPCContext::v23,&PPCContext::v24,&PPCContext::v25,&PPCContext::v26,&PPCContext::v27,&PPCContext::v28,&PPCContext::v29,&PPCContext::v30,&PPCContext::v31,&PPCContext::v32,&PPCContext::v33,&PPCContext::v34,&PPCContext::v35,&PPCContext::v36,&PPCContext::v37,&PPCContext::v38,&PPCContext::v39,&PPCContext::v40,&PPCContext::v41,&PPCContext::v42,&PPCContext::v43,&PPCContext::v44,&PPCContext::v45,&PPCContext::v46,&PPCContext::v47,&PPCContext::v48,&PPCContext::v49,&PPCContext::v50,&PPCContext::v51,&PPCContext::v52,&PPCContext::v53,&PPCContext::v54,&PPCContext::v55,&PPCContext::v56,&PPCContext::v57,&PPCContext::v58,&PPCContext::v59,&PPCContext::v60,&PPCContext::v61,&PPCContext::v62,&PPCContext::v63,&PPCContext::v64,&PPCContext::v65,&PPCContext::v66,&PPCContext::v67,&PPCContext::v68,&PPCContext::v69,&PPCContext::v70,&PPCContext::v71,&PPCContext::v72,&PPCContext::v73,&PPCContext::v74,&PPCContext::v75,&PPCContext::v76,&PPCContext::v77,&PPCContext::v78,&PPCContext::v79,&PPCContext::v80,&PPCContext::v81,&PPCContext::v82,&PPCContext::v83,&PPCContext::v84,&PPCContext::v85,&PPCContext::v86,&PPCContext::v87,&PPCContext::v88,&PPCContext::v89,&PPCContext::v90,&PPCContext::v91,&PPCContext::v92,&PPCContext::v93,&PPCContext::v94,&PPCContext::v95,&PPCContext::v96,&PPCContext::v97,&PPCContext::v98,&PPCContext::v99,&PPCContext::v100,&PPCContext::v101,&PPCContext::v102,&PPCContext::v103,&PPCContext::v104,&PPCContext::v105,&PPCContext::v106,&PPCContext::v107,&PPCContext::v108,&PPCContext::v109,&PPCContext::v110,&PPCContext::v111,&PPCContext::v112,&PPCContext::v113,&PPCContext::v114,&PPCContext::v115,&PPCContext::v116,&PPCContext::v117,&PPCContext::v118,&PPCContext::v119,&PPCContext::v120,&PPCContext::v121,&PPCContext::v122,&PPCContext::v123,&PPCContext::v124,&PPCContext::v125,&PPCContext::v126,&PPCContext::v127};
constexpr PPCCRRegister PPCContext::* cr_members[]={&PPCContext::cr0,&PPCContext::cr1,&PPCContext::cr2,&PPCContext::cr3,&PPCContext::cr4,&PPCContext::cr5,&PPCContext::cr6,&PPCContext::cr7};
}
namespace mcla::xex {
void FromHost(PPCContext& host,XexContext& ctx) {
    for (unsigned i=0;i<32;++i) { ctx.r[i]=(host.*r_members[i]).u64; ctx.f[i]=(host.*f_members[i]).f64; }
    for (unsigned i=0;i<128;++i) std::memcpy(&ctx.v[i],&(host.*v_members[i]),16);
    for (unsigned i=0;i<8;++i) { auto& c=host.*cr_members[i]; ctx.cr[i]={bool(c.lt),bool(c.gt),bool(c.eq),bool(c.so)}; }
    ctx.ctr=host.ctr.u64; ctx.lr=host.lr; ctx.msr=host.msr;
    ctx.xer_ca=host.xer.ca; ctx.xer_ov=host.xer.ov; ctx.xer_so=host.xer.so; ctx.vscr_sat=host.vscr_sat;
#ifdef __aarch64__
    constexpr unsigned rn[]={0,2,3,1};
    ctx.fpscr=(ctx.fpscr&~7u)|rn[(host.fpscr.csr>>22)&3]|((host.fpscr.csr&(1u<<24))?4u:0u);
#else
    constexpr unsigned rn[]={0,3,2,1};
    ctx.fpscr=(ctx.fpscr&~7u)|rn[(host.fpscr.csr>>13)&3]|((host.fpscr.csr&0x8040)?4u:0u);
#endif
}
void ToHost(const XexContext& ctx,PPCContext& host) {
    for (unsigned i=0;i<32;++i) { (host.*r_members[i]).u64=ctx.r[i]; (host.*f_members[i]).f64=ctx.f[i]; }
    for (unsigned i=0;i<128;++i) std::memcpy(&(host.*v_members[i]),&ctx.v[i],16);
    for (unsigned i=0;i<8;++i) { auto& c=host.*cr_members[i]; c.lt=ctx.cr[i].lt; c.gt=ctx.cr[i].gt; c.eq=ctx.cr[i].eq; c.so=ctx.cr[i].so; }
    host.ctr.u64=ctx.ctr; host.lr=ctx.lr; host.msr=uint32_t(ctx.msr);
    host.xer.ca=ctx.xer_ca; host.xer.ov=ctx.xer_ov; host.xer.so=ctx.xer_so; host.vscr_sat=ctx.vscr_sat;
    host.fpscr.storeFromGuest(ctx.fpscr&3);
    if (ctx.fpscr&4) host.fpscr.enableFlushMode(); else host.fpscr.disableFlushMode();
}
PPCContext& Host(XexContext& ctx) {
    if (!ctx.host) throw std::runtime_error("XEXRecomp call outside Android CPU bridge");
    return *static_cast<PPCContext*>(ctx.host);
}
void Enter(PPCContext& host,uint8_t* base,XexFunc* body) {
    std::call_once(once,Init);
    XexContext storage{};
    auto* ctx=&storage;
    for (auto f=active;f;f=f->parent) if (f->host==&host) { ctx=f->guest; break; }
    if (ctx==&storage) {
        ctx->reserve_addr=0xFFFFFFFFu;
        ctx->table=table.data(); ctx->imports=MclaXexImports; ctx->host=&host;
    }
    FromHost(host,*ctx);
    Frame frame{&host,ctx,active};
    struct Restore { Frame* parent; uint8_t* memory; ~Restore(){active=parent;mcla_xex_memory_base=memory;} } restore{active,mcla_xex_memory_base};
    mcla_xex_memory_base=base;
    active=&frame;
    body(*ctx,base);
    ToHost(*ctx,host);
}
void CallHost(XexContext& ctx,uint8_t* base,PPCFunc* fn) {
    auto& host=Host(ctx);
    ToHost(ctx,host);
    fn(host,base);
    FromHost(host,ctx);
}
}
void ppc_icall(XexContext& ctx,uint8_t* base,uint32_t target) {
    if (!(target&3) && target>=XexCodeBase && target<XexCodeEnd)
        if (auto fn=ctx.table[(target-XexCodeBase)/4]) return fn(ctx,base);
    auto& host=mcla::xex::Host(ctx);
    host.last_indirect_target=target;
    auto fn=rex::runtime::ResolveIndirectFunction(target);
    if (!fn) ppc_trap(ctx,target,"unregistered indirect function");
    mcla::xex::CallHost(ctx,base,fn);
}
void ppc_jump_ctr(XexContext& ctx,uint8_t* base) { ppc_icall(ctx,base,uint32_t(ctx.ctr)); }
[[noreturn]] void ppc_trap(XexContext& ctx,uint32_t address,const char* what) {
    REXLOG_ERROR("XEXRecomp trap at {:08X}, LR {:08X}, SP {:08X}: {}",address,uint32_t(ctx.lr),uint32_t(ctx.r[1]),what);
    char message[256]; std::snprintf(message,sizeof(message),"XEXRecomp trap %08X: %s",address,what);
    throw std::runtime_error(message);
}
uint64_t ppc_timebase() { return rex::chrono::Clock::QueryGuestTickCount(); }
void ppc_fpscr_changed(XexContext& ctx) {
    auto& host=mcla::xex::Host(ctx);
    host.fpscr.storeFromGuest(ctx.fpscr&3);
    if (ctx.fpscr&4) host.fpscr.enableFlushMode(); else host.fpscr.disableFlushMode();
}
void ppc_note(const char* what) { REXLOG_WARN("XEXRecomp: {}",what); }
void ppc_trace(XexContext& ctx,uint32_t address,bool entry) {
    REXLOG_INFO("XEXRecomp {} {:08X}, r3 {:016X}",entry?"enter":"return",address,ctx.r[3]);
}
void ppc_debug_print(uint8_t* base,uint32_t text,uint32_t size) {
    if (uint64_t(text)+size>0x100000000ull) throw std::runtime_error("XEXRecomp debug string outside memory");
    REXLOG_INFO("guest: {}",std::string_view(reinterpret_cast<char*>(base+text),size));
}
void ppc_syscall(XexContext& ctx,uint8_t*) { ppc_trap(ctx,uint32_t(ctx.lr),"unsupported guest syscall"); }
uint64_t ppc_mfspr(XexContext& ctx,uint32_t) { ppc_trap(ctx,uint32_t(ctx.lr),"unsupported SPR read"); }
void ppc_mtspr(XexContext& ctx,uint32_t,uint64_t) { ppc_trap(ctx,uint32_t(ctx.lr),"unsupported SPR write"); }
void ppc_resume(XexContext& ctx,uint8_t*) { ppc_trap(ctx,uint32_t(ctx.lr),"exception continuation needs Android port"); }
void ppc_jump_mark(uint32_t,jmp_buf*) { throw std::runtime_error("XEXRecomp longjmp bridge is unavailable"); }

uint64_t mcla_xex_mmio_load(const uint8_t* p,unsigned size) {
    uint32_t address=uint32_t(p-mcla_xex_memory_base),hi=0,lo=0;
    auto* mmio=rex::runtime::MMIOHandler::global_handler();
    if (!mmio || !mmio->CheckLoad(address,&hi)) throw std::runtime_error("unhandled XEXRecomp MMIO read");
    if (size==8) {
        if (!mmio->CheckLoad(address+4,&lo)) throw std::runtime_error("unhandled XEXRecomp MMIO low read");
        return (uint64_t(hi)<<32)|lo;
    }
    return hi;
}
void mcla_xex_mmio_store(uint8_t* p,uint64_t value,unsigned size) {
    uint32_t address=uint32_t(p-mcla_xex_memory_base);
    auto* mmio=rex::runtime::MMIOHandler::global_handler();
    if (!mmio || !mmio->CheckStore(address,size==8?uint32_t(value>>32):uint32_t(value)))
        throw std::runtime_error("unhandled XEXRecomp MMIO write");
    if (size==8 && !mmio->CheckStore(address+4,uint32_t(value)))
        throw std::runtime_error("unhandled XEXRecomp MMIO low write");
}
