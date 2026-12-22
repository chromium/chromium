// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_cueing/contextual_cueing_controller.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/i18n/message_formatter.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros_local.h"
#include "base/metrics/metrics_hashes.h"
#include "base/notimplemented.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_cueing/contextual_cueing_menu_model.h"
#include "chrome/browser/contextual_cueing/contextual_cueing_metrics.h"
#include "chrome/browser/contextual_cueing/contextual_cueing_service.h"
#include "chrome/browser/contextual_cueing/contextual_cueing_service_factory.h"
#include "chrome/browser/contextual_cueing/cue_target.h"
#include "chrome/browser/contextual_cueing/cueing_log.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_cueing/prefs.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/favicon/favicon_utils.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/page_content_annotations/page_content_extraction_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_cueing/contextual_cueing_enums.h"
#include "components/favicon/core/favicon_service.h"
#include "components/google/core/common/google_util.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_common.mojom.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/optimization_guide/proto/features/contextual_cueing.pb.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"
#include "components/page_content_annotations/core/page_content_extraction_types.h"
#include "components/pdf/common/constants.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/account_capabilities.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_utils.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/tabs/public/tab_handle_factory.h"
#include "components/tabs/public/tab_interface.h"
#include "components/variations/service/variations_service.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/menus/simple_menu_model.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_cueing/internals/contextual_cueing_internals.mojom.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_observer.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#endif

