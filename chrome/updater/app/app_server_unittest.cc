// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/app/app_server.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/scoped_command_line.h"
#include "base/test/task_environment.h"
#include "base/test/values_test_util.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/prefs.h"
#include "chrome/updater/test/test_scope.h"
#include "chrome/updater/update_service.h"
#include "chrome/updater/update_service_internal.h"
#include "chrome/updater/updater_scope.h"
#include "chrome/updater/updater_version.h"
#include "chrome/updater/util/util.h"
#include "components/prefs/pref_service.h"
#include "components/update_client/crx_cache.h"
#include "components/update_client/update_client_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace updater {
namespace {

using ::testing::Invoke;
using ::testing::Return;

class AppServerTest : public AppServer {
 public:
  AppServerTest() {
    ON_CALL(*this, ActiveDuty)
        .WillByDefault(Invoke(this, &AppServerTest::Shutdown0));
    ON_CALL(*this, ActiveDutyInternal)
        .WillByDefault(Invoke(this, &AppServerTest::Shutdown0));
  }

  MOCK_METHOD(void, ActiveDuty, (scoped_refptr<UpdateService>), (override));
  MOCK_METHOD(void,
              ActiveDutyInternal,
              (scoped_refptr<UpdateServiceInternal>),
              (override));
  MOCK_METHOD(bool, SwapInNewVersion, (), (override));
  MOCK_METHOD(void, RepairUpdater, (UpdaterScope, bool), (override));
  MOCK_METHOD(void, UninstallSelf, (), (override));
  MOCK_METHOD(bool, ShutdownIfIdleAfterTask, (), (override));
  MOCK_METHOD(void, OnDelayedTaskComplete, (), (override));

  using AppServer::config;
  using AppServer::Shutdown;

 private:
  ~AppServerTest() override = default;

  UpdaterScope updater_scope() const override {
    return GetUpdaterScopeForTesting();
  }

  void Shutdown0() { Shutdown(0); }
};

void ClearPrefs() {
  const UpdaterScope updater_scope = GetUpdaterScopeForTesting();
  for (const std::optional<base::FilePath>& path :
       {GetInstallDirectory(updater_scope),
        GetVersionedInstallDirectory(updater_scope)}) {
    ASSERT_TRUE(path);
    ASSERT_TRUE(
        base::DeleteFile(path->Append(FILE_PATH_LITERAL("prefs.json"))));
  }
}

class AppServerTestCase : public testing::Test {
 public:
  void SetUp() override {
#if BUILDFLAG(IS_MAC)
    if (GetUpdaterScopeForTesting() == UpdaterScope::kSystem) {
      GTEST_SKIP();
    }
#endif  // BUILDFLAG(IS_MAC)
    ClearPrefs();
  }

 private:
  base::test::TaskEnvironment environment_;
};

}  // namespace

TEST_F(AppServerTestCase, SelfUninstall) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchUTF8(
      kServerServiceSwitch, kServerUpdateServiceInternalSwitchValue);
  {
    scoped_refptr<GlobalPrefs> global_prefs =
        CreateGlobalPrefs(GetUpdaterScopeForTesting());
    ASSERT_TRUE(global_prefs);
    global_prefs->SetActiveVersion("9999999");
    PrefsCommitPendingWrites(global_prefs->GetPrefService());
    scoped_refptr<LocalPrefs> local_prefs =
        CreateLocalPrefs(GetUpdaterScopeForTesting());
    local_prefs->SetQualified(true);
    PrefsCommitPendingWrites(local_prefs->GetPrefService());
  }
  auto app = base::MakeRefCounted<AppServerTest>();

  // Expect the app to ActiveDutyInternal then SelfUninstall.
  EXPECT_CALL(*app, ActiveDuty).Times(0);
  EXPECT_CALL(*app, ActiveDutyInternal);
  EXPECT_CALL(*app, SwapInNewVersion).Times(0);
  EXPECT_CALL(*app, UninstallSelf);
  EXPECT_EQ(app->Run(), 0);
  EXPECT_TRUE(CreateLocalPrefs(GetUpdaterScopeForTesting())->GetQualified());
}

