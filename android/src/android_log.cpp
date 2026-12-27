#include "android_log.h"

#include <rex/logging.h>
#include <rex/logging/sink.h>
#include <rex/platform.h>

#include <spdlog/sinks/base_sink.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#if defined(__ANDROID__)
#include <android/log.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <sys/sysinfo.h>
#include <sys/types.h>
#include <unistd.h>
#include <unwind.h>
#endif

// Provided by src/crash_trace.cpp (0 if outside mapped guest code).
uint32_t MclaGuestFunctionForHostPc(uintptr_t host_pc);

namespace mcla::logx {

namespace {

constexpr size_t kRingCapacity = 4096;
constexpr size_t kMaxPersistedObjectKeys = 131072;
constexpr uint32_t kObjectFlushInterval = 8;

struct RingEntry {
  double elapsed = 0.0;
  int prio = 4;  // ANDROID_LOG_INFO
  uint32_t tid = 0;
  std::string category;
  std::string text;
};

std::mutex g_app_mu;
std::mutex g_driver_mu;
std::mutex g_obj_mu;

std::vector<RingEntry> g_ring(kRingCapacity);
size_t g_ring_head = 0;
size_t g_ring_count = 0;
const auto g_start_time = std::chrono::steady_clock::now();

std::FILE* g_app_file = nullptr;
std::FILE* g_driver_file = nullptr;
std::FILE* g_obj_file = nullptr;
std::string g_app_path;
std::string g_driver_path;
std::string g_obj_path;

std::string g_files_dir;
std::string g_cache_dir;
std::string g_native_lib_dir;
std::string g_abi = "arm64-v8a";
std::string g_device_model;
std::string g_version_name = "0.1";
int g_sdk_int = 0;
bool g_plugin_staged = false;
std::string g_plugin_error;

std::unordered_set<uint64_t> g_obj_seen;
uint32_t g_obj_pending_flush = 0;

std::atomic<bool> g_handling_crash{false};
std::atomic<bool> g_early_done{false};
std::atomic<bool> g_diag_logged{false};
spdlog::sink_ptr g_rex_sink;

#if defined(__ANDROID__)
struct sigaction g_prev_sigaction[NSIG]{};
bool g_have_prev_sigaction[NSIG]{};
#endif

double ElapsedSeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start_time).count();
}

uint32_t CurrentTid() {
#if defined(__ANDROID__)
  return static_cast<uint32_t>(gettid());
#else
  return 0;
#endif
}

const char* LevelTagForPrio(int prio) {
#if defined(__ANDROID__)
  switch (prio) {
    case ANDROID_LOG_VERBOSE: return "trace ";
    case ANDROID_LOG_DEBUG:   return "debug ";
    case ANDROID_LOG_INFO:    return "info  ";
    case ANDROID_LOG_WARN:    return "warn  ";
    case ANDROID_LOG_ERROR:   return "error ";
    case ANDROID_LOG_FATAL:   return "fatal ";
    default:                  return "info  ";
  }
#else
  (void)prio;
  return "info  ";
#endif
}

#if defined(__ANDROID__)
int SpdlogToAndroidPrio(spdlog::level::level_enum lv) {
  switch (lv) {
    case spdlog::level::trace:    return ANDROID_LOG_VERBOSE;
    case spdlog::level::debug:    return ANDROID_LOG_DEBUG;
    case spdlog::level::info:     return ANDROID_LOG_INFO;
    case spdlog::level::warn:     return ANDROID_LOG_WARN;
    case spdlog::level::err:      return ANDROID_LOG_ERROR;
    case spdlog::level::critical: return ANDROID_LOG_FATAL;
    default:                      return ANDROID_LOG_INFO;
  }
}

std::string ReadSysProp(const char* name) {
  char buf[PROP_VALUE_MAX] = {};
  const int len = __system_property_get(name, buf);
  return len > 0 ? std::string(buf, static_cast<size_t>(len)) : std::string();
}
#endif

void UtcTimeString(char* buf, size_t size) {
  std::time_t now = std::time(nullptr);
  struct tm tm_buf{};
  gmtime_r(&now, &tm_buf);
  std::strftime(buf, size, "%Y-%m-%d %H:%M:%S UTC", &tm_buf);
}

