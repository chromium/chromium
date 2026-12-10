// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync/cross_device_theme_tracker_android.h"

#include <cstdint>
#include <optional>
#include <variant>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "chrome/browser/ntp_customization/jni_headers/CrossDeviceThemeTracker_jni.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/cross_device_theme_tracker_factory.h"
#include "chrome/browser/themes/android/theme_utils_android.h"
#include "components/themes/theme_utils.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/jni_zero/system_jni/List_jni.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-shared.h"

using base::android::AttachCurrentThread;

namespace themes {

CrossDeviceThemeTrackerAndroid::ResolvedThemeCollection::
    ResolvedThemeCollection() = default;
CrossDeviceThemeTrackerAndroid::ResolvedThemeCollection::
    ResolvedThemeCollection(const ResolvedThemeCollection&) = default;
CrossDeviceThemeTrackerAndroid::ResolvedThemeCollection&
CrossDeviceThemeTrackerAndroid::ResolvedThemeCollection::operator=(
    const ResolvedThemeCollection&) = default;
CrossDeviceThemeTrackerAndroid::ResolvedThemeCollection::
    ResolvedThemeCollection(ResolvedThemeCollection&&) noexcept = default;
CrossDeviceThemeTrackerAndroid::ResolvedThemeCollection&
CrossDeviceThemeTrackerAndroid::ResolvedThemeCollection::operator=(
    ResolvedThemeCollection&&) = default;
CrossDeviceThemeTrackerAndroid::ResolvedThemeCollection::
    ~ResolvedThemeCollection() = default;

// static
CrossDeviceThemeTrackerAndroid::ResolvedTheme
CrossDeviceThemeTrackerAndroid::ResolveTheme(
    const sync_pb::ThemeAndroidSpecifics& specifics) {
  // Theme collection (custom background image).
  if (specifics.has_ntp_background()) {
    const sync_pb::NtpCustomBackground& bg = specifics.ntp_background();
    ResolvedThemeCollection collection;
    collection.url = bg.url();
    collection.collection_id = bg.collection_id();
    collection.is_daily_refresh =
        bg.has_refresh_timestamp_unix_epoch_seconds() &&
        bg.refresh_timestamp_unix_epoch_seconds() != 0;
    collection.attribution_line_1 = bg.attribution_line_1();
    collection.attribution_line_2 = bg.attribution_line_2();
    collection.attribution_action_url = bg.attribution_action_url();

    if (specifics.has_user_color_theme() &&
        specifics.user_color_theme().has_color()) {
      const sync_pb::UserColorTheme& user_color = specifics.user_color_theme();
      collection.user_primary_color =
          GenerateAndroidCustomThemeColors(
              static_cast<SkColor>(user_color.color()),
              ProtoEnumToBrowserColorVariant(
                  user_color.browser_color_variant()))
              .primary_light;
    }
    return collection;
  }

  // Android Chrome color. Skip unknown IDs from newer clients so Java does not
  // crash. Fall back to `user_color_theme` below if present.
  if (specifics.has_chrome_color_info()) {
    const sync_pb::ChromeColorInfo& color_info = specifics.chrome_color_info();
    const int32_t color_id = color_info.theme_color_id();
    if (IsValidAndroidChromeColorId(color_id)) {
      return ResolvedChromeColor{
          .color_id = color_id,
          .is_daily_refresh =
              color_info.has_last_daily_update_timestamp_unix_epoch_millis(),
      };
    }
  }

  // Synced color without a background image (Android preset or custom color).
  if (specifics.has_user_color_theme() &&
      specifics.user_color_theme().has_color()) {
    const sync_pb::UserColorTheme& user_color = specifics.user_color_theme();
    const SkColor seed_color = static_cast<SkColor>(user_color.color());
    const ui::mojom::BrowserColorVariant variant =
        ProtoEnumToBrowserColorVariant(user_color.browser_color_variant());
    // A preset that is also an Android Chrome color becomes that Chrome color.
    if (std::optional<int> android_chrome_color_id =
            GetAndroidChromeColorIdForSeed(seed_color, variant)) {
      return ResolvedChromeColor{.color_id = *android_chrome_color_id};
    }

    const AndroidCustomThemeColors custom_colors =
        GenerateAndroidCustomThemeColors(seed_color, variant);
    return ResolvedCustomizedColor{
        .primary_light = custom_colors.primary_light,
        .primary_dark = custom_colors.primary_dark,
        .background_light = custom_colors.background_light,
        .background_dark = custom_colors.background_dark,
    };
  }

  // Default theme or no supported fields.
  return std::monostate{};
}

CrossDeviceThemeTrackerAndroid::CrossDeviceThemeTrackerAndroid() {
  JNIEnv* env = AttachCurrentThread();
  // C++ creates and owns the Java counterpart.
  java_object_.Reset(
      CrossDeviceThemeTrackerJni::create(env, jni_zero::MakeRaw(this)));

  AddObserver(this);
}

CrossDeviceThemeTrackerAndroid::~CrossDeviceThemeTrackerAndroid() {
  JNIEnv* env = AttachCurrentThread();
  // Clear the native pointer on Java side to prevent calls into
  // destroyed C++ object.
  java_object_->clearNativePtr(env);
}

void CrossDeviceThemeTrackerAndroid::OnCrossDeviceThemeChanged() {
  cached_java_themes_.Reset();
  JNIEnv* env = AttachCurrentThread();
  java_object_->notifyThemesChanged(env);
}

void CrossDeviceThemeTrackerAndroid::OnServiceStatusChanged(
    ServiceStatus status) {
  JNIEnv* env = AttachCurrentThread();
  java_object_->notifyStatusChanged(env, status);
}

jni_zero::ScopedJavaLocalRef<JList<JNtpBackgroundDataBase>>
CrossDeviceThemeTrackerAndroid::GetThemes(
    JNIEnv* env,
    const jni_zero::JavaRef<JContext>& jcontext) {
  if (!cached_java_themes_) {
    RecreateJavaThemes(env, jcontext);
  }
  return cached_java_themes_.AsLocalRef(env);
}

ServiceStatus CrossDeviceThemeTrackerAndroid::GetServiceStatus(JNIEnv* env) {
  return CrossDeviceThemeTracker<
      sync_pb::ThemeAndroidSpecifics>::GetServiceStatus();
}

jni_zero::ScopedJavaLocalRef<jobject>
CrossDeviceThemeTrackerAndroid::CreateJavaTheme(
    JNIEnv* env,
    const jni_zero::JavaRef<JContext>& jcontext,
    const DeviceThemeInfo<sync_pb::ThemeAndroidSpecifics>& theme_info) {
  int32_t platform_type =
      static_cast<int32_t>(MapToPlatformType(theme_info.data_type));

  return std::visit<jni_zero::ScopedJavaLocalRef<jobject>>(
      absl::Overload{
          [](std::monostate) { return nullptr; },
          [&](const ResolvedThemeCollection& collection) {
            return CrossDeviceThemeTrackerJni::createThemeCollectionData(
                env, platform_type, collection.url, collection.collection_id,
                collection.is_daily_refresh, collection.attribution_line_1,
                collection.attribution_line_2,
                collection.attribution_action_url,
                collection.user_primary_color.has_value(),
                static_cast<int32_t>(collection.user_primary_color.value_or(
                    SK_ColorTRANSPARENT)));
          },
          [&](const ResolvedChromeColor& color) {
            return CrossDeviceThemeTrackerJni::createColorData(
                env, jcontext, platform_type, color.color_id,
                color.is_daily_refresh);
          },
          [&](const ResolvedCustomizedColor& custom) {
            return CrossDeviceThemeTrackerJni::createCustomizedColorData(
                env, jcontext, platform_type,
                static_cast<int32_t>(custom.primary_light),
                static_cast<int32_t>(custom.primary_dark),
                static_cast<int32_t>(custom.background_light),
                static_cast<int32_t>(custom.background_dark));
          },
      },
      ResolveTheme(theme_info.theme));
}

jni_zero::ScopedJavaLocalRef<jobject>
CrossDeviceThemeTrackerAndroid::GetThemeForOsTypeAndFormFactor(
    JNIEnv* env,
    const jni_zero::JavaRef<JContext>& jcontext,
    int32_t os_type_int,
    int32_t form_factor_int) {
  auto other_themes = GetOtherDevicesThemes();
  if (other_themes.empty()) {
    return nullptr;
  }

  auto os_type = static_cast<syncer::DeviceInfo::OsType>(os_type_int);
  auto form_factor =
      static_cast<syncer::DeviceInfo::FormFactor>(form_factor_int);

  // 1. If a specific os_type is provided, only return the theme matching that
  // platform's DataType (since theme sync uses a single entity per platform).
  // If that platform does not have a theme (e.g. Themes sync was off or default
  // theme was used), return nullptr rather than falling back to another
  // platform's theme.
  if (os_type != syncer::DeviceInfo::OsType::kUnknown) {
    syncer::DataType target_type = OsTypeToDataType(os_type, form_factor);
    if (target_type != syncer::UNSPECIFIED) {
      for (const auto& theme_info : other_themes) {
        if (theme_info.data_type == target_type) {
          return CreateJavaTheme(env, jcontext, theme_info);
        }
      }
    }
    return nullptr;
  }

  // 2. If no os_type was specified (kUnknown) (i.e. no preferences are being
  // imported from any device), select the best candidate theme across all
  // available devices. Prefer Android (same platform) first: when Themes sync
  // is enabled, Android devices continuously auto-sync their themes, so
  // aligning with the existing Android theme allows the importer to recognize
  // that local and remote themes are already identical, avoiding redundant
  // snackbar prompts and minimizing churn in synced theme colors.
  const auto* best_theme = &other_themes.front();
  for (const auto& theme_info : other_themes) {
    if (theme_info.data_type == syncer::THEMES_ANDROID) {
      best_theme = &theme_info;
      break;
    }
  }
  return CreateJavaTheme(env, jcontext, *best_theme);
}

void CrossDeviceThemeTrackerAndroid::RecreateJavaThemes(
    JNIEnv* env,
    const jni_zero::JavaRef<JContext>& jcontext) {
  auto other_themes = GetOtherDevicesThemes();

  std::vector<jni_zero::ScopedJavaLocalRef<jobject>> java_themes_vector;

  for (const auto& theme_info : other_themes) {
    auto java_theme = CreateJavaTheme(env, jcontext, theme_info);
    if (java_theme) {
      java_themes_vector.emplace_back(std::move(java_theme));
    }
  }

  auto java_themes = jni_zero::ToJniList(env, java_themes_vector)
                         .As<JList<JNtpBackgroundDataBase>>();

  cached_java_themes_.Reset(java_themes);
}

PlatformType CrossDeviceThemeTrackerAndroid::MapToPlatformType(
    syncer::DataType data_type) {
  switch (data_type) {
    case syncer::THEMES_ANDROID:
      return PlatformType::kAndroid;
    case syncer::THEMES_IOS:
      return PlatformType::kIos;
    case syncer::THEMES:
      return PlatformType::kDesktop;
    default:
      return PlatformType::kUnknown;
  }
}

}  // namespace themes

static jni_zero::ScopedJavaLocalRef<JCrossDeviceThemeTracker>
JNI_CrossDeviceThemeTracker_GetForProfile(JNIEnv* env, Profile* profile) {
  auto* tracker = CrossDeviceThemeTrackerFactory::GetForProfile(profile);
  if (!tracker) {
    return nullptr;
  }
  return static_cast<themes::CrossDeviceThemeTrackerAndroid*>(tracker)
      ->java_object()
      .AsLocalRef(env);
}

DEFINE_JNI(CrossDeviceThemeTracker)
