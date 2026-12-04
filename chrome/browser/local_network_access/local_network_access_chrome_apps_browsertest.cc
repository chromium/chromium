// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/app_service/browser_app_launcher.h"
#include "chrome/browser/apps/app_service/chrome_app_deprecation/chrome_app_deprecation.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/local_network_access/local_network_access_browsertest_base.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/guest_view/browser/guest_view_manager.h"
#include "components/permissions/permission_request_manager.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/app_window/app_window.h"
#include "extensions/browser/app_window/app_window_registry.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/browser/guest_view/web_view/web_view_permission_helper.h"
#include "extensions/common/extension.h"
#include "extensions/common/features/simple_feature.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"

// Local Network Access browser tests for Chrome Apps (Platform Apps).

namespace local_network_access {

namespace {

// We use a custom page that explicitly disables its own favicon (by providing
// an invalid data: URL for it) so as to prevent the browser from making an
// automatic request to /favicon.ico.
constexpr char kNoFaviconPath[] = "/local_network_access/no-favicon.html";

constexpr char kWorkerHtmlPath[] =
    "/local_network_access/request-from-worker.html";

// Path to a response that passes Local Network Access checks.
constexpr char kLnaPath[] =
    "/set-header"
    "?Access-Control-Allow-Origin: *";

std::string QueryPermission(content::RenderFrameHost* rfh,
                            std::string_view permission) {
  return content::EvalJs(
             rfh, content::JsReplace(
                      "navigator.permissions.query({name: $1}).then(r => "
                      "r.state)",
                      permission))
      .ExtractString();
}

base::Value MakeUrlList(std::initializer_list<std::string_view> patterns) {
  base::ListValue list;
  for (std::string_view pattern : patterns) {
    list.Append(pattern);
  }
  return base::Value(std::move(list));
}

}  // namespace

class ChromeAppWebViewLocalNetworkAccessBrowserTest
    : public LocalNetworkAccessBrowserTestBase {
 public:
  void LaunchPlatformApp(const extensions::Extension* extension) {
    apps::AppServiceProxyFactory::GetForProfile(GetProfile())
        ->BrowserAppLauncher()
        ->LaunchAppWithParamsForTesting(apps::AppLaunchParams(
            extension->id(), apps::LaunchContainer::kLaunchContainerNone,
            ui::mojom::WindowOpenDisposition::kNewWindow,
            apps::LaunchSource::kFromTest));
  }

  content::WebContents* InstallAndLaunchChromeAppWithWebView() {
    base::ScopedAllowBlockingForTesting allow_blocking;

    ExtensionTestMessageListener listener_launched("Launched");

    extensions::ChromeTestExtensionLoader extension_loader(GetProfile());
    extension_loader.set_pack_extension(false);

    extension_dir_.WriteManifest(R"({
      "name": "WebView LNA test",
      "version": "1.0",
      "manifest_version": 2,
      "permissions": ["webview"],
      "app": {
        "background": {
          "scripts": ["background.js"]
        }
      }
    })");

    extension_dir_.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
      chrome.app.runtime.onLaunched.addListener(function() {
        chrome.app.window.create('app.html', {});
      });
    )");

    extension_dir_.WriteFile(FILE_PATH_LITERAL("app.html"), R"(
      <!doctype html>
      <body>
        <webview id="webview"></webview>
        <script src="app.js"></script>
      </body>
    )");

    extension_dir_.WriteFile(FILE_PATH_LITERAL("app.js"), R"(
      window.onload = function() {
        chrome.test.sendMessage('Launched');
      };
    )");

    scoped_refptr<const extensions::Extension> extension =
        extension_loader.LoadExtension(extension_dir_.UnpackedPath());
    CHECK(extension);

    apps::chrome_app_deprecation::ScopedAddAppToAllowlistForTesting allowlist(
        extension->id());

    LaunchPlatformApp(extension.get());
    CHECK(listener_launched.WaitUntilSatisfied());

    extensions::AppWindowRegistry* app_registry =
        extensions::AppWindowRegistry::Get(browser()->GetProfile());
    CHECK(base::test::RunUntil([&]() {
      return app_registry->GetCurrentAppWindowForApp(extension->id()) !=
             nullptr;
    }));
    extensions::AppWindow* window =
        app_registry->GetCurrentAppWindowForApp(extension->id());
    CHECK(window);

