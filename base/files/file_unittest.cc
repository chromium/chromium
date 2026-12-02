// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/files/file.h"

#include <stdint.h>

#include <array>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/memory_mapped_file.h"
#include "base/files/scoped_temp_dir.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/gtest_util.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/perfetto/include/perfetto/test/traced_value_test_support.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/files/file_android.h"
#include "base/test/android/content_uri_test_utils.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_POSIX)
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/environment.h"
#include "base/strings/utf_string_conversions.h"
#endif  // BUILDFLAG(IS_WIN)

namespace base {

TEST(FileTest, Create) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("create_file_1");

  {
    // Don't create a File at all.
    File file;
    EXPECT_FALSE(file.IsValid());
    EXPECT_EQ(File::FILE_ERROR_FAILED, file.error_details());

    File file2(File::FILE_ERROR_TOO_MANY_OPENED);
    EXPECT_FALSE(file2.IsValid());
    EXPECT_EQ(File::FILE_ERROR_TOO_MANY_OPENED, file2.error_details());
  }

  {
    // Open a file that doesn't exist.
    File file(file_path, File::FLAG_OPEN | File::FLAG_READ);
    EXPECT_FALSE(file.IsValid());
    EXPECT_EQ(File::FILE_ERROR_NOT_FOUND, file.error_details());
    EXPECT_EQ(File::FILE_ERROR_NOT_FOUND, File::GetLastFileError());
  }

  {
    // Open or create a file.
    File file(file_path, File::FLAG_OPEN_ALWAYS | File::FLAG_READ);
    EXPECT_TRUE(file.IsValid());
    EXPECT_TRUE(file.created());
    EXPECT_EQ(File::FILE_OK, file.error_details());
  }

  {
    // Open an existing file.
    File file(file_path, File::FLAG_OPEN | File::FLAG_READ);
    EXPECT_TRUE(file.IsValid());
    EXPECT_FALSE(file.created());
    EXPECT_EQ(File::FILE_OK, file.error_details());

    // This time verify closing the file.
    file.Close();
    EXPECT_FALSE(file.IsValid());
  }

  {
    // Open an existing file through Initialize
    File file;
    file.Initialize(file_path, File::FLAG_OPEN | File::FLAG_READ);
    EXPECT_TRUE(file.IsValid());
    EXPECT_FALSE(file.created());
    EXPECT_EQ(File::FILE_OK, file.error_details());

    // This time verify closing the file.
    file.Close();
    EXPECT_FALSE(file.IsValid());
  }

  {
    // Create a file that exists.
    File file(file_path, File::FLAG_CREATE | File::FLAG_READ);
    EXPECT_FALSE(file.IsValid());
    EXPECT_FALSE(file.created());
    EXPECT_EQ(File::FILE_ERROR_EXISTS, file.error_details());
    EXPECT_EQ(File::FILE_ERROR_EXISTS, File::GetLastFileError());
  }

  {
    // Create or overwrite a file.
    File file(file_path, File::FLAG_CREATE_ALWAYS | File::FLAG_WRITE);
    EXPECT_TRUE(file.IsValid());
    EXPECT_TRUE(file.created());
    EXPECT_EQ(File::FILE_OK, file.error_details());
  }

  {
    // Create a delete-on-close file.
    file_path = temp_dir.GetPath().AppendASCII("create_file_2");
    File file(file_path, File::FLAG_OPEN_ALWAYS | File::FLAG_READ |
                             File::FLAG_DELETE_ON_CLOSE);
    EXPECT_TRUE(file.IsValid());
    EXPECT_TRUE(file.created());
    EXPECT_EQ(File::FILE_OK, file.error_details());
  }

  EXPECT_FALSE(PathExists(file_path));
}

#if BUILDFLAG(IS_ANDROID)
// Same as Create, but exercising FilePaths that are virtual document paths.
TEST(FileTest, CreateAndroid) {
  ScopedTempDir scoped_temp_dir;
  ASSERT_TRUE(scoped_temp_dir.CreateUniqueTempDir());

  FilePath temp_dir =
      *test::android::GetVirtualDocumentPathFromCacheDirDirectory(
          scoped_temp_dir.GetPath());

  FilePath file_path = temp_dir.AppendASCII("create_file_1");

  {
    // Default-constructed file should be invalid with a default error.
    File file;
    EXPECT_FALSE(file.IsValid());
    EXPECT_EQ(File::FILE_ERROR_FAILED, file.error_details());
  }

  {
    // Open a file that doesn't exist.
    File file(file_path, File::FLAG_OPEN | File::FLAG_READ);
    EXPECT_FALSE(file.IsValid());
    EXPECT_EQ(File::FILE_ERROR_NOT_FOUND, file.error_details());
  }

  {
    // Unsupported dispositions fail before any provider call.
    for (uint32_t rejected_flags :
         {File::FLAG_OPEN_ALWAYS | File::FLAG_READ,
          File::FLAG_OPEN_ALWAYS | File::FLAG_WRITE,
          File::FLAG_CREATE | File::FLAG_READ,
          File::FLAG_CREATE | File::FLAG_WRITE,
          File::FLAG_OPEN_TRUNCATED | File::FLAG_WRITE,
          File::FLAG_OPEN | File::FLAG_WRITE}) {
      File file(file_path, rejected_flags);
      EXPECT_FALSE(file.IsValid())
          << StringPrintf("flags=0x%x", rejected_flags);
      EXPECT_EQ(File::FILE_ERROR_INVALID_OPERATION, file.error_details())
          << StringPrintf("flags=0x%x", rejected_flags);
      EXPECT_FALSE(PathExists(file_path));
    }
  }

  {
    // Create a file.
    File file(file_path, File::FLAG_CREATE_ALWAYS | File::FLAG_WRITE);
    ASSERT_TRUE(file.IsValid());
    EXPECT_TRUE(file.created());
    EXPECT_EQ(File::FILE_OK, file.error_details());
    ASSERT_TRUE(file.WriteAtCurrentPosAndCheck(
        as_byte_span(std::string_view("initial_long"))));
  }

  {
    // Open an existing file.
    File file(file_path, File::FLAG_OPEN | File::FLAG_READ);
    EXPECT_TRUE(file.IsValid());
    EXPECT_FALSE(file.created());
    EXPECT_EQ(File::FILE_OK, file.error_details());

    // This time verify closing the file.
    file.Close();
    EXPECT_FALSE(file.IsValid());
  }

  {
    // Open an existing file through Initialize
    File file;
    file.Initialize(file_path, File::FLAG_OPEN | File::FLAG_READ);
    EXPECT_TRUE(file.IsValid());
    EXPECT_FALSE(file.created());
    EXPECT_EQ(File::FILE_OK, file.error_details());

    // This time verify closing the file.
    file.Close();
    EXPECT_FALSE(file.IsValid());
  }

  {
    // Overwrite a file; shorter data leaves no old tail.
    File file(file_path,
              File::FLAG_CREATE_ALWAYS | File::FLAG_READ | File::FLAG_WRITE);
    ASSERT_TRUE(file.IsValid());
    EXPECT_TRUE(file.created());
    EXPECT_EQ(File::FILE_OK, file.error_details());
    ASSERT_TRUE(file.WriteAtCurrentPosAndCheck(
        as_byte_span(std::string_view("short"))));
  }
  {
    std::string contents;
    ASSERT_TRUE(ReadFileToString(file_path, &contents));
    EXPECT_EQ("short", contents);
  }

  {
    // Rejected flags on an existing document neither truncate nor delete it.
    for (uint32_t rejected_flags :
         {File::FLAG_CREATE | File::FLAG_READ,
          File::FLAG_OPEN_ALWAYS | File::FLAG_WRITE,
          File::FLAG_OPEN_TRUNCATED | File::FLAG_WRITE,
          File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE,
          File::FLAG_OPEN | File::FLAG_APPEND,
          File::FLAG_CREATE_ALWAYS | File::FLAG_WRITE | File::FLAG_APPEND,
          File::FLAG_OPEN | File::FLAG_READ | File::FLAG_NO_FOLLOW,
          File::FLAG_OPEN | File::FLAG_READ | File::FLAG_DELETE_ON_CLOSE,
          File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE_ATTRIBUTES,
          File::FLAG_OPEN | File::FLAG_READ | File::FLAG_TERMINAL_DEVICE}) {
      File file(file_path, rejected_flags);
      EXPECT_FALSE(file.IsValid())
          << StringPrintf("flags=0x%x", rejected_flags);
      EXPECT_EQ(File::FILE_ERROR_INVALID_OPERATION, file.error_details())
          << StringPrintf("flags=0x%x", rejected_flags);
      std::string contents;
      ASSERT_TRUE(ReadFileToString(file_path, &contents));
      EXPECT_EQ("short", contents);
    }
  }

  {
    // Windows-only flags and FLAG_ASYNC are ignored.
    File file(file_path, File::FLAG_OPEN | File::FLAG_READ |
                             File::FLAG_WIN_SHARE_DELETE |
                             File::FLAG_CAN_DELETE_ON_CLOSE | File::FLAG_ASYNC);
    EXPECT_TRUE(file.IsValid());
    EXPECT_TRUE(file.async());
  }

  {
    // Opening a directory as a file fails.
    File file(temp_dir, File::FLAG_OPEN | File::FLAG_READ);
    EXPECT_FALSE(file.IsValid());
    EXPECT_EQ(File::FILE_ERROR_NOT_A_FILE, file.error_details());
  }

  EXPECT_TRUE(PathExists(file_path));
}

