// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <deque>
#include <memory>
#include <optional>
#include <string_view>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_clock.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/ui/web_applications/web_app_dialog_utils.h"
#include "chrome/browser/ui/web_applications/web_app_dialogs.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/model/app_installed_by.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom-shared.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test_observers.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_filter.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_params.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "chrome/browser/web_applications/web_install_service_impl.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/permissions/permission_request.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/permission_request_observer.h"
#include "components/prefs/pref_service.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/url_formatter/elide_url.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/installable/ml_installability_promoter.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/expectation_handler.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/network_switches.h"
#include "skia/ext/image_operations.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/use_counter/metrics/webdx_feature.mojom.h"
#include "ui/base/models/image_model.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/dialog_test.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "chrome/test/base/testing_profile.h"
#include "components/user_manager/user_names.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/views/web_apps/web_app_install_flow_dialog_delegate.h"
#include "components/remote_cocoa/browser/window.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/policy_constants.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

namespace web_app {
namespace {

constexpr char kAbortError[] = "AbortError";
constexpr char kDataError[] = "DataError";
constexpr char kSecurityError[] = "SecurityError";
constexpr int kMaxInstalledBySize = 10;
constexpr char kTestPageWithId[] = "/banners/manifest_with_id_test_page.html";
constexpr char kValidManifestNoId[] = "/banners/manifest.json";
constexpr char kValidManifestWithId[] = "/banners/manifest_with_id.json";
constexpr char kContentTypeManifest[] = R"({
  "name": "Content-Type test app",
  "id": "/content-type-app",
  "start_url": "/banners/manifest_with_id_test_page.html",
  "display": "standalone",
  "icons": [{
    "src": "/banners/image-512px.png",
    "sizes": "512x512",
    "type": "image/png"
  }]
})";
constexpr char kCrossOriginManifestPath[] =
    "/controlled_cross_origin_manifest.webmanifest";
constexpr char kCrossOriginManifestCookie[] =
    "manifest_cookie=1; SameSite=None; Secure";
constexpr char kCrossOriginManifestIdPath[] = "/cross-origin-app";
constexpr char kCrossOriginManifestStartUrlPath[] =
    "/banners/manifest_with_id_test_page.html";
constexpr webapps::WebappInstallSource kInstallSource =
    webapps::WebappInstallSource::WEB_INSTALL;
constexpr apps::LaunchSource kLaunchSource =
    apps::LaunchSource::kFromWebInstallApi;
constexpr char kInstallDialogWidgetName[] = "WebAppInstallFlowDialog";

// Records whether a named widget is ever shown. Construct it before firing the
// install and query `shown()` afterwards. Defaults to watching the install
// flow dialog.
class WebInstallDialogShownWatcher {
 public:
  explicit WebInstallDialogShownWatcher(
      std::string widget_name = kInstallDialogWidgetName)
      : widget_name_(std::move(widget_name)) {
    observer_.set_shown_callback(
        base::BindLambdaForTesting([this](views::Widget* widget) {
          if (widget->GetName() == widget_name_) {
            shown_ = true;
          }
        }));
  }

  bool shown() const { return shown_; }

 private:
  const std::string widget_name_;
  bool shown_ = false;
  views::AnyWidgetObserver observer_{views::test::AnyWidgetTestPasskey{}};
};

// Records the RequestType of each permission prompt surfaced on a WebContents.
class PermissionRequestTypeRecorder
    : public permissions::PermissionRequestManager::Observer {
 public:
  explicit PermissionRequestTypeRecorder(content::WebContents* web_contents) {
    auto* manager =
        permissions::PermissionRequestManager::FromWebContents(web_contents);
    CHECK(manager);
    observation_.Observe(manager);
  }

  void OnPromptAdded() override {
    for (const auto& request : observation_.GetSource()->Requests()) {
      shown_request_types_.push_back(request->request_type());
    }
  }

  void OnPermissionRequestManagerDestructed() override { observation_.Reset(); }

  const std::vector<permissions::RequestType>& shown_request_types() const {
    return shown_request_types_;
  }

 private:
  base::ScopedObservation<permissions::PermissionRequestManager,
                          permissions::PermissionRequestManager::Observer>
      observation_{this};
  std::vector<permissions::RequestType> shown_request_types_;
};

// Telemetry emitted by the manifest URL install flow.
constexpr char kInstallResultUma[] = "WebApp.WebInstallApi.Result";
constexpr char kInstallTypeUma[] = "WebApp.WebInstallApi.InstallType";
constexpr char kVariantedInstallResultUma[] =
    "WebApp.WebInstallService.Api.Result";
constexpr char kVariantedInstallTypeUma[] =
    "WebApp.WebInstallService.Api.InstallType";
constexpr char kRequestingPageUkm[] = "ResultByRequestingPage";
constexpr char kInstalledAppUkm[] = "ResultByInstalledApp";

// Browser tests for the navigator.install({manifest: ...}) flow.
// These require a real renderer because manifest parsing uses the
// ManifestManager mojo interface via ParseManifestFromStringJob.
class WebInstallFromManifestBrowserTest : public WebAppBrowserTestBase {
 public:
  WebInstallFromManifestBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        blink::features::kWebAppInstallation);
  }

  void SetUpOnMainThread() override {
    // Register a handler for dynamic test-specific responses (e.g., invalid
    // JSON). For recognized paths it returns a response; for everything else
    // it returns nullptr and the server falls through to serve static files.
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        &WebInstallFromManifestBrowserTest::HandleDynamicRequest,
        base::Unretained(this)));
    WebAppBrowserTestBase::SetUpOnMainThread();
    // A second HTTPS server for tests that require an independent origin.
    secondary_server_.AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(secondary_server_.Start());
  }

  content::WebContents* web_contents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  void NavigateToValidUrl(BrowserWindowInterface* test_browser = nullptr) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        test_browser ? test_browser : browser(),
        embedded_https_test_server().GetURL("/simple.html")));
  }

  // Calls navigator.install({manifest: manifest_url}) with a user gesture.
  bool TryInstallFromManifest(const GURL& manifest_url,
                              content::WebContents* contents = nullptr) {
    content::WebContents* wc = contents ? contents : web_contents();
    const std::string script = content::JsReplace(
        "navigator.install({manifest: $1})"
        ".then(result => { webInstallResult = result; })"
        ".catch(error => { webInstallError = error; });",
        manifest_url.spec());
    return content::ExecJs(wc, script);
  }

  // Calls navigator.install({manifest: manifest_url, manifestId: manifest_id})
  // with a user gesture.
  bool TryInstallFromManifestWithId(const GURL& manifest_url,
                                    const GURL& manifest_id,
                                    content::WebContents* contents = nullptr) {
    content::WebContents* wc = contents ? contents : web_contents();
    const std::string script = content::JsReplace(
        "navigator.install({manifest: $1, manifestId: $2})"
        ".then(result => { webInstallResult = result; })"
        ".catch(error => { webInstallError = error; });",
        manifest_url.spec(), manifest_id.spec());
    return content::ExecJs(wc, script);
  }

  // Calls navigator.install({manifest: manifest_url}) without resolving the
  // returned promise. For tests that
  // interrupt the flow (navigate away, close the tab, or inspect the dialog).
  bool FireInstallFromManifestNoResolve(
      const GURL& manifest_url,
      content::WebContents* contents = nullptr) {
    content::WebContents* wc = contents ? contents : web_contents();
    const std::string script = content::JsReplace(
        "navigator.install({manifest: $1})"
        ".then(result => { webInstallResult = result; })"
        ".catch(error => { webInstallError = error; });",
        manifest_url.spec());
    return content::ExecJs(wc, script,
                           content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES);
  }

  bool FireInstallFromManifestNoResolve(
      const GURL& manifest_url,
      const GURL& manifest_id,
      content::WebContents* contents = nullptr) {
    content::WebContents* wc = contents ? contents : web_contents();
    const std::string script = content::JsReplace(
        "navigator.install({manifest: $1, manifestId: $2})"
        ".then(result => { webInstallResult = result; })"
        ".catch(error => { webInstallError = error; });",
        manifest_url.spec(), manifest_id.spec());
    return content::ExecJs(wc, script,
                           content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES);
  }

  bool ResultExists(content::WebContents* contents = nullptr) {
    content::WebContents* wc = contents ? contents : web_contents();
    return content::ExecJs(wc, "webInstallResult");
  }

  bool ErrorExists(content::WebContents* contents = nullptr) {
    content::WebContents* wc = contents ? contents : web_contents();
    return content::ExecJs(wc, "webInstallError");
  }

  std::string GetErrorName(content::WebContents* contents = nullptr) {
    content::WebContents* wc = contents ? contents : web_contents();
    return content::EvalJs(wc, "webInstallError.name").ExtractString();
  }

  // Sets a dynamic manifest response for /dynamic_manifest.json.
  void SetDynamicManifestResponse(
      const std::string& json,
      std::optional<std::string> content_type = "application/json") {
    dynamic_manifest_json_ = json;
    dynamic_manifest_content_type_ = std::move(content_type);
  }

  // When the permission prompt shows, it must be granted or denied.
  void SetPermissionResponse(bool permission_granted,
                             content::WebContents* contents = nullptr) {
    permissions::PermissionRequestManager::AutoResponseType response =
        permission_granted
            ? permissions::PermissionRequestManager::AutoResponseType::
                  ACCEPT_ALL
            : permissions::PermissionRequestManager::AutoResponseType::DENY_ALL;

    permissions::PermissionRequestManager::FromWebContents(
        contents ? contents : web_contents())
        ->set_auto_response_for_test(response);
  }

  std::deque<AppInstalledBy> GetInstalledBy(const webapps::AppId& app_id) {
    const WebApp* app = provider().registrar_unsafe().GetAppById(app_id);
    CHECK(app);
    return app->installed_by();
  }

 protected:
  net::EmbeddedTestServer secondary_server_{
      net::EmbeddedTestServer::TYPE_HTTPS};

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleDynamicRequest(
      const net::test_server::HttpRequest& request) {
    // A top-level document that disallows the "web-app-installation" feature
    // via its Permissions-Policy response header.
    if (request.relative_url == "/disallow_web_install.html") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Permissions-Policy",
                                "web-app-installation=()");
      response->set_content("<!doctype html><title>no install</title>");
      return response;
    }
    if (request.relative_url == "/current_document_no_id.html") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content(
          "<!doctype html><link rel=\"manifest\" "
          "href=\"/banners/manifest.json\">");
      return response;
    }
    if (request.relative_url == "/current_document_dynamic_manifest.html") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content(
          "<!doctype html><link rel=\"manifest\" "
          "href=\"/dynamic_manifest.json\">");
      return response;
    }
    if (request.relative_url == "/dynamic_manifest.json") {
      if (!dynamic_manifest_content_type_) {
        // BasicHttpResponse always sends Content-Type, even when empty. Use
        // RawHttpResponse to omit the header entirely.
        return std::make_unique<net::test_server::RawHttpResponse>(
            "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                base::NumberToString(dynamic_manifest_json_.size()),
            dynamic_manifest_json_);
      }
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type(*dynamic_manifest_content_type_);
      response->set_content(dynamic_manifest_json_);
      return response;
    }
    return nullptr;
  }

  std::string dynamic_manifest_json_;
  std::optional<std::string> dynamic_manifest_content_type_ =
      "application/json";
  base::test::ScopedFeatureList scoped_feature_list_;
};

class WebInstallManifestContentTypeBrowserTest
    : public WebInstallFromManifestBrowserTest,
      public testing::WithParamInterface<const char*> {};

IN_PROC_BROWSER_TEST_P(WebInstallManifestContentTypeBrowserTest,
                       JsonContentType_Succeeds) {
  SetDynamicManifestResponse(kContentTypeManifest, GetParam());
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  auto auto_accept_pwa = web_app::SetPwaInstallationAutoRespondForTesting(
      web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL("/dynamic_manifest.json")));

  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
  const webapps::AppId app_id = GenerateAppIdFromManifestId(webapps::ManifestId(
      embedded_https_test_server().GetURL("/content-type-app")));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebInstallManifestContentTypeBrowserTest,
                         testing::Values("application/json",
                                         "application/manifest+json",
                                         "application/vnd.example+json"));

