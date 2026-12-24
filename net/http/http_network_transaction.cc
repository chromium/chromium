// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/http/http_network_transaction.h"

#include <algorithm>
#include <deque>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base64url.h"
#include "base/byte_size.h"
#include "base/compiler_specific.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/format_macros.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/sparse_histogram.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/trace_event/trace_event.h"
#include "base/tracing/protos/chrome_track_event.pbzero.h"
#include "base/values.h"
#include "build/build_config.h"
#include "net/base/address_family.h"
#include "net/base/auth.h"
#include "net/base/features.h"
#include "net/base/host_port_pair.h"
#include "net/base/io_buffer.h"
#include "net/base/load_flags.h"
#include "net/base/load_timing_info.h"
#include "net/base/load_timing_internal_info.h"
#include "net/base/net_errors.h"
#include "net/base/network_handle.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/transport_info.h"
#include "net/base/upload_data_stream.h"
#include "net/base/url_util.h"
#include "net/cert/cert_status_flags.h"
#include "net/filter/filter_source_stream.h"
#include "net/filter/source_stream_type.h"
#include "net/http/bidirectional_stream_impl.h"
#include "net/http/http_auth.h"
#include "net/http/http_auth_controller.h"
#include "net/http/http_auth_handler.h"
#include "net/http/http_auth_handler_factory.h"
#include "net/http/http_basic_stream.h"
#include "net/http/http_chunked_decoder.h"
#include "net/http/http_connection_info.h"
#include "net/http/http_log_util.h"
#include "net/http/http_network_session.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_request_info.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_response_info.h"
#include "net/http/http_server_properties.h"
#include "net/http/http_status_code.h"
#include "net/http/http_stream.h"
#include "net/http/http_stream_factory.h"
#include "net/http/http_stream_pool.h"
#include "net/http/http_util.h"
#include "net/http/transport_security_state.h"
#include "net/http/url_security_manager.h"
#include "net/log/net_log_event_type.h"
#include "net/log/net_log_util.h"
#include "net/proxy_resolution/proxy_info.h"
#include "net/socket/client_socket_factory.h"
#include "net/socket/next_proto.h"
#include "net/socket/transport_client_socket_pool.h"
#include "net/spdy/spdy_http_stream.h"
#include "net/spdy/spdy_session.h"
#include "net/spdy/spdy_session_pool.h"
#include "net/ssl/ssl_cert_request_info.h"
#include "net/ssl/ssl_connection_status_flags.h"
#include "net/ssl/ssl_info.h"
#include "net/ssl/ssl_private_key.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_canon.h"

#if BUILDFLAG(ENABLE_REPORTING)
#include "base/no_destructor.h"
#include "net/network_error_logging/network_error_logging_service.h"
#include "net/reporting/reporting_header_parser.h"
#include "net/reporting/reporting_service.h"
#endif  // BUILDFLAG(ENABLE_REPORTING)

namespace net {

namespace {

// Max number of |retry_attempts| (excluding the initial request) after which
// we give up and show an error page.
const size_t kMaxRetryAttempts = 2;

// Max number of `retry_attempts_on_connection_errors_` for connection errors,
// after which we give up and crash early.
const size_t kMaxRetryAttemptsOnConnectionErrors = 50;

// The threshold of connection error retry attempts at which we switch to
// asynchronous retry.
const size_t kAsyncRetryThresholdOnConnectionErrors =
    kMaxRetryAttemptsOnConnectionErrors / 2;

// Max number of calls to RestartWith* allowed for a single connection. A single
// HttpNetworkTransaction should not signal very many restartable errors, but it
// may occur due to a bug (e.g. https://crbug.com/823387 or
// https://crbug.com/488043) or simply if the server or proxy requests
// authentication repeatedly. Although these calls are often associated with a
// user prompt, in other scenarios (remembered preferences, extensions,
// multi-leg authentication), they may be triggered automatically. To avoid
// looping forever, bound the number of restarts.
const size_t kMaxRestarts = 32;

// Max number of times auth state may be discarded due to a change in the proxy
// chain used by a single transaction. Discarding auth state may result in new
// auth challenges, so this prevents loops when the proxy chain keeps changing
// (e.g., a PAC script that randomly selects a proxy). The transaction fails if
// this is exceeded.
const size_t kMaxAuthControllerResetsOnProxyChange = 3;

// Returns true if `a` and `b` use the same proxy chain. Empty ProxyInfos only
// match each other. Uses ProxyChain::operator==() to compare proxy chains,
// which also compares fields other than just the proxies in a chain, so may
// treat chains with the same proxies as different, erring on the side of
// discarding auth state.
bool AreUsingSameProxyChain(const ProxyInfo& a, const ProxyInfo& b) {
  if (a.is_empty() || b.is_empty()) {
    return a.is_empty() == b.is_empty();
  }
  return a.proxy_chain() == b.proxy_chain();
}

// Returns true when Early Hints are allowed on the given protocol.
bool EarlyHintsAreAllowedOn(HttpConnectionInfo connection_info) {
  switch (connection_info) {
    case HttpConnectionInfo::kHTTP0_9:
    case HttpConnectionInfo::kHTTP1_0:
      return false;
    case HttpConnectionInfo::kHTTP1_1:
      return base::FeatureList::IsEnabled(features::kEnableEarlyHintsOnHttp11);
    default:
      // Implicitly allow HttpConnectionInfo::kUNKNOWN because this is the
      // default value and ConnectionInfo isn't always set.
      return true;
  }
}

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class WebSocketFallbackResult {
  kSuccessHttp11 = 0,
  kSuccessHttp2 = 1,
  kSuccessHttp11AfterFallback = 2,
  kFailure = 3,
  kFailureAfterFallback = 4,
  kSuccessHttp3 = 5,
  kMaxValue = kSuccessHttp3,
};

WebSocketFallbackResult CalculateWebSocketFallbackResult(
    int result,
    bool http_1_1_was_required,
    HttpConnectionInfoCoarse connection_info) {
  if (result == OK) {
    if (connection_info == HttpConnectionInfoCoarse::kHTTP2) {
      return WebSocketFallbackResult::kSuccessHttp2;
    }
    if (connection_info == HttpConnectionInfoCoarse::kQUIC) {
      return WebSocketFallbackResult::kSuccessHttp3;
    }
    return http_1_1_was_required
               ? WebSocketFallbackResult::kSuccessHttp11AfterFallback
               : WebSocketFallbackResult::kSuccessHttp11;
  }

  return http_1_1_was_required ? WebSocketFallbackResult::kFailureAfterFallback
                               : WebSocketFallbackResult::kFailure;
}

void RecordWebSocketFallbackResult(int result,
                                   bool http_1_1_was_required,
                                   HttpConnectionInfoCoarse connection_info) {
  // `connection_info` could be kOTHER in tests.
  if (connection_info == HttpConnectionInfoCoarse::kOTHER) {
    return;
  }

  base::UmaHistogramEnumeration(
      "Net.WebSocket.FallbackResult",
      CalculateWebSocketFallbackResult(result, http_1_1_was_required,
                                       connection_info));
}

// TODO(https://crbug.com/413557424): Remove DuplicateRequestLogger, calling
// code, feature, and histograms once investigation is complete.

// Tracks all the URLs requested in the last 10 seconds and emit an histogram if
// any of them are repeated.
class DuplicateRequestLogger final {
 public:
  DuplicateRequestLogger() = default;

  DuplicateRequestLogger(const DuplicateRequestLogger&) = delete;
  DuplicateRequestLogger& operator=(const DuplicateRequestLogger&) = delete;

  // Adds `url` to the queue of recent requests. If it was already added within
  // the last 10 seconds, log a histogram.
  void AddAndMaybeLogRequest(const GURL& url, bool is_main_frame_navigation) {
    if (!expiry_timer_.IsRunning()) {
      StartTimer();
    }
    auto now = base::TimeTicks::Now();
    Entry& entry = entry_queue_.emplace(now, url);
    auto [hash_it, was_inserted] =
        entry_map_.try_emplace(entry.url.possibly_invalid_spec(), &entry);
    if (was_inserted) {
      // No existing match was found.
      return;
    }

    // There was a matching URL.
    auto [_, old_entry_ptr] = *hash_it;
    auto elapsed = now - old_entry_ptr->added_time;
    if (elapsed <= kMaximumDetectionInterval) {
      static constexpr std::string_view kBaseHistogramName =
          "Net.NetworkTransaction.DuplicateRequestInterval";
      DVLOG(3) << "Duplicate request for " << url << " after " << elapsed;
      base::UmaHistogramTimes(kBaseHistogramName, elapsed);
      if (is_main_frame_navigation) {
        base::UmaHistogramTimes(
            base::JoinString({kBaseHistogramName, "MainFrame"}, "."), elapsed);
      }
      if (IsGoogleHostWithAlpnH3(url.host())) {
        base::UmaHistogramTimes(
            base::JoinString({kBaseHistogramName, "GoogleHost"}, "."), elapsed);
        if (is_main_frame_navigation) {
          base::UmaHistogramTimes(
              base::JoinString({kBaseHistogramName, "GoogleHost", "MainFrame"},
                               "."),
              elapsed);
        }
      }
    }

    // Replace the entry. It is not sufficient just to assign it, because we
    // need to change which string backs the string_view key.
    entry_map_.erase(hash_it);
    auto [ignored_it, emplace_succeeded] =
        entry_map_.emplace(entry.url.possibly_invalid_spec(), &entry);
    std::ignore = ignored_it;
    CHECK(emplace_succeeded);
  }

 private:
  // The maximum length of time between duplicate requests that will allow
  // them to be logged.
  static constexpr base::TimeDelta kMaximumDetectionInterval =
      base::Seconds(10);

  // The maximum time to wait between adding an entry to the queue and
  // removing it again. By making this larger than kMaximumDetectionPeriod we
  // can enable entries to be cleaned up in batches for greater efficiency.
  static constexpr base::TimeDelta kCleanupInterval =
      kMaximumDetectionInterval * 2;

  struct Entry {
    base::TimeTicks added_time;
    GURL url;
  };

  // Starts `expiry_timer_`, setting up the callback on the first call.
  void StartTimer() {
    if (expiry_timer_.user_task().is_null()) {
      // We need to set the callback on the first call. This use of
      // base::Unretained() is safe because the callback will not be called
      // after `expiry_timer_` is destroyed, and it is owned by this object.
      expiry_timer_.Start(
          FROM_HERE, kCleanupInterval,
          base::BindRepeating(&DuplicateRequestLogger::OnExpiryTimer,
                              base::Unretained(this)));
    } else {
      // Avoid calling Bind() again.
      expiry_timer_.Reset();
    }
  }

  // Cleans up old entries in `entry_queue_` and `entry_map_`.
  void OnExpiryTimer() {
    base::TimeTicks expiry_threshold =
        base::TimeTicks::Now() - kMaximumDetectionInterval;
    while (!entry_queue_.empty() &&
           entry_queue_.front().added_time < expiry_threshold) {
      const Entry& entry = entry_queue_.front();
      auto it = entry_map_.find(entry.url.possibly_invalid_spec());
      CHECK(it != entry_map_.end());
      auto [key, entry_ptr] = *it;
      CHECK(KeyUsesCorrectBackingStore(key, entry_ptr));
      if (entry_ptr == &entry) {
        entry_map_.erase(it);
      }
      entry_queue_.pop();
    }
    if (!entry_queue_.empty()) {
      expiry_timer_.Reset();
    }
  }

  // Keys in `entry_map_` must always be backed by a string owned by the value.
  // This method checks that invariant.
  bool KeyUsesCorrectBackingStore(std::string_view key, Entry* value) {
    return key.data() == value->url.possibly_invalid_spec().data();
  }

  // `entry_queue_` is a std::deque and not a base::circular_deque because it
  // requires pointer stability.
  std::queue<Entry, std::deque<Entry>> entry_queue_;

  // To avoid keeping duplicate strings in memory, the map from URL to Entry
  // uses a string_view key. The keys in `entry_map_` point to memory owned by
  // `entry_queue_`, so Entry objects in `entry_queue_` must always be inserted
  // before `entry_map_` and removed afterwards. The backing storage for the key
  // must always belong to the Entry pointed to by the value.
  absl::flat_hash_map<std::string_view, raw_ptr<Entry>> entry_map_;

