// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_ONBOARDING_TRACKER_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_ONBOARDING_TRACKER_H_

#include <variant>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/service/glic_onboarding_status.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

class PrefService;
class Profile;

namespace glic {

class GlicEnabling;

// Tracks profile onboarding milestones (Invoke, OptIn, and Prompt) and persists
// them in local profile preferences, as well as the one-shot consumer post-FRE
// funnel (FRE accepted -> first query -> first response). Owned by
// GlicProfileMetrics.
class GlicOnboardingTracker {
 public:
  GlicOnboardingTracker(Profile* profile, GlicEnabling* enabling);
  GlicOnboardingTracker(const GlicOnboardingTracker&) = delete;
  GlicOnboardingTracker& operator=(const GlicOnboardingTracker&) = delete;
  ~GlicOnboardingTracker();

  // Drops the enabling consent subscription and clears pending post-FRE state
  // during service shutdown.
  void Shutdown();

  void OnInvoke(mojom::InvocationSource source, ukm::SourceId source_id);
  void OnFreOptInShown(ukm::SourceId source_id);
  // Called when the user accepts the consumer FRE (not triggered on consent
  // pref changes, so Gemini Enterprise profiles do not record consumer FRE
  // funnel metrics).
  void OnFreAccepted();
  void OnPrompt(ukm::SourceId source_id);
  void OnResponseStopped(mojom::ResponseStopCause cause);

  OnboardingStatus GetStatus() const;

 private:
  struct AwaitingFirstQuery {
    base::TimeTicks fre_accepted_time;
    mojom::InvocationSource invocation_source;
  };
  struct AwaitingFirstResponse {
    base::TimeTicks first_query_time;
  };
  using PostFreState =
      std::variant<std::monostate, AwaitingFirstQuery, AwaitingFirstResponse>;

  void MigrateInitialOnboardingStatus(Profile* profile);
  void OnConsentChanged();
  void RecordFunnelStep(OnboardingFunnelStep step,
                        mojom::InvocationSource source,
                        ukm::SourceId source_id);

  GlicOnboardingStatus onboarding_status_;
  raw_ptr<Profile> profile_;
  raw_ptr<PrefService> pref_service_;
  raw_ptr<GlicEnabling> enabling_;
  base::CallbackListSubscription consent_subscription_;

  mojom::InvocationSource last_invocation_source_ =
      mojom::InvocationSource::kUnsupported;
  ukm::SourceId last_source_id_ = ukm::kInvalidSourceId;

  PostFreState post_fre_state_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_ONBOARDING_TRACKER_H_