namespace contextual_cueing {

namespace {

std::optional<CueTargetType> GetTargetType(
    optimization_guide::proto::ContextualCue::FulfillmentSurfaceCase
        fulfillment_surface_case) {
  using enum optimization_guide::proto::ContextualCue::FulfillmentSurfaceCase;
  switch (fulfillment_surface_case) {
    case kGeminiInChromeSurface:
      return CueTargetType::kGlic;
    default:
      return std::nullopt;
  }
}

optimization_guide::proto::Tab GetTabProtoFromWebContents(
    content::WebContents* web_contents) {
  optimization_guide::proto::Tab tab;
  tab.set_url(web_contents->GetLastCommittedURL().spec());
  tab.set_title(base::UTF16ToUTF8(web_contents->GetTitle()));
  SessionID tab_id = sessions::SessionTabHelper::IdForTab(web_contents);
  if (tab_id.is_valid()) {
    tab.set_tab_id(tab_id.id());
  }
  return tab;
}

bool AreTabsEqual(optimization_guide::proto::Tab tab1,
                  optimization_guide::proto::Tab tab2) {
  return tab1.tab_id() == tab2.tab_id() && tab1.url() == tab2.url() &&
         tab1.title() == tab2.title();
}

#if !BUILDFLAG(IS_ANDROID)
class ContextualCueingPageActionObserver
    : public page_actions::PageActionObserver {
 public:
  ContextualCueingPageActionObserver(
      base::RepeatingCallback<void(CueFormFactor)> shown_callback,
      base::RepeatingCallback<void(CueFormFactor)> hidden_callback)
      : page_actions::PageActionObserver(kActionAnchoredContextualCue),
        shown_callback_(std::move(shown_callback)),
        hidden_callback_(std::move(hidden_callback)) {}

  void OnPageActionIconShown(const page_actions::PageActionState&) override {
    shown_callback_.Run(CueFormFactor::kIcon);
  }

  void OnPageActionIconHidden(const page_actions::PageActionState&) override {
    hidden_callback_.Run(CueFormFactor::kIcon);
  }

  void OnPageActionChipShown(const page_actions::PageActionState&) override {
    shown_callback_.Run(CueFormFactor::kChip);
  }

  void OnPageActionChipHidden(const page_actions::PageActionState&) override {
    hidden_callback_.Run(CueFormFactor::kChip);
  }

  void OnPageActionAnchoredMessageShown(
      const page_actions::PageActionState&) override {
    shown_callback_.Run(CueFormFactor::kAnchoredMessage);
  }

  void OnPageActionAnchoredMessageHidden(
      const page_actions::PageActionState&) override {
    hidden_callback_.Run(CueFormFactor::kAnchoredMessage);
  }

 private:
  base::RepeatingCallback<void(CueFormFactor)> shown_callback_;
  base::RepeatingCallback<void(CueFormFactor)> hidden_callback_;
};
#endif

}  // namespace

DEFINE_USER_DATA(ContextualCueingController);

ContextualCueingController::ContextualCueingController(tabs::TabInterface* tab)
    : tab_(tab),
      contextual_cueing_service_(
          ContextualCueingServiceFactory::GetForProfile(tab_->GetProfile())),
      optimization_guide_keyed_service_(
          OptimizationGuideKeyedServiceFactory::GetForProfile(
              tab_->GetProfile())),
      sync_service_(SyncServiceFactory::GetForProfile(tab_->GetProfile())),
      template_url_service_(
          TemplateURLServiceFactory::GetForProfile(tab_->GetProfile())),
      identity_manager_(
          IdentityManagerFactory::GetForProfile(tab_->GetProfile())),
      favicon_service_(FaviconServiceFactory::GetForProfile(
          tab_->GetProfile(),
          ServiceAccessType::EXPLICIT_ACCESS)),
      history_service_(HistoryServiceFactory::GetForProfile(
          tab_->GetProfile(),
          ServiceAccessType::EXPLICIT_ACCESS)),
      page_content_extraction_service_(
          page_content_annotations::PageContentExtractionServiceFactory::
              GetForProfile(tab_->GetProfile())),
      scoped_unowned_user_data_(tab_->GetUnownedUserDataHost(), *this) {
#if !BUILDFLAG(IS_ANDROID)
  page_action_observer_ = std::make_unique<ContextualCueingPageActionObserver>(
      base::BindRepeating(&ContextualCueingController::OnCueFormFactorShown,
                          weak_ptr_factory_.GetWeakPtr()),
      base::BindRepeating(&ContextualCueingController::OnCueFormFactorHidden,
                          weak_ptr_factory_.GetWeakPtr()));
#endif
  tab_subscriptions_.push_back(tab_->RegisterDidActivate(
      base::BindRepeating(&ContextualCueingController::OnTabActivated,
                          weak_ptr_factory_.GetWeakPtr())));
  tab_subscriptions_.push_back(tab_->RegisterWillDetach(
      base::BindRepeating(&ContextualCueingController::OnTabDetached,
                          weak_ptr_factory_.GetWeakPtr())));
  tab_subscriptions_.push_back(tab_->RegisterDidInsert(
      base::BindRepeating(&ContextualCueingController::OnTabInserted,
                          weak_ptr_factory_.GetWeakPtr())));
}

ContextualCueingController::~ContextualCueingController() = default;

ContextualCueingController::ActiveCueData::ActiveCueData(
    CueTargetType cue_type,
    UcbTargetKey ucb_key,
    optimization_guide::proto::ContextualCue cue,
    std::vector<tabs::TabHandle> tabs_to_show,
    std::vector<optimization_guide::proto::Tab> background_tabs,
    std::string cuj,
    CueActionData action_data,
    std::string cue_id)
    : cue_type(cue_type),
      ucb_key(ucb_key),
      cue(std::move(cue)),
      tabs_to_show(std::move(tabs_to_show)),
      background_tabs(std::move(background_tabs)),
      cuj(std::move(cuj)),
      action_data(std::move(action_data)),
      cue_id(std::move(cue_id)) {}

ContextualCueingController::ActiveCueData::~ActiveCueData() = default;
ContextualCueingController::ActiveCueData::ActiveCueData(const ActiveCueData&) =
    default;
ContextualCueingController::ActiveCueData&
ContextualCueingController::ActiveCueData::operator=(const ActiveCueData&) =
    default;

void ContextualCueingController::OnActionInvoked() {
  if (!active_cue_data_) {
    return;
  }
  OnCueClicked(active_cue_data_->cue_type, active_cue_data_->ucb_key,
               active_cue_data_->cue, active_cue_data_->tabs_to_show,
               active_cue_data_->background_tabs, active_cue_data_->cuj,
               active_cue_data_->action_data, active_cue_data_->cue_id);
}

// static
ContextualCueingController* ContextualCueingController::From(
    tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

void ContextualCueingController::RegisterCueTarget(
    CueTargetType type,
    std::unique_ptr<CueTarget> target) {
  cue_targets_.insert_or_assign(type, std::move(target));
}

bool ContextualCueingController::IsHistorySyncEnabled() const {
  return sync_service_ &&
         sync_service_->GetUserSettings()->GetSelectedTypes().Has(
             syncer::UserSelectableType::kHistory);
}

void ContextualCueingController::OnTabRemoved(TabListInterface& tab_list,
                                              tabs::TabInterface* tab,
                                              TabRemovedReason reason) {
  if (!tab->GetContents()) {
    return;
  }
  SessionID session_id =
      sessions::SessionTabHelper::IdForTab(tab->GetContents());
  if (dependencies_.contains(session_id)) {
    HideCue();
  }
}

void ContextualCueingController::OnTabNavigated(tabs::TabInterface* tab) {
  if (!tab->GetContents()) {
    return;
  }
  SessionID session_id =
      sessions::SessionTabHelper::IdForTab(tab->GetContents());
  if (dependencies_.contains(session_id)) {
    HideCue();
  }
}

void ContextualCueingController::OnTabActivated(tabs::TabInterface* tab) {
  OnUrlChanged(tab_->GetURL());
}

void ContextualCueingController::OnUrlChanged(const GURL& url) {
  if (url == last_logged_active_url_) {
    return;
  }
  last_logged_active_url_ = url;
  CUEING_LOG(base::StringPrintf("Tab URL changed to %s", url.spec()));
}

void ContextualCueingController::OnTabDetached(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  tab_list_observation_.Reset();
  side_panel_shown_subscription_ = {};
  if (!dependencies_.empty()) {
    HideCue();
  }
}

void ContextualCueingController::OnTabInserted(tabs::TabInterface* tab) {
  // Detaching the tab hides a cue that depends on other tabs, so the tab can
  // only arrive here without dependencies.
  CHECK(dependencies_.empty());
  if (active_cue_data_) {
    ObserveSidePanel();
  }
}

void ContextualCueingController::ObserveTabList() {
  if (auto* window = tab_->GetBrowserWindowInterface()) {
    if (auto* tab_list = TabListInterface::From(window)) {
      if (!tab_list_observation_.IsObserving()) {
        tab_list_observation_.Observe(tab_list);
      }
    }
  }
}

void ContextualCueingController::EvaluateCues() {
  EvaluateCuesImpl(/*only_type=*/std::nullopt);
}

void ContextualCueingController::EvaluateCueForTarget(CueTargetType type) {
  EvaluateCuesImpl(type);
}

void ContextualCueingController::EvaluateCuesImpl(
    std::optional<CueTargetType> only_type) {
  evaluation_weak_ptr_factory_.InvalidateWeakPtrs();

  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents) {
    CUEING_LOG("skipping evaluating cues: web contents gone");
    return;
  }
  const GURL url = web_contents->GetLastCommittedURL();
  CUEING_LOG(base::StringPrintf("Begin EvaluateCues for %s", url.spec()));

  // --- shared pre-checks (same gates as V1) ---
  if (!IsUrlEligibleForCue(url)) {
    CUEING_LOG(base::StringPrintf("%s ineligible for cue: URL is ineligible.",
                                  url.spec()));
    RecordContextualCueingDecision(ContextualCueingDecision::kUrlNotEligible);
    return;
  }

  if (auto decision = IsAllowedToShowCue();
      decision != ContextualCueingDecision::kUnspecified) {
    CUEING_LOG(base::StringPrintf("%s ineligible for cue with reason: %s.",
                                  url.spec(), GetName(decision)));
    return;
  }

  auto [allowed_tier, decision] =
      contextual_cueing_service_->GetAllowedIntrusiveness(url);
  if (allowed_tier ==
      ContextualCueingService::AllowedIntrusivenessResult::kBlocked) {
    CUEING_LOG(base::StringPrintf("%s ineligible for cue with reason: %s.",
                                  url.spec(), GetName(decision)));
    RecordContextualCueingDecision(decision);
    return;
  }

  // Determine intrusiveness tier (loud unless in quiet-loads backoff, caps
  // exceeded, or tab is not active).
  CueIntrusiveness intrusiveness =
      (allowed_tier ==
           ContextualCueingService::AllowedIntrusivenessResult::kLoud &&
       tab_->IsActivated())
          ? CueIntrusiveness::kLoud
          : CueIntrusiveness::kQuiet;
  CUEING_LOG(base::StringPrintf("%s tab activated: %d, intrusiveness: %s",
                                url.spec(), tab_->IsActivated(),
                                GetName(intrusiveness)));

  // Collect non-backed-off targets that support this intrusiveness level.
  std::vector<CueTargetType> candidates;
  for (const auto& [type, target] : cue_targets_) {
    if (only_type && type != *only_type) {
      continue;
    }
    if (!target->IsEligible()) {
      CUEING_LOG(base::StringPrintf("target %s not eligible", GetName(type)));
      continue;
    }
    if (!target->SupportsIntrusiveness(intrusiveness)) {
      CUEING_LOG(
          base::StringPrintf("target %s does not support intrusiveness %s",
                             GetName(type), GetName(intrusiveness)));
      continue;
    }
    candidates.push_back(type);
  }

  if (candidates.empty()) {
    CUEING_LOG("EvaluateCues: no eligible targets.");
    RecordContextualCueingDecision(
        ContextualCueingDecision::kTargetFeatureNotEligible);
    return;
  }

  auto barrier = base::BarrierCallback<EligibilityResult>(
      candidates.size(),
      base::BindOnce(
          &ContextualCueingController::OnAllEligibilityChecksComplete,
          evaluation_weak_ptr_factory_.GetWeakPtr(), web_contents->GetWeakPtr(),
          url, intrusiveness));

  for (CueTargetType type : candidates) {
    CueTarget* target = GetTarget(type);
    CHECK(target);
    target->CheckEligibility(
        web_contents->GetWeakPtr(), intrusiveness,
        base::BindOnce(
            [](CueTargetType t, base::OnceCallback<void(EligibilityResult)> cb,
               CueTarget::EligibilityCheckResult result) {
              std::move(cb).Run(EligibilityResult{
                  .type = t,
                  .result = std::move(result),
              });
            },
            type, barrier));
  }
}

void ContextualCueingController::OnAllEligibilityChecksComplete(
    base::WeakPtr<content::WebContents> web_contents,
    GURL url,
    CueIntrusiveness intrusiveness,
    std::vector<EligibilityResult> results) {
  // Guard: if the tab navigated away while checks were in-flight, bail.
  if (!web_contents) {
    CUEING_LOG("OnAllEligibilityChecksComplete: WebContents destroyed.");
    RecordContextualCueingDecision(
        ContextualCueingDecision::kWebContentsDestroyed);
    return;
  }
  if (tab_->GetContents() != web_contents.get() ||
      web_contents->GetLastCommittedURL() != url) {
    CUEING_LOG("OnAllEligibilityChecksComplete: tab navigated away.");
    RecordContextualCueingDecision(
        ContextualCueingDecision::kNoLongerActiveTabAfterEligibilityCheck);
    return;
  }

  // If the tab is not activated, filter out targets that do not support quiet
  // cues and downgrade intrusiveness to quiet.
  bool tab_activated = tab_->IsActivated();
  if (!tab_activated) {
    intrusiveness = CueIntrusiveness::kQuiet;
  }

  // Collect eligible candidate arms and select the winner via UCB scoring.
  // Each eligible target contributes one candidate arm per matched
  // UcbTargetKey (falling back to GetDefaultUcbTargetKey when empty).
  auto* window = tab_->GetBrowserWindowInterface();
  auto* side_panel_ui = window ? SidePanelUI::From(window) : nullptr;
  const bool side_panel_showing =
      side_panel_ui && side_panel_ui->IsSidePanelShowing();
  bool eligible_blocked_by_side_panel = false;

  struct CandidateArm {
    size_t result_index = 0;
    CueTargetType type = CueTargetType::kGlic;
    UcbTargetKey ucb_key = UcbTargetKey::kGlicShopping;
  };
  std::optional<CandidateArm> override_winner;
  std::vector<CandidateArm> candidate_arms;
  std::vector<UcbTargetKey> candidate_keys;

  for (size_t i = 0; i < results.size(); ++i) {
    const auto& r = results[i];
    if (!r.result.eligible) {
      CUEING_LOG(base::StringPrintf("target %s not eligible", GetName(r.type)));
      continue;
    }
    CueTarget* target = GetTarget(r.type);
    if (!tab_activated) {
      if (!target || !target->SupportsIntrusiveness(CueIntrusiveness::kQuiet)) {
        CUEING_LOG(base::StringPrintf(
            "target %s gone or does not support intrusiveness",
            GetName(r.type)));
        continue;
      }
    }
    if (side_panel_showing && target && !target->IsPersistent()) {
      CUEING_LOG(base::StringPrintf(
          "Not attempting to show/generate cue for '%s' because side panel is "
          "visible.",
          GetName(r.type)));
      eligible_blocked_by_side_panel = true;
      continue;
    }

    const UcbTargetKey default_key = GetDefaultUcbTargetKey(r.type);
    if (base::FeatureList::IsEnabled(
            kContextualCueingV2AllowOverridingUcbScoring) &&
        target && target->OverridesUcbScoring()) {
      const UcbTargetKey override_key =
          r.result.ucb_keys.empty() ? default_key : r.result.ucb_keys.front();
      CUEING_LOG(base::StringPrintf(
          "  Target '%s' (UCB key '%s') overrides UCB scoring and "
          "automatically wins.",
          GetName(r.type), GetName(override_key)));
      override_winner = CandidateArm{
          .result_index = i,
          .type = r.type,
          .ucb_key = override_key,
      };
      break;
    }

    base::span<const UcbTargetKey> keys = r.result.ucb_keys;
    if (keys.empty()) {
      keys = base::span_from_ref(default_key);
    }
    for (UcbTargetKey ucb_key : keys) {
      candidate_arms.push_back(CandidateArm{
          .result_index = i,
          .type = r.type,
          .ucb_key = ucb_key,
      });
      candidate_keys.push_back(ucb_key);
    }
  }

  if (!override_winner.has_value() && candidate_arms.empty()) {
    if (eligible_blocked_by_side_panel) {
      CUEING_LOG(
          "Not attempting to show/generate cue because side panel is visible.");
      RecordContextualCueingDecision(
          ContextualCueingDecision::kSidePanelShowing);
      return;
    }
    CUEING_LOG("OnAllEligibilityChecksComplete: no targets eligible.");
    RecordContextualCueingDecision(
        tab_activated ? ContextualCueingDecision::kTargetFeatureNotEligible
                      : ContextualCueingDecision::
                            kNoLongerActiveTabAfterEligibilityCheck);
    return;
  }

  CandidateArm winner;
  double best_score = std::numeric_limits<double>::infinity();
  bool is_reexploration = false;
  if (override_winner.has_value()) {
    winner = *override_winner;
  } else {
    if (optimization_guide_keyed_service_ &&
        optimization_guide_keyed_service_->GetOptimizationGuideLogger() &&
        optimization_guide_keyed_service_->GetOptimizationGuideLogger()
            ->ShouldEnableDebugLogs()) {
      for (const auto& arm : candidate_arms) {
        CUEING_LOG(base::StringPrintf(
            "  Target '%s' (UCB key '%s') eligible, UCB score: %.4f",
            GetName(arm.type), GetName(arm.ucb_key),
            contextual_cueing_service_->GetUcbScore(arm.ucb_key)));
      }
    }

    std::optional<ContextualCueingService::UcbSelectionResult> selection =
        contextual_cueing_service_->SelectUcbWinner(candidate_keys);
    if (!selection.has_value()) {
      RecordUcbSelectionOutcome(UcbSelectionOutcome::kSuppressed);
      CUEING_LOG(
          "OnAllEligibilityChecksComplete: all eligible candidates suppressed "
          "by UCB control arm.");
      RecordContextualCueingDecision(
          ContextualCueingDecision::kSuppressedByUcb);
      return;
    }
    RecordUcbSelectionOutcome(selection->is_reexploration
                                  ? UcbSelectionOutcome::kReexplored
                                  : UcbSelectionOutcome::kSelected);
    winner = candidate_arms[selection->candidate_index];
    best_score = selection->score;
    is_reexploration = selection->is_reexploration;
  }

  CueTarget::ContentGenerator winning_generator =
      std::move(results[winner.result_index].result.generator);

  CUEING_LOG(base::StringPrintf(
      "OnAllEligibilityChecksComplete: winner is '%s' (UCB key '%s', score "
      "%.4f%s)",
      GetName(winner.type), GetName(winner.ucb_key), best_score,
      is_reexploration ? ", re-explored" : ""));

  if (winning_generator) {
    // Target provides its own content — run the generator.
    std::move(winning_generator)
        .Run(base::BindOnce(&ContextualCueingController::OnContentGenerated,
                            weak_ptr_factory_.GetWeakPtr(), winner.type,
                            winner.ucb_key, intrusiveness));
  } else {
    // No local generator — delegate to MES.
    CHECK_EQ(intrusiveness, CueIntrusiveness::kLoud);
    const bool matched_multiple_ucb_keys =
        results[winner.result_index].result.ucb_keys.size() > 1;
    const bool include_active_tab_script_tools =
        results[winner.result_index].result.include_active_tab_script_tools;
    const bool supports_personal_context =
        results[winner.result_index].result.supports_personal_context;
    InitiateModelExecutionRequest(winner.type, winner.ucb_key,
                                  matched_multiple_ucb_keys,
                                  include_active_tab_script_tools,
                                  supports_personal_context);
  }
}

void ContextualCueingController::OnContentGenerated(
    CueTargetType type,
    UcbTargetKey ucb_key,
    CueIntrusiveness intrusiveness,
    std::optional<optimization_guide::proto::ContextualCue> cue) {
  if (!cue) {
    CUEING_LOG(base::StringPrintf("ContentGenerator for '%s' returned no cue.",
                                  GetName(type)));
    OnShowCueFailed(ContextualCueingDecision::kModelExecutionFailed);
    return;
  }
  CueTarget* target = GetTarget(type);
  if (!target) {
    return;
  }
  if (IsAllowedToShowCue() != ContextualCueingDecision::kUnspecified) {
    return;
  }
  ShowCue(type, ucb_key, intrusiveness, *target, *cue, {});
}

void ContextualCueingController::InitiateModelExecutionRequest(
    CueTargetType winning_target_type,
    UcbTargetKey winning_ucb_key,
    bool matched_multiple_ucb_keys,
    bool include_active_tab_script_tools,
    bool supports_personal_context) {
  content::WebContents* active_web_contents = tab_->GetContents();
  CHECK(active_web_contents);

  tab_favicons_.clear();
  FetchFavicon(tab_, active_web_contents);

  if (!IsHistorySyncEnabled()) {
    CUEING_LOG("History sync is off.");
    RecordContextualCueingDecision(ContextualCueingDecision::kHistorySyncOff);
    return;
  }

  if (IsUserSubjectToAgeRestrictions()) {
    CUEING_LOG("User subject to age restrictions.");
    RecordContextualCueingDecision(
        ContextualCueingDecision::kAgeRestrictionEnforced);
    return;
  }

  if (!optimization_guide_keyed_service_) {
    CUEING_LOG("Model execution unavailable.");
    RecordContextualCueingDecision(
        ContextualCueingDecision::kModelExecutionUnavailable);
    return;
  }

  optimization_guide::proto::ContextualCueingRequest request;
  request.mutable_active_tab_page_context()->set_url(
      active_web_contents->GetLastCommittedURL().spec());
  request.mutable_active_tab_page_context()->set_title(
      base::UTF16ToUTF8(active_web_contents->GetTitle()));

  // Restrict the MES request to only the winning target's surface.
  CueTarget* winner = GetTarget(winning_target_type);
  if (winner &&
      winner->GetSurface() !=
          optimization_guide::proto::CONTEXTUAL_CUEING_SURFACE_UNSPECIFIED) {
    request.add_supported_surfaces(winner->GetSurface());
  }

  if (supports_personal_context) {
    request.mutable_client_capabilities()->set_supports_personal_context(true);
  }

  if (include_active_tab_script_tools) {
    if (!page_content_extraction_service_) {
      CUEING_LOG(
          "Skipping active-tab WebMCP script tools: no page content "
          "extraction service.");
    } else {
      std::optional<page_content_annotations::ExtractedPageContentResult>
          extracted_result = page_content_extraction_service_
                                 ->GetExtractedPageContentAndEligibilityForPage(
                                     active_web_contents->GetPrimaryPage());
      if (!extracted_result) {
        CUEING_LOG(
            "Skipping active-tab WebMCP script tools: no cached extracted "
            "page content.");
      } else if (!extracted_result->is_eligible_for_server_upload) {
        CUEING_LOG(
            "Skipping active-tab WebMCP script tools: page not eligible for "
            "server upload.");
      } else if (!extracted_result->page_content) {
        CUEING_LOG(
            "Skipping active-tab WebMCP script tools: no extracted page "
            "content.");
      } else {
        const int max_tools = std::max(0, kMaxNumScriptTools.Get());
        const int max_name_len = std::max(0, kMaxScriptToolNameLength.Get());
        const int max_desc_len =
            std::max(0, kMaxScriptToolDescriptionLength.Get());
        if (max_tools > 0 && max_name_len > 0) {
          for (const auto& tool :
               extracted_result->page_content->data.main_frame_data()
                   .script_tools()) {
            if (request.active_tab_script_tools_size() >= max_tools) {
              break;
            }
            std::string_view truncated_name =
                base::TruncateUTF8ToByteSize(tool.name(), max_name_len);
            if (truncated_name.empty()) {
              continue;
            }
            auto* out_tool = request.add_active_tab_script_tools();
            out_tool->set_name(truncated_name);
            if (max_desc_len > 0) {
              std::string_view truncated_desc = base::TruncateUTF8ToByteSize(
                  tool.description(), max_desc_len);
              if (!truncated_desc.empty()) {
                out_tool->set_description(truncated_desc);
              }
            }
          }
        }
      }
    }
  }
  CUEING_LOG(base::StringPrintf(
      "MES request: supports_personal_context=%d, "
      "include_active_tab_script_tools=%d, active_tab_script_tools=%d.",
      request.client_capabilities().supports_personal_context(),
      include_active_tab_script_tools, request.active_tab_script_tools_size()));

  optimization_guide::proto::Tab active_tab =
      GetTabProtoFromWebContents(active_web_contents);
  const int max_historical_tabs = kMaxNumHistoricalTabs.Get();
  if (history_service_ && max_historical_tabs > 0) {
    history::QueryOptions options;
    options.begin_time = base::Time::Now() - kHistoricalTabsTimeWindow.Get();
    options.duplicate_policy = history::QueryOptions::REMOVE_ALL_DUPLICATES;
    options.policy_for_404_visits = history::VisitQuery404sPolicy::kExclude404s;
    // Only include visits originating from the local device (stored with an
    // empty `originator_cache_guid`) that are known to sync.
    options.restrict_to_synced_urls = true;
    options.client_ids = {""};
    // Buffer the query limit to account for deduplication against the active
    // tab, background tabs, and duplicate URL visits.
    options.max_count =
        max_historical_tabs * 2 + kMaxNumBackgroundTabs.Get() + 1;
    history_service_->QueryHistory(
        std::u16string(), options,
        base::BindOnce(&ContextualCueingController::OnHistoryQueryComplete,
                       weak_ptr_factory_.GetWeakPtr(), winning_target_type,
                       winning_ucb_key, matched_multiple_ucb_keys,
                       std::move(active_tab), std::move(request)),
        &cancelable_task_tracker_);
    return;
  }

  OnHistoryQueryComplete(winning_target_type, winning_ucb_key,
                         matched_multiple_ucb_keys, std::move(active_tab),
                         std::move(request), history::QueryResults());
}

void ContextualCueingController::OnHistoryQueryComplete(
    CueTargetType winning_target_type,
    UcbTargetKey winning_ucb_key,
    bool matched_multiple_ucb_keys,
    optimization_guide::proto::Tab active_tab,
    optimization_guide::proto::ContextualCueingRequest request,
    history::QueryResults results) {
  if (!tab_->GetContents() ||
      !AreTabsEqual(active_tab,
                    GetTabProtoFromWebContents(tab_->GetContents()))) {
    CUEING_LOG(
        "History query returned but tab for generated cue is no longer on the "
        "requested page.");
    OnShowCueFailed(
        ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution);
    return;
  }

  struct BackgroundTabInfo {
    base::Time last_active_time;
    raw_ptr<tabs::TabInterface> tab;
    raw_ptr<content::WebContents> contents;
  };
  std::vector<BackgroundTabInfo> background_tabs;
  if (TabListInterface* tab_list_interface =
          TabListInterface::From(tab_->GetBrowserWindowInterface())) {
    for (int i = 0; i < tab_list_interface->GetTabCount(); ++i) {
      tabs::TabInterface* tab = tab_list_interface->GetTab(i);
      if (tab == tab_) {
        // Active tab already added to the request.
        continue;
      }
      content::WebContents* tab_contents = tab ? tab->GetContents() : nullptr;
      if (!tab_contents) {
        continue;
      }
      if (!IsUrlEligibleForCue(tab_contents->GetLastCommittedURL())) {
        continue;
      }
      background_tabs.push_back(
          {.last_active_time = tab_contents->GetLastActiveTime(),
           .tab = tab,
           .contents = tab_contents});
    }
  }

  std::sort(background_tabs.begin(), background_tabs.end(),
            [](const BackgroundTabInfo& a, const BackgroundTabInfo& b) {
              return a.last_active_time > b.last_active_time;
            });

  for (size_t i = 0; i < std::min<size_t>(background_tabs.size(),
                                          kMaxNumBackgroundTabs.Get());
       ++i) {
    *request.add_background_tabs() =
        GetTabProtoFromWebContents(background_tabs[i].contents);
    FetchFavicon(background_tabs[i].tab, background_tabs[i].contents);
  }
  const bool debug_logging_enabled =
      optimization_guide_keyed_service_ &&
      optimization_guide_keyed_service_->GetOptimizationGuideLogger() &&
      optimization_guide_keyed_service_->GetOptimizationGuideLogger()
          ->ShouldEnableDebugLogs();
  const size_t dropped_background_tabs =
      background_tabs.size() -
      static_cast<size_t>(request.background_tabs_size());
  CUEING_LOG(base::StringPrintf(
      "Requesting %d background tabs (%zu eligible dropped by cap).",
      request.background_tabs_size(), dropped_background_tabs));
  if (debug_logging_enabled) {
    for (int i = 0; i < request.background_tabs_size(); ++i) {
      const optimization_guide::proto::Tab& bg_tab = request.background_tabs(i);
      CUEING_LOG(
          base::StringPrintf("  Background tab [%d]: url='%s' title='%s'", i,
                             bg_tab.url(), bg_tab.title()));
    }
  }
  LOCAL_HISTOGRAM_COUNTS_100("ContextualCueing.V2.NumRequestedBackgroundTabs",
                             request.background_tabs_size());

  const int max_historical_tabs = kMaxNumHistoricalTabs.Get();
  if (!results.empty() && max_historical_tabs > 0) {
    absl::flat_hash_set<std::string> seen_urls;
    seen_urls.insert(
        GURL(request.active_tab_page_context().url()).GetWithoutRef().spec());
    for (const auto& bg_tab : request.background_tabs()) {
      seen_urls.insert(GURL(bg_tab.url()).GetWithoutRef().spec());
    }

    for (const auto& visit : results) {
      if (request.historical_tabs_size() >= max_historical_tabs) {
        break;
      }
      if (!visit.url().is_valid() || !visit.url().SchemeIsHTTPOrHTTPS()) {
        continue;
      }
      if (!seen_urls.insert(visit.url().GetWithoutRef().spec()).second) {
        continue;
      }
      auto* historical_tab = request.add_historical_tabs();
      historical_tab->set_url(visit.url().spec());
      historical_tab->set_title(base::UTF16ToUTF8(visit.title()));
    }
  }
  CUEING_LOG(base::StringPrintf("Requesting %d historical tabs.",
                                request.historical_tabs_size()));
  if (debug_logging_enabled) {
    for (int i = 0; i < request.historical_tabs_size(); ++i) {
      const optimization_guide::proto::Tab& hist_tab =
          request.historical_tabs(i);
      CUEING_LOG(
          base::StringPrintf("  Historical tab [%d]: url='%s' title='%s'", i,
                             hist_tab.url(), hist_tab.title()));
    }
  }
  LOCAL_HISTOGRAM_COUNTS_100("ContextualCueing.V2.NumRequestedHistoricalTabs",
                             request.historical_tabs_size());

  std::vector<optimization_guide::proto::Tab> requested_background_tabs(
      request.background_tabs().begin(), request.background_tabs().end());
  optimization_guide_keyed_service_->ExecuteModel(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, request,
      {.service_type =
           kUsePrivateAi.Get()
               ? optimization_guide::ModelExecutionServiceType::kPrivateAi
               : optimization_guide::ModelExecutionServiceType::kDefault},
      base::BindOnce(
          &ContextualCueingController::OnModelExecutionResponseReceived,
          weak_ptr_factory_.GetWeakPtr(), winning_target_type, winning_ucb_key,
          matched_multiple_ucb_keys, std::move(active_tab),
          std::move(requested_background_tabs)));
}

void ContextualCueingController::FetchFavicon(
    tabs::TabInterface* tab,
    content::WebContents* web_contents) {
  if (!favicon_service_ || !web_contents || !tab) {
    return;
  }

  favicon_service_->GetFaviconImageForPageURL(
      web_contents->GetLastCommittedURL(),
      base::BindOnce(&ContextualCueingController::OnFaviconAvailable,
                     weak_ptr_factory_.GetWeakPtr(), tab->GetHandle()),
      &cancelable_task_tracker_);
}

void ContextualCueingController::OnModelExecutionResponseReceived(
    CueTargetType winning_target_type,
    UcbTargetKey winning_ucb_key,
    bool matched_multiple_ucb_keys,
    optimization_guide::proto::Tab active_tab,
    std::vector<optimization_guide::proto::Tab> background_tabs,
    optimization_guide::OptimizationGuideModelExecutionResult result,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry) {
  if (!tab_->GetContents() ||
      !AreTabsEqual(active_tab,
                    GetTabProtoFromWebContents(tab_->GetContents()))) {
    CUEING_LOG(
        "Model execution returned but tab for generated cue is no longer on "
        "the requested page.");
    OnShowCueFailed(
        ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution);
    return;
  }

  if (!result.response.has_value()) {
    CUEING_LOG("Model execution to generate cue failed.");
    OnShowCueFailed(ContextualCueingDecision::kModelExecutionFailed);
    return;
  }

  std::optional<optimization_guide::proto::ContextualCueingResponse> response =
      optimization_guide::ParsedAnyMetadata<
          optimization_guide::proto::ContextualCueingResponse>(
          *result.response);
  if (!response) {
    CUEING_LOG("Model execution to generate cue failed: couldn't parse proto.");
    OnShowCueFailed(
        ContextualCueingDecision::kModelExecutionResponseFailedToParse);
    return;
  }

  if (response->contextual_cues_size() == 0) {
    CUEING_LOG("Model execution to generate cue failed: no cues returned.");
    OnShowCueFailed(ContextualCueingDecision::kNoCues);
    return;
  }

  // TODO(crbug.com/515865902): Handle multiple cues. For now only use the first
  // one.
  const auto& cue = response->contextual_cues(0);

  if (!cue.has_anchored_message_cue() ||
      cue.anchored_message_cue().anchored_message_text().empty() ||
      cue.anchored_message_cue().action_text().empty()) {
    CUEING_LOG(
        "Model execution to generate cue failed: missing anchored message "
        "text.");
    OnShowCueFailed(ContextualCueingDecision::kMissingAnchoredMessageText);
    return;
  }

  std::optional<CueTargetType> target_type =
      GetTargetType(cue.fulfillment_surface_case());
  if (!target_type) {
    CUEING_LOG("Unknown fulfillment surface");
    OnShowCueFailed(ContextualCueingDecision::kUnknownFulfillmentSurface);
    return;
  }

  CueTarget* target = GetTarget(*target_type);
  if (!target) {
    CUEING_LOG(base::StringPrintf("No CueTarget registered for '%s'",
                                  GetName(*target_type)));
    OnShowCueFailed(ContextualCueingDecision::kTargetFeatureNotRegistered);
    return;
  }

  if (!IsHistorySyncEnabled()) {
    CUEING_LOG("History sync is off.");
    OnShowCueFailed(ContextualCueingDecision::kHistorySyncOff);
    return;
  }

  if (IsUserSubjectToAgeRestrictions()) {
    CUEING_LOG("User subject to age restrictions.");
    OnShowCueFailed(ContextualCueingDecision::kAgeRestrictionEnforced);
    return;
  }

  if (!target->IsEligible()) {
    CUEING_LOG(base::StringPrintf("Not eligible for '%s' cues",
                                  GetName(*target_type)));
    OnShowCueFailed(ContextualCueingDecision::kTargetFeatureNotEligible);
    return;
  }

  if (IsAllowedToShowCue() == ContextualCueingDecision::kUnspecified) {
    CueIntrusiveness intrusiveness = tab_->IsActivated()
                                         ? CueIntrusiveness::kLoud
                                         : CueIntrusiveness::kQuiet;
    const UcbTargetKey ucb_key = (*target_type == winning_target_type)
                                     ? winning_ucb_key
                                     : GetDefaultUcbTargetKey(*target_type);
    if (*target_type == CueTargetType::kGlic &&
        *target_type == winning_target_type &&
        ShouldRecordUcbStats(*target_type)) {
      RecordUcbVerticalAlignment(ucb_key, cue.suggested_cuj(),
                                 matched_multiple_ucb_keys);
    }
    ShowCue(*target_type, ucb_key, intrusiveness, *target, cue,
            background_tabs);
  }
}

bool ContextualCueingController::IsUserSubjectToAgeRestrictions() {
  if (!base::FeatureList::IsEnabled(kContextualCueingV2EnforceAgeRestriction)) {
    return false;
  }

  // If the user is not signed in, we cannot check their age. Say that they are
  // subject to age restrictions.
  if (!identity_manager_) {
    return true;
  }

  // If the user is signed in, check if they are subject to age restrictions.
  AccountCapabilities capabilities =
      identity_manager_
          ->FindExtendedAccountInfo(identity_manager_->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin))
          .GetAccountCapabilities();

