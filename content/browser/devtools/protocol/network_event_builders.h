// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_PROTOCOL_NETWORK_EVENT_BUILDERS_H_
#define CONTENT_BROWSER_DEVTOOLS_PROTOCOL_NETWORK_EVENT_BUILDERS_H_

#include <memory>
#include <optional>

#include "base/time/time.h"
#include "content/browser/devtools/protocol/network.h"
#include "content/browser/devtools/protocol/protocol.h"
#include "net/base/request_priority.h"
#include "net/cert/cert_status_flags.h"
#include "net/http/alternate_protocol_usage.h"
#include "net/url_request/referrer_policy.h"
#include "services/network/public/mojom/devtools_observer.mojom-forward.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "services/network/public/mojom/service_worker_router_info.mojom-shared.h"
#include "services/network/public/mojom/trust_tokens.mojom-forward.h"
#include "services/network/public/mojom/trust_tokens.mojom-shared.h"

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
    const network::mojom::URLResponseHeadDevToolsInfo& info);

String BuildServiceWorkerRouterSourceType(
    const network::mojom::ServiceWorkerRouterSourceType& type);

String AlternateProtocolUsageToString(
    net::AlternateProtocolUsage alternate_protocol_usage);

std::optional<String> GetBlockedReasonFor(
    const network::URLLoaderCompletionStatus& status);

String GetTrustTokenOperationType(
    network::mojom::TrustTokenOperationType operation);

std::unique_ptr<protocol::Network::TrustTokenParams> BuildTrustTokenParams(
    const network::mojom::TrustTokenParams& params);

}  // namespace content::protocol

#endif  // CONTENT_BROWSER_DEVTOOLS_PROTOCOL_NETWORK_EVENT_BUILDERS_H_
