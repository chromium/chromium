// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/picture_in_picture/auto_picture_in_picture_tab_helper.h"

#include <memory>
#include <vector>

#include "base/path_service.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/media/media_engagement_service.h"
#include "chrome/browser/media/media_engagement_service_factory.h"
#include "chrome/browser/media/mock_media_engagement_service.h"
#include "chrome/browser/media/webrtc/webrtc_browsertest_base.h"
#include "chrome/browser/picture_in_picture/auto_picture_in_picture_tab_observer_helper_base.h"
#include "chrome/browser/picture_in_picture/auto_pip_setting_helper.h"
#include "chrome/browser/picture_in_picture/auto_pip_setting_view.h"
#include "chrome/browser/picture_in_picture/hats/auto_picture_in_picture_hats_service.h"
#include "chrome/browser/picture_in_picture/hats/auto_picture_in_picture_hats_service_factory.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/bubble_anchor_util.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/page_info/page_info_dialog.h"
#include "chrome/browser/ui/recently_audible_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/picture_in_picture_browser_frame_view.h"
#include "chrome/browser/ui/views/overlay/video_overlay_window_views.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view_base.h"
#include "chrome/browser/ui/views/page_info/page_info_view_factory.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_frame_view.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_host.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/permissions/permission_decision_auto_blocker.h"
#include "components/permissions/permission_request_manager.h"
#include "components/safe_browsing/buildflags.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/media_session_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/video_picture_in_picture_window_controller.h"
#include "content/public/common/content_client.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/media_start_stop_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "media/base/media_switches.h"
#include "media/base/picture_in_picture_events_info.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/media_session/public/cpp/test/audio_focus_test_util.h"
#include "services/media_session/public/cpp/test/mock_media_session.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_gesture_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/test/test_event.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "components/safe_browsing/core/browser/db/fake_database_manager.h"
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

using media_session::mojom::MediaSessionAction;
using testing::_;
using testing::AtLeast;
using testing::Return;

namespace {

using UkmEntry = ukm::builders::
    Media_AutoPictureInPicture_EnterPictureInPicture_AutomaticReason_PromptResultV2;
using PromptResult = AutoPipSettingHelper::PromptResult;

const base::FilePath::CharType kAutoDocumentPipPage[] =
    FILE_PATH_LITERAL("media/picture-in-picture/autopip-document.html");

const base::FilePath::CharType kAutoVideoPipPage[] =
    FILE_PATH_LITERAL("media/picture-in-picture/autopip-video.html");

const base::FilePath::CharType kBlankPage[] =
    FILE_PATH_LITERAL("media/picture-in-picture/blank.html");

const base::FilePath::CharType kCameraPage[] =
    FILE_PATH_LITERAL("media/picture-in-picture/autopip-camera.html");

const base::FilePath::CharType kNotRegisteredPage[] =
    FILE_PATH_LITERAL("media/picture-in-picture/autopip-no-register.html");

const base::FilePath::CharType kAutopipDelayPage[] =
    FILE_PATH_LITERAL("media/picture-in-picture/autopip-delay.html");

const base::FilePath::CharType kAutopipToggleRegistrationPage[] =
    FILE_PATH_LITERAL(
        "media/picture-in-picture/autopip-toggle-registration.html");

constexpr char kIframeAutoDocumentMediaPlaybackPipPage[] =
    "/media/picture-in-picture/iframe-autopip-document-media-playback.html";

const char kVideoConferencingHistogram[] =
    "Media.AutoPictureInPicture.EnterPictureInPicture.AutomaticReason."
    "VideoConferencing.PromptResultV2";

const char kMediaPlaybackHistogram[] =
    "Media.AutoPictureInPicture.EnterPictureInPicture.AutomaticReason."
    "MediaPlayback.PromptResultV2";

const char kVideoConferencingTotalTimeHistogram[] =
    "Media.AutoPictureInPicture.EnterPictureInPicture.AutomaticReason."
    "VideoConferencing.TotalTime";

const char kMediaPlaybackTotalTimeHistogram[] =
    "Media.AutoPictureInPicture.EnterPictureInPicture.AutomaticReason."
    "MediaPlayback.TotalTime";

const char kVideoConferencingTotalTimeForSessionHistogram[] =
    "Media.AutoPictureInPicture.EnterPictureInPicture.AutomaticReason."
    "VideoConferencing.TotalTimeForSession";

const char kMediaPlaybackTotalTimeForSessionHistogram[] =
    "Media.AutoPictureInPicture.EnterPictureInPicture.AutomaticReason."
    "MediaPlayback.TotalTimeForSession";

const char kMediaPlaybackTotalPlaybackTimeHistogram[] =
    "Media.AutoPictureInPicture.EnterPictureInPicture.AutomaticReasonV2."
    "MediaPlayback.TotalPlaybackTime";

const char kMediaPlaybackPlaybackToTotalTimeRatioHistogram[] =
    "Media.AutoPictureInPicture.EnterPictureInPicture.AutomaticReasonV2."
    "MediaPlayback.PlaybackToTotalTimeRatio";

const char kBrowserInitiatedHistogram[] =
    "Media.AutoPictureInPicture.EnterPictureInPicture.AutomaticReasonV2."
    "BrowserInitiated.PromptResultV2";

class MockInputObserver : public content::RenderWidgetHost::InputEventObserver {
 public:
  MOCK_METHOD(void,
              OnInputEvent,
              (const content::RenderWidgetHost& widget,
               const blink::WebInputEvent&,
               input::InputEventSource),
              (override));
};

class MockAutoBlocker : public permissions::PermissionDecisionAutoBlockerBase {
 public:
  MOCK_METHOD(bool,
              IsEmbargoed,
              (const GURL& request_origin, ContentSettingsType permission),
              (override));
  MOCK_METHOD(bool,
              RecordDismissAndEmbargo,
              (const GURL& url,
               ContentSettingsType permission,
               bool dismissed_prompt_was_quiet),
              (override));
  MOCK_METHOD(bool,
              RecordIgnoreAndEmbargo,
              (const GURL& url,
               ContentSettingsType permission,
               bool ignored_prompt_was_quiet),
              (override));
};

class MockContentBrowserClient : public ChromeContentBrowserClient {
 public:
  MOCK_METHOD(media::PictureInPictureEventsInfo::AutoPipInfo,
              GetAutoPipInfo,
              (const content::WebContents& web_contents),
              (const, override));
};

class MockAutoPictureInPictureWindowOcclusionHelper
    : public AutoPictureInPictureWindowOcclusionHelperBase {
 public:
  MockAutoPictureInPictureWindowOcclusionHelper(
      content::WebContents* web_contents,
      OcclusionStateChangedCallback callback)
      : AutoPictureInPictureWindowOcclusionHelperBase(web_contents,
                                                      std::move(callback)) {}

  void SimulateOcclusionStateChange(OcclusionState state) {
    state_ = state;
    RunCallback(state);
  }

  // AutoPictureInPictureWindowOcclusionHelperBase:
  MOCK_METHOD(void, StartObserving, (), (override));
  MOCK_METHOD(void, StopObserving, (), (override));

  OcclusionState GetOcclusionState() const override { return state_; }

 private:
  OcclusionState state_ = OcclusionState::kVisible;
};

std::unique_ptr<AutoPictureInPictureWindowOcclusionHelperBase>
MockAutoPictureInPictureWindowOcclusionHelperFactory(
    content::WebContents* web_contents,
    AutoPictureInPictureWindowOcclusionHelperBase::OcclusionStateChangedCallback
        callback) {
  return std::make_unique<MockAutoPictureInPictureWindowOcclusionHelper>(
      web_contents, std::move(callback));
}

// Helper class to wait for "recently audible" callbacks.
class WasRecentlyAudibleWaiter {
 public:
  using RecentlyAudibleCallback = base::RepeatingCallback<void(bool)>;

  WasRecentlyAudibleWaiter() = default;
  WasRecentlyAudibleWaiter(const WasRecentlyAudibleWaiter&) = delete;
  WasRecentlyAudibleWaiter(WasRecentlyAudibleWaiter&&) = delete;
  WasRecentlyAudibleWaiter& operator=(const WasRecentlyAudibleWaiter&) = delete;

  RecentlyAudibleCallback GetRecentlyAudibleCallback() {
    was_recently_audible_ = std::nullopt;

    // base::Unretained() is safe since no further tasks can run after
    // RunLoop::Run() returns.
    return base::BindRepeating(
        &WasRecentlyAudibleWaiter::OnRecentlyAudibleCallback,
        base::Unretained(this));
  }

  void WaitUntilDone() {
    if (was_recently_audible_) {
      return;
    }
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
  }

  bool WasRecentlyAudible() {
    DCHECK(was_recently_audible_);
    return was_recently_audible_.value();
  }

 private:
  void OnRecentlyAudibleCallback(bool was_recently_audible) {
    was_recently_audible_ = was_recently_audible;
    if (run_loop_) {
      run_loop_->Quit();
    }
  }

  std::unique_ptr<base::RunLoop> run_loop_;
  std::optional<bool> was_recently_audible_;
};

// Helper class to wait for DevTools to receive auto picture in picture events
// information.
class AutoPipInfoDevToolsWaiter : public content::DevToolsInspectorLogWatcher::
                                      DevToolsInspectorLogWatcherObserver {
 public:
  explicit AutoPipInfoDevToolsWaiter(
      content::DevToolsInspectorLogWatcher* log_watcher) {
    auto_pip_dev_tools_waiter_observation_.Observe(log_watcher);
  }
  AutoPipInfoDevToolsWaiter(const AutoPipInfoDevToolsWaiter&) = delete;
  AutoPipInfoDevToolsWaiter(AutoPipInfoDevToolsWaiter&&) = delete;
  AutoPipInfoDevToolsWaiter& operator=(const AutoPipInfoDevToolsWaiter&) =
      delete;

  void WaitUntilDone() {
    if (auto_pip_event_info_set_) {
      return;
    }
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
  }

 private:
  void OnLastAutoPipEventInfoSet() override {
    auto_pip_event_info_set_ = true;
    if (run_loop_) {
      run_loop_->Quit();
    }
    auto_pip_dev_tools_waiter_observation_.Reset();
  }

  std::unique_ptr<base::RunLoop> run_loop_;
  bool auto_pip_event_info_set_ = false;
  base::ScopedObservation<
      content::DevToolsInspectorLogWatcher,
      content::DevToolsInspectorLogWatcher::DevToolsInspectorLogWatcherObserver>
      auto_pip_dev_tools_waiter_observation_{this};
};

// Simulates clicking on the location icon to open the page info bubble.
void OpenPageInfoBubble(BrowserWindowInterface* browser) {
  content::WebContents* web_contents =
      browser->GetTabStripModel()->GetActiveWebContents();
  ShowPageInfoDialog(web_contents, base::DoNothing(),
                     bubble_anchor_util::Anchor::kLocationBar);
  views::BubbleDialogDelegateView* page_info =
      PageInfoBubbleViewBase::GetPageInfoBubbleForTesting(web_contents);
  ASSERT_NE(nullptr, page_info);
  page_info->set_close_on_deactivate(false);
}

// Helper function to find a label with specific text in a view hierarchy.
bool FindLabelWithText(const views::View* view, const std::u16string& text) {
  if (auto* label = views::AsViewClass<const views::Label>(view)) {
    if (label->GetText() == text) {
      return true;
    }
  }

  for (const views::View* child : view->children()) {
    if (FindLabelWithText(child, text)) {
      return true;
    }
  }

  return false;
}

bool IsPermissionPresentInPageInfo(content::WebContents* web_contents,
                                   ContentSettingsType type) {
  auto* bubble = views::AsViewClass<PageInfoBubbleView>(
      PageInfoBubbleViewBase::GetPageInfoBubbleForTesting(web_contents));
  if (!bubble) {
    return false;
  }

  const auto* permissions_view = bubble->GetViewByID(
      PageInfoViewFactory::VIEW_ID_PAGE_INFO_PERMISSION_VIEW);
  if (!permissions_view) {
    return false;
  }

  const std::u16string permission_name =
      PageInfoUI::PermissionTypeToUIString(type);
  for (const views::View* view : permissions_view->children()) {
    if (FindLabelWithText(view, permission_name)) {
      return true;
    }
  }

  return false;
}

// Helper class to wait for widget bound updates.
class WidgetBoundsChangeWaiter : public views::WidgetObserver {
 public:
  enum class Comparison { kIsEqual, kIsDifferent };

  explicit WidgetBoundsChangeWaiter(views::Widget* widget,
                                    Comparison comparison)
      : comparison_(comparison) {
    if (widget) {
      observation_.Observe(widget);
    }
  }

  // Waits for the widget bounds to meet the comparison criteria with
  // `reference_bounds`.
  void Wait(const gfx::Rect& reference_bounds) {
    views::Widget* widget = observation_.GetSource();
    if (!widget) {
      return;
    }

    reference_bounds_ = reference_bounds;

    if (IsConditionMet(widget->GetWindowBoundsInScreen())) {
      return;
    }

    CHECK(bounds_future_.Wait()) << "Waiting for value timed out.";
  }

 private:
  bool IsConditionMet(const gfx::Rect& new_bounds) const {
    CHECK(reference_bounds_.has_value());
    return (comparison_ == Comparison::kIsEqual)
               ? (new_bounds == *reference_bounds_)
               : (new_bounds != *reference_bounds_);
  }

  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override {
    if (reference_bounds_.has_value() && IsConditionMet(new_bounds) &&
        !bounds_future_.IsReady()) {
      bounds_future_.SetValue();
    }
  }

  void OnWidgetDestroying(views::Widget* widget) override {
    // If the widget is destroyed before the expected bounds are met, stop
    // waiting.
    if (!bounds_future_.IsReady()) {
      bounds_future_.SetValue();
    }
    observation_.Reset();
  }

  base::test::TestFuture<void> bounds_future_;
  const Comparison comparison_;
  std::optional<gfx::Rect> reference_bounds_;
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
};

class AutoPictureInPictureTabHelperBrowserTest : public WebRtcTestBase {
 public:
  AutoPictureInPictureTabHelperBrowserTest() = default;

  AutoPictureInPictureTabHelperBrowserTest(
      const AutoPictureInPictureTabHelperBrowserTest&) = delete;
  AutoPictureInPictureTabHelperBrowserTest& operator=(
      const AutoPictureInPictureTabHelperBrowserTest&) = delete;

  void SetUpOnMainThread() override {
    ResetAudioFocusObserver();

    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    content::SetupCrossSiteRedirector(embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());

    ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
    test_clock_.SetNowTicks(base::TimeTicks::Now());
  }

  void SetUp() override {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        GetEnabledFeaturesWithParameters(), GetDisabledFeatures());
    InProcessBrowserTest::SetUp();
  }

  virtual std::vector<base::test::FeatureRefAndParams>
  GetEnabledFeaturesWithParameters() {
    std::vector<base::test::FeatureRefAndParams> features;
    for (const auto& feature : GetEnabledFeatures()) {
      features.emplace_back(*feature, base::FieldTrialParams());
    }
    return features;
  }

