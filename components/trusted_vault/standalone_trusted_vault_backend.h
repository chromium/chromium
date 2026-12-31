// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_STANDALONE_TRUSTED_VAULT_BACKEND_H_
#define COMPONENTS_TRUSTED_VAULT_STANDALONE_TRUSTED_VAULT_BACKEND_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/domain_state_handler.h"
#include "components/trusted_vault/local_recovery_factor.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_throttling_connection.h"
#include "google_apis/gaia/gaia_id.h"

namespace signin {
class AccountsInCookieJarInfo;
}  // namespace signin

namespace trusted_vault {

class EnrollmentHandler;
class GpmPinRecoveryFactor;
struct TrustedVaultKeyAndVersion;

// Provides interfaces to store/remove keys to/from file storage.
// This class performs expensive operations and expected to be run from
// dedicated sequence (using thread pool). Can be constructed on any thread/
// sequence.
class StandaloneTrustedVaultBackend : public DomainStateHandler::Delegate {
 public:
  using FetchKeysCallback = base::OnceCallback<void(
      const std::vector<TrustedVaultKeyAndVersion>& vault_keys)>;
  using IsEnrolledCallback =
      base::OnceCallback<void(bool is_enrolled,
                              TrustedVaultClient::Staleness staleness)>;
  using EnrollCallback =
      base::OnceCallback<void(const std::vector<uint8_t>& new_shared_key,
                              int new_key_version)>;

  class Delegate {
   public:
    Delegate() = default;
    Delegate(const Delegate&) = delete;
    virtual ~Delegate() = default;

    Delegate& operator=(const Delegate&) = delete;

    virtual void NotifyVaultKeysChanged(
        SecurityDomainId security_domain,
        std::optional<TrustedVaultUserActionTriggerForUMA> trigger) = 0;
    virtual void NotifyRecoverabilityDegradedChanged(
        SecurityDomainId security_domain) = 0;
  };

  class LocalRecoveryFactorsFactory {
   public:
    LocalRecoveryFactorsFactory() = default;
    LocalRecoveryFactorsFactory(const LocalRecoveryFactorsFactory&) = delete;
    virtual ~LocalRecoveryFactorsFactory() = default;

    LocalRecoveryFactorsFactory& operator=(const LocalRecoveryFactorsFactory&) =
        delete;

    // Creates LocalRecoveryFactor's for |primary_account|.
    // Note that the returned LocalRecoveryFactor's will keep a reference to
    // |storage| and |connection|.
    virtual std::vector<std::unique_ptr<LocalRecoveryFactor>>
    CreateLocalRecoveryFactors(StandaloneTrustedVaultStorage* storage,
                               TrustedVaultThrottlingConnection* connection,
                               const CoreAccountInfo& primary_account) = 0;
  };

  class EnrollmentHandlerFactory {
   public:
    EnrollmentHandlerFactory() = default;
    EnrollmentHandlerFactory(const EnrollmentHandlerFactory&) = delete;
    EnrollmentHandlerFactory& operator=(const EnrollmentHandlerFactory&) =
        delete;
    virtual ~EnrollmentHandlerFactory() = default;

    // Creates an `EnrollmentHandler` for `security_domain` and
    // `primary_account`, or returns null if enrollment is not supported for
    // `security_domain`. `storage` and `connection` must not be null and must
    // outlive the returned handler, which retains references to them.
    virtual std::unique_ptr<EnrollmentHandler> CreateEnrollmentHandler(
        SecurityDomainId security_domain,
        const CoreAccountInfo& primary_account,
        KeyStorage* storage,
        TrustedVaultConnection* connection) = 0;
  };

  enum class RefreshTokenErrorState {
    // State can not be identified (e.g. refresh token is not loaded yet).
    kUnknown,
    // Refresh token is in persistent auth error state.
    kPersistentAuthError,
    // There are no persistent auth errors (note, that transient errors are
    // still possible).
    kNoPersistentAuthErrors,
  };

  // |connection| can be null, in this case functionality that involves
  // interaction with vault service (such as recovery factor registration, keys
  // downloading, etc.) will be disabled.
  StandaloneTrustedVaultBackend(
#if BUILDFLAG(IS_MAC)
      const std::string& icloud_keychain_access_group_prefix,
#endif
      std::unique_ptr<StandaloneTrustedVaultStorage> storage,
      std::unique_ptr<Delegate> delegate,
      std::unique_ptr<TrustedVaultConnection> connection);
  StandaloneTrustedVaultBackend(const StandaloneTrustedVaultBackend& other) =
      delete;
  StandaloneTrustedVaultBackend& operator=(
      const StandaloneTrustedVaultBackend& other) = delete;
  ~StandaloneTrustedVaultBackend() override;

