// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/drive_picker_host/drive_picker_sanitizer.h"

#include <stddef.h>

#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/fixed_flat_set.h"
#include "base/logging.h"
#include "base/strings/string_util.h"
#include "components/contextual_search/drive_file_sanitizer.h"
#include "net/base/mime_util.h"

SanitizedDriveFileData::SanitizedDriveFileData() = default;
SanitizedDriveFileData::SanitizedDriveFileData(const SanitizedDriveFileData&) =
    default;
SanitizedDriveFileData::~SanitizedDriveFileData() = default;

// static
std::optional<SanitizedDriveFileData> DrivePickerSanitizer::Sanitize(
    const drive_picker_host::mojom::DriveFilePtr& file) {
  if (!file) {
    return std::nullopt;
  }

  // Validate ID: Must match [a-zA-Z0-9\-_]+
  if (!contextual_search::IsValidDriveId(file->id)) {
    DLOG(WARNING) << "Invalid Drive file ID: " << file->id;
    return std::nullopt;
  }

  // Validate Metadata: Essential fields must be non-empty and well-formed.
  std::optional<std::string> file_name =
      contextual_search::SanitizeDriveFileName(file->name);
  if (!file_name || file->mime_type.empty() ||
      !net::ParseMimeTypeWithoutParameter(file->mime_type, nullptr, nullptr)) {
    DLOG(WARNING) << "Missing or invalid essential metadata for file: "
                  << file->id;
    return std::nullopt;
  }

  // Validate Type: Only allow known Drive document types.
  if (file->type != "document" && file->type != "photo" &&
      file->type != "video" && file->type != "file") {
    DLOG(WARNING) << "Unsupported file type: " << file->type;
    return std::nullopt;
  }

  SanitizedDriveFileData sanitized;
  sanitized.drive_id = file->id;
  sanitized.mime_type = file->mime_type;
  sanitized.file_name = std::move(*file_name);
  sanitized.size_bytes = file->size_bytes;

  // Validate Resource Key: Match ID validation if present.
  if (file->resource_key) {
    if (contextual_search::IsValidDriveId(*file->resource_key)) {
      sanitized.resource_key = file->resource_key;
    } else {
      DLOG(WARNING) << "Invalid resource key for file: " << file->id;
      sanitized.resource_key = std::nullopt;
    }
  }

  if (file->icon_url) {
    sanitized.icon_url = SanitizeDriveIconUrl(file->icon_url->spec());
    if (sanitized.icon_url->is_empty()) {
      sanitized.icon_url = std::nullopt;
    }
  }

  if (file->video_duration_sec && std::isfinite(*file->video_duration_sec) &&
      *file->video_duration_sec >= 0.0) {
    sanitized.video_duration_sec = file->video_duration_sec;
  }

  return sanitized;
}

// static
GURL DrivePickerSanitizer::SanitizeDriveIconUrl(const std::string& url_string) {
  GURL url(url_string);
  if (!url.is_valid()) {
    return GURL();
  }
  if (!url.SchemeIs(url::kHttpsScheme)) {
    return GURL();
  }

  static constexpr auto kTrustedHosts =
      base::MakeFixedFlatSet<std::string_view>({
          "lh3.googleusercontent.com",
          "lh4.googleusercontent.com",
          "lh5.googleusercontent.com",
          "lh6.googleusercontent.com",
          "drive-thirdparty.googleusercontent.com",
      });

  if (!kTrustedHosts.contains(url.host())) {
    return GURL();
  }

  // Path must start with /[size]/hype/ or /[size]/type/
  std::string_view path = url.path();
  if (path.empty() || path[0] != '/') {
    return GURL();
  }

  size_t second_slash = path.find('/', 1);
  if (second_slash == std::string::npos) {
    return GURL();
  }
  std::string_view remaining_path = path.substr(second_slash + 1);

  if (!base::StartsWith(remaining_path, "hype/") &&
      !base::StartsWith(remaining_path, "type/")) {
    return GURL();
  }

  return url;
}
