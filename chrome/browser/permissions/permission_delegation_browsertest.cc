// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "net/dns/mock_host_resolver.h"
#include "services/device/public/cpp/test/scoped_geolocation_overrider.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include <string_view>

#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/browser/permission_settings_registry.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/contextual_tasks/public/features.h"
#include "components/google/core/common/search_host_override.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/guest_view/browser/guest_view_manager_delegate.h"
#include "components/guest_view/browser/test_guest_view_manager.h"
#include "content/public/test/test_frame_navigation_observer.h"
#include "content/public/test/url_loader_interceptor.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "url/origin.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "base/files/file_path.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "chrome/browser/extensions/component_loader.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/permissions/chrome_permissions_client.h"
#include "chrome/browser/plugins/plugin_utils.h"
#include "chrome/common/chrome_paths.h"
#include "components/google/core/common/google_util.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_features.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

class PermissionDelegationBrowserTest : public InProcessBrowserTest {
 public:
  PermissionDelegationBrowserTest()
      : geolocation_overrider_(
            std::make_unique<device::ScopedGeolocationOverrider>(0, 0)) {}

  PermissionDelegationBrowserTest(const PermissionDelegationBrowserTest&) =
      delete;
  PermissionDelegationBrowserTest& operator=(
      const PermissionDelegationBrowserTest&) = delete;

  ~PermissionDelegationBrowserTest() override = default;

