// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/proxy_provisioning_domain_manager.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "components/enterprise/net/core/enterprise_network_auth_service.h"
#include "components/enterprise/net/core/provisioning_domain_fetcher.h"
#include "components/enterprise/net/core/timer_utils.h"
#include "components/enterprise/net/core/utils.h"
#include "components/policy/core/common/policy_logger.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace enterprise_net {

namespace {

ProvisioningDomainProxyConfig::State ClassifyHttpError(
    int net_error,
    std::optional<int> response_code) {
  // Network / Socket errors
  if (net_error != net::OK) {
    if (net_error == net::ERR_INVALID_URL ||
        net_error == net::ERR_UNKNOWN_URL_SCHEME) {
      return ProvisioningDomainProxyConfig::State::kFailedPermanent;
    }

    if (net::IsCertificateError(net_error) ||
        net::IsClientCertificateError(net_error) ||
        net::IsRequestBlockedError(net_error)) {
      return ProvisioningDomainProxyConfig::State::kFailedBlocked;
    }

    // Other net errors are considered to be transient.
    return ProvisioningDomainProxyConfig::State::kFailedTransient;
  }

  // HTTP Status Codes
  if (response_code.has_value()) {
    int code = *response_code;
    // 5xx, 401, 403, 408, and 429 are transient.
    if (code / 100 == 5 || code == net::HTTP_UNAUTHORIZED ||
        code == net::HTTP_FORBIDDEN || code == net::HTTP_TOO_MANY_REQUESTS ||
        code == net::HTTP_REQUEST_TIMEOUT) {
      return ProvisioningDomainProxyConfig::State::kFailedTransient;
    }
    return ProvisioningDomainProxyConfig::State::kFailedBlocked;
  }

  return ProvisioningDomainProxyConfig::State::kFailedTransient;
}

ProvisioningDomainProxyConfig::State ClassifyFetchError(
    const ProvisioningDomainFetchError& error) {
  switch (error.status) {
    case ProvisioningDomainFetchResultStatus::kInvalidUrl:
      return ProvisioningDomainProxyConfig::State::kFailedPermanent;

    // Invalid response, we should treat this as a blocked error in case the
    // server side response is corrected, or in the special case of captive
    // portal.
    case ProvisioningDomainFetchResultStatus::kParseError:
      return ProvisioningDomainProxyConfig::State::kFailedBlocked;

    case ProvisioningDomainFetchResultStatus::kTokenFetchError:
      CHECK(error.token_fetch_error.has_value());
      switch (*error.token_fetch_error) {
        case TokenFetchError::kTransientError:
        case TokenFetchError::kTimeout:
          return ProvisioningDomainProxyConfig::State::kFailedTransient;
        case TokenFetchError::kNoPrimaryAccount:
        case TokenFetchError::kUnmanagedUser:
        case TokenFetchError::kInvalidCredentials:
        case TokenFetchError::kAuthError:
        case TokenFetchError::kCanceled:
        case TokenFetchError::kInapplicableServer:
          return ProvisioningDomainProxyConfig::State::kFailedBlocked;
        case TokenFetchError::kUnsupportedScope:
          return ProvisioningDomainProxyConfig::State::kFailedPermanent;
      }

    case ProvisioningDomainFetchResultStatus::kHttpError:
      return ClassifyHttpError(error.net_error, error.response_code);

    case ProvisioningDomainFetchResultStatus::kSuccess:
      NOTREACHED();
  }
}

bool ShouldClearCachedRoutes(const ProvisioningDomainFetchError& error) {
  return error.status ==
             ProvisioningDomainFetchResultStatus::kTokenFetchError &&
         error.token_fetch_error.has_value() &&
         (*error.token_fetch_error == TokenFetchError::kNoPrimaryAccount ||
          *error.token_fetch_error == TokenFetchError::kUnmanagedUser);
}

std::string_view FetchResultStatusToString(
    ProvisioningDomainFetchResultStatus status) {
  switch (status) {
    case ProvisioningDomainFetchResultStatus::kInvalidUrl:
      return "InvalidUrl";
    case ProvisioningDomainFetchResultStatus::kTokenFetchError:
      return "TokenFetchError";
    case ProvisioningDomainFetchResultStatus::kHttpError:
      return "HttpError";
    case ProvisioningDomainFetchResultStatus::kParseError:
      return "ParseError";
    case ProvisioningDomainFetchResultStatus::kSuccess:
      NOTREACHED();
  }
}

std::string FormatFetchError(const ProvisioningDomainFetchError& error) {
  std::string_view status_str = FetchResultStatusToString(error.status);
  switch (error.status) {
    case ProvisioningDomainFetchResultStatus::kInvalidUrl:
      return base::StrCat({status_str, " (net_error: ",
                           net::ErrorToShortString(error.net_error), ")"});
    case ProvisioningDomainFetchResultStatus::kTokenFetchError:
      CHECK(error.token_fetch_error.has_value());
      return base::StrCat({status_str, " (",
                           TokenFetchErrorToString(*error.token_fetch_error),
                           ")"});
    case ProvisioningDomainFetchResultStatus::kHttpError:
      if (error.net_error != net::OK && error.response_code.has_value()) {
        return base::StrCat(
            {status_str,
             " (net_error: ", net::ErrorToShortString(error.net_error),
             ", http_status: ", base::NumberToString(*error.response_code),
             ")"});
      }
      if (error.net_error != net::OK) {
        return base::StrCat({status_str, " (net_error: ",
                             net::ErrorToShortString(error.net_error), ")"});
      }
      if (error.response_code.has_value()) {
        return base::StrCat({status_str, " (http_status: ",
                             base::NumberToString(*error.response_code), ")"});
      }
      return std::string(status_str);
    case ProvisioningDomainFetchResultStatus::kParseError:
      return std::string(status_str);
    case ProvisioningDomainFetchResultStatus::kSuccess:
      NOTREACHED();
  }
}

std::string FormatConfigSummary(const ProvisioningDomainProxyConfig& config) {
  return base::StrCat({"(", base::NumberToString(config.proxy_endpoints.size()),
                       " proxy endpoint(s), ",
                       base::NumberToString(config.routing_rules.size()),
                       " routing rule(s))"});
}

ProvisioningDomainConfig ParsePolicyFromValue(const base::Value& policy_val) {
  const base::DictValue* dict = policy_val.GetIfDict();
  ProvisioningDomainConfig fallback_policy;
  if (!dict) {
    return fallback_policy;
  }

  std::optional<ProvisioningDomainConfig> parsed_policy =
      ParseProxyProvisioningDomainPolicy(*dict);
  if (parsed_policy.has_value()) {
    return std::move(*parsed_policy);
  }

  // Fallback: If parsing fails, try to retrieve pvd_id if available.
  fallback_policy.pvd_id = dict->FindStr("pvd_id").value_or("");
  return fallback_policy;
}

}  // namespace

