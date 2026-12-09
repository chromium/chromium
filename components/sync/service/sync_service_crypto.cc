// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync/service/sync_service_crypto.h"

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/to_string.h"
#include "base/task/sequenced_task_runner.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/sync/base/custom_passphrase_bootstrap_token.h"
#include "components/sync/base/passphrase_enums.h"
#include "components/sync/engine/required_passphrase_verifier.h"
#include "components/sync/engine/sync_string_conversions.h"
#include "components/sync/protocol/nigori_specifics.pb.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"

namespace syncer {

namespace {

// A SyncEncryptionHandler::Observer implementation that simply posts all calls
// to another task runner.
class SyncEncryptionObserverProxy : public SyncEncryptionHandler::Observer {
 public:
  SyncEncryptionObserverProxy(
      base::WeakPtr<SyncEncryptionHandler::Observer> observer,
      scoped_refptr<base::SequencedTaskRunner> task_runner)
      : observer_(observer), task_runner_(std::move(task_runner)) {}

  void OnPassphraseRequired(
      std::unique_ptr<RequiredPassphraseVerifier> verifier) override {
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&SyncEncryptionHandler::Observer::OnPassphraseRequired,
                       observer_, std::move(verifier)));
  }

  void OnPassphraseAccepted(
      const CustomPassphraseBootstrapToken& bootstrap_token) override {
    // `base::BindOnce` stores `bootstrap_token` by value, which invokes its
    // copy constructor. The token's underlying protobuf message performs a deep
    // copy of all internal heap-allocated string/bytes fields, ensuring
    // thread-safe cross-thread posting.
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&SyncEncryptionHandler::Observer::OnPassphraseAccepted,
                       observer_, bootstrap_token));
  }

  void OnTrustedVaultKeyRequired() override {
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(
            &SyncEncryptionHandler::Observer::OnTrustedVaultKeyRequired,
            observer_));
  }

  void OnTrustedVaultKeyAccepted() override {
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(
            &SyncEncryptionHandler::Observer::OnTrustedVaultKeyAccepted,
            observer_));
  }

  void OnKeystoreKeysRequired() override {
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&SyncEncryptionHandler::Observer::OnKeystoreKeysRequired,
                       observer_));
  }

  void OnKeystoreKeysAccepted() override {
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&SyncEncryptionHandler::Observer::OnKeystoreKeysAccepted,
                       observer_));
  }

  void OnEncryptedTypesChanged(DataTypeSet encrypted_types,
                               bool encrypt_everything) override {
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(
            &SyncEncryptionHandler::Observer::OnEncryptedTypesChanged,
            observer_, encrypted_types, encrypt_everything));
  }

  void OnCryptographerStateChanged(Cryptographer* cryptographer,
                                   bool has_pending_keys) override {
    // A null cryptographer is passed to avoid usage from another sequence.
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(
            &SyncEncryptionHandler::Observer::OnCryptographerStateChanged,
            observer_, /*cryptographer=*/nullptr, has_pending_keys));
  }

  void OnPassphraseTypeChanged(PassphraseType type,
                               base::Time passphrase_time) override {
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(
            &SyncEncryptionHandler::Observer::OnPassphraseTypeChanged,
            observer_, type, passphrase_time));
  }

 private:
  base::WeakPtr<SyncEncryptionHandler::Observer> observer_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
};

}  // namespace

SyncServiceCrypto::State::State() = default;

SyncServiceCrypto::State::~State() = default;

SyncServiceCrypto::SyncServiceCrypto(
    Delegate* delegate,
    trusted_vault::TrustedVaultClient* trusted_vault_client)
    : delegate_(delegate), trusted_vault_client_(trusted_vault_client) {
  DCHECK(delegate_);
  DCHECK(trusted_vault_client_);

  trusted_vault_client_->AddObserver(this);
}

SyncServiceCrypto::~SyncServiceCrypto() = default;

void SyncServiceCrypto::SetEncryptor(
    scoped_refptr<os_crypt_async::Encryptor> encryptor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  encryptor_ = std::move(encryptor);
  CHECK(encryptor_);
}

const scoped_refptr<os_crypt_async::Encryptor>&
SyncServiceCrypto::GetEncryptor() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return encryptor_;
}

