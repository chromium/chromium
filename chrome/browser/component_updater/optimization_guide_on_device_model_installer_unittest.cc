// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/component_updater/optimization_guide_on_device_model_installer.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/callback_list.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/execution_fence.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_future.h"
#include "base/version.h"
#include "build/build_config.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/component_updater/component_updater_paths.h"
#include "components/component_updater/component_updater_service.h"
#include "components/component_updater/mock_component_updater_service.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"
#include "components/optimization_guide/core/model_execution/manifest_provider.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/network_change_notifier.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_POSIX)
#include <unistd.h>
#endif

namespace component_updater {
namespace {

using AssetManager =
    optimization_guide::ManifestAssetManagerDelegate::AssetManager;
using InstalledAsset =
    optimization_guide::ManifestAssetManagerDelegate::InstalledAsset;
using DiskSpaceCheckReason =
    optimization_guide::ManifestMonitorDelegate::DiskSpaceCheckReason;
using ::testing::_;
using ::testing::Return;
using ::testing::ReturnRef;

constexpr char kValidPublicKeyHex[] =
    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

class MockAssetManager : public AssetManager {
 public:
  MockAssetManager() = default;
  ~MockAssetManager() override = default;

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

class MockOnDemandUpdater : public OnDemandUpdater {
 public:
  MockOnDemandUpdater() = default;
  ~MockOnDemandUpdater() override = default;

  MOCK_METHOD(void,
              OnDemandUpdate,
              (const std::string& id, Priority priority, Callback callback),
              (override));
};

class OptimizationGuideOnDeviceModelInstallerTest : public testing::Test {
 protected:
  void TearDown() override {
#if !BUILDFLAG(IS_ANDROID)
    TestingBrowserProcess::GetGlobal()->SetComponentUpdater(nullptr);
#endif
  }

  content::BrowserTaskEnvironment task_environment_;
};
TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       GetFreeDiskSpacePromotesQueuedAndSubsequentChecks) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);
  auto delegate = CreateManifestAssetManagerDelegate();
  base::ScopedBestEffortExecutionFence fence;

  base::test::TestFuture<std::optional<base::ByteSize>> queued;
  delegate->GetFreeDiskSpace(queued.GetCallback());
  delegate->SetDiskSpaceCheckPriority(DiskSpaceCheckReason::kInitialization,
                                      /*user_visible=*/true);
  EXPECT_TRUE(queued.Get().has_value());

  base::test::TestFuture<std::optional<base::ByteSize>> subsequent;
  delegate->GetFreeDiskSpace(subsequent.GetCallback());
  EXPECT_TRUE(subsequent.Get().has_value());

  delegate->SetDiskSpaceCheckPriority(DiskSpaceCheckReason::kAssetRegistration,
                                      /*user_visible=*/true);
  delegate->SetDiskSpaceCheckPriority(DiskSpaceCheckReason::kInitialization,
                                      /*user_visible=*/false);
  base::test::TestFuture<std::optional<base::ByteSize>> foreground;
  delegate->GetFreeDiskSpace(foreground.GetCallback());
  EXPECT_TRUE(foreground.Get().has_value());

