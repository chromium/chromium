// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/quic/quic_chromium_client_session.h"

#include <algorithm>
#include <memory>
#include <set>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/sparse_histogram.h"
#include "base/no_destructor.h"
#include "base/not_fatal_until.h"
#include "base/numerics/checked_math.h"
#include "base/observer_list.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/trace_event/memory_usage_estimator.h"
#include "base/values.h"
#include "net/base/address_family.h"
#include "net/base/connection_endpoint_metadata.h"
#include "net/base/ech_mode.h"
#include "net/base/features.h"
#include "net/base/io_buffer.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/base/network_activity_monitor.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/privacy_mode.h"
#include "net/base/session_usage.h"
#include "net/base/url_util.h"
#include "net/cert/cert_status_flags.h"
#include "net/cert/signed_certificate_timestamp_and_status.h"
#include "net/cert/x509_certificate.h"
#include "net/cert/x509_util.h"
#include "net/dns/dns_alias_utility.h"
#include "net/dns/public/secure_dns_policy.h"
#include "net/http/transport_security_state.h"
#include "net/log/net_log_event_type.h"
#include "net/log/net_log_source_type.h"
#include "net/log/net_log_values.h"
#include "net/net_buildflags.h"
#include "net/quic/address_utils.h"
#include "net/quic/crypto/proof_verifier_chromium.h"
#include "net/quic/quic_chromium_connection_helper.h"
#include "net/quic/quic_chromium_packet_writer.h"
#include "net/quic/quic_crypto_client_stream_factory.h"
#include "net/quic/quic_server_info.h"
#include "net/quic/quic_session_attempt_manager.h"
#include "net/quic/quic_session_pool.h"
#include "net/socket/datagram_client_socket.h"
#include "net/spdy/multiplexed_session_creation_initiator.h"
#include "net/spdy/spdy_http_utils.h"
#include "net/spdy/spdy_log_util.h"
#include "net/spdy/spdy_session.h"
#include "net/ssl/openssl_ssl_util.h"
#include "net/ssl/ssl_connection_status_flags.h"
#include "net/ssl/ssl_handshake_details.h"
#include "net/ssl/ssl_info.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/crypto_protocol.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_path_validator.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_stream_priority.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_types.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_utils.h"
#include "net/third_party/quiche/src/quiche/quic/platform/api/quic_flags.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/websockets/websocket_quic_spdy_stream.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

namespace net {

namespace features {

BASE_FEATURE(kQuicCloseGoingAwayIdleSessions, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kQuicMigrationIgnoreDisconnectSignalDuringProbing,
             "kQuicMigrationIgnoreDisconnectSignalDuringProbing",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kQuicRegisterConnectionClosePayload,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kQuicRetryPreStreamRequestsOnHttp3GoAway,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace features

namespace {

base::OnceClosure& MidMigrationCallbackForTesting() {
  static base::NoDestructor<base::OnceClosure> callback;
  return *callback;
}

bool IsNetworkMigrationCause(QuicMigrationAttemptCause cause) {
  switch (cause) {
    case QuicMigrationAttemptCause::kUnknown:
    case QuicMigrationAttemptCause::kChangePortOnPathDegrading:
    case QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable:
    case QuicMigrationAttemptCause::kMultiPortPath:
      return false;
    case QuicMigrationAttemptCause::kOnNetworkDisconnected:
    case QuicMigrationAttemptCause::kOnWriteError:
    case QuicMigrationAttemptCause::kOnNetworkMadeDefault:
    case QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork:
    case QuicMigrationAttemptCause::kChangeNetworkOnPathDegrading:
    case QuicMigrationAttemptCause::kNewNetworkConnectedPostPathDegrading:
    case QuicMigrationAttemptCause::kWaitForNewNetworkPostNetworkDisconnected:
    case QuicMigrationAttemptCause::kWaitForNewNetworkPostWriteError:
      return true;
  }
}

// IPv6 packets have an additional 20 bytes of overhead than IPv4 packets.
const size_t kAdditionalOverheadForIPv6 = 20;

// Maximum number of Readers that are created for any session due to
// connection migration. A new Reader is created every time this endpoint's
// IP address changes.
const size_t kMaxReadersPerQuicSession = 5;

const size_t kMinRetryTimeForDefaultNetworkSecs = 1;

// These values are persisted to logs. Entries should not be renumbered,
// and numeric values should never be reused.
enum class AcceptChEntries {
  kNoEntries = 0,
  kOnlyValidEntries = 1,
  kOnlyInvalidEntries = 2,
  kBothValidAndInvalidEntries = 3,
  kMaxValue = kBothValidAndInvalidEntries,
};

void LogAcceptChFrameReceivedHistogram(bool has_valid_entry,
                                       bool has_invalid_entry) {
  AcceptChEntries value;
  if (has_valid_entry) {
    if (has_invalid_entry) {
      value = AcceptChEntries::kBothValidAndInvalidEntries;
    } else {
      value = AcceptChEntries::kOnlyValidEntries;
    }
  } else {
    if (has_invalid_entry) {
      value = AcceptChEntries::kOnlyInvalidEntries;
    } else {
      value = AcceptChEntries::kNoEntries;
    }
  }
  base::UmaHistogramEnumeration("Net.QuicSession.AcceptChFrameReceivedViaAlps",
                                value);
}

void LogAcceptChForOriginHistogram(bool value) {
  base::UmaHistogramBoolean("Net.QuicSession.AcceptChForOrigin", value);
}

void RecordConnectionCloseErrorCodeImpl(const std::string& histogram,
                                        uint64_t error,
                                        bool is_google_host,
                                        bool handshake_confirmed,
                                        bool has_ech_config_list) {
  base::UmaHistogramSparse(histogram, error);

  if (handshake_confirmed) {
    base::UmaHistogramSparse(histogram + ".HandshakeConfirmed", error);
  } else {
    base::UmaHistogramSparse(histogram + ".HandshakeNotConfirmed", error);
  }

  if (is_google_host) {
    base::UmaHistogramSparse(histogram + "Google", error);

    if (handshake_confirmed) {
      base::UmaHistogramSparse(histogram + "Google.HandshakeConfirmed", error);
    } else {
      base::UmaHistogramSparse(histogram + "Google.HandshakeNotConfirmed",
                               error);
    }
  }

  // Record a set of metrics based on whether ECH was advertised in DNS. The ECH
  // experiment does not change DNS behavior, so this measures the same servers
  // in both experiment and control groups.
  if (has_ech_config_list) {
    base::UmaHistogramSparse(histogram + "ECH", error);

    if (handshake_confirmed) {
      base::UmaHistogramSparse(histogram + "ECH.HandshakeConfirmed", error);
    } else {
      base::UmaHistogramSparse(histogram + "ECH.HandshakeNotConfirmed", error);
    }
  }
}

void RecordConnectionCloseErrorCode(const quic::QuicConnectionCloseFrame& frame,
                                    quic::ConnectionCloseSource source,
                                    std::string_view hostname,
                                    bool handshake_confirmed,
                                    bool has_ech_config_list) {
  bool is_google_host = IsGoogleHost(hostname);
  std::string histogram = "Net.QuicSession.ConnectionCloseErrorCode";

  if (source == quic::ConnectionCloseSource::FROM_SELF) {
    // When sending a CONNECTION_CLOSE frame, it is sufficient to record
    // |quic_error_code|.
    histogram += "Client";
    RecordConnectionCloseErrorCodeImpl(histogram, frame.quic_error_code,
                                       is_google_host, handshake_confirmed,
                                       has_ech_config_list);
    return;
  }

  histogram += "Server";

  // Record |quic_error_code|.  Note that when using IETF QUIC, this is
  // extracted from the CONNECTION_CLOSE frame reason phrase, and might be
  // QUIC_IETF_GQUIC_ERROR_MISSING.
  RecordConnectionCloseErrorCodeImpl(histogram, frame.quic_error_code,
                                     is_google_host, handshake_confirmed,
                                     has_ech_config_list);

  // For IETF QUIC frames, also record the error code received on the wire.
  if (frame.close_type == quic::IETF_QUIC_TRANSPORT_CONNECTION_CLOSE) {
    histogram += "IetfTransport";
    RecordConnectionCloseErrorCodeImpl(histogram, frame.wire_error_code,
                                       is_google_host, handshake_confirmed,
                                       has_ech_config_list);
    if (frame.quic_error_code == quic::QUIC_IETF_GQUIC_ERROR_MISSING) {
      histogram += "GQuicErrorMissing";
      RecordConnectionCloseErrorCodeImpl(histogram, frame.wire_error_code,
                                         is_google_host, handshake_confirmed,
                                         has_ech_config_list);
    }
  } else if (frame.close_type == quic::IETF_QUIC_APPLICATION_CONNECTION_CLOSE) {
    histogram += "IetfApplication";
    RecordConnectionCloseErrorCodeImpl(histogram, frame.wire_error_code,
                                       is_google_host, handshake_confirmed,
                                       has_ech_config_list);
    if (frame.quic_error_code == quic::QUIC_IETF_GQUIC_ERROR_MISSING) {
      histogram += "GQuicErrorMissing";
      RecordConnectionCloseErrorCodeImpl(histogram, frame.wire_error_code,
                                         is_google_host, handshake_confirmed,
                                         has_ech_config_list);
    }
  }
}

void LogConnectionDurationMetrics(
    base::TimeDelta duration,
    bool is_google_with_alpn_h3,
    const MultiplexedSessionCreationInitiator session_creation_initiator) {
  std::string_view base_name = "Net.QuicSession.ConnectionDuration";
  std::string total_suffix = "";

  base::UmaHistogramLongTimes100(base_name, duration);

  if (is_google_with_alpn_h3) {
    std::string_view host_suffix = ".GoogleWithAlpnH3";
    base::UmaHistogramLongTimes100(base::StrCat({base_name, host_suffix}),
                                   duration);
    total_suffix += host_suffix;
  }

  if (session_creation_initiator ==
      MultiplexedSessionCreationInitiator::kPreconnect) {
    std::string_view initiator_suffix = ".Preconnect";
    base::UmaHistogramLongTimes100(base::StrCat({base_name, initiator_suffix}),
                                   duration);
    if (!total_suffix.empty()) {
      base::UmaHistogramLongTimes100(
          base::StrCat({base_name, total_suffix, initiator_suffix}), duration);
    }
  }
}

base::DictValue NetLogQuicMigrationFailureParams(
    quic::QuicConnectionId connection_id,
    std::string_view reason) {
  return base::DictValue()
      .Set("default_path_connection_id", connection_id.ToString())
      .Set("reason", reason);
}

base::DictValue NetLogQuicMigrationSuccessParams(
    quic::QuicConnectionId connection_id) {
  return base::DictValue().Set("connection_id", connection_id.ToString());
}

base::DictValue NetLogProbingResultParams(
    handles::NetworkHandle network,
    const quic::QuicSocketAddress* peer_address,
    bool is_success) {
  return base::DictValue()
      .Set("network", base::NumberToString(network))
      .Set("peer address", peer_address->ToString())
      .Set("is_success", is_success);
}

base::DictValue NetLogAcceptChFrameReceivedParams(
    spdy::AcceptChOriginValuePair entry) {
  return base::DictValue()
      .Set("origin", entry.origin)
      .Set("accept_ch", entry.value);
}

base::DictValue NetLogReceivedOrigins(
    const std::set<url::SchemeHostPort>& received_origins) {
  base::ListValue origins;
  for (const auto& origin : received_origins) {
    origins.Append(origin.Serialize());
  }
  return base::DictValue().Set("origins", std::move(origins));
}

// Histogram for recording the different reasons that a QUIC session is unable
// to complete the handshake.
enum HandshakeFailureReason {
  HANDSHAKE_FAILURE_UNKNOWN = 0,
  HANDSHAKE_FAILURE_BLACK_HOLE = 1,
  HANDSHAKE_FAILURE_PUBLIC_RESET = 2,
  NUM_HANDSHAKE_FAILURE_REASONS = 3,
};

void RecordHandshakeFailureReason(HandshakeFailureReason reason) {
  UMA_HISTOGRAM_ENUMERATION(
      "Net.QuicSession.ConnectionClose.HandshakeNotConfirmed.Reason", reason,
      NUM_HANDSHAKE_FAILURE_REASONS);
}

// Note: these values must be kept in sync with the corresponding values in:
// tools/metrics/histograms/metadata/net/histograms.xml
enum HandshakeState {
  STATE_STARTED = 0,
  STATE_ENCRYPTION_ESTABLISHED = 1,
  STATE_HANDSHAKE_CONFIRMED = 2,
  STATE_FAILED = 3,
  NUM_HANDSHAKE_STATES = 4
};

enum class ZeroRttState {
  kAttemptedAndSucceeded = 0,
  kAttemptedAndRejected = 1,
  kNotAttempted = 2,
  kMaxValue = kNotAttempted,
};

std::string_view ZeroRttStateToString(ZeroRttState state) {
  switch (state) {
    case ZeroRttState::kAttemptedAndSucceeded:
      return "AttemptedAndSucceeded";
    case ZeroRttState::kAttemptedAndRejected:
      return "AttemptedAndRejected";
    case ZeroRttState::kNotAttempted:
      return "NotAttempted";
  }
}

// Records why a handshake with the server named `host` had no session ticket
// to offer.
void LogZeroRttNoTicketReason(QuicZeroRttNoTicketReason reason,
                              std::string_view host) {
  base::UmaHistogramEnumeration("Net.QuicSession.ZeroRttNoTicketReason",
                                reason);
  if (IsGoogleHost(host)) {
    base::UmaHistogramEnumeration(
        "Net.QuicSession.ZeroRttNoTicketReason.Google", reason);
  }
}

constexpr base::TimeDelta kResumeAttemptTicketAgeMin = base::Seconds(1);
constexpr base::TimeDelta kResumeAttemptTicketAgeMax = base::Days(14);
constexpr size_t kResumeAttemptTicketAgeBuckets = 50;

void LogResumeAttemptTicketAge(base::TimeDelta ticket_age, bool accepted) {
  base::UmaHistogramCustomTimes("Net.QuicSession.ResumeAttemptTicketAge.All",
                                ticket_age, kResumeAttemptTicketAgeMin,
                                kResumeAttemptTicketAgeMax,
                                kResumeAttemptTicketAgeBuckets);
  base::UmaHistogramCustomTimes(
      accepted ? "Net.QuicSession.ResumeAttemptTicketAge.Accepted"
               : "Net.QuicSession.ResumeAttemptTicketAge.Rejected",
      ticket_age, kResumeAttemptTicketAgeMin, kResumeAttemptTicketAgeMax,
      kResumeAttemptTicketAgeBuckets);
}

void LogResumeAttemptTicketAgeGoogleWithAlpnH3(base::TimeDelta ticket_age,
                                               bool accepted) {
  base::UmaHistogramCustomTimes(
      "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.All", ticket_age,
      kResumeAttemptTicketAgeMin, kResumeAttemptTicketAgeMax,
      kResumeAttemptTicketAgeBuckets);
  base::UmaHistogramCustomTimes(
      accepted
          ? "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.Accepted"
          : "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.Rejected",
      ticket_age, kResumeAttemptTicketAgeMin, kResumeAttemptTicketAgeMax,
      kResumeAttemptTicketAgeBuckets);
}

void LogResumeAttemptTicketAgeGoogle(base::TimeDelta ticket_age,
                                     bool accepted) {
  base::UmaHistogramCustomTimes(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.All", ticket_age,
      kResumeAttemptTicketAgeMin, kResumeAttemptTicketAgeMax,
      kResumeAttemptTicketAgeBuckets);
  base::UmaHistogramCustomTimes(
      accepted ? "Net.QuicSession.ResumeAttemptTicketAge.Google.Accepted"
               : "Net.QuicSession.ResumeAttemptTicketAge.Google.Rejected",
      ticket_age, kResumeAttemptTicketAgeMin, kResumeAttemptTicketAgeMax,
      kResumeAttemptTicketAgeBuckets);
}

void LogResumeAttemptTicketAgeNonGoogle(base::TimeDelta ticket_age,
                                        bool accepted) {
  base::UmaHistogramCustomTimes(
      "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.All", ticket_age,
      kResumeAttemptTicketAgeMin, kResumeAttemptTicketAgeMax,
      kResumeAttemptTicketAgeBuckets);
  base::UmaHistogramCustomTimes(
      accepted ? "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.Accepted"
               : "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.Rejected",
      ticket_age, kResumeAttemptTicketAgeMin, kResumeAttemptTicketAgeMax,
      kResumeAttemptTicketAgeBuckets);
}

void RecordHandshakeState(HandshakeState state) {
  UMA_HISTOGRAM_ENUMERATION("Net.QuicHandshakeState", state,
                            NUM_HANDSHAKE_STATES);
}

base::DictValue NetLogQuicClientSessionParams(
    const NetLogWithSource& net_log,
    const QuicSessionKey* session_key,
    const quic::QuicConnectionId& connection_id,
    const quic::QuicConnectionId& client_connection_id,
    const quic::ParsedQuicVersionVector& supported_versions,
    int cert_verify_flags,
    bool require_confirmation,
    base::span<const uint8_t> ech_config_list,
    const quic::QuicSSLConfig& ssl_config) {
  auto dict =
      base::DictValue()
          .Set("host", session_key->server_id().host())
          .Set("port", session_key->server_id().port())
          .Set("connection_id", connection_id.ToString())
          .Set("versions", ParsedQuicVersionVectorToString(supported_versions))
          .Set("require_confirmation", require_confirmation)
          .Set("cert_verify_flags", cert_verify_flags)
          .Set("privacy_mode",
               PrivacyModeToDebugString(session_key->privacy_mode()))
          .Set("proxy_chain", session_key->proxy_chain().ToDebugString())
          .Set("session_usage",
               session_key->session_usage() == SessionUsage::kDestination
                   ? "destination"
                   : "proxy")
          .Set("network_anonymization_key",
               session_key->network_anonymization_key().ToDebugString())
          .Set("secure_dns_policy",
               SecureDnsPolicyToDebugString(session_key->secure_dns_policy()))
          .Set("require_dns_https_alpn", session_key->require_dns_https_alpn());
  if (!client_connection_id.IsEmpty()) {
    dict.Set("client_connection_id", client_connection_id.ToString());
  }
  if (!ech_config_list.empty()) {
    dict.Set("ech_config_list", NetLogBinaryValue(ech_config_list));
  }
  if (ssl_config.trust_anchor_ids.has_value()) {
    dict.Set(
        "selected_trust_anchor_ids",
        x509_util::TrustAnchorIDsToString(x509_util::ParseTlsTrustAnchorIDs(
            base::as_byte_span(*ssl_config.trust_anchor_ids))));
  }
  if (ssl_config.server_padding_to_request.has_value()) {
    dict.Set("requested_server_padding",
             ssl_config.server_padding_to_request.value());
  }
  net_log.source().AddToEventParameters(dict);
  return dict;
}

void LogSessionMetricsToHistogram(
    MultiplexedSessionCreationInitiator session_creation,
    const QuicConnectionReuseDetails& details,
    bool is_used) {
  const std::string_view suffix = is_used ? ".Used" : ".Unused";
  const std::string_view initiator_suffix =
      session_creation == MultiplexedSessionCreationInitiator::kPreconnect
          ? ".Preconnect"
          : ".NonPreconnect";

  std::string initiator_histogram_name = base::StrCat(
      {"Net.QuicSession.GoogleSearch.SessionCreationInitiator", suffix});
  base::UmaHistogramEnumeration(initiator_histogram_name, session_creation);

  if (details.establishment_reason) {
    std::string reason_histogram_name = base::StrCat(
        {"Net.QuicSession.GoogleSearch.EstablishmentReason2", suffix});
    base::UmaHistogramEnumeration(reason_histogram_name,
                                  *details.establishment_reason);

    std::string reason_initiator_histogram_name =
        base::StrCat({"Net.QuicSession.GoogleSearch.EstablishmentReason2",
                      initiator_suffix, suffix});
    base::UmaHistogramEnumeration(reason_initiator_histogram_name,
                                  *details.establishment_reason);
  }

  if (details.non_reuse_reason) {
    std::string non_reuse_histogram_name =
        base::StrCat({"Net.QuicSession.GoogleSearch.NonReuseReason", suffix});
    base::UmaHistogramEnumeration(non_reuse_histogram_name,
                                  *details.non_reuse_reason);

    std::string non_reuse_initiator_histogram_name =
        base::StrCat({"Net.QuicSession.GoogleSearch.NonReuseReason",
                      initiator_suffix, suffix});
    base::UmaHistogramEnumeration(non_reuse_initiator_histogram_name,
                                  *details.non_reuse_reason);
  }
}

EchMode GetEchModeForHost(SSLConfigService* ssl_config_service,
                          std::string_view host) {
  CHECK(ssl_config_service);
  return ssl_config_service->GetEchMode(host);
}

}  // namespace

// static
void QuicChromiumClientSession::SetMidMigrationCallbackForTesting(
    base::OnceClosure callback) {
  MidMigrationCallbackForTesting() = std::move(callback);  // IN-TEST
}

// static
quic::PathValidationFailure::Reason
QuicChromiumClientSession::ChromiumMigrationCauseToQuicheFailureReason(
    QuicMigrationAttemptCause cause) {
  using enum quic::PathValidationFailure::Reason;
  switch (cause) {
    case QuicMigrationAttemptCause::kChangeNetworkOnPathDegrading:
      return kNewerValidationOnChangeNetworkOnPathDegrading;
    case QuicMigrationAttemptCause::kChangePortOnPathDegrading:
      return kNewerValidationOnChangePortOnPathDegrading;
    case QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork:
      return kNewerValidationOnMigrateBackToDefaultNetwork;
    case QuicMigrationAttemptCause::kMultiPortPath:
      return kNewerValidationOnMultiPortPath;
    case QuicMigrationAttemptCause::kNewNetworkConnectedPostPathDegrading:
      return kNewerValidationOnNewNetworkConnectedPostPathDegrading;
    case QuicMigrationAttemptCause::kOnNetworkDisconnected:
    // TODO(crbug.com/557126867): Update QUICHE to have a specific failure
    // reason for this case.
    case QuicMigrationAttemptCause::kWaitForNewNetworkPostNetworkDisconnected:
      return kNewerValidationOnNetworkDisconnected;
    case QuicMigrationAttemptCause::kOnNetworkMadeDefault:
      return kNewerValidationOnNetworkMadeDefault;
    case QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable:
      return kNewerValidationOnServerPreferredAddressAvailable;
    case QuicMigrationAttemptCause::kUnknown:
      return kNewerValidation;
    case QuicMigrationAttemptCause::kOnWriteError:
    // TODO(crbug.com/557126867): Update QUICHE to have a specific failure
    // reason for this case.
    case QuicMigrationAttemptCause::kWaitForNewNetworkPostWriteError:
      return kNewerValidationOnWriteError;
  }
}

// static
QuicMigrationAttemptCause
QuicChromiumClientSession::QuicheFailureReasonToChromiumMigrationCause(
    quic::PathValidationFailure::Reason reason) {
  using enum quic::PathValidationFailure::Reason;
  switch (reason) {
    case kNewerValidationOnChangeNetworkOnPathDegrading:
      return QuicMigrationAttemptCause::kChangeNetworkOnPathDegrading;
    case kNewerValidationOnChangePortOnPathDegrading:
      return QuicMigrationAttemptCause::kChangePortOnPathDegrading;
    case kNewerValidationOnMigrateBackToDefaultNetwork:
      return QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork;
    case kNewerValidationOnMultiPortPath:
      return QuicMigrationAttemptCause::kMultiPortPath;
    case kNewerValidationOnNetworkDisconnected:
      return QuicMigrationAttemptCause::kOnNetworkDisconnected;
    case kNewerValidationOnNetworkMadeDefault:
      return QuicMigrationAttemptCause::kOnNetworkMadeDefault;
    case kNewerValidationOnNewNetworkConnectedPostPathDegrading:
      return QuicMigrationAttemptCause::kNewNetworkConnectedPostPathDegrading;
    case kNewerValidationOnServerPreferredAddressAvailable:
      return QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable;
    case kNewerValidationOnWriteError:
      return QuicMigrationAttemptCause::kOnWriteError;
    // This can only happen when an in-progress validation is not explicitly
    // cancelled by Chromium before starting a new one. After
    // https://crrev.com/c/8461077 this should no longer happen.
    case kNewerValidation:
      return QuicMigrationAttemptCause::kUnknown;
    // Values that are not tracked yet in Chromium.
    case kNewerValidationOnNetworkConnected:
      return QuicMigrationAttemptCause::kUnknown;
    // Values that should never happen as they cannot be the trigger for a new
    // migration attempt.
    case kNoAvailableConnectionId:
    case kNotConnected:
    case kRetryTimeout:
    case kStatelessReset:
    case kUnknown:
    case kWriterError:
      return QuicMigrationAttemptCause::kUnknown;
  }
}

QuicChromiumClientSession::Handle::Handle(
    const base::WeakPtr<QuicChromiumClientSession>& session,
    url::SchemeHostPort destination)
    : MultiplexedSessionHandle(session),
      session_(session),
      destination_(std::move(destination)),
      net_log_(session_->net_log()),
      was_handshake_confirmed_(session->OneRttKeysAvailable()),
      server_id_(session_->server_id()),
      quic_version_(session->connection()->version()),
      initial_migration_information_(session->migration_info()),
      last_migration_information_(session->migration_info()),
      session_creation_initiator_(session->session_creation_initiator()) {
  DCHECK(session_);
  session_->AddHandle(this);
}

QuicChromiumClientSession::Handle::~Handle() {
  if (session_) {
    session_->RemoveHandle(this);
  }
}

void QuicChromiumClientSession::Handle::OnCryptoHandshakeConfirmed() {
  was_handshake_confirmed_ = true;
}

void QuicChromiumClientSession::Handle::OnSessionClosed(
    quic::ParsedQuicVersion quic_version,
    int net_error,
    quic::QuicErrorCode quic_error,
    quic::ConnectionCloseSource source,
    bool port_migration_detected,
    bool quic_connection_migration_attempted,
    bool quic_connection_migration_successful,
    LoadTimingInfo::ConnectTiming connect_timing,
    bool was_ever_used,
    bool was_ever_used_to_create_streams,
    bool http3_goaway_received,
    bool local_going_away,
    const ConnectionMigrationInformation& migration_info) {
  session_ = nullptr;
  port_migration_detected_ = port_migration_detected;
  quic_connection_migration_attempted_ = quic_connection_migration_attempted;
  quic_connection_migration_successful_ = quic_connection_migration_successful;
  net_error_ = net_error;
  quic_error_ = quic_error;
  source_ = source;
  quic_version_ = quic_version;
  connect_timing_ = connect_timing;
  was_ever_used_ = was_ever_used;
  was_ever_used_to_create_streams_ = was_ever_used_to_create_streams;
  was_http3_goaway_received_ = http3_goaway_received;
  was_local_going_away_ = local_going_away;
  last_migration_information_ = migration_info;
}

bool QuicChromiumClientSession::Handle::IsConnected() const {
  return session_ != nullptr;
}

bool QuicChromiumClientSession::Handle::OneRttKeysAvailable() const {
  return was_handshake_confirmed_;
}

const LoadTimingInfo::ConnectTiming&
QuicChromiumClientSession::Handle::GetConnectTiming() {
  if (!session_) {
    return connect_timing_;
  }

  return session_->GetConnectTiming();
}

std::optional<ResolutionDetails>
QuicChromiumClientSession::Handle::GetResolutionDetails() const {
  if (!session_) {
    return std::nullopt;
  }

  return session_->GetResolutionDetails();
}

void QuicChromiumClientSession::Handle::PopulateNetErrorDetails(
    NetErrorDetails* details) const {
  if (session_) {
    session_->PopulateNetErrorDetails(details);
  } else {
    details->quic_port_migration_detected = port_migration_detected_;
    details->quic_connection_error = quic_error_;
    details->source = source_;
    details->quic_connection_migration_attempted =
        quic_connection_migration_attempted_;
    details->quic_connection_migration_successful =
        quic_connection_migration_successful_;
  }
}

quic::ParsedQuicVersion QuicChromiumClientSession::Handle::GetQuicVersion()
    const {
  if (!session_) {
    return quic_version_;
  }

  return session_->GetQuicVersion();
}

std::unique_ptr<quic::QuicConnection::ScopedPacketFlusher>
QuicChromiumClientSession::Handle::CreatePacketBundler() {
  if (!session_) {
    return nullptr;
  }

  return std::make_unique<quic::QuicConnection::ScopedPacketFlusher>(
      session_->connection());
}

bool QuicChromiumClientSession::Handle::SharesSameSession(
    const Handle& other) const {
  return session_.get() == other.session_.get();
}

int QuicChromiumClientSession::Handle::RequestStream(
    bool requires_confirmation,
    CompletionOnceCallback callback,
    const NetworkTrafficAnnotationTag& traffic_annotation) {
  DCHECK(!stream_request_);

  if (Http3GoAwayReceived()) {
    return ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED;
  }

  if (!session_ || session_->going_away_) {
    return ERR_CONNECTION_CLOSED;
  }

  requires_confirmation |= session_->gquic_zero_rtt_disabled();

  // std::make_unique does not work because the StreamRequest constructor
  // is private.
  stream_request_ = base::WrapUnique(
      new StreamRequest(this, requires_confirmation, traffic_annotation));
  return stream_request_->StartRequest(std::move(callback));
}

std::unique_ptr<QuicChromiumClientStream::Handle>
QuicChromiumClientSession::Handle::ReleaseStream() {
  DCHECK(stream_request_);

  auto handle = stream_request_->ReleaseStream();
  stream_request_.reset();
  return handle;
}

int QuicChromiumClientSession::Handle::WaitForHandshakeConfirmation(
    CompletionOnceCallback callback) {
  if (!session_) {
    return was_http3_goaway_received_ ? ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED
                                      : ERR_CONNECTION_CLOSED;
  }

  return session_->WaitForHandshakeConfirmation(std::move(callback));
}

void QuicChromiumClientSession::Handle::CancelRequest(StreamRequest* request) {
  if (session_) {
    session_->CancelRequest(request);
  }
}

int QuicChromiumClientSession::Handle::TryCreateStream(StreamRequest* request) {
  if (!session_) {
    return was_http3_goaway_received_ ? ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED
                                      : ERR_CONNECTION_CLOSED;
  }

  return session_->TryCreateStream(request);
}

int QuicChromiumClientSession::Handle::GetPeerAddress(
    IPEndPoint* address) const {
  if (!session_) {
    return ERR_CONNECTION_CLOSED;
  }

  *address = ToIPEndPoint(session_->peer_address());
  return OK;
}

int QuicChromiumClientSession::Handle::GetSelfAddress(
    IPEndPoint* address) const {
  if (!session_) {
    return ERR_CONNECTION_CLOSED;
  }

  *address = ToIPEndPoint(session_->self_address());
  return OK;
}

bool QuicChromiumClientSession::Handle::WasEverUsed() const {
  if (!session_) {
    return was_ever_used_;
  }

  return session_->WasConnectionEverUsed();
}

bool QuicChromiumClientSession::Handle::WasEverUsedToCreateStreams() const {
  if (!session_) {
    return was_ever_used_to_create_streams_;
  }

  return session_->was_ever_used_to_create_streams();
}

bool QuicChromiumClientSession::Handle::Http3GoAwayReceived() const {
  if (!session_) {
    return was_http3_goaway_received_;
  }

  return session_->http3_goaway_received();
}

bool QuicChromiumClientSession::Handle::LocalGoingAway() const {
  if (!session_) {
    return was_local_going_away_;
  }

  return session_->local_going_away();
}

int QuicChromiumClientSession::Handle::MaybeMapLocalGoingAwayError(
    int rv) const {
  if ((rv == ERR_CONNECTION_CLOSED || rv == ERR_SOCKET_NOT_CONNECTED) &&
      LocalGoingAway() &&
      base::FeatureList::IsEnabled(
          features::kRetryPreStreamRequestsOnSessionGoingAway)) {
    return ERR_SESSION_GOING_AWAY;
  }
  return rv;
}

const base::flat_set<std::string>&
QuicChromiumClientSession::Handle::GetDnsAliasesForSessionKey(
    const QuicSessionKey& key) const {
  return session_ ? session_->GetDnsAliasesForSessionKey(key)
                  : dns_alias_utility::EmptyDnsAliases();
}

#if BUILDFLAG(ENABLE_WEBSOCKETS)
std::unique_ptr<WebSocketQuicStreamAdapter>
QuicChromiumClientSession::Handle::CreateWebSocketQuicStreamAdapter(
    WebSocketQuicStreamAdapter::Delegate* delegate,
    base::OnceCallback<void(std::unique_ptr<WebSocketQuicStreamAdapter>)>
        callback,
    const NetworkTrafficAnnotationTag& traffic_annotation) {
  DCHECK(!stream_request_);
  if (!session_) {
    return nullptr;
  }
  // std::make_unique does not work because the StreamRequest constructor
  // is private.
  stream_request_ = base::WrapUnique(new StreamRequest(
      this, /*requires_confirmation=*/false, traffic_annotation));
  return session_->CreateWebSocketQuicStreamAdapter(
      delegate, std::move(callback), stream_request_.get());
}
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

QuicChromiumClientSession::StreamRequest::StreamRequest(
    QuicChromiumClientSession::Handle* session,
    bool requires_confirmation,
    const NetworkTrafficAnnotationTag& traffic_annotation)
    : session_(session),
      requires_confirmation_(requires_confirmation),
      traffic_annotation_(traffic_annotation) {}

QuicChromiumClientSession::StreamRequest::~StreamRequest() {
  if (stream_) {
    stream_->Reset(quic::QUIC_STREAM_CANCELLED);
  }

  if (session_) {
    session_->CancelRequest(this);
  }
}

int QuicChromiumClientSession::StreamRequest::StartRequest(
    CompletionOnceCallback callback) {
  if (!session_->IsConnected()) {
    return ERR_CONNECTION_CLOSED;
  }

  next_state_ = STATE_WAIT_FOR_CONFIRMATION;
  int rv = DoLoop(OK);
  if (rv == ERR_IO_PENDING) {
    callback_ = std::move(callback);
  }

  return rv;
}

std::unique_ptr<QuicChromiumClientStream::Handle>
QuicChromiumClientSession::StreamRequest::ReleaseStream() {
  DCHECK(stream_);
  return std::move(stream_);
}

void QuicChromiumClientSession::StreamRequest::OnRequestCompleteSuccess(
    std::unique_ptr<QuicChromiumClientStream::Handle> stream) {
  DCHECK_EQ(STATE_REQUEST_STREAM_COMPLETE, next_state_);

  stream_ = std::move(stream);
  // This method is called even when the request completes synchronously.
  if (callback_) {
    DoCallback(OK);
  }
}

void QuicChromiumClientSession::StreamRequest::OnRequestCompleteFailure(
    int rv) {
#if BUILDFLAG(ENABLE_WEBSOCKETS)
  if (for_websockets_) {
    // TODO(crbug.com/40210995): Notify `start_websocket_callback_` on GOAWAY /
    // session close so pending WebSocket handshakes fail promptly instead of
    // waiting for the handshake timeout.
    return;
  }
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)
  DCHECK_EQ(STATE_REQUEST_STREAM_COMPLETE, next_state_);
  // This method is called even when the request completes synchronously.
  if (callback_) {
    // Avoid re-entrancy if the callback calls into the session.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&QuicChromiumClientSession::StreamRequest::DoCallback,
                       weak_factory_.GetWeakPtr(), rv));
  }
}

