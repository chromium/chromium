// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/base_i18n_switches.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/accelerator_utils.h"
#include "chrome/browser/ui/actions/actions_util.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/initial_webui/initial_webui_manager.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/extensions/extension_popup.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_coordinator.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/global_media_controls/media_dialog_view.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_base_view.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/profiles/profile_menu_view_base.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/reload_button.h"
#include "chrome/browser/ui/views/toolbar/reload_control.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_and_views_toolbar_interactive_uitest_base.h"
#include "chrome/browser/ui/views/toolbar/webui_back_forward_control.h"
#include "chrome/browser/ui/views/toolbar/webui_battery_saver_control.h"
#include "chrome/browser/ui/views/toolbar/webui_home_control.h"
#include "chrome/browser/ui/views/toolbar/webui_overflow_button.h"
#include "chrome/browser/ui/views/toolbar/webui_reload_control.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view_test_base.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/permissions/permission_request_manager_test_api.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/translate/core/browser/translate_step.h"
#include "components/translate/core/common/translate_errors.h"
#include "components/user_education/common/help_bubble/help_bubble_params.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/extension_test_message_listener.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/platform/ax_platform_node_delegate.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_observer.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_switches.h"
#include "ui/display/screen.h"
#include "ui/events/event_constants.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/switches.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_model_adapter.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/metrics.h"
#include "ui/views/test/view_skia_gold_pixel_diff.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"

#if defined(USE_AURA)
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/client/drag_drop_client_observer.h"
#include "ui/aura/env.h"
#include "ui/aura/input_state_lookup.h"
#include "ui/aura/test/env_test_helper.h"
#include "ui/aura/window_observer.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "chrome/test/base/testing_profile.h"
#include "chromeos/constants/chromeos_features.h"
#include "components/user_manager/user_names.h"  // nogncheck
#endif

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab2Id);

// An observer for reload button tests that tracks completed and committed
// navigations.
class ReloadButtonTestNavigationObserver : public content::WebContentsObserver {
 public:
  explicit ReloadButtonTestNavigationObserver(
      content::WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  ~ReloadButtonTestNavigationObserver() override = default;

  // WebContentsObserver implementation:

  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override {
    ++num_started_navigations_;
  }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    ++num_finished_navigations_;
    if (navigation_handle->HasCommitted()) {
      ++num_committed_navigations_;
    }
  }

  size_t num_started_navigations() const { return num_started_navigations_; }
  size_t num_finished_navigations() const { return num_finished_navigations_; }
  size_t num_committed_navigations() const {
    return num_committed_navigations_;
  }

 private:
  size_t num_started_navigations_ = 0;
  size_t num_finished_navigations_ = 0;
  size_t num_committed_navigations_ = 0;
};

// An HttpResponse subclass that returns a fixed plain text response, and can be
// managed by the test fixture. OnDemandHttpResponses should be created on the
// EmbeddedTestServer thread and then can be resumed by calling their
// TriggerResponse() method on the UI thread.
class OnDemandHttpResponse : public net::test_server::BasicHttpResponse {
 public:
  OnDemandHttpResponse() {
    set_content("Foo");
    set_content_type("text/plain");
  }

  ~OnDemandHttpResponse() override = default;

  // net::test_server::BasicHttpResponse implementation.
  void SendResponse(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) override {
    response_delegate_ = delegate;
  }

  // Called on the UI thread. Posts a task over to `test_server_task_runner`,
  // which must be the EmbeddedTestServer's thread, to respond ot the request.
  // Takes a WeakPtr to the OnDemandHttpResponse() that should return the
  // response. Safely does nothing if the OnDemandHttpResponse has been
  // destroyed.
  static void TriggerResponse(
      scoped_refptr<base::SequencedTaskRunner> test_server_task_runner,
      base::WeakPtr<OnDemandHttpResponse> weak_ptr) {
    test_server_task_runner->PostTask(
        FROM_HERE,
        base::BindOnce(&OnDemandHttpResponse::SendHeadersContentAndFinish,
                       std::move(weak_ptr)));
  }

  base::WeakPtr<OnDemandHttpResponse> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  void SendHeadersContentAndFinish() {
    CHECK(response_delegate_);
    response_delegate_->SendHeadersContentAndFinish(code(), reason(),
                                                    BuildHeaders(), content());
  }

  base::WeakPtr<net::test_server::HttpResponseDelegate> response_delegate_;
  base::WeakPtrFactory<OnDemandHttpResponse> weak_ptr_factory_{this};
};

class ClipboardTextObserver
    : public ui::test::ObservationStateObserver<std::u16string,
                                                ui::ClipboardMonitor,
                                                ui::ClipboardObserver> {
 public:
  explicit ClipboardTextObserver(ui::ClipboardMonitor* clipboard_monitor)
      : ObservationStateObserver<std::u16string,
                                 ui::ClipboardMonitor,
                                 ui::ClipboardObserver>(clipboard_monitor) {
    PollClipboard();
  }
  ~ClipboardTextObserver() override = default;

  // ObservationStateObserver:
  std::u16string GetStateObserverInitialState() const override {
    return std::u16string();
  }

  // ClipboardObserver:
  void OnClipboardDataChanged() override { PollClipboard(); }

 private:
  void PollClipboard() {
    ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
    clipboard->ReadText(ui::ClipboardBuffer::kCopyPaste,
                        /*data_dst=*/std::nullopt,
                        base::BindOnce(&ClipboardTextObserver::GotClipboard,
                                       weak_ptr_factory_.GetWeakPtr()));
  }

  void GotClipboard(std::u16string result) {
    OnStateObserverStateChanged(std::move(result));
  }

  base::WeakPtrFactory<ClipboardTextObserver> weak_ptr_factory_{this};
};

DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ClipboardTextObserver, kClipboardText);

// Counts `LocationBar::Observer::OnLocationBarFocusChanged()` notifications.
class RecordingLocationBarObserver : public LocationBar::Observer {
 public:
  // LocationBar::Observer:
  void OnLocationBarFocusChanged() override { ++focus_change_count_; }

  int focus_change_count() const { return focus_change_count_; }

 private:
  int focus_change_count_ = 0;
};

}  // namespace

class WebUIToolbarPixelInteractiveUiTest : public InteractiveBrowserTest {
 public:
  explicit WebUIToolbarPixelInteractiveUiTest(bool enable_glic_button = false)
      : enable_glic_button_(enable_glic_button) {
    // All features for Webium Production should be included here.
    // TODO(crbug.com/539786691): Re-enable kPrewarm once the feature is
    // compatible with the test.
    std::vector<base::test::FeatureRef> enabled_features = {
        features::kInitialWebUI,
        features::kWebUIReloadButton,
        features::kWebUISplitTabsButton,
        features::kWebUIBackForwardButton,
        features::kWebUIHomeButton,
        features::kWebUIPinnedToolbarActions,
        features::kWebUILocationBar,
        features::kWebUIAppMenuButton,
        features::kSkipIPCChannelPausingForNonGuests,
        features::kWebUIInProcessResourceLoadingV2};
    std::vector<base::test::FeatureRef> disabled_features = {
        features::kPrewarm};
    if (enable_glic_button_) {
      enabled_features.push_back(features::kWebUIGlicButton);
      enabled_features.push_back(features::kGlic);
      enabled_features.push_back(features::kGlicHorizontalTabToolbarButton);
#if BUILDFLAG(IS_CHROMEOS)
      enabled_features.push_back(chromeos::features::kFeatureManagementGlic);
#endif
    } else {
      disabled_features.push_back(features::kWebUIGlicButton);
      disabled_features.push_back(features::kGlic);
      disabled_features.push_back(features::kGlicHorizontalTabToolbarButton);
#if BUILDFLAG(IS_CHROMEOS)
      disabled_features.push_back(chromeos::features::kFeatureManagementGlic);
#endif
    }
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InteractiveBrowserTest::SetUpCommandLine(command_line);
    if (enable_glic_button_) {
      command_line->AppendSwitch(::switches::kGlicDev);
    }
  }

  void SetUp() override {
    EnablePixelOutput();
    InteractiveBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    // Force the color mode to light to avoid flakiness.
    ThemeServiceFactory::GetForProfile(browser()->GetProfile())
        ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kLight);
  }

  void BasicPixelTest(BrowserWindowInterface* browser,
                      const std::string& screenshot_name) {
    ui::TrackedElement* element = nullptr;
    WebUIToolbarWebView* webui_toolbar_view = nullptr;
    views::WebView* web_view = nullptr;
    ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                       &webui_toolbar_view, &web_view,
                                       browser));

    // Force the physical mouse cursor off the toolbar and into the center of
    // the main web page. We do this at the very beginning of the test to ensure
    // any CSS hover fade-out transitions have time to finish while the WebUI
    // finishes loading during `WaitForLoadStop`.
    BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
    gfx::Point safe_page_center =
        browser_view->GetContentsView()->GetBoundsInScreen().CenterPoint();
    ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(safe_page_center));

    // Wait for the WebContents to finish loading before checking `IsLoading()`,
    // in case a load is triggered, which can happen whenever
    // `WebUIToolbarWebView::AddedToWidget()` is called if WebUI is not
    // initialized.
    ASSERT_TRUE(content::WaitForLoadStop(web_view->GetWebContents()));

    // Assert that WebContents is not loading, as it affects the state of the
    // reload button.
    ASSERT_FALSE(web_view->GetWebContents()->IsLoading());
    if (enable_glic_button_) {
      ASSERT_TRUE(
          WaitForButtonVisible(web_view->GetWebContents(), "#glic-button"));
    } else {
      ASSERT_TRUE(
          WaitForButtonHidden(web_view->GetWebContents(), "#glic-button"));
    }
    content::WaitForCopyableViewInWebContents(web_view->GetWebContents());
    // The WebView should be using the light color mode for regular windows,
    // and dark color mode for incognito windows.
    ASSERT_EQ(web_view->GetWidget()->GetColorMode(),
              browser->GetProfile()->IsIncognitoProfile()
                  ? ui::ColorProviderKey::ColorMode::kDark
                  : ui::ColorProviderKey::ColorMode::kLight);

    // Pixel test
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(
            switches::kVerifyPixels)) {
      views::ViewSkiaGoldPixelDiff pixel_diff(
          "WebUIToolbarPixelInteractiveUiTest");
      EXPECT_TRUE(pixel_diff.CompareViewScreenshot(screenshot_name,
                                                   webui_toolbar_view));
    }
  }

 private:
  const bool enable_glic_button_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarPixelInteractiveUiTest, Basic) {
  BasicPixelTest(browser(), "Basic");
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarPixelInteractiveUiTest, IncognitoBasic) {
  BasicPixelTest(CreateIncognitoBrowser(), "IncognitoBasic");
}

class WebUIToolbarGlicPixelInteractiveUiTest
    : public WebUIToolbarPixelInteractiveUiTest {
 public:
  WebUIToolbarGlicPixelInteractiveUiTest()
      : WebUIToolbarPixelInteractiveUiTest(/*enable_glic_button=*/true) {}
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarGlicPixelInteractiveUiTest,
                       BasicWithGlicButton) {
  BasicPixelTest(browser(), "BasicWithGlicButton");
}

// Tests for the old a new toolbar buttons. These tests unfortunately cannot
// exactly test behavior, since some behaviors depend on time passing, and
// browser tests can't mock out time, and because the WebUI logic is handled in
// a renderer, and so updated to/from the WebUI toolbar are always asynchronous.
class WebUIToolbarViewsInteractiveUiTest
    : public WebUIAndViewsToolbarInteractiveUiTestBase,
      public testing::WithParamInterface<bool> {
 public:
  WebUIToolbarViewsInteractiveUiTest() {
    if (IsWebUIReloadButtonEnabled()) {
      // While the WebUI back and forward buttons are not currently tested by
      // these tests, they are needed to provide a spot on the toolbar for the
      // mouse to hover over that's not the reload button. See
      // MoveMouseOffOfReloadButton() for details.
      feature_list_.InitWithFeatures(
          {features::kInitialWebUI, features::kWebUIReloadButton,
#if BUILDFLAG(IS_MAC)
           // While it's not wrong to enable the WebUI back/forward button on
           // other platforms, it's currently only needed in these tests on Mac,
           // to work around a bug on that platform. See
           // MoveMouseOffOfReloadButton() for details.
           //
           // TODO(crbug.com/503006742): Remove this once the Mac bug if fixed,
           // or remove the above #if if we start testing the back/forward
           // button with these tests.
           features::kWebUIBackForwardButton,
#endif  // BUILDFLAG(IS_MAC)
           features::kSkipIPCChannelPausingForNonGuests,
           features::kWebUIInProcessResourceLoadingV2},
          {});
    } else {
      feature_list_.InitWithFeatures(
          {}, {features::kInitialWebUI, features::kWebUIReloadButton,
               features::kWebUIBackForwardButton,
               features::kSkipIPCChannelPausingForNonGuests,
               features::kWebUIInProcessResourceLoadingV2});
    }
  }

  ~WebUIToolbarViewsInteractiveUiTest() override {
    EXPECT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());
  }

  bool IsWebUIReloadButtonEnabled() const { return GetParam(); }

  void SetUpOnMainThread() override {
    WebUIAndViewsToolbarInteractiveUiTestBase::SetUpOnMainThread();

    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &WebUIToolbarViewsInteractiveUiTest::HandleDelayedRequest,
        base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());

    // Wait for the toolbar to load. Note that we can't wait for the widget to
    // become visible instead because the Widget will always be visible on Mac
    // OS.
    ASSERT_TRUE(base::test::RunUntil([browser = browser()]() {
      InitialWebUIManager* manager = InitialWebUIManager::From(browser);
      return !manager || !manager->IsInitialWebUIPending();
    }));
  }

  // Invoked by the EmbeddedTestServer on the test server thread whenever a
  // request is observed. If the request is for kDelayedPath, sets up an
  // on-demand response, and passes over the information needed to respond to
  // the request back to the main thread.
  std::unique_ptr<net::test_server::HttpResponse> HandleDelayedRequest(
      const net::test_server::HttpRequest& request) {
    if (request.GetURL().GetPath() != kDelayedPath) {
      return nullptr;
    }

    auto response = std::make_unique<OnDemandHttpResponse>();
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(
            &WebUIToolbarViewsInteractiveUiTest::OnDemandResponseCreated,
            base::Unretained(this),
            base::SequencedTaskRunner::GetCurrentDefault(),
            response->GetWeakPtr()));

    return response;
  }

  // Called on the main thread when the EmbeddedTestServer sees a request for
  // `kDelayedPath`. Adds `response` to a queue of observed requests for the
  // URL. SendDelayedResponse() can be used to respond to the requests in FIFO
  // order.
  void OnDemandResponseCreated(
      scoped_refptr<base::SequencedTaskRunner> test_server_task_runner,
      base::WeakPtr<OnDemandHttpResponse> response) {
    test_server_task_runner_ = std::move(test_server_task_runner);
    pending_responses_.push_back(std::move(response));
    if (waiting_on_response_loop_) {
      waiting_on_response_loop_->Quit();
    }
  }

  // Waits until a request for `kDelayedPath` is observed, if one hasn't been
  // observed already, and then sends a response.
  void SendDelayedResponse() {
    CHECK(!waiting_on_response_loop_);
    if (pending_responses_.empty()) {
      // Have to allow nestable tasks to use this within a RunTestSequence()
      // call.
      waiting_on_response_loop_ = std::make_unique<base::RunLoop>(
          base::RunLoop::Type::kNestableTasksAllowed);
      waiting_on_response_loop_->Run();
      waiting_on_response_loop_.reset();
    }
    CHECK(!pending_responses_.empty());
    OnDemandHttpResponse::TriggerResponse(test_server_task_runner_,
                                          pending_responses_.front());
    pending_responses_.erase(pending_responses_.begin(),
                             pending_responses_.begin() + 1);
  }

  // Step that calls SendDelayedResponse(). Better than using Do() inline,
  // because it sets a useful step description for debugging.
  StepBuilder DoSendDelayedResponse() {
    StepBuilder step = Do(
        base::BindOnce(&WebUIToolbarViewsInteractiveUiTest::SendDelayedResponse,
                       base::Unretained(this)));
    SetStepDescription(step, "DoSendDelayedResponse()");
    return step;
  }

  // Waits for a load to stop. If no load is running, assumes load has already
  // completed, and does nothing. That lack of waiting is the primary reason
  // this may be preferred over WaitForWebContentsNavigation(), though if it's
  // called too soon, it could theoretically return before the load has even
  // started, so use with care.
  StepBuilder DoWaitForLoadStop() {
    StepBuilder step = Do(base::BindOnce(
        [](BrowserWindowInterface* browser) {
          content::WaitForLoadStop(
              browser->GetTabStripModel()->GetActiveWebContents());
        },
        base::Unretained(browser())));
    SetStepDescription(step, "DoWaitForLoadStop()");
    return step;
  }

  // Returns a URL that will hang until SendDelayedResponse() is invoked.
  GURL DelayedUrl() const {
    return embedded_test_server()->GetURL(kDelayedPath);
  }

  // Called at the start of reload button tests. Instruments the initial tab and
  // moves the mouse off of the reload button. See MoveMouseOffOfReloadButton()
  // for why it's a good idea to move the cursor off of the toolbar at the start
  // of reload button tests.
  MultiStep SetUpReloadButtonTest() {
    return Steps(InstrumentToolbar(), MoveMouseOffOfReloadButton(),
                 WaitForReloadButtonReady());
  }

  // Waits for the specified amount of time.
  StepBuilder DoWaitForTime(base::TimeDelta delay) {
    StepBuilder step = Do(base::BindOnce(
        [](base::TimeDelta delay) {
          // Have to allow nestable tasks to use this within a
          // RunTestSequence() call.
          base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
          base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
              FROM_HERE, run_loop.QuitClosure(), delay);
          run_loop.Run();
        },
        delay));
    SetStepDescription(step, "DoWaitForTime()");
    return step;
  }

  // Sets the double click interval for the reload button. May only be called
  // after InstrumentReloadButton() has been invoked.
  MultiStep SetReloadButtonDoubleClickInterval(
      base::TimeDelta double_click_interval) {
    if (IsWebUIReloadButtonEnabled()) {
      return Steps(
          Do(base::BindOnce(
              [](WebUIReloadControl* reload_control,
                 base::TimeDelta double_click_interval) {
                reload_control->SetDoubleClickIntervalForTesting(
                    double_click_interval);
              },
              base::Unretained(&GetWebUIReloadButton()),
              double_click_interval)),
          // Wait for the updated state to reach Javascript. Since mouse
          // messages are handled by JS directly, there's a chance of any
          // subsequent click event making it to the renderer before the new
          // interval, otherwise. Use milliseconds to avoid overflow, since
          // base::Values can only hold 32-bit ints.
          WaitForJsResultAt(
              WebUIToolbarId(), WebUIReloadButtonDeepQuery(),
              R"(el => Number(el.state.doubleClickInterval.microseconds)/1000)",
              static_cast<int>(double_click_interval.InMilliseconds())));

    } else {
      return Steps(Do(base::BindOnce(
          [](ReloadButton* reload_button,
             base::TimeDelta double_click_interval) {
            reload_button->set_double_click_timer_delay_for_testing(
                double_click_interval);
          },
          base::Unretained(&GetNonWebUIReloadButton()),
          double_click_interval)));
    }
  }

  // Sets the mode switch interval for the reload button. May only be called
  // after InstrumentReloadButton() has been invoked.
  StepBuilder SetModeSwitchInterval(base::TimeDelta mode_switch_interval) {
    StepBuilder step;
    if (IsWebUIReloadButtonEnabled()) {
      // The WebUI reload button mode switch timer is handled entirely in
      // Javascript, so have to call into Javascript to set its duration.
      step = CheckJsResultAt(
          WebUIToolbarId(), WebUIReloadButtonDeepQuery(),
          content::JsReplace(
              R"(el => el.modeSwitchIntervalMs = $1)",
              static_cast<int>(mode_switch_interval.InMilliseconds())),
          static_cast<int>(mode_switch_interval.InMilliseconds()));
    } else {
      step = Do(base::BindOnce(
          [](ReloadButton* reload_button,
             base::TimeDelta mode_switch_interval) {
            reload_button->set_mode_switch_timer_delay_for_testing(
                mode_switch_interval);
          },
          base::Unretained(&GetNonWebUIReloadButton()), mode_switch_interval));
    }
    SetStepDescription(step, "SetModeSwitchInterval()");
    return step;
  }

  // Checks that the reload button's mode is currently `expected_mode` and not
  // disabled.
  StepBuilder ExpectReloadButtonMode(ReloadControl::Mode expected_mode) {
    if (IsWebUIReloadButtonEnabled()) {
      return CheckJsResultAt(
          WebUIToolbarId(), WebUIReloadButtonDeepQuery(),
          content::JsReplace(R"(el => (el.showStopIcon == $1 && !el.disabled))",
                             expected_mode == ReloadControl::Mode::kStop),
          true);
    } else {
      return Do(base::BindOnce(
          [](ReloadButton* reload_button, ReloadButton::Mode expected_mode) {
            EXPECT_EQ(reload_button->GetVisibleMode(), expected_mode);
            EXPECT_TRUE(reload_button->GetEnabled());
          },
          base::Unretained(&GetNonWebUIReloadButton()), expected_mode));
    }
  }

  // Checks that the reload button is currently displaying the stop button and
  // is disabled.
  StepBuilder ExpectReloadButtonStopModeAndDisabled() {
    StepBuilder step;
    if (IsWebUIReloadButtonEnabled()) {
      step = CheckJsResultAt(WebUIToolbarId(), WebUIReloadButtonDeepQuery(),
                             R"(el => (el.showStopIcon && el.disabled))", true);
    } else {
      step = Do(base::BindOnce(
          [](ReloadButton* reload_button) {
            EXPECT_EQ(reload_button->GetVisibleMode(),
                      ReloadControl::Mode::kStop);
            EXPECT_FALSE(reload_button->GetEnabled());
          },
          base::Unretained(&GetNonWebUIReloadButton())));
    }
    SetStepDescription(step, "SetModeSwitchInterval()");
    return step;
  }

  // Navigates to DelayedUrl() and triggers a response, waiting for the
  // navigation to complete. Can't use ui_test_utils::NavigateToURL() because
  // that starts the navigation and blocks until it completes, not letting us
  // call SendDelayedResponse() in the middle of the navigation.
  StepBuilder DoNavigateToDelayedUrl() {
    StepBuilder step = Do(base::BindOnce(
        [](WebUIToolbarViewsInteractiveUiTest* test) {
          NavigateParams params(test->browser(), test->DelayedUrl(),
                                ui::PAGE_TRANSITION_LINK);
          Navigate(&params);
          test->SendDelayedResponse();
          EXPECT_TRUE(
              content::WaitForLoadStop(params.navigated_or_inserted_contents));
        },
        base::Unretained(this)));
    SetStepDescription(step, "DoNavigateToDelayedUrl()");
    return step;
  }

  // Triggers a reload without a button press. For the purposes of these tests,
  // the important thing is that it's a load not triggered by clicking on the
  // reload button.
  StepBuilder DoStartReloadWithoutClick() {
    StepBuilder step = Do(base::BindOnce(
        [](BrowserWindowInterface* browser) {
          browser->GetTabStripModel()
              ->GetActiveWebContents()
              ->GetController()
              .Reload(content::ReloadType::NORMAL, /*check_for_repost=*/false);
        },
        base::Unretained(browser())));
    SetStepDescription(step, "DoStartReloadWithoutClick()");
    return step;
  }

  void SetStepDescription(StepBuilder& step, std::string_view description) {
    int count = ++step_with_description_counts_[std::string(description)];
    step.SetDescription(base::StringPrintf("%s, call %i", description, count));
  }

 private:
  static constexpr std::string_view kDelayedPath = "/delayed";

  // Number of steps with a particular description. Helps in debugging when
  // there are multiple identical steps, which is not uncommon in these tests.
  std::map<std::string, int> step_with_description_counts_;

  base::test::ScopedFeatureList feature_list_;

  scoped_refptr<base::SequencedTaskRunner> test_server_task_runner_;

  std::unique_ptr<base::RunLoop> waiting_on_response_loop_;
  std::vector<base::WeakPtr<OnDemandHttpResponse>> pending_responses_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         WebUIToolbarViewsInteractiveUiTest,
                         testing::Bool());

// Test that the reload button exists, and clicking on it will cause the page
// to be reloaded.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest, ReloadButton) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(SetUpReloadButtonTest(), NavigateWebContents(TabId(), url),
                  WaitForReloadButtonReady(), MoveMouseOverReloadButton(),
                  ClickMouse(), WaitForWebContentsNavigation(TabId(), url));

  EXPECT_EQ(observer.num_started_navigations(), 2u);
  EXPECT_EQ(observer.num_finished_navigations(), 2u);
  EXPECT_EQ(observer.num_committed_navigations(), 2u);
}

// Test that multiple reload clicks while in the double-click period, before a
// page has finished loading (or even committed) are ignored. Simulates a
// bunch of clicks at once, then pauses briefly, and then simulates more. Also
// checks that only the reload button is shown during this process, as it only
// changes after the reload interval has passed.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonMultipleClicksBeforeLoadStopIgnored) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  // Simulate having shift pressed for some of the loads, which should not make
  // a difference to the logic under test.
  RunTestSequence(
      SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
      // Set the double click interval to be long enough to avoid any chance of
      // it passing during the test.
      SetReloadButtonDoubleClickInterval(base::Hours(1)),
      WaitForReloadButtonReady(), MoveMouseOverReloadButton(),
      ExpectReloadButtonMode(ReloadControl::Mode::kReload), ClickMouse(),
      ClickMouse(ui_controls::LEFT, /*release=*/true, ui_controls::kShift),
      ClickMouse(), ExpectReloadButtonMode(ReloadControl::Mode::kReload),
      DoWaitForTime(base::Milliseconds(100)),
      ExpectReloadButtonMode(ReloadControl::Mode::kReload),
      ClickMouse(ui_controls::LEFT, /*release=*/true, ui_controls::kShift),
      ClickMouse(),
      ClickMouse(ui_controls::LEFT, /*release=*/true, ui_controls::kShift),
      ExpectReloadButtonMode(ReloadControl::Mode::kReload),
      DoSendDelayedResponse(), DoWaitForLoadStop(),
      ExpectReloadButtonMode(ReloadControl::Mode::kReload));

  EXPECT_EQ(observer.num_started_navigations(), 2u);
  EXPECT_EQ(observer.num_finished_navigations(), 2u);
  EXPECT_EQ(observer.num_committed_navigations(), 2u);
}

