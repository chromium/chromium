// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_capabilities.h"

#include <optional>
#include <string_view>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/pref_types.h"
#include "extensions/common/extension.h"

namespace agents {

namespace {

// Per-extension boolean pref storing whether an agent extension may list and
// manage tabs and windows (`chrome.tabs`, `chrome.tabGroups`, and
// `chrome.windows`). Defaults to true when absent.
constexpr extensions::PrefMap kAllowTabAccessPref = {
    "agent_allow_tab_access", extensions::PrefType::kBool,
    extensions::PrefScope::kExtensionSpecific};

struct ApiCapability {
  // The namespace of an extension API, such as "tabs".
  std::string_view api_namespace;
  Capability capability;
};

// The capability that covers each extension API. An API with no entry here
// needs no capability. Before adding an API, check that every way to use it
// asks `ExtensionsBrowserClient::IsApiAllowedForExtension()`.
constexpr ApiCapability kApiCapabilities[] = {
    {"tabGroups", Capability::kTabs},
    {"tabs", Capability::kTabs},
    {"windows", Capability::kTabs},
};

// Returns the capability that covers the extension API `api_name`, or nullopt
// if agents need no capability to use it.
std::optional<Capability> GetCapabilityForApi(std::string_view api_name) {
  for (const auto& [api_namespace, capability] : kApiCapabilities) {
    // Match the namespace itself or "<namespace>.<name>". A plain prefix match
    // would take "tabsFoo.bar" for part of "tabs".
    if (api_name.starts_with(api_namespace) &&
        (api_name.size() == api_namespace.size() ||
         api_name[api_namespace.size()] == '.')) {
      return capability;
    }
  }
  return std::nullopt;
}

const extensions::PrefMap& GetPrefForCapability(Capability capability) {
  switch (capability) {
    case Capability::kTabs:
      return kAllowTabAccessPref;
  }
  NOTREACHED();
}

// Reads `pref` for `extension_id`, defaulting to true when unset or invalid.
bool ReadCapabilityPref(const extensions::ExtensionPrefs& prefs,
                        const extensions::ExtensionId& extension_id,
                        const extensions::PrefMap& pref) {
  bool allowed = true;
  prefs.ReadPrefAsBoolean(extension_id, pref, &allowed);
  return allowed;
}

}  // namespace

bool HasCapability(content::BrowserContext* context,
                   const extensions::ExtensionId& extension_id,
                   Capability capability) {
  // Capabilities are part of the Agents feature. Without it nothing can be
  // revoked, whatever the prefs say.
  if (!base::FeatureList::IsEnabled(features::kAgents)) {
    return true;
  }
  return ReadCapabilityPref(*extensions::ExtensionPrefs::Get(context),
                            extension_id, GetPrefForCapability(capability));
}

void SetCapability(content::BrowserContext* context,
                   const extensions::ExtensionId& extension_id,
                   Capability capability,
                   bool allowed) {
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(context)->GetInstalledExtension(
          extension_id);
  CHECK(extension);
  CHECK(extensions::AgentInfo::IsAgent(*extension));
  extensions::ExtensionPrefs* prefs = extensions::ExtensionPrefs::Get(context);
  const extensions::PrefMap& pref = GetPrefForCapability(capability);
  if (ReadCapabilityPref(*prefs, extension->id(), pref) == allowed) {
    return;
  }
  prefs->SetBooleanPref(extension->id(), pref, allowed);
}

bool IsApiAllowedForExtension(content::BrowserContext* context,
                              const extensions::Extension& extension,
                              std::string_view api_name) {
  // This runs for every extension function call and event dispatch, so return
  // early for extensions that aren't agents.
  if (!extensions::AgentInfo::IsAgent(extension)) {
    return true;
  }
  const std::optional<Capability> capability = GetCapabilityForApi(api_name);
  return !capability || HasCapability(context, extension.id(), *capability);
}

}  // namespace agents
