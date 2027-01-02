// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/stack_allocated.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/statistics_recorder.h"
#include "base/strings/strcat.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/dictation/dictation_keyed_service.h"
#include "chrome/browser/dictation/metrics.h"
#include "chrome/browser/dictation/session_controller.h"
#include "chrome/browser/dictation/test_util.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_selection_observer.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/selection/explain_suggestion.h"
#include "chrome/browser/glic/selection/explain_suggestion_fre.h"
#include "chrome/browser/glic/selection/selection_context.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/glic/selection/selection_overlay_invocation_helper.h"
#include "chrome/browser/glic/selection/selection_overlay_untrusted_ui.h"
#include "chrome/browser/glic/selection/selection_suggestion.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/scoped_page_context_eligibility.h"
#include "chrome/browser/lens/google_search_prompt_endpoint.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_source.h"
#include "chrome/browser/resource_coordinator/utils.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/selection/features.h"
#include "chrome/browser/selection/feedback_zip_builder.h"
#include "chrome/browser/selection/metrics_logger.h"
#include "chrome/browser/selection/mojom/action.mojom.h"
#include "chrome/browser/selection/page_context.h"
#include "chrome/browser/selection/page_selection.h"
#include "chrome/browser/selection/prompt_endpoint.h"
#include "chrome/browser/selection/suggestion.h"
#include "chrome/browser/selection/suggestion_service.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/dictation_private.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/mojom/echo.test-mojom.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/optimization_guide/content/browser/no_response_ai_page_content_agent.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/optimization_guide/core/hints/optimization_metadata.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/features/quick_answers.pb.h"
#include "components/optimization_guide/proto/features/smart_selection_suggestions.pb.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/optimization_guide/proto/quick_answers_metadata.pb.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/text_input_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "extensions/common/switches.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/generic_pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/network_change_notifier.h"
#include "net/dns/mock_host_resolver.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/actions/actions.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/wm/window_pin_util.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "ui/gfx/native_ui_types.h"
#endif

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#endif

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
#include "chrome/browser/enterprise/data_protection/data_protection_navigation_controller.h"
#endif

namespace glic {

using ::testing::NiceMock;

class SelectionOverlayBrowserTest : public GlicBrowserTest {
 public:
  SelectionOverlayBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(::features::kGlicCaptureRegion);
  }
  ~SelectionOverlayBrowserTest() override = default;

  void TearDown() override {
    GlicBrowserTest::TearDown();
    ForceConnectionTypeForTesting(std::nullopt);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest,
                       SelectionUsedFromController) {
  base::HistogramTester histogram_tester;

  // 1. Navigate to a valid page.
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());

  // 2. Open Glic.
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  // 3. Show the selection overlay.
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);

  // 4. Wait until state is State::kOverlay.
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  // 5. Adjust region.
  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->AdjustRegion(
          selection::SelectedRegion::New(
              base::UnguessableToken::Create(),
              selection::RegionShape::NewRect(gfx::RectF(10, 10, 10, 10))),
          /*is_using_keyboard=*/false);

  // 6. Submit user input and verify metrics.
  SimulateUserInputSubmitted(instance, mojom::WebClientMode::kText);
  histogram_tester.ExpectBucketCount(
      "Glic.Instance.InputSubmitted.SelectionCount", 1, 1);

  // Submit another input, should still log 1.
  SimulateUserInputSubmitted(instance, mojom::WebClientMode::kText);
  histogram_tester.ExpectBucketCount(
      "Glic.Instance.InputSubmitted.SelectionCount", 1, 2);

  // Close the overlay.
  controller->Close();

  // Submit another input, should log 0.
  SimulateUserInputSubmitted(instance, mojom::WebClientMode::kText);
  histogram_tester.ExpectBucketCount(
      "Glic.Instance.InputSubmitted.SelectionCount", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Instance.InputSubmitted.SelectionCount", 3);
  histogram_tester.ExpectTotalCount(
      "Glic.Prewarming.ChecksResult.SelectionOverlay", 0);
}

#if !BUILDFLAG(IS_CHROMEOS)
// Signing out of the primary account is not supported on ChromeOS.
IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest, DoesNotShowWhenSignedOut) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(tab->GetProfile()));

  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest,
                       WarmsWhenOpenedWithoutInstance) {
  ForceConnectionTypeForTesting(
      net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI);
  base::HistogramTester histogram_tester;

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  EXPECT_FALSE(coordinator()
                   .GetWebContentsWarmingPoolForTesting()
                   .HasWarmedContainerForTesting());

  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);

  EXPECT_TRUE(RunUntil(
      [this]() {
        return coordinator()
            .GetWebContentsWarmingPoolForTesting()
            .HasWarmedContainerForTesting();
      },
      "Wait for container to warm"));

  histogram_tester.ExpectBucketCount(
      "Glic.Prewarming.ChecksResult.SelectionOverlay",
      GlicPrewarmingChecksResult::kSuccess, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kSelectionOverlay,
      1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest, ClosesWhenLensOpened) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  std::optional<SelectionOverlayController::CloseReason> close_reason;
  base::CallbackListSubscription closed_subscription =
      controller->RegisterOverlayClosedCallback(base::BindLambdaForTesting(
          [&close_reason](SelectionOverlayController::CloseReason reason) {
            close_reason = reason;
          }));

  auto* lens_search_controller = LensSearchController::From(tab);
  ASSERT_TRUE(lens_search_controller);
  lens_search_controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kToolbar);

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  EXPECT_EQ(close_reason, SelectionOverlayController::CloseReason::kOther);
  EXPECT_FALSE(lens_search_controller->IsOff());
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return lens_search_controller->lens_overlay_controller()->state();
      },
      LensOverlayController::State::kOverlay,
      "Timeout waiting for LensOverlayController state to be kOverlay"));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest, ClosesLensWhenOpened) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* lens_search_controller = LensSearchController::From(tab);
  ASSERT_TRUE(lens_search_controller);
  lens_search_controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kAppMenu);
  EXPECT_FALSE(lens_search_controller->IsOff());
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return lens_search_controller->lens_overlay_controller()->state();
      },
      LensOverlayController::State::kOverlay,
      "Timeout waiting for LensOverlayController state to be kOverlay"));

  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);

  EXPECT_TRUE(lens_search_controller->IsOff());
  EXPECT_EQ(lens_search_controller->lens_overlay_controller()->state(),
            LensOverlayController::State::kOff);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));
}

#if BUILDFLAG(IS_CHROMEOS)
namespace {

class SelectionOverlayLockedFullscreenBrowserTest : public GlicBrowserTest {
 public:
  SelectionOverlayLockedFullscreenBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(::features::kGlicCaptureRegion);
  }

 protected:
  void SetLockedFullscreen(bool locked) {
    gfx::NativeWindow window = GetBrowser()->GetWindow()->GetNativeWindow();
    if (locked) {
      ash::PinWindow(window, /*trusted=*/true);
    } else {
      ash::UnpinWindow(window);
    }
    chrome::BrowserCommandController::From(GetBrowser())
        ->LockedFullscreenStateChanged();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SelectionOverlayLockedFullscreenBrowserTest,
                       DoesNotShowOverlay) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  EXPECT_TRUE(controller->CanStartSession());

  SetLockedFullscreen(true);
  EXPECT_FALSE(controller->CanStartSession());
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);

  SetLockedFullscreen(false);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayLockedFullscreenBrowserTest,
                       ClosesOverlayOnLock) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  SetLockedFullscreen(true);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOff,
      "Timeout waiting for SelectionOverlayController state to be kOff"));

  SetLockedFullscreen(false);
}

}  // namespace
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS) || \
    BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
namespace {

class TestCaptureRegionObserver : public mojom::CaptureRegionObserver {
 public:
  TestCaptureRegionObserver() = default;
  ~TestCaptureRegionObserver() override = default;

  mojo::PendingRemote<mojom::CaptureRegionObserver> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // `mojom::CaptureRegionObserver`:
  void OnUpdate(
      mojom::CaptureRegionResultPtr result,
      std::optional<mojom::CaptureRegionErrorReason> reason) override {
    last_error_reason_ = reason;
  }

  std::optional<mojom::CaptureRegionErrorReason> last_error_reason() const {
    return last_error_reason_;
  }

 private:
  mojo::Receiver<mojom::CaptureRegionObserver> receiver_{this};
  std::optional<mojom::CaptureRegionErrorReason> last_error_reason_;
};

}  // namespace
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS) ||
        // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
namespace {

constexpr char kBlockScreenshotsDataControlsRule[] = R"({
  "sources": {
    "urls": ["127.0.0.1"]
  },
  "restrictions": [
    {"class": "SCREENSHOT", "level": "BLOCK"}
  ]
})";

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest,
                       CanStartSessionBlockedByScreenshotDataControls) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  data_controls::SetDataControls(tab->GetProfile()->GetPrefs(),
                                 {kBlockScreenshotsDataControlsRule});

  EXPECT_FALSE(SelectionOverlayController::IsTabEligibleForSession(*tab));
  EXPECT_FALSE(controller->CanStartSession());
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
}

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayBrowserTest,
    OverlayClosesWhenBlockedMidSessionByScreenshotDataControls) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  TestCaptureRegionObserver observer;
  SelectionOverlayController::CaptureRegion(
      tab, instance->GetSharingManagerInternal(),
      observer.BindNewPipeAndPassRemote(), /*options=*/nullptr);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  data_controls::SetDataControls(tab->GetProfile()->GetPrefs(),
                                 {kBlockScreenshotsDataControlsRule});

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  ASSERT_OK(
      RunUntilEqual([&]() { return observer.last_error_reason(); },
                    std::optional<mojom::CaptureRegionErrorReason>(
                        mojom::CaptureRegionErrorReason::kUnknown),
                    "Timeout waiting for CaptureRegionErrorReason::kUnknown"));
}

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayBrowserTest,
    OverlayClosesOnSameDocumentNavigationBlockedByScreenshotDataControls) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  static constexpr char kBlockSubpathScreenshotsRule[] = R"({
    "sources": {
      "urls": ["127.0.0.1/blocked"]
    },
    "restrictions": [
      {"class": "SCREENSHOT", "level": "BLOCK"}
    ]
  })";
  data_controls::SetDataControls(tab->GetProfile()->GetPrefs(),
                                 {kBlockSubpathScreenshotsRule});

  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  TestCaptureRegionObserver observer;
  SelectionOverlayController::CaptureRegion(
      tab, instance->GetSharingManagerInternal(),
      observer.BindNewPipeAndPassRemote(), /*options=*/nullptr);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  ASSERT_TRUE(
      content::ExecJs(web_contents, "history.pushState({}, '', '/blocked');"));

  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOff,
      "Timeout waiting for SelectionOverlayController state to be kOff"));
  ASSERT_OK(
      RunUntilEqual([&]() { return observer.last_error_reason(); },
                    std::optional<mojom::CaptureRegionErrorReason>(
                        mojom::CaptureRegionErrorReason::kUnknown),
                    "Timeout waiting for CaptureRegionErrorReason::kUnknown"));
}
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest,
                       OverlayClosesOnDataProtectionScreenshotAllowedUpdate) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  TestCaptureRegionObserver observer;
  SelectionOverlayController::CaptureRegion(
      tab, instance->GetSharingManagerInternal(),
      observer.BindNewPipeAndPassRemote(), /*options=*/nullptr);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  auto* dp_controller = enterprise_data_protection::
      DataProtectionNavigationController::FromWebContents(web_contents);
  ASSERT_TRUE(dp_controller);
  dp_controller->SetScreenshotAllowedForTesting(true);
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);

  dp_controller->SetScreenshotAllowedForTesting(false);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOff,
      "Timeout waiting for SelectionOverlayController state to be kOff"));
  ASSERT_OK(
      RunUntilEqual([&]() { return observer.last_error_reason(); },
                    std::optional<mojom::CaptureRegionErrorReason>(
                        mojom::CaptureRegionErrorReason::kUnknown),
                    "Timeout waiting for CaptureRegionErrorReason::kUnknown"));
}
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)

namespace {

class TestSuggestedActionsListener {
 public:
  TestSuggestedActionsListener() = default;
  ~TestSuggestedActionsListener() = default;

  SelectionOverlayController::SuggestedActionsCallback GetCallback() {
    return base::BindRepeating(
        &TestSuggestedActionsListener::OnSuggestedActionsAvailable,
        weak_ptr_factory_.GetWeakPtr());
  }

  void OnSuggestedActionsAvailable(
      const std::vector<selection::SuggestedActionPtr>& actions) {
    for (const auto& action : actions) {
      actions_.push_back(action->Clone());
    }
    batches_received_++;
    if (run_loop_ && batches_received_ >= expected_batches_) {
      run_loop_->Quit();
    }
  }

  void WaitForBatches(size_t expected_batches) {
    if (batches_received_ >= expected_batches) {
      return;
    }
    expected_batches_ = expected_batches;
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
  }

  const std::vector<selection::SuggestedActionPtr>& actions() const {
    return actions_;
  }

 private:
  std::vector<selection::SuggestedActionPtr> actions_;
  size_t batches_received_ = 0;
  size_t expected_batches_ = 0;
  std::unique_ptr<base::RunLoop> run_loop_;
  base::WeakPtrFactory<TestSuggestedActionsListener> weak_ptr_factory_{this};
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest,
                       SuggestedActionsDisabledByDefault) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  EXPECT_TRUE(listener.actions().empty());
}

namespace {

class SelectionOverlayEligibilityBrowserTest
    : public SelectionOverlayBrowserTest {
 public:
  void SetUpOnMainThread() override {
    SelectionOverlayBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
  }

 protected:
  tabs::TabInterface* CreateTabWithEligibility(
      const GURL& url,
      optimization_guide::PageContextEligibilityStatus expected) {
    tabs::TabInterface* tab = CreateAndActivateTab(url);
    CHECK(content::ExecJs(tab->GetContents(), content::JsReplace(R"js(
          const f = document.createElement('iframe');
          f.src = $1;
          document.body.appendChild(f);
        )js",
                                                                 url)));
    CHECK(content::WaitForLoadStop(tab->GetContents()));
    auto* helper = tabs::PageContextEligibilityHelper::From(tab);
    CHECK(helper);
    CHECK(base::test::RunUntil([helper, expected]() {
      return helper->IsPageContextEligible() == expected;
    }));
    return tab;
  }

  // Updates the subframe URL to an ineligible path and appends a child frame so
  // `PageContextEligibilityObserver::RenderFrameCreated` re-evaluates
  // eligibility immediately without navigating the primary main frame.
  void MakePageIneligible(tabs::TabInterface* tab) {
    content::ExecuteScriptAsync(tab->GetContents(), R"js(
      window[0].history.replaceState(null, '', '/ineligible');
      document.body.appendChild(document.createElement('iframe'));
    )js");
  }

 private:
  ScopedPageContextEligibilityForTesting scoped_eligibility_;
};

IN_PROC_BROWSER_TEST_F(SelectionOverlayEligibilityBrowserTest,
                       ShowRejectedOnIneligiblePage) {
  tabs::TabInterface* tab = CreateTabWithEligibility(
      embedded_test_server()->GetURL("ineligible.example.com", "/title1.html"),
      optimization_guide::PageContextEligibilityStatus::kNotEligible);
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);

  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayEligibilityBrowserTest,
                       ClosesWhenEligibilityLostDuringFetch) {
  tabs::TabInterface* tab = CreateTabWithEligibility(
      GetSimpleTestUrl(),
      optimization_guide::PageContextEligibilityStatus::kEligible);
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);

  optimization_guide::NoResponseAIPageContentAgent slow_apc_agent(
      tab->GetContents()->GetPrimaryMainFrame());
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_EQ(controller->state(),
            SelectionOverlayController::State::kScreenshot);
  ASSERT_FALSE(controller->HasPageContextForTesting());

  MakePageIneligible(tab);

  EXPECT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOff;
  }));
  EXPECT_FALSE(controller->HasPageContextForTesting());
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayEligibilityBrowserTest,
                       ClosesWhenEligibilityLostAfterFetch) {
  tabs::TabInterface* tab = CreateTabWithEligibility(
      GetSimpleTestUrl(),
      optimization_guide::PageContextEligibilityStatus::kEligible);
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);

  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOverlay &&
           controller->HasPageContextForTesting();
  }));

  MakePageIneligible(tab);

  EXPECT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOff;
  }));
}

// A backgrounded tab keeps observing eligibility, so an overlay closes
// immediately if the page becomes ineligible while in the background.
IN_PROC_BROWSER_TEST_F(SelectionOverlayEligibilityBrowserTest,
                       ClosesWhenEligibilityLostInBackground) {
  tabs::TabInterface* tab = CreateTabWithEligibility(
      GetSimpleTestUrl(),
      optimization_guide::PageContextEligibilityStatus::kEligible);
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);

  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOverlay &&
           controller->HasPageContextForTesting();
  }));

  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_EQ(controller->state(),
            SelectionOverlayController::State::kBackground);

  MakePageIneligible(tab);

  EXPECT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOff;
  }));
}

class SelectionToolbarBrowserTest
    : public SelectionOverlayEligibilityBrowserTest {
 public:
  SelectionToolbarBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {::features::kGlicSelectionOverlayPromptBox,
         ::features::kGlicSmartSelectionToolbarButton},
        {});
  }

 protected:
  actions::ActionItem* GetToolbarAction(tabs::TabInterface* tab) {
    return actions::ActionManager::Get().FindAction(
        kActionGlicSmartSelectionToolbar,
        BrowserActions::From(tab->GetBrowserWindowInterface())
            ->root_action_item());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// The toolbar button is enabled only while the active page is eligible and not
// under actor control, and greys out when the page turns ineligible.
IN_PROC_BROWSER_TEST_F(SelectionToolbarBrowserTest, TabAndActorEligibility) {
  tabs::TabInterface* eligible_tab = CreateTabWithEligibility(
      GetSimpleTestUrl(),
      optimization_guide::PageContextEligibilityStatus::kEligible);
  actions::ActionItem* const action = GetToolbarAction(eligible_tab);
  ASSERT_TRUE(action);
  EXPECT_TRUE(action->GetVisible());
  EXPECT_TRUE(action->GetEnabled());

  CreateTabWithEligibility(
      embedded_test_server()->GetURL("ineligible.example.com", "/title1.html"),
      optimization_guide::PageContextEligibilityStatus::kNotEligible);
  EXPECT_TRUE(action->GetVisible());
  EXPECT_FALSE(action->GetEnabled());

  GetTabListInterface()->ActivateTab(eligible_tab->GetHandle());
  EXPECT_TRUE(action->GetEnabled());

  // An actor task acting on the tab greys the button until it stops.
  auto* actor_service = actor::ActorKeyedService::Get(GetProfile());
  ASSERT_TRUE(actor_service);
  const actor::TaskId task_id = actor_service->CreateTask(
      actor::TestTaskSourceInfo(), actor::NoEnterprisePolicyChecker());
  actor::ActorTask* const task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  actor::AddTabToTask(*eligible_tab, *task);
  task->SetState(actor::ActorTask::State::kActing);
  EXPECT_FALSE(action->GetEnabled());
  actor_service->StopTask(task_id,
                          actor::ActorTask::StoppedReason::kTaskComplete);
  EXPECT_TRUE(action->GetEnabled());

  // The overlay closes when the page turns ineligible, and the button greys.
  auto* controller = SelectionOverlayController::FromTabWebContents(
      eligible_tab->GetContents());
  ASSERT_TRUE(controller);
  action->InvokeAction();
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOverlay;
  }));
  MakePageIneligible(eligible_tab);
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOff;
  }));
  EXPECT_FALSE(action->GetEnabled());
}

IN_PROC_BROWSER_TEST_F(SelectionToolbarBrowserTest,
                       SwitchesFromLensAndClosesWhilePaused) {
  tabs::TabInterface* eligible_tab = CreateTabWithEligibility(
      GetSimpleTestUrl(),
      optimization_guide::PageContextEligibilityStatus::kEligible);
  tabs::TabInterface* ineligible_tab = CreateTabWithEligibility(
      embedded_test_server()->GetURL("ineligible.example.com", "/title1.html"),
      optimization_guide::PageContextEligibilityStatus::kNotEligible);
  GetTabListInterface()->ActivateTab(eligible_tab->GetHandle());

  actions::ActionItem* const action = GetToolbarAction(eligible_tab);
  ASSERT_TRUE(action);

  // Opening Lens Overlay keeps the button clickable so clicking it switches
  // from Lens to Smart Selection, and a second click closes Smart Selection.
  auto* lens_search_controller = LensSearchController::From(eligible_tab);
  ASSERT_TRUE(lens_search_controller);
  lens_search_controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kAppMenu);
  ASSERT_TRUE(base::test::RunUntil([lens_search_controller]() {
    return lens_search_controller->lens_overlay_controller()->state() ==
           LensOverlayController::State::kOverlay;
  }));
  EXPECT_TRUE(action->GetEnabled());

  auto* controller = SelectionOverlayController::FromTabWebContents(
      eligible_tab->GetContents());
  ASSERT_TRUE(controller);
  action->InvokeAction();
  EXPECT_TRUE(lens_search_controller->IsOff());
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOverlay;
  }));
  action->InvokeAction();
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOff;
  }));

  // Paused sign-in (`!IsReadyForProfile()`) keeps the button visible but
  // disabled; until b/586483147 blocks `CanStartSession()` on paused sign-in,
  // opening the overlay while disabled makes the button clickable so a click
  // can close it, even after switching tabs away and back.
  InvalidateAccount(GetProfile());
  EXPECT_TRUE(action->GetVisible());
  ASSERT_FALSE(action->GetEnabled());
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kContextMenuPage);
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOverlay;
  }));
  EXPECT_TRUE(action->GetEnabled());
  GetTabListInterface()->ActivateTab(ineligible_tab->GetHandle());
  EXPECT_FALSE(action->GetEnabled());
  GetTabListInterface()->ActivateTab(eligible_tab->GetHandle());
  EXPECT_TRUE(action->GetEnabled());
  action->InvokeAction();
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOff;
  }));
  EXPECT_FALSE(action->GetEnabled());
  ReauthAccount(GetProfile());
  EXPECT_TRUE(action->GetEnabled());
}

IN_PROC_BROWSER_TEST_F(SelectionToolbarBrowserTest,
                       ProfileAndPolicyTransitions) {
  tabs::TabInterface* eligible_tab = CreateTabWithEligibility(
      GetSimpleTestUrl(),
      optimization_guide::PageContextEligibilityStatus::kEligible);
  actions::ActionItem* const action = GetToolbarAction(eligible_tab);
  ASSERT_TRUE(action);
  EXPECT_TRUE(action->GetVisible());
  EXPECT_TRUE(action->GetEnabled());

  SetFRECompletion(GetProfile(), prefs::FreStatus::kIncomplete);
  EXPECT_TRUE(action->GetVisible());
  EXPECT_TRUE(action->GetEnabled());
  SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);

