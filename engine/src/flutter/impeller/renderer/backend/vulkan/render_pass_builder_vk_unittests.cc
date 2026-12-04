// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/testing/testing.h"  // IWYU pragma: keep
#include "gtest/gtest.h"
#include "impeller/core/formats.h"
#include "impeller/renderer/backend/vulkan/pipeline_library_vk.h"
#include "impeller/renderer/backend/vulkan/render_pass_builder_vk.h"
#include "impeller/renderer/backend/vulkan/test/mock_vulkan.h"
#include "vulkan/vulkan_enums.hpp"

namespace impeller {
namespace testing {

TEST(RenderPassBuilder, ReusesOnlyIdenticalLiveDescriptionsInTheSameLibrary) {
  auto context = MockVulkanContextBuilder().Build();
  auto& library = PipelineLibraryVK::Cast(*context->GetPipelineLibrary());
  auto make = [](LoadAction load, vk::ImageLayout layout, size_t index) {
    RenderPassBuilderVK builder;
    builder.SetColorAttachment(index, PixelFormat::kR8G8B8A8UNormInt,
                               SampleCount::kCount1, load, StoreAction::kStore,
                               layout);
    return builder;
  };
  auto layout = vk::ImageLayout::eShaderReadOnlyOptimal;
  auto get = [&](LoadAction load, vk::ImageLayout initial_layout) {
    return library.GetOrCreateRenderPass(make(load, initial_layout, 0), "test");
  };
  auto pass = get(LoadAction::kLoad, layout);
  ASSERT_TRUE(pass);
  EXPECT_EQ(pass, get(LoadAction::kLoad, layout));
  EXPECT_NE(pass, get(LoadAction::kLoad, vk::ImageLayout::eGeneral));
  EXPECT_NE(pass, get(LoadAction::kClear, layout));
  EXPECT_FALSE(make(LoadAction::kLoad, layout, 0) ==
               make(LoadAction::kLoad, layout, 1));
  auto another = MockVulkanContextBuilder().Build();
  auto& second = PipelineLibraryVK::Cast(*another->GetPipelineLibrary());
  EXPECT_NE(pass, second.GetOrCreateRenderPass(make(LoadAction::kLoad, layout, 0),
                                               "test"));
  std::weak_ptr<SharedObjectVKT<vk::RenderPass>> weak = pass;
  pass.reset();
  EXPECT_TRUE(weak.expired());
}

TEST(RenderPassBuilder, RecycledPassStillRequiresExactDescription) {
  auto context = MockVulkanContextBuilder().Build();
  auto& library = PipelineLibraryVK::Cast(*context->GetPipelineLibrary());
  auto get = [&](LoadAction load, vk::ImageLayout layout,
                 SharedHandleVK<vk::RenderPass> recycled,
                 bool allow_sharing) {
    RenderPassBuilderVK builder;
    builder.SetColorAttachment(0, PixelFormat::kR8G8B8A8UNormInt,
                               SampleCount::kCount1, load, StoreAction::kStore,
                               layout);
    return library.GetOrCreateRenderPass(std::move(builder), "test", recycled,
                                        allow_sharing);
  };
  const auto shader_read = vk::ImageLayout::eShaderReadOnlyOptimal;
  const auto general = vk::ImageLayout::eGeneral;
  for (bool allow_sharing : {false, true}) {
    auto clear = get(LoadAction::kClear, shader_read, nullptr, allow_sharing);
    ASSERT_TRUE(clear);
    // The initial layout is undefined for a clear; it does not affect
    // equality. Debug naming should still allow this same-texture hit.
    EXPECT_EQ(clear, get(LoadAction::kClear, general, clear, allow_sharing));
    auto overwrite = get(LoadAction::kDontCare, general, clear, allow_sharing);
    ASSERT_TRUE(overwrite);
    EXPECT_NE(clear, overwrite);
    auto next_clear =
        get(LoadAction::kClear, shader_read, overwrite, allow_sharing);
    ASSERT_TRUE(next_clear);
    EXPECT_NE(next_clear, overwrite);
    auto load = get(LoadAction::kLoad, shader_read, next_clear, allow_sharing);
    ASSERT_TRUE(load);
    EXPECT_NE(next_clear, load);
    EXPECT_EQ(load, get(LoadAction::kLoad, shader_read, load, allow_sharing));
    EXPECT_NE(load, get(LoadAction::kLoad, general, load, allow_sharing));
  }
}

TEST(RenderPassBuilder, CreatesRenderPassWithNoDepthStencil) {
  RenderPassBuilderVK builder = RenderPassBuilderVK();
  auto const context = MockVulkanContextBuilder().Build();

  // Create a single color attachment with a transient depth stencil.
  builder.SetColorAttachment(0, PixelFormat::kR8G8B8A8UNormInt,
                             SampleCount::kCount1, LoadAction::kClear,
                             StoreAction::kStore);

  auto render_pass = builder.Build(context->GetDevice());

  EXPECT_TRUE(!!render_pass);
  EXPECT_FALSE(builder.GetDepthStencil().has_value());
}

TEST(RenderPassBuilder, RenderPassWithLoadOpUsesCurrentLayout) {
  RenderPassBuilderVK builder = RenderPassBuilderVK();
  auto const context = MockVulkanContextBuilder().Build();

  builder.SetColorAttachment(0, PixelFormat::kR8G8B8A8UNormInt,
                             SampleCount::kCount1, LoadAction::kLoad,
                             StoreAction::kStore,
                             vk::ImageLayout::eColorAttachmentOptimal);

  auto render_pass = builder.Build(context->GetDevice());

  EXPECT_TRUE(!!render_pass);

  std::optional<vk::AttachmentDescription> maybe_color = builder.GetColor0();
  ASSERT_TRUE(maybe_color.has_value());
  if (!maybe_color.has_value()) {
    return;
  }
  vk::AttachmentDescription color = maybe_color.value();

  EXPECT_EQ(color.initialLayout, vk::ImageLayout::eColorAttachmentOptimal);
  EXPECT_EQ(color.finalLayout, vk::ImageLayout::eShaderReadOnlyOptimal);
  EXPECT_EQ(color.loadOp, vk::AttachmentLoadOp::eLoad);
  EXPECT_EQ(color.storeOp, vk::AttachmentStoreOp::eStore);
}

TEST(RenderPassBuilder, CreatesRenderPassWithCombinedDepthStencil) {
  RenderPassBuilderVK builder = RenderPassBuilderVK();
  auto const context = MockVulkanContextBuilder().Build();

  // Create a single color attachment with a transient depth stencil.
  builder.SetColorAttachment(0, PixelFormat::kR8G8B8A8UNormInt,
                             SampleCount::kCount1, LoadAction::kClear,
                             StoreAction::kStore, vk::ImageLayout::eGeneral);
  builder.SetDepthStencilAttachment(PixelFormat::kD24UnormS8Uint,
                                    SampleCount::kCount1, LoadAction::kDontCare,
                                    StoreAction::kDontCare);

  auto render_pass = builder.Build(context->GetDevice());

  EXPECT_TRUE(!!render_pass);

  std::optional<vk::AttachmentDescription> maybe_color = builder.GetColor0();
  ASSERT_TRUE(maybe_color.has_value());
  if (!maybe_color.has_value()) {
    return;
  }
  vk::AttachmentDescription color = maybe_color.value();

  EXPECT_EQ(color.initialLayout, vk::ImageLayout::eUndefined);
  EXPECT_EQ(color.finalLayout, vk::ImageLayout::eShaderReadOnlyOptimal);
  EXPECT_EQ(color.loadOp, vk::AttachmentLoadOp::eClear);
  EXPECT_EQ(color.storeOp, vk::AttachmentStoreOp::eStore);

  std::optional<vk::AttachmentDescription> maybe_depth_stencil =
      builder.GetDepthStencil();
  ASSERT_TRUE(maybe_depth_stencil.has_value());
  if (!maybe_depth_stencil.has_value()) {
    return;
  }
  vk::AttachmentDescription depth_stencil = maybe_depth_stencil.value();

  EXPECT_EQ(depth_stencil.initialLayout, vk::ImageLayout::eUndefined);
  EXPECT_EQ(depth_stencil.finalLayout,
            vk::ImageLayout::eDepthStencilAttachmentOptimal);
  EXPECT_EQ(depth_stencil.loadOp, vk::AttachmentLoadOp::eDontCare);
  EXPECT_EQ(depth_stencil.storeOp, vk::AttachmentStoreOp::eDontCare);
  EXPECT_EQ(depth_stencil.stencilLoadOp, vk::AttachmentLoadOp::eDontCare);
  EXPECT_EQ(depth_stencil.stencilStoreOp, vk::AttachmentStoreOp::eDontCare);
}

TEST(RenderPassBuilder, CreatesRenderPassWithOnlyStencil) {
  RenderPassBuilderVK builder = RenderPassBuilderVK();
  auto const context = MockVulkanContextBuilder().Build();

  // Create a single color attachment with a transient depth stencil.
  builder.SetColorAttachment(0, PixelFormat::kR8G8B8A8UNormInt,
                             SampleCount::kCount1, LoadAction::kClear,
                             StoreAction::kStore);
  builder.SetStencilAttachment(PixelFormat::kS8UInt, SampleCount::kCount1,
                               LoadAction::kDontCare, StoreAction::kDontCare);

  auto render_pass = builder.Build(context->GetDevice());

  EXPECT_TRUE(!!render_pass);

  std::optional<vk::AttachmentDescription> maybe_depth_stencil =
      builder.GetDepthStencil();
  ASSERT_TRUE(maybe_depth_stencil.has_value());
  if (!maybe_depth_stencil.has_value()) {
    return;
  }
  vk::AttachmentDescription depth_stencil = maybe_depth_stencil.value();

  EXPECT_EQ(depth_stencil.initialLayout, vk::ImageLayout::eUndefined);
  EXPECT_EQ(depth_stencil.finalLayout,
            vk::ImageLayout::eDepthStencilAttachmentOptimal);
  EXPECT_EQ(depth_stencil.loadOp, vk::AttachmentLoadOp::eDontCare);
  EXPECT_EQ(depth_stencil.storeOp, vk::AttachmentStoreOp::eDontCare);
  EXPECT_EQ(depth_stencil.stencilLoadOp, vk::AttachmentLoadOp::eDontCare);
  EXPECT_EQ(depth_stencil.stencilStoreOp, vk::AttachmentStoreOp::eDontCare);
}

TEST(RenderPassBuilder, CreatesMSAAResolveWithCorrectStore) {
  RenderPassBuilderVK builder = RenderPassBuilderVK();
  auto const context = MockVulkanContextBuilder().Build();

  // Create an MSAA color attachment.
  builder.SetColorAttachment(0, PixelFormat::kR8G8B8A8UNormInt,
                             SampleCount::kCount4, LoadAction::kClear,
                             StoreAction::kMultisampleResolve);

  auto render_pass = builder.Build(context->GetDevice());

  EXPECT_TRUE(!!render_pass);

  auto maybe_color = builder.GetColor0();
  ASSERT_TRUE(maybe_color.has_value());
  if (!maybe_color.has_value()) {
    return;
  }
  vk::AttachmentDescription color = maybe_color.value();

  // MSAA Texture.
  EXPECT_EQ(color.initialLayout, vk::ImageLayout::eUndefined);
  EXPECT_EQ(color.finalLayout, vk::ImageLayout::eGeneral);
  EXPECT_EQ(color.loadOp, vk::AttachmentLoadOp::eClear);
  EXPECT_EQ(color.storeOp, vk::AttachmentStoreOp::eDontCare);

  auto maybe_resolve = builder.GetColor0Resolve();
  ASSERT_TRUE(maybe_resolve.has_value());
  if (!maybe_resolve.has_value()) {
    return;
  }
  vk::AttachmentDescription resolve = maybe_resolve.value();

  // MSAA Resolve Texture.
  EXPECT_EQ(resolve.initialLayout, vk::ImageLayout::eUndefined);
  EXPECT_EQ(resolve.finalLayout, vk::ImageLayout::eShaderReadOnlyOptimal);
  EXPECT_EQ(resolve.loadOp, vk::AttachmentLoadOp::eClear);
  EXPECT_EQ(resolve.storeOp, vk::AttachmentStoreOp::eStore);
}

}  // namespace testing
}  // namespace impeller
