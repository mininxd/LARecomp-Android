#include "d3d9_vk_resources.hpp"

#include <algorithm>
#include <cstring>

namespace mcla::d3d9_vk {

uint64_t RenderPassKey::Hash() const {
  return HashBytes64(this, sizeof(*this));
}

uint64_t FramebufferKey::Hash() const {
  return HashBytes64(this, sizeof(*this));
}

LinearRingAllocator::LinearRingAllocator(size_t capacity_bytes, uint32_t frame_slots)
    : capacity_(capacity_bytes),
      frame_slots_(std::max(1u, frame_slots)) {
  slot_capacity_ = capacity_ / frame_slots_;
}

void LinearRingAllocator::BeginFrame(uint32_t frame_index) {
  current_slot_ = frame_index % frame_slots_;
  cursor_ = current_slot_ * slot_capacity_;
  used_in_frame_ = 0;
}

LinearRingAllocator::Slice LinearRingAllocator::Allocate(size_t size, size_t alignment) {
  if (size == 0 || slot_capacity_ == 0) return {};
  const size_t align = std::max<size_t>(1, alignment);
  const size_t slot_start = current_slot_ * slot_capacity_;
  const size_t slot_end = slot_start + slot_capacity_;
  const size_t aligned = (cursor_ + (align - 1)) & ~(align - 1);
  if (aligned > slot_end || size > slot_end - aligned) {
    return {};
  }
  cursor_ = aligned + size;
  used_in_frame_ = cursor_ - slot_start;
  if (used_in_frame_ > peak_used_) {
    peak_used_ = used_in_frame_;
  }
  return Slice{aligned, size, true};
}

uint32_t MapRenderTargetVkFormat(uint32_t d3d_rt_format) {
  // Observed MCLA runtime log format IDs + core Xenos ColorRenderTargetFormat enums.
  switch (d3d_rt_format) {
    case 0:
      return 37;  // VK_FORMAT_R8G8B8A8_UNORM
    case 1:
      return 44;  // VK_FORMAT_B8G8R8A8_UNORM
    case 2:
      return 64;  // VK_FORMAT_A2B10G10R10_UNORM_PACK32
    case 3:
      return 97;  // VK_FORMAT_R16G16B16A16_SFLOAT (HDR / 7e3 safe host target)
    case 4:
      return 83;  // VK_FORMAT_R16G16_SFLOAT
    case 5:
      return 100; // VK_FORMAT_R32_SFLOAT
    default:
      return 37;  // VK_FORMAT_R8G8B8A8_UNORM
  }
}

uint32_t MapDepthTargetVkFormat(uint32_t d3d_depth_format) {
  switch (d3d_depth_format) {
    case 0:
      return 0;    // No depth
    case 1:
      return 129;  // VK_FORMAT_D24_UNORM_S8_UINT
    case 2:
      return 130;  // VK_FORMAT_D32_SFLOAT_S8_UINT
    default:
      return 126;  // VK_FORMAT_D32_SFLOAT
  }
}

#ifdef D3D9_VK_HAS_VULKAN

namespace {

uint32_t FindMemoryType(VkPhysicalDevice phys, const VkDispatch* dispatch, uint32_t type_filter,
                        VkMemoryPropertyFlags properties) {
  if (!dispatch || !dispatch->get_physical_device_memory_properties) return UINT32_MAX;
  VkPhysicalDeviceMemoryProperties mem_props{};
  dispatch->get_physical_device_memory_properties(phys, &mem_props);
  for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
    if ((type_filter & (1u << i)) &&
        (mem_props.memoryTypes[i].propertyFlags & properties) == properties) {
      return i;
    }
  }
  return UINT32_MAX;
}

}  // namespace

VkPrimitiveTopology MapD3D9Topology(D3D9PrimitiveType prim) {
  switch (prim) {
    case D3D9PrimitiveType::kPointList:
      return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    case D3D9PrimitiveType::kLineList:
      return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case D3D9PrimitiveType::kLineStrip:
    case D3D9PrimitiveType::kLineLoop:
      return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case D3D9PrimitiveType::kTriangleStrip:
      return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case D3D9PrimitiveType::kTriangleList:
    case D3D9PrimitiveType::kTriangleFan:
    case D3D9PrimitiveType::kQuadList:
    case D3D9PrimitiveType::kRectangleList:
    default:
      // Quads/fans/rects are expanded to triangle-list indices by D3D9CmdQueue.
      return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  }
}

