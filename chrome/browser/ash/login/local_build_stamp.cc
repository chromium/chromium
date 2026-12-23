// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/local_build_stamp.h"

#include <string>
#include <string_view>

#include "base/base_paths.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"

namespace ash {

std::string ReadLocalBuildStamp(const std::string& source) {
  // `deploy_chrome` keeps the modification time of the binary when it copies
  // the binary to a device, with or without `--nostrip`.
  base::FilePath binary;
  base::File::Info info;
  if (!base::PathService::Get(base::FILE_EXE, &binary) ||
      !base::GetFileInfo(binary, &info)) {
    return FormatLocalBuildStamp(base::Time(), source);
  }
  return FormatLocalBuildStamp(info.last_modified, source);
}

std::string FormatLocalBuildStamp(base::Time link_time,
                                  std::string_view source) {
  std::string time_text = "unknown time";
  if (!link_time.is_null()) {
    base::Time::Exploded time;
    link_time.UTCExplode(&time);
    time_text = base::StringPrintf("%04d-%02d-%02d %02d:%02d UTC", time.year,
                                   time.month, time.day_of_month, time.hour,
                                   time.minute);
  }
  return base::StrCat({"Local build: ", time_text, " | ", source});
}

}  // namespace ash
