// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "flutter/testing/testing.h"
#include "impeller/base/validation.h"
#include "impeller/core/allocator.h"
#include "impeller/core/formats.h"
#include "impeller/core/texture_descriptor.h"
#include "impeller/entity/entity_playground.h"
#include "impeller/entity/render_target_cache.h"
#include "impeller/playground/playground_test.h"
#include "impeller/renderer/testing/mocks.h"

namespace impeller {
namespace testing {

using RenderTargetCacheTest = EntityPlayground;
INSTANTIATE_PLAYGROUND_SUITE(RenderTargetCacheTest);

class TestAllocator : public Allocator {
 public:
  TestAllocator() = default;

  ~TestAllocator() = default;

  ISize GetMaxTextureSizeSupported() const override {
    return ISize(1024, 1024);
  };

  std::shared_ptr<DeviceBuffer> OnCreateBuffer(
      const DeviceBufferDescriptor& desc) override {
    if (should_fail) {
      return nullptr;
    }
    return std::make_shared<MockDeviceBuffer>(desc);
  };

  virtual std::shared_ptr<Texture> OnCreateTexture(
      const TextureDescriptor& desc,
      bool threadsafe) override {
    if (should_fail) {
      return nullptr;
    }
    auto texture = std::make_shared<::testing::NiceMock<MockTexture>>(desc);
    ON_CALL(*texture, IsValid()).WillByDefault(::testing::Return(true));
    ON_CALL(*texture, GetSize()).WillByDefault(::testing::Return(desc.size));
    return texture;
  };

