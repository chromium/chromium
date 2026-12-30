// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_ENTERPRISE_CRITICAL_ACTION_OBSERVER_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_ENTERPRISE_CRITICAL_ACTION_OBSERVER_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "components/critical_actions/core/browser/critical_action_service_observer.h"
#include "components/keyed_service/core/keyed_service.h"

class Profile;

namespace critical_actions {
class CriticalActionService;
}  // namespace critical_actions

namespace enterprise_connectors {

inline constexpr char kCriticalActionReportingOutcomeHistogram[] =
    "Enterprise.CriticalActionReporting.Outcome";
inline constexpr char kCriticalActionFederatedLoginSourceHistogram[] =
    "Enterprise.CriticalActionReporting.FederatedLogin.Source";
// One histogram for each `EnterpriseCriticalActionFederatedLoginSource`.
inline constexpr char
    kCriticalActionFederatedLoginUrlResolutionActorHistogram[] =
        "Enterprise.CriticalActionReporting.FederatedLogin.UrlResolution.Actor";
inline constexpr char
    kCriticalActionFederatedLoginUrlResolutionPasswordManagerHistogram[] =
        "Enterprise.CriticalActionReporting.FederatedLogin.UrlResolution."
        "PasswordManager";
inline constexpr char
    kCriticalActionFederatedLoginUrlResolutionOtherHistogram[] =
        "Enterprise.CriticalActionReporting.FederatedLogin.UrlResolution.Other";

// The outcome of classifying a critical action for enterprise reporting.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(EnterpriseCriticalActionReportingOutcome)
enum class EnterpriseCriticalActionReportingOutcome {
  // The action matches the filter for enterprise reporting.
  kMatched = 0,
  // Actions of this type are not reported.
  kIgnoredActionType = 1,
  // Actions of this type are reported, but only the entry logged by the actor.
  kIgnoredActionSource = 2,
  kMaxValue = kIgnoredActionSource,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseCriticalActionReportingOutcome)

// The source of a federated-login critical action.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(EnterpriseCriticalActionFederatedLoginSource)
enum class EnterpriseCriticalActionFederatedLoginSource {
  // Any source other than the ones below. None logs federated logins today.
  kOther = 0,
  // The actor, which reports the login it performed.
  kActor = 1,
  // The password manager, which detects a FedCM or OAuth sign-in.
  kPasswordManager = 2,
  kMaxValue = kPasswordManager,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseCriticalActionFederatedLoginSource)

// Decides which critical actions from Critical Action History are reported as
// enterprise security events. For now it only classifies them and records
// `kCriticalActionReportingOutcomeHistogram`. For an action that would be
// reported it also resolves the page URL and records
// `kCriticalActionUrlResolutionHistogram`. Nothing is uploaded, and the URL is
// not kept.
//
// Federated logins are not reported. They are only measured, to decide how to
// report them: each one is counted by source in
// `kCriticalActionFederatedLoginSourceHistogram`, and the resolution of its
// page URL is recorded in the histogram of that source.
class EnterpriseCriticalActionObserver
    : public KeyedService,
      public critical_actions::CriticalActionServiceObserver {
 public:
  // `profile` must not be null and must outlive this object.
  // `critical_action_service` must not be null. It is observed until
  // `Shutdown()` is called or this object is destroyed, and must stay alive
  // until then.
  EnterpriseCriticalActionObserver(
      Profile* profile,
      critical_actions::CriticalActionService* critical_action_service);
  EnterpriseCriticalActionObserver(const EnterpriseCriticalActionObserver&) =
      delete;
  EnterpriseCriticalActionObserver& operator=(
      const EnterpriseCriticalActionObserver&) = delete;
  ~EnterpriseCriticalActionObserver() override;

  // KeyedService:
  void Shutdown() override;

  // critical_actions::CriticalActionServiceObserver:
  void OnCriticalActionSubmitted(
      const critical_actions::CriticalActionEntry& entry,
      std::optional<int64_t> navigation_id) override;

  bool IsObservingForTesting() const;

 private:
  // Records the source of the federated login `entry`, and how its page URL was
  // resolved in the histogram of that source.
  void RecordFederatedLogin(const critical_actions::CriticalActionEntry& entry,
                            std::optional<int64_t> navigation_id) const;

  // Resolves the page URL of `entry` and records how that went in
  // `histogram_name`. The URL itself is dropped.
  void RecordUrlResolution(std::string_view histogram_name,
                           const critical_actions::CriticalActionEntry& entry,
                           std::optional<int64_t> navigation_id) const;

  const raw_ref<Profile> profile_;
  base::ScopedObservation<critical_actions::CriticalActionService,
                          critical_actions::CriticalActionServiceObserver>
      observation_{this};
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_ENTERPRISE_CRITICAL_ACTION_OBSERVER_H_
