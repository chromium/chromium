// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_store/login_database_async_helper.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/password_manager/core/browser/password_store/login_database.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/sync/password_proto_utils.h"
#include "components/password_manager/core/browser/sync/password_sync_bridge.h"
#include "components/sync/base/data_type.h"
#include "components/sync/model/client_tag_based_data_type_processor.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "sql/transaction.h"

namespace password_manager {

namespace {

// Aligns Desktop/iOS backend reads with Android's `DeserializeOpaqueLocalData`
// while keeping `LoginDatabase` agnostic of password sharing: even if a
// pre-existing SQLite row has `skip_zero_click = 0`, unnotified
// `kReceivedViaSharing` credentials must enforce `skip_zero_click = true` until
// `sharing_notification_displayed` is recorded.
void EnforceSkipZeroClickForUnnotifiedSharedCredentials(
    std::vector<StoredCredential>& credentials) {
  for (StoredCredential& cred : credentials) {
    cred.skip_zero_click = MergeLocalSkipZeroClick(cred, cred.skip_zero_click);
  }
}

}  // namespace

LoginDatabaseAsyncHelper::LoginDatabaseAsyncHelper(
    std::unique_ptr<LoginDatabase> login_db,
    scoped_refptr<base::SequencedTaskRunner> main_task_runner,
    syncer::WipeModelUponSyncDisabledBehavior
        wipe_model_upon_sync_disabled_behavior)
    : login_db_(std::move(login_db)),
      wipe_model_upon_sync_disabled_behavior_(
          wipe_model_upon_sync_disabled_behavior),
      main_task_runner_(std::move(main_task_runner)) {
  DETACH_FROM_SEQUENCE(sequence_checker_);
  DCHECK(login_db_);
  DCHECK(main_task_runner_);
  self_weak_ptr_ = weak_ptr_factory_.GetWeakPtr();
}

LoginDatabaseAsyncHelper::~LoginDatabaseAsyncHelper() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void LoginDatabaseAsyncHelper::CreateSyncBackend() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Sync bridge must be constructed immediately to accommodate
  // GetSyncControllerDelegate() call.
  password_sync_bridge_ = std::make_unique<PasswordSyncBridge>(
      std::make_unique<syncer::ClientTagBasedDataTypeProcessor>(
          syncer::PASSWORDS, base::DoNothing()),
      wipe_model_upon_sync_disabled_behavior_);
}

bool LoginDatabaseAsyncHelper::Initialize(
    base::RepeatingCallback<void(std::optional<PasswordStoreChangeList>, bool)>
        remote_form_changes_received,
    base::RepeatingClosure sync_enabled_or_disabled_cb,
    base::RepeatingCallback<void(password_manager::IsAccountStore)>
        on_undecryptable_passwords_removed,
    scoped_refptr<os_crypt_async::Encryptor> encryptor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  remote_forms_changes_received_callback_ =
      std::move(remote_form_changes_received);

  is_encryption_available_ = encryptor->IsEncryptionAvailable();

  bool success = true;
  if (!login_db_->Init(std::move(on_undecryptable_passwords_removed),
                       std::move(encryptor))) {
    login_db_.reset();
    // The initialization should be continued, because PasswordSyncBridge
    // has to be initialized even if database initialization failed.
    success = false;
    LOG(ERROR) << "Could not create/open login database.";
  }
  if (success) {
    // Delay the actual reporting by 30 seconds, to ensure it doesn't happen
    // during the "hot phase" of Chrome startup.
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&LoginDatabaseAsyncHelper::ReportMetrics,
                       weak_ptr_factory_.GetWeakPtr()),
        base::Seconds(30));
  }
  if (password_sync_bridge_) {
    password_sync_bridge_->Init(this, sync_enabled_or_disabled_cb);
  }

// On Windows encryption capability is expected to be available by default.
// On MacOS encrpytion is also expected to be available unless the user didn't
// unlock the Keychain.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  // Check that the backend works.
  if (success && !is_encryption_available_) {
    success = false;
    LOG(ERROR) << "Encryption is not available.";
  }
#endif

  return success;
}

base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
LoginDatabaseAsyncHelper::GetAllLogins() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<StoredCredential> credentials;

  if (!login_db_) {
    return base::unexpected(PasswordStoreBackendError(
        PasswordStoreBackendErrorType::kUncategorized));
  }
  FormRetrievalResult result = login_db_->GetAllLogins(&credentials);
  if (result != FormRetrievalResult::kSuccess &&
      result != FormRetrievalResult::kEncryptionServiceFailureWithPartialData) {
    return base::unexpected(PasswordStoreBackendError(
        PasswordStoreBackendErrorType::kUncategorized));
  }
  EnforceSkipZeroClickForUnnotifiedSharedCredentials(credentials);
  return credentials;
}

