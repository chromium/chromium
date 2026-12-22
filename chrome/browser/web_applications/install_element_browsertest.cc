// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/auto_reset.h"
#include "base/metrics/histogram_functions.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/web_apps/web_app_install_flow_dialog_delegate.h"
#include "chrome/browser/ui/views/web_apps/web_app_install_progress_view.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/ui/web_applications/web_app_dialog_utils.h"
#include "chrome/browser/ui/web_applications/web_app_dialogs.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_install_service_impl.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/permissions/permission_request.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/permission_request_observer.h"
#include "components/prefs/pref_service.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/browser/installable/ml_installability_promoter.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/expectation_handler.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/network_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/use_counter/metrics/webdx_feature.mojom.h"
#include "ui/views/controls/progress_bar.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/origin.h"

namespace {
constexpr char kInstallElementId[] = "install-app";
constexpr char kInstallResultUma[] = "WebApp.WebInstallElement.Result";
constexpr char kInstallTypeUma[] = "WebApp.WebInstallElement.InstallType";
constexpr char kVariantedInstallTypeUma[] =
    "WebApp.WebInstallService.Element.InstallType";
constexpr char kVariantedInstallResultUma[] =
    "WebApp.WebInstallService.Element.Result";
constexpr char kInstallElementPageStartUrl[] =
    "/web_apps/install_element/index.html";
constexpr char kInstallElementPageId[] = "/some_id";
constexpr char kInstallElementManifestUrl[] =
    "/web_apps/install_element/manifest.json";
constexpr char kInstallElementNoIconsManifestUrl[] =
    "/web_apps/install_element/manifest_no_icons.json";
constexpr char kCrossOriginManifestPath[] =
    "/controlled_cross_origin_manifest.webmanifest";
constexpr char kCrossOriginManifestCookie[] =
    "manifest_cookie=1; SameSite=None; Secure";
constexpr char kCustomIdPageInstallUrl[] =
    "/web_apps/custom_id/install_url.html";
constexpr char kElementRequestingPageUkm[] = "ElementResultByRequestingPage";
constexpr char kElementInstalledAppUkm[] = "ElementResultByInstalledApp";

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
}  // namespace

namespace web_app {

class InstallElementBrowserTestBase : public WebAppBrowserTestBase {
 public:
  InstallElementBrowserTestBase() {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kInstallElement,
         blink::features::kBypassPepcSecurityForTesting},
        {});
  }

  void SetUpOnMainThread() override {
    WebAppBrowserTestBase::SetUpOnMainThread();
    console_observer_ =
        std::make_unique<content::WebContentsConsoleObserver>(web_contents());
  }

  content::WebContents* web_contents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  void BlockWebInstallPermission(const GURL& url) {
    HostContentSettingsMap* settings_map =
        HostContentSettingsMapFactory::GetForProfile(profile());
    settings_map->SetContentSettingDefaultScope(
        url, GURL(), ContentSettingsType::WEB_APP_INSTALLATION,
        CONTENT_SETTING_BLOCK);
  }

  bool SetButtonInstallUrl(const GURL& install_url) {
    const std::string script =
        "document.getElementById('" + std::string(kInstallElementId) +
        "').setAttribute('installurl', '" + install_url.spec() + "');";
    return content::ExecJs(web_contents(), script);
  }

  bool SetButtonManifestId(const GURL& manifest_id) {
    const std::string script =
        "document.getElementById('" + std::string(kInstallElementId) +
        "').setAttribute('manifestid', '" + manifest_id.spec() + "');";
    return content::ExecJs(web_contents(), script);
  }

  bool SetButtonManifest(const GURL& manifest_url) {
    const std::string script =
        "document.getElementById('" + std::string(kInstallElementId) +
        "').setAttribute('manifest', '" + manifest_url.spec() + "');";
    return content::ExecJs(web_contents(), script);
  }

  // Simulates a click on an element with the given |id|.
  bool ClickElementWithId(const std::string& id,
                          content::WebContents* contents = nullptr) {
    const std::string script = "document.getElementById('" + id + "').click();";
    return content::ExecJs(contents ? contents : web_contents(), script);
  }

  void WaitForSuccessEvent(const std::string& id) {
    ExpectConsoleMessage(id + "-installresult-success");
  }

  void WaitForAbortedEvent(const std::string& id) {
    ExpectConsoleMessage(id + "-installresult-aborted");
  }

  void WaitForInvalidDataEvent(const std::string& id) {
    ExpectConsoleMessage(id + "-installresult-invalid-data");
  }

  // The web app test pages log quite a few additional console messages during
  // setup/load. Make sure that the set of received messages contains at least 1
  // instance of `expected_message`.
  void ExpectConsoleMessage(const std::string& expected_message) {
    EXPECT_TRUE(console_observer_->Wait());
    EXPECT_GE(console_observer_->messages().size(), 1u);

    bool found = false;
    for (const auto& message : console_observer_->messages()) {
      if (base::UTF16ToUTF8(message.message) == expected_message) {
        found = true;
        break;
      }
    }
    EXPECT_TRUE(found) << "Expected console message not found: "
                       << expected_message;

    // Reset console observer to wait for next message.
    console_observer_ =
        std::make_unique<content::WebContentsConsoleObserver>(web_contents());
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<content::WebContentsConsoleObserver> console_observer_;
};

