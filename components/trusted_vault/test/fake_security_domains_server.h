// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TEST_FAKE_SECURITY_DOMAINS_SERVER_H_
#define COMPONENTS_TRUSTED_VAULT_TEST_FAKE_SECURITY_DOMAINS_SERVER_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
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

  // Rotates trusted vault key by adding new shared key for all members in
  // `security_domain`. Returns new trusted vault key.
  std::vector<uint8_t> RotateTrustedVaultKey(
      SecurityDomainId security_domain,
      const std::vector<uint8_t>& last_trusted_vault_key);

  // Resets all server state across all security domains (including the Gaia
  // password key pair and `ReceivedInvalidRequest()`) to the initial state.
  void ResetData();

  // Resets only `security_domain`'s state to an enrolled state derived from
  // `keys` and `last_key_version`, preserving other domains and server-wide
  // state while pruning members that no longer belong to any domain. `keys`
  // must be non-empty and must not consist solely of the constant key.
  void ResetDataToState(SecurityDomainId security_domain,
                        const std::vector<std::vector<uint8_t>>& keys,
                        int last_key_version);

  // Sets a callback evaluated by `IsRecoverabilityDegraded()` against
  // `security_domain`'s current status and members. If unset (or null),
  // recoverability is not degraded. `callback` is invoked while `lock_` is
  // held.
  void SetIsRecoverabilityDegradedCallback(
      SecurityDomainId security_domain,
      IsRecoverabilityDegradedCallback callback);

  // Sets (or clears if null) the Gaia password encryption key pair returned by
  // `GetCurrentGaiaPasswordEncryptionKeyData` and used to unwrap keys during
  // key rotation.
  void SetGaiaPasswordKeyPair(
      std::unique_ptr<SecureBoxKeyPair> gaia_password_key_pair);

  // Returns the number of members registered in `security_domain`.
  size_t GetMemberCount(SecurityDomainId security_domain) const;

  // Returns all members registered in `security_domain`.
  std::vector<Member> GetMembers(SecurityDomainId security_domain) const;

  // Returns all trusted vault keys in `security_domain`, ordered by increasing
  // epoch.
  std::vector<std::vector<uint8_t>> GetAllTrustedVaultKeys(
      SecurityDomainId security_domain) const;

  // Returns whether every member in `security_domain` holds a shared key with a
  // valid proof for `trusted_vault_key`.
  bool AllMembersHaveKey(SecurityDomainId security_domain,
                         const std::vector<uint8_t>& trusted_vault_key) const;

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

    // Maps each member's public key to shared keys that belong to this member.
    std::map<std::string, std::vector<trusted_vault_pb::SharedMemberKey>>
        public_key_to_shared_keys;
    // Maps each member's public key to rotation proofs of its shared keys.
    std::map<std::string, std::vector<trusted_vault_pb::RotationProof>>
        public_key_to_rotation_proofs;

    // Zero epoch is used when there are no members in the security domain, once
    // first member is joined it is initialized to non-zero value. Members still
    // can join with constant key without populating epoch while `status` is not
    // `DomainStatus::kEnrolled`.
    int current_epoch = 0;
    DomainStatus status = DomainStatus::kEmpty;

    // All trusted vault keys ordered by increasing epoch.
    std::vector<std::vector<uint8_t>> trusted_vault_keys;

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

    std::unique_ptr<SecureBoxKeyPair> gaia_password_key_pair;
  };

  std::vector<Member> GetMembersLocked(SecurityDomainId security_domain) const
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
