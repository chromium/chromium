// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file defines all the public base::FeatureList features for the
// services/tracing module.

#ifndef SERVICES_TRACING_PUBLIC_CPP_TRACING_FEATURES_H_
#define SERVICES_TRACING_PUBLIC_CPP_TRACING_FEATURES_H_

#include <stddef.h>

#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"

namespace features {

// The features should be documented alongside the definition of their values
// in the .cc file.
extern const COMPONENT_EXPORT(TRACING_CPP) base::Feature
    kTracingServiceInProcess;

extern const COMPONENT_EXPORT(TRACING_CPP) base::Feature
    kEnablePerfettoSystemTracing;

extern const COMPONENT_EXPORT(TRACING_CPP) base::Feature
    kEnablePerfettoSystemBackgroundTracing;

COMPONENT_EXPORT(TRACING_CPP)
BASE_DECLARE_FEATURE_PARAM(int, kPerfettoSMBPageSizeBytes);

COMPONENT_EXPORT(TRACING_CPP)
BASE_DECLARE_FEATURE_PARAM(int, kPerfettoSharedMemorySizeBytes);

COMPONENT_EXPORT(TRACING_CPP)
BASE_DECLARE_FEATURE_PARAM(int, kPerfettoBrowserSharedMemorySizeBytes);

}  // namespace features

namespace tracing {

// TODO(crbug.com/40574594): Figure out a good buffer size.
inline constexpr size_t kDefaultSharedMemorySizeBytes =
    4 * 1024 * 1024;  // 4 MB

// Desktop runs `TracingService` out-of-process and needs a larger browser SMB
// to buffer startup trace events while the service process launches. Android
// and CastOS run `TracingService` in-process by default
// (`kTracingServiceInProcess`), and Android shares this SMB size hint with the
// system `traced` backend across Chrome and WebView host apps, so keep the
// 4 MB default there.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CASTOS)
inline constexpr size_t kDefaultBrowserSharedMemorySizeBytes =
    kDefaultSharedMemorySizeBytes;
#else
inline constexpr size_t kDefaultBrowserSharedMemorySizeBytes =
    32 * 1024 * 1024;  // 32 MB
#endif

inline constexpr size_t kDefaultSMBPageSizeBytes = 4 * 1024;

// Returns true if the system tracing Perfetto producer should be setup. This
// can be influenced by the feature above or other situations (like debug
// android builds).
// This function is safe to call even if feature flags are not yet initialized.
bool COMPONENT_EXPORT(TRACING_CPP) ShouldSetupSystemTracing();

// Returns true if the system tracing backend is available for background
// tracing scenarios.
bool COMPONENT_EXPORT(TRACING_CPP) SystemBackgroundTracingEnabled();

}  // namespace tracing

#endif  // SERVICES_TRACING_PUBLIC_CPP_TRACING_FEATURES_H_
