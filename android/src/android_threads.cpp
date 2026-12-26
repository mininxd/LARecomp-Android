#include "android_threads.h"

#include <rex/logging.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>

#if defined(__ANDROID__) || defined(__linux__)
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace mcla::threads {

namespace {

#if defined(__ANDROID__) || defined(__linux__)
constexpr int kMaxTrackedCpus = 64;

struct CpuTopology {
  bool heterogeneous = false;
  cpu_set_t perf_mask{};
  cpu_set_t little_mask{};
  uint32_t perf_count = 0;
  uint32_t little_count = 0;
};

const CpuTopology& GetTopology() {
  static CpuTopology topo;
  static std::once_flag once;
  std::call_once(once, []() {
    CPU_ZERO(&topo.perf_mask);
    CPU_ZERO(&topo.little_mask);

    std::array<uint64_t, kMaxTrackedCpus> freqs{};
    std::array<bool, kMaxTrackedCpus> present{};
    uint64_t min_freq = UINT64_MAX;
    uint64_t max_freq = 0;
    int count = 0;

    for (int cpu = 0; cpu < kMaxTrackedCpus; ++cpu) {
      char path[96];
      std::snprintf(path, sizeof(path),
                    "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu);
      std::FILE* f = std::fopen(path, "r");
      if (!f) continue;
      unsigned long long khz = 0;
      if (std::fscanf(f, "%llu", &khz) == 1 && khz > 0) {
        freqs[cpu] = static_cast<uint64_t>(khz);
        present[cpu] = true;
        min_freq = std::min(min_freq, freqs[cpu]);
        max_freq = std::max(max_freq, freqs[cpu]);
        ++count;
      }
      std::fclose(f);
    }

    if (count <= 1 || min_freq == UINT64_MAX || max_freq <= min_freq) {
      return;
    }

    for (int cpu = 0; cpu < kMaxTrackedCpus; ++cpu) {
      if (!present[cpu]) continue;
      if (freqs[cpu] > min_freq) {
        CPU_SET(cpu, &topo.perf_mask);
        ++topo.perf_count;
      } else {
        CPU_SET(cpu, &topo.little_mask);
        ++topo.little_count;
      }
    }
    topo.heterogeneous = topo.perf_count > 0 && topo.little_count > 0;
    REXLOG_INFO(
        "[THREADS] Android CPU topology: heterogeneous={} perf_cores={} little_cores={} "
        "freq_khz={}..{}",
        topo.heterogeneous, topo.perf_count, topo.little_count, min_freq, max_freq);
  });
  return topo;
}

void ApplyCoreMask(const cpu_set_t& desired, bool use_mask, const char* role, const char* tier,
                   int nice_val) {
  int pinned_cpus = -1;
  if (use_mask) {
    cpu_set_t allowed{};
    CPU_ZERO(&allowed);
    if (sched_getaffinity(0, sizeof(allowed), &allowed) == 0) {
      cpu_set_t target{};
      CPU_ZERO(&target);
      CPU_AND(&target, &allowed, &desired);
      const int n = CPU_COUNT(&target);
      if (n > 0 && n < CPU_COUNT(&allowed)) {
        if (sched_setaffinity(0, sizeof(target), &target) == 0) {
          pinned_cpus = n;
        }
      }
    }
  }

  int applied_nice = 0;
  if (nice_val != 0) {
    if (setpriority(PRIO_PROCESS, 0, nice_val) == 0) {
      applied_nice = nice_val;
    } else if (nice_val < 0 && setpriority(PRIO_PROCESS, 0, -1) == 0) {
      applied_nice = -1;
    }
  }

  REXLOG_INFO("[THREADS] {} -> tier={} cpus={} nice={}", role ? role : "thread", tier, pinned_cpus,
              applied_nice);
}
#endif

}  // namespace

void PinCurrentThreadPerf(const char* role, int nice_val) {
#if defined(__ANDROID__) || defined(__linux__)
  const CpuTopology& topo = GetTopology();
  const bool pin_perf = topo.heterogeneous && topo.perf_count >= 3;
  ApplyCoreMask(topo.perf_mask, pin_perf, role, pin_perf ? "perf" : "perf-any", nice_val);
#else
  (void)role;
  (void)nice_val;
#endif
}

void PinCurrentThreadAudio(const char* role, int nice_val) {
#if defined(__ANDROID__) || defined(__linux__)
  const CpuTopology& topo = GetTopology();
  const bool pin_perf = topo.heterogeneous && topo.perf_count >= 3;
  ApplyCoreMask(topo.perf_mask, pin_perf, role, pin_perf ? "audio-perf" : "audio-any", nice_val);
#else
  (void)role;
  (void)nice_val;
#endif
}

void PinCurrentThreadBackground(const char* role, int nice_val) {
#if defined(__ANDROID__) || defined(__linux__)
  const CpuTopology& topo = GetTopology();
  const bool pin_little = topo.heterogeneous && topo.perf_count >= 4 && topo.little_count >= 4;
  const int target_nice = (nice_val != 0) ? nice_val : 4;
  ApplyCoreMask(topo.little_mask, pin_little, role, pin_little ? "background" : "bg-any",
                target_nice);
#else
  (void)role;
  (void)nice_val;
#endif
}

}  // namespace mcla::threads

#if defined(__ANDROID__)
// Bionic gives new threads ~1 MiB stack by default vs 8 MiB on glibc.
// Deep RAGE + Vulkan + SPIR-V call stacks risk stack overflow under 1 MiB.
extern "C" int __real_pthread_create(pthread_t* thread, const pthread_attr_t* attr,
                                     void* (*start_routine)(void*), void* arg);

extern "C" int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attr,
                                     void* (*start_routine)(void*), void* arg) {
  constexpr size_t kMinStackBytes = 8u * 1024u * 1024u;
  if (attr) {
    size_t size = 0;
    if (pthread_attr_getstacksize(attr, &size) == 0 && size >= kMinStackBytes) {
      return __real_pthread_create(thread, attr, start_routine, arg);
    }
    pthread_attr_t copy = *attr;
    pthread_attr_setstacksize(&copy, kMinStackBytes);
    return __real_pthread_create(thread, &copy, start_routine, arg);
  }
  pthread_attr_t own;
  if (pthread_attr_init(&own) != 0) {
    return __real_pthread_create(thread, attr, start_routine, arg);
  }
  pthread_attr_setstacksize(&own, kMinStackBytes);
  const int rc = __real_pthread_create(thread, &own, start_routine, arg);
  pthread_attr_destroy(&own);
  return rc;
}
#endif