// Test that the load completing cancels the double-click cooldown timer, and
// allows the reload button to be pressed again.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonMultipleClicksAfterLoadStopIgnored) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  // Simulate having shift pressed for some of the loads, which should not make
  // a difference to the logic under test.
  RunTestSequence(SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
                  // Set the double click interval to be long enough to avoid
                  // any chance of it passing during the test.
                  SetReloadButtonDoubleClickInterval(base::Hours(1)),
                  WaitForReloadButtonReady(), MoveMouseOverReloadButton(),
                  ClickMouse(), DoSendDelayedResponse(), DoWaitForLoadStop(),
                  // The stop button should never be shown.
                  ExpectReloadButtonMode(ReloadControl::Mode::kReload),
                  // Wait until the reload timer has stopped, and click it
                  // again, which should trigger a new load.
                  WaitForReloadButtonReady(), ClickMouse(),
                  DoSendDelayedResponse(), DoWaitForLoadStop());

  EXPECT_EQ(observer.num_started_navigations(), 3u);
  EXPECT_EQ(observer.num_finished_navigations(), 3u);
  EXPECT_EQ(observer.num_committed_navigations(), 3u);
}

// Make sure the reload button can eventually be clicked again.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonClickAgainAfterReloadInterval) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(
      SetUpReloadButtonTest(), NavigateWebContents(TabId(), url),
      // Set a short double click interval.
      SetReloadButtonDoubleClickInterval(base::Milliseconds(100)),
      WaitForReloadButtonReady(), MoveMouseOverReloadButton(), ClickMouse(),
      WaitForWebContentsNavigation(TabId(), url),
      // Make sure the reload button is ready before trying to load again, to
      // avoid any races. This is not able to check that the exact interval is
      // respected, unfortunately. Also note that this waits until the icon is
      // no longer disabled, as may happen on commit if the cursor is hovering
      // over the button.
      WaitForReloadButtonReady(), ClickMouse(),
      WaitForWebContentsNavigation(TabId(), url));

  EXPECT_EQ(observer.num_started_navigations(), 3u);
  EXPECT_EQ(observer.num_finished_navigations(), 3u);
  EXPECT_EQ(observer.num_committed_navigations(), 3u);
}

// Make sure the reload button can eventually be clicked again. This test
// waits through the reload button being disabled. It uses the delayed URL, to
// avoid raciness around when the reload icon switches to the stop icon.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonClickAgainAfterReloadInterval2) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
                  // Set a short double click interval.
                  SetReloadButtonDoubleClickInterval(base::Milliseconds(100)),
                  WaitForReloadButtonReady(), MoveMouseOverReloadButton(),
                  ClickMouse(), WaitForReloadButtonStopIcon(),
                  DoSendDelayedResponse(), DoWaitForLoadStop(),
                  // Make sure the reload button is ready before trying to
                  // load again, to avoid any races. This is not able to check
                  // that the exact interval is respected, unfortunately.
                  WaitForReloadButtonReady(), ClickMouse(),
                  DoSendDelayedResponse(), DoWaitForLoadStop());

  EXPECT_EQ(observer.num_started_navigations(), 3u);
  EXPECT_EQ(observer.num_finished_navigations(), 3u);
  EXPECT_EQ(observer.num_committed_navigations(), 3u);
}

// Test that creating a new tab resets the interval required between pressing
// the reload button, which is pressed when the new tab is focused.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonNewTabResetsReloadInterval) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      SetUpReloadButtonTest(), NavigateWebContents(TabId(), url),
      // Set the double click interval to be long enough to avoid any chance of
      // it passing during the test.
      SetReloadButtonDoubleClickInterval(base::Hours(1)),
      WaitForReloadButtonReady(), MoveMouseOverReloadButton(),
      // Click reload button for initial tab, and wait for navigation to
      // start. Waiting for navigation start prevents racily creating a new
      // tab before navigating the old one starts.
      ClickMouse(), WaitForWebContentsNavigation(TabId(), url),
      MoveMouseOffOfReloadButton(),
      // Move mouse off of the reload button to avoid the reload button
      // potentially becoming disabled on load complete for the initial load
      // of the new tab.
      AddInstrumentedTab(kTab2Id, url),
      // Wait for the reload button to be updated to reflect the completed
      // navigation.
      WaitForReloadButtonReady(),
      // Press reload button for the new tab, and wait for it to complete.
      MoveMouseOverReloadButton(), ClickMouse(),
      WaitForWebContentsNavigation(kTab2Id, url));
}

// Test that switching to a new tab resets the interval required between
// pressing the reload button, which is pressed when the new tab is focused.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonSwitchingTabResetsReloadInterval) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(
      SetUpReloadButtonTest(), NavigateWebContents(TabId(), url),
      // Set the double click interval to be long enough to avoid any chance of
      // it passing during the test.
      SetReloadButtonDoubleClickInterval(base::Hours(1)),
      AddInstrumentedTab(kTab2Id, url),
      // Wait for the reload button to be updated to reflect the completed
      // navigation.
      WaitForReloadButtonReady(),
      // Press reload button for the new tab, and wait for it to complete.
      MoveMouseOverReloadButton(), ClickMouse(),
      WaitForWebContentsNavigation(kTab2Id, url),
      // Switch back to the original tab, and press the reload button again.
      // The double-click delay should not apply, due to the tab switch.
      SelectTab(kTabStripElementId, 0), WaitForReloadButtonReady(),
      ClickMouse(), WaitForWebContentsNavigation(TabId(), url));

  EXPECT_EQ(observer.num_started_navigations(), 2u);
  EXPECT_EQ(observer.num_finished_navigations(), 2u);
  EXPECT_EQ(observer.num_committed_navigations(), 2u);
}

// Test how the reload button changes when the mouse never hovers over the icon
// when a reload is triggered by some other mechanism.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonNotClickedMouseNeverOverButton) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(
      SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
      SetReloadButtonDoubleClickInterval(base::Hours(1)),
      SetModeSwitchInterval(base::Hours(1)), WaitForReloadButtonReady(),
      // Trigger a reload without the mouse.
      DoStartReloadWithoutClick(),
      // We should soon start showing the stop icon, and should
      // continue showing it until the page finishes loading.
      WaitForReloadButtonStopIcon(), DoWaitForTime(base::Milliseconds(100)),
      WaitForReloadButtonStopIcon(),
      // Complete the request.
      DoSendDelayedResponse(), DoWaitForLoadStop(),
      // Once the request completes, we should start showing the
      // reload button again.
      WaitForReloadButtonReady());

  EXPECT_EQ(observer.num_started_navigations(), 2u);
  EXPECT_EQ(observer.num_finished_navigations(), 2u);
  EXPECT_EQ(observer.num_committed_navigations(), 2u);
}

// Test how the reload button changes when the mouse hovers over the icon when a
// reload is triggered by some other mechanism. This test uses a long mode
// switch interval, so checks that the button is disabled, as expected.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonNotClickedMouseHoverOverButton1) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(
      SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
      SetReloadButtonDoubleClickInterval(base::Hours(1)),
      SetModeSwitchInterval(base::Hours(1)), WaitForReloadButtonReady(),
      MoveMouseOverReloadButton(),
      // Trigger a reload without the mouse.
      DoStartReloadWithoutClick(),
      // We should soon start showing the stop icon, and should show it until
      // the load completes.
      WaitForReloadButtonStopIcon(), DoWaitForTime(base::Milliseconds(100)),
      ExpectReloadButtonMode(ReloadControl::Mode::kStop),
      // Complete the request.
      DoSendDelayedResponse(), DoWaitForLoadStop(),
      // Once the request completes, we should continue showing the stop
      // button, but it should be disabled. Check that clicking the button does
      // nothing.
      WaitForReloadButtonDisabledStopIcon(), ClickMouse(),
      // Wait to make sure the ClickMouse call didn't trigger a load.
      DoWaitForTime(base::Milliseconds(100)),
      // Button should still be disabled.
      ExpectReloadButtonStopModeAndDisabled());

  EXPECT_EQ(observer.num_started_navigations(), 2u);
  EXPECT_EQ(observer.num_finished_navigations(), 2u);
  EXPECT_EQ(observer.num_committed_navigations(), 2u);
}

// Test how the reload button changes when the mouse hovers over the icon when a
// reload is triggered by some other mechanism. This test uses a short mode
// switch interval, and checks that after the button is re-enabled, clicking on
// it works.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonNotClickedMouseHoverOverButton2) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(
      SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
      SetReloadButtonDoubleClickInterval(base::Hours(1)),
      SetModeSwitchInterval(base::Milliseconds(100)),
      WaitForReloadButtonReady(), MoveMouseOverReloadButton(),
      // Trigger a reload without the mouse.
      DoStartReloadWithoutClick(),
      // We should soon start showing the stop icon, and should show it until
      // the load completes.
      WaitForReloadButtonStopIcon(), DoWaitForTime(base::Milliseconds(100)),
      ExpectReloadButtonMode(ReloadControl::Mode::kStop),
      // Complete the request.
      DoSendDelayedResponse(), DoWaitForLoadStop(),
      // Once the request completes, the button should be temporarily disabled.
      // Rather than try to observe it when it's disabled (which could be racy),
      // wait for it to be enabled.
      WaitForReloadButtonReady(),
      // Trigger a reload by pressing the button, and make sure it works.
      ClickMouse(), DoSendDelayedResponse(), DoWaitForLoadStop());

  EXPECT_EQ(observer.num_started_navigations(), 3u);
  EXPECT_EQ(observer.num_finished_navigations(), 3u);
  EXPECT_EQ(observer.num_committed_navigations(), 3u);
}

// Test how the reload button changes when the mouse is clicked to trigger a
// reload, but the cursor is moved off of the button before the load completes.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonIconMouseMovedOffOfButton) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(
      SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
      // This interval will be run into, though the test uses
      // WaitForReloadButtonStopIcon() to wait for it to pass, rather than
      // trying to observe this state, to avoid any races.
      SetReloadButtonDoubleClickInterval(base::Milliseconds(100)),
      // This interval should never be appled in this test, since the cursor is
      // moved off the button before the load completes.
      SetModeSwitchInterval(base::Hours(1)),
      // Trigger a reload with the mouse.
      WaitForReloadButtonReady(), MoveMouseOverReloadButton(), ClickMouse(),
      // We should show the stop icon once the double-click interval passes.
      // Can't really check the interval in this test, since time is not mocked
      // out.
      WaitForReloadButtonStopIcon(), DoWaitForTime(base::Milliseconds(100)),
      WaitForReloadButtonStopIcon(),
      // Move mouse off the reload button before the load completes. As a
      // result, the button should never be disabled.
      MoveMouseOffOfReloadButton(),
      // Complete the request.
      DoSendDelayedResponse(), DoWaitForLoadStop(),
      // Once the request completes, we should start showing the reload button
      // again.
      WaitForReloadButtonReady());

  EXPECT_EQ(observer.num_started_navigations(), 2u);
  EXPECT_EQ(observer.num_finished_navigations(), 2u);
  EXPECT_EQ(observer.num_committed_navigations(), 2u);
}

// Test that the stop icon is shown when the cursor hovers over the reload
// button after clicking on it. This test uses a long mode switch interval, and
// checks that the button is disabled on load complete.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonClickedMouseHoverOverButton1) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(
      SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
      SetReloadButtonDoubleClickInterval(base::Milliseconds(100)),
      SetModeSwitchInterval(base::Hours(1)),
      // Click the mouse while it's over the reload button, which should trigger
      // a reload.
      WaitForReloadButtonReady(), MoveMouseOverReloadButton(), ClickMouse(),
      // We should soon start showing the stop icon, and should show it until
      // the load completes.
      WaitForReloadButtonStopIcon(), DoWaitForTime(base::Milliseconds(100)),
      ExpectReloadButtonMode(ReloadControl::Mode::kStop),
      // Complete the request.
      DoSendDelayedResponse(), DoWaitForLoadStop(),
      // Once the request completes, we should continue showing the stop
      // button, but it should be disabled. Check that clicking the button does
      // nothing.
      WaitForReloadButtonDisabledStopIcon(), ClickMouse(),
      ClickMouse(ui_controls::LEFT, /*release=*/true, ui_controls::kShift),
      ClickMouse(), DoWaitForTime(base::Milliseconds(100)),
      ExpectReloadButtonStopModeAndDisabled(),
      ClickMouse(ui_controls::LEFT, /*release=*/true, ui_controls::kShift),
      ClickMouse(),
      ClickMouse(ui_controls::LEFT, /*release=*/true, ui_controls::kShift));

  EXPECT_EQ(observer.num_started_navigations(), 2u);
  EXPECT_EQ(observer.num_finished_navigations(), 2u);
  EXPECT_EQ(observer.num_committed_navigations(), 2u);
}

// Test that after showing the stop icon when the reload button is pressed, the
// reload button eventually starts showing the reload icon and is enabled. To
// avoid any races, this test does not check that the reload button is disabled,
// it just waits until it's enabled again before triggering another load.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonClickedMouseHoverOverButton2) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(
      SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
      SetReloadButtonDoubleClickInterval(base::Milliseconds(100)),
      SetModeSwitchInterval(base::Milliseconds(100)),
      // Click the mouse while it's over the reload button, which should trigger
      // a reload.
      WaitForReloadButtonReady(), MoveMouseOverReloadButton(), ClickMouse(),
      // We should soon start showing the stop icon, and should show it until
      // the load completes.
      WaitForReloadButtonStopIcon(), DoWaitForTime(base::Milliseconds(100)),
      ExpectReloadButtonMode(ReloadControl::Mode::kStop),
      // Complete the request.
      DoSendDelayedResponse(), DoWaitForLoadStop(),
      // Once the request completes, the button should be temporarily disabled.
      // Rather than try to observe it when it's disabled (which could be racy),
      // wait for it to be enabled.
      WaitForReloadButtonReady(),
      // Trigger a reload by pressing the button, and make sure it works.
      ClickMouse(), DoSendDelayedResponse(), DoWaitForLoadStop());

  EXPECT_EQ(observer.num_started_navigations(), 3u);
  EXPECT_EQ(observer.num_finished_navigations(), 3u);
  EXPECT_EQ(observer.num_committed_navigations(), 3u);
}

// Test that when the stop icon is pressed, after pressing the reload icon, that
// the load is stopped, and a disabled stop icon is never shown.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       ReloadButtonClickedThenStopClicked) {
  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(
      SetUpReloadButtonTest(), DoNavigateToDelayedUrl(),
      // The reload interval should be hit in this test, but not the mode switch
      // interval.
      SetReloadButtonDoubleClickInterval(base::Milliseconds(100)),
      SetModeSwitchInterval(base::Hours(1)),
      // Click the mouse while it's over the reload button, which should trigger
      // a reload.
      WaitForReloadButtonReady(), MoveMouseOverReloadButton(), ClickMouse(),
      // We should soon start showing the stop icon, and should show it until
      // the load completes.
      WaitForReloadButtonStopIcon(), DoWaitForTime(base::Milliseconds(100)),
      ExpectReloadButtonMode(ReloadControl::Mode::kStop),
      // Click the stop button, and wait for the load to stop.
      ClickMouse(), DoWaitForLoadStop(),
      // We should show an enabled reload button.
      WaitForReloadButtonReady(),
      // Try to send a delayed response to the request - this shouldn't do
      // anything other than remove the queued HttpResponse, so the next request
      // can be responded to.
      DoSendDelayedResponse(),
      // Trigger another reload by pressing the button, and make sure it works.
      ClickMouse(), DoSendDelayedResponse(), DoWaitForLoadStop());

  // The stop button press should have resulted in an uncommitted navigation.
  EXPECT_EQ(observer.num_started_navigations(), 3u);
  EXPECT_EQ(observer.num_finished_navigations(), 3u);
  EXPECT_EQ(observer.num_committed_navigations(), 2u);
}

// Test that hiding the toolbar WebContents (e.g. during browser close or when
// the toolbar is hidden) while a floating WebUI help bubble is showing
// immediately hides the anchor element, closing the bubble and running
// element-hidden callbacks (such as sequence abort or tutorial reset) that
// destroy the help bubble.
IN_PROC_BROWSER_TEST_P(WebUIToolbarViewsInteractiveUiTest,
                       CloseBrowserWithHelpBubbleShowing) {
  if (!IsWebUIReloadButtonEnabled()) {
    GTEST_SKIP() << "Test requires WebUI toolbar buttons enabled";
  }

  ui::TrackedElement* element = nullptr;
  RunTestSequence(
      SetUpReloadButtonTest(),
      InAnyContext(WaitForShow(kReloadButtonElementId)), Do([&]() {
        element =
            ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                kReloadButtonElementId);
        ASSERT_NE(nullptr, element);
        ASSERT_NE(nullptr, element->AsA<ui::TrackedElementWebUI>());
      }));

  user_education::HelpBubbleParams params;
  params.body_text = u"Test help bubble";
  auto* user_education_service =
      UserEducationServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  std::unique_ptr<user_education::HelpBubble> help_bubble =
      user_education_service->help_bubble_factory_registry().CreateHelpBubble(
          element, std::move(params));
  ASSERT_NE(nullptr, help_bubble);

  // Simulate TutorialService / InteractionSequence behavior: when element
  // hidden notification fires, destroy the help_bubble.
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddElementHiddenCallback(
          kReloadButtonElementId, element->context(),
          base::BindLambdaForTesting(
              [&](ui::TrackedElement*) { help_bubble.reset(); }));

  // Hide WebContents. Because floating help bubbles do not lock visibility on
  // `TrackedElementWebUI`, hiding the toolbar's WebContents immediately fires
  // `ElementTracker::NotifyElementHidden`, closing the bubble and invoking the
  // callback above to destroy `help_bubble` without crashing.
  auto* webui_element = element->AsA<ui::TrackedElementWebUI>();
  webui_element->handler()->OnVisibilityChanged(content::Visibility::HIDDEN);

  EXPECT_EQ(nullptr, help_bubble);
}

#if BUILDFLAG(IS_MAC)
// Regression test for the GlassFrame click-through bug: NSGlassEffectView
// was intercepting clicks on the WebUI reload button.
class WebUIToolbarGlassFrameInteractiveUiTest
    : public WebUIToolbarViewsInteractiveUiTest {
 public:
  WebUIToolbarGlassFrameInteractiveUiTest() {
    additional_features_.InitAndEnableFeature(features::kGlassFrame);
  }

  void SetUp() override {
    if (!features::IsGlassFrameEnabled()) {
      GTEST_SKIP() << "GlassFrame requires macOS 26.0+";
    }
    WebUIToolbarViewsInteractiveUiTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList additional_features_;
};

// Only the WebUI reload button path is affected.
INSTANTIATE_TEST_SUITE_P(All,
                         WebUIToolbarGlassFrameInteractiveUiTest,
                         testing::Values(true));

IN_PROC_BROWSER_TEST_P(WebUIToolbarGlassFrameInteractiveUiTest, ReloadButton) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  ReloadButtonTestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  RunTestSequence(SetUpReloadButtonTest(), NavigateWebContents(TabId(), url),
                  WaitForReloadButtonReady(), MoveMouseOverReloadButton(),
                  ClickMouse(), WaitForWebContentsNavigation(TabId(), url));

  EXPECT_EQ(observer.num_started_navigations(), 2u);
  EXPECT_EQ(observer.num_finished_navigations(), 2u);
  EXPECT_EQ(observer.num_committed_navigations(), 2u);
}
#endif  // BUILDFLAG(IS_MAC)

#if defined(USE_AURA)
class TestDragDropClient : public aura::client::DragDropClient,
                           public aura::WindowObserver {
 public:
  explicit TestDragDropClient(aura::Window* root_window)
      : root_window_(root_window) {
    if (root_window_) {
      root_window_->AddObserver(this);
      client_ = aura::client::GetDragDropClient(root_window_);
      aura::client::SetDragDropClient(root_window_, this);
    }
  }
  ~TestDragDropClient() override {
    if (root_window_) {
      root_window_->RemoveObserver(this);
      for (auto& observer : observers_) {
        observer.OnDragDropClientDestroying();
      }
      aura::client::SetDragDropClient(root_window_, client_);
    }
  }

  void OnWindowDestroying(aura::Window* window) override {
    if (window == root_window_) {
      root_window_->RemoveObserver(this);
      root_window_ = nullptr;
    }
  }

  // aura::client::DragDropClient:
  ui::mojom::DragOperation StartDragAndDrop(
      std::unique_ptr<ui::OSExchangeData> data,
      aura::Window* root_window,
      aura::Window* source_window,
      const gfx::Point& screen_location,
      int allowed_operations,
      ui::mojom::DragEventSource source) override {
    drag_triggered_ = true;
    allowed_operations_ = allowed_operations;
    auto urls =
        data->GetURLs(ui::FilenameToURLPolicy::DO_NOT_CONVERT_FILENAMES);
    if (!urls.empty()) {
      dragged_url_ = urls[0].url;
      dragged_title_ = urls[0].title;
    }
    std::optional<std::u16string> text = data->GetString();
    if (text) {
      dragged_text_ = *text;
    }
    // Record which kinds of data the drag carries, so tests can check that the
    // OS receives exactly the expected formats and nothing extra.
    dragged_formats_ = 0;
    if (data->HasString()) {
      dragged_formats_ |= ui::OSExchangeData::STRING;
    }
    if (data->HasURL(ui::FilenameToURLPolicy::DO_NOT_CONVERT_FILENAMES)) {
      dragged_formats_ |= ui::OSExchangeData::URL;
    }
    if (data->HasFile()) {
      dragged_formats_ |= ui::OSExchangeData::FILE_NAME;
    }
    if (data->HasCustomFormat(
            ui::ClipboardFormatType::DataTransferCustomType())) {
      dragged_formats_ |= ui::OSExchangeData::PICKLED_DATA;
    }
    if (data->HasFileContents()) {
      dragged_formats_ |= ui::OSExchangeData::FILE_CONTENTS;
    }
    if (data->HasHtml()) {
      dragged_formats_ |= ui::OSExchangeData::HTML;
    }
    for (auto& observer : observers_) {
      observer.OnDragStarted();
    }
    if (drop_callback_) {
      std::move(drop_callback_).Run(*data);
    }
    // A real drop target can only pick an operation that the source allowed.
    // `ui::mojom::DragOperation` values match the `ui::DragDropTypes` bits.
    reported_drop_result_ =
        (static_cast<int>(drop_result_) & allowed_operations)
            ? drop_result_
            : ui::mojom::DragOperation::kNone;
    return reported_drop_result_;
  }
  void DragCancel() override {}
  bool IsDragDropInProgress() override { return false; }
  void AddObserver(aura::client::DragDropClientObserver* observer) override {
    observers_.AddObserver(observer);
    if (drag_triggered_) {
      observer->OnDragStarted();
    }
  }
  void RemoveObserver(aura::client::DragDropClientObserver* observer) override {
    observers_.RemoveObserver(observer);
  }
#if BUILDFLAG(IS_LINUX)
  void UpdateDragImage(const gfx::ImageSkia& image,
                       const gfx::Vector2d& offset) override {}
#endif  // BUILDFLAG(IS_LINUX)

  bool drag_triggered() const { return drag_triggered_; }
  const GURL& dragged_url() const { return dragged_url_; }
  const std::u16string& dragged_title() const { return dragged_title_; }
  const std::u16string& dragged_text() const { return dragged_text_; }
  // Bitmask of `ui::OSExchangeData::Format` values carried by the drag.
  int dragged_formats() const { return dragged_formats_; }
  int allowed_operations() const { return allowed_operations_; }
  ui::mojom::DragOperation reported_drop_result() const {
    return reported_drop_result_;
  }

  // Sets the operation that the simulated drop target picks when the drag
  // ends.
  void set_drop_result(ui::mojom::DragOperation drop_result) {
    drop_result_ = drop_result;
  }

  // Sets a callback run with the drag data while the drag is in progress, like
  // the platform does while it delivers the drag to a drop target.
  void set_drop_callback(
      base::OnceCallback<void(const ui::OSExchangeData&)> drop_callback) {
    drop_callback_ = std::move(drop_callback);
  }

 private:
  bool drag_triggered_ = false;
  base::OnceCallback<void(const ui::OSExchangeData&)> drop_callback_;
  GURL dragged_url_;
  std::u16string dragged_title_;
  std::u16string dragged_text_;
  int dragged_formats_ = 0;
  int allowed_operations_ = ui::DragDropTypes::DRAG_NONE;
  ui::mojom::DragOperation drop_result_ = ui::mojom::DragOperation::kNone;
  ui::mojom::DragOperation reported_drop_result_ =
      ui::mojom::DragOperation::kNone;
  raw_ptr<aura::Window> root_window_;
  raw_ptr<aura::client::DragDropClient> client_;
  base::ObserverList<aura::client::DragDropClientObserver>::Unchecked
      observers_;
};
#endif  // defined(USE_AURA)