  void LoadAutoVideoPipPage(BrowserWindowInterface* browser) {
    GURL test_page_url = chrome_test_utils::GetTestUrl(
        base::FilePath(base::FilePath::kCurrentDirectory),
        base::FilePath(kAutoVideoPipPage));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, test_page_url));
  }

  void LoadAutoDocumentPipPage(BrowserWindowInterface* browser,
                               std::string_view hostname = {}) {
    GURL test_page_url;
    if (hostname.empty()) {
      test_page_url = chrome_test_utils::GetTestUrl(
          base::FilePath(base::FilePath::kCurrentDirectory),
          base::FilePath(kAutoDocumentPipPage));
      ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, test_page_url));
      return;
    }

    ASSERT_TRUE(embedded_https_test_server().Start());
    test_page_url = embedded_https_test_server().GetURL(
        hostname, base::FilePath(FILE_PATH_LITERAL("/"))
                      .Append(kAutoDocumentPipPage)
                      .MaybeAsASCII());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, test_page_url));
  }

  void LoadIframeAutoDocumentMediaPlaybackPipPage(
      BrowserWindowInterface* browser) {
    ASSERT_TRUE(embedded_https_test_server().Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser, embedded_https_test_server().GetURL(
                     "a.com", kIframeAutoDocumentMediaPlaybackPipPage)));
  }

  void LoadCameraMicrophonePage(BrowserWindowInterface* browser,
                                std::string_view hostname = {}) {
    GURL test_page_url;
    if (hostname.empty()) {
      test_page_url = chrome_test_utils::GetTestUrl(
          base::FilePath(base::FilePath::kCurrentDirectory),
          base::FilePath(kCameraPage));
      ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, test_page_url));
      return;
    }

    ASSERT_TRUE(embedded_https_test_server().Start());
    test_page_url = embedded_https_test_server().GetURL(
        hostname, base::FilePath(FILE_PATH_LITERAL("/"))
                      .Append(kCameraPage)
                      .MaybeAsASCII());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, test_page_url));
  }

  void GetUserMediaAndAcceptWithoutUserGesture(
      content::WebContents* web_contents) {
    permissions::PermissionRequestManager::FromWebContents(web_contents)
        ->set_auto_response_for_test(
            permissions::PermissionRequestManager::ACCEPT_ALL);
    EXPECT_EQ("request-callback-granted",
              content::EvalJs(web_contents,
                              "doGetUserMedia({audio: true, video: true});",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    EXPECT_EQ(kOkGotStream,
              content::EvalJs(web_contents->GetPrimaryMainFrame(),
                              "obtainGetUserMediaResult();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    EXPECT_FALSE(
        web_contents->GetPrimaryMainFrame()->HasTransientUserActivation());
    EXPECT_EQ(false,
              content::EvalJs(web_contents, "navigator.userActivation.isActive",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  }

  void LoadNotRegisteredPage(BrowserWindowInterface* browser) {
    GURL test_page_url = chrome_test_utils::GetTestUrl(
        base::FilePath(base::FilePath::kCurrentDirectory),
        base::FilePath(kNotRegisteredPage));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, test_page_url));
  }

  void LoadAutopipDelayPage(BrowserWindowInterface* browser) {
    GURL test_page_url = chrome_test_utils::GetTestUrl(
        base::FilePath(base::FilePath::kCurrentDirectory),
        base::FilePath(kAutopipDelayPage));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, test_page_url));
  }

  void LoadAutopipToggleRegistrationPage(BrowserWindowInterface* browser) {
    GURL test_page_url = chrome_test_utils::GetTestUrl(
        base::FilePath(base::FilePath::kCurrentDirectory),
        base::FilePath(kAutopipToggleRegistrationPage));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, test_page_url));
  }

  void OpenNewTab(BrowserWindowInterface* browser) {
    GURL test_page_url = chrome_test_utils::GetTestUrl(
        base::FilePath(base::FilePath::kCurrentDirectory),
        base::FilePath(kBlankPage));
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser, test_page_url,
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  }

  void OpenPopUp(BrowserWindowInterface* browser) {
    GURL test_page_url = chrome_test_utils::GetTestUrl(
        base::FilePath(base::FilePath::kCurrentDirectory),
        base::FilePath(kBlankPage));
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser, test_page_url, ui::mojom::WindowOpenDisposition::kNewPopup,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  }

  void PlayVideo(content::WebContents* web_contents) {
    web_contents->GetPrimaryMainFrame()
        ->ExecuteJavaScriptWithUserGestureForTests(
            u"playVideo()", base::NullCallback(),
            content::ISOLATED_WORLD_ID_GLOBAL);
  }

  void PlayIframeVideo(content::RenderFrameHost* rfh) {
    ASSERT_TRUE(ExecJs(rfh, R"(
        playVideo();
      )"));
  }

  void PauseVideo(content::WebContents* web_contents) {
    web_contents->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
        u"pauseVideo()", base::NullCallback(),
        content::ISOLATED_WORLD_ID_GLOBAL);
  }

  // Clicks the button to select the document Picture-in-Picture type.
  // "select-document-pip" is the ID of the button element in `kCameraPage`.
  // This type is selected by default, so calling this is mainly for test
  // clarity.
  void SetPiPTypeToDocument(content::WebContents* web_contents) {
    ASSERT_TRUE(
        ExecJs(web_contents,
               "document.getElementById('select-document-pip').click();"));
  }

  // Clicks the button to select the video Picture-in-Picture type.
  // "select-video-pip" is the ID of the button element in `kCameraPage`.
  void SetPiPTypeToVideo(content::WebContents* web_contents) {
    ASSERT_TRUE(ExecJs(web_contents,
                       "document.getElementById('select-video-pip').click();"));
  }

  void OpenPipManually(content::WebContents* web_contents) {
    web_contents->GetPrimaryMainFrame()
        ->ExecuteJavaScriptWithUserGestureForTests(
            u"openPip()", base::NullCallback(),
            content::ISOLATED_WORLD_ID_GLOBAL);
  }

  void RegisterForAutopip(content::WebContents* web_contents) {
    web_contents->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
        u"register()", base::NullCallback(), content::ISOLATED_WORLD_ID_GLOBAL);
  }

  void UnregisterForAutopip(content::WebContents* web_contents) {
    web_contents->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
        u"unregister()", base::NullCallback(),
        content::ISOLATED_WORLD_ID_GLOBAL);
  }

  void MuteVideo(content::WebContents* web_contents) {
    web_contents->GetPrimaryMainFrame()
        ->ExecuteJavaScriptWithUserGestureForTests(
            u"muteVideo()", base::NullCallback(),
            content::ISOLATED_WORLD_ID_GLOBAL);
  }

  void TriggerNewPlayerCreation(content::WebContents* web_contents) {
    web_contents->GetPrimaryMainFrame()
        ->ExecuteJavaScriptWithUserGestureForTests(
            u"triggerNewPlayerCreation()", base::NullCallback(),
            content::ISOLATED_WORLD_ID_GLOBAL);
  }

  void WaitForMediaSessionActionRegistered(content::WebContents* web_contents) {
    media_session::test::MockMediaSessionMojoObserver observer(
        *content::MediaSession::Get(web_contents));
    observer.WaitForExpectedActions(
        {MediaSessionAction::kEnterPictureInPicture,
         MediaSessionAction::kEnterAutoPictureInPicture,
         MediaSessionAction::kExitPictureInPicture});
  }

  void WaitForMediaSessionActionUnregistered(
      content::WebContents* web_contents) {
    media_session::test::MockMediaSessionMojoObserver observer(
        *content::MediaSession::Get(web_contents));
    observer.WaitForEmptyActions();
  }

  void WaitForMediaSessionPaused(content::WebContents* web_contents) {
    media_session::test::MockMediaSessionMojoObserver observer(
        *content::MediaSession::Get(web_contents));
    observer.WaitForPlaybackState(
        media_session::mojom::MediaPlaybackState::kPaused);
    // Flush so that the tab helper has also found out about this.
    content::MediaSession::FlushObserversForTesting(web_contents);
  }

  void WaitForMediaSessionPlaying(content::WebContents* web_contents) {
    media_session::test::MockMediaSessionMojoObserver observer(
        *content::MediaSession::Get(web_contents));
    observer.WaitForPlaybackState(
        media_session::mojom::MediaPlaybackState::kPlaying);
    // Flush so that the tab helper has also found out about this.
    content::MediaSession::FlushObserversForTesting(web_contents);
  }

  void WaitForMediaSessionCameraState(
      content::WebContents* web_contents,
      media_session::mojom::CameraState wanted_state) {
    media_session::test::MockMediaSessionMojoObserver observer(
        *content::MediaSession::Get(web_contents));
    observer.WaitForCameraState(wanted_state);
    // Flush so that the tab helper has also found out about this.
    content::MediaSession::FlushObserversForTesting(web_contents);
  }

  void WaitForMediaSessionMicrophoneState(
      content::WebContents* web_contents,
      media_session::mojom::MicrophoneState wanted_state) {
    media_session::test::MockMediaSessionMojoObserver observer(
        *content::MediaSession::Get(web_contents));
    observer.WaitForMicrophoneState(wanted_state);
    // Flush so that the tab helper has also found out about this.
    content::MediaSession::FlushObserversForTesting(web_contents);
  }

  void WaitForAudioFocusGained() {
    audio_focus_observer_->WaitForGainedEvent();
  }

  void WaitForWasRecentlyAudible(content::WebContents* web_contents,
                                 bool expected_recently_audible = true) {
    auto* audible_helper = RecentlyAudibleHelper::FromWebContents(web_contents);
    if (audible_helper->WasRecentlyAudible() == expected_recently_audible) {
      return;
    }

    WasRecentlyAudibleWaiter audible_waiter;
    base::CallbackListSubscription subscription =
        audible_helper->RegisterRecentlyAudibleChangedCallback(
            audible_waiter.GetRecentlyAudibleCallback());
    audible_waiter.WaitUntilDone();
    DCHECK_EQ(expected_recently_audible, audible_waiter.WasRecentlyAudible());
  }

  void ResetAudioFocusObserver() {
    mojo::Remote<media_session::mojom::AudioFocusManager> audio_focus_remote;
    content::GetMediaSessionService().BindAudioFocusManager(
        audio_focus_remote.BindNewPipeAndPassReceiver());
    audio_focus_observer_ =
        std::make_unique<media_session::test::TestAudioFocusObserver>();
    audio_focus_remote->AddObserver(
        audio_focus_observer_->BindNewPipeAndPassRemote());
  }

  void WaitForAutoPip(content::WebContents* opener_web_contents) {
    if (PictureInPictureWindowManager::GetInstance()->GetWebContents() ==
        opener_web_contents) {
      return;
    }
    content::MediaStartStopObserver enter_pip_observer(
        opener_web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    enter_pip_observer.Wait();
    // Wait: this doesn't guarantee that it opened pip yet.  i think it means we
    // sent the action.  however, it should guarantee that the tab helper is in
    // the right state.  actually, the wait checks for a WebContentsObserver to
    // change into the "have pip" state, which might guarantee it.
  }

  // Switch to a tab that contains `web_contents`.
  void SwitchToExistingTab(content::WebContents* web_contents) {
    browser()->GetTabStripModel()->ActivateTabAt(
        browser()->GetTabStripModel()->GetIndexOfWebContents(web_contents));
  }

  void SwitchToNewTabAndWaitForAutoPip() {
    auto* opener_web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    auto* tab_helper =
        AutoPictureInPictureTabHelper::FromWebContents(opener_web_contents);

    // Inject `test_clock_` to freeze time during the tab-switch transition.
    // This prevents the Auto PiP activation window
    // (`blink::kActivationLifespan`) from expiring on slow test bots, which
    // would otherwise cause flakiness.
    tab_helper->set_clock_for_testing(&test_clock_);

    // There should not currently be a picture-in-picture window.
    EXPECT_FALSE(opener_web_contents->HasPictureInPictureVideo());
    EXPECT_FALSE(opener_web_contents->HasPictureInPictureDocument());
    // The tab helper should not report that we are, or would be, in auto-pip.
    EXPECT_FALSE(tab_helper->AreAutoPictureInPicturePreconditionsMet());
    EXPECT_FALSE(tab_helper->IsInAutoPictureInPicture());

    // Open and switch to a new tab.
    content::MediaStartStopObserver enter_pip_observer(
        opener_web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    OpenNewTab(browser());
    enter_pip_observer.Wait();

    // The tab helper should indicate that we're now in pip.
    EXPECT_TRUE(tab_helper->IsInAutoPictureInPicture());
    // Once we're in PiP, the preconditions should not be met anymore.
    EXPECT_FALSE(tab_helper->AreAutoPictureInPicturePreconditionsMet());
  }

  void SwitchBackToOpenerAndWaitForPipToClose() {
    auto* opener_web_contents =
        PictureInPictureWindowManager::GetInstance()->GetWebContents();

    // Switch back to the original tab.
    content::MediaStartStopObserver exit_pip_observer(
        opener_web_contents,
        content::MediaStartStopObserver::Type::kExitPictureInPicture);
    SwitchToExistingTab(opener_web_contents);
    exit_pip_observer.Wait();

    // There should no longer be a picture-in-picture window.
    EXPECT_FALSE(opener_web_contents->HasPictureInPictureVideo());
    EXPECT_FALSE(opener_web_contents->HasPictureInPictureDocument());
  }

  void SwitchToNewTabAndBackAndExpectAutopip(bool should_video_pip,
                                             bool should_document_pip) {
    auto* original_web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();

    SwitchToNewTabAndWaitForAutoPip();

    // A picture-in-picture window of the correct type should automatically
    // open.
    EXPECT_EQ(should_video_pip,
              original_web_contents->HasPictureInPictureVideo());
    EXPECT_EQ(should_document_pip,
              original_web_contents->HasPictureInPictureDocument());

    if (should_document_pip) {
      // Document picture-in-picture windows should not receive focus when
      // opened due to the AutoPictureInPictureTabHelper.
      auto* window_manager = PictureInPictureWindowManager::GetInstance();
      ASSERT_TRUE(window_manager->GetChildWebContents());
      EXPECT_FALSE(window_manager->GetChildWebContents()
                       ->GetRenderWidgetHostView()
                       ->HasFocus());
    }

    // Switch back to the original tab.  This will verify that pip has closed.
    SwitchBackToOpenerAndWaitForPipToClose();
  }

  // By default, expect that the browser-side preconditions remain unmet after
  // switching tabs (e.g., because there is no media engagement). For cases
  // where preconditions are met (e.g., video has engagement) but we are blocked
  // by renderer-side constraints (e.g., video size), set
  // `expect_preconditions_unmet` to false. We cannot `EXPECT_TRUE` in that
  // case because the activation window is transient and may expire by the time
  // we check it.
  void SwitchToNewTabAndDontExpectAutopip(
      bool expect_preconditions_unmet = true) {
    auto* opener_web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    auto* tab_helper =
        AutoPictureInPictureTabHelper::FromWebContents(opener_web_contents);

    // There should not currently be a picture-in-picture window.
    EXPECT_FALSE(opener_web_contents->HasPictureInPictureVideo());
    EXPECT_FALSE(opener_web_contents->HasPictureInPictureDocument());
    // The tab helper should not report that we are, or would be, in auto-pip.
    EXPECT_FALSE(tab_helper->AreAutoPictureInPicturePreconditionsMet());
    EXPECT_FALSE(tab_helper->IsInAutoPictureInPicture());

    // Open and switch to a new tab.
    OpenNewTab(browser());

    // The tab helper should indicate that we are not in pip.
    EXPECT_FALSE(tab_helper->IsInAutoPictureInPicture());

    if (expect_preconditions_unmet) {
      // Preconditions should remain unmet.
      EXPECT_FALSE(tab_helper->AreAutoPictureInPicturePreconditionsMet());
    }

    // Verify that we did not enter pip.
    EXPECT_FALSE(opener_web_contents->HasPictureInPictureVideo());
    EXPECT_FALSE(opener_web_contents->HasPictureInPictureDocument());
  }

  void SetContentSetting(content::WebContents* web_contents,
                         ContentSetting content_setting) {
    GURL url = web_contents->GetLastCommittedURL();
    HostContentSettingsMapFactory::GetForProfile(
        Profile::FromBrowserContext(web_contents->GetBrowserContext()))
        ->SetContentSettingDefaultScope(
            url, url, ContentSettingsType::AUTO_PICTURE_IN_PICTURE,
            content_setting);
  }

  void OverrideURL(const GURL& url) {
    // Lie about the URL.
    auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
    web_contents->GetController().GetVisibleEntry()->SetVirtualURL(url);
  }

  // Send some events to `web_contents`, and see if they arrive or not.
  // `expect_events` should be true if we expect them, and false if we should
  // not.  The goal is to infer if the WebContents might be blocking events.
  void CheckIfEventsAreForwarded(content::WebContents* web_contents,
                                 bool expect_events) {
    auto* rwh = web_contents->GetRenderWidgetHostView()->GetRenderWidgetHost();
    MockInputObserver input_observer;
    rwh->AddInputEventObserver(&input_observer);
    EXPECT_CALL(input_observer, OnInputEvent(_, _, _))
        .Times(expect_events ? 4 : 0);

    blink::WebMouseEvent mouse_event(
        blink::WebMouseEvent::Type::kMouseDown, /*position=*/{},
        /*global_position=*/{}, blink::WebPointerProperties::Button::kLeft,
        /*click_count_param=*/1,
        /*modifiers_param=*/0, base::TimeTicks::Now());
    rwh->ForwardMouseEvent(mouse_event);

    blink::WebMouseWheelEvent mouse_wheel_event(
        blink::WebMouseWheelEvent::Type::kMouseWheel, /*modifiers=*/0,
        base::TimeTicks::Now());
    mouse_wheel_event.phase = blink::WebMouseWheelEvent::Phase::kPhaseBegan;
    rwh->ForwardWheelEvent(mouse_wheel_event);

    input::NativeWebKeyboardEvent keyboard_event(
        blink::WebInputEvent::Type::kChar, /*modifiers=*/0,
        base::TimeTicks::Now());
    rwh->ForwardKeyboardEvent(keyboard_event);

    blink::WebGestureEvent gesture_event(
        blink::WebGestureEvent::Type::kGestureTap, /*modifiers=*/0,
        base::TimeTicks::Now(), blink::mojom::GestureDevice::kTouchpad);
    rwh->ForwardGestureEvent(gesture_event);

    rwh->RemoveInputEventObserver(&input_observer);
  }

  void PerformMouseClickOnButton(views::Button* button) {
    views::test::ButtonTestApi(button).NotifyClick(
        ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                       ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  }

  content::VideoPictureInPictureWindowController* window_controller(
      content::WebContents* web_contents) {
    return content::VideoPictureInPictureWindowController::
        GetOrCreateVideoPictureInPictureController(web_contents);
  }

  AutoPipSettingOverlayView* GetOverlayViewFromVideoPipWindow() {
    // Get the video pip window controller and video overlay window.
    auto* opener_web_contents =
        PictureInPictureWindowManager::GetInstance()->GetWebContents();
    auto* const video_pip_window_controller =
        window_controller(opener_web_contents);
    auto* const video_overlay_window = static_cast<VideoOverlayWindowViews*>(
        video_pip_window_controller->GetWindowForTesting());
    return video_overlay_window->get_overlay_view_for_testing();
  }

  // Return the settings overlay view, or null if there isn't one.  There must
  // be a pip window, though.
  AutoPipSettingOverlayView* GetOverlayViewFromDocumentPipWindow() {
    auto* pip_contents =
        PictureInPictureWindowManager::GetInstance()->GetChildWebContents();

    // Fetch the overlay view from the standalone PiP window, if any.
    if (auto* host = DocumentPipHost::FromChildWebContents(pip_contents)) {
      auto* frame_view = views::AsViewClass<DocumentPipFrameView>(
          host->GetWidget()->non_client_view()->frame_view());
      CHECK(frame_view);
      return frame_view->GetAutoPipSettingOverlayViewForTesting();
    }

    // Fetch the overlay view from the browser window.
    auto* browser_view = BrowserView::GetBrowserViewForNativeWindow(
        pip_contents->GetTopLevelNativeWindow());
    CHECK(browser_view);
    auto* pip_frame_view = views::AsViewClass<PictureInPictureBrowserFrameView>(
        browser_view->browser_widget()->GetFrameView());
    CHECK(pip_frame_view);
    auto* overlay_view =
        pip_frame_view->get_auto_pip_setting_overlay_view_for_testing();

    return overlay_view;
  }

  // Document PiP frame views show the auto-PiP setting bubble from a posted
  // task (see DocumentPipFrameView::AddedToWidget() and
  // PictureInPictureBrowserFrameView::AddedToWidget()), so the bubble's view
  // may not exist yet when the enter-PiP notification ends the test's wait.
  // Waits until the view exists, so tests can interact with it.
  [[nodiscard]] bool WaitForAutoPipSettingView(
      AutoPipSettingOverlayView* overlay_view) {
    return base::test::RunUntil(
        [&]() { return overlay_view->get_view_for_testing() != nullptr; });
  }

  void CheckPromptResultUkmRecorded(GURL url,
                                    std::string_view expected_metric_name,
                                    PromptResult expected_prompt_result) {
    const auto& entries =
        ukm_recorder()->GetEntriesByName(UkmEntry::kEntryName);
    size_t found_count = 0u;
    const ukm::mojom::UkmEntry* last_entry = nullptr;
    for (const ukm::mojom::UkmEntry* entry : entries) {
      const ukm::UkmSource* source =
          ukm_recorder()->GetSourceForSourceId(entry->source_id);
      if (!source || source->url() != url) {
        continue;
      }
      if (!ukm_recorder()->EntryHasMetric(entry, expected_metric_name)) {
        continue;
      }
      found_count++;
      last_entry = entry;
    }
    ASSERT_NE(nullptr, last_entry);

    const int64_t* metric =
        ukm::TestUkmRecorder::GetEntryMetric(last_entry, expected_metric_name);
    ASSERT_TRUE(metric);
    EXPECT_EQ(static_cast<int>(expected_prompt_result), *metric);
    EXPECT_EQ(1u, found_count);
  }

  void CheckPromptResultUkmMetricNotRecorded(
      GURL url,
      std::string_view not_expected_metric_name) {
    const auto& entries =
        ukm_recorder()->GetEntriesByName(UkmEntry::kEntryName);
    for (const ukm::mojom::UkmEntry* entry : entries) {
      const ukm::UkmSource* source =
          ukm_recorder()->GetSourceForSourceId(entry->source_id);
      if (!source || source->url() != url) {
        continue;
      }
      ASSERT_FALSE(
          ukm_recorder()->EntryHasMetric(entry, not_expected_metric_name));
    }
  }

  media::PictureInPictureEventsInfo::AutoPipReason GetAutoPipReason(
      const content::WebContents& web_contents) {
    return content::GetContentClientForTesting()
        ->browser()
        ->GetAutoPipInfo(web_contents)
        .auto_pip_reason;
  }

  ukm::TestAutoSetUkmRecorder* ukm_recorder() { return ukm_recorder_.get(); }

 protected:
  virtual std::vector<base::test::FeatureRef> GetEnabledFeatures() {
    return {blink::features::kDocumentPictureInPictureAPI};
  }

  virtual std::vector<base::test::FeatureRef> GetDisabledFeatures() {
    return {blink::features::kBrowserInitiatedAutomaticPictureInPicture};
  }

  base::SimpleTestTickClock& test_clock() { return test_clock_; }

 private:
  std::unique_ptr<media_session::test::TestAudioFocusObserver>
      audio_focus_observer_;

  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder_;
  base::SimpleTestTickClock test_clock_;
};

class AutoPictureInPictureWithVideoPlaybackBrowserTest
    : public AutoPictureInPictureTabHelperBrowserTest {
 public:
  AutoPictureInPictureWithVideoPlaybackBrowserTest()
      : dependency_manager_subscription_(
            BrowserContextDependencyManager::GetInstance()
                ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                    &AutoPictureInPictureWithVideoPlaybackBrowserTest::
                        SetTestingFactory,
                    // base::Unretained() is safe because `this` outlives the
                    // dependency manager subscription.
                    base::Unretained(this)))) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
    safe_browsing_factory_ =
        std::make_unique<safe_browsing::TestSafeBrowsingServiceFactory>();
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  }

  AutoPictureInPictureWithVideoPlaybackBrowserTest(
      const AutoPictureInPictureWithVideoPlaybackBrowserTest&) = delete;
  AutoPictureInPictureWithVideoPlaybackBrowserTest& operator=(
      const AutoPictureInPictureWithVideoPlaybackBrowserTest&) = delete;

  std::vector<base::test::FeatureRef> GetEnabledFeatures() override {
    auto features =
        AutoPictureInPictureTabHelperBrowserTest::GetEnabledFeatures();
    features.push_back(blink::features::kAutoPictureInPictureVideoHeuristics);
    return features;
  }

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  void AddDangerousUrl(const GURL& dangerous_url) {
    fake_safe_browsing_database_manager_->AddDangerousUrl(
        dangerous_url,
        safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  }

  void ClearDangerousUrl(const GURL& dangerous_url) {
    fake_safe_browsing_database_manager_->ClearDangerousUrl(dangerous_url);
  }
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

  MediaEngagementService* GetMediaEngagementService() const {
    return MediaEngagementServiceFactory::GetForProfile(
        browser()->GetProfile());
  }

  void SetExpectedHasHighEngagement(bool has_high_engagenent) const {
    auto* mock_media_engagement_service =
        static_cast<MockMediaEngagementService*>(GetMediaEngagementService());
    EXPECT_CALL(*mock_media_engagement_service, HasHighEngagement(testing::_))
        .WillRepeatedly(testing::Return(has_high_engagenent));
  }

 protected:
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  void CreatedBrowserMainParts(
      content::BrowserMainParts* browser_main_parts) override {
    fake_safe_browsing_database_manager_ =
        base::MakeRefCounted<safe_browsing::FakeSafeBrowsingDatabaseManager>(
            content::GetUIThreadTaskRunner({}));
    safe_browsing_factory_->SetTestDatabaseManager(
        fake_safe_browsing_database_manager_.get());
    safe_browsing::SafeBrowsingService::RegisterFactory(
        safe_browsing_factory_.get());
  }
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

  void SetTestingFactory(content::BrowserContext* context) {
    MediaEngagementServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildMockMediaEngagementService));
  }

 private:
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  scoped_refptr<safe_browsing::FakeSafeBrowsingDatabaseManager>
      fake_safe_browsing_database_manager_;
  std::unique_ptr<safe_browsing::TestSafeBrowsingServiceFactory>
      safe_browsing_factory_;
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  base::CallbackListSubscription dependency_manager_subscription_;
};

