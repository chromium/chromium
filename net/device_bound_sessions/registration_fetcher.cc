// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/device_bound_sessions/registration_fetcher.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/strings/string_split.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/types/optional_util.h"
#include "components/unexportable_keys/background_task_priority.h"
#include "components/unexportable_keys/service_error.h"
#include "components/unexportable_keys/unexportable_key_id.h"
#include "components/unexportable_keys/unexportable_key_service.h"
#include "crypto/sign.h"
#include "crypto/unexportable_key.h"
#include "net/base/features.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/base/request_priority.h"
#include "net/base/schemeful_site.h"
#include "net/base/url_util.h"
#include "net/device_bound_sessions/registration_request_param.h"
#include "net/device_bound_sessions/session.h"
#include "net/device_bound_sessions/session_binding_utils.h"
#include "net/device_bound_sessions/session_challenge_param.h"
#include "net/device_bound_sessions/session_error.h"
#include "net/device_bound_sessions/session_json_utils.h"
#include "net/device_bound_sessions/session_key.h"
#include "net/device_bound_sessions/session_params.h"
#include "net/device_bound_sessions/session_service.h"
#include "net/device_bound_sessions/url_fetcher.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "net/log/net_log_event_type.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "net/url_request/url_request_context.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "url/origin.h"

namespace net::device_bound_sessions {

BASE_FEATURE(kDeviceBoundSessionsRequireSameSiteRefresh,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsCheckSubdomainOnRefresh,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsRequireSameSiteRegistration,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsIgnoreUrlCredentials,
             base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

constexpr char kSessionIdHeaderName[] = "Sec-Secure-Session-Id";
constexpr char kJwtSessionHeaderName[] = "Secure-Session-Response";

constexpr base::TimeDelta kInteractiveFetchTimeout = base::Seconds(20);
constexpr base::TimeDelta kBackgroundFetchTimeout = base::Seconds(30);

// Whether a federated registration request got redirected and, if so, where
// the first redirect points to relative to the registration endpoint. These
// values are persisted to logs. Entries should not be renumbered and numeric
// values should never be reused.
// LINT.IfChange(FederatedRegistrationRedirect)
enum class FederatedRegistrationRedirect {
  kNoRedirect = 0,
  kSameOrigin = 1,
  kCrossOrigin = 2,
  kMaxValue = kCrossOrigin,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:DeviceBoundSessionFederatedRegistrationRedirect)

void RecordHttpResponseOrErrorCode(std::string_view metric_name,
                                   int net_error,
                                   int http_response_code) {
  // No need to special-case `net::ERR_HTTP_RESPONSE_CODE_FAILURE` to return
  // the HTTP response code, because `UrlRequest` does not use that net error.
  base::UmaHistogramSparse(
      metric_name, net_error == net::OK ? http_response_code : net_error);
}

void RecordNetworkResultMetrics(bool is_for_refresh,
                                size_t attempts_made,
                                int net_error,
                                int http_response_code) {
  std::string_view histogram_name =
      is_for_refresh ? "Net.DeviceBoundSessions.Refresh.Network.Result"
                     : "Net.DeviceBoundSessions.Registration.Network.Result";
  RecordHttpResponseOrErrorCode(histogram_name, net_error, http_response_code);
  if (is_for_refresh) {
    std::string_view attempt_histogram =
        (attempts_made == 1)
            ? "Net.DeviceBoundSessions.Refresh.Network.Result.FirstAttempt"
            : "Net.DeviceBoundSessions.Refresh.Network.Result.SecondAttempt";
    RecordHttpResponseOrErrorCode(attempt_histogram, net_error,
                                  http_response_code);
  }
}

// Invokes `callback` with `result`, mapping any transient errors to
// `kTransientSigningError` and persistent errors to `persistent_error`.
void RunSessionCallback(
    base::OnceCallback<
        void(SessionErrorOr<RegistrationFetcher::RegistrationToken>)> callback,
    SessionError::ErrorType persistent_error,
    unexportable_keys::ServiceErrorOr<RegistrationFetcher::RegistrationToken>
        result) {
  std::move(callback).Run(result.transform_error(
      [persistent_error](unexportable_keys::ServiceError error) {
        return unexportable_keys::IsPersistentError(error)
                   ? persistent_error
                   : SessionError::kTransientSigningError;
      }));
}

// Holds the signature algorithm and SubjectPublicKeyInfo (SPKI) bytes of an
// unexportable key.
struct KeyInfo {
  crypto::sign::SignatureKind algorithm;
  std::vector<uint8_t> pubkey;
};

// Retrieves the signature algorithm and SubjectPublicKeyInfo (SPKI) for
// `key_id` from `key_service`.
unexportable_keys::ServiceErrorOr<KeyInfo> GetKeyInfo(
    unexportable_keys::UnexportableKeyService& key_service,
    unexportable_keys::UnexportableSigningKeyId key_id) {
  KeyInfo info;
  ASSIGN_OR_RETURN(info.algorithm, key_service.GetAlgorithm(key_id));
  ASSIGN_OR_RETURN(info.pubkey, key_service.GetSubjectPublicKeyInfo(key_id));
  return info;
}

// Creates the unsigned JWT header and payload for either session registration
// or refresh.
unexportable_keys::ServiceErrorOr<std::string> CreateInnerHeaderAndPayload(
    bool is_for_refresh,
    unexportable_keys::UnexportableKeyService& unexportable_key_service,
    unexportable_keys::UnexportableSigningKeyId key_id,
    const GURL& destination_url,
    std::optional<std::string> challenge,
    std::optional<std::string> authorization) {
  ASSIGN_OR_RETURN(KeyInfo key_info,
                   GetKeyInfo(unexportable_key_service, key_id));
  return base::OptionalToExpected(
      is_for_refresh
          ? CreateKeyRefreshHeaderAndPayload(
                std::move(challenge), key_info.algorithm, destination_url)
          : CreateKeyRegistrationHeaderAndPayload(
                std::move(challenge), key_info.algorithm, key_info.pubkey,
                destination_url, std::move(authorization)),
      unexportable_keys::ServiceError::kCryptoApiFailed);
}

// Appends the signature resulting from key signing to `header_and_payload`
// using key info from `key_service`.
unexportable_keys::ServiceErrorOr<std::string> AppendSignature(
    unexportable_keys::UnexportableKeyService& key_service,
    unexportable_keys::UnexportableSigningKeyId key_id,
    std::string_view header_and_payload,
    unexportable_keys::ServiceErrorOr<std::vector<uint8_t>> sign_result) {
  ASSIGN_OR_RETURN(std::vector<uint8_t> signature, std::move(sign_result));
  ASSIGN_OR_RETURN(KeyInfo key_info, GetKeyInfo(key_service, key_id));
  return base::OptionalToExpected(
      AppendSignatureToHeaderAndPayload(header_and_payload, key_info.algorithm,
                                        key_info.pubkey, signature),
      unexportable_keys::ServiceError::kCryptoApiFailed);
}

// Asynchronously creates and signs a registration or refresh token using
// `key_id` without attestation.
void SignChallengeWithKey(
    bool is_for_refresh,
    unexportable_keys::UnexportableKeyService& unexportable_key_service,
    unexportable_keys::UnexportableSigningKeyId key_id,
    unexportable_keys::BackgroundTaskPriority priority,
    const GURL& destination_url,
    std::optional<std::string> challenge,
    std::optional<std::string> authorization,
    base::OnceCallback<void(
        SessionErrorOr<RegistrationFetcher::RegistrationToken>)> callback) {
  ASSIGN_OR_RETURN(std::string header_and_payload,
                   CreateInnerHeaderAndPayload(
                       is_for_refresh, unexportable_key_service, key_id,
                       destination_url, std::move(challenge),
                       std::move(authorization)),
                   [&](unexportable_keys::ServiceError error) {
                     RunSessionCallback(std::move(callback),
                                        SessionError::kSigningError,
                                        base::unexpected(error));
                   });

  // TODO(crbug.com/501306421): Encapsulate this flow into a dedicated helper
  // class owned by `RegistrationFetcherImpl` to establish clear object
  // ownership, consolidate signing logic, and support early cancellation via
  // `base::WeakPtr` if `RegistrationFetcherImpl` is destroyed during background
  // operations.
  unexportable_key_service.SignSlowlyAsync(
      key_id, base::as_byte_span(header_and_payload), priority,
      base::BindOnce(&AppendSignature, std::ref(unexportable_key_service),
                     key_id, header_and_payload)
          .Then(base::BindOnce(&RunSessionCallback, std::move(callback),
                               SessionError::kSigningError)));
}

// Tracks intermediate state across asynchronous operations when creating an
// attested registration token.
struct AttestedTokenSigningState {
  const raw_ref<unexportable_keys::UnexportableKeyService> key_service;
  const unexportable_keys::UnexportableAttestationKeyId attestation_key_id;
  const unexportable_keys::BackgroundTaskPriority priority;
  const GURL audience;
  base::OnceCallback<void(
      SessionErrorOr<RegistrationFetcher::RegistrationToken>)>
      callback;

  std::optional<unexportable_keys::ServiceErrorOr<std::string>> inner_jws;
  std::optional<unexportable_keys::ServiceErrorOr<crypto::AttestationStatement>>
      attestation_statement;
};

// Creates the unsigned outer JWT header and payload wrapping `inner_jws` with
// an attestation statement.
unexportable_keys::ServiceErrorOr<std::string> CreateOuterHeaderAndPayload(
    unexportable_keys::UnexportableKeyService& key_service,
    unexportable_keys::UnexportableAttestationKeyId attestation_key_id,
    std::string_view inner_jws,
    const crypto::AttestationStatement& attestation_statement,
    const GURL& audience) {
  ASSIGN_OR_RETURN(KeyInfo aik_info,
                   GetKeyInfo(key_service, attestation_key_id));
  return base::OptionalToExpected(
      CreateOuterRegistrationHeaderAndPayload(inner_jws, aik_info.algorithm,
                                              aik_info.pubkey, audience,
                                              attestation_statement),
      unexportable_keys::ServiceError::kCryptoApiFailed);
}

// Combines the inner token and attestation statement into an outer token, then
// initiates signing with the attestation identity key.
void SignOuterToken(std::unique_ptr<AttestedTokenSigningState> state) {
  CHECK(state->inner_jws);
  CHECK(state->attestation_statement);

  ASSIGN_OR_RETURN(const std::string& inner_jws, *state->inner_jws,
                   [&](unexportable_keys::ServiceError error) {
                     RunSessionCallback(std::move(state->callback),
                                        SessionError::kSigningError,
                                        base::unexpected(error));
                   });
  ASSIGN_OR_RETURN(const crypto::AttestationStatement& attestation_stmt,
                   *state->attestation_statement,
                   [&](unexportable_keys::ServiceError error) {
                     RunSessionCallback(
                         std::move(state->callback),
                         SessionError::kAttestationCertificationError,
                         base::unexpected(error));
                   });
  ASSIGN_OR_RETURN(std::string header_and_payload,
                   CreateOuterHeaderAndPayload(
                       *state->key_service, state->attestation_key_id,
                       inner_jws, attestation_stmt, state->audience),
                   [&](unexportable_keys::ServiceError error) {
                     RunSessionCallback(std::move(state->callback),
                                        SessionError::kAttestationSigningError,
                                        base::unexpected(error));
                   });

  state->key_service->SignSlowlyAsync(
      state->attestation_key_id, base::as_byte_span(header_and_payload),
      state->priority,
      base::BindOnce(&AppendSignature, std::ref(*state->key_service),
                     state->attestation_key_id, header_and_payload)
          .Then(base::BindOnce(&RunSessionCallback, std::move(state->callback),
                               SessionError::kAttestationSigningError)));
}

// Stores `value` into `target` and runs `done_closure`.
template <typename T>
auto StoreAndRun(std::optional<T>& target, base::OnceClosure done_closure) {
  return base::BindOnce(
      [](std::optional<T>& target, base::OnceClosure done_closure, T value) {
        target = std::move(value);
        std::move(done_closure).Run();
      },
      std::ref(target), std::move(done_closure));
}

// Asynchronously creates and signs an attested registration token using
// `key_id` and `attestation_key_id`.
void SignChallengeWithAttestationKey(
    unexportable_keys::UnexportableKeyService& unexportable_key_service,
    unexportable_keys::UnexportableSigningKeyId key_id,
    unexportable_keys::UnexportableAttestationKeyId attestation_key_id,
    unexportable_keys::BackgroundTaskPriority priority,
    const GURL& destination_url,
    std::optional<std::string> challenge,
    std::optional<std::string> authorization,
    base::OnceCallback<void(
        SessionErrorOr<RegistrationFetcher::RegistrationToken>)> callback) {
  ASSIGN_OR_RETURN(std::string header_and_payload,
                   CreateInnerHeaderAndPayload(
                       /*is_for_refresh=*/false, unexportable_key_service,
                       key_id, destination_url, challenge,
                       std::move(authorization)),
                   [&](unexportable_keys::ServiceError error) {
                     RunSessionCallback(std::move(callback),
                                        SessionError::kSigningError,
                                        base::unexpected(error));
                   });

  // SAFETY: `key_service` is referenced via `raw_ref` in
  // `AttestedTokenSigningState`. The caller ensures `unexportable_key_service`
  // outlives the async token creation request. When both asynchronous signing
  // and certification tasks complete, `base::BarrierClosure` synchronously
  // invokes `SignOuterToken`, which performs the final signing step before
  // releasing `state`.
  auto state = base::WrapUnique(new AttestedTokenSigningState{
      .key_service{unexportable_key_service},
      .attestation_key_id = attestation_key_id,
      .priority = priority,
      .audience = destination_url,
      .callback = std::move(callback),
  });

  // TODO(crbug.com/501306421): Encapsulate this flow into a dedicated helper
  // class owned by `RegistrationFetcherImpl` to establish clear object
  // ownership, consolidate signing logic, and support early cancellation via
  // `base::WeakPtr` if `RegistrationFetcherImpl` is destroyed during background
  // operations.
  AttestedTokenSigningState& state_ref = *state;
  base::RepeatingClosure barrier_closure = base::BarrierClosure(
      2, base::BindOnce(&SignOuterToken, std::move(state)));

  unexportable_key_service.SignSlowlyAsync(
      key_id, base::as_byte_span(header_and_payload), priority,
      base::BindOnce(&AppendSignature, std::ref(unexportable_key_service),
                     key_id, header_and_payload)
          .Then(StoreAndRun(state_ref.inner_jws, barrier_closure)));

  unexportable_key_service.CertifySlowlyAsync(
      attestation_key_id, key_id, base::as_byte_span(challenge.value_or("")),
      priority,
      StoreAndRun(state_ref.attestation_statement, std::move(barrier_closure)));
}

// Returns the registrable origin label for `origin`, or `std::nullopt` if the
// origin is opaque or has no registrable domain. The label is the first domain
// label of the registrable domain, so sites that differ only in their public
// suffix intentionally share one: "example.co.uk" and "www.example.de" both
// give "example". See
// https://w3c.github.io/webappsec-dbsc/#framework-registrable-origin-label.
std::optional<std::string> GetOriginLabel(const url::Origin& origin) {
  const std::string domain =
      net::registry_controlled_domains::GetDomainAndRegistry(
          origin, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  return base::SplitStringOnce(domain, '.').transform([](auto parts) {
    return std::string(parts.first);
  });
}

// Returns the registrable origin label for `url`, or `std::nullopt` if the URL
// is invalid or has no registrable domain. Note that `GURL` exposes a host
// even when `is_valid()` is false, so the validity check is load-bearing.
std::optional<std::string> GetOriginLabel(const GURL& url) {
  return url.is_valid() ? GetOriginLabel(url::Origin::Create(url))
                        : std::nullopt;
}

// Verifies that `target_origin` is authorized by `relying_origins` and that its
// registrable origin label is among the first `kMaxLabels` (5) distinct
// registrable origin labels in `relying_origins`. Invalid or non-registrable
// origins are ignored and do not count toward the limit.
SessionErrorOr<void> CheckRelyingOrigin(
    const std::optional<std::vector<std::string>>& relying_origins,
    const url::Origin& target_origin) {
  if (!relying_origins ||
      !std::ranges::contains(*relying_origins, target_origin.Serialize())) {
    return base::unexpected(SessionError::kFederatedNotAuthorizedByProvider);
  }

  // Origins without a registrable label (e.g. IP addresses or localhost)
  // cannot satisfy the label-limit check. Reporting
  // `kTooManyRelyingOriginLabels` here preserves pre-existing behavior where
  // a non-registrable target origin could never match any registrable label
  // in `relying_origins`.
  ASSIGN_OR_RETURN(std::string target_label, GetOriginLabel(target_origin),
                   base::unexpected(SessionError::kTooManyRelyingOriginLabels));

  constexpr size_t kMaxLabels = 5;
  absl::flat_hash_set<std::string> labels_seen;
  for (std::string_view origin_str : *relying_origins) {
    std::optional<std::string> label = GetOriginLabel(GURL(origin_str));
    if (!label) {
      continue;
    }
    if (*label == target_label) {
      return base::ok();
    }
    labels_seen.insert(*std::move(label));
    if (labels_seen.size() >= kMaxLabels) {
      return base::unexpected(SessionError::kTooManyRelyingOriginLabels);
    }
  }

  // Unreachable in practice: `target_origin` is in `relying_origins`, so the
  // loop matches its label above. Fail closed rather than crash, since this
  // data comes from the network.
  return base::unexpected(SessionError::kTooManyRelyingOriginLabels);
}

RegistrationFetcher::FetcherType* g_mock_fetcher = nullptr;

class RegistrationFetcherImpl : public RegistrationFetcher {
 public:
  RegistrationFetcherImpl(
      const GURL& fetcher_endpoint,
      url::Origin referring_origin,
      std::optional<std::string> session_identifier,
      SessionService& session_service,
      unexportable_keys::UnexportableKeyService& key_service,
      const URLRequestContext* context,
      const IsolationInfo& isolation_info,
      const net::SiteForCookies& site_for_cookies,
      std::optional<NetLogSource> net_log_source,
      const std::optional<url::Origin>& original_request_initiator,
      unexportable_keys::BackgroundTaskPriority priority)
      : fetcher_endpoint_(fetcher_endpoint),
        referring_origin_(std::move(referring_origin)),
        session_identifier_(std::move(session_identifier)),
        session_service_(session_service),
        key_service_(key_service),
        context_(context),
        isolation_info_(isolation_info),
        site_for_cookies_(site_for_cookies),
        net_log_source_(std::move(net_log_source)),
        original_request_initiator_(original_request_initiator),
        priority_(priority) {}

  ~RegistrationFetcherImpl() override {}

  void OnSigningKeyGenerated(
      base::OnceClosure closure,
      unexportable_keys::ServiceErrorOr<
          unexportable_keys::UnexportableSigningKeyId> key_id_or_error) {
    // Returns early on error, which runs the callback and may delete `this`.
    ASSIGN_OR_RETURN(key_id_, key_id_or_error, [this](auto) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kSigningKeyGenerationError)));
    });

