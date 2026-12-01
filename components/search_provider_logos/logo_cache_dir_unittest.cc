// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_provider_logos/logo_cache_dir.h"

#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_POSIX)
#include <fcntl.h>
#include <sys/stat.h>

#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#endif

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
#include <unistd.h>
#endif

namespace search_provider_logos {

namespace {

constexpr base::FilePath::CharType kTestFileName[] =
    FILE_PATH_LITERAL("test_file");

// Android SELinux denies link() for untrusted apps.
#if BUILDFLAG(IS_WIN) || (BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID))
bool CreateHardLinkForTest(const base::FilePath& existing_file,
                           const base::FilePath& link_path) {
#if BUILDFLAG(IS_WIN)
  return base::CreateWinHardLink(link_path, existing_file);
#else
  return link(existing_file.value().c_str(), link_path.value().c_str()) == 0;
#endif
}
#endif

class LogoCacheDirTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(parent_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(external_dir_.CreateUniqueTempDir());
    cache_dir_path_ = parent_dir_.GetPath().Append(FILE_PATH_LITERAL("cache"));
  }

  bool WriteString(LogoCacheDir& dir, std::string_view data) {
    return dir.WriteFile(kTestFileName, base::as_byte_span(data));
  }

  std::string ReadExternal(const base::FilePath& path) {
    std::string contents;
    EXPECT_TRUE(base::ReadFileToString(path, &contents));
    return contents;
  }

  base::ScopedTempDir parent_dir_;
  base::ScopedTempDir external_dir_;
  base::FilePath cache_dir_path_;
};

TEST_F(LogoCacheDirTest, OpenReadWriteRemove) {
  EXPECT_FALSE(LogoCacheDir::Open(base::FilePath(), /*create_if_missing=*/true)
                   .IsValid());
  EXPECT_FALSE(LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/false)
                   .IsValid());

  LogoCacheDir dir =
      LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/true);
  ASSERT_TRUE(dir.IsValid());
  EXPECT_TRUE(base::DirectoryExists(cache_dir_path_));

  std::string contents;
  EXPECT_FALSE(dir.ReadFile(kTestFileName, &contents));
  EXPECT_TRUE(dir.RemoveFile(kTestFileName));

  EXPECT_TRUE(WriteString(dir, "hello"));
  EXPECT_TRUE(dir.ReadFile(kTestFileName, &contents));
  EXPECT_EQ("hello", contents);

  EXPECT_TRUE(WriteString(dir, "world"));
  EXPECT_TRUE(dir.ReadFile(kTestFileName, &contents));
  EXPECT_EQ("world", contents);

  EXPECT_TRUE(dir.RemoveFile(kTestFileName));
  EXPECT_FALSE(dir.ReadFile(kTestFileName, &contents));
}

TEST_F(LogoCacheDirTest, RejectsDirectoryAtFilePath) {
  LogoCacheDir dir =
      LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/true);
  ASSERT_TRUE(dir.IsValid());

  base::FilePath file_as_dir = cache_dir_path_.Append(kTestFileName);
  ASSERT_TRUE(base::CreateDirectory(file_as_dir));

  std::string contents;
  EXPECT_FALSE(dir.ReadFile(kTestFileName, &contents));
  EXPECT_TRUE(base::DirectoryExists(file_as_dir));

  // Writing over a non-empty directory must fail and preserve its contents.
  base::FilePath nested = file_as_dir.Append(FILE_PATH_LITERAL("nested_file"));
  ASSERT_TRUE(base::WriteFile(nested, "keep"));
  EXPECT_FALSE(WriteString(dir, "overwrite"));
  EXPECT_TRUE(base::PathExists(nested));
}

#if BUILDFLAG(IS_WIN) || (BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID))
TEST_F(LogoCacheDirTest, WriteDoesNotModifyHardLinkTarget) {
  ASSERT_TRUE(base::CreateDirectory(cache_dir_path_));
  base::FilePath existing_target =
      parent_dir_.GetPath().Append(FILE_PATH_LITERAL("existing_target"));
  ASSERT_TRUE(base::WriteFile(existing_target, "original"));
  ASSERT_TRUE(CreateHardLinkForTest(existing_target,
                                    cache_dir_path_.Append(kTestFileName)));

  LogoCacheDir dir =
      LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/false);
  ASSERT_TRUE(dir.IsValid());
  EXPECT_TRUE(WriteString(dir, "new_data"));
  EXPECT_EQ("original", ReadExternal(existing_target));

  std::string cache_contents;
  EXPECT_TRUE(dir.ReadFile(kTestFileName, &cache_contents));
  EXPECT_EQ("new_data", cache_contents);
}
#endif

