// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/json/values_util.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/asset_ledger.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/disk_space_status.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_broker_state.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_monitor.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/fake_manifest_broker.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/manifest_component_directory.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/test_manifest_asset_manager_component_state.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/core/model_execution/test/mock_download_progress_observer.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/on_device_model/public/cpp/test_support/fake_service.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "services/preferences/public/cpp/dictionary_value_update.h"
#include "services/preferences/public/cpp/scoped_pref_update.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

using CheckAvailabilityFuture =
    base::test::TestFuture<mojom::ModelUnavailableInfoPtr>;

// Helper to build a manifest for testing.
// Each asset added to this manifest will be associated with
// DeviceCategory::kGpuHighTier and will have its own unique recipe chain
// (BaseModel -> Solution) to avoid identifier conflicts and ensure each use
// case points to a valid solution.
struct DummyAsset {
  std::string use_case;
  std::string asset_id;
  std::string public_key;
  std::string version = "1.0.0.0";

  TestManifestAssetManagerComponentState::InstallTarget ToInstallTarget()
      const {
    return TestManifestAssetManagerComponentState::InstallTarget(
        public_key, base::Version(version));
  }

  static DummyAsset For(std::string use_case) {
    std::string key = "dummy_key_" + use_case;
    key.resize(32, '0');
    return {
        .use_case = use_case,
        .asset_id = "asset_" + use_case,
        .public_key = base::HexEncode(base::as_byte_span(key)),
    };
  }

  DummyAsset WithVersion(std::string new_version) const {
    DummyAsset copy = *this;
    copy.version = std::move(new_version);
    return copy;
  }

  DummyAsset WithPublicKey(std::string new_public_key) const {
    DummyAsset copy = *this;
    copy.public_key = std::move(new_public_key);
    return copy;
  }

  DummyAsset WithAssetId(std::string new_asset_id) const {
    DummyAsset copy = *this;
    copy.asset_id = std::move(new_asset_id);
    return copy;
  }
};

class DummyManifest {
 public:
  DummyManifest() = default;

  DummyManifest& Add(DummyAsset asset) {
    assets_.push_back(std::move(asset));
    return *this;
  }

  DummyManifest& AddAdaptation(DummyAsset adaptation_asset,
                               std::string base_asset_id) {
    adaptations_.emplace_back(std::move(adaptation_asset),
                              std::move(base_asset_id));
    return *this;
  }

  std::unique_ptr<ManifestComponentDirectory> BuildAsset() const {
    ManifestBuilder builder;
    for (const auto& asset : assets_) {
      builder.Add(asset.asset_id,
                  OnDemandComponent(asset.public_key, asset.version));
      builder.Add(asset.asset_id + "_base_model",
                  BaseModelRecipe(
                      FileReference(asset.asset_id, "weights.bin"),
                      BaseModelRecipeArgs(
                          proto::BaseModelRecipe::BACKEND_TYPE_CPU,
                          proto::BaseModelRecipe::PERFORMANCE_HINT_UNSPECIFIED,
                          {}, 100)));
      builder.Add(asset.asset_id + "_solution",
                  SolutionRecipe(asset.asset_id + "_base_model",
                                 FileReference("manifest", "config.pb")));
      builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, asset.use_case},
                  asset.asset_id + "_solution");
    }
    for (const auto& [adaptation_asset, base_asset_id] : adaptations_) {
      builder.Add(adaptation_asset.asset_id,
                  OnDemandComponent(adaptation_asset.public_key,
                                    adaptation_asset.version));
      builder.Add(adaptation_asset.asset_id + "_adaptation",
                  AdaptationRecipe(
                      base_asset_id + "_base_model",
                      FileReference(adaptation_asset.asset_id, "weights.bin")));
      builder.Add(adaptation_asset.asset_id + "_solution",
                  SolutionRecipe(adaptation_asset.asset_id + "_adaptation",
                                 FileReference("manifest", "config.pb")));
      builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier,
                                adaptation_asset.use_case},
                  adaptation_asset.asset_id + "_solution");
    }

    proto::Manifest manifest = builder.Build();
    auto component =
        std::make_unique<ManifestComponentDirectory>(std::move(manifest));
    component->Add("config.pb", proto::SolutionConfig());
    return component;
  }

  const std::vector<DummyAsset>& assets() const { return assets_; }

 private:
  std::vector<DummyAsset> assets_;
  std::vector<std::pair<DummyAsset, std::string>> adaptations_;
};

class ManifestAssetManagerTest : public testing::Test {
 public:
  void SetUp() override {
    if (!features::IsOnDeviceExecutionEnabled()) {
      GTEST_SKIP() << "On-device execution is not enabled on this platform.";
    }
  }

  void UpdateManifest(const DummyManifest& manifest) {
    component_state_.UpdateManifest(manifest.BuildAsset());
  }

  void UpdateCorruptManifest() {
    std::unique_ptr<ManifestComponentDirectory> manifest_dir =
        DummyManifest().BuildAsset();
    ASSERT_TRUE(base::WriteFile(manifest_dir->path().Append(kManifestFileName),
                                "corrupt"));
    component_state_.UpdateManifest(std::move(manifest_dir));
  }

  OnDeviceModelEligibilityReason WaitForEligibility(
      mojom::OnDeviceFeature feature) {
    base::test::TestFuture<OnDeviceModelEligibilityReason> future;
    manifest_broker_state_->GetOnDeviceModelEligibilityAsync(
        feature, {}, future.GetCallback());
    return future.Get();
  }

  void MakeAssetInstallable(const DummyAsset& asset) {
    auto base_model_asset = std::make_unique<FakeBaseModelAsset>();
    base_model_asset->set_version(asset.version);
    component_state_.UpdateBaseModel(asset.public_key,
                                     std::move(base_model_asset));
  }

  void MakeAssetsInstallable(const DummyManifest& dummy_manifest) {
    // Ensure all manifest components are installable.
    for (const auto& asset : dummy_manifest.assets()) {
      MakeAssetInstallable(asset);
    }
    UpdateManifest(dummy_manifest);
  }

  void Startup(ManifestBrokerState::IsModelEnabledCallback is_model_enabled =
                   base::BindRepeating([](OnDeviceBaseModel,
                                          OnDeviceModelCategory) {
                     return true;
                   })) {
    manifest_broker_state_ = std::make_unique<ManifestBrokerState>(
        local_state_.local_state(), component_state_.CreateDelegate(),
        fake_launcher_.LaunchFn(), &component_state_.component_update_service(),
        std::move(is_model_enabled));
    model_broker_client_ = std::make_unique<ModelBrokerClient>(
        manifest_broker_state_->BindAndPassRemoteBroker(), nullptr);
    // Bind a subscriber to trigger initialization.
    model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kTest);
  }

  void SimulateShutdown() {
    model_broker_client_.reset();
    manifest_broker_state_.reset();
    component_state_.SimulateRestart();
  }

  base::WeakPtr<ModelClient> WaitForClient(mojom::OnDeviceFeature feature) {
    base::test::TestFuture<base::WeakPtr<ModelClient>> future;
    model_broker_client_->GetSubscriber(feature).WaitForClient(
        future.GetCallback());
    return future.Get();
  }

  std::vector<mojom::BrokerAssetInfoPtr> GetBrokerAssets() {
    base::test::TestFuture<mojom::BrokerStateInfoPtr> future;
    manifest_broker_state_->GetStateInfo(future.GetCallback());
    return std::move(future.Take()->assets);
  }

  std::vector<OnDeviceModelControl::ModelInfo> GetModels(
      OnDeviceModelControl::ModelSet model_set =
          OnDeviceModelControl::ModelSet::kAll) {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    manifest_broker_state_->GetModels(model_set, future.GetCallback());
    return future.Take();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_{
      {features::kOptimizationGuideModelExecution},
      {features::kAIModelUnloadableProgress}};
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ModelBrokerPrefService local_state_;
  TestManifestAssetManagerComponentState component_state_;
  on_device_model::FakeOnDeviceServiceSettings fake_settings_;
  on_device_model::FakeServiceLauncher fake_launcher_{&fake_settings_};
  // ManifestBrokerState pieces:
  UsageTracker usage_tracker_{&local_state_.local_state()};
  std::unique_ptr<ManifestBrokerState> manifest_broker_state_;
  std::unique_ptr<ModelBrokerClient> model_broker_client_;
};

TEST_F(ManifestAssetManagerTest, DownloadProgressObserverReceivesUpdates) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  MockDownloadProgressObserver observer;
  model_broker_client_->AddModelDownloadProgressObserver(
      asset.use_case, observer.BindNewPipeAndPassRemote());
  task_environment_.RunUntilIdle();

  // Send the zero update.
  component_state_.UpdateDownloadProgress(asset.public_key, 0, 100);
  observer.ExpectReceivedNormalizedUpdate(0, 100);

  // Send an update for 50 downloaded bytes.
  task_environment_.FastForwardBy(base::Milliseconds(51));
  component_state_.UpdateDownloadProgress(asset.public_key, 50, 100);
  observer.ExpectReceivedNormalizedUpdate(50, 100);
}

TEST_F(ManifestAssetManagerTest,
       DownloadProgressObserverAppliesUnloadableProgressPercent) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kAIModelUnloadableProgress,
      {{"ai_model_unloadable_progress_percent", "10"}});

  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  MockDownloadProgressObserver observer;
  model_broker_client_->AddModelDownloadProgressObserver(
      asset.use_case, observer.BindNewPipeAndPassRemote());
  task_environment_.RunUntilIdle();  // nocheck

  // 900 actual component bytes with 10% holdback = 1000 total virtual bytes.
  // Send the zero update.
  component_state_.UpdateDownloadProgress(asset.public_key, 0, 900);
  observer.ExpectReceivedNormalizedUpdate(0, 1000);

  // Send an update for 450 downloaded bytes (45% of virtual total).
  task_environment_.FastForwardBy(base::Milliseconds(51));
  component_state_.UpdateDownloadProgress(asset.public_key, 450, 900);
  observer.ExpectReceivedNormalizedUpdate(450, 1000);

  // Send an update for 900 downloaded bytes (all actual bytes downloaded =
  // 90%).
  task_environment_.FastForwardBy(base::Milliseconds(51));
  component_state_.UpdateDownloadProgress(asset.public_key, 900, 900);
  observer.ExpectReceivedNormalizedUpdate(900, 1000);
}

TEST_F(ManifestAssetManagerTest, DownloadProgressObserverIsUseCaseSpecific) {
  DummyAsset compose_asset = DummyAsset::For("compose");
  DummyAsset test_asset = DummyAsset::For("test");
  usage_tracker_.RaisePriority(compose_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(test_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(compose_asset).Add(test_asset));
  Startup();
  EXPECT_TRUE(
      component_state_.WaitForRegistration(compose_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(test_asset.ToInstallTarget()));

  MockDownloadProgressObserver compose_observer;
  model_broker_client_->AddModelDownloadProgressObserver(
      compose_asset.use_case, compose_observer.BindNewPipeAndPassRemote());

  MockDownloadProgressObserver test_observer;
  model_broker_client_->AddModelDownloadProgressObserver(
      test_asset.use_case, test_observer.BindNewPipeAndPassRemote());
  task_environment_.RunUntilIdle();

  // Send the zero update for compose component.
  test_observer.ExpectNoUpdate();
  component_state_.UpdateDownloadProgress(compose_asset.public_key, 0, 100);
  compose_observer.ExpectReceivedNormalizedUpdate(0, 100);

  // Send an update for compose component.
  task_environment_.FastForwardBy(base::Milliseconds(51));
  test_observer.ExpectNoUpdate();
  component_state_.UpdateDownloadProgress(compose_asset.public_key, 50, 100);
  compose_observer.ExpectReceivedNormalizedUpdate(50, 100);
}

TEST_F(ManifestAssetManagerTest,
       DownloadProgressObserverUpdatesWhenManifestChangesUseCaseAsset) {
  DummyAsset asset_v1 = DummyAsset::For("compose");
  DummyAsset asset_v2 = DummyAsset::For("compose")
                            .WithAssetId("asset_compose_v2")
                            .WithPublicKey(DummyAsset::For("v2").public_key);
  usage_tracker_.RaisePriority(asset_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v1.ToInstallTarget()));

  MockDownloadProgressObserver observer_v1;
  model_broker_client_->AddModelDownloadProgressObserver(
      asset_v1.use_case, observer_v1.BindNewPipeAndPassRemote());
  EXPECT_TRUE(component_state_.WaitForDownloadObserver());

  component_state_.UpdateDownloadProgress(asset_v1.public_key, 0, 100);
  observer_v1.ExpectReceivedNormalizedUpdate(0, 100);

  // Update the manifest so that "compose" now requires asset_v2 with a new
  // public key.
  UpdateManifest(DummyManifest().Add(asset_v2));
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v2.ToInstallTarget()));

  MockDownloadProgressObserver observer_v2;
  model_broker_client_->AddModelDownloadProgressObserver(
      asset_v2.use_case, observer_v2.BindNewPipeAndPassRemote());
  EXPECT_TRUE(component_state_.WaitForDownloadObserver());

  component_state_.UpdateDownloadProgress(asset_v2.public_key, 0, 200);
  observer_v2.ExpectReceivedNormalizedUpdate(0, 200);

  task_environment_.FastForwardBy(base::Milliseconds(51));
  component_state_.UpdateDownloadProgress(asset_v2.public_key, 100, 200);
  observer_v2.ExpectReceivedNormalizedUpdate(100, 200);
}

TEST_F(ManifestAssetManagerTest, AddAssetDownloadObserverReceivesUpdates) {
  DummyAsset asset = DummyAsset::For("compose");
  DummyAsset invalid_key_asset =
      DummyAsset::For("test").WithPublicKey("not_valid_hex!");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset).Add(invalid_key_asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Unknown or non-hex public key assets are safely ignored.
  MockDownloadProgressObserver ignored_observer;
  manifest_broker_state_->AddAssetDownloadObserver(
      "unknown_asset", ignored_observer.BindNewPipeAndPassRemote());
  MockDownloadProgressObserver invalid_key_observer;
  manifest_broker_state_->AddAssetDownloadObserver(
      invalid_key_asset.asset_id,
      invalid_key_observer.BindNewPipeAndPassRemote());

  MockDownloadProgressObserver observer;
  manifest_broker_state_->AddAssetDownloadObserver(
      asset.asset_id, observer.BindNewPipeAndPassRemote());
  EXPECT_TRUE(component_state_.WaitForDownloadObserver());

  ignored_observer.ExpectNoUpdate();
  invalid_key_observer.ExpectNoUpdate();
  component_state_.UpdateDownloadProgress(asset.public_key, 25, 100);
  observer.ExpectReceivedUpdate(25, 100);
}

TEST_F(ManifestAssetManagerTest, RegistersComponentsForActiveUseCases) {
  DummyAsset compose_asset = DummyAsset::For("compose");
  DummyAsset test_asset = DummyAsset::For("test");
  UpdateManifest(DummyManifest().Add(compose_asset).Add(test_asset));
  Startup();
  manifest_broker_state_->SetUseCaseRequested(compose_asset.use_case, true);
  EXPECT_TRUE(
      component_state_.WaitForRegistration(compose_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WasOnDemandUpdateRequested(compose_asset.public_key));
  EXPECT_FALSE(component_state_.IsRegistered(test_asset.public_key));
  EXPECT_FALSE(
      component_state_.WasOnDemandUpdateRequested(test_asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       BackgroundPriorityDoesNotRequestOnDemandUpdate) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kBestEffort);

  UpdateManifest(DummyManifest().Add(asset));
  Startup();

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));

  // Upgrading to foreground requests on-demand update.
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  EXPECT_TRUE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
}

TEST_F(ManifestAssetManagerTest, DynamicEnterprisePolicyChange) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Disable enterprise policy.
  local_state_.local_state().SetInteger(
      model_execution::prefs::localstate::
          kGenAILocalFoundationalModelEnterprisePolicySettings,
      std::to_underlying(
          model_execution::prefs::
              GenAILocalFoundationalModelEnterprisePolicySettings::
                  kDisallowed));
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));

  // Enabling the policy should trigger registration.
  local_state_.local_state().SetInteger(
      model_execution::prefs::localstate::
          kGenAILocalFoundationalModelEnterprisePolicySettings,
      std::to_underlying(
          model_execution::prefs::
              GenAILocalFoundationalModelEnterprisePolicySettings::kAllowed));
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, DynamicOnDeviceAISettingsChange) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Disable user setting.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));

  // Enable user setting.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled, true);
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, AlreadyInstalledFlow) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));

  // First startup to install the asset.
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  SimulateShutdown();

  // Second startup. Now it is already installed.
  base::HistogramTester histogram_tester;
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Because it was already installed, it shouldn't request an on-demand update.
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelInstalledAtRegistrationTime.Unknown",
      true, 1);
}

TEST_F(ManifestAssetManagerTest, NotYetInstalledFlow) {
  base::HistogramTester histogram_tester;
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelInstalledAtRegistrationTime.Unknown",
      false, 1);
}

TEST_F(ManifestAssetManagerTest, SimulatesAssetReady) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);

  CheckAvailabilityFuture future;
  model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kCompose, {},
                                          future.GetCallback());
  EXPECT_EQ(future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingAssets, std::nullopt));

  base::HistogramTester histogram_tester;
  MakeAssetInstallable(asset);

  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.InstalledModel",
      static_cast<int>(
          OnDeviceBaseModel::kUnknown) /*OnDeviceBaseModel::kUnknown*/,
      1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.NewModelInstalled",
      static_cast<int>(
          OnDeviceBaseModel::kUnknown) /*OnDeviceBaseModel::kUnknown*/,
      1);
}

TEST_F(ManifestAssetManagerTest, DoesNotLogNewInstallExistingComponent) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));

  {
    base::HistogramTester histogram_tester;
    Startup();
    EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.OnDeviceModel.NewModelInstalled",
        static_cast<int>(
            OnDeviceBaseModel::kUnknown) /*OnDeviceBaseModel::kUnknown*/,
        1);
    SimulateShutdown();
  }

  {
    base::HistogramTester histogram_tester;
    UpdateManifest(DummyManifest().Add(asset));
    Startup();
    EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.OnDeviceModel.NewModelInstalled",
        static_cast<int>(
            OnDeviceBaseModel::kUnknown) /*OnDeviceBaseModel::kUnknown*/,
        0);
  }
}

TEST_F(ManifestAssetManagerTest, ResumesInstallationOnStartup) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  SimulateShutdown();

  // Restart manager. It should immediately load from the pref-based ledger
  // and trigger registration again.
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, ObsoleteVersionOnStartup) {
  DummyAsset asset_v1 = DummyAsset::For("compose").WithVersion("1.0.0.0");
  DummyAsset asset_v2 = DummyAsset::For("compose").WithVersion("2.0.0.0");
  usage_tracker_.RaisePriority(asset_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v1.ToInstallTarget()));
  SimulateShutdown();

  UpdateManifest(DummyManifest().Add(asset_v2));
  Startup();
  // Wait for the delayed uninstall task.
  task_environment_.FastForwardBy(base::Seconds(2));

  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v2.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, ChangedPublicKeyOnStartup) {
  DummyAsset test_v1 = DummyAsset::For("test").WithPublicKey("key1");
  DummyAsset test_v2 = DummyAsset::For("test").WithPublicKey("key2");
  usage_tracker_.RaisePriority(test_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(test_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(test_v1.ToInstallTarget()));
  SimulateShutdown();

  UpdateManifest(DummyManifest().Add(test_v2));
  Startup();
  // Wait for the delayed uninstall task.
  task_environment_.FastForwardBy(base::Seconds(2));

  EXPECT_TRUE(component_state_.WaitForUninstall(test_v1.public_key));
  EXPECT_TRUE(component_state_.WaitForRegistration(test_v2.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, ChangedAssetIdOnStartup) {
  DummyAsset asset_v1 = DummyAsset::For("prompt_api").WithAssetId("asset1");
  DummyAsset asset_v2 = DummyAsset::For("prompt_api").WithAssetId("asset2");
  // These assets have the same public key and version.
  ASSERT_EQ(asset_v1.public_key, asset_v2.public_key);
  usage_tracker_.RaisePriority(asset_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v1.ToInstallTarget()));
  SimulateShutdown();

  UpdateManifest(DummyManifest().Add(asset_v2));
  Startup();
  // Wait for the delayed uninstall task.
  task_environment_.FastForwardBy(base::Seconds(2));

  // Since the public key and version are the same, it should not trigger an
  // uninstall, and we should just consider it already installed.
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v2.ToInstallTarget()));
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset_v1.public_key));
}

TEST_F(ManifestAssetManagerTest, ReRegistersWhenTargetVersionUpdated) {
  DummyAsset asset_v1 = DummyAsset::For("compose").WithVersion("1.0.0.0");
  DummyAsset asset_v2 = DummyAsset::For("compose").WithVersion("2.0.0.0");
  usage_tracker_.RaisePriority(asset_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v1.ToInstallTarget()));
  UpdateManifest(DummyManifest().Add(asset_v2));
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v2.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest,
       ReRegistersWhenVersionUpdatedWhileRegistering) {
  DummyAsset asset_v1 = DummyAsset::For("compose").WithVersion("1.0.0.0");
  DummyAsset asset_v2 = DummyAsset::For("compose").WithVersion("2.0.0.0");
  usage_tracker_.RaisePriority(asset_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  component_state_.SetDeferRegistrationCallbacks(true);
  UpdateManifest(DummyManifest().Add(asset_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v1.ToInstallTarget()));
  // Update manifest with new version while the first registration is pending.
  UpdateManifest(DummyManifest().Add(asset_v2));

  // Complete the deferred callback for version 1.0.
  component_state_.RunPendingRegistrations();

  // Register again for the new version.
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v2.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, KeepInstalledWhenAssetRenamed) {
  DummyAsset asset_v1 = DummyAsset::For("compose").WithAssetId("asset_1");
  DummyAsset asset_v2 = DummyAsset::For("compose").WithAssetId("asset_2");
  usage_tracker_.RaisePriority(asset_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v1.ToInstallTarget()));
  UpdateManifest(DummyManifest().Add(asset_v2));
  // When only the asset id is changed, we should consider it already installed.
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v2.ToInstallTarget()));
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset_v1.public_key));
}

TEST_F(ManifestAssetManagerTest, UninstallsWhenPublicKeyChanged) {
  DummyAsset asset_v1 = DummyAsset::For("compose").WithPublicKey("key1");
  DummyAsset asset_v2 = DummyAsset::For("compose").WithPublicKey("key2");
  usage_tracker_.RaisePriority(asset_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  base::HistogramTester histogram_tester;
  MakeAssetsInstallable(DummyManifest().Add(asset_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v1.ToInstallTarget()));
  UpdateManifest(DummyManifest().Add(asset_v2));
  EXPECT_TRUE(component_state_.WaitForUninstall(asset_v1.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kObsolete, 1);
}

TEST_F(ManifestAssetManagerTest, UninstallsWhenRunningOutOfDiskSpace) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  SimulateShutdown();
  base::HistogramTester histogram_tester;
  // 5gb is the default in `IsFreeDiskSpaceTooLowForOnDeviceModelInstall`.
  component_state_.SetFreeDiskSpace(base::GiB(5) - base::ByteSizeDelta(1));
  task_environment_.FastForwardBy(base::Seconds(11));
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kInsufficientDisk, 1);
}

