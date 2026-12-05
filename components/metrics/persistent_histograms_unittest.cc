// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/persistent_histograms.h"

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

#if BUILDFLAG(IS_WIN)
bool CreateFileWithMtime(const base::FilePath& path, base::Time mtime) {
  return base::WriteFile(path, "") && base::TouchFile(path, mtime, mtime);
}
#endif  // BUILDFLAG(IS_WIN)

TEST(PersistentHistogramsTest, CleanupCreatesSpareFile) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const base::FilePath spare_file =
      GetPersistentHistogramsSpareFilePath(temp_dir.GetPath());
  EXPECT_FALSE(base::PathExists(spare_file));

  PersistentHistogramsCleanup(temp_dir.GetPath());
  task_environment.FastForwardBy(base::Minutes(2));

  EXPECT_TRUE(base::PathExists(spare_file));
}

#if BUILDFLAG(IS_WIN)
TEST(PersistentHistogramsTest, DeleteOldWindowsTempFiles) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  // Advance mock time well past the Unix and FAT32 epochs so timestamps
  // derived from `base::Time::Now() - base::Days(2)` are valid on all
  // Windows filesystems.
  task_environment.AdvanceClock(base::Days(365 * 40));

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const base::Time now = base::Time::Now();
  const base::Time old_time = now - base::Days(2);
  const base::Time recent_time = now;

  const base::FilePath old_pma_tmp =
      temp_dir.GetPath().AppendASCII("BrowserMetrics-spare.pma~RF71cb1793.TMP");
  const base::FilePath old_pma_tmp_lowercase =
      temp_dir.GetPath().AppendASCII("myfile.pma~rf1234abcd.tmp");
  const base::FilePath old_other_tmp =
      temp_dir.GetPath().AppendASCII("other.tmp");
  const base::FilePath old_rf_non_pma_tmp =
      temp_dir.GetPath().AppendASCII("Local State~RF71cb1793.TMP");
  const base::FilePath old_pma_non_tmp =
      temp_dir.GetPath().AppendASCII("BrowserMetrics-spare.pma~RF71cb1793.bak");
  const base::FilePath old_pma_file =
      temp_dir.GetPath().AppendASCII("OtherMetrics.pma");
  const base::FilePath recent_pma_tmp =
      temp_dir.GetPath().AppendASCII("Recent.pma~RF71cb1793.TMP");

  ASSERT_TRUE(CreateFileWithMtime(old_pma_tmp, old_time));
  ASSERT_TRUE(CreateFileWithMtime(old_pma_tmp_lowercase, old_time));
  ASSERT_TRUE(CreateFileWithMtime(old_other_tmp, old_time));
  ASSERT_TRUE(CreateFileWithMtime(old_rf_non_pma_tmp, old_time));
  ASSERT_TRUE(CreateFileWithMtime(old_pma_non_tmp, old_time));
  ASSERT_TRUE(CreateFileWithMtime(old_pma_file, old_time));
  ASSERT_TRUE(CreateFileWithMtime(recent_pma_tmp, recent_time));

  const base::FilePath subdir = temp_dir.GetPath().AppendASCII("subdir");
  ASSERT_TRUE(base::CreateDirectory(subdir));
  const base::FilePath nested_old_pma_tmp =
      subdir.AppendASCII("Nested.pma~RF71cb1793.TMP");
  ASSERT_TRUE(CreateFileWithMtime(nested_old_pma_tmp, old_time));

  const base::FilePath old_pma_tmp_dir =
      temp_dir.GetPath().AppendASCII("Dir.pma~RF71cb1793.TMP");
  ASSERT_TRUE(base::CreateDirectory(old_pma_tmp_dir));
  ASSERT_TRUE(base::TouchFile(old_pma_tmp_dir, old_time, old_time));

  PersistentHistogramsCleanup(temp_dir.GetPath());
  task_environment.FastForwardBy(base::Minutes(2));

  // Old Windows .pma~RF*.TMP temp files should be deleted regardless of case.
  EXPECT_FALSE(base::PathExists(old_pma_tmp));
  EXPECT_FALSE(base::PathExists(old_pma_tmp_lowercase));

  // Unrelated .tmp files, non-.tmp files, recent files, nested files, and
  // directories should be preserved.
  EXPECT_TRUE(base::PathExists(old_other_tmp));
  EXPECT_TRUE(base::PathExists(old_rf_non_pma_tmp));
  EXPECT_TRUE(base::PathExists(old_pma_non_tmp));
  EXPECT_TRUE(base::PathExists(old_pma_file));
  EXPECT_TRUE(base::PathExists(recent_pma_tmp));
  EXPECT_TRUE(base::PathExists(nested_old_pma_tmp));
  EXPECT_TRUE(base::DirectoryExists(old_pma_tmp_dir));
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace
