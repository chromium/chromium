// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "storage/browser/file_system/local_file_util.h"

#include <stdint.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "storage/browser/file_system/async_file_util_adapter.h"
#include "storage/browser/file_system/file_system_context.h"
#include "storage/browser/file_system/file_system_features.h"
#include "storage/browser/file_system/file_system_file_util.h"
#include "storage/browser/file_system/file_system_operation_context.h"
#include "storage/browser/file_system/file_system_url.h"
#include "storage/browser/file_system/isolated_context.h"
#include "storage/browser/file_system/native_file_util.h"
#include "storage/browser/quota/quota_manager_proxy.h"
#include "storage/browser/test/async_file_test_helper.h"
#include "storage/browser/test/test_file_system_context.h"
#include "storage/common/file_system/file_system_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_POSIX)
#include <sys/stat.h>
#endif  // BUILDFLAG(IS_POSIX)

namespace storage {

namespace {

const FileSystemType kFileSystemType = kFileSystemTypeTest;

}  // namespace

class LocalFileUtilTest : public testing::Test {
 public:
  LocalFileUtilTest() = default;

  LocalFileUtilTest(const LocalFileUtilTest&) = delete;
  LocalFileUtilTest& operator=(const LocalFileUtilTest&) = delete;

  void SetUp() override {
    ASSERT_TRUE(data_dir_.CreateUniqueTempDir());
    file_system_context_ = CreateFileSystemContextForTesting(
        /*quota_manager_proxy=*/nullptr, data_dir_.GetPath());
  }

  void TearDown() override {
    file_system_context_ = nullptr;
    base::RunLoop().RunUntilIdle();
  }

 protected:
  std::unique_ptr<FileSystemOperationContext> NewContext() {
    auto context = std::make_unique<FileSystemOperationContext>(
        file_system_context_.get());
    context->set_update_observers(
        *file_system_context_->GetUpdateObservers(kFileSystemType));
    return context;
  }

  LocalFileUtil* file_util() {
    AsyncFileUtilAdapter* adapter = static_cast<AsyncFileUtilAdapter*>(
        file_system_context_->GetAsyncFileUtil(kFileSystemType));
    return static_cast<LocalFileUtil*>(adapter->sync_file_util());
  }

  FileSystemURL CreateURL(const std::string& file_name) {
    return file_system_context_->CreateCrackedFileSystemURL(
        blink::StorageKey::CreateFromStringForTesting("http://foo/"),
        kFileSystemType, base::FilePath().FromUTF8Unsafe(file_name));
  }

  base::FilePath LocalPath(const char* file_name) {
    base::FilePath path;
    std::unique_ptr<FileSystemOperationContext> context(NewContext());
    file_util()->GetLocalFilePath(context.get(), CreateURL(file_name), &path);
    return path;
  }

  bool FileExists(const char* file_name) {
    return base::PathExists(LocalPath(file_name)) &&
           !base::DirectoryExists(LocalPath(file_name));
  }

  bool DirectoryExists(const char* file_name) {
    return base::DirectoryExists(LocalPath(file_name));
  }

  int64_t GetSize(const char* file_name) {
    base::File::Info info;
    base::GetFileInfo(LocalPath(file_name), &info);
    return info.size;
  }

  base::File CreateFile(const char* file_name) {
    int file_flags = base::File::FLAG_CREATE | base::File::FLAG_WRITE |
                     base::File::FLAG_ASYNC;

    std::unique_ptr<FileSystemOperationContext> context(NewContext());
    return file_util()->CreateOrOpen(context.get(), CreateURL(file_name),
                                     file_flags);
  }

  base::File::Error EnsureFileExists(const char* file_name, bool* created) {
    std::unique_ptr<FileSystemOperationContext> context(NewContext());
    return file_util()->EnsureFileExists(context.get(), CreateURL(file_name),
                                         created);
  }

  FileSystemContext* file_system_context() {
    return file_system_context_.get();
  }

