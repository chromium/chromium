// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_store/password_store_built_in_backend.h"

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/password_manager/core/browser/affiliation/affiliated_match_helper.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/get_logins_with_affiliations_request_handler.h"
#include "components/password_manager/core/browser/password_store/login_database.h"
#include "components/password_manager/core/browser/password_store/login_database_async_helper.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store.h"
#include "components/password_manager/core/browser/password_store/password_store_backend.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_metrics_recorder.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/password_store_util.h"
#include "components/password_manager/core/browser/sync/password_store_sync.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/sync/model/proxy_data_type_controller_delegate.h"
#include "components/sync/service/sync_service.h"

namespace password_manager {

namespace {

using SuccessStatus = PasswordStoreBackendMetricsRecorder::SuccessStatus;

// Creates a metrics callback for expected read or write results.
template <typename Result>
base::OnceCallback<Result(Result)> ReportMetricsForResultCallback(
    MethodName method_name) {
  PasswordStoreBackendMetricsRecorder metrics_reporter(
      BackendInfix("BuiltInBackend"), method_name,
      PasswordStoreBackendMetricsRecorder::PasswordStoreAndroidBackendType::
          kNone);
  return base::BindOnce(
      [](PasswordStoreBackendMetricsRecorder reporter,
         Result result) -> Result {
        if (!result.has_value()) {
          reporter.RecordMetrics(SuccessStatus::kError, result.error());
        } else {
          reporter.RecordMetrics(SuccessStatus::kSuccess, std::nullopt);
        }
        return result;
      },
      std::move(metrics_reporter));
}

// Records in a pref that passwords were deleted via sync. The pref is used to
// report metrics.
base::expected<std::optional<PasswordStoreChangeList>,
               PasswordStoreBackendError>
MaybeRecordPasswordDeletionViaSync(
    base::RepeatingCallback<void(password_manager::IsAccountStore)>
        write_prefs_callback,
    std::optional<PasswordStoreChangeList> password_store_change_list,
    bool is_account_store) {
  bool hasCredentialRemoval = std::ranges::any_of(
      *password_store_change_list, [](const PasswordStoreChange& change) {
        return change.type() == PasswordStoreChange::REMOVE;
      });
  if (hasCredentialRemoval) {
    write_prefs_callback.Run(
        password_manager::IsAccountStore(is_account_store));
  }
  return password_store_change_list;
}

bool ShouldForwardSyncErrorToStore(
    syncer::SyncService::UserActionableError error) {
  using SyncError = syncer::SyncService::UserActionableError;
  switch (error) {
    case SyncError::kTrustedVaultRecoverabilityDegradedForPasswords:
    case SyncError::kTrustedVaultRecoverabilityDegradedForEverything:
    case SyncError::kBookmarksLimitExceeded:
#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
    case SyncError::kPasskeysLocked:
#endif  // !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_IOS)
    case SyncError::kDeviceManagementError:
      // TODO(crbug.com/539816393): Update this case if it needs to block saving
#endif  // BUILDFLAG(IS_IOS)

      return false;  // These errors aren't directly actionable (yet).
    case SyncError::kNone:
    case SyncError::kNeedsPassphrase:
    case SyncError::kSignInNeedsUpdate:
    case SyncError::kNeedsTrustedVaultKeyForPasswords:
    case SyncError::kNeedsTrustedVaultKeyForEverything:
#if !BUILDFLAG(IS_IOS)
    case SyncError::kNeedsSettingsConfirmation:
    case SyncError::kUnrecoverableError:
#endif  // !BUILDFLAG(IS_IOS)
#if BUILDFLAG(IS_ANDROID)
    case SyncError::kNeedsUPMBackendUpgrade:
#endif  // BUILDFLAG(IS_ANDROID)
    case SyncError::kNeedsClientUpgrade:
      // Errors that aren't categorized will block saving.
      return true;
  }
}

base::expected<std::optional<PasswordStoreChangeList>,
               PasswordStoreBackendError>
SyncErrorToBackendError(syncer::SyncService::UserActionableError error) {
  using SyncError = syncer::SyncService::UserActionableError;
  using BackendError = PasswordStoreBackendErrorType;
  switch (error) {
    case SyncError::kNone:
    case SyncError::kBookmarksLimitExceeded:
    case SyncError::kTrustedVaultRecoverabilityDegradedForPasswords:
    case SyncError::kTrustedVaultRecoverabilityDegradedForEverything:
#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
    case SyncError::kPasskeysLocked:
#endif  // !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_IOS)
    case SyncError::kDeviceManagementError:
#endif  // BUILDFLAG(IS_IOS)

      return std::nullopt;  // These errors aren't directly actionable (yet).
    case SyncError::kNeedsPassphrase:
      return base::unexpected(
          PasswordStoreBackendError(BackendError::kNeedsPassphrase));
    case SyncError::kSignInNeedsUpdate:
      return base::unexpected(
          PasswordStoreBackendError(BackendError::kAuthErrorResolvable));
    case SyncError::kNeedsTrustedVaultKeyForPasswords:
    case SyncError::kNeedsTrustedVaultKeyForEverything:
      return base::unexpected(
          PasswordStoreBackendError(BackendError::kKeyRetrievalRequired));
#if !BUILDFLAG(IS_IOS)
    case SyncError::kNeedsSettingsConfirmation:
    case SyncError::kUnrecoverableError:
#endif  // !BUILDFLAG(IS_IOS)
#if BUILDFLAG(IS_ANDROID)
    case SyncError::kNeedsUPMBackendUpgrade:
#endif
    case SyncError::kNeedsClientUpgrade:
      // Errors that aren't categorized will block saving.
      return base::unexpected(
          PasswordStoreBackendError(BackendError::kUncategorized));
  }
}

ActionableError SyncErrorToActionableError(
    syncer::SyncService::UserActionableError error) {
  using SyncError = syncer::SyncService::UserActionableError;
  switch (error) {
    case SyncError::kNone:
      return ActionableError::kNoError;
    case SyncError::kSignInNeedsUpdate:
      return ActionableError::kSignInNeeded;
    case SyncError::kNeedsPassphrase:
      return ActionableError::kNeedsPassphrase;
    case SyncError::kNeedsTrustedVaultKeyForPasswords:
    case SyncError::kNeedsTrustedVaultKeyForEverything:
      return ActionableError::kTrustedVaultKeyNeeded;
    case SyncError::kTrustedVaultRecoverabilityDegradedForPasswords:
    case SyncError::kTrustedVaultRecoverabilityDegradedForEverything:
#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
    case SyncError::kPasskeysLocked:
#endif  // !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
      return ActionableError::kNoError;
#if !BUILDFLAG(IS_IOS)
    case SyncError::kNeedsSettingsConfirmation:
    case SyncError::kUnrecoverableError:
#endif  // !BUILDFLAG(IS_IOS)
#if BUILDFLAG(IS_ANDROID)
    case SyncError::kNeedsUPMBackendUpgrade:
#endif
    case SyncError::kNeedsClientUpgrade:
    case SyncError::kBookmarksLimitExceeded:
#if BUILDFLAG(IS_IOS)
    case SyncError::kDeviceManagementError:
#endif  // BUILDFLAG(IS_IOS)
      return ActionableError::kInactionable;
  }
}

}  // namespace

// TODO(410526044): Make sure `os_crypt_async` is not null.
PasswordStoreBuiltInBackend::PasswordStoreBuiltInBackend(
    std::unique_ptr<LoginDatabase> login_db,
    syncer::WipeModelUponSyncDisabledBehavior
        wipe_model_upon_sync_disabled_behavior,
    PrefService* prefs,
    os_crypt_async::OSCryptAsync* os_crypt_async,
    std::unique_ptr<AffiliatedMatchHelper> affiliated_match_helper)
    : affiliated_match_helper_(std::move(affiliated_match_helper)),
      is_account_store_(IsAccountStore(login_db->is_account_store())),
      pref_service_(prefs),
      os_crypt_async_(os_crypt_async) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(os_crypt_async_);