class WebUIToolbarViewsLocationBarInteractiveUiTest
    : public WebUIAndViewsToolbarInteractiveUiTestBase {
 public:
  WebUIToolbarViewsLocationBarInteractiveUiTest() {
    // TODO(crbug.com/539786691): Re-enable kPrewarm once the feature is
    // compatible with the test.
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIBackForwardButton,
         features::kWebUIReloadButton, features::kWebUIHomeButton,
         features::kWebUISplitTabsButton, features::kWebUILocationBar},
        {features::kPrewarm});
  }

  ~WebUIToolbarViewsLocationBarInteractiveUiTest() override = default;

  void SetUpOnMainThread() override {
    WebUIAndViewsToolbarInteractiveUiTestBase::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());

    // Wait for the toolbar to load.
    ASSERT_TRUE(base::test::RunUntil([browser = browser()]() {
      InitialWebUIManager* manager = InitialWebUIManager::From(browser);
      return !manager || !manager->IsInitialWebUIPending();
    }));
  }

 protected:
  const WebContentsInteractionTestUtil::DeepQuery kLocationIconDeepQuery = {
      "toolbar-app", "#location-bar", "location-icon"};
  const WebContentsInteractionTestUtil::DeepQuery kOmniboxDeepQuery = {
      "toolbar-app", "#location-bar", "#omnibox"};
  const WebContentsInteractionTestUtil::DeepQuery kTextInputDeepQuery = {
      "toolbar-app", "#location-bar", "#omnibox", "#textInput", "#input"};
  const WebContentsInteractionTestUtil::DeepQuery kTextSpanDeepQuery = {
      "toolbar-app", "#location-bar", "#omnibox", "#textContainer", "span"};

  enum class kClipboardOp {
    kCopy,
    kCut,
  };

  MultiStep RunClipboardSetTest(kClipboardOp op,
                                const GURL& initial_url,
                                const std::string& wait_value_sub,
                                const std::string& select_js,
                                const std::string& wait_copy_text_js,
                                const std::u16string& expected_clipboard_text) {
    ui::Accelerator accelerator;
    EXPECT_TRUE(
        AcceleratorProviderForBrowser(browser())->GetAcceleratorForCommandId(
            op == kClipboardOp::kCopy ? IDC_COPY : IDC_CUT, &accelerator));
    return Steps(
        WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
        WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                          base::StringPrintf("el => el.value.includes('%s')",
                                             wait_value_sub.c_str())),
        FocusWebContents(WebUIToolbarId()),
        ExecuteJsAt(WebUIToolbarId(), kTextInputDeepQuery, select_js),
        WaitForJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                          wait_copy_text_js),
        // Note: earlier version used execCommand, but that causes issues
        // the impl uses execCommand, too, and it complains about re-entry.
        // Observe state before sending accelerator so the monitor observer is
        // ready before the clipboard data changes.
        ObserveState(kClipboardText,
                     []() { return ui::ClipboardMonitor::GetInstance(); }),
        SendAccelerator(WebUIToolbarId(), accelerator),
        WaitForState(kClipboardText, expected_clipboard_text),
        StopObservingState(kClipboardText));
  }

  // Focuses the omnibox and replaces its input value with `text`, so that the
  // text differs from the current page's URL. The browser is not notified of
  // the change, so it is not treated as user input.
  MultiStep SetOmniboxText(const std::string& text) {
    return Steps(
        FocusWebContents(WebUIToolbarId()),
        ExecuteJsAt(WebUIToolbarId(), kTextInputDeepQuery,
                    base::StringPrintf("el => { el.focus(); el.value = '%s'; }",
                                       text.c_str())));
  }

  // Types `text` into the omnibox and selects all of it. Like real typing, it
  // changes the text first, since retyping the displayed text unchanged would
  // not start user input in the browser, and dispatches input events so that
  // the browser receives the text.
  MultiStep TypeInOmniboxAndSelectAll(const std::string& text) {
    return Steps(FocusWebContents(WebUIToolbarId()),
                 ExecuteJsAt(WebUIToolbarId(), kTextInputDeepQuery,
                             base::StringPrintf(R"(
                               (el) => {
                                 el.focus();
                                 el.value = '';
                                 el.dispatchEvent(new Event('input'));
                                 el.value = '%s';
                                 el.dispatchEvent(new Event('input'));
                                 el.select();
                               }
                             )",
                                                text.c_str())));
  }

  // Waits for the omnibox input to display exactly `text`.
  MultiStep WaitForOmniboxValue(const std::string& text) {
    return Steps(WaitForJsResultAt(
        WebUIToolbarId(), kTextInputDeepQuery,
        base::StringPrintf("el => el.value === '%s'", text.c_str())));
  }

  // Focuses the omnibox and selects all of its text, without modifying it.
  MultiStep SelectAllInOmnibox() {
    return Steps(FocusWebContents(WebUIToolbarId()),
                 ExecuteJsAt(WebUIToolbarId(), kTextInputDeepQuery,
                             "el => { el.focus(); el.select(); }"));
  }

  // Focuses the omnibox and selects the text from `start` to `end`.
  MultiStep SelectOmniboxRange(size_t start, size_t end) {
    return Steps(
        FocusWebContents(WebUIToolbarId()),
        ExecuteJsAt(WebUIToolbarId(), kTextInputDeepQuery,
                    base::StringPrintf(
                        "el => { el.focus(); el.setSelectionRange(%zu, %zu); }",
                        start, end)));
  }

  // Presses Home in the omnibox to unelide the URL, and waits for it to display
  // `unelided_text`.
  MultiStep UnelideOmnibox(const std::string& unelided_text) {
    return Steps(
        FocusWebContents(WebUIToolbarId()),
        ExecuteJsAt(WebUIToolbarId(), kTextInputDeepQuery, "el => el.focus()"),
        SendKeyPress(WebUIToolbarId(), ui::VKEY_HOME),
        WaitForOmniboxValue(unelided_text));
  }

  // Waits for the omnibox to have focus, and for the asynchronous C++
  // AdjustOmniboxTextForCopy to resolve to `adjusted_url`, or to no URL if it
  // is empty. `extra_condition`, if not empty, is an additional JavaScript
  // condition on the omnibox element `el`.
  MultiStep WaitForAdjustedCopyUrl(const GURL& adjusted_url,
                                   const std::string& extra_condition = "") {
    std::string condition =
        adjusted_url.is_empty()
            ? "el.adjustedCopyResult && !el.adjustedCopyResult.adjustedUrl"
            : base::StringPrintf("el.adjustedCopyResult?.adjustedUrl === '%s'",
                                 adjusted_url.spec().c_str());
    if (!extra_condition.empty()) {
      condition = base::StrCat({condition, " && ", extra_condition});
    }
    return Steps(WaitForJsResultAt(
        WebUIToolbarId(), kOmniboxDeepQuery,
        base::StrCat({"el => el.hasFocus() && ", condition})));
  }

  // Returns whether the omnibox suggestions popup is open.
  bool IsOmniboxPopupOpen() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->GetLocationBar()
        ->GetOmniboxController()
        ->IsPopupOpen();
  }

  // Drops `text` as `text/plain` on the center of the omnibox through
  // `WebUIToolbarDropSimulator`, i.e. through the same calls as a real drag.
  // This is not a step of `RunTestSequence()`, to avoid a nested run loop in a
  // step, since it waits for the renderer.
  void DropTextOnOmnibox(const std::string& text,
                         WebUIToolbarDropSimulator::DragOrigin origin) {
    const content::EvalJsResult center = EvalOmniboxJs(R"(
      const r = omnibox.getBoundingClientRect();
      return [Math.round(r.left + r.width / 2),
              Math.round(r.top + r.height / 2)];
    )");
    const base::ListValue& point = center.ExtractList();
    WebUIToolbarDropSimulator drop_simulator(
        ::GetWebUIToolbarWebView(browser()),
        GetWebUIToolbarWebView()->GetWebContents());
    drop_simulator.set_drop_point(
        gfx::PointF(point[0].GetInt(), point[1].GetInt()));
    drop_simulator.SimulateTextDrop(text, origin);
  }

  // Returns the bounds, in the toolbar WebUI's client coordinates, of the
  // omnibox text from `start` to `end`, exclusive. Uses #textContainer, which
  // renders the same text at the same position as the input, split into
  // pieces.
  gfx::Rect GetOmniboxTextBounds(size_t start, size_t end) {
    const content::EvalJsResult result =
        EvalOmniboxJs(base::StringPrintf(R"(
      const start = %zu;
      const end = %zu;
      const walker = document.createTreeWalker(omnibox.$.textContainer,
                                               NodeFilter.SHOW_TEXT);
      const range = document.createRange();
      let offset = 0;
      for (let node = walker.nextNode(); node; node = walker.nextNode()) {
        const nodeEnd = offset + node.length;
        if (offset <= start && start < nodeEnd) {
          range.setStart(node, start - offset);
        }
        if (offset < end && end <= nodeEnd) {
          range.setEnd(node, end - offset);
        }
        offset = nodeEnd;
      }
      const r = range.getBoundingClientRect();
      return [r.x, r.y, r.width, r.height].map(Math.round);
    )",
                                         start, end));
    const base::ListValue& bounds = result.ExtractList();
    return gfx::Rect(bounds[0].GetInt(), bounds[1].GetInt(), bounds[2].GetInt(),
                     bounds[3].GetInt());
  }

  // Returns the browser's omnibox edit model.
  OmniboxEditModel* GetOmniboxEditModel() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->GetLocationBar()
        ->GetOmniboxController()
        ->edit_model();
  }

#if defined(USE_AURA)
  // The drag data expected from the omnibox. Like the native omnibox, both copy
  // and move are always allowed.
  struct ExpectedDrag {
    std::u16string text;
    GURL url;  // Empty if no URL is expected.
    int formats = ui::OSExchangeData::STRING;
  };

  static constexpr int kStringAndUrlFormats =
      ui::OSExchangeData::STRING | ui::OSExchangeData::URL;

  // Drags the current omnibox selection out to a sibling Views-level element,
  // and checks the drag data. The mouse presses at the center of
  // `mouse_target`, which must be over the selection. `drop_result` is the
  // operation that the simulated drop target picks: `kNone` emulates a
  // cancelled drag or a drop where no target accepts it, while `kCopy` or
  // `kMove` emulate a target that accepts the drop.
  MultiStep DragFromOmniboxAndCheck(
      const ExpectedDrag& expected,
      const DeepQuery& mouse_target,
      ui::mojom::DragOperation drop_result = ui::mojom::DragOperation::kNone) {
    return Steps(
        SetupDragDropClient(),
        Do(base::BindLambdaForTesting([this, drop_result]() {
          drag_drop_client_->set_drop_result(drop_result);
        })),
        MoveMouseTo(WebUIToolbarId(), mouse_target),
        DragMouseTo(kReloadButtonElementId, CenterPoint(), /*release=*/false),
        PollUntil(base::BindLambdaForTesting(
                      [this]() { return drag_drop_client_->drag_triggered(); }),
                  "Drag was triggered"),
        // Use non-fatal checks, so that the steps below still clean up.
        Do(base::BindLambdaForTesting([this, expected, drop_result]() {
          EXPECT_EQ(expected.text, drag_drop_client_->dragged_text());
          EXPECT_EQ(expected.url, drag_drop_client_->dragged_url());
          EXPECT_EQ(expected.formats, drag_drop_client_->dragged_formats());
          EXPECT_EQ(ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE,
                    drag_drop_client_->allowed_operations());
          // The drop result is only reported to the source if it allowed it.
          EXPECT_EQ(drop_result, drag_drop_client_->reported_drop_result());
        })),
        ReleaseMouse(), ResetDragDropClient());
  }

  // Drags the location icon out to a sibling Views-level element, and checks
  // the drag data. Like native Views, the drag carries the page URL and title,
  // and allows copy and link.
  MultiStep DragFromLocationIconAndCheck(const GURL& url,
                                         const std::u16string& title) {
    return Steps(
        SetupDragDropClient(),
        MoveMouseTo(WebUIToolbarId(), kLocationIconDeepQuery),
        DragMouseTo(kReloadButtonElementId, CenterPoint(), /*release=*/false),
        PollUntil(base::BindLambdaForTesting(
                      [this]() { return drag_drop_client_->drag_triggered(); }),
                  "Drag was triggered"),
        // Use non-fatal checks, so that the steps below still clean up.
        Do(base::BindLambdaForTesting([this, url, title]() {
          EXPECT_EQ(url, drag_drop_client_->dragged_url());
          EXPECT_EQ(title, drag_drop_client_->dragged_title());
          EXPECT_EQ(ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_LINK,
                    drag_drop_client_->allowed_operations());
        })),
        ReleaseMouse(), ResetDragDropClient());
  }

  // Checks the omnibox after a drag out of it ended: like the native omnibox,
  // it still has `text`, and it still accepts text dropped into it from
  // outside, i.e. it no longer treats drags as its own. Like a real drop, the
  // simulated drop is composed, so that it can propagate to the toolbar app.
  MultiStep CheckOmniboxAfterDragOut(const std::string& text) {
    return Steps(CheckJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                                 "el => el.value", text),
                 ExecuteJsAt(WebUIToolbarId(), kOmniboxDeepQuery, R"(
          (el) => {
            const dataTransfer = new DataTransfer();
            dataTransfer.setData('text/plain', 'dropped text');
            el.dispatchEvent(new DragEvent('drop', {
              bubbles: true,
              cancelable: true,
              composed: true,
              dataTransfer,
            }));
          }
        )"),
                 WaitForOmniboxValue("dropped text"));
  }

  // Navigates to a page, types `text` in the omnibox, and selects it from
  // `start` to `end`, exclusive.
  MultiStep SetUpOmniboxSelection(const std::string& text,
                                  size_t start,
                                  size_t end) {
    return Steps(
        WaitForToolbarLoaded(),
        NavigateWebContents(TabId(),
                            embedded_test_server()->GetURL("/title1.html")),
        WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                          "el => el.value.includes('title1')"),
        TypeInOmniboxAndSelectAll(text), SelectOmniboxRange(start, end),
        WaitForAdjustedCopyUrl(
            GURL(),
            base::StringPrintf("el.adjustedCopyResult.adjustedText === '%s'",
                               text.substr(start, end - start).c_str())),
        WaitForJsResultAt(
            WebUIToolbarId(), kOmniboxDeepQuery,
            base::StringPrintf("el => el.$.textContainer.textContent === '%s'",
                               text.c_str())));
  }

  // Drags the omnibox selection from `press_point` and drops it at
  // `drop_point`, both in the toolbar WebUI's client coordinates. `after_drop`
  // runs before the mouse release, which a real drop does not deliver to the
  // page. The mouse events go to aura directly, so that the OS does not send
  // moves with the button held after the drop.
  void DragAndDropWithinOmnibox(const gfx::Point& press_point,
                                const gfx::Point& drop_point,
                                MultiStep after_drop,
                                int key_modifiers = 0) {
    views::View* const toolbar_view = ::GetWebUIToolbarWebView(browser());
    const gfx::Rect toolbar_bounds = toolbar_view->GetBoundsInScreen();
    // Over the back button, so that the mouseup does not reach the omnibox.
    const gfx::Point drag_point =
        toolbar_bounds.left_center() + gfx::Vector2d(10, 0);
    RunTestSequence(
        // Move the OS cursor too, without pressing, since aura takes the mouse
        // location from native events, which the drag start checks.
        MoveMouseTo(drag_point), SetupDragDropClient(),
        Do(base::BindLambdaForTesting([&]() {
          drag_drop_client_->set_drop_result(
              key_modifiers & blink::WebInputEvent::kControlKey
                  ? ui::mojom::DragOperation::kCopy
                  : ui::mojom::DragOperation::kMove);
          drag_drop_client_->set_drop_callback(
              base::BindLambdaForTesting([&](const ui::OSExchangeData& data) {
                // Like `WebContentsViewAura::PrepareDropData()`.
                content::DropData drop_data;
                drop_data.did_originate_from_renderer = true;
                drop_data.text = data.GetString();
                drop_data.url_infos = data.GetURLs(
                    ui::FilenameToURLPolicy::DO_NOT_CONVERT_FILENAMES);
                WebUIToolbarDropSimulator drop_simulator(
                    toolbar_view, GetWebUIToolbarWebView()->GetWebContents());
                drop_simulator.set_drop_point(gfx::PointF(drop_point));
                drop_simulator.SendDrop(drop_data, key_modifiers);
              }));
        })));

    ui::test::EventGenerator event_generator(
        BrowserView::GetBrowserViewForBrowser(browser())
            ->GetWidget()
            ->GetNativeWindow()
            ->GetRootWindow());
    event_generator.MoveMouseTo(press_point +
                                toolbar_bounds.OffsetFromOrigin());
    event_generator.PressLeftButton();
    event_generator.MoveMouseTo(drag_point);

    RunTestSequence(PollUntil(base::BindLambdaForTesting([this]() {
                                return drag_drop_client_->drag_triggered();
                              }),
                              "Drag was triggered"),
                    std::move(after_drop), Do(base::BindLambdaForTesting([&]() {
                      event_generator.ReleaseLeftButton();
                    })),
                    ResetDragDropClient());
  }

  MultiStep SetupDragDropClient() {
    return Steps(Do(base::BindLambdaForTesting([this]() {
      auto* root_window = BrowserView::GetBrowserViewForBrowser(browser())
                              ->GetWidget()
                              ->GetNativeWindow()
                              ->GetRootWindow();
      drag_drop_client_ = std::make_unique<TestDragDropClient>(root_window);
      aura::test::EnvTestHelper(aura::Env::GetInstance())
          .SetInputStateLookup(nullptr);
    })));
  }

  MultiStep ResetDragDropClient() {
    return Steps(Do(base::BindLambdaForTesting([this]() {
      aura::test::EnvTestHelper(aura::Env::GetInstance())
          .SetInputStateLookup(aura::InputStateLookup::Create());
      drag_drop_client_.reset();
    })));
  }

  std::unique_ptr<TestDragDropClient> drag_drop_client_;
#endif

  void TearDownOnMainThread() override {
#if defined(USE_AURA)
    // Restore the original drag client while the browser window is alive, in
    // case a failed step skipped `ResetDragDropClient()`.
    if (drag_drop_client_) {
      aura::test::EnvTestHelper(aura::Env::GetInstance())
          .SetInputStateLookup(aura::InputStateLookup::Create());
      drag_drop_client_.reset();
    }
#endif
    WebUIAndViewsToolbarInteractiveUiTestBase::TearDownOnMainThread();
  }

 private:
  // Runs `body` in the toolbar WebUI with `omnibox` bound to the omnibox
  // element, and returns the value it returns.
  content::EvalJsResult EvalOmniboxJs(std::string_view body) {
    return content::EvalJs(
        GetWebUIToolbarWebView()->GetWebContents(),
        base::StrCat({"(() => { const omnibox = "
                      "document.querySelector('toolbar-app').shadowRoot"
                      ".querySelector('#location-bar').shadowRoot"
                      ".querySelector('#omnibox');",
                      body, "})()"}));
  }

  base::test::ScopedFeatureList feature_list_;
};

// Like the native omnibox, a drop from a web page in the same window focuses
// the omnibox.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       Omnibox_DropFromWebPage_FocusesOmnibox) {
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(WaitForToolbarLoaded(),
                  NavigateWebContents(TabId(), initial_url),
                  WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                                    "el => el.value.includes('title1')"),
                  FocusWebContents(TabId()),
                  CheckJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                                  "el => !el.hasFocus()"));

  DropTextOnOmnibox("hello world",
                    WebUIToolbarDropSimulator::DragOrigin::kWebPage);

  RunTestSequence(WaitForOmniboxValue("hello world"),
                  WaitForJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                                    "el => el.hasFocus()"));
}

#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
#define MAYBE_LocationIcon_DragUrl LocationIcon_DragUrl
#define MAYBE_LocationIcon_DragWhileEditing LocationIcon_DragWhileEditing
#else
#define MAYBE_LocationIcon_DragUrl DISABLED_LocationIcon_DragUrl
#define MAYBE_LocationIcon_DragWhileEditing \
  DISABLED_LocationIcon_DragWhileEditing
#endif

IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_LocationIcon_DragUrl) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title2.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForJsResultAt(WebUIToolbarId(), kLocationIconDeepQuery,
                        "el => el.clickable"),
      DragFromLocationIconAndCheck(initial_url, u"Title Of Awesomeness"));
#endif
}

// Like native Views, pressing the location icon while the omnibox is being
// edited, when the icon cannot be dragged, keeps the omnibox focused and its
// suggestions popup open.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       LocationIcon_PressWhileEditing) {
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      TypeInOmniboxAndSelectAll("hello world"),
      PollUntil(
          base::BindLambdaForTesting([this]() { return IsOmniboxPopupOpen(); }),
          "Popup is open"),
      WaitForJsResultAt(WebUIToolbarId(), kLocationIconDeepQuery,
                        "el => !el.clickable"),
      MoveMouseTo(WebUIToolbarId(), kLocationIconDeepQuery),
      ClickMouse(ui_controls::LEFT, /*release=*/false),
      // Round trip to the toolbar, so that a blur caused by the press would
      // have reached the browser, before checking the popup.
      CheckJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                      "el => el.hasFocus()"),
      CheckResult(
          base::BindLambdaForTesting([this]() { return IsOmniboxPopupOpen(); }),
          true, "Popup stays open on press"),
      ReleaseMouse(),
      CheckJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                      "el => el.hasFocus()"),
      CheckResult(
          base::BindLambdaForTesting([this]() { return IsOmniboxPopupOpen(); }),
          true, "Popup stays open on release"));
}

// Like native Views, dragging the location icon closes the omnibox suggestions
// popup, so that it does not cover the drop target, even while the omnibox is
// being edited and the icon cannot be dragged.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_LocationIcon_DragWhileEditing) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      TypeInOmniboxAndSelectAll("hello world"),
      PollUntil(
          base::BindLambdaForTesting([this]() { return IsOmniboxPopupOpen(); }),
          "Popup is open"),
      WaitForJsResultAt(WebUIToolbarId(), kLocationIconDeepQuery,
                        "el => !el.clickable"),
      SetupDragDropClient(),
      MoveMouseTo(WebUIToolbarId(), kLocationIconDeepQuery),
      ClickMouse(ui_controls::LEFT, /*release=*/false),
      // Round trip to the toolbar, so that a blur caused by the press would
      // have reached the browser, before checking that the press alone keeps
      // the popup open.
      CheckJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                      "el => el.hasFocus()"),
      CheckResult(
          base::BindLambdaForTesting([this]() { return IsOmniboxPopupOpen(); }),
          true, "Popup stays open on press"),
      MoveMouseTo(kReloadButtonElementId),
      PollUntil(base::BindLambdaForTesting(
                    [this]() { return !IsOmniboxPopupOpen(); }),
                "Popup is closed on drag"),
      // Use a non-fatal check, so that the steps below still clean up.
      Do(base::BindLambdaForTesting(
          [this]() { EXPECT_FALSE(drag_drop_client_->drag_triggered()); })),
      ReleaseMouse(), ResetDragDropClient());
#endif
}

#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
#define MAYBE_Omnibox_DragPlainText Omnibox_DragPlainText
#define MAYBE_Omnibox_DragPlainText_MoveKeepsText \
  Omnibox_DragPlainText_MoveKeepsText
#define MAYBE_Omnibox_DragPlainText_DropOnSelf Omnibox_DragPlainText_DropOnSelf
#define MAYBE_Omnibox_DragPlainText_DropOnSelf_CopyWithCtrl \
  Omnibox_DragPlainText_DropOnSelf_CopyWithCtrl
#define MAYBE_Omnibox_DragPartialUrl_DropOnSelf \
  Omnibox_DragPartialUrl_DropOnSelf
#define MAYBE_Omnibox_DragPlainText_StateAfterDrop \
  Omnibox_DragPlainText_StateAfterDrop
#define MAYBE_Omnibox_DragPlainText_StateAfterCancel \
  Omnibox_DragPlainText_StateAfterCancel
#define MAYBE_Omnibox_DragPlainText_PopupAfterDrop \
  Omnibox_DragPlainText_PopupAfterDrop
#define MAYBE_Omnibox_DragPlainText_PopupAfterCancel \
  Omnibox_DragPlainText_PopupAfterCancel
#define MAYBE_Omnibox_DragHttpsUrl Omnibox_DragHttpsUrl
#define MAYBE_Omnibox_DragHttpsUrl_StateAfterDrop \
  Omnibox_DragHttpsUrl_StateAfterDrop
#define MAYBE_Omnibox_DragHttpsUrl_StateAfterCancel \
  Omnibox_DragHttpsUrl_StateAfterCancel
#define MAYBE_Omnibox_DragNonSchemeUrl_SameHost \
  Omnibox_DragNonSchemeUrl_SameHost
#define MAYBE_Omnibox_DragNonSchemeUrl_SameHost_Typed \
  Omnibox_DragNonSchemeUrl_SameHost_Typed
#define MAYBE_Omnibox_DragNonSchemeUrl_DifferentHost \
  Omnibox_DragNonSchemeUrl_DifferentHost
#define MAYBE_Omnibox_DragJavascriptUrl Omnibox_DragJavascriptUrl
#define MAYBE_Omnibox_DragChromeUrl Omnibox_DragChromeUrl
#define MAYBE_Omnibox_DragFileUrl Omnibox_DragFileUrl
#define MAYBE_Omnibox_DragPartialUrl_Start Omnibox_DragPartialUrl_Start
#define MAYBE_Omnibox_DragPartialUrl_Middle Omnibox_DragPartialUrl_Middle
#else
#define MAYBE_Omnibox_DragPlainText DISABLED_Omnibox_DragPlainText
#define MAYBE_Omnibox_DragPlainText_MoveKeepsText \
  DISABLED_Omnibox_DragPlainText_MoveKeepsText
#define MAYBE_Omnibox_DragPlainText_DropOnSelf \
  DISABLED_Omnibox_DragPlainText_DropOnSelf
#define MAYBE_Omnibox_DragPlainText_DropOnSelf_CopyWithCtrl \
  DISABLED_Omnibox_DragPlainText_DropOnSelf_CopyWithCtrl
#define MAYBE_Omnibox_DragPartialUrl_DropOnSelf \
  DISABLED_Omnibox_DragPartialUrl_DropOnSelf
#define MAYBE_Omnibox_DragPlainText_StateAfterDrop \
  DISABLED_Omnibox_DragPlainText_StateAfterDrop
#define MAYBE_Omnibox_DragPlainText_StateAfterCancel \
  DISABLED_Omnibox_DragPlainText_StateAfterCancel
#define MAYBE_Omnibox_DragPlainText_PopupAfterDrop \
  DISABLED_Omnibox_DragPlainText_PopupAfterDrop
#define MAYBE_Omnibox_DragPlainText_PopupAfterCancel \
  DISABLED_Omnibox_DragPlainText_PopupAfterCancel
#define MAYBE_Omnibox_DragHttpsUrl DISABLED_Omnibox_DragHttpsUrl
#define MAYBE_Omnibox_DragHttpsUrl_StateAfterDrop \
  DISABLED_Omnibox_DragHttpsUrl_StateAfterDrop
#define MAYBE_Omnibox_DragHttpsUrl_StateAfterCancel \
  DISABLED_Omnibox_DragHttpsUrl_StateAfterCancel
#define MAYBE_Omnibox_DragNonSchemeUrl_SameHost \
  DISABLED_Omnibox_DragNonSchemeUrl_SameHost
#define MAYBE_Omnibox_DragNonSchemeUrl_SameHost_Typed \
  DISABLED_Omnibox_DragNonSchemeUrl_SameHost_Typed
#define MAYBE_Omnibox_DragNonSchemeUrl_DifferentHost \
  DISABLED_Omnibox_DragNonSchemeUrl_DifferentHost
#define MAYBE_Omnibox_DragJavascriptUrl DISABLED_Omnibox_DragJavascriptUrl
#define MAYBE_Omnibox_DragChromeUrl DISABLED_Omnibox_DragChromeUrl
#define MAYBE_Omnibox_DragFileUrl DISABLED_Omnibox_DragFileUrl
#define MAYBE_Omnibox_DragPartialUrl_Start DISABLED_Omnibox_DragPartialUrl_Start
#define MAYBE_Omnibox_DragPartialUrl_Middle \
  DISABLED_Omnibox_DragPartialUrl_Middle
#endif

IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPlainText) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      // Wait until Mojo has successfully populated 'title1' inside `#textInput`
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      SetOmniboxText("hello world"), SelectAllInOmnibox(),
      WaitForAdjustedCopyUrl(
          GURL(),
          base::StringPrintf("el.adjustedCopyResult.adjustedText === '%s'",
                             "hello world")),
      // Matches the native omnibox: plain text only, without a URL.
      DragFromOmniboxAndCheck({.text = u"hello world"}, kTextSpanDeepQuery));
#endif
}

