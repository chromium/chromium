// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/metrics/statistics_recorder.h"
#include "base/process/process_handle.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/extensions/api/tabs/windows_api.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chrome/browser/page_load_metrics/page_load_metrics_initialize.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_dispatcher.h"
#include "chrome/browser/ui/initial_webui/initial_webui_profile_service.h"
#include "chrome/browser/ui/initial_webui/initial_webui_profile_service_factory.h"
#include "chrome/browser/ui/initial_webui/initial_webui_utils.h"
#include "chrome/browser/ui/initial_webui/initial_webui_window_metrics_manager.h"
#include "chrome/browser/ui/initial_webui/window_creation.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/startup/startup_browser_creator_impl.h"
#include "chrome/browser/ui/startup/startup_types.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/side_panel/reading_list/reading_list_ui.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_prerenderer.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/toolbar_state_fetcher_impl.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_test_utils.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "chrome/browser/ui/webui/webui_url_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/profile_destruction_waiter.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/metrics/mapping/metrics_mapping_features.h"
#include "components/metrics/mapping/metrics_name_mapping.pb.h"
#include "components/prefs/pref_service.h"
#include "components/startup_metric_utils/browser/startup_metric_utils.h"
#include "components/ukm/gmock_matchers.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/viz/common/features.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/site_instance_process_assignment.h"
#include "content/public/browser/spare_render_process_host_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_ui_browsertest_util.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/common/extension_builder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/widget/widget.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_WIN)
#include "base/scoped_observation.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

namespace initial_webui {
namespace {

constexpr char kTestMetricName[] =
    "Navigation.DocumentLoader.DidCommitNavigation";
constexpr char kTestMetricNameRenamed[] =
    "Webium.Navigation.DocumentLoader.DidCommitNavigation";

}  // namespace

// Initializes a web ui controller after navigation. Note that this is probably
// an indication that these tests require too much insight into the state of
// inner implementation details, or there is some deficiency in the testing
// framework. Perhaps these tests should be promoted to ui tests.
class WebUIControllerInitalizer : protected content::WebContentsObserver {
 public:
  ~WebUIControllerInitalizer() override = default;

  virtual void Init(content::WebUIController* web_ui_controller) = 0;
  void Watch(content::WebContents* web_contents) {
    content::WebContentsObserver::Observe(web_contents);
  }

 protected:
  void DidFinishNavigation(content::NavigationHandle* handle) override {
    auto* controller = handle->GetWebContents()->GetWebUI()->GetController();
    Init(controller);
    content::WebContentsObserver::Observe(nullptr);
  }
};

// We should probably just hoist the concrete DependencyProvider out of the
// webview class so that it's portable enough for use in test.
class ToolbarDependencyProvider : public WebUIToolbarUI::DependencyProvider {
 public:
  explicit ToolbarDependencyProvider(BrowserWindowInterface* browser)
      : browser_(browser) {}

  ~ToolbarDependencyProvider() override = default;

  base::WeakPtr<DependencyProvider> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

  // This might blow up in the future. We are implicitly assuming that the
  // delegate isn't going to be used in this test.
  browser_controls_api::BrowserControlsService::BrowserControlsServiceDelegate*
  GetBrowserControlsDelegate() override {
    return nullptr;
  }

  toolbar_ui_api::ToolbarUIService::ToolbarUIServiceDelegate*
  GetToolbarUIServiceDelegate() override {
    return nullptr;
  }

  std::unique_ptr<toolbar_ui_api::ToolbarStateFetcher> GetToolbarStateFetcher()
      override {
    return std::make_unique<toolbar_ui_api::ToolbarStateFetcherImpl>(
        base::BindLambdaForTesting([]() { return CreateValidToolbarState(); }));
  }

  std::unique_ptr<toolbar_ui_api::IconTableFetcher> GetIconTableFetcher()
      override {
    return std::make_unique<FakeIconTableFetcher>();
  }

  CommandUpdater* GetCommandUpdater() override {
    return reinterpret_cast<CommandUpdater*>(
        chrome::BrowserCommandController::From(browser_));
  }

  OmniboxController* GetOmniboxController() override { return nullptr; }

 private:
  raw_ptr<BrowserWindowInterface> browser_;
  base::WeakPtrFactory<DependencyProvider> weak_factory_{this};
};

class WebUIToolbarInitializer : public WebUIControllerInitalizer {
 public:
  explicit WebUIToolbarInitializer(BrowserWindowInterface* browser)
      : injector_(browser) {}

  ~WebUIToolbarInitializer() override = default;

  void Init(content::WebUIController* controller) override {
    auto* toolbar_controller = controller->GetAs<WebUIToolbarUI>();
    toolbar_controller->Init(&injector_);
  }

 private:
  ToolbarDependencyProvider injector_;
};

class InitialWebUIBrowserTestBase : public InProcessBrowserTest {
 public:
  explicit InitialWebUIBrowserTestBase(
      std::vector<base::test::FeatureRefAndParams> additional_features = {},
      std::vector<base::test::FeatureRef> disabled_features = {}) {
    std::vector<base::test::FeatureRefAndParams> base_features = {
        {features::kInitialWebUI, {}},
        {features::kWebUIReloadButton, {}},
        {features::kSkipIPCChannelPausingForNonGuests, {}},
        {features::kWebUIInProcessResourceLoadingV2, {}}};

    std::vector<base::test::FeatureRefAndParams> features;
    features.reserve(base_features.size() + additional_features.size());

    for (const auto& base_f : base_features) {
      bool overridden = false;
      for (const auto& add_f : additional_features) {
        if (&add_f.feature.get() == &base_f.feature.get()) {
          overridden = true;
          break;
        }
      }
      if (!overridden) {
        features.push_back(base_f);
      }
    }

    for (const auto& add_f : additional_features) {
      features.push_back(add_f);
    }

    scoped_feature_list_.InitWithFeaturesAndParameters(features,
                                                       disabled_features);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

 protected:
  ukm::TestAutoSetUkmRecorder& ukm_recorder() { return *ukm_recorder_; }

  std::unique_ptr<content::WebContents> CreateAndNavigateWebContents(
      const GURL& url,
      WebUIControllerInitalizer* initializer) {
    // Create a new WebContents, since initial WebUI navigations are only
    // allowed to happen as the first navigation in a new WebContents.
    content::BrowserContext* browser_context = browser()
                                                   ->tab_strip_model()
                                                   ->GetActiveWebContents()
                                                   ->GetBrowserContext();
    content::WebContents::CreateParams new_contents_params(
        browser_context,
        content::SiteInstance::CreateForURL(browser_context, url));
    new_contents_params.is_for_initial_webui =
        content::WebUIConfigMap::GetInstance().GetInitialWebUIConfig(
            browser_context, url) != nullptr;
    std::unique_ptr<content::WebContents> new_web_contents(
        content::WebContents::Create(new_contents_params));
    if (initializer) {
      initializer->Watch(new_web_contents.get());
    }
    webui::SetBrowserWindowInterface(new_web_contents.get(), browser());
    // UKM PageLoad metrics for Initial WebUI are recorded by
    // `UkmPageLoadMetricsObserver`, which is attached to the WebContents via
    // `MetricsWebContentsObserver`. For "bare" WebContents created manually in
    // tests, we must explicitly call this to ensure the observer is attached.
    InitializePageLoadMetricsForWebContents(new_web_contents.get());

    // Navigate to `url`.
    content::NavigationController& controller =
        new_web_contents->GetController();
    content::TestNavigationObserver navigation_observer(url);
    navigation_observer.WatchExistingWebContents();
    auto handle = controller.LoadURLWithParams(
        content::NavigationController::LoadURLParams(url));

    navigation_observer.Wait();

    // Ensure the navigation successfully commits.
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
    EXPECT_EQ(navigation_observer.last_navigation_url(), url);

    return new_web_contents;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder_;
};

using InitialWebUINavigationBrowserTest = InitialWebUIBrowserTestBase;

// TopChrome WebUI flag should be correctly set even if a non-TopChrome WebUI is
// created first.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       Flag_NonTopChromeCommittedFirst) {
  // 1) Navigate to non-TopChrome WebUI in a new WebContents.
  GURL url(chrome::kChromeUIVersionURL);
  EXPECT_FALSE(UsesTopChromeWebUIProcess(url));
  EXPECT_EQ(nullptr,
            content::WebUIConfigMap::GetInstance().GetInitialWebUIConfig(
                browser()->GetProfile(), url));
  std::unique_ptr<content::WebContents> non_initial_webui_web_contents =
      CreateAndNavigateWebContents(url, nullptr);
  // Ensure that the process doesn't have the TopChrome WebUI flag set.
  EXPECT_FALSE(non_initial_webui_web_contents->GetPrimaryMainFrame()
                   ->GetProcess()
                   ->IsForTopChromeWebUI());

  // 2) Navigate to initial WebUI in a new WebContents.
  GURL url2(chrome::kChromeUIWebUIToolbarURL);
  EXPECT_TRUE(UsesTopChromeWebUIProcess(url2));
  EXPECT_NE(nullptr,
            content::WebUIConfigMap::GetInstance().GetInitialWebUIConfig(
                browser()->GetProfile(), url2));
  WebUIToolbarInitializer initializer(browser());

  std::unique_ptr<content::WebContents> initial_webui_web_contents =
      CreateAndNavigateWebContents(url2, &initializer);
  // Ensure that the process has the TopChrome WebUI flag set.
  EXPECT_TRUE(initial_webui_web_contents->GetPrimaryMainFrame()
                  ->GetProcess()
                  ->IsForTopChromeWebUI());

  // Non-Initial WebUI populates default web-content generic font family maps
  // (e.g. "Times New Roman"), whereas Initial WebUI clears them to avoid
  // prewarming or loading unused default web fonts during startup.
  const blink::web_pref::WebPreferences& non_initial_prefs =
      non_initial_webui_web_contents->GetOrCreateWebPreferences();
  EXPECT_FALSE(non_initial_prefs.standard_font_family_map.empty());
  EXPECT_FALSE(non_initial_prefs.serif_font_family_map.empty());

  const blink::web_pref::WebPreferences& initial_prefs =
      initial_webui_web_contents->GetOrCreateWebPreferences();
  EXPECT_TRUE(initial_prefs.standard_font_family_map.empty());
  EXPECT_TRUE(initial_prefs.fixed_font_family_map.empty());
  EXPECT_TRUE(initial_prefs.serif_font_family_map.empty());
  EXPECT_TRUE(initial_prefs.sans_serif_font_family_map.empty());
  EXPECT_TRUE(initial_prefs.cursive_font_family_map.empty());
  EXPECT_TRUE(initial_prefs.fantasy_font_family_map.empty());
  EXPECT_TRUE(initial_prefs.math_font_family_map.empty());

  EXPECT_EQ("flex", content::EvalJs(initial_webui_web_contents.get(),
                                    "getComputedStyle(document.querySelector("
                                    "'toolbar-app')).display"));
}

// Initial WebUI shares its process with other TopChrome WebUIs, and all of them
// have the TopChrome WebUI flag set.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       InitialWebUIProcessSharing) {
  // 1) Navigate to initial WebUI in a new WebContents.
  GURL url(chrome::kChromeUIWebUIToolbarURL);
  EXPECT_TRUE(UsesTopChromeWebUIProcess(url));
  WebUIToolbarInitializer initializer(browser());
  std::unique_ptr<content::WebContents> initial_webui_web_contents =
      CreateAndNavigateWebContents(url, &initializer);

  // Ensure that the process has the TopChrome WebUI flag set.
  EXPECT_TRUE(initial_webui_web_contents->GetPrimaryMainFrame()
                  ->GetProcess()
                  ->IsForTopChromeWebUI());

  // 2) Navigate to another TopChrome WebUI (but not Initial WebUI) in a new
  // WebContents.
  GURL url2(chrome::kChromeUITabSearchURL);
  EXPECT_TRUE(UsesTopChromeWebUIProcess(url2));
  std::unique_ptr<content::WebContents> non_initial_webui_web_contents =
      CreateAndNavigateWebContents(url2, nullptr);

  // It also has the TopChrome WebUI flag set.
  EXPECT_TRUE(non_initial_webui_web_contents->GetPrimaryMainFrame()
                  ->GetProcess()
                  ->IsForTopChromeWebUI());
  // Initial WebUI and the other TopChrome WebUI should share a process.
  EXPECT_EQ(
      initial_webui_web_contents->GetPrimaryMainFrame()->GetProcess(),
      non_initial_webui_web_contents->GetPrimaryMainFrame()->GetProcess());

  // 3) Navigate to initial WebUI again in a new WebContents.
  std::unique_ptr<content::WebContents> initial_webui_web_contents2 =
      CreateAndNavigateWebContents(url, &initializer);

  // Initial WebUI should share a process with the other Initial WebUI
  // WebContents.
  EXPECT_EQ(initial_webui_web_contents->GetPrimaryMainFrame()->GetProcess(),
            initial_webui_web_contents2->GetPrimaryMainFrame()->GetProcess());

  // 4) Navigate to another non-Initial TopChrome WebUI in a new WebContents.
  GURL url3 = ReadingListUIConfig::GetURL();
  EXPECT_TRUE(UsesTopChromeWebUIProcess(url3));
  std::unique_ptr<content::WebContents> non_initial_webui_web_contents2 =
      CreateAndNavigateWebContents(url3, nullptr);

  // Non-Initial TopChrome WebUIs should share a process with each other and
  // with the Initial WebUI.
  EXPECT_EQ(
      non_initial_webui_web_contents->GetPrimaryMainFrame()->GetProcess(),
      non_initial_webui_web_contents2->GetPrimaryMainFrame()->GetProcess());
}

// Verifies that UKM PageLoad metrics are correctly recorded for an Initial
// WebUI navigation. This test checks that:
// 1. The UKM recorder is active and receives entries.
// 2. `MetricsWebContentsObserver` is correctly attached to the WebContents.
// 3. The UKM flush (triggered by WebContents destruction) correctly records
//    the buffered PageLoad metrics.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest, RecordPageLoadUKM) {
  using PageLoad = ukm::builders::InitialWebUIPageLoad;

  // 1) Navigate to initial WebUI.
  GURL url(chrome::kChromeUIWebUIToolbarURL);
  WebUIToolbarInitializer initializer(browser());
  std::unique_ptr<content::WebContents> initial_webui_web_contents =
      CreateAndNavigateWebContents(url, &initializer);

  // 2) Set up a RunLoop to wait for the UKM entry.
  base::RunLoop ukm_loop;
  ukm_recorder().SetOnAddEntryCallback(PageLoad::kEntryName,
                                       ukm_loop.QuitClosure());

  // 3) Close the WebContents to trigger the UKM flush.
  initial_webui_web_contents.reset();

  // 4) Wait for the UKM entry to be recorded.
  if (ukm_recorder().GetEntriesByName(PageLoad::kEntryName).empty()) {
    ukm_loop.Run();
  }

  // 5) Verify UKM recording.
  auto entries = ukm_recorder().GetEntriesByName(PageLoad::kEntryName);
  EXPECT_FALSE(entries.empty());
}

class InitialWebUINavigationTimelineBrowserTest : public InProcessBrowserTest {
 public:
  InitialWebUINavigationTimelineBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> features = {
        {features::kInitialWebUI, {}},
        {features::kWebUIReloadButton, {{"prewarm_webui", "false"}}},
        {features::kSkipIPCChannelPausingForNonGuests, {}},
        {features::kWebUIInProcessResourceLoadingV2, {}}};
    scoped_feature_list_.InitWithFeaturesAndParameters(
        features, {features::kSpareRendererForSitePerProcess});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(
        switches::kForceNavigationTimelineUkmRecordingForTesting);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

 protected:
  ukm::TestAutoSetUkmRecorder& ukm_recorder() { return *ukm_recorder_; }

  std::unique_ptr<content::WebContents>
  CreateAndNavigateWebContentsWithoutPrecreatedRenderer(
      const GURL& url,
      WebUIControllerInitalizer* initializer) {
    content::BrowserContext* browser_context = browser()
                                                   ->tab_strip_model()
                                                   ->GetActiveWebContents()
                                                   ->GetBrowserContext();
    content::WebContents::CreateParams new_contents_params(
        browser_context,
        content::SiteInstance::CreateForURL(browser_context, url));
    new_contents_params.desired_renderer_state =
        content::WebContents::CreateParams::kNoRendererProcess;
    new_contents_params.is_for_initial_webui =
        content::WebUIConfigMap::GetInstance().GetInitialWebUIConfig(
            browser_context, url) != nullptr;
    std::unique_ptr<content::WebContents> new_web_contents(
        content::WebContents::Create(new_contents_params));
    if (initializer) {
      initializer->Watch(new_web_contents.get());
    }
    webui::SetBrowserWindowInterface(new_web_contents.get(), browser());
    InitializePageLoadMetricsForWebContents(new_web_contents.get());

    // Clean up any spare renderers to force a new process creation.
    content::SpareRenderProcessHostManager::Get().CleanupSparesForTesting();

    // Navigate to `url`.
    content::NavigationController& controller =
        new_web_contents->GetController();
    content::TestNavigationObserver navigation_observer(url);
    navigation_observer.WatchExistingWebContents();

    controller.LoadURLWithParams(
        content::NavigationController::LoadURLParams(url));
    navigation_observer.Wait();

    return new_web_contents;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder_;
};

// Verifies that UKM NavigationTimeline metrics are correctly recorded for an
// Initial WebUI navigation. This test checks that the NavigationTimeline UKM
// event is recorded and contains the RendererCommitToDidCommitDuration,
// RendererProcessCreated, and RendererProcessLaunched metrics.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationTimelineBrowserTest,
                       RecordNavigationTimelineUKM) {
  using NavigationTimeline = ukm::builders::NavigationTimeline;

  // 1) Navigate to initial WebUI.
  GURL url(chrome::kChromeUIWebUIToolbarURL);
  WebUIToolbarInitializer initializer(browser());

  // 2) Set up a RunLoop to wait for the UKM entry.
  base::RunLoop ukm_loop;
  ukm_recorder().SetOnAddEntryCallback(NavigationTimeline::kEntryName,
                                       ukm_loop.QuitClosure());

  // Use the helper that defers renderer process creation to ensure the process
  // is created after navigation starts.
  std::unique_ptr<content::WebContents> initial_webui_web_contents =
      CreateAndNavigateWebContentsWithoutPrecreatedRenderer(url, &initializer);

  // 3) Wait for the UKM entry to be recorded.
  if (ukm_recorder().GetEntriesByName(NavigationTimeline::kEntryName).empty()) {
    ukm_loop.Run();
  }

  // 4) Verify UKM recording using matchers.
  auto entries =
      ukm_recorder().GetEntriesByName(NavigationTimeline::kEntryName);
  EXPECT_THAT(entries,
              testing::ElementsAre(testing::AllOf(
                  ukm::testing::HasMetric("RendererCommitToDidCommitDuration"),
                  ukm::testing::HasMetric("RendererProcessCreated"),
                  ukm::testing::HasMetric("RendererProcessLaunched"))));
}