  background_task_runner_ =
      base::ThreadPool::CreateSequencedTaskRunnerForResource(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          login_db->db_path());
  DCHECK(background_task_runner_);
  helper_ = std::make_unique<LoginDatabaseAsyncHelper>(
      std::move(login_db), base::SequencedTaskRunner::GetCurrentDefault(),
      wipe_model_upon_sync_disabled_behavior);
}

PasswordStoreBuiltInBackend::~PasswordStoreBuiltInBackend() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// TODO: crbug.com/350656597 - Test tracking
// PasswordManagerCredentialRemovalReason::kSync via an integration test
void PasswordStoreBuiltInBackend::NotifyCredentialsChangedForTesting(
    base::PassKey<class PasswordStoreBuiltInBackendPasswordLossMetricsTest>,
    const PasswordStoreChangeList& changes) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  background_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(
          &PasswordStoreSync::NotifyCredentialsChanged,
          base::Unretained(static_cast<PasswordStoreSync*>(helper_.get())),
          changes));
}

void PasswordStoreBuiltInBackend::Shutdown(
    base::OnceClosure shutdown_completed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  affiliated_match_helper_.reset();
  sync_observation_.Reset();
  last_user_actionable_error_ = syncer::SyncService::UserActionableError::kNone;
  last_password_sync_active_ = false;
  if (helper_) {
    background_task_runner_->DeleteSoon(FROM_HERE, std::move(helper_));
    std::move(shutdown_completed).Run();
  }
}