 private:
  base::test::TaskEnvironment task_environment_;
  scoped_refptr<FileSystemContext> file_system_context_;
  base::ScopedTempDir data_dir_;
};

TEST_F(LocalFileUtilTest, CreateAndClose) {
  const char* file_name = "test_file";
  base::File file = CreateFile(file_name);
  ASSERT_TRUE(file.IsValid());
  ASSERT_TRUE(file.created());

  EXPECT_TRUE(FileExists(file_name));
  EXPECT_EQ(0, GetSize(file_name));

  std::unique_ptr<FileSystemOperationContext> context(NewContext());
}

// base::CreateSymbolicLink is supported on most POSIX, but not on Fuchsia.
#if BUILDFLAG(IS_POSIX)
TEST_F(LocalFileUtilTest, CreateFailForSymlink) {
  // Create symlink target file.
  const char* target_name = "symlink_target";
  base::File target_file = CreateFile(target_name);
  ASSERT_TRUE(target_file.IsValid());
  ASSERT_TRUE(target_file.created());
  base::FilePath target_path = LocalPath(target_name);

  // Create symlink where target must be real file.
  const char* symlink_name = "symlink_file";
  base::FilePath symlink_path = LocalPath(symlink_name);
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, symlink_path));
  ASSERT_TRUE(FileExists(symlink_name));

  // Try to open the symlink file which should fail.
  std::unique_ptr<FileSystemOperationContext> context(NewContext());
  FileSystemURL url = CreateURL(symlink_name);
  int file_flags = base::File::FLAG_OPEN | base::File::FLAG_READ;
  base::File file = file_util()->CreateOrOpen(context.get(), url, file_flags);
  ASSERT_FALSE(file.IsValid());
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND, file.error_details());
}

TEST_F(LocalFileUtilTest, EnsureFileExistsFailForSymlink) {
  const char* target_name = "symlink_target";
  base::File target_file = CreateFile(target_name);
  ASSERT_TRUE(target_file.IsValid());
  ASSERT_TRUE(target_file.created());
  base::FilePath target_path = LocalPath(target_name);

  const char* symlink_name = "symlink_file";
  base::FilePath symlink_path = LocalPath(symlink_name);
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, symlink_path));
  ASSERT_TRUE(FileExists(symlink_name));

  bool created = false;
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            EnsureFileExists(symlink_name, &created));
  EXPECT_FALSE(created);
}

TEST_F(LocalFileUtilTest, TouchFailForSymlink) {
  const char* target_name = "symlink_target";
  base::File target_file = CreateFile(target_name);
  ASSERT_TRUE(target_file.IsValid());
  ASSERT_TRUE(target_file.created());
  base::FilePath target_path = LocalPath(target_name);

  const char* symlink_name = "symlink_file";
  base::FilePath symlink_path = LocalPath(symlink_name);
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, symlink_path));
  ASSERT_TRUE(FileExists(symlink_name));

  std::unique_ptr<FileSystemOperationContext> context(NewContext());
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            file_util()->Touch(context.get(), CreateURL(symlink_name),
                               base::Time::Now(), base::Time::Now()));
}

TEST_F(LocalFileUtilTest, TruncateFailForSymlink) {
  const char* target_name = "symlink_target";
  base::File target_file = CreateFile(target_name);
  ASSERT_TRUE(target_file.IsValid());
  ASSERT_TRUE(target_file.created());
  base::FilePath target_path = LocalPath(target_name);

  const char* symlink_name = "symlink_file";
  base::FilePath symlink_path = LocalPath(symlink_name);
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, symlink_path));
  ASSERT_TRUE(FileExists(symlink_name));

  std::unique_ptr<FileSystemOperationContext> context(NewContext());
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            file_util()->Truncate(context.get(), CreateURL(symlink_name), 1));
  EXPECT_EQ(0, GetSize(target_name));
}

TEST_F(LocalFileUtilTest, CopyOrMoveFileFailForSymlink) {
  const char* target_name = "symlink_target";
  base::File target_file = CreateFile(target_name);
  ASSERT_TRUE(target_file.IsValid());
  ASSERT_TRUE(target_file.created());
  base::FilePath target_path = LocalPath(target_name);

  const char* symlink_name = "symlink_file";
  base::FilePath symlink_path = LocalPath(symlink_name);
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, symlink_path));
  ASSERT_TRUE(FileExists(symlink_name));

  const char* other_name = "other_file";
  bool created;
  ASSERT_EQ(base::File::FILE_OK, EnsureFileExists(other_name, &created));
  ASSERT_TRUE(created);

  std::unique_ptr<FileSystemOperationContext> context;
  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->Truncate(context.get(), CreateURL(other_name), 1020));

  // Copying onto a symlink should fail.
  context = NewContext();
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            file_util()->CopyOrMoveFile(
                context.get(), CreateURL(other_name), CreateURL(symlink_name),
                FileSystemFileUtil::CopyOrMoveOptionSet(), true /* copy */));
  EXPECT_EQ(0, GetSize(target_name));

  // Copying from a symlink should fail.
  context = NewContext();
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            file_util()->CopyOrMoveFile(
                context.get(), CreateURL(symlink_name), CreateURL(other_name),
                FileSystemFileUtil::CopyOrMoveOptionSet(), true /* copy */));
  EXPECT_EQ(1020, GetSize(other_name));
}

