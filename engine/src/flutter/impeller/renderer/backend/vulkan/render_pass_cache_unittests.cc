// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/testing/testing.h"
#include "gtest/gtest.h"
#include "impeller/core/formats.h"
#include "impeller/playground/playground_test.h"
#include "impeller/renderer/backend/vulkan/capabilities_vk.h"
#include "impeller/renderer/backend/vulkan/command_buffer_vk.h"
#include "impeller/renderer/backend/vulkan/texture_vk.h"
#include "impeller/renderer/render_pass.h"
#include "impeller/renderer/render_target.h"

namespace impeller {
namespace testing {

using RendererTest = PlaygroundTest;

TEST_P(RendererTest, SharesDescriptionsAcrossImagesUnlessNamingNativePasses) {
  if (GetBackend() != PlaygroundBackend::kVulkan) {
    GTEST_SKIP() << "Test only applies to Vulkan";
  }
  RenderTargetAllocator allocator(GetContext()->GetResourceAllocator());
  auto first = allocator.CreateOffscreen(*GetContext(), {64, 64}, 1);
  auto second = allocator.CreateOffscreen(*GetContext(), {96, 96}, 1);
  auto buffer = GetContext()->CreateCommandBuffer();
  auto a = buffer->CreateRenderPass(first);
  ASSERT_TRUE(a);
  a->SetLabel("first target");
  ASSERT_TRUE(a->EncodeCommands());
  auto b = buffer->CreateRenderPass(second);
  ASSERT_TRUE(b);
  b->SetLabel("second target");
  ASSERT_TRUE(b->EncodeCommands());
  auto first_data = TextureVK::Cast(*first.GetRenderTargetTexture())
                        .GetCachedFrameData(SampleCount::kCount1);
  auto second_data = TextureVK::Cast(*second.GetRenderTargetTexture())
                         .GetCachedFrameData(SampleCount::kCount1);
  ASSERT_TRUE(first_data.render_pass);
  ASSERT_TRUE(second_data.render_pass);
  EXPECT_NE(first_data.framebuffer, second_data.framebuffer);
  bool separate_names = false;
#ifdef IMPELLER_DEBUG
  const auto& caps = CapabilitiesVK::Cast(*GetContext()->GetCapabilities());
  separate_names = caps.AreValidationsEnabled();
#endif
  EXPECT_EQ(first_data.render_pass != second_data.render_pass, separate_names);
  EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer}).ok());
}

TEST_P(RendererTest, ChangesRenderPassForNewActionsOnSameTexture) {
  if (GetBackend() != PlaygroundBackend::kVulkan) {
    GTEST_SKIP() << "Test only applies to Vulkan";
  }
  RenderTargetAllocator allocator(GetContext()->GetResourceAllocator());
  auto target = allocator.CreateOffscreen(
      *GetContext(), {64, 64}, 1, "test",
      RenderTarget::kDefaultColorAttachmentConfig, std::nullopt);
  ASSERT_TRUE(target.IsValid());
  TextureVK& texture = TextureVK::Cast(*target.GetRenderTargetTexture());
  auto buffer = GetContext()->CreateCommandBuffer();
  ASSERT_TRUE(buffer);
  auto record = [&](LoadAction action) {
    auto attachment = target.GetColorAttachment(0);
    attachment.load_action = action;
    target.SetColorAttachment(attachment, 0);
    auto pass = buffer->CreateRenderPass(target);
    EXPECT_TRUE(pass);
    if (pass) {
      EXPECT_TRUE(pass->EncodeCommands());
    }
    return texture.GetCachedFrameData(SampleCount::kCount1);
  };
  auto clear = record(LoadAction::kClear);
  ASSERT_TRUE(clear.render_pass);
  ASSERT_TRUE(clear.framebuffer);
  auto clear_hit = record(LoadAction::kClear);
  EXPECT_EQ(clear.render_pass, clear_hit.render_pass);
  EXPECT_EQ(clear.framebuffer, clear_hit.framebuffer);
  auto overwrite = record(LoadAction::kDontCare);
  EXPECT_NE(clear.render_pass, overwrite.render_pass);
  EXPECT_EQ(clear.framebuffer, overwrite.framebuffer);
  auto cleared_again = record(LoadAction::kClear);
  EXPECT_NE(overwrite.render_pass, cleared_again.render_pass);
  EXPECT_EQ(clear.framebuffer, cleared_again.framebuffer);
  auto load = record(LoadAction::kLoad);
  EXPECT_NE(cleared_again.render_pass, load.render_pass);
  EXPECT_EQ(clear.framebuffer, load.framebuffer);
  EXPECT_EQ(load.render_pass, record(LoadAction::kLoad).render_pass);

  // An actual barrier changes the layout before another LOAD. A cached
  // render pass describing SHADER_READ_ONLY can no longer be used.
  BarrierVK barrier;
  barrier.cmd_buffer = CommandBufferVK::Cast(*buffer).GetCommandBuffer();
  barrier.new_layout = vk::ImageLayout::eGeneral;
  barrier.src_stage = vk::PipelineStageFlagBits::eAllCommands;
  barrier.src_access = vk::AccessFlagBits::eMemoryWrite;
  barrier.dst_stage = vk::PipelineStageFlagBits::eColorAttachmentOutput;
  barrier.dst_access = vk::AccessFlagBits::eColorAttachmentRead |
                       vk::AccessFlagBits::eColorAttachmentWrite;
  EXPECT_TRUE(texture.SetLayout(barrier));
  auto load_general = record(LoadAction::kLoad);
  EXPECT_NE(load.render_pass, load_general.render_pass);
  EXPECT_EQ(clear.framebuffer, load_general.framebuffer);
  EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer}).ok());
}

