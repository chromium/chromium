// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/url_request/url_request_http_job.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_switches.h"
#include "base/byte_size.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/feature_list.h"
#include "base/file_version_info.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/types/optional_util.h"
#include "base/values.h"
#include "build/build_config.h"
#include "net/base/features.h"
#include "net/base/hash_value.h"
#include "net/base/host_port_pair.h"
#include "net/base/http_user_agent_settings.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/network_delegate.h"
#include "net/base/network_isolation_key.h"
#include "net/base/privacy_mode.h"
#include "net/base/proxy_chain.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/base/scheduler/task_runner.h"
#include "net/base/schemeful_site.h"
#include "net/base/trace_constants.h"
#include "net/base/url_util.h"
#include "net/cert/cert_status_flags.h"
#include "net/cert/ct_policy_status.h"
#include "net/cert/known_roots.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_access_delegate.h"
#include "net/cookies/cookie_constants.h"
#include "net/cookies/cookie_partition_key.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/cookies/cookie_store.h"
#include "net/cookies/cookie_util.h"
#include "net/cookies/parsed_cookie.h"
#include "net/device_bound_sessions/session_usage.h"
#include "net/filter/filter_source_stream.h"
#include "net/filter/source_stream.h"
#include "net/filter/source_stream_type.h"
#include "net/http/http_content_disposition.h"
#include "net/http/http_log_util.h"
#include "net/http/http_network_session.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_response_info.h"
#include "net/http/http_status_code.h"
#include "net/http/http_transaction.h"
#include "net/http/http_transaction_factory.h"
#include "net/http/http_util.h"
#include "net/http/transport_security_state.h"
#include "net/log/net_log.h"
#include "net/log/net_log_event_type.h"
#include "net/log/net_log_util.h"
#include "net/log/net_log_values.h"
#include "net/log/net_log_with_source.h"
#include "net/net_buildflags.h"
#include "net/nqe/network_quality_estimator.h"
#include "net/proxy_resolution/proxy_info.h"
#include "net/proxy_resolution/proxy_resolution_service.h"
#include "net/proxy_resolution/proxy_retry_info.h"
#include "net/ssl/ssl_cert_request_info.h"
#include "net/ssl/ssl_config_service.h"
#include "net/ssl/ssl_connection_status_flags.h"
#include "net/ssl/ssl_info.h"
#include "net/storage_access_api/status.h"
#include "net/url_request/clear_site_data.h"
#include "net/url_request/redirect_util.h"
#include "net/url_request/url_request.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_error_job.h"
#include "net/url_request/url_request_http_transaction_factory_override.h"
#include "net/url_request/url_request_job_factory.h"
#include "net/url_request/url_request_redirect_job.h"
#include "net/url_request/websocket_handshake_userdata_key.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "net/android/network_library.h"
#endif

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
#include "net/base/upload_data_stream.h"
#include "net/device_bound_sessions/dbsc_request.h"
#include "net/device_bound_sessions/registration_fetcher_param.h"
#include "net/device_bound_sessions/session_challenge_param.h"
#include "net/device_bound_sessions/session_error.h"
#include "net/device_bound_sessions/session_service.h"
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

