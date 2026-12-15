// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/public/common/download_file_utils.h"

#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/string_view_util.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_POSIX)
#include <errno.h>
#include <fcntl.h>

#include "base/files/file_enumerator.h"
#include "base/files/scoped_file.h"
#include "base/test/scoped_feature_list.h"
#include "components/download/public/common/download_features.h"
#endif  // BUILDFLAG(IS_POSIX)

namespace download {
namespace {

#if BUILDFLAG(IS_POSIX)
void VerifyFileContentAndPermissions(const base::FilePath& path,
                                     std::string_view expected_data,
                                     int expected_mode) {
  std::string actual_data;
  ASSERT_TRUE(base::ReadFileToString(path, &actual_data));
  EXPECT_EQ(expected_data, actual_data);

  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(path, &mode));
  EXPECT_EQ(expected_mode, mode);
}
#endif  // BUILDFLAG(IS_POSIX)

class DownloadFileUtilsTest : public testing::Test {
 public:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

 protected:
  base::ScopedTempDir temp_dir_;
};

TEST_F(DownloadFileUtilsTest, WriteFileAtomicallyWithPermissionsNewFile) {
  base::FilePath file_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("new_file.txt"));
  const std::string content = "hello atomic write";

  EXPECT_TRUE(WriteFileAtomicallyWithPermissions(file_path,
                                                 base::as_byte_span(content)));

  std::string actual_content;
  ASSERT_TRUE(base::ReadFileToString(file_path, &actual_content));
  EXPECT_EQ(content, actual_content);
}

TEST_F(DownloadFileUtilsTest,
       WriteFileAtomicallyWithPermissionsOverwritesExistingFile) {
  base::FilePath file_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("overwrite.txt"));
  ASSERT_TRUE(base::WriteFile(file_path, "old_content"));

  base::File::Info initial_info;
  ASSERT_TRUE(base::GetFileInfo(file_path, &initial_info));

  const std::string new_content = "new_atomic_content";
  EXPECT_TRUE(WriteFileAtomicallyWithPermissions(
      file_path, base::as_byte_span(new_content)));

  std::string actual_content;
  ASSERT_TRUE(base::ReadFileToString(file_path, &actual_content));
  EXPECT_EQ(new_content, actual_content);

  base::File::Info updated_info;
  ASSERT_TRUE(base::GetFileInfo(file_path, &updated_info));

  EXPECT_GE(updated_info.last_modified, initial_info.last_modified);
}

TEST_F(DownloadFileUtilsTest, ReplaceFileWithPermissionsSuccess) {
  base::FilePath from_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from.txt"));
  base::FilePath to_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("to.txt"));

  ASSERT_TRUE(base::WriteFile(from_path, "from_data"));
  ASSERT_TRUE(base::WriteFile(to_path, "to_data"));

  EXPECT_TRUE(ReplaceFileWithPermissions(from_path, to_path));
  EXPECT_FALSE(base::PathExists(from_path));

  std::string actual_content;
  ASSERT_TRUE(base::ReadFileToString(to_path, &actual_content));
  EXPECT_EQ("from_data", actual_content);
}

#if BUILDFLAG(IS_POSIX)
TEST_F(DownloadFileUtilsTest, ReplaceFileWithPermissionsFromSymlinkFails) {
  base::FilePath target_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("target.txt"));
  base::FilePath from_symlink =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from_symlink.txt"));
  base::FilePath to_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("to.txt"));

  ASSERT_TRUE(base::WriteFile(target_path, "target_data"));
  ASSERT_TRUE(base::SetPosixFilePermissions(target_path, 0600));
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, from_symlink));

  errno = 0;
  EXPECT_FALSE(ReplaceFileWithPermissions(from_symlink, to_path));
  EXPECT_EQ(ELOOP, errno);
  EXPECT_FALSE(base::PathExists(to_path));

  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(target_path, "target_data", 0600));
}