ProxyProvisioningDomainManager::ProxyProvisioningDomainManager(
    const base::Value& policy_val,
    const base::DictValue* cached_config_dict,
    EnterpriseNetworkAuthService* auth_service,
    GetURLLoaderFactoryCallback url_loader_factory_callback)
    : policy_(ParsePolicyFromValue(policy_val)),
      auth_service_(auth_service),
      url_loader_factory_callback_(std::move(url_loader_factory_callback)) {
  CHECK(auth_service_);
  CHECK(url_loader_factory_callback_);

  const base::DictValue* dict = policy_val.GetIfDict();
  if (!dict || !ParseProxyProvisioningDomainPolicy(*dict).has_value()) {
    LOG_POLICY(ERROR, ENTERPRISE_PROXY)
        << "Invalid ProxyProvisioningDomains policy entry"
        << (policy_.pvd_id.empty()
                ? ""
                : base::StrCat({" for PvD '", policy_.pvd_id, "'"}))
        << ". Transitioning to "
        << ProvisioningDomainStateToString(
               ProvisioningDomainProxyConfig::State::kFailedPermanent)
        << ".";
    fetched_config_.pvd_id = policy_.pvd_id;
    fetched_config_.state =
        ProvisioningDomainProxyConfig::State::kFailedPermanent;
    last_failure_ = FailureDetails{
        .invalid_policy = true,
    };
    return;
  }

  fetched_config_.pvd_id = policy_.pvd_id;
  fetched_config_.state = ProvisioningDomainProxyConfig::State::kRefreshNeeded;
  if (cached_config_dict) {
    const base::DictValue* fetched_dict =
        cached_config_dict->FindDict("fetched_config");
    if (fetched_dict) {
      std::optional<ProvisioningDomainProxyConfig> parsed =
          ParseProvisioningDomainConfig(*fetched_dict);
      if (parsed.has_value()) {
        fetched_config_ = std::move(*parsed);
        fetched_config_.state =
            ProvisioningDomainProxyConfig::State::kRefreshNeeded;
        VLOG_POLICY(1, ENTERPRISE_PROXY)
            << "Restored cached configuration for PvD '" << policy_.pvd_id
            << "' " << FormatConfigSummary(fetched_config_) << ".";
      } else {
        LOG_POLICY(WARNING, ENTERPRISE_PROXY)
            << "Failed to parse cached configuration for PvD '"
            << policy_.pvd_id << "'.";
      }
    }
  }

  is_initial_refresh_pending_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ProxyProvisioningDomainManager::StartRefreshInternal,
                     weak_factory_.GetWeakPtr(), /*force=*/false,
                     ProvisioningDomainRefreshTrigger::kInitialOrPolicy));
}