namespace net {

namespace {

const size_t kMaxNestedSourceStreamDepth = 10;

bool ShouldForceIgnoreSiteForCookies(const URLRequest& request) {
  NetworkDelegate* network_delegate = request.network_delegate();
  return network_delegate &&
         network_delegate->ShouldForceIgnoreSiteForCookies(request);
}

base::DictValue CookieInclusionStatusNetLogParams(
    const std::string& operation,
    const std::string& cookie_name,
    const std::string& cookie_domain,
    const std::string& cookie_path,
    const std::optional<CookiePartitionKey>& partition_key,
    const CookieInclusionStatus& status,
    NetLogCaptureMode capture_mode) {
  base::DictValue dict;
  dict.Set("operation", operation);
  dict.Set("status", status.GetDebugString());
  if (NetLogCaptureIncludesSensitive(capture_mode)) {
    if (!cookie_name.empty()) {
      dict.Set("name", cookie_name);
    }
    if (!cookie_domain.empty()) {
      dict.Set("domain", cookie_domain);
    }
    if (!cookie_path.empty()) {
      dict.Set("path", cookie_path);
    }
  }
  // The partition key is not sensitive, since it is fully determined by the
  // structure of the page. The cookie may either be partitioned or not, but
  // does not have the ability to influence the key's value.
  std::string partition_key_str;
  if (partition_key.has_value()) {
    base::expected<CookiePartitionKey::SerializedCookiePartitionKey,
                   std::string>
        serialized = CookiePartitionKey::Serialize(partition_key);
    partition_key_str = serialized.has_value()
                            ? serialized.value().GetDebugString()
                            : serialized.error();
  } else {
    partition_key_str = "(none)";
  }
  dict.Set("partition_key", std::move(partition_key_str));
  return dict;
}

// Records details about the most-specific trust anchor in |spki_hashes|,
// which is expected to be ordered with the leaf cert first and the root cert
// last. This complements the per-verification histogram
// Net.Certificate.TrustAnchor.Verify
void LogTrustAnchor(const SSLInfo& ssl_info) {
  // Don't record metrics if there are no hashes; this is true if the HTTP
  // load did not come from an active network connection, such as the disk
  // cache or a synthesized response.
  if (!ssl_info.public_key_hashes.empty()) {
    int32_t id = 0;
    for (const auto& hash : ssl_info.public_key_hashes) {
      id = GetNetTrustAnchorHistogramIdForSPKI(hash);
      if (id != 0) {
        break;
      }
    }
    // TODO(crbug.com/347047630): Remove this after the new histogram has
    // accumulated sufficient history.
    base::UmaHistogramSparse("Net.Certificate.TrustAnchor.Request", id);
  }

#if BUILDFLAG(CHROME_ROOT_STORE_SUPPORTED)
  if (ssl_info.crs_root_id.has_value()) {
    base::UmaHistogramSparse("Net.Certificate.TrustAnchor2.Request",
                             *ssl_info.crs_root_id);
  }
#endif
}

CookieOptions CreateCookieOptions(
    CookieOptions::SameSiteCookieContext same_site_context) {
  CookieOptions options;
  options.set_return_excluded_cookies();
  options.set_include_httponly();
  options.set_same_site_cookie_context(same_site_context);
  return options;
}

bool IsTLS13OverTCP(const HttpResponseInfo& response_info) {
  // Although IETF QUIC also uses TLS 1.3, our QUIC connections report
  // SSL_CONNECTION_VERSION_QUIC.
  return SSLConnectionStatusToVersion(
             response_info.ssl_info.connection_status) ==
         SSL_CONNECTION_VERSION_TLS1_3;
}

GURL UpgradeSchemeToCryptographic(const GURL& insecure_url) {
  DCHECK(!insecure_url.SchemeIsCryptographic());
  DCHECK(insecure_url.SchemeIs(url::kHttpScheme) ||
         insecure_url.SchemeIs(url::kWsScheme));

  GURL::Replacements replacements;
  replacements.SetSchemeStr(insecure_url.SchemeIs(url::kHttpScheme)
                                ? url::kHttpsScheme
                                : url::kWssScheme);

  GURL secure_url = insecure_url.ReplaceComponents(replacements);
  DCHECK(secure_url.SchemeIsCryptographic());

  return secure_url;
}

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ContentEncodingType {
  kUnknown = 0,
  kBrotli = 1,
  kGZip = 2,
  kDeflate = 3,
  kZstd = 4,
  kMaxValue = kZstd,
};

ContentEncodingType ToContentEncodingType(SourceStreamType type) {
  switch (type) {
    case SourceStreamType::kBrotli:
      return ContentEncodingType::kBrotli;
    case SourceStreamType::kDeflate:
      return ContentEncodingType::kDeflate;
    case SourceStreamType::kGzip:
      return ContentEncodingType::kGZip;
    case SourceStreamType::kZstd:
      return ContentEncodingType::kZstd;
    case SourceStreamType::kUnknown:
      return ContentEncodingType::kUnknown;
    case SourceStreamType::kNone:
      return ContentEncodingType::kUnknown;
  }
}


// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(HttpRequestSSLUpgradeDecision)
enum class HttpRequestSSLUpgradeDecision {
  // The request was insecure and was not upgraded to use SSL.
  kInsecureNoUpgrade = 0,
  // The request used SSL. It would not have been upgraded if it was insecure.
  kSSLNoUpgrade = 1,
  // The request was insecure but upgraded to use SSL using static data.
  kInsecureStaticUpgrade = 2,
  // The request used SSL. If was insecure, it would have been upgraded using
  // static data.
  kSSLStaticUpgrade = 3,
  // The request was insecure but upgraded to use SSL using dynamic data. It
  // would not have been upgraded using only static data.
  kInsecureDynamicUpgrade = 4,
  // The request used SSL. If it was insecure, it would have been upgraded using
  // dynamic data but not with only static data.
  kSSLDynamicUpgrade = 5,
  kMaxValue = kSSLDynamicUpgrade,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enums.xml:HttpRequestSSLUpgradeDecision)

HttpRequestSSLUpgradeDecision GetMetricForSSLUpgradeDecision(
    SSLUpgradeDecision upgrade_decision,
    bool is_secure) {
  switch (upgrade_decision) {
    case SSLUpgradeDecision::kNoUpgrade:
      return is_secure ? HttpRequestSSLUpgradeDecision::kSSLNoUpgrade
                       : HttpRequestSSLUpgradeDecision::kInsecureNoUpgrade;
    case SSLUpgradeDecision::kStaticUpgrade:
      return is_secure ? HttpRequestSSLUpgradeDecision::kSSLStaticUpgrade
                       : HttpRequestSSLUpgradeDecision::kInsecureStaticUpgrade;
    case SSLUpgradeDecision::kDynamicUpgrade:
      return is_secure ? HttpRequestSSLUpgradeDecision::kSSLDynamicUpgrade
                       : HttpRequestSSLUpgradeDecision::kInsecureDynamicUpgrade;
  }
  NOTREACHED();
}

void RecordSTSHistograms(SSLUpgradeDecision upgrade_decision,
                         bool is_secure,
                         int load_flags) {
  // Embrace the layering violation and only record the histogram for main frame
  // navigations. It's possible to record this outside of net/, but the code is
  // a lot more complicated, and while this flag is deprecated, there are no
  // current plans to remove it. See crbug.com/516499 .
  if (!(load_flags & LOAD_MAIN_FRAME_DEPRECATED)) {
    return;
  }

  UMA_HISTOGRAM_ENUMERATION(
      "Net.HttpRequestSSLUpgradeDecision",
      GetMetricForSSLUpgradeDecision(upgrade_decision, is_secure));
}

bool ClearSiteDataHeaderContainsCookiesOrWildcard(
    const HttpResponseHeaders* headers) {
  size_t iter = 0;
  while (auto maybe_token =
             headers->EnumerateHeader(&iter, kClearSiteDataHeader)) {
    if (maybe_token == kDatatypeCookies || maybe_token == kDatatypeWildcard) {
      return true;
    }
  }
  return false;
}

const scoped_refptr<base::SingleThreadTaskRunner>& TaskRunner(
    net::RequestPriority priority) {
  if (features::kNetTaskSchedulerURLRequestHttpJob.Get()) {
    return net::GetTaskRunner(priority);
  }
  return base::SingleThreadTaskRunner::GetCurrentDefault();
}

bool ShouldBlockAllCookies(PrivacyMode privacy_mode) {
  return privacy_mode == PRIVACY_MODE_ENABLED ||
         privacy_mode == PRIVACY_MODE_ENABLED_WITHOUT_CLIENT_CERTS;
}

}  // namespace

std::unique_ptr<URLRequestJob> URLRequestHttpJob::Create(URLRequest* request) {
  const GURL& url = request->url();

  // URLRequestContext must have been initialized.
  DCHECK(request->context()->http_transaction_factory());
  DCHECK(url.SchemeIsHTTPOrHTTPS() || url.SchemeIsWSOrWSS());

  // GURL accepts hostnames that IsCanonicalizedHostCompliant() rejects (e.g.,
  // "a!b.test", or ones with labels over 63 characters). TransportSecurityState
  // can't canonicalize such hosts, so HSTS entries for parent domains with
  // includeSubdomains don't apply to them. HostResolverManager rejects them,
  // but they could still be sent to a proxy, so reject them here.
  if (!IsCanonicalizedHostCompliant(url.host()) && !url.HostIsIPAddress() &&
      base::FeatureList::IsEnabled(features::kRejectNonCompliantHttpHosts)) {
    return std::make_unique<URLRequestErrorJob>(request, ERR_INVALID_URL);
  }

  SSLUpgradeDecision upgrade_decision = SSLUpgradeDecision::kNoUpgrade;
  if (TransportSecurityState* hsts =
          request->context()->transport_security_state()) {
    upgrade_decision = hsts->GetSSLUpgradeDecision(
        url.GetHost(),
        /*is_top_level_nav=*/
        request->isolation_info().IsOutermostMainFrameRequest(),
        request->net_log());
  }

  // Check for reasons not to return a URLRequestHttpJob. These don't apply to
  // https and wss requests.
  if (!url.SchemeIsCryptographic()) {
    // If the request explicitly has been marked to bypass HSTS, ensure that
    // the request is in no-credential mode so that the http site can't read
    // or set cookies which are shared across http/https, then skip the
    // upgrade.
    if (((request->load_flags() & LOAD_SHOULD_BYPASS_HSTS) ==
         LOAD_SHOULD_BYPASS_HSTS)) {
      CHECK(request->allow_credentials() == false);
    } else {
      // Check for HSTS upgrade.
      if (upgrade_decision != SSLUpgradeDecision::kNoUpgrade) {
        RecordSTSHistograms(upgrade_decision,
                            /*is_secure=*/false, request->load_flags());
        return std::make_unique<URLRequestRedirectJob>(
            request, UpgradeSchemeToCryptographic(url),
            // Use status code 307 to preserve the method, so POST requests
            // work.
            RedirectUtil::ResponseCode::REDIRECT_307_TEMPORARY_REDIRECT,
            "HSTS");
      }
    }

#if BUILDFLAG(IS_ANDROID)
    // Check whether the app allows cleartext traffic to this host, and return
    // ERR_CLEARTEXT_NOT_PERMITTED if not.
    if (request->context()->check_cleartext_permitted() &&
        !android::IsCleartextPermitted(url.host())) {
      RecordSTSHistograms(SSLUpgradeDecision::kNoUpgrade,
                          /*is_secure=*/false, request->load_flags());
      return std::make_unique<URLRequestErrorJob>(request,
                                                  ERR_CLEARTEXT_NOT_PERMITTED);
    }
#endif
  }

  RecordSTSHistograms(upgrade_decision, url.SchemeIsCryptographic(),
                      request->load_flags());
  return base::WrapUnique<URLRequestJob>(new URLRequestHttpJob(
      request, request->context()->http_user_agent_settings()));
}

URLRequestHttpJob::URLRequestHttpJob(
    URLRequest* request,
    const HttpUserAgentSettings* http_user_agent_settings)
    : URLRequestJob(request),
      http_user_agent_settings_(http_user_agent_settings) {
  ResetTimer();
}

URLRequestHttpJob::~URLRequestHttpJob() {
  CHECK(!awaiting_callback_);

  DoneWithRequest(ABORTED);
}

void URLRequestHttpJob::SetPriority(RequestPriority priority) {
  priority_ = priority;
  if (transaction_) {
    transaction_->SetPriority(priority_);
  }
}

void URLRequestHttpJob::Start() {
  DCHECK(!transaction_.get());

  request_info_.url = request_->url();
  request_info_.method = request_->method();

  request_info_.network_isolation_key =
      request_->isolation_info().network_isolation_key();
  request_info_.network_anonymization_key =
      request_->isolation_info().network_anonymization_key();
  request_info_.possibly_top_frame_origin =
      request_->isolation_info().top_frame_origin();
  request_info_.frame_origin = request_->isolation_info().frame_origin();
  request_info_.is_subframe_document_resource =
      request_->isolation_info().request_type() ==
      IsolationInfo::RequestType::kSubFrame;
  request_info_.is_main_frame_navigation =
      request_->isolation_info().IsMainFrameRequest();
  request_info_.initiator = request_->initiator();
  request_info_.load_flags = request_->load_flags();
  request_info_.may_include_credentials = request_->allow_credentials();
  request_info_.priority_incremental = request_->priority_incremental();
  request_info_.secure_dns_policy = request_->secure_dns_policy();
  request_info_.traffic_annotation =
      MutableNetworkTrafficAnnotationTag(request_->traffic_annotation());
  request_info_.socket_tag = request_->socket_tag();
  request_info_.idempotency = request_->GetIdempotency();
#if BUILDFLAG(ENABLE_REPORTING)
  request_info_.reporting_upload_depth = request_->reporting_upload_depth();
#endif
  request_info_.is_shared_resource = request_->is_shared_resource();
  request_info_.target_network = request_->target_network();

  // Privacy mode could still be disabled in SetCookieHeaderAndStart if we are
  // going to send previously saved cookies.
  request_info_.privacy_mode = DeterminePrivacyMode();
  request()->net_log().AddEventWithStringParams(
      NetLogEventType::COMPUTED_PRIVACY_MODE, "privacy_mode",
      PrivacyModeToDebugString(request_info_.privacy_mode));

  // Strip Referer from request_info_.extra_headers to prevent, e.g., plugins
  // from overriding headers that are controlled using other means. Otherwise a
  // plugin could set a referrer although sending the referrer is inhibited.
  request_info_.extra_headers.RemoveHeader(HttpRequestHeaders::kReferer);

  // URLRequest::SetReferrer ensures that we do not send username and password
  // fields in the referrer.
  GURL referrer(request_->referrer());

  // Our consumer should have made sure that this is a safe referrer (e.g. via
  // URLRequestJob::ComputeReferrerForPolicy).
  if (referrer.is_valid()) {
    std::string referer_value = referrer.spec();
    request_info_.extra_headers.SetHeader(HttpRequestHeaders::kReferer,
                                          referer_value);
  }

  request_info_.extra_headers.SetHeaderIfMissing(
      HttpRequestHeaders::kUserAgent,
      http_user_agent_settings_ ? http_user_agent_settings_->GetUserAgent()
                                : std::string());

  AddExtraHeaders();

  if (ShouldAddCookieHeader()) {
    AddCookieHeaderAndStart();
  } else {
    StartTransaction();
  }
}

void URLRequestHttpJob::Kill() {
  weak_factory_.InvalidateWeakPtrs();
#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  if (std::exchange(waiting_for_key_binding_, false)) {
    // `OnKeyBindingReady()` can no longer run, so the wait ends here.
    request_->net_log().EndEvent(NetLogEventType::DBSC_GENERATE_KEY, [] {
      return base::DictValue().Set("restart", false);
    });
  }
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  if (transaction_) {
    DestroyTransaction();
  }
  URLRequestJob::Kill();
}

ConnectionAttempts URLRequestHttpJob::GetConnectionAttempts() const {
  if (transaction_) {
    return transaction_->GetConnectionAttempts();
  }
  return {};
}

void URLRequestHttpJob::CloseConnectionOnDestruction() {
  DCHECK(transaction_);
  transaction_->CloseConnectionOnDestruction();
}

int URLRequestHttpJob::NotifyConnectedCallback(
    base::WeakPtr<URLRequestHttpJob> job,
    const TransportInfo& info,
    CompletionOnceCallback callback) {
  if (!job) {
    return ERR_ABORTED;
  }
  return job->NotifyConnected(info, std::move(callback));
}

PrivacyMode URLRequestHttpJob::DeterminePrivacyMode() const {
  if (!request()->allow_credentials()) {
    // |allow_credentials_| implies LOAD_DO_NOT_SAVE_COOKIES.
    DCHECK(request_->load_flags() & LOAD_DO_NOT_SAVE_COOKIES);

    // TODO(crbug.com/40089326): Client certs should always be
    // affirmatively omitted for these requests.
    return request()->send_client_certs()
               ? PRIVACY_MODE_ENABLED
               : PRIVACY_MODE_ENABLED_WITHOUT_CLIENT_CERTS;
  }

  // Otherwise, check with the delegate if present, or base it off of
  // |URLRequest::DefaultCanUseCookies()| if not.
  // TODO(mmenke): Looks like |URLRequest::DefaultCanUseCookies()| is not too
  // useful, with the network service - remove it.
  NetworkDelegate::PrivacySetting privacy_setting =
      URLRequest::DefaultCanUseCookies()
          ? NetworkDelegate::PrivacySetting::kStateAllowed
          : NetworkDelegate::PrivacySetting::kStateDisallowed;
  if (request_->network_delegate()) {
    privacy_setting =
        request()->network_delegate()->ForcePrivacyMode(*request());
  }
  switch (privacy_setting) {
    case NetworkDelegate::PrivacySetting::kStateAllowed:
      return PRIVACY_MODE_DISABLED;
    case NetworkDelegate::PrivacySetting::kPartitionedStateAllowedOnly:
      return PRIVACY_MODE_ENABLED_PARTITIONED_STATE_ALLOWED;
    case NetworkDelegate::PrivacySetting::kStateDisallowed:
      return PRIVACY_MODE_ENABLED;
  }
  NOTREACHED();
}

