// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/accounts_fetcher.h"

#include <algorithm>
#include <set>

#include "base/json/json_reader.h"
#include "content/browser/webid/config_fetcher.h"
#include "content/browser/webid/flags.h"
#include "content/browser/webid/idp_accounts_parser.h"
#include "content/browser/webid/idp_network_request_manager.h"
#include "content/browser/webid/mappers.h"
#include "content/browser/webid/metrics.h"
#include "content/browser/webid/webid_utils.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/webid/federated_identity_permission_context_delegate.h"
#include "net/http/http_status_code.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-shared.h"

namespace content::webid {

using ::blink::mojom::FederatedRequestResult;
using LoginState = IdentityRequestAccount::LoginState;
using MediationRequirement = ::password_manager::CredentialMediationRequirement;
using RpMode = blink::mojom::RpMode;
using TokenStatus = RequestIdTokenStatus;

namespace {
static constexpr char kVcSdJwt[] = "vc+sd-jwt";

bool IsFrameActive(RenderFrameHost* frame) {
  return frame && frame->IsActive();
}

void MaybeAddAccountParsingErrorToConsole(
    RenderFrameHost& render_frame_host,
    const FetchStatus& status,
    blink::mojom::FederatedRequestResult result) {
  if (status.parse_status != ParseStatus::kSuccess) {
    render_frame_host.AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        GetConsoleErrorMessageFromResult(result));
  }
}

bool ValidateWellKnownFormatForClientMetadata(
    const IdpNetworkRequestManager::WellKnown& well_known,
    bool has_client_metadata_endpoint) {
  if (!has_client_metadata_endpoint) {
    return true;
  }

  // client_metadata endpoint exists - require direct endpoints format
  // Check if both accounts_endpoint and login_url are present (direct endpoints
  // format)
  if (well_known.accounts.is_empty() || well_known.login_url.is_empty()) {
    return false;
  }

  return true;
}
}  // namespace

AccountsFetcher::IdentityProviderGetInfo::IdentityProviderGetInfo(
    blink::mojom::IdentityProviderRequestOptionsPtr provider,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode,
    std::optional<blink::mojom::Format> format)
    : provider(std::move(provider)),
      rp_context(rp_context),
      rp_mode(rp_mode),
      format(format) {}

AccountsFetcher::IdentityProviderGetInfo::~IdentityProviderGetInfo() = default;
AccountsFetcher::IdentityProviderGetInfo::IdentityProviderGetInfo(
    const IdentityProviderGetInfo& other) {
  *this = other;
}

AccountsFetcher::IdentityProviderGetInfo&
AccountsFetcher::IdentityProviderGetInfo::operator=(
    const IdentityProviderGetInfo& other) {
  provider = other.provider->Clone();
  rp_context = other.rp_context;
  rp_mode = other.rp_mode;
  format = other.format;
  return *this;
}

AccountsFetcher::Result::Result() = default;
AccountsFetcher::Result::~Result() = default;
AccountsFetcher::Result::Result(Result&&) = default;
AccountsFetcher::Result& AccountsFetcher::Result::operator=(Result&&) = default;

AccountsFetcher::FedCmFetchingParams::FedCmFetchingParams(
    blink::mojom::RpMode rp_mode,
    int icon_ideal_size,
    int icon_minimum_size,
    MediationRequirement mediation_requirement)
    : rp_mode(rp_mode),
      icon_ideal_size(icon_ideal_size),
      icon_minimum_size(icon_minimum_size),
      mediation_requirement(mediation_requirement) {}

AccountsFetcher::FedCmFetchingParams::~FedCmFetchingParams() = default;

AccountsFetcher::AccountsFetcher(
    RenderFrameHost& render_frame_host,
    IdpNetworkRequestManager* network_manager,
    FederatedIdentityApiPermissionContextDelegate* api_permission_delegate,
    FederatedIdentityPermissionContextDelegate* permission_delegate,
    FedCmFetchingParams params,
    AccountsFetcherCallback callback)
    : render_frame_host_(render_frame_host),
      network_manager_(network_manager),
      api_permission_delegate_(api_permission_delegate),
      permission_delegate_(permission_delegate),
      params_(params),
      callback_(std::move(callback)) {}

AccountsFetcher::~AccountsFetcher() = default;

void AccountsFetcher::FetchEndpointsForIdps(
    const std::vector<ConfigFetcher::FetchRequest>& idps,
    const base::flat_map<GURL, IdentityProviderGetInfo>&
        token_request_get_infos,
    Metrics* fedcm_metrics,
    const url::Origin& embedding_origin,
    FilterAccountsCallback filter_accounts_callback) {
  request_get_infos_ = token_request_get_infos;
  fedcm_metrics_ = fedcm_metrics;
  embedding_origin_ = embedding_origin;
  filter_accounts_callback_ = std::move(filter_accounts_callback);

  config_fetcher_ =
      std::make_unique<ConfigFetcher>(*render_frame_host_, network_manager_);
  config_fetcher_->Start(
      idps, params_.icon_ideal_size, params_.icon_minimum_size,
      base::BindOnce(&AccountsFetcher::OnAllConfigAndWellKnownFetched,
                     weak_ptr_factory_.GetWeakPtr()));
}

