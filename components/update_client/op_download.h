// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_OP_DOWNLOAD_H_
#define COMPONENTS_UPDATE_CLIENT_OP_DOWNLOAD_H_

#include <stdint.h>

#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/update_engine.h"

namespace base {
class FilePath;
}

class GURL;

namespace update_client {

struct CategorizedError;
class Configurator;

// Do a download operation. Returns a cancellation callback. Once the download
// is complete, it will invoke `callback` on the same sequence it was started
// on, with a file path containing the result of the download, if successful.
// If unsuccessful or cancelled, `callback` will be invoked with an error. The
// cancellation callback can only be invoked on the same sequence the operation
// is started on.
// Fails with `ServiceError::UPDATE_DISABLED` without downloading if
// `!allow_updates_on_metered_connection && config->IsConnectionMetered()`.
CancelCallback DownloadOperation(
    scoped_refptr<Configurator> config,
    const std::string& id,
    bool is_foreground,
    bool allow_updates_on_metered_connection,
    const std::vector<GURL>& urls,
    int64_t size,
    const std::string& hash,
    base::RepeatingCallback<void(base::DictValue)> event_adder,
    base::RepeatingCallback<void(ComponentState)> state_tracker,
    CrxDownloader::ProgressCallback progress_callback,
    const base::FilePath& file,
    base::OnceCallback<void(base::expected<base::FilePath, CategorizedError>)>
        callback);

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_OP_DOWNLOAD_H_