void URLRequestHttpJob::NotifyHeadersComplete() {
  DCHECK(!response_info_);
  DCHECK_EQ(0, num_cookie_lines_left_);
  DCHECK(request_->maybe_stored_cookies().empty());

  if (override_response_info_) {
    DCHECK(!transaction_);
    response_info_ = override_response_info_.get();
  } else {
    response_info_ = transaction_->GetResponseInfo();
  }

  ProcessStrictTransportSecurityHeader();
#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  if (MaybeWaitForKeyBinding()) {
    // `OnKeyBindingReady()` continues from here.
    return;
  }
  ProcessDeviceBoundSessionsHeader();
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

  FinishNotifyHeadersComplete();
}

void URLRequestHttpJob::FinishNotifyHeadersComplete() {
  // Clear |set_cookie_access_result_list_| after any processing in case
  // SaveCookiesAndNotifyHeadersComplete is called again.
  request_->set_maybe_stored_cookies(std::move(set_cookie_access_result_list_));

  // The HTTP transaction may be restarted several times for the purposes
  // of sending authorization information. Each time it restarts, we get
  // notified of the headers completion so that we can update the cookie store.
  if (transaction_ && transaction_->IsReadyToRestartForAuth()) {
    // TODO(battre): This breaks the webrequest API for
    // URLRequestTestHTTP.BasicAuthWithCookies
    // where OnBeforeStartTransaction -> OnStartTransaction ->
    // OnBeforeStartTransaction occurs.
    RestartTransactionWithAuth(AuthCredentials());
    return;
  }

  URLRequestJob::NotifyHeadersComplete();
}

void URLRequestHttpJob::DestroyTransaction() {
  DoneWithRequest(ABORTED);
  ResetTransaction();
}

void URLRequestHttpJob::ResetTransaction() {
  CHECK(transaction_);

  total_received_bytes_from_previous_transactions_ +=
      transaction_->GetTotalReceivedBytes();
  total_sent_bytes_from_previous_transactions_ +=
      transaction_->GetTotalSentBytes();
  response_info_ = nullptr;
  transaction_.reset();
  override_response_headers_ = nullptr;
  receive_headers_end_ = base::TimeTicks();
}

void URLRequestHttpJob::StartTransaction() {
  TRACE_EVENT("net", "URLRequestHttpJob::StartTransaction",
              NetLogWithSourceToFlow(request_->net_log()));

  DCHECK(!override_response_info_);

  NetworkDelegate* network_delegate = request()->network_delegate();
  if (network_delegate) {
    OnCallToDelegate(
        NetLogEventType::NETWORK_DELEGATE_BEFORE_START_TRANSACTION);
    int rv = network_delegate->NotifyBeforeStartTransaction(
        request_, request_info_.extra_headers,
        base::BindOnce(&URLRequestHttpJob::NotifyBeforeStartTransactionCallback,
                       weak_factory_.GetWeakPtr()));
    // If an extension blocks the request, we rely on the callback to
    // MaybeStartTransactionInternal().
    if (rv == ERR_IO_PENDING) {
      return;
    }
    MaybeStartTransactionInternal(rv);
    return;
  }
  StartTransactionInternal();
}

void URLRequestHttpJob::NotifyBeforeStartTransactionCallback(
    int result,
    const std::optional<HttpRequestHeaders>& headers) {
  // The request should not have been cancelled or have already completed.
  DCHECK(!is_done());

  if (headers) {
    request_info_.extra_headers = headers.value();
  }
  MaybeStartTransactionInternal(result);
}

void URLRequestHttpJob::MaybeStartTransactionInternal(int result) {
  OnCallToDelegateComplete();
  if (result == OK) {
    StartTransactionInternal();
  } else {
    request_->net_log().AddEventWithStringParams(NetLogEventType::CANCELLED,
                                                 "source", "delegate");
    // Don't call back synchronously to the delegate.
    TaskRunner(priority_)->PostTask(
        FROM_HERE, base::BindOnce(&URLRequestHttpJob::NotifyStartError,
                                  weak_factory_.GetWeakPtr(), result));
  }
}

void URLRequestHttpJob::StartTransactionInternal() {
  DCHECK(!override_response_headers_);

  // NOTE: This method assumes that request_info_ is already setup properly.

  // If we already have a transaction, then we should restart the transaction
  // with auth provided by auth_credentials_.

  int rv = OK;

  // Notify NetworkQualityEstimator, except for requests running under
  // simulated network conditions: their observations would contaminate the
  // global network-quality estimate.
  NetworkQualityEstimator* network_quality_estimator =
      request()->context()->network_quality_estimator();
  if (network_quality_estimator &&
      !HttpTransactionFactoryOverride::DisablesNetworkQualityEstimation(
          request_)) {
    network_quality_estimator->NotifyStartTransaction(*request_);
  }

  if (transaction_.get()) {
    rv = transaction_->RestartWithAuth(
        auth_credentials_, base::BindOnce(&URLRequestHttpJob::OnStartCompleted,
                                          base::Unretained(this)));
    auth_credentials_ = AuthCredentials();
  } else {
    // Use an override factory if one is attached to the request (e.g., for
    // per-tab socket pool isolation). Otherwise, use the context's default.
    HttpTransactionFactory* factory =
        HttpTransactionFactoryOverride::Get(request_);
    if (!factory) {
      factory = request_->context()->http_transaction_factory();
    }
    DCHECK(factory);
    transaction_ = factory->CreateTransaction(priority_);
    CHECK(transaction_);

    if (request_info_.url.SchemeIsWSOrWSS()) {
      base::SupportsUserData::Data* data =
          request_->GetUserData(kWebSocketHandshakeUserDataKey);
      if (data) {
        transaction_->SetWebSocketHandshakeStreamCreateHelper(
            static_cast<WebSocketHandshakeStreamBase::CreateHelper*>(data));
      } else {
        rv = ERR_DISALLOWED_URL_SCHEME;
      }
    }

    if (rv == OK && request_info_.method == "CONNECT") {
      // CONNECT has different kinds of targets than other methods (RFC 9110,
      // section 9.3.6), which are incompatible with URLRequest.
      rv = ERR_METHOD_NOT_SUPPORTED;
    }

    if (rv == OK) {
      transaction_->SetConnectedCallback(
          base::BindRepeating(&URLRequestHttpJob::NotifyConnectedCallback,
                              weak_factory_.GetWeakPtr()));
      transaction_->SetRequestHeadersCallback(request_headers_callback_);
      transaction_->SetEarlyResponseHeadersCallback(
          early_response_headers_callback_);
      transaction_->SetResponseHeadersCallback(response_headers_callback_);
      if (is_shared_dictionary_read_allowed_callback_) {
        transaction_->SetIsSharedDictionaryReadAllowedCallback(
            is_shared_dictionary_read_allowed_callback_);
      }

      rv = transaction_->Start(
          &request_info_,
          base::BindOnce(&URLRequestHttpJob::OnStartCompleted,
                         base::Unretained(this)),
          request_->net_log());
      // A restart for Secure-Session-GenerateKey creates a second transaction.
      // `start_time_` still covers the whole job then.
      if (start_time_.is_null()) {
        start_time_ = base::TimeTicks::Now();
      }
    }
  }

  if (rv == ERR_IO_PENDING) {
    return;
  }

  // The transaction started synchronously, but we need to notify the
  // URLRequest delegate via the message loop.
  TaskRunner(priority_)->PostTask(
      FROM_HERE, base::BindOnce(&URLRequestHttpJob::OnStartCompleted,
                                weak_factory_.GetWeakPtr(), rv));
}

void URLRequestHttpJob::AddExtraHeaders() {
  request_info_.extra_headers.SetAcceptEncodingIfMissing(
      request()->url(), request()->accepted_stream_types(),
      request()->context()->enable_brotli(),
      request()->context()->enable_zstd());

  if (http_user_agent_settings_) {
    // Only add default Accept-Language if the request didn't have it
    // specified.
    std::string accept_language =
        http_user_agent_settings_->GetAcceptLanguage();
    if (!accept_language.empty()) {
      request_info_.extra_headers.SetHeaderIfMissing(
          HttpRequestHeaders::kAcceptLanguage, accept_language);
    }
  }
}

void URLRequestHttpJob::AddCookieHeaderAndStart() {
  TRACE_EVENT("net", "URLRequestHttpJob::AddCookieHeaderAndStart",
              NetLogWithSourceToFlow(request_->net_log()));

  CookieStore* cookie_store = request_->context()->cookie_store();
  DCHECK(cookie_store);
  DCHECK(ShouldAddCookieHeader());
  bool force_ignore_site_for_cookies =
      ShouldForceIgnoreSiteForCookies(*request_);
  if (cookie_store->cookie_access_delegate() &&
      cookie_store->cookie_access_delegate()->ShouldIgnoreSameSiteRestrictions(
          request_->url(), request_->site_for_cookies(),
          request_->isolation_info().top_frame_origin().value_or(
              url::Origin()))) {
    force_ignore_site_for_cookies = true;
  }
  bool is_main_frame_navigation =
      IsolationInfo::RequestType::kMainFrame ==
          request_->isolation_info().request_type() ||
      request_->force_main_frame_for_same_site_cookies();
  CookieOptions::SameSiteCookieContext same_site_context =
      cookie_util::ComputeSameSiteContextForRequest(
          request_->method(), request_->url_chain(),
          request_->site_for_cookies(), request_->initiator(),
          is_main_frame_navigation, force_ignore_site_for_cookies,
          request_->ignore_unsafe_method_for_same_site_lax());

  CookieOptions options = CreateCookieOptions(same_site_context);

  // When `kForceDisablePartitionedCookies` is set on a non-nonced request,
  // omit the partition key so `CookieMonster` does not read or update
  // `LastAccessDate` on partitioned cookies. Keep nonced partition keys intact
  // so `CookieMonster` continues to withhold unpartitioned cookies in nonced
  // contexts (any nonced partitioned cookies are excluded by the delegate).
  const bool omit_partition_key =
      request_->cookie_setting_overrides().Has(
          CookieSettingOverride::kForceDisablePartitionedCookies) &&
      !CookiePartitionKey::HasNonce(request_->cookie_partition_key());
  cookie_store->GetCookieListWithOptionsAsync(
      request_->url(), options,
      omit_partition_key
          ? CookiePartitionKeyCollection()
          : CookiePartitionKeyCollection(request_->cookie_partition_key()),
      base::BindOnce(&URLRequestHttpJob::SetCookieHeaderAndStart,
                     weak_factory_.GetWeakPtr(), options));
}