TEST_F(LocalFileUtilTest, CopyInForeignFileFailForSymlink) {
  const char* target_name = "symlink_target";
  base::File target_file = CreateFile(target_name);
  ASSERT_TRUE(target_file.IsValid());
  ASSERT_TRUE(target_file.created());
  base::FilePath target_path = LocalPath(target_name);

  const char* symlink_name = "symlink_file";
  base::FilePath symlink_path = LocalPath(symlink_name);
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, symlink_path));
  ASSERT_TRUE(FileExists(symlink_name));

  base::ScopedTempDir foreign_dir;
  ASSERT_TRUE(foreign_dir.CreateUniqueTempDir());
  base::FilePath foreign_path =
      foreign_dir.GetPath().AppendASCII("foreign_file");
  ASSERT_TRUE(base::WriteFile(foreign_path, "data"));

  std::unique_ptr<FileSystemOperationContext> context(NewContext());
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            file_util()->CopyInForeignFile(context.get(), foreign_path,
                                           CreateURL(symlink_name)));
  EXPECT_EQ(0, GetSize(target_name));
}

TEST_F(LocalFileUtilTest, AccessFailForFileUnderSymlink) {
  const char* target_dir_name = "target_dir";
  base::FilePath target_dir_path = LocalPath(target_dir_name);
  EXPECT_TRUE(base::CreateDirectory(target_dir_path));

  const char* target_file_name = "target_dir/target_file";
  base::File target_file = CreateFile(target_file_name);
  EXPECT_TRUE(target_file.IsValid());
  EXPECT_TRUE(target_file.created());
  target_file.Close();

  const char* symlink_dir_name = "symlink_dir";
  base::FilePath symlink_dir_path = LocalPath(symlink_dir_name);
  EXPECT_TRUE(base::CreateSymbolicLink(target_dir_path, symlink_dir_path));

  std::unique_ptr<FileSystemOperationContext> context(NewContext());
  FileSystemURL url = CreateURL("symlink_dir/target_file");
  int file_flags = base::File::FLAG_OPEN | base::File::FLAG_READ;
  base::File file = file_util()->CreateOrOpen(context.get(), url, file_flags);
  EXPECT_FALSE(file.IsValid());
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND, file.error_details());

  bool created = false;
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            EnsureFileExists("symlink_dir/target_file", &created));
  EXPECT_FALSE(created);

  context = NewContext();
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            file_util()->Touch(context.get(), url, base::Time::Now(),
                               base::Time::Now()));

  context = NewContext();
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            file_util()->Truncate(context.get(), url, 1));

  context = NewContext();
  base::File::Info file_info;
  base::FilePath platform_path;
  EXPECT_EQ(
      base::File::FILE_ERROR_NOT_FOUND,
      file_util()->GetFileInfo(context.get(), url, &file_info, &platform_path));
}

TEST_F(LocalFileUtilTest, OpenSuccessForUserSelectedSymlink) {
  // Create symlink target file.
  const char* target_name = "symlink_target";
  base::File target_file = CreateFile(target_name);
  ASSERT_TRUE(target_file.IsValid());
  ASSERT_TRUE(target_file.created());
  target_file.Close();
  base::FilePath target_path = LocalPath(target_name);

  // Create symlink where target must be real file.
  const char* symlink_name = "symlink_file";
  base::FilePath symlink_path = LocalPath(symlink_name);
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, symlink_path));
  ASSERT_TRUE(FileExists(symlink_name));

  // Register user-selected symlink in isolated context.
  std::string register_name = symlink_name;
  IsolatedContext::ScopedFSHandle fs =
      IsolatedContext::GetInstance()->RegisterFileSystemForPath(
          kFileSystemTypeLocal, std::string(), symlink_path, &register_name);
  ASSERT_TRUE(fs.is_valid());

  FileSystemURL url = file_system_context()->CreateCrackedFileSystemURL(
      blink::StorageKey::CreateFromStringForTesting("http://foo/"),
      kFileSystemTypeIsolated,
      IsolatedContext::GetInstance()
          ->CreateVirtualRootPath(fs.id())
          .Append(base::FilePath::FromUTF8Unsafe(register_name)));

  // Try to open the symlink file which should succeed.
  std::unique_ptr<FileSystemOperationContext> context(NewContext());
  int file_flags = base::File::FLAG_OPEN | base::File::FLAG_READ;
  LocalFileUtil local_file_util;
  base::File file =
      local_file_util.CreateOrOpen(context.get(), url, file_flags);
  ASSERT_TRUE(file.IsValid());
  EXPECT_EQ(base::File::FILE_OK, file.error_details());
}
#endif

