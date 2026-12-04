// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/android/android_impeller_backend_selection.h"

#include <string>

#include "gtest/gtest.h"

namespace flutter {
namespace testing {

TEST(AndroidImpellerBackendSelection, ManifestPreference) {
  EXPECT_FALSE(PreferOpenGLESForDynamicImpeller(std::nullopt));
  EXPECT_FALSE(PreferOpenGLESForDynamicImpeller(""));
  EXPECT_FALSE(PreferOpenGLESForDynamicImpeller("vulkan"));
  EXPECT_FALSE(PreferOpenGLESForDynamicImpeller("invalid"));
#ifdef FLUTTER_RELEASE
  EXPECT_TRUE(PreferOpenGLESForDynamicImpeller("opengles"));
#else
  EXPECT_FALSE(PreferOpenGLESForDynamicImpeller("opengles"));
#endif
}

TEST(AndroidImpellerBackendSelection, DoesNotInitializeUnneededBackend) {
  for (bool prefer_gl : {false, true}) {
    std::string order;
    EXPECT_TRUE(TryInitializeImpellerBackend(
        prefer_gl,
        [&]() {
          order += "V";
          return true;
        },
        [&]() {
          order += "G";
          return true;
        }));
    EXPECT_EQ(order, prefer_gl ? "G" : "V");
  }
}

TEST(AndroidImpellerBackendSelection, FallbackWhenVulkanFails) {
  std::string order;
  EXPECT_TRUE(TryInitializeImpellerBackend(
      false,
      [&]() {
        order += "V";
        return false;
      },
      [&]() {
        order += "G";
        return true;
      }));
  EXPECT_EQ(order, "VG");
}

TEST(AndroidImpellerBackendSelection, FallbackWhenOpenGLESFails) {
  std::string order;
  EXPECT_TRUE(TryInitializeImpellerBackend(
      true,
      [&]() {
        order += "V";
        return true;
      },
      [&]() {
        order += "G";
        return false;
      }));
  EXPECT_EQ(order, "GV");
}

TEST(AndroidImpellerBackendSelection, FailureWhenNeitherBackendIsValid) {
  for (bool prefer_gl : {false, true}) {
    std::string order;
    EXPECT_FALSE(TryInitializeImpellerBackend(
        prefer_gl,
        [&]() {
          order += "V";
          return false;
        },
        [&]() {
          order += "G";
          return false;
        }));
    EXPECT_EQ(order, prefer_gl ? "GV" : "VG");
  }
}

}  // namespace testing
}  // namespace flutter
