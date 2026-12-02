// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/suggestions/contextual_cueing_service.h"

#include <algorithm>
#include <cmath>
#include <variant>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_enums.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_features.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_page_data.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_prefs.h"
#include "chrome/browser/glic/suggestions/recent_pages_collector.h"
#include "chrome/browser/glic/suggestions/recent_pages_eligibility.h"
#include "chrome/browser/glic/suggestions/zero_state_suggestions_page_data.h"
#include "chrome/browser/glic/suggestions/zero_state_suggestions_request.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/predictors/loading_predictor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/search.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "components/optimization_guide/core/model_execution/remote_model_execution_common.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/page_content_annotations/core/page_content_extraction_types.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "net/base/network_anonymization_key.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/cpp/constants.h"
#include "url/gurl.h"

namespace glic {
namespace {

void LogNudgeInteractionHistogram(NudgeInteraction interaction,
                                  bool is_dynamic) {
  base::UmaHistogramEnumeration("ContextualCueing.NudgeInteraction",
                                interaction);
  std::string cue_type = is_dynamic ? "Dynamic" : "Static";
  base::UmaHistogramEnumeration("ContextualCueing.NudgeInteraction." + cue_type,
                                interaction);
}

void LogNudgeInteractionUKM(ukm::SourceId source_id,
                            NudgeInteraction interaction,
                            bool is_dynamic,
                            base::TimeTicks document_available_time,
                            base::TimeTicks nudge_shown_time) {
  auto* ukm_recorder = ukm::UkmRecorder::Get();
  ukm::builders::ContextualCueing_NudgeInteraction(source_id)
      .SetNudgeInteraction(static_cast<int64_t>(interaction))
      .SetNudgeIsDynamic(is_dynamic)
      .SetNudgeShownDuration(ukm::GetExponentialBucketMinForUserTiming(
          (base::TimeTicks::Now() - nudge_shown_time).InMilliseconds()))
      .SetNudgeLatencyAfterPageLoad(
          (nudge_shown_time - document_available_time).InMilliseconds())
      .Record(ukm_recorder->Get());
}

bool IsGlicTabContextEnabled(PrefService* pref_service) {
  if (base::FeatureList::IsEnabled(features::kGlicDefaultTabContextSetting)) {
    return true;
  }
  return pref_service->GetBoolean(glic::prefs::kGlicTabContextEnabled);
}

void OnSuggestionsReceived(bool is_fre,
                           base::TimeTicks fetch_begin_time,
                           GlicSuggestionsCallback callback,
                           std::vector<std::string> suggestions) {
  base::TimeDelta suggestion_latency =
      base::TimeTicks::Now() - fetch_begin_time;
  std::string result_type =
      suggestions.empty() ? "EmptySuggestions" : "ValidSuggestions";
  std::string engagement_type = is_fre ? "FRE" : "Reengagement";
  // Continue logging the original histogram.
  base::UmaHistogramTimes(
      "ContextualCueing.GlicSuggestions.SuggestionsFetchLatency." + result_type,
      suggestion_latency);
  // Add another split by engagement type.
  base::UmaHistogramTimes(
      "ContextualCueing.GlicSuggestions.SuggestionsFetchLatency." +
          result_type + "." + engagement_type,
      suggestion_latency);

  std::move(callback).Run(suggestions);
}

base::ListValue ConvertSupportedToolsToPrefValue(
    const std::vector<std::string>& supported_tools) {
  base::ListValue pref_tools;
  for (const auto& tool : supported_tools) {
    pref_tools.Append(tool);
  }
  return pref_tools;
}

std::vector<std::string> GetSupportedToolsFromPref(
    const base::ListValue& pref_value) {
  std::vector<std::string> supported_tools;
  for (const base::Value& value : pref_value) {
    supported_tools.push_back(value.GetString());
  }
  return supported_tools;
}

// Populates the tools to be sent in the request for zero state suggestions.
// Will cache tools from request if present. Otherwise, gets the tools cached
// from pref.
void PopulateSupportedToolsForRequest(
    const std::optional<std::vector<std::string>>& tools_from_request,
    PrefService* pref_service,
    optimization_guide::proto::ZeroStateSuggestionsRequest* out_request) {
  std::vector<std::string> req_supported_tools;
  if (tools_from_request) {
    req_supported_tools = *tools_from_request;
    pref_service->SetList(
        contextual_cueing::prefs::kZeroStateSuggestionsSupportedTools,
        ConvertSupportedToolsToPrefValue(*tools_from_request));
  } else {
    req_supported_tools = GetSupportedToolsFromPref(pref_service->GetList(
        contextual_cueing::prefs::kZeroStateSuggestionsSupportedTools));
  }
  *out_request->mutable_supported_tools() = {req_supported_tools.begin(),
                                             req_supported_tools.end()};
}

// Returns true if recently visited pages can be used for suggestions for the
// profile of `web_contents`. Logs the result for `web_contents`'s URL.
bool CanUseRecentPages(content::WebContents& web_contents,
                       OptimizationGuideLogger* logger) {
  if (!base::FeatureList::IsEnabled(kGlicBrowsingHistoryZeroStateSuggestions)) {
    return false;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents.GetBrowserContext());
  if (profile->IsOffTheRecord()) {
    return false;
  }
  const RecentPagesIneligibilityReason reason =
      GetRecentPagesEligibility(profile);
  // Justification: ContextualCueing.* histogram; GlicMetricReporter only
  // records Glic.* histograms.
  base::UmaHistogramEnumeration(
      "ContextualCueing.GlicSuggestions.RecentPages.Eligibility", reason);
  if (reason != RecentPagesIneligibilityReason::kNone) {
    OPTIMIZATION_GUIDE_LOG(
        optimization_guide_common::mojom::LogSource::MODEL_EXECUTION, logger,
        base::StringPrintf("ContextualCueingService: %s ineligible for recent "
                           "pages suggestions with reason: %s.",
                           web_contents.GetLastCommittedURL().spec(),
                           GetName(reason)));
    return false;
  }
  OPTIMIZATION_GUIDE_LOG(
      optimization_guide_common::mojom::LogSource::MODEL_EXECUTION, logger,
      base::StringPrintf(
          "ContextualCueingService: %s eligible for recent pages suggestions.",
          web_contents.GetLastCommittedURL().spec()));
  return true;
}

}  // namespace

bool IsNewTabPage(const GURL& url) {
  return (url.SchemeIs(content::kChromeUIScheme) &&
          url.host() == chrome::kChromeUINewTabHost) ||
         search::IsNTPURL(url);
}

ContextualCueingService::ContextualCueingService(
    bool zero_state_suggestions_enabled,
    page_content_annotations::PageContentExtractionService*
        page_content_extraction_service,
    OptimizationGuideKeyedService* optimization_guide_keyed_service,
    predictors::LoadingPredictor* loading_predictor,
    PrefService* pref_service,
    TemplateURLService* template_url_service)
    : recent_nudge_tracker_(kNudgeCapCount.Get(), kNudgeCapTime.Get()),
      recent_visited_origins_(kVisitedDomainsLimit.Get()),
      zero_state_suggestions_enabled_(zero_state_suggestions_enabled),
      page_content_extraction_service_(page_content_extraction_service),
      optimization_guide_keyed_service_(optimization_guide_keyed_service),
      loading_predictor_(loading_predictor),
      pref_service_(pref_service),
      template_url_service_(template_url_service),
      mes_url_(optimization_guide::GetModelExecutionServiceBaseURL()) {
  if (optimization_guide_keyed_service_ && zero_state_suggestions_enabled_) {
    optimization_guide_keyed_service_->RegisterOptimizationTypes(
        {optimization_guide::proto::GLIC_ZERO_STATE_SUGGESTIONS});
  }

  if (kEnablePageContentExtraction.Get() && page_content_extraction_service_ &&
      !base::FeatureList::IsEnabled(kContextualCueingDemandDrivenPageContent)) {
    page_content_extraction_observation_.Observe(
        page_content_extraction_service_);
  }
}

ContextualCueingService::~ContextualCueingService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void ContextualCueingService::ReportPageLoad() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (remaining_quiet_loads_) {
    remaining_quiet_loads_--;
  }
}

