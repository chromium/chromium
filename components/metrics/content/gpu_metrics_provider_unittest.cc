// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/content/gpu_metrics_provider.h"

#include <memory>
#include <string>
#include <vector>

#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/observer_list.h"
#include "base/run_loop.h"
#include "components/metrics/early_metrics_guard.h"
#include "components/metrics/environment_recorder.h"
#include "components/metrics/persistent_system_profile.h"
#include "components/prefs/testing_pref_service.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/gpu_data_manager.h"
#include "content/public/browser/gpu_data_manager_observer.h"
#include "content/public/test/browser_task_environment.h"
#include "gpu/config/gpu_info.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/system_profile.pb.h"

namespace metrics {
namespace {

constexpr size_t kTestMemorySize = 64 << 10;  // 64 KiB

class FakeGpuDataManager : public content::GpuDataManager {
 public:
  FakeGpuDataManager() = default;
  FakeGpuDataManager(const FakeGpuDataManager&) = delete;
  FakeGpuDataManager& operator=(const FakeGpuDataManager&) = delete;
  ~FakeGpuDataManager() override = default;

  void SetGpuInfoAndNotify(const gpu::GPUInfo& gpu_info) {
    gpu_info_ = gpu_info;
    observers_.Notify(&content::GpuDataManagerObserver::OnGpuInfoUpdate);
  }

  void set_gpu_info(const gpu::GPUInfo& gpu_info) { gpu_info_ = gpu_info; }

  int observer_count() const { return observer_count_; }

  // content::GpuDataManager:
  gpu::GPUInfo GetGPUInfo() override { return gpu_info_; }
  gpu::GpuFeatureStatus GetFeatureStatus(gpu::GpuFeatureType feature) override {
    return gpu::kGpuFeatureStatusEnabled;
  }
  bool GpuAccessAllowed(std::string* reason) override { return true; }
  bool IsEssentialGpuInfoAvailable() override {
    return gpu_info_.IsInitialized();
  }
  void RequestVideoMemoryUsageStatsUpdate(
      VideoMemoryUsageStatsCallback callback) override {}
  void AddObserver(content::GpuDataManagerObserver* observer) override {
    observers_.AddObserver(observer);
    ++observer_count_;
  }
  void RemoveObserver(content::GpuDataManagerObserver* observer) override {
    observers_.RemoveObserver(observer);
    --observer_count_;
  }
  void DisableHardwareAcceleration() override {}
  bool HardwareAccelerationEnabled() override { return true; }
  bool IsGpuRasterizationForUIEnabled() override { return false; }
  void AppendGpuCommandLine(base::CommandLine* command_line,
                            content::GpuProcessKind kind) override {}
  std::vector<std::string> GetLogMessagesAsStrings() const override {
    return {};
  }
  void BlocklistWebGLForTesting() override {}
  void SetSkiaGraphiteEnabledForTesting(bool enabled) override {}
  void SetInitializedForTesting(bool initialized) override {}

 private:
  gpu::GPUInfo gpu_info_;
  base::ObserverList<content::GpuDataManagerObserver>::Unchecked observers_;
  int observer_count_ = 0;
};

class TestGPUMetricsProvider : public GPUMetricsProvider {
 public:
  explicit TestGPUMetricsProvider(
      PersistentSystemProfile* persistent_system_profile = nullptr,
      PrefService* local_state = nullptr,
      content::GpuDataManager* gpu_data_manager = nullptr)
      : GPUMetricsProvider(persistent_system_profile, local_state),
        gpu_data_manager_(gpu_data_manager) {}

  void SetGPUInfo(const gpu::GPUInfo& gpu_info) { gpu_info_ = gpu_info; }

 protected:
  gpu::GPUInfo GetGPUInfo() const override {
    return gpu_data_manager_ ? gpu_data_manager_->GetGPUInfo() : gpu_info_;
  }

