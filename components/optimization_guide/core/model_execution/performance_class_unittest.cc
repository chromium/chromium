// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/performance_class.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/memory/safe_ref.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/prefs/testing_pref_service.h"
#include "components/version_info/version_info.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "services/on_device_model/public/cpp/cpu.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/cpp/service_client.h"
#include "services/on_device_model/public/cpp/test_support/fake_service.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {

namespace {

TEST(PerformanceClassTest, IsPerformanceClassCompatible) {
  EXPECT_FALSE(IsPerformanceClassCompatible(
      "4,6", OnDeviceModelPerformanceClass::kError));
  EXPECT_TRUE(IsPerformanceClassCompatible(
      "4,6", OnDeviceModelPerformanceClass::kMedium));
  EXPECT_FALSE(IsPerformanceClassCompatible(
      "4,6", OnDeviceModelPerformanceClass::kHigh));
  EXPECT_TRUE(IsPerformanceClassCompatible(
      "4,6", OnDeviceModelPerformanceClass::kVeryHigh));
}

TEST(PerformanceClassTest, UpdatePrefs) {
  TestingPrefServiceSimple prefs_;
  model_execution::prefs::RegisterLocalStatePrefs(prefs_.registry());

  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kUnknown);

  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kMedium);

  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kMedium);
}

TEST(PerformanceClassTest, ConvertFromMojom) {
  // Converting from mojom should not be lossy.
  using PerformanceClass = on_device_model::mojom::PerformanceClass;
  std::vector<PerformanceClass> inputs{
      PerformanceClass::kError,      PerformanceClass::kVeryLow,
      PerformanceClass::kLow,        PerformanceClass::kMedium,
      PerformanceClass::kHigh,       PerformanceClass::kVeryHigh,
      PerformanceClass::kGpuBlocked, PerformanceClass::kFailedToLoadLibrary,
  };
  std::set<OnDeviceModelPerformanceClass> outputs;
  for (auto mojo_val : inputs) {
    outputs.insert(ConvertToOnDeviceModelPerformanceClass(mojo_val));
  }
  EXPECT_EQ(outputs.size(), inputs.size());
}

TEST(PerformanceClassTest, GroupsAreUnique) {
  // Synthetic trial groups should be distinct.
  std::vector<OnDeviceModelPerformanceClass> inputs{
      OnDeviceModelPerformanceClass::kError,
      OnDeviceModelPerformanceClass::kVeryLow,
      OnDeviceModelPerformanceClass::kLow,
      OnDeviceModelPerformanceClass::kMedium,
      OnDeviceModelPerformanceClass::kHigh,
      OnDeviceModelPerformanceClass::kVeryHigh,
      OnDeviceModelPerformanceClass::kGpuBlocked,
      OnDeviceModelPerformanceClass::kGpuBlockedCpuAdapter,
      OnDeviceModelPerformanceClass::kGpuConfigError,
      OnDeviceModelPerformanceClass::kFailedToLoadLibrary,
      OnDeviceModelPerformanceClass::kServiceCrash,
  };
  std::set<std::string> outputs;
  for (auto mojo_val : inputs) {
    outputs.insert(
        std::string(SyntheticTrialGroupForPerformanceClass(mojo_val)));
  }
  EXPECT_EQ(outputs.size(), inputs.size());
}

class PerformanceClassPossibleHintsTest : public testing::Test {
 public:
  PerformanceClassPossibleHintsTest()
      : client_(base::BindRepeating(
            [](::mojo::PendingReceiver<
                on_device_model::mojom::OnDeviceModelService>) {})) {
    model_execution::prefs::RegisterLocalStatePrefs(prefs_.registry());
    UpdatePerformanceClassPref(&prefs_,
                               OnDeviceModelPerformanceClass::kUnknown);
    classifier_ =
        std::make_unique<PerformanceClassifier>(&prefs_, client_.GetSafeRef());
  }

  void SetUp() override {
    if (!on_device_model::IsCpuCapable()) {
      GTEST_SKIP() << "CPU not supported";
    }
  }

