// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/base/features.h"

#include <stddef.h>

#include <string>
#include <vector>

#include "base/feature_list.h"
#include "build/build_config.h"
#include "net/base/cronet_buildflags.h"
#include "net/disk_cache/buildflags.h"
#include "net/net_buildflags.h"
#include "net/socket/tcp_connect_job.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_constants.h"

#if BUILDFLAG(IS_APPLE)
#include "net/base/network_change_notifier_apple_buildflags.h"
#endif  // BUILDFLAG(IS_APPLE)

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace net::features {

BASE_FEATURE(kAsyncRetryOnTooManyConnectionErrors,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kClearAuthControllersOnProxyChange,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeriveConnectionTypeFromCapabilities,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAsyncDns,
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kOptimisticDnsForTcp,
#if BUILDFLAG(CRONET_BUILD)
             // Cronet is excluded because it disables HappyEyeballsV2 and has
             // not gathered field data for OptimisticDnsForTcp.
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);
const base::FeatureParam<bool> kUseStaleConnectorsForOptimisticDns{
    &kOptimisticDnsForTcp, "use_stale_connectors", true};

BASE_FEATURE(kOptimisticDnsForQuic, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAddressSorterConnectCache,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE_PARAM(size_t,
                   kAddressSorterConnectCacheMaxNetworks,
                   &kAddressSorterConnectCache,
                   2);
BASE_FEATURE_PARAM(size_t,
                   kAddressSorterConnectCacheMaxNaksPerNetwork,
                   &kAddressSorterConnectCache,
                   16);
BASE_FEATURE_PARAM(size_t,
                   kAddressSorterConnectCacheMaxPredictionsPerPartition,
                   &kAddressSorterConnectCache,
                   1024);

BASE_FEATURE(kDnsPlatformFailFastAndRetry, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kDnsPlatformCancelPreviousAttemptOnRetry{
    &kDnsPlatformFailFastAndRetry, "cancel_previous_attempt_on_retry", false};

BASE_FEATURE(kDnsTaskAllowPartialAddressResults,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDnsHttpsDontAppendToMultiLabelName,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseDnsHttpsSvcb, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseDnsHttpsSvcbAddressHints, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<bool> kUseDnsHttpsSvcbEnforceSecureResponse{
    &kUseDnsHttpsSvcb, "UseDnsHttpsSvcbEnforceSecureResponse", false};

const base::FeatureParam<base::TimeDelta> kUseDnsHttpsSvcbInsecureExtraTimeMax{
    &kUseDnsHttpsSvcb, "UseDnsHttpsSvcbInsecureExtraTimeMax",
    base::Milliseconds(50)};

const base::FeatureParam<int> kUseDnsHttpsSvcbInsecureExtraTimePercent{
    &kUseDnsHttpsSvcb, "UseDnsHttpsSvcbInsecureExtraTimePercent", 20};

const base::FeatureParam<base::TimeDelta> kUseDnsHttpsSvcbInsecureExtraTimeMin{
    &kUseDnsHttpsSvcb, "UseDnsHttpsSvcbInsecureExtraTimeMin",
    base::Milliseconds(5)};

const base::FeatureParam<base::TimeDelta> kUseDnsHttpsSvcbSecureExtraTimeMax{
    &kUseDnsHttpsSvcb, "UseDnsHttpsSvcbSecureExtraTimeMax",
    base::Milliseconds(50)};

const base::FeatureParam<int> kUseDnsHttpsSvcbSecureExtraTimePercent{
    &kUseDnsHttpsSvcb, "UseDnsHttpsSvcbSecureExtraTimePercent", 20};

const base::FeatureParam<base::TimeDelta> kUseDnsHttpsSvcbSecureExtraTimeMin{
    &kUseDnsHttpsSvcb, "UseDnsHttpsSvcbSecureExtraTimeMin",
    base::Milliseconds(5)};

BASE_FEATURE(kUseStructuredDnsErrors, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kUseHostResolverCache, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kHappyEyeballsV2,
#if BUILDFLAG(CRONET_BUILD)
             // Cronet is excluded since StaleHostResolver doesn't support
             // ServiceEndpointRequest, which the HEv2 feature depends on.
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kHappyEyeballsV3, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kEnableIntermediateDnsResults,
#if BUILDFLAG(CRONET_BUILD)
             // Cronet uses TransportConnectJob and has not gathered field data
             // for intermediate DNS per-transaction sorting.
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);
BASE_FEATURE_PARAM(bool,
                   kEnableIntermediateDnsResultsSortTransactionsIndividually,
                   &kEnableIntermediateDnsResults,
                   true);

BASE_FEATURE(kKeepHostResolverJobAliveForCache,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kKeepHostResolverJobAliveForCacheTimeout,
                   &kKeepHostResolverJobAliveForCache,
                   base::Seconds(2));

BASE_FEATURE(kAdjustIPv6FallbackTime,
#if BUILDFLAG(CRONET_BUILD)
             // Cronet uses TransportConnectJob and has not gathered field data
             // for the adjusted IPv6 fallback timer.
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kIPv6FallbackTime,
                   &kAdjustIPv6FallbackTime,
                   "fallback_time",
                   base::Milliseconds(100));

BASE_FEATURE(kIPv6FallbackBasedOnRTT,
#if BUILDFLAG(CRONET_BUILD)
             // Cronet uses TransportConnectJob and has not gathered field data
             // for RTT-based IPv6 fallback timing.
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE_PARAM(double,
                   kIPv6FallbackRTTMultiplier,
                   &kIPv6FallbackBasedOnRTT,
                   1.1);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kIPv6FallbackMin,
                   &kIPv6FallbackBasedOnRTT,
                   // Value is based on p25 of
                   // Net.QuicSession.HostResolution.HandshakeConfirmedTime
                   base::Milliseconds(50));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kIPv6FallbackMax,
                   &kIPv6FallbackBasedOnRTT,
                   // Value is based on p99 of
                   // Net.QuicSession.HostResolution.HandshakeConfirmedTime
                   base::Milliseconds(1500));

BASE_FEATURE(kCacheControlImmutable, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kHttpCacheZstdDecompression, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kHttpCacheZstdCompression, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kRendererAccessibleHttpCache, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kRendererAccessibleHttpCacheWalMode,
                   &kRendererAccessibleHttpCache,
                   true);

BASE_FEATURE(kAllowUserAgentHeaderFromScript,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kEnableIPv6ReachabilityOverride,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kMaintainConnectionsOnIpv6TempAddrChange,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnableTLS13EarlyData, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kNetworkQualityEstimator, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kNetworkQualityEstimatorIsPrivateHostCache,
             base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<int> kRecentHTTPThresholdInSeconds{
    &kNetworkQualityEstimator, "RecentHTTPThresholdInSeconds", -1};
const base::FeatureParam<int> kRecentTransportThresholdInSeconds{
    &kNetworkQualityEstimator, "RecentTransportThresholdInSeconds", -1};
const base::FeatureParam<int> kRecentEndToEndThresholdInSeconds{
    &kNetworkQualityEstimator, "RecentEndToEndThresholdInSeconds", -1};
const base::FeatureParam<int> kCountNewObservationsReceivedComputeEct{
    &kNetworkQualityEstimator, "CountNewObservationsReceivedComputeEct", 50};
const base::FeatureParam<int> kObservationBufferSize{
    &kNetworkQualityEstimator, "ObservationBufferSize", 300};
const base::FeatureParam<base::TimeDelta>
    kEffectiveConnectionTypeRecomputationInterval{
        &kNetworkQualityEstimator,
        "EffectiveConnectionTypeRecomputationInterval", base::Seconds(10)};

BASE_FEATURE(kSplitCacheByIncludeCredentials,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSplitCacheByNetworkIsolationKey,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSplitCodeCacheByNetworkIsolationKey,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPartitionConnectionsByNetworkIsolationKey,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSplitHostCacheByNetworkAnonymizationKey,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSearchEnginePreconnect2, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kIdleTimeoutInSeconds,
                   &kSearchEnginePreconnect2,
                   "IdleTimeoutInSeconds",
                   30);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kShortSessionThreshold,
                   &kSearchEnginePreconnect2,
                   "MaxShortSessionThreshold",
                   base::Seconds(30));

extern const base::FeatureParam<int> kMaxPreconnectRetryInterval(
    &kSearchEnginePreconnect2,
    "MaxPreconnectRetryInterval",
    30);

BASE_FEATURE_PARAM(int,
                   kPingIntervalInSeconds,
                   &kSearchEnginePreconnect2,
                   "PingIntervalInSeconds",
                   27);

BASE_FEATURE_PARAM(std::string,
                   kQuicConnectionOptions,
                   &kSearchEnginePreconnect2,
                   "QuicConnectionOptions",
                   "ECCP");

BASE_FEATURE_PARAM(bool,
                   kFallbackInLowPowerMode,
                   &kSearchEnginePreconnect2,
                   "FallbackInLowPowerMode",
                   false);

BASE_FEATURE(kConnectionKeepAliveForHttp2, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kQuicPreconnectInitialRtt, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kQuicPreconnectInitialRttParam,
                   &kQuicPreconnectInitialRtt,
                   base::Milliseconds(25));

std::optional<base::TimeDelta> GetQuicPreconnectInitialRtt() {
  if (!base::FeatureList::IsEnabled(kQuicPreconnectInitialRtt)) {
    return std::nullopt;
  }
  const base::TimeDelta initial_rtt = kQuicPreconnectInitialRttParam.Get();
  if (!initial_rtt.is_positive() || initial_rtt.is_inf()) {
    return std::nullopt;
  }
  return initial_rtt;
}

BASE_FEATURE(kPreconnectPriorityBoost, base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<RequestPriority>::Option
    kPreconnectInitialPriorityOptions[] = {
        {RequestPriority::IDLE, "idle"},
        {RequestPriority::LOW, "low"},
        {RequestPriority::MEDIUM, "medium"},
};

BASE_FEATURE_ENUM_PARAM(RequestPriority,
                        kPreconnectInitialPriority,
                        &kPreconnectPriorityBoost,
                        RequestPriority::IDLE,
                        &kPreconnectInitialPriorityOptions);

BASE_FEATURE_PARAM(bool,
                   kPromoteActiveQuicJobPriorityOnAttach,
                   &kPreconnectPriorityBoost,
                   true);

std::optional<RequestPriority> GetPreconnectInitialPriority() {
  if (!base::FeatureList::IsEnabled(kPreconnectPriorityBoost)) {
    return std::nullopt;
  }
  const RequestPriority priority = kPreconnectInitialPriority.Get();
  if (priority <= RequestPriority::IDLE) {
    return std::nullopt;
  }
  return priority;
}

BASE_FEATURE(kShortLaxAllowUnsafeThreshold, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSameSiteDefaultChecksMethodRigorously,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCookieSameSiteConsidersRedirectChain,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kStaticKeyPinningEnforcement, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnforceStrongKeysPreloadList, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCookieDomainRejectNonASCII, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCookieRequireCompliantHost, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables partitioning of third party storage (IndexedDB, CacheStorage, etc.)
// by the top level site to reduce fingerprinting.
BASE_FEATURE(kThirdPartyStoragePartitioning, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAlpsParsing, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnableWebsocketsOverHttp3, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
// Disabled because of https://crbug.com/1489696.
BASE_FEATURE(kEnableGetNetworkConnectivityHintAPI,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTcpPortRandomizationWin, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kTcpPortRandomizationWinVersionMinimum,
                   &kTcpPortRandomizationWin,
                   "TcpPortRandomizationWinVersionMinimum",
                   static_cast<int>(base::win::Version::WIN11_22H2));

BASE_FEATURE(kRetryRandomPortConnectWin, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(size_t,
                   kRetryRandomPortConnectWinMaxAttempts,
                   &kRetryRandomPortConnectWin,
                   3);

BASE_FEATURE(kTcpPortReuseMetricsWin, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kTcpSocketIoCompletionPortWin, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSerializeSspiCalls, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeferConnectionTypeAtStartup, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_MAC)
BASE_FEATURE(kTcpPortRandomizationMac, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(int,
                   kTcpPortRandomizationReuseDelaySec,
                   &kTcpPortRandomizationMac,
                   "reuse_delay_sec",
                   120);
BASE_FEATURE_PARAM(bool,
                   kTcpPortRandomizationMacForPrivateRoutes,
                   &kTcpPortRandomizationMac,
                   false);
#endif

BASE_FEATURE(kAvoidEntryCreationForNoStore, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<int> kAvoidEntryCreationForNoStoreCacheSize{
    &kAvoidEntryCreationForNoStore, "AvoidEntryCreationForNoStoreCacheSize",
    1000};

// A flag to use asynchronous session creation for new QUIC sessions.
BASE_FEATURE(kAsyncQuicSession,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// A flag to use QuicSessionPool::AsyncDnsJob, which resolves hostnames with
// HostResolver::ServiceEndpointRequest, for direct QUIC sessions.
BASE_FEATURE(kAsyncDnsQuicJob, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(bool, kAsyncDnsQuicJobFastFail, &kAsyncDnsQuicJob, false);
BASE_FEATURE_PARAM(bool,
                   kAsyncDnsQuicJobSortTransactionsIndividually,
                   &kAsyncDnsQuicJob,
                   true);
BASE_FEATURE_PARAM(bool,
                   kAsyncDnsQuicJobKeepHostResolverJobAliveForCache,
                   &kAsyncDnsQuicJob,
                   true);
BASE_FEATURE_PARAM(bool,
                   kAsyncDnsQuicJobAbortOnNetworkChange,
                   &kAsyncDnsQuicJob,
                   true);

BASE_FEATURE(kAdjustQuicSlowTimerDelay, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kQuicSlowTimerDelay,
                   &kAdjustQuicSlowTimerDelay,
                   TcpConnectJob::kIPv6FallbackTime);

BASE_FEATURE(kQuicSlowTimerBasedOnRTT, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kQuicSlowTimerRTTMultiplier,
                   &kQuicSlowTimerBasedOnRTT,
                   1.5);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kQuicSlowTimerMin,
                   &kQuicSlowTimerBasedOnRTT,
                   base::Milliseconds(50));
BASE_FEATURE_PARAM(base::TimeDelta,
                   kQuicSlowTimerMax,
                   &kQuicSlowTimerBasedOnRTT,
                   base::Milliseconds(1500));

// A flag to make multiport context creation asynchronous.
BASE_FEATURE(kAsyncMultiPortPath,
#if !BUILDFLAG(CRONET_BUILD) && (BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID))
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kExcludeLargeBodyReports,
             "ExcludeLargeReportBodies",
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(size_t,
                   kMaxReportBodySizeKB,
                   &kExcludeLargeBodyReports,
                   "max_report_body_size_kb",
                   1024);

// Network-change migration requires NetworkHandle support, which are currently
// only supported on Android (see
// NetworkChangeNotifier::AreNetworkHandlesSupported).
#if BUILDFLAG(IS_ANDROID)
inline constexpr auto kMigrateSessionsOnNetworkChangeV2Default =
    base::FEATURE_ENABLED_BY_DEFAULT;
#else   // !BUILDFLAG(IS_ANDROID)
inline constexpr auto kMigrateSessionsOnNetworkChangeV2Default =
    base::FEATURE_DISABLED_BY_DEFAULT;
#endif  // BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kMigrateSessionsOnNetworkChangeV2,
             kMigrateSessionsOnNetworkChangeV2Default);

BASE_FEATURE(kEnableQuicV6ToV4Migration, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables binding of cookies to the port that originally set them by default.
BASE_FEATURE(kEnablePortBoundCookies, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables binding of cookies to the scheme that originally set them.
NET_EXPORT BASE_DECLARE_FEATURE(kEnableSchemeBoundCookies);
BASE_FEATURE(kEnableSchemeBoundCookies, base::FEATURE_DISABLED_BY_DEFAULT);

// Disallows cookies to have non ascii values in their name or value.
NET_EXPORT BASE_DECLARE_FEATURE(kDisallowNonAsciiCookies);
BASE_FEATURE(kDisallowNonAsciiCookies, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTimeLimitedInsecureCookies, base::FEATURE_DISABLED_BY_DEFAULT);

// Enable third-party cookie blocking from the command line.
BASE_FEATURE(kForceThirdPartyCookieBlocking,
             "ForceThirdPartyCookieBlockingEnabled",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kEnableEarlyHintsOnHttp11, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kWebTransportFineGrainedThrottling,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSpdyHeadersToHttpResponseUseBuilder,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kUseNewAlpsCodepointHttp2, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseNewAlpsCodepointQUIC, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kTruncateBodyToContentLength, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_APPLE)
BASE_FEATURE(kUseNetworkPathMonitorForNetworkChangeNotifier,
#ifdef COMPILE_OLD_NOTIFIER_IMPL
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif  // COMPILE_OLD_NOTIFIER_IMPL
);
#endif  // BUILDFLAG(IS_APPLE)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
BASE_FEATURE(kDeviceBoundSessions, base::FEATURE_ENABLED_BY_DEFAULT);
#else
BASE_FEATURE(kDeviceBoundSessions, base::FEATURE_DISABLED_BY_DEFAULT);
#endif
BASE_FEATURE(kDeviceBoundSessionsBypassDeferralsForRefreshRequests,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDeviceBoundSessionsRetryTransientRefreshErrors,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kDeviceBoundSessionsSigningQuota,
                   &kDeviceBoundSessions,
                   "RefreshQuota",
                   true);
BASE_FEATURE_PARAM(bool,
                   kDeviceBoundSessionsCheckSubdomainRegistration,
                   &kDeviceBoundSessions,
                   "CheckSubdomainRegistration",
                   true);
BASE_FEATURE_PARAM(int,
                   kDeviceBoundSessionsSchemaVersion,
                   &kDeviceBoundSessions,
                   "SchemaVersion",
#if BUILDFLAG(IS_MAC)
                   // Schema version on Mac has been set to 4 to 100% of clients
                   // via Finch, so it should be kept at this value to avoid
                   // wiping user data.
                   4
#else
                   3
#endif
);

BASE_FEATURE(kDeviceBoundSessionsFederatedRegistration,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kDeviceBoundSessionsFederatedRegistrationCheckWellKnown,
                   &kDeviceBoundSessionsFederatedRegistration,
                   "CheckWellKnown",
                   true);

BASE_FEATURE(kDeviceBoundSessionsFederatedRegistrationBlockRedirects,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsForRestrictedSites,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kDeviceBoundSessionsClientCertSelection,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsForSingleSignOn,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsPersistExpiryOnRefresh,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsIncludeAudienceClaim,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsEs384, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsDrainDeferredOnAllCanceled,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsConcurrentKeyRestore,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsProactiveRefreshImprovements,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceBoundSessionsIgnoreNoncedRequests,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSpdySessionForProxyAdditionalChecks,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCompressionDictionaryTransportRequireKnownRootCert,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kReportingApiEnableEnterpriseCookieIssues,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSimdutfBase64Support,
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kFurtherOptimizeParsingDataUrls, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDataUrlMimeTypeParameterPreservation,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kNoVarySearchIgnoreUnrecognizedKeys,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCRLSetCompactSerials, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDiskCacheBackendExperiment, base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<DiskCacheBackend>::Option
    kDiskCacheBackendOptions[] = {
        {DiskCacheBackend::kDefault, "default"},
        {DiskCacheBackend::kSimple, "simple"},
        {DiskCacheBackend::kBlockfile, "blockfile"},
#if BUILDFLAG(ENABLE_DISK_CACHE_SQL_BACKEND)
        {DiskCacheBackend::kSql, "sql"},
#endif  // ENABLE_DISK_CACHE_SQL_BACKEND
};
const base::FeatureParam<DiskCacheBackend> kDiskCacheBackendParam{
    &kDiskCacheBackendExperiment, "backend",
#if BUILDFLAG(ENABLE_DISK_CACHE_SQL_BACKEND)
    DiskCacheBackend::kSql,
#else   // ENABLE_DISK_CACHE_SQL_BACKEND
    DiskCacheBackend::kDefault,
#endif  // ENABLE_DISK_CACHE_SQL_BACKEND
    &kDiskCacheBackendOptions};

BASE_FEATURE_PARAM(bool,
                   kDiskCacheBackendResetCacheOnGroupChange,
                   &kDiskCacheBackendExperiment,
                   false);

#if BUILDFLAG(ENABLE_DISK_CACHE_SQL_BACKEND)
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheForceCheckpointThreshold,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheForceCheckpointThreshold",
                   2000);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheIdleCheckpointThreshold,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheIdleCheckpointThreshold",
                   1000);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheOptimisticWriteBufferSize,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheOptimisticWriteBufferSize",
                   32 * 1024 * 1024);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheWalMode,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheWalMode",
                   false);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheSynchronousOff,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheSynchronousOff",
                   true);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheShardCount,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheShardCount",
                   3);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheLoadIndexOnInit,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheLoadIndexOnInit",
                   false);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheMaxWriteBufferTotalSize,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheMaxWriteBufferTotalSize",
                   32 * 1024 * 1024);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheMaxWriteBufferSizePerEntry,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheMaxWriteBufferSizePerEntry",
                   512 * 1024);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheMaxReadBufferTotalSize,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheMaxReadBufferTotalSize",
                   32 * 1024 * 1024);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheMaxSharedCacheCopyEntrySize,
                   &kDiskCacheBackendExperiment,
                   1024 * 1024);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheSharedCacheReadBufferSize,
                   &kDiskCacheBackendExperiment,
                   512 * 1024);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheSerialCheckpoint,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheSerialCheckpoint",
                   true);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheSerialInitialize,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheSerialInitialize",
                   true);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheSizeAndPriorityAwareEviction,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheSizeAndPriorityAwareEviction",
                   true);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheReleaseMemoryAfterWrites,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheReleaseMemoryAfterWrites",
                   true);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheCacheSize,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheCacheSize",
                   0);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheConsolidatedInMemoryIndex,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheConsolidatedInMemoryIndex",
                   true);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheIncrementalVacuum,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheIncrementalVacuum",
                   true);
