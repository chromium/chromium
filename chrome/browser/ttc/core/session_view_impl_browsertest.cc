// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/session_view_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/hotl/hotl_confirmation_args.h"
#include "chrome/browser/ttc/core/hotl/hotl_manager.h"
#include "chrome/browser/ttc/core/hotl/hotl_sound_player.h"
#include "chrome/browser/ttc/core/hotl/hotl_validator.h"
#include "chrome/browser/ttc/core/output_volume_monitor.h"
#include "chrome/browser/ttc/core/overlay_controller.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/browser/ttc/core/ttc_interactive_browser_test_base.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toasts/toast_view.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/views/ttc/ttc_confirmation_view.h"
#include "chrome/browser/ui/views/ttc/ttc_overflow_menu_model.h"
#include "chrome/browser/ui/views/ttc/ttc_voice_plate.h"
#include "chrome/browser/ui/views/voice/waveform_mode.h"
#include "chrome/browser/ui/views/voice/waveform_view.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "components/ttc/app/public/error_codes.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/fullscreen.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/view.h"
#include "ui/views/views_switches.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/system/privacy/privacy_indicators_controller.h"
#include "ui/message_center/message_center.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace ttc {

namespace {

class SessionViewImplBrowserTest : public TtcInteractiveBrowserTestBase {
 public:
  SessionViewImplBrowserTest() = default;
  ~SessionViewImplBrowserTest() override = default;

 protected:
  StepBuilder StartSession() {
    return Do([this]() { ttc_service().StartSession(); });
  }

  StepBuilder SetSessionLifecycle(SessionLifecycle lifecycle) {
    return Do([this, lifecycle]() {
      session_controller().SetSessionLifecycle(lifecycle);
    });
  }

  StepBuilder SetMicMuted(bool muted) {
    return Do([this, muted]() { ttc_service().SetMicMuted(muted); });
  }

  void SetTabFullscreen(bool fullscreen) {
    content::WebContents* const tab =
        browser()->tab_strip_model()->GetActiveWebContents();
    using ui_test_utils::FullscreenWaiter;
    const FullscreenWaiter::Expectation expectation =
        fullscreen ? FullscreenWaiter::Expectation{.tab_fullscreen = true}
                   : FullscreenWaiter::kNoFullscreen;
    FullscreenWaiter waiter(browser(), expectation);
    if (fullscreen) {
      tab->GetDelegate()->EnterFullscreenModeForTab(tab->GetPrimaryMainFrame(),
                                                    {});
    } else {
      tab->ExitFullscreen(/*will_cause_resize=*/true);
    }
    waiter.Wait();
  }

  views::View* GetBrowserView(ui::ElementIdentifier id) {
    return views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
        id, BrowserElements::From(browser())->GetContext());
  }

  // Tells the session's observers that the get_pointer tool reported
  // `points`, as the tool does.
  void ReportPointerLocations(base::span<const gfx::Point> points) {
    static_cast<SessionControllerImpl&>(session_controller())
        .NotifyPointerLocationsReported(points);
  }

  // The marks of the points reported, less those that had faded out when
  // points were last reported.
  const std::vector<std::unique_ptr<views::Widget>>& GetPointerMarks() {
    auto& controller =
        static_cast<SessionControllerImpl&>(session_controller());
    return static_cast<SessionViewImpl&>(controller.session_view())
        .overlay_controller_for_testing()
        .pointer_marks_for_testing();
  }

  // The plate's window bounds, including its shadow.
  gfx::Rect GetPlateBounds() {
    return GetBrowserView(TtcVoicePlate::kViewElementId)
        ->GetWidget()
        ->GetWindowBoundsInScreen();
  }

  // Whether the plate's top edge is inside the browser window, which in
  // fullscreen is the screen. Only the bubble shadow (`kShadowBlur`) may
  // extend past it, as with toasts in fullscreen. Uses the browser view's
  // widget: on Mac immersive the top container lives in a separate overlay
  // widget.
  bool IsPlateTopInWindow() {
    const gfx::Rect window = GetBrowserView(kBrowserViewElementId)
                                 ->GetWidget()
                                 ->GetWindowBoundsInScreen();
    const int min_top = window.y() - views::BubbleBorder::kShadowBlur;
    return GetPlateBounds().y() >= min_top;
  }

  PinnedToolbarActionsModel& pinned_actions() {
    return CHECK_DEREF(PinnedToolbarActionsModel::Get(profile()));
  }