// Valid manifest with custom id, no id option provided.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       ManifestOnly_Succeeds) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  permissions::PermissionRequestObserver observer(web_contents());
  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL(kValidManifestWithId)));
  observer.Wait();

  // The permission prompt must have been surfaced before granting.
  EXPECT_TRUE(observer.request_shown());

  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
  EXPECT_FALSE(
      content::EvalJs(web_contents(), "'manifestId' in webInstallResult")
          .ExtractBool());

  // Verify the app is registered.
  GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  webapps::AppId app_id =
      web_app::GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Verify the app is correctly attributed to the document that called
  // navigator.install, i.e. the current committed URL.
  std::deque<AppInstalledBy> installed_by = GetInstalledBy(app_id);
  ASSERT_EQ(installed_by.size(), 1u);
  EXPECT_FALSE(installed_by.front().install_api_call_time().is_null());
  EXPECT_EQ(installed_by.front().requesting_url(),
            web_contents()->GetLastCommittedURL());

  test::CompletePageLoadForAllWebContents();
  histograms.ExpectUniqueSample("WebApp.Install.Source.Success", kInstallSource,
                                1);
  histograms.ExpectUniqueSample(
      "WebApp.InstallCommand.InstallFromManifestUrl.ResultCode",
      webapps::InstallResultCode::kSuccessNewInstall, 1);
  histograms.ExpectUniqueSample("WebApp.LaunchSource", kLaunchSource, 1);
  histograms.ExpectUniqueSample("WebApp.NewCraftedAppInstalled.ByUser",
                                /*sample=*/true, 1);
  histograms.ExpectBucketCount("Blink.UseCounter.WebDXFeatures",
                               blink::mojom::WebDXFeature::kNavigatorInstall,
                               1);

  // Web Install service telemetry: install succeeded end-to-end, so both
  // UKMs record kSuccess and the type/result UMA record accordingly.
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kSuccess, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kSuccess));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kSuccess));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

// Valid manifest with custom id, matching id option.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       ManifestAndId_Succeeds) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  // kValidManifestWithId has "id": "some_id", which resolves relative to
  // the manifest URL's origin.
  GURL manifest_id = embedded_https_test_server().GetURL("/some_id");

  permissions::PermissionRequestObserver observer(web_contents());
  ASSERT_TRUE(TryInstallFromManifestWithId(
      embedded_https_test_server().GetURL(kValidManifestWithId), manifest_id));
  observer.Wait();

  // The permission prompt must have been surfaced before granting.
  EXPECT_TRUE(observer.request_shown());

  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());

  // Verify the app is registered.
  webapps::AppId app_id =
      web_app::GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Verify the app is correctly attributed to the document that called
  // navigator.install, i.e. the current committed URL.
  std::deque<AppInstalledBy> installed_by = GetInstalledBy(app_id);
  ASSERT_EQ(installed_by.size(), 1u);
  EXPECT_FALSE(installed_by.front().install_api_call_time().is_null());
  EXPECT_EQ(installed_by.front().requesting_url(),
            web_contents()->GetLastCommittedURL());

  test::CompletePageLoadForAllWebContents();
  histograms.ExpectUniqueSample("WebApp.Install.Source.Success", kInstallSource,
                                1);
  histograms.ExpectUniqueSample(
      "WebApp.InstallCommand.InstallFromManifestUrl.ResultCode",
      webapps::InstallResultCode::kSuccessNewInstall, 1);
  histograms.ExpectUniqueSample("WebApp.LaunchSource", kLaunchSource, 1);
  histograms.ExpectUniqueSample("WebApp.NewCraftedAppInstalled.ByUser",
                                /*sample=*/true, 1);
  histograms.ExpectBucketCount("Blink.UseCounter.WebDXFeatures",
                               blink::mojom::WebDXFeature::kNavigatorInstall,
                               1);

  // Web Install service telemetry: install succeeded end-to-end, so both
  // UKMs record kSuccess and the type/result UMA record accordingly.
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kSuccess, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kSuccess));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kSuccess));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       RelativeManifest_Succeeds) {
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  permissions::PermissionRequestObserver observer(web_contents());
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      content::JsReplace("navigator.install({manifest: $1})"
                         ".then(result => { webInstallResult = result; })"
                         ".catch(error => { webInstallError = error; });",
                         kValidManifestWithId)));
  observer.Wait();

  EXPECT_TRUE(observer.request_shown());
  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());

  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

// Id attribute is resolved against the base URL, not the document URL.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       ManifestAndRelativeId_Succeeds) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL("/banners/manifest_test_page.html")));
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const base = document.createElement('base');"
                              "base.href = '/';"
                              "document.head.appendChild(base);"));
  // Ensure the document URL and base URL resolve the id differently, so the
  // test would detect use of the wrong base.
  EXPECT_EQ(content::EvalJs(web_contents(),
                            "new URL('some_id', document.URL).pathname"),
            "/banners/some_id");
  EXPECT_EQ(content::EvalJs(web_contents(),
                            "new URL('some_id', document.baseURI).pathname"),
            "/some_id");
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  permissions::PermissionRequestObserver observer(web_contents());
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      content::JsReplace(
          "navigator.install({manifest: $1, manifestId: $2})"
          ".then(result => { webInstallResult = result; })"
          ".catch(error => { webInstallError = error; });",
          embedded_https_test_server().GetURL(kValidManifestWithId).spec(),
          "some_id")));
  observer.Wait();

  EXPECT_TRUE(observer.request_shown());
  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());

  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

class WebInstallFromCrossOriginManifestBrowserTest
    : public WebInstallFromManifestBrowserTest {
 protected:
  static constexpr char kCrossOriginManifest[] = R"json({
    "name": "Cross-origin manifest app",
    "id": "/cross-origin-app",
    "start_url": "/banners/manifest_with_id_test_page.html",
    "scope": "/",
    "display": "standalone",
    "icons": [{
      "src": "/banners/image-512px.png",
      "sizes": "512x512",
      "type": "image/png"
    }]
  })json";

  net::test_server::ExpectationHandler& manifest_handler() {
    return manifest_handler_;
  }

 private:
  net::test_server::ExpectationHandler manifest_handler_{&secondary_server_};
};

IN_PROC_BROWSER_TEST_F(WebInstallFromCrossOriginManifestBrowserTest,
                       ManifestOnly_Succeeds) {
  // Navigate to a.test and use a manifest on b.test so the manifest fetch is
  // both cross-origin and cross-site.
  const GURL initiating_url =
      embedded_https_test_server().GetURL("a.test", "/simple.html");
  const GURL manifest_url =
      secondary_server_.GetURL("b.test", kCrossOriginManifestPath);
  const GURL manifest_id = manifest_url.Resolve(kCrossOriginManifestIdPath);

  // Allow third-party cookies and seed b.test with an eligible cookie so the
  // request assertion below detects a credentialed manifest fetch.
  profile()->GetPrefs()->SetInteger(
      prefs::kCookieControlsMode,
      static_cast<int>(content_settings::CookieControlsMode::kOff));
  ASSERT_TRUE(
      content::SetCookie(profile(), manifest_url, kCrossOriginManifestCookie));

  ASSERT_FALSE(url::Origin::Create(initiating_url)
                   .IsSameOriginWith(url::Origin::Create(manifest_url)));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initiating_url));
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  // Send no Access-Control-Allow-Origin header. Arbitrary manifest servers do
  // not need to opt in to this browser-owned fetch.
  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  manifest_handler()
      .OnRequest(kCrossOriginManifestPath)
      .RespondWith(net::HTTP_OK, "application/manifest+json",
                   kCrossOriginManifest)
      .SetValue(request_future);

  // Start an install using only the manifest URL.
  permissions::PermissionRequestObserver observer(web_contents());
  ASSERT_TRUE(FireInstallFromManifestNoResolve(manifest_url));

  // Verify the browser-owned GET reached b.test without Origin, Referer, or
  // Cookie headers.
  ASSERT_TRUE(request_future.Wait());
  const net::test_server::HttpRequest& request = request_future.Get();
  EXPECT_EQ(request.method, net::test_server::METHOD_GET);
  const auto host = request.headers.find("Host");
  ASSERT_NE(host, request.headers.end());
  EXPECT_EQ(host->second,
            "b.test:" + base::NumberToString(secondary_server_.port()));
  EXPECT_FALSE(request.headers.contains("Origin"));
  EXPECT_FALSE(request.headers.contains("Referer"));
  EXPECT_FALSE(request.headers.contains("Cookie"));
  const auto sec_fetch_site = request.headers.find("Sec-Fetch-Site");
  ASSERT_NE(sec_fetch_site, request.headers.end());
  EXPECT_EQ(sec_fetch_site->second, "cross-site");
  observer.Wait();

  // Wait for installation to complete and verify the API call succeeded.
  EXPECT_TRUE(observer.request_shown());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents(),
                           "typeof webInstallResult !== 'undefined' || "
                           "typeof webInstallError !== 'undefined'")
        .ExtractBool();
  }));
  ASSERT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
  EXPECT_FALSE(
      content::EvalJs(web_contents(), "'manifestId' in webInstallResult")
          .ExtractBool());

  // Verify the installed app uses the manifest's identity and start URL.
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  ASSERT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  EXPECT_EQ(provider().registrar_unsafe().GetAppStartUrl(app_id),
            manifest_url.Resolve(kCrossOriginManifestStartUrlPath));

  // Verify the install is attributed to the initiating page on a.test.
  const std::deque<AppInstalledBy> installed_by = GetInstalledBy(app_id);
  ASSERT_EQ(installed_by.size(), 1u);
  EXPECT_EQ(installed_by.front().requesting_url(), initiating_url);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromCrossOriginManifestBrowserTest,
                       ManifestAndId_Succeeds) {
  // Navigate to a.test and use a manifest on b.test so the manifest fetch is
  // both cross-origin and cross-site.
  const GURL initiating_url =
      embedded_https_test_server().GetURL("a.test", "/simple.html");
  const GURL manifest_url =
      secondary_server_.GetURL("b.test", kCrossOriginManifestPath);
  const GURL manifest_id = manifest_url.Resolve(kCrossOriginManifestIdPath);

  // Allow third-party cookies and seed b.test with an eligible cookie so the
  // request assertion below detects a credentialed manifest fetch.
  profile()->GetPrefs()->SetInteger(
      prefs::kCookieControlsMode,
      static_cast<int>(content_settings::CookieControlsMode::kOff));
  ASSERT_TRUE(
      content::SetCookie(profile(), manifest_url, kCrossOriginManifestCookie));

  ASSERT_FALSE(url::Origin::Create(initiating_url)
                   .IsSameOriginWith(url::Origin::Create(manifest_url)));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initiating_url));
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  // Send no Access-Control-Allow-Origin header. Arbitrary manifest servers do
  // not need to opt in to this browser-owned fetch.
  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  manifest_handler()
      .OnRequest(kCrossOriginManifestPath)
      .RespondWith(net::HTTP_OK, "application/manifest+json",
                   kCrossOriginManifest)
      .SetValue(request_future);

  // Start an install using both the manifest URL and manifest ID.
  permissions::PermissionRequestObserver observer(web_contents());
  ASSERT_TRUE(FireInstallFromManifestNoResolve(manifest_url, manifest_id));

  // Verify the browser-owned GET reached b.test without Origin, Referer, or
  // Cookie headers.
  ASSERT_TRUE(request_future.Wait());
  const net::test_server::HttpRequest& request = request_future.Get();
  EXPECT_EQ(request.method, net::test_server::METHOD_GET);
  const auto host = request.headers.find("Host");
  ASSERT_NE(host, request.headers.end());
  EXPECT_EQ(host->second,
            "b.test:" + base::NumberToString(secondary_server_.port()));
  EXPECT_FALSE(request.headers.contains("Origin"));
  EXPECT_FALSE(request.headers.contains("Referer"));
  EXPECT_FALSE(request.headers.contains("Cookie"));
  const auto sec_fetch_site = request.headers.find("Sec-Fetch-Site");
  ASSERT_NE(sec_fetch_site, request.headers.end());
  EXPECT_EQ(sec_fetch_site->second, "cross-site");
  observer.Wait();

  // Wait for installation to complete and verify the API call succeeded.
  EXPECT_TRUE(observer.request_shown());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents(),
                           "typeof webInstallResult !== 'undefined' || "
                           "typeof webInstallError !== 'undefined'")
        .ExtractBool();
  }));
  ASSERT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
  EXPECT_FALSE(
      content::EvalJs(web_contents(), "'manifestId' in webInstallResult")
          .ExtractBool());

  // Verify the installed app uses the manifest's identity and start URL.
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  ASSERT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  EXPECT_EQ(provider().registrar_unsafe().GetAppStartUrl(app_id),
            manifest_url.Resolve(kCrossOriginManifestStartUrlPath));

  // Verify the install is attributed to the initiating page on a.test.
  const std::deque<AppInstalledBy> installed_by = GetInstalledBy(app_id);
  ASSERT_EQ(installed_by.size(), 1u);
  EXPECT_EQ(installed_by.front().requesting_url(), initiating_url);
}

