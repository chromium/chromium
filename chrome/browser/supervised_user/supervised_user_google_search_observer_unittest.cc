// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/supervised_user/supervised_user_google_search_observer.h"

#include <memory>
#include <string_view>

#include "base/notreached.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/supervised_user/core/browser/device_parental_controls.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/supervised_user/core/browser/android/android_parental_controls.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace supervised_user {
namespace {

// Simplified suite that asserts if the reload is triggered. Actual reload URL
// is tested in the corresponding browser test suite.
class SupervisedUserGoogleSearchObserverTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    // Attach the observer to the WebContents, like the Android TabFeatures do.
    observer_ = std::make_unique<SupervisedUserGoogleSearchObserver>(
        tab_, web_contents());
  }

  void TearDown() override {
    observer_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  void SetSearchContentFiltersEnabled(bool forced) {
#if BUILDFLAG(IS_ANDROID)
    TestingBrowserProcess::GetGlobal()
        ->android_parental_controls()
        .SetSearchContentFiltersEnabledForTesting(forced);
#else
    CHECK(!forced) << "Not supported on non-Android";
#endif
  }

 private:
  // Disable IgnoreDuplicateNavs to ensure tests run with predictable navigation
  // behavior and don't have navigations unintentionally ignored.
  // See RenderViewHostImplTestHarness too.
  base::test::ScopedFeatureList scoped_feature_list_{
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kIgnoreDuplicateNavs}};

  tabs::MockTabInterface tab_;
  std::unique_ptr<SupervisedUserGoogleSearchObserver> observer_;
};

#if BUILDFLAG(IS_ANDROID)
TEST_F(SupervisedUserGoogleSearchObserverTest, NoReloadOnNonGoogleUrls) {
  GURL non_search_url("https://example.com");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             non_search_url);

  SetSearchContentFiltersEnabled(true);
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      policy::policy_prefs::kForceGoogleSafeSearch))
      << "Enabling search content filters implies setting safe search pref";

  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

TEST_F(SupervisedUserGoogleSearchObserverTest,
       ReloadOnGoogleSearchUrlIfDeviceControlsEnabled) {
  GURL search_url("https://www.google.com/search?q=test");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             search_url);

  SetSearchContentFiltersEnabled(true);
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      policy::policy_prefs::kForceGoogleSafeSearch))
      << "Enabling search content filters implies setting safe search pref";

  content::NavigationEntry* pending_entry =
      web_contents()->GetController().GetPendingEntry();
  ASSERT_NE(pending_entry, nullptr);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(pending_entry->GetTransitionType(),
                                           ui::PAGE_TRANSITION_RELOAD));
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(SupervisedUserGoogleSearchObserverTest,
       NoReloadIfDeviceControlsDisabled) {
  ASSERT_FALSE(TestingBrowserProcess::GetGlobal()
                   ->device_parental_controls()
                   .IsSafeSearchForced());
  GURL search_url("https://www.google.com/search?q=test");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             search_url);

  // That's an external trigger (unrelated to device controls).
  profile()->GetPrefs()->SetBoolean(
      policy::policy_prefs::kForceGoogleSafeSearch, true);

  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

}  // namespace
}  // namespace supervised_user
