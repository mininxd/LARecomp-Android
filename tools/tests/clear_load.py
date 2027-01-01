#!/usr/bin/env python3
"""Compile actual SDK clear coverage and transfer entry with Vulkan recording mocks."""

import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


def block(text, signature):
    start = text.index(signature)
    end = text.index('{', start) + 1
    depth = 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]


HARNESS = r'''
#include <rex/graphics/vulkan/clear_load.h>
#include <vulkan/vulkan.h>
#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#define REX_PLATFORM_ANDROID 1
#define REXCVAR_GET(name) false
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
namespace ui::vulkan {
struct VulkanDevice {
  struct Properties { bool dynamicRendering = false; } props;
  const Properties& properties() const { return props; }
};
}
struct VulkanRenderTargetCache {
  struct Framebuffer { VkFramebuffer framebuffer{}; VkExtent2D host_extent{128,96}; };
};
struct Deferred {
  bool recording = true; unsigned begins = 0; VkRect2D area{};
  VkAttachmentLoadOp color{}, depth{}, stencil{}; VkRenderPass legacy{};
  bool IsWritingCommandStream() const { return recording; }
  size_t CommandStreamSizeElements() const { return 19; }
  void CmdVkBeginRendering(const VkRenderingInfo* info) {
    ++begins; area = info->renderArea;
    if (info->pDepthAttachment) {
      depth = info->pDepthAttachment->loadOp; stencil = info->pStencilAttachment->loadOp;
      CHECK(info->pDepthAttachment->storeOp == VK_ATTACHMENT_STORE_OP_STORE);
      CHECK(info->pStencilAttachment->storeOp == VK_ATTACHMENT_STORE_OP_STORE);
      CHECK(info->colorAttachmentCount == 0);
    } else {
      CHECK(info->colorAttachmentCount == 1); color = info->pColorAttachments->loadOp;
      CHECK(info->pColorAttachments->storeOp == VK_ATTACHMENT_STORE_OP_STORE);
    }
  }
  void CmdVkBeginRenderPass(const VkRenderPassBeginInfo* info, VkSubpassContents) {
    ++begins; area = info->renderArea; legacy = info->renderPass;
    CHECK(info->clearValueCount == 0);
  }
};
std::atomic<uint64_t> g_render_pass_count{0};
class VulkanCommandProcessor {
 public:
  ui::vulkan::VulkanDevice device; Deferred deferred_command_buffer_;
  bool in_render_pass_ = false, current_render_pass_discard_load_ = false;
  VkRenderPass current_render_pass_{};
  const VulkanRenderTargetCache::Framebuffer* current_framebuffer_{};
  VkExtent2D current_render_pass_host_extent_{};
  int32_t current_render_pass_dirty_min_x_ = 0, current_render_pass_dirty_min_y_ = 0;
  int32_t current_render_pass_dirty_max_x_ = 0, current_render_pass_dirty_max_y_ = 0;
  bool current_render_pass_has_dirty_work_ = false;
  bool current_render_pass_has_full_area_override_ = false;
  size_t current_render_pass_begin_offset_ = SIZE_MAX;
  const ui::vulkan::VulkanDevice* GetVulkanDevice() const { return &device; }
  void SubmitBarriers(bool) {}
  void EndRenderPass() {
    in_render_pass_ = false; current_render_pass_ = VK_NULL_HANDLE; current_framebuffer_ = nullptr;
  }
  void SubmitBarriersAndEnterRenderTargetCacheRenderPass(
      VkRenderPass, const VulkanRenderTargetCache::Framebuffer*, VkImageView, bool,
      bool = false, const VkRect2D* = nullptr);
};
// SDK_FUNCTION
using rex::graphics::vulkan::CanDiscardResolveClearLoad;
bool SameArea(VkRect2D a, VkRect2D b) {
  return a.offset.x == b.offset.x && a.offset.y == b.offset.y &&
         a.extent.width == b.extent.width && a.extent.height == b.extent.height;
}
int main() {
  unsigned coverage = 0, preservation = 0, begins = 0;
  for (uint32_t fw : {1u,31u,32u,33u,65u,96u,128u,1024u})
    for (uint32_t fh : {1u,31u,32u,33u,65u,96u,1024u})
      for (int32_t x : {-1,0,1,31,32,64,96,INT32_MAX})
        for (int32_t y : {-1,0,1,31,32,64,INT32_MAX})
          for (uint32_t w : {0u,1u,31u,32u,33u,64u,65u,96u,UINT32_MAX})
            for (uint32_t h : {0u,1u,31u,32u,33u,64u,65u,96u,UINT32_MAX}) {
              int64_t r = int64_t(x)+w, b = int64_t(y)+h;
              bool expected = x>=0 && y>=0 && w && h && r<=fw && b<=fh;
              if (expected) expected = x/32*32==x && y/32*32==y &&
                  (r==fw || r/32*32==r) && (b==fh || b/32*32==b);
              CHECK(CanDiscardResolveClearLoad(x,y,w,h,fw,fh)==expected); ++coverage;
            }
  CHECK(!CanDiscardResolveClearLoad(0,0,32,32,0,96));
  CHECK(!CanDiscardResolveClearLoad(0,0,32,32,96,0));
  // LOAD+clear and discard+clear retain the same outside pixels, every color,
  // depth and stencil component/sample, including framebuffer-edge tiles.
  for (auto a : {VkRect2D{{0,0},{32,32}}, VkRect2D{{32,32},{32,32}},
                 VkRect2D{{64,32},{1,33}}, VkRect2D{{0,0},{65,65}}}) {
    CHECK(CanDiscardResolveClearLoad(a.offset.x,a.offset.y,a.extent.width,a.extent.height,65,65));
    for (unsigned samples : {1u,2u,4u}) for (unsigned component=0; component<6; ++component) {
      std::vector<int> expected(65*65*samples), actual(expected.size());
      for (size_t i=0; i<expected.size(); ++i) expected[i]=actual[i]=int(i+component*191);
      for (uint32_t y=a.offset.y; y<uint32_t(a.offset.y)+a.extent.height; ++y)
        for (uint32_t x=a.offset.x; x<uint32_t(a.offset.x)+a.extent.width; ++x)
          for (unsigned sample=0; sample<samples; ++sample) {
            auto i=(y*65+x)*samples+sample; actual[i]=-999;
            actual[i]=expected[i]=17+component;
          }
      CHECK(actual==expected); ++preservation;
    }
  }
  for (bool dynamic : {false,true}) for (bool depth : {false,true})
    for (bool recording : {false,true}) {
      VulkanCommandProcessor p; p.device.props.dynamicRendering=dynamic;
      p.deferred_command_buffer_.recording=recording;
      VulkanRenderTargetCache::Framebuffer fb;
      auto load=reinterpret_cast<VkRenderPass>(uintptr_t(1));
      auto discard=reinterpret_cast<VkRenderPass>(uintptr_t(2));
      auto view=reinterpret_cast<VkImageView>(uintptr_t(3));
      auto begin=[&](bool drop,const VkRect2D* area=nullptr) {
        p.SubmitBarriersAndEnterRenderTargetCacheRenderPass(drop?discard:load,&fb,view,depth,drop,area);
      };
      begin(false); begin(false); CHECK(p.deferred_command_buffer_.begins==1);
      begin(true); CHECK(p.deferred_command_buffer_.begins==2);
      // Full transfers plus complementary clear must share one discard pass.
      begin(true); CHECK(p.deferred_command_buffer_.begins==2);
      VkRect2D area{{32,32},{64,32}};
      begin(true,&area); CHECK(p.deferred_command_buffer_.begins==3);
      CHECK(SameArea(p.deferred_command_buffer_.area,area));
      CHECK(p.current_render_pass_has_full_area_override_);
      CHECK(p.current_render_pass_begin_offset_==(recording?19u:SIZE_MAX));
      if (dynamic && depth) CHECK(p.deferred_command_buffer_.depth==VK_ATTACHMENT_LOAD_OP_DONT_CARE &&
                                  p.deferred_command_buffer_.stencil==VK_ATTACHMENT_LOAD_OP_DONT_CARE);
      if (dynamic && !depth) CHECK(p.deferred_command_buffer_.color==VK_ATTACHMENT_LOAD_OP_DONT_CARE);
      if (!dynamic) CHECK(p.deferred_command_buffer_.legacy==discard);
      p.EndRenderPass(); // Actual clear-only caller closes the bounded pass.
      begin(false); CHECK(p.deferred_command_buffer_.begins==4);
      CHECK(!p.current_render_pass_has_full_area_override_ && !p.current_render_pass_discard_load_);
      CHECK(SameArea(p.deferred_command_buffer_.area,VkRect2D{{0,0},fb.host_extent}));
      if (dynamic && depth) CHECK(p.deferred_command_buffer_.depth==VK_ATTACHMENT_LOAD_OP_LOAD &&
                                 p.deferred_command_buffer_.stencil==VK_ATTACHMENT_LOAD_OP_LOAD);
      if (dynamic && !depth) CHECK(p.deferred_command_buffer_.color==VK_ATTACHMENT_LOAD_OP_LOAD);
      ++begins;
    }
  std::printf("PASS resolve clear loads: %u coverage, %u component/sample preservation, %u Vulkan begin cases\n",
              coverage,preservation,begins);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sdk', type=Path)
    sdk = parser.parse_args().sdk.resolve()
    cp = (sdk / 'src/graphics/vulkan/command_processor.cpp').read_text()
    rt = (sdk / 'src/graphics/vulkan/render_target_cache.cpp').read_text()
    signature = 'void VulkanCommandProcessor::SubmitBarriersAndEnterRenderTargetCacheRenderPass('
    start = cp.index(signature, cp.index(signature) + 1)
    function = block(cp[start:], signature)
    ordinary = cp[cp.index(signature):start]
    assert '!current_render_pass_discard_load_' in ordinary
    assert 'current_render_pass_discard_load_ = false;' in ordinary
    assert 'current_transfers.empty() && resolve_clear_needed && !clear_only_full_rt' in rt
    assert 'if (full_rt_dont_care || isolated_clear_dont_care)' in rt
    clear_start = rt.index('    // Perform the clear.', rt.index('void VulkanRenderTargetCache::PerformTransfersAndResolveClears('))
    clear = rt[clear_start:rt.index('\nVkPipeline VulkanRenderTargetCache::GetDumpPipeline', clear_start)]
    assert 'isolated_clear_dont_care ? &resolve_clear_rect.rect : nullptr' in clear
    assert 'VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT' in clear
    assert clear.index('CmdVkClearAttachments') < clear.index('if (isolated_clear_dont_care)') < clear.index('command_processor_.EndRenderPass();')
    assert 'key.load_op_dont_care ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD' in rt
    assert 'attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;' in rt
    assert 'attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;' in rt
    with tempfile.TemporaryDirectory(prefix='mcla-clear-load-test-') as temp:
        temp = Path(temp)
        source = temp / 'test.cpp'
        source.write_text(HARNESS.replace('// SDK_FUNCTION', function))
        command = [*shlex.split(os.environ.get('CXX', 'c++')), '-std=c++17', '-O2',
                   *shlex.split(os.environ.get('CXXFLAGS', '')), '-I', str(sdk / 'include'),
                   str(source), '-o', str(temp / 'test')]
        subprocess.run(command, check=True)
        subprocess.run([str(temp / 'test')], check=True)


if __name__ == '__main__':
    main()