// Verifies Local Network Access enforcement on public -> loopback manifest
// fetches via WebInstallManifestFetcher (https://crbug.com/574375869).
class WebInstallFromManifestLocalNetworkAccessBrowserTest
    : public WebInstallFromCrossOriginManifestBrowserTest {
 public:
  WebInstallFromManifestLocalNetworkAccessBrowserTest() {
    lna_feature_list_.InitAndEnableFeatureWithParameters(
        network::features::kLocalNetworkAccessChecks,
        {{"LocalNetworkAccessChecksWarn", "false"}});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebInstallFromCrossOriginManifestBrowserTest::SetUpCommandLine(
        command_line);
    ASSERT_TRUE(embedded_https_test_server().InitializeAndListen());
    // Treat `embedded_https_test_server()` as IPAddressSpace::kPublic while
    // `secondary_server_` remains on 127.0.0.1 (IPAddressSpace::kLoopback).
    command_line->AppendSwitchASCII(
        network::switches::kIpAddressSpaceOverrides,
        base::StrCat({embedded_https_test_server().host_port_pair().ToString(),
                      "=public"}));
  }

  void SetUpOnMainThread() override {
    WebInstallFromCrossOriginManifestBrowserTest::SetUpOnMainThread();
    embedded_https_test_server().StartAcceptingConnections();
  }

 private:
  base::test::ScopedFeatureList lna_feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestLocalNetworkAccessBrowserTest,
                       PublicToLoopbackManifestFetch_BlockedByLna) {
  const GURL initiating_url =
      embedded_https_test_server().GetURL("a.test", "/simple.html");
  const GURL loopback_manifest_url =
      secondary_server_.GetURL("b.test", kCrossOriginManifestPath);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initiating_url));
  SetPermissionResponse(/*permission_granted=*/false);
  PermissionRequestTypeRecorder recorder(web_contents());

  // Denying the LNA permission prompt blocks the public -> loopback connection
  // before any HTTP request is transmitted, without showing the Web Install
  // permission prompt.
  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  manifest_handler()
      .OnRequest(kCrossOriginManifestPath)
      .RespondWith(net::HTTP_OK, "application/manifest+json",
                   kCrossOriginManifest)
      .SetValue(request_future);

  ASSERT_TRUE(TryInstallFromManifest(loopback_manifest_url));

  EXPECT_THAT(recorder.shown_request_types(),
              testing::ElementsAre(permissions::RequestType::kLoopbackNetwork));
  EXPECT_FALSE(request_future.IsReady());
  EXPECT_FALSE(ResultExists());
  ASSERT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kDataError);
}

IN_PROC_BROWSER_TEST_F(
    WebInstallFromManifestLocalNetworkAccessBrowserTest,
    PublicToLoopbackManifestFetch_AllowedWhenLnaPermissionGranted) {
  const GURL initiating_url =
      embedded_https_test_server().GetURL("a.test", "/simple.html");
  const GURL loopback_manifest_url =
      secondary_server_.GetURL("b.test", kCrossOriginManifestPath);
  const GURL manifest_id =
      loopback_manifest_url.Resolve(kCrossOriginManifestIdPath);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initiating_url));
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  PermissionRequestTypeRecorder recorder(web_contents());

  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  manifest_handler()
      .OnRequest(kCrossOriginManifestPath)
      .RespondWith(net::HTTP_OK, "application/manifest+json",
                   kCrossOriginManifest)
      .SetValue(request_future);

  ASSERT_TRUE(FireInstallFromManifestNoResolve(loopback_manifest_url));

  ASSERT_TRUE(request_future.Wait());
  const net::test_server::HttpRequest& request = request_future.Get();
  const auto sec_fetch_site = request.headers.find("Sec-Fetch-Site");
  ASSERT_NE(sec_fetch_site, request.headers.end());
  EXPECT_EQ(sec_fetch_site->second, "cross-site");

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents(),
                           "typeof webInstallResult !== 'undefined' || "
                           "typeof webInstallError !== 'undefined'")
        .ExtractBool();
  }));
  EXPECT_THAT(
      recorder.shown_request_types(),
      testing::ElementsAre(permissions::RequestType::kLoopbackNetwork,
                           permissions::RequestType::kWebAppInstallation));
  ASSERT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());

  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

class WebInstallFromManifestConnectionAllowlistBrowserTest
    : public WebInstallFromCrossOriginManifestBrowserTest {
 public:
  WebInstallFromManifestConnectionAllowlistBrowserTest() {
    allowlist_feature_list_.InitAndEnableFeature(
        network::features::kConnectionAllowlists);
  }

  void SetUpOnMainThread() override {
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.relative_url != "/connection_allowlist_page.html") {
            return nullptr;
          }
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          response->AddCustomHeader("Connection-Allowlist",
                                    "(response-origin)");
          response->set_content(
              "<!doctype html><title>connection allowlist</title>");
          return response;
        }));
    WebInstallFromCrossOriginManifestBrowserTest::SetUpOnMainThread();
  }

 private:
  base::test::ScopedFeatureList allowlist_feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestConnectionAllowlistBrowserTest,
                       CrossOriginManifestFetch_BlockedByConnectionAllowlist) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "a.test", "/connection_allowlist_page.html")));
  SetPermissionResponse(/*permission_granted=*/true);
  PermissionRequestTypeRecorder recorder(web_contents());

  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  manifest_handler()
      .OnRequest(kCrossOriginManifestPath)
      .RespondWith(net::HTTP_OK, "application/manifest+json",
                   kCrossOriginManifest)
      .SetValue(request_future);

  ASSERT_TRUE(TryInstallFromManifest(
      secondary_server_.GetURL("b.test", kCrossOriginManifestPath)));

  EXPECT_TRUE(recorder.shown_request_types().empty());
  EXPECT_FALSE(request_future.IsReady());
  EXPECT_FALSE(ResultExists());
  ASSERT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kDataError);
}

// When the user denies the Web Install permission prompt, the install is
// rejected with AbortError.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       PermissionDenied_AbortError) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  NavigateToValidUrl();

  SetPermissionResponse(/*permission_granted=*/false);
  permissions::PermissionRequestObserver observer(web_contents());
  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL(kValidManifestWithId)));
  observer.Wait();

  // The permission prompt must have been surfaced before denial.
  EXPECT_TRUE(observer.request_shown());

  EXPECT_FALSE(ResultExists());
  EXPECT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kAbortError);

  // Parse+id validation ran before the prompt, so both UKMs record.
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kPermissionDenied, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kPermissionDenied, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kPermissionDenied));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kPermissionDenied));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       PermissionsPolicyDisallowed_SecurityError) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL("/disallow_web_install.html")));

  permissions::PermissionRequestObserver observer(web_contents());
  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  // No prompt should ever be surfaced; the rejection is synchronous.
  EXPECT_FALSE(observer.request_shown());

  EXPECT_FALSE(ResultExists());
  ASSERT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kSecurityError);

  // Blink rejects in the renderer before calling the browser, so no telemetry.
  histograms.ExpectTotalCount(kInstallResultUma, 0);
  histograms.ExpectTotalCount(kVariantedInstallResultUma, 0);
  histograms.ExpectTotalCount(kInstallTypeUma, 0);
  histograms.ExpectTotalCount(kVariantedInstallTypeUma, 0);
  EXPECT_TRUE(
      ukm_recorder
          .GetEntriesByName(ukm::builders::WebApp_WebInstall::kEntryName)
          .empty());
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       ManifestWithoutIcons_DataError) {
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/false);
  // Valid start_url/name and a custom id (so parsing and the id check pass),
  // but deliberately no "icons" member.
  SetDynamicManifestResponse(
      R"({"id": "/no-icons-app", "start_url": "/index.html",)"
      R"( "name": "No Icons App", "display": "standalone"})");

  GURL manifest_url =
      embedded_https_test_server().GetURL("/dynamic_manifest.json");

  base::HistogramTester histograms;
  permissions::PermissionRequestObserver observer(web_contents());
  WebInstallDialogShownWatcher install_dialog_watcher;
  WebInstallDialogShownWatcher launch_dialog_watcher("WebInstallLaunchDialog");
  WebInstallDialogShownWatcher unsupported_dialog_watcher(
      "WebAppInstallNotSupportedDialog");
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ASSERT_TRUE(TryInstallFromManifest(manifest_url));

  EXPECT_FALSE(observer.request_shown());
  EXPECT_FALSE(install_dialog_watcher.shown());
  EXPECT_FALSE(launch_dialog_watcher.shown());
  EXPECT_FALSE(unsupported_dialog_watcher.shown());

  EXPECT_FALSE(ResultExists());
  ASSERT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kDataError);
  EXPECT_TRUE(provider().registrar_unsafe().GetAppIds().empty());

  histograms.ExpectTotalCount(
      "WebApp.InstallCommand.InstallFromManifestUrl.ResultCode", 0);
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectUniqueSample(kInstallResultUma,
                                WebInstallServiceResult::kNoManifestIcons, 1);
  histograms.ExpectUniqueSample(kVariantedInstallResultUma,
                                WebInstallServiceResult::kNoManifestIcons, 1);
  auto ukm_entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, ukm_entries.size());
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kNoManifestIcons));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kNoManifestIcons));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       ManifestWithoutIcons_ReleasesInstallTracker) {
  NavigateToValidUrl();
  SetDynamicManifestResponse(
      R"({"id": "/no-icons-app", "start_url": "/index.html",)"
      R"( "name": "No Icons App", "display": "standalone"})");

  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL("/dynamic_manifest.json")));
  ASSERT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kDataError);

  webapps::MLInstallabilityPromoter* promoter =
      webapps::MLInstallabilityPromoter::FromWebContents(web_contents());
  ASSERT_TRUE(promoter);
  EXPECT_FALSE(promoter->HasCurrentInstall());

  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "delete window.webInstallResult; delete window.webInstallError;"));
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  SetPermissionResponse(/*permission_granted=*/true);
  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
}

// User declines the install dialog after permission is granted.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       InstallDialogDeclined_AbortError) {
  NavigateToValidUrl();

  base::AutoReset<web_app::InstallDialogTestResponse> auto_decline_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kDeny);
  SetPermissionResponse(/*permission_granted=*/true);
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  EXPECT_FALSE(ResultExists());
  EXPECT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kAbortError);

  histograms.ExpectUniqueSample(
      "WebApp.InstallCommand.InstallFromManifestUrl.ResultCode",
      webapps::InstallResultCode::kUserInstallDeclined, 1);
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectUniqueSample(kInstallResultUma,
                                WebInstallServiceResult::kCanceledByUser, 1);
  histograms.ExpectUniqueSample(kVariantedInstallResultUma,
                                WebInstallServiceResult::kCanceledByUser, 1);
  auto ukm_entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, ukm_entries.size());
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kCanceledByUser));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kCanceledByUser));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       CommandShutdown_RecordsResultMetric) {
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);

  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, kInstallDialogWidgetName);

  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  // Keep the dialog unanswered so the command is still active at shutdown.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  views::test::WidgetDestroyedWaiter destroyed(widget);

  provider().command_manager().Shutdown();

  histograms.ExpectUniqueSample(
      "WebApp.InstallCommand.InstallFromManifestUrl.ResultCode",
      webapps::InstallResultCode::kCancelledOnWebAppProviderShuttingDown, 1);
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectUniqueSample(
      kInstallResultUma, WebInstallServiceResult::kInstallCommandFailed, 1);
  histograms.ExpectUniqueSample(kVariantedInstallResultUma,
                                WebInstallServiceResult::kInstallCommandFailed,
                                1);
  auto ukm_entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, ukm_entries.size());
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kInstallCommandFailed));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kInstallCommandFailed));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[1]->source_id),
            ukm::SourceIdType::APP_ID);

  // Command shutdown does not own the UI, so close the unanswered dialog.
  views::test::CancelDialog(widget);
  destroyed.Wait();
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       ConcurrentInstalls_AbortError) {
  NavigateToValidUrl();
  GURL manifest_url = embedded_https_test_server().GetURL(kValidManifestWithId);

  SetPermissionResponse(/*permission_granted=*/true);

  // Do not wait for the promise to resolve. Wait for install #1 to reach the
  // browser and consume its activation before firing install #2.
  ASSERT_TRUE(FireInstallFromManifestNoResolve(manifest_url));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !web_contents()->GetPrimaryMainFrame()->HasTransientUserActivation();
  }));

  // Fire install #2 — should be rejected by the concurrent install guard.
  ASSERT_TRUE(TryInstallFromManifest(manifest_url));

  EXPECT_FALSE(ResultExists());
  EXPECT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kAbortError);
}