class InstallElementBrowserTest : public InstallElementBrowserTestBase {
 public:
  InstallElementBrowserTest() = default;

  void AcceptInstallDialog(views::Widget* widget) {
    ASSERT_NE(widget, nullptr);
    auto* dialog_delegate = widget->widget_delegate()->AsDialogDelegate();
    ASSERT_NE(dialog_delegate, nullptr);

    views::test::WidgetDestroyedWaiter destroyed(widget);
    dialog_delegate->AcceptDialog();
    if (ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
            WebAppInstallFlowDialogDelegate::kOptionsViewId)) {
      dialog_delegate->AcceptDialog();
    }
    views::View* progress_view =
        views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
            WebAppInstallProgressView::kProgressBarId,
            views::ElementTrackerViews::GetContextForWidget(widget));
    if (progress_view) {
      views::ProgressBar* progress_bar =
          views::AsViewClass<views::ProgressBar>(progress_view);
      if (progress_bar) {
        ASSERT_TRUE(base::test::RunUntil([progress_bar]() -> bool {
          return progress_bar->GetValue() >= 0.9;
        }));
      }
    }
    WebAppProvider::GetForWebApps(browser()->GetProfile())
        ->command_manager()
        .AwaitAllCommandsCompleteForTesting();
    dialog_delegate->AcceptDialog();
    destroyed.Wait();
  }
};

// Test installing current document (no attributes).
// <install></install>
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, Install) {
  // Setup histogram tester before navigation so it captures the WebDX feature
  // counter recorded when the <install> element is parsed on page load.
  base::HistogramTester histograms;

  // Navigate to a page with <install> elements.
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  // Setup test listeners and dialog auto-accepts.
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  // Click the install element and wait for the app to open.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  BrowserWindowInterface* web_app_browser = browser_created_observer.Wait();

  // Verify installresult event was fired with "success".
  WaitForSuccessEvent(kInstallElementId);

  // Verify the app launched.
  ASSERT_TRUE(AppBrowserController::IsWebApp(web_app_browser));
  const WebAppBrowserController* app_controller =
      WebAppBrowserController::From(web_app_browser);
  EXPECT_EQ(app_controller->GetTitle(),
            u"Web app install element test app with id");

  // Verify the app is installed.
  webapps::AppId app_id = GenerateAppIdFromManifestId(
      webapps::ManifestId(embedded_https_test_server().GetURL("/some_id")));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  // Check use counter.
  histograms.ExpectBucketCount("Blink.UseCounter.WebDXFeatures",
                               blink::mojom::WebDXFeature::kInstall, 1);

  histograms.ExpectBucketCount(kInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(
      kInstallTypeUma, web_app::WebInstallServiceType::kCurrentDocument, 1);
  // Check the varianted UMAs.
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               web_app::WebInstallServiceType::kCurrentDocument,
                               1);
}

IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest,
                       InstallurlAlone_ReturnsInvalidData) {
  base::HistogramTester histograms;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  const GURL remote_url =
      embedded_https_test_server().GetURL(kCustomIdPageInstallUrl);
  ASSERT_TRUE(SetButtonInstallUrl(remote_url));

  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  WaitForInvalidDataEvent(kInstallElementId);

  EXPECT_TRUE(provider().registrar_unsafe().GetAppIds().empty());
  histograms.ExpectTotalCount(kInstallResultUma, 0);
  histograms.ExpectTotalCount(kInstallTypeUma, 0);
  histograms.ExpectTotalCount(kVariantedInstallResultUma, 0);
  histograms.ExpectTotalCount(kVariantedInstallTypeUma, 0);
}

// Test that current document install succeeds even when permission is denied,
// since current document installs bypass permission.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, Install_DenyPermission) {
  // Navigate to a page with <install> elements.
  const GURL current_document_url =
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl);
  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), current_document_url));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  base::HistogramTester histograms;

  // Block the web install permission for the current document origin.
  BlockWebInstallPermission(current_document_url);

  // Click the install element and wait for the app to open.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  BrowserWindowInterface* web_app_browser = browser_created_observer.Wait();

  // Verify installresult event was fired with "success".
  WaitForSuccessEvent(kInstallElementId);

  // Verify the app launched.
  ASSERT_TRUE(AppBrowserController::IsWebApp(web_app_browser));
  const WebAppBrowserController* app_controller =
      WebAppBrowserController::From(web_app_browser);
  EXPECT_EQ(app_controller->GetTitle(),
            u"Web app install element test app with id");

  // Verify the app is installed.
  webapps::AppId app_id = GenerateAppIdFromManifestId(webapps::ManifestId(
      embedded_https_test_server().GetURL(kInstallElementPageId)));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectBucketCount(kInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(
      kInstallTypeUma, web_app::WebInstallServiceType::kCurrentDocument, 1);
  // Check the varianted UMAs.
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(kVariantedInstallTypeUma,
                               web_app::WebInstallServiceType::kCurrentDocument,
                               1);
}