 protected:
  TestingPrefServiceSimple& prefs() { return prefs_; }
  PerformanceClassifier& classifier() { return *classifier_; }

 private:
  TestingPrefServiceSimple prefs_;
  on_device_model::ServiceClient client_;
  std::unique_ptr<PerformanceClassifier> classifier_;
};

TEST_F(PerformanceClassPossibleHintsTest, VeryLowDevice) {
  UpdatePerformanceClassPref(&prefs(), OnDeviceModelPerformanceClass::kVeryLow);
  EXPECT_THAT(
      classifier().GetPossibleHints(),
      testing::ElementsAre(proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_CPU));
}

TEST_F(PerformanceClassPossibleHintsTest, LowDevice) {
  UpdatePerformanceClassPref(&prefs(), OnDeviceModelPerformanceClass::kLow);
  EXPECT_THAT(classifier().GetPossibleHints(),
              testing::ElementsAre(
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_FASTEST_INFERENCE,
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_CPU));
}

TEST_F(PerformanceClassPossibleHintsTest, MediumDevice) {
  UpdatePerformanceClassPref(&prefs(), OnDeviceModelPerformanceClass::kMedium);
  EXPECT_THAT(classifier().GetPossibleHints(),
              testing::ElementsAre(
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_FASTEST_INFERENCE,
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_CPU));
}

TEST_F(PerformanceClassPossibleHintsTest, HighDevice) {
  UpdatePerformanceClassPref(&prefs(), OnDeviceModelPerformanceClass::kHigh);
  EXPECT_THAT(classifier().GetPossibleHints(),
              testing::ElementsAre(
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_HIGHEST_QUALITY,
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_FASTEST_INFERENCE,
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_CPU));
}

TEST_F(PerformanceClassPossibleHintsTest, VeryHighDevice) {
  UpdatePerformanceClassPref(&prefs(),
                             OnDeviceModelPerformanceClass::kVeryHigh);
  EXPECT_THAT(classifier().GetPossibleHints(),
              testing::ElementsAre(
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_HIGHEST_QUALITY,
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_FASTEST_INFERENCE,
                  proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_CPU));
}

TEST_F(PerformanceClassPossibleHintsTest, ForceCpu) {
  base::test::ScopedFeatureList scoped_feature_list(
      on_device_model::features::kOnDeviceModelForceCpuBackend);
  UpdatePerformanceClassPref(&prefs(),
                             OnDeviceModelPerformanceClass::kVeryHigh);
  EXPECT_THAT(
      classifier().GetPossibleHints(),
      testing::ElementsAre(proto::ON_DEVICE_MODEL_PERFORMANCE_HINT_CPU));
}

class PerformanceClassCapabilitiesTest : public testing::Test {
 public:
  PerformanceClassCapabilitiesTest()
      : client_(base::BindRepeating(
            [](::mojo::PendingReceiver<
                on_device_model::mojom::OnDeviceModelService>) {})) {
    model_execution::prefs::RegisterLocalStatePrefs(prefs_.registry());
    UpdatePerformanceClassPref(&prefs_,
                               OnDeviceModelPerformanceClass::kUnknown);
    classifier_ =
        std::make_unique<PerformanceClassifier>(&prefs_, client_.GetSafeRef());
  }

 protected:
  TestingPrefServiceSimple& prefs() { return prefs_; }
  PerformanceClassifier& classifier() { return *classifier_; }

 private:
  TestingPrefServiceSimple prefs_;
  on_device_model::ServiceClient client_;
  std::unique_ptr<PerformanceClassifier> classifier_;
};

TEST_F(PerformanceClassCapabilitiesTest,
       SupportsAudioInput_GpuCapable_HighVram) {
  UpdatePerformanceClassPref(&prefs(), OnDeviceModelPerformanceClass::kHigh);
  UpdateVramPref(&prefs(), 6144);
  EXPECT_TRUE(classifier().SupportsAudioInput());
}