TEST(FileTest, AndroidContentUriRejectsUnsupportedFlags) {
  ScopedTempDir scoped_temp_dir;
  ASSERT_TRUE(scoped_temp_dir.CreateUniqueTempDir());
  FilePath file_path = scoped_temp_dir.GetPath().AppendASCII("doc.txt");
  ASSERT_TRUE(WriteFile(file_path, "content"));
  FilePath content_uri =
      *test::android::GetContentUriFromCacheDirFilePath(file_path);

  for (uint32_t rejected_flags :
       {File::FLAG_CREATE | File::FLAG_READ,
        File::FLAG_OPEN_ALWAYS | File::FLAG_WRITE,
        File::FLAG_OPEN_TRUNCATED | File::FLAG_WRITE,
        File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE,
        File::FLAG_OPEN | File::FLAG_APPEND,
        File::FLAG_CREATE_ALWAYS | File::FLAG_WRITE | File::FLAG_APPEND,
        File::FLAG_OPEN | File::FLAG_READ | File::FLAG_NO_FOLLOW,
        File::FLAG_OPEN | File::FLAG_READ | File::FLAG_DELETE_ON_CLOSE}) {
    File file(content_uri, rejected_flags);
    EXPECT_FALSE(file.IsValid()) << StringPrintf("flags=0x%x", rejected_flags);
    EXPECT_EQ(File::FILE_ERROR_INVALID_OPERATION, file.error_details())
        << StringPrintf("flags=0x%x", rejected_flags);
    std::string contents;
    ASSERT_TRUE(ReadFileToString(file_path, &contents));
    EXPECT_EQ("content", contents);
  }

  File read_file(content_uri, File::FLAG_OPEN | File::FLAG_READ);
  ASSERT_TRUE(read_file.IsValid());
  EXPECT_NE(0, fcntl(read_file.GetPlatformFile(), F_GETFD) & FD_CLOEXEC);
  read_file.Close();

  EXPECT_EQ(nullptr, OpenFile(content_uri, "w"));
  EXPECT_EQ(nullptr, OpenFile(content_uri, "r+"));
  FILE* read_stream = OpenFile(content_uri, "rb");
  ASSERT_NE(nullptr, read_stream);
  std::string stream_contents;
  ASSERT_TRUE(ReadStreamToString(read_stream, &stream_contents));
  EXPECT_EQ("content", stream_contents);
  ASSERT_EQ(0, fseek(read_stream, 3, SEEK_SET));
  EXPECT_EQ('t', fgetc(read_stream));
  EXPECT_EQ('e', fgetc(read_stream));
  EXPECT_EQ('n', fgetc(read_stream));
  EXPECT_EQ('t', fgetc(read_stream));
  EXPECT_EQ(EOF, fgetc(read_stream));
  EXPECT_TRUE(CloseFile(read_stream));
}

TEST(FileTest, ResolveAndCreateAndroidDocument) {
  ScopedTempDir scoped_temp_dir;
  ASSERT_TRUE(scoped_temp_dir.CreateUniqueTempDir());
  FilePath dir_vp = *test::android::GetVirtualDocumentPathFromCacheDirDirectory(
      scoped_temp_dir.GetPath());
  FilePath file_vp = dir_vp.AppendASCII("doc.txt");

  EXPECT_EQ(File::FILE_ERROR_NOT_FOUND,
            ResolveAndroidDocument(file_vp).error());
  EXPECT_EQ(File::FILE_ERROR_NOT_A_FILE,
            ResolveAndroidDocument(dir_vp).error());
  EXPECT_EQ(File::FILE_ERROR_INVALID_OPERATION,
            ResolveAndroidDocument(scoped_temp_dir.GetPath()).error());
  EXPECT_EQ(
      File::FILE_ERROR_NOT_FOUND,
      CreateAndroidDocument(dir_vp.AppendASCII("missing/doc.txt"), "text/plain")
          .error());

  auto created = CreateAndroidDocument(file_vp, "text/plain");
  ASSERT_TRUE(created.has_value());
  EXPECT_TRUE(created->IsContentUri());
  EXPECT_EQ(*created, ResolveAndroidDocument(file_vp).value_or(FilePath()));
  EXPECT_EQ(File::FILE_ERROR_NOT_A_DIRECTORY,
            ResolveAndroidDocument(file_vp.AppendASCII("child")).error());

  // A second creation with the same name gets a distinct provider-assigned
  // document and leaves the first one untouched.
  ASSERT_TRUE(WriteFile(scoped_temp_dir.GetPath().AppendASCII("doc.txt"), "a"));
  auto second = CreateAndroidDocument(file_vp, "text/plain");
  ASSERT_TRUE(second.has_value());
  EXPECT_NE(*created, *second);
  std::string contents;
  ASSERT_TRUE(ReadFileToString(*created, &contents));
  EXPECT_EQ("a", contents);
}