TEST_F(LocalFileUtilTest, EnsureFileExists) {
  const char* file_name = "foobar";
  bool created;
  ASSERT_EQ(base::File::FILE_OK, EnsureFileExists(file_name, &created));
  ASSERT_TRUE(created);

  EXPECT_TRUE(FileExists(file_name));
  EXPECT_EQ(0, GetSize(file_name));

  ASSERT_EQ(base::File::FILE_OK, EnsureFileExists(file_name, &created));
  EXPECT_FALSE(created);
}

// TODO(crbug.com/40511450): Remove this test once last_access_time has
// been removed after PPAPI has been deprecated. Fuchsia does not support touch,
// which breaks this test that relies on it. Since PPAPI is being deprecated,
// this test is excluded from the Fuchsia build.
// See https://crbug.com/1077456 for details.
#if !BUILDFLAG(IS_FUCHSIA)
TEST_F(LocalFileUtilTest, TouchFile) {
  const char* file_name = "test_file";
  base::File file = CreateFile(file_name);
  ASSERT_TRUE(file.IsValid());
  ASSERT_TRUE(file.created());

  std::unique_ptr<FileSystemOperationContext> context(NewContext());

  base::File::Info info;
  ASSERT_TRUE(base::GetFileInfo(LocalPath(file_name), &info));
  const base::Time new_accessed = info.last_accessed + base::Hours(10);
  const base::Time new_modified = info.last_modified + base::Hours(5);

  EXPECT_EQ(base::File::FILE_OK,
            file_util()->Touch(context.get(), CreateURL(file_name),
                               new_accessed, new_modified));

  ASSERT_TRUE(base::GetFileInfo(LocalPath(file_name), &info));
  EXPECT_EQ(new_accessed, info.last_accessed);
  EXPECT_EQ(new_modified, info.last_modified);
}

TEST_F(LocalFileUtilTest, TouchDirectory) {
  const char* dir_name = "test_dir";
  std::unique_ptr<FileSystemOperationContext> context(NewContext());
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->CreateDirectory(context.get(), CreateURL(dir_name),
                                         false /* exclusive */,
                                         false /* recursive */));

  base::File::Info info;
  ASSERT_TRUE(base::GetFileInfo(LocalPath(dir_name), &info));
  const base::Time new_accessed = info.last_accessed + base::Hours(10);
  const base::Time new_modified = info.last_modified + base::Hours(5);

  EXPECT_EQ(base::File::FILE_OK,
            file_util()->Touch(context.get(), CreateURL(dir_name), new_accessed,
                               new_modified));

  ASSERT_TRUE(base::GetFileInfo(LocalPath(dir_name), &info));
  EXPECT_EQ(new_accessed, info.last_accessed);
  EXPECT_EQ(new_modified, info.last_modified);
}
#endif  // !BUILDFLAG(IS_FUCHSIA)

TEST_F(LocalFileUtilTest, Truncate) {
  const char* file_name = "truncated";
  bool created;
  ASSERT_EQ(base::File::FILE_OK, EnsureFileExists(file_name, &created));
  ASSERT_TRUE(created);

  std::unique_ptr<FileSystemOperationContext> context;

  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->Truncate(context.get(), CreateURL(file_name), 1020));

  EXPECT_TRUE(FileExists(file_name));
  EXPECT_EQ(1020, GetSize(file_name));
}

TEST_F(LocalFileUtilTest, CopyFile) {
  const char* from_file = "fromfile";
  const char* to_file1 = "tofile1";
  const char* to_file2 = "tofile2";
  bool created;
  ASSERT_EQ(base::File::FILE_OK, EnsureFileExists(from_file, &created));
  ASSERT_TRUE(created);

  std::unique_ptr<FileSystemOperationContext> context;
  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->Truncate(context.get(), CreateURL(from_file), 1020));

  EXPECT_TRUE(FileExists(from_file));
  EXPECT_EQ(1020, GetSize(from_file));

  ASSERT_EQ(
      base::File::FILE_OK,
      AsyncFileTestHelper::Copy(file_system_context(), CreateURL(from_file),
                                CreateURL(to_file1)));

  context = NewContext();
  ASSERT_EQ(
      base::File::FILE_OK,
      AsyncFileTestHelper::Copy(file_system_context(), CreateURL(from_file),
                                CreateURL(to_file2)));

  EXPECT_TRUE(FileExists(from_file));
  EXPECT_EQ(1020, GetSize(from_file));
  EXPECT_TRUE(FileExists(to_file1));
  EXPECT_EQ(1020, GetSize(to_file1));
  EXPECT_TRUE(FileExists(to_file2));
  EXPECT_EQ(1020, GetSize(to_file2));
}