TEST_F(PerformanceClassCapabilitiesTest,
       SupportsAudioInput_GpuCapable_LowVram) {
  UpdatePerformanceClassPref(&prefs(), OnDeviceModelPerformanceClass::kHigh);
  UpdateVramPref(&prefs(), 5000);
  EXPECT_FALSE(classifier().SupportsAudioInput());
}

TEST_F(PerformanceClassCapabilitiesTest,
       GetPossibleOnDeviceCapabilities_ThinkingCapableDevice) {
  UpdatePerformanceClassPref(&prefs(), OnDeviceModelPerformanceClass::kHigh);
  EXPECT_TRUE(classifier().GetPossibleOnDeviceCapabilities().Has(
      on_device_model::CapabilityFlags::kThinking));
}

TEST_F(PerformanceClassCapabilitiesTest,
       GetPossibleOnDeviceCapabilities_ThinkingIncapableDevice) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      on_device_model::features::kOnDeviceModelCpuBackend);
  UpdatePerformanceClassPref(&prefs(), OnDeviceModelPerformanceClass::kVeryLow);
  EXPECT_FALSE(classifier().GetPossibleOnDeviceCapabilities().Has(
      on_device_model::CapabilityFlags::kThinking));
}

class PerformanceClassifierTest : public testing::Test {
 protected:
  PerformanceClassifierTest() {
    model_execution::prefs::RegisterLocalStatePrefs(prefs_.registry());
  }

  void SetUp() override {
    classifier_ = std::make_unique<PerformanceClassifier>(
        &prefs_, service_client_.GetSafeRef());
  }

  void TearDown() override { classifier_.reset(); }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
  on_device_model::ServiceClient service_client_{base::BindRepeating(
      [](mojo::PendingReceiver<on_device_model::mojom::OnDeviceModelService>) {
      })};
  std::unique_ptr<PerformanceClassifier> classifier_;
};

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_SignificantChange) {
  // Set initial performance class.
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kLow);
  UpdateDeviceInfoPrefs(
      &prefs_, on_device_model::mojom::DeviceInfo(0x1234, 0x5678, "1.0.0",
                                                  false, std::nullopt));

  // Create performance info with a significant change (Error is always
  // significant).
  auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
  perf_info->performance_class =
      on_device_model::mojom::PerformanceClass::kError;
  perf_info->vram_mb = 1024;

  auto device_info = on_device_model::mojom::DeviceInfo::New();
  device_info->vendor_id = 0x1234;        // Same as before.
  device_info->device_id = 0x5678;        // Same as before.
  device_info->driver_version = "1.0.0";  // Same as before.
  device_info->supports_fp16 = false;

  classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                          std::move(device_info));

  // Should update prefs due to significant performance change.
  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kError);
}

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_DeviceInfoChanged) {
  // Set initial performance class and device info.
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kMedium);
  UpdateDeviceInfoPrefs(
      &prefs_, on_device_model::mojom::DeviceInfo(0x1234, 0x5678, "1.0.0",
                                                  false, std::nullopt));

  // Create performance info with same class but different device info.
  auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
  perf_info->performance_class =
      on_device_model::mojom::PerformanceClass::kMedium;
  perf_info->vram_mb = 1024;

  auto device_info = on_device_model::mojom::DeviceInfo::New();
  device_info->vendor_id = 0xABCD;  // Different vendor ID.
  device_info->device_id = 0x5678;
  device_info->driver_version = "1.0.0";
  device_info->supports_fp16 = false;

  classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                          std::move(device_info));

  // Should update prefs due to device info change.
  std::string expected_gpu_id = "abcd:5678:1.0.0";
  EXPECT_EQ(
      prefs_.GetString(
          model_execution::prefs::localstate::kOnDevicePerformanceClassGPUId),
      expected_gpu_id);
}

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_InsignificantChange) {
  // Set initial performance class in VeryLow-VeryHigh range.
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kVeryHigh);
  UpdateDeviceInfoPrefs(
      &prefs_, on_device_model::mojom::DeviceInfo(0x1234, 0x5678, "1.0.0",
                                                  false, std::nullopt));

  // Create performance info with downgrade to medium, typically this happens
  // when the user is now on battery power.
  auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
  perf_info->performance_class =
      on_device_model::mojom::PerformanceClass::kMedium;
  perf_info->vram_mb = 1024;

  auto device_info = on_device_model::mojom::DeviceInfo::New();
  device_info->vendor_id = 0x1234;        // Same as before.
  device_info->device_id = 0x5678;        // Same as before.
  device_info->driver_version = "1.0.0";  // Same as before.
  device_info->supports_fp16 = false;

  classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                          std::move(device_info));
  // Performance class should remain unchanged.
  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kVeryHigh);
}

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_SuppressedDowngradeUpdatesVersion) {
  // A suppressed run-to-run downgrade should still advance the stored browser
  // version so that classification is not re-run on every startup.
  base::HistogramTester histogram_tester;
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kVeryHigh);
  UpdateDeviceInfoPrefs(
      &prefs_, on_device_model::mojom::DeviceInfo(0x1234, 0x5678, "1.0.0",
                                                  false, std::nullopt));
  prefs_.SetString(
      model_execution::prefs::localstate::kOnDevicePerformanceClassVersion,
      "0.0.0.0");

  auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
  perf_info->performance_class =
      on_device_model::mojom::PerformanceClass::kMedium;
  perf_info->vram_mb = 1024;

  auto device_info = on_device_model::mojom::DeviceInfo::New();
  device_info->vendor_id = 0x1234;        // Same as before.
  device_info->device_id = 0x5678;        // Same as before.
  device_info->driver_version = "1.0.0";  // Same as before.
  device_info->supports_fp16 = false;

  classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                          std::move(device_info));

  // The downgrade is suppressed, so the performance class is unchanged.
  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kVeryHigh);
  // The version pref is advanced to the current browser version regardless.
  EXPECT_EQ(
      prefs_.GetString(
          model_execution::prefs::localstate::kOnDevicePerformanceClassVersion),
      version_info::GetVersionNumber());
  // Histograms still record the newly evaluated class and transition.
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelPerformanceClass",
      OnDeviceModelPerformanceClass::kMedium, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelPerformanceClassTransition.VeryHigh",
      OnDeviceModelPerformanceClass::kMedium, 1);
}

