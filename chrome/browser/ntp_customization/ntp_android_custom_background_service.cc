// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ntp_customization/ntp_android_custom_background_service.h"

#include <climits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/values_util.h"
#include "base/time/time.h"
#include "build/android_buildflags.h"
#include "chrome/browser/ntp_customization/android_theme_color_payload_utils.h"
#include "chrome/browser/ntp_customization/ntp_android_background_service_factory.h"
#include "chrome/browser/ntp_customization/ntp_android_theme_sync_bridge.h"
#include "chrome/browser/ntp_customization/ntp_synced_theme_bridge.h"
#include "chrome/browser/ntp_customization/ntp_theme_collection_bridge.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/android/theme_utils_android.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/sync/base/features.h"
#include "components/sync/model/client_tag_based_data_type_processor.h"
#include "components/sync/protocol/theme_android_specifics.pb.h"
#include "components/sync/protocol/theme_types.pb.h"
#include "components/themes/ntp_background_service.h"
#include "components/themes/ntp_custom_background_service_constants.h"
#include "components/themes/theme_utils.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-shared.h"
#include "ui/webui/buildflags.h"

namespace {

// TODO(crbug.com/488439751): Desktop Android devices neither push themes to
// sync nor apply them from sync yet, see NotifySyncBridge() and
// OnThemeChangedFromSync().
#if !BUILDFLAG(ENABLE_WEBUI_NTP)

// Which theme a synced `ThemeAndroidSpecifics` represents.
enum class ThemeKind {
  kDefault,
  kChromeColor,
  kThemeCollection,
  kCustomColor,
};

// Returns which theme `specifics` represents. A Chrome color or theme
// collection may also carry `user_color_theme`, so `kCustomColor` only applies
// when neither is set.
ThemeKind GetThemeKind(const sync_pb::ThemeAndroidSpecifics& specifics) {
  // TODO(crbug.com/488439751): Fall back to `user_color_theme` for unknown
  // future color IDs.
  if (specifics.chrome_color_info().theme_color_id() > 0) {
    return ThemeKind::kChromeColor;
  }

  if (!themes::GetBackgroundDictFromProto(specifics.ntp_background()).empty()) {
    return ThemeKind::kThemeCollection;
  }

  if (specifics.user_color_theme().has_color()) {
    return ThemeKind::kCustomColor;
  }

  return ThemeKind::kDefault;
}

// Builds the specifics describing the Chrome color, custom color, or custom
// background stored in `pref_service`; empty for the default theme. A local
// image is not stored there, so while one is selected this is the theme chosen
// before it.
sync_pb::ThemeAndroidSpecifics GetThemeSpecificsFromPrefs(
    const PrefService& pref_service) {
  sync_pb::ThemeAndroidSpecifics specifics;

  const base::DictValue& color_dict =
      pref_service.GetDict(prefs::kNtpAndroidChromeColorDict);
  std::optional<int> color_id = color_dict.FindInt(kNtpAndroidThemeColorIdKey);
  if (color_id.has_value() && *color_id > 0) {
    sync_pb::ChromeColorInfo* color_info =
        specifics.mutable_chrome_color_info();
    color_info->set_theme_color_id(*color_id);
    // Daily refresh rotates the color on each device on its own schedule, see
    // NtpThemeDailyRefreshManager, so neither the rotations nor the color they
    // land on are synced: this is the time daily refresh was enabled for the
    // color, and receivers only check whether it is set.
    std::optional<base::Time> daily_refresh_time = base::ValueToTime(
        color_dict.Find(kNtpAndroidThemeColorDailyRefreshTimestampKey));
    if (daily_refresh_time.has_value()) {
      color_info->set_last_daily_update_timestamp_unix_epoch_millis(
          daily_refresh_time->InMillisecondsSinceUnixEpoch());
    }

    // Only Android knows the color ID. Other platforms describe this color as
    // a seed color and a variant.
    std::optional<std::pair<SkColor, ui::mojom::BrowserColorVariant>> seed =
        GetSeedForAndroidChromeColorId(*color_id);
    if (seed.has_value()) {
      const auto& [seed_color, variant] = *seed;
      sync_pb::UserColorTheme* user_color_theme =
          specifics.mutable_user_color_theme();
      user_color_theme->set_color(seed_color);
      user_color_theme->set_browser_color_variant(
          themes::BrowserColorVariantToProtoEnum(variant));
    }
    return specifics;
  }

  std::optional<std::string_view> color_payload =
      color_dict.FindStr(kNtpAndroidColorPayloadKey);
  std::optional<sync_pb::UserColorTheme> stored_custom_color =
      color_payload ? ntp_customization::DecodeColorPayload(*color_payload)
                    : std::nullopt;
  if (stored_custom_color.has_value()) {
    *specifics.mutable_user_color_theme() = std::move(*stored_custom_color);
    return specifics;
  }

  const base::Value* pref =
      pref_service.GetUserPrefValue(prefs::kNtpAndroidCustomBackgroundDict);
  if (!pref || !pref->is_dict() || pref->GetDict().empty()) {
    return specifics;
  }

  *specifics.mutable_ntp_background() =
      themes::GetProtoFromBackgroundDict(pref->GetDict());

  std::optional<int> main_color =
      pref->GetDict().FindInt(kNtpCustomBackgroundMainColor);
  if (main_color.value_or(0) == 0) {
    specifics.mutable_ntp_background()->clear_main_color();
  } else {
    sync_pb::UserColorTheme* user_color_theme =
        specifics.mutable_user_color_theme();
    user_color_theme->set_color(static_cast<uint32_t>(*main_color));
    user_color_theme->set_browser_color_variant(
        sync_pb::UserColorTheme::TONAL_SPOT);
  }
  return specifics;
}

// Whether `a` and `b` describe the same Chrome color theme. Both must have a
// valid color ID (> 0). Whether daily refresh is enabled must match; two colors
// with daily refresh then match whichever color each device has rotated to,
// since the rotation isn't synced. Mirrors NtpBackgroundDataColor#equals on the
// Java side.
bool AreChromeColorsEquivalent(const sync_pb::ChromeColorInfo& a,
                               const sync_pb::ChromeColorInfo& b) {
  const bool a_daily = a.has_last_daily_update_timestamp_unix_epoch_millis();
  const bool b_daily = b.has_last_daily_update_timestamp_unix_epoch_millis();
  if (a_daily != b_daily) {
    return false;
  }

  return a_daily || a.theme_color_id() == b.theme_color_id();
}

// Whether `a` and `b` describe the same custom background. Whether daily
// refresh is enabled must match; two backgrounds with daily refresh then match
// on the collection alone, whichever image and main color each device has
// rotated to, since the rotation isn't synced. Mirrors
// NtpBackgroundDataThemeCollection#isSameThemeAcrossDevices on the Java side.
bool AreCustomBackgroundsEquivalent(const sync_pb::NtpCustomBackground& a,
                                    const sync_pb::NtpCustomBackground& b) {
  // Only whether the refresh timestamp is set matters, not its value.
  const bool a_daily = a.refresh_timestamp_unix_epoch_seconds() != 0;
  const bool b_daily = b.refresh_timestamp_unix_epoch_seconds() != 0;
  if (a_daily != b_daily) {
    return false;
  }

  if (a_daily) {
    return a.collection_id() == b.collection_id();
  }

  return a.url() == b.url() && a.collection_id() == b.collection_id() &&
         a.main_color() == b.main_color();
}

// Whether `a` and `b` describe the same custom color.
bool AreCustomColorsEquivalent(const sync_pb::UserColorTheme& a,
                               const sync_pb::UserColorTheme& b) {
  return a.color() == b.color() &&
         a.browser_color_variant() == b.browser_color_variant();
}

// Whether `a` and `b` describe the same theme, be it a Chrome color, a custom
// background, a custom color, or the default theme. Compares only the fields
// `OnThemeChangedFromSync()` acts on. Attributions and resume token don't
// affect which theme is applied.
bool AreThemeSpecificsEquivalent(const sync_pb::ThemeAndroidSpecifics& a,
                                 const sync_pb::ThemeAndroidSpecifics& b) {
  const ThemeKind kind = GetThemeKind(a);
  if (kind != GetThemeKind(b)) {
    return false;
  }

  switch (kind) {
    case ThemeKind::kChromeColor:
      return AreChromeColorsEquivalent(a.chrome_color_info(),
                                       b.chrome_color_info());
    case ThemeKind::kThemeCollection:
      return AreCustomBackgroundsEquivalent(a.ntp_background(),
                                            b.ntp_background());
    case ThemeKind::kCustomColor:
      return AreCustomColorsEquivalent(a.user_color_theme(),
                                       b.user_color_theme());
    case ThemeKind::kDefault:
      return true;
  }
}

// Returns whether `specifics` describes the theme stored in `pref_service`,
// in which case applying it again would be a no-op that notifies nobody.
//
// A local image is not synced, so sync still holds the theme chosen before
// it, or the default theme. Neither carries news for this device; only a
// theme newly chosen on another device replaces the local image.
bool IsThemeAlreadyApplied(const PrefService& pref_service,
                           const sync_pb::ThemeAndroidSpecifics& specifics) {
  if (GetThemeKind(specifics) == ThemeKind::kDefault &&
      pref_service.GetBoolean(
          prefs::kNtpAndroidCustomBackgroundLocalToDevice)) {
    return true;
  }

  return AreThemeSpecificsEquivalent(specifics,
                                     GetThemeSpecificsFromPrefs(pref_service));
}

#endif  // !BUILDFLAG(ENABLE_WEBUI_NTP)

}  // namespace

