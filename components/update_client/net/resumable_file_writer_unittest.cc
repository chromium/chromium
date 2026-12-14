// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/net/resumable_file_writer.h"

#include <string>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "build/build_config.h"
#include "components/update_client/network.h"
#include "net/base/net_errors.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace update_client {
namespace {

class ResumableFileWriterTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  base::FilePath PartPath() const {
    return temp_dir_.GetPath().Append(FILE_PATH_LITERAL("payload.part"));
  }

  base::ScopedTempDir temp_dir_;
};

TEST_F(ResumableFileWriterTest, OpenForAppendMissingFile) {
  ResumableFileWriter writer(PartPath());
  const NetworkFetcher::ResumableDownloadResult result =
      writer.OpenForAppend(/*expected_offset=*/5);
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(ResumableFileWriterTest, OpenForAppendLengthMismatch) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "abc"));
  ResumableFileWriter writer(PartPath());
  const NetworkFetcher::ResumableDownloadResult result =
      writer.OpenForAppend(/*expected_offset=*/5);
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(ResumableFileWriterTest, OpenForAppendAppendsAndReportsNewBytesOnly) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix-"));
  ResumableFileWriter writer(PartPath());
  EXPECT_EQ(net::OK, writer.OpenForAppend(/*expected_offset=*/7).net_error);

  const NetworkFetcher::ResumableDownloadResult write_result =
      writer.WriteChunk("world");
  EXPECT_EQ(net::OK, write_result.net_error);
  EXPECT_EQ(5, write_result.content_size);

  const NetworkFetcher::ResumableDownloadResult close_result =
      writer.FlushAndClose(ResumableFileWriter::CloseReason::kSuccess);
  EXPECT_EQ(net::OK, close_result.net_error);
  EXPECT_EQ(5, close_result.content_size);

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("prefix-world", contents);
}

TEST_F(ResumableFileWriterTest, OpenForTruncateReplacesExistingFile) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "stale-prefix"));
  ResumableFileWriter writer(PartPath());
  EXPECT_EQ(net::OK, writer.OpenForTruncate().net_error);
  EXPECT_EQ(net::OK, writer.WriteChunk("fresh").net_error);

  const NetworkFetcher::ResumableDownloadResult close_result =
      writer.FlushAndClose(ResumableFileWriter::CloseReason::kSuccess);
  EXPECT_EQ(net::OK, close_result.net_error);
  EXPECT_EQ(5, close_result.content_size);

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("fresh", contents);
}

TEST_F(ResumableFileWriterTest,
       FlushAndCloseDeletesEmptyTruncatedFileOnlyOnFailure) {
  {
    ResumableFileWriter empty_success(PartPath());
    EXPECT_EQ(net::OK, empty_success.OpenForTruncate().net_error);
    EXPECT_EQ(
        net::OK,
        empty_success.FlushAndClose(ResumableFileWriter::CloseReason::kSuccess)
            .net_error);
    EXPECT_TRUE(base::PathExists(PartPath()));
  }

  ASSERT_TRUE(base::DeleteFile(PartPath()));
  {
    ResumableFileWriter empty_failure(PartPath());
    EXPECT_EQ(net::OK, empty_failure.OpenForTruncate().net_error);
    EXPECT_EQ(net::OK, empty_failure
                           .FlushAndClose(
                               ResumableFileWriter::CloseReason::kRequestFailed)
                           .net_error);
    EXPECT_FALSE(base::PathExists(PartPath()));
  }

  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  {
    ResumableFileWriter append_failure(PartPath());
    EXPECT_EQ(net::OK,
              append_failure.OpenForAppend(/*expected_offset=*/6).net_error);
    EXPECT_EQ(net::OK, append_failure
                           .FlushAndClose(
                               ResumableFileWriter::CloseReason::kRequestFailed)
                           .net_error);
    EXPECT_TRUE(base::PathExists(PartPath()));
  }
}

TEST_F(ResumableFileWriterTest, VerifyFileLength) {
  {
    ResumableFileWriter missing(PartPath());
    const NetworkFetcher::ResumableDownloadResult result =
        missing.VerifyFileLength(/*expected_offset=*/6);
    EXPECT_EQ(net::ERR_FILE_NOT_FOUND, result.net_error);
    EXPECT_TRUE(result.invalidate_partial_file);
  }

  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  {
    ResumableFileWriter match(PartPath());
    const NetworkFetcher::ResumableDownloadResult result =
        match.VerifyFileLength(/*expected_offset=*/6);
    EXPECT_EQ(net::OK, result.net_error);
    EXPECT_FALSE(result.invalidate_partial_file);
  }
  {
    ResumableFileWriter mismatch(PartPath());
    const NetworkFetcher::ResumableDownloadResult result =
        mismatch.VerifyFileLength(/*expected_offset=*/10);
    EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
    EXPECT_TRUE(result.invalidate_partial_file);
  }
}