void ContextualCueingService::CueingNudgeShown(const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  recent_nudge_tracker_.CueingNudgeShown();
  shown_backoff_end_time_ =
      base::TimeTicks::Now() + kMinTimeBetweenNudges.Get();

  if (kMinPageCountBetweenNudges.Get()) {
    // Let the cue logic be performed the next page after quiet count pages.
    remaining_quiet_loads_ = kMinPageCountBetweenNudges.Get() + 1;
  }

  auto origin = url::Origin::Create(url);
  auto iter = recent_visited_origins_.Get(origin);
  if (iter == recent_visited_origins_.end()) {
    iter = recent_visited_origins_.Put(
        origin,
        ::contextual_cueing::NudgeCapTracker(kNudgeCapCountPerDomain.Get(),
                                             kNudgeCapTimePerDomain.Get()));
  }
  iter->second.CueingNudgeShown();
}

void ContextualCueingService::CueingNudgeDismissed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  base::TimeDelta backoff_duration =
      kBackoffTime.Get() * pow(kBackoffMultiplierBase.Get(), dismiss_count_);

  dismiss_backoff_end_time_ = base::TimeTicks::Now() + backoff_duration;
  ++dismiss_count_;
}

void ContextualCueingService::CueingNudgeClicked() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  dismiss_count_ = 0;
}

