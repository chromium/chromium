// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/prerender/prerender_manager.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/system/sys_info.h"
#include "build/build_config.h"
#include "chrome/browser/after_startup_task_utils.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/headless/headless_mode_util.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/preloading/chrome_preloading.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/field_trial_settings.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service_factory.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "chrome/browser/preloading/prerender/prerender_utils.h"
#include "chrome/browser/preloading/prerender/search_preload_progress_service.h"
#include "chrome/browser/preloading/prerender/search_preload_progress_service_factory.h"
#include "chrome/browser/preloading/search_preload/search_preload_pipeline_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "components/page_load_metrics/google/browser/google_url_util.h"
#include "components/page_load_metrics/google/browser/search_preload_process_data.h"
#include "components/page_load_metrics/google/browser/search_prewarm_outcome.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/preload_pipeline_info.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/preloading_data.h"
#include "content/public/browser/prerender_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/replaced_navigation_entry_data.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/common/content_features.h"
#include "net/base/url_util.h"
#include "net/http/http_response_headers.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/components/kiosk/kiosk_utils.h"
#endif

namespace internal {
const char kHistogramPrerenderPredictionStatusDefaultSearchEngine[] =
    "Prerender.Experimental.PredictionStatus.DefaultSearchEngine";
const char kHistogramPrerenderPredictionStatusDirectUrlInput[] =
    "Prerender.Experimental.PredictionStatus.DirectUrlInput";
const char kHistogramSearchPrewarmOutcome[] =
    "PageLoad.Clients.GoogleSearch.PrewarmOutcome";
}  // namespace internal

namespace {

using content::PreloadingTriggeringOutcome;

const char kHistogramPrerenderPrewarmDecision[] =
    "Prerender.Experimental.PrewarmDecision";

void MarkPreloadingAttemptAsDuplicate(
    content::PreloadingAttempt* preloading_attempt) {
  CHECK(!preloading_attempt->ShouldHoldback());
  preloading_attempt->SetTriggeringOutcome(
      PreloadingTriggeringOutcome::kDuplicate);
}

content::PreloadingFailureReason ToPreloadingFailureReason(
    PrerenderPredictionStatus status) {
  return static_cast<content::PreloadingFailureReason>(
      static_cast<int>(status) +
      static_cast<int>(content::PreloadingFailureReason::
                           kPreloadingFailureReasonContentEnd));
}

}  // namespace

class PrerenderManager::SearchPrerenderTask {
 public:
  SearchPrerenderTask(
      const GURL& canonical_search_url,
      std::unique_ptr<content::PrerenderHandle> search_prerender_handle)
      : search_prerender_handle_(std::move(search_prerender_handle)),
        prerendered_canonical_search_url_(canonical_search_url) {}

  ~SearchPrerenderTask() {
    // Record whether or not the prediction is correct when prerendering for
    // search suggestion was started. The value `kNotStarted` is recorded in
    // AutocompleteControllerAndroid::OnSuggestionSelected() or
    // ChromeOmniboxClient::OnURLOpenedFromOmnibox() if there is no started
    // prerender.
    CHECK_NE(prediction_status_, PrerenderPredictionStatus::kNotStarted);
    SetFailureReason(prediction_status_);
    base::UmaHistogramEnumeration(
        internal::kHistogramPrerenderPredictionStatusDefaultSearchEngine,
        prediction_status_);
  }

  void SetFailureReason(PrerenderPredictionStatus status) {
    if (!search_prerender_handle_) {
      return;
    }
    switch (status) {
      case PrerenderPredictionStatus::kNotStarted:
      case PrerenderPredictionStatus::kCancelled:
        search_prerender_handle_->SetPreloadingAttemptFailureReason(
            ToPreloadingFailureReason(status));
        return;
      case PrerenderPredictionStatus::kUnused:
      case PrerenderPredictionStatus::kHitFinished:
        // Only set failure reasons for failing cases. kUnused and kHitFinished
        // are not considered prerender failures.
        return;
    }
  }

  // Not copyable or movable.
  SearchPrerenderTask(const SearchPrerenderTask&) = delete;
  SearchPrerenderTask& operator=(const SearchPrerenderTask&) = delete;