TEST(FileTest, AndroidDocumentOpenFailureKeepsCreatedDocument) {
  ScopedTempDir scoped_temp_dir;
  ASSERT_TRUE(scoped_temp_dir.CreateUniqueTempDir());
  FilePath dir_vp = *test::android::GetVirtualDocumentPathFromCacheDirDirectory(
      scoped_temp_dir.GetPath());
  FilePath file_vp = dir_vp.AppendASCII("doc.txt");
  FilePath backing_file = scoped_temp_dir.GetPath().AppendASCII("doc.txt");

  auto created = CreateAndroidDocument(file_vp, "text/plain");
  ASSERT_TRUE(created.has_value());

  // Another writer saves to the new document before the creator opens it.
  ASSERT_TRUE(WriteFile(file_vp, "second writer"));

  // The provider rejects the creator's write open.
  ASSERT_TRUE(
      SetPosixFilePermissions(backing_file, FILE_PERMISSION_READ_BY_USER));
  File file =
      OpenAndroidDocument(*created, AndroidDocumentAccessMode::kOverwrite);
  EXPECT_FALSE(file.IsValid());
  ASSERT_TRUE(SetPosixFilePermissions(
      backing_file,
      FILE_PERMISSION_READ_BY_USER | FILE_PERMISSION_WRITE_BY_USER));

  // The failed open neither deleted nor truncated the document.
  EXPECT_EQ(*created, ResolveAndroidDocument(file_vp).value_or(FilePath()));
  std::string contents;
  ASSERT_TRUE(ReadFileToString(*created, &contents));
  EXPECT_EQ("second writer", contents);
}

TEST(FileTest, OpenAndroidDocument) {
  ScopedTempDir scoped_temp_dir;
  ASSERT_TRUE(scoped_temp_dir.CreateUniqueTempDir());
  FilePath file_path = scoped_temp_dir.GetPath().AppendASCII("doc.txt");
  ASSERT_TRUE(WriteFile(file_path, "0123456789"));
  FilePath content_uri =
      *test::android::GetContentUriFromCacheDirFilePath(file_path);

  EXPECT_EQ(File::FILE_ERROR_INVALID_OPERATION,
            OpenAndroidDocument(file_path, AndroidDocumentAccessMode::kRead)
                .error_details());

  {
    File file =
        OpenAndroidDocument(content_uri, AndroidDocumentAccessMode::kRead);
    ASSERT_TRUE(file.IsValid());
    EXPECT_FALSE(file.created());
    EXPECT_FALSE(file.async());
    std::string contents(10, '\0');
    ASSERT_TRUE(file.ReadAndCheck(0, as_writable_byte_span(contents)));
    EXPECT_EQ("0123456789", contents);
  }

  {
    File file =
        OpenAndroidDocument(content_uri, AndroidDocumentAccessMode::kReadWrite);
    ASSERT_TRUE(file.IsValid());
    ASSERT_TRUE(file.WriteAndCheck(2, as_byte_span(std::string_view("ab"))));
  }
  std::string contents;
  ASSERT_TRUE(ReadFileToString(file_path, &contents));
  EXPECT_EQ("01ab456789", contents);

  {
    File file =
        OpenAndroidDocument(content_uri, AndroidDocumentAccessMode::kAppend);
    ASSERT_TRUE(file.IsValid());
    EXPECT_EQ(0, file.Seek(File::FROM_BEGIN, 0));
    ASSERT_TRUE(
        file.WriteAtCurrentPosAndCheck(as_byte_span(std::string_view("X"))));
  }
  ASSERT_TRUE(ReadFileToString(file_path, &contents));
  EXPECT_EQ("01ab456789X", contents);

  {
    File file =
        OpenAndroidDocument(content_uri, AndroidDocumentAccessMode::kOverwrite);
    ASSERT_TRUE(file.IsValid());
    ASSERT_TRUE(file.WriteAtCurrentPosAndCheck(
        as_byte_span(std::string_view("short"))));
  }
  ASSERT_TRUE(ReadFileToString(file_path, &contents));
  EXPECT_EQ("short", contents);

  {
    File file = OpenAndroidDocument(
        content_uri, AndroidDocumentAccessMode::kReadWriteOverwrite);
    ASSERT_TRUE(file.IsValid());
    EXPECT_EQ(0, file.GetLength());
  }

  ASSERT_TRUE(DeleteFile(file_path));
  EXPECT_EQ(File::FILE_ERROR_NOT_FOUND,
            OpenAndroidDocument(content_uri, AndroidDocumentAccessMode::kRead)
                .error_details());
}

TEST(FileTest, ReuseAndroidContentUriFileAfterClose) {
  ScopedTempDir scoped_temp_dir;
  ASSERT_TRUE(scoped_temp_dir.CreateUniqueTempDir());
  FilePath dir_vp = *test::android::GetVirtualDocumentPathFromCacheDirDirectory(
      scoped_temp_dir.GetPath());
  FilePath doc_backing = scoped_temp_dir.GetPath().AppendASCII("doc.txt");
  ASSERT_TRUE(WriteFile(doc_backing, "content-uri-bytes"));
  FilePath native_file = scoped_temp_dir.GetPath().AppendASCII("native.txt");
  ASSERT_TRUE(WriteFile(native_file, "short"));

  auto content_uri = ResolveAndroidDocument(dir_vp.AppendASCII("doc.txt"));
  ASSERT_TRUE(content_uri.has_value());

  File file(*content_uri, File::FLAG_OPEN | File::FLAG_READ);
  ASSERT_TRUE(file.IsValid());
  file.Close();
  EXPECT_FALSE(file.IsValid());

  file.Initialize(native_file, File::FLAG_OPEN | File::FLAG_READ);
  ASSERT_TRUE(file.IsValid());
  File::Info info;
  ASSERT_TRUE(file.GetInfo(&info));
  EXPECT_EQ(5, info.size);
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST(FileTest, SelfSwap) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("create_file_1");
  File file(file_path, File::FLAG_OPEN_ALWAYS | File::FLAG_DELETE_ON_CLOSE);
  std::swap(file, file);
  EXPECT_TRUE(file.IsValid());
}

TEST(FileTest, Async) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("create_file");

  {
    File file(file_path, File::FLAG_OPEN_ALWAYS | File::FLAG_ASYNC);
    EXPECT_TRUE(file.IsValid());
    EXPECT_TRUE(file.async());
  }

  {
    File file(file_path, File::FLAG_OPEN_ALWAYS);
    EXPECT_TRUE(file.IsValid());
    EXPECT_FALSE(file.async());
  }
}

