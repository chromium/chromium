// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <tuple>

#include "ash/capture_mode/action_button_container_view.h"
#include "ash/capture_mode/base_capture_mode_session.h"
#include "ash/capture_mode/capture_button_view.h"
#include "ash/capture_mode/capture_label_view.h"
#include "ash/capture_mode/capture_mode_constants.h"
#include "ash/capture_mode/capture_mode_controller.h"
#include "ash/capture_mode/capture_mode_session.h"
#include "ash/capture_mode/capture_mode_session_test_api.h"
#include "ash/capture_mode/capture_mode_test_util.h"
#include "ash/capture_mode/capture_mode_types.h"
#include "ash/capture_mode/key_combo_view.h"
#include "ash/capture_mode/search_results_panel.h"
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/public/cpp/capture_mode/capture_mode_test_api.h"
#include "ash/public/cpp/shelf_types.h"
#include "ash/scanner/scanner_disclaimer.h"
#include "ash/session/session_controller_impl.h"
#include "ash/shelf/shelf.h"
#include "ash/shell.h"
#include "ash/strings/grit/ash_strings.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/system/notification_center/message_popup_animation_waiter.h"
#include "ash/system/notification_center/notification_center_test_api.h"
#include "ash/system/notification_center/notification_center_tray.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/ash_test_util.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_helper.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "ash/test/test_ash_web_view_factory.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "chromeos/ui/base/app_types.h"
#include "chromeos/ui/base/window_properties.h"
#include "components/prefs/pref_service.h"
#include "components/vector_icons/vector_icons.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/aura/window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/layer.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes_posix.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/message_center/views/message_popup_view.h"
#include "ui/message_center/views/message_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/unique_widget_ptr.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace ash {

using chromeos::AppType;

namespace {

constexpr char kScreenCaptureNotificationId[] = "capture_mode_notification";

// The types of the primary display size.
enum class DisplayType {
  // The display size is the default one.
  kNormal,

  // The display's height is much greater than its width.
  kUltraHeight,

  // The display's width is much greater than its height.
  kUltraWidth,
};

// Returns the name of `type`.
std::string GetDisplayTypeName(DisplayType type) {
  switch (type) {
    case DisplayType::kNormal:
      return "normal";
    case DisplayType::kUltraWidth:
      return "ultra_width";
    case DisplayType::kUltraHeight:
      return "ultra_height";
  }
}

}  // namespace

class DisplayParameterizedCaptureModePixelTest
    : public AshTestBase,
      public testing::WithParamInterface<DisplayType> {
 public:
  // AshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override {
    return pixel_test::InitParams();
  }

  void SetUp() override {
    AshTestBase::SetUp();
    test_api_ = std::make_unique<NotificationCenterTestApi>();

    // Change the display size depending on the test param.
    switch (GetDisplayType()) {
      case DisplayType::kNormal:
        break;
      case DisplayType::kUltraWidth:
        UpdateDisplay("1200x600");
        break;
      case DisplayType::kUltraHeight:
        UpdateDisplay("600x1200");
        break;
    }

    // Create windows so that the screenshot has more contents.
    window1_ = CreateWindowWithAppType(AppType::SYSTEM_APP,
                                       /*bounds_in_screen=*/{200, 200});
    window2_ =
        CreateWindowWithAppType(AppType::SYSTEM_APP,
                                /*bounds_in_screen=*/{220, 220, 100, 100});
    DecorateWindow(window1_.get(), u"Window1", SK_ColorDKGRAY);
    DecorateWindow(window2_.get(), u"Window2", SK_ColorBLUE);
  }

  void TearDown() override {
    window2_.reset();
    window1_.reset();
    AshTestBase::TearDown();
  }

  NotificationCenterTestApi* test_api() { return test_api_.get(); }

  DisplayType GetDisplayType() const { return GetParam(); }

 private:
  std::unique_ptr<aura::Window> window1_;
  std::unique_ptr<aura::Window> window2_;

  std::unique_ptr<NotificationCenterTestApi> test_api_;
};

