// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_ACCOUNT_TRACKER_SERVICE_H_
#define COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_ACCOUNT_TRACKER_SERVICE_H_

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/scoped_java_ref.h"
#endif

class AccountCapabilities;
class PrefRegistrySimple;
class PrefService;

namespace gfx {
class Image;
}

namespace signin {
class IdentityManager;
void SimulateSuccessfulFetchOfAccountInfo(IdentityManager*,
                                          const CoreAccountId&,
                                          std::string_view,
                                          const GaiaId&,
                                          std::string_view,
                                          std::string_view,
                                          std::string_view,
                                          std::string_view,
                                          std::string_view);
void SimulateAccountImageFetch(signin::IdentityManager*,
                               const CoreAccountId&,
                               const std::string& image_url_with_size,
                               const gfx::Image&);
}  // namespace signin

// Retrieves and caches GAIA information about Google Accounts.
class AccountTrackerService {
 public:
  using AccountInfoCallback =
      base::RepeatingCallback<void(const AccountInfo& info)>;
  // std::string is used instead of GaiaId for migration purposes (in the past
  // accounts were saved using email as the identifier).
  // TODO(crbug.com/503729501): Remove this after migration is finished.
  using GaiaIdMightBeEmail = std::string;

#if BUILDFLAG(IS_CHROMEOS)
  // Possible values for the kAccountIdMigrationState preference.
  // Keep in sync with OAuth2LoginAccountRevokedMigrationState histogram enum.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // TODO(crbug.com/40268200): Remove the migration code after enough users
  // have migrated.
  enum AccountIdMigrationState {
    MIGRATION_NOT_STARTED = 0,
    MIGRATION_IN_PROGRESS = 1,
    MIGRATION_DONE = 2,
    NUM_MIGRATION_STATES
  };
#endif

  // Initializes the list of accounts from `pref_service` and loads images from
  // `user_data_dir`. If `user_data_dir` is empty, images will not be saved to
  // nor loaded from disk.
  AccountTrackerService(PrefService* pref_service,
                        base::FilePath user_data_dir);

  AccountTrackerService(const AccountTrackerService&) = delete;
  AccountTrackerService& operator=(const AccountTrackerService&) = delete;

  ~AccountTrackerService();

  // Registers the preferences used by AccountTrackerService.
  static void RegisterPrefs(PrefRegistrySimple* registry);

  // Returns the list of known accounts and for which gaia IDs
  // have been fetched.
  std::vector<AccountInfo> GetAccounts() const;
  AccountInfo GetAccountInfo(const CoreAccountId& account_id) const;
  AccountInfo FindAccountInfoByGaiaId(const GaiaId& gaia_id) const;
  AccountInfo FindAccountInfoByEmail(std::string_view email) const;

  // Picks the correct account_id for the specified account depending on the
  // migration state.
  CoreAccountId PickAccountIdForAccount(const GaiaId& gaia,
                                        std::string_view email) const;

  // Seeds the account whose account_id is given by PickAccountIdForAccount()
  // with its corresponding gaia id and email address.  Returns the same
  // value PickAccountIdForAccount() when given the same arguments.
  CoreAccountId SeedAccountInfo(
      const GaiaId& gaia,
      const std::string& email,
      std::optional<signin_metrics::AccessPoint> access_point =
          std::optional<signin_metrics::AccessPoint>());

  // Seeds the account represented by |info|. If the account is already tracked
  // and compatible, the empty fields will be updated with values from |info|.
  // If after the update IsValid() is true, OnAccountUpdated will be fired.
  CoreAccountId SeedAccountInfo(AccountInfo info);

  // Seeds the accounts with |accounts|. The primary account id is
  // passed to keep it from getting removed.
  void SeedAccountsInfo(const std::vector<AccountInfo>& accounts,
                        const std::optional<CoreAccountId>& primary_account_id,
                        bool should_remove_stale_accounts);

  // Sets whether the account is a Unicorn account.
  void SetIsChildAccount(const CoreAccountId& account_id,
                         bool is_child_account);

  // Sets whether the account is under advanced protection.
  void SetIsAdvancedProtectionAccount(const CoreAccountId& account_id,
                                      bool is_under_advanced_protection);

  void RemoveAccount(const CoreAccountId& account_id);

  // Sets or clears the override for a specific capability for the account.
  // Set `override_value` to `std::nullopt` to clear the override.
  void SetCapabilityOverride(const CoreAccountId& account_id,
                             std::string_view capability_name,
                             std::optional<signin::Tribool> override_value);

#if BUILDFLAG(IS_CHROMEOS)
  AccountIdMigrationState GetMigrationState() const;
  void SetMigrationDone();
#endif

  // If set, this callback will be invoked whenever the details of a tracked
  // account changes (e.g. account's info, image, |is_child_account|...).
  void SetOnAccountUpdatedCallback(AccountInfoCallback callback);

  // If set, this callback will be invoked whenever an existing account with a
  // valid GaiaId gets removed from |accounts_| (i.e. stops being tracked).
  void SetOnAccountRemovedCallback(AccountInfoCallback callback);

  // Flushes the account changes to disk. The flush happens asynchronously and
  // this function does not block on disk IO.
  void CommitPendingAccountChanges();

