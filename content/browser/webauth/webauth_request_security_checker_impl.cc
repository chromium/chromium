// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webauth/webauth_request_security_checker_impl.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/containers/enum_set.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_number_conversions.h"
#include "components/webauthn/core/browser/remote_validation.h"
#include "components/webauthn/core/browser/webauthn_security_utils.h"
#include "content/browser/bad_message.h"
#include "content/browser/connection_allowlist_utils.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/renderer_host/render_frame_host_csp_context.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_authentication_delegate.h"
#include "content/public/common/content_client.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_transport_protocol.h"
#include "mojo/public/cpp/bindings/clone_traits.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/base/url_util.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/mojom/webauthn/authenticator.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"
#include "url/url_util.h"

#if !BUILDFLAG(IS_ANDROID)
#include "content/public/browser/authenticator_request_client_delegate.h"
#endif

namespace content {

namespace {
blink::mojom::AuthenticatorStatus ToAuthenticatorStatus(
    webauthn::ValidationStatus status) {
  switch (status) {
    case webauthn::ValidationStatus::kSuccess:
      return blink::mojom::AuthenticatorStatus::SUCCESS;
    case webauthn::ValidationStatus::kOpaqueDomain:
      return blink::mojom::AuthenticatorStatus::OPAQUE_DOMAIN;
    case webauthn::ValidationStatus::kInvalidProtocol:
      return blink::mojom::AuthenticatorStatus::INVALID_PROTOCOL;
    case webauthn::ValidationStatus::kInvalidDomain:
      return blink::mojom::AuthenticatorStatus::INVALID_DOMAIN;
    case webauthn::ValidationStatus::kBadRelyingPartyId:
      return blink::mojom::AuthenticatorStatus::BAD_RELYING_PARTY_ID;
    case webauthn::ValidationStatus::kJsonParseError:
      return blink::mojom::AuthenticatorStatus::
          BAD_RELYING_PARTY_ID_JSON_PARSE_ERROR;
    case webauthn::ValidationStatus::kNoJsonMatchHitLimits:
      return blink::mojom::AuthenticatorStatus::
          BAD_RELYING_PARTY_ID_NO_JSON_MATCH_HIT_LIMITS;
    case webauthn::ValidationStatus::kNoJsonMatch:
      return blink::mojom::AuthenticatorStatus::
          BAD_RELYING_PARTY_ID_NO_JSON_MATCH;
    case webauthn::ValidationStatus::kAttemptedFetch:
      return blink::mojom::AuthenticatorStatus::
          BAD_RELYING_PARTY_ID_ATTEMPTED_FETCH;
    case webauthn::ValidationStatus::kWrongContentType:
      return blink::mojom::AuthenticatorStatus::
          BAD_RELYING_PARTY_ID_WRONG_CONTENT_TYPE;
  }
}

void RecordNonCanonicalRpIdOutcomeAndRun(
    ukm::SourceId ukm_source_id,
    webauthn::RpIdCanonicalForm rp_id_form,
    base::OnceCallback<void(blink::mojom::AuthenticatorStatus)> callback,
    blink::mojom::AuthenticatorStatus status) {
  const auto outcome =
      status == blink::mojom::AuthenticatorStatus::SUCCESS
          ? WebAuthRequestSecurityCheckerImpl::NonCanonicalRpIdOutcome::kAllowed
          : WebAuthRequestSecurityCheckerImpl::NonCanonicalRpIdOutcome::
                kRejected;
  base::UmaHistogramEnumeration(
      rp_id_form == webauthn::RpIdCanonicalForm::kCanonicalAfterLowercasing
          ? "WebAuthentication.NonCanonicalRpIdOutcome.CaseOnly"
          : "WebAuthentication.NonCanonicalRpIdOutcome.Other",
      outcome);
  ukm::builders::WebAuthn_NonCanonicalRpId(ukm_source_id)
      .SetCanonicalForm(static_cast<int64_t>(rp_id_form))
      .SetOutcome(static_cast<int64_t>(outcome))
      .Record(ukm::UkmRecorder::Get());
  std::move(callback).Run(status);
}

}  // namespace

WebAuthRequestSecurityCheckerImpl::WebAuthRequestSecurityCheckerImpl(
    RenderFrameHost* host)
    : render_frame_host_(host) {}

WebAuthRequestSecurityCheckerImpl::~WebAuthRequestSecurityCheckerImpl() =
    default;

bool WebAuthRequestSecurityCheckerImpl::IsSameOriginWithAncestors(
    const url::Origin& origin) {
  RenderFrameHost* parent = render_frame_host_->GetParentOrOuterDocument();
  while (parent) {
    if (!parent->GetLastCommittedOrigin().IsSameOriginWith(origin)) {
      return false;
    }
    parent = parent->GetParentOrOuterDocument();
  }
  return true;
}

blink::mojom::AuthenticatorStatus
WebAuthRequestSecurityCheckerImpl::ValidateOrigin(
    const url::Origin& caller_origin) {
  return ToAuthenticatorStatus(
      webauthn::OriginAllowedToMakeWebAuthnRequests(caller_origin));
}

blink::mojom::AuthenticatorStatus
WebAuthRequestSecurityCheckerImpl::ValidateAncestorOrigins(
    const url::Origin& origin,
    RequestType type,
    bool uses_remote_client_data_json,
    bool* is_cross_origin) {
  if (render_frame_host_->IsNestedWithinFencedFrame()) {
    bad_message::ReceivedBadMessage(
        render_frame_host_->GetProcess(),
        bad_message::BadMessageReason::AUTH_INVALID_FENCED_FRAME);
    return blink::mojom::AuthenticatorStatus::NOT_ALLOWED_ERROR;
  }

  *is_cross_origin = !IsSameOriginWithAncestors(origin);

  if (!GetContentClient()
           ->browser()
           ->GetWebAuthenticationDelegate()
           ->IsWebAuthnAllowedForDocument(*render_frame_host_)) {
    return blink::mojom::AuthenticatorStatus::NOT_ALLOWED_IN_FRAME_CONTEXT;
  }

  if (uses_remote_client_data_json &&
      !render_frame_host_->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::
              kPublicKeyCredentialsRemoteClientDataJson)) {
    return blink::mojom::AuthenticatorStatus::NOT_ALLOWED_ERROR;
  }