TEST_F(ManifestAssetManagerTest, LowDiskEvictionDoesNotRedownloadInSameSession) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  SimulateShutdown();

  base::HistogramTester histogram_tester;
  // 5 GiB is the default in `IsFreeDiskSpaceTooLowForOnDeviceModelInstall`.
  component_state_.SetFreeDiskSpace(base::GiB(5) - base::ByteSizeDelta(1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));

  // Even if free disk space recovers and `DiskSpaceStatus` refreshes later in
  // the same session, `ManifestMonitor` keeps gating on the startup reading
  // so models evicted for low disk space are not redownloaded in-session.
  component_state_.SetFreeDiskSpace(base::GiB(25));
  task_environment_.FastForwardBy(kDiskSpaceFreshnessThreshold +
                                  base::Seconds(1));
  const int disk_checks_before = component_state_.free_disk_space_call_count();
  EXPECT_EQ(WaitForEligibility(mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled);
  EXPECT_GT(component_state_.free_disk_space_call_count(), disk_checks_before);

  UpdateManifest(DummyManifest().Add(asset));
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));
  EXPECT_EQ(WaitForEligibility(mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestLoadOutcome", 0);
}

TEST_F(ManifestAssetManagerTest, StartupDiskSpaceErrorDoesNotEvictOrHangInit) {
  DummyAsset installed_asset = DummyAsset::For("compose");
  DummyAsset unrequested_asset =
      DummyAsset::For("test").WithPublicKey("test_key");
  usage_tracker_.RaisePriority(installed_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(
      DummyManifest().Add(installed_asset).Add(unrequested_asset));
  Startup();
  EXPECT_TRUE(
      component_state_.WaitForRegistration(installed_asset.ToInstallTarget()));
  SimulateShutdown();

  // Simulate `GetFreeDiskSpace()` failing (`std::nullopt`) on restart.
  // `ManifestMonitor` must not evict installed models or hang initialization:
  // the already-installed model stays usable while net-new downloads remain
  // blocked by unknown/insufficient disk space.
  usage_tracker_.RaisePriority(unrequested_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  component_state_.SetFreeDiskSpace(std::nullopt);
  Startup();
  EXPECT_EQ(WaitForEligibility(mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kSuccess);
  EXPECT_FALSE(
      component_state_.WasUninstallRequested(installed_asset.public_key));
  EXPECT_EQ(WaitForEligibility(mojom::OnDeviceFeature::kTest),
            OnDeviceModelEligibilityReason::kInsufficientDiskSpace);
  EXPECT_FALSE(component_state_.IsRegistered(unrequested_asset.public_key));

  // Once the freshness TTL expires and free disk space recovers, the blocked
  // download recovers and registers normally.
  task_environment_.FastForwardBy(kDiskSpaceFreshnessThreshold +
                                  base::Seconds(1));
  component_state_.SetFreeDiskSpace(base::GiB(25));
  manifest_broker_state_->SetUseCaseRequested(unrequested_asset.use_case, true);
  EXPECT_TRUE(component_state_.WaitForRegistration(
      unrequested_asset.ToInstallTarget()));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));
}

TEST_F(ManifestAssetManagerTest, DoesNotUninstallOnManifestParseError) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  SimulateShutdown();

  base::HistogramTester histogram_tester;
  UpdateCorruptManifest();
  Startup();
  EXPECT_EQ(WaitForEligibility(mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled);
  task_environment_.FastForwardBy(base::Seconds(11));
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.ManifestLoadOutcome",
      ManifestMonitor::LoadOutcome::kProtoParseError, 1);

  // Disabling the setting still uninstalls after the parse error.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kDisallowedByUser, 1);
}

TEST_F(ManifestAssetManagerTest,
       MidSessionManifestParseErrorPreservesValidManifest) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  base::WeakPtr<ModelClient> client =
      WaitForClient(mojom::OnDeviceFeature::kCompose);
  ASSERT_TRUE(client);

  base::HistogramTester histogram_tester;
  UpdateCorruptManifest();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return histogram_tester.GetBucketCount(
               "OptimizationGuide.OnDeviceModel.ManifestLoadOutcome",
               ManifestMonitor::LoadOutcome::kProtoParseError) == 1;
  }));
  task_environment_.FastForwardBy(base::Seconds(11));
  EXPECT_TRUE(client);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kSuccess);
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       RecoversFromManifestParseErrorWhenValidManifestArrives) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  SimulateShutdown();

  base::HistogramTester histogram_tester;
  UpdateCorruptManifest();
  Startup();
  EXPECT_EQ(WaitForEligibility(mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled);

  UpdateManifest(DummyManifest().Add(asset));
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  // The kept model is reused without uninstalling or downloading it again.
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.OnDeviceModel.ManifestLoadOutcome",
      ManifestMonitor::LoadOutcome::kProtoParseError, 1);
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.OnDeviceModel.ManifestLoadOutcome",
      ManifestMonitor::LoadOutcome::kSuccess, 1);
}

TEST_F(ManifestAssetManagerTest, DoesNotInstallWhenFeatureNotEnabled) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(features::kOptimizationGuideModelExecution);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, UninstallWhileRegistrationPending) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  component_state_.SetDeferRegistrationCallbacks(true);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();

  base::HistogramTester histogram_tester;
  // Verify that it is currently registering.
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Feature is disabled while registration is pending.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);

  // Uninstall is queued and triggered once registration is complete.
  component_state_.RunPendingRegistrations();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kDisallowedByUser, 1);
}

TEST_F(ManifestAssetManagerTest, RegisterWhileUninstallPending) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  // 1. The component is already installed.
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // 2. Trigger uninstall.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));

  // 3. Re-enable and verify it eventually installs again.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled, true);
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, RetriesUninstallWhenFilesRemain) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // The first uninstall leaves files behind. Fast forward less than the retry
  // delay.
  component_state_.set_uninstall_leaves_files(true);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 1);

  // The uninstall is retried after a delay, and not again once it succeeds.
  component_state_.set_uninstall_leaves_files(false);
  task_environment_.FastForwardBy(base::Minutes(5) + base::Seconds(2));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 2);
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 2);
}

TEST_F(ManifestAssetManagerTest, StopsRetryingUninstallAfterMaxAttempts) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Every uninstall leaves files behind, so it is retried three times.
  component_state_.set_uninstall_leaves_files(true);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 4);
}

TEST_F(ManifestAssetManagerTest,
       ReenablingDuringUninstallBackoffClearsRetryState) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // First uninstall leaves files behind and starts the 5-minute retry backoff.
  component_state_.set_uninstall_leaves_files(true);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 1);

  // Re-enabling during the backoff cancels the pending retry timer and clears
  // suppression.
  task_environment_.FastForwardBy(base::Minutes(2));
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled, true);
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // A subsequent uninstall starts immediately without being suppressed by the
  // prior backoff or triggered early by the cancelled timer.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 2);

  // Advancing past the original 5-minute deadline does not fire a stale timer.
  task_environment_.FastForwardBy(base::Minutes(4));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 2);

  // The new 5-minute retry timer fires on schedule.
  component_state_.set_uninstall_leaves_files(false);
  task_environment_.FastForwardBy(base::Minutes(1) + base::Seconds(10));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 3);
  EXPECT_TRUE(component_state_.IsUninstalled(asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       ReenablingAfterMaxUninstallRetriesAllowsFutureUninstall) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Exhaust all in-session uninstall retries.
  component_state_.set_uninstall_leaves_files(true);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 4);

  // Re-enabling clears the exhausted retry state so a later uninstall runs.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled, true);
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  component_state_.set_uninstall_leaves_files(false);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 5);
  EXPECT_TRUE(component_state_.IsUninstalled(asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       UninstallRetriesRecordUninstallReasonOnceWhenAbsentFromManifest) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  base::HistogramTester histogram_tester;
  component_state_.set_uninstall_leaves_files(true);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  task_environment_.FastForwardBy(base::Hours(1));

  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 4);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kDisallowedByUser, 1);
}

TEST_F(ManifestAssetManagerTest,
       UninstallRetriesRecordUninstallReasonOnceWhenInManifest) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  base::HistogramTester histogram_tester;
  component_state_.set_uninstall_leaves_files(true);
  manifest_broker_state_->UninstallModels();
  task_environment_.FastForwardBy(base::Hours(1));

  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 4);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kUserRequested, 1);
}

TEST_F(ManifestAssetManagerTest,
       RetriesUninstallOnNextStartupAfterMaxAttempts) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kScanForOrphanedManifestAssets);
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Exhaust all in-session uninstall retries while files remain on disk.
  component_state_.set_uninstall_leaves_files(true);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 4);
  EXPECT_FALSE(component_state_.IsUninstalled(asset.public_key));

  // Restarting in a new session retries cleanup of the persisted uninstalling
  // asset.
  SimulateShutdown();
  component_state_.set_uninstall_leaves_files(false);
  Startup();
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(component_state_.GetUninstallCount(asset.public_key), 1);
  EXPECT_TRUE(component_state_.IsUninstalled(asset.public_key));
}

TEST_F(ManifestAssetManagerTest, ExternalUninstallOfReadyAssetReregisters) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_EQ(1, component_state_.GetRegistrationCount(asset.public_key));

  // The component is uninstalled by something other than the manager, e.g.
  // the component updater unregistering it. The manager did not request an
  // uninstall, so it must tolerate the notification and, because the manifest
  // still needs the asset, register it again.
  component_state_.SimulateExternalUninstall(asset.public_key);
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
  EXPECT_EQ(2, component_state_.GetRegistrationCount(asset.public_key));
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, ExternalUninstallWhileRegisteringIsIgnored) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  component_state_.SetDeferRegistrationCallbacks(true);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_EQ(1, component_state_.GetRegistrationCount(asset.public_key));

  // An uninstall notification while the registration is in flight is ignored;
  // the registration callback determines the state.
  component_state_.SimulateExternalUninstall(asset.public_key);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1, component_state_.GetRegistrationCount(asset.public_key));

  component_state_.RunPendingRegistrations();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1, component_state_.GetRegistrationCount(asset.public_key));
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
}

TEST_F(ManifestAssetManagerTest, UninstallNotificationForUnknownKeyIsIgnored) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // A notification for a key the manager never tracked must not crash.
  DummyAsset unknown = DummyAsset::For("test");
  component_state_.SimulateExternalUninstall(unknown.public_key);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(component_state_.IsRegistered(asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.IsInstalled(asset.ToInstallTarget()));
  EXPECT_FALSE(component_state_.WasUninstallRequested(unknown.public_key));
  EXPECT_EQ(component_state_.GetRegistrationCount(unknown.public_key), 0);
}

TEST_F(ManifestAssetManagerTest, RemainsInstalledWhenReferencedInManifest) {
  DummyAsset asset_compose = DummyAsset::For("compose").WithAssetId("asset_1");
  DummyAsset asset_test = DummyAsset::For("test").WithAssetId("asset_1");
  usage_tracker_.RaisePriority(asset_compose.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset_compose));
  Startup();
  EXPECT_TRUE(
      component_state_.WaitForRegistration(asset_compose.ToInstallTarget()));
  // compose no longer requires asset_1, but Test does (which isn't used).
  UpdateManifest(DummyManifest().Add(asset_test));
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset_test.public_key));
}

TEST_F(ManifestAssetManagerTest, AssetRemainsInstalledWhileNotRequested) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  // Clear usage prefs so that the model is no longer eligible for download.
  local_state_.local_state().ClearPref(
      model_execution::prefs::localstate::kLastUsageByFeature);

  // Trigger an update manifest to re-evaluate the registration.
  UpdateManifest(DummyManifest().Add(asset));

  // Should not uninstall.
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
}

TEST_F(ManifestAssetManagerTest, DoesNotInstallWhenDisabledByEnterprisePolicy) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  local_state_.local_state().SetInteger(
      model_execution::prefs::localstate::
          kGenAILocalFoundationalModelEnterprisePolicySettings,
      std::to_underlying(
          model_execution::prefs::
              GenAILocalFoundationalModelEnterprisePolicySettings::
                  kDisallowed));

  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest,
       DoesNotInstallWhenDisabledByOnDeviceAIUserSetting) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);

  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, DoesNotInstallWhenNotEnoughDiskSpace) {
  base::HistogramTester histogram_tester;
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  // 20gb is the default in `IsFreeDiskSpaceSufficientForOnDeviceModelInstall`.
  component_state_.SetFreeDiskSpace(base::GiB(20) - base::ByteSizeDelta(1));

  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kInsufficientDiskSpace);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelInstallCriteria."
      "AtRegistration.DiskSpaceWhenNotEnoughAvailable",
      19, 1);
}

TEST_F(ManifestAssetManagerTest, DoesNotInstallWhenEligibleUseCaseUseTooOld) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  task_environment_.FastForwardBy(base::Days(31));

  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed);
}

TEST_F(ManifestAssetManagerTest, AssetRemainsInstalledAfterRetentionPeriod) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Within the 45-day retention period, the asset should remain installed.
  {
    base::HistogramTester histogram_tester;
    task_environment_.FastForwardBy(base::Days(44));
    UpdateManifest(DummyManifest().Add(asset));
    task_environment_.RunUntilIdle();
    EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution.OnDeviceModelEvictableAssetsCount", 0,
        1);
  }

  // When kOnDeviceModelEviction is disabled (default), the asset remains
  // installed even after the retention period expires, and is counted as
  // evictable.
  {
    base::HistogramTester histogram_tester;
    task_environment_.FastForwardBy(base::Days(2));
    UpdateManifest(DummyManifest().Add(asset));
    task_environment_.RunUntilIdle();
    EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution.OnDeviceModelEvictableAssetsCount", 1,
        1);
  }
}

TEST_F(ManifestAssetManagerTest,
       IncompleteAssetsExcludedFromEvictableAssetsCount) {
  DummyAsset incomplete_asset = DummyAsset::For("compose");
  DummyAsset upgrading_v1 =
      DummyAsset::For("prompt_api").WithVersion("1.0.0.0");
  DummyAsset upgrading_v2 = upgrading_v1.WithVersion("2.0.0.0");

  usage_tracker_.RaisePriority(incomplete_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(upgrading_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  // Make only `upgrading_v1` installable so `incomplete_asset` stays
  // registered without completing download.
  MakeAssetInstallable(upgrading_v1);
  UpdateManifest(DummyManifest().Add(incomplete_asset).Add(upgrading_v1));
  Startup();
  EXPECT_TRUE(
      component_state_.WaitForRegistration(incomplete_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(upgrading_v1.ToInstallTarget()));
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(
      component_state_.IsInstalled(incomplete_asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.IsInstalled(upgrading_v1.ToInstallTarget()));

  // Start an upgrade to `upgrading_v2` while offline so v1 remains on disk
  // while `requested_version()` is v2.
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  UpdateManifest(DummyManifest().Add(incomplete_asset).Add(upgrading_v2));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(upgrading_v2.ToInstallTarget()));
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsInstalled(upgrading_v2.ToInstallTarget()));

  // Advance past the 45-day retention period into `kEvictable` with eviction
  // disabled (default). Neither the incomplete download nor the interrupted
  // upgrade has the manifest target version installed, so
  // `OnDeviceModelEvictableAssetsCount` must record 0.
  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(base::Days(46));
  UpdateManifest(DummyManifest().Add(incomplete_asset).Add(upgrading_v2));
  task_environment_.RunUntilIdle();
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelEvictableAssetsCount", 0,
      1);
  EXPECT_TRUE(component_state_.WaitForUninstall(incomplete_asset.public_key));
  EXPECT_TRUE(component_state_.WaitForUninstall(upgrading_v2.public_key));
}

TEST_F(ManifestAssetManagerTest,
       UninstallsAfterRetentionPeriodWhenEvictionEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kOnDeviceModelEviction);

  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Within the 45-day retention period, the asset should remain installed.
  {
    base::HistogramTester histogram_tester;
    task_environment_.FastForwardBy(base::Days(44));
    UpdateManifest(DummyManifest().Add(asset));
    task_environment_.RunUntilIdle();
    EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution.OnDeviceModelEvictableAssetsCount", 0,
        1);
  }

  // After the 45-day retention period expires, the asset should be uninstalled.
  {
    base::HistogramTester histogram_tester;
    task_environment_.FastForwardBy(base::Days(2));
    UpdateManifest(DummyManifest().Add(asset));
    EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
    histogram_tester.ExpectBucketCount(
        "OptimizationGuide.ModelExecution.OnDeviceModelEvictableAssetsCount", 1,
        1);
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
        Manifest::UninstallReason::kEvicted, 1);
  }
}

TEST_F(ManifestAssetManagerTest, AutoRemoveUnusedModelsPrefControlsEviction) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kOnDeviceModelEviction);

  // Disable auto-remove initially.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::
          kOnDeviceAiAutoRemoveUnusedModelsEnabled,
      false);

  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Advance past the 45-day retention period. Because auto-remove is false, the
  // asset should remain installed.
  {
    base::HistogramTester histogram_tester;
    task_environment_.FastForwardBy(base::Days(46));
    UpdateManifest(DummyManifest().Add(asset));
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return histogram_tester
                 .GetAllSamples(
                     "OptimizationGuide.ModelExecution."
                     "OnDeviceModelEvictableAssetsCount")
                 .size() == 1;
    }));
    EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
  }

  // Enabling the auto-remove pref immediately triggers registration updates and
  // uninstalls the expired asset.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::
          kOnDeviceAiAutoRemoveUnusedModelsEnabled,
      true);
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       IncompleteDownloadCleanedUpWhenPriorityDecaysOnRestart) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kOnDeviceModelUsageTracking,
        {{"recent_use_period", "15d"}, {"retention_period", "30d"}}}},
      {});

  DummyAsset asset = DummyAsset::For("compose");
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_FALSE(component_state_.IsInstalled(asset.ToInstallTarget()));

  SimulateShutdown();
  // Advance into the kRetain window (>15d recent-use, <=30d retention); an
  // incomplete download should be cleaned up instead of resumed on startup.
  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(base::Days(16));
  Startup();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));
  EXPECT_EQ(component_state_.GetRegistrationCount(asset.public_key), 0);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kIncompleteDownload, 1);
}

TEST_F(ManifestAssetManagerTest,
       IncompleteDownloadCleanedUpWhenPriorityDropsMidSession) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kOnDeviceModelUsageTracking,
        {{"recent_use_period", "15d"}, {"retention_period", "30d"}}}},
      {});

  DummyAsset asset = DummyAsset::For("compose");
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_EQ(component_state_.GetRegistrationCount(asset.public_key), 1);

  // Decay priority to kRetain (>15d recent-use, <=30d retention) and trigger a
  // registration update; the incomplete download should be cleaned up.
  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(base::Days(16));
  UpdateManifest(DummyManifest().Add(asset));
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));
  EXPECT_EQ(component_state_.GetRegistrationCount(asset.public_key), 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kIncompleteDownload, 1);
}

TEST_F(ManifestAssetManagerTest,
       IncompleteUpgradeCleanedUpWhenPriorityDropsMidSession) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kOnDeviceModelUsageTracking,
        {{"recent_use_period", "15d"}, {"retention_period", "30d"}}}},
      {});

  DummyAsset asset_v1 = DummyAsset::For("compose")
                            .WithAssetId("gemma4_component")
                            .WithVersion("1.0.0.0");
  DummyAsset asset_v2 = asset_v1.WithVersion("2.0.0.0");
  usage_tracker_.RaisePriority(asset_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v1.ToInstallTarget()));
  EXPECT_EQ(AssetLedger::GetModelInstallState(local_state_.local_state(),
                                              OnDeviceBaseModel::kGemma4),
            OnDeviceModelControl::ModelInstallState::kInstalled);

  // Start an upgrade to v2 while offline so it stalls while downloading on
  // demand.
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  UpdateManifest(DummyManifest().Add(asset_v2));
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v2.ToInstallTarget()));

  // Decay priority to kRetain (>15d recent-use, <=30d retention) and trigger a
  // registration update; the interrupted upgrade must be cleaned up with
  // kTargetVersionChanged and recorded as kUninstalledObsolete.
  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(base::Days(16));
  UpdateManifest(DummyManifest().Add(asset_v2));
  EXPECT_TRUE(component_state_.WaitForUninstall(asset_v2.public_key));
  EXPECT_EQ(AssetLedger::GetModelInstallState(local_state_.local_state(),
                                              OnDeviceBaseModel::kGemma4),
            OnDeviceModelControl::ModelInstallState::kUninstalledObsolete);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Gemma4",
      Manifest::UninstallReason::kTargetVersionChanged, 1);
}

TEST_F(ManifestAssetManagerTest,
       IncompleteUpgradeCleanedUpWhenPriorityDecaysOnRestart) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kOnDeviceModelUsageTracking,
        {{"recent_use_period", "15d"}, {"retention_period", "30d"}}}},
      {});

  DummyAsset asset_v1 = DummyAsset::For("compose")
                            .WithAssetId("gemma4_component")
                            .WithVersion("1.0.0.0");
  DummyAsset asset_v2 = asset_v1.WithVersion("2.0.0.0");
  usage_tracker_.RaisePriority(asset_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset_v1));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v1.ToInstallTarget()));
  EXPECT_EQ(AssetLedger::GetModelInstallState(local_state_.local_state(),
                                              OnDeviceBaseModel::kGemma4),
            OnDeviceModelControl::ModelInstallState::kInstalled);

  // Start an upgrade to v2 while offline so v1 remains installed on disk while
  // v2 is requested.
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  UpdateManifest(DummyManifest().Add(asset_v2));
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v2.ToInstallTarget()));

  SimulateShutdown();
  // Advance into the kRetain window (>15d recent-use, <=30d retention); the
  // interrupted upgrade must uninstall immediately without re-registering.
  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(base::Days(16));
  Startup();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset_v2.public_key));
  EXPECT_FALSE(component_state_.IsRegistered(asset_v2.ToInstallTarget()));
  EXPECT_EQ(component_state_.GetRegistrationCount(asset_v2.public_key), 0);
  EXPECT_EQ(AssetLedger::GetModelInstallState(local_state_.local_state(),
                                              OnDeviceBaseModel::kGemma4),
            OnDeviceModelControl::ModelInstallState::kUninstalledObsolete);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Gemma4",
      Manifest::UninstallReason::kTargetVersionChanged, 1);
}

