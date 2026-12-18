// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_PUBLIC_FEATURE_ACCESS_H_
#define CHROME_BROWSER_GLIC_PUBLIC_PUBLIC_FEATURE_ACCESS_H_

#include "components/user_education/common/new_badge/new_badge_controller.h"

namespace content {
class BrowserContext;
}

namespace user_education {
class NewBadgeRegistry;
struct Metadata;
}  // namespace user_education

// Narrow accessors for the few places outside Glic that need a provider-gated
// flag itself rather than `GlicProviderSpec::SupportsFeature()`, so that
// `provider_features.h` stays private to the spec.
namespace glic {

// Registers the New Badge for the "Ask Gemini" page context menu item
// (`GlicFeature::kContextMenu`).
void RegisterContextMenuNewBadge(user_education::NewBadgeRegistry& registry,
                                 user_education::Metadata metadata);

// Returns whether to show the New Badge on the "Ask Gemini" page context menu
// item. See `UserEducationService::MaybeShowNewBadge()`.
user_education::DisplayNewBadge MaybeShowContextMenuNewBadge(
    content::BrowserContext* context);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_PUBLIC_FEATURE_ACCESS_H_