    return window->web_contents();
  }

  content::RenderFrameHost* NavigateWebViewAndGetGuestFrame(
      content::WebContents* app_web_contents,
      const GURL& url) {
    constexpr std::string_view kNavigateWebViewScript = R"(
      new Promise((resolve) => {
        const webview = document.getElementById('webview');
        webview.addEventListener('loadstop', () => resolve(true), {once: true});
        webview.src = $1;
      })
    )";
    EXPECT_EQ(true,
              content::EvalJs(app_web_contents,
                              content::JsReplace(kNavigateWebViewScript, url)));

    content::RenderFrameHost* guest_rfh = nullptr;
    app_web_contents->GetPrimaryMainFrame()->ForEachRenderFrameHost(
        [&](content::RenderFrameHost* rfh) {
          if (rfh->GetLastCommittedURL() == url) {
            guest_rfh = rfh;
          }
        });
    return guest_rfh;
  }

  content::WebContents* InstallAndLaunchChromeAppWithIframe(
      bool allow_remote_csp,
      bool allow_lna_permissions_policy_attr) {
    base::ScopedAllowBlockingForTesting allow_blocking;

    // Base64 encoding of "whitelist me", corresponding to extension ID
    // "ahplfneplbnjcflhdgkkjeiglkkfeelb". Required if we want to set
    // "app.content_security_policy" in a Platform App manifest, because
    // standard Chrome Apps disallow custom CSP and enforce
    // `frame-src 'self' blob: filesystem: data:`.
    std::optional<extensions::SimpleFeature::ScopedThreadUnsafeAllowlistForTest>
        csp_allowlist;
    std::string manifest;
    if (allow_remote_csp) {
      csp_allowlist.emplace("ahplfneplbnjcflhdgkkjeiglkkfeelb");
      manifest = R"({
        "name": "Iframe LNA test",
        "version": "1.0",
        "manifest_version": 2,
        "key": "d2hpdGVsaXN0IG1l",
        "app": {
          "background": {
            "scripts": ["background.js"]
          },
          "content_security_policy": "default-src 'self'; script-src 'self'; connect-src *; frame-src https://a.com:* 'self';"
        }
      })";
    } else {
      manifest = R"({
        "name": "Iframe LNA test",
        "version": "1.0",
        "manifest_version": 2,
        "app": {
          "background": {
            "scripts": ["background.js"]
          }
        }
      })";
    }

    ExtensionTestMessageListener listener_launched("Launched");

    extensions::ChromeTestExtensionLoader extension_loader(GetProfile());
    extension_loader.set_pack_extension(false);

    extension_dir_.WriteManifest(manifest);

    extension_dir_.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
      chrome.app.runtime.onLaunched.addListener(function() {
        chrome.app.window.create('app.html', {});
      });
    )");

    std::string iframe_tag =
        allow_lna_permissions_policy_attr
            ? R"(<iframe id="iframe" allow="local-network-access"></iframe>)"
            : R"(<iframe id="iframe"></iframe>)";
    extension_dir_.WriteFile(FILE_PATH_LITERAL("app.html"),
                             base::StringPrintf(R"(
          <!doctype html>
          <body>
            %s
            <script src="app.js"></script>
          </body>
        )",
                                                iframe_tag.c_str()));

    extension_dir_.WriteFile(FILE_PATH_LITERAL("app.js"), R"(
      window.onload = function() {
        chrome.test.sendMessage('Launched');
      };
    )");

    scoped_refptr<const extensions::Extension> extension =
        extension_loader.LoadExtension(extension_dir_.UnpackedPath());
    CHECK(extension);

    apps::chrome_app_deprecation::ScopedAddAppToAllowlistForTesting allowlist(
        extension->id());

    LaunchPlatformApp(extension.get());
    CHECK(listener_launched.WaitUntilSatisfied());

    extensions::AppWindowRegistry* app_registry =
        extensions::AppWindowRegistry::Get(browser()->GetProfile());
    CHECK(base::test::RunUntil([&]() {
      return app_registry->GetCurrentAppWindowForApp(extension->id()) !=
             nullptr;
    }));
    extensions::AppWindow* window =
        app_registry->GetCurrentAppWindowForApp(extension->id());
    CHECK(window);

    return window->web_contents();
  }

  content::RenderFrameHost* NavigateIframeAndGetFrame(
      content::WebContents* app_web_contents,
      const GURL& url) {
    content::TestNavigationManager nav_manager(app_web_contents, url);
    EXPECT_TRUE(content::ExecJs(
        app_web_contents,
        content::JsReplace("document.getElementById('iframe').src = $1;",
                           url)));
    EXPECT_TRUE(nav_manager.WaitForNavigationFinished());

    return content::ChildFrameAt(app_web_contents, 0);
  }

 private:
  extensions::TestExtensionDir extension_dir_;
};