  const GURL& prerendered_canonical_search_url() const {
    return prerendered_canonical_search_url_;
  }

  void OnActivated(content::WebContents& web_contents) const {
    if (!search_prerender_handle_) {
      return;
    }
    content::NavigationController& controller = web_contents.GetController();
    content::NavigationEntry* entry = controller.GetVisibleEntry();
    if (!entry) {
      return;
    }
    SearchPrefetchService* search_prefetch_service =
        SearchPrefetchServiceFactory::GetForProfile(
            Profile::FromBrowserContext(web_contents.GetBrowserContext()));
    if (!search_prefetch_service) {
      return;
    }

    search_prefetch_service->OnPrerenderedRequestUsed(
        prerendered_canonical_search_url_, web_contents.GetLastCommittedURL());
  }

  void set_prediction_status(PrerenderPredictionStatus prediction_status) {
    // If the final status was set, do nothing because the status has been
    // finalized.
    if (prediction_status_ != PrerenderPredictionStatus::kUnused) {
      return;
    }
    CHECK_NE(prediction_status, PrerenderPredictionStatus::kUnused);
    prediction_status_ = prediction_status;
  }

 private:
  std::unique_ptr<content::PrerenderHandle> search_prerender_handle_;

  // A task is associated with a prediction, this tracks the correctness of the
  // prediction.
  PrerenderPredictionStatus prediction_status_ =
      PrerenderPredictionStatus::kUnused;

  // Stores the search term that `search_prerender_handle_` is prerendering.
  const GURL prerendered_canonical_search_url_;
};