  // The timer only runs when `entry_queue_` is non-empty.
  base::RetainingOneShotTimer expiry_timer_;
};

// If an identical URL to `url` has been requested in the last 10 seconds,
// record the time passed since it was last seen to the
// "Net.NetworkTransaction.DuplicateRequestInterval" histogram.
void LogIfDuplicateRequest(const GURL& url, bool is_main_frame_navigation) {
  static base::NoDestructor<DuplicateRequestLogger> logger_;
  logger_->AddAndMaybeLogRequest(url, is_main_frame_navigation);
}

// When this feature is enabled, GET requests with identical URLs within 10
// seconds will result in the Net.NetworkTransaction.DuplicateRequestInterval
// histogram being recorded.
BASE_FEATURE(kLogDuplicateRequests, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace

const int HttpNetworkTransaction::kDrainBodyBufferSize;

HttpNetworkTransaction::HttpNetworkTransaction(RequestPriority priority,
                                               HttpNetworkSession* session)
    : io_callback_(base::BindRepeating(&HttpNetworkTransaction::OnIOComplete,
                                       base::Unretained(this))),
      session_(session),
      priority_(priority) {}

HttpNetworkTransaction::~HttpNetworkTransaction() {
  if (retry_attempts_on_connection_errors_ > 0) {
    base::UmaHistogramExactLinear(
        "Net.NetworkTransaction.RetryAttemptsOnConnectionErrors",
        retry_attempts_on_connection_errors_,
        kMaxRetryAttemptsOnConnectionErrors + 1);
    base::UmaHistogramExactLinear(
        base::StrCat(
            {"Net.NetworkTransaction.RetryAttemptsOnConnectionErrors.",
             NegotiatedProtocolToHistogramSuffix(negotiated_protocol_)}),
        retry_attempts_on_connection_errors_,
        kMaxRetryAttemptsOnConnectionErrors + 1);
  }

  base::UmaHistogramEnumeration("Net.NetworkTransaction.TerminalState",
                                terminal_state_);

#if BUILDFLAG(ENABLE_REPORTING)
  // If no error or success report has been generated yet at this point, then
  // this network transaction was prematurely cancelled.
  network_error_logging_report_deferred_ = false;
  GenerateNetworkErrorLoggingReport(ERR_ABORTED);
#endif  // BUILDFLAG(ENABLE_REPORTING)

  // If there's a live stream request and DoCreateStreamComplete() has not set
  // `create_stream_end_time_` yet, record this as an abort, so metrics include
  // users cancelling requests that take too long.
  if (stream_request_ && !create_stream_start_time_.is_null() &&
      create_stream_end_time_.is_null()) {
    create_stream_end_time_ = base::TimeTicks::Now();
    RecordStreamRequestResult(ERR_ABORTED);
  }

  SetStream(nullptr);
  if (request_ && request_->upload_data_stream)
    request_->upload_data_stream->Reset();  // Invalidate pending callbacks.
}

int HttpNetworkTransaction::Start(const HttpRequestInfo* request_info,
                                  CompletionOnceCallback callback,
                                  const NetLogWithSource& net_log) {
  TRACE_EVENT("net", "HttpNetworkTransaction::Start",
              NetLogWithSourceToFlow(net_log), "url", request_info->url);

  if (session_->power_suspended()) {
    terminal_state_ = TerminalState::kOtherErrorBeforeSendingRequest;
    return ERR_NETWORK_IO_SUSPENDED;
  }

  if (request_info->load_flags & LOAD_ONLY_FROM_CACHE) {
    terminal_state_ = TerminalState::kOtherErrorBeforeSendingRequest;
    return ERR_CACHE_MISS;
  }

  DCHECK(request_info->traffic_annotation.is_valid());
  DCHECK(request_info->IsConsistent());
  net_log_ = net_log;
  request_ = request_info;
  url_ = request_->url;
  network_anonymization_key_ = request_->network_anonymization_key;
  start_timeticks_ = base::TimeTicks::Now();
  first_start_timeticks_ = start_timeticks_;
  attempt_start_timeticks_ = start_timeticks_;
#if BUILDFLAG(ENABLE_REPORTING)
  // Store values for later use in NEL report generation.
  request_method_ = request_->method;
  if (std::optional<std::string> header =
          request_->extra_headers.GetHeader(HttpRequestHeaders::kReferer);
      header) {
    request_referrer_.swap(header.value());
  }
  if (std::optional<std::string> header =
          request_->extra_headers.GetHeader(HttpRequestHeaders::kUserAgent);
      header) {
    request_user_agent_.swap(header.value());
  }
  request_reporting_upload_depth_ = request_->reporting_upload_depth;
#endif  // BUILDFLAG(ENABLE_REPORTING)

  if (request_->idempotency == IDEMPOTENT ||
      (request_->idempotency == DEFAULT_IDEMPOTENCY &&
       HttpUtil::IsMethodSafe(request_info->method))) {
    can_send_early_data_ = true;
  }

  if (request_->load_flags & LOAD_PREFETCH) {
    response_.unused_since_prefetch = true;
  }

  if (request_->load_flags & LOAD_RESTRICTED_PREFETCH_FOR_MAIN_FRAME) {
    DCHECK(response_.unused_since_prefetch);
    response_.restricted_prefetch = true;
  }

  next_state_ = STATE_CREATE_STREAM;
  int rv = DoLoop(OK);
  if (rv == ERR_IO_PENDING)
    callback_ = std::move(callback);

  // This always returns ERR_IO_PENDING because DoCreateStream() does, but
  // GenerateNetworkErrorLoggingReportIfError() should be called here if any
  // other Error can be returned.
  DCHECK_EQ(rv, ERR_IO_PENDING);
  return rv;
}

int HttpNetworkTransaction::RestartIgnoringLastError(
    CompletionOnceCallback callback) {
  // Errors that can be ignored only come from establishing a connection, so
  // there should be no stream.
  CHECK(!stream_);
  DCHECK(!stream_request_.get());
  DCHECK_EQ(STATE_NONE, next_state_);

  TRACE_EVENT("net", "HttpNetworkTransaction::RestartIgnoringLastError",
              NetLogWithSourceToFlow(net_log_));

  if (!CheckMaxRestarts())
    return ERR_TOO_MANY_RETRIES;

  terminal_state_ = TerminalState::kAborted;
  attempt_start_timeticks_ = base::TimeTicks::Now();
  next_state_ = STATE_CREATE_STREAM;

  int rv = DoLoop(OK);
  if (rv == ERR_IO_PENDING)
    callback_ = std::move(callback);

  // This always returns ERR_IO_PENDING because DoCreateStream() does, but
  // GenerateNetworkErrorLoggingReportIfError() should be called here if any
  // other Error can be returned.
  DCHECK_EQ(rv, ERR_IO_PENDING);
  return rv;
}

int HttpNetworkTransaction::RestartWithCertificate(
    scoped_refptr<X509Certificate> client_cert,
    scoped_refptr<SSLPrivateKey> client_private_key,
    CompletionOnceCallback callback) {
  // When we receive ERR_SSL_CLIENT_AUTH_CERT_NEEDED, we always tear down
  // existing streams and stream requests to force a new connection.
  CHECK(!stream_);
  DCHECK(!stream_request_.get());
  DCHECK_EQ(STATE_NONE, next_state_);

  TRACE_EVENT("net", "HttpNetworkTransaction::RestartWithCertificate",
              NetLogWithSourceToFlow(net_log_));

  if (!CheckMaxRestarts())
    return ERR_TOO_MANY_RETRIES;

  // Add the credentials to the client auth cache. The next stream request will
  // then pick them up.
  session_->ssl_client_context()->SetClientCertificate(
      response_.cert_request_info->host_and_port, std::move(client_cert),
      std::move(client_private_key));

  if (!response_.cert_request_info->is_proxy)
    configured_client_cert_for_server_ = true;

  // Reset the other member variables.
  // Note: this is necessary only with SSL renegotiation.
  ResetStateForRestart();
  next_state_ = STATE_CREATE_STREAM;
  int rv = DoLoop(OK);
  if (rv == ERR_IO_PENDING)
    callback_ = std::move(callback);

  // This always returns ERR_IO_PENDING because DoCreateStream() does, but
  // GenerateNetworkErrorLoggingReportIfError() should be called here if any
  // other Error can be returned.
  DCHECK_EQ(rv, ERR_IO_PENDING);
  return rv;
}

int HttpNetworkTransaction::RestartWithAuth(const AuthCredentials& credentials,
                                            CompletionOnceCallback callback) {
  TRACE_EVENT("net", "HttpNetworkTransaction::RestartWithAuth",
              NetLogWithSourceToFlow(net_log_));

  if (!CheckMaxRestarts())
    return ERR_TOO_MANY_RETRIES;

  HttpAuth::Target target = pending_auth_target_;
  if (target == HttpAuth::AUTH_NONE) {
    NOTREACHED();
  }
  pending_auth_target_ = HttpAuth::AUTH_NONE;

  auth_controllers_[target]->ResetAuth(credentials);

  DCHECK(callback_.is_null());

  int rv = OK;
  if (target == HttpAuth::AUTH_PROXY && establishing_tunnel_) {
    // In this case, we've gathered credentials for use with proxy
    // authentication of a tunnel.
    DCHECK_EQ(STATE_CREATE_STREAM_COMPLETE, next_state_);
    DCHECK(stream_request_ != nullptr);
    auth_controllers_[target] = nullptr;
    ResetStateForRestart();
    rv = stream_request_->RestartTunnelWithProxyAuth();
  } else {
    // In this case, we've gathered credentials for the server or the proxy
    // but it is not during the tunneling phase.
    DCHECK(stream_request_ == nullptr);
    PrepareForAuthRestart(target);
    rv = DoLoop(OK);
    // Note: If an error is encountered while draining the old response body, no
    // Network Error Logging report will be generated, because the error was
    // with the old request, which will already have had a NEL report generated
    // for it due to the auth challenge (so we don't report a second error for
    // that request).
  }

  if (rv == ERR_IO_PENDING)
    callback_ = std::move(callback);
  return rv;
}

void HttpNetworkTransaction::PrepareForAuthRestart(HttpAuth::Target target) {
  DCHECK(HaveAuth(target));
  DCHECK(!stream_request_.get());

  // Authorization schemes incompatible with HTTP/2 are unsupported for proxies.
  if (target == HttpAuth::AUTH_SERVER &&
      auth_controllers_[target]->NeedsHTTP11()) {
    session_->http_server_properties()->SetHTTP11Required(
        url::SchemeHostPort(request_->url), network_anonymization_key_);
    stream_->SetHTTP11Required();
  }

  bool keep_alive = false;
  // Even if the server says the connection is keep-alive, we have to be
  // able to find the end of each response in order to reuse the connection.
  if (stream_->CanReuseConnection()) {
    // If the response body hasn't been completely read, we need to drain
    // it first.
    if (!stream_->IsResponseBodyComplete()) {
      next_state_ = STATE_DRAIN_BODY_FOR_AUTH_RESTART;
      read_buf_ = base::MakeRefCounted<IOBufferWithSize>(
          kDrainBodyBufferSize);  // A bit bucket.
      read_buf_len_ = kDrainBodyBufferSize;
      return;
    }
    keep_alive = true;
  }

  // We don't need to drain the response body, so we act as if we had drained
  // the response body.
  DidDrainBodyForAuthRestart(keep_alive);
}

void HttpNetworkTransaction::DidDrainBodyForAuthRestart(bool keep_alive) {
  DCHECK(!stream_request_.get());

  if (stream_.get()) {
    total_received_bytes_ += stream_->GetTotalReceivedBytes();
    total_sent_bytes_ += stream_->GetTotalSentBytes();
    std::unique_ptr<HttpStream> new_stream;
    if (keep_alive && stream_->CanReuseConnection()) {
      // We should call connection_->set_idle_time(), but this doesn't occur
      // often enough to be worth the trouble.
      stream_->SetConnectionReused();
      new_stream = stream_->RenewStreamForAuth();
    }

    if (!new_stream) {
      // Close the stream and mark it as not_reusable.  Even in the
      // keep_alive case, we've determined that the stream_ is not
      // reusable if new_stream is NULL.
      TRACE_EVENT("net", "HttpNetworkTransaction::DidDrainBodyForAuthRestart",
                  NetLogWithSourceToFlow(net_log_));
      stream_->Close(true);
      next_state_ = STATE_CREATE_STREAM;
    } else {
      // Renewed streams shouldn't carry over sent or received bytes.
      DCHECK_EQ(base::ByteSize(0), new_stream->GetTotalReceivedBytes());
      DCHECK_EQ(base::ByteSize(0), new_stream->GetTotalSentBytes());
      next_state_ = STATE_CONNECTED_CALLBACK;
    }
    SetStream(std::move(new_stream));
  }

  // Reset the other member variables.
  ResetStateForAuthRestart();
}

bool HttpNetworkTransaction::IsReadyToRestartForAuth() {
  return pending_auth_target_ != HttpAuth::AUTH_NONE &&
      HaveAuth(pending_auth_target_);
}

int HttpNetworkTransaction::Read(IOBuffer* buf,
                                 int buf_len,
                                 CompletionOnceCallback callback) {
  DCHECK(buf);
  DCHECK_LT(0, buf_len);

  scoped_refptr<HttpResponseHeaders> headers(GetResponseHeaders());
  if (headers_valid_ && headers.get() && stream_request_.get()) {
    // We're trying to read the body of the response but we're still trying
    // to establish an SSL tunnel through an HTTP proxy.  We can't read these
    // bytes when establishing a tunnel because they might be controlled by
    // an active network attacker.  We don't worry about this for HTTP
    // because an active network attacker can already control HTTP sessions.
    // We reach this case when the user cancels a 407 proxy auth prompt.  We
    // also don't worry about this for an HTTPS Proxy, because the
    // communication with the proxy is secure.
    // See http://crbug.com/8473.
    DCHECK(proxy_info_.AnyProxyInChain(
        [](const ProxyServer& s) { return s.is_http_like(); }));
    DCHECK_EQ(headers->response_code(), HTTP_PROXY_AUTHENTICATION_REQUIRED);
    terminal_state_ = TerminalState::kOtherErrorAfterSendingRequest;
    return ERR_TUNNEL_CONNECTION_FAILED;
  }

  // Are we using SPDY or HTTP?
  next_state_ = STATE_READ_BODY;

  read_buf_ = buf;
  read_buf_len_ = buf_len;

  int rv = DoLoop(OK);
  if (rv == ERR_IO_PENDING)
    callback_ = std::move(callback);
  return rv;
}

void HttpNetworkTransaction::StopCaching() {}

base::ByteSize HttpNetworkTransaction::GetTotalReceivedBytes() const {
  base::ByteSize total_received_bytes = total_received_bytes_;
  if (stream_) {
    total_received_bytes += stream_->GetTotalReceivedBytes();
  }
  return total_received_bytes;
}

base::ByteSize HttpNetworkTransaction::GetTotalSentBytes() const {
  base::ByteSize total_sent_bytes = total_sent_bytes_;
  if (stream_) {
    total_sent_bytes += stream_->GetTotalSentBytes();
  }
  return total_sent_bytes;
}

base::ByteSize HttpNetworkTransaction::GetReceivedBodyBytes() const {
  return received_body_bytes_;
}

void HttpNetworkTransaction::DoneReading() {}

const HttpResponseInfo* HttpNetworkTransaction::GetResponseInfo() const {
  return &response_;
}

LoadState HttpNetworkTransaction::GetLoadState() const {
  // TODO(wtc): Define a new LoadState value for the
  // STATE_INIT_CONNECTION_COMPLETE state, which delays the HTTP request.
  switch (next_state_) {
    case STATE_CREATE_STREAM:
      return LOAD_STATE_WAITING_FOR_DELEGATE;
    case STATE_CREATE_STREAM_COMPLETE:
      return stream_request_->GetLoadState();
    case STATE_GENERATE_PROXY_AUTH_TOKEN_COMPLETE:
    case STATE_GENERATE_SERVER_AUTH_TOKEN_COMPLETE:
    case STATE_SEND_REQUEST_COMPLETE:
      return LOAD_STATE_SENDING_REQUEST;
    case STATE_READ_HEADERS_COMPLETE:
      return LOAD_STATE_WAITING_FOR_RESPONSE;
    case STATE_READ_BODY_COMPLETE:
      return LOAD_STATE_READING_RESPONSE;
    default:
      return LOAD_STATE_IDLE;
  }
}

bool HttpNetworkTransaction::GetLoadTimingInfo(
    LoadTimingInfo* load_timing_info) const {
  if (!stream_ || !stream_->GetLoadTimingInfo(load_timing_info))
    return false;

  // If `dns_resolution_{start/end}_time_override_` are set, and they are older
  // than `domain_lookup_{start/end}` of the `stream_`, use the overrides.
  // TODO(crbug.com/40812426): Remove this when we launch Happy Eyeballs v3.
  if (!dns_resolution_start_time_override_.is_null() &&
      !dns_resolution_end_time_override_.is_null() &&
      (dns_resolution_start_time_override_ <
       load_timing_info->connect_timing.domain_lookup_start) &&
      (dns_resolution_end_time_override_ <
       load_timing_info->connect_timing.domain_lookup_end)) {
    load_timing_info->connect_timing.domain_lookup_start =
        dns_resolution_start_time_override_;
    load_timing_info->connect_timing.domain_lookup_end =
        dns_resolution_end_time_override_;
  }

  load_timing_info->proxy_resolve_start =
      proxy_info_.proxy_resolve_start_time();
  load_timing_info->proxy_resolve_end = proxy_info_.proxy_resolve_end_time();
  load_timing_info->send_start = send_start_time_;
  load_timing_info->send_end = send_end_time_;
  return true;
}

void HttpNetworkTransaction::PopulateLoadTimingInternalInfo(
    LoadTimingInternalInfo* load_timing_internal_info) const {
  if (stream_) {
    stream_->PopulateLoadTimingInternalInfo(load_timing_internal_info);
  }

  if (!create_stream_start_time_.is_null() &&
      !create_stream_end_time_.is_null()) {
    CHECK_LE(create_stream_start_time_, create_stream_end_time_);
    load_timing_internal_info->create_stream_delay =
        create_stream_end_time_ - create_stream_start_time_;
  }
  if (!connected_callback_start_time_.is_null() &&
      !connected_callback_end_time_.is_null()) {
    CHECK_LE(connected_callback_start_time_, connected_callback_end_time_);
    load_timing_internal_info->connected_callback_delay =
        connected_callback_end_time_ - connected_callback_start_time_;
  }
  if (!initialize_stream_start_time_.is_null() &&
      !initialize_stream_end_time_.is_null()) {
    CHECK_LE(initialize_stream_start_time_, initialize_stream_end_time_);
    load_timing_internal_info->initialize_stream_delay =
        initialize_stream_end_time_ - initialize_stream_start_time_;
  }

  if (stream_request_completion_details_.has_value()) {
    load_timing_internal_info->session_source =
        stream_request_completion_details_->session_source;
    load_timing_internal_info->advertised_alt_svc_state =
        stream_request_completion_details_->advertised_alt_svc_state;
  }

  load_timing_internal_info->http_network_session_quic_enabled =
      session_->IsQuicEnabled();
}

bool HttpNetworkTransaction::GetRemoteEndpoint(IPEndPoint* endpoint) const {
  if (remote_endpoint_.address().empty())
    return false;

  *endpoint = remote_endpoint_;
  return true;
}

void HttpNetworkTransaction::PopulateNetErrorDetails(
    NetErrorDetails* details) const {
  *details = net_error_details_;
  if (stream_)
    stream_->PopulateNetErrorDetails(details);
}

void HttpNetworkTransaction::SetPriority(RequestPriority priority) {
  priority_ = priority;

  if (stream_request_)
    stream_request_->SetPriority(priority);
  if (stream_)
    stream_->SetPriority(priority);

  // The above call may have resulted in deleting |*this|.
}

void HttpNetworkTransaction::SetWebSocketHandshakeStreamCreateHelper(
    WebSocketHandshakeStreamBase::CreateHelper* create_helper) {
  websocket_handshake_stream_base_create_helper_ = create_helper;
}

void HttpNetworkTransaction::SetConnectedCallback(
    const ConnectedCallback& callback) {
  connected_callback_ = callback;
}

void HttpNetworkTransaction::SetRequestHeadersCallback(
    RequestHeadersCallback callback) {
  DCHECK(!stream_);
  request_headers_callback_ = std::move(callback);
}

void HttpNetworkTransaction::SetEarlyResponseHeadersCallback(
    ResponseHeadersCallback callback) {
  DCHECK(!stream_);
  early_response_headers_callback_ = std::move(callback);
}

void HttpNetworkTransaction::SetResponseHeadersCallback(
    ResponseHeadersCallback callback) {
  DCHECK(!stream_);
  response_headers_callback_ = std::move(callback);
}

void HttpNetworkTransaction::SetModifyRequestHeadersCallback(
    base::RepeatingCallback<void(HttpRequestHeaders*)> callback) {
  modify_headers_callbacks_ = std::move(callback);
}

void HttpNetworkTransaction::SetIsSharedDictionaryReadAllowedCallback(
    base::RepeatingCallback<bool()> callback) {
  // This method should not be called for this class.
  NOTREACHED();
}

void HttpNetworkTransaction::DeferNetworkErrorLoggingForBodyDecoding() {
#if BUILDFLAG(ENABLE_REPORTING)
  if (!network_error_logging_report_generated_) {
    network_error_logging_report_deferred_ = true;
  }
#endif
}

void HttpNetworkTransaction::CompleteNetworkErrorLoggingForBodyDecoding(
    int result) {
#if BUILDFLAG(ENABLE_REPORTING)
  if (!network_error_logging_report_deferred_) {
    return;
  }
  network_error_logging_report_deferred_ = false;
  GenerateNetworkErrorLoggingReport(result);
#endif
}

void HttpNetworkTransaction::ResumeAfterConnected(int result) {
  DCHECK_EQ(next_state_, STATE_CONNECTED_CALLBACK_COMPLETE);

  connected_callback_end_time_ = base::TimeTicks::Now();
  CHECK(!connected_callback_start_time_.is_null());
  CHECK_LE(connected_callback_start_time_, connected_callback_end_time_);
  base::UmaHistogramTimes(
      "Net.NetworkTransaction.ConnectedCallbackDelay",
      connected_callback_end_time_ - connected_callback_start_time_);

  OnIOComplete(result);
}

void HttpNetworkTransaction::CloseConnectionOnDestruction() {
  close_connection_on_destruction_ = true;
}

void HttpNetworkTransaction::OnStreamReady(const ProxyInfo& used_proxy_info,
                                           std::unique_ptr<HttpStream> stream) {
  DCHECK_EQ(STATE_CREATE_STREAM_COMPLETE, next_state_);
  DCHECK(stream_request_.get());

  int rv = SetProxyInfo(used_proxy_info);
  if (rv != OK) {
    // Discard the new stream, without having used it, and fail the request.
    // DoCreateStreamComplete() will clean up `stream_request_`.
    stream.reset();
    SetProxyInfoInResponse(used_proxy_info, &response_);
    OnIOComplete(rv);
    return;
  }

  if (stream_) {
    total_received_bytes_ += stream_->GetTotalReceivedBytes();
    total_sent_bytes_ += stream_->GetTotalSentBytes();
  }
  SetStream(std::move(stream));
  stream_->SetRequestHeadersCallback(request_headers_callback_);
  negotiated_protocol_ = stream_request_->negotiated_protocol();
  // TODO(crbug.com/40473589): Remove `was_alpn_negotiated` when we remove
  // chrome.loadTimes API.
  response_.was_alpn_negotiated =
      stream_request_->negotiated_protocol() != NextProto::kProtoUnknown;
  response_.alpn_negotiated_protocol =
      NextProtoToString(stream_request_->negotiated_protocol());
  response_.alternate_protocol_usage =
      stream_request_->alternate_protocol_usage();
  // TODO(crbug.com/40815866): Stop using `was_fetched_via_spdy`.
  response_.was_fetched_via_spdy =
      stream_request_->negotiated_protocol() == NextProto::kProtoHTTP2;
  response_.dns_aliases = stream_->GetDnsAliases();

  dns_resolution_start_time_override_ =
      stream_request_->dns_resolution_start_time_override();
  dns_resolution_end_time_override_ =
      stream_request_->dns_resolution_end_time_override();

  SetProxyInfoInResponse(used_proxy_info, &response_);
  OnIOComplete(OK);
}

void HttpNetworkTransaction::OnBidirectionalStreamImplReady(
    const ProxyInfo& used_proxy_info,
    std::unique_ptr<BidirectionalStreamImpl> stream) {
  NOTREACHED();
}

void HttpNetworkTransaction::OnWebSocketHandshakeStreamReady(
    const ProxyInfo& used_proxy_info,
    std::unique_ptr<WebSocketHandshakeStreamBase> stream) {
  OnStreamReady(used_proxy_info, std::move(stream));
}

void HttpNetworkTransaction::OnStreamFailed(
    int result,
    const NetErrorDetails& net_error_details,
    const ProxyInfo& used_proxy_info,
    ResolveErrorInfo resolve_error_info) {
  DCHECK_EQ(STATE_CREATE_STREAM_COMPLETE, next_state_);
  DCHECK_NE(OK, result);
  DCHECK(stream_request_.get());
  DCHECK(!stream_.get());
  net_error_details_ = net_error_details;
  // The stream request already failed, so prefer its error over any error
  // caused by too many auth controller resets.
  std::ignore = SetProxyInfo(used_proxy_info);
  SetProxyInfoInResponse(used_proxy_info, &response_);
  response_.resolve_error_info = resolve_error_info;

  OnIOComplete(result);
}

void HttpNetworkTransaction::OnCertificateError(
    int result,
    const SSLInfo& ssl_info,
    const ProxyInfo& used_proxy_info) {
  DCHECK_EQ(STATE_CREATE_STREAM_COMPLETE, next_state_);
  DCHECK_NE(OK, result);
  DCHECK(stream_request_.get());
  DCHECK(!stream_.get());

  int rv = SetProxyInfo(used_proxy_info);
  if (rv != OK) {
    // Fail the request without exposing the certificate error.
    SetProxyInfoInResponse(used_proxy_info, &response_);
    OnIOComplete(rv);
    return;
  }

  response_.ssl_info = ssl_info;
  if (ssl_info.cert) {
    observed_bad_certs_.emplace_back(ssl_info.cert, ssl_info.cert_status);
  }

  SetProxyInfoInResponse(used_proxy_info, &response_);

  // TODO(mbelshe):  For now, we're going to pass the error through, and that
  // will close the stream_request in all cases.  This means that we're always
  // going to restart an entire STATE_CREATE_STREAM, even if the connection is
  // good and the user chooses to ignore the error.  This is not ideal, but not
  // the end of the world either.

  OnIOComplete(result);
}

void HttpNetworkTransaction::OnNeedsProxyAuth(
    const HttpResponseInfo& proxy_response,
    const ProxyInfo& used_proxy_info,
    HttpAuthController* auth_controller) {
  DCHECK(stream_request_.get());
  DCHECK_EQ(STATE_CREATE_STREAM_COMPLETE, next_state_);

  int rv = SetProxyInfo(used_proxy_info);
  if (rv != OK) {
    // Fail the request without exposing the proxy's response.
    SetProxyInfoInResponse(used_proxy_info, &response_);
    OnIOComplete(rv);
    return;
  }

  establishing_tunnel_ = true;
  response_.headers = proxy_response.headers;
  response_.auth_challenge = proxy_response.auth_challenge;
  SetProxyInfoInResponse(used_proxy_info, &response_);

  if (!ContentEncodingsValid()) {
    DoCallback(ERR_CONTENT_DECODING_FAILED);
    return;
  }

  headers_valid_ = true;

  auth_controllers_[HttpAuth::AUTH_PROXY] = auth_controller;
  pending_auth_target_ = HttpAuth::AUTH_PROXY;

  DoCallback(OK);
}

void HttpNetworkTransaction::OnNeedsClientAuth(
    SSLCertRequestInfo* cert_info,
    const ProxyInfo& used_proxy_info) {
  DCHECK_EQ(STATE_CREATE_STREAM_COMPLETE, next_state_);

  int rv = SetProxyInfo(used_proxy_info);
  if (rv != OK) {
    // Fail the request without exposing the client certificate request.
    SetProxyInfoInResponse(used_proxy_info, &response_);
    OnIOComplete(rv);
    return;
  }

  response_.cert_request_info = cert_info;
  SetProxyInfoInResponse(used_proxy_info, &response_);
  OnIOComplete(ERR_SSL_CLIENT_AUTH_CERT_NEEDED);
}

void HttpNetworkTransaction::OnQuicBroken() {
  net_error_details_.quic_broken = true;
}

ConnectionAttempts HttpNetworkTransaction::GetConnectionAttempts() const {
  return connection_attempts_;
}

bool HttpNetworkTransaction::IsSecureRequest() const {
  return request_->url.SchemeIsCryptographic();
}

bool HttpNetworkTransaction::UsingHttpProxyWithoutTunnel() const {
  return proxy_info_.proxy_chain().is_get_to_proxy_allowed() &&
         request_->url.SchemeIs("http");
}

SSLInfo HttpNetworkTransaction::GetStreamSSLInfo() {
  CHECK(stream_);
  SSLInfo ssl_info;
  if (IsSecureRequest()) {
    stream_->GetSSLInfo(&ssl_info);
  }
  return ssl_info;
}

void HttpNetworkTransaction::DoCallback(int rv) {
  DCHECK_NE(rv, ERR_IO_PENDING);
  DCHECK(!callback_.is_null());

#if BUILDFLAG(ENABLE_REPORTING)
  // Just before invoking the caller's completion callback, generate a NEL
  // report about this network request if the result was an error.
  GenerateNetworkErrorLoggingReportIfError(rv);
#endif  // BUILDFLAG(ENABLE_REPORTING)

  // Since Run may result in Read being called, clear user_callback_ up front.
  std::move(callback_).Run(rv);
}

void HttpNetworkTransaction::OnIOComplete(int result) {
  int rv = DoLoop(result);
  if (rv != ERR_IO_PENDING)
    DoCallback(rv);
}

int HttpNetworkTransaction::DoLoop(int result) {
  DCHECK(next_state_ != STATE_NONE);

  int rv = result;
  State last_state = STATE_NONE;
  do {
    State state = next_state_;
    last_state = state;
    next_state_ = STATE_NONE;
    switch (state) {
      case STATE_CREATE_STREAM:
        DCHECK_EQ(OK, rv);
        rv = DoCreateStream();
        break;
      case STATE_CREATE_STREAM_COMPLETE:
        rv = DoCreateStreamComplete(rv);
        break;
      case STATE_CONNECTED_CALLBACK:
        rv = DoConnectedCallback();
        break;
      case STATE_CONNECTED_CALLBACK_COMPLETE:
        rv = DoConnectedCallbackComplete(rv);
        break;
      case STATE_INIT_STREAM:
        DCHECK_EQ(OK, rv);
        rv = DoInitStream();
        break;
      case STATE_INIT_STREAM_COMPLETE:
        rv = DoInitStreamComplete(rv);
        break;
      case STATE_GENERATE_PROXY_AUTH_TOKEN:
        DCHECK_EQ(OK, rv);
        rv = DoGenerateProxyAuthToken();
        break;
      case STATE_GENERATE_PROXY_AUTH_TOKEN_COMPLETE:
        rv = DoGenerateProxyAuthTokenComplete(rv);
        break;
      case STATE_GENERATE_SERVER_AUTH_TOKEN:
        DCHECK_EQ(OK, rv);
        rv = DoGenerateServerAuthToken();
        break;
      case STATE_GENERATE_SERVER_AUTH_TOKEN_COMPLETE:
        rv = DoGenerateServerAuthTokenComplete(rv);
        break;
      case STATE_INIT_REQUEST_BODY:
        DCHECK_EQ(OK, rv);
        rv = DoInitRequestBody();
        break;
      case STATE_INIT_REQUEST_BODY_COMPLETE:
        rv = DoInitRequestBodyComplete(rv);
        break;
      case STATE_BUILD_REQUEST:
        DCHECK_EQ(OK, rv);
        net_log_.BeginEvent(NetLogEventType::HTTP_TRANSACTION_SEND_REQUEST);
        rv = DoBuildRequest();
        break;
      case STATE_BUILD_REQUEST_COMPLETE:
        rv = DoBuildRequestComplete(rv);
        break;
      case STATE_SEND_REQUEST:
        DCHECK_EQ(OK, rv);
        rv = DoSendRequest();
        break;
      case STATE_SEND_REQUEST_COMPLETE:
        rv = DoSendRequestComplete(rv);
        net_log_.EndEventWithNetErrorCode(
            NetLogEventType::HTTP_TRANSACTION_SEND_REQUEST, rv);
        break;
      case STATE_READ_HEADERS:
        DCHECK_EQ(OK, rv);
        net_log_.BeginEvent(NetLogEventType::HTTP_TRANSACTION_READ_HEADERS);
        rv = DoReadHeaders();
        break;
      case STATE_READ_HEADERS_COMPLETE:
        rv = DoReadHeadersComplete(rv);
        net_log_.EndEventWithNetErrorCode(
            NetLogEventType::HTTP_TRANSACTION_READ_HEADERS, rv);
        break;
      case STATE_READ_BODY:
        DCHECK_EQ(OK, rv);
        net_log_.BeginEvent(NetLogEventType::HTTP_TRANSACTION_READ_BODY);
        rv = DoReadBody();
        break;
      case STATE_READ_BODY_COMPLETE:
        rv = DoReadBodyComplete(rv);
        net_log_.EndEventWithNetErrorCode(
            NetLogEventType::HTTP_TRANSACTION_READ_BODY, rv);
        break;
      case STATE_DRAIN_BODY_FOR_AUTH_RESTART:
        DCHECK_EQ(OK, rv);
        net_log_.BeginEvent(
            NetLogEventType::HTTP_TRANSACTION_DRAIN_BODY_FOR_AUTH_RESTART);
        rv = DoDrainBodyForAuthRestart();
        break;
      case STATE_DRAIN_BODY_FOR_AUTH_RESTART_COMPLETE:
        rv = DoDrainBodyForAuthRestartComplete(rv);
        net_log_.EndEventWithNetErrorCode(
            NetLogEventType::HTTP_TRANSACTION_DRAIN_BODY_FOR_AUTH_RESTART, rv);
        break;
      default:
        NOTREACHED() << "bad state";
    }
  } while (rv != ERR_IO_PENDING && next_state_ != STATE_NONE);

  // Update `terminal_state_` on final states only.
  if (rv <= 0 && rv != ERR_IO_PENDING) {
    const bool sent_request = last_state >= STATE_SEND_REQUEST_COMPLETE;
    switch (rv) {
      case OK:
        terminal_state_ = last_state == STATE_READ_BODY_COMPLETE
                              ? TerminalState::kSuccess
                              : TerminalState::kResponseOk;
        break;

      case ERR_NETWORK_CHANGED:
        terminal_state_ =
            sent_request ? TerminalState::kNetworkChangedAfterSendingRequest
                         : TerminalState::kNetworkChangedBeforeSendingRequest;
        break;

      default:
        terminal_state_ = sent_request
                              ? TerminalState::kOtherErrorAfterSendingRequest
                              : TerminalState::kOtherErrorBeforeSendingRequest;
    }
  }

  return rv;
}

int HttpNetworkTransaction::DoCreateStream() {
  TRACE_EVENT("net", "HttpNetworkTransaction::CreateStream",
              NetLogWithSourceToFlow(net_log_), "retry_attempts",
              retry_attempts_, "num_restarts", num_restarts_);
  response_.network_accessed = true;

  next_state_ = STATE_CREATE_STREAM_COMPLETE;
  // IP based pooling is only disabled on a retry after 421 Misdirected Request
  // is received. Alternative Services are also disabled in this case (though
  // they can also be disabled when retrying after a QUIC error).
  if (!enable_ip_based_pooling_for_h2_) {
    DCHECK(!enable_alternative_services_);
  }

  create_stream_start_time_ = base::TimeTicks::Now();
  // Reset `create_stream_end_time__` to prevent an inconsistent state in
  // case that `DoCreateStream` is called multiple times.
  create_stream_end_time_ = base::TimeTicks();

  if (ForWebSocketHandshake()) {
    stream_request_ =
        session_->http_stream_factory()->RequestWebSocketHandshakeStream(
            *request_, priority_, /*allowed_bad_certs=*/observed_bad_certs_,
            this, websocket_handshake_stream_base_create_helper_,
            enable_ip_based_pooling_for_h2_, enable_alternative_services_,
            net_log_);
  } else {
    // TODO(crbug.com/414173943): Remove this histogram timer once we confirm
    // that time consumed by this method is different or the same for the HEv3
    // and non-HEv3 paths.
    base::ScopedUmaHistogramTimer histogram_timer(
        "Net.NetworkTransaction.RequestStreamCpuTime");
    stream_request_ = session_->http_stream_factory()->RequestStream(
        *request_, priority_, /*allowed_bad_certs=*/observed_bad_certs_, this,
        enable_ip_based_pooling_for_h2_, enable_alternative_services_,
        net_log_);
  }
  DCHECK(stream_request_.get());
  return ERR_IO_PENDING;
}

int HttpNetworkTransaction::DoCreateStreamComplete(int result) {
  CHECK(stream_request_);
  TRACE_EVENT("net", "HttpNetworkTransaction::CreateStreamComplete",
              NetLogWithSourceToFlow(net_log_),
              [&](perfetto::EventContext ctx) {
                AddTraceParamsForStreamRequestResult(std::move(ctx), result);
              });

  create_stream_end_time_ = base::TimeTicks::Now();
  stream_request_completion_details_ = stream_request_->completion_details();
  RecordStreamRequestResult(result);
  CopyConnectionAttemptsFromStreamRequest();
  if (result == OK) {
    next_state_ = STATE_CONNECTED_CALLBACK;
    DCHECK(stream_.get());
  } else if (result == ERR_HTTP_1_1_REQUIRED ||
             result == ERR_PROXY_HTTP_1_1_REQUIRED) {
    return HandleHttp11Required(result);
  } else if (result == ERR_NETWORK_CHANGED &&
             ShouldRetryBeforeSendingOnNetworkChanged()) {
    stream_request_.reset();
    return RetryBeforeSendingOnNetworkChanged();
  } else {
    // Handle possible client certificate errors that may have occurred if the
    // stream used SSL for one or more of the layers.
    result = HandleSSLClientAuthError(result);
  }

  // At this point we are done with the stream_request_.
  stream_request_.reset();
  return result;
}

int HttpNetworkTransaction::DoConnectedCallback() {
  TRACE_EVENT("net", "HttpNetworkTransaction::ConnectedCallback",
              NetLogWithSourceToFlow(net_log_));
  // Register the HttpRequestInfo object on the stream here so that it's
  // available when invoking the `connected_callback_`, as
  // HttpStream::GetAcceptChViaAlps() needs the HttpRequestInfo to retrieve
  // the ACCEPT_CH frame payload.
  stream_->RegisterRequest(request_);
  next_state_ = STATE_CONNECTED_CALLBACK_COMPLETE;

  int result = stream_->GetRemoteEndpoint(&remote_endpoint_);
  if (result != OK) {
    // `GetRemoteEndpoint()` fails when the underlying socket is not connected
    // anymore, even though the peer's address is known. This can happen when
    // we picked a socket from socket pools while it was still connected, but
    // the remote side closes it before we get a chance to send our request.
    // See if we should retry the request based on the error code we got.
    return HandleIOError(result);
  }

  if (connected_callback_.is_null()) {
    return OK;
  }

  // Fire off notification that we have successfully connected.
  TransportType type = TransportType::kDirect;
  if (!proxy_info_.is_direct()) {
    type = TransportType::kProxied;
  }

  bool is_issued_by_known_root = false;
  if (IsSecureRequest()) {
    SSLInfo ssl_info;
    CHECK(stream_);
    stream_->GetSSLInfo(&ssl_info);
    is_issued_by_known_root = ssl_info.is_issued_by_known_root;
  }

  connected_callback_start_time_ = base::TimeTicks::Now();
  // Reset `connected_callback_end_time_` to prevent an inconsistent state in
  // case that `DoConnectedCallback` is called multiple times.
  connected_callback_end_time_ = base::TimeTicks();

  return connected_callback_.Run(
      TransportInfo(type, remote_endpoint_,
                    std::string{stream_->GetAcceptChViaAlps()},
                    is_issued_by_known_root,
                    NextProtoFromString(response_.alpn_negotiated_protocol)),
      base::BindOnce(&HttpNetworkTransaction::ResumeAfterConnected,
                     base::Unretained(this)));
}

int HttpNetworkTransaction::DoConnectedCallbackComplete(int result) {
  TRACE_EVENT("net", "HttpNetworkTransaction::ConnectedCallbackComplete",
              NetLogWithSourceToFlow(net_log_), "result", result);
  if (result != OK) {
    if (stream_) {
      stream_->Close(/*not_reusable=*/false);
    }

    // Stop the state machine here if the call failed.
    return result;
  }

  next_state_ = STATE_INIT_STREAM;
  return OK;
}

int HttpNetworkTransaction::DoInitStream() {
  DCHECK(stream_.get());
  TRACE_EVENT("net", "HttpNetworkTransaction::InitStream",
              NetLogWithSourceToFlow(net_log_));
  next_state_ = STATE_INIT_STREAM_COMPLETE;

  initialize_stream_start_time_ = base::TimeTicks::Now();
  // Reset `initialize_stream_end_time_` to prevent an inconsistent state in
  // case that `DoInitStream()` is called multiple times.
  initialize_stream_end_time_ = base::TimeTicks();

  int rv = stream_->InitializeStream(can_send_early_data_, priority_, net_log_,
                                     io_callback_);

  // TODO(crbug.com/359404121): Remove this histogram after the investigation
  // completes.
  bool blocked = rv == ERR_IO_PENDING;
  if (blocked) {
    blocked_initialize_stream_start_time_ = initialize_stream_start_time_;
  }
  base::UmaHistogramBoolean(
      base::StrCat({"Net.NetworkTransaction.InitializeStreamBlocked",
                    IsGoogleHostWithAlpnH3(url_.host()) ? "GoogleHost." : ".",
                    NegotiatedProtocolToHistogramSuffix(negotiated_protocol_)}),
      blocked);
  return rv;
}

int HttpNetworkTransaction::DoInitStreamComplete(int result) {
  TRACE_EVENT("net", "HttpNetworkTransaction::InitStreamComplete",
              NetLogWithSourceToFlow(net_log_), "result", result);
  initialize_stream_end_time_ = base::TimeTicks::Now();

  // TODO(crbug.com/359404121): Remove this histogram after the investigation
  // completes.
  if (!blocked_initialize_stream_start_time_.is_null()) {
    base::UmaHistogramTimes(
        base::StrCat(
            {"Net.NetworkTransaction.InitializeStreamBlockTime",
             IsGoogleHostWithAlpnH3(url_.host()) ? "GoogleHost." : ".",
             NegotiatedProtocolToHistogramSuffix(negotiated_protocol_)}),
        initialize_stream_end_time_ - blocked_initialize_stream_start_time_);
  }

  if (result != OK) {
    if (result == ERR_NETWORK_CHANGED &&
        ShouldRetryBeforeSendingOnNetworkChanged()) {
      return RetryBeforeSendingOnNetworkChanged();
    }
    if (result < 0) {
      result = HandleIOError(result);
    }

    // The stream initialization failed, so this stream will never be useful.
    if (stream_) {
      total_received_bytes_ += stream_->GetTotalReceivedBytes();
      total_sent_bytes_ += stream_->GetTotalSentBytes();
    }
    SetStream(nullptr);

    return result;
  }

  next_state_ = STATE_GENERATE_PROXY_AUTH_TOKEN;
  return result;
}

int HttpNetworkTransaction::DoGenerateProxyAuthToken() {
  next_state_ = STATE_GENERATE_PROXY_AUTH_TOKEN_COMPLETE;
  if (!ShouldApplyProxyAuth()) {
    return OK;
  }
  HttpAuth::Target target = HttpAuth::AUTH_PROXY;
  GURL auth_url = AuthURL(target);
  // The proxy may have changed (for example due to fallback to another proxy
  // in the list) since the controller was created for a previous attempt on
  // this transaction. In that case, drop it and create a new one bound to the
  // current proxy. This is redundant with SetProxyInfo() when
  // kClearAuthControllersOnProxyChange is enabled.
  // TODO(crbug.com/40704785): Make sure to update the matching logic here when
  // fixing this bug.
  if (auth_controllers_[target].get() &&
      !auth_controllers_[target]->MatchesSchemeHostPort(
          url::SchemeHostPort(auth_url))) {
    auth_controllers_[target] = nullptr;
  }
  if (!auth_controllers_[target].get()) {
    auth_controllers_[target] = base::MakeRefCounted<HttpAuthController>(
        target, auth_url, request_->network_anonymization_key,
        session_->http_auth_cache(), session_->http_auth_handler_factory(),
        session_->host_resolver());
  }
  // This is only reached for GET proxies (see ShouldApplyProxyAuth()); CONNECT
  // proxy auth is handled by the proxy client sockets instead. GET proxy auth
  // controllers are never given a certificate, so pass an empty SSLInfo.
  //
  // GetStreamSSLInfo() would also return an empty SSLInfo here, because a GET
  // proxy is only used for "http" requests, so IsSecureRequest() is false. It
  // is not used, to avoid implying that the proxy's certificate could show up
  // here: GetStreamSSLInfo() only describes the destination server.
  //
  // As a result, GET proxy auth handlers derive no channel bindings and are not
  // pinned to the proxy's certificate. This is legacy behavior.
  return auth_controllers_[target]->MaybeGenerateAuthToken(
      request_, SSLInfo(), io_callback_, net_log_);
}

int HttpNetworkTransaction::DoGenerateProxyAuthTokenComplete(int rv) {
  DCHECK_NE(ERR_IO_PENDING, rv);
  if (rv == OK)
    next_state_ = STATE_GENERATE_SERVER_AUTH_TOKEN;
  return rv;
}

int HttpNetworkTransaction::DoGenerateServerAuthToken() {
  next_state_ = STATE_GENERATE_SERVER_AUTH_TOKEN_COMPLETE;
  HttpAuth::Target target = HttpAuth::AUTH_SERVER;
  if (!auth_controllers_[target].get()) {
    auth_controllers_[target] = base::MakeRefCounted<HttpAuthController>(
        target, AuthURL(target), request_->network_anonymization_key,
        session_->http_auth_cache(), session_->http_auth_handler_factory(),
        session_->host_resolver());
    if (request_->load_flags & LOAD_DO_NOT_USE_EMBEDDED_IDENTITY) {
      auth_controllers_[target]->DisableEmbeddedIdentity();
    }
  }
  if (!ShouldApplyServerAuth()) {
    return OK;
  }
  return auth_controllers_[target]->MaybeGenerateAuthToken(
      request_, GetStreamSSLInfo(), io_callback_, net_log_);
}

int HttpNetworkTransaction::DoGenerateServerAuthTokenComplete(int rv) {
  DCHECK_NE(ERR_IO_PENDING, rv);
  if (rv == OK)
    next_state_ = STATE_INIT_REQUEST_BODY;
  return rv;
}

int HttpNetworkTransaction::BuildRequestHeaders(
    bool using_http_proxy_without_tunnel) {
  request_headers_.SetHeader(HttpRequestHeaders::kHost,
                             GetHostAndOptionalPort(request_->url));

  // For compat with HTTP/1.0 servers and proxies:
  if (using_http_proxy_without_tunnel) {
    request_headers_.SetHeader(HttpRequestHeaders::kProxyConnection,
                               "keep-alive");
  } else {
    request_headers_.SetHeader(HttpRequestHeaders::kConnection, "keep-alive");
  }

  // Add a content length header?
  if (request_->upload_data_stream) {
    if (request_->upload_data_stream->is_chunked()) {
      request_headers_.SetHeader(
          HttpRequestHeaders::kTransferEncoding, "chunked");
    } else {
      request_headers_.SetHeader(
          HttpRequestHeaders::kContentLength,
          base::NumberToString(request_->upload_data_stream->size()));
    }
  } else if (request_->method == "POST" || request_->method == "PUT") {
    // An empty POST/PUT request still needs a content length.  As for HEAD,
    // IE and Safari also add a content length header.  Presumably it is to
    // support sending a HEAD request to an URL that only expects to be sent a
    // POST or some other method that normally would have a message body.
    // Firefox (40.0) does not send the header, and RFC 7230 & 7231
    // specify that it should not be sent due to undefined behavior.
    request_headers_.SetHeader(HttpRequestHeaders::kContentLength, "0");
  }

  // Honor load flags that impact proxy caches.
  if (request_->load_flags & LOAD_BYPASS_CACHE) {
    request_headers_.SetHeader(HttpRequestHeaders::kPragma, "no-cache");
    request_headers_.SetHeader(HttpRequestHeaders::kCacheControl, "no-cache");
  } else if (request_->load_flags & LOAD_VALIDATE_CACHE) {
    request_headers_.SetHeader(HttpRequestHeaders::kCacheControl, "max-age=0");
  }

  if (ShouldApplyProxyAuth() && HaveAuth(HttpAuth::AUTH_PROXY))
    auth_controllers_[HttpAuth::AUTH_PROXY]->AddAuthorizationHeader(
        &request_headers_);
  if (ShouldApplyServerAuth() && HaveAuth(HttpAuth::AUTH_SERVER))
    auth_controllers_[HttpAuth::AUTH_SERVER]->AddAuthorizationHeader(
        &request_headers_);

  request_headers_.MergeFrom(request_->extra_headers);

  if (modify_headers_callbacks_) {
    modify_headers_callbacks_.Run(&request_headers_);
  }

  response_.did_use_server_http_auth =
      request_headers_.HasHeader(HttpRequestHeaders::kAuthorization);
  return OK;
}

int HttpNetworkTransaction::DoInitRequestBody() {
  TRACE_EVENT("net", "HttpNetworkTransaction::InitRequestBody",
              NetLogWithSourceToFlow(net_log_));
  next_state_ = STATE_INIT_REQUEST_BODY_COMPLETE;
  int rv = OK;
  if (request_->upload_data_stream)
    rv = request_->upload_data_stream->Init(
        base::BindOnce(&HttpNetworkTransaction::OnIOComplete,
                       base::Unretained(this)),
        net_log_);
  return rv;
}

int HttpNetworkTransaction::DoInitRequestBodyComplete(int result) {
  TRACE_EVENT("net", "HttpNetworkTransaction::InitRequestBodyComplete",
              NetLogWithSourceToFlow(net_log_), "result", result);
  if (result == OK)
    next_state_ = STATE_BUILD_REQUEST;
  return result;
}

int HttpNetworkTransaction::DoBuildRequest() {
  TRACE_EVENT("net", "HttpNetworkTransaction::BuildRequest",
              NetLogWithSourceToFlow(net_log_));
  next_state_ = STATE_BUILD_REQUEST_COMPLETE;
  headers_valid_ = false;

  // This is constructed lazily (instead of within our Start method), so that
  // we have proxy info available.
  if (request_headers_.IsEmpty()) {
    bool using_http_proxy_without_tunnel = UsingHttpProxyWithoutTunnel();
    return BuildRequestHeaders(using_http_proxy_without_tunnel);
  }

  return OK;
}

int HttpNetworkTransaction::DoBuildRequestComplete(int result) {
  TRACE_EVENT("net", "HttpNetworkTransaction::BuildRequestComplete",
              NetLogWithSourceToFlow(net_log_), "result", result);
  if (result == OK) {
    next_state_ = STATE_SEND_REQUEST;
  }
  return result;
}

int HttpNetworkTransaction::DoSendRequest() {
  TRACE_EVENT("net", "HttpNetworkTransaction::SendRequest",
              NetLogWithSourceToFlow(net_log_));
  send_start_time_ = base::TimeTicks::Now();
  next_state_ = STATE_SEND_REQUEST_COMPLETE;

  if (base::FeatureList::IsEnabled(kLogDuplicateRequests) &&
      request_->method == "GET") {
    LogIfDuplicateRequest(request_->url, request_->is_main_frame_navigation);
  }

  stream_->SetRequestIdempotency(request_->idempotency);
  return stream_->SendRequest(request_headers_, &response_, io_callback_);
}

int HttpNetworkTransaction::DoSendRequestComplete(int result) {
  TRACE_EVENT("net", "HttpNetworkTransaction::SendRequestComplete",
              NetLogWithSourceToFlow(net_log_), "result", result);
  send_end_time_ = base::TimeTicks::Now();

  if (result == ERR_HTTP_1_1_REQUIRED ||
      result == ERR_PROXY_HTTP_1_1_REQUIRED) {
    return HandleHttp11Required(result);
  }

  if (result < 0)
    return HandleIOError(result);
  next_state_ = STATE_READ_HEADERS;
  return OK;
}

int HttpNetworkTransaction::DoReadHeaders() {
  TRACE_EVENT("net", "HttpNetworkTransaction::ReadHeaders",
              NetLogWithSourceToFlow(net_log_));
  next_state_ = STATE_READ_HEADERS_COMPLETE;
  return stream_->ReadResponseHeaders(io_callback_);
}

int HttpNetworkTransaction::DoReadHeadersComplete(int result) {
  TRACE_EVENT("net", "HttpNetworkTransaction::ReadHeadersComplete",
              NetLogWithSourceToFlow(net_log_), "result", result,
              "response_code",
              response_.headers ? response_.headers->response_code() : -1);
  // We can get a ERR_SSL_CLIENT_AUTH_CERT_NEEDED here due to SSL renegotiation.
  // Server certificate errors are impossible. Rather than reverify the new
  // server certificate, BoringSSL forbids server certificates from changing.
  DCHECK(!IsCertificateError(result));
  if (result == ERR_SSL_CLIENT_AUTH_CERT_NEEDED) {
    DCHECK(stream_.get());
    DCHECK(IsSecureRequest());
    // Should only reach this code when there's a certificate request.
    CHECK(response_.cert_request_info);

    total_received_bytes_ += stream_->GetTotalReceivedBytes();
    total_sent_bytes_ += stream_->GetTotalSentBytes();
    stream_->Close(true);
    SetStream(nullptr);
  }

  if (result == ERR_HTTP_1_1_REQUIRED ||
      result == ERR_PROXY_HTTP_1_1_REQUIRED) {
    return HandleHttp11Required(result);
  }

  // ERR_CONNECTION_CLOSED is treated differently at this point; if partial
  // response headers were received, we do the best we can to make sense of it
  // and send it back up the stack.
  //
  // TODO(davidben): Consider moving this to HttpBasicStream, It's a little
  // bizarre for SPDY. Assuming this logic is useful at all.
  // TODO(davidben): Bubble the error code up so we do not cache?
  if (result == ERR_CONNECTION_CLOSED && response_.headers.get())
    result = OK;

  if (ForWebSocketHandshake()) {
    RecordWebSocketFallbackResult(
        result, http_1_1_was_required_,
        HttpConnectionInfoToCoarse(response_.connection_info));
  }

  if (result < 0)
    return HandleIOError(result);

  // A stream must not report success without providing response headers.
  CHECK(response_.headers);

  // Check for a 103 Early Hints response.
  if (response_.headers->response_code() == HTTP_EARLY_HINTS) {
    NetLogResponseHeaders(
        net_log_,
        NetLogEventType::HTTP_TRANSACTION_READ_EARLY_HINTS_RESPONSE_HEADERS,
        response_.headers.get());

    // Early Hints does not make sense for a WebSocket handshake.
    if (ForWebSocketHandshake()) {
      return ERR_FAILED;
    }

    // TODO(crbug.com/40496584): Validate headers?  "Content-Encoding" etc
    // should not appear since informational responses can't contain content.
    // https://www.rfc-editor.org/rfc/rfc9110#name-informational-1xx

    if (EarlyHintsAreAllowedOn(response_.connection_info) &&
        early_response_headers_callback_) {
      // Process Alt-Svc headers so that QUIC session can be set up sooner
      ProcessAltSvcHeader();

      early_response_headers_callback_.Run(std::move(response_.headers));
    }

    // Clear response headers before reading the final response, so that if the
    // connection is closed before the final response is received, the
    // ERR_CONNECTION_CLOSED logic above doesn't treat the request as
    // successful. This also puts us in the same state whether we passed
    // ownership of headers to `early_response_headers_callback_` or not.
    response_.headers = nullptr;
    received_informational_response_ = true;
    next_state_ = STATE_READ_HEADERS;
    return OK;
  }

  if (!ContentEncodingsValid())
    return ERR_CONTENT_DECODING_FAILED;

  // On a 408 response from the server ("Request Timeout") on a stale socket,
  // retry the request for HTTP/1.1 but not HTTP/2 or QUIC because those
  // multiplex requests and have no need for 408.
  if (response_.headers->response_code() == HTTP_REQUEST_TIMEOUT &&
      HttpConnectionInfoToCoarse(response_.connection_info) ==
          HttpConnectionInfoCoarse::kHTTP1 &&
      stream_->IsConnectionReused()) {
#if BUILDFLAG(ENABLE_REPORTING)
    GenerateNetworkErrorLoggingReport(OK);
#endif  // BUILDFLAG(ENABLE_REPORTING)
    net_log_.AddEventWithNetErrorCode(
        NetLogEventType::HTTP_TRANSACTION_RESTART_AFTER_ERROR,
        response_.headers->response_code());
    // This will close the socket - it would be weird to try and reuse it, even
    // if the server doesn't actually close it.
    ResetConnectionAndRequestForResend(RetryReason::kHttpRequestTimeout);
    return OK;
  }

  NetLogResponseHeaders(net_log_,
                        NetLogEventType::HTTP_TRANSACTION_READ_RESPONSE_HEADERS,
                        response_.headers.get());
  if (response_headers_callback_)
    response_headers_callback_.Run(response_.headers);

  if (response_.headers->GetHttpVersion() < HttpVersion(1, 0)) {
    // HTTP/0.9 doesn't support the PUT method, so lack of response headers
    // indicates a buggy server.  See:
    // https://bugzilla.mozilla.org/show_bug.cgi?id=193921
    if (request_->method == "PUT")
      return ERR_METHOD_NOT_SUPPORTED;
  }

  if (response_.headers->response_code() == HTTP_TOO_EARLY) {
    if (can_send_early_data_ && IsSecureRequest()) {
      SSLInfo ssl_info;
      stream_->GetSSLInfo(&ssl_info);
      if (ssl_info.is_valid() && ssl_info.early_data_accepted) {
        return HandleIOError(ERR_EARLY_DATA_REJECTED);
      }
    }
  }

  // Check for an intermediate 100 Continue response.  An origin server is
  // allowed to send this response even if we didn't ask for it, so we just
  // need to skip over it.
  // We treat any other 1xx in this same way unless:
  //  * The response is 103, which is already handled above
  //  * This is a WebSocket request, in which case we pass it on up.
  if (response_.headers->response_code() / 100 == 1 &&
      !ForWebSocketHandshake()) {
    // As in the 103 Early Hints case above, clear headers so a connection close
    // before the final response results in an error.
    response_.headers = nullptr;
    received_informational_response_ = true;
    next_state_ = STATE_READ_HEADERS;
    return OK;
  }

  const bool has_body_with_null_source =
      request_->upload_data_stream &&
      request_->upload_data_stream->has_null_source();
  if (response_.headers->response_code() == 421 &&
      (enable_ip_based_pooling_for_h2_ || enable_alternative_services_) &&
      !has_body_with_null_source) {
#if BUILDFLAG(ENABLE_REPORTING)
    GenerateNetworkErrorLoggingReport(OK);
#endif  // BUILDFLAG(ENABLE_REPORTING)
    // Retry the request with both IP based pooling and Alternative Services
    // disabled.
    enable_ip_based_pooling_for_h2_ = false;
    enable_alternative_services_ = false;
    net_log_.AddEvent(
        NetLogEventType::HTTP_TRANSACTION_RESTART_MISDIRECTED_REQUEST);
    ResetConnectionAndRequestForResend(RetryReason::kHttpMisdirectedRequest);
    return OK;
  }

  ProcessAltSvcHeader();

  int rv = HandleAuthChallenge();
  if (rv != OK)
    return rv;

#if BUILDFLAG(ENABLE_REPORTING)
  // Note: This just handles the legacy Report-To header, which is still
  // required for NEL. The newer Reporting-Endpoints header is processed in
  // network::PopulateParsedHeaders().
  ProcessReportToHeader();

  // Note: Unless there is a pre-existing NEL policy for this origin, any NEL
  // reports generated before the NEL header is processed here will just be
  // dropped by the NetworkErrorLoggingService.
  ProcessNetworkErrorLoggingHeader();

  // Generate NEL report here if we have to report an HTTP error (4xx or 5xx
  // code), or if the response body will not be read, or on a redirect.
  // Note: This will report a success for a redirect even if an error is
  // encountered later while draining the body.
  int response_code = response_.headers->response_code();
  std::optional<base::ByteSize> content_length =
      response_.headers->GetContentLength();
  if ((response_code >= 400 && response_code < 600) ||
      response_code == HTTP_NO_CONTENT || response_code == HTTP_RESET_CONTENT ||
      response_code == HTTP_NOT_MODIFIED || request_->method == "HEAD" ||
      (content_length && content_length->is_zero()) ||
      response_.headers->IsRedirect(/*location=*/nullptr)) {
    GenerateNetworkErrorLoggingReport(OK);
  }
#endif  // BUILDFLAG(ENABLE_REPORTING)

  MaybeRecordTimeToResponseHeaders();

  headers_valid_ = true;

  // We have reached the end of Start state machine, set the RequestInfo to
  // null.
  // RequestInfo is a member of the HttpTransaction's consumer and is useful
  // only until the final response headers are received. Clearing it will ensure
  // that HttpRequestInfo is only used up until final response headers are
  // received. Clearing is allowed so that the transaction can be disassociated
  // from its creating consumer in cases where it is shared for writing to the
  // cache. It is also safe to set it to null at this point since
  // upload_data_stream is also not used in the Read state machine.
  if (pending_auth_target_ == HttpAuth::AUTH_NONE)
    request_ = nullptr;

  return OK;
}

int HttpNetworkTransaction::DoReadBody() {
  TRACE_EVENT("net", "HttpNetworkTransaction::ReadBody",
              NetLogWithSourceToFlow(net_log_));
  DCHECK(read_buf_.get());
  DCHECK_GT(read_buf_len_, 0);
  DCHECK(stream_ != nullptr);

  next_state_ = STATE_READ_BODY_COMPLETE;
  return stream_->ReadResponseBody(
      read_buf_.get(), read_buf_len_, io_callback_);
}

int HttpNetworkTransaction::DoReadBodyComplete(int result) {
  // We are done with the Read call.
  bool done = false;
  if (result <= 0) {
    DCHECK_NE(ERR_IO_PENDING, result);
    done = true;
  } else {
    received_body_bytes_ += base::ByteSize(base::as_unsigned(result));
  }

  TRACE_EVENT("net", "HttpNetworkTransaction::ReadBodyComplete",
              NetLogWithSourceToFlow(net_log_), "result", result,
              "received_body_bytes", received_body_bytes_.InBytes());

  // Clean up connection if we are done.
  if (done) {
    // Note: Just because IsResponseBodyComplete is true, we're not
    // necessarily "done".  We're only "done" when it is the last
    // read on this HttpNetworkTransaction, which will be signified
    // by a zero-length read.
    // TODO(mbelshe): The keep-alive property is really a property of
    //    the stream.  No need to compute it here just to pass back
    //    to the stream's Close function.
    bool keep_alive =
        stream_->IsResponseBodyComplete() && stream_->CanReuseConnection();

    stream_->Close(!keep_alive);
    // Note: we don't reset the stream here.  We've closed it, but we still
    // need it around so that callers can call methods such as
    // GetUploadProgress() and have them be meaningful.
    // TODO(mbelshe): This means we closed the stream here, and we close it
    // again in ~HttpNetworkTransaction.  Clean that up.

    // The next Read call will return 0 (EOF).

    // This transaction was successful. If it had been retried because of an
    // error with an alternative service, mark that alternative service broken.
    if (!enable_alternative_services_ &&
        retried_alternative_service_.protocol != NextProto::kProtoUnknown) {
      session_->http_server_properties()->MarkAlternativeServiceBroken(
          retried_alternative_service_, network_anonymization_key_);
    }

#if BUILDFLAG(ENABLE_REPORTING)
    GenerateNetworkErrorLoggingReport(result);
#endif  // BUILDFLAG(ENABLE_REPORTING)
  }

  // Clear these to avoid leaving around old state.
  read_buf_ = nullptr;
  read_buf_len_ = 0;

  return result;
}

int HttpNetworkTransaction::DoDrainBodyForAuthRestart() {
  // This method differs from DoReadBody only in the next_state_.  So we just
  // call DoReadBody and override the next_state_.  Perhaps there is a more
  // elegant way for these two methods to share code.
  int rv = DoReadBody();
  DCHECK(next_state_ == STATE_READ_BODY_COMPLETE);
  next_state_ = STATE_DRAIN_BODY_FOR_AUTH_RESTART_COMPLETE;
  return rv;
}

// TODO(wtc): This method and the DoReadBodyComplete method are almost
// the same.  Figure out a good way for these two methods to share code.
int HttpNetworkTransaction::DoDrainBodyForAuthRestartComplete(int result) {
  // keep_alive defaults to true because the very reason we're draining the
  // response body is to reuse the connection for auth restart.
  bool done = false, keep_alive = true;
  if (result < 0) {
    // Error or closed connection while reading the socket.
    // Note: No Network Error Logging report is generated here because a report
    // will have already been generated for the original request due to the auth
    // challenge, so a second report is not generated for the same request here.
    done = true;
    keep_alive = false;
  } else if (stream_->IsResponseBodyComplete()) {
    done = true;
  }

  if (done) {
    DidDrainBodyForAuthRestart(keep_alive);
  } else {
    // Keep draining.
    next_state_ = STATE_DRAIN_BODY_FOR_AUTH_RESTART;
  }

  return OK;
}

#if BUILDFLAG(ENABLE_REPORTING)
void HttpNetworkTransaction::ProcessReportToHeader() {
  std::optional<std::string> value =
      response_.headers->GetNormalizedHeader("Report-To");
  if (!value) {
    return;
  }

  ReportingService* reporting_service = session_->reporting_service();
  if (!reporting_service)
    return;

  // Only accept Report-To headers on HTTPS connections that have no
  // certificate errors.
  if (!response_.ssl_info.is_valid())
    return;
  if (IsCertStatusError(response_.ssl_info.cert_status))
    return;

  reporting_service->ProcessReportToHeader(url::Origin::Create(url_),
                                           network_anonymization_key_, *value);
}

void HttpNetworkTransaction::ProcessNetworkErrorLoggingHeader() {
  std::optional<std::string> value = response_.headers->GetNormalizedHeader(
      NetworkErrorLoggingService::kHeaderName);
  if (!value) {
    return;
  }

  NetworkErrorLoggingService* network_error_logging_service =
      session_->network_error_logging_service();
  if (!network_error_logging_service)
    return;

  // Don't accept NEL headers received via a proxy, because the IP address of
  // the destination server is not known.
  if (response_.WasFetchedViaProxy()) {
    return;
  }

  // Only accept NEL headers on HTTPS connections that have no certificate
  // errors.
  if (!response_.ssl_info.is_valid() ||
      IsCertStatusError(response_.ssl_info.cert_status)) {
    return;
  }

  if (remote_endpoint_.address().empty())
    return;

  network_error_logging_service->OnHeader(network_anonymization_key_,
                                          url::Origin::Create(url_),
                                          remote_endpoint_.address(), *value);
}

void HttpNetworkTransaction::GenerateNetworkErrorLoggingReportIfError(int rv) {
  if (rv < 0 && rv != ERR_IO_PENDING)
    GenerateNetworkErrorLoggingReport(rv);
}

void HttpNetworkTransaction::GenerateNetworkErrorLoggingReport(int rv) {
  // |rv| should be a valid Error
  DCHECK_NE(rv, ERR_IO_PENDING);
  DCHECK_LE(rv, 0);

  if (network_error_logging_report_generated_ ||
      network_error_logging_report_deferred_) {
    return;
  }
  network_error_logging_report_generated_ = true;

  NetworkErrorLoggingService* service =
      session_->network_error_logging_service();
  if (!service)
    return;

  // Don't report on proxy auth challenges.
  if (response_.headers && response_.headers->response_code() ==
                               HTTP_PROXY_AUTHENTICATION_REQUIRED) {
    return;
  }

  // Don't generate NEL reports if we are behind a proxy, to avoid leaking
  // internal network details.
  if (response_.WasFetchedViaProxy()) {
    return;
  }

  // Ignore errors from non-HTTPS origins.
  if (!url_.SchemeIsCryptographic())
    return;

  NetworkErrorLoggingService::RequestDetails details;

  details.network_anonymization_key = network_anonymization_key_;
  details.uri = url_;
  if (!request_referrer_.empty())
    details.referrer = GURL(request_referrer_);
  details.user_agent = request_user_agent_;
  if (!remote_endpoint_.address().empty()) {
    details.server_ip = remote_endpoint_.address();
  } else if (!connection_attempts_.empty()) {
    // When we failed to connect to the server, `remote_endpoint_` is not set.
    // In such case, we use the last endpoint address of `connection_attempts_`
    // for the NEL report. This address information is important for the
    // downgrade step to protect against port scan attack.
    // https://www.w3.org/TR/network-error-logging/#generate-a-network-error-report
    details.server_ip = connection_attempts_.back().endpoint.address();
  } else {
    details.server_ip = IPAddress();
  }
  // Also report any other addresses that were contacted, so that the downgrade
  // step can take all of them into account when the resolved address list
  // contained more than one address.
  for (const auto& attempt : connection_attempts_) {
    if (attempt.endpoint.address() != details.server_ip) {
      details.other_server_ips.push_back(attempt.endpoint.address());
    }
  }
  // HttpResponseHeaders::response_code() returns 0 if response code couldn't
  // be parsed, which is also how NEL represents the same.
  if (response_.headers) {
    details.status_code = response_.headers->response_code();
  } else {
    details.status_code = 0;
  }
  // If we got response headers, assume that the connection used HTTP/1.1
  // unless ALPN negotiation tells us otherwise (handled below).
  if (response_.was_alpn_negotiated) {
    details.protocol = response_.alpn_negotiated_protocol;
  } else {
    details.protocol = "http/1.1";
  }
  details.method = request_method_;
  details.elapsed_time = base::TimeTicks::Now() - start_timeticks_;
  details.type = static_cast<Error>(rv);
  details.reporting_upload_depth = request_reporting_upload_depth_;

  service->OnRequest(std::move(details));
}
#endif  // BUILDFLAG(ENABLE_REPORTING)

int HttpNetworkTransaction::HandleHttp11Required(int error) {
  DCHECK(error == ERR_HTTP_1_1_REQUIRED ||
         error == ERR_PROXY_HTTP_1_1_REQUIRED);

  http_1_1_was_required_ = true;

  // HttpServerProperties should have been updated, so when the request is sent
  // again, it will automatically use HTTP/1.1.
  ResetConnectionAndRequestForResend(RetryReason::kHttp11Required);
  return OK;
}

int HttpNetworkTransaction::HandleSSLClientAuthError(int error) {
  // Client certificate errors may come from either the origin server or the
  // proxy.
  //
  // Origin errors are handled here, while most proxy errors are handled in the
  // HttpStreamFactory and below, while handshaking with the proxy. However, in
  // TLS 1.2 with False Start, or TLS 1.3, client certificate errors are
  // reported immediately after the handshake. The error will then surface out
  // of the first Read() rather than Connect().
  //
  // If the request is tunneled (i.e. the origin is HTTPS), this first Read()
  // occurs while establishing the tunnel and HttpStreamFactory handles the
  // proxy error. However, if the request is not tunneled (i.e. the origin is
  // HTTP), this first Read() happens late and is ultimately surfaced out of
  // DoReadHeadersComplete(). This method will then be responsible for both
  // origin and proxy errors.
  //
  // See https://crbug.com/828965.
  if (error != ERR_SSL_PROTOCOL_ERROR && !IsClientCertificateError(error)) {
    return error;
  }

  bool is_server = !UsingHttpProxyWithoutTunnel();
  HostPortPair host_port_pair;
  // TODO(crbug.com/40284947): Remove check and return error when
  // multi-proxy chain.
  if (is_server) {
    host_port_pair = HostPortPair::FromURL(request_->url);
  } else {
    CHECK(proxy_info_.proxy_chain().is_single_proxy());
    host_port_pair = proxy_info_.proxy_chain().First().host_port_pair();
  }

  // Check that something in the proxy chain or endpoint are using HTTPS.
  if (DCHECK_IS_ON()) {
    bool server_using_tls = IsSecureRequest();
    bool proxy_using_tls = proxy_info_.AnyProxyInChain(
        [](const ProxyServer& s) { return s.is_secure_http_like(); });
    DCHECK(server_using_tls || proxy_using_tls);
  }

  if (session_->ssl_client_context()->ClearClientCertificate(host_port_pair)) {
    // The private key handle may have gone stale due to, e.g., the user
    // unplugging their smartcard. Operating systems do not provide reliable
    // notifications for this, so if the signature failed and the user was
    // not already prompted for certificate on this request, retry to ask
    // the user for a new one.
    //
    // TODO(davidben): There is no corresponding feature for proxy client
    // certificates. Ideally this would live at a lower level, common to both,
    // but |configured_client_cert_for_server_| is not accessible below the
    // socket pools.
    if (is_server && error == ERR_SSL_CLIENT_AUTH_SIGNATURE_FAILED &&
        !configured_client_cert_for_server_ && !HasExceededMaxRetries()) {
      retry_attempts_++;
      net_log_.AddEventWithNetErrorCode(
          NetLogEventType::HTTP_TRANSACTION_RESTART_AFTER_ERROR, error);
      ResetConnectionAndRequestForResend(
          RetryReason::kSslClientAuthSignatureFailed);
      return OK;
    }
  }
  return error;
}

// static
std::optional<HttpNetworkTransaction::RetryReason>
HttpNetworkTransaction::GetRetryReasonForIOError(int error) {
  switch (error) {
    case ERR_CONNECTION_RESET:
      return RetryReason::kConnectionReset;
    case ERR_CONNECTION_CLOSED:
      return RetryReason::kConnectionClosed;
    case ERR_CONNECTION_ABORTED:
      return RetryReason::kConnectionAborted;
    case ERR_SOCKET_NOT_CONNECTED:
      return RetryReason::kSocketNotConnected;
    case ERR_EMPTY_RESPONSE:
      return RetryReason::kEmptyResponse;
    case ERR_EARLY_DATA_REJECTED:
      return RetryReason::kEarlyDataRejected;
    case ERR_WRONG_VERSION_ON_EARLY_DATA:
      return RetryReason::kWrongVersionOnEarlyData;
    case ERR_HTTP2_PING_FAILED:
      return RetryReason::kHttp2PingFailed;
    case ERR_HTTP2_SERVER_REFUSED_STREAM:
      return RetryReason::kHttp2ServerRefusedStream;
    case ERR_QUIC_HANDSHAKE_FAILED:
      return RetryReason::kQuicHandshakeFailed;
    case ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED:
      return RetryReason::kQuicGoawayRequestCanBeRetried;
    case ERR_QUIC_PROTOCOL_ERROR:
      return RetryReason::kQuicProtocolError;
    case ERR_SESSION_GOING_AWAY:
      return RetryReason::kSessionGoingAway;
  }
  return std::nullopt;
}

// static
std::string_view HttpNetworkTransaction::RetryReasonToHistogramSuffix(
    RetryReason retry_reason) {
  switch (retry_reason) {
    case RetryReason::kQuicHandshakeFailed:
      return "QuicHandshakeFailed";
    case RetryReason::kQuicProtocolError:
      return "QuicProtocolError";
    case RetryReason::kQuicGoawayRequestCanBeRetried:
      return "QuicGoawayRequestCanBeRetried";
    default:
      return "Other";
  }
}

// This method determines whether it is safe to resend the request after an
// IO error. It should only be called in response to errors received before
// final set of response headers have been successfully parsed, that the
// transaction may need to be retried on.
// It should not be used in other cases, such as a Connect error.
int HttpNetworkTransaction::HandleIOError(int error) {
  // Because the peer may request renegotiation with client authentication at
  // any time, check and handle client authentication errors.
  error = HandleSSLClientAuthError(error);

#if BUILDFLAG(ENABLE_REPORTING)
  GenerateNetworkErrorLoggingReportIfError(error);
#endif  // BUILDFLAG(ENABLE_REPORTING)

  std::optional<HttpNetworkTransaction::RetryReason> retry_reason =
      GetRetryReasonForIOError(error);
  if (!retry_reason) {
    return error;
  }
  switch (*retry_reason) {
    // If we try to reuse a connection that the server is in the process of
    // closing, we may end up successfully writing out our request (or a
    // portion of our request) only to find a connection error when we try to
    // read from (or finish writing to) the socket.
    case RetryReason::kConnectionReset:
    case RetryReason::kConnectionClosed:
    case RetryReason::kConnectionAborted:
    // There can be a race between the socket pool checking checking whether a
    // socket is still connected, receiving the FIN, and sending/reading data
    // on a reused socket.  If we receive the FIN between the connectedness
    // check and writing/reading from the socket, we may first learn the socket
    // is disconnected when we get a ERR_SOCKET_NOT_CONNECTED.  This will most
    // likely happen when trying to retrieve its IP address.
    // See http://crbug.com/105824 for more details.
    case RetryReason::kSocketNotConnected:
    // If a socket is closed on its initial request, HttpStreamParser returns
    // ERR_EMPTY_RESPONSE. This may still be close/reuse race if the socket was
    // preconnected but failed to be used before the server timed it out.
    case RetryReason::kEmptyResponse:
      if (ShouldResendRequest()) {
        if (retry_attempts_on_connection_errors_ >=
            kMaxRetryAttemptsOnConnectionErrors) {
          base::UmaHistogramBoolean(
              "Net.NetworkTransaction.TooManyRetriesOnConnectionErrors", true);
          base::UmaHistogramBoolean(
              base::StrCat(
                  {"Net.NetworkTransaction.TooManyRetriesOnConnectionErrors.",
                   NegotiatedProtocolToHistogramSuffix(negotiated_protocol_)}),
              true);
          return ERR_TOO_MANY_RETRIES;
        }

        base::UmaHistogramSparse(
            "Net.NetworkTransaction.RetryOnConnectionErrors", -error);
        base::UmaHistogramSparse(
            base::StrCat(
                {"Net.NetworkTransaction.RetryOnConnectionErrors.",
                 NegotiatedProtocolToHistogramSuffix(negotiated_protocol_)}),
            -error);

        if (retry_attempts_on_connection_errors_ == 0) {
          initial_connection_error_ = error;
        }

        retry_attempts_on_connection_errors_++;
        net_log_.AddEventWithNetErrorCode(
            NetLogEventType::HTTP_TRANSACTION_RESTART_AFTER_ERROR, error);
        ResetConnectionAndRequestForResend(*retry_reason);
        // Workaround for priority starvation: If the Network Service Task
        // Scheduler is enabled, high-priority retries can repeatedly bypass the
        // DEFAULT-priority tasks that detect connection closure and clean the
        // session pool. This creates a cycle where we keep picking the same
        // stale session. See crbug.com/482074640 for details.
        //
        // By yielding (PostTask) at DEFAULT priority after several attempts, we
        // restore FIFO ordering relative to the cleanup tasks, allowing the
        // pool to be scrubbed before the next retry.
        //
        // TODO(crbug.com/482074640): Write unit tests to reproduce this issue.
        if (base::FeatureList::IsEnabled(
                features::kAsyncRetryOnTooManyConnectionErrors) &&
            // For performance reasons, we initially retry synchronously.
            // However, after a threshold of attempts, we switch to asynchronous
            // retry to break potential priority starvation loops as described
            // above.
            retry_attempts_on_connection_errors_ >=
                kAsyncRetryThresholdOnConnectionErrors) {
          base::UmaHistogramBoolean(
              "Net.NetworkTransaction.AsyncRetryOnTooManyConnectionErrors."
              "Every",
              true);
          base::UmaHistogramBoolean(
              base::StrCat(
                  {"Net.NetworkTransaction.AsyncRetryOnTooManyConnectionErrors."
                   "Every.",
                   NegotiatedProtocolToHistogramSuffix(negotiated_protocol_)}),
              true);
          if (retry_attempts_on_connection_errors_ ==
              kAsyncRetryThresholdOnConnectionErrors) {
            base::UmaHistogramBoolean(
                kAsyncRetryOnTooManyConnectionErrorsFirstHistogram, true);
            base::UmaHistogramBoolean(
                base::StrCat(
                    {kAsyncRetryOnTooManyConnectionErrorsFirstHistogram, ".",
                     NegotiatedProtocolToHistogramSuffix(
                         negotiated_protocol_)}),
                true);
            base::UmaHistogramSparse(
                "Net.NetworkTransaction.InitialErrorOnAsyncRetry",
                -initial_connection_error_);
            base::UmaHistogramSparse(
                base::StrCat(
                    {"Net.NetworkTransaction.InitialErrorOnAsyncRetry.",
                     NegotiatedProtocolToHistogramSuffix(
                         negotiated_protocol_)}),
                -initial_connection_error_);
          }
          // Use WeakPtr to prevent a potential dangling pointer crash. See
          // http://crbug.com/506964502 for more details.
          base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE, base::BindOnce(&HttpNetworkTransaction::OnIOComplete,
                                        weak_ptr_factory_.GetWeakPtr(), OK));
          return ERR_IO_PENDING;
        }
        return OK;
      }
      return error;
    case RetryReason::kEarlyDataRejected:
    case RetryReason::kWrongVersionOnEarlyData:
      net_log_.AddEventWithNetErrorCode(
          NetLogEventType::HTTP_TRANSACTION_RESTART_AFTER_ERROR, error);
      // Disable early data on a reset.
      can_send_early_data_ = false;
      ResetConnectionAndRequestForResend(*retry_reason);
      return OK;
    case RetryReason::kHttp2PingFailed:
    case RetryReason::kHttp2ServerRefusedStream:
    case RetryReason::kQuicHandshakeFailed:
    case RetryReason::kQuicGoawayRequestCanBeRetried:
      if (HasExceededMaxRetries()) {
        return error;
      }
      net_log_.AddEventWithNetErrorCode(
          NetLogEventType::HTTP_TRANSACTION_RESTART_AFTER_ERROR, error);
      retry_attempts_++;
      ResetConnectionAndRequestForResend(*retry_reason);
      return OK;
    case RetryReason::kSessionGoingAway:
      if (HasExceededMaxRetries()) {
        return error;
      }
      net_log_.AddEventWithNetErrorCode(
          NetLogEventType::HTTP_TRANSACTION_RESTART_AFTER_ERROR, error);
      retry_attempts_++;
      ResetConnectionAndRequestForResend(*retry_reason);
      // Post asynchronously so all NetworkChangeNotifier / SSLClientContext
      // observers finish flushing downstream socket and session pools before
      // the retry attempts a new stream.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&HttpNetworkTransaction::OnIOComplete,
                                    weak_ptr_factory_.GetWeakPtr(), OK));
      return ERR_IO_PENDING;
    case RetryReason::kQuicProtocolError:
      if (HasExceededMaxRetries() || HasReceivedResponse() ||
          !stream_->GetAlternativeService(&retried_alternative_service_)) {
        // If any response headers (including informational ones) have already
        // been received and passed up then the request can not be retried.
        // Also, if there was no alternative service used for this request,
        // then there is no alternative service to be disabled.
        return error;
      }

