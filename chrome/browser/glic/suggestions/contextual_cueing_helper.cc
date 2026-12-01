// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/suggestions/contextual_cueing_helper.h"

#include <memory>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_enums.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_features.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_page_data.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service_factory.h"
#include "chrome/browser/glic/suggestions/zero_state_suggestions_page_data.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/common/pref_names.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/optimization_guide/core/hints/hints_processing_util.h"
#include "components/optimization_guide/core/hints/optimization_guide_decider.h"
#include "components/optimization_guide/core/hints/optimization_metadata.h"
#include "components/optimization_guide/core/model_execution/model_execution_features_controller.h"
#include "components/optimization_guide/proto/contextual_cueing_metadata.pb.h"
#include "components/pdf/common/constants.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "net/http/http_response_headers.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#else
#include "chrome/browser/contextual_tasks/contextual_tasks_side_panel_coordinator.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/glic/glic_button_interface.h"  // nogncheck crbug.com/40147906
#endif

namespace glic {

DEFINE_USER_DATA(ContextualCueingHelper);

namespace {

Profile* GetProfile(content::WebContents* web_contents) {
  return Profile::FromBrowserContext(web_contents->GetBrowserContext());
}

}  // namespace

ContextualCueingHelper::AutoOpenResult
ContextualCueingHelper::RecordAutoOpenResult(GlicAutoOpenResult result) {
  base::UmaHistogramEnumeration("ContextualCueing.GlicAutoOpen.Result", result);
  if (result == GlicAutoOpenResult::kSuccess) {
    return AutoOpenResult::kAutoOpened;
  }
  return AutoOpenResult::kFallbackToNudge;
}

class ScopedNudgeDecisionRecorder {
 public:
  ScopedNudgeDecisionRecorder(
      optimization_guide::proto::OptimizationType optimization_type,
      ukm::SourceId source_id)
      : optimization_type_(optimization_type), source_id_(source_id) {}
  ~ScopedNudgeDecisionRecorder() {
    base::UmaHistogramEnumeration(
        base::StrCat({"ContextualCueing.NudgeDecision.",
                      optimization_guide::GetStringNameForOptimizationType(
                          optimization_type_)}),
        nudge_decision_);

    auto* ukm_recorder = ukm::UkmRecorder::Get();
    ukm::builders::ContextualCueing_NudgeDecision(source_id_)
        .SetNudgeDecision(static_cast<int64_t>(nudge_decision_))
        .SetOptimizationType(optimization_type_)
        .Record(ukm_recorder->Get());
  }

  void set_nudge_decision(NudgeDecision nudge_decision) {
    nudge_decision_ = nudge_decision;
  }

  NudgeDecision nudge_decision() const { return nudge_decision_; }