std::FILE* OpenFirstWritable(const char* filename, std::string& out_path,
                               bool append_existing = false, bool* out_resumed = nullptr) {
  std::vector<std::string> candidates;
  candidates.emplace_back(std::string("/sdcard/mcla/") + filename);
  candidates.emplace_back(std::string("/storage/emulated/0/mcla/") + filename);
  if (!g_files_dir.empty()) {
    candidates.emplace_back(g_files_dir + "/" + filename);
  }
  candidates.emplace_back(filename);
  if (out_resumed) *out_resumed = false;
  for (const std::string& p : candidates) {
    std::error_code ec;
    const auto parent = std::filesystem::path(p).parent_path();
    if (!parent.empty()) {
      std::filesystem::create_directories(parent, ec);
    }
    bool has_content = false;
    if (append_existing) {
      const auto sz = std::filesystem::file_size(p, ec);
      has_content = !ec && sz > 0 && sz < (2u << 20);
    }
    const char* mode = (append_existing && has_content) ? "a" : "w";
    if (std::FILE* f = std::fopen(p.c_str(), mode)) {
      out_path = p;
      if (out_resumed) *out_resumed = (append_existing && has_content);
      return f;
    }
  }
  return nullptr;
}

void EnsureAppFileLocked() {
  if (g_app_file) return;
  g_app_file = OpenFirstWritable("app_logs.txt", g_app_path);
  if (!g_app_file) return;
  char time_str[64] = {};
  UtcTimeString(time_str, sizeof(time_str));
  std::fprintf(g_app_file,
               "================================================================================\n"
               "          MIDNIGHT CLUB: LOS ANGELES (LARecomp) - RUNTIME EXECUTION LOG\n"
               "================================================================================\n"
               "Session Started: %s\n"
               "Package:         io.github.mininxd.mclarecomp\n"
               "Version:         %s\n"
               "Architecture:    aarch64-linux-android\n"
               "Log Mode:        Continuous Persistent File Logging\n"
               "================================================================================\n",
               time_str, g_version_name.c_str());
  std::fflush(g_app_file);
}

void EnsureDriverFileLocked() {
  if (g_driver_file) return;
  g_driver_file = OpenFirstWritable("driver_log.txt", g_driver_path);
  if (!g_driver_file) return;
  char time_str[64] = {};
  UtcTimeString(time_str, sizeof(time_str));
  std::fprintf(g_driver_file,
               "============================================================\n"
               " MCLA Android Vulkan & GPU Diagnostic Log\n"
               " Started      : %s\n"
               " Version      : %s\n"
               " LogPath      : %s\n"
               "============================================================\n",
               time_str, g_version_name.c_str(), g_driver_path.c_str());
  std::fflush(g_driver_file);
}

// Forward declaration so EnsureObjectFileLocked can pre-seed prior session keys.
uint64_t HashObjectLine(const char* section, const char* body);

void SeedObjectKeysFromFileLocked(const std::string& path) {
  std::FILE* rf = std::fopen(path.c_str(), "r");
  if (!rf) return;
  char line[4096];
  while (std::fgets(line, sizeof(line), rf)) {
    size_t len = std::strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
      line[--len] = '\0';
    }
    if (line[0] != '[') continue;
    // Line format: "[    0.594] [WARN  ] [SECTION] body"
    const char* b1 = std::strchr(line, ']');
    const char* b2 = b1 ? std::strchr(b1 + 1, ']') : nullptr;
    if (b1 && b2 && std::string_view(b1, size_t(b2 - b1 + 1)).find("INFO") != std::string_view::npos) {
      continue;
    }
    const char* s_open = b2 ? std::strchr(b2 + 1, '[') : nullptr;
    const char* s_close = s_open ? std::strchr(s_open + 1, ']') : nullptr;
    if (!s_open || !s_close) continue;
    std::string sec(s_open + 1, s_close);
    while (!sec.empty() && sec.back() == ' ') sec.pop_back();
    const char* body = s_close + 1;
    while (*body == ' ') ++body;
    if (g_obj_seen.size() < kMaxPersistedObjectKeys) {
      g_obj_seen.insert(HashObjectLine(sec.c_str(), body));
    }
  }
  std::fclose(rf);
}