INSTANTIATE_TEST_SUITE_P(DisplaySize,
                         DisplayParameterizedCaptureModePixelTest,
                         testing::ValuesIn({DisplayType::kNormal,
                                            DisplayType::kUltraWidth,
                                            DisplayType::kUltraHeight}));

TEST_P(DisplayParameterizedCaptureModePixelTest,
       ScreenCaptureNotificationPopup) {
  // Take a full screenshot then wait for the file path to the saved image.
  ash::CaptureModeController* controller = StartCaptureSession(
      CaptureModeSource::kFullscreen, CaptureModeType::kImage);
  controller->PerformCapture();
  WaitForCaptureFileToBeSaved();

  // Wait until the notification popup shows.
  MessagePopupAnimationWaiter(
      GetPrimaryNotificationCenterTray()->popup_collection())
      .Wait();

  // Get the notification view.
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      base::StrCat({"screen_capture_popup_notification_",
                    GetDisplayTypeName(GetDisplayType())}),
      /*revision_number=*/9,
      test_api()->GetPopupViewForId(kScreenCaptureNotificationId)));
}

// TODO(crbug.com/562458199): Re-enable this test.
TEST_P(DisplayParameterizedCaptureModePixelTest,
       DISABLED_VideoCaptureNotification) {
  auto* controller = StartCaptureSession(CaptureModeSource::kFullscreen,
                                         CaptureModeType::kVideo);
  StartVideoRecordingImmediately();
  CaptureModeTestApi().FlushRecordingServiceForTesting();

  auto* test_delegate =
      static_cast<TestCaptureModeDelegate*>(controller->delegate_for_testing());

  // Request and wait for a video frame then wait for the capture notification
  // to be posted.
  test_delegate->RequestAndWaitForVideoFrame();
  CaptureNotificationWaiter waiter;
  controller->EndVideoRecording(EndRecordingReason::kStopRecordingButton);
  waiter.Wait();

  // Wait until the notification popup shows.
  MessagePopupAnimationWaiter(
      GetPrimaryNotificationCenterTray()->popup_collection())
      .Wait();

  std::string notification_id = GetPreviewNotification()->id();
  auto* notification_popup_view =
      test_api()->GetPopupViewForId(notification_id);

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      base::StrCat({"video_capture_notification_popup_",
                    GetDisplayTypeName(GetDisplayType())}),
      /*revision_number=*/11, notification_popup_view));

  test_api()->ToggleBubble();
  auto* notification_view =
      test_api()->GetNotificationViewForId(notification_id);
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      base::StrCat({"video_capture_notification_view_",
                    GetDisplayTypeName(GetDisplayType())}),
      /*revision_number=*/11, notification_view));
}

namespace {

// Pixel tests for Capture Mode session overlays, bars, menus, action buttons,
// search results panel, and demo tools UI across dark/light mode and system
// blur configurations.
class CaptureModeUiPixelTest
    : public AshTestBase,
      public testing::WithParamInterface<
          std::tuple</*enable_dark_mode=*/bool, /*enable_system_blur=*/bool>> {
 public:
  CaptureModeUiPixelTest() {
    // Enable Sunfish and Game Dashboard record-game UI, while disabling
    // on-device OCR so selecting a region does not trigger an asynchronous
    // capture that temporarily hides capture mode widgets.
    scoped_feature_list_.InitWithFeatures(
        {features::kSunfishFeature,
         features::kFeatureManagementGameDashboardRecordGame},
        {features::kCaptureModeOnDeviceOcr});
  }
  CaptureModeUiPixelTest(const CaptureModeUiPixelTest&) = delete;
  CaptureModeUiPixelTest& operator=(const CaptureModeUiPixelTest&) = delete;
  ~CaptureModeUiPixelTest() override = default;

  // AshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override {
    pixel_test::InitParams init_params;
    init_params.system_blur_enabled = IsSystemBlurEnabled();
    return init_params;
  }