IN_PROC_BROWSER_TEST_F(
    WebInstallFromManifestBrowserTest,
    ConcurrentCurrentDocumentAndManifestInstalls_AbortError) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(kTestPageWithId)));
  SetPermissionResponse(/*permission_granted=*/true);

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "navigator.install()"
                              ".then(result => { webInstallResult = result; })"
                              ".catch(error => { webInstallError = error; });",
                              content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !web_contents()->GetPrimaryMainFrame()->HasTransientUserActivation();
  }));
  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  EXPECT_FALSE(ResultExists());
  EXPECT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kAbortError);
}

// Closing the initiating tab while the install dialog is open must close the
// dialog and prevent installation.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       TabClosedAfterDialogShown_ClosesDialog) {
  NavigateToValidUrl();
  content::WebContents* survivor = web_contents();

  // Open a second tab that will initiate and be destroyed during the install.
  ASSERT_TRUE(AddTabAtIndex(1,
                            embedded_https_test_server().GetURL("/simple.html"),
                            ui::PAGE_TRANSITION_TYPED));
  content::WebContents* install_wc =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_NE(install_wc, survivor);

  SetPermissionResponse(/*permission_granted=*/true, install_wc);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, kInstallDialogWidgetName);

  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId), install_wc));

  // Verify the dialog is shown.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  views::test::WidgetDestroyedWaiter dialog_destroyed(widget);

  // Close the initiating tab.
  content::WebContentsDestroyedWatcher destroyed_watcher(install_wc);
  browser()->tab_strip_model()->CloseWebContents(
      install_wc, TabCloseTypes::CLOSE_USER_GESTURE);
  destroyed_watcher.Wait();
  dialog_destroyed.Wait();

  // Drain the command and verify that closing the tab prevented installation.
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  EXPECT_FALSE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // The browser survived: the surviving tab is still responsive.
  EXPECT_TRUE(content::ExecJs(survivor, "true"));
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       TabClosedAfterAppCommitted_DoesNotLaunch) {
  NavigateToValidUrl();
  content::WebContents* survivor = web_contents();

  ASSERT_TRUE(AddTabAtIndex(1,
                            embedded_https_test_server().GetURL("/simple.html"),
                            ui::PAGE_TRANSITION_TYPED));
  content::WebContents* install_wc =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_NE(install_wc, survivor);

  SetPermissionResponse(/*permission_granted=*/true, install_wc);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  base::HistogramTester histograms;

  // Close the initiating tab after the app is committed to the database but
  // before FinalizeInstallJob reports completion to the command.
  base::test::TestFuture<void> initiating_tab_closed;
  WebAppInstallManagerObserverAdapter install_observer(profile());
  install_observer.SetWebAppInstalledDelegate(
      base::BindLambdaForTesting([&](const webapps::AppId& installed_app_id) {
        if (installed_app_id != app_id) {
          return;
        }
        const int index =
            browser()->tab_strip_model()->GetIndexOfWebContents(install_wc);
        if (index == TabStripModel::kNoTab) {
          ADD_FAILURE() << "Initiating tab was already detached";
          initiating_tab_closed.SetValue();
          return;
        }
        browser()->tab_strip_model()->DetachAndDeleteWebContentsAt(index);
        initiating_tab_closed.SetValue();
      }));

  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId), install_wc));
  ASSERT_TRUE(initiating_tab_closed.Wait());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectUniqueSample(
      "WebApp.InstallCommand.InstallFromManifestUrl.ResultCode",
      webapps::InstallResultCode::kCancelledDueToMainFrameNavigation, 1);
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 0);
  EXPECT_TRUE(content::ExecJs(survivor, "true"));
}

// A same-origin, but *cross-document* navigation of the initiating page
// mid-install must cancel the install - the install command is *page* scoped,
// not origin/document scoped.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       SameOriginNavigationDuringInstall_Aborts) {
  NavigateToValidUrl();

  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      web_app::GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));

  WebInstallDialogShownWatcher dialog_watcher;
  ASSERT_TRUE(FireInstallFromManifestNoResolve(manifest_url));

  // Navigate the initiating tab to a new same-origin document while the install
  // is in flight. This is cross-document (a new Page), so it destroys the page
  // that initiated the install and the document-scoped service with it.
  const GURL same_origin_url =
      embedded_https_test_server().GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), same_origin_url));
  EXPECT_EQ(url::Origin::Create(manifest_url),
            url::Origin::Create(same_origin_url));

  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  // No dialog was shown and no app was installed.
  EXPECT_FALSE(dialog_watcher.shown());
  EXPECT_FALSE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // The browser survived: the current tab is still responsive.
  EXPECT_TRUE(content::ExecJs(web_contents(), "true"));
}

class WebInstallFromManifestControlledIconBrowserTest
    : public WebInstallFromManifestBrowserTest {
 public:
  void SetUpOnMainThread() override {
    icon_response_ =
        std::make_unique<net::test_server::ControllableHttpResponse>(
            &embedded_https_test_server(), "/banners/image-512px.png");
    WebInstallFromManifestBrowserTest::SetUpOnMainThread();
  }

 protected:
  net::test_server::ControllableHttpResponse& icon_response() {
    return *icon_response_;
  }

 private:
  std::unique_ptr<net::test_server::ControllableHttpResponse> icon_response_;
};

// A cross-origin navigation after the command starts but before the install
// dialog is shown must cancel the install.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestControlledIconBrowserTest,
                       CrossOriginNavigationBeforeDialog_Aborts) {
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      web_app::GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));

  base::HistogramTester histograms;
  WebInstallDialogShownWatcher dialog_watcher;
  ASSERT_TRUE(FireInstallFromManifestNoResolve(manifest_url));

  // Waiting for an icon request proves the manifest command has started, while
  // holding the response prevents it from reaching the install dialog.
  icon_response().WaitForRequest();
  ASSERT_TRUE(
      provider().command_manager().IsInstallingForWebContents(web_contents()));
  EXPECT_FALSE(dialog_watcher.shown());

  // Navigate the initiating tab cross-origin.
  const GURL cross_origin_url = secondary_server_.GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), cross_origin_url));
  EXPECT_NE(url::Origin::Create(manifest_url),
            url::Origin::Create(cross_origin_url));

  icon_response().Done();
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  // No dialog was shown and no app was installed.
  histograms.ExpectUniqueSample(
      "WebApp.InstallCommand.InstallFromManifestUrl.ResultCode",
      webapps::InstallResultCode::kCancelledDueToMainFrameNavigation, 1);
  EXPECT_FALSE(dialog_watcher.shown());
  EXPECT_FALSE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

// Verifies the command-in-progress guard (IsInstallingForWebContents()).
// Uses the scheduler directly to skip the earlier HasCurrentInstall() guard,
// then pins the command at the dialog by not invoking acceptance.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       CreateWebAppFromManifest_CommandInProgress_Rejects) {
  const GURL test_url =
      embedded_https_test_server().GetURL("/banners/manifest_test_page.html");
  ASSERT_TRUE(NavigateAndAwaitInstallabilityCheck(browser(), test_url));

  // Hold the command open at the dialog stage by capturing (and not running)
  // its acceptance callback.
  base::RunLoop dialog_reached;
  std::unique_ptr<WebAppInstallInfo> held_info;
  WebAppInstallationAcceptanceCallback held_acceptance;
  auto dialog_callback = base::BindLambdaForTesting(
      [&](base::WeakPtr<WebAppScreenshotFetcher>, content::WebContents*,
          std::unique_ptr<WebAppInstallInfo> web_app_info,
          WebAppInstallationAcceptanceCallback acceptance_callback) {
        held_info = std::move(web_app_info);
        held_acceptance = std::move(acceptance_callback);
        dialog_reached.Quit();
      });

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      install_future;
  provider().scheduler().FetchManifestAndInstall(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON,
      web_contents()->GetWeakPtr(), std::move(dialog_callback),
      install_future.GetCallback(), FallbackBehavior::kCraftedManifestOnly);

  // Wait until the command reaches the dialog stage; it is now in progress for
  // this WebContents.
  dialog_reached.Run();
  ASSERT_TRUE(
      provider().command_manager().IsInstallingForWebContents(web_contents()));

  // The earlier HasCurrentInstall() guard must NOT be the one that fires: a
  // directly-scheduled command does not register a current ML install.
  webapps::MLInstallabilityPromoter* promoter =
      webapps::MLInstallabilityPromoter::FromWebContents(web_contents());
  ASSERT_TRUE(promoter);
  ASSERT_FALSE(promoter->HasCurrentInstall());

  // A direct CreateWebAppFromManifest() call must now short-circuit on the
  // command-in-progress guard, running its callback exactly once.
  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      guard_future;
  EXPECT_FALSE(CreateWebAppFromManifest(
      web_contents(), webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON,
      guard_future.GetCallback()));
  EXPECT_TRUE(guard_future.Get<webapps::AppId>().empty());
  EXPECT_EQ(guard_future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kInstallAlreadyInProgress);

  // Release the held command so it completes, for clean teardown.
  AdaptToLaunchOnInstallSuccess(std::move(held_acceptance))
      .Run(/*accept=*/true, std::move(held_info));
  ASSERT_TRUE(install_future.Wait());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
}

// Navigating the initiating page cross-origin *after* the
// install dialog is already showing must close the dialog and not install the
// app.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       CrossOriginNavigationAfterDialogShown_ClosesDialog) {
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      web_app::GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));

  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, kInstallDialogWidgetName);

  // With no auto-response set, the dialog stays open so we can navigate while
  // it is showing.
  ASSERT_TRUE(FireInstallFromManifestNoResolve(manifest_url));

  // Wait for the install dialog to show.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  views::test::WidgetDestroyedWaiter destroyed(widget);

  // Navigate the initiating tab cross-origin while the dialog is open.
  const GURL cross_origin_url = secondary_server_.GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), cross_origin_url));
  EXPECT_NE(url::Origin::Create(manifest_url),
            url::Origin::Create(cross_origin_url));

  // The dialog must close in response to the navigation.
  destroyed.Wait();

  // Drain any in-flight commands and confirm no app was installed.
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  EXPECT_FALSE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

// The install API is page-scoped. A cross-document navigation before the
// captured show runs must cancel the install and not show the dialog over
// the new page.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       InstallAPI_CrossDocumentNavigation_DoesNotShow) {
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));

  // Capture the dialog show after the command's last page check.
  base::OnceClosure captured_show;
  auto capture = CaptureInstallDialogShowForTesting(&captured_show);
  WebInstallDialogShownWatcher dialog_watcher;
  base::HistogramTester histograms;

  ASSERT_TRUE(FireInstallFromManifestNoResolve(manifest_url));

  // Wait until the show is captured. The command has already passed its last
  // page check.
  ASSERT_TRUE(base::test::RunUntil([&]() { return !captured_show.is_null(); }));

  // Navigate the initiating tab cross-origin before the captured show runs.
  const GURL cross_origin_url = secondary_server_.GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), cross_origin_url));
  EXPECT_NE(url::Origin::Create(manifest_url),
            url::Origin::Create(cross_origin_url));

  // Run the captured show. The acceptance callback is already cancelled, so
  // the dialog must not appear.
  std::move(captured_show).Run();
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  // No dialog was shown and no app was installed.
  histograms.ExpectUniqueSample(
      "WebApp.InstallCommand.InstallFromManifestUrl.ResultCode",
      webapps::InstallResultCode::kCancelledDueToMainFrameNavigation, 1);
  EXPECT_FALSE(dialog_watcher.shown());
  EXPECT_FALSE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

