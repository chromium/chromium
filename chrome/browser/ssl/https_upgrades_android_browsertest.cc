// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/security_interstitials/content/stateful_ssl_host_state_delegate.h"
#include "components/security_interstitials/core/features.h"
#include "components/security_interstitials/core/https_only_mode_metrics.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"
#include "url/url_constants.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/test/test_support_jni_headers/OmniboxTestUtils_jni.h"

namespace {

using security_interstitials::https_only_mode::
    kNavigationRequestSecurityLevelHistogram;
using security_interstitials::https_only_mode::NavigationRequestSecurityLevel;

constexpr char kTestHost[] = "timeout-https.com";

std::unique_ptr<content::URLLoaderInterceptor> MakeTimeoutHttpsInterceptor() {
  return std::make_unique<content::URLLoaderInterceptor>(
      base::BindLambdaForTesting(
          [](content::URLLoaderInterceptor::RequestParams* params) {
            if (params->url_request.url.GetHost() != kTestHost) {
              return false;
            }
            if (params->url_request.url.SchemeIs(url::kHttpsScheme)) {
              network::URLLoaderCompletionStatus status;
              status.error_code = net::ERR_TIMED_OUT;
              params->client->OnComplete(status);
              return true;
            }
            content::URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
                "<html><body>HTTP OK</body></html>", params->client.get());
            return true;
          }));
}

class HttpsUpgradesAndroidBrowserTest : public AndroidBrowserTest {
 public:
  explicit HttpsUpgradesAndroidBrowserTest(
      bool enable_explicit_http_opt_out = true) {
    std::vector<base::test::FeatureRef> enabled = {
        features::kHttpsUpgrades, features::kHttpsFirstBalancedMode,
        features::kHttpsFirstBalancedModeAutoEnable,
        features::kHttpsUpgradesTypedSchemelessNavigationNoTimeoutFallback,
        security_interstitials::features::kHttpsFirstDialogUi};
    std::vector<base::test::FeatureRef> disabled = {
        features::kHttpsFirstModeV2ForEngagedSites,
        features::kHttpsFirstModeV2ForTypicallySecureUsers};
    if (enable_explicit_http_opt_out) {
      enabled.push_back(features::kHttpsUpgradesExplicitHttpOptOut);
    } else {
      disabled.push_back(features::kHttpsUpgradesExplicitHttpOptOut);
    }
    feature_list_.InitWithFeatures(enabled, disabled);
  }

  void SetUpOnMainThread() override {
    AndroidBrowserTest::SetUpOnMainThread();
    interceptor_ = MakeTimeoutHttpsInterceptor();
  }

  void TearDownOnMainThread() override {
    interceptor_.reset();
    AndroidBrowserTest::TearDownOnMainThread();
  }

 protected:
  content::WebContents* GetActiveWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  void LoadUrlFromOmnibox(const std::string& url) {
    content::WebContents* web_contents = GetActiveWebContents();
    ASSERT_TRUE(web_contents);
    TabModel* tab_model = TabModelList::GetTabModelForWebContents(web_contents);
    ASSERT_TRUE(tab_model);
    JNIEnv* env = jni_zero::AttachCurrentThread();
    OmniboxTestUtilsJni::loadUrlFromOmnibox(env, tab_model->GetJavaObject(),
                                            url);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<content::URLLoaderInterceptor> interceptor_;
};

// Typing an explicit http:// URL in the Android omnibox in Balanced mode skips
// HTTPS upgrades, commits over HTTP, and allowlists the host.
IN_PROC_BROWSER_TEST_F(HttpsUpgradesAndroidBrowserTest,
                       ExplicitHttpOmniboxNavigationNotUpgradedInBalancedMode) {
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  base::HistogramTester histograms;
  content::TestNavigationObserver observer(web_contents);
  LoadUrlFromOmnibox("http://timeout-https.com/");
  observer.Wait();

  EXPECT_TRUE(observer.last_navigation_succeeded());
  EXPECT_EQ(web_contents->GetLastCommittedURL(),
            GURL("http://timeout-https.com/"));

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  auto* state = static_cast<StatefulSSLHostStateDelegate*>(
      profile->GetSSLHostStateDelegate());
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->IsHttpAllowedForHost(
      kTestHost, web_contents->GetPrimaryMainFrame()->GetStoragePartition()));

