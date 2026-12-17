// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/config_fetcher.h"

#include <string>

#include "base/check.h"
#include "base/strings/stringprintf.h"
#include "content/browser/webid/flags.h"
#include "content/browser/webid/webid_utils.h"
#include "net/base/schemeful_site.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-shared.h"
#include "ui/gfx/color_utils.h"

namespace content::webid {

namespace {

// Maximum number of provider URLs in the well-known file.
// TODO(cbiesinger): Determine what the right number is.
static constexpr size_t kMaxProvidersInWellKnownFile = 1ul;

void SetError(ConfigFetcher::FetchResult& fetch_result,
              blink::mojom::FederatedRequestResult result,
              RequestIdTokenStatus token_status,
              std::optional<std::string> additional_console_error_message) {
  fetch_result.error = ConfigFetcher::FetchError(
      result, token_status, additional_console_error_message);
}

// Returns `value` as a URL if it's an absolute HTTP(S) URL same-site with
// `config_url`. Otherwise, returns an empty URL, after logging a console
// warning if `value` is non-empty. These URLs are shown as links to the
// identity provider's own pages, so they must be on its site, but they don't
// need to be on the same origin as the config file.
GURL ParseSameSiteUrl(const GURL& config_url,
                      const std::string& value,
                      const char* key,
                      RenderFrameHost& render_frame_host) {
  if (value.empty()) {
    return GURL();
  }
  GURL url(value);
  if (url.is_valid() && url.SchemeIsHTTPOrHTTPS() &&
      net::SchemefulSite::IsSameSite(config_url, url)) {
    return url;
  }
  render_frame_host.AddMessageToConsole(
      blink::mojom::ConsoleMessageLevel::kWarning,
      base::StringPrintf(
          "The FedCM %s in the well-known file is ignored because it isn't an "
          "absolute HTTP(S) URL that is same-site with the config URL.",
          key));
  return GURL();
}

// Sets the identity provider's links in the metadata of `fetch_result` from its
// well-known file, leaving out the ones that `ParseSameSiteUrl()` rejects.
void SetValidIdpLinksFromWellKnown(ConfigFetcher::FetchResult& fetch_result,
                                   RenderFrameHost& render_frame_host) {
  IdentityProviderMetadata& metadata = *fetch_result.metadata;
  const GURL& config_url = fetch_result.identity_provider_config_url;
  const IdpNetworkRequestManager::WellKnown& well_known =
      fetch_result.wellknown;
  metadata.account_management_url =
      ParseSameSiteUrl(config_url, well_known.account_management_url,
                       "account_management_url", render_frame_host);
  metadata.privacy_policy_url =
      ParseSameSiteUrl(config_url, well_known.privacy_policy_url,
                       "privacy_policy_url", render_frame_host);
  metadata.terms_of_service_url =
      ParseSameSiteUrl(config_url, well_known.terms_of_service_url,
                       "terms_of_service_url", render_frame_host);
}

}  // namespace

using blink::mojom::FederatedRequestResult;
using TokenStatus = RequestIdTokenStatus;

ConfigFetcher::FetchError::FetchError(const FetchError&) = default;

ConfigFetcher::FetchError::FetchError(
    blink::mojom::FederatedRequestResult result,
    RequestIdTokenStatus token_status,
    std::optional<std::string> additional_console_error_message)
    : result(result),
      token_status(token_status),
      additional_console_error_message(
          std::move(additional_console_error_message)) {}

ConfigFetcher::FetchError::~FetchError() = default;

ConfigFetcher::FetchResult::FetchResult() = default;
ConfigFetcher::FetchResult::FetchResult(const FetchResult&) = default;
ConfigFetcher::FetchResult::~FetchResult() = default;

ConfigFetcher::ConfigFetcher(RenderFrameHost& render_frame_host,
                             IdpNetworkRequestManager* network_manager)
    : render_frame_host_(render_frame_host),
      network_manager_(network_manager) {}

ConfigFetcher::~ConfigFetcher() = default;

void ConfigFetcher::Start(const std::vector<FetchRequest>& requested_providers,
                          int icon_ideal_size,
                          int icon_minimum_size,
                          RequesterCallback callback) {
  callback_ = std::move(callback);

  for (const auto& request : requested_providers) {
    FetchResult fetch_result;
    fetch_result.identity_provider_config_url =
        request.identity_provider_config_url;
    fetch_result.force_skip_well_known_enforcement =
        request.force_skip_well_known_enforcement;
    fetch_results_.push_back(std::move(fetch_result));

    pending_well_known_fetches_.insert(request.identity_provider_config_url);
    pending_config_fetches_.insert(request.identity_provider_config_url);
  }

  // In a separate loop to avoid invalidating references when adding elements to
  // `fetch_results_`.
  for (FetchResult& fetch_result : fetch_results_) {
    // Pass 0, 0 to skip parsing well-known `branding.icons`; FedCM still reads
    // IdP branding from the config file below.
    // TODO(crbug.com/593559678): Pass `icon_ideal_size` and `icon_minimum_size`
    // here to fetch IdP branding from `.well-known/web-identity`.
    network_manager_->FetchWellKnown(
        fetch_result.identity_provider_config_url,
        /*brand_icon_ideal_size=*/0, /*brand_icon_minimum_size=*/0,
        base::BindOnce(&ConfigFetcher::OnWellKnownFetched,
                       weak_ptr_factory_.GetWeakPtr(), std::ref(fetch_result)));
    network_manager_->FetchConfig(
        fetch_result.identity_provider_config_url, icon_ideal_size,
        icon_minimum_size,
        base::BindOnce(&ConfigFetcher::OnConfigFetched,
                       weak_ptr_factory_.GetWeakPtr(), std::ref(fetch_result)));
  }
}

void ConfigFetcher::OnWellKnownFetched(
    FetchResult& fetch_result,
    FetchStatus status,
    const IdpNetworkRequestManager::WellKnown& well_known) {
  pending_well_known_fetches_.erase(fetch_result.identity_provider_config_url);

  constexpr char kWellKnownFileStr[] = "well-known file";

  if (status.parse_status != ParseStatus::kSuccess &&
      !ShouldSkipWellKnownEnforcementForIdp(fetch_result)) {
    std::optional<std::string> additional_console_error_message =
        ComputeConsoleMessageForHttpResponseCode(kWellKnownFileStr,
                                                 status.response_code);

    switch (status.parse_status) {
      case ParseStatus::kHttpNotFoundError: {
        OnError(fetch_result, FederatedRequestResult::kWellKnownHttpNotFound,
                TokenStatus::kWellKnownHttpNotFound,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kNoResponseError: {
        OnError(fetch_result, FederatedRequestResult::kWellKnownNoResponse,
                TokenStatus::kWellKnownNoResponse,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kBlockedByConnectionAllowlist: {
        OnError(fetch_result,
                FederatedRequestResult::kWellKnownBlockedByConnectionAllowlist,
                TokenStatus::kWellKnownBlockedByConnectionAllowlist,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kInvalidResponseError: {
        OnError(fetch_result, FederatedRequestResult::kWellKnownInvalidResponse,
                TokenStatus::kWellKnownInvalidResponse,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kEmptyListError: {
        OnError(fetch_result, FederatedRequestResult::kWellKnownListEmpty,
                TokenStatus::kWellKnownListEmpty,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kInvalidContentTypeError: {
        OnError(fetch_result,
                FederatedRequestResult::kWellKnownInvalidContentType,
                TokenStatus::kWellKnownInvalidContentType,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kUseNativeUiDelegation:
      case ParseStatus::kSuccess: {
        NOTREACHED();
      }
    }
  }

  fetch_result.wellknown = std::move(well_known);

  RunCallbackIfDone();
}

void ConfigFetcher::OnConfigFetched(
    FetchResult& fetch_result,
    FetchStatus status,
    IdpNetworkRequestManager::Endpoints endpoints,
    IdentityProviderMetadata idp_metadata) {
  pending_config_fetches_.erase(fetch_result.identity_provider_config_url);

  constexpr char kConfigFileStr[] = "config file";

  if (status.parse_status != ParseStatus::kSuccess) {
    std::optional<std::string> additional_console_error_message =
        ComputeConsoleMessageForHttpResponseCode(kConfigFileStr,
                                                 status.response_code);

    switch (status.parse_status) {
      case ParseStatus::kHttpNotFoundError: {
        OnError(fetch_result, FederatedRequestResult::kConfigHttpNotFound,
                TokenStatus::kConfigHttpNotFound,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kBlockedByConnectionAllowlist: {
        OnError(fetch_result,
                FederatedRequestResult::kConfigBlockedByConnectionAllowlist,
                TokenStatus::kConfigBlockedByConnectionAllowlist,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kNoResponseError: {
        OnError(fetch_result, FederatedRequestResult::kConfigNoResponse,
                TokenStatus::kConfigNoResponse,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kInvalidResponseError: {
        OnError(fetch_result, FederatedRequestResult::kConfigInvalidResponse,
                TokenStatus::kConfigInvalidResponse,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kInvalidContentTypeError: {
        OnError(fetch_result, FederatedRequestResult::kConfigInvalidContentType,
                TokenStatus::kConfigInvalidContentType,
                additional_console_error_message);
        return;
      }
      case ParseStatus::kEmptyListError: {
        NOTREACHED() << "kEmptyListError is undefined for OnConfigFetched";
      }
      case ParseStatus::kUseNativeUiDelegation:
      case ParseStatus::kSuccess: {
        NOTREACHED();
      }
    }
  }

  if (!idp_metadata.brand_background_color && idp_metadata.brand_text_color) {
    idp_metadata.brand_text_color = std::nullopt;
    render_frame_host_->AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kWarning,
        "The FedCM text color is ignored because background color was not "
        "provided");
  }
  if (idp_metadata.brand_background_color && idp_metadata.brand_text_color) {
    float text_contrast_ratio = color_utils::GetContrastRatio(
        *idp_metadata.brand_background_color, *idp_metadata.brand_text_color);
    if (text_contrast_ratio < color_utils::kMinimumReadableContrastRatio) {
      idp_metadata.brand_text_color = std::nullopt;
      render_frame_host_->AddMessageToConsole(
          blink::mojom::ConsoleMessageLevel::kWarning,
          "The FedCM text color is ignored because it does not contrast enough "
          "with the provided background color");
    }
  }

  fetch_result.endpoints = endpoints;
  fetch_result.metadata = idp_metadata;

  RunCallbackIfDone();
}

void ConfigFetcher::OnError(
    FetchResult& fetch_result,
    blink::mojom::FederatedRequestResult result,
    RequestIdTokenStatus token_status,
    std::optional<std::string> additional_console_error_message) {
  SetError(fetch_result, result, token_status,
           additional_console_error_message);
  RunCallbackIfDone();
}

void ConfigFetcher::ValidateAndMaybeSetError(FetchResult& result) {
  // This function validates fetch results, by analyzing the config file and
  // the well-known file.
  // If the validation fails, this function sets the "error" property in the
  // result.

  if (result.error) {
    // A fetch error was already recorded earlier (e.g. a network error).
    return;
  }

  // Validates the config file. A valid config file must have:
  //
  // (a) a token endpoint same-origin url
  // (b) an accounts endpoint same-origin url
  // (c) optionally, a login_url same-origin url
  //
  // If one of these conditions are not met (e.g. one of the urls are not
  // valid), we consider the config file invalid.

  bool is_token_valid = IsEndpointSameOrigin(
      result.identity_provider_config_url, result.endpoints.token);
  bool is_vc_endpoint_valid =
      !IsDelegationEnabled() || result.endpoints.issuance.is_empty() ||
      IsEndpointSameOrigin(result.identity_provider_config_url,
                           result.endpoints.issuance);
  bool is_accounts_valid =
      IsEndpointSameOrigin(result.identity_provider_config_url,
                           result.endpoints.accounts) ||
      (IsLightweightModeEnabled() && result.endpoints.accounts.is_empty());

  bool is_login_url_valid =
      result.metadata &&
      IsEndpointSameOrigin(result.identity_provider_config_url,
                           result.metadata->idp_login_url);

  if (!is_token_valid || !is_accounts_valid || !is_login_url_valid ||
      !is_vc_endpoint_valid) {
    std::string console_message =
        "Config file is missing or has an invalid URL for the following:\n";
    if (!is_token_valid) {
      console_message += "\"id_assertion_endpoint\"\n";
    }
    if (!is_accounts_valid) {
      console_message += "\"accounts_endpoint\"\n";
    }
    if (!is_login_url_valid) {
      console_message += "\"login_url\"\n";
    }
    if (!is_vc_endpoint_valid) {
      console_message += "\"vc_issuance_endpoint\"\n";
    }

    SetError(result, FederatedRequestResult::kConfigInvalidResponse,
             TokenStatus::kConfigInvalidResponse, console_message);
    return;
  }

  // Validates the well-known file.

  // A well-known is valid if:
  //
  // (a) a chrome://flag has been set to bypass the check or
  // (b) the well-known has an accounts_endpoint/login_url attribute that
  //     match the one in the config file or
  // (c) the well-known file has a providers_url list of size 1 and that
  //     contains the config url passed in the JS call

  // (a)
  if (ShouldSkipWellKnownEnforcementForIdp(result)) {
    return;
  }

  // (b)
  bool is_wellknown_accounts_valid =
      result.wellknown.accounts.is_valid() ||
      (IsLightweightModeEnabled() && result.wellknown.accounts.is_empty());

  if (is_wellknown_accounts_valid && result.wellknown.login_url.is_valid() &&
      result.metadata && result.metadata->idp_login_url.is_valid()) {
    // Behind the AuthZ flag, it is valid for IdPs to have valid configURLs
    // by announcing their accounts_endpoint and their login_urls in the
    // .well-known file. When that happens, and both of these urls match the
    // contents of their configURLs, the browser knows that they don't
    // contain any extra data embedded in them, so they can used as a valid
    // configURL without checking for its presence in the provider_urls array.
    if (result.endpoints.accounts != result.wellknown.accounts ||
        result.metadata->idp_login_url != result.wellknown.login_url) {
      SetError(result, FederatedRequestResult::kConfigInvalidResponse,
               TokenStatus::kConfigInvalidResponse,
               "The well-known file contains an accounts endpoint or login_url "
               "that doesn't match the one in the configURL");
    }
    return;
  }

  // (c)
  //
  // The config url from the API call:
  // navigator.credentials.get({
  //   federated: {
  //     providers: [{
  //       configURL: "https://foo.idp.example/fedcm.json",
  //       clientId: "1234"
  //     }],
  //   }
  // });
  //
  // must match the one in the well-known file:
  //
  // {
  //   "provider_urls": [
  //     "https://foo.idp.example/fedcm.json"
  //   ]
  // }

  if (result.wellknown.provider_urls.size() > kMaxProvidersInWellKnownFile) {
    SetError(result, FederatedRequestResult::kWellKnownTooBig,
             TokenStatus::kWellKnownTooBig,
             /*additional_console_error_message=*/std::nullopt);
    return;
  }

  bool provider_url_is_valid = (result.wellknown.provider_urls.count(
                                    result.identity_provider_config_url) != 0);

  if (!provider_url_is_valid) {
    SetError(result, FederatedRequestResult::kConfigNotInWellKnown,
             TokenStatus::kConfigNotInWellKnown,
             /*additional_console_error_message=*/std::nullopt);
    return;
  }
}

void ConfigFetcher::RunCallbackIfDone() {
  if (!pending_config_fetches_.empty() ||
      !pending_well_known_fetches_.empty()) {
    return;
  }

  for (auto& result : fetch_results_) {
    // Like the config file's warnings, e.g. for its brand colors, the links'
    // warnings are logged even if the identity provider fails validation below.
    if (result.metadata) {
      SetValidIdpLinksFromWellKnown(result, *render_frame_host_);
    }
    ValidateAndMaybeSetError(result);
  }

  std::move(callback_).Run(std::move(fetch_results_));
}

bool ConfigFetcher::ShouldSkipWellKnownEnforcementForIdp(
    const FetchResult& fetch_result) {
  if (IsWithoutWellKnownEnforcementEnabled()) {
    return true;
  }
  if (fetch_result.force_skip_well_known_enforcement) {
    return true;
  }

  // Skip if RP and IDP are same-site.
  return net::SchemefulSite::IsSameSite(
      render_frame_host_->GetLastCommittedOrigin(),
      url::Origin::Create(fetch_result.identity_provider_config_url));
}

}  // namespace content::webid