TEST_F(PerformanceClassifierTest, OnDeviceAndPerformanceInfo_ServiceCrash) {
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kMedium);
  base::test::TestFuture<void> future;
  classifier_->EnsurePerformanceClassAvailable(future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kServiceCrash);
}

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_SameDeviceUpgrade) {
  // Same device, moving from a lower to a higher class. An upgrade is always
  // significant, so the performance class should be updated.
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kLow);
  UpdateDeviceInfoPrefs(
      &prefs_, on_device_model::mojom::DeviceInfo(0x1234, 0x5678, "1.0.0",
                                                  false, std::nullopt));

  auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
  perf_info->performance_class =
      on_device_model::mojom::PerformanceClass::kHigh;
  perf_info->vram_mb = 1024;

  auto device_info = on_device_model::mojom::DeviceInfo::New();
  device_info->vendor_id = 0x1234;        // Same as before.
  device_info->device_id = 0x5678;        // Same as before.
  device_info->driver_version = "1.0.0";  // Same as before.
  device_info->supports_fp16 = false;

  classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                          std::move(device_info));

  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kHigh);
}

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_DeviceChangedUpgrade) {
  // Device info changed and moving from a lower to a higher class. The changed
  // device info alone forces an update.
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kLow);
  UpdateDeviceInfoPrefs(
      &prefs_, on_device_model::mojom::DeviceInfo(0x1234, 0x5678, "1.0.0",
                                                  false, std::nullopt));

  auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
  perf_info->performance_class =
      on_device_model::mojom::PerformanceClass::kHigh;
  perf_info->vram_mb = 1024;

  auto device_info = on_device_model::mojom::DeviceInfo::New();
  device_info->vendor_id = 0xABCD;  // Different vendor ID.
  device_info->device_id = 0x5678;
  device_info->driver_version = "1.0.0";
  device_info->supports_fp16 = false;

  classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                          std::move(device_info));

  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kHigh);
  EXPECT_EQ(
      prefs_.GetString(
          model_execution::prefs::localstate::kOnDevicePerformanceClassGPUId),
      "abcd:5678:1.0.0");
}

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_DeviceChangedDowngrade) {
  // Device info changed and moving from a higher to a lower class. A downgrade
  // on the same device would be suppressed as run-to-run variation, but a
  // genuine device change must still be recorded.
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kHigh);
  UpdateDeviceInfoPrefs(
      &prefs_, on_device_model::mojom::DeviceInfo(0x1234, 0x5678, "1.0.0",
                                                  false, std::nullopt));

  auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
  perf_info->performance_class = on_device_model::mojom::PerformanceClass::kLow;
  perf_info->vram_mb = 1024;

  auto device_info = on_device_model::mojom::DeviceInfo::New();
  device_info->vendor_id = 0xABCD;  // Different vendor ID.
  device_info->device_id = 0x5678;
  device_info->driver_version = "1.0.0";
  device_info->supports_fp16 = false;

  classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                          std::move(device_info));

  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kLow);
}

