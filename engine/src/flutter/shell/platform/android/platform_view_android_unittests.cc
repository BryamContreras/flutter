// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "shell/platform/android/flutter_main.h"
#include "third_party/googletest/googlemock/include/gmock/gmock-nice-strict.h"

namespace flutter {
namespace testing {

#if !SLIMPELLER && defined(FLUTTER_RELEASE)
TEST(AndroidPlatformView, ReleaseBackendPreferencePreservesEligibility) {
  Settings settings;
  settings.enable_software_rendering = false;
  settings.enable_impeller = true;
  const auto automatic = FlutterMain::SelectedRenderingAPI(settings, 29);
  for (const char* backend : {"opengles", "vulkan", "invalid", ""}) {
    settings.requested_rendering_backend = backend;
    EXPECT_EQ(FlutterMain::SelectedRenderingAPI(settings, 29), automatic);
    EXPECT_EQ(FlutterMain::SelectedRenderingAPI(settings, 28),
              AndroidRenderingAPI::kSkiaOpenGLES);
  }
  settings.enable_impeller = false;
  for (const char* backend : {"opengles", "vulkan"}) {
    settings.requested_rendering_backend = backend;
    EXPECT_EQ(FlutterMain::SelectedRenderingAPI(settings, 37),
              AndroidRenderingAPI::kSkiaOpenGLES);
  }
}
#endif  // !SLIMPELLER && defined(FLUTTER_RELEASE)

// TODO(matanlurey): Re-enable.
//
// This test (and the entire suite) was skipped on CI (see
// https://github.com/flutter/flutter/issues/163742) and has since bit rotted
// (we fallback to OpenGLES on emulators for performance reasons); either fix
// the test, or remove it.
#if !SLIMPELLER
TEST(AndroidPlatformView, DISABLED_SelectsVulkanBasedOnApiLevel) {
  Settings settings;
  settings.enable_software_rendering = false;
  settings.enable_impeller = true;

  EXPECT_EQ(FlutterMain::SelectedRenderingAPI(settings, 29),
            AndroidRenderingAPI::kImpellerVulkan);
  EXPECT_EQ(FlutterMain::SelectedRenderingAPI(settings, 24),
            AndroidRenderingAPI::kImpellerOpenGLES);
}
#endif  // !SLIMPELLER

}  // namespace testing
}  // namespace flutter
