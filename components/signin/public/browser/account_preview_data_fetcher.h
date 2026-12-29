// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_DATA_FETCHER_H_
#define COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_DATA_FETCHER_H_

#include <memory>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/elapsed_timer.h"
#include "base/version_info/channel.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/browser/account_preview_data.h"
#include "components/signin/public/identity_manager/access_token_fetcher.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "url/gurl.h"

namespace network {
class SharedURLLoaderFactory;
class SimpleURLLoader;
}  // namespace network

namespace signin {

class IdentityManager;

// Test and production exposed list of data types restricted for the statistics
// API.
inline constexpr syncer::DataType kRequestedDataTypes[] = {
    syncer::PASSWORDS,    syncer::BOOKMARKS,
    syncer::AUTOFILL,     syncer::AUTOFILL_WALLET_METADATA,
    syncer::READING_LIST,
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    syncer::EXTENSIONS,
#endif
};

// Legacy list of data types requested when
// `switches::kEnableAccountPreviewDataFetchOptimizations` or
// `switches::kAccountPreviewDataReducedTypes` is disabled.
inline constexpr syncer::DataType kLegacyRequestedDataTypes[] = {
    syncer::AUTOFILL,     syncer::BOOKMARKS,
    syncer::PREFERENCES,  syncer::THEMES,
    syncer::PASSWORDS,    syncer::EXTENSIONS,
    syncer::APPS,         syncer::SESSIONS,
    syncer::DEVICE_INFO,  syncer::AUTOFILL_WALLET_METADATA,
    syncer::READING_LIST, syncer::AUTOFILL_WALLET_CREDENTIAL,
};

// Returns the list of data types to request from the statistics API and record
// metrics for, based on
// `switches::kEnableAccountPreviewDataFetchOptimizations` and
// `switches::kAccountPreviewDataReducedTypes`.
base::span<const syncer::DataType> GetRequestedDataTypes();

// Helper class to fetch account preview data from the Sync Preview API.
// Fetches both statistics and entities previews in parallel (after acquiring a
// SyncPreview OAuth token for the input account). Once both fetches complete,
// the provided callback is invoked with the account preview data.
// If the token acquisition or any network request fails or if the response
// format is unexpected, the callback is invoked with no data (std::nullopt).
// The fetching only starts when Start() is called.
class AccountPreviewDataFetcher {
 public:
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(AccountPreviewDataFetchState)
  enum class FetchState {
    kRequested = 0,
    kEntityPreviewHasResult = 1,
    kEntityPreviewEmptyResult = 2,
    kStatisticsHasResult = 3,
    kStatisticsEmptyResult = 4,
    // Recorded when at least one requested endpoint succeeded (including when
    // only partial results were obtained).
    kCompletedWithResults = 5,
    // Recorded when all requested endpoints failed.
    kCompletedWithoutResults = 6,
    // Recorded in addition to `kCompletedWithResults` when at least one
    // requested endpoint succeeded and at least one failed.
    kCompletedWithPartialResults = 7,
    kMaxValue = kCompletedWithPartialResults,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountPreviewDataFetchState)

  using FetchCompleteCallback =
      base::OnceCallback<void(const GaiaId&,
                              std::optional<AccountPreviewData>,
                              bool hit_429_error)>;

  AccountPreviewDataFetcher(
      const GaiaId& gaia_id,
      IdentityManager* identity_manager,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      version_info::Channel channel,
      base::flat_set<std::string> current_device_cache_guids,
      FetchCompleteCallback callback);
  ~AccountPreviewDataFetcher();

  void Start();
  bool is_started() const { return is_started_; }

  // Shared with `AccountPreviewDataServiceImpl::MaybePreconnectSockets()` so
  // preconnected sockets and actual requests use the same privacy mode in the
  // socket pool key.
  static constexpr auto kCredentialsMode =
      network::mojom::CredentialsMode::kOmit;

  static net::NetworkTrafficAnnotationTag GetTrafficAnnotation();
  static GURL GetBaseUrlForChannel(version_info::Channel channel);
  static GURL GetStatsUrlForChannel(version_info::Channel channel);
  static GURL GetPreviewsUrlForChannel(version_info::Channel channel);

  void SetOnFetchCompletedForTesting(base::OnceClosure closure);

 private:
  void OnAccessTokenReceived(GoogleServiceAuthError error,
                             AccessTokenInfo token_info);
  void StartNetworkRequests(const std::string& access_token);
  void OnStatsFetchCompleted(std::optional<std::string> response_body);
  void OnPreviewsFetchCompleted(std::optional<std::string> response_body);
  void OnFetchCompleted(std::vector<bool> results);
  void CompleteFetch();
  void RunCallback();

  const GaiaId gaia_id_;
  const raw_ptr<IdentityManager> identity_manager_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  const version_info::Channel channel_;
  const base::flat_set<std::string> current_device_cache_guids_;
  FetchCompleteCallback callback_;

  std::unique_ptr<AccessTokenFetcher> token_fetcher_;
  std::unique_ptr<network::SimpleURLLoader> stats_url_loader_;
  std::unique_ptr<network::SimpleURLLoader> previews_url_loader_;

  // Starts as empty but valid structure, may be invalidated if all the
  // responses from the API calls are malformed or failed.
  std::optional<AccountPreviewData> fetched_data_ = AccountPreviewData();
  base::RepeatingCallback<void(bool)> barrier_callback_;

  bool is_started_ = false;
  bool hit_429_error_ = false;
  std::optional<base::ElapsedTimer> fetch_timer_;
  std::optional<base::ElapsedTimer> network_fetch_timer_;

  base::OnceClosure on_fetch_completed_for_testing_;

  base::WeakPtrFactory<AccountPreviewDataFetcher> weak_ptr_factory_{this};
};

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_DATA_FETCHER_H_