// Tests that a public web page loaded inside a <webview> tag in a Chrome App
// is denied Local Network Access by default (without showing a permission
// prompt or dispatching a `permissionrequest` event to the embedder).
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       WebViewFetchDeniedByDefault) {
  bubble_factory()->set_response_type(
      permissions::PermissionRequestManager::AutoResponseType::ACCEPT_ALL);

  content::WebContents* app_web_contents =
      InstallAndLaunchChromeAppWithWebView();
  ASSERT_TRUE(app_web_contents);

  ASSERT_TRUE(content::ExecJs(app_web_contents, R"(
    window.permissionRequestFired = false;
    document.getElementById('webview').addEventListener(
        'permissionrequest', () => { window.permissionRequestFired = true; });
  )"));

  GURL guest_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, guest_url);
  ASSERT_TRUE(guest_rfh);
  EXPECT_TRUE(guest_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  GURL loopback_url = https_server().GetURL("b.com", kLnaPath);
  GURL local_url = https_local_server().GetURL("b.com", kLnaPath);
  EXPECT_FALSE(content::ExecJs(
      guest_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                    loopback_url)));
  EXPECT_FALSE(content::ExecJs(
      guest_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                    local_url)));
  EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network"));
  EXPECT_EQ("denied", QueryPermission(guest_rfh, "loopback-network"));
  EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network-access"));
  EXPECT_EQ(0, bubble_factory()->show_count());
  EXPECT_EQ(false,
            content::EvalJs(app_web_contents, "window.permissionRequestFired"));
}

// Tests that profile-wide user grants in HostContentSettingsMap do not leak
// into a Chrome App <webview> guest when no enterprise policy is configured.
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       WebViewIgnoresProfileUserGrants) {
  GURL guest_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  auto* settings_map =
      HostContentSettingsMapFactory::GetForProfile(GetProfile());
  settings_map->SetContentSettingDefaultScope(
      guest_url, guest_url, ContentSettingsType::LOCAL_NETWORK,
      CONTENT_SETTING_ALLOW);
  settings_map->SetContentSettingDefaultScope(
      guest_url, guest_url, ContentSettingsType::LOOPBACK_NETWORK,
      CONTENT_SETTING_ALLOW);

  content::WebContents* app_web_contents =
      InstallAndLaunchChromeAppWithWebView();
  ASSERT_TRUE(app_web_contents);

  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, guest_url);
  ASSERT_TRUE(guest_rfh);

  EXPECT_FALSE(content::ExecJs(
      guest_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                    https_server().GetURL("b.com", kLnaPath))));
  EXPECT_FALSE(content::ExecJs(
      guest_rfh,
      content::JsReplace("fetch($1).then(response => response.ok)",
                         https_local_server().GetURL("b.com", kLnaPath))));
  EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network"));
  EXPECT_EQ("denied", QueryPermission(guest_rfh, "loopback-network"));
  EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network-access"));
}

