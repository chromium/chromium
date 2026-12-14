// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BROWSER_ACTUATOR_INTERNAL_LOGGING_RECORD_LOGS_CLIENT_H_
#define COMPONENTS_BROWSER_ACTUATOR_INTERNAL_LOGGING_RECORD_LOGS_CLIENT_H_

#include <cstddef>
#include <memory>
#include <optional>

#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "url/gurl.h"

class GoogleServiceAuthError;

namespace net {
class HttpResponseHeaders;
}  // namespace net

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace signin {
struct AccessTokenInfo;
class IdentityManager;
}  // namespace signin

namespace browser_actuator {

class RecordLogsRequest;

// Reason a `RecordLogsRequest` upload was dropped without a 2xx response.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(FlowLoggingDropReason)
enum class FlowLoggingDropReason {
  kQueueFull = 0,
  kNoAccount = 1,
  kAuthFailed = 2,
  kHttp4xx = 3,
  kTimeout = 4,
  kInvalidEndpoint = 5,
  kNetworkError = 6,
  kHttp5xx = 7,
  kMaxValue = kHttp5xx,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/browser_actuator/enums.xml:BrowserActuatorFlowLoggingDropReason)

// Returns the traffic annotation for Browser Actuator flow log uploads.
net::NetworkTrafficAnnotationTag GetFlowLoggingTrafficAnnotation();

// Thin RPC client that sends `RecordLogsRequest` payloads via authenticated
// HTTPS POST (`SimpleURLLoader`). Best-effort: no persistence; 4xx responses
// are dropped without retry.
class RecordLogsClient {
 public:
  // Invoked with the HTTP status code, or -1 if rejected before dispatch or
  // no HTTP response was received.
  using RecordLogsCallback = base::OnceCallback<void(int http_status_code)>;

  // `identity_manager` must be non-null and outlive this client.
  // `kBrowserActuator` must be enabled when calling `RecordLogs()`, as
  // `OAuthConsumerId::kBrowserActuator` checks it when minting tokens.
  RecordLogsClient(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      signin::IdentityManager* identity_manager,
      GURL endpoint,
      net::NetworkTrafficAnnotationTag traffic_annotation);
  virtual ~RecordLogsClient();

  RecordLogsClient(const RecordLogsClient&) = delete;
  RecordLogsClient& operator=(const RecordLogsClient&) = delete;

  // Serializes and sends `request`. If rejected before network dispatch,
  // `callback` is invoked asynchronously with -1.
  virtual void RecordLogs(const RecordLogsRequest& request,
                          RecordLogsCallback callback);

  // Cancels all in-flight requests without running their callbacks.
  // Call when the primary account is cleared on sign-out.
  void CancelPendingRequests();

  size_t GetPendingRequestsCountForTesting() const;

 private:
  struct PendingRequest;

  std::optional<FlowLoggingDropReason> GetPreDispatchRejectionReason() const;
  void StartAccessTokenFetch(PendingRequest* pending);
  void OnAccessTokenFetched(PendingRequest* pending,
                            GoogleServiceAuthError error,
                            signin::AccessTokenInfo access_token_info);
  void OnSimpleLoaderComplete(PendingRequest* pending,
                              scoped_refptr<net::HttpResponseHeaders> headers);
  void CompleteRequest(PendingRequest* pending,
                       std::optional<int> http_status_code,
                       std::optional<FlowLoggingDropReason> drop_reason);
  void RunCallback(RecordLogsCallback callback, int http_status_code);

  const scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  const raw_ref<signin::IdentityManager> identity_manager_;
  const GURL endpoint_;
  const net::NetworkTrafficAnnotationTag traffic_annotation_;

  base::flat_map<PendingRequest*, std::unique_ptr<PendingRequest>>
      pending_requests_;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<RecordLogsClient> weak_ptr_factory_{this};
};

}  // namespace browser_actuator

#endif  // COMPONENTS_BROWSER_ACTUATOR_INTERNAL_LOGGING_RECORD_LOGS_CLIENT_H_
