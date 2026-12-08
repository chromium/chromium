// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/delegation/email_verifier_network_request_manager.h"

#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/task/sequenced_task_runner.h"
#include "base/values.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/webid/flags.h"
#include "content/browser/webid/network_request_manager.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/weak_document_ptr.h"
#include "net/base/isolation_info.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/base/url_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "url/origin.h"

namespace content::webid {

namespace {
// Path to find the well-known file for email verification.
constexpr char kWellKnownPath[] = "/.well-known/email-verification";

// Well-known file JSON keys
constexpr char kIssuerKey[] = "issuer";
constexpr char kIssuanceEndpointKey[] = "issuance_endpoint";
constexpr char kJwksUriKey[] = "jwks_uri";
constexpr char kSigningAlgValuesSupportedKey[] = "signing_alg_values_supported";
// Optional issuer branding, in the same format as the FedCM config file's
// `branding` dictionary.
constexpr char kBrandingKey[] = "branding";
constexpr char kBrandingIconsKey[] = "icons";

// Size constraints, in pixels, for selecting the issuer logo from
// `branding.icons`. The desktop permission popup renders the logo at 20x20
// DIPs: prefer an icon that is crisp on 2x displays, but accept any icon that
// covers at least 1x.
// TODO(crbug.com/576739997): Let the embedder provide these sizes once the
// Android bottom sheet (32dp) also shows the logo.
constexpr int kBrandIconIdealSize = 40;
constexpr int kBrandIconMinimumSize = 20;

// Shared between the well-known files and config files
constexpr char kIssuanceTokenKey[] = "issuance_token";

void OnWellKnownParsed(
    EmailVerifierNetworkRequestManager::FetchWellKnownCallback callback,
    const GURL& well_known_url,
    FetchStatus fetch_status,
    std::optional<base::DictValue> result) {
  EmailVerifierNetworkRequestManager::WellKnown well_known;

  if (fetch_status.parse_status != ParseStatus::kSuccess) {
    std::move(callback).Run(fetch_status, std::move(well_known));
    return;
  }

  // The document must name the issuer it was fetched under, compared
  // byte-for-byte, so that a document served at one identity cannot claim
  // another.
  //
  // TODO(crbug.com/565774086): also reject a document that omits `issuer`.
  // It is required, but Google's issuer does not publish it yet.
  const base::Value* issuer = result->Find(kIssuerKey);
  if (issuer && (!issuer->is_string() ||
                 issuer->GetString() !=
                     url::Origin::Create(well_known_url).Serialize())) {
    std::move(callback).Run(
        {ParseStatus::kInvalidResponseError, fetch_status.response_code},
        std::move(well_known));
    return;
  }

  well_known.issuance_endpoint =
      ExtractEndpoint(well_known_url, *result, kIssuanceEndpointKey);
  well_known.jwks_uri = ExtractEndpoint(well_known_url, *result, kJwksUriKey);

  const base::ListValue* signing_alg_values_supported_list =
      result->FindList(kSigningAlgValuesSupportedKey);
  if (signing_alg_values_supported_list) {
    for (const auto& value : *signing_alg_values_supported_list) {
      if (value.is_string() && !value.GetString().empty()) {
        well_known.signing_alg_values_supported.push_back(value.GetString());
      }
    }
  }

  // A missing or malformed `branding` is not an error.
  if (const base::DictValue* branding = result->FindDict(kBrandingKey)) {
    if (const base::ListValue* icons = branding->FindList(kBrandingIconsKey)) {
      well_known.brand_icon_url = FindBestMatchingIconUrl(
          *icons, kBrandIconIdealSize, kBrandIconMinimumSize, well_known_url);
    }
  }
  // The logo is shown in browser UI, so don't fetch it over an insecure
  // connection.
  if (!network::IsUrlPotentiallyTrustworthy(well_known.brand_icon_url)) {
    well_known.brand_icon_url = GURL();
  }

  if (well_known.issuance_endpoint.is_empty() ||
      well_known.signing_alg_values_supported.empty()) {
    std::move(callback).Run(
        {ParseStatus::kInvalidResponseError, fetch_status.response_code},
        std::move(well_known));
    return;
  }

  std::move(callback).Run({ParseStatus::kSuccess, fetch_status.response_code},
                          std::move(well_known));
}

void OnTokenRequestParsed(
    EmailVerifierNetworkRequestManager::TokenRequestCallback callback,
    FetchStatus fetch_status,
    std::optional<base::DictValue> result) {
  EmailVerifierNetworkRequestManager::TokenResult token_result;

  bool parse_succeeded = fetch_status.parse_status == ParseStatus::kSuccess;
  if (!parse_succeeded) {
    std::move(callback).Run(fetch_status, std::move(token_result));
    return;
  }

  const std::string* issuance_token = result->FindString(kIssuanceTokenKey);

  if (issuance_token) {
    token_result.token = base::Value(*issuance_token);
    std::move(callback).Run({ParseStatus::kSuccess, fetch_status.response_code},
                            std::move(token_result));
    return;
  }

  std::move(callback).Run(
      {ParseStatus::kInvalidResponseError, fetch_status.response_code},
      std::move(token_result));
}

}  // namespace

EmailVerifierNetworkRequestManager::WellKnown::WellKnown() = default;
EmailVerifierNetworkRequestManager::WellKnown::~WellKnown() = default;
EmailVerifierNetworkRequestManager::WellKnown::WellKnown(const WellKnown&) =
    default;

EmailVerifierNetworkRequestManager::TokenResult::TokenResult() = default;
EmailVerifierNetworkRequestManager::TokenResult::~TokenResult() = default;
EmailVerifierNetworkRequestManager::TokenResult::TokenResult(TokenResult&&) =
    default;

// static
std::unique_ptr<EmailVerifierNetworkRequestManager>
EmailVerifierNetworkRequestManager::Create(RenderFrameHostImpl* host) {
  return std::make_unique<EmailVerifierNetworkRequestManager>(
      host->GetLastCommittedOrigin(),
      host->GetStoragePartition()->GetURLLoaderFactoryForBrowserProcess(),
      host->BuildClientSecurityState(), host->GetFrameTreeNodeId(),
      host->GetWeakDocumentPtr());
}

EmailVerifierNetworkRequestManager::EmailVerifierNetworkRequestManager(
    const url::Origin& relying_party_origin,
    scoped_refptr<network::SharedURLLoaderFactory> loader_factory,
    network::mojom::ClientSecurityStatePtr client_security_state,
    FrameTreeNodeId frame_tree_node_id,
    WeakDocumentPtr initiator_document)
    : NetworkRequestManager(
          relying_party_origin,
          loader_factory,
          std::move(client_security_state),
          network::mojom::RequestDestination::kEmailVerification,
          frame_tree_node_id,
          std::move(initiator_document)) {}

EmailVerifierNetworkRequestManager::~EmailVerifierNetworkRequestManager() =
    default;

net::NetworkTrafficAnnotationTag
EmailVerifierNetworkRequestManager::CreateTrafficAnnotation() {
  return net::DefineNetworkTrafficAnnotation("email_verification", R"(
        semantics {
          sender: "Email Verification"
          description:
            "The email verification API allows websites to receive a verified "
            "email token from the issuer."
          trigger:
            "A website adds an email field which contains an issuance token, "
            "and the website has an 'emailverified' event listener for the "
            "field."
          data:
            "The request either does not contain any user data or may contain "
            "the email to be verified."
          user_data {
            type: EMAIL
          }
          internal {
            contacts {
              owners: "//content/browser/webid/OWNERS"
            }
          }
          destination: OTHER
          last_reviewed: "2025-10-24"
        }
        policy {
          cookies_allowed: YES
          cookies_store: "user"
          setting: "The browser, on behalf of the user, sends a request to the"
            " email provider to obtain a verification token."
          policy_exception_justification:
            "Not implemented, these fetches are only used for web platform "
            "APIs."
        })");
}

void EmailVerifierNetworkRequestManager::FetchWellKnown(
    const GURL& provider,
    FetchWellKnownCallback callback) {
  GURL::Replacements replacements;
  replacements.SetPathStr(kWellKnownPath);
  GURL well_known_url = provider.ReplaceComponents(replacements);

  DownloadAndParseUncredentialedUrl(
      well_known_url,
      base::BindOnce(&OnWellKnownParsed, std::move(callback), well_known_url));
}

void EmailVerifierNetworkRequestManager::SendTokenRequest(
    const GURL& token_url,
    const std::string& post_data,
    const net::HttpRequestHeaders& extra_headers,
    TokenRequestCallback callback) {
  std::unique_ptr<network::ResourceRequest> resource_request =
      CreateCredentialedResourceRequest(
          token_url, CredentialedResourceRequestType::kNoOrigin);
  resource_request->request_initiator = url::Origin();
  resource_request->headers.MergeFrom(extra_headers);

  DownloadJsonAndParse(
      std::move(resource_request), post_data,
      base::BindOnce(&OnTokenRequestParsed, std::move(callback)),
      /*allow_http_error_results=*/false,
      /*content_type=*/"application/json");
}

void EmailVerifierNetworkRequestManager::DownloadAndParseUncredentialedUrl(
    const GURL& url,
    ParseJsonCallback callback) {
  std::unique_ptr<network::ResourceRequest> resource_request =
      CreateUncredentialedResourceRequest(url,
                                          /*send_origin=*/false,
                                          /*follow_redirects=*/true);
  DownloadJsonAndParse(std::move(resource_request),
                       /*post_data=*/std::nullopt, std::move(callback));
}

}  // namespace content::webid