  delegate->SetDiskSpaceCheckPriority(DiskSpaceCheckReason::kInitialization,
                                      /*user_visible=*/true);
  delegate->SetDiskSpaceCheckPriority(DiskSpaceCheckReason::kAssetRegistration,
                                      /*user_visible=*/false);
  base::test::TestFuture<std::optional<base::ByteSize>> initializing;
  delegate->GetFreeDiskSpace(initializing.GetCallback());
  EXPECT_TRUE(initializing.Get().has_value());
  delegate->SetDiskSpaceCheckPriority(DiskSpaceCheckReason::kInitialization,
                                      /*user_visible=*/false);
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest, GetInstalledAssets) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);
  base::FilePath install_dir;
  ASSERT_TRUE(base::PathService::Get(DIR_COMPONENT_USER, &install_dir));

  const std::string kAmbiguousManifestModelKey =
      "1111111111111111111111111111111111111111111111111111111111111111";
  const std::string kEmptyManifestModelKey =
      "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";
  const std::string kLegacyBaseModelKey =
      "5ab6799b9cd59e4f9cbe1f4a80f5529074ea873af991002643860336a6388663";

  ASSERT_TRUE(base::CreateDirectory(
      install_dir.Append(FILE_PATH_LITERAL("OptGuideOnDeviceModel"))
          .AppendASCII("2025.8.8.1141")));
  ASSERT_TRUE(base::CreateDirectory(
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kValidPublicKeyHex)
          .AppendASCII("1.0.0.0")));
  ASSERT_TRUE(base::CreateDirectory(
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kAmbiguousManifestModelKey)
          .AppendASCII("1.0.0.0")));
  ASSERT_TRUE(base::CreateDirectory(
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kAmbiguousManifestModelKey)
          .AppendASCII("1.2.0.0")));
  ASSERT_TRUE(base::CreateDirectory(
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kEmptyManifestModelKey)));
  ASSERT_TRUE(base::CreateDirectory(
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII("invalid_public_key")
          .AppendASCII("1.0.0.0")));

  auto delegate = CreateManifestAssetManagerDelegate();
  base::test::TestFuture<std::vector<InstalledAsset>> future;
  delegate->GetInstalledAssets(future.GetCallback());
  EXPECT_THAT(
      future.Get(),
      testing::UnorderedElementsAre(
          InstalledAsset{kLegacyBaseModelKey, base::Version("2025.8.8.1141")},
          InstalledAsset{kValidPublicKeyHex, base::Version("1.0.0.0")},
          InstalledAsset{kAmbiguousManifestModelKey, std::nullopt},
          InstalledAsset{kEmptyManifestModelKey, std::nullopt}));
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       RequestUpdateFailsWithInvalidKeyOrMissingComponentUpdater) {
  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());

  // 1. An invalid hex key completes asynchronously via `OnUpdateComplete()`.
  {
    base::RunLoop run_loop;
    EXPECT_CALL(asset_manager,
                OnUpdateRequestComplete("invalid_public_key",
                                        update_client::Error::INVALID_ARGUMENT))
        .WillOnce(
            [&](const std::string&, update_client::Error) { run_loop.Quit(); });
    delegate->RequestUpdate("invalid_public_key", /*is_background=*/false);
    run_loop.Run();
  }

  // 2. A valid key when `g_browser_process->component_updater()` is null also
  // completes asynchronously via `OnUpdateComplete()`.
  {
    base::RunLoop run_loop;
    EXPECT_CALL(asset_manager,
                OnUpdateRequestComplete(kValidPublicKeyHex,
                                        update_client::Error::SERVICE_ERROR))
        .WillOnce(
            [&](const std::string&, update_client::Error) { run_loop.Quit(); });
    delegate->RequestUpdate(kValidPublicKeyHex, /*is_background=*/false);
    run_loop.Run();
  }
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       ConnectionMeteredChangedDeduplicatesNotifications) {
  net::test::ScopedMockNetworkChangeNotifier mock_notifier;
  mock_notifier.mock_network_change_notifier()->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  mock_notifier.mock_network_change_notifier()->SetConnectionCost(
      net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);

  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());
  EXPECT_FALSE(delegate->IsConnectionMetered());

  // Redundant notifications with the same metered state do not notify
  // `asset_manager`.
  EXPECT_CALL(asset_manager, OnMeteredConnectionChanged()).Times(0);
  net::NetworkChangeNotifier::NotifyObserversOfConnectionCostChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  task_environment_.RunUntilIdle();  // nocheck

  // Transitioning to a metered connection notifies once.
  mock_notifier.mock_network_change_notifier()->SetConnectionCost(
      net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  {
    base::RunLoop run_loop;
    EXPECT_CALL(asset_manager, OnMeteredConnectionChanged()).WillOnce([&]() {
      run_loop.Quit();
    });
    net::NetworkChangeNotifier::NotifyObserversOfConnectionCostChangeForTests(
        net::NetworkChangeNotifier::CONNECTION_COST_METERED);
    run_loop.Run();
  }
  // A follow-up `OnNetworkChanged` while still metered is deduplicated.
  net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_4G);
  task_environment_.RunUntilIdle();  // nocheck
  EXPECT_TRUE(delegate->IsConnectionMetered());

  // Going briefly offline (e.g. during a hotspot -> Wi-Fi handoff) reports
  // `CONNECTION_COST_UNMETERED`, but is ignored while `IsOffline()` is true so
  // the last online metered state and `IsConnectionMetered()` are preserved
  // while offline.
  mock_notifier.mock_network_change_notifier()->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_NONE);
  mock_notifier.mock_network_change_notifier()->SetConnectionCost(
      net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  EXPECT_TRUE(delegate->IsConnectionMetered());
  EXPECT_CALL(asset_manager, OnMeteredConnectionChanged()).Times(0);
  net::NetworkChangeNotifier::NotifyObserversOfConnectionCostChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_NONE);
  task_environment_.RunUntilIdle();  // nocheck
  EXPECT_TRUE(delegate->IsConnectionMetered());

  // Once the unmetered Wi-Fi connection comes online, `OnNetworkChanged`
  // notifies `asset_manager` once.
  mock_notifier.mock_network_change_notifier()->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  {
    base::RunLoop run_loop;
    EXPECT_CALL(asset_manager, OnMeteredConnectionChanged()).WillOnce([&]() {
      run_loop.Quit();
    });
    net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
        net::NetworkChangeNotifier::CONNECTION_WIFI);
    run_loop.Run();
  }
  EXPECT_FALSE(delegate->IsConnectionMetered());

  // Going offline from an unmetered connection and reconnecting to the same
  // unmetered Wi-Fi connection also notifies `asset_manager` on reconnect so
  // downloads that failed while offline can be retried.
  mock_notifier.mock_network_change_notifier()->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_NONE);
  EXPECT_CALL(asset_manager, OnMeteredConnectionChanged()).Times(0);
  net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_NONE);
  task_environment_.RunUntilIdle();  // nocheck
  EXPECT_FALSE(delegate->IsConnectionMetered());

  mock_notifier.mock_network_change_notifier()->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  {
    base::RunLoop run_loop;
    EXPECT_CALL(asset_manager, OnMeteredConnectionChanged()).WillOnce([&]() {
      run_loop.Quit();
    });
    net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
        net::NetworkChangeNotifier::CONNECTION_WIFI);
    run_loop.Run();
  }
  EXPECT_FALSE(delegate->IsConnectionMetered());
}