TEST_F(ManifestAssetManagerTest, DoesNotInstallWhenNoEligibleUseCaseUse) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  local_state_.local_state().ClearPref(
      model_execution::prefs::localstate::kLastUsageByFeature);

  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, UninstallModels) {
  // Disable auto-remove to verify manual UninstallModels() still uninstalls
  // assets and does not permanently enable background eviction afterwards.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kOnDeviceModelEviction);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::
          kOnDeviceAiAutoRemoveUnusedModelsEnabled,
      false);

  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  base::HistogramTester histogram_tester;
  manifest_broker_state_->UninstallModels();

  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kUserRequested, 1);

  // Re-install the asset and advance past the 45-day retention period. Because
  // auto-remove is still false, background eviction must remain disabled.
  task_environment_.FastForwardBy(base::Seconds(2));
  MakeAssetsInstallable(DummyManifest().Add(asset));
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_EQ(component_state_.GetRegistrationCount(asset.public_key), 2);
  task_environment_.FastForwardBy(base::Days(46));
  UpdateManifest(DummyManifest().Add(asset));
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       UninstallCapabilityRetainsOtherExpiredModelsWhenAutoRemoveDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kOnDeviceModelEviction);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::
          kOnDeviceAiAutoRemoveUnusedModelsEnabled,
      false);

  DummyAsset compose_asset =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  DummyAsset test_asset = DummyAsset::For("test");
  usage_tracker_.RaisePriority(compose_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(test_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(compose_asset).Add(test_asset));
  Startup();

  EXPECT_TRUE(
      component_state_.WaitForRegistration(compose_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(test_asset.ToInstallTarget()));

  // Advance past the 45-day retention period so `test_asset` is kEvictable,
  // but retained because auto-remove is disabled.
  task_environment_.FastForwardBy(base::Days(46));

  base::HistogramTester histogram_tester;
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);

  EXPECT_TRUE(component_state_.WaitForUninstall(compose_asset.public_key));
  EXPECT_FALSE(component_state_.WasUninstallRequested(test_asset.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Gemma4",
      Manifest::UninstallReason::kUserRequested, 1);
}

TEST_F(ManifestAssetManagerTest, SetUseCaseRequestedFalseUninstallsUseCase) {
  DummyAsset asset_compose = DummyAsset::For("compose");
  DummyAsset asset_test = DummyAsset::For("test");
  usage_tracker_.RaisePriority(asset_compose.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(asset_test.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset_compose).Add(asset_test));
  Startup();

  EXPECT_TRUE(
      component_state_.WaitForRegistration(asset_compose.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(asset_test.ToInstallTarget()));

  manifest_broker_state_->SetUseCaseRequested(asset_compose.use_case, false);

  EXPECT_TRUE(component_state_.WaitForUninstall(asset_compose.public_key));
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset_test.public_key));
  EXPECT_TRUE(component_state_.IsInstalled(asset_test.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest,
       SetUseCaseRequestedFalsePreservesSharedAssets) {
  std::string key = "shared_key";
  key.resize(32, '0');
  std::string public_key = base::HexEncode(base::as_byte_span(key));

  DummyAsset asset_compose =
      DummyAsset::For("compose").WithAssetId("asset_1").WithPublicKey(
          public_key);
  DummyAsset asset_test =
      DummyAsset::For("test").WithAssetId("asset_1").WithPublicKey(public_key);

  usage_tracker_.RaisePriority(asset_compose.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(asset_test.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset_compose).Add(asset_test));
  Startup();

  EXPECT_TRUE(
      component_state_.WaitForRegistration(asset_compose.ToInstallTarget()));

  // Clearing compose should not uninstall asset_1 because test still uses it.
  manifest_broker_state_->SetUseCaseRequested(asset_compose.use_case, false);
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(
      component_state_.WasUninstallRequested(asset_compose.public_key));
  EXPECT_TRUE(component_state_.IsInstalled(asset_compose.ToInstallTarget()));

  // Now clearing test should uninstall asset_1.
  manifest_broker_state_->SetUseCaseRequested(asset_test.use_case, false);
  EXPECT_TRUE(component_state_.WaitForUninstall(asset_compose.public_key));
}

TEST_F(ManifestAssetManagerTest, SetUseCaseRequestedFalseWhileRegistering) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));

  // Defer registration callbacks so registration remains in flight.
  component_state_.SetDeferRegistrationCallbacks(true);
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Request uninstallation while registration is still in-flight.
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, false);

  // Now let the registration callback run; it should proceed to uninstall.
  component_state_.SetDeferRegistrationCallbacks(false);
  component_state_.RunPendingRegistrations();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  EXPECT_TRUE(component_state_.IsUninstalled(asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       SetUseCaseRequestedFalseWhileRegisteringAlreadyInstalled) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  component_state_.SetInstalled(asset.ToInstallTarget());

  // Defer registration callbacks so registration remains in flight.
  component_state_.SetDeferRegistrationCallbacks(true);
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Request uninstallation while registration is still in-flight.
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, false);

  // Now let the OnAssetReady() and InstallerRegistered() callbacks run; they
  // should not crash and the component should be uninstalled.
  component_state_.SetDeferRegistrationCallbacks(false);
  component_state_.RunPendingRegistrations();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  EXPECT_TRUE(component_state_.IsUninstalled(asset.public_key));
}

TEST_F(ManifestAssetManagerTest, UninstallModelsWhileRegistering) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));

  // Defer registration callbacks so registration remains in flight.
  component_state_.SetDeferRegistrationCallbacks(true);
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Request uninstallation of all models while registration is in-flight.
  manifest_broker_state_->UninstallModels();

  // Now let the registration callback run; it should proceed to uninstall.
  component_state_.SetDeferRegistrationCallbacks(false);
  component_state_.RunPendingRegistrations();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  EXPECT_TRUE(component_state_.IsUninstalled(asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       UninstallModelsWhileRegisteringAlreadyInstalled) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  component_state_.SetInstalled(asset.ToInstallTarget());

  // Defer registration callbacks so registration remains in flight.
  component_state_.SetDeferRegistrationCallbacks(true);
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Request uninstallation of all models while registration is in-flight.
  manifest_broker_state_->UninstallModels();

  // Now let the OnAssetReady() and InstallerRegistered() callbacks run; they
  // should not crash and the component should be uninstalled.
  component_state_.SetDeferRegistrationCallbacks(false);
  component_state_.RunPendingRegistrations();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  EXPECT_TRUE(component_state_.IsUninstalled(asset.public_key));
}

// TODO(crbug.com/599819707): Flaky across platforms after CheckAvailability
// migration. Re-enable once fixed.
TEST_F(ManifestAssetManagerTest, DISABLED_AssetAvailableAfterManifestUpdate) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());

  // Update manifest to a new version containing the same asset version.
  UpdateManifest(DummyManifest().Add(asset));

  // The client should remain available and able to create sessions immediately.
  CheckAvailabilityFuture can_create_future;
  model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kCompose, {},
                                          can_create_future.GetCallback());
  EXPECT_FALSE(can_create_future.Get());
}

TEST_F(ManifestAssetManagerTest,
       InitiallyAvailableOnStartupWhenPreviouslyDownloaded) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));

  // First run: install the asset so it is saved in the ledger.
  Startup();
  {
    auto& subscriber =
        model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
    base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
    subscriber.WaitForClient(client_future.GetCallback());
    EXPECT_TRUE(client_future.Get());
  }
  SimulateShutdown();

  // Second run: on startup, the asset was already downloaded. Include a second
  // ready asset so we can wait for the manifest's solution configs to finish
  // loading on the thread pool before asserting that `asset` is the sole
  // remaining blocker on `future`.
  DummyAsset ready_asset = DummyAsset::For("test");
  MakeAssetInstallable(ready_asset);
  usage_tracker_.RaisePriority(ready_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);

  component_state_.SetDeferRegistrationCallbacks(true);
  UpdateManifest(DummyManifest().Add(asset).Add(ready_asset));
  Startup();

  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  CheckAvailabilityFuture future;
  model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kCompose, {},
                                          future.GetCallback());

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(ready_asset.ToInstallTarget()));
  component_state_.RunPendingRegistrations(ready_asset.public_key);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));
  EXPECT_FALSE(future.IsReady());

  // Complete registration: OnAssetReady() delivers the install path before
  // InstallerRegistered(), so no transient kNotDownloaded is emitted.
  component_state_.RunPendingRegistrations(asset.public_key);
  EXPECT_FALSE(future.Get());

  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());
}

TEST_F(ManifestAssetManagerTest,
       MismatchedOnAssetReadyTriggersForegroundRedownload) {
  DummyAsset asset = DummyAsset::For("compose");
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kCompose) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));

  // Switch offline so the reconciled foreground download stays pending.
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  ASSERT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  component_state_.SendAssetReady(asset.public_key, base::Version("2.0.0.0"),
                                  base::FilePath(FILE_PATH_LITERAL("/tmp/v2")));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));
  EXPECT_NE(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kSuccess);
}

TEST_F(ManifestAssetManagerTest,
       MismatchedOnAssetReadyDoesNotEmitNewModelInstalledUntilTargetReady) {
  DummyAsset asset = DummyAsset::For("compose").WithAssetId("gemma4_component");
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  base::HistogramTester histogram_tester;
  // A mismatched `OnAssetReady()` while registered and non-ready must not emit
  // `NewModelInstalled`.
  component_state_.SendAssetReady(asset.public_key, base::Version("2.0.0.0"),
                                  base::FilePath(FILE_PATH_LITERAL("/tmp/v2")));
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.NewModelInstalled", 0);

  // Once the requested target version arrives, `NewModelInstalled` emits once.
  component_state_.SendAssetReady(asset.public_key,
                                  base::Version(asset.version),
                                  base::FilePath(FILE_PATH_LITERAL("/tmp/v1")));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.NewModelInstalled",
      OnDeviceBaseModel::kGemma4, 1);
}

TEST_F(ManifestAssetManagerTest,
       MismatchedOnAssetReadyUninstallsUnderRetainPriority) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kOnDeviceModelUsageTracking,
        {{"recent_use_period", "15d"}, {"retention_period", "30d"}}}},
      {});

  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kCompose) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));

  // Decay priority to `kRetain` (>15d recent-use, <=30d retention) and refresh
  // priorities while keeping the ready v1 install retained.
  base::HistogramTester reload_histograms;
  task_environment_.FastForwardBy(base::Days(16));
  UpdateManifest(DummyManifest().Add(asset));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return reload_histograms.GetBucketCount(
               "OptimizationGuide.OnDeviceModel.ManifestLoadOutcome",
               ManifestMonitor::LoadOutcome::kSuccess) == 1 &&
           manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kCompose) ==
               OnDeviceModelEligibilityReason::kSuccess;
  }));
  ASSERT_TRUE(component_state_.IsRegistered(asset.ToInstallTarget()));
  ASSERT_FALSE(component_state_.WasUninstallRequested(asset.public_key));

  // Replacing the ready install with a mismatched version reconciles
  // registrations and uninstalls under `kRetain`.
  component_state_.SendAssetReady(asset.public_key, base::Version("2.0.0.0"),
                                  base::FilePath(FILE_PATH_LITERAL("/tmp/v2")));
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
}

TEST_F(ManifestAssetManagerTest, OrphanedAssetNotInManifestIsUninstalled) {
  DummyAsset active_asset = DummyAsset::For("compose");
  DummyAsset orphan_asset = DummyAsset::For("test");
  MakeAssetInstallable(orphan_asset);
  component_state_.SetInstalled(orphan_asset.ToInstallTarget());

  UpdateManifest(DummyManifest().Add(active_asset));
  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.WasUninstallRequested(orphan_asset.public_key));

  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(kOrphanedManifestAssetScanDelay.Get());
  EXPECT_TRUE(component_state_.WaitForUninstall(orphan_asset.public_key));
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(component_state_.IsUninstalled(orphan_asset.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kObsolete, 1);
}

TEST_F(ManifestAssetManagerTest,
       OrphanedAssetInManifestEvictedWhenEvictionEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kOnDeviceModelEviction);

  DummyAsset asset = DummyAsset::For("compose");
  local_state_.local_state().ClearPref(
      model_execution::prefs::localstate::kLastUsageByFeature);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  component_state_.SetInstalled(asset.ToInstallTarget());

  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsRegistered(asset.public_key));
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));

  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(kOrphanedManifestAssetScanDelay.Get());
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(component_state_.IsUninstalled(asset.public_key));
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelEvictableAssetsCount", 1,
      1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kEvicted, 1);
}

TEST_F(ManifestAssetManagerTest, OrphanedAssetInManifestRetainedAndUsed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kOnDeviceModelEviction, {}},
       {kOnDeviceModelUsageTracking,
        {{"recent_use_period", "15d"}, {"retention_period", "30d"}}}},
      {});

  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  // Advance 16 days (>15 days recent use window, <=30 days retention period)
  // so priority drops to kRetain (not eligible for new download, but eligible
  // to be retained if already on disk).
  task_environment_.FastForwardBy(base::Days(16));

  MakeAssetsInstallable(DummyManifest().Add(asset));
  component_state_.SetInstalled(asset.ToInstallTarget());

  Startup();
  task_environment_.RunUntilIdle();
  // Before the orphan scan runs, the ledger thinks the asset is not installed,
  // so it is not registered at kRetain priority.
  EXPECT_FALSE(component_state_.IsRegistered(asset.public_key));

  // After the delayed scan runs, the orphaned asset is added to the ledger,
  // retained, registered, and made available for use.
  task_environment_.FastForwardBy(kOrphanedManifestAssetScanDelay.Get());
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));

  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());
}

TEST_F(ManifestAssetManagerTest, OrphanedScanDoesNotOverwriteTrackedAsset) {
  DummyAsset asset_v1 = DummyAsset::For("compose").WithVersion("1.0.0.0");
  DummyAsset asset_v2 = DummyAsset::For("compose").WithVersion("2.0.0.0");
  usage_tracker_.RaisePriority(asset_v2.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetInstallable(asset_v1);
  component_state_.SetInstalled(asset_v1.ToInstallTarget());
  UpdateManifest(DummyManifest().Add(asset_v2));

  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset_v2.ToInstallTarget()));
  EXPECT_EQ(component_state_.GetRegistrationCount(asset_v2.public_key), 1);

  // When the scan runs, the asset is already tracked in the ledger, so its
  // ledger entry should not be overwritten as orphaned.
  task_environment_.FastForwardBy(kOrphanedManifestAssetScanDelay.Get());
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(component_state_.IsRegistered(asset_v2.ToInstallTarget()));
  EXPECT_EQ(component_state_.GetRegistrationCount(asset_v2.public_key), 1);
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset_v2.public_key));
}

TEST_F(ManifestAssetManagerTest,
       OrphanedAssetWithMismatchedVersionIsUninstalled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kOnDeviceModelUsageTracking,
        {{"recent_use_period", "15d"}, {"retention_period", "30d"}}}},
      {});

  DummyAsset orphan_v1 = DummyAsset::For("compose").WithVersion("1.0.0.0");
  DummyAsset target_v2 = DummyAsset::For("compose").WithVersion("2.0.0.0");
  usage_tracker_.RaisePriority(target_v2.use_case,
                               UsageTracker::Priority::kUserBlocking);
  // Advance 16 days (>15 days recent use window, <=30 days retention period)
  // so priority drops to kRetain (eligible to be retained if the target version
  // were already installed, but not eligible for a new download).
  task_environment_.FastForwardBy(base::Days(16));

  MakeAssetInstallable(orphan_v1);
  component_state_.SetInstalled(orphan_v1.ToInstallTarget());
  MakeAssetsInstallable(DummyManifest().Add(target_v2));

  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsRegistered(target_v2.public_key));

  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(kOrphanedManifestAssetScanDelay.Get());
  EXPECT_TRUE(component_state_.WaitForUninstall(orphan_v1.public_key));
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(component_state_.IsUninstalled(orphan_v1.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kTargetVersionChanged, 1);
}

TEST_F(ManifestAssetManagerTest,
       OrphanedAssetWithNoUsableVersionIsUninstalled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kOnDeviceModelUsageTracking,
        {{"recent_use_period", "15d"}, {"retention_period", "30d"}}}},
      {});

  DummyAsset target = DummyAsset::For("compose").WithVersion("1.0.0.0");
  usage_tracker_.RaisePriority(target.use_case,
                               UsageTracker::Priority::kUserBlocking);
  // Advance 16 days (>15 days recent use window, <=30 days retention period)
  // so priority drops to kRetain.
  task_environment_.FastForwardBy(base::Days(16));

  component_state_.SetInstalled({target.public_key, std::nullopt});
  MakeAssetsInstallable(DummyManifest().Add(target));

  Startup();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(component_state_.IsRegistered(target.public_key));

  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(kOrphanedManifestAssetScanDelay.Get());
  EXPECT_TRUE(component_state_.WaitForUninstall(target.public_key));
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(component_state_.IsUninstalled(target.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason.Unknown",
      Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir, 1);
}

TEST_F(ManifestAssetManagerTest, OrphanedAssetScanDisabledByFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kScanForOrphanedManifestAssets);

  DummyAsset active_asset = DummyAsset::For("compose");
  DummyAsset orphan_asset = DummyAsset::For("test");
  MakeAssetInstallable(orphan_asset);
  component_state_.SetInstalled(orphan_asset.ToInstallTarget());

  UpdateManifest(DummyManifest().Add(active_asset));
  Startup();
  task_environment_.FastForwardBy(kOrphanedManifestAssetScanDelay.Get());
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(component_state_.WasUninstallRequested(orphan_asset.public_key));
  EXPECT_FALSE(component_state_.IsUninstalled(orphan_asset.public_key));
}

// TODO(crbug.com/504749700): Verify these scenarios from these
// OnDeviceModelServiceControllerTest tests are covered by
// ManifestAssetManagerTests BaseModelToBeInstalled BaseModelAvailableAfterInit
// MidSessionModelUpdate
// SessionBeforeAndAfterModelUpdate
// UpdatingSafetyModelEnablesModels
// SessionRequiresSafetyModel

TEST_F(ManifestAssetManagerTest, DeferPendingAssetsUntilRegistered) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);

  // Include a second already-installed asset so we can wait for the manifest's
  // solution configs to finish loading on the thread pool before asserting that
  // `asset` is the sole remaining blocker on `future`.
  DummyAsset ready_asset = DummyAsset::For("test");
  MakeAssetInstallable(ready_asset);
  usage_tracker_.RaisePriority(ready_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);

  component_state_.SetDeferRegistrationCallbacks(true);
  UpdateManifest(DummyManifest().Add(asset).Add(ready_asset));
  Startup();

  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  CheckAvailabilityFuture future;
  model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kCompose, {},
                                          future.GetCallback());

  // Wait for disk-space evaluation, registration request, and manifest solution
  // config loading. Still registering `asset`, so the factory has not yet been
  // notified for `asset`.
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(ready_asset.ToInstallTarget()));
  component_state_.RunPendingRegistrations(ready_asset.public_key);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));
  EXPECT_FALSE(future.IsReady());

  // Complete registration (not yet installed on disk): the factory is notified
  // that the asset is not downloaded, resolving CheckAvailability with
  // kPendingAssets.
  component_state_.RunPendingRegistrations(asset.public_key);
  EXPECT_EQ(future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingAssets, std::nullopt));

  // Simulate download completion: the model client becomes ready.
  MakeAssetInstallable(asset);
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());
}

TEST_F(ManifestAssetManagerTest,
       GetBrokerAssetsReflectsComponentStateTransitions) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kBestEffort);
  component_state_.SetDeferRegistrationCallbacks(true);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();

  auto get_broker_assets = [&]() {
    base::test::TestFuture<mojom::BrokerStateInfoPtr> future;
    manifest_broker_state_->GetStateInfo(future.GetCallback());
    return std::move(future.Take()->assets);
  };

  // 1. Registering (`is_registering()` -> BrokerAssetState::kRegistering).
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  {
    auto assets = get_broker_assets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->name, asset.asset_id);
    EXPECT_EQ(assets[0]->version, asset.version);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kRegistering);
  }

  // 2. Registered in background (`is_registered()` ->
  // BrokerAssetState::kNotInstalled).
  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  CheckAvailabilityFuture can_create_future;
  model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kCompose, {},
                                          can_create_future.GetCallback());
  component_state_.RunPendingRegistrations();
  EXPECT_EQ(can_create_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingAssets, std::nullopt));
  {
    auto assets = get_broker_assets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kNotInstalled);
  }

  // 3. Foreground download requested (`is_downloading_on_demand()` ->
  // BrokerAssetState::kForegroundInstalling).
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  {
    auto assets = get_broker_assets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kForegroundInstalling);
  }

  // 4. Installed and ready (`IsReady()` -> BrokerAssetState::kReady).
  MakeAssetInstallable(asset);
  {
    base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
    subscriber.WaitForClient(client_future.GetCallback());
    EXPECT_TRUE(client_future.Get());
  }
  {
    auto assets = get_broker_assets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kReady);
  }

  // 5. Uninstalling (`is_uninstalling()` -> BrokerAssetState::kUninstalling).
  UpdateManifest(DummyManifest());
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  {
    auto assets = get_broker_assets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->name, asset.asset_id);
    EXPECT_EQ(assets[0]->version, "uninstalling");
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kUninstalling);
  }
}

TEST_F(ManifestAssetManagerTest,
       NotifiedImmediatelyOnUserOptOutBeforeDelayedUninstall) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();

  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  base::WeakPtr<ModelClient> client = client_future.Get();
  ASSERT_TRUE(client);

  // User opts out of on-device AI while `asset`'s model client is active.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);

  // The solution factory is replaced immediately so `asset`'s model client is
  // invalidated before the 1-second delayed UninstallComponent() task runs.
  base::test::TestFuture<base::WeakPtr<ModelClient>> prompt_client_future;
  model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kPromptApi)
      .WaitForClient(prompt_client_future.GetCallback());
  EXPECT_FALSE(prompt_client_future.Get());
  EXPECT_FALSE(client);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled);
  EXPECT_FALSE(component_state_.WasUninstallRequested(asset.public_key));

  // After the 1-second delay elapses, the component uninstall is executed.
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
}

TEST_F(ManifestAssetManagerTest, StateInfoReportsManifestState) {
  auto get_manifest_state = [&]() {
    base::test::TestFuture<mojom::BrokerStateInfoPtr> future;
    manifest_broker_state_->GetStateInfo(future.GetCallback());
    for (const auto& property : future.Get()->properties) {
      if (property->description == "Manifest State") {
        return property->value;
      }
    }
    return std::string();
  };

  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  Startup();
  EXPECT_EQ(get_manifest_state(), "Not Loaded");

  MakeAssetsInstallable(DummyManifest().Add(asset));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  EXPECT_EQ(get_manifest_state(), "Loaded");

  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  EXPECT_EQ(get_manifest_state(), "Uninstall Manifest");
}

