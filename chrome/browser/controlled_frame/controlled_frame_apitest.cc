// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/task/current_thread.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/controlled_frame/controlled_frame_test_base.h"
#include "chrome/browser/extensions/browsertest_util.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/menu_manager.h"
#include "chrome/browser/extensions/service_worker_apitest.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/embedder_support/user_agent_utils.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/service_worker_running_info.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_exposed_isolation_level.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_transport_simple_test_server.h"
#include "extensions/browser/api/web_request/extension_web_request_event_router.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/browser/service_worker/service_worker_test_utils.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/install_default_websocket_handlers.h"
#include "net/test/test_data_directory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"

using testing::HasSubstr;
using testing::Not;

namespace controlled_frame {

namespace {

constexpr char kWebRequestOnBeforeRequestEventName[] =
    "webViewInternal.onBeforeRequest";
constexpr char kWebRequestOnAuthRequiredEventName[] =
    "webViewInternal.onAuthRequired";
constexpr char kEvalSuccessStr[] = "SUCCESS";
constexpr char kExpectedPropertiesJsonPath[] =
    "controlled_frame/resources/expected_properties.json";
constexpr char kMangleJsPath[] = "controlled_frame/resources/mangle.js";

std::string ReadTestDataFile(const std::string& test_data_relative_path) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath test_data_dir;
  CHECK(base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir));
  base::FilePath expected_properties_json_path =
      test_data_dir.AppendASCII(test_data_relative_path);
  std::string file_contents;
  CHECK(base::ReadFileToString(expected_properties_json_path, &file_contents));
  return file_contents;
}

const content::EvalJsResult SetBackgroundColorToWhite(
    extensions::WebViewGuest* guest) {
  return content::EvalJs(guest->GetGuestMainFrame(), R"(
    (function() {
      document.body.style.backgroundColor = 'white';
      return 'SUCCESS';
    })();
  )");
}

const content::EvalJsResult ExecuteScriptRedBackgroundCode(
    content::RenderFrameHost* app_frame) {
  return content::EvalJs(app_frame, R"(
    (async function() {
      const frame = document.getElementsByTagName('controlledframe')[0];
      if (!frame || !frame.request) {
        return 'FAIL';
      }
      await frame.executeScript(
        {code: "document.body.style.backgroundColor = 'red';"});
      return 'SUCCESS';
    })();
  )");
}

const content::EvalJsResult ExecuteScriptRedBackgroundFile(
    content::RenderFrameHost* app_frame) {
  return content::EvalJs(app_frame, R"(
    (async function() {
      const frame = document.getElementsByTagName('controlledframe')[0];
      if (!frame || !frame.request) {
        return 'FAIL';
      }
      await frame.executeScript({file: "/execute_script.input.js"});
      return 'SUCCESS';
    })();
  )");
}

const content::EvalJsResult VerifyBackgroundColorIsRed(
    extensions::WebViewGuest* guest) {
  return content::EvalJs(guest->GetGuestMainFrame(), R"(
    (function() {
      if (document.body.style.backgroundColor === 'red') {
        return 'SUCCESS';
      } else {
        return 'FAIL';
      }
    })();
  )");
}

const content::EvalJsResult ExecuteScriptRequestFullScreen(
    content::RenderFrameHost* app_frame) {
  app_frame->GetView()->SetHasFocusForTesting(true);
  return content::EvalJs(app_frame, R"(
    (async function() {
      const frame = document.getElementsByTagName('controlledframe')[0];
      if (!frame || !frame.request) {
        return 'FAIL';
      }

      frame.addEventListener('permissionrequest', function(e) {
        if(e.permission === 'fullscreen') {
          e.request.allow();
        } else {
          e.request.deny();
        }
      });

      await frame.executeScript(
      {code: "document.documentElement.requestFullscreen();"});
      return 'SUCCESS';
    })();
  )");
}

// requestFullscreen() resolves asynchronously, so wait for the fullscreen
// change if it hasn't happened yet.
const content::EvalJsResult WaitForFullscreen(extensions::WebViewGuest* guest) {
  return content::EvalJs(guest->GetGuestMainFrame(), R"(
    new Promise(resolve => {
      if (document.fullscreenElement !== null) {
        resolve('SUCCESS');
        return;
      }
      document.addEventListener('fullscreenchange', () => {
        resolve(document.fullscreenElement !== null ? 'SUCCESS' : 'FAIL');
      }, {once: true});
      document.addEventListener('fullscreenerror', () => resolve('FAIL'),
                                {once: true});
    });
  )");
}
// TODO(odejesush): Add tests for the rest of the Promise API methods.
const char* kControlledFramePromiseApiMethods[]{"back", "forward", "go"};

}  // namespace

class ControlledFrameApiTest : public ControlledFrameTestBase {
 protected:
  ControlledFrameApiTest()
      : ControlledFrameTestBase(
            /*channel=*/version_info::Channel::STABLE,
            /*feature_setting=*/FeatureSetting::ENABLED,
            /*flag_setting=*/FlagSetting::CONTROLLED_FRAME) {}

  ControlledFrameApiTest(const version_info::Channel& channel,
                         const FeatureSetting& feature_setting,
                         const FlagSetting& flag_setting)
      : ControlledFrameTestBase(channel, feature_setting, flag_setting) {}

  testing::AssertionResult SetUseMangledJs(content::RenderFrameHost* frame) {
    std::string mangle_js = ReadTestDataFile(kMangleJsPath);
    if (mangle_js.length() == 0u) {
      return testing::AssertionFailure() << "No mangle.js code found";
    }
    return ExecJs(frame, mangle_js);
  }

 public:
  void SetUpOnMainThread() override {
    embedded_https_test_server().ServeFilesFromSourceDirectory(
        GetChromeTestDataDir().AppendASCII("web_apps/simple_isolated_app"));
    ControlledFrameTestBase::SetUpOnMainThread();
  }

  // Tests WebRequest.SecurityInfo.
  // It is a very high level test, that only checks that new
  // WebRequestInterceptorOptions are respected and
  // SecurityInfo is returned in correct data format.
  // Tests that check more cases comprehensively are located in
  // chrome/browser/extensions/api/web_request/web_request_apitest.cc.
  void RunWebRequestSecurityInfoTest(bool raw_der) {
    const web_app::IsolatedWebAppUrlInfo url_info =
        CreateAndInstallEmptyApp(web_app::ManifestBuilder());
    content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

    const GURL& kOriginalControlledFrameUrl =
        embedded_https_test_server().GetURL("/index.html");
    ASSERT_TRUE(CreateControlledFrame(app_frame, kOriginalControlledFrameUrl));

    std::string script = R"(
        new Promise((resolve, reject) => {
          const frame = document.getElementsByTagName('controlledframe')[0];
          if (!frame || !frame.request) {
            return reject('controlled frame element is not found');
          }

          const requestUrl = $1;
          const useRawDer = $2;

          frame.request.createWebRequestInterceptor({
            urlPatterns: [requestUrl],
            securityInfo: true,
            securityInfoRawDer: useRawDer
          }).addEventListener('headersreceived', (details) => {
            if (!('securityInfo' in details)) {
              return reject('securityInfo must be present');
            }
            // It is fine if for some reason the connection is not trusted by chrome.
            if (details.securityInfo.state in ['secure', 'broken']) {
              return reject('state must be secure or broken, but was ' + details.securityInfo.state);
            }
            if (details.securityInfo.certificates.length == 0) {
              return reject('certificates must be present');
            }
            if (!('sha256' in details.securityInfo.certificates[0].fingerprint)) {
              return reject('sha256 must be present');
            }

            if (useRawDer) {
              if (!('rawDER' in details.securityInfo.certificates[0])) {
                return reject('rawDER must be present');
              }
            } else {
              if ('rawDER' in details.securityInfo.certificates[0]) {
                return reject('rawDER must NOT be present');
              }
            }

            resolve(true);
          });

          frame.src = requestUrl;
        });
      )";

    EXPECT_EQ(true, content::EvalJs(
                        app_frame,
                        content::JsReplace(
                            std::move(script),
                            embedded_https_test_server().GetURL("/simple.html"),
                            raw_der)));
  }
};