void QuicChromiumClientSession::StreamRequest::OnIOComplete(int rv) {
  rv = DoLoop(rv);

  if (rv != ERR_IO_PENDING && !callback_.is_null()) {
    DoCallback(rv);
  }
}

void QuicChromiumClientSession::StreamRequest::DoCallback(int rv) {
  CHECK_NE(rv, ERR_IO_PENDING);
  CHECK(!callback_.is_null());

  // The client callback can do anything, including destroying this class,
  // so any pending callback must be issued after everything else is done.
  std::move(callback_).Run(rv);
}

int QuicChromiumClientSession::StreamRequest::DoLoop(int rv) {
  do {
    State state = next_state_;
    next_state_ = STATE_NONE;
    switch (state) {
      case STATE_WAIT_FOR_CONFIRMATION:
        CHECK_EQ(OK, rv);
        rv = DoWaitForConfirmation();
        break;
      case STATE_WAIT_FOR_CONFIRMATION_COMPLETE:
        rv = DoWaitForConfirmationComplete(rv);
        break;
      case STATE_REQUEST_STREAM:
        CHECK_EQ(OK, rv);
        rv = DoRequestStream();
        break;
      case STATE_REQUEST_STREAM_COMPLETE:
        rv = DoRequestStreamComplete(rv);
        break;
      default:
        NOTREACHED() << "next_state_: " << next_state_;
    }
  } while (next_state_ != STATE_NONE && next_state_ && rv != ERR_IO_PENDING);

  return rv;
}

int QuicChromiumClientSession::StreamRequest::DoWaitForConfirmation() {
  next_state_ = STATE_WAIT_FOR_CONFIRMATION_COMPLETE;
  if (requires_confirmation_) {
    return session_->WaitForHandshakeConfirmation(
        base::BindOnce(&QuicChromiumClientSession::StreamRequest::OnIOComplete,
                       weak_factory_.GetWeakPtr()));
  }

  return OK;
}

int QuicChromiumClientSession::StreamRequest::DoWaitForConfirmationComplete(
    int rv) {
  DCHECK_NE(ERR_IO_PENDING, rv);
  if (rv < 0) {
    return rv;
  }

  next_state_ = STATE_REQUEST_STREAM;
  return OK;
}

int QuicChromiumClientSession::StreamRequest::DoRequestStream() {
  next_state_ = STATE_REQUEST_STREAM_COMPLETE;

  return session_->TryCreateStream(this);
}

int QuicChromiumClientSession::StreamRequest::DoRequestStreamComplete(int rv) {
  DCHECK(rv == OK || !stream_);

  return rv;
}

QuicChromiumClientSession::QuicChromiumPathValidationContext::
    QuicChromiumPathValidationContext(
        const quic::QuicSocketAddress& self_address,
        std::unique_ptr<QuicMigrationAttemptContext> migration_context)
    : QuicPathValidationContext(
          self_address,
          // We need to CHECK_DEREF twice because C++ does not guarantee the
          // ordering for the evaluation of the next two arguments.
          CHECK_DEREF(migration_context).target_peer_address(),
          CHECK_DEREF(migration_context).target_network()),
      migration_context_(std::move(migration_context)) {}

QuicChromiumClientSession::QuicChromiumPathValidationContext::
    ~QuicChromiumPathValidationContext() = default;

handles::NetworkHandle
QuicChromiumClientSession::QuicChromiumPathValidationContext::network() const {
  return migration_context_->target_network();
}
quic::QuicPacketWriter*
QuicChromiumClientSession::QuicChromiumPathValidationContext::WriterToUse() {
  return migration_context_->writer();
}

std::unique_ptr<QuicMigrationAttemptContext> QuicChromiumClientSession::
    QuicChromiumPathValidationContext::ReleaseMigrationContext(
        std::unique_ptr<quic::QuicPathValidationContext> context) {
  auto chrome_context = base::WrapUnique(
      static_cast<QuicChromiumPathValidationContext*>(context.release()));
  return std::move(chrome_context->migration_context_);
}

QuicChromiumClientSession::ConnectionMigrationValidationResultDelegate::
    ConnectionMigrationValidationResultDelegate(
        QuicChromiumClientSession* session)
    : session_(session) {}

void QuicChromiumClientSession::ConnectionMigrationValidationResultDelegate::
    OnPathValidationSuccess(
        std::unique_ptr<quic::QuicPathValidationContext> context,
        quic::QuicTime start_time) {
  session_->OnConnectionMigrationProbeSucceeded(
      QuicChromiumPathValidationContext::ReleaseMigrationContext(
          std::move(context)));
}

void QuicChromiumClientSession::ConnectionMigrationValidationResultDelegate::
    OnPathValidationFailure(
        std::unique_ptr<quic::QuicPathValidationContext> context) {
  session_->LogPathValidationFailure(
      static_cast<QuicChromiumPathValidationContext*>(context.get()));
}

QuicChromiumClientSession::PortMigrationValidationResultDelegate::
    PortMigrationValidationResultDelegate(QuicChromiumClientSession* session)
    : session_(session) {}

void QuicChromiumClientSession::PortMigrationValidationResultDelegate::
    OnPathValidationSuccess(
        std::unique_ptr<quic::QuicPathValidationContext> context,
        quic::QuicTime start_time) {
  session_->OnPortMigrationProbeSucceeded(
      QuicChromiumPathValidationContext::ReleaseMigrationContext(
          std::move(context)));
}

void QuicChromiumClientSession::PortMigrationValidationResultDelegate::
    OnPathValidationFailure(
        std::unique_ptr<quic::QuicPathValidationContext> context) {
  session_->LogPathValidationFailure(
      static_cast<QuicChromiumPathValidationContext*>(context.get()));
}

QuicChromiumClientSession::ServerPreferredAddressValidationResultDelegate::
    ServerPreferredAddressValidationResultDelegate(
        QuicChromiumClientSession* session)
    : session_(session) {}

void QuicChromiumClientSession::ServerPreferredAddressValidationResultDelegate::
    OnPathValidationSuccess(
        std::unique_ptr<quic::QuicPathValidationContext> context,
        quic::QuicTime start_time) {
  session_->OnServerPreferredAddressProbeSucceeded(
      QuicChromiumPathValidationContext::ReleaseMigrationContext(
          std::move(context)));
}

void QuicChromiumClientSession::ServerPreferredAddressValidationResultDelegate::
    OnPathValidationFailure(
        std::unique_ptr<quic::QuicPathValidationContext> context) {
  session_->LogPathValidationFailure(
      static_cast<QuicChromiumPathValidationContext*>(context.get()));
}

QuicChromiumClientSession::QuicChromiumPathValidationWriterDelegate::
    QuicChromiumPathValidationWriterDelegate(
        QuicChromiumClientSession* session,
        base::SequencedTaskRunner* task_runner)
    : session_(session),
      task_runner_(task_runner),
      network_(handles::kInvalidNetworkHandle) {}

QuicChromiumClientSession::QuicChromiumPathValidationWriterDelegate::
    ~QuicChromiumPathValidationWriterDelegate() = default;

int QuicChromiumClientSession::QuicChromiumPathValidationWriterDelegate::
    HandleWriteError(
        int error_code,
        scoped_refptr<QuicChromiumPacketWriter::ReusableIOBuffer> last_packet) {
  // Write error on the probing network is not recoverable.
  DVLOG(1) << "Probing packet encounters write error " << error_code;
  // Post a task to notify |session_| that this probe failed and cancel
  // undergoing probing, which will delete the packet writer.
  task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(
          &QuicChromiumPathValidationWriterDelegate::NotifySessionProbeFailed,
          weak_factory_.GetWeakPtr(), network_));
  return error_code;
}

void QuicChromiumClientSession::QuicChromiumPathValidationWriterDelegate::
    OnWriteError(int error_code) {
  NotifySessionProbeFailed(network_);
}
void QuicChromiumClientSession::QuicChromiumPathValidationWriterDelegate::
    OnWriteUnblocked() {}

void QuicChromiumClientSession::QuicChromiumPathValidationWriterDelegate::
    NotifySessionProbeFailed(handles::NetworkHandle network) {
  session_->MaybeCancelSpecificInFlightProbe(
      network, peer_address_, ProbingCancellationReason::kWriterError,
      /*superseded_cause=*/std::nullopt);
}

void QuicChromiumClientSession::QuicChromiumPathValidationWriterDelegate::
    set_peer_address(const quic::QuicSocketAddress& peer_address) {
  peer_address_ = peer_address;
}

void QuicChromiumClientSession::QuicChromiumPathValidationWriterDelegate::
    set_network(handles::NetworkHandle network) {
  network_ = network;
}

QuicChromiumClientSession::QuicChromiumClientSession(
    quic::QuicConnection* connection,
    std::unique_ptr<DatagramClientSocket> socket,
    QuicSessionPool* session_pool,
    QuicCryptoClientStreamFactory* crypto_client_stream_factory,
    const quic::QuicClock* clock,
    TransportSecurityState* transport_security_state,
    SSLConfigService* ssl_config_service,
    std::unique_ptr<QuicServerInfo> server_info,
    QuicSessionAliasKey session_alias_key,
    bool require_confirmation,
    bool migrate_session_early_v2,
    bool migrate_sessions_on_network_change_v2,
    handles::NetworkHandle default_network,
    quic::QuicTime::Delta retransmittable_on_wire_timeout,
    bool migrate_idle_session,
    bool allow_port_migration,
    base::TimeDelta idle_migration_period,
    int multi_port_probing_interval,
    base::TimeDelta max_time_on_non_default_network,
    int max_migrations_to_non_default_network_on_write_error,
    int max_migrations_to_non_default_network_on_path_degrading,
    int yield_after_packets,
    quic::QuicTime::Delta yield_after_duration,
    int cert_verify_flags,
    const quic::QuicConfig& config,
    std::unique_ptr<QuicCryptoClientConfigHandle> crypto_config,
    const char* const connection_description,
    base::TimeTicks dns_resolution_start_time,
    base::TimeTicks dns_resolution_end_time,
    std::optional<ResolutionDetails> resolution_details,
    const base::TickClock* tick_clock,
    base::SequencedTaskRunner* task_runner,
    std::unique_ptr<SocketPerformanceWatcher> socket_performance_watcher,
    const ConnectionEndpointMetadata& metadata,
    bool enable_origin_frame,
    bool allow_server_preferred_address,
    MultiplexedSessionCreationInitiator session_creation_initiator,
    const NetLogWithSource& net_log,
    QuicConnectionReuseDetails quic_connection_reuse_details)
    : quic::QuicSpdyClientSessionBase(connection,
                                      /*visitor=*/nullptr,
                                      config,
                                      connection->supported_versions()),
      session_alias_key_(std::move(session_alias_key)),
      session_key_(session_alias_key_.session_key()),
      require_confirmation_(require_confirmation),
      migrate_session_early_v2_(migrate_session_early_v2 &&
                                // If the session targets a network, we should
                                // not migrate to another.
                                session_key_.target_network() ==
                                    handles::kInvalidNetworkHandle),
      migrate_session_on_network_change_v2_(
          migrate_sessions_on_network_change_v2 &&
          // If the session targets a network, we should not migrate to another.
          session_key_.target_network() == handles::kInvalidNetworkHandle),
      migrate_idle_session_(migrate_idle_session),
      allow_port_migration_(
          allow_port_migration &&
          // Check `kQuicEnablePortMigration` here rather than using it as the
          // default value of `QuicParams::allow_port_migration` so that
          // embedders or callers that explicitly set `allow_port_migration`
          // cannot enable port migration when the feature is disabled.
          base::FeatureList::IsEnabled(features::kQuicEnablePortMigration) &&
          // If the session targets a network, we could migrate to a different
          // port onto the same network. Having said that, this is non-trivial
          // to implement. For the time being don't migrate.
          session_key_.target_network() == handles::kInvalidNetworkHandle),
      idle_migration_period_(idle_migration_period),
      max_time_on_non_default_network_(max_time_on_non_default_network),
      max_migrations_to_non_default_network_on_write_error_(
          max_migrations_to_non_default_network_on_write_error),
      max_migrations_to_non_default_network_on_path_degrading_(
          max_migrations_to_non_default_network_on_path_degrading),
      clock_(clock),
      yield_after_packets_(yield_after_packets),
      yield_after_duration_(yield_after_duration),
      most_recent_path_degrading_timestamp_(base::TimeTicks()),
      most_recent_network_disconnected_timestamp_(base::TimeTicks()),
      tick_clock_(tick_clock),
      most_recent_stream_close_time_(tick_clock_->NowTicks()),
      most_recent_write_error_timestamp_(base::TimeTicks()),
      crypto_config_(std::move(crypto_config)),
      session_pool_(session_pool),
      transport_security_state_(transport_security_state),
      ssl_config_service_(ssl_config_service),
      server_info_(std::move(server_info)),
      enable_origin_frame_(enable_origin_frame),
      task_runner_(task_runner),
      net_log_(NetLogWithSource::Make(net_log.net_log(),
                                      NetLogSourceType::QUIC_SESSION)),
      resolution_details_(std::move(resolution_details)),
      logger_(std::make_unique<QuicConnectionLogger>(
          this,
          connection_description,
          std::move(socket_performance_watcher),
          net_log_)),
      http3_logger_(std::make_unique<QuicHttp3Logger>(net_log_)),
      path_validation_writer_delegate_(this, task_runner_),
      ech_config_list_(metadata.ech_config_list),
      ech_mode_(GetEchModeForHost(ssl_config_service, session_key_.host())),
      allow_server_preferred_address_(allow_server_preferred_address),
      session_creation_initiator_(session_creation_initiator),
      quic_connection_reuse_details_(quic_connection_reuse_details) {
  default_network_ = default_network;
  packet_readers_.push_back(std::make_unique<QuicChromiumPacketReader>(
      std::move(socket), clock, this, yield_after_packets, yield_after_duration,
      net_log_));
  crypto_stream_ = crypto_client_stream_factory->CreateQuicCryptoClientStream(
      session_key_.server_id(), this,
      std::make_unique<ProofVerifyContextChromium>(cert_verify_flags, net_log_),
      crypto_config_->GetConfig());
  set_debug_visitor(http3_logger_.get());
  connection->set_debug_visitor(logger_.get());
  connection->set_creator_debug_delegate(logger_.get());
  migrate_back_to_default_timer_.SetTaskRunner(task_runner_.get());
  wait_for_new_network_timer_.SetTaskRunner(task_runner_.get());
  net_log_.BeginEvent(NetLogEventType::QUIC_SESSION, [&] {
    return NetLogQuicClientSessionParams(
        net_log, &session_key_, connection_id(),
        connection->client_connection_id(), supported_versions(),
        cert_verify_flags, require_confirmation_, ech_config_list_,
        GetSSLConfig());
  });
  // Associate the owned NetLog with the parent NetLog.
  net_log.AddEventReferencingSource(NetLogEventType::QUIC_SESSION_CREATED,
                                    net_log_.source());

  if (connection->peer_address().host().IsIPv6()) {
    connection->SetMaxPacketLength(connection->max_packet_length() -
                                   kAdditionalOverheadForIPv6);
  }
  if (multi_port_probing_interval > 0) {
    connection->SetMultiPortProbingInterval(
        quic::QuicTime::Delta::FromSeconds(multi_port_probing_interval));
  }
  connect_timing_.domain_lookup_start = dns_resolution_start_time;
  connect_timing_.domain_lookup_end = dns_resolution_end_time;
  if (!retransmittable_on_wire_timeout.IsZero()) {
    connection->set_initial_retransmittable_on_wire_timeout(
        retransmittable_on_wire_timeout);
  }
  if (base::FeatureList::IsEnabled(features::kQuicDefaultPragueCubic) &&
      connection->sent_packet_manager()
              .GetSendAlgorithm()
              ->GetCongestionControlType() == quic::kCubicBytes) {
    // This occurs before Initialize() and SetFromConfig() so that client
    // connection options can override it.
    connection->sent_packet_manager().SetSendAlgorithm(quic::kPragueCubic);
  }
}