TEST_F(ManifestAssetManagerTest, GetModelsReflectsComponentStates) {
  DummyAsset ready_asset =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  DummyAsset unknown_ready_asset = DummyAsset::For("summarize");
  DummyAsset registered_asset =
      DummyAsset::For("test").WithAssetId("nano_v3_gpu_component");
  DummyAsset downloading_asset =
      DummyAsset::For("prompt_api").WithAssetId("nano_v3_cpu_component");

  usage_tracker_.RaisePriority(ready_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(unknown_ready_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(registered_asset.use_case,
                               UsageTracker::Priority::kBestEffort);
  usage_tracker_.RaisePriority(downloading_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);

  MakeAssetInstallable(ready_asset);
  MakeAssetInstallable(unknown_ready_asset);
  UpdateManifest(DummyManifest()
                     .Add(ready_asset)
                     .Add(unknown_ready_asset)
                     .Add(registered_asset)
                     .Add(downloading_asset));
  Startup();

  EXPECT_TRUE(
      component_state_.WaitForRegistration(ready_asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.WaitForRegistration(
      unknown_ready_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(registered_asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.WaitForRegistration(
      downloading_asset.ToInstallTarget()));

  auto get_models = [&](OnDeviceModelControl::ModelSet model_set =
                            OnDeviceModelControl::ModelSet::kAll) {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    manifest_broker_state_->GetModels(model_set, future.GetCallback());
    return future.Take();
  };

  // Known models in the manifest are returned with `kReady` or `kDownloadable`
  // under `kAll`; `kInstalledOrInProgress` returns only `kReady`;
  // `unknown_ready_asset` (OnDeviceBaseModel::kUnknown) is excluded.
  {
    auto models = get_models();
    ASSERT_EQ(models.size(), 3u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kV3NanoCpu);
    EXPECT_EQ(models[0].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
    EXPECT_EQ(models[0].size_bytes, 0u);

    EXPECT_EQ(models[1].base_model, OnDeviceBaseModel::kV3NanoGpu);
    EXPECT_EQ(models[1].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
    EXPECT_EQ(models[1].size_bytes, 0u);

    EXPECT_EQ(models[2].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[2].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_GT(models[2].size_bytes, 0u);

    auto active_models =
        get_models(OnDeviceModelControl::ModelSet::kInstalledOrInProgress);
    ASSERT_EQ(active_models.size(), 1u);
    EXPECT_EQ(active_models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(active_models[0].status,
              OnDeviceModelControl::ModelStatus::kReady);
  }

  // Once component updater starts downloading `downloading_asset`, it
  // transitions from `kDownloadable` to `kDownloading`.
  component_state_.UpdateDownloadProgress(downloading_asset.public_key, 100,
                                          1000);
  {
    auto models = get_models();
    ASSERT_EQ(models.size(), 3u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kV3NanoCpu);
    EXPECT_EQ(models[0].status,
              OnDeviceModelControl::ModelStatus::kDownloading);
    EXPECT_EQ(models[0].size_bytes, 0u);
  }

  // Updating the manifest to v2 while component updater has not yet started
  // downloading v2 keeps `ready_asset` as `kReady` (with v1's disk size).
  DummyAsset ready_asset_v2 = ready_asset.WithVersion("2.0");
  UpdateManifest(DummyManifest()
                     .Add(ready_asset_v2)
                     .Add(unknown_ready_asset)
                     .Add(registered_asset)
                     .Add(downloading_asset));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(ready_asset_v2.ToInstallTarget()));
  {
    auto models = get_models();
    ASSERT_EQ(models.size(), 3u);
    EXPECT_EQ(models[2].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[2].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_GT(models[2].size_bytes, 0u);
  }

  // Once component updater starts downloading v2, `ready_asset` transitions to
  // `kUpdating` until the new version finishes installing.
  component_state_.UpdateDownloadProgress(ready_asset_v2.public_key, 100, 1000);
  {
    auto models = get_models();
    ASSERT_EQ(models.size(), 3u);
    EXPECT_EQ(models[2].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[2].status, OnDeviceModelControl::ModelStatus::kUpdating);
    EXPECT_EQ(models[2].size_bytes, 0u);
  }

  // `UninstallCapability` is a no-op for `kDownloadable`, `kDownloading`, and
  // `kUpdating` models, and `InstallCapability` is a no-op for `kDownloading`
  // and `kUpdating` models.
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kV3NanoGpu);
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kV3NanoCpu);
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);
  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kV3NanoCpu);
  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kGemma4);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(
      component_state_.WasUninstallRequested(registered_asset.public_key));
  EXPECT_FALSE(
      component_state_.WasUninstallRequested(downloading_asset.public_key));
  EXPECT_FALSE(
      component_state_.WasUninstallRequested(ready_asset_v2.public_key));
  {
    auto models = get_models();
    ASSERT_EQ(models.size(), 3u);
    EXPECT_EQ(models[0].status,
              OnDeviceModelControl::ModelStatus::kDownloading);
    EXPECT_EQ(models[1].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
    EXPECT_EQ(models[2].status, OnDeviceModelControl::ModelStatus::kUpdating);
  }

  MakeAssetInstallable(ready_asset_v2);
  task_environment_.RunUntilIdle();
  {
    auto models = get_models();
    ASSERT_EQ(models.size(), 3u);
    EXPECT_EQ(models[2].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[2].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_GT(models[2].size_bytes, 0u);
  }

  // Advance past the 10s disk space freshness window so uninstalling is
  // deferred; `ready_asset` immediately transitions to `kDownloadable`.
  task_environment_.FastForwardBy(base::Seconds(11));
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);
  {
    auto models = get_models();
    ASSERT_EQ(models.size(), 3u);
    EXPECT_EQ(models[2].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[2].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
    EXPECT_EQ(models[2].size_bytes, 0u);
  }

  // Under `kThrottled`, only foreground downloads complete, so making
  // background-registered `registered_asset` installable keeps it as
  // `kDownloadable` until `InstallCapability` requests a foreground download.
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kThrottled);
  MakeAssetInstallable(registered_asset);
  task_environment_.RunUntilIdle();
  {
    auto models = get_models();
    ASSERT_EQ(models.size(), 3u);
    EXPECT_EQ(models[1].base_model, OnDeviceBaseModel::kV3NanoGpu);
    EXPECT_EQ(models[1].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
    EXPECT_EQ(models[1].size_bytes, 0u);
  }

  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kV3NanoGpu);
  task_environment_.RunUntilIdle();
  {
    auto models = get_models();
    ASSERT_EQ(models.size(), 3u);
    EXPECT_EQ(models[1].base_model, OnDeviceBaseModel::kV3NanoGpu);
    EXPECT_EQ(models[1].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_GT(models[1].size_bytes, 0u);
  }
}

TEST_F(ManifestAssetManagerTest, GetModelsEmptyOnUninstallManifest) {
  DummyAsset asset = DummyAsset::For("compose").WithAssetId("gemma4_component");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    manifest_broker_state_->GetModels(OnDeviceModelControl::ModelSet::kAll,
                                      future.GetCallback());
    ASSERT_EQ(future.Get().size(), 1u);
    EXPECT_EQ(future.Get()[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(future.Get()[0].status,
              OnDeviceModelControl::ModelStatus::kReady);
  }

  // Turning off the user setting activates an uninstall manifest with no
  // recipes.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);

  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
  manifest_broker_state_->GetModels(OnDeviceModelControl::ModelSet::kAll,
                                    future.GetCallback());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(ManifestAssetManagerTest,
       GetModelsDedupesRecipesAndExcludesAdaptations) {
  DummyAsset base_asset =
      DummyAsset::For("base").WithAssetId("gemma4_component");
  DummyAsset ready_adapt_asset =
      DummyAsset::For("compose").WithVersion("12345");

  MakeAssetInstallable(base_asset);
  component_state_.UpdateModelAdaptation(
      ready_adapt_asset.public_key,
      std::make_unique<FakeAdaptationAsset>(FakeAdaptationAsset::Content{
          .weight = 42,
      }));

  // Build a manifest where two base model recipes share `base_asset` and an
  // adaptation targets one of those recipes.
  ManifestBuilder builder;
  builder.Add(base_asset.asset_id,
              OnDemandComponent(base_asset.public_key, base_asset.version));
  builder.Add(ready_adapt_asset.asset_id,
              OnDemandComponent(ready_adapt_asset.public_key,
                                ready_adapt_asset.version));

  builder.Add("base_recipe_1",
              BaseModelRecipe(
                  FileReference(base_asset.asset_id, "weights.bin"),
                  BaseModelRecipeArgs(
                      proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                      proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY,
                      {}, 100)));
  builder.Add(
      "base_recipe_2",
      BaseModelRecipe(
          FileReference(base_asset.asset_id, "weights.bin"),
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE, {},
              100)));

  builder.Add("ready_adapt_recipe",
              AdaptationRecipe("base_recipe_2",
                               FileReference(ready_adapt_asset.asset_id,
                                             "adaptation_weights.bin")));

  builder.Add(
      "base_1_solution",
      SolutionRecipe("base_recipe_1", FileReference("manifest", "config.pb")));
  builder.Add("ready_adapt_solution",
              SolutionRecipe("ready_adapt_recipe",
                             FileReference("manifest", "config.pb")));

  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "prompt_api"},
              "base_1_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "compose"},
              "ready_adapt_solution");

  auto manifest_component =
      std::make_unique<ManifestComponentDirectory>(builder.Build());
  manifest_component->Add("config.pb", proto::SolutionConfig());
  component_state_.UpdateManifest(std::move(manifest_component));

  usage_tracker_.RaisePriority("prompt_api",
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority("compose",
                               UsageTracker::Priority::kUserBlocking);

  Startup();
  EXPECT_TRUE(
      component_state_.WaitForRegistration(base_asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.WaitForRegistration(
      ready_adapt_asset.ToInstallTarget()));

  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
  manifest_broker_state_->GetModels(OnDeviceModelControl::ModelSet::kAll,
                                    future.GetCallback());
  std::vector<OnDeviceModelControl::ModelInfo> models = future.Take();

  ASSERT_EQ(models.size(), 1u);
  EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
  EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
  EXPECT_EQ(models[0].category, OnDeviceModelCategory::kGeneralPurpose);
  EXPECT_EQ(models[0].display_name, "Gemma 4");
  EXPECT_GT(models[0].size_bytes, 0u);
}

TEST_F(ManifestAssetManagerTest, GetModelsReadsManifestModelIdAndUiMetadata) {
  DummyAsset visible_asset =
      DummyAsset::For("proofreader").WithAssetId("custom_proofreader_asset");
  DummyAsset hidden_asset =
      DummyAsset::For("compose").WithAssetId("custom_hidden_gemma_asset");
  DummyAsset future_enum_asset =
      DummyAsset::For("prompt_api").WithAssetId("nano_v3_gpu_component");

  MakeAssetInstallable(visible_asset);
  MakeAssetInstallable(hidden_asset);
  MakeAssetInstallable(future_enum_asset);

  ManifestBuilder builder;
  builder.Add(
      visible_asset.asset_id,
      OnDemandComponent(
          visible_asset.public_key, visible_asset.version,
          proto::MODEL_ID_PROOFREADER_SMALL_EXPERT,
          ModelUiMetadata(proto::MODEL_CATEGORY_PROOFREADING, "Gemma 197M")));
  // Explicit model_id without ui_metadata means hidden.
  builder.Add(hidden_asset.asset_id,
              OnDemandComponent(hidden_asset.public_key, hidden_asset.version,
                                proto::MODEL_ID_GEMMA_4));
  // An unrecognized future open-enum model_id must resolve to kUnknown rather
  // than falling back to legacy asset_id string matching.
  builder.Add(
      future_enum_asset.asset_id,
      OnDemandComponent(
          future_enum_asset.public_key, future_enum_asset.version,
          static_cast<proto::ModelId>(999),
          ModelUiMetadata(proto::MODEL_CATEGORY_GENERAL_PURPOSE, "Future")));

  builder.Add(
      "visible_recipe",
      BaseModelRecipe(
          FileReference(visible_asset.asset_id, "weights.bin"),
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE, {},
              100)));
  builder.Add("hidden_recipe",
              BaseModelRecipe(
                  FileReference(hidden_asset.asset_id, "weights.bin"),
                  BaseModelRecipeArgs(
                      proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                      proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY,
                      {}, 100)));
  builder.Add("future_enum_recipe",
              BaseModelRecipe(
                  FileReference(future_enum_asset.asset_id, "weights.bin"),
                  BaseModelRecipeArgs(
                      proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                      proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY,
                      {}, 100)));

  builder.Add(
      "visible_solution",
      SolutionRecipe("visible_recipe", FileReference("manifest", "config.pb")));
  builder.Add(
      "hidden_solution",
      SolutionRecipe("hidden_recipe", FileReference("manifest", "config.pb")));
  builder.Add("future_enum_solution",
              SolutionRecipe("future_enum_recipe",
                             FileReference("manifest", "config.pb")));

  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "proofreader"},
              "visible_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "compose"},
              "hidden_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "prompt_api"},
              "future_enum_solution");

  auto manifest_component =
      std::make_unique<ManifestComponentDirectory>(builder.Build());
  manifest_component->Add("config.pb", proto::SolutionConfig());
  component_state_.UpdateManifest(std::move(manifest_component));

  usage_tracker_.RaisePriority("proofreader",
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority("compose",
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority("prompt_api",
                               UsageTracker::Priority::kUserBlocking);

  base::HistogramTester histogram_tester;
  Startup();
  EXPECT_TRUE(
      component_state_.WaitForRegistration(visible_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(hidden_asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.WaitForRegistration(
      future_enum_asset.ToInstallTarget()));

  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
  manifest_broker_state_->GetModels(OnDeviceModelControl::ModelSet::kAll,
                                    future.GetCallback());
  std::vector<OnDeviceModelControl::ModelInfo> models = future.Take();

  EXPECT_THAT(models,
              testing::ElementsAre(testing::AllOf(
                  testing::Field(&OnDeviceModelControl::ModelInfo::base_model,
                                 OnDeviceBaseModel::kProofreaderSmallExpert),
                  testing::Field(&OnDeviceModelControl::ModelInfo::status,
                                 OnDeviceModelControl::ModelStatus::kReady),
                  testing::Field(&OnDeviceModelControl::ModelInfo::category,
                                 OnDeviceModelCategory::kProofreading),
                  testing::Field(&OnDeviceModelControl::ModelInfo::display_name,
                                 "Gemma 197M"))));

  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.OnDeviceModel.InstalledModel",
      OnDeviceBaseModel::kProofreaderSmallExpert, 1);
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.OnDeviceModel.InstalledModel",
      OnDeviceBaseModel::kGemma4, 1);
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.OnDeviceModel.InstalledModel",
      OnDeviceBaseModel::kUnknown, 1);
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.OnDeviceModel.InstalledModel",
      OnDeviceBaseModel::kV3NanoGpu, 0);

  // Update attempt telemetry uses the manifest `model_id` rather than the
  // arbitrary `asset_id`.
  component_state_.SendUpdateEvent(visible_asset.public_key,
                                   update_client::ComponentState::kUpToDate);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUpdateAttemptOutcome."
      "ProofreaderSmallExpert",
      ManifestAssetManager::UpdateAttemptOutcome::kUpToDate, 1);

  // Uninstalling hidden capabilities (missing `ui_metadata`) is ignored.
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(component_state_.WasUninstallRequested(hidden_asset.public_key));
  manifest_broker_state_->UninstallCapability(
      OnDeviceBaseModel::kProofreaderSmallExpert);
  EXPECT_TRUE(component_state_.WaitForUninstall(visible_asset.public_key));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason."
      "ProofreaderSmallExpert",
      Manifest::UninstallReason::kUserRequested, 1);

  // Reinstalling the visible capability works via manifest metadata.
  manifest_broker_state_->InstallCapability(
      OnDeviceBaseModel::kProofreaderSmallExpert);
  EXPECT_TRUE(
      component_state_.WaitForRegistration(visible_asset.ToInstallTarget()));
}

TEST_F(ManifestAssetManagerTest, IsModelEnabledGatesDownloadableOnly) {
  DummyAsset nano_asset =
      DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
  DummyAsset proofreader_asset =
      DummyAsset::For("proofreader").WithAssetId("custom_proofreader_asset");

  MakeAssetInstallable(nano_asset);
  MakeAssetInstallable(proofreader_asset);

  ManifestBuilder builder;
  builder.Add(
      nano_asset.asset_id,
      OnDemandComponent(nano_asset.public_key, nano_asset.version,
                        proto::MODEL_ID_V3_NANO_GPU,
                        ModelUiMetadata(proto::MODEL_CATEGORY_GENERAL_PURPOSE,
                                        "Gemini Nano")));
  builder.Add(
      proofreader_asset.asset_id,
      OnDemandComponent(
          proofreader_asset.public_key, proofreader_asset.version,
          proto::MODEL_ID_PROOFREADER_SMALL_EXPERT,
          ModelUiMetadata(proto::MODEL_CATEGORY_PROOFREADING, "Gemma 197M")));

  builder.Add("nano_recipe",
              BaseModelRecipe(
                  FileReference(nano_asset.asset_id, "weights.bin"),
                  BaseModelRecipeArgs(
                      proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                      proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY,
                      {}, 100)));
  builder.Add(
      "proofreader_recipe",
      BaseModelRecipe(
          FileReference(proofreader_asset.asset_id, "weights.bin"),
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE, {},
              100)));
  builder.Add(
      "nano_solution",
      SolutionRecipe("nano_recipe", FileReference("manifest", "config.pb")));
  builder.Add("proofreader_solution",
              SolutionRecipe("proofreader_recipe",
                             FileReference("manifest", "config.pb")));
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "compose"},
              "nano_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "proofreader"},
              "proofreader_solution");

  auto manifest_component =
      std::make_unique<ManifestComponentDirectory>(builder.Build());
  manifest_component->Add("config.pb", proto::SolutionConfig());
  component_state_.UpdateManifest(std::move(manifest_component));

  usage_tracker_.RaisePriority("compose",
                               UsageTracker::Priority::kUserBlocking);

  bool proofreading_enabled = false;
  int predicate_calls = 0;
  Startup(base::BindRepeating(
      [](bool* proofreading_enabled, int* predicate_calls, OnDeviceBaseModel,
         OnDeviceModelCategory category) {
        ++(*predicate_calls);
        return category != OnDeviceModelCategory::kProofreading ||
               *proofreading_enabled;
      },
      base::Unretained(&proofreading_enabled),
      base::Unretained(&predicate_calls)));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(nano_asset.ToInstallTarget()));

  // Proofreading is `kDownloadable` and disabled by the predicate: hidden from
  // `GetModels(kAll)` / `GetModelStatus(kAll, ...)` and `InstallCapability()`
  // is a no-op.
  {
    predicate_calls = 0;
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    manifest_broker_state_->GetModels(OnDeviceModelControl::ModelSet::kAll,
                                      future.GetCallback());
    EXPECT_THAT(future.Take(), testing::ElementsAre(testing::Field(
                                   &OnDeviceModelControl::ModelInfo::base_model,
                                   OnDeviceBaseModel::kV3NanoGpu)));
    // Only the `kDownloadable` model consults `is_model_enabled`.
    EXPECT_EQ(predicate_calls, 1);
    EXPECT_EQ(manifest_broker_state_->GetModelStatus(
                  OnDeviceModelControl::ModelSet::kAll,
                  OnDeviceBaseModel::kProofreaderSmallExpert),
              std::nullopt);
  }
  manifest_broker_state_->InstallCapability(
      OnDeviceBaseModel::kProofreaderSmallExpert);
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(component_state_.IsRegistered(proofreader_asset.public_key));

  // Enabling proofreading exposes it in `GetModels(kAll)` /
  // `GetModelStatus(kAll, ...)` and allows `InstallCapability()`, while
  // `kInstalledOrInProgress` still omits it without invoking
  // `is_model_enabled`.
  proofreading_enabled = true;
  {
    predicate_calls = 0;
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    manifest_broker_state_->GetModels(
        OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
        future.GetCallback());
    EXPECT_THAT(future.Take(), testing::ElementsAre(testing::Field(
                                   &OnDeviceModelControl::ModelInfo::base_model,
                                   OnDeviceBaseModel::kV3NanoGpu)));
    EXPECT_EQ(manifest_broker_state_->GetModelStatus(
                  OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
                  OnDeviceBaseModel::kProofreaderSmallExpert),
              std::nullopt);
    EXPECT_EQ(predicate_calls, 0);
  }
  {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    manifest_broker_state_->GetModels(OnDeviceModelControl::ModelSet::kAll,
                                      future.GetCallback());
    EXPECT_THAT(
        future.Take(),
        testing::UnorderedElementsAre(
            testing::Field(&OnDeviceModelControl::ModelInfo::base_model,
                           OnDeviceBaseModel::kV3NanoGpu),
            testing::Field(&OnDeviceModelControl::ModelInfo::base_model,
                           OnDeviceBaseModel::kProofreaderSmallExpert)));
    EXPECT_EQ(manifest_broker_state_->GetModelStatus(
                  OnDeviceModelControl::ModelSet::kAll,
                  OnDeviceBaseModel::kProofreaderSmallExpert),
              OnDeviceModelControl::ModelStatus::kDownloadable);
  }
  manifest_broker_state_->InstallCapability(
      OnDeviceBaseModel::kProofreaderSmallExpert);
  EXPECT_TRUE(component_state_.WaitForRegistration(
      proofreader_asset.ToInstallTarget()));

  // Once installed (`kReady`), disabling proofreading must NOT hide the model
  // or block `UninstallCapability()`.
  proofreading_enabled = false;
  predicate_calls = 0;
  {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    manifest_broker_state_->GetModels(OnDeviceModelControl::ModelSet::kAll,
                                      future.GetCallback());
    EXPECT_THAT(
        future.Take(),
        testing::UnorderedElementsAre(
            testing::Field(&OnDeviceModelControl::ModelInfo::base_model,
                           OnDeviceBaseModel::kV3NanoGpu),
            testing::Field(&OnDeviceModelControl::ModelInfo::base_model,
                           OnDeviceBaseModel::kProofreaderSmallExpert)));
  }
  EXPECT_EQ(manifest_broker_state_->GetModelStatus(
                OnDeviceModelControl::ModelSet::kAll,
                OnDeviceBaseModel::kProofreaderSmallExpert),
            OnDeviceModelControl::ModelStatus::kReady);
  EXPECT_EQ(manifest_broker_state_->GetModelStatus(
                OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
                OnDeviceBaseModel::kProofreaderSmallExpert),
            OnDeviceModelControl::ModelStatus::kReady);
  EXPECT_EQ(predicate_calls, 0);

  manifest_broker_state_->UninstallCapability(
      OnDeviceBaseModel::kProofreaderSmallExpert);
  EXPECT_TRUE(component_state_.WaitForUninstall(proofreader_asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       InProgressModelsVisibleWhenIsModelEnabledReturnsFalse) {
  DummyAsset updating_asset =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  DummyAsset downloading_asset =
      DummyAsset::For("prompt_api").WithAssetId("nano_v3_cpu_component");

  usage_tracker_.RaisePriority(updating_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(downloading_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);

  MakeAssetInstallable(updating_asset);
  UpdateManifest(DummyManifest().Add(updating_asset).Add(downloading_asset));

  int predicate_calls = 0;
  Startup(base::BindRepeating(
      [](int* predicate_calls, OnDeviceBaseModel, OnDeviceModelCategory) {
        ++(*predicate_calls);
        return false;
      },
      base::Unretained(&predicate_calls)));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(updating_asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.WaitForRegistration(
      downloading_asset.ToInstallTarget()));

  // Transition `downloading_asset` to `kDownloading` and `updating_asset` to
  // `kUpdating`.
  component_state_.UpdateDownloadProgress(downloading_asset.public_key, 100,
                                          1000);
  DummyAsset updating_asset_v2 = updating_asset.WithVersion("2.0");
  UpdateManifest(DummyManifest().Add(updating_asset_v2).Add(downloading_asset));
  EXPECT_TRUE(component_state_.WaitForRegistration(
      updating_asset_v2.ToInstallTarget()));
  component_state_.UpdateDownloadProgress(updating_asset_v2.public_key, 100,
                                          1000);

  predicate_calls = 0;
  for (auto model_set :
       {OnDeviceModelControl::ModelSet::kAll,
        OnDeviceModelControl::ModelSet::kInstalledOrInProgress}) {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    manifest_broker_state_->GetModels(model_set, future.GetCallback());
    EXPECT_THAT(
        future.Take(),
        testing::UnorderedElementsAre(
            testing::AllOf(
                testing::Field(&OnDeviceModelControl::ModelInfo::base_model,
                               OnDeviceBaseModel::kV3NanoCpu),
                testing::Field(
                    &OnDeviceModelControl::ModelInfo::status,
                    OnDeviceModelControl::ModelStatus::kDownloading)),
            testing::AllOf(
                testing::Field(&OnDeviceModelControl::ModelInfo::base_model,
                               OnDeviceBaseModel::kGemma4),
                testing::Field(&OnDeviceModelControl::ModelInfo::status,
                               OnDeviceModelControl::ModelStatus::kUpdating))));
    EXPECT_EQ(manifest_broker_state_->GetModelStatus(
                  model_set, OnDeviceBaseModel::kV3NanoCpu),
              OnDeviceModelControl::ModelStatus::kDownloading);
    EXPECT_EQ(manifest_broker_state_->GetModelStatus(
                  model_set, OnDeviceBaseModel::kGemma4),
              OnDeviceModelControl::ModelStatus::kUpdating);
  }
  EXPECT_EQ(predicate_calls, 0);
}

TEST_F(ManifestAssetManagerTest, GetModelStatusRespectsIsModelEnabled) {
  ScenarioBuilder(component_state_)
      .AddBaseModel("gemma4_component")
      .AddUnsafeSolution("test", "gemma4_component")
      .Finish();
  bool model_enabled = false;
  int predicate_calls = 0;
  Startup(base::BindRepeating(
      [](bool* model_enabled, int* predicate_calls, OnDeviceBaseModel,
         OnDeviceModelCategory) {
        ++(*predicate_calls);
        return *model_enabled;
      },
      base::Unretained(&model_enabled), base::Unretained(&predicate_calls)));

  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
  manifest_broker_state_->GetModels(OnDeviceModelControl::ModelSet::kAll,
                                    future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_EQ(
      manifest_broker_state_->GetModelStatus(
          OnDeviceModelControl::ModelSet::kAll, OnDeviceBaseModel::kGemma4),
      std::nullopt);

  model_enabled = true;
  EXPECT_EQ(
      manifest_broker_state_->GetModelStatus(
          OnDeviceModelControl::ModelSet::kAll, OnDeviceBaseModel::kGemma4),
      OnDeviceModelControl::ModelStatus::kDownloadable);

  predicate_calls = 0;
  EXPECT_EQ(manifest_broker_state_->GetModelStatus(
                OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
                OnDeviceBaseModel::kGemma4),
            std::nullopt);
  EXPECT_EQ(predicate_calls, 0);
}

class TestModelControlObserver : public OnDeviceModelControl::Observer {
 public:
  // OnDeviceModelControl::Observer:
  void OnModelInstalled(OnDeviceBaseModel base_model) override {
    installed_events_.push_back(base_model);
  }
  void OnModelUninstalled(OnDeviceBaseModel base_model) override {
    uninstalled_events_.push_back(base_model);
  }

  std::vector<OnDeviceBaseModel> installed_events_;
  std::vector<OnDeviceBaseModel> uninstalled_events_;
};

TEST_F(ManifestAssetManagerTest, ModelInstallStateAndObserverEvents) {
  using ModelInstallState = OnDeviceModelControl::ModelInstallState;

  DummyAsset gemma4 =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  usage_tracker_.RaisePriority(gemma4.use_case,
                               UsageTracker::Priority::kUserBlocking);
  UpdateManifest(DummyManifest().Add(gemma4));

  // Restart or uninstall mid-download keeps `kNeverInstalled` silently.
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(gemma4.ToInstallTarget()));
  SimulateShutdown();
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(gemma4.ToInstallTarget()));
  EXPECT_EQ(
      ModelInstallState::kNeverInstalled,
      manifest_broker_state_->GetModelInstallState(OnDeviceBaseModel::kGemma4));

  TestModelControlObserver observer;
  base::ScopedObservation<OnDeviceModelControl, OnDeviceModelControl::Observer>
      observation(&observer);
  observation.Observe(manifest_broker_state_.get());

  manifest_broker_state_->SetUseCaseRequested(gemma4.use_case, false);
  EXPECT_TRUE(component_state_.WaitForUninstall(gemma4.public_key));
  task_environment_.RunUntilIdle();
  EXPECT_EQ(
      ModelInstallState::kNeverInstalled,
      manifest_broker_state_->GetModelInstallState(OnDeviceBaseModel::kGemma4));
  EXPECT_THAT(observer.uninstalled_events_, testing::IsEmpty());

  // Completing a fresh download records `kInstalled` and notifies observers.
  manifest_broker_state_->SetUseCaseRequested(gemma4.use_case, true);
  MakeAssetInstallable(gemma4);
  base::WeakPtr<ModelClient> client =
      WaitForClient(mojom::OnDeviceFeature::kCompose);
  ASSERT_TRUE(client);
  EXPECT_EQ(
      ModelInstallState::kInstalled,
      manifest_broker_state_->GetModelInstallState(OnDeviceBaseModel::kGemma4));
  EXPECT_THAT(observer.installed_events_,
              testing::ElementsAre(OnDeviceBaseModel::kGemma4));

  // Version updates of an installed model do not fire `OnModelInstalled()`.
  observer.installed_events_.clear();
  DummyAsset gemma4_v2 = DummyAsset::For("compose")
                             .WithAssetId("gemma4_component")
                             .WithVersion("2.0.0.0");
  MakeAssetsInstallable(DummyManifest().Add(gemma4_v2));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(gemma4_v2.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !client; }));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  EXPECT_EQ(
      ModelInstallState::kInstalled,
      manifest_broker_state_->GetModelInstallState(OnDeviceBaseModel::kGemma4));
  EXPECT_THAT(observer.installed_events_, testing::IsEmpty());

  // Active entries missing `install_state` infer `kInstalled` silently.
  observation.Reset();
  local_state_.local_state().SetDict(
      model_execution::prefs::localstate::kManifestAssetLedger,
      base::DictValue().Set(gemma4_v2.public_key,
                            base::DictValue()
                                .Set("asset_id", gemma4_v2.asset_id)
                                .Set("requested_version", gemma4_v2.version)));
  EXPECT_EQ(
      ModelInstallState::kInstalled,
      manifest_broker_state_->GetModelInstallState(OnDeviceBaseModel::kGemma4));
  SimulateShutdown();
  Startup();
  observation.Observe(manifest_broker_state_.get());
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  EXPECT_EQ(
      ModelInstallState::kInstalled,
      manifest_broker_state_->GetModelInstallState(OnDeviceBaseModel::kGemma4));
  EXPECT_THAT(observer.installed_events_, testing::IsEmpty());

  // Retiring an installed model records `kUninstalledObsolete` and notifies.
  UpdateManifest(DummyManifest());
  EXPECT_TRUE(component_state_.WaitForUninstall(gemma4_v2.public_key));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !observer.uninstalled_events_.empty(); }));
  EXPECT_EQ(
      ModelInstallState::kUninstalledObsolete,
      manifest_broker_state_->GetModelInstallState(OnDeviceBaseModel::kGemma4));
  EXPECT_THAT(observer.uninstalled_events_,
              testing::ElementsAre(OnDeviceBaseModel::kGemma4));
  observation.Reset();
  SimulateShutdown();
  Startup();
  EXPECT_EQ(
      ModelInstallState::kUninstalledObsolete,
      manifest_broker_state_->GetModelInstallState(OnDeviceBaseModel::kGemma4));

  // Reinstalling and then deleting by user request records `kUninstalled`.
  MakeAssetsInstallable(DummyManifest().Add(gemma4_v2));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  EXPECT_EQ(
      ModelInstallState::kInstalled,
      manifest_broker_state_->GetModelInstallState(OnDeviceBaseModel::kGemma4));
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);
  EXPECT_TRUE(component_state_.WaitForUninstall(gemma4_v2.public_key));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetModelInstallState(
               OnDeviceBaseModel::kGemma4) == ModelInstallState::kUninstalled;
  }));
}

