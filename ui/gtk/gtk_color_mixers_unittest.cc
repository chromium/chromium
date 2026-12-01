// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gtk/gtk_color_mixers.h"

#include <glib-object.h>
#include <glib.h>

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/color/color_id.h"
#include "ui/color/color_mixers.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_utils.h"
#include "ui/color/dynamic_color/palette.h"
#include "ui/color/dynamic_color/palette_factory.h"
#include "ui/color/system_theme.h"
#include "ui/gfx/color_utils.h"
#include "ui/gtk/gtk_compat.h"
#include "ui/gtk/gtk_util.h"

namespace gtk {

namespace {

using ColorMode = ui::ColorProviderKey::ColorMode;

class GtkColorMixersTest : public testing::Test {
 protected:
  void SetUp() override {
    settings_ = GetDefaultGtkSettings();
    ASSERT_TRUE(settings_);
    gchar* theme_name = nullptr;
    g_object_get(settings_, "gtk-theme-name", &theme_name,
                 "gtk-application-prefer-dark-theme", &original_prefer_dark_,
                 nullptr);
    original_theme_name_ = theme_name ? theme_name : "";
    g_free(theme_name);
  }

  void TearDown() override {
    g_object_set(settings_, "gtk-theme-name", original_theme_name_.c_str(),
                 "gtk-application-prefer-dark-theme", original_prefer_dark_,
                 nullptr);
    ClearStyleColorCache();
  }

  // Selects GTK's built-in Adwaita theme, in its dark or light variant.
  void UseAdwaita(bool dark) {
    g_object_set(settings_, "gtk-theme-name", "Adwaita",
                 "gtk-application-prefer-dark-theme", dark, nullptr);
    ClearStyleColorCache();
  }

  // Builds a provider like the production pipeline: the core UI mixers
  // followed by the GTK mixer. Like `NativeThemeGtk`, `accent_color` is also
  // used as the user color that seeds the Material palettes.
  std::unique_ptr<ui::ColorProvider> CreateProvider(
      ColorMode color_mode,
      std::optional<SkColor> accent_color = std::nullopt) {
    ui::ColorProviderKey key;
    key.color_mode = color_mode;
    key.system_theme = ui::SystemTheme::kGtk;
    key.user_color = accent_color;
    key.user_color_source = ui::ColorProviderKey::UserColorSource::kAccent;
    auto provider = std::make_unique<ui::ColorProvider>();
    ui::AddColorMixers(provider.get(), key);
    AddGtkNativeColorMixer(provider.get(), key, accent_color);
    return provider;
  }

  void ExpectReadable(const ui::ColorProvider& provider,
                      ui::ColorId foreground,
                      ui::ColorId background) {
    const SkColor bg = provider.GetColor(background);
    const SkColor fg =
        color_utils::GetResultingPaintColor(provider.GetColor(foreground), bg);
    EXPECT_GE(color_utils::GetContrastRatio(fg, bg),
              color_utils::kMinimumReadableContrastRatio)
        << ui::ColorIdName(foreground) << " " << ui::SkColorName(fg) << " on "
        << ui::ColorIdName(background) << " " << ui::SkColorName(bg);
  }

  // Content text is painted on Material surfaces (WebUI cards, Views dialogs),
  // which follow the color mode rather than the GTK theme.
  void ExpectContentReadable(const ui::ColorProvider& provider) {
    for (ui::ColorId surface :
         {ui::kColorSysSurface, ui::kColorDialogBackground}) {
      ExpectReadable(provider, ui::kColorPrimaryForeground, surface);
      ExpectReadable(provider, ui::kColorSecondaryForeground, surface);
      ExpectReadable(provider, ui::kColorButtonForeground, surface);
      ExpectReadable(provider, ui::kColorLabelForeground, surface);
      // chrome://settings links use kColorLinkForegroundDefault.
      ExpectReadable(provider, ui::kColorLinkForegroundDefault, surface);
    }
    ExpectReadable(provider, ui::kColorDialogForeground,
                   ui::kColorDialogBackground);
  }

  // Tabs and toolbar text are painted on GTK surfaces and must stay readable.
  void ExpectToolbarReadable(const ui::ColorProvider& provider) {
    ExpectReadable(provider, ui::kColorTabForegroundSelected,
                   ui::kColorNativeToolbarBackground);
    ExpectReadable(provider, ui::kColorNativeLabelForeground,
                   ui::kColorNativeToolbarBackground);
  }

