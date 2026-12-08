// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/search_preload/search_preload_pipeline_manager.h"

#include <algorithm>
#include <vector>

#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/trace_event/trace_event.h"
#include "chrome/browser/preloading/chrome_preloading.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service.h"
#include "chrome/browser/preloading/prerender/search_preload_progress_service.h"
#include "chrome/browser/preloading/prerender/search_preload_progress_service_factory.h"
#include "chrome/browser/preloading/search_preload/search_preload_features.h"
#include "chrome/browser/preloading/search_preload/search_preload_pipeline.h"
#include "chrome/browser/preloading/search_preload/search_preload_signal_result.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/base_search_provider.h"
#include "components/omnibox/browser/omnibox.mojom-shared.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/preloading_data.h"
#include "content/public/browser/prerender_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"

namespace {

// Ergonomic wrapper of `HasCanonicalPreloadingOmniboxSearchURL()`
std::optional<GURL> GetCanonicalUrlForSearchPreload(
    content::BrowserContext& browser_context,
    const GURL& preload_url) {
  GURL canonical_url;
  if (HasCanonicalPreloadingOmniboxSearchURL(preload_url, &browser_context,
                                             &canonical_url)) {
    return canonical_url;
  }

  return std::nullopt;
}

// Ergonomic wrapper of `ExtractSearchTermsFromURL()`
std::optional<std::u16string> ExtractSearchTermsFromUrl(
    TemplateURLService& template_url_service,
    const AutocompleteMatch& match) {
  std::u16string search_terms;
  if (template_url_service.GetDefaultSearchProvider()
          ->ExtractSearchTermsFromURL(match.destination_url,
                                      template_url_service.search_terms_data(),
                                      &search_terms)) {
    return search_terms;
  }
  return std::nullopt;
}

}  // namespace

WEB_CONTENTS_USER_DATA_KEY_IMPL(SearchPreloadPipelineManager);

SearchPreloadPipelineManager::TriggerPreloadsData::TriggerPreloadsData(
    base::WeakPtr<SearchPreloadService> search_preload_service,
    GURL canonical_url,
    GURL prefetch_url,
    std::optional<GURL> prerender_url,
    std::optional<net::HttpNoVarySearchData> no_vary_search_hint,
    int confidence)
    : search_preload_service(std::move(search_preload_service)),
      canonical_url(std::move(canonical_url)),
      prefetch_url(std::move(prefetch_url)),
      prerender_url(std::move(prerender_url)),
      no_vary_search_hint(std::move(no_vary_search_hint)),
      confidence(confidence) {}

SearchPreloadPipelineManager::TriggerPreloadsData::TriggerPreloadsData(
    TriggerPreloadsData&& other) = default;

SearchPreloadPipelineManager::TriggerPreloadsData&
SearchPreloadPipelineManager::TriggerPreloadsData::operator=(
    TriggerPreloadsData&& other) = default;

SearchPreloadPipelineManager::TriggerPreloadsData::~TriggerPreloadsData() =
    default;

SearchPreloadPipelineManager::SearchPreloadPipelineManager(
    content::WebContents* web_contents)
    : content::WebContentsUserData<SearchPreloadPipelineManager>(*web_contents),
      content::WebContentsObserver(web_contents) {
  auto* preloading_data =
      content::PreloadingData::GetOrCreateForWebContents(web_contents);
  SetIsNavigationInDomainCallback(preloading_data);

  auto* browser_context = web_contents->GetBrowserContext();
  CHECK(browser_context);
  auto* profile = Profile::FromBrowserContext(browser_context);
  CHECK(profile);
  auto* service = SearchPreloadProgressServiceFactory::GetForProfile(profile);
  if (!service) {
    return;
  }
  prewarm_progress_service_ = service->GetWeakPtr();
  prewarm_finished_subscription_ =
      prewarm_progress_service_->RegisterSearchPrewarmFinishedCallback(
          base::BindRepeating(
              &SearchPreloadPipelineManager::OnSearchPrewarmFinished,
              weak_factory_.GetWeakPtr()));
}

SearchPreloadPipelineManager::~SearchPreloadPipelineManager() = default;

