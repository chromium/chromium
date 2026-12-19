// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/test/pixel/ash_pixel_test_helper.h"

#include <optional>
#include <utility>

#include "ash/constants/ash_pref_names.h"
#include "ash/login/login_screen_controller.h"
#include "ash/public/cpp/shelf_types.h"
#include "ash/root_window_controller.h"
#include "ash/shelf/shelf.h"
#include "ash/shell.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "base/i18n/rtl.h"
#include "chromeos/constants/chromeos_features.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/known_user.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/size.h"
#include "ui/native_theme/native_theme.h"
#include "ui/native_theme/os_settings_provider_ash.h"

namespace ash {
namespace {

class ConfigurablePixelTestBase : public AshTestBase {
 public:
  explicit ConfigurablePixelTestBase(pixel_test::InitParams init_params)
      : init_params_(std::move(init_params)) {}
  ConfigurablePixelTestBase(const ConfigurablePixelTestBase&) = delete;
  ConfigurablePixelTestBase& operator=(const ConfigurablePixelTestBase&) =
      delete;
  ~ConfigurablePixelTestBase() override = default;

  // AshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override {
    return init_params_;
  }

 private:
  const pixel_test::InitParams init_params_;
};

class ConfigurableNoSessionPixelTestBase : public NoSessionAshTestBase {
 public:
  explicit ConfigurableNoSessionPixelTestBase(
      pixel_test::InitParams init_params)
      : init_params_(std::move(init_params)) {}
  ConfigurableNoSessionPixelTestBase(
      const ConfigurableNoSessionPixelTestBase&) = delete;
  ConfigurableNoSessionPixelTestBase& operator=(
      const ConfigurableNoSessionPixelTestBase&) = delete;
  ~ConfigurableNoSessionPixelTestBase() override = default;

  // NoSessionAshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override {
    return init_params_;
  }

 private:
  const pixel_test::InitParams init_params_;
};

class DefaultPixelParamsTest : public ConfigurablePixelTestBase {
 public:
  DefaultPixelParamsTest() : ConfigurablePixelTestBase({}) {}
};

TEST_F(DefaultPixelParamsTest, AppliesExpectedDefaults) {
  EXPECT_TRUE(pixel_test_helper()->IsDarkModeEnabled());
  EXPECT_TRUE(pixel_test_helper()->IsSystemBlurEnabled());
  EXPECT_FALSE(pixel_test_helper()->IsRtlEnabled());
  EXPECT_FALSE(pixel_test_helper()->IsTabletModeEnabled());

  EXPECT_TRUE(DarkLightModeControllerImpl::Get()->IsDarkModeEnabled());
  EXPECT_EQ(ui::NativeTheme::PreferredColorScheme::kDark,
            ui::OsSettingsProviderAsh::GetInstance()->PreferredColorScheme());
  EXPECT_TRUE(chromeos::features::IsSystemBlurEnabled());
  EXPECT_FALSE(base::i18n::IsRTL());
  EXPECT_FALSE(display::Screen::Get()->InTabletMode());
  EXPECT_EQ(ShelfAlignment::kBottom, GetPrimaryShelf()->alignment());
  EXPECT_EQ("sample", GenerateScreenshotName("sample"));
}

class LightModePixelParamsTest : public ConfigurablePixelTestBase {
 public:
  LightModePixelParamsTest()
      : ConfigurablePixelTestBase(
            {.color_mode = pixel_test::ColorMode::kLight}) {}
};

TEST_F(LightModePixelParamsTest, AppliesLightModeAndPersistsAcrossLogin) {
  EXPECT_FALSE(pixel_test_helper()->IsDarkModeEnabled());
  EXPECT_FALSE(DarkLightModeControllerImpl::Get()->IsDarkModeEnabled());
  EXPECT_EQ(ui::NativeTheme::PreferredColorScheme::kLight,
            ui::OsSettingsProviderAsh::GetInstance()->PreferredColorScheme());

  // Re-stabilizing UI on user login must preserve Light mode instead of
  // reverting back to Dark mode.
  SimulateUserLogin(AccountId::FromUserEmail("user2@example.com"));
  EXPECT_FALSE(DarkLightModeControllerImpl::Get()->IsDarkModeEnabled());
}

class NoSessionLightModePixelParamsTest
    : public ConfigurableNoSessionPixelTestBase {
 public:
  NoSessionLightModePixelParamsTest()
      : ConfigurableNoSessionPixelTestBase(
            {.color_mode = pixel_test::ColorMode::kLight}) {}
};

TEST_F(NoSessionLightModePixelParamsTest,
       AppliesLightModeBeforeAndAfterUserLogin) {
  EXPECT_FALSE(DarkLightModeControllerImpl::Get()->IsDarkModeEnabled());
  EXPECT_EQ(ui::NativeTheme::PreferredColorScheme::kLight,
            ui::OsSettingsProviderAsh::GetInstance()->PreferredColorScheme());

  // Focusing a user pod on the login screen must not overwrite the configured
  // light mode with the focused user's dark preference.
  const AccountId account_id = AccountId::FromUserEmail("user1@example.com");
  user_manager::KnownUser(local_state())
      .SetBooleanPref(account_id, prefs::kDarkModeEnabled, true);
  auto* dispatcher = Shell::Get()->login_screen_controller()->data_dispatcher();
  dispatcher->NotifyFocusPod(account_id);
  EXPECT_FALSE(DarkLightModeControllerImpl::Get()->IsDarkModeEnabled());
  dispatcher->NotifyFocusPod(EmptyAccountId());
  EXPECT_FALSE(DarkLightModeControllerImpl::Get()->IsDarkModeEnabled());

  SimulateUserLogin(account_id);
  EXPECT_FALSE(DarkLightModeControllerImpl::Get()->IsDarkModeEnabled());
}