// `TestingBrowserProcess::SetComponentUpdater` is only available on non-Android
// platforms.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       RequestUpdateCompletionAndInvalidation) {
  auto cus = std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  MockComponentUpdateService* cus_ptr = cus.get();
  MockOnDemandUpdater on_demand_updater;
  ON_CALL(*cus_ptr, GetOnDemandUpdater())
      .WillByDefault(ReturnRef(on_demand_updater));
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));

  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());

  const std::string crx_id =
      *optimization_guide::GetCrxIdFromPublicKeyHex(kValidPublicKeyHex);

  // 1. Background and foreground on-demand results forward the exact
  // `update_client::Error` to `OnUpdateRequestComplete`.
  for (auto [is_background, priority, error] : {
           std::tuple{true, OnDemandUpdater::Priority::BACKGROUND,
                      update_client::Error::UPDATE_DISABLED},
           std::tuple{false, OnDemandUpdater::Priority::FOREGROUND,
                      update_client::Error::NONE},
           std::tuple{false, OnDemandUpdater::Priority::FOREGROUND,
                      update_client::Error::UPDATE_IN_PROGRESS},
           std::tuple{false, OnDemandUpdater::Priority::FOREGROUND,
                      update_client::Error::RETRY_LATER},
       }) {
    base::RunLoop run_loop;
    EXPECT_CALL(on_demand_updater, OnDemandUpdate(crx_id, priority, _))
        .WillOnce([error](const std::string&, OnDemandUpdater::Priority,
                          Callback callback) {
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE, base::BindOnce(std::move(callback), error));
        });
    EXPECT_CALL(asset_manager,
                OnUpdateRequestComplete(kValidPublicKeyHex, error))
        .WillOnce(
            [&](const std::string&, update_client::Error) { run_loop.Quit(); });
    delegate->RequestUpdate(kValidPublicKeyHex, is_background);
    run_loop.Run();
  }

  // 2. A second `RequestUpdate()` supersedes the first, and `Uninstall()`
  // invalidates an in-flight request.
  Callback first_callback;
  Callback second_callback;
  Callback third_callback;
  EXPECT_CALL(on_demand_updater,
              OnDemandUpdate(crx_id, OnDemandUpdater::Priority::FOREGROUND, _))
      .WillOnce(
          [&](const std::string&, OnDemandUpdater::Priority,
              Callback callback) { first_callback = std::move(callback); })
      .WillOnce(
          [&](const std::string&, OnDemandUpdater::Priority,
              Callback callback) { second_callback = std::move(callback); })
      .WillOnce(
          [&](const std::string&, OnDemandUpdater::Priority,
              Callback callback) { third_callback = std::move(callback); });

  delegate->RequestUpdate(kValidPublicKeyHex, /*is_background=*/false);
  delegate->RequestUpdate(kValidPublicKeyHex, /*is_background=*/false);

  EXPECT_CALL(asset_manager, OnUpdateRequestComplete(_, _)).Times(0);
  std::move(first_callback).Run(update_client::Error::UPDATE_CANCELED);

  EXPECT_CALL(asset_manager,
              OnUpdateRequestComplete(kValidPublicKeyHex,
                                      update_client::Error::UPDATE_CANCELED))
      .Times(1);
  std::move(second_callback).Run(update_client::Error::UPDATE_CANCELED);

  delegate->RequestUpdate(kValidPublicKeyHex, /*is_background=*/false);
  EXPECT_CALL(*cus_ptr, UnregisterComponent(crx_id)).WillOnce(Return(true));
  delegate->Uninstall(kValidPublicKeyHex);

  EXPECT_CALL(asset_manager, OnUpdateRequestComplete(_, _)).Times(0);
  std::move(third_callback).Run(update_client::Error::NONE);
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       ForwardsTerminalEventsForRegisteredModelsAndFiltersNonModels) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);

  auto cus = std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  ServiceObserver* registered_observer = nullptr;
  EXPECT_CALL(*cus, AddObserver(_)).WillOnce([&](ServiceObserver* observer) {
    registered_observer = observer;
  });
  EXPECT_CALL(*cus, RemoveObserver(_)).WillOnce([&](ServiceObserver* observer) {
    EXPECT_EQ(observer, registered_observer);
    registered_observer = nullptr;
  });
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));

  const std::string kManifestModelCrxId =
      *optimization_guide::GetCrxIdFromPublicKeyHex(kValidPublicKeyHex);

  testing::StrictMock<MockAssetManager> asset_manager;
  {
    auto delegate = CreateManifestAssetManagerDelegate();
    delegate->SetAssetManager(asset_manager.GetWeakPtr());
    base::test::TestFuture<void> registration_future;
    EXPECT_CALL(asset_manager,
                InstallerRegistered(kValidPublicKeyHex, "1.0.0.0"))
        .WillOnce([&]() { registration_future.SetValue(); });
    delegate->RegisterOnDemandComponent(kValidPublicKeyHex, "1.0.0.0",
                                        "gemma4_component");
    ASSERT_TRUE(registration_future.Wait());
    ASSERT_NE(registered_observer, nullptr);

    // Non-terminal event for the registered model must be ignored.
    EXPECT_CALL(asset_manager, OnAssetUpdateEvent).Times(0);
    CrxUpdateItem downloading_item;
    downloading_item.id = kManifestModelCrxId;
    downloading_item.state = update_client::ComponentState::kDownloading;
    registered_observer->OnEvent(downloading_item);
    testing::Mock::VerifyAndClearExpectations(&asset_manager);

    // Terminal events for unrelated components must be ignored.
    EXPECT_CALL(asset_manager, OnAssetUpdateEvent).Times(0);
    std::string non_model_crx_id = std::string(32, 'a');
    CrxUpdateItem non_model_item;
    non_model_item.id = non_model_crx_id;
    non_model_item.state = update_client::ComponentState::kUpdateError;
    non_model_item.error_category = update_client::ErrorCategory::kDownload;
    non_model_item.error_code =
        static_cast<int>(update_client::CrxDownloaderError::DISK_FULL);
    registered_observer->OnEvent(non_model_item);
    testing::Mock::VerifyAndClearExpectations(&asset_manager);

    // Terminal error event for the registered model must be forwarded with its
    // unmodified 32-bit error_code.
    EXPECT_CALL(asset_manager,
                OnAssetUpdateEvent(kValidPublicKeyHex,
                                   update_client::ComponentState::kUpdateError,
                                   update_client::ErrorCategory::kDownload,
                                   static_cast<int>(0x80070070)));
    CrxUpdateItem error_item;
    error_item.id = kManifestModelCrxId;
    error_item.state = update_client::ComponentState::kUpdateError;
    error_item.error_category = update_client::ErrorCategory::kDownload;
    error_item.error_code = static_cast<int>(0x80070070);
    registered_observer->OnEvent(error_item);
    testing::Mock::VerifyAndClearExpectations(&asset_manager);

    // Terminal success event for the registered model must also be forwarded.
    EXPECT_CALL(asset_manager,
                OnAssetUpdateEvent(kValidPublicKeyHex,
                                   update_client::ComponentState::kUpdated,
                                   update_client::ErrorCategory::kNone, 0));
    CrxUpdateItem updated_item;
    updated_item.id = kManifestModelCrxId;
    updated_item.state = update_client::ComponentState::kUpdated;
    registered_observer->OnEvent(updated_item);
    testing::Mock::VerifyAndClearExpectations(&asset_manager);
  }

  EXPECT_EQ(registered_observer, nullptr);
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       HandlesComponentUpdaterTeardownBeforeDelegateDestruction) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);

  auto cus = std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  EXPECT_CALL(*cus, AddObserver(_)).Times(1);
  // ComponentUpdateService is torn down before `delegate` is destroyed, so
  // `~ManifestAssetManagerDelegateImpl()` must not dereference a dangling
  // pointer or call `RemoveObserver`.
  EXPECT_CALL(*cus, RemoveObserver(_)).Times(0);
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));

  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());
  base::test::TestFuture<void> registration_future;
  EXPECT_CALL(asset_manager, InstallerRegistered(kValidPublicKeyHex, "1.0.0.0"))
      .WillOnce([&]() { registration_future.SetValue(); });
  delegate->RegisterOnDemandComponent(kValidPublicKeyHex, "1.0.0.0",
                                      "gemma4_component");
  ASSERT_TRUE(registration_future.Wait());

  // Tear down ComponentUpdateService while the delegate is still alive.
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(nullptr);
  delegate.reset();
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       UninstallDetachesObserverWhenLastComponentUninstalled) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);

  auto cus = std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  ServiceObserver* registered_observer = nullptr;
  EXPECT_CALL(*cus, AddObserver(_)).WillOnce([&](ServiceObserver* observer) {
    registered_observer = observer;
  });
  EXPECT_CALL(*cus, RemoveObserver(_)).WillOnce([&](ServiceObserver* observer) {
    EXPECT_EQ(observer, registered_observer);
    registered_observer = nullptr;
  });
  const std::string kManifestModelCrxId =
      *optimization_guide::GetCrxIdFromPublicKeyHex(kValidPublicKeyHex);
  EXPECT_CALL(*cus, UnregisterComponent(kManifestModelCrxId))
      .WillOnce(Return(true));
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));

  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());
  base::test::TestFuture<void> registration_future;
  EXPECT_CALL(asset_manager, InstallerRegistered(kValidPublicKeyHex, "1.0.0.0"))
      .WillOnce([&]() { registration_future.SetValue(); });
  delegate->RegisterOnDemandComponent(kValidPublicKeyHex, "1.0.0.0",
                                      "gemma4_component");
  ASSERT_TRUE(registration_future.Wait());
  ASSERT_NE(registered_observer, nullptr);

  delegate->Uninstall(kValidPublicKeyHex);
  EXPECT_EQ(registered_observer, nullptr);
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       NotifiesAssetReadyBeforeInstallerRegisteredWhenAlreadyOnDisk) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);
  base::FilePath install_dir;
  ASSERT_TRUE(base::PathService::Get(DIR_COMPONENT_USER, &install_dir));

  base::FilePath version_dir =
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kValidPublicKeyHex)
          .AppendASCII("1.0.0.0");
  ASSERT_TRUE(base::CreateDirectory(version_dir));
  ASSERT_TRUE(base::WriteFile(version_dir.AppendASCII("manifest.json"),
                              R"({"version":"1.0.0.0"})"));

  auto cus = std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  EXPECT_CALL(*cus, RegisterComponent(_)).WillOnce(Return(true));
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));

  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());

  base::test::TestFuture<void> registered;
  {
    testing::InSequence seq;
    EXPECT_CALL(asset_manager,
                OnAssetReady(kValidPublicKeyHex, base::Version("1.0.0.0"),
                             version_dir));
    EXPECT_CALL(asset_manager,
                InstallerRegistered(kValidPublicKeyHex, "1.0.0.0"))
        .WillOnce([&] { registered.SetValue(); });
  }
  delegate->RegisterOnDemandComponent(kValidPublicKeyHex, "1.0.0.0",
                                      "gemma4_component");
  ASSERT_TRUE(registered.Wait());
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       NotifiesOlderVersionAssetReadyBeforeInstallerRegistered) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);
  base::FilePath install_dir;
  ASSERT_TRUE(base::PathService::Get(DIR_COMPONENT_USER, &install_dir));

  base::FilePath version_dir =
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kValidPublicKeyHex)
          .AppendASCII("1.0.0.0");
  ASSERT_TRUE(base::CreateDirectory(version_dir));
  ASSERT_TRUE(base::WriteFile(version_dir.AppendASCII("manifest.json"),
                              R"({"version":"1.0.0.0"})"));

  auto cus = std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  EXPECT_CALL(*cus, RegisterComponent(_)).WillOnce(Return(true));
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));

  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());

  base::test::TestFuture<void> registered;
  {
    testing::InSequence seq;
    EXPECT_CALL(asset_manager,
                OnAssetReady(kValidPublicKeyHex, base::Version("1.0.0.0"),
                             version_dir));
    EXPECT_CALL(asset_manager,
                InstallerRegistered(kValidPublicKeyHex, "2.0.0.0"))
        .WillOnce([&] { registered.SetValue(); });
  }
  delegate->RegisterOnDemandComponent(kValidPublicKeyHex, "2.0.0.0",
                                      "gemma4_component");
  ASSERT_TRUE(registered.Wait());
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       SkipsAssetReadyWhenRegisterComponentFails) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);
  base::FilePath install_dir;
  ASSERT_TRUE(base::PathService::Get(DIR_COMPONENT_USER, &install_dir));

  base::FilePath version_dir =
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kValidPublicKeyHex)
          .AppendASCII("1.0.0.0");
  ASSERT_TRUE(base::CreateDirectory(version_dir));
  ASSERT_TRUE(base::WriteFile(version_dir.AppendASCII("manifest.json"),
                              R"({"version":"1.0.0.0"})"));

  auto cus = std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  EXPECT_CALL(*cus, RegisterComponent(_)).WillOnce(Return(false));
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));

  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());

  base::test::TestFuture<void> registered;
  EXPECT_CALL(asset_manager, InstallerRegistered(kValidPublicKeyHex, "1.0.0.0"))
      .WillOnce([&] { registered.SetValue(); });
  delegate->RegisterOnDemandComponent(kValidPublicKeyHex, "1.0.0.0",
                                      "gemma4_component");
  ASSERT_TRUE(registered.Wait());
}

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       RecordsComponentDirectoryDeletionHistograms) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);
  base::FilePath install_dir;
  ASSERT_TRUE(base::PathService::Get(DIR_COMPONENT_USER, &install_dir));

  base::FilePath component_dir =
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kValidPublicKeyHex);
  for (const char* version : {"1.0.0.0", "2.0.0.0"}) {
    base::FilePath dir = component_dir.AppendASCII(version);
    ASSERT_TRUE(base::CreateDirectory(dir));
    ASSERT_TRUE(
        base::WriteFile(dir.AppendASCII("manifest.json"),
                        base::StrCat({R"({"version":")", version, R"("})"})));
  }

  auto cus = std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  EXPECT_CALL(*cus, RegisterComponent(_)).WillOnce(Return(true));
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));

  testing::NiceMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> registered;
  EXPECT_CALL(asset_manager, InstallerRegistered(kValidPublicKeyHex, _))
      .WillOnce([&] { registered.SetValue(); });
  delegate->RegisterOnDemandComponent(kValidPublicKeyHex, "2.0.0.0",
                                      "gemma4_component");
  ASSERT_TRUE(registered.Wait());

  base::test::TestFuture<void> uninstalled;
  EXPECT_CALL(asset_manager,
              OnAssetUninstalled(kValidPublicKeyHex, /*files_remaining=*/false))
      .WillOnce([&] { uninstalled.SetValue(); });
  delegate->Uninstall(kValidPublicKeyHex);
  ASSERT_TRUE(uninstalled.Wait());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.ComponentDirectoryDeleteResult."
      "DeleteUnselected",
      -base::File::FILE_OK, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.ComponentDirectoryDeleteResult."
      "Uninstall",
      -base::File::FILE_OK, 1);
}