TEST_F(ManifestAssetManagerTest,
       ModelsChangedCallbackEmitsOnInstallAndVersionUpdate) {
  DummyAsset gemma4_v1 = DummyAsset::For("compose")
                             .WithAssetId("gemma4_component")
                             .WithVersion("1.0.0.0");
  UpdateManifest(DummyManifest().Add(gemma4_v1));
  Startup();

  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
  }

  TestModelControlObserver observer;
  base::ScopedObservation<OnDeviceModelControl, OnDeviceModelControl::Observer>
      observation(&observer);
  observation.Observe(manifest_broker_state_.get());

  int models_changed_count = 0;
  base::CallbackListSubscription subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++models_changed_count; }));

  // Subscribing after initialization does not replay a notification.
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  // Starting registration before the component updater reports download state
  // keeps `kDownloadable` and does not notify, even if `GetModels()` is called
  // while registration is in flight.
  component_state_.SetDeferRegistrationCallbacks(true);
  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v1.ToInstallTarget()));
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
  }
  component_state_.SetDeferRegistrationCallbacks(false);
  component_state_.RunPendingRegistrations();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(gemma4_v1.public_key);
  }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  // Initial install completion (`kDownloadable -> kReady`) notifies once.
  MakeAssetInstallable(gemma4_v1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 1);
  EXPECT_THAT(observer.installed_events_,
              testing::ElementsAre(OnDeviceBaseModel::kGemma4));
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
  }

  // Bump manifest to v2 (not yet installable) and wait for `(kReady, v1_dir)`
  // to settle; without a mid-registration `GetModels()` pull, no notification
  // is emitted because the visible snapshot is unchanged.
  DummyAsset gemma4_v2 = gemma4_v1.WithVersion("2.0.0.0");
  UpdateManifest(DummyManifest().Add(gemma4_v2));
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v2.ToInstallTarget()));
  task_environment_.FastForwardBy(base::TimeDelta());
  {
    auto assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    ASSERT_EQ(assets[0]->version, "2.0.0.0");
    ASSERT_NE(assets[0]->state, mojom::BrokerAssetState::kRegistering);
  }
  EXPECT_EQ(models_changed_count, 1);

  // Version update completion (new `install_dir`) notifies even though status
  // stays `kReady` and `OnModelInstalled()` does not fire.
  models_changed_count = 0;
  observer.installed_events_.clear();
  MakeAssetInstallable(gemma4_v2);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 1);
  EXPECT_THAT(observer.installed_events_, testing::IsEmpty());
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
  }

  // Dropping the last subscription resets the cached baseline: uninstalling
  // while unobserved is not replayed on re-subscribe, and re-installing
  // afterward notifies because the baseline was re-seeded to `kDownloadable`.
  subscription = {};
  models_changed_count = 0;
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(component_state_.WaitForUninstall(gemma4_v2.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));

  subscription = manifest_broker_state_->AddModelsChangedCallback(
      OnDeviceModelControl::ModelSet::kAll,
      base::BindLambdaForTesting([&]() { ++models_changed_count; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v2.ToInstallTarget()));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 1);
}

TEST_F(ManifestAssetManagerTest, ModelsChangedCallbackWithMultipleSubscribers) {
  DummyAsset gemma4 =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  UpdateManifest(DummyManifest().Add(gemma4));
  Startup();
  ASSERT_EQ(GetModels().size(), 1u);
  task_environment_.FastForwardBy(base::TimeDelta());

  int first_count = 0;
  base::CallbackListSubscription first_subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++first_count; }));

  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(component_state_.WaitForRegistration(gemma4.ToInstallTarget()));
  MakeAssetInstallable(gemma4);
  ASSERT_TRUE(base::test::RunUntil([&]() { return first_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());

  // A second subscriber joins while the first is still active: no spurious
  // replay, and both receive subsequent transitions.
  int second_count = 0;
  base::CallbackListSubscription second_subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++second_count; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(first_count, 1);
  EXPECT_EQ(second_count, 0);

  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return first_count == 2 && second_count == 1; }));
  ASSERT_TRUE(component_state_.WaitForUninstall(gemma4.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(first_count, 2);
  EXPECT_EQ(second_count, 1);

  // Removing the second subscriber leaves the first subscriber active;
  // re-subscribing later sees only subsequent transitions.
  second_subscription = {};
  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(component_state_.WaitForRegistration(gemma4.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() { return first_count == 3; }));
  task_environment_.FastForwardBy(base::TimeDelta());

  second_count = 0;
  second_subscription = manifest_broker_state_->AddModelsChangedCallback(
      OnDeviceModelControl::ModelSet::kAll,
      base::BindLambdaForTesting([&]() { ++second_count; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(second_count, 0);

  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return first_count == 4 && second_count == 1; }));
  ASSERT_TRUE(component_state_.WaitForUninstall(gemma4.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(first_count, 4);
  EXPECT_EQ(second_count, 1);

  // Removing the last remaining subscriber resets the baseline so an
  // unobserved install is not replayed on re-subscribe, and the next
  // transition notifies normally.
  first_subscription = {};
  second_subscription = {};
  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(component_state_.WaitForRegistration(gemma4.ToInstallTarget()));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  task_environment_.FastForwardBy(base::TimeDelta());

  int third_count = 0;
  base::CallbackListSubscription third_subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++third_count; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(third_count, 0);

  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(base::test::RunUntil([&]() { return third_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(third_count, 1);
}

TEST_F(
    ManifestAssetManagerTest,
    ModelsChangedCallbackManifestVersionBumpSuppressesTransientAndHealsAfterInit) {
  DummyAsset gemma4_v1 = DummyAsset::For("compose")
                             .WithAssetId("gemma4_component")
                             .WithVersion("1.0.0.0");
  usage_tracker_.RaisePriority(gemma4_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(gemma4_v1));
  Startup();
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));

  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
  }

  int models_changed_count = 0;
  base::CallbackListSubscription subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++models_changed_count; }));

  // 1. A no-op manifest update (same models and versions) does not notify.
  UpdateManifest(DummyManifest().Add(gemma4_v1));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  // 2. A `v1 -> v2` manifest bump without any mid-registration `GetModels()`
  // pull suppresses notifications during `SetRegistering()` and stays silent
  // once `(kReady, v1_dir)` settles unchanged.
  component_state_.SetDeferRegistrationCallbacks(true);
  DummyAsset gemma4_v2 = gemma4_v1.WithVersion("2.0.0.0");
  UpdateManifest(DummyManifest().Add(gemma4_v2));
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v2.ToInstallTarget()));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  component_state_.SetDeferRegistrationCallbacks(false);
  component_state_.RunPendingRegistrations();
  task_environment_.FastForwardBy(base::TimeDelta());
  {
    auto assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    ASSERT_EQ(assets[0]->version, "2.0.0.0");
    ASSERT_NE(assets[0]->state, mojom::BrokerAssetState::kRegistering);
  }
  EXPECT_EQ(models_changed_count, 0);

  // 3. Pause registration callbacks to observe the `SetRegistering()` window of
  // a `v2 -> v3` manifest bump (with v3 not yet installable) when a caller
  // pulls `GetModels()` mid-registration.
  component_state_.SetDeferRegistrationCallbacks(true);
  DummyAsset gemma4_v3 = gemma4_v1.WithVersion("3.0.0.0");
  UpdateManifest(DummyManifest().Add(gemma4_v3));
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v3.ToInstallTarget()));
  task_environment_.FastForwardBy(base::TimeDelta());

  // Notifications are suppressed while `SetRegistering()` is in flight, even
  // though a concurrent `GetModels()` pull observes transient `kDownloadable`.
  EXPECT_EQ(models_changed_count, 0);
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
  }
  EXPECT_EQ(models_changed_count, 0);

  // Because `GetModels()` observed transient state during `SetRegistering()`,
  // once `(kReady, v1_dir)` settles the callback fires to heal the caller even
  // though `(kReady, v1_dir)` matches the pre-bump state.
  component_state_.SetDeferRegistrationCallbacks(false);
  component_state_.RunPendingRegistrations();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 1);
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_GT(models[0].size_bytes, 0u);
  }
}

TEST_F(ManifestAssetManagerTest,
       ModelsChangedCallbackManifestUpdateDuringInFlightRegistration) {
  DummyAsset gemma4_v1 = DummyAsset::For("compose")
                             .WithAssetId("gemma4_component")
                             .WithVersion("1.0.0.0");
  usage_tracker_.RaisePriority(gemma4_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(gemma4_v1));
  Startup();
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  task_environment_.FastForwardBy(base::TimeDelta());

  int models_changed_count = 0;
  base::CallbackListSubscription subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++models_changed_count; }));

  // Start registering `v2` (not yet installable) and pause registration
  // callbacks.
  component_state_.SetDeferRegistrationCallbacks(true);
  DummyAsset gemma4_v2 = gemma4_v1.WithVersion("2.0.0.0");
  UpdateManifest(DummyManifest().Add(gemma4_v2));
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v2.ToInstallTarget()));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  // While `v2` is still registering, deliver a newer manifest targeting `v3`.
  DummyAsset gemma4_v3 = gemma4_v1.WithVersion("3.0.0.0");
  UpdateManifest(DummyManifest().Add(gemma4_v3));
  task_environment_.FastForwardBy(base::TimeDelta());
  {
    auto assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    ASSERT_EQ(assets[0]->version, "3.0.0.0");
  }
  EXPECT_EQ(models_changed_count, 0);

  // Completing `v2`'s registration finishes `v3`'s solution factory init and
  // immediately starts registering `v3` (`SetRegistering("3.0.0.0")`).
  // Notifications must stay suppressed while `v3` is still registering instead
  // of emitting transient `kDownloadable`.
  component_state_.RunPendingRegistrations();
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v3.ToInstallTarget()));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  // Once `v3` registration completes and `(kReady, v1_dir)` settles (with no
  // mid-registration `GetModels()` pull), no notification fires because the
  // visible snapshot is unchanged.
  component_state_.SetDeferRegistrationCallbacks(false);
  component_state_.RunPendingRegistrations();
  task_environment_.FastForwardBy(base::TimeDelta());
  {
    auto assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    ASSERT_EQ(assets[0]->version, "3.0.0.0");
    ASSERT_NE(assets[0]->state, mojom::BrokerAssetState::kRegistering);
  }
  EXPECT_EQ(models_changed_count, 0);
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_GT(models[0].size_bytes, 0u);
  }

  // Subsequent actual changes (installing `v3`) still notify normally.
  MakeAssetInstallable(gemma4_v3);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 1);
}

TEST_F(ManifestAssetManagerTest,
       ModelsChangedCallbackEmitsOnEvictionPrefChangeViaUpdateRegistrations) {
  base::test::ScopedFeatureList eviction_feature;
  eviction_feature.InitAndEnableFeature(kOnDeviceModelEviction);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::
          kOnDeviceAiAutoRemoveUnusedModelsEnabled,
      false);

  DummyAsset gemma4 =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  usage_tracker_.RaisePriority(gemma4.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(gemma4));
  Startup();
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));

  // Advance past the retention period and restart so `gemma4` starts at
  // `kEvictable` priority while auto-removal is disabled (retained as
  // `kReady`).
  task_environment_.FastForwardBy(base::Days(46));
  SimulateShutdown();
  Startup();
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  task_environment_.FastForwardBy(base::TimeDelta());

  int models_changed_count = 0;
  base::CallbackListSubscription subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++models_changed_count; }));

  // Enabling auto-removal invokes `UpdateRegistrations()` directly via
  // `PrefChangeRegistrar` (without `RecomputeAssetPriorities()`), marking
  // `gemma4` as `kUninstalling` and notifying before the delayed
  // `UninstallComponent()` / `OnAssetUninstalled()` runs.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::
          kOnDeviceAiAutoRemoveUnusedModelsEnabled,
      true);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(component_state_.WasUninstallRequested(gemma4.public_key));
  EXPECT_EQ(models_changed_count, 1);
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
  }

  // Completing the delayed uninstall does not emit a duplicate notification.
  ASSERT_TRUE(component_state_.WaitForUninstall(gemma4.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(models_changed_count, 1);
}

TEST_F(ManifestAssetManagerTest,
       ModelsChangedCallbackEmitsOnUninstallTransitions) {
  DummyAsset gemma4 =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  DummyAsset nano =
      DummyAsset::For("test").WithAssetId("nano_v3_gpu_component");
  usage_tracker_.RaisePriority(gemma4.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(nano.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(gemma4).Add(nano));
  Startup();
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kTest));

  TestModelControlObserver observer;
  base::ScopedObservation<OnDeviceModelControl, OnDeviceModelControl::Observer>
      observation(&observer);
  observation.Observe(manifest_broker_state_.get());

  int models_changed_count = 0;
  base::CallbackListSubscription subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++models_changed_count; }));

  // 1. `UninstallCapability()` with stale disk space (> 10s) and deferred disk
  // evaluation immediately notifies via `RecomputeAssetPriorities()`, and does
  // not duplicate on delayed uninstall.
  task_environment_.FastForwardBy(kDiskSpaceFreshnessThreshold +
                                  base::Seconds(1));
  component_state_.SetDeferDiskSpaceCallbacks(true);
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 2u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kV3NanoGpu);
    EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_EQ(models[1].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[1].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
  }

  component_state_.SetDeferDiskSpaceCallbacks(false);
  component_state_.RunPendingDiskSpaceCallbacks();
  ASSERT_TRUE(component_state_.WaitForUninstall(gemma4.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(models_changed_count, 1);
  EXPECT_THAT(observer.uninstalled_events_,
              testing::ElementsAre(OnDeviceBaseModel::kGemma4));

  // 2. `UninstallModels()` coalesces multi-model removal into a single
  // notification and does not duplicate on completion.
  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(component_state_.WaitForRegistration(gemma4.ToInstallTarget()));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  task_environment_.FastForwardBy(base::TimeDelta());

  models_changed_count = 0;
  manifest_broker_state_->UninstallModels();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 2u);
    EXPECT_EQ(models[0].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
    EXPECT_EQ(models[1].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
  }
  ASSERT_TRUE(component_state_.WaitForUninstall(gemma4.public_key));
  ASSERT_TRUE(component_state_.WaitForUninstall(nano.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(models_changed_count, 1);

  // 3. `SimulateExternalUninstall()` notifies even with stale disk space
  // (where `UpdateRegistrations()` early-returns).
  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(component_state_.WaitForRegistration(gemma4.ToInstallTarget()));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  task_environment_.FastForwardBy(base::TimeDelta());

  models_changed_count = 0;
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  task_environment_.FastForwardBy(kDiskSpaceFreshnessThreshold +
                                  base::Seconds(1));
  component_state_.SetDeferDiskSpaceCallbacks(true);
  component_state_.SimulateExternalUninstall(gemma4.public_key);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  {
    auto models = GetModels();
    ASSERT_EQ(models.size(), 2u);
    EXPECT_EQ(models[1].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[1].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
  }
  component_state_.SetDeferDiskSpaceCallbacks(false);
  component_state_.RunPendingDiskSpaceCallbacks();
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 1);
}

TEST_F(ManifestAssetManagerTest,
       ModelsChangedCallbackEmitsOnUninstallManifestTransition) {
  DummyAsset gemma4 =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  usage_tracker_.RaisePriority(gemma4.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(gemma4));
  Startup();
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));

  int models_changed_count = 0;
  base::CallbackListSubscription subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++models_changed_count; }));

  // Turning off `kOnDeviceAiUserSettingsEnabled` switches to an uninstall
  // manifest and notifies once.
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  EXPECT_TRUE(GetModels().empty());

  ASSERT_TRUE(component_state_.WaitForUninstall(gemma4.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(models_changed_count, 1);

  // Re-enabling the user setting reloads the manifest and notifies again.
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  local_state_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled, true);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 2; }));
  auto models = GetModels();
  ASSERT_EQ(models.size(), 1u);
  EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
  EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kDownloadable);
}