// Tests that LocalNetworkAccessAllowedForUrls and
// LocalNetworkAccessBlockedForUrls are honored for matching origins inside a
// Chrome App <webview>, with Blocked overriding Allowed.
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       WebViewFetchAllowedAndBlockedForUrlsPolicies) {
  GURL allowed_guest_url =
      https_public_server().GetURL("a.com", kNoFaviconPath);
  GURL other_guest_url =
      https_public_server().GetURL("other.com", kNoFaviconPath);
  std::string allowed_origin =
      url::Origin::Create(allowed_guest_url).Serialize();

  policy::PolicyMap policies;
  SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
            MakeUrlList({allowed_origin}));
  UpdateProviderPolicy(policies);

  content::WebContents* app_web_contents =
      InstallAndLaunchChromeAppWithWebView();
  ASSERT_TRUE(app_web_contents);

  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, allowed_guest_url);
  ASSERT_TRUE(guest_rfh);
  EXPECT_TRUE(guest_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  GURL loopback_url = https_server().GetURL("b.com", kLnaPath);
  GURL local_url = https_local_server().GetURL("b.com", kLnaPath);
  EXPECT_EQ(true, content::EvalJs(guest_rfh,
                                  content::JsReplace(
                                      "fetch($1).then(response => response.ok)",
                                      loopback_url)));
  EXPECT_EQ(true, content::EvalJs(guest_rfh,
                                  content::JsReplace(
                                      "fetch($1).then(response => response.ok)",
                                      local_url)));
  EXPECT_EQ("granted", QueryPermission(guest_rfh, "local-network"));
  EXPECT_EQ("granted", QueryPermission(guest_rfh, "loopback-network"));
  EXPECT_EQ("granted", QueryPermission(guest_rfh, "local-network-access"));

  // Non-matching guest origins remain denied.
  content::RenderFrameHost* other_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, other_guest_url);
  ASSERT_TRUE(other_rfh);
  EXPECT_FALSE(content::ExecJs(
      other_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                    loopback_url)));
  EXPECT_FALSE(content::ExecJs(
      other_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                    local_url)));

  // Navigate back to the allowed origin and verify BlockedForUrls overrides
  // AllowedForUrls.
  guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, allowed_guest_url);
  ASSERT_TRUE(guest_rfh);
  SetPolicy(&policies, policy::key::kLocalNetworkAccessBlockedForUrls,
            MakeUrlList({allowed_origin}));
  UpdateProviderPolicy(policies);

  EXPECT_FALSE(content::ExecJs(
      guest_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                    loopback_url)));
  EXPECT_FALSE(content::ExecJs(
      guest_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                    local_url)));
  EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network"));
  EXPECT_EQ("denied", QueryPermission(guest_rfh, "loopback-network"));
  EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network-access"));
}

// Tests split LocalNetworkAllowedForUrls / LocalNetworkBlockedForUrls and
// LoopbackNetworkAllowedForUrls / LoopbackNetworkBlockedForUrls policies inside
// a Chrome App <webview>, including precedence over LocalNetworkAccess*
// policies.
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       WebViewSplitLocalAndLoopbackPolicies) {
  GURL guest_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  std::string guest_origin = url::Origin::Create(guest_url).Serialize();
  GURL loopback_url = https_server().GetURL("b.com", kLnaPath);
  GURL local_url = https_local_server().GetURL("b.com", kLnaPath);

  content::WebContents* app_web_contents =
      InstallAndLaunchChromeAppWithWebView();
  ASSERT_TRUE(app_web_contents);
  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, guest_url);
  ASSERT_TRUE(guest_rfh);

  // 1. LocalNetworkAllowedForUrls allows local only; loopback stays denied.
  {
    policy::PolicyMap policies;
    SetPolicy(&policies, policy::key::kLocalNetworkAllowedForUrls,
              MakeUrlList({guest_origin}));
    UpdateProviderPolicy(policies);

    EXPECT_EQ(true,
              content::EvalJs(
                  guest_rfh,
                  content::JsReplace("fetch($1).then(response => response.ok)",
                                     local_url)));
    EXPECT_FALSE(content::ExecJs(
        guest_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                      loopback_url)));
    EXPECT_EQ("granted", QueryPermission(guest_rfh, "local-network"));
    EXPECT_EQ("denied", QueryPermission(guest_rfh, "loopback-network"));
    EXPECT_EQ("granted", QueryPermission(guest_rfh, "local-network-access"));
  }

  // 2. LoopbackNetworkAllowedForUrls allows loopback only; local stays denied.
  {
    policy::PolicyMap policies;
    SetPolicy(&policies, policy::key::kLoopbackNetworkAllowedForUrls,
              MakeUrlList({guest_origin}));
    UpdateProviderPolicy(policies);

    EXPECT_FALSE(content::ExecJs(
        guest_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                      local_url)));
    EXPECT_EQ(true,
              content::EvalJs(
                  guest_rfh,
                  content::JsReplace("fetch($1).then(response => response.ok)",
                                     loopback_url)));
    EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network"));
    EXPECT_EQ("granted", QueryPermission(guest_rfh, "loopback-network"));
    EXPECT_EQ("granted", QueryPermission(guest_rfh, "local-network-access"));
  }

  // 3. Specific LocalNetworkBlockedForUrls / LoopbackNetworkBlockedForUrls
  // override general LocalNetworkAccessAllowedForUrls.
  {
    policy::PolicyMap policies;
    SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
              MakeUrlList({"*"}));
    SetPolicy(&policies, policy::key::kLocalNetworkBlockedForUrls,
              MakeUrlList({guest_origin}));
    UpdateProviderPolicy(policies);

    EXPECT_FALSE(content::ExecJs(
        guest_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                      local_url)));
    EXPECT_EQ(true,
              content::EvalJs(
                  guest_rfh,
                  content::JsReplace("fetch($1).then(response => response.ok)",
                                     loopback_url)));
    EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network"));
    EXPECT_EQ("granted", QueryPermission(guest_rfh, "loopback-network"));
    EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network-access"));
  }

  {
    policy::PolicyMap policies;
    SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
              MakeUrlList({"*"}));
    SetPolicy(&policies, policy::key::kLoopbackNetworkBlockedForUrls,
              MakeUrlList({guest_origin}));
    UpdateProviderPolicy(policies);

    EXPECT_EQ(true,
              content::EvalJs(
                  guest_rfh,
                  content::JsReplace("fetch($1).then(response => response.ok)",
                                     local_url)));
    EXPECT_FALSE(content::ExecJs(
        guest_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                      loopback_url)));
    EXPECT_EQ("granted", QueryPermission(guest_rfh, "local-network"));
    EXPECT_EQ("denied", QueryPermission(guest_rfh, "loopback-network"));
    EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network-access"));
  }
}