base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
LoginDatabaseAsyncHelper::GetAutofillableLogins() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<StoredCredential> results;
  if (!login_db_ || !login_db_->GetAutofillableLogins(&results)) {
    return base::unexpected(PasswordStoreBackendError(
        PasswordStoreBackendErrorType::kUncategorized));
  }
  EnforceSkipZeroClickForUnnotifiedSharedCredentials(results);
  return results;
}

base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
LoginDatabaseAsyncHelper::FillMatchingLogins(
    const std::vector<PasswordFormDigest>& forms,
    bool include_psl) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<StoredCredential> results;
  for (const auto& form : forms) {
    std::vector<StoredCredential> matched_credentials;
    if (!login_db_ ||
        !login_db_->GetLogins(form, include_psl, &matched_credentials)) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
      return base::unexpected(PasswordStoreBackendError(
          is_encryption_available_
              ? PasswordStoreBackendErrorType::kUncategorized
              : PasswordStoreBackendErrorType::kKeychainError));
#else
      return base::unexpected(PasswordStoreBackendError(
          PasswordStoreBackendErrorType::kUncategorized));
#endif
    }
    results.insert(results.end(),
                   std::make_move_iterator(matched_credentials.begin()),
                   std::make_move_iterator(matched_credentials.end()));
  }
  EnforceSkipZeroClickForUnnotifiedSharedCredentials(results);
  return results;
}

base::expected<std::optional<PasswordStoreChangeList>,
               PasswordStoreBackendError>
LoginDatabaseAsyncHelper::AddLogin(StoredCredential cred) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::unique_ptr<sql::Transaction> transaction = CreateTransaction();
  if (transaction) {
    std::ignore = transaction->Begin();
  }
  AddCredentialError error = AddCredentialError::kNone;
  PasswordStoreChangeList changes = AddLoginImpl(std::move(cred), &error);
  if (password_sync_bridge_ && !changes.empty()) {
    password_sync_bridge_->ActOnPasswordStoreChanges(FROM_HERE, changes);
  }
  // Sync metadata get updated in ActOnPasswordStoreChanges(). Therefore,
  // CommitTransaction() must be called after ActOnPasswordStoreChanges(),
  // because sync codebase needs to update metadata atomically together with
  // the login data.
  if (transaction) {
    std::ignore = transaction->Commit();
  }
  if (error != AddCredentialError::kNone) {
    return base::unexpected(PasswordStoreBackendError(
        PasswordStoreBackendErrorType::kUncategorized));
  }
  return changes;
}

base::expected<std::optional<PasswordStoreChangeList>,
               PasswordStoreBackendError>
LoginDatabaseAsyncHelper::UpdateLogin(const StoredCredential& cred) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::unique_ptr<sql::Transaction> transaction = CreateTransaction();
  if (transaction) {
    std::ignore = transaction->Begin();
  }
  UpdateCredentialError error = UpdateCredentialError::kNone;
  PasswordStoreChangeList changes = UpdateLoginImpl(cred, &error);
  if (password_sync_bridge_ && !changes.empty()) {
    password_sync_bridge_->ActOnPasswordStoreChanges(FROM_HERE, changes);
  }
  // Sync metadata get updated in ActOnPasswordStoreChanges(). Therefore,
  // CommitTransaction() must be called after ActOnPasswordStoreChanges(),
  // because sync codebase needs to update metadata atomically together with
  // the login data.
  if (transaction) {
    std::ignore = transaction->Commit();
  }
  if (error != UpdateCredentialError::kNone) {
    return base::unexpected(PasswordStoreBackendError(
        PasswordStoreBackendErrorType::kUncategorized));
  }
  return changes;
}

base::expected<std::optional<PasswordStoreChangeList>,
               PasswordStoreBackendError>
LoginDatabaseAsyncHelper::RemoveLogin(const base::Location& location,
                                      const StoredCredential& cred) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::unique_ptr<sql::Transaction> transaction = CreateTransaction();
  if (transaction) {
    std::ignore = transaction->Begin();
  }
  PasswordStoreChangeList changes;
  if (login_db_ && login_db_->RemoveLogin(cred, &changes)) {
    if (password_sync_bridge_ && !changes.empty()) {
      password_sync_bridge_->ActOnPasswordStoreChanges(location, changes);
    }
  }
  // Sync metadata get updated in ActOnPasswordStoreChanges(). Therefore,
  // CommitTransaction() must be called after ActOnPasswordStoreChanges(),
  // because sync codebase needs to update metadata atomically together with
  // the login data.
  if (transaction) {
    std::ignore = transaction->Commit();
  }
  return changes;
}