  void SetUpOnMainThread() override {
    permissions::PermissionRequestManager* manager =
        permissions::PermissionRequestManager::FromWebContents(
            GetWebContents());
    mock_permission_prompt_factory_ =
        std::make_unique<permissions::MockPermissionPromptFactory>(manager);

    embedded_https_test_server().ServeFilesFromSourceDirectory(
        GetChromeTestDataDir());
    host_resolver()->AddRule("*", "127.0.0.1");
    content::SetupCrossSiteRedirector(&embedded_https_test_server());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void TearDownOnMainThread() override {
    mock_permission_prompt_factory_.reset();
  }

  permissions::MockPermissionPromptFactory* prompt_factory() {
    return mock_permission_prompt_factory_.get();
  }

  device::ScopedGeolocationOverrider* geolocation_overrider() {
    return geolocation_overrider_.get();
  }

  content::WebContents* GetWebContents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

 private:
  std::unique_ptr<permissions::MockPermissionPromptFactory>
      mock_permission_prompt_factory_;
  std::unique_ptr<device::ScopedGeolocationOverrider> geolocation_overrider_;
};

IN_PROC_BROWSER_TEST_F(PermissionDelegationBrowserTest, DelegatedToTwoFrames) {
  prompt_factory()->set_response_type(
      permissions::PermissionRequestManager::ACCEPT_ALL);

  // Main frame is on a.com, iframe 1 is on b.com and iframe 2 is on c.com.
  GURL main_frame_url =
      embedded_https_test_server().GetURL("a.com", "/two_iframes_blank.html");
  GURL iframe_url_1 =
      embedded_https_test_server().GetURL("b.com", "/simple.html");
  GURL iframe_url_2 =
      embedded_https_test_server().GetURL("c.com", "/simple.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame =
      GetWebContents()->GetPrimaryMainFrame();

  // Delegate permission to both frames.
  EXPECT_TRUE(content::ExecJs(
      main_frame,
      "document.getElementById('iframe1').allow = 'geolocation *';"));
  EXPECT_TRUE(content::ExecJs(
      main_frame,
      "document.getElementById('iframe2').allow = 'geolocation *';"));

  // Load the iframes.
  EXPECT_TRUE(
      content::NavigateIframeToURL(GetWebContents(), "iframe1", iframe_url_1));
  EXPECT_TRUE(
      content::NavigateIframeToURL(GetWebContents(), "iframe2", iframe_url_2));

  content::RenderFrameHost* frame_1 = content::FrameMatchingPredicate(
      GetWebContents()->GetPrimaryPage(),
      base::BindRepeating(&content::FrameMatchesName, "iframe1"));
  EXPECT_NE(nullptr, frame_1);
  content::RenderFrameHost* frame_2 = content::FrameMatchingPredicate(
      GetWebContents()->GetPrimaryPage(),
      base::BindRepeating(&content::FrameMatchesName, "iframe2"));
  EXPECT_NE(nullptr, frame_2);

  // Request permission from the first iframe.
  EXPECT_EQ(true, content::EvalJs(
                      frame_1,
                      "new Promise(resolve => {"
                      "  navigator.geolocation.getCurrentPosition(function(){ "
                      "    resolve(true); });"
                      "});"));

  // A prompt should have been shown with the top level origin rather than the
  // iframe origin.
  EXPECT_EQ(1, prompt_factory()->TotalRequestCount());
  EXPECT_TRUE(prompt_factory()->RequestOriginSeen(
      main_frame_url.DeprecatedGetOriginAsURL()));
  EXPECT_FALSE(prompt_factory()->RequestOriginSeen(
      iframe_url_1.DeprecatedGetOriginAsURL()));
  EXPECT_FALSE(prompt_factory()->RequestOriginSeen(
      iframe_url_2.DeprecatedGetOriginAsURL()));

  // Request permission from the second iframe. Because it was granted to the
  // top level frame, it should also be granted to this iframe and there should
  // be no prompt.
  EXPECT_EQ(true, content::EvalJs(
                      frame_2,
                      "new Promise(resolve => {"
                      "  navigator.geolocation.getCurrentPosition(function(){ "
                      "    resolve(true); });"
                      "});"));
  EXPECT_EQ(1, prompt_factory()->TotalRequestCount());

  // Request permission from the top level frame. It should already be granted
  // to this iframe and there should be no prompt.
  EXPECT_EQ(true, content::EvalJs(
                      main_frame,
                      "new Promise(resolve => {"
                      "  navigator.geolocation.getCurrentPosition(function(){ "
                      "    resolve(true); });"
                      "});"));
  EXPECT_EQ(1, prompt_factory()->TotalRequestCount());
}

IN_PROC_BROWSER_TEST_F(PermissionDelegationBrowserTest,
                       PanTiltZoomPermissionsPolicyDelegation) {
  // Main frame is on a.com, iframe 1 is on b.com without camera policy,
  // and iframe 2 is on c.com with camera policy.
  GURL main_frame_url =
      embedded_https_test_server().GetURL("a.com", "/two_iframes_blank.html");
  GURL iframe_url_1 =
      embedded_https_test_server().GetURL("b.com", "/simple.html");
  GURL iframe_url_2 =
      embedded_https_test_server().GetURL("c.com", "/simple.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame =
      GetWebContents()->GetPrimaryMainFrame();

  // iframe 1 has no camera permissions policy.
  // iframe 2 has camera permissions policy delegated to it.
  EXPECT_TRUE(content::ExecJs(
      main_frame, "document.getElementById('iframe2').allow = 'camera *';"));

  // Load the iframes.
  EXPECT_TRUE(
      content::NavigateIframeToURL(GetWebContents(), "iframe1", iframe_url_1));
  EXPECT_TRUE(
      content::NavigateIframeToURL(GetWebContents(), "iframe2", iframe_url_2));

  content::RenderFrameHost* frame_1 = content::FrameMatchingPredicate(
      GetWebContents()->GetPrimaryPage(),
      base::BindRepeating(&content::FrameMatchesName, "iframe1"));
  ASSERT_NE(nullptr, frame_1);
  content::RenderFrameHost* frame_2 = content::FrameMatchingPredicate(
      GetWebContents()->GetPrimaryPage(),
      base::BindRepeating(&content::FrameMatchesName, "iframe2"));
  ASSERT_NE(nullptr, frame_2);

  constexpr char kQueryPanTiltZoomScript[] =
      "navigator.permissions.query({name: 'camera', panTiltZoom: true})"
      "  .then(status => status.state);";

  // Subframe without 'camera' policy must return "denied".
  EXPECT_EQ("denied", content::EvalJs(frame_1, kQueryPanTiltZoomScript));

  // Subframe with 'camera' policy must return "prompt".
  EXPECT_EQ("prompt", content::EvalJs(frame_2, kQueryPanTiltZoomScript));
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)

class ContextualTasksPermissionDelegationBrowserTest
    : public PermissionDelegationBrowserTest {
 public:
  static constexpr char kRequestGeolocationScript[] =
      "new Promise(resolve => {"
      "  navigator.geolocation.getCurrentPosition("
      "    () => resolve(0),"
      "    (err) => resolve(err.code)"
      "  );"
      "});";

  ContextualTasksPermissionDelegationBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture});
  }

