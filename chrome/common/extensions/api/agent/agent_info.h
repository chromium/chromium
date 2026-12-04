// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_COMMON_EXTENSIONS_API_AGENT_AGENT_INFO_H_
#define CHROME_COMMON_EXTENSIONS_API_AGENT_AGENT_INFO_H_

#include <string>

#include "base/containers/span.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest_handler.h"

namespace extensions {

// Manifest data for extensions that declare the "agent" key, marking them as
// agents. The key has no fields yet.
struct AgentInfo : public Extension::ManifestData {
  static const char* kManifestDataKey;

  AgentInfo();
  ~AgentInfo() override;

  // Returns true when the extension declares the "agent" key.
  static bool IsAgent(const Extension& extension);
};

// Parses the "agent" manifest key.
class AgentManifestHandler : public ManifestHandler {
 public:
  AgentManifestHandler();
  AgentManifestHandler(const AgentManifestHandler&) = delete;
  AgentManifestHandler& operator=(const AgentManifestHandler&) = delete;
  ~AgentManifestHandler() override;

  // ManifestHandler:
  bool Parse(Extension* extension, std::u16string* error) override;

 private:
  // ManifestHandler:
  base::span<const char* const> Keys() const override;
};

}  // namespace extensions

#endif  // CHROME_COMMON_EXTENSIONS_API_AGENT_AGENT_INFO_H_
