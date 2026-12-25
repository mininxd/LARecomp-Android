// Guest crash tracer.
//
// When recompiled code faults on the guest null page, log the host call stack
// with each frame mapped back to the guest function it belongs to. Needs no
// debug symbols: host function addresses come from the dispatch table.

#include "generated/default/mcla_init.h"

#include "mcla_app.h"
#include "android_log.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <utility>
#include <vector>

#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>

#if !defined(_WIN32)
#include <rex/exception_handler.h>
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

constexpr uint32_t kCodeBegin = 0x82130000;
constexpr uint32_t kCodeEnd = 0x827CD054;
uintptr_t g_guest_base = 0;
constexpr uintptr_t kNullPageSize = 0x10000;
constexpr uintptr_t kVirtualHeapsEnd = 0xA0000000;
// Largest plausible distance from a function's entry to an address inside it.
constexpr uintptr_t kMaxFunctionSpan = 0x80000;

std::vector<std::pair<uintptr_t, uint32_t>> g_host_to_guest;

uint32_t GuestFunctionFor(uintptr_t host_pc, uintptr_t* offset) {
  auto it = std::upper_bound(g_host_to_guest.begin(), g_host_to_guest.end(),
                             std::make_pair(host_pc, UINT32_MAX));
  if (it == g_host_to_guest.begin()) {
    return 0;
  }
  --it;
  if (host_pc - it->first > kMaxFunctionSpan) {
    return 0;
  }
  *offset = host_pc - it->first;
  return it->second;
}

#ifdef _WIN32
LONG CALLBACK OnException(EXCEPTION_POINTERS* info) {
  static LONG reported = 0;
  const EXCEPTION_RECORD* record = info->ExceptionRecord;
  if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record->NumberParameters < 2) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  uintptr_t fault = record->ExceptionInformation[1];
  // Also a read of the guest's virtual heaps (up to the physical aliases at 0xA0000000, whose
  // faults are the write watch's): guest code followed a stale or garbage pointer. The first few
  // are logged, then the game's own "Unhandled guest access violation" line is all there is.
  const bool heap_read = record->ExceptionInformation[0] == 0 &&
                         fault >= g_guest_base + kNullPageSize && fault < g_guest_base + kVirtualHeapsEnd;
  if (!heap_read && (fault < g_guest_base || fault >= g_guest_base + kNullPageSize)) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  static LONG heap_reads = 0;
  if (heap_read ? InterlockedIncrement(&heap_reads) > 6 : InterlockedExchange(&reported, 1)) {
    return EXCEPTION_CONTINUE_SEARCH;
  }

  REXLOG_ERROR("guest {} {} at guest 0x{:08X}; host stack (innermost first):",
               heap_read ? "heap" : "null-page", record->ExceptionInformation[0] ? "write" : "read",
               static_cast<uint32_t>(fault - g_guest_base));
  CONTEXT context = *info->ContextRecord;
  for (int frame = 0; frame < 32 && context.Rip; ++frame) {
    uintptr_t offset = 0;
    if (uint32_t guest = GuestFunctionFor(context.Rip, &offset)) {
      REXLOG_ERROR("  #{:<2} sub_{:08X} +0x{:X} (host)", frame, guest, offset);
    } else {
      REXLOG_ERROR("  #{:<2} host 0x{:016X}", frame, static_cast<uint64_t>(context.Rip));
    }
    DWORD64 image_base = 0;
    PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image_base, nullptr);
    if (!function) {
      // Leaf function: return address is at the top of the stack.
      context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
      context.Rsp += 8;
      continue;
    }
    void* handler_data = nullptr;
    DWORD64 establisher = 0;
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, context.Rip, function, &context,
                     &handler_data, &establisher, nullptr);
  }
  return EXCEPTION_CONTINUE_SEARCH;
}
#endif