  int chime_count_ = 0;
  base::AutoReset<base::RepeatingClosure> chime_override_ =
      SetHotlAttentionChimeCallbackForTesting(
          base::BindLambdaForTesting([this]() { ++chime_count_; }));
};

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, StartSessionShowsUI) {
  // clang-format off
  RunTestSequence(
    CheckHasSession(false),
    EnsureNotPresent(TtcVoicePlate::kViewElementId),

    StartSession(),
    CheckHasSession(true),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       VoicePlateFollowsSessionLifecycle) {
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId),
    CheckViewProperty(TtcVoicePlate::kWaveformElementId,
                      &voice::WaveformView::mode,
                      voice::WaveformMode::kProcessing),

    SetSessionLifecycle(SessionLifecycle::kLive),
    CheckViewProperty(TtcVoicePlate::kWaveformElementId,
                      &voice::WaveformView::mode, voice::WaveformMode::kLive)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, EndSessionTearsDownUI) {
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId),

    PressButton(TtcVoicePlate::kMoreButtonElementId),
    SelectMenuItem(TtcOverflowMenuModel::kCloseItemElementId),

    WaitForHide(TtcVoicePlate::kViewElementId),
    CheckHasSession(false)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       EndSessionFromServiceTearsDownUI) {
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId),

    Do([this]() { ttc_service().EndSession(); }),

    WaitForHide(TtcVoicePlate::kViewElementId),
    CheckHasSession(false)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, TabSwitchLeavesUIInPlace) {
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));

  // clang-format off
  RunTestSequence(
    SelectTab(kTabStripElementId, 0),
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId),

    SelectTab(kTabStripElementId, 1),

    EnsurePresent(TtcVoicePlate::kViewElementId),
    CheckHasSession(true)
  );
  // clang-format on
}

// Opening a new window makes it the active one, so the plate should move into
// it.
IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, NewWindowMovesUI) {
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on

  BrowserWindowInterface* const second_browser = CreateBrowser(profile());

  // clang-format off
  RunTestSequence(
    InContext(
        BrowserElements::From(second_browser)->GetContext(),
        WaitForShow(TtcVoicePlate::kViewElementId)),
    InContext(
        BrowserElements::From(browser())->GetContext(),
        EnsureNotPresent(TtcVoicePlate::kViewElementId)),
    CheckHasSession(true)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, ActivatingWindowMovesUI) {
#if BUILDFLAG(IS_LINUX)
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP()
        << "Programmatic window activation is not supported in the Weston "
           "reference implementation of Wayland used by test bots.";
  }
#endif

  BrowserWindowInterface* const second_browser = CreateBrowser(profile());

  // clang-format off
  RunTestSequence(
    // Creating the second window activated it, so hand activation back before
    // starting the session.
    InContext(BrowserElements::From(browser())->GetContext(),
              ActivateSurface(kBrowserViewElementId)),

    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId),

    InContext(BrowserElements::From(second_browser)->GetContext(),
              ActivateSurface(kBrowserViewElementId)),

    InContext(
        BrowserElements::From(second_browser)->GetContext(),
        WaitForShow(TtcVoicePlate::kViewElementId)),
    InContext(
        BrowserElements::From(browser())->GetContext(),
        EnsureNotPresent(TtcVoicePlate::kViewElementId)),
    CheckHasSession(true)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, DetachedTabMovesUI) {
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(0);

  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on

  // Detaching a tab into a new window activates that window, which should
  // bring the plate along. Done outside of a sequence because waiting on the
  // new window blocks on a nested run loop.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::MoveTabsToNewWindow(browser(), {1});
  BrowserWindowInterface* const detached_browser =
      browser_created_observer.Wait();
  ASSERT_TRUE(detached_browser);

  // clang-format off
  RunTestSequence(
    InContext(
        BrowserElements::From(detached_browser)->GetContext(),
        WaitForShow(TtcVoicePlate::kViewElementId)),
    InContext(
        BrowserElements::From(browser())->GetContext(),
        EnsureNotPresent(TtcVoicePlate::kViewElementId)),
    CheckHasSession(true)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, ClosingWindowKeepsUIState) {
#if BUILDFLAG(IS_LINUX)
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP()
        << "Programmatic window activation is not supported in the Weston "
           "reference implementation of Wayland used by test bots.";
  }
#endif

  BrowserWindowInterface* const second_browser = CreateBrowser(profile());

  // clang-format off
  RunTestSequence(
    InContext(BrowserElements::From(second_browser)->GetContext(),
              ActivateSurface(kBrowserViewElementId)),

    StartSession(),
    InContext(BrowserElements::From(second_browser)->GetContext(),
              WaitForShow(TtcVoicePlate::kViewElementId)),

    Do([this]() {
      session_controller().SetSessionLifecycle(SessionLifecycle::kLive);
    }),
    InContext(BrowserElements::From(second_browser)->GetContext(),
              CheckViewProperty(TtcVoicePlate::kWaveformElementId,
                                &voice::WaveformView::mode,
                                voice::WaveformMode::kLive)),

    SetMicMuted(true),
    InContext(BrowserElements::From(second_browser)->GetContext(),
              CheckViewProperty(TtcVoicePlate::kWaveformElementId,
                                &voice::WaveformView::mode,
                                voice::WaveformMode::kIdle))
  );
  // clang-format on

  ui_test_utils::BrowserDestroyedObserver browser_destroyed_observer(
      second_browser);
  second_browser->GetTabStripModel()->CloseAllTabs();
  browser_destroyed_observer.Wait();

  // clang-format off
  RunTestSequence(
    InContext(BrowserElements::From(browser())->GetContext(),
              ActivateSurface(kBrowserViewElementId),
              WaitForShow(TtcVoicePlate::kViewElementId),
              CheckViewProperty(TtcVoicePlate::kWaveformElementId,
                                &voice::WaveformView::mode,
                                voice::WaveformMode::kIdle),
              CheckViewProperty(
                  TtcVoicePlate::kMuteButtonElementId,
                  &views::View::GetTooltipText,
                  l10n_util::GetStringUTF16(IDS_TTC_VOICE_PLATE_UNMUTE))),
    CheckHasSession(true)
  );
  // clang-format on
}

