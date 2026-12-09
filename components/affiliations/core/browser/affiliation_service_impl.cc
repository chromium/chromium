// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/affiliations/core/browser/affiliation_service_impl.h"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/default_clock.h"
#include "base/time/default_tick_clock.h"
#include "components/affiliations/core/browser/affiliation_backend.h"
#include "components/affiliations/core/browser/affiliation_fetcher_interface.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "services/network/public/cpp/network_connection_tracker.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/gurl.h"

namespace affiliations {

namespace {

const Facet* FindNonSynthesizedFacet(
    const std::vector<GroupedFacets>& groupings,
    const FacetURI& uri) {
  for (const auto& grouped_facets : groupings) {
    for (const auto& facet : grouped_facets.facets) {
      if (!facet.is_facet_synthesized && facet.uri == uri) {
        return &facet;
      }
    }
  }
  return nullptr;
}

FacetURI ConvertGURLToFacet(const GURL& url) {
  if (url.SchemeIs(url::kAndroidScheme)) {
    return FacetURI::FromPotentiallyInvalidSpec(url.possibly_invalid_spec());
  } else {
    // Path should be stripped before converting into FacetURI.
    return FacetURI::FromPotentiallyInvalidSpec(url.GetWithEmptyPath().spec());
  }
}

// Returns FacetURI corresponding to the top level domain of the `facet`, or an
// empty FacetURI when `facet` is an Android app, eTLD+1 can't be extracted, or
// `facet` is already a top level domain.
FacetURI GetFacetForTopLevelDomain(
    FacetURI facet,
    const base::flat_set<std::string>& psl_extension_list) {
  if (!facet.IsValidWebFacetURI()) {
    return FacetURI();
  }

  std::string top_domain = GetExtendedTopLevelDomain(
      GURL(facet.canonical_spec()), psl_extension_list);
  if (top_domain.empty()) {
    return FacetURI();
  }

  FacetURI result =
      FacetURI::FromPotentiallyInvalidSpec("https://" + top_domain);

  if (!result.is_valid() || result == facet) {
    return FacetURI();
  }

  return result;
}

}  // namespace

BASE_FEATURE(kCachePSLExtensions, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kFetchChangePasswordPatterns, base::FEATURE_ENABLED_BY_DEFAULT);

// FetchInfo keeps state for each request of `FetchChangePasswordURL()`.
struct AffiliationServiceImpl::FetchInfo {
  FetchInfo(const GURL& url,
            FacetURI facet,
            ChangePasswordUrlCallback result_callback)
      : requested_url(url),
        requested_facet(std::move(facet)),
        callback(std::move(result_callback)) {}

  FetchInfo(FetchInfo&& other) = default;

  FetchInfo& operator=(FetchInfo&& other) = default;

  ~FetchInfo() {
    // Check if the callback is still there. |FetchInfo| is moved into a
    // callback, so it can be gone by the time the destructor is called.
    if (callback) {
      // If a fetch is not possible, |AffiliationFetcherManager::Fetch| can
      // invoke its callback immediately. Posting a task here instead or
      // directly running it will prevent the caller of
      // |FetchChangePasswordURL| from unexpectedly receiving the result of
      // the callback during the execution of |FetchChangePasswordURL|.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
    }
  }

  std::optional<ChangePasswordUrlMatch> GetResult(
      const AffiliationFetcherInterface::ParsedFetchResponse& result,
      const base::flat_set<std::string>& psl_extension_list) const {
    GURL change_password_url = GetChangePasswordURL(result, psl_extension_list);
    if (change_password_url.is_empty()) {
      return std::nullopt;
    }
    return ChangePasswordUrlMatch(std::move(change_password_url),
                                  GetAffiliations(result), psl_extension_list);
  }

  std::vector<FacetURI> GetAffiliations(
      const AffiliationFetcherInterface::ParsedFetchResponse& result) const {
    for (const AffiliatedFacets& affiliated_facets : result.affiliations) {
      if (std::ranges::contains(affiliated_facets, requested_facet,
                                &Facet::uri)) {
        std::vector<FacetURI> uris;
        uris.reserve(affiliated_facets.size());
        for (const Facet& facet : affiliated_facets) {
          uris.push_back(facet.uri);
        }
        return base::flat_set<FacetURI>(std::move(uris)).extract();
      }
    }
    return {};
  }

