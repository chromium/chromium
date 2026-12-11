// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_DEVICE_BOUND_SESSIONS_SINGLE_SIGN_ON_KEY_MANAGER_H_
#define NET_DEVICE_BOUND_SESSIONS_SINGLE_SIGN_ON_KEY_MANAGER_H_

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/transparent_hash.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/unexportable_keys/unexportable_key_id.h"
#include "net/base/net_export.h"
#include "net/device_bound_sessions/generate_key_param.h"
#include "net/device_bound_sessions/session_error.h"
#include "net/device_bound_sessions/session_service.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "url/origin.h"

namespace unexportable_keys {
class UnexportableKeyService;
}  // namespace unexportable_keys

namespace net::device_bound_sessions {

struct SessionKey;

// Client-side storage of Identity Provider pre-provisioned keys for DBSC-SSO,
// handed to Relying Party registrations, and generation of Relying Party keys
// on Secure-Session-GenerateKey certified with the IdP's attestation key (AIK).
class NET_EXPORT SingleSignOnKeyManager {
 public:
  // Callback used to deliver the IdP session's attestation key (AIK), or an
  // error if obtaining it failed, to an in-flight `GenerateKey()` request.
  using AttestationKeyCallback = base::OnceCallback<void(
      SessionErrorOr<unexportable_keys::UnexportableAttestationKeyId>)>;

  // Unclaimed pre-provisioned keys are lazily pruned and deleted once they are
  // at least this old. The DBSC-SSO explainer sets no lifetime for unclaimed
  // keys, so this bound is Chrome's choice.
  static constexpr base::TimeDelta kPreProvisionedKeyTtl = base::Minutes(30);

  // `key_service` must outlive `this`.
  explicit SingleSignOnKeyManager(
      unexportable_keys::UnexportableKeyService& key_service,
      SessionService::CookieAccessCallback has_cookie_access_cb);
  // Deletes the pre-provisioned keys that are still stored, i.e. were never
  // consumed, from the key service.
  ~SingleSignOnKeyManager();

  SingleSignOnKeyManager(const SingleSignOnKeyManager&) = delete;
  SingleSignOnKeyManager& operator=(const SingleSignOnKeyManager&) = delete;
  SingleSignOnKeyManager(SingleSignOnKeyManager&&) = delete;
  SingleSignOnKeyManager& operator=(SingleSignOnKeyManager&&) = delete;

  // Returns whether a Secure-Session-GenerateKey request may start. The IdP at
  // `provider_origin` needs access to its cookies on `rp_origin`.
  bool CanGenerateKey(const url::Origin& provider_origin,
                      const url::Origin& rp_origin) const;

  // Starts generating an RP signing key and returns a callback through which
  // the caller delivers the IdP's AIK (or an error). Once both the RP key and
  // the AIK are available, certifies the RP key with the AIK and stores it as
  // a pre-provisioned key. Call only after `CanGenerateKey()` returned true.
  //
  // Dropping the returned callback without running it fails the request with
  // `kSigningKeyGenerationError`. Keeping it alive without running it leaves
  // the request (and any generated RP key) pending until keygen fails, `this`
  // is destroyed, the RP's or IdP's site data is cleared, the IdP session is
  // deleted (`StopGenerateKeyRequests()`), or keygen finishes after
  // cancellation. Running the returned callback after the request has finished
  // or `this` has been destroyed is a no-op. If the AIK is already available,
  // run the returned callback right away.
  //
  // `callback` receives the serialized binding statement or an error, and
  // never runs before `GenerateKey()` returns (or synchronously from the
  // returned callback). If `this` is destroyed before the request finishes,
  // `callback` is dropped. If `callback` is cancelled, the request stops once
  // keygen is done (at keygen completion, a later AIK delivery, or certify
  // completion) and deletes its key instead of storing it. Cancellation is
  // detected via `callback.IsCancelled()`, so bind `callback` to a `WeakPtr`
  // and don't wrap it in another callback.
  [[nodiscard]] AttestationKeyCallback GenerateKey(
      GenerateKeyParam param,
      url::Origin provider_origin,
      SessionService::KeyBindingCallback callback);