#if !BUILDFLAG(IS_CHROMEOS)
  // Signing out hides the button; signing back in restores visibility and
  // enabled state on the eligible tab.
  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(GetProfile()));
  EXPECT_FALSE(action->GetVisible());
  EXPECT_FALSE(action->GetEnabled());
  ForceSigninAndGlicCapability(GetProfile());
  EXPECT_TRUE(action->GetVisible());
  EXPECT_TRUE(action->GetEnabled());
#endif  // !BUILDFLAG(IS_CHROMEOS)

  GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_FALSE(action->GetVisible());
  EXPECT_FALSE(action->GetEnabled());
}

}  // namespace

class SelectionOverlayPromptBrowserTest : public GlicBrowserTest {
 public:
  SelectionOverlayPromptBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {::features::kGlicCaptureRegion,
         ::features::kGlicSelectionOverlayPromptBox,
         ::selection::kSmartSelectionServerSuggestions},
        {});
  }
  ~SelectionOverlayPromptBrowserTest() override = default;

 protected:
  struct PreselectedLongTextSession {
    raw_ptr<tabs::TabInterface> tab = nullptr;
    raw_ptr<SelectionOverlayController> controller = nullptr;
    raw_ptr<GlicSelectionObserver> selection_observer = nullptr;
  };

  void CaptureLongTextSelection(
      mojo::PendingReceiver<mojom::CaptureRegionObserver>& receiver,
      PreselectedLongTextSession& session);

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

namespace {

void AddServerSuggestionsForTesting(
    tabs::TabInterface* tab,
    std::initializer_list<std::pair<::selection::SuggestionTool::ToolId,
                                    std::string>> suggestions) {
  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  for (const auto& [tool, label] : suggestions) {
    auto* s = response.add_suggestions();
    s->set_tool(tool);
    s->set_label(label);
  }
  optimization_guide::proto::Any any;
  any.set_value(response.SerializeAsString());
  any.set_type_url(
      base::StrCat({"type.googleapis.com/", response.GetTypeName()}));
  OptimizationGuideKeyedServiceFactory::GetForProfile(tab->GetProfile())
      ->AddExecutionResultForTesting(
          optimization_guide::ModelBasedCapabilityKey::
              kSmartSelectionSuggestions,
          optimization_guide::OptimizationGuideModelExecutionResult(
              std::move(any), nullptr));
}

class FakeSelectionSuggestionTool : public ::selection::SuggestionTool {
 public:
  explicit FakeSelectionSuggestionTool(
      tabs::TabInterface* tab,
      ToolId tool_id =
          optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME)
      : tab_(tab), tool_id_(tool_id) {}
  ~FakeSelectionSuggestionTool() override = default;

  ToolId GetToolId() const override { return tool_id_; }
  bool IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId) const override {
    return true;
  }

  std::unique_ptr<::selection::Suggestion> CreateSuggestion(
      const ::selection::PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) override {
    return std::make_unique<SelectionSuggestion>(
        *tab_, base::UTF8ToUTF16(server_suggestion.label()),
        server_suggestion.label());
  }

 private:
  raw_ptr<tabs::TabInterface> tab_;
  ToolId tool_id_;
};

class ScopedToolRegistration {
 public:
  ScopedToolRegistration(::selection::SuggestionService* service,
                         ::selection::SuggestionTool* tool)
      : service_(service), tool_(tool) {
    service_->RegisterTool(tool_);
  }
  ScopedToolRegistration(const ScopedToolRegistration&) = delete;
  ScopedToolRegistration& operator=(const ScopedToolRegistration&) = delete;
  ~ScopedToolRegistration() { service_->UnregisterTool(tool_); }

 private:
  const raw_ptr<::selection::SuggestionService> service_;
  const raw_ptr<::selection::SuggestionTool> tool_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       SuggestedActionsWhenEnabled) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  auto* suggestion_service = ::selection::SuggestionService::From(tab);
  ASSERT_TRUE(suggestion_service);
  FakeSelectionSuggestionTool tool(tab);
  ScopedToolRegistration registration(suggestion_service, &tool);
  AddServerSuggestionsForTesting(
      tab, {{optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
             "Explain"},
            {optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
             "Summarize"},
            {optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
             "Create Image"}});

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          base::UnguessableToken::Create(),
          selection::RegionShape::NewRect(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  const auto& actions = listener.actions();
  ASSERT_EQ(actions.size(), 3u);
  EXPECT_FALSE(actions[0]->id.is_empty());
  EXPECT_EQ(actions[0]->title, "Explain");
  EXPECT_EQ(actions[0]->icon, selection::SuggestedActionIcon::kNone);
  EXPECT_FALSE(actions[1]->id.is_empty());
  EXPECT_EQ(actions[1]->title, "Summarize");
  EXPECT_EQ(actions[1]->icon, selection::SuggestedActionIcon::kNone);
  EXPECT_FALSE(actions[2]->id.is_empty());
  EXPECT_EQ(actions[2]->title, "Create Image");
  EXPECT_EQ(actions[2]->icon, selection::SuggestedActionIcon::kNone);
  EXPECT_NE(actions[0]->id, actions[1]->id);
  EXPECT_NE(actions[1]->id, actions[2]->id);
}

class SelectionOverlayStaticSuggestionsBrowserTest : public GlicBrowserTest {
 public:
  SelectionOverlayStaticSuggestionsBrowserTest() {
    scoped_feature_list_.InitFromCommandLine(
        "GlicCaptureRegion,GlicSelectionOverlayPrompt,"
        "StaticSelectionSuggestions",
        "");
  }
  ~SelectionOverlayStaticSuggestionsBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SelectionOverlayStaticSuggestionsBrowserTest,
                       StaticSuggestionsInjectedWhenFeatureEnabled) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          base::UnguessableToken::Create(),
          selection::RegionShape::NewRect(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  const auto& actions = listener.actions();
  ASSERT_EQ(actions.size(), 1u);
  EXPECT_EQ(actions[0]->title, "Ask Gemini");
  EXPECT_EQ(actions[0]->icon, selection::SuggestedActionIcon::kSpark);
  EXPECT_TRUE(actions[0]->action->is_handoff());
}

// Suggestions are asked for right away, so the surrounding text arrives before
// the redacted screenshot. Requesting them on the text alone hit the CHECK in
// `RequestNewSuggestions()`; they must wait for the screenshot too, and no
// empty list is sent before they're requested.
IN_PROC_BROWSER_TEST_F(SelectionOverlayStaticSuggestionsBrowserTest,
                       RequestsSuggestionsOnceInputsAreReady) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  gfx::Rect bounds = tab->GetContents()->GetViewBounds();
  bounds.Inset(20);
  base::UserActionTester user_action_tester;
  controller->ShowWithSelection(
      tab->GetContents()->GetPrimaryMainFrame(), bounds,
      selection::InteractionOptions::New(/*hide_handles=*/true,
                                         /*skip_intro_animation=*/true),
      ::selection::EntryPoint::kInlineCue);

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  ASSERT_FALSE(listener.actions().empty());
  EXPECT_EQ(listener.actions()[0]->title, "Ask Gemini");
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.AskGeminiChipShown"),
            1);

  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->ExecuteSuggestedAction(listener.actions()[0]->id,
                               mojo::GenericPendingAssociatedReceiver());
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.AskGeminiChipClicked"),
            1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayStaticSuggestionsBrowserTest,
                       OmitsAskGeminiSuggestionWhenSidePanelOpen) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  gfx::Rect bounds = tab->GetContents()->GetViewBounds();
  bounds.Inset(20);
  base::UserActionTester user_action_tester;
  controller->ShowWithSelection(
      tab->GetContents()->GetPrimaryMainFrame(), bounds,
      selection::InteractionOptions::New(/*hide_handles=*/true,
                                         /*skip_intro_animation=*/true),
      ::selection::EntryPoint::kInlineCue);

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  EXPECT_TRUE(listener.actions().empty());
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.AskGeminiChipShown"),
            0);
}

class SelectionOverlayStaticSuggestionsWithPromptBoxBrowserTest
    : public GlicBrowserTest {
 public:
  SelectionOverlayStaticSuggestionsWithPromptBoxBrowserTest() {
    scoped_feature_list_.InitFromCommandLine(
        "GlicCaptureRegion,GlicSelectionOverlayPrompt,"
        "GlicSelectionOverlayPromptBox,StaticSelectionSuggestions",
        "");
  }
  ~SelectionOverlayStaticSuggestionsWithPromptBoxBrowserTest() override =
      default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayStaticSuggestionsWithPromptBoxBrowserTest,
    AskGeminiNotInjectedWhenPromptBoxEnabled) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          base::UnguessableToken::Create(),
          selection::RegionShape::NewRect(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  EXPECT_TRUE(listener.actions().empty());

  base::UserActionTester user_action_tester;
  handler->OpenSettings();
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.SettingsClicked"),
            0);
}

class SelectionOverlayQuickAnswersSuggestionsBrowserTest
    : public GlicBrowserTest {
 public:
  SelectionOverlayQuickAnswersSuggestionsBrowserTest() {
    scoped_feature_list_.InitFromCommandLine(
        "GlicCaptureRegion,GlicSelectionOverlayPrompt,"
        "StaticSelectionSuggestions,QuickAnswersSelectionSuggestions",
        "");
  }
  ~SelectionOverlayQuickAnswersSuggestionsBrowserTest() override = default;

 protected:
  void AddQuickAnswersHint(const GURL& url, bool is_eligible) {
    optimization_guide::proto::QuickAnswersMetadata qa_metadata;
    qa_metadata.set_is_eligible(is_eligible);
    optimization_guide::OptimizationMetadata metadata;
    metadata.set_any_metadata(optimization_guide::AnyWrapProto(qa_metadata));
    OptimizationGuideKeyedServiceFactory::GetForProfile(GetProfile())
        ->AddHintForTesting(
            url, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
            metadata);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SelectionOverlayQuickAnswersSuggestionsBrowserTest,
                       QuickAnswersSuggestionsInjectedWhenFeatureEnabled) {
  AddQuickAnswersHint(GetSimpleTestUrl(), /*is_eligible=*/true);
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    document.body.innerText = 'Before text Selected target After text';
    const textNode = document.body.firstChild;
    const range = document.createRange();
    range.setStart(textNode, 12);
    range.setEnd(textNode, 27);
    const selection = window.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
  )js"));

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  base::UserActionTester user_action_tester;
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  const auto& actions = listener.actions();
  ASSERT_EQ(actions.size(), 2u);
  EXPECT_EQ(actions[0]->title, "Ask Gemini");
  EXPECT_EQ(actions[0]->icon, selection::SuggestedActionIcon::kSpark);
  EXPECT_TRUE(actions[0]->action->is_handoff());
  EXPECT_EQ(actions[1]->title, "Explain");
  EXPECT_EQ(actions[1]->icon, selection::SuggestedActionIcon::kExplain);
  ASSERT_TRUE(actions[1]->action->is_inline_fulfillment());
  EXPECT_EQ(actions[1]->action->get_inline_fulfillment()->resource_name,
            "explain_fulfillment.js");
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.AskGeminiChipShown"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.ExplainChipShown"),
            1);

  mojo::AssociatedRemote<selection::ExplainFulfillment> fulfillment;
  handler->ExecuteSuggestedAction(
      actions[1]->id,
      mojo::GenericPendingAssociatedReceiver(
          fulfillment.BindNewEndpointAndPassDedicatedReceiver()));
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.ExplainChipClicked"),
            1);

  // Adjusting the region without text selection should not present the Explain
  // suggestion.
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          base::UnguessableToken::Create(),
          selection::RegionShape::NewRect(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);
  TestSuggestedActionsListener adjusted_listener;
  controller->GetSuggestedActionsForTesting(adjusted_listener.GetCallback());
  adjusted_listener.WaitForBatches(1);
  ASSERT_EQ(adjusted_listener.actions().size(), 1u);
  EXPECT_EQ(adjusted_listener.actions()[0]->title, "Ask Gemini");
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayQuickAnswersSuggestionsBrowserTest,
                       QuickAnswersSuggestionsNotInjectedWhenIneligible) {
  AddQuickAnswersHint(GetSimpleTestUrl(), /*is_eligible=*/false);
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    document.body.innerText = 'Before text Selected target After text';
    const textNode = document.body.firstChild;
    const range = document.createRange();
    range.setStart(textNode, 12);
    range.setEnd(textNode, 27);
    const selection = window.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
  )js"));

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  const auto& actions = listener.actions();
  ASSERT_EQ(actions.size(), 1u);
  EXPECT_EQ(actions[0]->title, "Ask Gemini");
}

// When `AskGemini()` is invoked for a backgrounded tab in a Glic-bound tab
// group, `Invoke()` synchronously opens the side panel for the active group
// tab, which closes the backgrounded overlay and destroys the
// `ExplainSuggestion` before `Invoke()` returns.
IN_PROC_BROWSER_TEST_F(SelectionOverlayQuickAnswersSuggestionsBrowserTest,
                       AskGeminiClosesBackgroundedOverlayInBoundTabGroup) {
  AddQuickAnswersHint(GetSimpleTestUrl(), /*is_eligible=*/true);
  tabs::TabInterface* tab1 = CreateAndActivateTab(GetSimpleTestUrl());
  tabs::TabInterface* tab2 = CreateAndActivateTab(GetSimpleTestUrl());
  TabStripModel* tab_strip_model = GetBrowser()->GetTabStripModel();
  tab_groups::TabGroupId group =
      tab_strip_model->AddToNewGroup({tab_strip_model->GetIndexOfTab(tab1),
                                      tab_strip_model->GetIndexOfTab(tab2)});

  GlicInstanceImpl* instance = static_cast<GlicInstanceImpl*>(
      coordinator().ShowInstanceForTabGroup(group));
  ASSERT_TRUE(instance);
  ASSERT_OK(WaitForGlicOpen(tab2));
  ASSERT_OK(CloseAllEmbeddersAndWait(instance));

  ActivateTab(tab1);
  content::WebContents* web_contents = tab1->GetContents();
  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    document.body.innerText = 'Before text Selected target After text';
    const textNode = document.body.firstChild;
    const range = document.createRange();
    range.setStart(textNode, 12);
    range.setEnd(textNode, 27);
    const selection = window.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
  )js"));

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  const auto& actions = listener.actions();
  ASSERT_EQ(actions.size(), 2u);
  ASSERT_EQ(actions[1]->title, "Explain");

  mojo::AssociatedRemote<selection::ExplainFulfillment> remote;
  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->ExecuteSuggestedAction(
          actions[1]->id,
          mojo::GenericPendingAssociatedReceiver(
              remote.BindNewEndpointAndPassDedicatedReceiver()));

  ActivateTab(tab2);
  ASSERT_EQ(controller->state(),
            SelectionOverlayController::State::kBackground);

  remote->AskGemini();
  remote.FlushForTesting();
  EXPECT_OK(WaitForGlicOpen(tab2));
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
}

class SelectionOverlayQuickAnswersServerSuggestionsBrowserTest
    : public SelectionOverlayQuickAnswersSuggestionsBrowserTest {
 public:
  SelectionOverlayQuickAnswersServerSuggestionsBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        ::selection::kSmartSelectionServerSuggestions);
  }
  ~SelectionOverlayQuickAnswersServerSuggestionsBrowserTest() override =
      default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayQuickAnswersServerSuggestionsBrowserTest,
    QuickAnswersToolOnlyRegisteredWithSuggestionServiceWhenEligible) {
  AddQuickAnswersHint(GetSimpleTestUrl(), /*is_eligible=*/false);
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    document.body.innerText = 'Before text Selected target After text';
    const textNode = document.body.firstChild;
    const range = document.createRange();
    range.setStart(textNode, 12);
    range.setEnd(textNode, 27);
    const selection = window.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
  )js"));

  AddServerSuggestionsForTesting(
      tab, {{optimization_guide::proto::SMART_SELECTION_TOOL_QUICK_ANSWERS,
             "Explain"}});

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  // Since Quick Answers is ineligible, the QuickAnswersTool is not registered
  // with SuggestionService, so only the static "Ask Gemini" action is returned.
  TestSuggestedActionsListener ineligible_listener;
  controller->GetSuggestedActionsForTesting(ineligible_listener.GetCallback());
  ineligible_listener.WaitForBatches(1);
  ASSERT_EQ(ineligible_listener.actions().size(), 1u);
  EXPECT_EQ(ineligible_listener.actions()[0]->title, "Ask Gemini");

  controller->Close();
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOff,
      "Timeout waiting for SelectionOverlayController state to be kOff"));

  // Now mark the URL as eligible and navigate so QuickAnswersTool updates
  // eligibility and registers itself with SuggestionService.
  const GURL eligible_url = GetTestUrl("page.html");
  AddQuickAnswersHint(eligible_url, /*is_eligible=*/true);
  ASSERT_TRUE(content::NavigateToURL(web_contents, eligible_url));

  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    document.body.innerText = 'Before text Selected target After text';
    const textNode = document.body.firstChild;
    const range = document.createRange();
    range.setStart(textNode, 12);
    range.setEnd(textNode, 27);
    const selection = window.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
  )js"));

  AddServerSuggestionsForTesting(
      tab, {{optimization_guide::proto::SMART_SELECTION_TOOL_QUICK_ANSWERS,
             "Explain"}});

  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  TestSuggestedActionsListener eligible_listener;
  controller->GetSuggestedActionsForTesting(eligible_listener.GetCallback());
  eligible_listener.WaitForBatches(2);
  ASSERT_EQ(eligible_listener.actions().size(), 2u);
  EXPECT_EQ(eligible_listener.actions()[0]->title, "Ask Gemini");
  EXPECT_EQ(eligible_listener.actions()[1]->title, "Explain");
  EXPECT_EQ(eligible_listener.actions()[1]->icon,
            selection::SuggestedActionIcon::kExplain);
}

class SelectionOverlayQuickAnswersPrewarmBrowserTest
    : public SelectionOverlayQuickAnswersSuggestionsBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  SelectionOverlayQuickAnswersPrewarmBrowserTest() {
    if (GetParam()) {
      scoped_feature_list_.InitAndEnableFeature(
          ::selection::kSmartSelectionServerSuggestions);
    }
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    SelectionOverlayQuickAnswersSuggestionsBrowserTest::
        SetUpBrowserContextKeyedServices(context);
    OptimizationGuideKeyedServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              NiceMock<MockOptimizationGuideKeyedService>>();
        }));
  }

  NiceMock<MockOptimizationGuideKeyedService>& mock_opt_guide() {
    return *static_cast<NiceMock<MockOptimizationGuideKeyedService>*>(
        OptimizationGuideKeyedServiceFactory::GetForProfile(GetProfile()));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(SelectionOverlayQuickAnswersPrewarmBrowserTest,
                       PrewarmsQuickAnswersOnlyWhenServerSuggestionsDisabled) {
  const bool server_suggestions_enabled = GetParam();
  EXPECT_CALL(mock_opt_guide(),
              PrewarmModelExecution(
                  optimization_guide::ModelBasedCapabilityKey::kQuickAnswers))
      .Times(server_suggestions_enabled ? 0 : 1);

  tabs::TabInterface* const tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* const web_contents = tab->GetContents();

  SelectionOverlayController* const controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));
}

INSTANTIATE_TEST_SUITE_P(All,
                         SelectionOverlayQuickAnswersPrewarmBrowserTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       ShowWithSelectionPopulatesSelection) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);

  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);

  controller->Close();
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
}

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayPromptBrowserTest,
    ShowWithSelectionIgnoresOffscreenBoundsAndKeepsDefaultOptions) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  // Place the rect within kSelectionPaddingDip (5 DIPs) above the view so
  // padding would pull it onscreen if not rejected beforehand.
  const gfx::Rect view_bounds = web_contents->GetViewBounds();
  const gfx::Rect offscreen_bounds(view_bounds.x() + 10, view_bounds.y() - 23,
                                   100, 20);
  controller->ShowWithSelection(
      web_contents->GetPrimaryMainFrame(), offscreen_bounds,
      selection::InteractionOptions::New(/*hide_handles=*/true,
                                         /*skip_intro_animation=*/true),
      ::selection::EntryPoint::kContextMenuText);

  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timed out waiting for the selection overlay."));
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);

  content::RenderFrameHost* overlay_frame = controller->GetOverlayMainFrame();
  ASSERT_TRUE(overlay_frame);
  ASSERT_TRUE(base::test::RunUntil([overlay_frame]() {
    return content::EvalJs(overlay_frame, R"js(
      (() => {
        const app = document.querySelector('selection-overlay-app');
        const overlay =
            app?.shadowRoot?.querySelector('glic-selection-overlay');
        return !!app?.getScreenshotForTesting() && !!overlay &&
               !overlay.hideHandles && !overlay.skipIntroAnimation;
      })();
    )js")
        .ExtractBool();
  }));

  controller->Close();
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       ShowWithSelectionHiddenOnTabSwitchWithoutGlic) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  CreateAndActivateTab(GetSimpleTestUrl());
  EXPECT_EQ(controller->state(),
            SelectionOverlayController::State::kBackground);
  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);

  ActivateTab(tab);
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       ShowWithSelectionIgnoredWhileShowing) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));
  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->AdjustRegion(selection::SelectedRegion::New(
                         base::UnguessableToken::Create(),
                         selection::RegionShape::NewRect(
                             gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
                     /*is_using_keyboard=*/false);
  ASSERT_EQ(controller->GetSelectedRegionCount(), 2u);

  EXPECT_FALSE(controller->CanStartSession());
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  EXPECT_EQ(controller->GetSelectedRegionCount(), 2u);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       ShowWithSelectionIgnoredOnBackgroundTab) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);

  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_FALSE(tab->IsActivated());

  EXPECT_FALSE(controller->CanStartSession());
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       SubmitPromptWithSelectedRegion) {
  // The panel stays closed: a page session started with the panel open is
  // handed to the panel and then outlives a prompt.
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);

  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));

  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->SubmitPrompt("Explain this selection");

  // The browser started this session, so it dismisses the overlay itself.
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
  histogram_tester.ExpectUniqueSample("SmartSelection.Invocation.ByEntryPoint",
                                      ::selection::EntryPoint::kContextMenuText,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Invocation.ByDocumentMimeType",
      ::selection::DocumentMimeType::kHtml, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Selection.Outcome",
      ::selection::SelectionOutcome::kPreselectedText, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Submission.Outcome",
      ::selection::SubmissionOutcome::kPromptSubmitted, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Submission.PromptEndpoint",
      ::selection::mojom::PromptEndpointId::kGemini, 1);
}

namespace {

class RecordingPromptEndpoint : public ::selection::PromptEndpoint {
 public:
  ::selection::mojom::PromptEndpointId GetId() const override {
    return ::selection::mojom::PromptEndpointId::kGemini;
  }
  bool IsAvailable(tabs::TabInterface& tab) const override { return true; }
  std::u16string GetDisplayName() const override { return u"Gemini"; }
  std::u16string GetPlaceholder() const override { return u"Ask Gemini"; }
  void CancelPendingRequests() override { ++cancel_count; }
  void Submit(tabs::TabInterface& tab,
              std::string prompt,
              ::selection::PageContextWithSelection context) override {
    ++submit_count;
    last_prompt = std::move(prompt);
    last_encoded_screenshot =
        std::move(context.page_context.encoded_screenshot);
    last_screenshot_size = gfx::Size(context.page_context.screenshot.width(),
                                     context.page_context.screenshot.height());
    last_aoi = std::move(context.area_of_interest);
  }