  return capabilities.can_use_model_execution_features() !=
         signin::Tribool::kTrue;
}

ukm::SourceId ContextualCueingController::GetTabSourceId() const {
  return tab_->GetContents()
             ? tab_->GetContents()->GetPrimaryMainFrame()->GetPageUkmSourceId()
             : ukm::kInvalidSourceId;
}

bool ContextualCueingController::IsUrlEligibleForCue(const GURL& url) {
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  if (google_util::IsGoogleSearchUrl(url)) {
    return false;
  }
  if (template_url_service_ &&
      template_url_service_->ExtractSearchMetadata(url)) {
    return false;
  }
  return true;
}

ContextualCueingDecision ContextualCueingController::IsAllowedToShowCue() {
  auto* window = tab_->GetBrowserWindowInterface();
  if (!window) {
    CUEING_LOG("Not attempting to show cue: window gone.");
    return ContextualCueingDecision::kNoActiveTab;
  }

  // Check if the user has opted out of contextual cues.
  PrefService* pref_service = tab_->GetProfile()->GetPrefs();
  optimization_guide::prefs::FeatureOptInState opt_in_state = static_cast<
      optimization_guide::prefs::FeatureOptInState>(pref_service->GetInteger(
      optimization_guide::prefs::GetSettingEnabledPrefName(
          optimization_guide::UserVisibleFeatureKey::kContextualCueing)));
  if (opt_in_state == optimization_guide::prefs::FeatureOptInState::kDisabled) {
    CUEING_LOG(
        "Not attempting to show/generate cue because user has opted out of "
        "contextual cues.");
    RecordContextualCueingDecision(ContextualCueingDecision::kUserOptedOut);
    return ContextualCueingDecision::kUserOptedOut;
  }

  // Check enterprise policy.
  if (pref_service->GetInteger(
          optimization_guide::prefs::kChromeSuggestionsSettings) ==
      static_cast<int>(
          contextual_cueing::ChromeSuggestionsSettingsValue::kDisabled)) {
    CUEING_LOG(
        "Not attempting to show/generate cue because enterprise policy has "
        "disabled contextual cues.");
    RecordContextualCueingDecision(
        ContextualCueingDecision::kDisabledByEnterprisePolicy);
    return ContextualCueingDecision::kDisabledByEnterprisePolicy;
  }

#if !BUILDFLAG(IS_ANDROID)
  auto* browser_user_education_interface =
      BrowserUserEducationInterface::From(window);
  if (browser_user_education_interface &&
      browser_user_education_interface->IsAnyFeaturePromoActive()) {
    CUEING_LOG(
        "Not attempting to show/generate cue because a feature promo is "
        "active.");
    RecordContextualCueingDecision(
        ContextualCueingDecision::kFeaturePromoActive);
    return ContextualCueingDecision::kFeaturePromoActive;
  }
#endif

  auto* infobar_manager =
      infobars::ContentInfoBarManager::FromWebContents(tab_->GetContents());
  if (infobar_manager && !infobar_manager->infobars().empty()) {
    CUEING_LOG(
        "Not attempting to show/generate cue because infobar is visible.");
    RecordContextualCueingDecision(ContextualCueingDecision::kInfobarVisible);
    return ContextualCueingDecision::kInfobarVisible;
  }

  if (auto* side_panel_ui = SidePanelUI::From(window);
      side_panel_ui && side_panel_ui->IsSidePanelShowing()) {
    bool bypass_for_target = false;
    for (const auto& [type, target] : cue_targets_) {
      if (target && target->IsPersistent()) {
        bypass_for_target = true;
        break;
      }
    }

    if (!bypass_for_target) {
      CUEING_LOG(
          "Not attempting to show/generate cue because side panel is visible.");
      RecordContextualCueingDecision(
          ContextualCueingDecision::kSidePanelShowing);
      return ContextualCueingDecision::kSidePanelShowing;
    }
  }

  if (tab_->IsSplit() && !kShouldShowCueInSplitView.Get()) {
    CUEING_LOG(
        "Not attempting to show/generate cue because active tab is in "
        "split view.");
    RecordContextualCueingDecision(ContextualCueingDecision::kTabInSplitView);
    return ContextualCueingDecision::kTabInSplitView;
  }

#if !BUILDFLAG(IS_ANDROID)
  if (page_actions::PageActionController* page_action_controller =
          page_actions::PageActionController::From(tab_)) {
    if (page_action_controller->GetActiveAnchoredMessage().has_value() ||
        active_cue_data_.has_value()) {
      CUEING_LOG(
          "Not attempting to show/generate cue because another contextual cue "
          "or anchored message is currently showing.");
      RecordContextualCueingDecision(
          ContextualCueingDecision::kAnchoredMessageAlreadyShowing);
      return ContextualCueingDecision::kAnchoredMessageAlreadyShowing;
    }
  }
#endif

  return ContextualCueingDecision::kUnspecified;
}

