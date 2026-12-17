// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_NETWORK_PUBLIC_CPP_FEATURES_H_
#define SERVICES_NETWORK_PUBLIC_CPP_FEATURES_H_

#include <string>

#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace network::features {

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kNetworkErrorLogging);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kReporting);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kThrottleDelayable);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDelayRequestsOnMultiplexedConnections);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kPauseBrowserInitiatedHeavyTrafficForP2P);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kProactivelyThrottleLowPriorityRequests);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCrossOriginOpenerPolicy);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCrossOriginOpenerPolicyByDefault);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCoopNoopenerAllowPopups);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kSplitAuthCacheByNetworkIsolationKey);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDnsOverHttpsUpgrade);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kMaskedDomainList);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(std::string, kMaskedDomainListExperimentalVersion);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kSplitMaskedDomainList);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kOrbSniffersInRust);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kAcceptCHFrame);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kOffloadAcceptCHFrameCheck);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kAcceptCHFrameOffloadNotAllowedHints);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kAlwaysGenerateNotAllowedClientHints);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kAcceptCHOffloadWithRedirect);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kAcceptCHOffloadForSubframe);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCorsNonWildcardRequestHeadersSupport);

// When enabled, disallows treating 'Intervention' as a CORS-safelisted header
// in network/CORS checks (aligning with WHATWG Fetch) and stops attaching the
// outgoing 'Intervention' HTTP request header to document.write intervention
// fetches in Blink.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDisallowInterventionInCorsSafelistedHeaders);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kOmitCorsClientCert);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kLocalNetworkAccessChecks);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kLocalNetworkAccessChecksWarn);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kLocalNetworkAccessChecksWebRTC);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kURLLoaderUseProvidedResponseBodyStream);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kLocalNetworkAccessChecksWebRTCLoopbackOnly);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kLocalNetworkAccessChecksWebSockets);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kLocalNetworkAccessChecksWebTransport);

// If enabled, then the network service will parse the Cookie-Indices header.
// This does not currently control changing cache behavior according to the
// value of this header.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCookieIndicesHeader);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCompressionDictionaryTransport);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kPreloadedDictionaryConditionalUse);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCompressionDictionaryTTL);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kIntegrityPolicyScript);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kRendererSideContentDecoding);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(int, kRendererSideContentDecodingPipeSize);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kRendererSideContentDecodingForNavigation);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(
    bool,
    kRendererSideContentDecodingForceMojoFailureForTesting);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDocumentIsolationPolicy);

// Should connection allowlists be enforced?
// https://github.com/mikewest/anti-exfil
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kConnectionAllowlists);

// To actually use the prefetch results, it's also necessary to enable
// kNetworkContextPrefetchUseCache, below.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kNetworkContextPrefetch);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kNetworkContextPrefetchUseMatches);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCloneDevToolsConnectionOnlyIfRequested);


COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDeprecateUnload);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDeprecateUnloadByAllowList);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDeprecateUnloadByBucket);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(int, kDeprecateUnloadPercent);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(int, kDeprecateUnloadBucket);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(std::string, kDeprecateUnloadAllowlist);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kFrameTopHeader);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kFrameAncestorsHeader);

// Updates the request body, headers, and referrer policy for CORS
// redirects, following 4.4. HTTP-redirect fetch:
// https://fetch.spec.whatwg.org/#http-redirect-fetch
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kUpdateRequestForCorsRedirect);

// https://crbug.com/566937171
// Kill switch. Strips the `Authorization` request header when following a
// non-navigation cross-origin HTTP redirect in `CorsURLLoader`, matching WHATWG
// Fetch's HTTP-redirect fetch algorithm:
// https://fetch.spec.whatwg.org/#http-redirect-fetch
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kStripAuthorizationOnCrossOriginRedirect);

// https://crbug.com/513518289
// When enabled, CorsURLLoader handles CORS redirects in-place via
// network_loader_->FollowRedirect() rather than restarting the request via
// StartRequest().
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kAvoidCorsURLLoaderRestartOnRedirect);

