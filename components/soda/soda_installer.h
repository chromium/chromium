// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SODA_SODA_INSTALLER_H_
#define COMPONENTS_SODA_SODA_INSTALLER_H_

#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "base/component_export.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/soda/constants.h"

class PrefService;

namespace speech {

// Installer of SODA (Speech On-Device API). This is a singleton because there
// is only one installation of SODA per device.
// SODA is not supported on some Chrome OS devices. Chrome OS callers should
// check if ash::features::kOnDeviceSpeechRecognition is enabled before
// trying to access the SodaInstaller instance.
class COMPONENT_EXPORT(SODA_INSTALLER) SodaInstaller {
 public:
  // Error codes passed to the observers.
  enum class ErrorCode {
    kUnspecifiedError,  // a default error.
    kNeedsReboot,       // libsoda requires an OS reboot on ChromeOS.
  };

  // Observer of the SODA (Speech On-Device API) installation.
  class Observer : public base::CheckedObserver {
   public:
    // Called when the SODA binary component and the language pack for this
    // language code are installed.
    virtual void OnSodaInstalled(LanguageCode language_code) = 0;

    // Called if there is an error in the SODA installation. If the language
    // code is LanguageCode::kNone, the error is for the SODA binary; otherwise
    // it is for the language pack.
    virtual void OnSodaInstallError(LanguageCode language_code,
                                    ErrorCode error_code) = 0;

    // Called during the SODA installation. Progress is the weighted average of
    // the combined download percentage of the SODA binary and the language pack
    // for this language code.
    virtual void OnSodaProgress(LanguageCode language_code, int progress) = 0;
  };

  SodaInstaller();
  virtual ~SodaInstaller();
  SodaInstaller(const SodaInstaller&) = delete;
  SodaInstaller& operator=(const SodaInstaller&) = delete;

  static SodaInstaller* GetInstance();

  // Registers user preferences related to the Speech On-Device API (SODA)
  // component.
  static void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

  // Initialize SODA if any SODA-utilising feature is enabled. Intended to be
  // called during embedder startup. Checks whether SODA is due for
  // uninstallation, and if so, triggers uninstallation.
  virtual void Init(PrefService* profile_prefs, PrefService* global_prefs);

  // Schedules a SODA language pack for uninstallation. The language pack will
  // not be uninstalled if it's the default language for an enabled feature that
  // uses it. The SODA binary will be uninstalled when the last installed
  // language pack is uninstalled. On ChromeOS, on-demand consumers outside
  // `IsAnyFeatureUsingSodaEnabled()` must call `SetUninstallTimer()` (or
  // `InstallLanguage()`) on active use so their pack does not expire after 30
  // days.
  void SetUninstallTimer(PrefService* global_prefs, std::string_view language);

  // Gets the directory path of the installed SODA lib bundle, or an empty path
  // if not installed. Currently Chrome OS only, returns empty path on other
  // platforms.
  virtual base::FilePath GetSodaBinaryPath() const = 0;

  // Gets the directory path of the installed SODA language bundle given a
  // localized language code in BCP-47 (e.g. "en-US"), or an empty
  // path if not installed. Currently Chrome OS only, returns empty path on
  // other platforms.
  virtual base::FilePath GetLanguagePath(std::string_view language) const = 0;

  // Installs the user-selected SODA language model. Called by
  // LiveCaptionController when the kLiveCaptionEnabled or
  // kLiveCaptionLanguageCode preferences change. `language` is a localized
  // language e.g. "en-US". `global_prefs` is passed as part of component
  // registration for the non-ChromeOS implementation.
  virtual void InstallLanguage(std::string_view language,
                               PrefService* global_prefs) = 0;

  // Uninstalls the language pack given a localized language code in BCP-47
  // (e.g. "en-US");
  virtual void UninstallLanguage(std::string_view language,
                                 PrefService* global_prefs) = 0;

