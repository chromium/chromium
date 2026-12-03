// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This command-line program converts an effective-TLD data file in UTF-8 from
// the format provided by Mozilla to the format expected by Chrome. This program
// generates an intermediate gperf-formatted file which is then consumed by
// make_dafsa.py to generate a compact lookup table, avoiding initialization
// overhead at runtime.
//
// Usage: tld_cleanup [--icu-data-file=<path>] <input_dat_file>
// <output_gperf_file>
//
// When built with ICU_UTIL_DATA_IMPL == ICU_UTIL_DATA_FILE, --icu-data-file is
// required and is loaded via base::i18n::InitializeICUWithFileDescriptor() so
// the tool can run in hermetic build sandboxes (e.g. Soong genrules) without
// relying on PathService::Get(DIR_ASSETS).
//
// Any errors or warnings from this program are logged to stderr.
//
// In particular, it
//  * Strips blank lines and comments, as well as notes for individual rules.
//  * Strips a single leading and/or trailing dot from each rule, if present.
//  * Logs a warning if a rule contains '!' or '*.' other than at the beginning
//    of the rule.  (This also catches multiple ! or *. at the start of a rule.)
//  * Logs a warning if GURL reports a rule as invalid, but keeps the rule.
//  * Canonicalizes each rule's domain by converting it to a GURL and back.
//  * Adds explicit rules for true TLDs found in any rule.
//  * Marks entries in the file between "// ===BEGIN PRIVATE DOMAINS==="
//    and "// ===END PRIVATE DOMAINS===" as private.

#include <iostream>

#include "base/at_exit.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/memory_mapped_file.h"
#include "base/i18n/icu_util.h"
#include "base/logging.h"
#include "base/logging/logging_settings.h"
#include "base/process/memory.h"
#include "net/tools/tld_cleanup/tld_cleanup_util.h"

int main(int argc, const char* argv[]) {
  base::EnableTerminationOnHeapCorruption();

  // Manages the destruction of singletons.
  base::AtExitManager exit_manager;

  base::CommandLine::Init(argc, argv);
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  const base::CommandLine::StringVector args = command_line->GetArgs();
  if (args.size() != 2) {
    std::cerr << "Normalizes and verifies UTF-8 TLD data files\n";
    std::cerr << "Usage: " << argv[0]
#if ICU_UTIL_DATA_IMPL == ICU_UTIL_DATA_FILE
              << " --icu-data-file=<path>"
#endif
              << " <input_dat_file> <output_gperf_file>\n";
    return 1;
  }

  logging::LoggingSettings settings;
  settings.logging_dest =
      logging::LOG_TO_SYSTEM_DEBUG_LOG | logging::LOG_TO_STDERR;
  logging::InitLogging(settings);

#if ICU_UTIL_DATA_IMPL == ICU_UTIL_DATA_FILE
  // Load ICU data from an explicit path via InitializeICUWithFileDescriptor()
  // instead of InitializeICU() so the tool works in hermetic build sandboxes
  // where icudtl.dat is not adjacent to the executable, and avoids pulling in
  // PathService (and Linux XDG/symbolize deps omitted in AOSP Cronet builds).
  const base::FilePath icu_data_arg =
      command_line->GetSwitchValuePath("icu-data-file");
  if (icu_data_arg.empty()) {
    std::cerr << "Missing required --icu-data-file=<path> argument.\n";
    return 1;
  }
  const base::FilePath icu_data_path = base::MakeAbsoluteFilePath(icu_data_arg);
  if (icu_data_path.empty()) {
    LOG(ERROR) << "Failed to resolve ICU data file: " << icu_data_arg;
    return 1;
  }
  base::File icu_data_file(icu_data_path,
                           base::File::FLAG_OPEN | base::File::FLAG_READ);
  if (!icu_data_file.IsValid()) {
    LOG(ERROR) << "Failed to open ICU data file: " << icu_data_path;
    return 1;
  }
  CHECK(base::i18n::InitializeICUWithFileDescriptor(
      icu_data_file.TakePlatformFile(),
      base::MemoryMappedFile::Region::kWholeFile));
#else
  CHECK(base::i18n::InitializeICU());
#endif

  // Resolve relative paths (e.g. "../../net/..." from root_build_dir) since
  // base::ReadFileToString rejects paths with ".." components.
  const base::FilePath input_file =
      base::MakeAbsoluteFilePath(base::FilePath(args[0]));
  if (input_file.empty()) {
    LOG(ERROR) << "Failed to resolve input file: " << args[0];
    return 1;
  }
  base::FilePath output_file(args[1]);
  CHECK(base::CreateDirectory(output_file.DirName()));
  output_file = base::MakeAbsoluteFilePath(output_file.DirName())
                    .Append(output_file.BaseName());

  net::tld_cleanup::NormalizeResult result =
      net::tld_cleanup::NormalizeFile(input_file, output_file);
  if (result != net::tld_cleanup::NormalizeResult::kSuccess) {
    std::cerr << "Errors or warnings processing file.\n";
  }

  if (result == net::tld_cleanup::NormalizeResult::kError)
    return 1;
  return 0;
}