class PrerenderManager::SearchPrewarmTask
    : public content::PrerenderHandle::Observer {
 public:
  SearchPrewarmTask(
      base::WeakPtr<SearchPreloadProgressService> progress_service,
      std::unique_ptr<content::PrerenderHandle> search_prewarm_handle)
      : progress_service_(std::move(progress_service)),
        search_prewarm_handle_(std::move(search_prewarm_handle)) {
    CHECK(search_prewarm_handle_);
    if (search_prewarm_handle_->IsValid() &&
        search_prewarm_handle_->IsWaitingForResponseHeaders()) {
      is_search_prewarm_ongoing_ = true;
      search_prewarm_handle_->AddObserver(this);
      if (progress_service_) {
        progress_service_->OnSearchPrewarmStarted(
            search_prewarm_handle_->GetPrerenderHostId());
      }
    } else {
      RecordOutcome(
          page_load_metrics::SearchPrewarmOutcome::kFailedBeforeReady);
    }
  }

  SearchPrewarmTask(const SearchPrewarmTask&) = delete;
  SearchPrewarmTask& operator=(const SearchPrewarmTask&) = delete;

  ~SearchPrewarmTask() override {
    if (is_search_prewarm_ongoing_) {
      // NotifySearchPrewarmFinished will remove the observer.
      NotifySearchPrewarmFinished(
          content::PrerenderLifecycleStatus::kCancelled);
    }
    if (!outcome_.has_value()) {
      RecordOutcome(page_load_metrics::SearchPrewarmOutcome::kUnused);
    }
  }

  bool IsValid() const {
    return search_prewarm_handle_ && search_prewarm_handle_->IsValid();
  }

  bool has_outcome() const { return outcome_.has_value(); }

  void RecordOutcome(page_load_metrics::SearchPrewarmOutcome outcome) {
    CHECK(!outcome_.has_value());
    outcome_ = outcome;
    base::UmaHistogramEnumeration(internal::kHistogramSearchPrewarmOutcome,
                                  *outcome_);
  }

  void OnPrimaryPageChanged(content::NavigationHandle* navigation_handle) {
    if (outcome_.has_value() || navigation_handle->IsErrorPage()) {
      return;
    }
    content::RenderFrameHost* rfh = navigation_handle->GetRenderFrameHost();
    const bool preload_process_reused =
        rfh && page_load_metrics::SearchPreloadProcessData::Get(
                   rfh->GetProcess()) != nullptr;
    if (!preload_process_reused) {
      return;
    }
    if (page_load_metrics::IsGoogleSearchResultUrl(
            navigation_handle->GetURL())) {
      RecordOutcome(page_load_metrics::SearchPrewarmOutcome::
                        kProcessReusedByPrimarySearch);
    }
  }

  // content::PrerenderHandle::Observer:
  void OnLifecycleStateChanged(
      content::PrerenderLifecycleStatus status) override {
    switch (status) {
      case content::PrerenderLifecycleStatus::kHTTPSuccessResponse:
      case content::PrerenderLifecycleStatus::kHttpBadResponse:
      case content::PrerenderLifecycleStatus::kStop:
      case content::PrerenderLifecycleStatus::kCancelled:
      case content::PrerenderLifecycleStatus::kOtherFailure:
        // Any terminal state (or headers received) for the prewarm phase
        // should notify to unthrottle.
        if (is_search_prewarm_ongoing_) {
          NotifySearchPrewarmFinished(status);
        }
        break;
      case content::PrerenderLifecycleStatus::kActivated:
        // SearchPrewarmTask doesn't care about activation for prewarm.
        break;
    }
  }

 private:
  void NotifySearchPrewarmFinished(content::PrerenderLifecycleStatus result) {
    CHECK(is_search_prewarm_ongoing_);
    CHECK(search_prewarm_handle_);
    is_search_prewarm_ongoing_ = false;
    search_prewarm_handle_->RemoveObserver(this);
    if (!outcome_.has_value()) {
      if (result == content::PrerenderLifecycleStatus::kHttpBadResponse ||
          result == content::PrerenderLifecycleStatus::kOtherFailure ||
          result == content::PrerenderLifecycleStatus::kStop) {
        RecordOutcome(
            page_load_metrics::SearchPrewarmOutcome::kFailedBeforeReady);
      } else if (result == content::PrerenderLifecycleStatus::kCancelled) {
        RecordOutcome(
            page_load_metrics::SearchPrewarmOutcome::kCancelledBeforeReady);
      }
    }
    if (progress_service_) {
      progress_service_->OnSearchPrewarmFinished(
          search_prewarm_handle_->GetPrerenderHostId(), result);
    }
  }

  base::WeakPtr<SearchPreloadProgressService> progress_service_;
  std::unique_ptr<content::PrerenderHandle> search_prewarm_handle_;
  bool is_search_prewarm_ongoing_ = false;
  std::optional<page_load_metrics::SearchPrewarmOutcome> outcome_;
};

PrerenderManager::~PrerenderManager() = default;

void PrerenderManager::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  // This is a primary page change. Reset the prerender handles.
  // PrerenderManager does not listen to the PrimaryPageChanged event, because
  // it needs the navigation_handle to figure out whether the PrimaryPageChanged
  // event is caused by prerender activation.
  ResetPrerenderHandlesOnPrimaryPageChanged(navigation_handle);
}