// An external drop target that moves the dragged text. Like the native omnibox,
// the move does not delete the dragged text from the omnibox.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPlainText_MoveKeepsText) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      SetOmniboxText("hello world"), SelectAllInOmnibox(),
      WaitForAdjustedCopyUrl(
          GURL(), "el.adjustedCopyResult.adjustedText === 'hello world'"),
      DragFromOmniboxAndCheck({.text = u"hello world"}, kTextSpanDeepQuery,
                              ui::mojom::DragOperation::kMove),
      CheckOmniboxAfterDragOut("hello world"));
#endif
}

// Like the native omnibox, text dragged within the omnibox is moved to where it
// is dropped, without navigating. The moved text is user input sent to the
// browser, the caret is after the dropped text, without selection, and the
// popup opens for the new text.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPlainText_DropOnSelf) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  RunTestSequence(SetUpOmniboxSelection("helloworld", 0, 5));
  NavigationCounter navigation_counter(
      browser()->tab_strip_model()->GetActiveWebContents());

  // Press on "hello", and drop it after "world". Drop past the end of the
  // text, which any small layout shift maps to the end, unlike a point at a
  // character boundary.
  DragAndDropWithinOmnibox(
      GetOmniboxTextBounds(0, 5).CenterPoint(),
      GetOmniboxTextBounds(9, 10).right_center() + gfx::Vector2d(20, 0),
      Steps(WaitForOmniboxValue("worldhello"),
            PollUntil(
                base::BindLambdaForTesting([this]() {
                  return GetOmniboxEditModel()->user_input_in_progress() &&
                         GetOmniboxEditModel()->user_text() == u"worldhello";
                }),
                "Browser has the dropped text as user input"),
            PollUntil(base::BindLambdaForTesting(
                          [this]() { return IsOmniboxPopupOpen(); }),
                      "Popup is open"),
            // Both the browser and the input have the caret after the dropped
            // text, also once the popup opened.
            PollUntil(base::BindLambdaForTesting([this]() {
                        return BrowserView::GetBrowserViewForBrowser(browser())
                                   ->GetLocationBar()
                                   ->GetOmniboxView()
                                   ->GetSelectionBounds() == gfx::Range(10);
                      }),
                      "Browser has the caret after the dropped text"),
            CheckJsResultAt(
                WebUIToolbarId(), kTextInputDeepQuery,
                "el => el.selectionStart === 10 && el.selectionEnd === 10")));
  navigation_counter.WaitForNoNavigations();
#endif
}

// Like the native omnibox, text dragged within the omnibox with Ctrl held is
// copied to where it is dropped, rather than moved.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPlainText_DropOnSelf_CopyWithCtrl) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  RunTestSequence(SetUpOmniboxSelection("helloworld", 0, 5));
  NavigationCounter navigation_counter(
      browser()->tab_strip_model()->GetActiveWebContents());

  // Press on "hello", and drop it past the end of the text with Ctrl held.
  DragAndDropWithinOmnibox(
      GetOmniboxTextBounds(0, 5).CenterPoint(),
      GetOmniboxTextBounds(9, 10).right_center() + gfx::Vector2d(20, 0),
      Steps(WaitForOmniboxValue("helloworldhello")),
      blink::WebInputEvent::kControlKey);
  navigation_counter.WaitForNoNavigations();
#endif
}

// A selection of the host at the beginning of the URL, dropped at the end of
// the URL. Like the native omnibox, the selected text as displayed is moved,
// rather than the URL that the drag also carries.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPartialUrl_DropOnSelf) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const std::string host =
      base::StrCat({initial_url.host(), ":", initial_url.port()});
  const std::string displayed_text = base::StrCat({host, "/title1.html"});

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForOmniboxValue(displayed_text), SelectOmniboxRange(0, host.size()),
      WaitForAdjustedCopyUrl(GURL(base::StrCat({"http://", host, "/"}))),
      WaitForJsResultAt(
          WebUIToolbarId(), kOmniboxDeepQuery,
          base::StringPrintf("el => el.$.textContainer.textContent === '%s'",
                             displayed_text.c_str())));
  NavigationCounter navigation_counter(
      browser()->tab_strip_model()->GetActiveWebContents());

  // Press on the host, and drop it past the end of the text.
  DragAndDropWithinOmnibox(
      GetOmniboxTextBounds(0, host.size()).CenterPoint(),
      GetOmniboxTextBounds(displayed_text.size() - 1, displayed_text.size())
              .right_center() +
          gfx::Vector2d(20, 0),
      Steps(WaitForOmniboxValue(base::StrCat({"/title1.html", host}))));
  navigation_counter.WaitForNoNavigations();
#endif
}

// Typed text dropped on an external target that copies it. Like the native
// omnibox, the omnibox stays in edit mode with the typed text, rather than
// reverting to the current page's URL.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPlainText_StateAfterDrop) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      TypeInOmniboxAndSelectAll("hello world"),
      WaitForAdjustedCopyUrl(
          GURL(),
          "el.omniboxViewState.userInputInProgress && "
          "el.adjustedCopyResult.adjustedText === 'hello world'"),
      DragFromOmniboxAndCheck({.text = u"hello world"}, kTextSpanDeepQuery,
                              ui::mojom::DragOperation::kCopy),
      CheckJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                      "el => el.omniboxViewState.userInputInProgress"),
      CheckOmniboxAfterDragOut("hello world"));
#endif
}

// Same as Omnibox_DragPlainText_StateAfterDrop, but the drag is cancelled, or
// dropped where no target accepts it.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPlainText_StateAfterCancel) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      TypeInOmniboxAndSelectAll("hello world"),
      WaitForAdjustedCopyUrl(
          GURL(),
          "el.omniboxViewState.userInputInProgress && "
          "el.adjustedCopyResult.adjustedText === 'hello world'"),
      DragFromOmniboxAndCheck({.text = u"hello world"}, kTextSpanDeepQuery,
                              ui::mojom::DragOperation::kNone),
      CheckJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                      "el => el.omniboxViewState.userInputInProgress"),
      CheckOmniboxAfterDragOut("hello world"));
#endif
}

// Typed text, with the suggestions popup that typing opened, dropped on an
// external target that copies it. Like the native omnibox, dragging the text
// closes the popup, so that it does not cover the drop target, and the popup
// stays closed after the drop.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPlainText_PopupAfterDrop) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      TypeInOmniboxAndSelectAll("hello world"),
      WaitForAdjustedCopyUrl(
          GURL(),
          "el.omniboxViewState.userInputInProgress && "
          "el.adjustedCopyResult.adjustedText === 'hello world'"),
      PollUntil(
          base::BindLambdaForTesting([this]() { return IsOmniboxPopupOpen(); }),
          "Popup is open"),
      DragFromOmniboxAndCheck({.text = u"hello world"}, kTextSpanDeepQuery,
                              ui::mojom::DragOperation::kCopy),
      PollUntil(base::BindLambdaForTesting(
                    [this]() { return !IsOmniboxPopupOpen(); }),
                "Popup is closed"),
      // Round trip to the toolbar, so that a reopening caused by the drag
      // would have reached the browser, before checking again.
      CheckJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                      "el => !el.isPopupOpen"),
      CheckResult(
          base::BindLambdaForTesting([this]() { return IsOmniboxPopupOpen(); }),
          false, "Popup stays closed"));
#endif
}

// Same as Omnibox_DragPlainText_PopupAfterDrop, but the drag is cancelled, or
// dropped where no target accepts it.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPlainText_PopupAfterCancel) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      TypeInOmniboxAndSelectAll("hello world"),
      WaitForAdjustedCopyUrl(
          GURL(),
          "el.omniboxViewState.userInputInProgress && "
          "el.adjustedCopyResult.adjustedText === 'hello world'"),
      PollUntil(
          base::BindLambdaForTesting([this]() { return IsOmniboxPopupOpen(); }),
          "Popup is open"),
      DragFromOmniboxAndCheck({.text = u"hello world"}, kTextSpanDeepQuery,
                              ui::mojom::DragOperation::kNone),
      PollUntil(base::BindLambdaForTesting(
                    [this]() { return !IsOmniboxPopupOpen(); }),
                "Popup is closed"),
      // Round trip to the toolbar, so that a reopening caused by the drag
      // would have reached the browser, before checking again.
      CheckJsResultAt(WebUIToolbarId(), kOmniboxDeepQuery,
                      "el => !el.isPopupOpen"),
      CheckResult(
          base::BindLambdaForTesting([this]() { return IsOmniboxPopupOpen(); }),
          false, "Popup stays closed"));
#endif
}

// The URL title is intentionally not checked. It is a known difference from the
// native omnibox, which writes the page title with the URL (e.g.
// "text/x-moz-url" is "<url>\n<title>"). The WebUI omnibox writes the URL from
// the renderer via DataTransfer.setData("text/uri-list"), which cannot carry a
// title, and the browser has no hook to add one to renderer-initiated drag
// data before the drag starts.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragHttpsUrl) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  // Use HTTPS so that the dragged text can include the scheme: the omnibox
  // shows "https://" once unelided, but never shows "http://". Use the root
  // path because the omnibox omits its trailing slash, so the dragged text
  // differs from the canonical URL.
  embedded_https_test_server().SetSSLConfig(
      net::EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL initial_url = embedded_https_test_server().GetURL("a.test", "/");
  // The displayed text before and after uneliding the URL.
  const std::string elided_text =
      base::StrCat({initial_url.host(), ":", initial_url.port()});
  const std::string unelided_text =
      base::StrCat({initial_url.scheme(), "://", elided_text});

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForOmniboxValue(elided_text), UnelideOmnibox(unelided_text),
      // Select the full URL, including the scheme.
      SelectAllInOmnibox(), WaitForAdjustedCopyUrl(initial_url),
      // Matches the native omnibox: the plain text is the selected text as
      // displayed, and the URL is the canonical URL.
      DragFromOmniboxAndCheck({.text = base::UTF8ToUTF16(unelided_text),
                               .url = initial_url,
                               .formats = kStringAndUrlFormats},
                              kTextSpanDeepQuery));
#endif
}

// The unelided URL dropped on an external target that copies it. Like the
// native omnibox, the omnibox keeps the unelided URL.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragHttpsUrl_StateAfterDrop) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  embedded_https_test_server().SetSSLConfig(
      net::EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL initial_url = embedded_https_test_server().GetURL("a.test", "/");
  const std::string elided_text =
      base::StrCat({initial_url.host(), ":", initial_url.port()});
  const std::string unelided_text =
      base::StrCat({initial_url.scheme(), "://", elided_text});

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForOmniboxValue(elided_text), UnelideOmnibox(unelided_text),
      SelectAllInOmnibox(), WaitForAdjustedCopyUrl(initial_url),
      DragFromOmniboxAndCheck({.text = base::UTF8ToUTF16(unelided_text),
                               .url = initial_url,
                               .formats = kStringAndUrlFormats},
                              kTextSpanDeepQuery,
                              ui::mojom::DragOperation::kCopy),
      CheckOmniboxAfterDragOut(unelided_text));
#endif
}

// Same as Omnibox_DragHttpsUrl_StateAfterDrop, but the drag is cancelled, or
// dropped where no target accepts it.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragHttpsUrl_StateAfterCancel) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  embedded_https_test_server().SetSSLConfig(
      net::EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL initial_url = embedded_https_test_server().GetURL("a.test", "/");
  const std::string elided_text =
      base::StrCat({initial_url.host(), ":", initial_url.port()});
  const std::string unelided_text =
      base::StrCat({initial_url.scheme(), "://", elided_text});

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForOmniboxValue(elided_text), UnelideOmnibox(unelided_text),
      SelectAllInOmnibox(), WaitForAdjustedCopyUrl(initial_url),
      DragFromOmniboxAndCheck({.text = base::UTF8ToUTF16(unelided_text),
                               .url = initial_url,
                               .formats = kStringAndUrlFormats},
                              kTextSpanDeepQuery,
                              ui::mojom::DragOperation::kNone),
      CheckOmniboxAfterDragOut(unelided_text));
#endif
}

// The current page's URL, displayed without a scheme in the steady state. Like
// the native omnibox, the plain text is the selected text as displayed, while
// `AdjustTextForCopy()` writes the current page's URL, since the text is
// unmodified.
//
// The URL title is intentionally not checked, for the same reason as in
// Omnibox_DragHttpsUrl.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragNonSchemeUrl_SameHost) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("a.test", "/");
  const std::string displayed_text =
      base::StrCat({initial_url.host(), ":", initial_url.port()});

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForOmniboxValue(displayed_text), SelectAllInOmnibox(),
      // The unmodified text must not be treated as user input.
      WaitForAdjustedCopyUrl(initial_url,
                             "!el.omniboxViewState.userInputInProgress"),
      DragFromOmniboxAndCheck({.text = base::UTF8ToUTF16(displayed_text),
                               .url = initial_url,
                               .formats = kStringAndUrlFormats},
                              kTextSpanDeepQuery));
#endif
}

// Typed text that looks like a URL without a scheme, whose host matches the
// current page. Like the native omnibox, `AdjustTextForCopy()` completes it
// with the current page's scheme and writes it as a URL, while the plain text
// stays the selected text as typed.
//
// The URL title is intentionally not checked, for the same reason as in
// Omnibox_DragHttpsUrl.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragNonSchemeUrl_SameHost_Typed) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  // Use the root path, so that typing the host does not inline autocomplete
  // to a longer URL from history.
  const GURL initial_url = embedded_test_server()->GetURL("a.test", "/");
  const std::string typed_text =
      base::StrCat({initial_url.host(), ":", initial_url.port()});

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForOmniboxValue(typed_text), TypeInOmniboxAndSelectAll(typed_text),

      // The typed text must be treated as user input, and is completed with
      // the current page's scheme.
      WaitForAdjustedCopyUrl(initial_url,
                             "el.omniboxViewState.userInputInProgress"),
      DragFromOmniboxAndCheck({.text = base::UTF8ToUTF16(typed_text),
                               .url = initial_url,
                               .formats = kStringAndUrlFormats},
                              kTextSpanDeepQuery));
#endif
}

// Typed text that looks like a URL without a scheme, whose host differs from
// the current page. Like the native omnibox, it is dragged as plain text only:
// `AdjustTextForCopy()` does not write a URL when the host differs from the
// current page, and the text is not a valid URL on its own.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragNonSchemeUrl_DifferentHost) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      SetOmniboxText("example.com"), SelectAllInOmnibox(),
      WaitForAdjustedCopyUrl(
          GURL(),
          base::StringPrintf("el.adjustedCopyResult.adjustedText === '%s'",
                             "example.com")),
      DragFromOmniboxAndCheck({.text = u"example.com"}, kTextSpanDeepQuery));
#endif
}

// Typed "javascript:" text is dragged as plain text only. This is a known
// difference from the native omnibox, which also exports a "javascript:" URL.
// Neither omnibox writes the URL itself; when dragging plain text that is a
// valid URL, Chrome synthesizes a URL from it. For renderer-initiated drags,
// such as from the WebUI omnibox, Chrome only synthesizes HTTP(S) URLs (see
// `features::kDragDropOnlySynthesizeHttpOrHttpsUrlsFromText`).
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragJavascriptUrl) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const std::string js_to_drag = "javascript:alert(1)";

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      // Wait until Mojo has successfully populated 'title1' inside `#textInput`
      WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                        "el => el.value.includes('title1')"),
      SetOmniboxText(js_to_drag), SelectAllInOmnibox(),
      WaitForAdjustedCopyUrl(
          GURL(),
          base::StringPrintf("el.adjustedCopyResult.adjustedText === '%s'",
                             js_to_drag.c_str())),
      DragFromOmniboxAndCheck({.text = base::UTF8ToUTF16(js_to_drag)},
                              kTextSpanDeepQuery));
#endif
}

// The URL of a chrome:// page. Like the native omnibox, the plain text is the
// selected text as displayed, without the trailing slash, while the URL is the
// current page's URL.
//
// The URL title is intentionally not checked, for the same reason as in
// Omnibox_DragHttpsUrl.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragChromeUrl) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url("chrome://version/");

  RunTestSequence(WaitForToolbarLoaded(),
                  NavigateWebContents(TabId(), initial_url),
                  WaitForOmniboxValue("chrome://version"), SelectAllInOmnibox(),
                  WaitForAdjustedCopyUrl(initial_url),
                  DragFromOmniboxAndCheck({.text = u"chrome://version",
                                           .url = initial_url,
                                           .formats = kStringAndUrlFormats},
                                          kTextSpanDeepQuery));
#endif
}

// The URL of a local file page, displayed without the "file://" scheme in the
// steady state. Like the native omnibox, the plain text is the selected text
// as displayed, while the URL is the current page's file URL.
//
// The URL title is intentionally not checked, for the same reason as in
// Omnibox_DragHttpsUrl.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragFileUrl) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = chrome_test_utils::GetTestUrl(
      base::FilePath(), base::FilePath(FILE_PATH_LITERAL("title2.html")));
  ASSERT_TRUE(initial_url.SchemeIsFile());
  // The omnibox displays the file path, without the leading slash of the URL
  // path on Windows (e.g. "C:/...").
  std::string displayed_text(initial_url.path());
#if BUILDFLAG(IS_WIN)
  displayed_text.erase(0, 1);
#endif
  // Navigate from the browser, like entering the URL in the omnibox does, since
  // a renderer-initiated navigation to a file URL is not allowed.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));

  RunTestSequence(
      WaitForToolbarLoaded(), WaitForOmniboxValue(displayed_text),
      // The browser-initiated navigation focuses the page, so the toolbar is
      // focused first. Otherwise the omnibox treats the mouse press as a
      // focusing click and clears the selection instead of starting a drag.
      SelectAllInOmnibox(), WaitForAdjustedCopyUrl(initial_url),
      // The long file path overflows the omnibox, so the center of the text
      // span may be out of view. Press at the center of the input instead.
      DragFromOmniboxAndCheck({.text = base::UTF8ToUTF16(displayed_text),
                               .url = initial_url,
                               .formats = kStringAndUrlFormats},
                              kTextInputDeepQuery));
#endif
}

// A selection of the URL starting at the beginning. Like the native omnibox,
// `AdjustTextForCopy()` writes the selected part as a URL, since it is the
// current page's host, while the plain text is the selected text as displayed.
//
// The URL title is intentionally not checked, for the same reason as in
// Omnibox_DragHttpsUrl.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPartialUrl_Start) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  // Use HTTPS so that the selected text can include the scheme once unelided,
  // as in Omnibox_DragHttpsUrl. Use a long path, so that the text overflows
  // the omnibox and the selection below covers the center of the input, where
  // the mouse presses to drag.
  embedded_https_test_server().SetSSLConfig(
      net::EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(embedded_https_test_server().Start());
  const std::string path =
      "/" + base::JoinString(std::vector<std::string>(20, "start"), "/") +
      "/end";
  const GURL initial_url = embedded_https_test_server().GetURL("a.test", path);
  const std::string elided_text =
      base::StrCat({initial_url.host(), ":", initial_url.port(), path});
  const std::string unelided_text =
      base::StrCat({initial_url.scheme(), "://", elided_text});
  // Select from the beginning to before "/end".
  const size_t selection_end = unelided_text.rfind("/end");
  const std::string selected_text = unelided_text.substr(0, selection_end);

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForOmniboxValue(elided_text), UnelideOmnibox(unelided_text),
      SelectOmniboxRange(0, selection_end),
      WaitForAdjustedCopyUrl(GURL(selected_text)),
      DragFromOmniboxAndCheck({.text = base::UTF8ToUTF16(selected_text),
                               .url = GURL(selected_text),
                               .formats = kStringAndUrlFormats},
                              kTextInputDeepQuery));
#endif
}

// A selection in the middle of the URL, not starting at the beginning. Like the
// native omnibox, it is dragged as plain text only: `AdjustTextForCopy()` does
// not adjust a selection that does not start at the beginning, and the
// selected text is not a valid URL on its own.
IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarInteractiveUiTest,
                       MAYBE_Omnibox_DragPartialUrl_Middle) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  // Use a long path, so that the text overflows the omnibox and the selection
  // below covers the center of the input, where the mouse presses to drag.
  const std::string path =
      "/" + base::JoinString(std::vector<std::string>(20, "middle"), "/");
  const GURL initial_url = embedded_test_server()->GetURL("a.test", path);
  const std::string displayed_text =
      base::StrCat({initial_url.host(), ":", initial_url.port(), path});
  // Select from after the host to before the last character.
  const size_t selection_start = displayed_text.find('/') + 1;
  const size_t selection_end = displayed_text.size() - 1;
  const std::string selected_text =
      displayed_text.substr(selection_start, selection_end - selection_start);

  RunTestSequence(
      WaitForToolbarLoaded(), NavigateWebContents(TabId(), initial_url),
      WaitForOmniboxValue(displayed_text),
      SelectOmniboxRange(selection_start, selection_end),
      // Wait for the result of the new selection, without a URL.
      WaitForAdjustedCopyUrl(
          GURL(),
          base::StringPrintf("el.adjustedCopyResult.adjustedText === '%s'",
                             selected_text.c_str())),
      DragFromOmniboxAndCheck({.text = base::UTF8ToUTF16(selected_text)},
                              kTextInputDeepQuery));
#endif
}

class WebUIToolbarViewsLocationBarClipboardInteractiveUiTest
    : public WebUIToolbarViewsLocationBarInteractiveUiTest {
 private:
  content::BrowserTestClipboardScope test_clipboard_scope_;
};

#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
#define MAYBE_CopyTextFromWebUIOmnibox CopyTextFromWebUIOmnibox
#define MAYBE_CopyUrlFromWebUIOmnibox CopyUrlFromWebUIOmnibox
#define MAYBE_CutUrlFromWebUIOmnibox CutUrlFromWebUIOmnibox
#define MAYBE_CopyJavascriptFromWebUIOmnibox CopyJavascriptFromWebUIOmnibox
#define MAYBE_CopyChromeUrlFromWebUIOmnibox CopyChromeUrlFromWebUIOmnibox
#define MAYBE_CopyPartialUrlFromWebUIOmnibox CopyPartialUrlFromWebUIOmnibox
#else
#define MAYBE_CopyTextFromWebUIOmnibox DISABLED_CopyTextFromWebUIOmnibox
#define MAYBE_CopyUrlFromWebUIOmnibox DISABLED_CopyUrlFromWebUIOmnibox
#define MAYBE_CutUrlFromWebUIOmnibox DISABLED_CutUrlFromWebUIOmnibox
#define MAYBE_CopyJavascriptFromWebUIOmnibox \
  DISABLED_CopyJavascriptFromWebUIOmnibox
#define MAYBE_CopyChromeUrlFromWebUIOmnibox \
  DISABLED_CopyChromeUrlFromWebUIOmnibox
#define MAYBE_CopyPartialUrlFromWebUIOmnibox \
  DISABLED_CopyPartialUrlFromWebUIOmnibox
#endif

IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarClipboardInteractiveUiTest,
                       MAYBE_CopyTextFromWebUIOmnibox) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const char kAdjustTextScript[] = R"(
    (el) => {
      el.focus();
      el.value = 'title1';
      el.select();
      // Let the element know about our new value to avoid races.
      el.dispatchEvent(new InputEvent('input'));
    }
  )";

  RunTestSequence(RunClipboardSetTest(
      kClipboardOp::kCopy, embedded_test_server()->GetURL("/title1.html"),
      "title1", kAdjustTextScript,
      "el => el.adjustedCopyResult?.adjustedText === 'title1'", u"title1"));
#endif
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarClipboardInteractiveUiTest,
                       MAYBE_CopyUrlFromWebUIOmnibox) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  RunTestSequence(RunClipboardSetTest(
      kClipboardOp::kCopy, initial_url, "title1",
      "(el) => { el.focus(); el.select(); }",
      base::StringPrintf("el => el.adjustedCopyResult?.adjustedText === '%s'",
                         initial_url.spec().c_str()),
      base::UTF8ToUTF16(initial_url.spec())));
#endif
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarClipboardInteractiveUiTest,
                       MAYBE_CutUrlFromWebUIOmnibox) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  RunTestSequence(RunClipboardSetTest(
                      kClipboardOp::kCut, initial_url, "title1",
                      "(el) => { el.focus(); el.select(); }",
                      base::StringPrintf(
                          "el => el.adjustedCopyResult?.adjustedText === '%s'",
                          initial_url.spec().c_str()),
                      base::UTF8ToUTF16(initial_url.spec())),
                  WaitForJsResultAt(WebUIToolbarId(), kTextInputDeepQuery,
                                    "el => el.value === ''"));
#endif
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarClipboardInteractiveUiTest,
                       MAYBE_CopyJavascriptFromWebUIOmnibox) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const char kAdjustTextTemplate[] = R"(
    (el) => {
      el.focus();
      el.value = $1;
      el.select();
      // Let the element know about our new value to avoid races.
      el.dispatchEvent(new InputEvent('input'));
    }
  )";

  const std::string js_to_copy = "javascript:alert(1)";
  RunTestSequence(RunClipboardSetTest(
      kClipboardOp::kCopy, embedded_test_server()->GetURL("/title1.html"),
      "title1", content::JsReplace(kAdjustTextTemplate, js_to_copy),
      "el => el.adjustedCopyResult?.adjustedText.includes('alert')",
      base::UTF8ToUTF16(js_to_copy)));
#endif
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarClipboardInteractiveUiTest,
                       MAYBE_CopyChromeUrlFromWebUIOmnibox) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const std::string chrome_url_to_copy = "chrome://version/";
  RunTestSequence(RunClipboardSetTest(
      kClipboardOp::kCopy, GURL("chrome://version/"), "version",
      "(el) => { el.focus(); el.select(); }",
      base::StringPrintf("el => el.adjustedCopyResult?.adjustedText === '%s'",
                         chrome_url_to_copy.c_str()),
      base::UTF8ToUTF16(chrome_url_to_copy)));
#endif
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarViewsLocationBarClipboardInteractiveUiTest,
                       MAYBE_CopyPartialUrlFromWebUIOmnibox) {
#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
  const GURL initial_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const std::string expected_text = initial_url.GetWithEmptyPath().spec();
  RunTestSequence(RunClipboardSetTest(
      kClipboardOp::kCopy, initial_url, "title1",
      R"(
        (el) => {
          el.focus();
          el.adjustedCopyResult = null;
          const slashIndex = el.value.indexOf('/');
          const selectEnd = slashIndex !== -1 ? slashIndex + 1 : el.value.length;
          el.setSelectionRange(0, selectEnd);
        }
      )",
      base::StringPrintf("el => el.adjustedCopyResult?.adjustedText === '%s'",
                         expected_text.c_str()),
      base::UTF8ToUTF16(expected_text)));
#endif
}