VkBlendFactor MapD3D9BlendFactor(uint32_t d3d_blend) {
  switch (d3d_blend) {
    case 0:  return VK_BLEND_FACTOR_ZERO;
    case 1:  return VK_BLEND_FACTOR_ONE;
    case 4:  return VK_BLEND_FACTOR_SRC_COLOR;
    case 5:  return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 6:  return VK_BLEND_FACTOR_SRC_ALPHA;
    case 7:  return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 8:  return VK_BLEND_FACTOR_DST_COLOR;
    case 9:  return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case 10: return VK_BLEND_FACTOR_DST_ALPHA;
    case 11: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case 12: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case 13: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    case 14: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
    case 15: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
    case 16: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    default: return VK_BLEND_FACTOR_ONE;
  }
}

VkBlendOp MapD3D9BlendOp(uint32_t d3d_op) {
  switch (d3d_op) {
    case 0:  return VK_BLEND_OP_ADD;
    case 1:  return VK_BLEND_OP_SUBTRACT;
    case 2:  return VK_BLEND_OP_MIN;
    case 3:  return VK_BLEND_OP_MAX;
    case 4:  return VK_BLEND_OP_REVERSE_SUBTRACT;
    default: return VK_BLEND_OP_ADD;
  }
}

VkCompareOp MapD3D9CompareOp(uint32_t d3d_cmp) {
  switch (d3d_cmp) {
    case 1:  return VK_COMPARE_OP_NEVER;
    case 2:  return VK_COMPARE_OP_LESS;
    case 3:  return VK_COMPARE_OP_EQUAL;
    case 4:  return VK_COMPARE_OP_LESS_OR_EQUAL;
    case 5:  return VK_COMPARE_OP_GREATER;
    case 6:  return VK_COMPARE_OP_NOT_EQUAL;
    case 7:  return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case 8:  return VK_COMPARE_OP_ALWAYS;
    default: return VK_COMPARE_OP_LESS_OR_EQUAL;
  }
}

VkSampleCountFlagBits MapMsaaSamples(uint32_t samples) {
  if (samples >= 8) return VK_SAMPLE_COUNT_8_BIT;
  if (samples >= 4) return VK_SAMPLE_COUNT_4_BIT;
  if (samples >= 2) return VK_SAMPLE_COUNT_2_BIT;
  return VK_SAMPLE_COUNT_1_BIT;
}

VkRenderPassCache::VkRenderPassCache(VkDevice device, const VkDispatch* dispatch)
    : device_(device), dispatch_(dispatch) {}

VkRenderPassCache::~VkRenderPassCache() { Clear(); }

