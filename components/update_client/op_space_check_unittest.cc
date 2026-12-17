// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/op_space_check.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/update_client/protocol_definition.h"
#include "components/update_client/protocol_parser.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/url_fetcher_downloader.h"
#include "components/update_client/utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace update_client {

namespace {

constexpr char kMatchingHash[] =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kOtherHash[] =
    "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr char kExpiredHash[] =
    "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";
constexpr char kFullHash[] =
    "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd";

base::FilePath MakePartialPayloadPath(const base::FilePath& cache_root,
                                      const std::string& app_id,
                                      std::string_view hash) {
  return GetPartialDownloadDir(cache_root, app_id, hash)
      .Append(kPartialPayloadFileName);
}

base::RepeatingCallback<std::optional<bool>(const base::FilePath&,
                                            const base::FilePath&)>
SameVolume(std::optional<bool> result) {
  return base::BindRepeating(
      [](std::optional<bool> value, const base::FilePath&,
         const base::FilePath&) { return value; },
      result);
}

}  // namespace

class OpSpaceCheckTest : public testing::Test {
 public:
  OpSpaceCheckTest() = default;

 protected:
  base::RepeatingCallback<void(base::DictValue)> MakePingCallback() {
    return base::BindLambdaForTesting(
        [&](base::DictValue ping) { pings_.push_back(std::move(ping)); });
  }

  base::test::TaskEnvironment task_environment_;
  std::vector<base::DictValue> pings_;
};

TEST_F(OpSpaceCheckTest, EnoughSpaceForFullUpdate) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath partial_file =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kMatchingHash);
  ASSERT_TRUE(base::CreateDirectory(partial_file.DirName()));
  ASSERT_TRUE(base::WriteFile(partial_file, "partial"));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 15000; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(partial_file));
  EXPECT_TRUE(pings_.empty());
}

TEST_F(OpSpaceCheckTest, NotEnoughSpaceForFullUpdate) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath app_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kOtherHash);
  const base::FilePath other_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "other_app", kMatchingHash);
  ASSERT_TRUE(base::CreateDirectory(app_partial.DirName()));
  ASSERT_TRUE(base::CreateDirectory(other_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(app_partial, "partial"));
  ASSERT_TRUE(base::WriteFile(other_partial, "other"));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 8000; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().category, ErrorCategory::kDownload);
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  // Purging `app_partial` (7 bytes) cannot close the 2000-byte deficit, so both
  // fresh partials are preserved.
  EXPECT_TRUE(base::PathExists(app_partial));
  EXPECT_TRUE(base::PathExists(other_partial));

  ASSERT_EQ(pings_.size(), 1u);
  EXPECT_EQ(pings_[0].FindInt("eventtype"), protocol_request::kEventDownload);
  EXPECT_EQ(pings_[0].FindInt("eventresult"), 0);
  EXPECT_EQ(pings_[0].FindInt("errorcode"),
            static_cast<int>(CrxDownloaderError::DISK_FULL));
  EXPECT_EQ(pings_[0].Find("extracode1"), nullptr);
}

TEST_F(OpSpaceCheckTest, EnoughSpaceForDiffUpdate) {
  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 1000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 12000; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", /*download_cache_root=*/std::nullopt,
      /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(pings_.empty());
}

TEST_F(OpSpaceCheckTest, NotEnoughSpaceForDiffUpdate) {
  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 1000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 10000; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", /*download_cache_root=*/std::nullopt,
      /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().category, ErrorCategory::kDownload);
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  ASSERT_EQ(pings_.size(), 1u);
  EXPECT_EQ(pings_[0].FindInt("eventtype"), protocol_request::kEventDownload);
  EXPECT_EQ(pings_[0].FindInt("eventresult"), 0);
  EXPECT_EQ(pings_[0].FindInt("errorcode"),
            static_cast<int>(CrxDownloaderError::DISK_FULL));
  EXPECT_EQ(pings_[0].Find("extracode1"), nullptr);
}

TEST_F(OpSpaceCheckTest,
       MatchingPartialCreditsRequiredSpaceAndPreservesProgress) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath matching_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kMatchingHash);
  ASSERT_TRUE(base::CreateDirectory(matching_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(matching_partial, std::string(3000, 'a')));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {
          {.type = "download", .sha256_out = kMatchingHash, .size = 5000},
          {.type = "crx3", .size = 5000}}};

  // Required space is 10000 - 3000 (matching partial) = 7000, so 8000 fits
  // without deleting anything.
  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 8000; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(matching_partial));
  EXPECT_TRUE(pings_.empty());
}