// https://crbug.com/571161435
// Kill switch. When enabled, requests with CredentialsMode::kSameOrigin allow
// credentials and client certificates when `disable_web_security` is enabled on
// the URLLoaderFactoryParams.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kAllowSameOriginCredentialsWithDisableWebSecurity);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kIncreaseCookieAccessCacheSize);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(int, kCookieAccessCacheSize);

// If enabled, permissions policies relevant to a request are populated on
// `network:ResourceRequest`.
//
// Note: Policies are not guaranteed to be added on every path. If
// `PermissionsPolicy` on the request is nullopt, you need to set it somewhere.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kPopulatePermissionsPolicyOnRequest);

// If enabled and `kPopulatePermissionsPolicyOnRequest` is also enabled, storage
// access headers will respect the "storage-access" permissions policy when
// calculating storage access status.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kStorageAccessHeadersRespectPermissionsPolicy);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCSPScriptSrcV2);

// When enabled, allowlisting script urls and scripts used in eval via hashes
// will be supported in script-src.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCSPScriptSrcHashesInV1);

// When enabled, CSP:EE subsumption (network::Subsumes()) includes the
// 'require-trusted-types-for' and 'trusted-types' directives, in addition to
// the existing source-list directives. See
// https://github.com/w3c/webappsec-csp/issues/628 and
// https://github.com/w3c/webappsec-cspee/pull/36. When disabled, Trusted
// Types directives are ignored by CSP:EE subsumption, preserving the
// source-list-only behavior.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCSPEmbeddedEnforcementTrustedTypes);

// When enabled, fetches for "pervasive" resources that match one of the
// configured patterns will use a shared, single-keyed cache.
// See https://chromestatus.com/feature/5202380930678784
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCacheSharingForPervasiveResources);

// Defers SimpleUrlPatternMatcher compilation in SharedResourceChecker until an
// origin is first requested.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kLazyPervasiveResourcePatterns);

// When enabled along with kCacheSharingForPervasiveResources, pervasive
// shared dictionaries are supported via an unpartitioned, single-keyed store.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kPervasiveSharedDictionaries);

// When enabled, sends SameSite=Lax cookies for FedCM requests in addition to
// SameSite=None.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kSendSameSiteLaxForFedCM);

// When enabled, disk-based shared dictionaries will use a memory cache to
// keep frequently used dictionaries in memory.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kSharedDictionaryCache);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kSharedDictionaryCacheSize);

// Maximum size of dictionaries that are allowed to be stored in the cache.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kSharedDictionaryCacheMaxSizeBytes);

// When enabled, the network service will restrict the early matching and
// loading of compression dictionaries. By default, it will start an async
// task to find a matching compression dictionary and start to load it even
// before checking if the resource is in the cache (in which case a dictionary
// is not needed and the extra work is wasteful).
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCompressionDictionaryLimitEarlyMatching);

// When enabled, Network Service Task Scheduler is enabled on the Network
// Service's IO Thread.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kNetworkServiceTaskScheduler);

// These parameters control whether the Network Service Task Scheduler is used
// for specific classes.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kNetworkServiceTaskSchedulerResourceScheduler);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kNetworkServiceTaskSchedulerURLLoader);

// When enabled, URLLoader in Network Service check header consistency for the
// ServiceWorker SyntheticResponse.
// TODO(crbug.com/447039330): This is temporary for the SyntheticResponse
// experiment and will be removed after standardization.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kServiceWorkerSyntheticResponseHeaderCheck);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(std::string,
                           kServiceWorkerSyntheticResponseIgnoredHeaders);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(
    bool,
    kServiceWorkerSyntheticResponseReportInconsistentHeader);

// When enabled the browser process will start an UnexportableKeyService proxy
// service that can be used by other processes. It will also make the network
// process start using the proxy. This is needed for example when implementing
// DBSC for macOS, since access to the Secure Enclave requires higher privileges
// than what the network process has.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kUseUnexportableKeyServiceInBrowserProcess);

// When enabled, allows redirects to unsafe schemes (like data:) for fetch()
// requests with redirect mode "manual". The redirect URL is censored to
// "data:," for security.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kAllowUnsafeRedirectSchemesForManualMode);