      if (session_->http_server_properties()->IsAlternativeServiceBroken(
              retried_alternative_service_, network_anonymization_key_)) {
        // If the alternative service was marked as broken while the request
        // was in flight, retry the request which will not use the broken
        // alternative service.
        net_log_.AddEventWithNetErrorCode(
            NetLogEventType::HTTP_TRANSACTION_RESTART_AFTER_ERROR, error);
        retry_attempts_++;
        ResetConnectionAndRequestForResend(*retry_reason);
        return OK;
      } else if (session_->context()
                     .quic_context->params()
                     ->retry_without_alt_svc_on_quic_errors) {
        // Disable alternative services for this request and retry it. If the
        // retry succeeds, then the alternative service will be marked as
        // broken then.
        enable_alternative_services_ = false;
        net_log_.AddEventWithNetErrorCode(
            NetLogEventType::HTTP_TRANSACTION_RESTART_AFTER_ERROR, error);
        retry_attempts_++;
        ResetConnectionAndRequestForResend(*retry_reason);
        return OK;
      }
      return error;

    // The following reasons are not covered here.
    case RetryReason::kHttpRequestTimeout:
    case RetryReason::kHttpMisdirectedRequest:
    case RetryReason::kHttp11Required:
    case RetryReason::kSslClientAuthSignatureFailed:
    case RetryReason::kNetworkChangedBeforeSending:
      NOTREACHED();
  }
  NOTREACHED();
}

