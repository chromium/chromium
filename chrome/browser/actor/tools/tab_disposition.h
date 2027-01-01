// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TAB_DISPOSITION_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TAB_DISPOSITION_H_

// Actor tab-disposition types (`TabDisposition`, `ResolvedTabDisposition`) and
// shared browser-side tab-placement policy helpers
// (`ResolveExplicitTabDisposition` and `ResolveTabDisposition`). Tool-specific
// request and validation logic lives on the tool request classes themselves.

#include <optional>

#include "base/types/optional_ref.h"

class GURL;
class Profile;

namespace actor {

// Controls which tab an actor navigation or search tool acts in.
enum class TabDisposition {
  // Let browser policy decide whether to reuse the target tab or open a new
  // foreground tab based on the current page and destination.
  kDefault,
  // Navigate the target tab in place.
  kExistingTab,
  // Open the destination in a new foreground tab.
  kNewForegroundTab,
  // Open the destination in a new background tab.
  kNewBackgroundTab,
};

// Concrete tab placement after resolving `TabDisposition::kDefault`.
enum class ResolvedTabDisposition {
  kExistingTab,
  kNewForegroundTab,
  kNewBackgroundTab,
};

// Converts an explicit (non-`kDefault`) `TabDisposition` into a
// `ResolvedTabDisposition` for callers that do not have a `Profile` or URLs.
ResolvedTabDisposition ResolveExplicitTabDisposition(
    TabDisposition disposition);

// Resolves `disposition` into a concrete tab placement for navigating from
// `current_url` to `target_url` (or to a default-search-engine query when
// `target_url` is omitted). Explicit dispositions other than `kDefault`
// short-circuit without inspecting URLs. Otherwise:
// - Blank tabs and New Tab Pages reuse the current tab.
// - Default search engine targets reuse the current tab only when
//   `current_url` is the default search provider's homepage or results page.
// - Other targets reuse the current tab only for HTTP(S) navigations to the
//   same host (ignoring common `"www."` / `"m."` prefixes), opening cross-site
//   or distinct-subdomain targets in a new foreground tab.
ResolvedTabDisposition ResolveTabDisposition(
    TabDisposition disposition,
    Profile& profile,
    const GURL& current_url,
    base::optional_ref<const GURL> target_url = std::nullopt);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_TAB_DISPOSITION_H_
