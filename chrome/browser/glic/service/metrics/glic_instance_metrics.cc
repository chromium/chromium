// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_cui_tracker.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_fre_impression_cui_tracker.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/glic_response_completion_cui_tracker.h"
#include "chrome/browser/glic/public/glic_submit_query_cui_tracker.h"
#include "chrome/browser/glic/service/glic_instance_helper.h"
#include "chrome/browser/glic/service/glic_state_tracker.h"
#include "chrome/browser/glic/service/metrics/glic_instance_helper_metrics.h"
#include "chrome/browser/glic/service/metrics/glic_metrics_session_manager.h"
#include "chrome/browser/glic/service/metrics/glic_structured_metrics_conversions.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/enterprise/browser/reporting/saas_usage/saas_usage_reporting_controller.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/metrics/structured/buildflags/buildflags.h"
#include "components/prefs/pref_service.h"
#include "components/skills/public/skills_metrics.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/net_errors.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
#include "components/metrics/structured/structured_events.h"
#include "components/metrics/structured/structured_metrics_client.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#endif

namespace glic {

// User actions are not split by provider; histograms carry the provider split.

namespace {

struct GuestMilestoneSpec {
  GlicInstanceMetrics::GuestMilestone milestone;
  std::string_view metric_prefix;
  bool suppress_during_blocking_fre;
};

constexpr auto kGuestMilestoneSpecs = std::to_array<GuestMilestoneSpec>({
    {GlicInstanceMetrics::GuestMilestone::kActionable,
     "Instance.TimeToActionable.", /*suppress_during_blocking_fre=*/false},
    {GlicInstanceMetrics::GuestMilestone::kSubmittable,
     "Instance.TimeToSubmittable.", /*suppress_during_blocking_fre=*/true},
});

static_assert(kGuestMilestoneSpecs.size() ==
              GlicInstanceMetrics::kGuestMilestoneCount);
static_assert([] {
  for (size_t i = 0; i < GlicInstanceMetrics::kGuestMilestoneCount; ++i) {
    if (static_cast<size_t>(kGuestMilestoneSpecs[i].milestone) != i ||
        kGuestMilestoneSpecs[i].metric_prefix.empty() ||
        kGuestMilestoneSpecs[i].metric_prefix.back() != '.') {
      return false;
    }
  }
  return true;
}());

SafeEmbedderKey ToSafeKey(const EmbedderKey& key) {
  return std::visit(
      absl::Overload{[](const SidePanelEmbedderKey& key) -> SafeEmbedderKey {
                       return SafeEmbedderKey(key.tab->GetHandle());
                     },
                     [](const FloatingEmbedderKey& key) -> SafeEmbedderKey {
                       return SafeEmbedderKey(key);
                     }},
      key);
}

std::string_view GetInputModeString(mojom::WebClientMode input_mode) {
  switch (input_mode) {
    case mojom::WebClientMode::kText:
      return "Text";
    case mojom::WebClientMode::kAudio:
      return "Audio";
    case mojom::WebClientMode::kUnknown:
      return "Unknown";
  }
}

EmbedderType GetEmbedderTypeFromShowOptions(const ShowOptions& options) {
  if (std::holds_alternative<SidePanelShowOptions>(options.embedder_options)) {
    return EmbedderType::kSidePanel;
  }
  if (std::holds_alternative<FloatingShowOptions>(options.embedder_options)) {
    return EmbedderType::kFloaty;
  }
  return EmbedderType::kUnknown;
}

GlicTurnSource GetTurnSource(EmbedderType ui_mode,
                             mojom::WebClientMode input_mode) {
  bool is_audio = false;
  switch (input_mode) {
    case mojom::WebClientMode::kText:
      break;
    case mojom::WebClientMode::kAudio:
      is_audio = true;
      break;
    case mojom::WebClientMode::kUnknown:
      return GlicTurnSource::kUnknown;
  }
  switch (ui_mode) {
    case EmbedderType::kSidePanel:
      return is_audio ? GlicTurnSource::kSidePanelAudio
                      : GlicTurnSource::kSidePanelText;
    case EmbedderType::kFloaty:
      return is_audio ? GlicTurnSource::kFloatyAudio
                      : GlicTurnSource::kFloatyText;
    case EmbedderType::kTab:
      return is_audio ? GlicTurnSource::kTabAudio : GlicTurnSource::kTabText;
    case EmbedderType::kUnknown:
      return GlicTurnSource::kUnknown;
  }
}

void RecordSelectionOverlayMetrics(
    bool is_capture_region_enabled,
    const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs,
    const GlicMetricReporter& reporter) {
// Selection Overlays are not currently implemented on Android.
#if !BUILDFLAG(IS_ANDROID)
  int selection_areas_count = 0;
  std::vector<int> polyline_point_counts;
  for (tabs::TabInterface* tab : pinned_tabs) {
    if (auto* web_contents = tab->GetContents()) {
      if (auto* selection_overlay_controller =
              SelectionOverlayController::FromTabWebContents(web_contents)) {
        selection_areas_count +=
            selection_overlay_controller->GetSelectedRegionCount();
        std::vector<int> counts =
            selection_overlay_controller->GetPolylineCounts();
        polyline_point_counts.insert(polyline_point_counts.end(),
                                     counts.begin(), counts.end());
      }
    }
  }
  if (is_capture_region_enabled) {
    reporter.RecordExactLinear("Instance.InputSubmitted.SelectionCount",
                               selection_areas_count, 10);
  }
  if (features::IsGlicRegionSelectionLineAllowed()) {
    for (int count : polyline_point_counts) {
      reporter.RecordCounts1000(
          "Instance.InputSubmitted.Selection.PolylinePointCount", count);
    }
  }
#endif
}

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
// Translates GlicInstanceMetrics::FreDecision into the structured metrics
// enum; exhaustive so a new decision without a structured.xml variant fails
// to compile.
metrics::structured::events::v2::glic::GlicFreDecision ToStructuredFreDecision(
    GlicInstanceMetrics::FreDecision decision) {
  using Decision = metrics::structured::events::v2::glic::GlicFreDecision;
  using FreDecision = GlicInstanceMetrics::FreDecision;
  switch (decision) {
    case FreDecision::kAccepted:
      return Decision::ACCEPTED;
    case FreDecision::kNoThanks:
      return Decision::NO_THANKS;
    case FreDecision::kPanelClosed:
      return Decision::PANEL_CLOSED;
    case FreDecision::kInstanceDestroyed:
      return Decision::INSTANCE_DESTROYED;
    case FreDecision::kAcceptedElsewhere:
      return Decision::ACCEPTED_ELSEWHERE;
  }
}

// As above, for GlicInstanceMetrics::TurnEnd.
metrics::structured::events::v2::glic::GlicTurnEnd ToStructuredTurnEnd(
    GlicInstanceMetrics::TurnEnd end) {
  using End = metrics::structured::events::v2::glic::GlicTurnEnd;
  using TurnEnd = GlicInstanceMetrics::TurnEnd;
  switch (end) {
    case TurnEnd::kResponseCompleted:
      return End::RESPONSE_COMPLETED;
    case TurnEnd::kStoppedByUser:
      return End::STOPPED_BY_USER;
    case TurnEnd::kStoppedOther:
      return End::STOPPED_OTHER;
    case TurnEnd::kSuperseded:
      return End::SUPERSEDED;
    case TurnEnd::kInstanceDestroyed:
      return End::INSTANCE_DESTROYED;
  }
}
#endif

std::string_view GetTurnModeSuffix(bool is_actor) {
  return is_actor ? ".Actor" : ".Default";
}

}  // namespace

GlicInstanceMetrics::TurnInfo::TurnInfo() = default;
GlicInstanceMetrics::TurnInfo::~TurnInfo() = default;

GlicInstanceMetrics::GlicInstanceMetrics(
    const metrics::ProfileMetricsService* profile_metrics_service,
    Profile* profile)
    : creation_time_(base::TimeTicks::Now()),
      metric_reporter_(profile),
      session_manager_(this, metric_reporter_),
      profile_metrics_service_(CHECK_DEREF(profile_metrics_service)),
      saas_usage_reporting_controller_(nullptr),
      profile_(profile),
      pref_service_(profile ? profile->GetPrefs() : nullptr) {
  CHECK(profile);
  // Used in the unit tests.
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Created"));
  // Not split: recorded by GlicStateTracker, not this class.
  activity_tracker_ = std::make_unique<GlicStateTracker>(
      false, "Glic.Instance.UninterruptedActiveDuration");
  visibility_tracker_ = std::make_unique<GlicStateTracker>(
      false, "Glic.Instance.UninterruptedVisibleDuration");
  LogEvent(GlicInstanceEvent::kInstanceCreated);
}

GlicInstanceMetrics::GlicInstanceMetrics(
    const metrics::ProfileMetricsService* profile_metrics_service,
    GlicSharingManagerInternal* sharing_manager,
    enterprise_reporting::SaasUsageReportingController*
        saas_usage_reporting_controller,
    Profile* profile)
    : creation_time_(base::TimeTicks::Now()),
      metric_reporter_(profile),
      session_manager_(this, metric_reporter_),
      pinned_tabs_changed_subscription_(
          sharing_manager->AddPinnedTabsChangedCallback(
              base::BindRepeating(&GlicInstanceMetrics::OnPinnedTabsChanged,
                                  base::Unretained(this)))),
      tab_pinning_status_subscription_(
          sharing_manager->AddTabPinningStatusEventCallback(base::BindRepeating(
              &GlicInstanceMetrics::RecordTabPinningStatusEvent,
              base::Unretained(this)))),
      profile_metrics_service_(CHECK_DEREF(profile_metrics_service)),
      sharing_manager_(sharing_manager),
      saas_usage_reporting_controller_(saas_usage_reporting_controller),
      profile_(profile),
      pref_service_(profile ? profile->GetPrefs() : nullptr) {
  CHECK(profile);
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Created"));
  // Not split: recorded by GlicStateTracker, not this class.
  activity_tracker_ = std::make_unique<GlicStateTracker>(
      false, "Glic.Instance.UninterruptedActiveDuration");
  visibility_tracker_ = std::make_unique<GlicStateTracker>(
      false, "Glic.Instance.UninterruptedVisibleDuration");
  LogEvent(GlicInstanceEvent::kInstanceCreated);
}

GlicInstanceMetrics::~GlicInstanceMetrics() {
  OnInstanceDestroyed();
}

bool GlicInstanceMetrics::CanRecordOptInImpression() const {
  return native_fre_state_ == NativeFreState::kNone &&
         !opt_in_impression_recorded_for_current_open_ &&
         !GlicEnabling::HasConsentedForProfile(profile_) &&
         base::FeatureList::IsEnabled(features::kGlicOptInImpressionMetrics);
}

void GlicInstanceMetrics::OnOptinImpression() {
  // TODO(b/587079823): This misses impressions after a peek-expand, which
  // resets `native_fre_state_`.
  if (native_fre_state_ == NativeFreState::kWaitingForAccept &&
      !GlicEnabling::HasConsentedForProfile(profile_)) {
    base::RecordAction(base::UserMetricsAction("Glic.Fre.UnexpectedWebFre"));
  }
  // Remembered for the FRE attempt even when the UMA impression is
  // suppressed or disabled.
  guest_reported_opt_in_impression_ = true;
  if (!CanRecordOptInImpression()) {
    MaybeRecordFreImpression();
    return;
  }
  is_opt_in_pending_ = true;
  MaybeRecordOptInImpression();
}

void GlicInstanceMetrics::MaybeRecordOptInImpression() {
  if (!CanRecordOptInImpression() || !is_opt_in_pending_ || !is_client_ready_ ||
      !visibility_tracker_->state()) {
    return;
  }
  RecordOptInImpression();
}

void GlicInstanceMetrics::RecordOptInImpression() {
  ::glic::RecordOptInImpression(OptInFlow::kGlicFre);
  if (opt_in_shown_callback_) {
    tabs::TabInterface* tab =
        sharing_manager_ ? sharing_manager_->GetFocusedTabData().focus()
                         : nullptr;
    opt_in_shown_callback_.Run(GetUkmSourceIdForTab(tab));
  }
  is_opt_in_pending_ = false;
  opt_in_impression_recorded_for_current_open_ = true;
  LogEvent(GlicInstanceEvent::kOptInImpression);
  MaybeRecordFreImpression();
}

void GlicInstanceMetrics::OnOnboardingCompleted() {
  RecordFreDecision(FreDecision::kAccepted);
}

void GlicInstanceMetrics::OnOptinRejected() {
  RecordFreDecision(FreDecision::kNoThanks);
}

void GlicInstanceMetrics::OnUserInputHeldForOnboarding() {
  held_input_pending_ = true;
}

void GlicInstanceMetrics::MaybeStartFreAttempt() {
  if (fre_attempt_.has_value()) {
    return;
  }
  fre_attempt_ = FreAttempt{
      .invocation_id = active_invocation_id_,
      .source = last_invocation_source_,
      .start_time = base::TimeTicks::Now(),
  };
  RecordOptInShown(OptInFlow::kGlicFre);
  metric_reporter_.RecordEnumeration("Fre.Shown.InvocationSource",
                                     fre_attempt_->source);
  // A warmed instance, or a guest kept across a close and reopen, has
  // already reported the impression; record it for this attempt now.
  MaybeRecordFreImpression();
}

void GlicInstanceMetrics::MaybeRecordFreImpression() {
  if (!guest_reported_opt_in_impression_ || !is_client_ready_ ||
      !visibility_tracker_->state()) {
    return;
  }
  RecordFreImpression();
}

void GlicInstanceMetrics::RecordFreImpression() {
  if (!fre_attempt_.has_value() || fre_attempt_->impression_recorded) {
    return;
  }
  fre_attempt_->impression_recorded = true;
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::events::v2::glic::FreImpression event;
  event.SetInvocationSource(static_cast<int>(fre_attempt_->source))
      .SetElapsedMs(
          (base::TimeTicks::Now() - fre_attempt_->start_time).InMilliseconds());
  if (fre_attempt_->invocation_id.has_value()) {
    event.SetInvocationId(*fre_attempt_->invocation_id);
  }
  metrics::structured::StructuredMetricsClient::Record(std::move(event));
#endif
}

void GlicInstanceMetrics::RecordFreDecision(FreDecision decision) {
  std::optional<FreAttempt> attempt = std::exchange(fre_attempt_, std::nullopt);
  const bool user_decided =
      decision == FreDecision::kAccepted || decision == FreDecision::kNoThanks;
  if (!attempt.has_value() && !user_decided) {
    return;
  }
  // A panel closed or an instance destroyed after the profile consented
  // through another instance or surface is not a pending FRE being lost.
  // Consent through this instance ended the attempt before getting here.
  if (!user_decided && GlicEnabling::HasConsentedForProfile(profile_)) {
    decision = FreDecision::kAcceptedElsewhere;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  const mojom::InvocationSource source =
      attempt ? attempt->source : last_invocation_source_;
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::events::v2::glic::FreDecision event;
  event.SetDecision(ToStructuredFreDecision(decision))
      .SetInvocationSource(static_cast<int>(source))
      .SetImpressionRecorded(attempt && attempt->impression_recorded ? 1 : 0);
  if (attempt.has_value()) {
    event.SetElapsedMs((now - attempt->start_time).InMilliseconds());
    if (attempt->invocation_id.has_value()) {
      event.SetInvocationId(*attempt->invocation_id);
    }
  }
  metrics::structured::StructuredMetricsClient::Record(std::move(event));
#endif
  if (!attempt.has_value() || GlicEnabling::HasConsentedForProfile(profile_)) {
    return;
  }
  switch (decision) {
    case FreDecision::kAccepted:
      RecordOptInAccepted(OptInFlow::kGlicFre);
      metric_reporter_.RecordEnumeration("Fre.Accept.InvocationSource", source);
      metric_reporter_.RecordLongTimes("Fre.TotalTime.Accepted.Onboarding",
                                       now - attempt->start_time);
      break;
    case FreDecision::kNoThanks:
    case FreDecision::kPanelClosed:
    case FreDecision::kInstanceDestroyed:
      RecordOptInDismissed(OptInFlow::kGlicFre);
      metric_reporter_.RecordEnumeration("Fre.Dismissed.InvocationSource",
                                         source);
      metric_reporter_.RecordLongTimes("Fre.TotalTime.Dismissed.Onboarding",
                                       now - attempt->start_time);
      break;
    case FreDecision::kAcceptedElsewhere:
      break;
  }
}

void GlicInstanceMetrics::OnTooltipImpression(
    mojom::TooltipImpressionType impression) {
  if (impression == mojom::TooltipImpressionType::kUnknown) {
    return;
  }
  tooltip_shown_in_session_ = true;
  tooltip_currently_visible_ = true;
  last_tooltip_impression_time_ = base::TimeTicks::Now();
  metric_reporter_.RecordEnumeration("Tooltip.MultiTab.Impression", impression);
}

void GlicInstanceMetrics::OnTooltipHidden() {
  tooltip_currently_visible_ = false;
}

void GlicInstanceMetrics::OnTooltipMultiTabPromptSubmitted() {
  tooltip_shown_in_session_ = false;
  metric_reporter_.RecordBoolean("Tooltip.MultiTab.MultiTabPromptSubmitted",
                                 true);
}

void GlicInstanceMetrics::RecordTooltipClosedMetrics() {
  tooltip_shown_in_session_ = false;
  if (last_tooltip_impression_time_.is_null()) {
    return;
  }

  const bool closed_while_shown = tooltip_currently_visible_;
  tooltip_currently_visible_ = false;
  metric_reporter_.RecordBoolean("Tooltip.MultiTab.ClosedWhileShown",
                                 closed_while_shown);

  const bool within_10s =
      base::TimeTicks::Now() - last_tooltip_impression_time_ <=
      base::Seconds(10);
  last_tooltip_impression_time_ = base::TimeTicks();
  metric_reporter_.RecordBoolean("Tooltip.MultiTab.PanelCloseWithin10s",
                                 within_10s);
}

namespace {

// LINT.IfChange(ZeroStateSuggestionsSlice)
std::string_view ZeroStateSuggestionsPageTypeSlice(bool is_new_tab_page) {
  return is_new_tab_page ? "PageType.NewTabPage" : "PageType.WebPage";
}

std::optional<std::string_view> ZeroStateSuggestionsBySourceSlice(
    std::optional<GlicInstanceMetrics::ZeroStateSuggestionsSource> source) {
  if (!source.has_value()) {
    return std::nullopt;
  }
  switch (*source) {
    case GlicInstanceMetrics::ZeroStateSuggestionsSource::kStatic:
      return "BySource.Static";
    case GlicInstanceMetrics::ZeroStateSuggestionsSource::kPageContext:
      return "BySource.PageContext";
    case GlicInstanceMetrics::ZeroStateSuggestionsSource::kRecentPages:
      return "BySource.RecentPages";
  }
}
// LINT.ThenChange(/tools/metrics/histograms/metadata/contextual_cueing/histograms.xml:ZeroStateSuggestionsSlice)

ZeroStateSuggestionsInteraction ZeroStateSuggestionsInteractionForPromptType(
    mojom::PromptType prompt_type) {
  switch (prompt_type) {
    case mojom::PromptType::kZeroStateSuggestions:
      return ZeroStateSuggestionsInteraction::kSuggestionClicked;
    case mojom::PromptType::kTypedText:
      return ZeroStateSuggestionsInteraction::kTypedPrompt;
    default:
      return ZeroStateSuggestionsInteraction::kOtherPrompt;
  }
}

void RecordZeroStateSuggestionsSliceInteraction(
    std::string_view slice,
    ZeroStateSuggestionsInteraction interaction) {
  // Justification: ContextualCueing.* histogram; GlicMetricReporter only
  // records Glic.* histograms.
  base::UmaHistogramEnumeration(
      base::StrCat({"ContextualCueing.GlicSuggestions.Interaction.", slice}),
      interaction);
}

}  // namespace

void GlicInstanceMetrics::OnZeroStateSuggestionsPending(const GURL& focused_url,
                                                        bool is_new_tab_page) {
  UpdateZeroStateSuggestionsImpression(focused_url, is_new_tab_page,
                                       /*source=*/std::nullopt);
}

void GlicInstanceMetrics::OnZeroStateSuggestionsShown(
    const GURL& focused_url,
    bool is_new_tab_page,
    ZeroStateSuggestionsSource source) {
  UpdateZeroStateSuggestionsImpression(focused_url, is_new_tab_page, source);
}

void GlicInstanceMetrics::UpdateZeroStateSuggestionsImpression(
    const GURL& focused_url,
    bool is_new_tab_page,
    std::optional<ZeroStateSuggestionsSource> source) {
  if (turn_count_ > 0 || has_registered_conversation_) {
    return;
  }
  const bool same_page =
      zero_state_suggestions_impression_ &&
      zero_state_suggestions_impression_->is_new_tab_page == is_new_tab_page &&
      (is_new_tab_page ||
       zero_state_suggestions_impression_->focused_url == focused_url);
  if (same_page) {
    // Updates for the page already shown never start a new impression. The
    // source may arrive while the panel is hidden (e.g. the user switched tabs
    // mid-fetch); BySource.*.kShown is then recorded once visible again.
    zero_state_suggestions_impression_->focused_url = focused_url;
    if (source.has_value() &&
        zero_state_suggestions_impression_->source != source) {
      zero_state_suggestions_impression_->source = source;
      zero_state_suggestions_impression_->source_shown_recorded = false;
      MaybeRecordZeroStateSuggestionsSourceShown();
    }
    return;
  }
  if (!IsVisible()) {
    return;
  }
  zero_state_suggestions_impression_ =
      ZeroStateSuggestionsImpression{.focused_url = focused_url,
                                     .is_new_tab_page = is_new_tab_page,
                                     .source = source};
  RecordZeroStateSuggestionsSliceInteraction(
      ZeroStateSuggestionsPageTypeSlice(is_new_tab_page),
      ZeroStateSuggestionsInteraction::kShown);
  MaybeRecordZeroStateSuggestionsSourceShown();
}

void GlicInstanceMetrics::MaybeRecordZeroStateSuggestionsSourceShown() {
  if (!IsVisible() || !zero_state_suggestions_impression_ ||
      zero_state_suggestions_impression_->source_shown_recorded) {
    return;
  }
  std::optional<std::string_view> by_source = ZeroStateSuggestionsBySourceSlice(
      zero_state_suggestions_impression_->source);
  if (!by_source) {
    return;
  }
  zero_state_suggestions_impression_->source_shown_recorded = true;
  RecordZeroStateSuggestionsSliceInteraction(
      *by_source, ZeroStateSuggestionsInteraction::kShown);
}

void GlicInstanceMetrics::RecordZeroStateSuggestionsInteraction(
    ZeroStateSuggestionsInteraction interaction) {
  if (!zero_state_suggestions_impression_) {
    return;
  }
  const ZeroStateSuggestionsImpression impression =
      *std::exchange(zero_state_suggestions_impression_, std::nullopt);
  // Closes before any source arrived for this impression are reported as
  // kClosedBeforeSuggestionsLoaded. A same-page refetch keeps the source, so
  // closing during it still records kClosedWithoutInteraction.
  const ZeroStateSuggestionsInteraction recorded_interaction =
      interaction ==
                  ZeroStateSuggestionsInteraction::kClosedWithoutInteraction &&
              !impression.source.has_value()
          ? ZeroStateSuggestionsInteraction::kClosedBeforeSuggestionsLoaded
          : interaction;
  RecordZeroStateSuggestionsSliceInteraction(
      ZeroStateSuggestionsPageTypeSlice(impression.is_new_tab_page),
      recorded_interaction);
  if (std::optional<std::string_view> by_source =
          ZeroStateSuggestionsBySourceSlice(impression.source);
      by_source && impression.source_shown_recorded) {
    RecordZeroStateSuggestionsSliceInteraction(*by_source,
                                               recorded_interaction);
  }
  if (recorded_interaction ==
      ZeroStateSuggestionsInteraction::kSuggestionClicked) {
    // Called before the clicked turn is counted.
    zero_state_suggestion_click_ = ZeroStateSuggestionClick{
        .impression = impression, .turn_seq = turn_count_ + 1};
  }
}

void GlicInstanceMetrics::OnGlicScrollAttempt() {
  CHECK(base::FeatureList::IsEnabled(features::kGlicScrollTo));
  ++scroll_attempt_count_;
  turn_.pending_scroll_complete_ = true;
}

void GlicInstanceMetrics::OnGlicScrollComplete(bool success) {
  CHECK(base::FeatureList::IsEnabled(features::kGlicScrollTo));
  auto record_scroll_metric = [&](TurnInfo& turn_info) {
    if (success && !turn_info.input_submitted_time_.is_null()) {
      base::TimeDelta time_to_scroll =
          base::TimeTicks::Now() - turn_info.input_submitted_time_;
      std::string_view mode_string = GetInputModeString(turn_info.input_mode_);
      metric_reporter_.RecordMediumTimes(
          base::StrCat({"ScrollTo.UserPromptToScrollTime.", mode_string}),
          time_to_scroll);
    }
    turn_info.pending_scroll_complete_ = false;
  };

  if (last_turn_.pending_scroll_complete_) {
    record_scroll_metric(last_turn_);
  } else if (turn_.pending_scroll_complete_) {
    record_scroll_metric(turn_);
  }
}

void GlicInstanceMetrics::OnPinnedTabsChanged(
    const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs) {
  pinned_tab_count_ = pinned_tabs.size();
  session_manager_.SetPinnedTabCount(pinned_tab_count_);
}

void GlicInstanceMetrics::RecordTabPinningStatusEvent(
    tabs::TabInterface* tab,
    GlicPinningStatusEvent event) {
  if (const auto* pin_event = std::get_if<GlicPinEvent>(&event)) {
    metric_reporter_.RecordEnumeration("Instance.TabPinTrigger",
                                       pin_event->trigger);
  } else if (const auto* unpin_event = std::get_if<GlicUnpinEvent>(&event)) {
    metric_reporter_.RecordEnumeration("Instance.TabUnpinTrigger",
                                       unpin_event->trigger);
  }
}

void GlicInstanceMetrics::OnInstanceDestroyed() {
  FinalizePendingResponse(base::TimeTicks::Now());

  session_manager_.OnOwnerDestroyed();
  RecordFreDecision(FreDecision::kInstanceDestroyed);
  RecordTurnTerminated(TurnEnd::kInstanceDestroyed);

  if (visibility_tracker_ && visibility_tracker_->state()) {
    RecordTooltipClosedMetrics();
  }
  // Not gated on visibility: an impression is only created while visible and
  // is cleared by every other outcome, so one that is still open here (e.g.
  // its side panel was backgrounded by a tab switch, then the window closed)
  // ended without interaction.
  RecordZeroStateSuggestionsInteraction(
      ZeroStateSuggestionsInteraction::kClosedWithoutInteraction);

  base::RecordAction(base::UserMetricsAction("Glic.Instance.Destroyed"));

  // Add the time spent in the final state before destruction.
  activity_tracker_->Finalize();
  visibility_tracker_->Finalize();

  const base::TimeDelta lifetime = base::TimeTicks::Now() - creation_time_;
  const base::TimeDelta total_active_time = activity_tracker_->total_duration();
  const base::TimeDelta total_visible_time =
      visibility_tracker_->total_duration();

  const base::TimeDelta background_time = lifetime - total_active_time;
  const base::TimeDelta hidden_time = lifetime - total_visible_time;

  metric_reporter_.RecordCustomTimes("Instance.TotalActiveDuration",
                                     total_active_time, base::Milliseconds(1),
                                     base::Hours(24), 50);
  metric_reporter_.RecordCustomTimes("Instance.TotalBackgroundDuration",
                                     background_time, base::Milliseconds(1),
                                     base::Hours(24), 50);
  metric_reporter_.RecordCustomTimes("Instance.TotalVisibleDuration",
                                     total_visible_time, base::Milliseconds(1),
                                     base::Hours(24), 50);
  metric_reporter_.RecordCustomTimes("Instance.TotalHiddenDuration",
                                     hidden_time, base::Milliseconds(1),
                                     base::Hours(24), 50);

  metric_reporter_.RecordCounts100("Instance.TotalTabsBoundInLifetime",
                                   GetEventCount(GlicInstanceEvent::kTabBound));
  metric_reporter_.RecordCounts100("Instance.MaxConcurrentlyBoundTabs",
                                   max_concurrently_bound_tabs_);
  // Not split: ProfileMetricsService adds its own {Profile} token.
  profile_metrics_service_->UmaHistogramCounts100(
      "Glic.Instance.TurnCount",
      GetEventCount(GlicInstanceEvent::kTurnCompleted));
  metric_reporter_.RecordCounts100("Instance.SessionCount", session_count_);

  InputModesUsed modes_used = InputModesUsed::kNone;
  bool has_audio = inputs_modes_used_.Has(mojom::WebClientMode::kAudio);
  bool has_text = inputs_modes_used_.Has(mojom::WebClientMode::kText);
  if (has_audio && has_text) {
    modes_used = InputModesUsed::kTextAndAudio;
  } else if (has_audio) {
    modes_used = InputModesUsed::kOnlyAudio;
  } else if (has_text) {
    modes_used = InputModesUsed::kOnlyText;
  }
  metric_reporter_.RecordEnumeration("Instance.InputModesUsed", modes_used);

  metric_reporter_.RecordCounts100("Instance.ZoomChangeCount",
                                   zoom_change_count_);
  zoom_change_count_ = 0;
}

void GlicInstanceMetrics::OnActivationChanged(bool is_active) {
  if (is_active_ == is_active) {
    return;
  }
  is_active_ = is_active;

  if (is_active) {
    MaybeResolvePendingResponse();
    // If this is not the first activation, log the time since the last one.
    if (!last_active_time_.is_null()) {
      base::TimeDelta time_since_last_active =
          base::TimeTicks::Now() - last_active_time_;
      metric_reporter_.RecordLongTimes("Instance.TimeSinceLastActive",
                                       time_since_last_active);
      metric_reporter_.RecordCustomTimes("Instance.TimeSinceLastActive.24H",
                                         time_since_last_active,
                                         base::Seconds(1), base::Hours(24), 50);
      metric_reporter_.RecordCustomTimes("Instance.TimeSinceLastActive.7D",
                                         time_since_last_active,
                                         base::Seconds(1), base::Days(7), 50);
    }
  }

  last_active_time_ = base::TimeTicks::Now();
  session_manager_.OnActivationChanged(is_active);
  activity_tracker_->OnStateChanged(is_active);
}

void GlicInstanceMetrics::OnVisibilityChanged(bool is_visible) {
  session_manager_.OnVisibilityChanged(is_visible);
  const bool was_visible = visibility_tracker_->state();
  visibility_tracker_->OnStateChanged(is_visible);
  if (was_visible && !is_visible) {
    OnInstanceHidden();
  }
  if (!was_visible && is_visible) {
    MaybeResolvePendingResponse();
    MaybeRecordZeroStateSuggestionsSourceShown();
    const base::TimeTicks now = base::TimeTicks::Now();
    for (const GuestMilestoneSpec& spec : kGuestMilestoneSpecs) {
      MaybeRecordFrameSubmittedWhileHidden(spec.milestone, now);
    }
  }
  MaybeRecordOptInImpression();
  MaybeRecordFreImpression();
}

void GlicInstanceMetrics::OnBind() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Bind"));
  bound_tab_count_++;
  if (bound_tab_count_ > max_concurrently_bound_tabs_) {
    max_concurrently_bound_tabs_ = bound_tab_count_;
  }
  LogEvent(GlicInstanceEvent::kTabBound);
}

void GlicInstanceMetrics::OnInstancePromoted() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Promoted"));
  LogEvent(GlicInstanceEvent::kInstancePromoted);
}

