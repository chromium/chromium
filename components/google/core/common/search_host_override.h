// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_GOOGLE_CORE_COMMON_SEARCH_HOST_OVERRIDE_H_
#define COMPONENTS_GOOGLE_CORE_COMMON_SEARCH_HOST_OVERRIDE_H_

#include <string>

#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"

namespace google_util {

// Experiment: when enabled, search result pages of the built-in Google search
// engine are served from the google.com subdomain given by
// kGoogleSearchHostOverrideHostname instead of the Google base URL host. Read
// these only through google_util::GetGoogleSearchHostOverride().
//
// TODO(crbug.com/598274344): Remove this file, and every caller of
// GetGoogleSearchHostOverride(), MatchesGoogleSearchHostOverride(), and
// ApplyGoogleSearchHostOverride(), once the experiment concludes.
//
// These live in their own component, rather than in the google_util static
// library, so that component builds, which link google_util into multiple
// shared libraries, have a single definition of the feature.
COMPONENT_EXPORT(GOOGLE_SEARCH_HOST_OVERRIDE)
BASE_DECLARE_FEATURE(kGoogleSearchHostOverride);

// The host to serve search result pages from, e.g. "alt.google.com".
COMPONENT_EXPORT(GOOGLE_SEARCH_HOST_OVERRIDE)
BASE_DECLARE_FEATURE_PARAM(std::string, kGoogleSearchHostOverrideHostname);

}  // namespace google_util

#endif  // COMPONENTS_GOOGLE_CORE_COMMON_SEARCH_HOST_OVERRIDE_H_
