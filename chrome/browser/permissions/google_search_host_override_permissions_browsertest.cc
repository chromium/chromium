// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/google/core/common/search_host_override.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "url/gurl.h"

namespace {

constexpr char kOverrideHost[] = "alt.google.com";

// Enables the Google search host override only after a PRE_ test, like a user
// who gets the override in an existing profile, and serves a blank page for
// every request to the override host.
class GoogleSearchHostOverridePermissionsBrowserTest
    : public InProcessBrowserTest {
 public:
  GoogleSearchHostOverridePermissionsBrowserTest() {
    if (GetTestPreCount() == 0) {
      feature_list_.InitAndEnableFeatureWithParameters(
          google_util::kGoogleSearchHostOverride,
          {{google_util::kGoogleSearchHostOverrideHostname.name,
            kOverrideHost}});
    } else {
      feature_list_.InitAndDisableFeature(
          google_util::kGoogleSearchHostOverride);
    }
  }

  void SetUpOnMainThread() override {
    interceptor_ =
        std::make_unique<content::URLLoaderInterceptor>(base::BindRepeating(
            [](content::URLLoaderInterceptor::RequestParams* params) {
              if (params->url_request.url.host() != kOverrideHost) {
                return false;
              }
              content::URLLoaderInterceptor::WriteResponse(
                  "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
                  "<html></html>", params->client.get());
              return true;
            }));
  }

  void TearDownOnMainThread() override { interceptor_.reset(); }

  HostContentSettingsMap& settings_map() {
    return *HostContentSettingsMapFactory::GetForProfile(
        browser()->GetProfile());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<content::URLLoaderInterceptor> interceptor_;
};

// Blocks the microphone on www.google.com before the override is enabled.
IN_PROC_BROWSER_TEST_F(GoogleSearchHostOverridePermissionsBrowserTest,
                       PRE_KeepsGoogleBaseUrlPermissions) {
  const GURL google_url("https://www.google.com/");
  settings_map().SetContentSettingDefaultScope(
      google_url, google_url, ContentSettingsType::MEDIASTREAM_MIC,
      CONTENT_SETTING_BLOCK);
  const GURL override_url(base::StrCat({"https://", kOverrideHost, "/"}));
  EXPECT_EQ(CONTENT_SETTING_ASK, settings_map().GetContentSetting(
                                     override_url, override_url,
                                     ContentSettingsType::MEDIASTREAM_MIC));
}

// Checks that a Google Search page on the override host keeps the decisions
// the user made for www.google.com before the override was enabled.
IN_PROC_BROWSER_TEST_F(GoogleSearchHostOverridePermissionsBrowserTest,
                       KeepsGoogleBaseUrlPermissions) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(base::StrCat({"https://", kOverrideHost, "/search"}))));
  EXPECT_EQ("denied",
            content::EvalJs(chrome_test_utils::GetActiveWebContents(this),
                            "navigator.permissions.query({name: "
                            "'microphone'}).then(status => status.state)"));
}

}  // namespace