TEST(FileTest, DeleteOpenFile) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("create_file_1");

  // Create a file.
  File file(file_path, File::FLAG_OPEN_ALWAYS | File::FLAG_READ |
                           File::FLAG_WIN_SHARE_DELETE);
  EXPECT_TRUE(file.IsValid());
  EXPECT_TRUE(file.created());
  EXPECT_EQ(File::FILE_OK, file.error_details());

  // Open an existing file and mark it as delete on close.
  File same_file(file_path, File::FLAG_OPEN | File::FLAG_DELETE_ON_CLOSE |
                                File::FLAG_READ);
  EXPECT_TRUE(file.IsValid());
  EXPECT_FALSE(same_file.created());
  EXPECT_EQ(File::FILE_OK, same_file.error_details());

  // Close both handles and check that the file is gone.
  file.Close();
  same_file.Close();
  EXPECT_FALSE(PathExists(file_path));
}

TEST(FileTest, ReadWriteOverflow) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("read_write_overflow");
  File file(file_path, File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());

  constexpr int64_t kOffset = std::numeric_limits<int64_t>::max() - 1;
  constexpr int kSize = 10;
  char data[kSize];

  // Check that it returns an error correctly when offset + size - 1 overflows.
  EXPECT_EQ(std::nullopt, file.Read(kOffset, as_writable_byte_span(data)));
  EXPECT_EQ(std::nullopt, file.Write(kOffset, as_byte_span(data)));
}

namespace {

void CheckReadWriteSpansForFile(File& file, const FilePath& file_path) {
  // Write 0 bytes to the file.
  std::optional<size_t> bytes_written = file.Write(0, span<uint8_t>());
  ASSERT_TRUE(bytes_written.has_value());
  EXPECT_EQ(0u, bytes_written.value());

  // Write "test" to the file.
  const std::string data_to_write("test");
  bytes_written = file.Write(0, as_byte_span(data_to_write));
  ASSERT_TRUE(bytes_written.has_value());
  EXPECT_EQ(data_to_write.size(), bytes_written.value());

  // Read from EOF.
  std::array<uint8_t, 32> data_read_1;
  std::optional<size_t> bytes_read =
      file.Read(bytes_written.value(), data_read_1);
  ASSERT_TRUE(bytes_read.has_value());
  EXPECT_EQ(0u, bytes_read.value());

  // Read from somewhere in the middle of the file.
  const int kPartialReadOffset = 1;
  bytes_read = file.Read(kPartialReadOffset, data_read_1);
  ASSERT_TRUE(bytes_read.has_value());
  EXPECT_EQ(bytes_written.value() - kPartialReadOffset, bytes_read.value());
  for (size_t i = 0; i < bytes_read.value(); i++) {
    EXPECT_EQ(data_to_write[i + kPartialReadOffset], data_read_1[i]);
  }

  // Read 0 bytes.
  bytes_read = file.Read(0, span<uint8_t>());
  ASSERT_TRUE(bytes_read.has_value());
  EXPECT_EQ(0u, bytes_read.value());

  // Read the entire file.
  bytes_read = file.Read(0, data_read_1);
  ASSERT_TRUE(bytes_read.has_value());
  EXPECT_EQ(data_to_write.size(), bytes_read.value());
  for (int i = 0; i < bytes_read; i++) {
    EXPECT_EQ(data_to_write[i], data_read_1[i]);
  }

  // Read again, but using the trivial native wrapper.
  std::optional<size_t> maybe_bytes_read = file.ReadNoBestEffort(
      0, as_writable_byte_span(data_read_1).first(data_to_write.size()));
  ASSERT_EQ(data_to_write.size(), maybe_bytes_read);
  for (size_t i = 0; i < maybe_bytes_read.value(); i++) {
    EXPECT_EQ(data_to_write[i], data_read_1[i]);
  }

  // Write past the end of the file.
  const size_t kOffsetBeyondEndOfFile = 10;
  const size_t kPartialWriteLength = 2;
  bytes_written =
      file.Write(kOffsetBeyondEndOfFile,
                 as_byte_span(data_to_write).first(kPartialWriteLength));
  ASSERT_TRUE(bytes_written.has_value());
  EXPECT_EQ(kPartialWriteLength, bytes_written.value());

  // Make sure the file was extended.
  std::optional<int64_t> file_size = GetFileSize(file_path);
  ASSERT_TRUE(file_size.has_value());
  EXPECT_EQ(static_cast<int64_t>(kOffsetBeyondEndOfFile + kPartialWriteLength),
            file_size.value());

  // Make sure the file was zero-padded.
  std::array<uint8_t, 32> data_read_2;
  bytes_read = file.Read(0, data_read_2);
  ASSERT_TRUE(bytes_read.has_value());
  EXPECT_EQ(file_size, static_cast<int64_t>(bytes_read.value()));
  for (size_t i = 0; i < data_to_write.size(); i++) {
    EXPECT_EQ(data_to_write[i], data_read_2[i]);
  }
  for (size_t i = data_to_write.size(); i < kOffsetBeyondEndOfFile; i++) {
    EXPECT_EQ(0, data_read_2[i]);
  }
  for (size_t i = 0; i < kPartialWriteLength; i++) {
    EXPECT_EQ(data_to_write[i], data_read_2[i + kOffsetBeyondEndOfFile]);
  }
}

}  // namespace

TEST(FileTest, ReadWriteSpans) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("read_write_file");
  File file(file_path, File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());

  CheckReadWriteSpansForFile(file, file_path);
}

#if BUILDFLAG(IS_ANDROID)
TEST(FileTest, ReadWriteSpans_AndroidVp) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  FilePath dir_vp = *test::android::GetVirtualDocumentPathFromCacheDirDirectory(
      temp_dir.GetPath());
  FilePath file_path = dir_vp.Append("read_write_file_vp");
  ASSERT_TRUE(file_path.IsVirtualDocumentPath());
  File file(file_path,
            File::FLAG_CREATE_ALWAYS | File::FLAG_READ | File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());

  CheckReadWriteSpansForFile(file, file_path);
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST(FileTest, GetLastFileError) {
#if BUILDFLAG(IS_WIN)
  ::SetLastError(ERROR_ACCESS_DENIED);
#else
  errno = EACCES;
#endif
  EXPECT_EQ(File::FILE_ERROR_ACCESS_DENIED, File::GetLastFileError());

  ScopedTempDir temp_dir;
  EXPECT_TRUE(temp_dir.CreateUniqueTempDir());

  FilePath nonexistent_path(temp_dir.GetPath().AppendASCII("nonexistent"));
  File file(nonexistent_path, File::FLAG_OPEN | File::FLAG_READ);
  File::Error last_error = File::GetLastFileError();
  EXPECT_FALSE(file.IsValid());
  EXPECT_EQ(File::FILE_ERROR_NOT_FOUND, file.error_details());
  EXPECT_EQ(File::FILE_ERROR_NOT_FOUND, last_error);
}