TEST_F(DownloadFileUtilsTest,
       ReplaceFileWithPermissionsToSymlinkDoesNotModifyTarget) {
  base::FilePath from_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from.txt"));
  base::FilePath target_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("target.txt"));
  base::FilePath to_symlink =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("to_symlink.txt"));

  ASSERT_TRUE(base::WriteFile(from_path, "from_data"));
  ASSERT_TRUE(base::WriteFile(target_path, "target_data"));
  ASSERT_TRUE(base::SetPosixFilePermissions(target_path, 0700));
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, to_symlink));

  EXPECT_TRUE(ReplaceFileWithPermissions(from_path, to_symlink));
  EXPECT_FALSE(base::PathExists(from_path));
  EXPECT_FALSE(base::IsLink(to_symlink));

  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(target_path, "target_data", 0700));

  // Verify the replacement did not inherit the symlink target's 0700 mode when
  // the symlink was replaced with a fresh regular file.
  base::FilePath default_file =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("default_umask.txt"));
  ASSERT_TRUE(base::WriteFile(default_file, ""));
  int default_mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(default_file, &default_mode));
  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(to_symlink, "from_data", default_mode));
}

TEST_F(DownloadFileUtilsTest,
       ReplaceFileWithPermissionsDanglingSymlinkDoesNotCreateTarget) {
  base::FilePath from_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from.txt"));
  base::FilePath missing_target =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("missing_target.txt"));
  base::FilePath dangling_symlink =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("dangling_symlink.txt"));

  ASSERT_TRUE(base::WriteFile(from_path, "from_data"));
  ASSERT_TRUE(base::CreateSymbolicLink(missing_target, dangling_symlink));

  EXPECT_TRUE(ReplaceFileWithPermissions(from_path, dangling_symlink));
  EXPECT_FALSE(base::PathExists(missing_target));
  EXPECT_FALSE(base::IsLink(dangling_symlink));

  std::string actual_content;
  ASSERT_TRUE(base::ReadFileToString(dangling_symlink, &actual_content));
  EXPECT_EQ("from_data", actual_content);
}

TEST_F(DownloadFileUtilsTest, ReplaceFileWithPermissionsRejectsNonRegularFile) {
  base::FilePath from_dir =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from_dir"));
  base::FilePath to_file =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("to_file.txt"));
  ASSERT_TRUE(base::CreateDirectory(from_dir));

  errno = 0;
  EXPECT_FALSE(ReplaceFileWithPermissions(from_dir, to_file));
  EXPECT_EQ(EINVAL, errno);

  base::FilePath from_file =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from_file.txt"));
  base::FilePath to_dir =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("to_dir"));
  ASSERT_TRUE(base::WriteFile(from_file, "from_data"));
  ASSERT_TRUE(base::CreateDirectory(to_dir));

  errno = 0;
  EXPECT_FALSE(ReplaceFileWithPermissions(from_file, to_dir));
  EXPECT_EQ(EINVAL, errno);
}

TEST_F(DownloadFileUtilsTest,
       ReplaceFileWithPermissionsPreservesExistingRegularFileMode) {
  base::FilePath from_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from.txt"));
  base::FilePath to_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("to.txt"));

  ASSERT_TRUE(base::WriteFile(from_path, "from_data"));
  ASSERT_TRUE(base::SetPosixFilePermissions(from_path, 0600));
  ASSERT_TRUE(base::WriteFile(to_path, "old_data"));
  ASSERT_TRUE(base::SetPosixFilePermissions(to_path, 0640));

  EXPECT_TRUE(ReplaceFileWithPermissions(from_path, to_path));
  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(to_path, &mode));
  EXPECT_EQ(0640, mode);
}

TEST_F(DownloadFileUtilsTest,
       ReplaceFileWithPermissionsInDirRejectsExistingSymlink) {
  base::FilePath from_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from.txt"));
  base::FilePath target_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("target.txt"));
  base::FilePath to_symlink =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("to_symlink.txt"));

  ASSERT_TRUE(base::WriteFile(from_path, "from_data"));
  ASSERT_TRUE(base::WriteFile(target_path, "target_data"));
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, to_symlink));

  base::ScopedFD dir_fd(open(temp_dir_.GetPath().value().c_str(),
                             O_RDONLY | O_DIRECTORY | O_CLOEXEC));
  ASSERT_TRUE(dir_fd.is_valid());

  errno = 0;
  EXPECT_FALSE(ReplaceFileWithPermissionsInDir(
      from_path, dir_fd.get(), to_symlink.BaseName(),
      /*reject_existing_symlink=*/true));
  EXPECT_EQ(ELOOP, errno);
  EXPECT_TRUE(base::IsLink(to_symlink));
  EXPECT_TRUE(base::PathExists(from_path));

  std::string target_content;
  ASSERT_TRUE(base::ReadFileToString(target_path, &target_content));
  EXPECT_EQ("target_data", target_content);
}