    std::move(closure).Run();
  }

  void OnAttestationKeyGenerated(
      base::OnceClosure closure,
      unexportable_keys::ServiceErrorOr<
          unexportable_keys::UnexportableAttestationKeyId> key_id_or_error) {
    // Returns early on error, which runs the callback and may delete `this`.
    ASSIGN_OR_RETURN(attestation_key_id_, key_id_or_error, [this](auto) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kAttestationKeyGenerationError)));
    });

    std::move(closure).Run();
  }

  SessionError FillSessionError(SessionError error) {
    if (!url_fetcher_) {
      return error;
    }
    FailedRequest failed_request;
    if (url_fetcher_->net_error() != OK) {
      failed_request.request_url = url_fetcher_->request().url();
      failed_request.net_error = url_fetcher_->net_error();
      error.failed_request = std::move(failed_request);
      return error;
    }
    HttpResponseHeaders* headers = url_fetcher_->request().response_headers();
    if (headers && headers->response_code() != 200) {
      failed_request.request_url = url_fetcher_->request().url();
      failed_request.response_error = headers->response_code();
      if (!url_fetcher_->data_received().empty()) {
        failed_request.response_error_body = url_fetcher_->TakeDataReceived();
      }
      error.failed_request = std::move(failed_request);
    }
    return error;
  }
  RegistrationResult CreateErrorRegistrationResult(SessionError error) {
    return RegistrationResult(FillSessionError(std::move(error)));
  }

  void StartFetch(std::optional<std::string> challenge,
                  std::optional<std::string> authorization) {
    // Only a refresh can start before its key is available, see
    // `StartFetchWithPendingKey()`.
    CHECK(key_id_.has_value() || IsForRefreshRequest());

    current_challenge_ = std::move(challenge);
    current_authorization_ = std::move(authorization);

    if (current_challenge_.has_value() || current_authorization_.has_value()) {
      if (key_id_) {
        AttemptChallengeSigning();
        // `this` may be deleted.
      } else {
        CHECK(!waiting_for_key_);
        waiting_for_key_ = true;
      }
      return;
    }

    StartFetcherEndpointRequest();
  }

  base::WeakPtr<RegistrationFetcherImpl> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  void StartCreateTokenAndFetch(
      RegistrationRequestParam& registration_params,
      base::span<const crypto::sign::SignatureKind> supported_algos,
      RegistrationCompleteCallback callback) override {
    // Using mock fetcher for testing.
    if (g_mock_fetcher) {
      g_mock_fetcher->Run(std::move(callback));
      // `this` may be deleted.
      return;
    }

    CHECK(callback_.is_null());
    callback_ = std::move(callback);
    CHECK(callback_);
    had_initial_challenge_ = registration_params.challenge().has_value();

    // TODO(crbug.com/578130078): Check the signing quota before generating
    // keys.
    const bool aik_required =
        registration_params.attestation_mode() == AttestationMode::kRequired;
    if (aik_required) {
      CHECK(registration_params.challenge().has_value());
    }
    base::RepeatingClosure barrier_closure = base::BarrierClosure(
        aik_required ? 2 : 1,
        base::BindOnce(&RegistrationFetcherImpl::StartFetch, GetWeakPtr(),
                       registration_params.TakeChallenge(),
                       registration_params.TakeAuthorization()));

    if (aik_required) {
      base::WeakPtr<RegistrationFetcherImpl> weak_this = GetWeakPtr();
      key_service_->GenerateAttestationKeySlowlyAsync(
          supported_algos, priority_,
          base::BindOnce(&RegistrationFetcherImpl::OnAttestationKeyGenerated,
                         weak_this, barrier_closure));
      // The key service can fail synchronously, e.g. when its Mojo pipe is
      // disconnected. That runs `callback_`, which may delete `this`. If it
      // doesn't, the fetch has already failed, so skip the signing key.
      if (!weak_this || !callback_) {
        return;
      }
    }

    key_service_->GenerateSigningKeySlowlyAsync(
        supported_algos, priority_,
        base::BindOnce(&RegistrationFetcherImpl::OnSigningKeyGenerated,
                       GetWeakPtr(), std::move(barrier_closure)));
    // `this` may be deleted.
  }

  void StartFetchWithFederatedKey(
      RegistrationRequestParam& request_params,
      unexportable_keys::UnexportableSigningKeyId key_id,
      const GURL& provider_url,
      RegistrationCompleteCallback callback) override {
    // Using mock fetcher for testing.
    if (g_mock_fetcher) {
      g_mock_fetcher->Run(std::move(callback));
      // `this` may be deleted.
      return;
    }

    CHECK(callback_.is_null());
    callback_ = std::move(callback);
    had_initial_challenge_ = request_params.challenge().has_value();

    key_id_ = key_id;
    provider_url_ = provider_url;

    if (!features::kDeviceBoundSessionsFederatedRegistrationCheckWellKnown
             .Get()) {
      StartFetch(request_params.TakeChallenge(),
                 request_params.TakeAuthorization());
      // `this` may be deleted.
      return;
    }

    GURL well_known_url =
        CreateWellKnownUrl(url::Origin::Create(provider_url_));
    // TODO(crbug.com/495096658): Assert that `IsForRefreshRequest()` is false
    // once the tests are fixed.
    url_fetcher_ = std::make_unique<URLFetcher>(
        context_, well_known_url, referring_origin_, net_log_source_,
        IsForRefreshRequest(), GetRequestPriority(), GetTimeout());
    ConfigureWellKnownRequest(url_fetcher_->request());
    url_fetcher_->Start(base::BindOnce(
        &RegistrationFetcherImpl::OnProviderWellKnownRequestComplete,
        GetWeakPtr(), request_params.TakeChallenge(),
        request_params.TakeAuthorization()));
  }

  void StartFetchWithExistingKey(
      RegistrationRequestParam& request_params,
      unexportable_keys::UnexportableSigningKeyId key_id,
      RegistrationCompleteCallback callback) override {
    StartFetchWithOptionalKey(request_params, key_id, std::move(callback));
  }

  void StartFetchWithPendingKey(
      RegistrationRequestParam& request_params,
      RegistrationCompleteCallback callback) override {
    CHECK(IsForRefreshRequest());
    // The session of a refresh without its key gets the key by site and session
    // ID, which on another site is the key of an unrelated session.
    CHECK(base::FeatureList::IsEnabled(
        kDeviceBoundSessionsRequireSameSiteRefresh));
    StartFetchWithOptionalKey(request_params, /*key_id=*/std::nullopt,
                              std::move(callback));
  }

  void ProvideSessionKey(
      unexportable_keys::UnexportableSigningKeyId key_id) override {
    CHECK(!key_id_.has_value());
    key_id_ = key_id;
    if (std::exchange(waiting_for_key_, false)) {
      AttemptChallengeSigning();
      // `this` may be deleted.
    }
  }

  base::WeakPtr<RegistrationFetcher> AsWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

  void MaybeRaisePriority(
      unexportable_keys::BackgroundTaskPriority priority) override {
    if (priority <= priority_) {
      return;
    }
    priority_ = priority;
    if (url_fetcher_) {
      url_fetcher_->MaybeShortenTimeout(GetTimeout());
      // Do this last: changing a request's priority may re-enter.
      url_fetcher_->MaybeRaisePriority(GetRequestPriority());
    }
  }

 private:
  void StartFetchWithOptionalKey(
      RegistrationRequestParam& request_params,
      std::optional<unexportable_keys::UnexportableSigningKeyId> key_id,
      RegistrationCompleteCallback callback) {
    // Using mock fetcher for testing.
    if (g_mock_fetcher) {
      g_mock_fetcher->Run(std::move(callback));
      // `this` may be deleted.
      return;
    }

    CHECK(callback_.is_null());
    callback_ = std::move(callback);
    had_initial_challenge_ = request_params.challenge().has_value();
    key_id_ = key_id;

    StartFetch(request_params.TakeChallenge(),
               request_params.TakeAuthorization());
    // `this` may be deleted.
  }

  base::TimeDelta GetTimeout() const {
    return priority_ == unexportable_keys::BackgroundTaskPriority::kUserBlocking
               ? kInteractiveFetchTimeout
               : kBackgroundFetchTimeout;
  }

  net::RequestPriority GetRequestPriority() const {
    return priority_ == unexportable_keys::BackgroundTaskPriority::kUserBlocking
               ? net::HIGHEST
               : net::IDLE;
  }

  // Consolidates common URLRequest initialization, credential isolation, and
  // W3C Resource-Isolation 'no-cors'/'empty' Fetch-Metadata parameters utilized
  // uniformly across both Discovery (GET) and Registration (POST) DBSC
  // operations.
  // TODO(crbug.com/546625323): Stop duplicating request header and
  // Fetch-Metadata population logic, and explore offloading header construction
  // to `SessionService` or reusing `//services/network/sec_header_helpers.h`.
  void SetupCommonFetchMetadata(URLRequest& request) {
    request.set_site_for_cookies(site_for_cookies_);
    request.set_initiator(original_request_initiator_);
    request.set_isolation_info(isolation_info_);

    request.SetExtraRequestHeaderByName(kSecFetchModeHeaderName, "no-cors",
                                        /*overwrite=*/true);
    request.SetExtraRequestHeaderByName(kSecFetchDestHeaderName, "empty",
                                        /*overwrite=*/true);
    request.SetExtraRequestHeaderByName(
        kSecFetchSiteHeaderName,
        SecFetchSiteForReferringOrigin(referring_origin_, request.url(),
                                       /*url_chain=*/{}),
        /*overwrite=*/true);
  }

  // Configures and decorates an outbound `.well-known` DBSC discovery
  // URLRequest via a side-effect-free, credentialless HTTP GET operation.
  void ConfigureWellKnownRequest(URLRequest& request) {
    request.set_method("GET");
    request.set_disallow_credentials();
    SetupCommonFetchMetadata(request);
  }

  void StartFetcherEndpointRequest() {
    if (attempts_made_ == 0) {
      round_trip_count_++;
    }
    url_fetcher_ = std::make_unique<URLFetcher>(
        context_, fetcher_endpoint_, referring_origin_, net_log_source_,
        IsForRefreshRequest(), GetRequestPriority(), GetTimeout());
    ConfigureRequest(url_fetcher_->request());
    if (last_registration_token_.has_value()) {
      url_fetcher_->request().SetExtraRequestHeaderByName(
          kJwtSessionHeaderName, last_registration_token_.value(),
          /*overwrite=*/true);
    }
    if (IsForFederatedRegistration()) {
      // `this` owns `url_fetcher_`, so it's safe to use `base::Unretained`.
      url_fetcher_->SetShouldFollowRedirectCallback(base::BindRepeating(
          &RegistrationFetcherImpl::ShouldFollowFederatedRedirect,
          base::Unretained(this)));
    }
    // `this` owns `url_fetcher_`, so it's safe to use `base::Unretained`.
    url_fetcher_->Start(base::BindOnce(
        &RegistrationFetcherImpl::OnRequestComplete, base::Unretained(this)));
  }

  void OnProviderWellKnownRequestComplete(
      std::optional<std::string> challenge,
      std::optional<std::string> authorization) {
    // Returns early on error, which runs the callback and may delete `this`.
    RETURN_IF_ERROR(
        OnProviderWellKnownRequestCompleteInternal(),
        [this](SessionError::ErrorType error) {
          RunCallback(CreateErrorRegistrationResult(SessionError(error)));
        });

    GURL well_known_url =
        CreateWellKnownUrl(url::Origin::Create(fetcher_endpoint_));
    url_fetcher_ = std::make_unique<URLFetcher>(
        context_, well_known_url, referring_origin_, net_log_source_,
        IsForRefreshRequest(), GetRequestPriority(), GetTimeout());
    ConfigureWellKnownRequest(url_fetcher_->request());
    url_fetcher_->Start(base::BindOnce(
        &RegistrationFetcherImpl::OnRelyingPartyWellKnownRequestComplete,
        GetWeakPtr(), std::move(challenge), std::move(authorization)));
  }

  SessionErrorOr<void> OnProviderWellKnownRequestCompleteInternal() {
    HttpResponseHeaders* headers = url_fetcher_->request().response_headers();
    const int response_code = headers ? headers->response_code() : 0;
    RecordHttpResponseOrErrorCode(
        "Net.DeviceBoundSessions.ProviderWellKnown.Network.Result",
        url_fetcher_->net_error(), response_code);

    if (url_fetcher_->net_error() != OK) {
      return base::unexpected(
          SessionError::kSessionProviderWellKnownUnavailable);
    }

    if (!headers || headers->response_code() != 200) {
      return base::unexpected(
          SessionError::kSessionProviderWellKnownUnavailable);
    }

    ASSIGN_OR_RETURN(
        WellKnownParams params,
        ParseWellKnownJson(url_fetcher_->data_received()),
        base::unexpected(SessionError::kSessionProviderWellKnownMalformed));

    if (params.provider_origin.has_value()) {
      return base::unexpected(
          SessionError::kSessionProviderWellKnownHasProviderOrigin);
    }

    // While `kDeviceBoundSessionsFederatedRegistrationBlockRedirects` is
    // enabled, `ShouldFollowFederatedRedirect()` blocks every redirect, so the
    // registration is never served by any other origin.
    return CheckRelyingOrigin(params.relying_origins,
                              url::Origin::Create(fetcher_endpoint_));
  }

  void OnRelyingPartyWellKnownRequestComplete(
      std::optional<std::string> challenge,
      std::optional<std::string> authorization) {
    // Returns early on error, which runs the callback and may delete `this`.
    RETURN_IF_ERROR(
        OnRelyingPartyWellKnownRequestCompleteInternal(),
        [this](SessionError::ErrorType error) {
          RunCallback(CreateErrorRegistrationResult(SessionError(error)));
        });

    StartFetch(std::move(challenge), std::move(authorization));
    // `this` may be deleted.
  }

  SessionErrorOr<void> OnRelyingPartyWellKnownRequestCompleteInternal() {
    HttpResponseHeaders* headers = url_fetcher_->request().response_headers();
    const int response_code = headers ? headers->response_code() : 0;
    RecordHttpResponseOrErrorCode(
        "Net.DeviceBoundSessions.RelyingPartyWellKnown.Network.Result",
        url_fetcher_->net_error(), response_code);

    if (url_fetcher_->net_error() != OK) {
      return base::unexpected(SessionError::kRelyingPartyWellKnownUnavailable);
    }

    if (!headers || headers->response_code() != 200) {
      return base::unexpected(SessionError::kRelyingPartyWellKnownUnavailable);
    }

    ASSIGN_OR_RETURN(
        WellKnownParams params,
        ParseWellKnownJson(url_fetcher_->data_received()),
        base::unexpected(SessionError::kRelyingPartyWellKnownMalformed));

    if (params.relying_origins.has_value()) {
      return base::unexpected(
          SessionError::kRelyingPartyWellKnownHasRelyingOrigins);
    }

    // While `kDeviceBoundSessionsFederatedRegistrationBlockRedirects` is
    // enabled, `ShouldFollowFederatedRedirect()` blocks every redirect, so this
    // relying party is the one that serves the registration.
    if (!params.provider_origin.has_value() ||
        url::Origin::Create(provider_url_).Serialize() !=
            *params.provider_origin) {
      return base::unexpected(
          SessionError::kFederatedNotAuthorizedByRelyingParty);
    }

    return base::ok();
  }

  // Maximum number of protocol request/response round-trips allowed in a single
  // refresh.
  static constexpr size_t kMaxRoundTrips = 5;

  void AttemptChallengeSigning() {
    base::OnceCallback<void(
        SessionErrorOr<RegistrationFetcher::RegistrationToken>)>
        callback =
            base::BindOnce(&RegistrationFetcherImpl::OnRegistrationTokenCreated,
                           GetWeakPtr(), current_challenge_, *key_id_);

    SchemefulSite site(fetcher_endpoint_);
    if (IsForRefreshRequest()) {
      SessionKey session_key{site, Session::Id(*session_identifier_)};
      const SessionService::SignedRefreshChallenge* signed_refresh_challenge =
          session_service_->GetLatestSignedRefreshChallenge(session_key);
      // If we already have a signed refresh challenge for the same challenge,
      // key and endpoint, we can skip past the signing. The endpoint is
      // compared by its audience URL, which may be signed into the JWT's `aud`
      // claim. We know we have a `current_challenge_` here because this block
      // is behind `IsForRefreshRequest()`.
      if (signed_refresh_challenge &&
          signed_refresh_challenge->challenge == *current_challenge_ &&
          signed_refresh_challenge->key_id == *key_id_ &&
          signed_refresh_challenge->audience_url ==
              GetAudienceUrl(fetcher_endpoint_)) {
        std::move(callback).Run(signed_refresh_challenge->signed_challenge);
        // `this` may be deleted.
        return;
      }
    }

    // Now, right before signing, charge the signing quota. Note this callback
    // is intentionally different from the one defined above.
    if (!session_service_->TryConsumeSigningQuota(site,
                                                  GetSigningQuotaOperation())) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kSigningQuotaExceeded)));
      // `this` may be deleted.
      return;
    }

    if (attestation_key_id_.has_value()) {
      // AIK attestation is strictly supported for registration requests, not
      // refresh requests.
      CHECK(!IsForRefreshRequest());
      SignChallengeWithAttestationKey(
          *key_service_, *key_id_, *attestation_key_id_, priority_,
          fetcher_endpoint_, current_challenge_, current_authorization_,
          std::move(callback));
    } else {
      SignChallengeWithKey(IsForRefreshRequest(), *key_service_, *key_id_,
                           priority_, fetcher_endpoint_, current_challenge_,
                           current_authorization_, std::move(callback));
    }
    // `this` may be deleted.
  }

  void OnRegistrationTokenCreated(
      std::optional<std::string> challenge,
      unexportable_keys::UnexportableSigningKeyId key_id,
      SessionErrorOr<RegistrationFetcher::RegistrationToken>
          registration_token) {
    // Returns early on error, which runs the callback and may delete `this`.
    ASSIGN_OR_RETURN(
        last_registration_token_, std::move(registration_token),
        [this](SessionError::ErrorType error) {
          RunCallback(CreateErrorRegistrationResult(SessionError(error)));
        });

    // Cache the signed refresh challenge in case the same challenge is
    // attempted next time (e.g. if refresh transiently fails).
    if (IsForRefreshRequest() && challenge.has_value()) {
      SessionKey session_key{SchemefulSite(fetcher_endpoint_),
                             Session::Id(*session_identifier_)};
      SessionService::SignedRefreshChallenge signed_refresh_challenge = {
          .signed_challenge = last_registration_token_.value(),
          .challenge = std::move(*challenge),
          .key_id = key_id,
          .audience_url = GetAudienceUrl(fetcher_endpoint_),
      };
      session_service_->SetLatestSignedRefreshChallenge(
          std::move(session_key), std::move(signed_refresh_challenge));
    }

    StartFetcherEndpointRequest();
  }

  void ConfigureRequest(URLRequest& request) {
    CHECK(IsSecure(fetcher_endpoint_));
    request.set_method("POST");
    int load_flags = LOAD_DISABLE_CACHE;
    if (base::FeatureList::IsEnabled(
            kDeviceBoundSessionsIgnoreUrlCredentials)) {
      // Per Fetch (https://fetch.spec.whatwg.org/#http-network-or-cache-fetch),
      // URL-embedded credentials are only used on 401 retries for requests with
      // a traversable for user prompts. DBSC fetches run in the background
      // without one, so never use URL-embedded credentials or write them to
      // `HttpAuthCache`. Unlike the Fetch spec (which skips 401 retries
      // without a traversable), this keeps Chrome's standard 401 handling for
      // credentialed requests: retrying with cached realm credentials and
      // ambient (Negotiate/NTLM) credentials.
      load_flags |= LOAD_DO_NOT_USE_EMBEDDED_IDENTITY;
    }
    request.SetLoadFlags(load_flags);

    // Apply baseline W3C Fetch-Metadata ('no-cors', 'empty', 'Sec-Fetch-Site')
    // and isolation boundaries utilized across all DBSC request pipelines.
    SetupCommonFetchMetadata(request);

    // The endpoint may be a different (same-site) origin from the response or
    // session that configured it, so attach `Origin` and Fetch Metadata
    // headers reflecting that relationship. These requests don't go through
    // `network::URLLoader`, which would otherwise add them.
    request.SetExtraRequestHeaderByName(HttpRequestHeaders::kOrigin,
                                        referring_origin_.Serialize(),
                                        /*overwrite=*/true);

    if (IsForRefreshRequest()) {
      request.SetExtraRequestHeaderByName(
          kSessionIdHeaderName, *session_identifier_, /*overwrite*/ true);
    }
  }

  void OnChallengeNeeded() {
    if (!session_identifier_.has_value()) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kRegistrationAttemptedChallenge)));
      // `this` may be deleted.
      return;
    }
    const Session* session = session_service_->GetSession(SessionKey{
        SchemefulSite(fetcher_endpoint_), Session::Id(*session_identifier_)});
    if (!session || !session->cached_challenge().has_value()) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kInvalidChallenge)));
      // `this` may be deleted.
      return;
    }

    // Limit the number of round-trips in a single refresh, regardless of
    // whether the initial request or any subsequent retry used a cached
    // challenge.
    if (round_trip_count_ >= kMaxRoundTrips) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kTooManyChallenges)));
      // `this` may be deleted.
      return;
    }

    // Reset the number of attempts because we are transitioning to a new
    // challenge (a new roundtrip), and each roundtrip should have its own
    // retry budget.
    attempts_made_ = 0;
    StartFetch(*session->cached_challenge(), std::nullopt);
    // `this` may be deleted.
  }

  void OnRequestComplete() {
    attempts_made_++;
    HttpResponseHeaders* headers = url_fetcher_->request().response_headers();
    const int response_code = headers ? headers->response_code() : 0;
    RecordNetworkResultMetrics(IsForRefreshRequest(), attempts_made_,
                               url_fetcher_->net_error(), response_code);

    if (IsForFederatedRegistration()) {
      base::UmaHistogramEnumeration(
          "Net.DeviceBoundSessions.FederatedRegistration.Redirect",
          federated_redirect_);

      // The fetch fails with `ERR_UNSAFE_REDIRECT` when a redirect isn't
      // followed, e.g. because `ShouldFollowFederatedRedirect()` blocked it or
      // because it downgrades to HTTP. This is a policy decision, not a network
      // error, so report the specific error instead of `kNetError`.
      if (url_fetcher_->net_error() == ERR_UNSAFE_REDIRECT) {
        RunCallback(CreateErrorRegistrationResult(
            SessionError(SessionError::kFederatedRegistrationRedirected)));
        // `this` may be deleted.
        return;
      }
    }

    // Proxy errors are treated the same way as network errors.
    if (url_fetcher_->net_error() != OK || response_code == 407) {
      if (ShouldRetryOnTransientError()) {
        // 100ms with 40% jitter. Choosing a relatively small base value
        // because the fetcher might be blocking the user.
        constexpr base::TimeDelta kMinDelay = base::Milliseconds(60);
        constexpr base::TimeDelta kMaxDelay = base::Milliseconds(140);
        base::TimeDelta delay = base::RandTimeDelta(kMinDelay, kMaxDelay);
        base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
            FROM_HERE,
            base::BindOnce(
                &RegistrationFetcherImpl::StartFetcherEndpointRequest,
                weak_ptr_factory_.GetWeakPtr()),
            delay);
        return;
      }

      SessionError::ErrorType error_type = (url_fetcher_->net_error() != OK)
                                               ? SessionError::kNetError
                                               : SessionError::kProxyError;
      RunCallback(CreateErrorRegistrationResult(SessionError(error_type)));
      // `this` may be deleted.
      return;
    }

    if (response_code == 403) {
      OnChallengeNeeded();
      // `this` may be deleted.
      return;
    }

    if (response_code < 200) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kPersistentHttpError)));
      // `this` may be deleted.
      return;
    } else if (response_code == HTTP_TOO_MANY_REQUESTS ||
               response_code >= 500) {
      // The server is rate limiting or temporarily failing. Keep the session
      // and back off on refresh, see
      // https://w3c.github.io/webappsec-dbsc/#algo-session-request.
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kTransientHttpError)));
      // `this` may be deleted.
      return;
    } else if (300 <= response_code && response_code < 500) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kPersistentHttpError)));
      // `this` may be deleted.
      return;
    }

    if (url_fetcher_->data_received().empty()) {
      if (IsForRefreshRequest()) {
        RunCallback(
            RegistrationResult(RegistrationResult::NoSessionConfigChange(),
                               url_fetcher_->maybe_stored_cookies()));
        // `this` may be deleted.
        return;
      } else {
        // No config changes is not allowed at registration.
        RunCallback(CreateErrorRegistrationResult(
            SessionError(SessionError::kEmptySessionConfig)));
        // `this` may be deleted.
        return;
      }
    }

    // Use the final URL after redirects for validation checks to ensure we
    // validate the origin that actually served the response.
    GURL final_registration_url = url_fetcher_->request().url();

    // Returns early on error, which runs the callback and may delete `this`.
    ASSIGN_OR_RETURN(
        SessionParams params,
        ParseSessionInstructionJson(final_registration_url, session_identifier_,
                                    url_fetcher_->data_received()),
        [this](SessionError error) {
          RunCallback(CreateErrorRegistrationResult(std::move(error)));
        });

    // A refresh may not move a session to another site. Because
    // `Session::CreateIfValid()` requires the scope origin to be same-site with
    // `final_registration_url`, a cross-site responder can at most return an
    // empty-body refresh, terminate the session (`continue: false`), or
    // redirect back to the original site.
    // TODO(crbug.com/516490575): Propose this restriction to the DBSC spec
    // (https://w3c.github.io/webappsec-dbsc/#algo-refresh-request).
    if (IsForRefreshRequest() &&
        !SchemefulSite(fetcher_endpoint_)
             .IsSameSiteWith(final_registration_url) &&
        base::FeatureList::IsEnabled(
            kDeviceBoundSessionsRequireSameSiteRefresh)) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kCrossSiteRefreshSessionConfig)));
      // `this` may be deleted.
      return;
    }

    // Likewise, a registration may not create a session for another site: a
    // site that wants a session serves the registration header itself, and
    // sharing a session's key across sites uses federated registration.
    // `fetcher_endpoint_` is same-site with the response that carried the
    // registration header, so the session config must come from that site.
    // Redirects that bounce back to that site are still allowed.
    // TODO(crbug.com/594765967): Propose this restriction to the DBSC spec
    // (https://w3c.github.io/webappsec-dbsc/#algo-create-session).
    if (!IsForRefreshRequest() &&
        !SchemefulSite(fetcher_endpoint_)
             .IsSameSiteWith(final_registration_url) &&
        base::FeatureList::IsEnabled(
            kDeviceBoundSessionsRequireSameSiteRegistration)) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kCrossSiteRegistrationSessionConfig)));
      // `this` may be deleted.
      return;
    }

    // A refresh started before its key was restored may still not have one.
    // The session is then created without a key, and the session service sets
    // the key once the restore is done.
    params.key_id = key_id_;
    params.attestation_key_id = attestation_key_id_;
    // Returns early on error, which runs the callback and may delete `this`.
    ASSIGN_OR_RETURN(
        std::unique_ptr<Session> session, Session::CreateIfValid(params),
        [this](SessionError error) {
          RunCallback(CreateErrorRegistrationResult(std::move(error)));
        });

    // Re-process challenge headers now that a session exists so that cached
    // challenges work for the registration case as well.
    auto challenge_params =
        device_bound_sessions::SessionChallengeParam::CreateIfValid(
            final_registration_url, headers);
    for (const SessionChallengeParam& challenge_param : challenge_params) {
      if (challenge_param.session_id() == *session->id()) {
        session->set_cached_challenge(challenge_param.challenge());
      }
    }

    // The registration endpoint is required to be same-site with the
    // session. The normalization provided by `DbscRequest` isn't technically
    // needed here. But `CanSetBoundCookie` needs that normalization for other
    // callers and it's cheap enough that it's not worth working around.
    bool can_set_bound_cookie;
    {
      // If we can't set a bound cookie, we destroy `this`, which leads
      // to a dangling pointer in the `DbscRequest`. Instead, destroy
      // `dbsc_request` before handling the returned boolean.
      DbscRequest dbsc_request(&url_fetcher_->request());
      can_set_bound_cookie = session->CanSetBoundCookie(dbsc_request);
    }
    if (!can_set_bound_cookie) {
      RunCallback(CreateErrorRegistrationResult(
          SessionError(SessionError::kBoundCookieSetForbidden)));
      // `this` may be deleted.
      return;
    }

    // `Session::CreateIfValid()` confirms that the serving endpoint is
    // same-site with the scope origin and allowed to set a session for the
    // scope origin. For cross-origin same-site registrations and
    // scope-widening refreshes, we still need to validate that this subdomain
    // is authorized for the scope origin via a .well-known check.
    if (ShouldCheckSubdomainRegistration(final_registration_url, *session)) {
      GURL well_known_url = CreateWellKnownUrl(session->origin());
      url_fetcher_ = std::make_unique<URLFetcher>(
          context_, well_known_url, referring_origin_, net_log_source_,
          IsForRefreshRequest(), GetRequestPriority(), GetTimeout());
      ConfigureWellKnownRequest(url_fetcher_->request());
      url_fetcher_->Start(base::BindOnce(
          &RegistrationFetcherImpl::
              OnSubdomainRegistrationWellKnownRequestComplete,
          GetWeakPtr(), std::move(final_registration_url), std::move(session)));
      return;
    }

    RunCallback(RegistrationResult(std::move(session)));
    // `this` may be deleted.
  }

  void OnSubdomainRegistrationWellKnownRequestComplete(
      GURL final_registration_url,
      std::unique_ptr<Session> session) {
    RunCallback(OnSubdomainRegistrationWellKnownRequestCompleteInternal(
        std::move(final_registration_url), std::move(session)));
    // `this` may be deleted.
  }

  RegistrationResult OnSubdomainRegistrationWellKnownRequestCompleteInternal(
      GURL final_registration_url,
      std::unique_ptr<Session> session) {
    HttpResponseHeaders* headers = url_fetcher_->request().response_headers();
    const int response_code = headers ? headers->response_code() : 0;
    RecordHttpResponseOrErrorCode(
        "Net.DeviceBoundSessions.SubdomainWellKnown.Network.Result",
        url_fetcher_->net_error(), response_code);

    if (url_fetcher_->net_error() != OK) {
      return CreateErrorRegistrationResult(SessionError(
          SessionError::kSubdomainRegistrationWellKnownUnavailable));
    }

    if (!headers || headers->response_code() != 200) {
      return CreateErrorRegistrationResult(SessionError(
          SessionError::kSubdomainRegistrationWellKnownUnavailable));
    }

    ASSIGN_OR_RETURN(
        WellKnownParams params,
        ParseWellKnownJson(url_fetcher_->data_received()), [this] {
          return CreateErrorRegistrationResult(SessionError(
              SessionError::kSubdomainRegistrationWellKnownMalformed));
        });

    if (!params.registering_origins.has_value() ||
        !std::ranges::contains(
            *params.registering_origins,
            url::Origin::Create(final_registration_url).Serialize())) {
      return CreateErrorRegistrationResult(
          SessionError(SessionError::kSubdomainRegistrationUnauthorized));
    }

    return RegistrationResult(std::move(session));
  }

  void RunCallback(RegistrationResult registration_result) {
    // When generating signing and attestation keys in parallel, both steps can
    // fail independently. If the first failure invokes `RunCallback()`,
    // `callback_` is consumed. Ignore subsequent calls.
    if (!callback_) {
      return;
    }
    AddNetLogResult(registration_result);
    if (IsForRefreshRequest()) {
      base::UmaHistogramExactLinear(
          had_initial_challenge_
              ? "Net.DeviceBoundSessions.RefreshRequestCount."
                "InitialCachedChallenge"
              : "Net.DeviceBoundSessions.RefreshRequestCount."
                "NoInitialCachedChallenge",
          round_trip_count_, kMaxRoundTrips + 1);
    }
    std::move(callback_).Run(this, std::move(registration_result));
    // `this` may be deleted.
  }

  void AddNetLogResult(const RegistrationResult& registration_result) {
    if (!url_fetcher_) {
      return;
    }
    NetLogEventType result_event_type =
        IsForRefreshRequest() ? NetLogEventType::DBSC_REFRESH_RESULT
                              : NetLogEventType::DBSC_REGISTRATION_RESULT;
    url_fetcher_->request().net_log().AddEvent(result_event_type, [&]() {
      std::string result = registration_result.Visit(absl::Overload{
          [&](const SessionError& error) {
            if (IsForRefreshRequest()) {
              return error.GetDeletionReason().has_value() ? "session_ended"
                                                           : "failed_continue";
            } else {
              return "registration_failed";
            }
          },
          [&](const std::unique_ptr<Session>&) {
            return IsForRefreshRequest() ? "refreshed" : "registered";
          },
          [&](RegistrationResult::NoSessionConfigChange) {
            return IsForRefreshRequest() ? "refreshed" : "registered";
          }});

      base::DictValue dict;
      dict.Set("status", std::move(result));
      return dict;
    });
  }

  // Returns true if we're fetching for a refresh request. False means this is
  // for a registration request.
  bool IsForRefreshRequest() const { return session_identifier_.has_value(); }

  // Returns the operation to charge against the signing quota.
  SigningQuotaOperation GetSigningQuotaOperation() const {
    if (IsForRefreshRequest()) {
      return SigningQuotaOperation::kRefresh;
    }
    return attestation_key_id_.has_value()
               ? SigningQuotaOperation::kAttestedRegistration
               : SigningQuotaOperation::kRegistration;
  }

  // Returns true if we're fetching for a federated registration request.
  bool IsForFederatedRegistration() const { return !provider_url_.is_empty(); }

  // Returns whether a federated registration request may follow a redirect,
  // and remembers the first redirect for UMA. The registration request carries
  // a JWT signed with the provider's key, so its mere arrival tells the
  // redirect target that the provider key matched. Hence every redirect is
  // blocked while `kDeviceBoundSessionsFederatedRegistrationBlockRedirects` is
  // enabled.
  bool ShouldFollowFederatedRedirect(const RedirectInfo& redirect_info) {
    if (federated_redirect_ == FederatedRegistrationRedirect::kNoRedirect) {
      const bool is_same_origin = url::Origin::Create(fetcher_endpoint_)
                                      .IsSameOriginWith(redirect_info.new_url);
      federated_redirect_ = is_same_origin
                                ? FederatedRegistrationRedirect::kSameOrigin
                                : FederatedRegistrationRedirect::kCrossOrigin;
    }

    // The kill switch restores the old behavior of following every redirect.
    return !base::FeatureList::IsEnabled(
        features::kDeviceBoundSessionsFederatedRegistrationBlockRedirects);
  }

  // Returns true if the fetcher should retry on transient network error.
  bool ShouldRetryOnTransientError() const {
    return IsForRefreshRequest() && attempts_made_ == 1 &&
           base::FeatureList::IsEnabled(
               features::kDeviceBoundSessionsRetryTransientRefreshErrors);
  }

  bool ShouldCheckSubdomainRegistration(const GURL& final_registration_url,
                                        const Session& new_session) const {
    if (!features::kDeviceBoundSessionsCheckSubdomainRegistration.Get()) {
      return false;
    }
    if (!new_session.includes_site()) {
      return false;
    }
    // We compare hosts rather than origins here because the DBSC spec
    // (https://w3c.github.io/webappsec-dbsc/#algo-create-session) defines
    // the scope of .well-known files to be the host.
    // Skip all validations if the serving endpoint is not a subdomain but
    // rather the top-level site (which matches the origin when including
    // the site).
    if (final_registration_url.host() == new_session.origin().host()) {
      return false;
    }
    if (!IsForRefreshRequest()) {
      return true;
    }
    // Checking scope-widening refreshes currently diverges from the DBSC spec
    // (https://w3c.github.io/webappsec-dbsc/#algo-create-session).
    // TODO(crbug.com/589696317): Propose a spec update.
    if (!base::FeatureList::IsEnabled(
            kDeviceBoundSessionsCheckSubdomainOnRefresh)) {
      return false;
    }
    // If the session being refreshed already included the entire site, apex
    // authorization was already established when the session was created (or
    // widened), so avoid an extra .well-known network round-trip on routine
    // refreshes.
    const Session* existing_session = session_service_->GetSession(SessionKey{
        SchemefulSite(fetcher_endpoint_), Session::Id(*session_identifier_)});
    return !existing_session || !existing_session->includes_site();
  }

  //// This section of fields is state passed into the constructor. ////
  // Refers to the endpoint this class will use when triggering a registration
  // or refresh request.
  const GURL fetcher_endpoint_;
  // The origin that configured `fetcher_endpoint_`: the origin of the response
  // carrying the registration header, or the scope origin of the session being
  // refreshed.
  url::Origin referring_origin_;
  // Populated iff this is a refresh request (not a registration request).
  std::optional<std::string> session_identifier_;
  const raw_ref<SessionService> session_service_;
  const raw_ref<unexportable_keys::UnexportableKeyService> key_service_;
  std::optional<unexportable_keys::UnexportableSigningKeyId> key_id_;
  // Whether `AttemptChallengeSigning()` is waiting for `ProvideSessionKey()`.
  bool waiting_for_key_ = false;
  std::optional<unexportable_keys::UnexportableAttestationKeyId>
      attestation_key_id_;
  raw_ptr<const URLRequestContext> context_;
  IsolationInfo isolation_info_;
  net::SiteForCookies site_for_cookies_;
  std::optional<net::NetLogSource> net_log_source_;
  std::optional<url::Origin> original_request_initiator_;
  unexportable_keys::BackgroundTaskPriority priority_ =
      unexportable_keys::BackgroundTaskPriority::kBestEffort;
  // This is called once the registration or refresh request completes, whether
  // or not it was successful.
  RegistrationFetcher::RegistrationCompleteCallback callback_;

  std::unique_ptr<URLFetcher> url_fetcher_;

  GURL provider_url_;
  // Whether the initial request carried a challenge.
  bool had_initial_challenge_ = false;
  std::optional<std::string> current_challenge_;
  std::optional<std::string> current_authorization_;
  // Number of protocol request/response round-trips started against
  // `fetcher_endpoint_` (excludes transient network/proxy retries within the
  // same round-trip). Incremented right before sending the first network
  // attempt of each round-trip.
  size_t round_trip_count_ = 0;

  // The first redirect of the federated registration request. Recorded in UMA
  // once the request completes, because blocked redirects never make it into
  // the URL chain.
  FederatedRegistrationRedirect federated_redirect_ =
      FederatedRegistrationRedirect::kNoRedirect;

  // Number of completed network attempts within the current round-trip,
  // incremented after each attempt finishes (1 after the first try, 2 after a
  // transient-error retry). Reset to 0 when starting a new challenge
  // round-trip so each round-trip gets its own transient-error retry budget.
  size_t attempts_made_ = 0;
  std::optional<RegistrationToken> last_registration_token_;

  base::WeakPtrFactory<RegistrationFetcherImpl> weak_ptr_factory_{this};
};

}  // namespace