TEST_F(OpSpaceCheckTest,
       ExpiredPartialCleanupRecoversSpaceAndPreservesFreshSiblingAndOtherApp) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath fresh_sibling =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kFullHash);
  const base::FilePath expired_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kExpiredHash);
  const base::FilePath other_app_expired =
      MakePartialPayloadPath(cache_dir.GetPath(), "other_app", kExpiredHash);
  ASSERT_TRUE(base::CreateDirectory(fresh_sibling.DirName()));
  ASSERT_TRUE(base::CreateDirectory(expired_partial.DirName()));
  ASSERT_TRUE(base::CreateDirectory(other_app_expired.DirName()));
  ASSERT_TRUE(base::WriteFile(fresh_sibling, "fresh"));
  ASSERT_TRUE(base::WriteFile(expired_partial, "expired"));
  ASSERT_TRUE(base::WriteFile(other_app_expired, "other_expired"));
  const base::Time expired_time =
      base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_partial, expired_time, expired_time));
  ASSERT_TRUE(base::TouchFile(other_app_expired, expired_time, expired_time));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {
          {.type = "download", .sha256_out = kMatchingHash, .size = 5000},
          {.type = "crx3", .size = 5000}}};

  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath&) -> int64_t {
        return base::PathExists(expired_partial) ? 8000 : 15000;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_FALSE(base::PathExists(expired_partial));
  EXPECT_TRUE(base::PathExists(fresh_sibling));
  EXPECT_TRUE(base::PathExists(other_app_expired));
  EXPECT_TRUE(pings_.empty());
}

TEST_F(OpSpaceCheckTest,
       DeletingOtherHashPartialRecoversSpaceAndPreservesMatching) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath matching_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kMatchingHash);
  const base::FilePath other_hash_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kOtherHash);
  ASSERT_TRUE(base::CreateDirectory(matching_partial.DirName()));
  ASSERT_TRUE(base::CreateDirectory(other_hash_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(matching_partial, std::string(1000, 'm')));
  ASSERT_TRUE(base::WriteFile(other_hash_partial, std::string(2000, 'o')));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {
          {.type = "download", .sha256_out = kMatchingHash, .size = 5000},
          {.type = "crx3", .size = 5000}}};

  // Effective requirement is 10000 - 1000 = 9000. Initial available is 7500,
  // deficit is 1500, and `other_hash_partial` is 2000 bytes (>= 1500).
  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath&) -> int64_t {
        return base::PathExists(other_hash_partial) ? 7500 : 9500;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_FALSE(base::PathExists(other_hash_partial));
  EXPECT_TRUE(base::PathExists(matching_partial));
  EXPECT_TRUE(pings_.empty());
}

TEST_F(OpSpaceCheckTest,
       DeletingOtherHashPartialsDeletesOldestFirstAndStopsWhenGapCovered) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath oldest_other =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kFullHash);
  const base::FilePath newer_other =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kOtherHash);
  ASSERT_TRUE(base::CreateDirectory(oldest_other.DirName()));
  ASSERT_TRUE(base::CreateDirectory(newer_other.DirName()));
  ASSERT_TRUE(base::WriteFile(oldest_other, std::string(2000, 'o')));
  ASSERT_TRUE(base::WriteFile(newer_other, std::string(2000, 'n')));
  const base::Time now = base::Time::Now();
  ASSERT_TRUE(base::TouchFile(oldest_other, now - base::Hours(2),
                              now - base::Hours(2)));
  ASSERT_TRUE(base::TouchFile(newer_other, now, now));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  // Initial available is 8500 (gap 1500). Deleting `oldest_other` (2000 bytes)
  // closes the gap, so `newer_other` is preserved.
  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath&) -> int64_t {
        return base::PathExists(oldest_other) ? 8500 : 10500;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_FALSE(base::PathExists(oldest_other));
  EXPECT_TRUE(base::PathExists(newer_other));
  EXPECT_TRUE(pings_.empty());
}

TEST_F(OpSpaceCheckTest,
       DiffFallbackPreservesFullCrxPartialWhenPurgeCannotCloseGap) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath full_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kFullHash);
  ASSERT_TRUE(base::CreateDirectory(full_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(full_partial, std::string(1000, 'f')));

  const ProtocolParser::Pipeline diff_pipeline = {
      .operations = {
          {.type = "download", .sha256_out = kMatchingHash, .size = 1000},
          {.type = "crx3", .size = 5000}}};

  // Required is 11000; available is 9000 (deficit 2000). Purging the 1000-byte
  // full-CRX partial cannot reach 11000, so it must be preserved for fallback.
  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 9000; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      diff_pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().category, ErrorCategory::kDownload);
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(full_partial));
}