TEST_F(AppServerTestCase, SelfPromote) {
  {
    scoped_refptr<LocalPrefs> local_prefs =
        CreateLocalPrefs(GetUpdaterScopeForTesting());
    local_prefs->SetQualified(true);
    PrefsCommitPendingWrites(local_prefs->GetPrefService());
  }
  {
    auto app = base::MakeRefCounted<AppServerTest>();

    // Expect the app to SwapInNewVersion and then ActiveDuty then
    // Shutdown(0).
    EXPECT_CALL(*app, ActiveDuty);
    EXPECT_CALL(*app, SwapInNewVersion).WillOnce(Return(true));
    EXPECT_CALL(*app, UninstallSelf).Times(0);
    EXPECT_EQ(app->Run(), 0);
  }
  scoped_refptr<GlobalPrefs> global_prefs =
      CreateGlobalPrefs(GetUpdaterScopeForTesting());
  ASSERT_TRUE(global_prefs);
  EXPECT_FALSE(global_prefs->GetSwapping());
  EXPECT_EQ(global_prefs->GetActiveVersion(), kUpdaterVersion);
}

TEST_F(AppServerTestCase, InstallAutoPromotes) {
  {
    auto app = base::MakeRefCounted<AppServerTest>();

    // Expect the app to SwapInNewVersion and then ActiveDuty then
    // Shutdown(0). In this case it bypasses qualification.
    EXPECT_CALL(*app, ActiveDuty);
    EXPECT_CALL(*app, SwapInNewVersion).WillOnce(Return(true));
    EXPECT_CALL(*app, UninstallSelf).Times(0);
    EXPECT_EQ(app->Run(), 0);
    EXPECT_FALSE(CreateLocalPrefs(GetUpdaterScopeForTesting())->GetQualified());
  }
  scoped_refptr<GlobalPrefs> global_prefs =
      CreateGlobalPrefs(GetUpdaterScopeForTesting());
  ASSERT_TRUE(global_prefs);
  EXPECT_FALSE(global_prefs->GetSwapping());
  EXPECT_EQ(global_prefs->GetActiveVersion(), kUpdaterVersion);
}

TEST_F(AppServerTestCase, SelfPromoteFails) {
  {
    scoped_refptr<LocalPrefs> local_prefs =
        CreateLocalPrefs(GetUpdaterScopeForTesting());
    local_prefs->SetQualified(true);
    PrefsCommitPendingWrites(local_prefs->GetPrefService());
  }
  {
    auto app = base::MakeRefCounted<AppServerTest>();

    // Expect the app to SwapInNewVersion and then Shutdown(2).
    EXPECT_CALL(*app, ActiveDuty).Times(0);
    EXPECT_CALL(*app, SwapInNewVersion).WillOnce(Return(false));
    EXPECT_CALL(*app, UninstallSelf).Times(0);
    EXPECT_EQ(app->Run(), kErrorFailedToSwap);
  }
  scoped_refptr<GlobalPrefs> global_prefs =
      CreateGlobalPrefs(GetUpdaterScopeForTesting());
  ASSERT_TRUE(global_prefs);
  EXPECT_TRUE(global_prefs->GetSwapping());
  EXPECT_TRUE(global_prefs->GetMigratedLegacyUpdaters());
  EXPECT_EQ(global_prefs->GetActiveVersion(), "0");
}

TEST_F(AppServerTestCase, ActiveDutyAlready) {
  {
    scoped_refptr<GlobalPrefs> global_prefs =
        CreateGlobalPrefs(GetUpdaterScopeForTesting());
    ASSERT_TRUE(global_prefs);
    global_prefs->SetActiveVersion(kUpdaterVersion);
    PrefsCommitPendingWrites(global_prefs->GetPrefService());
    scoped_refptr<LocalPrefs> local_prefs =
        CreateLocalPrefs(GetUpdaterScopeForTesting());
    local_prefs->SetQualified(true);
    PrefsCommitPendingWrites(local_prefs->GetPrefService());
  }
  {
    auto app = base::MakeRefCounted<AppServerTest>();

    // Expect the app to ActiveDuty and then Shutdown(0).
    EXPECT_CALL(*app, ActiveDuty);
    EXPECT_CALL(*app, SwapInNewVersion).Times(0);
    EXPECT_CALL(*app, UninstallSelf).Times(0);
    EXPECT_EQ(app->Run(), 0);
  }
  scoped_refptr<GlobalPrefs> global_prefs =
      CreateGlobalPrefs(GetUpdaterScopeForTesting());
  ASSERT_TRUE(global_prefs);
  EXPECT_FALSE(global_prefs->GetSwapping());
  EXPECT_EQ(global_prefs->GetActiveVersion(), kUpdaterVersion);
}

