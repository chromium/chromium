// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_STORE_PASSWORD_STORE_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_STORE_PASSWORD_STORE_H_

#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/cancelable_callback.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/strong_alias.h"
#include "build/build_config.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/password_store_backend.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/password_store_change.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/smart_bubble_stats_store.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"

namespace syncer {
class DataTypeControllerDelegate;
}  // namespace syncer

namespace password_manager {

using metrics_util::GaiaPasswordHashChange;

class PasswordStoreConsumer;

// Partial, cross-platform implementation for storing form passwords.
// The login request/manipulation API is not threadsafe and must be used
// from the UI thread.
// PasswordStoreSync is a hidden base class because only PasswordSyncBridge
// needs to access these methods.
class PasswordStore : public PasswordStoreInterface {
 public:
  explicit PasswordStore(std::unique_ptr<PasswordStoreBackend> backend);

  PasswordStore(const PasswordStore&) = delete;
  PasswordStore& operator=(const PasswordStore&) = delete;

  // Always call this too on the UI thread.
  // TODO(crbug.com/40185648): Move initialization into the core interface, too.
  void Init();

  // RefcountedKeyedService:
  void ShutdownOnUIThread() override;

  // PasswordStoreInterface:
  ActionableError GetError() const override;
  void AddLogin(StoredCredential form,
                base::OnceClosure completion = base::DoNothing()) override;
  void AddLogins(std::vector<StoredCredential> forms,
                 base::OnceClosure completion = base::DoNothing()) override;
  void UpdateLogin(StoredCredential form,
                   base::OnceClosure completion = base::DoNothing()) override;
  void UpdateLogins(std::vector<StoredCredential> forms,
                    base::OnceClosure completion = base::DoNothing()) override;
  void UpdateLoginWithPrimaryKey(
      StoredCredential new_form,
      const StoredCredential& old_primary_key,
      base::OnceClosure completion = base::DoNothing()) override;
  void RemoveLogin(const base::Location& location,
                   const StoredCredential& form) override;
  void RemoveLoginsCreatedBetween(const base::Location& location,
                                  base::Time delete_begin,
                                  base::Time delete_end,
                                  base::OnceCallback<void(bool)> completion =
                                      base::NullCallback()) override;
  void DisableAutoSignInForOrigins(
      const base::RepeatingCallback<bool(const GURL&)>& origin_filter,
      base::OnceClosure completion = base::NullCallback()) override;
  void Unblocklist(
      const PasswordFormDigest& form_digest,
      base::OnceClosure completion = base::NullCallback()) override;
  void GetLogins(const PasswordFormDigest& form,
                 base::WeakPtr<PasswordStoreConsumer> consumer) override;
  void GetAutofillableLogins(
      base::WeakPtr<PasswordStoreConsumer> consumer) override;
  void GetAllLogins(base::WeakPtr<PasswordStoreConsumer> consumer) override;
  void GetAllLoginsWithAffiliationAndBrandingInformation(
      base::WeakPtr<PasswordStoreConsumer> consumer) override;
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  SmartBubbleStatsStore* GetSmartBubbleStatsStore() override;
  std::unique_ptr<syncer::DataTypeControllerDelegate>
  CreateSyncControllerDelegate() override;
  void OnSyncServiceInitialized(syncer::SyncService* sync_service) override;
  base::CallbackListSubscription AddSyncEnabledOrDisabledCallback(
      base::RepeatingClosure sync_enabled_or_disabled_cb) override;
  PasswordStoreBackend* GetBackendForTesting() override;
  void OnContextDestroyed() override;

 protected:
  friend class base::RefCountedThreadSafe<PasswordStore>;

  ~PasswordStore() override;

  // Whether `OnContextDestroyed()` should retain this store when
  // `kDestroyPasswordStoreOnProfileShutdown` is disabled. Overridden by
  // `TestPasswordStore` so test doubles are destroyed at the end of each test.
  // TODO(crbug.com/595110688): Remove once PasswordStore is a KeyedService.
  virtual bool ShouldRetainAfterContextDestroyed() const;

 private:
  // Represents different triggers that may require requesting all logins from
  // the password store. Entries should not be renumbered and numeric values
  // should never be reused. Always keep this enum in sync with the
  // corresponding LoginsChangedTrigger in enums.xml.
  enum class LoginsChangedTrigger {
    ExternalUpdate = 0,
    Addition = 1,
    Update = 2,
    Deletion = 3,
    BatchDeletion = 4,
    Unblocklisting = 5,
    // Must be last.
    kMaxValue = Unblocklisting,
  };