#if BUILDFLAG(IS_POSIX)
TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       RecordsComponentDirectoryDeletionFailureHistograms) {
  if (geteuid() == 0) {
    GTEST_SKIP();
  }

  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);
  base::FilePath install_dir;
  ASSERT_TRUE(base::PathService::Get(DIR_COMPONENT_USER, &install_dir));

  base::FilePath component_dir =
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kValidPublicKeyHex);
  base::FilePath locked_dir = component_dir.AppendASCII("1.0.0.0");
  base::FilePath v2_dir = component_dir.AppendASCII("2.0.0.0");
  ASSERT_TRUE(base::CreateDirectory(locked_dir));
  ASSERT_TRUE(base::WriteFile(locked_dir.AppendASCII("weights.bin"), "data"));
  ASSERT_TRUE(base::CreateDirectory(v2_dir));
  ASSERT_TRUE(base::WriteFile(v2_dir.AppendASCII("manifest.json"),
                              R"({"version":"2.0.0.0"})"));
  ASSERT_TRUE(base::SetPosixFilePermissions(locked_dir, 0555));
  base::ScopedClosureRunner restore_permissions(base::BindOnce(
      [](base::FilePath dir) { base::SetPosixFilePermissions(dir, 0755); },
      locked_dir));

  auto cus = std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  EXPECT_CALL(*cus, RegisterComponent(_)).WillOnce(Return(true));
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));

  testing::NiceMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> registered;
  EXPECT_CALL(asset_manager, InstallerRegistered(kValidPublicKeyHex, _))
      .WillOnce([&] { registered.SetValue(); });
  delegate->RegisterOnDemandComponent(kValidPublicKeyHex, "2.0.0.0",
                                      "gemma4_component");
  ASSERT_TRUE(registered.Wait());

  ASSERT_TRUE(base::DeletePathRecursively(v2_dir));
  base::test::TestFuture<void> uninstalled;
  EXPECT_CALL(asset_manager,
              OnAssetUninstalled(kValidPublicKeyHex, /*files_remaining=*/true))
      .WillOnce([&] { uninstalled.SetValue(); });
  delegate->Uninstall(kValidPublicKeyHex);
  ASSERT_TRUE(uninstalled.Wait());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.ComponentDirectoryDeleteResult."
      "DeleteUnselected",
      -base::File::FILE_ERROR_ACCESS_DENIED, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.ComponentDirectoryDeleteResult."
      "Uninstall",
      -base::File::FILE_ERROR_ACCESS_DENIED, 1);
}
#endif  // BUILDFLAG(IS_POSIX)