void HttpNetworkTransaction::ResetStateForRestart() {
  CHECK(!stream_);
  ResetStateForAuthRestart();
}

void HttpNetworkTransaction::ResetStateForAuthRestart() {
  send_start_time_ = base::TimeTicks();
  send_end_time_ = base::TimeTicks();

  pending_auth_target_ = HttpAuth::AUTH_NONE;
  read_buf_ = nullptr;
  read_buf_len_ = 0;
  headers_valid_ = false;
  received_informational_response_ = false;
  request_headers_.Clear();
  response_ = HttpResponseInfo();
  SetProxyInfoInResponse(proxy_info_, &response_);
  establishing_tunnel_ = false;
  remote_endpoint_ = IPEndPoint();
  net_error_details_.quic_broken = false;
  net_error_details_.quic_connection_error = quic::QUIC_NO_ERROR;
  terminal_state_ = TerminalState::kAborted;
  attempt_start_timeticks_ = base::TimeTicks::Now();
#if BUILDFLAG(ENABLE_REPORTING)
  network_error_logging_report_generated_ = false;
  network_error_logging_report_deferred_ = false;
  start_timeticks_ = attempt_start_timeticks_;
#endif  // BUILDFLAG(ENABLE_REPORTING)
}

void HttpNetworkTransaction::SetStream(std::unique_ptr<HttpStream> new_stream) {
  if (stream_) {
    stream_->PopulateNetErrorDetails(&net_error_details_);
    // TODO(mbelshe): The stream_ should be able to compute whether or not the
    //                stream should be kept alive.  No reason to compute here
    //                and pass it in.
    if (!stream_->CanReuseConnection() || next_state_ != STATE_NONE ||
        close_connection_on_destruction_) {
      stream_->Close(/*not_reusable=*/true);
    } else if (stream_->IsResponseBodyComplete()) {
      // If the response body is complete, we can just reuse the socket.
      stream_->Close(/*not_reusable=*/false);
    } else {
      // Otherwise, we try to drain the response body.
      stream_.release()->Drain(session_);
    }
  }
  stream_ = std::move(new_stream);
}