void URLRequestHttpJob::SetCookieHeaderAndStart(
    const CookieOptions& options,
    const CookieAccessResultList& cookies_with_access_result_list,
    const CookieAccessResultList& excluded_list) {
  TRACE_EVENT("net", "URLRequestHttpJob::SetCookieHeaderAndStart",
              NetLogWithSourceToFlow(request_->net_log()));

  DCHECK(request_->maybe_sent_cookies().empty());

  CookieAccessResultList maybe_included_cookies =
      cookies_with_access_result_list;
  CookieAccessResultList excluded_cookies = excluded_list;

  if (ShouldBlockAllCookies(request_info_.privacy_mode)) {
    // If cookies are blocked (without our needing to consult the delegate),
    // we move them to `excluded_cookies` and ensure that they have the
    // correct exclusion reason.
    excluded_cookies.insert(
        excluded_cookies.end(),
        std::make_move_iterator(maybe_included_cookies.begin()),
        std::make_move_iterator(maybe_included_cookies.end()));
    maybe_included_cookies.clear();
    for (auto& cookie : excluded_cookies) {
      cookie.access_result.status.AddExclusionReason(
          CookieInclusionStatus::ExclusionReason::EXCLUDE_USER_PREFERENCES);
    }
  } else {
    // Consult the delegate to ensure that they have the correct exclusion
    // reason.
    AnnotateAndMoveUserBlockedCookies(maybe_included_cookies, excluded_cookies);
  }

  if (!maybe_included_cookies.empty()) {
    std::string cookie_line =
        CanonicalCookie::BuildCookieLine(maybe_included_cookies);
    request_info_.extra_headers.SetHeader(HttpRequestHeaders::kCookie,
                                          cookie_line);

    size_t n_partitioned_cookies = 0;

    // TODO(crbug.com/40110557): Reduce the number of times the cookie list
    // is iterated over. Get metrics for every cookie which is included.
    for (const auto& c : maybe_included_cookies) {
      bool request_is_secure = request_->url().SchemeIsCryptographic();
      CookieSourceScheme cookie_scheme = c.cookie.SourceScheme();
      CookieRequestScheme cookie_request_schemes;

      switch (cookie_scheme) {
        case CookieSourceScheme::kSecure:
          cookie_request_schemes =
              request_is_secure
                  ? CookieRequestScheme::kSecureSetSecureRequest
                  : CookieRequestScheme::kSecureSetNonsecureRequest;
          break;

        case CookieSourceScheme::kNonSecure:
          cookie_request_schemes =
              request_is_secure
                  ? CookieRequestScheme::kNonsecureSetSecureRequest
                  : CookieRequestScheme::kNonsecureSetNonsecureRequest;
          break;

        case CookieSourceScheme::kUnset:
          cookie_request_schemes = CookieRequestScheme::kUnsetCookieScheme;
          break;
      }

      UMA_HISTOGRAM_ENUMERATION("Cookie.CookieSchemeRequestScheme",
                                cookie_request_schemes);
      if (c.cookie.IsPartitioned()) {
        ++n_partitioned_cookies;
      }
    }

    if (ShouldRecordPartitionedCookieUsage()) {
      base::UmaHistogramCounts100("Cookie.PartitionedCookiesInRequest",
                                  n_partitioned_cookies);
    }
  }

  CookieAccessResultList maybe_sent_cookies = std::move(excluded_cookies);
  maybe_sent_cookies.insert(
      maybe_sent_cookies.end(),
      std::make_move_iterator(maybe_included_cookies.begin()),
      std::make_move_iterator(maybe_included_cookies.end()));
  maybe_included_cookies.clear();

  if (request_->net_log().IsCapturing()) {
    for (const auto& cookie_with_access_result : maybe_sent_cookies) {
      request_->net_log().AddEvent(
          NetLogEventType::COOKIE_INCLUSION_STATUS,
          [&](NetLogCaptureMode capture_mode) {
            return CookieInclusionStatusNetLogParams(
                "send", cookie_with_access_result.cookie.Name(),
                cookie_with_access_result.cookie.Domain(),
                cookie_with_access_result.cookie.Path(),
                cookie_with_access_result.cookie.PartitionKey(),
                cookie_with_access_result.access_result.status, capture_mode);
          });
    }
  }

  request_->set_maybe_sent_cookies(std::move(maybe_sent_cookies));

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  // Check if the right device bound cookies are set for the request, see
  // https://wicg.github.io/dbsc/ for specification.
  device_bound_sessions::SessionService* service =
      request_->context()->device_bound_session_service();
  if (service) {
    device_bound_sessions::DbscRequest request(request_);
    std::optional<device_bound_sessions::SessionService::DeferralParams>
        deferral = service->ShouldDefer(request, &request_info_.extra_headers);
    // If the request needs to be deferred while waiting for refresh, do not
    // start the transaction at this time. This may also kick off a refresh.
    if (deferral) {
      device_bound_session_deferral_count_++;
      if (device_bound_session_deferral_count_ == 1) {
        device_bound_session_first_deferral_ = base::TimeTicks::Now();
      }
      service->DeferRequestForRefresh(
          request, *deferral,
          // restart with new cookies callback
          base::BindOnce(&URLRequestHttpJob::RestartTransactionForRefresh,
                         weak_factory_.GetWeakPtr(), *deferral));
      return;
    }

    base::UmaHistogramCounts100("Net.DeviceBoundSessions.RequestDeferralCount",
                                device_bound_session_deferral_count_);
    device_bound_sessions::SessionUsage max_usage =
        net::device_bound_sessions::GetMaxUsage(
            request_->device_bound_session_usage());
    base::UmaHistogramEnumeration(
        "Net.DeviceBoundSessions.RequestDeferralDecision3", max_usage);
    if (device_bound_session_deferral_count_ > 0) {
      base::UmaHistogramTimes(
          "Net.DeviceBoundSessions.TotalRequestDeferredDuration",
          base::TimeTicks::Now() - device_bound_session_first_deferral_);
    }

    if (device_bound_sessions::IsInScope(max_usage)) {
      bool was_deferred =
          (max_usage == device_bound_sessions::SessionUsage::kDeferred);
      base::UmaHistogramBoolean(
          "Net.DeviceBoundSessions.InScopeRequestWasDeferred", was_deferred);
      if (request_info_.is_main_frame_navigation) {
        base::UmaHistogramBoolean(
            "Net.DeviceBoundSessions.InScopeNavigationRequestWasDeferred",
            was_deferred);
      }
    }
  }
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

  StartTransaction();
}

void URLRequestHttpJob::AnnotateAndMoveUserBlockedCookies(
    CookieAccessResultList& maybe_included_cookies,
    CookieAccessResultList& excluded_cookies) const {
  DCHECK(!ShouldBlockAllCookies(request_info_.privacy_mode))
      << request_info_.privacy_mode;

  bool can_get_cookies = URLRequest::DefaultCanUseCookies();
  if (request()->network_delegate()) {
    can_get_cookies =
        request()->network_delegate()->AnnotateAndMoveUserBlockedCookies(
            *request(), maybe_included_cookies, excluded_cookies);
  }

  if (!can_get_cookies) {
    request()->net_log().AddEvent(
        NetLogEventType::COOKIE_GET_BLOCKED_BY_NETWORK_DELEGATE);
  }
}

void URLRequestHttpJob::SaveCookiesAndNotifyHeadersComplete(int result) {
  DCHECK(set_cookie_access_result_list_.empty());
  // TODO(crbug.com/40753971): Turn this CHECK into DCHECK once the
  // investigation is done.
  CHECK_EQ(0, num_cookie_lines_left_);

  // End of the call started in OnStartCompleted.
  OnCallToDelegateComplete();

  if (result != OK) {
    request_->net_log().AddEventWithStringParams(NetLogEventType::CANCELLED,
                                                 "source", "delegate");
    NotifyStartError(result);
    return;
  }

  CookieStore* cookie_store = request_->context()->cookie_store();

  if ((request_info_.load_flags & LOAD_DO_NOT_SAVE_COOKIES) || !cookie_store) {
    NotifyHeadersComplete();
    return;
  }

  HttpResponseHeaders* headers = GetResponseHeaders();

  // If we're clearing the cookies as part of a clear-site-data header we must
  // not also write new ones in the same response.
  bool clear_site_data_prevents_cookies_from_being_stored =
      ClearSiteDataHeaderContainsCookiesOrWildcard(headers);

  std::optional<base::Time> server_time = GetResponseHeaders()->GetDateValue();

  bool force_ignore_site_for_cookies =
      ShouldForceIgnoreSiteForCookies(*request_);
  if (cookie_store->cookie_access_delegate() &&
      cookie_store->cookie_access_delegate()->ShouldIgnoreSameSiteRestrictions(
          request_->url(), request_->site_for_cookies(),
          request_->isolation_info().top_frame_origin().value_or(
              url::Origin()))) {
    force_ignore_site_for_cookies = true;
  }
  bool is_main_frame_navigation =
      IsolationInfo::RequestType::kMainFrame ==
          request_->isolation_info().request_type() ||
      request_->force_main_frame_for_same_site_cookies();
  CookieOptions::SameSiteCookieContext same_site_context =
      cookie_util::ComputeSameSiteContextForResponse(
          request_->url_chain(), request_->site_for_cookies(),
          request_->initiator(), is_main_frame_navigation,
          force_ignore_site_for_cookies);

  CookieOptions options = CreateCookieOptions(same_site_context);

  // Set all cookies, without waiting for them to be set. Any subsequent
  // read will see the combined result of all cookie operation.
  const std::string_view name("Set-Cookie");
  std::optional<std::string_view> cookie_string_view;
  size_t iter = 0;

  // NotifyHeadersComplete needs to be called once and only once after the
  // list has been fully processed, and it can either be called in the
  // callback or after the loop is called, depending on how the last element
  // was handled. |num_cookie_lines_left_| keeps track of how many async
  // callbacks are currently out (starting from 1 to make sure the loop runs
  // all the way through before trying to exit). If there are any callbacks
  // still waiting when the loop ends, then NotifyHeadersComplete will be
  // called when it reaches 0 in the callback itself.
  num_cookie_lines_left_ = 1;
  while ((cookie_string_view = headers->EnumerateHeader(&iter, name))) {
    // Will need a copy of the string on all paths, so go ahead and make on now.
    std::string cookie_string(*cookie_string_view);
    CookieInclusionStatus returned_status;

    num_cookie_lines_left_++;

    std::unique_ptr<CanonicalCookie> cookie = CanonicalCookie::Create(
        request_->url(), cookie_string, base::Time::Now(), server_time,
        request_->cookie_partition_key(), CookieSourceType::kHTTP,
        &returned_status);

    // Log if the resulting cookie is partitioned, if a cookie was created.
    if (cookie) {
      base::UmaHistogramBoolean("Cookie.SetCookieContainsPartitioned",
                                cookie->IsPartitioned());
    }

    std::optional<CanonicalCookie> cookie_to_return = std::nullopt;
    if (returned_status.IsInclude()) {
      DCHECK(cookie);
      // Make a copy of the cookie if we successfully made one.
      cookie_to_return = *cookie;
    }

    // Check cookie accessibility with cookie_settings.
    if (cookie && !CanSetCookie(*cookie, &options, &returned_status)) {
      // Cookie allowed by cookie_settings checks could be blocked explicitly,
      // e.g. via Android Webview APIs, we need to manually add exclusion reason
      // in this case.
      if (returned_status.IsInclude()) {
        returned_status.AddExclusionReason(
            CookieInclusionStatus::ExclusionReason::EXCLUDE_USER_PREFERENCES);
      }
    }
    if (clear_site_data_prevents_cookies_from_being_stored) {
      returned_status.AddExclusionReason(
          CookieInclusionStatus::ExclusionReason::EXCLUDE_FAILURE_TO_STORE);
    }
    if (!returned_status.IsInclude()) {
      OnSetCookieResult(options, cookie_to_return, std::move(cookie_string),
                        CookieAccessResult(returned_status));
      continue;
    }
    CookieAccessResult cookie_access_result(returned_status);
    cookie_store->SetCanonicalCookieAsync(
        std::move(cookie), request_->url(), options,
        base::BindOnce(&URLRequestHttpJob::OnSetCookieResult,
                       weak_factory_.GetWeakPtr(), options, cookie_to_return,
                       std::move(cookie_string)),
        std::move(cookie_access_result));
  }
  // Removing the 1 that |num_cookie_lines_left| started with, signifing that
  // loop has been exited.
  num_cookie_lines_left_--;

  if (num_cookie_lines_left_ == 0) {
    NotifyHeadersComplete();
  }
}