  bool should_fail = false;
};

TEST_P(RenderTargetCacheTest, CachesUsedTexturesAcrossFrames) {
  auto render_target_cache = RenderTargetCache(
      GetContext()->GetResourceAllocator(), /*keep_alive_frame_count=*/0);

  render_target_cache.Start();
  // Create two render targets of the same exact size/shape. Both should be
  // marked as used this frame, so the cached data set will contain two.
  render_target_cache.CreateOffscreen(*GetContext(), {100, 100}, 1);
  render_target_cache.CreateOffscreen(*GetContext(), {100, 100}, 1);

  EXPECT_EQ(render_target_cache.CachedTextureCount(), 2u);

  render_target_cache.End();
  render_target_cache.Start();

  // Next frame, only create one texture. The set will still contain two,
  // but one will be removed at the end of the frame.
  render_target_cache.CreateOffscreen(*GetContext(), {100, 100}, 1);
  EXPECT_EQ(render_target_cache.CachedTextureCount(), 2u);

  render_target_cache.End();
  EXPECT_EQ(render_target_cache.CachedTextureCount(), 1u);
}

TEST_P(RenderTargetCacheTest, CachesUsedTexturesAcrossFramesWithKeepAlive) {
  auto render_target_cache = RenderTargetCache(
      GetContext()->GetResourceAllocator(), /*keep_alive_frame_count=*/3);

  render_target_cache.Start();
  // Create two render targets of the same exact size/shape. Both should be
  // marked as used this frame, so the cached data set will contain two.
  render_target_cache.CreateOffscreen(*GetContext(), {100, 100}, 1);
  render_target_cache.CreateOffscreen(*GetContext(), {100, 100}, 1);

  EXPECT_EQ(render_target_cache.CachedTextureCount(), 2u);

  render_target_cache.End();
  render_target_cache.Start();

  // The unused texture is kept alive until the keep alive countdown
  // reaches 0.
  EXPECT_EQ(render_target_cache.CachedTextureCount(), 2u);

  for (auto i = 0; i < 3; i++) {
    render_target_cache.Start();
    render_target_cache.End();
    EXPECT_EQ(render_target_cache.CachedTextureCount(), 2u);
  }
  // After the countdown has elapsed the texture is removed.
  render_target_cache.Start();
  render_target_cache.End();
  EXPECT_EQ(render_target_cache.CachedTextureCount(), 0u);
}

TEST_P(RenderTargetCacheTest, KeepsStorageWhenNoEntryExpires) {
  RenderTargetCache cache(GetContext()->GetResourceAllocator(), 1);
  cache.Start();
  ASSERT_TRUE(cache.CreateOffscreen(*GetContext(), {8, 16}, 1).IsValid());
  const auto address =
      reinterpret_cast<uintptr_t>(&*cache.GetRenderTargetDataBegin());
  cache.End();
  cache.Start();
  cache.End();  // The unused entry survives this frame, with zero remaining.
  ASSERT_EQ(cache.CachedTextureCount(), 1u);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(&*cache.GetRenderTargetDataBegin()),
            address);
  cache.Start();
  cache.End();
  EXPECT_EQ(cache.CachedTextureCount(), 0u);
}

TEST_P(RenderTargetCacheTest, DoesNotPersistFailedAllocations) {
  ScopedValidationDisable disable;
  auto allocator = std::make_shared<TestAllocator>();
  auto render_target_cache =
      RenderTargetCache(allocator, /*keep_alive_frame_count=*/0);

  render_target_cache.Start();
  allocator->should_fail = true;

  auto render_target =
      render_target_cache.CreateOffscreen(*GetContext(), {100, 100}, 1);

  EXPECT_FALSE(render_target.IsValid());
  EXPECT_EQ(render_target_cache.CachedTextureCount(), 0u);
}

TEST_P(RenderTargetCacheTest, CachedTextureGetsNewAttachmentConfig) {
  auto render_target_cache = RenderTargetCache(
      GetContext()->GetResourceAllocator(), /*keep_alive_frame_count=*/0);

  render_target_cache.Start();
  RenderTarget::AttachmentConfig color_attachment_config =
      RenderTarget::kDefaultColorAttachmentConfig;
  RenderTarget target1 = render_target_cache.CreateOffscreen(
      *GetContext(), {100, 100}, 1, "Offscreen1", color_attachment_config);
  render_target_cache.End();

  render_target_cache.Start();
  color_attachment_config.clear_color = Color::Red();
  RenderTarget target2 = render_target_cache.CreateOffscreen(
      *GetContext(), {100, 100}, 1, "Offscreen2", color_attachment_config);
  render_target_cache.End();

  ColorAttachment color1 = target1.GetColorAttachment(0);
  ColorAttachment color2 = target2.GetColorAttachment(0);
  // The second color attachment should reuse the first attachment's texture
  // but with attributes from the second AttachmentConfig.
  EXPECT_EQ(color2.texture, color1.texture);
  EXPECT_EQ(color2.clear_color, Color::Red());
}

TEST_P(RenderTargetCacheTest, MatchesColorFormatAndStorageBeforeReuse) {
  auto allocator = std::make_shared<TestAllocator>();
  RenderTargetCache cache(allocator);
  auto color = RenderTarget::kDefaultColorAttachmentConfig;
  auto stencil = RenderTarget::kDefaultStencilAttachmentConfig;
  auto frame = [&](PixelFormat format) {
    cache.Start();
    auto target =
        cache.CreateOffscreen(*GetContext(), {12, 16}, 1, "cache", color,
                              stencil, nullptr, nullptr, format);
    cache.End();
    return target;
  };
  auto first =
      frame(PixelFormat::kR8G8B8A8UNormInt).GetColorAttachment(0).texture;
  auto second =
      frame(PixelFormat::kR16G16B16A16Float).GetColorAttachment(0).texture;
  ASSERT_NE(first, second);
  EXPECT_EQ(second->GetTextureDescriptor().format,
            PixelFormat::kR16G16B16A16Float);
  EXPECT_EQ(
      first,
      frame(PixelFormat::kR8G8B8A8UNormInt).GetColorAttachment(0).texture);
  color.storage_mode = StorageMode::kHostVisible;
  auto host = frame(PixelFormat::kR8G8B8A8UNormInt);
  EXPECT_EQ(
      host.GetColorAttachment(0).texture->GetTextureDescriptor().storage_mode,
      StorageMode::kHostVisible);
  stencil.storage_mode = StorageMode::kDevicePrivate;
  auto private_depth =
      frame(PixelFormat::kR8G8B8A8UNormInt).GetDepthAttachment();
  ASSERT_TRUE(private_depth);
  EXPECT_EQ(private_depth->texture->GetTextureDescriptor().storage_mode,
            StorageMode::kDevicePrivate);
}

TEST_P(RenderTargetCacheTest, MatchesMultisampleAndResolveAllocations) {
  auto allocator = std::make_shared<TestAllocator>();
  RenderTargetCache cache(allocator);
  auto color = RenderTarget::kDefaultColorAttachmentConfigMSAA;
  auto frame = [&](PixelFormat format) {
    cache.Start();
    auto target = cache.CreateOffscreenMSAA(*GetContext(), {12, 16}, 1, "cache",
                                            color, std::nullopt, nullptr,
                                            nullptr, nullptr, format);
    cache.End();
    return target.GetColorAttachment(0);
  };
  auto first = frame(PixelFormat::kR8G8B8A8UNormInt);
  auto second = frame(PixelFormat::kR16G16B16A16Float);
  ASSERT_NE(first.texture, second.texture);
  EXPECT_EQ(second.texture->GetTextureDescriptor().format,
            PixelFormat::kR16G16B16A16Float);
  EXPECT_EQ(first.texture, frame(PixelFormat::kR8G8B8A8UNormInt).texture);
  color.resolve_storage_mode = StorageMode::kHostVisible;
  auto new_resolve = frame(PixelFormat::kR8G8B8A8UNormInt);
  if (!GetContext()->GetCapabilities()->SupportsImplicitResolvingMSAA()) {
    EXPECT_NE(new_resolve.resolve_texture, first.resolve_texture);
    EXPECT_EQ(new_resolve.resolve_texture->GetTextureDescriptor().storage_mode,
              StorageMode::kHostVisible);
  }
  color.storage_mode = StorageMode::kHostVisible;
  auto changed = frame(PixelFormat::kR8G8B8A8UNormInt);
  if (GetContext()->GetCapabilities()->SupportsImplicitResolvingMSAA()) {
    EXPECT_EQ(changed.texture, changed.resolve_texture);
    EXPECT_EQ(changed.texture, first.texture);
  } else {
    EXPECT_EQ(changed.texture->GetTextureDescriptor().storage_mode,
              StorageMode::kHostVisible);
    EXPECT_EQ(changed.resolve_texture->GetTextureDescriptor().storage_mode,
              StorageMode::kHostVisible);
  }
}

TEST_P(RenderTargetCacheTest, CreateWithEmptySize) {
  auto render_target_cache = RenderTargetCache(
      GetContext()->GetResourceAllocator(), /*keep_alive_frame_count=*/0);

  render_target_cache.Start();
  RenderTarget empty_target =
      render_target_cache.CreateOffscreen(*GetContext(), {100, 0}, 1);
  RenderTarget empty_target_msaa =
      render_target_cache.CreateOffscreenMSAA(*GetContext(), {0, 0}, 1);
  render_target_cache.End();

  {
    ScopedValidationDisable disable_validation;
    EXPECT_FALSE(empty_target.IsValid());
    EXPECT_FALSE(empty_target_msaa.IsValid());
  }
}

}  // namespace testing
}  // namespace impeller