void SyncServiceCrypto::Reset() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::unique_ptr<CanEnrollCallbackList> can_enroll_callbacks =
      std::move(state_.ongoing_can_enroll_callbacks);
  std::unique_ptr<EnrollCallbackList> enroll_callbacks =
      std::move(state_.ongoing_enroll_callbacks);
  weak_factory_.InvalidateWeakPtrs();
  state_ = State();

  if (can_enroll_callbacks) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &CanEnrollCallbackList::Notify<SyncTrustedVaultCanEnrollOutcome>,
            std::move(can_enroll_callbacks),
            SyncTrustedVaultCanEnrollOutcome::kSyncReset));
  }
  if (enroll_callbacks) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &EnrollCallbackList::Notify<SyncTrustedVaultEnrollOutcome>,
            std::move(enroll_callbacks),
            SyncTrustedVaultEnrollOutcome::kSyncReset));
  }
}

void SyncServiceCrypto::StopObservingTrustedVaultClient() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  trusted_vault_client_->RemoveObserver(this);
}

base::Time SyncServiceCrypto::GetExplicitPassphraseTime() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return state_.cached_explicit_passphrase_time;
}

bool SyncServiceCrypto::IsPassphraseRequired() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  switch (state_.required_user_action) {
    case RequiredUserAction::kUnknownDuringInitialization:
    case RequiredUserAction::kNone:
    case RequiredUserAction::kFetchingTrustedVaultKeys:
    case RequiredUserAction::kTrustedVaultKeyRequired:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
    case RequiredUserAction::kKeystoreKeysRequired:
      return false;
    case RequiredUserAction::kPassphraseRequired:
      return true;
  }

  NOTREACHED();
}

bool SyncServiceCrypto::IsTrustedVaultKeyRequired() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return state_.required_user_action ==
             RequiredUserAction::kTrustedVaultKeyRequired ||
         state_.required_user_action ==
             RequiredUserAction::kTrustedVaultKeyRequiredButFetching;
}

bool SyncServiceCrypto::IsKeystoreKeyRequired() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return state_.required_user_action ==
         RequiredUserAction::kKeystoreKeysRequired;
}

bool SyncServiceCrypto::IsTrustedVaultRecoverabilityDegraded() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return state_.required_user_action ==
         RequiredUserAction::kTrustedVaultRecoverabilityDegraded;
}

bool SyncServiceCrypto::IsEncryptEverythingEnabled() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(state_.engine);
  return state_.encrypt_everything;
}

void SyncServiceCrypto::IsTrustedVaultEnrollmentPossible(
    CanEnrollCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(state_.engine);

  if (!RequiredUserActionAllowsTrustedVaultEnrollment(
          state_.required_user_action)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            SyncTrustedVaultCanEnrollOutcome::kCryptoUserActionRequired));
    return;
  }

  if (state_.ongoing_can_enroll_callbacks) {
    // `trusted_vault_client_->CanEnroll()` was already invoked by an earlier
    // request.
    state_.ongoing_can_enroll_callbacks->AddUnsafe(std::move(callback));
    return;
  }
  state_.ongoing_can_enroll_callbacks =
      std::make_unique<CanEnrollCallbackList>();
  state_.ongoing_can_enroll_callbacks->AddUnsafe(std::move(callback));
  trusted_vault_client_->CanEnroll(
      state_.account_info,
      base::BindOnce(&SyncServiceCrypto::OnCanEnrollCompleted,
                     weak_factory_.GetWeakPtr()));
}

void SyncServiceCrypto::EnrollInTrustedVault(EnrollCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(state_.engine);

  if (!RequiredUserActionAllowsTrustedVaultEnrollment(
          state_.required_user_action)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            SyncTrustedVaultEnrollOutcome::kCryptoUserActionRequired));
    return;
  }

  if (state_.ongoing_enroll_callbacks) {
    // `trusted_vault_client_->Enroll()` was already invoked by an earlier
    // request.
    state_.ongoing_enroll_callbacks->AddUnsafe(std::move(callback));
    return;
  }
  state_.ongoing_enroll_callbacks = std::make_unique<EnrollCallbackList>();
  state_.ongoing_enroll_callbacks->AddUnsafe(std::move(callback));
  // Half-enrolled accounts (where the security domain is already enrolled, but
  // Nigori is still on keystore passphrase) are not handled here; `Enroll()`
  // will fail and callers must fall back to the web enrollment flow.
  trusted_vault_client_->Enroll(
      state_.account_info,
      base::BindOnce(&SyncServiceCrypto::OnTrustedVaultClientEnrolled,
                     weak_factory_.GetWeakPtr()));
}