class WebUIToolbarFocusInteractiveUiTestBase
    : public WebUIAndViewsToolbarInteractiveUiTestBase {
 public:
  void SetUpOnMainThread() override {
    WebUIAndViewsToolbarInteractiveUiTestBase::SetUpOnMainThread();
    if (!needs_bubbles_) {
      // Ignore window activation/deactivation changes to make Chrome-internal
      // focus unaffected by OS events during test execution.
      views::DisableActivationChangeHandlingForTests();
    }
    // Enable/pin home and split-tabs buttons so they can be focused.
    browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton,
                                                    true);
    browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                    true);
    // Wait for the toolbar to load.
    ASSERT_TRUE(base::test::RunUntil([browser = browser()]() {
      InitialWebUIManager* manager = InitialWebUIManager::From(browser);
      return !manager || !manager->IsInitialWebUIPending();
    }));
  }

 protected:
  // Should be called before SetUpOnMainThread().
  void SetNeedsBubbles() { needs_bubbles_ = true; }

  views::View* GetViewForIdentifier(BrowserWindowInterface* browser,
                                    ui::ElementIdentifier el_id) {
    auto* element_tracker_views = views::ElementTrackerViews::GetInstance();
    ui::ElementContext context = BrowserElements::From(browser)->GetContext();
    return element_tracker_views->GetFirstMatchingView(el_id, context);
  }

  auto ExpectFocusedView(ui::ElementIdentifier element_id) {
    return Steps(PollUntil(
        base::BindRepeating(
            [](WebUIToolbarFocusInteractiveUiTestBase* test,
               ui::ElementIdentifier el_id) {
              views::View* expected_view =
                  test->GetViewForIdentifier(test->browser(), el_id);
              views::View* focused_view =
                  BrowserView::GetBrowserViewForBrowser(test->browser())
                      ->GetFocusManager()
                      ->GetFocusedView();
              return expected_view && focused_view &&
                     (focused_view == expected_view ||
                      expected_view->Contains(focused_view));
            },
            base::Unretained(this), element_id),
        "Wait for expected view to gain focus"));
  }

  auto ExpectFocusedWebUIElement(const std::string& expected_id) {
    return Steps(WaitForJsResultAt(
        WebUIToolbarId(),
        WebContentsInteractionTestUtil::DeepQuery({"toolbar-app"}),
        R"JS(
        el => {
          let active = el.shadowRoot.activeElement;
          while (active && active.shadowRoot &&
              active.shadowRoot.activeElement) {
            active = active.shadowRoot.activeElement;
          }
          if (!active) return '';
          let curr = active;
          while (curr && curr !== el) {
            if (curr.getAttribute('part') === 'searchbox-input') {
              return 'omnibox-text-input';
            }
            if (curr.tagName === 'LOCATION-ICON') {
              return 'location-icon-container';
            }
            if (curr.tagName === 'PAGE-ACTION-ICON' ||
                curr.tagName === 'PINNED-TOOLBAR-ACTION') {
              return curr.getAttribute('data-native-id');
            }
            if (curr.id && curr.id !== 'container' &&
                curr.id !== 'textInput' && curr.id !== 'button') {
              return curr.id;
            }
            let parent = curr.parentElement || curr.parentNode;
            if (parent && parent.host) {
              curr = parent.host;
            } else {
              curr = parent;
            }
          }
          return active.id || active.tagName;
        }
        )JS",
        expected_id));
  }

  bool needs_bubbles_ = false;
};

// Only 3 navigation controls.
class WebUIToolbarFocusThreeControlsInteractiveUiTest
    : public WebUIToolbarFocusInteractiveUiTestBase {
 public:
  WebUIToolbarFocusThreeControlsInteractiveUiTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIBackForwardButton,
         features::kWebUIReloadButton,
         features::kSkipIPCChannelPausingForNonGuests,
         features::kWebUIInProcessResourceLoadingV2},
        {features::kWebUILocationBar, features::kWebUIPinnedToolbarActions,
         features::kWebUIHomeButton, features::kWebUISplitTabsButton});
  }
  ~WebUIToolbarFocusThreeControlsInteractiveUiTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Test that if no WebUI navigation control is enabled, and we're the first
// thing in tab order, focus gets transferred correctly (to a non-WebUI target)
IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusThreeControlsInteractiveUiTest,
                       FocusToolbarNoNavControlEnabled) {
  const char kFakeDisabled[] = R"(
    async(el) => {
      el.fakeDisabledForTesting = true;
      await el.updateComplete;
    }
  )";

  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),

      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      ExecuteJsAt(WebUIToolbarId(), WebUIReloadButtonDeepQuery(),
                  kFakeDisabled),

      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
      })),

      ExpectFocusedView(kToolbarHomeButtonElementId));
}

// Test focus traversal of with only WebUI navigation controls.
class WebUIToolbarFocusMinimalInteractiveUiTest
    : public WebUIToolbarFocusInteractiveUiTestBase {
 public:
  WebUIToolbarFocusMinimalInteractiveUiTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIBackForwardButton,
         features::kWebUIReloadButton, features::kWebUIHomeButton,
         features::kWebUISplitTabsButton,
         features::kSkipIPCChannelPausingForNonGuests,
         features::kWebUIInProcessResourceLoadingV2},
        {features::kWebUILocationBar, features::kWebUIPinnedToolbarActions});
  }
  ~WebUIToolbarFocusMinimalInteractiveUiTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusMinimalInteractiveUiTest,
                       KeyboardNavigation) {
  // Navigate to a URL so that back button is enabled.
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  // Move mouse off of toolbar. Having the mouse over the reload button when a
  // page finishes loading may temporarily disable the reload button, making it
  // no longer focusable, which will cause walking through focusable elements to
  // skip over it, and the test will then fail.
  RunTestSequence(MoveMouseTo(ToolbarView::kToolbarElementId,
                              base::BindOnce([](ui::TrackedElement* el) {
                                return el->GetScreenBounds().bottom_center() +
                                       gfx::Vector2d(0, 1);
                              })));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  // Navigate back once so forward is enabled too.
  content::TestNavigationObserver back_nav_observer(
      browser()->GetTabStripModel()->GetActiveWebContents());
  chrome::BrowserCommandController::From(browser())->ExecuteCommand(IDC_BACK);
  back_nav_observer.Wait();

  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),

      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // 2. Focus the toolbar using the browser command (Alt+Shift+T).
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
      })),
      ExpectFocusedWebUIElement("back"),

      // 3. ArrowRight -> Forward (WebUI).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("forward"),

      // 4. ArrowRight -> Reload (WebUI).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("reload"),

      // 5. ArrowRight -> Home (WebUI).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("home"),

      // 6. ArrowRight -> SplitTabs (WebUI).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("split-tabs"),

      // 7. ArrowRight -> LocationBar (Views!).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedView(kLocationBarElementId),

  // Focus is now in the C++ Omnibox. Escaping it via simulated Tab keys is
  // highly unstable in headless environments, so we programmatically set
  // pane focus on the Profile (Avatar) button instead.
#if BUILDFLAG(IS_CHROMEOS)
      // ChromeOS has no avatar button, so use app menu instead.
      Do(base::BindLambdaForTesting([this]() {
        auto* view =
            GetViewForIdentifier(browser(), kToolbarAppMenuButtonElementId);
        BrowserView::GetBrowserViewForBrowser(browser())
            ->toolbar()
            ->SetPaneFocus(view);
      })),
      ExpectFocusedView(kToolbarAppMenuButtonElementId),
#else
      Do(base::BindLambdaForTesting([this]() {
        auto* view =
            GetViewForIdentifier(browser(), kToolbarAvatarButtonElementId);
        BrowserView::GetBrowserViewForBrowser(browser())
            ->toolbar()
            ->SetPaneFocus(view);
      })),
      ExpectFocusedView(kToolbarAvatarButtonElementId),

      // 10. ArrowRight -> Chrome Menu (Views).
      SendKeyPress(kToolbarAvatarButtonElementId, ui::VKEY_RIGHT),
      ExpectFocusedView(kToolbarAppMenuButtonElementId),
#endif  // BUILDFLAG(IS_CHROMEOS)

      // 11. ArrowRight -> Back (WebUI, wrap-around!).
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("back"),

      // 12. Now test backward navigation: ArrowLeft on Back -> Chrome Menu
      // (Views, wrap-around!).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_LEFT),
      ExpectFocusedView(kToolbarAppMenuButtonElementId),

#if !BUILDFLAG(IS_CHROMEOS)
      // Skip for ChromeOS which has no profile button.

      // 13. ArrowLeft -> Profile (Views).
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_LEFT),
      ExpectFocusedView(kToolbarAvatarButtonElementId),
#endif  // BUILDFLAG(IS_CHROMEOS)

      // 14. Test Home and End keys.
      // Focus WebUI WebView in C++ to ensure it has active pane focus before
      // key injection.
      Do(base::BindLambdaForTesting([this]() {
        auto* view = BrowserView::GetBrowserViewForBrowser(browser())
                         ->toolbar()
                         ->GetWebUIToolbarViewForTesting();
        BrowserView::GetBrowserViewForBrowser(browser())
            ->toolbar()
            ->SetPaneFocus(view);
      })),
      ExpectFocusedView(kWebUIToolbarElementIdentifier),

      // Focus Reload button via JS.
      ExecuteJsAt(WebUIToolbarId(),
                  {"toolbar-app", "#reload", "toolbar-chip-button"},
                  "el => el.focus()"),
      ExpectFocusedWebUIElement("reload"),

      // Dispatch Home keydown event via JS to focus Back button.
      ExecuteJsAt(WebUIToolbarId(),
                  {"toolbar-app", "#reload", "toolbar-chip-button"},
                  "el => {"
                  "  const event = new KeyboardEvent('keydown', {key: 'Home', "
                  "bubbles: true, composed: true});"
                  "  "
                  "el.dispatchEvent(event);"
                  "}"),
      ExpectFocusedWebUIElement("back"),

      // Press End -> focuses Chrome Menu.
      SendKeyPress(WebUIToolbarId(), ui::VKEY_END),
      ExpectFocusedView(kToolbarAppMenuButtonElementId));
}

// Test focus traversal of WebUI controls up to pinned.
class WebUIToolbarFocusUptoPinnedInteractiveUiTest
    : public WebUIToolbarFocusInteractiveUiTestBase {
 public:
  WebUIToolbarFocusUptoPinnedInteractiveUiTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIBackForwardButton,
         features::kWebUIReloadButton, features::kWebUIHomeButton,
         features::kWebUISplitTabsButton, features::kWebUILocationBar,
         features::kWebUIPinnedToolbarActions,
         features::kSkipIPCChannelPausingForNonGuests,
         features::kWebUIInProcessResourceLoadingV2},
        {});
  }
  ~WebUIToolbarFocusUptoPinnedInteractiveUiTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Test focus traversal of all WebUI controls.
class WebUIToolbarFocusFullInteractiveUiTest
    : public WebUIToolbarFocusInteractiveUiTestBase {
 public:
  WebUIToolbarFocusFullInteractiveUiTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIReloadButton,
         features::kWebUIToolbar, features::kSkipIPCChannelPausingForNonGuests,
         features::kWebUIInProcessResourceLoadingV2},
        {});
  }
  ~WebUIToolbarFocusFullInteractiveUiTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Fixture for tests that popup bubbles; it avoids altering activation behavior
// since that causes trouble with bubble focus.
class WebUIToolbarFocusWithBubblesInteractiveUiTest
    : public WebUIToolbarFocusFullInteractiveUiTest {
 public:
  WebUIToolbarFocusWithBubblesInteractiveUiTest() { SetNeedsBubbles(); }

 protected:
  content::BrowserTestClipboardScope test_clipboard_scope_;
};

// Test that we don't end up throwing on arrow press after a button
// (incorrectly) takes focus after a click.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusFullInteractiveUiTest,
                       ArrowPressFromNormallyUnfocusable) {
#if BUILDFLAG(IS_MAC)
  // Set Mac to non-keyboard-navigable mode, which is needed to
  // see this problem (and is closer to the behavior on non-Mac after
  // IDC_FOCUS_LOCATION)
  ui::test::ScopedFakeFullKeyboardAccess::GetInstance()
      ->set_full_keyboard_access_state(false);
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->GetFocusManager()
      ->SetKeyboardAccessible(false);
#endif

  // Navigate to a URL so that back/forward buttons are enabled.
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  // Move mouse off of toolbar. Having the mouse over the reload button when a
  // page finishes loading may temporarily disable the reload button, making it
  // no longer focusable, which will cause walking through focusable elements to
  // skip over it, and the test will then fail.
  RunTestSequence(MoveMouseTo(ToolbarView::kToolbarElementId,
                              base::BindOnce([](ui::TrackedElement* el) {
                                return el->GetScreenBounds().bottom_center() +
                                       gfx::Vector2d(0, 1);
                              })));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));

  RunTestSequence(
      // Wait for toolbar to load.
      WaitForToolbarLoaded(),

      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // Focus the location bar.
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_LOCATION);
      })),
      ExpectFocusedWebUIElement("omnibox-text-input"),

      // Click the back button. Currently, it incorrectly takes focus;
      // which is a problem, but not the one this test covers.
      MoveMouseTo(WebUIToolbarId(), DeepQuery({"toolbar-app", "#back"})),
      ClickMouse(),

      ExpectFocusedWebUIElement("back"),

      // Now press arrow right.
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),

      // The omnibox is what should end up focused; on non-Mac it's one right of
      // the location icon. On Mac, it's the only thing that is focusable.
      ExpectFocusedWebUIElement("omnibox-text-input"));
}

// Make sure copying from Omnibox via app menu works; focus trouble has
// broken that in the past. (crbug.com/584271641)
IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusWithBubblesInteractiveUiTest,
                       AppMenuCopy) {
  test_clipboard_scope_.SetText("not a URL");

  ui::ElementIdentifier submenu_with_copy =
      base::FeatureList::IsEnabled(features::kChroMenuSearch)
          ? AppMenuModel::kMoreToolsMenuItem
          : AppMenuModel::kFindAndEditMenuItem;

  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),

      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // Focus the location bar.
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_LOCATION);
      })),
      ExpectFocusedWebUIElement("omnibox-text-input"),

      // Open the app menu, and use the copy menu item.
      MoveMouseTo(kToolbarAppMenuButtonElementId), ClickMouse(),

      WaitForShow(submenu_with_copy), ScrollIntoView(submenu_with_copy),
      SelectMenuItem(submenu_with_copy),

      WaitForShow(AppMenuModel::kCopyMenuItem),
      ScrollIntoView(AppMenuModel::kCopyMenuItem),
      SelectMenuItem(AppMenuModel::kCopyMenuItem),

      ObserveState(kClipboardText,
                   []() { return ui::ClipboardMonitor::GetInstance(); }),
      WaitForState(kClipboardText, u"about:blank"),
      StopObservingState(kClipboardText),

      // Middle-clicking the app menu shouldn't paste into the omnibox on
      // X11/Wayland, which is conveniently also the expected behavior on
      // platforms without middle-click paste.
      //
      // (We do it twice since the first paste will just overwrite the
      //  selected about:blank with about:blank).
      MoveMouseTo(kToolbarAppMenuButtonElementId),
      ClickMouse(ui_controls::MIDDLE), ClickMouse(ui_controls::MIDDLE),

      // Check the contents of the omnibox by navigation to it.
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RETURN),
      WaitForWebContentsNavigation(TabId(), GURL("about:blank")));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusUptoPinnedInteractiveUiTest,
                       KeyboardNavigation) {
  // Navigate to a URL so that back/forward buttons are enabled.
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  // Move mouse off of toolbar. Having the mouse over the reload button when a
  // page finishes loading may temporarily disable the reload button, making it
  // no longer focusable, which will cause walking through focusable elements to
  // skip over it, and the test will then fail.
  RunTestSequence(MoveMouseTo(ToolbarView::kToolbarElementId,
                              base::BindOnce([](ui::TrackedElement* el) {
                                return el->GetScreenBounds().bottom_center() +
                                       gfx::Vector2d(0, 1);
                              })));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  // Navigate back once so forward is enabled too.
  content::TestNavigationObserver back_nav_observer(
      browser()->GetTabStripModel()->GetActiveWebContents());
  chrome::BrowserCommandController::From(browser())->ExecuteCommand(IDC_BACK);
  back_nav_observer.Wait();

  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),

      // Pin an action so that WebUIPinnedToolbarActions has at least one action
      // and is visible!
      Do(base::BindLambdaForTesting([this]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionCopyUrl, true);
      })),

      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // 2. Focus the toolbar using the browser command (Alt+Shift+T).
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
      })),
      ExpectFocusedWebUIElement("back"),

      // 3. ArrowRight to SplitTabs.
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("forward"),
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("reload"),
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("home"),
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("split-tabs"),

      // 4. ArrowRight -> LocationIcon (WebUI).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("location-icon-container"),

      // 5. ArrowRight -> Omnibox input (WebUI).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("omnibox-text-input"),

      // 6. ArrowRight inside Omnibox should NOT shift focus.
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("omnibox-text-input"),

      // 7. Focus PinnedActions (WebUI) using JS to avoid keyboard tab flakiness
      // in test environments.
      ExecuteJsAt(WebUIToolbarId(),
                  {"toolbar-app", "#pinnedToolbarActions",
                   "pinned-toolbar-action", "toolbar-chip-button"},
                  "el => el.focus()"),
      ExpectFocusedWebUIElement("kToolbarCopyUrlElementId"),

#if BUILDFLAG(IS_CHROMEOS)
      // ChromeOS has no profile button, so skip to Chrome menu.

      // 8. ArrowRight -> Chrome Menu (Views).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedView(kToolbarAppMenuButtonElementId),
#else
      // 8. ArrowRight -> Profile (Views).
      // Since Extensions is hidden in the test profile, focus goes directly to
      // Profile.
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedView(kToolbarAvatarButtonElementId),

      // 10. ArrowRight -> Chrome Menu (Views).
      SendKeyPress(kToolbarAvatarButtonElementId, ui::VKEY_RIGHT),
      ExpectFocusedView(kToolbarAppMenuButtonElementId),
#endif  // BUILDFLAG(IS_CHROMEOS)

      // 11. ArrowRight -> Back (WebUI, wrap-around!).
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("back"),

      // 12. Test Home and End keys.
      // Focus Reload button via JS.
      ExecuteJsAt(WebUIToolbarId(),
                  {"toolbar-app", "#reload", "toolbar-chip-button"},
                  "el => el.focus()"),
      ExpectFocusedWebUIElement("reload"),

      // Dispatch Home keydown event via JS to focus Back button.
      ExecuteJsAt(WebUIToolbarId(),
                  {"toolbar-app", "#reload", "toolbar-chip-button"},
                  "el => {"
                  "  const event = new KeyboardEvent('keydown', {key: 'Home', "
                  "bubbles: true, composed: true});"
                  "  "
                  "el.dispatchEvent(event);"
                  "}"),
      ExpectFocusedWebUIElement("back"),

      // Press End -> focuses last pane element (Chrome Menu).
      SendKeyPress(WebUIToolbarId(), ui::VKEY_END),
      ExpectFocusedView(kToolbarAppMenuButtonElementId));
}

// Mac has very different tab order semantics, so gets different tests.
#if BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusFullInteractiveUiTest,
                       KeyboardNavigationOff) {
  // What's accessible via tab on toolbar on Mac is configured via system
  // keyboard navigation setting. InProcessBrowserTest sets it to true by
  // default, and so the various *KeyboardNavigation* cases cover that. This
  // covers the behavior with it off, which turns off tabbing to most things.
  ui::test::ScopedFakeFullKeyboardAccess::GetInstance()
      ->set_full_keyboard_access_state(false);
  // We also need to let the FocusManager know.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->GetFocusManager()
      ->SetKeyboardAccessible(false);

  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),
      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // 2. Focus the toolbar. This should also pick up the new fake keyboard
      // access status.
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
      })),
      ExpectFocusedWebUIElement("omnibox-text-input")

      // Since we're focused via IDC_FOCUS_TOOLBAR, we're actually trapped,
      // but we can't really test that, since that's looking for non-changes.
  );
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusFullInteractiveUiTest,
                       KeyboardNavigationOff2) {
  // What's accessible via tab on toolbar on Mac is configured via system
  // keyboard navigation setting. InProcessBrowserTest sets it to true by
  // default, and so the various *KeyboardNavigation* cases cover that. This
  // covers the behavior with it off, which turns off tabbing to most things.
  ui::test::ScopedFakeFullKeyboardAccess::GetInstance()
      ->set_full_keyboard_access_state(false);
  // We also need to let the FocusManager know.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->GetFocusManager()
      ->SetKeyboardAccessible(false);

  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),
      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // 2. Focus the location bar.
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_LOCATION);
      })),
      ExpectFocusedWebUIElement("omnibox-text-input"),

      // Next Tab skips over the bookmark star, and ends up in the content area.
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_TAB),
      ExpectFocusedView(ContentsWebView::kContentsWebViewElementId));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusWithBubblesInteractiveUiTest,
                       FocusPermissionNoKeyboardNav) {
  // Test with keyboard navigation off, unlike fixture default.
  // Case with it on is covered in
  // PermissionBubbleWebUILocationBarInteractiveUITest.
  //    ShiftTabFromOmniboxFocusesBubble
  ui::test::ScopedFakeFullKeyboardAccess::GetInstance()
      ->set_full_keyboard_access_state(false);
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->GetFocusManager()
      ->SetKeyboardAccessible(false);

  auto permission_api =
      std::make_unique<test::PermissionRequestManagerTestApi>(browser());

  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),
      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // Request permission.
      Do(base::BindLambdaForTesting([&]() {
        permission_api->AddSimpleRequest(
            browser()
                ->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetPrimaryMainFrame(),
            permissions::RequestType::kGeolocation);
      })),

      WaitForShow(PermissionPromptBubbleBaseView::kMainViewId),

      // Focus the toolbar bar. The first focusable thing should be
      // the permission chip
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
      })),
      ExpectFocusedWebUIElement("chip"));
}

#else

// On Windows and Linux, toolbar buttons aren't focusable after Ctrl-L
// (but location bar chips are).
IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusFullInteractiveUiTest,
                       TabFocusFromCtrlL) {
  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),

      // Pin an action so that WebUIPinnedToolbarActions has at least one action
      // and is visible. This ensure there is a WebUI thing to the right of the
      // location bar.
      Do(base::BindLambdaForTesting([this]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionCopyUrl, true);
      })),

      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // 2. Focus the location bar using Ctrl/Cmd-L
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_LOCATION);
      })),
      ExpectFocusedWebUIElement("omnibox-text-input"),

      // 3. Tab focuses the bookmark star.
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_TAB),
      ExpectFocusedWebUIElement("kBookmarkStarViewElementId"),

      // 4. Tab again should skip straight to content area.
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_TAB),
      ExpectFocusedView(ContentsWebView::kContentsWebViewElementId),

      // 5. Shift-tab back to bookmark star.
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_TAB,
                   ui::EF_SHIFT_DOWN),
      ExpectFocusedWebUIElement("kBookmarkStarViewElementId"),

      // 6. Shift-tab to omnibox input.
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_TAB,
                   ui::EF_SHIFT_DOWN),
      ExpectFocusedWebUIElement("omnibox-text-input"),

      // 7. Shift-tab to page info button.
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_TAB,
                   ui::EF_SHIFT_DOWN),
      ExpectFocusedWebUIElement("location-icon-container"));
}

// Going via F6/Shift-F6 does make everything tab focusable.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusFullInteractiveUiTest,
                       FocusNextPaneAndBackFromOmnibox) {
  RunTestSequence(
      WaitForToolbarLoaded(), Do(base::BindLambdaForTesting([this]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionCopyUrl, true);
      })),

      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),
      // Focus the omnibox using IDC_FOCUS_LOCATION (Cmd+L / Ctrl+L).
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_LOCATION);
      })),
      ExpectFocusedWebUIElement("omnibox-text-input"),

      // Tab over to the bookmark star.
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_TAB),
      ExpectFocusedWebUIElement("kBookmarkStarViewElementId"),

      // Press IDC_FOCUS_PREVIOUS_PANE shortcut to wrap from ToolbarView to
      // ContentsWebView.
      SendKeyPress(WebUIToolbarId(), ui::VKEY_F6, ui::EF_SHIFT_DOWN),
      ExpectFocusedView(ContentsWebView::kContentsWebViewElementId),

      // Now focus next page back to toolbar. It should go to omnibox text
      // input, not bookmark star.
      SendKeyPress(WebUIToolbarId(), ui::VKEY_F6),
      ExpectFocusedWebUIElement("omnibox-text-input"),

      // Tab to bookmark star.
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_TAB),
      ExpectFocusedWebUIElement("kBookmarkStarViewElementId"),

      // Next tab should be to the pinned button, not content area.
      SendKeyPress(kToolbarAppMenuButtonElementId, ui::VKEY_TAB),
      ExpectFocusedWebUIElement("kToolbarCopyUrlElementId"));
}

// `IDC_FOCUS_TOOLBAR` must flush `keyboard_navigable = true` ahead of
// `OnFocusRequested(kFirstFocusable)` so `<tab-focus-disabler>` is enabled
// before JS focuses `#reload`.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusFullInteractiveUiTest,
                       FocusToolbarFlushesKeyboardNavigableBeforeFocusRequest) {
  RunTestSequence(
      WaitForToolbarLoaded(),
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#reload"})),
      // Focus tab contents so `IDC_FOCUS_TOOLBAR` transitions `web_view_` from
      // unfocused to focused and exercises deferred flushing in
      // `OnInternalWebViewFocused()`.
      Do([this]() {
        BrowserView::GetBrowserViewForBrowser(browser())
            ->contents_web_view_for_testing()
            ->RequestFocus();
      }),
      ExpectFocusedView(ContentsWebView::kContentsWebViewElementId),
      WaitForJsResultAt(WebUIToolbarId(),
                        DeepQuery({"toolbar-app", "tab-focus-disabler"}),
                        "el => el.getAttribute('tabindex')", "-1"),
      ExecuteJsAt(
          WebUIToolbarId(), DeepQuery({"toolbar-app"}),
          content::JsReplace(
              R"JS(
              el => {
                window.__focusToolbarEvents = [];
                const proxy = el.browserProxyForTesting;
                proxy.callbackRouter.onToolbarStateChanged.addListener(
                    (_, state) => {
                      window.__focusToolbarEvents.push(
                          'state:' + state.keyboardNavigable);
                    });
                proxy.addFocusRequestListener(target => {
                  if (target === $1) {
                    window.__focusToolbarEvents.push('focus:kFirstFocusable');
                  }
                });
              }
              )JS",
              static_cast<int>(
                  toolbar_ui_api::mojom::FocusRequestTarget::kFirstFocusable))),
      Do([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
      }),
      ExpectFocusedWebUIElement("reload"),
      CheckJsResult(WebUIToolbarId(),
                    R"JS(
          () => {
            const events = window.__focusToolbarEvents || [];
            const stateTrueIdx = events.indexOf('state:true');
            const focusIdx = events.indexOf('focus:kFirstFocusable');
            return stateTrueIdx !== -1 && focusIdx !== -1 &&
                   stateTrueIdx < focusIdx;
          }
          )JS",
                    true));
}