class PrewarmedWebUINavigationTimelineBrowserTest
    : public InProcessBrowserTest {
 public:
  PrewarmedWebUINavigationTimelineBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> features = {
        {features::kInitialWebUI, {}},
        {features::kWebUIReloadButton, {{"prewarm_webui", "true"}}},
        {features::kSkipIPCChannelPausingForNonGuests, {}},
        {features::kWebUIInProcessResourceLoadingV2, {}}};
    scoped_feature_list_.InitWithFeaturesAndParameters(
        features, {features::kSpareRendererForSitePerProcess});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(
        switches::kForceNavigationTimelineUkmRecordingForTesting);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

 protected:
  ukm::TestAutoSetUkmRecorder& ukm_recorder() { return *ukm_recorder_; }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder_;
};

// Verifies that UKM NavigationTimeline metrics are correctly recorded (as 0)
// when the pre-warmed WebUI navigation reuses an existing process.
//
// Since the test harness already created the first browser window (and thus
// initialized the toolbar WebUI process), creating a second browser window
// here will trigger pre-warming but it will reuse the existing process.
// This reuse results in process creation/launch times that are in the past
// relative to the new navigation start, leading to negative durations.
// We verify that these are clamped to 0 and correctly recorded.
IN_PROC_BROWSER_TEST_F(PrewarmedWebUINavigationTimelineBrowserTest,
                       RecordNavigationTimelineUKMPrewarmedProcessReused) {
  using NavigationTimeline = ukm::builders::NavigationTimeline;

  // 1) Set up a RunLoop to wait for the UKM entry.
  base::RunLoop ukm_loop;
  ukm_recorder().SetOnAddEntryCallback(NavigationTimeline::kEntryName,
                                       ukm_loop.QuitClosure());

  // 2) Create a new browser window. This should trigger pre-warming of the
  // toolbar WebUI.
  CreateBrowserWindowForTesting(BrowserWindowCreateParams(
      browser()->GetProfile(), /*from_user_gesture=*/true));

  // Wait for the navigation to commit and record UKM.
  if (ukm_recorder().GetEntriesByName(NavigationTimeline::kEntryName).empty()) {
    ukm_loop.Run();
  }

  // 3) Verify UKM recording.
  auto entries =
      ukm_recorder().GetEntriesByName(NavigationTimeline::kEntryName);
  ASSERT_FALSE(entries.empty());

  EXPECT_THAT(
      entries,
      testing::ElementsAre(testing::AllOf(
          ukm::testing::HasMetric("RendererCommitToDidCommitDuration"),
          ukm::testing::HasMetricWithValue("RendererProcessCreated", 0),
          ukm::testing::HasMetricWithValue("RendererProcessLaunched", 0))));
}

// Verifies that when a new browser window is created while another window
// already exists, the `FirstPaintGap metrics with the "WithExistingWindow"
// dimension are recorded.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       RecordsFirstPaintGapDeltaWithExistingWindow) {
  base::HistogramTester histogram_tester;

  // The test harness automatically creates a default browser window on startup.
  // Wait for the new window metric to be recorded.
  // The metric expects "WithExistingWindow" when the new browser has prior
  // windows. Evaluate the actual state to avoid hardcoding test assumptions on
  // platforms where the default browser might not match desktop norms
  // perfectly.
  const std::string expected_metric = base::StrCat(
      {"InitialWebUI.NewWindow.AllSources.",
       ProfileBrowserCollection::GetForProfile(browser()->GetProfile())
                   ->GetSize() > 0
           ? "WithExistingWindow"
           : "WithoutExistingWindow",
       ".BrowserWindowToReloadButton.FirstPaintGap3"});
  base::StatisticsRecorder::HistogramWaiter waiter(expected_metric);

  // Create a new browser window without actively showing/painting it yet.
  BrowserWindowCreateParams params(browser()->GetProfile(),
                                   /*from_user_gesture=*/true);
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowAndRecordCreationSource(
          std::move(params), NewWindowCreationSource::kNewEmptyWindow);

  if (auto* manager = InitialWebUIWindowMetricsManager::From(new_browser)) {
    manager->SkipStartupForTesting();

    base::TimeTicks t1 = base::TimeTicks::Now();
    manager->OnBrowserWindowFirstPresentation(t1);
    manager->GetMetricsDispatcher().OnFirstPaint(t1 + base::Milliseconds(50));
  }

  AddBlankTabAndShow(new_browser);
  waiter.Wait();

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithExistingWindow."
      "BrowserWindowToReloadButton.FirstPaintGap3",
      1);
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.NewEmptyWindow.WithExistingWindow."
      "BrowserWindowToReloadButton.FirstPaintGap3",
      1);
}

// Verifies that showing a new browser window via `Show()` notifies
// `InitialWebUIWindowMetricsManager` and records `ShowRequestedToFirstPaint3`.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       RecordsShowRequestedToFirstPaintForShow) {
  base::HistogramTester histogram_tester;

  BrowserWindowCreateParams params(browser()->GetProfile(),
                                   /*from_user_gesture=*/true);
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowAndRecordCreationSource(
          std::move(params), NewWindowCreationSource::kNavigation);

  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  manager->SkipStartupForTesting();

  new_browser->GetWindow()->Show();
  EXPECT_TRUE(new_browser->GetWindow()->IsVisible());

  base::TimeTicks t1 = base::TimeTicks::Now();
  manager->OnBrowserWindowFirstPresentation(t1);
  manager->GetMetricsDispatcher().OnFirstPaint(t1 + base::Milliseconds(50));

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      1);
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.Navigation.WithExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      1);

  CloseBrowserSynchronously(new_browser);
}

// Verifies that showing a new browser window via `ShowInactive()` (e.g.
// background `Target.createTarget` or inactive window navigations) shows the
// window and records `ShowRequestedToFirstPaint3`.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       RecordsShowRequestedToFirstPaintForShowInactive) {
  base::HistogramTester histogram_tester;

  BrowserWindowCreateParams params(browser()->GetProfile(),
                                   /*from_user_gesture=*/true);
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowAndRecordCreationSource(
          std::move(params), NewWindowCreationSource::kNavigation);

  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  manager->SkipStartupForTesting();

  new_browser->GetWindow()->ShowInactive();
  EXPECT_TRUE(new_browser->GetWindow()->IsVisible());

  base::TimeTicks t1 = base::TimeTicks::Now();
  manager->OnBrowserWindowFirstPresentation(t1);
  manager->GetMetricsDispatcher().OnFirstPaint(t1 + base::Milliseconds(50));

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      1);
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.Navigation.WithExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      1);

  CloseBrowserSynchronously(new_browser);
}

// Verifies that activating a browser window via `Activate()` notifies
// `InitialWebUIWindowMetricsManager` and records `ShowRequestedToFirstPaint3`.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       RecordsShowRequestedToFirstPaintForActivate) {
  base::HistogramTester histogram_tester;

  BrowserWindowCreateParams params(browser()->GetProfile(),
                                   /*from_user_gesture=*/true);
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowAndRecordCreationSource(
          std::move(params), NewWindowCreationSource::kNavigation);

  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  manager->SkipStartupForTesting();

  new_browser->GetWindow()->Activate();

  base::TimeTicks t1 = base::TimeTicks::Now();
  manager->OnBrowserWindowFirstPresentation(t1);
  manager->GetMetricsDispatcher().OnFirstPaint(t1 + base::Milliseconds(50));

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      1);
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.Navigation.WithExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      1);

  CloseBrowserSynchronously(new_browser);
}

// Verifies that closing a shown browser window before its first presentation
// records `ClosedBeforeFirstPaint` metrics for both new and startup windows.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       RecordsClosedBeforeFirstPaintForShow) {
  base::HistogramTester histogram_tester;

  {
    BrowserWindowCreateParams params(browser()->GetProfile(),
                                     /*from_user_gesture=*/true);
    BrowserWindowInterface* new_browser =
        CreateBrowserWindowAndRecordCreationSource(
            std::move(params), NewWindowCreationSource::kNavigation);

    auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
    ASSERT_TRUE(manager);
    manager->SkipStartupForTesting();

    new_browser->GetWindow()->Show();
    views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
        new_browser->GetWindow()->GetNativeWindow());
    ASSERT_TRUE(widget);
    widget->CloseNow();
  }

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithExistingWindow.BrowserWindow."
      "ClosedBeforeFirstPaint3",
      1);
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.Navigation.WithExistingWindow.BrowserWindow."
      "ClosedBeforeFirstPaint3",
      1);

  {
    startup_metric_utils::GetBrowser().ResetSessionForTesting();
#if BUILDFLAG(IS_CHROMEOS)
    startup_metric_utils::GetBrowser().RecordWebContentsStartTime(
        base::TimeTicks::Now());
#endif
    InitialWebUIWindowMetricsManager::ResetForTesting();

    BrowserWindowCreateParams startup_params(browser()->GetProfile(),
                                             /*from_user_gesture=*/true);
    BrowserWindowInterface* startup_browser =
        CreateBrowserWindowForTesting(std::move(startup_params));
    ASSERT_TRUE(startup_browser);

    startup_browser->GetWindow()->Show();
    views::Widget* startup_widget = views::Widget::GetWidgetForNativeWindow(
        startup_browser->GetWindow()->GetNativeWindow());
    ASSERT_TRUE(startup_widget);
    startup_widget->CloseNow();
  }

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.Startup.BrowserWindow.ClosedBeforeFirstPaint", 1);
}

// Verifies that the WebUI toolbar records the reload button creation exactly
// once for a new normal browser window.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       RecordsReloadButtonCreationForNewWindow) {
  ASSERT_TRUE(features::IsWebUIReloadButtonEnabled());
  base::HistogramTester histogram_tester;

  BrowserWindowCreateParams params(browser()->GetProfile(),
                                   /*from_user_gesture=*/true);
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowForTesting(std::move(params));
  ASSERT_TRUE(InitialWebUIWindowMetricsManager::From(new_browser));
  AddBlankTabAndShow(new_browser);

  // The same histogram also records the browser window creation (bucket 0);
  // bucket 1 corresponds to `InitialWebUIView::kReloadButton`.
  histogram_tester.ExpectBucketCount("InitialWebUI.View.Creation",
                                     /*sample=*/1, 1);
}

class InitialWebUINonReloadToolbarBrowserTest : public InProcessBrowserTest {
 public:
  InitialWebUINonReloadToolbarBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIHomeButton,
         features::kSkipIPCChannelPausingForNonGuests,
         features::kWebUIInProcessResourceLoadingV2},
        {features::kWebUIToolbar, features::kWebUIReloadButton});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that when a non-reload WebUI toolbar element is enabled without
// `kWebUIReloadButton`, both `WebUIToolbarWebView` and Views `ReloadButton` are
// created, but only the WebUI toolbar reports InitialWebUI metrics.
IN_PROC_BROWSER_TEST_F(InitialWebUINonReloadToolbarBrowserTest,
                       RecordsCreationOnceForNonReloadWebUIToolbar) {
  ASSERT_TRUE(features::IsWebUIToolbarEnabled());
  ASSERT_FALSE(features::IsWebUIReloadButtonEnabled());
  base::HistogramTester histogram_tester;

  BrowserWindowCreateParams params(browser()->GetProfile(),
                                   /*from_user_gesture=*/true);
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowForTesting(std::move(params));
  ASSERT_TRUE(InitialWebUIWindowMetricsManager::From(new_browser));
  AddBlankTabAndShow(new_browser);

  auto* toolbar_button_provider = ToolbarButtonProvider::From(new_browser);
  ASSERT_TRUE(toolbar_button_provider);
  EXPECT_TRUE(toolbar_button_provider->GetWebUIToolbarViewForTesting());
  EXPECT_TRUE(toolbar_button_provider->GetReloadButton());

  // Bucket 1 corresponds to `InitialWebUIView::kReloadButton`.
  histogram_tester.ExpectBucketCount("InitialWebUI.View.Creation",
                                     /*sample=*/1, 1);
}

// Verifies the `NewWindowCreationSource` that each window creation entry point
// assigns to the window it creates.
class InitialWebUIWindowCreationSourceBrowserTest
    : public InitialWebUIBrowserTestBase {
 protected:
  static std::optional<NewWindowCreationSource> GetCreationSource(
      BrowserWindowInterface* browser) {
    auto* manager = InitialWebUIWindowMetricsManager::From(browser);
    CHECK(manager);
    return manager->GetCreationSourceForTesting();
  }
};

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationSourceBrowserTest,
                       NewEmptyWindow) {
  chrome::NewEmptyWindow(browser()->GetProfile(),
                         /*should_trigger_session_restore=*/false);

  BrowserWindowInterface* const new_browser =
      ui_test_utils::GetBrowserNotInSet({browser()});
  ASSERT_TRUE(new_browser);
  EXPECT_EQ(GetCreationSource(new_browser),
            NewWindowCreationSource::kNewEmptyWindow);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationSourceBrowserTest,
                       MoveTabsToNewWindow) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_EQ(browser()->tab_strip_model()->count(), 2);

  chrome::MoveTabsToNewWindow(browser(), {1});

  BrowserWindowInterface* const new_browser =
      ui_test_utils::GetBrowserNotInSet({browser()});
  ASSERT_TRUE(new_browser);
  EXPECT_EQ(GetCreationSource(new_browser),
            NewWindowCreationSource::kMoveTabsToNewWindow);
}

// Non-process-startup browser launches don't happen on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationSourceBrowserTest, Launch) {
  // Simulate a launch handled by the already running browser process, e.g.
  // from an OS shortcut.
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  StartupBrowserCreatorImpl launch(base::FilePath(), command_line,
                                   chrome::startup::IsFirstRun::kNo);
  launch.Launch(browser()->GetProfile(), chrome::startup::IsProcessStartup::kNo,
                /*restore_tabbed_browser=*/true);

  BrowserWindowInterface* const new_browser =
      ui_test_utils::GetBrowserNotInSet({browser()});
  ASSERT_TRUE(new_browser);
  EXPECT_EQ(GetCreationSource(new_browser), NewWindowCreationSource::kLaunch);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationSourceBrowserTest,
                       SessionRestoreFallback) {
  // Nothing has been saved for this profile yet, so the restore finds no
  // tabbed window and opens a fallback window instead.
  BrowserWindowInterface* const new_browser = SessionRestore::RestoreSession(
      browser()->GetProfile(), /*browser=*/nullptr,
      SessionRestore::SYNCHRONOUS | SessionRestore::RESTORE_BROWSER |
          SessionRestore::ALWAYS_CREATE_TABBED_BROWSER,
      /*startup_tabs=*/{});
  ASSERT_TRUE(new_browser);
  ASSERT_NE(new_browser, browser());
  EXPECT_EQ(GetCreationSource(new_browser),
            NewWindowCreationSource::kSessionRestoreFallback);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationSourceBrowserTest,
                       Navigation) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER |
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  BrowserWindowInterface* const new_browser =
      ui_test_utils::GetBrowserNotInSet({browser()});
  ASSERT_TRUE(new_browser);
  EXPECT_EQ(GetCreationSource(new_browser),
            NewWindowCreationSource::kNavigation);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationSourceBrowserTest, Extension) {
  auto function = base::MakeRefCounted<extensions::WindowsCreateFunction>();
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test").Build();
  function->set_extension(extension.get());
  ASSERT_TRUE(extensions::api_test_utils::RunFunction(function.get(), "[]",
                                                      browser()->GetProfile()));

  BrowserWindowInterface* const new_browser =
      ui_test_utils::GetBrowserNotInSet({browser()});
  ASSERT_TRUE(new_browser);
  EXPECT_EQ(GetCreationSource(new_browser),
            NewWindowCreationSource::kExtension);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationSourceBrowserTest,
                       TabRestoreWindow) {
  chrome::NewEmptyWindow(browser()->GetProfile(),
                         /*should_trigger_session_restore=*/false);
  BrowserWindowInterface* const closed_browser =
      ui_test_utils::GetBrowserNotInSet({browser()});
  ASSERT_TRUE(closed_browser);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(closed_browser,
                                           GURL(chrome::kChromeUIVersionURL)));
  CloseBrowserSynchronously(closed_browser);

  chrome::RestoreTab(browser());

  BrowserWindowInterface* const restored_browser =
      ui_test_utils::GetBrowserNotInSet({browser()});
  ASSERT_TRUE(restored_browser);
  EXPECT_EQ(GetCreationSource(restored_browser),
            NewWindowCreationSource::kSessionRestore);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationSourceBrowserTest,
                       CreateBrowserTestHelper) {
  BrowserWindowInterface* const new_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(new_browser);
  EXPECT_EQ(GetCreationSource(new_browser), NewWindowCreationSource::kTest);
}

// TODO(crbug.com/490810407): Verify that `NavigationTimeline` UKM is recorded.
// `NavigationRequest::GetNavigationTimelineUkmBuilder()` uses a low sampling
// rate such that it is unlikely to be recorded during a test. Adding browser
// test coverage requires a test configuration with a 100% sampling rate.