TEST_F(PerformanceClassifierTest,
       EnsurePerformanceClassAvailable_PreservesServiceDisconnectReasons) {
  struct TestCase {
    OnDeviceModelPerformanceClass initial_cached_class;
    std::string_view expected_transition_suffix;
    on_device_model::ServiceDisconnectReason disconnect_reason;
    OnDeviceModelPerformanceClass expected_class;
  };
  static constexpr TestCase kTestCases[] = {
      {OnDeviceModelPerformanceClass::kUnknown, "Unknown",
       on_device_model::ServiceDisconnectReason::kGpuBlocked,
       OnDeviceModelPerformanceClass::kGpuBlocked},
      {OnDeviceModelPerformanceClass::kMedium, "Medium",
       on_device_model::ServiceDisconnectReason::kGpuBlockedCpuAdapter,
       OnDeviceModelPerformanceClass::kGpuBlockedCpuAdapter},
      {OnDeviceModelPerformanceClass::kLow, "Low",
       on_device_model::ServiceDisconnectReason::kGpuConfigError,
       OnDeviceModelPerformanceClass::kGpuConfigError},
      {OnDeviceModelPerformanceClass::kHigh, "High",
       on_device_model::ServiceDisconnectReason::kFailedToLoadLibrary,
       OnDeviceModelPerformanceClass::kFailedToLoadLibrary},
      {OnDeviceModelPerformanceClass::kVeryHigh, "VeryHigh",
       on_device_model::ServiceDisconnectReason::kUnspecified,
       OnDeviceModelPerformanceClass::kServiceCrash},
  };

  for (const TestCase& test_case : kTestCases) {
    SCOPED_TRACE(test_case.expected_transition_suffix);
    TestingPrefServiceSimple local_prefs;
    model_execution::prefs::RegisterLocalStatePrefs(local_prefs.registry());
    if (test_case.initial_cached_class !=
        OnDeviceModelPerformanceClass::kUnknown) {
      UpdatePerformanceClassPref(&local_prefs, test_case.initial_cached_class);
      local_prefs.SetString(
          model_execution::prefs::localstate::kOnDevicePerformanceClassVersion,
          "0.0.0.0");
    }

    on_device_model::FakeOnDeviceServiceSettings fake_settings;
    fake_settings.service_disconnect_reason = test_case.disconnect_reason;
    on_device_model::FakeServiceLauncher fake_launcher(&fake_settings);
    on_device_model::ServiceClient client(fake_launcher.LaunchFn());

    PerformanceClassifier classifier(&local_prefs, client.GetSafeRef());
    base::HistogramTester histogram_tester;
    base::test::TestFuture<void> future;
    classifier.EnsurePerformanceClassAvailable(future.GetCallback());
    ASSERT_TRUE(future.Wait());

    EXPECT_EQ(classifier.GetPerformanceClass(), test_case.expected_class);
    EXPECT_EQ(PerformanceClassFromPref(local_prefs), test_case.expected_class);
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution.OnDeviceModelPerformanceClass",
        test_case.expected_class, 1);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({"OptimizationGuide.ModelExecution."
                      "OnDeviceModelPerformanceClassTransition.",
                      test_case.expected_transition_suffix}),
        test_case.expected_class, 1);
  }
}

