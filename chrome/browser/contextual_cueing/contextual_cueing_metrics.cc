// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_cueing/contextual_cueing_metrics.h"

#include "base/metrics/histogram_functions.h"
#include "base/metrics/metrics_hashes.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_cueing/contextual_cueing_service.h"
#include "chrome/browser/contextual_cueing/cue_target.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_cueing/prefs.h"
#include "chrome/browser/private_insights/private_insights_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/channel_info.h"
#include "components/contextual_cueing/contextual_cueing_enums.h"
#include "components/private_insights/contextual_cue_log_event_helpers.h"
#include "components/private_insights/events/contextual_cue_log_event.pb.h"
#include "components/private_insights/private_insights_features.h"
#include "components/private_insights/private_insights_service.h"
#include "components/variations/service/variations_service.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/web_contents.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace contextual_cueing {

namespace {

std::string InteractionTypeToString(ContextualCueingInteraction interaction) {
  switch (interaction) {
    case ContextualCueingInteraction::kCueClicked:
      return "Clicked";
    case ContextualCueingInteraction::kCueDismissed:
      return "Dismissed";
    case ContextualCueingInteraction::kCueEditPrompt:
      return "EditPrompt";
    case ContextualCueingInteraction::kCueSuggestionsSettings:
      return "Settings";
  }
}

int BucketTabCount(int raw_count) {
  return ukm::GetExponentialBucketMin(raw_count, 1.5);
}

void PopulateSystemProfile(
    private_insights::events::CoarseSystemProfile* profile) {
  private_insights::PopulateCommonSystemProfile(profile);
  profile->set_chrome_channel(
      std::string(version_info::GetChannelString(chrome::GetChannel())));
  if (g_browser_process) {
    profile->set_language(g_browser_process->GetApplicationLocale());
    if (auto* variations_service = g_browser_process->variations_service()) {
      profile->set_country(variations_service->GetStoredPermanentCountry());
    }
  }
}

std::optional<std::pair<std::string, std::string>> ExtractFromTabHandle(
    const tabs::TabHandle& handle) {
  if (auto* tab = handle.Get()) {
    return std::make_pair(tab->GetURL().spec(),
                          base::UTF16ToUTF8(tab->GetTitle()));
  }
  return std::nullopt;
}

std::optional<UcbTargetKey> InferGlicUcbTargetKeyFromCuj(
    std::string_view suggested_cuj) {
  switch (GetSurveyCategory(CueTargetType::kGlic, std::string(suggested_cuj))) {
    case ContextualCueSurveyCategory::kShopping:
      return UcbTargetKey::kGlicShopping;
    case ContextualCueSurveyCategory::kEducation:
      return UcbTargetKey::kGlicEdu;
    case ContextualCueSurveyCategory::kTravel:
      return UcbTargetKey::kGlicTravel;
    case ContextualCueSurveyCategory::kIndigo:
    case ContextualCueSurveyCategory::kUnknown:
      return std::nullopt;
  }
}

}  // namespace

namespace internal {

private_insights::events::ContextualCueLogEvent CreateContextualCueLogEvent(
    private_insights::events::ContextualCueLogEvent::EventType event_type,
    const std::string& cue_id,
    CueTargetType cue_type,
    const optimization_guide::proto::ContextualCue& cue,
    tabs::TabInterface* active_tab,
    const std::vector<tabs::TabHandle>& tabs_to_show,
    const std::vector<optimization_guide::proto::Tab>& background_tabs,
    const std::string& cuj,
    base::TimeDelta shown_duration) {
  private_insights::events::ContextualCueLogEvent event;
  event.set_cue_id(cue_id);
  event.set_event_type(event_type);
  event.set_event_timestamp_ms(
      base::Time::Now().InMillisecondsSinceUnixEpoch());
  event.set_shown_duration_ms(shown_duration.InMilliseconds());

  PopulateSystemProfile(event.mutable_system_profile());

  if (active_tab) {
    private_insights::PopulateActivePage(
        active_tab->GetURL(), base::UTF16ToUTF8(active_tab->GetTitle()),
        event.mutable_cue_context()->mutable_active_page());
  }

  event.mutable_cue_context()->set_recent_pages(
      private_insights::SerializeCollectionToPageInfoJson(
          background_tabs, private_insights::ExtractFromProtoTab));

  event.mutable_cue_context()->set_tabs_shown(
      private_insights::SerializeCollectionToPageInfoJson(
          tabs_to_show, ExtractFromTabHandle));

  private_insights::PopulateCueDetails(cue, cuj, GetName(cue_type),
                                       event.mutable_cue_details());

  return event;
}

}  // namespace internal