  // DomainStateHandler::Delegate implementation.
  void OnDegradedRecoverabilityChanged(
      SecurityDomainId security_domain) override;
  // Populates vault keys corresponding to |account_info| into |callback|. If
  // recent keys are locally available, |callback| will be called immediately.
  // Otherwise, attempts to download new keys from the server. In case of
  // failure or if current state isn't sufficient it will populate locally
  // available keys regardless of their freshness.
  void FetchKeys(const CoreAccountInfo& account_info,
                 SecurityDomainId security_domain,
                 FetchKeysCallback callback) override;

  // Restores state saved on disk, should be called before using the object.
  void ReadDataFromDisk();

  // Replaces keys for given `gaia_id` both in memory and on disk and notifies
  // the delegate if the vault keys have changed.
  void StoreKeys(const GaiaId& gaia_id,
                 SecurityDomainId security_domain,
                 const std::vector<std::vector<uint8_t>>& keys,
                 int last_key_version,
                 std::optional<TrustedVaultUserActionTriggerForUMA> trigger =
                     std::nullopt);

  // Marks vault keys as stale.  Afterwards, the next FetchKeys() call for this
  // |account_info| will trigger a key download attempt.
  bool MarkLocalKeysAsStale(const CoreAccountInfo& account_info,
                            SecurityDomainId security_domain);

  // Sets/resets |primary_account_|.
  void SetPrimaryAccount(const std::optional<CoreAccountInfo>& primary_account,
                         RefreshTokenErrorState refresh_token_error_state);

  // Handles changes of accounts in cookie jar and removes keys for some
  // accounts:
  // 1. Non-primary account keys are removed if account isn't in cookie jar.
  // 2. Primary account keys marked for deferred deletion if account isn't in
  // cookie jar.
  void UpdateAccountsInCookieJarInfo(
      const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info);

  // Returns whether recoverability of the keys is degraded and user action is
  // required to add a new method.
  void GetIsRecoverabilityDegraded(const CoreAccountInfo& account_info,
                                   SecurityDomainId security_domain,
                                   base::OnceCallback<void(bool)> cb);

  // Registers a new trusted recovery method that can be used to retrieve keys.
  void AddTrustedRecoveryMethod(const GaiaId& gaia_id,
                                SecurityDomainId security_domain,
                                const std::vector<uint8_t>& public_key,
                                int method_type_hint,
                                base::OnceCallback<void(bool)> cb);

  // Checks whether `account_info` is enrolled in `security_domain`, invoking
  // `cb` with the enrollment state and its `Staleness`.
  void IsEnrolled(const CoreAccountInfo& account_info,
                  SecurityDomainId security_domain,
                  IsEnrolledCallback cb);

  // Checks whether `account_info` can be enrolled in `security_domain` without
  // user interaction.
  void CanEnroll(const CoreAccountInfo& account_info,
                 SecurityDomainId security_domain,
                 base::OnceCallback<void(bool)> cb);

  // Enrolls `account_info` into `security_domain`. On success, `cb` is run
  // with the newly generated shared key and its version. On failure, `cb` is
  // run with an empty vector and -1.
  void Enroll(const CoreAccountInfo& account_info,
              SecurityDomainId security_domain,
              EnrollCallback cb);

  void ClearLocalDataForAccount(const CoreAccountInfo& account_info,
                                SecurityDomainId security_domain);

  // Returns the locally cached GPM PIN state for `account_info`, `std::nullopt`
  // if storage is available and no valid cached PIN state is stored locally, or
  // `TrustedVaultGpmPinClient::CachedPinStateError` if `account_info` is empty
  // / not the current primary account or storage is unavailable.
  TrustedVaultGpmPinClient::GetCachedPinStateResult GetCachedGpmPinState(
      const CoreAccountInfo& account_info) const;

  std::optional<CoreAccountInfo> GetPrimaryAccountForTesting() const;

  std::vector<uint8_t> GetLastAddedRecoveryMethodPublicKeyForTesting() const;

  bool HasPendingTrustedRecoveryMethodForTesting() const;

  // Runs |cb| when the backend becomes idle.
  void WaitForIdleForTesting(base::OnceClosure cb);