 protected:
  guest_view::TestGuestViewManager* GetGuestViewManager() {
    return guest_view_manager_factory_.GetOrCreateTestGuestViewManager(
        browser()->GetProfile(), extensions::ExtensionsAPIClient::Get()
                                     ->CreateGuestViewManagerDelegate());
  }

  void PreGrantGeolocation(const GURL& origin_url) {
    const ContentSettingsType geolocation_type =
        content_settings::GeolocationContentSettingsType();
    HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->SetPermissionSettingDefaultScope(
            origin_url, origin_url, geolocation_type,
            content_settings::PermissionSettingsRegistry::GetInstance()
                ->Get(geolocation_type)
                ->delegate()
                .ToPermissionSetting(CONTENT_SETTING_ALLOW));
  }

  guest_view::GuestViewBase* NavigateToContextualTasksAndGetGuest() {
    guest_view::TestGuestViewManager* guest_view_manager =
        GetGuestViewManager();
    EXPECT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL(chrome::kChromeUIContextualTasksURL)));
    guest_view::GuestViewBase* guest =
        guest_view_manager->WaitForSingleGuestViewCreated();
    if (!guest) {
      return nullptr;
    }
    EXPECT_TRUE(guest_view_manager->WaitUntilAttachedAndLoaded(guest));
    return guest;
  }

  guest_view::GuestViewBase* NavigateToContextualTasksWithDefaultGuest(
      GURL* out_default_ai_url) {
    GURL default_ai_url =
        contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
            browser()->GetProfile())
            ->GetDefaultAiPageUrl();
    if (out_default_ai_url) {
      *out_default_ai_url = default_ai_url;
    }

    // Intercept the default AI page load to prevent ERR_CONNECTION_REFUSED and
    // allow JavaScript to execute.
    content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
        [&](content::URLLoaderInterceptor::RequestParams* params) {
          if (params->url_request.url.host() == default_ai_url.host()) {
            content::URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
                "<html><body>Test Guest Page</body></html>",
                params->client.get());
            return true;
          }
          return false;
        }));

    return NavigateToContextualTasksAndGetGuest();
  }

  void NavigateGuestWebView(guest_view::GuestViewBase* guest, const GURL& url) {
    content::TestFrameNavigationObserver nav_observer(
        guest->GetGuestMainFrame());
    ASSERT_TRUE(content::ExecJs(
        GetWebContents()->GetPrimaryMainFrame(),
        content::JsReplace(
            "const app = document.querySelector('contextual-tasks-app');"
            "app.shadowRoot.querySelector('#threadFrame').src = $1;",
            url.spec())));
    nav_observer.Wait();
    ASSERT_EQ(url::Origin::Create(url),
              guest->GetGuestMainFrame()->GetLastCommittedOrigin());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  guest_view::TestGuestViewManagerFactory guest_view_manager_factory_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksPermissionDelegationBrowserTest,
                       RequestPermissionInWebView) {
  GURL default_ai_url;
  guest_view::GuestViewBase* guest =
      NavigateToContextualTasksWithDefaultGuest(&default_ai_url);
  ASSERT_TRUE(guest);

  // Trigger a geolocation permission request from the guest frame.
  prompt_factory()->set_response_type(
      permissions::PermissionRequestManager::ACCEPT_ALL);

  EXPECT_EQ(true, content::EvalJs(
                      guest->GetGuestMainFrame(),
                      "new Promise(resolve => {"
                      "  navigator.geolocation.getCurrentPosition(function(){ "
                      "    resolve(true); });"
                      "});"));

  // Verify that the permission request is shown with the canonicalized DSE
  // origin.
  EXPECT_EQ(1, prompt_factory()->TotalRequestCount());
  EXPECT_TRUE(prompt_factory()->RequestOriginSeen(
      default_ai_url.DeprecatedGetOriginAsURL()));
}