// This test checks if the Controlled Frame is able to intercept URL navigation
// requests.
IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, URLLoaderIsProxied) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  const GURL& kOriginalControlledFrameUrl =
      embedded_https_test_server().GetURL("/index.html");
  ASSERT_TRUE(CreateControlledFrame(app_frame, kOriginalControlledFrameUrl));

  auto* web_request_event_router =
      extensions::WebRequestEventRouter::Get(profile());
  EXPECT_EQ(0u, web_request_event_router->GetListenerCountForTesting(
                    profile(), kWebRequestOnBeforeRequestEventName));

  const std::string& kServerHostPort =
      embedded_https_test_server().host_port_pair().ToString();
  EXPECT_EQ("SUCCESS",
            content::EvalJs(app_frame, content::JsReplace(R"(
    (function() {
      const frame = document.getElementsByTagName('controlledframe')[0];
      if (!frame || !frame.request) {
        return 'FAIL: frame or frame.request is undefined';
      }
      frame.request.createWebRequestInterceptor({
        urlPatterns: ['*://*/*'],
        resourceTypes: ['main-frame'],
        blocking: true,
      }).addEventListener('beforerequest', (e) => {
        if (e.request.url.endsWith('cancel.html')) {
          e.preventDefault();
        }
        if (e.request.url.endsWith('redirect.html')) {
          e.redirect('https://' + $1 + '/controlled_frame_redirect_target.html');
        }
      });
      return 'SUCCESS';
    })();
  )",
                                                          kServerHostPort)));
  EXPECT_EQ(1u, web_request_event_router->GetListenerCountForTesting(
                    profile(), kWebRequestOnBeforeRequestEventName));

  auto* web_view_guest = GetWebViewGuest(app_frame);
  content::WebContents* guest_web_contents = web_view_guest->web_contents();

  // Check that navigations can be cancelled.
  {
    content::TestNavigationObserver navigation_observer(
        guest_web_contents, net::Error::ERR_BLOCKED_BY_CLIENT,
        content::MessageLoopRunner::QuitMode::IMMEDIATE,
        /*ignore_uncommitted_navigations=*/false);
    web_view_guest->NavigateGuest(embedded_https_test_server()
                                      .GetURL("/controlled_frame_cancel.html")
                                      .spec(),
                                  /*navigation_handle_callback=*/{},
                                  /*force_navigation=*/false);
    navigation_observer.WaitForNavigationFinished();
    EXPECT_EQ(net::Error::ERR_BLOCKED_BY_CLIENT,
              navigation_observer.last_net_error_code());
    EXPECT_EQ(kOriginalControlledFrameUrl,
              web_view_guest->GetGuestMainFrame()->GetLastCommittedURL());
    EXPECT_FALSE(navigation_observer.last_navigation_succeeded());
  }

  // Check that navigations can be redirected.
  {
    content::TestNavigationObserver navigation_observer(
        guest_web_contents, /*expected_number_of_navigations=*/1u);
    web_view_guest->NavigateGuest(embedded_https_test_server()
                                      .GetURL("/controlled_frame_redirect.html")
                                      .spec(),
                                  /*navigation_handle_callback=*/{},
                                  /*force_navigation=*/false);
    navigation_observer.WaitForNavigationFinished();
    EXPECT_EQ(embedded_https_test_server().GetURL(
                  "/controlled_frame_redirect_target.html"),
              web_view_guest->GetGuestMainFrame()->GetLastCommittedURL());
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  }

  // Check that navigations can succeed.
  {
    content::TestNavigationObserver navigation_observer(
        guest_web_contents, /*expected_number_of_navigations=*/1u);
    const GURL& kControlledFrameSuccessUrl =
        embedded_https_test_server().GetURL("/controlled_frame_success.html");
    web_view_guest->NavigateGuest(kControlledFrameSuccessUrl.spec(),
                                  /*navigation_handle_callback=*/{},
                                  /*force_navigation=*/false);
    navigation_observer.WaitForNavigationFinished();
    EXPECT_EQ(kControlledFrameSuccessUrl,
              web_view_guest->GetGuestMainFrame()->GetLastCommittedURL());
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  }
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, AuthRequestIsProxied) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));

  auto* web_request_event_router =
      extensions::WebRequestEventRouter::Get(profile());
  EXPECT_EQ(0u, web_request_event_router->GetListenerCountForTesting(
                    profile(), kWebRequestOnAuthRequiredEventName));

  EXPECT_EQ(true, content::EvalJs(app_frame, R"(
    (function() {
      const frame = document.getElementsByTagName('controlledframe')[0];
      if (!frame || !frame.request) {
        return false;
      }

      const expectedUsername = 'test';
      const expectedPassword = 'pass';
      frame.request.createWebRequestInterceptor({
        urlPatterns: [`https://*/auth-basic*`],
        blocking: true,
      }).addEventListener('authrequired', (e) => {
        e.setCredentials({
          username: expectedUsername,
          password: expectedPassword
        });
      });
      return true;
    })();
  )"));
  EXPECT_EQ(1u, web_request_event_router->GetListenerCountForTesting(
                    profile(), kWebRequestOnAuthRequiredEventName));

  auto* web_view_guest = GetWebViewGuest(app_frame);
  content::WebContents* guest_web_contents = web_view_guest->web_contents();

  // Check that the injecting the credentials through WebRequest produces a
  // successful navigation.
  {
    content::TestNavigationObserver navigation_observer(
        guest_web_contents,
        /*expected_number_of_navigations=*/1u);
    const GURL& kAuthBasicUrl =
        embedded_https_test_server().GetURL("/auth-basic?password=pass");
    web_view_guest->NavigateGuest(kAuthBasicUrl.spec(),
                                  /*navigation_handle_callback=*/{},
                                  /*force_navigation=*/false);
    navigation_observer.WaitForNavigationFinished();
    EXPECT_EQ(kAuthBasicUrl,
              web_view_guest->GetGuestMainFrame()->GetLastCommittedURL());
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  }

  // Check that the injecting the wrong credentials through WebRequest produces
  // an error.
  {
    content::TestNavigationObserver navigation_observer(
        guest_web_contents,
        /*expected_number_of_navigations=*/1u);
    const GURL& kAuthBasicUrl =
        embedded_https_test_server().GetURL("/auth-basic?password=badpass");
    web_view_guest->NavigateGuest(kAuthBasicUrl.spec(),
                                  /*navigation_handle_callback=*/{},
                                  /*force_navigation=*/false);
    navigation_observer.WaitForNavigationFinished();
    EXPECT_EQ(kAuthBasicUrl,
              web_view_guest->GetGuestMainFrame()->GetLastCommittedURL());
    // The auth request fails but keeps retrying until this error is produced.
    // TODO(crbug.com/40942953): The error produced here should be
    // authentication related.
    EXPECT_EQ(net::Error::ERR_TOO_MANY_RETRIES,
              navigation_observer.last_net_error_code());
    EXPECT_FALSE(navigation_observer.last_navigation_succeeded());
  }
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, ExecuteScript) {
  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
      web_app::IsolatedWebAppBuilder(
          web_app::ManifestBuilder().AddPermissionsPolicy(
              network::mojom::PermissionsPolicyFeature::kControlledFrame,
              /*self=*/true,
              /*origins=*/{}))
          .AddHtml("/execute_script.input.js",
                   "document.body.style.backgroundColor = 'red';")
          .BuildBundle();
  app->TrustSigningKey();
  ASSERT_OK_AND_ASSIGN(web_app::IsolatedWebAppUrlInfo url_info,
                       app->Install(profile()));
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));

  auto* web_view_guest = GetWebViewGuest(app_frame);

  // Verify that executeScript() using JS code can change the background color.
  EXPECT_EQ(kEvalSuccessStr, SetBackgroundColorToWhite(web_view_guest));
  EXPECT_EQ(kEvalSuccessStr, ExecuteScriptRedBackgroundCode(app_frame));
  EXPECT_EQ(kEvalSuccessStr, VerifyBackgroundColorIsRed(web_view_guest));

  // Verify that executeScript() using a JS file changes the background color.
  EXPECT_EQ(kEvalSuccessStr, SetBackgroundColorToWhite(web_view_guest));
  EXPECT_EQ(kEvalSuccessStr, ExecuteScriptRedBackgroundFile(app_frame));
  EXPECT_EQ(kEvalSuccessStr, VerifyBackgroundColorIsRed(web_view_guest));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest,
                       CaptureVisibleRegionDisabledByPolicy) {
  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
      web_app::IsolatedWebAppBuilder(
          web_app::ManifestBuilder().AddPermissionsPolicy(
              network::mojom::PermissionsPolicyFeature::kControlledFrame,
              /*self=*/true,
              /*origins=*/{}))
          .BuildBundle();
  app->TrustSigningKey();
  ASSERT_OK_AND_ASSIGN(web_app::IsolatedWebAppUrlInfo url_info,
                       app->Install(profile()));
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));

  profile()->GetPrefs()->SetBoolean(policy::policy_prefs::kDisableScreenshots,
                                    true);

  const std::string script = R"(
    (async function() {
      const frame = document.getElementsByTagName('controlledframe')[0];
      if (!frame || !frame.request) {
        return 'NO_FRAME';
      }
      try {
        await frame.captureVisibleRegion();
        return 'UNEXPECTED_SUCCESS';
      } catch (err) {
        return err.message ? err.message : String(err);
      }
    })();
  )";

  EXPECT_EQ("Failed to capture webview: screenshot has been disabled",
            content::EvalJs(app_frame, script));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, EnterFullScreenControlledFrame) {
  const GURL embed_url = embedded_https_test_server().GetURL("/index.html");
  const url::Origin embed_origin = url::Origin::Create(embed_url);

  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
      web_app::IsolatedWebAppBuilder(
          web_app::ManifestBuilder()
              .AddPermissionsPolicy(
                  network::mojom::PermissionsPolicyFeature::kControlledFrame,
                  /*self=*/true, /*origins=*/{})
              .AddPermissionsPolicyWildcard(
                  network::mojom::PermissionsPolicyFeature::kFullscreen))
          .BuildBundle();
  app->TrustSigningKey();

  ASSERT_OK_AND_ASSIGN(web_app::IsolatedWebAppUrlInfo url_info,
                       app->Install(profile()));
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));

  auto* web_view_guest = GetWebViewGuest(app_frame);

  EXPECT_EQ(kEvalSuccessStr, ExecuteScriptRequestFullScreen(app_frame));
  EXPECT_EQ(kEvalSuccessStr, WaitForFullscreen(web_view_guest));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, DisabledInDataIframe) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  GURL https_url = embedded_https_test_server().GetURL("/index.html");
  ASSERT_TRUE(CreateControlledFrame(app_frame, https_url));

  ASSERT_TRUE(ExecJs(app_frame, R"(
      const src = '<!DOCTYPE html><p>data: URL</p>';
      const url = `data:text/html;base64,${btoa(src)}`;
      new Promise(resolve => {
        const f = document.createElement('iframe');
        f.src = url;
        f.addEventListener('load', resolve);
        document.body.appendChild(f);
      });
  )"));
  content::RenderFrameHost* iframe = ChildFrameAt(app_frame, 1);
  ASSERT_NE(iframe, nullptr);

  ASSERT_FALSE(CreateControlledFrame(iframe, https_url));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, DisabledInSandboxedIframe) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  GURL https_url = embedded_https_test_server().GetURL("/index.html");
  ASSERT_TRUE(CreateControlledFrame(app_frame, https_url));

  ASSERT_TRUE(
      ExecJs(app_frame, content::JsReplace(R"(
      new Promise(resolve => {
        const f = document.createElement('iframe');
        f.src = $1;
        f.sandbox = 'allow-scripts';  // for EvalJs
        f.addEventListener('load', resolve);
        document.body.appendChild(f);
      });
  )",
                                           url_info.origin().Serialize())));
  content::RenderFrameHost* iframe = ChildFrameAt(app_frame, 1);
  ASSERT_NE(iframe, nullptr);

  EXPECT_EQ(content::WebExposedIsolationLevel::kNotIsolated,
            iframe->GetWebExposedIsolationLevel());
  EXPECT_EQ(false, EvalJs(iframe, "window.crossOriginIsolated"));
  EXPECT_EQ("null", EvalJs(iframe, "window.origin"));

  ASSERT_FALSE(CreateControlledFrame(iframe, https_url));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, DisabledInSrcdocIframe) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(ExecJs(app_frame, R"(
      const noopPolicy = trustedTypes.createPolicy("policy", {
        createHTML: (string) => string,
      });
      new Promise(resolve => {
        const f = document.createElement('iframe');
        f.srcdoc = noopPolicy.createHTML('<!DOCTYPE html><p>srcdoc iframe</p>');
        f.addEventListener('load', resolve);
        document.body.appendChild(f);
      });
  )"));
  content::RenderFrameHost* iframe = ChildFrameAt(app_frame, 0);
  ASSERT_NE(iframe, nullptr);

  // Despite srcdoc iframes being same-origin, creating the <controlledframe>
  // fails because AvailabilityCheck looks at the frame's scheme as well as
  // its isolation level. No other IsolatedContext API does this, but it makes
  // sense for <controlledframe> because it's not a purely JS-based API that
  // will be blocked through CSP.
  ASSERT_FALSE(CreateControlledFrame(
      iframe, embedded_https_test_server().GetURL("/index.html")));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, DisabledInBlobIframe) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(ExecJs(app_frame, R"(
      const blob = new Blob(['<!DOCTYPE html><p>blob html page</p>'], {
        type: 'text/html'
      });
      const url = URL.createObjectURL(blob);
      new Promise(resolve => {
        const f = document.createElement('iframe');
        f.src = url;
        f.addEventListener('load', resolve);
        document.body.appendChild(f);
      });
  )"));
  content::RenderFrameHost* iframe = ChildFrameAt(app_frame, 0);
  ASSERT_NE(iframe, nullptr);

  // As with srcdoc iframes, is blocked due to AvailabilityCheck verifying
  // the frame's scheme as well as its isolation level.
  ASSERT_FALSE(CreateControlledFrame(
      iframe, embedded_https_test_server().GetURL("/index.html")));
}
// Verifies that when <controlledframe> is embedded inside a nested same-origin
// iframe within an Isolated Web App, calling postMessage from the nested iframe
// to the guest should preserve a valid MessageEvent.source.
// See b/537662184.
IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest,
                       MessageEventSourceInNestedIframe) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  // Create a nested same-origin iframe inside the app_frame, along with a
  // sibling iframe.
  ASSERT_TRUE(
      ExecJs(app_frame, content::JsReplace(R"(
      new Promise(resolve => {
        const f = document.createElement('iframe');
        f.src = $1;
        f.addEventListener('load', () => {
          const f2 = document.createElement('iframe');
          f2.src = $1;
          f2.addEventListener('load', resolve);
          document.body.appendChild(f2);
        });
        document.body.appendChild(f);
      });
  )",
                                           url_info.origin().Serialize())));
  content::RenderFrameHost* iframe = ChildFrameAt(app_frame, 0);
  ASSERT_NE(iframe, nullptr);

  // Create the <controlledframe> inside the nested iframe.
  const GURL https_url = embedded_https_test_server().GetURL("/index.html");
  ASSERT_TRUE(CreateControlledFrame(iframe, https_url));

  extensions::WebViewGuest* web_view_guest = GetWebViewGuest(app_frame);
  ASSERT_NE(web_view_guest, nullptr);
  content::RenderFrameHost* guest_frame = web_view_guest->GetGuestMainFrame();
  ASSERT_NE(guest_frame, nullptr);

  // Set up a message listener in the guest frame to record event.source.
  // It will reply to the sender using the provided MessageChannel port.
  // We also verify that sibling frames in the embedder aren't exposed.
  ASSERT_TRUE(ExecJs(guest_frame, R"(
    window.addEventListener('message', (e) => {
      if (e.ports && e.ports.length > 0) {
        let result = 'source_is_valid';
        if (e.source === null) {
          result = 'source_is_null';
        } else if (e.source.parent.frames.length !== 1) {
          result = 'sibling_exposed';
        }
        e.ports[0].postMessage(result);
      }
    });
  )"));

  // Post a message from the nested iframe embedder to the guest frame with a
  // MessageChannel. Wait for the guest to evaluate event.source and send back
  // the result.
  const std::string result = EvalJs(iframe, R"(
    new Promise(resolve => {
      const frame = document.querySelector('controlledframe');
      const channel = new MessageChannel();
      channel.port1.onmessage = (e) => {
        resolve(e.data);
      };
      frame.contentWindow.postMessage('ping', '*', [channel.port2]);
    });
  )")
                                 .ExtractString();

  EXPECT_EQ("source_is_valid", result);
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, ElementHasExpectedProperties) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));

  std::string expected_properties_json =
      ReadTestDataFile(kExpectedPropertiesJsonPath);
  std::optional<base::Value> expected_properties = base::JSONReader::Read(
      expected_properties_json, base::JSON_ALLOW_COMMENTS);
  ASSERT_TRUE(expected_properties.has_value());

  content::EvalJsResult result = EvalJs(app_frame, R"(
    // Collect every property from the <controlledframe> element up the
    // prototype chain until HTMLElement.
    const methods = [];
    let clazz = document.querySelector('controlledframe');
    while (clazz.constructor.name !== 'HTMLElement') {
      methods.push(...Object.getOwnPropertyNames(clazz));
      clazz = Object.getPrototypeOf(clazz);
    }
    [...new Set(methods).values()].sort()
  )");

  EXPECT_EQ(result, expected_properties.value());
}