void GlicInstanceMetrics::OnWarmedInstanceCreated() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Instance.CreatedWarmedInstance"));
  LogEvent(GlicInstanceEvent::kWarmedInstanceCreated);
}

void GlicInstanceMetrics::OnInstanceCreatedWithoutWarming() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Instance.CreatedInstanceWithoutWarming"));
  LogEvent(GlicInstanceEvent::kInstanceCreatedWithoutWarming);
}

void GlicInstanceMetrics::OnSwitchFromConversation(
    const ShowOptions& show_options,
    std::optional<EmbedderKey> active_key) {
  zero_state_suggestions_impression_.reset();
  if (std::holds_alternative<FloatingShowOptions>(
          show_options.embedder_options)) {
    base::RecordAction(
        base::UserMetricsAction("Glic.Instance.SwitchFromConversation.Floaty"));
    LogEvent(GlicInstanceEvent::kConversationSwitchedFromFloaty);
  } else {
    base::RecordAction(base::UserMetricsAction(
        "Glic.Instance.SwitchFromConversation.SidePanel"));
    LogEvent(GlicInstanceEvent::kConversationSwitchedFromSidePanel);
  }

  // If there's an active side panel, record the switch action on its helper.
  if (active_key) {
    if (auto* sp_key = std::get_if<SidePanelEmbedderKey>(&*active_key)) {
      tabs::TabInterface& tab = sp_key->tab.get();
      if (auto* helper = GlicInstanceHelper::From(&tab)) {
        helper->OnDaisyChainAction(
            DaisyChainFirstAction::kSwitchedConversation);
      }
    }
  }
}