 private:
  optimization_guide::proto::OptimizationType optimization_type_;
  ukm::SourceId source_id_;
  NudgeDecision nudge_decision_ = NudgeDecision::kUnknown;
};

ContextualCueingHelper::ContextualCueingHelper(
    tabs::TabInterface* tab,
    OptimizationGuideKeyedService* ogks,
    ContextualCueingService* ccs)
    : content::WebContentsObserver(tab->GetContents()),
      contextual_cueing_enabled_(
          IsContextualCueingEnabled(GetProfile(tab->GetContents()))),
      zero_state_suggestions_enabled_(
          IsZeroStateSuggestionsEnabled(GetProfile(tab->GetContents()))),
      optimization_guide_keyed_service_(ogks),
      contextual_cueing_service_(ccs),
      scoped_unowned_user_data_(tab->GetUnownedUserDataHost(), *this) {
  if (contextual_cueing_enabled_) {
    // LINT.IfChange(OptType)
    optimization_guide_keyed_service_->RegisterOptimizationTypes(
        {optimization_guide::proto::GLIC_CONTEXTUAL_CUEING});
    // LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_cueing/histograms.xml:OptType)
  }
}

ContextualCueingHelper::~ContextualCueingHelper() = default;

glic::GlicNudgeController* ContextualCueingHelper::GetGlicNudgeController() {
  if (!contextual_cueing_enabled_) {
    return nullptr;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents());
  if (!tab) {
    return nullptr;
  }
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  if (!browser) {
    return nullptr;
  }
  return glic::GlicNudgeController::From(browser);
}

void ContextualCueingHelper::PrimaryPageChanged(content::Page& page) {
  has_first_contentful_paint_ = false;
}

void ContextualCueingHelper::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // Ignore sub-frame and uncommitted navigations.
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }
  if (!navigation_handle->HasCommitted()) {
    return;
  }

  last_same_doc_navigation_committed_ =
      navigation_handle->IsSameDocument()
          ? std::make_optional(base::TimeTicks::Now())
          : std::nullopt;

  // Ignore reloads.
  if (PageTransitionCoreTypeIs(navigation_handle->GetPageTransition(),
                               ui::PAGE_TRANSITION_RELOAD)) {
    return;
  }
  if (navigation_handle->GetPreviousPrimaryMainFrameURL() ==
      navigation_handle->GetURL()) {
    return;
  }

  // Reset FCP state.
  has_first_contentful_paint_ = false;

  // Clear zero state suggestions if needed.
  if (zero_state_suggestions_enabled_ && navigation_handle->IsSameDocument() &&
      ZeroStateSuggestionsPageData::GetForPage(
          web_contents()->GetPrimaryPage())) {
    ZeroStateSuggestionsPageData::DeleteForPage(
        web_contents()->GetPrimaryPage());
  }

  // Ignore fragment changes for cueing only.
  if (navigation_handle->GetPreviousPrimaryMainFrameURL().GetWithoutRef() ==
      navigation_handle->GetURL().GetWithoutRef()) {
    return;
  }

  if (!contextual_cueing_enabled_) {
    return;
  }

  // Make sure we always clear the nudge label anyway despite operating on
  // pages.
  auto* glic_nudge_controller = GetGlicNudgeController();
  if (glic_nudge_controller) {
    glic_nudge_controller->UpdateNudgeLabel(
        web_contents(), std::string(), /*prompt_suggestion=*/std::nullopt,
        glic::GlicNudgeActivity::kNudgeIgnoredNavigation, base::DoNothing());
  }

  // Do not report page loads for these types of navigations.
  if (navigation_handle->IsErrorPage() ||
      !navigation_handle->ShouldUpdateHistory()) {
    return;
  }

  // Ignore 404 pages.
  const int status_code =
      navigation_handle->GetResponseHeaders()
          ? navigation_handle->GetResponseHeaders()->response_code()
          : 0;
  if (status_code == 404) {
    return;
  }

  // We have already initiated nudging sequence for the page. Do not report page
  // load.
  if (ContextualCueingPageData::GetForPage(web_contents()->GetPrimaryPage())) {
    return;
  }

  contextual_cueing_service_->ReportPageLoad();
}

void ContextualCueingHelper::PrimaryMainDocumentElementAvailable() {
  if (!contextual_cueing_enabled_) {
    return;
  }

  // We have already initiated nudging sequence for the page. Do not see if we
  // should nudge.
  if (ContextualCueingPageData::GetForPage(web_contents()->GetPrimaryPage())) {
    return;
  }

  auto* glic_nudge_controller = GetGlicNudgeController();
  if (!glic_nudge_controller ||
      !web_contents()->GetLastCommittedURL().SchemeIsHTTPOrHTTPS()) {
    return;
  }
  // Determine if server data indicates a nudge should be shown.
  optimization_guide_keyed_service_->CanApplyOptimization(
      web_contents()->GetLastCommittedURL(),
      optimization_guide::proto::GLIC_CONTEXTUAL_CUEING,
      base::BindOnce(&ContextualCueingHelper::OnOptimizationGuideCueingMetadata,
                     weak_ptr_factory_.GetWeakPtr(), base::TimeTicks::Now()));
}

void ContextualCueingHelper::OnFirstContentfulPaintInPrimaryMainFrame(
    base::TimeTicks presentation_time) {
  if (!zero_state_suggestions_enabled_) {
    return;
  }

  has_first_contentful_paint_ = true;

  ZeroStateSuggestionsPageData* page_data =
      ZeroStateSuggestionsPageData::GetForPage(
          web_contents()->GetPrimaryPage());
  if (page_data) {
    page_data->InitiatePageContentExtraction();
  }
}

