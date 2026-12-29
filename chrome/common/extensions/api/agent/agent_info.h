// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_COMMON_EXTENSIONS_API_AGENT_AGENT_INFO_H_
#define CHROME_COMMON_EXTENSIONS_API_AGENT_AGENT_INFO_H_

#include <string>
#include <vector>

#include "base/containers/span.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest_handler.h"
#include "url/gurl.h"

namespace extensions {

// Manifest data for extensions that declare the "agent" key, marking them as
// agents.
struct AgentInfo : public Extension::ManifestData {
  static const char* kManifestDataKey;

  AgentInfo(GURL homepage_url, GURL default_flyout_url);
  ~AgentInfo() override;

  // Returns true when the extension declares the "agent" key.
  static bool IsAgent(const Extension& extension);

  // Returns the resolved "agent.homepage_url", or an empty GURL if omitted or
  // if `extension` is not an agent. Unlike the top-level "homepage_url" key
  // (which only accepts http(s) URLs), "agent.homepage_url" intentionally
  // accepts either an https URL (or http on localhost, for unpacked extensions)
  // or an extension-relative resource path.
  static const GURL& GetHomepageURL(const Extension& extension);

  // Returns the resolved "agent.default_flyout" extension resource URL, or an
  // empty GURL if omitted or if `extension` is not an agent.
  static const GURL& GetDefaultFlyoutURL(const Extension& extension);

  GURL homepage_url;
  GURL default_flyout_url;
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
  bool Validate(const Extension& extension,
                std::string* error,
                std::vector<InstallWarning>* warnings) const override;

 private:
  // ManifestHandler:
  base::span<const char* const> Keys() const override;
};

}  // namespace extensions

#endif  // CHROME_COMMON_EXTENSIONS_API_AGENT_AGENT_INFO_H_