ProxyProvisioningDomainManager::~ProxyProvisioningDomainManager() = default;

void ProxyProvisioningDomainManager::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void ProxyProvisioningDomainManager::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void ProxyProvisioningDomainManager::ForceRefresh(
    ProvisioningDomainRefreshTrigger trigger) {
  if (state() == ProvisioningDomainProxyConfig::State::kFailedPermanent) {
    return;
  }

  consecutive_transient_failures_ = 0;
  expiration_timer_.Stop();
  if (is_refresh_in_progress()) {
    CancelRefreshInternal();
  }
  StartRefreshInternal(/*force=*/true, trigger);
}

void ProxyProvisioningDomainManager::CancelRefresh() {
  const bool was_refresh_in_progress = is_refresh_in_progress();
  CancelRefreshInternal();
  if (was_refresh_in_progress) {
    TransitionToState(ProvisioningDomainProxyConfig::State::kRefreshNeeded);
  }
}

void ProxyProvisioningDomainManager::CancelRefreshInternal() {
  expiration_timer_.Stop();
  weak_factory_.InvalidateWeakPtrs();
  is_initial_refresh_pending_ = false;
  fetcher_.reset();
}

bool ProxyProvisioningDomainManager::ShouldEvictCachedConfig() const {
  if (state() == ProvisioningDomainProxyConfig::State::kFailedPermanent) {
    return true;
  }
  return state() == ProvisioningDomainProxyConfig::State::kFailedBlocked &&
         last_failure_.has_value() && last_failure_->fetch_error.has_value() &&
         ShouldClearCachedRoutes(*last_failure_->fetch_error);
}