// Where the user is taken to be pointing is marked on the page.
IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       MarksReportedPointerLocations) {
  RunTestSequence(StartSession(), WaitForShow(TtcVoicePlate::kViewElementId));
  EXPECT_TRUE(GetPointerMarks().empty());

  const gfx::Point points[] = {gfx::Point(30, 18)};
  ReportPointerLocations(points);

  ASSERT_EQ(GetPointerMarks().size(), 1u);
  EXPECT_EQ(GetPointerMarks()[0]->GetWindowBoundsInScreen().CenterPoint(),
            browser()
                    ->tab_strip_model()
                    ->GetActiveWebContents()
                    ->GetContainerBounds()
                    .origin() +
                gfx::Vector2d(30, 18));
}

// The marks of a report add to those that are still showing, so that the user
// who says "compare this to that" sees both.
IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       KeepsMarksThatAreStillShowing) {
  RunTestSequence(StartSession(), WaitForShow(TtcVoicePlate::kViewElementId));
  const gfx::Point origin = browser()
                                ->tab_strip_model()
                                ->GetActiveWebContents()
                                ->GetContainerBounds()
                                .origin();

  const gfx::Point first[] = {gfx::Point(30, 18)};
  ReportPointerLocations(first);
  const gfx::Point second[] = {gfx::Point(60, 40)};
  ReportPointerLocations(second);

  ASSERT_EQ(GetPointerMarks().size(), 2u);
  EXPECT_EQ(GetPointerMarks()[0]->GetWindowBoundsInScreen().CenterPoint(),
            origin + gfx::Vector2d(30, 18));
  EXPECT_EQ(GetPointerMarks()[1]->GetWindowBoundsInScreen().CenterPoint(),
            origin + gfx::Vector2d(60, 40));

  // A mark that has faded out goes when the next points are reported.
  GetPointerMarks()[0]->Hide();
  const gfx::Point third[] = {gfx::Point(90, 60)};
  ReportPointerLocations(third);
  ASSERT_EQ(GetPointerMarks().size(), 2u);
  EXPECT_EQ(GetPointerMarks()[0]->GetWindowBoundsInScreen().CenterPoint(),
            origin + gfx::Vector2d(60, 40));
  EXPECT_EQ(GetPointerMarks()[1]->GetWindowBoundsInScreen().CenterPoint(),
            origin + gfx::Vector2d(90, 60));
}

