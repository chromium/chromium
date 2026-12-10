// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/op_install.h"

#include <optional>
#include <string>
#include <utility>

#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "components/crx_file/crx_verifier.h"
#include "components/prefs/testing_pref_service.h"
#include "components/update_client/crx_cache.h"
#include "components/update_client/persisted_data.h"
#include "components/update_client/test_configurator.h"
#include "components/update_client/test_installer.h"
#include "components/update_client/test_utils.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace update_client {

namespace {

constexpr char kJebgAppId[] = "jebgalgnebhfojomionfpkfelancnnkf";
constexpr char kJebgCrxFileName[] = "jebgalgnebhfojomionfpkfelancnnkf.crx";

// The SHA-256 of the file `kJebgCrxFileName`, hex encoded.
constexpr char kJebgCrxFileHashHex[] =
    "7ab32f071cd9b5ef8e0d7913be161f532d98b3e9fa284a7cd8059c3409ce0498";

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

  InstallOutcome RunInstall(scoped_refptr<CrxCache> cache,
                            const std::string& file_hash,
                            const base::FilePath& crx_file) {
    base::test::TestFuture<CrxInstaller::Result> installer_result_future;
    base::test::TestFuture<base::expected<base::FilePath, CategorizedError>>
        op_future;
    InstallOperation(
        config_, std::move(cache), crx_file::VerifierFormat::CRX3, kJebgAppId,
        file_hash, base::ToVector(jebg_hash), installer_,
        /*install_params=*/nullptr, /*is_foreground=*/true,
        /*event_adder=*/base::DoNothing(), /*state_tracker=*/base::DoNothing(),
        /*progress_callback=*/base::DoNothing(),
        installer_result_future.GetCallback<const CrxInstaller::Result&>(),
        crx_file, op_future.GetCallback());
    return {op_future.Take(), installer_result_future.Take(),
            installer_->install_count()};
  }

  // `temp_dir_` must outlive `env_` so that thread pool tasks finish before
  // the directory is deleted.
  base::ScopedTempDir temp_dir_;
  base::test::TaskEnvironment env_;
  TestingPrefServiceSimple pref_;
  scoped_refptr<TestConfigurator> config_;
  scoped_refptr<TestInstaller> installer_ =
      base::MakeRefCounted<TestInstaller>();
};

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

}  // namespace

}  // namespace update_client