TEST_F(ManifestAssetManagerTest,
       ModelsChangedCallbackFiltersHiddenAdaptationsAndDisabledModels) {
  DummyAsset visible_asset =
      DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
  DummyAsset hidden_asset =
      DummyAsset::For("test").WithAssetId("custom_hidden_gemma_asset");
  DummyAsset adapt_asset = DummyAsset::For("prompt_api").WithVersion("12345");
  DummyAsset disabled_asset =
      DummyAsset::For("proofreader").WithAssetId("custom_proofreader_asset");

  MakeAssetInstallable(visible_asset);

  ManifestBuilder builder;
  builder.Add(
      visible_asset.asset_id,
      OnDemandComponent(visible_asset.public_key, visible_asset.version,
                        proto::MODEL_ID_V3_NANO_GPU,
                        ModelUiMetadata(proto::MODEL_CATEGORY_GENERAL_PURPOSE,
                                        "Gemini Nano")));
  // Explicit model_id without ui_metadata means hidden.
  builder.Add(hidden_asset.asset_id,
              OnDemandComponent(hidden_asset.public_key, hidden_asset.version,
                                proto::MODEL_ID_GEMMA_4));
  builder.Add(adapt_asset.asset_id,
              OnDemandComponent(adapt_asset.public_key, adapt_asset.version));
  // Valid ui_metadata, but disabled by `is_model_enabled_`.
  builder.Add(
      disabled_asset.asset_id,
      OnDemandComponent(
          disabled_asset.public_key, disabled_asset.version,
          proto::MODEL_ID_PROOFREADER_SMALL_EXPERT,
          ModelUiMetadata(proto::MODEL_CATEGORY_PROOFREADING, "Gemma 197M")));

  builder.Add("visible_recipe",
              BaseModelRecipe(
                  FileReference(visible_asset.asset_id, "weights.bin"),
                  BaseModelRecipeArgs(
                      proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                      proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY,
                      {}, 100)));
  builder.Add("hidden_recipe",
              BaseModelRecipe(
                  FileReference(hidden_asset.asset_id, "weights.bin"),
                  BaseModelRecipeArgs(
                      proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                      proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY,
                      {}, 100)));
  builder.Add("adapt_recipe",
              AdaptationRecipe("visible_recipe",
                               FileReference(adapt_asset.asset_id,
                                             "adaptation_weights.bin")));
  builder.Add(
      "disabled_recipe",
      BaseModelRecipe(
          FileReference(disabled_asset.asset_id, "weights.bin"),
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE, {},
              100)));

  builder.Add(
      "visible_solution",
      SolutionRecipe("visible_recipe", FileReference("manifest", "config.pb")));
  builder.Add(
      "hidden_solution",
      SolutionRecipe("hidden_recipe", FileReference("manifest", "config.pb")));
  builder.Add(
      "adapt_solution",
      SolutionRecipe("adapt_recipe", FileReference("manifest", "config.pb")));
  builder.Add("disabled_solution",
              SolutionRecipe("disabled_recipe",
                             FileReference("manifest", "config.pb")));

  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "compose"},
              "visible_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "test"},
              "hidden_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "prompt_api"},
              "adapt_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "proofreader"},
              "disabled_solution");

  auto manifest_component =
      std::make_unique<ManifestComponentDirectory>(builder.Build());
  manifest_component->Add("config.pb", proto::SolutionConfig());
  component_state_.UpdateManifest(std::move(manifest_component));

  usage_tracker_.RaisePriority("compose",
                               UsageTracker::Priority::kUserBlocking);

  Startup(base::BindRepeating(
      [](OnDeviceBaseModel, OnDeviceModelCategory category) {
        return category != OnDeviceModelCategory::kProofreading;
      }));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  task_environment_.FastForwardBy(base::TimeDelta());

  int models_changed_count = 0;
  base::CallbackListSubscription subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++models_changed_count; }));

  // Installing and uninstalling a hidden model does not notify.
  manifest_broker_state_->SetUseCaseRequested("test", true);
  MakeAssetInstallable(hidden_asset);
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kTest));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  manifest_broker_state_->SetUseCaseRequested("test", false);
  ASSERT_TRUE(component_state_.WaitForUninstall(hidden_asset.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(models_changed_count, 0);

  // Installing and uninstalling an adaptation does not notify.
  manifest_broker_state_->SetUseCaseRequested("prompt_api", true);
  component_state_.UpdateModelAdaptation(
      adapt_asset.public_key,
      std::make_unique<FakeAdaptationAsset>(FakeAdaptationAsset::Content{
          .weight = 42,
      }));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kPromptApi));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  manifest_broker_state_->SetUseCaseRequested("prompt_api", false);
  ASSERT_TRUE(component_state_.WaitForUninstall(adapt_asset.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(models_changed_count, 0);

  // `is_model_enabled_` only hides `kDownloadable` models: registering a
  // disabled model while it stays `kDownloadable` does not notify, whereas
  // installing it (`kReady`) exposes it and uninstalling it hides it again.
  manifest_broker_state_->SetUseCaseRequested("proofreader", true);
  ASSERT_TRUE(
      component_state_.WaitForRegistration(disabled_asset.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(
        disabled_asset.public_key);
  }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 0);

  MakeAssetInstallable(disabled_asset);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(models_changed_count, 1);

  manifest_broker_state_->SetUseCaseRequested("proofreader", false);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 2; }));
  ASSERT_TRUE(component_state_.WaitForUninstall(disabled_asset.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(models_changed_count, 2);

  // Uninstalling the visible, enabled model also notifies.
  manifest_broker_state_->UninstallCapability(OnDeviceBaseModel::kV3NanoGpu);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return models_changed_count == 3; }));
}

TEST_F(ManifestAssetManagerTest,
       ModelsChangedCallbackSkipsModelEnabledChecksWithoutSubscribers) {
  DummyAsset gemma4_v1 = DummyAsset::For("compose")
                             .WithAssetId("gemma4_component")
                             .WithVersion("1.0.0.0");
  UpdateManifest(DummyManifest().Add(gemma4_v1));

  int is_model_enabled_calls = 0;
  Startup(
      base::BindLambdaForTesting([&](OnDeviceBaseModel, OnDeviceModelCategory) {
        ++is_model_enabled_calls;
        return true;
      }));

  // An `OnDeviceModelControl::Observer` (e.g. `AIPageActionController`) stays
  // attached throughout startup, install, manifest update, and uninstall, but
  // without any `AddModelsChangedCallback()` subscriber `is_model_enabled_`
  // must never be evaluated.
  TestModelControlObserver observer;
  base::ScopedObservation<OnDeviceModelControl, OnDeviceModelControl::Observer>
      observation(&observer);
  observation.Observe(manifest_broker_state_.get());

  // Install via use case request.
  manifest_broker_state_->SetUseCaseRequested(gemma4_v1.use_case, true);
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v1.ToInstallTarget()));
  MakeAssetInstallable(gemma4_v1);
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_THAT(observer.installed_events_,
              testing::ElementsAre(OnDeviceBaseModel::kGemma4));
  EXPECT_EQ(is_model_enabled_calls, 0);

  // Manifest update and version upgrade.
  DummyAsset gemma4_v2 = gemma4_v1.WithVersion("2.0.0.0");
  MakeAssetsInstallable(DummyManifest().Add(gemma4_v2));
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v2.ToInstallTarget()));
  task_environment_.FastForwardBy(base::TimeDelta());
  {
    auto assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    ASSERT_EQ(assets[0]->version, "2.0.0.0");
    ASSERT_EQ(assets[0]->state, mojom::BrokerAssetState::kReady);
  }
  EXPECT_EQ(is_model_enabled_calls, 0);

  // Uninstall via use case release.
  manifest_broker_state_->SetUseCaseRequested(gemma4_v2.use_case, false);
  ASSERT_TRUE(component_state_.WaitForUninstall(gemma4_v2.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_THAT(observer.uninstalled_events_,
              testing::ElementsAre(OnDeviceBaseModel::kGemma4));
  EXPECT_EQ(is_model_enabled_calls, 0);

  // Adding a `kAll` models-changed subscriber evaluates `is_model_enabled_` to
  // seed the baseline; once unsubscribed, subsequent transitions stop
  // evaluating it.
  base::CallbackListSubscription subscription =
      manifest_broker_state_->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll, base::DoNothing());
  EXPECT_GT(is_model_enabled_calls, 0);

  subscription = {};
  is_model_enabled_calls = 0;
  manifest_broker_state_->SetUseCaseRequested(gemma4_v2.use_case, true);
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v2.ToInstallTarget()));
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(is_model_enabled_calls, 0);
}

TEST_F(ManifestAssetManagerTest,
       ModelsChangedCallbackInstalledOrInProgressSkipsDownloadableAndFlags) {
  using ModelSet = OnDeviceModelControl::ModelSet;
  DummyAsset gemma4 =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  DummyAsset nano =
      DummyAsset::For("test").WithAssetId("nano_v3_gpu_component");
  UpdateManifest(DummyManifest().Add(gemma4));

  int is_model_enabled_calls = 0;
  Startup(
      base::BindLambdaForTesting([&](OnDeviceBaseModel, OnDeviceModelCategory) {
        ++is_model_enabled_calls;
        return true;
      }));
  ASSERT_TRUE(GetModels(ModelSet::kInstalledOrInProgress).empty());
  ASSERT_EQ(is_model_enabled_calls, 0);

  int installed_count = 0;
  base::CallbackListSubscription installed_sub =
      manifest_broker_state_->AddModelsChangedCallback(
          ModelSet::kInstalledOrInProgress,
          base::BindLambdaForTesting([&]() { ++installed_count; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(installed_count, 0);
  EXPECT_EQ(is_model_enabled_calls, 0);

  // Adding and removing a `kDownloadable`-only model never invokes
  // `is_model_enabled_` or notifies a `kInstalledOrInProgress` subscriber.
  const OnDeviceModelEligibilityReason initial_test_eligibility =
      manifest_broker_state_->GetOnDeviceModelEligibility(
          mojom::OnDeviceFeature::kTest);
  UpdateManifest(DummyManifest().Add(gemma4).Add(nano));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) != initial_test_eligibility;
  }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(GetBrokerAssets().size(), 2u);
  EXPECT_EQ(installed_count, 0);
  EXPECT_EQ(is_model_enabled_calls, 0);

  UpdateManifest(DummyManifest().Add(gemma4));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) == initial_test_eligibility;
  }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(GetBrokerAssets().size(), 1u);
  EXPECT_EQ(installed_count, 0);
  EXPECT_EQ(is_model_enabled_calls, 0);

  // `kDownloadable -> kReady` and `kReady -> kDownloadable` still notify the
  // `kInstalledOrInProgress` subscriber without calling `is_model_enabled_`.
  manifest_broker_state_->SetUseCaseRequested(gemma4.use_case, true);
  ASSERT_TRUE(component_state_.WaitForRegistration(gemma4.ToInstallTarget()));
  MakeAssetInstallable(gemma4);
  ASSERT_TRUE(base::test::RunUntil([&]() { return installed_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(installed_count, 1);
  EXPECT_EQ(is_model_enabled_calls, 0);

  manifest_broker_state_->SetUseCaseRequested(gemma4.use_case, false);
  ASSERT_TRUE(base::test::RunUntil([&]() { return installed_count == 2; }));
  ASSERT_TRUE(component_state_.WaitForUninstall(gemma4.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(installed_count, 2);
  EXPECT_EQ(is_model_enabled_calls, 0);

  // With a simultaneous `kAll` subscriber, `kDownloadable`-only additions and
  // removals notify only the `kAll` subscriber.
  installed_count = 0;
  int all_count = 0;
  base::CallbackListSubscription all_sub =
      manifest_broker_state_->AddModelsChangedCallback(
          ModelSet::kAll, base::BindLambdaForTesting([&]() { ++all_count; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(all_count, 0);

  UpdateManifest(DummyManifest().Add(gemma4).Add(nano));
  ASSERT_TRUE(base::test::RunUntil([&]() { return all_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(all_count, 1);
  EXPECT_EQ(installed_count, 0);

  UpdateManifest(DummyManifest().Add(gemma4));
  ASSERT_TRUE(base::test::RunUntil([&]() { return all_count == 2; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(all_count, 2);
  EXPECT_EQ(installed_count, 0);
}

TEST_F(ManifestAssetManagerTest,
       ModelsChangedCallbackPausedBaselineResetIsScopedByModelSet) {
  using ModelSet = OnDeviceModelControl::ModelSet;
  DummyAsset gemma4_v1 = DummyAsset::For("compose")
                             .WithAssetId("gemma4_component")
                             .WithVersion("1.0.0.0");
  DummyAsset nano =
      DummyAsset::For("test").WithAssetId("nano_v3_gpu_component");
  usage_tracker_.RaisePriority(gemma4_v1.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetInstallable(gemma4_v1);
  UpdateManifest(DummyManifest().Add(gemma4_v1).Add(nano));
  Startup();
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));
  task_environment_.FastForwardBy(base::TimeDelta());

  int installed_count = 0;
  base::CallbackListSubscription installed_sub =
      manifest_broker_state_->AddModelsChangedCallback(
          ModelSet::kInstalledOrInProgress,
          base::BindLambdaForTesting([&]() { ++installed_count; }));
  int all_count = 0;
  base::CallbackListSubscription all_sub =
      manifest_broker_state_->AddModelsChangedCallback(
          ModelSet::kAll, base::BindLambdaForTesting([&]() { ++all_count; }));

  // Pause registration during a `v1 -> v2` manifest bump (v2 not installable)
  // so `gemma4` temporarily drops out of `kInstalledOrInProgress`.
  component_state_.SetDeferRegistrationCallbacks(true);
  DummyAsset gemma4_v2 = gemma4_v1.WithVersion("2.0.0.0");
  UpdateManifest(DummyManifest().Add(gemma4_v2).Add(nano));
  ASSERT_TRUE(
      component_state_.WaitForRegistration(gemma4_v2.ToInstallTarget()));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(installed_count, 0);
  EXPECT_EQ(all_count, 0);

  // Pulling `kInstalledOrInProgress` mid-registration observes empty state and
  // resets only the `kInstalledOrInProgress` baseline, not the `kAll` baseline.
  EXPECT_TRUE(GetModels(ModelSet::kInstalledOrInProgress).empty());
  EXPECT_EQ(installed_count, 0);
  EXPECT_EQ(all_count, 0);

  component_state_.SetDeferRegistrationCallbacks(false);
  component_state_.RunPendingRegistrations();
  ASSERT_TRUE(base::test::RunUntil([&]() { return installed_count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_THAT(GetBrokerAssets(),
              testing::Contains(testing::Pointee(testing::AllOf(
                  testing::Field(&mojom::BrokerAssetInfo::version, "2.0.0.0"),
                  testing::Field(
                      &mojom::BrokerAssetInfo::state,
                      testing::Ne(mojom::BrokerAssetState::kRegistering))))));
  EXPECT_EQ(installed_count, 1);
  EXPECT_EQ(all_count, 0);

  auto models = GetModels(ModelSet::kInstalledOrInProgress);
  ASSERT_EQ(models.size(), 1u);
  EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
  EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
}

TEST_F(ManifestAssetManagerTest, ModelInstallStateFromExistingPrefs) {
  using ModelInstallState = OnDeviceModelControl::ModelInstallState;
  TestingPrefServiceSimple prefs;
  model_execution::prefs::RegisterLocalStatePrefs(prefs.registry());
  prefs.SetDict(
      model_execution::prefs::localstate::kManifestAssetLedger,
      base::DictValue()
          .Set("nano_key", base::DictValue()
                               .Set("asset_id", "nano_v3_gpu_component")
                               .Set("requested_version", "1.0"))
          .Set("retired_key",
               base::DictValue()
                   .Set("asset_id", "nano_v3_cpu_component")
                   .Set("requested_version", "")
                   .Set("install_state",
                        static_cast<int>(
                            ModelInstallState::kUninstalledObsolete)))
          .Set("uninstalled_key",
               base::DictValue()
                   .Set("asset_id", "classifier_component")
                   .Set("requested_version", "")
                   .Set("install_state",
                        static_cast<int>(ModelInstallState::kUninstalled)))
          .Set("uninstalling_key",
               base::DictValue()
                   .Set("asset_id", "gemma4_component")
                   .Set("requested_version", "uninstalling"))
          .Set("reserved_key",
               base::DictValue()
                   .Set("asset_id", "proofreader_small_expert_model_component")
                   .Set("model_id", 1)
                   .Set("requested_version", "1.0"))
          .Set("adapt_key", base::DictValue()
                                .Set("asset_id", "compose_adaptation_component")
                                .Set("requested_version", "1.0")));

  EXPECT_EQ(
      ModelInstallState::kInstalled,
      AssetLedger::GetModelInstallState(prefs, OnDeviceBaseModel::kV3NanoGpu));
  EXPECT_EQ(
      ModelInstallState::kUninstalledObsolete,
      AssetLedger::GetModelInstallState(prefs, OnDeviceBaseModel::kV3NanoCpu));
  EXPECT_EQ(
      ModelInstallState::kUninstalled,
      AssetLedger::GetModelInstallState(prefs, OnDeviceBaseModel::kClassifier));
  EXPECT_EQ(
      ModelInstallState::kNeverInstalled,
      AssetLedger::GetModelInstallState(prefs, OnDeviceBaseModel::kGemma4));
  // Reserved proto enum values (1..4) are ignored and fall back to `asset_id`.
  EXPECT_EQ(ModelInstallState::kInstalled,
            AssetLedger::GetModelInstallState(
                prefs, OnDeviceBaseModel::kProofreaderSmallExpert));
  EXPECT_EQ(
      ModelInstallState::kNeverInstalled,
      AssetLedger::GetModelInstallState(prefs, OnDeviceBaseModel::kUnknown));
}

TEST_F(ManifestAssetManagerTest, UpdateAttemptOutcomeNonErrorStates) {
  DummyAsset asset =
      DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Non-terminal states must not emit outcome or error code histograms.
  {
    base::HistogramTester histogram_tester;
    for (auto state : {update_client::ComponentState::kChecking,
                       update_client::ComponentState::kCanUpdate,
                       update_client::ComponentState::kDownloading,
                       update_client::ComponentState::kDecompressing,
                       update_client::ComponentState::kUpdating}) {
      component_state_.SendUpdateEvent(asset.public_key, state);
    }
    EXPECT_TRUE(histogram_tester
                    .GetTotalCountsForPrefix(
                        "OptimizationGuide.ModelExecution.OnDeviceModelUpdate")
                    .empty());
  }

  // Terminal success and up-to-date states emit outcomes without error codes.
  {
    base::HistogramTester histogram_tester;
    component_state_.SendUpdateEvent(asset.public_key,
                                     update_client::ComponentState::kUpdated);
    component_state_.SendUpdateEvent(asset.public_key,
                                     update_client::ComponentState::kUpToDate);
    histogram_tester.ExpectBucketCount(
        "OptimizationGuide.ModelExecution."
        "OnDeviceModelUpdateAttemptOutcome.V3NanoGpu",
        ManifestAssetManager::UpdateAttemptOutcome::kSucceeded, 1);
    histogram_tester.ExpectBucketCount(
        "OptimizationGuide.ModelExecution."
        "OnDeviceModelUpdateAttemptOutcome.V3NanoGpu",
        ManifestAssetManager::UpdateAttemptOutcome::kUpToDate, 1);
    EXPECT_TRUE(
        histogram_tester
            .GetTotalCountsForPrefix(
                "OptimizationGuide.ModelExecution.OnDeviceModelUpdateErrorCode")
            .empty());
  }
}

TEST_F(ManifestAssetManagerTest, UpdateAttemptOutcomeAndErrorCodePrecedence) {
  DummyAsset asset =
      DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));

  // Specific error codes take precedence over generic category buckets, and
  // negative net::Error values / signed HRESULTs are preserved intact.
  constexpr int kNetErrorInternetDisconnected = -106;
  constexpr int kHresultErrorDiskFull = static_cast<int>(0x80070070);
  struct ErrorCase {
    update_client::ErrorCategory category;
    int error_code;
    ManifestAssetManager::UpdateAttemptOutcome expected_outcome;
    const char* category_variant;
  };
  const ErrorCase kErrorCases[] = {
      {update_client::ErrorCategory::kDownload,
       static_cast<int>(update_client::CrxDownloaderError::DISK_FULL),
       ManifestAssetManager::UpdateAttemptOutcome::kDiskFull, "Download"},
      {update_client::ErrorCategory::kDownload,
       static_cast<int>(update_client::CrxDownloaderError::CANCELLED),
       ManifestAssetManager::UpdateAttemptOutcome::kCancelled, "Download"},
      {update_client::ErrorCategory::kService,
       static_cast<int>(update_client::ServiceError::CANCELLED),
       ManifestAssetManager::UpdateAttemptOutcome::kCancelled, "Service"},
      {update_client::ErrorCategory::kService,
       static_cast<int>(update_client::ServiceError::UPDATE_DISABLED),
       ManifestAssetManager::UpdateAttemptOutcome::kPolicyOrMeteredSkipped,
       "Service"},
      {update_client::ErrorCategory::kInstall,
       static_cast<int>(update_client::InstallError::CLEAN_INSTALL_DIR_FAILED),
       ManifestAssetManager::UpdateAttemptOutcome::kCleanInstallDirFailed,
       "Install"},
      {update_client::ErrorCategory::kDownload,
       static_cast<int>(update_client::CrxDownloaderError::BAD_HASH),
       ManifestAssetManager::UpdateAttemptOutcome::kDownloadError, "Download"},
      {update_client::ErrorCategory::kDownload, kNetErrorInternetDisconnected,
       ManifestAssetManager::UpdateAttemptOutcome::kDownloadError, "Download"},
      {update_client::ErrorCategory::kDownload, kHresultErrorDiskFull,
       ManifestAssetManager::UpdateAttemptOutcome::kDownloadError, "Download"},
      {update_client::ErrorCategory::kUnpack,
       static_cast<int>(update_client::UnpackerError::kUnzipFailed),
       ManifestAssetManager::UpdateAttemptOutcome::kUnpackError, "Unpack"},
      {update_client::ErrorCategory::kInstall,
       static_cast<int>(update_client::InstallError::GENERIC_ERROR),
       ManifestAssetManager::UpdateAttemptOutcome::kInstallError, "Install"},
      {update_client::ErrorCategory::kInstaller, 42,
       ManifestAssetManager::UpdateAttemptOutcome::kInstallError, "Installer"},
      {update_client::ErrorCategory::kUpdateCheck, -100,
       ManifestAssetManager::UpdateAttemptOutcome::kUpdateCheckError,
       "UpdateCheck"},
      {update_client::ErrorCategory::kService,
       static_cast<int>(update_client::ServiceError::SERVICE_WAIT_FAILED),
       ManifestAssetManager::UpdateAttemptOutcome::kServiceError, "Service"},
  };
  for (const auto& error_case : kErrorCases) {
    base::HistogramTester histogram_tester;
    component_state_.SendUpdateEvent(
        asset.public_key, update_client::ComponentState::kUpdateError,
        error_case.category, error_case.error_code);
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution."
        "OnDeviceModelUpdateAttemptOutcome.V3NanoGpu",
        error_case.expected_outcome, 1);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({"OptimizationGuide.ModelExecution."
                      "OnDeviceModelUpdateErrorCode.",
                      error_case.category_variant, ".V3NanoGpu"}),
        error_case.error_code, 1);
  }
}

TEST_F(ManifestAssetManagerTest,
       IgnoresUpdateEventsForUnregisteredOrUninstallingAssets) {
  DummyAsset unregistered_asset =
      DummyAsset::For("prompt_api").WithAssetId("gemma4_component");
  DummyAsset uninstalling_asset =
      DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
  DummyAsset adaptation_asset =
      DummyAsset::For("proofreader").WithAssetId("proofreader_lora_component");

  // Only raise priority for `uninstalling_asset` and `adaptation_asset` so
  // `unregistered_asset` remains unregistered in `ledger_`.
  usage_tracker_.RaisePriority(uninstalling_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  usage_tracker_.RaisePriority(adaptation_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  UpdateManifest(
      DummyManifest()
          .Add(unregistered_asset)
          .Add(uninstalling_asset)
          .AddAdaptation(adaptation_asset, uninstalling_asset.asset_id));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(
      uninstalling_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(adaptation_asset.ToInstallTarget()));
  EXPECT_FALSE(component_state_.IsRegistered(unregistered_asset.public_key));

  base::HistogramTester histogram_tester;
  // Events for actively registered LoRA adaptations, unregistered base models,
  // and unknown public keys must be ignored.
  for (const std::string& ignored_public_key :
       {adaptation_asset.public_key, unregistered_asset.public_key,
        std::string(64, 'a')}) {
    component_state_.SendUpdateEvent(
        ignored_public_key, update_client::ComponentState::kUpdateError,
        update_client::ErrorCategory::kDownload,
        static_cast<int>(update_client::CrxDownloaderError::DISK_FULL));
    component_state_.SendUpdateEvent(ignored_public_key,
                                     update_client::ComponentState::kUpdated);
    component_state_.SendUpdateRequestComplete(
        ignored_public_key, update_client::Error::UPDATE_DISABLED);
  }

  // Transition `uninstalling_asset` to uninstalling (`is_uninstalling()`) and
  // hold it there before `OnAssetUninstalled` completes.
  component_state_.SetDeferRegistrationCallbacks(true);
  manifest_broker_state_->UninstallModels();
  EXPECT_TRUE(component_state_.WaitForUninstall(uninstalling_asset.public_key));
  component_state_.SendUpdateEvent(
      uninstalling_asset.public_key,
      update_client::ComponentState::kUpdateError,
      update_client::ErrorCategory::kDownload,
      static_cast<int>(update_client::CrxDownloaderError::DISK_FULL));
  component_state_.SendUpdateEvent(uninstalling_asset.public_key,
                                   update_client::ComponentState::kUpdated);
  component_state_.SendUpdateRequestComplete(
      uninstalling_asset.public_key, update_client::Error::UPDATE_DISABLED);

  EXPECT_TRUE(histogram_tester
                  .GetTotalCountsForPrefix(
                      "OptimizationGuide.ModelExecution.OnDeviceModelUpdate")
                  .empty());
  EXPECT_TRUE(
      histogram_tester
          .GetTotalCountsForPrefix(
              "OptimizationGuide.ModelExecution.OnDeviceModelOnDemandUpdate")
          .empty());
}

TEST_F(ManifestAssetManagerTest, RecordsRegistrationMode) {
  DummyAsset background_asset =
      DummyAsset::For("compose").WithAssetId("gemma4_component");
  DummyAsset foreground_asset =
      DummyAsset::For("prompt_api").WithAssetId("nano_v3_gpu_component");

  usage_tracker_.RaisePriority(background_asset.use_case,
                               UsageTracker::Priority::kBestEffort);
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);

  base::HistogramTester startup_histograms;
  UpdateManifest(DummyManifest().Add(background_asset).Add(foreground_asset));
  Startup();
  manifest_broker_state_->SetUseCaseRequested(foreground_asset.use_case, true);
  EXPECT_TRUE(
      component_state_.WaitForRegistration(background_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(foreground_asset.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return startup_histograms.GetBucketCount(
               "OptimizationGuide.ModelExecution."
               "OnDeviceModelRegistrationMode.Gemma4",
               ManifestAssetManager::RegistrationMode::kPassiveBackground) ==
               1 &&
           startup_histograms.GetBucketCount(
               "OptimizationGuide.ModelExecution."
               "OnDeviceModelRegistrationMode.V3NanoGpu",
               ManifestAssetManager::RegistrationMode::kForegroundOnDemand) ==
               1;
  }));

  startup_histograms.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelRegistrationMode.Gemma4",
      ManifestAssetManager::RegistrationMode::kPassiveBackground, 1);
  startup_histograms.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelRegistrationMode.V3NanoGpu",
      ManifestAssetManager::RegistrationMode::kForegroundOnDemand, 1);

  // Unrelated `UpdateRegistrations()` passes run synchronously on pref updates
  // when disk space is fresh and do not re-emit `kPassiveBackground`.
  {
    base::HistogramTester histogram_tester;
    local_state_.local_state().SetBoolean(
        model_execution::prefs::localstate::
            kOnDeviceAiAutoRemoveUnusedModelsEnabled,
        false);
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution.OnDeviceModelEvictableAssetsCount", 0,
        1);
    histogram_tester.ExpectTotalCount(
        "OptimizationGuide.ModelExecution.OnDeviceModelRegistrationMode.Gemma4",
        0);
  }

  // Promoting `background_asset` to foreground logs `kForegroundOnDemand`.
  {
    base::HistogramTester histogram_tester;
    manifest_broker_state_->SetUseCaseRequested(background_asset.use_case,
                                                true);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return histogram_tester.GetBucketCount(
                 "OptimizationGuide.ModelExecution."
                 "OnDeviceModelRegistrationMode.Gemma4",
                 ManifestAssetManager::RegistrationMode::kForegroundOnDemand) ==
             1;
    }));
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution.OnDeviceModelRegistrationMode.Gemma4",
        ManifestAssetManager::RegistrationMode::kForegroundOnDemand, 1);
  }
}

TEST_F(ManifestAssetManagerTest, RecordsOnDemandUpdateResults) {
  DummyAsset base_asset =
      DummyAsset::For("prompt_api").WithAssetId("nano_v3_gpu_component");

  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  component_state_.SetOnDemandUpdateError(
      update_client::Error::UPDATE_DISABLED);

  base::HistogramTester startup_histograms;
  UpdateManifest(DummyManifest().Add(base_asset));
  Startup();
  manifest_broker_state_->SetUseCaseRequested(base_asset.use_case, true);
  // Use `RunUntilIdle()` rather than `base::test::RunUntil()` because the
  // failed on-demand update schedules a repeating retry timer that would
  // otherwise cause `MOCK_TIME` to auto-advance before idle callbacks fire.
  task_environment_.RunUntilIdle();  // nocheck
  EXPECT_TRUE(component_state_.IsRegistered(base_asset.ToInstallTarget()));

  startup_histograms.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelOnDemandUpdateResult.V3NanoGpu",
      update_client::Error::UPDATE_DISABLED, 1);

  base::HistogramTester histogram_tester;
  for (update_client::Error error :
       {update_client::Error::NONE, update_client::Error::UPDATE_IN_PROGRESS,
        update_client::Error::RETRY_LATER}) {
    component_state_.SendUpdateRequestComplete(base_asset.public_key, error);
    histogram_tester.ExpectBucketCount(
        "OptimizationGuide.ModelExecution."
        "OnDeviceModelOnDemandUpdateResult.V3NanoGpu",
        error, 1);
  }
}

TEST_F(ManifestAssetManagerTest,
       StartupRecordsFreeDiskSpaceAndStagingFreeDiskSpaceSeparately) {
  base::HistogramTester histogram_tester;
  component_state_.SetFreeDiskSpace(base::GiB(25));
  component_state_.SetStagingFreeDiskSpace(base::GiB(7));

  DummyAsset asset =
      DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !histogram_tester
                .GetAllSamples("OptimizationGuide.OnDeviceModel.FreeDiskSpace")
                .empty() &&
           !histogram_tester
                .GetAllSamples(
                    "OptimizationGuide.OnDeviceModel.StagingFreeDiskSpace")
                .empty();
  }));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.FreeDiskSpace", base::GiB(25).InMiB(),
      1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.StagingFreeDiskSpace",
      base::GiB(7).InMiB(), 1);

  // `ManifestMonitor` and `ManifestAssetManager` share `DiskSpaceStatus`, so
  // startup performs only a single `GetFreeDiskSpace()` query.
  WaitForEligibility(mojom::OnDeviceFeature::kCompose);
  EXPECT_EQ(component_state_.free_disk_space_call_count(), 1);
}