void EnsureObjectFileLocked() {
  if (g_obj_file) return;
  // Never reset object_logs.txt across close/reopen: append to existing history
  // and pre-seed deduplication hashes from prior runs.
  bool resumed = false;
  g_obj_file = OpenFirstWritable("object_logs.txt", g_obj_path, true, &resumed);
  if (!g_obj_file) return;
  if (resumed) {
    SeedObjectKeysFromFileLocked(g_obj_path);
  }
  char time_str[64] = {};
  UtcTimeString(time_str, sizeof(time_str));
  if (!resumed) {
    std::fprintf(g_obj_file,
                 "=== MCLA Android 3D Object, Render, Shader & Audio Accuracy Log ===\n"
                 "# Mode: INFO (per-session rendered catalog) + WARN/ERROR/DANGER (deduplicated)\n"
                 "# Format: [SSSSS.MMM] [LEVEL ] [SECTION] message\n"
                 "# Levels: [INFO  ] rendered catalog  [WARN  ] minor  [ERROR ] broken  [DANGER] critical\n"
                 "\n"
                 "=== SESSION START %s ===\n",
                 time_str);
  } else {
    std::fprintf(g_obj_file,
                 "\n=== SESSION RESUMED %s (known_unique=%zu) ===\n",
                 time_str, g_obj_seen.size());
  }
  std::fflush(g_obj_file);
}