// static
void NtpAndroidCustomBackgroundService::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(
      prefs::kNtpAndroidCustomBackgroundDict,
      NtpCustomBackgroundServiceBase::NtpCustomBackgroundDefaults());
  registry->RegisterBooleanPref(prefs::kNtpAndroidCustomBackgroundLocalToDevice,
                                false);
  registry->RegisterDictionaryPref(prefs::kNtpAndroidChromeColorDict);
}

NtpAndroidCustomBackgroundService::NtpAndroidCustomBackgroundService(
    Profile* profile,
    syncer::OnceDataTypeStoreFactory store_factory)
    : NtpCustomBackgroundServiceBase(
          profile->GetPrefs(),
          NtpAndroidBackgroundServiceFactory::GetForProfile(profile),
          prefs::kNtpAndroidCustomBackgroundDict,
          prefs::kNtpAndroidCustomBackgroundLocalToDevice),
      profile_(profile) {
  active_custom_background_ = GetCustomBackground();

  // TODO(crbug.com/488439751): Desktop Android devices manage NTP themes using
  // desktop UI/theme mechanisms. Skip initializing theme sync bridge on
  // Desktop Android devices until Desktop Android theme sync requirements are
  // finalized.
#if !BUILDFLAG(ENABLE_WEBUI_NTP)
  if (base::FeatureList::IsEnabled(syncer::kNewTabPageCustomizationThemeSync)) {
    is_theme_sync_ready_ = false;
    theme_sync_bridge_ =
        std::make_unique<ntp_customization::NtpAndroidThemeSyncBridge>(
            std::make_unique<syncer::ClientTagBasedDataTypeProcessor>(
                syncer::THEMES_ANDROID,
                /*dump_stack=*/base::BindRepeating(
                    []() { base::debug::DumpWithoutCrashing(); })),
            std::move(store_factory),
            base::BindRepeating(
                &NtpAndroidCustomBackgroundService::OnThemeChangedFromSync,
                weak_ptr_factory_.GetWeakPtr()),
            base::BindRepeating(
                &NtpAndroidCustomBackgroundService::OnThemeSyncReady,
                weak_ptr_factory_.GetWeakPtr()));
  }
#endif
}