TEST_F(AppServerTestCase, StateDirty) {
  {
    scoped_refptr<GlobalPrefs> global_prefs =
        CreateGlobalPrefs(GetUpdaterScopeForTesting());
    ASSERT_TRUE(global_prefs);
    global_prefs->SetActiveVersion(kUpdaterVersion);
    global_prefs->SetSwapping(true);
    PrefsCommitPendingWrites(global_prefs->GetPrefService());
    scoped_refptr<LocalPrefs> local_prefs =
        CreateLocalPrefs(GetUpdaterScopeForTesting());
    local_prefs->SetQualified(true);
    PrefsCommitPendingWrites(local_prefs->GetPrefService());
  }
  {
    auto app = base::MakeRefCounted<AppServerTest>();

    // Expect the app to SwapInNewVersion and then ActiveDuty and then
    // Shutdown(0).
    EXPECT_CALL(*app, ActiveDuty);
    EXPECT_CALL(*app, SwapInNewVersion).WillOnce(Return(true));
    EXPECT_CALL(*app, UninstallSelf).Times(0);
    EXPECT_EQ(app->Run(), 0);
  }
  scoped_refptr<GlobalPrefs> global_prefs =
      CreateGlobalPrefs(GetUpdaterScopeForTesting());
  ASSERT_TRUE(global_prefs);
  EXPECT_FALSE(global_prefs->GetSwapping());
  EXPECT_EQ(global_prefs->GetActiveVersion(), kUpdaterVersion);
}

TEST_F(AppServerTestCase, StateDirtySwapFails) {
  {
    scoped_refptr<GlobalPrefs> global_prefs =
        CreateGlobalPrefs(GetUpdaterScopeForTesting());
    ASSERT_TRUE(global_prefs);
    global_prefs->SetActiveVersion(kUpdaterVersion);
    global_prefs->SetSwapping(true);
    PrefsCommitPendingWrites(global_prefs->GetPrefService());
    scoped_refptr<LocalPrefs> local_prefs =
        CreateLocalPrefs(GetUpdaterScopeForTesting());
    local_prefs->SetQualified(true);
    PrefsCommitPendingWrites(local_prefs->GetPrefService());
  }
  {
    auto app = base::MakeRefCounted<AppServerTest>();

    // Expect the app to SwapInNewVersion and Shutdown(2).
    EXPECT_CALL(*app, ActiveDuty).Times(0);
    EXPECT_CALL(*app, SwapInNewVersion).WillOnce(Return(false));
    EXPECT_CALL(*app, UninstallSelf).Times(0);
    EXPECT_EQ(app->Run(), kErrorFailedToSwap);
  }
  scoped_refptr<GlobalPrefs> global_prefs =
      CreateGlobalPrefs(GetUpdaterScopeForTesting());
  ASSERT_TRUE(global_prefs);
  EXPECT_TRUE(global_prefs->GetSwapping());
  EXPECT_TRUE(global_prefs->GetMigratedLegacyUpdaters());
  EXPECT_EQ(global_prefs->GetActiveVersion(), kUpdaterVersion);
}