TEST(FileTest, Append) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("append_file");
  File file(file_path, File::FLAG_CREATE | File::FLAG_APPEND);
  ASSERT_TRUE(file.IsValid());

  std::array<char, 5> data_to_write{"test"};
  constexpr size_t kTestDataSize = 4;

  // Write 0 bytes to the file.
  std::optional<size_t> bytes_written =
      file.Write(0, as_byte_span(data_to_write).first(0u));
  EXPECT_EQ(0, bytes_written);

  // Write "test" to the file.
  bytes_written =
      file.Write(0, as_byte_span(data_to_write).first(kTestDataSize));
  EXPECT_EQ(kTestDataSize, bytes_written);

  file.Close();
  File file2(file_path, File::FLAG_OPEN | File::FLAG_READ | File::FLAG_APPEND);
  ASSERT_TRUE(file2.IsValid());

  // Test passing the file around.
  file = std::move(file2);
  EXPECT_FALSE(file2.IsValid());  // NOLINT(bugprone-use-after-move)
  ASSERT_TRUE(file.IsValid());

  std::array<char, 3> append_data_to_write{"78"};
  constexpr size_t kAppendDataSize = 2;

  // Append "78" to the file.
  bytes_written =
      file.Write(0, as_byte_span(append_data_to_write).first(kAppendDataSize));
  EXPECT_EQ(kAppendDataSize, bytes_written);

  // Read the entire file.
  std::array<char, 32> data_read_1;
  std::optional<size_t> bytes_read =
      file.Read(0, as_writable_byte_span(data_read_1)
                       .first(kTestDataSize + kAppendDataSize));
  EXPECT_EQ(kTestDataSize + kAppendDataSize, bytes_read);
  for (int i = 0; i < kTestDataSize; i++) {
    EXPECT_EQ(data_to_write[i], data_read_1[i]);
  }
  for (int i = 0; i < kAppendDataSize; i++) {
    EXPECT_EQ(append_data_to_write[i], data_read_1[kTestDataSize + i]);
  }
}

// Test whether `FLAG_APPEND` really works - i.e. that Chromium's
// platform-specific code correctly uses the APIs provided by the OS for locking
// down the capabilities of a file handle.
TEST(FileTest, AppendEffectiveness) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("append_file_cant_seek");
  File file(file_path, File::FLAG_CREATE | File::FLAG_APPEND);
  ASSERT_TRUE(file.IsValid());

  // Write "test" to the file.
  const std::string_view kTestData = "test";
  std::optional<size_t> bytes_written = file.Write(0, as_byte_span(kTestData));
  EXPECT_TRUE(bytes_written.has_value());
  EXPECT_EQ(kTestData.size(), bytes_written.value());

  // Attempt to `Seek` should fail because of `FLAG_APPEND` used above.
  //
  // We ignore the returned value because it is irrelevant - the real
  // verification is whether the seek actually happened which is
  // verified via `ReadFileToString` below.
  std::ignore = file.Seek(File::FROM_BEGIN, /*offset=*/0);

  // Write "foo" to the file.
  const std::string_view kFooData = "foo";
  bytes_written = file.WriteAtCurrentPos(as_byte_span(kFooData));
  EXPECT_TRUE(bytes_written.has_value());
  EXPECT_EQ(kFooData.size(), bytes_written.value());

  // Try to write "bar" at offset 0.  We expect that the offset is ignored
  // (explicitly in `file_posix.cc`, implicitly/by-the-OS in `file_win.cc`).
  const std::string_view kBarData = "bar";
  bytes_written = file.Write(/*offset=*/0, as_byte_span(kBarData));
  EXPECT_TRUE(bytes_written.has_value());
  EXPECT_EQ(kBarData.size(), bytes_written.value());

  // Close the file and re-read the contents to verify that happened above.
  file.Close();
  std::string actual_contents;
  EXPECT_TRUE(ReadFileToString(file_path, &actual_contents));
  EXPECT_EQ("testfoobar", actual_contents);
}

TEST(FileTest, Length) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("truncate_file");
  File file(file_path, File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());
  EXPECT_EQ(0, file.GetLength());

  // Write "test" to the file.
  std::array<char, 5> data_to_write{"test"};
  constexpr size_t kTestDataSize = 4;
  std::optional<size_t> bytes_written =
      file.Write(0, as_byte_span(data_to_write).first(kTestDataSize));
  EXPECT_EQ(kTestDataSize, bytes_written);

  // Extend the file.
  const int kExtendedFileLength = 10;
  EXPECT_TRUE(file.SetLength(kExtendedFileLength));
  EXPECT_EQ(kExtendedFileLength, file.GetLength());
  std::optional<int64_t> file_size = GetFileSize(file_path);
  ASSERT_TRUE(file_size.has_value());
  EXPECT_EQ(kExtendedFileLength, file_size.value());

  // Make sure the file was zero-padded.
  std::array<char, 32> data_read;
  std::optional<size_t> bytes_read =
      file.Read(0, as_writable_byte_span(data_read).first(
                       static_cast<size_t>(file_size.value())));
  EXPECT_EQ(file_size, bytes_read);
  for (int i = 0; i < kTestDataSize; i++) {
    EXPECT_EQ(data_to_write[i], data_read[i]);
  }
  for (int i = kTestDataSize; i < file_size; i++) {
    EXPECT_EQ(0, data_read[i]);
  }

  // Truncate the file.
  const int kTruncatedFileLength = 2;
  EXPECT_TRUE(file.SetLength(kTruncatedFileLength));
  EXPECT_EQ(kTruncatedFileLength, file.GetLength());

  file_size = GetFileSize(file_path);
  ASSERT_TRUE(file_size.has_value());
  EXPECT_EQ(kTruncatedFileLength, file_size.value());

  // Make sure the file was truncated.
  bytes_read =
      file.Read(0, as_writable_byte_span(data_read).first(kTestDataSize));
  EXPECT_EQ(file_size.value(), bytes_read);
  for (int i = 0; i < file_size.value(); i++) {
    EXPECT_EQ(data_to_write[i], data_read[i]);
  }

#if !BUILDFLAG(IS_FUCHSIA)  // Fuchsia doesn't seem to support big files.
  // Expand the file past the 4 GB limit.
  const int64_t kBigFileLength = 5'000'000'000;
  EXPECT_TRUE(file.SetLength(kBigFileLength));
  EXPECT_EQ(kBigFileLength, file.GetLength());
  file_size = GetFileSize(file_path);
  ASSERT_TRUE(file_size.has_value());
  EXPECT_EQ(kBigFileLength, file_size.value());
#endif

  // Close the file and reopen with File::FLAG_CREATE_ALWAYS, and make
  // sure the file is empty (old file was overridden).
  file.Close();
  file.Initialize(file_path, File::FLAG_CREATE_ALWAYS | File::FLAG_WRITE);
  EXPECT_EQ(0, file.GetLength());
}