void AccountsFetcher::FetchAccountsForIdps(
    const std::vector<std::unique_ptr<IdentityProviderInfo>>& idp_infos,
    const base::flat_map<GURL, IdentityProviderGetInfo>&
        token_request_get_infos,
    Metrics* fedcm_metrics,
    const url::Origin& embedding_origin,
    FilterAccountsCallback filter_accounts_callback) {
  CHECK(!idp_infos.empty());
  // Add rather than assign, since logged-out IdPs may already be pending.
  num_pending_requests_ += idp_infos.size();

  request_get_infos_ = token_request_get_infos;
  fedcm_metrics_ = fedcm_metrics;
  embedding_origin_ = embedding_origin;
  filter_accounts_callback_ = std::move(filter_accounts_callback);

  for (const auto& idp_info : idp_infos) {
    const GURL& identity_provider_config_url =
        idp_info->provider->config->config_url;
    metrics_endpoints_[identity_provider_config_url] =
        idp_info->endpoints.metrics;

    GURL accounts_endpoint = idp_info->endpoints.accounts;
    // Do not fetch accounts if the IDP is registered.
    if (idp_info->provider->config->from_idp_registration_api) {
      accounts_endpoint = GURL();
    }
    const GURL& config_url = idp_info->provider->config->config_url;

    if (network_manager_->SendAccountsRequest(
            url::Origin::Create(config_url), accounts_endpoint,
            base::BindOnce(
                &AccountsFetcher::OnAccountsResponseReceived,
                weak_ptr_factory_.GetWeakPtr(),
                std::make_unique<IdentityProviderInfo>(*idp_info)))) {
      fedcm_metrics_->RecordAccountsRequestSent(config_url);
    }
  }
}

void AccountsFetcher::SendAllFailedTokenRequestMetrics(
    blink::mojom::FederatedRequestResult result,
    bool did_show_ui) {
  CHECK(IsMetricsEndpointEnabled(), base::NotFatalUntil::M158);
  for (const auto& metrics_endpoint_kv : metrics_endpoints_) {
    SendFailedTokenRequestMetrics(metrics_endpoint_kv.second, result,
                                  did_show_ui);
  }
}

void AccountsFetcher::SendSuccessfulTokenRequestMetrics(
    const GURL& idp_config_url,
    base::TimeDelta api_call_to_show_dialog_time,
    base::TimeDelta show_dialog_to_continue_clicked_time,
    base::TimeDelta account_selected_to_token_response_time,
    base::TimeDelta api_call_to_token_response_time,
    bool did_show_ui) {
  CHECK(IsMetricsEndpointEnabled(), base::NotFatalUntil::M158);

  for (const auto& metrics_endpoint_kv : metrics_endpoints_) {
    const GURL& metrics_endpoint = metrics_endpoint_kv.second;
    if (!metrics_endpoint.is_valid()) {
      continue;
    }

    if (metrics_endpoint_kv.first == idp_config_url) {
      network_manager_->SendSuccessfulTokenRequestMetrics(
          metrics_endpoint, api_call_to_show_dialog_time,
          show_dialog_to_continue_clicked_time,
          account_selected_to_token_response_time,
          api_call_to_token_response_time);
    } else {
      // Send kUserFailure so that IDP cannot tell difference between user
      // selecting a different IDP and user dismissing dialog without
      // selecting any IDP.
      network_manager_->SendFailedTokenRequestMetrics(
          metrics_endpoint, did_show_ui,
          MetricsEndpointErrorCode::kUserFailure);
    }
  }
}

