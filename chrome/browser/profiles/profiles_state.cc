// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profiles_state.h"

#include <algorithm>
#include <string>

#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/not_fatal_until.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_delegate.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/browsing_data/content/browsing_data_helper.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "content/public/browser/browsing_data_remover.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/shared_preferences/shared_preferences_manager.h"
#include "base/json/values_util.h"
#include "base/values.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/preferences/android/chrome_shared_preferences.h"
#else
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"
#include "chromeos/ash/components/demo_mode/utils/demo_session_utils.h"
#include "chromeos/ash/components/login/login_state/login_state.h"
#include "chromeos/components/kiosk/kiosk_utils.h"
#else
#include <optional>
#include <string_view>

#include "chrome/browser/profiles/gaia_info_update_service.h"
#include "chrome/browser/profiles/gaia_info_update_service_factory.h"
#include "components/signin/public/base/signin_pref_names.h"
#endif

namespace profiles {

#if BUILDFLAG(IS_ANDROID)
namespace {

// Returns whether `base_name` has an entry in ProfileAttributesStorage
// (prefs::kProfileAttributes in `local_state`). It doesn't check the profile
// directory on disk. Returns false for values that are not profile directory
// names, such as "..", since they have no entry.
bool DoesProfileExist(const PrefService& local_state,
                      const base::FilePath& base_name) {
  return local_state.GetDict(prefs::kProfileAttributes)
      .contains(base_name.AsUTF8Unsafe());
}

}  // namespace
#endif

bool IsMultipleProfilesEnabled() {
#if BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(chrome::android::kAndroidMultiprofile);
#else
  return true;
#endif
}

#if BUILDFLAG(IS_ANDROID)
bool IsProfileDirectoryEphemeralOrDeleted(const PrefService& local_state,
                                          const base::FilePath& base_name) {
  if (base_name.value() == chrome::kInitialProfile) {
    return false;
  }
  if (const base::DictValue* entry =
          local_state.GetDict(prefs::kProfileAttributes)
              .FindDict(base_name.AsUTF8Unsafe());
      entry && entry->FindBool(ProfileAttributesEntry::kProfileIsEphemeral)
                   .value_or(false)) {
    return true;
  }
  return std::ranges::contains(local_state.GetList(prefs::kProfilesDeleted),
                               base::FilePathToValue(base_name));
}
#endif

base::FilePath GetDefaultProfileDir(const base::FilePath& user_data_dir) {
  base::FilePath default_profile_dir(user_data_dir);
  default_profile_dir =
      default_profile_dir.AppendASCII(chrome::kInitialProfile);
  return default_profile_dir;
}

base::FilePath GetLastUsedProfileBaseName(const PrefService& local_state) {
  base::FilePath base_name = local_state.GetFilePath(prefs::kProfileLastUsed);
  if (base_name.empty() || base_name.value() == chrome::kSystemProfileDir) {
    return base::FilePath::FromASCII(chrome::kInitialProfile);
  }
  return base_name;
}

#if BUILDFLAG(IS_ANDROID)
base::FilePath GetLastUsedProfileBaseNameForStartup(
    const PrefService& local_state) {
  const base::FilePath initial_profile =
      base::FilePath::FromASCII(chrome::kInitialProfile);
  if (!IsMultipleProfilesEnabled()) {
    return initial_profile;
  }
  base::FilePath base_name = GetLastUsedProfileBaseName(local_state);
  // The startup profile is chosen from this value, so require a
  // `ProfileAttributesStorage` entry and reject secondary profiles that are
  // ephemeral or deleted. Values that are not profile directory names, such as
  // "..", are also rejected since they have no entry.
  if (!DoesProfileExist(local_state, base_name) ||
      IsProfileDirectoryEphemeralOrDeleted(local_state, base_name)) {
    return initial_profile;
  }
  return base_name;
}

bool ReconcileLastUsedProfileForAndroidStartup(
    const base::FilePath& startup_profile,
    const base::FilePath& command_line_profile) {
  if (!command_line_profile.empty() &&
      command_line_profile == startup_profile) {
    SetLastUsedProfile(startup_profile);
    return true;
  }

  PrefService* local_state = g_browser_process->local_state();
  CHECK(local_state);
  if (GetLastUsedProfileBaseName(*local_state) != startup_profile) {
    SetLastUsedProfile(startup_profile);
  }
  return false;
}
#endif

bool IsValidProfileDirectoryName(const base::FilePath& base_name) {
  if (base_name.empty() || base_name.IsAbsolute() ||
      base_name.EndsWithSeparator() || base_name.ReferencesParent() ||
      base_name.BaseName() != base_name ||
      base_name.value() == base::FilePath::kCurrentDirectory) {
    return false;
  }
  // Require a lossless UTF-8 round-trip so the name can be used as a Local
  // State dictionary key without collapsing to empty (e.g., invalid bytes for
  // the current POSIX locale) or changing code units (e.g., unpaired UTF-16
  // surrogates on Windows).
  const std::string utf8 = base_name.AsUTF8Unsafe();
  return !utf8.empty() && base::IsStringUTF8AllowingNoncharacters(utf8) &&
         base::FilePath::FromUTF8Unsafe(utf8).value() == base_name.value();
}

base::FilePath GetProfileDirFromCommandLine(
    const base::CommandLine& command_line,
    const base::FilePath& user_data_dir) {
  if (!IsMultipleProfilesEnabled() ||
      !command_line.HasSwitch(switches::kProfileDirectory)) {
    return base::FilePath();
  }

  base::FilePath profile_dir =
      command_line.GetSwitchValuePath(switches::kProfileDirectory);
  if (!IsValidProfileDirectoryName(profile_dir) ||
      profile_dir.value() == chrome::kSystemProfileDir ||
      profile_dir.value() == chrome::kGuestProfileDir) {
    return base::FilePath();
  }

  if (command_line.HasSwitch(switches::kIgnoreProfileDirectoryIfNotExists) &&
      !base::DirectoryExists(user_data_dir.Append(profile_dir))) {
    return base::FilePath();
  }

  return profile_dir;
}

void RegisterPrefs(PrefRegistrySimple* registry) {
  // Preferences about global profile information.
  registry->RegisterStringPref(prefs::kProfileLastUsed, std::string());
  registry->RegisterIntegerPref(prefs::kProfilesNumCreated, 1);
  registry->RegisterListPref(prefs::kProfilesLastActive);
  registry->RegisterListPref(prefs::kProfilesDeleted);

  // Preferences about the user manager.
  registry->RegisterBooleanPref(prefs::kBrowserGuestModeEnabled, true);
  registry->RegisterBooleanPref(prefs::kBrowserGuestModeEnforced, false);
  registry->RegisterBooleanPref(prefs::kBrowserAddPersonEnabled, true);
  registry->RegisterBooleanPref(prefs::kForceBrowserSignin, false);
  registry->RegisterBooleanPref(prefs::kBrowserShowProfilePickerOnStartup,
                                true);
  registry->RegisterIntegerPref(
      prefs::kBrowserProfilePickerAvailabilityOnStartup,
      static_cast<int>(ProfilePicker::AvailabilityOnStartup::kEnabled));
  registry->RegisterBooleanPref(prefs::kBrowserProfilePickerShown, false);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  registry->RegisterBooleanPref(
      prefs::kEnterpriseProfileCreationKeepBrowsingData, false);
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
}

void SetLastUsedProfile(const base::FilePath& profile_dir) {
  // We should never be saving the System Profile as the last one used since it
  // shouldn't have a browser.
  if (profile_dir == base::FilePath(chrome::kSystemProfileDir))
    return;

  PrefService* local_state = g_browser_process->local_state();
  CHECK(local_state, base::NotFatalUntil::M162);
  local_state->SetFilePath(prefs::kProfileLastUsed, profile_dir);

#if BUILDFLAG(IS_ANDROID)
  // Without AndroidMultiprofile, Chrome always starts with the initial profile,
  // whose base name `StartupData` writes at startup.
  if (IsMultipleProfilesEnabled()) {
    // Record the profile that Chrome will start with, which falls back to the
    // initial profile if `profile_dir` isn't a known profile or is an
    // ephemeral/deleted secondary profile.
    WriteLastUsedProfileBaseName(
        GetLastUsedProfileBaseNameForStartup(*local_state));
  }
#endif
}

#if BUILDFLAG(IS_ANDROID)
void WriteLastUsedProfileBaseName(const base::FilePath& base_name) {
  // See ProfileManager#getLastUsedProfileBaseName() for how Java uses it.
  base::android::SharedPreferencesManager shared_prefs =
      android::shared_preferences::GetChromeSharedPreferences();
  // Avoid a write at every startup when the base name is already up to date.
  if (shared_prefs.ReadString(kLastUsedProfileBaseNameSharedPreferenceKey,
                              std::string()) == base_name.value()) {
    return;
  }

  shared_prefs.WriteString(kLastUsedProfileBaseNameSharedPreferenceKey,
                           base_name.value());
}
#endif

bool IsRegularUserProfile(Profile* profile) {
  ProfileSelections selections =
      ProfileSelections::Builder()
          .WithRegular(ProfileSelection::kOriginalOnly)  // the default
          // Filter out ChromeOS irregular profiles (login, lock screen...);
          // they are of type kRegular (returns true for `Profile::IsRegular()`)
          // but aren't used to browse the web and users can't configure them.
          .WithAshInternals(ProfileSelection::kNone)
          .Build();
  return selections.ApplyProfileSelection(profile);
}

void RemoveBrowsingDataForProfile(const base::FilePath& profile_path) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  // The BrowsingDataRemover relies on many objects that aren't created in unit
  // tests. Previously this code would depend on content::ResourceDispatcherHost
  // but that's gone, so do a similar hack for now.
  if (!g_browser_process->safe_browsing_service()) {
    return;
  }
#endif