TEST_F(ResumableFileWriterTest, WriteChunkWithoutOpenFails) {
  ResumableFileWriter writer(PartPath());
  const NetworkFetcher::ResumableDownloadResult result =
      writer.WriteChunk("data");
  EXPECT_EQ(net::ERR_UNEXPECTED, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
  EXPECT_EQ(net::ERR_UNEXPECTED,
            writer.FlushAndClose(ResumableFileWriter::CloseReason::kSuccess)
                .net_error);
}

TEST_F(ResumableFileWriterTest, WriteAfterCloseAndRepeatedCloseAreSafe) {
  ResumableFileWriter writer(PartPath());
  ASSERT_EQ(net::OK, writer.OpenForTruncate().net_error);
  const NetworkFetcher::ResumableDownloadResult first_close =
      writer.FlushAndClose(ResumableFileWriter::CloseReason::kSuccess);
  EXPECT_EQ(net::OK, first_close.net_error);
  EXPECT_EQ(0, first_close.content_size);
  EXPECT_TRUE(base::PathExists(PartPath()));

  // Calling FlushAndClose again with kRequestFailed must not delete the
  // already-closed empty file.
  const NetworkFetcher::ResumableDownloadResult second_close =
      writer.FlushAndClose(ResumableFileWriter::CloseReason::kRequestFailed);
  EXPECT_EQ(net::OK, second_close.net_error);
  EXPECT_EQ(0, second_close.content_size);
  EXPECT_TRUE(base::PathExists(PartPath()));

  const NetworkFetcher::ResumableDownloadResult write_after_close =
      writer.WriteChunk("late");
  EXPECT_EQ(net::ERR_UNEXPECTED, write_after_close.net_error);
  EXPECT_TRUE(write_after_close.invalidate_partial_file);
  EXPECT_EQ(net::ERR_UNEXPECTED,
            writer.FlushAndClose(ResumableFileWriter::CloseReason::kSuccess)
                .net_error);
}

TEST_F(ResumableFileWriterTest,
       StickyErrorPreservedAcrossMethodsAndDoubleOpen) {
  {
    ResumableFileWriter writer(PartPath());
    const NetworkFetcher::ResumableDownloadResult first_error =
        writer.OpenForAppend(/*expected_offset=*/5);
    EXPECT_EQ(net::ERR_FILE_NOT_FOUND, first_error.net_error);

    ASSERT_TRUE(base::WriteFile(PartPath(), "abcde"));
    EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
              writer.OpenForAppend(/*expected_offset=*/5).net_error);
    EXPECT_EQ(net::ERR_FILE_NOT_FOUND, writer.OpenForTruncate().net_error);
    EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
              writer.VerifyFileLength(/*expected_offset=*/5).net_error);
    EXPECT_EQ(net::ERR_FILE_NOT_FOUND, writer.WriteChunk("x").net_error);
    EXPECT_EQ(
        net::ERR_FILE_NOT_FOUND,
        writer.FlushAndClose(ResumableFileWriter::CloseReason::kRequestFailed)
            .net_error);
    EXPECT_TRUE(base::PathExists(PartPath()));
  }

  // Opening twice latches ERR_UNEXPECTED without corrupting `is_append_`
  // cleanup behavior on FlushAndClose().
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  {
    ResumableFileWriter writer(PartPath());
    ASSERT_EQ(net::OK, writer.OpenForAppend(/*expected_offset=*/6).net_error);
    const NetworkFetcher::ResumableDownloadResult second_open =
        writer.OpenForTruncate();
    EXPECT_EQ(net::ERR_UNEXPECTED, second_open.net_error);
    EXPECT_TRUE(second_open.invalidate_partial_file);
    EXPECT_EQ(
        net::ERR_UNEXPECTED,
        writer.FlushAndClose(ResumableFileWriter::CloseReason::kRequestFailed)
            .net_error);
    EXPECT_TRUE(base::PathExists(PartPath()));
  }
}

TEST_F(ResumableFileWriterTest, NegativeExpectedOffsetRejected) {
  ResumableFileWriter append_writer(PartPath());
  const NetworkFetcher::ResumableDownloadResult append_result =
      append_writer.OpenForAppend(/*expected_offset=*/-1);
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, append_result.net_error);
  EXPECT_TRUE(append_result.invalidate_partial_file);

  ResumableFileWriter verify_writer(PartPath());
  const NetworkFetcher::ResumableDownloadResult verify_result =
      verify_writer.VerifyFileLength(/*expected_offset=*/-1);
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, verify_result.net_error);
  EXPECT_TRUE(verify_result.invalidate_partial_file);
}

