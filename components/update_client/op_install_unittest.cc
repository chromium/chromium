// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/op_install.h"

#include <stdint.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/crx_file/crx_verifier.h"
#include "components/prefs/testing_pref_service.h"
#include "components/update_client/crx_cache.h"
#include "components/update_client/persisted_data.h"
#include "components/update_client/protocol_definition.h"
#include "components/update_client/test_configurator.h"
#include "components/update_client/test_installer.h"
#include "components/update_client/test_utils.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "crypto/hash.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace update_client {

namespace {

constexpr char kJebgAppId[] = "jebgalgnebhfojomionfpkfelancnnkf";
constexpr char kAbagAppId[] = "abagagagagagagagagagagagagagagag";
constexpr char kJebgCrxFileName[] = "jebgalgnebhfojomionfpkfelancnnkf.crx";

std::string FakeSha256Hex(char ch) {
  return std::string(crypto::hash::kSha256Size * 2, ch);
}

struct InstallOutcome {
  base::expected<base::FilePath, CategorizedError> op_result;
  CrxInstaller::Result installer_result;
  int install_count = 0;
};

class InstallOperationTest : public testing::Test {
 protected:
  InstallOperationTest() { RegisterPersistedDataPrefs(pref_.registry()); }

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    config_ = base::MakeRefCounted<TestConfigurator>(&pref_);
  }

  base::FilePath CacheDir() const {
    return temp_dir_.GetPath().Append(FILE_PATH_LITERAL("cache"));
  }

  scoped_refptr<CrxCache> MakeCache() const {
    return base::MakeRefCounted<CrxCache>(CacheDir());
  }

  // Copies the test file `file_name` into a new directory of its own, the way
  // a downloader hands a CRX to `InstallOperation()`.
  base::FilePath CopyToTempSubdir(const std::string& file_name) const {
    base::FilePath subdir;
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("crx_"), &subdir));
    base::FilePath dest = subdir.AppendUTF8(file_name);
    EXPECT_TRUE(base::CopyFile(GetTestFilePath(file_name), dest));
    return dest;
  }

  base::FilePath SeedCache(scoped_refptr<CrxCache> cache,
                           const std::string& app_id,
                           const std::string& hash) const {
    base::test::TestFuture<base::expected<base::FilePath, UnpackerError>>
        put_future;
    cache->Put(CopyToTempSubdir(kJebgCrxFileName), app_id, hash,
               put_future.GetCallback());
    const auto put_result = put_future.Take();
    EXPECT_TRUE(put_result.has_value());
    return put_result.value_or(base::FilePath());
  }

  InstallOutcome RunInstall(
      scoped_refptr<CrxCache> cache,
      const std::string& file_hash,
      const base::FilePath& crx_file,
      const std::vector<uint8_t>& pk_hash = base::ToVector(jebg_hash),
      const std::string& app_id = kJebgAppId) {
    base::test::TestFuture<CrxInstaller::Result> installer_result_future;
    base::test::TestFuture<base::expected<base::FilePath, CategorizedError>>
        op_future;
    InstallOperation(
        config_, std::move(cache), crx_file::VerifierFormat::CRX3, app_id,
        file_hash, pk_hash, installer_, /*install_params=*/nullptr,
        /*is_foreground=*/true,
        base::BindLambdaForTesting([this](base::DictValue ping) {
          pings_.push_back(std::move(ping));
        }),
        base::BindRepeating([](ComponentState state) {
          EXPECT_EQ(state, ComponentState::kUpdating);
        }),
        /*progress_callback=*/base::DoNothing(),
        installer_result_future.GetCallback<const CrxInstaller::Result&>(),
        crx_file, op_future.GetCallback());
    return {.op_result = op_future.Take(),
            .installer_result = installer_result_future.Take(),
            .install_count = installer_->install_count()};
  }

  // `temp_dir_` must outlive `env_` so ThreadPool cache teardown finishes
  // before the directory is deleted.
  base::ScopedTempDir temp_dir_;
  base::test::TaskEnvironment env_;
  TestingPrefServiceSimple pref_;
  scoped_refptr<TestConfigurator> config_;
  scoped_refptr<TestInstaller> installer_ =
      base::MakeRefCounted<TestInstaller>();
  std::vector<base::DictValue> pings_;
};

