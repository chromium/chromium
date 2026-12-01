// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/support_tool/data_collector_utils.h"

#include <string>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <optional>

#include "base/test/file_path_reparse_point_win.h"
#endif  // BUILDFLAG(IS_WIN)

namespace support_tool {
namespace {

class DataCollectorUtilsTest : public ::testing::Test {
 public:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

 protected:
  base::ScopedTempDir temp_dir_;
};

TEST_F(DataCollectorUtilsTest, WriteNewFileUnderDirectoryCreatesNestedFile) {
  const base::FilePath root = temp_dir_.GetPath().AppendASCII("export_root");
  ASSERT_TRUE(base::CreateDirectory(root));
  const base::FilePath rel_path = base::FilePath(FILE_PATH_LITERAL("updater"))
                                      .AppendASCII("user")
                                      .AppendASCII("prefs.json");

  EXPECT_TRUE(WriteNewFileUnderDirectory(root, rel_path, "{\"ok\":true}"));

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(root.Append(rel_path), &contents));
  EXPECT_EQ(contents, "{\"ok\":true}");
}

TEST_F(DataCollectorUtilsTest,
       WriteNewFileUnderDirectoryAllowsTrailingSeparatorAndRejectsMissingRoot) {
  const base::FilePath existing_root =
      temp_dir_.GetPath().AsEndingWithSeparator();
  EXPECT_TRUE(WriteNewFileUnderDirectory(
      existing_root, base::FilePath::FromASCII("real_root.log"), "ok"));

  const base::FilePath missing_root =
      temp_dir_.GetPath().AppendASCII("missing_root");
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      missing_root, base::FilePath::FromASCII("not_created.log"), "nope"));
  EXPECT_FALSE(base::PathExists(missing_root));
}

TEST_F(DataCollectorUtilsTest, WriteNewFileUnderDirectoryEmptyContent) {
  const base::FilePath rel_path(FILE_PATH_LITERAL("empty.log"));
  EXPECT_TRUE(WriteNewFileUnderDirectory(temp_dir_.GetPath(), rel_path, ""));

  std::string contents = "sentinel";
  ASSERT_TRUE(
      base::ReadFileToString(temp_dir_.GetPath().Append(rel_path), &contents));
  EXPECT_TRUE(contents.empty());
}

TEST_F(DataCollectorUtilsTest, WriteNewFileUnderDirectoryRefusesExistingFile) {
  const base::FilePath rel_path(FILE_PATH_LITERAL("existing.log"));
  const base::FilePath full_path = temp_dir_.GetPath().Append(rel_path);
  ASSERT_TRUE(base::WriteFile(full_path, "original"));

  EXPECT_FALSE(
      WriteNewFileUnderDirectory(temp_dir_.GetPath(), rel_path, "overwritten"));

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(full_path, &contents));
  EXPECT_EQ(contents, "original");
}

TEST_F(DataCollectorUtilsTest,
       WriteNewFileUnderDirectoryRefusesTypeCollisions) {
  const base::FilePath staging = temp_dir_.GetPath().AppendASCII("staging");
  ASSERT_TRUE(base::CreateDirectory(staging));

  // Existing regular file at `root_dir`.
  const base::FilePath regular_root =
      temp_dir_.GetPath().AppendASCII("regular_file");
  ASSERT_TRUE(base::WriteFile(regular_root, "sentinel"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      regular_root, base::FilePath::FromASCII("child.log"), "data"));

  // Existing regular file at intermediate component.
  const base::FilePath blocker = staging.AppendASCII("updater");
  ASSERT_TRUE(base::WriteFile(blocker, "blocker"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      staging,
      base::FilePath(FILE_PATH_LITERAL("updater")).AppendASCII("prefs.json"),
      "data"));

  // Existing directory at final file leaf.
  const base::FilePath existing_dir = staging.AppendASCII("existing_dir");
  ASSERT_TRUE(base::CreateDirectory(existing_dir));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      staging, base::FilePath::FromASCII("existing_dir"), "data"));
  EXPECT_TRUE(base::DirectoryExists(existing_dir));
}

