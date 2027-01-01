#pragma once

#include <cstdint>

namespace mcla {

// Only the city's submission walk uses this context. UI draws keep their own path.
struct PauseWorldRenderState {
  const uint8_t* base = nullptr;
  bool active = false;
  uint32_t tested = 0;
  uint32_t culled = 0;
};

class PauseWorldRenderScope {
 public:
  explicit PauseWorldRenderScope(const uint8_t* base);
  ~PauseWorldRenderScope();
  PauseWorldRenderScope(const PauseWorldRenderScope&) = delete;
  PauseWorldRenderScope& operator=(const PauseWorldRenderScope&) = delete;

 private:
  PauseWorldRenderState previous_;
};

bool CullPauseWorldChunk(uint32_t record);
void ClampPauseWorldView(uint8_t* base, uint32_t stack);

}  // namespace mcla