NtpAndroidCustomBackgroundService::~NtpAndroidCustomBackgroundService() {
  if (theme_collection_bridge_) {
    theme_collection_bridge_->DisconnectCustomBackgroundService();
  }
}

void NtpAndroidCustomBackgroundService::SelectLocalBackgroundImage(
    const base::FilePath& path) {
  active_custom_background_ = std::nullopt;
  pref_service_->SetBoolean(prefs::kNtpAndroidCustomBackgroundLocalToDevice,
                            true);
}

std::optional<int> NtpAndroidCustomBackgroundService::GetNextRefreshTimestamp()
    const {
  // Return a fake timestamp so that the base class correctly sets
  // daily_refresh_enabled to true. Actual daily refresh scheduling on Android
  // is handled by NtpThemeDailyRefreshManager.
  return INT_MAX;
}

base::WeakPtr<syncer::DataTypeControllerDelegate>
NtpAndroidCustomBackgroundService::GetSyncControllerDelegate() {
  if (!theme_sync_bridge_) {
    return nullptr;
  }
  return theme_sync_bridge_->change_processor()->GetControllerDelegate();
}

void NtpAndroidCustomBackgroundService::OnThemeSyncReady() {
  is_theme_sync_ready_ = true;
  if (synced_theme_bridge_) {
    synced_theme_bridge_->OnThemeSyncReady();
  }
}