  content::GpuDataManager* GetGpuDataManager() const override {
    return gpu_data_manager_;
  }

 private:
  const raw_ptr<content::GpuDataManager> gpu_data_manager_;
  gpu::GPUInfo gpu_info_;
};

class GPUMetricsProviderTest : public testing::Test {
 public:
  GPUMetricsProviderTest() {
    EnvironmentRecorder::RegisterPrefs(local_state_.registry());
    memory_allocator_ = std::make_unique<base::LocalPersistentMemoryAllocator>(
        kTestMemorySize, 0, "");
    persistent_profile_.RegisterPersistentAllocator(memory_allocator_.get());
  }

 protected:
  void FlushBestEffortUiTasks() {
    base::RunLoop run_loop;
    content::GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT})
        ->PostTask(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<base::PersistentMemoryAllocator> memory_allocator_;
  PersistentSystemProfile persistent_profile_;
  FakeGpuDataManager fake_gpu_data_manager_;
};

TEST_F(GPUMetricsProviderTest, ProvideSystemProfileMetrics_Initialized) {
  TestGPUMetricsProvider provider;

  gpu::GPUInfo gpu_info;
  gpu_info.active_gpu().vendor_id = 123;
  gpu_info.active_gpu().device_id = 456;
  gpu_info.active_gpu().driver_version = "1.2.3";
  gpu_info.gl_vendor = "gl_vendor_str";
  gpu_info.gl_renderer = "gl_renderer_str";

  provider.SetGPUInfo(gpu_info);

  SystemProfileProto system_profile;
  provider.ProvideSystemProfileMetrics(&system_profile);

  const auto& gpu = system_profile.hardware().gpu();
  EXPECT_EQ(123u, gpu.vendor_id());
  EXPECT_EQ(456u, gpu.device_id());
  EXPECT_EQ("1.2.3", gpu.driver_version());
  EXPECT_EQ("gl_vendor_str", gpu.gl_vendor());
  EXPECT_EQ("gl_renderer_str", gpu.gl_renderer());
}

TEST_F(GPUMetricsProviderTest, ProvideSystemProfileMetrics_NotInitialized) {
  TestGPUMetricsProvider provider;
  provider.SetGPUInfo(gpu::GPUInfo());

  SystemProfileProto system_profile;
  provider.ProvideSystemProfileMetrics(&system_profile);

  // Outside early startup, nothing is written until GPU info is available.
  EXPECT_FALSE(system_profile.hardware().has_gpu());
}

TEST_F(GPUMetricsProviderTest,
       ProvideSystemProfileMetrics_UninitializedFallback) {
  // Pre-seed the cache via EnvironmentRecorder.
  SystemProfileProto cached_profile;
  auto* gpu = cached_profile.mutable_hardware()->mutable_gpu();
  gpu->set_vendor_id(789);
  gpu->set_device_id(101);
  gpu->set_driver_version("4.5.6");

  EnvironmentRecorder recorder(&local_state_);
  recorder.SerializeAndRecordEnvironmentToPrefs(cached_profile);

  TestGPUMetricsProvider provider;

  gpu::GPUInfo empty_gpu_info;
  provider.SetGPUInfo(empty_gpu_info);

  EarlyMetricsGuard guard(&local_state_);
  SystemProfileProto system_profile;
  provider.ProvideSystemProfileMetrics(&system_profile);

  const auto& output_gpu = system_profile.hardware().gpu();
  EXPECT_EQ(789u, output_gpu.vendor_id());
  EXPECT_EQ(101u, output_gpu.device_id());
  EXPECT_EQ("4.5.6", output_gpu.driver_version());
  EXPECT_FALSE(output_gpu.has_gl_vendor());
  EXPECT_FALSE(output_gpu.has_gl_renderer());
}

TEST_F(GPUMetricsProviderTest, UpdatesSavedProfilesWhenGpuInfoArrivesLate) {
  TestGPUMetricsProvider provider(&persistent_profile_, &local_state_,
                                  &fake_gpu_data_manager_);

  // Simulate MetricsService::EnableRecording(): OnRecordingEnabled() runs first
  // and then an initial incomplete environment is persisted with no GPU
  // submessage before the GPU process reports back.
  provider.OnRecordingEnabled();
  EXPECT_EQ(1, fake_gpu_data_manager_.observer_count());

  SystemProfileProto startup_profile;
  startup_profile.set_app_version("130.0.0.0");
  startup_profile.mutable_hardware()->set_cpu_architecture("x86_64");
  provider.ProvideSystemProfileMetrics(&startup_profile);
  EXPECT_FALSE(startup_profile.hardware().has_gpu());

  persistent_profile_.SetSystemProfile(startup_profile, /*complete=*/false);
  EnvironmentRecorder recorder(&local_state_);
  ASSERT_FALSE(
      recorder.SerializeAndRecordEnvironmentToPrefs(startup_profile).empty());

  // Uninitialized updates keep observing without modifying saved profiles.
  fake_gpu_data_manager_.SetGpuInfoAndNotify(gpu::GPUInfo());
  EXPECT_EQ(1, fake_gpu_data_manager_.observer_count());

  // Simulate the GPU process reporting initialized GPU info.
  gpu::GPUInfo discovered_gpu;
  discovered_gpu.gpu.vendor_id = 0x8086;
  discovered_gpu.gpu.device_id = 0x46a6;
  discovered_gpu.gpu.driver_version = "31.0.101.5186";
  discovered_gpu.gpu.active = true;
  discovered_gpu.gl_vendor = "Google Inc. (Intel)";
  discovered_gpu.gl_renderer = "ANGLE (Intel)";
  fake_gpu_data_manager_.SetGpuInfoAndNotify(discovered_gpu);

  // Observer unregisters immediately and PMA already contains the GPU delta.
  EXPECT_EQ(0, fake_gpu_data_manager_.observer_count());
  SystemProfileProto pma_recovered;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator_,
                                                        &pma_recovered));
  EXPECT_EQ("x86_64", pma_recovered.hardware().cpu_architecture());
  EXPECT_EQ(0x8086U, pma_recovered.hardware().gpu().vendor_id());
  EXPECT_EQ(0x46a6U, pma_recovered.hardware().gpu().device_id());
  EXPECT_EQ("31.0.101.5186", pma_recovered.hardware().gpu().driver_version());
  EXPECT_EQ("Google Inc. (Intel)", pma_recovered.hardware().gpu().gl_vendor());
  EXPECT_EQ("ANGLE (Intel)", pma_recovered.hardware().gpu().gl_renderer());