// Runs with and without the Google search host override, which moves the AI
// page and so the delegated DSE origin.
class ContextualTasksPermissionDelegationWatchPositionBrowserTest
    : public ContextualTasksPermissionDelegationBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ContextualTasksPermissionDelegationWatchPositionBrowserTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeatureWithParameters(
          google_util::kGoogleSearchHostOverride,
          {{google_util::kGoogleSearchHostOverrideHostname.name,
            "alt.google.com"}});
    } else {
      feature_list_.InitAndDisableFeature(
          google_util::kGoogleSearchHostOverride);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ContextualTasksPermissionDelegationWatchPositionBrowserTest,
    testing::Bool());

IN_PROC_BROWSER_TEST_P(
    ContextualTasksPermissionDelegationWatchPositionBrowserTest,
    WatchPositionRevocationFollowsDelegatedDseOrigin) {
  GURL default_ai_url;
  guest_view::GuestViewBase* guest =
      NavigateToContextualTasksWithDefaultGuest(&default_ai_url);
  ASSERT_TRUE(guest);
  const GURL dse_origin = default_ai_url.DeprecatedGetOriginAsURL();
  content::RenderFrameHost* guest_frame = guest->GetGuestMainFrame();

  prompt_factory()->set_response_type(
      permissions::PermissionRequestManager::ACCEPT_ALL);

  ASSERT_EQ("0,0", content::EvalJs(guest_frame, R"(
    new Promise((resolve, reject) => {
      window.positions = [];
      window.positionResolvers = [];
      window.watchErrorPromise = new Promise((resolveError) => {
        window.resolveWatchError = resolveError;
      });
      navigator.geolocation.watchPosition(
        (pos) => {
          const coord = `${pos.coords.latitude},${pos.coords.longitude}`;
          window.positions.push(coord);
          if (window.positions.length === 1) {
            resolve(coord);
          }
          while (window.positionResolvers.length > 0) {
            window.positionResolvers.shift()(coord);
          }
        },
        (err) => {
          window.resolveWatchError(err.code);
          if (window.positions.length === 0) {
            reject(`ERROR:${err.code}:${err.message}`);
          }
        });
    });
  )"));
  EXPECT_EQ(1, prompt_factory()->TotalRequestCount());
  EXPECT_TRUE(prompt_factory()->RequestOriginSeen(dse_origin));
  EXPECT_EQ(1u, geolocation_overrider()->GetGeolocationInstanceCount());

  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  const ContentSettingsType geo_type =
      content_settings::GeolocationContentSettingsType();
  auto to_setting = [geo_type](ContentSetting setting) {
    return content_settings::PermissionSettingsRegistry::GetInstance()
        ->Get(geo_type)
        ->delegate()
        .ToPermissionSetting(setting);
  };

  // Blocking the default GEOLOCATION setting while the delegated DSE origin
  // still has an explicit ALLOW grant must not falsely revoke the active watch.
  settings_map->SetDefaultPermissionSetting(geo_type,
                                            to_setting(CONTENT_SETTING_BLOCK));
  ASSERT_TRUE(content::ExecJs(guest_frame, R"(
    window.nextPosPromise = new Promise((resolve) => {
      window.positionResolvers.push(resolve);
    });
    undefined;
  )"));
  geolocation_overrider()->UpdateLocation(/*latitude=*/3.0, /*longitude=*/4.0);
  EXPECT_EQ("3,4", content::EvalJs(guest_frame, R"(
    Promise.race([
      window.nextPosPromise,
      window.watchErrorPromise.then((code) => `ERROR:${code}`),
    ])
  )"));
  EXPECT_EQ(1u, geolocation_overrider()->GetGeolocationInstanceCount());

  // Conversely, when the default setting is ALLOW and the delegated DSE origin
  // is explicitly set to BLOCK, the active watch must terminate immediately
  // with PERMISSION_DENIED (1).
  settings_map->SetDefaultPermissionSetting(geo_type,
                                            to_setting(CONTENT_SETTING_ALLOW));
  settings_map->SetPermissionSettingDefaultScope(
      dse_origin, dse_origin, geo_type, to_setting(CONTENT_SETTING_BLOCK));
  EXPECT_EQ(1, content::EvalJs(guest_frame, "window.watchErrorPromise"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetGeolocationInstanceCount() == 0u;
  }));

  geolocation_overrider()->UpdateLocation(/*latitude=*/5.0, /*longitude=*/6.0);
  EXPECT_EQ(2, content::EvalJs(guest_frame, "window.positions.length"));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPermissionDelegationBrowserTest,
                       NonMatchingOriginRequestDeniedInWebView) {
  GURL default_ai_url =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile())
          ->GetDefaultAiPageUrl();
  GURL external_url("https://example.com/test.html");
  GURL subdomain_url("https://sites.google.com/test.html");

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        const std::string_view host = params->url_request.url.host();
        if (host == default_ai_url.host() || host == external_url.host() ||
            host == subdomain_url.host()) {
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
              "<html><body>Guest Page</body></html>", params->client.get());
          return true;
        }
        return false;
      }));

  // Pre-grant geolocation to the DSE origin to verify untrusted guest origins
  // cannot silently inherit it.
  PreGrantGeolocation(default_ai_url);

  guest_view::GuestViewBase* guest = NavigateToContextualTasksAndGetGuest();
  ASSERT_TRUE(guest);

  prompt_factory()->set_response_type(
      permissions::PermissionRequestManager::ACCEPT_ALL);

  for (const GURL& disallowed_url : {external_url, subdomain_url}) {
    ASSERT_NO_FATAL_FAILURE(NavigateGuestWebView(guest, disallowed_url));

    // Error code 1 indicates PERMISSION_DENIED.
    EXPECT_EQ(1, content::EvalJs(guest->GetGuestMainFrame(),
                                 kRequestGeolocationScript))
        << "Expected geolocation denial for " << disallowed_url;
  }

  EXPECT_EQ(0, prompt_factory()->TotalRequestCount());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPermissionDelegationBrowserTest,
                       CrossOriginIframeRequestDeniedInWebView) {
  GURL default_ai_url =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile())
          ->GetDefaultAiPageUrl();
  GURL iframe_url("https://example.com/iframe.html");

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.host() == default_ai_url.host()) {
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
              "<html><body><iframe name=\"untrusted\" src=\"" +
                  iframe_url.spec() + "\"></iframe></body></html>",
              params->client.get());
          return true;
        }
        if (params->url_request.url == iframe_url) {
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
              "<html><body>Cross-origin iframe</body></html>",
              params->client.get());
          return true;
        }
        return false;
      }));

  // Pre-grant geolocation to the DSE origin to verify a cross-origin iframe
  // inside a trusted guest page cannot silently inherit it.
  PreGrantGeolocation(default_ai_url);

  guest_view::GuestViewBase* guest = NavigateToContextualTasksAndGetGuest();
  ASSERT_TRUE(guest);

  content::RenderFrameHost* iframe_rfh = content::FrameMatchingPredicate(
      guest->GetGuestMainFrame()->GetPage(),
      base::BindRepeating(&content::FrameMatchesName, "untrusted"));
  ASSERT_NE(nullptr, iframe_rfh);
  EXPECT_EQ(url::Origin::Create(iframe_url),
            iframe_rfh->GetLastCommittedOrigin());

  prompt_factory()->set_response_type(
      permissions::PermissionRequestManager::ACCEPT_ALL);

  // Error code 1 indicates PERMISSION_DENIED.
  EXPECT_EQ(1, content::EvalJs(iframe_rfh, kRequestGeolocationScript));
  EXPECT_EQ(0, prompt_factory()->TotalRequestCount());

  // The trusted guest main frame itself should still succeed.
  EXPECT_EQ(0, content::EvalJs(guest->GetGuestMainFrame(),
                               kRequestGeolocationScript));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksPermissionDelegationBrowserTest,
    UntrustedGuestEmbeddingGoogleIframeRequestDeniedInWebView) {
  GURL default_ai_url =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile())
          ->GetDefaultAiPageUrl();
  GURL untrusted_host_url("https://example.com/host.html");
  GURL google_iframe_url =
      default_ai_url.DeprecatedGetOriginAsURL().Resolve("/iframe.html");

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        const GURL& url = params->url_request.url;
        if (url.host() == untrusted_host_url.host() &&
            url.path() == untrusted_host_url.path()) {
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
              "<html><body><iframe name=\"google_frame\" allow=\"geolocation\" "
              "src=\"" +
                  google_iframe_url.spec() + "\"></iframe></body></html>",
              params->client.get());
          return true;
        }
        if (url.host() == google_iframe_url.host() &&
            url.path() == google_iframe_url.path()) {
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
              "<html><body>Google iframe</body></html>", params->client.get());
          return true;
        }
        if (url.host() == default_ai_url.host()) {
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
              "<html><body>Initial Guest Page</body></html>",
              params->client.get());
          return true;
        }
        return false;
      }));

  PreGrantGeolocation(default_ai_url);

  guest_view::GuestViewBase* guest = NavigateToContextualTasksAndGetGuest();
  ASSERT_TRUE(guest);

  ASSERT_NO_FATAL_FAILURE(NavigateGuestWebView(guest, untrusted_host_url));

  content::RenderFrameHost* google_iframe_rfh = content::FrameMatchingPredicate(
      guest->GetGuestMainFrame()->GetPage(),
      base::BindRepeating(&content::FrameMatchesName, "google_frame"));
  ASSERT_NE(nullptr, google_iframe_rfh);
  EXPECT_EQ(url::Origin::Create(google_iframe_url),
            google_iframe_rfh->GetLastCommittedOrigin());

  prompt_factory()->set_response_type(
      permissions::PermissionRequestManager::ACCEPT_ALL);

  // Even though the iframe itself is on the Google origin, the guest main frame
  // is untrusted, so geolocation must be denied.
  EXPECT_EQ(1, content::EvalJs(google_iframe_rfh, kRequestGeolocationScript));
  EXPECT_EQ(0, prompt_factory()->TotalRequestCount());
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#if BUILDFLAG(ENABLE_EXTENSIONS)