// `AppServer::Uninitialize()` must wait for the `CrxCache` operations that are
// still in flight when the server shuts down, and for their metadata writes,
// before it releases the global prefs lock and `Run()` returns. Otherwise, the
// thread pool shutdown skips the pending cache operations, and the next server
// reads stale metadata and deletes the cached CRXs as orphans.
TEST_F(AppServerTestCase, FlushesCrxCacheOnShutdown) {
  const UpdaterScope scope = GetUpdaterScopeForTesting();
  const std::optional<base::FilePath> crx_cache_dir =
      GetCrxCacheDirectory(scope);
  ASSERT_TRUE(crx_cache_dir);
  ASSERT_TRUE(base::DeletePathRecursively(*crx_cache_dir));

  // Runs on every exit path. `CrxCache` posts its teardown to the thread pool,
  // so wait for the teardown before deleting the cache directory.
  const absl::Cleanup delete_crx_cache_dir = [&crx_cache_dir] {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    EXPECT_TRUE(base::DeletePathRecursively(*crx_cache_dir));
  };

  {
    scoped_refptr<GlobalPrefs> global_prefs = CreateGlobalPrefs(scope);
    ASSERT_TRUE(global_prefs);
    global_prefs->SetActiveVersion(kUpdaterVersion);
    PrefsCommitPendingWrites(global_prefs->GetPrefService());
    scoped_refptr<LocalPrefs> local_prefs = CreateLocalPrefs(scope);
    local_prefs->SetQualified(true);
    PrefsCommitPendingWrites(local_prefs->GetPrefService());
  }

  constexpr int kNumEntries = 8;
  const auto app_id = [](int i) {
    return base::StrCat({"test_app_", base::NumberToString(i)});
  };
  const auto hash = [](int i) {
    return base::StrCat({"test_hash_", base::NumberToString(i)});
  };

  // `CrxCache::Put()` moves a file into the cache and then deletes the
  // directory the file came from, so every file gets a directory of its own.
  base::ScopedTempDir payload_dir;
  ASSERT_TRUE(payload_dir.CreateUniqueTempDir());
  std::vector<base::FilePath> crx_files;
  for (int i = 0; i < kNumEntries; ++i) {
    const base::FilePath dir =
        payload_dir.GetPath().AppendASCII(base::NumberToString(i));
    ASSERT_TRUE(base::CreateDirectory(dir));
    crx_files.push_back(dir.AppendASCII("test.crx"));
    ASSERT_TRUE(base::WriteFile(crx_files.back(), "payload"));
  }

  {
    auto app = base::MakeRefCounted<AppServerTest>();

    // Shut down without waiting for any of the `Put()`s, so that they are
    // still in flight when `Uninitialize()` runs. Every `Put()` commits a
    // metadata write of its own, so a server that does not flush returns from
    // `Run()` long before the last entry reaches the disk.
    EXPECT_CALL(*app, ActiveDuty).WillOnce([&](scoped_refptr<UpdateService>) {
      scoped_refptr<update_client::CrxCache> crx_cache =
          app->config()->GetCrxCache();
      for (int i = 0; i < kNumEntries; ++i) {
        crx_cache->Put(
            crx_files[i], app_id(i), hash(i),
            base::BindOnce(
                [](base::expected<base::FilePath, update_client::UnpackerError>
                       result) { EXPECT_TRUE(result.has_value()); }));
      }
      app->Shutdown(0);
    });
    EXPECT_CALL(*app, SwapInNewVersion).Times(0);
    EXPECT_CALL(*app, UninstallSelf).Times(0);
    EXPECT_EQ(app->Run(), 0);

    // By the time `Run()` returns, every entry and its CRX are on disk.
    const base::DictValue metadata = base::test::ParseJsonDictFromFile(
        crx_cache_dir->Append(FILE_PATH_LITERAL("metadata.json")));
    const base::DictValue* hashes = metadata.FindDict("hashes");
    ASSERT_TRUE(hashes);
    for (int i = 0; i < kNumEntries; ++i) {
      SCOPED_TRACE(i);
      const base::DictValue* entry = hashes->FindDict(hash(i));
      ASSERT_TRUE(entry);
      EXPECT_EQ(entry->FindStr("appid"), app_id(i));
      EXPECT_TRUE(base::PathExists(crx_cache_dir->AppendASCII(hash(i))));
    }
  }
}

