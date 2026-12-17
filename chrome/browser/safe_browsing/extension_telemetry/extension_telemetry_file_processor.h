// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SAFE_BROWSING_EXTENSION_TELEMETRY_EXTENSION_TELEMETRY_FILE_PROCESSOR_H_
#define CHROME_BROWSER_SAFE_BROWSING_EXTENSION_TELEMETRY_EXTENSION_TELEMETRY_FILE_PROCESSOR_H_

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "base/files/file_path.h"
#include "base/sequence_checker.h"
#include "base/values.h"

namespace safe_browsing {

// Given an extension root path, the FileProcessor does the following:
//   - Computes and retrieves the installed file hashes
//   - Retrieves the manifest.json file contents
// The FileProcessor is owned and instantiated by ExtensionTelemetryService when
// it is enabled and destroyed when it is disabled. This object lives on a
// different sequence from the ExtensionTelemetryService because it performs
// blocking file read operations.
class ExtensionTelemetryFileProcessor {
 public:
  // Max manifest.json file size to process - 1 MiB.
  static constexpr size_t kMaxManifestFileSizeBytes = 1024 * 1024;

  ExtensionTelemetryFileProcessor();

  ExtensionTelemetryFileProcessor(const ExtensionTelemetryFileProcessor&) =
      delete;
  ExtensionTelemetryFileProcessor& operator=(
      const ExtensionTelemetryFileProcessor&) = delete;

  ~ExtensionTelemetryFileProcessor();

  // Selects and processes installed extension files from the given root
  // directory. Returns files data in a Dict:
  // <file path 1, file hash 1>
  // ...
  // <file path N, file hash N>
  // <manifest.json, file contents>
  // Each file path is relative starting from the extension root. Manifest.json
  // file is unhashed.
  base::DictValue ProcessExtension(const base::FilePath& root_dir) const;

  void SetMaxFilesToProcessForTest(size_t max_files_to_process);
  void SetMaxFileSizeBytesForTest(int64_t max_file_size);
  void SetMaxFilesToReadForTest(int64_t max_files_to_read);

 private:
  // Retrieves installed extension files to process. Applicable files:
  //   - Only JavaScript, HTML, and CSS files, sorted in that file type order
  //     and lexicographically by path within each file type
  //   - Ignore empty files
  //   - Ignore files over `max_file_size_` limit
  std::vector<base::FilePath> RetrieveFilePaths(
      const base::FilePath& root_dir) const;

  // Hashes the given list of extension files and returns a Dict of <relative
  // file path, file hash> until `max_files_to_process_` is reached.
  base::DictValue ComputeHashes(
      const base::FilePath& root_dir,
      const std::vector<base::FilePath>& file_paths) const;

  // Max number of files processed per extension.
  size_t max_files_to_process_;

  // Max file size limit for extension files in bytes.
  int64_t max_file_size_;

  // Max number of files read limit enforced in case an extension has too many
  // files.
  int64_t max_files_to_read_;

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace safe_browsing
#endif  // CHROME_BROWSER_SAFE_BROWSING_EXTENSION_TELEMETRY_EXTENSION_TELEMETRY_FILE_PROCESSOR_H_
