// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_UTILS_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_UTILS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"
#include "url/origin.h"

class Profile;

namespace agents {
class AgentService;
#if !BUILDFLAG(IS_ANDROID)
class AgentPaneManager;
#endif  // !BUILDFLAG(IS_ANDROID)
}  // namespace agents

#if !BUILDFLAG(IS_ANDROID)
class BrowserWindowInterface;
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

// Converts live entries in `handles` to extension tab IDs.
std::vector<int> ToExtensionTabIds(
    const base::flat_set<tabs::TabHandle>& handles);

// Parses and validates a bare HTTP or HTTPS origin string (no credentials,
// non-root path, query, or fragment).
base::expected<url::Origin, std::string> ParseOrigin(std::string_view input);

// Finds the active task with `task_id` in `agent`, or nullptr.
const agents::Agent::Task* FindTask(const agents::Agent& agent,
                                    std::string_view task_id);

// Returns true if `handle` can be granted `require_write` access (write
// implies read) for `extension_id` without showing a permission prompt:
// 1) `existing` already grants it and the tab is still alive,
// 2) `service` holds a persisted in-memory tab permission for `extension_id`,
//    or
// 3) `handle` is implicitly authorized — a live tab in a normal, non-closing
//    window (belonging to `profile`) that is either:
//    a) created by `extension_id` (on `about:blank`, including an uncommitted
//       initial blank navigation, or a committed, non-opaque HTTP(S) page),
//    b) an active tab showing `extension_id`'s user-authorized `chrome.agent`
//       co-browse pane on its authorized HTTP(S) origin, or
//    c) an active tab showing `extension_id`'s legacy tab-scoped
//       `chrome.sidePanel` entry on a committed, non-opaque HTTP(S) page (kept
//       while agents migrate to panes).
// TODO(crbug.com/595634851): Handle the close animation
// (`IsSidePanelEntryShowing()` stays true until it ends), cross-origin
// navigations, restricted HTTP(S) URLs, and agents clearing a user's actuation
// pause by dropping and re-requesting a write tab.
bool IsTabAuthorizedWithoutPrompt(const Profile* profile,
                                  agents::AgentService& service,
                                  const ExtensionId& extension_id,
                                  const agents::Agent::Permissions& existing,
                                  tabs::TabHandle handle,
                                  bool require_write);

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

// Builds an `AgentTaskPermissionRequest` containing UI metadata (title, origin,
// favicon) for the live tabs and origins in `permissions` (deduplicating read
// tabs already present in `allowed_write_tabs`). Returns an empty request on
// Android where the prompt is not yet implemented.
agents::AgentTaskPermissionRequest BuildPermissionRequest(
    const agents::Agent& agent,
    std::u16string_view task_title,
    std::u16string_view task_description,
    const agents::Agent::Permissions& permissions);

// Shows the task permission dialog for `profile` and runs `callback` with the
// user's decision. Returns false if no prompt can be shown (no active browser
// window, or on Android where the prompt is not yet implemented).
//
// TODO(crbug.com/595634851): Handle concurrent permission requests and tab
// lifecycle changes (e.g. closing, hiding, or navigating away while the prompt
// is open) once the permission request scoping and lifetime settle.
bool RequestTaskPermission(Profile* profile,
                           agents::AgentTaskPermissionRequest request,
                           agents::AgentTaskPermissionCallback callback);

}  // namespace agent_api_utils
}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_UTILS_H_