bool IsHexChar(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// Address-independent 64-bit FNV-1a hash: masks transient 0x... hex pointers
// so repeated frame anomalies deduplicate across object_logs.txt.
uint64_t HashObjectLine(const char* section, const char* body) {
  uint64_t h = 0xCBF29CE484222325ull;
  auto mix = [&](unsigned char ch) {
    h ^= static_cast<uint64_t>(ch);
    h *= 0x100000001B3ull;
  };
  if (section) {
    for (const char* p = section; *p; ++p) mix(static_cast<unsigned char>(*p));
  }
  mix('|');
  if (!body) return h;
  const size_t len = std::strlen(body);
  for (size_t i = 0; i < len;) {
    if (i + 2 < len && body[i] == '0' && (body[i + 1] == 'x' || body[i + 1] == 'X') &&
        IsHexChar(body[i + 2])) {
      mix('0');
      mix('x');
      mix('*');
      i += 2;
      while (i < len && IsHexChar(body[i])) ++i;
      continue;
    }
    mix(static_cast<unsigned char>(body[i]));
    ++i;
  }
  return h;
}

void RecordAppLine(int prio, const char* category, const char* text) {
  const double t = ElapsedSeconds();
  const uint32_t tid = CurrentTid();
  const char* cat = (category && category[0]) ? category : "mcla";
  const char* msg = text ? text : "";

#if defined(__ANDROID__)
  __android_log_print(prio, "MCLA", "[%9.3f] [%s] [t%04x] [%s] %s",
                      t, LevelTagForPrio(prio), tid, cat, msg);
#endif

  std::lock_guard<std::mutex> lock(g_app_mu);
  g_ring[g_ring_head] = RingEntry{t, prio, tid, cat, msg};
  g_ring_head = (g_ring_head + 1) % kRingCapacity;
  if (g_ring_count < kRingCapacity) ++g_ring_count;

  EnsureAppFileLocked();
  if (g_app_file) {
    std::fprintf(g_app_file, "[%9.3f] [%s] [t%04x] [%-8s] %s\n",
                 t, LevelTagForPrio(prio), tid, cat, msg);
#if defined(__ANDROID__)
    if (prio >= ANDROID_LOG_WARN || g_ring_count < 64) {
      std::fflush(g_app_file);
    }
#else
    std::fflush(g_app_file);
#endif
  }
}

bool IsBenignObjectNoise(std::string_view text) {
  return text.find("Available Vulkan physical devices") != std::string_view::npos ||
         text.find("] * 0: ") != std::string_view::npos ||
         text.find("file 'gamecontrollerdb.txt' does not exist") != std::string_view::npos ||
         text.find("no shader pack at ") != std::string_view::npos ||
         text.find("[NtCreateFile] FAILED: path='t:\\") != std::string_view::npos;
}

const char* ClassifyObjectSection(std::string_view cat, std::string_view text) {
  if (cat == "apu" || text.find("audio") != std::string_view::npos ||
      text.find("XMA") != std::string_view::npos || text.find("AAudio") != std::string_view::npos) {
    return "AUDIO";
  }
  if (text.find("shader") != std::string_view::npos || text.find("Shader") != std::string_view::npos ||
      text.find("pipeline") != std::string_view::npos || text.find("SPIR-V") != std::string_view::npos) {
    return "SHADER";
  }
  if (cat == "gpu" || text.find("Vulkan") != std::string_view::npos ||
      text.find("xenos") != std::string_view::npos || text.find("EDRAM") != std::string_view::npos ||
      text.find("texture") != std::string_view::npos || text.find("render") != std::string_view::npos) {
    return "RENDER";
  }
  if (cat == "fs" || text.find("xarchive") != std::string_view::npos ||
      text.find("default.xex") != std::string_view::npos) {
    return "VFS";
  }
  if (cat == "kernel" || cat == "xam") {
    return "KERNEL";
  }
  return "RUNTIME";
}

class MclaSpdlogSink final : public spdlog::sinks::base_sink<std::mutex> {
 protected:
  void sink_it_(const spdlog::details::log_msg& msg) override {
    std::string cat(msg.logger_name.begin(), msg.logger_name.end());
    spdlog::memory_buf_t formatted;
    formatter_->format(msg, formatted);
    std::string text(formatted.begin(), formatted.end());
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
      text.pop_back();
    }
#if defined(__ANDROID__)
    const int prio = SpdlogToAndroidPrio(msg.level);
#else
    const int prio = 4;
#endif
    RecordAppLine(prio, cat.c_str(), text.c_str());

    if (msg.level < spdlog::level::warn) {
      if (cat == "gpu" && text.find("[DIAG]") != std::string_view::npos) {
        WriteDriver("INFO", "DIAG", "%s", text.c_str());
        const size_t dpos = text.find("[DIAG] ");
        const std::string_view body =
            (dpos != std::string_view::npos) ? std::string_view(text).substr(dpos + 7)
                                             : std::string_view(text);
        if (body.rfind("Shader rendered", 0) == 0 ||
            body.rfind("Placeholder skipped", 0) == 0 ||
            body.rfind("Memexport omitted", 0) == 0) {
          WriteObject(ObjSeverity::Info, "SHADER", "%.*s", int(body.size()), body.data());
        } else if (body.rfind("Texture #", 0) == 0) {
          WriteObject(ObjSeverity::Info, "TEXTURE", "%.*s", int(body.size()), body.data());
        } else if (body.rfind("Resolve #", 0) == 0) {
          WriteObject(ObjSeverity::Info, "RENDER", "%.*s", int(body.size()), body.data());
        }
      }
    } else {
      const ObjSeverity osev = msg.level >= spdlog::level::critical
                                   ? ObjSeverity::Danger
                                   : (msg.level >= spdlog::level::err ? ObjSeverity::Error
                                                                      : ObjSeverity::Warn);
      const char* section = ClassifyObjectSection(cat, text);
      if (msg.level >= spdlog::level::err || !IsBenignObjectNoise(text)) {
        WriteObject(osev, section, "[%s] %s", cat.c_str(), text.c_str());
      }
      if (cat == "gpu" || text.find("Vulkan") != std::string_view::npos ||
          text.find("xenos") != std::string_view::npos || text.find("Turnip") != std::string_view::npos ||
          text.find("AdrenoTools") != std::string_view::npos ||
          text.find("pipeline") != std::string_view::npos) {
        WriteDriver(msg.level >= spdlog::level::err ? "ERROR" : "WARN", section, "%s", text.c_str());
      }
    }
  }

  void flush_() override { FlushAll(); }
};

#if defined(__ANDROID__)
struct BacktraceState {
  void** current = nullptr;
  void** end = nullptr;
};

_Unwind_Reason_Code UnwindCallback(struct _Unwind_Context* context, void* arg) {
  auto* state = static_cast<BacktraceState*>(arg);
  const uintptr_t pc = _Unwind_GetIP(context);
  if (pc) {
    if (state->current == state->end) return _URC_END_OF_STACK;
    *state->current++ = reinterpret_cast<void*>(pc);
  }
  return _URC_NO_REASON;
}

