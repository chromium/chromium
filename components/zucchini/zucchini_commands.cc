// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/zucchini_commands.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/types/expected.h"
#include "components/zucchini/buffer_view.h"
#include "components/zucchini/crc32.h"
#include "components/zucchini/encoded_view.h"
#include "components/zucchini/image_index.h"
#include "components/zucchini/image_utils.h"
#include "components/zucchini/io_utils.h"
#include "components/zucchini/mapped_file.h"
#include "components/zucchini/suffix_array.h"
#include "components/zucchini/zucchini.h"
#include "components/zucchini/zucchini_integration.h"
#include "components/zucchini/zucchini_tools.h"

namespace {

using ::zucchini::status::kStatusFileReadError;
using ::zucchini::status::kStatusInvalidNewImage;
using ::zucchini::status::kStatusInvalidOldImage;
using ::zucchini::status::kStatusSuccess;

/******** Command-line Switches ********/

constexpr char kSwitchDump[] = "dump";
constexpr char kSwitchImpose[] = "impose";
constexpr char kSwitchKeep[] = "keep";
constexpr char kSwitchRaw[] = "raw";
constexpr char kSwitchStartScanAt[] = "start-scan-at";

using MappedFileReaderResult =
    base::expected<std::unique_ptr<zucchini::MappedFileReader>,
                   zucchini::status::Code>;

constexpr uint32_t kReadFlags = base::File::FLAG_OPEN | base::File::FLAG_READ |
                                base::File::FLAG_WIN_SHARE_DELETE;

// Maps `file` for reading, or logs an error with `path` and returns
// `kStatusFileReadError` on failure.
MappedFileReaderResult MapOpenedFile(base::File file,
                                     const base::FilePath& path) {
  auto reader = std::make_unique<zucchini::MappedFileReader>(std::move(file));
  if (reader->HasError()) {
    LOG(ERROR) << "Error reading file " << path.value() << ": "
               << reader->error();
    return base::unexpected(kStatusFileReadError);
  }
  return reader;
}

// Opens and maps `path` without a Zucchini image size bound.
MappedFileReaderResult OpenMappedFile(const base::FilePath& path) {
  return MapOpenedFile(base::File(path, kReadFlags), path);
}

// Opens and maps `path`, returning `invalid_status` if the file exceeds
// `kOffsetBound` before or after mapping.
MappedFileReaderResult OpenMappedImageFile(
    const base::FilePath& path,
    std::string_view label,
    zucchini::status::Code invalid_status) {
  base::File file(path, kReadFlags);
  base::File::Info info;
  // Check before mapping so >4 GiB files fail cleanly on 32-bit builds, and
  // recheck the mapped size below for TOCTOU safety.
  if (file.IsValid() && file.GetInfo(&info) && !info.is_directory &&
      info.size >= 0 &&
      !zucchini::IsImageSizeValid(static_cast<uint64_t>(info.size), label)) {
    return base::unexpected(invalid_status);
  }
  MappedFileReaderResult reader = MapOpenedFile(std::move(file), path);
  if (!reader.has_value()) {
    return reader;
  }
  if (!zucchini::IsImageSizeValid((*reader)->region().size(), label)) {
    return base::unexpected(invalid_status);
  }
  return reader;
}

zucchini::GenerateOptions ReadGenerateOptions(const MainParams& params) {
  zucchini::GenerateOptions options{
      .imposed_matches =
          params.command_line->GetSwitchValueASCII(kSwitchImpose),
      .is_raw = params.command_line->HasSwitch(kSwitchRaw),
  };
  if (params.command_line->HasSwitch(kSwitchStartScanAt)) {
    const std::string s =
        params.command_line->GetSwitchValueASCII(kSwitchStartScanAt);
    std::istringstream(s) >> options.start_scan_at;
  }
  return options;
}

}  // namespace

/******** Various Main*() functions ********/

zucchini::status::Code MainGen(MainParams params) {
  zucchini::GenerateOptions options = ReadGenerateOptions(params);
  CHECK_EQ(3U, params.file_paths->size());
  return zucchini::Generate((*params.file_paths)[0], (*params.file_paths)[1],
                            (*params.file_paths)[2], options,
                            params.command_line->HasSwitch(kSwitchKeep));
}

