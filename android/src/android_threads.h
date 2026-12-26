#pragma once

namespace mcla::threads {

// Pin the calling thread to non-little (big / prime) CPU cores on heterogeneous
// Android SoCs and optionally raise its scheduler priority (negative nice).
void PinCurrentThreadPerf(const char* role, int nice_val = 0);

// Raise priority (negative nice) and pin to perf cores only when at least 3
// perf cores exist so 2-big+6-little SoCs don't crowd the 2 big cores with audio.
void PinCurrentThreadAudio(const char* role, int nice_val = -4);

// Pin the calling thread to little / efficiency CPU cores when the SoC is
// heterogeneous so background workers do not contend with frame threads.
void PinCurrentThreadBackground(const char* role, int nice_val = 0);

}  // namespace mcla::threads
