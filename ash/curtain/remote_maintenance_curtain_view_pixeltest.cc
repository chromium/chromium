// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <tuple>

#include "ash/curtain/remote_maintenance_curtain_view.h"
#include "ash/curtain/security_curtain_controller.h"
#include "ash/curtain/security_curtain_widget_controller.h"
#include "ash/public/cpp/ash_web_view.h"
#include "ash/public/cpp/ash_web_view_factory.h"
#include "ash/public/cpp/oobe_dialog_util.h"
#include "ash/root_window_controller.h"
#include "ash/shell.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_helper.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "ash/test/test_ash_web_view.h"
#include "base/functional/bind.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/chromeos/styles/cros_tokens_color_mappings.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/background.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace ash::curtain {
namespace {

// Mimics AshWebViewImpl by hosting a layer-backed child view with rounded
// corners so the outer AshWebView container does not paint directly.
class FakeCurtainWebView : public TestAshWebView {
 public:
  explicit FakeCurtainWebView(const AshWebView::InitParams& init_params)
      : TestAshWebView(init_params) {
    SetUseDefaultFillLayout(true);

    auto* content = AddChildView(std::make_unique<views::View>());
    content->SetPaintToLayer();
    content->SetBackground(
        views::CreateSolidBackground(cros_tokens::kCrosSysDialogContainer));
    if (init_params.rounded_corners.has_value()) {
      content->layer()->SetRoundedCornerRadius(*init_params.rounded_corners);
      content->layer()->SetIsFastRoundedCorner(true);
    }
  }
  FakeCurtainWebView(const FakeCurtainWebView&) = delete;
  FakeCurtainWebView& operator=(const FakeCurtainWebView&) = delete;
  ~FakeCurtainWebView() override = default;
};

class FakeOobeDialogUtil : public OobeDialogUtil {
 public:
  FakeOobeDialogUtil() = default;
  FakeOobeDialogUtil(const FakeOobeDialogUtil&) = delete;
  FakeOobeDialogUtil& operator=(const FakeOobeDialogUtil&) = delete;
  ~FakeOobeDialogUtil() override = default;

  // OobeDialogUtil:
  int GetShadowElevation() override { return 12; }
  int GetCornerRadius() override { return 24; }
  gfx::Size CalculateDialogSize(const gfx::Size& host_size,
                                int shelf_height,
                                bool is_horizontal) override {
    return gfx::Size(560, 400);
  }
};

class FakeCurtainWebViewFactory : public AshWebViewFactory {
 public:
  FakeCurtainWebViewFactory() = default;
  FakeCurtainWebViewFactory(const FakeCurtainWebViewFactory&) = delete;
  FakeCurtainWebViewFactory& operator=(const FakeCurtainWebViewFactory&) =
      delete;
  ~FakeCurtainWebViewFactory() override = default;

  // AshWebViewFactory:
  std::unique_ptr<AshWebView> Create(
      const AshWebView::InitParams& params) override {
    return std::make_unique<FakeCurtainWebView>(params);
  }
};

class RemoteMaintenanceCurtainViewPixelTest
    : public AshTestBase,
      public testing::WithParamInterface<
          std::tuple</*enable_dark_mode=*/bool, /*enable_system_blur=*/bool>> {
 public:
  RemoteMaintenanceCurtainViewPixelTest() = default;
  RemoteMaintenanceCurtainViewPixelTest(
      const RemoteMaintenanceCurtainViewPixelTest&) = delete;
  RemoteMaintenanceCurtainViewPixelTest& operator=(
      const RemoteMaintenanceCurtainViewPixelTest&) = delete;
  ~RemoteMaintenanceCurtainViewPixelTest() override = default;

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
  }

  std::string GenerateScreenshotName(const std::string& title) override {
    return pixel_test_helper()->GenerateScreenshotName(
        title + (IsDarkModeEnabled() ? "_dark_mode" : "_light_mode"));
  }

  bool IsDarkModeEnabled() const { return std::get<0>(GetParam()); }
  bool IsSystemBlurEnabled() const { return std::get<1>(GetParam()); }

 private:
  FakeOobeDialogUtil oobe_dialog_util_;
  FakeCurtainWebViewFactory web_view_factory_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    RemoteMaintenanceCurtainViewPixelTest,
    testing::Combine(/*enable_dark_mode=*/testing::Bool(),
                     /*enable_system_blur=*/testing::Bool()));

// Verifies RemoteMaintenanceCurtainView rendering: blurred wallpaper, centered
// rounded curtain webview surface, and its ViewDecoration drop shadow.
TEST_P(RemoteMaintenanceCurtainViewPixelTest, DefaultCurtain) {
  SecurityCurtainController::InitParams init_params(
      base::BindRepeating([]() -> std::unique_ptr<views::View> {
        return std::make_unique<RemoteMaintenanceCurtainView>();
      }));
  init_params.mute_audio_output_after = base::TimeDelta::Max();
  init_params.mute_audio_input = false;
  init_params.disable_camera_access = false;
  init_params.disable_input_devices = false;

  SecurityCurtainController& controller =
      Shell::Get()->security_curtain_controller();
  controller.Enable(std::move(init_params));

  SecurityCurtainWidgetController* widget_controller =
      Shell::GetPrimaryRootWindowController()
          ->security_curtain_widget_controller();
  ASSERT_TRUE(widget_controller);

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("remote_maintenance_curtain"),
      /*revision_number=*/0, &widget_controller->GetWidget()));

  controller.Disable();
}

}  // namespace
}  // namespace ash::curtain
