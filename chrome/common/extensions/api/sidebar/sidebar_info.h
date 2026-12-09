// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_COMMON_EXTENSIONS_API_SIDEBAR_SIDEBAR_INFO_H_
#define CHROME_COMMON_EXTENSIONS_API_SIDEBAR_SIDEBAR_INFO_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest_handler.h"
#include "url/gurl.h"

namespace extensions {

struct InstallWarning;

// Structured contents of the "sidebar" manifest key.
struct SidebarInfo : public Extension::ManifestData {
  static const char* kManifestDataKey;

  SidebarInfo();
  ~SidebarInfo() override;

  // Returns true when the extension declares the "sidebar" key.
  static bool HasSidebar(const Extension& extension);

  // Returns the URL that "sidebar.default_path" resolves to, or an empty URL if
  // the extension does not set it. The file at the URL might be missing,
  // because `SidebarManifestHandler::Validate()` only adds an install warning
  // for a missing file.
  static const GURL& GetDefaultUrl(const Extension& extension);

  // URL of the default sidebar page, or empty when unset.
  // `SidebarManifestHandler::Parse()` resolves "sidebar.default_path" against
  // the extension origin and only stores a valid `chrome-extension://` URL.
  // The file at this URL might be missing. See `GetDefaultUrl()`.
  GURL default_url;
};

// Resolves the sidebar page `path` against the origin of `extension`. Returns
// the resolved `chrome-extension://` URL, or `std::nullopt` if `path` does not
// resolve to a valid resource URL of `extension`.
std::optional<GURL> ResolveSidebarPath(const Extension& extension,
                                       std::string_view path);

// Parses and validates the "sidebar" manifest key.
class SidebarManifestHandler : public ManifestHandler {
 public:
  SidebarManifestHandler();
  SidebarManifestHandler(const SidebarManifestHandler&) = delete;
  SidebarManifestHandler& operator=(const SidebarManifestHandler&) = delete;
  ~SidebarManifestHandler() override;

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

#endif  // CHROME_COMMON_EXTENSIONS_API_SIDEBAR_SIDEBAR_INFO_H_