namespace {

content::RenderFrameHost* FindMimeHandlerExtensionFrame(
    content::WebContents* web_contents) {
  auto* manager =
      extensions::mime_handler::MimeHandlerStreamManager::FromWebContents(
          web_contents);
  if (!manager) {
    return nullptr;
  }
  content::RenderFrameHost* extension_frame = nullptr;
  web_contents->GetPrimaryMainFrame()->ForEachRenderFrameHostWithAction(
      [&](content::RenderFrameHost* rfh) {
        if (manager->IsExtensionHost(rfh)) {
          extension_frame = rfh;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }
        return content::RenderFrameHost::FrameIterationAction::kContinue;
      });
  return extension_frame;
}

}  // namespace

class MimeHandlerPermissionEmbeddingBrowserTest
    : public extensions::ExtensionApiTest {
 public:
  MimeHandlerPermissionEmbeddingBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{extensions_features::kApiMimeHandler},
        /*disabled_features=*/{});
  }

 protected:
  void SetUpOnMainThread() override {
    extensions::ExtensionApiTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    const base::FilePath chrome_test_data =
        base::PathService::CheckedGet(chrome::DIR_TEST_DATA);
    embedded_test_server()->ServeFilesFromDirectory(
        chrome_test_data.AppendASCII("pdf"));
    embedded_test_server()->ServeFilesFromDirectory(chrome_test_data);
    ASSERT_TRUE(StartEmbeddedTestServer());
    // The "embeddable" variant declares `can_embed: true` so an
    // iframe-embedded PDF in `OuterFrameRequesterDoesNotInheritExtensionOrigin`
    // is intercepted by this generic handler rather than falling back to the
    // built-in PDF viewer.
    const extensions::Extension* extension =
        LoadExtension(test_data_dir_.AppendASCII("generic_mime_handler")
                          .AppendASCII("embeddable"));
    ASSERT_TRUE(extension);
    const GURL pdf_url = embedded_test_server()->GetURL("/test.pdf");
    ASSERT_EQ(extension->id(), PluginUtils::GetExtensionIdForMimeType(
                                   browser()->GetProfile(), pdf_url,
                                   "application/pdf", /*embedded=*/true))
        << "embeddable variant must be the chosen handler for embedded "
           "application/pdf; check `can_embed` in its manifest";
  }

  content::RenderFrameHost* NavigateToPdfAndGetExtensionFrame(
      const GURL& pdf_url) {
    EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), pdf_url));
    content::WebContents* web_contents = GetActiveWebContents();
    EXPECT_TRUE(content::WaitForLoadStop(web_contents));
    return FindMimeHandlerExtensionFrame(web_contents);
  }

  content::WebContents* GetActiveWebContents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(MimeHandlerPermissionEmbeddingBrowserTest,
                       ExtensionFrameOverride) {
  const GURL pdf_url = embedded_test_server()->GetURL("a.com", "/test.pdf");
  content::RenderFrameHost* extension_frame =
      NavigateToPdfAndGetExtensionFrame(pdf_url);
  ASSERT_TRUE(extension_frame);

  const GURL extension_origin =
      extension_frame->GetLastCommittedOrigin().GetURL();
  std::optional<GURL> embedding_origin_override =
      ChromePermissionsClient::GetInstance()->GetEmbeddingOriginOverride(
          extension_origin, extension_frame);

  ASSERT_TRUE(embedding_origin_override.has_value());
  EXPECT_EQ(extension_origin, *embedding_origin_override);
}

