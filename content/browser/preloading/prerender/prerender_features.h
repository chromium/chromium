// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_PRELOADING_PRERENDER_PRERENDER_FEATURES_H_
#define CONTENT_BROWSER_PRELOADING_PRERENDER_PRERENDER_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "content/common/content_export.h"

namespace features {


// Controls whether `PrefetchMatchResolver` use timeout for prefetch ahead of
// prerender. We are going not to use timeout as it makes prerender fail. For
// more details, see
// https://docs.google.com/document/d/1ZP7lYrtqZL9jC2xXieNY_UBMJL1sCrfmzTB8K6v4sD4/edit?resourcekey=0-fkbeQhkT3PhBb9FnnPgnZA&tab=t.wphan8fb23kr
CONTENT_EXPORT extern const base::FeatureParam<bool>
    kPrerender2FallbackPrefetchUseBlockUntilHeadTimetout;

enum class Prerender2FallbackPrefetchSchedulerPolicy {
  // Do not use `PrefetchScheduler` code path.
  kNotUse,
  // Prioritize prefetch ahead of prerender.
  kPrioritize,
  // Burst prefetch ahead of prerender.
  kBurst,
};
CONTENT_EXPORT extern const base::FeatureParam<
    Prerender2FallbackPrefetchSchedulerPolicy>
    kPrerender2FallbackPrefetchSchedulerPolicy;

// This feature was used to launch Prerender2 support for No-Vary-Search header.
// This work has finished and the old implementation was deleted. Now this flag
// is just for injecting parameters through field trials as an umberella
// feature.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrerender2NoVarySearch);

// A set of trial parameters that controls the timeout for waiting on headers
// during navigation for the prerender URL matched by No-Vary-Search hint before
// falling back to the default navigation path.

// This is actually for "immediate"; see https://crbug.com/40287486.
CONTENT_EXPORT extern const base::FeatureParam<int>
    kPrerender2NoVarySearchWaitForHeadersTimeoutEagerPrerender;
CONTENT_EXPORT extern const base::FeatureParam<int>
    kPrerender2NoVarySearchWaitForHeadersTimeoutModeratePrerender;
CONTENT_EXPORT extern const base::FeatureParam<int>
    kPrerender2NoVarySearchWaitForHeadersTimeoutConservativePrerender;
CONTENT_EXPORT extern const base::FeatureParam<int>
    kPrerender2NoVarySearchWaitForHeadersTimeoutForEmbedders;

CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrerender2DisallowNonTrustworthyHttp);

// If enabled, requests the compositor warm-up (crbug.com/41496019) for
// Immediate/non-Immediate Speculation Rules prerenders.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrerender2WarmUpCompositorForImmediate);
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrerender2WarmUpCompositorForNonImmediate);

// If enabled, allows upgrading a prerender-until-script session to a full
// prerender when a matching prerender speculation rule is added.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrerenderUntilScriptUpgrade);

// If enabled, allows prerender-until-script to reuse the initiator's process.
// Enabled by default; acts as a killswitch.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrerenderUntilScriptProcessReuse);

// If enabled, allows a prerender to reuse its initiator's process while
// remaining in a dedicated BrowsingInstance.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrerender2ReuseInitiatorProcess);
CONTENT_EXPORT extern const base::FeatureParam<std::string>
    kPrerender2ReuseInitiatorProcessActionType;
CONTENT_EXPORT extern const base::FeatureParam<std::string>
    kPrerender2ReuseInitiatorProcessEagerness;
CONTENT_EXPORT extern const base::FeatureParam<int>
    kPrerender2ReuseInitiatorProcessMaxReuseCount;

// If enabled, a reusable prerender host (see kPrerender2ReuseHost) can only be
// taken over by a same-origin embedder-triggered prerender. See
// https://crbug.com/594444108.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kPrerender2ScopedHostReuse);

CONTENT_EXPORT extern const base::FeatureParam<bool>
    kPrerender2CrossOriginIframesNesting;

// Kill switch for updating the FrameTree and visibility of proxy-only
// RenderViewHosts (and clearing root pending-deletion RenderFrameHosts before
// TakePrerenderedPage()) during prerender activation, along with the
// corresponding checks in FrameTree::Shutdown(). See
// https://crbug.com/596801153.
CONTENT_EXPORT BASE_DECLARE_FEATURE(
    kPrerenderUpdateProxyOnlyRenderViewHostsOnActivation);

}  // namespace features

#endif  // CONTENT_BROWSER_PRELOADING_PRERENDER_PRERENDER_FEATURES_H_