void SearchPreloadPipelineManager::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  const bool is_primary_main_frame_navigation =
      navigation_handle->HasCommitted() &&
      navigation_handle->IsInPrimaryMainFrame() &&
      !navigation_handle->IsSameDocument();
  if (!is_primary_main_frame_navigation) {
    return;
  }

  content::BrowserContext* browser_context =
      GetWebContents().GetBrowserContext();
  if (!browser_context) {
    return;
  }

  // Invalidate a pipeline if it is likely used.
  std::optional<GURL> maybe_canonical_url = GetCanonicalUrlForSearchPreload(
      *browser_context, navigation_handle->GetURL());
  if (!maybe_canonical_url.has_value()) {
    return;
  }
  const GURL& canonical_url = maybe_canonical_url.value();

  pipelines_.erase(canonical_url);
}

void SearchPreloadPipelineManager::ClearPreloads() {
  pipelines_.clear();
}

void SearchPreloadPipelineManager::EraseNotAlivePipelines() {
  base::EraseIf(
      pipelines_,
      [](const std::pair<GURL, std::unique_ptr<SearchPreloadPipeline>>& pair) {
        auto& pipeline = pair.second;
        const bool is_alive =
            pipeline->IsPrefetchAlive() || pipeline->IsPrerenderValid();
        return !is_alive;
      });
}

void SearchPreloadPipelineManager::OnAutocompleteResultChanged(
    Profile& profile,
    base::WeakPtr<SearchPreloadService> search_preload_service,
    const AutocompleteResult& result,
    const std::optional<net::HttpNoVarySearchData>& no_vary_search_hint) {
  auto* template_url_service =
      TemplateURLServiceFactory::GetForProfile(&profile);
  CHECK(template_url_service);
  if (!template_url_service->GetDefaultSearchProvider()) {
    return;
  }

  if (base::FeatureList::IsEnabled(
          features::kDsePreload2OnSuggestNonDefaultMatch)) {
    for (const auto& match : result) {
      auto signal_results = OnAutocompleteResultChangedProcessOne(
          profile, search_preload_service, *template_url_service, match,
          no_vary_search_hint);
      RecordPreloadHistograms(std::move(signal_results));
    }
  } else {
    if (!result.default_match()) {
      return;
    }
    const auto& match = *result.default_match();

    auto signal_results = OnAutocompleteResultChangedProcessOne(
        profile, search_preload_service, *template_url_service, match,
        no_vary_search_hint);
    RecordPreloadHistograms(std::move(signal_results));
  }
}

std::tuple<std::optional<SearchPreloadSignalResult>,
           std::optional<SearchPreloadSignalResult>>
SearchPreloadPipelineManager::OnAutocompleteResultChangedProcessOne(
    Profile& profile,
    base::WeakPtr<SearchPreloadService> search_preload_service,
    TemplateURLService& template_url_service,
    const AutocompleteMatch& match,
    const std::optional<net::HttpNoVarySearchData>& no_vary_search_hint) {
  const bool should_prefetch = BaseSearchProvider::ShouldPrefetch(match) ||
                               BaseSearchProvider::ShouldPrerender(match);
  const bool should_prerender = BaseSearchProvider::ShouldPrerender(match);

  // In the case of Default Search Engine Prediction, the confidence depends
  // on the type of preload. For prerender requests, the confidence is
  // comparatively higher than the prefetch to avoid the impact of wrong
  // predictions. We set confidence as 80 for prerender matches and 60 for
  // prefetch as an approximate number to differentiate both these cases.
  //
  // The value is used only for precog. So, these values have no concreate
  // meanings.
  int confidence;
  if (should_prerender) {
    confidence = 80;
  } else if (should_prefetch) {
    confidence = 60;
  } else {
    return {std::nullopt, std::nullopt};
  }

  if (features::ShouldDsePreload2SuppressForUnsupportedMode(match)) {
    return {
        SearchPreloadSignalResult::kNotTriggeredUnsupportedSearchMode,
        should_prerender
            ? std::make_optional(
                  SearchPreloadSignalResult::kNotTriggeredUnsupportedSearchMode)
            : std::nullopt};
  }

  // Erase to count prefetches.
  EraseNotAlivePipelines();
  // Limit the number of prefetches.
  if (pipelines_.size() >= features::kDsePreload2MaxPrefetch.Get()) {
    return {SearchPreloadSignalResult::kNotTriggeredLimitExceeded,
            std::nullopt};
  }

  std::optional<GURL> maybe_canonical_url =
      GetCanonicalUrlForSearchPreload(profile, match.destination_url);
  if (!maybe_canonical_url.has_value()) {
    return {SearchPreloadSignalResult::kNotTriggeredMisc,
            should_prerender ? std::make_optional(
                                   SearchPreloadSignalResult::kNotTriggeredMisc)
                             : std::nullopt};
  }
  const GURL& canonical_url = maybe_canonical_url.value();

  CHECK(should_prefetch);

  const GURL prefetch_url =
      GetPrefetchUrlFromMatch(*match.search_terms_args, template_url_service,
                              /*is_navigation_likely=*/false);

  std::optional<GURL> prerender_url;
  if (should_prerender) {
    prerender_url = GetPrerenderUrlFromMatch(*match.search_terms_args,
                                             template_url_service);
  }

  if (prewarm_progress_service_ &&
      prewarm_progress_service_->ShouldThrottleSearchPreloads()) {
    // Defer the prefetch/prerender to reduce the network contention with the
    // ongoing search prewarm. The deferred preloads will be started when
    // `OnSearchPrewarmFinished` is called.
    deferred_trigger_data_.emplace(search_preload_service, canonical_url,
                                   prefetch_url, prerender_url,
                                   no_vary_search_hint, confidence);
    return {std::nullopt, std::nullopt};
  }

  return TriggerPreloads(
      TriggerPreloadsData(search_preload_service, canonical_url, prefetch_url,
                          prerender_url, no_vary_search_hint, confidence));
}

