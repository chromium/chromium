// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_DEVICE_BOUND_SESSIONS_SESSION_SERVICE_IMPL_H_
#define NET_DEVICE_BOUND_SESSIONS_SESSION_SERVICE_IMPL_H_

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/elapsed_timer.h"
#include "components/unexportable_keys/background_task_priority.h"
#include "components/unexportable_keys/service_error.h"
#include "components/unexportable_keys/unexportable_key_id.h"
#include "net/base/net_export.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/site_for_cookies.h"
#include "net/device_bound_sessions/refresh_result.h"
#include "net/device_bound_sessions/registration_fetcher.h"
#include "net/device_bound_sessions/registration_fetcher_param.h"
#include "net/device_bound_sessions/registration_request_param.h"
#include "net/device_bound_sessions/session.h"
#include "net/device_bound_sessions/session_error.h"
#include "net/device_bound_sessions/session_key.h"
#include "net/device_bound_sessions/session_service.h"
#include "net/device_bound_sessions/session_store.h"
#include "net/device_bound_sessions/single_sign_on_key_manager.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "url/origin.h"

namespace net {
class URLRequest;
class URLRequestContext;
class SchemefulSite;
}  // namespace net

namespace unexportable_keys {
class UnexportableKeyService;
}

namespace net::device_bound_sessions {

class RegistrationResult;

struct DeferredURLRequest {
  // A weak pointer to the deferred request. Stored to allow resiliently
  // selecting a new triggering request if the original triggering request is
  // canceled during asynchronous key restoration.
  base::WeakPtr<URLRequest> request;
  base::ElapsedTimer timer;
  SessionService::RefreshCompleteCallback callback;
  bool triggered_refresh = false;
};

class NET_EXPORT SessionServiceImpl : public SessionService {
 public:
  // Result of attempting to start a proactive refresh. This enum only
  // covers reasons we don't start the refresh despite a cookie expiring
  // soon.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(ProactiveRefreshAttempt)
  enum class ProactiveRefreshAttempt {
    kExistingDeferringRefresh = 0,
    kExistingProactiveRefresh = 1,
    kMissingKey = 2,
    kAttempted = 3,
    kPreviousFailedProactiveRefresh = 4,
    // kSigningQuota = 5,  // no longer used
    kBackoff = 6,
    // Attempted, but the session's binding key has to be restored first.
    kAttemptedWithKeyRestore = 7,
    kMaxValue = kAttemptedWithKeyRestore,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:DeviceBoundSessionProactiveRefreshAttempt)

  // Parameters required to initiate a session registration. It's shared by
  // all registration flows (standalone, federated, and SSO).
  struct RegistrationParams {
    SessionService::OnAccessCallback access_callback;
    RegistrationFetcherParam fetcher_param;
    net::IsolationInfo isolation_info;
    net::SiteForCookies site_for_cookies;
    net::NetLogWithSource net_log;
    std::optional<url::Origin> original_request_initiator;
    // Measures end-to-end registration latency for histograms, starting from
    // struct construction, which matches the registration start.
    base::ElapsedTimer timer_since_start;
  };

  SessionServiceImpl(unexportable_keys::UnexportableKeyService& key_service,
                     const URLRequestContext* request_context,
                     SessionStore* store,
                     const std::vector<SchemefulSite>& restricted_sites,
                     CookieAccessCallback has_cookie_access_cb,
                     SelectClientCertificateHandler client_cert_handler);
  ~SessionServiceImpl() override;

  // Loads saved session data from disk if a `SessionStore` object is provided
  // during construction. Otherwise, it is a no-op.
  void LoadSessionsAsync();

  void RegisterBoundSession(
      OnAccessCallback on_access_callback,
      RegistrationFetcherParam fetcher_param,
      const IsolationInfo& isolation_info,
      const net::SiteForCookies& site_for_cookies,
      const NetLogWithSource& net_log,
      const std::optional<url::Origin>& original_request_initiator) override;

