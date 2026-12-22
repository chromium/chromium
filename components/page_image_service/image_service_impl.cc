// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_image_service/image_service_impl.h"

#include <algorithm>
#include <string>
#include <string_view>

#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "components/google/core/common/google_util.h"
#include "components/omnibox/browser/autocomplete_scheme_classifier.h"
#include "components/optimization_guide/core/hints/hints_fetcher.h"
#include "components/optimization_guide/core/hints/optimization_guide_decider.h"
#include "components/optimization_guide/proto/common_types.pb.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/optimization_guide/proto/salient_image_metadata.pb.h"
#include "components/page_image_service/image_service_consent_helper.h"
#include "components/page_image_service/metrics_util.h"
#include "components/page_image_service/suggest_entity_image_url_fetcher.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "url/url_constants.h"

namespace page_image_service {

namespace {

// Fulfills all `callbacks` with `result`.
void FulfillAllCallbacks(std::vector<ImageService::ResultCallback> callbacks,
                         const GURL& result) {
  for (auto& callback : callbacks) {
    std::move(callback).Run(result);
  }
}

// Returns true if `template_url` is an eligible search engine for Suggest
// entity image lookups. Rejects built-in starter pack scopes (e.g. `@aimode`),
// unconsented OSDD engines (`is_active == kUnspecified`, `prepopulate_id ==
// 0`), and user-deactivated engines (`is_active == kFalse`), while allowing the
// default search provider, active prepopulated engines, and user-activated
// custom engines.
bool IsEligibleForSuggestBackend(
    const TemplateURL& template_url,
    const TemplateURLService& template_url_service) {
  if (template_url.starter_pack_id() !=
      template_url_starter_pack_data::StarterPackId::kNone) {
    return false;
  }
  if (&template_url == template_url_service.GetDefaultSearchProvider()) {
    return true;
  }
  return template_url.is_active() != TemplateURLData::ActiveStatus::kFalse &&
         template_url.CanBeUsedForKeywordMatching(/*is_off_the_record=*/false);
}

// Returns true if `url` is a valid standard-port HTTPS Google domain URL with
// no non-`www` subdomain.
bool IsGoogleHttpsUrl(const GURL& url) {
  return url.is_valid() && url.SchemeIs(url::kHttpsScheme) &&
         google_util::IsGoogleDomainUrl(
             url, google_util::DISALLOW_SUBDOMAIN,
             google_util::DISALLOW_NON_STANDARD_PORTS);
}

// Returns true if `template_url`'s concrete Suggest endpoint for `search_query`
// is a Google HTTPS endpoint safe to send the user's search terms to.
// `SuggestEntityImageURLFetcher::Start()` fetches this exact `EndpointUrl`, so
// validating it blocks both spoofed templates and `{searchTerms}`
// host-injection templates.
bool IsGoogleSuggestEndpoint(const TemplateURL& template_url,
                             const SearchTermsData& search_terms_data,
                             std::u16string_view search_query) {
  return IsGoogleHttpsUrl(SuggestEntityImageURLFetcher::EndpointUrl(
      template_url, search_terms_data, search_query));
}

// Returns true if `search_metadata` represents an eligible Google SRP visit
// whose Suggest endpoint is safe to query for entity images.
bool CanUseSuggestBackend(
    const TemplateURLService& template_url_service,
    const TemplateURLService::SearchMetadata& search_metadata) {
  const TemplateURL* template_url = search_metadata.template_url;
  if (!template_url) {
    return false;
  }
  const SearchTermsData& search_terms_data =
      template_url_service.search_terms_data();
  return template_url->GetEngineType(search_terms_data) ==
             SEARCH_ENGINE_GOOGLE &&
         IsEligibleForSuggestBackend(*template_url, template_url_service) &&
         IsGoogleSuggestEndpoint(*template_url, search_terms_data,
                                 search_metadata.search_terms);
}

}  // namespace

ImageServiceImpl::ImageServiceImpl(
    TemplateURLService* template_url_service,
    RemoteSuggestionsService* remote_suggestions_service,
    optimization_guide::OptimizationGuideDecider* opt_guide,
    syncer::SyncService* sync_service,
    std::unique_ptr<AutocompleteSchemeClassifier>
        autocomplete_scheme_classifier)
    : template_url_service_(template_url_service),
      remote_suggestions_service_(remote_suggestions_service),
      opt_guide_(opt_guide),
      history_consent_helper_(std::make_unique<ImageServiceConsentHelper>(
          sync_service,
          syncer::DataType::HISTORY_DELETE_DIRECTIVES)),
      bookmarks_consent_helper_(std::make_unique<ImageServiceConsentHelper>(
          sync_service,
          syncer::DataType::BOOKMARKS)),
      autocomplete_scheme_classifier_(
          std::move(autocomplete_scheme_classifier)) {}

ImageServiceImpl::OptGuideRequest::OptGuideRequest() = default;
ImageServiceImpl::OptGuideRequest::~OptGuideRequest() = default;
ImageServiceImpl::OptGuideRequest::OptGuideRequest(OptGuideRequest&& other) =
    default;

ImageServiceImpl::OptGuideClientState::OptGuideClientState() = default;
ImageServiceImpl::OptGuideClientState::OptGuideClientState(
    OptGuideClientState&&) = default;
ImageServiceImpl::OptGuideClientState&
ImageServiceImpl::OptGuideClientState::operator=(OptGuideClientState&&) =
    default;
ImageServiceImpl::OptGuideClientState::~OptGuideClientState() = default;

ImageServiceImpl::~ImageServiceImpl() = default;

base::WeakPtr<ImageService> ImageServiceImpl::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void ImageServiceImpl::FetchImageFor(mojom::ClientId client_id,
                                     const GURL& page_url,
                                     const mojom::Options& options,
                                     ResultCallback callback) {
  GetConsentToFetchImage(
      client_id,
      base::BindOnce(&ImageServiceImpl::OnConsentResult, weak_factory_.GetWeakPtr(),
                     client_id, page_url, options, std::move(callback)));
}

void ImageServiceImpl::GetConsentToFetchImage(
    mojom::ClientId client_id,
    base::OnceCallback<void(PageImageServiceConsentStatus)> callback) {
  switch (client_id) {
    case mojom::ClientId::Journeys:
    case mojom::ClientId::JourneysSidePanel:
    case mojom::ClientId::HistoryEmbeddings:
    case mojom::ClientId::ContextHubTopics:
    case mojom::ClientId::NtpQuests:
    case mojom::ClientId::NtpTabResumption: {
      return history_consent_helper_->EnqueueRequest(std::move(callback),
                                                     client_id);
    }
    case mojom::ClientId::NtpRealbox:
      // TODO(b/244507194): Figure out consent story for NTP realbox case.
      return std::move(callback).Run(PageImageServiceConsentStatus::kFailure);
    case mojom::ClientId::Bookmarks: {
      return bookmarks_consent_helper_->EnqueueRequest(std::move(callback),
                                                       client_id);
    }
  }
}

void ImageServiceImpl::OnConsentResult(mojom::ClientId client_id,
                                   const GURL& page_url,
                                   const mojom::Options& options,
                                   ResultCallback callback,
                                   PageImageServiceConsentStatus status) {
  base::UmaHistogramEnumeration(kConsentStatusHistogramName, status);
  base::UmaHistogramEnumeration(std::string(kConsentStatusHistogramName) + "." +
                                    ClientIdToString(client_id),
                                status);

  if (status != PageImageServiceConsentStatus::kSuccess) {
    return std::move(callback).Run(GURL());
  }

  if (options.suggest_images && template_url_service_ &&
      remote_suggestions_service_) {
    auto search_metadata =
        template_url_service_->ExtractSearchMetadata(page_url);
    // Fetch entity-keyed images for Google SRP visits only, because only
    // Google SRP visits can expect to have a reasonable entity from Google
    // Suggest. Also require an eligible engine and a Google HTTPS suggest
    // endpoint so inactive/unconsented or spoofed engines cannot exfiltrate
    // search queries.
    if (search_metadata &&
        CanUseSuggestBackend(*template_url_service_, *search_metadata)) {
      UmaHistogramEnumerationForClient(
          kBackendHistogramName, PageImageServiceBackend::kSuggest, client_id);
      return FetchSuggestImage(search_metadata->template_url,
                               template_url_service_->search_terms_data(),
                               client_id,
                               /*search_query=*/search_metadata->search_terms,
                               /*entity_id=*/"", std::move(callback));
    }
  }

  if (options.optimization_guide_images && opt_guide_) {
    UmaHistogramEnumerationForClient(
        kBackendHistogramName, PageImageServiceBackend::kOptimizationGuide,
        client_id);
    return FetchOptimizationGuideImage(client_id, page_url,
                                       std::move(callback));
  }

  UmaHistogramEnumerationForClient(kBackendHistogramName,
                                   PageImageServiceBackend::kNoValidBackend,
                                   client_id);
  std::move(callback).Run(GURL());
}

void ImageServiceImpl::FetchSuggestImage(const TemplateURL* template_url,
                                     const SearchTermsData& search_terms_data,
                                     mojom::ClientId client_id,
                                     const std::u16string& search_query,
                                     const std::string& entity_id,
                                     ResultCallback callback) {
  auto fetcher = std::make_unique<SuggestEntityImageURLFetcher>(
      *autocomplete_scheme_classifier_, client_id, search_query, entity_id);

  auto* fetcher_raw_ptr = fetcher.get();
  pending_suggest_fetchers_.push_back(std::move(fetcher));
  fetcher_raw_ptr->Start(
      template_url, search_terms_data, remote_suggestions_service_,
      base::BindOnce(&ImageServiceImpl::OnSuggestImageFetched,
                     weak_factory_.GetWeakPtr(),
                     base::Unretained(fetcher_raw_ptr), std::move(callback)));
}

void ImageServiceImpl::OnSuggestImageFetched(
    SuggestEntityImageURLFetcher* fetcher,
    ResultCallback callback,
    const GURL& image_url) {
  // The callback may destroy this service, so release the completed fetcher
  // while its scheme classifier is still alive and do not access members after
  // running the callback.
  CHECK_EQ(std::erase_if(pending_suggest_fetchers_,
                         [fetcher](const auto& pending) {
                           return pending.get() == fetcher;
                         }),
           1u);
  std::move(callback).Run(image_url);
}

void ImageServiceImpl::FetchOptimizationGuideImage(mojom::ClientId client_id,
                                               const GURL& page_url,
                                               ResultCallback callback) {
  DCHECK(opt_guide_) << "FetchOptimizationGuideImage is never called when "
                        "opt_guide_ is nullptr.";

  OptGuideClientState& client_state = opt_guide_client_states_[client_id];
  OptGuideRequest request;
  request.url = page_url;
  request.callback = std::move(callback);
  client_state.unsent_requests.push_back(std::move(request));

  if (client_state.unsent_requests.size() >=
      optimization_guide::HintsFetcher::kMaxUrls) {
    // Resetting the timer also cancels the timer callback.
    client_state.timer.reset();
    ProcessAllBatchedOptimizationGuideRequests(client_id);
  } else if (client_state.unsent_requests.size() == 1U) {
    // Otherwise, if we just enqueued our FIRST request, then kick off a timer
    // to flush the queue. One millisecond is a long enough time in CPU time.
    client_state.timer = std::make_unique<base::OneShotTimer>();
    client_state.timer->Start(
        FROM_HERE, kOptimizationGuideBatchingTimeout,
        base::BindOnce(
            &ImageServiceImpl::ProcessAllBatchedOptimizationGuideRequests,
            weak_factory_.GetWeakPtr(), client_id));
  }
}

void ImageServiceImpl::ProcessAllBatchedOptimizationGuideRequests(
    mojom::ClientId client_id) {
  optimization_guide::proto::RequestContext request_context;
  switch (client_id) {
    case mojom::ClientId::Journeys:
    case mojom::ClientId::JourneysSidePanel:
    case mojom::ClientId::HistoryEmbeddings: {
      request_context = optimization_guide::proto::CONTEXT_JOURNEYS;
      break;
    }
    case mojom::ClientId::ContextHubTopics: {
      request_context = optimization_guide::proto::CONTEXT_CONTEXT_HUB;
      break;
    }
    case mojom::ClientId::NtpQuests:
    case mojom::ClientId::NtpRealbox:
    case mojom::ClientId::NtpTabResumption: {
      request_context = optimization_guide::proto::CONTEXT_NEW_TAB_PAGE;
      break;
    }
    case mojom::ClientId::Bookmarks: {
      request_context = optimization_guide::proto::CONTEXT_BOOKMARKS;
      break;
    }
  }

  OptGuideClientState& client_state = opt_guide_client_states_[client_id];
  if (client_state.unsent_requests.empty()) {
    return;
  }

  // Generate a list of URLs to request in this batch and move the unsent
  // requests to the sent vector.
  std::vector<GURL> urls;
  urls.reserve(client_state.unsent_requests.size());
  client_state.sent_requests.reserve(client_state.sent_requests.size() +
                                     client_state.unsent_requests.size());
  for (auto& request : client_state.unsent_requests) {
    urls.push_back(request.url);
    client_state.sent_requests.push_back(std::move(request));
  }
  client_state.unsent_requests.clear();

  opt_guide_->CanApplyOptimizationOnDemand(
      urls, {optimization_guide::proto::OptimizationType::SALIENT_IMAGE},
      request_context,
      base::BindRepeating(&ImageServiceImpl::OnOptimizationGuideImageFetched,
                          weak_factory_.GetWeakPtr(), client_id));
}

void ImageServiceImpl::OnOptimizationGuideImageFetched(
    mojom::ClientId client_id,
    const GURL& url,
    const base::flat_map<
        optimization_guide::proto::OptimizationType,
        optimization_guide::OptimizationGuideDecisionWithMetadata>& decisions) {
  // Extract all waiting callbacks matching `url` to `matching_callbacks`.
  std::vector<ResultCallback> matching_callbacks;
  {
    std::vector<OptGuideRequest>& sent_requests =
        opt_guide_client_states_[client_id].sent_requests;
    // Take over the existing whole list via a swap.
    std::vector<OptGuideRequest> all_requests;
    std::swap(all_requests, sent_requests);

    // Steal the matching callbacks, pushing back the other pending requests
    // back to the original list.
    for (auto& request : all_requests) {
      if (request.url == url) {
        matching_callbacks.push_back(std::move(request.callback));
      } else {
        sent_requests.push_back(std::move(request));
      }
    }
  }

  auto iter = decisions.find(optimization_guide::proto::SALIENT_IMAGE);
  if (iter == decisions.end()) {
    UmaHistogramEnumerationForClient(
        kBackendOptimizationGuideResultHistogramName,
        PageImageServiceResult::kResponseMissing, client_id);
    return FulfillAllCallbacks(std::move(matching_callbacks), GURL());
  }

  optimization_guide::OptimizationGuideDecisionWithMetadata decision =
      iter->second;
  if (decision.decision !=
      optimization_guide::OptimizationGuideDecision::kTrue) {
    UmaHistogramEnumerationForClient(
        kBackendOptimizationGuideResultHistogramName,
        PageImageServiceResult::kNoImage, client_id);
    return FulfillAllCallbacks(std::move(matching_callbacks), GURL());
  }
  if (!decision.metadata.any_metadata().has_value()) {
    UmaHistogramEnumerationForClient(
        kBackendOptimizationGuideResultHistogramName,
        PageImageServiceResult::kResponseMalformed, client_id);
    return FulfillAllCallbacks(std::move(matching_callbacks), GURL());
  }

  auto parsed_any = optimization_guide::ParsedAnyMetadata<
      optimization_guide::proto::SalientImageMetadata>(
      decision.metadata.any_metadata().value());
  if (!parsed_any) {
    UmaHistogramEnumerationForClient(
        kBackendOptimizationGuideResultHistogramName,
        PageImageServiceResult::kResponseMalformed, client_id);
    return FulfillAllCallbacks(std::move(matching_callbacks), GURL());
  }

  // Look through the metadata, returning the first valid image URL.
  auto salient_image_metadata = *parsed_any;
  for (const auto& thumbnail : salient_image_metadata.thumbnails()) {
    if (thumbnail.has_image_url()) {
      GURL image_url(thumbnail.image_url());
      if (image_url.is_valid() && image_url.SchemeIs(url::kHttpsScheme)) {
        UmaHistogramEnumerationForClient(
            kBackendOptimizationGuideResultHistogramName,
            PageImageServiceResult::kSuccess, client_id);
        return FulfillAllCallbacks(std::move(matching_callbacks), image_url);
      }
    }
  }

  // Fail if we can't find any.
  UmaHistogramEnumerationForClient(kBackendOptimizationGuideResultHistogramName,
                                   PageImageServiceResult::kResponseMalformed,
                                   client_id);
  return FulfillAllCallbacks(std::move(matching_callbacks), GURL());
}

}  // namespace page_image_service
