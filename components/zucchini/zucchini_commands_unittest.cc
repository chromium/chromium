// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/zucchini_commands.h"

#include <stdint.h>

#include <sstream>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/raw_ref.h"
#include "build/build_config.h"
#include "components/zucchini/image_utils.h"
#include "components/zucchini/zucchini.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <winioctl.h>
#endif  // BUILDFLAG(IS_WIN)

namespace zucchini {
namespace {

using ::testing::AllOf;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

struct CommandResult {
  status::Code status;
  std::string out;
  std::string err;
};

// Runs `command` with `command_line` and `file_paths`, capturing stdout/stderr.
CommandResult RunCommand(CommandFunction command,
                         const base::CommandLine& command_line,
                         const std::vector<base::FilePath>& file_paths) {
  std::ostringstream out;
  std::ostringstream err;
  const status::Code status = command({
      .command_line = raw_ref(command_line),
      .file_paths = raw_ref(file_paths),
      .out = raw_ref(out),
      .err = raw_ref(err),
  });
  return {.status = status, .out = out.str(), .err = err.str()};
}

auto RejectedQuietlyWith(status::Code expected_status) {
  return AllOf(Field("status", &CommandResult::status, expected_status),
               Field("out", &CommandResult::out, IsEmpty()),
               Field("err", &CommandResult::err, IsEmpty()));
}

TEST(ZucchiniCommandsTest, DirectoryInputReturnsFileReadError) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath small_path = temp_dir.GetPath().AppendASCII("small");
  base::FilePath dir_path = temp_dir.GetPath().AppendASCII("dir");
  ASSERT_TRUE(base::WriteFile(small_path, std::vector<uint8_t>{0x42}));
  ASSERT_TRUE(base::CreateDirectory(dir_path));

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  const std::vector<base::FilePath> dir_only = {dir_path};
  const std::vector<base::FilePath> dir_old = {dir_path, small_path};
  const std::vector<base::FilePath> dir_new = {small_path, dir_path};

  EXPECT_THAT(RunCommand(&MainRead, command_line, dir_only),
              RejectedQuietlyWith(status::kStatusFileReadError));
  EXPECT_THAT(RunCommand(&MainDetect, command_line, dir_only),
              RejectedQuietlyWith(status::kStatusFileReadError));
  EXPECT_THAT(RunCommand(&MainMatch, command_line, dir_old),
              RejectedQuietlyWith(status::kStatusFileReadError));
  EXPECT_THAT(RunCommand(&MainMatch, command_line, dir_new),
              RejectedQuietlyWith(status::kStatusFileReadError));
  EXPECT_THAT(RunCommand(&MainSuffixArray, command_line, dir_only),
              RejectedQuietlyWith(status::kStatusFileReadError));
  EXPECT_THAT(RunCommand(&MainCrc32, command_line, dir_only),
              RejectedQuietlyWith(status::kStatusFileReadError));
}

TEST(ZucchiniCommandsTest, MainCrc32AcceptsValidSmallFile) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath small_path = temp_dir.GetPath().AppendASCII("small");
  ASSERT_TRUE(base::WriteFile(small_path, std::vector<uint8_t>{0x42, 0x43}));

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  const CommandResult result =
      RunCommand(&MainCrc32, command_line, {small_path});
  EXPECT_EQ(status::kStatusSuccess, result.status);
  EXPECT_THAT(result.out, Not(IsEmpty()));
  EXPECT_THAT(result.err, IsEmpty());
}

TEST(ZucchiniCommandsTest, MainSuffixArrayAcceptsValidSmallFile) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath small_path = temp_dir.GetPath().AppendASCII("small");
  ASSERT_TRUE(base::WriteFile(small_path, std::vector<uint8_t>{0x42, 0x43}));

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  const CommandResult result =
      RunCommand(&MainSuffixArray, command_line, {small_path});
  EXPECT_EQ(status::kStatusSuccess, result.status);
  EXPECT_THAT(result.out, IsEmpty());
  EXPECT_THAT(result.err, IsEmpty());
}

TEST(ZucchiniCommandsTest, MainDetectAcceptsValidSmallFile) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath small_path = temp_dir.GetPath().AppendASCII("small");
  ASSERT_TRUE(base::WriteFile(small_path, std::vector<uint8_t>{0x42, 0x43}));

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  const CommandResult result =
      RunCommand(&MainDetect, command_line, {small_path});
  EXPECT_EQ(status::kStatusSuccess, result.status);
  EXPECT_THAT(result.out, Not(IsEmpty()));
  EXPECT_THAT(result.err, IsEmpty());
}