  std::optional<DeferralParams> ShouldDefer(
      DbscRequest& request,
      HttpRequestHeaders* extra_headers) override;

  void DeferRequestForRefresh(DbscRequest& request,
                              DeferralParams deferral,
                              RefreshCompleteCallback callback) override;

  void SetChallengeForBoundSession(OnAccessCallback on_access_callback,
                                   DbscRequest& request,
                                   const SessionChallengeParam& param) override;

  void GetAllSessionsAsync(
      base::OnceCallback<void(const std::vector<SessionKey>&)> callback)
      override;
  void GetAllSessionDisplaysAsync(
      base::OnceCallback<void(const std::vector<SessionDisplay>&)> callback)
      override;
  void DeleteSessionAndNotify(
      DeletionReason reason,
      const SessionKey& session_key,
      SessionService::OnAccessCallback per_request_callback) override;
  void DeleteAllSessions(DeletionReason reason,
                         std::optional<base::Time> created_after_time,
                         std::optional<base::Time> created_before_time,
                         OriginAndSiteMatcher origin_and_site_matcher,
                         base::OnceClosure completion_callback) override;
  base::ScopedClosureRunner AddObserver(
      const GURL& url,
      base::RepeatingCallback<void(const SessionAccess&)> callback) override;
  base::CallbackListSubscription AddEventObserver(
      OnEventCallback callback) override;
  const Session* GetSession(const SessionKey& session_key) const override;
  void AddSession(
      const SchemefulSite& site,
      SessionParams params,
      base::span<const uint8_t> wrapped_key,
      base::OnceCallback<void(SessionError::ErrorType)> callback) override;
  const SignedRefreshChallenge* GetLatestSignedRefreshChallenge(
      const SessionKey& session_key) override;
  void SetLatestSignedRefreshChallenge(
      SessionKey session_key,
      SignedRefreshChallenge signed_refresh_challenge) override;
  bool TryConsumeSigningQuota(const SchemefulSite& site,
                              SigningQuotaOperation operation) override;
  void HandleResponseHeaders(DbscRequest& request,
                             HttpResponseHeaders* headers) override;
  bool HandleGenerateKeyHeader(DbscRequest& request,
                               const HttpResponseHeaders& headers,
                               KeyBindingCallback callback) override;
  void SelectClientCertificate(
      const GURL& url,
      scoped_refptr<SSLCertRequestInfo> cert_info,
      SelectClientCertificateCallback callback) override;
  void PrewarmSessionsForUrl(const GURL& url,
                             PrewarmCallback callback) override;

  // The `SessionService` implementation has a const-qualified accessor
  // for sessions. This overload allows for non-const access as well.
  Session* GetSession(const SessionKey& session_key);

 private:
  friend class SessionServiceImplPreProvisionedKeyTest;
  friend class SessionServiceImplWithStoreTest;

  enum class RefreshTrigger {
    // Refresh due to a request missing a bound cookie.
    kMissingCookie,
    // Proactive refresh due to a soon-to-expire bound cookie.
    kProactive,
  };

  // The refresh outcome and earliest next refresh time for a single session
  // evaluated during `PrewarmSessionsForUrl`.
  struct PrewarmResult {
    RefreshResult result = RefreshResult::kRefreshed;
    base::Time earliest_next_refresh_time = base::Time::Max();
  };

  // State tracking an in-flight proactive refresh for a session, including
  // callbacks waiting for it to finish and a timer for metrics.
  struct ProactiveRefresh {
    std::vector<base::OnceCallback<void(PrewarmResult)>> completion_callbacks;
    base::ElapsedTimer timer;
    // The fetcher performing the refresh, which `DeferRequestForRefresh()`
    // raises to user-blocking priority when a deferred request joins while the
    // fetch is in flight. Null until the fetcher is created (which may wait for
    // the session key to be restored) and after it is destroyed.
    base::WeakPtr<RegistrationFetcher> fetcher;
    // Whether a deferred request joined this refresh instead of starting its
    // own. Requests deferred later for the same session wait on it too.
    bool joined_by_deferred_request = false;
  };