NudgeDecision ContextualCueingService::CanShowNudge(const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (remaining_quiet_loads_ > 0) {
    return NudgeDecision::kNotEnoughPageLoadsSinceLastNudge;
  }
  if (shown_backoff_end_time_ &&
      base::TimeTicks::Now() < shown_backoff_end_time_) {
    return NudgeDecision::kNotEnoughTimeSinceLastNudgeShown;
  }
  if (IsNudgeBlockedByBackoffRule()) {
    return NudgeDecision::kNotEnoughTimeSinceLastNudgeDismissed;
  }
  if (!recent_nudge_tracker_.CanShowNudge()) {
    return NudgeDecision::kTooManyNudgesShownToTheUser;
  }
  auto iter = recent_visited_origins_.Peek(url::Origin::Create(url));
  if (iter != recent_visited_origins_.end() && !iter->second.CanShowNudge()) {
    return NudgeDecision::kTooManyNudgesShownToTheUserForDomain;
  }
  return NudgeDecision::kSuccess;
}

bool ContextualCueingService::IsNudgeBlockedByBackoffRule() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return dismiss_backoff_end_time_ &&
         (base::TimeTicks::Now() < dismiss_backoff_end_time_);
}

bool ContextualCueingService::IsPageTypeEligibleForContextualSuggestions(
    const GURL& url) const {
  if (IsContextHubTopicUrl(url)) {
    return true;
  }

  // Non-HTTP/HTTPS pages are not eligible.
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }

  // Search results pages are not eligible.
  if (!kAllowContextualSuggestionsForSearchResultsPages.Get() &&
      (template_url_service_ &&
       template_url_service_->ExtractSearchMetadata(url))) {
    return false;
  }

  return true;
}