struct HatsTestParams {
  std::string result;
  std::string trigger;
  AutoPipSettingHelper::PromptResult prompt_result;
  // Selects the standalone Document PiP window. Only used by the Document PiP
  // survey tests.
  bool standalone = false;
};

class AutoPictureInPictureTabHelperHatsBrowserTest
    : public AutoPictureInPictureWithVideoPlaybackBrowserTest,
      public testing::WithParamInterface<HatsTestParams> {
 public:
  AutoPictureInPictureTabHelperHatsBrowserTest() {
    hats_dependency_manager_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &AutoPictureInPictureTabHelperHatsBrowserTest::
                    SetHatsTestingFactory,
                base::Unretained(this)));
  }

  void SetHatsTestingFactory(content::BrowserContext* context) {
    HatsServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildMockHatsService));
  }

  MockHatsService* GetMockHatsService() {
    return static_cast<MockHatsService*>(
        HatsServiceFactory::GetForProfile(browser()->GetProfile(),
                                          /*create_if_necessary=*/true));
  }

 private:
  base::CallbackListSubscription hats_dependency_manager_subscription_;
};

class AutoPictureInPictureTabHelperHatsDocumentPipBrowserTest
    : public AutoPictureInPictureTabHelperHatsBrowserTest {
 public:
  std::vector<base::test::FeatureRefAndParams>
  GetEnabledFeaturesWithParameters() override {
    auto features = AutoPictureInPictureTabHelperHatsBrowserTest::
        GetEnabledFeaturesWithParameters();
    features.emplace_back(
        media::kAutoPictureInPictureSurveys,
        base::FieldTrialParams({{"autopip_reason", "VideoConferencing"},
                                {"prompt_result", GetParam().result}}));
    return features;
  }

  std::vector<base::test::FeatureRef> GetEnabledFeatures() override {
    auto enabled_features =
        AutoPictureInPictureTabHelperHatsBrowserTest::GetEnabledFeatures();
    if (GetParam().standalone) {
      enabled_features.push_back(features::kDocumentPipStandaloneWindow);
    }
    return enabled_features;
  }

  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    auto disabled_features =
        AutoPictureInPictureTabHelperHatsBrowserTest::GetDisabledFeatures();
    if (!GetParam().standalone) {
      disabled_features.push_back(features::kDocumentPipStandaloneWindow);
    }
    return disabled_features;
  }
};

class AutoPictureInPictureTabHelperHatsVideoPipBrowserTest
    : public AutoPictureInPictureTabHelperHatsBrowserTest {
 public:
  std::vector<base::test::FeatureRefAndParams>
  GetEnabledFeaturesWithParameters() override {
    auto features = AutoPictureInPictureTabHelperHatsBrowserTest::
        GetEnabledFeaturesWithParameters();
    features.emplace_back(
        media::kAutoPictureInPictureSurveys,
        base::FieldTrialParams({{"autopip_reason", "MediaPlayback"},
                                {"prompt_result", GetParam().result}}));
    return features;
  }
};

class BrowserInitiatedAutoPictureInPictureBrowserTest
    : public AutoPictureInPictureWithVideoPlaybackBrowserTest {
 public:
  BrowserInitiatedAutoPictureInPictureBrowserTest() = default;
  BrowserInitiatedAutoPictureInPictureBrowserTest(
      const BrowserInitiatedAutoPictureInPictureBrowserTest&) = delete;
  BrowserInitiatedAutoPictureInPictureBrowserTest& operator=(
      const BrowserInitiatedAutoPictureInPictureBrowserTest&) = delete;

  std::vector<base::test::FeatureRef> GetEnabledFeatures() override {
    auto features =
        AutoPictureInPictureWithVideoPlaybackBrowserTest::GetEnabledFeatures();
    features.push_back(
        blink::features::kBrowserInitiatedAutomaticPictureInPicture);
    return features;
  }

  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    return {};
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       OpensAndClosesVideoAutopip) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}

// "Back to tab" activates the opener tab, which exits auto picture-in-picture
// and closes the window before the controller closes it itself.
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       BackToTabClosesVideoAutopip) {
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  SwitchToNewTabAndWaitForAutoPip();
  ASSERT_TRUE(web_contents->HasPictureInPictureVideo());

  content::MediaStartStopObserver exit_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);
  EXPECT_TRUE(PictureInPictureWindowManager::GetInstance()
                  ->ExitPictureInPictureViaWindowUi(
                      PictureInPictureWindowManager::UiBehavior::
                          kCloseWindowAndFocusOpener));
  exit_pip_observer.Wait();

  EXPECT_EQ(web_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());
  EXPECT_FALSE(web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(AutoPictureInPictureTabHelper::FromWebContents(web_contents)
                   ->IsInAutoPictureInPicture());
  EXPECT_FALSE(
      PictureInPictureWindowManager::GetInstance()->IsInPictureInPicture());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesNotAutopip_WhenTabIsBeingVisiblyCaptured) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Simulate the tab being actively captured via getDisplayMedia tab capture.
  base::ScopedClosureRunner capture_handle =
      web_contents->IncrementCapturerCount(gfx::Size(1280, 720),
                                           /*stay_hidden=*/false,
                                           /*stay_awake=*/true,
                                           /*is_activity=*/true);
  ASSERT_TRUE(web_contents->IsBeingVisiblyCaptured());

  // Switching to another tab while this tab is being visibly captured should
  // NOT trigger Auto-PiP on the captured tab.
  SwitchToNewTabAndDontExpectAutopip();
}

// TODO(crbug.com/335630150): Flaky.
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DISABLED_OpensAndClosesDocumentAutopip) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/false,
                                        /*should_document_pip=*/true);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesDocumentAutopip_VideoInLocalIframe) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  // Move the video element into an iframe.
  EXPECT_TRUE(ExecJs(web_contents->GetPrimaryMainFrame(), R"(
      const iframe = document.createElement("iframe");
      iframe.style.width = "100%";
      iframe.style.height = "100%";
      iframe.style.position = "absolute";

      document.body.appendChild(iframe);
      iframe.contentDocument.body.appendChild(video);
  )"));

  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  // There should be a picture-in-picture window, since the video element is
  // inside a local iframe.
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/false,
                                        /*should_document_pip=*/true);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesNotDocumentAutopip_VideoInRemoteIFrame) {
  // Load a page that registers for autopip.
  LoadIframeAutoDocumentMediaPlaybackPipPage(browser());

  // Get the render frame host for main_frame (a.com) and sub_frame (b.com).
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  auto* main_frame = web_contents->GetPrimaryMainFrame();
  auto* sub_frame = ChildFrameAt(main_frame, 0);

  // Register message handler for b.com to handle `playVideo` message actions.
  ASSERT_TRUE(ExecJs(sub_frame, R"(
      window.addEventListener('message', (event) => {
          console.log(`Received message: ${event.data.action}`);
          if(event.data.action == 'playVideo') {
            playVideo();
          }
      });
  )"));

  // Send a `postMessage` to b.com to start video playback.
  PlayIframeVideo(main_frame);

  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // There should not be a picture-in-picture window, since the video element is
  // inside a remote iframe.
  SwitchToNewTabAndDontExpectAutopip();

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  EXPECT_FALSE(tab_helper->has_safe_url_);
  EXPECT_FALSE(tab_helper->IsEligibleForAutoPictureInPicture(
      /*should_record_blocking_metrics=*/false));

  // Verify that `MeetsMediaEngagementConditions` returns false (even though the
  // mock high engagement is set to return true), since the video element is
  // within a remote iframe.
  EXPECT_FALSE(tab_helper->MeetsMediaEngagementConditions());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesNotVideoAutopip_NotRecentlyAudible) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);

  // Wait for video to be recently audible, to ensure we start from a known
  // state. Then mute audio and wait for video to not be recently audible.
  WaitForWasRecentlyAudible(web_contents, /*expected_recently_audible=*/true);
  MuteVideo(web_contents);
  WaitForWasRecentlyAudible(web_contents, /*expected_recently_audible=*/false);

  SwitchToNewTabAndDontExpectAutopip();
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesNotVideoAutopip_DangerousURL) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  AddDangerousUrl(web_contents->GetLastCommittedURL());
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  SwitchToNewTabAndDontExpectAutopip();
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesNotVideoAutopip_FromSafeToDangerousURL) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  // Expect AutoPiP since URL is safe.
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);

  // Do not expect AutoPiP since URL is unsafe.
  AddDangerousUrl(web_contents->GetLastCommittedURL());
  SwitchToNewTabAndDontExpectAutopip();
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesVideoAutopip_FromDangerousToSafeURL) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  AddDangerousUrl(web_contents->GetLastCommittedURL());
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  // Do not expect AutoPiP since URL is unsafe.
  SwitchToNewTabAndDontExpectAutopip();
  SwitchToExistingTab(web_contents);

  // Expect AutoPiP since URL is safe.
  ClearDangerousUrl(web_contents->GetLastCommittedURL());
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesNotVideoAutopip_LowEngagementScore) {
  // Load a page, with HTTPS scheme, that registers for autopip and start video
  // playback.
  ASSERT_TRUE(embedded_https_test_server().Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "a.com", "/media/picture-in-picture/autopip-video.html")));

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(web_contents->GetLastCommittedURL().SchemeIs(url::kHttpsScheme));
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(false);
  WaitForWasRecentlyAudible(web_contents);

  SwitchToNewTabAndDontExpectAutopip();
}

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureWithVideoPlaybackBrowserTest,
    DoesVideoAutopip_LowEngagementScoreAndUrlWithFileScheme) {
  // Load a page, with file scheme, that registers for autopip and start video
  // playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(web_contents->GetLastCommittedURL().SchemeIsFile());
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(false);
  WaitForWasRecentlyAudible(web_contents);

  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureWithVideoPlaybackBrowserTest,
    DoesVideoAutopip_ContentSettingAllowAndLowEngagementScore) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);

  // Set content setting to allow and has high media engagement to false.
  SetContentSetting(web_contents, CONTENT_SETTING_ALLOW);
  SetExpectedHasHighEngagement(false);

  // Verify that we did enter pip, even though media engagement is low. This is
  // because media engagement is ignored when content setting is set to allow.
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       CanAutoDocPipWithCameraMicrophone) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  GetUserMediaAndAccept(browser()->GetTabStripModel()->GetActiveWebContents());

  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/false,
                                        /*should_document_pip=*/true);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       CanAutoVideoPipWithCameraMicrophone) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  // Click the button to select the "video" PiP type.
  SetPiPTypeToVideo(web_contents);

  // Wait for the "VIDEO_PIP_READY" signal from the page indicating that the
  // video element has loaded metadata.
  const std::u16string pip_ready_title = u"VIDEO_PIP_READY";
  content::TitleWatcher title_watcher(web_contents, pip_ready_title);
  EXPECT_EQ(title_watcher.WaitAndGetTitle(), pip_ready_title);

  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}