void GlicInstanceMetrics::OnSwitchToConversation(
    const ShowOptions& show_options) {
  if (std::holds_alternative<FloatingShowOptions>(
          show_options.embedder_options)) {
    base::RecordAction(
        base::UserMetricsAction("Glic.Instance.SwitchToConversation.Floaty"));
    LogEvent(GlicInstanceEvent::kConversationSwitchedToFloaty);
  } else {
    base::RecordAction(base::UserMetricsAction(
        "Glic.Instance.SwitchToConversation.SidePanel"));
    LogEvent(GlicInstanceEvent::kConversationSwitchedToSidePanel);
  }
}

void GlicInstanceMetrics::OnShowInSidePanel(tabs::TabInterface* tab) {
  current_ui_mode_ = EmbedderType::kSidePanel;
  if (!tab) {
    return;
  }
  // Invocation source should always already be set by the time this is
  // called. Left as defensive measure.
  MaybeSetInitialInvocationSource(last_invocation_source_);

  if (side_panel_open_times_.contains(tab->GetHandle())) {
    metric_reporter_.RecordEnumeration(
        "Instance.Metrics.Error",
        GlicInstanceMetricsError::kSidePanelOpenedWhileAlreadyOpen);
    return;
  }
  side_panel_open_times_[tab->GetHandle()] = base::TimeTicks::Now();
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Show.SidePanel"));
  LogEvent(GlicInstanceEvent::kSidePanelShown);
  LogEvent(GlicInstanceEvent::kShown);

  if (auto* helper = GlicInstanceHelper::From(tab)) {
    if (last_invocation_source_ ==
            mojom::InvocationSource::kNavigationCapture ||
        last_invocation_source_ == mojom::InvocationSource::kWebContinuity) {
      helper->SetIsDaisyChained(DaisyChainSource::kWebHandoff);
    }
  }
}

void GlicInstanceMetrics::MaybeSetInitialInvocationSource(
    mojom::InvocationSource source) {
  if (initial_invocation_source_.has_value()) {
    return;
  }
  initial_invocation_source_ = source;

  // Backfill events that happened before the initial invocation source was set.
  const std::string source_str = GetInvocationSourceString(source);
  const std::string event_counts_histogram =
      base::StrCat({"InvocationSource.", source_str, ".EventCounts"});
  const std::string had_event_histogram =
      base::StrCat({"InvocationSource.", source_str, ".HadEvent"});
  for (const auto& [event, count] : event_counts_) {
    if (count <= 0) {
      continue;
    }
    metric_reporter_.RecordEnumeration(had_event_histogram, event);
    for (int i = 0; i < count; ++i) {
      metric_reporter_.RecordEnumeration(event_counts_histogram, event);
    }
  }
}

void GlicInstanceMetrics::OnShowInFloaty(const ShowOptions& options) {
  // Set before the check below, as in OnShowInSidePanel(): the floaty is the
  // surface in use even if its previous open was never reported closed.
  // TODO(b/594881910): Report the floaty closed when `GlicFloatingUi` is
  // destroyed via `DeactivateCurrentEmbedder()` (e.g. when attaching to the
  // side panel) so `floaty_open_time_` is cleared, `Floaty.OpenDuration` is
  // recorded, and re-detaching does not log `kFloatyOpenedWhileAlreadyOpen`.
  current_ui_mode_ = EmbedderType::kFloaty;
  if (!floaty_open_time_.is_null()) {
    metric_reporter_.RecordEnumeration(
        "Instance.Metrics.Error",
        GlicInstanceMetricsError::kFloatyOpenedWhileAlreadyOpen);
    return;
  }
  floaty_open_time_ = base::TimeTicks::Now();
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Show.Floaty"));
  LogEvent(GlicInstanceEvent::kFloatyShown);

  if (const auto* floaty_options =
          std::get_if<FloatingShowOptions>(&options.embedder_options)) {
    if (floaty_options->initial_mode != mojom::WebClientMode::kUnknown) {
      metric_reporter_.RecordEnumeration("Instance.Floaty.InitialMode",
                                         floaty_options->initial_mode);
    }
  }
  LogEvent(GlicInstanceEvent::kShown);
}

void GlicInstanceMetrics::OnFloatyClosed() {
  if (floaty_open_time_.is_null()) {
    metric_reporter_.RecordEnumeration(
        "Instance.Metrics.Error",
        GlicInstanceMetricsError::kFloatyClosedWithoutOpen);
    return;
  }
  RecordTooltipClosedMetrics();
  base::TimeDelta duration = base::TimeTicks::Now() - floaty_open_time_;
  metric_reporter_.RecordCustomTimes("Instance.Floaty.OpenDuration", duration,
                                     base::Milliseconds(1), base::Hours(1), 50);
  if (!first_floaty_close_recorded_) {
    first_floaty_close_recorded_ = true;
    mojom::InvocationSource source = initial_invocation_source_.value_or(
        mojom::InvocationSource::kUnsupported);
    metric_reporter_.RecordCustomTimes(
        base::StrCat({"InvocationSource.", GetInvocationSourceString(source),
                      ".FloatyFirstOpenDuration"}),
        duration, base::Milliseconds(1), base::Hours(1), 50);
  }
  floaty_open_time_ = base::TimeTicks();
}

void GlicInstanceMetrics::OnSidePanelClosed(
    tabs::TabInterface* tab,
    GlicInstanceMetrics::CloseReason reason) {
  if (!tab) {
    return;
  }

  if (auto* helper = GlicInstanceHelper::From(tab)) {
    if (reason == GlicInstanceMetrics::CloseReason::kTabSwitched) {
      helper->OnDaisyChainAction(DaisyChainFirstAction::kTabSwitched);
    } else {
      helper->OnDaisyChainAction(DaisyChainFirstAction::kSidePanelClosed);
    }
  }

  tabs::TabHandle tab_handle = tab->GetHandle();
  auto it = side_panel_open_times_.find(tab_handle);
  if (it == side_panel_open_times_.end()) {
    metric_reporter_.RecordEnumeration(
        "Instance.Metrics.Error",
        GlicInstanceMetricsError::kSidePanelClosedWithoutOpen);
    return;
  }

  base::TimeDelta duration = base::TimeTicks::Now() - it->second;
  metric_reporter_.RecordCustomTimes("Instance.SidePanel.OpenDuration",
                                     duration, base::Milliseconds(1),
                                     base::Hours(1), 50);

  MaybeRecordFirstSidePanelOpenMetrics(duration);

  if (reason != CloseReason::kTabSwitched) {
    RecordTooltipClosedMetrics();
  }
  side_panel_open_times_.erase(it);
}

void GlicInstanceMetrics::MaybeRecordFirstSidePanelOpenMetrics(
    base::TimeDelta duration) {
  if (first_side_panel_close_recorded_) {
    return;
  }
  first_side_panel_close_recorded_ = true;
  mojom::InvocationSource source = initial_invocation_source_.value_or(
      mojom::InvocationSource::kUnsupported);
  const std::string source_str = GetInvocationSourceString(source);

  metric_reporter_.RecordCustomTimes(
      base::StrCat(
          {"InvocationSource.", source_str, ".SidePanelFirstOpenDuration"}),
      duration, base::Milliseconds(1), base::Hours(1), 50);

  const char* variant =
      (side_panel_prompt_count_ >= 1) ? "WithPrompts" : "NoPrompts";
  metric_reporter_.RecordCustomTimes(
      base::StrCat({"InvocationSource.", source_str,
                    ".SidePanelFirstOpenDuration.", variant}),
      duration, base::Milliseconds(1), base::Hours(1), 50);

  metric_reporter_.RecordCounts100(
      base::StrCat(
          {"InvocationSource.", source_str, ".SidePanelFirstOpenPromptCount"}),
      side_panel_prompt_count_);
}