// Tests cross-origin iframes inside a Chrome App <webview>: policy is checked
// against the guest's top-level origin, and cross-origin subframes still
// require Permissions-Policy delegation (`allow` attribute).
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       WebViewCrossOriginIframeRequiresPermissionsPolicy) {
  GURL guest_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  GURL subframe_url = https_public_server().GetURL("sub.com", kNoFaviconPath);
  std::string guest_origin = url::Origin::Create(guest_url).Serialize();

  policy::PolicyMap policies;
  SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
            MakeUrlList({guest_origin}));
  UpdateProviderPolicy(policies);

  content::WebContents* app_web_contents =
      InstallAndLaunchChromeAppWithWebView();
  ASSERT_TRUE(app_web_contents);
  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, guest_url);
  ASSERT_TRUE(guest_rfh);

  ASSERT_TRUE(content::ExecJs(guest_rfh, content::JsReplace(R"(
    Promise.all([
      new Promise((resolve) => {
        const noAllow = document.createElement('iframe');
        noAllow.id = 'no_allow';
        noAllow.src = $1;
        noAllow.onload = resolve;
        document.body.appendChild(noAllow);
      }),
      new Promise((resolve) => {
        const withAllow = document.createElement('iframe');
        withAllow.id = 'with_allow';
        withAllow.allow = 'local-network; loopback-network';
        withAllow.src = $1;
        withAllow.onload = resolve;
        document.body.appendChild(withAllow);
      }),
    ]);
  )",
                                                            subframe_url)));

  content::RenderFrameHost* no_allow_rfh = content::ChildFrameAt(guest_rfh, 0);
  content::RenderFrameHost* with_allow_rfh =
      content::ChildFrameAt(guest_rfh, 1);
  ASSERT_TRUE(no_allow_rfh);
  ASSERT_TRUE(with_allow_rfh);

  GURL loopback_url = https_server().GetURL("b.com", kLnaPath);
  GURL local_url = https_local_server().GetURL("b.com", kLnaPath);

  EXPECT_FALSE(content::ExecJs(
      no_allow_rfh,
      content::JsReplace("fetch($1).then(response => response.ok)",
                         loopback_url)));
  EXPECT_FALSE(content::ExecJs(
      no_allow_rfh, content::JsReplace(
                        "fetch($1).then(response => response.ok)", local_url)));
  EXPECT_EQ("denied", QueryPermission(no_allow_rfh, "local-network"));
  EXPECT_EQ("denied", QueryPermission(no_allow_rfh, "loopback-network"));

  EXPECT_EQ(true, content::EvalJs(with_allow_rfh,
                                  content::JsReplace(
                                      "fetch($1).then(response => response.ok)",
                                      loopback_url)));
  EXPECT_EQ(true, content::EvalJs(with_allow_rfh,
                                  content::JsReplace(
                                      "fetch($1).then(response => response.ok)",
                                      local_url)));
  EXPECT_EQ("granted", QueryPermission(with_allow_rfh, "local-network"));
  EXPECT_EQ("granted", QueryPermission(with_allow_rfh, "loopback-network"));
}

