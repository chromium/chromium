// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BASE_SIGNIN_PREFS_H_
#define COMPONENTS_SIGNIN_PUBLIC_BASE_SIGNIN_PREFS_H_

#include <optional>

#include "base/containers/flat_set.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/signin/public/base/signin_prefs_accessor.h"
#include "google_apis/gaia/gaia_id.h"

namespace signin {
class GaiaIdHash;
}  // namespace signin

class PrefService;
class PrefRegistrySimple;
class PrefChangeRegistrar;

// Value of the user choice for the Chrome Signin bubble effect.
// - `kNoChoice` is the default value, it is applied when the user made no
// explicit choice yet (on the bubble or the settings).
// - The user can made a choice through the Chrome Signin bubble by accepting or
// declining the bubble leading to `kSignin` and `kDoNotSignin` respectively.
// - Dismissing the bubble multiple times will be treated as `kDoNotSignin` as
// long as the user is in `kNoChoice` mode.
// - There is no way to go back to `kNoChoice` after a choice has been taken or
// applied.
// Theses values are persisted to disk through prefs and logs, they should not
// be renumbered or reused.
// LINT.IfChange(ChromeSigninUserChoice)
enum class ChromeSigninUserChoice {
  kNoChoice = 0,
  kAlwaysAsk = 1,
  kSignin = 2,
  kDoNotSignin = 3,

  kMaxValue = kDoNotSignin,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:ChromeSigninUserChoice)

// Wrapper around `PrefService` to access/update account signin prefs.
// The prefs used here are Chrome specific prefs that are tied to the accounts
// (per account per profile), they do not contain information about the
// accounts, see also `AccountInfo`.
// Creating the pref entries is lazy. It will be first be created when writing a
// value. Reading from an non-existing pref will return the default value of
// that pref.
// Allows managing the prefs lifecycle per account, destroying them when needed.
// This is expected to be done when the account cookies are cleared, except for
// the primary account.
// Account information are stored in a dictionary for which the key is the
// `GaiaId` of the account. The account's `GaiaId` used are expected to be
// accounts known in Chrome (Signed in/out accounts or primary account).
class SigninPrefs {
 public:
  explicit SigninPrefs(PrefService& pref_service);
  ~SigninPrefs();

  // Pref access:
  // Writing a value will create the account dictionary and the pref value if
  // any of those do not exist yet. It is expected be to used with a valid
  // `gaia_id` for an account that is in Chrome (except for
  // `Set/GetChromeSigninInterceptionUserChoice`, which treat an empty
  // `gaia_id` as a no-op / `kNoChoice`).
  // Reading a value from a pref dictionary or a data pref that do not exist yet
  // will return the default value of that pref or std::nullopt if a default
  // value does apply.

  void SetChromeSigninInterceptionUserChoice(
      const GaiaId& gaia_id,
      ChromeSigninUserChoice user_choice);
  ChromeSigninUserChoice GetChromeSigninInterceptionUserChoice(
      const GaiaId& gaia_id) const;

  // Sets the stable account ID for the given account.
  void SetAccountMetricsId(const GaiaId& gaia_id, int id);
  // Returns the stable account ID for the given account, or std::nullopt if not
  // set.
  std::optional<int> GetAccountMetricsId(const GaiaId& gaia_id) const;

  // Sets that the account is capped for metrics ID allocation.
  // Being capped means no new IDs will be allocated because the limit of 100
  // accounts has been reached.
  void SetAccountMetricsIdCapped(const GaiaId& gaia_id);
  bool IsAccountMetricsIdCapped(const GaiaId& gaia_id) const;

  // Gets the next unassigned account metrics ID.
  int GetNextAccountMetricsUnassignedId() const;
  // Sets the next unassigned account metrics ID.
  void SetNextAccountMetricsUnassignedId(int id);

  // Last primary account signin time.
  void SetChromeLastSigninTime(const GaiaId& gaia_id,
                               base::Time last_signin_time);
  void ClearAllChromeLastSigninTime();
  std::optional<base::Time> GetChromeLastSigninTime(
      const GaiaId& gaia_id) const;

  // Last signout time.
  void SetChromeLastSignoutTime(const GaiaId& gaia_id,
                                base::Time last_signout_time);
  std::optional<base::Time> GetChromeLastSignoutTime(
      const GaiaId& gaia_id) const;

