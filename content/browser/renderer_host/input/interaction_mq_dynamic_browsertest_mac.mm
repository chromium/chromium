// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <AppKit/AppKit.h>

#include "base/auto_reset.h"
#include "base/test/scoped_feature_list.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/shell/browser/shell.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/devices/input_device_observer_mac.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace content {

class InteractionMediaQueriesDynamicMacTest : public ContentBrowserTest {
 public:
  InteractionMediaQueriesDynamicMacTest() {
    feature_list_.InitAndEnableFeature(features::kMacDirectTouchEvents);
  }

 protected:
  // Pretends a touchscreen was attached or detached, which changes the screen
  // parameters.
  void SetHasTouchscreen(bool has_touchscreen) {
    ui::InputDeviceObserverMac::GetInstance()->SetHasTouchscreenForTesting(
        has_touchscreen);
    [NSNotificationCenter.defaultCenter
        postNotificationName:NSApplicationDidChangeScreenParametersNotification
                      object:NSApp];
  }

  // Waits until the page's (any-pointer: coarse) media query matches, or
  // doesn't match.
  void WaitForAnyPointerCoarse(bool matches) {
    static constexpr char kScript[] = R"(
        new Promise(resolve => {
          const query = matchMedia('(any-pointer: coarse)');
          if (query.matches == $1) {
            resolve(true);
          } else {
            query.onchange = () => resolve(query.matches == $1);
          }
        });)";
    EXPECT_EQ(true, EvalJs(shell(), JsReplace(kScript, matches)));
  }

  bool MatchesMedia(const char* query) {
    return EvalJs(shell(), JsReplace("matchMedia($1).matches", query))
        .ExtractBool();
  }

 private:
  // Lets the feature be enabled on macOS versions without touchscreen support.
  base::AutoReset<bool> ignore_macos_version_ =
      features::IgnoreMacOSVersionForMacDirectTouchEventsForTesting();
  base::test::ScopedFeatureList feature_list_;
};

// Attaching and detaching a touchscreen updates what an open page can detect.
IN_PROC_BROWSER_TEST_F(InteractionMediaQueriesDynamicMacTest,
                       TouchscreenAttachedAndDetached) {
  ASSERT_TRUE(NavigateToURL(shell(), GURL(url::kAboutBlankURL)));
  SetHasTouchscreen(false);
  WaitForAnyPointerCoarse(false);
  EXPECT_EQ(0, EvalJs(shell(), "navigator.maxTouchPoints"));

  SetHasTouchscreen(true);
  WaitForAnyPointerCoarse(true);
  EXPECT_EQ(16, EvalJs(shell(), "navigator.maxTouchPoints"));
  // The mouse or trackpad is still there, and still the primary pointer.
  EXPECT_TRUE(MatchesMedia("(any-pointer: fine)"));
  EXPECT_TRUE(MatchesMedia("(pointer: fine)"));
  EXPECT_TRUE(MatchesMedia("(any-hover: hover)"));
  EXPECT_TRUE(MatchesMedia("(hover: hover)"));
  EXPECT_FALSE(MatchesMedia("(any-hover: none)"));

  SetHasTouchscreen(false);
  WaitForAnyPointerCoarse(false);
  EXPECT_EQ(0, EvalJs(shell(), "navigator.maxTouchPoints"));
}

}  // namespace content
