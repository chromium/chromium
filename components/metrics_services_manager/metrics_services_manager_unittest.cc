// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics_services_manager/metrics_services_manager.h"

#include <memory>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/user_metrics.h"
#include "base/test/scoped_command_line.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/metrics/metrics_scheduler.h"
#include "components/metrics/metrics_service.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/metrics_switches.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/metrics/test/test_metrics_service_client.h"
#include "components/metrics_services_manager/metrics_services_manager_client.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/service/variations_service.h"
#include "components/variations/synthetic_trial_registry.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics_services_manager {
namespace {

class OwningTestMetricsServiceClient : public metrics::TestMetricsServiceClient {
 public:
  OwningTestMetricsServiceClient(
      metrics::MetricsStateManager* state_manager,
      PrefService* local_state,
      variations::SyntheticTrialRegistry* synthetic_trial_registry) {
    set_synthetic_trial_registry(synthetic_trial_registry);
    metrics_service_ = std::make_unique<metrics::MetricsService>(
        state_manager, this, local_state);
    metrics_service_->InitializeMetricsRecordingState();
  }

  ~OwningTestMetricsServiceClient() override = default;

  metrics::MetricsService* GetMetricsService() override {
    return metrics_service_.get();
  }

 private:
  std::unique_ptr<metrics::MetricsService> metrics_service_;
};

class TestMetricsServicesManagerClient : public MetricsServicesManagerClient {
 public:
  TestMetricsServicesManagerClient(
      PrefService* local_state,
      metrics::TestEnabledStateProvider* enabled_state_provider)
      : local_state_(local_state),
        enabled_state_provider_(enabled_state_provider) {
    metrics_state_manager_ = metrics::MetricsStateManager::Create(
        local_state_, enabled_state_provider_, std::wstring(),
        base::FilePath());
    metrics_state_manager_->InstantiateFieldTrialList();
  }

  ~TestMetricsServicesManagerClient() override = default;

  std::unique_ptr<variations::VariationsService> CreateVariationsService()
      override {
    return nullptr;
  }

  std::unique_ptr<metrics::MetricsServiceClient> CreateMetricsServiceClient(
      variations::SyntheticTrialRegistry* synthetic_trial_registry) override {
    return std::make_unique<OwningTestMetricsServiceClient>(
        metrics_state_manager_.get(), local_state_, synthetic_trial_registry);
  }

  metrics::MetricsStateManager* GetMetricsStateManager() override {
    return metrics_state_manager_.get();
  }

  scoped_refptr<network::SharedURLLoaderFactory> GetURLLoaderFactory()
      override {
    return nullptr;
  }

  const metrics::EnabledStateProvider& GetEnabledStateProvider() override {
    return *enabled_state_provider_;
  }

  bool IsOffTheRecordSessionActive() override { return false; }

 private:
  raw_ptr<PrefService> local_state_;
  raw_ptr<metrics::TestEnabledStateProvider> enabled_state_provider_;
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
};

class MetricsServicesManagerTest : public testing::Test {
 public:
  MetricsServicesManagerTest()
      : enabled_state_provider_(/*consent=*/true, /*enabled=*/true) {
    base::SetRecordActionTaskRunner(
        task_environment_.GetMainThreadTaskRunner());
    metrics::MetricsService::RegisterPrefs(local_state_.registry());
  }