class InitialWebUIMetricsMappingBrowserTest
    : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUIMetricsMappingBrowserTest() {
    metrics::MetricsNameMappingConfiguration config;
    metrics::MetricsNameMapping* mapping = config.add_rules();
    mapping->set_metric_name(kTestMetricName);
    mapping->set_new_metric_name(kTestMetricNameRenamed);

    std::string serialized_config;
    config.SerializeToString(&serialized_config);
    std::string base64_config = base::Base64Encode(serialized_config);

    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{metrics::features::kWebiumMetricsMapping,
          {{metrics::features::kWebiumMetricsMappingConfig.name,
            base64_config}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(InitialWebUIMetricsMappingBrowserTest,
                       WebiumRendererMetricsAreMapped) {
  base::HistogramTester histogram_tester;

  // Navigate to an initial WebUI page.
  GURL url(chrome::kChromeUIWebUIToolbarURL);
  WebUIToolbarInitializer initializer(browser());
  std::unique_ptr<content::WebContents> initial_webui_web_contents =
      CreateAndNavigateWebContents(url, &initializer);

  // Fetch the histograms from the Webium renderer and merge them into the
  // browser's StatisticsRecorder.
  content::FetchHistogramsFromChildProcesses();
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();

  // The Navigation.DocumentLoader.DidCommitNavigation metric is emitted
  // unconditionally by the renderer upon navigation commit.
  // The base metric should have been renamed by the synchronizer.
  // We check that the Webium-prefixed metric successfully captured
  // the sample by checking the count.
  int total_webium_count = 0;
  for (const base::Bucket& bucket :
       histogram_tester.GetAllSamples(kTestMetricNameRenamed)) {
    total_webium_count += bucket.count;
  }
  EXPECT_GE(total_webium_count, 1);
}

// TODO(crbug.com/491012584, crbug.com/540625890): Flaky on ChromeOS MSan/ASan,
// Win, and Mac.
#if (BUILDFLAG(IS_CHROMEOS) &&                                     \
     (defined(MEMORY_SANITIZER) || defined(ADDRESS_SANITIZER))) || \
    BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_NormalRendererMetricsAreNotMapped \
  DISABLED_NormalRendererMetricsAreNotMapped
#else
#define MAYBE_NormalRendererMetricsAreNotMapped \
  NormalRendererMetricsAreNotMapped
#endif
IN_PROC_BROWSER_TEST_F(InitialWebUIMetricsMappingBrowserTest,
                       MAYBE_NormalRendererMetricsAreNotMapped) {
  base::HistogramTester histogram_tester;

  // Navigate to a regular WebUI page (NOT TopChrome WebUI).
  GURL url(chrome::kChromeUIVersionURL);
  std::unique_ptr<content::WebContents> non_initial_webui_web_contents =
      CreateAndNavigateWebContents(url, nullptr);

  // Fetch histograms and merge them.
  content::FetchHistogramsFromChildProcesses();
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();

  // Because this is NOT a Webium renderer, the metric should NOT be prefixed.
  histogram_tester.ExpectTotalCount(kTestMetricNameRenamed, 0);

  int total_normal_count = 0;
  for (const base::Bucket& bucket :
       histogram_tester.GetAllSamples(kTestMetricName)) {
    total_normal_count += bucket.count;
  }
  EXPECT_GE(total_normal_count, 1);
}

class InitialWebUIMetricsAllowlistBrowserTest
    : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUIMetricsAllowlistBrowserTest() {
    metrics::MetricsNameMappingConfiguration config;
    metrics::MetricsNameMapping* mapping = config.add_rules();
    mapping->set_metric_name(kTestMetricName);
    // No new_metric_name set, so it should be allowed without renaming.

    std::string serialized_config;
    config.SerializeToString(&serialized_config);
    std::string base64_config = base::Base64Encode(serialized_config);

    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{metrics::features::kWebiumMetricsMapping,
          {{metrics::features::kWebiumMetricsMappingConfig.name,
            base64_config}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(InitialWebUIMetricsAllowlistBrowserTest,
                       WebiumRendererMetricsAllowedWithoutRenaming) {
  base::HistogramTester histogram_tester;

  // Navigate to an initial WebUI page.
  GURL url(chrome::kChromeUIWebUIToolbarURL);
  WebUIToolbarInitializer initializer(browser());
  std::unique_ptr<content::WebContents> initial_webui_web_contents =
      CreateAndNavigateWebContents(url, &initializer);

  // Fetch the histograms from the Webium renderer and merge them into the
  // browser's StatisticsRecorder.
  content::FetchHistogramsFromChildProcesses();
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();

  // The Navigation.DocumentLoader.DidCommitNavigation metric is emitted
  // unconditionally by the renderer upon navigation commit.
  // The configuration allows this metric but does NOT provide a rename.
  // We check that the original name is used and NO prefixed version exists.

  // 1. Verify prefixed metric does NOT exist.
  histogram_tester.ExpectTotalCount(kTestMetricNameRenamed, 0);

  // 2. Verify original metric DOES exist.
  int total_count = 0;
  for (const base::Bucket& bucket :
       histogram_tester.GetAllSamples(kTestMetricName)) {
    total_count += bucket.count;
  }
  EXPECT_GE(total_count, 1);
}

class InitialWebUIMetricsDropBrowserTest : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUIMetricsDropBrowserTest() {
    // Enable the feature with an empty configuration.
    // Unflagged Webium renderer metrics (e.g., Blink, V8, and cc histograms)
    // are not mapped or allowed and should be dropped, while histograms exempt
    // from name mapping (such as those from `chrome.histograms`) are kept.
    metrics::MetricsNameMappingConfiguration config;
    std::string serialized_config;
    config.SerializeToString(&serialized_config);
    std::string base64_config = base::Base64Encode(serialized_config);

    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{metrics::features::kWebiumMetricsMapping,
          {{metrics::features::kWebiumMetricsMappingConfig.name,
            base64_config}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// TODO(crbug.com/491012584): Flaky on ChromeOS MSan and Linux MSan.
#if (BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)) && defined(MEMORY_SANITIZER)
#define MAYBE_WebiumRendererMetricsDroppedIfNoRule \
  DISABLED_WebiumRendererMetricsDroppedIfNoRule
#else
#define MAYBE_WebiumRendererMetricsDroppedIfNoRule \
  WebiumRendererMetricsDroppedIfNoRule
#endif
IN_PROC_BROWSER_TEST_F(InitialWebUIMetricsDropBrowserTest,
                       MAYBE_WebiumRendererMetricsDroppedIfNoRule) {
  base::HistogramTester histogram_tester;

  // Navigate to an initial WebUI page.
  GURL url(chrome::kChromeUIWebUIToolbarURL);
  WebUIToolbarInitializer initializer(browser());
  std::unique_ptr<content::WebContents> initial_webui_web_contents =
      CreateAndNavigateWebContents(url, &initializer);

  ASSERT_TRUE(content::ExecJs(initial_webui_web_contents.get(), R"(
    chrome.histograms.recordBoolean('Test.Webium.Boolean', true);
    chrome.histograms.recordPercentage('Test.Webium.Percentage', 50);
    chrome.histograms.recordSmallCount('Test.Webium.SmallCount', 10);
    chrome.histograms.recordMediumCount('Test.Webium.MediumCount', 100);
    chrome.histograms.recordCount('Test.Webium.Count', 1000);
    chrome.histograms.recordTime('Test.Webium.Time', 100);
    chrome.histograms.recordMediumTime('Test.Webium.MediumTime', 1000);
    chrome.histograms.recordLongTime('Test.Webium.LongTime', 10000);
    chrome.histograms.recordValue({
      metricName: 'Test.Webium.Value',
      type: 'histogram-log',
      min: 1,
      max: 100,
      buckets: 10,
    }, 10);
    chrome.histograms.recordValue({
      metricName: 'Test.Webium.LinearValue',
      type: 'histogram-linear',
      min: 1,
      max: 10,
      buckets: 11,
    }, 5);
    chrome.histograms.recordEnumerationValue('Test.Webium.Enum', 1, 10);
    chrome.histograms.recordSparseValue('Test.Webium.Sparse', 10);
  )"));

  // Fetch the histograms from the Webium renderer and merge them into the
  // browser's StatisticsRecorder.
  content::FetchHistogramsFromChildProcesses();
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();

  // The Navigation.DocumentLoader.DidCommitNavigation metric is emitted
  // unconditionally by the renderer upon navigation commit.
  // The configuration is empty, so this metric should be DROPPED.

  // 1. Verify prefixed metric does NOT exist.
  histogram_tester.ExpectTotalCount(kTestMetricNameRenamed, 0);

  // 2. Verify original metric does NOT exist (it was dropped, not emitted
  // as-is).
  histogram_tester.ExpectTotalCount(kTestMetricName, 0);

  // 3. Verify `chrome.histograms` metrics are exempt from name mapping and
  // kept.
  const struct {
    const char* name;
    int sample;
  } kExemptSamples[] = {
      {"Test.Webium.Boolean", 1},       {"Test.Webium.Percentage", 50},
      {"Test.Webium.SmallCount", 10},   {"Test.Webium.MediumCount", 100},
      {"Test.Webium.Count", 1000},      {"Test.Webium.Time", 100},
      {"Test.Webium.MediumTime", 1000}, {"Test.Webium.LongTime", 10000},
      {"Test.Webium.Value", 10},        {"Test.Webium.LinearValue", 5},
      {"Test.Webium.Enum", 1},          {"Test.Webium.Sparse", 10},
  };
  for (const auto& expected : kExemptSamples) {
    SCOPED_TRACE(expected.name);
    histogram_tester.ExpectUniqueSample(expected.name, expected.sample, 1);
  }
}

class InitialWebUISurfaceSyncBrowserTest : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUISurfaceSyncBrowserTest()
      : InitialWebUIBrowserTestBase(
            {{blink::features::kInitialWebUISurfaceSync, {}},
             {features::kBypassOutdatedSurfaceActivation, {}}}) {}
};

IN_PROC_BROWSER_TEST_F(InitialWebUISurfaceSyncBrowserTest,
                       FirstPaintGapIsZero) {
  base::HistogramTester histogram_tester;

  // We need to wait for the histogram.
  const std::string expected_metric =
      "InitialWebUI.NewWindow.AllSources.WithExistingWindow."
      "BrowserWindowToReloadButton.FirstPaintGap3";

  base::StatisticsRecorder::HistogramWaiter waiter(expected_metric);

  // Create a new window.
  BrowserWindowCreateParams params(browser()->GetProfile(),
                                   /*from_user_gesture=*/true);
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowAndRecordCreationSource(
          std::move(params), NewWindowCreationSource::kNewEmptyWindow);

  if (auto* manager = InitialWebUIWindowMetricsManager::From(new_browser)) {
    manager->SkipStartupForTesting();
  }

  AddBlankTabAndShow(new_browser);
  waiter.Wait();

  // Assert that the FirstPaintGap is 0.
  histogram_tester.ExpectUniqueSample(expected_metric, 0, 1);
}

// Verifies that a normal browser window entering fullscreen (hiding its
// toolbar) before first paint skips `InitialWebUI.*` latency and
// `SurfaceSync.*` metrics.
IN_PROC_BROWSER_TEST_F(InitialWebUISurfaceSyncBrowserTest,
                       FullscreenBeforeFirstPaintSkipsMetrics) {
  // Wait for the startup browser's surface-sync result to settle so it does
  // not land inside `histogram_tester`.
  ASSERT_TRUE(base::test::RunUntil([]() {
    auto* histogram = base::StatisticsRecorder::FindHistogram(
        "InitialWebUI.ReloadButton.SurfaceSync.Result");
    return histogram && histogram->SnapshotSamples()->TotalCount() >= 1;
  }));

#if BUILDFLAG(IS_MAC)
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar,
                                                  false);
#endif

  base::HistogramTester histogram_tester;

  BrowserWindowCreateParams params(browser()->GetProfile(),
                                   /*from_user_gesture=*/true);
  BrowserWindowInterface* fullscreen_browser =
      CreateBrowserWindowAndRecordCreationSource(
          std::move(params), NewWindowCreationSource::kNewEmptyWindow);
  auto* fullscreen_manager =
      InitialWebUIWindowMetricsManager::From(fullscreen_browser);
  ASSERT_TRUE(fullscreen_manager);
  fullscreen_manager->SkipStartupForTesting();

  ASSERT_TRUE(AddTabAtIndexToBrowser(fullscreen_browser, 0,
                                     GURL(url::kAboutBlankURL),
                                     ui::PAGE_TRANSITION_AUTO_TOPLEVEL));

  ui_test_utils::ToggleFullscreenModeAndWait(fullscreen_browser);
  EXPECT_TRUE(fullscreen_browser->GetWindow()->IsFullscreen());
  EXPECT_TRUE(fullscreen_manager->should_skip_latency_metrics());

  fullscreen_browser->GetWindow()->Show();
  content::WaitForCopyableViewInWebContents(
      fullscreen_browser->GetTabStripModel()->GetActiveWebContents());
  CloseBrowserSynchronously(fullscreen_browser);

  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix("InitialWebUI.NewWindow.")
          .empty());
  EXPECT_TRUE(
      histogram_tester
          .GetTotalCountsForPrefix("InitialWebUI.ReloadButton.SurfaceSync.")
          .empty());
}

// TODO(crbug.com/507317176): The following two tests now only work on Windows
// when dealing with the minimized window. Since we have manually tested the
// behavior on Linux and macOS, we will only enable them on Windows and maybe
// fix it later.

#if BUILDFLAG(IS_WIN)

// Tests that the duration metrics are not recorded for windows created as
// minimized.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       InitiallyMinimizedWindowSkipsMetrics) {
  base::HistogramTester histogram_tester;

  // Create a minimized browser window.
  BrowserWindowCreateParams params(browser()->GetProfile(),
                                   /*from_user_gesture=*/true);
  params.initial_show_state = ui::mojom::WindowShowState::kMinimized;
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowAndRecordCreationSource(
          std::move(params), NewWindowCreationSource::kNewEmptyWindow);

  if (auto* manager = InitialWebUIWindowMetricsManager::From(new_browser)) {
    manager->SkipStartupForTesting();
  }

  // Show the window which should be shown minimized, and verify it.
  new_browser->GetWindow()->Show();
  EXPECT_TRUE(new_browser->GetWindow()->IsMinimized());

  // Restore (open) the window.
  new_browser->GetWindow()->Restore();
  EXPECT_FALSE(new_browser->GetWindow()->IsMinimized());

  // Simulate presentation and paint events (which now happen after the window
  // is opened).
  if (auto* manager = InitialWebUIWindowMetricsManager::From(new_browser)) {
    base::TimeTicks t1 = base::TimeTicks::Now();
    manager->OnBrowserWindowFirstPresentation(t1);
    manager->GetMetricsDispatcher().OnFirstPaint(t1 + base::Milliseconds(50));
  }

  // Verify ShowRequestedToFirstPaint was not recorded.
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      0);
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      0);

  // Verify FirstPaintGap was not recorded.
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithExistingWindow."
      "BrowserWindowToReloadButton.FirstPaintGap3",
      0);
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow."
      "BrowserWindowToReloadButton.FirstPaintGap3",
      0);

  CloseBrowserSynchronously(new_browser);
}

// Tests that the duration metrics should be skipped for the windows that are
// restored as minimized.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       SessionRestoreMinimizedWindow) {
  Profile* profile = browser()->GetProfile();

  // Enable session restore and minimize the current window.
  SessionStartupPref pref(SessionStartupPref::LAST);
  SessionStartupPref::SetStartupPref(profile, pref);
  browser()->GetWindow()->Minimize();
  EXPECT_TRUE(browser()->GetWindow()->IsMinimized());

  // Keep the profile and process alive when we close the window.
  auto keep_alive = std::make_unique<ScopedKeepAlive>(
      KeepAliveOrigin::SESSION_RESTORE, KeepAliveRestartOption::DISABLED);
  auto profile_keep_alive = std::make_unique<ScopedProfileKeepAlive>(
      profile, ProfileKeepAliveOrigin::kBrowserWindow);

  // Close the browser and reset the static state of the metrics manager so the
  // next window restored is treated as startup, which allows us to test the
  // startup metric paths.
  CloseBrowserSynchronously(browser());
  InitialWebUIWindowMetricsManager::ResetForTesting();

  // Observe browser creation to verify that SessionRestore creates the window
  // in the minimized state (so `ShowBrowser()` calls `Show()` while minimized
  // and latches `should_skip_latency_metrics_`) before activating the sole
  // restored session window.
  class MinimizedCreationObserver : public BrowserCollectionObserver {
   public:
    MinimizedCreationObserver() {
      observation_.Observe(GlobalBrowserCollection::GetInstance());
    }
    void OnBrowserCreated(BrowserWindowInterface* created_browser) override {
      observation_.Reset();
      was_minimized_on_creation_ = created_browser->GetWindow() &&
                                   created_browser->GetWindow()->IsMinimized();
    }
    bool was_minimized_on_creation() const {
      return was_minimized_on_creation_;
    }

   private:
    bool was_minimized_on_creation_ = false;
    base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
        observation_{this};
  } creation_observer;

  // Create a new window, which should trigger session restore.
  base::HistogramTester histogram_tester;
  ui_test_utils::BrowserCreatedObserver browser_created_observer;

  chrome::NewEmptyWindow(profile);

  BrowserWindowInterface* restored_browser = browser_created_observer.Wait();
  ASSERT_TRUE(restored_browser);
  EXPECT_TRUE(creation_observer.was_minimized_on_creation());

  // SessionRestore activates the sole restored window after calling `Show()` on
  // the minimized window, so ensure it is open before simulating paint events.
  if (restored_browser->GetWindow()->IsMinimized()) {
    restored_browser->GetWindow()->Restore();
  }
  EXPECT_FALSE(restored_browser->GetWindow()->IsMinimized());

  // Simulate paint events (which now happen after the window is opened).
  if (auto* manager =
          InitialWebUIWindowMetricsManager::From(restored_browser)) {
    base::TimeTicks t1 = base::TimeTicks::Now();
    manager->OnBrowserWindowFirstPresentation(t1);
    manager->GetMetricsDispatcher().OnFirstPaint(t1 + base::Milliseconds(50));
  }

  // Verify no metrics were recorded, since it is treated as startup as we
  // reset for testing, we should check startup metrics.
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.Startup.SessionRestore.BrowserWindow."
      "ShowRequestedToFirstPaint",
      0);

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.Startup.SessionRestore.BrowserWindowToReloadButton."
      "FirstPaintGap",
      0);

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.Startup.SessionRestore.ReloadButton.FirstPaint", 0);

  keep_alive.reset();
  profile_keep_alive.reset();
}

#endif  // BUILDFLAG(IS_WIN)

class InitialWebUISameStartupPopupBrowserTest
    : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUISameStartupPopupBrowserTest() {
    set_exit_when_last_browser_closes(false);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InitialWebUIBrowserTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kNoStartupWindow);
    command_line->AppendSwitch(switches::kKeepAliveForTest);
  }
};

// Verify that startup metrics are not incorrectly hijacked by a popup window
// when both a popup and a normal window are created during startup.
// Popups do not have reload buttons and thus cannot report complete startup
// metrics, so they should be ignored by the InitialWebUIWindowMetricsManager.
IN_PROC_BROWSER_TEST_F(InitialWebUISameStartupPopupBrowserTest,
                       PopupPaintsFirstConsistentMetrics) {
  ASSERT_EQ(0u, GlobalBrowserCollection::GetInstance()->GetSize());

  Profile* profile = ProfileManager::GetLastUsedProfile();
  ASSERT_TRUE(profile);

  // Create popup browser.
  BrowserWindowCreateParams popup_params(BrowserWindowInterface::TYPE_POPUP,
                                         profile, /*from_user_gesture=*/true);
  BrowserWindowInterface* popup_browser =
      CreateBrowserWindowForTesting(std::move(popup_params));
  ASSERT_TRUE(popup_browser);

  // Create normal browser.
  BrowserWindowCreateParams normal_params(BrowserWindowInterface::TYPE_NORMAL,
                                          profile, /*from_user_gesture=*/true);
  BrowserWindowInterface* normal_browser =
      CreateBrowserWindowForTesting(std::move(normal_params));
  ASSERT_TRUE(normal_browser);

  auto* popup_manager = InitialWebUIWindowMetricsManager::From(popup_browser);
  auto* normal_manager = InitialWebUIWindowMetricsManager::From(normal_browser);

  // After the fix, the popup manager should NOT be instantiated.
  ASSERT_EQ(nullptr, popup_manager);
  ASSERT_NE(nullptr, normal_manager);

  base::HistogramTester histogram_tester;

  base::TimeTicks t0 = base::TimeTicks::Now();

  // Reset startup metrics utility state to enable logging even with
  // kNoStartupWindow.
  startup_metric_utils::GetBrowser().ResetSessionForTesting();

#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, startup metrics logging requires the time origin to be
  // initialized via RecordWebContentsStartTime(). Since this test uses
  // kNoStartupWindow, the normal browser launch flow is bypassed and we must
  // initialize it manually.
  startup_metric_utils::GetBrowser().RecordWebContentsStartTime(t0);
#endif

  // Reset static state of the manager.
  InitialWebUIWindowMetricsManager::ResetForTesting();

  // Simulate normal window events.
  normal_manager->OnBrowserWindowShowRequested(t0);
  normal_manager->OnBrowserWindowFirstPresentation(t0 +
                                                   base::Milliseconds(100));
  normal_manager->GetMetricsDispatcher().OnFirstPaint(t0 +
                                                      base::Milliseconds(150));

  // Verify histograms.
  // We expect all startup metrics to be recorded from the normal window.
  histogram_tester.ExpectTotalCount(
      "InitialWebUI.Startup.BrowserWindow.FirstPaint", 1);

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.Startup.ReloadButton.FirstPaint", 1);

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.Startup.BrowserWindowToReloadButton.FirstPaintGap", 1);

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.Startup.BrowserWindow.ShowRequestedToFirstPaint", 1);
}