// A base feature to hold parameters for Durable Messages infrastructure.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDurableMessages);

// Global limit for all durable messages
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(int, kDurableMessagesGlobalBufferSize);

// If enabled, the forbidden header checks for requests can be bypassed. This is
// the network service side of the feature. The renderer side uses this same
// feature via the cors::IsBypassRequestForbiddenHeadersCheckEnabled() function.
//
// This feature allows specific contexts to bypass the standard forbidden header
// restrictions (currently only for the 'Origin' header) if they have explicit
// permission to access the target URL. The bypass occurs only if the request's
// initiator origin is allowed to access the target URL via the security
// policy's origin access lists.
//
// For example, this enables chromium extensions with appropriate host
// permissions to override this header in fetch requests initiated from
// background pages or extension service workers. It does not apply to requests
// initiated from content scripts or user scripts.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kBypassRequestForbiddenHeadersCheck);

// When enabled, the network service will prohibit invalid modifications to the
// Origin header in CorsURLLoader::FollowRedirect.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kBlockInvalidOriginHeaderModificationOnRedirect);

// When enabled, the network service will prohibit invalid Origin headers in
// CorsURLLoader::StartRequest.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kBlockInvalidOriginHeader);

// When enabled, the network service will prohibit non-browser processes from
// removing security-sensitive headers (such as Origin and Sec- headers other
// than Client Hints) in CorsURLLoader::FollowRedirect.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kBlockSecurityHeaderRemovalOnRedirect);

// If enabled, the variations headers for allowlisted domains will be included
// in the Reporting API uploads.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kReportingApiEnableVariationsHeaders);

// When enabled, NetworkContext, and all mojoms passed through it, will receive
// IPCs directly without the intermediate I/O thread hop. This is relevant when
// the NetworkService is run in the browser process (i.e. on Android).
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kNetworkContextDirectReceiver);

COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
bool ShouldBindNetworkContextDirectReceiver();

// When enabled, creates the NetworkContext on a background thread pool to avoid
// being blocked by the busy main thread.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kCreateNetworkContextNonBlocking);

// Delays the initial DoH probe. When enabled, the delay is determined by
// kDelayInitialDohProbeTimeoutParam. When disabled, the probe is activated
// immediately.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDelayInitialDohProbeTimeout);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kDelayInitialDohProbeTimeoutParam);

// When enabled, sending to a multicast address via Direct Sockets requires the
// 'direct-sockets-multicast' Permissions Policy.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDirectSocketsUdpSendRequireMulticastPermissionPolicy);

// Enables validating browser-initiated file upload requests from the network
// service.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kBrowserInitiatedFileUploadValidation);

// When enabled, binds URLLoaderFactory Mojo receiver to a high priority task
// runner.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kBindURLLoaderFactoryToHighPriorityTaskRunner);

// When enabled, binds RestrictedCookieManager Mojo receivers to a high priority
// task runner on the NetTaskScheduler thread.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kBindRestrictedCookieManagerToHighPriorityTaskRunner);

// When enabled, validates that ResourceRequest::isolated_world_origin matches
// URLLoaderFactoryParams::isolated_world_origin_lock when
// ignore_isolated_world_origin is false.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kEnforceIsolatedWorldOriginLock);

// Kill switch. When enabled, proxy auth challenges for requests with
// `do_not_prompt_for_login` are forwarded, flagged as such, to the
// URLLoaderNetworkServiceObserver so that non-UI credential sources (e.g.
// extensions) can answer them. Server auth challenges for such requests are
// always cancelled.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kForwardProxyAuthWithoutPrompt);

// Pre-warms `cryptbase.dll` on a background thread during NetworkService
// startup on Windows so that subsequent `CryptProtectMemory` /
// `CryptUnprotectMemory` calls by `os_crypt_async` and
// `crypto::ProcessBoundString` do not block the Network IO thread on
// synchronous delay-loading of `cryptbase.dll` (via `dpapi.dll`).
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kPrewarmCryptbase);