// Flakily fails: http://crbug.com/86494
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
TEST(FileTest, TouchGetInfo) {
#else
TEST(FileTest, DISABLED_TouchGetInfo) {
#endif
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  File file(temp_dir.GetPath().AppendASCII("touch_get_info_file"),
            File::FLAG_CREATE | File::FLAG_WRITE | File::FLAG_WRITE_ATTRIBUTES);
  ASSERT_TRUE(file.IsValid());

  // Get info for a newly created file.
  File::Info info;
  EXPECT_TRUE(file.GetInfo(&info));

  // Add 2 seconds to account for possible rounding errors on
  // filesystems that use a 1s or 2s timestamp granularity.
  Time now = Time::Now() + Seconds(2);
  EXPECT_EQ(0, info.size);
  EXPECT_FALSE(info.is_directory);
  EXPECT_FALSE(info.is_symbolic_link);
  EXPECT_LE(info.last_accessed.ToInternalValue(), now.ToInternalValue());
  EXPECT_LE(info.last_modified.ToInternalValue(), now.ToInternalValue());
  EXPECT_LE(info.creation_time.ToInternalValue(), now.ToInternalValue());
  Time creation_time = info.creation_time;

  // Write "test" to the file.
  char data[] = "test";
  constexpr size_t kTestDataSize = 4;
  std::optional<size_t> bytes_written =
      file.Write(0, as_byte_span(data).first(kTestDataSize));
  EXPECT_EQ(kTestDataSize, bytes_written);

  // Change the last_accessed and last_modified dates.
  // It's best to add values that are multiples of 2 (in seconds)
  // to the current last_accessed and last_modified times, because
  // FATxx uses a 2s timestamp granularity.
  Time new_last_accessed = info.last_accessed + Seconds(234);
  Time new_last_modified = info.last_modified + Minutes(567);

  EXPECT_TRUE(file.SetTimes(new_last_accessed, new_last_modified));

  // Make sure the file info was updated accordingly.
  EXPECT_TRUE(file.GetInfo(&info));
  EXPECT_EQ(info.size, kTestDataSize);
  EXPECT_FALSE(info.is_directory);
  EXPECT_FALSE(info.is_symbolic_link);

  // ext2/ext3 and HPS/HPS+ seem to have a timestamp granularity of 1s.
#if BUILDFLAG(IS_POSIX)
  EXPECT_EQ(info.last_accessed.ToTimeVal().tv_sec,
            new_last_accessed.ToTimeVal().tv_sec);
  EXPECT_EQ(info.last_modified.ToTimeVal().tv_sec,
            new_last_modified.ToTimeVal().tv_sec);
#else
  EXPECT_EQ(info.last_accessed.ToInternalValue(),
            new_last_accessed.ToInternalValue());
  EXPECT_EQ(info.last_modified.ToInternalValue(),
            new_last_modified.ToInternalValue());
#endif

  EXPECT_EQ(info.creation_time.ToInternalValue(),
            creation_time.ToInternalValue());
}

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
TEST(FileTest, FromStatWithUnixEpochTimestamps) {
  stat_wrapper_t stat_info = {};
  File::Info info;
  info.FromStat(stat_info);

  EXPECT_EQ(Time::UnixEpoch(), info.last_modified);
  EXPECT_EQ(Time::UnixEpoch(), info.last_accessed);
  EXPECT_EQ(Time::UnixEpoch(), info.creation_time);
}
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_FUCHSIA) || \
    BUILDFLAG(IS_APPLE)
TEST(FileTest, FromStatWithTimestampsInFirstUnixSecond) {
  stat_wrapper_t stat_info = {};
#if BUILDFLAG(IS_APPLE)
  stat_info.st_mtimespec.tv_nsec = 123456000;
  stat_info.st_atimespec.tv_nsec = 234567000;
  stat_info.st_birthtimespec.tv_nsec = 345678000;
#else
  stat_info.st_mtim.tv_nsec = 123456000;
  stat_info.st_atim.tv_nsec = 234567000;
  stat_info.st_ctim.tv_nsec = 345678000;
#endif
  File::Info info;
  info.FromStat(stat_info);

  EXPECT_EQ(Time::UnixEpoch() + Microseconds(123456), info.last_modified);
  EXPECT_EQ(Time::UnixEpoch() + Microseconds(234567), info.last_accessed);
  EXPECT_EQ(Time::UnixEpoch() + Microseconds(345678), info.creation_time);
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_FUCHSIA) || BUILDFLAG(IS_APPLE)

// Test we can retrieve the file's creation time through File::GetInfo().
TEST(FileTest, GetInfoForCreationTime) {
  int64_t before_creation_time_s =
      Time::Now().ToDeltaSinceWindowsEpoch().InSeconds();

  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("test_file");
  File file(file_path, File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE);
  EXPECT_TRUE(file.IsValid());

  int64_t after_creation_time_s =
      Time::Now().ToDeltaSinceWindowsEpoch().InSeconds();

  File::Info info;
  EXPECT_TRUE(file.GetInfo(&info));
  EXPECT_GE(info.creation_time.ToDeltaSinceWindowsEpoch().InSeconds(),
            before_creation_time_s);
  EXPECT_LE(info.creation_time.ToDeltaSinceWindowsEpoch().InSeconds(),
            after_creation_time_s);
}

TEST(FileTest, ReadAtCurrentPositionSpans) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path =
      temp_dir.GetPath().AppendASCII("read_at_current_position");
  File file(file_path, File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE);
  EXPECT_TRUE(file.IsValid());

  std::string data("test");
  std::optional<size_t> result = file.Write(0, as_byte_span(data));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(data.size(), result.value());

  EXPECT_EQ(0, file.Seek(File::FROM_BEGIN, 0));

  std::array<uint8_t, 4> buffer;
  size_t first_chunk_size = 2;
  const auto [chunk1, chunk2] = span(buffer).split_at(first_chunk_size);
  EXPECT_EQ(chunk1.size(), file.ReadAtCurrentPos(chunk1));
  EXPECT_EQ(chunk2.size(), file.ReadAtCurrentPos(chunk2));
  for (size_t i = 0; i < data.size(); i++) {
    EXPECT_EQ(data[i], static_cast<char>(buffer[i]));
  }
}

TEST(FileTest, WriteAtCurrentPositionSpans) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path =
      temp_dir.GetPath().AppendASCII("write_at_current_position");
  File file(file_path, File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE);
  EXPECT_TRUE(file.IsValid());

  std::string data("test");
  size_t first_chunk_size = data.size() / 2;
  const auto [first, second] = as_byte_span(data).split_at(first_chunk_size);
  std::optional<size_t> result = file.WriteAtCurrentPos(first);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(first_chunk_size, result.value());

  result = file.WriteAtCurrentPos(second);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(first_chunk_size, result.value());

  const int kDataSize = 4;
  std::array<char, kDataSize> buffer;
  EXPECT_EQ(kDataSize, file.Read(0, as_writable_byte_span(buffer)));

  EXPECT_EQ(std::string(base::as_string_view(buffer)), data);
}