#endif

// Tabbing into permission dashboard from the left goes directly to it,
// rather than focusing a chip.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusWithBubblesInteractiveUiTest,
                       FocusPermissionFromLeft) {
  // Move mouse off of toolbar. Having the mouse over the reload button when a
  // page finishes loading may temporarily disable the reload button, making it
  // no longer focusable, which will cause walking through focusable elements to
  // skip over it, and the test will then fail.
  RunTestSequence(MoveMouseTo(ToolbarView::kToolbarElementId,
                              base::BindOnce([](ui::TrackedElement* el) {
                                return el->GetScreenBounds().bottom_center() +
                                       gfx::Vector2d(0, 1);
                              })));

  auto permission_api =
      std::make_unique<test::PermissionRequestManagerTestApi>(browser());

  DEFINE_LOCAL_POLLING_VIEW_PROPERTY_STATE_IDENTIFIER(views::View, HasFocus,
                                                      kViewFocusState);

  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),
      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // Request permission.
      Do(base::BindLambdaForTesting([&]() {
        permission_api->AddSimpleRequest(
            browser()
                ->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetPrimaryMainFrame(),
            permissions::RequestType::kGeolocation);
      })),

      WaitForShow(PermissionPromptBubbleBaseView::kMainViewId),

      // 2. Focus the toolbar.
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
      })),
      ExpectFocusedWebUIElement("reload"),

      SendKeyPress(WebUIToolbarId(), ui::VKEY_TAB),
      ExpectFocusedWebUIElement("home"),

      SendKeyPress(WebUIToolbarId(), ui::VKEY_TAB),
      ExpectFocusedWebUIElement("split-tabs"),

      PollViewProperty(kViewFocusState,
                       views::BubbleFrameView::kCloseButtonElementId),
      SendKeyPress(WebUIToolbarId(), ui::VKEY_TAB),
      WaitForState(kViewFocusState, true), StopObservingState(kViewFocusState));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusFullInteractiveUiTest,
                       FocusNextPaneFromOmnibox) {
  RunTestSequence(
      WaitForToolbarLoaded(),
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),
      // Focus the omnibox using IDC_FOCUS_LOCATION (Cmd+L / Ctrl+L).
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_LOCATION);
      })),
      ExpectFocusedWebUIElement("omnibox-text-input"),
  // Press IDC_FOCUS_PREVIOUS_PANE shortcut (Cmd+Option+UpArrow on Mac,
  // Shift+F6 elsewhere) to wrap from ToolbarView to ContentsWebView.
#if BUILDFLAG(IS_MAC)
      SendKeyPress(WebUIToolbarId(), ui::VKEY_UP,
                   ui::EF_COMMAND_DOWN | ui::EF_ALT_DOWN),
#else
      SendKeyPress(WebUIToolbarId(), ui::VKEY_F6, ui::EF_SHIFT_DOWN),
#endif
      ExpectFocusedView(ContentsWebView::kContentsWebViewElementId));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusFullInteractiveUiTest,
                       FocusToolbarSkipsLocationBarRestore) {
  bool sync_focus_within = true;
  int sync_focus_change_count = -1;

  RunTestSequence(
      WaitForToolbarLoaded(),
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#reload"})),
      // Focus the omnibox so `<location-bar>` records DOM focus.
      Do([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_LOCATION);
      }),
      ExpectFocusedWebUIElement("omnibox-text-input"),
      PollUntil(
          [this]() {
            return static_cast<WebUILocationBar*>(
                       BrowserView::GetBrowserViewForBrowser(browser())
                           ->GetLocationBar())
                ->IsDomFocusWithinForTesting();
          },
          "Wait for location bar DOM focus-within"),
      // Clear Views focus (as on window deactivation, dialogs, or menus) so
      // remembered DOM focus remains while `IsFocusWithin()` clears.
      Do([this]() {
        BrowserView::GetBrowserViewForBrowser(browser())
            ->GetFocusManager()
            ->ClearFocus();
      }),
      CheckResult(
          [this]() {
            return BrowserView::GetBrowserViewForBrowser(browser())
                ->toolbar()
                ->GetWebUIToolbarViewForTesting()
                ->GetWebViewForTesting()
                ->HasFocus();
          },
          false),
      CheckResult(
          [this]() {
            return BrowserView::GetBrowserViewForBrowser(browser())
                ->GetLocationBar()
                ->IsFocusWithin();
          },
          false),
      CheckResult(
          [this]() {
            return static_cast<WebUILocationBar*>(
                       BrowserView::GetBrowserViewForBrowser(browser())
                           ->GetLocationBar())
                ->IsDomFocusWithinForTesting();
          },
          true),
      Do([&]() {
        RecordingLocationBarObserver observer;
        LocationBar* location_bar =
            BrowserView::GetBrowserViewForBrowser(browser())->GetLocationBar();
        base::ScopedObservation<LocationBar, LocationBar::Observer> observation(
            &observer);
        observation.Observe(location_bar);
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
        sync_focus_within = location_bar->IsFocusWithin();
        sync_focus_change_count = observer.focus_change_count();
      }),
      CheckVariable(sync_focus_within, false),
      CheckVariable(sync_focus_change_count, 0),
      ExpectFocusedWebUIElement("reload"));
}

class WebUIToolbarFocusUptoPinnedRtlInteractiveUiTest
    : public WebUIToolbarFocusUptoPinnedInteractiveUiTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebUIToolbarFocusUptoPinnedInteractiveUiTest::SetUpCommandLine(
        command_line);
    command_line->AppendSwitchASCII(switches::kForceUIDirection,
                                    switches::kForceDirectionRTL);
  }
};

// In RTL mode, right arrow should move to previous control, not next one.
// (and correspondingly for left arrow)
IN_PROC_BROWSER_TEST_F(WebUIToolbarFocusUptoPinnedRtlInteractiveUiTest,
                       KeyboardNavigation) {
  // Navigate to a URL so that back/forward buttons are enabled.
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  // Move mouse off of toolbar. Having the mouse over the reload button when a
  // page finishes loading may temporarily disable the reload button, making it
  // no longer focusable, which will cause walking through focusable elements to
  // skip over it, and the test will then fail.
  RunTestSequence(MoveMouseTo(ToolbarView::kToolbarElementId,
                              base::BindOnce([](ui::TrackedElement* el) {
                                return el->GetScreenBounds().bottom_center() +
                                       gfx::Vector2d(0, 3);
                              })));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  // Navigate back once so forward is enabled too.
  content::TestNavigationObserver back_nav_observer(
      browser()->GetTabStripModel()->GetActiveWebContents());
  chrome::BrowserCommandController::From(browser())->ExecuteCommand(IDC_BACK);
  back_nav_observer.Wait();

  RunTestSequence(
      // 1. Wait for toolbar to load.
      WaitForToolbarLoaded(),

      // Wait for Lit rendering to complete (until Back button is rendered in
      // shadow DOM).
      WaitForElementVisible(WebUIToolbarId(),
                            DeepQuery({"toolbar-app", "#back"})),

      // 2. Focus the toolbar using the browser command (Alt+Shift+T).
      Do(base::BindLambdaForTesting([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
      })),
      ExpectFocusedWebUIElement("back"),

      // 3. ArrowLeft to advance all the way to split-tabs button
      SendKeyPress(WebUIToolbarId(), ui::VKEY_LEFT),
      ExpectFocusedWebUIElement("forward"),
      SendKeyPress(WebUIToolbarId(), ui::VKEY_LEFT),
      ExpectFocusedWebUIElement("reload"),
      SendKeyPress(WebUIToolbarId(), ui::VKEY_LEFT),
      ExpectFocusedWebUIElement("home"),
      SendKeyPress(WebUIToolbarId(), ui::VKEY_LEFT),
      ExpectFocusedWebUIElement("split-tabs"),

      // Now ArrowRight should move back.
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("home"),
      SendKeyPress(WebUIToolbarId(), ui::VKEY_RIGHT),
      ExpectFocusedWebUIElement("reload"));
}

class WebUIToolbarWebViewInteractiveUiTest
    : public WebUIToolbarWebViewTestBase {};

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveUiTest,
                       ExtensionUserActionsPlumbing) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/title1.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), allowed_url));

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  content::WebContents* web_contents = web_view->GetWebContents();

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  scoped_refptr<const extensions::Extension> extension =
      LoadAndPinExtension(temp_dir, /*has_background_script=*/true);
  ASSERT_TRUE(extension);

  std::string extension_id = extension->id();

  // Retrieve the C++ ExtensionsContainer.
  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);

  auto wait_for_button_highlighted = [&](const std::string& id) {
    return base::test::RunUntil([&]() {
      return content::EvalJs(
                 web_contents,
                 base::StringPrintf(
                     "document.querySelector('toolbar-app').shadowRoot"
                     ".querySelector('#extensions').shadowRoot"
                     ".querySelector("
                     "'webui-toolbar-extension[data-key=\"%s\"]')"
                     ".shadowRoot.querySelector('toolbar-chip-button')"
                     ".hasAttribute('is-menu-open')",
                     id.c_str()))
          .ExtractBool();
    });
  };

  // 1. Test onClick plumbing for the extension.
  {
    ExtensionTestMessageListener listener("clicked");

    // Click the extension button.
    LeftClickExtensionButton(web_contents, extension_id);

    EXPECT_TRUE(listener.WaitUntilSatisfied());
  }

  // 2. Test onClick plumbing for the extensions menu button (id: "").
  {
    auto* coordinator = container->extensions_menu_coordinator_.get();
    ASSERT_TRUE(coordinator);
    EXPECT_FALSE(coordinator->IsShowing());

    // Click the extensions button (puzzle piece, id: "").
    LeftClickExtensionButton(web_contents, "");

    EXPECT_TRUE(
        base::test::RunUntil([&]() { return coordinator->IsShowing(); }));

    // Verify button becomes highlighted.
    EXPECT_TRUE(wait_for_button_highlighted(""));

    // Toggle it back off.
    LeftClickExtensionButton(web_contents, "");

    EXPECT_TRUE(
        base::test::RunUntil([&]() { return !coordinator->IsShowing(); }));
  }

  // 3. Test onContextMenu plumbing for the extension.
  {
    EXPECT_FALSE(container->context_menu_);

    // Trigger context menu event on the extension.
    RightClickExtensionButton(web_contents, extension_id);

    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return container->context_menu_ != nullptr; }));

    // Verify button becomes highlighted.
    EXPECT_TRUE(wait_for_button_highlighted(extension_id));
  }
}

enum class ControlType {
  kHome,
  kSplitTabs,
};

struct RightClickContextMenuTestParam {
  const char* test_name;
  ControlType control_type;
  const char* button_pref;
  const char* button_selector;
};

class WebUIToolbarRightClickContextMenuTest
    : public WebUIToolbarWebViewTestBase,
      public testing::WithParamInterface<RightClickContextMenuTestParam> {};

IN_PROC_BROWSER_TEST_P(WebUIToolbarRightClickContextMenuTest,
                       RightClickShowsContextMenu) {
  const auto& param = GetParam();

  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  PinButton(browser(), web_view, param.button_pref);
  EXPECT_TRUE(
      WaitForButtonVisible(web_view->GetWebContents(), param.button_selector));
  EXPECT_TRUE(
      content::ExecJs(web_view->GetWebContents(),
                      DispatchEventScript(param.button_selector, "MouseEvent",
                                          "contextmenu", "button: 2")));

  const std::unique_ptr<views::MenuRunner>* menu_runner = nullptr;
  switch (param.control_type) {
    case ControlType::kHome:
      menu_runner = &webui_toolbar_view->home_control_.menu_runner_;
      break;
    case ControlType::kSplitTabs:
      menu_runner = &webui_toolbar_view->split_tabs_control_.menu_runner_;
      break;
  }

  EXPECT_TRUE(base::test::RunUntil([&]() -> bool {
    return menu_runner->get() && (*menu_runner)->IsRunning();
  }));

  // Clean up
  if (menu_runner->get()) {
    (*menu_runner)->Cancel();
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebUIToolbarRightClickContextMenuTest,
    testing::Values(
        RightClickContextMenuTestParam{.test_name = "HomeButton",
                                       .control_type = ControlType::kHome,
                                       .button_pref = prefs::kShowHomeButton,
                                       .button_selector = "#home"},
        RightClickContextMenuTestParam{.test_name = "SplitTabsButton",
                                       .control_type = ControlType::kSplitTabs,
                                       .button_pref = prefs::kPinSplitTabButton,
                                       .button_selector = "split-tabs-button"}),
    [](const testing::TestParamInfo<RightClickContextMenuTestParam>& info) {
      return info.param.test_name;
    });

// Parameters for `WebUIToolbarButtonPressAndDragTest`.
struct DragTestParam {
  const char* test_name;
  const char* selector;
  const char* pref_name = nullptr;
};

// Tests that pressing and dragging downward on toolbar buttons opens their
// native context menu. Runs in `interactive_ui_tests` because native context
// menus opened via `views::MenuRunner` require window focus and mouse capture
// isolation.
class WebUIToolbarButtonPressAndDragTest
    : public WebUIToolbarWebViewTestBase,
      public testing::WithParamInterface<DragTestParam> {
 public:
  WebUIToolbarButtonPressAndDragTest()
      : WebUIToolbarWebViewTestBase(
            /*enabled=*/{features::kInitialWebUI, features::kWebUIReloadButton,
                         features::kWebUISplitTabsButton,
                         features::kWebUIHomeButton,
                         features::kWebUIBackForwardButton,
                         features::kSkipIPCChannelPausingForNonGuests,
                         features::kWebUIInProcessResourceLoadingV2},
            /*disabled=*/{}) {}
};

IN_PROC_BROWSER_TEST_P(WebUIToolbarButtonPressAndDragTest, PressAndDragDown) {
  const auto& param = GetParam();
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  ASSERT_TRUE(content::WaitForLoadStop(web_contents));
  content::WaitForCopyableViewInWebContents(web_contents);

  if (param.pref_name) {
    PinButton(browser(), web_view, param.pref_name);
  }

  if (std::string_view(param.test_name) == "Reload") {
    webui_toolbar_view->reload_control_.SetDevToolsStatus(
        /*is_dev_tools_connected=*/true);
  }

  if (std::string_view(param.test_name) == "Back" ||
      std::string_view(param.test_name) == "Forward") {
    // Navigate twice to ensure we have back/forward history.
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), GURL("chrome://newtab")));
    if (std::string_view(param.test_name) == "Forward") {
      chrome::GoBack(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
    }
  }

  ASSERT_TRUE(WaitForButtonVisible(web_contents, param.selector));

  // Wait for the inner icon button to be rendered and enabled (and for the
  // reload button to reflect that its context menu is enabled).
  const std::string ready_condition =
      std::string_view(param.test_name) == "Reload"
          ? base::StrCat({GetButtonIconJS(param.selector),
                          "?.disabled === false && ",
                          GetButtonIconJS(param.selector),
                          "?.shadowRoot?.querySelector('#button')"
                          "?.getAttribute('aria-haspopup') === 'true'"})
          : base::StrCat(
                {GetButtonIconJS(param.selector), "?.disabled === false"});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents, ready_condition).ExtractBool();
  }));

  // Identify the control to check for menu_runner.
  auto get_menu_runner = [&]() -> views::MenuRunner* {
    if (std::string_view(param.selector) == kReloadButtonSelector) {
      return webui_toolbar_view->reload_control_.menu_runner_.get();
    } else if (std::string_view(param.selector) == kHomeSelector) {
      return webui_toolbar_view->home_control_.menu_runner_.get();
    } else if (std::string_view(param.selector) == kBackSelector) {
      return webui_toolbar_view->back_control_.menu_runner_.get();
    } else if (std::string_view(param.selector) == kForwardSelector) {
      return webui_toolbar_view->forward_control_.menu_runner_.get();
    }
    return nullptr;
  };

  views::MenuRunner* initial_runner = get_menu_runner();
  EXPECT_TRUE(!initial_runner || !initial_runner->IsRunning());

  // Dispatch pointerdown followed by a downward pointermove by 10px on the
  // button with mock pointer capture functions installed on the target.
  // `base::StringPrintf` is used instead of `content::JsReplace` because
  // `GetButtonIconJS`, `kGetCoordinatesJS`, and
  // `AddMockPointerCaptureFunctions` return raw JavaScript code snippets rather
  // than string values to be quoted as JavaScript string literals.
  EXPECT_TRUE(content::ExecJs(
      web_contents,
      base::StringPrintf(
          "(() => { "
          "  const target = %s; "
          "  %s"
          "  %s"
          "  target.dispatchEvent(new PointerEvent('pointerdown', "
          "      {bubbles: true, cancelable: true, view: window, "
          "       pointerType: 'mouse', clientX: x, clientY: y, "
          "       detail: 1, button: 0})); "
          "  target.dispatchEvent(new PointerEvent('pointermove', "
          "      {bubbles: true, cancelable: true, view: window, "
          "       pointerType: 'mouse', clientX: x, clientY: y + 10})); "
          "})();",
          GetButtonIconJS(param.selector).c_str(), kGetCoordinatesJS,
          AddMockPointerCaptureFunctions("target").c_str())));

  // The menu should open immediately.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    views::MenuRunner* runner = get_menu_runner();
    return runner && runner->IsRunning();
  }));

  if (std::string_view(param.selector) == kBackSelector) {
    auto* adapter = static_cast<views::MenuModelAdapter*>(
        webui_toolbar_view->back_control_.menu_model_.menu_model_delegate());
    ASSERT_NE(adapter, nullptr);
    EXPECT_TRUE(adapter->triggerable_event_flags() &
                ui::EF_MIDDLE_MOUSE_BUTTON);
  } else if (std::string_view(param.selector) == kForwardSelector) {
    auto* adapter = static_cast<views::MenuModelAdapter*>(
        webui_toolbar_view->forward_control_.menu_model_.menu_model_delegate());
    ASSERT_NE(adapter, nullptr);
    EXPECT_TRUE(adapter->triggerable_event_flags() &
                ui::EF_MIDDLE_MOUSE_BUTTON);
  }

  // Clean up.
  get_menu_runner()->Cancel();
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebUIToolbarButtonPressAndDragTest,
    testing::Values(
        DragTestParam{.test_name = "Reload", .selector = kReloadButtonSelector},
        DragTestParam{.test_name = "Home",
                      .selector = kHomeSelector,
                      .pref_name = prefs::kShowHomeButton},
        DragTestParam{.test_name = "Back", .selector = kBackSelector},
        DragTestParam{.test_name = "Forward",
                      .selector = kForwardSelector,
                      .pref_name = prefs::kShowForwardButton}),
    [](const testing::TestParamInfo<DragTestParam>& info) {
      return info.param.test_name;
    });

// Fixture for full WebUI toolbar (`features::kWebUIToolbar`) overflow tests.
// Forces `--force-prefers-reduced-motion` until crbug.com/556290452 is
// resolved; do not use for tests that expect animations.
class WebUIToolbarFullyEnabledInteractiveUiTest
    : public WebUIToolbarWebViewTestBase {
 public:
  WebUIToolbarFullyEnabledInteractiveUiTest() {
    feature_list_.InitAndEnableFeature(features::kWebUIToolbar);
  }
  ~WebUIToolbarFullyEnabledInteractiveUiTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebUIToolbarWebViewTestBase::SetUpCommandLine(command_line);
    // Animations can make overflow tests flaky, since element bounds change
    // while animating, making clicking on the overflow button tricky.
    //
    // TODO(crbug.com/556290452): Make overflow work correctly with animations,
    // and add tests for overflow with animations enabled.
    command_line->AppendSwitch(switches::kForcePrefersReducedMotion);
  }

  // Waits until the overflow button location is available and up to date with
  // the DOM, clicks it, and spins until the menu is created.
  [[nodiscard]] OverflowMenu* OpenOverflowMenu(
      BrowserWindowInterface* browser_instance = nullptr) {
    BrowserWindowInterface* target_browser =
        browser_instance ? browser_instance : browser();
    content::WebContents* web_contents = GetWebUIWebContents(target_browser);
    gfx::Point screen_point;
    // Wait until the tracked element is visible and its screen bounds match the
    // overflow button's current DOM bounds, since a preceding layout change can
    // shift an already-visible overflow button before TrackedElementManager
    // delivers the post-layout update.
    if (!base::test::RunUntil([&]() -> bool {
          if (!GetTrackedElement(kToolbarOverflowButtonElementId,
                                 target_browser)) {
            return false;
          }
          const content::EvalJsResult result = content::EvalJs(
              web_contents,
              "(() => {"
              "  const el = document.querySelector('toolbar-app')"
              "      ?.shadowRoot?.querySelector('#overflow');"
              "  if (!el) return [];"
              "  const r = el.getBoundingClientRect();"
              "  return [r.x, r.y, r.width, r.height];"
              "})()");
          if (!result.is_ok()) {
            return false;
          }
          const base::ListValue& bounds = result.ExtractList();
          if (bounds.size() != 4) {
            return false;
          }
          gfx::Rect expected_bounds = gfx::ToRoundedRect(
              gfx::RectF(static_cast<float>(bounds[0].GetDouble()),
                         static_cast<float>(bounds[1].GetDouble()),
                         static_cast<float>(bounds[2].GetDouble()),
                         static_cast<float>(bounds[3].GetDouble())));
          if (expected_bounds.IsEmpty()) {
            return false;
          }
          expected_bounds.Offset(
              web_contents->GetContainerBounds().OffsetFromOrigin());
          // Re-fetch after `content::EvalJs()` since its nested run loop can
          // process Mojo visibility IPCs that destroy `TrackedElementWebUI`.
          ui::TrackedElement* overflow_element = GetTrackedElement(
              kToolbarOverflowButtonElementId, target_browser);
          if (!overflow_element ||
              overflow_element->GetScreenBounds() != expected_bounds) {
            return false;
          }
          screen_point = overflow_element->GetScreenBounds().CenterPoint();
          return true;
        })) {
      return nullptr;
    }

    // Click on overflow button.
    if (!ui_test_utils::SendMouseMoveSync(screen_point) ||
        !ui_test_utils::SendMouseEventsSync(
            ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP)) {
      return nullptr;
    }

    WebUIOverflowButton* overflow_button =
        &GetWebUIToolbar(target_browser)->overflow_button_for_testing();
    // Wait for overflow menu to appear.
    if (!base::test::RunUntil([&]() -> bool {
          auto* menu = overflow_button->overflow_menu_for_testing();
          return menu && menu->IsMenuRunning();
        })) {
      return nullptr;
    }

    return overflow_button->overflow_menu_for_testing();
  }

  // Simulates a mouse click on the MenuItemView labelled with the string
  // `label_id` within `overflow_menu`, and waits for the menu to close.
  // `overflow_menu` must belong to `browser_instance`, if non-null, or
  // browser() otherwise.
  [[nodiscard]] bool ClickOverflowMenuItem(
      OverflowMenu& overflow_menu,
      int label_id,
      BrowserWindowInterface* browser_instance = nullptr) {
    BrowserWindowInterface* target_browser =
        browser_instance ? browser_instance : browser();
    views::MenuItemView* root_item = overflow_menu.root_menu_item();
    if (!root_item || !root_item->GetSubmenu()) {
      return false;
    }

    // Menu item titles have accelerators removed, so remove them from the
    // string being searched for as well.
    const std::u16string title =
        chrome::GetCleanText(l10n_util::GetStringUTF16(label_id));
    views::MenuItemView* item = nullptr;
    for (views::MenuItemView* menu_item :
         root_item->GetSubmenu()->GetMenuItems()) {
      if (menu_item->title() == title) {
        item = menu_item;
        break;
      }
    }
    if (!item || !item->GetVisible()) {
      return false;
    }

    gfx::Point center = item->GetBoundsInScreen().CenterPoint();
    if (!ui_test_utils::SendMouseMoveSync(center) ||
        !ui_test_utils::SendMouseEventsSync(
            ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP)) {
      return false;
    }

    WebUIOverflowButton* overflow_button =
        &GetWebUIToolbar(target_browser)->overflow_button_for_testing();
    // Wait for overflow menu to fully close.
    return base::test::RunUntil([&]() -> bool {
      return !overflow_button->overflow_menu_for_testing();
    });
  }

  // Clicks the avatar item on `overflow_menu` (which must belong to
  // `target_browser`) and checks that the profile menu is shown anchored to the
  // avatar button, which stays visible until the menu is closed. Expects the
  // forward button to stay overflowed.
  void ClickOverflowMenuAvatarButtonAndCheckProfileMenu(
      OverflowMenu& overflow_menu,
      BrowserWindowInterface* target_browser) {
    // Click the avatar button in the overflow menu and wait for the overflow
    // menu to close.
    ASSERT_TRUE(ClickOverflowMenuItem(
        overflow_menu, IDS_OVERFLOW_MENU_ITEM_TEXT_PROFILE, target_browser));

    // The button is hidden when the overflow menu item is clicked, so the
    // browser has to ask the WebUI to display it before the profile menu can be
    // anchored to it.
    ASSERT_TRUE(WaitForTrackedElementVisible(kToolbarAvatarButtonElementId,
                                             target_browser));

    // The profile menu should be shown once the button becomes visible.
    ProfileMenuCoordinator* const profile_menu_coordinator =
        ProfileMenuCoordinator::From(target_browser);
    ASSERT_TRUE(profile_menu_coordinator);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() -> bool { return profile_menu_coordinator->IsShowing(); }));

    // The profile menu must be anchored to the button itself. The element is
    // looked up again here rather than reusing the one above, since showing the
    // menu may have destroyed and recreated it.
    ui::TrackedElement* avatar_element = WaitForTrackedElementVisible(
        kToolbarAvatarButtonElementId, target_browser);
    ASSERT_TRUE(avatar_element);
    ProfileMenuViewBase* const profile_menu =
        profile_menu_coordinator->GetProfileMenuViewBaseForTesting();
    ASSERT_TRUE(profile_menu);
    EXPECT_EQ(profile_menu->GetAnchorRect(), avatar_element->GetScreenBounds());

    // The button must stay visible for as long as the profile menu is anchored
    // to it, even though it would otherwise overflow at this window size.
    EXPECT_TRUE(WaitForTrackedElements(
        {kToolbarOverflowButtonElementId, kToolbarAvatarButtonElementId},
        {kToolbarForwardButtonElementId}, target_browser));

    // Closing the profile menu should allow the button to overflow again.
    profile_menu->GetWidget()->Close();
    EXPECT_TRUE(WaitForTrackedElements(
        {kToolbarOverflowButtonElementId},
        {kToolbarForwardButtonElementId, kToolbarAvatarButtonElementId},
        target_browser));
  }

  // Waits until the avatar button in `target_browser`'s WebUI toolbar has the
  // label mode `label_mode` (see LabelMode in avatar_button.ts), and its label
  // text is displayed if and only if `expect_text_displayed` is true.
  [[nodiscard]] bool WaitForAvatarLabelMode(
      BrowserWindowInterface* target_browser,
      std::string_view label_mode,
      bool expect_text_displayed) {
    static constexpr char kGetAvatarLabelStateScript[] = R"(
      (() => {
        const app = document.querySelector('toolbar-app');
        const avatar = app?.shadowRoot?.querySelector('#avatar');
        const text = avatar?.shadowRoot?.querySelector('#text');
        if (!text) {
          return '';
        }
        const displayed = getComputedStyle(text).display !== 'none' &&
            getComputedStyle(text).visibility !== 'hidden';
        return avatar.getAttribute('label-mode') + ':' + displayed;
      })()
    )";
    const std::string expected = base::StrCat(
        {label_mode, ":", expect_text_displayed ? "true" : "false"});
    return base::test::RunUntil([&]() -> bool {
      return content::EvalJs(GetWebUIWebContents(target_browser),
                             kGetAvatarLabelStateScript)
                 .ExtractString() == expected;
    });
  }

  // Waits until the pinned toolbar actions, from left to right, match
  // `expected`: a comma-separated list of "<action>:<visible|hidden>" entries,
  // where <action> is either the integer value of a mojom PinnedToolbarAction,
  // or "divider".
  [[nodiscard]] bool WaitForPinnedActionsState(const std::string& expected) {
    static constexpr char kGetPinnedActionsScript[] = R"(
      (() => {
        const app = document.querySelector('toolbar-app');
        const pinnedActions =
            app?.shadowRoot?.querySelector('#pinnedToolbarActions');
        if (!pinnedActions) {
          return '';
        }
        const actions = pinnedActions.getActions();
        return actions.map(el => {
          const name = el.isDivider ? 'divider' : String(el.state?.action);
          const hidden = el.classList.contains('overflow-display-none');
          return name + (hidden ? ':hidden' : ':visible');
        }).join(',');
      })()
    )";
    return base::test::RunUntil([&]() -> bool {
      return content::EvalJs(GetWebUIWebContents(), kGetPinnedActionsScript)
                 .ExtractString() == expected;
    });
  }

  // Opens the side panel with the given ID, and waits for it to be shown.
  [[nodiscard]] bool ShowSidePanel(SidePanelEntryId id) {
    auto* const side_panel_ui = SidePanelUI::From(browser());
    side_panel_ui->Show(id);
    return base::test::RunUntil([&]() {
      return side_panel_ui->IsSidePanelEntryShowing(SidePanelEntryKey(id));
    });
  }

  // A single item expected to be found in the overflow menu, for use with
  // CheckOverflowMenu().
  struct OverflowMenuItemInfo {
    // The expected type of the item. Only separators and commands are
    // currently expected to appear on the overflow menu.
    ui::MenuModel::ItemType type = ui::MenuModel::ItemType::TYPE_COMMAND;

    // String ID of the expected label of the item. Ignored for separators.
    int label_id = -1;

    // Whether the item is expected to be enabled. Ignored for separators.
    bool enabled = true;
  };

  // Convenience value for expected separators.
  static constexpr OverflowMenuItemInfo kSeparator{
      .type = ui::MenuModel::ItemType::TYPE_SEPARATOR,
      .label_id = -1,
      .enabled = true};

  // Checks that `overflow_menu` contains exactly `expected_menu_items`.
  //
  // If `expect_avatar_button_if_not_chromeos` is true, a separator and the
  // avatar button are appended to the expected items, except on ChromeOS,
  // where the avatar button isn't displayed on the toolbar of normal profiles.
  // Tests of the cases where ChromeOS does display the avatar button need to
  // pass false and include the separator and avatar button in
  // `expected_menu_items` themselves.
  void CheckOverflowMenu(const OverflowMenu& overflow_menu,
                         std::vector<OverflowMenuItemInfo> expected_menu_items,
                         bool expect_avatar_button_if_not_chromeos) {
#if !BUILDFLAG(IS_CHROMEOS)
    if (expect_avatar_button_if_not_chromeos) {
      expected_menu_items.push_back(kSeparator);
      expected_menu_items.push_back(
          {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_PROFILE});
    }
#endif  // !BUILDFLAG(IS_CHROMEOS)

    const ui::SimpleMenuModel* menu_model =
        overflow_menu.menu_model_for_testing();
    ASSERT_TRUE(menu_model);
    ASSERT_EQ(menu_model->GetItemCount(), expected_menu_items.size());

    for (size_t i = 0; i < expected_menu_items.size(); ++i) {
      SCOPED_TRACE(i);
      const OverflowMenuItemInfo& expected_item = expected_menu_items[i];
      EXPECT_EQ(menu_model->GetTypeAt(i), expected_item.type);

      // If the actual menu item is a separator, no need to check the other
      // fields. If the expected menu item is a separator, but the actual is
      // not, comparing the actual label ID field to the expected one (-1) will
      // output the actual value, which may have some value.
      if (menu_model->GetTypeAt(i) == ui::MenuModel::ItemType::TYPE_SEPARATOR) {
        continue;
      }

      // Labels of menu items have accelerators removed, so remove them from
      // the expected strings as well. Most expected strings don't have
      // accelerators, but it does no harm to unconditionally strip them.
      EXPECT_EQ(menu_model->GetLabelAt(i),
                chrome::GetCleanText(
                    l10n_util::GetStringUTF16(expected_item.label_id)));
      EXPECT_EQ(menu_model->IsEnabledAt(i), expected_item.enabled);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Test the contents of the overflow menu when all overflowable items overflow.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuOverflowAllItemsOverflow) {
  // Enable the home and split-tabs buttons.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);

  // Wait until all three overflowable buttons are visible. This step is
  // necessary to avoid any races between causing all elements to be overflowed
  // and enabling the buttons.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarForwardButtonElementId, kToolbarHomeButtonElementId,
       kToolbarSplitTabsToolbarButtonElementId}));

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for the forward, home, split-tabs, and avatar buttons to be hidden and
  // the overflow button to be visible.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarHomeButtonElementId,
       kToolbarSplitTabsToolbarButtonElementId,
       kToolbarAvatarButtonElementId}));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check that the overflow menu has the expected buttons in the expected
  // order, and nothing else. The forward, home, and split tabs buttons should
  // be shown on all platforms.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_HOME},
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_SPLIT_VIEW}},
      /*expect_avatar_button_if_not_chromeos=*/true));
}