base::WeakPtr<content::PrerenderHandle>
PrerenderManager::StartPrerenderDirectUrlInput(
    const GURL& prerendering_url,
    content::PreloadingAttempt& preloading_attempt) {
  if (!base::FeatureList::IsEnabled(features::kOmniboxDuiPrerendering) ||
      web_contents()->GetBrowserContext()->IsOffTheRecord()) {
    preloading_attempt.SetEligibility(
        content::PreloadingEligibility::kPreloadingDisabled);
    return nullptr;
  }

  if (direct_url_input_prerender_handle_) {
    if (direct_url_input_prerender_handle_->GetInitialPrerenderingUrl() ==
        prerendering_url) {
      // In case a prerender is already present for the URL, prerendering is
      // eligible but mark triggering outcome as a duplicate.
      preloading_attempt.SetEligibility(
          content::PreloadingEligibility::kEligible);

      MarkPreloadingAttemptAsDuplicate(&preloading_attempt);
      return direct_url_input_prerender_handle_->GetWeakPtr();
    }

    base::UmaHistogramEnumeration(
        internal::kHistogramPrerenderPredictionStatusDirectUrlInput,
        PrerenderPredictionStatus::kCancelled);
    // Mark the previous prerender as failure as we can't keep multiple DUI
    // prerenders active at the same time.
    direct_url_input_prerender_handle_->SetPreloadingAttemptFailureReason(
        ToPreloadingFailureReason(PrerenderPredictionStatus::kCancelled));
    direct_url_input_prerender_handle_.reset();
  }
  direct_url_input_prerender_handle_ = web_contents()->StartPrerendering(
      prerendering_url, content::PreloadingTriggerType::kEmbedder,
      prerender_utils::kDirectUrlInputMetricSuffix,
      /*additional_headers=*/net::HttpRequestHeaders(),
      /*no_vary_search_hint=*/std::nullopt,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
      /*should_warm_up_compositor=*/true,
      /*should_prepare_paint_tree=*/false,
      content::PreloadingHoldbackStatus::kUnspecified,
      content::PreloadPipelineInfo::Create(
          /*planned_max_preloading_type=*/content::PreloadingType::kPrerender),
      &preloading_attempt,
      /*url_match_predicate=*/{},
      /*prerender_navigation_handle_callback=*/
      page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
          chrome_navigation_initiator::kOmniboxDirectUrlInput),
      /*allow_reuse=*/false,
      /*navigation_ui_data=*/nullptr);

  if (direct_url_input_prerender_handle_) {
    return direct_url_input_prerender_handle_->GetWeakPtr();
  }
  return nullptr;
}

bool PrerenderManager::MaybeStartPrewarmSearchResult() {
  GURL prewarm_url;
  PrewarmDecision decision = ShouldPrewarm(prewarm_url);
  base::UmaHistogramEnumeration(kHistogramPrerenderPrewarmDecision, decision);
  if (decision == PrewarmDecision::kDisabledOnStartup) {
    if (!prewarm_scheduled_after_startup_) {
      prewarm_scheduled_after_startup_ = true;
      AfterStartupTaskUtils::PostTask(
          FROM_HERE, content::GetUIThreadTaskRunner({}),
          base::BindOnce(base::IgnoreResult(
                             &PrerenderManager::MaybeStartPrewarmSearchResult),
                         weak_factory_.GetWeakPtr()));
    }
    return false;
  }
  if (decision != PrewarmDecision::kReady) {
    return false;
  }

  auto* preloading_data =
      content::PreloadingData::GetOrCreateForWebContents(web_contents());
  content::PreloadingAttempt* preloading_attempt =
      preloading_data->AddPreloadingAttempt(
          chrome_preloading_predictor::kPrewarmDefaultSearchEngine,
          content::PreloadingType::kPrerender,
          content::PreloadingData::GetSameURLMatcher(prewarm_url),
          web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());

  if (search_prewarm_task_) {
    if (!search_prewarm_task_->has_outcome()) {
      search_prewarm_task_->RecordOutcome(
          page_load_metrics::SearchPrewarmOutcome::kCancelledByNewPrewarm);
    }
    search_prewarm_task_.reset();
  }

  std::unique_ptr<content::PrerenderHandle> search_prewarm_handle =
      web_contents()->StartPrerendering(
          prewarm_url, content::PreloadingTriggerType::kEmbedder,
          prerender_utils::kPrewarmDefaultSearchEngineMetricSuffix,
          /*additional_headers=*/net::HttpRequestHeaders(),
          /*no_vary_search_hint=*/std::nullopt,
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
          /*should_warm_up_compositor=*/true,
          /*should_prepare_paint_tree=*/true,
          content::PreloadingHoldbackStatus::kUnspecified,
          content::PreloadPipelineInfo::Create(
              /*planned_max_preloading_type=*/content::PreloadingType::
                  kPrerender),
          preloading_attempt,
          // Prewarm page won't be activated, so we don't need to match the
          // prerendering url with the navigation url.
          // TODO(https://crbug.com/406378765): Revisit when we support process
          // reuse.
          /*url_match_predicate=*/
          base::BindRepeating(
              [](const GURL& url, const std::optional<content::UrlMatchType>&) {
                return false;
              }),
          base::BindRepeating(
              &PrerenderManager::OnSearchPrewarmPrerenderNavigationHandle,
              GetWeakPtr()),
          /*allow_reuse=*/true,
          /*navigation_ui_data=*/nullptr);

  if (search_prewarm_handle) {
    auto* service = SearchPreloadProgressServiceFactory::GetForProfile(
        Profile::FromBrowserContext(web_contents()->GetBrowserContext()));
    search_prewarm_task_ = std::make_unique<SearchPrewarmTask>(
        service ? service->GetWeakPtr() : nullptr,
        std::move(search_prewarm_handle));
  }

  return search_prewarm_task_ != nullptr;
}