#if BUILDFLAG(IS_POSIX)
TEST_F(LogoCacheDirTest, DoesNotFollowFileSymlinks) {
  LogoCacheDir dir =
      LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/true);
  ASSERT_TRUE(dir.IsValid());

  base::FilePath existing_target =
      external_dir_.GetPath().Append(FILE_PATH_LITERAL("existing_target"));
  ASSERT_TRUE(base::WriteFile(existing_target, "original"));
  base::FilePath link_path = cache_dir_path_.Append(kTestFileName);
  ASSERT_TRUE(base::CreateSymbolicLink(existing_target, link_path));

  std::string contents;
  EXPECT_FALSE(dir.ReadFile(kTestFileName, &contents));
  EXPECT_TRUE(WriteString(dir, "new_data"));
  EXPECT_EQ("original", ReadExternal(existing_target));
  EXPECT_FALSE(base::IsLink(link_path));

  base::FilePath non_existent_target =
      external_dir_.GetPath().Append(FILE_PATH_LITERAL("non_existent_target"));
  ASSERT_TRUE(base::DeleteFile(link_path));
  ASSERT_TRUE(base::CreateSymbolicLink(non_existent_target, link_path));
  EXPECT_TRUE(WriteString(dir, "new_data"));
  EXPECT_FALSE(base::PathExists(non_existent_target));
  EXPECT_FALSE(base::IsLink(link_path));
}

TEST_F(LogoCacheDirTest, RejectsSymlinkedDirectoryAndParent) {
  // Symlinked cache directory (both bare and with trailing separator).
  ASSERT_TRUE(
      base::CreateSymbolicLink(external_dir_.GetPath(), cache_dir_path_));
  EXPECT_FALSE(LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/false)
                   .IsValid());
  EXPECT_FALSE(LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/true)
                   .IsValid());
  base::FilePath with_trailing_sep(cache_dir_path_.value() +
                                   FILE_PATH_LITERAL("/"));
  EXPECT_FALSE(LogoCacheDir::Open(with_trailing_sep, /*create_if_missing=*/true)
                   .IsValid());

  // Dangling symlink at cache directory must not create target.
  ASSERT_TRUE(base::DeleteFile(cache_dir_path_));
  base::FilePath non_existent_dir =
      external_dir_.GetPath().Append(FILE_PATH_LITERAL("non_existent_dir"));
  ASSERT_TRUE(base::CreateSymbolicLink(non_existent_dir, cache_dir_path_));
  EXPECT_FALSE(LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/true)
                   .IsValid());
  EXPECT_FALSE(base::PathExists(non_existent_dir));

  // Symlinked parent directory must not allow creating nested cache dir.
  ASSERT_TRUE(base::DeleteFile(cache_dir_path_));
  base::FilePath symlink_parent =
      parent_dir_.GetPath().Append(FILE_PATH_LITERAL("symlink_parent"));
  ASSERT_TRUE(
      base::CreateSymbolicLink(external_dir_.GetPath(), symlink_parent));
  base::FilePath nested_cache =
      symlink_parent.Append(FILE_PATH_LITERAL("nested_cache"));
  EXPECT_FALSE(
      LogoCacheDir::Open(nested_cache, /*create_if_missing=*/true).IsValid());
  EXPECT_FALSE(base::PathExists(
      external_dir_.GetPath().Append(FILE_PATH_LITERAL("nested_cache"))));
}

TEST_F(LogoCacheDirTest, DirectorySwapAfterOpenDoesNotRedirectOperations) {
  base::FilePath external_file = external_dir_.GetPath().Append(kTestFileName);
  ASSERT_TRUE(base::WriteFile(external_file, "external_secret"));

  LogoCacheDir dir =
      LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/true);
  ASSERT_TRUE(dir.IsValid());
  ASSERT_TRUE(WriteString(dir, "initial"));

  // Swap `cache_dir_path_` for a symlink to `external_dir_` while `dir` is
  // open.
  base::FilePath moved_dir =
      parent_dir_.GetPath().Append(FILE_PATH_LITERAL("moved_cache"));
  ASSERT_TRUE(base::Move(cache_dir_path_, moved_dir));
  ASSERT_TRUE(
      base::CreateSymbolicLink(external_dir_.GetPath(), cache_dir_path_));

  // Operations on the already-open handle remain bound to the original inode
  // and must not read, overwrite, or delete `external_file`.
  std::string contents;
  EXPECT_TRUE(dir.ReadFile(kTestFileName, &contents));
  EXPECT_EQ("initial", contents);

  EXPECT_TRUE(WriteString(dir, "updated"));
  EXPECT_EQ("external_secret", ReadExternal(external_file));

  EXPECT_TRUE(dir.RemoveFile(kTestFileName));
  EXPECT_TRUE(base::PathExists(external_file));
  EXPECT_FALSE(base::PathExists(moved_dir.Append(kTestFileName)));
}

TEST_F(LogoCacheDirTest, ReadRejectsFifoWithoutBlocking) {
  LogoCacheDir dir =
      LogoCacheDir::Open(cache_dir_path_, /*create_if_missing=*/true);
  ASSERT_TRUE(dir.IsValid());

  base::FilePath fifo_path = cache_dir_path_.Append(kTestFileName);
  ASSERT_EQ(0, mkfifo(fifo_path.value().c_str(), 0600));
  base::ScopedFD writer(
      HANDLE_EINTR(open(fifo_path.value().c_str(), O_RDWR | O_NONBLOCK)));
  ASSERT_TRUE(writer.is_valid());

  std::string contents;
  EXPECT_FALSE(dir.ReadFile(kTestFileName, &contents));
}
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace

}  // namespace search_provider_logos