///////////////////////////////////////////////////////////////////////////////
// Manifest attribute install path (<install manifest="...">)
///////////////////////////////////////////////////////////////////////////////

// Happy-path install via the manifest attribute: the app installs, launches,
// and full success UMA/UKM are recorded.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, InstallWithManifest) {
  // Set up the histogram tester before navigation so it captures the WebDX
  // feature counter recorded when the <install> element is parsed.
  base::HistogramTester histograms;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(manifest_url));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  BrowserWindowInterface* web_app_browser = browser_created_observer.Wait();

  WaitForSuccessEvent(kInstallElementId);

  // The app launched with the title declared in the manifest.
  ASSERT_TRUE(AppBrowserController::IsWebApp(web_app_browser));
  const WebAppBrowserController* app_controller =
      WebAppBrowserController::From(web_app_browser);
  EXPECT_EQ(app_controller->GetTitle(),
            u"Web app install element test app with id");

  // The app is registrar-installed under the manifest's declared id.
  webapps::AppId app_id = GenerateAppIdFromManifestId(webapps::ManifestId(
      embedded_https_test_server().GetURL(kInstallElementPageId)));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  histograms.ExpectBucketCount("Blink.UseCounter.WebDXFeatures",
                               blink::mojom::WebDXFeature::kInstall, 1);
  histograms.ExpectBucketCount(kInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(
      kInstallTypeUma, web_app::WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallTypeUma,
      web_app::WebInstallServiceType::kBackgroundDocument, 1);

  // Both UKMs record kSuccess: the requesting page (NAVIGATION_ID) and the
  // installed app (APP_ID).
  auto ukm_entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, ukm_entries.size());
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[0], kElementRequestingPageUkm,
      static_cast<int>(web_app::WebInstallServiceResult::kSuccess));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[1], kElementInstalledAppUkm,
      static_cast<int>(web_app::WebInstallServiceResult::kSuccess));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

// Install via a manifest that declares its own id, validated against the
// manifestid attribute.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, InstallWithManifestAndId) {
  base::HistogramTester histograms;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(manifest_url));
  // The manifestid attribute matches the manifest's declared id ("some_id").
  const GURL manifest_id =
      embedded_https_test_server().GetURL(kInstallElementPageId);
  ASSERT_TRUE(SetButtonManifestId(manifest_id));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  BrowserWindowInterface* web_app_browser = browser_created_observer.Wait();

  WaitForSuccessEvent(kInstallElementId);

  ASSERT_TRUE(AppBrowserController::IsWebApp(web_app_browser));
  const WebAppBrowserController* app_controller =
      WebAppBrowserController::From(web_app_browser);
  EXPECT_EQ(app_controller->GetTitle(),
            u"Web app install element test app with id");

  webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  histograms.ExpectBucketCount(kInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(
      kInstallTypeUma, web_app::WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallTypeUma,
      web_app::WebInstallServiceType::kBackgroundDocument, 1);

  auto ukm_entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, ukm_entries.size());
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[0], kElementRequestingPageUkm,
      static_cast<int>(web_app::WebInstallServiceResult::kSuccess));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[1], kElementInstalledAppUkm,
      static_cast<int>(web_app::WebInstallServiceResult::kSuccess));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, InstallWithRelativeManifest) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      content::JsReplace(
          "document.getElementById($1).setAttribute('manifest', $2);",
          kInstallElementId, "manifest.json")));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  BrowserWindowInterface* web_app_browser = browser_created_observer.Wait();

  WaitForSuccessEvent(kInstallElementId);
  ASSERT_TRUE(AppBrowserController::IsWebApp(web_app_browser));

  const GURL manifest_id =
      embedded_https_test_server().GetURL(kInstallElementPageId);
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest,
                       InstallWithManifestAndRelativeId) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(manifest_url));
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      content::JsReplace(
          "const base = document.createElement('base');"
          "base.href = '/';"
          "document.head.appendChild(base);"
          "document.getElementById($1).setAttribute('manifestid', 'some_id');",
          kInstallElementId)));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  BrowserWindowInterface* web_app_browser = browser_created_observer.Wait();

  WaitForSuccessEvent(kInstallElementId);
  ASSERT_TRUE(AppBrowserController::IsWebApp(web_app_browser));

  const GURL manifest_id =
      embedded_https_test_server().GetURL(kInstallElementPageId);
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

