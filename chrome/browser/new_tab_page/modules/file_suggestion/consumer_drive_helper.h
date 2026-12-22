// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_MODULES_FILE_SUGGESTION_CONSUMER_DRIVE_HELPER_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_MODULES_FILE_SUGGESTION_CONSUMER_DRIVE_HELPER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/time/time.h"
#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_service.h"
#include "chrome/browser/new_tab_page/modules/file_suggestion/file_suggestion.mojom.h"

namespace base {
class DictValue;
}

namespace network {
class SimpleURLLoader;
}

inline constexpr base::TimeDelta kConsumerDriveCacheMaxAge = base::Minutes(5);
inline constexpr base::TimeDelta kConsumerDriveMaxActivityAge = base::Days(90);

// Creates a SimpleURLLoader configured to fetch recent Google Drive files for
// consumer accounts via the Google Drive REST API v3.
std::unique_ptr<network::SimpleURLLoader> CreateConsumerDriveUrlLoader(
    const std::string& access_token);

// Parses a Google Drive REST API v3 `files.list` JSON response into file
// suggestions. Returns std::nullopt if the top-level `files` list is missing.
std::optional<std::vector<file_suggestion::mojom::FilePtr>>
ParseConsumerDriveFiles(const base::DictValue& dict,
                        ItemSuggestRequestResult& request_result);

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_MODULES_FILE_SUGGESTION_CONSUMER_DRIVE_HELPER_H_