// The install prompt allows same-origin navigations. A same-origin navigation
// before the captured show runs should continue to show the dialog.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       InstallPrompt_SameOriginNavigation_Shows) {
  const GURL test_url =
      embedded_https_test_server().GetURL("/banners/manifest_test_page.html");
  ASSERT_TRUE(NavigateAndAwaitInstallabilityCheck(browser(), test_url));

  // Capture the dialog show so a same-origin navigation can land first.
  base::OnceClosure captured_show;
  auto capture = CaptureInstallDialogShowForTesting(&captured_show);
  WebInstallDialogShownWatcher dialog_watcher;
  base::AutoReset<InstallDialogTestResponse> auto_accept =
      SetPwaInstallationAutoRespondForTesting(
          InstallDialogTestResponse::kAcceptAndLaunch);

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      install_future;
  ASSERT_TRUE(CreateWebAppFromManifest(
      web_contents(), webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON,
      install_future.GetCallback()));

  // Wait until the show is captured.
  ASSERT_TRUE(base::test::RunUntil([&]() { return !captured_show.is_null(); }));

  // Navigate the initiating tab same-origin.
  const GURL same_origin_url =
      embedded_https_test_server().GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), same_origin_url));
  EXPECT_EQ(url::Origin::Create(test_url),
            url::Origin::Create(same_origin_url));

  // Run the captured show. The acceptance callback is still valid, so the
  // dialog should appear.
  std::move(captured_show).Run();
  ASSERT_TRUE(base::test::RunUntil([&]() { return dialog_watcher.shown(); }));
  ASSERT_TRUE(install_future.Wait());
  EXPECT_EQ(install_future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kSuccessNewInstall);
}

// The install prompt aborts cross-origin navigations. A cross-origin
// navigation before the captured show runs must cancel the install and not
// show the dialog over the new page.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       InstallPrompt_CrossOriginNavigation_DoesNotShow) {
  // Start on a.test so the later navigation to b.test is both cross-origin
  // and cross-site.
  const GURL test_url = embedded_https_test_server().GetURL(
      "a.test", "/banners/manifest_test_page.html");
  ASSERT_TRUE(NavigateAndAwaitInstallabilityCheck(browser(), test_url));

  // Capture the dialog show after the command's last page check.
  base::OnceClosure captured_show;
  auto capture = CaptureInstallDialogShowForTesting(&captured_show);
  WebInstallDialogShownWatcher dialog_watcher;
  base::HistogramTester histograms;

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      install_future;
  ASSERT_TRUE(CreateWebAppFromManifest(
      web_contents(), webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON,
      install_future.GetCallback()));

  // Wait until the show is captured. The command has already passed its last
  // page check.
  ASSERT_TRUE(base::test::RunUntil([&]() { return !captured_show.is_null(); }));

  // Navigate the initiating tab cross-origin before the captured show runs.
  const GURL cross_origin_url =
      secondary_server_.GetURL("b.test", "/simple.html");
  ASSERT_FALSE(url::Origin::Create(test_url).IsSameOriginWith(
      url::Origin::Create(cross_origin_url)));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), cross_origin_url));

  // Run the captured show. The acceptance callback is already cancelled, so
  // the dialog must not appear.
  std::move(captured_show).Run();
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  // No dialog was shown and the install was cancelled.
  histograms.ExpectUniqueSample(
      "WebApp.InstallCommand.FetchManifestAndInstall.ResultCode",
      webapps::InstallResultCode::kCancelledDueToMainFrameNavigation, 1);
  EXPECT_FALSE(dialog_watcher.shown());
  ASSERT_TRUE(install_future.Wait());
  EXPECT_EQ(install_future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kCancelledDueToMainFrameNavigation);
}

///////////////////////////////////////////////////////////////////////////////
// Collection of tests for calling `navigator.install({manifest: ...})` for an
// app that is already installed. In these cases we show the
// `WebAppLaunchDialog` to let the user launch the app instead of attempting to
// install it again.
///////////////////////////////////////////////////////////////////////////////

class WebInstallFromManifestBackForwardCacheBrowserTest
    : public WebInstallFromManifestBrowserTest {
 public:
  WebInstallFromManifestBackForwardCacheBrowserTest() {
    back_forward_cache_feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

  void SetUpOnMainThread() override {
    manifest_response_ =
        std::make_unique<net::test_server::ControllableHttpResponse>(
            &embedded_https_test_server(), "/controlled_manifest.json");
    WebInstallFromManifestBrowserTest::SetUpOnMainThread();
  }

 protected:
  net::test_server::ControllableHttpResponse& manifest_response() {
    return *manifest_response_;
  }

 private:
  base::test::ScopedFeatureList back_forward_cache_feature_list_;
  std::unique_ptr<net::test_server::ControllableHttpResponse>
      manifest_response_;
};

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBackForwardCacheBrowserTest,
                       AlreadyInstalled_NavigationAwayAndBack_Aborts) {
  // Install an app.
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Fire navigator.install.
  NavigateToValidUrl();
  content::RenderFrameHostWrapper initiating_rfh(
      web_contents()->GetPrimaryMainFrame());
  WebInstallDialogShownWatcher launch_dialog_watcher("WebInstallLaunchDialog");
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL("/controlled_manifest.json")));

  // Pause the manifest response so the API request remains in flight.
  manifest_response().WaitForRequest();
  webapps::MLInstallabilityPromoter* promoter =
      webapps::MLInstallabilityPromoter::FromWebContents(web_contents());
  ASSERT_TRUE(promoter);
  ASSERT_TRUE(promoter->HasCurrentInstall());

  // Navigate away, sending the initiating RFH to the back/forward cache.
  const GURL destination_url = secondary_server_.GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), destination_url));
  ASSERT_TRUE(initiating_rfh);
  ASSERT_TRUE(initiating_rfh->IsInLifecycleState(
      content::RenderFrameHost::LifecycleState::kInBackForwardCache));

  // Navigate back, restoring the initiating page from the back/forward cache.
  // The install must still remember that its page navigated away.
  ASSERT_TRUE(content::HistoryGoBack(web_contents()));
  ASSERT_EQ(initiating_rfh.get(), web_contents()->GetPrimaryMainFrame());

  // Release the delayed manifest. The same json used by `kTestPageWithId`.
  manifest_response().Send(net::HTTP_OK, "application/manifest+json",
                           R"json({
      "id": "/some_id",
      "start_url": "/banners/manifest_with_id_test_page.html",
      "name": "Manifest test app with id specified",
      "display": "standalone",
      "icons": [{
        "src": "/banners/image-512px.png",
        "sizes": "48x48"
      }]
    })json");
  manifest_response().Done();

  // The install should abort and no app should be launched (but the app remains
  // installed).
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !promoter->HasCurrentInstall(); }));
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  EXPECT_FALSE(launch_dialog_watcher.shown());
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 0);

  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kUnexpectedFailure, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kUnexpectedFailure, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kUnexpectedFailure));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kUnexpectedFailure));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_UserAcceptsLaunchDialog) {
  // Install an app.
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Fire navigator.install.
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());

  // The app was launched via the Web Install API, not reinstalled.
  // Drain the launch command scheduled on dialog accept before waiting for
  // page loads so the newly opened app window is included.
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  test::CompletePageLoadForAllWebContents();
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 1);

  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectTotalCount("WebApp.Install.Source.Success", 0);
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(
      kInstallResultUma, WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallResultUma,
      WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_ManifestWithoutIcons_DataError) {
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  NavigateToValidUrl();
  SetDynamicManifestResponse(
      R"({"id": "/some_id",)"
      R"( "start_url": "/banners/manifest_with_id_test_page.html",)"
      R"( "name": "Manifest test app with id specified", "icons": []})");

  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  permissions::PermissionRequestObserver observer(web_contents());
  WebInstallDialogShownWatcher launch_dialog_watcher("WebInstallLaunchDialog");
  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL("/dynamic_manifest.json")));

  EXPECT_FALSE(ResultExists());
  ASSERT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kDataError);
  EXPECT_FALSE(observer.request_shown());
  EXPECT_FALSE(launch_dialog_watcher.shown());
  histograms.ExpectTotalCount(
      "WebApp.InstallCommand.InstallFromManifestUrl.ResultCode", 0);
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectUniqueSample(kInstallResultUma,
                                WebInstallServiceResult::kNoManifestIcons, 1);
  histograms.ExpectUniqueSample(kVariantedInstallResultUma,
                                WebInstallServiceResult::kNoManifestIcons, 1);
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 0);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kNoManifestIcons));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kNoManifestIcons));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

// Same as above, but the caller also supplies a matching `id`.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_WithId_UserAcceptsLaunchDialog) {
  // Install an app.
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  ASSERT_EQ(app_id, web_app::GenerateAppIdFromManifestId(
                        webapps::ManifestId(manifest_id)));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Fire navigator.install with the matching manifest ID.
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ASSERT_TRUE(TryInstallFromManifestWithId(
      embedded_https_test_server().GetURL(kValidManifestWithId), manifest_id));

  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());

  // The app was launched via the Web Install API, not reinstalled.
  // Drain the launch command scheduled on dialog accept before waiting for
  // page loads so the newly opened app window is included.
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  test::CompletePageLoadForAllWebContents();
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 1);

  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectTotalCount("WebApp.Install.Source.Success", 0);
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(
      kInstallResultUma, WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallResultUma,
      WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_UserCancelsLaunchDialog) {
  // Install an app.
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Fire navigator.install without waiting for the promise.
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "WebInstallLaunchDialog");
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  // Cancel the launch dialog.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  views::test::WidgetDestroyedWaiter destroyed(widget);
  views::test::CancelDialog(widget);
  destroyed.Wait();

  // The app should not be launched (but remains installed).
  EXPECT_FALSE(ResultExists());
  EXPECT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kAbortError);
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 0);

  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(
      kInstallResultUma, WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallResultUma,
      WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_Incognito_Aborts) {
  // Install an app in a regular profile.
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  NavigateToValidUrl(incognito_browser);

  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "WebAppInstallNotSupportedDialog");

  // Fire navigator.install from an incognito window.
  content::WebContents* incognito_web_contents =
      incognito_browser->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId),
      incognito_web_contents));

  // Wait for the "install not supported" dialog.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  views::test::WidgetDestroyedWaiter destroyed(widget);

  // Simulate the user accepting the dialog.
  views::test::AcceptDialog(widget);
  destroyed.Wait();

  // The install should abort and no app should be launched.
  EXPECT_FALSE(ResultExists(incognito_web_contents));
  EXPECT_TRUE(ErrorExists(incognito_web_contents));
  EXPECT_EQ(GetErrorName(incognito_web_contents), kAbortError);
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 0);

  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kUnsupportedProfile, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kUnsupportedProfile, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kUnsupportedProfile));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kUnsupportedProfile));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_UninstalledWhileLaunchDialogOpen) {
  // Install an app.
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);

  // Fire navigator.install.
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "WebInstallLaunchDialog");
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  // Uninstall the app while the launch dialog is open.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  views::test::WidgetDestroyedWaiter destroyed(widget);
  web_app::test::UninstallWebApp(browser()->GetProfile(), app_id);
  ASSERT_FALSE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Accept the now-stale dialog.
  views::test::AcceptDialog(widget);
  destroyed.Wait();

  // Drain the launch command that the accept scheduled.
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  test::CompletePageLoadForAllWebContents();

  // Dialog was accepted, so the promise resolves, even though no app was
  // launched.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents(),
                           "typeof webInstallResult !== 'undefined'")
        .ExtractBool();
  }));
  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 0);

  // Nothing launched: the app is gone and the launch command bailed out.
  EXPECT_FALSE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(
      kInstallResultUma, WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallResultUma,
      WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);

  // The browser survived: the current tab is still responsive.
  EXPECT_TRUE(content::ExecJs(web_contents(), "true"));
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_UserDeniesPermission) {
  // Install an app.
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);

  // Fire navigator.install but deny permission.
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/false);
  WebInstallDialogShownWatcher launch_dialog_watcher("WebInstallLaunchDialog");
  permissions::PermissionRequestObserver observer(web_contents());
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ASSERT_TRUE(TryInstallFromManifest(
      embedded_https_test_server().GetURL(kValidManifestWithId)));
  observer.Wait();

  // The install should abort before the launch dialog is shown.
  EXPECT_TRUE(observer.request_shown());
  EXPECT_FALSE(ResultExists());
  EXPECT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kAbortError);

  EXPECT_FALSE(launch_dialog_watcher.shown());
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 0);

  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kPermissionDenied, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kPermissionDenied, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kPermissionDenied));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kPermissionDenied));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_MissingIconShowsLaunchDialog) {
  // Set up an installed app.
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);

  // Drain any pending OS-integration/icon writes before deleting the on-disk
  // icons, otherwise a late write could recreate them after deletion.
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  // Delete the installed app's on-disk icon resources so the launch flow's
  // blocking icon read finds no usable icon.
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    const base::FilePath app_resources_dir =
        web_app::GetManifestResourcesDirectoryForApp(
            web_app::GetWebAppsRootDirectory(browser()->GetProfile()), app_id);
    ASSERT_TRUE(base::DirectoryExists(app_resources_dir));
    ASSERT_TRUE(base::DeletePathRecursively(app_resources_dir));
  }

  // Fire navigator.install.
  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "WebInstallLaunchDialog");
  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  const ui::ImageModel window_icon = widget->widget_delegate()->GetWindowIcon();
  ASSERT_TRUE(window_icon.IsImage());
  EXPECT_TRUE(
      gfx::test::AreBitmapsEqual(*window_icon.GetImage().ToSkBitmap(),
                                 *CreateDefaultApplicationIcon(32).bitmap()));
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 0);
  views::test::AcceptDialog(widget);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents(),
                           "typeof webInstallResult !== 'undefined'")
        .ExtractBool();
  }));
  EXPECT_FALSE(ErrorExists());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  test::CompletePageLoadForAllWebContents();
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 1);

  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(
      kInstallResultUma, WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallResultUma,
      WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kSuccessAlreadyInstalled));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