class InstallElementCrossOriginManifestBrowserTest
    : public InstallElementBrowserTestBase {
 protected:
  net::test_server::ExpectationHandler& manifest_handler() {
    return manifest_handler_;
  }

 private:
  net::test_server::ExpectationHandler manifest_handler_{
      &embedded_https_test_server()};
};

IN_PROC_BROWSER_TEST_F(InstallElementCrossOriginManifestBrowserTest,
                       InstallWithManifest) {
  // Navigate to a.test and configure the element with a manifest on b.test so
  // the manifest fetch is both cross-origin and cross-site.
  const GURL initiating_url = embedded_https_test_server().GetURL(
      "a.test", kInstallElementPageStartUrl);
  const GURL manifest_url =
      embedded_https_test_server().GetURL("b.test", kCrossOriginManifestPath);
  const GURL manifest_id =
      manifest_url.Resolve("/cross-origin-install-element-app");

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
  ASSERT_TRUE(SetButtonManifest(manifest_url));
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptNoLaunch);

  // Send no Access-Control-Allow-Origin header. Arbitrary manifest servers do
  // not need to opt in to this browser-owned fetch.
  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  manifest_handler()
      .OnRequest(kCrossOriginManifestPath)
      .RespondWith(net::HTTP_OK, "application/manifest+json",
                   R"json({
        "name": "Cross-origin install element app",
        "id": "/cross-origin-install-element-app",
        "start_url": "/web_apps/install_element/index.html",
        "scope": "/",
        "display": "standalone",
        "icons": [{
          "src": "/web_apps/install_element/launcher-icon-3x.png",
          "sizes": "144x144",
          "type": "image/png"
        }]
      })json")
      .SetValue(request_future);

  // Click the element to start the install.
  content::WebContentsConsoleObserver success_observer(web_contents());
  success_observer.SetPattern(std::string(kInstallElementId) +
                              "-installresult-success");
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));

  // Verify the browser-owned GET reached b.test without Origin, Referer, or
  // Cookie headers.
  ASSERT_TRUE(request_future.Wait());
  const net::test_server::HttpRequest& request = request_future.Get();
  EXPECT_EQ(request.method, net::test_server::METHOD_GET);
  const auto host = request.headers.find("Host");
  ASSERT_NE(host, request.headers.end());
  EXPECT_EQ(host->second, "b.test:" + base::NumberToString(
                                          embedded_https_test_server().port()));
  EXPECT_FALSE(request.headers.contains("Origin"));
  EXPECT_FALSE(request.headers.contains("Referer"));
  EXPECT_FALSE(request.headers.contains("Cookie"));
  const auto sec_fetch_site = request.headers.find("Sec-Fetch-Site");
  ASSERT_NE(sec_fetch_site, request.headers.end());
  EXPECT_EQ(sec_fetch_site->second, "cross-site");

  // Wait for the element to report that installation succeeded.
  ASSERT_TRUE(success_observer.Wait());

  // Verify the installed app uses the manifest's identity and start URL.
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  ASSERT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  EXPECT_EQ(provider().registrar_unsafe().GetAppStartUrl(app_id),
            manifest_url.Resolve("/web_apps/install_element/index.html"));

  // Verify the install is attributed to the initiating page on a.test.
  const WebApp* app = provider().registrar_unsafe().GetAppById(app_id);
  ASSERT_TRUE(app);
  ASSERT_EQ(app->installed_by().size(), 1u);
  EXPECT_EQ(app->installed_by().front().requesting_url(), initiating_url);
}

class InstallElementLocalNetworkAccessBrowserTest
    : public InstallElementBrowserTestBase {
 public:
  InstallElementLocalNetworkAccessBrowserTest() {
    lna_feature_list_.InitAndEnableFeatureWithParameters(
        network::features::kLocalNetworkAccessChecks,
        {{"LocalNetworkAccessChecksWarn", "false"}});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InstallElementBrowserTestBase::SetUpCommandLine(command_line);
    ASSERT_TRUE(embedded_https_test_server().InitializeAndListen());
    // Treat `embedded_https_test_server()` as IPAddressSpace::kPublic while
    // `secondary_server_` remains on 127.0.0.1 (IPAddressSpace::kLoopback).
    command_line->AppendSwitchASCII(
        network::switches::kIpAddressSpaceOverrides,
        base::StrCat({embedded_https_test_server().host_port_pair().ToString(),
                      "=public"}));
  }

  void SetUpOnMainThread() override {
    secondary_server_.AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(secondary_server_.Start());
    InstallElementBrowserTestBase::SetUpOnMainThread();
    embedded_https_test_server().StartAcceptingConnections();
  }

 protected:
  net::test_server::ExpectationHandler& manifest_handler() {
    return manifest_handler_;
  }

  net::EmbeddedTestServer secondary_server_{
      net::EmbeddedTestServer::TYPE_HTTPS};

 private:
  net::test_server::ExpectationHandler manifest_handler_{&secondary_server_};
  base::test::ScopedFeatureList lna_feature_list_;
};