void AccountsFetcher::OnAllConfigAndWellKnownFetched(
    std::vector<ConfigFetcher::FetchResult> fetch_results) {
  config_fetcher_.reset();

  well_known_and_config_fetched_time_ = base::TimeTicks::Now();

  std::vector<std::unique_ptr<IdentityProviderInfo>> idp_infos;
  // IdPs which are not fetched because the user is logged out of them, but
  // which are still offered in the IdP picker in multi-IdP active mode.
  std::vector<std::unique_ptr<IdentityProviderInfo>> logged_out_idp_infos;
  for (const ConfigFetcher::FetchResult& fetch_result : fetch_results) {
    const GURL& identity_provider_config_url =
        fetch_result.identity_provider_config_url;
    auto get_info_it = request_get_infos_.find(identity_provider_config_url);
    CHECK(get_info_it != request_get_infos_.end());

    metrics_endpoints_[identity_provider_config_url] =
        fetch_result.endpoints.metrics;

    std::unique_ptr<IdentityProviderInfo> idp_info =
        std::make_unique<IdentityProviderInfo>(
            get_info_it->second.provider, std::move(fetch_result.endpoints),
            fetch_result.metadata ? std::move(*fetch_result.metadata)
                                  : IdentityProviderMetadata(),
            get_info_it->second.rp_context, get_info_it->second.rp_mode,
            get_info_it->second.format);

    Result result;
    result.idp_config_url = identity_provider_config_url;

    if (fetch_result.error) {
      const ConfigFetcher::FetchError& fetch_error = *fetch_result.error;
      if (fetch_error.additional_console_error_message) {
        render_frame_host_->AddMessageToConsole(
            blink::mojom::ConsoleMessageLevel::kError,
            *fetch_error.additional_console_error_message);
      }
      result.idp_info = std::move(idp_info);
      result.error = fetch_error.result;
      result.token_status = fetch_error.token_status;
      result.should_delay_callback = params_.rp_mode == RpMode::kPassive;
      results_.push_back(std::move(result));
      continue;
    }

    // Check if this IDP has a client_metadata endpoint
    bool has_client_metadata_endpoint =
        !fetch_result.endpoints.client_metadata.is_empty();

    if (!ValidateWellKnownFormatForClientMetadata(
            fetch_result.wellknown, has_client_metadata_endpoint)) {
      fedcm_metrics_->RecordWellKnownInvalidDueToClientMetadata(
          identity_provider_config_url);

      render_frame_host_->AddMessageToConsole(
          blink::mojom::ConsoleMessageLevel::kWarning,
          "The FedCM configuration uses client_metadata but the "
          ".well-known/web-identity file is missing required endpoints. "
          "When client_metadata is used, both 'accounts_endpoint' and "
          "'login_url' must be explicitly included in the well-known file "
          "for privacy reasons. This will become a hard requirement in Chrome "
          "145. Please update your .well-known/web-identity file to include "
          "these endpoints.");

      if (IsWellKnownEndpointValidationEnabled()) {
        result.idp_info = std::move(idp_info);
        result.error = FederatedRequestResult::kWellKnownInvalidResponse;
        result.token_status = TokenStatus::kWellKnownInvalidResponse;
        result.should_delay_callback = false;
        results_.push_back(std::move(result));
        continue;
      }
    }

    if (IsIdPRegistrationEnabled()) {
      if (get_info_it->second.provider->config->federation) {
        if (!std::ranges::contains(
                fetch_result.metadata->federations,
                *get_info_it->second.provider->config->federation)) {
          result.idp_info = std::move(idp_info);
          result.error = FederatedRequestResult::kTypeNotMatching;
          result.token_status = TokenStatus::kConfigNotMatchingType;
          result.should_delay_callback = false;
          results_.push_back(std::move(result));
          continue;
        }
      }
    }

    if (get_info_it->second.provider->format) {
      // If a token format was specified, make sure that the configURL
      // supports it as well as the feature is enabled.
      if (!IsDelegationEnabled() ||
          !std::ranges::contains(fetch_result.metadata->formats, kVcSdJwt)) {
        result.idp_info = std::move(idp_info);
        result.error = FederatedRequestResult::kConfigInvalidResponse;
        result.token_status = TokenStatus::kConfigInvalidResponse;
        result.should_delay_callback = false;
        results_.push_back(std::move(result));
        continue;
      }
    }

    // Make sure that we don't fetch accounts if the IDP sign-in bit is
    // reset to false during the API call. e.g. by the login/logout HEADER.
    // In the active flow we get here even if the IDP sign-in bit was false
    // originally, because we need the well-known and config files to find
    // the login URL.
    idp_info->has_failing_idp_signin_status =
        ShouldFailAccountsEndpointRequestBecauseNotSignedInWithIdp(
            identity_provider_config_url, permission_delegate_);
    if (idp_info->has_failing_idp_signin_status) {
      if (ShouldImmediatelyShowLoginDialog()) {
        result.show_active_mode_modal_dialog = true;
        result.idp_info = std::move(idp_info);
        results_.push_back(std::move(result));
        continue;
      }
      // Do not send metrics for IDP where the user is not signed-in in
      // order to prevent IDP from using the user IP to make a probabilistic
      // model of which websites a user visits.
      idp_info->endpoints.metrics = GURL();

      if (IsMultiIdpActiveMode()) {
        // Do not fetch accounts, but offer the IdP in the IdP picker so that
        // the user can log in to it.
        logged_out_idp_infos.push_back(std::move(idp_info));
        continue;
      }

      result.idp_info = std::move(idp_info);
      result.error = FederatedRequestResult::kNotSignedInWithIdp;
      result.token_status = TokenStatus::kNotSignedInWithIdp;
      result.should_delay_callback = params_.rp_mode == RpMode::kPassive;
      results_.push_back(std::move(result));
      continue;
    }

    idp_infos.push_back(std::move(idp_info));
  }

  if (idp_infos.empty() && logged_out_idp_infos.empty()) {
    std::move(callback_).Run(well_known_and_config_fetched_time_,
                             std::move(results_));
    return;
  }

  // Count the logged-out IdPs as pending before starting any request, so that
  // the callback runs only once every IdP has a result.
  num_pending_requests_ += logged_out_idp_infos.size();
  if (!idp_infos.empty()) {
    FetchAccountsForIdps(idp_infos, request_get_infos_, fedcm_metrics_,
                         embedding_origin_, filter_accounts_callback_);
  }
  for (std::unique_ptr<IdentityProviderInfo>& idp_info : logged_out_idp_infos) {
    network_manager_->FetchIdpBrandIcon(
        std::move(idp_info),
        base::BindOnce(&AccountsFetcher::OnIdpWithoutAccounts,
                       weak_ptr_factory_.GetWeakPtr(), /*is_mismatch=*/false,
                       /*accounts_fetched_time=*/base::TimeTicks()));
  }
}