void SyncServiceCrypto::SetEncryptionPassphrase(const std::string& passphrase) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // This should only be called when the engine has been initialized.
  DCHECK(state_.engine);
  // We should never be called with an empty passphrase.
  DCHECK(!passphrase.empty());

  switch (state_.required_user_action) {
    case RequiredUserAction::kUnknownDuringInitialization:
    case RequiredUserAction::kNone:
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
      break;
    case RequiredUserAction::kPassphraseRequired:
    case RequiredUserAction::kFetchingTrustedVaultKeys:
    case RequiredUserAction::kTrustedVaultKeyRequired:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
    case RequiredUserAction::kKeystoreKeysRequired:
      // Cryptographer has pending keys.
      // TODO(crbug.com/40904402): This still fails at a low crash rate (1-5
      // crashes per milestone): http://shortn/_07INk7Gzht
      NOTREACHED()
          << "Can not set explicit passphrase when decryption is needed.";
  }

  DVLOG(1) << "Setting explicit passphrase for encryption.";

  // SetEncryptionPassphrase() should never be called if we are currently
  // encrypted with an explicit passphrase.
  DCHECK(!IsExplicitPassphrase(
      GetPassphraseType().value_or(PassphraseType::kKeystorePassphrase)));

  state_.engine->SetEncryptionPassphrase(passphrase);
}

bool SyncServiceCrypto::SetDecryptionPassphrase(const std::string& passphrase) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // This should only be called when the engine has been initialized.
  DCHECK(state_.engine);
  // We should never be called with an empty passphrase.
  DCHECK(!passphrase.empty());

  if (!state_.required_passphrase_verifier ||
      !state_.required_passphrase_verifier->IsValidDecryptionPassphrase(
          passphrase)) {
    return false;
  }

  state_.engine->SetDecryptionPassphrase(passphrase);
  ResolvePendingKeysRequiredState();
  return true;
}

bool SyncServiceCrypto::IsTrustedVaultKeyRequiredStateKnown() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (state_.required_user_action) {
    case RequiredUserAction::kUnknownDuringInitialization:
    case RequiredUserAction::kFetchingTrustedVaultKeys:
      return false;
    case RequiredUserAction::kNone:
    case RequiredUserAction::kPassphraseRequired:
    case RequiredUserAction::kTrustedVaultKeyRequired:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
    case RequiredUserAction::kKeystoreKeysRequired:
      return true;
  }
  NOTREACHED();
}

std::optional<PassphraseType> SyncServiceCrypto::GetPassphraseType() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return delegate_->GetPassphraseType();
}

void SyncServiceCrypto::SetSyncEngine(const CoreAccountInfo& account_info,
                                      SyncEngine* engine) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(engine);
  CHECK(!state_.engine);
  state_.account_info = account_info;
  state_.engine = engine;

  switch (state_.required_user_action) {
    case RequiredUserAction::kNone:
      // It was already established during initialization that there's nothing
      // to do, which is possible for some passphrase types, but not others
      // (including `kTrustedVaultPassphrase`.
      DCHECK(GetPassphraseType() != PassphraseType::kTrustedVaultPassphrase);
      break;
    case RequiredUserAction::kUnknownDuringInitialization:
      // Since there was no state changes during engine initialization, now the
      // state is known and no user action required.
      UpdateRequiredUserActionAndNotify(RequiredUserAction::kNone);
      RefreshIsRecoverabilityDegraded();
      break;
    case RequiredUserAction::kFetchingTrustedVaultKeys:
      // This indicates OnTrustedVaultKeyRequired() was called as part of the
      // engine's initialization.
      FetchTrustedVaultKeys(
          /*is_second_fetch_attempt=*/false, std::nullopt);
      break;
    case RequiredUserAction::kPassphraseRequired:
      // Attempt decryption with bootstrap token if necessary.
      MaybeSetDecryptionKeyFromBootstrapToken();
      break;
    case RequiredUserAction::kKeystoreKeysRequired:
      break;
    case RequiredUserAction::kTrustedVaultKeyRequired:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
      // Neither keys nor the recoverability state are fetched during engine
      // initialization.
      NOTREACHED();
  }
}

std::unique_ptr<SyncEncryptionHandler::Observer>
SyncServiceCrypto::GetEncryptionObserverProxy() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::make_unique<SyncEncryptionObserverProxy>(
      weak_factory_.GetWeakPtr(),
      base::SequencedTaskRunner::GetCurrentDefault());
}