// The points are relative to the session's voice-focused contents. A session
// without such contents gets no mark, even when the window that the views are
// in has an active tab.
IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       NoMarksWithoutVoiceFocusedContents) {
  FakeSessionViewDelegate delegate;
  delegate.set_profile(browser()->GetProfile());
  SessionViewImpl view(delegate);
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());

  const gfx::Point points[] = {gfx::Point(30, 18)};
  view.OnPointerLocationsReported(points);
  EXPECT_TRUE(view.overlay_controller_for_testing()
                  .pointer_marks_for_testing()
                  .empty());
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, ToastShowsOnError) {
  // clang-format off
  RunTestSequence(
      StartSession(),
      Do([this]() {
        session_controller().OnError(ErrorCode::kUnknown);
      }),
      WaitForShow(toasts::ToastView::kToastViewId)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, ToastShowsOnSystemMicMuted) {
  // clang-format off
  RunTestSequence(
      StartSession(),
      Do([this]() {
        session_controller().OnSystemMicMuteChanged(
            /*muted=*/false, /*at_stream_start=*/false);
      }),
      EnsureNotPresent(toasts::ToastView::kToastViewId),
      Do([this]() {
        session_controller().OnSystemMicMuteChanged(
            /*muted=*/true, /*at_stream_start=*/false);
      }),
      WaitForShow(toasts::ToastView::kToastViewId)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, ToastShowsOnRestrictedPage) {
  // clang-format off
  RunTestSequence(
      StartSession(),
      EnsureNotPresent(toasts::ToastView::kToastViewId),
      Do([this]() {
        ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                                 GURL("chrome://version/")));
      }),
      EnsureNotPresent(toasts::ToastView::kToastViewId),
      Do([this]() {
        session_controller().OnSpeakerChanged(Speaker::kUser);
      }),
      AfterShow(toasts::ToastView::kToastViewId,
                [this]() {
                  EXPECT_EQ(
                      ToastController::From(browser())->GetCurrentToastId(),
                      ToastId::kTtcPageRestricted);
                })
  );
  // clang-format on
}

// Stands in for the platform's output volume monitor, so the test can mute the
// speaker.
class SessionViewImplSpeakerVolumeBrowserTest
    : public SessionViewImplBrowserTest {
 public:
  class FakeOutputVolumeMonitor : public OutputVolumeMonitor {
   public:
    FakeOutputVolumeMonitor(SessionViewImplSpeakerVolumeBrowserTest& test,
                            StateChangedCallback callback)
        : test_(test), callback_(std::move(callback)) {
      test_->monitor_ = this;
    }
    ~FakeOutputVolumeMonitor() override { test_->monitor_ = nullptr; }

    std::optional<OutputVolumeState> GetState() const override {
      return state_;
    }

    void SetMuted(bool muted) {
      state_.muted = muted;
      callback_.Run(state_);
    }

    void SetLevel(float level) {
      state_.level = level;
      callback_.Run(state_);
    }

   private:
    const raw_ref<SessionViewImplSpeakerVolumeBrowserTest> test_;
    OutputVolumeState state_{.muted = false, .level = 0.5f};
    const StateChangedCallback callback_;
  };

  SessionViewImplSpeakerVolumeBrowserTest() = default;

 protected:
  StepBuilder SetSpeakerMuted(bool muted) {
    return Do([this, muted]() {
      ASSERT_TRUE(monitor_);
      monitor_->SetMuted(muted);
    });
  }

  StepBuilder SetSpeakerLevel(float level) {
    return Do([this, level]() {
      ASSERT_TRUE(monitor_);
      monitor_->SetLevel(level);
    });
  }

  std::unique_ptr<OutputVolumeMonitor> CreateMonitor(
      OutputVolumeMonitor::StateChangedCallback callback) {
    return std::make_unique<FakeOutputVolumeMonitor>(*this,
                                                     std::move(callback));
  }

  // The session's monitor, while there is a session.
  raw_ptr<FakeOutputVolumeMonitor> monitor_ = nullptr;
  OutputVolumeMonitor::ScopedFactoryForTesting factory_{base::BindRepeating(
      &SessionViewImplSpeakerVolumeBrowserTest::CreateMonitor,
      base::Unretained(this))};
};