TEST_P(RendererTest, CachesRenderPassAndFramebuffer) {
  if (GetBackend() != PlaygroundBackend::kVulkan) {
    GTEST_SKIP() << "Test only applies to Vulkan";
  }

  auto allocator = std::make_shared<RenderTargetAllocator>(
      GetContext()->GetResourceAllocator());

  RenderTarget render_target =
      allocator->CreateOffscreenMSAA(*GetContext(), {100, 100}, 1);
  std::shared_ptr<Texture> resolve_texture =
      render_target.GetColorAttachment(0).resolve_texture;
  TextureVK& texture_vk = TextureVK::Cast(*resolve_texture);

  EXPECT_EQ(texture_vk.GetCachedFrameData(SampleCount::kCount4).framebuffer,
            nullptr);
  EXPECT_EQ(texture_vk.GetCachedFrameData(SampleCount::kCount4).render_pass,
            nullptr);

  auto buffer = GetContext()->CreateCommandBuffer();
  auto render_pass = buffer->CreateRenderPass(render_target);

  EXPECT_NE(texture_vk.GetCachedFrameData(SampleCount::kCount4).framebuffer,
            nullptr);
  EXPECT_NE(texture_vk.GetCachedFrameData(SampleCount::kCount4).render_pass,
            nullptr);

  render_pass->EncodeCommands();
  EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer}).ok());

  // Can be reused without error.
  auto buffer_2 = GetContext()->CreateCommandBuffer();
  auto render_pass_2 = buffer_2->CreateRenderPass(render_target);

  EXPECT_TRUE(render_pass_2->EncodeCommands());
  EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer_2}).ok());
}

TEST_P(RendererTest, CachedFramebufferRequiresCurrentAttachmentViews) {
  if (GetBackend() != PlaygroundBackend::kVulkan) {
    GTEST_SKIP() << "Vulkan-specific cache.";
  }
  RenderTargetAllocator allocator(GetContext()->GetResourceAllocator());
  auto target = allocator.CreateOffscreenMSAA(*GetContext(), {51, 37}, 1);
  auto other = allocator.CreateOffscreenMSAA(*GetContext(), {51, 37}, 1);
  ASSERT_TRUE(target.IsValid() && other.IsValid());
  auto color = target.GetColorAttachment(0);
  auto& resolve = TextureVK::Cast(*color.resolve_texture);
  auto record = [&]() {
    auto buffer = GetContext()->CreateCommandBuffer();
    auto pass = buffer->CreateRenderPass(target);
    EXPECT_TRUE(pass && pass->EncodeCommands());
    EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer}).ok());
    return resolve.GetCachedFrameData(SampleCount::kCount4).framebuffer;
  };
  auto first = record();
  ASSERT_TRUE(first);
  EXPECT_EQ(first, record());
  // Acquisition can wrap the same native texture source more than once.
  auto source = TextureVK::Cast(*color.texture).GetTextureSource();
  color.texture = std::make_shared<TextureVK>(
      GetContext(), std::const_pointer_cast<TextureSourceVK>(source));
  target.SetColorAttachment(color, 0);
  EXPECT_EQ(first, record());
  color.texture = other.GetColorAttachment(0).texture;
  target.SetColorAttachment(color, 0);
  auto changed_color = record();
  ASSERT_TRUE(changed_color);
  EXPECT_NE(first, changed_color);
  target.SetDepthAttachment(other.GetDepthAttachment());
  target.SetStencilAttachment(other.GetStencilAttachment());
  auto changed_depth = record();
  ASSERT_TRUE(changed_depth);
  EXPECT_NE(changed_color, changed_depth);
  EXPECT_EQ(changed_depth, record());
}

