// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sessions/chrome_serialized_navigation_driver.h"

#include "base/auto_reset.h"
#include "build/build_config.h"
#include "components/sessions/core/serialized_navigation_entry_test_helper.h"
#include "content/public/browser/navigation_entry.h"
#include "services/network/public/mojom/referrer_policy.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/page_state/page_state.h"
#include "ui/base/page_transition_types.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/common/webui_url_constants.h"
#endif

class ChromeSerializedNavigationDriverTest : public ::testing::Test {
 public:
  ChromeSerializedNavigationDriverTest() = default;

  ChromeSerializedNavigationDriverTest(
      const ChromeSerializedNavigationDriverTest&) = delete;
  ChromeSerializedNavigationDriverTest& operator=(
      const ChromeSerializedNavigationDriverTest&) = delete;

  ~ChromeSerializedNavigationDriverTest() override = default;

  void TearDown() override {
#if BUILDFLAG(IS_ANDROID)
    base::android::device_info::reset_is_desktop_for_testing();
#endif
  }

 private:
  base::AutoReset<sessions::ContentSerializedNavigationDriver*> driver_reset_{
      sessions::ContentSerializedNavigationDriver::SetInstanceForTesting(
          ChromeSerializedNavigationDriver::GetInstance())};
};

// Tests that the input data is left unsanitized when the referrer policy is
// Always.
TEST_F(ChromeSerializedNavigationDriverTest, SanitizeWithReferrerPolicyAlways) {
  sessions::ContentSerializedNavigationDriver* driver =
      sessions::ContentSerializedNavigationDriver::GetInstance();
  sessions::SerializedNavigationEntry navigation =
      sessions::SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  sessions::SerializedNavigationEntryTestHelper::SetReferrerPolicy(
      static_cast<int>(network::mojom::ReferrerPolicy::kAlways), &navigation);
  blink::PageState page_state =
      blink::PageState::CreateFromURL(GURL("http://www.virtual-url.com"));
  sessions::SerializedNavigationEntryTestHelper::SetEncodedPageState(
      page_state.ToEncodedData(), &navigation);
  driver->Sanitize(&navigation);

  sessions::SerializedNavigationEntry reference_navigation =
      sessions::SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  EXPECT_EQ(reference_navigation.index(), navigation.index());
  EXPECT_EQ(reference_navigation.unique_id(), navigation.unique_id());
  EXPECT_EQ(reference_navigation.referrer_url(), navigation.referrer_url());
  EXPECT_EQ(static_cast<int>(network::mojom::ReferrerPolicy::kAlways),
            navigation.referrer_policy());
  EXPECT_EQ(reference_navigation.virtual_url(), navigation.virtual_url());
  EXPECT_EQ(reference_navigation.title(), navigation.title());
  EXPECT_EQ(page_state.ToEncodedData(), navigation.encoded_page_state());
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      navigation.transition_type(), reference_navigation.transition_type()));
  EXPECT_EQ(reference_navigation.has_post_data(), navigation.has_post_data());
  EXPECT_EQ(reference_navigation.post_id(), navigation.post_id());
  EXPECT_EQ(reference_navigation.original_request_url(),
            navigation.original_request_url());
  EXPECT_EQ(reference_navigation.is_overriding_user_agent(),
            navigation.is_overriding_user_agent());
  EXPECT_EQ(reference_navigation.timestamp(), navigation.timestamp());
  EXPECT_EQ(reference_navigation.favicon_url(), navigation.favicon_url());
  EXPECT_EQ(reference_navigation.http_status_code(),
            navigation.http_status_code());
}

