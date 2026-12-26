// Motion blur and depth of field, controlled as options without an in-game
// menu.
//
// These were previously offered by the custom pause-menu pages (alongside the
// display gamma option in src/display_gamma.cpp). The pause-menu additions are
// gone; the options still default to the game's shipped values, can be changed
// in mcla.toml or on the command line, and are applied through these hooks.
// See config/graphics_options.toml for the hook addresses.

#include "generated/default/mcla_init.h"

#include <cstring>

#include <rex/cvar.h>
#include <rex/runtime.h>

REXCVAR_DEFINE_BOOL(mcla_motion_blur, true, "MCLA", "Motion blur");
REXCVAR_DEFINE_BOOL(mcla_depth_of_field, true, "MCLA", "Depth of field blur");

namespace {

uint8_t* Membase() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->virtual_membase() : nullptr;
}

}  // namespace

bool mcla_motion_blur_gate(PPCRegister& r3) {
  if (REXCVAR_GET(mcla_motion_blur)) {
    return false;
  }
  r3.u64 = 0;
  return true;
}

void mcla_dof_composite(PPCRegister& r3) {
  if (REXCVAR_GET(mcla_depth_of_field) || !r3.u32) {
    return;
  }
  if (uint8_t* base = Membase()) {
    std::memset(base + r3.u32 + 0xF0, 0, 16);
  }
}
