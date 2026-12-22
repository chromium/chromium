// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/devtools_instrumentation.h"

#include <ranges>

#include "base/byte_size.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/trace_event/traced_value.h"
#include "base/unguessable_token.h"
#include "components/download/public/common/download_create_info.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/download_url_parameters.h"
#include "content/browser/devtools/browser_devtools_agent_host.h"
#include "content/browser/devtools/dedicated_worker_devtools_agent_host.h"
#include "content/browser/devtools/devtools_issue_storage.h"
#include "content/browser/devtools/devtools_preload_storage.h"
#include "content/browser/devtools/devtools_session.h"
#include "content/browser/devtools/protocol/audits.h"
#include "content/browser/devtools/protocol/audits_handler.h"
#include "content/browser/devtools/protocol/browser_handler.h"
#include "content/browser/devtools/protocol/device_access_handler.h"
#include "content/browser/devtools/protocol/devtools_file_chooser_helper.h"
#include "content/browser/devtools/protocol/devtools_javascript_dialog_manager.h"
#include "content/browser/devtools/protocol/emulation_handler.h"
#include "content/browser/devtools/protocol/fedcm_handler.h"
#include "content/browser/devtools/protocol/fetch_handler.h"
#include "content/browser/devtools/protocol/input_handler.h"
#include "content/browser/devtools/protocol/log_handler.h"
#include "content/browser/devtools/protocol/network.h"
#include "content/browser/devtools/protocol/network_handler.h"
#include "content/browser/devtools/protocol/page_handler.h"
#include "content/browser/devtools/protocol/preload_handler.h"
#include "content/browser/devtools/protocol/security_handler.h"
#include "content/browser/devtools/protocol/storage_handler.h"
#include "content/browser/devtools/protocol/target_handler.h"
#include "content/browser/devtools/protocol/tracing_handler.h"
#include "content/browser/devtools/render_frame_devtools_agent_host.h"
#include "content/browser/devtools/service_worker_devtools_agent_host.h"
#include "content/browser/devtools/shared_worker_devtools_agent_host.h"
#include "content/browser/devtools/web_contents_devtools_agent_host.h"
#include "content/browser/devtools/worker_devtools_manager.h"
#include "content/browser/preloading/prerender/prerender_final_status.h"
#include "content/browser/preloading/prerender/prerender_host.h"
#include "content/browser/preloading/prerender/prerender_metrics.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/web_package/signed_exchange_envelope.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/file_select_listener.h"
#include "devtools_agent_host_impl.h"
#include "devtools_instrumentation.h"
#include "ipc/constants.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/features.h"
#include "net/base/load_flags.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_inclusion_status.h"
#include "net/filter/source_stream_type.h"
#include "net/http/http_request_headers.h"
#include "net/quic/web_transport_error.h"
#include "net/ssl/ssl_info.h"
#include "services/network/public/cpp/devtools_observer_util.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/headers_matcher.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/devtools_observer.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/devtools/inspector_issue.mojom.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom.h"
#include "third_party/blink/public/mojom/worker/worker_main_script_load_params.mojom.h"