  // Installs the SODA binary. `global_prefs` is passed as part of component
  // registration for the non-chromeos implementation.
  virtual void InstallSoda(PrefService* global_prefs) = 0;

  // Gets all installed and installable language codes supported by SODA
  // (in BCP-47 format).
  virtual std::vector<std::string> GetAvailableLanguages() const = 0;

  // Get the name of language DLC for a certain locale. This is currently only
  // being used in `SodaInstallerImplChromeOS`.
  virtual std::string GetLanguageDlcNameForLocale(
      std::string_view locale) const;

  // Returns whether or not SODA and the given language pack are installed on
  // this device. Will return a stale value until InstallSoda() and
  // InstallLanguage() have run and asynchronously returned an answer.
  bool IsSodaInstalled(LanguageCode language_code) const;

  // Returns whether or not the SODA binary is installed.
  bool IsSodaBinaryInstalled() const;

  // Adds an observer to the observer list.
  void AddObserver(Observer* observer);

  // Removes an observer from the observer list.
  void RemoveObserver(Observer* observer);

  // Returns whether the given SODA language pack is currently downloading or
  // the SODA language pack is installed but the SODA library is still
  // downloading.
  bool IsSodaLanguageDownloading(LanguageCode language_code) const;

  // Returns whether the SODA library is downloading or the given SODA language
  // pack is downloading.
  bool IsSodaDownloading(LanguageCode language_code) const;

  // Returns the error encountered while installing SODA for the language code
  // or SODA binary.
  std::optional<ErrorCode> GetSodaInstallErrorCode(
      LanguageCode language_code) const;

  // TODO(crbug.com/40783492): Consider creating a MockSodaInstaller class that
  // implements these test-specific methods.
  void NeverDownloadSodaForTesting() {
    never_download_soda_for_testing_ = true;
  }

  // The SODA binary is encoded as LanguageCode::kNone.
  void NotifySodaInstalledForTesting(
      LanguageCode language_code = LanguageCode::kNone);
  void NotifySodaErrorForTesting(
      LanguageCode language_code = LanguageCode::kNone,
      ErrorCode error = ErrorCode::kUnspecifiedError);
  void UninstallSodaForTesting();
  void NotifySodaProgressForTesting(
      int progress,
      LanguageCode language_code = LanguageCode::kEnUs);
  bool IsAnyLanguagePackInstalledForTesting() const;

  const std::set<LanguageCode> InstalledLanguages() const;
  // Gets a list of locales enabled by the Finch flag.
  virtual std::vector<std::string> GetLiveCaptionEnabledLanguages() const;

  // Registers a language pack by adding it to the preference tracking the
  // installed SODA language packs.
  virtual void RegisterLanguage(std::string_view language,
                                PrefService* global_prefs);

  virtual void UnregisterLanguage(std::string_view language,
                                  PrefService* global_prefs);

  bool IsLanguageEnabled(std::string_view language);

  // Returns whether `language_code` matches an available language pack.
  bool IsLanguageAvailable(LanguageCode language_code) const;

  // Uninstalls unused language packs. Uninstalls the SODA binary if no
  // installed language packs remain.
  void MaybeUninstallSoda(PrefService* profile_prefs,
                          PrefService* global_prefs);

  // Returns whether SODA was used recently.
  bool WasSodaUsedRecently(PrefService* global_prefs);

 protected:
  // Initializes language state and mounts or installs registered packs. On
  // ChromeOS, when no feature in `IsAnyFeatureUsingSodaEnabled()` is enabled,
  // only packs with a non-expired deletion timer are mounted without re-arming
  // their timers.
  virtual void InitLanguages(PrefService* profile_prefs,
                             PrefService* global_prefs);

  // Registers the preference tracking the installed SODA language packs.
  static void RegisterRegisteredLanguagePackPref(PrefRegistrySimple* registry);

  // Uninstalls SODA and associated language model(s). On some platforms, disc
  // space may not be freed immediately.
  virtual void UninstallSoda(PrefService* global_prefs) = 0;