BASE_FEATURE_PARAM(int,
                   kSqlDiskCacheIncrementalVacuumPageCount,
                   &kDiskCacheBackendExperiment,
                   "SqlDiskCacheIncrementalVacuumPageCount",
                   100);
BASE_FEATURE_PARAM(bool,
                   kSqlDiskCacheReduceUma,
                   &kDiskCacheBackendExperiment,
                   false);
#endif  // ENABLE_DISK_CACHE_SQL_BACKEND

BASE_FEATURE(kIgnoreHSTSForLocalhost, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kRejectNonCompliantHttpHosts, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSimpleCachePrioritizedCaching, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<int>
    kSimpleCachePrioritizedCachingPrioritizationFactor{
        &kSimpleCachePrioritizedCaching,
        /*name=*/"SimpleCachePrioritizedCachingPrioritizationFactor",
        /*default_value=*/10};

const base::FeatureParam<base::TimeDelta>
    kSimpleCachePrioritizedCachingPrioritizationPeriod{
        &kSimpleCachePrioritizedCaching,
        /*name=*/"SimpleCachePrioritizedCachingPrioritizationPeriod",
        /*default_value=*/base::Days(1)};

BASE_FEATURE(kHstsTopLevelNavigationsOnly, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kHttpCacheMappedFileFlushWin, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kHttpCacheNoVarySearch, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(size_t,
                   kHttpCacheNoVarySearchCacheMaxEntries,
                   &kHttpCacheNoVarySearch,
                   "max_entries",
                   1000);

BASE_FEATURE_PARAM(size_t,
                   kHttpCacheNoVarySearchCacheMaxPartitionEntries,
                   &kHttpCacheNoVarySearch,
                   100);

BASE_FEATURE_PARAM(size_t,
                   kHttpCacheNoVarySearchCacheMaxPartitions,
                   &kHttpCacheNoVarySearch,
                   100);

BASE_FEATURE_PARAM(bool,
                   kHttpCacheNoVarySearchPersistenceEnabled,
                   &kHttpCacheNoVarySearch,
                   "persistence_enabled",
                   true);

BASE_FEATURE(kHttpCacheSkipUnusableEntry, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kReportingApiCorsOriginHeader, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kUseCertTransparencyAwareApiForOsCertVerify,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kSelfSignedLocalNetworkInterstitial,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRestrictAbusePorts, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRestrictAbusePortsOnLocalhost, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kVerifyMTCs, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kTcpSocketPoolLimitRandomization,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(double,
                   kTcpSocketPoolLimitRandomizationBase,
                   &kTcpSocketPoolLimitRandomization,
                   "TcpSocketPoolLimitRandomizationBase",
                   0.000001);

BASE_FEATURE_PARAM(double,
                   kTcpSocketPoolLimitRandomizationMinimum,
                   &kTcpSocketPoolLimitRandomization,
                   "TcpSocketPoolLimitRandomizationMinimum",
                   0.01);

BASE_FEATURE_PARAM(double,
                   kTcpSocketPoolLimitRandomizationNoise,
                   &kTcpSocketPoolLimitRandomization,
                   "TcpSocketPoolLimitRandomizationNoise",
                   0.2);

BASE_FEATURE(kNetTaskScheduler, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNetTaskSchedulerHostResolver, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kNetTaskSchedulerSimpleDiskCache,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kNetTaskSchedulerQuic, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(bool,
                   kNetTaskSchedulerHttpProxyConnectJob,
                   &kNetTaskScheduler,
                   "http_proxy_connect_job",
                   true);
BASE_FEATURE_PARAM(bool,
                   kNetTaskSchedulerHttpStreamFactoryJob,
                   &kNetTaskScheduler,
                   "http_stream_factory_job",
                   true);
BASE_FEATURE_PARAM(bool,
                   kNetTaskSchedulerHttpStreamFactoryJobController,
                   &kNetTaskScheduler,
                   "http_stream_factory_job_controller",
                   true);
BASE_FEATURE_PARAM(bool,
                   kNetTaskSchedulerURLRequestErrorJob,
                   &kNetTaskScheduler,
                   "url_request_error_job",
                   true);
BASE_FEATURE_PARAM(bool,
                   kNetTaskSchedulerURLRequestHttpJob,
                   &kNetTaskScheduler,
                   "url_request_http_job",
                   true);
BASE_FEATURE_PARAM(bool,
                   kNetTaskSchedulerURLRequestJob,
                   &kNetTaskScheduler,
                   "url_request_job",
                   true);
BASE_FEATURE_PARAM(bool,
                   kNetTaskSchedulerURLRequestRedirectJob,
                   &kNetTaskScheduler,
                   "url_request_redirect_job",
                   true);

BASE_FEATURE(kNetworkServicePerPriorityTaskQueues,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kNetTaskSchedulerHttpCache, base::FEATURE_DISABLED_BY_DEFAULT);

// Enable by default with a 50ms additional delay on Desktop and Android based
// on DelayMainJobFollowup experiment results. Keep disabled on iOS where it
// has not been evaluated.
#if !BUILDFLAG(IS_IOS)
inline constexpr auto kDelayMainJob = base::FEATURE_ENABLED_BY_DEFAULT;
inline constexpr auto kDefaultAdditionalDelay = base::Milliseconds(50);
#else   // BUILDFLAG(IS_IOS)
inline constexpr auto kDelayMainJob = base::FEATURE_DISABLED_BY_DEFAULT;
inline constexpr auto kDefaultAdditionalDelay = base::Milliseconds(0);
#endif  // !BUILDFLAG(IS_IOS)
BASE_FEATURE(kAdditionalDelayMainJob, kDelayMainJob);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kAdditionalDelay,
                   &kAdditionalDelayMainJob,
                   "AdditionalDelay",
                   kDefaultAdditionalDelay);
BASE_FEATURE_PARAM(bool,
                   kDelayMainJobWithAvailableSpdySession,
                   &kAdditionalDelayMainJob,
                   "DelayMainJobWithAvailableSpdySession",
                   false);

BASE_FEATURE(kExtendQuicHandshakeTimeout, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kQuicHandshakeTimeout,
                   &kExtendQuicHandshakeTimeout,
                   "QuicHandshakeTimeout",
                   base::Seconds(quic::kMaxTimeForCryptoHandshakeSecs));
BASE_FEATURE_PARAM(base::TimeDelta,
                   kMaxIdleTimeBeforeCryptoHandshake,
                   &kExtendQuicHandshakeTimeout,
                   "MaxIdleTimeBeforeCryptoHandshake",
                   base::Seconds(quic::kInitialIdleTimeoutSecs));

BASE_FEATURE(kQuicIgnoreRedundantOnNetworkMadeDefault,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kQuicLongerIdleConnectionTimeout,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kQuicAlwaysCancelPreExistingProbingOnMigration,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kQuicEnablePortMigration, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kQuicWaitForNewNetworkTimeout, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kQuicWaitForNewNetworkTimeoutParam,
                   &kQuicWaitForNewNetworkTimeout,
                   "timeout",
                   base::Seconds(10));

BASE_FEATURE(kLowerQuicMaxPacketSize, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(size_t,
                   kQuicMaxPacketSize,
                   &kLowerQuicMaxPacketSize,
                   "mtu",
                   quic::kDefaultMaxPacketSize);

BASE_FEATURE(kQuicUseReadMultiple,
#if (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
     BUILDFLAG(IS_ANDROID)) &&                        \
    !BUILDFLAG(CRONET_BUILD)
             // Only Linux, ChromeOS, and Android implement batched recvmmsg()
             // in UDPSocketPosix::ReadMultiple(). Cronet is still running its
             // own experiment and will launch it separately.
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kQuicSetPriorityToInternalStream,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kConfigureQuicHints, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(std::string,
                   kQuicHintHostPortPairs,
                   &kConfigureQuicHints,
                   /*name=*/"quic_hints",
                   /*default_value=*/"");
BASE_FEATURE_PARAM(std::string,
                   kWildcardQuicHintHostPortPairs,
                   &kConfigureQuicHints,
                   /*name=*/"wildcard_quic_hints",
                   /*default_value=*/"");

BASE_FEATURE(kUpdateIsMainFrameOriginRecentlyAccessed,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(size_t,
                   kRecentlyAccessedOriginCacheSize,
                   &kUpdateIsMainFrameOriginRecentlyAccessed,
                   "cache_size",
                   64);

BASE_FEATURE(kTryQuicByDefault, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCloseQuicSessionsOnPreFreeze,
#if BUILDFLAG(CRONET_BUILD)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE_PARAM(std::string,
                   kQuicOptions,
                   &kTryQuicByDefault,
                   "quic_options",
                   "ORIG");

BASE_FEATURE(kIgnoreIpMatching, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(std::string,
                   kNoIPQuicOption,
                   &kIgnoreIpMatching,
                   "noip_quic_option",
                   "");
BASE_FEATURE_PARAM(bool,
                   kIgnoreIpMatchingWhenFindingExistingSessions,
                   &kIgnoreIpMatching,
                   "ignore_ip_matching_when_finding_existing_sessions",
                   false);

BASE_FEATURE(kDohFallbackAllowedWithLocalNameservers,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAddAutomaticWithDohFallbackMode,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseQuicProxiesWithoutWaitingForConnectResponse,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kEnableBootstrapIPRandomizationForDoh,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_APPLE)
BASE_FEATURE(kUseNSURLDataForGURLConversion, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAsyncProxyResolverApple, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_APPLE)

BASE_FEATURE(kDrainSpdySessionSynchronouslyOnRemoteEndpointDisconnect,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kLogicalClearHttpCache, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kLogicalClearHttpCacheUserVisiblePriority{
    &kLogicalClearHttpCache, "UserVisiblePriority", true};
BASE_FEATURE_PARAM(int,
                   kLogicalClearHttpCacheMaxFilters,
                   &kLogicalClearHttpCache,
                   500);

BASE_FEATURE(kLogicalClearHttpCacheDoomActiveEntriesAndCapEndTime,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSQLitePersistentCookieStoreEarlyInit,
             base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<bool> kSQLitePersistentCookieStoreEarlyInitCheckDisk{
    &kSQLitePersistentCookieStoreEarlyInit, "check_disk", true};

BASE_FEATURE(kEarlyCookieLoadOnPreconnect, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kEnableErrorCodePropagationForPreconnect,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPermitTcpSocketPoolConnectBackupJobs,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kAvoidDlopenForNetworkBlockedReason,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kIgnoreQuicCryptoConfigMemoryPressure,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kIgnoreQuicCryptoConfigMemoryPressureForDoh,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kIgnoreMemoryPressureForSslClientSessionCache,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCookieParseRejectEmptyNameAmbiguous,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnablePrivateVerificationTokens,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(std::string,
                   kPrivateVerificationTokensCustomIssuer,
                   &kEnablePrivateVerificationTokens,
                   "");

BASE_FEATURE(kAddTLSServerHandshakePadding, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kAddTLSServerHandshakePaddingBytes,
                   &kAddTLSServerHandshakePadding,
                   "AddTLSServerHandshakePaddingBytes",
                   0);

bool IsDnsPlatformSupported() {
#if BUILDFLAG(IS_ANDROID)
  // android_res_n{query, result} are available starting from API level 29 (Q).
  // https://developer.android.com/ndk/reference/group/networking#android_res_nquery
  return base::android::android_info::sdk_int() >=
         base::android::android_info::SDK_VERSION_Q;
#else
  return false;
#endif
}

BASE_FEATURE(kNoVarySearchCacheLoadOnSeparateTaskRunner,
             base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<base::TaskPriority>::Option
    kNoVarySearchCacheLoadOnSeparateTaskRunnerOptions[] = {
        {base::TaskPriority::BEST_EFFORT, "BEST_EFFORT"},
        {base::TaskPriority::USER_VISIBLE, "USER_VISIBLE"},
        {base::TaskPriority::USER_BLOCKING, "USER_BLOCKING"},
};

BASE_FEATURE_ENUM_PARAM(base::TaskPriority,
                        kNoVarySearchCacheLoadTaskRunnerPriority,
                        &kNoVarySearchCacheLoadOnSeparateTaskRunner,
                        base::TaskPriority::BEST_EFFORT,
                        &kNoVarySearchCacheLoadOnSeparateTaskRunnerOptions);

BASE_FEATURE(kTestRootStore, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCacheCertVerification, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kCacheCertVerificationTtlSecs,
                   &kCacheCertVerification,
                   1800);

BASE_FEATURE(kEnableBackendCleanupTrackerOnHttpCache,
#if BUILDFLAG(CRONET_BUILD)
             // Disable for Cronet because when a CronetContext is shut down,
             // its dedicated network thread (base::Thread) is destroyed. On
             // shutdown, PostTaskAndReply leaks the reply task (and bound
             // BackendCleanupTracker) if the network thread stops before reply
             // completion, causing subsequent engines on the same cache path to
             // hang waiting for cleanup. See crbug.com/534571671.
             base::FEATURE_DISABLED_BY_DEFAULT);
#else   // BUILDFLAG(CRONET_BUILD)
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(CRONET_BUILD)

BASE_FEATURE(kPartitionWebSocketEndpointLocksByNetworkAnonymizationKey,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kInitialDelayForBrokenAlternativeService,
#if BUILDFLAG(CRONET_BUILD)
             // Cronet is running its own experiment and will launch separately.
             base::FEATURE_DISABLED_BY_DEFAULT);
#else   // BUILDFLAG(CRONET_BUILD)
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(CRONET_BUILD)
BASE_FEATURE_PARAM(base::TimeDelta,
                   kInitialDelayForBrokenAlternativeServiceParam,
                   &kInitialDelayForBrokenAlternativeService,
                   base::Seconds(10));

BASE_FEATURE(kPersistBrokenAlternativeServices,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kMaxDelayForBrokenAlternativeService,
#if BUILDFLAG(CRONET_BUILD)
             // Cronet is running its own experiment and will launch separately.
             base::FEATURE_DISABLED_BY_DEFAULT);
#else   // BUILDFLAG(CRONET_BUILD)
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(CRONET_BUILD)
BASE_FEATURE_PARAM(base::TimeDelta,
                   kMaxDelayForBrokenAlternativeServiceParam,
                   &kMaxDelayForBrokenAlternativeService,
                   base::Minutes(30));

#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kEnableWindowsTcpLoopbackFastFail,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kQuicSocketSendBufferSize, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(int,
                   kQuicSocketSendBufferSizeParam,
                   &kQuicSocketSendBufferSize,
                   -1);

BASE_FEATURE(kShaderDiskCacheBackendExperiment,
             base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<DiskCacheBackend>::Option
    kShaderDiskCacheBackendTypeOptions[] = {
        {DiskCacheBackend::kDefault, "default"},
        {DiskCacheBackend::kSimple, "simple"},
};

BASE_FEATURE_ENUM_PARAM(DiskCacheBackend,
                        kShaderDiskCacheBackendType,
                        &kShaderDiskCacheBackendExperiment,
                        "type",
                        DiskCacheBackend::kSimple,
                        &kShaderDiskCacheBackendTypeOptions);

BASE_FEATURE(kCookieMonsterPerKeyDelete, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCookieProcessBoundEncryptOnlyImportant,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kCookieProcessBoundEncryptHttpOnly,
                   &kCookieProcessBoundEncryptOnlyImportant,
                   false);

BASE_FEATURE(kHttpChunkedDecoderInRust, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPostHandshakeIpPoolingAllEndpoints,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kProactiveIpPoolingForInFlightJobs,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPosixUdpEmulatedConnect, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(bool,
                   kPosixUdpEmulatedConnectForDns,
                   &kPosixUdpEmulatedConnect,
                   false);

BASE_FEATURE_PARAM(bool,
                   kPosixUdpEmulatedConnectForQuic,
                   &kPosixUdpEmulatedConnect,
                   false);

BASE_FEATURE(kClearBrokenAlternativeServicesOnDefaultNetworkChange,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRustBrotliInNet, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRustZlibInNet, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRustZlibInWebSockets, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRestrictProxyPorts, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kRejectHttp09FromHttpProxy, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kValidateNegotiateTargetPrincipalHost,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kValidateNegotiateCnameAllowlist,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAssumeQuicBrokenUntilVerifiedOnCurrentNetwork,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAllowInvalidCertificateSerialNumbers,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kQuicDefaultPragueCubic, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kBlockCredentialsInPacFileFetcher,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kRejectNonLeafEcdsaP256ForKnownRoots,
             base::FEATURE_ENABLED_BY_DEFAULT);
// 2027-03-15 00:00:00 UTC.
BASE_FEATURE_PARAM(int,
                   kRejectNonLeafEcdsaP256ForKnownRootsCutoffTime,
                   &kRejectNonLeafEcdsaP256ForKnownRoots,
                   1805068800);

BASE_FEATURE(kWebSocketExtensionParserInRust,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCookieIgnoreMaxAgeWithLeadingPlus,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kIPBlockRuleSchemeFixes, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTLSKeyExchangeECCPreferP384, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOptimizedAndroidIPSorting, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSuppressTLS12FalseStart, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kAsyncCloseUDPSocket, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kCleanupLegacyNetworkAnonymizationKeys,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if !BUILDFLAG(IS_WIN)
BASE_FEATURE(kDisableNtlmV1, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_WIN)

BASE_FEATURE(kRetryPreStreamRequestsOnSessionGoingAway,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRetryBeforeSendingOnNetworkChanged,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kRetryBeforeSendingOnNetworkChangedDelay,
                   &kRetryBeforeSendingOnNetworkChanged,
                   base::Milliseconds(0));
BASE_FEATURE_PARAM(size_t,
                   kRetryBeforeSendingOnNetworkChangedMaxRetries,
                   &kRetryBeforeSendingOnNetworkChanged,
                   1);

}  // namespace net::features