// Tests that dynamic policy updates fire PermissionStatus.onchange inside a
// Chrome App <webview> and that DedicatedWorkers inside <webview> also honor
// enterprise policies.
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       WebViewDynamicPolicyChangeAndDedicatedWorker) {
  content::WebContents* app_web_contents =
      InstallAndLaunchChromeAppWithWebView();
  ASSERT_TRUE(app_web_contents);

  GURL guest_url = https_public_server().GetURL("a.com", kWorkerHtmlPath);
  std::string guest_origin = url::Origin::Create(guest_url).Serialize();
  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, guest_url);
  ASSERT_TRUE(guest_rfh);

  GURL loopback_url = https_server().GetURL("b.com", kLnaPath);
  EXPECT_EQ(
      "TypeError: Failed to fetch",
      content::EvalJs(guest_rfh, content::JsReplace("fetch_from_worker($1);",
                                                    loopback_url)));

  ASSERT_TRUE(content::ExecJs(guest_rfh, R"(
    (async () => {
      const statuses = await Promise.all(
          ['local-network', 'loopback-network', 'local-network-access'].map(
              (name) => navigator.permissions.query({name})));
      window.observedChanges = Promise.all(statuses.map(
          (status) => new Promise((resolve) => {
            status.onchange = () => resolve(status.state);
          })));
      return true;
    })();
  )"));

  policy::PolicyMap policies;
  SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
            MakeUrlList({guest_origin}));
  UpdateProviderPolicy(policies);

  EXPECT_EQ(
      base::ListValue().Append("granted").Append("granted").Append("granted"),
      content::EvalJs(guest_rfh, "window.observedChanges"));
  EXPECT_EQ(
      "Access-Control-Allow-Origin: *",
      content::EvalJs(guest_rfh, content::JsReplace("fetch_from_worker($1);",
                                                    loopback_url)));
}

// Tests that unattached `newwindow` guests inside a Chrome App <webview> do
// not receive policy-granted LNA permissions.
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       WebViewUnattachedNewWindowGuestDeniedEvenWithPolicy) {
  policy::PolicyMap policies;
  SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
            MakeUrlList({"*"}));
  UpdateProviderPolicy(policies);

  content::WebContents* app_web_contents =
      InstallAndLaunchChromeAppWithWebView();
  ASSERT_TRUE(app_web_contents);

  GURL guest_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  url::Origin guest_origin = url::Origin::Create(guest_url);
  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, guest_url);
  ASSERT_TRUE(guest_rfh);

  // Sanity check: the attached guest receives the enterprise policy grant.
  EXPECT_EQ("granted", QueryPermission(guest_rfh, "local-network"));
  EXPECT_EQ("granted", QueryPermission(guest_rfh, "loopback-network"));
  EXPECT_EQ("granted", QueryPermission(guest_rfh, "local-network-access"));

  // Trigger window.open and preventDefault() in `newwindow` so the popup guest
  // stays unattached.
  ASSERT_EQ(true,
            content::EvalJs(app_web_contents, content::JsReplace(R"(
    new Promise((resolve) => {
      const webview = document.getElementById('webview');
      webview.addEventListener('newwindow', (e) => {
        e.preventDefault();
        resolve(true);
      }, {once: true});
      webview.executeScript({code: 'window.open($1);'});
    })
  )",
                                                                 guest_url)));

  guest_view::GuestViewManager* manager =
      guest_view::GuestViewManager::FromBrowserContext(
          app_web_contents->GetBrowserContext());
  ASSERT_TRUE(manager);

  content::WebContents* guest_contents = nullptr;
  manager->ForEachUnattachedGuestContents(
      app_web_contents,
      [&guest_contents](content::WebContents* unattached_contents) {
        guest_contents = unattached_contents;
      });
  ASSERT_TRUE(guest_contents);

  auto* web_view_guest = extensions::WebViewGuest::FromRenderFrameHost(
      guest_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(web_view_guest);
  EXPECT_TRUE(web_view_guest->IsOwnedByExtension());
  ASSERT_FALSE(web_view_guest->attached());

  auto* permission_helper =
      extensions::WebViewPermissionHelper::FromRenderFrameHost(
          guest_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(permission_helper);

  for (ContentSettingsType type : {ContentSettingsType::LOCAL_NETWORK,
                                   ContentSettingsType::LOOPBACK_NETWORK,
                                   ContentSettingsType::LOCAL_NETWORK_ACCESS}) {
    std::optional<content::PermissionResult> result =
        permission_helper->OverridePermissionResult(type, guest_origin);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(content::PermissionStatus::DENIED, result->status);
  }
}

// Tests that setting the LocalNetworkAccessRestrictionsTemporaryOptOut
// enterprise policy allows LNA requests inside a <webview> guest, because
// ChromeContentBrowserClient::ShouldOverrideLocalNetworkAccessRequestPolicy
// downgrades the policy on the guest's ClientSecurityState to kPermissionWarn.
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       WebViewFetchAllowedWithTemporaryOptOutPolicy) {
  policy::PolicyMap policies;
  SetPolicy(&policies,
            policy::key::kLocalNetworkAccessRestrictionsTemporaryOptOut,
            std::optional<base::Value>(true));
  UpdateProviderPolicy(policies);

  content::WebContents* app_web_contents =
      InstallAndLaunchChromeAppWithWebView();
  ASSERT_TRUE(app_web_contents);

  GURL guest_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, guest_url);
  ASSERT_TRUE(guest_rfh);
  EXPECT_TRUE(guest_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  GURL fetch_url = https_server().GetURL("b.com", kLnaPath);
  EXPECT_EQ(true, content::EvalJs(guest_rfh,
                                  content::JsReplace(
                                      "fetch($1).then(response => response.ok)",
                                      fetch_url)));
}

