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
#include "url/gurl.h"

namespace extensions {

namespace {

constexpr char16_t kInvalidAgentHomepageURL[] =
    u"Invalid value for 'agent.homepage_url'.";
constexpr char kAgentHomepageFileDoesNotExistError[] =
    "Agent homepage_url file path must exist.";

}  // namespace

// static
const char* AgentInfo::kManifestDataKey = manifest_keys::kAgent;

AgentInfo::AgentInfo(GURL homepage_url)
    : homepage_url(std::move(homepage_url)) {}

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
    // URLs), "agent.homepage_url" intentionally accepts either an http(s) URL
    // or an extension-relative resource path so an extension-hosted agent can
    // bundle its home UI inside the extension separately from its options page.
    const std::string& homepage_str = value->GetString();
    GURL url(homepage_str);
    if (url.is_valid() && url.SchemeIsHTTPOrHTTPS()) {
      homepage_url = std::move(url);
    } else {
      GURL resource_url = extension->GetResourceURL(homepage_str);
      // ExtensionURLToRelativeFilePath leaves a bare "/" intact on Windows
      // where FilePath("/").IsAbsolute() is false, so also reject the root
      // path explicitly.
      if (resource_url.is_valid() && resource_url.path() != "/" &&
          !file_util::ExtensionURLToRelativeFilePath(resource_url).empty()) {
        homepage_url = std::move(resource_url);
      } else {
        *error = kInvalidAgentHomepageURL;
        return false;
      }
    }
  }

  extension->SetManifestData(
      std::make_unique<AgentInfo>(std::move(homepage_url)));
  return true;
}

bool AgentManifestHandler::Validate(
    const Extension& extension,
    std::string* error,
    std::vector<InstallWarning>* warnings) const {
  const GURL& homepage_url = AgentInfo::GetHomepageURL(extension);
  if (!homepage_url.is_valid() || !homepage_url.SchemeIs(kExtensionScheme)) {
    return true;
  }
  base::FilePath path_file =
      file_util::ExtensionURLToAbsoluteFilePath(extension, homepage_url);
  if (path_file.empty() || !base::PathExists(path_file)) {
    *error = kAgentHomepageFileDoesNotExistError;
    return false;
  }
  return true;
}

base::span<const char* const> AgentManifestHandler::Keys() const {
  static constexpr const char* kKeys[] = {manifest_keys::kAgent};
  return kKeys;
}

}  // namespace extensions
