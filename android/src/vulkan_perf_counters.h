#pragma once

#ifdef __ANDROID__

#include <rex/system/interfaces/graphics.h>

namespace mcla {

using VulkanPerformanceCounters = rex::system::GpuPerformanceCounters;

}  // namespace mcla

#endif