  // Local State is not touched synchronously inside OnGpuInfoUpdate(), only
  // after the queued BEST_EFFORT UI task runs.
  EXPECT_FALSE(task_environment_.MainThreadIsIdle());
  SystemProfileProto prefs_before_task;
  ASSERT_TRUE(recorder.LoadEnvironmentFromPrefs(&prefs_before_task));
  EXPECT_FALSE(prefs_before_task.hardware().has_gpu());

  FlushBestEffortUiTasks();

  SystemProfileProto prefs_recovered;
  ASSERT_TRUE(recorder.LoadEnvironmentFromPrefs(&prefs_recovered));
  EXPECT_EQ("130.0.0.0", prefs_recovered.app_version());
  EXPECT_EQ("x86_64", prefs_recovered.hardware().cpu_architecture());
  EXPECT_EQ(0x8086U, prefs_recovered.hardware().gpu().vendor_id());
  EXPECT_EQ("Google Inc. (Intel)",
            prefs_recovered.hardware().gpu().gl_vendor());
  EXPECT_EQ("ANGLE (Intel)", prefs_recovered.hardware().gpu().gl_renderer());
}

TEST_F(GPUMetricsProviderTest, UpdatesPersistentProfileWithoutLocalState) {
  TestGPUMetricsProvider provider(&persistent_profile_, /*local_state=*/nullptr,
                                  &fake_gpu_data_manager_);
  provider.OnRecordingEnabled();

  SystemProfileProto startup_profile;
  startup_profile.set_app_version("130.0.0.0");
  persistent_profile_.SetSystemProfile(startup_profile, /*complete=*/false);

  gpu::GPUInfo discovered_gpu;
  discovered_gpu.gl_vendor = "Google Inc. (Intel)";
  fake_gpu_data_manager_.SetGpuInfoAndNotify(discovered_gpu);

  SystemProfileProto recovered;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator_,
                                                        &recovered));
  EXPECT_EQ(discovered_gpu.gl_vendor, recovered.hardware().gpu().gl_vendor());
  EXPECT_TRUE(task_environment_.MainThreadIsIdle());
}

