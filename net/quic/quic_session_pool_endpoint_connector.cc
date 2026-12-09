// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/quic/quic_session_pool_endpoint_connector.h"

#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/values.h"
#include "net/base/address_family.h"
#include "net/base/net_error_details.h"
#include "net/base/net_errors.h"
#include "net/log/net_log_event_type.h"
#include "net/quic/quic_session_pool_async_dns_job.h"

namespace net {

QuicSessionPool::EndpointConnector::EndpointConnector(
    AsyncDnsJob* job,
    const char* name,
    bool created_by_slow_timer)
    : job_(job), name_(name), created_by_slow_timer_(created_by_slow_timer) {}

bool QuicSessionPool::EndpointConnector::is_stale() const {
  return job_->IsStaleConnector(*this);
}

QuicSessionPool::EndpointConnector::~EndpointConnector() {
  if (attempt_in_flight_) {
    RecordAttemptTime("Canceled");
    attempt_->Cancel();
  }
}

std::optional<int> QuicSessionPool::EndpointConnector::TryAdvance() {
  if (attempt_) {
    return ERR_IO_PENDING;
  }
  CHECK(!attempt_in_flight_);

  // Another job may have created a usable session while the previous
  // attempt ran. Pool to it instead of attempting again.
  if (last_attempt_error_.has_value() && job_->MaybePoolToExistingSession()) {
    return OK;
  }

  while (true) {
    std::optional<AsyncDnsJob::Candidate> candidate =
        job_->TakeNextCandidate(*this);
    if (!candidate.has_value()) {
      return std::nullopt;
    }

    AsyncDnsJob::AttemptParams params = job_->GetAttemptParams();
    attempt_start_time_ = base::TimeTicks::Now();
    ++attempts_started_;
    started_with_stale_dns_ = is_stale();
    was_promoted_to_fresh_dns_ = false;
    recorded_ip_match_metrics_ = false;
    attempt_id_ =
        job_->WillStartAttempt(*this, *candidate, attempt_start_time_);
    // Passing a null `crypto_client_config_handle` is safe because the owning
    // job holds a handle for as long as this attempt can be alive.
    attempt_ = std::make_unique<QuicSessionAttempt>(
        this, candidate->ip_endpoint, std::move(candidate->metadata),
        candidate->quic_version, params.cert_verify_flags,
        params.dns_resolution_start_time, params.dns_resolution_end_time,
        std::move(params.resolution_details),
        params.retry_on_alternate_network_before_handshake,
        params.use_dns_aliases, std::move(params.dns_aliases),
        /*crypto_client_config_handle=*/nullptr,
        params.session_creation_initiator, params.quic_connection_reuse_details,
        params.connection_management_config, is_stale());
    MaybeUpdateFallbackIpv4Address();

    int rv = attempt_->Start(base::BindOnce(
        &EndpointConnector::OnAttemptComplete, weak_factory_.GetWeakPtr()));
    if (rv == ERR_IO_PENDING) {
      attempt_in_flight_ = true;
      job_->OnAttemptInFlight(*this);
      return ERR_IO_PENDING;
    }
    if (rv == OK) {
      RecordAttemptTime("Success");
      return OK;
    }
    // The attempt failed while starting. Stop if the error invalidates the
    // job's remaining candidates; otherwise continue with the next candidate.
    RecordAttemptFailure(rv);
    if (AsyncDnsJob::ShouldAbortOnNetworkError(rv)) {
      return rv;
    }
  }
}

bool QuicSessionPool::EndpointConnector::is_attempting_ipv6() const {
  return attempt_ && attempt_->ip_endpoint().GetFamily() == ADDRESS_FAMILY_IPV6;
}

std::optional<IPEndPoint>
QuicSessionPool::EndpointConnector::attempt_ip_endpoint() const {
  if (!attempt_) {
    return std::nullopt;
  }
  return attempt_->ip_endpoint();
}

bool QuicSessionPool::EndpointConnector::AwaitingSessionCreation() const {
  return attempt_ && !attempt_->session_creation_finished();
}

void QuicSessionPool::EndpointConnector::PopulateNetErrorDetails(
    NetErrorDetails* details) const {
  CHECK(attempt_);
  attempt_->PopulateNetErrorDetails(details);
}

void QuicSessionPool::EndpointConnector::OnSuperseded() {
  if (!attempt_in_flight_) {
    return;
  }
  RecordAttemptTime("Superseded");
  attempt_in_flight_ = false;
  attempt_->Cancel();
}

void QuicSessionPool::EndpointConnector::CancelForPooling() {
  if (!attempt_in_flight_) {
    return;
  }
  RecordAttemptTime("IpPooled");
  attempt_in_flight_ = false;
  attempt_->CancelForProactiveIpPooling();
}

void QuicSessionPool::EndpointConnector::MaybeUpdateFallbackIpv4Address() {
  if (!is_attempting_ipv6()) {
    return;
  }
  if (std::optional<IPEndPoint> fallback_ipv4 =
          job_->GetFallbackIpv4Address(attempt_->ip_endpoint())) {
    attempt_->SetFallbackIpv4PeerAddress(*fallback_ipv4);
  }
}

QuicSessionPool* QuicSessionPool::EndpointConnector::GetQuicSessionPool() {
  return job_->pool();
}

const QuicSessionAliasKey& QuicSessionPool::EndpointConnector::GetKey() {
  return job_->key();
}

const NetLogWithSource& QuicSessionPool::EndpointConnector::GetNetLog() {
  return job_->net_log();
}

std::vector<IPEndPoint>
QuicSessionPool::EndpointConnector::GetResolvedIpEndpoints() const {
  return job_->GetResolvedIpEndpoints();
}

const base::flat_set<std::string>*
QuicSessionPool::EndpointConnector::GetDnsAliases() const {
  return job_->GetDnsAliases();
}

void QuicSessionPool::EndpointConnector::OnConnectionFailedOnDefaultNetwork() {
  job_->OnConnectionFailedOnDefaultNetwork();
}

void QuicSessionPool::EndpointConnector::OnQuicSessionCreationComplete(int rv) {
  job_->OnSessionCreationDecided(rv, *this);
}

void QuicSessionPool::EndpointConnector::RecordAttemptTime(
    std::string_view result) const {
  CHECK(attempt_);

  std::string_view family = is_attempting_ipv6() ? "IPv6" : "IPv4";

  base::UmaHistogramMediumTimes(
      base::StrCat({"Net.QuicSession.AsyncDnsJob.AttemptTime.", result, ".",
                    AttemptOrderSuffix(), ".", family}),
      base::TimeTicks::Now() - attempt_start_time_);
}

std::string_view QuicSessionPool::EndpointConnector::AttemptOrderSuffix()
    const {
  CHECK(attempt_id_.has_value());
  if (*attempt_id_ == 1) {
    return "First";
  }
  if (*attempt_id_ == 2) {
    return "Second";
  }
  return "ThirdOrLater";
}

void QuicSessionPool::EndpointConnector::RecordAttemptFailure(int rv) {
  CHECK_LT(rv, 0);
  CHECK(attempt_);
  CHECK(attempt_id_.has_value());
  RecordAttemptTime("Failure");
  base::UmaHistogramSparse(
      base::StrCat(
          {"Net.QuicSession.AsyncDnsJob.AttemptError.", AttemptOrderSuffix()}),
      -rv);
  last_attempt_error_ = rv;
  NetErrorDetails details;
  attempt_->PopulateNetErrorDetails(&details);

  job_->net_log().AddEvent(
      NetLogEventType::QUIC_SESSION_POOL_ASYNC_DNS_JOB_ATTEMPT_FAILED, [&] {
        return base::DictValue()
            .Set("attempt_id", *attempt_id_)
            .Set("connector", name_)
            .Set("slot", job_->SlotName(*this))
            .Set("ip_endpoint", attempt_->ip_endpoint().ToString())
            .Set("net_error", rv);
      });
  job_->OnAttemptFailed(*this, rv, details);
  attempt_.reset();
  attempt_id_.reset();
}

void QuicSessionPool::EndpointConnector::OnAttemptComplete(int rv) {
  CHECK_NE(rv, ERR_IO_PENDING);
  attempt_in_flight_ = false;
  if (rv != OK) {
    RecordAttemptFailure(rv);
    if (rv != ERR_ABORTED && !AsyncDnsJob::ShouldAbortOnNetworkError(rv)) {
      std::optional<int> result = TryAdvance();
      if (result == ERR_IO_PENDING) {
        return;
      }
      // Nothing else could be attempted. Report the most recent failure so
      // the job can fail or keep waiting for more DNS results.
      rv = result.value_or(*last_attempt_error_);
    }
  } else {
    RecordAttemptTime("Success");
  }
  job_->OnConnectorComplete(rv, *this);
}

}  // namespace net