// An unqualified qualifying server releases `GlobalPrefs` before creating its
// `Configurator`, so it must not open the shared global CRX cache directory
// (which the active server may own concurrently).
TEST_F(AppServerTestCase,
       UnqualifiedQualifyingServerDoesNotOpenGlobalCrxCache) {
  const UpdaterScope scope = GetUpdaterScopeForTesting();
  const std::optional<base::FilePath> crx_cache_dir =
      GetCrxCacheDirectory(scope);
  ASSERT_TRUE(crx_cache_dir);
  ASSERT_TRUE(base::DeletePathRecursively(*crx_cache_dir));
  ASSERT_TRUE(base::CreateDirectory(*crx_cache_dir));
  const absl::Cleanup delete_crx_cache_dir = [&crx_cache_dir] {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    EXPECT_TRUE(base::DeletePathRecursively(*crx_cache_dir));
  };

  // Plant a CRX file without `metadata.json` to simulate an active server's
  // global cache directory. If the qualifying server opened the global cache,
  // `CrxCache` startup would delete this file as an orphan.
  const base::FilePath active_crx = crx_cache_dir->AppendASCII("in_flight_crx");
  ASSERT_TRUE(base::WriteFile(active_crx, "payload"));

  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchUTF8(
      kServerServiceSwitch, kServerUpdateServiceInternalSwitchValue);
  {
    scoped_refptr<GlobalPrefs> global_prefs = CreateGlobalPrefs(scope);
    ASSERT_TRUE(global_prefs);
    global_prefs->SetActiveVersion("0.1");
    PrefsCommitPendingWrites(global_prefs->GetPrefService());
    scoped_refptr<LocalPrefs> local_prefs = CreateLocalPrefs(scope);
    local_prefs->SetQualified(false);
    PrefsCommitPendingWrites(local_prefs->GetPrefService());
  }

  auto app = base::MakeRefCounted<AppServerTest>();
  EXPECT_CALL(*app, ActiveDuty).Times(0);
  EXPECT_CALL(*app, ActiveDutyInternal)
      .WillOnce([&](scoped_refptr<UpdateServiceInternal>) {
        ASSERT_TRUE(app->config());
        base::RunLoop run_loop;
        app->config()->GetCrxCache()->GetByHash(
            "in_flight_crx",
            base::BindOnce(
                [](base::OnceClosure quit,
                   base::expected<base::FilePath, update_client::UnpackerError>
                       result) {
                  ASSERT_FALSE(result.has_value());
                  EXPECT_EQ(result.error(),
                            update_client::UnpackerError::kCrxCacheNotProvided);
                  std::move(quit).Run();
                },
                run_loop.QuitClosure()));
        run_loop.Run();
        app->Shutdown(0);
      });
  EXPECT_CALL(*app, SwapInNewVersion).Times(0);
  EXPECT_CALL(*app, UninstallSelf).Times(0);
  EXPECT_EQ(app->Run(), 0);

  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_TRUE(base::PathExists(active_crx));
}

TEST_F(AppServerTestCase,
       UnqualifiedNonInternalServerDoesNotCreateConfigurator) {
  const UpdaterScope scope = GetUpdaterScopeForTesting();
  const std::optional<base::FilePath> crx_cache_dir =
      GetCrxCacheDirectory(scope);
  ASSERT_TRUE(crx_cache_dir);
  ASSERT_TRUE(base::DeletePathRecursively(*crx_cache_dir));
  ASSERT_TRUE(base::CreateDirectory(*crx_cache_dir));
  const absl::Cleanup delete_crx_cache_dir = [&crx_cache_dir] {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    EXPECT_TRUE(base::DeletePathRecursively(*crx_cache_dir));
  };

  const base::FilePath active_crx = crx_cache_dir->AppendASCII("in_flight_crx");
  ASSERT_TRUE(base::WriteFile(active_crx, "payload"));

  {
    scoped_refptr<GlobalPrefs> global_prefs = CreateGlobalPrefs(scope);
    ASSERT_TRUE(global_prefs);
    global_prefs->SetActiveVersion("0.1");
    PrefsCommitPendingWrites(global_prefs->GetPrefService());
    scoped_refptr<LocalPrefs> local_prefs = CreateLocalPrefs(scope);
    local_prefs->SetQualified(false);
    PrefsCommitPendingWrites(local_prefs->GetPrefService());
  }

  auto app = base::MakeRefCounted<AppServerTest>();
  EXPECT_CALL(*app, ActiveDutyInternal).Times(0);
  EXPECT_CALL(*app, SwapInNewVersion).Times(0);
  EXPECT_CALL(*app, UninstallSelf).Times(0);
#if BUILDFLAG(IS_WIN)
  EXPECT_CALL(*app, ActiveDuty).Times(0);
  EXPECT_EQ(app->Run(), std::to_underlying(UpdateService::Result::kInactive));
#else
  EXPECT_CALL(*app, ActiveDuty).WillOnce([&](scoped_refptr<UpdateService>) {
    EXPECT_FALSE(app->config());
    app->Shutdown(0);
  });
  EXPECT_EQ(app->Run(), 0);
#endif
  EXPECT_FALSE(app->config());

  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_TRUE(base::PathExists(active_crx));
}

}  // namespace updater
