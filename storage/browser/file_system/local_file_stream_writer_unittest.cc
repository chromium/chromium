// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "storage/browser/file_system/local_file_stream_writer.h"

#include <stdint.h>

#include <memory>
#include <string>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "net/base/net_errors.h"
#include "storage/browser/file_system/file_stream_writer.h"
#include "storage/browser/file_system/file_stream_writer_test.h"
#include "storage/browser/file_system/file_system_url.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/test/android/content_uri_test_utils.h"
#endif

namespace storage {

class LocalFileStreamWriterTest : public FileStreamWriterTest {
 public:
  LocalFileStreamWriterTest() : file_thread_("TestFileThread") {}

  void SetUp() override {
    ASSERT_TRUE(file_thread_.Start());
    ASSERT_TRUE(file_system_directory_.CreateUniqueTempDir());
  }

  void TearDown() override {
    // Give another chance for deleted streams to perform Close.
    base::RunLoop().RunUntilIdle();
    file_thread_.Stop();
    base::RunLoop().RunUntilIdle();
    ASSERT_TRUE(file_system_directory_.Delete());
  }

  base::FilePath Path(const std::string& name) {
    return file_system_directory_.GetPath().AppendASCII(name);
  }

 protected:
  bool CreateFileWithContent(const std::string& name,
                             const std::string& data) override {
    return base::WriteFile(Path(name), data);
  }

  std::unique_ptr<FileStreamWriter> CreateWriter(const std::string& name,
                                                 int64_t offset) override {
    return FileStreamWriter::CreateForLocalFile(
        file_task_runner(), Path(name), offset,
        FileStreamWriter::OPEN_EXISTING_FILE);
  }

  bool FilePathExists(const std::string& name) override {
    return base::PathExists(Path(name));
  }

  std::string GetFileContent(const std::string& name) override {
    std::string content;
    base::ReadFileToString(Path(name), &content);
    return content;
  }

  base::SingleThreadTaskRunner* file_task_runner() const {
    return file_thread_.task_runner().get();
  }

 private:
  base::ScopedTempDir file_system_directory_;
  base::Thread file_thread_;
};

INSTANTIATE_TYPED_TEST_SUITE_P(Local,
                               FileStreamWriterTypedTest,
                               LocalFileStreamWriterTest);

#if BUILDFLAG(IS_ANDROID)
class ContentUriLocalFileStreamWriterTest : public LocalFileStreamWriterTest {};

TEST_F(ContentUriLocalFileStreamWriterTest, WriteAlwaysTruncates) {
  EXPECT_TRUE(
      this->CreateFileWithContent(std::string(this->kTestFileName), "foobar"));

  base::FilePath content_uri =
      *base::test::android::GetContentUriFromCacheDirFilePath(
          Path(std::string(this->kTestFileName)));

  auto writer = FileStreamWriter::CreateForLocalFile(
      file_task_runner(), content_uri, 0, FileStreamWriter::OPEN_EXISTING_FILE);

  EXPECT_EQ(net::OK, WriteStringToWriter(writer.get(), "foo"));

  EXPECT_TRUE(this->FilePathExists(std::string(this->kTestFileName)));
  EXPECT_EQ("foo", this->GetFileContent(std::string(this->kTestFileName)));
}

TEST_F(ContentUriLocalFileStreamWriterTest,
       VirtualDocumentPathWriteAlwaysTruncates) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath dir_vp =
      *base::test::android::GetVirtualDocumentPathFromCacheDirDirectory(
          temp_dir.GetPath());
  base::FilePath file_vp = dir_vp.Append("test_file");
  ASSERT_TRUE(file_vp.IsVirtualDocumentPath());

  base::FilePath file_path = temp_dir.GetPath().AppendASCII("test_file");
  ASSERT_TRUE(base::WriteFile(file_path, "foobar"));

  auto writer = FileStreamWriter::CreateForLocalFile(
      file_task_runner(), file_vp, 0, FileStreamWriter::OPEN_EXISTING_FILE);

  EXPECT_EQ(net::OK, WriteStringToWriter(writer.get(), "foo"));

  EXPECT_TRUE(base::PathExists(file_path));
  std::string content;
  ASSERT_TRUE(base::ReadFileToString(file_path, &content));
  EXPECT_EQ("foo", content);
}

TEST_F(ContentUriLocalFileStreamWriterTest,
       OpenExistingAtOffsetRejectedWithoutTruncating) {
  EXPECT_TRUE(
      this->CreateFileWithContent(std::string(this->kTestFileName), "foobar"));
  base::FilePath content_uri =
      *base::test::android::GetContentUriFromCacheDirFilePath(
          Path(std::string(this->kTestFileName)));

  auto writer = FileStreamWriter::CreateForLocalFile(
      file_task_runner(), content_uri, 3, FileStreamWriter::OPEN_EXISTING_FILE);

  EXPECT_EQ(net::ERR_INVALID_ARGUMENT,
            WriteStringToWriter(writer.get(), "xyz"));
  EXPECT_EQ("foobar", this->GetFileContent(std::string(this->kTestFileName)));
}