ActionableError PasswordStoreBuiltInBackend::GetError() {
  if (!is_database_initialized_successfully_) {
    return ActionableError::kInactionable;
  }
  return sync_observation_.IsObserving()
             ? SyncErrorToActionableError(
                   sync_observation_.GetSource()->GetUserActionableError())
             : ActionableError::kNoError;
}

void PasswordStoreBuiltInBackend::InitBackend(
    RemoteChangesReceived remote_form_changes_received,
    base::RepeatingClosure sync_enabled_or_disabled_cb,
    base::OnceCallback<void(bool)> completion) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  remote_form_changes_received_callback_ = remote_form_changes_received;
  sync_enabled_or_disabled_cb_ = sync_enabled_or_disabled_cb;

  // To ensure that groups of the kClearUndecryptablePasswords will stay
  // balanced, after the cleanup is done an additional flag check is needed.
  // Users won't reach the flag the normal way since the LoginDB is working
  // correctly and thus flag is never reached.
  // TODO(b/40286735): Remove after this feature is launched.
  if (pref_service_->GetBoolean(prefs::kClearingUndecryptablePasswords)) {
    base::FeatureList::IsEnabled(features::kClearUndecryptablePasswords);
  }

  background_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&LoginDatabaseAsyncHelper::CreateSyncBackend,
                                base::Unretained(helper_.get())));

  auto init_database_callback = base::BindOnce(
      &PasswordStoreBuiltInBackend::OnEncryptorReceived,
      weak_ptr_factory_.GetWeakPtr(), std::move(remote_form_changes_received),
      std::move(sync_enabled_or_disabled_cb), std::move(completion));

  os_crypt_async_->GetInstance(std::move(init_database_callback));
}

void PasswordStoreBuiltInBackend::GetAllLoginsAsync(
    BackendLoginsOrErrorReply callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          &LoginDatabaseAsyncHelper::GetAllLogins,
          base::Unretained(helper_.get())),  // Safe until `Shutdown()`.
      ReportMetricsForResultCallback<base::expected<
          std::vector<StoredCredential>, PasswordStoreBackendError>>(
          MethodName("GetAllLoginsAsync"))
          .Then(std::move(callback)));
}

void PasswordStoreBuiltInBackend::GetAllLoginsWithAffiliationAndBrandingAsync(
    BackendLoginsOrErrorReply callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(helper_);
  auto affiliation_injection = base::BindOnce(
      &PasswordStoreBuiltInBackend::InjectAffiliationAndBrandingInformation,
      weak_ptr_factory_.GetWeakPtr(), std::move(callback));
  GetAllLoginsAsync(std::move(affiliation_injection));
}