#if !defined(_WIN32)
bool OnPosixGuestException(rex::arch::Exception* ex, void*) {
  if (!ex) {
    return false;
  }
  const uintptr_t pc = static_cast<uintptr_t>(ex->pc());
  uintptr_t offset = 0;
  const uint32_t guest_fn = GuestFunctionFor(pc, &offset);

  if (ex->code() == rex::arch::Exception::Code::kIllegalInstruction) {
    static std::atomic<bool> ill_reported{false};
    if (!ill_reported.exchange(true)) {
      if (guest_fn) {
        REXLOG_ERROR("guest illegal instruction in sub_{:08X} +0x{:X} (host 0x{:X})",
                     guest_fn, offset, static_cast<uint64_t>(pc));
        mcla::logx::WriteObject(mcla::logx::ObjSeverity::Danger, "GUEST",
                                "Illegal instruction at sub_%08X+0x%lX (host 0x%llx)",
                                guest_fn, static_cast<unsigned long>(offset),
                                static_cast<unsigned long long>(pc));
      } else {
        REXLOG_ERROR("host illegal instruction at pc=0x{:X}", static_cast<uint64_t>(pc));
        mcla::logx::WriteObject(mcla::logx::ObjSeverity::Danger, "GUEST",
                                "Illegal instruction outside guest table (host 0x%llx)",
                                static_cast<unsigned long long>(pc));
      }
      mcla::logx::FlushAll();
    }
    return false;
  }

  if (ex->code() == rex::arch::Exception::Code::kAccessViolation && g_guest_base != 0) {
    const uintptr_t fault = static_cast<uintptr_t>(ex->fault_address());
    const auto op = ex->access_violation_operation();
    const bool is_read = (op == rex::arch::Exception::AccessViolationOperation::kRead);
    const bool null_page = (fault >= g_guest_base && fault < g_guest_base + kNullPageSize);
    const bool heap_read = is_read && fault >= g_guest_base + kNullPageSize &&
                           fault < g_guest_base + kVirtualHeapsEnd;
    if (!null_page && !heap_read) {
      return false;
    }
    static std::atomic<int> heap_read_count{0};
    static std::atomic<bool> null_page_reported{false};
    if (heap_read ? (heap_read_count.fetch_add(1) >= 6) : null_page_reported.exchange(true)) {
      return false;
    }
    const uint32_t guest_addr = static_cast<uint32_t>(fault - g_guest_base);
    const char* kind = heap_read ? "heap" : "null-page";
    const char* op_str =
        (op == rex::arch::Exception::AccessViolationOperation::kWrite) ? "write" : "read";
    if (guest_fn) {
      REXLOG_ERROR("guest {} {} at guest 0x{:08X} in sub_{:08X} +0x{:X}", kind, op_str,
                   guest_addr, guest_fn, offset);
      mcla::logx::WriteObject(
          heap_read ? mcla::logx::ObjSeverity::Warn : mcla::logx::ObjSeverity::Danger,
          "GUEST", "Guest %s %s at 0x%08X in sub_%08X+0x%lX", kind, op_str, guest_addr,
          guest_fn, static_cast<unsigned long>(offset));
    } else {
      REXLOG_ERROR("guest {} {} at guest 0x{:08X} from host 0x{:X}", kind, op_str,
                   guest_addr, static_cast<uint64_t>(pc));
      mcla::logx::WriteObject(
          heap_read ? mcla::logx::ObjSeverity::Warn : mcla::logx::ObjSeverity::Danger,
          "GUEST", "Guest %s %s at 0x%08X from host 0x%llx", kind, op_str, guest_addr,
          static_cast<unsigned long long>(pc));
    }
    mcla::logx::FlushAll();
  }
  return false;
}
#endif

}  // namespace

// Guest function containing a host address inside recompiled code, or 0.
uint32_t MclaGuestFunctionForHostPc(uintptr_t host_pc) {
  uintptr_t offset = 0;
  return GuestFunctionFor(host_pc, &offset);
}

// Every guest function's host entry (sorted), for the sampling profiler.
const std::vector<std::pair<uintptr_t, uint32_t>>& MclaGuestFunctionTable() {
  return g_host_to_guest;
}

void MclaApp::InstallCrashTrace() {
  g_guest_base = reinterpret_cast<uintptr_t>(runtime()->virtual_membase());
  auto* dispatcher = runtime()->function_dispatcher();
  g_host_to_guest.clear();
  for (uint32_t address = kCodeBegin; address < kCodeEnd; address += 4) {
    if (auto* function = dispatcher->GetFunction(address)) {
      g_host_to_guest.emplace_back(reinterpret_cast<uintptr_t>(function), address);
    }
  }
  std::sort(g_host_to_guest.begin(), g_host_to_guest.end());
  REXLOG_INFO("crash trace: {} guest functions mapped", g_host_to_guest.size());
#ifdef _WIN32
  AddVectoredExceptionHandler(1, OnException);
#else
  rex::arch::ExceptionHandler::Install(OnPosixGuestException, nullptr);
  mcla::logx::WriteDriver("INFO", "CRASH", "POSIX guest fallback trace registered (%zu fns)",
                          g_host_to_guest.size());
#endif
  StartProfilerIfRequested();
}
