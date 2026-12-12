// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/network.h"

#include <stdint.h>

#include <algorithm>
#include <utility>

#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "url/gurl.h"

namespace update_client {

base::OnceClosure NetworkFetcher::DownloadToFileResumable(
    const GURL& url,
    const base::FilePath& file_path,
    int64_t initial_offset,
    ResponseStartedCallback response_started_callback,
    ProgressCallback progress_callback,
    DownloadToFileResumableCompleteCallback complete_callback) {
  CHECK_GE(initial_offset, 0);
  return DownloadToFile(
      url, file_path, std::move(response_started_callback),
      std::move(progress_callback),
      base::BindOnce(
          [](DownloadToFileResumableCompleteCallback callback, int net_error,
             int64_t content_size) {
            std::move(callback).Run({
                .net_error = net_error,
                .content_size = std::max<int64_t>(content_size, 0),
                .invalidate_partial_file = (net_error != 0),
            });
          },
          std::move(complete_callback)));
}

}  // namespace update_client