DataTypeSet SyncServiceCrypto::GetAllEncryptedDataTypes() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(state_.encrypted_types.HasAll(AlwaysEncryptedUserTypes()));
  // We may be called during the setup process before we're
  // initialized. In this case, we default to the sensitive types.
  return state_.encrypted_types;
}

bool SyncServiceCrypto::HasCryptoError() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // This determines whether DataTypeManager should issue crypto errors for
  // encrypted datatypes. This may differ from whether the UI represents the
  // error state or not.

  switch (state_.required_user_action) {
    case RequiredUserAction::kUnknownDuringInitialization:
    case RequiredUserAction::kNone:
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
      return false;
    case RequiredUserAction::kFetchingTrustedVaultKeys:
    case RequiredUserAction::kTrustedVaultKeyRequired:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
    case RequiredUserAction::kPassphraseRequired:
    case RequiredUserAction::kKeystoreKeysRequired:
      return true;
  }

  NOTREACHED();
}

void SyncServiceCrypto::OnPassphraseRequired(
    std::unique_ptr<RequiredPassphraseVerifier> verifier) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  state_.required_passphrase_verifier = std::move(verifier);

  DVLOG(1) << "Passphrase required.";

  UpdateRequiredUserActionAndNotify(RequiredUserAction::kPassphraseRequired);

  // Reconfigure without the encrypted types (excluded implicitly via the
  // failed datatypes handler).
  delegate_->ReconfigureDataTypesDueToCrypto();

  // Attempt decryption with bootstrap token, so the user doesn't need to enter
  // the passphrase if successful.
  MaybeSetDecryptionKeyFromBootstrapToken();
}

void SyncServiceCrypto::OnPassphraseAccepted(
    const CustomPassphraseBootstrapToken& bootstrap_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!bootstrap_token.IsEmpty()) {
    CHECK(encryptor_);
    delegate_->SetEncryptionBootstrapToken(bootstrap_token, *encryptor_);
  }
  ResolvePendingKeysRequiredState();
}

void SyncServiceCrypto::ResolvePendingKeysRequiredState() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Clear our cached passphrase verifier.
  state_.required_passphrase_verifier.reset();

  // Reset `required_user_action` since we know we no longer require the
  // passphrase.
  UpdateRequiredUserActionAndNotify(RequiredUserAction::kNone);

  // Make sure the data types that depend on the passphrase are started at
  // this time.
  delegate_->ReconfigureDataTypesDueToCrypto();
}

void SyncServiceCrypto::OnTrustedVaultKeyRequired() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // To be on the safe since, if a passphrase is required, we avoid overriding
  // `state_.required_user_action`.
  if (state_.required_user_action != RequiredUserAction::kNone &&
      state_.required_user_action !=
          RequiredUserAction::kUnknownDuringInitialization) {
    return;
  }

  UpdateRequiredUserActionAndNotify(
      RequiredUserAction::kFetchingTrustedVaultKeys);

  if (!state_.engine) {
    // If SetSyncEngine() hasn't been called yet, it means
    // OnTrustedVaultKeyRequired() was called as part of the engine's
    // initialization. Fetching the keys is not useful right now because there
    // is no engine to feed the keys to, so let's defer fetching until
    // SetSyncEngine() is called.
    return;
  }

  FetchTrustedVaultKeys(
      /*is_second_fetch_attempt=*/false, std::nullopt);
}

void SyncServiceCrypto::OnTrustedVaultKeyAccepted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  switch (state_.required_user_action) {
    case RequiredUserAction::kUnknownDuringInitialization:
    case RequiredUserAction::kNone:
    case RequiredUserAction::kPassphraseRequired:
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
    case RequiredUserAction::kKeystoreKeysRequired:
      return;
    case RequiredUserAction::kFetchingTrustedVaultKeys:
    case RequiredUserAction::kTrustedVaultKeyRequired:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
      break;
  }

  CHECK(state_.engine);
  UpdateRequiredUserActionAndNotify(RequiredUserAction::kNone);
  RefreshIsRecoverabilityDegraded();

  // Make sure the data types that depend on the decryption key are started at
  // this time.
  delegate_->ReconfigureDataTypesDueToCrypto();
}

void SyncServiceCrypto::OnKeystoreKeysRequired() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  UpdateRequiredUserActionAndNotify(RequiredUserAction::kKeystoreKeysRequired);
  delegate_->ReconfigureDataTypesDueToCrypto();
}