void URLRequestHttpJob::OnSetCookieResult(const CookieOptions& options,
                                          std::optional<CanonicalCookie> cookie,
                                          std::string cookie_string,
                                          CookieAccessResult access_result) {
  if (request_->net_log().IsCapturing()) {
    request_->net_log().AddEvent(
        NetLogEventType::COOKIE_INCLUSION_STATUS,
        [&](NetLogCaptureMode capture_mode) {
          return CookieInclusionStatusNetLogParams(
              cookie && cookie->IsExpired(base::Time::Now()) ? "expire"
                                                             : "store",
              cookie ? cookie.value().Name() : "",
              cookie ? cookie.value().Domain() : "",
              cookie ? cookie.value().Path() : "",
              cookie ? cookie.value().PartitionKey() : std::nullopt,
              access_result.status, capture_mode);
        });
  }

  set_cookie_access_result_list_.emplace_back(
      std::move(cookie), std::move(cookie_string), access_result);

  num_cookie_lines_left_--;

  // If all the cookie lines have been handled, |set_cookie_access_result_list_|
  // now reflects the result of all Set-Cookie lines, and the request can be
  // continued.
  if (num_cookie_lines_left_ == 0) {
    NotifyHeadersComplete();
  }
}

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
device_bound_sessions::SessionService*
URLRequestHttpJob::GetSessionServiceForResponse() {
  DCHECK(response_info_);
  const SSLInfo& ssl_info = response_info_->ssl_info;
  // Do not process DBSC headers on connections with certificate errors.
  if (!ssl_info.is_valid() || IsCertStatusError(ssl_info.cert_status)) {
    return nullptr;
  }

  return request_->context()->device_bound_session_service();
}

void URLRequestHttpJob::ProcessDeviceBoundSessionsHeader() {
  device_bound_sessions::SessionService* service =
      GetSessionServiceForResponse();
  if (!service) {
    return;
  }

  device_bound_sessions::DbscRequest request(request_);
  service->HandleResponseHeaders(request, GetResponseHeaders());
}

bool URLRequestHttpJob::MaybeWaitForKeyBinding() {
  // A job sends its request again at most once, so a server that keeps asking
  // for a key can't cause a loop.
  if (restarted_for_key_binding_) {
    return false;
  }

  // An identity provider asks for a key with a 401. The HTTP cache never stores
  // a 401, and no other request can use the cache entry while this job holds
  // the response, so no other request reads the response that
  // `OnKeyBindingReady()` drops.
  if (GetResponseHeaders()->response_code() != HTTP_UNAUTHORIZED) {
    return false;
  }

  // Key generation is for HTTP requests to an identity provider. A WebSocket
  // handshake is not sent again with a key.
  if (request_info_.url.SchemeIsWSOrWSS()) {
    return false;
  }

  // Sending the request again replays the upload body, which a streaming body
  // can't do.
  if (request_info_.upload_data_stream &&
      request_info_.upload_data_stream->has_null_source()) {
    return false;
  }

  device_bound_sessions::SessionService* service =
      GetSessionServiceForResponse();
  if (!service) {
    return false;
  }

  device_bound_sessions::DbscRequest request(request_);
  if (!service->HandleGenerateKeyHeader(
          request, *GetResponseHeaders(),
          base::BindOnce(&URLRequestHttpJob::OnKeyBindingReady,
                         weak_factory_.GetWeakPtr()))) {
    return false;
  }

  waiting_for_key_binding_ = true;
  request_->net_log().BeginEvent(NetLogEventType::DBSC_GENERATE_KEY);
  return true;
}
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

void URLRequestHttpJob::ProcessStrictTransportSecurityHeader() {
  DCHECK(response_info_);
  TransportSecurityState* security_state =
      request_->context()->transport_security_state();
  const SSLInfo& ssl_info = response_info_->ssl_info;

  // Only accept HSTS headers on HTTPS connections that have no
  // certificate errors.
  if (!ssl_info.is_valid() || IsCertStatusError(ssl_info.cert_status) ||
      !security_state) {
    return;
  }

  // Don't accept HSTS headers when the hostname is an IP address.
  if (request_info_.url.HostIsIPAddress()) {
    return;
  }

  // Don't accept HSTS headers for localhost. (crbug.com/41251622)
  if (IsLocalHostname(request_info_.url.GetHost()) &&
      base::FeatureList::IsEnabled(features::kIgnoreHSTSForLocalhost)) {
    return;
  }

  // http://tools.ietf.org/html/draft-ietf-websec-strict-transport-sec:
  //
  //   If a UA receives more than one STS header field in a HTTP response
  //   message over secure transport, then the UA MUST process only the
  //   first such header field.
  HttpResponseHeaders* headers = GetResponseHeaders();
  std::optional<std::string_view> value;
  if ((value =
           headers->EnumerateHeader(nullptr, "Strict-Transport-Security"))) {
    security_state->AddHSTSHeader(request_info_.url.GetHost(), *value);
  }
}

void URLRequestHttpJob::OnStartCompleted(int result) {
  TRACE_EVENT0(NetTracingCategory(), "URLRequestHttpJob::OnStartCompleted");
  RecordTimer();

  // If the job is done (due to cancellation), can just ignore this
  // notification.
  if (done_) {
    return;
  }

  receive_headers_end_ = base::TimeTicks::Now();

  const URLRequestContext* context = request_->context();

  if (transaction_ && transaction_->GetResponseInfo()) {
    const SSLInfo& ssl_info = transaction_->GetResponseInfo()->ssl_info;
    if (!IsCertificateError(result)) {
      LogTrustAnchor(ssl_info);
    }
  }

  if (transaction_ && transaction_->GetResponseInfo()) {
    SetProxyChain(transaction_->GetResponseInfo()->proxy_chain);
  }

  if (result == OK) {
    scoped_refptr<HttpResponseHeaders> headers = GetResponseHeaders();

    NetworkDelegate* network_delegate = request()->network_delegate();
    if (network_delegate) {
      // Note that |this| may not be deleted until
      // |URLRequestHttpJob::OnHeadersReceivedCallback()| or
      // |NetworkDelegate::URLRequestDestroyed()| has been called.
      OnCallToDelegate(NetLogEventType::NETWORK_DELEGATE_HEADERS_RECEIVED);
      preserve_fragment_on_redirect_url_ = std::nullopt;
      IPEndPoint endpoint;
      if (transaction_) {
        transaction_->GetRemoteEndpoint(&endpoint);
      }

      // ssl_info is not a reference because there's no way of avoiding copy
      // when constructing optional without move.
      std::optional<net::SSLInfo> ssl_info;
      if (transaction_ && transaction_->GetResponseInfo()) {
        ssl_info = transaction_->GetResponseInfo()->ssl_info;
      }
      // The NetworkDelegate must watch for OnRequestDestroyed and not modify
      // any of the arguments after it's called.
      // TODO(mattm): change the API to remove the out-params and take the
      // results as params of the callback.
      int error = network_delegate->NotifyHeadersReceived(
          request_,
          base::BindOnce(&URLRequestHttpJob::OnHeadersReceivedCallback,
                         weak_factory_.GetWeakPtr()),
          headers.get(), &override_response_headers_, endpoint,
          &preserve_fragment_on_redirect_url_, ssl_info);
      if (error != OK) {
        if (error == ERR_IO_PENDING) {
          awaiting_callback_ = true;
        } else {
          request_->net_log().AddEventWithStringParams(
              NetLogEventType::CANCELLED, "source", "delegate");
          OnCallToDelegateComplete();
          NotifyStartError(error);
        }
        return;
      }
    }

    SaveCookiesAndNotifyHeadersComplete(OK);
  } else if (IsCertificateError(result)) {
    // We encountered an SSL certificate error.
    // Maybe overridable, maybe not. Ask the delegate to decide.
    TransportSecurityState* state = context->transport_security_state();
    NotifySSLCertificateError(
        result, transaction_->GetResponseInfo()->ssl_info,
        state->ShouldSSLErrorsBeFatal(request_info_.url.GetHost()) &&
            result != ERR_CERT_KNOWN_INTERCEPTION_BLOCKED);
  } else if (result == ERR_SSL_CLIENT_AUTH_CERT_NEEDED) {
    NotifyCertificateRequested(
        transaction_->GetResponseInfo()->cert_request_info.get());
  } else if (result == ERR_LOCAL_NETWORK_PERMISSION_MISSING) {
    NotifyPlatformLocalNetworkAccessPermissionRequired();
  } else if (result == ERR_DNS_NAME_HTTPS_ONLY) {
    // If DNS indicated the name is HTTPS-only, synthesize a redirect to either
    // HTTPS or WSS.
    DCHECK(!request_->url().SchemeIsCryptographic());

    base::Time request_time =
        transaction_ && transaction_->GetResponseInfo()
            ? transaction_->GetResponseInfo()->request_time
            : base::Time::Now();
    DestroyTransaction();
    override_response_info_ = std::make_unique<HttpResponseInfo>();
    override_response_info_->request_time = request_time;

    override_response_info_->headers = RedirectUtil::SynthesizeRedirectHeaders(
        UpgradeSchemeToCryptographic(request_->url()),
        RedirectUtil::ResponseCode::REDIRECT_307_TEMPORARY_REDIRECT, "DNS",
        request_->extra_request_headers());
    NetLogResponseHeaders(
        request_->net_log(),
        NetLogEventType::URL_REQUEST_FAKE_RESPONSE_HEADERS_CREATED,
        override_response_info_->headers.get());

    NotifyHeadersComplete();
  } else {
    // Even on an error, there may be useful information in the response
    // info (e.g. whether there's a cached copy).
    if (transaction_.get()) {
      response_info_ = transaction_->GetResponseInfo();
    }
    NotifyStartError(result);
  }
}

