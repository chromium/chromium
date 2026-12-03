// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/private_verification_tokens/private_verification_tokens_service.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/private_verification_tokens/common/privacy_pass_athm_batch_request.h"
#include "components/private_verification_tokens/common/private_verification_tokens_features.h"
#include "components/private_verification_tokens/common/private_verification_tokens_issuer_config.h"
#include "components/private_verification_tokens/common/private_verification_tokens_metrics.h"
#include "components/private_verification_tokens/common/private_verification_tokens_parameters.h"
#include "components/private_verification_tokens/common/private_verification_tokens_store.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/browser_thread.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

const base::FilePath::CharType kDatabaseName[] =
    FILE_PATH_LITERAL("PrivateVerificationTokens");

using private_verification_tokens::PrivacyPassAthmBatchRequestError;
using private_verification_tokens::PrivateVerificationTokensStore;
using private_verification_tokens::TryGetTokensError;

const char* PrivacyPassAthmBatchRequestErrorToString(
    PrivacyPassAthmBatchRequestError error) {
  switch (error) {
    case PrivacyPassAthmBatchRequestError::kInvalidBatchSize:
      return "kInvalidBatchSize";
    case PrivacyPassAthmBatchRequestError::kInvalidBucketCount:
      return "kInvalidBucketCount";
    case PrivacyPassAthmBatchRequestError::kClientRequestGenerationFailed:
      return "kClientRequestGenerationFailed";
    case PrivacyPassAthmBatchRequestError::kAlreadyFinalized:
      return "kAlreadyFinalized";
    case PrivacyPassAthmBatchRequestError::kInvalidResponseBodyLength:
      return "kInvalidResponseBodyLength";
    case PrivacyPassAthmBatchRequestError::kClientFinalizeFailed:
      return "kClientFinalizeFailed";
  }
}

const char* TryGetTokensErrorToString(TryGetTokensError error) {
  switch (error) {
    case TryGetTokensError::kNetNotOk:
      return "kNetNotOk";
    case TryGetTokensError::kNullResponse:
      return "kNullResponse";
  }
}

const char kOtrIssuerTrackerKey[] = "PrivateVerificationTokensOtrTracker";

class OtrIssuerTracker : public base::SupportsUserData::Data {
 public:
  std::set<url::Origin> issuers;
};

OtrIssuerTracker* GetOrCreateOtrTracker(Profile* profile) {
  OtrIssuerTracker* tracker = static_cast<OtrIssuerTracker*>(
      profile->GetUserData(kOtrIssuerTrackerKey));
  if (!tracker) {
    auto new_tracker = std::make_unique<OtrIssuerTracker>();
    tracker = new_tracker.get();
    profile->SetUserData(kOtrIssuerTrackerKey, std::move(new_tracker));
  }
  return tracker;
}

}  // namespace

namespace private_verification_tokens {

PrivateVerificationTokensTokenParsingResult MapTryGetTokensErrorToParsingResult(
    TryGetTokensError error) {
  switch (error) {
    case TryGetTokensError::kNullResponse:
      return PrivateVerificationTokensTokenParsingResult::kNullResponse;
    case TryGetTokensError::kNetNotOk:
      return PrivateVerificationTokensTokenParsingResult::kNetError;
  }
  NOTREACHED();
}

PrivateVerificationTokensTokenParsingResult MapPrivacyPassErrorToParsingResult(
    PrivacyPassAthmBatchRequestError error) {
  switch (error) {
    case PrivacyPassAthmBatchRequestError::kInvalidBatchSize:
      return PrivateVerificationTokensTokenParsingResult::kInvalidBatchSize;
    case PrivacyPassAthmBatchRequestError::kInvalidBucketCount:
      return PrivateVerificationTokensTokenParsingResult::kInvalidBucketCount;
    case PrivacyPassAthmBatchRequestError::kClientRequestGenerationFailed:
      return PrivateVerificationTokensTokenParsingResult::
          kClientRequestGenerationFailed;
    case PrivacyPassAthmBatchRequestError::kAlreadyFinalized:
      return PrivateVerificationTokensTokenParsingResult::kAlreadyFinalized;
    case PrivacyPassAthmBatchRequestError::kInvalidResponseBodyLength:
      return PrivateVerificationTokensTokenParsingResult::
          kInvalidResponseBodyLength;
    case PrivacyPassAthmBatchRequestError::kClientFinalizeFailed:
      return PrivateVerificationTokensTokenParsingResult::kClientFinalizeFailed;
  }
  NOTREACHED();
}

}  // namespace private_verification_tokens