  Profile* profile =
      g_browser_process->profile_manager()->GetProfileByPath(profile_path);
  if (!profile) {
    return;
  }

  // For guest profiles the browsing data is in the OTR profile.
  if (profile->IsGuestSession()) {
    profile = profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  }

  profile->Wipe();
}

#if !BUILDFLAG(IS_ANDROID)
std::u16string GetAvatarNameForProfile(const base::FilePath& profile_path) {
  if (profile_path == ProfileManager::GetGuestProfilePath()) {
    return l10n_util::GetStringUTF16(IDS_GUEST_PROFILE_NAME);
  }

  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();

  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(profile_path);
  if (!entry)
    return l10n_util::GetStringUTF16(IDS_SINGLE_PROFILE_DISPLAY_NAME);

  const std::u16string profile_name_to_display = entry->GetName();
  // If the user has set their local profile name on purpose.
  bool is_default_name = entry->IsUsingDefaultName();
  if (!is_default_name)
    return profile_name_to_display;

  // The profile is signed in and has a GAIA name.
  const std::u16string gaia_name_to_display = entry->GetGAIANameToDisplay();
  if (!gaia_name_to_display.empty())
    return profile_name_to_display;

  // For a single profile that does not have a GAIA name
  // (most probably not signed in), with a default name
  // (i.e. of the form Person %d) not manually set, it should display
  // IDS_SINGLE_PROFILE_DISPLAY_NAME.
  if (storage.GetNumberOfProfiles() == 1u)
    return l10n_util::GetStringUTF16(IDS_SINGLE_PROFILE_DISPLAY_NAME);

  // If the profile is signed in but does not have a GAIA name nor a custom
  // local profile name, show the email address if it exists.
  // Otherwise, show the profile name which is expected to be the local
  // profile name.
  const std::u16string email = entry->GetUserName();
  return email.empty() ? profile_name_to_display : email;
}

