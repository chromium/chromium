// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>

#include "base/command_line.h"
#include "base/environment.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "media/base/media_switches.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/ozone/public/ozone_platform.h"

namespace {

constexpr char kTestPage[] = "/webrtc/zero_copy_desktop_capture.html";

}  // namespace

// Captures the real screen through DesktopCaptureDevice with
// ZeroCopyDesktopCapture enabled.
class ZeroCopyDesktopCaptureBrowserTest : public InProcessBrowserTest {
 public:
  ZeroCopyDesktopCaptureBrowserTest() {
    feature_list_.InitAndEnableFeature(media::kZeroCopyDesktopCapture);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Let the screen picker choose a screen without user input.
    command_line->AppendSwitch(switches::kAutoSelectScreenCaptureSource);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// A busy consumer fills the capture buffer pool. Screen capture must drop
// frames and keep going instead of ending the track (crbug.com/523190052).
IN_PROC_BROWSER_TEST_F(ZeroCopyDesktopCaptureBrowserTest,
                       KeepsCapturingWhenBufferPoolIsFull) {
  // DesktopCaptureDevice uses the X11 screen capturer here. Under Wayland,
  // capture goes through the PipeWire portal, which needs user input.
  if (ui::OzonePlatform::GetPlatformNameForTest() != "x11" ||
      base::Environment::Create()->GetVar("XDG_SESSION_TYPE") == "wayland") {
    GTEST_SKIP() << "Needs the X11 screen capturer.";
  }

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL(kTestPage)));
  EXPECT_EQ("live",
            content::EvalJs(chrome_test_utils::GetActiveWebContents(this),
                            "runPoolExhaustionTest()"));
}