TEST_F(PerformanceClassifierTest,
       EnsurePerformanceClassAvailable_DisconnectNotifiesAllSubscribers) {
  TestingPrefServiceSimple local_prefs;
  model_execution::prefs::RegisterLocalStatePrefs(local_prefs.registry());

  on_device_model::FakeOnDeviceServiceSettings fake_settings;
  fake_settings.service_disconnect_reason =
      on_device_model::ServiceDisconnectReason::kGpuBlocked;
  on_device_model::FakeServiceLauncher fake_launcher(&fake_settings);
  on_device_model::ServiceClient client(fake_launcher.LaunchFn());

  std::optional<on_device_model::ServiceDisconnectReason> other_reason;
  base::CallbackListSubscription other_subscription =
      client.AddOnDisconnectCallback(base::BindLambdaForTesting(
          [&](on_device_model::ServiceDisconnectReason reason) {
            other_reason = reason;
            // Reconnecting the service in an earlier disconnect listener must
            // not interfere with PerformanceClassifier's disconnect handling.
            fake_settings.service_disconnect_reason.reset();
            client.AddPendingUsage();
          }));

  PerformanceClassifier classifier(&local_prefs, client.GetSafeRef());
  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> future;
  classifier.EnsurePerformanceClassAvailable(future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_EQ(other_reason,
            on_device_model::ServiceDisconnectReason::kGpuBlocked);
  EXPECT_EQ(classifier.GetPerformanceClass(),
            OnDeviceModelPerformanceClass::kGpuBlocked);
  EXPECT_EQ(PerformanceClassFromPref(local_prefs),
            OnDeviceModelPerformanceClass::kGpuBlocked);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelPerformanceClass",
      OnDeviceModelPerformanceClass::kGpuBlocked, 1);
}