  int submit_count = 0;
  int cancel_count = 0;
  std::string last_prompt;
  std::optional<::selection::PageContext::EncodedScreenshot>
      last_encoded_screenshot;
  gfx::Size last_screenshot_size;
  std::optional<::selection::AreaOfInterest> last_aoi;
};

RecordingPromptEndpoint& InstallRecordingEndpoint(
    SelectionOverlayController& controller) {
  auto endpoint = std::make_unique<RecordingPromptEndpoint>();
  RecordingPromptEndpoint& endpoint_ref = *endpoint;
  std::vector<std::unique_ptr<::selection::PromptEndpoint>> endpoints;
  endpoints.push_back(std::move(endpoint));
  controller.SetPromptEndpointsForTesting(std::move(endpoints));
  return endpoint_ref;
}

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       NavigationAfterSubmitCancelsPendingEndpointRequests) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  auto endpoint = std::make_unique<RecordingPromptEndpoint>();
  RecordingPromptEndpoint* raw_endpoint = endpoint.get();
  std::vector<std::unique_ptr<::selection::PromptEndpoint>> endpoints;
  endpoints.push_back(std::move(endpoint));
  controller->SetPromptEndpointsForTesting(std::move(endpoints));

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));

  const int cancel_count_before_submit = raw_endpoint->cancel_count;
  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->SubmitPrompt("Explain this");

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  EXPECT_EQ(raw_endpoint->submit_count, 1);
  EXPECT_EQ(raw_endpoint->cancel_count, cancel_count_before_submit);
  // Text-only Gemini submit skips copying page-context submission data.
  EXPECT_FALSE(raw_endpoint->last_encoded_screenshot.has_value());
  EXPECT_TRUE(raw_endpoint->last_screenshot_size.IsEmpty());

  // Same-document URL changes (`pushState`) and reopening the overlay should
  // not cancel an already-submitted endpoint request.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "history.pushState({}, '', '#same-doc');"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return web_contents->GetLastCommittedURL().ref() == "same-doc";
  }));
  EXPECT_EQ(raw_endpoint->cancel_count, cancel_count_before_submit);

  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  EXPECT_EQ(raw_endpoint->cancel_count, cancel_count_before_submit);
  controller->Close();
  EXPECT_EQ(raw_endpoint->cancel_count, cancel_count_before_submit);

  // Navigating to a new document while `state() == kOff` must still cancel
  // pending async endpoint requests (e.g. off-thread screenshot encoding /
  // search URL).
  ASSERT_TRUE(content::NavigateToURL(web_contents, GetTestUrl("page.html")));
  EXPECT_GT(raw_endpoint->cancel_count, cancel_count_before_submit);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       SubmitPromptRejectsInvalidAndOutOfBoundsRegions) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  auto endpoint = std::make_unique<RecordingPromptEndpoint>();
  RecordingPromptEndpoint* raw_endpoint = endpoint.get();
  std::vector<std::unique_ptr<::selection::PromptEndpoint>> endpoints;
  endpoints.push_back(std::move(endpoint));
  controller->SetPromptEndpointsForTesting(std::move(endpoints));

  auto submit_region = [&](selection::RegionShapePtr shape) {
    raw_endpoint->last_aoi.reset();
    raw_endpoint->last_encoded_screenshot.reset();
    raw_endpoint->last_screenshot_size = gfx::Size();
    controller->Show(/*options=*/nullptr,
                     ::selection::EntryPoint::kKeyboardShortcut);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return controller->HasPageContextForTesting(); }));

    auto region = selection::SelectedRegion::New();
    region->id = base::UnguessableToken::Create();
    region->shape = std::move(shape);
    auto* handler =
        static_cast<selection::SelectionOverlayPageHandler*>(controller);
    handler->AdjustRegion(std::move(region), /*is_using_keyboard=*/false);
    handler->SubmitPrompt("Explain this");
  };

  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();

  // NaN polyline point must be rejected cleanly without UB.
  submit_region(selection::RegionShape::NewPolyline(
      {gfx::PointF(nan, 0.5f), gfx::PointF(0.5f, 0.5f)}));
  ASSERT_TRUE(raw_endpoint->last_aoi.has_value());
  ASSERT_TRUE(
      std::holds_alternative<gfx::Rect>(raw_endpoint->last_aoi->bounds));
  EXPECT_TRUE(std::get<gfx::Rect>(raw_endpoint->last_aoi->bounds).IsEmpty());

  // Overflow / out-of-bounds polyline point must be rejected.
  submit_region(selection::RegionShape::NewPolyline(
      {gfx::PointF(0.2f, 0.2f), gfx::PointF(1e30f, 0.5f)}));
  ASSERT_TRUE(raw_endpoint->last_aoi.has_value());
  ASSERT_TRUE(
      std::holds_alternative<gfx::Rect>(raw_endpoint->last_aoi->bounds));
  EXPECT_TRUE(std::get<gfx::Rect>(raw_endpoint->last_aoi->bounds).IsEmpty());

  submit_region(selection::RegionShape::NewPolyline(
      {gfx::PointF(0.2f, 0.2f), gfx::PointF(1.5f, 0.5f)}));
  ASSERT_TRUE(raw_endpoint->last_aoi.has_value());
  ASSERT_TRUE(
      std::holds_alternative<gfx::Rect>(raw_endpoint->last_aoi->bounds));
  EXPECT_TRUE(std::get<gfx::Rect>(raw_endpoint->last_aoi->bounds).IsEmpty());

  // Non-finite and out-of-bounds rects must be rejected.
  submit_region(
      selection::RegionShape::NewRect(gfx::RectF(nan, 0.5f, 0.2f, 0.2f)));
  ASSERT_TRUE(raw_endpoint->last_aoi.has_value());
  ASSERT_TRUE(
      std::holds_alternative<gfx::Rect>(raw_endpoint->last_aoi->bounds));
  EXPECT_TRUE(std::get<gfx::Rect>(raw_endpoint->last_aoi->bounds).IsEmpty());

  submit_region(
      selection::RegionShape::NewRect(gfx::RectF(inf, 0.5f, 0.2f, 0.2f)));
  ASSERT_TRUE(raw_endpoint->last_aoi.has_value());
  ASSERT_TRUE(
      std::holds_alternative<gfx::Rect>(raw_endpoint->last_aoi->bounds));
  EXPECT_TRUE(std::get<gfx::Rect>(raw_endpoint->last_aoi->bounds).IsEmpty());

  submit_region(
      selection::RegionShape::NewRect(gfx::RectF(1.2f, 0.5f, 0.4f, 0.2f)));
  ASSERT_TRUE(raw_endpoint->last_aoi.has_value());
  ASSERT_TRUE(
      std::holds_alternative<gfx::Rect>(raw_endpoint->last_aoi->bounds));
  EXPECT_TRUE(std::get<gfx::Rect>(raw_endpoint->last_aoi->bounds).IsEmpty());

  // Valid in-bounds rect is accepted and converted to non-empty pixel bounds.
  submit_region(
      selection::RegionShape::NewRect(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f)));
  ASSERT_TRUE(raw_endpoint->last_encoded_screenshot.has_value());
  EXPECT_FALSE(raw_endpoint->last_encoded_screenshot->data.empty());
  EXPECT_FALSE(raw_endpoint->last_encoded_screenshot->size.IsEmpty());
  EXPECT_FALSE(raw_endpoint->last_encoded_screenshot->mime_type.empty());
  ASSERT_TRUE(raw_endpoint->last_aoi.has_value());
  ASSERT_TRUE(
      std::holds_alternative<gfx::Rect>(raw_endpoint->last_aoi->bounds));
  EXPECT_FALSE(std::get<gfx::Rect>(raw_endpoint->last_aoi->bounds).IsEmpty());

  // Valid in-bounds polyline (including the `(1.0f, 1.0f)` edge clamped to
  // `width - 1, height - 1`) is accepted and converted to pixel points.
  submit_region(selection::RegionShape::NewPolyline(
      {gfx::PointF(0.2f, 0.2f), gfx::PointF(1.0f, 1.0f)}));
  ASSERT_TRUE(raw_endpoint->last_encoded_screenshot.has_value());
  EXPECT_FALSE(raw_endpoint->last_encoded_screenshot->data.empty());
  EXPECT_FALSE(raw_endpoint->last_encoded_screenshot->size.IsEmpty());
  EXPECT_FALSE(raw_endpoint->last_encoded_screenshot->mime_type.empty());
  ASSERT_TRUE(raw_endpoint->last_aoi.has_value());
  ASSERT_TRUE(std::holds_alternative<std::vector<gfx::Point>>(
      raw_endpoint->last_aoi->bounds));
  const auto& points =
      std::get<std::vector<gfx::Point>>(raw_endpoint->last_aoi->bounds);
  ASSERT_EQ(points.size(), 2u);
  EXPECT_EQ(points[1].x(), raw_endpoint->last_screenshot_size.width() - 1);
  EXPECT_EQ(points[1].y(), raw_endpoint->last_screenshot_size.height() - 1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       GoogleSearchEndpointUnavailableByDefault) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  auto infos = controller->GetAvailablePromptEndpointInfosForTesting();
  ASSERT_EQ(infos.size(), 1u);
  EXPECT_EQ(infos[0]->id, ::selection::mojom::PromptEndpointId::kGemini);

  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGemini);

  // Attempting to select an unavailable endpoint is ignored.
  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->SetActivePromptEndpoint(
          ::selection::mojom::PromptEndpointId::kGoogleSearch);
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGemini);
  controller->Close();
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       GoogleSearchSuggestionToolNotRegisteredByDefault) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  auto* suggestion_service = ::selection::SuggestionService::From(tab);
  ASSERT_TRUE(suggestion_service);
  // Register another tool so `SuggestionService` queries MES and processes the
  // response rather than early-returning due to an empty tool list.
  FakeSelectionSuggestionTool gemini_tool(tab);
  ScopedToolRegistration registration(suggestion_service, &gemini_tool);
  AddServerSuggestionsForTesting(
      tab, {{optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
             "Search this equation"},
            {optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
             "Ask Gemini"}});

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuImage);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  ASSERT_EQ(listener.actions().size(), 1u);
  EXPECT_EQ(listener.actions()[0]->title, "Ask Gemini");
  controller->Close();
}

class SelectionOverlayGoogleSearchBrowserTest
    : public SelectionOverlayPromptBrowserTest {
 public:
  SelectionOverlayGoogleSearchBrowserTest() {
    google_search_feature_list_.InitAndEnableFeature(
        lens::kSmartSelectionGoogleSearch);
  }
  ~SelectionOverlayGoogleSearchBrowserTest() override = default;

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    SelectionOverlayPromptBrowserTest::SetUpBrowserContextKeyedServices(
        context);
    // Provide a mock AimEligibilityService so Google Search URLs loaded in
    // the Contextual Tasks side panel are recognized as allowed hosts rather
    // than rerouted externally to a new foreground tab.
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(context);
          return std::make_unique<NiceMock<MockAimEligibilityService>>(
              CHECK_DEREF(profile->GetPrefs()),
              TemplateURLServiceFactory::GetForProfile(profile),
              /*url_loader_factory=*/nullptr,
              IdentityManagerFactory::GetForProfile(profile));
        }));
  }

 private:
  base::test::ScopedFeatureList google_search_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayGoogleSearchBrowserTest,
    SubmitPromptToGoogleSearchOpensSidePanelAndSavesLastUsed) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  // Both Gemini and Google Search should be available when Google is the DSE.
  auto infos = controller->GetAvailablePromptEndpointInfosForTesting();
  ASSERT_EQ(infos.size(), 2u);
  EXPECT_EQ(infos[0]->id, ::selection::mojom::PromptEndpointId::kGemini);
  EXPECT_EQ(infos[1]->id, ::selection::mojom::PromptEndpointId::kGoogleSearch);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);

  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGemini);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  handler->SetActivePromptEndpoint(
      ::selection::mojom::PromptEndpointId::kGoogleSearch);
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGoogleSearch);
  handler->SubmitPrompt("Identify this equation");

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  EXPECT_EQ(
      tab->GetProfile()->GetPrefs()->GetInteger(
          prefs::kGlicSelectionOverlayLastEndpoint),
      static_cast<int>(::selection::mojom::PromptEndpointId::kGoogleSearch));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(
          tab->GetBrowserWindowInterface());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Submission.Outcome",
      ::selection::SubmissionOutcome::kPromptSubmitted, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Submission.PromptEndpoint",
      ::selection::mojom::PromptEndpointId::kGoogleSearch, 1);

  // Starting a subsequent session remembers Google Search as the default
  // endpoint.
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGoogleSearch);
  controller->Close();
}

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayGoogleSearchBrowserTest,
    NavigationWhileSearchUrlPendingClosesAndCleansUpGhostLoader) {
  // Keep Lens cluster-info (gsessionid) fetches pending so `CreateSearchUrl()`
  // cannot fail out with `ERR_NAME_NOT_RESOLVED` during `ExecJs()` when
  // `kLensComposeboxIdentityDelegation` bypasses waiting for an OAuth token.
  const GURL cluster_info_url(
      lens::features::GetLensComposeboxClusterInfoEndpointUrl());
  base::Lock held_requests_lock;
  struct HeldRequest {
    mojo::PendingReceiver<network::mojom::URLLoader> loader;
    mojo::PendingRemote<network::mojom::URLLoaderClient> client;
  };
  std::vector<HeldRequest> held_requests;
  content::URLLoaderInterceptor url_loader_interceptor(
      base::BindLambdaForTesting(
          [&](content::URLLoaderInterceptor::RequestParams* params) {
            const GURL& url = params->url_request.url;
            if (url.host() == cluster_info_url.host() &&
                url.path() == cluster_info_url.path()) {
              base::AutoLock lock(held_requests_lock);
              held_requests.push_back(
                  {std::move(params->receiver), params->client.Unbind()});
              return true;
            }
            return false;
          }));

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(
          tab->GetBrowserWindowInterface());
  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          tab->GetProfile());
  ASSERT_TRUE(panel_controller);
  ASSERT_TRUE(ui_service);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  handler->SetActivePromptEndpoint(
      ::selection::mojom::PromptEndpointId::kGoogleSearch);
  handler->SubmitPrompt("Identify this equation");

  // `InitSidePanelWithGhostLoader` synchronously opens the side panel with a
  // task waiting for its search URL.
  ASSERT_TRUE(panel_controller->IsPanelOpenForContextualTask());
  std::optional<contextual_tasks::ContextualTask> pending_task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(pending_task.has_value());
  ASSERT_TRUE(ui_service->IsTaskWaitingForUrl(pending_task->GetTaskId()));

  // A same-document URL change (`pushState`) should not close or tear down the
  // pending ghost loader.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "history.pushState({}, '', '#same-doc');"));
  EXPECT_TRUE(panel_controller->IsPanelOpenForContextualTask());
  ASSERT_TRUE(panel_controller->GetCurrentTask().has_value());
  EXPECT_EQ(panel_controller->GetCurrentTask()->GetTaskId(),
            pending_task->GetTaskId());
  EXPECT_TRUE(ui_service->IsTaskWaitingForUrl(pending_task->GetTaskId()));

  // Navigating away to a new document while the search URL is still pending
  // closes the ghost loader and destroys the closed side panel task so the tab
  // is no longer associated with the aborted task.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents, embedded_test_server()->GetURL("/test_data/page.html?2")));
  EXPECT_FALSE(panel_controller->IsPanelOpenForContextualTask());
  EXPECT_FALSE(panel_controller->GetCurrentTask().has_value());

  // Wait for the newly navigated document's compositor surface so screenshot
  // capture is possible, then verify submitting another Google Search prompt
  // cleanly opens a fresh side panel task.
  content::WaitForCopyableViewInWebContents(web_contents);
  gfx::Rect next_view_bounds = web_contents->GetViewBounds();
  gfx::Rect next_selection_bounds(next_view_bounds.x() + 10,
                                  next_view_bounds.y() + 10, 100, 50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                next_selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));
  handler->SubmitPrompt("Identify this new page");

  EXPECT_TRUE(panel_controller->IsPanelOpenForContextualTask());
  std::optional<contextual_tasks::ContextualTask> next_task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(next_task.has_value());
  EXPECT_NE(next_task->GetTaskId(), pending_task->GetTaskId());
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayGoogleSearchBrowserTest,
                       InvokeFromSuggestionRoutesToSpecifiedEndpoint) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));

  controller->InvokeFromSuggestion(
      "Search this selection",
      ::selection::mojom::PromptEndpointId::kGoogleSearch);

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(
          tab->GetBrowserWindowInterface());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));
}

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayGoogleSearchBrowserTest,
    GoogleSearchSuggestionExecutesViaGoogleSearchPromptEndpoint) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  AddServerSuggestionsForTesting(
      tab, {{optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
             "Search this equation"}});

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuImage);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  handler->SetActivePromptEndpoint(
      ::selection::mojom::PromptEndpointId::kGoogleSearch);

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  const auto& actions = listener.actions();
  ASSERT_EQ(actions.size(), 1u);
  EXPECT_EQ(actions[0]->title, "Search this equation");
  EXPECT_EQ(actions[0]->icon, selection::SuggestedActionIcon::kNone);
  ASSERT_TRUE(actions[0]->action->is_handoff());

  handler->ExecuteSuggestedAction(actions[0]->id,
                                  mojo::GenericPendingAssociatedReceiver());

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(
          tab->GetBrowserWindowInterface());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Suggestions.GoogleSearchShownCount", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Suggestions.AcceptedSuggestionType",
      optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH, 1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayGoogleSearchBrowserTest,
                       GeminiEndpointUnavailableWhenDisabledByPolicy) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  ASSERT_EQ(controller->GetAvailablePromptEndpointInfosForTesting().size(), 2u);

  tab->GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  auto infos = controller->GetAvailablePromptEndpointInfosForTesting();
  ASSERT_EQ(infos.size(), 1u);
  EXPECT_EQ(infos[0]->id, ::selection::mojom::PromptEndpointId::kGoogleSearch);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayGoogleSearchBrowserTest,
                       GoogleSearchEndpointUnavailableWhenDseNotGoogle) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(tab->GetProfile());
  ASSERT_TRUE(template_url_service);
  search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);

  TemplateURLData data;
  data.SetShortName(u"CustomSearch");
  data.SetKeyword(u"custom");
  data.SetURL("https://example.com/search?q={searchTerms}");
  TemplateURL* custom_dse =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(custom_dse);

  auto infos = controller->GetAvailablePromptEndpointInfosForTesting();
  ASSERT_EQ(infos.size(), 1u);
  EXPECT_EQ(infos[0]->id, ::selection::mojom::PromptEndpointId::kGemini);

  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGemini);

  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->SetActivePromptEndpoint(
          ::selection::mojom::PromptEndpointId::kGoogleSearch);
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGemini);
  controller->Close();
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayGoogleSearchBrowserTest,
                       PanelOwnedSessionPinsEndpointToGemini) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  // Persist Google Search as the last-used endpoint.
  tab->GetProfile()->GetPrefs()->SetInteger(
      prefs::kGlicSelectionOverlayLastEndpoint,
      static_cast<int>(::selection::mojom::PromptEndpointId::kGoogleSearch));

  // Case 1: A direct session starts on Google Search, then gets adopted by the
  // Gemini side panel (`AdoptSession`) which pins endpoints to Gemini.
  {
    controller->Show(/*options=*/nullptr,
                     ::selection::EntryPoint::kKeyboardShortcut);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return controller->HasPageContextForTesting(); }));
    EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
              ::selection::mojom::PromptEndpointId::kGoogleSearch);
    EXPECT_EQ(controller->GetAvailablePromptEndpointInfosForTesting().size(),
              2u);

    ASSERT_TRUE(OpenGlicForActiveTab().has_value());
    mojo::PendingRemote<mojom::CaptureRegionObserver> observer;
    auto receiver = observer.InitWithNewPipeAndPassReceiver();
    SelectionOverlayController::CaptureRegion(
        tab,
        GlicKeyedService::Get(tab->GetProfile())
            ->active_instance_sharing_manager(),
        std::move(observer), /*options=*/nullptr,
        /*capture_region_handoff=*/true);

    EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
              ::selection::mojom::PromptEndpointId::kGemini);
    auto infos = controller->GetAvailablePromptEndpointInfosForTesting();
    ASSERT_EQ(infos.size(), 1u);
    EXPECT_EQ(infos[0]->id, ::selection::mojom::PromptEndpointId::kGemini);

    // Attempting to switch to Google Search is ignored while panel-owned.
    auto* handler =
        static_cast<selection::SelectionOverlayPageHandler*>(controller);
    handler->SetActivePromptEndpoint(
        ::selection::mojom::PromptEndpointId::kGoogleSearch);
    EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
              ::selection::mojom::PromptEndpointId::kGemini);

    // Submitting a prompt in a panel-owned session must not overwrite the
    // user's saved Google Search preference with Gemini.
    handler->SubmitPrompt("hello from panel");
    histogram_tester.ExpectUniqueSample(
        "SmartSelection.Submission.PromptEndpoint",
        ::selection::mojom::PromptEndpointId::kGemini, 1);
    EXPECT_EQ(
        tab->GetProfile()->GetPrefs()->GetInteger(
            prefs::kGlicSelectionOverlayLastEndpoint),
        static_cast<int>(::selection::mojom::PromptEndpointId::kGoogleSearch));

    controller->Close();
  }

  // Case 2: A session initiated directly from the open Gemini side panel via
  // `CaptureRegion()` starts pinned to Gemini despite the Google Search pref.
  {
    mojo::PendingRemote<mojom::CaptureRegionObserver> observer;
    auto receiver = observer.InitWithNewPipeAndPassReceiver();
    SelectionOverlayController::CaptureRegion(
        tab,
        GlicKeyedService::Get(tab->GetProfile())
            ->active_instance_sharing_manager(),
        std::move(observer), /*options=*/nullptr);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return controller->HasPageContextForTesting(); }));

    EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
              ::selection::mojom::PromptEndpointId::kGemini);
    auto infos = controller->GetAvailablePromptEndpointInfosForTesting();
    ASSERT_EQ(infos.size(), 1u);
    EXPECT_EQ(infos[0]->id, ::selection::mojom::PromptEndpointId::kGemini);

    auto* handler =
        static_cast<selection::SelectionOverlayPageHandler*>(controller);
    handler->SetActivePromptEndpoint(
        ::selection::mojom::PromptEndpointId::kGoogleSearch);
    EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
              ::selection::mojom::PromptEndpointId::kGemini);

    // Submitting a prompt in a panel-owned session must not overwrite the
    // user's saved Google Search preference with Gemini.
    handler->SubmitPrompt("hello from panel");
    EXPECT_EQ(
        tab->GetProfile()->GetPrefs()->GetInteger(
            prefs::kGlicSelectionOverlayLastEndpoint),
        static_cast<int>(::selection::mojom::PromptEndpointId::kGoogleSearch));

    controller->Close();
  }
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayGoogleSearchBrowserTest,
                       SwitchingEndpointRequeriesSuggestedActions) {
  class RecordingSuggestionService : public ::selection::SuggestionService {
   public:
    explicit RecordingSuggestionService(tabs::TabInterface* tab)
        : ::selection::SuggestionService(tab,
                                         /*remote_model_executor=*/nullptr,
                                         /*google_groups_manager=*/nullptr) {}
    void RequestSuggestions(
        ::selection::PageContextWithSelection context,
        std::optional<::selection::mojom::PromptEndpointId> active_endpoint_id,
        ::selection::SuggestionsCallback callback) override {
      requested_endpoint_ids_.push_back(active_endpoint_id);
      ::selection::SuggestionService::RequestSuggestions(
          std::move(context), active_endpoint_id, std::move(callback));
    }
    const std::vector<std::optional<::selection::mojom::PromptEndpointId>>&
    requested_endpoint_ids() const {
      return requested_endpoint_ids_;
    }

   private:
    std::vector<std::optional<::selection::mojom::PromptEndpointId>>
        requested_endpoint_ids_;
  };
  ui::UserDataFactory::ScopedOverride override_subscription =
      tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
          base::BindLambdaForTesting(
              [](tabs::TabInterface& tab)
                  -> std::unique_ptr<::selection::SuggestionService> {
                return std::make_unique<RecordingSuggestionService>(&tab);
              }));

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* recording_service = static_cast<RecordingSuggestionService*>(
      ::selection::SuggestionService::From(tab));
  ASSERT_TRUE(recording_service);
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuImage);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));

  class TestActionsListener : public selection::SuggestedActionsListener {
   public:
    mojo::PendingRemote<selection::SuggestedActionsListener> Bind() {
      receiver_.reset();
      return receiver_.BindNewPipeAndPassRemote();
    }
    void OnSuggestedActionsAvailable(
        std::vector<selection::SuggestedActionPtr> actions) override {
      ++call_count;
    }
    int call_count = 0;

   private:
    mojo::Receiver<selection::SuggestedActionsListener> receiver_{this};
  };

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  TestActionsListener listener;
  handler->GetSuggestedActions(listener.Bind());
  ASSERT_TRUE(base::test::RunUntil([&]() { return listener.call_count == 1; }));
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGemini);

  // Re-requesting with the same endpoint hits the region cache without
  // re-querying `SuggestionService`.
  handler->SetActivePromptEndpoint(
      ::selection::mojom::PromptEndpointId::kGemini);
  handler->GetSuggestedActions(listener.Bind());
  ASSERT_TRUE(base::test::RunUntil([&]() { return listener.call_count == 2; }));
  EXPECT_EQ(recording_service->requested_endpoint_ids().size(), 1u);

  // Switching to Google Search invalidates the cache and issues a fresh query.
  handler->SetActivePromptEndpoint(
      ::selection::mojom::PromptEndpointId::kGoogleSearch);
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGoogleSearch);
  handler->GetSuggestedActions(listener.Bind());
  ASSERT_TRUE(base::test::RunUntil([&]() { return listener.call_count == 3; }));

  EXPECT_THAT(recording_service->requested_endpoint_ids(),
              testing::ElementsAre(
                  ::selection::mojom::PromptEndpointId::kGemini,
                  ::selection::mojom::PromptEndpointId::kGoogleSearch));

  controller->Close();
}