void WriteManifestComponent(const base::FilePath& dir,
                            std::string_view version,
                            std::string_view manifest) {
  ASSERT_TRUE(base::CreateDirectory(dir));
  ASSERT_TRUE(
      base::WriteFile(dir.AppendASCII("manifest.json"),
                      base::StrCat({R"({"version":")", version, R"("})"})));
  ASSERT_TRUE(base::WriteFile(dir.Append(optimization_guide::kManifestFileName),
                              manifest));
}

update_client::CrxInstaller::Result InstallManifest(
    const ComponentRegistration& registration,
    std::string_view version,
    std::string_view manifest) {
  base::ScopedTempDir unpack_dir;
  EXPECT_TRUE(unpack_dir.CreateUniqueTempDir());
  WriteManifestComponent(unpack_dir.GetPath(), version, manifest);
  base::test::TestFuture<const update_client::CrxInstaller::Result&> result;
  registration.installer->Install(unpack_dir.Take(), /*public_key=*/"",
                                  /*install_params=*/nullptr, base::DoNothing(),
                                  result.GetCallback());
  return result.Get();
}

class ManifestInstallerTest
    : public OptimizationGuideOnDeviceModelInstallerTest {
 protected:
  void SetUp() override {
    auto cus =
        std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
    ON_CALL(*cus, GetOnDemandUpdater())
        .WillByDefault(ReturnRef(on_demand_updater_));
    EXPECT_CALL(*cus, RegisterComponent(_))
        .WillOnce([this](const ComponentRegistration& component) {
          registration_ = component;
          return true;
        });
    EXPECT_CALL(on_demand_updater_,
                OnDemandUpdate(_, OnDemandUpdater::Priority::FOREGROUND, _))
        .WillOnce([this](const std::string&, OnDemandUpdater::Priority,
                         Callback callback) {
          on_demand_callback_.SetValue(std::move(callback));
        });
    TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(cus));
  }

  base::FilePath ManifestBaseDir() const {
    return base::PathService::CheckedGet(DIR_COMPONENT_USER)
        .AppendASCII("OptimizationGuideModelsManifest");
  }

  base::ScopedPathOverride user_override_{DIR_COMPONENT_USER};
  base::ScopedPathOverride preinstalled_override_{DIR_COMPONENT_PREINSTALLED};
  MockOnDemandUpdater on_demand_updater_;
  std::optional<ComponentRegistration> registration_;
  base::test::TestFuture<Callback> on_demand_callback_;
};

