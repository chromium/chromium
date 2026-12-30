// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_service.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/notimplemented.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_registry.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_session.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "ui/base/interaction/element_tracker.h"

namespace metrics {

CriticalUserJourneyService::CriticalUserJourneyService(
    Profile* profile,
    std::unique_ptr<CriticalUserJourneyRegistry> registry)
    : profile_(profile) {
  if (!base::FeatureList::IsEnabled(kCriticalUserJourneyService)) {
    return;
  }

  CHECK(registry);
  registry_ = std::move(registry);

  for (const auto& journey : registry_->journeys()) {
    // Kill Switch: Skip registering triggers if the journey's feature flag is
    // disabled.
    if (!journey->IsEnabled()) {
      continue;
    }

    if (journey->steps().empty()) {
      continue;
    }

    const auto& trigger_step = journey->steps()[0];
    if (trigger_step->type == ui::InteractionSequence::StepType::kSubsequence) {
      for (const auto& branch : trigger_step->branches) {
        if (branch->steps().empty()) {
          continue;
        }
        RegisterJourneyTrigger(journey.get(), branch->steps()[0].get(),
                               branch->steps()[0]->metric_id);
      }
    } else {
      RegisterJourneyTrigger(journey.get(), trigger_step.get(), std::nullopt);
    }
  }
}

CriticalUserJourneyService::~CriticalUserJourneyService() = default;

void CriticalUserJourneyService::RegisterJourneyTrigger(
    const CriticalUserJourney* journey,
    const CriticalUserJourneyStep* step,
    std::optional<int> metric_id) {
  ui::ElementIdentifier trigger_id = step->id;
  auto callback =
      base::BindRepeating(&CriticalUserJourneyService::OnJourneyStarted,
                          base::Unretained(this), journey, metric_id);

  switch (step->type) {
    case ui::InteractionSequence::StepType::kShown:
      subscriptions_.push_back(ui::ElementTracker::GetElementTracker()
                                   ->AddElementShownInAnyContextCallback(
                                       trigger_id, std::move(callback)));
      break;
    case ui::InteractionSequence::StepType::kActivated:
      subscriptions_.push_back(ui::ElementTracker::GetElementTracker()
                                   ->AddElementActivatedInAnyContextCallback(
                                       trigger_id, std::move(callback)));
      break;
    case ui::InteractionSequence::StepType::kCustomEvent:
      subscriptions_.push_back(
          ui::ElementTracker::GetElementTracker()
              ->AddCustomEventInAnyContextCallback(step->custom_event_type,
                                                   std::move(callback)));
      break;
    case ui::InteractionSequence::StepType::kHidden:
    case ui::InteractionSequence::StepType::kSubsequence:
      NOTREACHED();
  }
}

void CriticalUserJourneyService::OnJourneyStarted(
    const CriticalUserJourney* journey,
    std::optional<int> metric_id,
    ui::TrackedElement* element) {
  // 1. Find and preempt any existing session for this journey.
  auto it = std::find_if(
      active_sessions_.begin(), active_sessions_.end(),
      [journey](const auto& s) { return s->journey() == journey; });

  if (it != active_sessions_.end()) {
    // Safely extract the session before erasing it from the vector.
    // If we erase it directly, the session's destructor will synchronously
    // trigger `OnJourneyEnded`, which also attempts to modify
    // `active_sessions_`. Mutating the vector while it is already in the middle
    // of `erase()` causes a re-entrancy crash.
    std::unique_ptr<CriticalUserJourneySession> old_session = std::move(*it);
    active_sessions_.erase(it);
    // old_session goes out of scope and is destroyed cleanly.
  }

  // 2. Start the new session.
  auto session = std::make_unique<CriticalUserJourneySession>(journey);
  auto* session_ptr = session.get();
  session->set_on_done_callback(
      base::BindOnce(&CriticalUserJourneyService::OnJourneyEnded,
                     base::Unretained(this), base::Unretained(session_ptr)));

  active_sessions_.push_back(std::move(session));
  session_ptr->Start(metric_id, element);
}

void CriticalUserJourneyService::OnJourneyEnded(
    CriticalUserJourneySession* session,
    CriticalUserJourneySession::JourneyResult result) {
  // Every terminal `JourneyResult` reaches `OnJourneyEnded()` so `session` is
  // removed from `active_sessions_` below. Exit-branch journeys outside
  // `[min_dwell, max_dwell]` arrive as `kAbandonedBelowDwell` or
  // `kAbandonedAboveDwell`, so they skip the HaTS survey and still clean up.
  const bool is_completed =
      result == CriticalUserJourneySession::JourneyResult::kCompleted;
  const bool is_abandoned =
      result == CriticalUserJourneySession::JourneyResult::kAbandoned;

  bool should_launch_survey = (is_completed || is_abandoned) &&
                              session->journey()->hats_params().has_value();

  // Apply split-rate probability gate for exit branches (F3 / Q1).
  if (is_abandoned && session->journey()->feature()) {
    const double exit_probability = base::GetFieldTrialParamByFeatureAsDouble(
        *session->journey()->feature(), "survey_probability_on_exit", 1.0);
    if (exit_probability <= 0.0) {
      should_launch_survey = false;
    } else if (exit_probability < 1.0) {
      const double roll = rand_double_callback_ ? rand_double_callback_.Run()
                                                : base::RandDouble();
      if (roll >= exit_probability) {
        should_launch_survey = false;
      }
    }
  }

  if (should_launch_survey) {
    const auto& params = *session->journey()->hats_params();
    if (auto* hats_service = HatsServiceFactory::GetForProfile(
            profile_, /*create_if_necessary=*/true)) {
      base::UmaHistogramEnumeration(
          base::StrCat({"CriticalUserJourney.", session->journey()->name(),
                        ".HaTSSurveyEvent"}),
          CriticalUserJourneyHaTSEvent::kTriggered);

      base::OnceClosure success_callback = base::BindOnce(
          &CriticalUserJourneyService::LogHaTSEventAndRunCallback,
          base::Unretained(this), session->journey()->name(),
          CriticalUserJourneyHaTSEvent::kShown, params.success_callback);
      base::OnceClosure failure_callback = base::BindOnce(
          &CriticalUserJourneyService::LogHaTSEventAndRunCallback,
          base::Unretained(this), session->journey()->name(),
          CriticalUserJourneyHaTSEvent::kFailed, params.failure_callback);

      auto product_specific_string_data = params.product_specific_string_data;
      product_specific_string_data[kCujJourneyOutcomeKey] =
          is_abandoned ? kCujJourneyOutcomeAbandoned
                       : kCujJourneyOutcomeCompleted;
      product_specific_string_data[kCujJourneyNameKey] =
          session->journey()->name();
      product_specific_string_data[kCujEntryStepKey] =
          session->hats_entry_point();
      product_specific_string_data[kCujJourneyDurationKey] =
          GetCujDurationBucket(session->GetTotalDuration());

      hats_service->LaunchSurvey(
          params.trigger, std::move(success_callback),
          std::move(failure_callback), params.product_specific_bits_data,
          product_specific_string_data, params.supplied_trigger_id,
          HatsService::SurveyOptions());
    }
  }

  auto it =
      std::find_if(active_sessions_.begin(), active_sessions_.end(),
                   [session](const auto& s) { return s.get() == session; });
  if (it != active_sessions_.end()) {
    active_sessions_.erase(it);
  }
}

void CriticalUserJourneyService::LogHaTSEventAndRunCallback(
    const std::string& journey_name,
    CriticalUserJourneyHaTSEvent event,
    base::RepeatingClosure callback) {
  base::UmaHistogramEnumeration(
      base::StrCat({"CriticalUserJourney.", journey_name, ".HaTSSurveyEvent"}),
      event);
  if (callback) {
    callback.Run();
  }
}

}  // namespace metrics
