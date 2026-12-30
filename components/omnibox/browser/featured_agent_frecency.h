// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OMNIBOX_BROWSER_FEATURED_AGENT_FRECENCY_H_
#define COMPONENTS_OMNIBOX_BROWSER_FEATURED_AGENT_FRECENCY_H_

#include <string_view>

#include "base/time/time.h"

class PrefService;
class TemplateURL;

namespace omnibox {

// Returns the exponentially decayed frecency score for `template_url` at `now`,
// or 0.0 if it is not a featured agent (@gemini starter pack or agent-marked
// OMNIBOX_API_EXTENSION) or has no valid positive entry. Clamps backward clock
// skew to zero elapsed time. Does not check `kFeaturedAgentFrecencyRanking`;
// callers must gate on it.
double GetFeaturedAgentFrecencyScore(const PrefService& prefs,
                                     const TemplateURL& template_url,
                                     base::Time now);

// Removes any stored entry for `extension_id` regardless of feature flags,
// without dirtying `prefs` when absent.
void RemoveFeaturedAgentExtensionUsage(PrefService& prefs,
                                       std::string_view extension_id);

// Writes one usage directly to `prefs`, bypassing feature and client gating.
void RecordFeaturedAgentUsageForTesting(PrefService& prefs,
                                        const TemplateURL& template_url,
                                        base::Time now);

}  // namespace omnibox

#endif  // COMPONENTS_OMNIBOX_BROWSER_FEATURED_AGENT_FRECENCY_H_
