// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_onboarding_tracker.h"

#include <utility>
#include <variant>

#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/time/time.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/service/glic_onboarding_status.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"

namespace glic {

// Onboarding state machine:
//
//                     +-------------------+
//                     |  kNoInteraction   |
//                     +-------------------+
//                       /               \
//     OnConsentChanged /                 \ OnInvoke
//                     v                   v
//     +-----------------------+     +-----------------------+
//     | kOptedInButNotInvoked |     | kNotOptedInButInvoked |
//     +-----------------------+     +-----------------------+
//                 \                     /             \
//         OnInvoke \  OnConsentChanged /               \ OnPrompt
//                   v                 v                 v
//                 +---------------------+     +--------------------+
//                 |  kOptedInAndInvoked |     | kPromptWithNoOptIn |
//                 +---------------------+     +--------------------+
//                            \                   /
//                    OnPrompt \                 / OnConsentChanged
//                              v               v
//                            +--------------------+
//                            |  kPromptAndOptIn   |
//                            +--------------------+

GlicOnboardingTracker::GlicOnboardingTracker(Profile* profile,
                                             GlicEnabling* enabling)
    : onboarding_status_(profile ? profile->GetPrefs() : nullptr),
      profile_(profile),
      pref_service_(profile ? profile->GetPrefs() : nullptr),
      enabling_(enabling) {
  CHECK(profile);
  CHECK(pref_service_);

  MigrateInitialOnboardingStatus(profile);

  if (enabling) {
    consent_subscription_ =
        enabling->RegisterOnConsentChanged(base::BindRepeating(
            &GlicOnboardingTracker::OnConsentChanged, base::Unretained(this)));
  }
}

void GlicOnboardingTracker::RecordFunnelStep(OnboardingFunnelStep step,
                                             mojom::InvocationSource source,
                                             ukm::SourceId source_id) {
  ukm::SourceId chosen_source_id =
      (source_id != ukm::kInvalidSourceId) ? source_id : ukm::NoURLSourceId();

  ukm::builders::Glic_Onboarding(chosen_source_id)
      .SetFunnelStep(static_cast<int64_t>(step))
      .SetInvocationSource(static_cast<int64_t>(source))
      .Record(ukm::UkmRecorder::Get());
}

void GlicOnboardingTracker::OnConsentChanged() {
  if (!enabling_ || !enabling_->HasConsented()) {
    return;
  }
  OnboardingStatus current_status = GetStatus();
  if (current_status == OnboardingStatus::kNotOptedInButInvoked ||
      current_status == OnboardingStatus::kPromptWithNoOptIn) {
    RecordFunnelStep(OnboardingFunnelStep::kFreOptInAccepted,
                     last_invocation_source_, last_source_id_);
  }
  if (current_status == OnboardingStatus::kNoInteraction) {
    onboarding_status_.SetStatus(OnboardingStatus::kOptedInButNotInvoked);
  } else if (current_status == OnboardingStatus::kNotOptedInButInvoked) {
    onboarding_status_.SetStatus(OnboardingStatus::kOptedInAndInvoked);
  } else if (current_status == OnboardingStatus::kPromptWithNoOptIn) {
    onboarding_status_.SetStatus(OnboardingStatus::kPromptAndOptIn);
    base::RecordAction(base::UserMetricsAction("Glic.Onboarding.Completed"));
  }
}

GlicOnboardingTracker::~GlicOnboardingTracker() = default;

void GlicOnboardingTracker::Shutdown() {
  consent_subscription_ = {};
  post_fre_state_ = std::monostate{};
}

OnboardingStatus GlicOnboardingTracker::GetStatus() const {
  return onboarding_status_.GetStatus();
}

void GlicOnboardingTracker::MigrateInitialOnboardingStatus(Profile* profile) {
  if (GetStatus() != OnboardingStatus::kNoInteraction) {
    return;
  }
  prefs::FreStatus consent = GlicEnabling::GetCompletedFre(profile);
  if (consent == prefs::FreStatus::kCompleted) {
    onboarding_status_.SetStatus(OnboardingStatus::kOptedInAndInvoked);
  } else if (consent == prefs::FreStatus::kIncomplete) {
    onboarding_status_.SetStatus(OnboardingStatus::kNotOptedInButInvoked);
  }
}

void GlicOnboardingTracker::OnInvoke(mojom::InvocationSource source,
                                     ukm::SourceId source_id) {
  pref_service_->SetTime(prefs::kGlicLastInvokedTime, base::Time::Now());
  if (source != mojom::InvocationSource::kTabRestore &&
      source != mojom::InvocationSource::kReshowInactive &&
      source != mojom::InvocationSource::kDetachAttachButton) {
    last_invocation_source_ = source;
  }
  last_source_id_ = source_id;

  if (!enabling_ || !enabling_->HasConsented()) {
    RecordFunnelStep(OnboardingFunnelStep::kNewUserOpen, source, source_id);
  }

  OnboardingStatus current_status = GetStatus();
  // Resolved per call: this tracker is built during GlicKeyedService
  // construction, when GetGlicProviderSpec() still returns the Consumer
  // fallback (b/574535435).
  GlicMetricReporter metric_reporter(profile_);
  metric_reporter.RecordEnumeration("Onboarding.Invoked.Status",
                                    current_status);
  if (current_status == OnboardingStatus::kNoInteraction) {
    onboarding_status_.SetStatus(OnboardingStatus::kNotOptedInButInvoked);
  } else if (current_status == OnboardingStatus::kOptedInButNotInvoked) {
    onboarding_status_.SetStatus(OnboardingStatus::kOptedInAndInvoked);
  }
}

void GlicOnboardingTracker::OnFreOptInShown(ukm::SourceId source_id) {
  last_source_id_ = source_id;

  RecordFunnelStep(OnboardingFunnelStep::kFreOptInShown,
                   last_invocation_source_, source_id);
}

void GlicOnboardingTracker::OnFreAccepted() {
  post_fre_state_ = AwaitingFirstQuery{
      .fre_accepted_time = base::TimeTicks::Now(),
      .invocation_source = last_invocation_source_,
  };
}

void GlicOnboardingTracker::OnPrompt(ukm::SourceId source_id) {
  pref_service_->SetTime(prefs::kGlicLastPromptTime, base::Time::Now());
  OnboardingStatus current_status = GetStatus();
  GlicMetricReporter metric_reporter(profile_);
  metric_reporter.RecordEnumeration("Onboarding.PromptSubmitted.Status",
                                    current_status);

  if (current_status != OnboardingStatus::kPromptAndOptIn) {
    RecordFunnelStep(OnboardingFunnelStep::kFirstPromptSubmitted,
                     last_invocation_source_, source_id);
  }

  if (current_status == OnboardingStatus::kNotOptedInButInvoked) {
    onboarding_status_.SetStatus(OnboardingStatus::kPromptWithNoOptIn);
  } else if (current_status == OnboardingStatus::kOptedInAndInvoked) {
    onboarding_status_.SetStatus(OnboardingStatus::kPromptAndOptIn);
    base::RecordAction(base::UserMetricsAction("Glic.Onboarding.Completed"));
  }

  if (auto* awaiting = std::get_if<AwaitingFirstQuery>(&post_fre_state_)) {
    const AwaitingFirstQuery state = *awaiting;
    const base::TimeTicks now = base::TimeTicks::Now();
    post_fre_state_ = AwaitingFirstResponse{.first_query_time = now};

    const base::TimeDelta delta = now - state.fre_accepted_time;
    base::RecordAction(base::UserMetricsAction("Glic.Fre.InputSubmitted"));
    // Justification: Only the consumer FRE store calls OnFreAccepted(), so
    // Gemini Enterprise profiles never record this.
    base::UmaHistogramLongTimes("Glic.FreToFirstQueryTime", delta);
    // Justification: Only the consumer FRE store calls OnFreAccepted(), so
    // Gemini Enterprise profiles never record this.
    base::UmaHistogramCustomTimes("Glic.FreToFirstQueryTimeMax24H", delta,
                                  base::Milliseconds(1), base::Hours(24), 50);
    // Justification: Only the consumer FRE store calls OnFreAccepted(), so
    // Gemini Enterprise profiles never record this.
    base::UmaHistogramEnumeration("Glic.Fre.UserInput.InvocationSource",
                                  state.invocation_source);
  } else {
    // A new input before the first post-FRE query reported a response
    // supersedes it: whatever answers now is not the first response.
    post_fre_state_ = std::monostate{};
  }
}

void GlicOnboardingTracker::OnResponseStopped(mojom::ResponseStopCause cause) {
  auto* awaiting = std::get_if<AwaitingFirstResponse>(&post_fre_state_);
  if (!awaiting) {
    return;
  }
  const base::TimeTicks first_query_time = awaiting->first_query_time;
  post_fre_state_ = std::monostate{};

  base::RecordAction(base::UserMetricsAction("Glic.Fre.FirstResponse"));
  // Justification: Consumer FRE funnel metric matching Glic.Fre.UserInput.*.
  base::UmaHistogramEnumeration("Glic.Fre.FirstResponse.StopCause", cause);
  // Justification: Consumer FRE funnel metric matching
  // Glic.FreToFirstQueryTime.
  base::UmaHistogramMediumTimes("Glic.Fre.FirstResponseTime",
                                base::TimeTicks::Now() - first_query_time);
}

}  // namespace glic