void PasswordStoreBuiltInBackend::GetAutofillableLoginsAsync(
    BackendLoginsOrErrorReply callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          &LoginDatabaseAsyncHelper::GetAutofillableLogins,
          base::Unretained(helper_.get())),  // Safe until `Shutdown()`.
      ReportMetricsForResultCallback<base::expected<
          std::vector<StoredCredential>, PasswordStoreBackendError>>(
          MethodName("GetAutofillableLoginsAsync"))
          .Then(std::move(callback)));
}

void PasswordStoreBuiltInBackend::FillMatchingLoginsAsync(
    BackendLoginsOrErrorReply callback,
    bool include_psl,
    const std::vector<PasswordFormDigest>& forms) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  if (forms.empty()) {
    std::move(callback).Run(std::vector<StoredCredential>());
    return;
  }

  background_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          &LoginDatabaseAsyncHelper::FillMatchingLogins,
          base::Unretained(helper_.get()),  // Safe until `Shutdown()`.
          forms, include_psl),
      ReportMetricsForResultCallback<base::expected<
          std::vector<StoredCredential>, PasswordStoreBackendError>>(
          MethodName("FillMatchingLoginsAsync"))
          .Then(std::move(callback)));
}

void PasswordStoreBuiltInBackend::GetGroupedMatchingLoginsAsync(
    const PasswordFormDigest& form_digest,
    BackendLoginsOrErrorReply callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);

  GetLoginsWithAffiliationsRequestHandler(
      form_digest, this, affiliated_match_helper_.get(), std::move(callback));
}

void PasswordStoreBuiltInBackend::AddLoginAsync(
    StoredCredential cred,
    PasswordChangesOrErrorReply callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&LoginDatabaseAsyncHelper::AddLogin,
                     base::Unretained(helper_.get()), std::move(cred)),
      ReportMetricsForResultCallback<base::expected<
          std::optional<PasswordStoreChangeList>, PasswordStoreBackendError>>(
          MethodName("AddLoginAsync"))
          .Then(std::move(callback)));
}

void PasswordStoreBuiltInBackend::UpdateLoginAsync(
    StoredCredential cred,
    PasswordChangesOrErrorReply callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&LoginDatabaseAsyncHelper::UpdateLogin,
                     base::Unretained(helper_.get()), std::move(cred)),
      ReportMetricsForResultCallback<base::expected<
          std::optional<PasswordStoreChangeList>, PasswordStoreBackendError>>(
          MethodName("UpdateLoginAsync"))
          .Then(std::move(callback)));
}

void PasswordStoreBuiltInBackend::RemoveLoginAsync(
    const base::Location& location,
    StoredCredential cred,
    PasswordChangesOrErrorReply callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          &LoginDatabaseAsyncHelper::RemoveLogin,
          base::Unretained(helper_.get()),  // Safe until `Shutdown()`.
          location, std::move(cred)),
      ReportMetricsForResultCallback<base::expected<
          std::optional<PasswordStoreChangeList>, PasswordStoreBackendError>>(
          MethodName("RemoveLoginAsync"))
          .Then(std::move(callback)));
}

void PasswordStoreBuiltInBackend::RemoveLoginsCreatedBetweenAsync(
    const base::Location& location,
    base::Time delete_begin,
    base::Time delete_end,
    PasswordChangesOrErrorReply callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          &LoginDatabaseAsyncHelper::RemoveLoginsCreatedBetween,
          base::Unretained(helper_.get()),  // Safe until `Shutdown()`.
          location, delete_begin, delete_end),
      ReportMetricsForResultCallback<base::expected<
          std::optional<PasswordStoreChangeList>, PasswordStoreBackendError>>(
          MethodName("RemoveLoginsCreatedBetweenAsync"))
          .Then(std::move(callback)));
}

void PasswordStoreBuiltInBackend::DisableAutoSignInForOriginsAsync(
    const base::RepeatingCallback<bool(const GURL&)>& origin_filter,
    base::OnceClosure completion) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(
          base::IgnoreResult(
              &LoginDatabaseAsyncHelper::DisableAutoSignInForOrigins),
          base::Unretained(helper_.get()),  // Safe until `Shutdown()`.
          origin_filter),
      std::move(completion));
}

