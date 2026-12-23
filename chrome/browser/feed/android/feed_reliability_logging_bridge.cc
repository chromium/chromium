// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feed/android/feed_reliability_logging_bridge.h"

#include "base/android/jni_string.h"
#include "base/time/time.h"
#include "components/feed/core/v2/public/types.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "third_party/abseil-cpp/absl/status/status.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/feed/android/jni_headers/FeedReliabilityLoggingBridge_jni.h"

namespace feed {
namespace android {
namespace {

int64_t ConvertTimestamp(base::TimeTicks ticks) {
  return ticks.since_origin().InNanoseconds();
}

// Note: we're using `absl::StatusCode` for logging network request status
// because it is kept in sync with the proto enum `google.rpc.Code`, which is
// the format the server expects and which is less convenient to use here than
// `absl::StatusCode`.
// https://source.chromium.org/chromium/chromium/src/+/main:third_party/abseil-cpp/absl/status/status.h;drc=083488f5118f2ecf1e927925d9b679f21f8541d0;l=83
// https://github.com/googleapis/googleapis/blob/master/google/rpc/code.proto#L32
absl::StatusCode NetErrorToCanonicalStatus(net::Error net_error) {
  switch (net_error) {
    case net::ERR_NAME_NOT_RESOLVED:
    case net::ERR_INTERNET_DISCONNECTED:
    case net::ERR_CONNECTION_REFUSED:
    case net::ERR_ADDRESS_UNREACHABLE:
    case net::ERR_CONNECTION_CLOSED:
      return absl::StatusCode::kUnavailable;
    case net::ERR_NETWORK_CHANGED:
    case net::ERR_CONNECTION_RESET:
      return absl::StatusCode::kAborted;
    case net::ERR_TIMED_OUT:
    case net::ERR_CONNECTION_TIMED_OUT:
      return absl::StatusCode::kDeadlineExceeded;
    case net::ERR_QUIC_PROTOCOL_ERROR:
    default:
      return absl::StatusCode::kInternal;
  }
}

absl::StatusCode HttpStatusToCanonicalStatus(int http_status) {
  switch (http_status) {
    case net::HTTP_OK:
      return absl::StatusCode::kOk;
    case net::HTTP_BAD_REQUEST:
      return absl::StatusCode::kInvalidArgument;
    case net::HTTP_FORBIDDEN:
      return absl::StatusCode::kPermissionDenied;
    case net::HTTP_NOT_FOUND:
      return absl::StatusCode::kNotFound;
    case net::HTTP_CONFLICT:
      return absl::StatusCode::kAlreadyExists;
    case net::HTTP_REQUESTED_RANGE_NOT_SATISFIABLE:
      return absl::StatusCode::kOutOfRange;
    case net::HTTP_TOO_MANY_REQUESTS:
      return absl::StatusCode::kResourceExhausted;
    case 499:  // Client closed request.
      return absl::StatusCode::kCancelled;
    case net::HTTP_NOT_IMPLEMENTED:
      return absl::StatusCode::kUnimplemented;
    case net::HTTP_SERVICE_UNAVAILABLE:
      return absl::StatusCode::kUnavailable;
    case net::HTTP_GATEWAY_TIMEOUT:
      return absl::StatusCode::kDeadlineExceeded;
    case net::HTTP_UNAUTHORIZED:
      return absl::StatusCode::kUnauthenticated;
  }
  if (http_status >= 200 && http_status < 300) {
    return absl::StatusCode::kOk;
  } else if (http_status >= 400 && http_status < 500) {
    return absl::StatusCode::kFailedPrecondition;
  } else if (http_status >= 500 && http_status < 600) {
    return absl::StatusCode::kInternal;
  }
  return absl::StatusCode::kUnknown;
}

int CombinedNetworkStatusCodeToCanonicalStatus(
    int combined_network_status_code) {
  absl::StatusCode canonical_code;
  if (combined_network_status_code >= 0) {
    canonical_code = HttpStatusToCanonicalStatus(combined_network_status_code);
  } else {
    canonical_code = NetErrorToCanonicalStatus(
        static_cast<net::Error>(combined_network_status_code));
  }
  return static_cast<int>(canonical_code);
}

}  // namespace

static jni_zero::JniUniquePtr<FeedReliabilityLoggingBridge>
JNI_FeedReliabilityLoggingBridge_Init(
    jni_zero::JavaRef<JFeedReliabilityLoggingBridge> j_this) {
  return jni_zero::MakeUnique<FeedReliabilityLoggingBridge>(j_this);
}

FeedReliabilityLoggingBridge::FeedReliabilityLoggingBridge(
    jni_zero::JavaRef<JFeedReliabilityLoggingBridge> j_this)
    : java_ref_(j_this) {}

FeedReliabilityLoggingBridge::~FeedReliabilityLoggingBridge() = default;

void FeedReliabilityLoggingBridge::LogFeedLaunchOtherStart(
    base::TimeTicks timestamp) {
  java_ref_->logOtherLaunchStart(jni_zero::AttachCurrentThread(),
                                 ConvertTimestamp(timestamp));
}

void FeedReliabilityLoggingBridge::LogCacheReadStart(
    base::TimeTicks timestamp) {
  java_ref_->logCacheReadStart(jni_zero::AttachCurrentThread(),
                               ConvertTimestamp(timestamp));
}

void FeedReliabilityLoggingBridge::LogCacheReadEnd(
    base::TimeTicks timestamp,
    feedwire::DiscoverCardReadCacheResult result) {
  java_ref_->logCacheReadEnd(jni_zero::AttachCurrentThread(),
                             ConvertTimestamp(timestamp), result);
}

void FeedReliabilityLoggingBridge::LogFeedRequestStart(
    NetworkRequestId id,
    base::TimeTicks timestamp) {
  java_ref_->logFeedRequestStart(jni_zero::AttachCurrentThread(),
                                 id.GetUnsafeValue(),
                                 ConvertTimestamp(timestamp));
}

void FeedReliabilityLoggingBridge::LogActionsUploadRequestStart(
    NetworkRequestId id,
    base::TimeTicks timestamp) {
  java_ref_->logActionsUploadRequestStart(jni_zero::AttachCurrentThread(),
                                          id.GetUnsafeValue(),
                                          ConvertTimestamp(timestamp));
}

void FeedReliabilityLoggingBridge::LogRequestSent(NetworkRequestId id,
                                                  base::TimeTicks timestamp) {
  java_ref_->logRequestSent(jni_zero::AttachCurrentThread(),
                            id.GetUnsafeValue(), ConvertTimestamp(timestamp));
}

void FeedReliabilityLoggingBridge::LogResponseReceived(
    NetworkRequestId id,
    int64_t server_receive_timestamp_ns,
    int64_t server_send_timestamp_ns,
    base::TimeTicks client_receive_timestamp) {
  java_ref_->logResponseReceived(
      jni_zero::AttachCurrentThread(), id.GetUnsafeValue(),
      server_receive_timestamp_ns, server_send_timestamp_ns,
      ConvertTimestamp(client_receive_timestamp));
}

void FeedReliabilityLoggingBridge::LogRequestFinished(
    NetworkRequestId id,
    base::TimeTicks timestamp,
    int combined_network_status_code) {
  java_ref_->logRequestFinished(
      jni_zero::AttachCurrentThread(), id.GetUnsafeValue(),
      ConvertTimestamp(timestamp),
      CombinedNetworkStatusCodeToCanonicalStatus(combined_network_status_code));
}

void FeedReliabilityLoggingBridge::LogLoadingIndicatorShown(
    base::TimeTicks timestamp) {
  java_ref_->logLoadingIndicatorShown(jni_zero::AttachCurrentThread(),
                                      ConvertTimestamp(timestamp));
}

void FeedReliabilityLoggingBridge::LogAboveTheFoldRender(
    base::TimeTicks timestamp,
    feedwire::DiscoverAboveTheFoldRenderResult result) {
  java_ref_->logAboveTheFoldRender(jni_zero::AttachCurrentThread(),
                                   ConvertTimestamp(timestamp), result);
}

void FeedReliabilityLoggingBridge::LogLaunchFinishedAfterStreamUpdate(
    feedwire::DiscoverLaunchResult result) {
  java_ref_->logLaunchFinishedAfterStreamUpdate(jni_zero::AttachCurrentThread(),
                                                result);
}

void FeedReliabilityLoggingBridge::LogLoadMoreStarted() {
  java_ref_->logLoadMoreStarted(jni_zero::AttachCurrentThread());
}

void FeedReliabilityLoggingBridge::LogLoadMoreActionUploadRequestStarted() {
  java_ref_->logLoadMoreActionUploadRequestStarted(
      jni_zero::AttachCurrentThread());
}

void FeedReliabilityLoggingBridge::LogLoadMoreRequestSent() {
  java_ref_->logLoadMoreRequestSent(jni_zero::AttachCurrentThread());
}

void FeedReliabilityLoggingBridge::LogLoadMoreResponseReceived(
    int64_t server_receive_timestamp_ns,
    int64_t server_send_timestamp_ns) {
  java_ref_->logLoadMoreResponseReceived(jni_zero::AttachCurrentThread(),
                                         server_receive_timestamp_ns,
                                         server_send_timestamp_ns);
}

void FeedReliabilityLoggingBridge::LogLoadMoreRequestFinished(
    int combined_network_status_code) {
  java_ref_->logLoadMoreRequestFinished(
      jni_zero::AttachCurrentThread(),
      CombinedNetworkStatusCodeToCanonicalStatus(combined_network_status_code));
}

void FeedReliabilityLoggingBridge::LogLoadMoreEnded(bool success) {
  java_ref_->logLoadMoreEnded(jni_zero::AttachCurrentThread(), success);
}

void FeedReliabilityLoggingBridge::ReportExperiments(
    const std::vector<int32_t>& experiment_ids) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->reportExperiments(env, experiment_ids);
}

}  // namespace android
}  // namespace feed

DEFINE_JNI(FeedReliabilityLoggingBridge)