namespace {

class FakeHandoffSuggestion : public ::selection::Suggestion {
 public:
  explicit FakeHandoffSuggestion(base::OnceClosure on_executed)
      : on_executed_(std::move(on_executed)) {}
  const std::u16string& GetLabel() const override { return label_; }
  ToolId GetToolId() const override {
    return optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME;
  }
  void OnSuggestionPresented() override {}
  void OnSuggestionExecuted() override {
    if (on_executed_) {
      std::move(on_executed_).Run();
    }
  }
  ::selection::mojom::ActionPtr GetAction() const override {
    return ::selection::mojom::Action::NewHandoff(
        ::selection::mojom::Handoff::New());
  }

 private:
  std::u16string label_ = u"Fake Suggestion";
  base::OnceClosure on_executed_;
};

class CapturingActionsListener : public selection::SuggestedActionsListener {
 public:
  mojo::PendingRemote<selection::SuggestedActionsListener> Bind() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }
  void OnSuggestedActionsAvailable(
      std::vector<selection::SuggestedActionPtr> actions) override {
    received.push_back(std::move(actions));
  }
  std::vector<std::vector<selection::SuggestedActionPtr>> received;

 private:
  mojo::Receiver<selection::SuggestedActionsListener> receiver_{this};
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayGoogleSearchBrowserTest,
                       AdoptSessionPreservesExistingSuggestedActions) {
  class FakeSuggestionService : public ::selection::SuggestionService {
   public:
    explicit FakeSuggestionService(tabs::TabInterface* tab)
        : ::selection::SuggestionService(tab,
                                         /*remote_model_executor=*/nullptr,
                                         /*google_groups_manager=*/nullptr) {}
    void RequestSuggestions(
        ::selection::PageContextWithSelection context,
        std::optional<::selection::mojom::PromptEndpointId> active_endpoint_id,
        ::selection::SuggestionsCallback callback) override {
      std::vector<std::unique_ptr<::selection::Suggestion>> suggestions;
      suggestions.push_back(
          std::make_unique<FakeHandoffSuggestion>(base::BindOnce(
              &FakeSuggestionService::OnExecuted, weak_factory_.GetWeakPtr())));
      std::move(callback).Run(std::move(suggestions),
                              ::selection::FeedbackZipBuilder());
    }
    int executed_count() const { return executed_count_; }

   private:
    void OnExecuted() { ++executed_count_; }
    int executed_count_ = 0;
    base::WeakPtrFactory<FakeSuggestionService> weak_factory_{this};
  };
  ui::UserDataFactory::ScopedOverride override_subscription =
      tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
          base::BindLambdaForTesting(
              [](tabs::TabInterface& tab)
                  -> std::unique_ptr<::selection::SuggestionService> {
                return std::make_unique<FakeSuggestionService>(&tab);
              }));

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* fake_service = static_cast<FakeSuggestionService*>(
      ::selection::SuggestionService::From(tab));
  ASSERT_TRUE(fake_service);
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  // Start a direct session with Google Search active.
  tab->GetProfile()->GetPrefs()->SetInteger(
      prefs::kGlicSelectionOverlayLastEndpoint,
      static_cast<int>(::selection::mojom::PromptEndpointId::kGoogleSearch));

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuImage);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGoogleSearch);

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  CapturingActionsListener listener;
  handler->GetSuggestedActions(listener.Bind());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !listener.received.empty(); }));
  ASSERT_EQ(listener.received[0].size(), 1u);
  const base::UnguessableToken action_id = listener.received[0][0]->id;

  // Adopt the session from the Gemini side panel; the active endpoint switches
  // to Gemini, but existing suggested action IDs remain valid.
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());
  mojo::PendingRemote<mojom::CaptureRegionObserver> observer;
  auto receiver = observer.InitWithNewPipeAndPassReceiver();
  SelectionOverlayController::CaptureRegion(
      tab,
      GlicKeyedService::Get(tab->GetProfile())
          ->active_instance_sharing_manager(),
      std::move(observer), /*options=*/nullptr,
      /*capture_region_handoff=*/true);
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGemini);

  // Clicking an already-displayed suggestion chip succeeds without hitting
  // ReportBadMessage and leaves the saved Google Search pref unchanged.
  handler->ExecuteSuggestedAction(action_id,
                                  mojo::GenericPendingAssociatedReceiver());
  EXPECT_EQ(fake_service->executed_count(), 1);
  EXPECT_EQ(
      tab->GetProfile()->GetPrefs()->GetInteger(
          prefs::kGlicSelectionOverlayLastEndpoint),
      static_cast<int>(::selection::mojom::PromptEndpointId::kGoogleSearch));

  controller->Close();
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayGoogleSearchBrowserTest,
                       AdoptSessionPreservesInFlightSuggestedActions) {
  class DeferringSuggestionService : public ::selection::SuggestionService {
   public:
    explicit DeferringSuggestionService(tabs::TabInterface* tab)
        : ::selection::SuggestionService(tab,
                                         /*remote_model_executor=*/nullptr,
                                         /*google_groups_manager=*/nullptr) {}
    void RequestSuggestions(
        ::selection::PageContextWithSelection context,
        std::optional<::selection::mojom::PromptEndpointId> active_endpoint_id,
        ::selection::SuggestionsCallback callback) override {
      pending_callback_ = std::move(callback);
    }
    bool has_pending_callback() const { return !pending_callback_.is_null(); }
    void ResolveWithSuggestion() {
      std::vector<std::unique_ptr<::selection::Suggestion>> suggestions;
      suggestions.push_back(std::make_unique<FakeHandoffSuggestion>(
          base::BindOnce(&DeferringSuggestionService::OnExecuted,
                         weak_factory_.GetWeakPtr())));
      std::move(pending_callback_)
          .Run(std::move(suggestions), ::selection::FeedbackZipBuilder());
    }
    int executed_count() const { return executed_count_; }

   private:
    void OnExecuted() { ++executed_count_; }
    ::selection::SuggestionsCallback pending_callback_;
    int executed_count_ = 0;
    base::WeakPtrFactory<DeferringSuggestionService> weak_factory_{this};
  };
  ui::UserDataFactory::ScopedOverride override_subscription =
      tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
          base::BindLambdaForTesting(
              [](tabs::TabInterface& tab)
                  -> std::unique_ptr<::selection::SuggestionService> {
                return std::make_unique<DeferringSuggestionService>(&tab);
              }));

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* deferring_service = static_cast<DeferringSuggestionService*>(
      ::selection::SuggestionService::From(tab));
  ASSERT_TRUE(deferring_service);
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  tab->GetProfile()->GetPrefs()->SetInteger(
      prefs::kGlicSelectionOverlayLastEndpoint,
      static_cast<int>(::selection::mojom::PromptEndpointId::kGoogleSearch));

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuImage);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->HasPageContextForTesting(); }));
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGoogleSearch);

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  CapturingActionsListener listener;
  handler->GetSuggestedActions(listener.Bind());
  ASSERT_TRUE(deferring_service->has_pending_callback());

  // Adopt the session while the suggestion request is still in flight.
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());
  mojo::PendingRemote<mojom::CaptureRegionObserver> observer;
  auto receiver = observer.InitWithNewPipeAndPassReceiver();
  SelectionOverlayController::CaptureRegion(
      tab,
      GlicKeyedService::Get(tab->GetProfile())
          ->active_instance_sharing_manager(),
      std::move(observer), /*options=*/nullptr,
      /*capture_region_handoff=*/true);
  EXPECT_EQ(controller->GetActivePromptEndpointIdForTesting(),
            ::selection::mojom::PromptEndpointId::kGemini);

  // Deliver the in-flight response; it must not be dropped on adoption.
  deferring_service->ResolveWithSuggestion();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !listener.received.empty(); }));
  ASSERT_EQ(listener.received[0].size(), 1u);

  handler->ExecuteSuggestedAction(listener.received[0][0]->id,
                                  mojo::GenericPendingAssociatedReceiver());
  EXPECT_EQ(deferring_service->executed_count(), 1);
  EXPECT_EQ(
      tab->GetProfile()->GetPrefs()->GetInteger(
          prefs::kGlicSelectionOverlayLastEndpoint),
      static_cast<int>(::selection::mojom::PromptEndpointId::kGoogleSearch));

  controller->Close();
}

// The overlay doesn't allow a prompt before the page context is in. One that
// comes anyway is a bad message, and nothing is sent.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       SubmitPromptBeforePageContextIsBadMessage) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  // Holds back the page content, so the overlay shows without it.
  optimization_guide::NoResponseAIPageContentAgent apc_agent(
      web_contents->GetPrimaryMainFrame());

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuImage);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));
  apc_agent.WaitForRequest();
  ASSERT_FALSE(controller->HasPageContextForTesting());

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->SubmitPrompt("Explain this selection");
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Prompt submitted before the page context.");

  controller->Close();
  ASSERT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  histogram_tester.ExpectBucketCount(
      "SmartSelection.Submission.Outcome",
      ::selection::SubmissionOutcome::kPromptSubmitted, 0);
}

class SelectionOverlayTextSelectionBrowserTest : public GlicBrowserTest {
 public:
  SelectionOverlayTextSelectionBrowserTest() {
    // The inline cue widget is not needed to pre-select the text selection.
    scoped_feature_list_.InitWithFeatures(
        {::features::kGlicCaptureRegion,
         ::features::kGlicSelectionOverlayPrompt,
         ::features::kGlicSelectionSmallChip},
        {::features::kGlicSelectionPrompt,
         ::features::kGlicSelectionOverlayPromptBox});
  }
  ~SelectionOverlayTextSelectionBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Same as `SelectionOverlayTextSelectionBrowserTest`, but with the small chip
// disabled.
class SelectionOverlayTextSelectionNoSmallChipBrowserTest
    : public GlicBrowserTest {
 public:
  SelectionOverlayTextSelectionNoSmallChipBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {::features::kGlicCaptureRegion,
         ::features::kGlicSelectionOverlayPrompt},
        {::features::kGlicSelectionSmallChip,
         ::features::kGlicSelectionPrompt});
  }
  ~SelectionOverlayTextSelectionNoSmallChipBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

namespace {

// Starts a capture session the way the web client does. The observer's
// receiver is dropped because these tests only check browser state.
void StartCaptureRegion(tabs::TabInterface* tab) {
  mojo::PendingRemote<mojom::CaptureRegionObserver> observer;
  std::ignore = observer.InitWithNewPipeAndPassReceiver();
  SelectionOverlayController::CaptureRegion(
      tab,
      GlicKeyedService::Get(tab->GetProfile())
          ->active_instance_sharing_manager(),
      std::move(observer), /*options=*/nullptr);
}

// Selects all text on the page and waits for the renderer to report the
// selection bounds, which arrive asynchronously.
[[nodiscard]] bool SelectAllAndWaitForBounds(
    content::WebContents* web_contents) {
  web_contents->SelectAll();
  return base::test::RunUntil([&]() {
    std::optional<gfx::Rect> bounds = web_contents->GetTextSelectionBounds(
        web_contents->GetPrimaryMainFrame());
    return bounds.has_value() && !bounds->IsEmpty();
  });
}

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayTextSelectionBrowserTest,
                       CaptureRegionPreselectsTextSelection) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());

  StartCaptureRegion(tab);

  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);

  controller->Close();
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayTextSelectionBrowserTest,
                       CaptureRegionIgnoresOffscreenTextSelection) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    document.body.style.margin = '0';
    const target = document.createElement('p');
    target.id = 'target';
    target.style.fontSize = '40px';
    target.style.lineHeight = '50px';
    target.style.marginTop = '40px';
    target.textContent = 'Selected text';
    document.body.replaceChildren(target);
  )js"));
  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));

  // SelectAll() spans <body>, so narrow the range to #target before adding the
  // spacer; otherwise the spacer stays inside the selection bounds.
  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    const target = document.getElementById('target');
    const spacer = document.createElement('div');
    spacer.style.height = '3000px';
    document.body.appendChild(spacer);
    const range = document.createRange();
    range.selectNodeContents(target);
    const selection = window.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
    window.scrollTo(0, 2000);
  )js"));
  ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
    return !selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  // Ensure bounds became nullopt due to offscreen clipping rather than the
  // selection frame being cleared.
  EXPECT_EQ(selection_observer->GetSelectedFrame(),
            web_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());

  StartCaptureRegion(tab);
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
  controller->Close();
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayTextSelectionNoSmallChipBrowserTest,
                       CaptureRegionIgnoresSelectionWithoutSmallChip) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  // A text selection exists, but the small chip is disabled.
  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());

  StartCaptureRegion(tab);

  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);

  controller->Close();
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       CaptureRegionPreselectsTextSelectionWithPromptBox) {
  ASSERT_FALSE(base::FeatureList::IsEnabled(features::kGlicSelectionSmallChip));
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());

  StartCaptureRegion(tab);

  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);

  controller->Close();
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
}