TEST_F(PerformanceClassifierTest,
       EnsurePerformanceClassAvailable_ClearsSubscriptionAfterReply) {
  TestingPrefServiceSimple local_prefs;
  model_execution::prefs::RegisterLocalStatePrefs(local_prefs.registry());

  on_device_model::FakeOnDeviceServiceSettings fake_settings;
  fake_settings.performance_class =
      on_device_model::mojom::PerformanceClass::kHigh;
  on_device_model::FakeServiceLauncher fake_launcher(&fake_settings);
  on_device_model::ServiceClient client(fake_launcher.LaunchFn());

  PerformanceClassifier classifier(&local_prefs, client.GetSafeRef());
  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> future;
  classifier.EnsurePerformanceClassAvailable(future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_EQ(classifier.GetPerformanceClass(),
            OnDeviceModelPerformanceClass::kHigh);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelPerformanceClass",
      OnDeviceModelPerformanceClass::kHigh, 1);

  // A subsequent disconnect after classification completes must not overwrite
  // the performance class or emit another histogram sample.
  base::test::TestFuture<on_device_model::ServiceDisconnectReason>
      disconnect_future;
  base::CallbackListSubscription subscription =
      client.AddOnDisconnectCallback(disconnect_future.GetRepeatingCallback());
  fake_launcher.CrashService();
  EXPECT_EQ(disconnect_future.Take(),
            on_device_model::ServiceDisconnectReason::kUnspecified);

  EXPECT_EQ(classifier.GetPerformanceClass(),
            OnDeviceModelPerformanceClass::kHigh);
  EXPECT_EQ(PerformanceClassFromPref(local_prefs),
            OnDeviceModelPerformanceClass::kHigh);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelPerformanceClass",
      OnDeviceModelPerformanceClass::kHigh, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelPerformanceClassTransition.Unknown",
      OnDeviceModelPerformanceClass::kHigh, 1);
}

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_BlockedDeviceInfoReasons) {
  struct TestCase {
    on_device_model::mojom::GpuBlockedReason gpu_blocked_reason;
    OnDeviceModelPerformanceClass expected_class;
  };
  static constexpr TestCase kTestCases[] = {
      {on_device_model::mojom::GpuBlockedReason::kBlocklisted,
       OnDeviceModelPerformanceClass::kGpuBlocked},
      {on_device_model::mojom::GpuBlockedReason::kBlocklistedForCpuAdapter,
       OnDeviceModelPerformanceClass::kGpuBlockedCpuAdapter},
      {on_device_model::mojom::GpuBlockedReason::kGpuConfigError,
       OnDeviceModelPerformanceClass::kGpuConfigError},
  };

  for (const TestCase& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "gpu_blocked_reason="
                 << static_cast<int>(test_case.gpu_blocked_reason));
    base::HistogramTester histogram_tester;
    UpdatePerformanceClassPref(&prefs_,
                               OnDeviceModelPerformanceClass::kUnknown);
    UpdateDeviceInfoPrefs(&prefs_, on_device_model::mojom::DeviceInfo());

    auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
    perf_info->performance_class =
        on_device_model::mojom::PerformanceClass::kGpuBlocked;
    perf_info->vram_mb = 0;

    auto device_info = on_device_model::mojom::DeviceInfo::New();
    device_info->vendor_id = 0x1414;
    device_info->device_id = 0x008c;
    device_info->driver_version = "10.0.22621.1";
    device_info->supports_fp16 = false;
    device_info->gpu_blocked_reason = test_case.gpu_blocked_reason;

    classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                            std::move(device_info));

    EXPECT_EQ(PerformanceClassFromPref(prefs_), test_case.expected_class);
    EXPECT_FALSE(classifier_->IsDeviceGPUCapable());
    EXPECT_EQ(
        prefs_.GetString(
            model_execution::prefs::localstate::kOnDevicePerformanceClassGPUId),
        "1414:8c:10.0.22621.1");
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution.OnDeviceModelPerformanceClass",
        test_case.expected_class, 1);
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution."
        "OnDeviceModelPerformanceClassTransition.Unknown",
        test_case.expected_class, 1);
  }
}

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_SameGpuBlockedCpuAdapterNotSuppressed) {
  base::HistogramTester histogram_tester;
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kHigh);
  UpdateDeviceInfoPrefs(
      &prefs_, on_device_model::mojom::DeviceInfo(
                   0x1414, 0x008c, "10.0.22621.1", false, std::nullopt));

  auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
  perf_info->performance_class =
      on_device_model::mojom::PerformanceClass::kGpuBlocked;
  perf_info->vram_mb = 0;

  auto device_info = on_device_model::mojom::DeviceInfo::New();
  device_info->vendor_id = 0x1414;
  device_info->device_id = 0x008c;
  device_info->driver_version = "10.0.22621.1";
  device_info->supports_fp16 = false;
  device_info->gpu_blocked_reason =
      on_device_model::mojom::GpuBlockedReason::kBlocklistedForCpuAdapter;

  classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                          std::move(device_info));

  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kGpuBlockedCpuAdapter);
  EXPECT_FALSE(classifier_->IsDeviceGPUCapable());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelPerformanceClass",
      OnDeviceModelPerformanceClass::kGpuBlockedCpuAdapter, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelPerformanceClassTransition.High",
      OnDeviceModelPerformanceClass::kGpuBlockedCpuAdapter, 1);
}

