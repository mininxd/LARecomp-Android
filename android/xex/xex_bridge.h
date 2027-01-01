#pragma once
#include "generated/default/mcla_pch.h"
#include "cpu/ppc_context.h"

namespace mcla::xex {
void Enter(PPCContext& host,uint8_t* base,XexFunc* body);
void CallHost(XexContext& ctx,uint8_t* base,PPCFunc* function);
PPCContext& Host(XexContext& ctx);
void ToHost(const XexContext& ctx,PPCContext& host);
void FromHost(PPCContext& host,XexContext& ctx);
}
