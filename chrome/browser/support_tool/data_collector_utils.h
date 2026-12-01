// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SUPPORT_TOOL_DATA_COLLECTOR_UTILS_H_
#define CHROME_BROWSER_SUPPORT_TOOL_DATA_COLLECTOR_UTILS_H_

#include <string_view>

#include "base/files/file_path.h"
#include "chrome/browser/support_tool/data_collector.h"

void MergePIIMaps(PIIMap& out_pii_map, const PIIMap& from_pii_map);

namespace support_tool {

// TODO(crbug.com/591751286): Replace these helpers with shared //base/files
// symlink-safe file and directory APIs once available.

// Creates `relative_subdir` under an existing, non-symlink `root_dir`,
// refusing pre-existing symlinks or junctions along the path. Empty
// `relative_subdir` validates `root_dir`. Callers should pass a private
// staging directory. Must run on a blocking sequence.
[[nodiscard]] bool CreateSubdirectoryNoFollow(
    const base::FilePath& root_dir,
    const base::FilePath& relative_subdir);

// Exclusively creates a new file at `root_dir`/`relative_path` under an
// existing, non-symlink `root_dir` (creating missing parent subdirectories)
// and writes `data`, refusing pre-existing symlinks or junctions. Callers
// should pass a private staging directory. Must run on a blocking sequence.
// Fails if `root_dir` is missing/unsafe, the target already exists, or a write
// error occurs (removing any partial file).
[[nodiscard]] bool WriteNewFileUnderDirectory(
    const base::FilePath& root_dir,
    const base::FilePath& relative_path,
    std::string_view data);

}  // namespace support_tool

#endif  // CHROME_BROWSER_SUPPORT_TOOL_DATA_COLLECTOR_UTILS_H_