void URLRequestHttpJob::OnHeadersReceivedCallback(int result) {
  // The request should not have been cancelled or have already completed.
  DCHECK(!is_done());

  awaiting_callback_ = false;

  SaveCookiesAndNotifyHeadersComplete(result);
}

void URLRequestHttpJob::OnReadCompleted(int result) {
  TRACE_EVENT0(NetTracingCategory(), "URLRequestHttpJob::OnReadCompleted");
  read_in_progress_ = false;

  DCHECK_NE(ERR_IO_PENDING, result);

  if (ShouldFixMismatchedContentLength(result)) {
    result = OK;
  }

  // EOF or error, done with this job.
  if (result <= 0) {
    DoneWithRequest(FINISHED);
  }

  ReadRawDataComplete(result);
}

void URLRequestHttpJob::RestartTransaction() {
  TRACE_EVENT("net", "URLRequestHttpJob::RestartTransaction",
              NetLogWithSourceToFlow(request_->net_log()));

  DCHECK(!override_response_info_);

  // These will be reset in OnStartCompleted.
  response_info_ = nullptr;
  override_response_headers_ = nullptr;  // See https://crbug.com/801237.
  receive_headers_end_ = base::TimeTicks();

  // Update the cookies, since the cookie store may have been updated from the
  // headers in the 401/407. Since cookies were already appended to
  // extra_headers, we need to strip them out before adding them again.
  request_info_.extra_headers.RemoveHeader(HttpRequestHeaders::kCookie);

  // TODO(https://crbug.com/968327/): This is weird, as all other clearing is at
  // the URLRequest layer. Should this call into URLRequest so it can share
  // logic at that layer with SetAuth()?
  request_->set_maybe_sent_cookies({});
  request_->set_maybe_stored_cookies({});

  if (ShouldAddCookieHeader()) {
    // Since `request_->isolation_info()` hasn't changed, we don't need to
    // recompute the cookie partition key.
    AddCookieHeaderAndStart();
  } else {
    StartTransaction();
  }
}

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
void URLRequestHttpJob::RestartTransactionForRefresh(
    const device_bound_sessions::SessionService::DeferralParams&
        deferral_params,
    device_bound_sessions::RefreshResult result) {
  // Some deferrals are not associated with a particular session
  // (e.g. session service initialization).
  if (deferral_params.session_id.has_value()) {
    request_->AddDeviceBoundSessionDeferral(
        device_bound_sessions::SessionKey{
            SchemefulSite(device_bound_sessions::DbscRequest(request_).url()),
            *deferral_params.session_id},
        result);
  }

  RestartTransaction();
}

void URLRequestHttpJob::OnKeyBindingReady(
    device_bound_sessions::SessionErrorOr<std::string> binding_statement) {
  // The service never replies before `HandleGenerateKeyHeader()` returns.
  CHECK(std::exchange(waiting_for_key_binding_, false));
  request_->net_log().EndEvent(NetLogEventType::DBSC_GENERATE_KEY, [&] {
    return base::DictValue().Set("restart", binding_statement.has_value());
  });

  if (!binding_statement) {
    // There is no key to send, so deliver the response as if it hadn't asked
    // for one.
    ProcessDeviceBoundSessionsHeader();
    FinishNotifyHeadersComplete();
    return;
  }

  // Send the request again with the key binding. The response that asked for
  // the key is dropped: it never reaches the `URLRequest`, and its body isn't
  // read. Like on an auth restart, its cookies are already stored and are sent
  // with the new request. Unlike on an auth restart, its other DBSC headers are
  // not processed. A Secure-Session-Challenge on it is lost, for example.
  //
  // The header, the cache bypass and `restarted_for_key_binding_` all live on
  // this job, so they end with this hop and a redirect doesn't inherit them.
  restarted_for_key_binding_ = true;
  // TODO(crbug.com/481629977): DevTools shows the first request's raw headers,
  // which lack this header, because `URLLoader` reports raw request headers
  // only once per hop.
  request_info_.extra_headers.SetHeader("Secure-Session-KeyBinding",
                                        std::move(*binding_statement));
  request_info_.load_flags |= LOAD_BYPASS_CACHE;

  // This needs a new transaction. `HttpTransaction::RestartWithAuth()` only
  // works after an auth challenge, and `DestroyTransaction()` would also end
  // the job.
  ResetTransaction();
  // As in `URLRequest::PrepareToRestart()`, the request reports no proxy until
  // the new transaction has a response.
  SetProxyChain(ProxyChain());
  // Nothing reports the dropped response's Set-Cookie results.
  set_cookie_access_result_list_.clear();
  // The new request counts its own deferrals for session refreshes.
  device_bound_session_deferral_count_ = 0;
  device_bound_session_first_deferral_ = base::TimeTicks();
  ResetTimer();
  RestartTransaction();
}
#endif

void URLRequestHttpJob::RestartTransactionWithAuth(
    const AuthCredentials& credentials) {
  auth_credentials_ = credentials;
  ResetTimer();
  RestartTransaction();
}

void URLRequestHttpJob::SetUpload(UploadDataStream* upload) {
  DCHECK(!transaction_.get() && !override_response_info_)
      << "cannot change once started";
  request_info_.upload_data_stream = upload;
}

void URLRequestHttpJob::SetExtraRequestHeaders(
    const HttpRequestHeaders& headers) {
  DCHECK(!transaction_.get() && !override_response_info_)
      << "cannot change once started";
  request_info_.extra_headers = headers;
}

LoadState URLRequestHttpJob::GetLoadState() const {
  return transaction_.get() ? transaction_->GetLoadState() : LOAD_STATE_IDLE;
}

bool URLRequestHttpJob::GetMimeType(std::string* mime_type) const {
  DCHECK(transaction_.get() || override_response_info_);

  if (!response_info_) {
    return false;
  }

  HttpResponseHeaders* headers = GetResponseHeaders();
  if (!headers) {
    return false;
  }
  return headers->GetMimeType(mime_type);
}

bool URLRequestHttpJob::GetCharset(std::string* charset) {
  DCHECK(transaction_.get() || override_response_info_);

  if (!response_info_) {
    return false;
  }

  return GetResponseHeaders()->GetCharset(charset);
}

void URLRequestHttpJob::GetClientSideContentDecodingTypes(
    std::vector<SourceStreamType>* types) const {
  CHECK(types);
  *types = client_side_content_decoding_types_;
}

void URLRequestHttpJob::GetResponseInfo(HttpResponseInfo* info) {
  if (override_response_info_) {
    DCHECK(!transaction_.get());
    *info = *override_response_info_;
    return;
  }

  if (response_info_) {
    DCHECK(transaction_.get());

    *info = *response_info_;
    if (override_response_headers_.get()) {
      info->headers = override_response_headers_;
    }
  }
}

void URLRequestHttpJob::GetLoadTimingInfo(
    LoadTimingInfo* load_timing_info) const {
  // If haven't made it far enough to receive any headers, don't return
  // anything. This makes for more consistent behavior in the case of errors.
  if (!transaction_ || receive_headers_end_.is_null()) {
    return;
  }
  if (transaction_->GetLoadTimingInfo(load_timing_info)) {
    load_timing_info->receive_headers_end = receive_headers_end_;
  }
}

void URLRequestHttpJob::PopulateLoadTimingInternalInfo(
    LoadTimingInternalInfo* load_timing_internal_info) const {
  if (transaction_) {
    transaction_->PopulateLoadTimingInternalInfo(load_timing_internal_info);
  }
}

bool URLRequestHttpJob::GetTransactionRemoteEndpoint(
    IPEndPoint* endpoint) const {
  if (!transaction_) {
    return false;
  }

  return transaction_->GetRemoteEndpoint(endpoint);
}

int URLRequestHttpJob::GetResponseCode() const {
  DCHECK(transaction_.get());

  if (!response_info_) {
    return -1;
  }

  return GetResponseHeaders()->response_code();
}

void URLRequestHttpJob::PopulateNetErrorDetails(
    NetErrorDetails* details) const {
  if (!transaction_) {
    return;
  }
  return transaction_->PopulateNetErrorDetails(details);
}

std::unique_ptr<SourceStream> URLRequestHttpJob::SetUpSourceStream() {
  DCHECK(transaction_.get());
  if (!response_info_) {
    return nullptr;
  }

  std::unique_ptr<SourceStream> upstream = URLRequestJob::SetUpSourceStream();

  HttpResponseHeaders* headers = GetResponseHeaders();
  std::vector<SourceStreamType> types =
      FilterSourceStream::GetContentEncodingTypes(*headers);

  if (types.size() > kMaxNestedSourceStreamDepth) {
    return nullptr;
  }

  if (request()->client_side_content_decoding_enabled() &&
      !headers->HasHeader("use-as-dictionary")) {
    // When client side content encoding is enabled, the client will decode the
    // body. So returns the original stream.
    //
    // Currently, the write logic for SharedDictionary assumes that the
    // dictionary itself is not compressed when it reaches
    // network::CorsURLLoader::OnReceiveResponse. Therefore, if there is a
    // possibility that the response will be used as a dictionary, meaning the
    // use-as-dictionary header is set, we will decode it within
    // URLRequestHttpJob.
    client_side_content_decoding_types_ = std::move(types);
    return upstream;
  }
  // Note: If multiple encoding types were specified, this only records the last
  // encoding type.
  UMA_HISTOGRAM_ENUMERATION(
      "Net.ContentEncodingType2",
      ToContentEncodingType(types.empty() ? SourceStreamType::kNone
                                          : types[0]));
  return FilterSourceStream::CreateDecodingSourceStream(std::move(upstream),
                                                        types);
}

bool URLRequestHttpJob::CopyFragmentOnRedirect(const GURL& location) const {
  // Allow modification of reference fragments by default, unless
  // |preserve_fragment_on_redirect_url_| is set and equal to the redirect URL.
  return !preserve_fragment_on_redirect_url_.has_value() ||
         preserve_fragment_on_redirect_url_ != location;
}

bool URLRequestHttpJob::IsSafeRedirect(const GURL& location) {
  // When the caller has indicated all redirects should be treated as safe,
  // skip the scheme check. The caller is responsible for filtering unsafe
  // redirects (e.g., returning an opaque-redirect response instead of
  // following the redirect).
  if (request_->treat_all_redirects_as_safe()) {
    return true;
  }

  // HTTP is always safe.
  // TODO(pauljensen): Remove once crbug.com/146591 is fixed.
  if (location.is_valid() &&
      (location.GetScheme() == "http" || location.GetScheme() == "https")) {
    return true;
  }
  // Query URLRequestJobFactory as to whether |location| would be safe to
  // redirect to.
  return request_->context()->job_factory() &&
         request_->context()->job_factory()->IsSafeRedirectTarget(location);
}

