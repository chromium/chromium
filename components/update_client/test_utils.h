// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_TEST_UTILS_H_
#define COMPONENTS_UPDATE_CLIENT_TEST_UTILS_H_

#include <string>
#include <string_view>

#include "base/memory/scoped_refptr.h"
#include "base/types/expected.h"

namespace base {
class FilePath;
}

namespace update_client {

class CrxCache;
enum class UnpackerError;

// Returns the absolute path to a test file used by update client unit tests.
// These test files exist in the source tree and are available to tests in
// `//components/test/data/update_client.` `file_name` is the relative name of
// the file in that directory.
[[nodiscard]] base::FilePath GetTestFilePath(std::string_view file_name);

// Duplicates a file from path GetTestFilePath(file) into the provided
// temp_path. This should be provided by a base::ScopedTempDir. Deletion
// should be handled by the caller.
[[nodiscard]] base::FilePath DuplicateTestFile(const base::FilePath& temp_path,
                                               std::string_view file);

// Synchronously looks up `hash` in `cache` and returns the cached path or the
// cache lookup error.
[[nodiscard]] base::expected<base::FilePath, UnpackerError> GetFromCache(
    scoped_refptr<CrxCache> cache,
    const std::string& hash);

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_TEST_UTILS_H_