// Tests that the input data is properly sanitized when the referrer policy is
// Never.
TEST_F(ChromeSerializedNavigationDriverTest, SanitizeWithReferrerPolicyNever) {
  sessions::ContentSerializedNavigationDriver* driver =
      sessions::ContentSerializedNavigationDriver::GetInstance();
  sessions::SerializedNavigationEntry navigation =
      sessions::SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  sessions::SerializedNavigationEntryTestHelper::SetReferrerPolicy(
      static_cast<int>(network::mojom::ReferrerPolicy::kNever), &navigation);

  blink::PageState page_state =
      blink::PageState::CreateFromURL(GURL("http://www.virtual-url.com"));
  sessions::SerializedNavigationEntryTestHelper::SetEncodedPageState(
      page_state.ToEncodedData(), &navigation);

  driver->Sanitize(&navigation);

  // Fields that should remain untouched.
  sessions::SerializedNavigationEntry reference_navigation =
      sessions::SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  EXPECT_EQ(reference_navigation.index(), navigation.index());
  EXPECT_EQ(reference_navigation.unique_id(), navigation.unique_id());
  EXPECT_EQ(reference_navigation.virtual_url(), navigation.virtual_url());
  EXPECT_EQ(reference_navigation.title(), navigation.title());
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      navigation.transition_type(), reference_navigation.transition_type()));
  EXPECT_EQ(reference_navigation.has_post_data(), navigation.has_post_data());
  EXPECT_EQ(reference_navigation.post_id(), navigation.post_id());
  EXPECT_EQ(reference_navigation.original_request_url(),
            navigation.original_request_url());
  EXPECT_EQ(reference_navigation.is_overriding_user_agent(),
            navigation.is_overriding_user_agent());
  EXPECT_EQ(reference_navigation.timestamp(), navigation.timestamp());
  EXPECT_EQ(reference_navigation.favicon_url(), navigation.favicon_url());
  EXPECT_EQ(reference_navigation.http_status_code(),
            navigation.http_status_code());

  // Fields that were sanitized.
  EXPECT_EQ(GURL(), navigation.referrer_url());
  EXPECT_EQ(static_cast<int>(network::mojom::ReferrerPolicy::kDefault),
            navigation.referrer_policy());
  EXPECT_EQ(page_state.ToEncodedData(), navigation.encoded_page_state());
}

// TODO(dbeam): add tests for clearing session restore state from new Material
// Design URLs that we're pulling out of the uber page.

#if BUILDFLAG(IS_ANDROID)
TEST_F(ChromeSerializedNavigationDriverTest,
       SanitizeRewritesNewTabUrlWhenWebUiNtpDisabled) {
  base::android::device_info::set_is_desktop_for_testing(false);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(chrome::android::kUseWebUiNtpAndroid);

  sessions::ContentSerializedNavigationDriver* driver =
      sessions::ContentSerializedNavigationDriver::GetInstance();
  sessions::SerializedNavigationEntry navigation =
      sessions::SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  sessions::SerializedNavigationEntryTestHelper::SetVirtualURL(
      GURL(chrome::kChromeUINewTabURL), &navigation);
  blink::PageState page_state =
      blink::PageState::CreateFromURL(GURL(chrome::kChromeUINewTabPageURL));
  sessions::SerializedNavigationEntryTestHelper::SetEncodedPageState(
      page_state.ToEncodedData(), &navigation);

  driver->Sanitize(&navigation);

  EXPECT_EQ(GURL(chrome::kChromeUINativeNewTabURL), navigation.virtual_url());
  EXPECT_EQ(GURL(chrome::kChromeUINativeNewTabURL),
            navigation.original_request_url());
  EXPECT_EQ(
      blink::PageState::CreateFromURL(GURL(chrome::kChromeUINativeNewTabURL))
          .ToEncodedData(),
      navigation.encoded_page_state());
}

TEST_F(ChromeSerializedNavigationDriverTest,
       SanitizePreservesNewTabUrlWhenDesktopWebUiNtpEnabled) {
  base::android::device_info::set_is_desktop_for_testing(true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(chrome::android::kUseWebUiNtpAndroid);

  sessions::ContentSerializedNavigationDriver* driver =
      sessions::ContentSerializedNavigationDriver::GetInstance();
  sessions::SerializedNavigationEntry navigation =
      sessions::SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  sessions::SerializedNavigationEntryTestHelper::SetVirtualURL(
      GURL(chrome::kChromeUINewTabURL), &navigation);
  blink::PageState page_state =
      blink::PageState::CreateFromURL(GURL(chrome::kChromeUINewTabPageURL));
  sessions::SerializedNavigationEntryTestHelper::SetEncodedPageState(
      page_state.ToEncodedData(), &navigation);

  driver->Sanitize(&navigation);

  EXPECT_EQ(GURL(chrome::kChromeUINewTabURL), navigation.virtual_url());
  EXPECT_EQ(page_state.ToEncodedData(), navigation.encoded_page_state());
}
#endif  // BUILDFLAG(IS_ANDROID)