IN_PROC_BROWSER_TEST_F(SessionViewImplSpeakerVolumeBrowserTest,
                       ToastShowsOnSpeakerMuted) {
  // clang-format off
  RunTestSequence(
      StartSession(),
      SetSessionLifecycle(SessionLifecycle::kLive),
      SetSpeakerMuted(false),
      EnsureNotPresent(toasts::ToastView::kToastViewId),
      SetSpeakerMuted(true),
      WaitForShow(toasts::ToastView::kToastViewId),
      CheckResult(
          [this]() {
            return ToastController::From(browser())->GetCurrentToastId();
          },
          std::optional<ToastId>(ToastId::kTtcSpeakerMuted))
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplSpeakerVolumeBrowserTest,
                       ToastShowsOnSpeakerVolumeLow) {
  // clang-format off
  RunTestSequence(
      StartSession(),
      SetSessionLifecycle(SessionLifecycle::kLive),
      EnsureNotPresent(toasts::ToastView::kToastViewId),
      SetSpeakerLevel(0.2f),
      WaitForShow(toasts::ToastView::kToastViewId),
      CheckResult(
          [this]() {
            return ToastController::From(browser())->GetCurrentToastId();
          },
          std::optional<ToastId>(ToastId::kTtcSpeakerVolumeLow))
  );
  // clang-format on
}

#if BUILDFLAG(IS_CHROMEOS)
// Runs with the video conference tray off and on: Ash hides privacy
// indicators for most apps when the tray is on, but not for TTC.
class SessionViewImplMicIndicatorBrowserTest
    : public SessionViewImplBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  SessionViewImplMicIndicatorBrowserTest() {
    feature_list_.InitWithFeatureState(
        ash::features::kFeatureManagementVideoConference, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SessionViewImplMicIndicatorBrowserTest,
                         /*video_conference_tray=*/testing::Bool());

// TTC opens the microphone itself, so it reports capture to the Ash privacy
// indicator directly, and ending the session hides the indicator.
IN_PROC_BROWSER_TEST_P(SessionViewImplMicIndicatorBrowserTest,
                       MicCaptureShowsPrivacyIndicator) {
  auto has_notification = []() {
    return message_center::MessageCenter::Get()->FindNotificationById(
               ash::GetPrivacyIndicatorsNotificationId(
                   ash::kTtcPrivacyIndicatorsAppId)) != nullptr;
  };
  // The notification stays up briefly after capture stops, so the stop is
  // checked on the controller's list of apps using the microphone.
  auto is_ttc_using_mic = []() {
    return ash::PrivacyIndicatorsController::Get()
        ->apps_using_microphone()
        .contains(ash::kTtcPrivacyIndicatorsAppId);
  };
  // clang-format off
  RunTestSequence(
      StartSession(),
      CheckResult(has_notification, false),
      Do([this]() { session_controller().OnMicCaptureChanged(true); }),
      CheckResult(has_notification, true),
      Do([this]() { session_controller().OnMicCaptureChanged(false); }),
      CheckResult(is_ttc_using_mic, false),
      Do([this]() { session_controller().OnMicCaptureChanged(true); }),
      CheckResult(is_ttc_using_mic, true),
      Do([this]() { ttc_service().EndSession(); }),
      CheckResult(is_ttc_using_mic, false)
  );
  // clang-format on
}

// Sets the video conference tray explicitly: the testing field trial config
// enables it on bots.
class SessionViewImplMutedAtStartBrowserTest
    : public SessionViewImplBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  SessionViewImplMutedAtStartBrowserTest() {
    feature_list_.InitWithFeatureState(
        ash::features::kFeatureManagementVideoConference, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SessionViewImplMutedAtStartBrowserTest,
                         /*video_conference_tray=*/testing::Bool());

// Without the video conference tray, ChromeOS notifies the user itself when a
// stream opens muted, so there is no toast. With the tray, nothing else tells
// the user, so the toast shows.
IN_PROC_BROWSER_TEST_P(SessionViewImplMutedAtStartBrowserTest,
                       ToastOnlyWithVideoConferenceTray) {
  const bool video_conference_tray = GetParam();
  // clang-format off
  RunTestSequence(
      StartSession(),
      Do([this]() {
        session_controller().OnSystemMicMuteChanged(
            /*muted=*/true, /*at_stream_start=*/true);
      }),
      video_conference_tray
          ? WaitForShow(toasts::ToastView::kToastViewId)
          : EnsureNotPresent(toasts::ToastView::kToastViewId)
  );
  // clang-format on
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Opening a popup or app window does not move the voice plate away from the
// normal browser window.
IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       NonNormalWindowDoesNotMoveUI) {
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on

  BrowserWindowInterface* const popup_browser =
      CreateBrowserForPopup(profile());
  ui_test_utils::WaitForBrowserSetLastActive(popup_browser);
  ASSERT_EQ(popup_browser->GetType(), BrowserWindowInterface::TYPE_POPUP);

  BrowserWindowInterface* const app_browser =
      CreateBrowserForApp("TestApp", profile());
  ui_test_utils::WaitForBrowserSetLastActive(app_browser);
  ASSERT_EQ(app_browser->GetType(), BrowserWindowInterface::TYPE_APP);

  // clang-format off
  RunTestSequence(
    InContext(
        BrowserElements::From(popup_browser)->GetContext(),
        EnsureNotPresent(TtcVoicePlate::kViewElementId)),
    InContext(
        BrowserElements::From(app_browser)->GetContext(),
        EnsureNotPresent(TtcVoicePlate::kViewElementId)),
    InContext(
        BrowserElements::From(browser())->GetContext(),
        EnsurePresent(TtcVoicePlate::kViewElementId)),
    CheckHasSession(true)
  );
  // clang-format on
}

// Closing the plate's window moves the plate to the next tabbed window, not
// to an open popup window.
IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       ClosingWindowMovesUIToNextTabbedWindow) {
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on

  BrowserWindowInterface* const second_browser = CreateBrowser(profile());
  // clang-format off
  RunTestSequence(
    InContext(
        BrowserElements::From(second_browser)->GetContext(),
        WaitForShow(TtcVoicePlate::kViewElementId))
  );
  // clang-format on

  BrowserWindowInterface* const popup_browser =
      CreateBrowserForPopup(profile());
  ui_test_utils::WaitForBrowserSetLastActive(popup_browser);
  CloseBrowserSynchronously(second_browser);

  // clang-format off
  RunTestSequence(
    InContext(
        BrowserElements::From(browser())->GetContext(),
        WaitForShow(TtcVoicePlate::kViewElementId)),
    InContext(
        BrowserElements::From(popup_browser)->GetContext(),
        EnsureNotPresent(TtcVoicePlate::kViewElementId)),
    CheckHasSession(true)
  );
  // clang-format on
}

// Closing the last tabbed window ends the session, even with a popup still
// open: no window is left to show the plate in or to supply page context.
IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       ClosingLastTabbedWindowEndsSession) {
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on

  BrowserWindowInterface* const popup_browser =
      CreateBrowserForPopup(profile());
  ui_test_utils::WaitForBrowserSetLastActive(popup_browser);

  TtcKeyedService& service = ttc_service();
  CloseBrowserSynchronously(browser());
  // `browser()` is gone; point the fixture at the popup.
  SetBrowser(popup_browser);

  EXPECT_TRUE(base::test::RunUntil(
      [&service]() { return !service.is_session_active(); }));
}

// Tab fullscreen hides the toolbar the plate normally overlaps.
IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       TabFullscreenKeepsPlateOnScreen) {
  SetTabFullscreen(true);

  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on

  EXPECT_TRUE(IsPlateTopInWindow());
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest,
                       PlateFollowsTabFullscreenChanges) {
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on
  const int windowed_y = GetPlateBounds().y();

  SetTabFullscreen(true);
  // The plate is already inside the window before fullscreen, so also wait
  // for it to move up.
  EXPECT_TRUE(base::test::RunUntil([this, windowed_y]() {
    return IsPlateTopInWindow() && GetPlateBounds().y() < windowed_y;
  }));

  SetTabFullscreen(false);
  EXPECT_TRUE(base::test::RunUntil(
      [this, windowed_y]() { return GetPlateBounds().y() == windowed_y; }));
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, MuteButtonMutesAndUnmutes) {
  const std::u16string mute =
      l10n_util::GetStringUTF16(IDS_TTC_VOICE_PLATE_MUTE);
  const std::u16string unmute =
      l10n_util::GetStringUTF16(IDS_TTC_VOICE_PLATE_UNMUTE);
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId),
    CheckViewProperty(TtcVoicePlate::kMuteButtonElementId,
                      &views::View::GetEnabled, false),

    SetSessionLifecycle(SessionLifecycle::kLive),
    CheckViewProperty(TtcVoicePlate::kMuteButtonElementId,
                      &views::View::GetEnabled, true),
    CheckViewProperty(TtcVoicePlate::kMuteButtonElementId,
                      &views::View::GetTooltipText, mute),

    PressButton(TtcVoicePlate::kMuteButtonElementId),
    CheckResult([this]() { return ttc_service().IsMicMuted(); }, true),
    CheckViewProperty(TtcVoicePlate::kMuteButtonElementId,
                      &views::View::GetTooltipText, unmute),
    CheckViewProperty(TtcVoicePlate::kWaveformElementId,
                      &voice::WaveformView::mode, voice::WaveformMode::kIdle),

    PressButton(TtcVoicePlate::kMuteButtonElementId),
    CheckResult([this]() { return ttc_service().IsMicMuted(); }, false),
    CheckViewProperty(TtcVoicePlate::kMuteButtonElementId,
                      &views::View::GetTooltipText, mute),
    CheckViewProperty(TtcVoicePlate::kWaveformElementId,
                      &voice::WaveformView::mode, voice::WaveformMode::kLive)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, MuteButtonFollowsMicMuted) {
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId),
    SetSessionLifecycle(SessionLifecycle::kLive),

    SetMicMuted(true),
    CheckViewProperty(TtcVoicePlate::kMuteButtonElementId,
                      &views::View::GetTooltipText,
                      l10n_util::GetStringUTF16(IDS_TTC_VOICE_PLATE_UNMUTE)),
    CheckViewProperty(TtcVoicePlate::kWaveformElementId,
                      &voice::WaveformView::mode, voice::WaveformMode::kIdle),

    SetMicMuted(false),
    CheckViewProperty(TtcVoicePlate::kMuteButtonElementId,
                      &views::View::GetTooltipText,
                      l10n_util::GetStringUTF16(IDS_TTC_VOICE_PLATE_MUTE)),
    CheckViewProperty(TtcVoicePlate::kWaveformElementId,
                      &voice::WaveformView::mode, voice::WaveformMode::kLive)
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(SessionViewImplBrowserTest, MenuPinsToolbarButton) {
  // clang-format off
  RunTestSequence(
    Do([this]() {
      pinned_actions().UpdatePinnedState(kActionTtcToolbar, false);
    }),
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId),
    PressButton(TtcVoicePlate::kMoreButtonElementId),

    SelectMenuItem(TtcOverflowMenuModel::kPinItemElementId),
    CheckResult([this]() {
      return pinned_actions().Contains(kActionTtcToolbar);
    }, true),

    SelectMenuItem(TtcOverflowMenuModel::kPinItemElementId),
    CheckResult([this]() {
      return pinned_actions().Contains(kActionTtcToolbar);
    }, false)
  );
  // clang-format on
}