IN_PROC_BROWSER_TEST_F(InstallElementLocalNetworkAccessBrowserTest,
                       PublicToLoopbackManifestFetch_BlockedByLna) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "a.test", kInstallElementPageStartUrl)));

  permissions::PermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::AutoResponseType::DENY_ALL);
  PermissionRequestTypeRecorder recorder(web_contents());
  content::WebContentsConsoleObserver invalid_data_observer(web_contents());
  invalid_data_observer.SetPattern(std::string(kInstallElementId) +
                                   "-installresult-invalid-data");

  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  manifest_handler()
      .OnRequest(kCrossOriginManifestPath)
      .RespondWith(net::HTTP_OK, "application/manifest+json",
                   R"json({
        "name": "Cross-origin install element app",
        "id": "/cross-origin-install-element-app",
        "start_url": "/web_apps/install_element/index.html",
        "scope": "/",
        "display": "standalone",
        "icons": [{
          "src": "/web_apps/install_element/launcher-icon-3x.png",
          "sizes": "144x144",
          "type": "image/png"
        }]
      })json")
      .SetValue(request_future);

  ASSERT_TRUE(SetButtonManifest(
      secondary_server_.GetURL("b.test", kCrossOriginManifestPath)));
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));

  ASSERT_TRUE(invalid_data_observer.Wait());
  EXPECT_FALSE(request_future.IsReady());
  EXPECT_THAT(recorder.shown_request_types(),
              testing::ElementsAre(permissions::RequestType::kLoopbackNetwork));
}

IN_PROC_BROWSER_TEST_F(
    InstallElementLocalNetworkAccessBrowserTest,
    PublicToLoopbackManifestFetch_AllowedWhenLnaPermissionGranted) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "a.test", kInstallElementPageStartUrl)));

  permissions::PermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::AutoResponseType::ACCEPT_ALL);
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);
  PermissionRequestTypeRecorder recorder(web_contents());

  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  manifest_handler()
      .OnRequest(kCrossOriginManifestPath)
      .RespondWith(net::HTTP_OK, "application/manifest+json",
                   R"json({
        "name": "Cross-origin install element app",
        "id": "/cross-origin-install-element-app",
        "start_url": "/web_apps/install_element/index.html",
        "scope": "/",
        "display": "standalone",
        "icons": [{
          "src": "/web_apps/install_element/launcher-icon-3x.png",
          "sizes": "144x144",
          "type": "image/png"
        }]
      })json")
      .SetValue(request_future);

  const GURL manifest_url =
      secondary_server_.GetURL("b.test", kCrossOriginManifestPath);
  const GURL manifest_id =
      manifest_url.Resolve("/cross-origin-install-element-app");
  ASSERT_TRUE(SetButtonManifest(manifest_url));
  content::WebContentsConsoleObserver success_observer(web_contents());
  success_observer.SetPattern(std::string(kInstallElementId) +
                              "-installresult-success");
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));

  ASSERT_TRUE(request_future.Wait());
  const net::test_server::HttpRequest& request = request_future.Get();
  const auto sec_fetch_site = request.headers.find("Sec-Fetch-Site");
  ASSERT_NE(sec_fetch_site, request.headers.end());
  EXPECT_EQ(sec_fetch_site->second, "cross-site");

  ASSERT_TRUE(success_observer.Wait());
  EXPECT_THAT(recorder.shown_request_types(),
              testing::ElementsAre(permissions::RequestType::kLoopbackNetwork));
  const webapps::AppId app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
}

class InstallElementConnectionAllowlistBrowserTest
    : public InstallElementCrossOriginManifestBrowserTest {
 public:
  InstallElementConnectionAllowlistBrowserTest() {
    allowlist_feature_list_.InitAndEnableFeature(
        network::features::kConnectionAllowlists);
  }

  void SetUpOnMainThread() override {
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.relative_url !=
              "/connection_allowlist_install_element.html") {
            return nullptr;
          }
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          response->AddCustomHeader("Connection-Allowlist",
                                    "(response-origin)");
          response->set_content(R"html(
<html>
<body>
  <div id="parent">
    <install id="install-app"></install>
  </div>
  <script>
    document.getElementById('parent').addEventListener(
        'installresult', (event) => {
          console.log(event.target.id + '-installresult-' + event.result);
        });
  </script>
</body>
</html>)html");
          return response;
        }));
    InstallElementCrossOriginManifestBrowserTest::SetUpOnMainThread();
  }

 private:
  base::test::ScopedFeatureList allowlist_feature_list_;
};