void NtpAndroidCustomBackgroundService::SetThemeCollectionBridge(
    NtpThemeCollectionBridge* bridge) {
  theme_collection_bridge_ = bridge;
}

NtpSyncedThemeBridge*
NtpAndroidCustomBackgroundService::GetOrCreateSyncedThemeBridge() {
  if (!synced_theme_bridge_) {
    synced_theme_bridge_ = std::make_unique<NtpSyncedThemeBridge>(profile_);
  }

  return synced_theme_bridge_.get();
}

void NtpAndroidCustomBackgroundService::SetSyncedThemeBridgeForTesting(
    std::unique_ptr<NtpSyncedThemeBridge> bridge) {
  synced_theme_bridge_ = std::move(bridge);
}

void NtpAndroidCustomBackgroundService::GetStoredContinuousThemeAndNotify() {
  // `theme_sync_bridge_` only exists where theme sync is enabled (feature on
  // and not Desktop Android). Local uploaded images are managed by Java and
  // never synced.
  if (!theme_sync_bridge_ || !synced_theme_bridge_ ||
      pref_service_->GetBoolean(
          prefs::kNtpAndroidCustomBackgroundLocalToDevice)) {
    return;
  }

  // The bridge is called directly rather than through NotifyAboutBackgrounds()
  // on purpose: nothing changed in preferences, so active_custom_background_
  // (already initialized from preferences in the constructor) and the
  // NtpCustomBackgroundServiceObservers must not be touched. Java decides
  // whether the delivered theme is already active.
  const base::DictValue& color_dict =
      pref_service_->GetDict(prefs::kNtpAndroidChromeColorDict);
  std::optional<int> color_id = color_dict.FindInt(kNtpAndroidThemeColorIdKey);
  if (color_id.value_or(0) > 0) {
    const bool daily_refresh_enabled =
        base::ValueToTime(
            color_dict.Find(kNtpAndroidThemeColorDailyRefreshTimestampKey))
            .has_value();
    synced_theme_bridge_->OnChromeColorSynced(*color_id, daily_refresh_enabled);
    return;
  }

  std::optional<std::string_view> color_payload =
      color_dict.FindStr(kNtpAndroidColorPayloadKey);
  std::optional<sync_pb::UserColorTheme> stored_custom_color =
      color_payload ? ntp_customization::DecodeColorPayload(*color_payload)
                    : std::nullopt;
  if (stored_custom_color.has_value()) {
    synced_theme_bridge_->OnCustomColorSynced(GenerateAndroidCustomThemeColors(
        static_cast<SkColor>(stored_custom_color->color()),
        themes::ProtoEnumToBrowserColorVariant(
            stored_custom_color->browser_color_variant())));
    return;
  }

  if (GetCustomBackground().has_value()) {
    synced_theme_bridge_->OnThemeCollectionUpdated(/*is_sync=*/true);
    return;
  }

  // No Chrome color, no custom color and no user value in the custom background
  // dictionary means the default theme.
  if (!pref_service_->GetUserPrefValue(
          prefs::kNtpAndroidCustomBackgroundDict)) {
    synced_theme_bridge_->OnDefaultThemeSynced();
  }
}

void NtpAndroidCustomBackgroundService::SetCustomBackgroundInfo(
    const GURL& background_url,
    const GURL& thumbnail_url,
    const std::string& attribution_line_1,
    const std::string& attribution_line_2,
    const GURL& action_url,
    const std::string& collection_id) {
  pref_service_->ClearPref(prefs::kNtpAndroidChromeColorDict);
  if (!background_url.is_valid() && !collection_id.empty()) {
    // Daily refresh setup.
    SetActiveCustomBackground(GURL(), collection_id,
                              /*daily_refresh_enabled=*/true);
  } else if (background_url.is_valid()) {
    // Static image selection.
    SetActiveCustomBackground(background_url, collection_id,
                              /*daily_refresh_enabled=*/false);
  } else {
    // Reset.
    active_custom_background_ = std::nullopt;
  }
  NtpCustomBackgroundServiceBase::SetCustomBackgroundInfo(
      background_url, thumbnail_url, attribution_line_1, attribution_line_2,
      action_url, collection_id);
  // Note: We do not notify the sync bridge here. Outbound sync is deferred
  // until the image bitmap and its primary color are calculated on the Java
  // side, which then updates the color and notifies the sync bridge via
  // UpdateThemeCollectionPrefsWithColor.
}