// Regression test for crbug.com/575048405.
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       DoesNotAutopip_CameraMicrophoneWithCrossOriginSubframe) {
  LoadCameraMicrophonePage(browser(), "a.com");
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  GetUserMediaAndAccept(web_contents);

  // Detach the stream from the main frame's video element while keeping the
  // MediaStream active, so the tab is still capturing camera/microphone but the
  // main frame has no active MediaSession player.
  ASSERT_TRUE(ExecJs(
      main_frame, "document.getElementById('local-view').srcObject = null;"));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "b.com", base::FilePath(FILE_PATH_LITERAL("/"))
                   .Append(kAutoVideoPipPage)
                   .MaybeAsASCII());
  content::TestNavigationObserver load_observer(web_contents);
  ASSERT_TRUE(ExecJs(
      main_frame,
      content::JsReplace("const iframe = document.createElement('iframe');"
                         "iframe.src = $1;"
                         "document.body.appendChild(iframe);",
                         subframe_url)));
  load_observer.Wait();

  content::RenderFrameHost* sub_frame = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(sub_frame);

  ASSERT_TRUE(ExecJs(sub_frame, R"(
      window.autopipCallbackInvoked = false;
      navigator.mediaSession.setActionHandler('enterpictureinpicture', () => {
        window.autopipCallbackInvoked = true;
        video.requestPictureInPicture();
      });
      playVideo();
  )"));
  WaitForMediaSessionPlaying(web_contents);

  ASSERT_EQ(sub_frame,
            content::MediaSession::Get(web_contents)->GetRoutedFrame());

  SwitchToNewTabAndDontExpectAutopip();
  EXPECT_EQ(false, EvalJs(sub_frame, "window.autopipCallbackInvoked"));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       CannotAutopipViaHttp) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  // Since it's hard to test that autopip is not triggered, settle to make sure
  // that the tab helper switches from "okay" to "not okay".
  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  ASSERT_NE(nullptr, tab_helper);
  EXPECT_TRUE(tab_helper->IsEligibleForAutoPictureInPicture(
      /*should_record_blocking_metrics=*/false));
  OverrideURL(GURL("http://should.not.work.com"));
  EXPECT_FALSE(tab_helper->IsEligibleForAutoPictureInPicture(
      /*should_record_blocking_metrics=*/false));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       CanAutopipViaHttps) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  GetUserMediaAndAccept(browser()->GetTabStripModel()->GetActiveWebContents());
  OverrideURL(GURL("https://should.work.great.com"));

  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/false,
                                        /*should_document_pip=*/true);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       AutoPipDoesNotGrantUserActivation) {
  LoadCameraMicrophonePage(browser(), "a.com");
  auto* opener_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAcceptWithoutUserGesture(opener_contents);

  // Set up an enterpictureinpicture handler that attempts to open a popup
  // window.
  ASSERT_TRUE(content::ExecJs(opener_contents, R"(
    navigator.mediaSession.setActionHandler('enterpictureinpicture', () => {
      window.open('about:blank', '_blank');
      document.title = 'ACTION_HANDLED';
    });
  )",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(opener_contents);
  tab_helper->set_clock_for_testing(&test_clock());

  content::TitleWatcher title_watcher(opener_contents, u"ACTION_HANDLED");
  OpenNewTab(browser());
  EXPECT_EQ(u"ACTION_HANDLED", title_watcher.WaitAndGetTitle());

  // Entering Auto Picture-in-Picture does not grant user activation, so the
  // popup attempt is blocked by the popup blocker (tab count remains 2).
  EXPECT_EQ(2, browser()->tab_strip_model()->count());
  EXPECT_FALSE(
      opener_contents->GetPrimaryMainFrame()->HasTransientUserActivation());
  EXPECT_EQ(false, content::EvalJs(opener_contents,
                                   "navigator.userActivation.isActive",
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       PopupAttemptDoesNotConsumePipToken_DocumentPip) {
  LoadCameraMicrophonePage(browser(), "a.com");
  auto* opener_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAcceptWithoutUserGesture(opener_contents);

  // Set up an enterpictureinpicture handler that first attempts to open a popup
  // window, then opens Picture-in-Picture.
  ASSERT_TRUE(content::ExecJs(opener_contents, R"(
    navigator.mediaSession.setActionHandler('enterpictureinpicture', () => {
      window.open('about:blank', '_blank');
      openPip();
    });
  )",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  SwitchToNewTabAndWaitForAutoPip();

  // Entering Auto Picture-in-Picture does not grant user activation, so the
  // popup attempt is blocked by the popup blocker (tab count remains 2).
  EXPECT_EQ(2, browser()->tab_strip_model()->count());
  EXPECT_FALSE(
      opener_contents->GetPrimaryMainFrame()->HasTransientUserActivation());
  EXPECT_EQ(false, content::EvalJs(opener_contents,
                                   "navigator.userActivation.isActive",
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // The blocked popup attempt does not consume the Picture-in-Picture token,
  // allowing subsequent Picture-in-Picture window creation to complete.
  EXPECT_TRUE(opener_contents->HasPictureInPictureDocument());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       PopupAttemptDoesNotConsumePipToken_VideoPip) {
  LoadCameraMicrophonePage(browser(), "a.com");
  auto* opener_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAcceptWithoutUserGesture(opener_contents);

  // Select the "video" PiP type without injecting a synthetic user gesture.
  ASSERT_TRUE(content::ExecJs(
      opener_contents, "document.getElementById('select-video-pip').click();",
      content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // Wait for the "VIDEO_PIP_READY" signal from the page indicating that the
  // video element has loaded metadata.
  const std::u16string pip_ready_title = u"VIDEO_PIP_READY";
  content::TitleWatcher title_watcher(opener_contents, pip_ready_title);
  EXPECT_EQ(title_watcher.WaitAndGetTitle(), pip_ready_title);

  // Set up an enterpictureinpicture handler that first attempts to open a popup
  // window, then opens Picture-in-Picture.
  ASSERT_TRUE(content::ExecJs(opener_contents, R"(
    navigator.mediaSession.setActionHandler('enterpictureinpicture', () => {
      window.open('about:blank', '_blank');
      openPip();
    });
  )",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  SwitchToNewTabAndWaitForAutoPip();

  // Entering Auto Picture-in-Picture does not grant user activation, so the
  // popup attempt is blocked by the popup blocker (tab count remains 2).
  EXPECT_EQ(2, browser()->tab_strip_model()->count());
  EXPECT_FALSE(
      opener_contents->GetPrimaryMainFrame()->HasTransientUserActivation());
  EXPECT_EQ(false, content::EvalJs(opener_contents,
                                   "navigator.userActivation.isActive",
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // The blocked popup attempt does not consume the Picture-in-Picture token,
  // allowing subsequent video Picture-in-Picture creation to complete.
  EXPECT_TRUE(opener_contents->HasPictureInPictureVideo());
}

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureTabHelperBrowserTest,
    ManualPipViaMediaSessionGrantsUserActivationAndOpensDocumentPip) {
  LoadCameraMicrophonePage(browser(), "a.com");
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAcceptWithoutUserGesture(web_contents);

  // Set up an enterpictureinpicture handler that opens Document PiP.
  ASSERT_TRUE(content::ExecJs(web_contents, R"(
    navigator.mediaSession.setActionHandler('enterpictureinpicture', () => {
      document.title = 'ACTION_HANDLED';
      openPip();
    });
  )",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  content::TitleWatcher title_watcher(web_contents, u"ACTION_HANDLED");
  content::MediaStartStopObserver enter_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);

  // Trigger manual PiP via MediaSession.
  content::MediaSession::Get(web_contents)->EnterPictureInPicture();
  EXPECT_EQ(u"ACTION_HANDLED", title_watcher.WaitAndGetTitle());
  enter_pip_observer.Wait();

  // Opening the window consumed transient user activation.
  EXPECT_FALSE(
      web_contents->GetPrimaryMainFrame()->HasTransientUserActivation());

  // Confirm that user activation was granted prior to being consumed by opening
  // the Picture-in-Picture window.
  EXPECT_EQ(true, content::EvalJs(web_contents,
                                  "navigator.userActivation.hasBeenActive",
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());
}

namespace {

std::string DocumentPipBackendTestName(
    const testing::TestParamInfo<bool>& info) {
  return info.param ? "Standalone" : "BrowserBacked";
}

}  // namespace

// Runs Document PiP tests from `Base` with either the Browser-backed or the
// standalone PiP window.
template <typename Base>
class DocumentPipBackendBrowserTest : public Base,
                                      public testing::WithParamInterface<bool> {
 protected:
  bool standalone_enabled() const { return GetParam(); }

  std::vector<base::test::FeatureRef> GetEnabledFeatures() override {
    auto enabled_features = Base::GetEnabledFeatures();
    if (standalone_enabled()) {
      enabled_features.push_back(features::kDocumentPipStandaloneWindow);
    }
    return enabled_features;
  }

  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    auto disabled_features = Base::GetDisabledFeatures();
    if (!standalone_enabled()) {
      disabled_features.push_back(features::kDocumentPipStandaloneWindow);
    }
    return disabled_features;
  }

  void ExpectPipBackend(content::WebContents* pip_contents) {
    auto* host = DocumentPipHost::FromChildWebContents(pip_contents);
    auto* pip_browser_view = BrowserView::GetBrowserViewForNativeWindow(
        pip_contents->GetTopLevelNativeWindow());
    if (standalone_enabled()) {
      EXPECT_NE(nullptr, host);
      EXPECT_EQ(nullptr, pip_browser_view);
    } else {
      EXPECT_EQ(nullptr, host);
      ASSERT_NE(nullptr, pip_browser_view);
      EXPECT_TRUE(pip_browser_view->GetIsPictureInPictureType());
    }
  }
};

class AutoPictureInPictureDocumentPipBackendBrowserTest
    : public DocumentPipBackendBrowserTest<
          AutoPictureInPictureTabHelperBrowserTest> {};

INSTANTIATE_TEST_SUITE_P(All,
                         AutoPictureInPictureDocumentPipBackendBrowserTest,
                         testing::Bool(),
                         &DocumentPipBackendTestName);

#if BUILDFLAG(IS_LINUX)
#define MAYBE_OverlaySettingViewIsShownForDocumentPip \
  DISABLED_OverlaySettingViewIsShownForDocumentPip
#else
#define MAYBE_OverlaySettingViewIsShownForDocumentPip \
  OverlaySettingViewIsShownForDocumentPip
#endif
IN_PROC_BROWSER_TEST_P(AutoPictureInPictureDocumentPipBackendBrowserTest,
                       MAYBE_OverlaySettingViewIsShownForDocumentPip) {
  auto* window_manager = PictureInPictureWindowManager::GetInstance();

  LoadCameraMicrophonePage(browser());
  auto* opener_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(opener_contents);
  {
    content::MediaStartStopObserver enter_pip_observer(
        opener_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    OpenNewTab(browser());
    enter_pip_observer.Wait();
    // NOTE: this does not guarantee that pip is opened, only that the
    // mediasession action has been sent.
  }

  auto* pip_contents = window_manager->GetChildWebContents();
  ASSERT_TRUE(pip_contents);
  ExpectPipBackend(pip_contents);
  auto* overlay_view = GetOverlayViewFromDocumentPipWindow();
  // The overlay should be shown.
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(WaitForAutoPipSettingView(overlay_view));

  // Verify that input has been blocked.
  CheckIfEventsAreForwarded(pip_contents, /*expect_events=*/false);

  // Verify that acknowledging the helper restores it.
  overlay_view->get_view_for_testing()->simulate_button_press_for_testing(
      AutoPipSettingView::UiResult::kAllowOnce);
  CheckIfEventsAreForwarded(pip_contents, /*expect_events=*/true);
}

IN_PROC_BROWSER_TEST_P(AutoPictureInPictureDocumentPipBackendBrowserTest,
                       PromptResultRecorded_VideoConferencingAllowOnce) {
  // Load a page that registers for autopip and start video playback.
  LoadCameraMicrophonePage(browser(), "a.com");
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  base::HistogramTester histograms;
  {
    content::MediaStartStopObserver enter_pip_observer(
        web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    OpenNewTab(browser());
    enter_pip_observer.Wait();
  }
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());
  auto* pip_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_TRUE(pip_contents);
  ExpectPipBackend(pip_contents);

  auto* const overlay_view = GetOverlayViewFromDocumentPipWindow();
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(WaitForAutoPipSettingView(overlay_view));
  overlay_view->get_view_for_testing()->simulate_button_press_for_testing(
      AutoPipSettingView::UiResult::kAllowOnce);

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kVideoConferencingHistogram);

  // Verify metrics.
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(static_cast<int>(PromptResult::kAllowOnce)));
  CheckPromptResultUkmRecorded(web_contents->GetLastCommittedURL(),
                               UkmEntry::kVideoConferencingName,
                               PromptResult::kAllowOnce);
}

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureTabHelperBrowserTest,
    PromptResultRecorded_VideoConferencingNotShownAllowedOnEveryVisit) {
  // Load a page that registers for autopip and start video playback.
  LoadCameraMicrophonePage(browser(), "a.com");
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(browser()->GetTabStripModel()->GetActiveWebContents());
  SetContentSetting(web_contents, CONTENT_SETTING_ALLOW);

  base::HistogramTester histograms;
  {
    content::MediaStartStopObserver enter_pip_observer(
        web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    OpenNewTab(browser());
    enter_pip_observer.Wait();
  }
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kVideoConferencingHistogram);

  // Verify metrics.
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(static_cast<int>(
                   PromptResult::kNotShownAllowedOnEveryVisit)));
  CheckPromptResultUkmRecorded(web_contents->GetLastCommittedURL(),
                               UkmEntry::kVideoConferencingName,
                               PromptResult::kNotShownAllowedOnEveryVisit);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       PromptResultRecorded_VideoConferencingNotShownBlocked) {
  // Load a page that registers for autopip and start video playback.
  LoadCameraMicrophonePage(browser(), "a.com");
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(browser()->GetTabStripModel()->GetActiveWebContents());
  SetContentSetting(web_contents, CONTENT_SETTING_BLOCK);

  base::HistogramTester histograms;
  OpenNewTab(browser());
  EXPECT_FALSE(web_contents->HasPictureInPictureDocument());

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kVideoConferencingHistogram);

  // Verify metrics.
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(
      1, samples->GetCount(static_cast<int>(PromptResult::kNotShownBlocked)));
  CheckPromptResultUkmRecorded(web_contents->GetLastCommittedURL(),
                               UkmEntry::kVideoConferencingName,
                               PromptResult::kNotShownBlocked);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       PromptResultNotRecorded) {
  // Load a page that registers for autopip and do not starts using
  // camera/microphone.
  LoadCameraMicrophonePage(browser(), "a.com");
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  ASSERT_NE(nullptr, tab_helper);
  EXPECT_FALSE(tab_helper->MeetsVideoPlaybackConditions());
  EXPECT_FALSE(tab_helper->IsUsingCameraOrMicrophone());

  // Check for autopip eligibility, and verify that no prompt results are
  // recorded.
  base::HistogramTester histograms;
  EXPECT_FALSE(tab_helper->IsEligibleForAutoPictureInPicture(
      /*should_record_blocking_metrics=*/true));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kVideoConferencingHistogram);

  // Verify metrics.
  EXPECT_EQ(0, samples->TotalCount());
  CheckPromptResultUkmMetricNotRecorded(web_contents->GetLastCommittedURL(),
                                        UkmEntry::kVideoConferencingName);
}

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureTabHelperBrowserTest,
    PromptResultRecorded_VideoConferencingNotShownIncognito) {
  // Load a page that registers for autopip and start video playback.
  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  LoadCameraMicrophonePage(incognito_browser, "a.com");
  auto* web_contents =
      incognito_browser->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(
      incognito_browser->GetTabStripModel()->GetActiveWebContents());
  SetContentSetting(web_contents, CONTENT_SETTING_ASK);

  base::HistogramTester histograms;
  OpenNewTab(incognito_browser);
  EXPECT_FALSE(web_contents->HasPictureInPictureDocument());

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kVideoConferencingHistogram);

  // Verify metrics.
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(
      1, samples->GetCount(static_cast<int>(PromptResult::kNotShownIncognito)));
  CheckPromptResultUkmMetricNotRecorded(web_contents->GetLastCommittedURL(),
                                        UkmEntry::kVideoConferencingName);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       VideoConferencingTotalTimeRecorded) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  // Trigger metric recording.
  base::HistogramTester histograms;
  SwitchToNewTabAndWaitForAutoPip();
  test_clock().Advance(base::Milliseconds(5000));
  SwitchBackToOpenerAndWaitForPipToClose();

  // Verify expectations.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples = histograms.GetHistogramSamplesSinceCreation(
      kVideoConferencingTotalTimeHistogram);
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(5000));
}

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureTabHelperBrowserTest,
    ManuallyOpenedPip_VideoConferencingTotalTimeNotRecorded) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  // Set clock for testing.
  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  tab_helper->set_clock_for_testing(&test_clock());

  base::HistogramTester histograms;

  // Open a picture-in-picture window manually.
  content::MediaStartStopObserver enter_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  web_contents->GetPrimaryMainFrame()->ExecuteJavaScriptWithUserGestureForTests(
      u"openPip({disallowReturnToOpener: false})", base::NullCallback(),
      content::ISOLATED_WORLD_ID_GLOBAL);
  enter_pip_observer.Wait();

  // Trigger metric recording.
  test_clock().Advance(base::Milliseconds(5000));
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  web_contents->ClosePage();
  observer.Wait();

  // Verify expectations.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples = histograms.GetHistogramSamplesSinceCreation(
      kVideoConferencingTotalTimeHistogram);
  EXPECT_EQ(0, samples->TotalCount());
}

// TODO(crbug.com/394322967): Flaky. Re-enable when fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_VideoConferencing_TotalPipTimeForSessionRecorded \
  DISABLED_VideoConferencing_TotalPipTimeForSessionRecorded
#else
#define MAYBE_VideoConferencing_TotalPipTimeForSessionRecorded \
  VideoConferencing_TotalPipTimeForSessionRecorded
#endif
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       MAYBE_VideoConferencing_TotalPipTimeForSessionRecorded) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  // Simulate the accumulatation of video conferencing pip time.
  base::HistogramTester histograms;
  SwitchToNewTabAndWaitForAutoPip();
  test_clock().Advance(base::Milliseconds(5000));
  SwitchBackToOpenerAndWaitForPipToClose();

  SwitchToNewTabAndWaitForAutoPip();
  test_clock().Advance(base::Milliseconds(5000));
  SwitchBackToOpenerAndWaitForPipToClose();

  // Trigger metric recording.
  CloseBrowserSynchronously(browser());

  // Verify expectations.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples = histograms.GetHistogramSamplesSinceCreation(
      kVideoConferencingTotalTimeForSessionHistogram);
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(10000));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       AutoPipReasonSetForDocumentPip_VideoConferencing) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  EXPECT_EQ(media::PictureInPictureEventsInfo::AutoPipReason::kUnknown,
            GetAutoPipReason(*web_contents));
  SwitchToNewTabAndWaitForAutoPip();
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  ASSERT_NE(nullptr, tab_helper);

  media::PictureInPictureEventsInfo::AutoPipReason expected_reason =
      media::PictureInPictureEventsInfo::AutoPipReason::kVideoConferencing;
  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));

  SwitchBackToOpenerAndWaitForPipToClose();
  expected_reason = media::PictureInPictureEventsInfo::AutoPipReason::kUnknown;
  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       AutoPipPermissionShownInPageInfoOnChange) {
  // Load a page that can register for autopip.
  ASSERT_TRUE(embedded_https_test_server().Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(
          "a.com",
          "/media/picture-in-picture/autopip-toggle-registration.html")));
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  OpenPageInfoBubble(browser());

  // Initially, the permission should not be shown.
  EXPECT_FALSE(IsPermissionPresentInPageInfo(
      web_contents, ContentSettingsType::AUTO_PICTURE_IN_PICTURE));

  // Simulate the page registering for auto-pip, and wait for the page info
  // widget to resize.
  views::Widget* page_info_widget =
      PageInfoBubbleViewBase::GetPageInfoBubbleForTesting(web_contents)
          ->GetWidget();
  ASSERT_TRUE(page_info_widget);

  const gfx::Rect bounds_before_register =
      page_info_widget->GetWindowBoundsInScreen();
  web_contents->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
      u"register()", base::NullCallback(), content::ISOLATED_WORLD_ID_GLOBAL);
  WaitForMediaSessionActionRegistered(web_contents);
  WidgetBoundsChangeWaiter(page_info_widget,
                           WidgetBoundsChangeWaiter::Comparison::kIsDifferent)
      .Wait(bounds_before_register);

  // Now the permission should be shown.
  EXPECT_TRUE(IsPermissionPresentInPageInfo(
      web_contents, ContentSettingsType::AUTO_PICTURE_IN_PICTURE));

  // After unregistering, the permission should still be shown.
  web_contents->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
      u"unregister()", base::NullCallback(), content::ISOLATED_WORLD_ID_GLOBAL);
  WaitForMediaSessionActionUnregistered(web_contents);

  EXPECT_TRUE(IsPermissionPresentInPageInfo(
      web_contents, ContentSettingsType::AUTO_PICTURE_IN_PICTURE));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       AutoPipReasonSetForDocumentPip_Unknown) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  media::PictureInPictureEventsInfo::AutoPipReason expected_reason =
      media::PictureInPictureEventsInfo::AutoPipReason::kUnknown;
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));

  // Open a picture-in-picture window manually.
  content::MediaStartStopObserver enter_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  OpenPipManually(web_contents);
  enter_pip_observer.Wait();
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  ASSERT_NE(nullptr, tab_helper);

  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));

  ui_test_utils::BrowserDestroyedObserver observer(browser());
  web_contents->ClosePage();
  observer.Wait();
}

IN_PROC_BROWSER_TEST_P(AutoPictureInPictureDocumentPipBackendBrowserTest,
                       CachedBoundsUsedWhenPermissionPromtNotVisible) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  // Allow the AUTO_PICTURE_IN_PICTURE content setting. This will prevent
  // showing the permission prompt.
  SetContentSetting(web_contents, CONTENT_SETTING_ALLOW);
  SwitchToNewTabAndWaitForAutoPip();

  // Wait for widget to be visible.
  auto* pip_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_contents);
  ExpectPipBackend(pip_contents);
  auto* pip_widget = views::Widget::GetWidgetForNativeWindow(
      pip_contents->GetTopLevelNativeWindow());
  ASSERT_TRUE(pip_widget);
  views::test::WidgetVisibleWaiter(pip_widget).Wait();

  // Get the current picture-in-picture window bounds.
  const gfx::Rect initial_bounds = pip_widget->GetWindowBoundsInScreen();

  // Move the picture-in-picture window to a new location.
  const gfx::Rect moved_bounds = initial_bounds - gfx::Vector2d(5, 10);
  pip_widget->SetBounds(moved_bounds);

  // Wait for the move to complete, and close the picture-in-picture window.
  WidgetBoundsChangeWaiter(pip_widget,
                           WidgetBoundsChangeWaiter::Comparison::kIsEqual)
      .Wait(moved_bounds);
  SwitchBackToOpenerAndWaitForPipToClose();

  // Re-open the picture-in-picture window, and verify that the new new and old
  // bounds are equal.
  SwitchToNewTabAndWaitForAutoPip();
  auto* new_pip_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_NE(nullptr, new_pip_contents);
  ExpectPipBackend(new_pip_contents);
  auto* new_pip_widget = views::Widget::GetWidgetForNativeWindow(
      new_pip_contents->GetTopLevelNativeWindow());
  ASSERT_TRUE(new_pip_widget);
  EXPECT_EQ(moved_bounds, new_pip_widget->GetWindowBoundsInScreen());
}

IN_PROC_BROWSER_TEST_P(AutoPictureInPictureDocumentPipBackendBrowserTest,
                       CachedBoundsIgnoredWhenPermissionPromtIsVisible) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  // Switch to a new tab and wait for auto picture-in-piture, the permission
  // prompt should be shown.
  SwitchToNewTabAndWaitForAutoPip();

  // Wait for widget to be visible.
  auto* pip_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_contents);
  ExpectPipBackend(pip_contents);
  auto* pip_widget = views::Widget::GetWidgetForNativeWindow(
      pip_contents->GetTopLevelNativeWindow());
  ASSERT_TRUE(pip_widget);
  views::test::WidgetVisibleWaiter(pip_widget).Wait();

  // Get the current picture-in-picture window bounds.
  const gfx::Rect initial_bounds = pip_widget->GetWindowBoundsInScreen();

  // Move the picture-in-picture window to a new location.
  const gfx::Rect moved_bounds = initial_bounds - gfx::Vector2d(5, 10);
  pip_widget->SetBounds(moved_bounds);

  // Wait for the move to complete, and close the picture-in-picture window.
  WidgetBoundsChangeWaiter(pip_widget,
                           WidgetBoundsChangeWaiter::Comparison::kIsEqual)
      .Wait(moved_bounds);
  SwitchBackToOpenerAndWaitForPipToClose();

  // Re-open the picture-in-picture window, and verify that the new new and old
  // bounds are not equal.
  SwitchToNewTabAndWaitForAutoPip();
  auto* new_pip_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_NE(nullptr, new_pip_contents);
  ExpectPipBackend(new_pip_contents);
  auto* new_pip_widget = views::Widget::GetWidgetForNativeWindow(
      new_pip_contents->GetTopLevelNativeWindow());
  ASSERT_TRUE(new_pip_widget);
  EXPECT_NE(moved_bounds, new_pip_widget->GetWindowBoundsInScreen());
  WidgetBoundsChangeWaiter(new_pip_widget,
                           WidgetBoundsChangeWaiter::Comparison::kIsEqual)
      .Wait(initial_bounds);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesNotAutopipWithoutPlayback) {
  // Load a page that registers for autopip but doesn't start playback.
  LoadAutoVideoPipPage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Open and switch to a new tab.
  OpenNewTab(browser());

  // There should not be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesNotAutopipWhenPaused) {
  // Load a page that registers for autopip and start video playback.
  LOG(ERROR) << "DEBUG: loading video page";
  LoadAutoVideoPipPage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  LOG(ERROR) << "DEBUG: starting playback";
  PlayVideo(original_web_contents);
  LOG(ERROR) << "DEBUG: waiting for audio focus";
  WaitForAudioFocusGained();
  LOG(ERROR) << "DEBUG: waiting for playing";
  WaitForMediaSessionPlaying(original_web_contents);
  WaitForWasRecentlyAudible(original_web_contents);
  SetExpectedHasHighEngagement(true);

  // Pause the video.
  LOG(ERROR) << "DEBUG: pausing playback";
  PauseVideo(original_web_contents);
  LOG(ERROR) << "DEBUG: waiting for mediasession pause";
  WaitForMediaSessionPaused(original_web_contents);

  // There should not currently be a picture-in-picture window.
  LOG(ERROR) << "DEBUG: checking in on expectations";
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Open and switch to a new tab.
  LOG(ERROR) << "DEBUG: opening a new tab";
  OpenNewTab(browser());

  // There should not be a picture-in-picture window.
  LOG(ERROR) << "DEBUG: again checking in on expectations";
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
}