TEST_F(OpSpaceCheckTest,
       DiffFallbackPreservesProtectedFullCrxPartialEvenWhenItCouldCloseGap) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath full_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kFullHash);
  ASSERT_TRUE(base::CreateDirectory(full_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(full_partial, std::string(3000, 'f')));

  const ProtocolParser::Pipeline diff_pipeline = {
      .operations = {
          {.type = "download", .sha256_out = kMatchingHash, .size = 1000},
          {.type = "crx3", .size = 5000}}};

  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 9000; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      diff_pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), {kFullHash}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().category, ErrorCategory::kDownload);
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(full_partial));
}

TEST_F(OpSpaceCheckTest, CacheWithRoomStillCreditsMatchingPartial) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath matching_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kMatchingHash);
  ASSERT_TRUE(base::CreateDirectory(matching_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(matching_partial, std::string(3000, 'a')));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {
          {.type = "download", .sha256_out = kMatchingHash, .size = 5000},
          {.type = "crx3", .size = 5000}}};

  // Cache volume already has >= 10000 free, while temp volume has 8000 (which
  // fits after the 3000-byte matching partial credit brings requirement to
  // 7000).
  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath& path) -> int64_t {
        return cache_dir.GetPath().IsParent(path) ? 50000 : 8000;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(false), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(matching_partial));
  EXPECT_TRUE(pings_.empty());
}

TEST_F(OpSpaceCheckTest, DifferentVolumeCacheWithSpacePreservesPartials) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath expired_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kExpiredHash);
  ASSERT_TRUE(base::CreateDirectory(expired_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(expired_partial, "expired"));
  const base::Time expired_time =
      base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_partial, expired_time, expired_time));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath& path) -> int64_t {
        return cache_dir.GetPath().IsParent(path) ? 50000 : 8000;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(false), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().category, ErrorCategory::kDownload);
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(expired_partial));
}

TEST_F(OpSpaceCheckTest,
       DifferentVolumesNothingExpiredPreservesOtherHashPartial) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath fresh_other =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kOtherHash);
  ASSERT_TRUE(base::CreateDirectory(fresh_other.DirName()));
  ASSERT_TRUE(base::WriteFile(fresh_other, std::string(3000, 'o')));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath& path) -> int64_t {
        return cache_dir.GetPath().IsParent(path) ? 7000 : 8000;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(false), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().category, ErrorCategory::kDownload);
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(fresh_other));
}

TEST_F(OpSpaceCheckTest,
       DifferentVolumesTempFitsAfterCreditReclaimsCacheVolume) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath matching_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kMatchingHash);
  const base::FilePath expired_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kExpiredHash);
  const base::FilePath fresh_other =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kOtherHash);
  ASSERT_TRUE(base::CreateDirectory(matching_partial.DirName()));
  ASSERT_TRUE(base::CreateDirectory(expired_partial.DirName()));
  ASSERT_TRUE(base::CreateDirectory(fresh_other.DirName()));
  ASSERT_TRUE(base::WriteFile(matching_partial, std::string(3000, 'm')));
  ASSERT_TRUE(base::WriteFile(expired_partial, std::string(1000, 'e')));
  ASSERT_TRUE(base::WriteFile(fresh_other, std::string(3000, 'o')));
  const base::Time expired_time =
      base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_partial, expired_time, expired_time));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {
          {.type = "download", .sha256_out = kMatchingHash, .size = 5000},
          {.type = "crx3", .size = 5000}}};

  // Effective requirement is 10000 - 3000 = 7000. Temp already fits at 8000.
  // Cache starts at 5000, rises to 6000 after deleting `expired_partial`, then
  // rises to 9000 after deleting `fresh_other`.
  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath& path) -> int64_t {
        if (!cache_dir.GetPath().IsParent(path)) {
          return 8000;
        }
        int64_t space = 5000;
        if (!base::PathExists(expired_partial)) {
          space += 1000;
        }
        if (!base::PathExists(fresh_other)) {
          space += 3000;
        }
        return space;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(false), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(matching_partial));
  EXPECT_FALSE(base::PathExists(expired_partial));
  EXPECT_FALSE(base::PathExists(fresh_other));
  EXPECT_TRUE(pings_.empty());
}