class ChromeAppWebViewPermissionsPolicyLocalNetworkAccessBrowserTest
    : public ChromeAppWebViewLocalNetworkAccessBrowserTest {
 protected:
  void SetUpInProcessBrowserTestFixture() override {
    ChromeAppWebViewLocalNetworkAccessBrowserTest::
        SetUpInProcessBrowserTestFixture();
    // LocalNetworkAccessPermissionsPolicyDefaultEnabled does not support
    // dynamic refresh so must be set before browser starts.
    policy::PolicyMap policies;
    SetPolicy(&policies,
              policy::key::kLocalNetworkAccessPermissionsPolicyDefaultEnabled,
              base::Value(true));
    base::ListValue allowlist;
    allowlist.Append(base::Value("*"));
    SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
              base::Value(std::move(allowlist)));
    UpdateProviderPolicy(policies);
  }
};

// Tests that setting both LocalNetworkAccessPermissionsPolicyDefaultEnabled
// (to true) and LocalNetworkAccessAllowedForUrls (to "*") allows LNA requests
// inside a <webview> guest and in cross-origin iframes inside the <webview>
// even without an `allow` attribute.
IN_PROC_BROWSER_TEST_F(
    ChromeAppWebViewPermissionsPolicyLocalNetworkAccessBrowserTest,
    WebViewFetchAllowedWithAllowedForUrlsAndPermissionsPolicyDefaultEnabled) {
  content::WebContents* app_web_contents =
      InstallAndLaunchChromeAppWithWebView();
  ASSERT_TRUE(app_web_contents);

  GURL guest_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(app_web_contents, guest_url);
  ASSERT_TRUE(guest_rfh);
  EXPECT_TRUE(guest_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  GURL fetch_url = https_server().GetURL("b.com", kLnaPath);
  EXPECT_EQ(true, content::EvalJs(guest_rfh,
                                  content::JsReplace(
                                      "fetch($1).then(response => response.ok)",
                                      fetch_url)));

  GURL subframe_url = https_public_server().GetURL("sub.com", kNoFaviconPath);
  ASSERT_TRUE(content::ExecJs(guest_rfh, content::JsReplace(R"(
    new Promise((resolve) => {
      const iframe = document.createElement('iframe');
      iframe.src = $1;
      iframe.onload = resolve;
      document.body.appendChild(iframe);
    });
  )",
                                                            subframe_url)));
  content::RenderFrameHost* subframe_rfh = content::ChildFrameAt(guest_rfh, 0);
  ASSERT_TRUE(subframe_rfh);
  EXPECT_EQ(true, content::EvalJs(subframe_rfh,
                                  content::JsReplace(
                                      "fetch($1).then(response => response.ok)",
                                      fetch_url)));
}

// Tests that a standard Chrome App (without allowlisted
// `app.content_security_policy`) blocks navigating an <iframe> to an external
// URL due to the default Platform App CSP
// (`frame-src 'self' blob: filesystem: data:`).
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       IframeRemoteUrlBlockedByDefaultCspInStandardChromeApp) {
  content::WebContents* app_web_contents = InstallAndLaunchChromeAppWithIframe(
      /*allow_remote_csp=*/false,
      /*allow_lna_permissions_policy_attr=*/true);
  ASSERT_TRUE(app_web_contents);

  GURL iframe_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  content::RenderFrameHost* iframe_rfh =
      NavigateIframeAndGetFrame(app_web_contents, iframe_url);
  ASSERT_TRUE(iframe_rfh);
  EXPECT_TRUE(iframe_rfh->IsErrorDocument());
}

