// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_theme_util.h"

#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_manager.h"

#if !BUILDFLAG(IS_ANDROID)
#include <memory>
#include <utility>

#include "base/check.h"
#include "base/scoped_observation.h"
#include "base/supports_user_data.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/themes/theme_service_observer.h"
#include "content/public/browser/web_contents.h"
#include "ui/color/color_provider_source.h"
#include "ui/color/color_provider_utils.h"
#include "ui/native_theme/native_theme.h"
#include "ui/native_theme/native_theme_observer.h"
#endif

namespace glic {

#if !BUILDFLAG(IS_ANDROID)
namespace {

constexpr char kProfileColorProviderSourceKey[] =
    "glic_profile_color_provider_source";

// ColorProviderSource for detached Glic WebContents before they are hosted in
// a widget. Tracks the profile's ThemeService color mode (and OS NativeTheme
// when set to system) so Blink uses the right `prefers-color-scheme` from the
// first navigation.
class GlicProfileColorProviderSource : public ui::ColorProviderSource,
                                       public ThemeServiceObserver,
                                       public ui::NativeThemeObserver,
                                       public base::SupportsUserData::Data {
 public:
  explicit GlicProfileColorProviderSource(Profile& profile) {
    native_theme_observation_.Observe(
        ui::NativeTheme::GetInstanceForNativeUi());
    ThemeService* theme_service = ThemeServiceFactory::GetForProfile(&profile);
    CHECK(theme_service);
    theme_service_observation_.Observe(theme_service);
  }
  GlicProfileColorProviderSource(const GlicProfileColorProviderSource&) =
      delete;
  GlicProfileColorProviderSource& operator=(
      const GlicProfileColorProviderSource&) = delete;
  ~GlicProfileColorProviderSource() override = default;

  // ui::ColorProviderSource:
  const ui::ColorProvider* GetColorProvider() const override {
    return ui::ColorProviderManager::Get().GetColorProviderFor(
        GetColorProviderKey());
  }
  ui::RendererColorMap GetRendererColorMap(
      ui::ColorProviderKey::ColorMode color_mode,
      ui::ColorProviderKey::ForcedColors forced_colors) const override {
    auto key = GetColorProviderKey();
    key.color_mode = color_mode;
    key.forced_colors = forced_colors;
    const ui::ColorProvider* color_provider =
        ui::ColorProviderManager::Get().GetColorProviderFor(key);
    CHECK(color_provider);
    return ui::CreateRendererColorMap(*color_provider);
  }

  // ThemeServiceObserver:
  void OnThemeChanged() override { NotifyColorProviderChanged(); }

  // ui::NativeThemeObserver:
  void OnNativeThemeUpdated(ui::NativeTheme* observed_theme) override {
    DCHECK(native_theme_observation_.IsObservingSource(observed_theme));
    NotifyColorProviderChanged();
  }

 protected:
  // ui::ColorProviderSource:
  ui::ColorProviderKey GetColorProviderKey() const override {
    ui::ColorProviderKey key =
        ui::NativeTheme::GetInstanceForNativeUi()->GetColorProviderKey(nullptr);
    key.color_mode =
        theme_service_observation_.GetSource()->BrowserUsesDarkColors()
            ? ui::ColorProviderKey::ColorMode::kDark
            : ui::ColorProviderKey::ColorMode::kLight;
    return key;
  }

 private:
  base::ScopedObservation<ThemeService, ThemeServiceObserver>
      theme_service_observation_{this};
  base::ScopedObservation<ui::NativeTheme, ui::NativeThemeObserver>
      native_theme_observation_{this};
};

}  // namespace
#endif  // !BUILDFLAG(IS_ANDROID)

SkColor GetGlicBackgroundColor(Profile* profile,
                               const ui::ColorProvider& color_provider) {
#if !BUILDFLAG(IS_ANDROID)
  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile);
  bool use_dark = theme_service->BrowserUsesDarkColors();

  ui::ColorProviderKey key;
  key.color_mode = use_dark ? ui::ColorProviderKey::ColorMode::kDark
                            : ui::ColorProviderKey::ColorMode::kLight;

  const ui::ColorProvider* explicit_color_provider =
      ui::ColorProviderManager::Get().GetColorProviderFor(key);

  return explicit_color_provider->GetColor(kColorGlicBackground);
#else
  return color_provider.GetColor(kColorGlicBackground);
#endif
}

void SetProfileColorProviderSource(Profile* profile,
                                   content::WebContents* web_contents) {
#if !BUILDFLAG(IS_ANDROID)
  CHECK(profile);
  CHECK(web_contents);
  auto source = std::make_unique<GlicProfileColorProviderSource>(*profile);
  // Switch the observed source before replacing UserData so destroying a
  // previous source does not transiently fall back to the default source.
  web_contents->SetColorProviderSource(source.get());
  web_contents->SetUserData(kProfileColorProviderSourceKey, std::move(source));
#endif
}

void RestoreProfileColorProviderSource(content::WebContents* web_contents) {
#if !BUILDFLAG(IS_ANDROID)
  if (!web_contents) {
    return;
  }
  if (auto* source = static_cast<GlicProfileColorProviderSource*>(
          web_contents->GetUserData(kProfileColorProviderSourceKey))) {
    web_contents->SetColorProviderSource(source);
  }
#endif
}

}  // namespace glic
