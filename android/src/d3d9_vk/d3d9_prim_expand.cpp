#include "d3d9_prim_expand.hpp"

namespace mcla::d3d9_vk {

namespace {
template <typename IndexFn>
uint32_t ExpandImpl(D3D9PrimitiveType prim, uint32_t count, IndexFn fetch,
                    std::vector<uint32_t>& out) {
  out.clear();
  const uint32_t expected = ExpandedTriangleListVertexCount(prim, count);
  if (expected == 0) return 0;
  out.reserve(expected);

  switch (prim) {
    case D3D9PrimitiveType::kQuadList: {
      const uint32_t quads = count / 4u;
      for (uint32_t q = 0; q < quads; ++q) {
        const uint32_t i0 = fetch(q * 4u + 0u);
        const uint32_t i1 = fetch(q * 4u + 1u);
        const uint32_t i2 = fetch(q * 4u + 2u);
        const uint32_t i3 = fetch(q * 4u + 3u);
        out.push_back(i0);
        out.push_back(i1);
        out.push_back(i2);
        out.push_back(i0);
        out.push_back(i2);
        out.push_back(i3);
      }
      break;
    }
    case D3D9PrimitiveType::kTriangleFan: {
      if (count >= 3u) {
        const uint32_t root = fetch(0u);
        for (uint32_t i = 1u; i + 1u < count; ++i) {
          out.push_back(root);
          out.push_back(fetch(i));
          out.push_back(fetch(i + 1u));
        }
      }
      break;
    }
    case D3D9PrimitiveType::kRectangleList: {
      // Each rectangle consumes 3 vertices (v0, v1, v2) and produces 2 triangles.
      // Caller synthesizes the 4th vertex slot using ComputeRectListFourthVertex.
      const uint32_t rects = count / 3u;
      for (uint32_t r = 0; r < rects; ++r) {
        const uint32_t i0 = fetch(r * 3u + 0u);
        const uint32_t i1 = fetch(r * 3u + 1u);
        const uint32_t i2 = fetch(r * 3u + 2u);
        const uint32_t i3 = count + r;  // Appended 4th corner index
        out.push_back(i0);
        out.push_back(i1);
        out.push_back(i2);
        out.push_back(i1);
        out.push_back(i3);
        out.push_back(i2);
      }
      break;
    }
    default:
      for (uint32_t i = 0; i < count; ++i) {
        out.push_back(fetch(i));
      }
      break;
  }
  return static_cast<uint32_t>(out.size());
}
}  // namespace

uint32_t ExpandNonIndexedToTriangleList(D3D9PrimitiveType prim, uint32_t vertex_count,
                                        uint32_t base_vertex, std::vector<uint32_t>& out_indices) {
  return ExpandImpl(prim, vertex_count,
                    [base_vertex](uint32_t i) { return base_vertex + i; }, out_indices);
}

uint32_t ExpandIndices16ToTriangleList(D3D9PrimitiveType prim, const uint16_t* src_indices,
                                       uint32_t count, std::vector<uint32_t>& out_indices) {
  if (!src_indices) {
    out_indices.clear();
    return 0;
  }
  return ExpandImpl(prim, count, [src_indices](uint32_t i) { return src_indices[i]; }, out_indices);
}

uint32_t ExpandIndices32ToTriangleList(D3D9PrimitiveType prim, const uint32_t* src_indices,
                                       uint32_t count, std::vector<uint32_t>& out_indices) {
  if (!src_indices) {
    out_indices.clear();
    return 0;
  }
  return ExpandImpl(prim, count, [src_indices](uint32_t i) { return src_indices[i]; }, out_indices);
}

void ComputeRectListFourthVertex(const float v0[4], const float v1[4], const float v2[4],
                                 float out_v3[4]) {
  for (int i = 0; i < 4; ++i) {
    out_v3[i] = v1[i] + v2[i] - v0[i];
  }
}

}  // namespace mcla::d3d9_vk