TEST_F(OpSpaceCheckTest, DifferentVolumesBothShortStopsAfterExpiredCleanup) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath expired_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kExpiredHash);
  const base::FilePath fresh_other =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kOtherHash);
  ASSERT_TRUE(base::CreateDirectory(expired_partial.DirName()));
  ASSERT_TRUE(base::CreateDirectory(fresh_other.DirName()));
  ASSERT_TRUE(base::WriteFile(expired_partial, "expired"));
  ASSERT_TRUE(base::WriteFile(fresh_other, std::string(3000, 'o')));
  const base::Time expired_time =
      base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_partial, expired_time, expired_time));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath& path) -> int64_t {
        if (cache_dir.GetPath().IsParent(path)) {
          return base::PathExists(expired_partial) ? 8000 : 12000;
        }
        return 8000;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().category, ErrorCategory::kDownload);
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  // Even though `are_same_volume` reported the same volume, expired cleanup
  // increased cache space without increasing temp space, vetoing deletion
  // of `fresh_other`.
  EXPECT_FALSE(base::PathExists(expired_partial));
  EXPECT_TRUE(base::PathExists(fresh_other));
}

TEST_F(OpSpaceCheckTest, UnknownVolumeInfersSameVolumeWhenBothReadingsRise) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath expired_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kExpiredHash);
  const base::FilePath fresh_other =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kOtherHash);
  ASSERT_TRUE(base::CreateDirectory(expired_partial.DirName()));
  ASSERT_TRUE(base::CreateDirectory(fresh_other.DirName()));
  ASSERT_TRUE(base::WriteFile(expired_partial, std::string(1000, 'e')));
  ASSERT_TRUE(base::WriteFile(fresh_other, std::string(3000, 'o')));
  const base::Time expired_time =
      base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_partial, expired_time, expired_time));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath&) -> int64_t {
        int64_t space = 7000;
        if (!base::PathExists(expired_partial)) {
          space += 1000;
        }
        if (!base::PathExists(fresh_other)) {
          space += 3000;
        }
        return space;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(std::nullopt),
      MakePingCallback(), "app_id", cache_dir.GetPath(),
      /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_FALSE(base::PathExists(expired_partial));
  EXPECT_FALSE(base::PathExists(fresh_other));
  EXPECT_TRUE(pings_.empty());
}

TEST_F(OpSpaceCheckTest,
       UnknownVolumeWithoutEvidencePreservesOtherHashPartial) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath fresh_other =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kOtherHash);
  ASSERT_TRUE(base::CreateDirectory(fresh_other.DirName()));
  ASSERT_TRUE(base::WriteFile(fresh_other, std::string(3000, 'o')));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath&) -> int64_t {
        return base::PathExists(fresh_other) ? 7500 : 10500;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(std::nullopt),
      MakePingCallback(), "app_id", cache_dir.GetPath(),
      /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().category, ErrorCategory::kDownload);
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(fresh_other));
}

TEST_F(OpSpaceCheckTest, CacheRootWithoutPartialDirSkipsCleanup) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  int measure_calls = 0;
  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath& path) -> int64_t {
        ++measure_calls;
        EXPECT_FALSE(cache_dir.GetPath().IsParent(path));
        return 8000;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_EQ(measure_calls, 1);
}

#if BUILDFLAG(IS_POSIX)
TEST_F(OpSpaceCheckTest, SymlinkedPartialDirSkipsCleanup) {
  base::ScopedTempDir cache_dir;
  base::ScopedTempDir link_target;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  ASSERT_TRUE(link_target.CreateUniqueTempDir());

  const base::FilePath target_partial =
      link_target.GetPath()
          .Append(GetPartialDownloadAppDir(cache_dir.GetPath(), "app_id")
                      .BaseName())
          .AppendUTF8(kExpiredHash)
          .Append(kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(target_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(target_partial, "expired"));
  const base::Time expired_time =
      base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(target_partial, expired_time, expired_time));
  ASSERT_TRUE(base::CreateSymbolicLink(
      link_target.GetPath(),
      cache_dir.GetPath().AppendUTF8(kUrlFetcherPartialDir)));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 8000; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(target_partial));
}
#endif  // BUILDFLAG(IS_POSIX)

TEST_F(OpSpaceCheckTest, EmptyIdSkipsCleanup) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath other_app_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "other_app", kExpiredHash);
  ASSERT_TRUE(base::CreateDirectory(other_app_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(other_app_partial, "expired"));
  const base::Time expired_time =
      base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(other_app_partial, expired_time, expired_time));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 8000; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      /*id=*/"", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(other_app_partial));
}

TEST_F(OpSpaceCheckTest, FailedSpaceMeasurementPreservesPartials) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath partial_file =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kMatchingHash);
  ASSERT_TRUE(base::CreateDirectory(partial_file.DirName()));
  ASSERT_TRUE(base::WriteFile(partial_file, "partial"));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space =
      base::BindRepeating([](const base::FilePath&) -> int64_t { return -1; });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().category, ErrorCategory::kDownload);
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(partial_file));
}