void SelectionOverlayPromptBrowserTest::CaptureLongTextSelection(
    mojo::PendingReceiver<mojom::CaptureRegionObserver>& receiver,
    PreselectedLongTextSession& session) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  ASSERT_TRUE(content::ExecJs(web_contents,
                              "document.body.textContent = 'a'.repeat(1200);"));
  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  EXPECT_FALSE(selection_observer->IsSelectionEligibleForDisplay());
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());
  EXPECT_FALSE(selection_observer->has_sent_selection_context());

  mojo::PendingRemote<mojom::CaptureRegionObserver> observer;
  receiver = observer.InitWithNewPipeAndPassReceiver();
  SelectionOverlayController::CaptureRegion(
      tab,
      GlicKeyedService::Get(tab->GetProfile())
          ->active_instance_sharing_manager(),
      std::move(observer), /*options=*/nullptr);

  ASSERT_EQ(controller->GetSelectedRegionCount(), 1u);
  ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
    return selection_observer->has_sent_selection_context();
  }));
  ASSERT_TRUE(::selection::PageSelection::From(tab));
  EXPECT_EQ(::selection::PageSelection::From(tab)->GetText(),
            ElideSelectedText(std::u16string(1200, 'a')));
  EXPECT_FALSE(selection_observer->IsSelectionEligibleForDisplay());

  session = {tab, controller, selection_observer};
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       CaptureRegionPreselectsLongTextSelectionWithPromptBox) {
  ScopedPageContextEligibilityForTesting scoped_eligibility;
  mojo::PendingReceiver<mojom::CaptureRegionObserver> receiver;
  PreselectedLongTextSession session;
  ASSERT_NO_FATAL_FAILURE(CaptureLongTextSelection(receiver, session));

  // Adding a second region keeps the pre-selected text region alive in
  // `PageSelection`; closing the overlay destroys it and clears the panel.
  auto* handler = static_cast<selection::SelectionOverlayPageHandler*>(
      session.controller.get());
  const auto drawn_region_id = base::UnguessableToken::Create();
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          drawn_region_id,
          selection::RegionShape::NewRect(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);
  EXPECT_EQ(::selection::PageSelection::From(session.tab)->GetText(),
            ElideSelectedText(std::u16string(1200, 'a')));

  handler->DeleteRegion(drawn_region_id, /*is_using_keyboard=*/false);
  EXPECT_EQ(::selection::PageSelection::From(session.tab)->GetText(),
            ElideSelectedText(std::u16string(1200, 'a')));
  EXPECT_TRUE(session.selection_observer->has_sent_selection_context());

  session.controller->Close();
  EXPECT_EQ(session.controller->GetSelectedRegionCount(), 0u);
  EXPECT_TRUE(::selection::PageSelection::From(session.tab)->GetText().empty());
  EXPECT_FALSE(session.selection_observer->has_sent_selection_context());
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       AdjustingPreselectedTextRegionClearsSelectionContext) {
  ScopedPageContextEligibilityForTesting scoped_eligibility;
  mojo::PendingReceiver<mojom::CaptureRegionObserver> receiver;
  PreselectedLongTextSession session;
  ASSERT_NO_FATAL_FAILURE(CaptureLongTextSelection(receiver, session));

  const std::optional<base::UnguessableToken> preselected_region_id =
      session.controller->GetActiveRegionIdForTesting();
  ASSERT_TRUE(preselected_region_id.has_value());

  // Adjusting the original pre-selected text region in place clears the scoped
  // text selection context before the overlay closes.
  auto* handler = static_cast<selection::SelectionOverlayPageHandler*>(
      session.controller.get());
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          *preselected_region_id,
          selection::RegionShape::NewRect(gfx::RectF(0.1f, 0.1f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);
  EXPECT_EQ(session.controller->GetSelectedRegionCount(), 1u);
  EXPECT_TRUE(::selection::PageSelection::From(session.tab)->GetText().empty());
  EXPECT_FALSE(session.selection_observer->has_sent_selection_context());

  session.controller->Close();
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayTextSelectionBrowserTest,
                       CaptureRegionIgnoresSkippedSelectionWithoutPromptBox) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  ASSERT_TRUE(content::ExecJs(web_contents,
                              "document.body.textContent = 'a'.repeat(1200);"));
  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  EXPECT_FALSE(selection_observer->GetSelectedText().empty());
  EXPECT_FALSE(selection_observer->IsSelectionEligibleForDisplay());
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());

  StartCaptureRegion(tab);

  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);

  controller->Close();
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayTextSelectionBrowserTest,
                       CaptureRegionIgnoresClearedSelection) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  // Select text so that the observer records the selected frame.
  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));

  // Clear the selection. Starting a capture session afterwards must not reuse
  // the previous selection.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "window.getSelection().removeAllRanges();"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());

  StartCaptureRegion(tab);

  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);

  controller->Close();
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayTextSelectionBrowserTest,
                       CaptureRegionIgnoredWhileTabModalShowing) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());

  std::unique_ptr<tabs::ScopedTabModalUI> modal_ui = tab->ShowModalUI();
  StartCaptureRegion(tab);

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       SuggestedActionsFromMockTool) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  auto* suggestion_service = ::selection::SuggestionService::From(tab);
  ASSERT_TRUE(suggestion_service);
  FakeSelectionSuggestionTool gemini_tool(
      tab, optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  FakeSelectionSuggestionTool lens_tool(
      tab, optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS);
  ScopedToolRegistration gemini_registration(suggestion_service, &gemini_tool);
  ScopedToolRegistration lens_registration(suggestion_service, &lens_tool);
  AddServerSuggestionsForTesting(
      tab, {{optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
             "Explain"},
            {optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
             "Summarize"},
            {optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
             "Create Image"},
            {optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS,
             "Translate to Spanish"},
            {optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS,
             "Fact check"}});

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          base::UnguessableToken::Create(),
          selection::RegionShape::NewRect(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  const auto& actions = listener.actions();
  ASSERT_EQ(actions.size(), 5u);
  EXPECT_EQ(actions[0]->title, "Explain");
  EXPECT_EQ(actions[1]->title, "Summarize");
  EXPECT_EQ(actions[2]->title, "Create Image");
  EXPECT_FALSE(actions[3]->id.is_empty());
  EXPECT_EQ(actions[3]->title, "Translate to Spanish");
  EXPECT_FALSE(actions[4]->id.is_empty());
  EXPECT_EQ(actions[4]->title, "Fact check");
  EXPECT_NE(actions[3]->id, actions[4]->id);
}

namespace {

class CountingSelectionSuggestionTool : public ::selection::SuggestionTool {
 public:
  explicit CountingSelectionSuggestionTool(tabs::TabInterface* tab)
      : tab_(tab) {
    QueueNextResponse();
  }
  ~CountingSelectionSuggestionTool() override = default;

  ToolId GetToolId() const override {
    return optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME;
  }
  bool IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId) const override {
    return true;
  }

  std::unique_ptr<::selection::Suggestion> CreateSuggestion(
      const ::selection::PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) override {
    request_count_++;
    last_aoi_screenshot_ = context.page_context.screenshot;
    last_aoi_apc_ = context.page_context.apc;
    last_selected_text_ = context.area_of_interest.selected_text;
    last_text_surrounding_selection_ =
        context.area_of_interest.text_surrounding_selection;
    if (std::holds_alternative<gfx::Rect>(context.area_of_interest.bounds)) {
      last_rect_ = std::get<gfx::Rect>(context.area_of_interest.bounds);
    }
    QueueNextResponse();
    std::u16string label = u"Action " + base::NumberToString16(request_count_);
    return std::make_unique<SelectionSuggestion>(*tab_, label, "Prompt");
  }

  int request_count() const { return request_count_; }
  const gfx::Rect& last_rect() const { return last_rect_; }
  const SkBitmap& last_aoi_screenshot() const { return last_aoi_screenshot_; }
  const optimization_guide::proto::AnnotatedPageContent& last_aoi_apc() const {
    return last_aoi_apc_;
  }
  const std::optional<std::u16string>& last_selected_text() const {
    return last_selected_text_;
  }
  const std::optional<std::u16string>& last_text_surrounding_selection() const {
    return last_text_surrounding_selection_;
  }

 private:
  void QueueNextResponse() {
    AddServerSuggestionsForTesting(
        tab_,
        {{optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
          "Action"}});
  }

  raw_ptr<tabs::TabInterface> tab_;
  int request_count_ = 0;
  gfx::Rect last_rect_;
  SkBitmap last_aoi_screenshot_;
  optimization_guide::proto::AnnotatedPageContent last_aoi_apc_;
  std::optional<std::u16string> last_selected_text_;
  std::optional<std::u16string> last_text_surrounding_selection_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       ShowWithSelectionPopulatesSurroundingText) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  auto* suggestion_service = ::selection::SuggestionService::From(tab);
  ASSERT_TRUE(suggestion_service);
  CountingSelectionSuggestionTool counting_tool(tab);
  ScopedToolRegistration registration(suggestion_service, &counting_tool);

  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    document.body.innerText = 'Before text Selected target After text';
    const textNode = document.body.firstChild;
    const range = document.createRange();
    range.setStart(textNode, 12);
    range.setEnd(textNode, 27);
    const selection = window.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
  )js"));

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuText);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);

  EXPECT_EQ(counting_tool.request_count(), 1);
  EXPECT_EQ(counting_tool.last_selected_text(), u"Selected target");
  EXPECT_EQ(counting_tool.last_text_surrounding_selection(),
            u"Before text Selected target After text");
}

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayPromptBrowserTest,
    ShowWithSelectionForImageSkipsPaddingAndSurroundingText) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  auto* suggestion_service = ::selection::SuggestionService::From(tab);
  ASSERT_TRUE(suggestion_service);
  CountingSelectionSuggestionTool counting_tool(tab);
  ScopedToolRegistration registration(suggestion_service, &counting_tool);

  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    document.body.innerText = 'Before text Selected target After text';
    const textNode = document.body.firstChild;
    const range = document.createRange();
    range.setStart(textNode, 12);
    range.setEnd(textNode, 27);
    const selection = window.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
  )js"));

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);

  gfx::Rect view_bounds = web_contents->GetViewBounds();
  gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                             50);
  controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                selection_bounds,
                                selection::InteractionOptions::New(),
                                ::selection::EntryPoint::kContextMenuImage);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);

  EXPECT_EQ(counting_tool.request_count(), 1);
  EXPECT_FALSE(counting_tool.last_selected_text().has_value());
  EXPECT_FALSE(counting_tool.last_text_surrounding_selection().has_value());
  float scale = web_contents->GetRenderWidgetHostView()->GetDeviceScaleFactor();
  gfx::Rect expected_rect =
      gfx::ScaleToEnclosedRect(gfx::Rect(10, 10, 100, 50), scale);
  EXPECT_NEAR(counting_tool.last_rect().x(), expected_rect.x(), 1);
  EXPECT_NEAR(counting_tool.last_rect().y(), expected_rect.y(), 1);
  EXPECT_NEAR(counting_tool.last_rect().width(), expected_rect.width(), 2);
  EXPECT_NEAR(counting_tool.last_rect().height(), expected_rect.height(), 2);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       SuggestionsCachedPerRegionAndRefetchedOnAdjust) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  auto* suggestion_service = ::selection::SuggestionService::From(tab);
  ASSERT_TRUE(suggestion_service);
  CountingSelectionSuggestionTool counting_tool(tab);
  ScopedToolRegistration registration(suggestion_service, &counting_tool);

  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);

  // 1. No active region yet: GetSuggestedActions returns empty without
  // fetching.
  {
    TestSuggestedActionsListener listener;
    controller->GetSuggestedActionsForTesting(listener.GetCallback());
    listener.WaitForBatches(1);
    EXPECT_TRUE(listener.actions().empty());
    EXPECT_EQ(counting_tool.request_count(), 0);
  }

  // 2. Select Region 1 and request suggestions -> fetches once ("Action 1").
  const auto region1_id = base::UnguessableToken::Create();
  const gfx::RectF region1_rect(0.2f, 0.2f, 0.2f, 0.2f);
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          region1_id, selection::RegionShape::NewRect(region1_rect)),
      /*is_using_keyboard=*/false);
  base::UnguessableToken region1_action_id;
  {
    TestSuggestedActionsListener listener;
    controller->GetSuggestedActionsForTesting(listener.GetCallback());
    listener.WaitForBatches(1);
    ASSERT_EQ(listener.actions().size(), 1u);
    EXPECT_EQ(listener.actions()[0]->title, "Action 1");
    region1_action_id = listener.actions()[0]->id;
    EXPECT_EQ(counting_tool.request_count(), 1);
    EXPECT_FALSE(counting_tool.last_aoi_screenshot().empty());
    EXPECT_TRUE(counting_tool.last_aoi_apc().has_main_frame_data());
  }

  // 3. Re-request for Region 1 without changing bounds -> returns stored
  // suggestions without refetching.
  {
    TestSuggestedActionsListener listener;
    controller->GetSuggestedActionsForTesting(listener.GetCallback());
    listener.WaitForBatches(1);
    ASSERT_EQ(listener.actions().size(), 1u);
    EXPECT_EQ(listener.actions()[0]->title, "Action 1");
    EXPECT_EQ(listener.actions()[0]->id, region1_action_id);
    EXPECT_EQ(counting_tool.request_count(), 1);
  }

  // 4. Select Region 2 -> Region 2 becomes active; requesting suggestions
  // fetches for Region 2 ("Action 2").
  const auto region2_id = base::UnguessableToken::Create();
  const gfx::RectF region2_rect(0.5f, 0.5f, 0.2f, 0.2f);
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          region2_id, selection::RegionShape::NewRect(region2_rect)),
      /*is_using_keyboard=*/false);
  {
    TestSuggestedActionsListener listener;
    controller->GetSuggestedActionsForTesting(listener.GetCallback());
    listener.WaitForBatches(1);
    ASSERT_EQ(listener.actions().size(), 1u);
    EXPECT_EQ(listener.actions()[0]->title, "Action 2");
    EXPECT_EQ(counting_tool.request_count(), 2);
  }

  // 5. Delete Region 2 so Region 1 becomes active again -> returns stored
  // "Action 1" without refetching.
  handler->DeleteRegion(region2_id, /*is_using_keyboard=*/false);
  {
    TestSuggestedActionsListener listener;
    controller->GetSuggestedActionsForTesting(listener.GetCallback());
    listener.WaitForBatches(1);
    ASSERT_EQ(listener.actions().size(), 1u);
    EXPECT_EQ(listener.actions()[0]->title, "Action 1");
    EXPECT_EQ(listener.actions()[0]->id, region1_action_id);
    EXPECT_EQ(counting_tool.request_count(), 2);
  }

  // 6. Adjust Region 1's bounds -> invalidates stored suggestions and refetches
  // ("Action 3").
  const gfx::RectF region1_adjusted_rect(0.3f, 0.3f, 0.2f, 0.2f);
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          region1_id, selection::RegionShape::NewRect(region1_adjusted_rect)),
      /*is_using_keyboard=*/false);
  {
    TestSuggestedActionsListener listener;
    controller->GetSuggestedActionsForTesting(listener.GetCallback());
    listener.WaitForBatches(1);
    ASSERT_EQ(listener.actions().size(), 1u);
    EXPECT_EQ(listener.actions()[0]->title, "Action 3");
    EXPECT_NE(listener.actions()[0]->id, region1_action_id);
    EXPECT_EQ(counting_tool.request_count(), 3);
  }
}

namespace {

class FakeSuggestionService : public ::selection::SuggestionService {
 public:
  explicit FakeSuggestionService(tabs::TabInterface* tab)
      : ::selection::SuggestionService(tab,
                                       /*remote_model_executor=*/nullptr,
                                       /*google_groups_manager=*/nullptr) {}
  ~FakeSuggestionService() override = default;

  void RequestSuggestions(
      ::selection::PageContextWithSelection context,
      std::optional<::selection::mojom::PromptEndpointId> active_endpoint_id,
      ::selection::SuggestionsCallback callback) override {
    pending_callbacks_.push_back(std::move(callback));
  }

  size_t pending_request_count() const { return pending_callbacks_.size(); }

  void CompleteRequest(
      size_t index,
      std::vector<std::unique_ptr<::selection::Suggestion>> suggestions) {
    std::move(pending_callbacks_[index])
        .Run(std::move(suggestions), ::selection::FeedbackZipBuilder());
  }

 private:
  std::vector<::selection::SuggestionsCallback> pending_callbacks_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       SuggestionsShownMetricNotRecordedForInactiveRegion) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  FakeSuggestionService* fake_service = nullptr;
  ui::UserDataFactory::ScopedOverride override_subscription =
      tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
          base::BindLambdaForTesting([&](tabs::TabInterface& tab) {
            auto service = std::make_unique<FakeSuggestionService>(&tab);
            fake_service = service.get();
            return service;
          }));

  tabs::TabInterface* const tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(fake_service);

  SelectionOverlayController* const controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  selection::SelectionOverlayPageHandler* const handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);

  // Select Region 1 and wait for the overlay WebUI to request suggestions;
  // FakeSuggestionService holds the request in flight.
  const base::UnguessableToken region1_id = base::UnguessableToken::Create();
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          region1_id,
          selection::RegionShape::NewRect(gfx::RectF(0.2f, 0.2f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_service->pending_request_count() == 1u; }));

  // Select a different Region 2 before Region 1's suggestions arrive.
  const base::UnguessableToken region2_id = base::UnguessableToken::Create();
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          region2_id,
          selection::RegionShape::NewRect(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);

  // Now Region 1's suggestions arrive while Region 2 is active.
  std::vector<std::unique_ptr<::selection::Suggestion>> suggestions;
  suggestions.push_back(
      std::make_unique<SelectionSuggestion>(*tab, u"Action 1", "Prompt"));
  suggestions.push_back(std::make_unique<ExplainSuggestion>(
      *tab, optimization_guide::proto::QuickAnswersRequest{}));
  fake_service->CompleteRequest(0, std::move(suggestions));

  histogram_tester.ExpectTotalCount(
      "SmartSelection.Suggestions.TotalShownCount", 0);
  histogram_tester.ExpectTotalCount(
      "SmartSelection.Suggestions.GeminiInChromeShownCount", 0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.ExplainChipShown"),
            0);

  // Deleting Region 2 restores Region 1; serving its cached suggestions emits
  // `OnSuggestionPresented()` once even across repeated fetches.
  handler->DeleteRegion(region2_id, /*is_using_keyboard=*/false);
  TestSuggestedActionsListener cached_listener;
  controller->GetSuggestedActionsForTesting(cached_listener.GetCallback());
  cached_listener.WaitForBatches(1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.ExplainChipShown"),
            1);

  TestSuggestedActionsListener second_cached_listener;
  controller->GetSuggestedActionsForTesting(
      second_cached_listener.GetCallback());
  second_cached_listener.WaitForBatches(1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.ExplainChipShown"),
            1);
}

namespace {

class FakePromptSuggestionTool : public ::selection::SuggestionTool {
 public:
  explicit FakePromptSuggestionTool(tabs::TabInterface* tab) : tab_(tab) {
    AddServerSuggestionsForTesting(
        tab_,
        {{optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
          "Explain"}});
  }
  ~FakePromptSuggestionTool() override = default;

  ToolId GetToolId() const override {
    return optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME;
  }
  bool IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId) const override {
    return true;
  }

  std::unique_ptr<::selection::Suggestion> CreateSuggestion(
      const ::selection::PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) override {
    return std::make_unique<SelectionSuggestion>(
        *tab_, u"Explain", "Explain the selection in a few sentences.");
  }

 private:
  raw_ptr<tabs::TabInterface> tab_;
};

class InlineSuggestion : public ::selection::Suggestion,
                         public ::test::mojom::Echo {
 public:
  InlineSuggestion() {
    SetInterface<::test::mojom::Echo>(base::BindRepeating(
        &InlineSuggestion::BindEcho, base::Unretained(this)));
  }
  ~InlineSuggestion() override = default;

  // ::selection::Suggestion:
  const std::u16string& GetLabel() const override { return label_; }
  ToolId GetToolId() const override {
    return optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME;
  }
  void OnSuggestionPresented() override {}
  void OnSuggestionExecuted() override {}
  ::selection::mojom::ActionPtr GetAction() const override {
    return ::selection::mojom::Action::NewInlineFulfillment(
        ::selection::mojom::InlineFulfillment::New("does_not_matter.js"));
  }

  // ::test::mojom::Echo:
  void EchoString(const std::string& input,
                  EchoStringCallback callback) override {
    std::move(callback).Run(input);
  }

  bool channel_bound() const { return receiver_.is_bound(); }

 private:
  void BindEcho(mojo::PendingAssociatedReceiver<::test::mojom::Echo> receiver) {
    receiver_.Bind(std::move(receiver));
  }

  std::u16string label_ = u"InlineSuggestion";
  mojo::AssociatedReceiver<::test::mojom::Echo> receiver_{this};
};

class FakeInlineSuggestionTool : public ::selection::SuggestionTool {
 public:
  explicit FakeInlineSuggestionTool(tabs::TabInterface* tab) {
    AddServerSuggestionsForTesting(
        tab, {{optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
               "InlineSuggestion"}});
  }
  ~FakeInlineSuggestionTool() override = default;

  ToolId GetToolId() const override {
    return optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME;
  }
  bool IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId) const override {
    return true;
  }

  std::unique_ptr<::selection::Suggestion> CreateSuggestion(
      const ::selection::PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) override {
    auto suggestion = std::make_unique<InlineSuggestion>();
    last_suggestion_ = suggestion.get();
    return suggestion;
  }

  InlineSuggestion* last_suggestion() { return last_suggestion_; }

 private:
  raw_ptr<InlineSuggestion> last_suggestion_ = nullptr;
};

::selection::mojom::ActionPtr GetActionFromRegion(
    SelectionOverlayController* controller,
    base::UnguessableToken* action_id) {
  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  handler->AdjustRegion(
      selection::SelectedRegion::New(
          base::UnguessableToken::Create(),
          selection::RegionShape::NewRect(gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f))),
      /*is_using_keyboard=*/false);

  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  listener.WaitForBatches(1);
  if (listener.actions().empty()) {
    return nullptr;
  }
  *action_id = listener.actions()[0]->id;
  return listener.actions()[0]->action.Clone();
}

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       HandoffDismissesOverlay) {
  // The panel stays closed: a page session started with the panel open is
  // handed to the panel and then outlives a hand-off.
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());

  auto* suggestion_service = ::selection::SuggestionService::From(tab);
  ASSERT_TRUE(suggestion_service);
  FakePromptSuggestionTool tool(tab);
  ScopedToolRegistration registration(suggestion_service, &tool);

  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  base::UnguessableToken action_id;
  ::selection::mojom::ActionPtr action =
      GetActionFromRegion(controller, &action_id);
  ASSERT_TRUE(action);
  EXPECT_TRUE(action->is_handoff());

  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->ExecuteSuggestedAction(action_id,
                               mojo::GenericPendingAssociatedReceiver());
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Selection.Outcome",
      ::selection::SelectionOutcome::kSpatialSelectionCompleted, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Suggestions.TotalShownCount", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Suggestions.GeminiInChromeShownCount", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Suggestions.AcceptedSuggestionType",
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME, 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Submission.Outcome",
      ::selection::SubmissionOutcome::kSuggestionAccepted, 1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       InlineFulfillmentBindsChannel) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());

  auto* suggestion_service = ::selection::SuggestionService::From(tab);
  ASSERT_TRUE(suggestion_service);
  FakeInlineSuggestionTool tool(tab);
  ScopedToolRegistration registration(suggestion_service, &tool);

  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  base::UnguessableToken action_id;
  ::selection::mojom::ActionPtr action =
      GetActionFromRegion(controller, &action_id);
  ASSERT_TRUE(action);
  ASSERT_TRUE(action->is_inline_fulfillment());
  EXPECT_EQ(action->get_inline_fulfillment()->resource_name,
            "does_not_matter.js");

  mojo::AssociatedRemote<::test::mojom::Echo> channel;
  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->ExecuteSuggestedAction(
          action_id, mojo::GenericPendingAssociatedReceiver(
                         channel.BindNewEndpointAndPassDedicatedReceiver()));
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);

  ASSERT_TRUE(tool.last_suggestion());
  EXPECT_TRUE(tool.last_suggestion()->channel_bound());

  // The endpoint name matched what the suggestion registered, so real calls
  // work.
  base::test::TestFuture<const std::string&> echoed;
  channel->EchoString("hello", echoed.GetCallback());
  EXPECT_EQ(echoed.Get(), "hello");
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       InlineFulfillmentRejectsMismatchedInterface) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());

  auto* suggestion_service = ::selection::SuggestionService::From(tab);
  ASSERT_TRUE(suggestion_service);
  FakeInlineSuggestionTool tool(tab);
  ScopedToolRegistration registration(suggestion_service, &tool);

  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  base::UnguessableToken action_id;
  ASSERT_TRUE(GetActionFromRegion(controller, &action_id));

  mojo::AssociatedRemote<::test::mojom::Echo> channel;
  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->ExecuteSuggestedAction(
          action_id,
          mojo::GenericPendingAssociatedReceiver(
              "test.mojom.NotEcho",
              channel.BindNewEndpointAndPassDedicatedReceiver().PassHandle()));
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Channel interface does not match.");

  ASSERT_TRUE(tool.last_suggestion());
  EXPECT_FALSE(tool.last_suggestion()->channel_bound());
}

namespace {

void Connect(ExplainSuggestion& suggestion,
             mojo::AssociatedRemote<selection::ExplainFulfillment>& remote) {
  suggestion.Execute(mojo::GenericPendingAssociatedReceiver(
      remote.BindNewEndpointAndPassDedicatedReceiver()));
}

}  // namespace

using ExplainSuggestionBrowserTest = SelectionOverlayBrowserTest;

IN_PROC_BROWSER_TEST_F(ExplainSuggestionBrowserTest, GetExplanation) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  static constexpr char kExpectedExplanation[] =
      "An explanation of your selection.";
  optimization_guide::proto::QuickAnswersResponse response_msg;
  response_msg.set_answer(kExpectedExplanation);
  optimization_guide::proto::Any any;
  any.set_value(response_msg.SerializeAsString());
  any.set_type_url(
      base::StrCat({"type.googleapis.com/", response_msg.GetTypeName()}));
  OptimizationGuideKeyedServiceFactory::GetForProfile(tab->GetProfile())
      ->AddExecutionResultForTesting(
          optimization_guide::ModelBasedCapabilityKey::kQuickAnswers,
          optimization_guide::OptimizationGuideModelExecutionResult(
              std::move(any), nullptr));
  tab->GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicQuickAnswersFreAccepted,
                                            true);

  ExplainSuggestion suggestion(*tab, /*request=*/{});
  mojo::AssociatedRemote<selection::ExplainFulfillment> remote;
  Connect(suggestion, remote);

  base::test::TestFuture<const std::string&> explanation;
  remote->GetExplanation(explanation.GetCallback());
  EXPECT_EQ(explanation.Get(), kExpectedExplanation);
}

namespace {

// Makes `search_url` the default search engine.
void SetTestDefaultSearchEngine(Profile* profile, const GURL& search_url) {
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);
  TemplateURLData data;
  data.SetShortName(u"Test");
  data.SetKeyword(u"test");
  data.SetURL(search_url.spec());
  template_url_service->SetUserSelectedDefaultSearchProvider(
      template_url_service->Add(std::make_unique<TemplateURL>(data)));
}

// Shows the overlay on `tab` and returns the overlay WebUI's main frame.
content::RenderFrameHost* ShowOverlay(tabs::TabInterface* tab) {
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  CHECK(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  EXPECT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));
  return controller->GetOverlayMainFrame();
}

}  // namespace

IN_PROC_BROWSER_TEST_F(ExplainSuggestionBrowserTest,
                       OpenTabForSearchUsesDefaultSearchEngine) {
  base::UserActionTester user_action_tester;
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  SetTestDefaultSearchEngine(tab->GetProfile(),
                             GetTestUrl("page.html?q={searchTerms}"));
  content::RenderFrameHost* overlay = ShowOverlay(tab);
  ASSERT_TRUE(overlay);

  ExplainSuggestion suggestion(*tab, /*request=*/{});
  mojo::AssociatedRemote<selection::ExplainFulfillment> remote;
  Connect(suggestion, remote);
  auto* tabs = GetTabListInterface();
  const int tab_count = tabs->GetTabCount();

  // Gives the overlay a user activation, like the click on the card.
  ASSERT_TRUE(content::ExecJs(overlay, "true"));
  remote->OpenTabForSearch("hello");
  remote.FlushForTesting();

  // The search opens in a new foreground tab.
  EXPECT_EQ(tabs->GetTabCount(), tab_count + 1);
  EXPECT_EQ(tabs->GetActiveTab()->GetContents()->GetVisibleURL(),
            GetTestUrl("page.html?q=hello"));
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.SearchLinkClicked"),
            1);
}

IN_PROC_BROWSER_TEST_F(ExplainSuggestionBrowserTest,
                       OpenTabForSearchNeedsUserActivation) {
  base::UserActionTester user_action_tester;
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  SetTestDefaultSearchEngine(tab->GetProfile(),
                             GetTestUrl("page.html?q={searchTerms}"));
  ASSERT_TRUE(ShowOverlay(tab));

  ExplainSuggestion suggestion(*tab, /*request=*/{});
  mojo::AssociatedRemote<selection::ExplainFulfillment> remote;
  Connect(suggestion, remote);
  auto* tabs = GetTabListInterface();
  const int tab_count = tabs->GetTabCount();

  remote->OpenTabForSearch("hello");
  remote.FlushForTesting();

  EXPECT_EQ(tabs->GetTabCount(), tab_count);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.SearchLinkClicked"),
            0);
}

