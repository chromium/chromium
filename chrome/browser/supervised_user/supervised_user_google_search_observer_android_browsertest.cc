// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/supervised_user/supervised_user_google_search_observer.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_key.h"
#include "chrome/browser/supervised_user/family_link_settings_service_factory.h"
#include "chrome/browser/supervised_user/supervised_user_browsertest_base.h"
#include "chrome/browser/supervised_user/supervised_user_google_auth_navigation_throttle.h"
#include "chrome/browser/supervised_user/supervised_user_test_util.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/google/core/common/google_switches.h"
#include "components/safe_search_api/url_checker_client.h"
#include "components/supervised_user/core/browser/android/android_parental_controls.h"
#include "components/supervised_user/core/browser/family_link_settings_service.h"
#include "components/supervised_user/core/common/features.h"
#include "components/supervised_user/test_support/features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace supervised_user {
namespace {

using ::safe_search_api::ClientClassification;
using ::safe_search_api::URLCheckerClient;
using ::testing::_;

struct TestCase {
  std::string test_label;
  bool start_with_family_link_enabled;
};

TestCase kTestCases[] = {
    {"StartWithFamilyLinkEnabled", true},
    {"StartWithFamilyLinkDisabled", false},
};

// Covers extra behaviors available only in Clank (Android). See supervised
// user navigation and throttle tests for general behavior.
class SupervisedUserGoogleSearchObserverAndroidBrowserTest
    : public SupervisedUserBrowserTestBase,
      public testing::WithParamInterface<TestCase> {
 protected:
  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

 private:
  void SetUpOnMainThread() override {
    AndroidBrowserTest::SetUpOnMainThread();

    // Will resolve google.com to localhost, so the embedded test server can
    // serve a valid content for it.
    host_resolver()->AddRule("google.com", "127.0.0.1");
    embedded_test_server()->RegisterRequestHandler(base::BindLambdaForTesting(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.GetURL().GetPath() != "/search") {
            return nullptr;
          }
          // HTTP 200 OK with empty response body.
          return std::make_unique<net::test_server::BasicHttpResponse>();
        }));
    ASSERT_TRUE(embedded_test_server()->Start());

    if (GetParam().start_with_family_link_enabled) {
      // For Family Link users, we need to do a few tweaks:
      // 1. Set the URL classification to "allow all" mode so that the system
      // won't try to classify google.com (blocking the navigation).
      // 2. Set the supervised user auth throttle to pass through test only
      // mode, so it won't require user reauthentication (blocking the
      // navigation).
      Profile* profile = chrome_test_utils::GetProfile(this);
      supervised_user_test_util::SetManualFilterForHost(profile, "google.com",
                                                        /*allowlist=*/true);
      SupervisedUserGoogleAuthNavigationThrottle::SetPassThrottleForTesting();
      EnableParentalControls(*profile->GetPrefs());
    } else {
      DisableParentalControls(
          *Profile::FromBrowserContext(web_contents()->GetBrowserContext())
               ->GetPrefs());
    }
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    AndroidBrowserTest::SetUpCommandLine(command_line);
    // The production code only allows known ports (80 for http and 443 for
    // https), but the embedded test server runs on a random port and adds it
    // to the url spec.
    command_line->AppendSwitch(switches::kIgnoreGooglePortNumbers);
  }

  base::HistogramTester histogram_tester_;
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list_{
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kAndroidDesktopZoomScaling}};
#endif  // BUILDFLAG(IS_ANDROID)
};

// Verifies that the search content filter setting is propagated through the
// supervised user service to navigation throttles that alter the URL. This
// particular test doesn't require the Google search observer, but is hosted
// here for feature consistency.
IN_PROC_BROWSER_TEST_P(SupervisedUserGoogleSearchObserverAndroidBrowserTest,
                       LoadSafeSearchResultsWithSearchContentFilterPreset) {
  GetDeviceParentalControls().SetSearchContentFiltersEnabledForTesting(true);
  GURL url = embedded_test_server()->GetURL("google.com", "/search?q=cat");

  // The final url will be different: with safe search query params.
  EXPECT_TRUE(content::NavigateToURL(
      web_contents(), url, GURL(url.spec() + "&safe=active&ssui=on")));
}