// TODO(crbug.com/335565116): Re-enable this test.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#define MAYBE_OverlaySettingViewIsShownForVideoPip \
  DISABLED_OverlaySettingViewIsShownForVideoPip
#else
#define MAYBE_OverlaySettingViewIsShownForVideoPip \
  OverlaySettingViewIsShownForVideoPip
#endif
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       MAYBE_OverlaySettingViewIsShownForVideoPip) {
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  {
    // Open and switch to a new tab.
    content::MediaStartStopObserver enter_pip_observer(
        web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    OpenNewTab(browser());
    enter_pip_observer.Wait();
  }

  // Make sure that the overlay view is shown.
  EXPECT_TRUE(GetOverlayViewFromVideoPipWindow());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       OverlayViewRemovedWhenHidden) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Set content setting to CONTENT_SETTING_ASK.
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  SetContentSetting(original_web_contents, CONTENT_SETTING_ASK);
  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(original_web_contents);

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
  // The tab helper should not report that we are, or would be, in auto-pip.
  EXPECT_FALSE(tab_helper->AreAutoPictureInPicturePreconditionsMet());
  EXPECT_FALSE(tab_helper->IsInAutoPictureInPicture());

  {
    // Open and switch to a new tab.
    content::MediaStartStopObserver enter_pip_observer(
        original_web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    OpenNewTab(browser());
    enter_pip_observer.Wait();
  }

  // A picture-in-picture window of the correct type should automatically
  // open.
  EXPECT_TRUE(original_web_contents->HasPictureInPictureVideo());

  auto* const video_overlay_view = GetOverlayViewFromVideoPipWindow();

  // Get AutoPipSettingView "allow once" button and click it.
  auto* allow_once_button = views::Button::AsButton(
      video_overlay_view->get_view_for_testing()
          ->GetWidget()
          ->GetContentsView()
          ->GetViewByID(
              static_cast<int>(AutoPipSettingView::UiResult::kAllowOnce)));
  PerformMouseClickOnButton(allow_once_button);

  // Verify that the AutoPipSettingOverlay view has been removed.
  EXPECT_EQ(nullptr, GetOverlayViewFromVideoPipWindow());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       DoesNotCloseManuallyOpenedPip) {
  // Load a page that registers for autopip.
  LoadCameraMicrophonePage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(original_web_contents);

  // Open a picture-in-picture window manually.
  content::MediaStartStopObserver enter_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  OpenPipManually(original_web_contents);
  enter_pip_observer.Wait();

  // A pip window should have opened.
  EXPECT_TRUE(original_web_contents->HasPictureInPictureDocument());

  // Open and switch to a new tab.
  OpenNewTab(browser());

  // The pip window should still be open.
  EXPECT_TRUE(original_web_contents->HasPictureInPictureDocument());

  // Switch back to the original tab and let any posted exit task run.
  SwitchToExistingTab(original_web_contents);
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  // The pip window should still be open.
  EXPECT_TRUE(original_web_contents->HasPictureInPictureDocument());
}

// TODO(https://crbug.com/371850487): failing on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_ShowsMostRecentlyHiddenTab DISABLED_ShowsMostRecentlyHiddenTab
#else
#define MAYBE_ShowsMostRecentlyHiddenTab ShowsMostRecentlyHiddenTab
#endif
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       MAYBE_ShowsMostRecentlyHiddenTab) {
  // Load a page that registers for autopip.
  LoadCameraMicrophonePage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(original_web_contents);

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Open and switch to a new tab.
  {
    content::MediaStartStopObserver enter_pip_observer(
        original_web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    OpenNewTab(browser());
    enter_pip_observer.Wait();
  }

  // A picture-in-picture window should automatically open.
  EXPECT_TRUE(original_web_contents->HasPictureInPictureDocument());

  // In the new tab, load another autopip-eligible page.
  LoadCameraMicrophonePage(browser());
  auto* second_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(second_web_contents);

  // The original tab should still be in picture-in-picture.
  EXPECT_TRUE(original_web_contents->HasPictureInPictureDocument());
  EXPECT_FALSE(second_web_contents->HasPictureInPictureDocument());

  // Switch back to the original tab.  Since the original tab is in autopip,
  // switching back to it should allow the second tab's autopip to replace it.
  {
    content::MediaStartStopObserver exit_pip_observer(
        original_web_contents,
        content::MediaStartStopObserver::Type::kExitPictureInPicture);
    content::MediaStartStopObserver enter_pip_observer(
        second_web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    SwitchToExistingTab(original_web_contents);
    exit_pip_observer.Wait();
    enter_pip_observer.Wait();
  }

  // The second tab should now be in picture-in-picture.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
  EXPECT_TRUE(second_web_contents->HasPictureInPictureDocument());

  // Open a third tab.
  // Nothing should change, because leaving the original page while the second
  // page's autopip window is open will not replace the second page's autopip
  // window unless the second page is becoming active.
  OpenNewTab(browser());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
  EXPECT_TRUE(second_web_contents->HasPictureInPictureDocument());

  // Switch back to the second tab.
  {
    content::MediaStartStopObserver exit_pip_observer(
        second_web_contents,
        content::MediaStartStopObserver::Type::kExitPictureInPicture);
    SwitchToExistingTab(second_web_contents);
    exit_pip_observer.Wait();
  }

  // Nothing should be in picture-in-picture.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
  EXPECT_FALSE(second_web_contents->HasPictureInPictureDocument());
}

#if BUILDFLAG(IS_LINUX)
#define MAYBE_DoesNotAutopipWhenSwitchingToADifferentWindow \
  DISABLED_DoesNotAutopipWhenSwitchingToADifferentWindow
#else
#define MAYBE_DoesNotAutopipWhenSwitchingToADifferentWindow \
  DoesNotAutopipWhenSwitchingToADifferentWindow
#endif
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       MAYBE_DoesNotAutopipWhenSwitchingToADifferentWindow) {
  // Load a page that registers for autopip.
  LoadCameraMicrophonePage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(original_web_contents);

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Open and switch to a new popup window.
  OpenPopUp(browser());

  // There should not be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       RespectsAutoPictureInPictureContentSetting) {
  // Load a page that registers for autopip.
  LoadCameraMicrophonePage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(original_web_contents);

  // Disable the AUTO_PICTURE_IN_PICTURE content setting.
  SetContentSetting(original_web_contents, CONTENT_SETTING_BLOCK);

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Open and switch to a new tab.
  OpenNewTab(browser());
  auto* second_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // There should not be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Switch back to the original tab.
  SwitchToExistingTab(original_web_contents);

  // There should still be no picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Re-enable the content setting.
  SetContentSetting(original_web_contents, CONTENT_SETTING_ALLOW);

  // Switch back to the second tab.
  content::MediaStartStopObserver enter_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  SwitchToExistingTab(second_web_contents);
  enter_pip_observer.Wait();

  // A picture-in-picture window should automatically open.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_TRUE(original_web_contents->HasPictureInPictureDocument());

  // Switch back to the original tab.
  content::MediaStartStopObserver exit_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);
  SwitchToExistingTab(original_web_contents);
  exit_pip_observer.Wait();

  // There should no longer be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       ContentSettingAskIsBlockForIncognito) {
  // Load a page that registers for autopip.
  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  LoadCameraMicrophonePage(incognito_browser);
  auto* original_web_contents =
      incognito_browser->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(original_web_contents);

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Open and switch to a new tab.
  OpenNewTab(incognito_browser);
  auto* second_web_contents =
      incognito_browser->GetTabStripModel()->GetActiveWebContents();

  // There should not be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Switch back to the original tab.
  incognito_browser->GetTabStripModel()->ActivateTabAt(
      incognito_browser->GetTabStripModel()->GetIndexOfWebContents(
          original_web_contents));

  // There should still be no picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Explicitly enable the content setting.
  SetContentSetting(original_web_contents, CONTENT_SETTING_ALLOW);

  // Switch back to the second tab.
  content::MediaStartStopObserver enter_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  incognito_browser->GetTabStripModel()->ActivateTabAt(
      incognito_browser->GetTabStripModel()->GetIndexOfWebContents(
          second_web_contents));
  enter_pip_observer.Wait();

  // A picture-in-picture window should automatically open.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_TRUE(original_web_contents->HasPictureInPictureDocument());

  // Switch back to the original tab.
  content::MediaStartStopObserver exit_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);
  incognito_browser->GetTabStripModel()->ActivateTabAt(
      incognito_browser->GetTabStripModel()->GetIndexOfWebContents(
          original_web_contents));
  exit_pip_observer.Wait();

  // There should no longer be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
}

class AutoPictureInPictureTabHelperIsolatedModeBrowserTest
    : public AutoPictureInPictureTabHelperBrowserTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperIsolatedModeBrowserTest,
                       ContentSettingAskIsBlockForIsolatedMode) {
  // Load a page that registers for autopip.
  BrowserWindowInterface* isolated_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());
  LoadCameraMicrophonePage(isolated_browser);
  auto* original_web_contents =
      isolated_browser->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(original_web_contents);

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Open and switch to a new tab.
  OpenNewTab(isolated_browser);
  auto* second_web_contents =
      isolated_browser->GetTabStripModel()->GetActiveWebContents();

  // There should not be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Switch back to the original tab.
  isolated_browser->GetTabStripModel()->ActivateTabAt(
      isolated_browser->GetTabStripModel()->GetIndexOfWebContents(
          original_web_contents));

  // There should still be no picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Explicitly enable the content setting.
  SetContentSetting(original_web_contents, CONTENT_SETTING_ALLOW);

  // Switch back to the second tab.
  content::MediaStartStopObserver enter_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  isolated_browser->GetTabStripModel()->ActivateTabAt(
      isolated_browser->GetTabStripModel()->GetIndexOfWebContents(
          second_web_contents));
  enter_pip_observer.Wait();

  // A picture-in-picture window should automatically open.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_TRUE(original_web_contents->HasPictureInPictureDocument());

  // Switch back to the original tab.
  content::MediaStartStopObserver exit_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);
  isolated_browser->GetTabStripModel()->ActivateTabAt(
      isolated_browser->GetTabStripModel()->GetIndexOfWebContents(
          original_web_contents));
  exit_pip_observer.Wait();

  // There should no longer be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
}

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureTabHelperIsolatedModeBrowserTest,
    PromptResultRecorded_VideoConferencingNotShownIsolatedMode) {
  // Load a page that registers for autopip and start video playback.
  BrowserWindowInterface* isolated_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());
  LoadCameraMicrophonePage(isolated_browser, "a.com");
  auto* web_contents =
      isolated_browser->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(
      isolated_browser->GetTabStripModel()->GetActiveWebContents());
  SetContentSetting(web_contents, CONTENT_SETTING_ASK);

  base::HistogramTester histograms;
  OpenNewTab(isolated_browser);
  EXPECT_FALSE(web_contents->HasPictureInPictureDocument());

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kVideoConferencingHistogram);

  // Verify metrics.
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(
      1, samples->GetCount(static_cast<int>(PromptResult::kNotShownIncognito)));
  CheckPromptResultUkmMetricNotRecorded(web_contents->GetLastCommittedURL(),
                                        UkmEntry::kVideoConferencingName);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DoesNotAutopipIfNotRegistered) {
  // Load a page that does not register for autopip and start video playback.
  LoadNotRegisteredPage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(original_web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(original_web_contents);
  WaitForWasRecentlyAudible(original_web_contents);
  SetExpectedHasHighEngagement(true);

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  // Open and switch to a new tab.
  OpenNewTab(browser());

  // The page should not autopip since it is not registered.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       ImmediatelyClosesAutopipIfTabIsAlreadyFocused) {
  // Load a page that is registered for autopip (delayed).
  LoadAutopipDelayPage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(original_web_contents);

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  content::MediaStartStopObserver enter_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  content::MediaStartStopObserver exit_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);

  // Open and switch to a new tab.
  OpenNewTab(browser());

  // Immediately switch back to the original tab.
  SwitchToExistingTab(original_web_contents);

  // When the page enters autopip after its delay it should immediately be
  // exited.
  enter_pip_observer.Wait();
  exit_pip_observer.Wait();

  // The page should no longer be in picture-in-picture.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       ImmediatelyClosesVideoAutopipIfTabIsAlreadyFocused) {
  // Load a page that is registered for autopip (delayed).
  LoadAutopipDelayPage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(original_web_contents);
  SetPiPTypeToVideo(original_web_contents);

  const std::u16string pip_ready_title = u"VIDEO_PIP_READY";
  content::TitleWatcher title_watcher(original_web_contents, pip_ready_title);
  EXPECT_EQ(title_watcher.WaitAndGetTitle(), pip_ready_title);

  // Listen for `leavepictureinpicture` in the renderer so we can verify that
  // the renderer also exits picture-in-picture cleanly and doesn't get stuck
  // thinking the video is still in picture-in-picture.
  ASSERT_TRUE(content::ExecJs(original_web_contents, R"(
    window.leftPipPromise = new Promise(resolve => {
      document.getElementById('local-view').addEventListener(
          'leavepictureinpicture',
          () => resolve(document.pictureInPictureElement === null),
          {once: true});
    });
    true;
  )"));

  // There should not currently be a picture-in-picture window.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  content::MediaStartStopObserver enter_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  content::MediaStartStopObserver exit_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);

  // Open and switch to a new tab.
  OpenNewTab(browser());

  // Immediately switch back to the original tab.
  SwitchToExistingTab(original_web_contents);

  // When the page enters autopip after its delay it should immediately be
  // exited.
  enter_pip_observer.Wait();
  exit_pip_observer.Wait();

  // The page should no longer be in picture-in-picture in either the browser or
  // the renderer.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());
  EXPECT_EQ(true,
            content::EvalJs(original_web_contents, "window.leftPipPromise"));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       HasEverBeenRegistered) {
  // Load a page that can register and unregister for autopip.
  LoadAutopipToggleRegistrationPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  ASSERT_NE(nullptr, tab_helper);

  // Since the page has not yet registered, it should initially be false.
  EXPECT_FALSE(tab_helper->HasAutoPictureInPictureBeenRegistered());

  // Register for autopip. It should then return true.
  RegisterForAutopip(web_contents);
  WaitForMediaSessionActionRegistered(web_contents);
  EXPECT_TRUE(tab_helper->HasAutoPictureInPictureBeenRegistered());

  // After unregistering, it should still return true.
  UnregisterForAutopip(web_contents);
  WaitForMediaSessionActionUnregistered(web_contents);
  EXPECT_TRUE(tab_helper->HasAutoPictureInPictureBeenRegistered());

  // If we navigate the tab, it should return false again.
  LoadNotRegisteredPage(browser());
  EXPECT_FALSE(tab_helper->HasAutoPictureInPictureBeenRegistered());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       DoesNotOpenIfEmbargoed) {
  // Load a page that registers for autopip.
  LoadCameraMicrophonePage(browser());
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(original_web_contents);

  // Embargo!
  MockAutoBlocker auto_blocker;
  EXPECT_CALL(auto_blocker,
              IsEmbargoed(_, ContentSettingsType::AUTO_PICTURE_IN_PICTURE))
      .Times(AtLeast(1))
      .WillRepeatedly(Return(true));
  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(original_web_contents);
  tab_helper->set_auto_blocker_for_testing(&auto_blocker);

  // Open and switch to a new tab.
  content::MediaStartStopObserver enter_pip_observer(
      original_web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  OpenNewTab(browser());

  // A picture-in-picture window should not automatically open.
  EXPECT_FALSE(original_web_contents->HasPictureInPictureVideo());
  EXPECT_FALSE(original_web_contents->HasPictureInPictureDocument());

  tab_helper->set_auto_blocker_for_testing(nullptr);
}

// TODO(crbug.com/331493435): Test is flaky.
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DISABLED_AllowOncePersistsUntilNavigation) {
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);

  // Set content setting to CONTENT_SETTING_ASK.
  auto* original_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  SetContentSetting(original_web_contents, CONTENT_SETTING_ASK);

  SwitchToNewTabAndWaitForAutoPip();

  // Get AutoPipSettingView "allow once" button and click it.
  ASSERT_TRUE(original_web_contents->HasPictureInPictureVideo());
  auto* const video_overlay_view = GetOverlayViewFromVideoPipWindow();
  auto* allow_once_button = views::Button::AsButton(
      video_overlay_view->get_view_for_testing()
          ->GetWidget()
          ->GetContentsView()
          ->GetViewByID(
              static_cast<int>(AutoPipSettingView::UiResult::kAllowOnce)));
  PerformMouseClickOnButton(allow_once_button);

  // Verify that the AutoPipSettingOverlay view has been removed.
  EXPECT_EQ(nullptr, GetOverlayViewFromVideoPipWindow());

  // Switch back to the opener to close pip, then switch to a new tab to verify
  // that the permission prompt doesn't reappear.
  SwitchBackToOpenerAndWaitForPipToClose();
  SwitchToNewTabAndWaitForAutoPip();
  EXPECT_EQ(nullptr, GetOverlayViewFromVideoPipWindow());

  // Switch back, navigate, and verify that the prompt reappears.
  SwitchBackToOpenerAndWaitForPipToClose();
  LoadAutoVideoPipPage(browser());
  ASSERT_EQ(web_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());
  ResetAudioFocusObserver();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SwitchToNewTabAndWaitForAutoPip();
  EXPECT_NE(nullptr, GetOverlayViewFromVideoPipWindow());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       ForwardsWindowCloseToSettingHelper) {
  LoadCameraMicrophonePage(browser());
  auto* opener_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(browser()->GetTabStripModel()->GetActiveWebContents());

  // Set content setting to CONTENT_SETTING_ASK.
  SetContentSetting(opener_web_contents, CONTENT_SETTING_ASK);

  // Replace the blocker so that we can check if `RecordDismissAndEmbargo` is
  // called.  It'd be nice if we could check that the right call is made to the
  // setting helper instead, but this is simpler.  Anyway, also configure this
  // to have no embargo.
  MockAutoBlocker auto_blocker;
  EXPECT_CALL(auto_blocker,
              IsEmbargoed(_, ContentSettingsType::AUTO_PICTURE_IN_PICTURE))
      .Times(AtLeast(1))
      .WillRepeatedly(Return(false));
  EXPECT_CALL(auto_blocker, RecordDismissAndEmbargo(_, _, _)).Times(1);

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(opener_web_contents);
  tab_helper->set_auto_blocker_for_testing(&auto_blocker);

  // Open document pip.
  SwitchToNewTabAndWaitForAutoPip();

  auto* window_manager = PictureInPictureWindowManager::GetInstance();

  // Close the window and verify that the setting helper found out.
  {
    content::MediaStartStopObserver exit_pip_observer(
        opener_web_contents,
        content::MediaStartStopObserver::Type::kExitPictureInPicture);
    window_manager->ExitPictureInPictureViaWindowUi(
        PictureInPictureWindowManager::UiBehavior::kCloseWindowOnly);
    exit_pip_observer.Wait();
  }

  tab_helper->set_auto_blocker_for_testing(nullptr);
}