class SessionViewImplConfirmationBrowserTest
    : public SessionViewImplBrowserTest {
 public:
  static constexpr gfx::Rect kTargetBounds{10, 10, 50, 20};

  void SetUpCommandLine(base::CommandLine* command_line) override {
    SessionViewImplBrowserTest::SetUpCommandLine(command_line);
    // The confirmation bubble uses input protection, which would swallow
    // immediate synthetic test clicks right after ShowInactive().
    command_line->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
  }

 protected:
  void RequestConfirmation(tabs::TabHandle tab,
                           HotlValidator::ResultCallback callback,
                           const gfx::Rect& target_bounds = kTargetBounds) {
    const HotlConfirmationArgs args{.tab = tab, .target_bounds = target_bounds};
    static_cast<SessionControllerImpl&>(session_controller())
        .hotl_manager()
        .RequestConfirmation(args, std::move(callback));
  }

  void RequestConfirmationOnActiveTab(
      base::test::TestFuture<HotlValidator::Result>& future) {
    // clang-format off
    RunTestSequence(
      Do([&]() {
        RequestConfirmation(browser()->GetActiveTabInterface()->GetHandle(),
                            future.GetCallback());
      }),
      InAnyContext(WaitForShow(TtcConfirmationView::kYesButtonElementId))
    );
    // clang-format on
  }
};

