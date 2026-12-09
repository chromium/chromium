// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/public/cpp/perfetto/perfetto_file_util.h"

#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/numerics/safe_conversions.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace tracing {
namespace {

// On Windows, a descriptor in text mode would rewrite these line breaks.
constexpr std::string_view kTraceBytes = "a\nb\r\nc";

int WriteToDescriptor(int fd, std::string_view bytes) {
#if BUILDFLAG(IS_WIN)
  return _write(fd, bytes.data(),
                base::checked_cast<unsigned int>(bytes.size()));
#else
  return base::checked_cast<int>(write(fd, bytes.data(), bytes.size()));
#endif
}

class PerfettoFileUtilTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    path_ = temp_dir_.GetPath().AppendASCII("trace");
  }

  base::File CreateTraceFile() {
    return base::File(path_,
                      base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  }

  std::string ReadTraceFile() {
    std::string contents;
    EXPECT_TRUE(base::ReadFileToString(path_, &contents));
    return contents;
  }

 private:
  base::ScopedTempDir temp_dir_;
  base::FilePath path_;
};

TEST_F(PerfettoFileUtilTest, ToPerfettoScopedFileWritesBytesUnchanged) {
  perfetto::base::ScopedFile fd = ToPerfettoScopedFile(CreateTraceFile());
  ASSERT_TRUE(fd);
  ASSERT_EQ(WriteToDescriptor(fd.get(), kTraceBytes),
            base::checked_cast<int>(kTraceBytes.size()));
  fd.reset();

  EXPECT_EQ(ReadTraceFile(), kTraceBytes);
}

TEST_F(PerfettoFileUtilTest, FromPerfettoScopedFileOutlivesDescriptor) {
  base::File file =
      FromPerfettoScopedFile(ToPerfettoScopedFile(CreateTraceFile()));
  ASSERT_TRUE(file.IsValid());
  ASSERT_TRUE(file.WriteAtCurrentPosAndCheck(base::as_byte_span(kTraceBytes)));
  file.Close();

  EXPECT_EQ(ReadTraceFile(), kTraceBytes);
}

TEST_F(PerfettoFileUtilTest, InvalidFileGivesInvalidDescriptor) {
  EXPECT_FALSE(ToPerfettoScopedFile(base::File()));
}

TEST_F(PerfettoFileUtilTest, InvalidDescriptorGivesInvalidFile) {
  EXPECT_FALSE(FromPerfettoScopedFile(perfetto::base::ScopedFile()).IsValid());
}

}  // namespace
}  // namespace tracing