std::string CaptureBacktrace(int skip = 1, int max_frames = 48) {
  void* buffer[64]{};
  if (max_frames > 64) max_frames = 64;
  BacktraceState state{buffer, buffer + max_frames};
  _Unwind_Backtrace(UnwindCallback, &state);
  const size_t count = static_cast<size_t>(state.current - buffer);

  std::ostringstream ss;
  for (size_t i = static_cast<size_t>(skip); i < count; ++i) {
    void* addr = buffer[i];
    const uint32_t guest_fn = MclaGuestFunctionForHostPc(reinterpret_cast<uintptr_t>(addr));
    Dl_info info{};
    if (dladdr(addr, &info) && info.dli_fname) {
      const char* sname = info.dli_sname ? info.dli_sname : "???";
      const ptrdiff_t soff = info.dli_saddr
                                 ? (reinterpret_cast<const char*>(addr) -
                                    reinterpret_cast<const char*>(info.dli_saddr))
                                 : 0;
      const ptrdiff_t foff = reinterpret_cast<const char*>(addr) -
                             reinterpret_cast<const char*>(info.dli_fbase);
      char line[512];
      if (guest_fn) {
        std::snprintf(line, sizeof(line), "  #%02zu pc %016tx  %s (%s+%td) [guest sub_%08X]\n",
                      i - static_cast<size_t>(skip), foff, info.dli_fname, sname, soff, guest_fn);
      } else {
        std::snprintf(line, sizeof(line), "  #%02zu pc %016tx  %s (%s+%td)\n",
                      i - static_cast<size_t>(skip), foff, info.dli_fname, sname, soff);
      }
      ss << line;
    } else {
      char line[256];
      if (guest_fn) {
        std::snprintf(line, sizeof(line), "  #%02zu pc %p  <unknown> [guest sub_%08X]\n",
                      i - static_cast<size_t>(skip), addr, guest_fn);
      } else {
        std::snprintf(line, sizeof(line), "  #%02zu pc %p  <unknown>\n",
                      i - static_cast<size_t>(skip), addr);
      }
      ss << line;
    }
  }
  return ss.str();
}

void CrashSignalHandler(int sig, siginfo_t* info, void* ucontext) {
  (void)ucontext;
  if (g_handling_crash.exchange(true)) {
    _exit(128 + sig);
  }

  const char* sig_name = "UNKNOWN";
  switch (sig) {
    case SIGSEGV: sig_name = "SIGSEGV (Segmentation fault / Invalid memory access)"; break;
    case SIGABRT: sig_name = "SIGABRT (Aborted / Assertion failure / Fatal error)"; break;
    case SIGBUS:  sig_name = "SIGBUS (Bus error / Misaligned memory access)"; break;
    case SIGFPE:  sig_name = "SIGFPE (Floating-point exception)"; break;
    case SIGILL:  sig_name = "SIGILL (Illegal instruction)"; break;
    case SIGTRAP: sig_name = "SIGTRAP (Trace/Breakpoint trap)"; break;
  }

  char details[512];
  std::snprintf(details, sizeof(details),
                "Signal: %d [%s]\nCode: %d\nFaulting Address: %p\nFaulting Thread ID: %d",
                sig, sig_name, info ? info->si_code : 0, info ? info->si_addr : nullptr,
                static_cast<int>(gettid()));

  SaveCrashReport("Fatal Native Signal", details);

  if (sig >= 0 && sig < NSIG && g_have_prev_sigaction[sig]) {
    sigaction(sig, &g_prev_sigaction[sig], nullptr);
  } else {
    struct sigaction sa{};
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, nullptr);
  }
  raise(sig);
}

void TerminateHandler() {
  std::string details = "std::terminate called";
  if (auto ex = std::current_exception()) {
    try {
      std::rethrow_exception(ex);
    } catch (const std::exception& e) {
      details += std::string(": std::exception: ") + e.what();
    } catch (...) {
      details += ": unknown C++ exception";
    }
  }
  SaveCrashReport("Uncaught C++ Exception", details.c_str());
  std::abort();
}
#endif