TEST_F(LocalFileUtilTest, CopyDirectory) {
  const char* from_dir = "fromdir";
  const char* from_file = "fromdir/fromfile";
  const char* to_dir = "todir";
  const char* to_file = "todir/fromfile";
  bool created;
  std::unique_ptr<FileSystemOperationContext> context;

  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->CreateDirectory(context.get(), CreateURL(from_dir),
                                         false, false));
  ASSERT_EQ(base::File::FILE_OK, EnsureFileExists(from_file, &created));
  ASSERT_TRUE(created);

  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->Truncate(context.get(), CreateURL(from_file), 1020));

  EXPECT_TRUE(DirectoryExists(from_dir));
  EXPECT_TRUE(FileExists(from_file));
  EXPECT_EQ(1020, GetSize(from_file));
  EXPECT_FALSE(DirectoryExists(to_dir));

  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            AsyncFileTestHelper::Copy(file_system_context(),
                                      CreateURL(from_dir), CreateURL(to_dir)));

  EXPECT_TRUE(DirectoryExists(from_dir));
  EXPECT_TRUE(FileExists(from_file));
  EXPECT_EQ(1020, GetSize(from_file));
  EXPECT_TRUE(DirectoryExists(to_dir));
  EXPECT_TRUE(FileExists(to_file));
  EXPECT_EQ(1020, GetSize(to_file));
}

TEST_F(LocalFileUtilTest, MoveFile) {
  const char* from_file = "fromfile";
  const char* to_file = "tofile";
  bool created;
  ASSERT_EQ(base::File::FILE_OK, EnsureFileExists(from_file, &created));
  ASSERT_TRUE(created);
  std::unique_ptr<FileSystemOperationContext> context;

  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->Truncate(context.get(), CreateURL(from_file), 1020));

  EXPECT_TRUE(FileExists(from_file));
  EXPECT_EQ(1020, GetSize(from_file));

  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK, AsyncFileTestHelper::Move(
                                     file_system_context(),
                                     CreateURL(from_file), CreateURL(to_file)));

  EXPECT_FALSE(FileExists(from_file));
  EXPECT_TRUE(FileExists(to_file));
  EXPECT_EQ(1020, GetSize(to_file));
}

TEST_F(LocalFileUtilTest, MoveDirectory) {
  const char* from_dir = "fromdir";
  const char* from_file = "fromdir/fromfile";
  const char* to_dir = "todir";
  const char* to_file = "todir/fromfile";
  bool created;
  std::unique_ptr<FileSystemOperationContext> context;

  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->CreateDirectory(context.get(), CreateURL(from_dir),
                                         false, false));
  ASSERT_EQ(base::File::FILE_OK, EnsureFileExists(from_file, &created));
  ASSERT_TRUE(created);

  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->Truncate(context.get(), CreateURL(from_file), 1020));

  EXPECT_TRUE(DirectoryExists(from_dir));
  EXPECT_TRUE(FileExists(from_file));
  EXPECT_EQ(1020, GetSize(from_file));
  EXPECT_FALSE(DirectoryExists(to_dir));

  context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            AsyncFileTestHelper::Move(file_system_context(),
                                      CreateURL(from_dir), CreateURL(to_dir)));

  EXPECT_FALSE(DirectoryExists(from_dir));
  EXPECT_TRUE(DirectoryExists(to_dir));
  EXPECT_TRUE(FileExists(to_file));
  EXPECT_EQ(1020, GetSize(to_file));
}

TEST_F(LocalFileUtilTest, MoveDirectory_OverwriteNonEmptyDirectoryFails) {
  const char* from_dir = "fromdir";
  const char* from_file = "fromdir/note.txt";
  const char* to_dir = "todir";
  const char* existing_file = "todir/existing.txt";

  std::unique_ptr<FileSystemOperationContext> context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->CreateDirectory(context.get(), CreateURL(from_dir),
                                         /*exclusive=*/false,
                                         /*recursive=*/false));
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->CreateDirectory(context.get(), CreateURL(to_dir),
                                         /*exclusive=*/false,
                                         /*recursive=*/false));
  ASSERT_TRUE(base::WriteFile(LocalPath(from_dir).AppendASCII("note.txt"),
                              "modified_input"));
  ASSERT_TRUE(base::WriteFile(LocalPath(to_dir).AppendASCII("existing.txt"),
                              "keep_data"));

#if BUILDFLAG(IS_POSIX)
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  base::FilePath external_file = external_dir.GetPath().AppendASCII("note.txt");
  ASSERT_TRUE(base::WriteFile(external_file, "placeholder_text"));
  ASSERT_TRUE(base::CreateSymbolicLink(
      external_dir.GetPath(), LocalPath(to_dir).AppendASCII(from_dir)));