void NtpAndroidCustomBackgroundService::ResetCustomBackgroundInfo() {
  active_custom_background_ = std::nullopt;
  pref_service_->ClearPref(prefs::kNtpAndroidCustomBackgroundDict);
  pref_service_->ClearPref(prefs::kNtpAndroidChromeColorDict);
  pref_service_->SetBoolean(prefs::kNtpAndroidCustomBackgroundLocalToDevice,
                            false);
  NotifySyncBridge();
}

void NtpAndroidCustomBackgroundService::RefreshBackgroundIfNeeded() {
  // Only fetch the next image if the stored background is a daily refresh
  // theme collection. Java requests the next image based on SharedPreferences,
  // which may still hold the local daily refresh after a synced static image
  // replaced it in preferences, e.g. while its download is in flight or after
  // the download failed.
  std::optional<CustomBackground> background = GetCustomBackground();
  if (!background.has_value() || !background->daily_refresh_enabled) {
    return;
  }

  NtpCustomBackgroundServiceBase::RefreshBackgroundIfNeeded();
}

void NtpAndroidCustomBackgroundService::OnNextCollectionImageAvailable() {
  auto image = background_service_->next_image();
  if (!active_custom_background_ ||
      !active_custom_background_->daily_refresh_enabled ||
      active_custom_background_->collection_id != image.collection_id) {
    // Stale update or daily refresh disabled. Ignore.
    return;
  }
  NtpCustomBackgroundServiceBase::OnNextCollectionImageAvailable();
}

void NtpAndroidCustomBackgroundService::NotifyAboutBackgrounds() {
  // When only the primary color is updated in the preference dictionary, skip
  // notifying observers to avoid triggering redundant background image
  // re-fetches and color recalculation loops, since Android calculates the
  // primary color on the Java side after fetching the bitmap.
  if (updating_color_pref_) {
    return;
  }

  std::optional<CustomBackground> current = GetCustomBackground();
  if (!current) {
    // Background was reset.
    // TODO(crbug.com/488439751): Handle the transition back to the default
    // background and Chrome colors when theme is reset from sync.
    active_custom_background_ = std::nullopt;
    NtpCustomBackgroundServiceBase::NotifyAboutBackgrounds();
    return;
  }

  // A synced image and the next image pre-fetched for a daily refresh go to
  // the synced theme bridge, which downloads them without changing the NTP
  // immediately. Any other image (a selection, or the initial daily refresh
  // setup) goes to the theme collection bridge, which shows it right away.
  const bool is_daily_refresh_prefetch =
      current->daily_refresh_enabled && IsNextThemeCollectionImage(*current);
  if (applying_sync_update_ || is_daily_refresh_prefetch) {
    if (synced_theme_bridge_) {
      synced_theme_bridge_->OnThemeCollectionUpdated(
          /*is_sync=*/applying_sync_update_);
    }
  } else if (theme_collection_bridge_) {
    theme_collection_bridge_->OnCustomBackgroundImageUpdated();
  }

  // Update the cached background state.
  if (active_custom_background_ &&
      active_custom_background_->collection_id == current->collection_id) {
    // If we are in the same collection, only update the URL to avoid
    // overwriting the daily refresh state during subsequent image fetches.
    active_custom_background_->custom_background_url =
        current->custom_background_url;
  } else {
    active_custom_background_ = current;
  }

  NtpCustomBackgroundServiceBase::NotifyAboutBackgrounds();
}

void NtpAndroidCustomBackgroundService::SetActiveCustomBackground(
    const GURL& url,
    const std::string& collection_id,
    bool daily_refresh_enabled) {
  CustomBackground active;
  active.daily_refresh_enabled = daily_refresh_enabled;
  active.collection_id = collection_id;
  active.custom_background_url = url;
  active_custom_background_ = active;
}