IN_PROC_BROWSER_TEST_F(ExplainSuggestionBrowserTest,
                       AcceptingFreRecordsConsentAndUnblocksExplanation) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(ShowOverlay(tab));
  PrefService* prefs = tab->GetProfile()->GetPrefs();
  ASSERT_FALSE(prefs->GetBoolean(prefs::kGlicQuickAnswersFreAccepted));
  static constexpr char kExpectedExplanation[] = "An explanation.";
  optimization_guide::proto::QuickAnswersResponse response_msg;
  response_msg.set_answer(kExpectedExplanation);
  optimization_guide::proto::Any any;
  any.set_value(response_msg.SerializeAsString());
  any.set_type_url(
      base::StrCat({"type.googleapis.com/", response_msg.GetTypeName()}));
  OptimizationGuideKeyedServiceFactory::GetForProfile(tab->GetProfile())
      ->AddExecutionResultForTesting(
          optimization_guide::ModelBasedCapabilityKey::kQuickAnswers,
          optimization_guide::OptimizationGuideModelExecutionResult(
              std::move(any), nullptr));

  ExplainSuggestion suggestion(*tab, /*request=*/{});
  mojo::AssociatedRemote<selection::ExplainFulfillment> remote;
  Connect(suggestion, remote);

  // Until the FRE is accepted, the model isn't asked.
  base::test::TestFuture<const std::string&> explanation;
  remote->GetExplanation(explanation.GetCallback());
  EXPECT_EQ(explanation.Take(),
            l10n_util::GetStringUTF8(IDS_GLIC_ERROR_NOTICE));

  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                       kQuickAnswersFreDialogName);
  base::test::TestFuture<bool> consent;
  remote->RequestConsent(consent.GetCallback());
  views::Widget* dialog = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(dialog);
  EXPECT_EQ(dialog->widget_delegate()->GetModalType(),
            ui::mojom::ModalType::kWindow);
  EXPECT_FALSE(consent.IsReady());

  dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();
  EXPECT_TRUE(consent.Take());
  EXPECT_TRUE(prefs->GetBoolean(prefs::kGlicQuickAnswersFreAccepted));

  remote->GetExplanation(explanation.GetCallback());
  EXPECT_EQ(explanation.Take(), kExpectedExplanation);

  // Once accepted, consent is immediate.
  remote->RequestConsent(consent.GetCallback());
  EXPECT_TRUE(consent.Take());
}

IN_PROC_BROWSER_TEST_F(ExplainSuggestionBrowserTest, DecliningFreKeepsOverlay) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(ShowOverlay(tab));
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());

  ExplainSuggestion suggestion(*tab, /*request=*/{});
  mojo::AssociatedRemote<selection::ExplainFulfillment> remote;
  Connect(suggestion, remote);

  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                       kQuickAnswersFreDialogName);
  base::test::TestFuture<bool> consent;
  remote->RequestConsent(consent.GetCallback());
  views::Widget* dialog = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(dialog);

  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
  EXPECT_FALSE(consent.Take());
  EXPECT_FALSE(tab->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kGlicQuickAnswersFreAccepted));
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
}

IN_PROC_BROWSER_TEST_F(ExplainSuggestionBrowserTest, AskGeminiOpensGlic) {
  base::UserActionTester user_action_tester;
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(ShowOverlay(tab));
  ExplainSuggestion suggestion(*tab, /*request=*/{});
  mojo::AssociatedRemote<selection::ExplainFulfillment> remote;
  Connect(suggestion, remote);

  remote->AskGemini();
  EXPECT_TRUE(WaitForGlicOpen(tab).has_value());
  EXPECT_EQ(SelectionOverlayController::FromTabWebContents(tab->GetContents())
                ->state(),
            SelectionOverlayController::State::kOff);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "SmartSelection.QuickAnswers.CardAskGeminiClicked"),
            1);
}

class SelectionOverlayDogfoodFeedbackBrowserTest
    : public SelectionOverlayBrowserTest {
 public:
  SelectionOverlayDogfoodFeedbackBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kGlicSelectionOverlayDogfoodFeedback,
        {{features::kGlicSelectionOverlayDogfoodFeedbackUrl.name,
          "https://example.com/feedback"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SelectionOverlayDogfoodFeedbackBrowserTest,
                       OpenDogfoodFeedbackOpensUrlInNewTab) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  DownloadPrefs::FromBrowserContext(tab->GetProfile())
      ->SetDownloadPath(temp_dir.GetPath());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  auto* tabs = GetTabListInterface();
  const int initial_tab_count = tabs->GetTabCount();

  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->OpenDogfoodFeedback();

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  ASSERT_OK(RunUntilEqual([&]() { return tabs->GetTabCount(); },
                          initial_tab_count + 1,
                          "Timeout waiting for feedback tab to open"));
  EXPECT_EQ(tabs->GetActiveTab()->GetContents()->GetVisibleURL(),
            GURL("https://example.com/feedback"));
  EXPECT_TRUE(base::PathExists(
      temp_dir.GetPath().AppendASCII("smart_selection_feedback.zip")));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest,
                       OpenDogfoodFeedbackIgnoredWhenDisabled) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));

  auto* tabs = GetTabListInterface();
  const int initial_tab_count = tabs->GetTabCount();

  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->OpenDogfoodFeedback();

  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
  EXPECT_EQ(tabs->GetTabCount(), initial_tab_count);
}

// Backgrounding the tab while the overlay WebUI is starting must not crash
// when the WebUI binds, and the overlay initialized in the background (with its
// blur) must show again when the tab comes back.
IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest,
                       BackgroundedWhileStartingWebUI) {
  tabs::TabInterface* other_tab = CreateAndActivateTab(GetSimpleTestUrl());
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);

  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual([&]() { return controller->state(); },
                          SelectionOverlayController::State::kStartingWebUI,
                          "Timeout waiting for kStartingWebUI"));

  // The WebUI binds and initializes while the tab is in the background.
  GetTabListInterface()->ActivateTab(other_tab->GetHandle());
  ASSERT_OK(RunUntilEqual([&]() { return controller->state(); },
                          SelectionOverlayController::State::kBackground,
                          "Timeout waiting for kBackground"));
  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->backgrounded_state_for_testing(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for the overlay to initialize in the background"));

  GetTabListInterface()->ActivateTab(tab->GetHandle());
  ASSERT_OK(RunUntilEqual([&]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timeout waiting for kOverlay"));
  ASSERT_TRUE(controller->GetOverlayViewForTesting());
  EXPECT_TRUE(controller->GetOverlayViewForTesting()->GetVisible());
  EXPECT_TRUE(controller->GetLensOverlayBlurLayerDelegateForTesting());
}

// The page handler factory serves one request per page; another request is a
// bad message instead of a second binding.
IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest,
                       SecondCreatePageHandlerIsBadMessage) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timeout waiting for kOverlay"));
  auto* untrusted_ui = controller->GetOverlayWebViewForTesting()
                           ->GetWebContents()
                           ->GetWebUI()
                           ->GetController()
                           ->GetAs<SelectionOverlayUntrustedUI>();
  ASSERT_TRUE(untrusted_ui);

  mojo::Remote<selection::SelectionOverlayPageHandlerFactory> factory;
  untrusted_ui->BindInterface(factory.BindNewPipeAndPassReceiver());
  mojo::Remote<selection::SelectionOverlayPageHandler> handler;
  mojo::PendingReceiver<selection::SelectionOverlayPage> page;
  mojo::test::BadMessageObserver bad_message_observer;
  factory->CreatePageHandler(handler.BindNewPipeAndPassReceiver(),
                             page.InitWithNewPipeAndPassRemote());
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "CreatePageHandler called more than once");
}

// A handler request that can't bind and isn't from the prewarmed overlay is a
// bad message instead of being held. Reloading the overlay mid-session makes a
// new page ask for a handler while the session can't take it.
IN_PROC_BROWSER_TEST_F(SelectionOverlayBrowserTest,
                       UnexpectedCreatePageHandlerIsBadMessage) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->Show(/*options=*/nullptr,
                   ::selection::EntryPoint::kKeyboardShortcut);
  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timeout waiting for kOverlay"));

  content::WebContents* overlay_contents =
      controller->GetOverlayWebViewForTesting()->GetWebContents();
  content::RenderProcessHostBadMojoMessageWaiter bad_message_waiter(
      overlay_contents->GetPrimaryMainFrame()->GetProcess());
  overlay_contents->GetController().Reload(content::ReloadType::NORMAL,
                                           /*check_for_repost=*/false);
  EXPECT_EQ(bad_message_waiter.Wait(),
            "Received bad user message: CreatePageHandler called when the "
            "overlay cannot bind");
}

class SelectionOverlayPrewarmBrowserTest : public GlicBrowserTest {
 public:
  SelectionOverlayPrewarmBrowserTest() {
    scoped_feature_list_.InitFromCommandLine(
        "GlicCaptureRegion,GlicSelectionOverlayPrompt,"
        "StaticSelectionSuggestions,GlicSelectionOverlayHoverPrewarm",
        "");
  }

 protected:
  // Prewarms the overlay and returns its WebContents, caught as it is created.
  base::WeakPtr<content::WebContents> Prewarm(
      SelectionOverlayController* controller,
      const selection::InteractionOptionsPtr& options) {
    base::WeakPtr<content::WebContents> prewarmed;
    base::CallbackListSubscription subscription =
        content::RegisterWebContentsCreationCallback(base::BindLambdaForTesting(
            [&prewarmed](content::WebContents* contents) {
              prewarmed = contents->GetWeakPtr();
            }));
    controller->MaybePrewarmOverlay(options.Clone());
    return prewarmed;
  }

  // Prewarms the overlay and waits until its page is loaded.
  base::WeakPtr<content::WebContents> PrewarmAndWait(
      SelectionOverlayController* controller,
      const selection::InteractionOptionsPtr& options) {
    base::WeakPtr<content::WebContents> contents = Prewarm(controller, options);
    if (!contents || !content::WaitForLoadStop(contents.get())) {
      return nullptr;
    }
    return contents;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SelectionOverlayPrewarmBrowserTest,
                       AdoptsPrewarmedOverlayAndCancelsOnTabSwitch) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  auto options = selection::InteractionOptions::New(
      /*hide_handles=*/true, /*skip_intro_animation=*/true);

  // Switching tabs while idle drops the unused prewarm.
  controller->MaybePrewarmOverlay(options.Clone());
  ASSERT_TRUE(controller->GetPrewarmInteractionOptions());
  CreateAndActivateTab(GetSimpleTestUrl());
  EXPECT_FALSE(controller->GetPrewarmInteractionOptions());

  GetTabListInterface()->ActivateTab(tab->GetHandle());
  auto* eligibility_helper = tabs::PageContextEligibilityHelper::From(tab);
  ASSERT_TRUE(eligibility_helper);
  ASSERT_TRUE(base::test::RunUntil([eligibility_helper]() {
    return eligibility_helper->IsPageContextEligible() ==
           optimization_guide::PageContextEligibilityStatus::kEligible;
  }));
  base::WeakPtr<content::WebContents> prewarmed =
      PrewarmAndWait(controller, options);
  ASSERT_TRUE(prewarmed);
  // The prewarmed page's handler request waits for a session.
  auto* untrusted_ui = prewarmed->GetWebUI()
                           ->GetController()
                           ->GetAs<SelectionOverlayUntrustedUI>();
  ASSERT_TRUE(untrusted_ui);
  ASSERT_TRUE(base::test::RunUntil([untrusted_ui]() {
    return untrusted_ui->HasPendingPageHandlerForTesting();
  }));

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter rendered_waiter(
      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.Ready");
  gfx::Rect bounds = tab->GetContents()->GetViewBounds();
  bounds.Inset(20);
  controller->ShowWithSelection(tab->GetContents()->GetPrimaryMainFrame(),
                                bounds, std::move(options),
                                ::selection::EntryPoint::kInlineCue);
  // The session shows the prewarmed WebContents instead of a new one.
  EXPECT_FALSE(controller->GetPrewarmInteractionOptions());
  ASSERT_TRUE(prewarmed);
  ASSERT_EQ(controller->GetOverlayWebViewForTesting()->GetWebContents(),
            prewarmed.get());

  // Like the adopted page, ask for suggestions before the redacted screenshot
  // is here. They must wait for it instead of being requested early.
  TestSuggestedActionsListener listener;
  controller->GetSuggestedActionsForTesting(listener.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&listener]() { return !listener.actions().empty(); }));
  EXPECT_EQ(listener.actions()[0]->title, "Ask Gemini");

  // The adopted page binds its waiting handler and the overlay initializes.
  ASSERT_OK(
      RunUntilEqual([controller]() { return controller->state(); },
                    SelectionOverlayController::State::kOverlay,
                    "Timeout waiting for adopted overlay to reach kOverlay"));
  EXPECT_FALSE(untrusted_ui->HasPendingPageHandlerForTesting());
  EXPECT_TRUE(controller->GetOverlayViewForTesting()->GetVisible());
  rendered_waiter.Wait();
  histogram_tester.ExpectTotalCount(
      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.Ready", 1);
  histogram_tester.ExpectTotalCount(
      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.NotReady", 0);
}

// The adopted page can bind while its tab is in the background; the overlay
// must show when the tab comes back.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPrewarmBrowserTest,
                       ShowsAdoptedOverlayAfterTabSwitch) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  auto options = selection::InteractionOptions::New(
      /*hide_handles=*/true, /*skip_intro_animation=*/true);
  base::WeakPtr<content::WebContents> prewarmed =
      PrewarmAndWait(controller, options);
  ASSERT_TRUE(prewarmed);

  base::HistogramTester histogram_tester;
  gfx::Rect bounds = tab->GetContents()->GetViewBounds();
  bounds.Inset(20);
  controller->ShowWithSelection(tab->GetContents()->GetPrimaryMainFrame(),
                                bounds, std::move(options),
                                ::selection::EntryPoint::kInlineCue);
  ASSERT_EQ(controller->GetOverlayWebViewForTesting()->GetWebContents(),
            prewarmed.get());

  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_EQ(controller->state(),
            SelectionOverlayController::State::kBackground);

  GetTabListInterface()->ActivateTab(tab->GetHandle());
  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timeout waiting for overlay to return to kOverlay"));
  EXPECT_TRUE(controller->GetOverlayViewForTesting()->GetVisible());
  // Initialization that landed while backgrounded still set up the blur.
  EXPECT_TRUE(controller->GetLensOverlayBlurLayerDelegateForTesting());
  // The tab switch dropped the click time, so the render records no latency.
  static_cast<selection::SelectionOverlayPageHandler*>(controller)
      ->NotifyOverlayRendered();
  EXPECT_TRUE(histogram_tester
                  .GetTotalCountsForPrefix(
                      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.")
                  .empty());
}

// Esc closes an adopted overlay that is shown while the screenshot is still
// being captured.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPrewarmBrowserTest,
                       EscClosesAdoptedOverlayWhileStarting) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  auto options = selection::InteractionOptions::New(
      /*hide_handles=*/true, /*skip_intro_animation=*/true);
  base::WeakPtr<content::WebContents> prewarmed =
      PrewarmAndWait(controller, options);
  ASSERT_TRUE(prewarmed);
  std::optional<SelectionOverlayController::CloseReason> close_reason;
  base::CallbackListSubscription closed_subscription =
      controller->RegisterOverlayClosedCallback(base::BindLambdaForTesting(
          [&close_reason](SelectionOverlayController::CloseReason reason) {
            close_reason = reason;
          }));

  gfx::Rect bounds = tab->GetContents()->GetViewBounds();
  bounds.Inset(20);
  controller->ShowWithSelection(tab->GetContents()->GetPrimaryMainFrame(),
                                bounds, std::move(options),
                                ::selection::EntryPoint::kInlineCue);
  ASSERT_EQ(controller->state(),
            SelectionOverlayController::State::kStartingWebUI);

  // The overlay handles Esc before its renderer sees the key.
  input::NativeWebKeyboardEvent escape(blink::WebInputEvent::Type::kRawKeyDown,
                                       blink::WebInputEvent::kNoModifiers,
                                       base::TimeTicks::Now());
  escape.windows_key_code = ui::VKEY_ESCAPE;
  EXPECT_EQ(
      prewarmed->GetDelegate()->PreHandleKeyboardEvent(prewarmed.get(), escape),
      content::KeyboardEventProcessingResult::HANDLED);
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  EXPECT_EQ(close_reason,
            SelectionOverlayController::CloseReason::kEscapeKeyPress);
}

// Closing drops an unused prewarm too, e.g. when the session fails to start.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPrewarmBrowserTest, CloseDropsPrewarm) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  controller->MaybePrewarmOverlay(selection::InteractionOptions::New(
      /*hide_handles=*/true, /*skip_intro_animation=*/true));
  ASSERT_TRUE(controller->GetPrewarmInteractionOptions());

  controller->Close();
  EXPECT_FALSE(controller->GetPrewarmInteractionOptions());
}

// A prewarm for other interaction options is dropped, and the session loads a
// new overlay instead.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPrewarmBrowserTest,
                       DropsPrewarmWithOtherOptions) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  base::WeakPtr<content::WebContents> prewarmed = PrewarmAndWait(
      controller, selection::InteractionOptions::New(
                      /*hide_handles=*/true, /*skip_intro_animation=*/true));
  ASSERT_TRUE(prewarmed);

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter rendered_waiter(
      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.NotReady");
  gfx::Rect bounds = tab->GetContents()->GetViewBounds();
  bounds.Inset(20);
  controller->ShowWithSelection(
      tab->GetContents()->GetPrimaryMainFrame(), bounds,
      selection::InteractionOptions::New(/*hide_handles=*/false,
                                         /*skip_intro_animation=*/true),
      ::selection::EntryPoint::kInlineCue);
  EXPECT_FALSE(prewarmed);
  EXPECT_FALSE(controller->GetPrewarmInteractionOptions());

  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timeout waiting for overlay to reach kOverlay"));
  EXPECT_TRUE(controller->GetOverlayWebViewForTesting()->GetWebContents());
  // A dropped prewarm means the overlay was not ready at click time.
  rendered_waiter.Wait();
  histogram_tester.ExpectTotalCount(
      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.NotReady", 1);
  histogram_tester.ExpectTotalCount(
      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.Ready", 0);
}

// A prewarm adopted before its page loads binds the page's handler as soon as
// it asks, without holding it.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPrewarmBrowserTest,
                       AdoptsPrewarmBeforeItsPageBinds) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  auto options = selection::InteractionOptions::New(
      /*hide_handles=*/true, /*skip_intro_animation=*/true);
  base::WeakPtr<content::WebContents> prewarmed = Prewarm(controller, options);
  ASSERT_TRUE(prewarmed);
  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter rendered_waiter(
      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.NotReady");

  // In the same task, so the page can't have asked for its handler yet.
  gfx::Rect bounds = tab->GetContents()->GetViewBounds();
  bounds.Inset(20);
  controller->ShowWithSelection(tab->GetContents()->GetPrimaryMainFrame(),
                                bounds, std::move(options),
                                ::selection::EntryPoint::kInlineCue);
  ASSERT_TRUE(prewarmed);
  ASSERT_EQ(controller->GetOverlayWebViewForTesting()->GetWebContents(),
            prewarmed.get());

  ASSERT_OK(
      RunUntilEqual([controller]() { return controller->state(); },
                    SelectionOverlayController::State::kOverlay,
                    "Timeout waiting for adopted overlay to reach kOverlay"));
  auto* untrusted_ui = prewarmed->GetWebUI()
                           ->GetController()
                           ->GetAs<SelectionOverlayUntrustedUI>();
  ASSERT_TRUE(untrusted_ui);
  EXPECT_FALSE(untrusted_ui->HasPendingPageHandlerForTesting());
  // Adopted while still loading, so the overlay was not ready at click time.
  rendered_waiter.Wait();
  histogram_tester.ExpectTotalCount(
      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.NotReady", 1);
  histogram_tester.ExpectTotalCount(
      "SmartSelection.InlineCue.ClickToOverlayRenderedTime.Ready", 0);
}

namespace {

[[nodiscard]] testing::AssertionResult ExpectToolbarInvokePreselectsText(
    tabs::TabInterface& tab) {
  content::WebContents* web_contents = tab.GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  CHECK(controller);
  auto* selection_observer = GlicSelectionObserver::From(&tab);
  if (!selection_observer) {
    return testing::AssertionFailure() << "GlicSelectionObserver missing";
  }
  web_contents->Focus();
  if (!SelectAllAndWaitForBounds(web_contents)) {
    return testing::AssertionFailure() << "SelectAllAndWaitForBounds failed";
  }
  if (!base::test::RunUntil([selection_observer]() {
        return selection_observer->GetCurrentSelectionBounds().has_value();
      })) {
    return testing::AssertionFailure()
           << "Timeout waiting for GlicSelectionObserver selection bounds";
  }

  InvokeSelectionOverlay(tab, ::selection::EntryPoint::kToolbarButton);

  if (auto result =
          RunUntilEqual([controller]() { return controller->state(); },
                        SelectionOverlayController::State::kOverlay,
                        "Timeout waiting for overlay to reach kOverlay");
      !result.has_value()) {
    return testing::AssertionFailure() << result.error();
  }
  const size_t region_count = controller->GetSelectedRegionCount();
  controller->Close();
  if (region_count != 1u) {
    return testing::AssertionFailure()
           << "Expected 1 pre-selected region, got " << region_count;
  }
  return testing::AssertionSuccess();
}

}  // namespace

// With the panel closed, the toolbar entry point opens the overlay directly
// and pre-selects the current text selection.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       InvokeSelectionOverlayPreselectsTextSelection) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(ExpectToolbarInvokePreselectsText(*tab));

  EXPECT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));
  histogram_tester.ExpectUniqueSample("SmartSelection.Invocation.ByEntryPoint",
                                      ::selection::EntryPoint::kToolbarButton,
                                      1);
  histogram_tester.ExpectTotalCount("Glic.Invoke.InvocationSource", 0);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       InvokeSelectionOverlayPreselectsSkippedTextSelections) {
  auto verify_preselects = [this](const char* setup_js,
                                  std::u16string_view expected_text,
                                  bool expect_editable) {
    tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
    content::WebContents* web_contents = tab->GetContents();
    auto* controller =
        SelectionOverlayController::FromTabWebContents(web_contents);
    ASSERT_TRUE(controller);
    auto* selection_observer = GlicSelectionObserver::From(tab);
    ASSERT_TRUE(selection_observer);

    web_contents->Focus();
    ASSERT_TRUE(content::ExecJs(web_contents, setup_js));
    if (expect_editable) {
      ASSERT_TRUE(base::test::RunUntil([web_contents]() {
        return web_contents->IsFocusedElementEditable();
      }));
    }
    ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
    ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
      return selection_observer->GetCurrentSelectionBounds().has_value();
    }));
    EXPECT_FALSE(selection_observer->IsSelectionEligibleForDisplay());
    EXPECT_EQ(selection_observer->GetSelectedText(), expected_text);
    ASSERT_TRUE(::selection::PageSelection::From(tab));
    EXPECT_TRUE(::selection::PageSelection::From(tab)->GetText().empty());

    RecordingPromptEndpoint& endpoint = InstallRecordingEndpoint(*controller);

    InvokeSelectionOverlay(*tab, ::selection::EntryPoint::kToolbarButton);
    ASSERT_TRUE(base::test::RunUntil([controller]() {
      return controller->state() ==
                 SelectionOverlayController::State::kOverlay &&
             controller->HasPageContextForTesting();
    }));
    EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);
    EXPECT_EQ(::selection::PageSelection::From(tab)->GetText(), expected_text);
    EXPECT_FALSE(selection_observer->IsSelectionEligibleForDisplay());

    static_cast<selection::SelectionOverlayPageHandler*>(controller)
        ->SubmitPrompt("Explain");
    EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
    EXPECT_EQ(endpoint.submit_count, 1);
    ASSERT_TRUE(endpoint.last_aoi.has_value());
    EXPECT_TRUE(endpoint.last_aoi->is_text_selection);
    // Submitting hands the text to the sender like a normal selection.
    EXPECT_EQ(::selection::PageSelection::From(tab)->GetText(), expected_text);
  };

  ASSERT_NO_FATAL_FAILURE(verify_preselects(
      R"js(document.body.innerHTML = '<p>' + 'a'.repeat(1200) + '</p>';)js",
      ElideSelectedText(std::u16string(1200, 'a')), /*expect_editable=*/false));
  ASSERT_NO_FATAL_FAILURE(
      verify_preselects(R"js(document.body.innerHTML = '<p>ab</p>';)js", u"ab",
                        /*expect_editable=*/false));
  ASSERT_NO_FATAL_FAILURE(verify_preselects(R"js(
    document.body.innerHTML = '';
    const input = document.createElement('input');
    input.value = 'pressure';
    document.body.appendChild(input);
    input.focus();
  )js",
                                            u"pressure",
                                            /*expect_editable=*/true));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       InvokeSelectionOverlayExcludesPasswordSelection) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  // Start with a normal selection so selecting the password input must actively
  // clear observer state.
  web_contents->Focus();
  ASSERT_TRUE(content::ExecJs(
      web_contents, R"js(document.body.innerHTML = '<p>initial text</p>';)js"));
  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
    return selection_observer->GetSelectedText() == u"initial text" &&
           selection_observer->GetCurrentSelectionBounds().has_value();
  }));

  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    const input = document.createElement('input');
    input.type = 'password';
    input.value = 'secret';
    document.body.appendChild(input);
    input.focus();
  )js"));
  ASSERT_TRUE(base::test::RunUntil([web_contents]() {
    return web_contents->IsFocusedElementEditable() &&
           !web_contents
                ->GetTextSelectionBounds(web_contents->GetPrimaryMainFrame())
                .has_value();
  }));
  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([web_contents, selection_observer]() {
    content::RenderFrameHost* frame = web_contents->GetFocusedFrame();
    return frame && frame->GetView() &&
           selection_observer->GetSelectedText().empty() &&
           !selection_observer->GetCurrentSelectionBounds().has_value() &&
           frame->GetView()->GetSelectedText().empty();
  }));

  InvokeSelectionOverlay(*tab, ::selection::EntryPoint::kToolbarButton);
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOverlay;
  }));
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
  controller->Close();
}

