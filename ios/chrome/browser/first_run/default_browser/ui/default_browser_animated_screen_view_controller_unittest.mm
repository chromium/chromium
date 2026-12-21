// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_animated_screen_view_controller.h"

#import "base/i18n/test/scoped_rtl_for_testing.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/platform_test.h"

namespace {

// Accessibility identifiers of the light and dark mode animation views.
NSString* const kDefaultBrowserInstructionsViewAnimationViewId =
    @"DefaultBrowserInstructionsViewAnimationViewId";
NSString* const kDefaultBrowserInstructionsViewDarkAnimationViewId =
    @"DefaultBrowserInstructionsViewDarkAnimationViewId";

// Unit tests for `DefaultBrowserAnimatedScreenViewController`.
class DefaultBrowserAnimatedScreenViewControllerTest : public PlatformTest {
 protected:
  // Returns the loaded view of a new view controller.
  UIView* LoadView() {
    view_controller_ =
        [[DefaultBrowserAnimatedScreenViewController alloc] init];
    return view_controller_.view;
  }

  DefaultBrowserAnimatedScreenViewController* view_controller_;
};

// Tests that the Default Browser App destination animation uses dynamic colors
// instead of a separate dark mode animation.
TEST_F(DefaultBrowserAnimatedScreenViewControllerTest,
       DefaultBrowserAppDestinationAnimationUsesDynamicColors) {
  UIView* view = LoadView();

  UIView* animation_view = chrome_test_util::FindViewById(
      view, kDefaultBrowserInstructionsViewAnimationViewId);
  ASSERT_NE(animation_view, nil);
  EXPECT_FALSE(animation_view.hidden);
  EXPECT_EQ(chrome_test_util::FindViewById(
                view, kDefaultBrowserInstructionsViewDarkAnimationViewId),
            nil);
}

// Tests that the RTL Default Browser App destination animation still uses a
// separate dark mode animation.
TEST_F(DefaultBrowserAnimatedScreenViewControllerTest,
       RtlDefaultBrowserAppDestinationAnimationUsesDarkModeAnimation) {
  base::i18n::ScopedRTLForTesting scoped_rtl(/*rtl=*/true);

  UIView* view = LoadView();

  EXPECT_NE(chrome_test_util::FindViewById(
                view, kDefaultBrowserInstructionsViewAnimationViewId),
            nil);
  EXPECT_NE(chrome_test_util::FindViewById(
                view, kDefaultBrowserInstructionsViewDarkAnimationViewId),
            nil);
}

}  // namespace