void AccountsFetcher::OnAccountsResponseReceived(
    std::unique_ptr<IdentityProviderInfo> idp_info,
    FetchStatus status,
    IdpNetworkRequestManager::AccountsResponse accounts) {
  base::TimeTicks accounts_fetched_time = base::TimeTicks::Now();

  GURL idp_config_url = idp_info->provider->config->config_url;
  const std::optional<bool> old_idp_signin_status =
      permission_delegate_->GetIdpSigninStatus(
          url::Origin::Create(idp_config_url));
  base::WeakPtr<AccountsFetcher> weak_this = weak_ptr_factory_.GetWeakPtr();
  UpdateIdpSigninStatusForAccountsEndpointResponse(
      idp_config_url, status, idp_info->has_failing_idp_signin_status,
      permission_delegate_);
  if (!weak_this) {
    return;
  }

  if (status.parse_status == ParseStatus::kUseNativeUiDelegation &&
      idp_info->rp_mode == blink::mojom::RpMode::kActive &&
      request_get_infos_.size() == 1u) {
    Result result;
    result.idp_info = std::move(idp_info);
    result.idp_config_url = idp_config_url;
    result.use_native_app_ui = true;
    AddResult(std::move(result));
    return;
  }

  if (status.parse_status != ParseStatus::kSuccess) {
    if (IsFedCmNativeIdPsEnabled() && network_manager_) {
      NativeIdpFetcher* fetcher = network_manager_->GetOrCreateNativeIdpFetcher(
          url::Origin::Create(idp_config_url));
      if (fetcher) {
        NativeIdpFetcher::RequestParams params;
        params.url = idp_info->endpoints.accounts;
        fetcher->Fetch(
            params, base::BindOnce(&AccountsFetcher::OnNativeAccountsFetched,
                                   weak_ptr_factory_.GetWeakPtr(),
                                   std::move(idp_info), old_idp_signin_status,
                                   status, accounts_fetched_time));
        return;
      }
    }
    auto [result, token_status] =
        AccountParseStatusToRequestResultAndTokenStatus(status.parse_status);
    HandleAccountsFetchFailure(std::move(idp_info), old_idp_signin_status,
                               result, token_status, status,
                               std::vector<IdentityRequestAccountPtr>(),
                               accounts_fetched_time);
    return;
  }
  CHECK(fedcm_metrics_);
  fedcm_metrics_->RecordRawAccountsSize(accounts.accounts.size());
  RecordAccountFieldsType(accounts.accounts);
  MarkAccountsWithLabel(idp_info->metadata.requested_label, accounts.accounts);
  MarkAccountsWithLoginHint(idp_info->provider->login_hint, accounts.accounts);
  MarkAccountsWithDomainHint(idp_info->provider->domain_hint,
                             accounts.accounts);

  std::vector<IdentityRequestAccountPtr> filtered_accounts;
  for (const auto& account : accounts.accounts) {
    if (account->is_filtered_out) {
      filtered_accounts.push_back(account);
    }
  }

  filter_accounts_callback_.Run(
      idp_config_url, idp_info->metadata.idp_login_url, accounts.accounts);

  if (accounts.accounts.size() == 0u) {
    // No accounts remain, so treat as account fetch failure.
    render_frame_host_->AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "Accounts were received, but none matched the login hint, domain "
        "hint, and/or account labels provided.");
    // If there are no accounts after filtering,treat this exactly the same
    // as if we had received an empty accounts list, i.e.
    // ParseStatus::kEmptyListError.
    HandleAccountsFetchFailure(std::move(idp_info), old_idp_signin_status,
                               FederatedRequestResult::kAccountsListEmpty,
                               TokenStatus::kAccountsListEmpty, status,
                               std::move(filtered_accounts),
                               accounts_fetched_time);
    return;
  }
  fedcm_metrics_->RecordReadyToShowAccountsSize(accounts.accounts.size());
  ComputeLoginStates(idp_info->provider->config->config_url,
                     idp_info->provider->config->client_id, accounts.accounts);
  ComputeAccountFields(GetDisclosureFields(idp_info->provider->fields),
                       accounts.accounts);

  OnAccountsFetchSucceeded(std::move(idp_info), status, std::move(accounts),
                           std::move(filtered_accounts), accounts_fetched_time);
}