std::pair<std::vector<tabs::TabHandle>, CueTabMetrics>
ContextualCueingController::GetTabsToShow(
    const optimization_guide::proto::ContextualCue& cue) {
  std::vector<tabs::TabHandle> tabs_to_show;
  CueTabMetrics tab_metrics;
  auto& tab_handle_factory = tabs::SessionMappedTabHandleFactory::GetInstance();
  auto* window = tab_->GetBrowserWindowInterface();
  for (const auto& tab : cue.anchored_message_cue().tabs_to_show()) {
    SessionID session_id = SessionID::FromSerializedValue(
        static_cast<SessionID::id_type>(tab.tab_id()));
    if (!session_id.is_valid()) {
      ++tab_metrics.missing_count;
      continue;
    }

    tabs::TabHandle handle(
        tab_handle_factory.GetHandleForSessionId(session_id.id()));
    // Ensure tab is valid and belongs to the current browser window.
    if (handle.Get() && handle.Get()->GetContents() &&
        handle.Get()->GetBrowserWindowInterface() == window) {
      // Check whether the tab's current URL still matches the URL from the
      // response. If the tab has navigated away, skip it.
      GURL response_url(tab.url());
      const GURL& live_url = handle.Get()->GetContents()->GetLastCommittedURL();
      if (!response_url.EqualsIgnoringRef(live_url)) {
        ++tab_metrics.navigated_away_count;
        continue;
      }

      tabs_to_show.push_back(handle);
      ++tab_metrics.matched_count;
    } else {
      ++tab_metrics.missing_count;
    }
  }

  // Also show this tab if it isn't already shown.
  tabs::TabHandle active_handle = tab_->GetHandle();
  if (std::find(tabs_to_show.begin(), tabs_to_show.end(), active_handle) ==
      tabs_to_show.end()) {
    tabs_to_show.push_back(active_handle);
  }

  CUEING_LOG(base::StringPrintf("%d tabs to show.", tabs_to_show.size()));
  return {tabs_to_show, tab_metrics};
}