void LogSystemDiagnosticsOnce() {
  if (g_diag_logged.exchange(true)) return;
#if defined(__ANDROID__)
  const std::string brand = ReadSysProp("ro.product.brand");
  const std::string model = !g_device_model.empty() ? g_device_model : ReadSysProp("ro.product.model");
  const std::string soc = ReadSysProp("ro.soc.model");
  const std::string hardware = ReadSysProp("ro.hardware");
  const std::string release = ReadSysProp("ro.build.version.release");
  const std::string sdk = ReadSysProp("ro.build.version.sdk");
  struct sysinfo si{};
  double ram_gb = 0.0;
  if (sysinfo(&si) == 0) {
    ram_gb = static_cast<double>(si.totalram) * static_cast<double>(si.mem_unit) /
             (1024.0 * 1024.0 * 1024.0);
  }
  const long cpus = sysconf(_SC_NPROCESSORS_ONLN);
  WriteApp(ANDROID_LOG_INFO, "report",
           "Device: %s %s, Android %s (API %s), SoC=%s hw=%s, CPU=%ld threads, RAM=%.2f GB",
           brand.c_str(), model.c_str(), release.c_str(), sdk.c_str(),
           soc.c_str(), hardware.c_str(), cpus, ram_gb);
  WriteDriver("INFO", "DEVICE",
              "brand=%s model=%s android=%s api=%s soc=%s hw=%s cpus=%ld ram_gb=%.2f",
              brand.c_str(), model.c_str(), release.c_str(), sdk.c_str(),
              soc.c_str(), hardware.c_str(), cpus, ram_gb);
#endif

  static constexpr const char* kCheckFiles[] = {
      "default.xex", "xarchive_audio.rpf", "xarchive_audlo.rpf",
      "xarchive_cache.rpf", "xarchive_music.rpf"
  };
  for (const char* name : kCheckFiles) {
    std::error_code ec;
    const auto p = std::filesystem::path("/sdcard/mcla") / name;
    if (std::filesystem::exists(p, ec)) {
      const auto sz = std::filesystem::file_size(p, ec);
      WriteApp(4, "files", "Found %s (%.2f MiB)", p.c_str(),
               ec ? 0.0 : static_cast<double>(sz) / (1024.0 * 1024.0));
    } else {
      WriteApp(5, "files", "Missing %s", p.c_str());
    }
  }
}

}  // namespace

void InitEarly() {
  if (!g_early_done.exchange(true)) {
    InstallCrashHandlers();
#if defined(__ANDROID__)
    std::set_terminate(TerminateHandler);
#endif
    {
      std::lock_guard<std::mutex> lock(g_app_mu);
      EnsureAppFileLocked();
    }
    {
      std::lock_guard<std::mutex> lock(g_driver_mu);
      EnsureDriverFileLocked();
    }
    {
      std::lock_guard<std::mutex> lock(g_obj_mu);
      EnsureObjectFileLocked();
    }
  }
  AttachRexSinks();
}

void AttachRexSinks() {
  if (!g_rex_sink) {
    g_rex_sink = std::make_shared<MclaSpdlogSink>();
  }
  rex::AddSink(g_rex_sink);
}

void SetRuntimeInfo(const std::string& files_dir, const std::string& cache_dir,
                    const std::string& native_lib_dir, const std::string& abi,
                    const std::string& device_model, int sdk_int,
                    const std::string& version_name, bool plugin_staged,
                    const std::string& plugin_stage, int64_t plugin_stage_ms,
                    const std::string& plugin_error) {
  g_files_dir = files_dir;
  g_cache_dir = cache_dir;
  g_native_lib_dir = native_lib_dir;
  if (!abi.empty()) g_abi = abi;
  if (!device_model.empty()) g_device_model = device_model;
  if (sdk_int > 0) g_sdk_int = sdk_int;
  if (!version_name.empty()) g_version_name = version_name;
  g_plugin_staged = plugin_staged;
  g_plugin_error = plugin_error;

  InitEarly();
  WriteDriver("INFO", "INIT",
              "files_dir=%s cache_dir=%s native_lib_dir=%s abi=%s plugin_staged=%d "
              "plugin_stage=%s plugin_stage_ms=%lld error=%s",
              g_files_dir.c_str(), g_cache_dir.c_str(), g_native_lib_dir.c_str(),
              g_abi.c_str(), plugin_staged ? 1 : 0,
              plugin_stage.c_str(), static_cast<long long>(plugin_stage_ms),
              plugin_error.empty() ? "none" : plugin_error.c_str());
  if (!plugin_staged) {
    WriteObject(ObjSeverity::Error, "RENDER",
                "librexgpu-xenos.so staging failed: %s",
                plugin_error.empty() ? "unknown error" : plugin_error.c_str());
  }
  LogSystemDiagnosticsOnce();
}