// static
std::unique_ptr<RegistrationFetcher> RegistrationFetcher::CreateFetcher(
    RegistrationRequestParam& request_params,
    SessionService& session_service,
    unexportable_keys::UnexportableKeyService& key_service,
    const URLRequestContext* context,
    const IsolationInfo& isolation_info,
    const net::SiteForCookies& site_for_cookies,
    std::optional<NetLogSource> net_log_source,
    const std::optional<url::Origin>& original_request_initiator,
    unexportable_keys::BackgroundTaskPriority priority) {
  return std::make_unique<RegistrationFetcherImpl>(
      request_params.TakeRegistrationEndpoint(),
      request_params.TakeReferringOrigin(),
      request_params.TakeSessionIdentifier(), session_service, key_service,
      context, isolation_info, site_for_cookies, net_log_source,
      original_request_initiator, priority);
}

void RegistrationFetcher::SetFetcherForTesting(FetcherType* func) {
  CHECK(!g_mock_fetcher || !func);
  g_mock_fetcher = func;
}

// static
void RegistrationFetcher::CreateRegistrationTokenAsyncForTesting(
    unexportable_keys::UnexportableKeyService& unexportable_key_service,
    std::string challenge,
    std::optional<std::string> authorization,
    base::OnceCallback<void(
        SessionErrorOr<RegistrationFetcher::RegistrationToken>)> callback) {
  static constexpr crypto::sign::SignatureKind kSupportedAlgos[] = {
      crypto::sign::ECDSA_SHA256, crypto::sign::RSA_PKCS1_SHA256};
  unexportable_key_service.GenerateSigningKeySlowlyAsync(
      kSupportedAlgos, unexportable_keys::BackgroundTaskPriority::kBestEffort,
      base::BindOnce(
          [](unexportable_keys::UnexportableKeyService&
                 unexportable_key_service,
             std::optional<std::string> challenge,
             std::optional<std::string> authorization,
             base::OnceCallback<void(
                 SessionErrorOr<RegistrationFetcher::RegistrationToken>)>
                 callback,
             unexportable_keys::ServiceErrorOr<
                 unexportable_keys::UnexportableSigningKeyId> key_result) {
            ASSIGN_OR_RETURN(unexportable_keys::UnexportableSigningKeyId key_id,
                             std::move(key_result),
                             [&](unexportable_keys::ServiceError error) {
                               RunSessionCallback(std::move(callback),
                                                  SessionError::kSigningError,
                                                  base::unexpected(error));
                             });
            SignChallengeWithKey(
                /*is_for_refresh=*/false, unexportable_key_service, key_id,
                unexportable_keys::BackgroundTaskPriority::kBestEffort, GURL(),
                std::move(challenge), std::move(authorization),
                std::move(callback));
          },
          std::ref(unexportable_key_service), std::move(challenge),
          std::move(authorization), std::move(callback)));
}

}  // namespace net::device_bound_sessions