  // This pref is primarily used for the reprompt logic of the Chrome Signin
  // bubble. It could be used for other purposes but may be altered unexpectedly
  // when settings related to the Chrome Signin bubble are modified by the user.
  // Note: This pref will be cleared when the user explicitly sets the setting
  // to not signin to chrome automatically.
  //
  // Last Chrome Signin Bubble Decline time.
  void SetChromeSigninInterceptionLastBubbleDeclineTime(
      const GaiaId& gaia_id,
      base::Time last_decline_time);
  void ClearChromeSigninInterceptionLastBubbleDeclineTime(
      const GaiaId& gaia_id);
  std::optional<base::Time> GetChromeSigninInterceptionLastBubbleDeclineTime(
      const GaiaId& gaia_id) const;

  // Chrome Signin reprompt count.
  int IncrementChromeSigninBubbleRepromptCount(const GaiaId& gaia_id);
  int GetChromeSigninBubbleRepromptCount(const GaiaId& gaia_id) const;
  void ClearChromeSigninBubbleRepromptCount(const GaiaId& gaia_id);

  int IncrementChromeSigninInterceptionDismissCount(const GaiaId& gaia_id);
  int GetChromeSigninInterceptionDismissCount(const GaiaId& gaia_id) const;

  void IncrementPasswordSigninPromoImpressionCount(const GaiaId& gaia_id);
  int GetPasswordSigninPromoImpressionCount(const GaiaId& gaia_id) const;

  void IncrementAddressSigninPromoImpressionCount(const GaiaId& gaia_id);
  int GetAddressSigninPromoImpressionCount(const GaiaId& gaia_id) const;

  void IncrementBookmarkSigninPromoImpressionCount(const GaiaId& gaia_id);
  int GetBookmarkSigninPromoImpressionCount(const GaiaId& gaia_id) const;

  void IncrementBookmarkManagerSigninPromoImpressionCount(
      const GaiaId& gaia_id);
  int GetBookmarkManagerSigninPromoImpressionCount(const GaiaId& gaia_id) const;

  void IncrementBookmarkManagerSigninPromoDismissCount(const GaiaId& gaia_id);
  int GetBookmarkManagerSigninPromoDismissCount(const GaiaId& gaia_id) const;

  void IncrementSearchAIModeSigninPromoImpressionCount(const GaiaId& gaia_id);
  int GetSearchAIModeSigninPromoImpressionCount(const GaiaId& gaia_id) const;

  void IncrementAutofillSigninPromoDismissCount(const GaiaId& gaia_id);
  int GetAutofillSigninPromoDismissCount(const GaiaId& gaia_id) const;

  void IncrementSearchAIModeSigninPromoDismissCount(const GaiaId& gaia_id);
  int GetSearchAIModeSigninPromoDismissCount(const GaiaId& gaia_id) const;

  void SetExtensionsExplicitBrowserSignin(const GaiaId& gaia_id, bool enabled);
  bool GetExtensionsExplicitBrowserSignin(const GaiaId& gaia_id) const;

  void SetBookmarksExplicitBrowserSignin(const GaiaId& gaia_id, bool enabled);
  bool GetBookmarksExplicitBrowserSignin(const GaiaId& gaia_id) const;

#if BUILDFLAG(IS_ANDROID)
  // Per-account Android counterpart of the profile pref
  // `device_signals::prefs::kDeviceSignalsPermanentConsentReceived`.
  void SetDeviceSignalsPermanentConsentReceived(const GaiaId& gaia_id,
                                                bool received);
  bool GetDeviceSignalsPermanentConsentReceived(const GaiaId& gaia_id) const;
#endif  // BUILDFLAG(IS_ANDROID)

  void SetPolicyDisclaimerLastRegistrationFailureTime(
      const GaiaId& gaia_id,
      base::Time last_registration_failure_time);
  void ClearPolicyDisclaimerLastRegistrationFailureTime(const GaiaId& gaia_id);
  std::optional<base::Time> GetPolicyDisclaimerLastRegistrationFailureTime(
      const GaiaId& gaia_id) const;

  void SetSearchAIModeSigninPromoLastImpressionTime(
      const GaiaId& gaia_id,
      base::Time last_impression_time);
  std::optional<base::Time> GetSearchAIModeSigninPromoLastImpressionTime(
      const GaiaId& gaia_id) const;