QuicChromiumClientSession::~QuicChromiumClientSession() {
  DCHECK(callback_.is_null());

  for (auto& observer : connectivity_observer_list_) {
    observer.OnSessionRemoved(this);
  }

  net_log_.EndEvent(NetLogEventType::QUIC_SESSION);
  DCHECK(waiting_for_confirmation_callbacks_.empty());
  DCHECK(!HasActiveRequestStreams());
  DCHECK(handles_.empty());
  if (!stream_requests_.empty()) {
    // The session must be closed before it is destroyed.
    CancelAllRequests(ERR_UNEXPECTED);
  }
  connection()->set_debug_visitor(nullptr);

  if (connection()->connected()) {
    // Ensure that the connection is closed by the time the session is
    // destroyed.
    connection()->CloseConnection(quic::QUIC_PEER_GOING_AWAY,
                                  "session torn down",
                                  quic::ConnectionCloseBehavior::SILENT_CLOSE);
  }

  if (IsEncryptionEstablished()) {
    RecordHandshakeState(STATE_ENCRYPTION_ESTABLISHED);
  }
  if (OneRttKeysAvailable()) {
    RecordHandshakeState(STATE_HANDSHAKE_CONFIRMED);
  } else {
    RecordHandshakeState(STATE_FAILED);
  }

  UMA_HISTOGRAM_COUNTS_1M("Net.QuicSession.NumTotalStreams",
                          num_total_streams_);

  if (IsGoogleHostWithAlpnH3(session_key_.host())) {
    LogSessionMetricsToHistogram(session_creation_initiator_,
                                 quic_connection_reuse_details_,
                                 num_total_streams_ > 0);
  }

  if (!OneRttKeysAvailable()) {
    return;
  }

  const quic::QuicConnectionStats stats = connection()->GetStats();

  // The MTU used by QUIC is limited to a fairly small set of predefined values
  // (initial values and MTU discovery values), but does not fare well when
  // bucketed.  Because of that, a sparse histogram is used here.
  base::UmaHistogramSparse("Net.QuicSession.ClientSideMtu", stats.egress_mtu);
  base::UmaHistogramSparse("Net.QuicSession.ServerSideMtu", stats.ingress_mtu);

  UMA_HISTOGRAM_COUNTS_1M("Net.QuicSession.MtuProbesSent",
                          connection()->mtu_probe_count());

  if (stats.packets_sent >= 100) {
    // Used to monitor for regressions that effect large uploads.
    UMA_HISTOGRAM_COUNTS_1000(
        "Net.QuicSession.PacketRetransmitsPerMille",
        1000 * stats.packets_retransmitted / stats.packets_sent);
  }

  if (stats.max_sequence_reordering == 0) {
    return;
  }
  const base::HistogramBase::Sample32 kMaxReordering = 100;
  base::HistogramBase::Sample32 reordering = kMaxReordering;
  if (stats.min_rtt_us > 0) {
    reordering = static_cast<base::HistogramBase::Sample32>(
        100 * stats.max_time_reordering_us / stats.min_rtt_us);
  }
  UMA_HISTOGRAM_CUSTOM_COUNTS("Net.QuicSession.MaxReorderingTime", reordering,
                              1, kMaxReordering, 50);
  if (stats.min_rtt_us > 100 * 1000) {
    UMA_HISTOGRAM_CUSTOM_COUNTS("Net.QuicSession.MaxReorderingTimeLongRtt",
                                reordering, 1, kMaxReordering, 50);
  }
  UMA_HISTOGRAM_COUNTS_1M("Net.QuicSession.MaxReordering",
                          static_cast<base::HistogramBase::Sample32>(
                              stats.max_sequence_reordering));
}

void QuicChromiumClientSession::Initialize() {
  set_max_inbound_header_list_size(kQuicMaxHeaderListSize);
  quic::QuicSpdyClientSessionBase::Initialize();
}

size_t QuicChromiumClientSession::WriteHeadersOnHeadersStream(
    quic::QuicStreamId id,
    quiche::HttpHeaderBlock headers,
    bool fin,
    const spdy::SpdyStreamPrecedence& precedence,
    quiche::QuicheReferenceCountedPointer<quic::QuicAckListenerInterface>
        ack_listener) {
  const int weight =
      spdy::Spdy3PriorityToHttp2Weight(precedence.spdy3_priority());
  return WriteHeadersOnHeadersStreamImpl(id, std::move(headers), fin,
                                         /* parent_stream_id = */ 0, weight,
                                         /* exclusive = */ false,
                                         std::move(ack_listener));
}

void QuicChromiumClientSession::OnHttp3GoAway(uint64_t id) {
  quic::QuicSpdySession::OnHttp3GoAway(id);
  if (!connection()->connected()) {
    return;
  }
  const bool retry_pre_stream_requests = base::FeatureList::IsEnabled(
      features::kQuicRetryPreStreamRequestsOnHttp3GoAway);
  if (retry_pre_stream_requests) {
    http3_goaway_received_ = true;
  }
  NotifyFactoryOfSessionGoingAway();

  PerformActionOnActiveStreams([id](quic::QuicStream* stream) {
    if (stream->id() >= id) {
      static_cast<QuicChromiumClientStreamBase*>(stream)->OnError(
          ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED);
    }
    return true;
  });

  if (retry_pre_stream_requests) {
    CancelAllRequests(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED);
    NotifyRequestsOfConfirmation(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED);
  }
}

void QuicChromiumClientSession::OnAcceptChFrameReceivedViaAlps(
    const quic::AcceptChFrame& frame) {
  bool has_valid_entry = false;
  bool has_invalid_entry = false;
  for (const auto& entry : frame.entries) {
    const url::SchemeHostPort scheme_host_port(GURL(entry.origin));
    // |entry.origin| must be a valid SchemeHostPort.
    std::string serialized = scheme_host_port.Serialize();
    if (serialized.empty() || entry.origin != serialized) {
      has_invalid_entry = true;
      continue;
    }
    has_valid_entry = true;
    accept_ch_entries_received_via_alps_.emplace(std::move(scheme_host_port),
                                                 entry.value);

    net_log_.AddEvent(NetLogEventType::QUIC_ACCEPT_CH_FRAME_RECEIVED,
                      [&] { return NetLogAcceptChFrameReceivedParams(entry); });
  }
  LogAcceptChFrameReceivedHistogram(has_valid_entry, has_invalid_entry);
}

void QuicChromiumClientSession::OnOriginFrame(const quic::OriginFrame& frame) {
  if (!enable_origin_frame_) {
    return;
  }
  // The max size of an origin in ASCII serializaion can be 64kB. Choose a
  // relatively small limit on total number of received origins.
  static constexpr uint32_t kMaxOriginCount = 20;
  for (const std::string& origin_str : frame.origins) {
    if (received_origins_.size() >= kMaxOriginCount) {
      return;
    }
    GURL url(base::StrCat({origin_str, "/"}));
    if (!url.is_valid() || url.GetPath() != "/") {
      continue;
    }
    url::SchemeHostPort origin(url);
    if (!origin.IsValid()) {
      continue;
    }
    received_origins_.insert(origin);
  }
  net_log_.AddEvent(NetLogEventType::QUIC_SESSION_ORIGIN_FRAME_RECEIVED,
                    [&] { return NetLogReceivedOrigins(received_origins_); });
  base::UmaHistogramCounts100("Net.QuicSession.NumReceivedOrigins",
                              received_origins_.size());

  if (session_pool_ && session_pool_->session_attempt_manager()) {
    session_pool_->session_attempt_manager()->OnOriginFrame(this);
  }
}

void QuicChromiumClientSession::AddHandle(Handle* handle) {
  if (going_away_) {
    handle->OnSessionClosed(
        connection()->version(), ERR_UNEXPECTED, error(), source_,
        port_migration_detected_, quic_connection_migration_attempted_,
        quic_connection_migration_successful_, GetConnectTiming(),
        WasConnectionEverUsed(), was_ever_used_to_create_streams(),
        http3_goaway_received_, local_going_away_, migration_info_);
    return;
  }

  DCHECK(!handles_.contains(handle));
  handles_.insert(handle);
}

void QuicChromiumClientSession::RemoveHandle(Handle* handle) {
  DCHECK(handles_.contains(handle));
  handles_.erase(handle);
}

void QuicChromiumClientSession::AddConnectivityObserver(
    ConnectivityObserver* observer) {
  connectivity_observer_list_.AddObserver(observer);
  observer->OnSessionRegistered(this, GetCurrentNetwork());
}

void QuicChromiumClientSession::RemoveConnectivityObserver(
    ConnectivityObserver* observer) {
  connectivity_observer_list_.RemoveObserver(observer);
}

// TODO(zhongyi): replace migration_session_* booleans with
// ConnectionMigrationMode.
ConnectionMigrationMode QuicChromiumClientSession::connection_migration_mode()
    const {
  if (migrate_session_early_v2_) {
    return ConnectionMigrationMode::FULL_MIGRATION_V2;
  }

  if (migrate_session_on_network_change_v2_) {
    return ConnectionMigrationMode::NO_MIGRATION_ON_PATH_DEGRADING_V2;
  }

  return ConnectionMigrationMode::NO_MIGRATION;
}

int QuicChromiumClientSession::WaitForHandshakeConfirmation(
    CompletionOnceCallback callback) {
  if (!connection()->connected()) {
    return ERR_CONNECTION_CLOSED;
  }

  if (http3_goaway_received_) {
    return ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED;
  }

  if (going_away_) {
    return ERR_CONNECTION_CLOSED;
  }

  if (OneRttKeysAvailable()) {
    return OK;
  }

  waiting_for_confirmation_callbacks_.push_back(std::move(callback));
  return ERR_IO_PENDING;
}

int QuicChromiumClientSession::TryCreateStream(StreamRequest* request) {
  if (!connection()->connected()) {
    DVLOG(1) << "Already closed.";
    return ERR_CONNECTION_CLOSED;
  }

  if (http3_goaway_received_) {
    DVLOG(1) << "Going away.";
    return ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED;
  }

  if (going_away_) {
    return ERR_CONNECTION_CLOSED;
  }

  bool can_open_next = CanOpenNextOutgoingBidirectionalStream();
  if (can_open_next) {
    request->stream_ = CreateOutgoingReliableStreamImpl(
                           request->traffic_annotation(),
                           /*max_stream_limit_pending_delay=*/base::TimeDelta())
                           ->CreateHandle();
    return OK;
  }

  // Calling CanOpenNextOutgoingBidirectionalStream() could close the
  // connection.
  if (!connection()->connected()) {
    return ERR_CONNECTION_CLOSED;
  }

  request->pending_start_time_ = tick_clock_->NowTicks();
  stream_requests_.push_back(request);
  UMA_HISTOGRAM_COUNTS_1000("Net.QuicSession.NumPendingStreamRequests",
                            stream_requests_.size());
  return ERR_IO_PENDING;
}

void QuicChromiumClientSession::CancelRequest(StreamRequest* request) {
  // Remove |request| from the queue while preserving the order of the
  // other elements.
  auto it = std::ranges::find(stream_requests_, request);
  if (it != stream_requests_.end()) {
    it = stream_requests_.erase(it);
  }
}

bool QuicChromiumClientSession::ShouldCreateOutgoingBidirectionalStream() {
  if (!crypto_stream_->encryption_established()) {
    DVLOG(1) << "Encryption not active so no outgoing stream created.";
    return false;
  }
  if (!CanOpenNextOutgoingBidirectionalStream()) {
    DVLOG(1) << "Failed to create a new outgoing stream. " << "Already "
             << GetNumActiveStreams() << " open.";
    return false;
  }
  if (goaway_received()) {
    DVLOG(1) << "Failed to create a new outgoing stream. "
             << "Already received goaway.";
    return false;
  }
  if (going_away_) {
    return false;
  }
  return true;
}

bool QuicChromiumClientSession::WasConnectionEverUsed() {
  const quic::QuicConnectionStats& stats = connection()->GetStats();
  return stats.bytes_sent > 0 || stats.bytes_received > 0;
}

bool QuicChromiumClientSession::was_ever_used_to_create_streams() const {
  return num_total_streams_ > 0;
}

bool QuicChromiumClientSession::WasClosedByLocalCancellation() const {
  return (source_ == quic::ConnectionCloseSource::FROM_SELF &&
          connection_close_error_ == quic::QUIC_CONNECTION_CANCELLED) ||
         closed_by_proactive_ip_pooling_;
}

bool QuicChromiumClientSession::ShouldSkipUnconfirmedHandshakeMetrics() const {
  return closed_by_proactive_ip_pooling_;
}

void QuicChromiumClientSession::OnActivated() {
  if (OneRttKeysAvailable()) {
    return;
  }
  // QuicSessionPool activates a session at most once.
  CHECK(!activation_before_confirmation_.has_value(),
        base::NotFatalUntil::M164);
  if (activation_before_confirmation_.has_value()) {
    return;
  }
  const AddressFamily family = ToIPEndPoint(peer_address()).GetFamily();
  activation_before_confirmation_ = ActivationBeforeConfirmation{
      .time = tick_clock_->NowTicks(), .peer_address_family = family};
  base::UmaHistogramEnumeration(
      "Net.QuicSession.ActivatedBeforeConfirmation.AddressFamily", family,
      static_cast<AddressFamily>(ADDRESS_FAMILY_LAST + 1));
}

QuicChromiumClientStream*
QuicChromiumClientSession::CreateOutgoingBidirectionalStream() {
  NOTREACHED() << "CreateOutgoingReliableStreamImpl should be called directly";
}

QuicChromiumClientStream*
QuicChromiumClientSession::CreateOutgoingReliableStreamImpl(
    const NetworkTrafficAnnotationTag& traffic_annotation,
    base::TimeDelta max_stream_limit_pending_delay) {
  DCHECK(connection()->connected());
  QuicChromiumClientStream* stream = new QuicChromiumClientStream(
      GetNextOutgoingBidirectionalStreamId(), this, server_id(),
      quic::BIDIRECTIONAL, net_log_, traffic_annotation,
      max_stream_limit_pending_delay);
  ActivateStream(base::WrapUnique(stream));
  ++num_total_streams_;
  UMA_HISTOGRAM_COUNTS_1M("Net.QuicSession.NumOpenStreams",
                          GetNumActiveStreams());
  // The previous histogram puts 100 in a bucket betweeen 86-113 which does
  // not shed light on if chrome ever things it has more than 100 streams open.
  UMA_HISTOGRAM_BOOLEAN("Net.QuicSession.TooManyOpenStreams",
                        GetNumActiveStreams() > 100);
  return stream;
}

quic::QuicCryptoClientStream*
QuicChromiumClientSession::GetMutableCryptoStream() {
  return crypto_stream_.get();
}

const quic::QuicCryptoClientStream* QuicChromiumClientSession::GetCryptoStream()
    const {
  return crypto_stream_.get();
}

int QuicChromiumClientSession::GetRemoteEndpoint(IPEndPoint* endpoint) {
  *endpoint = ToIPEndPoint(peer_address());
  return OK;
}

// TODO(rtenneti): Add unittests for GetSSLInfo which exercise the various ways
// we learn about SSL info (sync vs async vs cached).
bool QuicChromiumClientSession::GetSSLInfo(SSLInfo* ssl_info) const {
  *ssl_info = SSLInfo();
  if (!cert_verify_result_) {
    return false;
  }

  ssl_info->cert_status = cert_verify_result_->cert_status;
  ssl_info->cert = cert_verify_result_->verified_cert;

  ssl_info->public_key_hashes = cert_verify_result_->public_key_hashes;
  ssl_info->is_issued_by_known_root =
      cert_verify_result_->is_issued_by_known_root;
  ssl_info->pkp_bypassed = pkp_bypassed_;

  ssl_info->client_cert_sent = false;
  ssl_info->handshake_type = SSLInfo::HANDSHAKE_FULL;
  ssl_info->is_fatal_cert_error = is_fatal_cert_error_;

  ssl_info->signed_certificate_timestamps = cert_verify_result_->scts;
  ssl_info->ct_policy_compliance = cert_verify_result_->policy_compliance;
#if BUILDFLAG(CHROME_ROOT_STORE_SUPPORTED)
  ssl_info->crs_root_id = cert_verify_result_->crs_root_id;
#endif

  DCHECK(connection()->version().IsIetfQuic());
  const auto& crypto_params = crypto_stream_->crypto_negotiated_params();
  uint16_t cipher_suite = crypto_params.cipher_suite;
  int ssl_connection_status = 0;
  SSLConnectionStatusSetCipherSuite(cipher_suite, &ssl_connection_status);
  SSLConnectionStatusSetVersion(SSL_CONNECTION_VERSION_QUIC,
                                &ssl_connection_status);
  ssl_info->connection_status = ssl_connection_status;

  ssl_info->key_exchange_group = crypto_params.key_exchange_group;
  ssl_info->peer_signature_algorithm = crypto_params.peer_signature_algorithm;
  ssl_info->encrypted_client_hello = crypto_params.encrypted_client_hello;
  ssl_info->early_data_accepted =
      crypto_stream_->EarlyDataReason() == ssl_early_data_accepted;

  ssl_info->server_padding_requested =
      GetSSLConfig().server_padding_to_request.has_value();
  ssl_info->server_padding_received =
      SSL_server_sent_requested_padding(crypto_stream_->GetSsl());
  return true;
}

std::string_view QuicChromiumClientSession::GetAcceptChViaAlps(
    const url::SchemeHostPort& scheme_host_port) const {
  auto it = accept_ch_entries_received_via_alps_.find(scheme_host_port);
  if (it == accept_ch_entries_received_via_alps_.end()) {
    LogAcceptChForOriginHistogram(false);
    return {};
  } else {
    LogAcceptChForOriginHistogram(true);
    return it->second;
  }
}

int QuicChromiumClientSession::CryptoConnect(CompletionOnceCallback callback) {
  connect_timing_.connect_start = tick_clock_->NowTicks();
  RecordHandshakeState(STATE_STARTED);
  DCHECK(flow_controller());

  switch (ech_mode_) {
    case EchMode::kDisabled:
    case EchMode::kOpportunistic:
      // Explicitly listed to ensure the switch is exhaustive, forcing compiler
      // errors if new EchModes are added in the future.
      break;
    case EchMode::kStrict:
      if (ech_config_list_.empty()) {
        return ERR_STRICT_ECH_REQUIRED;
      }
      break;
  }

  std::optional<base::ElapsedTimer> timer;
  if (base::TimeTicks::IsHighResolution() &&
      base::ShouldRecordSubsampledMetric(0.001)) {
    timer.emplace();
  }
  const bool connected = crypto_stream_->CryptoConnect();
  if (timer) {
    base::UmaHistogramMicrosecondsTimes(
        "Net.QuicSession.CryptoConnect.FirstStepDuration", timer->Elapsed());
  }
  if (!connected) {
    return ERR_QUIC_HANDSHAKE_FAILED;
  }

  // The TLS handshaker looks up a session ticket synchronously in
  // CryptoConnect(), so the most recent lookup in `crypto_config_` is the one
  // made for this session.
  if (connection()->version().IsIetfQuic()) {
    no_ticket_reason_ = crypto_config_->TakeNoTicketReasonForLastLookup(
        session_key_.server_id());
  }

  if (OneRttKeysAvailable()) {
    connect_timing_.connect_end = tick_clock_->NowTicks();
    return OK;
  }

  // Unless we require handshake confirmation, activate the session if
  // we have established initial encryption.
  if (!require_confirmation_ && IsEncryptionEstablished()) {
    return OK;
  }

  callback_ = std::move(callback);
  return ERR_IO_PENDING;
}

int QuicChromiumClientSession::GetNumSentClientHellos() const {
  return crypto_stream_->num_sent_client_hellos();
}

bool QuicChromiumClientSession::CanPool(
    std::string_view hostname,
    const QuicSessionKey& other_session_key) const {
  DCHECK(connection()->connected());
  if (!session_key_.CanUseForAliasing(other_session_key)) {
    return false;
  }
  SSLInfo ssl_info;
  if (!GetSSLInfo(&ssl_info) || !ssl_info.cert.get()) {
    NOTREACHED() << "QUIC should always have certificates.";
  }

  return SpdySession::CanPool(transport_security_state_, ssl_info,
                              *ssl_config_service_, session_key_.host(),
                              hostname);
}

bool QuicChromiumClientSession::ShouldCreateIncomingStream(
    quic::QuicStreamId id) {
  if (!connection()->connected()) {
    LOG(DFATAL) << "ShouldCreateIncomingStream called when disconnected";
    return false;
  }
  if (goaway_received()) {
    DVLOG(1) << "Cannot create a new outgoing stream. "
             << "Already received goaway.";
    return false;
  }
  if (going_away_) {
    return false;
  }
  if (quic::QuicUtils::IsClientInitiatedStreamId(
          connection()->transport_version(), id) ||
      quic::QuicUtils::IsBidirectionalStreamId(id, connection()->version())) {
    LOG(WARNING) << "Received invalid push stream id " << id;
    connection()->CloseConnection(
        quic::QUIC_INVALID_STREAM_ID,
        "Server created non write unidirectional stream",
        quic::ConnectionCloseBehavior::SEND_CONNECTION_CLOSE_PACKET);
    return false;
  }
  return true;
}

QuicChromiumClientStream* QuicChromiumClientSession::CreateIncomingStream(
    quic::QuicStreamId id) {
  if (!ShouldCreateIncomingStream(id)) {
    return nullptr;
  }
  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation("quic_chromium_incoming_session", R"(
      semantics {
        sender: "Quic Chromium Client Session"
        description:
          "When a web server needs to push a response to a client, an incoming "
          "stream is created to reply the client with pushed message instead "
          "of a message from the network."
        trigger:
          "A request by a server to push a response to the client."
        data: "None."
        destination: OTHER
        destination_other:
          "This stream is not used for sending data."
      }
      policy {
        cookies_allowed: NO
        setting: "This feature cannot be disabled in settings."
        policy_exception_justification:
          "Essential for network access."
      }
  )");
  return CreateIncomingReliableStreamImpl(id, traffic_annotation);
}

QuicChromiumClientStream*
QuicChromiumClientSession::CreateIncomingReliableStreamImpl(
    quic::QuicStreamId id,
    const NetworkTrafficAnnotationTag& traffic_annotation) {
  DCHECK(connection()->connected());

  QuicChromiumClientStream* stream = new QuicChromiumClientStream(
      id, this, server_id(), quic::READ_UNIDIRECTIONAL, net_log_,
      traffic_annotation, /*max_stream_limit_pending_delay=*/std::nullopt);
  ActivateStream(base::WrapUnique(stream));
  ++num_total_streams_;
  return stream;
}

void QuicChromiumClientSession::OnStreamClosed(quic::QuicStreamId stream_id) {
  most_recent_stream_close_time_ = tick_clock_->NowTicks();
  quic::QuicStream* stream = GetActiveStream(stream_id);
  if (stream != nullptr) {
    logger_->UpdateReceivedFrameCounts(stream_id, stream->num_frames_received(),
                                       stream->num_duplicate_frames_received());
  }
  quic::QuicSpdyClientSessionBase::OnStreamClosed(stream_id);
  MaybeCloseGoingAwaySession();
}

bool QuicChromiumClientSession::ShouldKeepConnectionAlive() const {
  // If the session is going away, we only keep it alive if there are
  // outstanding requests (handled by the base class).
  if (going_away_) {
    return quic::QuicSpdyClientSessionBase::ShouldKeepConnectionAlive();
  }
  // `quic::QuicSpdyClientSessionBase::ShouldKeepConnectionAlive` returns true
  // when we have an outstanding request in flight. We want to send PINGs when
  // there is an outstanding request or if `enable_periodic_ping_` has been
  // set to keep the connection alive when idle.
  return (enable_periodic_ping_ && crypto_handshake_complete_) ||
         quic::QuicSpdyClientSessionBase::ShouldKeepConnectionAlive();
}

void QuicChromiumClientSession::OnCanCreateNewOutgoingStream(
    bool unidirectional) {
  while (CanOpenNextOutgoingBidirectionalStream() &&
         !stream_requests_.empty() &&
         crypto_stream_->encryption_established() && !goaway_received() &&
         !going_away_ && connection()->connected()) {
    StreamRequest* request = stream_requests_.front();
    // TODO(ckrasic) - analyze data and then add logic to mark QUIC
    // broken if wait times are excessive.
    base::TimeDelta pending_wait_time =
        tick_clock_->NowTicks() - request->pending_start_time_;
    UMA_HISTOGRAM_TIMES("Net.QuicSession.PendingStreamsWaitTime",
                        pending_wait_time);
    stream_requests_.pop_front();

#if BUILDFLAG(ENABLE_WEBSOCKETS)
    if (request->for_websockets_) {
      std::unique_ptr<WebSocketQuicStreamAdapter> adapter =
          CreateWebSocketQuicStreamAdapterImpl(
              request->websocket_adapter_delegate_);
      std::move(request->start_websocket_callback_).Run(std::move(adapter));
      continue;
    }
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

    request->OnRequestCompleteSuccess(
        CreateOutgoingReliableStreamImpl(request->traffic_annotation(),
                                         pending_wait_time)
            ->CreateHandle());
  }
}

quic::QuicSSLConfig QuicChromiumClientSession::GetSSLConfig() const {
  quic::QuicSSLConfig config = quic::QuicSpdyClientSessionBase::GetSSLConfig();
  SSLContextConfig ssl_context_config =
      ssl_config_service_->GetSSLContextConfig();

  switch (ech_mode_) {
    case EchMode::kDisabled:
      // Explicitly listed to ensure the switch is exhaustive, forcing compiler
      // errors if new EchModes are added in the future.
      break;
    case EchMode::kStrict:
      config.reject_unusable_ech_config = true;
      [[fallthrough]];
    case EchMode::kOpportunistic:
      // kStrict must fail on empty ech_config_list. But GetSSLConfig cannot
      // propagate errors, so kStrict is enforced in CryptoConnect instead.
      config.ech_grease_enabled = true;
      config.ech_config_list.assign(ech_config_list_.begin(),
                                    ech_config_list_.end());
      break;
  }

  if (ssl_context_config.ShouldAdvertiseTrustAnchorIDs()) {
    config.trust_anchor_ids =
        base::as_string_view(ssl_context_config.SelectAllTrustAnchorIDs());
  }

  config.server_padding_to_request = ssl_context_config.RequestServerPadding();

  return config;
}