#endif

  EXPECT_EQ(base::File::FILE_ERROR_NOT_EMPTY,
            AsyncFileTestHelper::Move(file_system_context(),
                                      CreateURL(from_dir), CreateURL(to_dir)));

  EXPECT_TRUE(DirectoryExists(from_dir));
  EXPECT_TRUE(FileExists(from_file));
  EXPECT_TRUE(FileExists(existing_file));
#if BUILDFLAG(IS_POSIX)
  std::string external_contents;
  ASSERT_TRUE(base::ReadFileToString(external_file, &external_contents));
  EXPECT_EQ("placeholder_text", external_contents);
#endif
}

#if BUILDFLAG(IS_POSIX)
TEST_F(LocalFileUtilTest, MoveDirectory_DestinationWithDanglingSymlinkFails) {
  const char* from_dir = "fromdir";
  const char* to_dir = "dangling_todir";

  std::unique_ptr<FileSystemOperationContext> context = NewContext();
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->CreateDirectory(context.get(), CreateURL(from_dir),
                                         /*exclusive=*/false,
                                         /*recursive=*/false));
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->CreateDirectory(context.get(), CreateURL(to_dir),
                                         /*exclusive=*/false,
                                         /*recursive=*/false));
  ASSERT_TRUE(
      base::WriteFile(LocalPath(from_dir).AppendASCII("note.txt"), "data"));
  ASSERT_TRUE(base::CreateSymbolicLink(
      base::FilePath(FILE_PATH_LITERAL("missing_target")),
      LocalPath(to_dir).AppendASCII("dangling")));

  EXPECT_EQ(base::File::FILE_ERROR_NOT_EMPTY,
            AsyncFileTestHelper::Move(file_system_context(),
                                      CreateURL(from_dir), CreateURL(to_dir)));
  EXPECT_TRUE(DirectoryExists(from_dir));
}
#endif  // BUILDFLAG(IS_POSIX)

// Test that CreateFileEnumerator will propagate any underlying file system
// error when walking a directory. An easy way to trigger a file system error,
// on POSIX, is to chmod a freshly created directory so that its rwx (read
// write execute) mode bits are all zero.
//
// There is an equivalent "remove permissions" mechanism on Windows, but it's
// simpler if this test is only enabled when BUILDFLAG(IS_POSIX). The
// LocalFileUtil code itself already uses the cross-platform abstractions in
// Chromium's base namespace.
#if BUILDFLAG(IS_POSIX)
TEST_F(LocalFileUtilTest, FileEnumeratorError) {
  const char* dir_name = "file_enumerator_error_dir";
  FileSystemURL dir_url = CreateURL(dir_name);
  std::string dir_path = LocalPath(dir_name).AsUTF8Unsafe();
  const char* dir_str = dir_path.c_str();

  std::unique_ptr<FileSystemOperationContext> context(NewContext());
  ASSERT_EQ(base::File::FILE_OK,
            file_util()->CreateDirectory(context.get(), dir_url,
                                         false /* exclusive */,
                                         false /* recursive */));

  // Run "enumerate the dir_name directory" twice. The first run should succeed
  // (FILE_OK). For the second run (i > 0), we chmod the directory's mode bits
  // to 0 (not readable, writable or executable) before and restore after the
  // enumeration, so that the enumeration itself (calling Next) should fail
  // with FILE_ERROR_ACCESS_DENIED.
  for (int i = 0; i < 2; i++) {
    struct stat statbuf = {0};

    if (i > 0) {
      ASSERT_EQ(0, stat(dir_str, &statbuf));
      ASSERT_EQ(0, chmod(dir_str, 0));
    }

    auto enumerator = file_util()->CreateFileEnumerator(context.get(), dir_url,
                                                        false /* recursive */);
    bool next_is_empty = enumerator->Next().empty();

    if (i > 0) {
      ASSERT_EQ(0, chmod(dir_str, statbuf.st_mode));
    }

    ASSERT_TRUE(next_is_empty);
    base::File::Error error_have = enumerator->GetError();
    base::File::Error error_want =
        (i > 0) ? base::File::FILE_ERROR_ACCESS_DENIED : base::File::FILE_OK;
    ASSERT_EQ(error_have, error_want);
  }
}