bool NtpAndroidCustomBackgroundService::IsActiveCustomBackground(
    const GURL& image_url,
    bool is_daily_refresh) const {
  return active_custom_background_.has_value() &&
         active_custom_background_->custom_background_url == image_url &&
         active_custom_background_->daily_refresh_enabled == is_daily_refresh;
}

bool NtpAndroidCustomBackgroundService::IsNextThemeCollectionImage(
    const CustomBackground& new_info) {
  return active_custom_background_ &&
         active_custom_background_->daily_refresh_enabled &&
         new_info.daily_refresh_enabled &&
         !active_custom_background_->custom_background_url.is_empty() &&
         active_custom_background_->collection_id == new_info.collection_id;
}

void NtpAndroidCustomBackgroundService::UpdateThemeCollectionPrefsWithColor(
    const GURL& image_url,
    const std::string& collection_id,
    const std::string& attribution_line_1,
    const std::string& attribution_line_2,
    const GURL& attribution_action_url,
    SkColor color,
    bool is_daily_refresh) {
  if (!image_url.is_valid()) {
    return;
  }

  base::AutoReset<bool> auto_reset(&updating_color_pref_, true);

  // Unconditionally ensure local-to-device and theme color ID are reset when
  // updating a custom theme collection background.
  pref_service_->ClearPref(prefs::kNtpAndroidChromeColorDict);
  pref_service_->SetBoolean(prefs::kNtpAndroidCustomBackgroundLocalToDevice,
                            false);

  // If SetCustomBackgroundInfo() was already called for this background (online
  // gallery picker flow), patch the color in-place so existing attributions and
  // metadata are preserved; otherwise (e.g. local history re-selection),
  // rebuild the preference dictionary from scratch.
  if (!IsActiveCustomBackground(image_url, is_daily_refresh) ||
      !NtpCustomBackgroundServiceBase::UpdateCustomBackgroundPrefsWithColor(
          image_url, color)) {
    SetActiveCustomBackground(image_url, collection_id, is_daily_refresh);

    // TODO(crbug.com/393165243): Deal with daily update feature sync. The
    // timestamp might need to be an actual time point instead of INT_MAX, and
    // the real resume token should be plumbed through so that daily refresh
    // continues from the right position.
    base::DictValue new_background_info = GetBackgroundInfoAsDict(
        image_url, attribution_line_1, attribution_line_2,
        attribution_action_url, collection_id, /*resume_token=*/std::nullopt,
        is_daily_refresh ? GetNextRefreshTimestamp().value_or(INT_MAX) : 0);
    new_background_info.Set(kNtpCustomBackgroundMainColor,
                            static_cast<int>(color));

    pref_service_->SetDict(prefs::kNtpAndroidCustomBackgroundDict,
                           std::move(new_background_info));
  }

  NotifySyncBridge();
}

void NtpAndroidCustomBackgroundService::OnThemeChangedFromSync(
    const sync_pb::ThemeAndroidSpecifics& specifics) {
  // TODO(crbug.com/488439751): Skip applying sync theme changes on Desktop
  // Android devices.
#if BUILDFLAG(ENABLE_WEBUI_NTP)
  return;
#else
  if (IsThemeAlreadyApplied(*pref_service_, specifics)) {
    return;
  }

  switch (GetThemeKind(specifics)) {
    case ThemeKind::kChromeColor: {
      const sync_pb::ChromeColorInfo& color_info =
          specifics.chrome_color_info();
      ApplyChromeColorFromSync(
          color_info.theme_color_id(),
          color_info.has_last_daily_update_timestamp_unix_epoch_millis());
      return;
    }
    case ThemeKind::kThemeCollection:
      ApplyThemeCollectionFromSync(
          themes::GetBackgroundDictFromProto(specifics.ntp_background()));
      return;
    case ThemeKind::kCustomColor:
      ApplyCustomColorFromSync(specifics.user_color_theme());
      return;
    case ThemeKind::kDefault:
      ApplyDefaultThemeFromSync();
      return;
  }
#endif
}