  // Requests in cross-origin iframes are permitted if enabled via permissions
  // policy and for SPC requests.
  if (type == RequestType::kMakeCredential &&
      render_frame_host_->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::
              kPublicKeyCredentialsCreate)) {
    return blink::mojom::AuthenticatorStatus::SUCCESS;
  }
  if (type == RequestType::kGetAssertion &&
      render_frame_host_->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kPublicKeyCredentialsGet)) {
    return blink::mojom::AuthenticatorStatus::SUCCESS;
  }
  // For credential creation, SPC credentials (i.e., credentials with the
  // "payment" extension) may use either the 'publickey-credentials-create' or
  // 'payment' permissions policy.
  if (type == RequestType::kMakePaymentCredential) {
    if (render_frame_host_->IsFeatureEnabled(
            network::mojom::PermissionsPolicyFeature::
                kPublicKeyCredentialsCreate) ||
        render_frame_host_->IsFeatureEnabled(
            network::mojom::PermissionsPolicyFeature::kPayment)) {
      return blink::mojom::AuthenticatorStatus::SUCCESS;
    }
  }

  if (type == RequestType::kGetPaymentCredentialAssertion &&
      render_frame_host_->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kPayment)) {
    return blink::mojom::AuthenticatorStatus::SUCCESS;
  }
  // TODO(crbug.com/347727501): Add a permissions policy for report.
  if (type == RequestType::kReport) {
    return blink::mojom::AuthenticatorStatus::SUCCESS;
  }

  return blink::mojom::AuthenticatorStatus::NOT_ALLOWED_ERROR;
}