  // Parameters required to initiate a session refresh. Encapsulates trigger
  // cause, isolation context, site for cookies, priority, and net logging.
  struct RefreshParams {
    RefreshTrigger trigger = RefreshTrigger::kProactive;
    net::IsolationInfo isolation_info;
    net::SiteForCookies site_for_cookies;
    std::optional<url::Origin> initiator;
    unexportable_keys::BackgroundTaskPriority priority =
        unexportable_keys::BackgroundTaskPriority::kBestEffort;
    SessionService::OnAccessCallback access_callback;
    net::NetLogWithSource net_log;
    // Measures end-to-end refresh latency for histograms, starting from struct
    // construction, which matches the refresh start.
    base::ElapsedTimer timer_since_start;
  };

  // Per-site signing quota usage.
  // TODO(crbug.com/576136417): Move signing quota tracking into a helper
  // class.
  struct SiteSigningQuota {
    // One timestamp per unit charged, so an attested registration adds 3.
    std::vector<base::Time> signing_times;
    // Whether a refusal was recorded since a signing last aged out of the
    // quota window, so that only the first refusal of an out-of-quota episode
    // is recorded.
    bool refusal_recorded = false;
  };

  // The key is the site (eTLD+1) of the session's origin and the
  // session id.
  // NOTE: This map needs to be ordered, and thus is not a hash map.
  using SessionsMap = std::map<SessionKey, std::unique_ptr<Session>>;
  using DeferredRequestsMap =
      absl::flat_hash_map<SessionKey,
                          absl::InlinedVector<DeferredURLRequest, 1>>;
  using ProactiveRefreshMap = absl::flat_hash_map<SessionKey, ProactiveRefresh>;
  using LatestSignedRefreshChallengesMap =
      absl::flat_hash_map<SessionKey, SignedRefreshChallenge>;

  struct Observer {
    GURL url;
    base::RepeatingCallback<void(const SessionAccess&)> callback;
  };

  using ObserverSet = absl::flat_hash_set<std::unique_ptr<Observer>>;

  using FetchStarter = base::OnceCallback<void(
      RegistrationFetcher*,
      RegistrationRequestParam,
      RegistrationFetcher::RegistrationCompleteCallback)>;

  // The type of registration for a bound session.
  // LINT.IfChange(RegistrationType)
  enum class RegistrationType {
    kStandalone = 0,
    kFederated = 1,
    kSingleSignOn = 2,
    kMaxValue = kSingleSignOn,
  };

  template <typename Sink>
  friend void AbslStringify(Sink& sink, RegistrationType type) {
    switch (type) {
      case RegistrationType::kStandalone:
        sink.Append("Standalone");
        return;
      case RegistrationType::kFederated:
        sink.Append("Federated");
        return;
      case RegistrationType::kSingleSignOn:
        sink.Append("SingleSignOn");
        return;
    }
  }
  // LINT.ThenChange(//tools/metrics/histograms/metadata/net/histograms.xml:RegistrationType)

  void OnLoadSessionsComplete(SessionsMap sessions);

  void OnRegistrationComplete(OnAccessCallback on_access_callback,
                              GURL endpoint,
                              RegistrationType registration_type,
                              base::ElapsedTimer timer,
                              RegistrationFetcher* fetcher,
                              RegistrationResult registration_result);
  void OnRefreshRequestCompletion(RefreshTrigger trigger,
                                  OnAccessCallback on_access_callback,
                                  SessionKey session_key,
                                  base::ElapsedTimer timer,
                                  RegistrationFetcher* fetcher,
                                  RegistrationResult registration_result);

