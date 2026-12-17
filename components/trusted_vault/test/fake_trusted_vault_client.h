// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TEST_FAKE_TRUSTED_VAULT_CLIENT_H_
#define COMPONENTS_TRUSTED_VAULT_TEST_FAKE_TRUSTED_VAULT_CLIENT_H_

#include <cstdint>
#include <list>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "google_apis/gaia/gaia_id.h"

struct CoreAccountInfo;

namespace trusted_vault {

// Fake in-memory implementation of TrustedVaultClient.
class FakeTrustedVaultClient : public TrustedVaultClient {
 public:
  class FakeServer {
   public:
    struct RecoveryMethod {
      RecoveryMethod(const std::vector<uint8_t>& public_key,
                     int method_type_hint);
      RecoveryMethod(const RecoveryMethod&);
      ~RecoveryMethod();

      std::vector<uint8_t> public_key;
      int method_type_hint;
    };

    FakeServer();
    ~FakeServer();

    void StoreKeysOnServer(const GaiaId& gaia_id,
                           const std::vector<std::vector<uint8_t>>& keys);

    // Mimics a user going through a key-retrieval flow (e.g. reauth) such that
    // keys are fetched from the server and cached in |client|.
    // TODO(crbug.com/40264843): replace usages with GetKeysFromServer() +
    // client.StoreKeys()?
    void MimicKeyRetrievalByUser(
        const GaiaId& gaia_id,
        FakeTrustedVaultClient* client,
        std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA>
            trigger);

    // Mimics the server RPC endpoint that allows key rotation.
    std::vector<std::vector<uint8_t>> RequestRotatedKeysFromServer(
        const GaiaId& gaia_id,
        const std::vector<uint8_t>& key_known_by_client);

    void AddRecoveryMethod(const GaiaId& gaia_id,
                           const std::vector<uint8_t>& public_key,
                           int method_type_hint);

    std::vector<RecoveryMethod> GetRecoveryMethods(const GaiaId& gaia_id) const;

   private:
    std::map<GaiaId, std::vector<std::vector<uint8_t>>> gaia_id_to_keys_;
    std::map<GaiaId, std::vector<RecoveryMethod>> gaia_id_to_recovery_methods_;
  };

  // If `auto_complete_requests` is set to true, `CompleteAllPendingRequests()`
  // will be invoked automatically (in a dedicated task) upon `FetchKeys()`,
  // `GetIsRecoverabilityDegraded()`, `IsEnrolled()`, `CanEnroll()`, and
  // `Enroll()` calls.
  explicit FakeTrustedVaultClient(bool auto_complete_requests = false);
  ~FakeTrustedVaultClient() override;

  FakeServer* server() { return &server_; }

  // Exposes the total number of calls to FetchKeys().
  int fetch_count() const { return fetch_count_; }

  // Exposes the total number of calls to MarkLocalKeysAsStale().
  int keys_marked_as_stale_count() const { return keys_marked_as_stale_count_; }

  // Exposes the total number of calls to the server's RequestKeysFromServer().
  int server_request_count() const { return server_request_count_; }

  // Exposes the total number of calls to GetIsRecoverabilityDegraded().
  int get_is_recoverablity_degraded_call_count() const {
    return get_is_recoverablity_degraded_call_count_;
  }

  // Exposes the total number of calls to `IsEnrolled()`.
  int is_enrolled_call_count() const { return is_enrolled_call_count_; }

  // Exposes the total number of calls to `CanEnroll()`.
  int can_enroll_call_count() const { return can_enroll_call_count_; }

  // Exposes the total number of calls to `Enroll()`.
  int enroll_call_count() const { return enroll_call_count_; }

  // Similar to FetchKeys(), but synchronous and never requests new keys from
  // `server_`.
  std::vector<std::vector<uint8_t>> GetStoredKeys(const GaiaId& gaia_id) const;

  // Returns the number of pending `FetchKeys()`,
  // `GetIsRecoverabilityDegraded()`, `IsEnrolled()`, `CanEnroll()`, and
  // `Enroll()` requests that will be completed by
  // `CompleteAllPendingRequests()`.
  int GetPendingRequestCount() const {
    return static_cast<int>(pending_responses_.size());
  }

