// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/locale/startup_settings_cache.h"

#include <string>

#include "ash/constants/ash_paths.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/path_service.h"
#include "base/test/scoped_path_override.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

class StartupSettingsCacheTest : public testing::Test {
 public:
  StartupSettingsCacheTest(const StartupSettingsCacheTest&) = delete;
  StartupSettingsCacheTest& operator=(const StartupSettingsCacheTest&) = delete;

 protected:
  StartupSettingsCacheTest() : user_data_dir_override_(ash::DIR_USER_DATA) {}
  ~StartupSettingsCacheTest() override = default;

  base::FilePath GetCacheFilePath() const {
    base::FilePath user_data_dir;
    EXPECT_TRUE(base::PathService::Get(ash::DIR_USER_DATA, &user_data_dir));
    return user_data_dir.Append("startup_settings_cache.json");
  }

 private:
  // Map DIR_USER_DATA to a temp dir.
  base::ScopedPathOverride user_data_dir_override_;
};

TEST_F(StartupSettingsCacheTest, RoundTrip) {
  startup_settings_cache::WriteAppLocale("foo");
  EXPECT_EQ("foo", startup_settings_cache::ReadAppLocale());
}

TEST_F(StartupSettingsCacheTest, SkipsWriteWhenUnchanged) {
  startup_settings_cache::WriteAppLocale("en-US");
  const base::FilePath cache_file = GetCacheFilePath();
  const base::Time past_time = base::Time::Now() - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(cache_file, past_time, past_time));

  base::File::Info info_before;
  ASSERT_TRUE(base::GetFileInfo(cache_file, &info_before));

  startup_settings_cache::WriteAppLocale("en-US");

  base::File::Info info_after;
  ASSERT_TRUE(base::GetFileInfo(cache_file, &info_after));
  EXPECT_EQ(info_after.last_modified, info_before.last_modified);
  EXPECT_EQ("en-US", startup_settings_cache::ReadAppLocale());
}

TEST_F(StartupSettingsCacheTest, OverwritesWhenChanged) {
  startup_settings_cache::WriteAppLocale("en-US");
  const base::FilePath cache_file = GetCacheFilePath();
  const base::Time past_time = base::Time::Now() - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(cache_file, past_time, past_time));

  base::File::Info info_before;
  ASSERT_TRUE(base::GetFileInfo(cache_file, &info_before));

  // Same-length change exercises the content comparison after a successful read
  // in `ReadFileToStringWithMaxSize()`.
  startup_settings_cache::WriteAppLocale("en-GB");

  base::File::Info info_after;
  ASSERT_TRUE(base::GetFileInfo(cache_file, &info_after));
  EXPECT_GT(info_after.last_modified, info_before.last_modified);
  EXPECT_EQ("en-GB", startup_settings_cache::ReadAppLocale());
}

TEST_F(StartupSettingsCacheTest, OverwritesOversizedCorruptFile) {
  startup_settings_cache::WriteAppLocale("en-US");
  const base::FilePath cache_file = GetCacheFilePath();
  std::string original_contents;
  ASSERT_TRUE(base::ReadFileToString(cache_file, &original_contents));

  // Append trailing bytes to the valid JSON prefix so the truncated buffer
  // matches `output` and only the `false` return from
  // `ReadFileToStringWithMaxSize()` triggers the rewrite.
  ASSERT_TRUE(base::WriteFile(cache_file, original_contents + "xxxx"));

  startup_settings_cache::WriteAppLocale("en-US");
  std::string rewritten_contents;
  ASSERT_TRUE(base::ReadFileToString(cache_file, &rewritten_contents));
  EXPECT_EQ(rewritten_contents, original_contents);
  EXPECT_EQ("en-US", startup_settings_cache::ReadAppLocale());
}

}  // namespace ash