VkRenderPass VkRenderPassCache::GetOrCreate(const RenderPassKey& key) {
  auto it = cache_.find(key);
  if (it != cache_.end()) {
    return it->second;
  }
  if (!device_ || !dispatch_ || !dispatch_->create_render_pass) return VK_NULL_HANDLE;

  VkAttachmentDescription atts[2]{};
  uint32_t att_count = 0;
  VkAttachmentReference color_ref{};
  VkAttachmentReference depth_ref{};
  bool has_color = key.color0_vk_format != 0;
  bool has_depth = key.depth_vk_format != 0;
  const VkSampleCountFlagBits samples = MapMsaaSamples(key.msaa_samples);

  if (has_color) {
    VkAttachmentDescription& c = atts[att_count];
    c.format = static_cast<VkFormat>(key.color0_vk_format);
    c.samples = samples;
    c.loadOp = key.load_op_dont_care ? VK_ATTACHMENT_LOAD_OP_DONT_CARE
                                     : VK_ATTACHMENT_LOAD_OP_LOAD;
    c.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    c.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    c.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    c.initialLayout = key.load_op_dont_care ? VK_IMAGE_LAYOUT_UNDEFINED
                                            : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    c.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_ref = {att_count, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    ++att_count;
  }

  if (has_depth) {
    VkAttachmentDescription& d = atts[att_count];
    d.format = static_cast<VkFormat>(key.depth_vk_format);
    d.samples = samples;
    d.loadOp = key.load_op_dont_care ? VK_ATTACHMENT_LOAD_OP_DONT_CARE
                                     : VK_ATTACHMENT_LOAD_OP_LOAD;
    d.storeOp = key.transient_depth_discard ? VK_ATTACHMENT_STORE_OP_DONT_CARE
                                            : VK_ATTACHMENT_STORE_OP_STORE;
    d.stencilLoadOp = d.loadOp;
    d.stencilStoreOp = d.storeOp;
    d.initialLayout = key.load_op_dont_care ? VK_IMAGE_LAYOUT_UNDEFINED
                                            : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    d.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth_ref = {att_count, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    ++att_count;
  }

  VkSubpassDescription subpass{};
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  if (has_color) {
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color_ref;
  }
  if (has_depth) {
    subpass.pDepthStencilAttachment = &depth_ref;
  }

  VkSubpassDependency dep{};
  dep.srcSubpass = VK_SUBPASS_EXTERNAL;
  dep.dstSubpass = 0;
  dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                     VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  dep.dstStageMask = dep.srcStageMask;
  dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

  VkRenderPassCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  ci.attachmentCount = att_count;
  ci.pAttachments = atts;
  ci.subpassCount = 1;
  ci.pSubpasses = &subpass;
  ci.dependencyCount = 1;
  ci.pDependencies = &dep;

  VkRenderPass rp = VK_NULL_HANDLE;
  if (dispatch_->create_render_pass(device_, &ci, nullptr, &rp) != VK_SUCCESS) {
    return VK_NULL_HANDLE;
  }
  cache_.emplace(key, rp);
  return rp;
}

void VkRenderPassCache::Clear() {
  if (device_ && dispatch_ && dispatch_->destroy_render_pass) {
    for (auto& [_, rp] : cache_) {
      if (rp != VK_NULL_HANDLE) {
        dispatch_->destroy_render_pass(device_, rp, nullptr);
      }
    }
  }
  cache_.clear();
}

VkFramebufferCache::VkFramebufferCache(VkDevice device, const VkDispatch* dispatch)
    : device_(device), dispatch_(dispatch) {}

VkFramebufferCache::~VkFramebufferCache() { Clear(); }

VkFramebuffer VkFramebufferCache::GetOrCreate(VkRenderPass rp, VkImageView color0,
                                              VkImageView depth, uint32_t width, uint32_t height) {
  if (!device_ || !dispatch_ || !dispatch_->create_framebuffer || rp == VK_NULL_HANDLE) {
    return VK_NULL_HANDLE;
  }
  FramebufferKey key{};
  key.render_pass_handle = reinterpret_cast<uint64_t>(rp);
  key.color0_view_handle = reinterpret_cast<uint64_t>(color0);
  key.depth_view_handle = reinterpret_cast<uint64_t>(depth);
  key.width = width;
  key.height = height;

  auto it = cache_.find(key);
  if (it != cache_.end()) {
    return it->second;
  }

  VkImageView views[2]{};
  uint32_t view_count = 0;
  if (color0 != VK_NULL_HANDLE) views[view_count++] = color0;
  if (depth != VK_NULL_HANDLE) views[view_count++] = depth;
  if (view_count == 0) return VK_NULL_HANDLE;

  VkFramebufferCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
  ci.renderPass = rp;
  ci.attachmentCount = view_count;
  ci.pAttachments = views;
  ci.width = std::max(1u, width);
  ci.height = std::max(1u, height);
  ci.layers = 1;

  VkFramebuffer fb = VK_NULL_HANDLE;
  if (dispatch_->create_framebuffer(device_, &ci, nullptr, &fb) != VK_SUCCESS) {
    return VK_NULL_HANDLE;
  }
  cache_.emplace(key, fb);
  return fb;
}

void VkFramebufferCache::Clear() {
  if (device_ && dispatch_ && dispatch_->destroy_framebuffer) {
    for (auto& [_, fb] : cache_) {
      if (fb != VK_NULL_HANDLE) {
        dispatch_->destroy_framebuffer(device_, fb, nullptr);
      }
    }
  }
  cache_.clear();
}

VkPipelinePool::VkPipelinePool(VkDevice device, const VkDispatch* dispatch,
                               VkPipelineCache vk_cache)
    : device_(device), dispatch_(dispatch), vk_cache_(vk_cache) {}

VkPipelinePool::~VkPipelinePool() { Clear(); }

VkPipeline VkPipelinePool::GetOrCreate(const PipelineKey& key,
                                       const GraphicsPipelineCreateParams& params) {
  auto it = pipelines_.find(key.hash);
  if (it != pipelines_.end()) {
    return it->second;
  }
  if (!device_ || !dispatch_ || !dispatch_->create_graphics_pipelines || !params.state ||
      !params.render_pass || !params.layout || !params.vs_module || !params.ps_module) {
    return VK_NULL_HANDLE;
  }
  const D3D9State& s = *params.state;

  VkSpecializationMapEntry spec_entry{0, 0, sizeof(uint32_t)};
  VkSpecializationInfo vs_spec{};
  VkSpecializationInfo ps_spec{};
  vs_spec.mapEntryCount = 1;
  vs_spec.pMapEntries = &spec_entry;
  vs_spec.dataSize = sizeof(uint32_t);
  vs_spec.pData = &params.vs_spec_flags;
  ps_spec.mapEntryCount = 1;
  ps_spec.pMapEntries = &spec_entry;
  ps_spec.dataSize = sizeof(uint32_t);
  ps_spec.pData = &params.ps_spec_flags;

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = params.vs_module;
  stages[0].pName = params.vs_entry;
  stages[0].pSpecializationInfo = params.has_spec_flags ? &vs_spec : nullptr;
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = params.ps_module;
  stages[1].pName = params.ps_entry;
  stages[1].pSpecializationInfo = params.has_spec_flags ? &ps_spec : nullptr;

  std::vector<VkVertexInputBindingDescription> vbindings;
  std::vector<VkVertexInputAttributeDescription> vattrs;
  if (params.vertex_input) {
    FillVkVertexInput(*params.vertex_input, vbindings, vattrs);
  }
  VkPipelineVertexInputStateCreateInfo vi{};
  vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  vi.vertexBindingDescriptionCount = static_cast<uint32_t>(vbindings.size());
  vi.pVertexBindingDescriptions = vbindings.data();
  vi.vertexAttributeDescriptionCount = static_cast<uint32_t>(vattrs.size());
  vi.pVertexAttributeDescriptions = vattrs.data();

  VkPipelineInputAssemblyStateCreateInfo ia{};
  ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  ia.topology = MapD3D9Topology(params.primitive);
  ia.primitiveRestartEnable = VK_FALSE;

  VkPipelineViewportStateCreateInfo vp{};
  vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  vp.viewportCount = 1;
  vp.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rs{};
  rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.lineWidth = 1.0f;
  rs.cullMode = static_cast<VkCullModeFlags>(
      (s.raster.cull_front ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE) |
      (s.raster.cull_back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE));
  rs.frontFace = s.raster.front_ccw ? VK_FRONT_FACE_COUNTER_CLOCKWISE
                                    : VK_FRONT_FACE_CLOCKWISE;

  VkPipelineMultisampleStateCreateInfo ms{};
  ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  ms.rasterizationSamples = MapMsaaSamples(s.color_targets[0].msaa_samples);

  VkPipelineDepthStencilStateCreateInfo ds{};
  ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  ds.depthTestEnable = s.depth_stencil.depth_test ? VK_TRUE : VK_FALSE;
  ds.depthWriteEnable = s.depth_stencil.depth_write ? VK_TRUE : VK_FALSE;
  ds.depthCompareOp = MapD3D9CompareOp(s.depth_stencil.depth_func);
  ds.stencilTestEnable = s.depth_stencil.stencil_test ? VK_TRUE : VK_FALSE;

  VkPipelineColorBlendAttachmentState cb_att{};
  cb_att.blendEnable = s.blend.enable ? VK_TRUE : VK_FALSE;
  cb_att.srcColorBlendFactor = MapD3D9BlendFactor(s.blend.src_color);
  cb_att.dstColorBlendFactor = MapD3D9BlendFactor(s.blend.dst_color);
  cb_att.colorBlendOp = MapD3D9BlendOp(s.blend.color_op);
  cb_att.srcAlphaBlendFactor = MapD3D9BlendFactor(s.blend.src_alpha);
  cb_att.dstAlphaBlendFactor = MapD3D9BlendFactor(s.blend.dst_alpha);
  cb_att.alphaBlendOp = MapD3D9BlendOp(s.blend.alpha_op);
  cb_att.colorWriteMask = static_cast<VkColorComponentFlags>(s.blend.write_mask & 0xFu);

  VkPipelineColorBlendStateCreateInfo cb{};
  cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  cb.attachmentCount = s.color_targets[0].valid() ? 1u : 0u;
  cb.pAttachments = s.color_targets[0].valid() ? &cb_att : nullptr;

  const VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dyn{};
  dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dyn.dynamicStateCount = 2;
  dyn.pDynamicStates = dyn_states;

  VkGraphicsPipelineCreateInfo pci{};
  pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  pci.stageCount = 2;
  pci.pStages = stages;
  pci.pVertexInputState = &vi;
  pci.pInputAssemblyState = &ia;
  pci.pViewportState = &vp;
  pci.pRasterizationState = &rs;
  pci.pMultisampleState = &ms;
  pci.pDepthStencilState = &ds;
  pci.pColorBlendState = &cb;
  pci.pDynamicState = &dyn;
  pci.layout = params.layout;
  pci.renderPass = params.render_pass;
  pci.subpass = 0;

  VkPipeline pipe = VK_NULL_HANDLE;
  if (dispatch_->create_graphics_pipelines(device_, vk_cache_, 1, &pci, nullptr, &pipe) !=
      VK_SUCCESS) {
    return VK_NULL_HANDLE;
  }
  pipelines_.emplace(key.hash, pipe);
  return pipe;
}

void VkPipelinePool::Clear() {
  if (device_ && dispatch_ && dispatch_->destroy_pipeline) {
    for (auto& [_, pipe] : pipelines_) {
      if (pipe != VK_NULL_HANDLE) {
        dispatch_->destroy_pipeline(device_, pipe, nullptr);
      }
    }
  }
  pipelines_.clear();
}

VkUploadRing::VkUploadRing(VkDevice device, VkPhysicalDevice phys_device,
                           const VkDispatch* dispatch, size_t capacity_bytes,
                           VkBufferUsageFlags usage, uint32_t frame_slots)
    : device_(device),
      phys_device_(phys_device),
      dispatch_(dispatch),
      usage_(usage),
      allocator_(capacity_bytes, frame_slots) {}

VkUploadRing::~VkUploadRing() { Destroy(); }

bool VkUploadRing::Init() {
  if (!device_ || !phys_device_ || !dispatch_ || !dispatch_->create_buffer ||
      !dispatch_->get_buffer_memory_requirements || !dispatch_->allocate_memory ||
      !dispatch_->bind_buffer_memory || !dispatch_->map_memory ||
      allocator_.capacity() == 0) {
    return false;
  }
  VkBufferCreateInfo bci{};
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = allocator_.capacity();
  bci.usage = usage_;
  bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (dispatch_->create_buffer(device_, &bci, nullptr, &buffer_) != VK_SUCCESS) {
    return false;
  }
  VkMemoryRequirements req{};
  dispatch_->get_buffer_memory_requirements(device_, buffer_, &req);
  const uint32_t mem_type = FindMemoryType(
      phys_device_, dispatch_, req.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  if (mem_type == UINT32_MAX) {
    Destroy();
    return false;
  }
  VkMemoryAllocateInfo mai{};
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = req.size;
  mai.memoryTypeIndex = mem_type;
  if (dispatch_->allocate_memory(device_, &mai, nullptr, &memory_) != VK_SUCCESS) {
    Destroy();
    return false;
  }
  if (dispatch_->bind_buffer_memory(device_, buffer_, memory_, 0) != VK_SUCCESS) {
    Destroy();
    return false;
  }
  void* ptr = nullptr;
  if (dispatch_->map_memory(device_, memory_, 0, allocator_.capacity(), 0, &ptr) != VK_SUCCESS) {
    Destroy();
    return false;
  }
  mapped_ = static_cast<uint8_t*>(ptr);
  allocator_.BeginFrame(0);
  return true;
}

void VkUploadRing::Destroy() {
  if (device_ && dispatch_) {
    if (mapped_ && dispatch_->unmap_memory) {
      dispatch_->unmap_memory(device_, memory_);
      mapped_ = nullptr;
    }
    if (buffer_ != VK_NULL_HANDLE && dispatch_->destroy_buffer) {
      dispatch_->destroy_buffer(device_, buffer_, nullptr);
      buffer_ = VK_NULL_HANDLE;
    }
    if (memory_ != VK_NULL_HANDLE && dispatch_->free_memory) {
      dispatch_->free_memory(device_, memory_, nullptr);
      memory_ = VK_NULL_HANDLE;
    }
  }
}

void VkUploadRing::BeginFrame(uint32_t frame_index) {
  allocator_.BeginFrame(frame_index);
}

VkUploadRing::Allocation VkUploadRing::Allocate(size_t size, size_t alignment) {
  if (!mapped_) return {};
  const auto slice = allocator_.Allocate(size, alignment);
  if (!slice.valid) return {};
  return Allocation{buffer_, static_cast<VkDeviceSize>(slice.offset), mapped_ + slice.offset};
}

#endif  // D3D9_VK_HAS_VULKAN

}  // namespace mcla::d3d9_vk