class ManifestAssetManagerDelegateManifestReadyTest
    : public ManifestInstallerTest,
      public testing::WithParamInterface<bool> {};

// Verifies initial foreground install failure notifies `std::nullopt` only
// when no manifest is already installed, replays that result to late
// subscribers, and recovers if a manifest is installed later.
TEST_P(ManifestAssetManagerDelegateManifestReadyTest,
       NotifiesAfterInitialInstallFailure) {
  const bool has_preinstalled_manifest = GetParam();
  std::optional<base::FilePath> expected_dir;
  if (has_preinstalled_manifest) {
    expected_dir = ManifestBaseDir().AppendASCII("1.2.3.4");
    ASSERT_NO_FATAL_FAILURE(
        WriteManifestComponent(*expected_dir, "1.2.3.4", ""));
  }

  std::unique_ptr<optimization_guide::ManifestAssetManagerDelegate> delegate =
      CreateManifestAssetManagerDelegate();
  base::test::TestFuture<std::optional<base::FilePath>> ready;
  base::CallbackListSubscription ready_sub =
      delegate->ListenForManifestReady(ready.GetRepeatingCallback());

  // Fail the initial foreground install and verify notification and replay.
  Callback initial_install_done = on_demand_callback_.Take();
  EXPECT_EQ(ready.IsReady(), has_preinstalled_manifest);
  std::move(initial_install_done).Run(update_client::Error::UPDATE_DISABLED);
  EXPECT_EQ(ready.Take(), expected_dir);

  base::test::TestFuture<std::optional<base::FilePath>> late_ready;
  base::CallbackListSubscription late_sub =
      delegate->ListenForManifestReady(late_ready.GetRepeatingCallback());
  EXPECT_EQ(late_ready.Take(), expected_dir);

  if (!has_preinstalled_manifest) {
    // A later manifest install recovers existing, late, and new subscribers.
    ASSERT_TRUE(registration_);
    EXPECT_EQ(InstallManifest(*registration_, "2.0.0.0", "").result.category,
              update_client::ErrorCategory::kNone);
    const base::FilePath recovered_dir =
        ManifestBaseDir().AppendASCII("2.0.0.0");
    EXPECT_EQ(ready.Take(), recovered_dir);
    EXPECT_EQ(late_ready.Take(), recovered_dir);

    late_sub =
        delegate->ListenForManifestReady(late_ready.GetRepeatingCallback());
    EXPECT_EQ(late_ready.Take(), recovered_dir);
  }
}