  // Adds a pre-provisioned key to the in-memory store, pruning expired keys
  // first.
  //
  // `provider_key` must be the JWK thumbprint of the key, computed by the
  // browser, never a value supplied by the Identity Provider. Keys are unique
  // per (`rp_origin`, `provider_key`) across Identity Providers, so an
  // IdP-chosen `provider_key` would let one IdP squat another IdP's key name
  // for the same Relying Party.
  //
  // Returns true if the key was successfully added, false otherwise.
  //
  // A key insertion can fail if:
  // - the Identity Provider site does not have access to its cookies from a
  //   third-party context;
  // - the key already exists (same `rp_origin` and `provider_key`).
  bool AddPreProvisionedKey(const url::Origin& rp_origin,
                            std::string_view provider_key,
                            const url::Origin& provider_origin,
                            unexportable_keys::UnexportableSigningKeyId key_id);

  // Finds the pre-provisioned key named `provider_key` that was generated for
  // `rp_origin`, pruning expired keys first, and reserves it for an SSO
  // registration that is about to start. The cookie access check uses the IdP
  // that generated the key. Fails with `kPreProvisionedKeyInUse` if another
  // registration holds the key, so that keys are single-use, as
  // https://github.com/WICG/dbsc-sso/pull/30 proposes for the explainer. A
  // reservation ends with `ConsumePreProvisionedKey()` or
  // `ReleasePreProvisionedKey()`.
  //
  // TODO(crbug.com/576136417): Link the explainer section instead once that
  // pull request has landed.
  SessionErrorOr<unexportable_keys::UnexportableSigningKeyId>
  ReservePreProvisionedKey(std::string_view provider_key,
                           const url::Origin& rp_origin);

  // Ends the reservation of the key with `key_id` without consuming it, so
  // that a later registration can use the key. Called when an SSO
  // registration fails. `key_id` must be reserved.
  void ReleasePreProvisionedKey(
      unexportable_keys::UnexportableSigningKeyId key_id);

  // Removes the pre-provisioned key with `key_id` and ends its reservation, if
  // any, whether or not the key is still stored. Unlike
  // `ReleasePreProvisionedKey()`, this does not require `key_id` to be
  // reserved. Called when an SSO registration completes, before the new
  // session is added. Expiry is checked when keys are stored or looked up, not
  // here, so a key that is still stored can be consumed even if its age has
  // passed `kPreProvisionedKeyTtl`. Returns false if the key is no longer
  // stored, e.g. because another lookup/store pruned it after expiry or the
  // RP's or IdP's site data was cleared while the registration was in flight.
  // Unlike `ClearPreProvisionedKeys()` and the destructor, this does not
  // delete the key from the key service, because the new session takes
  // ownership of it.
  [[nodiscard]] bool ConsumePreProvisionedKey(
      unexportable_keys::UnexportableSigningKeyId key_id);

  // Clears pre-provisioned keys whose RP origin or generating IdP origin
  // matches `matcher`, and stops matching in-flight `GenerateKey()` requests.
  // If `matcher` is null, clears all keys and stops all requests. Cleared keys
  // are also deleted from the key service. Stopped requests fail and delete
  // their key. Their callbacks still run asynchronously.
  void ClearPreProvisionedKeys(
      const SessionService::OriginAndSiteMatcher& matcher);

  // Stops the in-flight `GenerateKey()` requests of the IdP session
  // `idp_session_key`. Call when that session is deleted, so no binding
  // statement certified with its AIK is handed out afterwards. The requests
  // fail and delete their key. Their callbacks still run asynchronously.
  void StopGenerateKeyRequests(const SessionKey& idp_session_key);