TEST_F(DataCollectorUtilsTest, WriteNewFileUnderDirectoryRefusesUnsafePaths) {
  const base::FilePath root = temp_dir_.GetPath().AppendASCII("root");
  ASSERT_TRUE(base::CreateDirectory(root));

  EXPECT_FALSE(WriteNewFileUnderDirectory(base::FilePath(),
                                          base::FilePath::FromASCII("a"), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root.Append(FILE_PATH_LITERAL("..")).AppendASCII("root"),
      base::FilePath::FromASCII("a"), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(root.Append(FILE_PATH_LITERAL(".")),
                                          base::FilePath::FromASCII("a"), "x"));
  EXPECT_FALSE(
      WriteNewFileUnderDirectory(base::FilePath(FILE_PATH_LITERAL(".")),
                                 base::FilePath::FromASCII("a"), "x"));
  EXPECT_FALSE(
      WriteNewFileUnderDirectory(base::FilePath(FILE_PATH_LITERAL("./")),
                                 base::FilePath::FromASCII("a"), "x"));
  EXPECT_FALSE(
      WriteNewFileUnderDirectory(base::FilePath(FILE_PATH_LITERAL("./subdir")),
                                 base::FilePath::FromASCII("a"), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(root, base::FilePath(), "x"));
  EXPECT_FALSE(
      WriteNewFileUnderDirectory(root, root.AppendASCII("abs.txt"), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("../escape.txt")), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("sub/../escape.txt")), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL(".")), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("./lead.txt")), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("a/./b.txt")), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("foo/")), "x"));

  EXPECT_FALSE(base::PathExists(temp_dir_.GetPath().AppendASCII("escape.txt")));
  EXPECT_FALSE(base::PathExists(root.AppendASCII("abs.txt")));
  EXPECT_FALSE(base::PathExists(root.AppendASCII("lead.txt")));
  EXPECT_FALSE(base::PathExists(root.AppendASCII("a")));
  EXPECT_FALSE(base::PathExists(root.AppendASCII("foo")));
}

TEST_F(DataCollectorUtilsTest, CreateSubdirectoryNoFollowCreatesNestedDirs) {
  const base::FilePath root = temp_dir_.GetPath().AppendASCII("existing_root");
  ASSERT_TRUE(base::CreateDirectory(root));
  const base::FilePath subdir =
      base::FilePath(FILE_PATH_LITERAL("updater")).AppendASCII("system");

  EXPECT_TRUE(CreateSubdirectoryNoFollow(root, subdir));
  EXPECT_TRUE(base::DirectoryExists(root.Append(subdir)));
  EXPECT_TRUE(CreateSubdirectoryNoFollow(root, subdir));
  EXPECT_TRUE(CreateSubdirectoryNoFollow(root, subdir.AsEndingWithSeparator()));
  EXPECT_TRUE(CreateSubdirectoryNoFollow(root, base::FilePath()));

  const base::FilePath missing_root =
      temp_dir_.GetPath().AppendASCII("missing_root");
  EXPECT_FALSE(CreateSubdirectoryNoFollow(missing_root, subdir));
  EXPECT_FALSE(base::PathExists(missing_root));
}

TEST_F(DataCollectorUtilsTest,
       CreateSubdirectoryNoFollowRefusesCollisionsAndUnsafePaths) {
  const base::FilePath staging = temp_dir_.GetPath().AppendASCII("staging");
  ASSERT_TRUE(base::CreateDirectory(staging));
  ASSERT_TRUE(base::WriteFile(staging.AppendASCII("blocker"), "x"));

  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging, base::FilePath::FromASCII("blocker")));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging, base::FilePath(FILE_PATH_LITERAL("blocker")).AppendASCII("u")));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging, base::FilePath(FILE_PATH_LITERAL("../escape"))));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging, base::FilePath(FILE_PATH_LITERAL("."))));
  EXPECT_FALSE(base::PathExists(temp_dir_.GetPath().AppendASCII("escape")));
}

#if BUILDFLAG(IS_POSIX)
TEST_F(DataCollectorUtilsTest, WriteNewFileUnderDirectoryAllowsColonOnPosix) {
  const base::FilePath rel_path =
      base::FilePath::FromASCII("Local State: settings.log");
  EXPECT_TRUE(WriteNewFileUnderDirectory(temp_dir_.GetPath(), rel_path, "ok"));

  std::string contents;
  ASSERT_TRUE(
      base::ReadFileToString(temp_dir_.GetPath().Append(rel_path), &contents));
  EXPECT_EQ(contents, "ok");
}