// Test the contents of the overflow menu when only some overflowable items
// overflow.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuOverflowSomeItemsOverflow) {
  // Enable the home and split-tabs buttons.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);

  // Wait until all three overflowable buttons are visible. This step is
  // necessary to avoid any races between causing all elements to be overflowed
  // and enabling the buttons.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarForwardButtonElementId, kToolbarHomeButtonElementId,
       kToolbarSplitTabsToolbarButtonElementId}));

  // The width needed for the spacer to cause the home and forward buttons to
  // overflow, but leave higher priority controls visible.
  //
  // To calculate this, we call into Javascript, and set the home button and all
  // controls of higher priority than it to their preferred widths. All lower
  // priority controls are set to their min widths. The spacer size we need is
  // then the client width of the window, less the current width of the toolbar,
  // plus 1, to cause the home button to overflow. Since we need to display the
  // overflow button, too, that should cause the home button to overflow as
  // well. This logic assumes there are no lower priority overflowable buttons.
  // It also assumes the overflow button is not displayed at the default window
  // width.
  int needed_spacer_width = content::EvalJs(GetWebUIWebContents(), R"(
        (() => {
          const app = document.querySelector('toolbar-app');
          const controls = app.getResponsiveControls();
          let seenHomeButton = false;
          for (const control of controls) {
            if (!control.shouldBeShown()) {
              continue;
            }
            if (seenHomeButton) {
              control.setToMinWidth();
            } else {
              control.setToPreferredWidth();
              if (control.id === 'home') {
                seenHomeButton = true;
              }
            }
          }
          const neededSpacerWidth = Math.round(
              window.innerWidth - app.getBoundingClientRect().width + 1);
          // Restore original layout. Not strictly necessary.
          app.layoutResponsiveControls();
          return neededSpacerWidth;
        })()
      )")
                                .ExtractInt();

  // Set spacer width to `needed_spacer_width`, hiding forward and home controls
  // (and anything of lower priority). a couple pixels of padding will likely be
  // added around the spacer as well, but not enough to cause anything else to
  // overflow.
  ASSERT_EQ(SetSpacerWidth(needed_spacer_width), true);

  // Wait for forward and home buttons to be hidden, and split-tabs and overflow
  // button to be visible.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId,
       kToolbarSplitTabsToolbarButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarHomeButtonElementId}));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check that the overflow menu has only home and forward items.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {{.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_HOME}},
      /*expect_avatar_button_if_not_chromeos=*/false));
}

// Test that clicking the home item on the overflow menu works.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuClickHomeButton) {
  const GURL kHomePageUrl("data:text/plain,Home Page");
  browser()->GetProfile()->GetPrefs()->SetString(prefs::kHomePage,
                                                 kHomePageUrl.spec());
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kHomePageIsNewTabPage,
                                                  false);

  // Enable the home button.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);

  // Wait until home and forward buttons are visible. This step is necessary to
  // avoid any races between causing all elements to be overflowed and enabling
  // the home button.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarForwardButtonElementId, kToolbarHomeButtonElementId}));

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for forward, home, and avatar buttons to be hidden and overflow button
  // to be visible.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarHomeButtonElementId,
       kToolbarAvatarButtonElementId}));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check that the overflow menu has the expected buttons in the expected
  // order, and nothing else. Forward and home should be shown on all
  // platforms.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_HOME}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  // Click the home button in the overflow menu and wait for navigation to
  // commit.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::TestNavigationObserver navigation_observer(web_contents);
  ASSERT_TRUE(
      ClickOverflowMenuItem(*overflow_menu, IDS_OVERFLOW_MENU_ITEM_TEXT_HOME));
  navigation_observer.Wait();
  EXPECT_EQ(web_contents->GetLastCommittedURL(), kHomePageUrl);
}

// Test that clicking the forward menu item on the overflow menu works.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuClickForwardButton) {
  const GURL kSecondUrl("data:text/plain,Second");

  // Get the original URL, which should not match `kSecondUrl`.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  const GURL initial_url = web_contents->GetLastCommittedURL();
  CHECK_NE(initial_url, kSecondUrl);

  // Navigate to `kSecondUrl`.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kSecondUrl));

  // Press the back button, and check that we return to the original URL. This
  // should result in the forward button being enabled, though we only check the
  // forward button on the overflow menu is enabled.
  content::TestNavigationObserver back_observer(web_contents);
  chrome::BrowserCommandController::From(browser())->ExecuteCommand(IDC_BACK);
  back_observer.Wait();
  EXPECT_EQ(web_contents->GetLastCommittedURL(), initial_url);

  // Wait until the WebUI knows the forward button should be enabled. The test
  // would probably always pass without this, but it may technically be possible
  // for the click on the overflow button to reach Javascript before the
  // instruction to enable the forward button.
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const forwardButton = app.shadowRoot.querySelector('#forward');
            return forwardButton.state.enabled;
          })()
        )")
        .ExtractBool();
  }));

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for forward and avatar buttons to be hidden and overflow button to be
  // visible.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarAvatarButtonElementId}));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check that the overflow menu has the forward button, and, on platforms
  // other than ChromeOS, a separator and the profile button.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu, {{.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  // Click the forward button in the overflow menu and wait for navigation to
  // commit.
  content::TestNavigationObserver forward_observer(web_contents);
  ASSERT_TRUE(ClickOverflowMenuItem(*overflow_menu,
                                    IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD));
  forward_observer.Wait();
  // Make sure the expected URL committed.
  EXPECT_EQ(web_contents->GetLastCommittedURL(), kSecondUrl);
}

// Test clicking the split-tabs button when it appears on the overflow menu.
// Clicking it once should split the tab. Clicking it again should force the
// icon to be visible and show a menu anchored at the split-tabs button's
// location. Closing the menu should hide the button again, due to the same lack
// of space that made it show on the overflow menu in the first place.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuClickSplitTabsButton) {
  // Pin the split-tabs button.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);

  // Wait until split-tabs button is visible initially.
  ASSERT_TRUE(
      WaitForTrackedElements({kToolbarSplitTabsToolbarButtonElementId}));

  // Force all overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for split-tabs and avatar buttons to be hidden and overflow button to
  // be visible.
  ASSERT_TRUE(WaitForTrackedElements({kToolbarOverflowButtonElementId},
                                     {kToolbarSplitTabsToolbarButtonElementId,
                                      kToolbarAvatarButtonElementId}));

  // Open the overflow menu.
  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // The overflow menu should have the forward and split-tabs buttons, and, on
  // platforms other than ChromeOS, a separator and the avatar button.
  const std::vector<OverflowMenuItemInfo> expected_menu_items = {
      // The forward button should be disabled, since the back button has never
      // been pressed.
      {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
      {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_SPLIT_VIEW}};
  ASSERT_NO_FATAL_FAILURE(
      CheckOverflowMenu(*overflow_menu, expected_menu_items,
                        /*expect_avatar_button_if_not_chromeos=*/true));

  // First press: Click split-tabs item on the overflow menu.
  ASSERT_TRUE(ClickOverflowMenuItem(*overflow_menu,
                                    IDS_OVERFLOW_MENU_ITEM_TEXT_SPLIT_VIEW));

  // Wait for the active tab to be split.
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    auto* tab_strip_model = browser()->GetTabStripModel();
    return tab_strip_model && tab_strip_model->GetActiveTab() &&
           tab_strip_model->GetActiveTab()->IsSplit();
  }));

  // Expect the split-tabs button itself to remain overflowed / not-visible.
  EXPECT_TRUE(WaitForTrackedElements({kToolbarOverflowButtonElementId},
                                     {kToolbarSplitTabsToolbarButtonElementId,
                                      kToolbarAvatarButtonElementId}));

  // Open the overflow menu a second time. Its contents should not have changed.
  overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);
  ASSERT_NO_FATAL_FAILURE(
      CheckOverflowMenu(*overflow_menu, expected_menu_items,
                        /*expect_avatar_button_if_not_chromeos=*/true));

  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  WebUISplitTabsControl* split_tabs_control =
      &webui_toolbar_view->split_tabs_control_for_testing();

  // Second press: Click split-tabs item on the overflow menu again.
  ASSERT_TRUE(ClickOverflowMenuItem(*overflow_menu,
                                    IDS_OVERFLOW_MENU_ITEM_TEXT_SPLIT_VIEW));

  // Expect second press to both show the split-tabs button and trigger menu
  // creation.
  ui::TrackedElement* split_tabs_element =
      WaitForTrackedElementVisible(kToolbarSplitTabsToolbarButtonElementId);
  ASSERT_TRUE(split_tabs_element);

  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    auto* menu_runner = split_tabs_control->menu_runner_for_testing();
    if (!menu_runner || !menu_runner->IsRunning()) {
      return false;
    }
    // Close the menu as soon as it's observed.
    menu_runner->Cancel();
    return true;
  }));

  // Close the menu and verify that the split-tabs button is hidden again.
  if (split_tabs_control->menu_runner_for_testing()) {
    split_tabs_control->menu_runner_for_testing()->Cancel();
  }
  // Verify that the split-tabs button is hidden again, in response to closing
  // the menu.
  EXPECT_TRUE(
      WaitForTrackedElementHidden(kToolbarSplitTabsToolbarButtonElementId));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuClickBatterySaverButton) {
  if (!IsBatterySaverButtonSupported()) {
    GTEST_SKIP()
        << "The battery saver button is not supported on this platform.";
  }

  // Enable the battery saver button.
  EnableBatterySaverButton();

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for forward and battery saver buttons to be hidden and overflow button
  // to be visible.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarBatterySaverButtonElementId}));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check that the overflow menu has forward, a separator, and battery saver,
  // in that order. Platforms other than ChromeOS also have the avatar button
  // (and another separator before it).
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       kSeparator,
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_ENERGY_SAVER}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  // Click the battery saver button in the overflow menu and wait for the
  // overflow menu to close.
  ASSERT_TRUE(ClickOverflowMenuItem(*overflow_menu,
                                    IDS_OVERFLOW_MENU_ITEM_TEXT_ENERGY_SAVER));

  // The button is hidden when the overflow menu item is clicked, so the browser
  // has to ask the WebUI to display it before the bubble can be anchored to it.
  ASSERT_TRUE(
      WaitForTrackedElementVisible(kToolbarBatterySaverButtonElementId));

  WebUIBatterySaverControl& battery_saver_control =
      GetWebUIToolbarWebView(browser())->battery_saver_control_for_testing();

  // The bubble should be shown once the button becomes visible.
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return battery_saver_control.bubble_for_testing() != nullptr;
  }));

  // The bubble must be anchored to the button itself, rather than falling back
  // to the toolbar as a whole. The element is looked up again here rather than
  // reusing the one above, since showing the bubble may have destroyed and
  // recreated it.
  ui::TrackedElement* battery_saver_element =
      WaitForTrackedElementVisible(kToolbarBatterySaverButtonElementId);
  ASSERT_TRUE(battery_saver_element);
  views::BubbleDialogModelHost* bubble =
      battery_saver_control.bubble_for_testing();
  EXPECT_EQ(bubble->GetAnchorRect(), battery_saver_element->GetScreenBounds());

  // The button must stay visible for as long as the bubble is anchored to it,
  // even though it would otherwise overflow at this window size.
  EXPECT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId, kToolbarBatterySaverButtonElementId},
      {kToolbarForwardButtonElementId}));

  // Closing the bubble should allow the button to overflow again.
  bubble->Close();
  EXPECT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarBatterySaverButtonElementId}));
}

// Test clicking the media button when it appears on the overflow menu.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuClickMediaButtonEnabled) {
  // The media button isn't supported on all platforms. There is no single
  // #define for it, so check it at runtime, rather than redundantly hard-coding
  // a list of platforms that can become outdated.
  if (!IsMediaButtonSupported()) {
    GTEST_SKIP() << "The media button is not supported on this platform.";
  }

  // Show the media button.
  ShowMediaButton();

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for forward and media buttons to be hidden and overflow button
  // to be visible.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarMediaButtonElementId}));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check that the overflow menu has forward, a separator, and media controls,
  // in that order.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       kSeparator,
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_MEDIA_CONTROLS}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  // Click the media button in the overflow menu and wait for the
  // overflow menu to close.
  ASSERT_TRUE(ClickOverflowMenuItem(
      *overflow_menu, IDS_OVERFLOW_MENU_ITEM_TEXT_MEDIA_CONTROLS));

  // The button is hidden when the overflow menu item is clicked, so the browser
  // has to ask the WebUI to display it before the dialog can be anchored to it.
  ASSERT_TRUE(WaitForTrackedElementVisible(kToolbarMediaButtonElementId));

  // The dialog should be shown once the button becomes visible.
  ASSERT_TRUE(base::test::RunUntil(
      []() -> bool { return MediaDialogView::IsShowing(); }));

  // The dialog must be anchored to the button itself, rather than falling back
  // to the toolbar as a whole. The element is looked up again here rather than
  // reusing the one above, since showing the dialog may have destroyed and
  // recreated it.
  ui::TrackedElement* media_element =
      WaitForTrackedElementVisible(kToolbarMediaButtonElementId);
  ASSERT_TRUE(media_element);
  EXPECT_EQ(MediaDialogView::GetDialogViewForTesting()->GetAnchorRect(),
            media_element->GetScreenBounds());

  // The button must stay visible for as long as the dialog is anchored to it,
  // even though it would otherwise overflow at this window size.
  EXPECT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId, kToolbarMediaButtonElementId},
      {kToolbarForwardButtonElementId}));

  // Closing the dialog should allow the button to overflow again.
  MediaDialogView::HideDialog();
  EXPECT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarMediaButtonElementId}));
}

// Test that when the media button is shown but disabled (greyed out), it
// appears on the overflow menu but is marked as disabled.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuMediaButtonDisabled) {
  // The media button isn't supported on all platforms. There is no single
  // #define for it, so check it at runtime, rather than redundantly hard-coding
  // a list of platforms that can become outdated.
  if (!IsMediaButtonSupported()) {
    GTEST_SKIP() << "The media button is not supported on this platform.";
  }

  // Show the media button, then disable it.
  ShowMediaButton();
  DisableMediaButton();

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for forward and media buttons to be hidden and overflow button
  // to be visible.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarMediaButtonElementId}));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check that the overflow menu contains the media button, but it is disabled.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       kSeparator,
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_MEDIA_CONTROLS,
        .enabled = false}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  // Close the menu. Not strictly needed, but seems a good idea.
  overflow_menu->root_menu_item()->Cancel();
}

// Test that clicking a pinned action (the Downloads button) on the overflow
// menu works.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuClickPinnedActionsButton) {
  // Pin the download action so it appears in the toolbar.
  PinnedToolbarActionsModel::Get(browser()->GetProfile())
      ->UpdatePinnedState(kActionShowDownloads, true);

  auto wait_for_downloads_visible = [&](bool expected_visible) {
    std::string script = content::JsReplace(
        R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const pinnedActions =
                app?.shadowRoot?.querySelector('#pinnedToolbarActions');
            const actions = pinnedActions ? pinnedActions.getActions() : [];
            return actions.some(el => el.state?.action === $1 &&
                el.classList.contains('overflow-display-none') !== $2);
          })()
        )",
        static_cast<int>(
            toolbar_ui_api::mojom::PinnedToolbarAction::kShowDownloads),
        expected_visible);
    return base::test::RunUntil([&]() -> bool {
      return content::EvalJs(GetWebUIWebContents(), script).ExtractBool();
    });
  };

  // Wait until the pinned download action button is displayed in WebUI toolbar.
  ASSERT_TRUE(wait_for_downloads_visible(true));

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait until WebUI has hidden the download action due to overflow.
  ASSERT_TRUE(wait_for_downloads_visible(false));

  // Wait for overflow button to be displayed. This may not be the case
  // immediately, since the wait for the downloads button to be hidden, as
  // observed in Javascript, may complete before the TrackedElementManager has
  // been informed of the new state of the toolbar.
  ASSERT_TRUE(WaitForTrackedElementVisible(kToolbarOverflowButtonElementId));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check menu model contents: Forward, <divider>, Downloads. Platforms other
  // than ChromeOS also have the avatar button (and another separator before
  // it).
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       kSeparator,
       {.label_id = IDS_SHOW_DOWNLOADS}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  // Click the download action item in the overflow menu and wait for navigation
  // to the downloads page to commit.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::TestNavigationObserver downloads_observer(web_contents);
  ASSERT_TRUE(ClickOverflowMenuItem(*overflow_menu, IDS_SHOW_DOWNLOADS));
  downloads_observer.Wait();

  EXPECT_EQ(web_contents->GetLastCommittedURL(),
            GURL(chrome::kChromeUIDownloadsURL));
}

// Test that a popped-out action with an open side panel is never overflowed,
// while a pinned action and the divider after it are.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuPoppedOutSidePanelAction) {
  constexpr int kDownloads = static_cast<int>(
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowDownloads);
  constexpr int kReadingList = static_cast<int>(
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowReadingList);

  // Pin the download action so it appears in the toolbar.
  PinnedToolbarActionsModel::Get(browser()->GetProfile())
      ->UpdatePinnedState(kActionShowDownloads, true);

  // Open the reading list side panel, which pops out the reading list action.
  // The reading list action is pinnable, so could appear on the overflow menu
  // if it were overflowed.
  ASSERT_TRUE(ShowSidePanel(SidePanelEntryId::kReadingList));

  // Wait for the pinned download action, the divider, and the popped-out
  // reading list action to all be displayed.
  ASSERT_TRUE(WaitForPinnedActionsState(base::StringPrintf(
      "%d:visible,divider:visible,%d:visible", kDownloads, kReadingList)));

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // The download action and the divider should be hidden. The reading list
  // action has an open side panel, so should remain visible.
  ASSERT_TRUE(WaitForPinnedActionsState(base::StringPrintf(
      "%d:hidden,divider:hidden,%d:visible", kDownloads, kReadingList)));

  // Wait for overflow button to be displayed. This may not be the case
  // immediately, since the wait above may complete before the
  // TrackedElementManager has been informed of the new state of the toolbar.
  ASSERT_TRUE(WaitForTrackedElementVisible(kToolbarOverflowButtonElementId));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check menu.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       kSeparator,
       {.label_id = IDS_SHOW_DOWNLOADS}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  // Close the menu. Not strictly needed, but seems a good idea.
  overflow_menu->root_menu_item()->Cancel();
}

// Test that a pinned action with an open side panel is never overflowed, and
// that the divider to its right is displayed as well, even when other pinned
// actions are overflowed. Once the side panel is closed, the action should
// overflow as well.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuPinnedSidePanelAction) {
  constexpr int kDownloads = static_cast<int>(
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowDownloads);
  constexpr int kReadingList = static_cast<int>(
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowReadingList);

  // Pin the download and reading list actions so they appear in the toolbar,
  // in that order.
  PinnedToolbarActionsModel* pinned_actions_model =
      PinnedToolbarActionsModel::Get(browser()->GetProfile());
  pinned_actions_model->UpdatePinnedState(kActionShowDownloads, true);
  pinned_actions_model->UpdatePinnedState(kActionSidePanelShowReadingList,
                                          true);

  // Open the reading list side panel.
  ASSERT_TRUE(ShowSidePanel(SidePanelEntryId::kReadingList));

  // Wait for both pinned actions and the divider to be displayed. The reading
  // list action is pinned, so should not also be popped out.
  ASSERT_TRUE(WaitForPinnedActionsState(base::StringPrintf(
      "%d:visible,%d:visible,divider:visible", kDownloads, kReadingList)));

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // The download action should be hidden. The reading list action has an open
  // side panel, so should remain visible, as should the divider to its right.
  ASSERT_TRUE(WaitForPinnedActionsState(base::StringPrintf(
      "%d:hidden,%d:visible,divider:visible", kDownloads, kReadingList)));

  // Wait for overflow button to be displayed. This may not be the case
  // immediately, since the wait above may complete before the
  // TrackedElementManager has been informed of the new state of the toolbar.
  ASSERT_TRUE(WaitForTrackedElementVisible(kToolbarOverflowButtonElementId));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check menu.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       kSeparator,
       {.label_id = IDS_SHOW_DOWNLOADS}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  // Close the menu, and wait for it to be fully closed.
  overflow_menu->root_menu_item()->Cancel();
  WebUIOverflowButton* overflow_button =
      &GetWebUIToolbar()->overflow_button_for_testing();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() -> bool { return !overflow_button->overflow_menu_for_testing(); }));

  // Close the side panel. Both pinned actions and the divider should now be
  // hidden.
  SidePanelUI::From(browser())->Close();
  ASSERT_TRUE(WaitForPinnedActionsState(base::StringPrintf(
      "%d:hidden,%d:hidden,divider:hidden", kDownloads, kReadingList)));

  overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // The overflow menu should now contain the reading list action as well.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       kSeparator,
       {.label_id = IDS_SHOW_DOWNLOADS},
       {.label_id = IDS_READ_LATER_TITLE}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  // Close the menu. Not strictly needed, but seems a good idea.
  overflow_menu->root_menu_item()->Cancel();
}