#if !BUILDFLAG(IS_CHROMEOS)
void UpdateProfileName(Profile* profile,
                       const std::u16string& new_profile_name) {
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile->GetPath());
  if (!entry) {
    return;
  }

  if (new_profile_name == entry->GetLocalProfileName())
    return;

  // This is only called when updating the profile name through the UI,
  // so we can assume the user has done this on purpose.
  PrefService* pref_service = profile->GetPrefs();
  pref_service->SetBoolean(prefs::kProfileUsingDefaultName, false);

  // Updating the profile preference will cause the profile attributes storage
  // to be updated for this preference.
  pref_service->SetString(prefs::kProfileName,
                          base::UTF16ToUTF8(new_profile_name));
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

bool IsRegularOrGuestSession(const BrowserWindowInterface* browser) {
  const Profile* profile = browser->GetProfile();
  return profile->IsRegularProfile() || profile->IsGuestSession();
}

bool IsGuestModeRequested(const base::CommandLine& command_line,
                          PrefService* local_state,
                          bool show_warning) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_MAC)
  CHECK(local_state, base::NotFatalUntil::M162);

  // Check if guest mode enforcement commandline switch or policy are provided.
  if (command_line.HasSwitch(switches::kGuest) ||
      local_state->GetBoolean(prefs::kBrowserGuestModeEnforced)) {
    // Check if guest mode is allowed by policy.
    if (local_state->GetBoolean(prefs::kBrowserGuestModeEnabled))
      return true;
    if (show_warning) {
      LOG(WARNING) << "Guest mode disabled by policy, launching a normal "
                   << "browser session.";
    }
  }