  void StartGarbageCollection();
  void OnGetAllKeysForGarbageCollection(
      unexportable_keys::ServiceErrorOr<
          std::vector<unexportable_keys::UnexportableSigningKeyId>>
          all_key_ids_or_error);
  void DoGarbageCollection(
      std::vector<unexportable_keys::UnexportableSigningKeyId> all_key_ids);

  void AddSessionAndNotify(const SchemefulSite& site,
                           std::unique_ptr<Session> session,
                           SessionService::OnAccessCallback on_access_callback,
                           SessionStore::SaveSessionMode mode =
                               SessionStore::SaveSessionMode::kNewSession);

  // Continue or restart all deferred requests and complete any proactive
  // refresh requests waiting for the session, removing the session key from
  // both maps.
  void UnblockWaitingRequests(
      const SessionKey& session_key,
      RefreshResult result,
      std::optional<net::device_bound_sessions::SessionError> fetch_error =
          std::nullopt,
      std::optional<SessionDisplay> new_session_display = std::nullopt,
      std::optional<bool> is_proactive_refresh_candidate = std::nullopt,
      std::optional<base::TimeDelta> minimum_proactive_refresh_threshold =
          std::nullopt);

  // Get all the unexpired sessions for a given site. This also removes
  // expired sessions for the site and extends the TTL of used sessions.
  std::ranges::subrange<SessionsMap::iterator> GetSessionsForSite(
      const SchemefulSite& site);

  // Deletes a session that was already extracted from
  // `unpartitioned_sessions_`. It also clears the session from
  // `session_store_`, unblocks the requests waiting on the session with
  // `RefreshResult::kFatalError`, and notifies any observers (including
  // `per_request_callback`) about the termination. If set, `fetch_error` is
  // reported in the refresh event for the unblocked requests.
  //
  // Callers must extract the node before calling this, because unblocking
  // deferred requests can synchronously re-enter this class and modify
  // `unpartitioned_sessions_`.
  void DeleteSessionAndNotifyInternal(
      DeletionReason reason,
      SessionsMap::node_type node,
      SessionService::OnAccessCallback per_request_callback,
      std::optional<SessionError> fetch_error = std::nullopt);

  // If the session identified by `session_key` exists, extracts it from
  // `unpartitioned_sessions_` and deletes it with the overload above. Unlike
  // `DeleteSessionAndNotify()`, this doesn't wait for sessions to load.
  void DeleteSessionAndNotifyInternal(
      DeletionReason reason,
      const SessionKey& session_key,
      SessionService::OnAccessCallback per_request_callback,
      std::optional<SessionError> fetch_error = std::nullopt);

  // Notify all observers about an access to a session. Will update
  // `per_request_callback` unconditionally, and any observers in
  // `observers_` which have a URL in the scope of `session`.
  void NotifySessionAccess(
      SessionService::OnAccessCallback per_request_callback,
      SessionAccess::AccessType access_type,
      const SessionKey& session_key,
      const Session& session);

  // Remove an observer by site and pointer.
  void RemoveObserver(net::SchemefulSite site, Observer* observer);

  // Helper function encapsulating the processing of registration
  SessionError::ErrorType OnRegistrationCompleteInternal(
      OnAccessCallback on_access_callback,
      RegistrationFetcher* fetcher,
      RegistrationResult result,
      SchemefulSite site);

  // Helper function encapsulating the processing of refresh
  SessionError::ErrorType OnRefreshRequestCompletionInternal(
      OnAccessCallback on_access_callback,
      const SessionKey& session_key,
      RegistrationFetcher* fetcher,
      RegistrationResult result);

  // Restores the binding key for `session_key` at `priority` (never below
  // `kUserVisible`). If the session under `session_key` still awaits its key,
  // sets the restored key on it, or deletes it on a persistent unwrap error
  // (notifying `on_access_callback` and unblocking waiting requests). Always
  // invokes `callback` with the restored key if the session now holds it, or
  // `std::nullopt` otherwise (leaving `callback` to unblock any remaining
  // waiting requests).
  void RestoreSessionKey(
      const SessionKey& session_key,
      OnAccessCallback on_access_callback,
      unexportable_keys::BackgroundTaskPriority priority,
      base::OnceCallback<
          void(std::optional<unexportable_keys::UnexportableSigningKeyId>)>
          callback);