TEST_F(InstallOperationTest, SuccessWithCache) {
  auto cache = MakeCache();
  base::FilePath crx_file = CopyToTempSubdir(kJebgCrxFileName);
  const InstallOutcome outcome =
      RunInstall(cache, kJebgCrxFileHashHex, crx_file);

  ASSERT_TRUE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.installer_result.result.category, ErrorCategory::kNone);
  EXPECT_EQ(outcome.install_count, 1);
  EXPECT_FALSE(base::PathExists(crx_file));

  const auto cached = GetFromCache(cache, kJebgCrxFileHashHex);
  ASSERT_TRUE(cached.has_value());
  EXPECT_EQ(outcome.op_result.value(), cached.value());
  EXPECT_TRUE(
      base::ContentsEqual(GetTestFilePath(kJebgCrxFileName), cached.value()));

  ASSERT_EQ(pings_.size(), 1u);
  EXPECT_EQ(pings_[0].FindInt("eventtype"), protocol_request::kEventCrx3);
  EXPECT_EQ(pings_[0].FindInt("eventresult"),
            protocol_request::kEventResultSuccess);
}

TEST_F(InstallOperationTest, SuccessWithAlreadyCachedCrx) {
  auto cache = MakeCache();
  const base::FilePath cached_crx =
      SeedCache(cache, kJebgAppId, kJebgCrxFileHashHex);
  const InstallOutcome outcome =
      RunInstall(cache, kJebgCrxFileHashHex, cached_crx);

  ASSERT_TRUE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.op_result.value(), cached_crx);
  EXPECT_EQ(outcome.installer_result.result.category, ErrorCategory::kNone);
  EXPECT_EQ(outcome.install_count, 1);
  EXPECT_TRUE(base::PathExists(cached_crx));
  EXPECT_EQ(GetFromCache(cache, kJebgCrxFileHashHex), cached_crx);
}

TEST_F(InstallOperationTest, InstallFailureStillCachesCrx) {
  auto cache = MakeCache();
  installer_->set_install_error(InstallError::GENERIC_ERROR);
  base::FilePath crx_file = CopyToTempSubdir(kJebgCrxFileName);
  const InstallOutcome outcome =
      RunInstall(cache, kJebgCrxFileHashHex, crx_file);

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.op_result.error().category, ErrorCategory::kInstall);
  EXPECT_EQ(outcome.op_result.error().code,
            static_cast<int>(InstallError::GENERIC_ERROR));
  EXPECT_EQ(outcome.installer_result.result.category, ErrorCategory::kInstall);
  EXPECT_EQ(outcome.install_count, 1);
  EXPECT_FALSE(base::PathExists(crx_file));

  const auto cached = GetFromCache(cache, kJebgCrxFileHashHex);
  ASSERT_TRUE(cached.has_value());
  EXPECT_TRUE(
      base::ContentsEqual(GetTestFilePath(kJebgCrxFileName), cached.value()));

  ASSERT_EQ(pings_.size(), 1u);
  EXPECT_EQ(pings_[0].FindInt("eventresult"),
            protocol_request::kEventResultError);
  EXPECT_EQ(pings_[0].FindInt("errorcat"),
            static_cast<int>(ErrorCategory::kInstall));
  EXPECT_EQ(pings_[0].FindInt("errorcode"),
            static_cast<int>(InstallError::GENERIC_ERROR));
}

TEST_F(InstallOperationTest, SuccessWithoutCache) {
  auto cache = base::MakeRefCounted<CrxCache>(std::nullopt);
  base::FilePath crx_file = CopyToTempSubdir(kJebgCrxFileName);
  const InstallOutcome outcome =
      RunInstall(cache, kJebgCrxFileHashHex, crx_file);

  ASSERT_TRUE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.installer_result.result.category, ErrorCategory::kNone);
  EXPECT_EQ(outcome.install_count, 1);
  EXPECT_FALSE(base::PathExists(crx_file));
  EXPECT_FALSE(base::DirectoryExists(crx_file.DirName()));
}