TEST_F(DownloadFileUtilsTest, ReplaceFileWithPermissionsInDirValidatesInputs) {
  base::FilePath from_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from.txt"));
  ASSERT_TRUE(base::WriteFile(from_path, "from_data"));

  errno = 0;
  EXPECT_FALSE(ReplaceFileWithPermissionsInDir(
      from_path, /*to_dir_fd=*/-1, base::FilePath(FILE_PATH_LITERAL("to.txt")),
      /*reject_existing_symlink=*/false));
  EXPECT_EQ(EINVAL, errno);

  base::ScopedFD dir_fd(open(temp_dir_.GetPath().value().c_str(),
                             O_RDONLY | O_DIRECTORY | O_CLOEXEC));
  ASSERT_TRUE(dir_fd.is_valid());

  for (const char* invalid_name : {"", ".", "..", "sub/file.txt", "/abs.txt"}) {
    errno = 0;
    EXPECT_FALSE(ReplaceFileWithPermissionsInDir(
        from_path, dir_fd.get(), base::FilePath(invalid_name),
        /*reject_existing_symlink=*/false))
        << "Expected EINVAL for basename: " << invalid_name;
    EXPECT_EQ(EINVAL, errno);
  }
}

TEST_F(DownloadFileUtilsTest, ReplaceFileWithPermissionsFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPreventDownloadSymlinkTraversal);

  base::FilePath from_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("from.txt"));
  base::FilePath to_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("to.txt"));

  ASSERT_TRUE(base::WriteFile(from_path, "from_data"));
  ASSERT_TRUE(base::WriteFile(to_path, "old_data"));
  ASSERT_TRUE(base::SetPosixFilePermissions(to_path, 0640));

  EXPECT_TRUE(ReplaceFileWithPermissions(from_path, to_path));
  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(to_path, &mode));
  EXPECT_EQ(0640, mode);

  // Moving from a non-existent source should fail.
  base::FilePath missing_from =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("missing.txt"));
  base::FilePath new_to =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("new_to.txt"));
  EXPECT_FALSE(ReplaceFileWithPermissions(missing_from, new_to));
}

TEST_F(DownloadFileUtilsTest, CopyFileCrossDeviceNoFollowMultiChunkAndMode) {
  base::FilePath from_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("large_from.bin"));
  base::FilePath to_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("large_to.bin"));

  // Exceed 64 KiB to exercise multi-chunk copying.
  const std::string payload(100 * 1024, 'A');
  ASSERT_TRUE(base::WriteFile(from_path, payload));
  ASSERT_TRUE(base::WriteFile(to_path, "original_destination"));

  EXPECT_TRUE(CopyFileCrossDeviceNoFollowForTesting(from_path, to_path, 0640));
  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(to_path, payload, 0640));

  // If the destination is an existing directory, atomic `renameat()` fails and
  // cleans up the temporary sibling file without leaving stray temp files.
  base::FilePath dest_dir =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("dest_dir"));
  ASSERT_TRUE(base::CreateDirectory(dest_dir));
  EXPECT_FALSE(
      CopyFileCrossDeviceNoFollowForTesting(from_path, dest_dir, 0640));
  EXPECT_TRUE(base::DirectoryExists(dest_dir));

  // When `reject_existing_symlink` is true, copying onto an existing symlink
  // fails with `ELOOP`, leaves the symlink/target untouched, and cleans up the
  // temporary sibling file.
  base::FilePath symlink_target =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("symlink_target.txt"));
  base::FilePath dest_symlink =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("dest_symlink.txt"));
  ASSERT_TRUE(base::WriteFile(symlink_target, "target_data"));
  ASSERT_TRUE(base::CreateSymbolicLink(symlink_target, dest_symlink));
  errno = 0;
  EXPECT_FALSE(CopyFileCrossDeviceNoFollowForTesting(
      from_path, dest_symlink, 0640, /*reject_existing_symlink=*/true));
  EXPECT_EQ(ELOOP, errno);
  EXPECT_TRUE(base::IsLink(dest_symlink));
  std::string target_content;
  ASSERT_TRUE(base::ReadFileToString(symlink_target, &target_content));
  EXPECT_EQ("target_data", target_content);

  // When `reject_existing_symlink` is false (as in
  // `BaseFile::MoveFileAndAdjustPermissions()`), copying onto an existing
  // symlink atomically replaces the symlink itself and leaves the target
  // untouched.
  EXPECT_TRUE(CopyFileCrossDeviceNoFollowForTesting(
      from_path, dest_symlink, 0640, /*reject_existing_symlink=*/false));
  EXPECT_FALSE(base::IsLink(dest_symlink));
  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(dest_symlink, payload, 0640));
  target_content.clear();
  ASSERT_TRUE(base::ReadFileToString(symlink_target, &target_content));
  EXPECT_EQ("target_data", target_content);

  base::FileEnumerator enumerator(temp_dir_.GetPath(), /*recursive=*/false,
                                  base::FileEnumerator::FILES);
  for (base::FilePath name = enumerator.Next(); !name.empty();
       name = enumerator.Next()) {
    EXPECT_FALSE(name.BaseName().value().starts_with(".crdownload_tmp_"))
        << "Found leftover temp file: " << name;
  }
}