void SyncServiceCrypto::OnKeystoreKeysAccepted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  switch (state_.required_user_action) {
    case RequiredUserAction::kUnknownDuringInitialization:
    case RequiredUserAction::kNone:
      break;
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
    case RequiredUserAction::kFetchingTrustedVaultKeys:
    case RequiredUserAction::kTrustedVaultKeyRequired:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
    case RequiredUserAction::kKeystoreKeysRequired:
      // A remote transition to KEYSTORE_PASSPHRASE may race with
      // AddTrustedVaultDecryptionKeys(), leaving a stale state.
      ResolvePendingKeysRequiredState();
      break;
    case RequiredUserAction::kPassphraseRequired:
      // Half-migrated keystore state resolved by keystore keys.
      ResolvePendingKeysRequiredState();
      break;
  }
}

void SyncServiceCrypto::OnEncryptedTypesChanged(DataTypeSet encrypted_types,
                                                bool encrypt_everything) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  state_.encrypted_types = encrypted_types;
  state_.encrypt_everything = encrypt_everything;
  DVLOG(1) << "Encrypted types changed to "
           << DataTypeSetToDebugString(state_.encrypted_types)
           << " (encrypt everything is set to "
           << base::ToString(state_.encrypt_everything) << ")";
  DCHECK(state_.encrypted_types.HasAll(AlwaysEncryptedUserTypes()));

  delegate_->CryptoStateChanged();
}

void SyncServiceCrypto::OnCryptographerStateChanged(
    Cryptographer* cryptographer,
    bool has_pending_keys) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Do nothing.
}

void SyncServiceCrypto::OnPassphraseTypeChanged(PassphraseType type,
                                                base::Time passphrase_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  DVLOG(1) << "Passphrase type changed to " << PassphraseTypeToString(type);

  state_.cached_explicit_passphrase_time = passphrase_time;

  // TODO(crbug.com/40923935): Also pass along the passphrase time?
  delegate_->PassphraseTypeChanged(type);

  // Clear recoverability degraded state in case a custom passphrase was set.
  // Note that the opposite transition (into degraded recoverability) isn't
  // handled here, i.e. `RefreshIsRecoverabilityDegraded()` isn't invoked, as
  // remote transitions invoke either `OnTrustedVaultKeyRequired()` or
  // `OnTrustedVaultKeyAccepted()`, and local enrollment invokes
  // `RefreshIsRecoverabilityDegraded()` upon transition completion.
  if (type != PassphraseType::kTrustedVaultPassphrase &&
      state_.required_user_action ==
          RequiredUserAction::kTrustedVaultRecoverabilityDegraded) {
    UpdateRequiredUserActionAndNotify(RequiredUserAction::kNone);
  }

  delegate_->CryptoStateChanged();
}

void SyncServiceCrypto::OnTrustedVaultKeysChanged(
    std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (state_.required_user_action) {
    case RequiredUserAction::kUnknownDuringInitialization:
    case RequiredUserAction::kNone:
    case RequiredUserAction::kPassphraseRequired:
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
    case RequiredUserAction::kKeystoreKeysRequired:
      // If no trusted vault keys are required, there's nothing to do. If they
      // later are required, a fetch will be triggered in
      // OnTrustedVaultKeyRequired().
      return;
    case RequiredUserAction::kFetchingTrustedVaultKeys:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
      // If there's an ongoing fetch, FetchKeys() cannot be issued immediately
      // since that violates the function precondition. However, the in-flight
      // FetchKeys() may end up returning stale keys, so let's make sure
      // FetchKeys() is invoked again once it becomes possible.
      state_.deferred_trusted_vault_fetch_keys_pending = true;
      return;
    case RequiredUserAction::kTrustedVaultKeyRequired:
      UpdateRequiredUserActionAndNotify(
          RequiredUserAction::kTrustedVaultKeyRequiredButFetching);
      break;
  }

  FetchTrustedVaultKeys(/*is_second_fetch_attempt=*/false, trigger);
}

void SyncServiceCrypto::OnTrustedVaultRecoverabilityChanged() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Ignore calls during engine initialization, as decoverability will be
  // refreshed in SetSyncEngine().
  if (!state_.engine) {
    return;
  }
  RefreshIsRecoverabilityDegraded();
}