base::DictValue ProxyProvisioningDomainManager::ToDict() const {
  base::DictValue dict;
  dict.Set("policy_hash", ComputePolicyHash(policy_));
  dict.Set("policy", ProvisioningDomainConfigToDict(policy_));
  dict.Set("fetched_config",
           ProvisioningDomainProxyConfigToDict(fetched_config_));
  if (last_failure_.has_value()) {
    base::DictValue failure_dict;
    if (last_failure_->invalid_policy) {
      failure_dict.Set("failure_reason", "InvalidPolicy");
    } else if (last_failure_->fetch_error.has_value()) {
      const ProvisioningDomainFetchError& error = *last_failure_->fetch_error;
      failure_dict.Set("failure_reason",
                       FetchResultStatusToString(error.status));
      if (error.token_fetch_error.has_value()) {
        failure_dict.Set("token_fetch_error",
                         TokenFetchErrorToString(*error.token_fetch_error));
      }
      if (error.net_error != net::OK) {
        failure_dict.Set("net_error", net::ErrorToShortString(error.net_error));
      }
      if (error.response_code.has_value()) {
        failure_dict.Set("http_response_code", *error.response_code);
      }
    }
    dict.Set("last_failure", std::move(failure_dict));
  }
  return dict;
}

void ProxyProvisioningDomainManager::Refresh(
    ProvisioningDomainRefreshTrigger trigger) {
  if (is_refresh_in_progress()) {
    return;
  }
  StartRefreshInternal(/*force=*/false, trigger);
}

void ProxyProvisioningDomainManager::ScheduleProactiveRefresh() {
  expiration_timer_.Stop();
  if (state() == ProvisioningDomainProxyConfig::State::kFailedPermanent ||
      state() == ProvisioningDomainProxyConfig::State::kFailedBlocked) {
    return;
  }

  expiration_timer_.Start(
      FROM_HERE,
      CalculateProactiveRefreshDelay(fetched_config_.expires,
                                     base::Time::Now()),
      base::BindOnce(&ProxyProvisioningDomainManager::Refresh,
                     weak_factory_.GetWeakPtr(),
                     ProvisioningDomainRefreshTrigger::kProactiveExpiry));
}

void ProxyProvisioningDomainManager::StartRefreshInternal(
    bool force,
    ProvisioningDomainRefreshTrigger trigger) {
  is_initial_refresh_pending_ = false;
  if (state() == ProvisioningDomainProxyConfig::State::kFailedPermanent) {
    return;
  }
  if (!force &&
      state() == ProvisioningDomainProxyConfig::State::kFailedBlocked) {
    return;
  }
  base::UmaHistogramEnumeration("Enterprise.ProvisioningDomain.RefreshTrigger",
                                trigger);
  if (!url_loader_factory_) {
    url_loader_factory_ = url_loader_factory_callback_.Run();
  }

  if (!url_loader_factory_) {
    LOG_POLICY(ERROR, ENTERPRISE_PROXY)
        << "Failed to start refresh for PvD '" << policy_.pvd_id
        << "': URL loader factory is unavailable.";
    consecutive_transient_failures_++;
    TransitionToState(ProvisioningDomainProxyConfig::State::kFailedTransient);
    return;
  }
  VLOG_POLICY(1, ENTERPRISE_PROXY)
      << "Fetching configuration for PvD '" << policy_.pvd_id << "'.";
  fetcher_ = std::make_unique<ProvisioningDomainFetcher>(policy_, auth_service_,
                                                         url_loader_factory_);
  TransitionToState(ProvisioningDomainProxyConfig::State::kFetching);

  fetcher_->Start(
      base::BindOnce(&ProxyProvisioningDomainManager::OnRefreshComplete,
                     weak_factory_.GetWeakPtr()));
}

