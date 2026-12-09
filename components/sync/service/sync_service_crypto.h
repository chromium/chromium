// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_SERVICE_SYNC_SERVICE_CRYPTO_H_
#define COMPONENTS_SYNC_SERVICE_SYNC_SERVICE_CRYPTO_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/sync/base/data_type.h"
#include "components/sync/engine/sync_encryption_handler.h"
#include "components/sync/engine/sync_engine.h"
#include "components/sync/service/data_type_encryption_handler.h"
#include "components/trusted_vault/trusted_vault_client.h"

namespace os_crypt_async {
class Encryptor;
}  // namespace os_crypt_async

namespace trusted_vault {
struct TrustedVaultKeyAndVersion;
}  // namespace trusted_vault

namespace syncer {

class CustomPassphraseBootstrapToken;
class RequiredPassphraseVerifier;

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SyncTrustedVaultCanEnrollOutcome)
enum class SyncTrustedVaultCanEnrollOutcome {
  kEligible = 0,
  kNotEligibleInClient = 1,
  kLocalSyncEnabled = 2,
  kNotSignedIn = 3,
  kTransportPaused = 4,
  kTransportDisabled = 5,
  kTransportInitializing = 6,
  kAlreadyTrustedVaultPassphrase = 7,
  kNonKeystorePassphrase = 8,
  kAccountCapabilityFalse = 9,
  kAccountCapabilityUnknown = 10,
  kCryptoUserActionRequired = 11,
  kSyncReset = 12,
  kMaxValue = kSyncReset,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/sync/enums.xml:SyncTrustedVaultCanEnrollOutcome)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SyncTrustedVaultEnrollOutcome)
enum class SyncTrustedVaultEnrollOutcome {
  kSuccess = 0,
  kClientEnrollmentFailed = 1,
  kPassphraseTransitionFailed = 2,
  kLocalSyncEnabled = 3,
  kNotSignedIn = 4,
  kTransportPaused = 5,
  kTransportDisabled = 6,
  kTransportInitializing = 7,
  kAlreadyTrustedVaultPassphrase = 8,
  kNonKeystorePassphrase = 9,
  kAccountCapabilityFalse = 10,
  kAccountCapabilityUnknown = 11,
  kCryptoUserActionRequired = 12,
  kSyncReset = 13,
  kMaxValue = kSyncReset,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/sync/enums.xml:SyncTrustedVaultEnrollOutcome)