std::unique_ptr<webauthn::RemoteValidation>
WebAuthRequestSecurityCheckerImpl::ValidateDomainAndRelyingPartyID(
    const url::Origin& caller_origin,
    const std::string& relying_party_id,
    RequestType request_type,
    const std::optional<RemoteDesktopParams>& remote_desktop_client_override,
    base::OnceCallback<void(blink::mojom::AuthenticatorStatus)> callback) {
  if (!GetContentClient()
           ->browser()
           ->GetWebAuthenticationDelegate()
           ->IsWebAuthnAllowedForDocument(*render_frame_host_)) {
    std::move(callback).Run(
        blink::mojom::AuthenticatorStatus::NOT_ALLOWED_IN_FRAME_CONTEXT);
    return nullptr;
  }

  if (remote_desktop_client_override.has_value()) {
    // SECURITY: the override origin comes from the renderer process and should
    // not be trusted by default. We only allow its use when the `caller_origin`
    // is explicitly allowlisted through device level enterprise policy.
    if (!GetContentClient()
             ->browser()
             ->GetWebAuthenticationDelegate()
             ->OriginMayUseRemoteDesktopClientOverride(
                 render_frame_host_->GetBrowserContext(), caller_origin)) {
      std::move(callback).Run(
          blink::mojom::AuthenticatorStatus::
              REMOTE_DESKTOP_CLIENT_OVERRIDE_NOT_AUTHORIZED);
      return nullptr;
    }
  }

#if !BUILDFLAG(IS_ANDROID)
  // Extensions are not supported on Android.
  if (GetContentClient()
          ->browser()
          ->GetWebAuthenticationDelegate()
          ->OverrideCallerOriginAndRelyingPartyIdValidation(
              render_frame_host_->GetBrowserContext(), caller_origin,
              relying_party_id)) {
    std::move(callback).Run(blink::mojom::AuthenticatorStatus::SUCCESS);
    return nullptr;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  blink::mojom::AuthenticatorStatus domain_validation =
      ValidateOrigin(caller_origin);
  if (domain_validation != blink::mojom::AuthenticatorStatus::SUCCESS) {
    std::move(callback).Run(domain_validation);
    return nullptr;
  }

  // SecurePaymentConfirmation allows third party payment service provider to
  // get assertions on behalf of the Relying Parties. Hence it is not required
  // for the RP ID to be a registrable suffix of the caller origin, as it would
  // be for WebAuthn requests.
  if (request_type == RequestType::kGetPaymentCredentialAssertion) {
    std::move(callback).Run(blink::mojom::AuthenticatorStatus::SUCCESS);
    return nullptr;
  }

  url::Origin relying_party_origin = caller_origin;
  if (remote_desktop_client_override.has_value()) {
    relying_party_origin = remote_desktop_client_override->origin;
  }

  // The remoteClientDataJSON extension delegates all RP ID and related-origin
  // validation to the remote client, which alone has the related-origins and
  // platform app-deployment context. Skip the local registrable-suffix check
  // and the related-origin request entirely. This is scoped to
  // remoteClientDataJSON; the legacy remoteDesktopClientOverride path falls
  // through to the checks below unchanged.
  // https://w3c.github.io/webauthn/#sctn-remote-clientdatajson-security
  if (remote_desktop_client_override.has_value() &&
      remote_desktop_client_override->skip_rp_id_validation) {
    std::move(callback).Run(blink::mojom::AuthenticatorStatus::SUCCESS);
    return nullptr;
  }

  const webauthn::RpIdCanonicalForm rp_id_form =
      webauthn::GetRpIdCanonicalForm(relying_party_id);
  base::UmaHistogramEnumeration("WebAuthentication.RpIdCanonicalForm",
                                rp_id_form);
  if (rp_id_form != webauthn::RpIdCanonicalForm::kCanonical) {
    callback = base::BindOnce(&RecordNonCanonicalRpIdOutcomeAndRun,
                              render_frame_host_->GetPageUkmSourceId(),
                              rp_id_form, std::move(callback));
  }

  if (webauthn::OriginIsAllowedToClaimRelyingPartyId(relying_party_id,
                                                     relying_party_origin)) {
    std::move(callback).Run(blink::mojom::AuthenticatorStatus::SUCCESS);
    return nullptr;
  }

  const PolicyContainerHost* policy_container_host =
      static_cast<RenderFrameHostImpl*>(render_frame_host_)
          ->policy_container_host();

  // The relying party ID requires remote validation, the URL used for
  // validation is checked against the initiator frame's connection allowlist.
  std::optional<GURL> remote_validation_url =
      webauthn::GetRemoteValidationUrl(relying_party_id);

  network::mojom::NetworkContext* network_context =
      render_frame_host_->GetProcess()
          ->GetStoragePartition()
          ->GetNetworkContext();
  net::NetworkAnonymizationKey network_anonymization_key =
      render_frame_host_->GetIsolationInfoForSubresources()
          .network_anonymization_key();
  std::optional<base::UnguessableToken> reporting_source =
      render_frame_host_->GetReportingSource();

  if (remote_validation_url.has_value() &&
      !ConnectionAllowlistAllowsUrlAndReportIfNeeded(
          policy_container_host->policies(), *remote_validation_url,
          network_context, network_anonymization_key, reporting_source)) {
    std::move(callback).Run(
        blink::mojom::AuthenticatorStatus::NOT_ALLOWED_ERROR);
    return nullptr;
  }

  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory;
  if (!WebAuthRequestSecurityCheckerImpl::
          UseSystemSharedURLLoaderFactoryForTesting()) {
    url_loader_factory = render_frame_host_->GetStoragePartition()
                             ->GetURLLoaderFactoryForBrowserProcess();
  }
  if (!url_loader_factory) {
    url_loader_factory =
        GetContentClient()->browser()->GetSystemSharedURLLoaderFactory();
  }

  content::GlobalRenderFrameHostId rfh_id = render_frame_host_->GetGlobalId();
  return webauthn::RemoteValidation::Create(
      caller_origin, relying_party_id, url_loader_factory,
      mojo::Clone(policy_container_host->policies().content_security_policies),
      base::BindOnce(
          [](content::GlobalRenderFrameHostId rfh_id) {
            RenderFrameHost* rfh = RenderFrameHost::FromID(rfh_id);
            if (rfh) {
              GetContentClient()->browser()->LogWebFeatureForCurrentPage(
                  rfh, blink::mojom::WebFeature::
                           kWebAuthenticationRemoteCspDisallowsRpId);
            }
          },
          rfh_id),
      base::BindOnce(
          [](base::OnceCallback<void(blink::mojom::AuthenticatorStatus)>
                 callback,
             webauthn::ValidationStatus status) {
            std::move(callback).Run(ToAuthenticatorStatus(status));
          },
          std::move(callback)));
}

blink::mojom::AuthenticatorStatus
WebAuthRequestSecurityCheckerImpl::ValidateAppIdExtension(
    std::string appid,
    url::Origin caller_origin,
    const std::optional<RemoteDesktopParams>& remote_desktop_override,
    std::string* out_app_id) {
  if (remote_desktop_override) {
    if (!GetContentClient()
             ->browser()
             ->GetWebAuthenticationDelegate()
             ->OriginMayUseRemoteDesktopClientOverride(
                 render_frame_host_->GetBrowserContext(), caller_origin)) {
      return blink::mojom::AuthenticatorStatus::
          REMOTE_DESKTOP_CLIENT_OVERRIDE_NOT_AUTHORIZED;
    }
    caller_origin = remote_desktop_override->origin;
  }

  // Step 1: "If the AppID is not an HTTPS URL, and matches the FacetID of the
  // caller, no additional processing is necessary and the operation may
  // proceed."

  // Webauthn is only supported on secure origins and
  // `ValidateDomainAndRelyingPartyID()` has already checked this property of
  // `caller_origin` before this call. Thus this step is moot.
  CHECK(network::IsOriginPotentiallyTrustworthy(caller_origin),
        base::NotFatalUntil::M160);

  // Step 2: "If the AppID is null or empty, the client must set the AppID to be
  // the FacetID of the caller, and the operation may proceed without additional
  // processing."
  if (appid.empty()) {
    // While the U2F spec says to default the App ID to the Facet ID, which is
    // the origin plus a trailing forward slash [1], implementations of U2F
    // (CryptoToken, Firefox) used to use the site's Origin without trailing
    // slash. We follow their implementations rather than the spec.
    //
    // [1]https://fidoalliance.org/specs/fido-v2.0-id-20180227/fido-appid-and-facets-v2.0-id-20180227.html#determining-the-facetid-of-a-calling-application
    appid = caller_origin.Serialize();
  }

  // For remoteClientDataJSON the remote client has already validated that the
  // AppID is permissible for the remote relying party, mirroring the RP ID
  // delegation performed by ValidateDomainAndRelyingPartyID(). Skip the local
  // registrable-domain check and accept the supplied AppID verbatim. The
  // per-origin authorization check above still applies.
  // https://w3c.github.io/webauthn/#sctn-remote-client-data-json-extension
  if (remote_desktop_override &&
      remote_desktop_override->skip_rp_id_validation) {
    *out_app_id = appid;
    return blink::mojom::AuthenticatorStatus::SUCCESS;
  }

  // Step 3: "If the caller's FacetID is an https:// Origin sharing the same
  // host as the AppID, (e.g. if an application hosted at
  // https://fido.example.com/myApp set an AppID of
  // https://fido.example.com/myAppId), no additional processing is necessary
  // and the operation may proceed."
  GURL appid_url = GURL(appid);
  if (!appid_url.is_valid() || appid_url.GetScheme() != url::kHttpsScheme ||
      appid_url.scheme() != caller_origin.scheme()) {
    return blink::mojom::AuthenticatorStatus::INVALID_DOMAIN;
  }

  // This check is repeated inside |SameDomainOrHost|, just after this. However
  // it's cheap and mirrors the structure of the spec.
  if (appid_url.host() == caller_origin.host()) {
    *out_app_id = appid;
    return blink::mojom::AuthenticatorStatus::SUCCESS;
  }

  // At this point we diverge from the specification in order to avoid the
  // complexity of making a network request which isn't believed to be
  // necessary in practice. See also
  // https://bugzilla.mozilla.org/show_bug.cgi?id=1244959#c8
  if (net::registry_controlled_domains::SameDomainOrHost(
          appid_url, caller_origin,
          net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)) {
    *out_app_id = appid;
    return blink::mojom::AuthenticatorStatus::SUCCESS;
  }

  // As a compatibility hack, sites within google.com are allowed to assert two
  // special-case AppIDs. Firefox also does this:
  // https://groups.google.com/forum/#!msg/mozilla.dev.platform/Uiu3fwnA2xw/201ynAiPAQAJ
  const GURL gstatic_appid(kGstaticAppId);
  const GURL gstatic_corp_appid(kGstaticCorpAppId);
  CHECK(gstatic_appid.is_valid() && gstatic_corp_appid.is_valid(),
        base::NotFatalUntil::M160);
  if (caller_origin.DomainIs("google.com") && !appid_url.has_ref() &&
      (appid_url.EqualsIgnoringRef(gstatic_appid) ||
       appid_url.EqualsIgnoringRef(gstatic_corp_appid))) {
    *out_app_id = appid;
    return blink::mojom::AuthenticatorStatus::SUCCESS;
  }

  return blink::mojom::AuthenticatorStatus::INVALID_DOMAIN;
}

bool WebAuthRequestSecurityCheckerImpl::
    DeduplicateCredentialDescriptorListAndValidateLength(
        std::vector<device::PublicKeyCredentialDescriptor>* list) {
  // Credential descriptor lists should not exceed 64 entries, which is enforced
  // by renderer code. Any duplicate entries they contain should be ignored.
  // This is to guard against sites trying to amplify small timing differences
  // in the processing of different types of credentials when sending probing
  // requests to physical security keys (https://crbug.com/1248862).
  if (list->size() > blink::mojom::kPublicKeyCredentialDescriptorListMaxSize) {
    return false;
  }
  auto credential_descriptor_compare_without_transport =
      [](const device::PublicKeyCredentialDescriptor& a,
         const device::PublicKeyCredentialDescriptor& b) {
        return a.credential_type < b.credential_type ||
               (a.credential_type == b.credential_type && a.id < b.id);
      };
  std::set<device::PublicKeyCredentialDescriptor,
           decltype(credential_descriptor_compare_without_transport)>
      unique_credential_descriptors(
          credential_descriptor_compare_without_transport);
  for (const auto& credential_descriptor : *list) {
    auto it = unique_credential_descriptors.find(credential_descriptor);
    if (it == unique_credential_descriptors.end()) {
      unique_credential_descriptors.insert(credential_descriptor);
    } else {
      // Combine transport hints of descriptors with identical IDs. Empty
      // transport list means _any_ transport, so the union should still be
      // empty.
      device::FidoTransportProtocolSet merged_transports;
      if (!it->transports.empty() &&
          !credential_descriptor.transports.empty()) {
        merged_transports =
            base::Union(it->transports, credential_descriptor.transports);
      }
      unique_credential_descriptors.erase(it);
      unique_credential_descriptors.insert(
          {credential_descriptor.credential_type, credential_descriptor.id,
           merged_transports});
    }
  }
  *list = {unique_credential_descriptors.begin(),
           unique_credential_descriptors.end()};
  return true;
}

// static
bool& WebAuthRequestSecurityCheckerImpl::
    UseSystemSharedURLLoaderFactoryForTesting() {
  static bool value = false;
  return value;
}

bool WebAuthRequestSecurityCheckerImpl::ValidateCrossDeviceFallbackUrl(
    const std::string& relying_party_id,
    const GURL& fallback_url) {
  CHECK(base::FeatureList::IsEnabled(device::kWebAuthnCrossDeviceFallbackUrl));
  if (!fallback_url.is_valid() || !fallback_url.SchemeIs("https")) {
    return false;
  }
  if (!webauthn::OriginIsAllowedToClaimRelyingPartyId(
          relying_party_id, url::Origin::Create(fallback_url))) {
    return false;
  }

  RenderFrameHostCSPContext csp_context(
      static_cast<RenderFrameHostImpl*>(render_frame_host_));
  return csp_context
      .IsAllowedByCsp(static_cast<RenderFrameHostImpl*>(render_frame_host_)
                          ->policy_container_host()
                          ->policies()
                          .content_security_policies,
                      network::mojom::CSPDirectiveName::ConnectSrc,
                      fallback_url,
                      /*url_before_redirects=*/fallback_url,
                      /*has_followed_redirect=*/false,
                      network::mojom::SourceLocation::New(),
                      network::CSPContext::CheckCSPDisposition::CHECK_ALL_CSP,
                      /*is_opaque_fenced_frame=*/false)
      .IsAllowed();
}

}  // namespace content
