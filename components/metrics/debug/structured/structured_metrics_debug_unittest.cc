// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/metrics/debug/structured/structured_metrics_debug_provider.h"
#include "components/metrics/debug/structured/structured_metrics_internals_handler_base.h"
#include "components/metrics/structured/recorder.h"
#include "components/metrics/structured/reporting/structured_metrics_reporting_service.h"
#include "components/metrics/structured/structured_events.h"
#include "components/metrics/structured/structured_metrics_client.h"
#include "components/metrics/structured/structured_metrics_recorder.h"
#include "components/metrics/structured/structured_metrics_service.h"
#include "components/metrics/structured/test/test_event_storage.h"
#include "components/metrics/structured/test/test_key_data_provider.h"
#include "components/metrics/test/test_metrics_service_client.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include <optional>
#include <string_view>

#include "base/files/file_util.h"
#include "components/metrics/debug/structured/structured_metrics_utils.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace metrics::structured {
namespace {

using events::v2::test_project_one::TestEventOne;

class TestRecordingDelegate
    : public StructuredMetricsClient::RecordingDelegate {
 public:
  // StructuredMetricsClient::RecordingDelegate:
  void RecordEvent(Event&& event) override {
    Recorder::GetInstance()->RecordEvent(std::move(event));
  }
  bool IsReadyToRecord() const override { return true; }
};

class TestDelegate : public StructuredMetricsInternalsHandlerBase::Delegate {
 public:
  // StructuredMetricsInternalsHandlerBase::Delegate:
  void ResolvePageCallback(const base::ValueView callback_id,
                           const base::ValueView response) override {
    last_response_ = response.ToValue();
  }
  const base::Value& last_response() const { return last_response_; }

 private:
  base::Value last_response_;
};

class StructuredMetricsDebugTest : public testing::Test {
 protected:
  void SetUp() override {
    reporting::StructuredMetricsReportingService::RegisterPrefs(
        prefs_.registry());
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    Recorder::GetInstance()->SetUiTaskRunner(
        task_environment_.GetMainThreadTaskRunner());
    StructuredMetricsClient::Get()->SetDelegate(&recording_delegate_);

    auto key_data_provider =
        std::make_unique<TestKeyDataProvider>(DeviceKeyFilePath());
    auto* raw_key_data = key_data_provider.get();
    service_ = std::make_unique<StructuredMetricsService>(
        &client_, &prefs_,
        std::make_unique<StructuredMetricsRecorder>(
            std::move(key_data_provider),
            std::make_unique<TestEventStorage>()));
    raw_key_data->OnProfileAdded(
        temp_dir_.GetPath().Append(FILE_PATH_LITERAL("profile_keys")));
    service_->EnableRecording();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return service_->recorder()->CanProvideMetrics() &&
             raw_key_data->IsReady() && raw_key_data->IsProfileReady();
    }));
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  void TearDown() override {
    service_.reset();
    StructuredMetricsClient::Get()->UnsetDelegate();
    Recorder::GetInstance()->SetUiTaskRunner(nullptr);
  }

  base::FilePath DeviceKeyFilePath() const {
    return temp_dir_.GetPath().Append(FILE_PATH_LITERAL("device_keys"));
  }

  void RecordTestEvent(int value) {
    const int expected_count =
        service_->recorder()->event_storage()->RecordedEventsCount() + 1;
    StructuredMetricsClient::Record(
        std::move(TestEventOne().SetTestMetricTwo(value)));
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return service_->recorder()->event_storage()->RecordedEventsCount() ==
             expected_count;
    }));
  }

  base::ScopedTempDir temp_dir_;
  TestingPrefServiceSimple prefs_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  TestRecordingDelegate recording_delegate_;
  metrics::TestMetricsServiceClient client_;
  std::unique_ptr<StructuredMetricsService> service_;
};

// Verifies that initial event loading, event recording, and handler fetches are
// gated on `IsDebugDataAllowed()`, and that disallowed recording clears the
// internal buffer rather than only masking reads.
TEST_F(StructuredMetricsDebugTest, DebugProviderAndHandlerRespectGate) {
  RecordTestEvent(1);

  // Initial load skips stored events when disallowed.
  client_.set_metrics_debug_data_allowed(false);
  StructuredMetricsDebugProvider skipped_load_provider(service_.get());
  client_.set_metrics_debug_data_allowed(true);
  EXPECT_TRUE(skipped_load_provider.GetEvents().empty());

  // Allowed provider and handler expose events, then immediately hide them
  // when disallowed without waiting for another event.
  TestDelegate delegate;
  StructuredMetricsInternalsHandlerBase handler(&delegate, service_.get());
  StructuredMetricsDebugProvider provider(service_.get());
  EXPECT_EQ(provider.GetEvents().size(), 1u);
  handler.HandleFetchStructuredMetricsEvents(base::Value("cb1"));
  ASSERT_TRUE(delegate.last_response().is_list());
  EXPECT_EQ(delegate.last_response().GetList().size(), 1u);

  client_.set_metrics_debug_data_allowed(false);
  handler.HandleFetchStructuredMetricsEvents(base::Value("cb2"));
  ASSERT_TRUE(delegate.last_response().is_list());
  EXPECT_TRUE(delegate.last_response().GetList().empty());

  // Recording while disallowed clears buffered events rather than only masking
  // `GetEvents()`.
  RecordTestEvent(2);
  client_.set_metrics_debug_data_allowed(true);
  EXPECT_TRUE(provider.GetEvents().empty());
}

// Verifies that purging the recorder clears events already buffered in the
// debug provider (e.g., when a single user revokes metrics consent).
TEST_F(StructuredMetricsDebugTest, PurgeClearsBufferedEvents) {
  StructuredMetricsDebugProvider provider(service_.get());
  RecordTestEvent(1);
  ASSERT_EQ(provider.GetEvents().size(), 1u);

  service_->recorder()->Purge();
  EXPECT_TRUE(provider.GetEvents().empty());
}

#if BUILDFLAG(IS_CHROMEOS)
// Verifies that ChromeOS summary generation hides `crosDeviceId` and avoids
// lazily creating a device key while debug data is disallowed.
TEST_F(StructuredMetricsDebugTest, GetSummaryGatesCrosDeviceId) {
  // No key file is written on disk until a device key is generated.
  ASSERT_FALSE(base::PathExists(DeviceKeyFilePath()));

  client_.set_metrics_debug_data_allowed(false);
  base::Value disallowed = GetStructuredMetricsSummary(service_.get());
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(disallowed.GetDict().FindBool("enabled"), true);
  EXPECT_EQ(disallowed.GetDict().FindStr("crosDeviceId"), "-");
  EXPECT_FALSE(base::PathExists(DeviceKeyFilePath()));

  client_.set_metrics_debug_data_allowed(true);
  base::Value allowed = GetStructuredMetricsSummary(service_.get());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return base::GetFileSize(DeviceKeyFilePath()) > 0; }));
  std::optional<std::string_view> allowed_id =
      allowed.GetDict().FindStr("crosDeviceId");
  ASSERT_TRUE(allowed_id.has_value());
  EXPECT_NE(*allowed_id, "-");
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace metrics::structured
