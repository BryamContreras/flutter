// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "impeller/entity/render_target_cache.h"
#include <algorithm>
#include <iterator>

#include "impeller/core/formats.h"
#include "impeller/renderer/context.h"
#include "impeller/renderer/render_target.h"

namespace impeller {

namespace {
bool MatchesTexture(const std::shared_ptr<Texture>& texture,
                    StorageMode storage, PixelFormat format) {
  if (!texture) {
    return false;
  }
  const auto& desc = texture->GetTextureDescriptor();
  return desc.storage_mode == storage && desc.format == format;
}

// Load, store and clear are pass operations. Only allocation properties need
// to match before the previous attachment textures can be reused.
bool MatchesAttachments(
    const RenderTarget& target, const Capabilities& caps,
    std::optional<PixelFormat> color_format, StorageMode color_storage,
    std::optional<StorageMode> resolve_storage,
    const std::optional<RenderTarget::AttachmentConfig>& stencil) {
  const PixelFormat format =
      color_format.value_or(caps.GetDefaultColorFormat());
  const auto color = target.GetColorAttachment(0);
  const bool implicit = resolve_storage && caps.SupportsImplicitResolvingMSAA();
  if (!MatchesTexture(color.texture,
                      implicit ? StorageMode::kDevicePrivate : color_storage,
                      format)) {
    return false;
  }
  if (resolve_storage &&
      (implicit ? color.resolve_texture != color.texture
                : color.resolve_texture == color.texture ||
                      !MatchesTexture(color.resolve_texture, *resolve_storage,
                                      format))) {
    return false;
  }
  if (stencil) {
    const auto depth = target.GetDepthAttachment();
    const auto stencil_attachment = target.GetStencilAttachment();
    return depth && stencil_attachment &&
           depth->texture == stencil_attachment->texture &&
           MatchesTexture(depth->texture, stencil->storage_mode,
                          caps.GetDefaultDepthStencilFormat());
  }
  return true;
}
}  // namespace

RenderTargetCache::RenderTargetCache(std::shared_ptr<Allocator> allocator,
                                     uint32_t keep_alive_frame_count)
    : RenderTargetAllocator(std::move(allocator)),
      keep_alive_frame_count_(keep_alive_frame_count) {}

void RenderTargetCache::Start() {
  cache_disabled_count_ = 0;
  for (auto& td : render_target_data_) {
    td.used_this_frame = false;
  }
}

void RenderTargetCache::End() {
  cache_disabled_count_ = 0;
  auto expires = [](const RenderTargetData& target) {
    return !target.used_this_frame && target.keep_alive_frame_count == 0;
  };
  const auto expired =
      std::count_if(render_target_data_.begin(), render_target_data_.end(),
                    expires);
  if (expired != 0) {
    std::vector<RenderTargetData> retain;
    retain.reserve(render_target_data_.size() - expired);
    std::remove_copy_if(render_target_data_.begin(), render_target_data_.end(),
                        std::back_inserter(retain), expires);
    render_target_data_.swap(retain);
  }
  for (auto& target : render_target_data_) {
    if (!target.used_this_frame) {
      target.keep_alive_frame_count--;
    }
  }
}

void RenderTargetCache::DisableCache() {
  cache_disabled_count_++;
}

bool RenderTargetCache::CacheEnabled() const {
  return cache_disabled_count_ == 0;
}

void RenderTargetCache::EnableCache() {
  FML_DCHECK(cache_disabled_count_ > 0);
  if (cache_disabled_count_ == 0) {
    return;
  }
  cache_disabled_count_--;
}

RenderTarget RenderTargetCache::CreateOffscreen(
    const Context& context,
    ISize size,
    int mip_count,
    std::string_view label,
    RenderTarget::AttachmentConfig color_attachment_config,
    std::optional<RenderTarget::AttachmentConfig> stencil_attachment_config,
    const std::shared_ptr<Texture>& existing_color_texture,
    const std::shared_ptr<Texture>& existing_depth_stencil_texture,
    std::optional<PixelFormat> target_pixel_format) {
  if (size.IsEmpty()) {
    return {};
  }

  FML_DCHECK(existing_color_texture == nullptr &&
             existing_depth_stencil_texture == nullptr);
  auto config = RenderTargetConfig{
      .size = size,
      .mip_count = static_cast<size_t>(mip_count),
      .has_msaa = false,
      .has_depth_stencil = stencil_attachment_config.has_value(),
  };

  if (CacheEnabled()) {
    for (RenderTargetData& render_target_data : render_target_data_) {
      const RenderTargetConfig other_config = render_target_data.config;
      if (!render_target_data.used_this_frame && other_config == config &&
          MatchesAttachments(render_target_data.render_target,
                             *context.GetCapabilities(), target_pixel_format,
                             color_attachment_config.storage_mode, std::nullopt,
                             stencil_attachment_config)) {
        render_target_data.used_this_frame = true;
        render_target_data.keep_alive_frame_count = keep_alive_frame_count_;
        ColorAttachment color0 =
            render_target_data.render_target.GetColorAttachment(0);
        std::optional<DepthAttachment> depth =
            render_target_data.render_target.GetDepthAttachment();
        std::shared_ptr<Texture> depth_tex = depth ? depth->texture : nullptr;
        return RenderTargetAllocator::CreateOffscreen(
            context, size, mip_count, label, color_attachment_config,
            stencil_attachment_config, color0.texture, depth_tex,
            target_pixel_format);
      }
    }
  }
  RenderTarget created_target = RenderTargetAllocator::CreateOffscreen(
      context, size, mip_count, label, color_attachment_config,
      stencil_attachment_config, nullptr, nullptr, target_pixel_format);
  if (!created_target.IsValid()) {
    return created_target;
  }
  if (CacheEnabled()) {
    render_target_data_.push_back(RenderTargetData{
        .used_this_frame = true,                            //
        .keep_alive_frame_count = keep_alive_frame_count_,  //
        .config = config,                                   //
        .render_target = created_target                     //
    });
  }
  return created_target;
}

RenderTarget RenderTargetCache::CreateOffscreenMSAA(
    const Context& context,
    ISize size,
    int mip_count,
    std::string_view label,
    RenderTarget::AttachmentConfigMSAA color_attachment_config,
    std::optional<RenderTarget::AttachmentConfig> stencil_attachment_config,
    const std::shared_ptr<Texture>& existing_color_msaa_texture,
    const std::shared_ptr<Texture>& existing_color_resolve_texture,
    const std::shared_ptr<Texture>& existing_depth_stencil_texture,
    std::optional<PixelFormat> target_pixel_format) {
  if (size.IsEmpty()) {
    return {};
  }

  FML_DCHECK(existing_color_msaa_texture == nullptr &&
             existing_color_resolve_texture == nullptr &&
             existing_depth_stencil_texture == nullptr);
  auto config = RenderTargetConfig{
      .size = size,
      .mip_count = static_cast<size_t>(mip_count),
      .has_msaa = true,
      .has_depth_stencil = stencil_attachment_config.has_value(),
  };
  if (CacheEnabled()) {
    for (RenderTargetData& render_target_data : render_target_data_) {
      const RenderTargetConfig other_config = render_target_data.config;
      if (!render_target_data.used_this_frame && other_config == config &&
          MatchesAttachments(render_target_data.render_target,
                             *context.GetCapabilities(), target_pixel_format,
                             color_attachment_config.storage_mode,
                             color_attachment_config.resolve_storage_mode,
                             stencil_attachment_config)) {
        render_target_data.used_this_frame = true;
        render_target_data.keep_alive_frame_count = keep_alive_frame_count_;
        ColorAttachment color0 =
            render_target_data.render_target.GetColorAttachment(0);
        std::optional<DepthAttachment> depth =
            render_target_data.render_target.GetDepthAttachment();
        std::shared_ptr<Texture> depth_tex = depth ? depth->texture : nullptr;
        return RenderTargetAllocator::CreateOffscreenMSAA(
            context, size, mip_count, label, color_attachment_config,
            stencil_attachment_config, color0.texture, color0.resolve_texture,
            depth_tex, target_pixel_format);
      }
    }
  }
  RenderTarget created_target = RenderTargetAllocator::CreateOffscreenMSAA(
      context, size, mip_count, label, color_attachment_config,
      stencil_attachment_config, nullptr, nullptr, nullptr,
      target_pixel_format);
  if (!created_target.IsValid()) {
    return created_target;
  }
  if (CacheEnabled()) {
    render_target_data_.push_back(RenderTargetData{
        .used_this_frame = true,                            //
        .keep_alive_frame_count = keep_alive_frame_count_,  //
        .config = config,                                   //
        .render_target = created_target                     //
    });
  }
  return created_target;
}

size_t RenderTargetCache::CachedTextureCount() const {
  return render_target_data_.size();
}

}  // namespace impeller