  // Callback for `RestoreSessionKey()` after unwrapping a session binding key.
  // Updates the session and invokes `callback` as documented on
  // `RestoreSessionKey()`.
  void OnSessionKeyRestored(
      const SessionKey& session_key,
      OnAccessCallback on_access_callback,
      base::OnceCallback<void(
          std::optional<unexportable_keys::UnexportableSigningKeyId>)> callback,
      Session::KeyIdOrError key_id_or_error);

  // Helper function for starting a refresh.
  void StartSessionRefresh(const SessionKey& session_key, RefreshParams params);

  // Continues the refresh started by `StartSessionRefresh` after restoring the
  // session key. If the key wasn't restored, unblocks the requests waiting on
  // the refresh instead, unless deleting the session already did.
  void OnSessionKeyRestoredForRefresh(
      RefreshParams params,
      const SessionKey& session_key,
      std::optional<unexportable_keys::UnexportableSigningKeyId> key_id);

  // Hands the restored session binding key to `fetcher`, which started its
  // refresh before the key was available. If the key wasn't restored, drops
  // `fetcher` and unblocks the requests waiting on the refresh, unless deleting
  // the session already did.
  void OnSessionKeyRestoredForPendingRefresh(
      const SessionKey& session_key,
      base::WeakPtr<RegistrationFetcher> fetcher,
      std::optional<unexportable_keys::UnexportableSigningKeyId> key_id);

  // Continues `HandleGenerateKeyHeader()` after the store restored the
  // attestation key (AIK) of the IdP session `idp_session_key`. Writes the AIK
  // back to the session (even if the in-flight request was already cancelled
  // or cleared) and passes the AIK or an error to `deliver_aik`:
  // 1. The session was deleted: `kSigningKeyGenerationError`.
  // 2. The restore failed: `kFailedToUnwrapKey`. A restore that failed for
  //    good also clears the AIK of a session that still waits for it, so that
  //    later requests don't try again.
  // 3. The session neither waits for the restored AIK nor holds it (for
  //    example, a new registration replaced it): `kSigningKeyGenerationError`.
  void OnAttestationKeyRestoredForGenerateKey(
      const SessionKey& idp_session_key,
      SingleSignOnKeyManager::AttestationKeyCallback deliver_aik,
      unexportable_keys::ServiceErrorOr<
          unexportable_keys::UnexportableAttestationKeyId> restored_aik);

  // Creates and starts the refresh fetcher. If `key_id` is std::nullopt, the
  // session binding key is still being restored and must be passed to the
  // returned fetcher once available. Returns null if no fetcher was started or
  // if it has already finished.
  base::WeakPtr<RegistrationFetcher> RefreshSessionInternal(
      RefreshParams params,
      const SessionKey& session_key,
      std::optional<unexportable_keys::UnexportableSigningKeyId> key_id);

  // Add a header to `request` indicating which sessions should have
  // applied, but did not due to error conditions.
  void AddDebugHeader(const DbscRequest& request);

  // Removes `fetcher` from the set of active fetchers. If `fetcher` is
  // null, does nothing.
  void RemoveFetcher(RegistrationFetcher* fetcher);

  // Asynchronously get the federated provider session specified by
  // `provider_params`, if allowed.
  void GetFederatedProviderSessionIfValid(
      ProviderRegistrationParams provider_params,
      OnAccessCallback on_access_callback,
      base::OnceCallback<void(SessionErrorOr<Session*>)> callback);