  // Finds a pre-provisioned key like `ReservePreProvisionedKey()`, but neither
  // checks for nor creates a reservation.
  SessionErrorOr<unexportable_keys::UnexportableSigningKeyId>
  FindPreProvisionedKeyForTesting(std::string_view provider_key,
                                  const url::Origin& rp_origin) {
    return FindPreProvisionedKey(provider_key, rp_origin);
  }
  // Returns whether any pre-provisioned key is stored.
  bool HasPreProvisionedKeysForTesting() const {
    return !pre_provisioned_keys_.empty();
  }
  // Returns whether a `GenerateKey()` request is still in flight.
  bool HasGenerateKeyRequestsForTesting() const {
    return !generate_key_requests_.empty();
  }

 private:
  class GenerateKeyRequest;
  struct GeneratedKey;

  struct KeyMetadata {
    url::Origin provider_origin;
    unexportable_keys::UnexportableSigningKeyId key_id;
    // Wall-clock time when the key was stored. Uses `base::Time` rather than
    // `base::TimeTicks` because `base::TimeTicks` pauses during system sleep on
    // macOS (crbug.com/489704854).
    base::Time stored_at;
  };
  // An RP origin and the JWK thumbprint of a provider key.
  using RpAndProviderKey = std::pair<url::Origin, std::string>;
  // Non-owning `RpAndProviderKey` for lookups and `try_emplace()`, so the
  // origin and thumbprint are only copied when a key is added. Holds a
  // reference, so only build it from an origin that outlives the expression.
  using RpAndProviderKeyView = std::pair<const url::Origin&, std::string_view>;

  // Removes keys whose age has reached `kPreProvisionedKeyTtl` (or whose
  // timestamp is in the future after a clock adjustment) and deletes them from
  // the key service. Called when keys are stored or looked up, not when
  // consumed.
  void PruneExpiredKeys();

  // Finds the pre-provisioned key named `provider_key` that was generated for
  // `rp_origin`, pruning expired keys first. The cookie access check uses the
  // IdP that generated the key. Private so that registrations can only get a
  // key by reserving it.
  SessionErrorOr<unexportable_keys::UnexportableSigningKeyId>
  FindPreProvisionedKey(std::string_view provider_key,
                        const url::Origin& rp_origin);

  // Destroys `request` and passes `result` to its callback. The callback may
  // destroy `this`, so callers must return right after.
  void CompleteRequest(GenerateKeyRequest* request,
                       SessionErrorOr<std::string> result);

  // Called once `request` has finished. Stores the generated key unless the
  // request's callback was cancelled, `request` was stopped or
  // `AddPreProvisionedKey()` rejects it. Destroys `request` and passes the
  // binding statement or an error to the request's callback.
  void OnGenerateKeyDone(GenerateKeyRequest* request,
                         SessionErrorOr<GeneratedKey> result);

  const raw_ref<unexportable_keys::UnexportableKeyService> key_service_;
  SessionService::CookieAccessCallback has_cookie_access_cb_;
  // Pre-provisioned keys by RP origin and the provider key's JWK thumbprint.
  absl::flat_hash_map<RpAndProviderKey,
                      KeyMetadata,
                      base::TransparentHashAs<RpAndProviderKeyView>,
                      base::TransparentEqualAs<RpAndProviderKeyView>>
      pre_provisioned_keys_;
  // Ids of pre-provisioned keys that an in-flight SSO registration holds. An id
  // stays here until its registration ends, even if the key is cleared or
  // pruned first.
  absl::flat_hash_set<unexportable_keys::UnexportableSigningKeyId>
      reserved_key_ids_;
  // In-flight `GenerateKey()` requests. Destroying `this` cancels them.
  absl::flat_hash_set<std::unique_ptr<GenerateKeyRequest>>
      generate_key_requests_;
};

}  // namespace net::device_bound_sessions

#endif  // NET_DEVICE_BOUND_SESSIONS_SINGLE_SIGN_ON_KEY_MANAGER_H_