void QuicChromiumClientSession::OnConfigNegotiated() {
  connection_migration_disabled_ = config()->DisableConnectionMigration();
  if (config()->HasReceivedConnectionOptions()) {
    received_connection_options_ = config()->ReceivedConnectionOptions();
  }
  QuicSession::OnConfigNegotiated();
}

void QuicChromiumClientSession::SetDefaultEncryptionLevel(
    quic::EncryptionLevel level) {
  if (!callback_.is_null() &&
      (!require_confirmation_ || level == quic::ENCRYPTION_FORWARD_SECURE ||
       level == quic::ENCRYPTION_ZERO_RTT)) {
    // Currently for all CryptoHandshakeEvent events, callback_
    // could be called because there are no error events in CryptoHandshakeEvent
    // enum. If error events are added to CryptoHandshakeEvent, then the
    // following code needs to changed.
    std::move(callback_).Run(OK);
  }
  if (level == quic::ENCRYPTION_FORWARD_SECURE) {
    OnCryptoHandshakeComplete();
    LogZeroRttStats();
  }
  if (level == quic::ENCRYPTION_ZERO_RTT) {
    attempted_zero_rtt_ = true;
  }
  quic::QuicSpdySession::SetDefaultEncryptionLevel(level);
}

void QuicChromiumClientSession::OnTlsHandshakeComplete() {
  if (!callback_.is_null()) {
    // Currently for all CryptoHandshakeEvent events, callback_
    // could be called because there are no error events in CryptoHandshakeEvent
    // enum. If error events are added to CryptoHandshakeEvent, then the
    // following code needs to changed.
    std::move(callback_).Run(OK);
  }

  OnCryptoHandshakeComplete();
  LogZeroRttStats();
  quic::QuicSpdySession::OnTlsHandshakeComplete();
}

void QuicChromiumClientSession::RegisterQuicConnectionClosePayload() {
  if (!base::FeatureList::IsEnabled(
          features::kQuicRegisterConnectionClosePayload)) {
    return;
  }
  // Cannot serialize ConnectionClosePacket before handshake is confirmed.
  if (!connection()->IsHandshakeConfirmed()) {
    return;
  }
  std::unique_ptr<quic::SerializedPacket> connection_close_packet =
      connection()->SerializeLargePacketNumberConnectionClosePacket(
          quic::QUIC_CLIENT_LOST_NETWORK_ACCESS,
          "App loses network access on Android");
  auto payload = UNSAFE_TODO(
      base::span<uint8_t>((uint8_t*)connection_close_packet->encrypted_buffer,
                          connection_close_packet->encrypted_length));
  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->RegisterQuicConnectionClosePayload(payload);
}

void QuicChromiumClientSession::UnregisterQuicConnectionClosePayload() {
  if (!base::FeatureList::IsEnabled(
          features::kQuicRegisterConnectionClosePayload)) {
    return;
  }
  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->UnregisterQuicConnectionClosePayload();
}

void QuicChromiumClientSession::OnTlsHandshakeConfirmed() {
  RegisterQuicConnectionClosePayload();
  quic::QuicSpdySession::OnTlsHandshakeConfirmed();
}

void QuicChromiumClientSession::OnNewEncryptionKeyAvailable(
    quic::EncryptionLevel level,
    std::unique_ptr<quic::QuicEncrypter> encrypter) {
  if (!attempted_zero_rtt_ && (level == quic::ENCRYPTION_ZERO_RTT ||
                               level == quic::ENCRYPTION_FORWARD_SECURE)) {
    base::TimeTicks now = tick_clock_->NowTicks();
    DCHECK_LE(connect_timing_.connect_start, now);
    UMA_HISTOGRAM_TIMES("Net.QuicSession.EncryptionEstablishedTime",
                        now - connect_timing_.connect_start);
  }
  if (level == quic::ENCRYPTION_ZERO_RTT) {
    attempted_zero_rtt_ = true;
  }
  QuicSpdySession::OnNewEncryptionKeyAvailable(level, std::move(encrypter));

  if (!callback_.is_null() &&
      (!require_confirmation_ && level == quic::ENCRYPTION_ZERO_RTT)) {
    // Currently for all CryptoHandshakeEvent events, callback_
    // could be called because there are no error events in CryptoHandshakeEvent
    // enum. If error events are added to CryptoHandshakeEvent, then the
    // following code needs to changed.
    std::move(callback_).Run(OK);
  }
}

void QuicChromiumClientSession::LogZeroRttStats() {
  DCHECK(OneRttKeysAvailable());

  ZeroRttState state;

  ssl_early_data_reason_t early_data_reason = crypto_stream_->EarlyDataReason();
  if (early_data_reason == ssl_early_data_accepted) {
    state = ZeroRttState::kAttemptedAndSucceeded;
  } else if (early_data_reason == ssl_early_data_peer_declined ||
             early_data_reason == ssl_early_data_session_not_resumed ||
             early_data_reason == ssl_early_data_hello_retry_request) {
    state = ZeroRttState::kAttemptedAndRejected;
  } else {
    state = ZeroRttState::kNotAttempted;
  }
  UMA_HISTOGRAM_ENUMERATION("Net.QuicSession.ZeroRttState", state);

  const bool is_google_host = IsGoogleHost(session_key_.host());
  const bool is_google_host_with_alpn_h3 =
      is_google_host && IsGoogleHostWithAlpnH3(session_key_.host());

  if (state != ZeroRttState::kNotAttempted) {
    std::optional<quic::QuicWallTime> ticket_creation_time =
        crypto_stream_->GetSessionTicketCreationTime();
    if (ticket_creation_time.has_value()) {
      quic::QuicWallTime now = clock_->WallNow();
      uint64_t now_us = now.ToUNIXMicroseconds();
      uint64_t ticket_us = ticket_creation_time->ToUNIXMicroseconds();
      if (now_us >= ticket_us) {
        // SSL_SESSION_get_time() has 1-second resolution; keep whole-second
        // truncation to avoid adding sub-second clock noise and preserve
        // 1s-9s bucket continuity.
        base::TimeDelta ticket_age =
            base::Seconds(base::Microseconds(now_us - ticket_us).InSeconds());
        const bool accepted = state == ZeroRttState::kAttemptedAndSucceeded;
        LogResumeAttemptTicketAge(ticket_age, accepted);
        if (is_google_host) {
          if (is_google_host_with_alpn_h3) {
            LogResumeAttemptTicketAgeGoogleWithAlpnH3(ticket_age, accepted);
          }
          LogResumeAttemptTicketAgeGoogle(ticket_age, accepted);
        } else {
          LogResumeAttemptTicketAgeNonGoogle(ticket_age, accepted);
        }
      }
    }
  }
  UMA_HISTOGRAM_ENUMERATION("Net.QuicSession.ZeroRttReason", early_data_reason,
                            ssl_early_data_reason_max_value + 1);
  if (is_google_host) {
    if (is_google_host_with_alpn_h3) {
      UMA_HISTOGRAM_ENUMERATION("Net.QuicSession.ZeroRttState.GoogleWithAlpnH3",
                                state);
      UMA_HISTOGRAM_ENUMERATION(
          "Net.QuicSession.ZeroRttReason.GoogleWithAlpnH3", early_data_reason,
          ssl_early_data_reason_max_value + 1);
    }
    UMA_HISTOGRAM_ENUMERATION("Net.QuicSession.ZeroRttState.Google", state);
    UMA_HISTOGRAM_ENUMERATION("Net.QuicSession.ZeroRttReason.Google",
                              early_data_reason,
                              ssl_early_data_reason_max_value + 1);
  } else {
    UMA_HISTOGRAM_ENUMERATION("Net.QuicSession.ZeroRttState.NonGoogle", state);
    UMA_HISTOGRAM_ENUMERATION("Net.QuicSession.ZeroRttReason.NonGoogle",
                              early_data_reason,
                              ssl_early_data_reason_max_value + 1);
  }
  if (early_data_reason == ssl_early_data_no_session_offered &&
      no_ticket_reason_) {
    LogZeroRttNoTicketReason(*no_ticket_reason_, session_key_.host());
  }

  net_log_.AddEvent(NetLogEventType::QUIC_SESSION_ZERO_RTT_STATE, [&] {
    return base::DictValue().Set("state", ZeroRttStateToString(state));
  });
}

void QuicChromiumClientSession::OnCryptoHandshakeMessageSent(
    const quic::CryptoHandshakeMessage& message) {
  logger_->OnCryptoHandshakeMessageSent(message);
}

void QuicChromiumClientSession::OnCryptoHandshakeMessageReceived(
    const quic::CryptoHandshakeMessage& message) {
  logger_->OnCryptoHandshakeMessageReceived(message);
  if (message.tag() == quic::kREJ) {
    UMA_HISTOGRAM_CUSTOM_COUNTS("Net.QuicSession.RejectLength",
                                message.GetSerialized().length(), 1000, 10000,
                                50);
    std::string_view proof;
    UMA_HISTOGRAM_BOOLEAN("Net.QuicSession.RejectHasProof",
                          message.GetStringPiece(quic::kPROF, &proof));
  }
}

void QuicChromiumClientSession::OnGoAway(const quic::QuicGoAwayFrame& frame) {
  quic::QuicSession::OnGoAway(frame);
  NotifyFactoryOfSessionGoingAway();
  port_migration_detected_ =
      frame.error_code == quic::QUIC_ERROR_MIGRATING_PORT;
}

void QuicChromiumClientSession::OnConnectionClosed(
    const quic::QuicConnectionCloseFrame& frame,
    quic::ConnectionCloseSource source) {
  DCHECK(!connection()->connected());
  logger_->OnConnectionClosed(frame, source);
  source_ = source;
  connection_close_error_ = frame.quic_error_code;

  UMA_HISTOGRAM_COUNTS_1000("Net.QuicSession.NumDefaultPathDegrading",
                            connection()->GetStats().num_path_degrading);
  if (connection()->GetStats().num_path_degrading > 0) {
    UMA_HISTOGRAM_COUNTS_1000(
        "Net.QuicSession.NumForwardProgressMadeAfterPathDegrading",
        connection()->GetStats().num_forward_progress_after_path_degrading);
  }
  if (const quic::QuicConnection::MultiPortStats* multi_port_stats =
          connection()->multi_port_stats()) {
    UMA_HISTOGRAM_COUNTS_1000("Net.QuicMultiPort.NumProbeAttempts",
                              multi_port_stats->num_client_probing_attempts);
    UMA_HISTOGRAM_COUNTS_1000("Net.QuicMultiPort.NumSuccessfulProbes",
                              multi_port_stats->num_successful_probes);
    UMA_HISTOGRAM_COUNTS_1000(
        "Net.QuicMultiPort.NumMultiPortFailureWhenPathNotDegrading",
        multi_port_stats
            ->num_multi_port_probe_failures_when_path_not_degrading);
    size_t total_multi_port_probe_failures =
        multi_port_stats
            ->num_multi_port_probe_failures_when_path_not_degrading +
        multi_port_stats->num_multi_port_probe_failures_when_path_degrading;
    uint64_t srtt_ms =
        multi_port_stats->rtt_stats.smoothed_rtt().ToMilliseconds();
    if (connection()->GetStats().num_path_degrading > 0 &&
        total_multi_port_probe_failures > 0 && srtt_ms > 0) {
      base::UmaHistogramSparse(
          "Net.QuicMultiPort.AltPortRttWhenPathDegradingVsGeneral",
          static_cast<int>(
              multi_port_stats->rtt_stats_when_default_path_degrading
                  .smoothed_rtt()
                  .ToMilliseconds() *
              100 / srtt_ms));
      UMA_HISTOGRAM_COUNTS_1000(
          "Net.QuicMultiPort.NumMultiPortFailureWhenPathDegrading",
          multi_port_stats->num_multi_port_probe_failures_when_path_degrading);
      base::UmaHistogramPercentage(
          "Net.QuicMultiPort.AltPortFailureWhenPathDegradingVsGeneral",
          static_cast<int>(
              multi_port_stats
                  ->num_multi_port_probe_failures_when_path_degrading *
              100 / total_multi_port_probe_failures));
    }
  }

  RecordConnectionCloseErrorCode(frame, source, session_key_.host(),
                                 OneRttKeysAvailable(),
                                 !ech_config_list_.empty());
  if (OneRttKeysAvailable()) {
    handles::NetworkHandle current_network = GetCurrentNetwork();
    for (auto& observer : connectivity_observer_list_) {
      observer.OnSessionClosedAfterHandshake(this, current_network, source,
                                             frame.quic_error_code);
    }
  }

  const quic::QuicErrorCode error = frame.quic_error_code;
  const std::string& error_details = frame.error_details;

  if (source == quic::ConnectionCloseSource::FROM_SELF &&
      error == quic::QUIC_NETWORK_IDLE_TIMEOUT && ShouldKeepConnectionAlive()) {
    quic::QuicStreamCount streams_waiting_to_write = 0;
    PerformActionOnActiveStreams(
        [&streams_waiting_to_write](quic::QuicStream* stream) {
          if (stream->HasBufferedData()) {
            ++streams_waiting_to_write;
          }
          return true;
        });

    UMA_HISTOGRAM_COUNTS_100(
        "Net.QuicSession.NumStreamsWaitingToWriteOnIdleTimeout",
        streams_waiting_to_write);
    UMA_HISTOGRAM_COUNTS_100("Net.QuicSession.NumActiveStreamsOnIdleTimeout",
                             GetNumActiveStreams());
    if (IsGoogleHostWithAlpnH3(session_key_.host())) {
      UMA_HISTOGRAM_COUNTS_100(
          "Net.QuicSession.NumStreamsWaitingToWriteOnIdleTimeout."
          "GoogleWithAlpnH3",
          streams_waiting_to_write);
      UMA_HISTOGRAM_COUNTS_100(
          "Net.QuicSession.NumActiveStreamsOnIdleTimeout.GoogleHost."
          "GoogleWithAlpnH3",
          GetNumActiveStreams());
    }
  }

  if (source == quic::ConnectionCloseSource::FROM_PEER) {
    if (error == quic::QUIC_PUBLIC_RESET) {
      // is_from_google_server will be true if the received EPID is
      // kEPIDGoogleFrontEnd or kEPIDGoogleFrontEnd0.
      const bool is_from_google_server =
          error_details.find(base::StringPrintf(
              "From %s", quic::kEPIDGoogleFrontEnd)) != std::string::npos;

      if (OneRttKeysAvailable()) {
        UMA_HISTOGRAM_BOOLEAN(
            "Net.QuicSession.ClosedByPublicReset.HandshakeConfirmed",
            is_from_google_server);
      } else {
        UMA_HISTOGRAM_BOOLEAN("Net.QuicSession.ClosedByPublicReset",
                              is_from_google_server);
      }

      if (is_from_google_server) {
        UMA_HISTOGRAM_COUNTS_100(
            "Net.QuicSession.NumMigrationsExercisedBeforePublicReset",
            packet_readers_.size() - 1);
      }

      base::UmaHistogramSparse(
          "Net.QuicSession.LastSentPacketContentBeforePublicReset",
          connection()
              ->sent_packet_manager()
              .unacked_packets()
              .GetLastPacketContent());

      const quic::QuicTime last_in_flight_packet_sent_time =
          connection()
              ->sent_packet_manager()
              .unacked_packets()
              .GetLastInFlightPacketSentTime();
      const quic::QuicTime handshake_completion_time =
          connection()->GetStats().handshake_completion_time;
      if (last_in_flight_packet_sent_time.IsInitialized() &&
          handshake_completion_time.IsInitialized() &&
          last_in_flight_packet_sent_time >= handshake_completion_time) {
        const quic::QuicTime::Delta delay =
            last_in_flight_packet_sent_time - handshake_completion_time;
        UMA_HISTOGRAM_LONG_TIMES_100(
            "Net.QuicSession."
            "LastInFlightPacketSentTimeFromHandshakeCompletionWithPublicReset",
            base::Milliseconds(delay.ToMilliseconds()));
      }

      UMA_HISTOGRAM_LONG_TIMES_100(
          "Net.QuicSession.ConnectionDurationWithPublicReset",
          tick_clock_->NowTicks() - connect_timing_.connect_end);
    }
    if (OneRttKeysAvailable()) {
      base::HistogramBase* histogram = base::SparseHistogram::FactoryGet(
          "Net.QuicSession.StreamCloseErrorCodeServer.HandshakeConfirmed",
          base::HistogramBase::kUmaTargetedHistogramFlag);
      size_t num_streams = GetNumActiveStreams();
      if (num_streams > 0) {
        histogram->AddCount(error, num_streams);
      }
    }
  } else {
    if (OneRttKeysAvailable()) {
      base::HistogramBase* histogram = base::SparseHistogram::FactoryGet(
          "Net.QuicSession.StreamCloseErrorCodeClient.HandshakeConfirmed",
          base::HistogramBase::kUmaTargetedHistogramFlag);
      size_t num_streams = GetNumActiveStreams();
      if (num_streams > 0) {
        histogram->AddCount(error, num_streams);
      }
    } else {
      if (error == quic::QUIC_HANDSHAKE_TIMEOUT) {
        UMA_HISTOGRAM_BOOLEAN(
            "Net.QuicSession.HandshakeTimeout.PathDegradingDetected",
            connection()->IsPathDegrading());
      }
    }
    if (error == quic::QUIC_TOO_MANY_RTOS) {
      UMA_HISTOGRAM_COUNTS_1000(
          "Net.QuicSession.ClosedByRtoAtClient.ReceivedPacketCount",
          connection()->GetStats().packets_received);
      UMA_HISTOGRAM_COUNTS_1000(
          "Net.QuicSession.ClosedByRtoAtClient.SentPacketCount",
          connection()->GetStats().packets_sent);
      UMA_HISTOGRAM_COUNTS_100(
          "Net.QuicSession."
          "MaxConsecutiveRtoWithForwardProgressAndBlackholeDetected",
          connection()->GetStats().max_consecutive_rto_with_forward_progress);
    }
  }

  if (error == quic::QUIC_NETWORK_IDLE_TIMEOUT) {
    UMA_HISTOGRAM_COUNTS_1M(
        "Net.QuicSession.ConnectionClose.NumOpenStreams.TimedOut",
        GetNumActiveStreams());
    if (OneRttKeysAvailable()) {
      if (GetNumActiveStreams() > 0) {
        UMA_HISTOGRAM_BOOLEAN(
            "Net.QuicSession.TimedOutWithOpenStreams.HasUnackedPackets",
            connection()->sent_packet_manager().HasInFlightPackets());
        UMA_HISTOGRAM_COUNTS_1M(
            "Net.QuicSession.TimedOutWithOpenStreams.ConsecutivePTOCount",
            connection()->sent_packet_manager().GetConsecutivePtoCount());
        base::UmaHistogramSparse(
            "Net.QuicSession.TimedOutWithOpenStreams.LocalPort",
            connection()->self_address().port());
      }
    } else {
      UMA_HISTOGRAM_COUNTS_1M(
          "Net.QuicSession.ConnectionClose.NumOpenStreams.HandshakeTimedOut",
          GetNumActiveStreams());
      UMA_HISTOGRAM_COUNTS_1M(
          "Net.QuicSession.ConnectionClose.NumTotalStreams.HandshakeTimedOut",
          num_total_streams_);
    }
  }

  if (OneRttKeysAvailable()) {
    // QUIC connections should not timeout while there are open streams,
    // since PING frames are sent to prevent timeouts. If, however, the
    // connection timed out with open streams then QUIC traffic has become
    // blackholed. Alternatively, if too many retransmission timeouts occur
    // then QUIC traffic has become blackholed.
    if (session_pool_ && (error == quic::QUIC_TOO_MANY_RTOS ||
                          (error == quic::QUIC_NETWORK_IDLE_TIMEOUT &&
                           GetNumActiveStreams() > 0))) {
      session_pool_->OnBlackholeAfterHandshakeConfirmed(this);
    }
    UMA_HISTOGRAM_COUNTS_100(
        "Net.QuicSession.CryptoRetransmitCount.HandshakeConfirmed",
        connection()->GetStats().crypto_retransmit_count);
    UMA_HISTOGRAM_COUNTS_100(
        "Net.QuicSession.MaxConsecutiveRtoWithForwardProgress",
        connection()->GetStats().max_consecutive_rto_with_forward_progress);
    UMA_HISTOGRAM_COUNTS_1000("Net.QuicSession.NumPingsSent",
                              connection()->GetStats().ping_frames_sent);

    UMA_HISTOGRAM_COUNTS_100("Net.QuicSession.NumMigrations", num_migrations_);
    if (IsGoogleHost(session_key_.host())) {
      base::UmaHistogramCounts100("Net.QuicSession.NumMigrations.GoogleHost",
                                  num_migrations_);
    }

    if (IsGoogleHostWithAlpnH3(session_key_.host())) {
      UMA_HISTOGRAM_COUNTS_1000("Net.QuicSession.NumPingsSent.GoogleWithAlpnH3",
                                connection()->GetStats().ping_frames_sent);
    }

    LogConnectionDurationMetrics(
        tick_clock_->NowTicks() - connect_timing_.connect_end,
        IsGoogleHostWithAlpnH3(session_key_.host()),
        session_creation_initiator_);

    // KeyUpdates are used in TLS, but we no longer support pre-TLS QUIC.
    DCHECK(connection()->version().IsIetfQuic());
    base::UmaHistogramCounts100("Net.QuicSession.KeyUpdate.PerConnection2",
                                connection()->GetStats().key_update_count);
    base::UmaHistogramCounts100(
        "Net.QuicSession.KeyUpdate.PotentialPeerKeyUpdateAttemptCount",
        connection()->PotentialPeerKeyUpdateAttemptCount());
    if (last_key_update_reason_ != quic::KeyUpdateReason::kInvalid) {
      std::string suffix =
          last_key_update_reason_ == quic::KeyUpdateReason::kRemote ? "Remote"
                                                                    : "Local";
      // These values are persisted to logs. Entries should not be renumbered
      // and numeric values should never be reused.
      enum class KeyUpdateSuccess {
        kInvalid = 0,
        kSuccess = 1,
        kFailedInitial = 2,
        kFailedNonInitial = 3,
        kMaxValue = kFailedNonInitial,
      };
      KeyUpdateSuccess value = KeyUpdateSuccess::kInvalid;
      if (connection()->HaveSentPacketsInCurrentKeyPhaseButNoneAcked()) {
        if (connection()->GetStats().key_update_count >= 2) {
          value = KeyUpdateSuccess::kFailedNonInitial;
        } else {
          value = KeyUpdateSuccess::kFailedInitial;
        }
      } else {
        value = KeyUpdateSuccess::kSuccess;
      }
      base::UmaHistogramEnumeration(
          "Net.QuicSession.KeyUpdate.Success." + suffix, value);
    }
  } else if (!ShouldSkipUnconfirmedHandshakeMetrics()) {
    if (error == quic::QUIC_PUBLIC_RESET) {
      RecordHandshakeFailureReason(HANDSHAKE_FAILURE_PUBLIC_RESET);
    } else if (connection()->GetStats().packets_received == 0) {
      RecordHandshakeFailureReason(HANDSHAKE_FAILURE_BLACK_HOLE);
      base::UmaHistogramSparse(
          "Net.QuicSession.ConnectionClose.HandshakeFailureBlackHole.QuicError",
          error);
    } else {
      RecordHandshakeFailureReason(HANDSHAKE_FAILURE_UNKNOWN);
      base::UmaHistogramSparse(
          "Net.QuicSession.ConnectionClose.HandshakeFailureUnknown.QuicError",
          error);
    }
    UMA_HISTOGRAM_COUNTS_100(
        "Net.QuicSession.CryptoRetransmitCount.HandshakeNotConfirmed",
        connection()->GetStats().crypto_retransmit_count);
    if (activation_before_confirmation_.has_value()) {
      std::string_view family;
      switch (activation_before_confirmation_->peer_address_family) {
        case ADDRESS_FAMILY_IPV4:
          family = "IPv4";
          break;
        case ADDRESS_FAMILY_IPV6:
          family = "IPv6";
          break;
        case ADDRESS_FAMILY_UNSPECIFIED:
          break;
      }
      if (!family.empty()) {
        base::UmaHistogramSparse(
            base::StrCat({"Net.QuicSession.ClosedBeforeConfirmation.Activated.",
                          family}),
            error);
        base::UmaHistogramMediumTimes(
            base::StrCat({"Net.QuicSession.ClosedBeforeConfirmation.Activated."
                          "TimeSinceActivation.",
                          family}),
            tick_clock_->NowTicks() - activation_before_confirmation_->time);
      }
      activation_before_confirmation_.reset();
    }
  }

  base::UmaHistogramCounts1M(
      "Net.QuicSession.UndecryptablePacketsReceivedWithDecrypter",
      connection()->GetStats().num_failed_authentication_packets_received);
  base::UmaHistogramSparse("Net.QuicSession.QuicVersion",
                           connection()->transport_version());
  NotifyFactoryOfSessionGoingAway();
  quic::QuicSession::OnConnectionClosed(frame, source);

  if (!callback_.is_null()) {
    std::move(callback_).Run(ERR_QUIC_PROTOCOL_ERROR);
  }

  UnregisterQuicConnectionClosePayload();

  bool socket_found_in_writer = false;
  for (auto& packet_reader : packet_readers_) {
    packet_reader->CloseSocket();
    // If a writer exists that was not destroyed when the connection migrated,
    // then that writer may not be notified that its socket has been closed.
    // We know that the writer is a QuicChromiumPacketWriter since the packet
    // writer is set with the same type originally.
    socket_found_in_writer |=
        static_cast<QuicChromiumPacketWriter*>(connection()->writer())
            ->OnSocketClosed(packet_reader->socket());
  }
  CHECK(socket_found_in_writer);
  DCHECK(!HasActiveRequestStreams());
  CloseAllHandles(ERR_UNEXPECTED);
  UMA_HISTOGRAM_COUNTS_1000("Net.QuicSession.AbortedPendingStreamRequests",
                            stream_requests_.size());
  CancelAllRequests(ERR_CONNECTION_CLOSED);
  NotifyRequestsOfConfirmation(ERR_CONNECTION_CLOSED);
  NotifyFactoryOfSessionClosedLater();
}

