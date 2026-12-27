#include "d3d9_frame_graph.hpp"

#include <unordered_map>

namespace mcla::d3d9_vk {

void FrameGraphCompiler::Compile(const D3D9CmdQueue& queue) {
  passes_.clear();
  elided_resolves_.clear();
  stats_ = {};

  const auto& cmds = queue.commands();
  bool in_pass = false;
  CompiledPass cur{};

  // Pass 1: group commands into render passes.
  for (uint32_t i = 0; i < static_cast<uint32_t>(cmds.size()); ++i) {
    const DrawCmd& c = cmds[i];
    switch (c.type) {
      case CmdType::kBeginPass:
        if (in_pass) {
          cur.end_cmd_index = i;
          passes_.push_back(cur);
        }
        cur = {};
        cur.begin_cmd_index = i;
        cur.color0 = c.color0;
        cur.depth = c.depth;
        cur.load_op_dont_care = c.load_op_dont_care;
        in_pass = true;
        break;
      case CmdType::kEndPass:
        if (in_pass) {
          cur.end_cmd_index = i;
          passes_.push_back(cur);
          in_pass = false;
        }
        break;
      case CmdType::kDraw:
      case CmdType::kDrawIndexed:
        if (in_pass) ++cur.draw_count;
        break;
      case CmdType::kClear:
        if (in_pass) ++cur.clear_count;
        break;
      default:
        break;
    }
  }
  if (in_pass) {
    cur.end_cmd_index = static_cast<uint32_t>(cmds.size());
    passes_.push_back(cur);
  }

  stats_.original_passes = static_cast<uint32_t>(passes_.size());

  // Pass 2: backward liveness analysis on depth targets & color targets.
  // If a depth target is never read again before a subsequent full-RT clear (or frame end),
  // mark it transient (STORE_OP_DONT_CARE) to save TBDR memory bandwidth on mobile GPUs.
  std::unordered_map<uint32_t, bool> depth_needed_later;
  for (int i = static_cast<int>(passes_.size()) - 1; i >= 0; --i) {
    CompiledPass& p = passes_[static_cast<size_t>(i)];
    if (p.depth.valid()) {
      const bool needed = depth_needed_later[p.depth.guest_addr];
      p.depth_store_dont_care = !needed;
      if (p.depth_store_dont_care) {
        ++stats_.transient_depth_passes;
      }
      // If this pass starts with load_op_dont_care (full clear), earlier writes are dead!
      depth_needed_later[p.depth.guest_addr] = !p.load_op_dont_care;
    }
    if (p.load_op_dont_care) {
      ++stats_.dont_care_load_passes;
    }
    // Elide completely empty passes (0 draws and 0 clears).
    if (p.draw_count == 0 && p.clear_count == 0) {
      p.elided = true;
      ++stats_.elided_passes;
    } else {
      ++stats_.active_passes;
    }
  }

  // Pass 3: detect redundant resolves overwritten by a subsequent full-target clear on the
  // same guest address without any intervening draw/present.
  for (uint32_t i = 0; i < static_cast<uint32_t>(cmds.size()); ++i) {
    if (cmds[i].type != CmdType::kResolve) continue;
    const uint32_t dest = cmds[i].u0;
    bool overwritten_before_use = false;
    for (uint32_t j = i + 1; j < static_cast<uint32_t>(cmds.size()); ++j) {
      const DrawCmd& next = cmds[j];
      if (next.type == CmdType::kPresent || next.type == CmdType::kDraw ||
          next.type == CmdType::kDrawIndexed) {
        break;
      }
      if (next.type == CmdType::kBeginPass && next.load_op_dont_care &&
          next.color0.guest_addr == dest) {
        overwritten_before_use = true;
        break;
      }
    }
    if (overwritten_before_use) {
      elided_resolves_.push_back(i);
      ++stats_.elided_resolves;
    }
  }

  // Pass 4: simulate per-image layout transitions to count barriers emitted vs skipped.
  enum class SimLayout : uint8_t { kUnknown, kColorAtt, kDepthAtt, kTransferSrc };
  std::unordered_map<uint32_t, SimLayout> layout_map;
  auto transition = [&](uint32_t addr, SimLayout target) {
    if (addr == 0) return;
    auto& slot = layout_map[addr];
    if (slot == target) {
      ++stats_.barriers_skipped;
    } else {
      slot = target;
      ++stats_.barriers_needed;
    }
  };
  for (const CompiledPass& p : passes_) {
    if (p.elided) continue;
    if (p.color0.valid()) transition(p.color0.guest_addr, SimLayout::kColorAtt);
    if (p.depth.valid()) transition(p.depth.guest_addr, SimLayout::kDepthAtt);
  }
  for (uint32_t i = 0; i < static_cast<uint32_t>(cmds.size()); ++i) {
    if (cmds[i].type == CmdType::kResolve) {
      transition(cmds[i].u0, SimLayout::kTransferSrc);
    }
  }
}

}  // namespace mcla::d3d9_vk