TEST_F(ContentUriLocalFileStreamWriterTest, VirtualDocumentPathCreateModes) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath dir_vp =
      *base::test::android::GetVirtualDocumentPathFromCacheDirDirectory(
          temp_dir.GetPath());

  // Exclusive creation has no SAF equivalent.
  auto create_new_writer = FileStreamWriter::CreateForLocalFile(
      file_task_runner(), dir_vp.Append("exclusive"), 0,
      FileStreamWriter::CREATE_NEW_FILE);
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT,
            WriteStringToWriter(create_new_writer.get(), "hello"));
  EXPECT_FALSE(base::PathExists(temp_dir.GetPath().AppendASCII("exclusive")));

  auto create_always_writer = FileStreamWriter::CreateForLocalFile(
      file_task_runner(), dir_vp.Append("created"), 0,
      FileStreamWriter::CREATE_NEW_FILE_ALWAYS);
  EXPECT_EQ(net::OK, WriteStringToWriter(create_always_writer.get(), "hello"));
  std::string content;
  ASSERT_TRUE(base::ReadFileToString(temp_dir.GetPath().AppendASCII("created"),
                                     &content));
  EXPECT_EQ("hello", content);
}
#endif

TEST_F(LocalFileStreamWriterTest, WriteWithValidRootScope) {
  ASSERT_TRUE(CreateFileWithContent(std::string(kTestFileName), "foobar"));
  const base::FilePath file_path = Path(std::string(kTestFileName));
  auto writer = FileStreamWriter::CreateForLocalFile(
      file_task_runner(), file_path, 0, FileStreamWriter::OPEN_EXISTING_FILE,
      LocalRootScope(file_path.DirName()));

  EXPECT_EQ(net::OK, WriteStringToWriter(writer.get(), "baz"));
  EXPECT_EQ("bazbar", GetFileContent(std::string(kTestFileName)));
}

TEST_F(LocalFileStreamWriterTest, WriteRejectsPathOutsideRootScope) {
  ASSERT_TRUE(CreateFileWithContent(std::string(kTestFileName), "foobar"));
  base::FilePath granted_dir = Path("granted");
  ASSERT_TRUE(base::CreateDirectory(granted_dir));

  auto writer = FileStreamWriter::CreateForLocalFile(
      file_task_runner(), Path(std::string(kTestFileName)), 0,
      FileStreamWriter::OPEN_EXISTING_FILE, LocalRootScope(granted_dir));
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
            WriteStringToWriter(writer.get(), "pwned"));
  EXPECT_EQ("foobar", GetFileContent(std::string(kTestFileName)));
}

#if BUILDFLAG(IS_POSIX)
TEST_F(LocalFileStreamWriterTest, WriteRejectsSymlinkedAncestorInRootScope) {
  base::FilePath granted_dir = Path("granted");
  base::FilePath outside_dir = Path("outside");
  base::FilePath outside_file = outside_dir.AppendASCII("secret.txt");
  ASSERT_TRUE(base::CreateDirectory(granted_dir));
  ASSERT_TRUE(base::CreateDirectory(outside_dir));
  ASSERT_TRUE(base::WriteFile(outside_file, "intact"));

  base::FilePath link_dir = granted_dir.AppendASCII("link");
  ASSERT_TRUE(base::CreateSymbolicLink(outside_dir, link_dir));

  auto writer = FileStreamWriter::CreateForLocalFile(
      file_task_runner(), link_dir.AppendASCII("secret.txt"), 0,
      FileStreamWriter::OPEN_EXISTING_FILE, LocalRootScope(granted_dir));
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
            WriteStringToWriter(writer.get(), "pwned"));

  std::string content;
  ASSERT_TRUE(base::ReadFileToString(outside_file, &content));
  EXPECT_EQ("intact", content);
}
#endif  // BUILDFLAG(IS_POSIX)

TEST_F(LocalFileStreamWriterTest, CancelDuringRootScopeVerification) {
  const base::FilePath file_path = Path(std::string(kTestFileName));
  ASSERT_FALSE(FilePathExists(std::string(kTestFileName)));
  auto writer = FileStreamWriter::CreateForLocalFile(
      file_task_runner(), file_path, 0, FileStreamWriter::CREATE_NEW_FILE,
      LocalRootScope(file_path.DirName()));

  auto buffer = base::MakeRefCounted<net::StringIOBuffer>("xxx");
  ASSERT_EQ(net::ERR_IO_PENDING,
            writer->Write(buffer.get(), buffer->size(),
                          base::BindOnce(&FileStreamWriterTest::NeverCalled)));

  net::TestCompletionCallback callback;
  int cancel_result = writer->Cancel(callback.callback());
  EXPECT_EQ(net::OK, callback.GetResult(cancel_result));
  EXPECT_FALSE(FilePathExists(std::string(kTestFileName)));
}

}  // namespace storage