void ProxyProvisioningDomainManager::OnRefreshComplete(
    ProvisioningDomainFetchResult result) {
  fetcher_.reset();

  if (result.has_value()) {
    fetched_config_ = std::move(*result);
    LOG_POLICY(INFO, ENTERPRISE_PROXY)
        << "Successfully fetched configuration for PvD '" << policy_.pvd_id
        << "' " << FormatConfigSummary(fetched_config_) << ".";
    TransitionToState(ProvisioningDomainProxyConfig::State::kValid);
  } else {
    const ProvisioningDomainFetchError& error = result.error();
    last_failure_ = FailureDetails{
        .fetch_error = error,
    };

    ProvisioningDomainProxyConfig::State error_state =
        ClassifyFetchError(error);
    if (error_state == ProvisioningDomainProxyConfig::State::kFailedTransient) {
      consecutive_transient_failures_++;
      if (consecutive_transient_failures_ >= kMaxTransientRetries) {
        LOG_POLICY(ERROR, ENTERPRISE_PROXY)
            << "Failed to fetch configuration for PvD '" << policy_.pvd_id
            << "': " << FormatFetchError(error) << ". Max transient retries ("
            << kMaxTransientRetries << ") reached; transitioning to "
            << ProvisioningDomainStateToString(
                   ProvisioningDomainProxyConfig::State::kFailedBlocked)
            << ".";
        TransitionToState(ProvisioningDomainProxyConfig::State::kFailedBlocked);
      } else {
        LOG_POLICY(WARNING, ENTERPRISE_PROXY)
            << "Transient failure fetching configuration for PvD '"
            << policy_.pvd_id << "' (attempt "
            << consecutive_transient_failures_ << "/" << kMaxTransientRetries
            << "): " << FormatFetchError(error) << ". Transitioning to "
            << ProvisioningDomainStateToString(
                   ProvisioningDomainProxyConfig::State::kFailedTransient)
            << ".";
        TransitionToState(
            ProvisioningDomainProxyConfig::State::kFailedTransient);
      }
    } else {
      LOG_POLICY(ERROR, ENTERPRISE_PROXY)
          << "Failed to fetch configuration for PvD '" << policy_.pvd_id
          << "': " << FormatFetchError(error) << ". Transitioning to "
          << ProvisioningDomainStateToString(error_state) << ".";
      if (ShouldClearCachedRoutes(error)) {
        fetched_config_ = ProvisioningDomainProxyConfig();
        fetched_config_.pvd_id = policy_.pvd_id;
      }
      TransitionToState(error_state);
    }
  }
}

void ProxyProvisioningDomainManager::TransitionToState(
    ProvisioningDomainProxyConfig::State new_state) {
  fetched_config_.state = new_state;

  switch (new_state) {
    case ProvisioningDomainProxyConfig::State::kValid:
      consecutive_transient_failures_ = 0;
      last_failure_.reset();
      ScheduleProactiveRefresh();
      break;

    case ProvisioningDomainProxyConfig::State::kFailedTransient: {
      base::TimeDelta retry_delay =
          CalculateTransientRetryDelay(consecutive_transient_failures_);
      expiration_timer_.Start(
          FROM_HERE, retry_delay,
          base::BindOnce(&ProxyProvisioningDomainManager::Refresh,
                         weak_factory_.GetWeakPtr(),
                         ProvisioningDomainRefreshTrigger::kTransientRetry));
      break;
    }

    case ProvisioningDomainProxyConfig::State::kFailedBlocked:
      consecutive_transient_failures_ = 0;
      expiration_timer_.Stop();
      break;

    case ProvisioningDomainProxyConfig::State::kFailedPermanent:
      consecutive_transient_failures_ = 0;
      expiration_timer_.Stop();
      fetched_config_ = ProvisioningDomainProxyConfig();
      fetched_config_.pvd_id = policy_.pvd_id;
      fetched_config_.state =
          ProvisioningDomainProxyConfig::State::kFailedPermanent;
      break;

    case ProvisioningDomainProxyConfig::State::kFetching:
    case ProvisioningDomainProxyConfig::State::kRefreshNeeded:
      break;
  }

  NotifyIfStateChanged();
}

void ProxyProvisioningDomainManager::NotifyIfStateChanged() {
  if (last_notified_state_.has_value() &&
      *last_notified_state_ == fetched_config_.state) {
    return;
  }
  last_notified_state_ = fetched_config_.state;

  for (auto& observer : observers_) {
    observer.OnProvisioningDomainStateChanged(this);
  }
}

}  // namespace enterprise_net