 protected:
  // Available to be called in tests.
  void SetAccountInfoFromUserInfo(const CoreAccountId& account_id,
                                  const AccountInfo& fetched_user_info);

  // Updates the account image. Does nothing if |account_id| does not exist in
  // |accounts_|.
  void SetAccountImage(const CoreAccountId& account_id,
                       const std::string& image_url_with_size,
                       const gfx::Image& image);

  // Updates the account capabilities in AccountInfo for |account_id|. Does
  // nothing if |account_id| does not exist in |accounts_|.
  void SetAccountCapabilities(const CoreAccountId& account_id,
                              const AccountCapabilities& account_capabilities);

 private:
  friend class AccountFetcherService;
  friend class AccountTrackerServiceTest;
  friend void signin::SimulateSuccessfulFetchOfAccountInfo(
      signin::IdentityManager*,
      const CoreAccountId&,
      std::string_view,
      const GaiaId&,
      std::string_view,
      std::string_view,
      std::string_view,
      std::string_view,
      std::string_view);
  friend void signin::SimulateAccountImageFetch(signin::IdentityManager*,
                                                const CoreAccountId&,
                                                const std::string&,
                                                const gfx::Image&);

  // `account_info` is passed by value because `on_account_updated_callback_`
  // may synchronously call `StopTrackingAccount()` and erase the entry from
  // `accounts_`.
  void MaybeNotifyAccountUpdated(AccountInfo account_info);
  void MaybeNotifyAccountRemoved(const AccountInfo& account_info);

  // Start tracking `account_id` (`account_id` must not be empty).
  void StartTrackingAccount(const CoreAccountId& account_id);
  bool IsTrackingAccount(const CoreAccountId& account_id);
  void StopTrackingAccount(const CoreAccountId& account_id);

  // Load the current state of the account info from the preferences file.
  void LoadFromPrefs();
  void SaveToPrefs(const AccountInfo& account);
  void SaveToPrefsAndMaybeNotifyAccountUpdated(const AccountInfo& account);

  base::DictValue* FindOrCreateDictForAccount(ScopedListPrefUpdate& update,
                                              const CoreAccountId& account_id);

  void RemoveFromPrefs(const GaiaIdMightBeEmail& account_id);

  // Used to load/save account images from/to disc.
  base::FilePath GetImagePathFor(const GaiaIdMightBeEmail& account_id);

  void OnAccountImageLoaded(const CoreAccountId& account_id, gfx::Image image);
  void LoadAccountImagesFromDisk();
  void SaveAccountImageToDisk(const CoreAccountId& account_id,
                              const gfx::Image& image,
                              std::string_view image_url_with_size);
  void OnAccountImageUpdated(const CoreAccountId& account_id,
                             const std::string& image_url_with_size,
                             bool success);
  void RemoveAccountImageFromDisk(const GaiaIdMightBeEmail& account_id);

  // Returns whether the accounts are all keyed by gaia id. This should
  // be the case when the migration state is set to MIGRATION_DONE.
  bool AreAllAccountsMigrated() const;

#if BUILDFLAG(IS_CHROMEOS)
  // Migrate accounts to be keyed by gaia id instead of normalized email.
  // Requires that the migration state is set to MIGRATION_IN_PROGRESS.
  void MigrateToGaiaId();

  // Computes the new migration state. The state is saved to preference
  // before performing the migration in order to support resuming the
  // migration if necessary during the next load.
  AccountIdMigrationState ComputeNewMigrationState() const;

  // Updates the migration state in the preferences.
  void SetMigrationState(AccountIdMigrationState state);

  // Returns the saved migration state in the preferences.
  static AccountIdMigrationState GetMigrationState(
      const PrefService* pref_service);
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Update the child status on the provided account.
  // This does not notify observers, or persist updates to disk - the caller
  // is responsible for doing so.
  // Returns true if the child status was modified, false otherwise.
  bool UpdateAccountInfoChildStatus(AccountInfo& account_info,
                                    bool is_child_account);

  // Updates the avatar image and URL on `account_info` in memory and queues an
  // async disk write (which persists `kLastDownloadedImageURLWithSizeKey` to
  // prefs on success only if the account already exists in prefs). Does not
  // call `SaveToPrefs()` or `MaybeNotifyAccountUpdated()`. Callers persisting
  // other fields via `SaveToPrefs()` must do so before calling this method.
  void UpdateAccountImage(AccountInfo& account_info,
                          std::string_view image_url_with_size,
                          const gfx::Image& image);

  const raw_ptr<PrefService> pref_service_ = nullptr;  // Not owned.
  const base::FilePath user_data_dir_;

  std::map<CoreAccountId, AccountInfo> accounts_;

  AccountInfoCallback on_account_updated_callback_;
  AccountInfoCallback on_account_removed_callback_;

  // Task runner used for file operations on avatar images.
  scoped_refptr<base::SequencedTaskRunner> image_storage_task_runner_;

  SEQUENCE_CHECKER(sequence_checker_);

  // Used to pass weak pointers of |this| to tasks created by
  // |image_storage_task_runner_|.
  base::WeakPtrFactory<AccountTrackerService> weak_factory_{this};
};

#endif  // COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_ACCOUNT_TRACKER_SERVICE_H_