void GlicInstanceMetrics::OnDetach() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Detach"));
  LogEvent(GlicInstanceEvent::kDetachedToFloaty);
}

void GlicInstanceMetrics::OnUnbindEmbedder(EmbedderKey key) {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.UnBind"));
  LogEvent(GlicInstanceEvent::kUnbindEmbedder);
  if (auto* sp_key = std::get_if<SidePanelEmbedderKey>(&key)) {
    tabs::TabInterface& tab = sp_key->tab.get();
    if (auto* helper = GlicInstanceHelper::From(&tab)) {
      // Log NoAction if instance is unbound before any other actions occur.
      helper->OnDaisyChainAction(DaisyChainFirstAction::kNoAction);
    }
    tabs::TabHandle tab_handle = tab.GetHandle();
    auto it = side_panel_open_times_.find(tab_handle);
    if (it != side_panel_open_times_.end()) {
      RecordTooltipClosedMetrics();
      base::TimeDelta duration = base::TimeTicks::Now() - it->second;
      metric_reporter_.RecordCustomTimes("Instance.SidePanel.OpenDuration",
                                         duration, base::Milliseconds(1),
                                         base::Hours(1), 50);
      MaybeRecordFirstSidePanelOpenMetrics(duration);
      side_panel_open_times_.erase(it);
    } else {
      metric_reporter_.RecordEnumeration(
          "Instance.Metrics.Error",
          GlicInstanceMetricsError::kTabUnbindWithoutOpen);
    }
    tab_depths_.erase(tab_handle);
    if (bound_tab_count_ > 0) {
      bound_tab_count_--;
    }
  } else {
    if (!floaty_open_time_.is_null()) {
      RecordTooltipClosedMetrics();
      base::TimeDelta duration = base::TimeTicks::Now() - floaty_open_time_;
      metric_reporter_.RecordCustomTimes("Instance.Floaty.OpenDuration",
                                         duration, base::Milliseconds(1),
                                         base::Hours(1), 50);
      if (!first_floaty_close_recorded_) {
        first_floaty_close_recorded_ = true;
        mojom::InvocationSource source = initial_invocation_source_.value_or(
            mojom::InvocationSource::kUnsupported);
        metric_reporter_.RecordCustomTimes(
            base::StrCat({"InvocationSource.",
                          GetInvocationSourceString(source),
                          ".FloatyFirstOpenDuration"}),
            duration, base::Milliseconds(1), base::Hours(1), 50);
      }
      floaty_open_time_ = base::TimeTicks();
    }
  }
}

void GlicInstanceMetrics::OnDaisyChain(DaisyChainSource source,
                                       bool success,
                                       tabs::TabInterface* new_tab,
                                       tabs::TabInterface* source_tab) {
  base::RecordAction(base::UserMetricsAction(
      base::StrCat({"Glic.Instance.DaisyChain.",
                    GetDaisyChainSourceString(source), ".",
                    success ? "Success" : "Failure"})
          .c_str()));
  if (success) {
    LogEvent(GlicInstanceEvent::kTabBoundViaDaisyChain);
    if (new_tab) {
      // Track the depth of tabs opened via daisy-chaining (one tab opening
      // another).
      int depth = 1;
      // If the new tab was opened from an existing tab, try to find the parent
      // tab's depth and increment it.
      if (source == DaisyChainSource::kTabContents && source_tab) {
        auto it = tab_depths_.find(source_tab->GetHandle());
        if (it != tab_depths_.end()) {
          depth = it->second + 1;
        }
      }
      tab_depths_[new_tab->GetHandle()] = depth;
      if (source == DaisyChainSource::kTabContents) {
        metric_reporter_.RecordExactLinear("Tab.DaisyChainDepth", depth, 50);
      }

      if (auto* new_helper = GlicInstanceHelper::From(new_tab)) {
        new_helper->SetIsDaisyChained(source);
      }
    }
    // If the new tab is opened from a daisy chain source, propagate the state
    // to the new tab's helper and record the recursive action on the source
    // tab.
    if (auto* source_helper = GlicInstanceHelper::From(source_tab)) {
      source_helper->OnDaisyChainAction(
          DaisyChainFirstAction::kRecursiveDaisyChain);
    }
  } else {
    LogEvent(GlicInstanceEvent::kDaisyChainFailed);
  }
}

void GlicInstanceMetrics::OnRegisterConversation(
    const std::string& conversation_id) {
  base::RecordAction(
      base::UserMetricsAction("Glic.Instance.RegisterConversation"));
  LogEvent(GlicInstanceEvent::kRegisterConversation);
  if (!conversation_id.empty()) {
    has_registered_conversation_ = true;
    zero_state_suggestions_impression_.reset();
  }
}

void GlicInstanceMetrics::MaybeRecordTimeToDismissWhileLoading() {
  // If the client has not yet signaled ready, record the duration the user
  // waited from invocation until they dismissed (hid or closed) the panel.
  // We gate on `!has_logged_dismiss_while_loading` to ensure we only record
  // once per dismissal (e.g., avoiding duplicate logging if OnInstanceHidden
  // is followed by OnClose).
  if (invocation_load_state_.start_time.is_null() || is_client_ready_ ||
      invocation_load_state_.has_logged_dismiss_while_loading) {
    return;
  }
  base::TimeDelta wait_time =
      base::TimeTicks::Now() - invocation_load_state_.start_time;
  if (invocation_load_state_.embedder_type != EmbedderType::kUnknown) {
    metric_reporter_.RecordCustomTimes(
        base::StrCat(
            {"Instance.TimeToDismissWhileLoading.",
             GetEmbedderTypeString(invocation_load_state_.embedder_type)}),
        wait_time, base::Milliseconds(1), base::Seconds(60), 50);
  }
  invocation_load_state_.has_logged_dismiss_while_loading = true;
}

void GlicInstanceMetrics::OnInstanceHidden() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Hide"));
  LogEvent(GlicInstanceEvent::kInstanceHidden);
  MaybeRecordTimeToDismissWhileLoading();
  fre_accept_to_actionable_start_time_ = base::TimeTicks();
  opt_in_impression_recorded_for_current_open_ = false;
  open_start_time_ = base::TimeTicks();
}

void GlicInstanceMetrics::OnClose(bool is_active_embedder) {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Close"));
  LogEvent(GlicInstanceEvent::kClose);
  metric_reporter_.RecordEnumeration("PanelWebUiState.FinishState3",
                                     last_web_ui_state_);
  if (!GlicEnabling::HasConsentedForProfile(profile_)) {
    // Not split: consumer FRE/opt-in only; GEiC FRE tracked in b/571507463.
    base::UmaHistogramEnumeration("Glic.Fre.PanelWebUiState.FinishState",
                                  last_web_ui_state_);
  }
  if (is_active_embedder) {
    RecordFreDecision(FreDecision::kPanelClosed);
    // The only place (besides instance destruction) that records a ZSS close.
    // Every close of a shown embedder reaches here: explicit closes via
    // DidCloseFor(), unbinding, and bound tab destruction. Only the active
    // embedder counts, so closing a background side panel or the old embedder
    // during detach/attach doesn't end the impression.
    RecordZeroStateSuggestionsInteraction(
        ZeroStateSuggestionsInteraction::kClosedWithoutInteraction);
  }
  MaybeRecordTimeToDismissWhileLoading();
  CancelNativeFreWait();
  invocation_load_state_ = {};
  // Frames submitted during this invocation are stale for the next one.
  for (GuestMilestoneSlot& slot : guest_milestones_) {
    slot.invocation_state = {};
  }
  opt_in_impression_recorded_for_current_open_ = false;
  open_invocation_id_.reset();
  // A prompt held in this open that was never released is restored by the
  // client in a later session and reported as a plain submit then.
  held_input_pending_ = false;
  open_start_time_ = base::TimeTicks();
}

bool GlicInstanceMetrics::MarkShownAndCheckIfFirstTime(EmbedderKey key) {
  // Returns true if the key was NOT in the set, and inserts it.
  // Returns false if the key WAS already in the set.
  return seen_embedders_.insert(ToSafeKey(key)).second;
}

bool GlicInstanceMetrics::ResetShownState(EmbedderKey key) {
  return seen_embedders_.erase(ToSafeKey(key)) > 0;
}

bool GlicInstanceMetrics::IsVisible() const {
  return visibility_tracker_ ? visibility_tracker_->state() : false;
}

void GlicInstanceMetrics::RecordTurnShowingOutcome(
    bool is_actor,
    GlicTurnShowingOutcome outcome) {
  metric_reporter_.RecordEnumeration("Turn.ShowingOutcome", outcome);
  metric_reporter_.RecordEnumeration(
      base::StrCat({"Turn.ShowingOutcome", GetTurnModeSuffix(is_actor)}),
      outcome);
}

void GlicInstanceMetrics::RecordCompletedWhileHiddenShown(
    bool is_actor,
    mojom::InvocationSource return_source,
    base::TimeDelta time_to_show) {
  std::string_view suffix = GetTurnModeSuffix(is_actor);
  metric_reporter_.RecordEnumeration("Turn.CompletedWhileHidden.ReturnSource",
                                     return_source);
  metric_reporter_.RecordEnumeration(
      base::StrCat({"Turn.CompletedWhileHidden.ReturnSource", suffix}),
      return_source);
  metric_reporter_.RecordCustomTimes("Turn.CompletedWhileHidden.TimeToShow",
                                     time_to_show, base::Milliseconds(100),
                                     base::Hours(24), 50);
  metric_reporter_.RecordCustomTimes(
      base::StrCat({"Turn.CompletedWhileHidden.TimeToShow", suffix}),
      time_to_show, base::Milliseconds(100), base::Hours(24), 50);
}

void GlicInstanceMetrics::RecordCompletedWhileHiddenDestroyed(
    bool is_actor,
    base::TimeDelta time_until_destroyed) {
  std::string_view suffix = GetTurnModeSuffix(is_actor);
  metric_reporter_.RecordCustomTimes(
      "Turn.CompletedWhileHidden.TimeUntilDestroyed", time_until_destroyed,
      base::Milliseconds(100), base::Hours(24), 50);
  metric_reporter_.RecordCustomTimes(
      base::StrCat({"Turn.CompletedWhileHidden.TimeUntilDestroyed", suffix}),
      time_until_destroyed, base::Milliseconds(100), base::Hours(24), 50);
}

void GlicInstanceMetrics::MaybeResolvePendingResponse() {
  if (!pending_completed_response_) {
    return;
  }
  if (!pending_completed_response_->was_showing && IsVisible()) {
    PendingCompletedResponse pending =
        *std::exchange(pending_completed_response_, std::nullopt);
    mojom::InvocationSource return_source =
        pending.return_source.value_or(last_invocation_source_);
    RecordTurnShowingOutcome(pending.is_actor,
                             GlicTurnShowingOutcome::kHiddenThenShowing);
    RecordCompletedWhileHiddenShown(
        pending.is_actor, return_source,
        base::TimeTicks::Now() - pending.completion_time);
  } else if (pending_completed_response_->was_showing && IsVisible() &&
             is_active_) {
    PendingCompletedResponse pending =
        *std::exchange(pending_completed_response_, std::nullopt);
    RecordTurnShowingOutcome(
        pending.is_actor, GlicTurnShowingOutcome::kShowingInactiveThenActive);
  }
}

void GlicInstanceMetrics::FinalizePendingResponse(base::TimeTicks now) {
  std::optional<PendingCompletedResponse> pending =
      std::exchange(pending_completed_response_, std::nullopt);
  if (!pending) {
    return;
  }
  if (pending->was_showing) {
    RecordTurnShowingOutcome(
        pending->is_actor, GlicTurnShowingOutcome::kShowingInactiveNeverActive);
  } else {
    RecordTurnShowingOutcome(pending->is_actor,
                             GlicTurnShowingOutcome::kHiddenNeverShowing);
    RecordCompletedWhileHiddenDestroyed(pending->is_actor,
                                        now - pending->completion_time);
  }
}

void GlicInstanceMetrics::UpdateNativeFreStateForShow(
    const ShowOptions& options) {
  if (GlicEnabling::HasConsentedForProfile(profile_)) {
    if (native_fre_state_ == NativeFreState::kWaitingForAccept) {
      native_fre_state_ = NativeFreState::kNone;
    }
  } else if (options.fre_override == mojom::FreOverride::kNativeFre) {
    native_fre_state_ = NativeFreState::kWaitingForAccept;
    for (const GuestMilestoneSpec& spec : kGuestMilestoneSpecs) {
      if (spec.suppress_during_blocking_fre) {
        MilestoneSlot(spec.milestone).invocation_state = {};
      }
    }
  } else if (options.invocation_source !=
                 mojom::InvocationSource::kReshowInactive &&
             !options.is_reshow_from_inactive) {
    native_fre_state_ = NativeFreState::kNone;
    native_fre_triggered_ = false;
  }
}

void GlicInstanceMetrics::OnWillShow(const ShowOptions& options,
                                     bool has_conversation_id) {
  const glic::mojom::InvocationSource source = options.invocation_source;
  UpdateNativeFreStateForShow(options);
  if (!IsVisible() && pending_completed_response_ &&
      !pending_completed_response_->was_showing) {
    pending_completed_response_->return_source = source;
  }

  // Record when a hidden conversation becomes visible again, or when the user
  // selects an existing conversation from the web client's Recent Chats menu
  // (which may reuse an already-visible blank instance in-place in
  // `GlicInstanceCoordinatorImpl::SwitchConversation()`).
  bool is_resumption =
      has_conversation_id &&
      (!IsVisible() || source == mojom::InvocationSource::kConversationSwitch);

  if (is_resumption) {
    metric_reporter_.RecordEnumeration("Instance.ReturnSource", source);
  }
}

