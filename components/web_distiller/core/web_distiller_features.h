// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEB_DISTILLER_CORE_WEB_DISTILLER_FEATURES_H_
#define COMPONENTS_WEB_DISTILLER_CORE_WEB_DISTILLER_FEATURES_H_

#include <optional>

#include "base/component_export.h"
#include "base/feature_list.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/metrics/field_trial_params.h"
#endif

namespace web_distiller {

// Returns true when flag enable-dom-distiller is set or reader mode is enabled
// from flags or Finch.
COMPONENT_EXPORT(WEB_DISTILLER_FEATURES) bool IsWebDistillerEnabled();

COMPONENT_EXPORT(WEB_DISTILLER_FEATURES)
bool ShouldStartDistillabilityService();

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
inline constexpr int kHeuristicMinScore = 50;
inline constexpr int kHeuristicMinContentLength = 160;
#else
inline constexpr int kHeuristicMinScore = 100;
inline constexpr int kHeuristicMinContentLength = 200;
#endif

COMPONENT_EXPORT(WEB_DISTILLER_FEATURES)
BASE_DECLARE_FEATURE(kSyncReaderForAccessibility);

// Exclude elements hidden via CSS stylesheets (`display: none`) during page
// distillation.
COMPONENT_EXPORT(WEB_DISTILLER_FEATURES)
BASE_DECLARE_FEATURE(kWebDistillerIgnoreCssHiddenElements);

#if BUILDFLAG(IS_ANDROID)
// Decides Reading Mode eligibility with the Readability heuristic and the
// Optimization Guide READER_MODE_ELIGIBLE hint, instead of the renderer
// distillability service. --reader-mode-heuristics=alwaystrue (for HTTP/HTTPS
// URLs) and =none still force the result; other values fall through to this
// decider.
COMPONENT_EXPORT(WEB_DISTILLER_FEATURES)
BASE_DECLARE_FEATURE(kReaderModeEligibilityDecider);
// Whether to ask the Optimization Guide after the Readability heuristic says
// eligible. When false, the heuristic alone decides.
COMPONENT_EXPORT(WEB_DISTILLER_FEATURES)
BASE_DECLARE_FEATURE_PARAM(bool, kReaderModeEligibilityUseOptimizationGuide);
// Delay between DOMContentLoaded and running the Readability heuristic.
COMPONENT_EXPORT(WEB_DISTILLER_FEATURES)
BASE_DECLARE_FEATURE_PARAM(int, kReaderModeEligibilityStartDelayMs);
#endif  // BUILDFLAG(IS_ANDROID)
}  // namespace web_distiller

#endif  // COMPONENTS_WEB_DISTILLER_CORE_WEB_DISTILLER_FEATURES_H_