IN_PROC_BROWSER_TEST_F(InstallElementConnectionAllowlistBrowserTest,
                       CrossOriginManifestFetch_BlockedByConnectionAllowlist) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "a.test", "/connection_allowlist_install_element.html")));
  ASSERT_TRUE(SetButtonManifest(
      embedded_https_test_server().GetURL("b.test", kCrossOriginManifestPath)));
  PermissionRequestTypeRecorder recorder(web_contents());
  content::WebContentsConsoleObserver invalid_data_observer(web_contents());
  invalid_data_observer.SetPattern(std::string(kInstallElementId) +
                                   "-installresult-invalid-data");

  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  manifest_handler()
      .OnRequest(kCrossOriginManifestPath)
      .RespondWith(net::HTTP_OK, "application/manifest+json",
                   R"json({
        "name": "Cross-origin install element app",
        "id": "/cross-origin-install-element-app",
        "start_url": "/web_apps/install_element/index.html",
        "scope": "/",
        "display": "standalone",
        "icons": [{
          "src": "/web_apps/install_element/launcher-icon-3x.png",
          "sizes": "144x144",
          "type": "image/png"
        }]
      })json")
      .SetValue(request_future);

  ASSERT_TRUE(ClickElementWithId(kInstallElementId));

  ASSERT_TRUE(invalid_data_observer.Wait());
  EXPECT_FALSE(request_future.IsReady());
  EXPECT_TRUE(recorder.shown_request_types().empty());
}

// The user declines the install dialog, so no app is installed.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest,
                       InstallWithManifest_UserDenies) {
  base::HistogramTester histograms;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_decline =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kDeny);
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(manifest_url));

  ASSERT_TRUE(ClickElementWithId(kInstallElementId));

  WaitForAbortedEvent(kInstallElementId);
  EXPECT_TRUE(provider().registrar_unsafe().GetAppIds().empty());

  histograms.ExpectBucketCount(
      kInstallResultUma, web_app::WebInstallServiceResult::kCanceledByUser, 1);
  histograms.ExpectBucketCount(
      kInstallTypeUma, web_app::WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallResultUma,
      web_app::WebInstallServiceResult::kCanceledByUser, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallTypeUma,
      web_app::WebInstallServiceType::kBackgroundDocument, 1);

  auto ukm_entries = ukm_recorder.GetEntriesByName(
      ukm::builders::WebApp_WebInstall::kEntryName);
  ASSERT_EQ(2u, ukm_entries.size());
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[0], kElementRequestingPageUkm,
      static_cast<int>(web_app::WebInstallServiceResult::kCanceledByUser));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[0]->source_id),
            ukm::SourceIdType::NAVIGATION_ID);
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[1], kElementInstalledAppUkm,
      static_cast<int>(web_app::WebInstallServiceResult::kCanceledByUser));
  EXPECT_EQ(ukm::GetSourceIdType(ukm_entries[1]->source_id),
            ukm::SourceIdType::APP_ID);
}

// The <install> element provides consent through its own trusted gesture, so a
// blocked Web Install content setting does not prevent the install.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest,
                       InstallWithManifest_IgnoresDeniedPermission) {
  base::HistogramTester histograms;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(manifest_url));

  // Block the Web Install content setting for this origin; the element path
  // skips the content-setting prompt, so the install still proceeds.
  BlockWebInstallPermission(manifest_url);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  browser_created_observer.Wait();

  WaitForSuccessEvent(kInstallElementId);

  webapps::AppId app_id = GenerateAppIdFromManifestId(webapps::ManifestId(
      embedded_https_test_server().GetURL(kInstallElementPageId)));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectBucketCount(kInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
}

// Clicking the element for an already-installed app launches it through a
// launch dialog instead of reinstalling, recording kSuccessAlreadyInstalled.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest,
                       InstallWithManifest_AlreadyInstalled) {
  // There should be no apps installed initially.
  EXPECT_EQ(provider().registrar_unsafe().GetAppIds().size(), 0u);

  base::HistogramTester histograms;

  // Pre-install the app as a background document and close its window so the
  // manifest element click hits the already-installed launch path instead of a
  // fresh install. The custom-id install URL and the element manifest declare
  // the same app id ("/some_id").
  const GURL background_doc_install_url =
      embedded_https_test_server().GetURL(kCustomIdPageInstallUrl);
  webapps::AppId installed_app_id = web_app::InstallWebAppInNewTabAndClose(
      browser(), background_doc_install_url);

  // Verify the pre-installed app id matches the manifest's computed app id.
  const GURL manifest_id =
      embedded_https_test_server().GetURL(kInstallElementPageId);
  EXPECT_EQ(installed_app_id,
            GenerateAppIdFromManifestId(webapps::ManifestId(manifest_id)));
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      installed_app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Navigate to a page with <install> elements and point the element at the
  // manifest for the already-installed app.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));
  const GURL manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(manifest_url));
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  // Click the install element. The already-installed path shows a launch dialog
  // and launches the app instead of reinstalling.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  browser_created_observer.Wait();

  // Verify installresult event was fired with "success".
  WaitForSuccessEvent(kInstallElementId);
  test::CompletePageLoadForAllWebContents();

  // The app is still installed and was launched via the Web Install API.
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      installed_app_id, WebAppFilter::LaunchableFromInstallApi()));

  histograms.ExpectBucketCount("WebApp.LaunchSource",
                               apps::LaunchSource::kFromWebInstallApi, 1);
  histograms.ExpectBucketCount(
      kInstallResultUma,
      web_app::WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  histograms.ExpectBucketCount(
      kInstallTypeUma, web_app::WebInstallServiceType::kBackgroundDocument, 1);
  // Check the varianted UMAs.
  histograms.ExpectBucketCount(
      kVariantedInstallResultUma,
      web_app::WebInstallServiceResult::kSuccessAlreadyInstalled, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallTypeUma,
      web_app::WebInstallServiceType::kBackgroundDocument, 1);
}

