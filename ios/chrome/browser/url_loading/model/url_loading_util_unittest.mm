// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/url_loading/model/url_loading_util.h"

#import "components/variations/scoped_variations_ids_provider.h"
#import "components/variations/variations_ids_provider.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/web/public/navigation/referrer.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

namespace {

using variations::VariationsIdsProvider;

class UrlLoadingUtilTest : public PlatformTest {
 protected:
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      VariationsIdsProvider::Mode::kUseSignedInState};
};

// Verifies that CreateOmniboxUrlLoadParams populates the expected load params
// and includes the variations header for Google URLs.
TEST_F(UrlLoadingUtilTest, CreateOmniboxUrlLoadParamsGoogleURL) {
  ASSERT_EQ(VariationsIdsProvider::ForceIdsResult::SUCCESS,
            VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
                /*variation_ids=*/{"100"}, /*command_line_variation_ids=*/""));

  const GURL url("https://www.google.com/");
  const ui::PageTransition transition = ui::PAGE_TRANSITION_TYPED;
  const ui::mojom::WindowOpenDisposition disposition =
      ui::mojom::WindowOpenDisposition::kSwitchToTab;

  UrlLoadParams params = CreateOmniboxUrlLoadParams(
      url, /*post_content=*/nullptr, disposition, transition,
      /*destination_url_entered_without_scheme=*/false, /*is_incognito=*/false);

  EXPECT_EQ(url, params.web_params.url);
  EXPECT_TRUE(params.web_params.referrer.url.is_empty());
  EXPECT_EQ(web::ReferrerPolicyDefault, params.web_params.referrer.policy);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      transition,
      ui::PageTransitionStripQualifier(params.web_params.transition_type)));
  EXPECT_TRUE(params.web_params.transition_type &
              ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
  EXPECT_FALSE(params.web_params.is_renderer_initiated);
  ASSERT_EQ(1U, params.web_params.extra_headers.count);
  EXPECT_GT([params.web_params.extra_headers[@"X-Client-Data"] length], 0U);
  EXPECT_EQ(disposition, params.disposition);
}

// Verifies that CreateOmniboxUrlLoadParams populates the expected load params
// without the variations header for non-Google URLs.
TEST_F(UrlLoadingUtilTest, CreateOmniboxUrlLoadParamsNonGoogleURL) {
  ASSERT_EQ(VariationsIdsProvider::ForceIdsResult::SUCCESS,
            VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
                /*variation_ids=*/{"100"}, /*command_line_variation_ids=*/""));

  const GURL url("https://www.nongoogle.com/");
  const ui::PageTransition transition = ui::PAGE_TRANSITION_TYPED;
  const ui::mojom::WindowOpenDisposition disposition =
      ui::mojom::WindowOpenDisposition::kCurrentTab;

  UrlLoadParams params = CreateOmniboxUrlLoadParams(
      url, /*post_content=*/nullptr, disposition, transition,
      /*destination_url_entered_without_scheme=*/false, /*is_incognito=*/false);

  EXPECT_EQ(url, params.web_params.url);
  EXPECT_TRUE(params.web_params.referrer.url.is_empty());
  EXPECT_EQ(web::ReferrerPolicyDefault, params.web_params.referrer.policy);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      transition,
      ui::PageTransitionStripQualifier(params.web_params.transition_type)));
  EXPECT_TRUE(params.web_params.transition_type &
              ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
  EXPECT_FALSE(params.web_params.is_renderer_initiated);
  EXPECT_EQ(0U, params.web_params.extra_headers.count);
  EXPECT_EQ(disposition, params.disposition);
}

// Tests that `IsChromeBrowserCrashURL` only matches URLs with the `chrome:`
// scheme and the browser crash host.
TEST_F(UrlLoadingUtilTest, IsChromeBrowserCrashURL) {
  struct TestCase {
    const char* url;
    bool expected;
  };
  const TestCase kTestCases[] = {
      {"chrome://inducebrowsercrashforrealz/", true},
      {"chrome://inducebrowsercrashforrealz/?delay=1&leak=true", true},
      {"http://inducebrowsercrashforrealz/", false},
      {"https://inducebrowsercrashforrealz/", false},
      {"file://inducebrowsercrashforrealz/", false},
      {"about:inducebrowsercrashforrealz", false},
      {"chrome://inducebrowsercrashforrealz.example.com/", false},
      {"chrome://version/", false},
  };

  for (const TestCase& test_case : kTestCases) {
    SCOPED_TRACE(test_case.url);
    EXPECT_EQ(test_case.expected, IsChromeBrowserCrashURL(GURL(test_case.url)));
  }
}

}  // namespace