void RecordCueShownMetrics(ukm::SourceId source_id,
                           std::string_view cuj,
                           const CueTabMetrics& tab_metrics,
                           base::TimeDelta latency,
                           bool is_pdf) {
  base::UmaHistogramSparse("ContextualCueing.V2.CueShown",
                           base::HashMetricName(cuj));
  if (is_pdf) {
    base::UmaHistogramSparse("ContextualCueing.V2.CueShown.PageType.Pdf",
                             base::HashMetricName(cuj));
  }
  base::UmaHistogramTimes("ContextualCueing.V2.CueShownLatency", latency);

  auto* ukm_recorder = ukm::UkmRecorder::Get();
  ukm::builders::ContextualCueing_CueShown(source_id)
      .SetSuggestedCujCategory(base::HashMetricName(cuj))
      .SetMatchedTabCount(BucketTabCount(tab_metrics.matched_count))
      .SetMissingTabCount(BucketTabCount(tab_metrics.missing_count))
      .SetNavigatedAwayTabCount(
          BucketTabCount(tab_metrics.navigated_away_count))
      .SetProactiveCueLatencyAfterPageLoad(latency.InMilliseconds())
      .SetProactiveCueDecision(
          static_cast<int64_t>(ContextualCueingDecision::kSuccess))
      .Record(ukm_recorder);
}

void RecordContextualCueingInteraction(
    ContextualCueingInteraction contextual_cueing_interaction,
    const std::string& cuj,
    ukm::SourceId source_id,
    base::TimeDelta shown_duration,
    bool is_pdf) {
  base::UmaHistogramEnumeration("ContextualCueing.V2.CueInteraction",
                                contextual_cueing_interaction);
  if (is_pdf) {
    base::UmaHistogramEnumeration(
        "ContextualCueing.V2.CueInteraction.PageType.Pdf",
        contextual_cueing_interaction);
  }

  std::string histogram_name =
      "ContextualCueing.V2.CueInteraction." +
      InteractionTypeToString(contextual_cueing_interaction);
  base::UmaHistogramSparse(histogram_name, base::HashMetricName(cuj));

  auto* ukm_recorder = ukm::UkmRecorder::Get();
  ukm::builders::ContextualCueing_CueInteraction(source_id)
      .SetProactiveCueShownDurationMs(ukm::GetExponentialBucketMinForUserTiming(
          shown_duration.InMilliseconds()))
      .SetProactiveCueInteraction(
          static_cast<int64_t>(contextual_cueing_interaction))
      .Record(ukm_recorder);
}

void RecordContextualCueingDecision(
    ukm::SourceId source_id,
    ContextualCueingDecision contextual_cueing_decision) {
  base::UmaHistogramEnumeration("ContextualCueing.V2.Decision",
                                contextual_cueing_decision);

  // If the decision is kSuccess, RecordCueShownMetrics will record the
  // ProactiveCueDecision UKM instead.
  if (contextual_cueing_decision != ContextualCueingDecision::kSuccess) {
    auto* ukm_recorder = ukm::UkmRecorder::Get();
    ukm::builders::ContextualCueing_CueShown(source_id)
        .SetProactiveCueDecision(
            static_cast<int64_t>(contextual_cueing_decision))
        .Record(ukm_recorder);
  }
}

void RecordUcbSelectionOutcome(UcbSelectionOutcome outcome) {
  base::UmaHistogramEnumeration("ContextualCueing.V2.UcbSelectionOutcome",
                                outcome);
}

void RecordUcbVerticalAlignment(UcbTargetKey winning_ucb_key,
                                std::string_view suggested_cuj,
                                bool matched_multiple_ucb_keys) {
  const std::optional<UcbTargetKey> inferred_key =
      InferGlicUcbTargetKeyFromCuj(suggested_cuj);
  UcbVerticalAlignment alignment;
  if (!inferred_key.has_value()) {
    alignment = UcbVerticalAlignment::kUnknownCuj;
  } else if (*inferred_key == winning_ucb_key) {
    alignment = UcbVerticalAlignment::kMatch;
  } else {
    alignment = UcbVerticalAlignment::kMismatch;
  }

  base::UmaHistogramEnumeration(
      matched_multiple_ucb_keys
          ? "ContextualCueing.V2.UcbVerticalAlignment.MultiVertical"
          : "ContextualCueing.V2.UcbVerticalAlignment.SingleVertical",
      alignment);
}