// static
std::unique_ptr<PrivateVerificationTokensService>
PrivateVerificationTokensService::Create(
    const base::FilePath& data_directory,
    HostContentSettingsMap* host_content_settings_map,
    TemplateURLService* template_url_service,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

  if (data_directory.empty()) {
    return nullptr;
  }
  auto service = base::WrapUnique(new PrivateVerificationTokensService(
      host_content_settings_map, template_url_service,
      std::move(url_loader_factory)));
  base::FilePath db_path = data_directory.Append(kDatabaseName);

  auto store = PrivateVerificationTokensStore::Create(
      db_path,
      base::BindOnce(&PrivateVerificationTokensService::OnStoreInitialized,
                     service->weak_ptr_factory_.GetWeakPtr()));

  if (!store) {
    return nullptr;
  }

  service->store_ = std::move(store);
  return service;
}

PrivateVerificationTokensService::PrivateVerificationTokensService(
    HostContentSettingsMap* host_content_settings_map,
    TemplateURLService* template_url_service,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory)
    : host_content_settings_map_(host_content_settings_map),
      template_url_service_(template_url_service),
      url_loader_factory_(std::move(url_loader_factory)) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
}

PrivateVerificationTokensService::~PrivateVerificationTokensService() = default;

void PrivateVerificationTokensService::Shutdown() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (is_shutting_down_) {
    return;
  }
  is_shutting_down_ = true;
  proxy_refresh_timer_.Stop();
  for (auto& observer : observers_) {
    observer.OnShutdown();
  }
  auto operations = std::move(pending_operations_);
  for (auto& operation : operations) {
    std::move(operation).Run();
  }
  active_fetchers_.clear();
  url_loader_factory_.reset();
  store_ = nullptr;
}

void PrivateVerificationTokensService::AddObserver(Observer* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  observers_.AddObserver(observer);
}

void PrivateVerificationTokensService::RemoveObserver(Observer* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  observers_.RemoveObserver(observer);
}

bool PrivateVerificationTokensService::is_initialized() const {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  return store_ && store_->is_initialized();
}

bool PrivateVerificationTokensService::IsAntiAbuseEnabled(
    const url::Origin& issuer) const {
  if (!host_content_settings_map_) {
    return true;
  }
  ContentSetting setting = host_content_settings_map_->GetContentSetting(
      issuer.GetURL(), issuer.GetURL(), ContentSettingsType::ANTI_ABUSE);
  return setting != CONTENT_SETTING_BLOCK;
}

bool PrivateVerificationTokensService::IsSearchEngineSameOrigin(
    const url::Origin& issuer) const {
  if (!template_url_service_) {
    return false;
  }
  url::Origin dse_origin =
      template_url_service_->GetDefaultSearchProviderOrigin();
  return !dse_origin.opaque() && dse_origin == issuer;
}

bool PrivateVerificationTokensService::IsIssuerAllowed(
    const url::Origin& issuer) const {
  return IsAntiAbuseEnabled(issuer) && IsSearchEngineSameOrigin(issuer);
}

