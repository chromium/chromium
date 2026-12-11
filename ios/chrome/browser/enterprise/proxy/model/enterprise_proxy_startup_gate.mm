// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_startup_gate.h"

#import <string_view>
#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/location.h"
#import "base/metrics/histogram_functions.h"

namespace {

constexpr std::string_view kOpenReasonHistogram =
    "Enterprise.SecureGateway.StartupGate.OpenReason";
constexpr std::string_view kTimeToOpenCachedRulesHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToOpen.CachedRules";
constexpr std::string_view kTimeToOpenNoCachedRulesHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToOpen.NoCachedRules";
constexpr std::string_view kTimeToRulesAppliedCachedRulesHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToRulesApplied.CachedRules";
constexpr std::string_view kTimeToRulesAppliedNoCachedRulesHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToRulesApplied.NoCachedRules";
constexpr std::string_view kHeldNavigationsHistogram =
    "Enterprise.SecureGateway.StartupGate.HeldNavigations";
constexpr std::string_view kBypassedNavigationsHistogram =
    "Enterprise.SecureGateway.StartupGate.BypassedNavigations";

}  // namespace

EnterpriseProxyStartupGate::EnterpriseProxyStartupGate(
    RuleCacheState rule_cache_state)
    : rule_cache_state_(rule_cache_state),
      creation_time_(base::TimeTicks::Now()) {
  // `base::Unretained(this)` is safe because `deadline_timer_` is owned by
  // `this` and stops when `this` is destroyed.
  deadline_timer_.Start(
      FROM_HERE, kDeadline,
      base::BindOnce(&EnterpriseProxyStartupGate::OnDeadlineExpired,
                     base::Unretained(this)));
}

EnterpriseProxyStartupGate::~EnterpriseProxyStartupGate() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool EnterpriseProxyStartupGate::IsOpen() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return opened_.is_signaled();
}

void EnterpriseProxyStartupGate::WaitUntilOpen(base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  opened_.Post(FROM_HERE, std::move(callback));
}

void EnterpriseProxyStartupGate::OnRulesApplied() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (rules_applied_) {
    return;
  }
  rules_applied_ = true;
  const base::TimeDelta elapsed = base::TimeTicks::Now() - creation_time_;
  base::UmaHistogramMediumTimes(
      rule_cache_state_ == RuleCacheState::kCachedRules
          ? kTimeToRulesAppliedCachedRulesHistogram
          : kTimeToRulesAppliedNoCachedRulesHistogram,
      elapsed);
  Open(OpenReason::kRulesApplied, elapsed);
}

void EnterpriseProxyStartupGate::RecordHeldNavigation() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!IsOpen());
  ++held_navigations_;
}

void EnterpriseProxyStartupGate::RecordBypassedNavigation() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!IsOpen());
  ++bypassed_navigations_;
}

base::WeakPtr<EnterpriseProxyStartupGate>
EnterpriseProxyStartupGate::GetWeakPtr() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return weak_ptr_factory_.GetWeakPtr();
}

void EnterpriseProxyStartupGate::OnDeadlineExpired() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Open(OpenReason::kDeadline, base::TimeTicks::Now() - creation_time_);
}

void EnterpriseProxyStartupGate::Open(OpenReason reason,
                                      base::TimeDelta elapsed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (opened_.is_signaled()) {
    return;
  }
  deadline_timer_.Stop();
  base::UmaHistogramEnumeration(kOpenReasonHistogram, reason);
  base::UmaHistogramMediumTimes(
      rule_cache_state_ == RuleCacheState::kCachedRules
          ? kTimeToOpenCachedRulesHistogram
          : kTimeToOpenNoCachedRulesHistogram,
      elapsed);
  base::UmaHistogramCounts100(kHeldNavigationsHistogram, held_navigations_);
  base::UmaHistogramCounts100(kBypassedNavigationsHistogram,
                              bypassed_navigations_);
  opened_.Signal();
}
