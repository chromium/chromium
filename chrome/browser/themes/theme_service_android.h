// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_THEMES_THEME_SERVICE_ANDROID_H_
#define CHROME_BROWSER_THEMES_THEME_SERVICE_ANDROID_H_

#include <optional>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/themes/theme_service.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-forward.h"

class Profile;
class ThemeHelper;

// A subclass of ThemeService whose browser color scheme is backed by the
// Android app's light / dark theme setting rather than a profile pref, and
// which forwards color theme changes to Android's
// NtpCustomizationConfigManager.
class ThemeServiceAndroid final : public ThemeService {
 public:
  ThemeServiceAndroid(Profile* profile, const ThemeHelper& theme_helper);

  ThemeServiceAndroid(const ThemeServiceAndroid&) = delete;
  ThemeServiceAndroid& operator=(const ThemeServiceAndroid&) = delete;

  ~ThemeServiceAndroid() override;

  // Notifies the observers of all ThemeServiceAndroid instances. Called when
  // the app-wide Android theme setting changes.
  static void OnThemeSettingChanged();

  // Overridden from ThemeService:
  void UseDefaultTheme() override;
  void UseDeviceTheme(bool follow) override;
  void SetUserColor(std::optional<SkColor> user_color) override;
  void SetUserColorAndBrowserColorVariant(
      SkColor user_color,
      ui::mojom::BrowserColorVariant color_variant) override;
  void SetIsGrayscale(bool is_grayscale) override;

  // Applied asynchronously. Observers are notified via OnThemeChanged() when
  // the Android theme setting changes (see GlobalNightModeStateController).
  void SetBrowserColorScheme(BrowserColorScheme color_scheme) override;
  BrowserColorScheme GetBrowserColorScheme() const override;

 private:
  // Schedules a coalesced task to mirror the native theme state to Java.
  // Passing true for `reset_image_background` latches until the queued task
  // runs so an explicit reset is not lost when coalesced with later calls.
  void ScheduleSyncThemeToJava(bool reset_image_background = false);

  // Mirrors the current native theme state to NtpCustomizationConfigManager.
  void SyncThemeToJava();

  bool should_reset_image_background_ = false;

  // Used exclusively for posted SyncThemeToJava() tasks so HasWeakPtrs()
  // reflects whether a sync task is currently queued.
  base::WeakPtrFactory<ThemeServiceAndroid> sync_to_java_weak_factory_{this};
};

#endif  // CHROME_BROWSER_THEMES_THEME_SERVICE_ANDROID_H_