namespace {

// Returns the WebUI toolbar WebContents of `browser` once it has loaded.
content::WebContents* GetLoadedToolbarWebContents(
    BrowserWindowInterface* browser) {
  auto* toolbar_button_provider = ToolbarButtonProvider::From(browser);
  if (!toolbar_button_provider ||
      !toolbar_button_provider->GetWebUIToolbarViewForTesting()) {
    return nullptr;
  }
  content::WebContents* web_contents =
      toolbar_button_provider->GetWebUIToolbarViewForTesting()->web_contents();
  if (web_contents) {
    EXPECT_TRUE(content::WaitForLoadStop(web_contents));
  }
  return web_contents;
}

}  // namespace

class InitialWebUISharedRendererBrowserTest
    : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUISharedRendererBrowserTest()
      : InitialWebUIBrowserTestBase(
            {{features::kTopChromeWebUISharedRenderer, {}}}) {}
};

// Verifies that the WebUI toolbar of each window is created in
// TopChromeWebUIProfile, with the profile of the window as its user profile.
IN_PROC_BROWSER_TEST_F(InitialWebUISharedRendererBrowserTest,
                       ToolbarIsInTopChromeWebUIProfile) {
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);

  content::WebContents* toolbar = GetLoadedToolbarWebContents(browser());
  ASSERT_TRUE(toolbar);
  EXPECT_EQ(top_chrome_webui_profile, toolbar->GetBrowserContext());
  EXPECT_EQ(browser()->GetProfile(), webui::GetUserProfile(toolbar));
  ASSERT_TRUE(toolbar->GetWebUI());
  EXPECT_TRUE(toolbar->GetWebUI()->GetController()->GetAs<WebUIToolbarUI>());

  // The toolbar of an incognito window is in the same TopChromeWebUIProfile.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  content::WebContents* incognito_toolbar =
      GetLoadedToolbarWebContents(incognito_browser);
  ASSERT_TRUE(incognito_toolbar);
  EXPECT_EQ(top_chrome_webui_profile, incognito_toolbar->GetBrowserContext());
  EXPECT_EQ(incognito_browser->GetProfile(),
            webui::GetUserProfile(incognito_toolbar));
  // The toolbars share a renderer process.
  EXPECT_EQ(toolbar->GetPrimaryMainFrame()->GetProcess(),
            incognito_toolbar->GetPrimaryMainFrame()->GetProcess());
}

// Verifies that the renderer preferences of the WebUI toolbar follow the prefs
// of its user profile.
IN_PROC_BROWSER_TEST_F(InitialWebUISharedRendererBrowserTest,
                       ToolbarRendererPreferencesFollowUserProfilePrefs) {
  content::WebContents* toolbar = GetLoadedToolbarWebContents(browser());
  ASSERT_TRUE(toolbar);
  ASSERT_FALSE(toolbar->GetMutableRendererPrefs()->enable_do_not_track);

  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kEnableDoNotTrack,
                                                  true);
  EXPECT_TRUE(toolbar->GetMutableRendererPrefs()->enable_do_not_track);
}

// Profile creation and destruction without a full ChromeOS user session is not
// supported on ChromeOS (Ash).
#if !BUILDFLAG(IS_CHROMEOS)
class InitialWebUIProfileServiceShutdownBrowserTest
    : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUIProfileServiceShutdownBrowserTest()
      : InitialWebUIBrowserTestBase(
            {{features::kWebUIReloadButton,
              {{"WebUIReloadButtonPrewarmWebUI", "true"},
               {"WebUIReloadButtonProfilePrewarming", "true"}}}}) {}
};

// Verifies that destroying a profile without taking the prewarmed toolbar
// WebContents shuts down cleanly without crashing.
//
// When profile prewarming is enabled, `InitialWebUIProfileService` pre-creates
// and holds a `WebContents`. If no browser window is created to consume it via
// `TakeToolbarContents()`, the `WebContents` remains owned by the service until
// profile destruction. It must be reset in
// `InitialWebUIProfileService::Shutdown()` before the `BrowserContext` is
// marked dead, preventing `DependencyManager::AssertContextWasntDestroyed`
// assertions from observers during `WebContents` teardown.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfileServiceShutdownBrowserTest,
                       DestroyProfileWithoutTakingToolbarContents) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath new_path =
      profile_manager->user_data_dir().Append(FILE_PATH_LITERAL("Secondary"));
  Profile& secondary_profile =
      profiles::testing::CreateProfileSync(profile_manager, new_path);

  auto* service =
      InitialWebUIProfileServiceFactory::GetForProfile(&secondary_profile);
  ASSERT_TRUE(service);
  EXPECT_TRUE(service->has_toolbar_contents_for_testing());

  ProfileDestructionWaiter waiter(&secondary_profile);
  profile_manager->ClearFirstBrowserWindowKeepAlive(&secondary_profile);
  waiter.Wait();
}

class InitialWebUIProfilePrewarmOmniboxBrowserTest
    : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUIProfilePrewarmOmniboxBrowserTest()
      : InitialWebUIBrowserTestBase(
            {{features::kWebUILocationBar, {}},
             {features::kWebUIReloadButton,
              {{"WebUIReloadButtonPrewarmWebUI", "true"},
               {"WebUIReloadButtonProfilePrewarming", "true"},
               {"WebUIReloadButtonPrewarmWebUIPreNavigate", "true"}}}}) {}
};

// Verifies that when a profile-prewarmed WebUI toolbar has finished navigation
// before the first browser window is created, the WebUIToolbarUI is properly
// initialized with a valid OmniboxController after WebUILocationBar::Init()
// runs, rather than race-initializing prematurely in the WebUIToolbarWebView
// constructor with a null controller (b/563226016).
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmOmniboxBrowserTest,
                       PrewarmedToolbarInitializesOmniboxController) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath new_path =
      profile_manager->user_data_dir().Append(FILE_PATH_LITERAL("Secondary"));
  Profile& secondary_profile =
      profiles::testing::CreateProfileSync(profile_manager, new_path);

  auto* service =
      InitialWebUIProfileServiceFactory::GetForProfile(&secondary_profile);
  ASSERT_TRUE(service);
  ASSERT_TRUE(service->has_toolbar_contents_for_testing());

  content::WebContents* prewarmed_contents =
      service->toolbar_web_contents_for_testing();
  ASSERT_TRUE(prewarmed_contents);

  // Wait for the background prewarm navigation to commit.
  content::TestNavigationObserver observer(prewarmed_contents);
  observer.Wait();
  ASSERT_TRUE(observer.last_navigation_succeeded());

  // Create the first browser window for this profile, which will consume the
  // prewarmed toolbar contents.
  BrowserWindowInterface* new_browser = CreateBrowser(&secondary_profile);
  ASSERT_TRUE(new_browser);

  auto* toolbar_button_provider = ToolbarButtonProvider::From(new_browser);
  ASSERT_TRUE(toolbar_button_provider);
  auto* webview = toolbar_button_provider->GetWebUIToolbarViewForTesting();
  ASSERT_TRUE(webview);
  content::WebContents* web_contents = webview->web_contents();
  ASSERT_TRUE(web_contents);
  content::WebUI* web_ui = web_contents->GetWebUI();
  ASSERT_TRUE(web_ui);
  auto* webui = web_ui->GetController()->GetAs<WebUIToolbarUI>();
  ASSERT_TRUE(webui);

  // Verify that the OmniboxController was properly wired up and is non-null.
  EXPECT_NE(nullptr, webui->omnibox_controller_for_testing());
  EXPECT_TRUE(webui->is_initialized());
  EXPECT_EQ(webview->GetOmniboxController(),
            webui->omnibox_controller_for_testing());
}

class InitialWebUISharedRendererProfilePrewarmingBrowserTest
    : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUISharedRendererProfilePrewarmingBrowserTest()
      : InitialWebUIBrowserTestBase(
            {{features::kTopChromeWebUISharedRenderer, {}},
             {features::kWebUIReloadButton,
              {{"WebUIReloadButtonPrewarmWebUI", "true"},
               {"WebUIReloadButtonProfilePrewarming", "true"}}}}) {}
};

// Verifies that a new profile doesn't prewarm a toolbar WebContents with
// TopChromeWebUISharedRenderer, and that the toolbar of its first window is
// created in TopChromeWebUIProfile instead, in the same renderer process as
// the toolbar of the other profile.
IN_PROC_BROWSER_TEST_F(InitialWebUISharedRendererProfilePrewarmingBrowserTest,
                       ProfilePrewarmingIsSkipped) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath new_path =
      profile_manager->user_data_dir().Append(FILE_PATH_LITERAL("Secondary"));
  Profile& secondary_profile =
      profiles::testing::CreateProfileSync(profile_manager, new_path);

  EXPECT_FALSE(
      InitialWebUIProfileServiceFactory::GetForProfile(&secondary_profile));

  BrowserWindowInterface* new_browser = CreateBrowser(&secondary_profile);
  content::WebContents* toolbar = GetLoadedToolbarWebContents(new_browser);
  ASSERT_TRUE(toolbar);
  EXPECT_EQ(webui::GetTopChromeWebUIProfile(), toolbar->GetBrowserContext());
  EXPECT_EQ(&secondary_profile, webui::GetUserProfile(toolbar));

  content::WebContents* first_toolbar = GetLoadedToolbarWebContents(browser());
  ASSERT_TRUE(first_toolbar);
  EXPECT_EQ(first_toolbar->GetPrimaryMainFrame()->GetProcess(),
            toolbar->GetPrimaryMainFrame()->GetProcess());
}