struct DemandedInstallStagingSpaceTestCase {
  std::string_view name;
  std::string_view use_case;
  std::string_view asset_id;
  bool is_already_installed = false;
  bool is_adaptation = false;
  bool expect_recorded;
};

class ManifestAssetManagerDemandedInstallStagingSpaceTest
    : public ManifestAssetManagerTest,
      public testing::WithParamInterface<DemandedInstallStagingSpaceTestCase> {
};

TEST_P(ManifestAssetManagerDemandedInstallStagingSpaceTest,
       RecordsOnlyForUninstalledGeneralPurposeBaseModel) {
  const auto& test_case = GetParam();
  component_state_.SetFreeDiskSpace(base::GiB(25));
  component_state_.SetStagingFreeDiskSpace(base::GiB(6));
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);

  DummyAsset asset = DummyAsset::For(std::string(test_case.use_case))
                         .WithAssetId(std::string(test_case.asset_id));
  if (test_case.is_already_installed) {
    component_state_.SetInstalled(asset.ToInstallTarget());
  }
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);

  DummyManifest manifest;
  if (test_case.is_adaptation) {
    DummyAsset base_model =
        DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
    component_state_.SetInstalled(base_model.ToInstallTarget());
    manifest.Add(base_model).AddAdaptation(asset, base_model.asset_id);
  } else {
    manifest.Add(asset);
  }
  UpdateManifest(manifest);

  base::HistogramTester histogram_tester;
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  const std::string registration_histogram =
      base::StrCat({"OptimizationGuide.ModelExecution."
                    "OnDeviceModelInstalledAtRegistrationTime.",
                    ConvertBaseModelToUmaModelName(
                        ConvertComponentKeyToEnum(asset.asset_id))});
  if (test_case.expect_recorded) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return histogram_tester.GetBucketCount(
                 registration_histogram, test_case.is_already_installed) == 1 &&
             !histogram_tester
                  .GetAllSamples(
                      "OptimizationGuide.OnDeviceModel."
                      "StagingFreeDiskSpaceAtDemandedInstall")
                  .empty();
    }));
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.OnDeviceModel.StagingFreeDiskSpaceAtDemandedInstall",
        base::GiB(6).InMiB(), 1);
  } else {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return histogram_tester.GetBucketCount(
                 registration_histogram, test_case.is_already_installed) == 1;
    }));
    // Flush any task posted by `GetStagingFreeDiskSpace()` on the current
    // sequence before asserting that no sample was recorded.
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
    histogram_tester.ExpectTotalCount(
        "OptimizationGuide.OnDeviceModel.StagingFreeDiskSpaceAtDemandedInstall",
        0);
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ManifestAssetManagerDemandedInstallStagingSpaceTest,
    testing::Values(
        DemandedInstallStagingSpaceTestCase{
            .name = "UninstalledGeneralPurposeBaseModel",
            .use_case = "compose",
            .asset_id = "nano_v3_gpu_component",
            .expect_recorded = true,
        },
        DemandedInstallStagingSpaceTestCase{
            .name = "AlreadyInstalledBaseModel",
            .use_case = "test",
            .asset_id = "nano_v3_cpu_component",
            .is_already_installed = true,
            .expect_recorded = false,
        },
        DemandedInstallStagingSpaceTestCase{
            .name = "Classifier",
            .use_case = "scam_detection",
            .asset_id = "classifier_component",
            .expect_recorded = false,
        },
        DemandedInstallStagingSpaceTestCase{
            .name = "SmallExpert",
            .use_case = "proofreader_api",
            .asset_id = "proofreader_small_expert_model_component",
            .expect_recorded = false,
        },
        DemandedInstallStagingSpaceTestCase{
            .name = "Adaptation",
            .use_case = "summarizer_api",
            .asset_id = "summarizer_lora_component",
            .is_adaptation = true,
            .expect_recorded = false,
        }),
    [](const testing::TestParamInfo<DemandedInstallStagingSpaceTestCase>&
           info) { return std::string(info.param.name); });

class ManifestAssetManagerMidSessionLowDiskTest
    : public ManifestAssetManagerTest {
 protected:
  // Expires disk-space freshness (10s) and triggers a new
  // `UpdateRegistrations()` disk check with `free_space`.
  void TriggerDiskSpaceRefresh(base::ByteSize free_space) {
    task_environment_.FastForwardBy(base::Seconds(11));
    base::RunLoop run_loop;
    component_state_.SetFreeDiskSpace(free_space);
    component_state_.SetOnFreeDiskSpaceDelivered(run_loop.QuitClosure());
    // Toggle an observed local-state pref so `PrefChangeRegistrar` fires
    // `UpdateRegistrations()` (it only notifies when the value changes).
    const bool current = local_state_.local_state().GetBoolean(
        model_execution::prefs::localstate::
            kOnDeviceAiAutoRemoveUnusedModelsEnabled);
    local_state_.local_state().SetBoolean(
        model_execution::prefs::localstate::
            kOnDeviceAiAutoRemoveUnusedModelsEnabled,
        !current);
    run_loop.Run();
  }

  // Starts up with a single ready `nano_v3_gpu_component` asset and returns it.
  DummyAsset StartupWithReadyAsset(
      base::HistogramTester& histogram_tester,
      base::ByteSize initial_free_space = base::GiB(25)) {
    DummyAsset asset =
        DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
    usage_tracker_.RaisePriority(asset.use_case,
                                 UsageTracker::Priority::kUserBlocking);
    component_state_.SetFreeDiskSpace(initial_free_space);
    MakeAssetsInstallable(DummyManifest().Add(asset));
    Startup();
    EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return histogram_tester.GetBucketCount(
                 "OptimizationGuide.OnDeviceModel.InstalledModel",
                 OnDeviceBaseModel::kV3NanoGpu) > 0;
    }));
    return asset;
  }
};

TEST_F(ManifestAssetManagerMidSessionLowDiskTest,
       DropAndRecoveryToRetainBandViaTimer) {
  base::HistogramTester histogram_tester;
  DummyAsset asset = StartupWithReadyAsset(histogram_tester);

  // Normal sessions must do zero background disk-space polling.
  const int calls_after_startup = component_state_.free_disk_space_call_count();
  task_environment_.FastForwardBy(base::Minutes(30));
  EXPECT_EQ(component_state_.free_disk_space_call_count(), calls_after_startup);

  // Trigger a mid-session drop from 25 GiB to 4 GiB.
  TriggerDiskSpaceRefresh(base::GiB(4));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop",
      ManifestAssetManager::MidSessionLowDiskDrop::kModelNotLoaded, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "InstallBand",
      0);

  // While still <= 5 GiB, the first checkpoint (10m) polls read-only without
  // emitting recovery or triggering extra registrations.
  const int calls_after_drop = component_state_.free_disk_space_call_count();
  const int registrations_after_drop =
      component_state_.GetRegistrationCount(asset.public_key);
  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_EQ(component_state_.free_disk_space_call_count(),
            calls_after_drop + 1);
  EXPECT_EQ(component_state_.GetRegistrationCount(asset.public_key),
            registrations_after_drop);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      0);

  // Next checkpoint is at 30m (20m later), so no poll happens at 20m.
  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_EQ(component_state_.free_disk_space_call_count(),
            calls_after_drop + 1);

  // Disk recovers into the retain band (5 GiB, 20 GiB) without another
  // `OnPriorityIncrease()`; the 30m checkpoint observes recovery and stops.
  component_state_.SetFreeDiskSpace(base::GiB(12));
  task_environment_.FastForwardBy(base::Minutes(10));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      ManifestAssetManager::MidSessionLowDiskRecoveryTime::kWithin30Minutes, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "InstallBand",
      0);

  // Timer stops immediately upon entering `kRecovered`.
  const int calls_after_recovery =
      component_state_.free_disk_space_call_count();
  task_environment_.FastForwardBy(base::Hours(24));
  EXPECT_EQ(component_state_.free_disk_space_call_count(),
            calls_after_recovery);

  // Repeated oscillations within the same `kReady` episode must not emit
  // additional drop or recovery samples.
  TriggerDiskSpaceRefresh(base::GiB(4));
  TriggerDiskSpaceRefresh(base::GiB(25));

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "InstallBand",
      0);
}

TEST_F(ManifestAssetManagerMidSessionLowDiskTest, DropReportsModelLoaded) {
  component_state_.SetFreeDiskSpace(base::GiB(25));
  ScenarioBuilder(component_state_)
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .Finish();

  base::HistogramTester histogram_tester;
  Startup();

  // Create a live session so the base model remote is actively loaded in
  // `ManifestSolutionFactory`.
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  model_broker_client_->CreateSession(mojom::OnDeviceFeature::kTest,
                                      SessionConfigParams{},
                                      session_future.GetCallback());
  ModelBrokerClient::CreateSessionResult session = session_future.Take();
  ASSERT_TRUE(session);

  // Drop disk space below 5 GiB while keeping the session alive (idle timeout
  // is 1m).
  TriggerDiskSpaceRefresh(base::GiB(4));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop",
      ManifestAssetManager::MidSessionLowDiskDrop::kModelLoaded, 1);

  // Release session so service idles out cleanly.
  session.reset();
  task_environment_.FastForwardBy(base::Minutes(2));
}

TEST_F(ManifestAssetManagerMidSessionLowDiskTest, IgnoresStartupLowDisk) {
  // First install the asset which persists across restarts.
  base::HistogramTester initial_histogram_tester;
  DummyAsset asset = StartupWithReadyAsset(initial_histogram_tester);
  SimulateShutdown();

  // Restart with deferred disk-space callbacks so `ManifestMonitor` observes
  // > 5 GiB, then expire the `DiskSpaceStatus` freshness TTL while
  // `Manifest::Load()` is in flight so `ManifestAssetManager` starts with
  // stale disk space and its initial evaluation observes 4 GiB.
  base::HistogramTester histogram_tester;
  component_state_.SetDeferDiskSpaceCallbacks(true);
  component_state_.SetFreeDiskSpace(base::GiB(25));
  Startup();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return component_state_.pending_disk_space_checks() == 1u; }));
  component_state_.RunPendingDiskSpaceCallbacks();
  task_environment_.AdvanceClock(kDiskSpaceFreshnessThreshold +
                                 base::Seconds(1));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return component_state_.pending_disk_space_checks() == 1u; }));
  component_state_.SetFreeDiskSpace(base::GiB(4));
  component_state_.SetDeferDiskSpaceCallbacks(false);
  component_state_.RunPendingDiskSpaceCallbacks();

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "OptimizationGuide.OnDeviceModel.InstalledModel",
               OnDeviceBaseModel::kV3NanoGpu) > 0;
  }));

  // With the retained asset `kReady`, refreshing at 4 GiB and then 25 GiB must
  // not record a mid-session drop or recovery.
  TriggerDiskSpaceRefresh(base::GiB(4));
  TriggerDiskSpaceRefresh(base::GiB(25));
  task_environment_.FastForwardBy(base::Minutes(20));

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "InstallBand",
      0);
}

TEST_F(ManifestAssetManagerMidSessionLowDiskTest, IgnoresNonReadyAsset) {
  base::HistogramTester histogram_tester;
  DummyAsset asset =
      DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  component_state_.SetFreeDiskSpace(base::GiB(25));
  component_state_.SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "OptimizationGuide.ModelExecution."
               "OnDeviceModelInstalledAtRegistrationTime.V3NanoGpu",
               false) == 1;
  }));

  TriggerDiskSpaceRefresh(base::GiB(4));

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "InstallBand",
      0);
}

TEST_F(ManifestAssetManagerMidSessionLowDiskTest, StopsPollingOnUninstall) {
  base::HistogramTester histogram_tester;
  DummyAsset asset = StartupWithReadyAsset(histogram_tester);

  TriggerDiskSpaceRefresh(base::GiB(4));
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop", 1);

  manifest_broker_state_->UninstallModels();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));

  const int calls_after_uninstall =
      component_state_.free_disk_space_call_count();
  component_state_.SetFreeDiskSpace(base::GiB(25));
  task_environment_.FastForwardBy(base::Minutes(30));
  EXPECT_EQ(component_state_.free_disk_space_call_count(),
            calls_after_uninstall);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "InstallBand",
      0);
}

TEST_F(ManifestAssetManagerMidSessionLowDiskTest,
       RecoveryAtInstallBandThreshold) {
  base::HistogramTester histogram_tester;
  StartupWithReadyAsset(histogram_tester);

  // Drop to the inclusive 5 GiB boundary and recover to the inclusive 20 GiB
  // install-band boundary at the 10m checkpoint.
  TriggerDiskSpaceRefresh(base::GiB(5));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop",
      ManifestAssetManager::MidSessionLowDiskDrop::kModelNotLoaded, 1);

  component_state_.SetFreeDiskSpace(base::GiB(20));
  task_environment_.FastForwardBy(base::Minutes(10));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "InstallBand",
      ManifestAssetManager::MidSessionLowDiskRecoveryTime::kWithin10Minutes, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      0);
}

TEST_F(ManifestAssetManagerMidSessionLowDiskTest,
       LatchResetsAfterUninstallAndReinstall) {
  base::HistogramTester histogram_tester;
  DummyAsset asset = StartupWithReadyAsset(histogram_tester);

  // Complete a drop and recovery in the first installed episode.
  TriggerDiskSpaceRefresh(base::GiB(4));
  component_state_.SetFreeDiskSpace(base::GiB(12));
  task_environment_.FastForwardBy(base::Minutes(10));
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop", 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      ManifestAssetManager::MidSessionLowDiskRecoveryTime::kWithin10Minutes, 1);

  // Uninstalling all ready components resets the latch.
  manifest_broker_state_->UninstallModels();
  EXPECT_TRUE(component_state_.WaitForUninstall(asset.public_key));
  task_environment_.FastForwardBy(base::Seconds(2));

  // Reinstall once sufficient disk space is available.
  task_environment_.FastForwardBy(base::Seconds(11));
  component_state_.SetFreeDiskSpace(base::GiB(25));
  const int installed_before_reinstall = histogram_tester.GetBucketCount(
      "OptimizationGuide.OnDeviceModel.InstalledModel",
      OnDeviceBaseModel::kV3NanoGpu);
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "OptimizationGuide.OnDeviceModel.InstalledModel",
               OnDeviceBaseModel::kV3NanoGpu) > installed_before_reinstall;
  }));

  // A second drop and recovery should be recorded in the new installed episode.
  TriggerDiskSpaceRefresh(base::GiB(4));
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop",
      ManifestAssetManager::MidSessionLowDiskDrop::kModelNotLoaded, 2);

  component_state_.SetFreeDiskSpace(base::GiB(25));
  task_environment_.FastForwardBy(base::Minutes(10));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "InstallBand",
      ManifestAssetManager::MidSessionLowDiskRecoveryTime::kWithin10Minutes, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      1);
}

TEST_F(ManifestAssetManagerMidSessionLowDiskTest,
       CheckpointBackoffScheduleAndOver24HoursRecovery) {
  base::HistogramTester histogram_tester;
  StartupWithReadyAsset(histogram_tester);

  TriggerDiskSpaceRefresh(base::GiB(4));
  const int calls_after_drop = component_state_.free_disk_space_call_count();

  // Verify polls fire at exact checkpoints: 10m, 30m, 1h, 2h, 6h, 24h.
  const base::TimeDelta step_deltas[] = {
      base::Minutes(10), base::Minutes(20), base::Minutes(30),
      base::Hours(1),    base::Hours(4),    base::Hours(18),
  };
  int expected_polls = 0;
  for (base::TimeDelta step : step_deltas) {
    task_environment_.FastForwardBy(step - base::Seconds(1));
    EXPECT_EQ(component_state_.free_disk_space_call_count(),
              calls_after_drop + expected_polls);
    task_environment_.FastForwardBy(base::Seconds(1));
    ++expected_polls;
    EXPECT_EQ(component_state_.free_disk_space_call_count(),
              calls_after_drop + expected_polls);
  }

  // After 24h, polls repeat every 24h. Recovering at 48h logs `kOver24Hours`.
  task_environment_.FastForwardBy(base::Hours(23));
  EXPECT_EQ(component_state_.free_disk_space_call_count(),
            calls_after_drop + 6);

  component_state_.SetFreeDiskSpace(base::GiB(12));
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_EQ(component_state_.free_disk_space_call_count(),
            calls_after_drop + 7);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.MidSessionLowDiskRecoveryTime."
      "RetainBand",
      ManifestAssetManager::MidSessionLowDiskRecoveryTime::kOver24Hours, 1);
}

TEST_F(ManifestAssetManagerTest,
       OnDemandDownloadFailureTransitionsBackToRegisteredAndRetries) {
  DummyAsset asset = DummyAsset::For("compose");
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);

  // 1. Registration completes and an on-demand foreground download is
  // requested (`is_downloading_on_demand()` -> `kForegroundInstalling`).
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  {
    std::vector<mojom::BrokerAssetInfoPtr> assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kForegroundInstalling);
  }

  // 2. Simulate the on-demand download failing on an unmetered connection
  // (e.g., transient server or unpack error). The asset must clear
  // `is_downloading_on_demand()` and return to `kNotInstalled` instead of
  // remaining permanently stuck in `kForegroundInstalling`.
  ModelSubscriber& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  component_state_.SimulateDownloadFailed(asset.public_key);
  {
    std::vector<mojom::BrokerAssetInfoPtr> assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kNotInstalled);
  }
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kModelToBeInstalled);
  {
    CheckAvailabilityFuture availability_future;
    model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kCompose,
                                            {},
                                            availability_future.GetCallback());
    EXPECT_EQ(availability_future.Get(),
              mojom::ModelUnavailableInfo::New(
                  mojom::ModelUnavailableReason::kPendingAssets, std::nullopt));
  }

  // 3. Immediate user-blocking requests within the per-component failure
  // backoff window are throttled and do not hammer `RequestUpdate()`.
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  {
    std::vector<mojom::BrokerAssetInfoPtr> assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kNotInstalled);
  }
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));

  // 4. Once the failure backoff expires, the automatic retry timer re-requests
  // the on-demand update and completes installation once the asset is
  // installable.
  task_environment_.FastForwardBy(kInitialDownloadRetryDelay);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));
  {
    std::vector<mojom::BrokerAssetInfoPtr> assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kForegroundInstalling);
  }
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kModelToBeInstalled);

  MakeAssetInstallable(asset);
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kSuccess);
  {
    std::vector<mojom::BrokerAssetInfoPtr> assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kReady);
  }

  // Spurious failure notifications for unknown or already-ready assets are
  // ignored.
  component_state_.SimulateDownloadFailed("unknown_public_key");
  component_state_.SimulateDownloadFailed(asset.public_key);
  {
    std::vector<mojom::BrokerAssetInfoPtr> assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kReady);
  }
}