  // History sync promo on the history page.
  int GetHistoryPageHistorySyncPromoShownCount(const GaiaId& gaia_id) const;
  void IncrementHistoryPageHistorySyncPromoShownCount(const GaiaId& gaia_id);

  std::optional<base::Time>
  GetHistoryPageHistorySyncPromoLastDismissedTimestamp(
      const GaiaId& gaia_id) const;
  void SetHistoryPageHistorySyncPromoLastDismissedTimestamp(
      const GaiaId& gaia_id,
      base::Time last_dismissed_timestamp);

  void SetHistoryPageHistorySyncPromoShownAfterDismissal(const GaiaId& gaia_id);
  bool GetHistoryPageHistorySyncPromoShownAfterDismissal(
      const GaiaId& gaia_id) const;

  // Avatar button promo prefs (nested under
  // `AvatarButtonPromoCountDictionary`).
  void IncrementAvatarButtonHistorySyncPromoShownCount(const GaiaId& gaia_id);
  int GetAvatarButtonHistorySyncPromoShownCount(const GaiaId& gaia_id) const;
  void IncrementAvatarButtonHistorySyncPromoUsedCount(const GaiaId& gaia_id);
  int GetAvatarButtonHistorySyncPromoUsedCount(const GaiaId& gaia_id) const;

  void IncrementAvatarButtonBatchUploadPromoShownCount(const GaiaId& gaia_id);
  int GetAvatarButtonBatchUploadPromoShownCount(const GaiaId& gaia_id) const;
  void IncrementAvatarButtonBatchUploadPromoUsedCount(const GaiaId& gaia_id);
  int GetAvatarButtonBatchUploadPromoUsedCount(const GaiaId& gaia_id) const;

  void IncrementAvatarButtonBatchUploadBookmarkPromoShownCount(
      const GaiaId& gaia_id);
  int GetAvatarButtonBatchUploadBookmarkPromoShownCount(
      const GaiaId& gaia_id) const;
  void IncrementAvatarButtonBatchUploadBookmarkPromoUsedCount(
      const GaiaId& gaia_id);
  int GetAvatarButtonBatchUploadBookmarkPromoUsedCount(
      const GaiaId& gaia_id) const;

  void IncrementAvatarButtonBatchUploadWindows10DepreciationPromoShownCount(
      const GaiaId& gaia_id);
  int GetAvatarButtonBatchUploadWindows10DepreciationPromoShownCount(
      const GaiaId& gaia_id) const;
  void IncrementAvatarButtonBatchUploadWindows10DepreciationPromoUsedCount(
      const GaiaId& gaia_id);
  int GetAvatarButtonBatchUploadWindows10DepreciationPromoUsedCount(
      const GaiaId& gaia_id) const;

  void IncrementAvatarButtonSigninPromoShownCount(const GaiaId& gaia_id);
  int GetAvatarButtonSigninPromoShownCount(const GaiaId& gaia_id) const;
  void IncrementAvatarButtonSigninPromoUsedCount(const GaiaId& gaia_id);
  int GetAvatarButtonSigninPromoUsedCount(const GaiaId& gaia_id) const;
  void SetAvatarButtonSigninPromoLastShownTime(const GaiaId& gaia_id,
                                               base::Time last_shown_time);
  std::optional<base::Time> GetAvatarButtonSigninPromoLastShownTime(
      const GaiaId& gaia_id) const;

  // Surfaces that maintain independent per-account cross-device sign-in promo
  // impression and dismissal state under `CrossDevicePromoPrefs`.
  enum class CrossDevicePromoSurface {
    kHistory,
    kBookmarkSave,
    kPasswordSave,
    kAddressSave,
    kPaymentSave,
    kMaxValue = kPaymentSave,
  };

  // Per-account cross-device sign-in promo state of a single surface (nested
  // under `CrossDevicePromoPrefs` -> `<surface>`).
  struct CrossDevicePromoState {
    friend bool operator==(const CrossDevicePromoState&,
                           const CrossDevicePromoState&) = default;