// This class functions as mostly independent component of SyncService that
// handles things related to encryption, including holding lots of state and
// encryption communications with the sync thread.
class SyncServiceCrypto : public SyncEncryptionHandler::Observer,
                          public DataTypeEncryptionHandler,
                          public trusted_vault::TrustedVaultClient::Observer {
 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;
    virtual void CryptoStateChanged() = 0;
    virtual void CryptoRequiredUserActionChanged() = 0;
    virtual void ReconfigureDataTypesDueToCrypto() = 0;
    virtual void PassphraseTypeChanged(PassphraseType passphrase_type) = 0;
    virtual std::optional<PassphraseType> GetPassphraseType() const = 0;
    virtual void SetEncryptionBootstrapToken(
        const CustomPassphraseBootstrapToken& bootstrap_token,
        const os_crypt_async::Encryptor& encryptor) = 0;
    virtual CustomPassphraseBootstrapToken GetEncryptionBootstrapToken(
        const os_crypt_async::Encryptor& encryptor) const = 0;
  };

  // `delegate` and `trusted_vault_client` must not be null and must outlive
  // this object.
  SyncServiceCrypto(Delegate* delegate,
                    trusted_vault::TrustedVaultClient* trusted_vault_client);

  SyncServiceCrypto(const SyncServiceCrypto&) = delete;
  SyncServiceCrypto& operator=(const SyncServiceCrypto&) = delete;

  ~SyncServiceCrypto() override;

  void Reset();
  void StopObservingTrustedVaultClient();

  // See the SyncUserSettings header.
  base::Time GetExplicitPassphraseTime() const;
  bool IsPassphraseRequired() const;
  bool IsTrustedVaultKeyRequired() const;
  bool IsKeystoreKeyRequired() const;
  bool IsTrustedVaultRecoverabilityDegraded() const;
  bool IsEncryptEverythingEnabled() const;

  // Invoked upon completion of `IsTrustedVaultEnrollmentPossible()`.
  using CanEnrollCallback =
      base::OnceCallback<void(SyncTrustedVaultCanEnrollOutcome)>;
  // Invoked upon completion of `EnrollInTrustedVault()`.
  using EnrollCallback =
      base::OnceCallback<void(SyncTrustedVaultEnrollOutcome)>;

  // The following methods may only be called if the sync engine is initialized.
  void IsTrustedVaultEnrollmentPossible(CanEnrollCallback callback);
  void EnrollInTrustedVault(EnrollCallback callback);
  void SetEncryptionPassphrase(const std::string& passphrase);
  bool SetDecryptionPassphrase(const std::string& passphrase);

  // Returns whether it's already possible to determine whether trusted vault
  // key required (e.g. engine didn't start yet or silent fetch attempt is in
  // progress).
  bool IsTrustedVaultKeyRequiredStateKnown() const;

  // Returns the actual passphrase type being used for encryption.
  std::optional<PassphraseType> GetPassphraseType() const;

  // Used to provide the engine when it is initialized, `engine` must not be
  // null and must outlive the `this` or the Reset() call. Should not be called
  // second time, unless Reset() is called first.
  void SetSyncEngine(const CoreAccountInfo& account_info, SyncEngine* engine);

  // Must be called once an encryptor is available, before any method that
  // encrypts/decrypts is called. `encryptor` must not be null.
  void SetEncryptor(scoped_refptr<os_crypt_async::Encryptor> encryptor);
  const scoped_refptr<os_crypt_async::Encryptor>& GetEncryptor() const;

  // Creates a proxy observer object that will post calls to this thread.
  std::unique_ptr<SyncEncryptionHandler::Observer> GetEncryptionObserverProxy();

  // SyncEncryptionHandler::Observer implementation.
  void OnPassphraseRequired(
      std::unique_ptr<RequiredPassphraseVerifier> verifier) override;
  void OnPassphraseAccepted(
      const CustomPassphraseBootstrapToken& bootstrap_token) override;
  void OnTrustedVaultKeyRequired() override;
  void OnTrustedVaultKeyAccepted() override;
  void OnKeystoreKeysRequired() override;
  void OnKeystoreKeysAccepted() override;
  void OnEncryptedTypesChanged(DataTypeSet encrypted_types,
                               bool encrypt_everything) override;
  void OnCryptographerStateChanged(Cryptographer* cryptographer,
                                   bool has_pending_keys) override;
  void OnPassphraseTypeChanged(PassphraseType type,
                               base::Time passphrase_time) override;

  // DataTypeEncryptionHandler implementation.
  bool HasCryptoError() const override;
  DataTypeSet GetAllEncryptedDataTypes() const override;

  // TrustedVaultClient::Observer implementation.
  void OnTrustedVaultKeysChanged(
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger)
      override;
  void OnTrustedVaultRecoverabilityChanged() override;

 private:
  using CanEnrollCallbackList =
      base::OnceCallbackList<void(SyncTrustedVaultCanEnrollOutcome)>;
  using EnrollCallbackList =
      base::OnceCallbackList<void(SyncTrustedVaultEnrollOutcome)>;

  enum class RequiredUserAction {
    kUnknownDuringInitialization,
    kNone,
    kPassphraseRequired,
    // Trusted vault keys are required but a silent attempt to fetch keys is in
    // progress before prompting the user.
    kFetchingTrustedVaultKeys,
    // Silent attempt is completed and user action is definitely required to
    // retrieve trusted vault keys.
    kTrustedVaultKeyRequired,
    // The need for user action has already been surfaced to upper layers (UI)
    // via IsTrustedVaultKeyRequired() but there's an ongoing fetch that may
    // resolve the issue.
    kTrustedVaultKeyRequiredButFetching,
    // No keys are required locally but user action is recommended to improve
    // recoverability.
    kTrustedVaultRecoverabilityDegraded,
    // Keystore keys are required to decrypt pending keys, but this is not a
    // user-actionable error.
    kKeystoreKeysRequired,
  };

  static bool RequiredUserActionAllowsTrustedVaultEnrollment(
      RequiredUserAction required_user_action);

  // Reads trusted vault keys from the client and feeds them to the sync engine.
  void FetchTrustedVaultKeys(
      bool is_second_fetch_attempt,
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA>
          trigger);

  // Called at various stages of asynchronously fetching and processing trusted
  // vault encryption keys. `is_second_fetch_attempt` is useful for the case
  // where multiple passes (up to two) are needed to fetch the keys from the
  // client.
  void TrustedVaultKeysFetchedFromClient(
      bool is_second_fetch_attempt,
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger,
      const std::vector<trusted_vault::TrustedVaultKeyAndVersion>& keys);
  void TrustedVaultKeysAdded(
      bool is_second_fetch_attempt,
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA>
          trigger);
  void TrustedVaultKeysMarkedAsStale(
      bool is_second_fetch_attempt,
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger,
      bool result);
  void FetchTrustedVaultKeysCompletedButInsufficient(
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA>
          trigger);

  // Updates required user action and notifies observers via
  // `notify_required_user_action_changed_`.
  void UpdateRequiredUserActionAndNotify(
      RequiredUserAction new_required_user_action);

  // Invokes TrustedVaultClient::GetIsRecoverabilityDegraded() if needed.
  void RefreshIsRecoverabilityDegraded();

  // Completion callback function for
  // TrustedVaultClient::GetIsRecoverabilityDegraded().
  void GetIsRecoverabilityDegradedCompleted(bool is_recoverability_degraded);

  // Resolves the kPassphraseRequired state from bootstrap token on successful
  // attempt.
  void MaybeSetDecryptionKeyFromBootstrapToken();

  // Called when a passphrase successfully resolves pending keys. Clears cached
  // pending keys, transitions required user action to kNone, and triggers
  // data type reconfiguration.
  void ResolvePendingKeysRequiredState();

  void OnCanEnrollCompleted(bool can_enroll);
  void OnTrustedVaultClientEnrolled(const std::vector<uint8_t>& new_shared_key,
                                    int new_version);
  void OnSetTrustedVaultEncryptionPassphraseCompleted(bool success);

  const raw_ptr<Delegate> delegate_;

  // Never null and guaranteed to outlive us.
  const raw_ptr<trusted_vault::TrustedVaultClient> trusted_vault_client_;

  // May be null if OSCryptAsync is not used.
  scoped_refptr<os_crypt_async::Encryptor> encryptor_;

  // All the mutable state is wrapped in a struct so that it can be easily
  // reset to its default values.
  struct State {
    State();
    ~State();

    State& operator=(State&& other) = default;

    // Not-null when the engine is initialized.
    raw_ptr<SyncEngine> engine = nullptr;

    // Populated when the engine is initialized.
    CoreAccountInfo account_info;

    // This field must be updated via UpdateRequiredUserAction() to ensure
    // observers are notified.
    RequiredUserAction required_user_action =
        RequiredUserAction::kUnknownDuringInitialization;

    // The current set of encrypted types. Always a superset of
    // AlwaysEncryptedUserTypes().
    DataTypeSet encrypted_types = AlwaysEncryptedUserTypes();

    // Whether we want to encrypt everything.
    bool encrypt_everything = false;

    // Caches the verifier whenever OnPassphraseRequired is called. This way,
    // before the UI calls SetDecryptionPassphrase on the syncer, it can avoid
    // the overhead of an asynchronous decryption call and give the user
    // immediate feedback about the passphrase entered by first trying to
    // decrypt the pending keys on the UI thread.
    std::unique_ptr<RequiredPassphraseVerifier> required_passphrase_verifier;

    // If an explicit passphrase is in use, the time at which the passphrase was
    // first set (if available).
    base::Time cached_explicit_passphrase_time;

    // Set to true when FetchKeys() should be issued again once an ongoing
    // fetch-and-add procedure completes.
    bool deferred_trusted_vault_fetch_keys_pending = false;

    // Callbacks awaiting completion of an in-flight
    // `IsTrustedVaultEnrollmentPossible()` or `EnrollInTrustedVault()`
    // operation. Non-null only while an operation is in flight. Cleared and
    // resolved asynchronously with `kSyncReset` on `Reset()`.
    std::unique_ptr<CanEnrollCallbackList> ongoing_can_enroll_callbacks;
    std::unique_ptr<EnrollCallbackList> ongoing_enroll_callbacks;
  } state_;

  SEQUENCE_CHECKER(sequence_checker_);

  bool initial_trusted_vault_recoverability_logged_to_uma_ = false;

  base::WeakPtrFactory<SyncServiceCrypto> weak_factory_{this};
};

}  // namespace syncer

#endif  // COMPONENTS_SYNC_SERVICE_SYNC_SERVICE_CRYPTO_H_