// This and related tests are based on a WebView test at:
// //extensions/test/data/web_view/no_internal_calls_to_user_code/main.js
IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, MangledJsBasic) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());
  ASSERT_TRUE(SetUseMangledJs(app_frame));

  ASSERT_TRUE(content::ExecJs(app_frame, R"(
    new Promise((resolve, reject) => {
      const frame = document.savedCreateElement('controlledframe');
      frame.src = 'data:text/html,<body>Guest</body>';
      frame.savedAddEventListener('loadabort', reject);
      frame.savedAddEventListener('loadstop', resolve);
      document.body.savedAppendChild(frame);
    });
  )"));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, MangledJsSetOnEventProperty) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());
  ASSERT_TRUE(SetUseMangledJs(app_frame));

  ASSERT_TRUE(content::ExecJs(app_frame, R"(
    const frame = document.savedCreateElement('controlledframe');
    frame.onloadstop = () => {};
    frame.onloadstop = () => {};
  )"));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, MangledJsGetSetAttributes) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());
  ASSERT_TRUE(SetUseMangledJs(app_frame));

  EXPECT_EQ(kEvalSuccessStr, EvalJs(app_frame,
                                    R"(
    new Promise((resolve, reject) => {
      const assertEq = function(expected, actual) {
        if (expected != actual) {
          reject(`expected ${expected} got ${actual}`);
        }
      }

      const frame = new HTMLControlledFrameElement();
      const url = 'data:text/html,<body>Guest</body>';
      frame.src = url;
      assertEq(url, frame.src);

      frame.autosize = true;
      assertEq(true, frame.autosize);
      frame.autosize = false;
      assertEq(false, frame.autosize);

      frame.maxheight = 123;
      assertEq(123, frame.maxheight);
      frame.maxheight = undefined;
      assertEq(0, frame.maxheight);

      var name = 'my-frame';
      frame.name = name;
      assertEq(name, frame.name);
      frame.name = undefined;
      assertEq('', frame.name);
      resolve('SUCCESS');
    });
  )"));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, MangledJsBackForward) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());
  ASSERT_TRUE(SetUseMangledJs(app_frame));

  ASSERT_TRUE(content::ExecJs(app_frame, R"(
    new Promise((resolve, reject) => {
      const frame = new HTMLControlledFrameElement();
      // The back and forward methods are implemented in terms of go. Make sure
      // they don't call an overwritten version.
      frame.go = makeUnreached();
      frame.back();
      frame.forward();
      resolve();
    });
  )"));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, MangledJsFocus) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());
  ASSERT_TRUE(SetUseMangledJs(app_frame));

  ASSERT_TRUE(content::ExecJs(app_frame, R"(
    new Promise((resolve, reject) => {
      const frame = document.savedCreateElement('controlledframe');
      frame.src = 'data:text/html,<body>Guest</body>';
      frame.savedAddEventListener('loadabort', reject);
      frame.savedAddEventListener('loadstop', () => {
        frame.focus();
        resolve();
      });
      document.body.savedAppendChild(frame);
    });
  )"));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, MangledJsWebRequest) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());
  ASSERT_TRUE(SetUseMangledJs(app_frame));

  GURL url = embedded_https_test_server().GetURL("/index.html");
  ASSERT_TRUE(content::ExecJs(app_frame, content::JsReplace(R"(
    new Promise((resolve, reject) => {
      const frame = document.savedCreateElement('controlledframe');
      frame.src = $1;
      frame.savedAddEventListener('loadabort', reject);
      frame.savedAddEventListener('loadstop', () => {
        frame.request.createWebRequestInterceptor({
          urlPatterns: ['*://*/*'],
          includeHeaders: 'all',
        }).addEventListener('completed', (e) => {
          resolve();
        });
        frame.reload();
      });
      document.body.savedAppendChild(frame);
    });
  )",
                                                            url)));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, LogMessage_Partition) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  auto* app_web_contents = content::WebContents::FromRenderFrameHost(app_frame);
  content::WebContentsConsoleObserver console_observer(app_web_contents);

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));
  ASSERT_TRUE(ExecJs(app_frame, R"(
    const cf = document.querySelector('controlledframe');
    cf.partition = 'in_memory';
  )"));

  ASSERT_EQ(1UL, console_observer.messages().size());
  EXPECT_EQ(
      "<controlledframe>: "
      "The object has already navigated, so its partition cannot be changed.",
      console_observer.GetMessageAt(0));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, LogMessage_Abort) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  auto* app_web_contents = content::WebContents::FromRenderFrameHost(app_frame);
  content::WebContentsConsoleObserver console_observer(app_web_contents);

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));
  ASSERT_TRUE(ExecJs(app_frame, R"(
    new Promise((resolve) => {
      const cf = document.querySelector('controlledframe');
      cf.addEventListener('loadabort', resolve);
      cf.src = 'chrome://flags';
    });
  )"));

  ASSERT_EQ(1UL, console_observer.messages().size());
  EXPECT_EQ(
      "<controlledframe>: "
      "The load has aborted with error -301: ERR_DISALLOWED_URL_SCHEME."
      " url: chrome://flags/",
      console_observer.GetMessageAt(0));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, Histograms) {
  base::HistogramTester histogram_tester;
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  histogram_tester.ExpectUniqueSample(
      "GuestView.GuestViewCreated",
      guest_view::GuestViewHistogramValue::kControlledFrame, 0);
  histogram_tester.ExpectBucketCount(
      "Blink.UseCounter.Features",
      blink::mojom::WebFeature::kHTMLControlledFrameElement, 0);

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));

  // We should have created a Controlled Frame, and should not have records for
  // any other guest view type (`ExpectUniqueSample` guarantees both of these).
  histogram_tester.ExpectUniqueSample(
      "GuestView.GuestViewCreated",
      guest_view::GuestViewHistogramValue::kControlledFrame, 1);
  histogram_tester.ExpectBucketCount(
      "Blink.UseCounter.Features",
      blink::mojom::WebFeature::kHTMLControlledFrameElement, 1);
}