    int shown_count = 0;
    int dismissed_count = 0;
    std::optional<base::Time> last_dismissed_time;
  };
  CrossDevicePromoState GetCrossDevicePromoState(
      const GaiaId& gaia_id,
      CrossDevicePromoSurface surface) const;
  void SetCrossDevicePromoState(const GaiaId& gaia_id,
                                CrossDevicePromoSurface surface,
                                const CrossDevicePromoState& state);

  // Updates the dismiss count of the promo and last time it was dismissed.
  void IncrementBookmarkBatchUploadPromoDismissCountWithLastTime(
      const GaiaId& gaia_id);
  // Returns the number of time the promo was dismissed and the last time it was
  // dismissed.
  std::pair<int, std::optional<base::Time>>
  GetBookmarkBatchUploadPromoDismissCountWithLastTime(const GaiaId& gaia_id);

  // Batch Upload promo preference: records the number of remaining local data
  // items that were not moved after the last batch upload.
  void SetBatchUploadLastUploadRemainingLocalDataCount(const GaiaId& gaia_id,
                                                       int count);
  std::optional<int> GetBatchUploadLastUploadRemainingLocalDataCount(
      const GaiaId& gaia_id) const;

  // Smart Account Switching role of an account, used to slice profile metrics
  // by the tag carried by the profile's current primary account. A
  // promo-initiated switch moves the user from an original primary account to a
  // target account on the device (either in-profile or into a new profile).
  // Returning to the original account in the switched profile tags it
  // `kSwitchedBack` (preserving the original switch time), and signing in to
  // any other untagged account clears all switching tags of the profile.
  // These values are persisted to disk through prefs and logs; they should not
  // be renumbered or reused.
  // LINT.IfChange(AccountSwitchingTag)
  enum class AccountSwitchingTag {
    // Default value for accounts without a Smart Account Switching role.
    kNone = 0,
    // The original primary account left behind in the source profile after
    // switching to a new profile.
    kSwitchedFrom = 1,
    // The target account the user switched to (either in-profile or in the
    // newly created profile).
    kSwitchedTo = 2,
    // The original primary account after the user returns to it in the switched
    // profile.
    kSwitchedBack = 3,

    kMaxValue = kSwitchedBack,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountSwitchingTag)

  // Smart Account Switching tag of `gaia_id` and the time of the switch that
  // set it. `tag` must not be `kNone` and `switch_time` must not be null.
  // `GetAccountSwitchingTag()` returns `kNone` if unset or invalid. Callers
  // starting a new switch should call `ClearAllAccountSwitchingTags()` first,
  // so that prior tags and any source account hash are cleared.
  void SetAccountSwitchingTag(const GaiaId& gaia_id,
                              AccountSwitchingTag tag,
                              base::Time switch_time);
  AccountSwitchingTag GetAccountSwitchingTag(const GaiaId& gaia_id) const;
  std::optional<base::Time> GetAccountSwitchingTime(
      const GaiaId& gaia_id) const;
  // Stores the hash of the original account that a Smart Account Switching
  // switch (in-profile or to a new profile) originated from on the switched-to
  // `gaia_id`, so returning to the original account is tagged `kSwitchedBack`
  // only when the switch-back occurs. Stored as a `GaiaIdHash` rather than a
  // raw `GaiaId` because this pref lives under `gaia_id` (the switched-to
  // account) and is not cleaned up when the original account signs out.
  // `source_account_hash` must be valid.
  void SetAccountSwitchingSourceAccountHash(
      const GaiaId& gaia_id,
      const signin::GaiaIdHash& source_account_hash);
  // Returns the `GaiaId` of the first tagged account whose stored source
  // account hash matches `source_account_hash`, or `std::nullopt`.
  std::optional<GaiaId> FindAccountSwitchedFrom(
      const signin::GaiaIdHash& source_account_hash) const;
  // Clears the Smart Account Switching tags, switch times, and source account
  // hashes of all accounts. No-op (no pref write) if none is set.
  void ClearAllAccountSwitchingTags();

  // Rolling 28-day UTC active-day bitmask and last active UTC day for
  // measuring Google web account alignment. `last_active_day` must not be null.
  int GetGoogleWebActiveDaysBitmask(const GaiaId& gaia_id) const;
  std::optional<base::Time> GetGoogleWebLastActiveDay(
      const GaiaId& gaia_id) const;
  void SetGoogleWebActiveDays(const GaiaId& gaia_id,
                              int active_days_bitmask,
                              base::Time last_active_day);