void ContextualCueingController::ShowCue(
    CueTargetType cue_type,
    UcbTargetKey ucb_key,
    CueIntrusiveness intrusiveness,
    const CueTarget& target,
    const optimization_guide::proto::ContextualCue& cue,
    const std::vector<optimization_guide::proto::Tab>& background_tabs) {
  auto [tabs_to_show, tab_metrics] = GetTabsToShow(cue);
  std::string cue_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  CueActionData action_data =
      target.CueActionDataFromResponse(cue, tabs_to_show);

  const std::string cuj =
      cue.suggested_cuj().empty() ? GetName(cue_type) : cue.suggested_cuj();

  auto* window = tab_->GetBrowserWindowInterface();
  CHECK(window);
  base::TimeDelta show_latency;
  base::Time page_load_time = tab_->GetContents()
                                  ->GetController()
                                  .GetLastCommittedEntry()
                                  ->GetTimestamp();
  if (!page_load_time.is_null()) {
    show_latency = base::Time::Now() - page_load_time;
  }

  bool is_pdf = tab_->GetContents() &&
                tab_->GetContents()->GetContentsMimeType() == pdf::kPDFMimeType;
  RecordCueShownMetrics(GetTabSourceId(), cuj, tab_metrics, show_latency,
                        is_pdf);

  RecordCueShownToPrivateInsights(tab_->GetProfile(), cue_id, cue_type, cue,
                                  tab_, tabs_to_show, background_tabs, cuj);

  cue_hidden_time_ = base::TimeTicks();
#if BUILDFLAG(IS_ANDROID)
  NOTIMPLEMENTED()
      << "Contextual cueing anchored message UI is not implemented for Android";
#else
  const auto& strings = cue.anchored_message_cue();
  active_cue_data_.emplace(cue_type, ucb_key, cue, tabs_to_show,
                           background_tabs, cuj, action_data, cue_id);

  page_actions::PageActionController* page_action_controller =
      page_actions::PageActionController::From(tab_);
  if (!page_action_controller) {
    CUEING_LOG("Not attempting to show cue: no page action controller.");
    RecordContextualCueingDecision(ContextualCueingDecision::kNoActiveTab);
    return;
  }

  dependencies_.clear();
  for (const auto& handle : tabs_to_show) {
    if (handle.Get() && handle.Get() != tab_ && handle.Get()->GetContents()) {
      dependencies_.insert(
          sessions::SessionTabHelper::IdForTab(handle.Get()->GetContents()));
    }
  }
  // The cue has to go away when a tab it depends on is closed, so watch the
  // tab list for as long as there are such tabs.
  if (dependencies_.empty()) {
    tab_list_observation_.Reset();
  } else {
    ObserveTabList();
  }

  ObserveSidePanel();
  page_action_observer_->RegisterAsPageActionObserver(*page_action_controller);

  page_action_controller->OverrideText(
      kActionAnchoredContextualCue, base::UTF8ToUTF16(strings.action_text()));
  page_action_controller->OverrideImage(kActionAnchoredContextualCue,
                                        target.GetOmniboxChipIcon());
  page_action_controller->OverrideAccessibleName(
      kActionAnchoredContextualCue, base::UTF8ToUTF16(strings.action_text()));
  page_action_controller->OverrideTooltip(
      kActionAnchoredContextualCue, base::UTF8ToUTF16(strings.action_text()));

  page_action_controller->SetAnchoredMessageIcon(
      kActionAnchoredContextualCue, target.GetAnchoredMessageIcon());
  page_action_controller->SetAnchoredMessageText(
      kActionAnchoredContextualCue,
      base::UTF8ToUTF16(strings.anchored_message_text()));

  auto menu_model = std::make_unique<ContextualCueingMenuModel>(
      tab_->GetProfile(), weak_ptr_factory_.GetWeakPtr(), cue_type, ucb_key,
      cue, tabs_to_show, background_tabs, cuj, std::move(action_data), cue_id,
      target.SupportsEditPrompt());
  page_action_controller->SetAnchoredMessageAction(
      kActionAnchoredContextualCue,
      page_actions::AnchoredMessageActionIconType::kMenu,
      std::move(menu_model));

  MaybeShowTabList(page_action_controller, tabs_to_show);

  // Record the intended priority before calling Show(), so that synchronous
  // observer callbacks triggered by Show() (such as OnPageActionIconShown) know
  // that a loud anchored message is being shown rather than a quiet chip.
  if (intrusiveness == CueIntrusiveness::kLoud) {
    current_anchored_message_priority_ =
        page_actions::PageActionPriorityCategory::kProactiveSuggestion;
  }

  // Show() must be called before ShowAnchoredMessage() because the page action
  // must be requested to be visible in the model for the anchored message to
  // be displayed.
  page_action_controller->Show(kActionAnchoredContextualCue);

  if (intrusiveness == CueIntrusiveness::kLoud) {
    page_actions::AnchoredMessageConfig config(
        page_actions::PageActionPriorityCategory::kProactiveSuggestion);
    config.timeout_ = kAnchoredMessageTimeout.Get();
    page_action_controller->ShowAnchoredMessage(kActionAnchoredContextualCue,
                                                config);
  }

  CUEING_LOG(base::StringPrintf(
      "Showing %s cue for CUJ %s: %s [%s]",
      intrusiveness == CueIntrusiveness::kLoud ? "loud" : "quiet", cuj,
      strings.anchored_message_text(), strings.action_text()));

  auto cue_log = contextual_cueing_internals::mojom::CueLog::New();
  cue_log->cuj = cuj;
  cue_log->anchored_message_text = strings.anchored_message_text();
  cue_log->action_text = strings.action_text();
  if (tab_ && tab_->GetContents()) {
    cue_log->url = tab_->GetContents()->GetLastCommittedURL();
  }
  if (cue.has_gemini_in_chrome_surface() &&
      cue.gemini_in_chrome_surface().has_prompt()) {
    cue_log->prompt = cue.gemini_in_chrome_surface().prompt();
  }
  contextual_cueing_service_->LogCueShownMetadata(std::move(cue_log));

  contextual_cueing_service_->OnCueShown(
      tab_->GetContents()->GetLastCommittedURL(), ucb_key,
      ShouldRecordUcbStats(cue_type), intrusiveness);
#endif

  base::UmaHistogramSparse("ContextualCueing.ShownCueCUJ",
                           base::HashMetricName(cuj));

  RecordContextualCueingDecision(ContextualCueingDecision::kSuccess);
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualCueingController::MaybeShowTabList(
    page_actions::PageActionController* page_action_controller,
    const std::vector<tabs::TabHandle>& tabs_to_show) {
  page_action_controller->SetAnchoredMessageExpandableContent(
      kActionAnchoredContextualCue, std::nullopt);

  const TabListVisibility visibility_mode = kTabListVisibility.Get();
  if (visibility_mode == TabListVisibility::kNever) {
    return;
  }

  const size_t min_tab_count =
      visibility_mode == TabListVisibility::kOnlyIfMultiple ? 2ul : 1ul;
  if (tabs_to_show.size() < min_tab_count) {
    return;
  }

  int missing_favicon_count = 0;
  std::vector<page_actions::AnchoredMessageExpandableItem> tab_items;
  tab_items.reserve(tabs_to_show.size());
  base::flat_set<std::string> domains;
  for (tabs::TabHandle handle : tabs_to_show) {
    const tabs::TabInterface* tab = handle.Get();
    if (!tab) {
      continue;
    }

    // TODO(crbug.com/507551989): Display "Current tab" on the active tab's
    // entry.
    std::u16string title = tab->GetTitle();
    CUEING_LOG(base::StringPrintf("title: %s", base::UTF16ToUTF8(title)));

    ui::ImageModel favicon;
    auto it = tab_favicons_.find(handle);
    if (it != tab_favicons_.end()) {
      favicon = it->second;
    } else {
      favicon = favicon::GetDefaultFaviconModel();
      ++missing_favicon_count;
    }

    tab_items.emplace_back(std::move(favicon), std::move(title));
    domains.insert(tab->GetURL().GetHost());
  }

  if (tab_items.size() < min_tab_count) {
    return;
  }

  base::UmaHistogramExactLinear(
      "ContextualCueing.V2.MissingFaviconCount", missing_favicon_count,
      // Exclusive max of background tabs plus active tab.
      kMaxNumBackgroundTabs.Get() + 2);

  // Tab list heading.
  std::u16string heading = l10n_util::GetPluralStringFUTF16(
      IDS_CONTEXTUAL_CUEING_TAB_SHARING_HEADING, tab_items.size());
  CUEING_LOG(base::StringPrintf("heading: %s", base::UTF16ToUTF8(heading)));

  std::u16string expand_announcement =
      base::i18n::MessageFormatter::FormatWithNamedArgs(
          l10n_util::GetStringUTF16(
              IDS_CONTEXTUAL_CUEING_TAB_SHARING_EXPAND_BUTTON_ANNOUNCEMENT_V2),
          "NUM_TABS", static_cast<int>(tab_items.size()), "WEBSITE_LIST_STR",
          base::UTF8ToUTF16(base::JoinString(domains, ", ")));
  CUEING_LOG(base::StringPrintf("expand button a11y string: %s",
                                base::UTF16ToUTF8(expand_announcement)));

  page_action_controller->SetAnchoredMessageExpandableContent(
      kActionAnchoredContextualCue,
      std::make_optional<page_actions::AnchoredMessageExpandableContent>(
          {.heading = heading,
           .items = std::move(tab_items),
           .expand_button_accessible_name = std::move(expand_announcement)}));
}
#endif

void ContextualCueingController::OnCueHidden() {
  cue_hidden_time_ = base::TimeTicks();
  cue_shown_time_ = base::TimeTicks();
#if !BUILDFLAG(IS_ANDROID)
  current_anchored_message_priority_ = std::nullopt;
#endif
}

void ContextualCueingController::OnCueFormFactorShown(
    CueFormFactor form_factor) {
  std::string_view cuj;
  if (active_cue_data_) {
    cuj = active_cue_data_->cuj;
  }
  RecordCueFormFactorShown(cuj, form_factor);
  if (form_factor == CueFormFactor::kAnchoredMessage) {
    cue_shown_time_ = base::TimeTicks::Now();
  }
#if !BUILDFLAG(IS_ANDROID)
  if (active_cue_data_) {
    if (CueTarget* target = GetTarget(active_cue_data_->cue_type)) {
      if ((form_factor == CueFormFactor::kIcon ||
           form_factor == CueFormFactor::kChip) &&
          !current_anchored_message_priority_) {
        target->OnChipShown();
      } else if (form_factor == CueFormFactor::kAnchoredMessage &&
                 current_anchored_message_priority_) {
        target->OnAnchoredMessageShown(*current_anchored_message_priority_);
      }
    }
  }
#endif
}

void ContextualCueingController::OnCueFormFactorHidden(
    CueFormFactor form_factor) {
  std::string_view cuj;
  if (active_cue_data_) {
    cuj = active_cue_data_->cuj;
  }
  RecordCueFormFactorHidden(cuj, form_factor);
  if (form_factor == CueFormFactor::kAnchoredMessage) {
    cue_hidden_time_ = base::TimeTicks::Now();
#if !BUILDFLAG(IS_ANDROID)
    current_anchored_message_priority_ = std::nullopt;
#endif
  }
  // Resets the cue state and shown timer only when the entire page action
  // icon is hidden, preserving the original contextual cue lifecycle behavior.
  if (form_factor == CueFormFactor::kIcon) {
    OnCueHidden();
  }
}

void ContextualCueingController::OnFaviconAvailable(
    tabs::TabHandle handle,
    const favicon_base::FaviconImageResult& image_result) {
  if (!image_result.image.IsEmpty()) {
    tab_favicons_[handle] = ui::ImageModel::FromImage(image_result.image);
  }
}

void ContextualCueingController::OnShowCueFailed(
    ContextualCueingDecision decision) {
  RecordContextualCueingDecision(decision);
  cancelable_task_tracker_.TryCancelAll();
}

void ContextualCueingController::RecordContextualCueingDecision(
    ContextualCueingDecision decision) {
  CUEING_LOG(base::StringPrintf("Decision: %s", GetName(decision)));
  contextual_cueing::RecordContextualCueingDecision(GetTabSourceId(), decision);
}

void ContextualCueingController::OnSidePanelShown() {
  if (active_cue_data_) {
    CueTarget* target = GetTarget(active_cue_data_->cue_type);
    if (target && target->IsPersistent()) {
      HideAnchoredMessage();
      return;
    }
  }
  HideCue();
}

void ContextualCueingController::OnCueClicked(
    CueTargetType cue_type,
    UcbTargetKey ucb_key,
    optimization_guide::proto::ContextualCue cue,
    std::vector<tabs::TabHandle> tabs_to_show,
    std::vector<optimization_guide::proto::Tab> background_tabs,
    std::string cuj,
    CueActionData action,
    std::string cue_id) {
  CUEING_LOG(
      base::StringPrintf("Cue type '%s' was clicked", GetName(cue_type)));
#if !BUILDFLAG(IS_ANDROID)
  CHECK(page_action_observer_);
  const page_actions::PageActionState& state =
      page_action_observer_->GetCurrentPageActionState();
  if (!state.anchored_message_showing) {
    if (CueTarget* target = GetTarget(cue_type)) {
      target->OnChipClicked();
    }
    // Re-show the anchored message to allow for the user to see the tab
    // sharing UI before invoking the cue target's click action
    if (page_actions::PageActionController* page_action_controller =
            page_actions::PageActionController::From(tab_)) {
      current_anchored_message_priority_ =
          page_actions::PageActionPriorityCategory::kUserInteraction;
      page_action_controller->ShowAnchoredMessage(
          kActionAnchoredContextualCue,
          page_actions::AnchoredMessageConfig(
              page_actions::PageActionPriorityCategory::kUserInteraction));
      if (!cue_hidden_time_.is_null()) {
        base::TimeDelta collapsed_duration =
            base::TimeTicks::Now() - cue_hidden_time_;
        RecordChipClickedCollapsedDuration(collapsed_duration);
        cue_hidden_time_ = base::TimeTicks();
      }
    }
    return;
  }
#endif

  OnCueInteraction(ContextualCueingInteraction::kCueClicked, cue_type, ucb_key,
                   cue, tabs_to_show, background_tabs, cuj, std::move(action),
                   cue_id);
}

void ContextualCueingController::OnCueInteraction(
    ContextualCueingInteraction interaction_type,
    CueTargetType cue_type,
    UcbTargetKey ucb_key,
    const optimization_guide::proto::ContextualCue& cue,
    const std::vector<tabs::TabHandle>& tabs_to_show,
    const std::vector<optimization_guide::proto::Tab>& background_tabs,
    const std::string& cuj,
    CueActionData action,
    std::string cue_id) {
  base::TimeDelta shown_duration = ExtractCueShownDuration();
  ukm::SourceId source_id = GetTabSourceId();

  bool is_pdf = tab_->GetContents() &&
                tab_->GetContents()->GetContentsMimeType() == pdf::kPDFMimeType;
  RecordContextualCueingInteraction(interaction_type, cuj, source_id,
                                    shown_duration, is_pdf);

  RecordCueingInteractionToPrivateInsights(
      tab_->GetProfile(), cue_id, cue_type, cue, tab_, tabs_to_show,
      background_tabs, interaction_type, cuj, shown_duration);

  if (interaction_type == ContextualCueingInteraction::kCueDismissed) {
    CueTarget* target = GetTarget(cue_type);
    if (target && target->DowngradesToQuietOnDismiss()) {
      HideAnchoredMessage();
    } else {
      HideCue();
    }
  } else {
    CueTarget* target = GetTarget(cue_type);
    if (!target || !target->IsPersistent()) {
      HideCue();
    } else {
      HideAnchoredMessage();
    }
  }

  switch (interaction_type) {
    case ContextualCueingInteraction::kCueDismissed:
      if (CueTarget* target = GetTarget(cue_type)) {
        target->OnDismissed();
      }
      contextual_cueing_service_->OnCueDismissed(
          ucb_key, ShouldRecordUcbStats(cue_type));
      MaybeLaunchDismissHatsSurvey(cue_type, cuj);
      break;
    case ContextualCueingInteraction::kCueEditPrompt:
      if (CueTarget* target = GetTarget(cue_type)) {
        target->OnEditPrompt(std::move(action));
      }
      break;
    case ContextualCueingInteraction::kCueSuggestionsSettings:
      if (CueTarget* target = GetTarget(cue_type)) {
        target->OnSuggestionsSettingsOpened();
      }
#if !BUILDFLAG(IS_ANDROID)
      chrome::ShowSettingsSubPageForProfile(tab_->GetProfile(),
                                            chrome::kSuggestionsSubPage);
#endif
      break;
    case ContextualCueingInteraction::kCueClicked:
      if (CueTarget* target = GetTarget(cue_type)) {
        target->OnAnchoredMessageClicked(std::move(action));
      }
      contextual_cueing_service_->OnCueClicked(ucb_key,
                                               ShouldRecordUcbStats(cue_type));
      break;
  }
}

void ContextualCueingController::MaybeLaunchDismissHatsSurvey(
    CueTargetType cue_type,
    const std::string& cuj) {
#if !BUILDFLAG(IS_ANDROID)
  Profile* profile = tab_->GetProfile();
  content::WebContents* web_contents = tab_->GetContents();
  if (!profile || !web_contents) {
    return;
  }

  ContextualCueSurveyCategory category = GetSurveyCategory(cue_type, cuj);
  if (category == ContextualCueSurveyCategory::kUnknown) {
    return;
  }

  PrefService* prefs = profile->GetPrefs();
  if (prefs::HasDismissSurveyBeenShown(prefs, category)) {
    return;
  }

  HatsService* hats_service =
      HatsServiceFactory::GetForProfile(profile, /*create_if_necessary=*/true);
  if (!hats_service) {
    return;
  }

  hats_service->LaunchSurveyForWebContents(
      kHatsSurveyTriggerContextualCueingDismissed, web_contents,
      /*product_specific_bits_data=*/{},
      /*product_specific_string_data=*/
      {{"CUJ", GetSurveyCujName(cuj)},
       {"hostname", web_contents->GetLastCommittedURL().GetHost()}},
      /*success_callback=*/
      base::BindOnce(
          [](base::WeakPtr<Profile> weak_profile,
             ContextualCueSurveyCategory cat) {
            if (weak_profile) {
              prefs::SetDismissSurveyShown(weak_profile->GetPrefs(), cat);
            }
          },
          profile->GetWeakPtr(), category));
#endif
}

base::TimeDelta ContextualCueingController::ExtractCueShownDuration() {
  if (cue_shown_time_.is_null()) {
    return base::TimeDelta();
  }
  base::TimeDelta duration = base::TimeTicks::Now() - cue_shown_time_;
  cue_shown_time_ = base::TimeTicks();
  return duration;
}

void ContextualCueingController::HideCue() {
#if !BUILDFLAG(IS_ANDROID)
  active_cue_data_.reset();
  dependencies_.clear();
  tab_list_observation_.Reset();
  current_anchored_message_priority_ = std::nullopt;
  page_actions::PageActionController* page_action_controller =
      page_actions::PageActionController::From(tab_);
  if (!page_action_controller) {
    return;
  }
  page_action_controller->ClearOverrideAccessibleName(
      kActionAnchoredContextualCue);
  page_action_controller->ClearOverrideTooltip(kActionAnchoredContextualCue);
  page_action_controller->HideAnchoredMessage(kActionAnchoredContextualCue);
  // The anchored message collapses to a suggestion chip when it times out.
  page_action_controller->HideSuggestionChip(kActionAnchoredContextualCue);
  page_action_controller->Hide(kActionAnchoredContextualCue);
#endif
}

void ContextualCueingController::HideCueForTarget(CueTargetType type) {
#if !BUILDFLAG(IS_ANDROID)
  if (active_cue_data_ && active_cue_data_->cue_type == type) {
    HideCue();
  }
#endif
}

void ContextualCueingController::HideAnchoredMessage() {
#if !BUILDFLAG(IS_ANDROID)
  if (page_actions::PageActionController* page_action_controller =
          page_actions::PageActionController::From(tab_)) {
    page_action_controller->HideAnchoredMessage(kActionAnchoredContextualCue);
  }
#endif
}

void ContextualCueingController::ObserveSidePanel() {
  if (side_panel_shown_subscription_) {
    return;
  }
  if (auto* window = tab_->GetBrowserWindowInterface()) {
    if (auto* side_panel_ui = SidePanelUI::From(window)) {
      side_panel_shown_subscription_ = side_panel_ui->RegisterSidePanelShown(
          base::BindRepeating(&ContextualCueingController::OnSidePanelShown,
                              weak_ptr_factory_.GetWeakPtr()));
    }
  }
}

CueTarget* ContextualCueingController::GetTarget(CueTargetType type) {
  auto iter = cue_targets_.find(type);
  return iter != cue_targets_.end() ? iter->second.get() : nullptr;
}

std::optional<CueTargetType>
ContextualCueingController::GetShowingCueTargetType() const {
  if (!active_cue_data_) {
    return std::nullopt;
  }
  return active_cue_data_->cue_type;
}

bool ContextualCueingController::ShouldRecordUcbStats(
    CueTargetType type) const {
  if (!base::FeatureList::IsEnabled(
          kContextualCueingV2AllowOverridingUcbScoring)) {
    return true;
  }
  auto iter = cue_targets_.find(type);
  if (iter == cue_targets_.end()) {
    return true;
  }
  return !iter->second->OverridesUcbScoring();
}

}  // namespace contextual_cueing