void QuicChromiumClientSession::OnSuccessfulVersionNegotiation(
    const quic::ParsedQuicVersion& version) {
  logger_->OnSuccessfulVersionNegotiation(version);
  quic::QuicSpdySession::OnSuccessfulVersionNegotiation(version);
}

int QuicChromiumClientSession::HandleWriteError(
    int error_code,
    scoped_refptr<QuicChromiumPacketWriter::ReusableIOBuffer> packet) {
  current_migration_cause_ = QuicMigrationAttemptCause::kOnWriteError;

  base::UmaHistogramSparse("Net.QuicSession.WriteError", -error_code);
  if (OneRttKeysAvailable()) {
    base::UmaHistogramSparse("Net.QuicSession.WriteError.HandshakeConfirmed",
                             -error_code);
  }

  // For now, skip reporting if there are multiple packet writers and
  // connection migration is enabled.
  if (packet_readers_.size() == 1u || !migrate_session_early_v2_) {
    handles::NetworkHandle current_network = GetCurrentNetwork();
    for (auto& observer : connectivity_observer_list_) {
      observer.OnSessionEncounteringWriteError(this, current_network,
                                               error_code);
    }
  }

  // Proxied sessions cannot presently encounter write errors, but in case that
  // changes, those sessions should not attempt migration when such an error
  // occurs. The underlying connection to the proxy server may still migrate.
  if (!session_key_.proxy_chain().is_direct()) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnWriteError,
        QuicMigrationAttemptIneligibleReason::kProxiedSession);
    return error_code;
  }

  // TODO(crbug.com/557126867): These early returns should be tracked as
  // ineligible migration attempts.
  if (error_code == ERR_MSG_TOO_BIG || session_pool_ == nullptr ||
      !migrate_session_on_network_change_v2_ || !OneRttKeysAvailable()) {
    return error_code;
  }

  handles::NetworkHandle current_network = GetCurrentNetwork();

  net_log_.AddEventWithInt64Params(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_ON_WRITE_ERROR, "network",
      current_network);

  DCHECK(packet != nullptr);
  DCHECK_NE(ERR_IO_PENDING, error_code);
  DCHECK_GT(0, error_code);
  DCHECK(packet_ == nullptr);

  // Post a task to migrate the session onto a new network.
  task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&QuicChromiumClientSession::MigrateSessionOnWriteError,
                     weak_factory_.GetWeakPtr(), error_code,
                     packet_writer_generation_));

  ignore_read_error_ = true;

  // Cause the packet writer to return ERR_IO_PENDING and block so
  // that the actual migration happens from the message loop instead
  // of under the call stack of quic::QuicConnection::WritePacket.
  return ERR_IO_PENDING;
}

void QuicChromiumClientSession::MigrateSessionOnWriteError(
    int error_code,
    uint64_t writer_generation) {
  DCHECK(migrate_session_on_network_change_v2_);
  // If the writer is no longer actively in use, or a session migration has
  // started from MigrateNetworkImmediately, abort this migration attempt.
  if (writer_generation != packet_writer_generation_ ||
      pending_migrate_network_immediately_) {
    return;
  }

  most_recent_write_error_timestamp_ = tick_clock_->NowTicks();
  most_recent_write_error_ = error_code;

  if (session_pool_ == nullptr) {
    // Close the connection if migration failed. Do not cause a
    // connection close packet to be sent since socket may be borked.
    connection()->CloseConnection(quic::QUIC_PACKET_WRITE_ERROR,
                                  "Write error with nulled stream factory",
                                  quic::ConnectionCloseBehavior::SILENT_CLOSE);
    return;
  }

  current_migration_cause_ = QuicMigrationAttemptCause::kOnWriteError;

  if (migrate_idle_session_ && CheckIdleTimeExceedsIdleMigrationPeriod()) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnWriteError,
        QuicMigrationAttemptIneligibleReason::kIdleMigrationPeriodExceeded);
    return;
  }

  if (!migrate_idle_session_ && !HasActiveRequestStreams()) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnWriteError,
        QuicMigrationAttemptIneligibleReason::kIdleSession);
    // connection close packet to be sent since socket may be borked.
    connection()->CloseConnection(quic::QUIC_PACKET_WRITE_ERROR,
                                  "Write error for non-migratable session",
                                  quic::ConnectionCloseBehavior::SILENT_CLOSE);
    return;
  }

  // Do not migrate if connection migration is disabled.
  if (connection_migration_disabled_) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnWriteError,
        QuicMigrationAttemptIneligibleReason::kDisabledByServer);
    LogMigrationFailure(connection_id(), "Migration disabled by config");
    // Close the connection since migration was disabled. Do not cause a
    // connection close packet to be sent since socket may be borked.
    connection()->CloseConnection(quic::QUIC_PACKET_WRITE_ERROR,
                                  "Write error for non-migratable session",
                                  quic::ConnectionCloseBehavior::SILENT_CLOSE);
    return;
  }

  handles::NetworkHandle new_network =
      session_pool_->FindAlternateNetwork(GetCurrentNetwork());
  if (new_network == handles::kInvalidNetworkHandle) {
    // No alternate network found.
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnWriteError,
        QuicMigrationAttemptIneligibleReason::kNoAlternateNetwork);
    LogMigrationFailure(connection_id(), "No alternate network found");
    OnNoNewNetwork(QuicMigrationAttemptCause::kWaitForNewNetworkPostWriteError);
    return;
  }

  if (GetCurrentNetwork() == default_network_ &&
      current_migrations_to_non_default_network_on_write_error_ >=
          max_migrations_to_non_default_network_on_write_error_) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnWriteError,
        QuicMigrationAttemptIneligibleReason::kTooManyMigrations);
    LogMigrationFailure(connection_id(),
                        "Exceeds maximum number of migrations on write error");
    connection()->CloseConnection(
        quic::QUIC_PACKET_WRITE_ERROR,
        "Too many migrations for write error for the same network",
        quic::ConnectionCloseBehavior::SILENT_CLOSE);
    return;
  }
  current_migrations_to_non_default_network_on_write_error_++;

  net_log_.BeginEventWithStringParams(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_TRIGGERED, "trigger",
      "WriteError");
  pending_migrate_session_on_write_error_ = true;
  MaybeMigrateWithoutProbing(
      QuicMigrationAttemptCause::kOnWriteError, new_network,
      connection()->peer_address(),
      /*close_session_on_error=*/false,
      base::BindOnce(
          &QuicChromiumClientSession::FinishMigrateSessionOnWriteError,
          weak_factory_.GetWeakPtr(), new_network));
  net_log_.EndEvent(NetLogEventType::QUIC_CONNECTION_MIGRATION_TRIGGERED);
}

void QuicChromiumClientSession::FinishMigrateSessionOnWriteError(
    handles::NetworkHandle new_network,
    MigrationResult result) {
  pending_migrate_session_on_write_error_ = false;
  if (result == MigrationResult::FAILURE) {
    // Close the connection if migration failed. Do not cause a
    // connection close packet to be sent since socket may be borked.
    connection()->CloseConnection(quic::QUIC_PACKET_WRITE_ERROR,
                                  "Write and subsequent migration failed",
                                  quic::ConnectionCloseBehavior::SILENT_CLOSE);
    return;
  }
  if (new_network != default_network_) {
    StartMigrateBackToDefaultNetworkTimer(
        QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork,
        base::Seconds(kMinRetryTimeForDefaultNetworkSecs));
  } else {
    CancelMigrateBackToDefaultNetworkTimer();
  }
}

void QuicChromiumClientSession::OnNoNewNetwork(
    QuicMigrationAttemptCause migration_cause) {
  DCHECK(OneRttKeysAvailable());
  net_log_.AddEvent(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_WAITING_FOR_NEW_NETWORK);

  DVLOG(1) << "Force blocking the packet writer";
  // Force blocking the packet writer to avoid any writes since there is no
  // alternate network available.
  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->set_force_write_blocked(true);

  // If a previous migration attempt is already waiting for a new network, the
  // cause is updated to the most recent signal (matching historical behavior),
  // while keeping its start time and timer to measure the true total wait time.
  wait_for_new_network_cause_ = migration_cause;
  if (!wait_for_new_network_timer_.IsRunning()) {
    CHECK(wait_for_new_network_start_time_.is_null());
    wait_for_new_network_start_time_ = tick_clock_->NowTicks();
    base::TimeDelta timeout =
        features::kQuicWaitForNewNetworkTimeoutParam.Get();

    // Start a timer to maybe close the session if the alarm fires.
    wait_for_new_network_timer_.Start(
        FROM_HERE, timeout,
        base::BindOnce(&QuicChromiumClientSession::OnMigrationTimeout,
                       weak_factory_.GetWeakPtr()));
  }
}

void QuicChromiumClientSession::ResetWaitForNewNetworkState(
    std::optional<QuicMigrationAttemptCause> superseded_by_cause) {
  wait_for_new_network_timer_.Stop();
  if (wait_for_new_network_cause_.has_value() &&
      superseded_by_cause.has_value()) {
    QuicMigrationAttemptContext::RecordSuperseded(*wait_for_new_network_cause_,
                                                  *superseded_by_cause);
  }
  wait_for_new_network_cause_.reset();
  wait_for_new_network_start_time_ = base::TimeTicks();
}

void QuicChromiumClientSession::WriteToNewSocket() {
  // Set |send_packet_after_migration_| to true so that a packet will be
  // sent when the writer becomes unblocked.
  send_packet_after_migration_ = true;

  DVLOG(1) << "Cancel force blocking the packet writer";
  // Notify writer that it is no longer forced blocked, which may call
  // OnWriteUnblocked() if the writer has no write in progress.
  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->set_force_write_blocked(false);
}

void QuicChromiumClientSession::OnMigrationTimeout() {
  // `wait_for_new_network_timer_` is only started in `OnNoNewNetwork()` (which
  // sets `wait_for_new_network_cause_`) and is always stopped in
  // `ResetWaitForNewNetworkState()` whenever `wait_for_new_network_cause_` is
  // cleared.
  CHECK(wait_for_new_network_cause_.has_value());

  QuicMigrationAttemptCause migration_cause = *wait_for_new_network_cause_;
  ResetWaitForNewNetworkState(/*superseded_by_cause=*/std::nullopt);

  net_log_.AddEvent(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_FAILURE_WAITING_FOR_NETWORK);

  QuicMigrationAttemptContext::RecordIneligible(
      migration_cause,
      QuicMigrationAttemptIneligibleReason::kNoAlternateNetwork);

  int net_error = migration_cause ==
                          QuicMigrationAttemptCause::
                              kWaitForNewNetworkPostNetworkDisconnected
                      ? ERR_INTERNET_DISCONNECTED
                      : ERR_NETWORK_CHANGED;

  current_migration_cause_ = QuicMigrationAttemptCause::kUnknown;

  CloseSessionOnError(net_error, quic::QUIC_CONNECTION_MIGRATION_NO_NEW_NETWORK,
                      quic::ConnectionCloseBehavior::SILENT_CLOSE);
}

void QuicChromiumClientSession::OnPortMigrationProbeSucceeded(
    std::unique_ptr<QuicMigrationAttemptContext> migration_context) {
  CHECK(migration_context);

  net_log_.AddEvent(NetLogEventType::QUIC_SESSION_CONNECTIVITY_PROBING_FINISHED,
                    [&] {
                      return NetLogProbingResultParams(
                          migration_context->target_network(),
                          &migration_context->target_peer_address(),
                          /*is_success=*/true);
                    });

  // Remove |this| as the old packet writer's delegate. Write error on old
  // writers will be ignored.
  // Set |this| to listen on socket write events on the packet writer
  // that was used for probing.
  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->set_delegate(nullptr);
  migration_context->writer()->set_delegate(this);

  if (!migrate_idle_session_ && !HasActiveRequestStreams()) {
    // Since `migrate_idle_session_` is false, this session must have been
    // non-idle when it have started probing, otherwise we would have not sent
    // the probe in the first place. To distinguish between these two cases, use
    // a different reason than the one used when not sending the probe
    // altogether.
    migration_context->SetIneligible(
        QuicMigrationAttemptIneligibleReason::kSessionBecameIdleDuringProbing);
    // If idle sessions won't be migrated, close the connection.
    CloseSessionOnErrorLater(
        ERR_NETWORK_CHANGED,
        quic::QUIC_CONNECTION_MIGRATION_NO_MIGRATABLE_STREAMS,
        quic::ConnectionCloseBehavior::SEND_CONNECTION_CLOSE_PACKET);
    return;
  }

  if (migrate_idle_session_ && CheckIdleTimeExceedsIdleMigrationPeriod()) {
    migration_context->SetIneligible(
        QuicMigrationAttemptIneligibleReason::
            kIdleMigrationPeriodExceededDuringProbing);
    return;
  }

  if (!CommitMigration(std::move(migration_context))) {
    net_log_.AddEvent(
        NetLogEventType::QUIC_CONNECTION_MIGRATION_FAILURE_AFTER_PROBING);
    return;
  }

  num_migrations_++;
  LogMigrationSuccess(connection_id());
}

void QuicChromiumClientSession::OnConnectionMigrationProbeSucceeded(
    std::unique_ptr<QuicMigrationAttemptContext> migration_context) {
  CHECK(migration_context);
  handles::NetworkHandle network = migration_context->target_network();
  const quic::QuicSocketAddress& peer_address =
      migration_context->target_peer_address();

  net_log_.AddEvent(NetLogEventType::QUIC_SESSION_CONNECTIVITY_PROBING_FINISHED,
                    [&] {
                      return NetLogProbingResultParams(network, &peer_address,
                                                       /*is_success=*/true);
                    });
  if (network == handles::kInvalidNetworkHandle) {
    return;
  }

  // Remove |this| as the old packet writer's delegate. Write error on old
  // writers will be ignored.
  // Set |this| to listen on socket write events on the packet writer
  // that was used for probing.
  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->set_delegate(nullptr);
  migration_context->writer()->set_delegate(this);

  // Query HasActiveRequestStreams before and after resetting non-migratable
  // streams. This allows us to distinguish between sessions that are not
  // eligible for migration because they have no active streams to begin with
  // vs. those that only have active non-migratable ones.
  QuicMigrationAttemptIneligibleReason ineligible_reason =
      !HasActiveRequestStreams()
          ? QuicMigrationAttemptIneligibleReason::
                kSessionBecameIdleDuringProbing
          : QuicMigrationAttemptIneligibleReason::kOnlyNonMigratableStreams;
  // Close streams that are not migratable to the probed |network|.
  ResetNonMigratableStreams();

  if (!migrate_idle_session_ && !HasActiveRequestStreams()) {
    migration_context->SetIneligible(ineligible_reason);
    // If idle sessions won't be migrated, close the connection.
    CloseSessionOnErrorLater(
        ERR_NETWORK_CHANGED,
        quic::QUIC_CONNECTION_MIGRATION_NO_MIGRATABLE_STREAMS,
        quic::ConnectionCloseBehavior::SEND_CONNECTION_CLOSE_PACKET);
    return;
  }

  if (migrate_idle_session_ && CheckIdleTimeExceedsIdleMigrationPeriod()) {
    migration_context->SetIneligible(
        QuicMigrationAttemptIneligibleReason::
            kIdleMigrationPeriodExceededDuringProbing);
    return;
  }

  if (!CommitMigration(std::move(migration_context))) {
    net_log_.AddEvent(
        NetLogEventType::QUIC_CONNECTION_MIGRATION_FAILURE_AFTER_PROBING);
    return;
  }

  net_log_.AddEventWithInt64Params(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_SUCCESS_AFTER_PROBING,
      "migrate_to_network", network);
  num_migrations_++;
  LogMigrationSuccess(connection_id());
  if (network == default_network_) {
    DVLOG(1) << "Client successfully migrated to default network: "
             << default_network_;
    CancelMigrateBackToDefaultNetworkTimer();
    return;
  }

  DVLOG(1) << "Client successfully got off default network after "
           << "successful probing network: " << network << ".";
  current_migrations_to_non_default_network_on_path_degrading_++;
  if (!migrate_back_to_default_timer_.IsRunning()) {
    current_migration_cause_ =
        QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork;
    // Session gets off the |default_network|, stay on |network| for now but
    // try to migrate back to default network after 1 second.
    StartMigrateBackToDefaultNetworkTimer(
        QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork,
        base::Seconds(kMinRetryTimeForDefaultNetworkSecs));
  }
}

void QuicChromiumClientSession::OnServerPreferredAddressProbeSucceeded(
    std::unique_ptr<QuicMigrationAttemptContext> migration_context) {
  CHECK(migration_context);

  net_log_.AddEvent(NetLogEventType::QUIC_SESSION_CONNECTIVITY_PROBING_FINISHED,
                    [&] {
                      return NetLogProbingResultParams(
                          migration_context->target_network(),
                          &migration_context->target_peer_address(),
                          /*is_success=*/true);
                    });

  connection()->mutable_stats().server_preferred_address_validated = true;

  // Remove |this| as the old packet writer's delegate. Write error on old
  // writers will be ignored.
  // Set |this| to listen on socket write events on the packet writer
  // that was used for probing.
  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->set_delegate(nullptr);
  migration_context->writer()->set_delegate(this);

  if (!CommitMigration(std::move(migration_context))) {
    net_log_.AddEvent(
        NetLogEventType::QUIC_CONNECTION_MIGRATION_FAILURE_AFTER_PROBING);
    return;
  }

  num_migrations_++;
  LogMigrationSuccess(connection_id());
}

void QuicChromiumClientSession::LogProbeFailure(
    handles::NetworkHandle network,
    const quic::QuicSocketAddress& peer_address) {
  net_log_.AddEvent(NetLogEventType::QUIC_SESSION_CONNECTIVITY_PROBING_FINISHED,
                    [&] {
                      return NetLogProbingResultParams(network, &peer_address,
                                                       /*is_success=*/false);
                    });

  if (network != handles::kInvalidNetworkHandle) {
    // Probing failure can be ignored.
    DVLOG(1) << "Connectivity probing failed on <network: " << network
             << ", peer_address: " << peer_address.ToString() << ">.";
    DVLOG_IF(1, network == default_network_ &&
                    GetCurrentNetwork() != default_network_)
        << "Client probing failed on the default network, still using "
           "non-default network.";
  }
}

void QuicChromiumClientSession::CancelInFlightProbe(
    ProbingCancellationReason reason,
    std::optional<QuicMigrationAttemptCause> superseded_cause) {
  CHECK(connection()->HasPendingPathValidation());

  quic::PathValidationFailure::Reason failure_reason =
      quic::PathValidationFailure::Reason::kUnknown;
  switch (reason) {
    case ProbingCancellationReason::kWriterError:
      // No need to set the migration attempt context outcome here. This will be
      // done within LogPathValidationFailure.
      CHECK(!superseded_cause.has_value());
      failure_reason = quic::PathValidationFailure::Reason::kWriterError;
      break;
    case ProbingCancellationReason::kNetworkDisconnected:
      // No need to set the migration attempt context outcome here. This will be
      // done within LogPathValidationFailure.
      CHECK(!superseded_cause.has_value());
      failure_reason = quic::PathValidationFailure::Reason::kNotConnected;
      break;
    case ProbingCancellationReason::kSuperseded:
      CHECK(superseded_cause.has_value());
      failure_reason =
          ChromiumMigrationCauseToQuicheFailureReason(*superseded_cause);
      break;
  }

  connection()->CancelPathValidation(
      quic::PathValidationFailure{failure_reason});
}

void QuicChromiumClientSession::MaybeCancelSpecificInFlightProbe(
    handles::NetworkHandle network,
    const quic::QuicSocketAddress& peer_address,
    ProbingCancellationReason reason,
    std::optional<QuicMigrationAttemptCause> superseded_cause) {
  auto* context = static_cast<QuicChromiumPathValidationContext*>(
      connection()->GetPathValidationContext());
  if (!context || context->network() != network ||
      context->peer_address() != peer_address) {
    return;
  }

  CancelInFlightProbe(reason, superseded_cause);
}

void QuicChromiumClientSession::MaybeCancelAnyInFlightProbe(
    QuicMigrationAttemptCause superseded_by_cause) {
  if (!connection()->HasPendingPathValidation()) {
    return;
  }

  CancelInFlightProbe(ProbingCancellationReason::kSuperseded,
                      superseded_by_cause);
}

void QuicChromiumClientSession::OnNetworkConnected(
    handles::NetworkHandle network) {
  migration_info_.event_count.network_connected_num =
      base::CheckAdd(migration_info_.event_count.network_connected_num, 1)
          .ValueOrDefault(std::numeric_limits<uint32_t>::max());
  if (connection()->IsPathDegrading()) {
    base::TimeDelta duration =
        tick_clock_->NowTicks() - most_recent_path_degrading_timestamp_;
    UMA_HISTOGRAM_CUSTOM_TIMES("Net.QuicNetworkDegradingDurationTillConnected",
                               duration, base::Milliseconds(1),
                               base::Minutes(10), 50);
  }
  net_log_.AddEventWithInt64Params(
      NetLogEventType::QUIC_SESSION_NETWORK_CONNECTED, "connected_network",
      network);
  if (!migrate_session_on_network_change_v2_) {
    return;
  }

  if (wait_for_new_network_cause_.has_value() ||
      connection()->IsPathDegrading()) {
    net_log_.AddEventWithInt64Params(
        NetLogEventType::QUIC_CONNECTION_MIGRATION_ON_NETWORK_CONNECTED,
        "connected_network", network);
  }
  if (wait_for_new_network_cause_.has_value()) {
    if (network == GetCurrentNetwork()) {
      // In theory, `OnNetworkConnected` should only be called for a newly
      // connected network, which should never have a network_handle that
      // matches a previously connected network. Having said that, in practice,
      // histograms data (`kAlreadyOnTargetNetwork` in
      // `Net.Quic.Migration.Attempt.Ineligible.ByTrigger.*`) show that this can
      // happen, especially when waiting after a write error (where
      // `GetCurrentNetwork()` never disconnected and a queued or duplicate
      // `OnNetworkConnected` notification arrives for it).
      //
      // Proceeding here would call `ResetWaitForNewNetworkState()` (stopping
      // the wait timer) and fail to migrate in `MigrateNetworkImmediately()`.
      // To err on the safe side, and preserve pre-existing behavior, ignore
      // notifications for the current network and keep waiting for an alternate
      // one until the wait timer expires.
      //
      // Note: We should take a closer look into why this is really happening.
      return;
    }
    QuicMigrationAttemptCause migration_cause = *wait_for_new_network_cause_;
    CHECK(!wait_for_new_network_start_time_.is_null());
    base::TimeDelta duration =
        tick_clock_->NowTicks() - wait_for_new_network_start_time_;
    // An alternate network connected while waiting; exit the waiting state
    // (stopping the timeout timer) without recording it as superseded, as the
    // waiting attempt itself is now proceeding via `MigrateNetworkImmediately`.
    ResetWaitForNewNetworkState(/*superseded_by_cause=*/std::nullopt);
    QuicMigrationAttemptContext::RecordWaitForNewNetworkDuration(
        migration_cause, duration);
    net_log_.AddEventWithInt64Params(
        NetLogEventType::QUIC_CONNECTION_MIGRATION_SUCCESS_WAITING_FOR_NETWORK,
        "network", network);
    if (migration_cause ==
        QuicMigrationAttemptCause::kWaitForNewNetworkPostWriteError) {
      current_migrations_to_non_default_network_on_write_error_++;
    }
    // `wait_for_new_network_cause_` was set, there was no working network
    // previously. `network` is now the only possible candidate, migrate
    // immediately.
    MigrateNetworkImmediately(migration_cause, network);
  } else if (connection()->IsPathDegrading()) {
    MaybeMigrateToAlternateNetworkOnPathDegrading(
        QuicMigrationAttemptCause::kNewNetworkConnectedPostPathDegrading);
  }
}