void RecordCueFormFactorShown(std::string_view cuj, CueFormFactor form_factor) {
  base::UmaHistogramEnumeration("ContextualCueing.V2.CueFormFactor.Shown",
                                form_factor);
  if (!cuj.empty()) {
    base::UmaHistogramSparse(
        base::StrCat(
            {"ContextualCueing.V2.CueFormFactor.Shown.", GetName(form_factor)}),
        base::HashMetricName(cuj));
  }
}

void RecordCueFormFactorHidden(std::string_view cuj,
                               CueFormFactor form_factor) {
  base::UmaHistogramEnumeration("ContextualCueing.V2.CueFormFactor.Hidden",
                                form_factor);
  if (!cuj.empty()) {
    base::UmaHistogramSparse(
        base::StrCat({"ContextualCueing.V2.CueFormFactor.Hidden.",
                      GetName(form_factor)}),
        base::HashMetricName(cuj));
  }
}

void RecordChipClickedCollapsedDuration(base::TimeDelta collapsed_duration) {
  base::UmaHistogramLongTimes(
      "ContextualCueing.V2.ChipClicked.CollapsedDuration", collapsed_duration);
}

void RecordCueShownToPrivateInsights(
    Profile* profile,
    const std::string& cue_id,
    CueTargetType cue_type,
    const optimization_guide::proto::ContextualCue& cue,
    tabs::TabInterface* active_tab,
    const std::vector<tabs::TabHandle>& tabs_to_show,
    const std::vector<optimization_guide::proto::Tab>& background_tabs,
    const std::string& cuj) {
  if (!kEnablePrivateInsightsLogging.Get()) {
    return;
  }
  auto* private_insights_service =
      private_insights::PrivateInsightsServiceFactory::GetForProfile(profile);
  if (!private_insights_service) {
    return;
  }

  auto event = internal::CreateContextualCueLogEvent(
      private_insights::events::ContextualCueLogEvent::SHOWN, cue_id, cue_type,
      cue, active_tab, tabs_to_show, background_tabs, cuj);

  private_insights_service->LogContextualCueEvent(std::move(event));
}

void RecordCueingInteractionToPrivateInsights(
    Profile* profile,
    const std::string& cue_id,
    CueTargetType cue_type,
    const optimization_guide::proto::ContextualCue& cue,
    tabs::TabInterface* active_tab,
    const std::vector<tabs::TabHandle>& tabs_to_show,
    const std::vector<optimization_guide::proto::Tab>& background_tabs,
    ContextualCueingInteraction interaction_type,
    const std::string& cuj,
    base::TimeDelta shown_duration) {
  if (!kEnablePrivateInsightsLogging.Get()) {
    return;
  }
  auto* private_insights_service =
      private_insights::PrivateInsightsServiceFactory::GetForProfile(profile);
  if (!private_insights_service) {
    return;
  }

  private_insights::events::ContextualCueLogEvent::EventType event_type;
  switch (interaction_type) {
    case ContextualCueingInteraction::kCueClicked:
      event_type = private_insights::events::ContextualCueLogEvent::CLICKED;
      break;
    case ContextualCueingInteraction::kCueDismissed:
      event_type = private_insights::events::ContextualCueLogEvent::DISMISSED;
      break;
    case ContextualCueingInteraction::kCueSuggestionsSettings:
      event_type =
          private_insights::events::ContextualCueLogEvent::CLICKED_SETTINGS;
      break;
    case ContextualCueingInteraction::kCueEditPrompt:
      event_type = private_insights::events::ContextualCueLogEvent::EDIT_PROMPT;
      break;
  }

  auto event = internal::CreateContextualCueLogEvent(
      event_type, cue_id, cue_type, cue, active_tab, tabs_to_show,
      background_tabs, cuj, shown_duration);

  private_insights_service->LogContextualCueEvent(std::move(event));
}

}  // namespace contextual_cueing