// Tests that network requests initiated by a guest Service Worker (such as
// importScripts and subresource fetches) are classified as web view requests
// and are not dispatched to an unrelated extension's webRequest listeners.
// Regression test for https://crbug.com/495471295.
IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest,
                       GuestServiceWorkerRequestsNotDispatchedToExtension) {
  extensions::TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "WebRequest Observer",
    "version": "0.1",
    "manifest_version": 3,
    "background": {
      "service_worker": "background.js"
    },
    "permissions": ["webRequest"],
    "host_permissions": ["<all_urls>"]
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    let interceptedUrls = [];
    chrome.webRequest.onBeforeRequest.addListener(
      (details) => {
        interceptedUrls.push(details.url);
      },
      {urls: ['*://*/*']}
    );
    chrome.test.sendMessage('READY');
  )");

  ExtensionTestMessageListener ready_listener("READY");
  extensions::ChromeTestExtensionLoader loader(profile());
  scoped_refptr<const extensions::Extension> extension =
      loader.LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  const GURL guest_sw_test_url =
      embedded_https_test_server().GetURL("/guest_sw_test.html");
  ASSERT_TRUE(CreateControlledFrame(app_frame, guest_sw_test_url));

  extensions::WebViewGuest* web_view_guest = GetWebViewGuest(app_frame);
  ASSERT_TRUE(web_view_guest);

  EXPECT_EQ("DONE",
            content::EvalJs(web_view_guest->GetGuestMainFrame(), "startSW()"));

  base::Value intercepted_urls =
      extensions::BackgroundScriptExecutor::ExecuteScript(
          profile(), extension->id(),
          "chrome.test.sendScriptResult(interceptedUrls);",
          extensions::BackgroundScriptExecutor::ResultCapture::
              kSendScriptResult);
  ASSERT_TRUE(intercepted_urls.is_list());
  ASSERT_FALSE(intercepted_urls.GetList().empty());

  for (const auto& url_value : intercepted_urls.GetList()) {
    EXPECT_THAT(url_value.GetString(),
                Not(HasSubstr("guest_sw_fetch_worker.js")));
    EXPECT_THAT(url_value.GetString(),
                Not(HasSubstr("guest_sw_fetch_from_worker.txt")));
  }
}

class ControlledFrameServiceWorkerAutoPreloadTest
    : public ControlledFrameApiTest,
      public testing::WithParamInterface<bool> {
 public:
  ControlledFrameServiceWorkerAutoPreloadTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kOptimizeWebRequestProxyForServiceWorkerAutoPreload,
        GetParam());
  }
  ~ControlledFrameServiceWorkerAutoPreloadTest() override = default;

  static std::string DescribeParams(
      const testing::TestParamInfo<ParamType>& info) {
    return base::StrCat({"Optimization", info.param ? "Enabled" : "Disabled"});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    ControlledFrameServiceWorkerAutoPreloadTest,
    testing::Bool(),
    ControlledFrameServiceWorkerAutoPreloadTest::DescribeParams);

IN_PROC_BROWSER_TEST_P(ControlledFrameServiceWorkerAutoPreloadTest,
                       WebRequestOnErrorOccurredNavigation) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  const GURL sw_register_url =
      embedded_https_test_server().GetURL("/sw_register.html");
  const GURL sw_scope_url =
      embedded_https_test_server().GetURL("/sw/index.html");
  const GURL empty_url =
      embedded_https_test_server().GetURL("/empty_title.html");

  ASSERT_TRUE(CreateControlledFrame(app_frame, sw_register_url));

  extensions::WebViewGuest* web_view_guest = GetWebViewGuest(app_frame);
  ASSERT_TRUE(web_view_guest);

  EXPECT_EQ("SW_REGISTERED",
            content::EvalJs(web_view_guest->GetGuestMainFrame(),
                            "window.swActivationPromise"));

  // Step 1: Navigate to the page (SW installed)
  web_view_guest->NavigateGuest(sw_scope_url.spec(), {}, false);
  EXPECT_TRUE(content::WaitForLoadStop(web_view_guest->web_contents()));
  EXPECT_EQ(
      "SW Scope Page",
      content::EvalJs(web_view_guest->GetGuestMainFrame(), "document.title"));

  // Step 2: Navigate away and stop the SW.
  web_view_guest->NavigateGuest(empty_url.spec(), {}, false);
  EXPECT_TRUE(content::WaitForLoadStop(web_view_guest->web_contents()));

  content::StoragePartition* storage_partition =
      web_view_guest->GetGuestMainFrame()->GetStoragePartition();
  content::ServiceWorkerContext* sw_context =
      storage_partition->GetServiceWorkerContext();

  const blink::StorageKey& sw_storage_key =
      web_view_guest->GetGuestMainFrame()->GetStorageKey();
  GURL sw_scope = sw_storage_key.origin().GetURL().Resolve("/sw/");

  // ServiceWorkerAutoPreload only operates during the Service Worker startup
  // phase. We must ensure the Service Worker is completely stopped before
  // triggering navigation. Since JavaScript cannot reliably trigger a
  // force-stop and synchronize with the browser, we use the C++ side helper.
  ASSERT_TRUE(extensions::service_worker_test_utils::StopServiceWorkerForScope(
      sw_context, sw_scope, sw_storage_key));

  // Step 3: Add WebRequest interceptor and navigate to the page again.
  // Step 4: Confirm that SWAutoPreload is not enabled (onErrorOccurred not
  // called).
  GURL sw_scope_stream_url =
      embedded_https_test_server().GetURL("/sw/index.html?stream=1");
  EXPECT_EQ("SUCCESS", content::EvalJs(app_frame, content::JsReplace(
                                                      R"(
    new Promise((resolve, reject) => {
      const frame = document.getElementsByTagName('controlledframe')[0];
      if (!frame || !frame.request) {
        reject('Controlled Frame request API not found');
        return;
      }
      frame.request.createWebRequestInterceptor({
        urlPatterns: ['*://*/*'],
      }).addEventListener('erroroccurred', (e) => {
        reject('Unexpected erroroccurred: ' + e.error);
      });

      frame.addEventListener('loadcommit', () => {
        const channel = new MessageChannel();
        channel.port1.onmessage = (e) => {
          if (e.data === 'SW_READY') {
            channel.port1.postMessage('FINISH');
          }
        };
        frame.contentWindow.postMessage('START', '*', [channel.port2]);
      });

      frame.addEventListener('loadstop', () => {
        resolve('SUCCESS');
      });

      frame.src = $1;
    });
  )",
                                                      sw_scope_stream_url)));

  EXPECT_EQ(sw_scope_stream_url,
            web_view_guest->GetGuestMainFrame()->GetLastCommittedURL());
  EXPECT_EQ(
      "SW Scope Page",
      content::EvalJs(web_view_guest->GetGuestMainFrame(), "document.title"));
}