SmartBubbleStatsStore* PasswordStoreBuiltInBackend::GetSmartBubbleStatsStore() {
  return is_database_initialized_successfully_ ? this : nullptr;
}

std::unique_ptr<syncer::DataTypeControllerDelegate>
PasswordStoreBuiltInBackend::CreateSyncControllerDelegate() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  // Note that a callback is bound for
  // GetSyncControllerDelegate() because this getter itself
  // must also run in the backend sequence, and the proxy object below will take
  // care of that.
  // Since the controller delegate can (only in theory) invoke the factory after
  // `Shutdown` was called, it only returns nullptr then to prevent a UAF.
  return std::make_unique<syncer::ProxyDataTypeControllerDelegate>(
      background_task_runner_,
      base::BindRepeating(
          [](base::WeakPtr<LoginDatabaseAsyncHelper> helper)
              -> base::WeakPtr<syncer::DataTypeControllerDelegate> {
            return helper ? helper->GetSyncControllerDelegate() : nullptr;
          },
          helper_->GetWeakPtr()));
}

void PasswordStoreBuiltInBackend::OnSyncServiceInitialized(
    syncer::SyncService* sync_service) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
#if BUILDFLAG(IS_IOS)
  // On iOS, the profile store is local-only, so no need to observe sync.
  // TODO(crbug.com/464228247): Expand this to other platforms.
  if (!is_account_store_.value()) {
    return;
  }
#endif

  sync_observation_.Reset();
  last_user_actionable_error_ = syncer::SyncService::UserActionableError::kNone;
  last_password_sync_active_ = false;
  if (sync_service) {
    sync_observation_.Observe(sync_service);
  }
}

void PasswordStoreBuiltInBackend::OnStateChanged(syncer::SyncService* sync) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
#if BUILDFLAG(IS_IOS)
  // On iOS, sync is not observed for the profile store.
  if (!is_account_store_.value()) {
    return;
  }
#endif

  CHECK(sync_observation_.IsObservingSource(sync));

  const syncer::SyncService::UserActionableError raw_error =
      sync->GetUserActionableError();
  const syncer::SyncService::UserActionableError current_error =
      ShouldForwardSyncErrorToStore(raw_error)
          ? raw_error
          : syncer::SyncService::UserActionableError::kNone;
  const bool error_changed = (last_user_actionable_error_ != current_error);
  last_user_actionable_error_ = current_error;

  const bool passwords_active =
      sync->GetActiveDataTypes().Has(syncer::PASSWORDS);
  const bool sync_active_changed =
      (last_password_sync_active_ != passwords_active);
  last_password_sync_active_ = passwords_active;

  if (error_changed && remote_form_changes_received_callback_) {
    remote_form_changes_received_callback_.Run(
        SyncErrorToBackendError(current_error));
  }
  if ((error_changed || sync_active_changed) && sync_enabled_or_disabled_cb_) {
    sync_enabled_or_disabled_cb_.Run();
  }
}

void PasswordStoreBuiltInBackend::OnSyncShutdown(syncer::SyncService* sync) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
#if BUILDFLAG(IS_IOS)
  // On iOS, sync is not observed for the profile store.
  if (!is_account_store_.value()) {
    return;
  }
#endif

  CHECK(sync_observation_.IsObservingSource(sync));
  sync_observation_.Reset();
  last_user_actionable_error_ = syncer::SyncService::UserActionableError::kNone;
  last_password_sync_active_ = false;
}

base::WeakPtr<PasswordStoreBackend> PasswordStoreBuiltInBackend::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void PasswordStoreBuiltInBackend::AddSiteStats(const InteractionsStats& stats) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&LoginDatabaseAsyncHelper::AddSiteStats,
                                base::Unretained(helper_.get()), stats));
}

void PasswordStoreBuiltInBackend::RemoveSiteStats(const GURL& origin_domain) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&LoginDatabaseAsyncHelper::RemoveSiteStats,
                     base::Unretained(helper_.get()), origin_domain));
}

