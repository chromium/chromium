// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/domain_state_handler_impl.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/extend.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/proto_time_conversion.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"

namespace trusted_vault {

namespace {

base::TimeDelta ComputeTimeUntilNextRefresh(
    const base::TimeDelta& refresh_period,
    const base::TimeTicks& last_refresh_time) {
  CHECK(!last_refresh_time.is_null());
  const base::TimeDelta elapsed_time =
      base::TimeTicks::Now() - last_refresh_time;
  if (elapsed_time > refresh_period) {
    return base::TimeDelta();
  }
  return refresh_period - elapsed_time;
}

trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
MakeDegradedRecoverabilityState(
    trusted_vault_pb::DegradedRecoverabilityValue degraded_recoverability_value,
    const base::Time& last_refresh_time) {
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state;
  degraded_recoverability_state.set_degraded_recoverability_value(
      degraded_recoverability_value);
  degraded_recoverability_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(last_refresh_time));
  return degraded_recoverability_state;
}

// Posts `is_degraded` to each callback in `callbacks` on the current sequence.
void PostDegradedRecoverabilityCallbacks(
    std::vector<base::OnceCallback<void(bool)>> callbacks,
    bool is_degraded) {
  for (base::OnceCallback<void(bool)>& cb : callbacks) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(cb), is_degraded));
  }
}

// Posts `(is_enrolled, staleness)` to each callback in `callbacks` on the
// current sequence.
void PostIsEnrolledCallbacks(
    std::vector<DomainStateHandler::IsEnrolledCallback> callbacks,
    bool is_enrolled,
    TrustedVaultClient::Staleness staleness) {
  for (DomainStateHandler::IsEnrolledCallback& cb : callbacks) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(cb), is_enrolled, staleness));
  }
}

}  // namespace

DomainStateHandlerImpl::OngoingDomainStateRequest::OngoingDomainStateRequest() =
    default;

DomainStateHandlerImpl::OngoingDomainStateRequest::
    ~OngoingDomainStateRequest() = default;

DomainStateHandlerImpl::DomainStateHandlerImpl(
    TrustedVaultConnection* connection,
    Delegate* delegate,
    DegradedRecoverabilityStorage* degraded_recoverability_storage,
    KeyStorage* key_storage,
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain)
    : connection_(CHECK_DEREF(connection)),
      delegate_(CHECK_DEREF(delegate)),
      degraded_recoverability_storage_(
          CHECK_DEREF(degraded_recoverability_storage)),
      key_storage_(CHECK_DEREF(key_storage)),
      account_info_(account_info),
      security_domain_(security_domain) {
  const trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state =
          degraded_recoverability_storage_->GetDegradedRecoverabilityState(
              account_info_.gaia, security_domain_);
  degraded_recoverability_value_ =
      degraded_recoverability_state.degraded_recoverability_value();
  if (degraded_recoverability_state
          .has_last_refresh_time_millis_since_unix_epoch()) {
    base::Time last_refresh_time =
        ProtoTimeToTime(degraded_recoverability_state
                            .last_refresh_time_millis_since_unix_epoch());
    if (base::Time::Now() >= last_refresh_time) {
      last_refresh_time_ =
          base::TimeTicks::Now() - (base::Time::Now() - last_refresh_time);
    }
  }

  UpdateCurrentRefreshPeriod();
}

DomainStateHandlerImpl::~DomainStateHandlerImpl() = default;

void DomainStateHandlerImpl::HintDegradedRecoverabilityChanged(
    TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA reason) {
  if (is_periodic_refresh_started_) {
    trusted_vault::RecordTrustedVaultHintDegradedRecoverabilityChangedReason(
        security_domain_, reason);
    next_refresh_timer_.Stop();
    // Cancel any in-flight request so the hint fetches fresh server state;
    // any pending callbacks remain queued for the new response.
    ongoing_domain_state_request_.request.reset();
    Refresh();
  }
}

void DomainStateHandlerImpl::Reset() {
  next_refresh_timer_.Stop();
  is_periodic_refresh_started_ = false;
  const trusted_vault_pb::DegradedRecoverabilityValue
      old_degraded_recoverability_value = degraded_recoverability_value_;
  degraded_recoverability_value_ =
      trusted_vault_pb::DegradedRecoverabilityValue::kUnknown;
  last_refresh_time_ = base::TimeTicks();
  UpdateCurrentRefreshPeriod();

  ongoing_domain_state_request_.request.reset();
  std::vector<base::OnceCallback<void(bool)>> pending_recoverability_callbacks =
      std::exchange(
          ongoing_domain_state_request_.is_recoverability_degraded_callbacks,
          {});
  PostDegradedRecoverabilityCallbacks(
      std::move(pending_recoverability_callbacks), false);

  // Leave `pending_is_enrolled_after_fetch_keys_` waiting on the in-flight
  // `Delegate::FetchKeys()` call so `OnKeysFetchedForIsEnrolled()` can
  // re-evaluate storage once it completes. For `IsEnrolled()` calls waiting on
  // a server request, either resolve immediately if fresh local keys now exist
  // or restart `Refresh()` to fetch post-reset server state.
  if (!ongoing_domain_state_request_.is_enrolled_callbacks.empty()) {
    if (key_storage_->HasNonConstantKey(account_info_.gaia, security_domain_) &&
        !key_storage_->GetKeysMarkedAsStaleByConsumer(account_info_.gaia,
                                                      security_domain_)) {
      PostIsEnrolledCallbacks(
          std::exchange(ongoing_domain_state_request_.is_enrolled_callbacks,
                        {}),
          true, TrustedVaultClient::Staleness::kFresh);
    } else {
      Refresh();
    }
  }

  if (old_degraded_recoverability_value !=
      trusted_vault_pb::DegradedRecoverabilityValue::kUnknown) {
    delegate_->OnDegradedRecoverabilityChanged(security_domain_);
  }
}