// TODO(crbug.com/372777367): Test failing on Windows
// TODO(crbug.com/409069588): Re-enable this test on Mac.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_DoesNotCloseAutomaticallyOpenedPip \
  DISABLED_DoesNotCloseAutomaticallyOpenedPip
#else
#define MAYBE_DoesNotCloseAutomaticallyOpenedPip \
  DoesNotCloseAutomaticallyOpenedPip
#endif
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperBrowserTest,
                       MAYBE_DoesNotCloseAutomaticallyOpenedPip) {
  // Load a page that registers for autopip.
  LoadCameraMicrophonePage(browser());
  auto* first_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(first_web_contents);

  // Load a second page that registers for autopip.  This should trigger autopip
  // from `first_web_contents`.
  OpenNewTab(browser());
  WaitForAutoPip(first_web_contents);
  LoadCameraMicrophonePage(browser());
  auto* second_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(second_web_contents);

  // Open a third page.  The pip window from `first_web_contents` should stay
  // open, since autopip should not overwrite another autopip instance.
  OpenNewTab(browser());
  EXPECT_EQ(PictureInPictureWindowManager::GetInstance()->GetWebContents(),
            first_web_contents);

  // Switch back to the second tab.  Nothing should change.
  SwitchToExistingTab(second_web_contents);

  // Switch back to the original tab.  Since this is the pip owner, it should
  // close and the second tab should autopip.
  SwitchToExistingTab(first_web_contents);
  WaitForAutoPip(second_web_contents);
  EXPECT_TRUE(second_web_contents->HasPictureInPictureDocument());

  // Now switch to the second tab and verify that it works that way too.  This
  // is important, since the tab strip observers for the two tabs could be
  // triggered in either order.
  SwitchToExistingTab(second_web_contents);
  WaitForAutoPip(first_web_contents);
  EXPECT_TRUE(first_web_contents->HasPictureInPictureDocument());
}

// TODO(crbug.com/382340033, crbug.com/440673769): Re-enable failing test.
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DISABLED_DevToolsMediaLogsRecordedForOpener) {
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  SwitchToNewTabAndWaitForAutoPip();
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  // Trigger the creation of a new player. This will help us test if
  // subsequently generated media logs are correctly routed.
  TriggerNewPlayerCreation(web_contents);

  {
    // Start watching the DevTools logs and clear the latest media notification.
    content::DevToolsInspectorLogWatcher log_watcher(
        web_contents, content::DevToolsInspectorLogWatcher::Domain::Media);
    log_watcher.ClearLastMediaNotification();

    // Generate media logs.
    PlayVideo(web_contents);
    WaitForAudioFocusGained();
    WaitForMediaSessionPlaying(web_contents);
    WaitForWasRecentlyAudible(web_contents);

    // Verify that media logs were recorded, since the player should be using
    // the media element execution context of the opener document.
    log_watcher.FlushAndStopWatching();
    ASSERT_FALSE(log_watcher.last_media_notification().empty());
  }

  SwitchBackToOpenerAndWaitForPipToClose();
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       DevToolsMediaLogsNotRecordedForPipWindow) {
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  SwitchToNewTabAndWaitForAutoPip();
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  {
    // Start watching the DevTools logs.
    auto* pip_web_contents =
        PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
    ASSERT_NE(nullptr, pip_web_contents);
    content::DevToolsInspectorLogWatcher pip_log_watcher(
        pip_web_contents, content::DevToolsInspectorLogWatcher::Domain::Media);

    // Trigger the creation of a new player. This will help us test if
    // subsequently generated media logs are correctly routed.
    TriggerNewPlayerCreation(web_contents);

    // Generate media logs.
    PlayVideo(web_contents);
    WaitForMediaSessionPlaying(web_contents);

    // Verify that media logs were not recorded, since the player should be
    // using the media element execution context of the opener document.
    pip_log_watcher.FlushAndStopWatching();
    ASSERT_TRUE(pip_log_watcher.last_media_notification().empty());
  }

  SwitchBackToOpenerAndWaitForPipToClose();
}

class AutoPictureInPictureWithVideoPlaybackDocumentPipBackendBrowserTest
    : public DocumentPipBackendBrowserTest<
          AutoPictureInPictureWithVideoPlaybackBrowserTest> {};

INSTANTIATE_TEST_SUITE_P(
    All,
    AutoPictureInPictureWithVideoPlaybackDocumentPipBackendBrowserTest,
    testing::Bool(),
    &DocumentPipBackendTestName);

IN_PROC_BROWSER_TEST_P(
    AutoPictureInPictureWithVideoPlaybackDocumentPipBackendBrowserTest,
    PromptResultRecorded_VideoPlaybackAllowOnce) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser(), "a.com");
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  base::HistogramTester histograms;
  {
    content::MediaStartStopObserver enter_pip_observer(
        web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    content::TestNavigationObserver document_pip_load_observer(
        GURL("about:blank"));
    document_pip_load_observer.StartWatchingNewWebContents();
    OpenNewTab(browser());
    // Wait for the newly opened document picture-in-picture window to open and
    // be loaded.
    document_pip_load_observer.Wait();
    enter_pip_observer.Wait();
  }
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());
  auto* pip_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_TRUE(pip_contents);
  ExpectPipBackend(pip_contents);

  auto* const overlay_view = GetOverlayViewFromDocumentPipWindow();
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(WaitForAutoPipSettingView(overlay_view));
  overlay_view->get_view_for_testing()->simulate_button_press_for_testing(
      AutoPipSettingView::UiResult::kAllowOnce);

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kMediaPlaybackHistogram);

  // Verify metrics.
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(static_cast<int>(PromptResult::kAllowOnce)));
  CheckPromptResultUkmRecorded(web_contents->GetLastCommittedURL(),
                               UkmEntry::kMediaPlaybackName,
                               PromptResult::kAllowOnce);
}

IN_PROC_BROWSER_TEST_P(
    AutoPictureInPictureWithVideoPlaybackDocumentPipBackendBrowserTest,
    OpenURLFromTabWithDialogAndNavigateExistingApp) {
  LoadAutoDocumentPipPage(browser(), "a.com");
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL app_url = web_contents->GetLastCommittedURL();

  auto web_app_info = web_app::WebAppInstallInfo::CreateForTesting(
      app_url, blink::mojom::DisplayMode::kStandalone,
      web_app::mojom::UserDisplayMode::kBrowser,
      blink::mojom::ManifestLaunchHandler_ClientMode::kNavigateExisting);
  web_app::test::InstallWebApp(browser()->GetProfile(),
                               std::move(web_app_info));

  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  SwitchToNewTabAndWaitForAutoPip();
  ASSERT_TRUE(web_contents->HasPictureInPictureDocument());
  auto* pip_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_TRUE(pip_contents);
  ASSERT_TRUE(content::WaitForLoadStop(pip_contents));
  ExpectPipBackend(pip_contents);

  if (auto* const overlay_view = GetOverlayViewFromDocumentPipWindow()) {
    ASSERT_TRUE(WaitForAutoPipSettingView(overlay_view));
    overlay_view->get_view_for_testing()->simulate_button_press_for_testing(
        AutoPipSettingView::UiResult::kAllowOnce);
  }

  pip_contents->Focus();
  auto* dialog_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(pip_contents);
  ASSERT_TRUE(dialog_manager);
  base::RunLoop dialog_shown;
  dialog_manager->SetDialogShownCallbackForTesting(dialog_shown.QuitClosure());
  content::ExecuteScriptAsync(pip_contents, "alert('test dialog');");
  dialog_shown.Run();
  ASSERT_TRUE(dialog_manager->IsShowingDialogForTesting());

  content::OpenURLParams params(
      app_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.initiator_origin = url::Origin::Create(app_url);

  content::MediaStartStopObserver exit_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);

  content::WebContents* result = pip_contents->GetDelegate()->OpenURLFromTab(
      pip_contents, params, base::NullCallback());
  EXPECT_NE(nullptr, result);
  if (!standalone_enabled()) {
    EXPECT_EQ(web_contents, result);
    exit_pip_observer.Wait();
    EXPECT_FALSE(web_contents->HasPictureInPictureDocument());
  }
  // When `standalone_enabled()` is true, `DocumentPipHost::OpenURLFromTab()`
  // forwards via `opener` (`web_contents`) rather than `pip_contents`, so
  // `Navigate()` opens a new `WebContents` instead of reusing `web_contents`.
}

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureWithVideoPlaybackBrowserTest,
    PromptResultRecorded_VideoAndMediaPlaybackgNotShownBlocked) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  // Starts using camera/microphone.
  GetUserMediaAndAccept(web_contents);

  SetContentSetting(web_contents, CONTENT_SETTING_BLOCK);

  base::HistogramTester histograms;
  OpenNewTab(browser());
  EXPECT_FALSE(web_contents->HasPictureInPictureDocument());

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kVideoConferencingHistogram);

  // Verify that the "not shown blocked" prompt result is recorded once for the
  // "video conferencing" metric.
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(6));  // Not shown blocked
}

IN_PROC_BROWSER_TEST_P(
    AutoPictureInPictureWithVideoPlaybackDocumentPipBackendBrowserTest,
    PromptResultRecorded_VideoConferencingTakesPrecedence) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser(), "a.com");
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  // Starts using camera/microphone.
  GetUserMediaAndAccept(web_contents);

  base::HistogramTester histograms;
  {
    content::MediaStartStopObserver enter_pip_observer(
        web_contents,
        content::MediaStartStopObserver::Type::kEnterPictureInPicture);
    OpenNewTab(browser());
    enter_pip_observer.Wait();
  }
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());
  auto* pip_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_TRUE(pip_contents);
  ExpectPipBackend(pip_contents);

  auto* const overlay_view = GetOverlayViewFromDocumentPipWindow();
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(WaitForAutoPipSettingView(overlay_view));
  overlay_view->get_view_for_testing()->simulate_button_press_for_testing(
      AutoPipSettingView::UiResult::kAllowOnce);

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kVideoConferencingHistogram);

  // Verify that the "allow once" prompt result is recorded for the "video
  // conferencing" metric, even though the site meets both enter auto picture in
  // picture reasons: "video conferencing" and "media playback". This is because
  // the video conferencing check is always performed first.
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(static_cast<int>(PromptResult::kAllowOnce)));

  // Verify UKMs.
  CheckPromptResultUkmRecorded(web_contents->GetLastCommittedURL(),
                               UkmEntry::kVideoConferencingName,
                               PromptResult::kAllowOnce);
  CheckPromptResultUkmMetricNotRecorded(web_contents->GetLastCommittedURL(),
                                        UkmEntry::kMediaPlaybackName);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       MediaPlaybackTotalTimeRecorded) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  // Trigger metric recording.
  base::HistogramTester histograms;
  SwitchToNewTabAndWaitForAutoPip();
  test_clock().Advance(base::Milliseconds(5000));
  SwitchBackToOpenerAndWaitForPipToClose();

  // Verify expectations.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples = histograms.GetHistogramSamplesSinceCreation(
      kMediaPlaybackTotalTimeHistogram);
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(5000));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       MediaPlaybackTotalPlaybackTimeRecorded) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  // Trigger metric recording.
  base::HistogramTester histograms;
  SwitchToNewTabAndWaitForAutoPip();
  // Playing for 5000 ms
  test_clock().Advance(base::Milliseconds(5000));
  PauseVideo(web_contents);
  WaitForMediaSessionPaused(web_contents);
  // Paused for 2000 ms.
  test_clock().Advance(base::Milliseconds(2000));
  PlayVideo(web_contents);
  WaitForMediaSessionPlaying(web_contents);
  // Playing for 3000 ms
  test_clock().Advance(base::Milliseconds(3000));
  SwitchBackToOpenerAndWaitForPipToClose();

  // Verify expectations.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histograms.ExpectTotalCount(kMediaPlaybackTotalPlaybackTimeHistogram, 1);
  histograms.ExpectBucketCount(kMediaPlaybackTotalPlaybackTimeHistogram, 8000,
                               1);
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       MediaPlayback_PlaybackToTotalTimeRatioRecorded) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  base::HistogramTester histograms;

  // Trigger Auto-PiP.
  SwitchToNewTabAndWaitForAutoPip();

  // Advance clock by 10 seconds while playing.
  test_clock().Advance(base::Milliseconds(10000));

  // Pause video.
  PauseVideo(web_contents);
  WaitForMediaSessionPaused(web_contents);

  // Advance clock by another 10 seconds while paused.
  test_clock().Advance(base::Milliseconds(10000));

  // Close Auto-PiP.
  SwitchBackToOpenerAndWaitForPipToClose();

  // Verify metrics.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();

  // Total Playback Time should be 10s.
  auto playback_samples = histograms.GetHistogramSamplesSinceCreation(
      kMediaPlaybackTotalPlaybackTimeHistogram);
  EXPECT_EQ(1, playback_samples->TotalCount());
  EXPECT_EQ(1, playback_samples->GetCount(10000));

  // Total Time should be 20s.
  auto total_time_samples = histograms.GetHistogramSamplesSinceCreation(
      kMediaPlaybackTotalTimeHistogram);
  EXPECT_EQ(1, total_time_samples->TotalCount());
  EXPECT_EQ(1, total_time_samples->GetCount(20000));

  // Ratio should be 50%.
  auto ratio_samples = histograms.GetHistogramSamplesSinceCreation(
      kMediaPlaybackPlaybackToTotalTimeRatioHistogram);
  EXPECT_EQ(1, ratio_samples->TotalCount());
  EXPECT_EQ(1, ratio_samples->GetCount(50));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       ManuallyOpenedPip_MediaPlaybackTotalTimeNotRecorded) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  // Set clock for testing.
  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  tab_helper->set_clock_for_testing(&test_clock());

  base::HistogramTester histograms;

  // Open a picture-in-picture window manually.
  content::MediaStartStopObserver enter_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  OpenPipManually(web_contents);
  enter_pip_observer.Wait();

  // Trigger metric recording.
  test_clock().Advance(base::Milliseconds(5000));
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  web_contents->ClosePage();
  observer.Wait();

  // Verify expectations.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples = histograms.GetHistogramSamplesSinceCreation(
      kMediaPlaybackTotalTimeHistogram);
  EXPECT_EQ(0, samples->TotalCount());
}

// TODO(crbug.com/394322967): Flaky. Re-enable when fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_MediaPlayback_TotalPipTimeForSessionRecorded \
  DISABLED_MediaPlayback_TotalPipTimeForSessionRecorded
#else
#define MAYBE_MediaPlayback_TotalPipTimeForSessionRecorded \
  MediaPlayback_TotalPipTimeForSessionRecorded
#endif
IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       MAYBE_MediaPlayback_TotalPipTimeForSessionRecorded) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  // Simulate the accumulatation of media playback pip time.
  base::HistogramTester histograms;
  SwitchToNewTabAndWaitForAutoPip();
  test_clock().Advance(base::Milliseconds(5000));
  SwitchBackToOpenerAndWaitForPipToClose();

  SwitchToNewTabAndWaitForAutoPip();
  test_clock().Advance(base::Milliseconds(5000));
  SwitchBackToOpenerAndWaitForPipToClose();

  // Trigger metric recording.
  CloseBrowserSynchronously(browser());

  // Verify expectations.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples = histograms.GetHistogramSamplesSinceCreation(
      kMediaPlaybackTotalTimeForSessionHistogram);
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(10000));
}

// TODO(crbug.com/394322967): Flaky. Re-enable when fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_VideoConferencingAndMediaPlayback_TotalPipTimeForSessionRecorded \
  DISABLED_VideoConferencingAndMediaPlayback_TotalPipTimeForSessionRecorded
#else
#define MAYBE_VideoConferencingAndMediaPlayback_TotalPipTimeForSessionRecorded \
  VideoConferencingAndMediaPlayback_TotalPipTimeForSessionRecorded