// Test that WebUIPinnedToolbarActions::GetBubbleAnchorAsync() resolves to an
// anchor matching the overflow button's bounds when pinned toolbar actions are
// overflowed, including when multiple actions are overflowed simultaneously.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowedPinnedActionBubbleAnchor) {
  // Wait for the WebUI toolbar to finish initializing before forcing overflow.
  ASSERT_TRUE(WaitForTrackedElements({kToolbarForwardButtonElementId}));

  // Set the spacer width to the full width of the window and wait for the
  // overflow button to appear (and the forward button to hide) so pinned
  // toolbar actions will immediately overflow when pinned.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);
  ASSERT_TRUE(WaitForTrackedElements({kToolbarOverflowButtonElementId},
                                     {kToolbarForwardButtonElementId}));

  // Pin two actions while the toolbar is too narrow to display them.
  PinnedToolbarActionsModel* pinned_actions_model =
      PinnedToolbarActionsModel::Get(browser()->GetProfile());
  pinned_actions_model->UpdatePinnedState(kActionShowDownloads, true);
  pinned_actions_model->UpdatePinnedState(kActionSidePanelShowBookmarks, true);

  auto* pinned_actions = GetWebUIToolbar()->GetPinnedToolbarActions();
  ASSERT_TRUE(pinned_actions);

  // Request bubble anchors asynchronously for both overflowed actions. Neither
  // should hang, and both should resolve to TrackedElements with the overflow
  // button's screen bounds.
  views::BubbleAnchor downloads_anchor;
  views::BubbleAnchor bookmarks_anchor;
  base::RunLoop downloads_run_loop;
  base::RunLoop bookmarks_run_loop;

  pinned_actions->GetBubbleAnchorAsync(
      kActionShowDownloads,
      base::BindLambdaForTesting([&](BubbleAnchorResult result) {
        downloads_run_loop.Quit();
        ASSERT_TRUE(result.has_value());
        downloads_anchor = result.value();
      }));
  pinned_actions->GetBubbleAnchorAsync(
      kActionSidePanelShowBookmarks,
      base::BindLambdaForTesting([&](BubbleAnchorResult result) {
        bookmarks_run_loop.Quit();
        ASSERT_TRUE(result.has_value());
        bookmarks_anchor = result.value();
      }));

  downloads_run_loop.Run();
  bookmarks_run_loop.Run();

  ui::TrackedElement* overflow_element =
      GetTrackedElement(kToolbarOverflowButtonElementId);
  ASSERT_TRUE(overflow_element);

  ASSERT_TRUE(downloads_anchor.GetIfElement());
  ASSERT_TRUE(bookmarks_anchor.GetIfElement());
  EXPECT_EQ(downloads_anchor.GetIfElement()->GetScreenBounds(),
            bookmarks_anchor.GetIfElement()->GetScreenBounds());

  // Pinning actions unhides #pinnedToolbarActions (even when all of its
  // children are overflowed), which shifts the overflow button by a flex gap.
  // Wait for the overflow button's own TrackedElement to receive its debounced
  // bounds update so it matches the newly registered overflow anchors.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return downloads_anchor.GetIfElement()->GetScreenBounds() ==
           overflow_element->GetScreenBounds();
  }));
  EXPECT_EQ(bookmarks_anchor.GetIfElement()->GetScreenBounds(),
            overflow_element->GetScreenBounds());

  // Synchronous GetBubbleAnchor() should also return the overflow button's
  // bounds.
  views::BubbleAnchor sync_downloads_anchor =
      pinned_actions->GetBubbleAnchor(kActionShowDownloads);
  ASSERT_TRUE(sync_downloads_anchor.GetIfElement());
  EXPECT_EQ(sync_downloads_anchor.GetIfElement()->GetScreenBounds(),
            overflow_element->GetScreenBounds());

  // Unpinning an overflowed action should unregister its tracked element.
  const ui::ElementIdentifier bookmarks_element_id =
      bookmarks_anchor.GetIfElement()->identifier();
  // Release `bookmarks_anchor` before unpinning so its
  // `raw_ptr<TrackedElement>` does not dangle when the tracked element is
  // destroyed.
  bookmarks_anchor = views::BubbleAnchor();
  pinned_actions_model->UpdatePinnedState(kActionSidePanelShowBookmarks, false);
  EXPECT_TRUE(WaitForTrackedElementHidden(bookmarks_element_id));
}

#if !BUILDFLAG(IS_CHROMEOS)
// Test clicking the avatar button when it appears on the overflow menu.
// ChromeOS doesn't show the avatar button for normal profiles, so it's covered
// by OverflowMenuAvatarButtonChromeOSEnabled instead.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuClickAvatarButton) {
  // Wait until avatar button is visible initially.
  ASSERT_TRUE(WaitForTrackedElements({kToolbarAvatarButtonElementId}));

  // Set the spacer width to the full width of the window, forcing all
  // overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for forward and avatar buttons to be hidden and overflow button to be
  // visible.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarAvatarButtonElementId}));

  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Check that the overflow menu has forward, a separator, and the avatar
  // button, in that order.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false}},
      /*expect_avatar_button_if_not_chromeos=*/true));

  ASSERT_NO_FATAL_FAILURE(ClickOverflowMenuAvatarButtonAndCheckProfileMenu(
      *overflow_menu, browser()));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Test that when an avatar button with label text has overflowed, clicking it
// on the overflow menu displays just its icon, without any label text, while
// the profile menu is anchored to it.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuClickAvatarButtonWithText) {
  // ChromeOS only displays the avatar button for regular profiles in some
  // cases, but always displays it for Incognito profiles.
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* target_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
#else
  BrowserWindowInterface* target_browser = browser();
#endif
  ASSERT_TRUE(target_browser);

  // Wait until avatar button is visible and ready to accept an explicit state.
  ASSERT_TRUE(WaitForTrackedElements({kToolbarAvatarButtonElementId}, {},
                                     target_browser));
  AvatarToolbarButtonInterface* avatar_button =
      GetWebUIToolbar(target_browser)->GetAvatarToolbarButtonInterface();
  ASSERT_TRUE(avatar_button);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() -> bool { return avatar_button->IsReadyForIPH(); }));

  // Give the avatar button label text, and wait for it to be displayed.
  base::ScopedClosureRunner reset_explicit_state =
      avatar_button->SetExplicitButtonState(
          u"Avatar button text",
          /*accessibility_label=*/std::nullopt,
          /*explicit_action=*/std::nullopt);
  ASSERT_TRUE(WaitForAvatarLabelMode(target_browser, "text",
                                     /*expect_text_displayed=*/true));

  // Force all overflowable elements into the overflow menu.
  gfx::Rect window_bounds = target_browser->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width(), target_browser), true);
  ASSERT_TRUE(WaitForTrackedElements({kToolbarOverflowButtonElementId},
                                     {kToolbarAvatarButtonElementId},
                                     target_browser));

  // Click the avatar button on the overflow menu, and wait for the profile
  // menu to be shown.
  OverflowMenu* overflow_menu = OpenOverflowMenu(target_browser);
  ASSERT_TRUE(overflow_menu);
  ASSERT_TRUE(ClickOverflowMenuItem(
      *overflow_menu, IDS_OVERFLOW_MENU_ITEM_TEXT_PROFILE, target_browser));
  ProfileMenuCoordinator* const profile_menu_coordinator =
      ProfileMenuCoordinator::From(target_browser);
  ASSERT_TRUE(profile_menu_coordinator);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() -> bool { return profile_menu_coordinator->IsShowing(); }));

  // The avatar button should be visible, since the profile menu is anchored to
  // it, but there's no room for its label, so only its icon should be shown.
  ui::TrackedElement* avatar_element = WaitForTrackedElementVisible(
      kToolbarAvatarButtonElementId, target_browser);
  ASSERT_TRUE(avatar_element);
  EXPECT_TRUE(WaitForAvatarLabelMode(target_browser, "collapsed",
                                     /*expect_text_displayed=*/false));

  // The profile menu should be anchored to the collapsed button.
  ProfileMenuViewBase* const profile_menu =
      profile_menu_coordinator->GetProfileMenuViewBaseForTesting();
  ASSERT_TRUE(profile_menu);
  EXPECT_EQ(profile_menu->GetAnchorRect(), avatar_element->GetScreenBounds());

  // Closing the profile menu should allow the button to overflow again.
  profile_menu->GetWidget()->Close();
  EXPECT_TRUE(WaitForTrackedElements({kToolbarOverflowButtonElementId},
                                     {kToolbarAvatarButtonElementId},
                                     target_browser));
}

#if BUILDFLAG(IS_CHROMEOS)
// Test that on ChromeOS, the avatar button on the overflow menu is enabled
// in an Incognito profile, and clicking it shows the profile menu.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuAvatarButtonChromeOSEnabled) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);

  // Wait until avatar button is visible initially.
  ASSERT_TRUE(WaitForTrackedElements({kToolbarAvatarButtonElementId}, {},
                                     incognito_browser));

  // Wait until the WebUI knows the forward button should be disabled. In a
  // newly created window, the WebUI may initially think the forward button is
  // enabled, before it receives an update disabling it.
  // TODO(crbug.com/566779862): Remove this once the WebUI toolbar gets the
  // correct initial state for the forward button.
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return content::EvalJs(GetWebUIWebContents(incognito_browser), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const forwardButton = app.shadowRoot.querySelector('#forward');
            return forwardButton.state.enabled === false;
          })()
        )")
        .ExtractBool();
  }));

  // Force all overflowable elements into the overflow menu.
  gfx::Rect window_bounds = incognito_browser->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width(), incognito_browser), true);

  // Wait for avatar button to be hidden and overflow button to be visible.
  ASSERT_TRUE(WaitForTrackedElements({kToolbarOverflowButtonElementId},
                                     {kToolbarAvatarButtonElementId},
                                     incognito_browser));

  // Open the overflow menu.
  OverflowMenu* overflow_menu = OpenOverflowMenu(incognito_browser);
  ASSERT_TRUE(overflow_menu);

  // The overflow menu should have the forward button, a separator, and the
  // avatar button. In an Incognito session on ChromeOS, the avatar button is
  // enabled.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       kSeparator,
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_PROFILE}},
      /*expect_avatar_button_if_not_chromeos=*/false));

  // Clicking the avatar button should show the (Incognito) profile menu.
  ASSERT_NO_FATAL_FAILURE(ClickOverflowMenuAvatarButtonAndCheckProfileMenu(
      *overflow_menu, incognito_browser));
}

class WebUIToolbarChromeOSGuestInteractiveUiTest
    : public WebUIToolbarFullyEnabledInteractiveUiTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebUIToolbarFullyEnabledInteractiveUiTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(ash::switches::kGuestSession);
    command_line->AppendSwitchASCII(ash::switches::kLoginUser,
                                    user_manager::kGuestUserName);
    command_line->AppendSwitchASCII(ash::switches::kLoginProfile,
                                    TestingProfile::kTestUserProfileDir);
  }
};

// Test that on ChromeOS, in a Guest session, the avatar button appears on the
// overflow menu and is disabled.
IN_PROC_BROWSER_TEST_F(WebUIToolbarChromeOSGuestInteractiveUiTest,
                       OverflowMenuAvatarButtonChromeOSDisabledInGuest) {
  // Wait until the avatar button state in WebUI is updated to disabled.
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            if (!app || !app.shadowRoot) {
              return false;
            }
            const avatar = app.shadowRoot.querySelector('#avatar');
            if (!avatar || !avatar.shadowRoot) {
              return false;
            }
            const button = avatar.shadowRoot.querySelector('#button');
            if (!button) {
              return false;
            }
            return button.disabled === true;
          })()
        )")
        .ExtractBool();
  }));

  // Wait until avatar button is visible initially.
  ASSERT_TRUE(WaitForTrackedElements({kToolbarAvatarButtonElementId}));

  // Force all overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for avatar button to be hidden and overflow button to be visible.
  ASSERT_TRUE(WaitForTrackedElements({kToolbarOverflowButtonElementId},
                                     {kToolbarAvatarButtonElementId}));

  // Open the overflow menu.
  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // The overflow menu should have the forward button, a separator, and the
  // avatar button. In a Guest session on ChromeOS, the avatar button is
  // disabled.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu,
      {// The forward button should be disabled, since the back button has
       // never been pressed.
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_FORWARD, .enabled = false},
       kSeparator,
       {.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_PROFILE, .enabled = false}},
      /*expect_avatar_button_if_not_chromeos=*/false));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Test that manual invocations of showOverflowMenu() with an empty list of
// controls, a list of unknown controls, a list containing a combination of
// known and unknown controls, and a list of valid controls are handled
// appropriately.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowMenuInvalidMessages) {
  WebUIOverflowButton* overflow_button =
      &GetWebUIToolbar()->overflow_button_for_testing();

  // Helper function that takes a Javascript Array of OverflowMenuItems as a
  // string, and passes it to showOverflowMenu(). Returns "SUCCESS" if no
  // exception is thrown, or the exception error message otherwise. Since it
  // waits to receive a response, the Menu will have already been instantiated
  // by the time the call returns, if the call were to trigger the creation of a
  // menu.
  auto show_overflow_menu = [&](std::string_view controls_json) -> std::string {
    content::EvalJsResult res = content::EvalJs(
        GetWebUIWebContents(), base::StringPrintf(R"(
              (async () => {
                const app = document.querySelector('toolbar-app');
                const browserProxy = app.browserProxyForTesting;
                try {
                  await browserProxy.toolbarUIHandler.showOverflowMenu(
                      %s, {x: 0, y: 0, width: 10, height: 10}, 0);
                  return 'SUCCESS';
                } catch (err) {
                  return err.message;
                }
              })();
            )",
                                                  controls_json));
    return res.ExtractString();
  };

  // Manually invoke showOverflowMenu() with an empty control array. It should
  // not return an error, but no menu should be shown.
  EXPECT_EQ(show_overflow_menu("[]"), "SUCCESS");
  EXPECT_FALSE(overflow_button->overflow_menu_for_testing());

  // Manually invoke showOverflowMenu() with invalid controls. It should throw
  // an exception.
  EXPECT_THAT(show_overflow_menu(R"([
              {id: {elementIdentifier: 'invalid-control-1'}, isEnabled: true},
              {id: {elementIdentifier: 'invalid-control-2'}, isEnabled: false}
              ])"),
              testing::HasSubstr("invalid-control-1"));
  EXPECT_FALSE(overflow_button->overflow_menu_for_testing());

  // Manually invoke showOverflowMenu() with a pinned action enum that is not
  // mapped to an ActionId. It should throw an exception.
  int unspecified_action = static_cast<int>(
      toolbar_ui_api::mojom::PinnedToolbarAction::kUnspecified);
  EXPECT_THAT(show_overflow_menu(base::StringPrintf(
                  R"([{id: {pinnedAction: %d}, isEnabled: true}])",
                  unspecified_action)),
              testing::HasSubstr(base::StringPrintf(
                  "Unknown pinned action enum: %d", unspecified_action)));
  EXPECT_FALSE(overflow_button->overflow_menu_for_testing());

  // Manually invoke showOverflowMenu() with a mix of valid and invalid
  // controls. It should throw an exception.
  EXPECT_THAT(show_overflow_menu(R"([
              {id: {elementIdentifier:
                      'kToolbarSplitTabsToolbarButtonElementId'},
               isEnabled: true},
              {id: {elementIdentifier: 'invalid-control'}, isEnabled: true}
              ])"),
              testing::HasSubstr("invalid-control"));
  EXPECT_FALSE(overflow_button->overflow_menu_for_testing());

  // Manually invoke showOverflowMenu() with a valid control. Even though the
  // split-tabs button isn't pinned, we still allow this - as there may have
  // been a race between unpinning the button and showing the overflow menu.
  EXPECT_EQ(show_overflow_menu(R"([
            {id: {elementIdentifier: 'kToolbarSplitTabsToolbarButtonElementId'},
             isEnabled: true}])"),
            "SUCCESS");

  // Wait for overflow menu to appear.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() -> bool { return overflow_button->overflow_menu_for_testing(); }));

  OverflowMenu* overflow_menu = overflow_button->overflow_menu_for_testing();
  ASSERT_TRUE(overflow_menu);

  // Expect the real control (split-tabs) to be present in the menu model.
  ASSERT_NO_FATAL_FAILURE(CheckOverflowMenu(
      *overflow_menu, {{.label_id = IDS_OVERFLOW_MENU_ITEM_TEXT_SPLIT_VIEW}},
      /*expect_avatar_button_if_not_chromeos=*/false));

  // Close the menu. Not strictly needed, as it should be closed during
  // teardown, anyways, but can't hurt.
  overflow_menu->root_menu_item()->Cancel();
}

// Test the overflow button correctly affects the accessibility tree. Start with
// the overflow button hidden, then cause some controls to overflow, then show
// the overflow menu, and finally hide the menu, and check the accessibility
// tree for the overflow button each time its state changes.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       OverflowButtonAccessibility) {
  content::ScopedAccessibilityModeOverride mode_override(ui::kAXModeComplete);

  std::string overflow_name =
      l10n_util::GetStringUTF8(IDS_TOOLTIP_OVERFLOW_BUTTON);
  // Helper to retrieve the current AXNodeData for the overflow button.
  auto get_overflow_node_data = [&]() -> std::optional<ui::AXNodeData> {
    content::FindAccessibilityNodeCriteria find_criteria;
    find_criteria.name = overflow_name;
    ui::AXPlatformNodeDelegate* overflow_node =
        content::FindAccessibilityNode(GetWebUIWebContents(), find_criteria);
    if (!overflow_node) {
      return std::nullopt;
    }
    return overflow_node->GetData();
  };

  // Enable the home and split-tabs buttons.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);

  // Wait until all three overflowable buttons are visible.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarForwardButtonElementId, kToolbarHomeButtonElementId,
       kToolbarSplitTabsToolbarButtonElementId}));

  // Wait until the split tabs button is part of the accessibility tree.
  std::string split_tabs_name =
      l10n_util::GetStringUTF8(IDS_ACCNAME_SPLIT_TABS_TOOLBAR_BUTTON_PINNED);
  content::WaitForAccessibilityTreeToContainNodeWithName(GetWebUIWebContents(),
                                                         split_tabs_name);

  // Check that the overflow button is not part of the accessibility tree before
  // anything overflows.
  EXPECT_FALSE(get_overflow_node_data().has_value());

  // Force all overflowable elements into the overflow menu.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);

  // Wait for forward, home, split-tabs, and avatar buttons to be hidden and the
  // overflow button to be visible. Not strictly needed.
  ASSERT_TRUE(WaitForTrackedElements(
      {kToolbarOverflowButtonElementId},
      {kToolbarForwardButtonElementId, kToolbarHomeButtonElementId,
       kToolbarSplitTabsToolbarButtonElementId,
       kToolbarAvatarButtonElementId}));
  // Wait for the accessibility tree to be updated.
  content::WaitForAccessibilityTreeToContainNodeWithName(GetWebUIWebContents(),
                                                         overflow_name);

  // Verify initial accessibility properties, with the button visible before
  // showing the menu.
  std::optional<ui::AXNodeData> data = get_overflow_node_data();
  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(ax::mojom::Role::kPopUpButton, data->role);
  EXPECT_EQ(overflow_name,
            data->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_TRUE(data->GetStringAttribute(ax::mojom::StringAttribute::kDescription)
                  .empty());
  EXPECT_EQ(static_cast<int>(ax::mojom::HasPopup::kMenu),
            data->GetIntAttribute(ax::mojom::IntAttribute::kHasPopup));
  EXPECT_FALSE(data->HasState(ax::mojom::State::kExpanded));

  // Open the overflow menu with a click.
  OverflowMenu* overflow_menu = OpenOverflowMenu();
  ASSERT_TRUE(overflow_menu);

  // Wait until the accessibility node is updated to expanded.
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    auto node_data = get_overflow_node_data();
    return node_data.has_value() &&
           node_data->HasState(ax::mojom::State::kExpanded);
  }));

  // Verify properties with the menu visible.
  data = get_overflow_node_data();
  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(ax::mojom::Role::kPopUpButton, data->role);
  EXPECT_EQ(overflow_name,
            data->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_TRUE(data->GetStringAttribute(ax::mojom::StringAttribute::kDescription)
                  .empty());
  EXPECT_EQ(static_cast<int>(ax::mojom::HasPopup::kMenu),
            data->GetIntAttribute(ax::mojom::IntAttribute::kHasPopup));
  EXPECT_TRUE(data->HasState(ax::mojom::State::kExpanded));

  // Close the menu.
  overflow_menu->root_menu_item()->Cancel();

  // Wait for the node to be updated.
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    auto node_data = get_overflow_node_data();
    return node_data.has_value() &&
           !node_data->HasState(ax::mojom::State::kExpanded);
  }));

  // Verify properties after closing the menu.
  data = get_overflow_node_data();
  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(ax::mojom::Role::kPopUpButton, data->role);
  EXPECT_EQ(overflow_name,
            data->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_TRUE(data->GetStringAttribute(ax::mojom::StringAttribute::kDescription)
                  .empty());
  EXPECT_EQ(static_cast<int>(ax::mojom::HasPopup::kMenu),
            data->GetIntAttribute(ax::mojom::IntAttribute::kHasPopup));
  EXPECT_FALSE(data->HasState(ax::mojom::State::kExpanded));
}

// Tests that when an extension's popup is shown, its icon is forced to be
// visible, even when there's no room for it on the toolbar, and the popup is
// anchored to it. Covers both a pinned extension that has overflowed, and an
// unpinned extension, which is popped out to show its popup. This is an
// interactive UI test because extension popups close when another widget in the
// browser window is activated.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledInteractiveUiTest,
                       ExtensionPopupShownWhenOverflowed) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir pinned_temp_dir;
  base::ScopedTempDir unpinned_temp_dir;
  ASSERT_TRUE(pinned_temp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(unpinned_temp_dir.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> pinned_extension =
      LoadAndPinExtension(pinned_temp_dir, /*has_background_script=*/false,
                          /*has_popup=*/true);
  ASSERT_TRUE(pinned_extension);
  scoped_refptr<const extensions::Extension> unpinned_extension = LoadExtension(
      unpinned_temp_dir, /*has_background_script=*/false, /*has_popup=*/true);
  ASSERT_TRUE(unpinned_extension);
  const std::string pinned_id = pinned_extension->id();
  const std::string unpinned_id = unpinned_extension->id();

  // Extensions may be pinned by default, so make sure `unpinned_extension` is
  // not pinned.
  ToolbarActionsModel* model =
      ToolbarActionsModel::Get(browser()->GetProfile());
  if (model->IsActionPinned(unpinned_id)) {
    model->SetActionVisibility(unpinned_id, false);
  }

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);

  // Return values of GetExtensionsState() with the pinned extension visible.
  // The unpinned extensions doesn't appear anywhere, since unpinned extensions
  // aren't sent at all to the WebUI toolbar, unless they're "popped out" due to
  // a having an open/opening bubble.
  const std::string pinned_extension_visible =
      base::StrCat({pinned_id, ",<menu>,<divider>"});
  // Return value of GetExtensionsState() with the pinned extension hidden due
  // to overflow.
  const std::string pinned_extension_hidden =
      base::StrCat({"!", pinned_id, ",<menu>,<divider>"});
  ASSERT_TRUE(WaitForExtensionsState(pinned_extension_visible));

  // Make the spacer as wide as the window, which should overflow everything
  // that can be overflowed.
  gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(SetSpacerWidth(window_bounds.width()), true);
  ASSERT_TRUE(WaitForExtensionsState(pinned_extension_hidden));
  // Wait for `ElementTracker` to also report the overflowed button as hidden
  // before triggering the popup. Otherwise `PopOutAction()` can see the stale
  // pre-overflow anchor and anchor the popup to a `TrackedElement` that is
  // destroyed when the post-layout hide update arrives.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !container->GetExtensionAnchor(pinned_id); }));

  // Activate the browser window before showing popups, so that its activation
  // doesn't close them.
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  struct TestCase {
    std::string extension_with_poup_id;
    // Expected extensions state while the popup is open, and when everything
    // that can be overflowed, is overflowed.
    std::string state_with_popup;
  } kTestCases[] = {
      {pinned_id,
       // The unpinned extension isn't even sent to the renderer in this case,
       // since it's unpinned and has no bubble.
       pinned_extension_visible},
      {unpinned_id,
       // In this case, the pinned extension is hidden to overflow, and the
       // unpinned extension should be visible.
       base::StrCat({"!", pinned_id, ",", unpinned_id, ",<menu>,<divider>"})},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.extension_with_poup_id);

    // Show the popup, as would happen when using the extension's keyboard
    // shortcut.
    ToolbarActionViewModel* action =
        container->GetActionForId(test_case.extension_with_poup_id);
    ASSERT_TRUE(action);
    action->ExecuteUserAction(
        ToolbarActionViewModel::InvocationSource::kCommand);

    // The popup should be shown, anchored to the extension's icon, which
    // should be visible.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return ExtensionPopup::last_popup_for_testing() != nullptr &&
             ExtensionPopup::last_popup_for_testing()->GetWidget()->IsVisible();
    }));
    views::BubbleDialogDelegate* popup_bubble =
        ExtensionPopup::last_popup_for_testing();
    ui::TrackedElement* anchor =
        container->GetExtensionAnchor(test_case.extension_with_poup_id);
    ASSERT_TRUE(anchor);
    EXPECT_TRUE(popup_bubble->IsSameAnchor(views::BubbleAnchor(anchor)));
    EXPECT_EQ(GetExtensionsState(), test_case.state_with_popup);

    // Once the popup is closed, the icon should soon be hidden due to overflow.
    container->HideActivePopup();
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return ExtensionPopup::last_popup_for_testing() == nullptr; }));
    ASSERT_TRUE(WaitForExtensionsState(pinned_extension_hidden));
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !container->GetExtensionAnchor(test_case.extension_with_poup_id);
    }));
  }
}
