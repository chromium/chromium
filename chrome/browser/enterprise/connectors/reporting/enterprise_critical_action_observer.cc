// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/enterprise_critical_action_observer.h"

#include <cstdint>
#include <optional>
#include <string_view>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/enterprise/connectors/reporting/critical_action_url_resolver.h"
#include "chrome/browser/profiles/profile.h"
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

EnterpriseCriticalActionFederatedLoginSource GetFederatedLoginSource(
    critical_actions::ActionSource action_source) {
  switch (action_source) {
    case critical_actions::ActionSource::kActor:
      return EnterpriseCriticalActionFederatedLoginSource::kActor;
    case critical_actions::ActionSource::kPasswordManager:
      return EnterpriseCriticalActionFederatedLoginSource::kPasswordManager;
    case critical_actions::ActionSource::kUnknown:
    case critical_actions::ActionSource::kAutofill:
      return EnterpriseCriticalActionFederatedLoginSource::kOther;
  }
  NOTREACHED();
}

std::string_view GetFederatedLoginUrlResolutionHistogram(
    EnterpriseCriticalActionFederatedLoginSource source) {
  switch (source) {
    case EnterpriseCriticalActionFederatedLoginSource::kOther:
      return kCriticalActionFederatedLoginUrlResolutionOtherHistogram;
    case EnterpriseCriticalActionFederatedLoginSource::kActor:
      return kCriticalActionFederatedLoginUrlResolutionActorHistogram;
    case EnterpriseCriticalActionFederatedLoginSource::kPasswordManager:
      return kCriticalActionFederatedLoginUrlResolutionPasswordManagerHistogram;
  }
  NOTREACHED();
}

}  // namespace

EnterpriseCriticalActionObserver::EnterpriseCriticalActionObserver(
    Profile* profile,
    critical_actions::CriticalActionService* critical_action_service)
    : profile_(CHECK_DEREF(profile)) {
  CHECK(critical_action_service);
  observation_.Observe(critical_action_service);
}

EnterpriseCriticalActionObserver::~EnterpriseCriticalActionObserver() = default;

void EnterpriseCriticalActionObserver::Shutdown() {
  // `CriticalActionService` requires its observers to be removed before it is
  // destroyed.
  observation_.Reset();
}

void EnterpriseCriticalActionObserver::OnCriticalActionSubmitted(
    const critical_actions::CriticalActionEntry& entry,
    std::optional<int64_t> navigation_id) {
  const EnterpriseCriticalActionReportingOutcome outcome = Classify(entry);
  base::UmaHistogramEnumeration(kCriticalActionReportingOutcomeHistogram,
                                outcome);

  // A federated login is measured whatever the outcome above is: it is not
  // reported yet, and the reporting rule will be based on this measurement.
  if (entry.action_type == critical_actions::ActionType::kFederatedLogin) {
    RecordFederatedLogin(entry, navigation_id);
  }

  if (outcome != EnterpriseCriticalActionReportingOutcome::kMatched) {
    return;
  }
  RecordUrlResolution(kCriticalActionUrlResolutionHistogram, entry,
                      navigation_id);
}

bool EnterpriseCriticalActionObserver::IsObservingForTesting() const {
  return observation_.IsObserving();
}

void EnterpriseCriticalActionObserver::RecordFederatedLogin(
    const critical_actions::CriticalActionEntry& entry,
    std::optional<int64_t> navigation_id) const {
  // Every entry is recorded, also when two sources log the same login: which
  // source to report is what this measurement is for.
  const EnterpriseCriticalActionFederatedLoginSource source =
      GetFederatedLoginSource(entry.action_source);
  base::UmaHistogramEnumeration(kCriticalActionFederatedLoginSourceHistogram,
                                source);
  RecordUrlResolution(GetFederatedLoginUrlResolutionHistogram(source), entry,
                      navigation_id);
}

void EnterpriseCriticalActionObserver::RecordUrlResolution(
    std::string_view histogram_name,
    const critical_actions::CriticalActionEntry& entry,
    std::optional<int64_t> navigation_id) const {
  // Nothing is uploaded yet, so only the way the URL was resolved is recorded.
  // The URL itself is dropped here.
  const CriticalActionPageUrl page_url = ResolveCriticalActionPageUrl(
      actor::ActorKeyedService::Get(&profile_.get()), entry, navigation_id);
  base::UmaHistogramEnumeration(histogram_name, page_url.resolution);
}

}  // namespace enterprise_connectors
