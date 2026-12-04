// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/base/desktop_environment_options.h"

#include "remoting/base/session_options.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {

TEST(DesktopEnvironmentOptionsTest,
     PrivacyOverlayImplicitlyEnablesSckCapturer) {
  DesktopEnvironmentOptions options;
  EXPECT_FALSE(options.desktop_capture_options()->allow_sck_capturer());

  SessionOptions session_options;
  session_options.enable_privacy_overlay = true;
  options.ApplySessionOptions(session_options);

  EXPECT_TRUE(options.enable_privacy_overlay());
  EXPECT_TRUE(options.desktop_capture_options()->allow_sck_capturer());
}

TEST(DesktopEnvironmentOptionsTest,
     ExplicitlyDisabledSckCapturerDisablesPrivacyOverlay) {
  DesktopEnvironmentOptions options;

  SessionOptions session_options;
  session_options.enable_privacy_overlay = true;
  session_options.enable_sck_capturer = false;
  options.ApplySessionOptions(session_options);

  EXPECT_FALSE(options.desktop_capture_options()->allow_sck_capturer());
  EXPECT_FALSE(options.enable_privacy_overlay());
}

TEST(DesktopEnvironmentOptionsTest,
     DisabledPrivacyOverlayDoesNotEnableSckCapturer) {
  DesktopEnvironmentOptions options;

  SessionOptions session_options;
  session_options.enable_privacy_overlay = false;
  options.ApplySessionOptions(session_options);

  EXPECT_FALSE(options.enable_privacy_overlay());
  EXPECT_FALSE(options.desktop_capture_options()->allow_sck_capturer());
}

}  // namespace remoting