IN_PROC_BROWSER_TEST_F(SessionViewImplConfirmationBrowserTest,
                       ConfirmationYesApprovesAndNoDenies) {
  actor::ActorJournalRecorder recorder(
      actor::ActorKeyedService::Get(profile())->GetJournal());
  base::test::TestFuture<HotlValidator::Result> approved;
  base::test::TestFuture<HotlValidator::Result> denied;

  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on
  RequestConfirmationOnActiveTab(approved);
  // clang-format off
  RunTestSequence(
    InAnyContext(PressButton(TtcConfirmationView::kYesButtonElementId)),
    InAnyContext(WaitForHide(TtcConfirmationView::kYesButtonElementId))
  );
  // clang-format on
  EXPECT_EQ(approved.Get(), HotlValidator::Result::kApproved);

  RequestConfirmationOnActiveTab(denied);
  // clang-format off
  RunTestSequence(
    InAnyContext(WaitForShow(TtcConfirmationView::kNoButtonElementId)),
    InAnyContext(PressButton(TtcConfirmationView::kNoButtonElementId)),
    InAnyContext(WaitForHide(TtcConfirmationView::kNoButtonElementId))
  );
  // clang-format on
  EXPECT_EQ(denied.Get(), HotlValidator::Result::kDenied);
  EXPECT_THAT(
      recorder.GetEntries("TtcHotlPromptShown"),
      testing::ElementsAre(
          testing::Field(&actor::ActorJournalRecorder::Entry::details,
                         testing::Contains(testing::Pair("shown", "true"))),
          testing::Field(&actor::ActorJournalRecorder::Entry::details,
                         testing::Contains(testing::Pair("shown", "true")))));
  EXPECT_THAT(recorder.GetEntries("TtcHotlPromptHidden"), testing::SizeIs(2));
  EXPECT_EQ(chime_count_, 2);
  EXPECT_THAT(recorder.GetEntries("TtcHotlChimePlayed"), testing::SizeIs(2));
}