void DomainStateHandlerImpl::GetIsRecoverabilityDegraded(
    base::OnceCallback<void(bool)> cb) {
  const bool starting_periodic_refresh = !is_periodic_refresh_started_;
  if (starting_periodic_refresh) {
    is_periodic_refresh_started_ = true;
    base::UmaHistogramExactLinear(
        base::StrCat({"TrustedVault.TrustedVaultDegradedRecoverabilityValue.",
                      GetSecurityDomainNameForUma(security_domain_)}),
        degraded_recoverability_value_,
        trusted_vault_pb::DegradedRecoverabilityValue_ARRAYSIZE);
  }

  if (last_refresh_time_.is_null()) {
    // No state has been fetched yet; queue the callback and trigger an
    // immediate refresh. Periodic refreshes will be scheduled once it
    // completes.
    ongoing_domain_state_request_.is_recoverability_degraded_callbacks
        .push_back(std::move(cb));
    Refresh();
    return;
  }

  if (starting_periodic_refresh) {
    // State is already cached from storage or a prior fetch; schedule the next
    // periodic refresh relative to `last_refresh_time_`.
    next_refresh_timer_.Start(
        FROM_HERE,
        base::Time::Now() + ComputeTimeUntilNextRefresh(current_refresh_period_,
                                                        last_refresh_time_),
        this, &DomainStateHandlerImpl::Refresh);
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          std::move(cb),
          degraded_recoverability_value_ ==
              trusted_vault_pb::DegradedRecoverabilityValue::kDegraded));
}

void DomainStateHandlerImpl::IsEnrolled(IsEnrolledCallback cb) {
  if (key_storage_->HasNonConstantKey(account_info_.gaia, security_domain_)) {
    if (!key_storage_->GetKeysMarkedAsStaleByConsumer(account_info_.gaia,
                                                      security_domain_)) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(cb), true,
                                    TrustedVaultClient::Staleness::kFresh));
      return;
    }

    pending_is_enrolled_after_fetch_keys_.push_back(std::move(cb));
    if (pending_is_enrolled_after_fetch_keys_.size() == 1) {
      // `DomainStateHandler` lives on the same sequence as its `Delegate`,
      // where `FetchKeys()` may invoke its callback synchronously. Post the
      // callback to guarantee asynchronous execution.
      delegate_->FetchKeys(
          account_info_, security_domain_,
          base::BindPostTaskToCurrentDefault(base::BindOnce(
              &DomainStateHandlerImpl::OnKeysFetchedForIsEnrolled,
              weak_ptr_factory_.GetWeakPtr())));
    }
    return;
  }

  ongoing_domain_state_request_.is_enrolled_callbacks.push_back(std::move(cb));
  Refresh();
}

void DomainStateHandlerImpl::UpdateCurrentRefreshPeriod() {
  if (degraded_recoverability_value_ ==
      trusted_vault_pb::DegradedRecoverabilityValue::kDegraded) {
    current_refresh_period_ = kShortDegradedRecoverabilityRefreshPeriod;
    return;
  }
  current_refresh_period_ = kLongDegradedRecoverabilityRefreshPeriod;
}

void DomainStateHandlerImpl::Refresh() {
  if (ongoing_domain_state_request_.request) {
    return;
  }
  // Since destroying the request object guarantees request cancellation, it's
  // safe to use `base::Unretained(this)`.
  ongoing_domain_state_request_.request =
      connection_->DownloadSecurityDomainState(
          account_info_, security_domain_,
          base::BindOnce(
              &DomainStateHandlerImpl::OnSecurityDomainStateDownloaded,
              base::Unretained(this)));
}

void DomainStateHandlerImpl::OnKeysFetchedForIsEnrolled(
    const std::vector<TrustedVaultKeyAndVersion>& /*vault_keys*/) {
  std::vector<IsEnrolledCallback> callbacks =
      std::exchange(pending_is_enrolled_after_fetch_keys_, {});
  if (key_storage_->HasNonConstantKey(account_info_.gaia, security_domain_) &&
      !key_storage_->GetKeysMarkedAsStaleByConsumer(account_info_.gaia,
                                                    security_domain_)) {
    PostIsEnrolledCallbacks(std::move(callbacks), true,
                            TrustedVaultClient::Staleness::kFresh);
    return;
  }

  // Enrollment state is still unknown after `FetchKeys()`, so fall back to
  // querying the server for the domain state.
  base::Extend(ongoing_domain_state_request_.is_enrolled_callbacks,
               std::move(callbacks));
  Refresh();
}