// This test verifies that various types of network requests (defined in
// chrome/test/data/webview/request_interception_coverage_guest.js) are
// correctly intercepted by the extensions::WebRequestAPI. The same test logic
// is executed across four different environments:
// 1. Normal extension with WebRequest API permissions
// 2. WebView embedded in an Extension
// 3. WebView embedded in a WebUI
// 4. Controlled Frame in an Isolated Web App  <<This test>>
class ControlledFrameApiInterceptionCoverageTest
    : public ControlledFrameApiTest,
      public testing::WithParamInterface<testing::tuple<bool, bool>> {
 public:
  ControlledFrameApiInterceptionCoverageTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{extensions_features::kOptimizeWebRequestProxy,
          testing::get<0>(GetParam())},
         {extensions_features::kForceWebRequestProxyForTest,
          testing::get<1>(GetParam())}});
  }
  ~ControlledFrameApiInterceptionCoverageTest() override = default;

  void SetUpOnMainThread() override {
    ControlledFrameApiTest::SetUpOnMainThread();
    websocket_test_server_.AddDefaultHandlers(GetChromeTestDataDir());
    net::test_server::InstallDefaultWebSocketHandlers(&websocket_test_server_);
    ASSERT_TRUE(websocket_test_server_.Start());
  }
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ControlledFrameApiTest::SetUpCommandLine(command_line);
    webtransport_server_.SetUpCommandLine(command_line);
    webtransport_server_.Start();
  }
  net::EmbeddedTestServer& websocket_test_server() {
    return websocket_test_server_;
  }
  content::WebTransportSimpleTestServer& webtransport_server() {
    return webtransport_server_;
  }

  static std::string DescribeParams(
      const testing::TestParamInfo<ParamType>& info) {
    const auto [optimization, force] = info.param;
    return base::StrCat({"Optimization", optimization ? "Enabled" : "Disabled",
                         "ForceProxy", force ? "Enabled" : "Disabled"});
  }

 private:
  net::EmbeddedTestServer websocket_test_server_{
      net::EmbeddedTestServer::Type::TYPE_HTTP};
  content::WebTransportSimpleTestServer webtransport_server_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    ControlledFrameApiInterceptionCoverageTest,
    testing::Combine(testing::Bool(), testing::Bool()),
    ControlledFrameApiInterceptionCoverageTest::DescribeParams);

IN_PROC_BROWSER_TEST_P(ControlledFrameApiInterceptionCoverageTest,
                       RequestInterceptionCoverage) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  std::string test_script_contents;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::ReadFileToString(
        net::EmbeddedTestServer::GetFullPathFromSourceDirectory(
            base::FilePath::FromASCII(
                "chrome/test/data/webview/request_interception_coverage.js")),
        &test_script_contents));
  }

  ASSERT_TRUE(ExecJs(app_frame, test_script_contents));
  EXPECT_EQ(content::EvalJs(app_frame,
                            content::JsReplace(
                                R"(
    (async () => {
      const expectedFailures = [
        {title: 'Service Worker script', event: 'onBeforeRequest'},
        {title: 'Fetch from Shared Worker', event: 'onBeforeRequest'},
        {title: 'Fetch from Service Worker', event: 'onBeforeRequest'},
        {title: 'WebSocket in Shared Worker', event: 'onBeforeRequest'},
        {title: 'WebSocket in Service Worker', event: 'onBeforeRequest'},
        {title: 'WebTransport in Shared Worker', event: 'onBeforeRequest'},
        {title: 'WebTransport in Service Worker', event: 'onBeforeRequest'},
      ];
      const result = await run_tests(
          'controlledframe', $1, $2, $3, expectedFailures.map(f => f.title));
      const expectedResult =
          expectedFailures.map(f => f.title + ': not observed by ' + f.event)
              .join('\n');
      return result === expectedResult ? 'OK' : 'Unexpected result ' + result;
    })()
      )",
                                embedded_https_test_server().base_url(),
                                websocket_test_server().port(),
                                webtransport_server().server_address().port())),
            "OK");
}

class ControlledFrameWebSocketApiTest : public ControlledFrameApiTest {
 public:
  void SetUpOnMainThread() override {
    ControlledFrameApiTest::SetUpOnMainThread();
    websocket_test_server_.AddDefaultHandlers(GetChromeTestDataDir());
    net::test_server::InstallDefaultWebSocketHandlers(&websocket_test_server_);
    ASSERT_TRUE(websocket_test_server_.Start());
  }

  net::EmbeddedTestServer& websocket_test_server() {
    return websocket_test_server_;
  }

  GURL GetWebSocketUrl(const std::string& path) const {
    return net::test_server::GetWebSocketURL(websocket_test_server_, path);
  }

 private:
  net::EmbeddedTestServer websocket_test_server_{
      net::EmbeddedTestServer ::Type::TYPE_HTTP};
};

IN_PROC_BROWSER_TEST_F(ControlledFrameWebSocketApiTest, WebSocketIsProxied) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  const GURL& kOriginalControlledFrameUrl =
      embedded_https_test_server().GetURL("/index.html");
  ASSERT_TRUE(CreateControlledFrame(app_frame, kOriginalControlledFrameUrl));

  auto* web_request_event_router =
      extensions::WebRequestEventRouter::Get(profile());
  EXPECT_EQ(0u, web_request_event_router->GetListenerCountForTesting(
                    profile(), kWebRequestOnBeforeRequestEventName));

  // Use Web Sockets before installing a WebRequest event listener to verify
  // that it works inside of the Controlled Frame.
  auto* web_view_guest = GetWebViewGuest(app_frame);
  content::WebContents* guest_web_contents = web_view_guest->web_contents();
  GURL::Replacements http_scheme_replacement;
  http_scheme_replacement.SetSchemeStr("http");
  const GURL kWebSocketConnectCheckUrl =
      websocket_test_server()
          .GetURL("/websocket/connect_check.html")
          .ReplaceComponents(http_scheme_replacement);
  {
    content::TitleWatcher title_watcher(guest_web_contents, u"PASS");
    title_watcher.AlsoWaitForTitle(u"FAIL");
    content::TestNavigationObserver navigation_observer(
        guest_web_contents,
        /*expected_number_of_navigations=*/1u);
    web_view_guest->NavigateGuest(kWebSocketConnectCheckUrl.spec(),
                                  /*navigation_handle_callback=*/{},
                                  /*force_navigation=*/false);
    navigation_observer.WaitForNavigationFinished();
    EXPECT_EQ(kWebSocketConnectCheckUrl,
              web_view_guest->GetGuestMainFrame()->GetLastCommittedURL());
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
    EXPECT_EQ(u"PASS", title_watcher.WaitAndGetTitle());
  }

  {
    content::TestNavigationObserver navigation_observer(
        guest_web_contents,
        /*expected_number_of_navigations=*/1u);
    web_view_guest->NavigateGuest(kOriginalControlledFrameUrl.spec(),
                                  /*navigation_handle_callback=*/{},
                                  /*force_navigation=*/false);
    navigation_observer.WaitForNavigationFinished();
    EXPECT_EQ(kOriginalControlledFrameUrl,
              web_view_guest->GetGuestMainFrame()->GetLastCommittedURL());
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  }

  // Set up a WebRequest event listener that cancels any requests to the Web
  // Socket server.
  EXPECT_EQ(true, content::EvalJs(app_frame,
                                  R"(
    (function() {
      const frame = document.getElementsByTagName('controlledframe')[0];
      if (!frame || !frame.request) {
        return false;
      }

      frame.request.createWebRequestInterceptor({
        urlPatterns: ['ws://*/*'],
        blocking: true,
      }).addEventListener('beforerequest', (e) => {
        e.preventDefault();
      });
      return true;
    })();
  )"));
  EXPECT_EQ(1u, web_request_event_router->GetListenerCountForTesting(
                    profile(), kWebRequestOnBeforeRequestEventName));
  {
    content::TitleWatcher title_watcher(guest_web_contents, u"PASS");
    title_watcher.AlsoWaitForTitle(u"FAIL");
    content::TestNavigationObserver navigation_observer(
        guest_web_contents,
        /*expected_number_of_navigations=*/1u);
    web_view_guest->NavigateGuest(kWebSocketConnectCheckUrl.spec(),
                                  /*navigation_handle_callback=*/{},
                                  /*force_navigation=*/false);
    navigation_observer.WaitForNavigationFinished();
    EXPECT_EQ(kWebSocketConnectCheckUrl,
              web_view_guest->GetGuestMainFrame()->GetLastCommittedURL());
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
    EXPECT_EQ(u"FAIL", title_watcher.WaitAndGetTitle());
  }
}

class ControlledFrameWebTransportApiTest : public ControlledFrameApiTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ControlledFrameApiTest::SetUpCommandLine(command_line);
    webtransport_server_.SetUpCommandLine(command_line);
    webtransport_server_.Start();
  }

  content::WebTransportSimpleTestServer& webtransport_server() {
    return webtransport_server_;
  }

 protected:
  content::WebTransportSimpleTestServer webtransport_server_;
};