base::expected<std::optional<PasswordStoreChangeList>,
               PasswordStoreBackendError>
LoginDatabaseAsyncHelper::RemoveLoginsCreatedBetween(
    const base::Location& location,
    base::Time delete_begin,
    base::Time delete_end) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::unique_ptr<sql::Transaction> transaction = CreateTransaction();
  if (transaction) {
    std::ignore = transaction->Begin();
  }
  PasswordStoreChangeList changes;
  bool success = login_db_ && login_db_->RemoveLoginsCreatedBetween(
                                  delete_begin, delete_end, &changes);
  if (success && password_sync_bridge_ && !changes.empty()) {
    password_sync_bridge_->ActOnPasswordStoreChanges(location, changes);
  }
  // Sync metadata get updated in ActOnPasswordStoreChanges(). Therefore,
  // CommitTransaction() must be called after ActOnPasswordStoreChanges(),
  // because sync codebase needs to update metadata atomically together with
  // the login data.
  if (transaction) {
    std::ignore = transaction->Commit();
  }

  if (!success) {
    return base::unexpected(PasswordStoreBackendError(
        PasswordStoreBackendErrorType::kUncategorized));
  }
  return changes;
}

PasswordStoreChangeList LoginDatabaseAsyncHelper::DisableAutoSignInForOrigins(
    const base::RepeatingCallback<bool(const GURL&)>& origin_filter) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<StoredCredential> credentials;
  PasswordStoreChangeList changes;
  if (!login_db_ || !login_db_->GetAutoSignInLogins(&credentials)) {
    return changes;
  }

  std::set<GURL> origins_to_update;
  for (const auto& cred : credentials) {
    if (origin_filter.Run(cred.url)) {
      origins_to_update.insert(cred.url);
    }
  }

  std::set<GURL> origins_updated;
  for (const GURL& origin : origins_to_update) {
    if (login_db_->DisableAutoSignInForOrigin(origin)) {
      origins_updated.insert(origin);
    }
  }

  for (auto& cred : credentials) {
    if (origins_updated.count(cred.url)) {
      changes.emplace_back(PasswordStoreChange::UPDATE, std::move(cred),
                           /*password_changed=*/false);
    }
  }
  return changes;
}

// Synchronous implementation for manipulating with statistics.
void LoginDatabaseAsyncHelper::AddSiteStats(const InteractionsStats& stats) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (login_db_) {
    login_db_->stats_table().AddRow(stats);
  }
}

void LoginDatabaseAsyncHelper::RemoveSiteStats(const GURL& origin_domain) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (login_db_) {
    login_db_->stats_table().RemoveRow(origin_domain);
  }
}

std::vector<InteractionsStats> LoginDatabaseAsyncHelper::GetSiteStats(
    const GURL& origin_domain) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return login_db_ ? login_db_->stats_table().GetRows(origin_domain)
                   : std::vector<InteractionsStats>();
}

void LoginDatabaseAsyncHelper::RemoveStatisticsByOriginAndTime(
    const base::RepeatingCallback<bool(const GURL&)>& origin_filter,
    base::Time delete_begin,
    base::Time delete_end) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (login_db_) {
    login_db_->stats_table().RemoveStatsByOriginAndTime(
        origin_filter, delete_begin, delete_end);
  }
}

base::WeakPtr<syncer::DataTypeControllerDelegate>
LoginDatabaseAsyncHelper::GetSyncControllerDelegate() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(password_sync_bridge_);
  return password_sync_bridge_->change_processor()->GetControllerDelegate();
}

base::WeakPtr<LoginDatabaseAsyncHelper> LoginDatabaseAsyncHelper::GetWeakPtr() {
  return self_weak_ptr_;
}

PasswordStoreChangeList LoginDatabaseAsyncHelper::AddCredentialSync(
    const sync_pb::PasswordSpecificsData& password,
    AddCredentialError* error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return AddLoginImpl(StoredCredentialFromSpecifics(password), error);
}

PasswordStoreChangeList LoginDatabaseAsyncHelper::UpdateCredentialSync(
    const sync_pb::PasswordSpecificsData& password,
    UpdateCredentialError* error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  StoredCredential cred = StoredCredentialFromSpecifics(password);
  if (login_db_) {
    if (std::optional<bool> local_skip_zero_click =
            login_db_->GetSkipZeroClick(cred)) {
      cred.skip_zero_click =
          MergeLocalSkipZeroClick(cred, *local_skip_zero_click);
    }
  }
  return UpdateLoginImpl(cred, error);
}