  void SetUp() override {
    AshTestBase::SetUp();

    DarkLightModeControllerImpl::Get()->SetDarkModeEnabledForTest(
        IsDarkModeEnabled());
    // Disable the repeating Sunfish region nudge animation so session UI stays
    // deterministic.
    CaptureModeController::Get()->DisableSunfishRegionNudgeForever();
  }

  std::string GenerateScreenshotName(const std::string& title) override {
    return pixel_test_helper()->GenerateScreenshotName(
        title + (IsDarkModeEnabled() ? "_dark_mode" : "_light_mode"));
  }

  bool IsDarkModeEnabled() const { return std::get<0>(GetParam()); }
  bool IsSystemBlurEnabled() const { return std::get<1>(GetParam()); }

  std::unique_ptr<aura::Window> CreateContrastingWindow(
      const gfx::Rect& bounds,
      SkColor color = SK_ColorBLUE) {
    std::unique_ptr<aura::Window> window =
        CreateWindowWithAppType(AppType::SYSTEM_APP, bounds);
    DecorateWindow(window.get(), u"Window", color);
    return window;
  }

  void GetRealSession(CaptureModeController* controller,
                      CaptureModeSession** out_session) {
    BaseCaptureModeSession* base_session = controller->capture_mode_session();
    ASSERT_TRUE(base_session);
    ASSERT_EQ(base_session->session_type(), SessionType::kReal);
    *out_session = static_cast<CaptureModeSession*>(base_session);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  TestAshWebViewFactory test_web_view_factory_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    CaptureModeUiPixelTest,
    testing::Combine(/*enable_dark_mode=*/testing::Bool(),
                     /*enable_system_blur=*/testing::Bool()));

// Verifies region image capture UI: dimmed capture shield, region border and
// drag handles, CaptureLabelView button, multi-button ActionButtonContainerView
// row, and NormalCaptureBarView.
TEST_P(CaptureModeUiPixelTest, RegionCaptureImage) {
  // Auto-hide the shelf so unrelated/branding-dependent shelf icons are not
  // part of the full-screen capture overlay snapshot.
  GetPrimaryShelf()->SetAutoHideBehavior(ShelfAutoHideBehavior::kAlwaysHidden);

  std::unique_ptr<aura::Window> background_window =
      CreateContrastingWindow(gfx::Rect(100, 50, 300, 450));

  CaptureModeController* controller =
      StartCaptureSession(CaptureModeSource::kRegion, CaptureModeType::kImage);
  SelectCaptureModeRegion(GetEventGenerator(), gfx::Rect(150, 80, 420, 260),
                          /*release_mouse=*/true);

  CaptureModeSession* session = nullptr;
  ASSERT_NO_FATAL_FAILURE(GetRealSession(controller, &session));
  ASSERT_TRUE(session->AddActionButton(
      views::Button::PressedCallback(),
      l10n_util::GetStringUTF16(IDS_ASH_SCREEN_CAPTURE_COPY_TEXT_BUTTON_LABEL),
      &vector_icons::kContentCopyIcon,
      ActionButtonRank{ActionButtonType::kCopyText, /*weight=*/0},
      ActionButtonViewID::kCopyTextButton));

  CaptureModeSessionTestApi test_api(session);
  ASSERT_TRUE(test_api.GetCaptureLabelWidget());
  ASSERT_TRUE(test_api.GetActionContainerWidget());
  ASSERT_TRUE(test_api.GetCaptureModeBarWidget());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("capture_mode_region_image"),
      /*revision_number=*/0, Shell::GetPrimaryRootWindow()));

  controller->Stop();
}