  // Mimics the completion of all `FetchKeys()`,
  // `GetIsRecoverabilityDegraded()`, `IsEnrolled()`, `CanEnroll()`, and
  // `Enroll()` requests.
  bool CompleteAllPendingRequests();

  // When set to true, implementation will start to report that recoverability
  // is degraded if no recovery method present in the `server_`.
  void SetIsRecoveryMethodRequired(bool is_recovery_method_required);

  // Sets the success value for the callback of AddTrustedRecoveryMethod().
  void SetAddTrustedRecoveryMethodSuccess(bool success) {
    add_trusted_recovery_method_success_ = success;
  }

  // Sets the return value and `Staleness` for the callback of `IsEnrolled()`.
  void SetIsEnrolled(bool is_enrolled,
                     Staleness staleness = Staleness::kFresh) {
    is_enrolled_ = is_enrolled;
    is_enrolled_staleness_ = staleness;
  }

  // Sets the return value for the callback of `CanEnroll()`.
  void SetCanEnroll(bool can_enroll) { can_enroll_ = can_enroll; }

  // Sets whether `Enroll()` succeeds or fails.
  void SetEnrollSuccess(bool success) { enroll_success_ = success; }

  // TrustedVaultClient implementation.
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  void FetchKeys(
      const CoreAccountInfo& account_info,
      base::OnceCallback<void(const std::vector<TrustedVaultKeyAndVersion>&)>
          callback) override;
  void StoreKeys(
      const GaiaId& gaia_id,
      const std::vector<std::vector<uint8_t>>& keys,
      int last_key_version,
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger)
      override;
  void MarkLocalKeysAsStale(const CoreAccountInfo& account_info,
                            base::OnceCallback<void(bool)> callback) override;
  void GetIsRecoverabilityDegraded(
      const CoreAccountInfo& account_info,
      base::OnceCallback<void(bool)> callback) override;
  void AddTrustedRecoveryMethod(
      const GaiaId& gaia_id,
      const std::vector<uint8_t>& public_key,
      int method_type_hint,
      base::OnceCallback<void(bool)> callback) override;
  void IsEnrolled(const CoreAccountInfo& account_info,
                  base::OnceCallback<void(bool, Staleness)> callback) override;
  void CanEnroll(const CoreAccountInfo& account_info,
                 base::OnceCallback<void(bool)> callback) override;
  void Enroll(const CoreAccountInfo& account_info,
              base::OnceCallback<void(const std::vector<uint8_t>&, int)>
                  callback) override;
  void ClearLocalDataForAccount(const CoreAccountInfo& account_info) override;

 private:
  struct CachedKeysPerUser {
    CachedKeysPerUser();
    ~CachedKeysPerUser();

    bool marked_as_stale = false;
    std::vector<TrustedVaultKeyAndVersion> keys;
  };

  void CompleteStaleFetchKeys(
      const GaiaId& gaia_id,
      base::OnceCallback<void(const std::vector<TrustedVaultKeyAndVersion>&)>
          callback);
  void CompleteEnroll(
      const GaiaId& gaia_id,
      base::OnceCallback<void(const std::vector<uint8_t>&, int)> callback);
  void PostCompleteAllPendingRequests();

  const bool auto_complete_requests_;

  FakeServer server_;

  std::map<GaiaId, CachedKeysPerUser> gaia_id_to_cached_keys_;
  base::ObserverList<Observer> observer_list_;
  int fetch_count_ = 0;
  int keys_marked_as_stale_count_ = 0;
  int get_is_recoverablity_degraded_call_count_ = 0;
  int is_enrolled_call_count_ = 0;
  int can_enroll_call_count_ = 0;
  int enroll_call_count_ = 0;
  int server_request_count_ = 0;
  std::vector<base::OnceClosure> pending_responses_;
  bool is_recovery_method_required_ = false;
  bool add_trusted_recovery_method_success_ = true;
  bool is_enrolled_ = false;
  Staleness is_enrolled_staleness_ = Staleness::kUnknown;
  bool can_enroll_ = true;
  bool enroll_success_ = true;

  base::WeakPtrFactory<FakeTrustedVaultClient> weak_ptr_factory_{this};
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TEST_FAKE_TRUSTED_VAULT_CLIENT_H_
