// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/extensions/api/agent/agent_info.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/values.h"
#include "extensions/common/constants.h"
#include "extensions/common/file_util.h"
#include "extensions/common/install_warning.h"
#include "extensions/common/manifest.h"
#include "extensions/common/manifest_constants.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace extensions {

namespace {

constexpr char kDefaultFlyoutKey[] = "default_flyout";

constexpr char16_t kInvalidAgentHomepageURL[] =
    u"Invalid value for 'agent.homepage_url'.";
constexpr char16_t kInsecureAgentHomepageURL[] =
    u"'agent.homepage_url' must use HTTPS. Unpacked extensions can also use "
    u"HTTP on localhost.";
constexpr char kAgentHomepageFileDoesNotExistError[] =
    "Agent homepage_url file path must exist.";
constexpr char16_t kInvalidAgentDefaultFlyout[] =
    u"Invalid value for 'agent.default_flyout'.";
constexpr char kAgentDefaultFlyoutFileDoesNotExistError[] =
    "Agent default_flyout file path must exist.";

GURL ResolveExtensionResourcePath(const Extension& extension,
                                  const std::string& path) {
  GURL resource_url = extension.GetResourceURL(path);
  // Reject same-origin non-extension URLs (such as `filesystem:` or `blob:`).
  // `Extension::GetResourceURL()` already rejects empty paths and unsafe
  // relative paths (including bare "/").
  if (resource_url.is_valid() && resource_url.SchemeIs(kExtensionScheme)) {
    return resource_url;
  }
  return GURL();
}

bool ValidateExtensionResourceExists(const Extension& extension,
                                     const GURL& resource_url,
                                     const char* missing_file_error,
                                     std::string* error) {
  if (!resource_url.is_valid() || !resource_url.SchemeIs(kExtensionScheme)) {
    return true;
  }
  base::FilePath path_file =
      file_util::ExtensionURLToAbsoluteFilePath(extension, resource_url);
  if (path_file.empty() || !base::PathExists(path_file)) {
    *error = missing_file_error;
    return false;
  }
  return true;
}

}  // namespace

// static
const char* AgentInfo::kManifestDataKey = manifest_keys::kAgent;

AgentInfo::AgentInfo(GURL homepage_url, GURL default_flyout_url)
    : homepage_url(std::move(homepage_url)),
      default_flyout_url(std::move(default_flyout_url)) {}

AgentInfo::~AgentInfo() = default;

// static
bool AgentInfo::IsAgent(const Extension& extension) {
  return extension.GetManifestData<AgentInfo>() != nullptr;
}

// static
const GURL& AgentInfo::GetHomepageURL(const Extension& extension) {
  const AgentInfo* info = extension.GetManifestData<AgentInfo>();
  return info ? info->homepage_url : GURL::EmptyGURL();
}

// static
const GURL& AgentInfo::GetDefaultFlyoutURL(const Extension& extension) {
  const AgentInfo* info = extension.GetManifestData<AgentInfo>();
  return info ? info->default_flyout_url : GURL::EmptyGURL();
}

AgentManifestHandler::AgentManifestHandler() = default;

AgentManifestHandler::~AgentManifestHandler() = default;

bool AgentManifestHandler::Parse(Extension* extension, std::u16string* error) {
  const base::DictValue* agent_dict =
      extension->manifest()->available_values().FindDict(manifest_keys::kAgent);
  if (!agent_dict) {
    *error = manifest_errors::kInvalidAgent;
    return false;
  }

  GURL homepage_url;
  if (const base::Value* value =
          agent_dict->Find(manifest_keys::kHomepageURL)) {
    if (!value->is_string() || value->GetString().empty()) {
      *error = kInvalidAgentHomepageURL;
      return false;
    }
    // Unlike the top-level "homepage_url" key (which only accepts http(s)
    // URLs), "agent.homepage_url" intentionally accepts either an https URL or
    // an extension-relative resource path so an extension-hosted agent can
    // bundle its home UI inside the extension separately from its options page.
    const std::string& homepage_str = value->GetString();
    GURL url(homepage_str);
    if (url.is_valid() && url.SchemeIsHTTPOrHTTPS()) {
      // The agent's panes can show this website, so it must be secure. HTTP on
      // localhost is only for local development.
      if (!url.SchemeIs(url::kHttpsScheme) &&
          !(net::IsLocalhost(url) &&
            Manifest::IsUnpackedLocation(extension->location()))) {
        *error = kInsecureAgentHomepageURL;
        return false;
      }
      homepage_url = std::move(url);
    } else {
      homepage_url = ResolveExtensionResourcePath(*extension, homepage_str);
      if (!homepage_url.is_valid()) {
        *error = kInvalidAgentHomepageURL;
        return false;
      }
    }
  }

  GURL default_flyout_url;
  if (const base::Value* value = agent_dict->Find(kDefaultFlyoutKey)) {
    if (!value->is_string() || value->GetString().empty()) {
      *error = kInvalidAgentDefaultFlyout;
      return false;
    }
    default_flyout_url =
        ResolveExtensionResourcePath(*extension, value->GetString());
    if (!default_flyout_url.is_valid()) {
      *error = kInvalidAgentDefaultFlyout;
      return false;
    }
  }

  extension->SetManifestData(std::make_unique<AgentInfo>(
      std::move(homepage_url), std::move(default_flyout_url)));
  return true;
}

bool AgentManifestHandler::Validate(
    const Extension& extension,
    std::string* error,
    std::vector<InstallWarning>* warnings) const {
  if (!ValidateExtensionResourceExists(
          extension, AgentInfo::GetHomepageURL(extension),
          kAgentHomepageFileDoesNotExistError, error)) {
    return false;
  }
  return ValidateExtensionResourceExists(
      extension, AgentInfo::GetDefaultFlyoutURL(extension),
      kAgentDefaultFlyoutFileDoesNotExistError, error);
}

base::span<const char* const> AgentManifestHandler::Keys() const {
  static constexpr const char* kKeys[] = {manifest_keys::kAgent};
  return kKeys;
}

}  // namespace extensions