///////////////////////////////////////////////////////////////////////////////
// Privacy invariant: DataErrors must surface identically in regular and
// Incognito profiles to prevent sites from using error differences to detect
// profile type. These cases are parameterized to run in both modes and assert
// identical behavior.
///////////////////////////////////////////////////////////////////////////////

enum class ProfileMode { kRegular, kIncognito };

class WebInstallPrivacyInvariantTest
    : public WebInstallFromManifestBrowserTest,
      public testing::WithParamInterface<ProfileMode> {
 public:
  // Navigates the appropriate browser (the regular browser, or a freshly
  // created Incognito browser depending on the test parameter) to a valid page
  // and returns its WebContents to run the install in.
  content::WebContents* NavigateAndGetWebContents(
      std::string_view path = "/simple.html") {
    BrowserWindowInterface* test_browser = GetParam() == ProfileMode::kIncognito
                                               ? CreateIncognitoBrowser()
                                               : browser();
    EXPECT_TRUE(ui_test_utils::NavigateToURL(
        test_browser, embedded_https_test_server().GetURL(path)));
    return test_browser->tab_strip_model()->GetActiveWebContents();
  }

  // Calls navigator.install() with a user gesture.
  bool TryInstallCurrentDocument(content::WebContents* contents = nullptr) {
    content::WebContents* wc = contents ? contents : web_contents();
    return content::ExecJs(wc,
                           "navigator.install()"
                           ".then(result => { webInstallResult = result; })"
                           ".catch(error => { webInstallError = error; });");
  }

  void ExpectContentTypeDataError(std::optional<std::string> content_type) {
    content::WebContents* wc = NavigateAndGetWebContents();
    SetPermissionResponse(/*permission_granted=*/false, wc);
    const GURL manifest_url =
        embedded_https_test_server().GetURL("/dynamic_manifest.json");

    SetDynamicManifestResponse("invalid json");
    ASSERT_TRUE(TryInstallFromManifest(manifest_url, wc));
    ASSERT_EQ(GetErrorName(wc), kDataError);
    const std::string parsing_error =
        content::EvalJs(wc, "webInstallError.toString()").ExtractString();
    ASSERT_TRUE(content::ExecJs(wc, "delete window.webInstallError;"));

    SetDynamicManifestResponse(kContentTypeManifest, std::move(content_type));
    permissions::PermissionRequestObserver permission_observer(wc);
    WebInstallDialogShownWatcher dialog_watcher;
    base::HistogramTester histograms;
    ASSERT_TRUE(TryInstallFromManifest(manifest_url, wc));

    ASSERT_TRUE(ErrorExists(wc));
    EXPECT_EQ(GetErrorName(wc), kDataError);
    EXPECT_EQ(content::EvalJs(wc, "webInstallError.toString()"), parsing_error);
    EXPECT_EQ(content::EvalJs(wc, "typeof webInstallResult"), "undefined");
    EXPECT_FALSE(permission_observer.request_shown());
    EXPECT_FALSE(dialog_watcher.shown());
    const webapps::AppId app_id =
        GenerateAppIdFromManifestId(webapps::ManifestId(
            embedded_https_test_server().GetURL("/content-type-app")));
    EXPECT_FALSE(provider().registrar_unsafe().GetAppById(app_id));
    histograms.ExpectUniqueSample(
        kInstallResultUma, WebInstallServiceResult::kInstallCommandFailed, 1);
  }
};

IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest, TextPlain_DataError) {
  ExpectContentTypeDataError("text/plain");
}

IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest, TextHtml_DataError) {
  ExpectContentTypeDataError("text/html");
}

IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest,
                       MissingContentType_DataError) {
  ExpectContentTypeDataError(std::nullopt);
}

// A valid manifest without a custom id, and no id option provided, should
// return DataError identically in regular and Incognito modes.
IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest,
                       MissingManifestId_DataError) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  content::WebContents* wc = NavigateAndGetWebContents();
  GURL manifest_url = embedded_https_test_server().GetURL(kValidManifestNoId);

  ASSERT_TRUE(TryInstallFromManifest(manifest_url, wc));

  ASSERT_TRUE(ErrorExists(wc));
  EXPECT_EQ(GetErrorName(wc), kDataError);

  // Both UKMs record: the requesting-page UKM keys on the caller frame's
  // NAVIGATION_ID, and the installed-app UKM keys on the caller-supplied
  // manifest URL.
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kNoCustomManifestId, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kNoCustomManifestId, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kNoCustomManifestId));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kNoCustomManifestId));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

// Installing the current document with a manifest that has no custom id should
// return DataError identically in regular and Incognito modes.
IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest,
                       CurrentDocumentMissingManifestId_DataError) {
  base::HistogramTester histograms;
  content::WebContents* wc =
      NavigateAndGetWebContents("/current_document_no_id.html");

  ASSERT_TRUE(TryInstallCurrentDocument(wc));

  ASSERT_TRUE(ErrorExists(wc));
  EXPECT_EQ(GetErrorName(wc), kDataError);

  histograms.ExpectUniqueSample(kInstallTypeUma,
                                WebInstallServiceType::kCurrentDocument, 1);
  histograms.ExpectUniqueSample(kVariantedInstallTypeUma,
                                WebInstallServiceType::kCurrentDocument, 1);
  histograms.ExpectUniqueSample(
      kInstallResultUma, WebInstallServiceResult::kNoCustomManifestId, 1);
  histograms.ExpectUniqueSample(kVariantedInstallResultUma,
                                WebInstallServiceResult::kNoCustomManifestId,
                                1);
}

IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest,
                       CurrentDocumentMissingName_DataError) {
  base::HistogramTester histograms;
  SetDynamicManifestResponse(R"({
        "id": "/app-id",
        "start_url": "/start",
        "icons": [{
            "src": "/banners/launcher-icon-4x.png",
            "sizes": "192x192",
            "type": "image/png"
        }]
    })");
  content::WebContents* wc =
      NavigateAndGetWebContents("/current_document_dynamic_manifest.html");

  ASSERT_TRUE(TryInstallCurrentDocument(wc));

  ASSERT_TRUE(ErrorExists(wc));
  EXPECT_EQ(GetErrorName(wc), kDataError);

  histograms.ExpectUniqueSample(kInstallTypeUma,
                                WebInstallServiceType::kCurrentDocument, 1);
  histograms.ExpectUniqueSample(kVariantedInstallTypeUma,
                                WebInstallServiceType::kCurrentDocument, 1);
  histograms.ExpectUniqueSample(
      kInstallResultUma, WebInstallServiceResult::kInstallCommandFailed, 1);
  histograms.ExpectUniqueSample(kVariantedInstallResultUma,
                                WebInstallServiceResult::kInstallCommandFailed,
                                1);
}

IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest,
                       CurrentDocumentMissingStartUrl_DataError) {
  base::HistogramTester histograms;
  SetDynamicManifestResponse(R"({
        "name": "Test app",
        "id": "/app-id",
        "icons": [{
            "src": "/banners/launcher-icon-4x.png",
            "sizes": "192x192",
            "type": "image/png"
        }]
    })");
  content::WebContents* wc =
      NavigateAndGetWebContents("/current_document_dynamic_manifest.html");

  ASSERT_TRUE(TryInstallCurrentDocument(wc));

  ASSERT_TRUE(ErrorExists(wc));
  EXPECT_EQ(GetErrorName(wc), kDataError);

  histograms.ExpectUniqueSample(kInstallTypeUma,
                                WebInstallServiceType::kCurrentDocument, 1);
  histograms.ExpectUniqueSample(kVariantedInstallTypeUma,
                                WebInstallServiceType::kCurrentDocument, 1);
  histograms.ExpectUniqueSample(
      kInstallResultUma, WebInstallServiceResult::kInstallCommandFailed, 1);
  histograms.ExpectUniqueSample(kVariantedInstallResultUma,
                                WebInstallServiceResult::kInstallCommandFailed,
                                1);
}

IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest,
                       CurrentDocumentMissingSuitableIcon_DataError) {
  base::HistogramTester histograms;
  SetDynamicManifestResponse(R"({
        "name": "Test app",
        "id": "/app-id",
        "start_url": "/start"
    })");
  content::WebContents* wc =
      NavigateAndGetWebContents("/current_document_dynamic_manifest.html");

  ASSERT_TRUE(TryInstallCurrentDocument(wc));

  ASSERT_TRUE(ErrorExists(wc));
  EXPECT_EQ(GetErrorName(wc), kDataError);

  histograms.ExpectUniqueSample(kInstallTypeUma,
                                WebInstallServiceType::kCurrentDocument, 1);
  histograms.ExpectUniqueSample(kVariantedInstallTypeUma,
                                WebInstallServiceType::kCurrentDocument, 1);
  histograms.ExpectUniqueSample(
      kInstallResultUma, WebInstallServiceResult::kInstallCommandFailed, 1);
  histograms.ExpectUniqueSample(kVariantedInstallResultUma,
                                WebInstallServiceResult::kInstallCommandFailed,
                                1);
}

IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest,
                       ManifestEmptyOrDiscardedIcons_DataError) {
  base::HistogramTester histograms;
  content::WebContents* wc = NavigateAndGetWebContents();
  const GURL manifest_url =
      embedded_https_test_server().GetURL("/dynamic_manifest.json");
  permissions::PermissionRequestObserver observer(wc);
  WebInstallDialogShownWatcher install_dialog_watcher;
  WebInstallDialogShownWatcher launch_dialog_watcher("WebInstallLaunchDialog");
  WebInstallDialogShownWatcher unsupported_dialog_watcher(
      "WebAppInstallNotSupportedDialog");

  SetDynamicManifestResponse(
      R"({"id": "/empty-icons-app", "start_url": "/index.html",)"
      R"( "name": "Empty Icons App", "icons": []})");
  ASSERT_TRUE(TryInstallFromManifest(manifest_url, wc));
  ASSERT_TRUE(ErrorExists(wc));
  EXPECT_EQ(GetErrorName(wc), kDataError);

  ASSERT_TRUE(content::ExecJs(
      wc, "delete window.webInstallResult; delete window.webInstallError;"));
  SetDynamicManifestResponse(
      R"({"id": "/discarded-icons-app", "start_url": "/index.html",)"
      R"( "name": "Discarded Icons App", "icons": [{"src": {}}]})");
  ASSERT_TRUE(TryInstallFromManifest(manifest_url, wc));
  ASSERT_TRUE(ErrorExists(wc));
  EXPECT_EQ(GetErrorName(wc), kDataError);

  EXPECT_FALSE(observer.request_shown());
  EXPECT_FALSE(install_dialog_watcher.shown());
  EXPECT_FALSE(launch_dialog_watcher.shown());
  EXPECT_FALSE(unsupported_dialog_watcher.shown());
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kNoManifestIcons, 2);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kNoManifestIcons, 2);
}