void ContextualCueingHelper::DocumentOnLoadCompletedInPrimaryMainFrame() {
  if (!zero_state_suggestions_enabled_) {
    return;
  }

  ZeroStateSuggestionsPageData* page_data =
      ZeroStateSuggestionsPageData::GetForPage(
          web_contents()->GetPrimaryPage());
  if (page_data) {
    page_data->InitiatePageContentExtraction();
  }
}

void ContextualCueingHelper::WebContentsDestroyed() {
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void ContextualCueingHelper::OnOptimizationGuideCueingMetadata(
    base::TimeTicks document_available_time,
    optimization_guide::OptimizationGuideDecision decision,
    const optimization_guide::OptimizationMetadata& metadata) {
  std::unique_ptr<ScopedNudgeDecisionRecorder> recorder =
      std::make_unique<ScopedNudgeDecisionRecorder>(
          optimization_guide::proto::GLIC_CONTEXTUAL_CUEING,
          web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());

  if (decision != optimization_guide::OptimizationGuideDecision::kTrue ||
      metadata.empty()) {
    recorder->set_nudge_decision(NudgeDecision::kServerDataUnavailable);
    return;
  }
  auto parsed = metadata.ParsedMetadata<
      optimization_guide::proto::GlicContextualCueingMetadata>();
  if (!parsed) {
    recorder->set_nudge_decision(NudgeDecision::kServerDataMalformed);
    return;
  }

  ContextualCueingPageData::RequestPageContentCallback request_callback;
  if (base::FeatureList::IsEnabled(kContextualCueingDemandDrivenPageContent)) {
    request_callback =
        base::BindOnce(&ContextualCueingService::RequestPageContentForPage,
                       contextual_cueing_service_->GetWeakPtr());
  }
  content::Page& primary_page = web_contents()->GetPrimaryPage();
  ContextualCueingPageData::CreateForPage(
      primary_page, std::move(*parsed),
      base::BindOnce(&ContextualCueingHelper::OnCueingDecision,
                     weak_ptr_factory_.GetWeakPtr(), primary_page.GetWeakPtr(),
                     std::move(recorder), document_available_time),
      std::move(request_callback));
}

bool ContextualCueingHelper::IsBrowserBlockingNudges(
    ScopedNudgeDecisionRecorder* recorder) {
  // Determine if the Browser is available for nudging.
  if (!web_contents()) {
    return false;
  }

  auto* tab_interface = tabs::TabInterface::GetFromContents(web_contents());
  if (!tab_interface) {
    return false;
  }

  BrowserWindowInterface* browser_window_interface =
      tab_interface->GetBrowserWindowInterface();

#if !BUILDFLAG(IS_ANDROID)  // NEEDS_ANDROID_IMPL
  if (!browser_window_interface) {
    return false;
  }
  auto* user_education_interface =
      BrowserUserEducationInterface::From(browser_window_interface);
  if (!user_education_interface) {
    return false;
  }

  if (user_education_interface->IsFeaturePromoActive(
          feature_engagement::kIPHGlicPromoFeature)) {
    recorder->set_nudge_decision(NudgeDecision::kNudgeNotShownIPH);
    return true;
  }
#endif

  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());

  if (!glic::GlicEnabling::IsEnabledForProfile(profile)) {
    return true;
  }

  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);

  if (browser_window_interface &&
      glic_service->IsPanelShowingForBrowser(*browser_window_interface)) {
    recorder->set_nudge_decision(NudgeDecision::kNudgeNotShownWindowShowing);
    return true;
  }

  auto* actor_service =
      actor::ActorKeyedServiceFactory::GetActorKeyedService(profile);
  if (actor_service && actor_service->IsActiveOnTab(*tab_interface)) {
    recorder->set_nudge_decision(NudgeDecision::kNudgeNotShownActorActiveOnTab);
    return true;
  }