TEST_F(InstallOperationTest, SuccessWithoutCachePreservesNonEmptyParentDir) {
  auto cache = base::MakeRefCounted<CrxCache>(std::nullopt);
  base::FilePath crx_file = CopyToTempSubdir(kJebgCrxFileName);
  const base::FilePath other_file = crx_file.DirName().AppendUTF8("other_file");
  ASSERT_TRUE(base::WriteFile(other_file, "data"));
  const InstallOutcome outcome =
      RunInstall(cache, kJebgCrxFileHashHex, crx_file);

  ASSERT_TRUE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.installer_result.result.category, ErrorCategory::kNone);
  EXPECT_EQ(outcome.install_count, 1);
  EXPECT_FALSE(base::PathExists(crx_file));
  EXPECT_TRUE(base::PathExists(other_file));
}

TEST_F(InstallOperationTest, UnpackFailureWithoutCache) {
  auto cache = base::MakeRefCounted<CrxCache>(std::nullopt);
  base::FilePath subdir;
  ASSERT_TRUE(base::CreateTemporaryDirInDir(
      temp_dir_.GetPath(), FILE_PATH_LITERAL("crx_"), &subdir));
  const base::FilePath crx_file = subdir.AppendUTF8("invalid.crx");
  ASSERT_TRUE(base::WriteFile(crx_file, "not a crx"));
  const InstallOutcome outcome =
      RunInstall(cache, kJebgCrxFileHashHex, crx_file);

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.op_result.error().category, ErrorCategory::kUnpack);
  EXPECT_EQ(outcome.op_result.error().code,
            static_cast<int>(UnpackerError::kInvalidFile));
  EXPECT_EQ(outcome.installer_result.result.category, ErrorCategory::kUnpack);
  EXPECT_EQ(outcome.install_count, 0);
  EXPECT_FALSE(base::PathExists(crx_file));
  EXPECT_FALSE(base::DirectoryExists(subdir));
}

TEST_F(InstallOperationTest, EmptyCrxFileWithoutCache) {
  auto cache = base::MakeRefCounted<CrxCache>(std::nullopt);
  const InstallOutcome outcome =
      RunInstall(cache, kJebgCrxFileHashHex, base::FilePath());

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.op_result.error().category, ErrorCategory::kUnpack);
  EXPECT_EQ(outcome.op_result.error().code,
            static_cast<int>(UnpackerError::kInvalidParams));
  EXPECT_EQ(outcome.installer_result.result.category, ErrorCategory::kUnpack);
  EXPECT_EQ(outcome.install_count, 0);
}

TEST_F(InstallOperationTest,
       FileHashMismatchDoesNotPoisonOrEvictPreviousCache) {
  auto cache = MakeCache();
  const base::FilePath previous_cached =
      SeedCache(cache, kJebgAppId, kJebgCrxFileHashHex);
  const base::FilePath crx_file = CopyToTempSubdir(kJebgCrxFileName);
  const std::string wrong_hash = FakeSha256Hex('a');

  const InstallOutcome outcome = RunInstall(cache, wrong_hash, crx_file);

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.op_result.error().category, ErrorCategory::kUnpack);
  EXPECT_EQ(outcome.op_result.error().code,
            static_cast<int>(UnpackerError::kInvalidFile));
  EXPECT_EQ(outcome.op_result.error().extra,
            static_cast<int>(crx_file::VerifierResult::ERROR_FILE_HASH_FAILED));
  EXPECT_EQ(outcome.install_count, 0);
  EXPECT_FALSE(base::PathExists(crx_file));
  EXPECT_FALSE(base::DirectoryExists(crx_file.DirName()));

  const auto wrong_cached = GetFromCache(cache, wrong_hash);
  ASSERT_FALSE(wrong_cached.has_value());
  EXPECT_EQ(wrong_cached.error(), UnpackerError::kCrxCacheFileNotCached);
  EXPECT_EQ(GetFromCache(cache, kJebgCrxFileHashHex), previous_cached);
  EXPECT_TRUE(base::PathExists(previous_cached));

  ASSERT_EQ(pings_.size(), 1u);
  EXPECT_EQ(pings_[0].FindInt("eventresult"),
            protocol_request::kEventResultError);
  EXPECT_EQ(pings_[0].FindInt("extracode1"),
            static_cast<int>(crx_file::VerifierResult::ERROR_FILE_HASH_FAILED));
}