TEST_F(LocalFileUtilTest,
       IsValidLocalPathForRootRejectsRootAndAncestorSymlinks) {
  base::FilePath real_ancestor = LocalPath("real_ancestor");
  base::FilePath link_ancestor = LocalPath("link_ancestor");
  base::FilePath real_parent = link_ancestor.AppendASCII("real_parent");
  base::FilePath granted_dir = real_parent.AppendASCII("granted");
  base::FilePath nested_file = granted_dir.AppendASCII("nested/secret.txt");
  base::FilePath outside_dir = LocalPath("outside");
  ASSERT_TRUE(base::CreateDirectory(
      real_ancestor.AppendASCII("real_parent/granted/nested")));
  ASSERT_TRUE(base::CreateSymbolicLink(real_ancestor, link_ancestor));
  ASSERT_TRUE(base::CreateDirectory(outside_dir));
  ASSERT_TRUE(base::WriteFile(nested_file, "ok"));
  ASSERT_TRUE(
      base::WriteFile(outside_dir.AppendASCII("outside_secret.txt"), "nope"));

  base::FilePath canonical_parent;
  ASSERT_TRUE(base::NormalizeFilePath(real_parent, &canonical_parent));
  const LocalRootScope scope(granted_dir, canonical_parent);

  // Symlinked ancestors above `root_parent` and redundant internal `//`
  // separators beneath `granted_dir` are allowed.
  EXPECT_TRUE(LocalFileUtil::IsValidLocalPathForRoot(nested_file, scope));
  EXPECT_TRUE(LocalFileUtil::IsValidLocalPathForRoot(
      base::FilePath(granted_dir.value() +
                     FILE_PATH_LITERAL("//nested//secret.txt")),
      scope));
  EXPECT_TRUE(LocalFileUtil::IsValidLocalPathForRoot(
      base::FilePath(link_ancestor.value() +
                     FILE_PATH_LITERAL("//real_parent/granted")),
      scope));
  EXPECT_TRUE(LocalFileUtil::IsValidLocalPathForRoot(
      base::FilePath(
          link_ancestor.value() +
          FILE_PATH_LITERAL("//real_parent/granted/nested/secret.txt")),
      scope));
  EXPECT_FALSE(LocalFileUtil::IsValidLocalPathForRoot(outside_dir, scope));

  base::FilePath inner_link = granted_dir.AppendASCII("inner_link");
  ASSERT_TRUE(base::CreateSymbolicLink(outside_dir, inner_link));
  EXPECT_FALSE(LocalFileUtil::IsValidLocalPathForRoot(
      inner_link.AppendASCII("escape.txt"), scope));

  // Recursive enumeration under a scoped URL does not traverse or yield
  // symlinked subdirectories (including an unreadable outside target that would
  // trigger `FILE_ERROR_ACCESS_DENIED` if descended without `SHOW_SYM_LINKS`).
  base::FilePath outside_unreadable = LocalPath("outside_unreadable");
  ASSERT_TRUE(base::CreateDirectory(outside_unreadable));
  ASSERT_TRUE(base::SetPosixFilePermissions(outside_unreadable, 0));
  base::ScopedClosureRunner restore_permissions(base::BindOnce(
      [](const base::FilePath& dir) {
        base::SetPosixFilePermissions(dir, 0755);
      },
      outside_unreadable));
  base::FilePath unreadable_link = granted_dir.AppendASCII("unreadable_link");
  ASSERT_TRUE(base::CreateSymbolicLink(outside_unreadable, unreadable_link));

  std::unique_ptr<FileSystemOperationContext> context = NewContext();
  LocalFileUtil local_file_util;
  FileSystemURL root_url = file_system_context()->CreateCrackedFileSystemURL(
      blink::StorageKey::CreateFromStringForTesting("http://foo/"),
      kFileSystemTypeLocal, granted_dir);
  root_url.SetLocalRootScope(scope);
  std::unique_ptr<FileSystemFileUtil::AbstractFileEnumerator> enumerator =
      local_file_util.CreateFileEnumerator(context.get(), root_url,
                                           /*recursive=*/true);
  std::vector<base::FilePath> enumerated;
  for (base::FilePath next = enumerator->Next(); !next.empty();
       next = enumerator->Next()) {
    enumerated.push_back(next);
  }
  EXPECT_EQ(base::File::FILE_OK, enumerator->GetError());
  EXPECT_TRUE(std::ranges::contains(enumerated, nested_file));
  EXPECT_FALSE(std::ranges::contains(enumerated, inner_link));
  EXPECT_FALSE(std::ranges::contains(enumerated, unreadable_link));
  EXPECT_FALSE(std::ranges::contains(
      enumerated, inner_link.AppendASCII("outside_secret.txt")));

  base::FilePath replaced_root = real_parent.AppendASCII("replaced_root");
  ASSERT_TRUE(base::CreateSymbolicLink(outside_dir, replaced_root));
  EXPECT_FALSE(LocalFileUtil::IsValidLocalPathForRoot(
      replaced_root.AppendASCII("escape.txt"),
      LocalRootScope(replaced_root, canonical_parent)));

  ASSERT_TRUE(base::DeletePathRecursively(real_parent));
  ASSERT_TRUE(base::CreateSymbolicLink(outside_dir, real_parent));
  EXPECT_FALSE(LocalFileUtil::IsValidLocalPathForRoot(nested_file, scope));
}
#endif  // BUILDFLAG(IS_POSIX)

