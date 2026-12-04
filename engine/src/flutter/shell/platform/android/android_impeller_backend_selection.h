// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef FLUTTER_SHELL_PLATFORM_ANDROID_ANDROID_IMPELLER_BACKEND_SELECTION_H_
#define FLUTTER_SHELL_PLATFORM_ANDROID_ANDROID_IMPELLER_BACKEND_SELECTION_H_

#include <optional>
#include <string>

namespace flutter {

// Debug and Profile already have an explicit backend testing path. Release
// retains the normal eligibility checks and deferred context creation. Vulkan
// is the default preference; an absent, empty or unrecognized value must not
// change that preference.
inline bool PreferOpenGLESForDynamicImpeller(
    const std::optional<std::string>& requested_rendering_backend) {
#ifdef FLUTTER_RELEASE
  return requested_rendering_backend == "opengles";
#else
  return false;
#endif
}

// The factories must return true only when they initialized a valid context.
// Never initialize the secondary backend unless the preferred backend failed.
template <typename CreateVulkan, typename CreateOpenGLES>
bool TryInitializeImpellerBackend(bool prefer_opengles,
                                   CreateVulkan try_vulkan,
                                   CreateOpenGLES try_opengles) {
  if (prefer_opengles) {
    return try_opengles() || try_vulkan();
  }
  return try_vulkan() || try_opengles();
}

}  // namespace flutter

#endif  // FLUTTER_SHELL_PLATFORM_ANDROID_ANDROID_IMPELLER_BACKEND_SELECTION_H_
