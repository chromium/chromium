// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/host_window.h"

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include "base/test/scoped_os_info_override_win.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif  // BUILDFLAG(IS_MAC)

namespace remoting {

TEST(HostWindowTest, CaptureExclusionSupportedOverrideTakesPrecedence) {
  {
    auto supported = HostWindow::SetCaptureExclusionSupportedForTesting(true);
    EXPECT_TRUE(HostWindow::IsCaptureExclusionSupported());
  }
  {
    auto unsupported =
        HostWindow::SetCaptureExclusionSupportedForTesting(false);
    EXPECT_FALSE(HostWindow::IsCaptureExclusionSupported());
  }
}

#if BUILDFLAG(IS_WIN)

TEST(HostWindowTest, CaptureExclusionUnsupportedBeforeWindows10Build19041) {
  {
    base::test::ScopedOSInfoOverride os(
        base::test::ScopedOSInfoOverride::Type::kWinServer2019);  // 17763
    EXPECT_FALSE(HostWindow::IsCaptureExclusionSupported());
  }
  {
    base::test::ScopedOSInfoOverride os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);  // 15063
    EXPECT_FALSE(HostWindow::IsCaptureExclusionSupported());
  }
}

TEST(HostWindowTest, CaptureExclusionSupportedOnWindows10Build19041OrLater) {
  {
    base::test::ScopedOSInfoOverride os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro21H1);  // 19043
    EXPECT_TRUE(HostWindow::IsCaptureExclusionSupported());
  }
  {
    base::test::ScopedOSInfoOverride os(
        base::test::ScopedOSInfoOverride::Type::kWin11Pro);  // 22000
    EXPECT_TRUE(HostWindow::IsCaptureExclusionSupported());
  }
}

TEST(HostWindowTest, CaptureExclusionOverrideTakesPrecedenceOverOSVersion) {
  base::test::ScopedOSInfoOverride os(
      base::test::ScopedOSInfoOverride::Type::kWinServer2019);
  auto supported = HostWindow::SetCaptureExclusionSupportedForTesting(true);
  EXPECT_TRUE(HostWindow::IsCaptureExclusionSupported());
}

#elif BUILDFLAG(IS_MAC)

TEST(HostWindowTest, CaptureExclusionSupportedMatchesMacOSVersion) {
  EXPECT_EQ(HostWindow::IsCaptureExclusionSupported(),
            base::mac::MacOSMajorVersion() >= 14);
}

#else

TEST(HostWindowTest, CaptureExclusionUnsupportedOnThisPlatform) {
  EXPECT_FALSE(HostWindow::IsCaptureExclusionSupported());
}

#endif

}  // namespace remoting
