// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_PROTOCOL_NETWORK_EVENT_BUILDERS_H_
#define CONTENT_BROWSER_DEVTOOLS_PROTOCOL_NETWORK_EVENT_BUILDERS_H_

#include <memory>
#include <optional>
#include <string>

#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "content/browser/devtools/protocol/network.h"
#include "content/browser/devtools/protocol/protocol.h"
#include "net/base/request_priority.h"
#include "net/cert/cert_status_flags.h"
#include "net/http/alternate_protocol_usage.h"
#include "net/url_request/referrer_policy.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "services/network/public/mojom/service_worker_router_info.mojom-forward.h"
#include "services/network/public/mojom/trust_tokens.mojom-forward.h"
#include "services/network/public/mojom/trust_tokens.mojom-shared.h"
#include "third_party/blink/public/mojom/devtools/devtools_network_event.mojom-forward.h"

class GURL;

namespace net {
class SSLInfo;
}  // namespace net

namespace network {
struct URLLoaderCompletionStatus;
}  // namespace network

// Functions that build the values and the objects of the CDP Network
// events. NetworkHandler uses them.

namespace content::protocol {

// Builders for data that the browser process or the network service
// supplies.

String resourcePriority(net::RequestPriority priority);

String referrerPolicy(network::mojom::ReferrerPolicy referrer_policy);

String referrerPolicy(net::ReferrerPolicy referrer_policy);

String securityState(const GURL& url, const net::CertStatus& cert_status);

double timeDelta(base::TimeTicks time,
                 base::TimeTicks start,
                 double invalid_value = -1);

std::unique_ptr<protocol::Network::SecurityDetails> BuildSecurityDetails(
    const net::SSLInfo& ssl_info);

String BuildServiceWorkerResponseSource(
    network::mojom::FetchResponseSource source);

std::unique_ptr<protocol::Network::ServiceWorkerRouterInfo>
BuildServiceWorkerRouterInfo(
    const network::mojom::ServiceWorkerRouterInfo& info);

String AlternateProtocolUsageToString(
    net::AlternateProtocolUsage alternate_protocol_usage);

std::optional<String> GetBlockedReasonFor(
    const network::URLLoaderCompletionStatus& status);

String GetTrustTokenOperationType(
    network::mojom::TrustTokenOperationType operation);

std::unique_ptr<protocol::Network::TrustTokenParams> BuildTrustTokenParams(
    const network::mojom::TrustTokenParams& params);

// Builders for the reports of a renderer
// (blink.mojom.DevToolsNetworkEvent). A renderer is not trusted. See
// devtools_network_event.mojom for the trust model.

// Mojo does not check that a `std::string` is UTF-8, and the CBOR encoder
// writes the bytes of a string as they are. This function makes a string from
// a renderer valid UTF-8 before it goes into a CDP event. It reads a string
// that is not UTF-8 as Latin-1.
std::string SanitizeRendererString(const std::string& value);

std::optional<std::string> SanitizeRendererString(
    const std::optional<std::string>& value);

// Builds the same `errorText` that blink::ResourceError::LocalizedDescription
// makes for `status`.
std::string BuildErrorTextLikeBlink(
    const network::URLLoaderCompletionStatus& status);

// Returns the `blockedReason` of `status`, as BuildBlockedReason() in
// inspector_network_agent.cc does. The codes in `status` come from a renderer,
// so each value is possible.
std::optional<String> GetBlockedReasonForRendererReport(
    const network::URLLoaderCompletionStatus& status);

// Returns the CDP id for a token of a renderer report: the string form of the
// token. Returns null for a null token.
std::optional<std::string> BuildIdFromRenderer(
    const std::optional<base::UnguessableToken>& token);

// Returns the CDP Network.ResourceType for `type`.
String BuildResourceTypeFromRenderer(
    blink::mojom::DevToolsRendererResourceType type);

// Returns the CDP Network.RenderBlockingBehavior for `behavior`, or null for
// a null `behavior`.
std::optional<String> BuildRenderBlockingBehaviorFromRenderer(
    std::optional<blink::mojom::DevToolsRendererRenderBlockingBehavior>
        behavior);

// Builds the CDP initiator from a renderer report. The stack of the
// initiator is CBOR bytes. The initiator has no stack when the bytes are not
// the CBOR of a Runtime.StackTrace, or when a string in them is not UTF-8.
std::unique_ptr<Network::Initiator> BuildInitiatorFromRenderer(
    const blink::mojom::DevToolsRendererInitiator& initiator);

// Builds a CDP request from a renderer report.
std::unique_ptr<Network::Request> BuildRequestFromRenderer(
    const blink::mojom::DevToolsRendererRequest& request);

// Builds a CDP response from a renderer report. The report has no connection
// and no security data, so the response has none: securityDetails,
// remoteIPAddress, remotePort and alternateProtocolUsage are absent,
// connectionReused is false, connectionId is 0, and the securityState of a
// cryptographic URL is `unknown`. The other fields are the same as the
// result of BuildObjectForResourceResponse() in inspector_network_agent.cc.
std::unique_ptr<Network::Response> BuildResponseFromRenderer(
    const blink::mojom::DevToolsRendererResponse& response);

}  // namespace content::protocol

#endif  // CONTENT_BROWSER_DEVTOOLS_PROTOCOL_NETWORK_EVENT_BUILDERS_H_
