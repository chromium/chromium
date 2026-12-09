// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/ui/actor_overlay_handler.h"

#include "base/memory/scoped_refptr.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller.h"
#include "chrome/browser/actor/ui/test_support/fake_actor_overlay_page.h"
#include "chrome/browser/actor/ui/test_support/mock_actor_ui_tab_controller.h"
#include "chrome/browser/themes/custom_theme_supplier.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/color/chrome_color_mixer.h"
#include "chrome/browser/ui/color/material_chrome_color_mixer.h"
#include "chrome/browser/ui/webui/util/webui_util_desktop.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/color/color_id.h"
#include "ui/color/color_mixer.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_recipe.h"
#include "ui/color/ref_color_mixer.h"
#include "ui/color/sys_color_mixer.h"
#include "ui/gfx/color_utils.h"

namespace actor::ui {
namespace {

using ::testing::_;
using ::testing::Return;

class ActorOverlayHandlerTest : public testing::Test {
 public:
  ActorOverlayHandlerTest() {
    profile_ = TestingProfile::Builder().Build();
    web_contents_ = content::WebContents::Create(
        content::WebContents::CreateParams(profile_.get()));
    handler_ = std::make_unique<ActorOverlayHandler>(
        fake_page_.BindAndGetRemote(),
        handler_remote_.BindNewPipeAndPassReceiver(), web_contents_.get());
    MockActorUiTabController::SetupDefaultBrowserWindow(
        mock_tab_, mock_browser_window_interface_, user_data_host_);

    mock_actor_ui_tab_controller_.emplace(mock_tab_);
    webui::SetTabInterface(web_contents_.get(), &mock_tab_);
  }

