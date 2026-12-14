// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_MEDIA_WEBRTC_WEBRTC_GETDISPLAYMEDIA_BROWSERTEST_BASE_H_
#define CHROME_BROWSER_MEDIA_WEBRTC_WEBRTC_GETDISPLAYMEDIA_BROWSERTEST_BASE_H_

#include <string>

#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "chrome/browser/media/webrtc/webrtc_browsertest_base.h"

namespace content {
class WebContents;
}  // namespace content

// Helpers shared by the getDisplayMedia() browser tests, which are split over
// more than one file.

// Test page that defines runGetDisplayMedia().
inline constexpr char kMainHtmlPage[] =
    "/webrtc/webrtc_getdisplaymedia_test.html";

enum class GetDisplayMediaVariant : int {
  kStandard = 0,
  kPreferCurrentTab = 1
};

// Calls runGetDisplayMedia() with `constraints` in the getDisplayMedia test
// page shown in `tab`, and expects the result that corresponds to
// `expect_success` and `expected_error`.
void RunGetDisplayMedia(content::WebContents* tab,
                        const std::string& constraints,
                        bool expect_success,
                        const std::string& expected_error = "",
                        bool with_user_gesture = true);

// Base class for top level tests for getDisplayMedia().
class WebRtcScreenCaptureBrowserTest : public WebRtcTestBase {
 public:
  ~WebRtcScreenCaptureBrowserTest() override = default;

  void SetUpInProcessBrowserTestFixture() override;

  virtual bool PreferCurrentTab() const = 0;

  std::string GetConstraints(bool video,
                             bool audio,
                             bool prefer_current_tab) const {
    return base::StringPrintf("{video: %s, audio: %s, preferCurrentTab: %s}",
                              base::ToString(video), base::ToString(audio),
                              base::ToString(prefer_current_tab));
  }

  std::string GetConstraints(bool video,
                             bool audio,
                             GetDisplayMediaVariant variant) const {
    return GetConstraints(video, audio,
                          variant == GetDisplayMediaVariant::kPreferCurrentTab);
  }

  std::string GetConstraints(bool video, bool audio) const {
    return GetConstraints(video, audio, PreferCurrentTab());
  }
};

#endif  // CHROME_BROWSER_MEDIA_WEBRTC_WEBRTC_GETDISPLAYMEDIA_BROWSERTEST_BASE_H_