void ContextualCueingService::OnNudgeActivity(
    base::WeakPtr<content::WebContents> web_contents,
    base::TimeTicks document_available_time,
    bool is_dynamic,
    glic::GlicNudgeActivity activity) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::optional<base::TimeTicks> nudge_time =
      recent_nudge_tracker_.GetMostRecentNudgeTime();
  NudgeInteraction interaction;
  bool log_ukm = false;
  switch (activity) {
    case glic::GlicNudgeActivity::kNudgeShown:
      interaction = NudgeInteraction::kShown;
      CueingNudgeShown(web_contents ? web_contents->GetLastCommittedURL()
                                    : GURL());
      break;
    case glic::GlicNudgeActivity::kNudgeClicked:
      CueingNudgeClicked();
      interaction = NudgeInteraction::kClicked;
      log_ukm = true;
      break;
    case glic::GlicNudgeActivity::kNudgeDismissed:
      interaction = NudgeInteraction::kDismissed;
      CueingNudgeDismissed();
      log_ukm = true;
      break;
    case glic::GlicNudgeActivity::kNudgeNotShownWebContents:
      interaction = NudgeInteraction::kNudgeNotShownWebContents;
      break;
    case glic::GlicNudgeActivity::kNudgeNotShownWindowCallToActionUI:
      interaction = NudgeInteraction::kNudgeNotShownWindowCallToActionUI;
      break;
    case glic::GlicNudgeActivity::kNudgeIgnoredActiveTabChanged:
      interaction = NudgeInteraction::kIgnoredTabChange;
      // The ActiveTabChanged activity is called very aggresivly and there may
      // not be an actively shown nudge. We should only log this as an action if
      // there is a shown nudge is dismissed
      if (!nudge_time) {
        return;
      }
      log_ukm = true;
      break;
    case glic::GlicNudgeActivity::kNudgeIgnoredNavigation:
      interaction = NudgeInteraction::kIgnoredNavigation;
      log_ukm = true;
      break;
    case glic::GlicNudgeActivity::kNudgeIgnoredOpenedContextualTasksSidePanel:
      interaction = NudgeInteraction::kIgnoredOpenedContextualTasksSidePanel;
      log_ukm = true;
      break;
    case glic::GlicNudgeActivity::kNudgeIgnoredOmniboxContextMenuInteraction:
      interaction = NudgeInteraction::kIgnoredOmniboxContextMenuInteraction;
      log_ukm = true;
      break;
  }
  LogNudgeInteractionHistogram(interaction, is_dynamic);
  // As this function is called multiple times per nudge only some of the
  // activities result in a UKM call.
  if (log_ukm && web_contents) {
    CHECK(nudge_time);
    LogNudgeInteractionUKM(
        web_contents->GetPrimaryMainFrame()->GetPageUkmSourceId(), interaction,
        is_dynamic, document_available_time, *nudge_time);
  }
}

void ContextualCueingService::PrepareToFetchContextualGlicZeroStateSuggestions(
    content::WebContents* web_contents) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!zero_state_suggestions_enabled_) {
    return;
  }

  if (!optimization_guide_keyed_service_) {
    return;
  }

  if (!IsPageTypeEligibleForContextualSuggestions(
          web_contents->GetLastCommittedURL())) {
    return;
  }

  if (!IsGlicTabContextEnabled(pref_service_)) {
    return;
  }

  // This call preflights grabbing the page content.
  ZeroStateSuggestionsPageData::CreateForPage(web_contents->GetPrimaryPage());

  if (loading_predictor_) {
    const net::NetworkAnonymizationKey anonymization_key =
        net::NetworkAnonymizationKey::CreateSameSite(
            net::SchemefulSite(mes_url_));
    const bool allow_credentials = !base::FeatureList::IsEnabled(
        kGlicZeroStateSuggestionsPreconnectWithoutCredentials);
    loading_predictor_->PreconnectURLIfAllowed(
        mes_url_, allow_credentials, anonymization_key,
        network::GetNoOpNetworkRestrictionsId());
  }
}

std::unique_ptr<ZeroStateSuggestionsRequest>
ContextualCueingService::MakeZeroStateSuggestionsRequest(
    const std::vector<raw_ptr<content::WebContents>>& web_contents_list,
    bool is_fre,
    std::optional<std::vector<std::string>> supported_tools,
    const content::WebContents* focused_tab,
    RecentPagesCollector* recent_pages_collector) {
  // Construct base request proto.
  optimization_guide::proto::ZeroStateSuggestionsRequest request_proto;
  request_proto.set_is_fre(is_fre);
  if (g_browser_process) {
    request_proto.set_locale(g_browser_process->GetApplicationLocale());
  }
  request_proto.set_chrome_platform(optimization_guide::GetChromePlatform());
  PopulateSupportedToolsForRequest(supported_tools, pref_service_,
                                   &request_proto);
  // Instantiate the one-of to indicate the request type.
  if (focused_tab && web_contents_list.size() == 1) {
    request_proto.mutable_page_context();
  } else {
    request_proto.mutable_page_context_list();
  }

  return std::make_unique<ZeroStateSuggestionsRequest>(
      optimization_guide_keyed_service_, request_proto, web_contents_list,
      focused_tab, recent_pages_collector);
}