void AccountsFetcher::OnNativeAccountsFetched(
    std::unique_ptr<IdentityProviderInfo> idp_info,
    std::optional<bool> old_idp_signin_status,
    FetchStatus fetch_status,
    base::TimeTicks accounts_fetched_time,
    NativeIdpFetcher::FetchResult fetch_result) {
  if (!fetch_result.has_value()) {
    // TODO(crbug.com/465181345): Add dedicated Native IDP error metrics to
    // differentiate fetch_result.error() from HTTP fetch status errors.
    auto [result, token_status] =
        AccountParseStatusToRequestResultAndTokenStatus(
            fetch_status.parse_status);
    HandleAccountsFetchFailure(std::move(idp_info), old_idp_signin_status,
                               result, token_status, fetch_status,
                               std::vector<IdentityRequestAccountPtr>(),
                               accounts_fetched_time);
    return;
  }

  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(fetch_result.value(), base::JSON_PARSE_RFC);
  if (!dict) {
    auto [result, token_status] =
        AccountParseStatusToRequestResultAndTokenStatus(
            ParseStatus::kInvalidResponseError);
    HandleAccountsFetchFailure(
        std::move(idp_info), old_idp_signin_status, result, token_status,
        {ParseStatus::kInvalidResponseError, net::HTTP_OK},
        std::vector<IdentityRequestAccountPtr>(), accounts_fetched_time);
    return;
  }

  auto response_result = IdpAccountsParser::ParseAccountsResponse(*dict);
  if (!response_result.has_value()) {
    IdpNetworkRequestManager::AccountsResponseInvalidReason parse_error =
        response_result.error();
    ParseStatus parse_status = ParseStatus::kInvalidResponseError;
    if (parse_error == IdpNetworkRequestManager::AccountsResponseInvalidReason::
                           kUseNativeUiDelegation) {
      parse_status = ParseStatus::kUseNativeUiDelegation;
    }
    if (parse_status == ParseStatus::kUseNativeUiDelegation &&
        idp_info->rp_mode == blink::mojom::RpMode::kActive &&
        request_get_infos_.size() == 1u) {
      OnAccountsResponseReceived(std::move(idp_info),
                                 {parse_status, net::HTTP_OK},
                                 IdpNetworkRequestManager::AccountsResponse());
      return;
    }
    auto [result, token_status] =
        AccountParseStatusToRequestResultAndTokenStatus(parse_status);
    HandleAccountsFetchFailure(
        std::move(idp_info), old_idp_signin_status, result, token_status,
        {parse_status, net::HTTP_OK}, std::vector<IdentityRequestAccountPtr>(),
        accounts_fetched_time);
    return;
  }

  OnAccountsResponseReceived(std::move(idp_info),
                             {ParseStatus::kSuccess, net::HTTP_OK},
                             std::move(*response_result));
}

void AccountsFetcher::OnAccountsFetchSucceeded(
    std::unique_ptr<IdentityProviderInfo> idp_info,
    FetchStatus status,
    IdpNetworkRequestManager::AccountsResponse accounts,
    std::vector<IdentityRequestAccountPtr> filtered_accounts,
    base::TimeTicks accounts_fetched_time) {
  // For cross-site iframes, we need to fetch client metadata in case the
  // IDP sends `client_is_third_party_to_top_frame_origin: true`.
  url::Origin embedding_origin =
      render_frame_host_->GetMainFrame()->GetLastCommittedOrigin();
  url::Origin rp_origin = render_frame_host_->GetLastCommittedOrigin();
  bool need_client_metadata =
      !net::SchemefulSite::IsSameSite(embedding_origin, rp_origin);

  if (!need_client_metadata &&
      !idp_info->provider->config->from_idp_registration_api &&
      !GetDisclosureFields(idp_info->provider->fields).empty()) {
    for (const auto& account : accounts.accounts) {
      if (account->idp_claimed_login_state.value_or(
              account->browser_trusted_login_state) == LoginState::kSignUp) {
        need_client_metadata |= true;
        break;
      }
    }
  }

  if (need_client_metadata &&
      IsEndpointSameOrigin(idp_info->provider->config->config_url,
                           idp_info->endpoints.client_metadata)) {
    // Copy OnClientMetadataResponseReceived() parameters because `idp_info`
    // is moved.
    GURL client_metadata_endpoint = idp_info->endpoints.client_metadata;
    std::string client_id = idp_info->provider->config->client_id;
    network_manager_->FetchClientMetadata(
        client_metadata_endpoint, client_id, params_.icon_ideal_size,
        params_.icon_minimum_size,
        base::BindOnce(&AccountsFetcher::OnClientMetadataResponseReceived,
                       weak_ptr_factory_.GetWeakPtr(), std::move(idp_info),
                       std::move(accounts), std::move(filtered_accounts),
                       accounts_fetched_time));
  } else {
    GURL idp_brand_icon_url = idp_info->metadata.brand_icon_url;
    network_manager_->FetchAccountPicturesAndBrandIcons(
        std::move(accounts), std::move(idp_info),
        /*rp_brand_icon_url=*/GURL(),
        base::BindOnce(&AccountsFetcher::OnFetchDataForIdpSucceeded,
                       weak_ptr_factory_.GetWeakPtr(),
                       IdpNetworkRequestManager::ClientMetadata(),
                       std::move(filtered_accounts), accounts_fetched_time,
                       base::TimeTicks()));
  }
}