HttpResponseHeaders* HttpNetworkTransaction::GetResponseHeaders() const {
  return response_.headers.get();
}

bool HttpNetworkTransaction::HasReceivedResponse() const {
  return GetResponseHeaders() != nullptr || received_informational_response_;
}

bool HttpNetworkTransaction::ShouldResendRequest() const {
  bool connection_is_proven = stream_->IsConnectionReused();

  // NOTE: we resend a request only if we reused a keep-alive connection.
  // This automatically prevents an infinite resend loop because we'll run
  // out of the cached keep-alive connections eventually.
  return connection_is_proven && !HasReceivedResponse();
}

bool HttpNetworkTransaction::HasExceededMaxRetries() const {
  return (retry_attempts_ >= kMaxRetryAttempts);
}

bool HttpNetworkTransaction::ShouldRetryBeforeSendingOnNetworkChanged() const {
  // Do not retry network-bound requests or sessions bound to a specific
  // network (e.g., Cronet multi-network APIs or captive-portal probes), where
  // ERR_NETWORK_CHANGED means the requested network is gone. Check before
  // evaluating the feature flag to avoid diluting Finch groups.
  if (request_->target_network != handles::kInvalidNetworkHandle ||
      session_->params().ignore_ip_address_changes) {
    return false;
  }
  if (!base::FeatureList::IsEnabled(
          features::kRetryBeforeSendingOnNetworkChanged)) {
    return false;
  }
  return retry_attempts_on_network_changed_ <
         features::kRetryBeforeSendingOnNetworkChangedMaxRetries.Get();
}