#if !BUILDFLAG(IS_ANDROID)
  auto* controller = contextual_tasks::ContextualTasksPanelController::From(
      browser_window_interface);
  if (controller && controller->IsPanelOpenForContextualTask()) {
    recorder->set_nudge_decision(
        NudgeDecision::kNudgeNotShownContextualTasksSidePanelForTabShowing);
    return true;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  return false;
}

void ContextualCueingHelper::OnCueingDecision(
    base::WeakPtr<content::Page> page,
    std::unique_ptr<ScopedNudgeDecisionRecorder> decision_recorder,
    base::TimeTicks document_available_time,
    base::expected<CueingResult, NudgeDecision> decision_result) {
  CHECK_EQ(NudgeDecision::kUnknown, decision_recorder->nudge_decision());
  const bool demand_driven =
      base::FeatureList::IsEnabled(kContextualCueingDemandDrivenPageContent);
  if (demand_driven) {
    if (page && ContextualCueingPageData::GetForPage(*page)) {
      ContextualCueingPageData::DeleteForPage(*page);
    }
  } else if (ContextualCueingPageData::GetForPage(
                 web_contents()->GetPrimaryPage())) {
    ContextualCueingPageData::DeleteForPage(web_contents()->GetPrimaryPage());
  }

  if (!decision_result.has_value()) {
    decision_recorder->set_nudge_decision(decision_result.error());
    return;
  }

  if (demand_driven && (!page || !page->IsPrimary())) {
    decision_recorder->set_nudge_decision(
        NudgeDecision::kNudgeDecisionInterrupted);
    return;
  }

  if (IsBrowserBlockingNudges(decision_recorder.get())) {
    return;
  }

  const GURL& url = web_contents()->GetLastCommittedURL();
  NudgeDecision can_show_decision =
      contextual_cueing_service_->CanShowNudge(url);
  decision_recorder->set_nudge_decision(can_show_decision);

  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  bool is_pdf_candidate =
      web_contents()->GetContentsMimeType() == pdf::kPDFMimeType &&
      glic::GlicEnabling::IsAutoOpenForPdfEnabled(profile);

  if (decision_result->auto_open_eligible &&
      base::FeatureList::IsEnabled(kEnableAutoOpenGlicSidePanel)) {
    if (can_show_decision == NudgeDecision::kSuccess || is_pdf_candidate) {
      if (AutoOpenGlicSidePanel(*decision_result, decision_recorder.get(),
                                is_pdf_candidate) !=
          AutoOpenResult::kFallbackToNudge) {
        return;
      }
    }
  }

  if (base::FeatureList::IsEnabled(::contextual_cueing::kContextualCueingV2)) {
    decision_recorder->set_nudge_decision(
        NudgeDecision::kNudgeNotShownContextualCueingV2);
    return;
  }

  if (can_show_decision != NudgeDecision::kSuccess) {
    return;
  }

  auto* glic_nudge_controller = GetGlicNudgeController();
  if (!glic_nudge_controller) {
    return;
  }

  glic_nudge_controller->UpdateNudgeLabel(
      web_contents(), decision_result->cue_label,
      decision_result->prompt_suggestion.empty()
          ? std::nullopt
          : std::make_optional(decision_result->prompt_suggestion),
      /*activity=*/std::nullopt,
      base::BindRepeating(&ContextualCueingService::OnNudgeActivity,
                          contextual_cueing_service_->GetWeakPtr(),
                          web_contents()->GetWeakPtr(), document_available_time,
                          decision_result->is_dynamic));
}