void GlicInstanceMetrics::OnOpen(glic::mojom::InvocationSource source,
                                 const ShowOptions& options) {
  const base::TimeTicks now = base::TimeTicks::Now();
  const EmbedderType embedder_type = GetEmbedderTypeFromShowOptions(options);
  open_start_time_ = now;
  was_client_ready_on_open_ = is_client_ready_;
  input_focused_for_current_open_ = false;
  fre_accept_to_actionable_start_time_ = base::TimeTicks();
  UpdateNativeFreStateForShow(options);
  if (!is_client_ready_) {
    if (invocation_load_state_.start_time.is_null()) {
      invocation_load_state_.start_time = now;
      invocation_load_state_.has_logged_dismiss_while_loading = false;
    }
    invocation_load_state_.embedder_type = embedder_type;
  }
  const bool is_unconsented = !GlicEnabling::HasConsentedForProfile(profile_);
  for (const GuestMilestoneSpec& spec : kGuestMilestoneSpecs) {
    GuestMilestoneSlot& slot = MilestoneSlot(spec.milestone);
    if (spec.suppress_during_blocking_fre &&
        native_fre_state_ == NativeFreState::kWaitingForAccept) {
      // An unaccepted Native FRE dialog cannot submit prompts, so do not emit a
      // 0ms sample or start timing while waiting on consent.
      continue;
    }
    if (slot.guest_state.recorded) {
      continue;
    }
    if (slot.invocation_state.start_time.is_null()) {
      slot.invocation_state.start_time = now;
      slot.invocation_state.started_before_consent = is_unconsented;
    }
    slot.invocation_state.embedder_type = embedder_type;
  }
  last_invocation_source_ = source;

  // 1. Log Initial Invocation Source
  if (!did_open_) {
    did_open_ = true;
    // Don't overwrite initial invocation source if it was set due to being
    // invoked in the background.
    MaybeSetInitialInvocationSource(source);
    metric_reporter_.RecordEnumeration("Instance.InitialInvocationSource",
                                       *initial_invocation_source_);
    if (!GlicEnabling::HasConsentedForProfile(profile_)) {
      // Not split: consumer FRE/opt-in only; GEiC FRE tracked in b/571507463.
      base::UmaHistogramEnumeration("Glic.Fre.Invoked.InvocationSource",
                                    *initial_invocation_source_);
      base::RecordAction(base::UserMetricsAction("Glic.Fre.Invoked"));
    }
  }

  // 2. Log Events
  LogEvent(GlicInstanceEvent::kOpen);
  if (!GlicEnabling::HasConsentedForProfile(profile_)) {
    MaybeStartFreAttempt();
    auto fre_tracker = std::make_unique<GlicFreImpressionCuiTracker>();
    if (opt_in_impression_recorded_for_current_open_) {
      cui_trackers_[static_cast<size_t>(CuiTrackerSlot::kFreImpression)]
          .reset();
      fre_tracker->OnEvent(GlicInstanceEvent::kOptInImpression);
    } else {
      cui_trackers_[static_cast<size_t>(CuiTrackerSlot::kFreImpression)] =
          std::move(fre_tracker);
    }
    if (native_fre_state_ == NativeFreState::kWaitingForAccept) {
      native_fre_triggered_ = true;
      base::RecordAction(
          base::UserMetricsAction("Glic.Fre.NativeFreTriggered"));
      if (base::FeatureList::IsEnabled(features::kGlicOptInImpressionMetrics) &&
          !opt_in_impression_recorded_for_current_open_) {
        RecordOptInImpression();
      }
      // The native FRE card is the consent screen for this attempt; it is on
      // screen as soon as the panel opens, before the web client is ready.
      RecordFreImpression();
      RecordPanelPresentationTime(now);
      RecordMilestoneTime(GuestMilestone::kActionable, now);
    }
  }

  // 3. Record Actions
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Open"));

  // 4. Log Open Source
  bool is_floaty =
      std::holds_alternative<FloatingShowOptions>(options.embedder_options);
  std::string open_source_base = is_floaty ? "Instance.Floaty.OpenSource"
                                           : "Instance.SidePanel.OpenSource";
  metric_reporter_.RecordEnumeration(open_source_base, source);

  // TODO(b/452120577): Decide whether and which tab's UKM source ID should be
  // attached when the window opens.
  ukm::builders::Glic_WindowOpen(ukm::NoURLSourceId())
      .SetAttached(!is_floaty)
      .SetInvocationSource(static_cast<int64_t>(source))
      .Record(ukm::UkmRecorder::Get());

  // 5. Log Zoom Level
  if (pref_service_) {
    int zoom_level = pref_service_->GetInteger(prefs::kGlicZoomLevel);
    metric_reporter_.RecordSparse("ZoomLevel.OnOpen", zoom_level);
  }

  // 6. SaaS Usage
  if (saas_usage_reporting_controller_ && !saas_usage_recorded_) {
    saas_usage_reporting_controller_->RecordGeminiInChromeUsage();
    saas_usage_recorded_ = true;
  }
}

void GlicInstanceMetrics::OnToggle(glic::mojom::InvocationSource source,
                                   const EmbedderKey& embedder_key,
                                   bool is_showing) {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.Toggle"));
  if (std::holds_alternative<FloatingEmbedderKey>(embedder_key)) {
    metric_reporter_.RecordEnumeration("Instance.Floaty.ToggleSource", source);
  } else {
    metric_reporter_.RecordEnumeration("Instance.SidePanel.ToggleSource",
                                       source);
  }
  LogEvent(GlicInstanceEvent::kToggle);
}

void GlicInstanceMetrics::OnBoundTabDestroyed(tabs::TabInterface* tab,
                                              bool is_active_embedder) {
  if (is_active_embedder && side_panel_open_times_.contains(tab->GetHandle())) {
    RecordTooltipClosedMetrics();
  }
  base::RecordAction(
      base::UserMetricsAction("Glic.Instance.BoundTabDestroyed"));
  LogEvent(GlicInstanceEvent::kBoundTabDestroyed);
}

void GlicInstanceMetrics::OnCreateTab() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.CreateTab"));
  LogEvent(GlicInstanceEvent::kCreateTab);
}

void GlicInstanceMetrics::OnCreateTask() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.CreateTask"));
  LogEvent(GlicInstanceEvent::kCreateTask);
}

void GlicInstanceMetrics::OnPerformActions() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.PerformActions"));
  LogEvent(GlicInstanceEvent::kPerformActions);
}

void GlicInstanceMetrics::OnStopActorTask() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.StopActorTask"));
  LogEvent(GlicInstanceEvent::kStopActorTask);
}

void GlicInstanceMetrics::OnPauseActorTask() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.PauseActorTask"));
  LogEvent(GlicInstanceEvent::kPauseActorTask);
}

void GlicInstanceMetrics::OnResumeActorTask() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.ResumeActorTask"));
  LogEvent(GlicInstanceEvent::kResumeActorTask);
}

void GlicInstanceMetrics::InterruptActorTask() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Instance.InterruptActorTask"));
  LogEvent(GlicInstanceEvent::kInterruptActorTask);
}

void GlicInstanceMetrics::UninterruptActorTask() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Instance.UninterruptActorTask"));
  LogEvent(GlicInstanceEvent::kUninterruptActorTask);
}

void GlicInstanceMetrics::SetActiveInvocationId(
    std::optional<uint64_t> invocation_id) {
  active_invocation_id_ = invocation_id;
  if (invocation_id.has_value()) {
    open_invocation_id_ = invocation_id;
  }
  active_invocation_start_time_ =
      invocation_id ? base::TimeTicks::Now() : base::TimeTicks();
  input_focused_for_current_invocation_ = false;
}

void GlicInstanceMetrics::OnClientLoadError(const ClientLoadError& error) {
  if (native_fre_state_ != NativeFreState::kWaitingForAccept) {
    CancelNativeFreWait();
  }
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::events::v2::glic::ClientLoadError event;
  event.SetReason(ToStructuredClientLoadErrorReason(error.reason));
  if (error.net_error.has_value() && *error.net_error != net::OK) {
    event.SetNetError(-static_cast<int>(*error.net_error));
  }
  if (error.http_response_code.has_value() && *error.http_response_code > 0) {
    event.SetHttpResponseCode(*error.http_response_code);
  }
  if (error.reason == ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain &&
      error.blocked_google_domain.has_value()) {
    event.SetBlockedGoogleDomain(
        ToStructuredBlockedGoogleDomain(*error.blocked_google_domain));
  }
  if (active_invocation_id_.has_value()) {
    event.SetInvocationId(*active_invocation_id_);
    event.SetElapsedMs((base::TimeTicks::Now() - active_invocation_start_time_)
                           .InMilliseconds());
  }
  metrics::structured::StructuredMetricsClient::Record(std::move(event));
#endif
}

void GlicInstanceMetrics::OnWebUiStateChanged(mojom::WebUiState state) {
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  if (active_invocation_id_.has_value()) {
    metrics::structured::StructuredMetricsClient::Record(
        metrics::structured::events::v2::glic::InvokeWebUiStateReached()
            .SetInvocationId(*active_invocation_id_)
            .SetWebUiState(static_cast<int>(state)));
  }
#endif

  last_web_ui_state_ = state;
  switch (state) {
    case mojom::WebUiState::kUninitialized:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.Uninitialized"));
      LogEvent(GlicInstanceEvent::kWebUiStateUninitialized);
      break;
    case mojom::WebUiState::kBeginLoad:
      web_ui_load_start_time_ = base::TimeTicks::Now();
      base::RecordAction(
          base::UserMetricsAction("Glic.Instance.WebUiStateChanged.BeginLoad"));
      LogEvent(GlicInstanceEvent::kWebUiStateBeginLoad);
      break;
    case mojom::WebUiState::kShowLoading:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.ShowLoading"));
      LogEvent(GlicInstanceEvent::kWebUiStateShowLoading);
      break;
    case mojom::WebUiState::kHoldLoading:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.HoldLoading"));
      LogEvent(GlicInstanceEvent::kWebUiStateHoldLoading);
      break;
    case mojom::WebUiState::kFinishLoading:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.FinishLoading"));
      LogEvent(GlicInstanceEvent::kWebUiStateFinishLoading);
      break;
    case mojom::WebUiState::kError:
      base::RecordAction(
          base::UserMetricsAction("Glic.Instance.WebUiStateChanged.Error"));
      LogEvent(GlicInstanceEvent::kWebUiStateError);
      break;
    case mojom::WebUiState::kOffline:
      base::RecordAction(
          base::UserMetricsAction("Glic.Instance.WebUiStateChanged.Offline"));
      LogEvent(GlicInstanceEvent::kWebUiStateOffline);
      break;
    case mojom::WebUiState::kUnavailable:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.Unavailable"));
      LogEvent(GlicInstanceEvent::kWebUiStateUnavailable);
      break;
    case mojom::WebUiState::kIneligibleAccount:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.IneligibleAccount"));
      LogEvent(GlicInstanceEvent::kWebUiStateIneligibleAccount);
      break;
    case mojom::WebUiState::kReady: {
      base::RecordAction(
          base::UserMetricsAction("Glic.Instance.WebUiStateChanged.Ready"));
      LogEvent(GlicInstanceEvent::kWebUiStateReady);
      if (!web_ui_load_start_time_.is_null()) {
        base::TimeDelta load_time =
            base::TimeTicks::Now() - web_ui_load_start_time_;
        std::string_view visibility_suffix =
            (visibility_tracker_ && visibility_tracker_->state())
                ? ".Visible"
                : ".Nonvisible";
        metric_reporter_.RecordCustomTimes(
            base::StrCat({"Instance.WebUiLoadTime", visibility_suffix}),
            load_time, base::Milliseconds(1), base::Seconds(60), 50);

        if (profile_ && !has_consented_) {
          has_consented_ = GlicEnabling::HasConsentedForProfile(profile_);
          if (!has_consented_) {
            // Not split: consumer FRE/opt-in only; GEiC FRE tracked in
            // b/571507463.
            base::UmaHistogramCustomTimes(
                base::StrCat(
                    {"Glic.Onboarding.WebUiLoadTime", visibility_suffix}),
                load_time, base::Milliseconds(1), base::Seconds(60), 50);
          }
        }

        if (initial_invocation_source_.has_value()) {
          metric_reporter_.RecordCustomTimes(
              base::StrCat({"InvocationSource.",
                            GetInvocationSourceString(
                                initial_invocation_source_.value()),
                            ".WebUiLoadTime", visibility_suffix}),
              load_time, base::Milliseconds(1), base::Seconds(60), 50);
        }
        web_ui_load_start_time_ = base::TimeTicks();
      }
      break;
    }
    case mojom::WebUiState::kUnresponsive:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.Unresponsive"));
      LogEvent(GlicInstanceEvent::kWebUiStateUnresponsive);
      break;
    case mojom::WebUiState::kSignIn:
      base::RecordAction(
          base::UserMetricsAction("Glic.Instance.WebUiStateChanged.SignIn"));
      LogEvent(GlicInstanceEvent::kWebUiStateSignIn);
      break;
    case mojom::WebUiState::kGuestError:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.GuestError"));
      LogEvent(GlicInstanceEvent::kWebUiStateGuestError);
      break;
    case mojom::WebUiState::kDisabledByAdmin:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.DisabledByAdmin"));
      LogEvent(GlicInstanceEvent::kWebUiStateDisabledByAdmin);
      break;
    case mojom::WebUiState::kWarmed:
      base::RecordAction(
          base::UserMetricsAction("Glic.Instance.WebUiStateChanged.Warmed"));
      LogEvent(GlicInstanceEvent::kWebUiStateWarmed);
      break;
    case mojom::WebUiState::kLocationMismatch:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.LocationMismatch"));
      LogEvent(GlicInstanceEvent::kWebUiStateLocationMismatch);
      break;
    case mojom::WebUiState::kGuestLoaded:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.GuestLoaded"));
      LogEvent(GlicInstanceEvent::kWebUiStateGuestLoaded);
      break;
    case mojom::WebUiState::kPendingProviderChangeGeminiToGeic:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.PendingProviderChangeGeminiToGeic"));
      LogEvent(GlicInstanceEvent::kWebUiStatePendingProviderChangeGeminiToGeic);
      break;
    case mojom::WebUiState::kProviderSwitchNoticeGeicToGemini:
      base::RecordAction(base::UserMetricsAction(
          "Glic.Instance.WebUiStateChanged.ProviderSwitchNoticeGeicToGemini"));
      LogEvent(GlicInstanceEvent::kWebUiStateProviderSwitchNoticeGeicToGemini);
      break;
  }
}

