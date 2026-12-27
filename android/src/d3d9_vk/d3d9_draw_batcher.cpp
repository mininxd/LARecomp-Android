#include "d3d9_draw_batcher.hpp"

namespace mcla::d3d9_vk {

namespace {
bool IsMergeablePrim(D3D9PrimitiveType prim) {
  return prim == D3D9PrimitiveType::kTriangleList ||
         prim == D3D9PrimitiveType::kPointList ||
         prim == D3D9PrimitiveType::kLineList ||
         prim == D3D9PrimitiveType::kQuadList;
}
}  // namespace

std::vector<DrawCmd> DrawBatcher::Batch(const std::vector<DrawCmd>& input) {
  stats_ = {};
  stats_.input_cmds = input.size();
  std::vector<DrawCmd> out;
  out.reserve(input.size());

  bool mergeable_prim = false;
  bool has_prev_draw = false;

  for (const DrawCmd& c : input) {
    if (c.type == CmdType::kBindPipeline) {
      mergeable_prim = IsMergeablePrim(static_cast<D3D9PrimitiveType>(c.u0));
      has_prev_draw = false;
      out.push_back(c);
      continue;
    }

    if (c.type == CmdType::kDraw) {
      ++stats_.input_draws;
      if (has_prev_draw && mergeable_prim && !out.empty() && out.back().type == CmdType::kDraw) {
        DrawCmd& prev = out.back();
        // Contiguous vertex range: prev.start + prev.count == cur.start
        if (prev.u0 + prev.u1 == c.u0) {
          prev.u1 += c.u1;
          ++stats_.merged_draws;
          continue;
        }
      }
      out.push_back(c);
      ++stats_.output_draws;
      has_prev_draw = true;
      continue;
    }

    if (c.type == CmdType::kDrawIndexed) {
      ++stats_.input_draws;
      if (has_prev_draw && mergeable_prim && !out.empty() &&
          out.back().type == CmdType::kDrawIndexed) {
        DrawCmd& prev = out.back();
        // Contiguous index range with identical baseVertex offset
        if (prev.i0 == c.i0 && prev.u0 + prev.u1 == c.u0) {
          prev.u1 += c.u1;
          ++stats_.merged_draws;
          continue;
        }
      }
      out.push_back(c);
      ++stats_.output_draws;
      has_prev_draw = true;
      continue;
    }

    // Any state change / barrier / pass boundary breaks the active batch run.
    has_prev_draw = false;
    out.push_back(c);
  }

  stats_.output_cmds = out.size();
  return out;
}

}  // namespace mcla::d3d9_vk