// An app installed then uninstalled without reloading the page reinstalls
// fresh on the next click: the app is gone, so the install dialog shows and a
// normal install (kSuccess) runs rather than a launch.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest,
                       InstallWithManifest_AlreadyInstalledThenUninstalled) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  // Accept the install dialog without launching: this test exercises the
  // install/reinstall result, not launch behavior, so no app window is opened.
  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptNoLaunch);

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(manifest_url));

  webapps::AppId app_id = GenerateAppIdFromManifestId(webapps::ManifestId(
      embedded_https_test_server().GetURL(kInstallElementPageId)));

  // Install the app once.
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  WaitForSuccessEvent(kInstallElementId);
  // Wait for the previous install to finish tearing down before reinstalling.
  // The success event fires before the install dialog widget (which owns the
  // ML install tracker) is destroyed, so reinstalling now would be rejected
  // with kInstallInProgress.
  auto* promoter =
      webapps::MLInstallabilityPromoter::FromWebContents(web_contents());
  ASSERT_TRUE(base::test::RunUntil(
      [promoter]() { return !promoter->HasCurrentInstall(); }));
  ASSERT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Uninstall without reloading the page; the app must be cleanly removed.
  test::UninstallWebApp(profile(), app_id);
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  EXPECT_FALSE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));

  // Click again without refreshing the page. The app is gone, so the install
  // flow runs fresh and reinstalls it. Scope the histograms to this reinstall.
  base::HistogramTester histograms;
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  WaitForSuccessEvent(kInstallElementId);
  EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
      app_id, WebAppFilter::LaunchableFromInstallApi()));
  histograms.ExpectBucketCount(kInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(
      kInstallTypeUma, web_app::WebInstallServiceType::kBackgroundDocument, 1);
  histograms.ExpectBucketCount(kVariantedInstallResultUma,
                               web_app::WebInstallServiceResult::kSuccess, 1);
  histograms.ExpectBucketCount(
      kVariantedInstallTypeUma,
      web_app::WebInstallServiceType::kBackgroundDocument, 1);
}

// The manifest path must not surface a permission prompt: the element's trusted
// user gesture provides consent (triggered_from_element skip branch in
// WebInstallServiceImpl::OnManifestParsed).
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest,
                       ManifestInstallDoesNotPromptForPermission) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  permissions::PermissionRequestObserver observer(web_contents());
  const GURL manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(manifest_url));
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));

  WaitForSuccessEvent(kInstallElementId);

  // Element consent replaces the permission prompt; none should be shown.
  EXPECT_FALSE(observer.request_shown());
}

///////////////////////////////////////////////////////////////////////////////
// Bad input error cases - bad manifests, invalid URLs, etc
///////////////////////////////////////////////////////////////////////////////

// Unresolvable manifest URL: fetch fails, parsed manifest is null -> kDataError
// -> invalid-data.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, InvalidManifestUrl) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  ASSERT_TRUE(SetButtonManifest(GURL("https://invalid.url")));
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  WaitForInvalidDataEvent(kInstallElementId);
}

// Manifest URL resolves to a non-manifest resource (HTML): parsing fails ->
// kDataError -> invalid-data.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, ManifestParseFailure) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  const GURL not_a_manifest =
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl);
  ASSERT_TRUE(SetButtonManifest(not_a_manifest));
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  WaitForInvalidDataEvent(kInstallElementId);
}

// manifestid set without a manifest attribute is rejected in Blink
// (HTMLInstallElement::OnActivated) -> invalid-data.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, ManifestIdOnly) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  const GURL manifest_id =
      embedded_https_test_server().GetURL(kInstallElementPageId);
  ASSERT_TRUE(SetButtonManifestId(manifest_id));
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  WaitForInvalidDataEvent(kInstallElementId);
}

// A manifest whose declared id does not match the manifestid attribute is
// rejected with kManifestIdMismatch -> kDataError -> invalid-data.
IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, ManifestIdMismatch) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  const GURL manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(manifest_url));

  // manifestid that cannot equal the manifest's declared id ("some_id"),
  // forcing the mismatch rejection.
  const GURL mismatched_manifest_id =
      embedded_https_test_server().GetURL("/completely_different_id");
  ASSERT_TRUE(SetButtonManifestId(mismatched_manifest_id));

  ASSERT_TRUE(ClickElementWithId(kInstallElementId));

  WaitForInvalidDataEvent(kInstallElementId);
  EXPECT_TRUE(provider().registrar_unsafe().GetAppIds().empty());
}

