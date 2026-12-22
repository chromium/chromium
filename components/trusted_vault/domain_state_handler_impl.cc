// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/domain_state_handler_impl.h"

#include <utility>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/proto_time_conversion.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_histograms.h"

namespace trusted_vault {

namespace {

base::TimeDelta ComputeTimeUntilNextRefresh(
    const base::TimeDelta& refresh_period,
    const base::TimeTicks& last_refresh_time) {
  if (last_refresh_time.is_null()) {
    return base::TimeDelta();
  }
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

}  // namespace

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
  if (next_refresh_timer_.IsRunning()) {
    trusted_vault::RecordTrustedVaultHintDegradedRecoverabilityChangedReason(
        security_domain_, reason);
    next_refresh_timer_.Stop();
    Refresh();
  }
}

void DomainStateHandlerImpl::Reset() {
  next_refresh_timer_.Stop();
  ongoing_get_domain_state_request_.reset();
  const trusted_vault_pb::DegradedRecoverabilityValue
      old_degraded_recoverability_value = degraded_recoverability_value_;
  degraded_recoverability_value_ =
      trusted_vault_pb::DegradedRecoverabilityValue::kUnknown;
  last_refresh_time_ = base::TimeTicks();
  UpdateCurrentRefreshPeriod();
  base::OnceCallback<void(bool)> pending_callback =
      std::move(pending_get_is_recoverability_degraded_callback_);
  if (!pending_callback.is_null()) {
    std::move(pending_callback).Run(false);
  }
  if (old_degraded_recoverability_value !=
      trusted_vault_pb::DegradedRecoverabilityValue::kUnknown) {
    delegate_->OnDegradedRecoverabilityChanged(security_domain_);
  }
}

void DomainStateHandlerImpl::GetIsRecoverabilityDegraded(
    base::OnceCallback<void(bool)> cb) {
  if (last_refresh_time_.is_null()) {
    pending_get_is_recoverability_degraded_callback_ = std::move(cb);
  } else {
    std::move(cb).Run(degraded_recoverability_value_ ==
                      trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);
  }
  if (!next_refresh_timer_.IsRunning()) {
    Start();
  }
}

void DomainStateHandlerImpl::IsEnrolled(IsEnrolledCallback cb) {
  // TODO(crbug.com/597707930): Implement enrollment status checking.
  std::move(cb).Run(false, TrustedVaultClient::Staleness::kUnknown);
}

void DomainStateHandlerImpl::UpdateCurrentRefreshPeriod() {
  if (degraded_recoverability_value_ ==
      trusted_vault_pb::DegradedRecoverabilityValue::kDegraded) {
    current_refresh_period_ = kShortDegradedRecoverabilityRefreshPeriod;
    return;
  }
  current_refresh_period_ = kLongDegradedRecoverabilityRefreshPeriod;
}

void DomainStateHandlerImpl::Start() {
  base::UmaHistogramExactLinear(
      base::StrCat({"TrustedVault.TrustedVaultDegradedRecoverabilityValue.",
                    GetSecurityDomainNameForUma(security_domain_)}),
      degraded_recoverability_value_,
      trusted_vault_pb::DegradedRecoverabilityValue_ARRAYSIZE);
  next_refresh_timer_.Start(
      FROM_HERE,
      base::Time::Now() + ComputeTimeUntilNextRefresh(current_refresh_period_,
                                                      last_refresh_time_),
      this, &DomainStateHandlerImpl::Refresh);
}

void DomainStateHandlerImpl::Refresh() {
  // Since destroying the request object causes actual request cancellation, so
  // it's safe to use base::Unretained() here.
  ongoing_get_domain_state_request_ = connection_->DownloadSecurityDomainState(
      account_info_, security_domain_,
      base::BindOnce(&DomainStateHandlerImpl::OnSecurityDomainStateDownloaded,
                     base::Unretained(this)));
}

void DomainStateHandlerImpl::OnSecurityDomainStateDownloaded(
    SecurityDomainState state) {
  ongoing_get_domain_state_request_.reset();
  const TrustedVaultRecoverabilityStatus status = state.recoverability_status;
  base::UmaHistogramEnumeration(
      base::StrCat({"TrustedVault.RecoverabilityStatusOnRequestCompletion.",
                    GetSecurityDomainNameForUma(security_domain_)}),
      status);
  trusted_vault_pb::DegradedRecoverabilityValue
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
  if (!pending_get_is_recoverability_degraded_callback_.is_null()) {
    std::move(pending_get_is_recoverability_degraded_callback_)
        .Run(degraded_recoverability_value_ ==
             trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);
    pending_get_is_recoverability_degraded_callback_ = base::NullCallback();
  }
  if (degraded_recoverability_value_ != old_degraded_recoverability_value) {
    delegate_->OnDegradedRecoverabilityChanged(security_domain_);
    UpdateCurrentRefreshPeriod();
  }
  last_refresh_time_ = base::TimeTicks::Now();
  degraded_recoverability_storage_->SetDegradedRecoverabilityState(
      account_info_.gaia, security_domain_,
      MakeDegradedRecoverabilityState(degraded_recoverability_value_,
                                      base::Time::Now()));
  next_refresh_timer_.Start(FROM_HERE,
                            base::Time::Now() + current_refresh_period_, this,
                            &DomainStateHandlerImpl::Refresh);
}

}  // namespace trusted_vault
