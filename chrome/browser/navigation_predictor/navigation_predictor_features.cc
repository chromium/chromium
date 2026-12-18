// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/navigation_predictor/navigation_predictor_features.h"

#include "build/build_config.h"

namespace features {

// Uses the target site's same-site NetworkAnonymizationKey on pointerdown for
// eligible primary main frames so cross-site top-level link navigations can
// reuse the preconnected socket and DNS entry.
BASE_FEATURE(kAnchorElementPreconnectTargetNak,
             base::FEATURE_DISABLED_BY_DEFAULT);

// This feature enables preemptive refreshes for device bound sessions
// registered in the same site as the default search engine when the user is not
// actively navigating.
BASE_FEATURE(kDeviceBoundSessionsDsePrewarmer,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// When enabled alongside `kDeviceBoundSessionsDsePrewarmer`, the DSE prewarmer
// ignores temporary preconnector conditions: it is created immediately on
// `StartPreconnecting()` (without waiting for the startup delay or foreground
// visibility), and it is kept when preconnecting is skipped or the preconnector
// is stopped. User settings (search suggestions, preloading, and network
// prediction prefs/policies) are respected at creation time only. The prewarmer
// is rebuilt when the DSE URL changes to another preconnect-eligible HTTPS
// engine; otherwise, the previous DSE's prewarmer is kept.
BASE_FEATURE(kDeviceBoundSessionsDsePrewarmerSticky,
             base::FEATURE_DISABLED_BY_DEFAULT);

// A holdback that prevents the preconnect to measure benefit of the feature.
BASE_FEATURE(kNavigationPredictorPreconnectHoldback,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

}  // namespace features