  // Notifies the observers that the installation of the SODA binary and the
  // language pack for this language code has completed.
  void NotifyOnSodaInstalled(LanguageCode language_code);

  // Notifies the observers that there is an error in the SODA installation.
  // If the language code is LanguageCode::kNone, the error is for the SODA
  // binary; otherwise it is for the language pack.
  void NotifyOnSodaInstallError(LanguageCode language_code,
                                ErrorCode error_code);

  // Notifies the observers of the combined progress as the SODA binary and
  // language pack are installed. Progress is the download percentage out of
  // 100.
  void NotifyOnSodaProgress(LanguageCode language_code, int progress);

  // Unregisters all language packs by clearing the preference tracking the
  // installed SODA language packs.
  void UnregisterLanguages(PrefService* global_prefs);

  // Removes any scheduled deletion time recorded for a ChromeOS regional
  // language pack in `prefs::kSodaRegionalScheduledDeletionTimes`. No-op on
  // non-ChromeOS platforms.
  void ClearRegionalDeletionTime(PrefService* global_prefs,
                                 std::string_view language);

  // Returns whether or not the language pack for a given language is
  // installed. The language should be localized in BCP-47, e.g. "en-US".
  bool IsLanguageInstalled(LanguageCode language_code) const;

  // Any new feature whose pref keeps SODA installed across sessions should be
  // added here. On ChromeOS, on-demand consumers not tracked here must refresh
  // `SetUninstallTimer()` (or call `InstallLanguage()`) on active use.
  bool IsAnyFeatureUsingSodaEnabled(PrefService* prefs) const;

  // Returns the scheduled deletion time for `language`, or a null `base::Time`
  // if no timer is set or `language` is unsupported.
  base::Time GetScheduledDeletionTime(const PrefService* global_prefs,
                                      std::string_view language) const;

  base::ObserverList<Observer> observers_;
  bool soda_binary_installed_ = false;
  bool soda_installer_initialized_ = false;
  bool is_soda_downloading_ = false;
  bool never_download_soda_for_testing_ = false;

  // Tracks all downloaded language packs.
  std::set<LanguageCode> installed_languages_;
  // Maps language codes to their install progress.
  base::flat_map<LanguageCode, double> language_pack_progress_;

  // The error state for the language code.
  base::flat_map<LanguageCode, ErrorCode> error_codes_;

 private:
  friend class SodaInstallerImplChromeOSTest;
  friend class SodaInstallerImplTest;

  // Returns the scheduled deletion time stored in
  // `prefs::kSodaRegionalScheduledDeletionTimes` for `regional_key`, or a null
  // `base::Time` if unset or on non-ChromeOS platforms.
  base::Time GetRegionalScheduledDeletionTime(
      const PrefService* global_prefs,
      std::string_view regional_key) const;

  // Returns the canonical locale key in
  // `prefs::kSodaRegionalScheduledDeletionTimes` if `language` is an available
  // ChromeOS regional pack without an entry in `kLanguageComponentConfigs`.
  // Always returns `std::nullopt` on non-ChromeOS platforms or when
  // `kCrosSodaRegionalAutoUninstall` is disabled.
  std::optional<std::string> GetRegionalDeletionTimeKey(
      std::string_view language) const;

  // Clears remaining untimed `kLanguageComponentConfigs` entries (such as the
  // default `"en-US"` pref entry) on ChromeOS after a current or prior
  // expiration when no pack was used recently. Returns true if any entry was
  // removed. Always returns false on non-ChromeOS platforms.
  bool ClearUntimedLeftoverLanguagePacks(PrefService* global_prefs,
                                         bool had_expiration_this_pass);

#if !BUILDFLAG(IS_CHROMEOS)
  bool IsLanguageActiveDefault(std::string_view language,
                               PrefService* profile_prefs) const;
#endif  // !BUILDFLAG(IS_CHROMEOS)
};

}  // namespace speech

#endif  // COMPONENTS_SODA_SODA_INSTALLER_H_