#endif
IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureWithVideoPlaybackBrowserTest,
    MAYBE_VideoConferencingAndMediaPlayback_TotalPipTimeForSessionRecorded) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  // Simulate the accumulatation of media playback pip time.
  base::HistogramTester histograms;
  SwitchToNewTabAndWaitForAutoPip();
  test_clock().Advance(base::Milliseconds(5000));
  SwitchBackToOpenerAndWaitForPipToClose();

  // Starts using camera/microphone.
  GetUserMediaAndAccept(web_contents);

  // Simulate the accumulatation of video conferencing pip time.
  SwitchToNewTabAndWaitForAutoPip();
  test_clock().Advance(base::Milliseconds(5000));
  SwitchBackToOpenerAndWaitForPipToClose();

  // Trigger metrics recording.
  CloseBrowserSynchronously(browser());

  // Verify video conferencing expectations.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto video_conferencing_samples = histograms.GetHistogramSamplesSinceCreation(
      kVideoConferencingTotalTimeForSessionHistogram);
  EXPECT_EQ(1, video_conferencing_samples->TotalCount());
  EXPECT_EQ(1, video_conferencing_samples->GetCount(5000));

  // Verify media playback expectations.
  auto media_playback_samples = histograms.GetHistogramSamplesSinceCreation(
      kMediaPlaybackTotalTimeForSessionHistogram);
  EXPECT_EQ(1, media_playback_samples->TotalCount());
  EXPECT_EQ(1, media_playback_samples->GetCount(5000));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       AutoPipReasonSetForVideoPip_MediaPlayback) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  EXPECT_EQ(media::PictureInPictureEventsInfo::AutoPipReason::kUnknown,
            GetAutoPipReason(*web_contents));
  SwitchToNewTabAndWaitForAutoPip();
  EXPECT_TRUE(web_contents->HasPictureInPictureVideo());

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  ASSERT_NE(nullptr, tab_helper);

  media::PictureInPictureEventsInfo::AutoPipReason expected_reason =
      media::PictureInPictureEventsInfo::AutoPipReason::kMediaPlayback;
  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));

  SwitchBackToOpenerAndWaitForPipToClose();
  expected_reason = media::PictureInPictureEventsInfo::AutoPipReason::kUnknown;
  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       AutoPipReasonSetForDocumentPip_MediaPlayback) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  EXPECT_EQ(media::PictureInPictureEventsInfo::AutoPipReason::kUnknown,
            GetAutoPipReason(*web_contents));
  SwitchToNewTabAndWaitForAutoPip();
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  ASSERT_NE(nullptr, tab_helper);

  media::PictureInPictureEventsInfo::AutoPipReason expected_reason =
      media::PictureInPictureEventsInfo::AutoPipReason::kMediaPlayback;
  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));

  SwitchBackToOpenerAndWaitForPipToClose();
  expected_reason = media::PictureInPictureEventsInfo::AutoPipReason::kUnknown;
  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       AutoPipReasonSetForDocumentPip_Unknown) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  media::PictureInPictureEventsInfo::AutoPipReason expected_reason =
      media::PictureInPictureEventsInfo::AutoPipReason::kUnknown;
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));
  // Open a picture-in-picture window manually.
  content::MediaStartStopObserver enter_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  OpenPipManually(web_contents);
  enter_pip_observer.Wait();
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  ASSERT_NE(nullptr, tab_helper);

  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));

  ui_test_utils::BrowserDestroyedObserver observer(browser());
  web_contents->ClosePage();
  observer.Wait();
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       AutoPipReasonIsResetForDocumentPip_Unknown) {
  // Load a page that registers for autopip and start video playback.
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  EXPECT_EQ(media::PictureInPictureEventsInfo::AutoPipReason::kUnknown,
            GetAutoPipReason(*web_contents));
  SwitchToNewTabAndWaitForAutoPip();
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  ASSERT_NE(nullptr, tab_helper);

  media::PictureInPictureEventsInfo::AutoPipReason expected_reason =
      media::PictureInPictureEventsInfo::AutoPipReason::kMediaPlayback;
  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));

  auto* pip_web_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);

  // Closing the picture in picture window, without returning to the opener,
  // should reset the `auto_pip_trigger_reason_` to
  // `media::PictureInPictureEventsInfo::AutoPipReason::kUnknown`.
  {
    content::MediaStartStopObserver exit_pip_observer(
        web_contents,
        content::MediaStartStopObserver::Type::kExitPictureInPicture);
    pip_web_contents->ClosePage();
    exit_pip_observer.Wait();
  }

  expected_reason = media::PictureInPictureEventsInfo::AutoPipReason::kUnknown;
  EXPECT_EQ(expected_reason, tab_helper->GetAutoPipTriggerReason());
  EXPECT_EQ(expected_reason, GetAutoPipReason(*web_contents));

  CloseBrowserSynchronously(browser());
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       AutoPipInfoRecordedInDevTools) {
  LoadAutoDocumentPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);
  WaitForWasRecentlyAudible(web_contents);

  {
    // Start watching the DevTools logs and clear the latest media notification.
    content::DevToolsInspectorLogWatcher log_watcher(
        web_contents, content::DevToolsInspectorLogWatcher::Domain::Media);
    log_watcher.ClearLastAutoPictureInPictureEventInfo();

    // Generate media logs.
    AutoPipInfoDevToolsWaiter pip_devtools_info_waiter(&log_watcher);
    SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/false,
                                          /*should_document_pip=*/true);
    pip_devtools_info_waiter.WaitUntilDone();

    // Verify that the auto picture in picture information was recorded in the
    // DevTools media logs.
    log_watcher.FlushAndStopWatching();
    ASSERT_FALSE(log_watcher.last_auto_picture_in_picture_event_info().empty());
    const std::string expected_auto_pip_info =
        "{\"auto_picture_in_picture_info\":{\"blocked_due_to_content_setting\":"
        "false,\"has_audio_focus\":true,\"has_safe_url\":true,\"is_playing\":"
        "true,\"meets_media_engagement_conditions\":true,\"reason\":"
        "\"MediaPlayback\",\"was_recently_audible\":true},\"event\":"
        "\"kAutoPictureInPictureInfoChanged\"}";
    EXPECT_EQ(expected_auto_pip_info,
              log_watcher.last_auto_picture_in_picture_event_info());
  }
}

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureWithVideoPlaybackBrowserTest,
                       ReportAutoPictureInPictureInfoChangedCalledOnce) {
  // Setup mock browser client.
  MockContentBrowserClient mock_client;
  content::ContentBrowserClient* old_client =
      content::SetBrowserClientForTesting(&mock_client);

  // Load a page that registers for autopip and start video playback.
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // We use `GetAutoPipInfo` as a proxy for calls to
  // `ReportAutoPictureInPictureInfoChanged`. We want to make sure that we only
  // report changes to auto-pip info once on tab switch. This is specially
  // important due to the asynchronous nature of the URL safety checks.
  EXPECT_CALL(mock_client, GetAutoPipInfo(_)).Times(1);

  // Switch tabs to trigger auto-pip.
  SwitchToNewTabAndWaitForAutoPip();

  // Clean up.
  SwitchBackToOpenerAndWaitForPipToClose();
  content::SetBrowserClientForTesting(old_client);
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       OpensAndClosesVideoBrowserAutopip) {
  // Load a page that does not register for autopip and start video playback.
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       DoesNotBrowserAutopip_WhenTabIsBeingVisiblyCaptured) {
  // Load a page that does not register for autopip (e.g. YouTube) and start
  // video playback.
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Simulate the tab being actively captured via getDisplayMedia tab capture.
  base::ScopedClosureRunner capture_handle =
      web_contents->IncrementCapturerCount(gfx::Size(1280, 720),
                                           /*stay_hidden=*/false,
                                           /*stay_awake=*/true,
                                           /*is_activity=*/true);
  ASSERT_TRUE(web_contents->IsBeingVisiblyCaptured());

  // Switching to another tab (e.g. the Meet call tab) while this tab is being
  // visibly captured should NOT trigger Auto-PiP on the captured tab.
  SwitchToNewTabAndDontExpectAutopip();
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       DoesNotBrowserAutopip_NotRecentlyAudible) {
  // Load a page that does not register for autopip and start video playback.
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  SetExpectedHasHighEngagement(true);

  // Wait for video to be recently audible, to ensure we start from a known
  // state. Then mute audio and wait for video to not be recently audible.
  WaitForWasRecentlyAudible(web_contents, /*expected_recently_audible=*/true);
  MuteVideo(web_contents);
  WaitForWasRecentlyAudible(web_contents, /*expected_recently_audible=*/false);

  SwitchToNewTabAndDontExpectAutopip();
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       DoesNotBrowserAutopip_WhenUsingCamera) {
  // Load a page that does not register for autopip and start video playback.
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Simulate camera usage.
  ASSERT_TRUE(
      ExecJs(web_contents, "navigator.mediaSession.setCameraActive(true)"));
  WaitForMediaSessionCameraState(web_contents,
                                 media_session::mojom::CameraState::kTurnedOn);

  // Auto-pip should not take place.
  SwitchToNewTabAndDontExpectAutopip();

  // Switch back to tab.
  SwitchToExistingTab(web_contents);

  // Stop camera usage.
  ASSERT_TRUE(
      ExecJs(web_contents, "navigator.mediaSession.setCameraActive(false)"));
  WaitForMediaSessionCameraState(web_contents,
                                 media_session::mojom::CameraState::kTurnedOff);

  // Auto-pip should take place.
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       DoesNotBrowserAutopip_WhenUsingMicrophone) {
  // Load a page that does not register for autopip and start video playback.
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Simulate microphone usage.
  ASSERT_TRUE(
      ExecJs(web_contents, "navigator.mediaSession.setMicrophoneActive(true)"));
  WaitForMediaSessionMicrophoneState(
      web_contents, media_session::mojom::MicrophoneState::kUnmuted);

  // Auto-pip should not take place.
  SwitchToNewTabAndDontExpectAutopip();

  // Switch back to tab.
  SwitchToExistingTab(web_contents);

  // Stop microphone usage.
  ASSERT_TRUE(ExecJs(web_contents,
                     "navigator.mediaSession.setMicrophoneActive(false)"));
  WaitForMediaSessionMicrophoneState(
      web_contents, media_session::mojom::MicrophoneState::kMuted);

  // Auto-pip should take place.
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       DoesNotBrowserAutopip_WhenUsingCameraAndMicrophone) {
  // Load a page that does not register for autopip and start video playback.
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Simulate camera and microphone usage.
  ASSERT_TRUE(
      ExecJs(web_contents, "navigator.mediaSession.setCameraActive(true)"));
  ASSERT_TRUE(
      ExecJs(web_contents, "navigator.mediaSession.setMicrophoneActive(true)"));
  WaitForMediaSessionCameraState(web_contents,
                                 media_session::mojom::CameraState::kTurnedOn);
  WaitForMediaSessionMicrophoneState(
      web_contents, media_session::mojom::MicrophoneState::kUnmuted);

  // Auto-pip should not take place.
  SwitchToNewTabAndDontExpectAutopip();

  // Switch back to tab.
  SwitchToExistingTab(web_contents);

  // Stop camera usage and microphone.
  ASSERT_TRUE(
      ExecJs(web_contents, "navigator.mediaSession.setCameraActive(false)"));
  ASSERT_TRUE(ExecJs(web_contents,
                     "navigator.mediaSession.setMicrophoneActive(false)"));
  WaitForMediaSessionCameraState(web_contents,
                                 media_session::mojom::CameraState::kTurnedOff);
  WaitForMediaSessionMicrophoneState(
      web_contents, media_session::mojom::MicrophoneState::kMuted);

  // Auto-pip should take place.
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       PromptResultRecorded_BrowserInitiatedAllowOnce) {
  // Load a page that does not register for autopip and start video playback.
  ASSERT_TRUE(embedded_https_test_server().Start());
  GURL test_page_url = embedded_https_test_server().GetURL(
      "a.com", base::FilePath(FILE_PATH_LITERAL("/"))
                   .Append(kNotRegisteredPage)
                   .MaybeAsASCII());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_page_url));

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Set content setting to CONTENT_SETTING_ASK to show the prompt.
  SetContentSetting(web_contents, CONTENT_SETTING_ASK);

  base::HistogramTester histograms;
  SwitchToNewTabAndWaitForAutoPip();
  EXPECT_TRUE(web_contents->HasPictureInPictureVideo());

  auto* const overlay_view = GetOverlayViewFromVideoPipWindow();
  ASSERT_TRUE(overlay_view);
  overlay_view->get_view_for_testing()->simulate_button_press_for_testing(
      AutoPipSettingView::UiResult::kAllowOnce);

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  auto samples =
      histograms.GetHistogramSamplesSinceCreation(kBrowserInitiatedHistogram);

  // Verify metrics.
  EXPECT_EQ(1, samples->TotalCount());
  EXPECT_EQ(1, samples->GetCount(static_cast<int>(PromptResult::kAllowOnce)));
  CheckPromptResultUkmRecorded(web_contents->GetLastCommittedURL(),
                               UkmEntry::kBrowserInitiatedName,
                               PromptResult::kAllowOnce);
}

struct AutoPipSizeTestCase {
  int width;
  int height;
  bool should_pip;
};

// Pretty-print helper for test parameters.
std::ostream& operator<<(std::ostream& os,
                         const AutoPipSizeTestCase& test_case) {
  return os << test_case.width << "x" << test_case.height
            << (test_case.should_pip ? "_Allow" : "_Block");
}

class BrowserInitiatedAutoPictureInPictureSizeTest
    : public BrowserInitiatedAutoPictureInPictureBrowserTest,
      public ::testing::WithParamInterface<AutoPipSizeTestCase> {};

IN_PROC_BROWSER_TEST_P(BrowserInitiatedAutoPictureInPictureSizeTest,
                       VerifySizeThreshold) {
  const auto& test_case = GetParam();

  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Set object-fit to fill to avoid letterboxing, then resize and wait for
  // layout.
  EXPECT_EQ(true, EvalJs(web_contents,
                         content::JsReplace(
                             "new Promise(resolve => {"
                             "  video.style.objectFit = 'fill';"
                             "  video.style.width = $1 + 'px';"
                             "  video.style.height = $2 + 'px';"
                             "  requestAnimationFrame(() => "
                             "requestAnimationFrame(() => resolve(true)));"
                             "});",
                             test_case.width, test_case.height)));

  test_case.should_pip
      ? SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                              /*should_document_pip=*/false)
      : SwitchToNewTabAndDontExpectAutopip(
            /*expect_preconditions_unmet=*/false);
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserInitiatedAutoPictureInPictureSizeTest,
                         ::testing::Values(
                             // Too small (both dimensions)
                             AutoPipSizeTestCase{50, 50, false},
                             // Borderline small (width)
                             AutoPipSizeTestCase{99, 100, false},
                             // Borderline small (height)
                             AutoPipSizeTestCase{100, 99, false},
                             // Exactly at threshold
                             AutoPipSizeTestCase{100, 100, true},
                             // Large enough
                             AutoPipSizeTestCase{300, 300, true}),
                         ::testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       ManualPipNotBlockedIfVideoTooSmall) {
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Resize the video to be too small for Auto-PiP and wait for layout.
  EXPECT_EQ(true, EvalJs(web_contents,
                         "new Promise(resolve => {"
                         "  video.style.width = '50px';"
                         "  video.style.height = '50px';"
                         "  requestAnimationFrame(() => "
                         "requestAnimationFrame(() => resolve(true)));"
                         "});"));

  base::HistogramTester histograms;

  // Trigger manual PiP via MediaSession.
  content::MediaStartStopObserver enter_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  content::MediaSession::Get(web_contents)->EnterPictureInPicture();
  enter_pip_observer.Wait();

  // It should open despite being small because it is manual.
  EXPECT_TRUE(web_contents->HasPictureInPictureVideo());

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histograms.ExpectTotalCount("Media.PictureInPicture.SizeConstraintResult", 0);
  histograms.ExpectTotalCount("Media.PictureInPicture.BlockedVideoEncodedSize",
                              0);

  // Clean up by exiting PiP.
  content::MediaStartStopObserver exit_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);
  content::MediaSession::Get(web_contents)->ExitPictureInPicture();
  exit_pip_observer.Wait();
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       OpensIfVideoResizedBackToLarge) {
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Resize the video to be too small for Auto-PiP and wait for layout.
  EXPECT_EQ(true, EvalJs(web_contents,
                         "new Promise(resolve => {"
                         "  video.style.width = '50px';"
                         "  video.style.height = '50px';"
                         "  requestAnimationFrame(() => "
                         "requestAnimationFrame(() => resolve(true)));"
                         "});"));

  // Resize it back to be large and wait for layout.
  EXPECT_EQ(true, EvalJs(web_contents,
                         "new Promise(resolve => {"
                         "  video.style.width = '300px';"
                         "  video.style.height = '300px';"
                         "  requestAnimationFrame(() => "
                         "requestAnimationFrame(() => resolve(true)));"
                         "});"));

  // We expect Auto-PiP to open.
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
}

// TODO(crbug.com/577969196): Flaky across multiple platforms/variants.
IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       DISABLED_SizeConstraintMetricsBlocked) {
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Resize to too small (50x50) and expect blocking.
  EXPECT_EQ(true, EvalJs(web_contents,
                         "new Promise(resolve => {"
                         "  video.style.objectFit = 'fill';"
                         "  video.style.width = '50px';"
                         "  video.style.height = '50px';"
                         "  requestAnimationFrame(() => "
                         "requestAnimationFrame(() => resolve(true)));"
                         "});"));

  base::HistogramTester histograms;
  SwitchToNewTabAndDontExpectAutopip(/*expect_preconditions_unmet=*/false);
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histograms.ExpectUniqueSample("Media.PictureInPicture.SizeConstraintResult",
                                1 /* SizeConstraintNotMet */, 1);
  int32_t expected_encoded_size = (50 << 16) | 50;
  histograms.ExpectUniqueSample(
      "Media.PictureInPicture.BlockedVideoEncodedSize", expected_encoded_size,
      1);
  histograms.ExpectTotalCount("Media.PictureInPicture.AllowedVideoEncodedSize",
                              0);
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       SizeConstraintMetricsAllowed) {
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Resize to large enough (300x300) and expect success.
  EXPECT_EQ(true, EvalJs(web_contents,
                         "new Promise(resolve => {"
                         "  video.style.objectFit = 'fill';"
                         "  video.style.width = '300px';"
                         "  video.style.height = '300px';"
                         "  requestAnimationFrame(() => "
                         "requestAnimationFrame(() => resolve(true)));"
                         "});"));

  base::HistogramTester histograms;
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histograms.ExpectUniqueSample("Media.PictureInPicture.SizeConstraintResult",
                                0 /* SizeConstraintMet */, 1);
  int32_t expected_encoded_size = (300 << 16) | 300;
  histograms.ExpectUniqueSample(
      "Media.PictureInPicture.AllowedVideoEncodedSize", expected_encoded_size,
      1);
  histograms.ExpectTotalCount("Media.PictureInPicture.BlockedVideoEncodedSize",
                              0);
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       SizeConstraintAllowedWithPageZoom) {
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Setup resize listener in before we zoom. We append "true;" so the script
  // evaluates to a boolean instead of a Promise, preventing ExecJs from
  // blocking here. We will wait on the Promise later using EvalJs.
  ASSERT_TRUE(ExecJs(web_contents,
                     "window.zoomPromise = new Promise(resolve => {"
                     "  window.addEventListener('resize', () => "
                     "resolve('ResizeCompleted'), {once: true});"
                     "});"
                     "true;"));

  // Set page zoom to 200%.
  auto* zoom_controller = zoom::ZoomController::FromWebContents(web_contents);
  zoom_controller->SetZoomLevel(blink::ZoomFactorToZoomLevel(2.0));

  // Wait for the renderer to apply the zoom and complete layout.
  EXPECT_EQ("ResizeCompleted", EvalJs(web_contents, "window.zoomPromise"));

  // Video is 80x80 CSS, but at 200% zoom it is 160x160 DIPs.
  EXPECT_EQ(true, EvalJs(web_contents,
                         "new Promise(resolve => {"
                         "  video.style.objectFit = 'fill';"
                         "  video.style.width = '80px';"
                         "  video.style.height = '80px';"
                         "  requestAnimationFrame(() => "
                         "requestAnimationFrame(() => resolve(true)));"
                         "});"));

  base::HistogramTester histograms;

  // Verify that the video is allowed to enter Auto-PiP because page zoom is
  // 200% (making it 160x160 DIPs, which is >= 100x100 threshold).
  SwitchToNewTabAndBackAndExpectAutopip(/*should_video_pip=*/true,
                                        /*should_document_pip=*/false);

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histograms.ExpectUniqueSample("Media.PictureInPicture.SizeConstraintResult",
                                0 /* SizeConstraintMet */, 1);
  int32_t expected_encoded_size = (160 << 16) | 160;
  histograms.ExpectUniqueSample(
      "Media.PictureInPicture.AllowedVideoEncodedSize", expected_encoded_size,
      1);
  histograms.ExpectTotalCount("Media.PictureInPicture.BlockedVideoEncodedSize",
                              0);
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       SizeConstraintBlockedWithPageZoom) {
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Setup resize listener in before we zoom. We append "true;" so the script
  // evaluates to a boolean instead of a Promise, preventing ExecJs from
  // blocking here. We will wait on the Promise later using EvalJs.
  ASSERT_TRUE(ExecJs(web_contents,
                     "window.zoomPromise = new Promise(resolve => {"
                     "  window.addEventListener('resize', () => "
                     "resolve('ResizeCompleted'), {once: true});"
                     "});"
                     "true;"));

  // Set page zoom to 50%.
  auto* zoom_controller = zoom::ZoomController::FromWebContents(web_contents);
  zoom_controller->SetZoomLevel(blink::ZoomFactorToZoomLevel(0.5));

  // Wait for the renderer to apply the zoom and complete layout.
  EXPECT_EQ("ResizeCompleted", EvalJs(web_contents, "window.zoomPromise"));

  // Video is 120x120 CSS, but at 50% zoom it is 60x60 DIPs.
  EXPECT_EQ(true, EvalJs(web_contents,
                         "new Promise(resolve => {"
                         "  video.style.objectFit = 'fill';"
                         "  video.style.width = '120px';"
                         "  video.style.height = '120px';"
                         "  requestAnimationFrame(() => "
                         "requestAnimationFrame(() => resolve(true)));"
                         "});"));

  base::HistogramTester histograms;

  // Verify that the video is blocked from Auto-PiP because page zoom is 50%
  // (making it 60x60 DIPs, which is < 100x100 threshold).
  SwitchToNewTabAndDontExpectAutopip(/*expect_preconditions_unmet=*/false);

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histograms.ExpectUniqueSample("Media.PictureInPicture.SizeConstraintResult",
                                1 /* SizeConstraintNotMet */, 1);

  // Verify it logs the correct blocked size of 60x60 encoded in 32-bit.
  int32_t expected_encoded_size = (60 << 16) | 60;
  histograms.ExpectUniqueSample(
      "Media.PictureInPicture.BlockedVideoEncodedSize", expected_encoded_size,
      1);
  histograms.ExpectTotalCount("Media.PictureInPicture.AllowedVideoEncodedSize",
                              0);
}