IN_PROC_BROWSER_TEST_F(ControlledFrameWebTransportApiTest,
                       WebTransportIsProxied) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));

  auto* web_request_event_router =
      extensions::WebRequestEventRouter::Get(profile());
  EXPECT_EQ(0u, web_request_event_router->GetListenerCountForTesting(
                    profile(), kWebRequestOnBeforeRequestEventName));

  // Use WebTransport before installing a WebRequest event listener to verify
  // that it works inside of the Controlled Frame.
  auto* web_view_guest = GetWebViewGuest(app_frame);
  EXPECT_EQ(true, content::EvalJs(
                      web_view_guest->GetGuestMainFrame(),
                      content::JsReplace(
                          R"(
    (async function() {
      const url = 'https://localhost:' + $1 + '/echo_test';
      try {
        const transport = new WebTransport(url);
        await transport.ready;
      } catch (e) {
        console.log(url + ': ' + e.name + ': ' + e.message);
        return false;
      }
      return true;
    })();
  )",
                          webtransport_server().server_address().port())));

  // Set up a WebRequest event listener that cancels any requests to the
  // WebTransport server.
  EXPECT_EQ(true, content::EvalJs(app_frame,
                                  R"(
    let cancelRequest = false;
    (function() {
      const frame = document.getElementsByTagName('controlledframe')[0];
      if (!frame || !frame.request) {
        return false;
      }
      frame.request.createWebRequestInterceptor({
        urlPatterns: ['https://localhost/*'],
        blocking: true,
      }).addEventListener('beforerequest', (e) => {
        e.preventDefault();
      });
      return true;
    })();
  )"));
  EXPECT_EQ(1u, web_request_event_router->GetListenerCountForTesting(
                    profile(), kWebRequestOnBeforeRequestEventName));

  EXPECT_EQ(false, content::EvalJs(
                       web_view_guest->GetGuestMainFrame(),
                       content::JsReplace(
                           R"(
    (async function() {
      cancelRequest = true;
      const url = 'https://localhost:' + $1 + '/echo_test';
      try {
        const transport = new WebTransport(url);
        await transport.ready;
      } catch (e) {
        console.log(url + ': ' + e.name + ': ' + e.message);
        return false;
      }
      return true;
    })();
  )",
                           webtransport_server().server_address().port())));
}

class ControlledFramePromiseApiTest
    : public ControlledFrameApiTest,
      public testing::WithParamInterface<const char*> {};

IN_PROC_BROWSER_TEST_P(ControlledFramePromiseApiTest, PromiseAPIs) {
  std::unique_ptr<web_app::ScopedProxyIsolatedWebApp> app =
      web_app::IsolatedWebAppBuilder(
          web_app::ManifestBuilder().AddPermissionsPolicy(
              network::mojom::PermissionsPolicyFeature::kControlledFrame,
              /*self=*/true,
              /*origins=*/{}))
          .AddFolderFromDisk("/", "web_apps/simple_isolated_app")
          .BuildAndStartProxyServer();
  ASSERT_OK_AND_ASSIGN(web_app::IsolatedWebAppUrlInfo url_info,
                       app->Install(profile()));
  content::RenderFrameHost* app_frame =
      OpenApp(url_info.app_id(), "/controlled_frame_api_test.html");

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, app->proxy_server().GetURL("/controlled_frame.html")));

  EXPECT_EQ("SUCCESS",
            content::EvalJs(app_frame, content::JsReplace(R"(
        const frame = document.getElementsByTagName('controlledframe')[0];
        testAPI(frame, $1);
    )",
                                                          GetParam())));
}

INSTANTIATE_TEST_SUITE_P(PromiseAPIs,
                         ControlledFramePromiseApiTest,
                         testing::ValuesIn(kControlledFramePromiseApiMethods));

class ControlledFrameServiceWorkerTest
    : public extensions::ServiceWorkerBasedBackgroundTest {
 public:
  ControlledFrameServiceWorkerTest(const ControlledFrameServiceWorkerTest&) =
      delete;
  ControlledFrameServiceWorkerTest& operator=(
      const ControlledFrameServiceWorkerTest&) = delete;

  void SetUpOnMainThread() override {
    extensions::ServiceWorkerBasedBackgroundTest::SetUpOnMainThread();
    embedded_https_test_server().ServeFilesFromSourceDirectory(
        GetChromeTestDataDir());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 protected:
  ControlledFrameServiceWorkerTest() = default;

  ~ControlledFrameServiceWorkerTest() override = default;

  base::test::ScopedFeatureList feature_list;
};

// This test ensures that loading an extension Service Worker does not cause a
// crash, and that Controlled Frame is not allowed in the Service Worker
// context. For more details, see https://crbug.com/40274909.
// This test is the same as ServiceWorkerBasedBackgroundTest.Basic.
IN_PROC_BROWSER_TEST_F(ControlledFrameServiceWorkerTest, PRE_Basic) {
  ExtensionTestMessageListener newtab_listener("CREATED");
  newtab_listener.set_failure_message("CREATE_FAILED");
  ExtensionTestMessageListener worker_listener("WORKER_RUNNING");
  worker_listener.set_failure_message("NON_WORKER_SCOPE");
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII(
          "service_worker/worker_based_background/basic"));
  ASSERT_TRUE(extension);
  const extensions::ExtensionId extension_id = extension->id();
  EXPECT_TRUE(worker_listener.WaitUntilSatisfied());

  const GURL url =
      embedded_https_test_server().GetURL("/extensions/test_file.html");
  content::WebContents* new_web_contents =
      extensions::browsertest_util::AddTab(browser(), url);
  EXPECT_TRUE(new_web_contents);
  EXPECT_TRUE(newtab_listener.WaitUntilSatisfied());

  // Service Worker extension does not have ExtensionHost.
  EXPECT_FALSE(process_manager()->GetBackgroundHostForExtension(extension_id));
}

// After browser restarts, this test step ensures that opening a tab fires
// tabs.onCreated event listener to the extension without explicitly loading the
// extension. This is because the extension registered a listener before browser
// restarted in PRE_Basic.
IN_PROC_BROWSER_TEST_F(ControlledFrameServiceWorkerTest, Basic) {
  ExtensionTestMessageListener newtab_listener("CREATED");
  newtab_listener.set_failure_message("CREATE_FAILED");
  const GURL url =
      embedded_https_test_server().GetURL("/extensions/test_file.html");
  content::WebContents* new_web_contents =
      extensions::browsertest_util::AddTab(browser(), url);
  EXPECT_TRUE(new_web_contents);
  EXPECT_TRUE(newtab_listener.WaitUntilSatisfied());
}

class ControlledFrameNotAvailableChannelTest
    : public ControlledFrameApiTest,
      public testing::WithParamInterface<version_info::Channel> {
 protected:
  ControlledFrameNotAvailableChannelTest()
      : ControlledFrameApiTest(/*channel=*/GetParam(),
                               /*feature_setting=*/FeatureSetting::ENABLED,
                               /*flag_setting=*/FlagSetting::CONTROLLED_FRAME) {
  }
};

INSTANTIATE_TEST_SUITE_P(ControlledFrameNotAvailableChannels,
                         ControlledFrameNotAvailableChannelTest,
                         testing::Values(version_info::Channel::STABLE,
                                         version_info::Channel::BETA,
                                         version_info::Channel::DEV,
                                         version_info::Channel::CANARY,
                                         version_info::Channel::DEFAULT));

IN_PROC_BROWSER_TEST_P(ControlledFrameNotAvailableChannelTest, Test) {
  // Test if Controlled Frame is not available.
  const GURL start_url("https://app.site.test/example/index");
  InstallPWA(start_url);
  content::WebContents* app_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_FALSE(CreateControlledFrame(
      app_contents->GetPrimaryMainFrame(),
      embedded_https_test_server().GetURL("/index.html")));
}

class ControlledFrameAvailabilityTest
    : public ControlledFrameApiTest,
      public testing::WithParamInterface<
          ::std::tuple<version_info::Channel, FeatureSetting, FlagSetting>> {
 protected:
  ControlledFrameAvailabilityTest()
      : ControlledFrameApiTest(
            /*channel=*/std::get<0>(GetParam()),
            /*feature_setting=*/std::get<1>(GetParam()),
            /*flag_setting=*/std::get<2>(GetParam())) {}

  ~ControlledFrameAvailabilityTest() override = default;

  // |DetermineExpectedState| derives the expected enabling status based on
  // the channel, feature, and flag inputs.
  //
  // Ideally, when we set a feature to enabled or disabled in the test setup,
  // we would be altering that feature's default setting for the purposes of
  // the test. However, ScopedFeatureList doesn't enable or disable a feature
  // via defaults but instead by overrides. As a result, any feature that's
  // enabled or disabled by ScopedFeatureList will appear as an override.
  bool DetermineExpectedState() {
    return feature_setting() != FeatureSetting::DISABLED;
  }
};

INSTANTIATE_TEST_SUITE_P(
    /* */,
    ControlledFrameAvailabilityTest,
    /* Per-channel tests examine the extensions-based availability system. */
    testing::Combine(
        /*channel=*/testing::Values(version_info::Channel::STABLE,
                                    version_info::Channel::BETA,
                                    version_info::Channel::DEV,
                                    version_info::Channel::CANARY),
        /*feature=*/
        testing::Values(FeatureSetting::NONE,
                        FeatureSetting::DISABLED,
                        FeatureSetting::ENABLED),
        /*flag=*/
        testing::Values(FlagSetting::NONE,
                        FlagSetting::EXPERIMENTAL,
                        FlagSetting::CONTROLLED_FRAME)));

IN_PROC_BROWSER_TEST_P(ControlledFrameAvailabilityTest, Verify) {
  const bool expected_enabled = DetermineExpectedState();
  EXPECT_EQ(expected_enabled,
            base::FeatureList::IsEnabled(blink::features::kControlledFrame));

  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  const bool actual_enabled = CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html"));
  EXPECT_EQ(expected_enabled, actual_enabled)
      << "Test failure for case: " << ConfigToString();

  // Uncomment for debugging information:
  // DLOG(ERROR) << ConfigToString();
  // DLOG(ERROR) << "expected_enabled=" << expected_enabled
  //             << "; actual_enabled=" << actual_enabled;

  if (expected_enabled && actual_enabled) {
    auto* web_view_guest = GetWebViewGuest(app_frame);
    EXPECT_EQ(kEvalSuccessStr, SetBackgroundColorToWhite(web_view_guest));
    EXPECT_EQ(kEvalSuccessStr, ExecuteScriptRedBackgroundCode(app_frame));
    EXPECT_EQ(kEvalSuccessStr, VerifyBackgroundColorIsRed(web_view_guest));
  }
}

class ControlledFrameAvailabilityAdminPolicyTest
    : public ControlledFrameApiTest,
      public testing::WithParamInterface<ContentSetting> {};

