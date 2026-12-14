// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_PRELOADING_PREFETCH_PREFETCH_FEATURES_H_
#define CONTENT_BROWSER_PRELOADING_PREFETCH_PREFETCH_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "content/common/content_export.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace features {

// Controls params for tests of prefetch.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchTesting);

// The size limit of body size in bytes that can be reused in
// `PrefetchDataPipeTee`.
CONTENT_EXPORT extern const base::FeatureParam<int>
    kPrefetchReusableBodySizeLimit;

// If enabled, navigational prefetch is scoped to the referring document's
// network isolation key instead of the old behavior of the referring document
// itself. See crbug.com/1502326
BASE_DECLARE_FEATURE(kPrefetchNIKScope);

// If enabled, prefetches may include client hints request headers.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchClientHints);

// If enabled, embedder additional headers will be removed upon cross-origin
// redirects for prefetches, providing a fix for crbug.com/511781454.
CONTENT_EXPORT BASE_DECLARE_FEATURE(
    kPrefetchRedirectRemoveEmbedderAdditionalHeaders);

// This allows controlling the behavior of client hints with prefetches in case
// an unexpected issue arises with the planned behavior, or one is suspected and
// we want to debug more easily.
// TODO(crbug.com/41497015): Remove this control once a behavior is shipped and
// stabilized.
enum class PrefetchClientHintsCrossSiteBehavior {
  // Send no client hints cross-site.
  kNone,
  // Send only the "low-entropy" hints which are included by default.
  kLowEntropy,
  // Send all client hints that would normally be sent.
  kAll,
};
CONTENT_EXPORT extern const base::FeatureParam<
    PrefetchClientHintsCrossSiteBehavior>
    kPrefetchClientHintsCrossSiteBehavior;

// If enabled, then prefetch serving will apply mitigations if it may have been
// contaminated by cross-partition state.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchStateContaminationMitigation);

// If true, contaminated prefetches will also force a browsing context group
// swap.
CONTENT_EXPORT extern const base::FeatureParam<bool>
    kPrefetchStateContaminationSwapsBrowsingContextGroup;

// Enabling this will apply net::RequestPriority::MEDIUM for prefetch
// requests triggered by embedders. See crbug.com/353628437 to track this issue.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchNetworkPriorityForEmbedders);

// Enabling this will bupm net::RequestPriority once after the running prefetch
// starts to be served.
CONTENT_EXPORT BASE_DECLARE_FEATURE(
    kPrefetchBumpNetworkPriorityAfterBeingServed);

// Allow prefetching ServiceWorker-controlled URLs.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchServiceWorker);
bool IsPrefetchServiceWorkerEnabled(content::BrowserContext* browser_context);

// Controls params for tests of `PrefetchScheduler`.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchSchedulerTesting);
CONTENT_EXPORT extern const base::FeatureParam<size_t>
    kPrefetchSchedulerTestingActiveSetSizeLimitForBase;
CONTENT_EXPORT extern const base::FeatureParam<size_t>
    kPrefetchSchedulerTestingActiveSetSizeLimitForBurst;

// Controls field trials parameters for prefetch canary checker.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchCanaryCheckerParams);

// Burst prefetches with a specific query parameter (e.g., pf=op).
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchSchedulerBurstQueryParam);
CONTENT_EXPORT extern const base::FeatureParam<std::string>
    kPrefetchSchedulerBurstQueryParamKey;
CONTENT_EXPORT extern const base::FeatureParam<std::string>
    kPrefetchSchedulerBurstQueryParamValue;
CONTENT_EXPORT extern const base::FeatureParam<size_t>
    kPrefetchSchedulerBurstQueryParamExtraLimit;

// Allows multiple base limit on `PrefetchScheduler`.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchMultipleActiveSetSizeLimitForBase);
CONTENT_EXPORT extern const base::FeatureParam<size_t>
    kPrefetchMultipleActiveSetSizeLimitForBaseValue;

// When enabled, calculates active set size limit for burst per
// `PrefetchSchedulerPriority`.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchSchedulerBurstLimitPerPriority);

