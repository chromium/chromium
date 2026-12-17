// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NTP_CUSTOMIZATION_NTP_ANDROID_CUSTOM_BACKGROUND_SERVICE_H_
#define CHROME_BROWSER_NTP_CUSTOMIZATION_NTP_ANDROID_CUSTOM_BACKGROUND_SERVICE_H_

#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "components/sync/model/data_type_store.h"
#include "components/themes/ntp_custom_background_service_base.h"

class PrefRegistrySimple;
class Profile;
class NtpThemeCollectionBridge;
class NtpSyncedThemeBridge;

namespace base {
class FilePath;
}  // namespace base

namespace sync_pb {
class ThemeAndroidSpecifics;
class UserColorTheme;
}  // namespace sync_pb

namespace syncer {
class DataTypeControllerDelegate;
}  // namespace syncer

namespace ntp_customization {
class NtpAndroidThemeSyncBridge;
}  // namespace ntp_customization

// Key for storing the Chrome color ID in kNtpAndroidChromeColorDict.
inline constexpr char kNtpAndroidThemeColorIdKey[] = "theme_color_id";

// Key for storing the daily refresh setting of the Chrome color in
// kNtpAndroidChromeColorDict. Present iff daily refresh is enabled for the
// color, like a theme collection's refresh timestamp. Its value is the time at
// which daily refresh was enabled on this device, as written by
// base::TimeToValue(); it is pushed out to sync as the daily update timestamp,
// and receivers only test its presence.
inline constexpr char kNtpAndroidThemeColorDailyRefreshTimestampKey[] =
    "daily_refresh_timestamp";

// Key for storing a custom color in `kNtpAndroidChromeColorDict`. Its value is
// written by `ntp_customization::EncodeColorPayload()`. The dictionary never
// holds a Chrome color ID at the same time.
inline constexpr char kNtpAndroidColorPayloadKey[] = "color_payload";