TEST_F(GPUMetricsProviderTest, StopsObservingWhenStartupSnapshotAlreadyHasGpu) {
  gpu::GPUInfo ready_gpu;
  ready_gpu.gpu.vendor_id = 0x10de;
  ready_gpu.gpu.active = true;
  ready_gpu.gl_vendor = "Google Inc. (NVIDIA)";
  ready_gpu.gl_renderer = "ANGLE (NVIDIA)";
  fake_gpu_data_manager_.set_gpu_info(ready_gpu);

  TestGPUMetricsProvider provider(&persistent_profile_, &local_state_,
                                  &fake_gpu_data_manager_);
  provider.OnRecordingEnabled();
  EXPECT_EQ(1, fake_gpu_data_manager_.observer_count());

  SystemProfileProto startup_profile;
  provider.ProvideSystemProfileMetrics(&startup_profile);
  EXPECT_EQ("Google Inc. (NVIDIA)",
            startup_profile.hardware().gpu().gl_vendor());
  EXPECT_EQ(0, fake_gpu_data_manager_.observer_count());
  EXPECT_TRUE(task_environment_.MainThreadIsIdle());
}

TEST_F(GPUMetricsProviderTest, CancelsPendingLocalStateUpdateOnDisable) {
  TestGPUMetricsProvider provider(&persistent_profile_, &local_state_,
                                  &fake_gpu_data_manager_);
  provider.OnRecordingEnabled();

  SystemProfileProto startup_profile;
  startup_profile.set_app_version("130.0.0.0");
  provider.ProvideSystemProfileMetrics(&startup_profile);
  EnvironmentRecorder recorder(&local_state_);
  ASSERT_FALSE(
      recorder.SerializeAndRecordEnvironmentToPrefs(startup_profile).empty());

  gpu::GPUInfo discovered_gpu;
  discovered_gpu.gl_vendor = "Google Inc. (Intel)";
  fake_gpu_data_manager_.SetGpuInfoAndNotify(discovered_gpu);
  EXPECT_FALSE(task_environment_.MainThreadIsIdle());

  // Disable recording before the queued BEST_EFFORT Local State task runs.
  provider.OnRecordingDisabled();
  FlushBestEffortUiTasks();

  SystemProfileProto prefs_recovered;
  ASSERT_TRUE(recorder.LoadEnvironmentFromPrefs(&prefs_recovered));
  EXPECT_FALSE(prefs_recovered.hardware().has_gpu());
}