IN_PROC_BROWSER_TEST_F(MimeHandlerPermissionEmbeddingBrowserTest,
                       ChildFrameOverride) {
  const GURL pdf_url = embedded_test_server()->GetURL("a.com", "/test.pdf");
  content::RenderFrameHost* extension_frame =
      NavigateToPdfAndGetExtensionFrame(pdf_url);
  ASSERT_TRUE(extension_frame);

  // Inject a cross-origin iframe inside the extension frame. The
  // override must still resolve to the extension origin for permission
  // requests originating from this child.
  const GURL child_url = embedded_test_server()->GetURL("b.com", "/empty.html");
  ASSERT_TRUE(content::ExecJs(
      extension_frame,
      content::JsReplace("var f = document.createElement('iframe');"
                         "f.src = $1;"
                         "document.body.appendChild(f);",
                         child_url)));
  ASSERT_TRUE(content::WaitForLoadStop(GetActiveWebContents()));

  content::RenderFrameHost* child_frame =
      content::ChildFrameAt(extension_frame, 0);
  ASSERT_TRUE(child_frame);
  ASSERT_NE(extensions::kExtensionScheme,
            child_frame->GetLastCommittedOrigin().scheme());

  const GURL extension_origin =
      extension_frame->GetLastCommittedOrigin().GetURL();
  const GURL child_origin = child_frame->GetLastCommittedOrigin().GetURL();
  std::optional<GURL> embedding_origin_override =
      ChromePermissionsClient::GetInstance()->GetEmbeddingOriginOverride(
          child_origin, child_frame);

  ASSERT_TRUE(embedding_origin_override.has_value());
  EXPECT_EQ(extension_origin, *embedding_origin_override);
}