  // Helper for getting the federated provider session. Checks that the
  // key thumbprints maps and runs `callback` with the resulting
  // provider session or an error on mismatch.
  void CheckFederatedProviderKey(
      SessionKey provider_session_key,
      std::string provider_key_thumbprint,
      base::OnceCallback<void(SessionErrorOr<Session*>)> callback,
      std::optional<unexportable_keys::UnexportableSigningKeyId> provider_key);

  void OnAddSessionKeyRestored(
      const SchemefulSite& site,
      SessionParams params,
      base::OnceCallback<void(SessionError::ErrorType)> callback,
      unexportable_keys::ServiceErrorOr<
          unexportable_keys::UnexportableSigningKeyId> key_or_error);

  base::expected<std::unique_ptr<Session>, SessionError::ErrorType>
  CreateSessionFromUnexportableKey(
      SessionParams params,
      unexportable_keys::ServiceErrorOr<
          unexportable_keys::UnexportableSigningKeyId> key_or_error);

  // If `minimum_cookie_lifetime` is small enough and there are no
  // pending refreshes for `session_key`, start a proactive refresh.
  void MaybeStartProactiveRefresh(
      SessionService::OnAccessCallback per_request_callback,
      DbscRequest& request,
      const SessionKey& session_key,
      base::TimeDelta minimum_cookie_lifetime);

  // Continuation of `PrewarmSessionsForUrl` after retrieving cookies from the
  // cookie store. Checks each matching session's cookie lifetimes and starts
  // proactive refreshes for any soon-to-expire sessions.
  void OnGetCookiesForPrewarm(const GURL& url,
                              std::vector<SessionKey> matching_sessions,
                              PrewarmCallback callback,
                              const CookieAccessResultList& cookies,
                              const CookieAccessResultList& excluded_cookies);

  // Completes in-flight proactive refresh requests for `session_key`. If the
  // refresh succeeded, fetches cookies to determine
  // `earliest_next_refresh_time` before invoking `callbacks`.
  void CompleteProactiveRefresh(
      const SessionKey& session_key,
      RefreshResult result,
      std::vector<base::OnceCallback<void(PrewarmResult)>> callbacks);

  // Continuation of `UnblockWaitingRequests` for proactive refresh requests
  // after retrieving cookies from the cookie store. Computes
  // `earliest_next_refresh_time` and invokes waiting callbacks.
  void OnGetCookiesAfterProactiveRefresh(
      const SessionKey& session_key,
      std::vector<base::OnceCallback<void(PrewarmResult)>> callbacks,
      RefreshResult refresh_result,
      const CookieAccessResultList& cookies,
      const CookieAccessResultList& excluded_cookies);

  // Barrier callback invoked once all sessions matching a prewarm request have
  // completed their evaluation and any needed proactive refreshes.
  void OnAllPrewarmSessionsDone(PrewarmCallback callback,
                                std::vector<PrewarmResult> session_results);

  void StartRegistration(RegistrationParams registration_params,
                         RegistrationType registration_type,
                         FetchStarter fetch_starter);

  void RegisterStandaloneBoundSession(RegistrationParams registration_params);

  void RegisterSingleSignOnBoundSession(
      RegistrationParams registration_params,
      unexportable_keys::UnexportableSigningKeyId pre_provisioned_key);

  // Ends the reservation of `pre_provisioned_key` once the SSO registration
  // fetch completes, then runs `callback`. A new session consumes the key, so
  // no other registration can use it. A failed registration releases the key,
  // so that the RP can retry. If the fetch returned a session but the key was
  // cleared in the meantime, the registration fails with
  // `kPreProvisionedKeyDeletedDuringRegistration`.
  void OnSingleSignOnFetchComplete(
      unexportable_keys::UnexportableSigningKeyId pre_provisioned_key,
      RegistrationFetcher::RegistrationCompleteCallback callback,
      RegistrationFetcher* fetcher,
      RegistrationResult registration_result);

  void RegisterFederatedBoundSession(
      RegistrationParams registration_params,
      SessionErrorOr<Session*> federated_provider_session);

