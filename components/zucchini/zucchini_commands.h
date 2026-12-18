// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ZUCCHINI_ZUCCHINI_COMMANDS_H_
#define COMPONENTS_ZUCCHINI_ZUCCHINI_COMMANDS_H_

#include <iosfwd>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/raw_ref.h"
#include "components/zucchini/zucchini.h"

// Zucchini commands and tools that can be invoked from command-line.

namespace base {

class CommandLine;

}  // namespace base

namespace zucchini {

// Aggregated parameter for Main*() functions, to simplify interface.
struct MainParams {
  const raw_ref<const base::CommandLine> command_line;
  const raw_ref<const std::vector<base::FilePath>> file_paths;
  const raw_ref<std::ostream> out;
  const raw_ref<std::ostream> err;
};

// Signature of a Zucchini Command Function.
using CommandFunction = status::Code (*)(MainParams);

// Command Function: Patch generation.
status::Code MainGen(MainParams params);

// Command Function: Patch application.
status::Code MainApply(MainParams params);

// Command Function: Verify patch format and compatibility.
status::Code MainVerify(MainParams params);

// Command Function: Print Zucchini version and supported architectures.
status::Code MainInfo(MainParams params);

// Command Function: Read and dump references from an executable.
status::Code MainRead(MainParams params);

// Command Function: Scan an archive file and detect executables.
status::Code MainDetect(MainParams params);

// Command Function: Scan two archive files and match detected executables.
status::Code MainMatch(MainParams params);

// Command Function: Compute CRC-32 of a file.
status::Code MainCrc32(MainParams params);

// Command Function: Compute suffix array of a file.
status::Code MainSuffixArray(MainParams params);

}  // namespace zucchini

#endif  // COMPONENTS_ZUCCHINI_ZUCCHINI_COMMANDS_H_