void PrerenderManager::StopPrewarmSearchResultForTesting() {
  search_prewarm_task_.reset();
}

void PrerenderManager::SetPrewarmUrlForTesting(const GURL& url) {
  prewarm_url_for_testing_ = url;
}

content::PrerenderHandle::Observer*
PrerenderManager::GetPrewarmObserverForTesting() {
  return search_prewarm_task_.get();
}

bool PrerenderManager::HasSearchPrewarmTaskForTesting() const {
  return search_prewarm_task_ != nullptr;
}

void PrerenderManager::StartPrerenderSearchResult(
    const GURL& canonical_search_url,
    const GURL& prerendering_url,
    base::WeakPtr<content::PreloadingAttempt> preloading_attempt) {
  // Do not re-prerender the same search result.
  if (search_prerender_task_ &&
      search_prerender_task_->prerendered_canonical_search_url() ==
          canonical_search_url) {
    // In case a prerender is already present for the URL, prerendering is
    // eligible but mark triggering outcome as a duplicate.
    if (preloading_attempt) {
      preloading_attempt->SetEligibility(
          content::PreloadingEligibility::kEligible);
      MarkPreloadingAttemptAsDuplicate(preloading_attempt.get());
    }
    return;
  }
  // Keep a reference to the previous search prerenderer task so that the
  // PrerenderHost is not destructed and can be reused.
  std::unique_ptr<SearchPrerenderTask> previous_search_prerender_task =
      std::move(search_prerender_task_);

  // web_contents() owns the instance that stores this callback, so it is safe
  // to call std::ref.
  base::RepeatingCallback<bool(const GURL&,
                               const std::optional<content::UrlMatchType>&)>
      url_match_predicate = base::BindRepeating(
          &IsSearchDestinationMatchWithWebUrlMatchResult, canonical_search_url,
          web_contents()->GetBrowserContext());

  content::PreloadingHoldbackStatus holdback_status_override =
      content::PreloadingHoldbackStatus::kUnspecified;

  std::unique_ptr<content::PrerenderHandle> prerender_handle =
      web_contents()->StartPrerendering(
          prerendering_url, content::PreloadingTriggerType::kEmbedder,
          prerender_utils::kDefaultSearchEngineMetricSuffix,
          /*additional_headers=*/net::HttpRequestHeaders(),
          /*no_vary_search_hint=*/std::nullopt,
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
          /*should_warm_up_compositor=*/true,
          /*should_prepare_paint_tree=*/true, holdback_status_override,
          content::PreloadPipelineInfo::Create(
              /*planned_max_preloading_type=*/content::PreloadingType::
                  kPrerender),
          preloading_attempt.get(), std::move(url_match_predicate),
          /*prerender_navigation_handle_callback=*/
          page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
              chrome_navigation_initiator::kOmniboxDefaultSearchEngine),
          features::kPrerender2ReuseSearchResultHost.Get(),
          /*navigation_ui_data=*/nullptr);

  if (prerender_handle) {
    CHECK(!search_prerender_task_)
        << "SearchPrerenderTask should be reset before setting a new one.";
    search_prerender_task_ = std::make_unique<SearchPrerenderTask>(
        canonical_search_url, std::move(prerender_handle));
  }
  if (previous_search_prerender_task) {
    previous_search_prerender_task->set_prediction_status(
        PrerenderPredictionStatus::kCancelled);
  }
}