void WriteApp(int android_prio, const char* tag, const char* fmt, ...) {
  char buf[4096];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  RecordAppLine(android_prio, tag, buf);
}

void WriteDriver(const char* level, const char* section, const char* fmt, ...) {
  char buf[2048];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);

  const double t = ElapsedSeconds();
  std::lock_guard<std::mutex> lock(g_driver_mu);
  EnsureDriverFileLocked();
  if (g_driver_file) {
    std::fprintf(g_driver_file, "[%9.3f] [%-5s] [%s] %s\n",
                 t, level ? level : "INFO", section ? section : "GPU", buf);
    std::fflush(g_driver_file);
  }
}

void WriteObject(ObjSeverity sev, const char* section, const char* fmt, ...) {
  char buf[2048];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);

  const char* sec = (section && section[0]) ? section : "RUNTIME";
  const char* lvl = "WARN  ";
  if (sev == ObjSeverity::Info) lvl = "INFO  ";
  else if (sev == ObjSeverity::Error) lvl = "ERROR ";
  else if (sev == ObjSeverity::Danger) lvl = "DANGER";

  const uint64_t key = HashObjectLine(sec, buf);
  const double t = ElapsedSeconds();

  std::lock_guard<std::mutex> lock(g_obj_mu);
  if (g_obj_seen.find(key) != g_obj_seen.end()) return;
  if (g_obj_seen.size() < kMaxPersistedObjectKeys) {
    g_obj_seen.insert(key);
  }

  EnsureObjectFileLocked();
  if (g_obj_file) {
    std::fprintf(g_obj_file, "[%9.3f] [%s] [%-7s] %s\n", t, lvl, sec, buf);
    ++g_obj_pending_flush;
    if ((sev != ObjSeverity::Warn && sev != ObjSeverity::Info) ||
        g_obj_pending_flush >= kObjectFlushInterval) {
      std::fflush(g_obj_file);
      g_obj_pending_flush = 0;
    }
  }
}

void FlushAll() {
  {
    std::lock_guard<std::mutex> lock(g_app_mu);
    if (g_app_file) std::fflush(g_app_file);
  }
  {
    std::lock_guard<std::mutex> lock(g_driver_mu);
    if (g_driver_file) std::fflush(g_driver_file);
  }
  {
    std::lock_guard<std::mutex> lock(g_obj_mu);
    if (g_obj_file) {
      std::fflush(g_obj_file);
      g_obj_pending_flush = 0;
    }
  }
}

void InstallCrashHandlers() {
#if defined(__ANDROID__)
  static bool installed = false;
  if (installed) return;
  installed = true;

  static uint8_t alt_stack[65536];
  stack_t ss{};
  ss.ss_sp = alt_stack;
  ss.ss_size = sizeof(alt_stack);
  ss.ss_flags = 0;
  sigaltstack(&ss, nullptr);

  struct sigaction sa{};
  sa.sa_sigaction = CrashSignalHandler;
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&sa.sa_mask);

  const int sigs[] = {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGTRAP};
  for (int sig : sigs) {
    struct sigaction prev{};
    if (sigaction(sig, &sa, &prev) == 0 &&
        prev.sa_handler != SIG_DFL && prev.sa_handler != SIG_IGN) {
      g_prev_sigaction[sig] = prev;
      g_have_prev_sigaction[sig] = true;
    }
  }
#endif
}