  void AdvanceToSendingLogs(metrics::MetricsService* metrics) {
    const base::TimeDelta init_delay = metrics->GetInitializationDelay();
    task_environment_.FastForwardBy(init_delay);
    task_environment_.FastForwardBy(
        base::Seconds(metrics::MetricsScheduler::GetInitialIntervalSeconds()) -
        init_delay);
    task_environment_.RunUntilIdle();
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple local_state_;
  metrics::TestEnabledStateProvider enabled_state_provider_;
};

TEST_F(MetricsServicesManagerTest,
       OptOutAfterSendingLogsStopsBeforePurgeAndClearsState) {
  auto client = std::make_unique<TestMetricsServicesManagerClient>(
      &local_state_, &enabled_state_provider_);
  TestMetricsServicesManagerClient* client_ptr = client.get();
  MetricsServicesManager manager(std::move(client));

  metrics::MetricsService* metrics = manager.GetMetricsService();
  manager.UpdateUploadPermissions(/*may_upload=*/true);
  ASSERT_TRUE(metrics->recording_active());
  ASSERT_FALSE(client_ptr->GetMetricsStateManager()->client_id().empty());

  AdvanceToSendingLogs(metrics);
  ASSERT_TRUE(metrics->has_unsent_logs());
  ASSERT_FALSE(
      local_state_.GetString(metrics::prefs::kStabilitySavedSystemProfile)
          .empty());

  // Simulate device-level opt-out: kMetricsClientID pref is cleared before
  // UpdateUploadPermissions().
  local_state_.ClearPref(metrics::prefs::kMetricsClientID);
  enabled_state_provider_.set_consent(false);
  enabled_state_provider_.set_enabled(false);
  manager.UpdateUploadPermissions(/*may_upload=*/true);

  EXPECT_FALSE(metrics->recording_active());
  EXPECT_EQ(nullptr, metrics->GetCurrentLogForTest());
  EXPECT_FALSE(metrics->has_unsent_logs());
  EXPECT_TRUE(client_ptr->GetMetricsStateManager()->client_id().empty());
  EXPECT_TRUE(
      local_state_.GetString(metrics::prefs::kStabilitySavedSystemProfile)
          .empty());
  EXPECT_TRUE(
      local_state_.GetString(metrics::prefs::kStabilitySavedSystemProfileHash)
          .empty());
  EXPECT_TRUE(local_state_.FindPreference(metrics::prefs::kMetricsLogRecordId)
                  ->IsDefaultValue());
  EXPECT_TRUE(
      local_state_.FindPreference(metrics::prefs::kMetricsLogFinalizedRecordId)
          ->IsDefaultValue());
  EXPECT_TRUE(local_state_.FindPreference(metrics::prefs::kMetricsSessionID)
                  ->IsDefaultValue());
}

TEST_F(MetricsServicesManagerTest,
       OptOutInRecordingOnlyModeDoesNotPurgeOrClearClientId) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      metrics::switches::kMetricsRecordingOnly);

  auto client = std::make_unique<TestMetricsServicesManagerClient>(
      &local_state_, &enabled_state_provider_);
  TestMetricsServicesManagerClient* client_ptr = client.get();
  MetricsServicesManager manager(std::move(client));

  metrics::MetricsService* metrics = manager.GetMetricsService();
  manager.UpdateUploadPermissions(/*may_upload=*/true);
  ASSERT_TRUE(metrics->recording_active());
  const std::string original_client_id =
      client_ptr->GetMetricsStateManager()->client_id();
  ASSERT_FALSE(original_client_id.empty());

  local_state_.ClearPref(metrics::prefs::kMetricsClientID);
  enabled_state_provider_.set_consent(false);
  enabled_state_provider_.set_enabled(false);
  manager.UpdateUploadPermissions(/*may_upload=*/true);

  EXPECT_TRUE(metrics->recording_active());
  EXPECT_NE(nullptr, metrics->GetCurrentLogForTest());
  EXPECT_EQ(original_client_id,
            client_ptr->GetMetricsStateManager()->client_id());
}

TEST_F(MetricsServicesManagerTest,
       OptOutWithPersistedClientIdPreservesInMemoryClientId) {
  auto client = std::make_unique<TestMetricsServicesManagerClient>(
      &local_state_, &enabled_state_provider_);
  TestMetricsServicesManagerClient* client_ptr = client.get();
  MetricsServicesManager manager(std::move(client));

  metrics::MetricsService* metrics = manager.GetMetricsService();
  manager.UpdateUploadPermissions(/*may_upload=*/true);
  ASSERT_TRUE(metrics->recording_active());
  const std::string original_client_id =
      client_ptr->GetMetricsStateManager()->client_id();
  ASSERT_FALSE(original_client_id.empty());

  AdvanceToSendingLogs(metrics);
  ASSERT_TRUE(metrics->has_unsent_logs());

  // Simulate ChromeOS per-user opt-out where kMetricsClientID in Local State is
  // intentionally preserved for the device owner.
  enabled_state_provider_.set_consent(false);
  enabled_state_provider_.set_enabled(false);
  manager.UpdateUploadPermissions(/*may_upload=*/true);

  EXPECT_FALSE(metrics->recording_active());
  EXPECT_EQ(nullptr, metrics->GetCurrentLogForTest());
  EXPECT_FALSE(metrics->has_unsent_logs());
  EXPECT_EQ(original_client_id,
            local_state_.GetString(metrics::prefs::kMetricsClientID));
  EXPECT_EQ(original_client_id,
            client_ptr->GetMetricsStateManager()->client_id());
}

}  // namespace
}  // namespace metrics_services_manager