void GlicInstanceMetrics::OnClientReady() {
  is_client_ready_ = true;
  client_ready_time_ = base::TimeTicks::Now();
  input_focused_after_client_ready_ = false;
  MaybeRecordOptInImpression();
  MaybeRecordFreImpression();
  LogEvent(GlicInstanceEvent::kClientReady);
  RecordPanelPresentationTime(client_ready_time_);
}

void GlicInstanceMetrics::RecordPanelPresentationTime(
    base::TimeTicks end_time) {
  if (invocation_load_state_.start_time.is_null()) {
    return;
  }
  base::TimeDelta presentation_time =
      end_time - invocation_load_state_.start_time;
  if (invocation_load_state_.embedder_type != EmbedderType::kUnknown) {
    bool is_visible =
        visibility_tracker_ ? visibility_tracker_->state() : false;
    std::string_view inactive_str = is_visible ? "" : "Inactive.";
    std::string histogram_name = base::StrCat(
        {"Instance.PanelPresentationTime.", inactive_str,
         GetEmbedderTypeString(invocation_load_state_.embedder_type)});
    metric_reporter_.RecordCustomTimes(histogram_name, presentation_time,
                                       base::Milliseconds(1), base::Seconds(60),
                                       50);
  }
  invocation_load_state_ = {};
}

void GlicInstanceMetrics::OnConversationStatusChanged(
    mojom::ConversationStatus::Tag status) {
  last_conversation_status_ = status;
}

void GlicInstanceMetrics::OnHibernated(GlicHibernationReason reason) {
  auto to_task_status = [](std::optional<mojom::ConversationStatus::Tag> status) {
    if (!status.has_value()) {
      return GlicHibernationTaskStatus::kNone;
    }
    switch (*status) {
      case mojom::ConversationStatus::Tag::kIdle:
        return GlicHibernationTaskStatus::kIdle;
      case mojom::ConversationStatus::Tag::kResponding:
        return GlicHibernationTaskStatus::kResponding;
      case mojom::ConversationStatus::Tag::kNeedsAttention:
        return GlicHibernationTaskStatus::kNeedsAttention;
      case mojom::ConversationStatus::Tag::kResponseReady:
        return GlicHibernationTaskStatus::kResponseReady;
      case mojom::ConversationStatus::Tag::kError:
        return GlicHibernationTaskStatus::kError;
    }
    NOTREACHED();
  };

  auto reason_suffix = [](GlicHibernationReason r) -> std::string_view {
    switch (r) {
      case GlicHibernationReason::kAwakeLimit:
        return "AwakeLimit";
      case GlicHibernationReason::kModeratePressure:
        return "ModeratePressure";
      case GlicHibernationReason::kCriticalPressure:
        return "CriticalPressure";
      case GlicHibernationReason::kInactivity:
        return "Inactivity";
      case GlicHibernationReason::kDisconnectedClient:
        return "DisconnectedClient";
      case GlicHibernationReason::kLockedFullscreen:
        return "LockedFullscreen";
    }
    NOTREACHED();
  };

  metric_reporter_.RecordEnumeration(
      base::StrCat({"Instance.Hibernation.", reason_suffix(reason)}),
      to_task_status(last_conversation_status_));
}

void GlicInstanceMetrics::OnWebClientCleared() {
  web_client_mode_ = mojom::WebClientMode::kUnknown;
  last_conversation_status_.reset();
  tooltip_currently_visible_ = false;
  last_tooltip_impression_time_ = base::TimeTicks();
  tooltip_shown_in_session_ = false;
}

void GlicInstanceMetrics::RecordNativeFreSelectionOutcome(
    NativeFreSelectionOutcome outcome) {
#if BUILDFLAG(IS_ANDROID)
  // A consented profile gets no FRE, so there is no routing decision to record.
  if (outcome == NativeFreSelectionOutcome::kAlreadyConsented) {
    return;
  }
  metric_reporter_.RecordEnumeration("Fre.Android.SelectionOutcome2", outcome);
#endif  // BUILDFLAG(IS_ANDROID)
}

void GlicInstanceMetrics::OnNativeFreAccepted() {
  if (native_fre_state_ == NativeFreState::kAccepted) {
    return;
  }
  is_opt_in_pending_ = false;
  native_fre_state_ = NativeFreState::kAccepted;
  if (IsVisible() && !GlicEnabling::HasConsentedForProfile(profile_) &&
      GetGlicProviderSpec(profile_).RequiresGeminiAccountEligibility()) {
    fre_accept_to_actionable_start_time_ = base::TimeTicks::Now();
  }
  if (MilestoneSlot(GuestMilestone::kActionable)
          .guest_state.guest_frame_submitted) {
    MaybeRecordAcceptToChatActionable(base::TimeTicks::Now());
  }
}

void GlicInstanceMetrics::OnWebFreAccepted() {
  for (const GuestMilestoneSpec& spec : kGuestMilestoneSpecs) {
    if (!spec.suppress_during_blocking_fre) {
      continue;
    }
    GuestMilestoneSlot& slot = MilestoneSlot(spec.milestone);
    if (slot.invocation_state.started_before_consent) {
      // Clear any pre-consent timing even if the WebUI FRE screen already
      // satisfied `kActionable`, so consent reading time cannot inflate
      // `TimeToSubmittable` once chat becomes submittable.
      slot.invocation_state = {};
    }
  }
  const GuestMilestoneState& actionable_state =
      MilestoneSlot(GuestMilestone::kActionable).guest_state;
  if (native_fre_state_ != NativeFreState::kNone || actionable_state.recorded ||
      actionable_state.guest_frame_submitted ||
      !fre_accept_to_actionable_start_time_.is_null() || !IsVisible() ||
      GlicEnabling::HasConsentedForProfile(profile_) ||
      !GetGlicProviderSpec(profile_).RequiresGeminiAccountEligibility()) {
    return;
  }
  fre_accept_to_actionable_start_time_ = base::TimeTicks::Now();
}

void GlicInstanceMetrics::CancelNativeFreWait() {
  native_fre_state_ = NativeFreState::kNone;
  native_fre_triggered_ = false;
  fre_accept_to_actionable_start_time_ = base::TimeTicks();
}

void GlicInstanceMetrics::OnDeferredNativeFrePromotedWhileInactive() {
  invocation_load_state_ = {};
  MilestoneSlot(GuestMilestone::kSubmittable).invocation_state = {};
  MilestoneSlot(GuestMilestone::kActionable).invocation_state = {};
}

void GlicInstanceMetrics::OnDeferredNativeFreShown() {
  if (GlicEnabling::HasConsentedForProfile(profile_) || native_fre_triggered_) {
    return;
  }
  native_fre_state_ = NativeFreState::kWaitingForAccept;
  native_fre_triggered_ = true;
  OnDeferredNativeFrePromotedWhileInactive();
  MilestoneSlot(GuestMilestone::kActionable).guest_state.recorded = true;
  if (fre_attempt_.has_value() && !fre_attempt_->impression_recorded) {
    fre_attempt_->start_time = base::TimeTicks::Now();
  }
  base::RecordAction(base::UserMetricsAction("Glic.Fre.NativeFreTriggered"));
  if (base::FeatureList::IsEnabled(features::kGlicOptInImpressionMetrics) &&
      !opt_in_impression_recorded_for_current_open_) {
    RecordOptInImpression();
  }
  RecordFreImpression();
}

void GlicInstanceMetrics::OnGuestMilestoneMarkObserved(
    GuestMilestone milestone,
    base::TimeTicks mark_time) {
  GuestMilestoneSlot& slot = MilestoneSlot(milestone);
  if (std::exchange(slot.guest_state.mark_observed, true)) {
    return;
  }
  // When the panel is visible, active milestone timing waits for the
  // compositor frame so it includes rendering the milestone state. When the
  // panel was hidden before the mark arrived (but not yet closed), no visible
  // frame will be produced, so record the Inactive variant immediately using
  // the mark's timestamp.
  if (!IsVisible() && !slot.invocation_state.start_time.is_null() &&
      mark_time >= slot.invocation_state.start_time) {
    RecordMilestoneTime(milestone, mark_time);
  }
}

void GlicInstanceMetrics::OnGuestMilestoneFrameSubmitted(
    GuestMilestone milestone) {
  GuestMilestoneSlot& slot = MilestoneSlot(milestone);
  slot.guest_state.guest_frame_submitted = true;
  if (IsVisible()) {
    const base::TimeTicks now = base::TimeTicks::Now();
    if (milestone == GuestMilestone::kActionable) {
      MaybeRecordAcceptToChatActionable(now);
    }
    RecordMilestoneTime(milestone, now);
  } else if (!slot.invocation_state.start_time.is_null()) {
    // `InsertVisualStateCallback` is requested while the guest is mounted and
    // visible, but the renderer's compositor frame can arrive after the panel
    // was hidden (during the 500ms hide-to-close debounce, while the guest is
    // still mounted). Remember it so if the user shows the panel again before
    // OnClose(), we still record when it appears on screen.
    slot.invocation_state.frame_submitted_while_hidden = true;
  }
}

void GlicInstanceMetrics::OnGuestReset() {
  const bool keep_actionable_recorded =
      MilestoneSlot(GuestMilestone::kActionable).guest_state.recorded &&
      native_fre_state_ == NativeFreState::kWaitingForAccept;
  for (GuestMilestoneSlot& slot : guest_milestones_) {
    slot.guest_state = {};
    slot.invocation_state.frame_submitted_while_hidden = false;
  }
  MilestoneSlot(GuestMilestone::kActionable).guest_state.recorded =
      keep_actionable_recorded;
  guest_reported_opt_in_impression_ = false;
}

bool GlicInstanceMetrics::IsWaitingForGuestMilestone(
    GuestMilestone milestone) const {
  const GuestMilestoneState& state = MilestoneSlot(milestone).guest_state;
  if (milestone == GuestMilestone::kActionable) {
    return !state.recorded ||
           (!state.guest_frame_submitted &&
            (native_fre_state_ == NativeFreState::kWaitingForAccept ||
             !fre_accept_to_actionable_start_time_.is_null()));
  }
  return !state.recorded;
}

void GlicInstanceMetrics::RecordMilestoneTime(GuestMilestone milestone,
                                              base::TimeTicks end_time) {
  const GuestMilestoneSpec& spec =
      kGuestMilestoneSpecs[static_cast<size_t>(milestone)];
  GuestMilestoneSlot& slot = MilestoneSlot(milestone);
  if (std::exchange(slot.guest_state.recorded, true)) {
    return;
  }
  slot.invocation_state.frame_submitted_while_hidden = false;
  if (slot.invocation_state.start_time.is_null()) {
    return;
  }
  // Suppress samples whose open began before profile consent if consent has
  // since flipped (e.g. via another tab, settings, or racing IPC before
  // `OnWebFreAccepted()`), while preserving inline pre-consent opens where
  // the composer becomes submittable while still unconsented.
  if (spec.suppress_during_blocking_fre &&
      slot.invocation_state.started_before_consent &&
      GlicEnabling::HasConsentedForProfile(profile_)) {
    slot.invocation_state = {};
    return;
  }

  base::TimeDelta duration =
      std::max(base::TimeDelta(), end_time - slot.invocation_state.start_time);
  if (slot.invocation_state.embedder_type != EmbedderType::kUnknown) {
    std::string_view inactive_str = IsVisible() ? "" : "Inactive.";
    std::string histogram_name = base::StrCat(
        {spec.metric_prefix, inactive_str,
         GetEmbedderTypeString(slot.invocation_state.embedder_type)});
    metric_reporter_.RecordCustomTimes(
        histogram_name, duration, base::Milliseconds(1), base::Seconds(60), 50);
  }
  slot.invocation_state = {};
}

void GlicInstanceMetrics::MaybeRecordFrameSubmittedWhileHidden(
    GuestMilestone milestone,
    base::TimeTicks now) {
  GuestMilestoneSlot& slot = MilestoneSlot(milestone);
  if (slot.invocation_state.frame_submitted_while_hidden &&
      !slot.invocation_state.start_time.is_null()) {
    // The guest's frame was ready while the panel was briefly hidden; it's on
    // screen as soon as the panel is shown again.
    slot.invocation_state.frame_submitted_while_hidden = false;
    RecordMilestoneTime(milestone, now);
  }
}

void GlicInstanceMetrics::MaybeRecordAcceptToChatActionable(
    base::TimeTicks now) {
  if (!fre_accept_to_actionable_start_time_.is_null() &&
      native_fre_state_ != NativeFreState::kWaitingForAccept && IsVisible()) {
    // Justification: Cross-arm post-FRE metric; provider has not been selected
    // yet.
    base::UmaHistogramCustomTimes("Glic.Fre.AcceptToChatActionable",
                                  now - fre_accept_to_actionable_start_time_,
                                  base::Milliseconds(1), base::Seconds(60), 50);
    fre_accept_to_actionable_start_time_ = base::TimeTicks();
  }
}