// A valid manifest with a custom id, but a non-matching id option, should
// return DataError identically in regular and Incognito modes.
IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest,
                       MismatchedManifestId_DataError) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  content::WebContents* wc = NavigateAndGetWebContents();
  GURL manifest_id = embedded_https_test_server().GetURL("/wrong-id");

  ASSERT_TRUE(TryInstallFromManifestWithId(
      embedded_https_test_server().GetURL(kValidManifestWithId), manifest_id,
      wc));

  ASSERT_TRUE(ErrorExists(wc));
  EXPECT_EQ(GetErrorName(wc), kDataError);

  // Parse succeeded and id validation ran. Both UKMs record even though
  // validation fails.
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kManifestIdMismatch, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kManifestIdMismatch, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kManifestIdMismatch));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kManifestIdMismatch));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

// Invalid JSON causes a parse failure that should return DataError identically
// in regular and Incognito modes.
IN_PROC_BROWSER_TEST_P(WebInstallPrivacyInvariantTest, InvalidJson_DataError) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  SetDynamicManifestResponse("this is not valid json {{{");

  content::WebContents* wc = NavigateAndGetWebContents();
  GURL manifest_url =
      embedded_https_test_server().GetURL("/dynamic_manifest.json");

  ASSERT_TRUE(TryInstallFromManifest(manifest_url, wc));

  ASSERT_TRUE(ErrorExists(wc));
  EXPECT_EQ(GetErrorName(wc), kDataError);

  // Both UKMs record: the requesting-page UKM keys on NAVIGATION_ID, and the
  // installed-app UKM keys on the caller-supplied manifest URL.
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(
      kInstallResultUma, WebInstallServiceResult::kInstallCommandFailed, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kInstallCommandFailed,
                               1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kInstallCommandFailed));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kInstallCommandFailed));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebInstallPrivacyInvariantTest,
                         testing::Values(ProfileMode::kRegular,
                                         ProfileMode::kIncognito),
                         [](const testing::TestParamInfo<ProfileMode>& info) {
                           return info.param == ProfileMode::kIncognito
                                      ? "Incognito"
                                      : "Regular";
                         });

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       Incognito_ValidManifest_ShowsNotSupportedDialog) {
  // A valid manifest in Incognito should show the "not supported" dialog
  // and reject with AbortError (not DataError).
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  NavigateToValidUrl(incognito_browser);

  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "WebAppInstallNotSupportedDialog");
  content::WebContents* incognito_web_contents =
      incognito_browser->tab_strip_model()->GetActiveWebContents();

  // Execute async so we can catch the dialog open. We can't wait for the
  // promise, otherwise the dialog would have closed.
  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId),
      incognito_web_contents));

  // Wait for the dialog to show.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  views::test::WidgetDestroyedWaiter destroyed(widget);

  // Verify dialog title for Incognito mode.
  EXPECT_EQ(
      widget->widget_delegate()->AsBubbleDialogDelegate()->GetWindowTitle(),
      u"Web app installs aren't supported in Incognito mode");

  // Simulate the user accepting the dialog.
  views::test::AcceptDialog(widget);
  destroyed.Wait();

  // Validate JS results - should be AbortError, not DataError.
  ASSERT_TRUE(ErrorExists(incognito_web_contents));
  EXPECT_EQ(GetErrorName(incognito_web_contents), kAbortError);

  // Parse succeeded before the profile check, so both UKMs record.
  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kUnsupportedProfile, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kUnsupportedProfile, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kUnsupportedProfile));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kUnsupportedProfile));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

///////////////////////////////////////////////////////////////////////////////
// Guest mode: installs should show the "not supported" dialog.
///////////////////////////////////////////////////////////////////////////////

class WebInstallFromManifestGuestModeTest
    : public WebInstallFromManifestBrowserTest {
 public:
  WebInstallFromManifestGuestModeTest() = default;
  WebInstallFromManifestGuestModeTest(
      const WebInstallFromManifestGuestModeTest&) = delete;
  WebInstallFromManifestGuestModeTest& operator=(
      const WebInstallFromManifestGuestModeTest&) = delete;

#if BUILDFLAG(IS_CHROMEOS)
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(ash::switches::kGuestSession);
    command_line->AppendSwitchASCII(ash::switches::kLoginUser,
                                    user_manager::kGuestUserName);
    command_line->AppendSwitchASCII(ash::switches::kLoginProfile,
                                    TestingProfile::kTestUserProfileDir);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
};

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestGuestModeTest,
                       GuestMode_NotSupportedDialog) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* guest_browser = browser();
#else
  BrowserWindowInterface* guest_browser = CreateGuestBrowser();
#endif  // BUILDFLAG(IS_CHROMEOS)
  ASSERT_TRUE(guest_browser->GetProfile()->IsGuestSession());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      guest_browser, embedded_https_test_server().GetURL("/simple.html")));

  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "WebAppInstallNotSupportedDialog");
  content::WebContents* guest_web_contents =
      guest_browser->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId),
      guest_web_contents));

  // Wait for the "not supported" dialog.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  views::test::WidgetDestroyedWaiter destroyed(widget);

  EXPECT_EQ(
      widget->widget_delegate()->AsBubbleDialogDelegate()->GetWindowTitle(),
      u"Web app installs aren't supported in Guest mode");

  views::test::AcceptDialog(widget);
  destroyed.Wait();

  EXPECT_FALSE(ResultExists(guest_web_contents));
  EXPECT_TRUE(ErrorExists(guest_web_contents));
  EXPECT_EQ(GetErrorName(guest_web_contents), kAbortError);

  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kUnsupportedProfile, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kUnsupportedProfile, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kUnsupportedProfile));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kUnsupportedProfile));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

///////////////////////////////////////////////////////////////////////////////
// Policy disabled: installs should show the "not supported" dialog.
///////////////////////////////////////////////////////////////////////////////

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
class WebInstallFromManifestPolicyDisabledTest
    : public WebInstallFromManifestBrowserTest {
 public:
  WebInstallFromManifestPolicyDisabledTest() = default;
  WebInstallFromManifestPolicyDisabledTest(
      const WebInstallFromManifestPolicyDisabledTest&) = delete;

  void SetUpInProcessBrowserTestFixture() override {
    WebAppBrowserTestBase::SetUpInProcessBrowserTestFixture();

    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);

    policy::PolicyMap policies;
    policies.Set(policy::key::kWebAppInstallByUserEnabled,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_ENTERPRISE_DEFAULT, base::Value(false),
                 nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestPolicyDisabledTest,
                       PolicyDisabled_NotSupportedDialog) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ASSERT_FALSE(
      web_app::IsWebAppInstallByUserPolicyEnabled(browser()->GetProfile()));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL("/simple.html")));

  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "WebAppInstallNotSupportedDialog");

  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  // Wait for the "not supported" dialog.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  views::test::WidgetDestroyedWaiter destroyed(widget);

  EXPECT_EQ(
      widget->widget_delegate()->AsBubbleDialogDelegate()->GetWindowTitle(),
      u"Web app installation is blocked by administrator policy.");

  views::test::AcceptDialog(widget);
  destroyed.Wait();

  EXPECT_FALSE(ResultExists());
  EXPECT_TRUE(ErrorExists());
  EXPECT_EQ(GetErrorName(), kAbortError);

  histograms.ExpectBucketCount(kInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kUnsupportedProfile, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               WebInstallServiceResult::kUnsupportedProfile, 1);
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], kRequestingPageUkm,
      static_cast<int>(WebInstallServiceResult::kUnsupportedProfile));
  EXPECT_EQ(ukm::GetSourceIdType(entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      entries[1], kInstalledAppUkm,
      static_cast<int>(WebInstallServiceResult::kUnsupportedProfile));
  EXPECT_EQ(ukm::GetSourceIdType(entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       InstalledByFieldNewEntryAndNoDuplicates) {
  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));

  base::SimpleTestClock test_clock;
  test_clock.SetNow(base::Time::Now());
  provider().SetClockForTesting(&test_clock);
  base::ScopedClosureRunner reset_clock(base::BindLambdaForTesting(
      [this]() { provider().SetClockForTesting(nullptr); }));

  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  ASSERT_TRUE(TryInstallFromManifestWithId(manifest_url, manifest_id));
  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());

  const GURL second_requesting_url =
      embedded_https_test_server().GetURL("/web_apps/simple/index.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), second_requesting_url));
  SetPermissionResponse(/*permission_granted=*/true);
  test_clock.Advance(base::Hours(1));
  ASSERT_TRUE(TryInstallFromManifestWithId(manifest_url, manifest_id));
  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  const std::deque<AppInstalledBy> after_second = GetInstalledBy(app_id);
  ASSERT_EQ(2u, after_second.size());
  EXPECT_EQ(embedded_https_test_server().GetURL("/simple.html"),
            after_second[0].requesting_url());
  EXPECT_EQ(second_requesting_url, after_second[1].requesting_url());
  EXPECT_GT(after_second[1].install_api_call_time(),
            after_second[0].install_api_call_time());
  const base::Time second_install_time =
      after_second[1].install_api_call_time();

  const GURL first_requesting_url =
      embedded_https_test_server().GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), first_requesting_url));
  SetPermissionResponse(/*permission_granted=*/true);
  test_clock.Advance(base::Hours(1));
  ASSERT_TRUE(TryInstallFromManifestWithId(manifest_url, manifest_id));
  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  const std::deque<AppInstalledBy> after_third = GetInstalledBy(app_id);
  ASSERT_EQ(2u, after_third.size());
  EXPECT_EQ(second_requesting_url, after_third[0].requesting_url());
  EXPECT_EQ(second_install_time, after_third[0].install_api_call_time());
  EXPECT_EQ(first_requesting_url, after_third[1].requesting_url());
  EXPECT_GT(after_third[1].install_api_call_time(), second_install_time);
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       InstalledByFieldMaxEntries) {
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");

  auto info_result = WebAppInstallInfo::Create(
      manifest_url, webapps::ManifestId(manifest_id), install_url);
  ASSERT_TRUE(info_result.has_value());
  const webapps::AppId app_id = test::InstallWebApp(
      profile(),
      std::make_unique<WebAppInstallInfo>(std::move(info_result.value())),
      /*overwrite_existing_manifest_fields=*/false,
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);

  auto* server = &embedded_https_test_server();
  base::test::TestFuture<void> fill_future;
  provider().scheduler().ScheduleCallback<AppLock>(
      "InstalledByFieldMaxEntries", AppLockDescription(app_id),
      base::BindLambdaForTesting(
          [&](AppLock& lock, base::DictValue& debug_value) {
            ScopedRegistryUpdate update = lock.sync_bridge().BeginUpdate();
            WebApp* app_to_update = update->UpdateApp(app_id);
            EXPECT_TRUE(app_to_update);
            if (!app_to_update) {
              return;
            }
            const base::Time base_time = base::Time::Now();
            for (int i = 1; i <= kMaxInstalledBySize; ++i) {
              app_to_update->AddInstalledByInfo(AppInstalledBy(
                  base_time + base::Seconds(i),
                  server->GetURL("/page" + base::NumberToString(i) + ".html")));
            }
          }),
      fill_future.GetCallback());
  ASSERT_TRUE(fill_future.Wait());
  ASSERT_EQ(static_cast<size_t>(kMaxInstalledBySize),
            GetInstalledBy(app_id).size());

  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  ASSERT_TRUE(TryInstallFromManifestWithId(manifest_url, manifest_id));
  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  const std::deque<AppInstalledBy> installed_by = GetInstalledBy(app_id);
  ASSERT_EQ(static_cast<size_t>(kMaxInstalledBySize), installed_by.size());
  for (int i = 0; i < kMaxInstalledBySize - 1; ++i) {
    EXPECT_EQ(server->GetURL("/page" + base::NumberToString(i + 2) + ".html"),
              installed_by[i].requesting_url());
  }
  EXPECT_EQ(embedded_https_test_server().GetURL("/simple.html"),
            installed_by.back().requesting_url());
}