TEST_F(DataCollectorUtilsTest, WriteNewFileUnderDirectoryRefusesFileSymlink) {
  const base::FilePath victim = temp_dir_.GetPath().AppendASCII("victim.txt");
  ASSERT_TRUE(base::WriteFile(victim, "ORIGINAL-SENTINEL"));

  const base::FilePath staging = temp_dir_.GetPath().AppendASCII("staging");
  ASSERT_TRUE(base::CreateDirectory(staging));
  const base::FilePath link = staging.AppendASCII("prefs.json");
  ASSERT_TRUE(base::CreateSymbolicLink(victim, link));

  EXPECT_FALSE(WriteNewFileUnderDirectory(
      staging, base::FilePath::FromASCII("prefs.json"), "OVERWRITTEN"));

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(victim, &contents));
  EXPECT_EQ(contents, "ORIGINAL-SENTINEL");
  EXPECT_TRUE(base::IsLink(link));
}

TEST_F(DataCollectorUtilsTest,
       WriteNewFileUnderDirectoryRefusesDanglingFileSymlink) {
  const base::FilePath nonexistent_target =
      temp_dir_.GetPath().AppendASCII("should_not_exist.txt");
  const base::FilePath staging = temp_dir_.GetPath().AppendASCII("staging");
  ASSERT_TRUE(base::CreateDirectory(staging));
  ASSERT_TRUE(base::CreateSymbolicLink(nonexistent_target,
                                       staging.AppendASCII("prefs.json")));

  EXPECT_FALSE(WriteNewFileUnderDirectory(
      staging, base::FilePath::FromASCII("prefs.json"), "CREATED"));
  EXPECT_FALSE(base::PathExists(nonexistent_target));
}

TEST_F(DataCollectorUtilsTest, WriteNewFileUnderDirectoryRefusesSymlinkRoot) {
  const base::FilePath victim_dir =
      temp_dir_.GetPath().AppendASCII("victim_dir");
  ASSERT_TRUE(base::CreateDirectory(victim_dir));
  const base::FilePath link_root = temp_dir_.GetPath().AppendASCII("link_root");
  ASSERT_TRUE(base::CreateSymbolicLink(victim_dir, link_root));

  EXPECT_FALSE(WriteNewFileUnderDirectory(
      link_root, base::FilePath::FromASCII("escaped.txt"), "data"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      link_root.AsEndingWithSeparator(),
      base::FilePath::FromASCII("escaped_slash.txt"), "data"));
  EXPECT_FALSE(base::PathExists(victim_dir.AppendASCII("escaped.txt")));
  EXPECT_FALSE(base::PathExists(victim_dir.AppendASCII("escaped_slash.txt")));

  const base::FilePath nonexistent_dir =
      temp_dir_.GetPath().AppendASCII("nonexistent_dir");
  const base::FilePath dangling_root =
      temp_dir_.GetPath().AppendASCII("dangling_root");
  ASSERT_TRUE(base::CreateSymbolicLink(nonexistent_dir, dangling_root));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      dangling_root, base::FilePath::FromASCII("escaped.txt"), "data"));
  EXPECT_FALSE(base::PathExists(nonexistent_dir));
}

TEST_F(DataCollectorUtilsTest,
       WriteNewFileUnderDirectoryRefusesIntermediateDirectorySymlink) {
  const base::FilePath victim_dir =
      temp_dir_.GetPath().AppendASCII("victim_dir");
  ASSERT_TRUE(base::CreateDirectory(victim_dir));

  const base::FilePath staging = temp_dir_.GetPath().AppendASCII("staging");
  ASSERT_TRUE(base::CreateDirectory(staging));
  ASSERT_TRUE(
      base::CreateSymbolicLink(victim_dir, staging.AppendASCII("updater")));

  const base::FilePath rel_path = base::FilePath(FILE_PATH_LITERAL("updater"))
                                      .AppendASCII("user")
                                      .AppendASCII("updater.log");
  EXPECT_FALSE(WriteNewFileUnderDirectory(staging, rel_path, "escaped"));
  EXPECT_FALSE(base::PathExists(victim_dir.AppendASCII("user")));
}