IN_PROC_BROWSER_TEST_F(BrowserInitiatedAutoPictureInPictureBrowserTest,
                       DoesNotOpenIfVideoScaledDown) {
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Video is 300x300 styled (large enough), but scaled down to 10% (30x30
  // visual).
  EXPECT_EQ(true, EvalJs(web_contents,
                         "new Promise(resolve => {"
                         "  video.style.objectFit = 'fill';"
                         "  video.style.width = '300px';"
                         "  video.style.height = '300px';"
                         "  video.style.transform = 'scale(0.1)';"
                         "  requestAnimationFrame(() => "
                         "requestAnimationFrame(() => resolve(true)));"
                         "});"));

  SwitchToNewTabAndDontExpectAutopip(/*expect_preconditions_unmet=*/false);
}

class AutoPictureInPictureTabHelperWindowOcclusionDisabledBrowserTest
    : public AutoPictureInPictureTabHelperBrowserTest {
  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    auto features =
        AutoPictureInPictureTabHelperBrowserTest::GetDisabledFeatures();
    features.push_back(media::kAutoPictureInPictureOnWindowOccluded);
    return features;
  }
};

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureTabHelperWindowOcclusionDisabledBrowserTest,
    TabHelperDoesNotCreateWindowOcclusionHelperWhenFeatureDisabled) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  // The tab helper should not have a window occlusion helper since the feature
  // is disabled.
  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  EXPECT_EQ(nullptr, tab_helper->window_occlusion_helper_for_testing());
}

class AutoPictureInPictureTabHelperWindowOcclusionBrowserTest
    : public AutoPictureInPictureTabHelperBrowserTest {
 public:
  void SetUp() override {
    AutoPictureInPictureWindowOcclusionHelperBase::SetFactoryForTesting(
        base::BindRepeating(
            &MockAutoPictureInPictureWindowOcclusionHelperFactory));

    AutoPictureInPictureTabHelperBrowserTest::SetUp();
  }

  void TearDown() override {
    AutoPictureInPictureWindowOcclusionHelperBase::SetFactoryForTesting(
        AutoPictureInPictureWindowOcclusionHelperBase::FactoryCallback());

    AutoPictureInPictureTabHelperBrowserTest::TearDown();
  }

  std::vector<base::test::FeatureRef> GetEnabledFeatures() override {
    auto features =
        AutoPictureInPictureTabHelperBrowserTest::GetEnabledFeatures();
    features.push_back(media::kAutoPictureInPictureOnWindowOccluded);
    return features;
  }
};

IN_PROC_BROWSER_TEST_F(AutoPictureInPictureTabHelperWindowOcclusionBrowserTest,
                       WindowOcclusionTriggersAutoPip) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  auto* mock_occlusion_helper =
      static_cast<MockAutoPictureInPictureWindowOcclusionHelper*>(
          tab_helper->window_occlusion_helper_for_testing());
  ASSERT_NE(nullptr, mock_occlusion_helper);

  // Simulate the window becoming occluded.
  content::MediaStartStopObserver enter_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  mock_occlusion_helper->SimulateOcclusionStateChange(
      AutoPictureInPictureWindowOcclusionHelperBase::OcclusionState::kOccluded);
  enter_pip_observer.Wait();

  // The tab helper should indicate that we're now in pip.
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  // Simulate the window becoming hidden. This should not close the pip window.
  mock_occlusion_helper->SimulateOcclusionStateChange(
      AutoPictureInPictureWindowOcclusionHelperBase::OcclusionState::kHidden);
  EXPECT_TRUE(web_contents->HasPictureInPictureDocument());

  // Simulate the window becoming visible again.
  content::MediaStartStopObserver exit_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);
  mock_occlusion_helper->SimulateOcclusionStateChange(
      AutoPictureInPictureWindowOcclusionHelperBase::OcclusionState::kVisible);
  exit_pip_observer.Wait();

  // There should no longer be a picture-in-picture window.
  EXPECT_FALSE(web_contents->HasPictureInPictureDocument());

  // Simulate the window becoming hidden. This should not open a pip window.
  mock_occlusion_helper->SimulateOcclusionStateChange(
      AutoPictureInPictureWindowOcclusionHelperBase::OcclusionState::kHidden);
  EXPECT_FALSE(web_contents->HasPictureInPictureDocument());
}

class OcclusionChangeOnChildDialogShownObserver : public views::WidgetObserver {
 public:
  OcclusionChangeOnChildDialogShownObserver(
      views::Widget* pip_widget,
      content::WebContents* opener_web_contents,
      MockAutoPictureInPictureWindowOcclusionHelper* occlusion_helper)
      : opener_web_contents_(opener_web_contents),
        occlusion_helper_(occlusion_helper) {
    pip_observation_.Observe(pip_widget);
  }

  void OnWidgetChildAdded(views::Widget* widget,
                          views::Widget* child_dialog) override {
    if (pip_observation_.IsObservingSource(widget) &&
        !child_observation_.IsObserving()) {
      child_observation_.Observe(child_dialog);
    }
  }

  void OnWidgetVisibilityChanged(views::Widget* widget, bool visible) override {
    if (child_observation_.IsObservingSource(widget) && visible) {
      triggered_during_show_ = true;
      child_observation_.Reset();
      pip_observation_.Reset();
      occlusion_helper_->SimulateOcclusionStateChange(
          AutoPictureInPictureWindowOcclusionHelperBase::OcclusionState::
              kVisible);
      // Exiting auto picture-in-picture must be deferred to a subsequent task
      // so the PiP document is not synchronously torn down during Show().
      was_still_in_pip_after_notification_ =
          opener_web_contents_->HasPictureInPictureDocument();
    }
  }

  void OnWidgetDestroying(views::Widget* widget) override {
    if (pip_observation_.IsObservingSource(widget)) {
      pip_observation_.Reset();
    }
    if (child_observation_.IsObservingSource(widget)) {
      child_observation_.Reset();
    }
  }

  bool triggered_during_show() const { return triggered_during_show_; }
  bool was_still_in_pip_after_notification() const {
    return was_still_in_pip_after_notification_;
  }

 private:
  raw_ptr<content::WebContents> opener_web_contents_;
  raw_ptr<MockAutoPictureInPictureWindowOcclusionHelper> occlusion_helper_;
  bool triggered_during_show_ = false;
  bool was_still_in_pip_after_notification_ = false;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      pip_observation_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      child_observation_{this};
};

IN_PROC_BROWSER_TEST_F(
    AutoPictureInPictureTabHelperWindowOcclusionBrowserTest,
    WindowUnoccludedDuringChildDialogShowExitsAutoPipAsynchronously) {
  // Load a page that registers for autopip and starts using camera/microphone.
  LoadCameraMicrophonePage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);
  auto* mock_occlusion_helper =
      static_cast<MockAutoPictureInPictureWindowOcclusionHelper*>(
          tab_helper->window_occlusion_helper_for_testing());
  ASSERT_NE(nullptr, mock_occlusion_helper);

  // Simulate the window becoming occluded to enter document auto-pip.
  content::MediaStartStopObserver enter_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  mock_occlusion_helper->SimulateOcclusionStateChange(
      AutoPictureInPictureWindowOcclusionHelperBase::OcclusionState::kOccluded);
  enter_pip_observer.Wait();
  ASSERT_TRUE(web_contents->HasPictureInPictureDocument());

  content::WebContents* pip_web_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  ASSERT_TRUE(content::WaitForLoadStop(pip_web_contents));

  views::Widget* pip_widget = views::Widget::GetWidgetForNativeWindow(
      pip_web_contents->GetTopLevelNativeWindow());
  ASSERT_NE(nullptr, pip_widget);
  pip_web_contents->Focus();

  // When the child dialog's Show() makes the dialog widget visible, simulate
  // the opener window becoming visible synchronously on the same stack.
  OcclusionChangeOnChildDialogShownObserver dialog_observer(
      pip_widget, web_contents, mock_occlusion_helper);

  content::MediaStartStopObserver exit_pip_observer(
      web_contents,
      content::MediaStartStopObserver::Type::kExitPictureInPicture);
  content::ExecuteScriptAsync(pip_web_contents, "alert('test dialog');");
  exit_pip_observer.Wait();

  EXPECT_TRUE(dialog_observer.triggered_during_show());
  EXPECT_TRUE(dialog_observer.was_still_in_pip_after_notification());
  EXPECT_FALSE(web_contents->HasPictureInPictureDocument());
  EXPECT_FALSE(tab_helper->IsInAutoPictureInPicture());
}

class AutoPictureInPictureTabHelperBrowserAutoPipDryRunTest
    : public AutoPictureInPictureWithVideoPlaybackBrowserTest,
      public ::testing::WithParamInterface<std::tuple<bool, bool, bool>> {
 public:
  AutoPictureInPictureTabHelperBrowserAutoPipDryRunTest() = default;
  ~AutoPictureInPictureTabHelperBrowserAutoPipDryRunTest() override = default;

  bool IsBrowserInitiatedAutoPipEnabled() const {
    return std::get<0>(GetParam());
  }
  bool IsBrowserInitiatedAutoPipDryRunEnabled() const {
    return std::get<1>(GetParam());
  }
  bool IsAutopipRegistered() const { return std::get<2>(GetParam()); }

 private:
  std::vector<base::test::FeatureRef> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRef> features = {
        blink::features::kDocumentPictureInPictureAPI,
        blink::features::kAutoPictureInPictureVideoHeuristics};

    if (IsBrowserInitiatedAutoPipEnabled()) {
      features.push_back(
          blink::features::kBrowserInitiatedAutomaticPictureInPicture);
    }
    if (IsBrowserInitiatedAutoPipDryRunEnabled()) {
      features.push_back(
          media::kBrowserInitiatedAutomaticPictureInPictureDryRun);
    }
    return features;
  }

  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    std::vector<base::test::FeatureRef> features;

    if (!IsBrowserInitiatedAutoPipEnabled()) {
      features.push_back(
          blink::features::kBrowserInitiatedAutomaticPictureInPicture);
    }
    if (!IsBrowserInitiatedAutoPipDryRunEnabled()) {
      features.push_back(
          media::kBrowserInitiatedAutomaticPictureInPictureDryRun);
    }
    return features;
  }
};

IN_PROC_BROWSER_TEST_P(AutoPictureInPictureTabHelperBrowserAutoPipDryRunTest,
                       HasAutoPictureInPictureBeenRegistered) {
  // Load a page that does not register for autopip.
  LoadNotRegisteredPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  AutoPictureInPictureTabHelper* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents);

  // Conditionally register for autopip if necessary before starting video
  // playback.
  if (IsAutopipRegistered()) {
    RegisterForAutopip(web_contents);
    WaitForMediaSessionActionRegistered(web_contents);
  }

  // Start video playback and wait for all preconditions to be met.
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // `HasAutoPictureInPictureBeenRegistered` returns false if only the dry run
  // flag enables browser initiated autopip, preventing unintended registration
  // values in dry run.
  bool expected_has_auto_pip_been_registered =
      IsAutopipRegistered() || IsBrowserInitiatedAutoPipEnabled();
  EXPECT_EQ(expected_has_auto_pip_been_registered,
            tab_helper->HasAutoPictureInPictureBeenRegistered());
}

INSTANTIATE_TEST_SUITE_P(All,
                         AutoPictureInPictureTabHelperBrowserAutoPipDryRunTest,
                         ::testing::Combine(::testing::Bool(),
                                            ::testing::Bool(),
                                            ::testing::Bool()));

IN_PROC_BROWSER_TEST_P(AutoPictureInPictureTabHelperHatsDocumentPipBrowserTest,
                       TriggersSurveyOnTabActivation) {
  auto* hats_service = GetMockHatsService();
  ON_CALL(*hats_service, CanShowAnySurvey(false))
      .WillByDefault(testing::Return(true));

  // Load a page that supports Auto-PiP (Document PiP).
  LoadCameraMicrophonePage(browser(), "a.com");
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  GetUserMediaAndAccept(web_contents);

  // Trigger Auto-PiP by switching to a new tab.
  SwitchToNewTabAndWaitForAutoPip();
  ASSERT_TRUE(web_contents->HasPictureInPictureDocument());
  auto* pip_contents =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_TRUE(pip_contents);
  EXPECT_EQ(GetParam().standalone,
            DocumentPipHost::FromChildWebContents(pip_contents) != nullptr);

  // Interact with the Auto-PiP window.
  switch (GetParam().prompt_result) {
    case AutoPipSettingHelper::PromptResult::kAllowOnce:
    case AutoPipSettingHelper::PromptResult::kBlock: {
      auto* overlay_view = GetOverlayViewFromDocumentPipWindow();
      ASSERT_TRUE(overlay_view);
      ASSERT_TRUE(WaitForAutoPipSettingView(overlay_view));
      overlay_view->get_view_for_testing()->simulate_button_press_for_testing(
          GetParam().prompt_result == AutoPipSettingHelper::PromptResult::kBlock
              ? AutoPipSettingView::UiResult::kBlock
              : AutoPipSettingView::UiResult::kAllowOnce);
      break;
    }
    case AutoPipSettingHelper::PromptResult::kIgnored:
      // Simulate manual closure without making a choice.
      PictureInPictureWindowManager::GetInstance()
          ->ExitPictureInPictureViaWindowUi(
              PictureInPictureWindowManager::UiBehavior::kCloseWindowOnly);
      break;
    default:
      NOTREACHED();
  }

  // Switch back to the original tab and verify survey launch.
  base::test::TestFuture<void> survey_launched;
  EXPECT_CALL(*hats_service,
              LaunchSurveyForWebContents(GetParam().trigger, web_contents, _, _,
                                         _, _, _, _))
      .WillOnce(
          testing::DoAll([&]() { survey_launched.SetValue(); },
                         testing::Return(HatsService::LaunchError::kNone)));

  SwitchToExistingTab(web_contents);
  EXPECT_TRUE(survey_launched.Wait());
}

IN_PROC_BROWSER_TEST_P(AutoPictureInPictureTabHelperHatsVideoPipBrowserTest,
                       TriggersSurveyOnTabActivation) {
  auto* hats_service = GetMockHatsService();
  ON_CALL(*hats_service, CanShowAnySurvey(false))
      .WillByDefault(testing::Return(true));

  // Load a page that supports Auto-PiP (Video PiP).
  LoadAutoVideoPipPage(browser());
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  PlayVideo(web_contents);
  WaitForAudioFocusGained();
  WaitForMediaSessionPlaying(web_contents);
  WaitForWasRecentlyAudible(web_contents);
  SetExpectedHasHighEngagement(true);

  // Trigger Auto-PiP by switching to a new tab.
  SwitchToNewTabAndWaitForAutoPip();
  ASSERT_TRUE(web_contents->HasPictureInPictureVideo());

  // Interact with the Auto-PiP window.
  switch (GetParam().prompt_result) {
    case AutoPipSettingHelper::PromptResult::kAllowOnce:
    case AutoPipSettingHelper::PromptResult::kBlock: {
      auto* overlay_view = GetOverlayViewFromVideoPipWindow();
      ASSERT_TRUE(overlay_view);
      overlay_view->get_view_for_testing()->simulate_button_press_for_testing(
          GetParam().prompt_result == AutoPipSettingHelper::PromptResult::kBlock
              ? AutoPipSettingView::UiResult::kBlock
              : AutoPipSettingView::UiResult::kAllowOnce);
      break;
    }
    case AutoPipSettingHelper::PromptResult::kIgnored:
      // Simulate manual closure without making a choice.
      PictureInPictureWindowManager::GetInstance()
          ->ExitPictureInPictureViaWindowUi(
              PictureInPictureWindowManager::UiBehavior::kCloseWindowOnly);
      break;
    default:
      NOTREACHED();
  }

  // Switch back to the original tab and verify survey launch.
  base::test::TestFuture<void> survey_launched;
  EXPECT_CALL(*hats_service,
              LaunchSurveyForWebContents(GetParam().trigger, web_contents, _, _,
                                         _, _, _, _))
      .WillOnce(
          testing::DoAll([&]() { survey_launched.SetValue(); },
                         testing::Return(HatsService::LaunchError::kNone)));

  SwitchToExistingTab(web_contents);
  EXPECT_TRUE(survey_launched.Wait());
}

namespace {

// Returns every Document PiP survey case for both PiP backends.
std::vector<HatsTestParams> GetDocumentPipHatsTestParams() {
  const HatsTestParams kCases[] = {
      {.result = "AllowOnce",
       .trigger = kHatsSurveyTriggerAutoPipAllowed,
       .prompt_result = AutoPipSettingHelper::PromptResult::kAllowOnce},
      {.result = "Block",
       .trigger = kHatsSurveyTriggerAutoPipBlocked,
       .prompt_result = AutoPipSettingHelper::PromptResult::kBlock},
      {.result = "Ignored",
       .trigger = kHatsSurveyTriggerAutoPipPermissionPromptIgnored,
       .prompt_result = AutoPipSettingHelper::PromptResult::kIgnored},
  };
  std::vector<HatsTestParams> params;
  for (bool standalone : {false, true}) {
    for (HatsTestParams test_params : kCases) {
      test_params.standalone = standalone;
      params.push_back(std::move(test_params));
    }
  }
  return params;
}

}  // namespace

INSTANTIATE_TEST_SUITE_P(
    All,
    AutoPictureInPictureTabHelperHatsDocumentPipBrowserTest,
    testing::ValuesIn(GetDocumentPipHatsTestParams()),
    [](const testing::TestParamInfo<HatsTestParams>& info) {
      return base::StrCat({info.param.result, info.param.standalone
                                                  ? "_Standalone"
                                                  : "_BrowserBacked"});
    });

INSTANTIATE_TEST_SUITE_P(
    All,
    AutoPictureInPictureTabHelperHatsVideoPipBrowserTest,
    testing::Values(
        HatsTestParams{
            .result = "AllowOnce",
            .trigger = kHatsSurveyTriggerAutoPipAllowed,
            .prompt_result = AutoPipSettingHelper::PromptResult::kAllowOnce},
        HatsTestParams{
            .result = "Block",
            .trigger = kHatsSurveyTriggerAutoPipBlocked,
            .prompt_result = AutoPipSettingHelper::PromptResult::kBlock},
        HatsTestParams{
            .result = "Ignored",
            .trigger = kHatsSurveyTriggerAutoPipPermissionPromptIgnored,
            .prompt_result = AutoPipSettingHelper::PromptResult::kIgnored}));