// Controls the limit for Eager prefetches.
CONTENT_EXPORT
BASE_DECLARE_FEATURE(kPrefetchEagerLimit);
CONTENT_EXPORT extern const base::FeatureParam<size_t>
    kMaxNumberOfEagerPrefetchesPerPage;

// Controls the limit for Moderate prefetches.
CONTENT_EXPORT
BASE_DECLARE_FEATURE(kPrefetchModerateLimit);
CONTENT_EXPORT extern const base::FeatureParam<size_t>
    kMaxNumberOfModeratePrefetchesPerPage;

// Force the off-the-main-thread prefetch code path for testing, to anyway
// increase the test coverage of off-the-main-thread prefetch.
// https://crbug.com/452389538
// This is anyway expected to be incomplete, and expected deviations are
// explicitly tracked in `TestExpectations` etc.
//
// To enable this, also enable `kPrefetchOffTheMainThread`.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchOffTheMainThreadForceForTesting);

// When enabled, `PrePrefetchService::Create()` creates the `PrefetchService` of
// the `BrowserContext` if not yet created. This is for a Finch experiment to
// evaluate the performance impact of making `PrePrefetchService` always depend
// on `PrefetchService`, and will be removed after the experiment. Takes effect
// only when `PrePrefetchService::Create()` is called, i.e. only if
// `kPrefetchOffTheMainThread` is enabled.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrePrefetchServiceCreatesPrefetchService);

// Cancels unrelated prefetch when a navigation is started.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchCancelUnrelatedPrefetch);

enum class PrefetchCancelUnrelatedPrefetchCancelPolicy {
  // Cancel prefetches that are not servable.
  kNotServable,
  // Cancel prefetches that are not servable && initiated by the navigation's
  // initiator document.
  //
  // Since browser-initiated navigations do not have an initiator document,
  // no prefetches are cancelled for them.
  kNotServableSameInitiatorDocument,
};

CONTENT_EXPORT extern const base::FeatureParam<
    PrefetchCancelUnrelatedPrefetchCancelPolicy>
    kPrefetchCancelUnrelatedPrefetchCancelPolicy;

enum class PrefetchMatchResolverUnblockAsyncPolicy {
  // Asyncifies `PrefetchMatchResolver::UnblockInternal()` for all blocked
  // navigations.
  kAsyncBlocked,
  // Asyncifies `PrefetchMatchResolver::UnblockInternal()` for blocked
  // navigations only when there is no matching prefetch (unmatch case).
  kAsyncBlockedUnmatch,
};

CONTENT_EXPORT extern const base::FeatureParam<
    PrefetchMatchResolverUnblockAsyncPolicy>
    kPrefetchMatchResolverUnblockAsyncPolicy;

// Kill switch for making `PrefetchHandle`'s callbacks async.
// TODO(crbug.com/480271813): Remove it after confirming stability.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchAsyncPrefetchHandleCallback);

// Making `PrefetchMatchResolver::UnblockInternal()` async.
// See crbug.com/404416345 to track this issue.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchMatchResolverUnblockAsync);

// Kill switch for a couple of changes to the "Accept" request header for
// prefetch requests: when enabled,
// - SXG is removed from the "Accept" request header value.
// - "Accept" request header is added on non-UI thread.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchRevampAcceptHeader);

// Schedules `PrefetchStreamingURLLoader`'s `URLLoaderClient` callbacks and
// `PrefetchMatchResolver`'s async unblock on the
// `BrowserTaskType::kNavigationNetworkResponse` UI task runner so they run
// ahead of default-priority UI tasks.
// Note: `PrefetchCookieListener::OnCookieChange()` remains on the default UI
// task runner, so `OnReceiveResponse()` may preempt an already-queued cookie
// change notification when the default queue is backlogged. This is an accepted
// tradeoff because `CookieChangeListener` and `URLLoaderClient` are already
// separate Mojo pipes without cross-pipe ordering guarantees.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrefetchResponseOnNavigationResponseQueue);

}  // namespace features

#endif  // CONTENT_BROWSER_PRELOADING_PREFETCH_PREFETCH_FEATURES_H_