void LoginDatabaseAsyncHelper::NotifyCredentialsChanged(
    const PasswordStoreChangeList& changes) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!remote_forms_changes_received_callback_) {
    return;
  }
  main_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(remote_forms_changes_received_callback_,
                                changes, IsAccountStore()));
}

std::unique_ptr<sql::Transaction>
LoginDatabaseAsyncHelper::CreateTransaction() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (login_db_) {
    return login_db_->CreateTransaction();
  }
  return nullptr;
}

FormRetrievalResult LoginDatabaseAsyncHelper::ReadAllCredentials(
    PrimaryKeyToPasswordSpecificsDataMap* key_to_specifics_map) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!login_db_) {
    return FormRetrievalResult::kDbError;
  }
  std::vector<StoredCredential> credentials;
  FormRetrievalResult result = login_db_->GetAllLogins(&credentials);
  for (const auto& cred : credentials) {
    CHECK(cred.primary_key.has_value());
    key_to_specifics_map->emplace(
        cred.primary_key->value(),
        std::make_unique<sync_pb::PasswordSpecificsData>(
            SpecificsDataFromStoredCredential(cred,
                                              /*base_password_data=*/{})));
  }

  return result;
}

PasswordStoreChangeList
LoginDatabaseAsyncHelper::RemoveCredentialByPrimaryKeySync(
    FormPrimaryKey primary_key) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PasswordStoreChangeList changes;
  if (login_db_ && login_db_->RemoveLoginByPrimaryKey(primary_key, &changes)) {
    return changes;
  }
  return PasswordStoreChangeList();
}

PasswordStoreSync::MetadataStore* LoginDatabaseAsyncHelper::GetMetadataStore() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return login_db_ ? &login_db_->password_sync_metadata_store() : nullptr;
}

bool LoginDatabaseAsyncHelper::IsAccountStore() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return login_db_ && login_db_->is_account_store();
}

bool LoginDatabaseAsyncHelper::DeleteAndRecreateDatabaseFile() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return login_db_ && login_db_->DeleteAndRecreateDatabaseFile();
}

DatabaseCleanupResult
LoginDatabaseAsyncHelper::DeleteUndecryptableCredentials() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!login_db_) {
    return DatabaseCleanupResult::kDatabaseUnavailable;
  }
  return login_db_->DeleteUndecryptableLogins();
}

std::optional<bool> LoginDatabaseAsyncHelper::WereUndecryptableLoginsDeleted()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!login_db_) {
    return false;
  }
  return login_db_->were_undecryptable_logins_deleted();
}

void LoginDatabaseAsyncHelper::ClearWereUndecryptableLoginsDeleted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!login_db_) {
    return;
  }
  login_db_->clear_were_undecryptable_logins_deleted();
}

PasswordStoreChangeList LoginDatabaseAsyncHelper::AddLoginImpl(
    StoredCredential cred,
    AddCredentialError* error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!login_db_) {
    if (error) {
      *error = AddCredentialError::kDbNotAvailable;
    }
    return PasswordStoreChangeList();
  }
  // Keep `LoginDatabase` agnostic of password sharing (matching
  // `UpdateCredentialSync` and Android's `DeserializeOpaqueLocalData`) while
  // ensuring local writes cannot persist `skip_zero_click = false` before the
  // shared-password notification has been displayed.
  cred.skip_zero_click = MergeLocalSkipZeroClick(cred, cred.skip_zero_click);
  return login_db_->AddLogin(std::move(cred), error);
}

PasswordStoreChangeList LoginDatabaseAsyncHelper::UpdateLoginImpl(
    const StoredCredential& cred,
    UpdateCredentialError* error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!login_db_) {
    if (error) {
      *error = UpdateCredentialError::kDbNotAvailable;
    }
    return PasswordStoreChangeList();
  }
  // Prevent callers from clearing `skip_zero_click` in storage while a shared
  // credential's attribution notification has not yet been displayed
  // (`UpdateCredentialSync` merges the stored local value before delegating
  // here, so notified credentials still preserve their local `skip_zero_click`
  // state).
  const bool merged_skip_zero_click =
      MergeLocalSkipZeroClick(cred, cred.skip_zero_click);
  if (merged_skip_zero_click != cred.skip_zero_click) {
    StoredCredential updated_cred = CloneStoredCredential(cred);
    updated_cred.skip_zero_click = merged_skip_zero_click;
    return login_db_->UpdateLogin(updated_cred, error);
  }
  return login_db_->UpdateLogin(cred, error);
}

// Reports password store metrics that aren't reported by the
// StoreMetricsReporter. Namely, metrics related to inaccessible passwords,
// and bubble statistics.
void LoginDatabaseAsyncHelper::ReportMetrics() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!login_db_) {
    return;
  }
  login_db_->ReportMetrics();
}

}  // namespace password_manager