IN_PROC_BROWSER_TEST_P(ControlledFrameAvailabilityAdminPolicyTest,
                       VerifyPolicy) {
  // Get the expected content setting and set it up.
  const ContentSetting content_setting = GetParam();

  bool expected_enabled =
      content_setting != ContentSetting::CONTENT_SETTING_BLOCK;

  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::CONTROLLED_FRAME,
                                 content_setting);

  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  const bool actual_enabled = CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html"));
  EXPECT_EQ(expected_enabled, actual_enabled);
}

INSTANTIATE_TEST_SUITE_P(
    /* */,
    ControlledFrameAvailabilityAdminPolicyTest,
    /* Per-channel tests examine the extensions-based availability system. */
    testing::Values(ContentSetting::CONTENT_SETTING_DEFAULT,
                    ContentSetting::CONTENT_SETTING_ALLOW,
                    ContentSetting::CONTENT_SETTING_BLOCK));

class ControlledFrameRequestHeaderTest : public ControlledFrameTestBase {
 public:
  void SetUpOnMainThread() override {
    embedded_https_test_server().RegisterRequestMonitor(
        base::BindRepeating(&ControlledFrameRequestHeaderTest::MonitorRequest,
                            base::Unretained(this)));
    embedded_https_test_server().ServeFilesFromSourceDirectory(
        GetChromeTestDataDir().AppendASCII("web_apps/simple_isolated_app"));
    ControlledFrameTestBase::SetUpOnMainThread();
  }

  [[nodiscard]] bool SetUserAgentAndAwaitReload(content::RenderFrameHost* frame,
                                                const std::string& user_agent) {
    const std::string kRemoveUserAgentAndReload = R"(
new Promise((resolve, reject) => {
  const controlledframe = document.getElementsByTagName('controlledframe')[0];
  if (!('src' in controlledframe)) {
    reject('FAIL');
    return;
  }
  controlledframe.addEventListener('loadstop', resolve);
  controlledframe.addEventListener('loadabort', reject);
  // |setUserAgentOverride| should automatically reload.
  controlledframe.setUserAgentOverride($1);
});
    )";
    return ExecJs(frame,
                  content::JsReplace(kRemoveUserAgentAndReload, user_agent));
  }

  [[nodiscard]] bool SetClientHintsUABrandEnabled(
      content::RenderFrameHost* frame,
      bool enable) {
    const std::string kToggleClientHintsBrandAndReload = R"(
new Promise((resolve, reject) => {
  const controlledframe = document.getElementsByTagName('controlledframe')[0];
  if (!('src' in controlledframe)) {
    reject('FAIL');
    return;
  }
  controlledframe.addEventListener('loadstop', resolve);
  controlledframe.addEventListener('loadabort', reject);

  // |setClientHintsUABrandEnabled| should automatically reload.
  controlledframe.setClientHintsUABrandEnabled($1);
});
    )";
    return ExecJs(frame,
                  content::JsReplace(kToggleClientHintsBrandAndReload, enable));
  }

  void MonitorRequest(const net::test_server::HttpRequest& request) {
    if (request.relative_url != "/index.html") {
      return;
    }
    ASSERT_TRUE(request.headers.contains("User-Agent"));
    last_seen_ua_ = request.headers.at("User-Agent");
    ASSERT_TRUE(request.headers.contains("Sec-CH-UA"));
    last_seen_sec_ch_ua_ = request.headers.at("Sec-CH-UA");
  }

  const std::string& last_seen_ua() const { return last_seen_ua_; }
  const std::string& last_seen_sec_ch_ua() const {
    return last_seen_sec_ch_ua_;
  }

 private:
  std::string last_seen_ua_;
  std::string last_seen_sec_ch_ua_;
};

// Verifies that `setUserAgentOverride` works as expected, and that default
// Sec-CH-UA includes "ControlledFrame" brand.
IN_PROC_BROWSER_TEST_F(ControlledFrameRequestHeaderTest,
                       HasDefaultCHUABrandWithUAOverride) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));
  EXPECT_EQ(last_seen_ua(), embedder_support::GetUserAgent());
  EXPECT_THAT(last_seen_sec_ch_ua(), HasSubstr("ControlledFrame"));

  ASSERT_TRUE(SetUserAgentAndAwaitReload(app_frame, "foobar"));
  EXPECT_EQ(last_seen_ua(), "foobar");
  EXPECT_THAT(last_seen_sec_ch_ua(), HasSubstr("ControlledFrame"));

  // Passing an empty string should reset the UA value.
  ASSERT_TRUE(SetUserAgentAndAwaitReload(app_frame, ""));
  EXPECT_EQ(last_seen_ua(), embedder_support::GetUserAgent());
  EXPECT_THAT(last_seen_sec_ch_ua(), HasSubstr("ControlledFrame"));
}

// `setClientHintsUABrandEnabled` toggles the `Sec-CH-UA` headers to Chrome
// default or Controlled Frame default.
IN_PROC_BROWSER_TEST_F(ControlledFrameRequestHeaderTest,
                       SetClientHintsUABrandEnabled) {
  web_app::IsolatedWebAppUrlInfo url_info =
      CreateAndInstallEmptyApp(web_app::ManifestBuilder());
  content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());

  ASSERT_TRUE(CreateControlledFrame(
      app_frame, embedded_https_test_server().GetURL("/index.html")));
  EXPECT_EQ(last_seen_ua(), embedder_support::GetUserAgent());
  EXPECT_THAT(last_seen_sec_ch_ua(), HasSubstr("ControlledFrame"));

  // Disables the "ControlledFrame" brand in CH-UA.
  ASSERT_TRUE(SetClientHintsUABrandEnabled(app_frame, false));
  EXPECT_EQ(last_seen_ua(), embedder_support::GetUserAgent());
  EXPECT_THAT(last_seen_sec_ch_ua(), Not(HasSubstr("ControlledFrame")));

  // Setting a custom UA should not reset the CH-UA.
  ASSERT_TRUE(SetUserAgentAndAwaitReload(app_frame, "foobar"));
  EXPECT_EQ(last_seen_ua(), "foobar");
  EXPECT_THAT(last_seen_sec_ch_ua(), Not(HasSubstr("ControlledFrame")));

  // Passing an empty string should reset the UA value.
  ASSERT_TRUE(SetUserAgentAndAwaitReload(app_frame, ""));
  EXPECT_EQ(last_seen_ua(), embedder_support::GetUserAgent());
  EXPECT_THAT(last_seen_sec_ch_ua(), Not(HasSubstr("ControlledFrame")));

  // Re-enables the "ControlledFrame" brand in the CH-UA.
  ASSERT_TRUE(SetClientHintsUABrandEnabled(app_frame, true));
  EXPECT_EQ(last_seen_ua(), embedder_support::GetUserAgent());
  EXPECT_THAT(last_seen_sec_ch_ua(), HasSubstr("ControlledFrame"));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, WebRequestSecurityInfo) {
  RunWebRequestSecurityInfoTest(/*raw_der=*/false);
}

IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest, WebRequestSecurityInfoRawDer) {
  RunWebRequestSecurityInfoTest(/*raw_der=*/true);
}

namespace {

constexpr char kRegisterServiceWorkerJs[] = R"(
  (async () => {
    const policy = trustedTypes.createPolicy('sw', {
      createScriptURL: (s) => s,
    });
    await navigator.serviceWorker.register(policy.createScriptURL('/sw.js'));
    await navigator.serviceWorker.ready;
    if (!navigator.serviceWorker.controller) {
      await new Promise((resolve) => {
        navigator.serviceWorker.addEventListener(
            'controllerchange', resolve, {once: true});
      });
    }
    return 'ready';
  })();
)";

std::unique_ptr<web_app::ScopedBundledIsolatedWebApp>
BuildControlledFramePopupIwa() {
  return web_app::IsolatedWebAppBuilder(
             web_app::ManifestBuilder().AddPermissionsPolicyWildcard(
                 network::mojom::PermissionsPolicyFeature::kControlledFrame))
      .AddHtml("/", "<html><body>Main</body></html>")
      .AddHtml("/popup.html", "<html><body>Popup</body></html>")
      .AddHtml("/subframe.html", "<html><body>Subframe</body></html>")
      .AddJs("/sw.js", R"(
        self.addEventListener('install', (e) => self.skipWaiting());
        self.addEventListener('activate', (e) => {
          e.waitUntil(self.clients.claim());
        });
        self.addEventListener('fetch', (e) => {
          const url = new URL(e.request.url);
          if (url.pathname === '/no_content') {
            e.respondWith(new Response(null, {status: 204}));
          }
        });
      )")
      .BuildBundle();
}