TEST(FileTest, Seek) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("seek_file");
  File file(file_path, File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());

  const int64_t kOffset = 10;
  EXPECT_EQ(kOffset, file.Seek(File::FROM_BEGIN, kOffset));
  EXPECT_EQ(2 * kOffset, file.Seek(File::FROM_CURRENT, kOffset));
  EXPECT_EQ(kOffset, file.Seek(File::FROM_CURRENT, -kOffset));
  EXPECT_TRUE(file.SetLength(kOffset * 2));
  EXPECT_EQ(kOffset, file.Seek(File::FROM_END, -kOffset));
}

TEST(FileTest, Duplicate) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");
  File file(file_path,
            (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE));
  ASSERT_TRUE(file.IsValid());

  File file2(file.Duplicate());
  ASSERT_TRUE(file2.IsValid());

  // Write through one handle, close it, read through the other.
  static const char kData[] = "now is a good time.";
  static const int kDataLen = sizeof(kData) - 1;

  ASSERT_EQ(0, file.Seek(File::FROM_CURRENT, 0));
  ASSERT_EQ(0, file2.Seek(File::FROM_CURRENT, 0));
  ASSERT_EQ(kDataLen, file.WriteAtCurrentPos(byte_span_from_cstring(kData)));
  ASSERT_EQ(kDataLen, file.Seek(File::FROM_CURRENT, 0));
  ASSERT_EQ(kDataLen, file2.Seek(File::FROM_CURRENT, 0));
  file.Close();
  char buf[kDataLen];
  ASSERT_EQ(kDataLen, file2.Read(0, as_writable_byte_span(buf)));
  ASSERT_EQ(std::string(kData, kDataLen), std::string(&buf[0], kDataLen));
}

TEST(FileTest, DuplicateDeleteOnClose) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");
  File file(file_path, (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE |
                        File::FLAG_DELETE_ON_CLOSE));
  ASSERT_TRUE(file.IsValid());
  File file2(file.Duplicate());
  ASSERT_TRUE(file2.IsValid());
  file.Close();
  file2.Close();
  ASSERT_FALSE(PathExists(file_path));
}

TEST(FileTest, TracedValueSupport) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  File file(file_path, (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE |
                        File::FLAG_DELETE_ON_CLOSE));
  ASSERT_TRUE(file.IsValid());

  EXPECT_EQ(perfetto::TracedValueToString(file),
            "{is_valid:true,created:true,async:false,error_details:FILE_OK}");
}

#if !BUILDFLAG(IS_WIN)
// This test is too slow on Windows which ends up with Timeout.
// Writing to a large offset can be slow on some filesystems if they don't
// efficiently support sparse files.
TEST(FileTest, ReadWriteDataToLargeOffset) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");
  File file(file_path, (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE |
                        File::FLAG_DELETE_ON_CLOSE));
  ASSERT_TRUE(file.IsValid());

  constexpr std::string_view kData = "this file is sparse.";
  const int64_t kLargeFileOffset = (1LL << 31);

  std::optional<size_t> bytes_written =
      file.Write(kLargeFileOffset - kData.size() - 1, as_byte_span(kData));

  // If the file fails to write, it is probably we are running out of disk space
  // and the file system doesn't support sparse file.
  if (!bytes_written.has_value()) {
    return;
  }

  ASSERT_EQ(kData.size(), *bytes_written);

  // Now, try reading the content.
  std::array<char, kData.size()> data_read;
  std::optional<size_t> bytes_read = file.Read(
      kLargeFileOffset - kData.size() - 1, as_writable_byte_span(data_read));

  ASSERT_EQ(kData.size(), bytes_read);
  EXPECT_EQ(std::string_view(data_read), kData);
}
#endif  // !BUILDFLAG(IS_WIN)

TEST(FileTest, AddFlagsForPassingToUntrustedProcess) {
  {
    uint32_t flags = File::FLAG_OPEN | File::FLAG_READ;
    flags = File::AddFlagsForPassingToUntrustedProcess(flags);
    EXPECT_EQ(flags, File::FLAG_OPEN | File::FLAG_READ);
  }
  {
    uint32_t flags = File::FLAG_OPEN | File::FLAG_WRITE;
    flags = File::AddFlagsForPassingToUntrustedProcess(flags);
    EXPECT_EQ(flags,
              File::FLAG_OPEN | File::FLAG_WRITE | File::FLAG_WIN_NO_EXECUTE);
  }
}

TEST(FileTest, OSErrorToFileError) {
#if BUILDFLAG(IS_WIN)
  EXPECT_EQ(File::FILE_ERROR_ACCESS_DENIED,
            File::OSErrorToFileError(ERROR_ACCESS_DENIED));
  EXPECT_EQ(File::FILE_ERROR_ACCESS_DENIED,
            File::OSErrorToFileError(ERROR_LOCK_VIOLATION));
#elif BUILDFLAG(IS_POSIX)
  EXPECT_EQ(File::FILE_ERROR_ACCESS_DENIED, File::OSErrorToFileError(EACCES));
  EXPECT_EQ(File::FILE_ERROR_ACCESS_DENIED, File::OSErrorToFileError(EAGAIN));
  EXPECT_EQ(File::FILE_ERROR_ACCESS_DENIED,
            File::OSErrorToFileError(EWOULDBLOCK));
  EXPECT_EQ(File::FILE_ERROR_ACCESS_DENIED, File::OSErrorToFileError(EPERM));
#endif
}

#if BUILDFLAG(IS_WIN)
TEST(FileTest, GetInfoForDirectory) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath empty_dir =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("gpfi_test"));
  ASSERT_TRUE(CreateDirectory(empty_dir));

  File dir(
      ::CreateFile(empty_dir.value().c_str(), GENERIC_READ | GENERIC_WRITE,
                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                   OPEN_EXISTING,
                   FILE_FLAG_BACKUP_SEMANTICS,  // Needed to open a directory.
                   NULL));
  ASSERT_TRUE(dir.IsValid());

  File::Info info;
  EXPECT_TRUE(dir.GetInfo(&info));
  EXPECT_TRUE(info.is_directory);
  EXPECT_FALSE(info.is_symbolic_link);
  EXPECT_EQ(0, info.size);
}

TEST(FileTest, DeleteNoop) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  // Creating and closing a file with DELETE perms should do nothing special.
  File file(file_path, (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE |
                        File::FLAG_CAN_DELETE_ON_CLOSE));
  ASSERT_TRUE(file.IsValid());
  file.Close();
  ASSERT_TRUE(PathExists(file_path));
}

TEST(FileTest, Delete) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  // Creating a file with DELETE and then marking for delete on close should
  // delete it.
  File file(file_path, (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE |
                        File::FLAG_CAN_DELETE_ON_CLOSE));
  ASSERT_TRUE(file.IsValid());
  ASSERT_TRUE(file.DeleteOnClose(true));
  file.Close();
  ASSERT_FALSE(PathExists(file_path));
}