void PrerenderManager::StopPrerenderSearchResult(
    const GURL& canonical_search_url) {
  if (search_prerender_task_ &&
      search_prerender_task_->prerendered_canonical_search_url() ==
          canonical_search_url) {
    // TODO(crbug.com/40214220): Now there is no kUnused record: all the
    // unused tasks are canceled before navigation happens. Consider recording
    // the result upon opening the URL rather than waiting for the navigation
    // finishes.
    search_prerender_task_->set_prediction_status(
        PrerenderPredictionStatus::kCancelled);
    search_prerender_task_.reset();
  }
}

bool PrerenderManager::HasSearchResultPagePrerendered() const {
  return !!search_prerender_task_;
}

base::WeakPtr<PrerenderManager> PrerenderManager::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

const GURL PrerenderManager::GetPrerenderCanonicalSearchURLForTesting() const {
  return search_prerender_task_
             ? search_prerender_task_->prerendered_canonical_search_url()
             : GURL();
}

void PrerenderManager::ResetPrerenderHandlesOnPrimaryPageChanged(
    content::NavigationHandle* navigation_handle) {
  CHECK(navigation_handle->HasCommitted() &&
        navigation_handle->IsInPrimaryMainFrame() &&
        !navigation_handle->IsSameDocument());
  const GURL& opened_url = navigation_handle->GetURL();
  if (direct_url_input_prerender_handle_) {
    // Record whether or not the prediction is correct when prerendering for
    // direct url input was started. The value `kNotStarted` is recorded in
    // AutocompleteActionPredictor::OnOmniboxOpenedUrl().
    base::UmaHistogramEnumeration(
        internal::kHistogramPrerenderPredictionStatusDirectUrlInput,
        direct_url_input_prerender_handle_->GetInitialPrerenderingUrl() ==
                opened_url
            ? PrerenderPredictionStatus::kHitFinished
            : PrerenderPredictionStatus::kUnused);
    // We don't set the PreloadingFailureReason for wrong predictions, as this
    // is not a prerender failure rather it is an in accurate triggering for DUI
    // predictor as the user didn't end up navigating to the predicted URL.
    direct_url_input_prerender_handle_.reset();
  }

  if (search_prerender_task_) {
    // TODO(crbug.com/40208255): Move all operations below into a
    // dedicated method of SearchPrerenderTask.

    bool is_search_destination_match = IsSearchDestinationMatch(
        search_prerender_task_->prerendered_canonical_search_url(),
        web_contents()->GetBrowserContext(), opened_url);

    if (is_search_destination_match) {
      search_prerender_task_->set_prediction_status(
          PrerenderPredictionStatus::kHitFinished);
    }

    if (is_search_destination_match &&
        navigation_handle->IsPrerenderedPageActivation()) {
      search_prerender_task_->OnActivated(*web_contents());
    }

    search_prerender_task_.reset();
  }

  if (search_prewarm_task_) {
    search_prewarm_task_->OnPrimaryPageChanged(navigation_handle);
  }
}