// Regression test for crbug.com/495538206: when a non-extension
// top-level page embeds a PDF in a child iframe, a permission request
// from the top-level origin must NOT be re-keyed to the MIME handler
// extension origin. Otherwise an evil.com page that embeds an
// invisible PDF could have its own getUserMedia() prompt attributed
// to the extension and persisted against the extension's content
// settings.
IN_PROC_BROWSER_TEST_F(MimeHandlerPermissionEmbeddingBrowserTest,
                       OuterFrameRequesterDoesNotInheritExtensionOrigin) {
  // /pdf/test-iframe.html is a top-level HTML page on a.com that loads
  // <iframe src="test-bookmarks.pdf">. The PDF is intercepted by the
  // MIME handler extension and renders as an OOPIF inside the iframe;
  // the top-level RFH is a.com and is NOT a descendant of the
  // extension OOPIF.
  const GURL outer_url =
      embedded_test_server()->GetURL("a.com", "/pdf/test-iframe.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), outer_url));
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));

  // WaitForLoadStop can return before the inner PDF stream has been
  // intercepted and the extension OOPIF established. Poll until the
  // extension OOPIF appears, otherwise the test below would pass
  // vacuously against the buggy implementation.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return FindMimeHandlerExtensionFrame(web_contents) != nullptr; }));

  const GURL outer_origin = outer_url.DeprecatedGetOriginAsURL();
  std::optional<GURL> embedding_origin_override =
      ChromePermissionsClient::GetInstance()->GetEmbeddingOriginOverride(
          outer_origin, web_contents->GetPrimaryMainFrame());

  EXPECT_FALSE(embedding_origin_override.has_value())
      << "got override " << embedding_origin_override.value_or(GURL());
}

