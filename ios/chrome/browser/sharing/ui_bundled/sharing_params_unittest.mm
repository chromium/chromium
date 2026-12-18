// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"

#import "ios/chrome/browser/shared/ui/util/url_with_title.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_scenario.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

namespace {

constexpr char kExpectedChromeAppStoreUrl[] =
    "https://apps.apple.com/app/id535886823?pt=9008&ct=iosChromeShare&mt=8";
constexpr char kHighlightUrl[] = "https://example.com/#:~:text=hello";

}  // namespace

using SharingParamsTest = PlatformTest;

// Tests that `+paramsForSharingChrome` configures the Chrome App Store URL,
// localized title and description, and ShareChrome scenario.
TEST_F(SharingParamsTest, ParamsForSharingChrome) {
  SharingParams* params = [SharingParams paramsForSharingChrome];

  EXPECT_EQ(params.scenario, SharingScenario::ShareChrome);
  ASSERT_EQ(params.URLs.count, 1u);
  EXPECT_EQ(params.URLs[0].URL, GURL(kExpectedChromeAppStoreUrl));
  EXPECT_NSEQ(params.URLs[0].title,
              l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_SHARE_CHROME_TITLE));
  EXPECT_NSEQ(params.additionalText,
              l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_SHARE_CHROME_DESC));
}

// Tests that `+paramsForHighlightWithURL:title:selectedText:` configures the
// URL, title, selected text, and SharedHighlight scenario.
TEST_F(SharingParamsTest, ParamsForHighlight) {
  GURL url(kHighlightUrl);
  NSString* title = @"Example Title";
  NSString* selected_text = @"hello";

  SharingParams* params =
      [SharingParams paramsForHighlightWithURL:url
                                         title:title
                                  selectedText:selected_text];

  EXPECT_EQ(params.scenario, SharingScenario::SharedHighlight);
  ASSERT_EQ(params.URLs.count, 1u);
  EXPECT_EQ(params.URLs[0].URL, url);
  EXPECT_NSEQ(params.URLs[0].title, title);
  EXPECT_NSEQ(params.additionalText, selected_text);
}