TEST_F(GPUMetricsProviderTest, StopsObservingOnIdOnlyStartupSnapshot) {
  // GPUInfo::IsInitialized() is true when vendor_id != 0 even if gl_vendor is
  // empty. Because GPU info is collected and delivered in a single batch, the
  // startup snapshot records the numeric IDs and stops observing immediately.
  gpu::GPUInfo id_only_gpu;
  id_only_gpu.gpu.vendor_id = 0x8086;
  id_only_gpu.gpu.device_id = 0x46a6;
  id_only_gpu.gpu.active = true;
  ASSERT_TRUE(id_only_gpu.IsInitialized());
  ASSERT_TRUE(id_only_gpu.gl_vendor.empty());
  fake_gpu_data_manager_.set_gpu_info(id_only_gpu);

  TestGPUMetricsProvider provider(&persistent_profile_, &local_state_,
                                  &fake_gpu_data_manager_);
  provider.OnRecordingEnabled();
  EXPECT_EQ(1, fake_gpu_data_manager_.observer_count());

  SystemProfileProto startup_profile;
  startup_profile.set_app_version("130.0.0.0");
  provider.ProvideSystemProfileMetrics(&startup_profile);
  EXPECT_EQ(0x8086U, startup_profile.hardware().gpu().vendor_id());
  EXPECT_EQ(0x46a6U, startup_profile.hardware().gpu().device_id());
  EXPECT_TRUE(startup_profile.hardware().gpu().gl_vendor().empty());
  EXPECT_EQ(0, fake_gpu_data_manager_.observer_count());
  EXPECT_TRUE(task_environment_.MainThreadIsIdle());
}

TEST_F(GPUMetricsProviderTest, PersistsAndStopsObservingOnIdOnlyNotification) {
  TestGPUMetricsProvider provider(&persistent_profile_, &local_state_,
                                  &fake_gpu_data_manager_);
  provider.OnRecordingEnabled();

  SystemProfileProto startup_profile;
  startup_profile.set_app_version("130.0.0.0");
  provider.ProvideSystemProfileMetrics(&startup_profile);
  persistent_profile_.SetSystemProfile(startup_profile, /*complete=*/false);
  EnvironmentRecorder recorder(&local_state_);
  ASSERT_FALSE(
      recorder.SerializeAndRecordEnvironmentToPrefs(startup_profile).empty());

  // An initialized GPU batch with vendor_id != 0 and empty gl_vendor persists
  // the numeric GPU metadata to both saved profiles and stops observing
  // immediately.
  gpu::GPUInfo id_only_gpu;
  id_only_gpu.gpu.vendor_id = 0x10de;
  id_only_gpu.gpu.device_id = 0x2c02;
  id_only_gpu.gpu.active = true;
  ASSERT_TRUE(id_only_gpu.IsInitialized());
  ASSERT_TRUE(id_only_gpu.gl_vendor.empty());
  fake_gpu_data_manager_.SetGpuInfoAndNotify(id_only_gpu);
  EXPECT_EQ(0, fake_gpu_data_manager_.observer_count());
  EXPECT_FALSE(task_environment_.MainThreadIsIdle());

  SystemProfileProto pma_recovered;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator_,
                                                        &pma_recovered));
  EXPECT_EQ(0x10deU, pma_recovered.hardware().gpu().vendor_id());
  EXPECT_EQ(0x2c02U, pma_recovered.hardware().gpu().device_id());
  EXPECT_TRUE(pma_recovered.hardware().gpu().gl_vendor().empty());

  FlushBestEffortUiTasks();
  SystemProfileProto prefs_recovered;
  ASSERT_TRUE(recorder.LoadEnvironmentFromPrefs(&prefs_recovered));
  EXPECT_EQ(0x10deU, prefs_recovered.hardware().gpu().vendor_id());
  EXPECT_EQ(0x2c02U, prefs_recovered.hardware().gpu().device_id());
  EXPECT_TRUE(prefs_recovered.hardware().gpu().gl_vendor().empty());
}