INSTANTIATE_TEST_SUITE_P(,
                         ManifestAssetManagerDelegateManifestReadyTest,
                         testing::Bool());
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       UninstallReportsNoFilesRemainingAfterCleanRemoval) {
  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);
  base::FilePath install_dir;
  ASSERT_TRUE(base::PathService::Get(DIR_COMPONENT_USER, &install_dir));

  base::FilePath component_dir =
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kValidPublicKeyHex);
  base::FilePath version_dir = component_dir.AppendASCII("1.0.0.0");
  ASSERT_TRUE(base::CreateDirectory(version_dir));
  ASSERT_TRUE(base::WriteFile(version_dir.AppendASCII("weights.bin"), "data"));
  // Non-versioned metadata files left in the component base directory should
  // not be reported as remaining model files.
  ASSERT_TRUE(base::WriteFile(component_dir.AppendASCII(".DS_Store"), "meta"));

  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());

  base::test::TestFuture<bool> uninstalled;
  EXPECT_CALL(asset_manager, OnAssetUninstalled(kValidPublicKeyHex, _))
      .WillOnce([&](const std::string&, bool files_remaining) {
        uninstalled.SetValue(files_remaining);
      });
  delegate->Uninstall(kValidPublicKeyHex);

  EXPECT_FALSE(uninstalled.Get());
  EXPECT_FALSE(base::DirectoryExists(version_dir));
}

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
TEST_F(OptimizationGuideOnDeviceModelInstallerTest,
       UninstallReportsFilesRemainingWhenVersionDirCannotBeDeleted) {
#if BUILDFLAG(IS_POSIX)
  if (geteuid() == 0) {
    GTEST_SKIP();
  }
#endif

  base::ScopedPathOverride path_override(DIR_COMPONENT_USER);
  base::FilePath install_dir;
  ASSERT_TRUE(base::PathService::Get(DIR_COMPONENT_USER, &install_dir));

  base::FilePath version_dir =
      install_dir.Append(FILE_PATH_LITERAL("OptGuideManifestModel"))
          .AppendASCII(kValidPublicKeyHex)
          .AppendASCII("1.0.0.0");
  ASSERT_TRUE(base::CreateDirectory(version_dir));
  base::FilePath weights_path = version_dir.AppendASCII("weights.bin");
  ASSERT_TRUE(base::WriteFile(weights_path, "data"));

#if BUILDFLAG(IS_POSIX)
  ASSERT_TRUE(base::SetPosixFilePermissions(version_dir, 0555));
  base::ScopedClosureRunner restore_permissions(base::BindOnce(
      [](base::FilePath dir) { base::SetPosixFilePermissions(dir, 0755); },
      version_dir));
#elif BUILDFLAG(IS_WIN)
  base::File locked_file(weights_path,
                         base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(locked_file.IsValid());
#endif

  testing::StrictMock<MockAssetManager> asset_manager;
  auto delegate = CreateManifestAssetManagerDelegate();
  delegate->SetAssetManager(asset_manager.GetWeakPtr());

  base::test::TestFuture<bool> uninstalled;
  EXPECT_CALL(asset_manager, OnAssetUninstalled(kValidPublicKeyHex, _))
      .WillOnce([&](const std::string&, bool files_remaining) {
        uninstalled.SetValue(files_remaining);
      });
  delegate->Uninstall(kValidPublicKeyHex);

  EXPECT_TRUE(uninstalled.Get());
  EXPECT_TRUE(base::DirectoryExists(version_dir));
}
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

class ManifestProviderInstallationTest : public testing::TestWithParam<bool> {};

TEST_P(ManifestProviderInstallationTest, VerifiesRequiredConfigFile) {
  content::BrowserTaskEnvironment task_environment;
  base::ScopedPathOverride user_path_override(DIR_COMPONENT_USER);
  base::ScopedPathOverride preinstalled_path_override(
      DIR_COMPONENT_PREINSTALLED);
  base::FilePath root;
  ASSERT_TRUE(base::PathService::Get(DIR_COMPONENT_USER, &root));
  const base::FilePath install_dir =
      root.AppendASCII("OptimizationGuideModelsManifest")
          .AppendASCII("1.2.3.4");
  ASSERT_TRUE(base::CreateDirectory(install_dir));
  ASSERT_TRUE(base::WriteFile(install_dir.AppendASCII("manifest.json"),
                              R"({"version":"1.2.3.4"})"));

  const base::FilePath required_file(
      FILE_PATH_LITERAL("android_summarizer_solution_config.binarypb"));
  const bool has_required_file = GetParam();
  if (has_required_file) {
    ASSERT_TRUE(base::WriteFile(install_dir.Append(required_file), "config"));
  }

  auto service =
      std::make_unique<testing::NiceMock<MockComponentUpdateService>>();
  base::test::TestFuture<void> registered;
  std::optional<base::Version> registered_version;
  const bool allow_metered = true;
  EXPECT_CALL(*service, RegisterComponent(testing::_))
      .WillOnce([&](const ComponentRegistration& component) {
        registered_version = component.version;
        EXPECT_EQ(component.allow_updates_on_metered_connection, allow_metered);
        registered.SetValue();
        return true;
      });
  TestingBrowserProcess::GetGlobal()->SetComponentUpdater(std::move(service));
  base::ScopedClosureRunner reset_service(base::BindOnce([] {
    TestingBrowserProcess::GetGlobal()->SetComponentUpdater(nullptr);
  }));
  auto provider = CreateManifestProvider(required_file, allow_metered);
  base::test::TestFuture<std::optional<base::FilePath>> ready;
  base::CallbackListSubscription subscription =
      provider->ListenForManifestReady(ready.GetRepeatingCallback());

  ASSERT_TRUE(registered.Wait());
  ASSERT_TRUE(registered_version);
  if (has_required_file) {
    EXPECT_EQ(*registered_version, base::Version("1.2.3.4"));
    EXPECT_EQ(ready.Get(), install_dir);
  } else {
    EXPECT_EQ(*registered_version, base::Version("0.0.0.0"));
    EXPECT_EQ(ready.Get(), std::nullopt);
  }
}

INSTANTIATE_TEST_SUITE_P(, ManifestProviderInstallationTest, testing::Bool());

}  // namespace
}  // namespace component_updater