TEST_P(RendererTest, CachesRenderPassAndFramebufferNonMSAA) {
  if (GetBackend() != PlaygroundBackend::kVulkan) {
    GTEST_SKIP() << "Test only applies to Vulkan";
  }

  auto allocator = std::make_shared<RenderTargetAllocator>(
      GetContext()->GetResourceAllocator());

  RenderTarget render_target =
      allocator->CreateOffscreen(*GetContext(), {100, 100}, 1);
  std::shared_ptr<Texture> color_texture =
      render_target.GetColorAttachment(0).texture;
  TextureVK& texture_vk = TextureVK::Cast(*color_texture);

  EXPECT_EQ(texture_vk.GetCachedFrameData(SampleCount::kCount1).framebuffer,
            nullptr);
  EXPECT_EQ(texture_vk.GetCachedFrameData(SampleCount::kCount1).render_pass,
            nullptr);

  auto buffer = GetContext()->CreateCommandBuffer();
  auto render_pass = buffer->CreateRenderPass(render_target);

  EXPECT_NE(texture_vk.GetCachedFrameData(SampleCount::kCount1).framebuffer,
            nullptr);
  EXPECT_NE(texture_vk.GetCachedFrameData(SampleCount::kCount1).render_pass,
            nullptr);

  render_pass->EncodeCommands();
  EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer}).ok());

  // Can be reused without error.
  auto buffer_2 = GetContext()->CreateCommandBuffer();
  auto render_pass_2 = buffer_2->CreateRenderPass(render_target);

  EXPECT_TRUE(render_pass_2->EncodeCommands());
  EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer_2}).ok());
}

TEST_P(RendererTest, CachesRenderPassAndFramebufferMixed) {
  if (GetBackend() != PlaygroundBackend::kVulkan) {
    GTEST_SKIP() << "Test only applies to Vulkan";
  }

  auto allocator = std::make_shared<RenderTargetAllocator>(
      GetContext()->GetResourceAllocator());

  RenderTarget render_target =
      allocator->CreateOffscreenMSAA(*GetContext(), {100, 100}, 1);
  std::shared_ptr<Texture> resolve_texture =
      render_target.GetColorAttachment(0).resolve_texture;
  TextureVK& texture_vk = TextureVK::Cast(*resolve_texture);

  EXPECT_EQ(texture_vk.GetCachedFrameData(SampleCount::kCount4).framebuffer,
            nullptr);
  EXPECT_EQ(texture_vk.GetCachedFrameData(SampleCount::kCount4).render_pass,
            nullptr);

  auto buffer = GetContext()->CreateCommandBuffer();
  auto render_pass = buffer->CreateRenderPass(render_target);

  EXPECT_NE(texture_vk.GetCachedFrameData(SampleCount::kCount4).framebuffer,
            nullptr);
  EXPECT_NE(texture_vk.GetCachedFrameData(SampleCount::kCount4).render_pass,
            nullptr);

  render_pass->EncodeCommands();
  EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer}).ok());

  // Can be reused without error.
  auto buffer_2 = GetContext()->CreateCommandBuffer();
  auto render_pass_2 = buffer_2->CreateRenderPass(render_target);

  EXPECT_TRUE(render_pass_2->EncodeCommands());
  EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer_2}).ok());

  // Now switch to single sample count and demonstrate no validation errors.
  {
    RenderTarget other_target;
    ColorAttachment color0;
    color0.load_action = LoadAction::kLoad;
    color0.store_action = StoreAction::kStore;
    color0.texture = resolve_texture;
    other_target.SetColorAttachment(color0, 0);
    other_target.SetDepthAttachment(std::nullopt);
    other_target.SetStencilAttachment(std::nullopt);

    EXPECT_EQ(texture_vk.GetCachedFrameData(SampleCount::kCount1).framebuffer,
              nullptr);
    EXPECT_EQ(texture_vk.GetCachedFrameData(SampleCount::kCount1).render_pass,
              nullptr);

    auto buffer_3 = GetContext()->CreateCommandBuffer();
    auto render_pass_3 = buffer_3->CreateRenderPass(other_target);

    EXPECT_NE(texture_vk.GetCachedFrameData(SampleCount::kCount1).framebuffer,
              nullptr);
    EXPECT_NE(texture_vk.GetCachedFrameData(SampleCount::kCount1).render_pass,
              nullptr);

    EXPECT_TRUE(render_pass_3->EncodeCommands());
    EXPECT_TRUE(GetContext()->GetCommandQueue()->Submit({buffer_3}).ok());
  }
}

}  // namespace testing
}  // namespace impeller
