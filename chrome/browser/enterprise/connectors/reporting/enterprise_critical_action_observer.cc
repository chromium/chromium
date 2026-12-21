// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/enterprise_critical_action_observer.h"

#include <cstdint>
#include <optional>

#include "base/metrics/histogram_functions.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/critical_action_types.h"

namespace enterprise_connectors {

namespace {

EnterpriseCriticalActionReportingOutcome Classify(
    const critical_actions::CriticalActionEntry& entry) {
  if (entry.action_type !=
      critical_actions::ActionType::kGooglePasswordManager) {
    return EnterpriseCriticalActionReportingOutcome::kIgnoredActionType;
  }
  // An action performed by the actor can also be logged by another source,
  // e.g. the password manager. Only the actor's entry matches, so that such an
  // action is counted once.
  if (entry.action_source != critical_actions::ActionSource::kActor) {
    return EnterpriseCriticalActionReportingOutcome::kIgnoredActionSource;
  }
  return EnterpriseCriticalActionReportingOutcome::kMatched;
}

}  // namespace

EnterpriseCriticalActionObserver::EnterpriseCriticalActionObserver(
    critical_actions::CriticalActionService* critical_action_service) {
  if (critical_action_service) {
    observation_.Observe(critical_action_service);
  }
}

EnterpriseCriticalActionObserver::~EnterpriseCriticalActionObserver() = default;

void EnterpriseCriticalActionObserver::Shutdown() {
  // `CriticalActionService` requires its observers to be removed before it is
  // destroyed.
  observation_.Reset();
}

void EnterpriseCriticalActionObserver::OnCriticalActionSubmitted(
    const critical_actions::CriticalActionEntry& entry,
    std::optional<int64_t> /*navigation_id*/) {
  base::UmaHistogramEnumeration(kCriticalActionReportingOutcomeHistogram,
                                Classify(entry));
}

bool EnterpriseCriticalActionObserver::IsObservingForTesting() const {
  return observation_.IsObserving();
}

}  // namespace enterprise_connectors