 private:
  raw_ptr<GtkSettings> settings_ = nullptr;
  std::string original_theme_name_;
  gboolean original_prefer_dark_ = FALSE;
};

}  // namespace

// Regression tests for crbug.com/565897998: chrome://settings text must be
// readable with GTK colors. `NativeThemeGtk` derives the color mode from the
// GTK theme, so the color mode always matches the GTK palette.
TEST_F(GtkColorMixersTest, DarkThemeDarkModeReadable) {
  UseAdwaita(/*dark=*/true);
  auto provider = CreateProvider(ColorMode::kDark);
  ASSERT_TRUE(color_utils::IsDark(
      provider->GetColor(ui::kColorNativeToolbarBackground)));
  ExpectContentReadable(*provider);
  ExpectToolbarReadable(*provider);
}

TEST_F(GtkColorMixersTest, LightThemeLightModeReadable) {
  UseAdwaita(/*dark=*/false);
  auto provider = CreateProvider(ColorMode::kLight);
  ASSERT_FALSE(color_utils::IsDark(
      provider->GetColor(ui::kColorNativeToolbarBackground)));
  ExpectContentReadable(*provider);
  ExpectToolbarReadable(*provider);
}

// When the GTK theme matches the color mode, the GTK colors are still used.
TEST_F(GtkColorMixersTest, MatchingPaletteUsesGtkColors) {
  for (bool dark : {false, true}) {
    SCOPED_TRACE(dark ? "dark" : "light");
    UseAdwaita(dark);
    auto provider = CreateProvider(dark ? ColorMode::kDark : ColorMode::kLight);
    EXPECT_EQ(provider->GetColor(ui::kColorPrimaryForeground),
              provider->GetColor(ui::kColorNativeLabelForeground));
    EXPECT_EQ(provider->GetColor(ui::kColorTabForegroundSelected),
              provider->GetColor(ui::kColorNativeLabelForeground));
    // Secondary text contrast is up to the theme here (Adwaita-dark's
    // label:disabled color is just under 4.5:1), so only check primary text.
    ExpectReadable(*provider, ui::kColorPrimaryForeground,
                   ui::kColorSysSurface);
    ExpectReadable(*provider, ui::kColorPrimaryForeground,
                   ui::kColorPrimaryBackground);
    ExpectToolbarReadable(*provider);
  }
}

// Regression test for crbug.com/41486474: themes like Orchis give the window
// a translucent background, which must not reach BlendForMinContrast() (it
// DCHECKs on non-opaque backgrounds).
TEST_F(GtkColorMixersTest, TranslucentWindowBackground) {
  UseAdwaita(/*dark=*/false);
  base::ScopedClosureRunner css = AddGlobalCssForTesting(
      "window.background { background: rgba(246, 246, 246, 0.867); }");
  ClearStyleColorCache();
  auto provider = CreateProvider(ColorMode::kLight);
  EXPECT_EQ(SkColorGetA(provider->GetColor(ui::kColorPrimaryBackground)),
            SK_AlphaOPAQUE);
  ExpectReadable(*provider, ui::kColorPrimaryForeground,
                 ui::kColorPrimaryBackground);
}

// Regression test for crbug.com/571161438: focus rings and tab hover used
// Chrome's baseline blue instead of the GTK accent color. The GTK mixer must
// not clobber the Material colors generated from the accent.
TEST_F(GtkColorMixersTest, MaterialColorsFollowAccent) {
  // Yaru's default orange.
  constexpr SkColor kAccent = SkColorSetRGB(0xE9, 0x54, 0x20);
  const std::unique_ptr<ui::Palette> palette = ui::GeneratePalette(
      kAccent, ui::ColorProviderKey::SchemeVariant::kTonalSpot);
  const ui::TonalPalette& primary = palette->primary();
  for (bool dark : {false, true}) {
    SCOPED_TRACE(dark ? "dark" : "light");
    UseAdwaita(dark);
    auto provider =
        CreateProvider(dark ? ColorMode::kDark : ColorMode::kLight, kAccent);
    EXPECT_EQ(provider->GetColor(ui::kColorAccent), kAccent);
    EXPECT_EQ(provider->GetColor(ui::kColorRefPrimary40), primary.get(40));
    EXPECT_EQ(provider->GetColor(ui::kColorSysPrimary),
              primary.get(dark ? 80 : 40));
    EXPECT_EQ(provider->GetColor(ui::kColorSysStateFocusRing),
              primary.get(dark ? 80 : 40));
    EXPECT_EQ(provider->GetColor(ui::kColorFocusableBorderFocused),
              primary.get(dark ? 80 : 40));
  }
}

// Regression test for crbug.com/40777195: the toggle track came from GTK's
// toggle button background while the thumb kept its Material color, so in
// Adwaita-dark the "on" thumb almost disappeared into the track.
TEST_F(GtkColorMixersTest, ToggleButtonThumbVisibleOnTrack) {
  for (bool dark : {false, true}) {
    SCOPED_TRACE(dark ? "dark" : "light");
    UseAdwaita(dark);
    auto provider = CreateProvider(dark ? ColorMode::kDark : ColorMode::kLight);
    const SkColor track = provider->GetColor(ui::kColorToggleButtonTrackOn);
    const SkColor thumb = color_utils::GetResultingPaintColor(
        provider->GetColor(ui::kColorToggleButtonThumbOn), track);
    EXPECT_GE(color_utils::GetContrastRatio(thumb, track),
              color_utils::kMinimumVisibleContrastRatio)
        << ui::SkColorName(thumb) << " on " << ui::SkColorName(track);
  }
}

}  // namespace gtk
