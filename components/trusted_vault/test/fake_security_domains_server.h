// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TEST_FAKE_SECURITY_DOMAINS_SERVER_H_
#define COMPONENTS_TRUSTED_VAULT_TEST_FAKE_SECURITY_DOMAINS_SERVER_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/observer_list_threadsafe.h"
#include "base/observer_list_types.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace trusted_vault {

class SecureBoxKeyPair;
enum class SecurityDomainId;

// Mimics behavior of the security domains server. This class is designed to be
// used with EmbeddedTestServer via registration of HandleRequest() method.
class FakeSecurityDomainsServer {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called when handling of request is completed. Called iff request is
    // supposed to be handled by FakeSecurityDomainsServer (determined by the
    // URL prefix).
    virtual void OnRequestHandled() = 0;
  };

  enum class DomainStatus {
    // No members have joined and no keys have been set.
    kEmpty,
    // Only the constant pre-enrollment key is present in the security domain.
    kPreEnrolled,
    // At least one non-constant key is present in the security domain.
    kEnrolled,
  };

  // Represents a member registered in the security domain.
  struct Member {
    std::vector<uint8_t> public_key;
    trusted_vault_pb::SecurityDomainMember::MemberType member_type;

    friend bool operator==(const Member&, const Member&) = default;
  };

  // Returns whether recoverability of the security domain is degraded given
  // its current `status` and registered `members`.
  using IsRecoverabilityDegradedCallback =
      base::RepeatingCallback<bool(DomainStatus status,
                                   base::span<const Member> members)>;

  static GURL GetServerURL(GURL base_url);

  explicit FakeSecurityDomainsServer(GURL base_url);
  FakeSecurityDomainsServer(const FakeSecurityDomainsServer& other) = delete;
  FakeSecurityDomainsServer& operator=(const FakeSecurityDomainsServer& other) =
      delete;
  ~FakeSecurityDomainsServer();

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Handles request if it belongs to security domains server (identified by
  // request url). Returns nullptr otherwise.
  // Unlike other methods of this class, which should be called on main thread,
  // this method is called on EmbeddedTestServer IO thread.
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& http_request);

  // Rotates trusted vault key by adding a new shared key for all members in
  // `security_domain`. Returns the new trusted vault key, or an empty vector if
  // `security_domain` has status `DomainStatus::kEmpty`.
  std::vector<uint8_t> RotateTrustedVaultKey(
      SecurityDomainId security_domain,
      const std::vector<uint8_t>& last_trusted_vault_key);

  // Resets all server state across all security domains (including the Gaia
  // password public key and `ReceivedInvalidRequest()`) to the initial empty
  // state.
  void ResetData();

  // Resets only `security_domain`'s state to `DomainStatus::kPreEnrolled` (if
  // `keys` consists solely of `GetConstantTrustedVaultKey()`) or
  // `DomainStatus::kEnrolled` otherwise, with `keys.size()` keys (ordered by
  // increasing epoch) ending at `last_key_version` and rotation proofs computed
  // across consecutive keys. Plaintext `keys` are not retained by the server;
  // other domains and server-wide state are preserved, while members that no
  // longer belong to any domain are pruned. `keys` must be non-empty and
  // `last_key_version` must be at least `keys.size()`.
  void ResetDomainToState(SecurityDomainId security_domain,
                          const std::vector<std::vector<uint8_t>>& keys,
                          int last_key_version);

  // Sets a callback evaluated by `IsRecoverabilityDegraded()` against
  // `security_domain`'s current status and members. If unset (or null),
  // recoverability is not degraded. `callback` is invoked while `lock_` is
  // held.
  void SetIsRecoverabilityDegradedCallback(
      SecurityDomainId security_domain,
      IsRecoverabilityDegradedCallback callback);

  // Sets (or clears if empty) the Gaia password encryption public key returned
  // by `GetCurrentGaiaPasswordEncryptionKeyData`.
  void SetGaiaPasswordPublicKey(std::vector<uint8_t> gaia_password_public_key);

  // Returns the number of members registered in `security_domain`.
  size_t GetMemberCount(SecurityDomainId security_domain) const;

  // Returns all members registered in `security_domain`.
  std::vector<Member> GetMembers(SecurityDomainId security_domain) const;

  // Returns whether every member in `security_domain` holds a shared key with a
  // valid proof for `trusted_vault_key`.
  bool AllMembersHaveKey(SecurityDomainId security_domain,
                         const std::vector<uint8_t>& trusted_vault_key) const;

  // Verifies that `security_domain` is not `DomainStatus::kEmpty`, its status
  // and key count match `trusted_vault_keys` (ordered by increasing epoch, with
  // consecutive epochs ending at `GetCurrentEpoch(security_domain)`), its
  // stored rotation proofs form a valid chain across `trusted_vault_keys`, and
  // every registered member holds non-empty wrapped keys and valid HMAC member
  // proofs for every key in `trusted_vault_keys`.
  // Note: If no members are registered, member-proof checks pass vacuously;
  // pair with `GetMembers()`/`GetMemberCount()` when expecting registered
  // members, and use `UnwrapKeysForMember()` to verify ciphertext decryption.
  testing::AssertionResult VerifyCryptographicProofs(
      SecurityDomainId security_domain,
      const std::vector<std::vector<uint8_t>>& trusted_vault_keys) const;

  // Unwraps and returns all shared keys stored in `security_domain` for the
  // member matching `member_key_pair`, ordered by increasing epoch. Returns
  // `std::nullopt` if the member is not registered in `security_domain` or if
  // decryption fails.
  std::optional<std::vector<std::vector<uint8_t>>> UnwrapKeysForMember(
      SecurityDomainId security_domain,
      const SecureBoxKeyPair& member_key_pair) const;

  // Returns the current epoch of `security_domain` (0 when no members have
  // joined and no keys have been set).
  int GetCurrentEpoch(SecurityDomainId security_domain) const;

  // Returns whether recoverability of `security_domain` is currently degraded
  // according to the callback set via `SetIsRecoverabilityDegradedCallback()`.
  bool IsRecoverabilityDegraded(SecurityDomainId security_domain) const;

  // Returns true if there was a request that violates supported protocol.
  bool ReceivedInvalidRequest() const;

 private:
  struct DomainState {
    DomainState();
    DomainState(const DomainState& other) = delete;
    DomainState(DomainState&& other) noexcept;
    DomainState& operator=(const DomainState& other) = delete;
    DomainState& operator=(DomainState&& other);
    ~DomainState();

    // Returns the number of key epochs in this domain (0 when `kEmpty`).
    size_t KeyCount() const;
    // Returns the epoch of the oldest key in this domain (requires non-empty
    // status).
    int FirstEpoch() const;

    // Maps each member's public key to shared keys that belong to this member.
    std::map<std::string, std::vector<trusted_vault_pb::SharedMemberKey>>
        public_key_to_shared_keys;
    // Rotation proofs ordered by increasing `new_epoch`.
    std::vector<trusted_vault_pb::RotationProof> rotation_proofs;

    // Zero epoch is used when there are no members or keys in the security
    // domain (`DomainStatus::kEmpty`). Once the first member joins or
    // `ResetDomainToState()` is called, it is initialized to a non-zero value.
    // Members can join with the constant key without populating epoch while
    // `status` is not `DomainStatus::kEnrolled`.
    int current_epoch = 0;
    DomainStatus status = DomainStatus::kEmpty;

    IsRecoverabilityDegradedCallback is_recoverability_degraded_callback;
  };

  struct State {
    State();
    State(const State& other) = delete;
    State(State&& other) noexcept;
    State& operator=(const State& other) = delete;
    State& operator=(State&& other);
    ~State();

    bool received_invalid_request = false;

    std::map<SecurityDomainId, DomainState> domain_states;
    // Maps each member's public key to member type across security domains.
    std::map<std::string, trusted_vault_pb::SecurityDomainMember::MemberType>
        public_key_to_member_type;

    std::vector<uint8_t> gaia_password_public_key;
  };

  std::vector<Member> GetMembersLocked(SecurityDomainId security_domain) const
      EXCLUSIVE_LOCKS_REQUIRED(lock_);
  bool IsRecoverabilityDegradedLocked(SecurityDomainId security_domain) const
      EXCLUSIVE_LOCKS_REQUIRED(lock_);

  std::unique_ptr<net::test_server::HttpResponse> RouteRequest(
      const GURL& request_url,
      const net::test_server::HttpRequest& http_request);

  std::unique_ptr<net::test_server::HttpResponse>
  HandleJoinSecurityDomainsRequest(
      SecurityDomainId security_domain,
      const net::test_server::HttpRequest& http_request);

  std::unique_ptr<net::test_server::HttpResponse>
  HandleListSecurityDomainMembersRequest(
      const net::test_server::HttpRequest& http_request);

  std::unique_ptr<net::test_server::HttpResponse>
  HandleGetSecurityDomainMemberRequest(const std::string& member_public_key);

  std::unique_ptr<net::test_server::HttpResponse>
  HandleGetSecurityDomainRequest(SecurityDomainId security_domain);

  std::unique_ptr<net::test_server::HttpResponse>
  HandleDownloadGaiaPasswordPublicKeyRequest(
      const net::test_server::HttpRequest& http_request);

  std::unique_ptr<net::test_server::HttpResponse> HandleRotateSharedKeyRequest(
      SecurityDomainId security_domain,
      const net::test_server::HttpRequest& http_request);

  // This class is used on main thread and on EmbeddedTestServer IO thread; data
  // access is protected by `lock_`.
  mutable base::Lock lock_;

  const GURL server_url_;
  State state_ GUARDED_BY(lock_);

  const scoped_refptr<base::ObserverListThreadSafe<Observer>> observers_;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TEST_FAKE_SECURITY_DOMAINS_SERVER_H_