IN_PROC_BROWSER_TEST_F(SessionViewImplConfirmationBrowserTest,
                       ConfirmationMissingOrInactiveTabFailsClosed) {
  actor::ActorJournalRecorder recorder(
      actor::ActorKeyedService::Get(profile())->GetJournal());
  base::test::TestFuture<HotlValidator::Result> missing_tab;
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on

  RequestConfirmation(tabs::TabHandle(), missing_tab.GetCallback());
  EXPECT_EQ(missing_tab.Get(), HotlValidator::Result::kDenied);

  base::test::TestFuture<HotlValidator::Result> empty_bounds;
  RequestConfirmation(browser()->GetActiveTabInterface()->GetHandle(),
                      empty_bounds.GetCallback(), gfx::Rect());
  EXPECT_EQ(empty_bounds.Get(), HotlValidator::Result::kDenied);

  tabs::TabHandle background_tab =
      browser()->GetActiveTabInterface()->GetHandle();
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  ASSERT_FALSE(background_tab.Get()->IsActivated());

  base::test::TestFuture<HotlValidator::Result> inactive_tab;
  RequestConfirmation(background_tab, inactive_tab.GetCallback());
  EXPECT_EQ(inactive_tab.Get(), HotlValidator::Result::kDenied);

  tabs::TabHandle active_tab = browser()->GetActiveTabInterface()->GetHandle();
  BrowserWindowInterface* popup = CreateBrowserForPopup(profile());
  ui_test_utils::WaitForBrowserSetLastActive(popup);
  base::test::TestFuture<HotlValidator::Result> inactive_window;
  RequestConfirmation(active_tab, inactive_window.GetCallback());
  EXPECT_EQ(inactive_window.Get(), HotlValidator::Result::kDenied);
  EXPECT_THAT(
      recorder.GetEntries("TtcHotlPromptShown"),
      testing::AllOf(testing::SizeIs(4),
                     testing::Each(testing::Field(
                         &actor::ActorJournalRecorder::Entry::details,
                         testing::Contains(testing::Pair("shown", "false"))))));
  EXPECT_EQ(chime_count_, 0);
  EXPECT_THAT(recorder.GetEntries("TtcHotlChimePlayed"), testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(
    SessionViewImplConfirmationBrowserTest,
    ConfirmationCancelledOnTabSwitchNavigationAndWindowChange) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  // clang-format off
  RunTestSequence(
    StartSession(),
    WaitForShow(TtcVoicePlate::kViewElementId)
  );
  // clang-format on

  // Subframe navigation leaves the prompt open; primary main-frame navigation
  // cancels it.
  base::test::TestFuture<HotlValidator::Result> on_navigate;
  RequestConfirmationOnActiveTab(on_navigate);
  ASSERT_TRUE(content::ExecJs(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      "const f = document.createElement('iframe'); f.src = '/title2.html';"
      "document.body.appendChild(f);"));
  EXPECT_FALSE(on_navigate.IsReady());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title2.html")));
  EXPECT_EQ(on_navigate.Get(), HotlValidator::Result::kDenied);

  // Switching tabs cancels the confirmation.
  base::test::TestFuture<HotlValidator::Result> on_tab_switch;
  RequestConfirmationOnActiveTab(on_tab_switch);
  ASSERT_TRUE(AddTabAtIndex(1, embedded_test_server()->GetURL("/title1.html"),
                            ui::PAGE_TRANSITION_TYPED));
  EXPECT_EQ(on_tab_switch.Get(), HotlValidator::Result::kDenied);

  // Renderer termination cancels the confirmation.
  base::test::TestFuture<HotlValidator::Result> on_crash;
  RequestConfirmationOnActiveTab(on_crash);
  {
    content::ScopedAllowRendererCrashes allow_crashes;
    browser()
        ->GetTabStripModel()
        ->GetActiveWebContents()
        ->GetPrimaryMainFrame()
        ->GetProcess()
        ->Shutdown(content::RESULT_CODE_KILLED);
    EXPECT_EQ(on_crash.Get(), HotlValidator::Result::kDenied);
  }
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  // Activating another window (including a popup) cancels the confirmation.
  base::test::TestFuture<HotlValidator::Result> on_popup;
  RequestConfirmationOnActiveTab(on_popup);
  BrowserWindowInterface* popup = CreateBrowserForPopup(profile());
  ui_test_utils::WaitForBrowserSetLastActive(popup);
  EXPECT_EQ(on_popup.Get(), HotlValidator::Result::kDenied);
  CloseBrowserSynchronously(popup);
  ui_test_utils::WaitForBrowserSetLastActive(browser());

  // Ending the session hides an open confirmation cleanly without chiming
  // again.
  base::test::TestFuture<HotlValidator::Result> on_end;
  RequestConfirmationOnActiveTab(on_end);
  const int chimes_before_end = chime_count_;
  // clang-format off
  RunTestSequence(
    Do([this]() { ttc_service().EndSession(); }),
    InAnyContext(WaitForHide(TtcConfirmationView::kYesButtonElementId))
  );
  // clang-format on
  EXPECT_FALSE(on_end.IsReady());
  EXPECT_EQ(chime_count_, chimes_before_end);
}

}  // namespace

}  // namespace ttc