void GlicInstanceMetrics::LogEvent(GlicInstanceEvent event) {
  for (auto& tracker : cui_trackers_) {
    if (tracker && tracker->OnEvent(event)) {
      tracker.reset();
    }
  }
  metric_reporter_.RecordEnumeration("Instance.EventCounts", event);
  if (initial_invocation_source_.has_value()) {
    metric_reporter_.RecordEnumeration(
        base::StrCat(
            {"InvocationSource.",
             GetInvocationSourceString(initial_invocation_source_.value()),
             ".EventCounts"}),
        event);
  }
  if (event_counts_[event] == 0) {
    // This is recorded only the first time an event occurs within this sessions
    // lifetime.
    metric_reporter_.RecordEnumeration("Instance.HadEvent", event);
    if (initial_invocation_source_.has_value()) {
      metric_reporter_.RecordEnumeration(
          base::StrCat(
              {"InvocationSource.",
               GetInvocationSourceString(initial_invocation_source_.value()),
               ".HadEvent"}),
          event);
    }
  }
  event_counts_[event]++;

  session_manager_.OnEvent(event);
}

int GlicInstanceMetrics::GetEventCount(GlicInstanceEvent event) {
  const auto it = event_counts_.find(event);
  return it == event_counts_.end() ? 0 : it->second;
}

void GlicInstanceMetrics::OnUserInputSubmitted(mojom::WebClientMode mode,
                                               mojom::PromptType prompt_type) {
  if (current_ui_mode_ == EmbedderType::kSidePanel) {
    side_panel_prompt_count_++;

    // Try to attribute the input submission to the currently focused tab for
    // daisy chain metrics.
    if (sharing_manager_) {
      if (auto* tab = sharing_manager_->GetFocusedTabData().focus()) {
        if (auto* helper = GlicInstanceHelper::From(tab)) {
          helper->OnDaisyChainAction(DaisyChainFirstAction::kInputSubmitted);
        }
      }
    }
  }

  if (turn_.response_started_) {
    metric_reporter_.RecordEnumeration(
        "Instance.Metrics.Error",
        GlicInstanceMetricsError::kInputSubmittedWhileResponseInProgress);
    return;
  }
  // Before the visibility check, so that a prompt submitted as the panel was
  // hidden still ends the zero state suggestions impression with its outcome.
  RecordZeroStateSuggestionsInteraction(
      ZeroStateSuggestionsInteractionForPromptType(prompt_type));
  if (!visibility_tracker_->state()) {
    metric_reporter_.RecordEnumeration(
        "Instance.Metrics.Error",
        GlicInstanceMetricsError::kInputSubmittedWhileHidden);
    return;
  }
  session_manager_.OnUserInputSubmitted(mode);
  LogEvent(GlicInstanceEvent::kUserInputSubmitted);
  cui_trackers_[static_cast<size_t>(CuiTrackerSlot::kSubmitQuery)] =
      std::make_unique<GlicSubmitQueryCuiTracker>();
  cui_trackers_[static_cast<size_t>(CuiTrackerSlot::kResponseCompletion)] =
      std::make_unique<GlicResponseCompletionCuiTracker>();

  base::RecordAction(base::UserMetricsAction("GlicResponseInputSubmit"));
  metric_reporter_.RecordEnumeration("Turn.PromptType", prompt_type);

  if (sharing_manager_) {
    const std::vector<raw_ptr<tabs::TabInterface>> pinned_tabs =
        sharing_manager_->GetPinnedTabs();
    RecordSelectionOverlayMetrics(GetGlicProviderSpec(profile_).SupportsFeature(
                                      GlicFeature::kCaptureRegion),
                                  pinned_tabs, metric_reporter_);
    if (tooltip_shown_in_session_ && pinned_tabs.size() >= 2) {
      OnTooltipMultiTabPromptSubmitted();
    }
  }

  // A turn that never got a response is dropped here without the client
  // ever reporting it stopped; record that before it is forgotten.
  RecordTurnTerminated(TurnEnd::kSuperseded);

  // Reset turn data and start populating it for the new turn being started.
  turn_ = {};
  turn_.input_submitted_time_ = base::TimeTicks::Now();
  turn_.seq_ = ++turn_count_;
  // A held message-first prompt is released after consent, so the profile's
  // status alone would call it a post-consent turn.
  turn_.pre_consent_ = std::exchange(held_input_pending_, false) ||
                       !GlicEnabling::HasConsentedForProfile(profile_);
  turn_.prompt_type_ = prompt_type;
  turn_.invocation_id_ =
      active_invocation_id_ ? active_invocation_id_ : open_invocation_id_;
  if (sharing_manager_) {
    // Use the focused tab for UKM source if available. If no tab is focused,
    // leave turn_.chosen_source_id_ as its default of NoURLSourceId.
    turn_.chosen_source_id_ =
        GetUkmSourceIdForTab(sharing_manager_->GetFocusedTabData().focus());
  }

  turn_.ui_mode_ = current_ui_mode_;
  turn_.input_mode_ = mode;
  turn_.invocation_source_ = last_invocation_source_;
  input_mode_ = mode;
  inputs_modes_used_.Put(mode);
  RecordTurnSubmitted();
}

void GlicInstanceMetrics::RecordTurnSubmitted() {
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::events::v2::glic::TurnSubmitted event;
  event.SetTurnSeq(turn_.seq_)
      .SetPreConsent(turn_.pre_consent_ ? 1 : 0)
      .SetPromptType(static_cast<int>(turn_.prompt_type_))
      .SetInputMode(static_cast<int>(turn_.input_mode_))
      .SetInvocationSource(static_cast<int>(turn_.invocation_source_));
  if (turn_.invocation_id_.has_value()) {
    event.SetInvocationId(*turn_.invocation_id_);
  }
  metrics::structured::StructuredMetricsClient::Record(std::move(event));
#endif
}

void GlicInstanceMetrics::RecordTurnTerminated(TurnEnd end) {
  if (turn_.seq_ == 0 || turn_.input_submitted_time_.is_null()) {
    return;
  }
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  const base::TimeTicks now = base::TimeTicks::Now();
  metrics::structured::events::v2::glic::TurnTerminated event;
  event.SetTurnSeq(turn_.seq_)
      .SetEnd(ToStructuredTurnEnd(end))
      .SetPreConsent(turn_.pre_consent_ ? 1 : 0)
      .SetHadContext(turn_.did_request_context_ ? 1 : 0)
      .SetTimeToEndMs((now - turn_.input_submitted_time_).InMilliseconds());
  if (!turn_.response_started_time_.is_null()) {
    event.SetTimeToResponseStartMs(
        (turn_.response_started_time_ - turn_.input_submitted_time_)
            .InMilliseconds());
  }
  if (turn_.invocation_id_.has_value()) {
    event.SetInvocationId(*turn_.invocation_id_);
  }
  metrics::structured::StructuredMetricsClient::Record(std::move(event));
#endif
  // Not reset wholesale: OnResponseStopped() still reads the turn. Clearing
  // the sequence number is what marks it as terminated.
  turn_.seq_ = 0;
}

void GlicInstanceMetrics::DidRequestContextFromFocusedTab() {
  LogEvent(GlicInstanceEvent::kFocusedTabContextRequested);
  DidRequestContextFromTab();
}

void GlicInstanceMetrics::DidRequestContextFromTab() {
  LogEvent(GlicInstanceEvent::kTabContextRequested);
  turn_.did_request_context_ = true;
}

void GlicInstanceMetrics::OnResponseStarted() {
  if (turn_.response_started_time_.is_null()) {
    turn_.response_started_time_ = base::TimeTicks::Now();
  }
  RecordResponseStarted();
}

void GlicInstanceMetrics::RecordResponseStarted() {
  LogEvent(GlicInstanceEvent::kResponseStarted);
  base::RecordAction(base::UserMetricsAction("GlicResponseStart"));
  turn_.response_started_ = true;

  bool is_response_for_actuation =
      !turn_.action_result_submitted_time_.is_null();
  if (is_response_for_actuation) {
    metric_reporter_.RecordMediumTimes(
        "Turn.Actuation.ResponseStartTime",
        base::TimeTicks::Now() - turn_.action_result_submitted_time_);
  }

  // It doesn't make sense to record response start without input submission,
  // unless we just submitted an actuation result.
  if (turn_.input_submitted_time_.is_null() && !is_response_for_actuation) {
    metric_reporter_.RecordEnumeration(
        "Instance.Metrics.Error",
        GlicInstanceMetricsError::kResponseStartWithoutInput);
    return;
  }

  if (!IsVisible() && !is_response_for_actuation) {
    metric_reporter_.RecordEnumeration(
        "Instance.Metrics.Error",
        GlicInstanceMetricsError::kResponseStartWhileHidingOrHidden);
    return;
  }

  base::RecordAction(base::UserMetricsAction("GlicResponse"));

  if (!turn_.input_submitted_time_.is_null()) {
    base::TimeDelta start_time =
        base::TimeTicks::Now() - turn_.input_submitted_time_;
    metric_reporter_.RecordMediumTimes("Turn.ResponseStartTime", start_time);
    std::string_view mode_string = GetInputModeString(input_mode_);
    metric_reporter_.RecordMediumTimes(
        base::StrCat({"Turn.ResponseStartTime.InputMode.", mode_string}),
        start_time);

    if (turn_.did_request_context_) {
      metric_reporter_.RecordMediumTimes("Turn.ResponseStartTime.WithContext",
                                         start_time);
    } else {
      metric_reporter_.RecordMediumTimes(
          "Turn.ResponseStartTime.WithoutContext", start_time);
    }
  }

  metric_reporter_.RecordEnumeration(
      "Response.Segmentation",
      GetResponseSegmentation(turn_.ui_mode_ == EmbedderType::kSidePanel,
                              turn_.input_mode_, last_invocation_source_));

  ukm::builders::Glic_Response(turn_.chosen_source_id_)
      .SetAttached(turn_.ui_mode_ == EmbedderType::kSidePanel)
      .SetInvocationSource(static_cast<int64_t>(last_invocation_source_))
      .SetWebClientMode(static_cast<int64_t>(turn_.input_mode_))
      .Record(ukm::UkmRecorder::Get());
}

void GlicInstanceMetrics::OnResponseStopped(mojom::ResponseStopCause cause) {
  bool has_input = !turn_.input_submitted_time_.is_null();
  bool has_action_result = !turn_.action_result_submitted_time_.is_null();

  // The client may call "stopped" without "started" for very short responses.
  // Synthetically record legacy response-start metrics without populating
  // `turn_.response_started_time_` on `TurnTerminated`.
  if ((has_input || has_action_result) && !turn_.response_started_) {
    RecordResponseStarted();
  }

  base::RecordAction(base::UserMetricsAction("GlicResponseStop"));
  std::string_view cause_suffix;
  switch (cause) {
    case mojom::ResponseStopCause::kUser:
      cause_suffix = ".ByUser";
      base::RecordAction(base::UserMetricsAction("GlicResponseStopByUser"));
      LogEvent(GlicInstanceEvent::kResponseStoppedByUser);
      RecordTurnTerminated(TurnEnd::kStoppedByUser);
      break;
    case mojom::ResponseStopCause::kOther:
      cause_suffix = ".Other";
      base::RecordAction(base::UserMetricsAction("GlicResponseStopOther"));
      LogEvent(GlicInstanceEvent::kResponseStoppedOther);
      RecordTurnTerminated(TurnEnd::kStoppedOther);
      break;
    case mojom::ResponseStopCause::kUnknown:
      // `kUnknown` represents an omitted stop cause (`cause === undefined`)
      // from the web client, indicating normal, successful completion.
      cause_suffix = ".UnknownCause";
      base::RecordAction(
          base::UserMetricsAction("GlicResponseStopUnknownCause"));
      LogEvent(GlicInstanceEvent::kResponseStoppedSuccess);
      RecordTurnTerminated(TurnEnd::kResponseCompleted);
      break;
  }

  if (!has_input && !has_action_result) {
    metric_reporter_.RecordEnumeration(
        "Instance.Metrics.Error",
        GlicInstanceMetricsError::kResponseStopWithoutInput);
    metric_reporter_.RecordEnumeration(
        base::StrCat({"Instance.Metrics.Error", cause_suffix}),
        GlicInstanceMetricsError::kResponseStopWithoutInput);
  } else {
    base::TimeTicks now = base::TimeTicks::Now();
    base::TimeDelta latency;
    if (has_input) {
      latency = now - turn_.input_submitted_time_;
      metric_reporter_.RecordMediumTimes("Turn.ResponseStopTime", latency);
      metric_reporter_.RecordMediumTimes(
          base::StrCat({"Turn.ResponseStopTime", cause_suffix}), latency);
      // Only a turn the user submitted has a source. Responses that did not
      // follow user input, such as actor steps, leave `turn_` unpopulated.
      metric_reporter_.RecordEnumeration(
          "Turn.Source2", GetTurnSource(turn_.ui_mode_, turn_.input_mode_));
      metric_reporter_.RecordEnumeration("Turn.InvocationSource2",
                                         turn_.invocation_source_);
    } else if (has_action_result) {
      latency = now - turn_.action_result_submitted_time_;
      metric_reporter_.RecordMediumTimes("Turn.Actuation.ResponseStopTime",
                                         latency);
      metric_reporter_.RecordMediumTimes(
          base::StrCat({"Turn.Actuation.ResponseStopTime", cause_suffix}),
          latency);
    }
    RecordResponseLatencyByAttachedTabCount(latency);

    if (cause == mojom::ResponseStopCause::kUnknown) {
      FinalizePendingResponse(now);
      const bool is_actor = !turn_.action_result_submitted_time_.is_null();
      const bool is_showing = IsVisible();
      if (is_showing && is_active_) {
        RecordTurnShowingOutcome(is_actor,
                                 GlicTurnShowingOutcome::kShowingAndActive);
      } else {
        pending_completed_response_ = PendingCompletedResponse{
            .completion_time = now,
            .is_actor = is_actor,
            .was_showing = is_showing,
        };
      }
    }
  }

  // Reset the turn.
  last_turn_ = turn_;
  turn_ = {};
}

