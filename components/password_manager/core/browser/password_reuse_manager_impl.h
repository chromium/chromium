// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_REUSE_MANAGER_IMPL_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_REUSE_MANAGER_IMPL_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/password_manager/core/browser/hash_password_manager.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_reuse_manager.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"

namespace os_crypt_async {
class Encryptor;
class OSCryptAsync;
}  // namespace os_crypt_async

namespace password_manager {

class PasswordReuseManagerImpl : public PasswordReuseManager,
                                 public PasswordStoreConsumer,
                                 public PasswordStoreInterface::Observer,
                                 public signin::IdentityManager::Observer {
 public:
  explicit PasswordReuseManagerImpl(
      os_crypt_async::OSCryptAsync* os_crypt_async);
  ~PasswordReuseManagerImpl() override;

  // Immediately called after |Init()| to retrieve password hash data for
  // reuse detection.
  void PreparePasswordHashData(
      std::optional<metrics_util::SignInState> sign_in_state_for_metrics);

  // Implements KeyedService interface.
  void Shutdown() override;

  // Implements PasswordReuseManager interface.
  void Init(PrefService* prefs,
            PrefService* local_prefs,
            PasswordStoreInterface* profile_store,
            PasswordStoreInterface* account_store,
            std::unique_ptr<PasswordReuseDetector> password_reuse_detector,
            signin::IdentityManager* identity_manager = nullptr,
            std::unique_ptr<SharedPreferencesDelegate> shared_pref_delegate =
                nullptr) override;
  void ReportMetrics(const std::string& username) override;
  void CheckReuse(const std::u16string& input,
                  const std::string& domain,
                  PasswordReuseDetectorConsumer* consumer) override;
  void SaveGaiaPasswordHash(
      const std::string& username,
      const std::u16string& password,
      bool is_sync_password_for_metrics,
      metrics_util::GaiaPasswordHashChange event) override;
  void SaveEnterprisePasswordHash(const std::string& username,
                                  const std::u16string& password) override;
  void SaveSyncPasswordHash(
      const PasswordHashData& sync_password_data,
      metrics_util::GaiaPasswordHashChange event) override;
  void ClearGaiaPasswordHash(const std::string& username) override;
  void ClearAllGaiaPasswordHash() override;
  void ClearAllEnterprisePasswordHash() override;
  void ClearAllNonGmailPasswordHash() override;
  void SetPasswordReuseManagerSigninNotifier(
      std::unique_ptr<PasswordReuseManagerSigninNotifier> notifier) override;
  void ScheduleEnterprisePasswordURLUpdate() override;
  void MaybeSavePasswordHash(
      const PasswordForm* submitted_form,
      PasswordManagerClient* client,
      std::optional<metrics_util::GaiaPasswordHashChange> event) override;
  HashPasswordManager* GetHashPasswordManager() override;
  void AddObserver(PasswordReuseManager::Observer* observer) override;
  void RemoveObserver(PasswordReuseManager::Observer* observer) override;

 private:
  // Helper function to delay tasks until the HashPasswordManager is ready.
  // If the `hash_password_manager_` is not available, it posts a task to be
  // run later and returns true. Otherwise, returns false.
  template <typename... MethodArgs, typename... CallArgs>
  bool DelayUntilReady(void (PasswordReuseManagerImpl::*method)(MethodArgs...),
                       CallArgs&&... args) {
    if (!hash_password_manager_) {
      // Unretained is safe since `this` will own the callback.
      pending_tasks_.push_back(base::BindOnce(method, base::Unretained(this),
                                              std::forward<CallArgs>(args)...));
      return true;
    }
    return false;
  }

  void InitHashPasswordManager(PrefService* local_prefs);

  void OnOsCryptAsyncReady(scoped_refptr<os_crypt_async::Encryptor> encryptor);

  // Schedules the update of password hashes used by reuse detector.
  // |sign_in_state_for_metrics|, if not nullopt, is used for metrics only.
  void SchedulePasswordHashUpdate(
      std::optional<metrics_util::SignInState> sign_in_state_for_metrics);

  // Executed deferred on Android in order avoid high startup latencies.
  void RequestLoginsFromStores();

  // Implements PasswordStoreConsumer interface.
  void OnGetPasswordStoreResultsOrErrorFrom(
      PasswordStoreInterface* store,
      base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
          results_or_error) override;

  // Implements PasswordStoreInterface::Observer
  void OnLoginsChanged(
      password_manager::PasswordStoreInterface* store,
      const password_manager::PasswordStoreChangeList& changes) override;
  void OnLoginsRetained(
      PasswordStoreInterface* store,
      const std::vector<StoredCredential>& retained_credentials) override;
  void OnLoginsRetainedImpl(
      PasswordForm::Store store_type,
      const std::vector<StoredCredential>& retained_credentials);

  // Implements signin::IdentityManager::Observer.
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;

#if BUILDFLAG(IS_ANDROID)
  // Checks Android SharedPreferences for pending Gaia credentials matching the
  // current primary account and saves the password hash if present. When
  // `is_init` is true, access outcome histograms are not recorded and saves are
  // logged as `SAVED_FROM_SHARED_PREFS_ON_INIT` instead of
  // `SAVED_ON_CHROME_SIGNIN`.
  void SaveGaiaPasswordHashFromSharedPrefs(bool is_init);
#endif

  // Saves |username| and a hash of |password| for password reuse checking.
  // |is_gaia_password| indicates if it is a Gaia account. |event| is used for
  // metric logging. |is_sync_password_for_metrics| is whether account belong to
  // the password is a primary account with sync the feature turned on.
  void SaveProtectedPasswordHash(const std::string& username,
                                 const std::u16string& password,
                                 bool is_sync_password_for_metrics,
                                 bool is_gaia_password,
                                 metrics_util::GaiaPasswordHashChange event);

  // Schedules the given |task| to be run on the 'background_task_runner_'.
  bool ScheduleTask(base::OnceClosure task);

  // Clears existing cached passwords stored on the account store and schedules
  // a request to re-fetch.
  void AccountStoreStateChanged();

  void CheckReuseImpl(const std::u16string& input,
                      const std::string& domain,
                      base::WeakPtr<PasswordReuseDetectorConsumer> consumer);

  // A callback for when the password hash list on `hash_password_manager_`
  // might have changed.
  void HashPasswordManagerStateChanged(const std::string& username);

  // TaskRunner for tasks that run on the main sequence (the UI thread).
  scoped_refptr<base::SequencedTaskRunner> main_task_runner_;

  // TaskRunner for all the background operations.
  scoped_refptr<base::SequencedTaskRunner> background_task_runner_;

  raw_ptr<PrefService> prefs_ = nullptr;

  scoped_refptr<PasswordStoreInterface> profile_store_;
  base::ScopedObservation<PasswordStoreInterface,
                          PasswordStoreInterface::Observer>
      profile_store_observation_{this};

  scoped_refptr<PasswordStoreInterface> account_store_;
  base::ScopedObservation<PasswordStoreInterface,
                          PasswordStoreInterface::Observer>
      account_store_observation_{this};

  raw_ptr<signin::IdentityManager> identity_manager_ = nullptr;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};