  // Multi-account Smart Account Switching promo state (stored in the
  // `signin.multiple_accounts_metadata_list` pref). State is keyed
  // bi-directionally by the unordered pair `{gaia_id_1, gaia_id_2}` (so
  // swapping the arguments accesses the same entry; both IDs must be non-empty
  // and distinct). All entries referencing a removed account are automatically
  // pruned by `RemoveAllAccountPrefsExcept()`.
  int IncrementAccountSwitchingPromoShownCount(const GaiaId& gaia_id_1,
                                               const GaiaId& gaia_id_2);
  int GetAccountSwitchingPromoShownCount(const GaiaId& gaia_id_1,
                                         const GaiaId& gaia_id_2) const;
  int IncrementAccountSwitchingPromoIgnoreCount(const GaiaId& gaia_id_1,
                                                const GaiaId& gaia_id_2);
  int GetAccountSwitchingPromoIgnoreCount(const GaiaId& gaia_id_1,
                                          const GaiaId& gaia_id_2) const;
  int IncrementAccountSwitchingPromoExplicitDismissalCount(
      const GaiaId& gaia_id_1,
      const GaiaId& gaia_id_2);
  int GetAccountSwitchingPromoExplicitDismissalCount(
      const GaiaId& gaia_id_1,
      const GaiaId& gaia_id_2) const;
  void SetAccountSwitchingPromoSuppressedBySwitch(const GaiaId& gaia_id_1,
                                                  const GaiaId& gaia_id_2);
  bool IsAccountSwitchingPromoSuppressedBySwitch(const GaiaId& gaia_id_1,
                                                 const GaiaId& gaia_id_2) const;
  // Start time and completed switch-back count of the Arm 1 Smart Account
  // Switching 7-day switch-back window for `{gaia_id_1, gaia_id_2}`. At most
  // one pair per profile should have an active window; callers starting a new
  // one should call `ClearAllAccountSwitchingSwitchBackWindows()` first.
  void SetAccountSwitchingSwitchBackWindowStartTime(const GaiaId& gaia_id_1,
                                                    const GaiaId& gaia_id_2,
                                                    base::Time start_time);
  std::optional<base::Time> GetAccountSwitchingSwitchBackWindowStartTime(
      const GaiaId& gaia_id_1,
      const GaiaId& gaia_id_2) const;
  int IncrementAccountSwitchingSwitchBackCount(const GaiaId& gaia_id_1,
                                               const GaiaId& gaia_id_2);
  int GetAccountSwitchingSwitchBackCount(const GaiaId& gaia_id_1,
                                         const GaiaId& gaia_id_2) const;
  // Clears the switch-back window start time and switch-back count across all
  // pairs because at most one window exists per profile and callers (e.g.
  // sign-out, account removal, or feature rollback) may not know both
  // `GaiaId`s of the active pair. No-op (no pref write) if none is set.
  void ClearAllAccountSwitchingSwitchBackWindows();

  // Note: `callback` will be notified on every change in the single-account
  // dictionary and multi-account metadata list.
  static void ObserveSigninPrefsChanges(PrefChangeRegistrar& registrar,
                                        base::RepeatingClosure callback);

  // Checks if single-account prefs exist for the given `gaia_id`.
  bool HasAccountPrefs(const GaiaId& gaia_id) const;

  // Keeps all prefs with the gaia ids given in `gaia_ids_to_keep`.
  // This is done this way since we usually are not aware of the accounts that
  // are not there anymore, so we remove all accounts that should not be kept
  // instead of removing a specific account. Also prunes any multi-account
  // entries referencing removed accounts. Returns the number of single-account
  // dictionaries that were removed.
  size_t RemoveAllAccountPrefsExcept(
      const base::flat_set<GaiaId>& gaia_ids_to_keep);

  static void RegisterProfilePrefs(PrefRegistrySimple* registry);
  void MigrateObsoleteSigninPrefs();

  void SetDeprecatedPrefForTesting(const GaiaId& gaia_id);
  std::optional<int> GetDeprecatedPrefForTesting(const GaiaId& gaia_id);

 private:
  const raw_ref<PrefService> pref_service_;
  SigninPrefsAccessor accessor_;
};

#endif  // COMPONENTS_SIGNIN_PUBLIC_BASE_SIGNIN_PREFS_H_