// Verifies region video capture UI with RecordingTypeMenuView open below the
// split CaptureLabelView record button and NormalCaptureBarView.
// TODO(crbug.com/596065022): Re-enable once pixel goldens are rebaselined.
TEST_P(CaptureModeUiPixelTest, DISABLED_RecordingTypeMenu) {
  std::unique_ptr<aura::Window> background_window =
      CreateContrastingWindow(gfx::Rect(100, 50, 300, 450));

  CaptureModeController* controller =
      StartCaptureSession(CaptureModeSource::kRegion, CaptureModeType::kVideo);
  SelectCaptureModeRegion(GetEventGenerator(), gfx::Rect(150, 80, 420, 260),
                          /*release_mouse=*/true);

  CaptureModeSessionTestApi test_api(controller->capture_mode_session());
  CaptureLabelView* label_view = test_api.GetCaptureLabelView();
  ASSERT_TRUE(label_view);
  ASSERT_TRUE(label_view->IsRecordingTypeDropDownButtonVisible());
  LeftClickOn(label_view->capture_button_container()->drop_down_button());

  views::Widget* recording_type_menu_widget =
      test_api.GetRecordingTypeMenuWidget();
  ASSERT_TRUE(recording_type_menu_widget);

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("capture_mode_recording_type_menu"),
      /*revision_number=*/0, recording_type_menu_widget,
      test_api.GetCaptureLabelWidget(), test_api.GetCaptureModeBarWidget()));

  controller->Stop();
}

// Verifies window capture mode highlighting the hovered window while dimming
// the non-selected window, together with NormalCaptureBarView.
TEST_P(CaptureModeUiPixelTest, WindowCapture) {
  std::unique_ptr<aura::Window> window1 =
      CreateContrastingWindow(gfx::Rect(80, 60, 320, 260), SK_ColorBLUE);
  std::unique_ptr<aura::Window> window2 =
      CreateContrastingWindow(gfx::Rect(440, 120, 280, 240), SK_ColorDKGRAY);

  CaptureModeController* controller =
      StartCaptureSession(CaptureModeSource::kWindow, CaptureModeType::kImage);
  GetEventGenerator()->MoveMouseTo(window1->GetBoundsInScreen().CenterPoint());

  CaptureModeSessionTestApi test_api(controller->capture_mode_session());
  ASSERT_TRUE(test_api.GetCaptureModeBarWidget());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("capture_mode_window"), /*revision_number=*/0,
      window1.get(), window2.get(), test_api.GetCaptureModeBarWidget()));

  controller->Stop();
}

// Verifies ActionButtonContainerView::ErrorView below a selected capture
// region.
TEST_P(CaptureModeUiPixelTest, ActionContainerError) {
  std::unique_ptr<aura::Window> background_window =
      CreateContrastingWindow(gfx::Rect(100, 50, 300, 450));

  CaptureModeController* controller =
      StartCaptureSession(CaptureModeSource::kRegion, CaptureModeType::kImage);
  SelectCaptureModeRegion(GetEventGenerator(), gfx::Rect(150, 80, 420, 260),
                          /*release_mouse=*/true);

  CaptureModeSession* session = nullptr;
  ASSERT_NO_FATAL_FAILURE(GetRealSession(controller, &session));

  CaptureModeSessionTestApi test_api(session);
  views::Widget* action_container_widget = test_api.GetActionContainerWidget();
  ASSERT_TRUE(action_container_widget);
  auto* action_container_view = views::AsViewClass<ActionButtonContainerView>(
      action_container_widget->GetContentsView());
  ASSERT_TRUE(action_container_view);
  action_container_view->ClearContainer();
  session->ShowActionContainerError(l10n_util::GetStringUTF16(
      IDS_ASH_SCREEN_CAPTURE_MORE_ACTIONS_UNAVAILABLE_OFFLINE_ERROR));
  ASSERT_TRUE(test_api.GetActionContainerErrorView());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("capture_mode_action_container_error"),
      /*revision_number=*/0, action_container_widget,
      test_api.GetCaptureLabelWidget(), test_api.GetCaptureModeBarWidget()));

  controller->Stop();
}

// Verifies GameCaptureBarView inside a pre-selected game window.
TEST_P(CaptureModeUiPixelTest, GameCaptureBar) {
  PrefService* active_user_prefs =
      Shell::Get()->session_controller()->GetActivePrefService();
  ASSERT_TRUE(active_user_prefs);
  active_user_prefs->SetBoolean(prefs::kGameDashboardShowWelcomeDialog, false);

  std::unique_ptr<aura::Window> game_window =
      CreateContrastingWindow(gfx::Rect(120, 80, 500, 320));
  game_window->SetProperty(chromeos::kIsGameKey, true);

  CaptureModeController* controller = CaptureModeController::Get();
  controller->StartForGameDashboard(game_window.get());
  ASSERT_TRUE(controller->IsActive());

  CaptureModeSessionTestApi test_api(controller->capture_mode_session());
  ASSERT_TRUE(test_api.GetCaptureModeBarWidget());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("capture_mode_game_bar"), /*revision_number=*/0,
      game_window.get()));

  controller->Stop();
}