IN_PROC_BROWSER_TEST_F(
    SelectionOverlayPromptBrowserTest,
    InvokeSelectionOverlayExcludesRetroactivelyMaskedSelection) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  web_contents->Focus();
  ASSERT_TRUE(content::ExecJs(web_contents, R"js(
    const input = document.createElement('input');
    input.value = 'sensitive';
    document.body.appendChild(input);
    input.focus();
  )js"));
  ASSERT_TRUE(base::test::RunUntil(
      [web_contents]() { return web_contents->IsFocusedElementEditable(); }));
  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([web_contents, selection_observer]() {
    content::RenderFrameHost* frame = web_contents->GetFocusedFrame();
    return frame && frame->GetView() &&
           frame->GetView()->GetSelectedText() == u"sensitive" &&
           selection_observer->GetSelectedText() == u"sensitive" &&
           selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  EXPECT_FALSE(selection_observer->IsSelectionEligibleForDisplay());
  ASSERT_TRUE(::selection::PageSelection::From(tab));
  EXPECT_TRUE(::selection::PageSelection::From(tab)->GetText().empty());

  // Retroactively mark the focused view password-like so `TextInputManager`
  // masks the selection without firing
  // `WebContentsObserver::OnTextSelectionChanged()`.
  content::RenderFrameHost* frame = web_contents->GetFocusedFrame();
  ASSERT_TRUE(frame);
  content::RenderWidgetHostView* view = frame->GetView();
  ASSERT_TRUE(view);
  content::TextInputStateSender sender(view);
  sender.SetType(ui::TEXT_INPUT_TYPE_PASSWORD);
  sender.Send();

  EXPECT_TRUE(view->GetSelectedText().empty());
  EXPECT_EQ(selection_observer->GetSelectedText(), u"sensitive");
  EXPECT_TRUE(selection_observer->GetCurrentSelectionBounds().has_value());
  EXPECT_TRUE(::selection::PageSelection::From(tab)->GetText().empty());

  InvokeSelectionOverlay(*tab, ::selection::EntryPoint::kToolbarButton);
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
  EXPECT_TRUE(::selection::PageSelection::From(tab)->GetText().empty());
  ASSERT_TRUE(base::test::RunUntil([controller]() {
    return controller->state() == SelectionOverlayController::State::kOverlay;
  }));
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
  EXPECT_TRUE(::selection::PageSelection::From(tab)->GetText().empty());
  controller->Close();
}

// Discarding and reloading a tab preserves text pre-selection.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       InvokeSelectionOverlayPreselectsTextAfterTabDiscard) {
  auto focused_tab_strip_model_override =
      resource_coordinator::GetTabLifecycleUnitSource()
          ->SetFocusedTabStripModelForTesting(GetBrowser()->GetTabStripModel());
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  CreateAndActivateTab(GetSimpleTestUrl());

  ASSERT_TRUE(GetTabListInterface()->DiscardTab(tab->GetHandle()));
  content::TestNavigationObserver nav_observer(tab->GetContents());
  GetTabListInterface()->ActivateTab(tab->GetHandle());
  nav_observer.Wait();

  ASSERT_TRUE(ExpectToolbarInvokePreselectsText(*tab));
}

// Tabs opened before Glic is enabled still pre-select text once enabled.
IN_PROC_BROWSER_TEST_F(
    SelectionOverlayPromptBrowserTest,
    InvokeSelectionOverlayPreselectsTextWhenEnabledAfterTabCreation) {
  GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  ASSERT_FALSE(GlicEnabling::IsEnabledForProfile(GetProfile()));

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  EXPECT_EQ(GlicSelectionObserver::From(tab), nullptr);
  EXPECT_EQ(::selection::PageSelection::From(tab), nullptr);

  GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  ASSERT_TRUE(GlicEnabling::IsEnabledForProfile(GetProfile()));
  EXPECT_NE(::selection::PageSelection::From(tab), nullptr);

  ASSERT_TRUE(ExpectToolbarInvokePreselectsText(*tab));

  GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_EQ(GlicSelectionObserver::From(tab), nullptr);
  EXPECT_EQ(::selection::PageSelection::From(tab), nullptr);
}

// Discarding a tab while Glic is disabled still pre-selects text once enabled.
IN_PROC_BROWSER_TEST_F(
    SelectionOverlayPromptBrowserTest,
    InvokeSelectionOverlayPreselectsTextWhenDiscardedWhileDisabledThenEnabled) {
  auto focused_tab_strip_model_override =
      resource_coordinator::GetTabLifecycleUnitSource()
          ->SetFocusedTabStripModelForTesting(GetBrowser()->GetTabStripModel());
  GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  ASSERT_FALSE(GlicEnabling::IsEnabledForProfile(GetProfile()));

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  CreateAndActivateTab(GetSimpleTestUrl());

  ASSERT_TRUE(GetTabListInterface()->DiscardTab(tab->GetHandle()));
  content::TestNavigationObserver nav_observer(tab->GetContents());
  GetTabListInterface()->ActivateTab(tab->GetHandle());
  nav_observer.Wait();
  EXPECT_EQ(GlicSelectionObserver::From(tab), nullptr);
  EXPECT_EQ(::selection::PageSelection::From(tab), nullptr);

  GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  ASSERT_TRUE(GlicEnabling::IsEnabledForProfile(GetProfile()));
  EXPECT_NE(::selection::PageSelection::From(tab), nullptr);

  ASSERT_TRUE(ExpectToolbarInvokePreselectsText(*tab));
}

// With the panel open, the toolbar entry point hands the capture to the panel
// instead of opening the overlay itself.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       InvokeSelectionOverlayHandsOffToOpenPanel) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());
  ASSERT_TRUE(GlicSidePanelCoordinator::IsShowing(tab));

  base::HistogramTester histogram_tester;
  InvokeSelectionOverlay(*tab, ::selection::EntryPoint::kToolbarButton);

  histogram_tester.ExpectUniqueSample(
      "Glic.Invoke.InvocationSource",
      mojom::InvocationSource::kCaptureRegionHotkey, 1);
  EXPECT_TRUE(GlicSidePanelCoordinator::IsShowing(tab));
}

class SelectionOverlayShakeTriggerBrowserTest
    : public SelectionOverlayPromptBrowserTest {
 public:
  SelectionOverlayShakeTriggerBrowserTest() {
    shake_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicShakeTrigger, {{"only_on_side_panel", "false"}}}}, {});
  }
  ~SelectionOverlayShakeTriggerBrowserTest() override = default;

  void SetUpOnMainThread() override {
    SelectionOverlayPromptBrowserTest::SetUpOnMainThread();
    GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicShakeTriggerEnabled, true);
  }

 protected:
  void SimulateCursorWiggle(content::WebContents* web_contents) {
    content::WaitForHitTestData(web_contents->GetPrimaryMainFrame());
    for (int i = 0; i < 6; ++i) {
      content::SimulateMouseEvent(web_contents,
                                  blink::WebInputEvent::Type::kMouseMove,
                                  gfx::Point(i % 2 == 0 ? 10 : 50, 10));
    }
  }

 private:
  base::test::ScopedFeatureList shake_feature_list_;
};

// Wiggling the cursor when the side panel is closed opens the selection overlay
// directly without opening the Glic side panel.
IN_PROC_BROWSER_TEST_F(SelectionOverlayShakeTriggerBrowserTest,
                       ShakeOpensOverlayWithoutSidePanelWhenClosed) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  ASSERT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));
  ASSERT_FALSE(coordinator().IsAnyPanelShowing());

  base::HistogramTester histogram_tester;
  SimulateCursorWiggle(web_contents);

  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timeout waiting for overlay to reach kOverlay"));
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
  EXPECT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  histogram_tester.ExpectUniqueSample("SmartSelection.Invocation.ByEntryPoint",
                                      ::selection::EntryPoint::kCursorWiggle,
                                      1);
  histogram_tester.ExpectTotalCount("Glic.Invoke.InvocationSource", 0);

  controller->Close();
}

// Wiggling the cursor with an active text selection when the side panel is
// closed pre-selects the text in the overlay without opening the side panel.
IN_PROC_BROWSER_TEST_F(SelectionOverlayShakeTriggerBrowserTest,
                       ShakePreselectsTextSelectionWithoutSidePanelWhenClosed) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);
  ASSERT_TRUE(SelectAllAndWaitForBounds(web_contents));
  ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  ASSERT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));

  base::HistogramTester histogram_tester;
  SimulateCursorWiggle(web_contents);

  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timeout waiting for overlay to reach kOverlay"));
  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);
  EXPECT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  histogram_tester.ExpectUniqueSample("SmartSelection.Invocation.ByEntryPoint",
                                      ::selection::EntryPoint::kCursorWiggle,
                                      1);
  histogram_tester.ExpectTotalCount("Glic.Invoke.InvocationSource", 0);

  controller->Close();
}

// Wiggling the cursor when the side panel is already open hands the capture
// session to the open side panel.
IN_PROC_BROWSER_TEST_F(SelectionOverlayShakeTriggerBrowserTest,
                       ShakeInvokesGlicWhenSidePanelOpen) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());
  ASSERT_TRUE(GlicSidePanelCoordinator::IsShowing(tab));

  base::HistogramTester histogram_tester;
  SimulateCursorWiggle(tab->GetContents());

  ASSERT_TRUE(base::test::RunUntil([&histogram_tester]() {
    return histogram_tester.GetBucketCount(
               "Glic.Invoke.InvocationSource",
               mojom::InvocationSource::kCaptureRegionHotkey) == 1;
  }));
  EXPECT_TRUE(GlicSidePanelCoordinator::IsShowing(tab));
}

// The toolbar button is pinned by default, highlighted only while the active
// tab's overlay is showing (including split views), and closes it when clicked.
IN_PROC_BROWSER_TEST_F(SelectionOverlayPromptBrowserTest,
                       ToolbarActionPinnedAndToggles) {
  tabs::TabInterface* other_tab = CreateAndActivateTab(GetSimpleTestUrl());
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  TabStripModel* const tab_strip_model =
      tab->GetBrowserWindowInterface()->GetTabStripModel();
  const int other_index = tab_strip_model->GetIndexOfTab(other_tab);
  tab_strip_model->AddToNewSplit(
      {other_index}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  actions::ActionItem* const action = actions::ActionManager::Get().FindAction(
      kActionGlicSmartSelectionToolbar,
      BrowserActions::From(tab->GetBrowserWindowInterface())
          ->root_action_item());
  ASSERT_TRUE(action);
  PinnedToolbarActions* const pinned_actions =
      BrowserWindow::FromBrowser(tab->GetBrowserWindowInterface())
          ->GetPinnedToolbarActions();
  ASSERT_TRUE(pinned_actions);
  EXPECT_TRUE(pinned_actions->IsActionPinned(kActionGlicSmartSelectionToolbar));

  action->InvokeAction();
  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timeout waiting for overlay to reach kOverlay"));
  EXPECT_TRUE(
      pinned_actions->IsActionHighlighted(kActionGlicSmartSelectionToolbar));

  // Focusing the other split pane leaves the overlay visible, but clears the
  // window button highlight until focus returns to the overlay's pane.
  tab_strip_model->ActivateTabAt(tab_strip_model->GetIndexOfTab(other_tab));
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
  EXPECT_FALSE(
      pinned_actions->IsActionHighlighted(kActionGlicSmartSelectionToolbar));

  tab_strip_model->ActivateTabAt(tab_strip_model->GetIndexOfTab(tab));
  EXPECT_TRUE(
      pinned_actions->IsActionHighlighted(kActionGlicSmartSelectionToolbar));

  action->InvokeAction();
  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOff,
                          "Timeout waiting for overlay to close"));
  EXPECT_FALSE(
      pinned_actions->IsActionHighlighted(kActionGlicSmartSelectionToolbar));
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_TRUE(action->GetVisible());
  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(tab->GetProfile()));
  EXPECT_FALSE(action->GetVisible());
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