namespace content {
namespace devtools_instrumentation {

namespace {

const char kExampleBrowserProcessDeprecation[] =
    "ExampleBrowserProcessDeprecation";

template <typename Handler, typename... MethodArgs, typename... Args>
void DispatchToAgents(DevToolsAgentHostImpl* host,
                      void (Handler::*method)(MethodArgs...),
                      Args&&... args) {
  if (!host) {
    return;
  }
  for (auto* h : Handler::ForAgentHost(host)) {
    (h->*method)(std::forward<Args>(args)...);
  }
}

template <typename Handler, typename... MethodArgs, typename... Args>
void DispatchToAgents(FrameTreeNode* frame_tree_node,
                      void (Handler::*method)(MethodArgs...),
                      Args&&... args) {
  DevToolsAgentHostImpl* agent_host =
      RenderFrameDevToolsAgentHost::GetFor(frame_tree_node);
  DispatchToAgents(agent_host, method, std::forward<Args>(args)...);
}

template <typename Handler, typename... MethodArgs, typename... Args>
void DispatchToAgents(FrameTreeNodeId frame_tree_node_id,
                      void (Handler::*method)(MethodArgs...),
                      Args&&... args) {
  FrameTreeNode* ftn = FrameTreeNode::GloballyFindByID(frame_tree_node_id);
  if (ftn) {
    DispatchToAgents(ftn, method, std::forward<Args>(args)...);
  }
}

template <typename Handler, typename... MethodArgs, typename... Args>
void DispatchToAgents(WebContents* web_contents,
                      void (Handler::*method)(MethodArgs...),
                      Args&&... args) {
  auto agent_host = DevToolsAgentHost::GetForTab(web_contents);
  if (agent_host) {
    DispatchToAgents(static_cast<DevToolsAgentHostImpl*>(agent_host.get()),
                     method, std::forward<Args>(args)...);
  }
  if (DevToolsAgentHost::HasFor(web_contents)) {
    DispatchToAgents(
        static_cast<DevToolsAgentHostImpl*>(
            DevToolsAgentHost::GetOrCreateFor(web_contents).get()),
        method, std::forward<Args>(args)...);
  }
}

std::unique_ptr<protocol::Audits::InspectorIssue> BuildHeavyAdIssue(
    const blink::mojom::HeavyAdIssueDetailsPtr& issue_details) {
  protocol::String status =
      (issue_details->resolution ==
       blink::mojom::HeavyAdResolutionStatus::kHeavyAdBlocked)
          ? protocol::Audits::HeavyAdResolutionStatusEnum::HeavyAdBlocked
          : protocol::Audits::HeavyAdResolutionStatusEnum::HeavyAdWarning;
  protocol::String reason_string;
  switch (issue_details->reason) {
    case blink::mojom::HeavyAdReason::kNetworkTotalLimit:
      reason_string = protocol::Audits::HeavyAdReasonEnum::NetworkTotalLimit;
      break;
    case blink::mojom::HeavyAdReason::kCpuTotalLimit:
      reason_string = protocol::Audits::HeavyAdReasonEnum::CpuTotalLimit;
      break;
    case blink::mojom::HeavyAdReason::kCpuPeakLimit:
      reason_string = protocol::Audits::HeavyAdReasonEnum::CpuPeakLimit;
      break;
  }
  auto heavy_ad_details =
      protocol::Audits::HeavyAdIssueDetails::Create()
          .SetReason(reason_string)
          .SetResolution(status)
          .SetFrame(protocol::Audits::AffectedFrame::Create()
                        .SetFrameId(issue_details->frame->frame_id)
                        .Build())
          .Build();

  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetHeavyAdIssueDetails(std::move(heavy_ad_details))
          .Build();
  auto issue =
      protocol::Audits::InspectorIssue::Create()
          .SetCode(protocol::Audits::InspectorIssueCodeEnum::HeavyAdIssue)
          .SetDetails(std::move(protocol_issue_details))
          .Build();
  return issue;
}

protocol::Audits::FederatedAuthRequestIssueReason
FederatedRequestResultToProtocol(blink::mojom::FederatedRequestResult result) {
  using blink::mojom::FederatedRequestResult;
  namespace FederatedAuthRequestIssueReasonEnum =
      protocol::Audits::FederatedAuthRequestIssueReasonEnum;
  switch (result) {
    case FederatedRequestResult::kShouldEmbargo: {
      return FederatedAuthRequestIssueReasonEnum::ShouldEmbargo;
    }
    case FederatedRequestResult::kDisabledInSettings: {
      return FederatedAuthRequestIssueReasonEnum::DisabledInSettings;
    }
    case FederatedRequestResult::kDisabledInFlags: {
      return FederatedAuthRequestIssueReasonEnum::DisabledInFlags;
    }
    case FederatedRequestResult::kIdpNotPotentiallyTrustworthy: {
      return FederatedAuthRequestIssueReasonEnum::IdpNotPotentiallyTrustworthy;
    }
    case FederatedRequestResult::kTooManyRequests: {
      return FederatedAuthRequestIssueReasonEnum::TooManyRequests;
    }
    case FederatedRequestResult::kWellKnownHttpNotFound: {
      return FederatedAuthRequestIssueReasonEnum::WellKnownHttpNotFound;
    }
    case FederatedRequestResult::kWellKnownBlockedByConnectionAllowlist: {
      return FederatedAuthRequestIssueReasonEnum::
          WellKnownBlockedByConnectionAllowlist;
    }
    case FederatedRequestResult::kWellKnownNoResponse: {
      return FederatedAuthRequestIssueReasonEnum::WellKnownNoResponse;
    }
    case FederatedRequestResult::kWellKnownInvalidResponse: {
      return FederatedAuthRequestIssueReasonEnum::WellKnownInvalidResponse;
    }
    case FederatedRequestResult::kWellKnownListEmpty: {
      return FederatedAuthRequestIssueReasonEnum::WellKnownListEmpty;
    }
    case FederatedRequestResult::kWellKnownInvalidContentType: {
      return FederatedAuthRequestIssueReasonEnum::WellKnownInvalidContentType;
    }
    case FederatedRequestResult::kConfigNotInWellKnown: {
      return FederatedAuthRequestIssueReasonEnum::ConfigNotInWellKnown;
    }
    case FederatedRequestResult::kWellKnownTooBig: {
      return FederatedAuthRequestIssueReasonEnum::WellKnownTooBig;
    }
    case FederatedRequestResult::kConfigHttpNotFound: {
      return FederatedAuthRequestIssueReasonEnum::ConfigHttpNotFound;
    }
    case FederatedRequestResult::kConfigBlockedByConnectionAllowlist: {
      return FederatedAuthRequestIssueReasonEnum::
          ConfigBlockedByConnectionAllowlist;
    }
    case FederatedRequestResult::kConfigNoResponse: {
      return FederatedAuthRequestIssueReasonEnum::ConfigNoResponse;
    }
    case FederatedRequestResult::kConfigInvalidResponse: {
      return FederatedAuthRequestIssueReasonEnum::ConfigInvalidResponse;
    }
    case FederatedRequestResult::kConfigInvalidContentType: {
      return FederatedAuthRequestIssueReasonEnum::ConfigInvalidContentType;
    }
    case FederatedRequestResult::kAccountsHttpNotFound: {
      return FederatedAuthRequestIssueReasonEnum::AccountsHttpNotFound;
    }
    case FederatedRequestResult::kAccountsBlockedByConnectionAllowlist: {
      return FederatedAuthRequestIssueReasonEnum::
          AccountsBlockedByConnectionAllowlist;
    }
    case FederatedRequestResult::kAccountsNoResponse: {
      return FederatedAuthRequestIssueReasonEnum::AccountsNoResponse;
    }
    case FederatedRequestResult::kAccountsInvalidResponse: {
      return FederatedAuthRequestIssueReasonEnum::AccountsInvalidResponse;
    }
    case FederatedRequestResult::kAccountsListEmpty: {
      return FederatedAuthRequestIssueReasonEnum::AccountsListEmpty;
    }
    case FederatedRequestResult::kAccountsInvalidContentType: {
      return FederatedAuthRequestIssueReasonEnum::AccountsInvalidContentType;
    }
    case FederatedRequestResult::kIdTokenHttpNotFound: {
      return FederatedAuthRequestIssueReasonEnum::IdTokenHttpNotFound;
    }
    case FederatedRequestResult::kIdTokenBlockedByConnectionAllowlist: {
      return FederatedAuthRequestIssueReasonEnum::
          IdTokenBlockedByConnectionAllowlist;
    }
    case FederatedRequestResult::kIdTokenNoResponse: {
      return FederatedAuthRequestIssueReasonEnum::IdTokenNoResponse;
    }
    case FederatedRequestResult::kIdTokenInvalidResponse: {
      return FederatedAuthRequestIssueReasonEnum::IdTokenInvalidResponse;
    }
    case FederatedRequestResult::kIdTokenIdpErrorResponse: {
      return FederatedAuthRequestIssueReasonEnum::IdTokenIdpErrorResponse;
    }
    case FederatedRequestResult::kIdTokenCrossSiteIdpErrorResponse: {
      return FederatedAuthRequestIssueReasonEnum::
          IdTokenCrossSiteIdpErrorResponse;
    }
    case FederatedRequestResult::kIdTokenInvalidContentType: {
      return FederatedAuthRequestIssueReasonEnum::IdTokenInvalidContentType;
    }
    case FederatedRequestResult::kCanceled: {
      return FederatedAuthRequestIssueReasonEnum::Canceled;
    }
    case FederatedRequestResult::kRpPageNotVisible:
      return FederatedAuthRequestIssueReasonEnum::RpPageNotVisible;
    case FederatedRequestResult::kError: {
      return FederatedAuthRequestIssueReasonEnum::ErrorIdToken;
    }
    case FederatedRequestResult::kSilentMediationFailure: {
      return FederatedAuthRequestIssueReasonEnum::SilentMediationFailure;
    }
    case FederatedRequestResult::kNotSignedInWithIdp: {
      return FederatedAuthRequestIssueReasonEnum::NotSignedInWithIdp;
    }
    case FederatedRequestResult::kMissingTransientUserActivation: {
      return FederatedAuthRequestIssueReasonEnum::
          MissingTransientUserActivation;
    }
    case FederatedRequestResult::kReplacedByActiveMode: {
      return FederatedAuthRequestIssueReasonEnum::ReplacedByActiveMode;
    }
    case FederatedRequestResult::kRelyingPartyOriginIsOpaque: {
      return FederatedAuthRequestIssueReasonEnum::RelyingPartyOriginIsOpaque;
    }
    case FederatedRequestResult::kTypeNotMatching: {
      return FederatedAuthRequestIssueReasonEnum::TypeNotMatching;
    }
    case FederatedRequestResult::kUiDismissedNoEmbargo: {
      return FederatedAuthRequestIssueReasonEnum::UiDismissedNoEmbargo;
    }
    case FederatedRequestResult::kCorsError: {
      return FederatedAuthRequestIssueReasonEnum::CorsError;
    }
    case FederatedRequestResult::kSuppressedBySegmentationPlatform: {
      return FederatedAuthRequestIssueReasonEnum::
          SuppressedBySegmentationPlatform;
    }
    case FederatedRequestResult::kPopupBlockedByConnectionAllowlist: {
      return FederatedAuthRequestIssueReasonEnum::
          PopupBlockedByConnectionAllowlist;
    }
    case FederatedRequestResult::kSuccess: {
      NOTREACHED();
    }
  }
}

std::unique_ptr<protocol::Audits::InspectorIssue>
BuildFederatedAuthRequestIssue(
    const blink::mojom::FederatedRequestIssueDetailsPtr& issue_details) {
  auto federated_request_details =
      protocol::Audits::FederatedAuthRequestIssueDetails::Create()
          .SetFederatedAuthRequestIssueReason(
              FederatedRequestResultToProtocol(issue_details->status))
          .Build();

  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetFederatedAuthRequestIssueDetails(
              std::move(federated_request_details))
          .Build();

  auto issue = protocol::Audits::InspectorIssue::Create()
                   .SetCode(protocol::Audits::InspectorIssueCodeEnum::
                                FederatedAuthRequestIssue)
                   .SetDetails(std::move(protocol_issue_details))
                   .Build();
  return issue;
}

protocol::Audits::FederatedAuthUserInfoRequestIssueReason
FederatedAuthUserInfoRequestResultToProtocol(
    blink::mojom::FederatedAuthUserInfoRequestResult result) {
  using blink::mojom::FederatedAuthUserInfoRequestResult;
  namespace FederatedAuthUserInfoRequestIssueReasonEnum =
      protocol::Audits::FederatedAuthUserInfoRequestIssueReasonEnum;
  switch (result) {
    case FederatedAuthUserInfoRequestResult::kNotSameOrigin: {
      return FederatedAuthUserInfoRequestIssueReasonEnum::NotSameOrigin;
    }
    case FederatedAuthUserInfoRequestResult::kNotIframe: {
      return FederatedAuthUserInfoRequestIssueReasonEnum::NotIframe;
    }
    case FederatedAuthUserInfoRequestResult::kNotPotentiallyTrustworthy: {
      return FederatedAuthUserInfoRequestIssueReasonEnum::
          NotPotentiallyTrustworthy;
    }
    case FederatedAuthUserInfoRequestResult::kNoApiPermission: {
      return FederatedAuthUserInfoRequestIssueReasonEnum::NoApiPermission;
    }
    case FederatedAuthUserInfoRequestResult::kNotSignedInWithIdp: {
      return FederatedAuthUserInfoRequestIssueReasonEnum::NotSignedInWithIdp;
    }
    case FederatedAuthUserInfoRequestResult::kNoAccountSharingPermission: {
      return FederatedAuthUserInfoRequestIssueReasonEnum::
          NoAccountSharingPermission;
    }
    case FederatedAuthUserInfoRequestResult::kInvalidConfigOrWellKnown: {
      return FederatedAuthUserInfoRequestIssueReasonEnum::
          InvalidConfigOrWellKnown;
    }
    case FederatedAuthUserInfoRequestResult::kInvalidAccountsResponse: {
      return FederatedAuthUserInfoRequestIssueReasonEnum::
          InvalidAccountsResponse;
    }
    case FederatedAuthUserInfoRequestResult::
        kNoReturningUserFromFetchedAccounts: {
      return FederatedAuthUserInfoRequestIssueReasonEnum::
          NoReturningUserFromFetchedAccounts;
    }
    case FederatedAuthUserInfoRequestResult::kSuccess:
    case FederatedAuthUserInfoRequestResult::kUnhandledRequest: {
      NOTREACHED();
    }
  }
}

std::unique_ptr<protocol::Audits::InspectorIssue>
BuildFederatedAuthUserInfoRequestIssue(
    const blink::mojom::FederatedAuthUserInfoRequestIssueDetailsPtr&
        issue_details) {
  auto federated_auth_user_info_request_details =
      protocol::Audits::FederatedAuthUserInfoRequestIssueDetails::Create()
          .SetFederatedAuthUserInfoRequestIssueReason(
              FederatedAuthUserInfoRequestResultToProtocol(
                  issue_details->status))
          .Build();

  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetFederatedAuthUserInfoRequestIssueDetails(
              std::move(federated_auth_user_info_request_details))
          .Build();

  auto issue = protocol::Audits::InspectorIssue::Create()
                   .SetCode(protocol::Audits::InspectorIssueCodeEnum::
                                FederatedAuthUserInfoRequestIssue)
                   .SetDetails(std::move(protocol_issue_details))
                   .Build();
  return issue;
}

protocol::Audits::WebInstallIssueReason WebInstallIssueReasonToProtocol(
    blink::mojom::WebInstallIssueReason reason) {
  namespace WebInstallIssueReasonEnum =
      protocol::Audits::WebInstallIssueReasonEnum;
  switch (reason) {
    case blink::mojom::WebInstallIssueReason::kManifestParsingOrNetworkError:
      return WebInstallIssueReasonEnum::ManifestParsingOrNetworkError;
    case blink::mojom::WebInstallIssueReason::kStartUrlInvalid:
      return WebInstallIssueReasonEnum::StartUrlInvalid;
    case blink::mojom::WebInstallIssueReason::kManifestMissingNameOrShortName:
      return WebInstallIssueReasonEnum::ManifestMissingNameOrShortName;
    case blink::mojom::WebInstallIssueReason::kManifestMissingId:
      return WebInstallIssueReasonEnum::ManifestMissingId;
    case blink::mojom::WebInstallIssueReason::kNoManifest:
      return WebInstallIssueReasonEnum::NoManifest;
    case blink::mojom::WebInstallIssueReason::kManifestNetworkError:
      return WebInstallIssueReasonEnum::ManifestNetworkError;
    case blink::mojom::WebInstallIssueReason::kManifestParsingError:
      return WebInstallIssueReasonEnum::ManifestParsingError;
    case blink::mojom::WebInstallIssueReason::kManifestInvalidContentType:
      return WebInstallIssueReasonEnum::ManifestInvalidContentType;
    case blink::mojom::WebInstallIssueReason::kManifestRedirectNotAllowed:
      return WebInstallIssueReasonEnum::ManifestRedirectNotAllowed;
  }
  NOTREACHED();
}

std::unique_ptr<protocol::Audits::InspectorIssue> BuildWebInstallIssue(
    const blink::mojom::WebInstallIssueDetailsPtr& issue_details) {
  auto builder = protocol::Audits::WebInstallIssueDetails::Create();
  if (issue_details->manifest_url) {
    builder.SetManifestUrl(issue_details->manifest_url->spec());
  }
  auto web_install_issue_details =
      builder.SetReason(WebInstallIssueReasonToProtocol(issue_details->reason))
          .Build();
  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetWebInstallIssueDetails(std::move(web_install_issue_details))
          .Build();
  return protocol::Audits::InspectorIssue::Create()
      .SetCode(protocol::Audits::InspectorIssueCodeEnum::WebInstallIssue)
      .SetDetails(std::move(protocol_issue_details))
      .Build();
}

protocol::Audits::WebMCPToolRejectionReason WebMCPToolRejectionReasonToProtocol(
    blink::mojom::WebMCPToolRejectionReason reason) {
  namespace WebMCPToolRejectionReasonEnum =
      protocol::Audits::WebMCPToolRejectionReasonEnum;
  switch (reason) {
    case blink::mojom::WebMCPToolRejectionReason::kUnspecified:
      return WebMCPToolRejectionReasonEnum::Unspecified;
    case blink::mojom::WebMCPToolRejectionReason::kSecurity:
      return WebMCPToolRejectionReasonEnum::Security;
    case blink::mojom::WebMCPToolRejectionReason::kThrottling:
      return WebMCPToolRejectionReasonEnum::Throttling;
    case blink::mojom::WebMCPToolRejectionReason::kQuality:
      return WebMCPToolRejectionReasonEnum::Quality;
    case blink::mojom::WebMCPToolRejectionReason::kScanPending:
      return WebMCPToolRejectionReasonEnum::ScanPending;
  }
  NOTREACHED();
}

std::unique_ptr<protocol::Audits::InspectorIssue> BuildWebMCPToolRejectionIssue(
    RenderFrameHostImpl* frame,
    const blink::mojom::WebMCPToolRejectionIssueDetailsPtr& issue_details) {
  auto web_mcp_tool_rejection_issue_details =
      protocol::Audits::WebMCPToolRejectionIssueDetails::Create()
          .SetReason(WebMCPToolRejectionReasonToProtocol(issue_details->reason))
          .SetToolNames(std::make_unique<protocol::Array<protocol::String>>(
              issue_details->tool_names))
          .SetFrameId(frame->devtools_frame_token().ToString())
          .Build();
  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetWebMCPToolRejectionIssueDetails(
              std::move(web_mcp_tool_rejection_issue_details))
          .Build();
  return protocol::Audits::InspectorIssue::Create()
      .SetCode(
          protocol::Audits::InspectorIssueCodeEnum::WebMCPToolRejectionIssue)
      .SetDetails(std::move(protocol_issue_details))
      .Build();
}

protocol::Audits::EmailVerificationRequestIssueReason
EmailVerificationRequestResultToProtocol(
    blink::mojom::EmailVerificationRequestResult result) {
  using blink::mojom::EmailVerificationRequestResult;
  namespace EmailVerificationRequestIssueReasonEnum =
      protocol::Audits::EmailVerificationRequestIssueReasonEnum;
  switch (result) {
    case EmailVerificationRequestResult::kInvalidEmail:
      return EmailVerificationRequestIssueReasonEnum::InvalidEmail;
    case EmailVerificationRequestResult::kDnsFetchFailed:
      return EmailVerificationRequestIssueReasonEnum::DnsFetchFailed;
    case EmailVerificationRequestResult::kDnsInvalidRecord:
      return EmailVerificationRequestIssueReasonEnum::DnsInvalidRecord;
    case EmailVerificationRequestResult::kWellKnownHttpNotFound:
      return EmailVerificationRequestIssueReasonEnum::WellKnownHttpNotFound;
    case EmailVerificationRequestResult::kWellKnownNoResponse:
      return EmailVerificationRequestIssueReasonEnum::WellKnownNoResponse;
    case EmailVerificationRequestResult::kWellKnownInvalidResponse:
      return EmailVerificationRequestIssueReasonEnum::WellKnownInvalidResponse;
    case EmailVerificationRequestResult::kWellKnownListEmpty:
      return EmailVerificationRequestIssueReasonEnum::WellKnownListEmpty;
    case EmailVerificationRequestResult::kWellKnownInvalidContentType:
      return EmailVerificationRequestIssueReasonEnum::
          WellKnownInvalidContentType;
    case EmailVerificationRequestResult::kWellKnownMissingIssuanceEndpoint:
      return EmailVerificationRequestIssueReasonEnum::
          WellKnownMissingIssuanceEndpoint;
    case EmailVerificationRequestResult::kWellKnownIssuanceEndpointCrossOrigin:
      return EmailVerificationRequestIssueReasonEnum::
          WellKnownIssuanceEndpointCrossOrigin;
    case EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm:
      return EmailVerificationRequestIssueReasonEnum::
          WellKnownUnsupportedSigningAlgorithm;
    case EmailVerificationRequestResult::kTokenHttpNotFound:
      return EmailVerificationRequestIssueReasonEnum::TokenHttpNotFound;
    case EmailVerificationRequestResult::kTokenNoResponse:
      return EmailVerificationRequestIssueReasonEnum::TokenNoResponse;
    case EmailVerificationRequestResult::kTokenInvalidResponse:
      return EmailVerificationRequestIssueReasonEnum::TokenInvalidResponse;
    case EmailVerificationRequestResult::kTokenInvalidContentType:
      return EmailVerificationRequestIssueReasonEnum::TokenInvalidContentType;
    case EmailVerificationRequestResult::kTokenMalformedSdJwt:
      return EmailVerificationRequestIssueReasonEnum::TokenMalformedSdJwt;
    case EmailVerificationRequestResult::kTokenInvalidSdJwt:
      return EmailVerificationRequestIssueReasonEnum::TokenInvalidSdJwt;
    case EmailVerificationRequestResult::kKeyBindingSigningFailed:
      return EmailVerificationRequestIssueReasonEnum::KeyBindingSigningFailed;
    case EmailVerificationRequestResult::kRpOriginIsOpaque:
      return EmailVerificationRequestIssueReasonEnum::RpOriginIsOpaque;
    case EmailVerificationRequestResult::kWellKnownMissingAccountsEndpoint:
      return EmailVerificationRequestIssueReasonEnum::
          WellKnownMissingAccountsEndpoint;
    case EmailVerificationRequestResult::kUserLoggedOut:
      return EmailVerificationRequestIssueReasonEnum::UserLoggedOut;
    case EmailVerificationRequestResult::kWellKnownAccountsEndpointCrossOrigin:
      return EmailVerificationRequestIssueReasonEnum::
          WellKnownAccountsEndpointCrossOrigin;
    case EmailVerificationRequestResult::kAccountsHttpNotFound:
      return EmailVerificationRequestIssueReasonEnum::AccountsHttpNotFound;
    case EmailVerificationRequestResult::kAccountsNoResponse:
      return EmailVerificationRequestIssueReasonEnum::AccountsNoResponse;
    case EmailVerificationRequestResult::kAccountsInvalidResponse:
      return EmailVerificationRequestIssueReasonEnum::AccountsInvalidResponse;
    case EmailVerificationRequestResult::kAccountsInvalidContentType:
      return EmailVerificationRequestIssueReasonEnum::
          AccountsInvalidContentType;
    case EmailVerificationRequestResult::kAccountsEmptyList:
      return EmailVerificationRequestIssueReasonEnum::AccountsEmptyList;
    case EmailVerificationRequestResult::
        kEmailVerificationWellKnownHttpNotFound:
      return EmailVerificationRequestIssueReasonEnum::
          EmailVerificationWellKnownHttpNotFound;
    case EmailVerificationRequestResult::kEmailVerificationWellKnownNoResponse:
      return EmailVerificationRequestIssueReasonEnum::
          EmailVerificationWellKnownNoResponse;
    case EmailVerificationRequestResult::
        kEmailVerificationWellKnownInvalidResponse:
      return EmailVerificationRequestIssueReasonEnum::
          EmailVerificationWellKnownInvalidResponse;
    case EmailVerificationRequestResult::
        kEmailVerificationWellKnownInvalidContentType:
      return EmailVerificationRequestIssueReasonEnum::
          EmailVerificationWellKnownInvalidContentType;
    case EmailVerificationRequestResult::kJwksHttpNotFound:
      return EmailVerificationRequestIssueReasonEnum::JwksHttpNotFound;
    case EmailVerificationRequestResult::kJwksInvalidResponse:
      return EmailVerificationRequestIssueReasonEnum::JwksInvalidResponse;
    case EmailVerificationRequestResult::
        kTokenVerificationSdJwtUnsupportedHeaderAlg:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtUnsupportedHeaderAlg;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtInvalidTyp:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtInvalidTyp;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtMissingIss:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtMissingIss;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtMissingIat:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtMissingIat;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtMissingCnf:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtMissingCnf;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtMissingEmail:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtMissingEmail;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtInvalidIssuedAt:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtInvalidIssuedAt;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtInvalidIssuer:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtInvalidIssuer;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtJwksMissingKeys:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtJwksMissingKeys;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtSignatureFailed:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtSignatureFailed;
    case EmailVerificationRequestResult::
        kTokenVerificationSdJwtInvalidEmailVerified:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtInvalidEmailVerified;
    case EmailVerificationRequestResult::kTokenVerificationSdJwtInvalidEmail:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtInvalidEmail;
    case EmailVerificationRequestResult::
        kTokenVerificationSdJwtInvalidHolderKey:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationSdJwtInvalidHolderKey;
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidTyp:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbInvalidTyp;
    case EmailVerificationRequestResult::kTokenVerificationKbMissingAud:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbMissingAud;
    case EmailVerificationRequestResult::kTokenVerificationKbMissingNonce:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbMissingNonce;
    case EmailVerificationRequestResult::kTokenVerificationKbMissingIat:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbMissingIat;
    case EmailVerificationRequestResult::kTokenVerificationKbMissingSdHash:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbMissingSdHash;
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidIssuedAt:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbInvalidIssuedAt;
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidAudience:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbInvalidAudience;
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidNonce:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbInvalidNonce;
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidSdHash:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbInvalidSdHash;
    case EmailVerificationRequestResult::kTokenVerificationKbMissingCnf:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbMissingCnf;
    case EmailVerificationRequestResult::kTokenVerificationKbSignatureFailed:
      return EmailVerificationRequestIssueReasonEnum::
          TokenVerificationKbSignatureFailed;
    case EmailVerificationRequestResult::kCrossOriginIframeNotSupported:
      return EmailVerificationRequestIssueReasonEnum::
          CrossOriginIframeNotSupported;
    case EmailVerificationRequestResult::kSuccess:
      NOTREACHED();
  }
}

std::unique_ptr<protocol::Audits::InspectorIssue>
BuildEmailVerificationRequestIssue(
    const blink::mojom::EmailVerificationRequestIssueDetailsPtr&
        issue_details) {
  auto email_verification_request_details =
      protocol::Audits::EmailVerificationRequestIssueDetails::Create()
          .SetEmailVerificationRequestIssueReason(
              EmailVerificationRequestResultToProtocol(issue_details->status))
          .Build();

  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetEmailVerificationRequestIssueDetails(
              std::move(email_verification_request_details))
          .Build();

  auto issue = protocol::Audits::InspectorIssue::Create()
                   .SetCode(protocol::Audits::InspectorIssueCodeEnum::
                                EmailVerificationRequestIssue)
                   .SetDetails(std::move(protocol_issue_details))
                   .Build();
  return issue;
}

const char* DeprecationIssueTypeToProtocol(
    blink::mojom::DeprecationIssueType error_type) {
  switch (error_type) {
    case blink::mojom::DeprecationIssueType::kExampleBrowserProcessDeprecation:
      return kExampleBrowserProcessDeprecation;
  }
}

std::unique_ptr<protocol::Audits::InspectorIssue> BuildDeprecationIssue(
    const blink::mojom::DeprecationIssueDetailsPtr& issue_details) {
  std::unique_ptr<protocol::Audits::SourceCodeLocation> source_code_location =
      protocol::Audits::SourceCodeLocation::Create()
          .SetUrl(issue_details->affected_location->url.value())
          .SetLineNumber(issue_details->affected_location->line)
          .SetColumnNumber(issue_details->affected_location->column)
          .Build();

  if (issue_details->affected_location->script_id.has_value()) {
    source_code_location->SetScriptId(
        issue_details->affected_location->script_id.value());
  }

  auto deprecation_issue_details =
      protocol::Audits::DeprecationIssueDetails::Create()
          .SetSourceCodeLocation(std::move(source_code_location))
          .SetType(DeprecationIssueTypeToProtocol(issue_details->type))
          .Build();

  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetDeprecationIssueDetails(std::move(deprecation_issue_details))
          .Build();

  auto deprecation_issue =
      protocol::Audits::InspectorIssue::Create()
          .SetCode(protocol::Audits::InspectorIssueCodeEnum::DeprecationIssue)
          .SetDetails(std::move(protocol_issue_details))
          .Build();

  return deprecation_issue;
}

std::unique_ptr<protocol::Audits::InspectorIssue> BuildBounceTrackingIssue(
    const blink::mojom::BounceTrackingIssueDetailsPtr& issue_details) {
  auto bounce_tracking_issue_details =
      protocol::Audits::BounceTrackingIssueDetails::Create()
          .SetTrackingSites(std::make_unique<protocol::Array<protocol::String>>(
              issue_details->tracking_sites))
          .Build();

  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetBounceTrackingIssueDetails(
              std::move(bounce_tracking_issue_details))
          .Build();

  auto issue =
      protocol::Audits::InspectorIssue::Create()
          .SetCode(
              protocol::Audits::InspectorIssueCodeEnum::BounceTrackingIssue)
          .SetDetails(std::move(protocol_issue_details))
          .Build();

  return issue;
}

std::unique_ptr<protocol::Audits::InspectorIssue> BuildPartitioningBlobURLIssue(
    const blink::mojom::PartitioningBlobURLIssueDetailsPtr& issue_details) {
  protocol::String partitioning_blob_url_info_string;
  switch (issue_details->partitioning_blob_url_info) {
    case blink::mojom::PartitioningBlobURLInfo::kBlockedCrossPartitionFetching:
      partitioning_blob_url_info_string = protocol::Audits::
          PartitioningBlobURLInfoEnum::BlockedCrossPartitionFetching;
      break;
    case blink::mojom::PartitioningBlobURLInfo::kEnforceNoopenerForNavigation:
      partitioning_blob_url_info_string = protocol::Audits::
          PartitioningBlobURLInfoEnum::EnforceNoopenerForNavigation;
      break;
    default:
      partitioning_blob_url_info_string = "Unknown";
      break;
  }

  auto partitioning_blob_url_issue_details =
      protocol::Audits::PartitioningBlobURLIssueDetails::Create()
          .SetUrl(issue_details->url.spec())
          .SetPartitioningBlobURLInfo(partitioning_blob_url_info_string)
          .Build();

  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetPartitioningBlobURLIssueDetails(
              std::move(partitioning_blob_url_issue_details))
          .Build();

  auto issue = protocol::Audits::InspectorIssue::Create()
                   .SetCode(protocol::Audits::InspectorIssueCodeEnum::
                                PartitioningBlobURLIssue)
                   .SetDetails(std::move(protocol_issue_details))
                   .Build();

  return issue;
}

void UpdateChildFrameTrees(FrameTreeNode* ftn, bool update_target_info) {
  if (auto* agent_host = WebContentsDevToolsAgentHost::GetFor(
          WebContentsImpl::FromFrameTreeNode(ftn))) {
    agent_host->UpdateChildFrameTrees(update_target_info);
  }
}

const char* WebIdDestinationToResourceType(
    network::mojom::RequestDestination destination) {
  switch (destination) {
    case network::mojom::RequestDestination::kWebIdentity:
      return protocol::Network::ResourceTypeEnum::FedCM;
    case network::mojom::RequestDestination::kEmailVerification:
      return protocol::Network::ResourceTypeEnum::EmailVerification;
    default:
      NOTREACHED();
  }
}

const char* WebIdDestinationToInitiatorType(
    network::mojom::RequestDestination destination) {
  switch (destination) {
    case network::mojom::RequestDestination::kWebIdentity:
      return protocol::Network::Initiator::TypeEnum::FedCM;
    case network::mojom::RequestDestination::kEmailVerification:
      return protocol::Network::Initiator::TypeEnum::EmailVerification;
    default:
      NOTREACHED();
  }
}

}  // namespace

void OnResetNavigationRequest(NavigationRequest* navigation_request) {
  // Traverse frame chain all the way to the top and report to all
  // page handlers that the navigation completed.
  for (FrameTreeNode* node = navigation_request->frame_tree_node(); node;
       node = FrameTreeNode::From(node->parent())) {
    DispatchToAgents(node, &protocol::PageHandler::NavigationReset,
                     navigation_request);
  }
}

void OnNavigationResponseReceived(const NavigationRequest& nav_request,
                                  const network::mojom::URLResponseHead& head) {
  // This response is artificial (see CachedNavigationURLLoader), so we don't
  // want to report it.
  if (nav_request.IsPageActivation()) {
    return;
  }

  FrameTreeNode* ftn = nav_request.frame_tree_node();
  std::string id = nav_request.devtools_navigation_token().ToString();
  std::string frame_id =
      ftn->current_frame_host()->devtools_frame_token().ToString();
  GURL url = nav_request.common_params().url;

  network::mojom::URLResponseHeadDevToolsInfoPtr head_info =
      network::ExtractDevToolsInfo(head);
  DispatchToAgents(ftn, &protocol::NetworkHandler::ResponseReceived, id, id,
                   url, protocol::Network::ResourceTypeEnum::Document,
                   *head_info, frame_id);
}

void OnFetchKeepAliveRequestWillBeSent(
    FrameTreeNode* frame_tree_node,
    const std::string& request_id,
    const network::ResourceRequest& request,
    std::optional<std::pair<const GURL&,
                            const network::mojom::URLResponseHeadDevToolsInfo&>>
        redirect_info) {
  CHECK(frame_tree_node);

  auto timestamp = base::TimeTicks::Now();
  std::string frame_token =
      frame_tree_node->current_frame_host()->devtools_frame_token().ToString();
  GURL initiator_url;
  if (request.request_initiator.has_value()) {
    initiator_url = request.request_initiator->GetURL();
  }
  DispatchToAgents(frame_tree_node,
                   &protocol::NetworkHandler::FetchKeepAliveRequestWillBeSent,
                   request_id, request, initiator_url, frame_token, timestamp,
                   redirect_info);
}

void OnFetchKeepAliveResponseReceived(
    FrameTreeNode* frame_tree_node,
    const std::string& request_id,
    const GURL& url,
    const network::mojom::URLResponseHead& head) {
  CHECK(frame_tree_node);

  std::string frame_token =
      frame_tree_node->current_frame_host()->devtools_frame_token().ToString();
  network::mojom::URLResponseHeadDevToolsInfoPtr head_info =
      network::ExtractDevToolsInfo(head);
  DispatchToAgents(frame_tree_node, &protocol::NetworkHandler::ResponseReceived,
                   request_id, request_id, url,
                   protocol::Network::ResourceTypeEnum::Fetch, *head_info,
                   frame_token);
}

void OnFetchKeepAliveRequestComplete(
    FrameTreeNode* frame_tree_node,
    const std::string& request_id,
    const network::URLLoaderCompletionStatus& status) {
  CHECK(frame_tree_node);

  DispatchToAgents(frame_tree_node, &protocol::NetworkHandler::LoadingComplete,
                   request_id, protocol::Network::ResourceTypeEnum::Fetch,
                   status);
}

void OnPrefetchActivationBeaconWillBeSent(
    FrameTreeNodeId frame_tree_node_id,
    const std::string& request_id,
    const network::ResourceRequest& request,
    std::optional<std::pair<const GURL&,
                            const network::mojom::URLResponseHeadDevToolsInfo&>>
        redirect_info) {
  auto timestamp = base::TimeTicks::Now();
  FrameTreeNode* ftn = FrameTreeNode::GloballyFindByID(frame_tree_node_id);
  if (!ftn) {
    return;
  }
  std::string frame_token =
      ftn->current_frame_host()->devtools_frame_token().ToString();
  GURL initiator_url;
  if (request.request_initiator.has_value()) {
    initiator_url = request.request_initiator->GetURL();
  }
  DispatchToAgents(
      ftn, &protocol::NetworkHandler::PrefetchActivationBeaconWillBeSent,
      request_id, request, initiator_url, frame_token, timestamp,
      redirect_info);
}

void OnPrefetchActivationBeaconResponseReceived(
    FrameTreeNodeId frame_tree_node_id,
    const std::string& request_id,
    const GURL& url,
    const network::mojom::URLResponseHead& head) {
  FrameTreeNode* ftn = FrameTreeNode::GloballyFindByID(frame_tree_node_id);
  if (!ftn) {
    return;
  }
  std::string frame_token =
      ftn->current_frame_host()->devtools_frame_token().ToString();
  network::mojom::URLResponseHeadDevToolsInfoPtr head_info =
      network::ExtractDevToolsInfo(head);
  DispatchToAgents(ftn, &protocol::NetworkHandler::ResponseReceived, request_id,
                   request_id, url, protocol::Network::ResourceTypeEnum::Ping,
                   *head_info, frame_token);
}

void OnPrefetchActivationBeaconRequestComplete(
    FrameTreeNodeId frame_tree_node_id,
    const std::string& request_id,
    const network::URLLoaderCompletionStatus& status) {
  FrameTreeNode* ftn = FrameTreeNode::GloballyFindByID(frame_tree_node_id);
  if (!ftn) {
    return;
  }
  DispatchToAgents(ftn, &protocol::NetworkHandler::LoadingComplete, request_id,
                   protocol::Network::ResourceTypeEnum::Ping, status);
}

void BackForwardCacheNotUsed(
    const NavigationRequest* nav_request,
    const BackForwardCacheCanStoreDocumentResult* result,
    const BackForwardCacheCanStoreTreeResult* tree_result) {
  CHECK(nav_request, base::NotFatalUntil::M159);
  FrameTreeNode* ftn = nav_request->frame_tree_node();
  DispatchToAgents(ftn, &protocol::PageHandler::BackForwardCacheNotUsed,
                   nav_request, result, tree_result);
}

void WillSwapFrameTreeNode(FrameTreeNode& old_node, FrameTreeNode& new_node) {
  auto* host = static_cast<RenderFrameDevToolsAgentHost*>(
      RenderFrameDevToolsAgentHost::GetFor(&old_node));
  if (!host || host->HasSessionsWithoutTabTargetSupport()) {
    return;
  }
  // The new node may have a previous host associated, disconnect it first.
  scoped_refptr<RenderFrameDevToolsAgentHost> previous_host =
      static_cast<RenderFrameDevToolsAgentHost*>(
          RenderFrameDevToolsAgentHost::GetFor(&new_node));
  // Disconnect old host entirely, so it detaches from renderer and does not
  // cause problem if renderer comes back from the BFCache.
  if (previous_host) {
    previous_host->DisconnectWebContents();
  }
  host->SetFrameTreeNode(&new_node);
}

void OnFrameTreeNodeDestroyed(FrameTreeNode& frame_tree_node) {
  // If the child frame is an OOPIF, we emit Page.frameDetached event which
  // otherwise might be lost because the OOPIF target is being destroyed.
  RenderFrameHostImpl* parent = frame_tree_node.parent();
  if (!parent) {
    return;
  }
  if (RenderFrameDevToolsAgentHost::GetFor(&frame_tree_node) !=
      RenderFrameDevToolsAgentHost::GetFor(parent)) {
    DispatchToAgents(
        RenderFrameDevToolsAgentHost::GetFor(parent),
        &protocol::PageHandler::OnFrameDetached,
        frame_tree_node.current_frame_host()->devtools_frame_token());
  }
}

void DidUpdatePolicyContainerHost(FrameTreeNode* ftn) {
  if (!ftn) {
    return;
  }

  DispatchToAgents(ftn,
                   &protocol::NetworkHandler::OnPolicyContainerHostUpdated);
}

void DidUpdateSpeculationCandidates(
    RenderFrameHost& rfh,
    const std::vector<blink::mojom::SpeculationCandidatePtr>& candidates) {
  if (auto* storage = DevToolsPreloadStorage::GetForCurrentDocument(&rfh)) {
    storage->SpeculationCandidatesUpdated(candidates);
  }
}

void DidUpdatePrefetchStatus(
    FrameTreeNode* ftn,
    const base::UnguessableToken& initiator_devtools_navigation_token,
    const GURL& prefetch_url,
    const base::UnguessableToken& preload_pipeline_id,
    PreloadingTriggeringOutcome status,
    PrefetchStatus prefetch_status,
    const std::string& request_id) {
  if (!ftn) {
    return;
  }

  // See a comment in `PreloadingDecider::ctor()`.
  auto* devtools_preload_storage =
      DevToolsPreloadStorage::GetForCurrentDocument(ftn->current_frame_host());
  if (!devtools_preload_storage) {
    return;
  }

  // We update DevToolsPreloadStorage, even if there are no active DevTools
  // sessions, to persist the latest status update.
  devtools_preload_storage->UpdatePrefetchStatus(
      prefetch_url, preload_pipeline_id, status, prefetch_status, request_id);

  std::string initiating_frame_id =
      ftn->current_frame_host()->devtools_frame_token().ToString();
  DispatchToAgents(ftn, &protocol::PreloadHandler::DidUpdatePrefetchStatus,
                   initiator_devtools_navigation_token, initiating_frame_id,
                   prefetch_url, preload_pipeline_id, status, prefetch_status,
                   request_id);
}

void OnPrefetchRequestWillBeSent(
    FrameTreeNode& ftn,
    const std::string& request_id,
    const GURL& initiator,
    const network::ResourceRequest& request,
    std::optional<std::pair<const GURL&,
                            const network::mojom::URLResponseHeadDevToolsInfo&>>
        redirect_info) {
  auto timestamp = base::TimeTicks::Now();
  std::string frame_token =
      ftn.current_frame_host()->devtools_frame_token().ToString();
  DispatchToAgents(&ftn, &protocol::NetworkHandler::PrefetchRequestWillBeSent,
                   request_id, request, initiator, frame_token, timestamp,
                   redirect_info);
}

void OnPrefetchResponseReceived(FrameTreeNode* frame_tree_node,
                                const std::string& request_id,
                                const GURL& url,
                                const network::mojom::URLResponseHead& head) {
  std::string frame_token =
      frame_tree_node->current_frame_host()->devtools_frame_token().ToString();

  network::mojom::URLResponseHeadDevToolsInfoPtr head_info =
      network::ExtractDevToolsInfo(head);
  DispatchToAgents(frame_tree_node, &protocol::NetworkHandler::ResponseReceived,
                   request_id, request_id, url,
                   protocol::Network::ResourceTypeEnum::Prefetch, *head_info,
                   frame_token);
}

void OnPrefetchRequestComplete(
    FrameTreeNode* frame_tree_node,
    const std::string& request_id,
    const network::URLLoaderCompletionStatus& status) {
  DispatchToAgents(frame_tree_node, &protocol::NetworkHandler::LoadingComplete,
                   request_id, protocol::Network::ResourceTypeEnum::Prefetch,
                   status);
}

void OnPrefetchBodyDataReceived(FrameTreeNode* frame_tree_node,
                                const std::string& request_id,
                                const std::string& body,
                                bool is_base64_encoded) {
  DispatchToAgents(frame_tree_node, &protocol::NetworkHandler::BodyDataReceived,
                   request_id, body, is_base64_encoded);
}

bool IsPrerenderAllowed(FrameTree& frame_tree) {
  FrameTreeNode* ftn = frame_tree.root();

  auto* render_frame_agent_host = static_cast<RenderFrameDevToolsAgentHost*>(
      RenderFrameDevToolsAgentHost::GetFor(ftn));
  if (render_frame_agent_host &&
      render_frame_agent_host->HasSessionsWithoutTabTargetSupport()) {
    return false;
  }

  bool is_allowed = true;
  DispatchToAgents(ftn, &protocol::PageHandler::IsPrerenderingAllowed,
                   is_allowed);
  return is_allowed;
}

void WillInitiatePrerender(FrameTree& frame_tree) {
  CHECK(frame_tree.is_prerendering(), base::NotFatalUntil::M159);
  auto* wc = WebContentsImpl::FromFrameTreeNode(frame_tree.root());
  if (auto* host = WebContentsDevToolsAgentHost::GetFor(wc)) {
    host->WillInitiatePrerender(frame_tree.root());
  }

  // For new-tab prerenders (target_hint="_blank"), the prerender lives in a
  // different WebContents from the initiator. Also notify the initiator's
  // DevTools agent host so the prerender target appears in the initiator's
  // DevTools session.
  PrerenderHost* prerender_host =
      PrerenderHost::GetFromFrameTreeNodeIfPrerendering(*frame_tree.root());
  if (prerender_host) {
    WebContents* initiator_wc = prerender_host->initiator_web_contents().get();
    if (initiator_wc && initiator_wc != wc) {
      if (auto* initiator_host =
              WebContentsDevToolsAgentHost::GetFor(initiator_wc)) {
        initiator_host->WillInitiatePrerender(frame_tree.root());
      }
    }
  }
}

void DidActivatePrerender(const NavigationRequest& nav_request,
                          WebContents* initiator_web_contents) {
  FrameTreeNode* ftn = nav_request.frame_tree_node();
  WebContents* activated_web_contents = WebContentsImpl::FromFrameTreeNode(ftn);
  const bool should_update_initiator =
      initiator_web_contents &&
      initiator_web_contents != activated_web_contents &&
      !initiator_web_contents->IsBeingDestroyed();
  UpdateChildFrameTrees(ftn, /* update_target_info= */ true);

  // New-tab prerenders are auto attached to the initiator's DevTools target.
  // After activation, update the initiator to detach the now independent page.
  if (!should_update_initiator) {
    return;
  }
  auto* initiator_host =
      WebContentsDevToolsAgentHost::GetFor(initiator_web_contents);
  if (initiator_host) {
    initiator_host->UpdateChildFrameTrees(/* update_target_info= */ false);
  }
}

void DidUpdatePrerenderStatus(
    FrameTreeNodeId initiator_frame_tree_node_id,
    const base::UnguessableToken& initiator_devtools_navigation_token,
    blink::mojom::SpeculationAction action,
    std::optional<blink::mojom::SpeculationAction> effective_action,
    const GURL& prerender_url,
    bool form_submission,
    std::optional<blink::mojom::SpeculationTargetHint> target_hint,
    const base::UnguessableToken& preload_pipeline_id,
    PreloadingTriggeringOutcome status,
    std::optional<PrerenderFinalStatus> prerender_status,
    std::optional<std::string> disallowed_mojo_interface,
    const std::vector<network::MismatchedHttpRequestHeader>*
        mismatched_headers) {
  auto* ftn = FrameTreeNode::GloballyFindByID(initiator_frame_tree_node_id);
  // ftn will be null if this is browser-initiated, which has no initiator.
  if (!ftn) {
    return;
  }

  // See a comment in `PreloadingDecider::ctor()`.
  auto* devtools_preload_storage =
      DevToolsPreloadStorage::GetForCurrentDocument(ftn->current_frame_host());
  if (!devtools_preload_storage) {
    return;
  }

  // We update DevToolsPreloadStorage, even if there are no active DevTools
  // sessions, to persist the latest status update.
  devtools_preload_storage->UpdatePrerenderStatus(
      action, effective_action, prerender_url, form_submission, target_hint,
      preload_pipeline_id, status, prerender_status, disallowed_mojo_interface,
      mismatched_headers);

  DispatchToAgents(ftn, &protocol::PreloadHandler::DidUpdatePrerenderStatus,
                   initiator_devtools_navigation_token, action,
                   effective_action, prerender_url, form_submission,
                   target_hint, preload_pipeline_id, status, prerender_status,
                   disallowed_mojo_interface, mismatched_headers);
}

namespace {

protocol::String BuildBlockedByResponseReason(
    network::mojom::BlockedByResponseReason reason) {
  // TODO(crbug.com/336752983):
  // Add specific error messages when a subresource load was blocked due to
  // Document-Isolation-Policy (Dip).
  switch (reason) {
    case network::mojom::BlockedByResponseReason::
        kCoepFrameResourceNeedsCoepHeader:
      return protocol::Audits::BlockedByResponseReasonEnum::
          CoepFrameResourceNeedsCoepHeader;
    case network::mojom::BlockedByResponseReason::
        kCoopSandboxedIFrameCannotNavigateToCoopPage:
      return protocol::Audits::BlockedByResponseReasonEnum::
          CoopSandboxedIFrameCannotNavigateToCoopPage;
    case network::mojom::BlockedByResponseReason::kCorpNotSameOrigin:
      return protocol::Audits::BlockedByResponseReasonEnum::CorpNotSameOrigin;
    case network::mojom::BlockedByResponseReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByCoep:
    case network::mojom::BlockedByResponseReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByDip:
    case network::mojom::BlockedByResponseReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByCoepAndDip:
      return protocol::Audits::BlockedByResponseReasonEnum::
          CorpNotSameOriginAfterDefaultedToSameOriginByCoep;
    case network::mojom::BlockedByResponseReason::kCorpNotSameSite:
      return protocol::Audits::BlockedByResponseReasonEnum::CorpNotSameSite;
    case network::mojom::BlockedByResponseReason::kSRIMessageSignatureMismatch:
      return protocol::Audits::BlockedByResponseReasonEnum::
          SRIMessageSignatureMismatch;
  }
}

void ReportBlockedByResponseIssue(
    const GURL& url,
    std::string& requestId,
    FrameTreeNode* ftn,
    RenderFrameHostImpl* parent_frame,
    const network::URLLoaderCompletionStatus& status) {
  CHECK(status.blocked_by_response_reason, base::NotFatalUntil::M159);

  auto issueDetails = protocol::Audits::InspectorIssueDetails::Create();
  auto request = protocol::Audits::AffectedRequest::Create()
                     .SetRequestId(requestId)
                     .SetUrl(url.spec())
                     .Build();
  auto blockedByResponseDetails =
      protocol::Audits::BlockedByResponseIssueDetails::Create()
          .SetRequest(std::move(request))
          .SetReason(
              BuildBlockedByResponseReason(*status.blocked_by_response_reason))
          .Build();

  blockedByResponseDetails->SetBlockedFrame(
      protocol::Audits::AffectedFrame::Create()
          .SetFrameId(
              ftn->current_frame_host()->devtools_frame_token().ToString())
          .Build());
  if (parent_frame) {
    blockedByResponseDetails->SetParentFrame(
        protocol::Audits::AffectedFrame::Create()
            .SetFrameId(parent_frame->devtools_frame_token().ToString())
            .Build());
  }

  issueDetails.SetBlockedByResponseIssueDetails(
      std::move(blockedByResponseDetails));

  auto inspector_issue =
      protocol::Audits::InspectorIssue::Create()
          .SetCode(
              protocol::Audits::InspectorIssueCodeEnum::BlockedByResponseIssue)
          .SetDetails(issueDetails.Build())
          .Build();

  ReportBrowserInitiatedIssue(ftn->current_frame_host(),
                              std::move(inspector_issue));
}

}  // namespace

void OnNavigationRequestFailed(
    const NavigationRequest& nav_request,
    const network::URLLoaderCompletionStatus& status) {
  FrameTreeNode* ftn = nav_request.frame_tree_node();
  std::string id = nav_request.devtools_navigation_token().ToString();

  if (status.blocked_by_response_reason) {
    ReportBlockedByResponseIssue(
        const_cast<NavigationRequest&>(nav_request).GetURL(), id, ftn,
        ftn->parent(), status);
  }

  // If a BFCache navigation fails, it will be restarted as a regular
  // navigation, so we don't want to report this failure.
  if (nav_request.IsServedFromBackForwardCache()) {
    return;
  }

  // Activation of a prerender page is synchronous with its own activation flow
  // (crrev.com/c/2992411); if the prerender is cancelled (e.g. speculation rule
  // removed), the flow will fallback to a normal navigation, which is no longer
  // considered as a page activation.
  CHECK(!nav_request.IsPageActivation(), base::NotFatalUntil::M159);

  DispatchToAgents(ftn, &protocol::NetworkHandler::LoadingComplete, id,
                   protocol::Network::ResourceTypeEnum::Document, status);
}

namespace {

protocol::String ConnectionAllowlistIssueToProtocolError(
    ConnectionAllowlistEmbeddedEnforcementIssue issue) {
  namespace ConnectionAllowlistErrorEnum =
      protocol::Audits::ConnectionAllowlistErrorEnum;
  switch (issue) {
    case ConnectionAllowlistEmbeddedEnforcementIssue::
        kIFrameAttributeLoosensEmbeddingRequirement:
      return ConnectionAllowlistErrorEnum::
          IFrameAttributeLoosensEmbeddingRequirement;
    case ConnectionAllowlistEmbeddedEnforcementIssue::
        kInvalidAllowConnectionAllowlistFrom:
      return ConnectionAllowlistErrorEnum::InvalidAllowConnectionAllowlistFrom;
    case ConnectionAllowlistEmbeddedEnforcementIssue::
        kEmbeddingRequirementNotSatisfied:
      return ConnectionAllowlistErrorEnum::EmbeddingRequirementNotSatisfied;
  }
}

}  // namespace

void OnConnectionAllowlistEmbeddedEnforcementIssue(
    const NavigationRequest& nav_request,
    ConnectionAllowlistEmbeddedEnforcementIssue issue) {
  auto request =
      protocol::Audits::AffectedRequest::Create()
          .SetRequestId(nav_request.devtools_navigation_token().ToString())
          .SetUrl(nav_request.common_params().url.spec())
          .Build();

  auto connection_allowlist_details =
      protocol::Audits::ConnectionAllowlistIssueDetails::Create()
          .SetError(ConnectionAllowlistIssueToProtocolError(issue))
          .SetRequest(std::move(request))
          .Build();

  auto details = protocol::Audits::InspectorIssueDetails::Create()
                     .SetConnectionAllowlistIssueDetails(
                         std::move(connection_allowlist_details))
                     .Build();

  auto inspector_issue = protocol::Audits::InspectorIssue::Create()
                             .SetCode(protocol::Audits::InspectorIssueCodeEnum::
                                          ConnectionAllowlistIssue)
                             .SetDetails(std::move(details))
                             .Build();

  ReportBrowserInitiatedIssue(
      nav_request.frame_tree_node()->current_frame_host(),
      std::move(inspector_issue));
}

void OnNavigationEntryMarkedSkippable(const GURL& url,
                                      RenderFrameHostImpl* rfh) {
  CHECK(rfh, base::NotFatalUntil::M159);

  auto request =
      protocol::Audits::AffectedRequest::Create().SetUrl(url.spec()).Build();

  auto generic_details =
      protocol::Audits::GenericIssueDetails::Create()
          .SetErrorType(protocol::Audits::GenericIssueErrorTypeEnum::
                            NavigationEntryMarkedSkippable)
          .SetRequest(std::move(request))
          .Build();

  auto details = protocol::Audits::InspectorIssueDetails::Create()
                     .SetGenericIssueDetails(std::move(generic_details))
                     .Build();

  auto issue =
      protocol::Audits::InspectorIssue::Create()
          .SetCode(protocol::Audits::InspectorIssueCodeEnum::GenericIssue)
          .SetDetails(std::move(details))
          .Build();

  ReportBrowserInitiatedIssue(rfh, std::move(issue));
}

void OnBackUINavigationWouldSkipAd(RenderFrameHostImpl* rfh) {
  CHECK(rfh);

  auto generic_details =
      protocol::Audits::GenericIssueDetails::Create()
          .SetErrorType(protocol::Audits::GenericIssueErrorTypeEnum::
                            BackUINavigationWouldSkipAd)
          .Build();

  auto details = protocol::Audits::InspectorIssueDetails::Create()
                     .SetGenericIssueDetails(std::move(generic_details))
                     .Build();

  auto issue =
      protocol::Audits::InspectorIssue::Create()
          .SetCode(protocol::Audits::InspectorIssueCodeEnum::GenericIssue)
          .SetDetails(std::move(details))
          .Build();

  ReportBrowserInitiatedIssue(rfh, std::move(issue));
}

bool ShouldBypassCSP(const NavigationRequest& nav_request) {
  DevToolsAgentHostImpl* agent_host =
      RenderFrameDevToolsAgentHost::GetFor(nav_request.frame_tree_node());
  if (!agent_host) {
    return false;
  }

  for (auto* page : protocol::PageHandler::ForAgentHost(agent_host)) {
    if (page->ShouldBypassCSP()) {
      return true;
    }
  }
  return false;
}

bool ShouldBypassCertificateErrors(DevToolsAgentHost* agent_host) {
  if (!agent_host) {
    return false;
  }

  DevToolsAgentHostImpl* host_impl =
      static_cast<DevToolsAgentHostImpl*>(agent_host);
  for (auto* security_handler :
       protocol::SecurityHandler::ForAgentHost(host_impl)) {
    if (security_handler->IsIgnoreCertificateErrorsSet()) {
      return true;
    }
  }
  return false;
}

bool ShouldBypassCertificateErrors() {
  for (auto* browser_agent_host : BrowserDevToolsAgentHost::Instances()) {
    if (ShouldBypassCertificateErrors(browser_agent_host)) {
      return true;
    }
  }
  return false;
}

void ApplyNetworkOverridesForDownload(
    RenderFrameHostImpl* rfh,
    download::DownloadUrlParameters* parameters) {
  FrameTreeNode* ftn =
      FrameTreeNode::GloballyFindByID(rfh->GetFrameTreeNodeId());
  if (ftn) {
    DispatchToAgents(
        ftn, &protocol::EmulationHandler::ApplyNetworkOverridesForDownload,
        parameters);
  }
}

void WillBeginDownload(download::DownloadCreateInfo* info,
                       download::DownloadItem* item) {
  if (!item) {
    return;
  }
  auto* rfh = static_cast<RenderFrameHostImpl*>(
      RenderFrameHost::FromID(info->render_process_id, info->render_frame_id));
  FrameTreeNode* ftn =
      rfh ? FrameTreeNode::GloballyFindByID(rfh->GetFrameTreeNodeId())
          : nullptr;
  if (!ftn) {
    return;
  }
  DispatchToAgents(ftn, &protocol::BrowserHandler::DownloadWillBegin, ftn,
                   item);
  DispatchToAgents(ftn, &protocol::PageHandler::DownloadWillBegin, ftn, item);

  for (auto* agent_host : BrowserDevToolsAgentHost::Instances()) {
    for (auto* browser_handler :
         protocol::BrowserHandler::ForAgentHost(agent_host)) {
      browser_handler->DownloadWillBegin(ftn, item);
    }
  }
}

void OnSignedExchangeReceived(
    FrameTreeNode* frame_tree_node,
    std::optional<const base::UnguessableToken> devtools_navigation_token,
    const GURL& outer_request_url,
    const network::mojom::URLResponseHead& outer_response,
    const std::optional<SignedExchangeEnvelope>& envelope,
    const scoped_refptr<net::X509Certificate>& certificate,
    const std::optional<net::SSLInfo>& ssl_info,
    const std::vector<SignedExchangeError>& errors) {
  DispatchToAgents(frame_tree_node,
                   &protocol::NetworkHandler::OnSignedExchangeReceived,
                   devtools_navigation_token, outer_request_url, outer_response,
                   envelope, certificate, ssl_info, errors);
}

namespace inspector_will_send_navigation_request_event {
std::unique_ptr<base::trace_event::TracedValue> Data(
    const base::UnguessableToken& request_id) {
  auto value = std::make_unique<base::trace_event::TracedValue>();
  value->SetString("requestId", request_id.ToString());
  return value;
}
}  // namespace inspector_will_send_navigation_request_event

void OnSignedExchangeCertificateRequestSent(
    FrameTreeNode* frame_tree_node,
    const base::UnguessableToken& request_id,
    const base::UnguessableToken& loader_id,
    const network::ResourceRequest& request,
    const GURL& signed_exchange_url) {
  // Make sure both back-ends yield the same timestamp.
  auto timestamp = base::TimeTicks::Now();
  network::mojom::URLRequestDevToolsInfoPtr request_info =
      network::ExtractDevToolsInfo(request);
  DispatchToAgents(frame_tree_node, &protocol::NetworkHandler::RequestSent,
                   request_id.ToString(), loader_id.ToString(), request.headers,
                   *request_info,
                   protocol::Network::Initiator::TypeEnum::SignedExchange,
                   signed_exchange_url, /*initiator_devtools_request_id=*/"",
                   /*frame_token=*/std::nullopt, timestamp);

  auto value = std::make_unique<base::trace_event::TracedValue>();
  value->SetString("requestId", request_id.ToString());
  TRACE_EVENT_INSTANT_WITH_TIMESTAMP1(
      "devtools.timeline", "ResourceWillSendRequest", TRACE_EVENT_SCOPE_PROCESS,
      timestamp, "data",
      inspector_will_send_navigation_request_event::Data(request_id));
}

void OnSignedExchangeCertificateResponseReceived(
    FrameTreeNode* frame_tree_node,
    const base::UnguessableToken& request_id,
    const base::UnguessableToken& loader_id,
    const GURL& url,
    const network::mojom::URLResponseHead& head) {
  network::mojom::URLResponseHeadDevToolsInfoPtr head_info =
      network::ExtractDevToolsInfo(head);
  DispatchToAgents(frame_tree_node, &protocol::NetworkHandler::ResponseReceived,
                   request_id.ToString(), loader_id.ToString(), url,
                   protocol::Network::ResourceTypeEnum::Other, *head_info,
                   std::nullopt);
}

void OnSignedExchangeCertificateRequestCompleted(
    FrameTreeNode* frame_tree_node,
    const base::UnguessableToken& request_id,
    const network::URLLoaderCompletionStatus& status) {
  DispatchToAgents(frame_tree_node, &protocol::NetworkHandler::LoadingComplete,
                   request_id.ToString(),
                   protocol::Network::ResourceTypeEnum::Other, status);
}

void ThrottleForServiceWorkerAgentHost(
    ServiceWorkerDevToolsAgentHost* agent_host,
    DevToolsAgentHostImpl* requesting_agent_host,
    scoped_refptr<DevToolsThrottleHandle> throttle_handle) {
  for (auto* target_handler :
       protocol::TargetHandler::ForAgentHost(requesting_agent_host)) {
    target_handler->AddWorkerThrottle(agent_host, throttle_handle);
  }
}

void CreateAndAddNavigationThrottles(NavigationThrottleRegistry& registry) {
  auto* navigation_handle = &registry.GetNavigationHandle();
  FrameTreeNode* frame_tree_node =
      NavigationRequest::From(navigation_handle)->frame_tree_node();
  FrameTreeNode* parent = FrameTreeNode::From(frame_tree_node->parent());

  if (!parent) {
    FrameTreeNode* outer_delegate_node =
        frame_tree_node->render_manager()->GetOuterDelegateNode();
    if (outer_delegate_node && frame_tree_node->IsFencedFrameRoot()) {
      parent = outer_delegate_node->parent()->frame_tree_node();
    } else if (frame_tree_node->GetFrameType() ==
                   FrameType::kPrerenderMainFrame &&
               !frame_tree_node->current_frame_host()
                    ->has_committed_any_navigation()) {
      if (auto* agent_host = WebContentsDevToolsAgentHost::GetFor(
              WebContentsImpl::FromFrameTreeNode(frame_tree_node))) {
        // For prerender, perform auto-attach to tab target at the point of
        // initial navigation.
        agent_host->auto_attacher()->CreateAndAddNavigationThrottles(registry);
        return;
      }
      // For new-tab prerenders (target_hint="_blank"), also create throttles
      // via the initiator's DevTools agent host.
      PrerenderHost* prerender_host =
          PrerenderHost::GetFromFrameTreeNodeIfPrerendering(*frame_tree_node);
      if (prerender_host) {
        WebContents* initiator_wc =
            prerender_host->initiator_web_contents().get();
        if (initiator_wc && initiator_wc != WebContentsImpl::FromFrameTreeNode(
                                                frame_tree_node)) {
          if (auto* initiator_agent_host =
                  WebContentsDevToolsAgentHost::GetFor(initiator_wc)) {
            initiator_agent_host->auto_attacher()
                ->CreateAndAddNavigationThrottles(registry);
            return;
          }
        }
      }
    }
  }

  if (parent) {
    if (auto* agent_host = RenderFrameDevToolsAgentHost::GetFor(parent)) {
      agent_host->auto_attacher()->CreateAndAddNavigationThrottles(registry);
    }
  } else {
    for (DevToolsAgentHostImpl* host : BrowserDevToolsAgentHost::Instances()) {
      host->auto_attacher()->CreateAndAddNavigationThrottles(registry);
    }
    if (auto* agent_host = WebContentsDevToolsAgentHost::GetFor(
            WebContentsImpl::FromFrameTreeNode(frame_tree_node))) {
      agent_host->auto_attacher()->CreateAndAddNavigationThrottles(registry);
    }
  }
}

void ThrottleServiceWorkerMainScriptFetch(
    ServiceWorkerContextWrapper* wrapper,
    int64_t version_id,
    const GlobalRenderFrameHostId& requesting_frame_id,
    scoped_refptr<DevToolsThrottleHandle> throttle_handle) {
  ServiceWorkerDevToolsAgentHost* agent_host =
      ServiceWorkerDevToolsManager::GetInstance()
          ->GetDevToolsAgentHostForNewInstallingWorker(wrapper, version_id);
  CHECK(agent_host, base::NotFatalUntil::M159);

  // TODO(crbug.com/40276949): We should probably also add the
  // possibility for Browser wide agents to throttle the request.

  // If we have a requesting_frame_id, we should have a frame and a frame tree
  // node. However since the lifetime of these objects can be complex, we check
  // at each step that we indeed can go reach all the way to the FrameTreeNode.
  if (!requesting_frame_id) {
    return;
  }

  RenderFrameHostImpl* requesting_frame =
      RenderFrameHostImpl::FromID(requesting_frame_id);
  if (!requesting_frame) {
    return;
  }

  FrameTreeNode* ftn = requesting_frame->frame_tree_node();
  CHECK(ftn, base::NotFatalUntil::M159);

  DevToolsAgentHostImpl* requesting_agent_host =
      RenderFrameDevToolsAgentHost::GetFor(ftn);
  if (!requesting_agent_host) {
    return;
  }

  ThrottleForServiceWorkerAgentHost(agent_host, requesting_agent_host,
                                    throttle_handle);

  // When the service worker is throttled for DevTools, there is no
  // renderer for the service worker yet and that means that the NetworkHandler
  // does not have a reference to the network content and DevTools protocol
  // commands that depend on it will not work. To fix this, we need to set the
  // storage partition for the service worker on the Network handler.
  for (auto* network_handler :
       protocol::NetworkHandler::ForAgentHost(agent_host)) {
    network_handler->SetStoragePartition(wrapper->storage_partition());
  }
}

void ThrottleWorkerMainScriptFetch(
    DedicatedWorkerDevToolsAgentHost* agent_host,
    DedicatedWorkerDevToolsAgentHost* parent_worker_agent_host,
    const GlobalRenderFrameHostId& ancestor_render_frame_host_id,
    scoped_refptr<DevToolsThrottleHandle> throttle_handle) {
  if (!agent_host) {
    return;
  }

  RenderFrameHostImpl* rfh =
      RenderFrameHostImpl::FromID(ancestor_render_frame_host_id);
  if (!rfh) {
    return;
  }

  FrameTreeNode* ftn = rfh->frame_tree_node();
  DispatchToAgents(ftn, &protocol::TargetHandler::AddWorkerThrottle, agent_host,
                   throttle_handle);

  // Use the agent host of the parent worker that the browser holds. Do not
  // find the parent worker by its ID in the global agent host map.
  if (parent_worker_agent_host) {
    DispatchToAgents(parent_worker_agent_host,
                     &protocol::TargetHandler::AddWorkerThrottle, agent_host,
                     throttle_handle);
  }
}

bool ShouldWaitForDebuggerInWindowOpen() {
  for (auto* browser_agent_host : BrowserDevToolsAgentHost::Instances()) {
    for (auto* target_handler :
         protocol::TargetHandler::ForAgentHost(browser_agent_host)) {
      if (target_handler->ShouldThrottlePopups()) {
        return true;
      }
    }
  }
  return false;
}

DevtoolsOverriddenOutputParams ApplyEmulationOverrides(
    DevToolsAgentHostImpl* agent_host,
    net::HttpRequestHeaders* headers,
    const GURL& url) {
  DevtoolsOverriddenOutputParams output_params;
  for (auto* emulation : protocol::EmulationHandler::ForAgentHost(agent_host)) {
    if (!emulation->MayApplyOverridesTo(url)) {
      continue;
    }
    bool ua_overridden = false;
    bool accept_language_overridden = false;
    emulation->ApplyOverrides(headers, &ua_overridden,
                              &accept_language_overridden);

    output_params.user_agent_overridden |= ua_overridden;
    output_params.accept_language_overridden |= accept_language_overridden;
  }
  return output_params;
}

namespace {
// This is a helper function used in ApplyNetworkRequestOverrides and
// ApplyUserAgentMetadataOverrides to help correctly set network request header
// overrides. It behaves the same as RenderFrameDevToolsAgentHost::GetFor for
// all FrameTreeNodes except those that are prerendering. For prerendering
// FrameTreeNodes, it returns the DevToolsAgentHost of the primary main frame,
// even if it has a DTAH of its own. The network header overrides are applied
// too early, before the correct values sent by the client are propagated to the
// prerender's DTAH's handlers. As a result, we use the values that were
// previously set for the primary main frame.
DevToolsAgentHostImpl* GetDevToolsAgentHostForNetworkOverrides(
    FrameTreeNode* frame_tree_node) {
  if (frame_tree_node->frame_tree().is_prerendering()) {
    return RenderFrameDevToolsAgentHost::GetFor(
        WebContentsImpl::FromFrameTreeNode(frame_tree_node)
            ->GetPrimaryMainFrame()
            ->frame_tree_node());
  }
  return RenderFrameDevToolsAgentHost::GetFor(frame_tree_node);
}

DevtoolsOverriddenOutputParams ApplyNetworkRequestOverrides(
    DevToolsAgentHostImpl* agent_host,
    const GURL& request_url,
    net::HttpRequestHeaders* headers,
    bool* disable_cache,
    bool* network_instrumentation_enabled,
    bool* skip_service_worker,
    GURL* referrer_override) {
  for (auto* network : protocol::NetworkHandler::ForAgentHost(agent_host)) {
    if (!network->enabled()) {
      continue;
    }
    if (!network->MayApplyOverridesTo(request_url)) {
      continue;
    }
    if (network_instrumentation_enabled) {
      *network_instrumentation_enabled = true;
    }
    network->ApplyOverrides(headers, skip_service_worker, disable_cache,
                            referrer_override);
  }

  return ApplyEmulationOverrides(agent_host, headers, request_url);
}

// Returns the value of `name` without the overrides of sessions whose client
// may not attach to `url`: the value set by the last session that may, since
// sessions apply overrides in order, or else its value in `original_headers`.
std::optional<std::string> GetRevertedHeaderValue(
    const std::vector<protocol::NetworkHandler*>& networks,
    const GURL& url,
    const net::HttpRequestHeaders& original_headers,
    std::string_view name) {
  std::optional<std::string> value = original_headers.GetHeader(name);
  for (auto* network : networks) {
    if (!network->enabled() || !network->MayApplyOverridesTo(url)) {
      continue;
    }
    for (const auto& [header_name, header_value] : network->extra_headers()) {
      if (base::EqualsCaseInsensitiveASCII(header_name, name)) {
        value = header_value;
      }
    }
  }
  return value;
}

// Sets `name` to `value` in `headers`, or removes it if `value` is
// std::nullopt, and records the change in `headers_update_params`.
void SetHeaderOrRemoveIfAbsent(
    std::string_view name,
    const std::optional<std::string>& value,
    net::HttpRequestHeaders* headers,
    network::HttpRequestHeadersUpdateParams* headers_update_params) {
  if (value) {
    headers->SetHeader(name, *value);
    headers_update_params->modified_headers.SetHeader(name, *value);
    return;
  }
  headers->RemoveHeader(name);
  headers_update_params->removed_headers.emplace_back(name);
}

// If `name` was overridden by emulation, sets it to its value in
// `allowed_emulation_headers` if a session that may still apply emulation
// overrides overrides it, and otherwise reverts it to `reverted_value` and
// clears `overridden_by_emulation`. Returns whether `headers` changed.
bool RevertEmulationOverride(
    std::string_view name,
    bool overridden_by_allowed_session,
    const net::HttpRequestHeaders& allowed_emulation_headers,
    const std::optional<std::string>& reverted_value,
    bool* overridden_by_emulation,
    net::HttpRequestHeaders* headers,
    network::HttpRequestHeadersUpdateParams* headers_update_params) {
  if (!*overridden_by_emulation) {
    return false;
  }
  if (overridden_by_allowed_session) {
    // The request may carry a restricted session's value, since the last
    // session to apply its overrides wins.
    std::string value = *allowed_emulation_headers.GetHeader(name);
    headers->SetHeader(name, value);
    headers_update_params->modified_headers.SetHeader(name, value);
    return true;
  }
  // Only restricted sessions overrode it, so let the navigation compute it
  // again, and remove it if it had no value before the overrides.
  *overridden_by_emulation = false;
  SetHeaderOrRemoveIfAbsent(name, reverted_value, headers,
                            headers_update_params);
  return true;
}

}  // namespace

void ApplyExtraHeadersForWebSocket(
    const GlobalRenderFrameHostId& frame_id,
    const std::optional<base::UnguessableToken>& devtools_worker_token,
    const GURL& url,
    net::HttpRequestHeaders* headers) {
  auto apply_overrides = [&url, headers](DevToolsAgentHostImpl* agent_host) {
    if (!agent_host) {
      return;
    }
    bool disable_cache = false;
    bool skip_service_worker = false;
    ApplyNetworkRequestOverrides(agent_host, url, headers, &disable_cache,
                                 nullptr, &skip_service_worker, nullptr);
  };
  if (RenderFrameHostImpl* frame = RenderFrameHostImpl::FromID(frame_id)) {
    if (FrameTreeNode* ftn = frame->frame_tree_node()) {
      apply_overrides(GetDevToolsAgentHostForNetworkOverrides(ftn));
    }
  }
  if (!devtools_worker_token || devtools_worker_token->is_empty()) {
    return;
  }
  // `frame_id` identifies the type of the worker. See the declaration. Find a
  // worker only among the workers of its type. The browser makes the DevTools
  // token of each worker.
  if (frame_id.frame_routing_id != IPC::mojom::kRoutingIdNone) {
    // A dedicated worker. Find it in the browser-owned WorkerDevToolsManager
    // and not in the global agent host map.
    apply_overrides(
        WorkerDevToolsManager::GetInstance().GetDevToolsHostFromToken(
            *devtools_worker_token));
    return;
  }
  // A shared worker or a service worker. Its token is the ID of its agent
  // host. Do not apply the overrides of an agent host of a different type.
  scoped_refptr<DevToolsAgentHostImpl> worker_agent_host =
      DevToolsAgentHostImpl::GetForId(devtools_worker_token->ToString());
  if (!worker_agent_host) {
    return;
  }
  const std::string type = worker_agent_host->GetType();
  if (type != DevToolsAgentHost::kTypeSharedWorker &&
      type != DevToolsAgentHost::kTypeServiceWorker) {
    return;
  }
  apply_overrides(worker_agent_host.get());
}

DevtoolsOverriddenOutputParams ApplyNetworkRequestOverrides(
    FrameTreeNode* frame_tree_node,
    const GURL& url,
    blink::mojom::BeginNavigationParams* begin_params,
    bool* report_raw_headers,
    GURL* referrer_override) {
  bool disable_cache = false;
  DevToolsAgentHostImpl* agent_host =
      GetDevToolsAgentHostForNetworkOverrides(frame_tree_node);
  if (!agent_host) {
    return {};
  }
  net::HttpRequestHeaders headers;
  headers.AddHeadersFromString(begin_params->headers);
  DevtoolsOverriddenOutputParams output_params = ApplyNetworkRequestOverrides(
      agent_host, url, &headers, &disable_cache, report_raw_headers,
      &begin_params->skip_service_worker, referrer_override);
  if (disable_cache) {
    begin_params->load_flags &=
        ~(net::LOAD_VALIDATE_CACHE | net::LOAD_SKIP_CACHE_VALIDATION |
          net::LOAD_ONLY_FROM_CACHE | net::LOAD_DISABLE_CACHE);
    begin_params->load_flags |= net::LOAD_BYPASS_CACHE;
  }

  begin_params->headers = headers.ToString();
  return output_params;
}

bool RevertDisallowedNetworkOverridesOnRedirect(
    FrameTreeNode* frame_tree_node,
    const GURL& redirect_url,
    const net::HttpRequestHeaders& original_headers,
    net::HttpRequestHeaders* headers,
    network::HttpRequestHeadersUpdateParams* headers_update_params,
    bool* devtools_user_agent_override,
    bool* devtools_accept_language_override,
    bool* headers_reverted) {
  *headers_reverted = false;
  DevToolsAgentHostImpl* agent_host =
      GetDevToolsAgentHostForNetworkOverrides(frame_tree_node);
  if (!agent_host) {
    return true;
  }
  std::vector<protocol::NetworkHandler*> networks =
      protocol::NetworkHandler::ForAgentHost(agent_host);
  for (auto* network : networks) {
    if (!network->enabled() || network->MayApplyOverridesTo(redirect_url)) {
      continue;
    }
    for (const auto& [name, value] : network->extra_headers()) {
      if (base::EqualsCaseInsensitiveASCII(name,
                                           net::HttpRequestHeaders::kReferer) &&
          GURL(value).is_valid()) {
        return false;
      }
      // A value set by a navigation throttle on this redirect replaces it, and
      // NavigationURLLoaderImpl sets the Accept header itself.
      if (headers_update_params->modified_headers.HasHeader(name) ||
          base::EqualsCaseInsensitiveASCII(name,
                                           net::HttpRequestHeaders::kAccept)) {
        continue;
      }
      SetHeaderOrRemoveIfAbsent(name,
                                GetRevertedHeaderValue(networks, redirect_url,
                                                       original_headers, name),
                                headers, headers_update_params);
      *headers_reverted = true;
    }
  }
  // Emulation overrides of sessions that may still apply them win over the
  // network overrides and the original headers, like at navigation start.
  net::HttpRequestHeaders allowed_emulation_headers;
  DevtoolsOverriddenOutputParams allowed_emulation_overrides =
      ApplyEmulationOverrides(agent_host, &allowed_emulation_headers,
                              redirect_url);
  *headers_reverted |= RevertEmulationOverride(
      net::HttpRequestHeaders::kUserAgent,
      allowed_emulation_overrides.user_agent_overridden,
      allowed_emulation_headers,
      GetRevertedHeaderValue(networks, redirect_url, original_headers,
                             net::HttpRequestHeaders::kUserAgent),
      devtools_user_agent_override, headers, headers_update_params);
  *headers_reverted |= RevertEmulationOverride(
      net::HttpRequestHeaders::kAcceptLanguage,
      allowed_emulation_overrides.accept_language_overridden,
      allowed_emulation_headers,
      GetRevertedHeaderValue(networks, redirect_url, original_headers,
                             net::HttpRequestHeaders::kAcceptLanguage),
      devtools_accept_language_override, headers, headers_update_params);
  return true;
}

bool ApplyUserAgentMetadataOverrides(
    FrameTreeNode* frame_tree_node,
    std::optional<blink::UserAgentMetadata>* override_out,
    const GURL& url) {
  DevToolsAgentHostImpl* agent_host =
      GetDevToolsAgentHostForNetworkOverrides(frame_tree_node);
  if (!agent_host) {
    return false;
  }

  bool result = false;
  for (auto* emulation : protocol::EmulationHandler::ForAgentHost(agent_host)) {
    if (!emulation->MayApplyOverridesTo(url)) {
      continue;
    }
    result = emulation->ApplyUserAgentMetadataOverrides(override_out) || result;
  }

  return result;
}

bool ApplyNetworkCookieControlsOverrides(
    RenderFrameHostImpl& rfh,
    net::CookieSettingOverrides& overrides) {
  FrameTreeNode* ftn = rfh.frame_tree_node();
  if (!ftn) {
    return false;
  }
  DevToolsAgentHostImpl* agent_host =
      GetDevToolsAgentHostForNetworkOverrides(ftn);

  return ApplyNetworkCookieControlsOverrides(agent_host, overrides);
}

bool ApplyNetworkCookieControlsOverrides(
    DevToolsAgentHostImpl* agent_host,
    net::CookieSettingOverrides& overrides) {
  if (!agent_host) {
    return false;
  }
  for (auto* network : protocol::NetworkHandler::ForAgentHost(agent_host)) {
    if (network->enabled()) {
      network->ApplyCookieControlsOverrides(overrides);
    }
  }
  return !overrides.empty();
}

namespace {
template <typename HandlerType>
bool MaybeCreateProxyForInterception(
    DevToolsAgentHostImpl* agent_host,
    int process_id,
    StoragePartition* storage_partition,
    const base::UnguessableToken& frame_token,
    bool is_navigation,
    bool is_download,
    const DevToolsCookieContext& cookie_context,
    network::mojom::URLLoaderFactoryOverride* agent_override,
    mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
        header_client) {
  if (!agent_host) {
    return false;
  }
  bool had_interceptors = false;
  const auto& handlers = HandlerType::ForAgentHost(agent_host);
  for (const auto& handler : std::views::reverse(handlers)) {
    had_interceptors |= handler->MaybeCreateProxyForInterception(
        process_id, storage_partition, frame_token, is_navigation, is_download,
        cookie_context, agent_override, header_client);
  }
  return had_interceptors;
}

}  // namespace

bool WillCreateURLLoaderFactoryParams::Run(
    bool is_navigation,
    bool is_download,
    const DevToolsCookieContext& cookie_context,
    network::URLLoaderFactoryBuilder& factory_builder,
    network::mojom::URLLoaderFactoryOverridePtr* factory_override,
    mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
        header_client) {
  CHECK(!is_download || is_navigation);

  network::mojom::URLLoaderFactoryOverride devtools_override;
  // If caller passed some existing overrides, use those.
  // Otherwise, use our local var, then if handlers actually
  // decide to intercept, move it to |factory_override|.
  network::mojom::URLLoaderFactoryOverride* handler_override =
      factory_override && *factory_override ? factory_override->get()
                                            : &devtools_override;

  // Order of targets and sessions matters -- the later proxy is created,
  // the closer it is to the network. So process frame's FetchHandler
  // and then browser's FetchHandler.
  // Within the target, the agents added earlier are closer to network.
  bool had_interceptors =
      MaybeCreateProxyForInterception<protocol::FetchHandler>(
          agent_host_, process_id_, storage_partition_, devtools_token_,
          is_navigation, is_download, cookie_context, handler_override,
          header_client);

  // TODO(caseq): assure deterministic order of browser agents (or sessions).
  for (auto* browser_agent_host : BrowserDevToolsAgentHost::Instances()) {
    had_interceptors |= MaybeCreateProxyForInterception<protocol::FetchHandler>(
        browser_agent_host, process_id_, storage_partition_, devtools_token_,
        is_navigation, is_download, cookie_context, handler_override,
        header_client);
  }
  if (!had_interceptors) {
    return false;
  }
  CHECK(handler_override->overriding_factory);
  CHECK(handler_override->overridden_factory_receiver);
  if (!factory_override) {
    // Not a subresource navigation, so just override the target receiver.
    auto [receiver, remote] = factory_builder.Append();
    mojo::FusePipes(std::move(receiver),
                    std::move(devtools_override.overriding_factory));
    mojo::FusePipes(std::move(devtools_override.overridden_factory_receiver),
                    std::move(remote));
  } else if (!*factory_override) {
    // No other overrides, so just returns ours as is.
    *factory_override = network::mojom::URLLoaderFactoryOverride::New(
        std::move(devtools_override.overriding_factory),
        std::move(devtools_override.overridden_factory_receiver),
        /*skip_cors_enabled_scheme_check=*/false);
  }
  // ... else things are already taken care of, as handler_override was pointing
  // to factory override and we've done all magic in-place.
  CHECK(!devtools_override.overriding_factory);
  CHECK(!devtools_override.overridden_factory_receiver);

  return true;
}

WillCreateURLLoaderFactoryParams::WillCreateURLLoaderFactoryParams(
    DevToolsAgentHostImpl* agent_host,
    const base::UnguessableToken& devtools_token,
    int process_id,
    StoragePartition* storage_partition)
    : agent_host_(agent_host),
      devtools_token_(devtools_token),
      process_id_(process_id),
      storage_partition_(storage_partition) {}

WillCreateURLLoaderFactoryParams WillCreateURLLoaderFactoryParams::ForFrame(
    RenderFrameHostImpl* rfh) {
  return WillCreateURLLoaderFactoryParams(
      RenderFrameDevToolsAgentHost::GetFor(rfh), rfh->GetDevToolsFrameToken(),
      rfh->GetProcess()->GetDeprecatedID(),
      rfh->GetProcess()->GetStoragePartition());
}

WillCreateURLLoaderFactoryParams
WillCreateURLLoaderFactoryParams::ForServiceWorker(RenderProcessHost& rph,
                                                   int routing_id) {
  ServiceWorkerDevToolsAgentHost* agent_host =
      ServiceWorkerDevToolsManager::GetInstance()
          ->GetDevToolsAgentHostForWorker(rph.GetID(), routing_id);
  CHECK(agent_host);
  return WillCreateURLLoaderFactoryParams(
      agent_host, agent_host->devtools_worker_token(), rph.GetDeprecatedID(),
      rph.GetStoragePartition());
}

std::optional<WillCreateURLLoaderFactoryParams>
WillCreateURLLoaderFactoryParams::ForServiceWorkerMainScript(
    const ServiceWorkerContextWrapper* context_wrapper,
    std::optional<int64_t> version_id) {
  if (!version_id.has_value()) {
    return std::nullopt;
  }

  // If we have a version_id, we are fetching a worker main script. We have a
  // DevtoolsAgentHost ready for the worker and we can add the devtools override
  // before instantiating the URLFactoryLoader.
  ServiceWorkerDevToolsAgentHost* agent_host =
      ServiceWorkerDevToolsManager::GetInstance()
          ->GetDevToolsAgentHostForNewInstallingWorker(context_wrapper,
                                                       *version_id);
  CHECK(agent_host);
  return WillCreateURLLoaderFactoryParams(
      agent_host, agent_host->devtools_worker_token(),
      ChildProcessHost::kInvalidUniqueID, context_wrapper->storage_partition());
}

std::optional<WillCreateURLLoaderFactoryParams>
WillCreateURLLoaderFactoryParams::ForSharedWorker(SharedWorkerHost* host) {
  auto* agent_host = SharedWorkerDevToolsAgentHost::GetFor(host);
  if (!agent_host) {
    return std::nullopt;
  }
  RenderProcessHost* rph = agent_host->GetProcessHost();
  CHECK(rph);
  return WillCreateURLLoaderFactoryParams(
      agent_host, agent_host->devtools_worker_token(), rph->GetDeprecatedID(),
      rph->GetStoragePartition());
}

WillCreateURLLoaderFactoryParams
WillCreateURLLoaderFactoryParams::ForWorkerMainScript(
    network::mojom::RequestDestination request_destination,
    const DedicatedWorkerHost* creator_worker,
    const base::UnguessableToken& worker_token,
    RenderFrameHostImpl& ancestor_render_frame_host) {
  // Use the agent host of the parent worker that the browser holds. Do not
  // find the parent worker by its ID in the global agent host map.
  if (creator_worker) {
    if (DedicatedWorkerDevToolsAgentHost* parent_host =
            DedicatedWorkerDevToolsAgentHost::GetFor(creator_worker)) {
      return WillCreateURLLoaderFactoryParams(
          parent_host, worker_token,
          ancestor_render_frame_host.GetProcess()->GetDeprecatedID(),
          ancestor_render_frame_host.GetProcess()->GetStoragePartition());
    }
  }
  // The agent host of a frame that is not a local root is the agent host of
  // its local root. For a dedicated worker of such a frame, use that agent host
  // with the worker token. A shared worker always uses the parameters of the
  // frame.
  // A dedicated worker of a local root uses the frame token (see below), so
  // the token is different for the two types of frame. This difference is
  // existing behavior and not a goal. This function keeps it.
  const bool is_dedicated_worker =
      request_destination == network::mojom::RequestDestination::kWorker;
  if (is_dedicated_worker && !creator_worker &&
      !ancestor_render_frame_host.is_local_root()) {
    if (DevToolsAgentHostImpl* local_root_host =
            RenderFrameDevToolsAgentHost::GetFor(&ancestor_render_frame_host)) {
      return WillCreateURLLoaderFactoryParams(
          local_root_host, worker_token,
          ancestor_render_frame_host.GetProcess()->GetDeprecatedID(),
          ancestor_render_frame_host.GetProcess()->GetStoragePartition());
    }
  }
  // Use the ancestor frame's interceptor to align with the interception
  // behavior in the renderer that reuses the same url loader factory from
  // the ancestor frame for the worker.
  return WillCreateURLLoaderFactoryParams::ForFrame(
      &ancestor_render_frame_host);
}

void OnNavigationRequestWillBeSent(
    const NavigationRequest& navigation_request) {
  // Note this intentionally deviates from the usual instrumentation signal
  // logic and dispatches to all agents upwards from the frame, to make sure
  // the security checks are properly applied even if no DevTools session is
  // established for the navigated frame itself. This is because the page
  // agent may navigate all of its subframes currently.
  for (RenderFrameHostImpl* rfh =
           navigation_request.frame_tree_node()->current_frame_host();
       rfh; rfh = rfh->GetParentOrOuterDocument()) {
    // Only check frames that qualify as DevTools targets, i.e. (local)? roots.
    if (!RenderFrameDevToolsAgentHost::ShouldCreateDevToolsForHost(rfh)) {
      continue;
    }
    auto* agent_host = static_cast<RenderFrameDevToolsAgentHost*>(
        RenderFrameDevToolsAgentHost::GetFor(rfh));
    if (!agent_host) {
      continue;
    }
    agent_host->OnNavigationRequestWillBeSent(navigation_request);
  }

  // We use CachedNavigationURLLoader for page activation (BFCache navigations
  // and Prerender activations) and don't actually send a network request, so we
  // don't report this request to DevTools.
  if (navigation_request.IsPageActivation()) {
    return;
  }

  // Make sure both back-ends yield the same timestamp.
  auto timestamp = base::TimeTicks::Now();
  DispatchToAgents(navigation_request.frame_tree_node(),
                   &protocol::NetworkHandler::NavigationRequestWillBeSent,
                   navigation_request, timestamp);
  TRACE_EVENT_INSTANT_WITH_TIMESTAMP1(
      "devtools.timeline", "ResourceWillSendRequest", TRACE_EVENT_SCOPE_PROCESS,
      timestamp, "data",
      inspector_will_send_navigation_request_event::Data(
          navigation_request.devtools_navigation_token()));
}

// Notify the provided agent host of a certificate error. Returns true if one of
// the host's handlers will handle the certificate error.
bool NotifyCertificateError(DevToolsAgentHost* host,
                            int cert_error,
                            const GURL& request_url,
                            const CertErrorCallback& callback) {
  DevToolsAgentHostImpl* host_impl = static_cast<DevToolsAgentHostImpl*>(host);
  for (auto* security_handler :
       protocol::SecurityHandler::ForAgentHost(host_impl)) {
    if (security_handler->NotifyCertificateError(cert_error, request_url,
                                                 callback)) {
      return true;
    }
  }
  return false;
}

bool HandleCertificateError(WebContents* web_contents,
                            int cert_error,
                            const GURL& request_url,
                            CertErrorCallback callback) {
  if (!DevToolsAgentHost::HasFor(web_contents)) {
    return false;
  }
  scoped_refptr<DevToolsAgentHost> agent_host =
      DevToolsAgentHost::GetOrCreateFor(web_contents).get();
  if (NotifyCertificateError(agent_host.get(), cert_error, request_url,
                             callback)) {
    // Only allow a single agent host to handle the error.
    callback.Reset();
  }

  for (auto* browser_agent_host : BrowserDevToolsAgentHost::Instances()) {
    if (NotifyCertificateError(browser_agent_host, cert_error, request_url,
                               callback)) {
      // Only allow a single agent host to handle the error.
      callback.Reset();
    }
  }
  return !callback;
}

void WillStartDragging(FrameTreeNode* main_frame_tree_node,
                       const DropData& drop_data,
                       const blink::mojom::DragDataPtr drag_data,
                       blink::DragOperationsMask drag_operations_mask,
                       bool* intercepted) {
  CHECK(main_frame_tree_node->frame_tree().root() == main_frame_tree_node,
        base::NotFatalUntil::M159);
  DispatchToAgents(main_frame_tree_node, &protocol::InputHandler::StartDragging,
                   drop_data, *drag_data, drag_operations_mask, intercepted);
}

void DragEnded(FrameTreeNode& node) {
  CHECK(node.frame_tree().root() == &node, base::NotFatalUntil::M159);
  DispatchToAgents(&node, &protocol::InputHandler::DragEnded);
}

namespace {
std::unique_ptr<protocol::Array<protocol::String>> BuildExclusionReasons(
    net::CookieInclusionStatus status) {
  auto exclusion_reasons =
      std::make_unique<protocol::Array<protocol::String>>();
  if (status.HasExclusionReason(
          net::CookieInclusionStatus::ExclusionReason::
              EXCLUDE_SAMESITE_UNSPECIFIED_TREATED_AS_LAX)) {
    exclusion_reasons->push_back(protocol::Audits::CookieExclusionReasonEnum::
                                     ExcludeSameSiteUnspecifiedTreatedAsLax);
  }
  if (status.HasExclusionReason(net::CookieInclusionStatus::ExclusionReason::
                                    EXCLUDE_SAMESITE_NONE_INSECURE)) {
    exclusion_reasons->push_back(protocol::Audits::CookieExclusionReasonEnum::
                                     ExcludeSameSiteNoneInsecure);
  }
  if (status.HasExclusionReason(
          net::CookieInclusionStatus::ExclusionReason::EXCLUDE_SAMESITE_LAX)) {
    exclusion_reasons->push_back(
        protocol::Audits::CookieExclusionReasonEnum::ExcludeSameSiteLax);
  }
  if (status.HasExclusionReason(net::CookieInclusionStatus::ExclusionReason::
                                    EXCLUDE_SAMESITE_STRICT)) {
    exclusion_reasons->push_back(
        protocol::Audits::CookieExclusionReasonEnum::ExcludeSameSiteStrict);
  }
  if (status.HasExclusionReason(net::CookieInclusionStatus::ExclusionReason::
                                    EXCLUDE_DOMAIN_NON_ASCII)) {
    exclusion_reasons->push_back(
        protocol::Audits::CookieExclusionReasonEnum::ExcludeDomainNonASCII);
  }
  if (status.HasExclusionReason(net::CookieInclusionStatus::ExclusionReason::
                                    EXCLUDE_THIRD_PARTY_PHASEOUT)) {
    exclusion_reasons->push_back(
        protocol::Audits::CookieExclusionReasonEnum::ExcludeThirdPartyPhaseout);
  }

  if (base::FeatureList::IsEnabled(net::features::kEnablePortBoundCookies) &&
      status.HasExclusionReason(
          net::CookieInclusionStatus::ExclusionReason::EXCLUDE_PORT_MISMATCH)) {
    exclusion_reasons->push_back(
        protocol::Audits::CookieExclusionReasonEnum::ExcludePortMismatch);
  }

  if (base::FeatureList::IsEnabled(net::features::kEnableSchemeBoundCookies) &&
      status.HasExclusionReason(net::CookieInclusionStatus::ExclusionReason::
                                    EXCLUDE_SCHEME_MISMATCH)) {
    exclusion_reasons->push_back(
        protocol::Audits::CookieExclusionReasonEnum::ExcludeSchemeMismatch);
  }

  return exclusion_reasons;
}

std::unique_ptr<protocol::Array<protocol::String>> BuildWarningReasons(
    net::CookieInclusionStatus status) {
  auto warning_reasons = std::make_unique<protocol::Array<protocol::String>>();
  if (status.HasWarningReason(net::CookieInclusionStatus::WarningReason::
                                  WARN_ATTRIBUTE_VALUE_EXCEEDS_MAX_SIZE)) {
    warning_reasons->push_back(protocol::Audits::CookieWarningReasonEnum::
                                   WarnAttributeValueExceedsMaxSize);
  }
  if (status.HasWarningReason(
          net::CookieInclusionStatus::WarningReason::
              WARN_SAMESITE_UNSPECIFIED_CROSS_SITE_CONTEXT)) {
    warning_reasons->push_back(protocol::Audits::CookieWarningReasonEnum::
                                   WarnSameSiteUnspecifiedCrossSiteContext);
  }
  if (status.HasWarningReason(net::CookieInclusionStatus::WarningReason::
                                  WARN_SAMESITE_NONE_INSECURE)) {
    warning_reasons->push_back(
        protocol::Audits::CookieWarningReasonEnum::WarnSameSiteNoneInsecure);
  }
  if (status.HasWarningReason(net::CookieInclusionStatus::WarningReason::
                                  WARN_SAMESITE_UNSPECIFIED_LAX_ALLOW_UNSAFE)) {
    warning_reasons->push_back(protocol::Audits::CookieWarningReasonEnum::
                                   WarnSameSiteUnspecifiedLaxAllowUnsafe);
  }

  if (status.HasWarningReason(
          net::CookieInclusionStatus::WarningReason::WARN_DOMAIN_NON_ASCII)) {
    warning_reasons->push_back(
        protocol::Audits::CookieWarningReasonEnum::WarnDomainNonASCII);
  }

  if (status.HasWarningReason(net::CookieInclusionStatus::WarningReason::
                                  WARN_THIRD_PARTY_PHASEOUT)) {
    warning_reasons->push_back(
        protocol::Audits::CookieWarningReasonEnum::WarnThirdPartyPhaseout);
  }

  // This warning only affects cookies when the corresponding feature is
  // enabled, therefore we should only create an issue for it then.
  if (base::FeatureList::IsEnabled(
          net::features::kCookieSameSiteConsidersRedirectChain) &&
      status.HasWarningReason(
          net::CookieInclusionStatus::WarningReason::
              WARN_CROSS_SITE_REDIRECT_DOWNGRADE_CHANGES_INCLUSION)) {
    warning_reasons->push_back(
        protocol::Audits::CookieWarningReasonEnum::
            WarnCrossSiteRedirectDowngradeChangesInclusion);
  }

  return warning_reasons;
}

protocol::String BuildCookieOperation(blink::mojom::CookieOperation operation) {
  switch (operation) {
    case blink::mojom::CookieOperation::kReadCookie:
      return protocol::Audits::CookieOperationEnum::ReadCookie;
    case blink::mojom::CookieOperation::kSetCookie:
      return protocol::Audits::CookieOperationEnum::SetCookie;
  }
}

std::unique_ptr<protocol::Audits::InspectorIssue>
BuildCookieDeprecationMetadataIssue(
    const blink::mojom::CookieDeprecationMetadataIssueDetailsPtr&
        issue_details) {
  auto metadata_issue_details =
      protocol::Audits::CookieDeprecationMetadataIssueDetails::Create()
          .SetAllowedSites(std::make_unique<protocol::Array<protocol::String>>(
              issue_details->allowed_sites))
          .SetOptOutPercentage(issue_details->opt_out_percentage)
          .SetIsOptOutTopLevel(issue_details->is_opt_out_top_level)
          .SetOperation(BuildCookieOperation(issue_details->operation))
          .Build();

  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetCookieDeprecationMetadataIssueDetails(
              std::move(metadata_issue_details))
          .Build();

  auto issue = protocol::Audits::InspectorIssue::Create()
                   .SetCode(protocol::Audits::InspectorIssueCodeEnum::
                                CookieDeprecationMetadataIssue)
                   .SetDetails(std::move(protocol_issue_details))
                   .Build();

  return issue;
}

}  // namespace

void ReportCookieIssue(
    RenderFrameHostImpl* render_frame_host_impl,
    const network::mojom::CookieOrLineWithAccessResultPtr& excluded_cookie,
    const GURL& url,
    const net::SiteForCookies& site_for_cookies,
    blink::mojom::CookieOperation operation,
    const std::optional<std::string>& devtools_request_id,
    const std::optional<std::string>& devtools_issue_id) {
  auto exclusion_reasons =
      BuildExclusionReasons(excluded_cookie->access_result.status);
  auto warning_reasons =
      BuildWarningReasons(excluded_cookie->access_result.status);
  if (exclusion_reasons->empty() && warning_reasons->empty()) {
    // If we don't report any reason, there is no point in informing DevTools.
    return;
  }

  std::unique_ptr<protocol::Audits::AffectedRequest> affected_request;
  if (devtools_request_id) {
    // We can report the url here, because if devtools_request_id is set, the
    // url is the url of the request.
    affected_request = protocol::Audits::AffectedRequest::Create()
                           .SetRequestId(*devtools_request_id)
                           .SetUrl(url.spec())
                           .Build();
  }

  auto cookie_issue_details =
      protocol::Audits::CookieIssueDetails::Create()
          .SetCookieExclusionReasons(std::move(exclusion_reasons))
          .SetCookieWarningReasons(std::move(warning_reasons))
          .SetOperation(BuildCookieOperation(operation))
          .SetCookieUrl(url.spec())
          .SetRequest(std::move(affected_request))
          .Build();

  if (excluded_cookie->cookie_or_line->is_cookie()) {
    const auto& cookie = excluded_cookie->cookie_or_line->get_cookie();
    auto affected_cookie = protocol::Audits::AffectedCookie::Create()
                               .SetName(cookie.Name())
                               .SetPath(cookie.Path())
                               .SetDomain(cookie.Domain())
                               .Build();
    cookie_issue_details->SetCookie(std::move(affected_cookie));
  } else {
    CHECK(excluded_cookie->cookie_or_line->is_cookie_string());
    cookie_issue_details->SetRawCookieLine(
        excluded_cookie->cookie_or_line->get_cookie_string());
  }

  if (!site_for_cookies.IsNull()) {
    cookie_issue_details->SetSiteForCookies(
        site_for_cookies.RepresentativeUrl().spec());
  }

  auto details = protocol::Audits::InspectorIssueDetails::Create()
                     .SetCookieIssueDetails(std::move(cookie_issue_details))
                     .Build();

  auto issue =
      protocol::Audits::InspectorIssue::Create()
          .SetCode(protocol::Audits::InspectorIssueCodeEnum::CookieIssue)
          .SetDetails(std::move(details))
          .Build();
  if (devtools_issue_id.has_value()) {
    issue->SetIssueId(devtools_issue_id.value());
  }

  ReportBrowserInitiatedIssue(render_frame_host_impl, std::move(issue));
}

namespace {

const protocol::Audits::InspectorIssue& AddIssueToIssueStorage(
    RenderFrameHost* rfh,
    std::unique_ptr<protocol::Audits::InspectorIssue> issue) {
  // We only utilize a central storage on the page. Each issue is still
  // associated with the originating |RenderFrameHost| though.
  DevToolsIssueStorage* issue_storage =
      DevToolsIssueStorage::GetOrCreateForPage(
          rfh->GetOutermostMainFrame()->GetPage());

  return issue_storage->AddInspectorIssue(rfh, std::move(issue));
}

}  // namespace

namespace {

protocol::Audits::GenericIssueErrorType GenericIssueErrorTypeToProtocol(
    blink::mojom::GenericIssueErrorType error_type) {
  switch (error_type) {
    case blink::mojom::GenericIssueErrorType::kFormLabelForNameError:
      return protocol::Audits::GenericIssueErrorTypeEnum::FormLabelForNameError;
    case blink::mojom::GenericIssueErrorType::kFormDuplicateIdForInputError:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormDuplicateIdForInputError;
    case blink::mojom::GenericIssueErrorType::kFormInputWithNoLabelError:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormInputWithNoLabelError;
    case blink::mojom::GenericIssueErrorType::
        kFormAutocompleteAttributeEmptyError:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormAutocompleteAttributeEmptyError;
    case blink::mojom::GenericIssueErrorType::
        kFormEmptyIdAndNameAttributesForInputError:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormEmptyIdAndNameAttributesForInputError;
    case blink::mojom::GenericIssueErrorType::
        kFormAriaLabelledByToNonExistingIdError:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormAriaLabelledByToNonExistingIdError;
    case blink::mojom::GenericIssueErrorType::
        kFormInputAssignedAutocompleteValueToIdOrNameAttributeError:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormInputAssignedAutocompleteValueToIdOrNameAttributeError;
    case blink::mojom::GenericIssueErrorType::
        kFormLabelHasNeitherForNorNestedInputError:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormLabelHasNeitherForNorNestedInputError;
    case blink::mojom::GenericIssueErrorType::
        kFormLabelForMatchesNonExistingIdError:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormLabelForMatchesNonExistingIdError;
    case blink::mojom::GenericIssueErrorType::
        kFormInputHasWrongButWellIntendedAutocompleteValueError:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormInputHasWrongButWellIntendedAutocompleteValueError;
    case blink::mojom::GenericIssueErrorType::kResponseWasBlockedByORB:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          ResponseWasBlockedByORB;
    case blink::mojom::GenericIssueErrorType::kNavigationEntryMarkedSkippable:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          NavigationEntryMarkedSkippable;
    case blink::mojom::GenericIssueErrorType::kBackUINavigationWouldSkipAd:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          BackUINavigationWouldSkipAd;
    case blink::mojom::GenericIssueErrorType::
        kAdScriptMainFrameNavigationWithoutUserGesture:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          AdScriptMainFrameNavigationWithoutUserGesture;
    case blink::mojom::GenericIssueErrorType::
        kAutofillAndManualTextPolicyControlledFeaturesInfo:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          AutofillAndManualTextPolicyControlledFeaturesInfo;
    case blink::mojom::GenericIssueErrorType::
        kAutofillPolicyControlledFeatureInfo:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          AutofillPolicyControlledFeatureInfo;
    case blink::mojom::GenericIssueErrorType::
        kManualTextPolicyControlledFeatureInfo:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          ManualTextPolicyControlledFeatureInfo;
    case blink::mojom::GenericIssueErrorType::
        kFormModelContextParameterMissingTitleAndDescription:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormModelContextParameterMissingTitleAndDescription;
    case blink::mojom::GenericIssueErrorType::kFormModelContextMissingToolName:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormModelContextMissingToolName;
    case blink::mojom::GenericIssueErrorType::
        kFormModelContextMissingToolDescription:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormModelContextMissingToolDescription;
    case blink::mojom::GenericIssueErrorType::
        kFormModelContextRequiredParameterMissingName:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormModelContextRequiredParameterMissingName;
    case blink::mojom::GenericIssueErrorType::
        kFormModelContextParameterMissingName:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          FormModelContextParameterMissingName;
    case blink::mojom::GenericIssueErrorType::
        kGeolocationPromptWithoutUserGesture:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          GeolocationPromptWithoutUserGesture;
    case blink::mojom::GenericIssueErrorType::kInterestForOnPopoverInvoker:
      return protocol::Audits::GenericIssueErrorTypeEnum::
          InterestForOnPopoverInvoker;
  }
}

std::unique_ptr<protocol::Audits::InspectorIssue> BuildGenericIssue(
    const blink::mojom::GenericIssueDetailsPtr& issue_details) {
  auto generic_issue_details =
      protocol::Audits::GenericIssueDetails::Create()
          .SetErrorType(
              GenericIssueErrorTypeToProtocol(issue_details->error_type))
          .Build();
  if (issue_details->frame_id) {
    generic_issue_details->SetFrameId(*issue_details->frame_id);
  }
  if (issue_details->violating_node_id) {
    generic_issue_details->SetViolatingNodeId(issue_details->violating_node_id);
  }
  if (issue_details->violating_node_attribute) {
    generic_issue_details->SetViolatingNodeAttribute(
        *issue_details->violating_node_attribute);
  }
  if (issue_details->source_code_location) {
    auto source_code_location =
        protocol::Audits::SourceCodeLocation::Create()
            .SetUrl(issue_details->source_code_location->url.value_or(""))
            .SetLineNumber(issue_details->source_code_location->line)
            .SetColumnNumber(issue_details->source_code_location->column)
            .Build();
    if (issue_details->source_code_location->script_id) {
      source_code_location->SetScriptId(
          *issue_details->source_code_location->script_id);
    }
    generic_issue_details->SetSourceCodeLocation(
        std::move(source_code_location));
  }
  auto protocol_issue_details =
      protocol::Audits::InspectorIssueDetails::Create()
          .SetGenericIssueDetails(std::move(generic_issue_details))
          .Build();
  return protocol::Audits::InspectorIssue::Create()
      .SetCode(protocol::Audits::InspectorIssueCodeEnum::GenericIssue)
      .SetDetails(std::move(protocol_issue_details))
      .Build();
}

}  // namespace

void ReportBrowserInitiatedIssue(
    RenderFrameHostImpl* frame,
    std::unique_ptr<protocol::Audits::InspectorIssue> issue) {
  FrameTreeNode* ftn = frame->frame_tree_node();
  if (!ftn) {
    return;
  }

  const auto& issue_ptr = AddIssueToIssueStorage(frame, std::move(issue));
  DispatchToAgents(ftn, &protocol::AuditsHandler::OnIssueAdded, issue_ptr);
}

void BuildAndReportBrowserInitiatedIssue(
    RenderFrameHostImpl* frame,
    blink::mojom::InspectorIssueInfoPtr info) {
  std::unique_ptr<protocol::Audits::InspectorIssue> issue;
  if (info->code == blink::mojom::InspectorIssueCode::kHeavyAdIssue) {
    issue = BuildHeavyAdIssue(info->details->heavy_ad_issue_details);
  } else if (info->code ==
             blink::mojom::InspectorIssueCode::kFederatedAuthRequestIssue) {
    issue = BuildFederatedAuthRequestIssue(
        info->details->federated_request_details);
  } else if (info->code ==
             blink::mojom::InspectorIssueCode::kDeprecationIssue) {
    issue = BuildDeprecationIssue(info->details->deprecation_issue_details);
  } else if (info->code ==
             blink::mojom::InspectorIssueCode::kBounceTrackingIssue) {
    issue =
        BuildBounceTrackingIssue(info->details->bounce_tracking_issue_details);
  } else if (info->code ==
             blink::mojom::InspectorIssueCode::kPartitioningBlobURLIssue) {
    issue = BuildPartitioningBlobURLIssue(
        info->details->partitioning_blob_url_issue_details);
  } else if (info->code == blink::mojom::InspectorIssueCode::
                               kCookieDeprecationMetadataIssue) {
    issue = BuildCookieDeprecationMetadataIssue(
        info->details->cookie_deprecation_metadata_issue_details);
  } else if (info->code == blink::mojom::InspectorIssueCode::
                               kFederatedAuthUserInfoRequestIssue) {
    issue = BuildFederatedAuthUserInfoRequestIssue(
        info->details->federated_auth_user_info_request_details);
  } else if (info->code ==
             blink::mojom::InspectorIssueCode::kEmailVerificationRequestIssue) {
    issue = BuildEmailVerificationRequestIssue(
        info->details->email_verification_request_details);
  } else if (info->code == blink::mojom::InspectorIssueCode::kWebInstallIssue) {
    issue = BuildWebInstallIssue(info->details->web_install_issue_details);
  } else if (info->code ==
             blink::mojom::InspectorIssueCode::kWebMCPToolRejectionIssue) {
    issue = BuildWebMCPToolRejectionIssue(
        frame, info->details->web_mcp_tool_rejection_issue_details);
  } else if (info->code == blink::mojom::InspectorIssueCode::kGenericIssue) {
    issue = BuildGenericIssue(info->details->generic_issue_details);
  } else {
    NOTREACHED() << "Unsupported type of browser-initiated issue";
  }
  ReportBrowserInitiatedIssue(frame, std::move(issue));
}

void OnWebTransportHandshakeFailed(
    RenderFrameHostImpl* frame,
    const GURL& url,
    const std::optional<net::WebTransportError>& error) {
  FrameTreeNode* ftn = frame->frame_tree_node();
  if (!ftn) {
    return;
  }
  std::string text = base::StringPrintf(
      "Failed to establish a connection to %s", url.spec().c_str());
  if (error) {
    text += ": ";
    text += net::WebTransportErrorToString(*error);
  }
  text += ".";
  auto entry =
      protocol::Log::LogEntry::Create()
          .SetSource(protocol::Log::LogEntry::SourceEnum::Network)
          .SetLevel(protocol::Log::LogEntry::LevelEnum::Error)
          .SetText(text)
          .SetTimestamp(base::Time::Now().InMillisecondsFSinceUnixEpoch())
          .Build();
  DispatchToAgents(ftn, &protocol::LogHandler::EntryAdded, entry.get());
}

void OnServiceWorkerMainScriptFetchingFailed(
    const GlobalRenderFrameHostId& requesting_frame_id,
    const ServiceWorkerContextWrapper* context_wrapper,
    int64_t version_id,
    const std::string& error,
    const network::URLLoaderCompletionStatus& status,
    const network::mojom::URLResponseHead* response_head,
    const GURL& url) {
  CHECK(!error.empty(), base::NotFatalUntil::M159);
  CHECK_NE(net::OK, status.error_code, base::NotFatalUntil::M159);

  // If we have a requesting_frame_id, we should have a frame and a frame tree
  // node. However since the lifetime of these objects can be complex, we check
  // at each step that we indeed can go reach all the way to the FrameTreeNode.
  if (!requesting_frame_id) {
    return;
  }

  RenderFrameHostImpl* requesting_frame =
      RenderFrameHostImpl::FromID(requesting_frame_id);
  if (!requesting_frame) {
    return;
  }

  FrameTreeNode* ftn = requesting_frame->frame_tree_node();
  if (!ftn) {
    return;
  }

  auto entry =
      protocol::Log::LogEntry::Create()
          .SetSource(protocol::Log::LogEntry::SourceEnum::Network)
          .SetLevel(protocol::Log::LogEntry::LevelEnum::Error)
          .SetText(error)
          .SetTimestamp(base::Time::Now().InMillisecondsFSinceUnixEpoch())
          .Build();
  DispatchToAgents(ftn, &protocol::LogHandler::EntryAdded, entry.get());

  ServiceWorkerDevToolsAgentHost* agent_host =
      ServiceWorkerDevToolsManager::GetInstance()
          ->GetDevToolsAgentHostForNewInstallingWorker(context_wrapper,
                                                       version_id);

  if (response_head) {
    CHECK(agent_host, base::NotFatalUntil::M159);
    network::mojom::URLResponseHeadDevToolsInfoPtr head_info =
        network::ExtractDevToolsInfo(*response_head);
    auto worker_token = agent_host->devtools_worker_token().ToString();
    for (auto* network_handler :
         protocol::NetworkHandler::ForAgentHost(agent_host)) {
      network_handler->ResponseReceived(
          worker_token, worker_token, url,
          protocol::Network::ResourceTypeEnum::Other, *head_info,
          requesting_frame->devtools_frame_token().ToString());
      network_handler->frontend()->LoadingFinished(
          worker_token,
          status.completion_time.ToInternalValue() /
              static_cast<double>(base::Time::kMicrosecondsPerSecond),
          status.encoded_data_length.InBytes(),
          status.encoded_body_length.InBytesF());
    }
  } else if (agent_host) {
    for (auto* network_handler :
         protocol::NetworkHandler::ForAgentHost(agent_host)) {
      network_handler->LoadingComplete(
          agent_host->devtools_worker_token().ToString(),
          protocol::Network::ResourceTypeEnum::Other, status);
    }
  }
}

namespace {

// Only assign request id if there's an enabled agent host.
void MaybeAssignResourceRequestId(DevToolsAgentHostImpl* host,
                                  const std::string& id,
                                  network::ResourceRequest& request) {
  CHECK(!request.devtools_request_id.has_value(), base::NotFatalUntil::M159);
  for (auto* network_handler : protocol::NetworkHandler::ForAgentHost(host)) {
    if (network_handler->enabled()) {
      request.devtools_request_id = id;
      return;
    }
  }
}

}  // namespace

void MaybeAssignResourceRequestId(FrameTreeNode* ftn,
                                  const std::string& id,
                                  network::ResourceRequest& request) {
  if (auto* host = RenderFrameDevToolsAgentHost::GetFor(ftn)) {
    MaybeAssignResourceRequestId(host, id, request);
  }
}

void MaybeAssignResourceRequestId(FrameTreeNodeId frame_tree_node_id,
                                  const std::string& id,
                                  network::ResourceRequest& request) {
  auto* frame_tree_node = FrameTreeNode::GloballyFindByID(frame_tree_node_id);
  if (frame_tree_node) {
    MaybeAssignResourceRequestId(frame_tree_node, id, request);
  }
}

void OnServiceWorkerMainScriptRequestWillBeSent(
    const GlobalRenderFrameHostId& requesting_frame_id,
    const ServiceWorkerContextWrapper* context_wrapper,
    int64_t version_id,
    network::ResourceRequest& request) {
  ServiceWorkerDevToolsAgentHost* agent_host =
      ServiceWorkerDevToolsManager::GetInstance()
          ->GetDevToolsAgentHostForNewInstallingWorker(context_wrapper,
                                                       version_id);
  CHECK(agent_host);
  request.throttling_profile_id = agent_host->devtools_worker_token();

  // Currently, `requesting_frame_id` is invalid when payment apps and
  // extensions register a service worker. See the callers of
  // ServiceWorkerContextWrapper::RegisterServiceWorker().
  if (!requesting_frame_id) {
    return;
  }

  RenderFrameHostImpl* requesting_frame =
      RenderFrameHostImpl::FromID(requesting_frame_id);
  if (!requesting_frame) {
    return;
  }

  auto timestamp = base::TimeTicks::Now();
  network::mojom::URLRequestDevToolsInfoPtr request_info =
      network::ExtractDevToolsInfo(request);

  const std::string request_id = agent_host->devtools_worker_token().ToString();
  MaybeAssignResourceRequestId(agent_host, request_id, request);
  for (auto* network_handler :
       protocol::NetworkHandler::ForAgentHost(agent_host)) {
    network_handler->RequestSent(request_id,
                                 /*loader_id=*/"", request.headers,
                                 *request_info,
                                 protocol::Network::Initiator::TypeEnum::Other,
                                 requesting_frame->GetLastCommittedURL(),
                                 /*initiator_devtools_request_id=*/"",
                                 /*frame_token=*/std::nullopt, timestamp);
  }
}

void OnServiceWorkerMainScriptResponseReceived(
    const ServiceWorkerContextWrapper* context_wrapper,
    int64_t version_id,
    const GURL& url,
    const network::mojom::URLResponseHead& response_head) {
  if (!base::FeatureList::IsEnabled(
          network::features::kDevToolsNetworkEventsInBrowser) ||
      DevToolsSession::GetRootSessionCount() == 0) {
    return;
  }
  ServiceWorkerDevToolsAgentHost* agent_host =
      ServiceWorkerDevToolsManager::GetInstance()
          ->GetDevToolsAgentHostForNewInstallingWorker(context_wrapper,
                                                       version_id);
  if (!agent_host) {
    return;
  }
  protocol::NetworkHandler::RecordWorkerMainScriptResponse(
      agent_host->devtools_worker_token(), url, response_head);
}

void OnServiceWorkerUpdatedScriptResponseReceived(
    ChildProcessId process_id,
    const std::string& devtools_request_id,
    const GURL& url,
    const network::mojom::URLResponseHead& response_head) {
  protocol::NetworkHandler::RecordResponseHead(process_id, devtools_request_id,
                                               url, response_head);
}

void OnWorkerMainScriptLoadingFailed(
    const GURL& url,
    const base::UnguessableToken& worker_token,
    FrameTreeNode* ftn,
    RenderFrameHostImpl* ancestor_rfh,
    const network::URLLoaderCompletionStatus& status) {
  CHECK(ftn, base::NotFatalUntil::M159);

  std::string id = worker_token.ToString();

  if (status.blocked_by_response_reason) {
    ReportBlockedByResponseIssue(url, id, ftn, ancestor_rfh, status);
  }

  DispatchToAgents(ftn, &protocol::NetworkHandler::LoadingComplete, id,
                   protocol::Network::ResourceTypeEnum::Other, status);
}

void OnWorkerMainScriptRequestWillBeSent(
    RenderFrameHostImpl& ancestor_frame_host,
    DedicatedWorkerHost* creator_worker,
    const base::UnguessableToken& worker_token,
    network::ResourceRequest& request) {
  FrameTreeNode* ftn = ancestor_frame_host.frame_tree_node();

  auto timestamp = base::TimeTicks::Now();

  DevToolsAgentHostImpl* effective_host =
      creator_worker ? DedicatedWorkerDevToolsAgentHost::GetFor(creator_worker)
                     : RenderFrameDevToolsAgentHost::GetFor(ftn);

  if (!effective_host) {
    return;
  }

  network::mojom::URLRequestDevToolsInfoPtr request_info =
      network::ExtractDevToolsInfo(request);

  MaybeAssignResourceRequestId(effective_host, worker_token.ToString(),
                               request);

  // Note: we apply overrides from the owner frame to match the behavior in the
  // renderer.
  bool disable_cache = false;
  ApplyNetworkRequestOverrides(effective_host, request.url, &request.headers,
                               &disable_cache, nullptr,
                               &request.skip_service_worker, nullptr);
  if (disable_cache) {
    request.load_flags &=
        ~(net::LOAD_VALIDATE_CACHE | net::LOAD_SKIP_CACHE_VALIDATION |
          net::LOAD_ONLY_FROM_CACHE | net::LOAD_DISABLE_CACHE);
    request.load_flags |= net::LOAD_BYPASS_CACHE;
  }

  DispatchToAgents(effective_host, &protocol::NetworkHandler::RequestSent,
                   worker_token.ToString(),
                   /*loader_id=*/"", request.headers, *request_info,
                   protocol::Network::Initiator::TypeEnum::Other,
                   ftn->current_url(),
                   /*initiator_devtools_request_id*/ "",
                   ancestor_frame_host.devtools_frame_token(), timestamp);
}

void OnWorkerMainScriptResponseReceived(
    const base::UnguessableToken& worker_token,
    const GURL& initial_request_url,
    const GURL& final_response_url,
    const blink::mojom::WorkerMainScriptLoadParams& load_params) {
  if (!base::FeatureList::IsEnabled(
          network::features::kDevToolsNetworkEventsInBrowser) ||
      DevToolsSession::GetRootSessionCount() == 0) {
    return;
  }
  const size_t redirect_count =
      std::min(load_params.redirect_infos.size(),
               load_params.redirect_response_heads.size());
  for (size_t i = 0; i < redirect_count; ++i) {
    if (!load_params.redirect_response_heads[i]) {
      continue;
    }
    const GURL& hop_url = i == 0 ? initial_request_url
                                 : load_params.redirect_infos[i - 1].new_url;
    protocol::NetworkHandler::RecordWorkerMainScriptResponse(
        worker_token, hop_url, *load_params.redirect_response_heads[i]);
  }
  if (load_params.response_head) {
    protocol::NetworkHandler::RecordWorkerMainScriptResponse(
        worker_token, final_response_url, *load_params.response_head);
  }
}

void ApplyNetworkContextParamsOverrides(
    BrowserContext* browser_context,
    network::mojom::NetworkContextParams* context_params) {
  for (auto* agent_host : BrowserDevToolsAgentHost::Instances()) {
    for (auto* target_handler :
         protocol::TargetHandler::ForAgentHost(agent_host)) {
      target_handler->ApplyNetworkContextParamsOverrides(browser_context,
                                                         context_params);
    }
  }
}

void UpdateDeviceRequestPrompt(RenderFrameHost* render_frame_host,
                               DevtoolsDeviceRequestPromptInfo* prompt_info) {
  FrameTreeNode* ftn = FrameTreeNode::From(render_frame_host);
  if (!ftn) {
    return;
  }
  DispatchToAgents(ftn,
                   &protocol::DeviceAccessHandler::UpdateDeviceRequestPrompt,
                   prompt_info);
}

void CleanUpDeviceRequestPrompt(RenderFrameHost* render_frame_host,
                                DevtoolsDeviceRequestPromptInfo* prompt_info) {
  FrameTreeNode* ftn = FrameTreeNode::From(render_frame_host);
  if (!ftn) {
    return;
  }
  DispatchToAgents(ftn,
                   &protocol::DeviceAccessHandler::CleanUpDeviceRequestPrompt,
                   prompt_info);
}

namespace {

std::vector<protocol::PageHandler*> FindFileChooserInterceptingHandlers(
    RenderFrameHost& render_frame_host) {
  auto& rfh_impl = static_cast<RenderFrameHostImpl&>(render_frame_host);
  FrameTreeNode* ftn = rfh_impl.frame_tree_node();
  if (!ftn) {
    return {};
  }
  DevToolsAgentHostImpl* agent_host = RenderFrameDevToolsAgentHost::GetFor(ftn);
  if (!agent_host) {
    return {};
  }
  std::vector<protocol::PageHandler*> handlers;
  for (auto* handler : protocol::PageHandler::ForAgentHost(agent_host)) {
    if (handler->IsInterceptingFileChooserInBrowser()) {
      handlers.push_back(handler);
    }
  }
  return handlers;
}

}  // namespace

std::optional<base::OnceClosure> MaybeInterceptFileChooser(
    RenderFrameHost& render_frame_host,
    ui::SelectFileDialog::Type type,
    base::OnceCallback<void(std::optional<std::vector<base::FilePath>>)>
        callback) {
  std::vector<protocol::PageHandler*> handlers =
      FindFileChooserInterceptingHandlers(render_frame_host);
  if (handlers.empty()) {
    return std::nullopt;
  }
  return protocol::PageHandler::InterceptFileChooser(
      handlers, static_cast<RenderFrameHostImpl*>(&render_frame_host), type,
      std::move(callback));
}

std::optional<base::OnceClosure> MaybeInterceptFileChooser(
    RenderFrameHost& render_frame_host,
    const blink::mojom::FileChooserParams& params,
    scoped_refptr<FileSelectListener> listener) {
  std::vector<protocol::PageHandler*> handlers =
      FindFileChooserInterceptingHandlers(render_frame_host);
  if (handlers.empty()) {
    return std::nullopt;
  }
  return protocol::PageHandler::InterceptFileChooser(
      handlers, static_cast<RenderFrameHostImpl*>(&render_frame_host),
      protocol::ToSelectFileDialogType(params.mode),
      base::BindOnce(&protocol::OnDevToolsFileChooserResultForListener,
                     std::move(listener), params.mode));
}

bool HasJavaScriptDialogHandlers(WebContents* web_contents) {
  return protocol::DevToolsJavaScriptDialogManager::HasEnabledPageHandlers(
      web_contents);
}

void DidRunJavaScriptDialog(
    WebContents* web_contents,
    const GURL& url,
    const base::UnguessableToken& frame_id,
    const std::u16string& message,
    const std::u16string& default_prompt,
    JavaScriptDialogType dialog_type,
    bool has_non_devtools_handlers,
    JavaScriptDialogManager::DialogClosedCallback callback) {
  protocol::DevToolsJavaScriptDialogManager::GetOrCreateForWebContents(
      web_contents)
      ->DidRunJavaScriptDialog(url, frame_id, message, default_prompt,
                               dialog_type, has_non_devtools_handlers,
                               std::move(callback));
}

void DidRunBeforeUnloadConfirm(
    WebContents* web_contents,
    const GURL& url,
    const base::UnguessableToken& frame_id,
    bool has_non_devtools_handlers,
    JavaScriptDialogManager::DialogClosedCallback callback) {
  protocol::DevToolsJavaScriptDialogManager::GetOrCreateForWebContents(
      web_contents)
      ->DidRunBeforeUnloadConfirm(url, frame_id, has_non_devtools_handlers,
                                  std::move(callback));
}

void CancelPendingJavaScriptDialog(WebContents* web_contents) {
  if (auto* manager =
          protocol::DevToolsJavaScriptDialogManager::FromWebContents(
              web_contents)) {
    manager->CancelPendingDialog();
  }
}

void DidCloseJavaScriptDialog(WebContents* web_contents,
                              const base::UnguessableToken& frame_id,
                              bool success,
                              const std::u16string& user_input) {
  protocol::DevToolsJavaScriptDialogManager::DidCloseJavaScriptDialog(
      web_contents, frame_id, success, user_input);
}

void WillSendFedCmRequest(RenderFrameHost& render_frame_host,
                          bool* intercept,
                          bool* disable_delay) {
  FrameTreeNode* ftn = FrameTreeNode::From(&render_frame_host);
  if (!ftn) {
    return;
  }
  DispatchToAgents(ftn, &protocol::FedCmHandler::WillSendRequest, intercept,
                   disable_delay);
}

void WillShowFedCmDialog(RenderFrameHost& render_frame_host, bool* intercept) {
  FrameTreeNode* ftn = FrameTreeNode::From(&render_frame_host);
  if (!ftn) {
    return;
  }
  DispatchToAgents(ftn, &protocol::FedCmHandler::WillShowDialog, intercept);
}

void DidShowFedCmDialog(RenderFrameHost& render_frame_host) {
  FrameTreeNode* ftn = FrameTreeNode::From(&render_frame_host);
  if (!ftn) {
    return;
  }
  DispatchToAgents(ftn, &protocol::FedCmHandler::DidShowDialog);
}

void DidCloseFedCmDialog(RenderFrameHost& render_frame_host) {
  FrameTreeNode* ftn = FrameTreeNode::From(&render_frame_host);
  if (!ftn) {
    return;
  }
  DispatchToAgents(ftn, &protocol::FedCmHandler::DidCloseDialog);
}

void WillSendWebIdNetworkRequest(
    FrameTreeNodeId frame_tree_node_id,
    const network::ResourceRequest& request,
    const std::optional<std::string>& request_body) {
  FrameTreeNode* ftn = FrameTreeNode::GloballyFindByID(frame_tree_node_id);
  if (!ftn) {
    return;
  }

  // Get the DevTools navigation token from the current frame host
  const base::UnguessableToken& loader_id =
      ftn->current_frame_host()->GetDevToolsNavigationToken();

  std::optional<base::UnguessableToken> frame_token =
      ftn->current_frame_host()->devtools_frame_token();

  GURL initiator_url;
  if (request.request_initiator.has_value()) {
    initiator_url = request.request_initiator->GetURL();
  }

  DispatchToAgents(ftn, &protocol::NetworkHandler::WebIdRequestWillBeSent,
                   request.devtools_request_id.value(), loader_id.ToString(),
                   request, request_body, initiator_url,
                   WebIdDestinationToInitiatorType(request.destination),
                   WebIdDestinationToResourceType(request.destination),
                   frame_token, base::TimeTicks::Now());
}

void DidReceiveWebIdNetworkResponse(
    FrameTreeNodeId frame_tree_node_id,
    const std::string& devtools_request_id,
    network::mojom::RequestDestination destination,
    const GURL& url,
    const network::mojom::URLResponseHead* response_head,
    const std::string& response_body,
    const network::URLLoaderCompletionStatus& status) {
  FrameTreeNode* ftn = FrameTreeNode::GloballyFindByID(frame_tree_node_id);
  if (!ftn) {
    return;
  }

  // Get the DevTools navigation token from the current frame host
  const base::UnguessableToken& loader_id =
      ftn->current_frame_host()->GetDevToolsNavigationToken();

  const char* resource_type = WebIdDestinationToResourceType(destination);

  if (response_head) {
    network::mojom::URLResponseHeadDevToolsInfoPtr head_info =
        network::ExtractDevToolsInfo(*response_head);

    std::optional<base::UnguessableToken> frame_token =
        ftn->current_frame_host()->devtools_frame_token();

    DispatchToAgents(ftn, &protocol::NetworkHandler::ResponseReceived,
                     devtools_request_id, loader_id.ToString(), url,
                     resource_type, *head_info, frame_token.value().ToString());
  }

  if (status.error_code == net::OK) {
    DispatchToAgents(ftn, &protocol::NetworkHandler::BodyDataReceived,
                     devtools_request_id, response_body,
                     /*is_base64_encoded=*/false);
  }

  DispatchToAgents(ftn, &protocol::NetworkHandler::LoadingComplete,
                   devtools_request_id, resource_type, status);
}

void OnFencedFrameReportRequestSent(
    FrameTreeNodeId initiator_frame_tree_node_id,
    const std::string& devtools_request_id,
    network::ResourceRequest& request,
    const std::string& event_data) {
  DispatchToAgents(initiator_frame_tree_node_id,
                   &protocol::NetworkHandler::FencedFrameReportRequestSent,
                   /*request_id=*/devtools_request_id, request, event_data,
                   base::TimeTicks::Now());
}

void OnFencedFrameReportResponseReceived(
    FrameTreeNodeId initiator_frame_tree_node_id,
    const std::string& devtools_request_id,
    const GURL& final_url,
    scoped_refptr<net::HttpResponseHeaders> headers) {
  network::mojom::URLResponseHeadDevToolsInfoPtr response_info =
      network::mojom::URLResponseHeadDevToolsInfo::New();
  response_info->headers = headers;

  DispatchToAgents(initiator_frame_tree_node_id,
                   &protocol::NetworkHandler::ResponseReceived,
                   /*request_id=*/devtools_request_id,
                   /*loader_id=*/devtools_request_id, final_url,
                   protocol::Network::ResourceTypeEnum::Other, *response_info,
                   /*frame_id=*/std::nullopt);

  DispatchToAgents(initiator_frame_tree_node_id,
                   &protocol::NetworkHandler::LoadingComplete,
                   /*request_id=*/devtools_request_id,
                   protocol::Network::Initiator::TypeEnum::Other,
                   network::URLLoaderCompletionStatus(net::OK));
}

void DidChangeFrameLoadingState(FrameTreeNode& ftn) {
  DispatchToAgents(&ftn, &protocol::PageHandler::DidChangeFrameLoadingState,
                   ftn);
}

void DidStartNavigating(FrameTreeNode& ftn,
                        const GURL& url,
                        const base::UnguessableToken& loader_id,
                        const blink::mojom::NavigationType& navigation_type) {
  DispatchToAgents(&ftn, &protocol::PageHandler::DidStartNavigating, ftn, url,
                   loader_id, navigation_type);
}

base::UnguessableToken GetDevToolsFrameToken(RenderFrameHostImpl& rfh) {
  RenderFrameHostImpl* local_root = &rfh;
  while (!local_root->is_local_root()) {
    local_root = local_root->GetParent();
    CHECK(local_root);
  }
  return local_root->GetDevToolsFrameToken();
}

}  // namespace devtools_instrumentation

}  // namespace content