// static
bool SyncServiceCrypto::RequiredUserActionAllowsTrustedVaultEnrollment(
    RequiredUserAction required_user_action) {
  switch (required_user_action) {
    case RequiredUserAction::kNone:
      return true;
    case RequiredUserAction::kUnknownDuringInitialization:
    case RequiredUserAction::kPassphraseRequired:
    case RequiredUserAction::kFetchingTrustedVaultKeys:
    case RequiredUserAction::kTrustedVaultKeyRequired:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
    case RequiredUserAction::kKeystoreKeysRequired:
      return false;
  }
  NOTREACHED();
}

void SyncServiceCrypto::FetchTrustedVaultKeys(
    bool is_second_fetch_attempt,
    std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger) {
  CHECK(state_.engine);
  CHECK(state_.required_user_action ==
            RequiredUserAction::kFetchingTrustedVaultKeys ||
        state_.required_user_action ==
            RequiredUserAction::kTrustedVaultKeyRequiredButFetching);

  if (!is_second_fetch_attempt) {
    state_.deferred_trusted_vault_fetch_keys_pending = false;
  }

  trusted_vault_client_->FetchKeys(
      state_.account_info,
      base::BindOnce(&SyncServiceCrypto::TrustedVaultKeysFetchedFromClient,
                     weak_factory_.GetWeakPtr(), is_second_fetch_attempt,
                     trigger));
}

void SyncServiceCrypto::TrustedVaultKeysFetchedFromClient(
    bool is_second_fetch_attempt,
    std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger,
    const std::vector<trusted_vault::TrustedVaultKeyAndVersion>& keys) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(state_.engine);

  if (state_.required_user_action !=
          RequiredUserAction::kFetchingTrustedVaultKeys &&
      state_.required_user_action !=
          RequiredUserAction::kTrustedVaultKeyRequiredButFetching) {
    return;
  }

  base::UmaHistogramCounts100("Sync.TrustedVaultFetchedKeysCount", keys.size());

  if (keys.empty()) {
    // Nothing to do if no keys have been fetched from the client (e.g. user
    // action is required for fetching additional keys). Let's avoid unnecessary
    // steps like marking keys as stale.
    FetchTrustedVaultKeysCompletedButInsufficient(trigger);
    return;
  }

  state_.engine->AddTrustedVaultDecryptionKeys(
      base::ToVector(keys, &trusted_vault::TrustedVaultKeyAndVersion::key),
      base::BindOnce(&SyncServiceCrypto::TrustedVaultKeysAdded,
                     weak_factory_.GetWeakPtr(), is_second_fetch_attempt,
                     trigger));
}

void SyncServiceCrypto::TrustedVaultKeysAdded(
    bool is_second_fetch_attempt,
    std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(state_.engine);

  // Having kFetchingTrustedVaultKeys or kTrustedVaultKeyRequiredButFetching
  // indicates OnTrustedVaultKeyAccepted() was not triggered, so the fetched
  // trusted vault keys were insufficient.
  bool success = state_.required_user_action !=
                     RequiredUserAction::kFetchingTrustedVaultKeys &&
                 state_.required_user_action !=
                     RequiredUserAction::kTrustedVaultKeyRequiredButFetching;

  base::UmaHistogramBoolean("Sync.TrustedVaultAddKeysAttemptIsSuccessful",
                            success);

  if (success) {
    if (trigger.has_value()) {
      base::UmaHistogramEnumeration("Sync.TrustedVaultAddKeysSuccessfully",
                                    trigger.value());
    }
    return;
  }

  // Let trusted vault client know, that fetched keys were insufficient.
  trusted_vault_client_->MarkLocalKeysAsStale(
      state_.account_info,
      base::BindOnce(&SyncServiceCrypto::TrustedVaultKeysMarkedAsStale,
                     weak_factory_.GetWeakPtr(), is_second_fetch_attempt,
                     trigger));
}

void SyncServiceCrypto::TrustedVaultKeysMarkedAsStale(
    bool is_second_fetch_attempt,
    std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger,
    bool result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(state_.engine);

  if (state_.required_user_action !=
          RequiredUserAction::kFetchingTrustedVaultKeys &&
      state_.required_user_action !=
          RequiredUserAction::kTrustedVaultKeyRequiredButFetching) {
    return;
  }

  // If nothing has changed (determined by `!result` since false negatives are
  // disallowed by the API) or this is already a second attempt, the fetching
  // procedure can be considered completed.
  if (!result || is_second_fetch_attempt) {
    FetchTrustedVaultKeysCompletedButInsufficient(trigger);
    return;
  }

  FetchTrustedVaultKeys(/*is_second_fetch_attempt=*/true, trigger);
}