ContextualCueingHelper::AutoOpenResult
ContextualCueingHelper::AutoOpenGlicSidePanel(
    const CueingResult& decision_result,
    ScopedNudgeDecisionRecorder* decision_recorder,
    bool is_pdf_candidate) {
  auto* tab_interface = tabs::TabInterface::GetFromContents(web_contents());
  auto* bwi =
      tab_interface ? tab_interface->GetBrowserWindowInterface() : nullptr;
  auto* side_panel_ui = bwi ? SidePanelUI::From(bwi) : nullptr;

  if (side_panel_ui && side_panel_ui->IsSidePanelShowing()) {
    return RecordAutoOpenResult(
        GlicAutoOpenResult::kPreventedFromExistingSidePanelOpen);
  }
  if (tab_interface && tab_interface->IsSplit()) {
    return RecordAutoOpenResult(GlicAutoOpenResult::kPreventedFromSplitView);
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  bool vertical_tabs_enabled = false;
#if !BUILDFLAG(IS_ANDROID)
  vertical_tabs_enabled =
      profile->GetPrefs()->GetBoolean(::prefs::kVerticalTabsEnabled);
#endif

  if (vertical_tabs_enabled) {
    return RecordAutoOpenResult(GlicAutoOpenResult::kPreventedFromVerticalTabs);
  }

#if !BUILDFLAG(IS_ANDROID)
  if (!glic::GlicButtonInterface::IsVisible(bwi)) {
    return RecordAutoOpenResult(
        GlicAutoOpenResult::kPreventedFromButtonNotVisible);
  }
#endif

  if (is_pdf_candidate) {
    // Prevention reasons for auto-opening on pdfs
    if (web_contents()->GetContainerBounds().width() <
        kMinWindowWidthForPdfAutoOpen.Get()) {
      return RecordAutoOpenResult(
          GlicAutoOpenResult::kPreventedFromWindowTooNarrow);
    }
    if (decision_result.pdf_page_count.value_or(0) <
        static_cast<size_t>(glic::kMinPageCountForPdfAutoOpen.Get())) {
      return RecordAutoOpenResult(
          GlicAutoOpenResult::kPreventedFromPdfPageCountBelowThreshold);
    }
  }

  // Handle side panel auto-open case: bypass nudge and open panel directly.
  // If auto-open fails or is disabled, falls through to standard nudge.
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  if (glic_service && tab_interface) {
    // Check if enough time has passed since last prompt submission.
    auto* glic_instance = glic_service->GetInstanceForTab(tab_interface);
    if (glic_instance && glic_instance->GetTimeSinceLastPromptSubmission() <
                             glic::GetGlicProviderSpec(profile)
                                 .GetPdfAutoOpenFeatureParams()
                                 .cooldown) {
      return RecordAutoOpenResult(GlicAutoOpenResult::kPreventedFromCooldown);
    }

    glic::mojom::InvocationSource invocation_source =
        glic::mojom::InvocationSource::kAutoOpenedByContextualCue;
    if (is_pdf_candidate) {
      invocation_source = glic::mojom::InvocationSource::kAutoOpenedForPdf;
    }

    glic::GlicInvokeOptions options(glic::Target(*tab_interface),
                                    invocation_source);
    options.fre_override = glic::mojom::FreOverride::kTrustFirstInline;
    if (!decision_result.prompt_suggestion.empty()) {
      options.prompts.push_back(decision_result.prompt_suggestion);
    }
    options.target.conversation = glic::NewConversation();
    glic_service->Invoke(std::move(options));
    return RecordAutoOpenResult(GlicAutoOpenResult::kSuccess);
  }

  // Fall through to nudge if side panel open fails.
  return RecordAutoOpenResult(GlicAutoOpenResult::kFailedUnknown);
}

// static
std::unique_ptr<ContextualCueingHelper> ContextualCueingHelper::MaybeCreate(
    tabs::TabInterface* tab) {
  Profile* profile = GetProfile(tab->GetContents());
  if (!IsContextualCueingEnabled(profile) &&
      !IsZeroStateSuggestionsEnabled(profile)) {
    return nullptr;
  }

  if (!glic::GlicEnabling::IsProfileEligible(profile)) {
    return nullptr;
  }

  auto* optimization_guide_keyed_service =
      OptimizationGuideKeyedServiceFactory::GetForProfile(profile);
  if (!optimization_guide_keyed_service) {
    return nullptr;
  }

  auto* contextual_cueing_service =
      ContextualCueingServiceFactory::GetForProfile(profile);
  if (!contextual_cueing_service) {
    return nullptr;
  }

  return base::WrapUnique(new ContextualCueingHelper(
      tab, optimization_guide_keyed_service, contextual_cueing_service));
}

// static
ContextualCueingHelper* ContextualCueingHelper::From(tabs::TabInterface* tab) {
  return Get(tab->GetUnownedUserDataHost());
}

}  // namespace glic