TEST_F(InstallOperationTest, MalformedFileHashRejected) {
  auto cache = MakeCache();
  for (const std::string& invalid_hash : std::vector<std::string>{
           "", "abcd", "not-valid-hex", FakeSha256Hex('g')}) {
    SCOPED_TRACE(invalid_hash);
    const base::FilePath crx_file = CopyToTempSubdir(kJebgCrxFileName);
    const InstallOutcome outcome = RunInstall(cache, invalid_hash, crx_file);

    ASSERT_FALSE(outcome.op_result.has_value());
    EXPECT_EQ(outcome.op_result.error().category, ErrorCategory::kUnpack);
    EXPECT_EQ(outcome.op_result.error().code,
              static_cast<int>(UnpackerError::kInvalidFile));
    EXPECT_EQ(outcome.op_result.error().extra,
              static_cast<int>(
                  crx_file::VerifierResult::ERROR_EXPECTED_HASH_INVALID));
    EXPECT_EQ(outcome.install_count, 0);
    EXPECT_FALSE(base::PathExists(crx_file));
    EXPECT_FALSE(base::DirectoryExists(crx_file.DirName()));
    EXPECT_FALSE(GetFromCache(cache, invalid_hash).has_value());
  }
}

TEST_F(InstallOperationTest, MalformedFileHashWithEmptyPathRejected) {
  auto cache = MakeCache();
  const InstallOutcome outcome =
      RunInstall(cache, "not-valid-hex", base::FilePath());
  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.op_result.error().category, ErrorCategory::kUnpack);
  EXPECT_EQ(outcome.op_result.error().code,
            static_cast<int>(UnpackerError::kInvalidFile));
  EXPECT_EQ(
      outcome.op_result.error().extra,
      static_cast<int>(crx_file::VerifierResult::ERROR_EXPECTED_HASH_INVALID));
  EXPECT_EQ(outcome.install_count, 0);
}

TEST_F(InstallOperationTest, UnpackFailureDoesNotPoisonCache) {
  auto cache = MakeCache();
  const base::FilePath crx_file = CopyToTempSubdir(kJebgCrxFileName);
  const InstallOutcome outcome = RunInstall(
      cache, kJebgCrxFileHashHex, crx_file, base::ToVector(abag_hash));

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(
      outcome.op_result.error().extra,
      static_cast<int>(crx_file::VerifierResult::ERROR_REQUIRED_PROOF_MISSING));
  EXPECT_EQ(outcome.install_count, 0);
  EXPECT_FALSE(base::PathExists(crx_file));
  EXPECT_FALSE(base::DirectoryExists(crx_file.DirName()));
  EXPECT_FALSE(GetFromCache(cache, kJebgCrxFileHashHex).has_value());
}

TEST_F(InstallOperationTest, UnpackFailurePreservesAlreadyCachedCrx) {
  auto cache = MakeCache();
  const base::FilePath cached_crx =
      SeedCache(cache, kJebgAppId, kJebgCrxFileHashHex);

  // Wrong-key verification failure on a cached file preserves the valid entry.
  const InstallOutcome outcome = RunInstall(
      cache, kJebgCrxFileHashHex, cached_crx, base::ToVector(abag_hash));

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(
      outcome.op_result.error().extra,
      static_cast<int>(crx_file::VerifierResult::ERROR_REQUIRED_PROOF_MISSING));
  EXPECT_EQ(outcome.install_count, 0);
  EXPECT_TRUE(base::PathExists(cached_crx));
  EXPECT_EQ(GetFromCache(cache, kJebgCrxFileHashHex), cached_crx);
}

TEST_F(InstallOperationTest, DifferentHashFailurePreservesAlreadyCachedCrx) {
  auto cache = MakeCache();
  const base::FilePath cached_crx =
      SeedCache(cache, kJebgAppId, kJebgCrxFileHashHex);

  for (const std::string& requested_hash :
       {FakeSha256Hex('c'), std::string("not-valid-hex")}) {
    SCOPED_TRACE(requested_hash);
    const InstallOutcome outcome =
        RunInstall(cache, requested_hash, cached_crx);
    ASSERT_FALSE(outcome.op_result.has_value());
    EXPECT_EQ(outcome.install_count, 0);
    EXPECT_TRUE(base::PathExists(cached_crx));
    EXPECT_EQ(GetFromCache(cache, kJebgCrxFileHashHex), cached_crx);
  }
}