TEST_F(DownloadFileUtilsTest,
       OpenDirNoFollowPinsTrailingComponentsAndRejectsInvalidPaths) {
  // Valid 1-, 2-, and 3-component directories (with and without trailing sep).
  base::FilePath single_dir = temp_dir_.GetPath().AppendASCII("single");
  ASSERT_TRUE(base::CreateDirectory(single_dir));
  EXPECT_TRUE(OpenDirNoFollow(single_dir).is_valid());
  EXPECT_TRUE(OpenDirNoFollow(single_dir.AsEndingWithSeparator()).is_valid());

  base::FilePath two_level =
      temp_dir_.GetPath().AppendASCII("CustomParent").AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(two_level));
  EXPECT_TRUE(OpenDirNoFollow(two_level).is_valid());

  base::FilePath three_level = temp_dir_.GetPath()
                                   .AppendASCII("Default")
                                   .AppendASCII("Download Service")
                                   .AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(three_level));
  EXPECT_TRUE(OpenDirNoFollow(three_level).is_valid());
  EXPECT_TRUE(OpenDirNoFollow(three_level.AsEndingWithSeparator()).is_valid());

  // Symlink at each of the 3 pinned levels fails with `ELOOP`.
  base::FilePath target_dir = temp_dir_.GetPath().AppendASCII("target");
  ASSERT_TRUE(base::CreateDirectory(target_dir));

  base::FilePath link_leaf = temp_dir_.GetPath().AppendASCII("link_leaf");
  ASSERT_TRUE(base::CreateSymbolicLink(target_dir, link_leaf));
  errno = 0;
  EXPECT_FALSE(OpenDirNoFollow(link_leaf).is_valid());
  EXPECT_TRUE(errno == ELOOP || errno == ENOTDIR);

  base::FilePath target_with_files =
      temp_dir_.GetPath().AppendASCII("target_with_files");
  ASSERT_TRUE(base::CreateDirectory(target_with_files.AppendASCII("Files")));
  base::FilePath link_service = temp_dir_.GetPath().AppendASCII("link_service");
  ASSERT_TRUE(base::CreateSymbolicLink(target_with_files, link_service));
  errno = 0;
  EXPECT_FALSE(OpenDirNoFollow(link_service.AppendASCII("Files")).is_valid());
  EXPECT_TRUE(errno == ELOOP || errno == ENOTDIR);

  base::FilePath target_profile =
      temp_dir_.GetPath().AppendASCII("target_profile");
  ASSERT_TRUE(base::CreateDirectory(
      target_profile.AppendASCII("Download Service").AppendASCII("Files")));
  base::FilePath link_profile = temp_dir_.GetPath().AppendASCII("ProfileLink");
  ASSERT_TRUE(base::CreateSymbolicLink(target_profile, link_profile));
  errno = 0;
  EXPECT_FALSE(
      OpenDirNoFollow(
          link_profile.AppendASCII("Download Service").AppendASCII("Files"))
          .is_valid());
  EXPECT_TRUE(errno == ELOOP || errno == ENOTDIR);

  // Invalid inputs (`.`, `..`, empty, `/`, relative) fail with `EINVAL`.
  for (const base::FilePath& invalid : {
           base::FilePath(),
           base::FilePath(FILE_PATH_LITERAL("/")),
           base::FilePath(FILE_PATH_LITERAL(".")),
           base::FilePath(FILE_PATH_LITERAL("relative")),
           base::FilePath(FILE_PATH_LITERAL("relative/Files")),
           three_level.AppendASCII("."),
           temp_dir_.GetPath()
               .AppendASCII("Default")
               .AppendASCII("Download Service")
               .AppendASCII(".")
               .AppendASCII("Files"),
           three_level.AppendASCII("..").AppendASCII("Files"),
       }) {
    errno = 0;
    EXPECT_FALSE(OpenDirNoFollow(invalid).is_valid())
        << "Expected EINVAL for: " << invalid;
    EXPECT_EQ(EINVAL, errno);
  }

  // Missing path -> `ENOENT`, regular file -> `ENOTDIR`.
  errno = 0;
  EXPECT_FALSE(
      OpenDirNoFollow(temp_dir_.GetPath().AppendASCII("missing")).is_valid());
  EXPECT_EQ(ENOENT, errno);

  base::FilePath regular_file = temp_dir_.GetPath().AppendASCII("regular.txt");
  ASSERT_TRUE(base::WriteFile(regular_file, "data"));
  errno = 0;
  EXPECT_FALSE(OpenDirNoFollow(regular_file).is_valid());
  EXPECT_EQ(ENOTDIR, errno);
}