void ContextualCueingService::GetZeroStateSuggestionsFromRecentPages(
    content::WebContents& web_contents,
    bool is_fre,
    std::optional<std::vector<std::string>> supported_tools,
    GlicSuggestionsCallback callback) {
  if (!recent_pages_collector_) {
    recent_pages_collector_ = std::make_unique<RecentPagesCollector>(
        Profile::FromBrowserContext(web_contents.GetBrowserContext()));
  }
  pinned_tabs_zero_state_suggestions_request_ = MakeZeroStateSuggestionsRequest(
      /*web_contents_list=*/{}, is_fre, supported_tools,
      /*focused_tab=*/&web_contents, recent_pages_collector_.get());
  pinned_tabs_zero_state_suggestions_request_->AddCallback(base::BindOnce(
      &ContextualCueingService::OnPinnedTabsSuggestionsReceived,
      weak_ptr_factory_.GetWeakPtr(), is_fre, base::TimeTicks::Now(),
      pinned_tabs_zero_state_suggestions_request_->AsWeakPtr(),
      std::move(callback)));
}

void ContextualCueingService::
    GetContextualGlicZeroStateSuggestionsForFocusedTab(
        content::WebContents* web_contents,
        bool is_fre,
        std::optional<std::vector<std::string>> supported_tools,
        GlicSuggestionsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!zero_state_suggestions_enabled_) {
    std::move(callback).Run({});
    return;
  }

  if (!optimization_guide_keyed_service_) {
    std::move(callback).Run({});
    return;
  }

  // The New Tab Page has no page context of its own, so base its suggestions
  // on recently visited pages instead.
  if (IsNewTabPage(web_contents->GetLastCommittedURL()) &&
      CanUseRecentPages(
          *web_contents,
          optimization_guide_keyed_service_->GetOptimizationGuideLogger())) {
    GetZeroStateSuggestionsFromRecentPages(
        *web_contents, is_fre, supported_tools, std::move(callback));
    return;
  }

  bool page_type_eligible = IsPageTypeEligibleForContextualSuggestions(
      web_contents->GetLastCommittedURL());
  base::UmaHistogramBoolean(
      "ContextualCueing.GlicSuggestions.FocusedTabEligibleForSuggestions",
      page_type_eligible);
  if (!page_type_eligible) {
    std::move(callback).Run({});
    return;
  }

  if (!IsGlicTabContextEnabled(pref_service_)) {
    std::move(callback).Run({});
    return;
  }

  // Add callback to new request or existing one if already have one for
  // the page associated with `web_contents`.
  auto* zss_data = ZeroStateSuggestionsPageData::GetOrCreateForPage(
      web_contents->GetPrimaryPage());
  auto* zss_request_ptr = zss_data->focused_tab_request();
  if (!zss_request_ptr) {
    auto zss_request = MakeZeroStateSuggestionsRequest(
        {web_contents}, is_fre, supported_tools, web_contents,
        /*recent_pages_collector=*/nullptr);
    zss_request_ptr = zss_request.get();
    zss_data->set_focused_tab_request(std::move(zss_request));
  }
  zss_request_ptr->AddCallback(base::BindOnce(&OnSuggestionsReceived, is_fre,
                                              base::TimeTicks::Now(),
                                              std::move(callback)));
}

std::optional<std::vector<raw_ptr<content::WebContents>>>
ContextualCueingService::GetOutstandingPinnedTabsContents() {
  if (!pinned_tabs_zero_state_suggestions_request_) {
    return std::nullopt;
  }
  return pinned_tabs_zero_state_suggestions_request_->GetRequestedTabs();
}