TEST_F(ResumableFileWriterTest, OpenForTruncateFailureDoesNotDeletePath) {
  {
    ResumableFileWriter missing_parent(
        temp_dir_.GetPath()
            .Append(FILE_PATH_LITERAL("missing_dir"))
            .Append(FILE_PATH_LITERAL("part")));
    const NetworkFetcher::ResumableDownloadResult open_result =
        missing_parent.OpenForTruncate();
    EXPECT_NE(net::OK, open_result.net_error);
    EXPECT_TRUE(open_result.invalidate_partial_file);
    EXPECT_EQ(
        open_result.net_error,
        missing_parent
            .FlushAndClose(ResumableFileWriter::CloseReason::kRequestFailed)
            .net_error);
  }

  ASSERT_TRUE(base::CreateDirectory(PartPath()));
  {
    ResumableFileWriter dir_collision(PartPath());
    const NetworkFetcher::ResumableDownloadResult open_result =
        dir_collision.OpenForTruncate();
    EXPECT_NE(net::OK, open_result.net_error);
    EXPECT_TRUE(open_result.invalidate_partial_file);
    EXPECT_EQ(
        open_result.net_error,
        dir_collision
            .FlushAndClose(ResumableFileWriter::CloseReason::kRequestFailed)
            .net_error);
    EXPECT_TRUE(base::DirectoryExists(PartPath()));
  }
}

TEST_F(ResumableFileWriterTest,
       MultipleChunksAndNonEmptyFailedTruncatePreserved) {
  ResumableFileWriter writer(PartPath());
  ASSERT_EQ(net::OK, writer.OpenForTruncate().net_error);

  const NetworkFetcher::ResumableDownloadResult empty_write =
      writer.WriteChunk("");
  EXPECT_EQ(net::OK, empty_write.net_error);
  EXPECT_EQ(0, empty_write.content_size);

  const NetworkFetcher::ResumableDownloadResult first_write =
      writer.WriteChunk("hello ");
  EXPECT_EQ(net::OK, first_write.net_error);
  EXPECT_EQ(6, first_write.content_size);

  const NetworkFetcher::ResumableDownloadResult second_write =
      writer.WriteChunk("world");
  EXPECT_EQ(net::OK, second_write.net_error);
  EXPECT_EQ(11, second_write.content_size);

  const NetworkFetcher::ResumableDownloadResult close_result =
      writer.FlushAndClose(ResumableFileWriter::CloseReason::kRequestFailed);
  EXPECT_EQ(net::OK, close_result.net_error);
  EXPECT_EQ(11, close_result.content_size);

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("hello world", contents);
}

TEST_F(ResumableFileWriterTest, RejectsDirectoryForVerifyAndAppend) {
  ASSERT_TRUE(base::CreateDirectory(PartPath()));
  base::File::Info dir_info;
  ASSERT_TRUE(base::GetFileInfo(PartPath(), &dir_info));
  ASSERT_TRUE(dir_info.is_directory);

  {
    ResumableFileWriter verify_writer(PartPath());
    const NetworkFetcher::ResumableDownloadResult result =
        verify_writer.VerifyFileLength(dir_info.size);
    EXPECT_EQ(net::ERR_ACCESS_DENIED, result.net_error);
    EXPECT_TRUE(result.invalidate_partial_file);
  }
  {
    ResumableFileWriter append_writer(PartPath());
    const NetworkFetcher::ResumableDownloadResult result =
        append_writer.OpenForAppend(dir_info.size);
    EXPECT_EQ(net::ERR_ACCESS_DENIED, result.net_error);
    EXPECT_TRUE(result.invalidate_partial_file);
  }
}

#if BUILDFLAG(IS_POSIX)
TEST_F(ResumableFileWriterTest, RejectsSymlinkWithoutModifyingTarget) {
  const base::FilePath target =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("target"));
  ASSERT_TRUE(base::WriteFile(target, "prefix"));
  ASSERT_TRUE(base::CreateSymbolicLink(target, PartPath()));

  {
    ResumableFileWriter verify_writer(PartPath());
    const NetworkFetcher::ResumableDownloadResult result =
        verify_writer.VerifyFileLength(/*expected_offset=*/6);
    EXPECT_NE(net::OK, result.net_error);
    EXPECT_TRUE(result.invalidate_partial_file);
  }
  {
    ResumableFileWriter append_writer(PartPath());
    const NetworkFetcher::ResumableDownloadResult result =
        append_writer.OpenForAppend(/*expected_offset=*/6);
    EXPECT_NE(net::OK, result.net_error);
    EXPECT_TRUE(result.invalidate_partial_file);
  }
  {
    ResumableFileWriter truncate_writer(PartPath());
    const NetworkFetcher::ResumableDownloadResult result =
        truncate_writer.OpenForTruncate();
    EXPECT_NE(net::OK, result.net_error);
    EXPECT_TRUE(result.invalidate_partial_file);
  }

  std::string target_contents;
  ASSERT_TRUE(base::ReadFileToString(target, &target_contents));
  EXPECT_EQ("prefix", target_contents);
}
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace
}  // namespace update_client