int HttpNetworkTransaction::RetryBeforeSendingOnNetworkChanged() {
  ++retry_attempts_on_network_changed_;
  net_log_.AddEventWithNetErrorCode(
      NetLogEventType::HTTP_TRANSACTION_RESTART_AFTER_ERROR,
      ERR_NETWORK_CHANGED);
  ResetConnectionAndRequestForResend(RetryReason::kNetworkChangedBeforeSending);

  // Always post asynchronously so all NetworkChangeNotifier observers finish
  // flushing their pools before the retry attempts a new stream.
  const base::TimeDelta delay =
      features::kRetryBeforeSendingOnNetworkChangedDelay.Get();
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&HttpNetworkTransaction::OnIOComplete,
                     weak_ptr_factory_.GetWeakPtr(), OK),
      std::max(delay, base::Seconds(0)));
  return ERR_IO_PENDING;
}

bool HttpNetworkTransaction::CheckMaxRestarts() {
  num_restarts_++;
  return num_restarts_ < kMaxRestarts;
}

void HttpNetworkTransaction::ResetConnectionAndRequestForResend(
    RetryReason retry_reason) {
  TRACE_EVENT("net",
              "HttpNetworkTransaction::ResetConnectionAndRequestForResend",
              NetLogWithSourceToFlow(net_log_), "retry_reason", retry_reason);

  // TODO:(crbug.com/1495705): Remove this CHECK after fixing the bug.
  CHECK(request_);
  const bool is_google_host = IsGoogleHostWithAlpnH3(url_.host());
  const std::string_view histogram_name =
      is_google_host ? "Net.NetworkTransactionH3SupportedGoogleHost.RetryReason"
                     : "Net.NetworkTransaction.RetryReason";
  base::UmaHistogramEnumeration(histogram_name, retry_reason);
  const NextProto protocol =
      stream_ ? negotiated_protocol_ : NextProto::kProtoUnknown;
  base::UmaHistogramEnumeration(
      base::StrCat(
          {histogram_name, ".", NegotiatedProtocolToHistogramSuffix(protocol)}),
      retry_reason);

  // `attempt_start_timeticks_` is reset by `ResetStateForRestart()` below.
  base::UmaHistogramMediumTimes(
      base::StrCat(
          {is_google_host ? "Net.NetworkTransactionH3SupportedGoogleHost"
                          : "Net.NetworkTransaction",
           ".TimeBeforeRetry.", RetryReasonToHistogramSuffix(retry_reason)}),
      base::TimeTicks::Now() - attempt_start_timeticks_);
  has_resent_request_ = true;

  if (stream_.get()) {
    // Explicitly close the stream as not reusable. SetStream() would otherwise
    // reuse the connection if it considers it reusable, e.g., after a complete
    // 408 response.
    stream_->Close(/*not_reusable=*/true);
    SetStream(nullptr);
  }

  // We need to clear request_headers_ because it contains the real request
  // headers, but we may need to resend the CONNECT request first to recreate
  // the SSL tunnel.
  request_headers_.Clear();
  next_state_ = STATE_CREATE_STREAM;  // Resend the request.

#if BUILDFLAG(ENABLE_REPORTING)
  // Reset for new request.
  network_error_logging_report_generated_ = false;
  start_timeticks_ = base::TimeTicks::Now();
#endif  // BUILDFLAG(ENABLE_REPORTING)

  ResetStateForRestart();
}