enum class NotLaunchableFromInstallApi {
  kNoOSIntegration,
  kDisplayModeBrowser,
};

class WebInstallFromManifestNotLaunchableBrowserTest
    : public WebInstallFromManifestBrowserTest,
      public testing::WithParamInterface<NotLaunchableFromInstallApi> {};

IN_PROC_BROWSER_TEST_P(WebInstallFromManifestNotLaunchableBrowserTest,
                       Reinstalls) {
  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  auto info_result = WebAppInstallInfo::Create(
      manifest_url, webapps::ManifestId(manifest_id), install_url);
  ASSERT_TRUE(info_result.has_value());
  auto info =
      std::make_unique<WebAppInstallInfo>(std::move(info_result.value()));

  webapps::AppId app_id;
  switch (GetParam()) {
    case NotLaunchableFromInstallApi::kNoOSIntegration:
      app_id = test::InstallWebAppWithoutOsIntegration(
          profile(), std::move(info),
          /*overwrite_existing_manifest_fields=*/false,
          webapps::WebappInstallSource::EXTERNAL_DEFAULT);
      break;
    case NotLaunchableFromInstallApi::kDisplayModeBrowser:
      info->user_display_mode = mojom::UserDisplayMode::kBrowser;
      app_id =
          test::InstallWebApp(profile(), std::move(info),
                              /*overwrite_existing_manifest_fields=*/false,
                              webapps::WebappInstallSource::EXTERNAL_DEFAULT);
      break;
  }
  ASSERT_FALSE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  base::HistogramTester histograms;
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  ASSERT_TRUE(TryInstallFromManifestWithId(manifest_url, manifest_id));
  EXPECT_TRUE(ResultExists());
  EXPECT_FALSE(ErrorExists());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  test::CompletePageLoadForAllWebContents();
  histograms.ExpectUniqueSample("WebApp.Install.Source.Success", kInstallSource,
                                1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               WebInstallServiceResult::kSuccess, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebInstallFromManifestNotLaunchableBrowserTest,
    testing::Values(NotLaunchableFromInstallApi::kNoOSIntegration,
                    NotLaunchableFromInstallApi::kDisplayModeBrowser));

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_LaunchDialogClosesOnTabSwitch) {
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const webapps::AppId app_id =
      web_app::InstallWebAppInNewTabAndClose(browser(), install_url);
  ASSERT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  NavigateToValidUrl();
  SetPermissionResponse(/*permission_granted=*/true);
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "WebInstallLaunchDialog");
  base::HistogramTester histograms;
  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId)));

  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(widget);
  views::test::WidgetDestroyedWaiter destroyed(widget);
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  destroyed.Wait();

  chrome::SelectPreviousTab(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents(),
                           "typeof webInstallError !== 'undefined'")
        .ExtractBool();
  }));
  EXPECT_FALSE(ResultExists());
  EXPECT_TRUE(ErrorExists());
  EXPECT_EQ(kAbortError, GetErrorName());
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 0);
  histograms.ExpectBucketCount(
      kInstallResultUma, WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       ManifestInstall_FromPWAWindow) {
  const GURL caller_url =
      embedded_https_test_server().GetURL("/banners/manifest_test_page.html");
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  BrowserWindowInterface* app_browser =
      web_app::InstallWebAppFromPageGetBrowser(browser(), caller_url);
  ASSERT_TRUE(app_browser);
  content::WebContents* app_web_contents =
      app_browser->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(app_web_contents);
  const GURL requesting_url = app_web_contents->GetLastCommittedURL();

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  SetPermissionResponse(/*permission_granted=*/true, app_web_contents);
  ASSERT_TRUE(TryInstallFromManifestWithId(manifest_url, manifest_id,
                                           app_web_contents));
  EXPECT_TRUE(ResultExists(app_web_contents));
  EXPECT_FALSE(ErrorExists(app_web_contents));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  const std::deque<AppInstalledBy> installed_by = GetInstalledBy(app_id);
  ASSERT_EQ(1u, installed_by.size());
  EXPECT_EQ(requesting_url, installed_by.front().requesting_url());
  EXPECT_FALSE(installed_by.front().install_api_call_time().is_null());
}

#if BUILDFLAG(IS_MAC)
// Regression test for crbug.com/572892450.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       FlowDialogSurvivesGracePeriod_FromPWAWindow) {
  // Install and launch the caller PWA in an app-shim-hosted window.
  BrowserWindowInterface* app_browser =
      web_app::InstallWebAppFromPageGetBrowser(
          browser(), embedded_https_test_server().GetURL(
                         "/banners/manifest_test_page.html"));
  ASSERT_TRUE(app_browser);
  content::WebContents* app_contents =
      app_browser->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(app_contents);
  ASSERT_TRUE(content::WaitForLoadStop(app_contents));

  views::Widget* app_widget =
      BrowserView::GetBrowserViewForBrowser(app_browser)->GetWidget();
  ASSERT_TRUE(app_widget);
  views::test::WidgetVisibleWaiter(app_widget).Wait();
  ASSERT_TRUE(remote_cocoa::IsWindowRemote(app_widget->GetNativeWindow()));

  // Invoke `navigator.install` from the PWA.
  SetPermissionResponse(/*permission_granted=*/true, app_contents);
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, kInstallDialogWidgetName);

  ASSERT_TRUE(FireInstallFromManifestNoResolve(
      embedded_https_test_server().GetURL(kValidManifestWithId),
      embedded_https_test_server().GetURL("/some_id"), app_contents));

  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(remote_cocoa::IsWindowRemote(widget->GetNativeWindow()));
  base::WeakPtr<views::Widget> weak_widget = widget->GetWeakPtr();

  // Wait for the grace period to expire and verify the dialog stays open.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    if (!weak_widget || weak_widget->IsClosed()) {
      return true;
    }
    return !WebAppInstallFlowDialogDelegate::GetAppShimGraceTimerForTesting(
                weak_widget.get())
                .IsRunning();
  }));
  ASSERT_TRUE(weak_widget);
  ASSERT_FALSE(weak_widget->IsClosed());
  EXPECT_FALSE(ErrorExists(app_contents));

  // Cancel the dialog and verify the install request rejects with AbortError.
  views::test::WidgetDestroyedWaiter destroyed(widget);
  views::test::CancelDialog(widget);
  destroyed.Wait();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return ErrorExists(app_contents); }));
  EXPECT_EQ(kAbortError, GetErrorName(app_contents));
}
#endif  // BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(WebInstallFromManifestBrowserTest,
                       AlreadyInstalled_UserAcceptsLaunchDialog_FromPWAWindow) {
  const GURL install_url = embedded_https_test_server().GetURL(kTestPageWithId);
  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);
  const GURL manifest_id = embedded_https_test_server().GetURL("/some_id");
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  BrowserWindowInterface* app_browser =
      web_app::InstallWebAppFromPageGetBrowser(browser(), install_url);
  ASSERT_TRUE(app_browser);
  ASSERT_EQ(app_id, AppBrowserController::From(app_browser)->app_id());
  content::WebContents* app_web_contents =
      app_browser->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(app_web_contents);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      app_browser, embedded_https_test_server().GetURL("/simple.html")));

  SetPermissionResponse(/*permission_granted=*/true, app_web_contents);
  base::HistogramTester histograms;
  ASSERT_TRUE(TryInstallFromManifestWithId(manifest_url, manifest_id,
                                           app_web_contents));
  EXPECT_TRUE(ResultExists(app_web_contents));
  EXPECT_FALSE(ErrorExists(app_web_contents));

  // Drain the launch command scheduled on dialog accept before waiting for
  // page loads so the newly opened app window is included.
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  test::CompletePageLoadForAllWebContents();
  histograms.ExpectBucketCount("WebApp.LaunchSource", kLaunchSource, 1);
  histograms.ExpectTotalCount("WebApp.Install.Source.Success", 0);
  histograms.ExpectBucketCount(
      kInstallResultUma, WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

///////////////////////////////////////////////////////////////////////////////
// Install dialog contents.
///////////////////////////////////////////////////////////////////////////////

class WebInstallFromManifestDialogTest
    : public WebInstallFromManifestBrowserTest {
 public:
  SkBitmap ReadImageFile(const base::FilePath& file_path) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    std::optional<std::vector<uint8_t>> file_contents =
        base::ReadFileToBytes(file_path);
    return gfx::PNGCodec::Decode(file_contents.value());
  }

  std::u16string GetAppTitle() {
    return u"Manifest test app with id specified";
  }

  base::FilePath GetIconPath() {
    base::FilePath path;
    base::PathService::Get(chrome::DIR_TEST_DATA, &path);
    return path.AppendASCII("banners").AppendASCII("image-512px.png");
  }
};

// Verifies the initiating-origin subtitle, app title, icon, and app origin.
IN_PROC_BROWSER_TEST_F(WebInstallFromManifestDialogTest,
                       VerifyInstallDialogContents) {
  NavigateToValidUrl();

  // Uses the same manifest as the URL-flow dialog test, so the dialog contents
  // (title, icon, origin) are expected to match.
  const GURL manifest_url =
      embedded_https_test_server().GetURL(kValidManifestWithId);

  SetPermissionResponse(/*permission_granted=*/true);

  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, kInstallDialogWidgetName);

  // The promise only resolves once the dialog is closed, so leave it in-flight
  // to inspect the dialog.
  ASSERT_TRUE(FireInstallFromManifestNoResolve(manifest_url));

  // Wait for the install dialog to show.
  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);

  // Verify the initiating origin subtitle label.
  std::u16string expected_initiating_origin = base::ReplaceStringPlaceholders(
      u"from: 127.0.0.1:$1",
      base::span<const std::u16string>(
          {base::NumberToString16(embedded_https_test_server().port())}),
      nullptr);
  views::BubbleDialogDelegate* const bubble_delegate =
      widget->widget_delegate()->AsBubbleDialogDelegate();
  EXPECT_EQ(bubble_delegate->GetSubtitle(), expected_initiating_origin);

  views::ElementTrackerViews* tracker_views =
      views::ElementTrackerViews::GetInstance();
  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(widget);

  // Get the icon from the dialog.
  views::ImageView* icon_view =
      tracker_views->GetUniqueViewAs<views::ImageView>(
          kSimpleInstallDialogIconView, context);
  ASSERT_NE(icon_view, nullptr);

  // Convert to a bitmap.
  const ui::ImageModel& icon_view_model = icon_view->GetImageModel();
  ASSERT_FALSE(icon_view_model.IsEmpty());
  ASSERT_TRUE(icon_view_model.IsImage());
  const SkBitmap* dialog_icon_bitmap = icon_view_model.GetImage().ToSkBitmap();
  CHECK(!dialog_icon_bitmap->isNull());

  // Read the expected bitmap from the test data directory.
  SkBitmap bitmap_from_png = ReadImageFile(GetIconPath());
  CHECK(!bitmap_from_png.isNull());
  // The dialog resizes the icon. Resize the png to match.
  bitmap_from_png = skia::ImageOperations::Resize(
      bitmap_from_png, skia::ImageOperations::RESIZE_BEST,
      dialog_icon_bitmap->width(), dialog_icon_bitmap->height());
  EXPECT_TRUE(
      gfx::test::AreBitmapsClose(*dialog_icon_bitmap, bitmap_from_png, 3));

  // Verify the app title label.
  views::Label* app_title_view = tracker_views->GetUniqueViewAs<views::Label>(
      kSimpleInstallDialogAppTitle, context);
  ASSERT_NE(app_title_view, nullptr);
  EXPECT_EQ(app_title_view->GetText(), GetAppTitle());

  // Verify the app origin label. The manifest's start_url is same-origin with
  // the manifest URL, so the displayed origin matches the test server origin.
  views::Label* origin_view = tracker_views->GetUniqueViewAs<views::Label>(
      kSimpleInstallDialogAppInfoLabel, context);
  ASSERT_NE(origin_view, nullptr);
  EXPECT_EQ(origin_view->GetText(),
            url_formatter::FormatOriginForSecurityDisplay(
                url::Origin::Create(manifest_url),
                url_formatter::SchemeDisplay::OMIT_HTTP_AND_HTTPS));
}

}  // namespace
}  // namespace web_app
