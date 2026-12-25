#pragma once

#include <cstdint>

namespace mcla {

void InitDynamicResolution();
void TickDynamicResolution();
uint32_t CurrentDynamicResolutionPercent();
bool IsDynamicResolutionActive();

}  // namespace mcla