class DisabledBlurAndRtlPixelParamsTest : public ConfigurablePixelTestBase {
 public:
  DisabledBlurAndRtlPixelParamsTest()
      : ConfigurablePixelTestBase(
            {.system_blur_enabled = false, .under_rtl = true}) {}
};

TEST_F(DisabledBlurAndRtlPixelParamsTest, AppliesNoBlurAndRtl) {
  EXPECT_FALSE(pixel_test_helper()->IsSystemBlurEnabled());
  EXPECT_TRUE(pixel_test_helper()->IsRtlEnabled());
  EXPECT_FALSE(chromeos::features::IsSystemBlurEnabled());
  EXPECT_TRUE(base::i18n::IsRTL());
  EXPECT_EQ("sample_without_system_blur", GenerateScreenshotName("sample"));
}

class ExplicitLtrAndBlurPixelParamsTest : public ConfigurablePixelTestBase {
 public:
  ExplicitLtrAndBlurPixelParamsTest()
      : ConfigurablePixelTestBase(
            {.system_blur_enabled = true, .under_rtl = false}) {}
};

TEST_F(ExplicitLtrAndBlurPixelParamsTest, ExplicitFalseRtlStaysLtr) {
  EXPECT_FALSE(pixel_test_helper()->IsRtlEnabled());
  EXPECT_FALSE(base::i18n::IsRTL());
  EXPECT_TRUE(pixel_test_helper()->IsSystemBlurEnabled());
  EXPECT_TRUE(chromeos::features::IsSystemBlurEnabled());
  EXPECT_EQ("sample_with_system_blur", GenerateScreenshotName("sample"));
}

class DisplayAndShelfPixelParamsTest : public ConfigurablePixelTestBase {
 public:
  DisplayAndShelfPixelParamsTest()
      : ConfigurablePixelTestBase({.display_spec = "1200x800*2,1000x700*1",
                                   .shelf_alignment = ShelfAlignment::kLeft}) {}
};

TEST_F(DisplayAndShelfPixelParamsTest,
       AppliesMultiDisplaySpecAndShelfAlignment) {
  ASSERT_EQ(2u, Shell::GetAllRootWindowControllers().size());
  EXPECT_EQ(gfx::Size(600, 400), GetPrimaryDisplay().size());
  EXPECT_FLOAT_EQ(2.0f, GetPrimaryDisplay().device_scale_factor());
  EXPECT_EQ(gfx::Size(1000, 700), GetSecondaryDisplay().size());
  EXPECT_FLOAT_EQ(1.0f, GetSecondaryDisplay().device_scale_factor());

  for (RootWindowController* controller :
       Shell::GetAllRootWindowControllers()) {
    EXPECT_EQ(ShelfAlignment::kLeft, controller->shelf()->alignment());
  }

  // Runtime display overrides made inside a test must preserve the configured
  // shelf alignment immediately via prefs, and must not be clobbered when
  // `SimulateUserLogin()` re-runs `StabilizeUi()`.
  UpdateDisplay("900x600");
  EXPECT_EQ(gfx::Size(900, 600), GetPrimaryDisplay().size());
  EXPECT_EQ(ShelfAlignment::kLeft, GetPrimaryShelf()->alignment());

  SimulateUserLogin(AccountId::FromUserEmail("user2@example.com"));
  EXPECT_EQ(gfx::Size(900, 600), GetPrimaryDisplay().size());
  EXPECT_EQ(ShelfAlignment::kLeft, GetPrimaryShelf()->alignment());
}

class TabletModePixelParamsTest : public ConfigurablePixelTestBase {
 public:
  TabletModePixelParamsTest()
      : ConfigurablePixelTestBase(
            {.tablet_mode_enabled = true,
             .display_spec = "1200x800",
             .shelf_alignment = ShelfAlignment::kBottom}) {}
};

TEST_F(TabletModePixelParamsTest, AppliesTabletModeWithBottomShelf) {
  EXPECT_TRUE(pixel_test_helper()->IsTabletModeEnabled());
  EXPECT_TRUE(display::Screen::Get()->InTabletMode());
  EXPECT_EQ(gfx::Size(1200, 800), GetPrimaryDisplay().size());
  EXPECT_EQ(ShelfAlignment::kBottom, GetPrimaryShelf()->alignment());
}

TEST(AshPixelTestInitParamsTest, IsValidInitParams) {
  EXPECT_TRUE(pixel_test::IsValidInitParams({}));
  EXPECT_TRUE(pixel_test::IsValidInitParams(
      {.tablet_mode_enabled = true,
       .shelf_alignment = ShelfAlignment::kBottom}));
  EXPECT_TRUE(pixel_test::IsValidInitParams(
      {.tablet_mode_enabled = false,
       .shelf_alignment = ShelfAlignment::kLeft}));
  EXPECT_TRUE(
      pixel_test::IsValidInitParams({.display_spec = "800x600*1,1200x800*2"}));

  // Non-bottom shelf alignment is invalid in tablet mode.
  EXPECT_FALSE(pixel_test::IsValidInitParams(
      {.tablet_mode_enabled = true, .shelf_alignment = ShelfAlignment::kLeft}));
  EXPECT_FALSE(pixel_test::IsValidInitParams(
      {.tablet_mode_enabled = true,
       .shelf_alignment = ShelfAlignment::kRight}));

  // Empty display_spec is invalid.
  EXPECT_FALSE(pixel_test::IsValidInitParams({.display_spec = ""}));
}

}  // namespace
}  // namespace ash