  static std::unique_ptr<StandaloneTrustedVaultBackend> CreateForTesting(
      std::unique_ptr<StandaloneTrustedVaultStorage> storage,
      std::unique_ptr<Delegate> delegate,
      std::unique_ptr<TrustedVaultThrottlingConnection> connection,
      std::unique_ptr<LocalRecoveryFactorsFactory>
          local_recovery_factors_factory,
      std::unique_ptr<EnrollmentHandlerFactory> enrollment_handler_factory);

 private:
  // Constructor which allows specifying a `TrustedVaultThrottlingConnection`, a
  // `LocalRecoveryFactorsFactory`, and an `EnrollmentHandlerFactory`.
  // Only used in tests.
  StandaloneTrustedVaultBackend(
      std::unique_ptr<StandaloneTrustedVaultStorage> storage,
      std::unique_ptr<Delegate> delegate,
      std::unique_ptr<TrustedVaultThrottlingConnection> connection,
      std::unique_ptr<LocalRecoveryFactorsFactory>
          local_recovery_factors_factory,
      std::unique_ptr<EnrollmentHandlerFactory> enrollment_handler_factory);

  static TrustedVaultDownloadKeysStatusForUMA
  GetDownloadKeysStatusForUMAFromResponse(
      TrustedVaultDownloadKeysStatus response_status);

  enum class KeyUpdateOrigin {
    // Keys provided externally (e.g. via web retrieval or enrollment). When
    // `kTrustedVaultClearLocalStateOnReset` is enabled, resets per-domain
    // recovery state on disjoint non-constant key replacement. For `kPasskeys`,
    // also clears any locally cached GPM PIN state even when that flag is
    // disabled.
    kExternal,
    // Keys obtained from a verified recovery factor during `FetchKeys()`.
    // Preserves recovery state even if the server pruned older keys.
    kRecovery,
  };

  // Stores `keys` (with `last_key_version`) for `gaia_id` and
  // `security_domain`, notifies observers if the keys changed, and triggers
  // local recovery factor registration. When `key_update_origin` is `kExternal`
  // and `keys` do not overlap existing non-constant keys:
  // - If `kTrustedVaultClearLocalStateOnReset` is enabled, clears stored domain
  //   data, cancels ongoing registrations, and resets degraded recoverability.
  // - For `kPasskeys`, clears any locally cached GPM PIN state even when
  //   `kTrustedVaultClearLocalStateOnReset` is disabled.
  void StoreKeysInternal(
      const GaiaId& gaia_id,
      SecurityDomainId security_domain,
      const std::vector<std::vector<uint8_t>>& keys,
      int last_key_version,
      std::optional<TrustedVaultUserActionTriggerForUMA> trigger,
      KeyUpdateOrigin key_update_origin);

  // Evaluates externally provided keys against currently stored keys for
  // `security_domain`, records `TrustedVault.StoreKeysStatus.*`, and returns
  // true if the new keys are disjoint from existing non-constant keys.
  bool IsDisjointExternalStoreKeys(
      const GaiaId& gaia_id,
      SecurityDomainId security_domain,
      const std::vector<std::vector<uint8_t>>& new_keys,
      int new_last_key_version) const;

  // Returns true if `primary_account_` is set and its Gaia ID matches
  // `gaia_id`.
  bool IsPrimaryAccount(const GaiaId& gaia_id) const;

  // Cancels any ongoing registration attempts for `security_domain` across all
  // local recovery factors for the current primary account.
  void CancelOngoingRegistrations(SecurityDomainId security_domain);

  // Resets the domain state handler for `security_domain` on the current
  // primary account, if one exists.
  void ResetDomainStateHandler(SecurityDomainId security_domain);

  // Attempts to register local recovery factors in case they're not yet
  // registered and currently available local data is sufficient to do it. Also
  // records registration related metrics.
  void MaybeRegisterLocalRecoveryFactors(SecurityDomainId security_domain);
  void MaybeRegisterLocalRecoveryFactorsForAllDomains();

  // Attempts to honor the pending operations stored in
  // |pending_trusted_recovery_methods_|.
  void MaybeProcessPendingTrustedRecoveryMethods();

  // Called when registration of a local recovery factor for |gaia_id| is
  // completed (either successfully or not). |storage_| must contain
  // LocalTrustedVaultPerUser for given |gaia_id|.
  void OnRecoveryFactorRegistered(
      LocalRecoveryFactorType local_recovery_factor_type,
      SecurityDomainId security_domain,
      TrustedVaultRegistrationStatus status,
      int key_version,
      bool had_local_keys);