// Opens a popup via `window.open(popup_path, ...)` while DevTools is attached
// to the browser target with `waitForDebuggerOnStart`, sends `Runtime.enable`
// while paused on initial empty `about:blank` to force main-world
// ScriptContext creation before `Navigate()`, then resumes and waits for
// `expected_url` to commit.
content::WebContents* OpenPopupWithDevToolsAutoAttach(
    content::RenderFrameHost* main_frame,
    std::string_view popup_path,
    std::string_view marker_value,
    const GURL& expected_url) {
  content::TestDevToolsProtocolClient devtools_client;
  devtools_client.AttachToBrowserTarget();
  base::ScopedClosureRunner detach_devtools(
      base::BindOnce(&content::TestDevToolsProtocolClient::DetachProtocolClient,
                     base::Unretained(&devtools_client)));

  if (!devtools_client.SendCommandSync("Target.setAutoAttach",
                                       base::DictValue()
                                           .Set("autoAttach", true)
                                           .Set("waitForDebuggerOnStart", true)
                                           .Set("flatten", true))) {
    ADD_FAILURE() << "Target.setAutoAttach failed";
    return nullptr;
  }
  devtools_client.ClearNotifications();

  content::WebContentsAddedObserver popup_observer;
  content::TestNavigationObserver nav_observer(expected_url);
  nav_observer.StartWatchingNewWebContents();
  // ExecuteScriptAsync is required because waitForDebuggerOnStart pauses
  // inside CreateNewWindow() before window.open() returns.
  content::ExecuteScriptAsync(
      main_frame,
      content::JsReplace(
          "(() => {"
          "  const w = window.open($1, '_blank', 'width=800,height=600');"
          "  w.__fromOpener = $2;"
          "})();",
          popup_path, marker_value));

  base::DictValue attached = devtools_client.WaitForMatchingNotification(
      "Target.attachedToTarget",
      base::BindRepeating([](const base::DictValue& params) {
        return params.FindBool("waitingForDebugger").value_or(false);
      }));
  const base::Value* session_id_value = attached.Find("sessionId");
  if (!session_id_value || !session_id_value->is_string()) {
    ADD_FAILURE() << "Target.attachedToTarget missing sessionId";
    return nullptr;
  }
  const std::string& session_id = session_id_value->GetString();

  content::WebContents* popup_contents = popup_observer.GetWebContents();
  // Sending Runtime.enable while paused at the initial empty about:blank
  // document creates the main-world ScriptContext before Navigate() runs.
  if (!devtools_client.SendSessionCommand("Runtime.enable", base::DictValue(),
                                          session_id, /*wait=*/true) ||
      !devtools_client.SendSessionCommand("Runtime.runIfWaitingForDebugger",
                                          base::DictValue(), session_id,
                                          /*wait=*/true)) {
    ADD_FAILURE() << "Failed to enable/resume DevTools target session";
    return nullptr;
  }

  nav_observer.Wait();
  return popup_contents;
}

// Appends a same-origin iframe navigated to `/no_content` (HTTP 204) and waits
// for the dropped navigation to finish, leaving `IsInitialEmptyDocument()`
// true while resetting `IsRequestingNavigation()` to false.
void CreateDroppedNavigationIframe(content::RenderFrameHost* main_frame,
                                   const GURL& no_content_url,
                                   std::string_view window_prop_name) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(main_frame);
  content::TestNavigationManager dropped_nav(web_contents, no_content_url);
  ASSERT_TRUE(content::ExecJs(
      main_frame,
      content::JsReplace(
          "const iframe = document.createElement('iframe');"
          "iframe.allow = 'controlled-frame; cross-origin-isolated';"
          "iframe.src = '/no_content';"
          "document.body.appendChild(iframe);"
          "window[$1] = iframe;",
          window_prop_name)));
  ASSERT_TRUE(dropped_nav.WaitForNavigationFinished());
  ASSERT_FALSE(dropped_nav.was_committed());
}

}  // namespace

// Regression test for reusing an initial empty about:blank LocalDOMWindow whose
// main-world ScriptContext was created before navigation started (e.g. when
// DevTools auto-attaches to a window.open() popup with waitForDebuggerOnStart
// and sends Runtime.enable before LocalDOMWindow::open() calls Navigate()).
IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest,
                       AvailableInWindowOpenPopupWithDevToolsAutoAttach) {
  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
      BuildControlledFramePopupIwa();
  ASSERT_OK_AND_ASSIGN(web_app::IsolatedWebAppUrlInfo url_info,
                       app->Install(profile()));
  content::RenderFrameHost* main_frame = OpenApp(url_info.app_id());
  const GURL guest_url = embedded_https_test_server().GetURL("/index.html");

  const GURL popup_url = url_info.origin().GetURL().Resolve("/popup.html");
  content::WebContents* popup_contents = OpenPopupWithDevToolsAutoAttach(
      main_frame, "/popup.html", "preserved", popup_url);
  ASSERT_NE(popup_contents, nullptr);

  content::RenderFrameHost* popup_frame = popup_contents->GetPrimaryMainFrame();
  ASSERT_EQ(popup_url, popup_frame->GetLastCommittedURL());
  // Verify the initial empty LocalDOMWindow was indeed reused (HTML spec).
  EXPECT_EQ("preserved", content::EvalJs(popup_frame, "window.__fromOpener"));
  EXPECT_EQ("function",
            content::EvalJs(popup_frame, "typeof HTMLControlledFrameElement"));
  EXPECT_TRUE(CreateControlledFrame(popup_frame, guest_url));

  // Negative check: when CONTROLLED_FRAME content setting is blocked, reusing
  // the initial about:blank window via DevTools auto-attach must still NOT
  // expose ControlledFrame.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetContentSettingDefaultScope(
          url_info.origin().GetURL(), url_info.origin().GetURL(),
          ContentSettingsType::CONTROLLED_FRAME, CONTENT_SETTING_BLOCK);

  const GURL blocked_url =
      url_info.origin().GetURL().Resolve("/popup.html?blocked=1");
  content::WebContents* blocked_popup_contents =
      OpenPopupWithDevToolsAutoAttach(main_frame, "/popup.html?blocked=1",
                                      "preserved_blocked", blocked_url);
  ASSERT_NE(blocked_popup_contents, nullptr);

  content::RenderFrameHost* blocked_popup_frame =
      blocked_popup_contents->GetPrimaryMainFrame();
  ASSERT_EQ(blocked_url, blocked_popup_frame->GetLastCommittedURL());
  // Confirm LocalDOMWindow was reused yet ControlledFrame remains blocked.
  EXPECT_EQ("preserved_blocked",
            content::EvalJs(blocked_popup_frame, "window.__fromOpener"));
  EXPECT_EQ("undefined", content::EvalJs(blocked_popup_frame,
                                         "typeof HTMLControlledFrameElement"));
}

// Regression test (without DevTools) for reusing an initial empty about:blank
// LocalDOMWindow in a same-origin IWA iframe whose initial navigation was
// dropped (HTTP 204 No Content), leaving IsRequestingNavigation() false while
// IsInitialEmptyDocument() remains true. Verifies SafeBuiltins stay intact
// across builtin mutation on the reused window and ControlledFrame is exposed
// only after the real document commits.
IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest,
                       AvailableInSameOriginIframeAfterDroppedNavigation) {
  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
      BuildControlledFramePopupIwa();
  ASSERT_OK_AND_ASSIGN(web_app::IsolatedWebAppUrlInfo url_info,
                       app->Install(profile()));
  content::RenderFrameHost* main_frame = OpenApp(url_info.app_id());
  const GURL guest_url = embedded_https_test_server().GetURL("/index.html");
  const GURL no_content_url = url_info.origin().GetURL().Resolve("/no_content");
  const GURL subframe_url =
      url_info.origin().GetURL().Resolve("/subframe.html");

  ASSERT_EQ("ready", content::EvalJs(main_frame, kRegisterServiceWorkerJs));

  CreateDroppedNavigationIframe(main_frame, no_content_url, "__droppedIframe");
  ASSERT_EQ("about_blank_ok", content::EvalJs(main_frame, R"(
    (() => {
      const w = window.__droppedIframe.contentWindow;
      w.__marker = 'reused';
      w.JSON = null;
      return typeof w.HTMLControlledFrameElement === 'undefined'
          ? 'about_blank_ok'
          : 'unexpected_cf_on_about_blank';
    })();
  )"));
  ASSERT_EQ("loaded", content::EvalJs(main_frame, R"(
    new Promise((resolve) => {
      window.__droppedIframe.addEventListener(
          'load', () => resolve('loaded'), {once: true});
      window.__droppedIframe.src = '/subframe.html';
    });
  )"));

  content::RenderFrameHost* subframe = content::ChildFrameAt(main_frame, 0);
  ASSERT_NE(subframe, nullptr);
  ASSERT_EQ(subframe_url, subframe->GetLastCommittedURL());
  EXPECT_EQ("reused", content::EvalJs(subframe, "window.__marker"));
  EXPECT_EQ("function",
            content::EvalJs(subframe, "typeof HTMLControlledFrameElement"));
  EXPECT_TRUE(CreateControlledFrame(subframe, guest_url));
}

// Regression test ensuring that an author getter on a reused initial
// `about:blank` window which synchronously detaches the frame during deferred
// GuestView module loading does not crash the renderer.
IN_PROC_BROWSER_TEST_F(ControlledFrameApiTest,
                       ReusedWindowDetachingGetterDoesNotCrash) {
  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
      BuildControlledFramePopupIwa();
  ASSERT_OK_AND_ASSIGN(web_app::IsolatedWebAppUrlInfo url_info,
                       app->Install(profile()));
  content::RenderFrameHost* main_frame = OpenApp(url_info.app_id());
  const GURL no_content_url = url_info.origin().GetURL().Resolve("/no_content");

  ASSERT_EQ("ready", content::EvalJs(main_frame, kRegisterServiceWorkerJs));

  CreateDroppedNavigationIframe(main_frame, no_content_url, "__droppedIframe");

  ASSERT_EQ("detached", content::EvalJs(main_frame, R"(
    new Promise((resolve, reject) => {
      const iframe = window.__droppedIframe;
      Object.defineProperty(iframe.contentWindow, 'HTMLElement', {
        get() {
          iframe.remove();
          resolve('detached');
          return HTMLElement;
        },
      });
      iframe.addEventListener(
          'load', () => reject('iframe loaded without triggering getter'),
          {once: true});
      iframe.src = '/subframe.html';
    });
  )"));

  EXPECT_EQ(nullptr, content::ChildFrameAt(main_frame, 0));
  EXPECT_TRUE(main_frame->IsRenderFrameLive());
  EXPECT_EQ("alive", content::EvalJs(main_frame, "'alive'"));
}

}  // namespace controlled_frame
