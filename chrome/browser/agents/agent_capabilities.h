// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_CAPABILITIES_H_
#define CHROME_BROWSER_AGENTS_AGENT_CAPABILITIES_H_

#include <string_view>

#include "extensions/common/extension_id.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace extensions {
class Extension;
}  // namespace extensions

// Capabilities are what an agent (an extension that declares the "agent"
// manifest key) can do in the browser. An agent has every capability until the
// user takes one away at run time. Each capability covers a set of extension
// APIs, which the agent can't use without it. Other extensions are unaffected.
namespace agents {

enum class Capability {
  // Listing and managing tabs and windows: chrome.tabs, chrome.tabGroups and
  // chrome.windows.
  kTabs,
};

// Returns whether `extension_id` has `capability` in `context`. Always returns
// true when `features::kAgents` is disabled or when no pref has been set for
// `extension_id`. Does not check whether `extension_id` is an agent;
// capabilities only take effect for agents via `IsApiAllowedForExtension()`.
bool HasCapability(content::BrowserContext* context,
                   const extensions::ExtensionId& extension_id,
                   Capability capability);

// Persists whether `extension_id` has `capability` in `context` using
// `ExtensionPrefs`. Does not check whether `extension_id` is an agent; the
// stored value only takes effect for agents via `IsApiAllowedForExtension()`.
// CHECKs that `extension_id` refers to an installed extension in `context`.
void SetCapability(content::BrowserContext* context,
                   const extensions::ExtensionId& extension_id,
                   Capability capability,
                   bool allowed);

// Returns whether `extension` may use the extension API `api_name` in
// `context`. False only for an agent without the capability that covers the
// API. Backs `ExtensionsBrowserClient::IsApiAllowedForExtension()` in Chrome.
bool IsApiAllowedForExtension(content::BrowserContext* context,
                              const extensions::Extension& extension,
                              std::string_view api_name);

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_CAPABILITIES_H_