  void AttemptRecoveryFactor(SecurityDomainId security_domain,
                             size_t local_recovery_factor);
  void OnKeysRecovered(size_t current_local_recovery_factor,
                       SecurityDomainId security_domain,
                       LocalRecoveryFactor::RecoveryStatus status,
                       const std::vector<std::vector<uint8_t>>& new_vault_keys,
                       int last_vault_key_version);

  void OnTrustedRecoveryMethodAdded(SecurityDomainId security_domain,
                                    base::OnceCallback<void(bool)> cb,
                                    TrustedVaultRegistrationStatus status,
                                    int unused_epoch);

  void OnCanEnrollCompleted(SecurityDomainId security_domain,
                            base::OnceCallback<void(bool)> cb,
                            bool can_enroll,
                            TrustedVaultCanEnrollOutcomeForUMA outcome);

  void OnEnrolled(SecurityDomainId security_domain,
                  EnrollCallback cb,
                  const std::vector<uint8_t>& new_shared_key,
                  int new_key_version,
                  TrustedVaultEnrollOutcomeForUMA outcome);

  // Invokes |callback| with currently available keys for |gaia_id|.
  void FulfillFetchKeys(
      const GaiaId& gaia_id,
      SecurityDomainId security_domain,
      FetchKeysCallback callback,
      std::optional<TrustedVaultRecoverKeysOutcomeForUMA> status_for_uma);

  // Same as above, but takes parameters from |ongoing_fetch_keys|, used when
  // keys are fetched asynchronously, after keys downloading attempt.
  void FulfillOngoingFetchKeys(
      SecurityDomainId security_domain,
      std::optional<TrustedVaultRecoverKeysOutcomeForUMA> status_for_uma);
  void FulfillAllOngoingFetchKeys(
      std::optional<TrustedVaultRecoverKeysOutcomeForUMA> status_for_uma);

  // Removes all data for non-primary accounts if they were previously marked
  // for deletion due to accounts in cookie jar changes.
  void RemoveNonPrimaryAccountKeysIfMarkedForDeletion();

  void NotifyIdleForTestingIfNecessary();

  const std::unique_ptr<StandaloneTrustedVaultStorage> storage_;

  const std::unique_ptr<Delegate> delegate_;

  // Used for communication with trusted vault server. Can be null, in this case
  // functionality that involves interaction with vault service (such as
  // recovery factor registration, keys downloading, etc.) will be disabled.
  // Note: |connection_| depends on |storage_|, so it needs to be destroyed
  // first. Thus, the field order matters.
  // TODO(crbug.com/40143544): |connection_| can be null if URL passed as
  // kTrustedVaultServiceURLSwitch is not valid, consider making it non-nullable
  // even in this case and clean up related logic.
  const std::unique_ptr<TrustedVaultThrottlingConnection> connection_;

  // Only current |primary_account_| can be used for communication with trusted
  // vault server.
  std::optional<CoreAccountInfo> primary_account_;

  // Created alongside `local_recovery_factors_` when `primary_account_` and
  // `connection_` are set.
  // Note: depends on `storage_` and `connection_`, so it must be destroyed
  // before them (field declaration order matters).
  std::unique_ptr<GpmPinRecoveryFactor> gpm_pin_recovery_factor_;

  // Factory to create |local_recovery_factors_|. Can be overwritten in tests.
  const std::unique_ptr<LocalRecoveryFactorsFactory>
      local_recovery_factors_factory_;
  // All known local recovery factors that can be used to attempt key recovery.
  // Note: |local_recovery_factors_| depends on |storage_|, thus it must be
  // destroyed before |storage_| (i.e. the order of the fields matters).
  std::vector<std::unique_ptr<LocalRecoveryFactor>> local_recovery_factors_;

  // Tracks the number of ongoing registration attempts for each recovery
  // factor type and security domain.
  base::flat_map<std::pair<SecurityDomainId, LocalRecoveryFactorType>, int>
      ongoing_registration_attempts_;

  // Error state of refresh token for |primary_account_|.
  RefreshTokenErrorState refresh_token_error_state_ =
      StandaloneTrustedVaultBackend::RefreshTokenErrorState::kUnknown;