TEST_F(OpSpaceCheckTest, FailedCacheVolumeMeasurementPreservesPartials) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath expired_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kExpiredHash);
  ASSERT_TRUE(base::CreateDirectory(expired_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(expired_partial, "expired"));
  const base::Time expired_time =
      base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_partial, expired_time, expired_time));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {{.type = "download", .size = 5000},
                     {.type = "crx3", .size = 5000}}};

  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath& path) -> int64_t {
        return cache_dir.GetPath().IsParent(path) ? -1 : 8000;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_FALSE(outcome.has_value());
            EXPECT_EQ(outcome.error().code,
                      static_cast<int>(CrxDownloaderError::DISK_FULL));
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(expired_partial));
}

TEST_F(OpSpaceCheckTest, FailedRemeasurementAfterCleanupFails) {
  for (int fail_on_call : {3, 4}) {
    base::ScopedTempDir cache_dir;
    ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
    const base::FilePath expired_partial =
        MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kExpiredHash);
    const base::FilePath fresh_other =
        MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kOtherHash);
    ASSERT_TRUE(base::CreateDirectory(expired_partial.DirName()));
    ASSERT_TRUE(base::CreateDirectory(fresh_other.DirName()));
    ASSERT_TRUE(base::WriteFile(expired_partial, "expired"));
    ASSERT_TRUE(base::WriteFile(fresh_other, std::string(10001, 'o')));
    const base::Time expired_time =
        base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
    ASSERT_TRUE(base::TouchFile(expired_partial, expired_time, expired_time));

    const ProtocolParser::Pipeline pipeline = {
        .operations = {{.type = "download", .size = 5000},
                       {.type = "crx3", .size = 5000}}};

    int call_count = 0;
    auto get_available_space =
        base::BindLambdaForTesting([&](const base::FilePath&) -> int64_t {
          ++call_count;
          return call_count == fail_on_call ? -1 : 8000;
        });

    base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
    base::RunLoop run_loop;
    SpaceCheckOperation(
        pipeline, get_available_space, SameVolume(true), MakePingCallback(),
        "app_id", cache_dir.GetPath(), /*protected_download_hashes=*/{},
        path_in,
        base::BindLambdaForTesting(
            [&](base::expected<base::FilePath, CategorizedError> outcome) {
              ASSERT_FALSE(outcome.has_value());
              EXPECT_EQ(outcome.error().code,
                        static_cast<int>(CrxDownloaderError::DISK_FULL));
              run_loop.Quit();
            }));
    run_loop.Run();

    EXPECT_FALSE(base::PathExists(expired_partial));
    EXPECT_TRUE(base::PathExists(fresh_other));
  }
}

TEST_F(OpSpaceCheckTest,
       FeatureDisabledDoesNotCreditOrProtectPartialDownloads) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kUrlFetcherPartialDownloadResume);

  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath matching_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kMatchingHash);
  const base::FilePath protected_partial =
      MakePartialPayloadPath(cache_dir.GetPath(), "app_id", kFullHash);
  ASSERT_TRUE(base::CreateDirectory(matching_partial.DirName()));
  ASSERT_TRUE(base::CreateDirectory(protected_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(matching_partial, std::string(1500, 'm')));
  ASSERT_TRUE(base::WriteFile(protected_partial, std::string(1500, 'f')));

  const ProtocolParser::Pipeline pipeline = {
      .operations = {
          {.type = "download", .sha256_out = kMatchingHash, .size = 5000},
          {.type = "crx3", .size = 5000}}};

  // Both files must be reclaimed to close the 2000-byte deficit, proving
  // neither matching credit nor hash protection applies when disabled.
  auto get_available_space =
      base::BindLambdaForTesting([&](const base::FilePath&) -> int64_t {
        int64_t reclaimed = 0;
        if (!base::PathExists(matching_partial)) {
          reclaimed += 1500;
        }
        if (!base::PathExists(protected_partial)) {
          reclaimed += 1500;
        }
        return 8000 + reclaimed;
      });

  base::FilePath path_in(FILE_PATH_LITERAL("some_path"));
  base::RunLoop run_loop;
  SpaceCheckOperation(
      pipeline, get_available_space, SameVolume(true), MakePingCallback(),
      "app_id", cache_dir.GetPath(), {kFullHash}, path_in,
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, CategorizedError> outcome) {
            ASSERT_EQ(outcome, path_in);
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_FALSE(base::PathExists(matching_partial));
  EXPECT_FALSE(base::PathExists(protected_partial));
}

}  // namespace update_client
