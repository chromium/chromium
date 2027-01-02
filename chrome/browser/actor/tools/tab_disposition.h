// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TAB_DISPOSITION_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TAB_DISPOSITION_H_

// Actor tab-disposition types (`TabDisposition`, `ResolvedTabDisposition`),
// `target_tab` schema constants, and shared browser-side tab-placement policy
// helpers. Tool-specific request and validation logic lives on the tool request
// classes themselves.

#include <array>
#include <optional>
#include <string_view>

#include "base/types/optional_ref.h"
#include "base/values.h"

class GURL;
class Profile;

namespace actor {

// Shared model-facing schema constants for the optional `target_tab` parameter
// (kept as `"target_tab"` on the wire per live prompting evaluation).
inline constexpr std::string_view kTabOpenDispositionParamName = "target_tab";
inline constexpr std::string_view kTabOpenDispositionCurrentTab = "current_tab";
inline constexpr std::string_view kTabOpenDispositionNewTab = "new_tab";
inline constexpr std::array<std::string_view, 2> kTabOpenDispositionValues = {
    kTabOpenDispositionCurrentTab, kTabOpenDispositionNewTab};
inline constexpr std::string_view kTabOpenDispositionParamDescription =
    "Optional override for which tab to open the page or results in. Omit this "
    "parameter unless the user explicitly specifies a tab. Set to "
    "\"current_tab\" only if the user explicitly asks to reuse or replace the "
    "current tab (e.g. \"in this tab\", \"replace this page\"). Set to "
    "\"new_tab\" only if the user explicitly asks to open in a new tab or keep "
    "the current page open.";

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

// Parses the optional `target_tab` argument from `arguments`.
// Returns `TabDisposition::kDefault` when omitted, `kExistingTab` for
// `"current_tab"`, `kNewForegroundTab` for `"new_tab"`, and `std::nullopt` if
// present with a non-string or unrecognized value.
std::optional<TabDisposition> ParseTabOpenDispositionParam(
    const base::DictValue& arguments);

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