bool URLRequestHttpJob::NeedsAuth() {
  if (!transaction_.get()) {
    // If we synthesized a redirect (for `DNS_NAME_HTTPS_ONLY`, e.g.), we aren't
    // guaranteed to have a transaction here.
    return false;
  }
  int code = GetResponseCode();
  if (code == -1) {
    return false;
  }

  // Check if we need either Proxy or WWW Authentication. This could happen
  // because we either provided no auth info, or provided incorrect info.
  switch (code) {
    case 407:
      if (proxy_auth_state_ == AUTH_STATE_CANCELED) {
        return false;
      }
      proxy_auth_state_ = AUTH_STATE_NEED_AUTH;
      return true;
    case 401:
      if (server_auth_state_ == AUTH_STATE_CANCELED) {
        return false;
      }
      server_auth_state_ = AUTH_STATE_NEED_AUTH;
      return true;
  }
  return false;
}

bool URLRequestHttpJob::NeedsRetryWithStorageAccess() {
  // The request is retryable if the Origin header was provided and matches the
  // `Activate-Storage-Access` response header, the request may include cookies,
  // and the prior request had the appropriate status without any of the
  // storage-access-related overrides.
  //
  // Note: we use the Origin header's value directly, rather than
  // `request_.initiator()`, because the header may be "null" in some cases.
  return request_->response_headers() &&
         request_->response_headers()->HasStorageAccessRetryHeader(
             base::OptionalToPtr(request_info_.extra_headers.GetHeader(
                 HttpRequestHeaders::kOrigin))) &&
         ShouldAddCookieHeader() &&
         request_->storage_access_status() ==
             cookie_util::StorageAccessStatus::kInactive &&
         !request_->cookie_setting_overrides().Has(
             CookieSettingOverride::kStorageAccessGrantEligible) &&
         !request_->cookie_setting_overrides().Has(
             CookieSettingOverride::kStorageAccessGrantEligibleViaHeader);
}

void URLRequestHttpJob::SetSharedDictionaryGetter(
    SharedDictionaryGetter dictionary_getter) {
  CHECK(!request_info_.dictionary_getter);
  request_info_.dictionary_getter = std::move(dictionary_getter);
}

std::unique_ptr<AuthChallengeInfo> URLRequestHttpJob::GetAuthChallengeInfo() {
  DCHECK(transaction_.get());
  DCHECK(response_info_);

  // sanity checks:
  DCHECK(proxy_auth_state_ == AUTH_STATE_NEED_AUTH ||
         server_auth_state_ == AUTH_STATE_NEED_AUTH);
  DCHECK((GetResponseHeaders()->response_code() == HTTP_UNAUTHORIZED) ||
         (GetResponseHeaders()->response_code() ==
          HTTP_PROXY_AUTHENTICATION_REQUIRED));

  if (!response_info_->auth_challenge.has_value()) {
    return nullptr;
  }
  return std::make_unique<AuthChallengeInfo>(
      response_info_->auth_challenge.value());
}

void URLRequestHttpJob::SetAuth(const AuthCredentials& credentials) {
  DCHECK(transaction_.get());

  // Proxy gets set first, then WWW.
  if (proxy_auth_state_ == AUTH_STATE_NEED_AUTH) {
    proxy_auth_state_ = AUTH_STATE_HAVE_AUTH;
  } else {
    DCHECK_EQ(server_auth_state_, AUTH_STATE_NEED_AUTH);
    server_auth_state_ = AUTH_STATE_HAVE_AUTH;
  }

  RestartTransactionWithAuth(credentials);
}

void URLRequestHttpJob::CancelAuth() {
  if (proxy_auth_state_ == AUTH_STATE_NEED_AUTH) {
    proxy_auth_state_ = AUTH_STATE_CANCELED;
  } else {
    DCHECK_EQ(server_auth_state_, AUTH_STATE_NEED_AUTH);
    server_auth_state_ = AUTH_STATE_CANCELED;
  }

  // The above lines should ensure this is the case.
  DCHECK(!NeedsAuth());

  // Let the consumer read the HTTP error page. NeedsAuth() should now return
  // false, so NotifyHeadersComplete() should not request auth from the client
  // again.
  //
  // Have to do this via PostTask to avoid re-entrantly calling into the
  // consumer.
  TaskRunner(priority_)->PostTask(
      FROM_HERE, base::BindOnce(&URLRequestHttpJob::NotifyFinalHeadersReceived,
                                weak_factory_.GetWeakPtr()));
}

void URLRequestHttpJob::ContinueWithCertificate(
    scoped_refptr<X509Certificate> client_cert,
    scoped_refptr<SSLPrivateKey> client_private_key) {
  DCHECK(transaction_);

  DCHECK(!response_info_) << "should not have a response yet";
  DCHECK(!override_response_headers_);
  receive_headers_end_ = base::TimeTicks();

  ResetTimer();

  int rv = transaction_->RestartWithCertificate(
      std::move(client_cert), std::move(client_private_key),
      base::BindOnce(&URLRequestHttpJob::OnStartCompleted,
                     base::Unretained(this)));
  if (rv == ERR_IO_PENDING) {
    return;
  }

  // The transaction started synchronously, but we need to notify the
  // URLRequest delegate via the message loop.
  TaskRunner(priority_)->PostTask(
      FROM_HERE, base::BindOnce(&URLRequestHttpJob::OnStartCompleted,
                                weak_factory_.GetWeakPtr(), rv));
}

void URLRequestHttpJob::SetPlatformLocalNetworkAccessGranted() {
  DCHECK(transaction_);

  DCHECK(!response_info_) << "should not have a response yet";
  DCHECK(!override_response_headers_);
  receive_headers_end_ = base::TimeTicks();

  ResetTimer();

  int rv = transaction_->RestartIgnoringLastError(base::BindOnce(
      &URLRequestHttpJob::OnStartCompleted, base::Unretained(this)));

  base::UmaHistogramSparse(
      "Net.LocalNetworkAccess.RestartIgnoringLastErrorResult", -rv);

  if (rv == ERR_IO_PENDING) {
    return;
  }

  // The transaction started synchronously, but we need to notify the
  // URLRequest delegate via the message loop.
  TaskRunner(priority_)->PostTask(
      FROM_HERE, base::BindOnce(&URLRequestHttpJob::OnStartCompleted,
                                weak_factory_.GetWeakPtr(), rv));
}

void URLRequestHttpJob::CancelPlatformLocalNetworkAccessRequest() {
  DCHECK(transaction_);

  DCHECK(!response_info_) << "should not have a response yet";
  DCHECK(!override_response_headers_);
  receive_headers_end_ = base::TimeTicks();

  NotifyStartError(ERR_LOCAL_NETWORK_PERMISSION_MISSING);
}

void URLRequestHttpJob::ContinueDespiteLastError() {
  // If the transaction was destroyed, then the job was cancelled.
  if (!transaction_.get()) {
    return;
  }

  DCHECK(!response_info_) << "should not have a response yet";
  DCHECK(!override_response_headers_);
  receive_headers_end_ = base::TimeTicks();

  ResetTimer();

  int rv = transaction_->RestartIgnoringLastError(base::BindOnce(
      &URLRequestHttpJob::OnStartCompleted, base::Unretained(this)));
  if (rv == ERR_IO_PENDING) {
    return;
  }

  // The transaction started synchronously, but we need to notify the
  // URLRequest delegate via the message loop.
  TaskRunner(priority_)->PostTask(
      FROM_HERE, base::BindOnce(&URLRequestHttpJob::OnStartCompleted,
                                weak_factory_.GetWeakPtr(), rv));
}

bool URLRequestHttpJob::ShouldFixMismatchedContentLength(int rv) const {
  // Some servers send the body compressed, but specify the content length as
  // the uncompressed size. Although this violates the HTTP spec we want to
  // support it (as IE and FireFox do), but *only* for an exact match.
  // See http://crbug.com/79694.
  if (rv == ERR_CONTENT_LENGTH_MISMATCH ||
      rv == ERR_INCOMPLETE_CHUNKED_ENCODING) {
    if (request_->response_headers()) {
      std::optional<base::ByteSize> content_length =
          request_->response_headers()->GetContentLength();
      VLOG(1) << __func__ << "() \"" << request_->url().spec() << "\""
              << " content-length = "
              << content_length.transform(&base::ByteSizeDelta::FromByteSize)
                     .value_or(base::ByteSizeDelta(-1))
              << " pre total = " << prefilter_bytes_read()
              << " post total = " << postfilter_bytes_read();
      if (content_length.has_value() &&
          postfilter_bytes_read() == content_length.value()) {
        // Clear the error.
        return true;
      }
    }
  }
  return false;
}

int URLRequestHttpJob::ReadRawData(IOBuffer* buf, int buf_size) {
  DCHECK_NE(buf_size, 0);
  DCHECK(!read_in_progress_);

  int rv =
      transaction_->Read(buf, buf_size,
                         base::BindOnce(&URLRequestHttpJob::OnReadCompleted,
                                        base::Unretained(this)));

  if (ShouldFixMismatchedContentLength(rv)) {
    rv = OK;
  }

  if (rv == 0 || (rv < 0 && rv != ERR_IO_PENDING)) {
    DoneWithRequest(FINISHED);
  }

  if (rv == ERR_IO_PENDING) {
    read_in_progress_ = true;
  }

  return rv;
}

base::ByteSize URLRequestHttpJob::GetTotalReceivedBytes() const {
  base::ByteSize total_received_bytes =
      total_received_bytes_from_previous_transactions_;
  if (transaction_) {
    total_received_bytes += transaction_->GetTotalReceivedBytes();
  }
  return total_received_bytes;
}

base::ByteSize URLRequestHttpJob::GetTotalSentBytes() const {
  base::ByteSize total_sent_bytes =
      total_sent_bytes_from_previous_transactions_;
  if (transaction_) {
    total_sent_bytes += transaction_->GetTotalSentBytes();
  }
  return total_sent_bytes;
}

base::ByteSize URLRequestHttpJob::GetReceivedBodyBytes() const {
  if (transaction_) {
    return transaction_->GetReceivedBodyBytes();
  }
  return base::ByteSize(0);
}

void URLRequestHttpJob::DoneReading() {
  if (transaction_) {
    transaction_->DoneReading();
  }
  DoneWithRequest(FINISHED);
}

void URLRequestHttpJob::DoneReadingRedirectResponse() {
  if (transaction_) {
    DCHECK(!override_response_info_);
    if (transaction_->GetResponseInfo()->headers->IsRedirect(nullptr)) {
      // If the original headers indicate a redirect, go ahead and cache the
      // response, even if the |override_response_headers_| are a redirect to
      // another location.
      transaction_->DoneReading();
    } else {
      // Otherwise, |override_response_headers_| must be non-NULL and contain
      // bogus headers indicating a redirect.
      DCHECK(override_response_headers_.get());
      DCHECK(override_response_headers_->IsRedirect(nullptr));
      transaction_->StopCaching();
    }
  }
  DoneWithRequest(FINISHED);
}