TEST_F(LocalFileUtilTest, LocalRootScopeContainment) {
  base::FilePath granted_dir = LocalPath("granted");
  base::FilePath nested_file = granted_dir.AppendASCII("nested.txt");
  base::FilePath outside_file = LocalPath("outside.txt");
  ASSERT_TRUE(base::CreateDirectory(granted_dir));
  ASSERT_TRUE(base::WriteFile(nested_file, "ok"));
  ASSERT_TRUE(base::WriteFile(outside_file, "nope"));

  base::FilePath canonical_parent;
  ASSERT_TRUE(
      base::NormalizeFilePath(granted_dir.DirName(), &canonical_parent));
  const LocalRootScope dir_scope(granted_dir, canonical_parent);

  EXPECT_TRUE(LocalFileUtil::IsValidLocalPathForRoot(granted_dir, dir_scope));
  EXPECT_TRUE(LocalFileUtil::IsValidLocalPathForRoot(nested_file, dir_scope));
  EXPECT_TRUE(LocalFileUtil::IsValidLocalPathForRoot(
      granted_dir.AppendASCII("new_dir").AppendASCII("new.txt"), dir_scope));
  EXPECT_FALSE(LocalFileUtil::IsValidLocalPathForRoot(outside_file, dir_scope));
  EXPECT_FALSE(LocalFileUtil::IsValidLocalPathForRoot(
      granted_dir.AppendASCII("..").AppendASCII("outside.txt"), dir_scope));
  EXPECT_FALSE(LocalFileUtil::IsValidLocalPathForRoot(
      granted_dir.Append(base::FilePath::kCurrentDirectory), dir_scope));
  EXPECT_FALSE(LocalFileUtil::IsValidLocalPathForRoot(
      nested_file,
      LocalRootScope(granted_dir.Append(base::FilePath::kCurrentDirectory),
                     canonical_parent)));

  std::unique_ptr<FileSystemOperationContext> context = NewContext();
  LocalFileUtil local_file_util;
  base::FilePath resolved_path;
  const blink::StorageKey key =
      blink::StorageKey::CreateFromStringForTesting("http://foo/");

  FileSystemURL escaped_url = file_system_context()->CreateCrackedFileSystemURL(
      key, kFileSystemTypeLocal, outside_file);
  escaped_url.SetLocalRootScope(dir_scope);
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            local_file_util.GetLocalFilePath(context.get(), escaped_url,
                                             &resolved_path));
  EXPECT_FALSE(LocalFileUtil::IsValidLocalPath(escaped_url));
}

namespace {

class DisableRootSymlinkCheckFeature {
 protected:
  DisableRootSymlinkCheckFeature() {
    feature_list_.InitAndDisableFeature(
        features::kFileSystemAccessLocalRootSymlinkCheck);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

class LocalFileUtilKillSwitchDisabledTest
    : private DisableRootSymlinkCheckFeature,
      public LocalFileUtilTest {};

TEST_F(LocalFileUtilKillSwitchDisabledTest, AllowsOutOfRootWhenDisabled) {
  base::FilePath granted_dir = LocalPath("granted");
  base::FilePath outside_file = LocalPath("outside.txt");
  ASSERT_TRUE(base::CreateDirectory(granted_dir));
  ASSERT_TRUE(base::WriteFile(outside_file, "ok"));

  base::FilePath canonical_parent;
  ASSERT_TRUE(
      base::NormalizeFilePath(granted_dir.DirName(), &canonical_parent));
  const LocalRootScope dir_scope(granted_dir, canonical_parent);

  EXPECT_TRUE(LocalFileUtil::IsValidLocalPathForRoot(outside_file, dir_scope));

  FileSystemURL escaped_url = file_system_context()->CreateCrackedFileSystemURL(
      blink::StorageKey::CreateFromStringForTesting("http://foo/"),
      kFileSystemTypeLocal, outside_file);
  escaped_url.SetLocalRootScope(dir_scope);
  EXPECT_TRUE(LocalFileUtil::IsValidLocalPath(escaped_url));

  std::unique_ptr<FileSystemOperationContext> context = NewContext();
  LocalFileUtil local_file_util;
  base::FilePath resolved_path;
  EXPECT_EQ(base::File::FILE_OK,
            local_file_util.GetLocalFilePath(context.get(), escaped_url,
                                             &resolved_path));
}

}  // namespace storage