void QuicChromiumClientSession::OnNetworkDisconnectedV2(
    handles::NetworkHandle disconnected_network) {
  migration_info_.event_count.network_disconnected_num =
      base::CheckAdd(migration_info_.event_count.network_disconnected_num, 1)
          .ValueOrDefault(std::numeric_limits<uint32_t>::max());
  LogMetricsOnNetworkDisconnected();
  net_log_.AddEventWithInt64Params(
      NetLogEventType::QUIC_SESSION_NETWORK_DISCONNECTED,
      "disconnected_network", disconnected_network);
  if (!migrate_session_on_network_change_v2_) {
    return;
  }
  net_log_.AddEventWithInt64Params(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_ON_NETWORK_DISCONNECTED,
      "disconnected_network", disconnected_network);

  MaybeCancelSpecificInFlightProbe(
      disconnected_network, peer_address(),
      ProbingCancellationReason::kNetworkDisconnected,
      /*superseded_cause=*/std::nullopt);
  if (fallback_ipv4_peer_address_.has_value()) {
    MaybeCancelSpecificInFlightProbe(
        disconnected_network, *fallback_ipv4_peer_address_,
        ProbingCancellationReason::kNetworkDisconnected,
        /*superseded_cause=*/std::nullopt);
  }

  if (disconnected_network == default_network_) {
    DVLOG(1) << "Default network: " << default_network_ << " is disconnected.";
    default_network_ = handles::kInvalidNetworkHandle;
    current_migrations_to_non_default_network_on_write_error_ = 0;
  }

  // Ignore the signal if the current active network is not affected.
  if (GetCurrentNetwork() != disconnected_network) {
    DVLOG(1) << "Client's current default network is not affected by the "
             << "disconnected one.";
    return;
  }

  if (base::FeatureList::IsEnabled(
          features::kQuicMigrationIgnoreDisconnectSignalDuringProbing) &&
      current_migration_cause_ ==
          QuicMigrationAttemptCause::kOnNetworkMadeDefault) {
    DVLOG(1) << "Ignoring a network disconnection signal because a "
                "connection migration is happening on the default network.";
    return;
  }

  current_migration_cause_ = QuicMigrationAttemptCause::kOnNetworkDisconnected;
  if (!OneRttKeysAvailable()) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnNetworkDisconnected,
        QuicMigrationAttemptIneligibleReason::kHandshakeNotConfirmed);
    // Close the connection if handshake is not confirmed. Migration before
    // handshake is not allowed.
    CloseSessionOnErrorLater(
        ERR_NETWORK_CHANGED,
        quic::QUIC_CONNECTION_MIGRATION_HANDSHAKE_UNCONFIRMED,
        quic::ConnectionCloseBehavior::SILENT_CLOSE);
    return;
  }

  // Attempt to find alternative network.
  handles::NetworkHandle new_network =
      session_pool_->FindAlternateNetwork(disconnected_network);

  if (new_network == handles::kInvalidNetworkHandle) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnNetworkDisconnected,
        QuicMigrationAttemptIneligibleReason::kNoAlternateNetwork);
    OnNoNewNetwork(
        QuicMigrationAttemptCause::kWaitForNewNetworkPostNetworkDisconnected);
    return;
  }

  // Current network is being disconnected, migrate immediately to the
  // alternative network.
  MigrateNetworkImmediately(QuicMigrationAttemptCause::kOnNetworkDisconnected,
                            new_network);
}

void QuicChromiumClientSession::OnNetworkMadeDefault(
    handles::NetworkHandle new_network) {
  if (base::FeatureList::IsEnabled(
          features::kQuicIgnoreRedundantOnNetworkMadeDefault) &&
      default_network_ == new_network) {
    return;
  }
  migration_info_.event_count.default_network_changed_num++;
  migration_info_.event_count.default_network_changed_num =
      base::CheckAdd(migration_info_.event_count.default_network_changed_num, 1)
          .ValueOrDefault(std::numeric_limits<uint32_t>::max());
  LogMetricsOnNetworkMadeDefault();
  net_log_.AddEventWithInt64Params(
      NetLogEventType::QUIC_SESSION_NETWORK_MADE_DEFAULT, "new_default_network",
      new_network);

  if (!migrate_session_on_network_change_v2_) {
    return;
  }

  DCHECK_NE(handles::kInvalidNetworkHandle, new_network);
  net_log_.AddEventWithInt64Params(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_ON_NETWORK_MADE_DEFAULT,
      "new_default_network", new_network);
  default_network_ = new_network;

  DVLOG(1) << "Network: " << new_network
           << " becomes default, old default: " << default_network_;
  current_migration_cause_ = QuicMigrationAttemptCause::kOnNetworkMadeDefault;
  current_migrations_to_non_default_network_on_write_error_ = 0;
  current_migrations_to_non_default_network_on_path_degrading_ = 0;

  // Simply cancel the timer to migrate back to the default network if session
  // is already on the default network.
  if (GetCurrentNetwork() == new_network) {
    CancelMigrateBackToDefaultNetworkTimer();
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnNetworkMadeDefault,
        QuicMigrationAttemptIneligibleReason::kAlreadyOnTargetNetwork);
    LogMigrationFailure(connection_id(), "Already migrated on the new network");
    return;
  }

  // Stay on the current network. Try to migrate back to default network
  // without any delay, which will start probing the new default network and
  // migrate to the new network immediately on success.
  StartMigrateBackToDefaultNetworkTimer(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, base::TimeDelta());
}

void QuicChromiumClientSession::MigrateNetworkImmediately(
    QuicMigrationAttemptCause migration_cause,
    handles::NetworkHandle network) {
  // There is no choice but to migrate to |network|. If any error encountered,
  // close the session. When migration succeeds:
  // - if no longer on the default network, start timer to migrate back;
  // - otherwise, it's brought to default network, cancel the running timer to
  //   migrate back.

  DCHECK(migrate_session_on_network_change_v2_);

  // If `MigrateNetworkImmediately` is triggered while already waiting for a new
  // network (e.g. `OnNetworkDisconnectedV2` found an alternate network while
  // waiting after a write error), the waiting attempt is superseded by
  // `migration_cause`. (If called from `OnNetworkConnected`, the waiting state
  // was already cleared above, making this a no-op.)
  ResetWaitForNewNetworkState(migration_cause);

  if (!migrate_idle_session_ && !HasActiveRequestStreams()) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause, QuicMigrationAttemptIneligibleReason::kIdleSession);
    LogMigrationFailure(connection_id(), "No active streams");
    CloseSessionOnErrorLater(
        ERR_NETWORK_CHANGED,
        quic::QUIC_CONNECTION_MIGRATION_NO_MIGRATABLE_STREAMS,
        quic::ConnectionCloseBehavior::SILENT_CLOSE);
    return;
  }

  if (migrate_idle_session_ && CheckIdleTimeExceedsIdleMigrationPeriod()) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause,
        QuicMigrationAttemptIneligibleReason::kIdleMigrationPeriodExceeded);
    return;
  }

  // Do not migrate if connection migration is disabled.
  if (connection_migration_disabled_) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause,
        QuicMigrationAttemptIneligibleReason::kDisabledByServer);
    LogMigrationFailure(connection_id(), "Migration disabled by config");
    CloseSessionOnErrorLater(ERR_NETWORK_CHANGED,
                             quic::QUIC_CONNECTION_MIGRATION_DISABLED_BY_CONFIG,
                             quic::ConnectionCloseBehavior::SILENT_CLOSE);
    return;
  }

  // TODO(crbug.com/569907989): Both callers (`OnNetworkConnected` and
  // `OnNetworkDisconnectedV2`) now guarantee `network != GetCurrentNetwork()`.
  // Replace this branch with `CHECK_NE(network, GetCurrentNetwork())` once
  // histograms confirm `kAlreadyOnTargetNetwork` is no longer recorded here.
  if (network == GetCurrentNetwork()) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause,
        QuicMigrationAttemptIneligibleReason::kAlreadyOnTargetNetwork);
    LogMigrationFailure(connection_id(), "Already bound to new network");
    return;
  }

  if (!base::FeatureList::IsEnabled(
          features::kQuicAlwaysCancelPreExistingProbingOnMigration)) {
    // When enabled, cancellation for any probe happens within
    // MaybeMigrateWithoutProbing.
    MaybeCancelSpecificInFlightProbe(network, peer_address(),
                                     ProbingCancellationReason::kSuperseded,
                                     migration_cause);
    if (fallback_ipv4_peer_address_.has_value()) {
      MaybeCancelSpecificInFlightProbe(network, *fallback_ipv4_peer_address_,
                                       ProbingCancellationReason::kSuperseded,
                                       migration_cause);
    }
  }
  pending_migrate_network_immediately_ = true;
  MaybeMigrateWithoutProbing(
      migration_cause, network, connection()->peer_address(),
      /*close_session_on_error=*/true,
      base::BindOnce(
          &QuicChromiumClientSession::FinishMigrateNetworkImmediately,
          weak_factory_.GetWeakPtr(), network));
}

void QuicChromiumClientSession::FinishMigrateNetworkImmediately(
    handles::NetworkHandle network,
    MigrationResult result) {
  pending_migrate_network_immediately_ = false;
  if (result == MigrationResult::FAILURE) {
    return;
  }

  if (network == default_network_) {
    CancelMigrateBackToDefaultNetworkTimer();
    return;
  }

  // TODO(zhongyi): reconsider this, maybe we just want to hear back
  // We are forced to migrate to |network|, probably |default_network_| is
  // not working, start to migrate back to default network after 1 secs.
  StartMigrateBackToDefaultNetworkTimer(
      QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork,
      base::Seconds(kMinRetryTimeForDefaultNetworkSecs));
}

void QuicChromiumClientSession::OnWriteError(int error_code) {
  DCHECK_NE(ERR_IO_PENDING, error_code);
  DCHECK_GT(0, error_code);
  connection()->OnWriteError(error_code);
}

void QuicChromiumClientSession::OnWriteUnblocked() {
  DCHECK(!connection()->writer()->IsWriteBlocked());

  // A new packet will be written after migration completes, unignore read
  // errors.
  if (ignore_read_error_) {
    ignore_read_error_ = false;
  }

  if (packet_) {
    DCHECK(send_packet_after_migration_);
    send_packet_after_migration_ = false;
    static_cast<QuicChromiumPacketWriter*>(connection()->writer())
        ->WritePacketToSocket(std::move(packet_));
    return;
  }

  // Unblock the connection, which may send queued packets.
  connection()->OnCanWrite();
  if (send_packet_after_migration_) {
    send_packet_after_migration_ = false;
    if (!connection()->writer()->IsWriteBlocked()) {
      connection()->SendPing();
    }
  }
}

void QuicChromiumClientSession::OnPathDegrading() {
  migration_info_.event_count.path_degrading_num =
      base::CheckAdd(migration_info_.event_count.path_degrading_num, 1)
          .ValueOrDefault(std::numeric_limits<uint32_t>::max());
  if (most_recent_path_degrading_timestamp_ == base::TimeTicks()) {
    most_recent_path_degrading_timestamp_ = tick_clock_->NowTicks();
  }

  handles::NetworkHandle current_network = GetCurrentNetwork();
  for (auto& observer : connectivity_observer_list_) {
    observer.OnSessionPathDegrading(this, current_network);
  }

  // Proxied sessions should not attempt migration when the path degrades, as
  // there is nowhere for such a session to migrate to. If the degradation is
  // due to degradation of the underlying session, then that session may attempt
  // migration.
  if (!session_key_.proxy_chain().is_direct()) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kChangeNetworkOnPathDegrading,
        QuicMigrationAttemptIneligibleReason::kProxiedSession);
    return;
  }

  if (!session_pool_ || connection()->multi_port_stats()) {
    return;
  }

  if (allow_port_migration_ && !migrate_session_early_v2_) {
    MaybeMigrateToDifferentPortOnPathDegrading();
    return;
  }

  MaybeMigrateToAlternateNetworkOnPathDegrading(
      QuicMigrationAttemptCause::kChangeNetworkOnPathDegrading);
}

void QuicChromiumClientSession::OnForwardProgressMadeAfterPathDegrading() {
  handles::NetworkHandle current_network = GetCurrentNetwork();
  for (auto& observer : connectivity_observer_list_) {
    observer.OnSessionResumedPostPathDegrading(this, current_network);
  }
}

void QuicChromiumClientSession::OnPacketDecrypted(quic::EncryptionLevel level) {
  quic::QuicSpdyClientSessionBase::OnPacketDecrypted(level);
  // Initial keys are derived from the connection ID, so only packets decrypted
  // with handshake or 1-RTT keys are authenticated.
  if (level == quic::ENCRYPTION_HANDSHAKE ||
      level == quic::ENCRYPTION_FORWARD_SECURE) {
    packet_decrypted_in_current_datagram_ = true;
  }
}

void QuicChromiumClientSession::SendRetireConnectionId(
    uint64_t sequence_number) {
  RegisterQuicConnectionClosePayload();
  quic::QuicSpdySession::SendRetireConnectionId(sequence_number);
}

void QuicChromiumClientSession::OnKeyUpdate(quic::KeyUpdateReason reason) {
  net_log_.AddEventWithStringParams(NetLogEventType::QUIC_SESSION_KEY_UPDATE,
                                    "reason",
                                    quic::KeyUpdateReasonString(reason));

  base::UmaHistogramEnumeration("Net.QuicSession.KeyUpdate.Reason", reason);

  last_key_update_reason_ = reason;
}

void QuicChromiumClientSession::OnProofValid(
    const quic::QuicCryptoClientConfig::CachedState& cached) {
  DCHECK(cached.proof_valid());

  if (!server_info_) {
    return;
  }

  QuicServerInfo::State* state = server_info_->mutable_state();

  state->server_config = cached.server_config();
  state->source_address_token = cached.source_address_token();
  state->cert_sct = cached.cert_sct();
  state->chlo_hash = cached.chlo_hash();
  state->server_config_sig = cached.signature();
  state->certs = cached.certs();

  server_info_->Persist();
}

static std::vector<std::vector<uint8_t>> ServerTrustAnchorIDs(SSL* ssl) {
  const uint8_t* peer_trust_anchors;
  size_t peer_trust_anchors_len;
  SSL_get0_peer_available_trust_anchors(ssl, &peer_trust_anchors,
                                        &peer_trust_anchors_len);
  return x509_util::ParseTlsTrustAnchorIDs(
      // SAFETY:
      // SSL_get0_peer_available_trust_anchors sets peer_trust_anchors to point
      // to peer_trust_anchors_len bytes. See
      // https://commondatastorage.googleapis.com/chromium-boringssl-docs/ssl.h.html#Trust-Anchor-Identifiers
      UNSAFE_BUFFERS(base::span(peer_trust_anchors, peer_trust_anchors_len)));
}

void QuicChromiumClientSession::OnProofVerifyDetailsAvailable(
    const quic::ProofVerifyDetails& verify_details) {
  const ProofVerifyDetailsChromium* verify_details_chromium =
      reinterpret_cast<const ProofVerifyDetailsChromium*>(&verify_details);
  cert_verify_result_ = std::make_unique<CertVerifyResult>(
      verify_details_chromium->cert_verify_result);
  std::vector<std::vector<uint8_t>> server_tais =
      ServerTrustAnchorIDs(crypto_stream_->GetSsl());
  logger_->OnCertificateVerified(*cert_verify_result_, server_tais);
  pkp_bypassed_ = verify_details_chromium->pkp_bypassed;
  is_fatal_cert_error_ = verify_details_chromium->is_fatal_cert_error;
}

void QuicChromiumClientSession::StartReading() {
  for (auto& packet_reader : packet_readers_) {
    packet_reader->StartReading();
  }
}

void QuicChromiumClientSession::CloseSessionOnError(
    int net_error,
    quic::QuicErrorCode quic_error,
    quic::ConnectionCloseBehavior behavior) {
  // The session is closing; cancel any pending wait-for-new-network timer.
  ResetWaitForNewNetworkState(/*superseded_by_cause=*/std::nullopt);
  base::UmaHistogramSparse("Net.QuicSession.CloseSessionOnError", -net_error);

  if (!callback_.is_null()) {
    std::move(callback_).Run(net_error);
  }

  NotifyAllStreamsOfError(net_error);

  net_log_.AddEventWithIntParams(NetLogEventType::QUIC_SESSION_CLOSE_ON_ERROR,
                                 "net_error", net_error);

  if (connection()->connected()) {
    connection()->CloseConnection(quic_error, "net error", behavior);
  }
  DCHECK(!connection()->connected());

  CloseAllHandles(net_error);
  NotifyFactoryOfSessionClosed();
}

void QuicChromiumClientSession::CloseSessionOnErrorLater(
    int net_error,
    quic::QuicErrorCode quic_error,
    quic::ConnectionCloseBehavior behavior) {
  // The session is being closed; clear any wait-for-new-network state and stop
  // the timer immediately so we don't rely on downstream teardown side effects
  // (`CloseConnection()` or `NotifyFactoryOfSessionClosedLater()`) to cancel
  // pending migration.
  ResetWaitForNewNetworkState(/*superseded_by_cause=*/std::nullopt);
  base::UmaHistogramSparse("Net.QuicSession.CloseSessionOnError", -net_error);

  if (!callback_.is_null()) {
    std::move(callback_).Run(net_error);
  }
  NotifyAllStreamsOfError(net_error);
  net_log_.AddEventWithIntParams(NetLogEventType::QUIC_SESSION_CLOSE_ON_ERROR,
                                 "net_error", net_error);

  if (connection()->connected()) {
    connection()->CloseConnection(quic_error, "net error", behavior);
  }
  DCHECK(!connection()->connected());

  CloseAllHandles(net_error);
  NotifyFactoryOfSessionClosedLater();
}

void QuicChromiumClientSession::MarkGoingAway() {
  local_going_away_ = true;
  NotifyFactoryOfSessionGoingAway();
  CancelAllRequests(ERR_CONNECTION_CLOSED);
  NotifyRequestsOfConfirmation(ERR_CONNECTION_CLOSED);
}

void QuicChromiumClientSession::NotifyAllStreamsOfError(int net_error) {
  PerformActionOnActiveStreams([net_error](quic::QuicStream* stream) {
    static_cast<QuicChromiumClientStreamBase*>(stream)->OnError(net_error);
    return true;
  });
}

void QuicChromiumClientSession::CloseAllHandles(int net_error) {
  while (!handles_.empty()) {
    Handle* handle = *handles_.begin();
    handles_.erase(handle);
    handle->OnSessionClosed(
        connection()->version(), net_error, error(), source_,
        port_migration_detected_, quic_connection_migration_attempted_,
        quic_connection_migration_successful_, GetConnectTiming(),
        WasConnectionEverUsed(), was_ever_used_to_create_streams(),
        http3_goaway_received_, local_going_away_, migration_info_);
  }
}

void QuicChromiumClientSession::CancelAllRequests(int net_error) {
  while (!stream_requests_.empty()) {
    StreamRequest* request = stream_requests_.front();
    stream_requests_.pop_front();
    request->OnRequestCompleteFailure(net_error);
  }
}

void QuicChromiumClientSession::NotifyRequestsOfConfirmation(int net_error) {
  // Post tasks to avoid reentrancy.
  for (auto& callback : waiting_for_confirmation_callbacks_) {
    task_runner_->PostTask(FROM_HERE,
                           base::BindOnce(std::move(callback), net_error));
  }

  waiting_for_confirmation_callbacks_.clear();
}

void QuicChromiumClientSession::MaybeMigrateToDifferentPortOnPathDegrading() {
  DCHECK(allow_port_migration_ && !migrate_session_early_v2_);

  current_migration_cause_ =
      QuicMigrationAttemptCause::kChangePortOnPathDegrading;

  // Migration before handshake confirmed is not allowed.
  if (!connection()->IsHandshakeConfirmed()) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kChangePortOnPathDegrading,
        QuicMigrationAttemptIneligibleReason::kHandshakeNotConfirmed);
    LogMigrationFailure(connection_id(),
                        "Path degrading before handshake confirmed");
    return;
  }

  if (connection_migration_disabled_) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kChangePortOnPathDegrading,
        QuicMigrationAttemptIneligibleReason::kDisabledByServer);
    LogMigrationFailure(connection_id(), "Migration disabled by config");
    return;
  }

  net_log_.BeginEvent(NetLogEventType::QUIC_PORT_MIGRATION_TRIGGERED);

  if (!session_pool_) {
    return;
  }

  // Probe a different port, session will migrate to the probed port on success.
  // DoNothingAs is passed in for `probing_callback` as the return value of
  // StartProbing is not needed.
  StartProbing(QuicMigrationAttemptCause::kChangePortOnPathDegrading,
               default_network_, peer_address(),
               base::DoNothingAs<void(ProbingResult)>());
  net_log_.EndEvent(NetLogEventType::QUIC_PORT_MIGRATION_TRIGGERED);
}

void QuicChromiumClientSession::MaybeMigrateToAlternateNetworkOnPathDegrading(
    QuicMigrationAttemptCause migration_cause) {
  net_log_.AddEvent(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_ON_PATH_DEGRADING);

  current_migration_cause_ =
      QuicMigrationAttemptCause::kChangeNetworkOnPathDegrading;

  if (!migrate_session_early_v2_) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause,
        QuicMigrationAttemptIneligibleReason::kDisabledByClient);
    LogMigrationFailure(connection_id(),
                        "Migration on path degrading not enabled");
    return;
  }

  if (GetCurrentNetwork() == default_network_ &&
      current_migrations_to_non_default_network_on_path_degrading_ >=
          max_migrations_to_non_default_network_on_path_degrading_) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause,
        QuicMigrationAttemptIneligibleReason::kTooManyMigrations);
    LogMigrationFailure(
        connection_id(),
        "Exceeds maximum number of migrations on path degrading");
    return;
  }

  handles::NetworkHandle alternate_network =
      session_pool_->FindAlternateNetwork(GetCurrentNetwork());
  if (alternate_network == handles::kInvalidNetworkHandle) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause,
        QuicMigrationAttemptIneligibleReason::kNoAlternateNetwork);
    LogMigrationFailure(connection_id(),
                        "No alternative network on path degrading");
    return;
  }

  if (!connection()->IsHandshakeConfirmed()) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause,
        QuicMigrationAttemptIneligibleReason::kHandshakeNotConfirmed);
    LogMigrationFailure(connection_id(),
                        "Path degrading before handshake confirmed");
    return;
  }

  net_log_.BeginEventWithStringParams(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_TRIGGERED, "trigger",
      "PathDegrading");
  // Probe the alternative network, session will migrate to the probed
  // network and decide whether it wants to migrate back to the default
  // network on success. DoNothingAs is passed in for `probing_callback` as the
  // return value of MaybeStartProbing is not needed.
  MaybeStartProbing(migration_cause, alternate_network, peer_address(),
                    base::DoNothingAs<void(ProbingResult)>());
  net_log_.EndEvent(NetLogEventType::QUIC_CONNECTION_MIGRATION_TRIGGERED);
}

void QuicChromiumClientSession::RecordUnusedConnectionIdsAtMigrationAttempt() {
  // Up to 9 unused connection IDs are recorded into exact 1-wide buckets 0..9.
  // Counts >= 10 fall into the overflow bucket 10.
  constexpr int kExclusiveMaxUnusedCids = 10;
  size_t count = connection()->NumUnusedPeerIssuedConnectionIds();
  base::UmaHistogramExactLinear(
      "Net.QuicSession.UnusedConnectionIdsAtMigrationAttempt",
      static_cast<int>(count), kExclusiveMaxUnusedCids);
  if (IsGoogleHost(session_key_.host())) {
    base::UmaHistogramExactLinear(
        "Net.QuicSession.UnusedConnectionIdsAtMigrationAttempt.GoogleHost",
        static_cast<int>(count), kExclusiveMaxUnusedCids);
  }
}

void QuicChromiumClientSession::MaybeStartProbing(
    QuicMigrationAttemptCause migration_cause,
    handles::NetworkHandle network,
    const quic::QuicSocketAddress& peer_address,
    ProbingCallback probing_callback) {
  if (!session_pool_) {
    task_runner_->PostTask(
        FROM_HERE, base::BindOnce(std::move(probing_callback),
                                  ProbingResult::DISABLED_WITH_IDLE_SESSION));
    return;
  }

  CHECK_NE(handles::kInvalidNetworkHandle, network);

  if (!migrate_idle_session_ && !HasActiveRequestStreams()) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause, QuicMigrationAttemptIneligibleReason::kIdleSession);
    LogMigrationFailure(connection_id(), "No active streams");
    CloseSessionOnErrorLater(
        ERR_NETWORK_CHANGED,
        quic::QUIC_CONNECTION_MIGRATION_NO_MIGRATABLE_STREAMS,
        quic::ConnectionCloseBehavior::SEND_CONNECTION_CLOSE_PACKET);
    task_runner_->PostTask(
        FROM_HERE, base::BindOnce(std::move(probing_callback),
                                  ProbingResult::DISABLED_WITH_IDLE_SESSION));
    return;
  }

  if (migrate_idle_session_ && CheckIdleTimeExceedsIdleMigrationPeriod()) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause,
        QuicMigrationAttemptIneligibleReason::kIdleMigrationPeriodExceeded);
    task_runner_->PostTask(
        FROM_HERE, base::BindOnce(std::move(probing_callback),
                                  ProbingResult::DISABLED_WITH_IDLE_SESSION));
    return;
  }

  if (connection_migration_disabled_) {
    QuicMigrationAttemptContext::RecordIneligible(
        migration_cause,
        QuicMigrationAttemptIneligibleReason::kDisabledByServer);
    DVLOG(1) << "Client disables probing network with connection migration "
             << "disabled by config";
    LogMigrationFailure(connection_id(), "Migration disabled by config");
    task_runner_->PostTask(FROM_HERE,
                           base::BindOnce(std::move(probing_callback),
                                          ProbingResult::DISABLED_BY_CONFIG));
    return;
  }

  StartProbing(migration_cause, network, peer_address,
               std::move(probing_callback));
}

void QuicChromiumClientSession::CreateContextForMultiPortPath(
    std::unique_ptr<quic::MultiPortPathContextObserver> context_observer) {
  // Create and configure socket on default network
  // TODO(crbug.com/518753285): Once we no longer bindToNetwork via
  // `ConnectAndConfigureSocket`, bind the socket via this `CreateSocket` call,
  // by passing in `default_network_` instead of
  // `handles::kInvalidNetworkHandle`.
  std::unique_ptr<DatagramClientSocket> probing_socket =
      session_pool_->CreateSocket(handles::kInvalidNetworkHandle,
                                  net_log_.net_log(), net_log_.source());
  DatagramClientSocket* probing_socket_ptr = probing_socket.get();

  RecordUnusedConnectionIdsAtMigrationAttempt();

  auto attempt_context = std::make_unique<QuicMigrationAttemptContext>(
      QuicMigrationAttemptCause::kMultiPortPath, default_network_,
      default_network_, peer_address(),
      std::make_unique<QuicChromiumPacketReader>(
          std::move(probing_socket), clock_, this, yield_after_packets_,
          yield_after_duration_, net_log_),
      std::make_unique<QuicChromiumPacketWriter>(probing_socket_ptr,
                                                 task_runner_),
      CreateSessionAliveCallback(), IsGoogleHost(session_key_.host()));

  if (base::FeatureList::IsEnabled(net::features::kAsyncMultiPortPath)) {
    QuicSessionPool::ConnectAndConfigureCallback configure_callback =
        base::BindOnce(
            &QuicChromiumClientSession::FinishCreateContextForMultiPortPath,
            weak_factory_.GetWeakPtr(), std::move(context_observer),
            std::move(attempt_context));
    session_pool_->ConnectAndConfigureSocket(
        std::move(configure_callback), probing_socket_ptr,
        ToIPEndPoint(peer_address()), default_network_,
        session_key_.socket_tag());
    return;
  }

  if (session_pool_->ConfigureSocket(
          probing_socket_ptr, ToIPEndPoint(peer_address()), default_network_,
          session_key_.socket_tag()) != OK) {
    // TODO(crbug.com/569884901): We should report this to
    // OnMultiPortPathContextAvailable, like we do for the async case.
    // Similarly, we should also report the failure to `attempt_context`.
    return;
  }

  FinishCreateContextForMultiPortPath(std::move(context_observer),
                                      std::move(attempt_context), OK,
                                      /*error_step=*/std::nullopt);
}