// Rate-limits cross-process `ProxyConfigPollerClient::OnLazyProxyConfigPoll()`
// IPCs sent from `ProxyConfigServiceMojo::OnLazyPoll()` during network activity
// on polling platforms (just Windows), avoiding redundant Browser IO and UI
// thread wakeups during page-load request bursts that
// `PollingProxyConfigService` would discard within its 10-second polling
// interval.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kRateLimitProxyConfigPolls);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kRateLimitProxyConfigPollsInterval);

// When enabled, applies strictly validated DNS host-mapping rules (restricted
// to exact `MAP <source_host> <target_host>` clauses within `google.com`) from
// `kDnsHostMappingExperimentRules` when constructing a `NetworkContext`'s
// `HostResolver`, unless `--host-resolver-rules` or `--host-rules` is present
// on the command line.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDnsHostMappingExperiment);
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(std::string, kDnsHostMappingExperimentRules);

// When enabled, the latency and throughputs of network conditions (e.g. those
// that DevTools emulates) are applied at the socket layer, so that TCP and TLS
// handshakes, HTTP/2 prioritization and congestion control experience them,
// instead of to requests' responses. Their offline emulation still applies at
// the request level.
//
// This feature must not be enabled by default before URL pattern support lands
// for socket-layer throttling: until then, rules with a URL pattern can only
// emulate offline, and DevTools clients that throttle requests by URL pattern
// would break.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kSocketLayerNetworkThrottling);

// When enabled, clearing session-only cookies (e.g. on exit) also deletes
// partitioned cookies whose partition's top-level site is session-only, even
// if the cookie's own domain is allowed to persist. See crbug.com/502262216.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kClearPartitionedCookiesOnExitByTopLevelSite);

// When enabled, enforces Storage Access API context restrictions (such as
// `is_storage_access_potentially_allowed` checks in the Network Service and the
// `storage-access` Permissions Policy on navigations).
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kEnforceStorageAccessApiRestrictions);

// Stages `NetToMojoPendingBuffer` writes in a heap buffer before copying
// committed bytes into the Mojo data pipe buffer on completion.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kStageNetToMojoBuffer);

// Primary kill-switch and rollout feature for Moderation of unLinkable
// Endorsements (MoLE):
// https://github.com/Moderation-of-unLinkable-Endorsements
// https://chromestatus.com/feature/5159473248337920
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kMole);

// Duration for which a site's moderator binding is locked in.
// TODO(crbug.com/592296875): Finalize min/max lock-in duration bounds before
// Origin Trial.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kMoleLockInDuration);

// Maximum number of active moderators allowed per site.
// TODO(crbug.com/592296875): Enforce the joint Private State Token + MOLE
// provider slot cap (<= 2 combined per top-level site) before Origin Trial.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(int, kMoleMaxModeratorsPerSite);

// Sliding window duration for the per-site MOLE presentation rate limit.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kMolePresentationCooldownWindow);

// Maximum number of MOLE presentations allowed per (site, moderator) within
// `kMolePresentationCooldownWindow`.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(int, kMoleMaxPresentationsPerSiteWindow);

// When enabled, the browser process builds the DevTools Network lifecycle
// events (requestWillBeSent, responseReceived, dataReceived, loadingFinished,
// loadingFailed, and others) from typed reports that the renderer sends. The
// reports have no connection or security data. The network service sends that
// data for each response to the browser process as a DevToolsResponseRecord on
// the DevToolsResponseRecordSink pipe, and the browser process adds it to the
// events. See content/browser/devtools/protocol/network_events_in_browser.md.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kDevToolsNetworkEventsInBrowser);

// When enabled, `network::CookieSettings` skips per-cookie `GURL` and
// `net::SchemefulSite` construction during legacy cookie access and scope
// lookups whenever provider indices up to the first non-expired match contain
// at most one universal wildcard rule, returning the uniform setting directly.
COMPONENT_EXPORT(NETWORK_CPP_FLAGS_AND_SWITCHES)
BASE_DECLARE_FEATURE(kFastPathUniformLegacyCookieSettings);

}  // namespace network::features

#endif  // SERVICES_NETWORK_PUBLIC_CPP_FEATURES_H_