TEST(FileTest, DeleteThenRevoke) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  // Creating a file with DELETE, marking it for delete, then clearing delete on
  // close should not delete it.
  File file(file_path, (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE |
                        File::FLAG_CAN_DELETE_ON_CLOSE));
  ASSERT_TRUE(file.IsValid());
  ASSERT_TRUE(file.DeleteOnClose(true));
  ASSERT_TRUE(file.DeleteOnClose(false));
  file.Close();
  ASSERT_TRUE(PathExists(file_path));
}

TEST(FileTest, IrrevokableDeleteOnClose) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  // DELETE_ON_CLOSE cannot be revoked by this opener.
  File file(file_path,
            (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE |
             File::FLAG_DELETE_ON_CLOSE | File::FLAG_WIN_SHARE_DELETE |
             File::FLAG_CAN_DELETE_ON_CLOSE));
  ASSERT_TRUE(file.IsValid());
  // https://msdn.microsoft.com/library/windows/desktop/aa364221.aspx says that
  // setting the dispositon has no effect if the handle was opened with
  // FLAG_DELETE_ON_CLOSE. Do not make the test's success dependent on whether
  // or not SetFileInformationByHandle indicates success or failure. (It happens
  // to indicate success on Windows 10.)
  file.DeleteOnClose(false);
  file.Close();
  ASSERT_FALSE(PathExists(file_path));
}

TEST(FileTest, IrrevokableDeleteOnCloseOther) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  // DELETE_ON_CLOSE cannot be revoked by another opener.
  File file(file_path,
            (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE |
             File::FLAG_DELETE_ON_CLOSE | File::FLAG_WIN_SHARE_DELETE |
             File::FLAG_CAN_DELETE_ON_CLOSE));
  ASSERT_TRUE(file.IsValid());

  File file2(file_path,
             (File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE |
              File::FLAG_WIN_SHARE_DELETE | File::FLAG_CAN_DELETE_ON_CLOSE));
  ASSERT_TRUE(file2.IsValid());

  file2.DeleteOnClose(false);
  file2.Close();
  ASSERT_TRUE(PathExists(file_path));
  file.Close();
  ASSERT_FALSE(PathExists(file_path));
}

TEST(FileTest, DeleteWithoutPermission) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  // It should not be possible to mark a file for deletion when it was not
  // created/opened with DELETE.
  File file(file_path,
            (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE));
  ASSERT_TRUE(file.IsValid());
  ASSERT_FALSE(file.DeleteOnClose(true));
  file.Close();
  ASSERT_TRUE(PathExists(file_path));
}

TEST(FileTest, UnsharedDeleteOnClose) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  // Opening with DELETE_ON_CLOSE when a previous opener hasn't enabled sharing
  // will fail.
  File file(file_path,
            (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE));
  ASSERT_TRUE(file.IsValid());
  File file2(file_path,
             (File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE |
              File::FLAG_DELETE_ON_CLOSE | File::FLAG_WIN_SHARE_DELETE));
  ASSERT_FALSE(file2.IsValid());

  file.Close();
  ASSERT_TRUE(PathExists(file_path));
}

TEST(FileTest, NoDeleteOnCloseWithMappedFile) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  // Mapping a file into memory blocks DeleteOnClose.
  File file(file_path, (File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE |
                        File::FLAG_CAN_DELETE_ON_CLOSE));
  ASSERT_TRUE(file.IsValid());
  ASSERT_EQ(5, file.WriteAtCurrentPos(byte_span_from_cstring("12345")));

  {
    MemoryMappedFile mapping;
    ASSERT_TRUE(mapping.Initialize(file.Duplicate()));
    ASSERT_EQ(5U, mapping.bytes().size());

    EXPECT_FALSE(file.DeleteOnClose(true));
  }

  file.Close();
  ASSERT_TRUE(PathExists(file_path));
}

// Check that we handle the async bit being set incorrectly in a sane way.
TEST(FileTest, UseSyncApiWithAsyncFile) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("file");

  File file(file_path, File::FLAG_CREATE | File::FLAG_WRITE | File::FLAG_ASYNC);
  File lying_file(file.TakePlatformFile(), false /* async */);
  ASSERT_TRUE(lying_file.IsValid());

  ASSERT_EQ(lying_file.WriteAtCurrentPos(byte_span_from_cstring("12345")),
            std::nullopt);
}

TEST(FileDeathTest, InvalidFlags) {
  EXPECT_CHECK_DEATH_WITH(
      {
        // When this test is running as Admin, TMP gets ignored and temporary
        // files/folders are created in %ProgramFiles%. This means that the
        // temporary folder created by the death test never gets deleted, as it
        // crashes before the `ScopedTempDir` goes out of scope and also
        // does not get automatically cleaned by by the test runner.
        //
        // To avoid this from happening, this death test explicitly creates the
        // temporary folder in TMP, which is set by the test runner parent
        // process to a temporary folder for the test. This means that the
        // folder created here is always deleted during test runner cleanup.
        std::optional<std::string> tmp_folder =
            Environment::Create()->GetVar("TMP");
        ASSERT_TRUE(tmp_folder.has_value());
        ScopedTempDir temp_dir;
        ASSERT_TRUE(temp_dir.CreateUniqueTempDirUnderPath(
            FilePath(UTF8ToWide(tmp_folder.value()))));
        FilePath file_path = temp_dir.GetPath().AppendASCII("file");

        File file(file_path, File::FLAG_CREATE | File::FLAG_WIN_EXECUTE |
                                 File::FLAG_READ | File::FLAG_WIN_NO_EXECUTE);
      },
      "FLAG_WIN_NO_EXECUTE");
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_POSIX) && defined(ARCH_CPU_64_BITS) &&          \
    !BUILDFLAG(IS_ANDROID) && defined(GTEST_HAS_DEATH_TEST) &&   \
    !defined(ADDRESS_SANITIZER) && !defined(MEMORY_SANITIZER) && \
    !defined(THREAD_SANITIZER)
TEST(FileDeathTest, OversizedSpan) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("oversized_span");
  File file(file_path, File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());

  constexpr size_t kOversized =
      static_cast<size_t>(std::numeric_limits<int>::max()) + 1;
  void* mapping =
      mmap(nullptr, kOversized, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (mapping == MAP_FAILED) {
    GTEST_SKIP();
  }

  // SAFETY: `mmap` reserved `kOversized` contiguous bytes at `mapping`; no
  // standard container can reserve 2 GiB without committing memory.
  span<uint8_t> data =
      UNSAFE_BUFFERS(span(static_cast<uint8_t*>(mapping), kOversized));
  EXPECT_CHECK_DEATH(file.Read(0, data));
  EXPECT_CHECK_DEATH(file.ReadAtCurrentPos(data));
  EXPECT_CHECK_DEATH(file.ReadNoBestEffort(0, data));
  EXPECT_CHECK_DEATH(file.ReadAtCurrentPosNoBestEffort(data));
  EXPECT_CHECK_DEATH(file.Write(0, data));
  EXPECT_CHECK_DEATH(file.WriteAtCurrentPos(data));
  EXPECT_CHECK_DEATH(file.WriteAtCurrentPosNoBestEffort(data));

  munmap(mapping, kOversized);
}
#endif

}  // namespace base