  GURL GetChangePasswordURL(
      const AffiliationFetcherInterface::ParsedFetchResponse& result,
      const base::flat_set<std::string>& psl_extension_list) const {
    // Recompute candidate facets with the latest ePSL so a newly received ePSL
    // entry prevents falling back to an incorrectly computed parent domain.
    // It could still match based on the specific requested domain.
    const std::vector<FacetURI> candidate_facets =
        GetCandidateFacets(psl_extension_list);

    // If pattern matching is enabled, match the requested URL against patterns
    // on the requested facet. If this doesn't have patterns, it falls back to
    // the main domain (where the server normally attaches patterns).
    if (base::FeatureList::IsEnabled(kFetchChangePasswordPatterns)) {
      for (const FacetURI& facet_uri : candidate_facets) {
        const Facet* facet =
            FindNonSynthesizedFacet(result.groupings, facet_uri);
        if (facet && !facet->change_password_patterns.empty()) {
          for (const auto& pattern : facet->change_password_patterns) {
            if (RE2::FullMatch(requested_url.spec(), pattern.url_pattern_re2)) {
              return pattern.change_password_url;
            }
          }
          return GURL();
        }
      }
      return GURL();
    }

    for (const FacetURI& facet_uri : candidate_facets) {
      if (const Facet* facet =
              FindNonSynthesizedFacet(result.groupings, facet_uri)) {
        return facet->change_password_url;
      }
    }

    return GURL();
  }

  // The change password urls for the domain and its main domain (according to
  // ePSL) are requested from the affiliation service because the server cannot
  // do the main domain computation if given only the hash prefix. The password
  // change URL might be stored for the parent domain only.
  // This returns first the precise domain and then, maybe, the main domain.
  std::vector<FacetURI> GetCandidateFacets(
      const base::flat_set<std::string>& psl_extension_list) const {
    FacetURI main_domain =
        GetFacetForTopLevelDomain(requested_facet, psl_extension_list);
    if (main_domain.is_valid() && main_domain != requested_facet) {
      return {requested_facet, std::move(main_domain)};
    }
    return {requested_facet};
  }

  GURL requested_url;
  FacetURI requested_facet;
  // Callback is passed in FetchChangePasswordURL and is run to indicate the
  // fetch has finished or got canceled.
  ChangePasswordUrlCallback callback;
};

// TODO(crbug.com/40789139): Create the backend task runner in Init and stop
// passing it in the constructor.
AffiliationServiceImpl::AffiliationServiceImpl(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    scoped_refptr<base::SequencedTaskRunner> backend_task_runner)
    : url_loader_factory_(std::move(url_loader_factory)),
      backend_task_runner_(std::move(backend_task_runner)) {}

AffiliationServiceImpl::~AffiliationServiceImpl() = default;

void AffiliationServiceImpl::Init(
    network::NetworkConnectionTracker* network_connection_tracker,
    const base::FilePath& db_path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  fetcher_manager_ =
      std::make_unique<AffiliationFetcherManager>(url_loader_factory_);
  backend_ = std::make_unique<AffiliationBackend>(
      backend_task_runner_, base::DefaultClock::GetInstance(),
      base::DefaultTickClock::GetInstance());

  PostToBackend(&AffiliationBackend::Initialize, url_loader_factory_->Clone(),
                base::Unretained(network_connection_tracker), db_path);
}

void AffiliationServiceImpl::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (backend_) {
    backend_task_runner_->DeleteSoon(FROM_HERE, std::move(backend_));
  }
}

void AffiliationServiceImpl::FetchChangePasswordURL(
    const GURL& url,
    ChangePasswordUrlCallback callback) {
  FacetURI facet_uri = ConvertGURLToFacet(url);
  if (!facet_uri.is_valid()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
    return;
  }

  FetchInfo fetch_info(url, std::move(facet_uri), std::move(callback));
  auto facets_to_request = fetch_info.GetCandidateFacets(psl_extension_list_);

  AffiliationFetcherInterface::RequestInfo request_info =
      kChangePasswordUrlRequestInfo;
  request_info.fetch_patterns =
      base::FeatureList::IsEnabled(kFetchChangePasswordPatterns);

  fetcher_manager_->Fetch(
      facets_to_request, request_info,
      base::BindOnce(&AffiliationServiceImpl::OnFetchFinished,
                     weak_ptr_factory_.GetWeakPtr(), std::move(fetch_info)));
}