class ContextualTasksExtensionPermissionDelegationBrowserTest
    : public PermissionDelegationBrowserTest {
 public:
  ContextualTasksExtensionPermissionDelegationBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksRearchitecture,
         extensions_features::kApiContextualTasksPrivate},
        {});
    extensions::ComponentLoader::EnableBackgroundExtensionsForTesting();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionPermissionDelegationBrowserTest,
                       GetCanonicalOriginOverride) {
  GURL contextual_tasks_ext_url(base::StrCat(
      {extensions::kExtensionScheme, "://",
       extension_misc::kContextualTasksExtensionId, "/input_plate.html"}));
  GURL google_search_url("https://www.google.com/search?q=test");
  GURL contextual_tasks_webui_url(chrome::kChromeUIContextualTasksURL);

  // Contextual tasks extension embedded in Google Search -> Delegates to
  // embedding origin (returns nullopt):
  EXPECT_EQ(ChromePermissionsClient::GetInstance()->GetCanonicalOriginOverride(
                *browser()->GetProfile(), contextual_tasks_ext_url,
                google_search_url),
            std::nullopt);

  // Contextual tasks extension embedded in Contextual Tasks WebUI ->
  // Overridden to DSE (Google) origin:
  std::optional<GURL> webui_override =
      ChromePermissionsClient::GetInstance()->GetCanonicalOriginOverride(
          *browser()->GetProfile(), contextual_tasks_ext_url,
          contextual_tasks_webui_url);
  ASSERT_TRUE(webui_override.has_value());
  EXPECT_EQ(*webui_override, google_util::ApplyGoogleSearchHostOverride(
                                 GURL("https://www.google.com/")));
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)