void GlicInstanceMetrics::OnTurnCompleted(mojom::WebClientModel model,
                                          base::TimeDelta duration) {
  LogEvent(GlicInstanceEvent::kTurnCompleted);
  metric_reporter_.RecordMediumTimes(model == mojom::WebClientModel::kActor
                                         ? "Turn.Duration.Actor"
                                         : "Turn.Duration.Default",
                                     duration);
}

void GlicInstanceMetrics::OnUserResizeStarted(const gfx::Size& start_size) {
  base::RecordAction(
      base::UserMetricsAction("Glic.Instance.Floaty.UserResizeStarted"));
  metric_reporter_.RecordCounts10000("Instance.Floaty.UserResizeStarted.Width",
                                     start_size.width());
  metric_reporter_.RecordCounts10000("Instance.Floaty.UserResizeStarted.Height",
                                     start_size.height());
}

void GlicInstanceMetrics::OnUserResizeEnded(const gfx::Size& end_size) {
  base::RecordAction(
      base::UserMetricsAction("Glic.Instance.Floaty.UserResizeEnded"));
  metric_reporter_.RecordCounts10000("Instance.Floaty.UserResizeEnded.Width",
                                     end_size.width());
  metric_reporter_.RecordCounts10000("Instance.Floaty.UserResizeEnded.Height",
                                     end_size.height());
}

void GlicInstanceMetrics::OnReaction(
    mojom::MetricUserInputReactionType reaction_type) {
  LogEvent(GlicInstanceEvent::kReaction);

  switch (reaction_type) {
    case mojom::MetricUserInputReactionType::kUnknown:
      base::RecordAction(base::UserMetricsAction("GlicReactionUnknown"));
      return;
    case mojom::MetricUserInputReactionType::kCanned:
      base::RecordAction(base::UserMetricsAction("GlicReactionCanned"));
      return;
    case mojom::MetricUserInputReactionType::kModel:
      base::RecordAction(base::UserMetricsAction("GlicReactionModelled"));
      return;
  }
}

void GlicInstanceMetrics::OnInputFocused() {
  base::RecordAction(base::UserMetricsAction("Glic.Instance.InputFocused"));
  LogEvent(GlicInstanceEvent::kInputFocused);
  const base::TimeTicks now = base::TimeTicks::Now();
  const bool is_non_onboarded = !GlicEnabling::HasConsentedForProfile(profile_);
  auto record_latency = [&](std::string_view name, base::TimeDelta duration) {
    metric_reporter_.RecordMediumTimes(name, duration);
    if (is_non_onboarded) {
      metric_reporter_.RecordMediumTimes(base::StrCat({name, ".NonOnboarded"}),
                                         duration);
    }
  };

  if (!open_start_time_.is_null() && !input_focused_for_current_open_) {
    input_focused_for_current_open_ = true;
    input_focused_for_current_invocation_ = true;
    const base::TimeDelta duration = now - open_start_time_;
    record_latency("Instance.TimeToInputFocus", duration);
    record_latency(was_client_ready_on_open_ ? "Instance.TimeToInputFocus.Warm"
                                             : "Instance.TimeToInputFocus.Cold",
                   duration);
  } else if (!active_invocation_start_time_.is_null() &&
             !input_focused_for_current_invocation_) {
    input_focused_for_current_invocation_ = true;
    const base::TimeDelta duration = now - active_invocation_start_time_;
    record_latency("Instance.TimeToInputFocus", duration);
    record_latency(is_client_ready_ ? "Instance.TimeToInputFocus.Warm"
                                    : "Instance.TimeToInputFocus.Cold",
                   duration);
  }
  if (!client_ready_time_.is_null() && !input_focused_after_client_ready_) {
    input_focused_after_client_ready_ = true;
    record_latency("Instance.ClientReadyToInputFocus",
                   now - client_ready_time_);
  }
}

void GlicInstanceMetrics::OnActionSubmitted(bool is_retry) {
  turn_.action_result_submitted_time_ = base::TimeTicks::Now();
  // In a multi-step actor loop, submitting an action result means the previous
  // response was an intermediate step rather than a final unshown response.
  pending_completed_response_.reset();
  metric_reporter_.RecordBoolean("Turn.Actuation.IsRetry", is_retry);
}

void GlicInstanceMetrics::OnSessionStarted() {
  session_count_++;

  // If `last_session_end_time_` is not null, we can record the time between
  // sessions.
  if (!last_session_end_time_.is_null()) {
    const base::TimeDelta time_between_sessions =
        base::TimeTicks::Now() - last_session_end_time_;
    metric_reporter_.RecordCustomTimes("Instance.TimeBetweenSessions.7D",
                                       time_between_sessions, base::Seconds(1),
                                       base::Days(7), 50);
    metric_reporter_.RecordCustomTimes("Instance.TimeBetweenSessions.24H",
                                       time_between_sessions, base::Seconds(1),
                                       base::Hours(24), 50);
  }
}

void GlicInstanceMetrics::OnSessionFinished() {
  tooltip_shown_in_session_ = false;
  if (zero_state_suggestion_click_) {
    const ZeroStateSuggestionClick click =
        *std::exchange(zero_state_suggestion_click_, std::nullopt);
    const int follow_up_turns = std::max(0, turn_count_ - click.turn_seq);
    // Justification: ContextualCueing.* histogram; GlicMetricReporter only
    // records Glic.* histograms.
    base::UmaHistogramCounts100(
        base::StrCat({"ContextualCueing.GlicSuggestions.FollowUpTurns.",
                      ZeroStateSuggestionsPageTypeSlice(
                          click.impression.is_new_tab_page)}),
        follow_up_turns);
    if (std::optional<std::string_view> by_source =
            ZeroStateSuggestionsBySourceSlice(click.impression.source);
        by_source && click.impression.source_shown_recorded) {
      // Justification: ContextualCueing.* histogram; GlicMetricReporter only
      // records Glic.* histograms.
      base::UmaHistogramCounts100(
          base::StrCat(
              {"ContextualCueing.GlicSuggestions.FollowUpTurns.", *by_source}),
          follow_up_turns);
    }
  }
  if (base::FeatureList::IsEnabled(features::kGlicScrollTo)) {
    metric_reporter_.RecordCounts100("ScrollTo.SessionCount",
                                     scroll_attempt_count_);
    scroll_attempt_count_ = 0;
  }
  last_session_end_time_ = base::TimeTicks::Now();
}

void GlicInstanceMetrics::OnZoomLevelChange() {
  ++zoom_change_count_;
}

void GlicInstanceMetrics::SetWebClientMode(mojom::WebClientMode mode) {
  web_client_mode_ = mode;
}

void GlicInstanceMetrics::LogGetContextFromFocusedTabError(
    GlicGetContextFromTabError error) {
  std::string_view mode_string = GetInputModeString(web_client_mode_);
  metric_reporter_.RecordEnumeration(
      base::StrCat({"Api.GetContextFromFocusedTab.Error.", mode_string}),
      error);
}

void GlicInstanceMetrics::LogGetContextFromTabError(
    GlicGetContextFromTabError error) {
  std::string_view mode_string = GetInputModeString(web_client_mode_);
  metric_reporter_.RecordEnumeration(
      base::StrCat({"Api.GetContextFromTab.Error.", mode_string}), error);
}

void GlicInstanceMetrics::LogGetContextForActorFromTabError(
    GlicGetContextFromTabError error) {
  std::string_view mode_string = GetInputModeString(web_client_mode_);
  metric_reporter_.RecordEnumeration(
      base::StrCat({"Api.GetContextForActorFromTab.Error.", mode_string}),
      error);
}

void GlicInstanceMetrics::LogGetImageBytesFromTabError(
    GlicGetContextFromTabError error) {
  metric_reporter_.RecordEnumeration("Api.GetImageBytesFromTab.Error", error);
}

void GlicInstanceMetrics::OnContextUploadStarted() {
  last_upload_start_time_ = base::TimeTicks::Now();
  base::RecordAction(base::UserMetricsAction("GlicContextUploadStarted"));
}

void GlicInstanceMetrics::OnContextUploadCompleted() {
  if (last_upload_start_time_) {
    metric_reporter_.RecordMediumTimes(
        "TabContext.UploadTime",
        base::TimeTicks::Now() - *last_upload_start_time_);
    last_upload_start_time_ = std::nullopt;
  }
  base::RecordAction(base::UserMetricsAction("GlicContextUploadCompleted"));
}

void GlicInstanceMetrics::OnSessionTerminated() {
  base::RecordAction(base::UserMetricsAction("GlicWebClientSessionEnd"));
}

void GlicInstanceMetrics::OnResponseRated(bool positive) {
  metric_reporter_.RecordBoolean("Response.Rated", positive);
}

void GlicInstanceMetrics::LogClosedCaptionsShown() {
  bool pref_enabled = pref_service_ && pref_service_->GetBoolean(
                                           prefs::kGlicClosedCaptioningEnabled);
  metric_reporter_.RecordBoolean("Response.ClosedCaptionsShown", pref_enabled);
}

void GlicInstanceMetrics::OnActivateTabFromInstance(tabs::TabInterface* tab) {
  if (auto* actor_service = actor::ActorKeyedService::Get(profile_)) {
    if (actor_service->GetTaskFromActorSurface(
            actor::ActorSurfaceHandle::From(tab->GetHandle()))) {
      base::RecordAction(
          base::UserMetricsAction("Glic.Instance.TaskTabForegrounded"));
    }
  }
}

void GlicInstanceMetrics::RecordAttachedContextTabCount(int tab_count) {
  metric_reporter_.RecordExactLinear("Response.AttachedContextCount", tab_count,
                                     51);
}

void GlicInstanceMetrics::RecordResponseLatencyByAttachedTabCount(
    base::TimeDelta latency) {
  std::string tab_count_suffix;
  if (pinned_tab_count_ > 10) {
    tab_count_suffix = "MoreThan10";
  } else {
    tab_count_suffix = base::NumberToString(pinned_tab_count_);
  }

  metric_reporter_.RecordMediumTimes(
      base::StrCat({"Turn.LatencyByAttachedTabCount.", tab_count_suffix}),
      latency);
}

int GlicInstanceMetrics::GetPinnedTabCount() const {
  return pinned_tab_count_;
}

void GlicInstanceMetrics::RecordSkillsWebClientEvent(
    mojom::SkillsWebClientEvent event) {
  using enum mojom::SkillsWebClientEvent;

  // Exclude the internal system and progression steps of the Skill Builder.
  // Note: kSkillBuilderClickedPromoChip is intentionally not excluded here
  // because it represents a direct user engagement click in the main UI,
  // acting as the entry point into the funnel.
  if (event != kSkillBuilderPromptGenerated &&
      event != kSkillBuilderClickedSaveAsSkill) {
    metric_reporter_.RecordEnumeration("Skills.WebClient.Event", event);
  }

  switch (event) {
    case kOpenedMenu:
      metric_reporter_.RecordEnumeration("Skills.Invoke.Funnel",
                                         SkillsInvokeFunnel::kOpenedMenu);
      break;
    // --- Skill Invocation Metrics ---
    case kUsedFirstPartySkill:
      skills::RecordSkillsInvokeAction(skills::SkillsInvokeAction::kFirstParty);
      metric_reporter_.RecordEnumeration("Skills.Invoke.Funnel",
                                         SkillsInvokeFunnel::kInvokedSkill);
      break;
    case kUsedUserCreatedSkill:
      skills::RecordSkillsInvokeAction(
          skills::SkillsInvokeAction::kUserCreated);
      metric_reporter_.RecordEnumeration("Skills.Invoke.Funnel",
                                         SkillsInvokeFunnel::kInvokedSkill);
      break;
    case kUsedDerivedFirstPartySkill:
      skills::RecordSkillsInvokeAction(
          skills::SkillsInvokeAction::kDerivedFromFirstParty);
      metric_reporter_.RecordEnumeration("Skills.Invoke.Funnel",
                                         SkillsInvokeFunnel::kInvokedSkill);
      break;
    case kClickedManageFromMenu:
    case kClickedAddFromMenu:
    case kClickedSaveAsSkillHoverChip:
    case kClickedEditSkillHoverChip:
    case kClickedAddOn1pSkill:
    case kClickedEditFromMenu:
    case kClickedBrowseSkillFromPlusMenu:
    case kClickedSkillFromPlusMenu:
    case kClickedManageSkillFromPlusMenu:
    case kClickedMoreFromMenu:
    case kClickedManageSkillFromMenu:
    case kClickedSkillFromMenu:
    case kClickedBrowseSkillsFromMenu:
      break;
    // --- SkillBuilder Metrics ---
    case kSkillBuilderClickedPromoChip:
      metric_reporter_.RecordEnumeration("Skills.SkillBuilder.Event",
                                         SkillBuilderEvent::kClickedPromoChip);
      break;
    case kSkillBuilderPromptGenerated:
      metric_reporter_.RecordEnumeration("Skills.SkillBuilder.Event",
                                         SkillBuilderEvent::kPromptGenerated);
      break;
    case kSkillBuilderClickedSaveAsSkill:
      metric_reporter_.RecordEnumeration(
          "Skills.SkillBuilder.Event", SkillBuilderEvent::kClickedSaveAsSkill);
      break;
    // --- No-Ops ---
    case mojom::SkillsWebClientEvent::kUnknown:
      break;
  }
}

}  // namespace glic