void QuicChromiumClientSession::FinishCreateContextForMultiPortPath(
    std::unique_ptr<quic::MultiPortPathContextObserver> context_observer,
    std::unique_ptr<QuicMigrationAttemptContext> context,
    int rv,
    std::optional<QuicSocketConfigStep> error_step) {
  if (rv != OK) {
    CHECK(error_step.has_value());
    context->SetSocketConfigFailure(*error_step, rv);
    context_observer->OnMultiPortPathContextAvailable(nullptr);
    return;
  }

  context->reader()->StartReading();
  path_validation_writer_delegate_.set_network(default_network_);
  path_validation_writer_delegate_.set_peer_address(peer_address());
  context->writer()->set_delegate(&path_validation_writer_delegate_);
  IPEndPoint local_address;
  context->reader()->socket()->GetLocalAddress(&local_address);
  context_observer->OnMultiPortPathContextAvailable(
      std::make_unique<QuicChromiumPathValidationContext>(
          ToQuicSocketAddress(local_address), std::move(context)));
}

void QuicChromiumClientSession::MigrateToMultiPortPath(
    std::unique_ptr<quic::QuicPathValidationContext> context) {
  DCHECK_NE(nullptr, context);
  auto migration_context =
      QuicChromiumPathValidationContext::ReleaseMigrationContext(
          std::move(context));
  // Remove |this| as the old packet writer's delegate. Write error on old
  // writers will be ignored.
  // Set |this| to listen on socket write events on the packet writer
  // that was used for probing.
  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->set_delegate(nullptr);
  migration_context->writer()->set_delegate(this);

  if (!CommitMigration(std::move(migration_context))) {
    return;
  }
  num_migrations_++;
}

void QuicChromiumClientSession::StartProbing(
    QuicMigrationAttemptCause migration_cause,
    handles::NetworkHandle network,
    const quic::QuicSocketAddress& peer_address,
    ProbingCallback probing_callback) {
  // Check if probing manager is probing the same path.
  // TODO(crbug.com/580868331): Restructure probe tracking. This currently
  // treats any IPv6 probe on `network` as a duplicate of an in-flight IPv4
  // fallback probe, regardless of its migration cause or peer address.
  auto* existing_context = static_cast<QuicChromiumPathValidationContext*>(
      connection()->GetPathValidationContext());
  if (existing_context && existing_context->network() == network &&
      (existing_context->peer_address() == peer_address ||
       (peer_address.host().IsIPv6() &&
        fallback_ipv4_peer_address_.has_value() &&
        existing_context->peer_address() == *fallback_ipv4_peer_address_))) {
    task_runner_->PostTask(FROM_HERE,
                           base::BindOnce(std::move(probing_callback),
                                          ProbingResult::DISABLED_BY_CONFIG));
    return;
  }

  StartProbing(
      CreateMigrationAttemptContext(migration_cause, network, peer_address),
      std::move(probing_callback));
}

void QuicChromiumClientSession::StartProbing(
    std::unique_ptr<QuicMigrationAttemptContext> context,
    ProbingCallback probing_callback) {
  CHECK(context);
  CHECK(session_pool_);

  DatagramClientSocket* probing_socket_ptr = context->reader()->socket();
  IPEndPoint peer_address = ToIPEndPoint(context->target_peer_address());
  handles::NetworkHandle network = context->target_network();
  QuicMigrationAttemptCause migration_cause = context->cause();

  QuicSessionPool::ConnectAndConfigureCallback configure_callback =
      base::BindOnce(&QuicChromiumClientSession::FinishStartProbing,
                     weak_factory_.GetWeakPtr(), std::move(probing_callback),
                     std::move(context));

  if (migration_cause != QuicMigrationAttemptCause::kUnknown &&
      !MidMigrationCallbackForTesting().is_null()) {
    std::move(MidMigrationCallbackForTesting()).Run();  // IN-TEST
  }

  session_pool_->ConnectAndConfigureSocket(std::move(configure_callback),
                                           probing_socket_ptr, peer_address,
                                           network, session_key_.socket_tag());
}

void QuicChromiumClientSession::FinishStartProbing(
    ProbingCallback probing_callback,
    std::unique_ptr<QuicMigrationAttemptContext> context,
    int rv,
    std::optional<QuicSocketConfigStep> error_step) {
  if (rv != OK) {
    CHECK(error_step.has_value());
    if (CanFallbackToIpv4OnConnectError(*context, rv, *error_step)) {
      StartProbing(CreateV6ToV4FallbackContext(std::move(context),
                                               *fallback_ipv4_peer_address_),
                   std::move(probing_callback));
      return;
    }
    context->SetSocketConfigFailure(*error_step, rv);
    LogMigrationFailure(connection_id(), "Socket configuration failed");
    task_runner_->PostTask(FROM_HERE,
                           base::BindOnce(std::move(probing_callback),
                                          ProbingResult::INTERNAL_ERROR));

    return;
  }

  if (context->is_v6_to_v4_fallback()) {
    connection()->AddKnownServerAddress(context->target_peer_address());
  }

  QuicMigrationAttemptCause cause = context->cause();
  // If a probe is currently in flight, explicitly cancel it with its
  // superseding cause before ValidatePath() starts the new one.
  MaybeCancelAnyInFlightProbe(cause);

  context->reader()->StartReading();
  path_validation_writer_delegate_.set_network(context->target_network());
  path_validation_writer_delegate_.set_peer_address(
      context->target_peer_address());
  context->writer()->set_delegate(&path_validation_writer_delegate_);
  IPEndPoint local_address;
  context->reader()->socket()->GetLocalAddress(&local_address);

  auto path_validation_context =
      std::make_unique<QuicChromiumPathValidationContext>(
          ToQuicSocketAddress(local_address), std::move(context));
  switch (cause) {
    case QuicMigrationAttemptCause::kChangePortOnPathDegrading:
      ValidatePath(
          std::move(path_validation_context),
          std::make_unique<PortMigrationValidationResultDelegate>(this),
          quic::PathValidationReason::kPortMigration);
      break;
    case QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable:
      ValidatePath(
          std::move(path_validation_context),
          std::make_unique<ServerPreferredAddressValidationResultDelegate>(
              this),
          quic::PathValidationReason::kServerPreferredAddressMigration);
      break;
    default:
      ValidatePath(
          std::move(path_validation_context),
          std::make_unique<ConnectionMigrationValidationResultDelegate>(this),
          quic::PathValidationReason::kConnectionMigration);
      break;
  }

  task_runner_->PostTask(FROM_HERE, base::BindOnce(std::move(probing_callback),
                                                   ProbingResult::PENDING));
}

void QuicChromiumClientSession::StartMigrateBackToDefaultNetworkTimer(
    QuicMigrationAttemptCause migration_cause,
    base::TimeDelta delay) {
  if (current_migration_cause_ !=
      QuicMigrationAttemptCause::kOnNetworkMadeDefault) {
    current_migration_cause_ =
        QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork;
  }

  CancelMigrateBackToDefaultNetworkTimer();
  // Post a task to try migrate back to default network after |delay|.
  migrate_back_to_default_timer_.Start(
      FROM_HERE, delay,
      base::BindOnce(
          &QuicChromiumClientSession::MaybeRetryMigrateBackToDefaultNetwork,
          weak_factory_.GetWeakPtr(), migration_cause));
}

void QuicChromiumClientSession::CancelMigrateBackToDefaultNetworkTimer() {
  retry_migrate_back_count_ = 0;
  migrate_back_to_default_timer_.Stop();
}

void QuicChromiumClientSession::TryMigrateBackToDefaultNetwork(
    QuicMigrationAttemptCause migration_cause,
    base::TimeDelta timeout) {
  if (default_network_ == handles::kInvalidNetworkHandle) {
    DVLOG(1) << "Default network is not connected";
    return;
  }

  net_log_.AddEventWithInt64Params(
      NetLogEventType::QUIC_CONNECTION_MIGRATION_ON_MIGRATE_BACK, "retry_count",
      retry_migrate_back_count_);
  // Start probe default network immediately, if manager is probing
  // the same network, this will be a no-op. Otherwise, previous probe
  // will be cancelled and manager starts to probe |default_network_|
  // immediately.
  MaybeStartProbing(
      migration_cause, default_network_, peer_address(),
      base::BindOnce(
          &QuicChromiumClientSession::FinishTryMigrateBackToDefaultNetwork,
          weak_factory_.GetWeakPtr(), migration_cause, timeout));
}

void QuicChromiumClientSession::FinishTryMigrateBackToDefaultNetwork(
    QuicMigrationAttemptCause migration_cause,
    base::TimeDelta timeout,
    ProbingResult result) {
  if (result != ProbingResult::PENDING) {
    // Session is not allowed to migrate, mark session as going away, cancel
    // migrate back to default timer.
    MarkGoingAway();
    CancelMigrateBackToDefaultNetworkTimer();
    return;
  }

  retry_migrate_back_count_++;
  migrate_back_to_default_timer_.Start(
      FROM_HERE, timeout,
      base::BindOnce(
          &QuicChromiumClientSession::MaybeRetryMigrateBackToDefaultNetwork,
          weak_factory_.GetWeakPtr(), migration_cause));
}

void QuicChromiumClientSession::MaybeRetryMigrateBackToDefaultNetwork(
    QuicMigrationAttemptCause migration_cause) {
  base::TimeDelta retry_migrate_back_timeout =
      base::Seconds(UINT64_C(1) << retry_migrate_back_count_);
  if (pending_migrate_session_on_write_error_) {
    StartMigrateBackToDefaultNetworkTimer(migration_cause, base::TimeDelta());
    return;
  }
  if (default_network_ == GetCurrentNetwork()) {
    // If session has been back on the default already by other direct
    // migration attempt, cancel migrate back now.
    CancelMigrateBackToDefaultNetworkTimer();
    return;
  }
  if (retry_migrate_back_timeout > max_time_on_non_default_network_) {
    // Mark session as going away to accept no more streams.
    MarkGoingAway();
    return;
  }
  TryMigrateBackToDefaultNetwork(migration_cause, retry_migrate_back_timeout);
}

bool QuicChromiumClientSession::CheckIdleTimeExceedsIdleMigrationPeriod() {
  if (!migrate_idle_session_) {
    return false;
  }

  if (HasActiveRequestStreams()) {
    return false;
  }

  // There are no active/drainning streams, check the last stream's finish time.
  if (tick_clock_->NowTicks() - most_recent_stream_close_time_ <
      idle_migration_period_) {
    // Still within the idle migration period.
    return false;
  }

  LogMigrationFailure(connection_id(), "Idle migration period exceeded");
  CloseSessionOnErrorLater(ERR_NETWORK_CHANGED, quic::QUIC_NETWORK_IDLE_TIMEOUT,
                           quic::ConnectionCloseBehavior::SILENT_CLOSE);
  return true;
}

void QuicChromiumClientSession::ResetNonMigratableStreams() {
  // TODO(zhongyi): may close non-migratable draining streams as well to avoid
  // sending additional data on alternate networks.
  PerformActionOnActiveStreams([](quic::QuicStream* stream) {
    if (!static_cast<QuicChromiumClientStreamBase*>(stream)
             ->CanMigrateToCellularNetwork()) {
      // Close the stream in both direction by resetting the stream.
      // TODO(zhongyi): use a different error code to reset streams for
      // connection migration.
      stream->Reset(quic::QUIC_STREAM_CANCELLED);
    }
    return true;
  });
}

void QuicChromiumClientSession::LogMetricsOnNetworkDisconnected() {
  if (most_recent_path_degrading_timestamp_ != base::TimeTicks()) {
    most_recent_network_disconnected_timestamp_ = tick_clock_->NowTicks();
    base::TimeDelta degrading_duration =
        most_recent_network_disconnected_timestamp_ -
        most_recent_path_degrading_timestamp_;
    UMA_HISTOGRAM_CUSTOM_TIMES(
        "Net.QuicNetworkDegradingDurationTillDisconnected", degrading_duration,
        base::Milliseconds(1), base::Minutes(10), 100);
  }
  if (most_recent_write_error_timestamp_ != base::TimeTicks()) {
    base::TimeDelta write_error_to_disconnection_gap =
        most_recent_network_disconnected_timestamp_ -
        most_recent_write_error_timestamp_;
    UMA_HISTOGRAM_CUSTOM_TIMES(
        "Net.QuicNetworkGapBetweenWriteErrorAndDisconnection",
        write_error_to_disconnection_gap, base::Milliseconds(1),
        base::Minutes(10), 100);
    base::UmaHistogramSparse("Net.QuicSession.WriteError.NetworkDisconnected",
                             -most_recent_write_error_);
    most_recent_write_error_ = 0;
    most_recent_write_error_timestamp_ = base::TimeTicks();
  }
}

void QuicChromiumClientSession::LogMetricsOnNetworkMadeDefault() {
  if (most_recent_path_degrading_timestamp_ != base::TimeTicks()) {
    if (most_recent_network_disconnected_timestamp_ != base::TimeTicks()) {
      // NetworkDiscconected happens before NetworkMadeDefault, the platform
      // is dropping WiFi.
      base::TimeTicks now = tick_clock_->NowTicks();
      base::TimeDelta disconnection_duration =
          now - most_recent_network_disconnected_timestamp_;
      base::TimeDelta degrading_duration =
          now - most_recent_path_degrading_timestamp_;
      UMA_HISTOGRAM_CUSTOM_TIMES("Net.QuicNetworkDisconnectionDuration",
                                 disconnection_duration, base::Milliseconds(1),
                                 base::Minutes(10), 100);
      UMA_HISTOGRAM_CUSTOM_TIMES(
          "Net.QuicNetworkDegradingDurationTillNewNetworkMadeDefault",
          degrading_duration, base::Milliseconds(1), base::Minutes(10), 100);
      most_recent_network_disconnected_timestamp_ = base::TimeTicks();
    }
    most_recent_path_degrading_timestamp_ = base::TimeTicks();
  }
}

void QuicChromiumClientSession::LogMigrationFailure(
    quic::QuicConnectionId connection_id,
    const char* reason) {
  NetLogEventType event_type =
      NetLogEventType::QUIC_CONNECTION_MIGRATION_FAILURE;
  if (current_migration_cause_ ==
      QuicMigrationAttemptCause::kChangePortOnPathDegrading) {
    event_type = NetLogEventType::QUIC_PORT_MIGRATION_FAILURE;
  } else if (current_migration_cause_ ==
             QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable) {
    event_type =
        NetLogEventType::QUIC_FAILED_TO_VALIDATE_SERVER_PREFERRED_ADDRESS;
  }

  net_log_.AddEvent(event_type, [&] {
    return NetLogQuicMigrationFailureParams(connection_id, reason);
  });

  current_migration_cause_ = QuicMigrationAttemptCause::kUnknown;
}

void QuicChromiumClientSession::LogMigrationSuccess(
    quic::QuicConnectionId connection_id) {
  NetLogEventType event_type =
      NetLogEventType::QUIC_CONNECTION_MIGRATION_SUCCESS;
  if (current_migration_cause_ ==
      QuicMigrationAttemptCause::kChangePortOnPathDegrading) {
    event_type = NetLogEventType::QUIC_PORT_MIGRATION_SUCCESS;
  } else if (current_migration_cause_ ==
             QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable) {
    event_type =
        NetLogEventType::QUIC_SUCCESSFULLY_MIGRATED_TO_SERVER_PREFERRED_ADDRESS;
  }

  net_log_.AddEvent(event_type, [&] {
    return NetLogQuicMigrationSuccessParams(connection_id);
  });

  current_migration_cause_ = QuicMigrationAttemptCause::kUnknown;
}

void QuicChromiumClientSession::LogPathValidationFailure(
    QuicChromiumPathValidationContext* context) {
  connection()->OnPathValidationFailureAtClient(
      /*is_multi_port=*/false, *context);
  // Note that socket, packet writer, and packet reader in |context| will be
  // discarded.
  const char* reason = "Unknown";
  using enum quic::PathValidationFailure::Reason;

  CHECK(context->migration_context());
  QuicMigrationAttemptContext* migration_context = context->migration_context();

  const auto failure_reason = context->failure_reason().value_or(kUnknown);
  switch (failure_reason) {
    case kUnknown:
      // This should never happen. We should CHECK-fail, but we're not 100%
      // certain yet that it won't happen in production. Consider CHECK-failing
      // once confirmed via metrics.
      reason = "Unknown";
      migration_context->SetFailure(
          QuicMigrationAttemptFailureReason::kProbeUnknownFailure);
      break;
    case kNoAvailableConnectionId:
      reason = "No unused server connection ID";
      migration_context->SetFailure(
          QuicMigrationAttemptFailureReason::kNoUnusedConnectionId);
      break;
    case kWriterError:
      reason = "Probing socket write error";
      migration_context->SetFailure(
          QuicMigrationAttemptFailureReason::kProbeWriteError);
      break;
    case kStatelessReset:
      reason = "Received Stateless Reset";
      migration_context->SetFailure(
          QuicMigrationAttemptFailureReason::kStatelessReset);
      break;
    case kNewerValidationOnNetworkConnected:
    case kNewerValidationOnNetworkDisconnected:
    case kNewerValidationOnWriteError:
    case kNewerValidationOnNetworkMadeDefault:
    case kNewerValidationOnMigrateBackToDefaultNetwork:
    case kNewerValidationOnChangeNetworkOnPathDegrading:
    case kNewerValidationOnChangePortOnPathDegrading:
    case kNewerValidationOnNewNetworkConnectedPostPathDegrading:
    case kNewerValidationOnServerPreferredAddressAvailable:
    case kNewerValidationOnMultiPortPath:
    case kNewerValidation:
      reason = "New migration, canceling old validation";
      migration_context->SetSuperseded(
          QuicheFailureReasonToChromiumMigrationCause(failure_reason));
      break;
    case kRetryTimeout:
      reason = "Retry Timeout";
      migration_context->SetFailure(
          QuicMigrationAttemptFailureReason::kProbeTimeout);
      break;
    case kNotConnected:
      reason = "Disconnecting, abandoning validation";
      migration_context->SetIneligible(
          QuicMigrationAttemptIneligibleReason::kDisconnectedDuringProbing);
      break;
  }

  // TODO(crbug.com/539527142): connection_id() returns the default path server
  // connection ID. It might be more correct to use the alternate path
  // connection ID. Add the probe connection ID to the Path Validation Context,
  // or add a member to QuicConnection to return the alternate path connection
  // ID.
  LogProbeFailure(context->network(), context->peer_address());
  LogMigrationFailure(connection_id(), reason);
}

base::DictValue QuicChromiumClientSession::GetInfoAsValue(
    const std::set<HostPortPair>& aliases) {
  base::DictValue dict;
  dict.Set("version", ParsedQuicVersionToString(connection()->version()));
  dict.Set("open_streams", static_cast<int>(GetNumActiveStreams()));

  base::ListValue stream_list;
  auto* stream_list_ptr = &stream_list;

  PerformActionOnActiveStreams([stream_list_ptr](quic::QuicStream* stream) {
    stream_list_ptr->Append(base::NumberToString(stream->id()));
    return true;
  });

  dict.Set("active_streams", std::move(stream_list));

  dict.Set("total_streams", static_cast<int>(num_total_streams_));
  dict.Set("peer_address", peer_address().ToString());
  dict.Set("network_anonymization_key",
           session_key_.network_anonymization_key().ToDebugString());
  dict.Set("connection_id", connection_id().ToString());
  if (!connection()->client_connection_id().IsEmpty()) {
    dict.Set("client_connection_id",
             connection()->client_connection_id().ToString());
  }
  dict.Set("connected", connection()->connected());
  const quic::QuicConnectionStats& stats = connection()->GetStats();
  dict.Set("packets_sent", static_cast<int>(stats.packets_sent));
  dict.Set("packets_received", static_cast<int>(stats.packets_received));
  dict.Set("packets_lost", static_cast<int>(stats.packets_lost));
  SSLInfo ssl_info;

  base::ListValue alias_list;
  for (const auto& alias : aliases) {
    alias_list.Append(alias.ToString());
  }
  dict.Set("aliases", std::move(alias_list));

  return dict;
}

bool QuicChromiumClientSession::gquic_zero_rtt_disabled() const {
  if (!session_pool_) {
    return false;
  }
  return session_pool_->gquic_zero_rtt_disabled();
}

std::unique_ptr<QuicChromiumClientSession::Handle>
QuicChromiumClientSession::CreateHandle(url::SchemeHostPort destination) {
  return std::make_unique<QuicChromiumClientSession::Handle>(
      weak_factory_.GetWeakPtr(), std::move(destination));
}

bool QuicChromiumClientSession::OnReadError(
    int result,
    const DatagramClientSocket* socket) {
  DCHECK(socket != nullptr);
  base::UmaHistogramSparse("Net.QuicSession.ReadError.AnyNetwork", -result);
  if (socket != GetDefaultSocket()) {
    DVLOG(1) << "Ignoring read error " << ErrorToString(result)
             << " on old socket";
    base::UmaHistogramSparse("Net.QuicSession.ReadError.OtherNetworks",
                             -result);
    // Ignore read errors from sockets that are not affecting the current
    // network, i.e., sockets that are no longer active and probing socket.
    // TODO(jri): Maybe clean up old sockets on error.
    return false;
  }

  if (ignore_read_error_) {
    DVLOG(1) << "Ignoring read error " << ErrorToString(result)
             << " during pending migration";
    // Ignore read errors during pending migration. Connection will be closed if
    // pending migration failed or timed out.
    base::UmaHistogramSparse("Net.QuicSession.ReadError.PendingMigration",
                             -result);
    return false;
  }

  base::UmaHistogramSparse("Net.QuicSession.ReadError.CurrentNetwork", -result);
  if (OneRttKeysAvailable()) {
    base::UmaHistogramSparse(
        "Net.QuicSession.ReadError.CurrentNetwork.HandshakeConfirmed", -result);
  }

  DVLOG(1) << "Closing session on read error " << ErrorToString(result);
  connection()->CloseConnection(quic::QUIC_PACKET_READ_ERROR,
                                ErrorToString(result),
                                quic::ConnectionCloseBehavior::SILENT_CLOSE);
  return false;
}

bool QuicChromiumClientSession::OnPacket(
    const quic::QuicReceivedPacket& packet,
    const quic::QuicSocketAddress& local_address,
    const quic::QuicSocketAddress& peer_address) {
  const bool is_from_default_reader =
      packet_readers_.back()->TakeIsDispatchingPacket();
  packet_decrypted_in_current_datagram_ = false;
  ProcessUdpPacket(local_address, peer_address, packet);
  if (!connection()->connected()) {
    NotifyFactoryOfSessionClosedLater();
    return false;
  }
  // With emulated connect, the pool learns its local address from datagrams
  // that were authenticated and arrived on the session's default socket. Each
  // session only reports when its own local address changes (or the pool has
  // none), so that concurrent sessions with different local addresses don't
  // repeatedly overwrite each other.
  if (is_from_default_reader && packet_decrypted_in_current_datagram_ &&
      ShouldUpdateSessionPoolLocalAddress() &&
      (local_address != last_reported_local_address_ ||
       !session_pool_->has_local_address())) {
    last_reported_local_address_ = local_address;
    session_pool_->OnDatagramReceived(local_address);
  }
  return true;
}

quic::QuicConnection* QuicChromiumClientSession::GetQuicConnection() {
  return connection();
}

void QuicChromiumClientSession::NotifyFactoryOfSessionGoingAway() {
  going_away_ = true;
  if (session_pool_) {
    session_pool_->OnSessionGoingAway(this);
  }
  MaybeCloseGoingAwaySession();
}

void QuicChromiumClientSession::MaybeCloseGoingAwaySession() {
  if (!going_away_ || close_if_idle_pending_ || !connection()->connected() ||
      HasActiveRequestStreams() ||
      !base::FeatureList::IsEnabled(
          features::kQuicCloseGoingAwayIdleSessions)) {
    return;
  }
  close_if_idle_pending_ = true;
  task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&QuicChromiumClientSession::CloseIfGoingAwayAndIdle,
                     weak_factory_.GetWeakPtr()));
}

void QuicChromiumClientSession::CloseIfGoingAwayAndIdle() {
  close_if_idle_pending_ = false;
  if (!going_away_ || !connection()->connected() || HasActiveRequestStreams()) {
    return;
  }
  connection()->CloseConnection(
      quic::QUIC_PEER_GOING_AWAY, "Going away with no active streams",
      quic::ConnectionCloseBehavior::SEND_CONNECTION_CLOSE_PACKET);
}

void QuicChromiumClientSession::NotifyFactoryOfSessionClosedLater() {
  // The underlying connection is already closed; clear any wait-for-new-network
  // state and stop the timer so neither `OnMigrationTimeout` nor
  // `OnNetworkConnected` can act on a closed connection before the posted
  // `NotifyFactoryOfSessionClosed` task destroys the session.
  ResetWaitForNewNetworkState(/*superseded_by_cause=*/std::nullopt);
  going_away_ = true;
  DCHECK_EQ(0u, GetNumActiveStreams());
  DCHECK(!connection()->connected());
  task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&QuicChromiumClientSession::NotifyFactoryOfSessionClosed,
                     weak_factory_.GetWeakPtr()));
}

