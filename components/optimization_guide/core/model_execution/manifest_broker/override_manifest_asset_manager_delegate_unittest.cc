// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/override_manifest_asset_manager_delegate.h"

#include <optional>
#include <string>

#include "base/byte_size.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

class MockAssetManager : public ManifestAssetManagerDelegate::AssetManager {
 public:
  MOCK_METHOD(void,
              OnAssetReady,
              (const std::string& public_key,
               const base::Version& version,
               const base::FilePath& install_dir),
              (override));
  MOCK_METHOD(void,
              OnAssetUninstalled,
              (const std::string& public_key, bool files_remaining),
              (override));
  MOCK_METHOD(void,
              InstallerRegistered,
              (const std::string& public_key, const std::string& version),
              (override));
  MOCK_METHOD(void,
              OnUpdateRequestComplete,
              (const std::string& public_key, update_client::Error error),
              (override));
  MOCK_METHOD(void, OnMeteredConnectionChanged, (), (override));
  MOCK_METHOD(void,
              OnAssetUpdateEvent,
              (const std::string& public_key,
               update_client::ComponentState state,
               update_client::ErrorCategory error_category,
               int error_code),
              (override));

  base::WeakPtr<AssetManager> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockAssetManager> weak_ptr_factory_{this};
};

class OverrideManifestAssetManagerDelegateTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
};

TEST_F(OverrideManifestAssetManagerDelegateTest, ParsesConfigAndNotifies) {
  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  base::FilePath config_path = temp_dir_.GetPath().AppendASCII("config.json");

  std::string json_content = R"({
    "manifest_path": "/test/manifest/dir",
    "components": {
      "key1": {
        "1.0.0.0": "/test/path/1"
      }
    }
  })";
  ASSERT_TRUE(base::WriteFile(config_path, json_content));

  OverrideManifestAssetManagerDelegate delegate(config_path);

  // Verify ListenForManifestReady
  base::test::TestFuture<std::optional<base::FilePath>> manifest_future;
  auto subscription =
      delegate.ListenForManifestReady(manifest_future.GetRepeatingCallback());
  EXPECT_EQ(manifest_future.Get(),
            base::FilePath(FILE_PATH_LITERAL("/test/manifest/dir")));

  // Verify GetFreeDiskSpace resolves asynchronously.
  base::test::TestFuture<std::optional<base::ByteSize>> disk_space_future;
  delegate.GetFreeDiskSpace(disk_space_future.GetCallback());
  EXPECT_FALSE(disk_space_future.IsReady());
  EXPECT_EQ(disk_space_future.Get(), base::GiB(100));
}

TEST_F(OverrideManifestAssetManagerDelegateTest,
       RegisterOnDemandComponentOrdersReadyBeforeRegistered) {
  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  base::FilePath config_path = temp_dir_.GetPath().AppendASCII("config.json");
  std::string json_content = R"({
    "manifest_path": "/test/manifest/dir",
    "components": {
      "key1": {
        "1.0.0.0": "/test/path/1"
      }
    }
  })";
  ASSERT_TRUE(base::WriteFile(config_path, json_content));

  OverrideManifestAssetManagerDelegate delegate(config_path);
  testing::StrictMock<MockAssetManager> manager;
  delegate.SetAssetManager(manager.GetWeakPtr());

  // Override present: `OnAssetReady()` and `InstallerRegistered()` run
  // back-to-back in the same task. Quitting `run_loop` in `OnAssetReady()`
  // stops the loop after the current task finishes, so `override_registered` is
  // only true if `InstallerRegistered()` ran before `run_loop.Run()` returned.
  base::RunLoop run_loop;
  bool override_registered = false;
  {
    testing::InSequence seq;
    EXPECT_CALL(manager,
                OnAssetReady("key1", base::Version("1.0.0.0"),
                             base::FilePath(FILE_PATH_LITERAL("/test/path/1"))))
        .WillOnce([&] { run_loop.Quit(); });
    EXPECT_CALL(manager, InstallerRegistered("key1", "1.0.0.0")).WillOnce([&] {
      override_registered = true;
    });
  }
  delegate.RegisterOnDemandComponent("key1", "1.0.0.0", "component1");
  run_loop.Run();
  EXPECT_TRUE(override_registered);

  // Override absent: only `InstallerRegistered()` runs.
  base::test::TestFuture<void> unoverridden_registered;
  EXPECT_CALL(manager, InstallerRegistered("key2", "2.0.0.0")).WillOnce([&] {
    unoverridden_registered.SetValue();
  });
  delegate.RegisterOnDemandComponent("key2", "2.0.0.0", "component2");
  ASSERT_TRUE(unoverridden_registered.Wait());
}

TEST_F(OverrideManifestAssetManagerDelegateTest,
       NotifiesNulloptWhenManifestPathMissing) {
  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  base::FilePath config_path = temp_dir_.GetPath().AppendASCII("config.json");
  ASSERT_TRUE(base::WriteFile(config_path, "{}"));

  OverrideManifestAssetManagerDelegate delegate(config_path);
  base::test::TestFuture<std::optional<base::FilePath>> manifest_future;
  auto subscription =
      delegate.ListenForManifestReady(manifest_future.GetRepeatingCallback());
  EXPECT_EQ(manifest_future.Get(), std::nullopt);
}

}  // namespace
}  // namespace optimization_guide
