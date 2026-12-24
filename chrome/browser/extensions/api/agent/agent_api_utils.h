// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_UTILS_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_UTILS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"
#include "url/origin.h"

namespace agents {
class AgentService;
#if !BUILDFLAG(IS_ANDROID)
class AgentPaneManager;
#endif  // !BUILDFLAG(IS_ANDROID)
}  // namespace agents

#if !BUILDFLAG(IS_ANDROID)
class BrowserWindowInterface;
class Profile;
#endif  // !BUILDFLAG(IS_ANDROID)

namespace content {
class BrowserContext;
}  // namespace content

namespace extensions {

class Extension;

namespace agent_api_utils {

// Error returned when `AgentService` is unavailable or the calling extension is
// not registered as an agent.
inline constexpr char kAgentsNotAvailableError[] = "Agents are not available.";

// Validates an opaque ID chosen by an agent. Unlike display text, IDs are never
// rendered and are not sanitized.
base::expected<std::string, std::string> ParseId(std::string_view input);

// Validates and normalizes short user-facing display text (`field_name` is used
// in length/control-character error messages).
base::expected<std::u16string, std::string> SanitizeText(
    std::string_view input,
    std::string_view field_name);

// Validates and normalizes a required non-empty display title.
base::expected<std::u16string, std::string> SanitizeTitle(
    std::string_view input);

// Resolves a regular-profile, non-DevTools tab ID visible to `extension`
// (excluding `PrivilegedWebContents`) into its `tabs::TabHandle`. Restricted
// internal URLs (e.g., `chrome://` and other extensions' pages) are not yet
// filtered.
base::expected<tabs::TabHandle, std::string> ResolveTabHandle(
    int tab_id,
    content::BrowserContext* browser_context,
    const Extension* extension);

// Converts a live `tabs::TabHandle` to its extension tab ID, or `std::nullopt`
// if the tab is gone or has no valid tab ID.
std::optional<int> ToExtensionTabId(tabs::TabHandle handle);

// Parses and validates a bare HTTP or HTTPS origin string (no credentials,
// non-root path, query, or fragment).
base::expected<url::Origin, std::string> ParseOrigin(std::string_view input);

// Resolves `AgentService` for `browser_context` after verifying that
// `extension_id` is a registered agent.
base::expected<agents::AgentService*, std::string> ResolveAgentService(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id);

#if !BUILDFLAG(IS_ANDROID)
// Returns the most recently activated non-closing normal browser window for
// `profile`, or nullptr if none exists.
BrowserWindowInterface* GetActiveBrowserForProfile(Profile* profile);

// Resolves a serialized window ID to a non-closing normal browser window
// belonging to `profile`.
base::expected<BrowserWindowInterface*, std::string> ResolveNormalWindow(
    int window_id,
    Profile* profile);

// Resolves an ordered list of pane target tab IDs (enforcing the maximum pane
// target-tab limit).
base::expected<std::vector<tabs::TabHandle>, std::string>
ParseOrderedTabHandles(const std::vector<int>& tab_ids,
                       content::BrowserContext* browser_context,
                       const Extension* extension);

// Resolves the `AgentPaneManager` for `browser_context` after verifying that
// `extension_id` is a registered agent.
base::expected<agents::AgentPaneManager*, std::string> ResolvePaneManager(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id);
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace agent_api_utils
}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_UTILS_H_