IN_PROC_BROWSER_TEST_F(InstallElementBrowserTest, ManifestWithoutIcons) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  bool dialog_shown = false;
  views::AnyWidgetObserver observer{views::test::AnyWidgetTestPasskey{}};
  observer.set_shown_callback(
      base::BindLambdaForTesting([&dialog_shown](views::Widget* widget) {
        if (widget->GetName() == "WebAppInstallFlowDialog" ||
            widget->GetName() == "WebInstallLaunchDialog") {
          dialog_shown = true;
        }
      }));

  ASSERT_TRUE(SetButtonManifest(
      embedded_https_test_server().GetURL(kInstallElementNoIconsManifestUrl)));
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  WaitForInvalidDataEvent(kInstallElementId);

  EXPECT_FALSE(dialog_shown);
  EXPECT_TRUE(provider().registrar_unsafe().GetAppIds().empty());
}

class InstallElementAndApiInteractionBrowserTest
    : public InstallElementBrowserTestBase {
 public:
  InstallElementAndApiInteractionBrowserTest() {
    additional_features_.InitAndEnableFeature(
        blink::features::kWebAppInstallation);
  }

 private:
  base::test::ScopedFeatureList additional_features_;
};

// Regression test for crbug.com/487568011: an element install must not cause a
// later navigator install on the same document to bypass permission checks.
IN_PROC_BROWSER_TEST_F(InstallElementAndApiInteractionBrowserTest,
                       InstallApiRespectsPermissionsAfterElementInstall) {
  const GURL requesting_page =
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), requesting_page));

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptNoLaunch);

  const GURL element_manifest_url =
      embedded_https_test_server().GetURL(kInstallElementManifestUrl);
  ASSERT_TRUE(SetButtonManifest(element_manifest_url));
  ASSERT_TRUE(ClickElementWithId(kInstallElementId));
  WaitForSuccessEvent(kInstallElementId);

  auto* promoter =
      webapps::MLInstallabilityPromoter::FromWebContents(web_contents());
  ASSERT_TRUE(base::test::RunUntil(
      [promoter]() { return !promoter->HasCurrentInstall(); }));

  const GURL api_manifest_url = embedded_https_test_server().GetURL(
      "/web_apps/nesting/manifest_with_id.json");
  const GURL api_manifest_id =
      embedded_https_test_server().GetURL("/web_apps/nesting/parent-app-id");
  BlockWebInstallPermission(requesting_page);

  content::EvalJsResult result = content::EvalJs(
      web_contents(),
      content::JsReplace("navigator.install({manifest: $1, manifestId: $2})"
                         ".then(() => 'success')"
                         ".catch(error => error.name)",
                         api_manifest_url.spec(), api_manifest_id.spec()));
  EXPECT_EQ("AbortError", result.ExtractString());

  const webapps::AppId api_app_id =
      GenerateAppIdFromManifestId(webapps::ManifestId(api_manifest_id));
  EXPECT_FALSE(provider().registrar_unsafe().AppMatches(
      api_app_id, WebAppFilter::LaunchableFromInstallApi()));
}

class InstallElementRealSecurityBrowserTest : public WebAppBrowserTestBase {
 public:
  InstallElementRealSecurityBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kInstallElement},
        {blink::features::kBypassPepcSecurityForTesting});
  }

  content::WebContents* web_contents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// End-to-end test with `BypassPepcSecurityForTesting` disabled: verifies real
// `PermissionService` PEPC registration, waiting for `isValid`, and a real
// trusted input click installing via `ElementInstallFromManifest()`.
IN_PROC_BROWSER_TEST_F(InstallElementRealSecurityBrowserTest,
                       TrustedClickInstallsApp) {
  content::WebContentsConsoleObserver console_observer(web_contents());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(kInstallElementPageStartUrl)));

  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents(),
                           content::JsReplace(
                               "document.getElementById($1).isValid === true",
                               kInstallElementId),
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE)
        .ExtractBool();
  }));
  ASSERT_FALSE(
      web_contents()->GetPrimaryMainFrame()->HasTransientUserActivation());

  base::AutoReset<web_app::InstallDialogTestResponse> auto_accept_pwa =
      web_app::SetPwaInstallationAutoRespondForTesting(
          web_app::InstallDialogTestResponse::kAcceptAndLaunch);

  console_observer.SetPattern("install-app-installresult-success");
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  content::SimulateMouseClickOrTapElementWithId(web_contents(),
                                                kInstallElementId);
  BrowserWindowInterface* web_app_browser = browser_created_observer.Wait();
  EXPECT_TRUE(web_app_browser);

  EXPECT_TRUE(console_observer.Wait());
}

}  // namespace web_app
