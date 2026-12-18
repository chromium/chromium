// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/command_line.h"
#include "chrome/browser/apps/platform_apps/app_browsertest_util.h"
#include "chrome/common/chrome_switches.h"
#include "content/public/test/browser_test.h"
#include "extensions/buildflags/buildflags.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

// These tests are executed as Chrome Apps, which are only supported on
// ChromeOS.
class WebrtcLoggingPrivateApiBrowserTest
    : public extensions::PlatformAppBrowserTest {
 public:
  WebrtcLoggingPrivateApiBrowserTest() = default;

  WebrtcLoggingPrivateApiBrowserTest(
      const WebrtcLoggingPrivateApiBrowserTest&) = delete;
  WebrtcLoggingPrivateApiBrowserTest& operator=(
      const WebrtcLoggingPrivateApiBrowserTest&) = delete;

  ~WebrtcLoggingPrivateApiBrowserTest() override = default;
};

IN_PROC_BROWSER_TEST_F(WebrtcLoggingPrivateApiBrowserTest,
                       TestStartAudioDebugRecordingsForWebviewFromApp) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kEnableAudioDebugRecordingsFromExtension);
  ASSERT_TRUE(
      RunExtensionTest("api_test/webrtc_logging_private/audio_debug/"
                       "start_audio_debug_recordings_for_webview_from_app",
                       {.launch_as_platform_app = true}))
      << message_;
}

IN_PROC_BROWSER_TEST_F(
    WebrtcLoggingPrivateApiBrowserTest,
    TestStartAudioDebugRecordingsForWebviewFromAppWithoutSwitch) {
  ASSERT_TRUE(
      RunExtensionTest("api_test/webrtc_logging_private/audio_debug/"
                       "start_audio_debug_recordings_for_webview_from_app",
                       {.launch_as_platform_app = true}))
      << message_;
}