  // Called on the main thread after initialization is completed.
  // |success| is true if initialization was successful. Invokes
  // |post_init_callback_|.
  void OnInitCompleted(bool success);

  // Binds `method` and `args` to this store. Unless
  // `features::kDestroyPasswordStoreOnProfileShutdown` is enabled, the
  // callbacks hold a strong reference that keeps the store alive until they are
  // destroyed. This preserves the store lifetime from before the feature: the
  // backend owns such callbacks until it is destroyed after shutdown.
  // TODO(crbug.com/595110688): Remove these wrapper functions once callbacks
  // are always bound with weak pointers (feature cleanup).
  template <typename Method, typename... Args>
  auto BindOnceToThis(Method method, Args&&... args) {
    if (base::FeatureList::IsEnabled(
            features::kDestroyPasswordStoreOnProfileShutdown)) {
      return base::BindOnce(method, weak_ptr_factory_.GetWeakPtr(),
                            std::forward<Args>(args)...);
    }
    return base::BindOnce(method, base::WrapRefCounted(this),
                          std::forward<Args>(args)...);
  }
  template <typename Method, typename... Args>
  auto BindRepeatingToThis(Method method, Args&&... args) {
    if (base::FeatureList::IsEnabled(
            features::kDestroyPasswordStoreOnProfileShutdown)) {
      return base::BindRepeating(method, weak_ptr_factory_.GetWeakPtr(),
                                 std::forward<Args>(args)...);
    }
    return base::BindRepeating(method, base::WrapRefCounted(this),
                               std::forward<Args>(args)...);
  }

  // Notifies observers that password store data may have been changed. If
  // available, it forwards the changes to observers. Otherwise, all logins are
  // requested and forwarded to `NotifyLoginsRetainedOnMainSequence`.
  void NotifyLoginsChangedOnMainSequence(
      LoginsChangedTrigger change_event,
      base::expected<std::optional<PasswordStoreChangeList>,
                     PasswordStoreBackendError>);

  // Notifies observers with all logins remaining after a modifying operation.
  void NotifyLoginsRetainedOnMainSequence(
      base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
          result);

  // Called when the backend reports that sync has been enabled or disabled.
  void NotifySyncEnabledOrDisabledOnMainSequence();

  // Helper to notify observers via OnErrorStateChanged if the actionable error
  // differs from `last_reported_actionable_error_`.
  void NotifyObserversIfErrorStateChanged(ActionableError error);

  // Helper to forward the backend logins result or error to the consumer,
  // notifying observers via OnErrorStateChanged if the result is an error.
  void ForwardLoginsResultOrError(
      base::WeakPtr<PasswordStoreConsumer> consumer,
      base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
          result);

  // The following methods notify observers that the password store may have
  // been modified via NotifyLoginsChangedOnMainSequence(). Note that there is
  // no guarantee that the called method will actually modify the password store
  // data.
  void UnblocklistInternal(base::OnceClosure completion,
                           std::vector<StoredCredential> forms);

  // This member is called to perform the actual interaction with the storage.
  // The backend is injected via the public constructor, this member owns the
  // instance and deletes it by calling PasswordStoreBackend::Shutdown on it.
  std::unique_ptr<PasswordStoreBackend> backend_;

  // TaskRunner for tasks that run on the main sequence (usually the UI thread).
  // TODO(crbug.com/40185050): Move into backend_.
  scoped_refptr<base::SequencedTaskRunner> main_task_runner_;

  // See PasswordStoreInterface::AddSyncEnabledOrDisabledCallback(). Wrapped in
  // unique_ptr so it can be destroyed earlier, in ShutdownOnUIThread(),
  // cancelling the existing callbacks.
  std::unique_ptr<base::RepeatingClosureList> sync_enabled_or_disabled_cbs_ =
      std::make_unique<base::RepeatingClosureList>();

  // The observers.
  base::ObserverList<Observer, /*check_empty=*/true> observers_;

  base::Time construction_time_;

  // Any call to |this| before backend initialization is complete is preserved
  // here to be executed afterwards by chaining in FIFO order. Callback is
  // invoked inside OnInitCompleted().
  base::OnceClosure post_init_callback_ = base::DoNothing();

  // Caches the most recent reported actionable error so duplicate reports
  // with the exact same error are skipped.
  std::optional<ActionableError> last_reported_actionable_error_;

  // Set by `OnContextDestroyed()`.
  bool is_context_destroyed_ = false;

  base::WeakPtrFactory<PasswordStore> weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_STORE_PASSWORD_STORE_H_
