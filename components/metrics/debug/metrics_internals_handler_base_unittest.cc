// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/debug/metrics_internals_handler_base.h"

#include <memory>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/json/json_reader.h"
#include "base/metrics/user_metrics.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "components/metrics/metrics_log.h"
#include "components/metrics/metrics_logs_event_manager.h"
#include "components/metrics/metrics_service.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/metrics/test/test_metrics_service_client.h"
#include "components/prefs/testing_pref_service.h"
#include "components/ukm/ukm_service.h"
#include "components/ukm/ukm_test_helper.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {
namespace {

class TestDelegate : public MetricsInternalsHandlerBase::Delegate {
 public:
  // MetricsInternalsHandlerBase::Delegate:
  void ResolvePageCallback(const base::ValueView callback_id,
                           const base::ValueView response) override {
    last_response_ = response.ToValue();
  }
  void FireWebUIListener(std::string_view event_name) override {
    if (event_name == "uma-log-created-or-event") {
      ++uma_events_;
    } else if (event_name == "ukm-log-created-or-event") {
      ++ukm_events_;
    }
  }
  void FireWebUIListener(std::string_view event_name,
                         const base::ValueView arg1) override {}

  size_t LastExportedLogsCount() const {
    if (!last_response_.is_string()) {
      return 0;
    }
    auto parsed = base::JSONReader::ReadDict(last_response_.GetString(),
                                             base::JSON_PARSE_RFC);
    const base::ListValue* logs = parsed ? parsed->FindList("logs") : nullptr;
    EXPECT_NE(logs, nullptr);
    return logs ? logs->size() : 0;
  }

  int uma_events() const { return uma_events_; }
  int ukm_events() const { return ukm_events_; }

 private:
  base::Value last_response_;
  int uma_events_ = 0;
  int ukm_events_ = 0;
};

class MetricsInternalsHandlerBaseTest : public testing::Test {
 protected:
  MetricsInternalsHandlerBaseTest() : enabled_state_provider_(true, true) {
    base::SetRecordActionTaskRunner(
        task_environment_.GetMainThreadTaskRunner());
    MetricsService::RegisterPrefs(prefs_.registry());
    ukm::UkmService::RegisterPrefs(prefs_.registry());
    state_manager_ = MetricsStateManager::Create(
        &prefs_, &enabled_state_provider_, std::wstring(), base::FilePath());
    state_manager_->InstantiateFieldTrialList();

    metrics_service_ = std::make_unique<MetricsService>(state_manager_.get(),
                                                        &client_, &prefs_);
    metrics_service_->InitializeMetricsRecordingState();
    metrics_service_->StartRecordingForTests();

    ukm_service_ = std::make_unique<ukm::UkmService>(&prefs_, &client_,
                                                     /*demographics=*/nullptr);
    ukm_service_->SetSamplingForTesting(true);
    ukm_service_->EnableRecording();
    ukm_service_->EnableReporting();
  }

  void StoreUmaLog(std::string_view data) {
    metrics_service_->LogStoreForTest()->StoreLog(
        std::string(data), MetricsLog::ONGOING_LOG, LogMetadata(),
        MetricsLogsEventManager::CreateReason::kUnknown);
  }

  void StoreUkmLog(int64_t id) {
    ukm::UkmTestHelper helper(ukm_service_.get());
    helper.SetMsbbConsent();
    helper.RecordSourceForTesting(
        ukm::ConvertToSourceId(id, ukm::SourceIdType::NAVIGATION_ID));
    helper.BuildAndStoreLog();
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
  TestEnabledStateProvider enabled_state_provider_;
  TestMetricsServiceClient client_;
  std::unique_ptr<MetricsStateManager> state_manager_;
  std::unique_ptr<MetricsService> metrics_service_;
  std::unique_ptr<ukm::UkmService> ukm_service_;
};

// Verifies that UMA and UKM log export and WebUI log-event notifications are
// gated on `IsDebugDataAllowed()`.
TEST_F(MetricsInternalsHandlerBaseTest, GatesUmaAndUkmExportAndNotifications) {
  TestDelegate delegate;
  MetricsInternalsHandlerBase handler(&delegate, metrics_service_.get(),
                                      ukm_service_.get(), nullptr);
  handler.StartObserving();

  ASSERT_TRUE(metrics_service_->StageCurrentLogForTest());
  StoreUkmLog(1);
  const int uma_events_allowed = delegate.uma_events();
  const int ukm_events_allowed = delegate.ukm_events();
  EXPECT_GT(uma_events_allowed, 0);
  EXPECT_GT(ukm_events_allowed, 0);

  handler.HandleFetchUmaLogsData(base::Value("cb1"), true);
  EXPECT_GT(delegate.LastExportedLogsCount(), 0u);
  handler.HandleFetchUkmLogsData(base::Value("cb2"), true);
  EXPECT_GT(delegate.LastExportedLogsCount(), 0u);

  // Disallow debug data without clearing observers; fetches must return empty
  // logs and subsequent log events must not notify the WebUI.
  client_.set_metrics_debug_data_allowed(false);
  StoreUmaLog("uma_disallowed");
  StoreUkmLog(2);
  EXPECT_EQ(delegate.uma_events(), uma_events_allowed);
  EXPECT_EQ(delegate.ukm_events(), ukm_events_allowed);

  handler.HandleFetchUmaLogsData(base::Value("cb3"), true);
  EXPECT_EQ(delegate.LastExportedLogsCount(), 0u);
  handler.HandleFetchUkmLogsData(base::Value("cb4"), true);
  EXPECT_EQ(delegate.LastExportedLogsCount(), 0u);
}

// Verifies that constructing the handler while debug data is disallowed skips
// attaching per-page UMA and UKM observers.
TEST_F(MetricsInternalsHandlerBaseTest,
       DoesNotAttachPerPageObserversWhenCreatedWhileDisallowed) {
  client_.set_metrics_debug_data_allowed(false);
  TestDelegate delegate;
  MetricsInternalsHandlerBase handler(&delegate, metrics_service_.get(),
                                      ukm_service_.get(), nullptr);
  handler.StartObserving();

  StoreUmaLog("uma_while_disallowed");
  StoreUkmLog(3);
  EXPECT_EQ(delegate.uma_events(), 0);
  EXPECT_EQ(delegate.ukm_events(), 0);

  // Re-enabling debug data confirms no per-page observer buffered logs and
  // fetches still return valid empty JSON.
  client_.set_metrics_debug_data_allowed(true);
  if (!handler.ShouldUseMetricsServiceObserver()) {
    handler.HandleFetchUmaLogsData(base::Value("cb_uma"), true);
    EXPECT_EQ(delegate.LastExportedLogsCount(), 0u);
  }
  if (!handler.ShouldUseUkmServiceObserver()) {
    handler.HandleFetchUkmLogsData(base::Value("cb_ukm"), true);
    EXPECT_EQ(delegate.LastExportedLogsCount(), 0u);
  }
}

}  // namespace
}  // namespace metrics