TEST_F(GPUMetricsProviderTest,
       KeepsObservingWhenActiveSecondaryGpuIsUninitialized) {
  // Primary GPU has a vendor ID so GPUInfo::IsInitialized() is true, but the
  // active secondary GPU has vendor_id == 0 and gl_vendor is empty. Both the
  // snapshot path and OnGpuInfoUpdate() must keep observing and avoid
  // persisting until an initialized active GPU arrives.
  gpu::GPUInfo uninitialized_active_gpu;
  uninitialized_active_gpu.gpu.vendor_id = 0x8086;
  uninitialized_active_gpu.gpu.active = false;
  gpu::GPUInfo::GPUDevice secondary_gpu;
  secondary_gpu.vendor_id = 0;
  secondary_gpu.active = true;
  uninitialized_active_gpu.secondary_gpus.push_back(secondary_gpu);
  ASSERT_TRUE(uninitialized_active_gpu.IsInitialized());
  ASSERT_EQ(0u, uninitialized_active_gpu.active_gpu().vendor_id);
  ASSERT_TRUE(uninitialized_active_gpu.gl_vendor.empty());
  fake_gpu_data_manager_.set_gpu_info(uninitialized_active_gpu);

  TestGPUMetricsProvider provider(&persistent_profile_, &local_state_,
                                  &fake_gpu_data_manager_);
  provider.OnRecordingEnabled();
  EXPECT_EQ(1, fake_gpu_data_manager_.observer_count());

  SystemProfileProto startup_profile;
  startup_profile.set_app_version("130.0.0.0");
  provider.ProvideSystemProfileMetrics(&startup_profile);
  EXPECT_EQ(0U, startup_profile.hardware().gpu().vendor_id());
  EXPECT_TRUE(startup_profile.hardware().gpu().gl_vendor().empty());
  EXPECT_EQ(1, fake_gpu_data_manager_.observer_count());
  EXPECT_TRUE(task_environment_.MainThreadIsIdle());

  persistent_profile_.SetSystemProfile(startup_profile, /*complete=*/false);
  EnvironmentRecorder recorder(&local_state_);
  ASSERT_FALSE(
      recorder.SerializeAndRecordEnvironmentToPrefs(startup_profile).empty());

  // OnGpuInfoUpdate() with the same uninitialized active GPU keeps observing
  // and does not persist to either store.
  fake_gpu_data_manager_.SetGpuInfoAndNotify(uninitialized_active_gpu);
  EXPECT_EQ(1, fake_gpu_data_manager_.observer_count());
  EXPECT_TRUE(task_environment_.MainThreadIsIdle());

  SystemProfileProto pma_before;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator_,
                                                        &pma_before));
  EXPECT_EQ(0U, pma_before.hardware().gpu().vendor_id());
  EXPECT_TRUE(pma_before.hardware().gpu().gl_vendor().empty());

  // Once the active GPU reports initialized info, both saved profiles are
  // updated and observation stops.
  gpu::GPUInfo initialized_active_gpu = uninitialized_active_gpu;
  initialized_active_gpu.secondary_gpus[0].vendor_id = 0x10de;
  initialized_active_gpu.secondary_gpus[0].device_id = 0x2c02;
  initialized_active_gpu.gl_vendor = "Google Inc. (NVIDIA)";
  initialized_active_gpu.gl_renderer = "ANGLE (NVIDIA)";
  fake_gpu_data_manager_.SetGpuInfoAndNotify(initialized_active_gpu);
  EXPECT_EQ(0, fake_gpu_data_manager_.observer_count());
  EXPECT_FALSE(task_environment_.MainThreadIsIdle());

  SystemProfileProto pma_recovered;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator_,
                                                        &pma_recovered));
  EXPECT_EQ(0x10deU, pma_recovered.hardware().gpu().vendor_id());
  EXPECT_EQ("Google Inc. (NVIDIA)", pma_recovered.hardware().gpu().gl_vendor());

  FlushBestEffortUiTasks();
  SystemProfileProto prefs_recovered;
  ASSERT_TRUE(recorder.LoadEnvironmentFromPrefs(&prefs_recovered));
  EXPECT_EQ(0x10deU, prefs_recovered.hardware().gpu().vendor_id());
  EXPECT_EQ("Google Inc. (NVIDIA)",
            prefs_recovered.hardware().gpu().gl_vendor());
}

}  // namespace
}  // namespace metrics