#endif
  return false;
}

bool IsProfileCreationAllowed() {
  const PrefService* const pref_service = g_browser_process->local_state();
  CHECK(pref_service, base::NotFatalUntil::M162);
  return pref_service->GetBoolean(prefs::kBrowserAddPersonEnabled);
}

// Whether guest mode is globally disabled (for all entry points and users).
bool IsGuestModeGloballyDisabledInternal() {
  const PrefService* const pref_service = g_browser_process->local_state();
  CHECK(pref_service, base::NotFatalUntil::M162);
  return !pref_service->GetBoolean(prefs::kBrowserGuestModeEnabled);
}

bool IsGuestModeEnabled() {
  if (IsGuestModeGloballyDisabledInternal()) {
    return false;
  }

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  // If there are any supervised profiles, disable guest mode.
  if (std::ranges::any_of(g_browser_process->profile_manager()
                              ->GetProfileAttributesStorage()
                              .GetAllProfilesAttributes(),
                          [](const ProfileAttributesEntry* entry) {
                            return entry->IsSupervised() && !entry->IsOmitted();
                          })) {
    return false;
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

  return true;
}

bool IsGuestModeEnabled(const Profile& profile) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  ProfileAttributesEntry* profile_attributes =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile.GetPath());
  if (profile_attributes && profile_attributes->IsSupervised()) {
    return false;
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

  return !IsGuestModeGloballyDisabledInternal();
}

bool IsProfileLocked(const base::FilePath& profile_path) {
  // `g_browser_process` or `profile_manager()` may be null during browser
  // teardown or in unit tests that instantiate a standalone `TestingProfile`
  // without a `ProfileManager`.
  ProfileManager* profile_manager =
      g_browser_process ? g_browser_process->profile_manager() : nullptr;
  if (!profile_manager) {
    return false;
  }

  ProfileAttributesEntry* entry =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_path);
  if (!entry) {
    return false;
  }

  return entry->IsSigninRequired();
}

#if !BUILDFLAG(IS_CHROMEOS)
void UpdateGaiaProfileInfoIfNeeded(Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M162);

  GAIAInfoUpdateService* service =
      GAIAInfoUpdateServiceFactory::GetInstance()->GetForProfile(profile);
  // The service may be null, for example during unit tests.
  if (service)
    service->UpdatePrimaryAccount();
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

bool IsDemoSession() {
#if BUILDFLAG(IS_CHROMEOS)
  return ash::demo_mode::IsDeviceInDemoMode();
#else
  return false;
#endif
}

bool IsChromeAppKioskSession() {
#if BUILDFLAG(IS_CHROMEOS)
  return chromeos::IsChromeAppKioskSession();
#else
  return false;
#endif
}

#if !BUILDFLAG(IS_CHROMEOS)
std::u16string GetDefaultNameForNewEnterpriseProfile(
    std::optional<std::string_view> hosted_domain) {
  std::u16string name;
  if (hosted_domain.has_value() && !hosted_domain->empty()) {
    name = base::UTF8ToUTF16(*hosted_domain);
  } else {
    name = l10n_util::GetStringUTF16(
        IDS_SIGNIN_DICE_WEB_INTERCEPT_ENTERPRISE_PROFILE_NAME);
  }
  CHECK(!name.empty());
  return name;
}

std::u16string GetDefaultNameForNewSignedInProfile(
    const AccountInfo& account_info) {
  CHECK_NE(account_info.IsManaged(), signin::Tribool::kUnknown,
           base::NotFatalUntil::M165);
  if (account_info.IsManaged() == signin::Tribool::kTrue) {
    return GetDefaultNameForNewEnterpriseProfile(
        account_info.GetHostedDomain());
  }
  std::optional<std::string_view> name = account_info.GetGivenName();
  if (!name.has_value()) {
    name = account_info.GetFullName();
  }
  if (name.has_value()) {
    std::u16string profile_name = base::UTF8ToUTF16(*name);
    CHECK(!profile_name.empty());
    return profile_name;
  }
  return GetDefaultNameForNewSignedInProfileWithIncompleteInfo(
      account_info.GetCoreAccountInfo());
}

std::u16string GetDefaultNameForNewSignedInProfileWithIncompleteInfo(
    const CoreAccountInfo& account_info) {
  // As a fallback, use the email of the user as the profile name when extended
  // account info is not available.
  CHECK(!account_info.email.empty());
  return base::UTF8ToUTF16(account_info.email);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace profiles