void SyncServiceCrypto::FetchTrustedVaultKeysCompletedButInsufficient(
    std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger) {
  CHECK(state_.engine);
  CHECK(state_.required_user_action ==
            RequiredUserAction::kFetchingTrustedVaultKeys ||
        state_.required_user_action ==
            RequiredUserAction::kTrustedVaultKeyRequiredButFetching);

  // If FetchKeys() was intended to be called during an already existing ongoing
  // FetchKeys(), it needs to be invoked now that it's possible.
  if (state_.deferred_trusted_vault_fetch_keys_pending) {
    FetchTrustedVaultKeys(/*is_second_fetch_attempt=*/false, trigger);
    return;
  }

  // Reaching this codepath indicates OnTrustedVaultKeyAccepted() was not
  // triggered, so the fetched trusted vault keys were insufficient.
  UpdateRequiredUserActionAndNotify(
      RequiredUserAction::kTrustedVaultKeyRequired);

  // Reconfigure without the encrypted types (excluded implicitly via the failed
  // datatypes handler).
  delegate_->ReconfigureDataTypesDueToCrypto();
}

void SyncServiceCrypto::UpdateRequiredUserActionAndNotify(
    RequiredUserAction new_required_user_action) {
  DCHECK_NE(new_required_user_action,
            RequiredUserAction::kUnknownDuringInitialization);

  if (state_.required_user_action == new_required_user_action) {
    return;
  }

  state_.required_user_action = new_required_user_action;
  delegate_->CryptoRequiredUserActionChanged();
}

void SyncServiceCrypto::RefreshIsRecoverabilityDegraded() {
  CHECK(state_.engine);

  if (GetPassphraseType() != PassphraseType::kTrustedVaultPassphrase) {
    return;
  }

  switch (state_.required_user_action) {
    case RequiredUserAction::kUnknownDuringInitialization:
    case RequiredUserAction::kFetchingTrustedVaultKeys:
    case RequiredUserAction::kTrustedVaultKeyRequired:
    case RequiredUserAction::kTrustedVaultKeyRequiredButFetching:
    case RequiredUserAction::kPassphraseRequired:
    case RequiredUserAction::kKeystoreKeysRequired:
      return;
    case RequiredUserAction::kNone:
    case RequiredUserAction::kTrustedVaultRecoverabilityDegraded:
      break;
  }

  trusted_vault_client_->GetIsRecoverabilityDegraded(
      state_.account_info,
      base::BindOnce(&SyncServiceCrypto::GetIsRecoverabilityDegradedCompleted,
                     weak_factory_.GetWeakPtr()));
}

void SyncServiceCrypto::GetIsRecoverabilityDegradedCompleted(
    bool is_recoverability_degraded) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(state_.engine);

  // The passphrase type could have changed.
  if (GetPassphraseType() != PassphraseType::kTrustedVaultPassphrase) {
    DCHECK_NE(state_.required_user_action,
              RequiredUserAction::kTrustedVaultRecoverabilityDegraded);
    return;
  }

  if (!initial_trusted_vault_recoverability_logged_to_uma_) {
    initial_trusted_vault_recoverability_logged_to_uma_ = true;
    RecordTrustedVaultHistogramBooleanWithMigrationSuffix(
        "Sync.TrustedVaultRecoverabilityDegradedOnStartup",
        is_recoverability_degraded, state_.engine->GetDetailedStatus());
  }

  // Transition from non-degraded to degraded recoverability.
  if (is_recoverability_degraded &&
      state_.required_user_action == RequiredUserAction::kNone) {
    UpdateRequiredUserActionAndNotify(
        RequiredUserAction::kTrustedVaultRecoverabilityDegraded);
    delegate_->CryptoStateChanged();
  }

  // Transition from degraded to non-degraded recoverability.
  if (!is_recoverability_degraded &&
      state_.required_user_action ==
          RequiredUserAction::kTrustedVaultRecoverabilityDegraded) {
    UpdateRequiredUserActionAndNotify(RequiredUserAction::kNone);
    delegate_->CryptoStateChanged();
  }
}