TEST_F(InstallOperationTest, CorruptedCachedFileEvictedOnUnpackFailure) {
  auto cache = MakeCache();
  const std::string poisoned_hash = FakeSha256Hex('c');
  const base::FilePath cached_path =
      SeedCache(cache, kJebgAppId, poisoned_hash);

  const InstallOutcome outcome = RunInstall(cache, poisoned_hash, cached_path);

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.op_result.error().extra,
            static_cast<int>(crx_file::VerifierResult::ERROR_FILE_HASH_FAILED));
  EXPECT_EQ(outcome.install_count, 0);
  EXPECT_FALSE(base::PathExists(cached_path));
  EXPECT_TRUE(base::DirectoryExists(CacheDir()));
  EXPECT_FALSE(GetFromCache(cache, poisoned_hash).has_value());
}

TEST_F(InstallOperationTest,
       CorruptedCachedFileWithWrongKeyEvictedOnUnpackFailure) {
  auto cache = MakeCache();
  const std::string poisoned_hash = FakeSha256Hex('e');
  const base::FilePath cached_path =
      SeedCache(cache, kJebgAppId, poisoned_hash);

  // Mismatched `abag_hash` fails key verification before `required_file_hash`
  // comparison; `Discard()` still evicts the hash-mismatched entry.
  const InstallOutcome outcome = RunInstall(
      cache, poisoned_hash, cached_path, base::ToVector(abag_hash), kAbagAppId);

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(
      outcome.op_result.error().extra,
      static_cast<int>(crx_file::VerifierResult::ERROR_REQUIRED_PROOF_MISSING));
  EXPECT_EQ(outcome.install_count, 0);
  EXPECT_FALSE(base::PathExists(cached_path));
  EXPECT_TRUE(base::DirectoryExists(CacheDir()));
  EXPECT_FALSE(GetFromCache(cache, poisoned_hash).has_value());
}

TEST_F(InstallOperationTest,
       CorruptedCachedFileUnderDifferentAppIdEvictedWithoutAffectingApp) {
  auto cache = MakeCache();
  const std::string poisoned_hash = FakeSha256Hex('d');
  const base::FilePath valid_path =
      SeedCache(cache, kJebgAppId, kJebgCrxFileHashHex);
  const base::FilePath poisoned_path =
      SeedCache(cache, "other_app_id", poisoned_hash);

  // Seeding `poisoned_hash` under `"other_app_id"` and `kJebgCrxFileHashHex`
  // under `kJebgAppId` guards against regressing to `RemoveAll(id)`, which
  // would evict `kJebgAppId`'s valid entry while leaving the poisoned entry
  // intact.
  const InstallOutcome outcome =
      RunInstall(cache, poisoned_hash, poisoned_path);

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(outcome.op_result.error().extra,
            static_cast<int>(crx_file::VerifierResult::ERROR_FILE_HASH_FAILED));
  EXPECT_FALSE(base::PathExists(poisoned_path));
  EXPECT_FALSE(GetFromCache(cache, poisoned_hash).has_value());
  EXPECT_EQ(GetFromCache(cache, kJebgCrxFileHashHex), valid_path);
  EXPECT_TRUE(base::PathExists(valid_path));
}

TEST_F(InstallOperationTest,
       UncachedFileFailurePreservesExistingCachedEntryWithSameHash) {
  auto cache = MakeCache();
  const base::FilePath cached_path =
      SeedCache(cache, kJebgAppId, kJebgCrxFileHashHex);
  const base::FilePath uncached_crx = CopyToTempSubdir(kJebgCrxFileName);

  const InstallOutcome outcome = RunInstall(
      cache, kJebgCrxFileHashHex, uncached_crx, base::ToVector(abag_hash));

  ASSERT_FALSE(outcome.op_result.has_value());
  EXPECT_EQ(
      outcome.op_result.error().extra,
      static_cast<int>(crx_file::VerifierResult::ERROR_REQUIRED_PROOF_MISSING));
  EXPECT_FALSE(base::PathExists(uncached_crx));
  EXPECT_FALSE(base::DirectoryExists(uncached_crx.DirName()));
  EXPECT_EQ(GetFromCache(cache, kJebgCrxFileHashHex), cached_path);
  EXPECT_TRUE(base::PathExists(cached_path));
}

}  // namespace

}  // namespace update_client