std::tuple<std::optional<SearchPreloadSignalResult>,
           std::optional<SearchPreloadSignalResult>>
SearchPreloadPipelineManager::TriggerPreloads(TriggerPreloadsData data) {
  if (!pipelines_.contains(data.canonical_url)) {
    pipelines_.insert_or_assign(
        data.canonical_url,
        std::make_unique<SearchPreloadPipeline>(data.canonical_url));
  }
  pipelines_[data.canonical_url]->UpdateConfidence(
      GetWebContents(), chrome_preloading_predictor::kDefaultSearchEngine,
      data.confidence);

  const SearchPreloadSignalResult signal_result_prefetch =
      pipelines_[data.canonical_url]->StartPrefetch(
          GetWebContents(), data.search_preload_service, data.prefetch_url,
          chrome_preloading_predictor::kDefaultSearchEngine,
          data.no_vary_search_hint,
          /*is_navigation_likely=*/false,
          /*should_ignore_saver_modes=*/false,
          /*is_ahead_of_imminent_navigation=*/false);

  // Trigger prerender without waiting prefetch.
  //
  // They are coordinated by `PrefetchMatchResolver`. For more details, see
  // https://docs.google.com/document/d/1IAIVrDBE-FnO14Qnghr8hsrxUeoFfeob5QIsV_UNRck/edit?tab=t.0#heading=h.vpxgrp4zne09
  std::optional<SearchPreloadSignalResult> signal_result_prerender =
      std::nullopt;
  if (data.prerender_url) {
    // Keep references to existing prerender handles until `StartPrerender()`
    // finishes when host reuse is enabled so that
    // `PrerenderHostRegistry::FindAndTakePrerenderHostToReuse()` can reuse a
    // previous `PrerenderHost` before it is destructed. When reuse is disabled,
    // cancel them first so they do not count against the embedder prerender
    // limit during `StartPrerender()`.
    const bool can_reuse_prerender_host =
        base::FeatureList::IsEnabled(features::kPrerender2ReuseHost) &&
        features::kPrerender2ReuseSearchResultHost.Get();
    std::vector<std::unique_ptr<content::PrerenderHandle>>
        previous_prerender_handles;
    for (const auto& [key, value] : pipelines_) {
      if (key == data.canonical_url) {
        continue;
      }

      if (can_reuse_prerender_host) {
        if (auto handle = value->TakePrerenderHandle()) {
          previous_prerender_handles.push_back(std::move(handle));
        }
      } else {
        value->CancelPrerender();
      }
    }

    signal_result_prerender = pipelines_[data.canonical_url]->StartPrerender(
        GetWebContents(), data.prerender_url.value(),
        chrome_preloading_predictor::kDefaultSearchEngine);
  }

  return {signal_result_prefetch, signal_result_prerender};
}

void SearchPreloadPipelineManager::OnSearchPrewarmFinished() {
  if (deferred_trigger_data_.has_value()) {
    auto trigger_data = std::exchange(deferred_trigger_data_, std::nullopt);

    CHECK(trigger_data->search_preload_service);
    auto signal_results = TriggerPreloads(std::move(trigger_data).value());
    RecordPreloadHistograms(std::move(signal_results));
  }
}