// Shared base fixture for zero-window `TopChromeWebUIProfile` keep-alive
// browser tests, providing helpers to close the last window and reopen in a
// fresh profile directory.
class InitialWebUISharedRendererKeepAliveTestBase
    : public InitialWebUIBrowserTestBase {
 protected:
  // Forwards feature overrides to `InitialWebUIBrowserTestBase`.
  explicit InitialWebUISharedRendererKeepAliveTestBase(
      std::vector<base::test::FeatureRefAndParams> additional_features = {},
      std::vector<base::test::FeatureRef> disabled_features = {})
      : InitialWebUIBrowserTestBase(std::move(additional_features),
                                    std::move(disabled_features)) {}

  // Result of `ReopenBrowserInFreshProfile()`.
  struct ReopenedWindow {
    // Newly created browser window.
    raw_ptr<BrowserWindowInterface> browser = nullptr;
    // Fresh user profile backing `browser`.
    raw_ptr<Profile> profile = nullptr;
    // Loaded WebUI toolbar WebContents hosted by `browser`.
    raw_ptr<content::WebContents> toolbar = nullptr;
  };

  // Closes `window` and waits for its user `Profile` to be destroyed.
  void CloseWindowAndWaitForProfileDestruction(BrowserWindowInterface* window) {
    Profile* profile = window->GetProfile();
    const base::FilePath profile_path = profile->GetPath();
    ProfileDestructionWaiter profile_waiter(profile);
    CloseBrowserSynchronously(window);
    profile_waiter.Wait();
    EXPECT_TRUE(profile_waiter.destroyed());
    EXPECT_FALSE(
        g_browser_process->profile_manager()->GetProfileByPath(profile_path));
  }

  // Opens a new browser window in a fresh profile directory (simulating a
  // zero-window reopen while avoiding races with background SQLite/pref
  // teardown, such as `ShortcutsDatabase`, when immediately reopening a
  // just-destroyed profile path on Windows).
  ReopenedWindow ReopenBrowserInFreshProfile() {
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    Profile& reopened_profile = profiles::testing::CreateProfileSync(
        profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
    BrowserWindowInterface* reopened_browser = CreateBrowser(&reopened_profile);
    content::WebContents* reopened_toolbar =
        GetLoadedToolbarWebContents(reopened_browser);
    return {reopened_browser, &reopened_profile, reopened_toolbar};
  }
};

// Test fixture with `kTopChromeWebUISharedRenderer` and
// `kDestroyProfileOnBrowserClose` enabled, parameterized on whether
// `kTopChromeWebUIKeepProcessAlive` is enabled.
class InitialWebUISharedRendererZeroWindowBrowserTest
    : public InitialWebUISharedRendererKeepAliveTestBase,
      public testing::WithParamInterface<bool> {
 public:
  // Configures `kTopChromeWebUISharedRenderer` and
  // `kDestroyProfileOnBrowserClose`, toggling `kTopChromeWebUIKeepProcessAlive`
  // according to the test parameter.
  InitialWebUISharedRendererZeroWindowBrowserTest()
      : InitialWebUISharedRendererKeepAliveTestBase(
            GetEnabledFeatures(GetParam()),
            GetDisabledFeatures(GetParam())) {}

  // Returns whether `kTopChromeWebUIKeepProcessAlive` is enabled for this run.
  bool IsKeepProcessAliveEnabled() const { return GetParam(); }

 private:
  // Builds the enabled feature list for the given `keep_process_alive` param.
  static std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures(
      bool keep_process_alive) {
    std::vector<base::test::FeatureRefAndParams> enabled = {
        {features::kTopChromeWebUISharedRenderer, {}},
        {features::kDestroyProfileOnBrowserClose, {}},
    };
    if (keep_process_alive) {
      enabled.push_back({features::kTopChromeWebUIKeepProcessAlive, {}});
    }
    return enabled;
  }

  // Builds the disabled feature list for the given `keep_process_alive` param.
  static std::vector<base::test::FeatureRef> GetDisabledFeatures(
      bool keep_process_alive) {
    if (keep_process_alive) {
      return {};
    }
    return {features::kTopChromeWebUIKeepProcessAlive};
  }
};

// Verifies Top Chrome WebUI renderer lifetime across zero-window states
// (closing the last window while keeping the browser process alive, such as the
// macOS Dock or Windows/Linux background mode and system-tray/Glic
// keep-alive). Without `kTopChromeWebUIKeepProcessAlive`, the renderer exits
// and reopening spawns a new process; with it enabled, the renderer stays warm
// and is reused when a new window opens.
IN_PROC_BROWSER_TEST_P(InitialWebUISharedRendererZeroWindowBrowserTest,
                       RendererLifetimeAcrossZeroBrowserWindows) {
  ScopedKeepAlive keep_alive(KeepAliveOrigin::APP_CONTROLLER,
                             KeepAliveRestartOption::DISABLED);

  content::WebContents* first_toolbar = GetLoadedToolbarWebContents(browser());
  ASSERT_TRUE(first_toolbar);
  content::RenderProcessHost* rph =
      first_toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(rph);
  const content::ChildProcessId rph_id = rph->GetID();
  const base::ProcessId rph_pid = rph->GetProcess().Pid();
  ASSERT_NE(base::kNullProcessId, rph_pid);
  EXPECT_EQ(IsKeepProcessAliveEnabled() ? 1 : 0,
            rph->GetPendingReuseRefCountForTesting());

  std::optional<content::RenderProcessHostWatcher> rph_watcher;
  if (!IsKeepProcessAliveEnabled()) {
    rph_watcher.emplace(
        rph, content::RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  }

  CloseWindowAndWaitForProfileDestruction(browser());

  if (IsKeepProcessAliveEnabled()) {
    ASSERT_EQ(rph, content::RenderProcessHost::FromID(rph_id));
    EXPECT_TRUE(rph->IsInitializedAndNotDead());
    EXPECT_EQ(1, rph->GetPendingReuseRefCountForTesting());
  } else {
    rph_watcher->Wait();
    EXPECT_FALSE(content::RenderProcessHost::FromID(rph_id));
  }

  base::HistogramTester histogram_tester;
  ReopenedWindow reopened = ReopenBrowserInFreshProfile();
  ASSERT_TRUE(reopened.toolbar);

  EXPECT_EQ(webui::GetTopChromeWebUIProfile(),
            reopened.toolbar->GetBrowserContext());
  EXPECT_EQ(reopened.profile.get(), webui::GetUserProfile(reopened.toolbar));
  ASSERT_TRUE(reopened.toolbar->GetWebUI());
  EXPECT_TRUE(
      reopened.toolbar->GetWebUI()->GetController()->GetAs<WebUIToolbarUI>());

  // Wait for the reopened toolbar to finish its first non-empty paint so we
  // verify it actually renders in the expected process.
  WebUIToolbarWebView* reopened_toolbar_view =
      ToolbarButtonProvider::From(reopened.browser)
          ->GetWebUIToolbarViewForTesting();
  ASSERT_TRUE(reopened_toolbar_view);
  if (!reopened.toolbar->CompletedFirstVisuallyNonEmptyPaint()) {
    base::RunLoop first_paint_loop;
    reopened_toolbar_view->SetDidFirstNonEmptyPaintCallbackForTesting(
        first_paint_loop.QuitClosure());
    first_paint_loop.Run();
  }
  EXPECT_TRUE(reopened.toolbar->CompletedFirstVisuallyNonEmptyPaint());

  content::RenderProcessHost* reopened_rph =
      reopened.toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(reopened_rph);
  if (IsKeepProcessAliveEnabled()) {
    EXPECT_EQ(rph, reopened_rph);
    EXPECT_EQ(rph_pid, reopened_rph->GetProcess().Pid());
    EXPECT_EQ(content::SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
              reopened.toolbar->GetPrimaryMainFrame()
                  ->GetSiteInstance()
                  ->GetLastProcessAssignmentOutcome());
    EXPECT_EQ(1, reopened_rph->GetPendingReuseRefCountForTesting());
    EXPECT_GE(
        histogram_tester.GetBucketCount(
            "BrowserRenderProcessHost.ExistingRendererIsInitializedAndNotDead",
            true),
        1);
    histogram_tester.ExpectBucketCount(
        "BrowserRenderProcessHost.ExistingRendererIsInitializedAndNotDead",
        false, 0);
  } else {
    EXPECT_NE(rph_id, reopened_rph->GetID());
    EXPECT_EQ(content::SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
              reopened.toolbar->GetPrimaryMainFrame()
                  ->GetSiteInstance()
                  ->GetLastProcessAssignmentOutcome());
    EXPECT_EQ(0, reopened_rph->GetPendingReuseRefCountForTesting());
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         InitialWebUISharedRendererZeroWindowBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "KeepProcessAliveEnabled"
                                             : "KeepProcessAliveDisabled";
                         });

// Test fixture with `kTopChromeWebUISharedRenderer`,
// `kTopChromeWebUIKeepProcessAlive`, and `kDestroyProfileOnBrowserClose`
// enabled.
class InitialWebUISharedRendererKeepProcessAliveBrowserTest
    : public InitialWebUISharedRendererKeepAliveTestBase {
 public:
  // Enables `kTopChromeWebUISharedRenderer`, `kTopChromeWebUIKeepProcessAlive`,
  // and `kDestroyProfileOnBrowserClose`.
  InitialWebUISharedRendererKeepProcessAliveBrowserTest()
      : InitialWebUISharedRendererKeepAliveTestBase(
            {{features::kTopChromeWebUISharedRenderer, {}},
             {features::kTopChromeWebUIKeepProcessAlive, {}},
             {features::kDestroyProfileOnBrowserClose, {}}}) {}
};

// Verifies that if the kept-alive Top Chrome WebUI renderer crashes while zero
// browser windows are open, its pending-reuse refcount is released so the dead
// `RenderProcessHost` is cleaned up, and reopening a window spawns a fresh
// renderer and keeps it alive.
IN_PROC_BROWSER_TEST_F(InitialWebUISharedRendererKeepProcessAliveBrowserTest,
                       RecoversCleanlyIfKeptAliveRendererExitsAtZeroWindows) {
  ScopedKeepAlive keep_alive(KeepAliveOrigin::APP_CONTROLLER,
                             KeepAliveRestartOption::DISABLED);

  content::WebContents* first_toolbar = GetLoadedToolbarWebContents(browser());
  ASSERT_TRUE(first_toolbar);
  content::RenderProcessHost* rph =
      first_toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(rph);
  const content::ChildProcessId rph_id = rph->GetID();

  CloseWindowAndWaitForProfileDestruction(browser());
  ASSERT_EQ(rph, content::RenderProcessHost::FromID(rph_id));

  content::ScopedAllowRendererCrashes allow_renderer_crashes(rph);
  content::RenderProcessHostWatcher destruction_watcher(
      rph, content::RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  EXPECT_TRUE(rph->Shutdown(content::RESULT_CODE_KILLED));
  destruction_watcher.Wait();
  EXPECT_FALSE(content::RenderProcessHost::FromID(rph_id));

  ReopenedWindow reopened = ReopenBrowserInFreshProfile();
  ASSERT_TRUE(reopened.toolbar);

  content::RenderProcessHost* new_rph =
      reopened.toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(new_rph);
  EXPECT_NE(rph_id, new_rph->GetID());
  EXPECT_TRUE(new_rph->IsInitializedAndNotDead());
  EXPECT_EQ(1, new_rph->GetPendingReuseRefCountForTesting());
}

// Verifies that when the toolbar renderer crashes while a browser window is
// still open, the dead process is unpinned, `WebUIToolbarWebView` reloads into
// a fresh renderer process, and `TopChromeWebUIController` re-pins the
// recovered process so it survives a subsequent zero-window transition.
IN_PROC_BROWSER_TEST_F(InitialWebUISharedRendererKeepProcessAliveBrowserTest,
                       RePinsAfterLiveWindowCrashAndRecovery) {
  ScopedKeepAlive keep_alive(KeepAliveOrigin::APP_CONTROLLER,
                             KeepAliveRestartOption::DISABLED);

  content::WebContents* toolbar = GetLoadedToolbarWebContents(browser());
  ASSERT_TRUE(toolbar);
  content::RenderProcessHost* old_rph =
      toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(old_rph);
  const base::ProcessId old_rph_pid = old_rph->GetProcess().Pid();
  ASSERT_NE(base::kNullProcessId, old_rph_pid);
  EXPECT_EQ(1, old_rph->GetPendingReuseRefCountForTesting());

  content::ScopedAllowRendererCrashes allow_renderer_crashes(old_rph);
  content::RenderProcessHostWatcher exit_watcher(
      old_rph, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  content::TestNavigationObserver reload_observer(toolbar);

  EXPECT_TRUE(old_rph->Shutdown(content::RESULT_CODE_KILLED));
  exit_watcher.Wait();
  reload_observer.Wait();

  EXPECT_TRUE(reload_observer.last_navigation_succeeded());
  EXPECT_FALSE(toolbar->IsCrashed());

  content::RenderProcessHost* recovered_rph =
      toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(recovered_rph);
  const content::ChildProcessId recovered_rph_id = recovered_rph->GetID();
  const base::ProcessId recovered_rph_pid = recovered_rph->GetProcess().Pid();
  ASSERT_NE(base::kNullProcessId, recovered_rph_pid);
  EXPECT_NE(old_rph_pid, recovered_rph_pid);
  EXPECT_TRUE(recovered_rph->IsInitializedAndNotDead());
  EXPECT_EQ(1, recovered_rph->GetPendingReuseRefCountForTesting());

  CloseWindowAndWaitForProfileDestruction(browser());

  ASSERT_EQ(recovered_rph,
            content::RenderProcessHost::FromID(recovered_rph_id));
  EXPECT_TRUE(recovered_rph->IsInitializedAndNotDead());
  EXPECT_EQ(recovered_rph_pid, recovered_rph->GetProcess().Pid());
  EXPECT_EQ(1, recovered_rph->GetPendingReuseRefCountForTesting());

  // Reopening a window reuses the recovered, re-pinned renderer process.
  ReopenedWindow reopened = ReopenBrowserInFreshProfile();
  ASSERT_TRUE(reopened.toolbar);
  content::RenderProcessHost* reopened_rph =
      reopened.toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(reopened_rph);
  EXPECT_EQ(recovered_rph, reopened_rph);
  EXPECT_EQ(recovered_rph_pid, reopened_rph->GetProcess().Pid());
  EXPECT_EQ(content::SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            reopened.toolbar->GetPrimaryMainFrame()
                ->GetSiteInstance()
                ->GetLastProcessAssignmentOutcome());
  EXPECT_EQ(1, reopened_rph->GetPendingReuseRefCountForTesting());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Verifies that `kTopChromeWebUIKeepProcessAlive` only pins shared Top Chrome
// WebUI processes (`IsForTopChromeWebUI()`) and does not pin a
// `ProcessModel::kDedicatedProcess` WebUI loaded in `TopChromeWebUIProfile`
// (such as `chrome://default-browser-modal/`), even when the keep-alive slot is
// empty and `TopChromeWebUIController::WebUIPrimaryPageChanged()` runs.
IN_PROC_BROWSER_TEST_F(InitialWebUISharedRendererKeepProcessAliveBrowserTest,
                       DoesNotKeepDedicatedProcessWebUIAlive) {
  content::WebContents* toolbar = GetLoadedToolbarWebContents(browser());
  ASSERT_TRUE(toolbar);
  content::RenderProcessHost* toolbar_rph =
      toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(toolbar_rph);
  EXPECT_TRUE(toolbar_rph->IsForTopChromeWebUI());
  EXPECT_EQ(1, toolbar_rph->GetPendingReuseRefCountForTesting());

  // Empty the keep-alive slot before loading `chrome://default-browser-modal/`
  // so rejecting the modal's dedicated process via
  // `TopChromeWebUIController::WebUIPrimaryPageChanged()` does not rely on an
  // already occupied slot.
  webui::ReleaseTopChromeWebUIProcessKeepAliveForTesting(toolbar_rph);
  ASSERT_EQ(0, toolbar_rph->GetPendingReuseRefCountForTesting());

  Profile* top_chrome_profile = webui::GetTopChromeWebUIProfile();
  const GURL modal_url(chrome::kChromeUIDefaultBrowserModalURL);
  std::unique_ptr<content::WebContents> modal_contents =
      content::WebContents::Create(content::WebContents::CreateParams(
          top_chrome_profile,
          content::SiteInstance::CreateForURL(top_chrome_profile, modal_url)));
  webui::SetUserProfile(modal_contents.get(), browser()->GetProfile());
  ASSERT_TRUE(content::NavigateToURL(modal_contents.get(), modal_url));

  content::RenderProcessHost* modal_rph =
      modal_contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(modal_rph);
  EXPECT_NE(toolbar_rph, modal_rph);
  EXPECT_FALSE(modal_rph->IsForTopChromeWebUI());
  EXPECT_EQ(0, modal_rph->GetPendingReuseRefCountForTesting());

  content::RenderProcessHostWatcher modal_rph_watcher(
      modal_rph, content::RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  modal_contents.reset();
  modal_rph_watcher.Wait();

  EXPECT_TRUE(toolbar_rph->IsInitializedAndNotDead());
  EXPECT_EQ(0, toolbar_rph->GetPendingReuseRefCountForTesting());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

// Verifies that under the shared `chrome://top-chrome/` process lock, the
// WebUI toolbar and omnibox popup share the pinned `TopChromeWebUIProfile`
// renderer process, that non-toolbar Top Chrome WebUIs (such as
// `chrome://omnibox-popup.top-chrome/`) also pin it via
// `TopChromeWebUIController`, and that the same process stays warm across zero
// windows and is reused by both on reopen.
IN_PROC_BROWSER_TEST_F(
    InitialWebUISharedRendererKeepProcessAliveBrowserTest,
    SharedLockBetweenToolbarAndOmniboxPopupAcrossZeroWindows) {
  ScopedKeepAlive keep_alive(KeepAliveOrigin::APP_CONTROLLER,
                             KeepAliveRestartOption::DISABLED);

  Profile* initial_profile = browser()->GetProfile();
  content::WebContents* first_toolbar = GetLoadedToolbarWebContents(browser());
  ASSERT_TRUE(first_toolbar);
  content::RenderProcessHost* rph =
      first_toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(rph);
  const content::ChildProcessId rph_id = rph->GetID();
  const base::ProcessId rph_pid = rph->GetProcess().Pid();
  ASSERT_NE(base::kNullProcessId, rph_pid);
  EXPECT_TRUE(rph->IsForTopChromeWebUI());
  EXPECT_EQ(1, rph->GetPendingReuseRefCountForTesting());

  auto create_and_load_omnibox_popup = [](BrowserWindowInterface* window,
                                          Profile* user_profile) {
    Profile* top_chrome_profile = webui::GetTopChromeWebUIProfile();
    const GURL omnibox_url(chrome::kChromeUIOmniboxPopupURL);
    std::unique_ptr<content::WebContents> contents =
        content::WebContents::Create(content::WebContents::CreateParams(
            top_chrome_profile, content::SiteInstance::CreateForURL(
                                    top_chrome_profile, omnibox_url)));
    webui::SetUserProfile(contents.get(), user_profile);
    webui::SetBrowserWindowInterface(contents.get(), window);
    OmniboxPopupWebContentsHelper::CreateForWebContents(contents.get());
    OmniboxPopupWebContentsHelper::FromWebContents(contents.get())
        ->set_omnibox_controller(BrowserWindow::FromBrowser(window)
                                     ->GetLocationBar()
                                     ->GetOmniboxController());
    EXPECT_TRUE(content::NavigateToURL(contents.get(), omnibox_url));
    return contents;
  };

  // Clear the toolbar's pin, then load `chrome://omnibox-popup.top-chrome/` in
  // `TopChromeWebUIProfile` and verify it shares and re-pins the same process
  // via `TopChromeWebUIController::WebUIPrimaryPageChanged()`.
  webui::ReleaseTopChromeWebUIProcessKeepAliveForTesting(rph);
  ASSERT_EQ(0, rph->GetPendingReuseRefCountForTesting());
  std::unique_ptr<content::WebContents> omnibox_contents =
      create_and_load_omnibox_popup(browser(), initial_profile);
  EXPECT_EQ(rph, omnibox_contents->GetPrimaryMainFrame()->GetProcess());
  EXPECT_EQ(1, rph->GetPendingReuseRefCountForTesting());
  omnibox_contents.reset();

  CloseWindowAndWaitForProfileDestruction(browser());

  ASSERT_EQ(rph, content::RenderProcessHost::FromID(rph_id));
  EXPECT_TRUE(rph->IsInitializedAndNotDead());
  EXPECT_EQ(1, rph->GetPendingReuseRefCountForTesting());

  ReopenedWindow reopened = ReopenBrowserInFreshProfile();
  ASSERT_TRUE(reopened.toolbar);

  content::RenderProcessHost* reopened_rph =
      reopened.toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(reopened_rph);
  EXPECT_EQ(rph, reopened_rph);
  EXPECT_EQ(rph_pid, reopened_rph->GetProcess().Pid());
  EXPECT_EQ(content::SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            reopened.toolbar->GetPrimaryMainFrame()
                ->GetSiteInstance()
                ->GetLastProcessAssignmentOutcome());
  EXPECT_EQ(1, reopened_rph->GetPendingReuseRefCountForTesting());

  // Reopening `chrome://omnibox-popup.top-chrome/` in the new profile also
  // reuses the same kept-alive process.
  std::unique_ptr<content::WebContents> reopened_omnibox_contents =
      create_and_load_omnibox_popup(reopened.browser, reopened.profile);
  EXPECT_EQ(rph,
            reopened_omnibox_contents->GetPrimaryMainFrame()->GetProcess());
  reopened_omnibox_contents.reset();
}

// Verifies that `browser_shutdown::NotifyAppTerminating()` invokes the
// `AddAppTerminatingCallback()` subscription registered by
// `TopChromeWebUIProfile`, releasing the active keep-alive pin and blocking
// subsequent re-pinning.
IN_PROC_BROWSER_TEST_F(InitialWebUISharedRendererKeepProcessAliveBrowserTest,
                       AppTerminatingReleasesKeepAliveAndBlocksRepinning) {
  content::WebContents* toolbar = GetLoadedToolbarWebContents(browser());
  ASSERT_TRUE(toolbar);
  content::RenderProcessHost* rph =
      toolbar->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(rph);
  ASSERT_EQ(1, rph->GetPendingReuseRefCountForTesting());

  browser_shutdown::NotifyAppTerminating();
  EXPECT_EQ(0, rph->GetPendingReuseRefCountForTesting());

  // Subsequent pin attempts after termination starts must be ignored.
  webui::MaybeKeepTopChromeWebUIProcessAlive(rph);
  EXPECT_EQ(0, rph->GetPendingReuseRefCountForTesting());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

namespace {

constexpr char kTakeResultHistogram[] =
    "InitialWebUI.Toolbar.ProfilePrewarmTakeResult2";
using TakeResult = WebUIContentsPrerenderer::TakeResult;

// Returns `additional_features` plus profile prewarming and prerendering, where
// the refill builds the next toolbar as soon as the taken one paints. The
// paint deadline is short, so that refills after windows that built their own
// toolbar, such as the startup window, do not keep tests idle. With
// `at_startup`, a spare is also built before the startup window opens.
std::vector<base::test::FeatureRefAndParams> GetRefillFeatures(
    std::vector<base::test::FeatureRefAndParams> additional_features,
    bool unbound = false,
    bool at_startup = false,
    bool single_profile = false) {
  additional_features.emplace_back(
      features::kWebUIReloadButton,
      base::FieldTrialParams{
          {"WebUIReloadButtonPrewarmWebUI", "true"},
          {"WebUIReloadButtonPrewarmWebUIPreNavigate", "true"},
          {"WebUIReloadButtonProfilePrewarming", "true"}});
  base::FieldTrialParams prerendering_params{
      {"TopChromeWebUIPrerenderingDelay", "0s"},
      {"TopChromeWebUIPrerenderingPaintDeadline", "100ms"},
      {"TopChromeWebUIPrerenderingAtStartup", at_startup ? "true" : "false"}};
  if (unbound) {
    prerendering_params["TopChromeWebUIPrerenderingUnbound"] = "true";
  }
  if (single_profile) {
    prerendering_params["TopChromeWebUIPrerenderingSingleProfile"] = "true";
  }
  additional_features.emplace_back(features::kTopChromeWebUIPrerendering,
                                   std::move(prerendering_params));
  return additional_features;
}

}  // namespace

// Turns on profile prewarming and prerendering.
class InitialWebUIProfilePrewarmRefillBrowserTest
    : public InitialWebUIBrowserTestBase {
 public:
  InitialWebUIProfilePrewarmRefillBrowserTest()
      : InitialWebUIProfilePrewarmRefillBrowserTest(
            /*additional_features=*/{},
            /*disabled_features=*/{features::kTopChromeWebUISharedRenderer}) {}

 protected:
  explicit InitialWebUIProfilePrewarmRefillBrowserTest(
      std::vector<base::test::FeatureRefAndParams> additional_features,
      std::vector<base::test::FeatureRef> disabled_features,
      bool unbound = false,
      bool at_startup = false,
      bool single_profile = false)
      : InitialWebUIBrowserTestBase(
            GetRefillFeatures(std::move(additional_features),
                              unbound,
                              at_startup,
                              single_profile),
            std::move(disabled_features)) {}

  InitialWebUIProfileService* GetService() {
    return InitialWebUIProfileServiceFactory::GetForProfile(
        browser()->GetProfile());
  }

  // Waits until `service` holds a prewarmed toolbar and returns it. Returns
  // null if none arrives before the wait times out.
  content::WebContents* WaitForPrewarmedToolbar(
      InitialWebUIProfileService* service) {
    if (!base::test::RunUntil(
            [&]() { return service->has_toolbar_contents_for_testing(); })) {
      return nullptr;
    }
    return service->toolbar_web_contents_for_testing();
  }

  content::WebContents* GetToolbarContents(BrowserWindowInterface* browser) {
    WebUIToolbarWebView* webview =
        ToolbarButtonProvider::From(browser)->GetWebUIToolbarViewForTesting();
    return webview ? webview->web_contents() : nullptr;
  }
};

// Verifies that every new window of a profile adopts a prewarmed toolbar, not
// only the first one: after a window takes the prewarmed toolbar, the profile
// service builds the next one.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       EveryNewWindowAdoptsPrewarmedToolbar) {
  Profile* profile = browser()->GetProfile();
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);

  // The startup window took no prewarmed contents during startup and scheduled
  // the first refill. Verify this from the global StatisticsRecorder snapshot.
  base::HistogramBase* histogram =
      base::StatisticsRecorder::FindHistogram(kTakeResultHistogram);
  ASSERT_TRUE(histogram);
  EXPECT_EQ(1, histogram->SnapshotSamples()->GetCount(
                   static_cast<base::HistogramBase::Sample32>(
                       TakeResult::kNoSpareNotScheduled)));

  // The startup window built its own toolbar and scheduled the first refill.
  // Wait for the refilled toolbar.
  content::WebContents* prewarmed_toolbar = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(prewarmed_toolbar);

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* second_browser = CreateBrowser(profile);
  ASSERT_TRUE(second_browser);
  EXPECT_EQ(prewarmed_toolbar, GetToolbarContents(second_browser));

  // The next window gets a prewarmed toolbar of its own.
  content::WebContents* next_toolbar = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(next_toolbar);
  EXPECT_NE(prewarmed_toolbar, next_toolbar);
  BrowserWindowInterface* third_browser = CreateBrowser(profile);
  ASSERT_TRUE(third_browser);
  EXPECT_EQ(next_toolbar, GetToolbarContents(third_browser));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kAdopted, 2);
}

// Verifies that the refill runs once the taken toolbar paints, without waiting
// for the deadline.
#if !BUILDFLAG(IS_CHROMEOS)
// In ChromeOS browser test environments, background window composition is
// deferred until display activation, so DidFirstVisuallyNonEmptyPaint() does
// not reliably fire without explicit window activation; on ChromeOS, the
// deadline fallback ensures refill completes.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       RefillsAfterToolbarPaints) {
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  // Get the first spare under the short startup deadline.
  ASSERT_TRUE(WaitForPrewarmedToolbar(service));

  // Install the long deadline before creating the window that takes the spare,
  // since the deadline is read at ScheduleRefill time.
  service->toolbar_prerenderer_for_testing()->set_paint_deadline_for_testing(
      base::Days(1));
  ASSERT_TRUE(CreateBrowser(browser()->GetProfile()));
  EXPECT_TRUE(WaitForPrewarmedToolbar(service));

  // Also verify inline-built toolbar refill when no spare exists.
  service->toolbar_prerenderer_for_testing()->Reset();
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(CreateBrowser(browser()->GetProfile()));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kNoSpareReset, 1);
  EXPECT_TRUE(WaitForPrewarmedToolbar(service));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Verifies that when multiple windows open simultaneously (back to back without
// waiting for paints), at most one window adopts the prewarmed spare while the
// others build inline, take results are recorded once per window (one adopted,
// others no prewarmed contents or dropped), exactly one new spare exists after
// refill, the next window adopts it, and no crash occurs.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       SimultaneousNewWindowsAdoptAtMostOneSpare) {
  Profile* profile = browser()->GetProfile();
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);

  content::WebContents* spare = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(spare);

  base::HistogramTester histogram_tester;
  // Create 3 normal windows back to back without waiting for paints.
  BrowserWindowInterface* w1 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(profile, /*from_user_gesture=*/true));
  BrowserWindowInterface* w2 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(profile, /*from_user_gesture=*/true));
  BrowserWindowInterface* w3 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(profile, /*from_user_gesture=*/true));
  ASSERT_TRUE(w1);
  ASSERT_TRUE(w2);
  ASSERT_TRUE(w3);

  int adopted_count = 0;
  if (GetToolbarContents(w1) == spare) {
    ++adopted_count;
  }
  if (GetToolbarContents(w2) == spare) {
    ++adopted_count;
  }
  if (GetToolbarContents(w3) == spare) {
    ++adopted_count;
  }
  EXPECT_EQ(adopted_count, 1);

  histogram_tester.ExpectBucketCount(kTakeResultHistogram, TakeResult::kAdopted,
                                     1);
  histogram_tester.ExpectBucketCount(
      kTakeResultHistogram, TakeResult::kNoSpareRefillWaitingForPaint, 2);
  EXPECT_FALSE(service->has_toolbar_contents_for_testing());
  EXPECT_TRUE(service->toolbar_prerenderer_for_testing()
                  ->is_refill_pending_for_testing());

  AddBlankTabAndShow(w1);
  AddBlankTabAndShow(w2);
  AddBlankTabAndShow(w3);

  content::WebContents* next_spare = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(next_spare);
  EXPECT_NE(next_spare, spare);
  EXPECT_TRUE(service->has_toolbar_contents_for_testing());

  base::HistogramTester next_histogram_tester;
  BrowserWindowInterface* fourth_browser = CreateBrowser(profile);
  ASSERT_TRUE(fourth_browser);
  EXPECT_EQ(next_spare, GetToolbarContents(fourth_browser));
  next_histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                           TakeResult::kAdopted, 1);
}