void NtpAndroidCustomBackgroundService::SetChromeColor(
    int color_id,
    bool daily_refresh_enabled) {
  CHECK_GT(color_id, 0) << "Invalid ids must be routed to "
                           "ResetCustomBackgroundInfo() by the caller.";

  SetChromeColorPrefs(color_id, daily_refresh_enabled);
  NotifySyncBridge();
}

void NtpAndroidCustomBackgroundService::SetChromeColorPrefs(
    int color_id,
    bool daily_refresh_enabled) {
  base::DictValue dict;
  dict.Set(kNtpAndroidThemeColorIdKey, color_id);
  if (daily_refresh_enabled) {
    dict.Set(kNtpAndroidThemeColorDailyRefreshTimestampKey,
             base::TimeToValue(base::Time::Now()));
  }
  ReplaceColorDictPref(std::move(dict));
}

void NtpAndroidCustomBackgroundService::SetCustomColorPrefs(
    std::string color_payload) {
  base::DictValue dict;
  dict.Set(kNtpAndroidColorPayloadKey, std::move(color_payload));
  ReplaceColorDictPref(std::move(dict));
}

void NtpAndroidCustomBackgroundService::ReplaceColorDictPref(
    base::DictValue color_dict) {
  active_custom_background_ = std::nullopt;
  pref_service_->ClearPref(prefs::kNtpAndroidCustomBackgroundDict);
  pref_service_->SetBoolean(prefs::kNtpAndroidCustomBackgroundLocalToDevice,
                            false);
  pref_service_->SetDict(prefs::kNtpAndroidChromeColorDict,
                         std::move(color_dict));
}

void NtpAndroidCustomBackgroundService::NotifySyncBridge() {
  // TODO(crbug.com/488439751): Skip pushing theme updates to sync bridge on
  // Desktop Android devices.
#if BUILDFLAG(ENABLE_WEBUI_NTP)
  return;
#else
  if (!theme_sync_bridge_) {
    return;
  }

  // Local device images are not synced across devices.
  if (pref_service_->GetBoolean(
          prefs::kNtpAndroidCustomBackgroundLocalToDevice)) {
    return;
  }

  theme_sync_bridge_->UpdateTheme(GetThemeSpecificsFromPrefs(*pref_service_));
#endif
}

void NtpAndroidCustomBackgroundService::ApplyChromeColorFromSync(
    int color_id,
    bool daily_refresh_enabled) {
  SetChromeColorPrefs(color_id, daily_refresh_enabled);
  if (synced_theme_bridge_) {
    synced_theme_bridge_->OnChromeColorSynced(color_id, daily_refresh_enabled);
  }
}

void NtpAndroidCustomBackgroundService::ApplyCustomColorFromSync(
    const sync_pb::UserColorTheme& user_color_theme) {
  SetCustomColorPrefs(ntp_customization::EncodeColorPayload(user_color_theme));
  if (synced_theme_bridge_) {
    synced_theme_bridge_->OnCustomColorSynced(GenerateAndroidCustomThemeColors(
        static_cast<SkColor>(user_color_theme.color()),
        themes::ProtoEnumToBrowserColorVariant(
            user_color_theme.browser_color_variant())));
  }
}

void NtpAndroidCustomBackgroundService::ApplyThemeCollectionFromSync(
    base::DictValue dict) {
  active_custom_background_ = std::nullopt;
  pref_service_->ClearPref(prefs::kNtpAndroidChromeColorDict);
  pref_service_->SetBoolean(prefs::kNtpAndroidCustomBackgroundLocalToDevice,
                            false);
  // The pref observer runs synchronously inside SetDict(), so the flag only
  // covers the resulting NotifyAboutBackgrounds().
  base::AutoReset<bool> auto_reset(&applying_sync_update_, true);
  pref_service_->SetDict(prefs::kNtpAndroidCustomBackgroundDict,
                         std::move(dict));
}

void NtpAndroidCustomBackgroundService::ApplyDefaultThemeFromSync() {
  active_custom_background_ = std::nullopt;
  pref_service_->ClearPref(prefs::kNtpAndroidCustomBackgroundDict);
  pref_service_->ClearPref(prefs::kNtpAndroidChromeColorDict);
  pref_service_->SetBoolean(prefs::kNtpAndroidCustomBackgroundLocalToDevice,
                            false);
  if (synced_theme_bridge_) {
    synced_theme_bridge_->OnDefaultThemeSynced();
  }
}
