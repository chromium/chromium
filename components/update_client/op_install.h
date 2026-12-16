// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_OP_INSTALL_H_
#define COMPONENTS_UPDATE_CLIENT_OP_INSTALL_H_

#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/values.h"
#include "components/crx_file/crx_verifier.h"
#include "components/update_client/crx_cache.h"
#include "components/update_client/update_client.h"

namespace base {
class FilePath;
}

namespace update_client {

class Configurator;

// Verifies `crx_file` against `file_hash` (a 64-character hex-encoded SHA-256
// digest), unpacks it, installs it, and posts `install_result_callback` and
// `callback` to the calling sequence. On success, passes the cached file path
// to `callback` if caching succeeded, or `crx_file` otherwise. `config` and
// `crx_cache` must not be null (construct `crx_cache` with `std::nullopt` to
// disable caching). An empty or malformed `file_hash` fails with
// `crx_file::VerifierResult::ERROR_EXPECTED_HASH_INVALID` (unlike
// `Unpacker::Unpack()`, where an empty hash skips verification). Moves
// `crx_file` into `crx_cache` once it unpacks, even if installation fails. On
// verification, unpack, or cache failure (or when caching is disabled), calls
// `CrxCache::Discard()`, which deletes an uncached `crx_file` and its parent
// directory if empty, and evicts a cached `crx_file` if unreadable or
// mismatched against its cache key. The returned cancellation callback does
// nothing.
base::OnceClosure InstallOperation(
    scoped_refptr<Configurator> config,
    scoped_refptr<CrxCache> crx_cache,
    crx_file::VerifierFormat crx_format,
    const std::string& id,
    const std::string& file_hash,
    const std::vector<uint8_t>& pk_hash,
    scoped_refptr<CrxInstaller> installer,
    std::unique_ptr<CrxInstaller::InstallParams> install_params,
    bool is_foreground,
    base::RepeatingCallback<void(base::DictValue)> event_adder,
    base::RepeatingCallback<void(ComponentState)> state_tracker,
    CrxInstaller::ProgressCallback progress_callback,
    base::OnceCallback<void(const CrxInstaller::Result&)>
        install_result_callback,
    const base::FilePath& crx_file,
    base::OnceCallback<void(base::expected<base::FilePath, CategorizedError>)>
        callback);

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_OP_INSTALL_H_