  // If AddTrustedRecoveryMethod() gets invoked before SetPrimaryAccount(), the
  // execution gets deferred until SetPrimaryAccount() is invoked.
  struct PendingTrustedRecoveryMethod {
    PendingTrustedRecoveryMethod();
    PendingTrustedRecoveryMethod(PendingTrustedRecoveryMethod&) = delete;
    PendingTrustedRecoveryMethod& operator=(PendingTrustedRecoveryMethod&) =
        delete;
    PendingTrustedRecoveryMethod(PendingTrustedRecoveryMethod&&);
    PendingTrustedRecoveryMethod& operator=(PendingTrustedRecoveryMethod&&);
    ~PendingTrustedRecoveryMethod();

    GaiaId gaia_id;
    SecurityDomainId security_domain;
    std::vector<uint8_t> public_key;
    int method_type_hint;
    base::OnceCallback<void(bool)> completion_callback;
  };
  std::vector<PendingTrustedRecoveryMethod> pending_trusted_recovery_methods_;

  // Keys fetching is asynchronous when it involves sending request to the
  // server, this structure encapsulates the data needed to process the response
  // and allow concurrent key fetches for the same user. Destroying this will
  // cancel the ongoing request.
  // Note, that |gaia_id| should match |primary_account_|. It is used only for
  // verification.
  struct OngoingFetchKeys {
    OngoingFetchKeys();
    OngoingFetchKeys(OngoingFetchKeys&) = delete;
    OngoingFetchKeys& operator=(OngoingFetchKeys&) = delete;
    OngoingFetchKeys(OngoingFetchKeys&&);
    OngoingFetchKeys& operator=(OngoingFetchKeys&&);
    ~OngoingFetchKeys();

    GaiaId gaia_id;
    std::vector<FetchKeysCallback> callbacks;
  };
  base::flat_map<SecurityDomainId, OngoingFetchKeys> ongoing_fetch_keys_;

  // Same as above, but specifically used for recoverability-related requests.
  // TODO(crbug.com/40178774): Move elsewhere.
  base::flat_map<SecurityDomainId,
                 std::unique_ptr<TrustedVaultConnection::Request>>
      ongoing_add_recovery_method_requests_;

  // Factory to create `EnrollmentHandler` instances. Can be overridden in
  // tests.
  const std::unique_ptr<EnrollmentHandlerFactory> enrollment_handler_factory_;
  // Handles enrollment into supported security domains for `primary_account_`.
  // Map entries may be null for security domains that do not support
  // enrollment. Instances change whenever `primary_account_` changes.
  base::flat_map<SecurityDomainId, std::unique_ptr<EnrollmentHandler>>
      enrollment_handlers_;

  // Manages per-domain server-side state (such as degraded recoverability
  // polling) for `primary_account_`. Instances change whenever
  // `primary_account_` changes.
  base::flat_map<SecurityDomainId, std::unique_ptr<DomainStateHandler>>
      domain_state_handlers_;

  std::vector<uint8_t> last_added_recovery_method_public_key_for_testing_;

  base::flat_set<SecurityDomainId>
      recovery_factor_registration_state_recorded_to_uma_;

  // If GetIsRecoverabilityDegraded() gets invoked before
  // SetPrimaryAccount(), the execution gets deferred until
  // SetPrimaryAccount() is invoked. This is possible because
  // SetPrimaryAccount() is called only once refresh token are loaded and
  // GetIsRecoverabilityDegraded() could be invoked before that.
  struct PendingGetIsRecoverabilityDegraded {
    PendingGetIsRecoverabilityDegraded();
    PendingGetIsRecoverabilityDegraded(PendingGetIsRecoverabilityDegraded&) =
        delete;
    PendingGetIsRecoverabilityDegraded& operator=(
        PendingGetIsRecoverabilityDegraded&) = delete;
    PendingGetIsRecoverabilityDegraded(PendingGetIsRecoverabilityDegraded&&);
    PendingGetIsRecoverabilityDegraded& operator=(
        PendingGetIsRecoverabilityDegraded&&);
    ~PendingGetIsRecoverabilityDegraded();

    CoreAccountInfo account_info;
    SecurityDomainId security_domain;
    base::OnceCallback<void(bool)> completion_callback;
  };
  std::vector<PendingGetIsRecoverabilityDegraded>
      pending_get_is_recoverability_degraded_;

  std::vector<base::OnceClosure> idle_callbacks_for_testing_;

  // Used for callbacks tied to `primary_account_`. Invalidated whenever
  // `primary_account_` changes in `SetPrimaryAccount()`.
  base::WeakPtrFactory<StandaloneTrustedVaultBackend>
      primary_account_weak_ptr_factory_{this};
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_STANDALONE_TRUSTED_VAULT_BACKEND_H_