// Anti-regression test.
// Inactive supervised user settings must not affect the values set in the
// supervised user pref store by device parental controls.
IN_PROC_BROWSER_TEST_P(SupervisedUserGoogleSearchObserverAndroidBrowserTest,
                       InactiveSupervisedUserSettingsCantVetoSafeSearch) {
  if (GetParam().start_with_family_link_enabled) {
    GTEST_SKIP() << "This test specifically tests what happens when the Family "
                    "Link parental controls are enabled after Device Parental "
                    "Controls were set.";
  }

  GetDeviceParentalControls().SetSearchContentFiltersEnabledForTesting(true);

  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  FamilyLinkSettingsService* family_link_settings_service =
      FamilyLinkSettingsServiceFactory::GetForKey(profile->GetProfileKey());

  // Settings service should be already inactive (because family link parental
  // controls were never activated).
  ASSERT_FALSE(IsSubjectToParentalControls(*profile->GetPrefs()));
  ASSERT_FALSE(family_link_settings_service->IsActive());
  // This means that this call should be a no-op if service was previously
  // inactive. If it was not a no-op, it would clear the supervised user prefs
  // store and consequently the safe search setting from device parental
  // controls.
  family_link_settings_service->SetActive(false);

  GURL url = embedded_test_server()->GetURL("google.com", "/search?q=cat");

  // Despite inactivating the settings service, the final url still contains
  // safe search extra query params - it's because the inactivation was a
  // no-op.
  EXPECT_TRUE(content::NavigateToURL(
      web_contents(), url, GURL(url.spec() + "&safe=active&ssui=on")));
}

// Similar to the above test, but the URL already contains safe search query
// params (for example, from a previous navigation or added manually by user
// in the Omnibox). They are removed regardless of their value, and safe
// search params are appended.
IN_PROC_BROWSER_TEST_P(SupervisedUserGoogleSearchObserverAndroidBrowserTest,
                       PreexistingSafeSearchParamsAreRemovedBeforeAppending) {
  GetDeviceParentalControls().SetSearchContentFiltersEnabledForTesting(true);
  GURL url = embedded_test_server()->GetURL("google.com",
                                            "/search?safe=off&ssui=on&q=cat");

  // The final url will be different: with extra query params appended and
  // previous ones removed.
  GURL expected_url = embedded_test_server()->GetURL(
      "google.com", "/search?q=cat&safe=active&ssui=on");
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url, expected_url));
}

// Verifies that the search content filter is propagated through the
// supervised user service to the Google search observer, and that the
// observer triggers the page reload.
IN_PROC_BROWSER_TEST_P(SupervisedUserGoogleSearchObserverAndroidBrowserTest,
                       ReloadSearchResultAfterSearchContentFilterIsEnabled) {
  // Verify that the observer is attached.
  ASSERT_NE(nullptr, SupervisedUserGoogleSearchObserver::From(
                         tabs::TabInterface::GetFromContents(web_contents())));

  GURL url = embedded_test_server()->GetURL("google.com", "/search?q=cat");
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url));

  content::TestNavigationObserver navigation_observer(web_contents());
  GetDeviceParentalControls().SetSearchContentFiltersEnabledForTesting(true);
  navigation_observer.Wait();

  // Key part: the search results are reloaded with extra query params.
  EXPECT_EQ(url.spec() + "&safe=active&ssui=on",
            web_contents()->GetLastCommittedURL());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    SupervisedUserGoogleSearchObserverAndroidBrowserTest,
    testing::ValuesIn(kTestCases),
    [](const testing::TestParamInfo<
        SupervisedUserGoogleSearchObserverAndroidBrowserTest::ParamType>&
           info) { return info.param.test_label; });
}  // namespace
}  // namespace supervised_user