void DomainStateHandlerImpl::OnSecurityDomainStateDownloaded(
    SecurityDomainState state) {
  CHECK(ongoing_domain_state_request_.request);
  ongoing_domain_state_request_.request.reset();
  std::vector<base::OnceCallback<void(bool)>>
      is_recoverability_degraded_callbacks = std::exchange(
          ongoing_domain_state_request_.is_recoverability_degraded_callbacks,
          {});
  std::vector<IsEnrolledCallback> is_enrolled_callbacks =
      std::exchange(ongoing_domain_state_request_.is_enrolled_callbacks, {});

  // TODO(crbug.com/597707930): Mark local keys as stale if the remote
  // enrollment status doesn't match the local state (e.g. `kNotEnrolled` while
  // local non-constant keys exist).
  ResolveIsEnrolledCallbacks(state.enrollment_status,
                             std::move(is_enrolled_callbacks));

  // Skip recoverability bookkeeping when periodic polling has not been started
  // and the response carries no recoverability status, avoiding unnecessary
  // disk writes and preventing a failed `IsEnrolled()` call from deferring a
  // later `GetIsRecoverabilityDegraded()` initial fetch.
  if (!is_periodic_refresh_started_ &&
      state.recoverability_status == TrustedVaultRecoverabilityStatus::kError) {
    CHECK(is_recoverability_degraded_callbacks.empty());
    return;
  }

  const TrustedVaultRecoverabilityStatus status = state.recoverability_status;
  if (is_periodic_refresh_started_) {
    base::UmaHistogramEnumeration(
        base::StrCat({"TrustedVault.RecoverabilityStatusOnRequestCompletion.",
                      GetSecurityDomainNameForUma(security_domain_)}),
        status);
  }
  const trusted_vault_pb::DegradedRecoverabilityValue
      old_degraded_recoverability_value = degraded_recoverability_value_;
  switch (status) {
    case TrustedVaultRecoverabilityStatus::kDegraded:
      degraded_recoverability_value_ =
          trusted_vault_pb::DegradedRecoverabilityValue::kDegraded;
      break;
    case TrustedVaultRecoverabilityStatus::kNotDegraded:
      degraded_recoverability_value_ =
          trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded;
      break;
    case TrustedVaultRecoverabilityStatus::kError:
      // TODO(crbug.com/40790270): To be handled.
      break;
  }
  UpdateCurrentRefreshPeriod();
  PostDegradedRecoverabilityCallbacks(
      std::move(is_recoverability_degraded_callbacks),
      degraded_recoverability_value_ ==
          trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);
  last_refresh_time_ = base::TimeTicks::Now();
  degraded_recoverability_storage_->SetDegradedRecoverabilityState(
      account_info_.gaia, security_domain_,
      MakeDegradedRecoverabilityState(degraded_recoverability_value_,
                                      base::Time::Now()));
  if (is_periodic_refresh_started_) {
    next_refresh_timer_.Start(FROM_HERE,
                              base::Time::Now() + current_refresh_period_, this,
                              &DomainStateHandlerImpl::Refresh);
  }
  if (degraded_recoverability_value_ != old_degraded_recoverability_value) {
    delegate_->OnDegradedRecoverabilityChanged(security_domain_);
  }
}

void DomainStateHandlerImpl::ResolveIsEnrolledCallbacks(
    TrustedVaultEnrollmentStatus enrollment_status,
    std::vector<IsEnrolledCallback> callbacks) {
  bool is_enrolled = false;
  TrustedVaultClient::Staleness staleness =
      TrustedVaultClient::Staleness::kUnknown;
  switch (enrollment_status) {
    case TrustedVaultEnrollmentStatus::kEnrolled:
      is_enrolled = true;
      staleness = TrustedVaultClient::Staleness::kFresh;
      break;
    case TrustedVaultEnrollmentStatus::kNotEnrolled:
      is_enrolled = false;
      staleness = TrustedVaultClient::Staleness::kFresh;
      break;
    case TrustedVaultEnrollmentStatus::kError:
      if (key_storage_->HasNonConstantKey(account_info_.gaia,
                                          security_domain_)) {
        is_enrolled = true;
        staleness = key_storage_->GetKeysMarkedAsStaleByConsumer(
                        account_info_.gaia, security_domain_)
                        ? TrustedVaultClient::Staleness::kStale
                        : TrustedVaultClient::Staleness::kFresh;
      } else {
        is_enrolled = false;
        staleness = TrustedVaultClient::Staleness::kUnknown;
      }
      break;
  }
  PostIsEnrolledCallbacks(std::move(callbacks), is_enrolled, staleness);
}

}  // namespace trusted_vault
