// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/extensions/api/sidebar/sidebar_info.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/values.h"
#include "chrome/common/extensions/api/sidebar.h"
#include "extensions/common/constants.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/file_util.h"
#include "extensions/common/install_warning.h"
#include "extensions/common/manifest.h"
#include "extensions/common/manifest_constants.h"
#include "url/gurl.h"

namespace extensions {

using SidebarManifestKeys = api::sidebar::ManifestKeys;

// static
const char* SidebarInfo::kManifestDataKey = SidebarManifestKeys::kSidebar;

namespace {

std::unique_ptr<SidebarInfo> ParseFromDictionary(Extension& extension,
                                                 std::u16string* error) {
  // Read the key by hand, because the generated `SidebarManifestKeys` parser
  // fails the load when "default_path" has the wrong type.
  const base::DictValue* sidebar =
      extension.manifest()->available_values().FindDict(
          SidebarManifestKeys::kSidebar);
  if (!sidebar) {
    *error = ErrorUtils::FormatErrorMessageUTF16(
        manifest_errors::kInvalidManifestKey, SidebarManifestKeys::kSidebar);
    return nullptr;
  }

  // `default_path` is optional. Return an empty `SidebarInfo` when omitted.
  auto info = std::make_unique<SidebarInfo>();
  const base::Value* default_path =
      sidebar->Find(api::sidebar::SidebarManifestKey::kDefaultPath);
  if (!default_path) {
    return info;
  }

  // A "default_path" that is not a string, or that does not resolve to an
  // extension resource, only adds a warning. The extension still loads, with
  // a sidebar that has no default page.
  std::optional<GURL> url;
  if (default_path->is_string()) {
    url = ResolveSidebarPath(extension, default_path->GetString());
  }
  if (!url) {
    extension.AddInstallWarning(
        InstallWarning(manifest_errors::kSidebarManifestDefaultPathInvalid,
                       SidebarManifestKeys::kSidebar,
                       api::sidebar::SidebarManifestKey::kDefaultPath));
    return info;
  }

  info->default_url = std::move(*url);
  return info;
}

}  // namespace

std::optional<GURL> ResolveSidebarPath(const Extension& extension,
                                       std::string_view path) {
  // `GetResourceURL()` returns an invalid URL for a path that resolves outside
  // the extension origin or to an unsafe file path. The scheme check also
  // rejects `blob:` and `filesystem:` URLs, which share the extension origin.
  // Other forms, such as "../panel.html", resolve to a URL inside the
  // extension, so storing the resolved URL keeps them harmless.
  GURL url = extension.GetResourceURL(path);
  if (!url.is_valid() || !url.SchemeIs(kExtensionScheme)) {
    return std::nullopt;
  }
  return url;
}

SidebarInfo::SidebarInfo() = default;

SidebarInfo::~SidebarInfo() = default;

// static
bool SidebarInfo::HasSidebar(const Extension& extension) {
  return extension.GetManifestData<SidebarInfo>() != nullptr;
}

// static
const GURL& SidebarInfo::GetDefaultUrl(const Extension& extension) {
  const SidebarInfo* info = extension.GetManifestData<SidebarInfo>();
  return info ? info->default_url : GURL::EmptyGURL();
}

SidebarManifestHandler::SidebarManifestHandler() = default;

SidebarManifestHandler::~SidebarManifestHandler() = default;

bool SidebarManifestHandler::Parse(Extension* extension,
                                   std::u16string* error) {
  std::unique_ptr<SidebarInfo> info = ParseFromDictionary(*extension, error);
  if (!info) {
    return false;
  }
  extension->SetManifestData(std::move(info));
  return true;
}

bool SidebarManifestHandler::Validate(
    const Extension& extension,
    std::string* error,
    std::vector<InstallWarning>* warnings) const {
  // There is no file to check when "default_path" is omitted, or when
  // `Parse()` already rejected it with a warning. Skipping the second case
  // avoids two warnings for the same key.
  const GURL& sidebar_url = SidebarInfo::GetDefaultUrl(extension);
  if (sidebar_url.is_empty()) {
    return true;
  }

  // A missing file is a warning, not an error, so the extension still loads.
  base::FilePath path_file =
      file_util::ExtensionURLToAbsoluteFilePath(extension, sidebar_url);
  if (path_file.empty() || !base::PathExists(path_file)) {
    warnings->emplace_back(
        manifest_errors::kSidebarManifestDefaultPathDoesNotExist,
        SidebarManifestKeys::kSidebar,
        api::sidebar::SidebarManifestKey::kDefaultPath);
  }

  return true;
}

base::span<const char* const> SidebarManifestHandler::Keys() const {
  static constexpr const char* kKeys[] = {SidebarManifestKeys::kSidebar};
  return kKeys;
}

}  // namespace extensions