bool SearchPreloadPipelineManager::HasValidPrerender() const {
  return std::ranges::any_of(
      pipelines_,
      [](const std::pair<GURL, std::unique_ptr<SearchPreloadPipeline>>& pair) {
        return pair.second->IsPrerenderValid();
      });
}

void SearchPreloadPipelineManager::RecordPreloadHistograms(
    std::tuple<std::optional<SearchPreloadSignalResult>,
               std::optional<SearchPreloadSignalResult>> signal_results) {
  auto [signal_result_prefetch, signal_result_prerender] = signal_results;
  if (signal_result_prefetch.has_value()) {
    TRACE_EVENT("loading",
                "SearchPreloadPipelineManager::SignalResultOnSuggestPrefetch",
                "result", static_cast<int>(signal_result_prefetch.value()));
    base::UmaHistogramEnumeration(
        "Omnibox.DsePreload.SignalResult.OnSuggest.Prefetch",
        signal_result_prefetch.value());
  }
  if (signal_result_prerender.has_value()) {
    TRACE_EVENT("loading",
                "SearchPreloadPipelineManager::SignalResultOnSuggestPrerender",
                "result", static_cast<int>(signal_result_prerender.value()));
    base::UmaHistogramEnumeration(
        "Omnibox.DsePreload.SignalResult.OnSuggest.Prerender",
        signal_result_prerender.value());
  }
}