  std::unique_ptr<SharedPreferencesDelegate> shared_pref_delegate_;

  // Return value of PasswordStoreInterface::AddSyncEnabledOrDisabledCallback().
  base::CallbackListSubscription account_store_cb_list_subscription_;

  // The `reuse_detector_`, owned by this PasswordReuseManager instance, but
  // living on the background thread. `base::OnTaskRunnerDeleter` ensures it is
  // deleted asynchronously on `background_task_runner_` after all previously
  // queued tasks, both on `Shutdown()` and on destruction.
  std::unique_ptr<PasswordReuseDetector, base::OnTaskRunnerDeleter>
      reuse_detector_{nullptr, base::OnTaskRunnerDeleter(nullptr)};

  // Notifies PasswordReuseManager about sign-in events.
  std::unique_ptr<PasswordReuseManagerSigninNotifier> notifier_;

  // Responsible for saving, clearing, retrieving and encryption of a password
  // hash data in preferences.
  std::unique_ptr<HashPasswordManager> hash_password_manager_;

  std::vector<base::OnceClosure> pending_tasks_;

  base::CallbackListSubscription state_callback_list_subscription_;

  base::ObserverList<PasswordReuseManager::Observer> observers_;

  base::WeakPtrFactory<PasswordReuseManagerImpl> weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_REUSE_MANAGER_IMPL_H_