// Verifies that a window builds its own toolbar instead of adopting a
// prewarmed one that read the colors before they changed, and that the
// refill builds with the new colors which the next window adopts.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       DropsStaleToolbarAfterColorSchemeChange) {
  Profile* profile = browser()->GetProfile();
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  ASSERT_TRUE(WaitForPrewarmedToolbar(service));

  const ui::ColorProviderKey old_key =
      PrewarmHelper::GetColorProviderKey(profile);
  ThemeServiceFactory::GetForProfile(profile)->SetBrowserColorScheme(
      old_key.color_mode == ui::ColorProviderKey::ColorMode::kDark
          ? ThemeService::BrowserColorScheme::kLight
          : ThemeService::BrowserColorScheme::kDark);
  const ui::ColorProviderKey new_key =
      PrewarmHelper::GetColorProviderKey(profile);
  ASSERT_NE(old_key, new_key);

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* second_browser = CreateBrowser(profile);
  ASSERT_TRUE(second_browser);
  EXPECT_TRUE(GetToolbarContents(second_browser));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kDroppedStale, 1);

  content::WebContents* refilled_toolbar = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(refilled_toolbar);
  EXPECT_EQ(new_key.color_mode, refilled_toolbar->GetColorMode());

  BrowserWindowInterface* third_browser = CreateBrowser(profile);
  ASSERT_TRUE(third_browser);
  EXPECT_EQ(refilled_toolbar, GetToolbarContents(third_browser));
  histogram_tester.ExpectBucketCount(kTakeResultHistogram, TakeResult::kAdopted,
                                     1);
}

// Verifies that a window builds its own toolbar instead of adopting a
// prewarmed one that read the touch mode, and so its layout constants, before
// the touch mode changed.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       DropsStaleToolbarAfterTouchModeChange) {
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  ASSERT_TRUE(WaitForPrewarmedToolbar(service));

  ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper(
      !ui::TouchUiController::Get()->touch_ui());

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(new_browser);
  EXPECT_TRUE(GetToolbarContents(new_browser));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kDroppedStale, 1);
}

// Verifies that a toolbar prewarmed while the profile shows the home button
// has the button in its initial state, so it shows from the first frame, and
// that turning the button on drops a toolbar prewarmed without it.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       PrewarmedToolbarStartsWithHomeButton) {
  Profile* profile = browser()->GetProfile();
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  ASSERT_TRUE(WaitForPrewarmedToolbar(service));
  ASSERT_FALSE(profile->GetPrefs()->GetBoolean(prefs::kShowHomeButton));

  profile->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(CreateBrowser(profile));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kDroppedStale, 1);

  // The refill builds the next toolbar with the home button. Wait for it to
  // commit, so that it reads its initial state before a window adopts it.
  content::WebContents* prewarmed_toolbar = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(prewarmed_toolbar);
  ASSERT_TRUE(content::WaitForLoadStop(prewarmed_toolbar));
  BrowserWindowInterface* new_browser = CreateBrowser(profile);
  ASSERT_TRUE(new_browser);
  ASSERT_EQ(prewarmed_toolbar, GetToolbarContents(new_browser));
  histogram_tester.ExpectBucketCount(kTakeResultHistogram, TakeResult::kAdopted,
                                     1);
  EXPECT_EQ(true, content::EvalJs(
                      prewarmed_toolbar,
                      "JSON.parse(chrome.getVariableValue('initialState'))"
                      ".homeButtonShouldBeShown"));
}

// Verifies that a window builds its own toolbar instead of adopting a
// prewarmed one whose renderer is gone, which the window would not recover.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       DropsToolbarWithCrashedRenderer) {
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  content::WebContents* prewarmed_toolbar = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(prewarmed_toolbar);

  content::RenderProcessHost* process =
      prewarmed_toolbar->GetPrimaryMainFrame()->GetProcess();
  content::ScopedAllowRendererCrashes allow_renderer_crashes(process);
  content::RenderProcessHostWatcher exit_observer(
      process, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  process->Shutdown(content::RESULT_CODE_KILLED);
  exit_observer.Wait();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return prewarmed_toolbar->IsCrashed(); }));

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(new_browser);
  WebUIToolbarWebView* webview =
      ToolbarButtonProvider::From(new_browser)->GetWebUIToolbarViewForTesting();
  ASSERT_TRUE(webview);
  ASSERT_TRUE(webview->web_contents());
  EXPECT_FALSE(webview->web_contents()->IsCrashed());
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kDroppedCrashed, 1);

  // The window's own toolbar paints.
  if (!webview->web_contents()->CompletedFirstVisuallyNonEmptyPaint()) {
    base::RunLoop first_paint_loop;
    webview->SetDidFirstNonEmptyPaintCallbackForTesting(
        first_paint_loop.QuitClosure());
    first_paint_loop.Run();
  }
}

// Verifies that an incognito window does not take the profile's prewarmed
// toolbar, and runs its own.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       IncognitoWindowDoesNotTakePrewarmedToolbar) {
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  content::WebContents* prewarmed_toolbar = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(prewarmed_toolbar);

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);
  EXPECT_EQ(prewarmed_toolbar, service->toolbar_web_contents_for_testing());
  histogram_tester.ExpectTotalCount(kTakeResultHistogram, 0);
  content::WebContents* incognito_toolbar =
      GetToolbarContents(incognito_browser);
  ASSERT_TRUE(incognito_toolbar);
  EXPECT_EQ(browser()->GetProfile()->GetPrimaryOTRProfile(
                /*create_if_needed=*/false),
            incognito_toolbar->GetBrowserContext());
}

class InitialWebUIProfilePrewarmRefillOmniboxBrowserTest
    : public InitialWebUIProfilePrewarmRefillBrowserTest {
 public:
  InitialWebUIProfilePrewarmRefillOmniboxBrowserTest()
      : InitialWebUIProfilePrewarmRefillBrowserTest(
            /*additional_features=*/{{features::kWebUILocationBar, {}}},
            /*disabled_features=*/{features::kTopChromeWebUISharedRenderer}) {}
};

// Verifies that a window that adopts a refilled toolbar, whose WebUI committed
// before the window existed, wires the toolbar to the window's omnibox
// controller (b/563226016).
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillOmniboxBrowserTest,
                       RefilledToolbarInitializesOmniboxController) {
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  // The startup window built its own toolbar; this is the first refill.
  content::WebContents* refilled_toolbar = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(refilled_toolbar);
  ASSERT_TRUE(content::WaitForLoadStop(refilled_toolbar));

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(new_browser);
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kAdopted, 1);
  WebUIToolbarWebView* webview =
      ToolbarButtonProvider::From(new_browser)->GetWebUIToolbarViewForTesting();
  ASSERT_TRUE(webview);
  ASSERT_EQ(refilled_toolbar, webview->web_contents());
  auto* webui =
      refilled_toolbar->GetWebUI()->GetController()->GetAs<WebUIToolbarUI>();
  ASSERT_TRUE(webui);
  ASSERT_TRUE(base::test::RunUntil([&]() { return webui->is_initialized(); }));
  EXPECT_NE(nullptr, webui->omnibox_controller_for_testing());
  EXPECT_EQ(webview->GetOmniboxController(),
            webui->omnibox_controller_for_testing());
}

// Profile keep-alives behave differently on ChromeOS (Ash), and profile
// creation and destruction need a full ChromeOS user session there.
#if !BUILDFLAG(IS_CHROMEOS)
// Verifies that a profile kept alive without windows, as in background mode,
// keeps no prewarmed toolbar, and that its next window restarts the refill.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       DropsToolbarWhenLastWindowCloses) {
  Profile* profile = browser()->GetProfile();
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  ASSERT_TRUE(WaitForPrewarmedToolbar(service));

  ScopedKeepAlive keep_alive(KeepAliveOrigin::BACKGROUND_MODE_MANAGER,
                             KeepAliveRestartOption::DISABLED);
  ScopedProfileKeepAlive profile_keep_alive(
      profile, ProfileKeepAliveOrigin::kBackgroundMode);
  CloseBrowserSynchronously(browser());
  EXPECT_FALSE(service->has_toolbar_contents_for_testing());

  ASSERT_TRUE(CreateBrowser(profile));
  EXPECT_TRUE(WaitForPrewarmedToolbar(service));
}

// Verifies that a profile whose last window closes while it holds a refilled
// toolbar is destroyed cleanly, and that another profile keeps its own
// prewarmed toolbar.
IN_PROC_BROWSER_TEST_F(InitialWebUIProfilePrewarmRefillBrowserTest,
                       DestroysProfileWithRefilledToolbar) {
  InitialWebUIProfileService* default_service = GetService();
  ASSERT_TRUE(default_service);
  ASSERT_TRUE(WaitForPrewarmedToolbar(default_service));

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  Profile& profile = profiles::testing::CreateProfileSync(
      profile_manager,
      profile_manager->user_data_dir().Append(FILE_PATH_LITERAL("Secondary")));
  InitialWebUIProfileService* service =
      InitialWebUIProfileServiceFactory::GetForProfile(&profile);
  ASSERT_TRUE(service);
  BrowserWindowInterface* secondary_browser = CreateBrowser(&profile);
  ASSERT_TRUE(secondary_browser);
  // The refill builds the next toolbar while the window is open.
  ASSERT_TRUE(WaitForPrewarmedToolbar(service));

  ProfileDestructionWaiter waiter(&profile);
  CloseBrowserSynchronously(secondary_browser);
  waiter.Wait();

  EXPECT_TRUE(default_service->has_toolbar_contents_for_testing());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

class InitialWebUISharedRendererProfilePrewarmRefillBrowserTest
    : public InitialWebUIProfilePrewarmRefillBrowserTest {
 public:
  InitialWebUISharedRendererProfilePrewarmRefillBrowserTest()
      : InitialWebUIProfilePrewarmRefillBrowserTest(
            {{features::kTopChromeWebUISharedRenderer, {}}},
            /*disabled_features=*/{}) {}
};

// Verifies that with kTopChromeWebUISharedRenderer and prerendering enabled,
// window 2 adopts the spare in TopChromeWebUIProfile with its user profile, and
// a new spare appears.
IN_PROC_BROWSER_TEST_F(
    InitialWebUISharedRendererProfilePrewarmRefillBrowserTest,
    SharedRendererSpareAdoptedAndRefilled) {
  Profile* profile = browser()->GetProfile();
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);

  // With prerendering enabled, no toolbar is built at profile creation. The
  // startup window finds no spare, builds its own toolbar, and refill builds
  // the first spare once that window paints or hits the deadline.
  content::WebContents* spare = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(spare);

  // Window 2 of the same profile adopts the spare.
  BrowserWindowInterface* second_browser = CreateBrowser(profile);
  ASSERT_TRUE(second_browser);
  content::WebContents* second_toolbar = GetToolbarContents(second_browser);
  ASSERT_TRUE(second_toolbar);
  EXPECT_EQ(spare, second_toolbar);
  EXPECT_EQ(webui::GetTopChromeWebUIProfile(),
            second_toolbar->GetBrowserContext());
  EXPECT_EQ(profile, webui::GetUserProfile(second_toolbar));

  // A new spare appears after window 2 adopts the previous one.
  content::WebContents* next_spare = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(next_spare);
  EXPECT_NE(spare, next_spare);
  EXPECT_EQ(webui::GetTopChromeWebUIProfile(), next_spare->GetBrowserContext());
  EXPECT_EQ(profile, webui::GetUserProfile(next_spare));
}

class InitialWebUISharedRendererProfilePrewarmStartupBrowserTest
    : public InitialWebUIProfilePrewarmRefillBrowserTest {
 public:
  InitialWebUISharedRendererProfilePrewarmStartupBrowserTest()
      : InitialWebUIProfilePrewarmRefillBrowserTest(
            {{features::kTopChromeWebUISharedRenderer, {}}},
            /*disabled_features=*/{},
            /*unbound=*/false,
            /*at_startup=*/true) {}
};

// Verifies that with `TopChromeWebUIPrerenderingAtStartup` and the shared
// renderer, the startup profile gets a spare in TopChromeWebUIProfile before
// its first window opens, that window adopts it, and the refill builds the
// next one.
IN_PROC_BROWSER_TEST_F(
    InitialWebUISharedRendererProfilePrewarmStartupBrowserTest,
    StartupWindowAdoptsStartupSpare) {
  base::HistogramBase* histogram =
      base::StatisticsRecorder::FindHistogram(kTakeResultHistogram);
  ASSERT_TRUE(histogram);
  std::unique_ptr<base::HistogramSamples> samples =
      histogram->SnapshotSamples();
  EXPECT_EQ(1, samples->GetCount(static_cast<base::HistogramBase::Sample32>(
                   TakeResult::kAdopted)));
  EXPECT_EQ(0, samples->GetCount(static_cast<base::HistogramBase::Sample32>(
                   TakeResult::kNoSpareNotScheduled)));

  content::WebContents* toolbar = GetToolbarContents(browser());
  ASSERT_TRUE(toolbar);
  EXPECT_EQ(webui::GetTopChromeWebUIProfile(), toolbar->GetBrowserContext());
  EXPECT_EQ(browser()->GetProfile(), webui::GetUserProfile(toolbar));

  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  EXPECT_TRUE(WaitForPrewarmedToolbar(service));
}

// Creating and destroying a profile needs a full user session on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
// Verifies that with kTopChromeWebUISharedRenderer and prerendering enabled, a
// window of a second regular profile never adopts the first profile's spare,
// and that the second profile is destroyed cleanly while TopChromeWebUIProfile
// holds its spare.
IN_PROC_BROWSER_TEST_F(
    InitialWebUISharedRendererProfilePrewarmRefillBrowserTest,
    SharedRendererSpareIsolatedAcrossProfiles) {
  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  content::WebContents* spare = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(spare);

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath secondary_path = profile_manager->user_data_dir().Append(
      FILE_PATH_LITERAL("SecondarySharedRefill"));
  Profile& secondary_profile =
      profiles::testing::CreateProfileSync(profile_manager, secondary_path);

  InitialWebUIProfileService* secondary_service =
      InitialWebUIProfileServiceFactory::GetForProfile(&secondary_profile);
  ASSERT_TRUE(secondary_service);

  BrowserWindowInterface* secondary_browser = CreateBrowser(&secondary_profile);
  ASSERT_TRUE(secondary_browser);
  content::WebContents* secondary_toolbar =
      GetToolbarContents(secondary_browser);
  ASSERT_TRUE(secondary_toolbar);

  // The first profile's service still holds its own spare after the second
  // profile's window opens.
  EXPECT_EQ(spare, service->toolbar_web_contents_for_testing());
  EXPECT_EQ(webui::GetTopChromeWebUIProfile(),
            secondary_toolbar->GetBrowserContext());
  EXPECT_EQ(&secondary_profile, webui::GetUserProfile(secondary_toolbar));

  // The refill builds the second profile's spare while its window is open.
  ASSERT_TRUE(WaitForPrewarmedToolbar(secondary_service));
  ProfileDestructionWaiter waiter(&secondary_profile);
  CloseBrowserSynchronously(secondary_browser);
  waiter.Wait();

  EXPECT_EQ(spare, service->toolbar_web_contents_for_testing());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Parameterized on `TopChromeWebUIPrerenderingAtStartup`.
class InitialWebUISingleProfilePrerenderBrowserTest
    : public InitialWebUIProfilePrewarmRefillBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  InitialWebUISingleProfilePrerenderBrowserTest()
      : InitialWebUIProfilePrewarmRefillBrowserTest(
            /*additional_features=*/{},
            /*disabled_features=*/{features::kTopChromeWebUISharedRenderer},
            /*unbound=*/false,
            /*at_startup=*/GetParam(),
            /*single_profile=*/true) {}
};