TEST_F(ManifestAssetManagerTest,
       OnDemandDownloadFailureBackoffDoublesAndCapsAtMaxDelay) {
  DummyAsset asset = DummyAsset::For("compose");
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.WasOnDemandUpdateRequested(asset.public_key));

  // Consecutive failures double the retry delay from 5 minutes up to the
  // 6-hour cap.
  static constexpr base::TimeDelta kExpectedDelays[] = {
      base::Minutes(5),   base::Minutes(10), base::Minutes(20),
      base::Minutes(40),  base::Minutes(80), base::Minutes(160),
      base::Minutes(320), base::Hours(6),    base::Hours(6),
  };
  for (base::TimeDelta expected_delay : kExpectedDelays) {
    component_state_.SimulateDownloadFailed(asset.public_key);
    EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));

    // 1 second before the backoff expires, neither the timer nor an explicit
    // user-blocking request starts a download.
    task_environment_.FastForwardBy(expected_delay - base::Seconds(1));
    manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
    EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));

    // Advancing the final second triggers the retry.
    task_environment_.FastForwardBy(base::Seconds(1));
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return component_state_.WasOnDemandUpdateRequested(asset.public_key);
    }));
  }

  // Switching to a metered connection and back to unmetered resets the failure
  // backoff and immediately retries once unmetered.
  component_state_.SimulateDownloadFailed(asset.public_key);
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  component_state_.SetConnectionMetered(true);
  component_state_.SetConnectionMetered(false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));

  // If the connection briefly switches to metered and back to unmetered while
  // an on-demand download is still in flight, a late completion callback from
  // the cancelled attempt must not arm a backoff and must immediately retry.
  component_state_.SetConnectionMetered(true);
  component_state_.SetConnectionMetered(false);
  component_state_.SimulateDownloadFailed(asset.public_key);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));
}

TEST_F(ManifestAssetManagerTest, InstallCapabilityResetsDownloadRetryBackoff) {
  DummyAsset asset = DummyAsset::For("compose").WithAssetId("gemma4_component");
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.WasOnDemandUpdateRequested(asset.public_key));

  // Fail twice so backoff increases from 5 minutes to 10 minutes.
  component_state_.SimulateDownloadFailed(asset.public_key);
  task_environment_.FastForwardBy(kInitialDownloadRetryDelay);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));
  component_state_.SimulateDownloadFailed(asset.public_key);
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));

  // Repeating `SetUseCaseRequested()` within the backoff window is throttled.
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));

  // Explicit user-triggered installation resets backoff and retries
  // immediately.
  manifest_broker_state_->InstallCapability(OnDeviceBaseModel::kGemma4);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));

  // If the user-triggered attempt also fails, backoff starts fresh at
  // `kInitialDownloadRetryDelay` rather than resuming at 20 minutes.
  component_state_.SimulateDownloadFailed(asset.public_key);
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  task_environment_.FastForwardBy(kInitialDownloadRetryDelay -
                                  base::Seconds(1));
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));
}

TEST_F(
    ManifestAssetManagerTest,
    OnDemandDownloadRetriesDoNotDuplicateRegistrationModeAndStopAfterPriorityDecay) {
  DummyAsset asset =
      DummyAsset::For("prompt_api").WithAssetId("nano_v3_gpu_component");
  base::HistogramTester histogram_tester;
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelRegistrationMode."
      "V3NanoGpu",
      ManifestAssetManager::RegistrationMode::kForegroundOnDemand, 1);

  // Automatic retries before `kRecentUsePeriod` (1 day) elapses do not emit
  // duplicate `OnDeviceModelRegistrationMode` samples. Total elapsed time
  // across these delays is 22h35m.
  static constexpr base::TimeDelta kBackoffDelaysWithinRecentUsePeriod[] = {
      base::Minutes(5),   base::Minutes(10), base::Minutes(20),
      base::Minutes(40),  base::Minutes(80), base::Minutes(160),
      base::Minutes(320), base::Hours(6),    base::Hours(6),
  };
  for (base::TimeDelta delay : kBackoffDelaysWithinRecentUsePeriod) {
    component_state_.SimulateDownloadFailed(asset.public_key);
    EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
    task_environment_.FastForwardBy(delay);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return component_state_.WasOnDemandUpdateRequested(asset.public_key);
    }));
  }
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelRegistrationMode."
      "V3NanoGpu",
      ManifestAssetManager::RegistrationMode::kForegroundOnDemand, 1);

  // One more 6-hour retry pushes elapsed time past 1 day (28h35m >
  // `kRecentUsePeriod`). When the retry timer fires, `RecomputeAssetPriorities`
  // decays the asset below `kUserBlocking`, stopping retries indefinitely.
  component_state_.SimulateDownloadFailed(asset.public_key);
  task_environment_.FastForwardBy(kMaxDownloadRetryDelay);
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  task_environment_.FastForwardBy(base::Days(1));
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));

  // Re-requesting after the incomplete registration was uninstalled
  // re-registers the component and clears logged-mode state so a new
  // `kForegroundOnDemand` sample is recorded.
  EXPECT_TRUE(component_state_.WasUninstallRequested(asset.public_key));
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "OptimizationGuide.ModelExecution."
               "OnDeviceModelRegistrationMode.V3NanoGpu",
               ManifestAssetManager::RegistrationMode::kForegroundOnDemand) ==
           2;
  }));
}

TEST_F(ManifestAssetManagerTest,
       RepeatedUserBlockingRequestsRecoverFromLowDiskAndAvoidReadyUpdates) {
  DummyAsset asset = DummyAsset::For("compose");
  component_state_.SetFreeDiskSpace(base::GiB(20) - base::ByteSizeDelta(1));
  MakeAssetsInstallable(DummyManifest().Add(asset));
  Startup();
  base::HistogramTester low_disk_histograms;
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return low_disk_histograms.GetBucketCount(
               "OptimizationGuide.ModelExecution.OnDeviceModelInstallCriteria."
               "AtRegistration.DiskSpaceWhenNotEnoughAvailable",
               19) == 1;
  }));
  EXPECT_FALSE(component_state_.IsRegistered(asset.ToInstallTarget()));

  // Once disk space is restored and the disk-space TTL expires, a subsequent
  // user-blocking request (at the same priority) triggers registration and
  // completes installation.
  component_state_.SetFreeDiskSpace(base::GiB(100));
  task_environment_.FastForwardBy(base::Seconds(11));
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  ASSERT_TRUE(WaitForClient(mojom::OnDeviceFeature::kCompose));

  // Once all required assets are ready, subsequent user-blocking requests (such
  // as repeated `StartSession()` calls after the disk-space TTL expires) do not
  // re-run `UpdateRegistrations()` or request updates.
  task_environment_.FastForwardBy(base::Seconds(11));
  base::HistogramTester histogram_tester;
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  task_environment_.FastForwardBy(base::Seconds(1));
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelEvictableAssetsCount", 0);
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       MeteredConnectionReportsUnavailableAndRecoversWhenUnmetered) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kBestEffort);
  component_state_.SetConnectionMetered(true);
  UpdateManifest(DummyManifest().Add(asset));
  Startup();

  // Toggling connection cost while initial disk space evaluation is still in
  // flight must not prematurely notify the factory before registration.
  component_state_.SetConnectionMetered(false);
  component_state_.SetConnectionMetered(true);

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  {
    CheckAvailabilityFuture availability_future;
    model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kCompose,
                                            {},
                                            availability_future.GetCallback());
    EXPECT_EQ(availability_future.Get(),
              mojom::ModelUnavailableInfo::New(
                  mojom::ModelUnavailableReason::kTransientError,
                  mojom::ModelNotSupportedDetailedReason::kMeteredNetwork));
  }
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kMeteredNetwork);

  // Requesting the use case while metered does not start a foreground download.
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kMeteredNetwork);

  // Switching to unmetered starts the foreground download
  // (`kModelToBeInstalled`), then installs the asset (`kSuccess`).
  component_state_.SetConnectionMetered(false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kModelToBeInstalled);
  {
    CheckAvailabilityFuture pending_future;
    model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kCompose,
                                            {}, pending_future.GetCallback());
    EXPECT_EQ(pending_future.Get(),
              mojom::ModelUnavailableInfo::New(
                  mojom::ModelUnavailableReason::kPendingAssets, std::nullopt));
  }

  MakeAssetInstallable(asset);
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kSuccess);

  // Switching back to a metered connection keeps an installed model available.
  component_state_.SetConnectionMetered(true);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kSuccess);
  CheckAvailabilityFuture ready_future;
  model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kCompose, {},
                                          ready_future.GetCallback());
  EXPECT_FALSE(ready_future.Get());
}

TEST_F(ManifestAssetManagerTest,
       MidDownloadSwitchToMeteredRecoversWhenUnmetered) {
  DummyAsset asset = DummyAsset::For("compose");
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);

  EXPECT_TRUE(component_state_.WaitForRegistration(asset.ToInstallTarget()));
  EXPECT_TRUE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  {
    std::vector<mojom::BrokerAssetInfoPtr> assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kForegroundInstalling);
  }

  // Advance past the disk freshness TTL before switching to metered so eager
  // factory notifications are exercised.
  task_environment_.FastForwardBy(kDiskSpaceFreshnessThreshold +
                                  base::Seconds(1));

  // Switching to metered keeps the in-flight state until CUS reports
  // completion.
  component_state_.SetConnectionMetered(true);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kModelToBeInstalled);
  {
    std::vector<mojom::BrokerAssetInfoPtr> assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kForegroundInstalling);
  }

  // Once the aborted download reports completion on metered, state reverts to
  // `kNotInstalled` and eligibility transitions to `kMeteredNetwork`.
  component_state_.SimulateDownloadFailed(asset.public_key);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kMeteredNetwork);
  {
    std::vector<mojom::BrokerAssetInfoPtr> assets = GetBrokerAssets();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_EQ(assets[0]->state, mojom::BrokerAssetState::kNotInstalled);
  }

  // Switching back to unmetered with stale disk space immediately updates
  // eligibility to `kModelToBeInstalled` and resumes the foreground download.
  task_environment_.FastForwardBy(kDiskSpaceFreshnessThreshold +
                                  base::Seconds(1));
  component_state_.SetConnectionMetered(false);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kModelToBeInstalled);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return component_state_.WasOnDemandUpdateRequested(asset.public_key);
  }));

  MakeAssetInstallable(asset);
  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kSuccess);
}

TEST_F(ManifestAssetManagerTest,
       UnusedUseCaseOnMeteredConnectionReportsMeteredNetwork) {
  DummyAsset shared_asset = DummyAsset::For("compose");
  DummyAsset unused_only_asset = DummyAsset::For("test");

  // `compose` has been used (`kBestEffort`), while `prompt_api` (sharing
  // `shared_asset`) and `test` (`unused_only_asset`) have never been used.
  usage_tracker_.RaisePriority("compose", UsageTracker::Priority::kBestEffort);
  component_state_.SetConnectionMetered(true);

  ManifestBuilder builder;
  builder.Add(shared_asset.asset_id,
              OnDemandComponent(shared_asset.public_key, shared_asset.version));
  builder.Add(unused_only_asset.asset_id,
              OnDemandComponent(unused_only_asset.public_key,
                                unused_only_asset.version));
  builder.Add(
      "shared_recipe",
      BaseModelRecipe(
          FileReference(shared_asset.asset_id, "weights.bin"),
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_CPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_UNSPECIFIED, {}, 100)));
  builder.Add(
      "unused_recipe",
      BaseModelRecipe(
          FileReference(unused_only_asset.asset_id, "weights.bin"),
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_CPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_UNSPECIFIED, {}, 100)));
  builder.Add(
      "shared_solution",
      SolutionRecipe("shared_recipe", FileReference("manifest", "config.pb")));
  builder.Add(
      "unused_solution",
      SolutionRecipe("unused_recipe", FileReference("manifest", "config.pb")));
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "compose"},
              "shared_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "prompt_api"},
              "shared_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "test"},
              "unused_solution");

  auto manifest_component =
      std::make_unique<ManifestComponentDirectory>(builder.Build());
  manifest_component->Add("config.pb", proto::SolutionConfig());
  component_state_.UpdateManifest(std::move(manifest_component));
  Startup();

  EXPECT_TRUE(
      component_state_.WaitForRegistration(shared_asset.ToInstallTarget()));
  EXPECT_FALSE(component_state_.IsRegistered(unused_only_asset.public_key));

  // Used and unused features report `kMeteredNetwork` (`kTransientError`) on
  // a metered connection when required assets are not installed.
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kMeteredNetwork);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kPromptApi),
            OnDeviceModelEligibilityReason::kMeteredNetwork);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kTest),
            OnDeviceModelEligibilityReason::kMeteredNetwork);

  {
    CheckAvailabilityFuture prompt_future;
    model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kPromptApi,
                                            {}, prompt_future.GetCallback());
    EXPECT_EQ(prompt_future.Get(),
              mojom::ModelUnavailableInfo::New(
                  mojom::ModelUnavailableReason::kTransientError,
                  mojom::ModelNotSupportedDetailedReason::kMeteredNetwork));
  }

  // Explicitly requesting uninstall while metered still reports
  // `kMeteredNetwork` (both while uninstalling and once uninstalled), then
  // `kNoOnDeviceFeatureUsed` once unmetered.
  manifest_broker_state_->SetUseCaseRequested("compose", false);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kMeteredNetwork);
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(component_state_.WasUninstallRequested(shared_asset.public_key));
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kMeteredNetwork);

  // Switching to unmetered transitions unused and uninstalled features back to
  // `kNoOnDeviceFeatureUsed` (`kPendingUsage`) without registering
  // `unused_only_asset`.
  component_state_.SetConnectionMetered(false);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kPromptApi),
            OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kTest),
            OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed);
  EXPECT_FALSE(component_state_.IsRegistered(unused_only_asset.public_key));

  {
    CheckAvailabilityFuture prompt_future;
    model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kPromptApi,
                                            {}, prompt_future.GetCallback());
    EXPECT_EQ(prompt_future.Get(),
              mojom::ModelUnavailableInfo::New(
                  mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
    CheckAvailabilityFuture test_future;
    model_broker_client_->CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                            test_future.GetCallback());
    EXPECT_EQ(test_future.Get(),
              mojom::ModelUnavailableInfo::New(
                  mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
  }
}

TEST_F(ManifestAssetManagerTest,
       LowDiskSpaceOnMeteredConnectionReportsInsufficientDiskSpace) {
  DummyAsset asset = DummyAsset::For("compose");
  UpdateManifest(DummyManifest().Add(asset));
  Startup();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kCompose) ==
           OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed;
  }));

  // Drop free disk space below the on-demand threshold while metered; because
  // low disk space blocks installation regardless of network, report
  // `kInsufficientDiskSpace` rather than `kMeteredNetwork`.
  task_environment_.FastForwardBy(kDiskSpaceFreshnessThreshold +
                                  base::Seconds(1));
  component_state_.SetFreeDiskSpace(base::GiB(1));
  component_state_.SetConnectionMetered(true);
  manifest_broker_state_->SetUseCaseRequested(asset.use_case, true);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return manifest_broker_state_->GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kCompose) ==
           OnDeviceModelEligibilityReason::kInsufficientDiskSpace;
  }));
  EXPECT_FALSE(component_state_.IsRegistered(asset.public_key));
}

TEST_F(ManifestAssetManagerTest,
       MultiAssetRecipeWithOneMissingAssetReportsMeteredNetwork) {
  DummyAsset base_asset =
      DummyAsset::For("base").WithAssetId("gemma4_component");
  DummyAsset adapt_asset = DummyAsset::For("compose").WithVersion("12345");

  // Only `base_asset` is installable initially; `adapt_asset` is missing.
  MakeAssetInstallable(base_asset);

  ManifestBuilder builder;
  builder.Add(base_asset.asset_id,
              OnDemandComponent(base_asset.public_key, base_asset.version));
  builder.Add(adapt_asset.asset_id,
              OnDemandComponent(adapt_asset.public_key, adapt_asset.version));
  builder.Add("base_recipe",
              BaseModelRecipe(
                  FileReference(base_asset.asset_id, "weights.bin"),
                  BaseModelRecipeArgs(
                      proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                      proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY,
                      {}, 100)));
  builder.Add(
      "adapt_recipe",
      AdaptationRecipe("base_recipe", FileReference(adapt_asset.asset_id,
                                                    "adaptation_weights.bin")));
  builder.Add(
      "base_solution",
      SolutionRecipe("base_recipe", FileReference("manifest", "config.pb")));
  builder.Add(
      "adapt_solution",
      SolutionRecipe("adapt_recipe", FileReference("manifest", "config.pb")));
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "prompt_api"},
              "base_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "compose"},
              "adapt_solution");

  auto manifest_component =
      std::make_unique<ManifestComponentDirectory>(builder.Build());
  manifest_component->Add("config.pb", proto::SolutionConfig());
  component_state_.UpdateManifest(std::move(manifest_component));

  Startup();
  manifest_broker_state_->SetUseCaseRequested("prompt_api", true);
  manifest_broker_state_->SetUseCaseRequested("compose", true);

  EXPECT_TRUE(
      component_state_.WaitForRegistration(base_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(adapt_asset.ToInstallTarget()));

  auto& prompt_subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kPromptApi);
  base::test::TestFuture<base::WeakPtr<ModelClient>> prompt_client_future;
  prompt_subscriber.WaitForClient(prompt_client_future.GetCallback());
  EXPECT_TRUE(prompt_client_future.Get());
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kPromptApi),
            OnDeviceModelEligibilityReason::kSuccess);

  // Switch to metered while `base_asset` is installed and `adapt_asset` is not.
  component_state_.SimulateDownloadFailed(adapt_asset.public_key);
  component_state_.SetConnectionMetered(true);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kPromptApi),
            OnDeviceModelEligibilityReason::kSuccess);
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kMeteredNetwork);

  // Once unmetered and `adapt_asset` becomes installable, `compose` succeeds.
  component_state_.SetConnectionMetered(false);
  component_state_.UpdateModelAdaptation(
      adapt_asset.public_key,
      std::make_unique<FakeAdaptationAsset>(FakeAdaptationAsset::Content{
          .weight = 42,
      }));
  auto& compose_subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  base::test::TestFuture<base::WeakPtr<ModelClient>> compose_client_future;
  compose_subscriber.WaitForClient(compose_client_future.GetCallback());
  EXPECT_TRUE(compose_client_future.Get());
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kSuccess);
}

TEST_F(ManifestAssetManagerTest,
       DiskSpaceWhenNotEnoughAvailableNotLoggedForUnrequestedAssets) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kOnDeviceModelUsageTracking,
      {{"recent_use_period", "15d"}, {"retention_period", "30d"}});

  base::HistogramTester histogram_tester;
  DummyAsset unrequested_asset =
      DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
  DummyAsset retain_only_asset =
      DummyAsset::For("test").WithAssetId("classifier_component");
  usage_tracker_.RaisePriority(retain_only_asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  task_environment_.FastForwardBy(base::Days(16));
  component_state_.SetFreeDiskSpace(base::GiB(19));

  UpdateManifest(DummyManifest().Add(unrequested_asset).Add(retain_only_asset));
  Startup();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(
      component_state_.IsRegistered(unrequested_asset.ToInstallTarget()));
  EXPECT_FALSE(
      component_state_.IsRegistered(retain_only_asset.ToInstallTarget()));
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelInstallCriteria."
      "AtRegistration.DiskSpaceWhenNotEnoughAvailable",
      0);
}

TEST_F(ManifestAssetManagerTest,
       DiskSpaceWhenNotEnoughAvailableLoggedOncePerTransition) {
  base::HistogramTester histogram_tester;
  DummyAsset gpu_asset =
      DummyAsset::For("compose").WithAssetId("nano_v3_gpu_component");
  DummyAsset classifier_asset =
      DummyAsset::For("test").WithAssetId("classifier_component");
  usage_tracker_.RaisePriority(gpu_asset.use_case,
                               UsageTracker::Priority::kBestEffort);
  usage_tracker_.RaisePriority(classifier_asset.use_case,
                               UsageTracker::Priority::kBestEffort);
  component_state_.SetFreeDiskSpace(base::GiB(19));

  UpdateManifest(DummyManifest().Add(gpu_asset).Add(classifier_asset));
  Startup();
  task_environment_.RunUntilIdle();

  // Trigger repeated UpdateRegistrations() passes (including a stale disk space
  // re-evaluation) while still insufficient.
  const int disk_checks_before_recheck =
      component_state_.free_disk_space_call_count();
  manifest_broker_state_->SetUseCaseRequested(gpu_asset.use_case, true);
  task_environment_.FastForwardBy(base::Seconds(11));
  manifest_broker_state_->SetUseCaseRequested(classifier_asset.use_case, true);
  task_environment_.RunUntilIdle();
  EXPECT_GT(component_state_.free_disk_space_call_count(),
            disk_checks_before_recheck);

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelInstallCriteria."
      "AtRegistration.DiskSpaceWhenNotEnoughAvailable",
      19, 1);

  // Disk space recovers to sufficient (>= 20 GiB).
  component_state_.SetFreeDiskSpace(base::GiB(25));
  task_environment_.FastForwardBy(base::Seconds(11));
  UpdateManifest(DummyManifest().Add(gpu_asset).Add(classifier_asset));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(gpu_asset.ToInstallTarget()));
  EXPECT_TRUE(
      component_state_.WaitForRegistration(classifier_asset.ToInstallTarget()));

  // Disk space drops back below 20 GiB (Sufficient -> Insufficient transition)
  // when a new target version is demanded.
  component_state_.SetFreeDiskSpace(base::GiB(18));
  task_environment_.FastForwardBy(base::Seconds(11));
  UpdateManifest(DummyManifest()
                     .Add(gpu_asset.WithVersion("2.0.0.0"))
                     .Add(classifier_asset.WithVersion("2.0.0.0")));
  task_environment_.RunUntilIdle();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelInstallCriteria."
      "AtRegistration.DiskSpaceWhenNotEnoughAvailable",
      2);
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelInstallCriteria."
      "AtRegistration.DiskSpaceWhenNotEnoughAvailable",
      18, 1);
}

TEST_F(ManifestAssetManagerTest,
       AlreadyInstalledAssetBecomesReadyOnMeteredConnection) {
  DummyAsset asset = DummyAsset::For("compose");
  usage_tracker_.RaisePriority(asset.use_case,
                               UsageTracker::Priority::kUserBlocking);
  MakeAssetsInstallable(DummyManifest().Add(asset));
  component_state_.SetInstalled(asset.ToInstallTarget());
  component_state_.SetConnectionMetered(true);
  Startup();

  auto& subscriber =
      model_broker_client_->GetSubscriber(mojom::OnDeviceFeature::kCompose);
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());
  EXPECT_EQ(manifest_broker_state_->GetOnDeviceModelEligibility(
                mojom::OnDeviceFeature::kCompose),
            OnDeviceModelEligibilityReason::kSuccess);
  EXPECT_FALSE(component_state_.WasOnDemandUpdateRequested(asset.public_key));
  EXPECT_FALSE(component_state_.WasBackgroundUpdateRequested(asset.public_key));
}
}  // namespace
}  // namespace optimization_guide
