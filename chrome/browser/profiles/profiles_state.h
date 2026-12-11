// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PROFILES_PROFILES_STATE_H_
#define CHROME_BROWSER_PROFILES_PROFILES_STATE_H_

#include <string>

#include "build/build_config.h"
#include "build/chromeos_buildflags.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include <optional>
#include <string_view>
#include <vector>
#endif

class AccountInfo;
struct CoreAccountInfo;
class BrowserWindowInterface;
class PrefRegistrySimple;
class PrefService;
class Profile;

namespace base {
class CommandLine;
class FilePath;
}  // namespace base

namespace profiles {

// Assortment of methods for dealing with profiles.
// TODO(michaelpg): Most of these functions can be inlined or moved to more
// appropriate locations.

// Checks if multiple profiles is enabled. On Android, this follows
// `chrome::android::kAndroidMultiprofile`. Code shared with other platforms
// should check this instead of the feature directly.
bool IsMultipleProfilesEnabled();

#if BUILDFLAG(IS_ANDROID)
// Returns whether `base_name` is a secondary profile marked ephemeral in
// `prefs::kProfileAttributes` or listed in `prefs::kProfilesDeleted`. These
// directories are swept during startup cleanup and must not be selected as the
// startup profile. Always returns false for the initial ('Default') profile,
// which is never deleted on Android.
bool IsProfileDirectoryEphemeralOrDeleted(const PrefService& local_state,
                                          const base::FilePath& base_name);

// The Java SharedPreferences key that holds the base name of the profile that
// Chrome is expected to start with, so that Java can read it before native is
// initialized. Must match
// ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME.
inline constexpr char kLastUsedProfileBaseNameSharedPreferenceKey[] =
    "Chrome.Profiles.LastUsedProfileBaseName";

// Writes `base_name` to `kLastUsedProfileBaseNameSharedPreferenceKey`. Called
// when Chrome starts with a profile, and, with AndroidMultiprofile, from
// `SetLastUsedProfile()` and when a profile is added.
void WriteLastUsedProfileBaseName(const base::FilePath& base_name);

// Returns the base name of the last used profile to start Chrome with on
// Android. Falls back to the initial profile if AndroidMultiprofile is
// disabled, if none is recorded, if it names the system profile, if the name
// has no entry in `ProfileAttributesStorage` (`prefs::kProfileAttributes` in
// `local_state`), or if `IsProfileDirectoryEphemeralOrDeleted()` is true.
base::FilePath GetLastUsedProfileBaseNameForStartup(
    const PrefService& local_state);

// Reconciles `prefs::kProfileLastUsed` with the `startup_profile` already
// selected by `StartupData`. If `command_line_profile` matches
// `startup_profile`, records it as last used and returns true (indicating an
// explicit `--profile-directory` launch). Otherwise, repairs a stale
// `prefs::kProfileLastUsed` to `startup_profile` if they differ (including
// after a fallback or when AndroidMultiprofile is disabled) and returns false.
bool ReconcileLastUsedProfileForAndroidStartup(
    const base::FilePath& startup_profile,
    const base::FilePath& command_line_profile);
#endif

// Returns the path to the default profile directory, based on the given
// user data directory.
base::FilePath GetDefaultProfileDir(const base::FilePath& user_data_dir);

// Returns the base name of the last used profile recorded in `local_state`.
// Falls back to the initial profile if none is recorded or it names the system
// profile.
base::FilePath GetLastUsedProfileBaseName(const PrefService& local_state);

// Returns whether `base_name` is a valid single profile directory name
// (non-empty, relative, no path separators, no path traversal, not ".", and
// round-trips through UTF-8). Accepts `chrome::kSystemProfileDir` and
// `chrome::kGuestProfileDir`.
bool IsValidProfileDirectoryName(const base::FilePath& base_name);

// Returns the profile directory specified with --profile-directory on
// `command_line`, if multiple profiles are enabled. Returns an empty path if no
// profile directory is specified, if the value is invalid (including the system
// and guest profile directories), or if
// --ignore-profile-directory-if-not-exists is also specified and the directory
// doesn't exist in `user_data_dir`.
base::FilePath GetProfileDirFromCommandLine(
    const base::CommandLine& command_line,
    const base::FilePath& user_data_dir);

// Register multi-profile related preferences in Local State.
void RegisterPrefs(PrefRegistrySimple* registry);

// Sets the last used profile pref to |profile_dir|, unless |profile_dir| is the
// System Profile directory, which is an invalid last used profile. On Android
// with AndroidMultiprofile, also writes the base name of the profile that
// Chrome will start with, see `WriteLastUsedProfileBaseName()`.
void SetLastUsedProfile(const base::FilePath& profile_dir);

// Returns true if the profile is a regular profile and specifically not an Ash
// internal profile. Callers who do not care about checking for Ash internal
// profiles should use `Profile::IsRegularProfile()` instead.
bool IsRegularUserProfile(Profile* profile);

// Deletes all browsing data for the profile given by `profile_path` using a
// `BrowsingDataRemover` if the profile is loaded in `ProfileManager`.
void RemoveBrowsingDataForProfile(const base::FilePath& profile_path);

#if !BUILDFLAG(IS_ANDROID)
// Returns the display name of the specified on-the-record profile (or guest),
// specified by |profile_path|, used in the avatar button or user manager. If
// |profile_path| is the guest path, it will return IDS_GUEST_PROFILE_NAME. If
// there is only one local profile present, it will return
// IDS_SINGLE_PROFILE_DISPLAY_NAME, unless the profile has a user entered
// custom name.
std::u16string GetAvatarNameForProfile(const base::FilePath& profile_path);

#if !BUILDFLAG(IS_CHROMEOS)
// Update the name of |profile| to |new_profile_name|. This updates the profile
// preferences, which triggers an update in the ProfileAttributesStorage. This
// method should be called when the user is explicitely changing the profile
// name, as it will always set |prefs::kProfileUsingDefaultName| to false.
void UpdateProfileName(Profile* profile,
                       const std::u16string& new_profile_name);

#endif  // !BUILDFLAG(IS_CHROMEOS)

// Returns whether the |browser|'s profile is not incognito (a regular profile
// or a guest session).
// The distinction is needed because guest profiles and incognito profiles are
// implemented as off-the-record profiles.
bool IsRegularOrGuestSession(const BrowserWindowInterface* browser);

// Returns true if starting in guest mode is requested at startup (e.g. through
// command line argument). If |show_warning| is true, send a warning if guest
// mode is requested but not allowed by policy.
bool IsGuestModeRequested(const base::CommandLine& command_line,
                          PrefService* local_state,
                          bool show_warning);

// Returns true if profile creation is allowed by prefs.
bool IsProfileCreationAllowed();

// Returns true if guest mode is allowed by prefs, for an entry point not
// associated with a specific profile.
bool IsGuestModeEnabled();

// Returns true if guest mode is allowed by prefs, for an entry point that is
// associated with |profile|.
bool IsGuestModeEnabled(const Profile& profile);

// Returns true if sign in is required to browse as this profile.  Call with
// profile->GetPath() if you have a profile pointer.
// TODO(mlerman): Refactor appropriate calls to
// ProfileAttributesStorage::IsSigninRequired to call here instead.
bool IsProfileLocked(const base::FilePath& profile_path);

#if !BUILDFLAG(IS_CHROMEOS)
// Starts an update for a new version of the Gaia profile picture and other
// profile info.
void UpdateGaiaProfileInfoIfNeeded(Profile* profile);
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Returns true if the current session is a Demo session.
bool IsDemoSession();

// Returns true if the current session is a Chrome App Kiosk session.
bool IsChromeAppKioskSession();

#if !BUILDFLAG(IS_CHROMEOS)
// Returns the default name for a new enterprise profile. Never returns an empty
// string.
// The type of `hosted_domain` matches `AccountInfo::GetHostedDomain()`:
// - std::nullopt means that the account's hosted domain is unknown.
// - Empty string means that an account does not have hosted domain.
std::u16string GetDefaultNameForNewEnterpriseProfile(
    std::optional<std::string_view> hosted_domain = std::nullopt);

// Returns the default name for a new signed-in profile, based on
// `account_info`. `account_info.IsManaged()` must not be
// `signin::Tribool::kUnknown`. For managed accounts, delegates to
// `GetDefaultNameForNewEnterpriseProfile()` using `GetHostedDomain()`. For
// non-managed accounts, uses the given name, falling back to the full name or
// email (which must be non-empty if both names are absent). Never returns an
// empty string.
std::u16string GetDefaultNameForNewSignedInProfile(
    const AccountInfo& account_info);

// Returns the default name for a new signed-in profile when only
// `CoreAccountInfo` is available (uses `account_info.email`, which must be
// non-empty). Never returns an empty string.
std::u16string GetDefaultNameForNewSignedInProfileWithIncompleteInfo(
    const CoreAccountInfo& account_info);
#endif  // !BUILDFLAG(IS_CHROMEOS)

#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace profiles

#endif  // CHROME_BROWSER_PROFILES_PROFILES_STATE_H_