TEST_F(DataCollectorUtilsTest, CreateSubdirectoryNoFollowRefusesSymlink) {
  const base::FilePath victim_dir =
      temp_dir_.GetPath().AppendASCII("victim_dir");
  ASSERT_TRUE(base::CreateDirectory(victim_dir));

  const base::FilePath staging = temp_dir_.GetPath().AppendASCII("staging");
  ASSERT_TRUE(base::CreateDirectory(staging));
  ASSERT_TRUE(
      base::CreateSymbolicLink(victim_dir, staging.AppendASCII("updater")));

  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging, base::FilePath::FromASCII("updater")));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging,
      base::FilePath(FILE_PATH_LITERAL("updater")).AppendASCII("user")));
  EXPECT_FALSE(base::PathExists(victim_dir.AppendASCII("user")));

  const base::FilePath link_root = temp_dir_.GetPath().AppendASCII("link_root");
  ASSERT_TRUE(base::CreateSymbolicLink(victim_dir, link_root));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(link_root, base::FilePath()));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(link_root.AsEndingWithSeparator(),
                                          base::FilePath::FromASCII("nested")));
  EXPECT_FALSE(base::PathExists(victim_dir.AppendASCII("nested")));

  const base::FilePath nonexistent_dir =
      temp_dir_.GetPath().AppendASCII("nonexistent_dir");
  ASSERT_TRUE(base::CreateSymbolicLink(nonexistent_dir,
                                       staging.AppendASCII("dangling")));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging, base::FilePath::FromASCII("dangling")));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging,
      base::FilePath(FILE_PATH_LITERAL("dangling")).AppendASCII("child")));
  EXPECT_FALSE(base::PathExists(nonexistent_dir));
}
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_WIN)
TEST_F(DataCollectorUtilsTest, RefusesWindowsDriveRelativeRootedAndAdsPaths) {
  const base::FilePath root = temp_dir_.GetPath();

  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("\\rooted.txt")), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("/rooted.txt")), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("C:escape.txt")), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("file.log:hidden")), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL("\\\\server\\share\\file.txt")),
      "x"));
  EXPECT_FALSE(
      WriteNewFileUnderDirectory(base::FilePath(FILE_PATH_LITERAL(".\\subdir")),
                                 base::FilePath::FromASCII("a"), "x"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root, base::FilePath(FILE_PATH_LITERAL(".\\lead.txt")), "x"));
}

TEST_F(DataCollectorUtilsTest, RefusesWindowsDirectoryJunctions) {
  const base::FilePath victim_dir =
      temp_dir_.GetPath().AppendASCII("victim_dir");
  ASSERT_TRUE(base::CreateDirectory(victim_dir));

  const base::FilePath root_junction =
      temp_dir_.GetPath().AppendASCII("root_junction");
  ASSERT_TRUE(base::CreateDirectory(root_junction));
  std::optional<base::test::FilePathReparsePoint> root_reparse =
      base::test::FilePathReparsePoint::Create(root_junction, victim_dir);
  ASSERT_TRUE(root_reparse.has_value());

  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root_junction, base::FilePath::FromASCII("escaped.txt"), "data"));
  EXPECT_FALSE(WriteNewFileUnderDirectory(
      root_junction.AsEndingWithSeparator(),
      base::FilePath::FromASCII("escaped_slash.txt"), "data"));
  EXPECT_FALSE(base::PathExists(victim_dir.AppendASCII("escaped.txt")));
  EXPECT_FALSE(base::PathExists(victim_dir.AppendASCII("escaped_slash.txt")));

  const base::FilePath staging = temp_dir_.GetPath().AppendASCII("staging");
  const base::FilePath sub_junction = staging.AppendASCII("updater");
  ASSERT_TRUE(base::CreateDirectory(sub_junction));
  std::optional<base::test::FilePathReparsePoint> sub_reparse =
      base::test::FilePathReparsePoint::Create(sub_junction, victim_dir);
  ASSERT_TRUE(sub_reparse.has_value());

  EXPECT_FALSE(
      WriteNewFileUnderDirectory(staging,
                                 base::FilePath(FILE_PATH_LITERAL("updater"))
                                     .AppendASCII("user")
                                     .AppendASCII("updater.log"),
                                 "escaped"));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging, base::FilePath::FromASCII("updater")));
  EXPECT_FALSE(CreateSubdirectoryNoFollow(
      staging,
      base::FilePath(FILE_PATH_LITERAL("updater")).AppendASCII("user")));
  EXPECT_FALSE(base::PathExists(victim_dir.AppendASCII("user")));
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace
}  // namespace support_tool
