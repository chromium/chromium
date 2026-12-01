// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This command-line program converts an effective-TLD data file in UTF-8 from
// the format provided by Mozilla to the format expected by Chrome. This program
// generates an intermediate gperf-formatted file which is then consumed by
// make_dafsa.py to generate a compact lookup table, avoiding initialization
// overhead at runtime.
//
// Usage: tld_cleanup <input_dat_file> <output_gperf_file>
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
#include "base/files/file_path.h"
#include "base/files/file_util.h"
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
  const base::CommandLine::StringVector args =
      base::CommandLine::ForCurrentProcess()->GetArgs();
  if (args.size() != 2) {
    std::cerr << "Normalizes and verifies UTF-8 TLD data files\n";
    std::cerr << "Usage: " << argv[0]
              << " <input_dat_file> <output_gperf_file>\n";
    return 1;
  }

  logging::LoggingSettings settings;
  settings.logging_dest =
      logging::LOG_TO_SYSTEM_DEBUG_LOG | logging::LOG_TO_STDERR;
  logging::InitLogging(settings);

  CHECK(base::i18n::InitializeICU());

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