bool ContextualCueingService::
    GetContextualGlicZeroStateSuggestionsForPinnedTabs(
        std::vector<raw_ptr<content::WebContents>> pinned_web_contents,
        bool is_fre,
        std::optional<std::vector<std::string>> supported_tools,
        const content::WebContents* focused_tab,
        GlicSuggestionsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!zero_state_suggestions_enabled_) {
    std::move(callback).Run({});
    return false;
  }

  if (!optimization_guide_keyed_service_) {
    std::move(callback).Run({});
    return false;
  }

  // Remember the active New Tab Page before it is removed below for having no
  // page context, so that it can fall back to recently visited pages.
  auto it = std::ranges::find_if(
      pinned_web_contents, [](content::WebContents* web_contents) {
        if (!IsNewTabPage(web_contents->GetLastCommittedURL())) {
          return false;
        }
        tabs::TabInterface* tab =
            tabs::TabInterface::MaybeGetFromContents(web_contents);
        return tab && tab->IsActivated();
      });
  content::WebContents* new_tab_page =
      it != pinned_web_contents.end() ? it->get() : nullptr;

  // Remove all ineligible pages from list.
  std::erase_if(pinned_web_contents, [&](content::WebContents* web_contents) {
    return !IsPageTypeEligibleForContextualSuggestions(
        web_contents->GetLastCommittedURL());
  });
  base::UmaHistogramBoolean(
      "ContextualCueing.GlicSuggestions.PinnedTabsEligibleForSuggestions",
      !pinned_web_contents.empty());
  if (pinned_web_contents.empty()) {
    if (new_tab_page &&
        CanUseRecentPages(
            *new_tab_page,
            optimization_guide_keyed_service_->GetOptimizationGuideLogger())) {
      GetZeroStateSuggestionsFromRecentPages(
          *new_tab_page, is_fre, supported_tools, std::move(callback));
      return true;
    }
    std::move(callback).Run({});
    return false;
  }

  // Initiate request for suggestions for pinned tabs.
  pinned_tabs_zero_state_suggestions_request_ = MakeZeroStateSuggestionsRequest(
      pinned_web_contents, is_fre, supported_tools, focused_tab,
      /*recent_pages_collector=*/nullptr);
  pinned_tabs_zero_state_suggestions_request_->AddCallback(base::BindOnce(
      &ContextualCueingService::OnPinnedTabsSuggestionsReceived,
      weak_ptr_factory_.GetWeakPtr(), is_fre, base::TimeTicks::Now(),
      pinned_tabs_zero_state_suggestions_request_->AsWeakPtr(),
      std::move(callback)));
  return true;
}

void ContextualCueingService::OnPinnedTabsSuggestionsReceived(
    bool is_fre,
    base::TimeTicks fetch_begin_time,
    base::WeakPtr<ZeroStateSuggestionsRequest> pinned_tabs_request,
    GlicSuggestionsCallback callback,
    std::vector<std::string> suggestions) {
  OnSuggestionsReceived(is_fre, fetch_begin_time, std::move(callback),
                        std::move(suggestions));

  // Only destroy the outstanding pinned tabs request if it is the same.
  if (pinned_tabs_request &&
      pinned_tabs_request.get() ==
          pinned_tabs_zero_state_suggestions_request_.get()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostNonNestableTask(
        FROM_HERE,
        base::BindOnce(&ZeroStateSuggestionsRequest::Destroy,
                       std::move(pinned_tabs_zero_state_suggestions_request_)));
  }
}

void ContextualCueingService::OnPageContentExtracted(
    content::Page& page,
    page_content_annotations::PageContent page_content) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  page_content_annotations::RefCountedAnnotatedPageContentPtr
      annotated_page_content_ptr =
          page_content_annotations::GetAnnotatedPageContentPtrFromPageContent(
              page_content);
  if (!annotated_page_content_ptr) {
    return;
  }

  auto* cueing_page_data = ContextualCueingPageData::GetForPage(page);
  if (!cueing_page_data) {
    return;
  }
  cueing_page_data->OnPageContentExtracted(annotated_page_content_ptr->data);
}

void ContextualCueingService::RequestPageContentForPage(
    content::Page& page,
    base::OnceCallback<
        void(scoped_refptr<
             const page_content_annotations::RefCountedAnnotatedPageContent>)>
        callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!kEnablePageContentExtraction.Get() ||
      !page_content_extraction_service_) {
    std::move(callback).Run(nullptr);
    return;
  }
  page_content_extraction_service_
      ->GetExtractedPageContentAndEligibilityForPageAsync(
          page,
          base::BindOnce(
              [](std::optional<
                  page_content_annotations::ExtractedPageContentResult> result)
                  -> scoped_refptr<const page_content_annotations::
                                       RefCountedAnnotatedPageContent> {
                return result ? std::move(result->page_content) : nullptr;
              })
              .Then(std::move(callback)),
          /*trigger_if_not_cached=*/true);
}

}  // namespace glic
