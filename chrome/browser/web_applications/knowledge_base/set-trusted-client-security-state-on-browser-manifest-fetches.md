---
name: webapps/set-trusted-client-security-state-on-browser-manifest-fetches
description: >-
  Check browser-process manifest or JSON fetches initiated for a
  RenderFrameHost. Enforce Connection-Allowlist, Local Network Access, and
  credential/prompt isolation without causing cross-origin ORB failures.
rubric: security
severity: blocking
---

<!-- Rationale: https://crbug.com/596092361#comment8 -->

**Rule.** When browser-process WebApps code fetches a cross-origin manifest or
JSON URL on behalf of a `content::RenderFrameHost`, enforce five requirements:

1. Never switch to `RenderFrameHost::CreateNetworkServiceDefaultFactory()` while
   keeping `network::ResourceRequest::mode` at its default `kNoCors`.
2. Enforce `content::FrameConnectionAllowlistAllowsRequestAndReportIfNeeded()`
   before starting the fetch.
3. On the `Profile::GetURLLoaderFactory()` / `SharedURLLoaderFactory` request,
   set `credentials_mode = kOmitBug_775438_Workaround` and
   `do_not_prompt_for_login = true`, set `request_initiator` from
   `RenderFrameHost::GetLastCommittedOrigin()`, and cancel in-flight fetches on
   `PrimaryPageChanged()`.
4. Populate `trusted_params` on every attempt. Rebuild the request and observer
   manually per retry instead of calling `SimpleURLLoader::SetRetryOptions()`,
   which moves out the observer remote on attempt 1
   ([crbug.com/597897610](https://crbug.com/597897610)). Copy
   `RenderFrameHost::GetIsolationInfoForSubresources()` with an empty
   `net::SiteForCookies()`. Build `client_security_state` via
   `RenderFrameHost::BuildClientSecurityState()`, and clear
   `cross_origin_embedder_policy` and `document_isolation_policy` to defaults.
   Attach `StoragePartition::CreateURLLoaderNetworkObserverForFrame()`.
5. Reserve hardcoded `LocalNetworkAccessRequestPolicy::kBlock` (with
   `CalculateClientAddressSpace()` and `IsOriginPotentiallyTrustworthy()`) for
   browser-process fetches that cannot attach a frame
   `URLLoaderNetworkServiceObserver`.

**Why.** Using a frame-bound factory with default `kNoCors` triggers ORB
blocking on cross-origin JSON manifests. Omitting or misconfiguring
`trusted_params` bypasses frame LNA permission checks and network partitioning.
`URLLoader` does not enforce COEP or DIP from
`trusted_params->client_security_state` on the browser-process factory.
Credentialless manifest fetches parsed in an isolated `about:blank`
`BrowsingInstance` should still clear COEP and DIP so future CORP checks do not
break cross-origin installs. Using `kOmit` alone with a frame observer can
expose TLS client-certificate prompts when `kOmitCorsClientCert` is disabled.
`SimpleURLLoader::SetRetryOptions()` also drops the move-only observer on
retries ([crbug.com/597897610](https://crbug.com/597897610)).

## Examples

Bad:

```cpp
// Frame-bound factory with default kNoCors causes ORB to block JSON.
mojo::PendingRemote<network::mojom::URLLoaderFactory> factory_remote;
render_frame_host().CreateNetworkServiceDefaultFactory(
    factory_remote.InitWithNewPipeAndPassReceiver());

// Profile factory with kOmit or without full frame security parameters,
// or relying on SimpleURLLoader::SetRetryOptions() with a move-only observer.
auto request = std::make_unique<network::ResourceRequest>();
request->url = manifest_url;
request->credentials_mode = network::mojom::CredentialsMode::kOmit;
```

Good:

```cpp
if (!content::FrameConnectionAllowlistAllowsRequestAndReportIfNeeded(
        &rfh, manifest_url, /*is_redirect=*/false)) {
  return;
}

const net::IsolationInfo subresource_info =
    rfh.GetIsolationInfoForSubresources();
const net::IsolationInfo isolation_info = net::IsolationInfo::Create(
    subresource_info.request_type(), *subresource_info.top_frame_origin(),
    *subresource_info.frame_origin(), net::SiteForCookies(),
    subresource_info.nonce(), subresource_info.GetNetworkIsolationPartition(),
    subresource_info.frame_ancestor_relation());

// Recreate on each retry attempt so url_loader_network_observer stays valid
// (see crbug.com/597897610).
auto request = std::make_unique<network::ResourceRequest>();
request->url = manifest_url;
request->method = "GET";
request->credentials_mode =
    network::mojom::CredentialsMode::kOmitBug_775438_Workaround;
request->do_not_prompt_for_login = true;
request->request_initiator = rfh.GetLastCommittedOrigin();
request->trusted_params.emplace();
request->trusted_params->isolation_info = isolation_info;
auto client_security_state = rfh.BuildClientSecurityState();
client_security_state->cross_origin_embedder_policy =
    network::CrossOriginEmbedderPolicy();
client_security_state->document_isolation_policy =
    network::DocumentIsolationPolicy();
request->trusted_params->client_security_state =
    std::move(client_security_state);
request->trusted_params->url_loader_network_observer =
    rfh.GetStoragePartition()->CreateURLLoaderNetworkObserverForFrame(
        rfh.GetGlobalId());
```
