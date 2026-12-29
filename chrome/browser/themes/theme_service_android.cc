// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/themes/theme_service_android.h"

#include <cstdint>
#include <optional>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/themes/android/theme_utils_android.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkColor.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/ntp_customization/jni_headers/NtpCustomizationConfigManager_jni.h"
#include "chrome/browser/ui/android/night_mode/jni_headers/GlobalNightModeStateController_jni.h"
#include "chrome/browser/ui/android/night_mode/jni_headers/NightModeUtils_jni.h"

// The values of ThemeType.java must match BrowserColorScheme.
static_assert(std::to_underlying(ThemeService::BrowserColorScheme::kSystem) ==
              0);  // ThemeType.SYSTEM_DEFAULT
static_assert(std::to_underlying(ThemeService::BrowserColorScheme::kLight) ==
              1);  // ThemeType.LIGHT
static_assert(std::to_underlying(ThemeService::BrowserColorScheme::kDark) ==
              2);  // ThemeType.DARK

namespace {

// All live instances (one per profile). Accessed only on the UI thread.
base::flat_set<ThemeServiceAndroid*>& GetInstances() {
  static base::NoDestructor<base::flat_set<ThemeServiceAndroid*>> instances;
  return *instances;
}

void SetThemeSetting(ThemeService::BrowserColorScheme color_scheme) {
  // This synchronously detaches tabs and schedules activity recreation (when
  // the effective night mode changes), and notifies observers via
  // GlobalNightModeStateController.
  NightModeUtilsJni::setThemeSetting(jni_zero::AttachCurrentThread(),
                                     static_cast<int32_t>(color_scheme));
}

}  // namespace

ThemeServiceAndroid::ThemeServiceAndroid(Profile* profile,
                                         const ThemeHelper& theme_helper)
    : ThemeService(profile, theme_helper) {
  GetInstances().insert(this);
}

ThemeServiceAndroid::~ThemeServiceAndroid() {
  GetInstances().erase(this);
}

// static
void ThemeServiceAndroid::OnThemeSettingChanged() {
  for (ThemeServiceAndroid* instance : GetInstances()) {
    instance->NotifyThemeChanged();
  }
}

void ThemeServiceAndroid::UseDefaultTheme() {
  ThemeService::UseDefaultTheme();
  ScheduleSyncThemeToJava(/*reset_image_background=*/true);
}

void ThemeServiceAndroid::UseDeviceTheme(bool follow) {
  ThemeService::UseDeviceTheme(follow);
  ScheduleSyncThemeToJava();
}

void ThemeServiceAndroid::SetUserColor(std::optional<SkColor> user_color) {
  ThemeService::SetUserColor(user_color);
  ScheduleSyncThemeToJava();
}

void ThemeServiceAndroid::SetUserColorAndBrowserColorVariant(
    SkColor user_color,
    ui::mojom::BrowserColorVariant color_variant) {
  ThemeService::SetUserColorAndBrowserColorVariant(user_color, color_variant);
  ScheduleSyncThemeToJava();
}

void ThemeServiceAndroid::SetIsGrayscale(bool is_grayscale) {
  ThemeService::SetIsGrayscale(is_grayscale);
  ScheduleSyncThemeToJava();
}

void ThemeServiceAndroid::SetBrowserColorScheme(
    BrowserColorScheme color_scheme) {
  // Unlike the base class, there is no system theme supplier to swap out, and
  // the profile pref is unused.
  // Changing the setting can detach tabs and recreate activities, so post to
  // avoid doing so from within the caller's stack (e.g. a Mojo dispatch).
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&SetThemeSetting, color_scheme));
}

ThemeService::BrowserColorScheme ThemeServiceAndroid::GetBrowserColorScheme()
    const {
  return static_cast<BrowserColorScheme>(
      NightModeUtilsJni::getThemeSetting(jni_zero::AttachCurrentThread()));
}

// Posting (rather than syncing synchronously) avoids calling
// Activity.recreate() inside a caller's stack (e.g. a Mojo dispatch from the
// Customize Chrome WebUI) and coalesces back-to-back mutations (such as
// SetUserColor() + UseDeviceTheme(false)) into a single Java theme update.
void ThemeServiceAndroid::ScheduleSyncThemeToJava(bool reset_image_background) {
  // Ignore theme updates fired during InitFromPrefs() before the service is
  // ready (e.g. restoring persisted prefs on startup or policy removal), and
  // while an enterprise BrowserThemeColor policy overrides user themes.
  if (!ready_ || UsingPolicyTheme()) {
    return;
  }
  should_reset_image_background_ |= reset_image_background;
  // A SyncThemeToJava() task is already queued; it will read the latest state
  // (including the latched `should_reset_image_background_` flag) when it runs.
  if (sync_to_java_weak_factory_.HasWeakPtrs()) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ThemeServiceAndroid::SyncThemeToJava,
                                sync_to_java_weak_factory_.GetWeakPtr()));
}

void ThemeServiceAndroid::SyncThemeToJava() {
  sync_to_java_weak_factory_.InvalidateWeakPtrs();
  bool should_reset_image = should_reset_image_background_;
  should_reset_image_background_ = false;
  if (UsingPolicyTheme()) {
    return;
  }

  // TODO(crbug.com/517615321): NtpCustomizationConfigManager is a process-wide
  // singleton backed by global SharedPreferences, which is fine on
  // single-profile Android today, but will need per-profile scoping to support
  // multi-profile on desktop-android.
  JNIEnv* env = jni_zero::AttachCurrentThread();
  if (UsingDeviceTheme()) {
    NtpCustomizationConfigManagerJni::onDefaultThemeSelectedFromNative(
        env, should_reset_image, /*skipOsThemeColor=*/false);
    return;
  }

  AndroidCustomThemeColors colors;
  if (GetIsGrayscale()) {
    colors = GenerateAndroidGrayscaleThemeColors();
  } else {
    std::optional<SkColor> user_color = GetUserColor();
    if (!user_color.has_value()) {
      // Only an explicit UseDefaultTheme() resets an active NTP image
      // background on Java; color-only resets (SetUserColor(std::nullopt),
      // SetIsGrayscale(false), or UseDeviceTheme(false)) preserve an active
      // NTP image background to match desktop semantics.
      NtpCustomizationConfigManagerJni::onDefaultThemeSelectedFromNative(
          env, should_reset_image, /*skipOsThemeColor=*/true);
      return;
    }
    ui::mojom::BrowserColorVariant variant = GetBrowserColorVariant();
    if (std::optional<int> color_id =
            GetAndroidChromeColorIdForSeed(*user_color, variant)) {
      NtpCustomizationConfigManagerJni::onChromeColorSelectedFromNative(
          env, *color_id, should_reset_image);
      return;
    }
    colors = GenerateAndroidCustomThemeColors(*user_color, variant);
  }

  NtpCustomizationConfigManagerJni::onCustomColorSelectedFromNative(
      env, static_cast<int32_t>(colors.primary_light),
      static_cast<int32_t>(colors.primary_dark),
      static_cast<int32_t>(colors.background_light),
      static_cast<int32_t>(colors.background_dark), should_reset_image);
}

namespace night_mode {

static void JNI_GlobalNightModeStateController_OnThemeSettingChanged() {
  ThemeServiceAndroid::OnThemeSettingChanged();
}

}  // namespace night_mode

DEFINE_JNI(GlobalNightModeStateController)