void PrivateVerificationTokensService::StoreTokens(
    std::vector<private_verification_tokens::PrivateVerificationTokensToken>
        tokens,
    base::OnceClosure callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (is_shutting_down_) {
    std::move(callback).Run();
    return;
  }

  if (!is_initialized()) {
    pending_operations_.push_back(
        base::BindOnce(&PrivateVerificationTokensService::StoreTokens,
                       weak_ptr_factory_.GetWeakPtr(), std::move(tokens),
                       std::move(callback)));
    return;
  }

  std::erase_if(
      tokens,
      [this](const private_verification_tokens::PrivateVerificationTokensToken&
                 token) { return !IsIssuerAllowed(token.issuer()); });

  if (tokens.empty()) {
    std::move(callback).Run();
    return;
  }

  CHECK(store_);
  store_->StoreTokens(
      std::move(tokens),
      base::BindOnce(
          [](base::WeakPtr<PrivateVerificationTokensService> service,
             base::OnceClosure callback) {
            if (service) {
              for (auto& observer : service->observers_) {
                observer.OnTokensStored();
              }
            }
            if (callback) {
              std::move(callback).Run();
            }
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void PrivateVerificationTokensService::GetTokenIssuers(
    base::OnceCallback<void(std::vector<url::Origin>)> callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (is_shutting_down_) {
    std::move(callback).Run({});
    return;
  }

  if (!is_initialized()) {
    pending_operations_.push_back(
        base::BindOnce(&PrivateVerificationTokensService::GetTokenIssuers,
                       weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
    return;
  }

  std::vector<url::Origin> issuers;
  CHECK(store_);
  const std::map<url::Origin, private_verification_tokens::TokenWithId>&
      tokens = store_->tokens();
  issuers.reserve(tokens.size());
  for (const auto& [issuer, unused] : tokens) {
    issuers.push_back(issuer);
  }
  std::move(callback).Run(std::move(issuers));
}

void PrivateVerificationTokensService::GetAllTokens(
    base::OnceCallback<
        void(std::vector<private_verification_tokens::TokenWithId>)> callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (is_shutting_down_) {
    std::move(callback).Run({});
    return;
  }

  if (!is_initialized()) {
    pending_operations_.push_back(
        base::BindOnce(&PrivateVerificationTokensService::GetAllTokens,
                       weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
    return;
  }

  CHECK(store_);
  store_->GetAllTokens(std::move(callback));
}

void PrivateVerificationTokensService::DeleteTokens(
    base::Time delete_begin,
    base::Time delete_end,
    base::OnceClosure callback,
    std::optional<std::vector<url::Origin>> issuers) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if ((issuers.has_value() && issuers->empty()) || is_shutting_down_) {
    std::move(callback).Run();
    return;
  }

  if (!is_initialized()) {
    pending_operations_.push_back(
        base::BindOnce(&PrivateVerificationTokensService::DeleteTokens,
                       weak_ptr_factory_.GetWeakPtr(), delete_begin, delete_end,
                       std::move(callback), std::move(issuers)));
    return;
  }

  CHECK(store_);
  store_->DeleteTokens(
      delete_begin, delete_end, std::move(issuers),
      base::BindOnce(
          [](base::WeakPtr<PrivateVerificationTokensService> service,
             base::OnceClosure callback) {
            if (service) {
              for (auto& observer : service->observers_) {
                observer.OnTokensDeleted();
              }
            }
            if (callback) {
              std::move(callback).Run();
            }
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void PrivateVerificationTokensService::DeleteTokensByFilter(
    base::Time delete_begin,
    base::Time delete_end,
    base::RepeatingCallback<bool(const blink::StorageKey&)> storage_key_filter,
    base::OnceClosure callback) {
  // Since this method is composed of the other methods in this service, which
  // handle uninitialized/pending state, we don't need to check and queue these
  // calls up here.
  if (storage_key_filter.is_null()) {
    DeleteTokens(delete_begin, delete_end, std::move(callback), std::nullopt);
    return;
  }
  base::OnceCallback<std::vector<url::Origin>(std::vector<url::Origin>)>
      apply_filter_cb = base::BindOnce(
          [](base::RepeatingCallback<bool(const blink::StorageKey&)>
                 storage_key_filter,
             std::vector<url::Origin> issuers) {
            std::erase_if(issuers, [storage_key_filter](url::Origin issuer) {
              return !storage_key_filter.Run(
                  blink::StorageKey::CreateFirstParty(issuer));
            });
            return issuers;
          },
          storage_key_filter);

  GetTokenIssuers(
      std::move(apply_filter_cb)
          .Then(base::BindOnce(&PrivateVerificationTokensService::DeleteTokens,
                               weak_ptr_factory_.GetWeakPtr(), delete_begin,
                               delete_end, std::move(callback))));
}

void PrivateVerificationTokensService::MaybeFetchTokens(
    const GURL& request_url,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (is_shutting_down_ || !url_loader_factory) {
    return;
  }

  if (!is_initialized()) {
    pending_operations_.push_back(
        base::BindOnce(&PrivateVerificationTokensService::MaybeFetchTokens,
                       weak_ptr_factory_.GetWeakPtr(), request_url,
                       std::move(url_loader_factory)));
    return;
  }

  if (!issuer_config_) {
    return;
  }

  url::Origin issuer = url::Origin::Create(request_url);
  if (!IsIssuerAllowed(issuer)) {
    return;
  }

  if (auto it_active = active_fetchers_.find(issuer);
      it_active != active_fetchers_.end()) {
    if (!it_active->second.is_proxied) {
      return;
    }
    active_fetchers_.erase(it_active);
  }

  CHECK(store_);

  auto it = issuer_config_->config().find(issuer);
  if (it == issuer_config_->config().end()) {
    return;
  }
  const auto& config = it->second;

  if (config.public_key.expiration() <= base::Time::Now()) {
    return;
  }

  if (store_->UnproxiedTokenCountForIssuer(issuer) >
      static_cast<size_t>(config.batch_size / 2)) {
    return;
  }

  StartTokenFetchForIssuer(issuer, config, std::move(url_loader_factory),
                           /*is_proxied=*/false);
}

void PrivateVerificationTokensService::MaybeScheduleOrRunProxiedTokenFetch() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (is_shutting_down_ || !is_initialized() || !issuer_config_ ||
      !url_loader_factory_ ||
      !private_verification_tokens::kPrivateVerificationTokensUseProxy.Get()) {
    proxy_refresh_timer_.Stop();
    return;
  }

  MaybeFetchProxiedTokensForAllIssuers();

  base::TimeDelta interval =
      private_verification_tokens::
          kPrivateVerificationTokensProxyRefreshInterval.Get();
  if (interval.is_positive()) {
    proxy_refresh_timer_.Start(FROM_HERE, interval, this,
                               &PrivateVerificationTokensService::
                                   MaybeFetchProxiedTokensForAllIssuers);
  } else {
    proxy_refresh_timer_.Stop();
  }
}

void PrivateVerificationTokensService::MaybeFetchProxiedTokensForAllIssuers() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (is_shutting_down_ || !is_initialized() || !issuer_config_ ||
      !url_loader_factory_ ||
      !private_verification_tokens::kPrivateVerificationTokensUseProxy.Get()) {
    return;
  }

  CHECK(store_);
  const base::Time now = base::Time::Now();
  for (const auto& [issuer, config] : issuer_config_->config()) {
    if (!IsIssuerAllowed(issuer)) {
      continue;
    }
    if (config.public_key.expiration() <= now) {
      continue;
    }
    if (store_->TokenCountForIssuer(issuer) > 0) {
      continue;
    }
    if (active_fetchers_.contains(issuer)) {
      continue;
    }
    StartTokenFetchForIssuer(issuer, config, url_loader_factory_,
                             /*is_proxied=*/true);
  }
}

void PrivateVerificationTokensService::StartTokenFetchForIssuer(
    const url::Origin& issuer,
    const private_verification_tokens::IssuerConfig& config,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    bool is_proxied) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  auto params = private_verification_tokens::GetParametersForVersion(
      config.public_key.version());
  if (!params.has_value()) {
    VLOG(1) << "Invalid version value in PVT config. Version: "
            << config.public_key.version();
    base::UmaHistogramEnumeration(
        private_verification_tokens::kFetchSetupResultHistogram,
        private_verification_tokens::PrivateVerificationTokensFetchSetupResult::
            kInvalidVersion);
    return;
  }

  base::expected<private_verification_tokens::PrivacyPassAthmBatchRequest,
                 PrivacyPassAthmBatchRequestError>
      batch_request =
          private_verification_tokens::PrivacyPassAthmBatchRequest::Create(
              config, params->num_buckets);
  if (!batch_request.has_value()) {
    VLOG(1) << "PVT token request derivation failed with error: "
            << PrivacyPassAthmBatchRequestErrorToString(batch_request.error());
    base::UmaHistogramEnumeration(
        private_verification_tokens::kTokenParsingResultHistogram,
        MapPrivacyPassErrorToParsingResult(batch_request.error()));
    return;
  }

  std::unique_ptr<private_verification_tokens::PrivateVerificationTokensFetcher>
      fetcher;
  if (is_proxied) {
    fetcher = private_verification_tokens::PrivateVerificationTokensFetcher::
        CreateForProxy(
            config.issuer_request_url,
            GURL(private_verification_tokens::kPrivateVerificationTokensProxyUrl
                     .Get()),
            url_loader_factory->Clone(), params->max_response_body_size);
  } else {
    fetcher =
        private_verification_tokens::PrivateVerificationTokensFetcher::Create(
            config.issuer_request_url, url_loader_factory->Clone(),
            params->max_response_body_size);
  }
  if (!fetcher) {
    VLOG(1) << "Failed to initialize PVT fetcher for URL: "
            << config.issuer_request_url;
    base::UmaHistogramEnumeration(
        private_verification_tokens::kFetchSetupResultHistogram,
        private_verification_tokens::PrivateVerificationTokensFetchSetupResult::
            kFetcherInitFailed);
    return;
  }

  base::UmaHistogramEnumeration(
      private_verification_tokens::kFetchSetupResultHistogram,
      private_verification_tokens::PrivateVerificationTokensFetchSetupResult::
          kSuccess);

  auto* fetcher_ptr = fetcher.get();
  active_fetchers_[issuer] = ActiveFetch{std::move(fetcher), is_proxied};

  std::string request_body(batch_request->request_body().begin(),
                           batch_request->request_body().end());

  uint32_t key_id = config.public_key.truncated_key_id();
  base::Time expiration = config.public_key.expiration();
  uint32_t version = config.public_key.version();

  base::TimeTicks fetch_start_time = base::TimeTicks::Now();

  fetcher_ptr->TryGetTokens(
      std::move(request_body),
      base::BindOnce(&PrivateVerificationTokensService::OnFetchTokensCompleted,
                     weak_ptr_factory_.GetWeakPtr(), issuer,
                     std::move(*batch_request), key_id, expiration, version,
                     is_proxied, fetch_start_time));
}

void PrivateVerificationTokensService::OnFetchTokensCompleted(
    url::Origin issuer,
    private_verification_tokens::PrivacyPassAthmBatchRequest batch_request,
    uint32_t key_id,
    base::Time expiration,
    uint32_t version,
    bool is_proxied,
    base::TimeTicks fetch_start_time,
    base::expected<std::string, private_verification_tokens::TryGetTokensResult>
        result) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  active_fetchers_.erase(issuer);

  if (!result.has_value()) {
    VLOG(1) << "PVT fetcher failed with error: "
            << TryGetTokensErrorToString(result.error().error)
            << ", network error code: " << result.error().network_error_code;
    base::UmaHistogramEnumeration(
        private_verification_tokens::kTokenParsingResultHistogram,
        MapTryGetTokensErrorToParsingResult(result.error().error));
    return;
  }

  base::expected<std::vector<std::vector<uint8_t>>,
                 PrivacyPassAthmBatchRequestError>
      finalized_tokens =
          batch_request.Finalize(base::as_byte_span(result.value()));
  if (!finalized_tokens.has_value()) {
    VLOG(1) << "PVT response parsing failed with error: "
            << PrivacyPassAthmBatchRequestErrorToString(
                   finalized_tokens.error());
    base::UmaHistogramEnumeration(
        private_verification_tokens::kTokenParsingResultHistogram,
        MapPrivacyPassErrorToParsingResult(finalized_tokens.error()));
    return;
  }

  base::UmaHistogramEnumeration(
      private_verification_tokens::kTokenParsingResultHistogram,
      private_verification_tokens::PrivateVerificationTokensTokenParsingResult::
          kSuccess);

  base::TimeDelta fetch_time = base::TimeTicks::Now() - fetch_start_time;
  base::UmaHistogramMediumTimes(
      private_verification_tokens::kTokenFetchTimeHistogram, fetch_time);

  std::vector<private_verification_tokens::PrivateVerificationTokensToken>
      tokens;
  tokens.reserve(finalized_tokens->size());
  for (auto& token_bytes : *finalized_tokens) {
    tokens.emplace_back(issuer, std::move(token_bytes), key_id, expiration,
                        version, base::Time::Now(), is_proxied);
  }

  StoreTokens(std::move(tokens), base::DoNothing());
}

std::optional<std::pair<int64_t, std::string>>
PrivateVerificationTokensService::GetTokenForRedemption(
    const url::Origin& redeemer_origin,
    Profile* profile) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (is_shutting_down_ || !is_initialized() || !issuer_config_) {
    return std::nullopt;
  }

  if (!IsAntiAbuseEnabled(redeemer_origin)) {
    return std::nullopt;
  }

  auto it_issuer = redeemer_to_issuer_.find(redeemer_origin);
  if (it_issuer == redeemer_to_issuer_.end()) {
    return std::nullopt;
  }

  const url::Origin& matching_issuer = it_issuer->second;
  if (!IsIssuerAllowed(matching_issuer)) {
    return std::nullopt;
  }

  auto config_it = issuer_config_->config().find(matching_issuer);
  if (config_it == issuer_config_->config().end() ||
      config_it->second.public_key.expiration() <= base::Time::Now()) {
    return std::nullopt;
  }

  OtrIssuerTracker* tracker = nullptr;
  if (profile && profile->IsOffTheRecord()) {
    tracker = GetOrCreateOtrTracker(profile);
    if (tracker->issuers.contains(matching_issuer)) {
      // matching_issuer already received a token in this session.
      return std::nullopt;
    }
    auto params = private_verification_tokens::GetParametersForVersion(
        config_it->second.public_key.version());
    if (params.has_value() &&
        tracker->issuers.size() >= params->max_distinct_issuers_per_session) {
      base::UmaHistogramBoolean(
          private_verification_tokens::kRedemptionLimitHitHistogram, true);
      return std::nullopt;
    }
    base::UmaHistogramBoolean(
        private_verification_tokens::kRedemptionLimitHitHistogram, false);
  }

  CHECK(store_);
  const auto& tokens = store_->tokens();
  auto it = tokens.find(matching_issuer);
  if (it == tokens.end()) {
    base::UmaHistogramBoolean(private_verification_tokens::kEmptyCacheHistogram,
                              true);
    return std::nullopt;
  }

  base::UmaHistogramBoolean(private_verification_tokens::kEmptyCacheHistogram,
                            false);
  std::string base64_token = base::Base64Encode(it->second.token.token());
  return std::make_pair(it->second.id, std::move(base64_token));
}

void PrivateVerificationTokensService::TrackerInsert(
    Profile* profile,
    const url::Origin& redeemer_origin) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  CHECK(profile);
  if (!profile->IsOffTheRecord()) {
    return;
  }

  OtrIssuerTracker* tracker = GetOrCreateOtrTracker(profile);
  auto it_issuer = redeemer_to_issuer_.find(redeemer_origin);
  if (it_issuer == redeemer_to_issuer_.end()) {
    return;
  }

  tracker->issuers.insert(it_issuer->second);
}

void PrivateVerificationTokensService::DeleteToken(int64_t token_id,
                                                   base::OnceClosure callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (is_shutting_down_ || !store_) {
    if (callback) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, std::move(callback));
    }
    return;
  }
  if (!is_initialized()) {
    pending_operations_.push_back(base::BindOnce(
        &PrivateVerificationTokensService::DeleteToken,
        weak_ptr_factory_.GetWeakPtr(), token_id, std::move(callback)));
    return;
  }
  store_->DeleteToken(
      token_id, base::BindOnce(
                    [](base::WeakPtr<PrivateVerificationTokensService> service,
                       base::OnceClosure callback) {
                      if (service) {
                        for (auto& observer : service->observers_) {
                          observer.OnTokensDeleted();
                        }
                      }
                      if (callback) {
                        std::move(callback).Run();
                      }
                    },
                    weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

bool PrivateVerificationTokensService::IsRegisteredRedeemer(
    const url::Origin& redeemer_origin) const {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (!issuer_config_) {
    return false;
  }
  auto it = redeemer_to_issuer_.find(redeemer_origin);
  if (it == redeemer_to_issuer_.end()) {
    return false;
  }

  auto config_it = issuer_config_->config().find(it->second);
  if (config_it == issuer_config_->config().end() ||
      config_it->second.public_key.expiration() <= base::Time::Now()) {
    return false;
  }

  return true;
}

void PrivateVerificationTokensService::SetIssuerConfig(
    scoped_refptr<const private_verification_tokens::
                      PrivateVerificationTokensIssuerConfig> issuer_config) {
  issuer_config_ = std::move(issuer_config);
  std::vector<std::pair<url::Origin, url::Origin>> redeemer_to_issuer;
  if (issuer_config_) {
    for (const auto& [issuer, config] : issuer_config_->config()) {
      for (const auto& redeemer : config.redeemers) {
        redeemer_to_issuer.emplace_back(redeemer, issuer);
      }
    }
  }
  redeemer_to_issuer_ =
      base::flat_map<url::Origin, url::Origin>(std::move(redeemer_to_issuer));
  MaybeScheduleOrRunProxiedTokenFetch();
}

void PrivateVerificationTokensService::OnStoreInitialized() {
  if (is_shutting_down_) {
    return;
  }
  for (auto& observer : observers_) {
    observer.OnInitializationComplete();
  }
  auto operations = std::move(pending_operations_);
  for (auto& operation : operations) {
    std::move(operation).Run();
  }
  // `SetIssuerConfig()` may have been called before async store
  // initialization completed (e.g. in
  // `BuildServiceInstanceForBrowserContext`), in which case its call
  // returned early while `!is_initialized()`.
  MaybeScheduleOrRunProxiedTokenFetch();
}
