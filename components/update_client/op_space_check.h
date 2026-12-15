// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_OP_SPACE_CHECK_H_
#define COMPONENTS_UPDATE_CLIENT_OP_SPACE_CHECK_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/update_client/protocol_parser.h"
#include "components/update_client/update_client_errors.h"

namespace update_client {

// Checks whether there is enough free disk space to download and install
// `pipeline`, and posts `path` to `callback` on success or a `DISK_FULL`
// downloader error if space is insufficient. Returns a no-op closure because
// the operation cannot be canceled.
//
// When free space on the temp volume is below the required amount (and both
// `download_cache_root` and `id` are non-empty), tries to make room using
// `id`'s partial download cache under `download_cache_root`:
//   1. Credits any non-expired partial payload already downloaded for
//      `pipeline` against the required space.
//   2. If the cache volume is still short, deletes expired or invalid partial
//      entries for `id`.
//   3. If still short, deletes the oldest unprotected partial entries for `id`
//      (skipping `protected_download_hashes`) only if doing so frees enough
//      space to cover the shortfall. `are_same_volume` indicates whether
//      deleting cache entries also frees space on the temp volume.
//
// Callers must serialize this with any other operation that modifies `id`'s
// partial downloads (such as a download of `id` or
// `CleanupStalePartialDownloads()`). `download_cache_root` must not be
// writable by less-privileged users.
base::OnceClosure SpaceCheckOperation(
    const ProtocolParser::Pipeline& pipeline,
    base::RepeatingCallback<int64_t(const base::FilePath&)> get_available_space,
    base::RepeatingCallback<std::optional<bool>(const base::FilePath&,
                                                const base::FilePath&)>
        are_same_volume,
    base::RepeatingCallback<void(base::DictValue)> event_adder,
    const std::string& id,
    std::optional<base::FilePath> download_cache_root,
    std::vector<std::string> protected_download_hashes,
    const base::FilePath& path,
    base::OnceCallback<void(base::expected<base::FilePath, CategorizedError>)>
        callback);

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_OP_SPACE_CHECK_H_