// Verifies that `TopChromeWebUIPrerenderingSingleProfile` prerenders for the
// first regular profile (with `TopChromeWebUIPrerenderingAtStartup`, its
// startup window adopts the startup spare), while a second regular profile
// gets no service or spare, even when it requests a startup spare, and builds
// its toolbar inline.
IN_PROC_BROWSER_TEST_P(InitialWebUISingleProfilePrerenderBrowserTest,
                       PrerendersForFirstProfileOnly) {
  const bool at_startup = GetParam();
  if (at_startup) {
    base::HistogramBase* histogram =
        base::StatisticsRecorder::FindHistogram(kTakeResultHistogram);
    ASSERT_TRUE(histogram);
    std::unique_ptr<base::HistogramSamples> samples =
        histogram->SnapshotSamples();
    EXPECT_EQ(1, samples->GetCount(static_cast<base::HistogramBase::Sample32>(
                     TakeResult::kAdopted)));
    EXPECT_EQ(0, samples->GetCount(static_cast<base::HistogramBase::Sample32>(
                     TakeResult::kNoSpareNotScheduled)));
  }

  InitialWebUIProfileService* service = GetService();
  ASSERT_TRUE(service);
  content::WebContents* spare = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(spare);

  {
    base::HistogramTester histogram_tester;
    BrowserWindowInterface* second_browser =
        CreateBrowser(browser()->GetProfile());
    ASSERT_TRUE(second_browser);
    EXPECT_EQ(spare, GetToolbarContents(second_browser));
    histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                        TakeResult::kAdopted, 1);
  }
  content::WebContents* refilled_spare = WaitForPrewarmedToolbar(service);
  ASSERT_TRUE(refilled_spare);

// Creating profiles needs a full user session on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  Profile& secondary_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->user_data_dir().Append(
                           FILE_PATH_LITERAL("SecondarySingleProfile")));
  base::HistogramTester secondary_histograms;
  if (at_startup) {
    InitialWebUIProfileService::MaybeBuildStartupSpare(secondary_profile);
  }
  EXPECT_FALSE(
      InitialWebUIProfileServiceFactory::GetForProfile(&secondary_profile));

  BrowserWindowInterface* secondary_browser = CreateBrowser(&secondary_profile);
  ASSERT_TRUE(secondary_browser);
  content::WebContents* secondary_toolbar =
      GetToolbarContents(secondary_browser);
  ASSERT_TRUE(secondary_toolbar);
  EXPECT_NE(refilled_spare, secondary_toolbar);
  EXPECT_EQ(&secondary_profile, secondary_toolbar->GetBrowserContext());
  // A second window on the secondary profile still builds inline with no spare.
  BrowserWindowInterface* secondary_browser2 =
      CreateBrowser(&secondary_profile);
  ASSERT_TRUE(secondary_browser2);
  EXPECT_FALSE(
      InitialWebUIProfileServiceFactory::GetForProfile(&secondary_profile));
  EXPECT_NE(refilled_spare, GetToolbarContents(secondary_browser2));
  secondary_histograms.ExpectTotalCount(kTakeResultHistogram, 0);
  EXPECT_EQ(refilled_spare, service->toolbar_web_contents_for_testing());

  // Opening another window on the first profile still adopts its refilled
  // spare.
  base::HistogramTester primary_histograms;
  BrowserWindowInterface* third_primary =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(third_primary);
  EXPECT_EQ(refilled_spare, GetToolbarContents(third_primary));
  primary_histograms.ExpectUniqueSample(kTakeResultHistogram,
                                        TakeResult::kAdopted, 1);
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

INSTANTIATE_TEST_SUITE_P(All,
                         InitialWebUISingleProfilePrerenderBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "AtStartup" : "AfterFirstWindow";
                         });

class InitialWebUIUnboundPrerenderBrowserTest
    : public InitialWebUIProfilePrewarmRefillBrowserTest {
 public:
  InitialWebUIUnboundPrerenderBrowserTest()
      : InitialWebUIUnboundPrerenderBrowserTest(/*at_startup=*/false) {}

 protected:
  // With `at_startup`, a spare is built before the startup window opens.
  explicit InitialWebUIUnboundPrerenderBrowserTest(bool at_startup)
      : InitialWebUIProfilePrewarmRefillBrowserTest(
            {{features::kTopChromeWebUISharedRenderer, {}},
             {features::kWebUIToolbar, {}},
             {features::kGlic, {}}},
            /*disabled_features=*/{},
            /*unbound=*/true,
            at_startup) {}

#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, `chromeos::features::kFeatureManagementGlic` is off by default
  // and `AvatarToolbarButtonInterface::CanShowForProfile()` hides `#avatar` on
  // regular windows while showing it on Incognito windows (`false -> true`).
  static constexpr bool kRegularHasGlic = false;
  static constexpr bool kRegularHasAvatar = false;
#else
  // On Win/Mac/Linux, regular profiles show both `#glic-button` and `#avatar`,
  // and Incognito hides `#glic-button` (`true -> false`).
  static constexpr bool kRegularHasGlic = true;
  static constexpr bool kRegularHasAvatar = true;
#endif
  static constexpr bool kIncognitoHasGlic = false;
  static constexpr bool kIncognitoHasAvatar = true;

  InitialWebUIProfileService* service() {
    return InitialWebUIProfileService::GetForTopChromeWebUIProfile();
  }

  content::WebContents* WaitForUnboundSpare() {
    if (!base::test::RunUntil([&]() {
          return service() && service()->has_toolbar_contents_for_testing();
        })) {
      return nullptr;
    }
    return service()->toolbar_web_contents_for_testing();
  }

  void WaitForUnboundSpareToolbarReady(content::WebContents* spare) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(
                 spare,
                 "!!document.querySelector('toolbar-app') && "
                 "!!document.querySelector('toolbar-app').shadowRoot && "
                 "!!document.querySelector('toolbar-app').shadowRoot"
                 ".querySelector('#reload')")
          .ExtractBool();
    }));
    EXPECT_EQ(
        kRegularHasGlic,
        content::EvalJs(spare,
                        "!!document.querySelector('toolbar-app').shadowRoot"
                        ".querySelector('#glic-button')"));
    EXPECT_EQ(
        kRegularHasAvatar,
        content::EvalJs(spare,
                        "!!document.querySelector('toolbar-app').shadowRoot"
                        ".querySelector('#avatar')"));
  }

  // Stores in `window.__firstFrameProbe` the toolbar state at the first
  // animation frame where `toolbar-app` is not gated by `awaiting-bind`, and
  // counts the gated frames before it, which must be transparent and inert.
  void InstallFirstFrameProbe(content::WebContents* spare) {
    // End with `true` so `ExecJs` does not await the `requestAnimationFrame`
    // Promise while `spare` is still hidden.
    ASSERT_TRUE(content::ExecJs(spare, R"(
      window.__gatedFrames = 0;
      let gatedVisibleFrames = 0;
      void (window.__firstFrameProbe = new Promise(resolve => {
        const probe = () => {
          const app = document.querySelector('toolbar-app');
          if (app.hasAttribute('awaiting-bind')) {
            window.__gatedFrames++;
            if (getComputedStyle(app).opacity !== '0' || !app.inert) {
              gatedVisibleFrames++;
            }
            requestAnimationFrame(probe);
            return;
          }
          const lastSheet = document.adoptedStyleSheets.at(-1);
          resolve({
            gatedVisibleFrames,
            opacity: getComputedStyle(app).opacity,
            inert: app.inert,
            adoptedStyleSheets: document.adoptedStyleSheets.length,
            hasToolbarColorRule: !!lastSheet &&
                Array.from(lastSheet.cssRules)
                    .some(r => r.cssText.includes('--color-toolbar')),
            hasVersionedColorsCss: !!document.querySelector(
                "link[href*='//theme/colors.css'][href*='version=']"),
            toolbarColor: getComputedStyle(document.documentElement)
                .getPropertyValue('--color-toolbar').trim(),
            hasGlicButton: !!app.shadowRoot.querySelector('#glic-button'),
            hasAvatarButton: !!app.shadowRoot.querySelector('#avatar'),
            homeHidden: !!app.shadowRoot.querySelector('#home')?.hidden,
          });
        };
        requestAnimationFrame(probe);
      }));
      true;
    )"));
  }

  // Waits for a ready, unpainted, gated unbound spare, installs the
  // first-frame probe on it, and returns it (or nullptr on failure).
  content::WebContents* PrepareUnboundSpareForFirstFrameProbe() {
    content::WebContents* spare = WaitForUnboundSpare();
    if (!spare) {
      ADD_FAILURE() << "Timed out waiting for unbound spare";
      return nullptr;
    }
    if (!content::WaitForLoadStop(spare)) {
      ADD_FAILURE() << "WaitForLoadStop failed for unbound spare";
      return nullptr;
    }
    if (spare->CompletedFirstVisuallyNonEmptyPaint()) {
      ADD_FAILURE() << "Unbound spare already completed first paint";
      return nullptr;
    }
    WaitForUnboundSpareToolbarReady(spare);
    EXPECT_EQ(true, content::EvalJs(spare,
                                    "const app = "
                                    "document.querySelector('toolbar-app');"
                                    "app.hasAttribute('awaiting-bind') && "
                                    "app.inert"));
    InstallFirstFrameProbe(spare);
    return spare;
  }

  // Waits for the first visually non-empty paint of `spare`, adopted by
  // `browser`, and returns what `InstallFirstFrameProbe()` recorded.
  base::Value WaitForFirstFrameProbe(BrowserWindowInterface* browser,
                                     content::WebContents* spare) {
    WebUIToolbarWebView* webview =
        ToolbarButtonProvider::From(browser)->GetWebUIToolbarViewForTesting();
    EXPECT_TRUE(webview);
    if (webview && !spare->CompletedFirstVisuallyNonEmptyPaint()) {
      base::RunLoop first_paint_loop;
      webview->SetDidFirstNonEmptyPaintCallbackForTesting(
          first_paint_loop.QuitClosure());
      first_paint_loop.Run();
    }
    return content::EvalJs(spare, "window.__firstFrameProbe").TakeValue();
  }

  // Verifies that `probe_result` recorded no visible or interactive gated
  // frames and that the first ungated frame is opaque and interactive. Returns
  // the probe dictionary, or nullopt on failure.
  std::optional<base::DictValue> ExpectUngatedFirstFrame(
      base::Value probe_result) {
    if (!probe_result.is_dict()) {
      ADD_FAILURE() << "Expected dict probe result, got: "
                    << probe_result.DebugString();
      return std::nullopt;
    }
    base::DictValue probe_dict = std::move(probe_result).TakeDict();
    EXPECT_EQ(0, probe_dict.FindInt("gatedVisibleFrames"));
    const std::string* opacity = probe_dict.FindString("opacity");
    if (!opacity) {
      ADD_FAILURE() << "Missing opacity in probe result";
    } else {
      EXPECT_EQ("1", *opacity);
    }
    EXPECT_EQ(false, probe_dict.FindBool("inert"));
    return probe_dict;
  }

  bool CssColorsMatch(content::WebContents* contents,
                      const std::string& css_a,
                      const std::string& css_b) {
    return content::EvalJs(contents, content::JsReplace(R"(
      (() => {
        const normalize = c => {
          const el = document.createElement('div');
          el.style.color = c;
          document.body.appendChild(el);
          const out = getComputedStyle(el).color;
          el.remove();
          return out;
        };
        return !!$1 && !!$2 && normalize($1) === normalize($2);
      })()
    )",
                                                        css_a, css_b))
        .ExtractBool();
  }

  // Verifies that an unbound prewarmed spare (before `WebUIToolbarUI::Init()`
  // and the first `ToolbarState`) has no `toolbar-app` help-bubble anchors
  // and no `TrackedElementHandlerDocumentSingleton` config registered yet.
  void ExpectUnboundSpareHasNoTrackedElements(content::WebContents* spare) {
    base::Value result = content::EvalJs(spare, R"(
      (async () => {
        const app = document.querySelector('toolbar-app');
        await app.updateComplete;
        await Promise.all(
            Array.from(app.shadowRoot.querySelectorAll('*'))
                .filter(el => el.updateComplete instanceof Promise)
                .map(el => el.updateComplete));
        await new Promise(resolve => setTimeout(resolve, 0));
        return {
          awaitingBind: app.hasAttribute('awaiting-bind'),
          inert: app.inert,
          anchorCount: app.getSortedAnchorStatusesForTesting().length,
        };
      })()
    )")
                             .TakeValue();
    ASSERT_TRUE(result.is_dict()) << result.DebugString();
    const base::DictValue& dict = result.GetDict();
    EXPECT_EQ(true, dict.FindBool("awaitingBind"));
    EXPECT_EQ(true, dict.FindBool("inert"));
    EXPECT_EQ(0, dict.FindInt("anchorCount"));

    EXPECT_FALSE(ui::TrackedElementHandlerDocumentSingleton::GetOrCreate(
        spare->GetPrimaryMainFrame()));
  }

  // Waits for the adopted toolbar `spare` to register its bound profile's
  // top-level tracked elements in `adopting_browser`'s `ui::ElementContext`
  // with non-empty screen bounds, and checks `toolbar-app` anchor eligibility.
  void ExpectAdoptedToolbarTrackedElements(
      BrowserWindowInterface* adopting_browser,
      content::WebContents* spare,
      bool expect_avatar,
      bool expect_glic_anchor) {
    auto* browser_elements = BrowserElements::From(adopting_browser);
    ASSERT_TRUE(browser_elements);
    const ui::ElementContext context = browser_elements->GetContext();
    ASSERT_TRUE(context);
    auto* initial_browser_elements = BrowserElements::From(browser());
    ASSERT_TRUE(initial_browser_elements);
    ASSERT_NE(initial_browser_elements->GetContext(), context);

    std::vector<ui::ElementIdentifier> expected_visible_ids = {
        kToolbarBackButtonElementId,
        kReloadButtonElementId,
        kToolbarAppMenuButtonElementId,
    };
    if (expect_avatar) {
      expected_visible_ids.push_back(kToolbarAvatarButtonElementId);
    }

    auto* tracker = ui::ElementTracker::GetElementTracker();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      for (ui::ElementIdentifier id : expected_visible_ids) {
        ui::TrackedElement* element =
            tracker->GetFirstMatchingElement(id, context);
        auto* web_ui_element =
            element ? element->AsA<ui::TrackedElementWebUI>() : nullptr;
        if (!web_ui_element ||
            web_ui_element->handler()->web_contents() != spare) {
          return false;
        }
      }
      return true;
    }));

    for (ui::ElementIdentifier id : expected_visible_ids) {
      const ui::ElementTracker::ElementList elements =
          tracker->GetAllMatchingElements(id, context);
      ASSERT_EQ(1u, elements.size()) << id;
      auto* web_ui_element = elements[0]->AsA<ui::TrackedElementWebUI>();
      ASSERT_TRUE(web_ui_element) << id;
      EXPECT_EQ(spare, web_ui_element->handler()->web_contents()) << id;
      // `TrackedElementWebUI::GetBoundsInWebContents()` clamps empty bounds to
      // 1x1, so require strictly larger than 1x1 to verify real layout bounds.
      const gfx::Rect bounds = elements[0]->GetScreenBounds();
      EXPECT_GT(bounds.width(), 1) << id;
      EXPECT_GT(bounds.height(), 1) << id;
    }

    if (!expect_avatar) {
      EXPECT_EQ(nullptr, tracker->GetFirstMatchingElement(
                             kToolbarAvatarButtonElementId, context));
    }
    if (!expect_glic_anchor) {
      EXPECT_EQ(nullptr, tracker->GetFirstMatchingElement(kGlicButtonElementId,
                                                          context));
    }

    base::Value anchors = content::EvalJs(spare, R"(
      (() => {
        const app = document.querySelector('toolbar-app');
        return {
          awaitingBind: app.hasAttribute('awaiting-bind'),
          inert: app.inert,
          canShowBack: app.canShowHelpBubble('kToolbarBackButtonElementId'),
          canShowReload: app.canShowHelpBubble('kReloadButtonElementId'),
          canShowAppMenu:
              app.canShowHelpBubble('kToolbarAppMenuButtonElementId'),
          canShowAvatar: app.canShowHelpBubble('kToolbarAvatarButtonElementId'),
          canShowGlic: app.canShowHelpBubble('kGlicButtonElementId'),
        };
      })()
    )")
                              .TakeValue();
    ASSERT_TRUE(anchors.is_dict()) << anchors.DebugString();
    const base::DictValue& dict = anchors.GetDict();
    EXPECT_EQ(false, dict.FindBool("awaitingBind"));
    EXPECT_EQ(false, dict.FindBool("inert"));
    EXPECT_EQ(true, dict.FindBool("canShowBack"));
    EXPECT_EQ(true, dict.FindBool("canShowReload"));
    EXPECT_EQ(true, dict.FindBool("canShowAppMenu"));
    EXPECT_EQ(expect_avatar, dict.FindBool("canShowAvatar"));
    EXPECT_EQ(expect_glic_anchor, dict.FindBool("canShowGlic"));
  }

 private:
  ui::MockOsSettingsProvider os_settings_provider_;  // Forces light mode.
};

// Verifies that no per-profile service is created in unbound mode, and that an
// Incognito window adopts the light regular-seeded spare, receives the explicit
// button-eligibility diff and dark `colorsCss`, and renders Incognito's button
// state and toolbar color.
// TODO(crbug.com/586164171): Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_IncognitoWindowAdoptsUnboundSpareWithColors \
  DISABLED_IncognitoWindowAdoptsUnboundSpareWithColors
#else
#define MAYBE_IncognitoWindowAdoptsUnboundSpareWithColors \
  IncognitoWindowAdoptsUnboundSpareWithColors