void AccountsFetcher::OnClientMetadataResponseReceived(
    std::unique_ptr<IdentityProviderInfo> idp_info,
    IdpNetworkRequestManager::AccountsResponse&& accounts,
    std::vector<IdentityRequestAccountPtr> filtered_accounts,
    base::TimeTicks accounts_fetched_time,
    FetchStatus status,
    IdpNetworkRequestManager::ClientMetadata client_metadata) {
  base::TimeTicks client_metadata_fetched_time = base::TimeTicks::Now();

  // TODO(yigu): Clean up the client metadata related errors for metrics and
  // console logs.

  GURL rp_brand_icon_url = client_metadata.brand_icon_url;
  network_manager_->FetchAccountPicturesAndBrandIcons(
      std::move(accounts), std::move(idp_info), rp_brand_icon_url,
      base::BindOnce(&AccountsFetcher::OnFetchDataForIdpSucceeded,
                     weak_ptr_factory_.GetWeakPtr(), std::move(client_metadata),
                     std::move(filtered_accounts), accounts_fetched_time,
                     client_metadata_fetched_time));
}

void AccountsFetcher::OnFetchDataForIdpSucceeded(
    const IdpNetworkRequestManager::ClientMetadata& client_metadata,
    std::vector<IdentityRequestAccountPtr> filtered_accounts,
    base::TimeTicks accounts_fetched_time,
    base::TimeTicks client_metadata_fetched_time,
    IdpNetworkRequestManager::AccountsResponse accounts,
    std::unique_ptr<IdentityProviderInfo> idp_info,
    const gfx::Image& rp_brand_icon) {
  const GURL& idp_config_url = idp_info->provider->config->config_url;

  std::vector<IdentityRequestDialogDisclosureField> disclosure_fields =
      GetDisclosureFields(idp_info->provider->fields);

  const std::string idp_for_display = FormatUrlToSite(idp_config_url);
  idp_info->data = base::MakeRefCounted<IdentityProviderData>(
      idp_for_display, idp_info->metadata,
      ClientMetadata{client_metadata.terms_of_service_url,
                     client_metadata.privacy_policy_url,
                     client_metadata.brand_icon_url, rp_brand_icon},
      idp_info->rp_context, idp_info->format, disclosure_fields,
      /*has_login_status_mismatch=*/false);
  idp_info->client_is_third_party_to_top_frame_origin =
      client_metadata.client_is_third_party_to_top_frame_origin;
  for (auto& account : accounts.accounts) {
    account->identity_provider = idp_info->data;
  }
  for (auto& account : filtered_accounts) {
    account->identity_provider = idp_info->data;
  }

  Result result;
  result.idp_config_url = idp_config_url;
  result.idp_info = std::move(idp_info);
  result.accounts = std::move(accounts);
  result.filtered_accounts = std::move(filtered_accounts);
  result.accounts_fetched_time = accounts_fetched_time;
  result.client_metadata_fetched_time = client_metadata_fetched_time;
  AddResult(std::move(result));
}

void AccountsFetcher::MarkAccountsWithLabel(
    const std::string& label,
    std::vector<IdentityRequestAccountPtr>& accounts) {
  if (label.empty()) {
    return;
  }

  // Filter out all accounts whose labels do not match the requested label.
  // Note that it is technically possible for us to end up with more than
  // one account afterwards, in which case the multiple account chooser
  // would be shown.
  size_t accounts_remaining = 0u;
  for (auto& account : accounts) {
    if (!std::ranges::contains(account->labels, label)) {
      account->is_filtered_out = true;
    } else {
      ++accounts_remaining;
    }
  }
  fedcm_metrics_->RecordNumMatchingAccounts(accounts_remaining, "AccountLabel");
}

void AccountsFetcher::MarkAccountsWithLoginHint(
    const std::string& login_hint,
    std::vector<IdentityRequestAccountPtr>& accounts) {
  if (login_hint.empty()) {
    return;
  }

  // Filter out all accounts whose ID and whose email do not match the login
  // hint. Note that it is technically possible for us to end up with more
  // than one account afterwards, in which case the multiple account chooser
  // would be shown.
  size_t accounts_remaining = 0u;
  for (auto& account : accounts) {
    if (account->is_filtered_out) {
      continue;
    }
    if (!std::ranges::contains(account->login_hints, login_hint)) {
      account->is_filtered_out = true;
    } else {
      ++accounts_remaining;
    }
  }
  fedcm_metrics_->RecordNumMatchingAccounts(accounts_remaining, "LoginHint");
}

