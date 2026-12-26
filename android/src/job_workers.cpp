// Worker thread priority adjustment for mobile big.LITTLE SoCs (sub_821C4528).
// RAGE physics tasks run continuously on background threads; yielding their OS priority prevents
// them from preempting the main game loop and render command processor threads on mobile cores.

#include "generated/default/mcla_init.h"
#include "android_threads.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#if defined(__ANDROID__) || defined(__linux__)
#include <sys/resource.h>
#endif

REXCVAR_DEFINE_INT32(mcla_physics_nice, 5, "MCLA",
                     "Linux/Android nice value applied to RAGE Physics Task threads (0 = unchanged)")
    .range(0, 19);

namespace {

constexpr uint32_t kNameBytes = 32;
constexpr char kPhysicsPoolName[] = "[RAGE] Physics Task";
std::atomic<int> g_physics_threads_tuned{0};

void TuneThisWorkerThread(const uint8_t* base, uint32_t slot) {
  const int nice_val = REXCVAR_GET(mcla_physics_nice);
  if (nice_val <= 0 || !base || slot < 0x10000u || slot >= 0xE0000000u - kNameBytes) {
    return;
  }
  auto* runtime = rex::Runtime::instance();
  auto* mem = runtime ? runtime->memory() : nullptr;
  if (!mem || !mem->LookupHeap(slot)) {
    return;
  }
  char name[kNameBytes + 1]{};
  std::memcpy(name, base + slot, kNameBytes);
  if (std::strncmp(name, kPhysicsPoolName, sizeof(kPhysicsPoolName) - 1) != 0) {
    return;
  }
#if defined(__ANDROID__) || defined(__linux__)
  const int rc = setpriority(PRIO_PROCESS, 0, nice_val);
  mcla::threads::PinCurrentThreadBackground("RAGE Physics Task", 0);
  const int n = g_physics_threads_tuned.fetch_add(1, std::memory_order_relaxed) + 1;
  REXLOG_INFO("[WORKERS] RAGE Physics Task thread #{} set to nice {} (rc={})", n, nice_val, rc);
#endif
}

}  // namespace

extern "C" REX_FUNC(sub_821C4528) {
  TuneThisWorkerThread(base, ctx.r3.u32);
  __imp__sub_821C4528(ctx, base);
}