#endif
IN_PROC_BROWSER_TEST_F(InitialWebUIUnboundPrerenderBrowserTest,
                       MAYBE_IncognitoWindowAdoptsUnboundSpareWithColors) {
  ASSERT_TRUE(InitialWebUIProfileService::IsUnboundPrerenderingEnabled());
  Profile* regular_profile = browser()->GetProfile();
  EXPECT_FALSE(
      InitialWebUIProfileServiceFactory::GetForProfile(regular_profile));
  const auto regular_eligibility =
      WebUIToolbarUI::GetProfileButtonEligibility(regular_profile);
  ASSERT_EQ(kRegularHasGlic, regular_eligibility.is_profile_eligible_for_glic);
  ASSERT_EQ(kRegularHasAvatar, regular_eligibility.can_show_avatar_for_profile);

  content::WebContents* spare = WaitForUnboundSpare();
  ASSERT_TRUE(spare);
  ASSERT_TRUE(content::WaitForLoadStop(spare));
  EXPECT_FALSE(webui::GetUserProfile(spare));
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kLight, spare->GetColorMode());
  WaitForUnboundSpareToolbarReady(spare);
  const std::string unbound_toolbar_color =
      content::EvalJs(spare,
                      "getComputedStyle(document.documentElement)"
                      ".getPropertyValue('--color-toolbar').trim()")
          .ExtractString();

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito);
  ASSERT_EQ(spare, GetToolbarContents(incognito));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kAdopted, 1);
  EXPECT_EQ(incognito->GetProfile(), webui::GetUserProfile(spare));
  const auto incognito_eligibility =
      WebUIToolbarUI::GetProfileButtonEligibility(incognito->GetProfile());
  ASSERT_EQ(kIncognitoHasGlic,
            incognito_eligibility.is_profile_eligible_for_glic);
  ASSERT_EQ(kIncognitoHasAvatar,
            incognito_eligibility.can_show_avatar_for_profile);
  ASSERT_NE(regular_eligibility, incognito_eligibility);

  // Wait for the bound diff to update the toolbar buttons and apply Incognito's
  // toolbar color (once attached to `WebUIToolbarWebView`, `ColorChangeUpdater`
  // may also finish refreshing `<link href="chrome://theme/colors.css">` and
  // retire the temporary sheet, so `BoundProfileAppliedBeforeFirstPaint`
  // checks the first frame while this test asserts the steady-state computed
  // color).
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(spare,
                           "!!document.querySelector('toolbar-app').shadowRoot"
                           ".querySelector('#glic-button')")
                   .ExtractBool() == kIncognitoHasGlic &&
           content::EvalJs(spare,
                           "!!document.querySelector('toolbar-app').shadowRoot"
                           ".querySelector('#avatar')")
                   .ExtractBool() == kIncognitoHasAvatar;
  }));
  EXPECT_EQ(true,
            content::EvalJs(spare,
                            "document.querySelector('toolbar-app').shadowRoot"
                            ".querySelector('#home').hidden"));

  const std::string expected_incognito_css = ui::ConvertSkColorToCSSColor(
      spare->GetColorProvider().GetColor(kColorToolbar));
  content::WebContents* regular_toolbar = GetToolbarContents(browser());
  const std::string regular_css = ui::ConvertSkColorToCSSColor(
      regular_toolbar->GetColorProvider().GetColor(kColorToolbar));
  ASSERT_NE(expected_incognito_css, regular_css);

  const std::string actual_toolbar_color =
      content::EvalJs(spare,
                      "getComputedStyle(document.documentElement)"
                      ".getPropertyValue('--color-toolbar').trim()")
          .ExtractString();
  EXPECT_FALSE(
      CssColorsMatch(spare, actual_toolbar_color, unbound_toolbar_color));
  EXPECT_TRUE(
      CssColorsMatch(spare, actual_toolbar_color, expected_incognito_css));
}

// Verifies that closing the last normal window drops the unbound spare, and
// opening a new window refills once its inline-built toolbar paints.
IN_PROC_BROWSER_TEST_F(InitialWebUIUnboundPrerenderBrowserTest,
                       DropsUnboundSpareWhenLastWindowCloses) {
  Profile* profile = browser()->GetProfile();
  ASSERT_TRUE(WaitForUnboundSpare());

  ScopedKeepAlive keep_alive(KeepAliveOrigin::BACKGROUND_MODE_MANAGER,
                             KeepAliveRestartOption::DISABLED);
  ScopedProfileKeepAlive profile_keep_alive(
      profile, ProfileKeepAliveOrigin::kBackgroundMode);
  CloseBrowserSynchronously(browser());
  EXPECT_FALSE(service()->has_toolbar_contents_for_testing());

#if !BUILDFLAG(IS_CHROMEOS)
  // Verify the refill advances on inline toolbar paint without waiting for the
  // paint deadline.
  service()->toolbar_prerenderer_for_testing()->set_paint_deadline_for_testing(
      base::Days(1));
#endif  // !BUILDFLAG(IS_CHROMEOS)
  ASSERT_TRUE(CreateBrowser(profile));
  EXPECT_TRUE(WaitForUnboundSpare());
}

// Verifies that the adopted toolbar shows no frame of the template profile's
// state: frames that run before the bind message applies are gated and
// transparent, and the first ungated frame shows the bound state.
// TODO(crbug.com/586164171): Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_BoundProfileAppliedBeforeFirstPaint \
  DISABLED_BoundProfileAppliedBeforeFirstPaint
#else
#define MAYBE_BoundProfileAppliedBeforeFirstPaint \
  BoundProfileAppliedBeforeFirstPaint
#endif
IN_PROC_BROWSER_TEST_F(InitialWebUIUnboundPrerenderBrowserTest,
                       MAYBE_BoundProfileAppliedBeforeFirstPaint) {
  content::WebContents* spare = PrepareUnboundSpareForFirstFrameProbe();
  ASSERT_TRUE(spare);
  const int initial_sheets =
      content::EvalJs(spare, "document.adoptedStyleSheets.length").ExtractInt();
  const std::string unbound_toolbar_color =
      content::EvalJs(spare,
                      "getComputedStyle(document.documentElement)"
                      ".getPropertyValue('--color-toolbar').trim()")
          .ExtractString();

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito);
  ASSERT_EQ(spare, GetToolbarContents(incognito));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kAdopted, 1);

  std::optional<base::DictValue> probe_dict =
      ExpectUngatedFirstFrame(WaitForFirstFrameProbe(incognito, spare));
  const std::string expected_incognito_css = ui::ConvertSkColorToCSSColor(
      spare->GetColorProvider().GetColor(kColorToolbar));
  ASSERT_TRUE(probe_dict);
  // On a slow bot, `ColorChangeUpdater` may load a versioned `colors.css` and
  // retire the bound sheet before the first frame. The color checks below
  // cover both cases.
  if (probe_dict->FindInt("adoptedStyleSheets") == initial_sheets) {
    EXPECT_EQ(true, probe_dict->FindBool("hasVersionedColorsCss"));
  } else {
    EXPECT_EQ(initial_sheets + 1, probe_dict->FindInt("adoptedStyleSheets"));
    EXPECT_EQ(true, probe_dict->FindBool("hasToolbarColorRule"));
  }
  EXPECT_EQ(kIncognitoHasGlic, probe_dict->FindBool("hasGlicButton"));
  EXPECT_EQ(kIncognitoHasAvatar, probe_dict->FindBool("hasAvatarButton"));
  const std::string* first_frame_color = probe_dict->FindString("toolbarColor");
  ASSERT_TRUE(first_frame_color);
  EXPECT_FALSE(
      CssColorsMatch(spare, *first_frame_color, unbound_toolbar_color));
  EXPECT_TRUE(
      CssColorsMatch(spare, *first_frame_color, expected_incognito_css));
}

// Negative control for the first-frame tests: taking `spare` without binding,
// hosting it in a temporary `views::Widget` + `views::WebView`, and calling
// `WasShown()` runs animation frames while still unbound. `awaiting-bind` keeps
// them transparent and inert. Removing the gate by hand makes the probe record
// the template profile's state, which those tests would reject.
// TODO(crbug.com/586164171): Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_FirstFrameProbeRecordsUnboundStateWithoutGate \
  DISABLED_FirstFrameProbeRecordsUnboundStateWithoutGate
#else
#define MAYBE_FirstFrameProbeRecordsUnboundStateWithoutGate \
  FirstFrameProbeRecordsUnboundStateWithoutGate
#endif
IN_PROC_BROWSER_TEST_F(InitialWebUIUnboundPrerenderBrowserTest,
                       MAYBE_FirstFrameProbeRecordsUnboundStateWithoutGate) {
  content::WebContents* spare = PrepareUnboundSpareForFirstFrameProbe();
  ASSERT_TRUE(spare);
  const int initial_sheets =
      content::EvalJs(spare, "document.adoptedStyleSheets.length").ExtractInt();

  WebUIContentsPrerenderer::TakeOutcome taken =
      service()->toolbar_prerenderer_for_testing()->Take();
  ASSERT_EQ(spare, taken.contents.get());

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.context = browser()->GetWindow()->GetNativeWindow();
  params.bounds = gfx::Rect(0, 0, 800, 40);
  widget->Init(std::move(params));
  auto* host_webview = widget->SetContentsView(
      std::make_unique<views::WebView>(webui::GetTopChromeWebUIProfile()));
  host_webview->SetOwnedWebContents(std::move(taken.contents));
  widget->Show();
  spare->WasShown();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(spare, "window.__gatedFrames > 0").ExtractBool();
  }));
  ASSERT_TRUE(
      content::ExecJs(spare,
                      "const app = document.querySelector('toolbar-app');"
                      "app.removeAttribute('awaiting-bind');"
                      "app.inert = false;"));
  base::Value probe_result =
      content::EvalJs(spare, "window.__firstFrameProbe").TakeValue();
  spare = nullptr;
  widget->CloseNow();
  widget.reset();

  std::optional<base::DictValue> probe_dict =
      ExpectUngatedFirstFrame(std::move(probe_result));
  ASSERT_TRUE(probe_dict);
  EXPECT_EQ(initial_sheets, probe_dict->FindInt("adoptedStyleSheets"));
  EXPECT_EQ(false, probe_dict->FindBool("hasToolbarColorRule"));
  EXPECT_EQ(kRegularHasGlic, probe_dict->FindBool("hasGlicButton"));
  EXPECT_EQ(kRegularHasAvatar, probe_dict->FindBool("hasAvatarButton"));

  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito);
  content::WebContents* incognito_toolbar = GetToolbarContents(incognito);
  ASSERT_TRUE(incognito_toolbar);
  ASSERT_TRUE(content::WaitForLoadStop(incognito_toolbar));
  const std::string expected_incognito_css = ui::ConvertSkColorToCSSColor(
      incognito_toolbar->GetColorProvider().GetColor(kColorToolbar));
  const std::string* first_frame_color = probe_dict->FindString("toolbarColor");
  ASSERT_TRUE(first_frame_color);
  EXPECT_FALSE(CssColorsMatch(incognito_toolbar, *first_frame_color,
                              expected_incognito_css));
}

// Creating profiles needs a full user session on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
// Verifies that a window of a second regular profile with a dark theme and the
// home button on, adopting a spare seeded from the light first profile with the
// home button off, shows its own colors and home button in its first ungated
// animation frame.
// TODO(crbug.com/586164171): Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_SecondProfileStateAppliedBeforeFirstPaint \
  DISABLED_SecondProfileStateAppliedBeforeFirstPaint
#else
#define MAYBE_SecondProfileStateAppliedBeforeFirstPaint \
  SecondProfileStateAppliedBeforeFirstPaint
#endif
IN_PROC_BROWSER_TEST_F(InitialWebUIUnboundPrerenderBrowserTest,
                       MAYBE_SecondProfileStateAppliedBeforeFirstPaint) {
  Profile* first_profile = browser()->GetProfile();
  ASSERT_FALSE(first_profile->GetPrefs()->GetBoolean(prefs::kShowHomeButton));
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  Profile& second_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->user_data_dir().Append(
                           FILE_PATH_LITERAL("SecondUnbound")));
  second_profile.GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  ThemeServiceFactory::GetForProfile(&second_profile)
      ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);

  // Build the spare from the first profile after the second one exists.
  service()->toolbar_prerenderer_for_testing()->Reset();
  service()->toolbar_prerenderer_for_testing()->ScheduleRefill(nullptr);
  content::WebContents* spare = PrepareUnboundSpareForFirstFrameProbe();
  ASSERT_TRUE(spare);
  const std::string unbound_toolbar_color =
      content::EvalJs(spare,
                      "getComputedStyle(document.documentElement)"
                      ".getPropertyValue('--color-toolbar').trim()")
          .ExtractString();

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* second_browser = CreateBrowser(&second_profile);
  ASSERT_TRUE(second_browser);
  ASSERT_EQ(spare, GetToolbarContents(second_browser));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kAdopted, 1);
  EXPECT_EQ(&second_profile, webui::GetUserProfile(spare));

  std::optional<base::DictValue> probe_dict =
      ExpectUngatedFirstFrame(WaitForFirstFrameProbe(second_browser, spare));
  const std::string expected_css = ui::ConvertSkColorToCSSColor(
      spare->GetColorProvider().GetColor(kColorToolbar));
  ASSERT_TRUE(probe_dict);
  EXPECT_EQ(false, probe_dict->FindBool("homeHidden"));
  const std::string* first_frame_color = probe_dict->FindString("toolbarColor");
  ASSERT_TRUE(first_frame_color);
  EXPECT_FALSE(
      CssColorsMatch(spare, *first_frame_color, unbound_toolbar_color));
  EXPECT_TRUE(CssColorsMatch(spare, *first_frame_color, expected_css));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Verifies that a window of the spare's template profile, whose bind message
// carries no differing field, still lifts the gate and shows the template
// state in its first ungated animation frame.
// TODO(crbug.com/586164171): Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_EmptyDiffLiftsGateBeforeFirstPaint \
  DISABLED_EmptyDiffLiftsGateBeforeFirstPaint
#else
#define MAYBE_EmptyDiffLiftsGateBeforeFirstPaint \
  EmptyDiffLiftsGateBeforeFirstPaint
#endif
IN_PROC_BROWSER_TEST_F(InitialWebUIUnboundPrerenderBrowserTest,
                       MAYBE_EmptyDiffLiftsGateBeforeFirstPaint) {
  content::WebContents* spare = PrepareUnboundSpareForFirstFrameProbe();
  ASSERT_TRUE(spare);
  const int initial_sheets =
      content::EvalJs(spare, "document.adoptedStyleSheets.length").ExtractInt();

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  ASSERT_EQ(spare, GetToolbarContents(second_browser));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kAdopted, 1);

  std::optional<base::DictValue> probe_dict =
      ExpectUngatedFirstFrame(WaitForFirstFrameProbe(second_browser, spare));
  ASSERT_TRUE(probe_dict);
  // No `colorsCss` was sent.
  EXPECT_EQ(initial_sheets, probe_dict->FindInt("adoptedStyleSheets"));
  EXPECT_EQ(kRegularHasGlic, probe_dict->FindBool("hasGlicButton"));
  EXPECT_EQ(kRegularHasAvatar, probe_dict->FindBool("hasAvatarButton"));
}

class InitialWebUIUnboundAdoptionTrackedElementsBrowserTest
    : public InitialWebUIUnboundPrerenderBrowserTest,
      public testing::WithParamInterface<bool> {
 protected:
  bool use_incognito() const { return GetParam(); }
};

// Verifies that an unbound spare has no registered anchors or handler config
// before adoption, and that adopting it into an Incognito or same-profile
// window registers the adopting profile's top-level tracked elements in that
// window's `ui::ElementContext`.
// TODO(crbug.com/586164171): Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_AdoptionRegistersTrackedElementsInAdoptingContext \
  DISABLED_AdoptionRegistersTrackedElementsInAdoptingContext
#else
#define MAYBE_AdoptionRegistersTrackedElementsInAdoptingContext \
  AdoptionRegistersTrackedElementsInAdoptingContext
#endif
IN_PROC_BROWSER_TEST_P(
    InitialWebUIUnboundAdoptionTrackedElementsBrowserTest,
    MAYBE_AdoptionRegistersTrackedElementsInAdoptingContext) {
  content::WebContents* spare = WaitForUnboundSpare();
  ASSERT_TRUE(spare);
  ASSERT_TRUE(content::WaitForLoadStop(spare));
  WaitForUnboundSpareToolbarReady(spare);
  ASSERT_NO_FATAL_FAILURE(ExpectUnboundSpareHasNoTrackedElements(spare));

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* adopting_browser =
      use_incognito() ? CreateIncognitoBrowser()
                      : CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(adopting_browser);
  ASSERT_EQ(spare, GetToolbarContents(adopting_browser));
  histogram_tester.ExpectUniqueSample(kTakeResultHistogram,
                                      TakeResult::kAdopted, 1);

  ExpectAdoptedToolbarTrackedElements(
      adopting_browser, spare,
      /*expect_avatar=*/
      use_incognito() ? kIncognitoHasAvatar : kRegularHasAvatar,
      /*expect_glic_anchor=*/
      use_incognito() ? kIncognitoHasGlic : kRegularHasGlic);
}

INSTANTIATE_TEST_SUITE_P(All,
                         InitialWebUIUnboundAdoptionTrackedElementsBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Incognito" : "SameProfile";
                         });

// Verifies that without `TopChromeWebUIPrerenderingAtStartup`, no spare exists
// before the startup window, which builds its own toolbar, and the refill
// after it still builds a spare.
IN_PROC_BROWSER_TEST_F(InitialWebUIUnboundPrerenderBrowserTest,
                       StartupWindowBuildsOwnToolbarWithoutStartupParam) {
  base::HistogramBase* histogram =
      base::StatisticsRecorder::FindHistogram(kTakeResultHistogram);
  ASSERT_TRUE(histogram);
  std::unique_ptr<base::HistogramSamples> samples =
      histogram->SnapshotSamples();
  EXPECT_EQ(1, samples->GetCount(static_cast<base::HistogramBase::Sample32>(
                   TakeResult::kNoSpareNotScheduled)));
  EXPECT_EQ(0, samples->GetCount(static_cast<base::HistogramBase::Sample32>(
                   TakeResult::kAdopted)));
  EXPECT_TRUE(WaitForUnboundSpare());
}

class InitialWebUIUnboundStartupPrerenderBrowserTest
    : public InitialWebUIUnboundPrerenderBrowserTest {
 public:
  InitialWebUIUnboundStartupPrerenderBrowserTest()
      : InitialWebUIUnboundPrerenderBrowserTest(/*at_startup=*/true) {}
};

// Verifies that with `TopChromeWebUIPrerenderingAtStartup`, the startup window
// adopts the unbound spare built before it opened, binds its profile, shows
// the toolbar ungated, and the refill builds the next spare.
IN_PROC_BROWSER_TEST_F(InitialWebUIUnboundStartupPrerenderBrowserTest,
                       StartupWindowAdoptsStartupSpare) {
  base::HistogramBase* histogram =
      base::StatisticsRecorder::FindHistogram(kTakeResultHistogram);
  ASSERT_TRUE(histogram);
  std::unique_ptr<base::HistogramSamples> samples =
      histogram->SnapshotSamples();
  EXPECT_EQ(1, samples->GetCount(static_cast<base::HistogramBase::Sample32>(
                   TakeResult::kAdopted)));
  EXPECT_EQ(0, samples->GetCount(static_cast<base::HistogramBase::Sample32>(
                   TakeResult::kNoSpareNotScheduled)));

  content::WebContents* toolbar = GetToolbarContents(browser());
  ASSERT_TRUE(toolbar);
  EXPECT_EQ(webui::GetTopChromeWebUIProfile(), toolbar->GetBrowserContext());
  EXPECT_EQ(browser()->GetProfile(), webui::GetUserProfile(toolbar));
  ASSERT_TRUE(content::WaitForLoadStop(toolbar));
  EXPECT_EQ(false, content::EvalJs(toolbar,
                                   "document.querySelector('toolbar-app')"
                                   ".hasAttribute('awaiting-bind')"));
  EXPECT_EQ(false, content::EvalJs(toolbar,
                                   "document.querySelector('toolbar-app')"
                                   ".inert"));
  EXPECT_TRUE(WaitForUnboundSpare());
}
}  // namespace initial_webui