PrerenderManager::PrewarmDecision PrerenderManager::ShouldPrewarm(
    GURL& prewarm_url) {
  if (!base::FeatureList::IsEnabled(features::kPrewarm)) {
    return PrewarmDecision::kDisabled;
  }

  const auto* search_preload_pipeline_manager =
      SearchPreloadPipelineManager::FromWebContents(web_contents());
  const bool has_dse_preload2_prerender =
      search_preload_pipeline_manager &&
      search_preload_pipeline_manager->HasValidPrerender();
  if (IsPrewarmValid() || HasSearchResultPagePrerendered() ||
      has_dse_preload2_prerender) {
    return PrewarmDecision::kAlreadyExists;
  }

  if (base::FeatureList::IsEnabled(features::kPrewarmDisableOnStartup) &&
      !AfterStartupTaskUtils::IsBrowserStartupComplete()) {
    return PrewarmDecision::kDisabledOnStartup;
  }
  auto* service = SearchPreloadProgressServiceFactory::GetForProfile(
      Profile::FromBrowserContext(web_contents()->GetBrowserContext()));
  if (service && service->ShouldBlockPrewarm()) {
    return PrewarmDecision::kDisabledByBlackout;
  }
  if (static_cast<uint64_t>(features::kMinMemoryThresholdMb.Get()) >
      base::SysInfo::AmountOfTotalPhysicalMemory().InMiB()) {
    return PrewarmDecision::kLowMemory;
  }
  if (headless::IsHeadlessMode()) {
    return PrewarmDecision::kInHeadlessMode;
  }
  if (content::DevToolsAgentHost::IsDebuggerAttached(web_contents()) &&
      !features::kForceEnableWithDevTools.Get()) {
    // TODO(https://crbug.com/431928370): Allows this once the prewarm support
    // is implemented in the CDP.
    return PrewarmDecision::kDebuggerAttached;
  }
  std::optional<url::Origin> dse_origin;
  if (prewarm_url_for_testing_.has_value()) {
    prewarm_url = *prewarm_url_for_testing_;
  } else {
    // Check if the prewarm URL is aligned with the default search provider.
    // This check should be done only when the feature is correctly configured
    // for the production.
    // TODO(https://crbug.com/434823934): Once we ensure the feature is
    // promising, integrate it with the template service for other search
    // providers.
    auto* template_url_service = TemplateURLServiceFactory::GetForProfile(
        Profile::FromBrowserContext(web_contents()->GetBrowserContext()));
    if (!template_url_service) {
      return PrewarmDecision::kNoTemplateUrlService;
    }
    dse_origin = template_url_service->GetDefaultSearchProviderOrigin();
    prewarm_url = prerender_utils::GetPrewarmUrl(*template_url_service);
  }
  if (!prewarm_url.is_valid()) {
    // A valid URL would not be provided if the feature is enabled from
    // chrome://flags, or arbitrary command line options.
    return PrewarmDecision::kInvalidUrl;
  }
  if (dse_origin && !dse_origin->IsSameOriginWith(prewarm_url)) {
    return PrewarmDecision::kNotSameOriginWithDSE;
  }
  if (web_contents()->GetPictureInPictureOptions().has_value()) {
    // Disables the feature in the Picture-in-Picture window as it disallows
    // any navigation. See,
    // https://wicg.github.io/document-picture-in-picture/#close-on-navigate.
    return PrewarmDecision::kInPictureInPicture;
  }

#if !BUILDFLAG(IS_ANDROID)
  if (auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents())) {
    if (web_app::AppBrowserController::IsIsolatedWebApp(
            tab->GetBrowserWindowInterface())) {
      // Disable the feature in the Isolated Web App window as it disallows
      // cross-origin navigation.
      return PrewarmDecision::kInIsolatedWebApp;
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
  if (chromeos::IsKioskSession()) {
    return PrewarmDecision::kInKioskSession;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  return PrewarmDecision::kReady;
}

bool PrerenderManager::IsPrewarmValid() {
  if (base::FeatureList::IsEnabled(features::kPrewarm) &&
      features::kPrewarmRevalidate.Get()) {
    return search_prewarm_task_ && search_prewarm_task_->IsValid();
  }
  // We explicitly keep `search_prewarm_task_` even if it is reused or
  // cancelled. We will only create the prewarm page again if the revalidate
  // feature is enabled.
  return search_prewarm_task_ != nullptr;
}

void PrerenderManager::OnSearchPrewarmPrerenderNavigationHandle(
    content::NavigationHandle& navigation_handle) {
  // `StartingSiteInstance` provides the SiteInstance allocated for the
  // prerender host's initial frame tree. Tagging `SearchPreloadProcessData`
  // here ensures this renderer process is tracked as hosting the prewarmed
  // content.
  content::RenderProcessHost* rph =
      navigation_handle.GetStartingSiteInstance()
          ? navigation_handle.GetStartingSiteInstance()->GetProcess()
          : nullptr;
  if (rph) {
    page_load_metrics::SearchPreloadProcessData::GetOrCreate(rph);
  }
}

PrerenderManager::PrerenderManager(content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<PrerenderManager>(*web_contents) {}

WEB_CONTENTS_USER_DATA_KEY_IMPL(PrerenderManager);