void SyncServiceCrypto::MaybeSetDecryptionKeyFromBootstrapToken() {
  if (!state_.engine) {
    // Engine initialization isn't complete yet, attempt decryption upon
    // initialization.
    return;
  }
  CHECK(encryptor_);
  CustomPassphraseBootstrapToken token =
      delegate_->GetEncryptionBootstrapToken(*encryptor_);
  if (!state_.required_passphrase_verifier ||
      !state_.required_passphrase_verifier->IsValidDecryptionBootstrapToken(
          token)) {
    return;
  }

  state_.engine->SetDecryptionBootstrapToken(token);
  ResolvePendingKeysRequiredState();
}

void SyncServiceCrypto::OnCanEnrollCompleted(bool can_enroll) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(state_.engine);
  CHECK(state_.ongoing_can_enroll_callbacks);
  SyncTrustedVaultCanEnrollOutcome outcome;
  const PassphraseType passphrase_type =
      GetPassphraseType().value_or(PassphraseType::kKeystorePassphrase);
  if (passphrase_type != PassphraseType::kKeystorePassphrase) {
    outcome =
        passphrase_type == PassphraseType::kTrustedVaultPassphrase
            ? SyncTrustedVaultCanEnrollOutcome::kAlreadyTrustedVaultPassphrase
            : SyncTrustedVaultCanEnrollOutcome::kNonKeystorePassphrase;
  } else if (!RequiredUserActionAllowsTrustedVaultEnrollment(
                 state_.required_user_action)) {
    outcome = SyncTrustedVaultCanEnrollOutcome::kCryptoUserActionRequired;
  } else {
    outcome = can_enroll
                  ? SyncTrustedVaultCanEnrollOutcome::kEligible
                  : SyncTrustedVaultCanEnrollOutcome::kNotEligibleInClient;
  }

  std::exchange(state_.ongoing_can_enroll_callbacks, nullptr)->Notify(outcome);
}

void SyncServiceCrypto::OnTrustedVaultClientEnrolled(
    const std::vector<uint8_t>& new_shared_key,
    int new_version) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(state_.engine);
  CHECK(state_.ongoing_enroll_callbacks);
  const PassphraseType passphrase_type =
      GetPassphraseType().value_or(PassphraseType::kKeystorePassphrase);
  if (passphrase_type != PassphraseType::kKeystorePassphrase) {
    std::exchange(state_.ongoing_enroll_callbacks, nullptr)
        ->Notify(
            passphrase_type == PassphraseType::kTrustedVaultPassphrase
                ? SyncTrustedVaultEnrollOutcome::kAlreadyTrustedVaultPassphrase
                : SyncTrustedVaultEnrollOutcome::kNonKeystorePassphrase);
    return;
  }
  if (!RequiredUserActionAllowsTrustedVaultEnrollment(
          state_.required_user_action)) {
    std::exchange(state_.ongoing_enroll_callbacks, nullptr)
        ->Notify(SyncTrustedVaultEnrollOutcome::kCryptoUserActionRequired);
    return;
  }

  if (new_shared_key.empty() || new_version < 0) {
    std::exchange(state_.ongoing_enroll_callbacks, nullptr)
        ->Notify(SyncTrustedVaultEnrollOutcome::kClientEnrollmentFailed);
    return;
  }
  state_.engine->SetTrustedVaultEncryptionPassphrase(
      new_shared_key, new_version,
      base::BindOnce(
          &SyncServiceCrypto::OnSetTrustedVaultEncryptionPassphraseCompleted,
          weak_factory_.GetWeakPtr()));
}

void SyncServiceCrypto::OnSetTrustedVaultEncryptionPassphraseCompleted(
    bool success) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(state_.engine);
  CHECK(state_.ongoing_enroll_callbacks);
  std::unique_ptr<EnrollCallbackList> callbacks =
      std::exchange(state_.ongoing_enroll_callbacks, nullptr);
  if (!success) {
    callbacks->Notify(
        SyncTrustedVaultEnrollOutcome::kPassphraseTransitionFailed);
    return;
  }
  // `OnPassphraseTypeChanged()` skips `RefreshIsRecoverabilityDegraded()`
  // assuming `OnTrustedVaultKeyRequired()` or `OnTrustedVaultKeyAccepted()`
  // will be invoked. Local `SetTrustedVaultEncryptionPassphrase()` has no
  // pending keys and does not trigger `OnTrustedVaultKeyAccepted()` (which
  // would also be a no-op when `required_user_action` is `kNone`), so refresh
  // degraded recoverability explicitly here.
  RefreshIsRecoverabilityDegraded();
  callbacks->Notify(SyncTrustedVaultEnrollOutcome::kSuccess);
}

}  // namespace syncer
