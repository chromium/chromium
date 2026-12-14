---
name: webapps/set-trusted-client-security-state-on-browser-manifest-fetches
description: >-
  Check browser-process manifest or JSON fetches initiated for a
  RenderFrameHost. Enforce Local Network Access without causing cross-origin ORB
  failures.
rubric: security
severity: blocking
---

<!-- Rationale: https://crbug.com/596092361#comment8 -->

**Rule.** When browser-process WebApps code fetches a cross-origin manifest or
JSON URL on behalf of a `content::RenderFrameHost`, enforce both constraints.
First, never switch to `RenderFrameHost::CreateNetworkServiceDefaultFactory()`
while keeping `network::ResourceRequest::mode` at its default `kNoCors`. Second,
when fetching via `Profile::GetURLLoaderFactory()`, populate `request_initiator`
from `RenderFrameHost::GetLastCommittedOrigin()` and populate all three fields
of `trusted_params->client_security_state`: `ip_address_space` (via
`network::CalculateClientAddressSpace()` or host resolution),
`is_web_secure_context` (via `network::IsOriginPotentiallyTrustworthy()`), and
`local_network_access_request_policy = network::mojom::LocalNetworkAccessRequestPolicy::kBlock`.

**Why.** Leaving `client_security_state` unset or partially populated on
`Profile::GetURLLoaderFactory()` skips consistent address-space and
secure-context network policy checks and causes regressions for valid local
fetches. Using a frame-bound factory with default `kNoCors` triggers ORB
blocking on cross-origin JSON manifests.

## Examples

Bad:

```cpp
// Frame-bound factory with default kNoCors causes ORB to block JSON.
mojo::PendingRemote<network::mojom::URLLoaderFactory> factory_remote;
render_frame_host().CreateNetworkServiceDefaultFactory(
    factory_remote.InitWithNewPipeAndPassReceiver());

// Profile factory without request_initiator or full ClientSecurityState
// skips consistent network policy checks or leaves ip_address_space as
// kUnknown (treated as kPublic).
auto request = std::make_unique<network::ResourceRequest>();
request->url = manifest_url;
request->credentials_mode = network::mojom::CredentialsMode::kOmit;
```

Good:

```cpp
auto security_state = network::mojom::ClientSecurityState::New();
security_state->ip_address_space =
    network::CalculateClientAddressSpace(rfh.GetLastCommittedURL(), params);
security_state->is_web_secure_context =
    network::IsOriginPotentiallyTrustworthy(rfh.GetLastCommittedOrigin());
security_state->local_network_access_request_policy =
    network::mojom::LocalNetworkAccessRequestPolicy::kBlock;

auto resource_request = std::make_unique<network::ResourceRequest>();
resource_request->url = manifest_url;
resource_request->method = "GET";
resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
resource_request->request_initiator = rfh.GetLastCommittedOrigin();
resource_request->trusted_params.emplace();
resource_request->trusted_params->client_security_state =
    std::move(security_state);
```
