// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DOWNLOAD_CONTENT_PUBLIC_INSECURE_DOWNLOAD_BLOCKING_H_
#define COMPONENTS_DOWNLOAD_CONTENT_PUBLIC_INSECURE_DOWNLOAD_BLOCKING_H_

#include <optional>

#include "base/files/file_path.h"
#include "base/functional/function_ref.h"
#include "components/download/public/common/download_item.h"
#include "url/origin.h"

namespace download {

// Returns the correct insecure download blocking behavior for the given
// `item` saved to `path`. Controlled by
// `download::features::kTreatUnsafeDownloadsAsActive`.
// If `is_https_first_mode_enabled` is true, the safe-extension allowlist for
// insecure (non-mixed-content) downloads is disabled.
// For insecure downloads, `is_permitted_by_content_settings` is called with
// the download's initiator; if it returns true, the download is treated as
// SAFE (after logging to the console).
DownloadItem::InsecureDownloadStatus GetInsecureDownloadStatusForDownload(
    const base::FilePath& path,
    const DownloadItem* item,
    bool is_https_first_mode_enabled,
    base::FunctionRef<bool(const std::optional<url::Origin>&)>
        is_permitted_by_content_settings);

}  // namespace download

#endif  // COMPONENTS_DOWNLOAD_CONTENT_PUBLIC_INSECURE_DOWNLOAD_BLOCKING_H_