zucchini::status::Code MainApply(MainParams params) {
  CHECK_EQ(3U, params.file_paths->size());
  return zucchini::Apply((*params.file_paths)[0], (*params.file_paths)[1],
                         (*params.file_paths)[2],
                         params.command_line->HasSwitch(kSwitchKeep));
}

zucchini::status::Code MainVerify(MainParams params) {
  CHECK_EQ(1U, params.file_paths->size());
  return zucchini::VerifyPatch((*params.file_paths)[0]);
}

zucchini::status::Code MainInfo(MainParams params) {
  CHECK_EQ(0U, params.file_paths->size());
  zucchini::PrintInfo(*params.out);
  return kStatusSuccess;
}

zucchini::status::Code MainRead(MainParams params) {
  CHECK_EQ(1U, params.file_paths->size());
  MappedFileReaderResult input = OpenMappedImageFile(
      (*params.file_paths)[0], "image", kStatusInvalidOldImage);
  if (!input.has_value()) {
    return input.error();
  }

  bool do_dump = params.command_line->HasSwitch(kSwitchDump);
  zucchini::status::Code status =
      zucchini::ReadReferences((*input)->region(), do_dump, *params.out);
  if (status != kStatusSuccess) {
    *params.err << "Fatal error found when dumping references." << std::endl;
  }
  return status;
}

zucchini::status::Code MainDetect(MainParams params) {
  zucchini::GenerateOptions options = ReadGenerateOptions(params);
  CHECK_EQ(1U, params.file_paths->size());
  MappedFileReaderResult input = OpenMappedImageFile(
      (*params.file_paths)[0], "image", kStatusInvalidOldImage);
  if (!input.has_value()) {
    return input.error();
  }

  std::vector<zucchini::ConstBufferView> sub_image_list;
  zucchini::status::Code result = zucchini::DetectAll(
      (*input)->region(), options, *params.out, &sub_image_list);
  if (result != kStatusSuccess) {
    *params.err << "Fatal error found when detecting executables." << std::endl;
  }
  return result;
}

zucchini::status::Code MainMatch(MainParams params) {
  zucchini::GenerateOptions options = ReadGenerateOptions(params);
  CHECK_EQ(2U, params.file_paths->size());
  MappedFileReaderResult old_image = OpenMappedImageFile(
      (*params.file_paths)[0], "old_file", kStatusInvalidOldImage);
  if (!old_image.has_value()) {
    return old_image.error();
  }
  MappedFileReaderResult new_image = OpenMappedImageFile(
      (*params.file_paths)[1], "new_file", kStatusInvalidNewImage);
  if (!new_image.has_value()) {
    return new_image.error();
  }

  zucchini::status::Code status = zucchini::MatchAll(
      (*old_image)->region(), (*new_image)->region(), options, *params.out);
  if (status != kStatusSuccess) {
    *params.err << "Fatal error found when matching executables." << std::endl;
  }
  return status;
}

zucchini::status::Code MainCrc32(MainParams params) {
  CHECK_EQ(1U, params.file_paths->size());
  MappedFileReaderResult input = OpenMappedFile((*params.file_paths)[0]);
  if (!input.has_value()) {
    return input.error();
  }

  uint32_t crc = zucchini::CalculateCrc32((*input)->region());
  *params.out << "CRC32: " << zucchini::AsHex<8>(crc) << std::endl;
  return kStatusSuccess;
}

zucchini::status::Code MainSuffixArray(MainParams params) {
  CHECK_EQ(1U, params.file_paths->size());
  MappedFileReaderResult input = OpenMappedImageFile(
      (*params.file_paths)[0], "image", kStatusInvalidOldImage);
  if (!input.has_value()) {
    return input.error();
  }

  zucchini::ImageIndex image_index((*input)->region());
  zucchini::EncodedView view_raw(image_index);
  zucchini::MakeSuffixArray<zucchini::InducedSuffixSort>(view_raw, size_t{256});
  return kStatusSuccess;
}