TEST_F(DownloadFileUtilsTest,
       ReplaceFileWithPermissionsInDirsValidatesAndMoves) {
  base::FilePath src_dir = temp_dir_.GetPath().AppendASCII("src");
  base::FilePath dst_dir = temp_dir_.GetPath().AppendASCII("dst");
  ASSERT_TRUE(base::CreateDirectory(src_dir));
  ASSERT_TRUE(base::CreateDirectory(dst_dir));

  base::ScopedFD src_fd = OpenDirNoFollow(src_dir);
  base::ScopedFD dst_fd = OpenDirNoFollow(dst_dir);
  ASSERT_TRUE(src_fd.is_valid());
  ASSERT_TRUE(dst_fd.is_valid());

  // Invalid dir FDs and basenames fail with `EINVAL`.
  errno = 0;
  EXPECT_FALSE(ReplaceFileWithPermissionsInDirs(
      -1, base::FilePath(FILE_PATH_LITERAL("a")), dst_fd.get(),
      base::FilePath(FILE_PATH_LITERAL("b"))));
  EXPECT_EQ(EINVAL, errno);

  errno = 0;
  EXPECT_FALSE(ReplaceFileWithPermissionsInDirs(
      src_fd.get(), base::FilePath(FILE_PATH_LITERAL("sub/a")), dst_fd.get(),
      base::FilePath(FILE_PATH_LITERAL("b"))));
  EXPECT_EQ(EINVAL, errno);

  // Leaf symlink source fails with `ELOOP`.
  base::FilePath real_target = temp_dir_.GetPath().AppendASCII("secret.txt");
  ASSERT_TRUE(base::WriteFile(real_target, "secret"));
  ASSERT_TRUE(
      base::CreateSymbolicLink(real_target, src_dir.AppendASCII("link.bin")));
  errno = 0;
  EXPECT_FALSE(ReplaceFileWithPermissionsInDirs(
      src_fd.get(), base::FilePath(FILE_PATH_LITERAL("link.bin")), dst_fd.get(),
      base::FilePath(FILE_PATH_LITERAL("out.bin"))));
  EXPECT_EQ(ELOOP, errno);

  // Valid regular file move succeeds and preserves existing destination mode.
  base::FilePath src_file = src_dir.AppendASCII("payload.bin");
  base::FilePath dst_file = dst_dir.AppendASCII("dest.bin");
  ASSERT_TRUE(base::WriteFile(src_file, "new_payload"));
  ASSERT_TRUE(base::WriteFile(dst_file, "old_dest"));
  ASSERT_TRUE(base::SetPosixFilePermissions(dst_file, 0640));

  EXPECT_TRUE(ReplaceFileWithPermissionsInDirs(
      src_fd.get(), base::FilePath(FILE_PATH_LITERAL("payload.bin")),
      dst_fd.get(), base::FilePath(FILE_PATH_LITERAL("dest.bin"))));
  EXPECT_FALSE(base::PathExists(src_file));
  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(dst_file, "new_payload", 0640));
}
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace
}  // namespace download