// Android-specific service for managing custom backgrounds on the NTP.
class NtpAndroidCustomBackgroundService
    : public NtpCustomBackgroundServiceBase {
 public:
  static void RegisterProfilePrefs(PrefRegistrySimple* registry);

  // Constructs a custom background service for the given profile and
  // initializes the theme sync bridge if the feature flag is enabled.
  NtpAndroidCustomBackgroundService(
      Profile* profile,
      syncer::OnceDataTypeStoreFactory store_factory);
  ~NtpAndroidCustomBackgroundService() override;

  void SetThemeCollectionBridge(NtpThemeCollectionBridge* bridge);

  // Returns the bridge to the Java NtpSyncedThemeBridge of this profile,
  // creating it on first use. Java asks for it when NtpSyncedThemeManager
  // attaches to the profile; until then no synced theme is reported to Java.
  NtpSyncedThemeBridge* GetOrCreateSyncedThemeBridge();

  // Replaces the bridge synced themes are reported to; null detaches it.
  void SetSyncedThemeBridgeForTesting(
      std::unique_ptr<NtpSyncedThemeBridge> bridge);

  // Delivers the theme stored in preferences to the synced theme bridge as if
  // it had just arrived from sync. Sync doesn't re-emit a theme that is
  // already stored, e.g. one delivered in a previous session or before the
  // bridge was attached, so the bridge calls this when it attaches.
  void GetStoredContinuousThemeAndNotify();

  // Returns the DataTypeControllerDelegate for the THEMES_ANDROID sync data
  // type, or nullptr if sync is disabled.
  base::WeakPtr<syncer::DataTypeControllerDelegate> GetSyncControllerDelegate();

  // Exposes whether the underlying Android theme sync bridge is ready.
  bool IsThemeSyncReady() const { return is_theme_sync_ready_; }

  // Callback invoked when the underlying theme sync bridge reaches readiness.
  void OnThemeSyncReady();

  // NtpCustomBackgroundServiceBase:
  void SetCustomBackgroundInfo(const GURL& background_url,
                               const GURL& thumbnail_url,
                               const std::string& attribution_line_1,
                               const std::string& attribution_line_2,
                               const GURL& action_url,
                               const std::string& collection_id) override;
  void SelectLocalBackgroundImage(const base::FilePath& path) override;
  void ResetCustomBackgroundInfo() override;
  void RefreshBackgroundIfNeeded() override;
  void OnNextCollectionImageAvailable() override;
  std::optional<int> GetNextRefreshTimestamp() const override;

  // Updates the theme collection background preference with `color` and
  // notifies the sync bridge. Unlike the base class version this also works
  // when the current preference is for a different background, which happens
  // when the image is re-selected from the local theme history.
  //
  // Does nothing if `image_url` is invalid: neither the preference nor sync is
  // touched.
  void UpdateThemeCollectionPrefsWithColor(
      const GURL& image_url,
      const std::string& collection_id,
      const std::string& attribution_line_1,
      const std::string& attribution_line_2,
      const GURL& attribution_action_url,
      SkColor color,
      bool is_daily_refresh);

  // Callback invoked when incoming theme changes are received from Chrome Sync.
  void OnThemeChangedFromSync(const sync_pb::ThemeAndroidSpecifics& specifics);

  // Sets the Chrome color ID and whether it is refreshed daily, clears any
  // custom background image, and notifies the sync bridge.
  void SetChromeColor(int color_id, bool daily_refresh_enabled);

 protected:
  void NotifyAboutBackgrounds() override;

 private:
  // Records the background that is currently applied on this device.
  void SetActiveCustomBackground(const GURL& url,
                                 const std::string& collection_id,
                                 bool daily_refresh_enabled);

  // Determines if `image_url` is the background that is currently applied,
  // with the same daily refresh state. When true, the preference dictionary
  // has already been written by SetCustomBackgroundInfo() and only needs its
  // color updated.
  bool IsActiveCustomBackground(const GURL& image_url,
                                bool is_daily_refresh) const;

  // Determines if the updated background information is for the next daily
  // refresh image.
  //
  // This is true if the new image belongs to the same collection as the
  // current one and daily refresh is enabled for both.
  //
  // `new_info`: The incoming CustomBackground info.
  bool IsNextThemeCollectionImage(const CustomBackground& new_info);

  // Saves a Chrome color (chosen locally or from sync) to prefs without
  // notifying Sync or Java.
  void SetChromeColorPrefs(int color_id, bool daily_refresh_enabled);

  // Saves a synced custom color (`color_payload`) to prefs without notifying
  // Sync or Java.
  void SetCustomColorPrefs(std::string color_payload);

  // Shared helper for `SetChromeColorPrefs()` and `SetCustomColorPrefs()`:
  // overwrites `kNtpAndroidChromeColorDict` as a whole (so Chrome color and
  // custom color keys never coexist) and clears any custom background prefs.
  void ReplaceColorDictPref(base::DictValue color_dict);

  // Pushes the current local custom background state out to Chrome Sync.
  void NotifySyncBridge();

  // Stores the Chrome color via SetChromeColorPrefs() and reports it to the
  // synced theme bridge as a sync update.
  void ApplyChromeColorFromSync(int color_id, bool daily_refresh_enabled);

  // Stores the custom color via `SetCustomColorPrefs()` and reports it to the
  // synced theme bridge as a sync update.
  void ApplyCustomColorFromSync(
      const sync_pb::UserColorTheme& user_color_theme);

  // Clears Chrome color preference, resets the active background state,
  // sets the background dictionary preference, and notifies observers that a
  // theme collection background has been applied from sync.
  void ApplyThemeCollectionFromSync(base::DictValue dict);

  // Clears custom background image and Chrome color preferences, resets
  // the active background state, and notifies observers that the theme
  // has been reset to default from sync.
  void ApplyDefaultThemeFromSync();

  // The profile this service belongs to. Only handed to the Java peer of
  // `synced_theme_bridge_`, which calls back into this service by profile.
  const raw_ptr<Profile> profile_;

  raw_ptr<NtpThemeCollectionBridge> theme_collection_bridge_ = nullptr;

  // The bridge to the Java NtpSyncedThemeBridge; null until Java first asks
  // for it, see GetOrCreateSyncedThemeBridge().
  std::unique_ptr<NtpSyncedThemeBridge> synced_theme_bridge_;

  // Cache of the last user-selected or active custom background state, used
  // to differentiate between daily refresh setup (first select) and
  // subsequent cycle refreshes, and to ignore stale async updates.
  std::optional<CustomBackground> active_custom_background_;

  // The bridge connecting this service to the Chrome Sync engine for Android
  // themes.
  std::unique_ptr<ntp_customization::NtpAndroidThemeSyncBridge>
      theme_sync_bridge_;

  // True only while ApplyThemeCollectionFromSync() writes the custom
  // background dictionary, so that the resulting NotifyAboutBackgrounds() is
  // routed to the synced theme bridge as a sync update. The Java callback runs
  // synchronously within that write, so it must not re-enter this service with
  // a local write, which would be misrouted as a sync update too.
  bool applying_sync_update_ = false;

  // True while updating the primary color in the background preference
  // dictionary. Used to suppress re-entrant NotifyAboutBackgrounds() calls
  // from PrefChangeRegistrar.
  bool updating_color_pref_ = false;

  // True once the underlying theme sync bridge has reached initial readiness
  // (or immediately if theme sync is disabled).
  bool is_theme_sync_ready_ = true;

  base::WeakPtrFactory<NtpAndroidCustomBackgroundService> weak_ptr_factory_{
      this};
};

#endif  // CHROME_BROWSER_NTP_CUSTOMIZATION_NTP_ANDROID_CUSTOM_BACKGROUND_SERVICE_H_