void PasswordStoreBuiltInBackend::GetSiteStats(
    const GURL& origin_domain,
    base::WeakPtr<PasswordStoreConsumer> consumer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  consumer->cancelable_task_tracker()->PostTaskAndReplyWithResult(
      background_task_runner_.get(), FROM_HERE,
      base::BindOnce(
          &LoginDatabaseAsyncHelper::GetSiteStats,
          base::Unretained(helper_.get()),  // Safe until `Shutdown()`.
          origin_domain),
      base::BindOnce(&PasswordStoreConsumer::OnGetSiteStatistics, consumer));
}

void PasswordStoreBuiltInBackend::RemoveStatisticsByOriginAndTime(
    const base::RepeatingCallback<bool(const GURL&)>& origin_filter,
    base::Time delete_begin,
    base::Time delete_end,
    base::OnceClosure completion) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(helper_);
  background_task_runner_->PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(&LoginDatabaseAsyncHelper::RemoveStatisticsByOriginAndTime,
                     base::Unretained(helper_.get()), origin_filter,
                     delete_begin, delete_end),
      std::move(completion));
}

void PasswordStoreBuiltInBackend::InjectAffiliationAndBrandingInformation(
    BackendLoginsOrErrorReply callback,
    base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
        result) {
  if (!affiliated_match_helper_ || !result || result->empty()) {
    std::move(callback).Run(std::move(result));
    return;
  }

  affiliated_match_helper_->InjectAffiliationAndBrandingInformation(
      std::move(*result), std::move(callback));
}

void PasswordStoreBuiltInBackend::OnInitComplete(
    base::OnceCallback<void(bool)> completion,
    bool result) {
  is_database_initialized_successfully_ = result;
  std::move(completion).Run(result);
}

void PasswordStoreBuiltInBackend::OnEncryptorReceived(
    RemoteChangesReceived remote_form_changes_received,
    base::RepeatingClosure sync_enabled_or_disabled_cb,
    base::OnceCallback<void(bool)> completion,
    scoped_refptr<os_crypt_async::Encryptor> encryptor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Piggyback on |remote_form_changes_received| to record password deletion
  // coming from sync.
  auto remote_form_changes_with_store_callback =
      base::BindRepeating(
          &MaybeRecordPasswordDeletionViaSync,
          base::BindRepeating(
              &PasswordStoreBuiltInBackend::WritePasswordRemovalReasonPrefs,
              weak_ptr_factory_.GetWeakPtr()))
          .Then(std::move(remote_form_changes_received));

  auto on_undecryptable_passwords_removed =
      base::BindPostTaskToCurrentDefault(base::BindRepeating(
          &PasswordStoreBuiltInBackend::
              SetClearingUndecryptablePasswordsIsEnabledPref,
          weak_ptr_factory_.GetWeakPtr()));

  background_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          &LoginDatabaseAsyncHelper::Initialize,
          base::Unretained(helper_.get()),  // Safe until `Shutdown()`.
          std::move(remote_form_changes_with_store_callback),
          std::move(sync_enabled_or_disabled_cb),
          std::move(on_undecryptable_passwords_removed), std::move(encryptor)),
      base::BindOnce(&PasswordStoreBuiltInBackend::OnInitComplete,
                     weak_ptr_factory_.GetWeakPtr(), std::move(completion)));
}

void PasswordStoreBuiltInBackend::
    SetClearingUndecryptablePasswordsIsEnabledPref(
        IsAccountStore is_account_store) {
  CHECK(pref_service_);
  pref_service_->SetBoolean(prefs::kClearingUndecryptablePasswords, true);
  if (base::FeatureList::IsEnabled(features::kClearUndecryptablePasswords)) {
    AddPasswordRemovalReason(
        pref_service_, is_account_store,
        metrics_util::PasswordManagerCredentialRemovalReason::
            kDeletingUndecryptablePasswords);
  }
}

void PasswordStoreBuiltInBackend::WritePasswordRemovalReasonPrefs(
    IsAccountStore is_account_store) {
  AddPasswordRemovalReason(
      pref_service_, password_manager::IsAccountStore(is_account_store),
      metrics_util::PasswordManagerCredentialRemovalReason::kSync);
}
}  // namespace password_manager