bool HttpNetworkTransaction::ShouldApplyProxyAuth() const {
  // TODO(crbug.com/40284947): Update to handle multi-proxy chains.
  if (proxy_info_.proxy_chain().is_multi_proxy()) {
    return false;
  }
  return UsingHttpProxyWithoutTunnel();
}

bool HttpNetworkTransaction::ShouldApplyServerAuth() const {
  return request_->privacy_mode == PRIVACY_MODE_DISABLED;
}

int HttpNetworkTransaction::SetProxyInfo(const ProxyInfo& used_proxy_info) {
  bool proxy_chain_changed =
      !AreUsingSameProxyChain(proxy_info_, used_proxy_info);
  proxy_info_ = used_proxy_info;

  // If `features::kClearAuthControllersOnProxyChange` is not enabled, nothing
  // else to do.
  if (!base::FeatureList::IsEnabled(
          features::kClearAuthControllersOnProxyChange)) {
    return OK;
  }

  if (!proxy_chain_changed) {
    return OK;
  }

  // Need to figure out if any auth controller we're about to discard has
  // handled an auth challenge yet. We want to increment
  // `auth_controller_resets_on_proxy_change_` only in the case where we have
  // attempted to provide auth credentials / likely retried the request due to
  // an auth challenge. Controllers that have only used preemptive auth, or no
  // auth at all, can be recreated from the auth cache without any challenges.
  bool discarded_challenged_controller = false;

  // Proxy auth controllers are bound to a specific proxy, and the new chain may
  // not even use proxy auth (e.g., SOCKS or DIRECT), so always discard proxy
  // auth state on proxy change. A new one will be created for the new proxy, if
  // needed.
  if (auth_controllers_[HttpAuth::AUTH_PROXY]) {
    discarded_challenged_controller =
        auth_controllers_[HttpAuth::AUTH_PROXY]->has_handled_challenge();
    auth_controllers_[HttpAuth::AUTH_PROXY] = nullptr;
  }

  // For requests that use cryptographic schemes, the server auth controller
  // checks that the server's certificate does not change, so it's safe to keep.
  // Otherwise, the proxy chain can tamper with the server's responses, so
  // discard any auth state. This includes controllers without a handler, which
  // may still have state from previous challenges (e.g., disabled schemes).
  //
  // Note that a proxy chain change always means a new connection, so a
  // connection-based handshake (e.g., NTLM) in progress on a kept server auth
  // controller will incorrectly continue on the new connection, so we may want
  // to unconditionally discard the auth controller here. For
  // non-connection-based auth requests, the credentials should be cached, so it
  // should also be safe to discard the controller here.
  if (!IsSecureRequest() && auth_controllers_[HttpAuth::AUTH_SERVER]) {
    if (auth_controllers_[HttpAuth::AUTH_SERVER]->has_handled_challenge()) {
      discarded_challenged_controller = true;
    }
    auth_controllers_[HttpAuth::AUTH_SERVER] = nullptr;
  }

  if (!discarded_challenged_controller) {
    return OK;
  }

  ++auth_controller_resets_on_proxy_change_;
  if (auth_controller_resets_on_proxy_change_ >
      kMaxAuthControllerResetsOnProxyChange) {
    return ERR_TOO_MANY_RETRIES;
  }
  return OK;
}

