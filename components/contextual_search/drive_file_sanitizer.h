// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTEXTUAL_SEARCH_DRIVE_FILE_SANITIZER_H_
#define COMPONENTS_CONTEXTUAL_SEARCH_DRIVE_FILE_SANITIZER_H_

#include <optional>
#include <string>
#include <string_view>

namespace contextual_search {

// Validates that a Drive file ID or resource key is non-empty and contains only
// safe ASCII characters matching `[a-zA-Z0-9\-_]+`.
bool IsValidDriveId(std::string_view id);

// Returns `name` with invisible and non-printing Unicode code points removed,
// or `std::nullopt` if `name` is not valid UTF-8 or has no non-whitespace
// characters remaining.
std::optional<std::string> SanitizeDriveFileName(std::string_view name);

}  // namespace contextual_search

#endif  // COMPONENTS_CONTEXTUAL_SEARCH_DRIVE_FILE_SANITIZER_H_