// Verifies SunfishCaptureBarView and the Sunfish drag-to-select prompt.
TEST_P(CaptureModeUiPixelTest, SunfishCaptureBar) {
  // Acknowledge the Sunfish disclaimer so the branding-dependent disclaimer
  // dialog does not suppress the capture label widget.
  PrefService* active_user_prefs =
      Shell::Get()->session_controller()->GetActivePrefService();
  ASSERT_TRUE(active_user_prefs);
  SetScannerDisclaimerAcked(*active_user_prefs,
                            ScannerEntryPoint::kSunfishSession);

  std::unique_ptr<aura::Window> background_window =
      CreateContrastingWindow(gfx::Rect(100, 50, 300, 450));

  CaptureModeController* controller = CaptureModeController::Get();
  controller->StartSunfishSession();
  ASSERT_TRUE(controller->IsActive());

  CaptureModeSessionTestApi test_api(controller->capture_mode_session());
  ASSERT_TRUE(test_api.GetCaptureModeBarWidget());
  ASSERT_TRUE(test_api.GetCaptureLabelWidget());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("capture_mode_sunfish_bar"),
      /*revision_number=*/0, test_api.GetCaptureModeBarWidget(),
      test_api.GetCaptureLabelWidget()));

  controller->Stop();
}

// Verifies SearchResultsPanel over a contrasting window/wallpaper boundary
// after navigating away from the loading animation.
TEST_P(CaptureModeUiPixelTest, SearchResultsPanel) {
  std::unique_ptr<aura::Window> background_window =
      CreateContrastingWindow(gfx::Rect(100, 50, 300, 450));

  views::UniqueWidgetPtr panel_widget = SearchResultsPanel::CreateWidget(
      Shell::GetPrimaryRootWindow(), /*is_active=*/false);
  panel_widget->SetBounds(
      gfx::Rect(220, 40, capture_mode::kSearchResultsPanelTotalWidth,
                capture_mode::kSearchResultsPanelTotalHeight));
  panel_widget->Show();

  auto* panel =
      views::AsViewClass<SearchResultsPanel>(panel_widget->GetContentsView());
  ASSERT_TRUE(panel);
  panel->Navigate(GURL("https://example.com"));

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("capture_mode_search_results_panel"),
      /*revision_number=*/0, background_window.get(), panel_widget.get()));
}

// Verifies demo tools KeyComboView and KeyItemView rendering for modifier text
// keys and an icon key over a contrasting window/wallpaper boundary.
TEST_P(CaptureModeUiPixelTest, KeyComboView) {
  std::unique_ptr<aura::Window> background_window =
      CreateContrastingWindow(gfx::Rect(100, 50, 300, 450));

  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.parent = Shell::GetPrimaryRootWindow();
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  params.name = "KeyComboWidget";

  auto key_combo_widget = std::make_unique<views::Widget>(std::move(params));
  KeyComboView* key_combo_view =
      key_combo_widget->SetContentsView(std::make_unique<KeyComboView>());
  key_combo_widget->GetLayer()->SetFillsBoundsOpaquely(false);
  key_combo_view->RefreshView(ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN,
                              ui::VKEY_RIGHT);

  const gfx::Size preferred_size = key_combo_view->GetPreferredSize();
  key_combo_widget->SetBounds(gfx::Rect(400 - preferred_size.width() / 2, 220,
                                        preferred_size.width(),
                                        preferred_size.height()));
  key_combo_widget->Show();

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("capture_mode_key_combo_view"),
      /*revision_number=*/0, key_combo_widget.get()));
}

}  // namespace

}  // namespace ash