void AffiliationServiceImpl::OnFetchFinished(
    FetchInfo fetch_info,
    AffiliationFetcherInterface::FetchResult fetch_result) {
  std::optional<ChangePasswordUrlMatch> result;
  if (fetch_result.IsSuccessful()) {
    AffiliationFetcherInterface::ParsedFetchResponse& response =
        fetch_result.data.value();
    if (!response.psl_extensions.empty()) {
      // Always update with the latest ePSL from the server.
      psl_extension_list_ =
          base::flat_set<std::string>(std::move(response.psl_extensions));
    }
    result = fetch_info.GetResult(response, psl_extension_list_);
  }

  if (fetch_info.callback) {
    std::move(fetch_info.callback).Run(std::move(result));
  }
}

void AffiliationServiceImpl::GetAffiliationsAndBranding(
    const FacetURI& facet_uri,
    ResultCallback result_callback) {
  PostToBackend(&AffiliationBackend::GetAffiliationsAndBranding, facet_uri,
                std::move(result_callback),
                base::SequencedTaskRunner::GetCurrentDefault());
}

void AffiliationServiceImpl::Prefetch(const FacetURI& facet_uri,
                                      const base::Time& keep_fresh_until) {
  PostToBackend(&AffiliationBackend::Prefetch, facet_uri, keep_fresh_until);
}

void AffiliationServiceImpl::CancelPrefetch(
    const FacetURI& facet_uri,
    const base::Time& keep_fresh_until) {
  PostToBackend(&AffiliationBackend::CancelPrefetch, facet_uri,
                keep_fresh_until);
}

void AffiliationServiceImpl::KeepPrefetchForFacets(
    std::vector<FacetURI> facet_uris) {
  PostToBackend(&AffiliationBackend::KeepPrefetchForFacets,
                std::move(facet_uris));
}

void AffiliationServiceImpl::TrimUnusedCache(std::vector<FacetURI> facet_uris) {
  PostToBackend(&AffiliationBackend::TrimUnusedCache, std::move(facet_uris));
}

void AffiliationServiceImpl::GetGroupingInfo(std::vector<FacetURI> facet_uris,
                                             GroupsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // If `backend` is destroyed there is nothing to do.
  if (!backend_) {
    return;
  }

  backend_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&AffiliationBackend::GetGroupingInfo,
                     base::Unretained(backend_.get()), std::move(facet_uris)),
      std::move(callback));
}

void AffiliationServiceImpl::GetPSLExtensions(
    base::OnceCallback<void(std::vector<std::string>)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // If `backend` is destroyed there is nothing to do.
  if (!backend_) {
    return;
  }

  if (psl_extension_list_.empty() &&
      base::FeatureList::IsEnabled(kCachePSLExtensions)) {
    callback =
        base::BindOnce(&AffiliationServiceImpl::OnPSLExtensionsLoaded,
                       weak_ptr_factory_.GetWeakPtr(), std::move(callback));
  }

  backend_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&AffiliationBackend::GetPSLExtensions,
                     base::Unretained(backend_.get())),
      std::move(callback));
}

void AffiliationServiceImpl::UpdateAffiliationsAndBranding(
    const std::vector<FacetURI>& facets,
    base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(backend_);
  auto callback_in_main_sequence =
      base::BindOnce(base::IgnoreResult(&base::TaskRunner::PostTask),
                     base::SequencedTaskRunner::GetCurrentDefault(), FROM_HERE,
                     std::move(callback));
  backend_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&AffiliationBackend::UpdateAffiliationsAndBranding,
                     base::Unretained(backend_.get()), facets,
                     std::move(callback_in_main_sequence)));
}

void AffiliationServiceImpl::RegisterSource(
    std::unique_ptr<AffiliationSource> source) {
  prefetcher_.RegisterSource(std::move(source));
}

void AffiliationServiceImpl::OnPSLExtensionsLoaded(
    base::OnceCallback<void(std::vector<std::string>)> callback,
    std::vector<std::string> psl_extensions) {
  // Guard against a race condition. This method is only called if the
  // local copy was empty a few milliseconds ago. But the data from
  // the local DB can be a bit stale (typically refreshed daily, usually that's
  // good enough). If there's already data in here, it can be from fetching
  // the Change Password URL and that requests a fresh ePSL from the server. So
  // let's not overwrite it with stale data.
  if (psl_extension_list_.empty()) {
    psl_extension_list_ = base::flat_set<std::string>(psl_extensions);
  }
  std::move(callback).Run(std::move(psl_extensions));
}

base::WeakPtr<AffiliationService> AffiliationServiceImpl::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace affiliations