void AccountsFetcher::MarkAccountsWithDomainHint(
    const std::string& domain_hint,
    std::vector<IdentityRequestAccountPtr>& accounts) {
  if (domain_hint.empty()) {
    return;
  }

  size_t accounts_remaining = 0u;
  for (auto& account : accounts) {
    if (account->is_filtered_out) {
      continue;
    }
    if (domain_hint == kWildcardDomainHint) {
      if (account->domain_hints.empty()) {
        account->is_filtered_out = true;
        continue;
      }
    } else if (!std::ranges::contains(account->domain_hints, domain_hint)) {
      account->is_filtered_out = true;
      continue;
    }
    ++accounts_remaining;
  }
  fedcm_metrics_->RecordNumMatchingAccounts(accounts_remaining, "DomainHint");
}

void AccountsFetcher::ComputeLoginStates(
    const GURL& idp_config_url,
    const std::string& client_id,
    std::vector<IdentityRequestAccountPtr>& accounts) {
  IdentityRequestAccount::ComputeIdpClaimedLoginStates(client_id, accounts);
  url::Origin idp_origin = url::Origin::Create(idp_config_url);
  // Populate the accounts login state.
  for (auto& account : accounts) {
    // Record when IDP and browser have different user sign-in states.
    bool idp_claimed_sign_in =
        account->idp_claimed_login_state == LoginState::kSignIn;
    account->last_used_timestamp = permission_delegate_->GetLastUsedTimestamp(
        render_frame_host_->GetLastCommittedOrigin(), embedding_origin_,
        idp_origin, account->id);

    if (idp_claimed_sign_in == account->last_used_timestamp.has_value()) {
      fedcm_metrics_->RecordSignInStateMatchStatus(
          idp_config_url, SignInStateMatchStatus::kMatch);
    } else if (idp_claimed_sign_in) {
      fedcm_metrics_->RecordSignInStateMatchStatus(
          idp_config_url, SignInStateMatchStatus::kIdpClaimedSignIn);
    } else {
      fedcm_metrics_->RecordSignInStateMatchStatus(
          idp_config_url, SignInStateMatchStatus::kBrowserObservedSignIn);
    }

    if (HasSharingPermissionOrIdpHasThirdPartyCookiesAccess(
            *render_frame_host_, /*provider_url=*/idp_config_url,
            embedding_origin_, render_frame_host_->GetLastCommittedOrigin(),
            account->id, permission_delegate_, api_permission_delegate_)) {
      LoginState browser_observed_login_state =
          account->last_used_timestamp.has_value() ? LoginState::kSignIn
                                                   : LoginState::kSignUp;
      // At this moment we can trust idp_claimed_login_state even though it's
      // controlled by the IdP.
      account->browser_trusted_login_state =
          account->idp_claimed_login_state.value_or(
              browser_observed_login_state);

      // When the IdP and browser have conflicting login states (the IdP claims
      // kSignUp via approved_clients while the browser observed kSignIn), the
      // browser's sharing permission is obsolete (e.g., the user revoked access
      // on the IdP side). Revoke it from browser storage. Note that this only
      // applies when the IdP provides approved_clients.
      if (account->idp_claimed_login_state == LoginState::kSignUp &&
          browser_observed_login_state == LoginState::kSignIn) {
        permission_delegate_->RevokeSharingPermission(
            render_frame_host_->GetLastCommittedOrigin(), embedding_origin_,
            idp_origin, account->id);
      }
    }
  }
}