TEST(ZucchiniCommandsTest, MainMatchAcceptsValidSmallFile) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath small_path = temp_dir.GetPath().AppendASCII("small");
  ASSERT_TRUE(base::WriteFile(small_path, std::vector<uint8_t>{0x42, 0x43}));

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  const CommandResult result =
      RunCommand(&MainMatch, command_line, {small_path, small_path});
  EXPECT_EQ(status::kStatusSuccess, result.status);
  EXPECT_THAT(result.out, Not(IsEmpty()));
  EXPECT_THAT(result.err, IsEmpty());
}

TEST(ZucchiniCommandsTest, MainReadPassesSizeCheckOnSmallNonExecutable) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath small_path = temp_dir.GetPath().AppendASCII("small");
  ASSERT_TRUE(base::WriteFile(small_path, std::vector<uint8_t>{0x42, 0x43}));

  // A non-executable small file passes size validation and reaches
  // `ReadReferences()`, which reports it as unrecognized on `out`.
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  const CommandResult result =
      RunCommand(&MainRead, command_line, {small_path});
  EXPECT_EQ(status::kStatusInvalidOldImage, result.status);
  EXPECT_THAT(result.out, HasSubstr("not recognized as executable"));
  EXPECT_THAT(result.err, Not(IsEmpty()));
}

class ZucchiniCommandsOversizedFileTest
    : public testing::TestWithParam<int64_t> {};

TEST_P(ZucchiniCommandsOversizedFileTest, CommandsRejectOversizedFiles) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath small_path = temp_dir.GetPath().AppendASCII("small");
  base::FilePath oversized_path = temp_dir.GetPath().AppendASCII("oversized");
  ASSERT_TRUE(base::WriteFile(small_path, std::vector<uint8_t>{0x42}));

  const int64_t oversized_file_size = GetParam();
  base::File oversized_file(oversized_path, base::File::FLAG_CREATE_ALWAYS |
                                                base::File::FLAG_READ |
                                                base::File::FLAG_WRITE);
  ASSERT_TRUE(oversized_file.IsValid());
#if BUILDFLAG(IS_WIN)
  DWORD bytes_returned = 0;
  if (!::DeviceIoControl(oversized_file.GetPlatformFile(), FSCTL_SET_SPARSE,
                         nullptr, 0, nullptr, 0, &bytes_returned, nullptr)) {
    GTEST_SKIP() << "Filesystem does not support sparse files.";
  }
#endif  // BUILDFLAG(IS_WIN)
  if (!oversized_file.SetLength(oversized_file_size)) {
    GTEST_SKIP() << "Could not extend the file to " << oversized_file_size
                 << " bytes.";
  }
  oversized_file.Close();

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  base::CommandLine imposed_command_line(base::CommandLine::NO_PROGRAM);
  imposed_command_line.AppendSwitchASCII("impose", "0+1=0+1");

  const std::vector<base::FilePath> oversized_only = {oversized_path};
  const std::vector<base::FilePath> oversized_old = {oversized_path,
                                                     small_path};
  const std::vector<base::FilePath> oversized_new = {small_path,
                                                     oversized_path};
  const std::vector<base::FilePath> both_oversized = {oversized_path,
                                                      oversized_path};

  EXPECT_THAT(RunCommand(&MainRead, command_line, oversized_only),
              RejectedQuietlyWith(status::kStatusInvalidOldImage));
  EXPECT_THAT(RunCommand(&MainDetect, command_line, oversized_only),
              RejectedQuietlyWith(status::kStatusInvalidOldImage));
  EXPECT_THAT(RunCommand(&MainSuffixArray, command_line, oversized_only),
              RejectedQuietlyWith(status::kStatusInvalidOldImage));

  for (const base::CommandLine* cmd : {&command_line, &imposed_command_line}) {
    EXPECT_THAT(RunCommand(&MainMatch, *cmd, oversized_old),
                RejectedQuietlyWith(status::kStatusInvalidOldImage));
    EXPECT_THAT(RunCommand(&MainMatch, *cmd, oversized_new),
                RejectedQuietlyWith(status::kStatusInvalidNewImage));
    EXPECT_THAT(RunCommand(&MainMatch, *cmd, both_oversized),
                RejectedQuietlyWith(status::kStatusInvalidOldImage));
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         ZucchiniCommandsOversizedFileTest,
                         testing::Values(int64_t{kOffsetBound} + 1,
                                         int64_t{1} << 32,
                                         (int64_t{1} << 32) + 4096));

}  // namespace
}  // namespace zucchini
