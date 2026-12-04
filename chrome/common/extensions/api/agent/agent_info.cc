// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/extensions/api/agent/agent_info.h"

#include <memory>

#include "base/values.h"
#include "extensions/common/manifest.h"
#include "extensions/common/manifest_constants.h"

namespace extensions {

// static
const char* AgentInfo::kManifestDataKey = manifest_keys::kAgent;

AgentInfo::AgentInfo() = default;

AgentInfo::~AgentInfo() = default;

// static
bool AgentInfo::IsAgent(const Extension& extension) {
  return extension.GetManifestData<AgentInfo>() != nullptr;
}

AgentManifestHandler::AgentManifestHandler() = default;

AgentManifestHandler::~AgentManifestHandler() = default;

bool AgentManifestHandler::Parse(Extension* extension, std::u16string* error) {
  if (!extension->manifest()->available_values().FindDict(
          manifest_keys::kAgent)) {
    *error = manifest_errors::kInvalidAgent;
    return false;
  }
  extension->SetManifestData(std::make_unique<AgentInfo>());
  return true;
}

base::span<const char* const> AgentManifestHandler::Keys() const {
  static constexpr const char* kKeys[] = {manifest_keys::kAgent};
  return kKeys;
}

}  // namespace extensions