int HttpNetworkTransaction::HandleAuthChallenge() {
  scoped_refptr<HttpResponseHeaders> headers(GetResponseHeaders());
  DCHECK(headers.get());

  int status = headers->response_code();
  if (status != HTTP_UNAUTHORIZED &&
      status != HTTP_PROXY_AUTHENTICATION_REQUIRED)
    return OK;
  HttpAuth::Target target = status == HTTP_PROXY_AUTHENTICATION_REQUIRED ?
                            HttpAuth::AUTH_PROXY : HttpAuth::AUTH_SERVER;
  if (target == HttpAuth::AUTH_PROXY && proxy_info_.is_direct())
    return ERR_UNEXPECTED_PROXY_AUTH;

  // This case can trigger when a server, rather than a GET proxy, responds with
  // a "407 proxy authentication required" status code.
  if (!auth_controllers_[target].get())
    return ERR_UNEXPECTED_PROXY_AUTH;

  // If ShouldApplyProxyAuth() is false, `auth_controllers_[AUTH_PROXY]` should
  // have been nullptr, so we should have returned ERR_UNEXPECTED_PROXY_AUTH
  // above.
  //
  // DoGenerateProxyAuthToken() only creates a proxy auth controller when
  // ShouldApplyProxyAuth() is true, and SetProxyInfo() discards it when the
  // proxy chain changes. In the tunnel case, the auth controller is set by
  // OnNeedsProxyAuth() and cleared by RestartWithAuth() before the request is
  // sent.
  if (target == HttpAuth::AUTH_PROXY &&
      base::FeatureList::IsEnabled(
          features::kClearAuthControllersOnProxyChange)) {
    CHECK(ShouldApplyProxyAuth());
  }

  // CONNECT proxy auth challenges do not go through this path; they are
  // handled by the proxy client sockets. Only challenges from GET proxies, or
  // directly from servers, reach here. A proxy auth challenge sent by a server
  // when there is no GET proxy results in ERR_UNEXPECTED_PROXY_AUTH above.
  //
  // GetStreamSSLInfo() describes the connection to the destination server, so
  // only pass it to the server auth controller. The GET proxy auth controller
  // gets an empty SSLInfo, matching DoGenerateProxyAuthToken().
  const SSLInfo ssl_info =
      target == HttpAuth::AUTH_SERVER ? GetStreamSSLInfo() : SSLInfo();
  int rv = auth_controllers_[target]->HandleAuthChallenge(
      headers, ssl_info, !ShouldApplyServerAuth(), false, net_log_);
  if (auth_controllers_[target]->HaveAuthHandler())
    pending_auth_target_ = target;

  auth_controllers_[target]->TakeAuthInfo(&response_.auth_challenge);

  return rv;
}

bool HttpNetworkTransaction::HaveAuth(HttpAuth::Target target) const {
  return auth_controllers_[target].get() &&
      auth_controllers_[target]->HaveAuth();
}

GURL HttpNetworkTransaction::AuthURL(HttpAuth::Target target) const {
  switch (target) {
    case HttpAuth::AUTH_PROXY: {
      // TODO(crbug.com/40284947): Update to handle multi-proxy chain.
      CHECK(proxy_info_.proxy_chain().is_single_proxy());
      if (!proxy_info_.proxy_chain().IsValid() ||
          proxy_info_.proxy_chain().is_direct()) {
        return GURL();  // There is no proxy chain.
      }
      // TODO(crbug.com/40704785): Mapping proxy addresses to
      // URLs is a lossy conversion, shouldn't do this.
      auto& proxy_server = proxy_info_.proxy_chain().First();
      const char* scheme =
          proxy_server.is_secure_http_like() ? "https://" : "http://";
      return GURL(scheme + proxy_server.host_port_pair().ToString());
    }
    case HttpAuth::AUTH_SERVER:
      if (ForWebSocketHandshake()) {
        return ChangeWebSocketSchemeToHttpScheme(request_->url);
      }
      return request_->url;
    default:
     return GURL();
  }
}

bool HttpNetworkTransaction::ForWebSocketHandshake() const {
  return websocket_handshake_stream_base_create_helper_ &&
         request_->url.SchemeIsWSOrWSS();
}

void HttpNetworkTransaction::CopyConnectionAttemptsFromStreamRequest() {
  DCHECK(stream_request_);

  // Since the transaction can restart with auth credentials, it may create a
  // stream more than once. Accumulate all of the connection attempts across
  // those streams by appending them to the vector:
  const auto& request_attempts = stream_request_->connection_attempts();
  connection_attempts_.insert(connection_attempts_.end(),
                              request_attempts.begin(), request_attempts.end());
}

bool HttpNetworkTransaction::ContentEncodingsValid() const {
  HttpResponseHeaders* headers = GetResponseHeaders();
  DCHECK(headers);

  std::set<std::string> allowed_encodings;
  if (!HttpUtil::ParseAcceptEncoding(
          request_headers_.GetHeader(HttpRequestHeaders::kAcceptEncoding)
              .value_or(std::string()),
          &allowed_encodings)) {
    return false;
  }

  std::string content_encoding =
      headers->GetNormalizedHeader("Content-Encoding").value_or(std::string());
  std::set<std::string> used_encodings;
  if (!HttpUtil::ParseContentEncoding(content_encoding, &used_encodings))
    return false;

  // When "Accept-Encoding" is not specified, it is parsed as "*".
  // If "*" encoding is advertised, then any encoding should be "accepted".
  // This does not mean, that it will be successfully decoded.
  if (allowed_encodings.contains("*")) {
    return true;
  }

  bool result = true;
  for (auto const& encoding : used_encodings) {
    SourceStreamType source_type =
        FilterSourceStream::ParseEncodingType(encoding);
    // We don't reject encodings we are not aware. They just will not decode.
    if (source_type == SourceStreamType::kUnknown) {
      continue;
    }
    if (!allowed_encodings.contains(encoding)) {
      result = false;
      break;
    }
  }

  // Temporary workaround for http://crbug.com/714514
  if (headers->IsRedirect(nullptr)) {
    return true;
  }

  return result;
}

void HttpNetworkTransaction::RecordStreamRequestResult(int result) {
  // Only record the first time the stream request completes.
  if (num_restarts_ > 0 || retry_attempts_ > 0 ||
      retry_attempts_on_connection_errors_ > 0 ||
      retry_attempts_on_network_changed_ > 0) {
    return;
  }

  base::TimeDelta elapsed = base::TimeTicks::Now() - start_timeticks_;
  base::UmaHistogramTimes(
      base::StrCat({"Net.NetworkTransaction.StreamRequestCompleteTime4.",
                    IsGoogleHostWithAlpnH3(url_.host()) ? "GoogleHost." : "",
                    result == OK ? "Success" : "Failure"}),
      elapsed);

  if (result == OK) {
    CHECK(stream_);
    base::UmaHistogramEnumeration(
        base::StrCat({
            "Net.NetworkTransaction.NegotiatedProtocol3",
            IsGoogleHostWithAlpnH3(url_.host()) ? ".GoogleHost" : "",
        }),
        negotiated_protocol_);

    IPEndPoint endpoint;
    int get_endpoint_result = stream_->GetRemoteEndpoint(&endpoint);
    if (get_endpoint_result == OK) {
      base::UmaHistogramEnumeration(
          "Net.NetworkTransaction.StreamAddressFamily3", endpoint.GetFamily(),
          static_cast<AddressFamily>(ADDRESS_FAMILY_LAST + 1));
    }

    CHECK(!create_stream_start_time_.is_null());
    CHECK_LE(create_stream_start_time_, create_stream_end_time_);
    base::TimeDelta create_time =
        create_stream_end_time_ - create_stream_start_time_;

    const std::string_view histogram_base_name =
        ForWebSocketHandshake() ? "CreateWebSocketStreamTime"
                                : "CreateHttpStreamTime";
    const std::string_view host_suffix =
        IsGoogleHostWithAlpnH3(url_.host()) ? ".GoogleHost" : "";
    const std::string_view protocol_suffix =
        NegotiatedProtocolToHistogramSuffixCoalesced(negotiated_protocol_);
    const std::string_view address_suffix =
        AddressFamilyToString(endpoint.GetFamily());

    // TODO(crbug.com/531975349): Remove version 4 histograms once ongoing
    // experiments have migrated to version 5.
    std::string deprecated_histogram_name =
        base::StrCat({"Net.NetworkTransaction.", histogram_base_name, "4",
                      host_suffix, ".", protocol_suffix});
    base::UmaHistogramTimes(deprecated_histogram_name, create_time);
    base::UmaHistogramTimes(
        base::StrCat({deprecated_histogram_name, ".", address_suffix}),
        create_time);

    std::string histogram_name =
        base::StrCat({"Net.NetworkTransaction.", histogram_base_name, "5",
                      host_suffix, ".", protocol_suffix});
    base::UmaHistogramMediumTimes(histogram_name, create_time);
    base::UmaHistogramMediumTimes(
        base::StrCat({histogram_name, ".", address_suffix}), create_time);

    CHECK(stream_request_completion_details_.has_value());
    if (stream_request_completion_details_->session_source.has_value()) {
      base::UmaHistogramEnumeration(
          base::StrCat(
              {"Net.NetworkTransaction.SessionSource4.", protocol_suffix}),
          *stream_request_completion_details_->session_source);
    }

    // Record HttpStream creation time per new/existing stream/session.
    // TODO(crbug.com/414173943): Remove these histograms after we confirm
    // there is no difference between the HEv3 and the non-HEv3 paths.
    if (!ForWebSocketHandshake()) {
      auto is_existing = [&]() {
        if (negotiated_protocol_ == NextProto::kProtoUnknown ||
            negotiated_protocol_ == NextProto::kProtoHTTP11) {
          // For HTTP/1.1 streams, `IsConnectionReused()` actually means whether
          // the underlying socket is idle (existing) or fresh (new).
          return stream_->IsConnectionReused();
        }
        CHECK(stream_request_completion_details_->session_source.has_value());
        return *stream_request_completion_details_->session_source ==
               SessionSource::kExisting;
      };
      base::UmaHistogramTimes(
          base::StrCat({"Net.NetworkTransaction.", protocol_suffix,
                        "StreamCreationTime3.",
                        is_existing() ? "Existing" : "New"}),
          create_time);
    }
  } else {
    base::UmaHistogramSparse("Net.NetworkTransaction.StreamRequestErrorCode4",
                             -result);
  }
}

void HttpNetworkTransaction::MaybeRecordTimeToResponseHeaders() {
  if (recorded_time_to_response_headers_ ||
      !request_->is_main_frame_navigation) {
    return;
  }
  recorded_time_to_response_headers_ = true;

  const std::string histogram_name = base::StrCat(
      {"Net.NetworkTransaction.TimeToResponseHeaders.",
       IsGoogleHostWithAlpnH3(url_.host()) ? "GoogleHost." : "", "MainFrame"});
  const base::TimeDelta elapsed =
      base::TimeTicks::Now() - first_start_timeticks_;
  base::UmaHistogramMediumTimes(histogram_name, elapsed);
  if (has_resent_request_) {
    base::UmaHistogramMediumTimes(base::StrCat({histogram_name, ".WithRetry"}),
                                  elapsed);
  }
}

void HttpNetworkTransaction::ProcessAltSvcHeader() {
  if (IsSecureRequest()) {
    stream_->GetSSLInfo(&response_.ssl_info);
    if (response_.ssl_info.is_valid() &&
        !IsCertStatusError(response_.ssl_info.cert_status)) {
      session_->http_stream_factory()->ProcessAlternativeServices(
          session_, network_anonymization_key_, response_.headers.get(),
          url::SchemeHostPort(request_->url));
    }
  }
}

void HttpNetworkTransaction::AddTraceParamsForStreamRequestResult(
    perfetto::EventContext ctx,
    int result) {
  auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();

  auto* result_annotation = event->add_debug_annotations();
  result_annotation->set_name("result");
  result_annotation->set_int_value(result);

  if (!stream_request_->completed()) {
    return;
  }

  auto* negotiated_protocol_annotation = event->add_debug_annotations();
  negotiated_protocol_annotation->set_name("negotiated_protocol");
  negotiated_protocol_annotation->set_uint_value(
      static_cast<uint64_t>(stream_request_->negotiated_protocol()));

  const std::optional<HttpStreamRequest::CompletionDetails>& details =
      stream_request_->completion_details();
  CHECK(details.has_value());

  if (details->session_source.has_value()) {
    auto* session_source_annotation = event->add_debug_annotations();
    session_source_annotation->set_name("session_source");
    session_source_annotation->set_uint_value(
        static_cast<uint64_t>(*details->session_source));
  }
}

// static
void HttpNetworkTransaction::SetProxyInfoInResponse(
    const ProxyInfo& proxy_info,
    HttpResponseInfo* response_info) {
  if (proxy_info.is_empty()) {
    response_info->proxy_chain = ProxyChain();
  } else {
    response_info->proxy_chain = proxy_info.proxy_chain();
  }
}

}  // namespace net