void AccountsFetcher::HandleAccountsFetchFailure(
    std::unique_ptr<IdentityProviderInfo> idp_info,
    std::optional<bool> old_idp_signin_status,
    blink::mojom::FederatedRequestResult result,
    std::optional<TokenStatus> token_status,
    const FetchStatus& status,
    std::vector<IdentityRequestAccountPtr> filtered_accounts,
    base::TimeTicks accounts_fetched_time) {
  if (status.parse_status != ParseStatus::kSuccess) {
    // Log to console if response is not 200.
    MaybeAddResponseCodeToConsole(*render_frame_host_, "accounts endpoint",
                                  status.response_code);
  }
  if (!old_idp_signin_status.has_value()) {
    if (ShouldImmediatelyShowLoginDialog()) {
      // Account parsing failure is not a terminal error for active mode so we
      // only add error details to the console instead of setting res.error.
      MaybeAddAccountParsingErrorToConsole(*render_frame_host_, status, result);

      Result res;
      res.idp_config_url = idp_info->provider->config->config_url;
      res.show_active_mode_modal_dialog = true;
      res.idp_info = std::move(idp_info);
      res.filtered_accounts = std::move(filtered_accounts);
      AddResult(std::move(res));
      return;
    }

    if (IsMultiIdpActiveMode()) {
      // The login status was unknown and is now logged-out. Like a logged-out
      // IdP, offer it in the IdP picker so that the user can log in to it.
      MaybeAddAccountParsingErrorToConsole(*render_frame_host_, status, result);
      network_manager_->FetchIdpBrandIcon(
          std::move(idp_info),
          base::BindOnce(&AccountsFetcher::OnIdpWithoutAccounts,
                         weak_ptr_factory_.GetWeakPtr(), /*is_mismatch=*/false,
                         accounts_fetched_time));
      return;
    }

    // RequestHandler will log the `result` error, so we do not call
    // MaybeAddAccountParsingErrorToConsole here.
    Result res;
    res.idp_config_url = idp_info->provider->config->config_url;
    res.idp_info = std::move(idp_info);
    res.error = result;
    res.token_status = token_status;
    res.should_delay_callback = params_.rp_mode == RpMode::kPassive;
    res.filtered_accounts = std::move(filtered_accounts);
    res.accounts_fetched_time = accounts_fetched_time;
    AddResult(std::move(res));
    return;
  }

  // RequestHandler will not duplicate this log because `result` is an accounts
  // endpoint parse error (e.g., kAccountsInvalidResponse), whereas the
  // subsequent branches return browser policy errors (kRpPageNotVisible,
  // kSilentMediationFailure) or trigger mismatch UI without setting
  // res.error.
  MaybeAddAccountParsingErrorToConsole(*render_frame_host_, status, result);
  if (!IsFrameActive(render_frame_host_->GetMainFrame())) {
    Result res;
    res.idp_config_url = idp_info->provider->config->config_url;
    res.idp_info = std::move(idp_info);
    res.error = FederatedRequestResult::kRpPageNotVisible;
    res.token_status = TokenStatus::kRpPageNotVisible;
    res.should_delay_callback = true;
    res.filtered_accounts = std::move(filtered_accounts);
    res.accounts_fetched_time = accounts_fetched_time;
    AddResult(std::move(res));
    return;
  }

  if (params_.mediation_requirement == MediationRequirement::kSilent) {
    // By this moment we know that the user has granted permission in the
    // past for the RP/IdP. Because otherwise we have returned already in
    // `ShouldFailBeforeFetchingAccounts`. It means that we don't need to show
    // any UI to respect `mediation: silent`.
    Result res;
    res.idp_config_url = idp_info->provider->config->config_url;
    res.idp_info = std::move(idp_info);
    res.error = FederatedRequestResult::kSilentMediationFailure;
    res.token_status = TokenStatus::kSilentMediationFailure;
    res.should_delay_callback = true;
    res.filtered_accounts = std::move(filtered_accounts);
    res.accounts_fetched_time = accounts_fetched_time;
    AddResult(std::move(res));
    return;
  }

  // We are going to show mismatch UI, so fetch the brand icon URL (needed
  // at least for passive mode). We currently never need the RP icon for
  // mismatch UI.
  network_manager_->FetchIdpBrandIcon(
      std::move(idp_info),
      base::BindOnce(&AccountsFetcher::OnIdpWithoutAccounts,
                     weak_ptr_factory_.GetWeakPtr(), /*is_mismatch=*/true,
                     accounts_fetched_time));
}

void AccountsFetcher::OnIdpWithoutAccounts(
    bool is_mismatch,
    base::TimeTicks accounts_fetched_time,
    std::unique_ptr<IdentityProviderInfo> idp_info) {
  const std::string idp_for_display =
      FormatUrlToSite(idp_info->provider->config->config_url);
  idp_info->data = base::MakeRefCounted<IdentityProviderData>(
      idp_for_display, idp_info->metadata,
      ClientMetadata{GURL(), GURL(), GURL(), gfx::Image()},
      idp_info->rp_context, idp_info->format,
      GetDisclosureFields(idp_info->provider->fields),
      /*has_login_status_mismatch=*/is_mismatch);

  Result res;
  res.idp_config_url = idp_info->provider->config->config_url;
  res.idp_info = std::move(idp_info);
  res.has_no_accounts = true;
  res.accounts_fetched_time = accounts_fetched_time;
  AddResult(std::move(res));
}

void AccountsFetcher::SendFailedTokenRequestMetrics(
    const GURL& metrics_endpoint,
    blink::mojom::FederatedRequestResult result,
    bool did_show_ui) {
  CHECK(IsMetricsEndpointEnabled(), base::NotFatalUntil::M158);
  if (!metrics_endpoint.is_valid()) {
    return;
  }

  network_manager_->SendFailedTokenRequestMetrics(
      metrics_endpoint, did_show_ui,
      FederatedRequestResultToMetricsEndpointErrorCode(result));
}

void AccountsFetcher::AddResult(Result&& result) {
  results_.push_back(std::move(result));
  --num_pending_requests_;
  CHECK_GE(num_pending_requests_, 0);
  if (num_pending_requests_ == 0) {
    std::move(callback_).Run(well_known_and_config_fetched_time_,
                             std::move(results_));
  }
}

bool AccountsFetcher::ShouldImmediatelyShowLoginDialog() const {
  return params_.rp_mode == RpMode::kActive && request_get_infos_.size() == 1u;
}

bool AccountsFetcher::IsMultiIdpActiveMode() const {
  return IsActiveModeMultipleIdentityProvidersEnabled() &&
         params_.rp_mode == RpMode::kActive && request_get_infos_.size() > 1u;
}

}  // namespace content::webid