class SelectionOverlayVoiceInputBrowserTest : public GlicBrowserTest {
 public:
  SelectionOverlayVoiceInputBrowserTest()
      : dictation_feature_list_(dictation::CreateEnablingFeatureList()) {
    selection_feature_list_.InitWithFeatures(
        {::features::kGlicCaptureRegion,
         ::features::kGlicSelectionOverlayPromptBox},
        {});
  }
  ~SelectionOverlayVoiceInputBrowserTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        extensions::switches::kAllowlistedExtensionID,
        std::string(dictation::kDictationTestExtensionId));
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    GetProfile()->GetPrefs()->SetBoolean(
        ::prefs::kPrefDictationOnboardingCompleted, true);
    if (auto* service = dictation::DictationKeyedService::Get(GetProfile())) {
      service->SetReviewingPageStatusEnabledForTesting(false);
      fake_global_listener_ =
          std::make_unique<dictation::ScopedFakeGlobalAcceleratorListener>(
              *service);
      service->DidInstallConnector();
    }
    dictation::LoadTestExtensionInManualMode(GetProfile());
  }

  void TearDownOnMainThread() override {
    prompt_endpoint_ = nullptr;
    fake_global_listener_.reset();
    GlicBrowserTest::TearDownOnMainThread();
  }

 protected:
  RecordingPromptEndpoint* prompt_endpoint() const { return prompt_endpoint_; }

  static constexpr char kOverlayRootJs[] = R"js(
    (() => {
      const app = document.querySelector('selection-overlay-app');
      const overlay = app?.shadowRoot?.querySelector('glic-selection-overlay');
      return overlay?.shadowRoot ?? null;
    })()
  )js";

  struct OpenOverlayResult {
    STACK_ALLOCATED();

   public:
    tabs::TabInterface* tab;
    SelectionOverlayController* controller;
    content::WebContents* overlay_contents;
  };

  OpenOverlayResult OpenOverlayWithSelection(
      bool expect_voice_input_available = true) {
    tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
    content::WebContents* web_contents = tab->GetContents();
    auto* controller =
        SelectionOverlayController::FromTabWebContents(web_contents);
    CHECK(controller);

    auto endpoint = std::make_unique<RecordingPromptEndpoint>();
    prompt_endpoint_ = endpoint.get();
    std::vector<std::unique_ptr<::selection::PromptEndpoint>> endpoints;
    endpoints.push_back(std::move(endpoint));
    controller->SetPromptEndpointsForTesting(std::move(endpoints));

    gfx::Rect view_bounds = web_contents->GetViewBounds();
    gfx::Rect selection_bounds(view_bounds.x() + 10, view_bounds.y() + 10, 100,
                               50);
    controller->ShowWithSelection(web_contents->GetPrimaryMainFrame(),
                                  selection_bounds,
                                  selection::InteractionOptions::New(),
                                  ::selection::EntryPoint::kContextMenuText);
    CHECK(RunUntilEqual([controller]() { return controller->state(); },
                        SelectionOverlayController::State::kOverlay,
                        "Timeout waiting for overlay to reach kOverlay")
              .has_value());
    CHECK(base::test::RunUntil(
        [controller]() { return controller->HasPageContextForTesting(); }));

    content::WebContents* overlay_contents =
        controller->GetOverlayWebViewForTesting()->GetWebContents();
    CHECK(overlay_contents);

    CHECK(base::test::RunUntil(
        [overlay_contents, expect_voice_input_available]() {
          return content::EvalJs(
                     overlay_contents,
                     base::StrCat(
                         {"(() => { const root = ", kOverlayRootJs,
                          "; const btn = "
                          "root?.querySelector('#voiceInputButton');"
                          "const submitBtn = "
                          "root?.querySelector('#submitPromptButton');"
                          "const hasSubmit = Boolean(submitBtn && "
                          "!submitBtn.disabled);"
                          "const hasVoice = Boolean(btn && !btn.hidden);"
                          "return hasSubmit && ",
                          expect_voice_input_available ? "hasVoice" : "true",
                          "; })()"}),
                     content::EXECUTE_SCRIPT_NO_USER_GESTURE)
              .ExtractBool();
        }));

    return {tab, controller, overlay_contents};
  }

  dictation::DictationMultiplexer::StreamId StartVoiceInputAndWait(
      SelectionOverlayController* controller,
      content::WebContents* overlay_contents) {
    CHECK(content::ExecJs(
        overlay_contents,
        base::StrCat({"(() => { const root = ", kOverlayRootJs,
                      "; root.querySelector('#voiceInputButton').click();"
                      "})()"})));
    CHECK(base::test::RunUntil(
        [controller]() { return controller->IsVoiceInputActiveForTesting(); }));
    auto* session = controller->GetVoiceInputSessionForTesting();
    CHECK(session);
    auto stream_id = dictation::GetAttachedStreamIdForTesting(*session);
    dictation::ExtensionWaitForStreamStart(GetProfile(), stream_id);
    return stream_id;
  }

  std::string GetPromptInputValue(content::WebContents* overlay_contents) {
    return content::EvalJs(
               overlay_contents,
               base::StrCat({"(() => { const root = ", kOverlayRootJs,
                             "; return root.querySelector('#promptInput')"
                             ".value; })()"}),
               content::EXECUTE_SCRIPT_NO_USER_GESTURE)
        .ExtractString();
  }

  bool IsVoiceInputButtonVisible(content::WebContents* overlay_contents) {
    return content::EvalJs(
               overlay_contents,
               base::StrCat({"(() => { const root = ", kOverlayRootJs,
                             "; const btn = "
                             "root?.querySelector('#voiceInputButton');"
                             "return Boolean(btn && !btn.hidden); })()"}),
               content::EXECUTE_SCRIPT_NO_USER_GESTURE)
        .ExtractBool();
  }

 private:
  base::test::ScopedFeatureList dictation_feature_list_;
  base::test::ScopedFeatureList selection_feature_list_;
  std::unique_ptr<dictation::ScopedFakeGlobalAcceleratorListener>
      fake_global_listener_;
  raw_ptr<RecordingPromptEndpoint> prompt_endpoint_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       StopButtonInsertsFinalTranscriptWithoutSubmitting) {
  using ExtensionStreamState = extensions::api::dictation_private::StreamState;
  using ExtensionTranscriptionType =
      extensions::api::dictation_private::TranscriptionType;

  base::HistogramTester histogram_tester;
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();

  auto stream_id = StartVoiceInputAndWait(controller, overlay_contents);
  auto* dictation_service = dictation::DictationKeyedService::Get(GetProfile());
  ASSERT_NE(dictation_service, nullptr);
  EXPECT_EQ(dictation_service->GetActiveDictationTab(), nullptr);

  dictation::ExtensionSendStreamStateUpdate(
      GetProfile(), stream_id, ExtensionStreamState::kTranscribing);
  dictation::ExtensionSendTranscriptUpdate(GetProfile(), stream_id,
                                           ExtensionTranscriptionType::kPartial,
                                           "partial draft");
  dictation::ExtensionSendTranscriptUpdate(GetProfile(), stream_id,
                                           ExtensionTranscriptionType::kFinal,
                                           "intermediate final");

  // Streamed transcription (partial or intermediate final) must not appear in
  // the input box before finishing.
  EXPECT_EQ(GetPromptInputValue(overlay_contents), "");

  ASSERT_TRUE(content::ExecJs(
      overlay_contents,
      base::StrCat({"(() => { const root = ", kOverlayRootJs,
                    "; root.querySelector('#stopVoiceInputButton').click();"
                    "})()"})));
  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);

  dictation::ExtensionSendTranscriptUpdate(GetProfile(), stream_id,
                                           ExtensionTranscriptionType::kFinal,
                                           "Explain this diagram");
  dictation::ExtensionSendStreamStateUpdate(GetProfile(), stream_id,
                                            ExtensionStreamState::kComplete);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !controller->IsVoiceInputActiveForTesting() &&
           GetPromptInputValue(overlay_contents) == "Explain this diagram";
  }));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return dictation_service->session_controller() == nullptr; }));
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
  EXPECT_TRUE(IsVoiceInputButtonVisible(overlay_contents));
  EXPECT_EQ(prompt_endpoint()->submit_count, 0);
  histogram_tester.ExpectTotalCount("SmartSelection.Submission.Outcome", 0);
  histogram_tester.ExpectUniqueSample(
      dictation::kSessionStartSourceHistogramName,
      dictation::DictationSessionEntryPoint::kSelectionOverlay, 1);
  histogram_tester.ExpectUniqueSample(
      dictation::kSessionUrlCategoryHistogramName,
      dictation::DictationUrlCategory::kGlic, 1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       EnterSubmitsTranscriptWithoutInsertingIntoInput) {
  using ExtensionStreamState = extensions::api::dictation_private::StreamState;
  using ExtensionTranscriptionType =
      extensions::api::dictation_private::TranscriptionType;

  base::HistogramTester histogram_tester;
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();

  auto stream_id = StartVoiceInputAndWait(controller, overlay_contents);
  dictation::ExtensionSendStreamStateUpdate(
      GetProfile(), stream_id, ExtensionStreamState::kTranscribing);
  dictation::ExtensionSendTranscriptUpdate(GetProfile(), stream_id,
                                           ExtensionTranscriptionType::kPartial,
                                           "partial text");
  EXPECT_EQ(GetPromptInputValue(overlay_contents), "");

  ASSERT_TRUE(content::ExecJs(overlay_contents, R"js(
    document.dispatchEvent(new KeyboardEvent('keydown', {
      key: 'Enter',
      bubbles: true,
      cancelable: true,
    }));
  )js"));
  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);
  EXPECT_EQ(GetPromptInputValue(overlay_contents), "");

  dictation::ExtensionSendTranscriptUpdate(GetProfile(), stream_id,
                                           ExtensionTranscriptionType::kFinal,
                                           "Summarize this chart");
  dictation::ExtensionSendStreamStateUpdate(GetProfile(), stream_id,
                                            ExtensionStreamState::kComplete);

  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOff,
                          "Timeout waiting for overlay to submit and close"));
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  EXPECT_EQ(prompt_endpoint()->submit_count, 1);
  EXPECT_EQ(prompt_endpoint()->last_prompt, "Summarize this chart");
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Submission.Outcome",
      ::selection::SubmissionOutcome::kPromptSubmitted, 1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       SubmitButtonSubmitsTranscriptWithoutInsertingIntoInput) {
  using ExtensionStreamState = extensions::api::dictation_private::StreamState;
  using ExtensionTranscriptionType =
      extensions::api::dictation_private::TranscriptionType;

  base::HistogramTester histogram_tester;
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();

  auto stream_id = StartVoiceInputAndWait(controller, overlay_contents);
  dictation::ExtensionSendStreamStateUpdate(
      GetProfile(), stream_id, ExtensionStreamState::kTranscribing);
  dictation::ExtensionSendTranscriptUpdate(GetProfile(), stream_id,
                                           ExtensionTranscriptionType::kPartial,
                                           "partial text");
  EXPECT_EQ(GetPromptInputValue(overlay_contents), "");

  ASSERT_TRUE(content::ExecJs(
      overlay_contents,
      base::StrCat({"(() => { const root = ", kOverlayRootJs,
                    "; root.querySelector('#submitPromptButton').click();"
                    "})()"})));
  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);
  EXPECT_EQ(GetPromptInputValue(overlay_contents), "");

  dictation::ExtensionSendTranscriptUpdate(GetProfile(), stream_id,
                                           ExtensionTranscriptionType::kFinal,
                                           "What is this?");
  dictation::ExtensionSendStreamStateUpdate(GetProfile(), stream_id,
                                            ExtensionStreamState::kComplete);

  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOff,
                          "Timeout waiting for overlay to submit and close"));
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  EXPECT_EQ(prompt_endpoint()->submit_count, 1);
  EXPECT_EQ(prompt_endpoint()->last_prompt, "What is this?");
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Submission.Outcome",
      ::selection::SubmissionOutcome::kPromptSubmitted, 1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       EscapeCancelsVoiceInputWithoutClosingOverlay) {
  using ExtensionStreamState = extensions::api::dictation_private::StreamState;
  using ExtensionTranscriptionType =
      extensions::api::dictation_private::TranscriptionType;

  base::HistogramTester histogram_tester;
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();

  std::optional<SelectionOverlayController::CloseReason> close_reason;
  base::CallbackListSubscription closed_subscription =
      controller->RegisterOverlayClosedCallback(base::BindLambdaForTesting(
          [&close_reason](SelectionOverlayController::CloseReason reason) {
            close_reason = reason;
          }));

  auto stream_id = StartVoiceInputAndWait(controller, overlay_contents);
  dictation::ExtensionSendStreamStateUpdate(
      GetProfile(), stream_id, ExtensionStreamState::kTranscribing);
  dictation::ExtensionSendTranscriptUpdate(GetProfile(), stream_id,
                                           ExtensionTranscriptionType::kPartial,
                                           "discard me");

  input::NativeWebKeyboardEvent escape(blink::WebInputEvent::Type::kRawKeyDown,
                                       blink::WebInputEvent::kNoModifiers,
                                       base::TimeTicks::Now());
  escape.windows_key_code = ui::VKEY_ESCAPE;

  // First Escape cancels voice input only, keeping the overlay open.
  EXPECT_EQ(overlay_contents->GetDelegate()->PreHandleKeyboardEvent(
                overlay_contents, escape),
            content::KeyboardEventProcessingResult::HANDLED);
  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
  EXPECT_FALSE(close_reason.has_value());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsVoiceInputButtonVisible(overlay_contents); }));
  EXPECT_EQ(GetPromptInputValue(overlay_contents), "");
  histogram_tester.ExpectUniqueSample(
      dictation::kStreamExitReasonHistogramName,
      dictation::DictationStreamExitStatus::kUserDone, 1);

  // Second Escape closes the overlay as usual.
  EXPECT_EQ(overlay_contents->GetDelegate()->PreHandleKeyboardEvent(
                overlay_contents, escape),
            content::KeyboardEventProcessingResult::HANDLED);
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOff);
  EXPECT_EQ(close_reason,
            SelectionOverlayController::CloseReason::kEscapeKeyPress);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       TabSwitchCancelsVoiceInput) {
  base::HistogramTester histogram_tester;
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();
  auto stream_id = StartVoiceInputAndWait(controller, overlay_contents);

  CreateAndActivateTab(GetSimpleTestUrl());
  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  histogram_tester.ExpectUniqueSample(
      dictation::kStreamExitReasonHistogramName,
      dictation::DictationStreamExitStatus::kAutoDone, 1);

  ActivateTab(tab);
  ASSERT_OK(RunUntilEqual([controller]() { return controller->state(); },
                          SelectionOverlayController::State::kOverlay,
                          "Timeout waiting for overlay to return to kOverlay"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsVoiceInputButtonVisible(overlay_contents); }));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       WindowDeactivationCancelsVoiceInput) {
  base::HistogramTester histogram_tester;
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();
  auto stream_id = StartVoiceInputAndWait(controller, overlay_contents);

  BrowserWindowInterface* second_browser = CreateAdditionalBrowserWindow();
  ASSERT_TRUE(second_browser);
  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsVoiceInputButtonVisible(overlay_contents); }));
  histogram_tester.ExpectUniqueSample(
      dictation::kStreamExitReasonHistogramName,
      dictation::DictationStreamExitStatus::kAutoDone, 1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       SpeechErrorCancelsVoiceInput) {
  using ExtensionStreamState = extensions::api::dictation_private::StreamState;

  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();
  auto stream_id = StartVoiceInputAndWait(controller, overlay_contents);

  dictation::ExtensionSendStreamStateUpdate(
      GetProfile(), stream_id, ExtensionStreamState::kFailed, /*error_code=*/1);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !controller->IsVoiceInputActiveForTesting() &&
           IsVoiceInputButtonVisible(overlay_contents);
  }));
  auto* dictation_service = dictation::DictationKeyedService::Get(GetProfile());
  ASSERT_NE(dictation_service, nullptr);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return dictation_service->session_controller() == nullptr; }));
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
  EXPECT_EQ(GetPromptInputValue(overlay_contents), "");
}

namespace {

class TestVoiceInputClient : public selection::VoiceInputClient {
 public:
  mojo::PendingRemote<selection::VoiceInputClient> Bind() {
    return receiver_.BindNewPipeAndPassRemote();
  }
  void OnTranscribed(const std::string& transcript) override {
    transcribed = transcript;
  }
  void OnCancelled() override { cancelled = true; }

  std::optional<std::string> transcribed;
  bool cancelled = false;

 private:
  mojo::Receiver<selection::VoiceInputClient> receiver_{this};
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       OnboardingIncompleteHidesAndRejectsVoiceInput) {
  GetProfile()->GetPrefs()->SetBoolean(
      ::prefs::kPrefDictationOnboardingCompleted, false);

  auto [tab, controller, overlay_contents] =
      OpenOverlayWithSelection(/*expect_voice_input_available=*/false);

  EXPECT_FALSE(IsVoiceInputButtonVisible(overlay_contents));

  // Direct Mojo invocation must also be rejected even with transient user
  // activation while onboarding is incomplete.
  ASSERT_TRUE(content::ExecJs(controller->GetOverlayMainFrame(), "true"));
  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  mojo::Remote<selection::VoiceInputSession> session;
  TestVoiceInputClient client;
  handler->StartVoiceInput(session.BindNewPipeAndPassReceiver(), client.Bind());

  ASSERT_TRUE(base::test::RunUntil([&]() { return client.cancelled; }));
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  auto* dictation_service = dictation::DictationKeyedService::Get(GetProfile());
  ASSERT_NE(dictation_service, nullptr);
  EXPECT_EQ(dictation_service->session_controller(), nullptr);
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);

  // Completing onboarding while the overlay is open makes voice input
  // available dynamically.
  GetProfile()->GetPrefs()->SetBoolean(
      ::prefs::kPrefDictationOnboardingCompleted, true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsVoiceInputButtonVisible(overlay_contents); }));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       StartVoiceInputRequiresAndConsumesUserActivation) {
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();
  ASSERT_FALSE(controller->GetOverlayMainFrame()->HasTransientUserActivation());

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  auto* dictation_service = dictation::DictationKeyedService::Get(GetProfile());
  ASSERT_NE(dictation_service, nullptr);

  // Without transient user activation, StartVoiceInput must be cancelled.
  mojo::Remote<selection::VoiceInputSession> rejected_session;
  TestVoiceInputClient rejected_client;
  handler->StartVoiceInput(rejected_session.BindNewPipeAndPassReceiver(),
                           rejected_client.Bind());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return rejected_client.cancelled; }));
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  EXPECT_EQ(dictation_service->session_controller(), nullptr);

  // Grant transient user activation once; StartVoiceInput succeeds and
  // consumes it so an immediate second call without a new gesture is rejected.
  ASSERT_TRUE(content::ExecJs(controller->GetOverlayMainFrame(), "true"));
  ASSERT_TRUE(controller->GetOverlayMainFrame()->HasTransientUserActivation());

  mojo::Remote<selection::VoiceInputSession> active_session;
  TestVoiceInputClient active_client;
  handler->StartVoiceInput(active_session.BindNewPipeAndPassReceiver(),
                           active_client.Bind());
  ASSERT_TRUE(base::test::RunUntil(
      [controller]() { return controller->IsVoiceInputActiveForTesting(); }));
  EXPECT_FALSE(controller->GetOverlayMainFrame()->HasTransientUserActivation());
  auto* dictation_session = controller->GetVoiceInputSessionForTesting();
  ASSERT_NE(dictation_session, nullptr);
  auto stream_id = dictation::GetAttachedStreamIdForTesting(*dictation_session);
  dictation::ExtensionWaitForStreamStart(GetProfile(), stream_id);

  mojo::Remote<selection::VoiceInputSession> second_session;
  TestVoiceInputClient second_client;
  handler->StartVoiceInput(second_session.BindNewPipeAndPassReceiver(),
                           second_client.Bind());
  ASSERT_TRUE(base::test::RunUntil([&]() { return second_client.cancelled; }));
  EXPECT_TRUE(controller->IsVoiceInputActiveForTesting());
  EXPECT_FALSE(active_client.cancelled);

  active_session.reset();
  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       StartVoiceInputRejectedWhenOverlayBackgrounded) {
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();

  // Switch away so the overlay moves to `State::kBackground`.
  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_EQ(controller->state(),
            SelectionOverlayController::State::kBackground);

  ASSERT_TRUE(content::ExecJs(controller->GetOverlayMainFrame(), "true"));
  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  mojo::Remote<selection::VoiceInputSession> session;
  TestVoiceInputClient client;
  handler->StartVoiceInput(session.BindNewPipeAndPassReceiver(), client.Bind());

  ASSERT_TRUE(base::test::RunUntil([&]() { return client.cancelled; }));
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  auto* dictation_service = dictation::DictationKeyedService::Get(GetProfile());
  ASSERT_NE(dictation_service, nullptr);
  EXPECT_EQ(dictation_service->session_controller(), nullptr);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       StartVoiceInputRejectedWhenWindowInactive) {
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();

  BrowserWindowInterface* second_browser = CreateAdditionalBrowserWindow();
  ASSERT_TRUE(second_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [tab]() { return !tab->GetBrowserWindowInterface()->IsActive(); }));

  ASSERT_TRUE(content::ExecJs(controller->GetOverlayMainFrame(), "true"));
  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  mojo::Remote<selection::VoiceInputSession> session;
  TestVoiceInputClient client;
  handler->StartVoiceInput(session.BindNewPipeAndPassReceiver(), client.Bind());

  ASSERT_TRUE(base::test::RunUntil([&]() { return client.cancelled; }));
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  auto* dictation_service = dictation::DictationKeyedService::Get(GetProfile());
  ASSERT_NE(dictation_service, nullptr);
  EXPECT_EQ(dictation_service->session_controller(), nullptr);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       ExecuteSuggestedActionCancelsVoiceInput) {
  class FakeSuggestionService : public ::selection::SuggestionService {
   public:
    explicit FakeSuggestionService(tabs::TabInterface* tab)
        : ::selection::SuggestionService(tab,
                                         /*remote_model_executor=*/nullptr,
                                         /*google_groups_manager=*/nullptr) {}
    void RequestSuggestions(
        ::selection::PageContextWithSelection context,
        std::optional<::selection::mojom::PromptEndpointId> active_endpoint_id,
        ::selection::SuggestionsCallback callback) override {
      std::vector<std::unique_ptr<::selection::Suggestion>> suggestions;
      suggestions.push_back(
          std::make_unique<FakeHandoffSuggestion>(base::BindOnce(
              &FakeSuggestionService::OnExecuted, weak_factory_.GetWeakPtr())));
      std::move(callback).Run(std::move(suggestions),
                              ::selection::FeedbackZipBuilder());
    }
    int executed_count() const { return executed_count_; }

   private:
    void OnExecuted() { ++executed_count_; }
    int executed_count_ = 0;
    base::WeakPtrFactory<FakeSuggestionService> weak_factory_{this};
  };
  ui::UserDataFactory::ScopedOverride override_subscription =
      tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
          base::BindLambdaForTesting(
              [](tabs::TabInterface& tab)
                  -> std::unique_ptr<::selection::SuggestionService> {
                return std::make_unique<FakeSuggestionService>(&tab);
              }));

  base::HistogramTester histogram_tester;
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();
  auto* fake_service = static_cast<FakeSuggestionService*>(
      ::selection::SuggestionService::From(tab));
  ASSERT_TRUE(fake_service);

  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);
  CapturingActionsListener listener;
  handler->GetSuggestedActions(listener.Bind());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !listener.received.empty(); }));
  ASSERT_EQ(listener.received[0].size(), 1u);
  const base::UnguessableToken action_id = listener.received[0][0]->id;

  // Adopt into a panel-owned session so executing the handoff suggestion keeps
  // the overlay open (`State::kOverlay`) and specifically verifies that
  // `ExecuteSuggestedAction()` cancels voice input independently of `Close()`.
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());
  mojo::PendingRemote<mojom::CaptureRegionObserver> observer;
  auto receiver = observer.InitWithNewPipeAndPassReceiver();
  SelectionOverlayController::CaptureRegion(
      tab,
      GlicKeyedService::Get(tab->GetProfile())
          ->active_instance_sharing_manager(),
      std::move(observer), /*options=*/nullptr,
      /*capture_region_handoff=*/true);

  auto stream_id = StartVoiceInputAndWait(controller, overlay_contents);
  handler->ExecuteSuggestedAction(action_id,
                                  mojo::GenericPendingAssociatedReceiver());

  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);
  EXPECT_EQ(fake_service->executed_count(), 1);
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsVoiceInputButtonVisible(overlay_contents); }));
  histogram_tester.ExpectUniqueSample(
      dictation::kStreamExitReasonHistogramName,
      dictation::DictationStreamExitStatus::kAutoDone, 1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       SupersededVoiceSessionStopAndDisconnectIgnored) {
  using ExtensionStreamState = extensions::api::dictation_private::StreamState;
  using ExtensionTranscriptionType =
      extensions::api::dictation_private::TranscriptionType;

  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();
  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);

  // Start session 1 via Mojo directly, then preempt it with session 2 from the
  // overlay WebUI.
  ASSERT_TRUE(content::ExecJs(controller->GetOverlayMainFrame(), "true"));
  mojo::Remote<selection::VoiceInputSession> superseded_session;
  TestVoiceInputClient superseded_client;
  handler->StartVoiceInput(superseded_session.BindNewPipeAndPassReceiver(),
                           superseded_client.Bind());
  ASSERT_TRUE(base::test::RunUntil(
      [controller]() { return controller->IsVoiceInputActiveForTesting(); }));
  auto* first_dictation_session = controller->GetVoiceInputSessionForTesting();
  ASSERT_NE(first_dictation_session, nullptr);
  auto first_stream_id =
      dictation::GetAttachedStreamIdForTesting(*first_dictation_session);
  dictation::ExtensionWaitForStreamStart(GetProfile(), first_stream_id);

  auto second_stream_id = StartVoiceInputAndWait(controller, overlay_contents);
  dictation::ExtensionWaitForStreamEnd(GetProfile(), first_stream_id);

  // The superseded session's Mojo pipe is disconnected on preemption, and any
  // late Stop/disconnect on it must not affect the newly active session 2.
  superseded_session->Stop();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !superseded_session.is_connected(); }));
  superseded_session.reset();
  EXPECT_TRUE(controller->IsVoiceInputActiveForTesting());

  dictation::ExtensionSendStreamStateUpdate(
      GetProfile(), second_stream_id, ExtensionStreamState::kTranscribing);
  ASSERT_TRUE(content::ExecJs(
      overlay_contents,
      base::StrCat({"(() => { const root = ", kOverlayRootJs,
                    "; root.querySelector('#stopVoiceInputButton').click();"
                    "})()"})));
  dictation::ExtensionWaitForStreamEnd(GetProfile(), second_stream_id);
  dictation::ExtensionSendTranscriptUpdate(GetProfile(), second_stream_id,
                                           ExtensionTranscriptionType::kFinal,
                                           "Active session transcript");
  dictation::ExtensionSendStreamStateUpdate(GetProfile(), second_stream_id,
                                            ExtensionStreamState::kComplete);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !controller->IsVoiceInputActiveForTesting() &&
           GetPromptInputValue(overlay_contents) == "Active session transcript";
  }));
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       VoiceSessionDisconnectCancelsVoiceInput) {
  base::HistogramTester histogram_tester;
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();
  auto* handler =
      static_cast<selection::SelectionOverlayPageHandler*>(controller);

  ASSERT_TRUE(content::ExecJs(controller->GetOverlayMainFrame(), "true"));
  mojo::Remote<selection::VoiceInputSession> session;
  TestVoiceInputClient client;
  handler->StartVoiceInput(session.BindNewPipeAndPassReceiver(), client.Bind());
  ASSERT_TRUE(base::test::RunUntil(
      [controller]() { return controller->IsVoiceInputActiveForTesting(); }));
  auto* dictation_session = controller->GetVoiceInputSessionForTesting();
  ASSERT_NE(dictation_session, nullptr);
  auto stream_id = dictation::GetAttachedStreamIdForTesting(*dictation_session);
  dictation::ExtensionWaitForStreamStart(GetProfile(), stream_id);

  // Dropping the renderer's `VoiceInputSession` pipe cancels the dictation
  // stream with `kCancelButton` (`kUserCancelled`).
  session.reset();
  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  histogram_tester.ExpectUniqueSample(
      dictation::kStreamExitReasonHistogramName,
      dictation::DictationStreamExitStatus::kUserCancelled, 1);
}

IN_PROC_BROWSER_TEST_F(SelectionOverlayVoiceInputBrowserTest,
                       DisablingVoiceTypingMidSessionCancelsAndHidesButton) {
  auto [tab, controller, overlay_contents] = OpenOverlayWithSelection();
  auto stream_id = StartVoiceInputAndWait(controller, overlay_contents);

  // Disabling Dictation via policy/pref mid-session tears down the active
  // dictation stream and hides the voice input button in the WebUI.
  constexpr int kVoiceTypingSettingsDisabled = 2;
  constexpr int kVoiceTypingSettingsAllowed = 0;
  GetProfile()->GetPrefs()->SetInteger(::prefs::kVoiceTypingSettings,
                                       kVoiceTypingSettingsDisabled);

  dictation::ExtensionWaitForStreamEnd(GetProfile(), stream_id);
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  auto* dictation_service = dictation::DictationKeyedService::Get(GetProfile());
  ASSERT_NE(dictation_service, nullptr);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return dictation_service->session_controller() == nullptr; }));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsVoiceInputButtonVisible(overlay_contents); }));
  EXPECT_EQ(controller->state(), SelectionOverlayController::State::kOverlay);

  // Re-enabling makes the voice input button reappear dynamically.
  GetProfile()->GetPrefs()->SetInteger(::prefs::kVoiceTypingSettings,
                                       kVoiceTypingSettingsAllowed);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsVoiceInputButtonVisible(overlay_contents); }));

  // Clearing onboarding completion mid-session also cancels the active voice
  // session and hides the button.
  auto second_stream_id = StartVoiceInputAndWait(controller, overlay_contents);
  GetProfile()->GetPrefs()->SetBoolean(
      ::prefs::kPrefDictationOnboardingCompleted, false);
  dictation::ExtensionWaitForStreamEnd(GetProfile(), second_stream_id);
  EXPECT_FALSE(controller->IsVoiceInputActiveForTesting());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return dictation_service->session_controller() == nullptr; }));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsVoiceInputButtonVisible(overlay_contents); }));
}

}  // namespace glic