TEST_F(PerformanceClassifierTest,
       OnDeviceAndPerformanceInfo_ExplicitNotBlockedRecordsTransition) {
  base::HistogramTester histogram_tester;
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kLow);
  UpdateDeviceInfoPrefs(
      &prefs_, on_device_model::mojom::DeviceInfo(0x1234, 0x5678, "1.0.0",
                                                  false, std::nullopt));

  auto perf_info = on_device_model::mojom::DevicePerformanceInfo::New();
  perf_info->performance_class =
      on_device_model::mojom::PerformanceClass::kHigh;
  perf_info->vram_mb = 4096;

  auto device_info = on_device_model::mojom::DeviceInfo::New();
  device_info->vendor_id = 0x1234;
  device_info->device_id = 0x5678;
  device_info->driver_version = "1.0.0";
  device_info->supports_fp16 = true;
  device_info->gpu_blocked_reason =
      on_device_model::mojom::GpuBlockedReason::kNotBlocked;

  classifier_->OnDeviceAndPerformanceInfo(std::move(perf_info),
                                          std::move(device_info));

  EXPECT_EQ(PerformanceClassFromPref(prefs_),
            OnDeviceModelPerformanceClass::kHigh);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelPerformanceClass",
      OnDeviceModelPerformanceClass::kHigh, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelPerformanceClassTransition.Low",
      OnDeviceModelPerformanceClass::kHigh, 1);
}

TEST_F(PerformanceClassifierTest, StartupState_NoCachedClassification) {
  base::HistogramTester histogram_tester;
  PerformanceClassifier classifier(&prefs_, service_client_.GetSafeRef());
  EXPECT_FALSE(classifier.IsPerformanceClassAvailable());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelPerformanceClassStartupState",
      OnDeviceModelPerformanceClassStartupState::kNoCachedClassification, 1);
}

TEST_F(PerformanceClassifierTest, StartupState_CachedReused) {
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kHigh);
  base::HistogramTester histogram_tester;
  PerformanceClassifier classifier(&prefs_, service_client_.GetSafeRef());
  EXPECT_TRUE(classifier.IsPerformanceClassAvailable());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelPerformanceClassStartupState",
      OnDeviceModelPerformanceClassStartupState::kCachedReused, 1);
}

TEST_F(PerformanceClassifierTest, StartupState_VersionChanged) {
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kHigh);
  prefs_.SetString(
      model_execution::prefs::localstate::kOnDevicePerformanceClassVersion,
      "0.0.0.0");
  base::HistogramTester histogram_tester;
  PerformanceClassifier classifier(&prefs_, service_client_.GetSafeRef());
  EXPECT_FALSE(classifier.IsPerformanceClassAvailable());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelPerformanceClassStartupState",
      OnDeviceModelPerformanceClassStartupState::kVersionChanged, 1);
}

TEST_F(PerformanceClassifierTest, StartupState_ForceFetchEveryStartup) {
  base::test::ScopedFeatureList feature_list(
      kOnDeviceModelFetchPerformanceClassEveryStartup);
  UpdatePerformanceClassPref(&prefs_, OnDeviceModelPerformanceClass::kHigh);
  base::HistogramTester histogram_tester;
  PerformanceClassifier classifier(&prefs_, service_client_.GetSafeRef());
  EXPECT_FALSE(classifier.IsPerformanceClassAvailable());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelPerformanceClassStartupState",
      OnDeviceModelPerformanceClassStartupState::kForceFetchEveryStartup, 1);
}

TEST_F(PerformanceClassifierTest, StartupState_Overridden) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      "optimization-guide-performance-class", "5");
  base::HistogramTester histogram_tester;
  PerformanceClassifier classifier(&prefs_, service_client_.GetSafeRef());
  EXPECT_TRUE(classifier.IsPerformanceClassAvailable());
  EXPECT_EQ(classifier.GetPerformanceClass(),
            OnDeviceModelPerformanceClass::kHigh);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelPerformanceClassStartupState",
      OnDeviceModelPerformanceClassStartupState::kOverridden, 1);
}

}  // namespace

}  // namespace optimization_guide