  ChallengeResult SetChallengeForBoundSessionInternal(
      OnAccessCallback on_access_callback,
      DbscRequest& request,
      const SessionChallengeParam& param);

  // Helper to notify event listeners about an event only if they exist.
  void NotifyIfEventCallbackListeners(
      base::FunctionRef<SessionEvent()> event_creator);

  // Returns whether `operation` currently fits in `site`'s signing quota,
  // without consuming anything. Always true when the quota is disabled.
  bool HasSigningQuota(const SchemefulSite& site,
                       SigningQuotaOperation operation);

  // Prunes expired or future signing timestamps for `site` (erasing its map
  // entry if empty) and returns the remaining active signing count. Pruning
  // any timestamp ends `site`'s out-of-quota episode.
  size_t PruneAndGetSigningCount(const SchemefulSite& site);

  // Whether we are waiting on the initial load of saved sessions to
  // complete.
  bool pending_initialization_ = false;
  // Functions to call once initialization completes.
  std::vector<base::OnceClosure> queued_operations_;
  // Number of requests deferred due to pending initialization.
  size_t requests_before_initialization_ = 0;

  const raw_ref<unexportable_keys::UnexportableKeyService> key_service_;
  raw_ptr<const URLRequestContext> context_;
  raw_ptr<SessionStore> session_store_ = nullptr;
  // List of sites that are restricted from starting Device Bound
  // Session Credential sessions unless
  // `kDeviceBoundSessionRestrictedSites` is enabled.
  std::vector<SchemefulSite> restricted_sites_;
  const SelectClientCertificateHandler client_cert_handler_;

  // When true, the signing quota is not enforced. Set in the constructor from
  // the `RefreshQuota` feature param (`kDeviceBoundSessionsSigningQuota`).
  bool ignore_signing_quota_ = false;

  // Deferred requests are stored by session key.
  DeferredRequestsMap deferred_requests_;

  // Proactive refresh requests, stored by session key.
  ProactiveRefreshMap proactive_requests_;

  // Storage is similar to how CookieMonster stores its cookies.
  SessionsMap unpartitioned_sessions_;

  // All observers of sessions.
  absl::flat_hash_map<net::SchemefulSite, ObserverSet> observers_by_site_;

  // Observers for DBSC events. Used by DevTools and by the renderer-facing
  // RestrictedDeviceBoundSessionManager.
  base::RepeatingCallbackList<void(const SessionEvent&)> event_callbacks_;

  // Per-site record of the most recent refresh result. This is used
  // for histograms.
  absl::flat_hash_map<net::SchemefulSite, SessionError> refresh_last_result_;

  // Per-site session signing quota. In order to be robust across
  // session parameter changes, we enforce signing quota for a site.
  // This is updated whenever a site triggers signing.
  //
  // NOTE: We use `base::Time` instead of `base::TimeTicks` because
  // `base::TimeTicks` pauses during system sleep on macOS
  // (crbug.com/489704854), which would prevent the quota from decaying
  // overnight.
  absl::flat_hash_map<net::SchemefulSite, SiteSigningQuota> signing_quota_;

  // The latest signed refresh challenge per session. An entry is only added
  // while its session is in `unpartitioned_sessions_` and has the entry's
  // audience URL. It's removed when the session is deleted or replaced, or when
  // a refresh gives it a refresh URL with another audience URL.
  LatestSignedRefreshChallengesMap latest_signed_refresh_challenges_;

  // Holds all currently live registration fetchers.
  absl::flat_hash_set<std::unique_ptr<RegistrationFetcher>>
      registration_fetchers_;

  // Holds the pre-provisioned keys for DBSC-SSO registrations.
  SingleSignOnKeyManager sso_key_manager_;

  base::WeakPtrFactory<SessionServiceImpl> weak_factory_{this};
};

}  // namespace net::device_bound_sessions

#endif  // NET_DEVICE_BOUND_SESSIONS_SESSION_SERVICE_IMPL_H_