void URLRequestHttpJob::DoneReadingRetryResponse() {
  // We don't bother calling `transaction_->DoneReading()` here, since that
  // marks the cache entry as valid but we know that we're about to retry the
  // request and bypass the cache regardless.
  DoneWithRequest(FINISHED);
}

IPEndPoint URLRequestHttpJob::GetResponseRemoteEndpoint() const {
  return response_info_ ? response_info_->remote_endpoint : IPEndPoint();
}

void URLRequestHttpJob::RecordTimer() {
  if (request_creation_time_.is_null()) {
    NOTREACHED()
        << "The same transaction shouldn't start twice without new timing.";
  }

  base::TimeDelta to_start = base::Time::Now() - request_creation_time_;
  request_creation_time_ = base::Time();

  DEPRECATED_UMA_HISTOGRAM_MEDIUM_TIMES("Net.HttpTimeToFirstByte", to_start);

  // Record additional metrics for TLS 1.3 servers for Google hosts. Most
  // Google hosts are known to implement 0-RTT, so this gives more targeted
  // metrics as we initially roll out client support. This is to help measure
  // the impact of enabling 0-RTT. The effects of 0-RTT will be muted because
  // not all TLS 1.3 servers enable 0-RTT, and only the first round-trip on a
  // connection makes use of 0-RTT. However, 0-RTT can affect how requests are
  // bound to connections and which connections offer resumption. We look at
  // all TLS 1.3 responses for an apples-to-apples comparison.
  // TODO(crbug.com/41272059): Remove these metrics after launching 0-RTT.
  if (transaction_ && transaction_->GetResponseInfo() &&
      IsTLS13OverTCP(*transaction_->GetResponseInfo()) &&
      HasGoogleHost(request()->url())) {
    base::UmaHistogramMediumTimes("Net.HttpTimeToFirstByte.TLS13.Google",
                                  to_start);
  }

  // Record additional metric for handshakes that contain padding from the
  // server.
  if (transaction_ && transaction_->GetResponseInfo() &&
      transaction_->GetResponseInfo()->ssl_info.server_padding_received) {
    base::UmaHistogramMediumTimes("Net.HttpTimeToFirstByte.ServerPadding",
                                  to_start);

    LoadTimingInfo load_timing_info;
    if (transaction_->GetLoadTimingInfo(&load_timing_info)) {
      // Only log this histogram if connection wasn't reused and request wasn't
      // served from cache.
      if (!load_timing_info.socket_reused &&
          !transaction_->GetResponseInfo()->was_cached) {
        base::UmaHistogramMediumTimes(
            "Net.HttpTimeToFirstByte.ServerPaddingFirstConnectionOnly",
            to_start);
      }
    }
  }
}

void URLRequestHttpJob::ResetTimer() {
  if (!request_creation_time_.is_null()) {
    NOTREACHED() << "The timer was reset before it was recorded.";
  }
  request_creation_time_ = base::Time::Now();
}

void URLRequestHttpJob::SetRequestHeadersCallback(
    RequestHeadersCallback callback) {
  DCHECK(!transaction_);
  DCHECK(!request_headers_callback_);
  request_headers_callback_ = std::move(callback);
}

void URLRequestHttpJob::SetEarlyResponseHeadersCallback(
    ResponseHeadersCallback callback) {
  DCHECK(!transaction_);
  DCHECK(!early_response_headers_callback_);
  early_response_headers_callback_ = std::move(callback);
}

void URLRequestHttpJob::SetIsSharedDictionaryReadAllowedCallback(
    base::RepeatingCallback<bool()> callback) {
  DCHECK(!transaction_);
  DCHECK(!is_shared_dictionary_read_allowed_callback_);
  is_shared_dictionary_read_allowed_callback_ = std::move(callback);
}

void URLRequestHttpJob::SetResponseHeadersCallback(
    ResponseHeadersCallback callback) {
  DCHECK(!transaction_);
  DCHECK(!response_headers_callback_);
  response_headers_callback_ = std::move(callback);
}

void URLRequestHttpJob::RecordCompletionHistograms(CompletionCause reason) {
  if (start_time_.is_null()) {
    return;
  }

  base::TimeDelta total_time = base::TimeTicks::Now() - start_time_;
  base::UmaHistogramTimes("Net.HttpJob.TotalTime", total_time);

  if (reason == FINISHED) {
    base::UmaHistogramTimes(
        base::StringPrintf("Net.HttpJob.TotalTimeSuccess.Priority%d",
                           request()->priority()),
        total_time);
    base::UmaHistogramTimes("Net.HttpJob.TotalTimeSuccess", total_time);
  } else {
    base::UmaHistogramTimes("Net.HttpJob.TotalTimeCancel", total_time);
  }

  // These metrics are intended to replace some of the later IP
  // Protection-focused metrics below which require response_info_. These
  // metrics are only concerned with data that actually hits or perhaps should
  // have hit the network.
  //
  // We count towards these metrics even if the job has been aborted. Jobs
  // aborted before an end-to-end connection is established will have both
  // sent and received equal to zero.
  //
  // In addition, we don't want to ignore jobs where response_info_->was_cached
  // is true but the network was used to trigger cache usage as part of a 304
  // Not Modified response. However, cache hits which bypass the network
  // entirely should not be counted.
  //
  // GetTotalReceivedBytes measures HTTP stream bytes, which is more
  // comprehensive than PrefilterBytesRead, which measures (possibly compressed)
  // content's length only.
  const bool bypassedNetwork = response_info_ && response_info_->was_cached &&
                               !response_info_->network_accessed &&
                               GetTotalSentBytes().is_zero() &&
                               GetTotalReceivedBytes().is_zero();
  if (!bypassedNetwork) {
    base::UmaHistogramCustomCounts("Net.HttpJob.BytesSent2",
                                   GetTotalSentBytes().InBytes(), 1, 50000000,
                                   50);
    base::UmaHistogramCustomCounts("Net.HttpJob.BytesReceived2",
                                   GetTotalReceivedBytes().InBytes(), 1,
                                   50000000, 50);
  }

  if (response_info_) {
    // QUIC (by default) supports https scheme only, thus track https URLs only
    // for QUIC.
    bool is_https_google = request() && request()->url().SchemeIs("https") &&
                           HasGoogleHost(request()->url());
    bool used_quic = response_info_->DidUseQuic();
    if (is_https_google) {
      if (used_quic) {
        base::UmaHistogramMediumTimes("Net.HttpJob.TotalTime.Secure.Quic",
                                      total_time);
      }
    }

    // Record metrics for TLS 1.3 to measure the impact of 0-RTT. See comment in
    // RecordTimer().
    //
    // TODO(crbug.com/41272059): Remove these metrics after launching
    // 0-RTT.
    if (IsTLS13OverTCP(*response_info_) && is_https_google) {
      base::UmaHistogramTimes("Net.HttpJob.TotalTime.TLS13.Google", total_time);
    }

    base::UmaHistogramCustomCounts("Net.HttpJob.PrefilterBytesRead",
                                   prefilter_bytes_read().InBytes(), 1,
                                   50000000, 50);
    if (response_info_->was_cached) {
      base::UmaHistogramTimes("Net.HttpJob.TotalTimeCached", total_time);
      base::UmaHistogramCustomCounts("Net.HttpJob.PrefilterBytesRead.Cache",
                                     prefilter_bytes_read().InBytes(), 1,
                                     50000000, 50);
    } else {
      base::UmaHistogramTimes("Net.HttpJob.TotalTimeNotCached", total_time);
      base::UmaHistogramCustomCounts("Net.HttpJob.PrefilterBytesRead.Net",
                                     prefilter_bytes_read().InBytes(), 1,
                                     50000000, 50);

      if (request_->ad_tagged()) {
        base::UmaHistogramCustomCounts("Net.HttpJob.PrefilterBytesRead.Ads.Net",
                                       prefilter_bytes_read().InBytes(), 1,
                                       50000000, 50);
      }

      if (is_https_google && used_quic) {
        base::UmaHistogramMediumTimes(
            "Net.HttpJob.TotalTimeNotCached.Secure.Quic", total_time);
      }
    }
  }

  for (const auto& [_, result] : request_->device_bound_session_deferrals()) {
    base::UmaHistogramEnumeration(
        request_->failed()
            ? "Net.DeviceBoundSessions.DeferralResultByOutcome.Failure"
            : "Net.DeviceBoundSessions.DeferralResultByOutcome.Success",
        result);
  }

  start_time_ = base::TimeTicks();
}

void URLRequestHttpJob::DoneWithRequest(CompletionCause reason) {
  if (done_) {
    return;
  }
  done_ = true;

  // Notify NetworkQualityEstimator, except for requests running under
  // simulated network conditions (see NotifyStartTransaction above).
  NetworkQualityEstimator* network_quality_estimator =
      request()->context()->network_quality_estimator();
  if (network_quality_estimator &&
      !HttpTransactionFactoryOverride::DisablesNetworkQualityEstimation(
          request())) {
    network_quality_estimator->NotifyRequestCompleted(*request());
  }

  RecordCompletionHistograms(reason);
  request()->set_received_response_content_length(
      prefilter_bytes_read().InBytes());
}

HttpResponseHeaders* URLRequestHttpJob::GetResponseHeaders() const {
  if (override_response_info_) {
    DCHECK(!transaction_.get());
    return override_response_info_->headers.get();
  }

  DCHECK(transaction_.get());
  DCHECK(transaction_->GetResponseInfo());

  return override_response_headers_.get()
             ? override_response_headers_.get()
             : transaction_->GetResponseInfo()->headers.get();
}

void URLRequestHttpJob::NotifyURLRequestDestroyed() {
  awaiting_callback_ = false;

  // Notify NetworkQualityEstimator, except for requests running under
  // simulated network conditions (never registered; see
  // NotifyStartTransaction above).
  NetworkQualityEstimator* network_quality_estimator =
      request()->context()->network_quality_estimator();
  if (network_quality_estimator &&
      !HttpTransactionFactoryOverride::DisablesNetworkQualityEstimation(
          request())) {
    network_quality_estimator->NotifyURLRequestDestroyed(*request());
  }
}

bool URLRequestHttpJob::ShouldAddCookieHeader() const {
  // Read cookies whenever allow_credentials() is true, even if the PrivacyMode
  // is being overridden by NetworkDelegate and will eventually block them, as
  // blocked cookies still need to be logged in that case.
  return request_->context()->cookie_store() && request_->allow_credentials();
}

bool URLRequestHttpJob::ShouldRecordPartitionedCookieUsage() const {
  return request_->cookie_partition_key().has_value() &&
         !request_->cookie_setting_overrides().Has(
             CookieSettingOverride::kForceDisablePartitionedCookies);
}

}  // namespace net
