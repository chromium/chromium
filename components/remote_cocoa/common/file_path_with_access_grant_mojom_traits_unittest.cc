// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <vector>

#include "base/byte_size.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/scoped_feature_list.h"
#include "components/remote_cocoa/common/file_path_with_access_grant.h"
#include "components/remote_cocoa/common/file_path_with_access_grant.mojom.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remote_cocoa {
namespace {

TEST(FilePathWithAccessGrantMojomTraitsTest, ExistingFileDirAndSymlink) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const base::FilePath file_path = temp_dir.GetPath().Append("sample.txt");
  const base::FilePath dir_path = temp_dir.GetPath().Append("subdir");
  const base::FilePath symlink_path = temp_dir.GetPath().Append("link.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "hello"));
  ASSERT_TRUE(base::CreateDirectory(dir_path));
  ASSERT_TRUE(base::CreateSymbolicLink(file_path, symlink_path));

  for (const base::FilePath& path : {file_path, dir_path, symlink_path}) {
    FilePathWithAccessGrant input =
        FilePathWithAccessGrant::CreateWithAccessGrant(path);
    EXPECT_TRUE(input.has_access_grant()) << path;

    FilePathWithAccessGrant output;
    ASSERT_TRUE(
        mojo::test::SerializeAndDeserialize<mojom::FilePathWithAccessGrant>(
            input, output));
    EXPECT_EQ(output, input);
    EXPECT_TRUE(output.AcquireAccess()) << path;
    // Symlink paths must not be rewritten to their canonical target.
    EXPECT_EQ(output.path_without_acquiring_access(), path);
  }
}

TEST(FilePathWithAccessGrantMojomTraitsTest,
     NonexistentAndRelativePathsFallback) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath missing_path =
      temp_dir.GetPath().Append("does_not_exist.txt");
  const base::FilePath relative_path("relative/file.txt");

  for (const base::FilePath& path : {missing_path, relative_path}) {
    FilePathWithAccessGrant input =
        FilePathWithAccessGrant::CreateWithAccessGrant(path);
    EXPECT_FALSE(input.has_access_grant());

    FilePathWithAccessGrant output;
    ASSERT_TRUE(
        mojo::test::SerializeAndDeserialize<mojom::FilePathWithAccessGrant>(
            input, output));
    EXPECT_FALSE(output.has_access_grant());
    EXPECT_FALSE(output.AcquireAccess());
    EXPECT_EQ(output.path_without_acquiring_access(), path);
  }
}

TEST(FilePathWithAccessGrantMojomTraitsTest, MalformedAccessGrant) {
  const base::FilePath path("/tmp/fake_path.txt");
  const std::vector<uint8_t> raw_bytes = {0xde, 0xad, 0xbe, 0xef};

  FilePathWithAccessGrant input =
      FilePathWithAccessGrant::CreateWithRawAccessGrantForTesting(path,
                                                                  raw_bytes);
  FilePathWithAccessGrant output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::FilePathWithAccessGrant>(
          input, output));
  EXPECT_EQ(output.access_grant(), raw_bytes);
  EXPECT_FALSE(output.AcquireAccess());
  EXPECT_EQ(output.path_without_acquiring_access(), path);
}

TEST(FilePathWithAccessGrantMojomTraitsTest, RejectsInvalidIpcPayloads) {
  // Access grant exceeding max size is rejected by StructTraits::Read().
  {
    FilePathWithAccessGrant oversized =
        FilePathWithAccessGrant::CreateWithRawAccessGrantForTesting(
            base::FilePath("/tmp/oversized.txt"),
            std::vector<uint8_t>(kMaxFileAccessGrantSize.InBytes() + 1, 0x42));
    FilePathWithAccessGrant output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<mojom::FilePathWithAccessGrant>(
            oversized, output));
  }

  // Non-empty access grant paired with empty or relative path is rejected.
  for (const base::FilePath& bad_path :
       {base::FilePath(), base::FilePath("relative.txt")}) {
    FilePathWithAccessGrant invalid =
        FilePathWithAccessGrant::CreateWithRawAccessGrantForTesting(
            bad_path, {0x01, 0x02, 0x03});
    FilePathWithAccessGrant output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<mojom::FilePathWithAccessGrant>(
            invalid, output));
  }
}

TEST(FilePathWithAccessGrantMojomTraitsTest,
     KillSwitchDisablesCreateAndAcquire) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path = temp_dir.GetPath().Append("sample.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "hello"));

  // Create a valid access grant while enabled.
  FilePathWithAccessGrant with_access_grant =
      FilePathWithAccessGrant::CreateWithAccessGrant(file_path);
  ASSERT_TRUE(with_access_grant.has_access_grant());

  // With kill switch disabled, neither creation nor acquisition runs.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kMacAppShimFileAccessGrants);

  FilePathWithAccessGrant created_disabled =
      FilePathWithAccessGrant::CreateWithAccessGrant(file_path);
  EXPECT_FALSE(created_disabled.has_access_grant());
  EXPECT_EQ(created_disabled.path_without_acquiring_access(), file_path);
  EXPECT_FALSE(with_access_grant.AcquireAccess());
}

TEST(FilePathWithAccessGrantMojomTraitsTest,
     WithoutAccessGrantAndBatchHelpers) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath existing = temp_dir.GetPath().Append("exists.txt");
  const base::FilePath missing = temp_dir.GetPath().Append("missing.txt");
  ASSERT_TRUE(base::WriteFile(existing, "x"));

  const std::vector<base::FilePath> paths = {existing, missing};

  auto without = WrapFilePathsWithoutAccessGrants(paths);
  ASSERT_EQ(without.size(), 2u);
  EXPECT_FALSE(without[0].has_access_grant());
  EXPECT_FALSE(without[1].has_access_grant());
  EXPECT_EQ(AcquireAccessAndExtractFilePaths(without), paths);

  auto with = CreateFilePathsWithAccessGrants(paths);
  ASSERT_EQ(with.size(), 2u);
  EXPECT_TRUE(with[0].has_access_grant());
  EXPECT_FALSE(with[1].has_access_grant());
  EXPECT_EQ(AcquireAccessAndExtractFilePaths(with), paths);
}

}  // namespace
}  // namespace remote_cocoa