void SaveCrashReport(const char* category, const char* details) {
  char time_str[64] = {};
  UtcTimeString(time_str, sizeof(time_str));

  std::ostringstream ss;
  ss << "================================================================================\n"
     << "          MIDNIGHT CLUB: LOS ANGELES (LARecomp) - CRASH REPORT\n"
     << "================================================================================\n"
     << "Timestamp:    " << time_str << "\n"
     << "Package:      io.github.mininxd.mclarecomp\n"
     << "Version:      " << g_version_name << "\n"
     << "Architecture: aarch64-linux-android\n"
     << "Crash Type:   " << (category ? category : "Fatal Crash") << "\n"
     << "--------------------------------------------------------------------------------\n"
     << "Crash Details:\n"
     << ((details && details[0]) ? details : "No additional error message provided.") << "\n\n";

#if defined(__ANDROID__)
  ss << "--------------------------------------------------------------------------------\n"
     << "Native Callstack Backtrace:\n"
     << "--------------------------------------------------------------------------------\n"
     << CaptureBacktrace(1, 48) << "\n";
#endif

  ss << "--------------------------------------------------------------------------------\n"
     << "Pre-Crash Execution Log (In-Memory History leading to crash):\n"
     << "--------------------------------------------------------------------------------\n";
  {
    std::lock_guard<std::mutex> lock(g_app_mu);
    const size_t start_idx = (g_ring_count < kRingCapacity) ? 0 : g_ring_head;
    for (size_t i = 0; i < g_ring_count; ++i) {
      const RingEntry& e = g_ring[(start_idx + i) % kRingCapacity];
      char line[512];
      std::snprintf(line, sizeof(line), "[%9.3f] [%s] [t%04x] [%-8s] ",
                    e.elapsed, LevelTagForPrio(e.prio), e.tid, e.category.c_str());
      ss << line << e.text << "\n";
    }
  }
  ss << "================================================================================\n"
     << "End of Crash Report\n"
     << "================================================================================\n";

  const std::string report = ss.str();

#if defined(__ANDROID__)
  __android_log_write(ANDROID_LOG_FATAL, "MCLA_Crash", report.c_str());
#endif

  std::vector<std::string> crash_paths = {
      "/storage/emulated/0/mcla/crash_log.txt",
      "/sdcard/mcla/crash_log.txt",
  };
  if (!g_files_dir.empty()) {
    crash_paths.push_back(g_files_dir + "/crash_log.txt");
  }
  for (const std::string& path : crash_paths) {
    if (std::FILE* f = std::fopen(path.c_str(), "w")) {
      std::fwrite(report.data(), 1, report.size(), f);
      std::fflush(f);
#if defined(__ANDROID__)
      fsync(fileno(f));
#endif
      std::fclose(f);
    }
  }

  {
    std::lock_guard<std::mutex> lock(g_app_mu);
    EnsureAppFileLocked();
    if (g_app_file) {
      std::fprintf(g_app_file, "\n%s\n", report.c_str());
      std::fflush(g_app_file);
#if defined(__ANDROID__)
      fsync(fileno(g_app_file));
#endif
    }
  }
  FlushAll();
}

}  // namespace mcla::logx

#if defined(__ANDROID__)
extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM*, void*) {
  mcla::logx::InitEarly();
  return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_mininxd_mclarecomp_MclaActivity_nativeRecordCrash(
    JNIEnv* env, jclass, jstring category, jstring details) {
  const char* cat = category ? env->GetStringUTFChars(category, nullptr) : "Java Exception";
  const char* det = details ? env->GetStringUTFChars(details, nullptr) : "";
  mcla::logx::SaveCrashReport(cat, det);
  if (category && cat) env->ReleaseStringUTFChars(category, cat);
  if (details && det) env->ReleaseStringUTFChars(details, det);
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_mininxd_mclarecomp_MclaActivity_nativeSetRuntimeInfo(
    JNIEnv* env, jclass, jstring files_dir, jstring cache_dir, jstring native_lib_dir,
    jstring abi, jstring device_model, jint sdk_int, jstring version_name,
    jboolean plugin_staged, jstring plugin_stage, jlong plugin_stage_ms,
    jstring plugin_error) {
  auto to_str = [env](jstring js) -> std::string {
    if (!js) return {};
    const char* s = env->GetStringUTFChars(js, nullptr);
    std::string out = s ? s : "";
    if (s) env->ReleaseStringUTFChars(js, s);
    return out;
  };
  mcla::logx::SetRuntimeInfo(
      to_str(files_dir), to_str(cache_dir), to_str(native_lib_dir),
      to_str(abi), to_str(device_model), static_cast<int>(sdk_int),
      to_str(version_name), plugin_staged == JNI_TRUE, to_str(plugin_stage),
      static_cast<int64_t>(plugin_stage_ms), to_str(plugin_error));
}
#endif