  histograms.ExpectBucketCount(
      kNavigationRequestSecurityLevelHistogram,
      NavigationRequestSecurityLevel::kExplicitHttpScheme, 1);
  histograms.ExpectBucketCount(kNavigationRequestSecurityLevelHistogram,
                               NavigationRequestSecurityLevel::kUpgraded, 0);
  histograms.ExpectBucketCount(
      kNavigationRequestSecurityLevelHistogram,
      NavigationRequestSecurityLevel::kTypedSchemelessUpgraded, 0);
}

// In Strict HTTPS-First Mode, an explicit http:// URL is still upgraded, but
// must not be misclassified as typed-schemeless: a timeout falls back to the
// HTTP warning instead of failing with ERR_TIMED_OUT.
IN_PROC_BROWSER_TEST_F(
    HttpsUpgradesAndroidBrowserTest,
    ExplicitHttpOmniboxNavigationFallsBackToWarningInStrictMode) {
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  profile->GetPrefs()->SetBoolean(prefs::kHttpsOnlyModeEnabled, true);

  base::HistogramTester histograms;
  content::TestNavigationObserver observer(web_contents);
  LoadUrlFromOmnibox("http://timeout-https.com/");
  observer.Wait();

  EXPECT_FALSE(observer.last_navigation_succeeded());
  EXPECT_EQ(observer.last_net_error_code(), net::ERR_BLOCKED_BY_CLIENT);
  EXPECT_EQ(observer.last_navigation_url(), GURL("http://timeout-https.com/"));

  histograms.ExpectBucketCount(kNavigationRequestSecurityLevelHistogram,
                               NavigationRequestSecurityLevel::kUpgraded, 1);
  histograms.ExpectBucketCount(
      kNavigationRequestSecurityLevelHistogram,
      NavigationRequestSecurityLevel::kTypedSchemelessUpgraded, 0);
}

// Control: a schemeless omnibox URL in Balanced mode is still treated as
// typed-schemeless and fails with ERR_TIMED_OUT without falling back to HTTP.
IN_PROC_BROWSER_TEST_F(HttpsUpgradesAndroidBrowserTest,
                       SchemelessOmniboxNavigationTimesOutWithoutFallback) {
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  base::HistogramTester histograms;
  content::TestNavigationObserver observer(web_contents);
  LoadUrlFromOmnibox("timeout-https.com");
  observer.Wait();

  EXPECT_FALSE(observer.last_navigation_succeeded());
  EXPECT_EQ(observer.last_net_error_code(), net::ERR_TIMED_OUT);
  EXPECT_EQ(observer.last_navigation_url(), GURL("https://timeout-https.com/"));

  histograms.ExpectBucketCount(
      kNavigationRequestSecurityLevelHistogram,
      NavigationRequestSecurityLevel::kTypedSchemelessUpgraded, 1);
}

class HttpsUpgradesAndroidBrowserTestFlagDisabled
    : public HttpsUpgradesAndroidBrowserTest {
 public:
  HttpsUpgradesAndroidBrowserTestFlagDisabled()
      : HttpsUpgradesAndroidBrowserTest(
            /*enable_explicit_http_opt_out=*/false) {}
};

// When kHttpsUpgradesExplicitHttpOptOut is disabled, an explicit http://
// omnibox URL still upgrades to HTTPS, does not allowlist the host, and fails
// with ERR_TIMED_OUT without falling back to HTTP.
IN_PROC_BROWSER_TEST_F(HttpsUpgradesAndroidBrowserTestFlagDisabled,
                       ExplicitHttpOmniboxNavigationTimesOutWhenFlagDisabled) {
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  base::HistogramTester histograms;
  content::TestNavigationObserver observer(web_contents);
  LoadUrlFromOmnibox("http://timeout-https.com/");
  observer.Wait();

  EXPECT_FALSE(observer.last_navigation_succeeded());
  EXPECT_EQ(observer.last_net_error_code(), net::ERR_TIMED_OUT);
  EXPECT_EQ(observer.last_navigation_url(), GURL("https://timeout-https.com/"));

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  auto* state = static_cast<StatefulSSLHostStateDelegate*>(
      profile->GetSSLHostStateDelegate());
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->IsHttpAllowedForHost(
      kTestHost, web_contents->GetPrimaryMainFrame()->GetStoragePartition()));

  histograms.ExpectBucketCount(
      kNavigationRequestSecurityLevelHistogram,
      NavigationRequestSecurityLevel::kTypedSchemelessUpgraded, 1);
  histograms.ExpectBucketCount(
      kNavigationRequestSecurityLevelHistogram,
      NavigationRequestSecurityLevel::kExplicitHttpScheme, 0);
}

}  // namespace