void QuicChromiumClientSession::NotifyFactoryOfSessionClosed() {
  going_away_ = true;
  DCHECK_EQ(0u, GetNumActiveStreams());
  // Will delete |this|.
  if (session_pool_) {
    session_pool_->OnSessionClosed(this);
  }
}

bool QuicChromiumClientSession::ShouldUpdateSessionPoolLocalAddress() const {
  // Only sessions that are known to be using the pool's current network may
  // update the pool's local address. A session whose socket was created before
  // the most recent IP address change, or (where network handles are
  // supported) whose current network is not the default network, may be bound
  // to an old network. A session with a target network is bound to that
  // network, which may not be the default network, and GetCurrentNetwork()
  // doesn't reflect that because such sessions never migrate.
  //
  // Proxied sessions never update the local address, because their datagrams
  // arrive over the proxy stream rather than a socket bound to the current
  // network. Note that if QUIC proxy support ever ships, a proxied session
  // carried over a session from before a network change can still call
  // set_has_quic_ever_worked_on_current_network(true), as it could before
  // emulated connect.
  return session_pool_ && session_pool_->emulated_connect_for_quic() &&
         session_key_.proxy_chain().is_direct() &&
         session_key_.target_network() == handles::kInvalidNetworkHandle &&
         OneRttKeysAvailable() && !going_away_ &&
         ip_address_change_generation_ ==
             session_pool_->ip_address_change_count() &&
         GetCurrentNetwork() == default_network_;
}

void QuicChromiumClientSession::OnCryptoHandshakeComplete() {
  if (session_pool_) {
    session_pool_->set_has_quic_ever_worked_on_current_network(true);
  }

  // Update |connect_end| only when handshake is confirmed. This should also
  // take care of any failed 0-RTT request.
  connect_timing_.connect_end = tick_clock_->NowTicks();
  DCHECK_LE(connect_timing_.connect_start, connect_timing_.connect_end);
  base::TimeDelta handshake_confirmed_time =
      connect_timing_.connect_end - connect_timing_.connect_start;
  UMA_HISTOGRAM_TIMES("Net.QuicSession.HandshakeConfirmedTime",
                      handshake_confirmed_time);

  const SSL* ssl = crypto_stream_->GetSsl();
  if (SSL_server_sent_requested_padding(ssl)) {
    UMA_HISTOGRAM_TIMES("Net.QuicSession.HandshakeConfirmedTime.ServerPadding",
                        handshake_confirmed_time);
  }

  DCHECK(connection()->version().IsIetfQuic());
  if (const uint16_t key_exchange_group =
          crypto_stream_->crypto_negotiated_params().key_exchange_group;
      key_exchange_group != 0) {
    base::UmaHistogramSparse("Net.QuicSession.KeyExchangeGroup",
                             key_exchange_group);
  }

  base::UmaHistogramEnumeration("Net.QuicSession.HandshakeDetails",
                                GetSSLHandshakeDetails(ssl));

  // Indicate that the handshake is complete so that we can safely send pings
  // to the peer.
  crypto_handshake_complete_ = true;

  net_log_.AddEvent(
      NetLogEventType::QUIC_SESSION_CRYPTO_HANDSHAKE_COMPLETE, [&] {
        return base::DictValue().Set(
            "received_server_padding",
            SSL_server_sent_requested_padding(crypto_stream_->GetSsl()) == 1);
      });

  // We explicitly kick off pings here, since we do not want to ping when there
  // are no available encrypters available.
  if (enable_periodic_ping_) {
    connection()->SendPing();
  }

  // Also record the handshake time when ECH was advertised in DNS. The ECH
  // experiment does not change DNS behavior, so this measures the same servers
  // in both experiment and control groups.
  if (!ech_config_list_.empty()) {
    UMA_HISTOGRAM_TIMES("Net.QuicSession.HandshakeConfirmedTime.ECH",
                        handshake_confirmed_time);
  }

  // Track how long it has taken to finish handshake after we have finished
  // DNS host resolution.
  if (!connect_timing_.domain_lookup_end.is_null()) {
    UMA_HISTOGRAM_TIMES(
        "Net.QuicSession.HostResolution.HandshakeConfirmedTime",
        tick_clock_->NowTicks() - connect_timing_.domain_lookup_end);
  }

  auto it = handles_.begin();
  while (it != handles_.end()) {
    Handle* handle = *it;
    ++it;
    handle->OnCryptoHandshakeConfirmed();
  }

  NotifyRequestsOfConfirmation(OK);
  // Attempt to migrate back to the default network after handshake has been
  // confirmed if the session is not created on the default network.
  if (migrate_session_on_network_change_v2_ &&
      default_network_ != handles::kInvalidNetworkHandle &&
      session_key_.proxy_chain().is_direct() &&
      GetCurrentNetwork() != default_network_) {
    current_migration_cause_ =
        QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork;
    StartMigrateBackToDefaultNetworkTimer(
        QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork,
        base::Seconds(kMinRetryTimeForDefaultNetworkSecs));
  }
}

void QuicChromiumClientSession::MaybeMigrateWithoutProbing(
    QuicMigrationAttemptCause migration_cause,
    handles::NetworkHandle network,
    const quic::QuicSocketAddress& peer_address,
    bool close_session_on_error,
    MigrationCallback migration_callback) {
  quic_connection_migration_attempted_ = true;
  quic_connection_migration_successful_ = false;
  if (!session_pool_) {
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&QuicChromiumClientSession::DoMigrationCallback,
                       weak_factory_.GetWeakPtr(),
                       std::move(migration_callback),
                       MigrationResult::FAILURE));
    return;
  }

  if (network != handles::kInvalidNetworkHandle) {
    // Query HasActiveRequestStreams before and after resetting non-migratable
    // streams. This allows us to distinguish between sessions that are not
    // eligible for migration because they have no active streams to begin with
    // vs. those that only have active non-migratable ones.
    QuicMigrationAttemptIneligibleReason ineligible_reason =
        !HasActiveRequestStreams()
            ? QuicMigrationAttemptIneligibleReason::kIdleSession
            : QuicMigrationAttemptIneligibleReason::kOnlyNonMigratableStreams;
    ResetNonMigratableStreams();
    if (!migrate_idle_session_ && !HasActiveRequestStreams()) {
      QuicMigrationAttemptContext::RecordIneligible(migration_cause,
                                                    ineligible_reason);
      task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&QuicChromiumClientSession::DoMigrationCallback,
                         weak_factory_.GetWeakPtr(),
                         std::move(migration_callback),
                         MigrationResult::FAILURE));
      // If idle sessions can not be migrated, close the session if needed.
      if (close_session_on_error) {
        CloseSessionOnErrorLater(
            ERR_NETWORK_CHANGED,
            quic::QUIC_CONNECTION_MIGRATION_NO_MIGRATABLE_STREAMS,
            quic::ConnectionCloseBehavior::SILENT_CLOSE);
      }
      return;
    }
  }

  if (base::FeatureList::IsEnabled(
          features::kQuicAlwaysCancelPreExistingProbingOnMigration)) {
    // For immediate migrations, cancel any in-flight probe before starting
    // asynchronous socket configuration for the new path. This way we prevent
    // an in-flight probe from completing and committing another migration
    // while `ConnectAndConfigureSocket` is in flight.
    MaybeCancelAnyInFlightProbe(migration_cause);
  }

  MigrateWithoutProbing(
      CreateMigrationAttemptContext(migration_cause, network, peer_address),
      close_session_on_error, std::move(migration_callback));
}

std::unique_ptr<QuicMigrationAttemptContext>
QuicChromiumClientSession::CreateMigrationAttemptContext(
    QuicMigrationAttemptCause cause,
    handles::NetworkHandle target_network,
    const quic::QuicSocketAddress& target_peer_address) {
  CHECK(session_pool_);
  // Create socket on `target_network`.
  // TODO(crbug.com/518753285): Once we no longer bindToNetwork via
  // `ConnectAndConfigureSocket`, bind the socket via this `CreateSocket` call,
  // by passing in `target_network` instead of `handles::kInvalidNetworkHandle`.
  std::unique_ptr<DatagramClientSocket> socket = session_pool_->CreateSocket(
      handles::kInvalidNetworkHandle, net_log_.net_log(), net_log_.source());
  DatagramClientSocket* socket_ptr = socket.get();
  RecordUnusedConnectionIdsAtMigrationAttempt();
  return std::make_unique<QuicMigrationAttemptContext>(
      cause, GetCurrentNetwork(), target_network, target_peer_address,
      std::make_unique<QuicChromiumPacketReader>(
          std::move(socket), clock_, this, yield_after_packets_,
          yield_after_duration_, net_log_),
      std::make_unique<QuicChromiumPacketWriter>(socket_ptr, task_runner_),
      CreateSessionAliveCallback(), IsGoogleHost(session_key_.host()));
}

void QuicChromiumClientSession::MigrateWithoutProbing(
    std::unique_ptr<QuicMigrationAttemptContext> migration_context,
    bool close_session_on_error,
    MigrationCallback migration_callback) {
  CHECK(migration_context);
  CHECK(session_pool_);

  DVLOG(1) << "Force blocking the packet writer";
  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->set_force_write_blocked(true);
  DatagramClientSocket* socket_ptr = migration_context->reader()->socket();
  IPEndPoint peer_address =
      ToIPEndPoint(migration_context->target_peer_address());
  handles::NetworkHandle network = migration_context->target_network();
  QuicSessionPool::ConnectAndConfigureCallback connect_callback =
      base::BindOnce(&QuicChromiumClientSession::FinishMigrateWithoutProbing,
                     weak_factory_.GetWeakPtr(), std::move(migration_context),
                     close_session_on_error, std::move(migration_callback));

  if (!MidMigrationCallbackForTesting().is_null()) {
    std::move(MidMigrationCallbackForTesting()).Run();  // IN-TEST
  }

  session_pool_->ConnectAndConfigureSocket(std::move(connect_callback),
                                           socket_ptr, peer_address, network,
                                           session_key_.socket_tag());
}

std::unique_ptr<QuicMigrationAttemptContext>
QuicChromiumClientSession::CreateV6ToV4FallbackContext(
    std::unique_ptr<QuicMigrationAttemptContext> ipv6_context,
    const quic::QuicSocketAddress& fallback_ipv4_peer_address) {
  CHECK(session_pool_);
  // Create socket on `ipv6_context->target_network()`.
  // TODO(crbug.com/518753285): Once we no longer bindToNetwork via
  // `ConnectAndConfigureSocket`, bind the socket via this `CreateSocket` call,
  // by passing in `ipv6_context->target_network()` instead of
  // `handles::kInvalidNetworkHandle`.
  std::unique_ptr<DatagramClientSocket> socket = session_pool_->CreateSocket(
      handles::kInvalidNetworkHandle, net_log_.net_log(), net_log_.source());
  DatagramClientSocket* socket_ptr = socket.get();
  return QuicMigrationAttemptContext::CreateV6ToV4Fallback(
      std::move(ipv6_context), fallback_ipv4_peer_address,
      std::make_unique<QuicChromiumPacketReader>(
          std::move(socket), clock_, this, yield_after_packets_,
          yield_after_duration_, net_log_),
      std::make_unique<QuicChromiumPacketWriter>(socket_ptr, task_runner_));
}

void QuicChromiumClientSession::set_fallback_ipv4_peer_address(
    const quic::QuicSocketAddress& ipv4_peer_address) {
  if (!base::FeatureList::IsEnabled(features::kEnableQuicV6ToV4Migration)) {
    return;
  }
  CHECK(ipv4_peer_address.host().IsIPv4());
  fallback_ipv4_peer_address_ = ipv4_peer_address;
}

bool QuicChromiumClientSession::CanFallbackToIpv4OnConnectError(
    const QuicMigrationAttemptContext& context,
    int rv,
    QuicSocketConfigStep error_step) const {
  if (!base::FeatureList::IsEnabled(features::kEnableQuicV6ToV4Migration) ||
      context.is_v6_to_v4_fallback()) {
    return false;
  }

  const bool is_candidate_error =
      IsNetworkMigrationCause(context.cause()) &&
      context.target_peer_address().host().IsIPv6() &&
      error_step == QuicSocketConfigStep::kConnect &&
      rv == ERR_ADDRESS_UNREACHABLE;
  if (!is_candidate_error) {
    return false;
  }

  const bool is_safe_fallback_address =
      fallback_ipv4_peer_address_.has_value() &&
      (!ToIPAddress(peer_address().host()).IsPubliclyRoutable() ||
       ToIPAddress(fallback_ipv4_peer_address_->host()).IsPubliclyRoutable());

  base::UmaHistogramBoolean(
      "Net.Quic.Migration.Attempt.V6ToV4Fallback.CanFallback",
      is_safe_fallback_address);
  return is_safe_fallback_address;
}

void QuicChromiumClientSession::FinishMigrateWithoutProbing(
    std::unique_ptr<QuicMigrationAttemptContext> migration_context,
    bool close_session_on_error,
    MigrationCallback callback,
    int rv,
    std::optional<QuicSocketConfigStep> error_step) {
  if (rv != OK) {
    CHECK(error_step.has_value());
    if (CanFallbackToIpv4OnConnectError(*migration_context, rv, *error_step)) {
      // Unlike a regular non-probing migration, the fallback also changes the
      // peer address, to the DNS-resolved IPv4 address, which has not been
      // validated via PATH_CHALLENGE/PATH_RESPONSE. This is an intentional
      // interim trade-off: non-probing migration only happens when the current
      // path is unusable, so probing first would only delay recovery. Once
      // draft-munizaga-quic-alternative-server-address is supported, the
      // server-advertised address should be used instead.
      MigrateWithoutProbing(
          CreateV6ToV4FallbackContext(std::move(migration_context),
                                      *fallback_ipv4_peer_address_),
          close_session_on_error, std::move(callback));
      return;
    }
    migration_context->SetSocketConfigFailure(*error_step, rv);
    LogMigrationFailure(connection_id(), "Socket configuration failed");
    static_cast<QuicChromiumPacketWriter*>(connection()->writer())
        ->set_force_write_blocked(false);
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&QuicChromiumClientSession::DoMigrationCallback,
                       weak_factory_.GetWeakPtr(), std::move(callback),
                       MigrationResult::FAILURE));
    if (close_session_on_error) {
      CloseSessionOnErrorLater(ERR_NETWORK_CHANGED,
                               quic::QUIC_CONNECTION_MIGRATION_INTERNAL_ERROR,
                               quic::ConnectionCloseBehavior::SILENT_CLOSE);
    }
    return;
  }

  migration_context->reader()->StartReading();

  static_cast<QuicChromiumPacketWriter*>(connection()->writer())
      ->set_delegate(nullptr);
  migration_context->writer()->set_delegate(this);

  // Unlike when probing, an IPv6-to-IPv4 fallback does not need
  // AddKnownServerAddress() here: CommitMigration() makes the IPv4 address the
  // default peer address, so its packets are accepted.
  if (!CommitMigration(std::move(migration_context))) {
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&QuicChromiumClientSession::DoMigrationCallback,
                       weak_factory_.GetWeakPtr(), std::move(callback),
                       MigrationResult::FAILURE));
    if (close_session_on_error) {
      CloseSessionOnErrorLater(ERR_NETWORK_CHANGED,
                               quic::QUIC_CONNECTION_MIGRATION_TOO_MANY_CHANGES,
                               quic::ConnectionCloseBehavior::SILENT_CLOSE);
    }
    return;
  }
  quic_connection_migration_successful_ = true;
  LogMigrationSuccess(connection_id());
  task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&QuicChromiumClientSession::DoMigrationCallback,
                                weak_factory_.GetWeakPtr(), std::move(callback),
                                MigrationResult::SUCCESS));
}

void QuicChromiumClientSession::DoMigrationCallback(MigrationCallback callback,
                                                    MigrationResult rv) {
  std::move(callback).Run(rv);
}

bool QuicChromiumClientSession::CommitMigration(
    std::unique_ptr<QuicMigrationAttemptContext> migration_context) {
  DCHECK(migration_context);
  // Sessions carried via a proxy should never migrate, and that is ensured
  // elsewhere (for each possible migration trigger).
  DUMP_WILL_BE_CHECK(session_key_.proxy_chain().is_direct());

  // This check is a remnant of connection migration V1. Currently it only
  // applies to port migration attempts within embedders that disable
  // `migrate_session_on_network_change_v2_`). This leads to a difference in
  // behavior for port migration depending on the state of
  // `migrate_session_on_network_change_v2_`:
  // - If enabled, we allow an unlimited number of port migrations, regardless
  //   of the number of packet readers.
  // - If disabled, we allow a maximum of kMaxReadersPerQuicSession port
  //   migrations.
  // We should consider removing this check entirely and instead clean up old
  // packet readers after a migration is committed.
  if (!migrate_session_on_network_change_v2_ &&
      packet_readers_.size() >= kMaxReadersPerQuicSession) {
    migration_context->SetIneligible(
        QuicMigrationAttemptIneligibleReason::kTooManyPacketReaders);
    LogMigrationFailure(connection_id(), "Too many changes");
    return false;
  }

  if (base::FeatureList::IsEnabled(
          features::kQuicAlwaysCancelPreExistingProbingOnMigration)) {
    // When committing a migration, cancel any in-flight probe. This catches
    // any probe that was started while an immediate migration was
    // asynchronously configuring its socket; or, any other probe that was
    // started during the probing of a probing migration.
    MaybeCancelAnyInFlightProbe(migration_context->cause());
  }

  IPEndPoint local_address;
  migration_context->reader()->socket()->GetLocalAddress(&local_address);
  quic::QuicSocketAddress self_address = ToQuicSocketAddress(local_address);

  packet_readers_.push_back(migration_context->ReleaseReader());
  // Force the writer to be blocked to prevent it being used until
  // WriteToNewSocket completes.
  DVLOG(1) << "Force blocking the packet writer";
  migration_context->writer()->set_force_write_blocked(true);

  // UnregisterQuicConnectionClosePayload must be called before MigratePath, and
  // RegisterQuicConnectionClosePayload must be called after. MigratePath
  // replaces the packet writer, and these unregister/register methods operate
  // on the current writer.
  UnregisterQuicConnectionClosePayload();
  int rv = MigratePath(self_address, migration_context->target_peer_address(),
                       migration_context->ReleaseWriter().release(),
                       /*owns_writer=*/true);
  RegisterQuicConnectionClosePayload();
  ++packet_writer_generation_;
  if (!rv) {
    migration_context->SetFailure(
        QuicMigrationAttemptFailureReason::kNoUnusedConnectionId);
    LogMigrationFailure(connection_id(), "No unused server connection ID");
    DVLOG(1) << "MigratePath fails as there is no CID available";
    return false;
  }
  // Post task to write the pending packet or a PING packet to the new
  // socket. This avoids reentrancy issues if there is a write error
  // on the write to the new socket.
  task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&QuicChromiumClientSession::WriteToNewSocket,
                                weak_factory_.GetWeakPtr()));
  // If another migration (e.g. an in-flight probe or a write-error migration)
  // commits while the session was waiting for a new network, the waiting
  // attempt is superseded by `migration_context->cause()`.
  ResetWaitForNewNetworkState(migration_context->cause());
  migration_context->SetSuccess();
  return true;
}

base::RepeatingCallback<bool()>
QuicChromiumClientSession::CreateSessionAliveCallback() {
  return base::BindRepeating(
      [](base::WeakPtr<QuicChromiumClientSession> session) {
        return static_cast<bool>(session);
      },
      weak_factory_.GetWeakPtr());
}

base::WeakPtr<QuicChromiumClientSession>
QuicChromiumClientSession::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void QuicChromiumClientSession::PopulateNetErrorDetails(
    NetErrorDetails* details) const {
  details->quic_port_migration_detected = port_migration_detected_;
  details->quic_connection_error = error();
  details->source = source_;
  details->quic_connection_migration_attempted =
      quic_connection_migration_attempted_;
  details->quic_connection_migration_successful =
      quic_connection_migration_successful_;
}

const DatagramClientSocket* QuicChromiumClientSession::GetDefaultSocket()
    const {
  DCHECK(packet_readers_.back()->socket() != nullptr);
  // The most recently added socket is the currently active one.
  return packet_readers_.back()->socket();
}

handles::NetworkHandle QuicChromiumClientSession::GetCurrentNetwork() const {
  // If connection migration is enabled, alternate network interface may be
  // used to send packet, it is identified as the bound network of the default
  // socket. Otherwise, always use |default_network_|.
  return migrate_session_on_network_change_v2_
             ? GetDefaultSocket()->GetBoundNetwork()
             : default_network_;
}

void QuicChromiumClientSession::OnServerPreferredAddressAvailable(
    const quic::QuicSocketAddress& server_preferred_address) {
  // If this is a proxied connection, we cannot perform any migration, so
  // ignore the server preferred address.
  if (!session_key_.proxy_chain().is_direct()) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable,
        QuicMigrationAttemptIneligibleReason::kProxiedSession);
    net_log_.AddEvent(NetLogEventType::QUIC_CONNECTION_MIGRATION_FAILURE, [&] {
      return NetLogQuicMigrationFailureParams(
          connection_id(),
          "Ignored server preferred address received via proxied connection");
    });
    return;
  }

  if (ToIPAddress(connection()->peer_address().host()).IsPubliclyRoutable() &&
      !ToIPAddress(server_preferred_address.host()).IsPubliclyRoutable()) {
    net_log_.AddEvent(NetLogEventType::QUIC_CONNECTION_MIGRATION_FAILURE, [&] {
      return NetLogQuicMigrationFailureParams(
          connection_id(),
          "Ignored non-publicly routable server preferred address");
    });
    return;
  }

  if (!allow_server_preferred_address_) {
    QuicMigrationAttemptContext::RecordIneligible(
        QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable,
        QuicMigrationAttemptIneligibleReason::kDisabledByClient);
    return;
  }

  current_migration_cause_ =
      QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable;

  net_log_.BeginEvent(
      NetLogEventType::QUIC_ON_SERVER_PREFERRED_ADDRESS_AVAILABLE);

  if (!session_pool_) {
    return;
  }

  StartProbing(QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable,
               default_network_, server_preferred_address,
               base::DoNothingAs<void(ProbingResult)>());
  net_log_.EndEvent(
      NetLogEventType::QUIC_START_VALIDATING_SERVER_PREFERRED_ADDRESS);
}

const LoadTimingInfo::ConnectTiming&
QuicChromiumClientSession::GetConnectTiming() {
  connect_timing_.ssl_start = connect_timing_.connect_start;
  connect_timing_.ssl_end = connect_timing_.connect_end;
  return connect_timing_;
}

std::optional<ResolutionDetails>
QuicChromiumClientSession::GetResolutionDetails() const {
  return resolution_details_;
}

quic::ParsedQuicVersion QuicChromiumClientSession::GetQuicVersion() const {
  return connection()->version();
}

void QuicChromiumClientSession::SendPing() {
  return connection()->SendPing();
}

const base::flat_set<std::string>&
QuicChromiumClientSession::GetDnsAliasesForSessionKey(
    const QuicSessionKey& key) const {
  return session_pool_ ? session_pool_->GetDnsAliasesForSessionKey(key)
                       : dns_alias_utility::EmptyDnsAliases();
}

quic::QuicPacketLength
QuicChromiumClientSession::Handle::GetGuaranteedLargestMessagePayload() const {
  if (!session_) {
    return 0;
  }
  return session_->GetGuaranteedLargestDatagramPayload();
}

const ConnectionMigrationInformation
QuicChromiumClientSession::Handle::GetConnectionMigrationInfoSinceInit() const {
  if (!session_) {
    return last_migration_information_ - initial_migration_information_;
  }
  return session_->migration_info() - initial_migration_information_;
}

#if BUILDFLAG(ENABLE_WEBSOCKETS)
std::unique_ptr<WebSocketQuicStreamAdapter>
QuicChromiumClientSession::CreateWebSocketQuicStreamAdapterImpl(
    WebSocketQuicStreamAdapter::Delegate* delegate) {
  DCHECK(connection()->connected());
  DCHECK(CanOpenNextOutgoingBidirectionalStream());
  DCHECK(allow_extended_connect());
  auto websocket_quic_spdy_stream = std::make_unique<WebSocketQuicSpdyStream>(
      GetNextOutgoingBidirectionalStreamId(), this, quic::BIDIRECTIONAL);

  auto adapter = std::make_unique<WebSocketQuicStreamAdapter>(
      websocket_quic_spdy_stream.get(), delegate);
  ActivateStream(std::move(websocket_quic_spdy_stream));

  ++num_total_streams_;
  return adapter;
}

std::unique_ptr<WebSocketQuicStreamAdapter>
QuicChromiumClientSession::CreateWebSocketQuicStreamAdapter(
    WebSocketQuicStreamAdapter::Delegate* delegate,
    base::OnceCallback<void(std::unique_ptr<WebSocketQuicStreamAdapter>)>
        callback,
    StreamRequest* stream_request) {
  DCHECK(connection()->connected());
  if (!CanOpenNextOutgoingBidirectionalStream()) {
    // Calling CanOpenNextOutgoingBidirectionalStream() could close the
    // connection.
    if (!connection()->connected()) {
      return nullptr;
    }

    stream_request->pending_start_time_ = tick_clock_->NowTicks();
    stream_request->for_websockets_ = true;
    stream_request->websocket_adapter_delegate_ = delegate;
    stream_request->start_websocket_callback_ = std::move(callback);

    stream_requests_.push_back(stream_request);
    UMA_HISTOGRAM_COUNTS_1000("Net.QuicSession.NumPendingStreamRequests",
                              stream_requests_.size());
    return nullptr;
  }

  return CreateWebSocketQuicStreamAdapterImpl(delegate);
}

#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

}  // namespace net