bool SearchPreloadPipelineManager::OnNavigationLikely(
    Profile& profile,
    base::WeakPtr<SearchPreloadService> search_preload_service,
    const AutocompleteMatch& match,
    omnibox::mojom::NavigationPredictor navigation_predictor,
    const std::optional<net::HttpNoVarySearchData>& no_vary_search_hint) {
  const auto signal_result_prefetch =
      [&]() -> std::optional<SearchPreloadSignalResult> {
    if (!features::IsDsePreload2OnPressEnabled()) {
      return std::nullopt;
    }

    if (!features::DsePreload2OnPressIsPredictorEnabled(navigation_predictor)) {
      return std::nullopt;
    }

    if (profile.IsOffTheRecord() &&
        !features::IsDsePreload2OnPressIncognitoEnabled()) {
      return SearchPreloadSignalResult::kNotTriggeredIncognito;
    }

    if (!AutocompleteMatch::IsSearchType(match.type)) {
      return SearchPreloadSignalResult::kNotTriggeredOnPressNotSearchType;
    }

    auto* template_url_service =
        TemplateURLServiceFactory::GetForProfile(&profile);
    CHECK(template_url_service);
    bool does_search_provider_opt_in =
        template_url_service->GetDefaultSearchProvider() &&
        template_url_service->GetDefaultSearchProvider()
            ->data()
            .prefetch_likely_navigations;
    if (!does_search_provider_opt_in) {
      return SearchPreloadSignalResult::
          kNotTriggeredOnPressNoSearchProviderOptIn;
    }

    if (features::ShouldDsePreload2SuppressForUnsupportedMode(match)) {
      return SearchPreloadSignalResult::kNotTriggeredUnsupportedSearchMode;
    }

    // Do not trigger the preload if there is on-going prewarm.
    auto* service =
        SearchPreloadProgressServiceFactory::GetForProfile(&profile);
    if (service && service->ShouldThrottleSearchPreloads()) {
      return SearchPreloadSignalResult::kNotTriggeredThrottledByPrewarm;
    }

    // Erase to count prefetches.
    EraseNotAlivePipelines();
    // Limit the number of prefetches.
    if (pipelines_.size() >= features::kDsePreload2MaxPrefetch.Get()) {
      return SearchPreloadSignalResult::kNotTriggeredLimitExceeded;
    }

    const std::optional<GURL> maybe_canonical_url =
        GetCanonicalUrlForSearchPreload(profile, match.destination_url);
    if (!maybe_canonical_url.has_value()) {
      return SearchPreloadSignalResult::kNotTriggeredMisc;
    }
    const GURL& canonical_url = maybe_canonical_url.value();

    const std::optional<std::u16string> maybe_search_terms =
        ExtractSearchTermsFromUrl(*template_url_service, match);
    if (!maybe_search_terms.has_value()) {
      return SearchPreloadSignalResult::kNotTriggeredMisc;
    }
    const std::u16string& search_terms = maybe_search_terms.value();

    GURL prefetch_url;
    if (match.search_terms_args) {
      auto& search_terms_args = *match.search_terms_args.get();
      prefetch_url =
          GetPrefetchUrlFromMatch(search_terms_args, *template_url_service,
                                  /*is_navigation_likely=*/true);
    } else {
      // Search history suggestions (those that are not also server suggestions)
      // don't have search term args. Generate search term args instead.

      auto search_terms_args_for_history_suggestion =
          std::make_unique<TemplateURLRef::SearchTermsArgs>(search_terms);
      auto& search_terms_args = *search_terms_args_for_history_suggestion.get();
      prefetch_url =
          GetPrefetchUrlFromMatch(search_terms_args, *template_url_service,
                                  /*is_navigation_likely=*/true);
    }

    auto predictor =
        [](omnibox::mojom::NavigationPredictor navigation_predictor) {
          switch (navigation_predictor) {
            case omnibox::mojom::NavigationPredictor::kMouseDown:
              return chrome_preloading_predictor::kOmniboxMousePredictor;
            case omnibox::mojom::NavigationPredictor::kUpOrDownArrowButton:
              return chrome_preloading_predictor::kOmniboxSearchPredictor;
            case omnibox::mojom::NavigationPredictor::kTouchDown:
            // See the comment on `kOmniboxTouchDownPredictor` for why
            // `kEnterKeyDown` shares it.
            case omnibox::mojom::NavigationPredictor::kEnterKeyDown:
              return chrome_preloading_predictor::kOmniboxTouchDownPredictor;
          }
        }(navigation_predictor);

    // We ignore saver modes for on-press navigation prefetching because the
    // navigation is highly likely to happen soon. The network request will be
    // sent anyway, so prefetching does not waste resources. Conversely, for
    // up-or-down arrow key predictions, the confidence is lower, so we strictly
    // enforce saver mode restrictions.
    const bool should_ignore_saver_modes = [&] {
      if (!features::IsDsePreload2IgnoreSaverModesOnPressEnabled()) {
        return false;
      }

      switch (navigation_predictor) {
        case omnibox::mojom::NavigationPredictor::kMouseDown:
        case omnibox::mojom::NavigationPredictor::kTouchDown:
        case omnibox::mojom::NavigationPredictor::kEnterKeyDown:
          return true;
        case omnibox::mojom::NavigationPredictor::kUpOrDownArrowButton:
          return false;
      }
    }();

    // Mouse down, touch down, and Enter key down mean that the user is already
    // activating the suggestion, i.e. the navigation is almost certain to
    // happen soon. On the other hand, up-or-down arrow key predictions have
    // lower confidence.
    const bool is_ahead_of_imminent_navigation = [&] {
      if (!features::IsDsePreload2AheadOfImminentNavigationEnabled()) {
        return false;
      }

      switch (navigation_predictor) {
        case omnibox::mojom::NavigationPredictor::kMouseDown:
        case omnibox::mojom::NavigationPredictor::kTouchDown:
        case omnibox::mojom::NavigationPredictor::kEnterKeyDown:
          return true;
        case omnibox::mojom::NavigationPredictor::kUpOrDownArrowButton:
          return false;
      }
    }();

    if (!pipelines_.contains(canonical_url)) {
      pipelines_.insert_or_assign(
          canonical_url,
          std::make_unique<SearchPreloadPipeline>(canonical_url));
    }
    pipelines_[canonical_url]->UpdateConfidence(GetWebContents(), predictor,
                                                100);
    return pipelines_[canonical_url]->StartPrefetch(
        GetWebContents(), search_preload_service, prefetch_url, predictor,
        no_vary_search_hint,
        /*is_navigation_likely=*/true, should_ignore_saver_modes,
        is_ahead_of_imminent_navigation);
  }();

  if (signal_result_prefetch.has_value()) {
    TRACE_EVENT("loading",
                "SearchPreloadPipelineManager::SignalResultOnPressPrefetch",
                "result", static_cast<int>(signal_result_prefetch.value()));
    base::UmaHistogramEnumeration(
        "Omnibox.DsePreload.SignalResult.OnPress.Prefetch",
        signal_result_prefetch.value());
  }

  return signal_result_prefetch ==
         SearchPreloadSignalResult::kPrefetchTriggered;
}

bool SearchPreloadPipelineManager::InvalidatePipelineForTesting(
    GURL canonical_url) {
  return static_cast<bool>(pipelines_.erase(canonical_url));
}