  MockActorUiTabController* mock_actor_ui_tab_controller() {
    return &mock_actor_ui_tab_controller_.value();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  FakeActorOverlayPage fake_page_;
  mojo::Remote<mojom::ActorOverlayPageHandler> handler_remote_;
  std::unique_ptr<TestingProfile> profile_;
  ::ui::UnownedUserDataHost user_data_host_;
  tabs::MockTabInterface mock_tab_;
  MockBrowserWindowInterface mock_browser_window_interface_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<ActorOverlayHandler> handler_;
  std::optional<MockActorUiTabController> mock_actor_ui_tab_controller_;
};

TEST_F(ActorOverlayHandlerTest, OnHoverStatusChanged) {
  EXPECT_CALL(*mock_actor_ui_tab_controller(), OnOverlayHoverStatusChanged)
      .Times(2);
  handler_->OnHoverStatusChanged(true);
  handler_->OnHoverStatusChanged(false);
  // Verify that if the same hover status is sent, we return early and don't
  // call the tab controller's OnOverlayHoverStatusChanged function.
  handler_->OnHoverStatusChanged(false);
}

TEST_F(ActorOverlayHandlerTest, GetCurrentBorderGlowVisibility) {
  base::test::TestFuture<bool> future;
  UiTabState ui_tab_state;

  ui_tab_state.actor_overlay.border_glow_visible = true;
  EXPECT_CALL(*mock_actor_ui_tab_controller(), GetCurrentUiTabState())
      .WillOnce(Return(ui_tab_state));
  handler_->GetCurrentBorderGlowVisibility(future.GetCallback());
  EXPECT_TRUE(future.Take());

  ui_tab_state.actor_overlay.border_glow_visible = false;
  EXPECT_CALL(*mock_actor_ui_tab_controller(), GetCurrentUiTabState())
      .WillOnce(Return(ui_tab_state));
  handler_->GetCurrentBorderGlowVisibility(future.GetCallback());
  EXPECT_FALSE(future.Take());
}

TEST_F(ActorOverlayHandlerTest, SetScrimBackground) {
  handler_->SetOverlayBackground(true);
  fake_page_.FlushForTesting();

  EXPECT_TRUE(fake_page_.is_scrim_background_visible());
  EXPECT_EQ(fake_page_.scrim_background_call_count(), 1);

  handler_->SetOverlayBackground(false);
  fake_page_.FlushForTesting();

  EXPECT_FALSE(fake_page_.is_scrim_background_visible());
  EXPECT_EQ(fake_page_.scrim_background_call_count(), 2);
}

TEST_F(ActorOverlayHandlerTest, SetBorderGlowVisibility) {
  handler_->SetBorderGlowVisibility(true);
  fake_page_.FlushForTesting();

  EXPECT_TRUE(fake_page_.is_border_glow_visible());
  EXPECT_EQ(fake_page_.border_glow_call_count(), 1);

  handler_->SetBorderGlowVisibility(false);
  fake_page_.FlushForTesting();

  EXPECT_FALSE(fake_page_.is_border_glow_visible());
  EXPECT_EQ(fake_page_.border_glow_call_count(), 2);
}

TEST_F(ActorOverlayHandlerTest, SetCursorChip) {
  handler_->SetCursorChip("Searching for shoes");
  fake_page_.FlushForTesting();
  EXPECT_EQ(fake_page_.cursor_chip_text(), "Searching for shoes");

  handler_->SetCursorChip("");
  fake_page_.FlushForTesting();
  EXPECT_EQ(fake_page_.cursor_chip_text(), "");
  EXPECT_EQ(fake_page_.cursor_chip_call_count(), 2);
}

TEST_F(ActorOverlayHandlerTest, OnThemeChanged) {
  // Setting up the first time calls set theme once so we reset the counters.
  fake_page_.FlushForTesting();
  fake_page_.ResetCounters();
  // Flag off
  {
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndDisableFeature(features::kActorUiThemed);
    webui::GetNativeThemeDeprecated(web_contents_.get())
        ->NotifyOnNativeThemeUpdated();
    fake_page_.FlushForTesting();

    EXPECT_EQ(fake_page_.theme_call_count(), 0);
  }
  // Flag on
  {
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndEnableFeatureWithParameters(features::kActorUiThemed,
                                                       {});
    webui::GetNativeThemeDeprecated(web_contents_.get())
        ->NotifyOnNativeThemeUpdated();
    fake_page_.FlushForTesting();

    EXPECT_EQ(fake_page_.theme_call_count(), 1);
    const mojom::Theme* theme = fake_page_.last_theme();
    ASSERT_TRUE(theme);
    const ::ui::ColorProvider& color_provider =
        web_contents_->GetColorProvider();
    EXPECT_EQ(theme->chip_background_color,
              color_provider.GetColor(kColorActorUiChipBackground));
    EXPECT_EQ(theme->chip_foreground_color,
              color_provider.GetColor(kColorActorUiChipForeground));
  }
}

TEST_F(ActorOverlayHandlerTest, MoveCursorTo) {
  base::test::TestFuture<void> future;
  gfx::Point point(100, 200);

  handler_->MoveCursorTo(point, future.GetCallback());
  fake_page_.FlushForTesting();
  EXPECT_TRUE(future.Wait());

  EXPECT_EQ(fake_page_.move_cursor_call_count(), 1);
  EXPECT_EQ(fake_page_.last_cursor_point(), point);
}

TEST_F(ActorOverlayHandlerTest, HandlesNullTab) {
  // Verify that when the tab controller is null, we don't send the hover status
  // change.
  webui::SetTabInterface(web_contents_.get(), nullptr);
  EXPECT_CALL(*mock_actor_ui_tab_controller(), OnOverlayHoverStatusChanged)
      .Times(0);
  handler_->OnHoverStatusChanged(true);

  // Verify that when the tab controller is null, we don't try to receive the
  // current border glow visibility state.
  base::test::TestFuture<bool> future;
  EXPECT_CALL(*mock_actor_ui_tab_controller(), GetCurrentUiTabState()).Times(0);
  handler_->GetCurrentBorderGlowVisibility(future.GetCallback());
  EXPECT_FALSE(future.Take());
}

TEST_F(ActorOverlayHandlerTest, TriggerClickAnimation) {
  base::test::TestFuture<void> future;

  handler_->TriggerClickAnimation(future.GetCallback());
  fake_page_.FlushForTesting();

  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(fake_page_.trigger_click_animation_call_count(), 1);
}

// Builds a ColorProvider that mimics a custom theme (e.g. an extension theme)
// with the given frame color. Custom themes skip the material overrides, so
// the Actor UI colors come from AddChromeColorMixer().
void InitCustomThemeColorProvider(::ui::ColorProvider& provider,
                                  SkColor frame_color) {
  using ThemeType = ::ui::ColorProviderKey::ThemeInitializerSupplier::ThemeType;
  ::ui::ColorProviderKey key;
  key.custom_theme =
      base::MakeRefCounted<CustomThemeSupplier>(ThemeType::kExtension);
  ::ui::AddRefColorMixer(&provider, key);
  ::ui::AddSysColorMixer(&provider, key);
  AddChromeColorMixer(&provider, key);
  AddMaterialChromeColorMixer(&provider, key);
  provider.AddMixer()[::ui::kColorFrameActive] = {frame_color};
}

TEST(ActorUiThemeColorTest, ActorUiColorsFallBackForNearBlackCustomTheme) {
  ::ui::ColorProvider provider;
  InitCustomThemeColorProvider(provider, SK_ColorBLACK);

  const SkColor expected_border_color =
      provider.GetColor(::ui::kColorSysActorUiBorder);
  const SkColor expected_glow_color =
      provider.GetColor(::ui::kColorSysActorUiGradientEnd);

  EXPECT_EQ(provider.GetColor(kColorActorUiHandoffButtonBorder),
            expected_border_color);
  EXPECT_EQ(provider.GetColor(kColorActorUiOverlayBorder),
            expected_border_color);
  EXPECT_EQ(provider.GetColor(kColorActorUiMagicCursor), expected_border_color);
  EXPECT_EQ(provider.GetColor(kColorActorUiOverlayBorderGlow),
            expected_glow_color);
  EXPECT_EQ(provider.GetColor(kColorActorUiChipBackground),
            provider.GetColor(::ui::kColorSysPrimary));
  EXPECT_EQ(provider.GetColor(kColorActorUiChipForeground), SK_ColorWHITE);
}

TEST(ActorUiThemeColorTest, ActorUiColorsFallBackForNearWhiteCustomTheme) {
  ::ui::ColorProvider provider;
  InitCustomThemeColorProvider(provider, SK_ColorWHITE);

  const SkColor expected_border_color =
      provider.GetColor(::ui::kColorSysActorUiBorder);
  const SkColor expected_glow_color =
      provider.GetColor(::ui::kColorSysActorUiGradientEnd);

  EXPECT_EQ(provider.GetColor(kColorActorUiHandoffButtonBorder),
            expected_border_color);
  EXPECT_EQ(provider.GetColor(kColorActorUiOverlayBorder),
            expected_border_color);
  EXPECT_EQ(provider.GetColor(kColorActorUiMagicCursor), expected_border_color);
  EXPECT_EQ(provider.GetColor(kColorActorUiOverlayBorderGlow),
            expected_glow_color);
  EXPECT_EQ(provider.GetColor(kColorActorUiChipBackground),
            provider.GetColor(::ui::kColorSysPrimary));
  EXPECT_EQ(provider.GetColor(kColorActorUiChipForeground), SK_ColorWHITE);
}

TEST(ActorUiThemeColorTest, ActorUiColorsUseFrameColorForMidToneCustomTheme) {
  constexpr SkColor kCustomFrameColor = SkColorSetRGB(0x20, 0x70, 0x40);
  ::ui::ColorProvider provider;
  InitCustomThemeColorProvider(provider, kCustomFrameColor);

  EXPECT_EQ(provider.GetColor(kColorActorUiHandoffButtonBorder),
            kCustomFrameColor);
  EXPECT_EQ(provider.GetColor(kColorActorUiOverlayBorder), kCustomFrameColor);
  EXPECT_EQ(provider.GetColor(kColorActorUiMagicCursor), kCustomFrameColor);
  EXPECT_EQ(provider.GetColor(kColorActorUiOverlayBorderGlow),
            kCustomFrameColor);
  EXPECT_EQ(provider.GetColor(kColorActorUiChipBackground), kCustomFrameColor);
  EXPECT_EQ(provider.GetColor(kColorActorUiChipForeground), SK_ColorWHITE);
}

TEST(ActorUiThemeColorTest,
     ActorUiChipForegroundUsesDarkTextForLightCustomTheme) {
  constexpr SkColor kLightFrameColor = SkColorSetRGB(0x90, 0xEE, 0x90);
  ::ui::ColorProvider provider;
  InitCustomThemeColorProvider(provider, kLightFrameColor);

  EXPECT_EQ(provider.GetColor(kColorActorUiChipBackground), kLightFrameColor);
  EXPECT_EQ(provider.GetColor(kColorActorUiChipForeground), SK_ColorBLACK);
}

// #7E7E7E is just darker than the color_utils::IsDark() luminance midpoint,
// where white text gives only about 4.1:1. The chip text must still reach
// color_utils::kMinimumReadableContrastRatio.
TEST(ActorUiThemeColorTest,
     ActorUiChipForegroundMeetsMinimumContrastForGrayFrame) {
  constexpr SkColor kGrayFrameColor = SkColorSetRGB(0x7E, 0x7E, 0x7E);
  ::ui::ColorProvider provider;
  InitCustomThemeColorProvider(provider, kGrayFrameColor);

  const SkColor background = provider.GetColor(kColorActorUiChipBackground);
  EXPECT_EQ(background, kGrayFrameColor);
  EXPECT_GE(color_utils::GetContrastRatio(
                provider.GetColor(kColorActorUiChipForeground), background),
            color_utils::kMinimumReadableContrastRatio);
}

TEST(ActorUiThemeColorTest, ActorUiChipUsesMaterialPrimaryColors) {
  for (const auto color_mode : {::ui::ColorProviderKey::ColorMode::kLight,
                                ::ui::ColorProviderKey::ColorMode::kDark}) {
    SCOPED_TRACE(color_mode == ::ui::ColorProviderKey::ColorMode::kDark
                     ? "dark"
                     : "light");
    ::ui::ColorProvider provider;
    ::ui::ColorProviderKey key;
    key.color_mode = color_mode;
    ::ui::AddRefColorMixer(&provider, key);
    ::ui::AddSysColorMixer(&provider, key);
    AddChromeColorMixer(&provider, key);
    AddMaterialChromeColorMixer(&provider, key);

    EXPECT_EQ(provider.GetColor(kColorActorUiChipBackground),
              provider.GetColor(::ui::kColorSysPrimary));
    EXPECT_EQ(provider.GetColor(kColorActorUiChipForeground),
              provider.GetColor(::ui::kColorSysOnPrimary));
  }
}

}  // namespace
}  // namespace actor::ui
