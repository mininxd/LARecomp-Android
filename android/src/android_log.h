#pragma once

#include <cstdint>
#include <string>

namespace mcla::logx {

enum class ObjSeverity : uint8_t {
  Info,
  Warn,
  Error,
  Danger,
};

// Initializes persistent logging (/sdcard/mcla/app_logs.txt, driver_log.txt,
// object_logs.txt), installs POSIX crash signal handlers & std::terminate
// handler, and captures early runtime state. Safe to call multiple times.
void InitEarly();

// Attaches the persistent spdlog sink to ReXGlue's logging registry so all
// REXLOG_*, REXGPU_*, REXAPU_*, REXXAM_* messages flow into app_logs.txt,
// logcat, the pre-crash ring buffer, and (for WARN/ERROR) object_logs.txt.
void AttachRexSinks();

// Records Android Java-provided paths & device metadata and writes initial
// system/game-file inventory diagnostics to app_logs.txt and driver_log.txt.
void SetRuntimeInfo(const std::string& files_dir, const std::string& cache_dir,
                    const std::string& native_lib_dir, const std::string& abi,
                    const std::string& device_model, int sdk_int,
                    const std::string& version_name, bool plugin_staged,
                    const std::string& plugin_stage, int64_t plugin_stage_ms,
                    const std::string& plugin_error);

// Logs an informational/warning/error line directly to app_logs.txt + logcat.
void WriteApp(int android_prio, const char* tag, const char* fmt, ...);

// Logs a line to driver_log.txt (Vulkan/GPU/plugin/present diagnostics).
void WriteDriver(const char* level, const char* section, const char* fmt, ...);

// Logs a WARN/ERROR/DANGER anomaly to object_logs.txt with address-independent
// FNV-1a deduplication (matching MC3DR's object_logs.txt format).
void WriteObject(ObjSeverity sev, const char* section, const char* fmt, ...);

// Flushes app_logs.txt, driver_log.txt, and object_logs.txt to storage.
void FlushAll();

// Installs/refreshes POSIX signal handlers (SIGSEGV, SIGABRT, SIGBUS, SIGFPE,
// SIGILL, SIGTRAP) on a dedicated 64 KiB alternate signal stack.
void InstallCrashHandlers();

// Writes a full crash report (backtrace + guest function map + pre-crash ring
// buffer) to /sdcard/mcla/crash_log.txt and appends it to app_logs.txt.
void SaveCrashReport(const char* category, const char* details = nullptr);

}  // namespace mcla::logx