// Tests that when a Chrome App's CSP allows framing a remote URL in an
// <iframe>, an LNA request from that <iframe> is denied by default when no
// enterprise policy is set.
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       IframeFetchDeniedByDefault) {
  bubble_factory()->set_response_type(
      permissions::PermissionRequestManager::AutoResponseType::ACCEPT_ALL);

  content::WebContents* app_web_contents = InstallAndLaunchChromeAppWithIframe(
      /*allow_remote_csp=*/true,
      /*allow_lna_permissions_policy_attr=*/true);
  ASSERT_TRUE(app_web_contents);

  GURL iframe_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  content::RenderFrameHost* iframe_rfh =
      NavigateIframeAndGetFrame(app_web_contents, iframe_url);
  ASSERT_TRUE(iframe_rfh);
  EXPECT_FALSE(iframe_rfh->IsErrorDocument());
  EXPECT_FALSE(iframe_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  GURL fetch_url = https_server().GetURL("b.com", kLnaPath);
  EXPECT_FALSE(content::ExecJs(
      iframe_rfh, content::JsReplace("fetch($1).then(response => response.ok)",
                                     fetch_url)));
}

// Tests that when a Chrome App's CSP allows framing a remote URL in an
// <iframe allow="local-network-access">, setting the
// LocalNetworkAccessAllowedForUrls enterprise policy allows LNA requests
// inside the <iframe> (unlike <webview>, an <iframe> is not a GuestView so
// PermissionContextBase::GetPermissionStatus consults HostContentSettingsMap).
IN_PROC_BROWSER_TEST_F(ChromeAppWebViewLocalNetworkAccessBrowserTest,
                       IframeFetchAllowedWithAllowedForUrlsPolicy) {
  policy::PolicyMap policies;
  base::ListValue allowlist;
  allowlist.Append(base::Value("*"));
  SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
            base::Value(std::move(allowlist)));
  UpdateProviderPolicy(policies);

  content::WebContents* app_web_contents = InstallAndLaunchChromeAppWithIframe(
      /*allow_remote_csp=*/true,
      /*allow_lna_permissions_policy_attr=*/true);
  ASSERT_TRUE(app_web_contents);

  GURL iframe_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  content::RenderFrameHost* iframe_rfh =
      NavigateIframeAndGetFrame(app_web_contents, iframe_url);
  ASSERT_TRUE(iframe_rfh);
  EXPECT_FALSE(iframe_rfh->IsErrorDocument());
  EXPECT_FALSE(iframe_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  GURL fetch_url = https_server().GetURL("b.com", kLnaPath);
  EXPECT_EQ(true, content::EvalJs(iframe_rfh,
                                  content::JsReplace(
                                      "fetch($1).then(response => response.ok)",
                                      fetch_url)));
}

// Tests that setting both LocalNetworkAccessPermissionsPolicyDefaultEnabled
// (to true) and LocalNetworkAccessAllowedForUrls (to "*") allows LNA requests
// inside an <iframe> in a Chrome App even without the
// `allow="local-network-access"` attribute on the <iframe>.
IN_PROC_BROWSER_TEST_F(
    ChromeAppWebViewPermissionsPolicyLocalNetworkAccessBrowserTest,
    IframeFetchAllowedWithAllowedForUrlsAndPermissionsPolicyDefaultEnabled) {
  content::WebContents* app_web_contents = InstallAndLaunchChromeAppWithIframe(
      /*allow_remote_csp=*/true,
      /*allow_lna_permissions_policy_attr=*/false);
  ASSERT_TRUE(app_web_contents);

  GURL iframe_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  content::RenderFrameHost* iframe_rfh =
      NavigateIframeAndGetFrame(app_web_contents, iframe_url);
  ASSERT_TRUE(iframe_rfh);
  EXPECT_FALSE(iframe_rfh->IsErrorDocument());
  EXPECT_FALSE(iframe_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  GURL fetch_url = https_server().GetURL("b.com", kLnaPath);
  EXPECT_EQ(true, content::EvalJs(iframe_rfh,
                                  content::JsReplace(
                                      "fetch($1).then(response => response.ok)",
                                      fetch_url)));
}

}  // namespace local_network_access
